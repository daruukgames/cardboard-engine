# Cardboard Engine 1.0.0 Release Candidate 4

Fourth release candidate of the 1.0 line. All Alpha, Beta, RC1, RC2 and RC3
APIs, scene formats, save documents and demos keep working. RC4 adds an
AI and navigation toolkit: a typed blackboard, handle-indexed behavior trees,
2D steering behaviours and crowds, and Dijkstra flow fields over the existing
navigation grid. The host unit suite grows from 6,929 to 8,078 checks.

`CE_VERSION_STRING` remains `"1.0.0"`; `CE_VERSION_STATUS` is set to
`"1.0.0rc4"`.

## What is new in RC4

### Typed blackboard (`src/blackboard.c`)

- [x] `ce_blackboard` fixed-capacity store (`ce_blackboard_create()` /
  `ce_blackboard_destroy()`) holding up to `CE_BLACKBOARD_MAX_ENTRIES` (128)
  entries in insertion order.
- [x] Typed setters and getters for float, int, bool, `ce_v2`, `ce_v3` and
  string (`ce_blackboard_set_*` / `ce_blackboard_get_*`). Getters are
  type-strict and leave the output untouched on a type or key mismatch;
  non-finite numeric values and `NULL` strings are rejected.
- [x] Keys are case-sensitive, non-empty and up to
  `CE_BLACKBOARD_KEY_LENGTH - 1` (31) bytes. Strings are copied and truncated
  to `CE_BLACKBOARD_STRING_LENGTH - 1` (127) bytes. Setting an existing key
  replaces its value and type in place.
- [x] Introspection and mutation: `ce_blackboard_has()`,
  `ce_blackboard_type_of()`, `ce_blackboard_count()`,
  `ce_blackboard_key_at()` (insertion-order index),
  `ce_blackboard_remove()` (shifts later entries) and
  `ce_blackboard_clear()` (returns the removed count).

### Behavior trees (`src/behaviortree.c`)

- [x] `ce_bt` owns up to `CE_BT_MAX_NODES` (256) handle-indexed nodes. Nodes
  start detached, are linked with `ce_bt_add_child()` to at most one parent
  with up to `CE_BT_MAX_CHILDREN` (16) children, and the first node added
  becomes the root unless `ce_bt_set_root()` chooses another detached node.
  `ce_bt_node_name()` defaults to the kind name (31-byte names).
- [x] Tick API: `ce_bt_tick(tree, dt)` clamps negative/non-finite `dt` to zero,
  returns the root status and resumes `CE_BT_RUNNING` nodes where they left
  off. `ce_bt_tick_count()`, `ce_bt_node_status()`, `ce_bt_reset()` and
  `ce_bt_reset_node()` expose and reset runtime state; a tree can reference a
  `ce_blackboard` through `ce_bt_create()` / `ce_bt_blackboard()` without
  owning it.
- [x] Composites: `CE_BT_SEQUENCE`, `CE_BT_SELECTOR` and `CE_BT_PARALLEL`
  (configurable success threshold, 0 = every child must succeed; finished
  children are cached while the node runs). When a composite resolves, finished
  children keep their terminal status until the next run and `PARALLEL`
  cancels still-running children back to `IDLE`.
- [x] Decorators: `CE_BT_INVERT`, `CE_BT_REPEAT` (count >= 1 or -1, default 2),
  `CE_BT_RETRY` (attempts >= 1 or -1, default 3), `CE_BT_COOLDOWN`
  (post-completion skip in seconds), `CE_BT_TIMEOUT` (fails/resets a child
  running too long), and `CE_BT_FORCE_SUCCESS` / `CE_BT_FORCE_FAILURE`.
  `REPEAT` and `RETRY` finish at most one child execution per tick.
- [x] Leaves: `CE_BT_CONDITION` (callback returning bool) and `CE_BT_ACTION`
  (callback returning `ce_bt_status`), configured with
  `ce_bt_set_condition()` / `ce_bt_set_action()`; a missing or invalid callback
  fails cleanly.

### Steering agents (`src/steering.c`)

- [x] `ce_steering` world with up to `CE_STEERING_MAX_AGENTS` (256) 2D agents.
  Handles start at 1 and are never reused. Descriptors from
  `ce_steering_agent_desc_default()` cover position, velocity, `max_speed`,
  `max_force`, `mass`, `radius`, `slow_radius`, `wander_radius`,
  `wander_distance`, `wander_seed`, `layer` and `mask`; initial velocity is
  clamped to `max_speed`. Invalid descriptors are rejected.
- [x] Queries and setters: `ce_steering_agent_exists()`, `agent_count`,
  `agent_position/velocity` and `set_agent_position/velocity`.
