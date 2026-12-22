# AI and navigation (RC4)

RC4 adds four portable CPU-side helpers for game AI: a typed blackboard,
handle-indexed behavior trees, 2D steering agents and navgrid flow fields. They
live in `include/cardboard.h`, need no OpenGL or platform backend, and are
covered by the host unit suite.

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

## Steering agents

`ce_steering` owns up to `CE_STEERING_MAX_AGENTS` (256) 2D agents. Handles
start at 1 and are never reused after `ce_steering_remove_agent()`.
`ce_steering_agent_desc_default()` and `ce_steering_crowd_desc_default()`
provide starting values:

- Agent: `max_speed` 4, `max_force` 8, `mass` 1, `radius` 0.5, `slow_radius`
  2, `wander_radius` 1, `wander_distance` 2, `wander_seed` 0, `layer` 1,
  `mask` `0xFFFFFFFF`.
- Crowd: `neighbor_radius` 3, `max_neighbors` 8, `separation_weight` 1.5,
  `alignment_weight` 0.5, `cohesion_weight` 0.3.

Initial velocity is clamped to `max_speed` when the agent is added. Neighbour
queries skip the agent itself and require layers and masks to match both ways:
`(a.layer & b.mask) && (b.layer & a.mask)`. `ce_steering_neighbors()` returns
the nearest matching handles, sorted by distance then handle.

Every behaviour returns a steering force without mutating the agent, and
`ce_steering_apply()` performs the integration:

| Function | Result |
| --- | --- |
| `ce_steering_seek()` / `ce_steering_flee()` | Steers toward/away from a point at `max_speed`. |
| `ce_steering_arrive()` | Seeks a point, scaling speed by `distance / slow_radius` inside the slow radius. |
| `ce_steering_pursue()` / `ce_steering_evade()` | Aims at/away from `target_position + target_velocity * lead`, where `lead` is distance / `max_speed` (at least 0.25 s). |
| `ce_steering_wander()` | Advances a deterministic per-agent RNG and angle and seeks a point on a circle ahead of the agent. |
| `ce_steering_separation()` | Pushes away from neighbours closer than the sum of both radii, weighted by overlap. |
| `ce_steering_alignment()` | Steers toward the neighbours' average velocity. |
| `ce_steering_cohesion()` | Seeks the neighbours' centre of mass. |
| `ce_steering_crowd()` | Weighted sum of separation, alignment and cohesion, clamped to `max_force`; optionally reports the neighbour count. |
| `ce_steering_avoid_obstacles()` | Predicts travel along the current velocity for `look_ahead` seconds and steers around circles expanded by the agent radius; overlapping obstacles are avoided even at rest. |
| `ce_steering_follow_path()` | Seeks the current waypoint, advances `*waypoint` within `tolerance`, and arrives on the last waypoint. |

`ce_steering_apply()` clamps the force to `max_force`, adds
`force / mass * dt` to velocity, clamps speed to `max_speed`, advances position
and returns the new velocity. Non-finite forces are ignored and `dt` is clamped
to `>= 0`.

```c
ce_steering *steering = ce_steering_create();
ce_steering_agent_desc desc = ce_steering_agent_desc_default();
desc.position = ce_v2_make(-6.0f, 0.0f);
desc.wander_seed = 1234u;
int agent = ce_steering_add_agent(steering, &desc);

ce_v2 seek = ce_steering_seek(steering, agent, ce_v2_make(6.0f, 0.0f));
ce_steering_crowd_desc crowd = ce_steering_crowd_desc_default();
int neighbors = 0;
ce_v2 group = ce_steering_crowd(steering, agent, &crowd, &neighbors);
ce_v2 force = ce_v2_make(seek.x + group.x, seek.y + group.y);
ce_steering_apply(steering, agent, force, dt);
ce_steering_destroy(steering);
```

## Flow fields

Flow fields trade one integration pass for many cheap queries. They use the
existing `ce_navgrid` cells, costs, diagonal setting and corner-cut rule.

- `ce_navgrid_build_flow_field(grid, goal)` snaps the goal to the nearest
  walkable cell within `CE_NAV_SNAP_RADIUS` (32 cells), like
  `ce_navgrid_find_path()`, then runs a Dijkstra pass outward from the goal.
  It returns `false` for an invalid grid/goal or when no walkable cell is near.
- A grid stores one field at a time; building a new field replaces the old one.
- Mutating walkability, costs or movement rules invalidates the field;
  `ce_navgrid_clear()` and the `ce_navgrid_block_*()` helpers also invalidate
  it. Check `ce_navgrid_has_flow_field()`.
- `ce_navgrid_flow_field_cells()` reports how many cells can reach the goal.
- `ce_navgrid_flow_cost(grid, x, y)` returns the movement cost from a cell to
  the goal (`0` at the goal, negative for blocked, unreachable or invalid
  cells). Costs use cell-cost units: a default cardinal step costs 1 and a
  diagonal step costs sqrt(2); custom cell costs average across the step. They
  are not multiplied by `cell_size`.
- `ce_navgrid_flow_direction(grid, world, &direction)` returns `true` and a
  unit direction toward the best neighbouring cell. At the goal it writes
  `(0, 0)` and returns `true`. It returns `false` outside the grid, on
  blocked/unreachable cells or when no field exists.

```c
ce_navgrid *grid = ce_navgrid_create(32, 32, 1.0f);
ce_navgrid_set_walkable(grid, 10, 10, false);
if (ce_navgrid_build_flow_field(grid, ce_v2_make(28.5f, 6.5f))) {
    ce_v2 direction;
    if (ce_navgrid_flow_direction(grid, agent_position, &direction)) {
        /* direction points to the next cell on the way to the goal. */
        ce_steering_apply(steering, agent,
                          ce_v2_make(direction.x * 8.0f, direction.y * 8.0f), dt);
    }
}
```

Flow costs match the `g` costs used by the grid's A* search, so the two
pathfinding modes are consistent. The field itself stores no paths, smoothing
or agent avoidance; pair it with steering separation or local avoidance for
crowds.

## Limits

All four subsystems are runtime-only and are not serialized. The blackboard
has a fixed 128 entries, behavior trees have fixed 256 nodes (16 children per
node) and callback leaves, and steering has 256 agents with linear neighbour
scans and circle obstacle avoidance. Each navgrid holds one flow field at a
time and rebuilding it is an O(cells) pass. See the README Limitations section
for the full list.
