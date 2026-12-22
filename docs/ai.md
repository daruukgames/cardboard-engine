# AI and behavior (RC4)

AI helpers cover a typed blackboard, handle-indexed behavior trees and a 3D
waypoint navigation graph. They live in `include/cardboard.h`, need no OpenGL
or platform backend, and are covered by the host unit suite.

## Typed blackboard

`ce_blackboard` is a fixed-capacity store for named values. It holds up to
`CE_BLACKBOARD_MAX_ENTRIES` (128) entries in insertion order.

- Keys are case-sensitive, non-empty and at most
  `CE_BLACKBOARD_KEY_LENGTH - 1` (31) bytes.
- Values have an explicit type: `CE_BLACKBOARD_FLOAT`, `INT`, `BOOL`, `VEC2`,
  `VEC3` or `STRING`.
- Getters are type-strict: asking for the wrong type returns `false` (or
  `NULL` for `ce_blackboard_get_string()`) and leaves the output untouched.
- Non-finite floats, vectors and `NULL` strings are rejected.
- Strings are copied and truncated to `CE_BLACKBOARD_STRING_LENGTH - 1` (127)
  bytes.
- Setting an existing key replaces its value and type without moving it.
  `ce_blackboard_remove()` deletes an entry and shifts later entries down;
  `ce_blackboard_clear()` removes everything and returns the removed count.

```c
ce_blackboard *board = ce_blackboard_create();
ce_blackboard_set_float(board, "speed", 2.5f);
ce_blackboard_set_int(board, "ammo", 12);
ce_blackboard_set_bool(board, "alerted", false);
ce_blackboard_set_v2(board, "home", ce_v2_make(3.0f, -4.0f));
ce_blackboard_set_v3(board, "look_at", ce_v3_make(1.0f, 2.0f, 3.0f));
ce_blackboard_set_string(board, "state", "patrol");

float speed = 0.0f;
if (ce_blackboard_get_float(board, "speed", &speed)) {
    /* use speed */
}
int count = ce_blackboard_count(board); /* 6 */
ce_blackboard_destroy(board);
```

Entries can also be inspected by index with `ce_blackboard_key_at()`,
`ce_blackboard_type_of()` and `ce_blackboard_has()`. Blackboards are
runtime-only and are not serialized by the scene save format.

## Behavior trees

`ce_bt` owns up to `CE_BT_MAX_NODES` (256) nodes. Each node has a handle that
is its index and stays valid until `ce_bt_destroy()`. Nodes start detached and
are linked with `ce_bt_add_child()`; every node has at most one parent and up
to `CE_BT_MAX_CHILDREN` (16) children. The first node added becomes the root
unless `ce_bt_set_root()` picks another detached node.

A tree can optionally reference a `ce_blackboard` (it does not own it).
`ce_bt_tick(tree, dt)` evaluates the root for one frame, clamps negative or
non-finite `dt` to zero, and returns the root's `ce_bt_status`
(`CE_BT_RUNNING`, `CE_BT_SUCCESS` or `CE_BT_FAILURE`). Running nodes resume
where they stopped; a fresh run begins whenever a node's previous status was
not `RUNNING`. `ce_bt_reset()` and `ce_bt_reset_node()` clear statuses, child
cursors and timers.

Node kinds:

| Kind | Behaviour |
| --- | --- |
| `CE_BT_SEQUENCE` | Runs children in order; stops on the first running or failed child. |
| `CE_BT_SELECTOR` | Runs children in order; stops on the first running or succeeded child. |
| `CE_BT_PARALLEL` | Ticks unfinished children until `success_threshold` succeed (0 = all must succeed) or too many fail. |
| `CE_BT_INVERT` | Runs its one child and swaps success/failure. |
| `CE_BT_REPEAT` | Runs its child `count` times (`-1` = forever, default 2). |
| `CE_BT_RETRY` | Re-runs a failed child up to `attempts` times (`-1` = forever, default 3). |
| `CE_BT_COOLDOWN` | After the child completes, returns `FAILURE` for the cooldown duration without ticking it. |
| `CE_BT_TIMEOUT` | Fails and resets its child if it stays `RUNNING` longer than the timeout. |
| `CE_BT_FORCE_SUCCESS` / `CE_BT_FORCE_FAILURE` | Reports that result once the child finishes. |
| `CE_BT_CONDITION` | Calls the condition callback; true is `SUCCESS`, false or missing callback is `FAILURE`. |
| `CE_BT_ACTION` | Calls the action callback and returns its status; a missing or invalid callback is `FAILURE`. |