- [x] Individual behaviours (all return a force clamped to `max_force` without
  mutating the agent): `ce_steering_seek()`, `flee`, `arrive` (scaled by
  distance / `slow_radius`), `pursue` and `evade` (lead = distance /
  `max_speed`, at least 0.25 s), and deterministic `wander` seeded per agent.
- [x] Layer/mask neighbour filtering: matching requires
  `(a.layer & b.mask) && (b.layer & a.mask)` both ways.
  `ce_steering_neighbors()` returns up to `CE_STEERING_MAX_NEIGHBORS` (64)
  nearest handles sorted by distance then handle.
- [x] Group behaviours: `ce_steering_separation()` (weighted radius overlap),
  `ce_steering_alignment()` (average neighbour velocity),
  `ce_steering_cohesion()` (neighbours' centre of mass) and
  `ce_steering_crowd()` (weighted sum using `ce_steering_crowd_desc`, clamped
  to `max_force`, optional neighbour count).
- [x] `ce_steering_avoid_obstacles()` avoids circle obstacles along the
  predicted travel path over `look_ahead` seconds, expanding obstacles by the
  agent radius; overlapping obstacles are avoided even at rest.
  `ce_steering_follow_path()` advances a waypoint cursor within `tolerance` and
  arrives on the final waypoint.
- [x] `ce_steering_apply()` clamps force to `max_force`, integrates
  `velocity += force / mass * dt`, clamps speed to `max_speed`, advances
  position and returns the new velocity. Non-finite forces are ignored and
  negative/non-finite `dt` is clamped to zero.

### Navgrid flow fields (`src/navgrid.c`)

- [x] `ce_navgrid_build_flow_field(grid, goal)` snaps the goal to the nearest
  walkable cell within `CE_NAV_SNAP_RADIUS` (32 cells), then runs one Dijkstra
  integration pass outward using the grid's cell costs, diagonal setting and
  corner-cut rule. Each grid stores one field at a time.
- [x] Queries: `ce_navgrid_has_flow_field()`,
  `ce_navgrid_flow_field_cells()` (cells that can reach the goal) and
  `ce_navgrid_flow_cost()` (movement cost to the goal in cell-cost units:
  default cardinal step 1, diagonal sqrt(2); negative for blocked, unreachable
  or invalid cells).
- [x] `ce_navgrid_flow_direction()` returns a unit direction toward the best
  neighbouring cell for a world position, `(0, 0)` at the goal, and `false`
  outside the grid, on blocked/unreachable cells or when no field exists.
- [x] Mutating walkability, costs or movement rules invalidates the field;
  `ce_navgrid_clear()` and the `ce_navgrid_block_*()` helpers also invalidate
  it.

### Documentation and other changes in this tree

- [x] New [docs/ai.md](ai.md) guide covering the blackboard, behavior trees,
  steering and flow fields; README feature list, gameplay example, layout table
  and limitations updated for RC4.
- [x] The tree also includes the standalone cloud viewer
  (`examples/cloud_view`) and the expanded [docs/rendering.md](rendering.md)
  cloud/render-state guide that landed after RC3.

## Compatibility

- All RC4 additions are additive and live in new public functions, types and
  constants appended to `include/cardboard.h` (plus the new flow-field
  declarations beside the existing navgrid API); existing signatures, struct
  fields and default behaviour are unchanged.
- New sources `src/blackboard.c`, `src/behaviortree.c` and `src/steering.c`
  are picked up automatically by the desktop library wildcard and the PS5
  `SOURCES` wildcard. The host test binary explicitly links the three new
  objects, and `src/navgrid.c` gains the flow-field implementation.
- Headless host checks: `make test` passes **8,078 unit checks** and **4,100
  render checks** (up from 6,929 unit checks in RC3). `make all` and
  `make ps5-syntax` pass. The four CPU-side RC4/navgrid files were also
  syntax-checked with `-DCE_PLATFORM_PS5 -fsyntax-only` against host headers.
- Unverified: no real PS5 hardware build was run (the PS5 SDK is not installed
  here), so the console build was only syntax-checked against host headers.
  The AI toolkit was verified by numeric unit tests; no playable AI demo scene
  was added, so steering/flow-field behaviour was not exercised in a full
  rendered game loop or tuned by eye.
- Known limits: blackboards are fixed at 128 entries with no change
  notifications or serialization; behavior trees are fixed at 256 nodes and
  callback-only leaves with no serialization, and `PARALLEL` uses a simple
  success threshold rather than per-child exit conditions; steering uses linear
  neighbour scans, 2D forces, circle obstacle avoidance and no agent-agent
  collision response beyond separation; each navgrid holds one flow field,
  rebuilds are O(cells), costs are cell-cost units (not scaled by `cell_size`),
  and fields provide per-cell directions without path smoothing or local
  avoidance. All RC4 state is runtime-only and not saved by the scene format.