`REPEAT` and `RETRY` complete at most one child execution per tick, so
instantaneous actions cannot spin forever. When a composite resolves, finished
children keep their `SUCCESS`/`FAILURE` status until the next run; `PARALLEL`
cancels children that were still `RUNNING` back to `IDLE`.

```c
static ce_bt_status patrol_action(ce_bt *tree, int node, void *user)
{
    (void)node;
    ce_blackboard *board = ce_bt_blackboard(tree);
    float speed = 0.0f;
    ce_blackboard_get_float(board, "speed", &speed);
    /* Move for one frame; return CE_BT_RUNNING until the waypoint is reached. */
    return CE_BT_RUNNING;
}

ce_blackboard *board = ce_blackboard_create();
ce_bt *tree = ce_bt_create(board);
int root = ce_bt_add_node(tree, CE_BT_SELECTOR, "guard");
int chase_seq = ce_bt_add_node(tree, CE_BT_SEQUENCE, "chase branch");
int seen = ce_bt_add_node(tree, CE_BT_CONDITION, "player visible?");
int chase = ce_bt_add_node(tree, CE_BT_ACTION, "chase");
int idle = ce_bt_add_node(tree, CE_BT_ACTION, "idle");
ce_bt_add_child(tree, root, chase_seq);
ce_bt_add_child(tree, chase_seq, seen);
ce_bt_add_child(tree, chase_seq, chase);
ce_bt_add_child(tree, root, idle);
ce_bt_set_condition(tree, seen, player_visible, game_state);
ce_bt_set_action(tree, chase, chase_action, game_state);
ce_bt_set_action(tree, idle, idle_action, game_state);

ce_bt_status status = ce_bt_tick(tree, dt);
ce_bt_destroy(tree);
ce_blackboard_destroy(board);
```

Each node's last status is readable with `ce_bt_node_status()` and the number
of ticks with `ce_bt_tick_count()`. Node names are truncated to 31 bytes and
default to the kind name.

## 3D navigation graph

`ce_navgraph` is a fixed-capacity weighted graph of world-space waypoints for
3D pathfinding. It holds up to `CE_NAVGRAPH_MAX_NODES` (256) nodes and
`CE_NAVGRAPH_MAX_EDGES` (1024) directed edges.

- Nodes are added with a position and return a handle (`>= 1`). Handles are
  never reused for the lifetime of the graph; `ce_navgraph_remove_node()` also
  deletes every edge attached to the node.
- `ce_navgraph_add_edge()` stores a directed edge; adding the same `from`/`to`
  pair again replaces its cost. `ce_navgraph_add_bidirectional_edge()` adds
  both directions atomically (it fails without changing the graph if both
  cannot be stored) with the same cost.
- A non-positive or zero edge cost uses the Euclidean distance between the
  nodes (minimum `1e-6`), and non-finite costs or positions are rejected.
- `ce_navgraph_nearest_node()` returns the closest node to a position. Pass a
  negative `max_distance` for an unlimited search; ties pick the lower handle,
  and an empty graph returns `-1`.
- `ce_navgraph_find_path()` runs A* over directed edges and writes node
  handles from start to goal into a caller buffer (at most `capacity`
  entries). It returns the node count, or `0` when the goal is unreachable,
  the buffer is too small or arguments are invalid. `start == goal` returns
  one node with cost `0`. The Euclidean heuristic is scaled by the minimum
  edge cost/distance ratio across the graph so custom low-cost edges still
  yield an optimal path.

```c
ce_navgraph *nav = ce_navgraph_create();
int a = ce_navgraph_add_node(nav, ce_v3_make(0, 0, 0));
int b = ce_navgraph_add_node(nav, ce_v3_make(4, 0, 0));
int c = ce_navgraph_add_node(nav, ce_v3_make(4, 0, 4));
ce_navgraph_add_bidirectional_edge(nav, a, b, 0.0f);
ce_navgraph_add_bidirectional_edge(nav, b, c, 0.0f);
int path[CE_NAVGRAPH_MAX_NODES];
float cost = 0.0f;
int count = ce_navgraph_find_path(nav, a, c, path, CE_NAVGRAPH_MAX_NODES, &cost);
/* count == 3, path = {a, b, c}, cost == 8 */
ce_navgraph_destroy(nav);
```

## Limits

All three subsystems are runtime-only and are not serialized. The blackboard
has a fixed 128 entries, behavior trees have fixed 256 nodes (16 children per
node) with callback leaves, and navigation graphs have fixed 256 nodes and
1024 directed edges. Navigation graphs are waypoint-only (no navmesh
generation or line-of-sight checks) and use a linear open-set scan in A*. See
the README Limitations section for the full list.
