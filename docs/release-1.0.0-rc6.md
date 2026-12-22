# Cardboard Engine 1.0.0 Release Candidate 6

Sixth release candidate of the 1.0 line, rebuilt around practical 3D features.
RC6 adds a GPU hair strand system, voxel grids with chunk streaming and GPU
greedy meshing, runtime shader loading with `#include` preprocessing, a 3D
waypoint navigation graph, physics collision layers and queries, static
triangle-mesh colliders, scene/renderer LOD, and input-map introspection,
rebinding and persistence. Scene JSON moves to version 3, prefabs gain the
`CEPREF03` hair layout, and Cardboard Workshop is simplified to five tabs.

The 2D gameplay modules introduced in RC5 (`ce_camera2d_*`,
`ce_physics2d_*`, `ce_navgrid_*`, `ce_steering_*`, `ce_tilemap_*`,
`ce_sprite_*` and `ce_spatial2d_*`) and their editor tabs were intentionally
removed in this remake; everything else remains source-compatible. The host
unit suite passes **8,799 checks** and the hidden-window render suite passes
**4,245 checks**.

`CE_VERSION_STRING` remains `"1.0.0"`; `CE_VERSION_STATUS` is set to
`"1.0.0rc6"` and `cebs.toml` reports `1.0.0-rc6`.

## What is new in RC6

### GPU hair strands (`src/hair.c`, `src/kernels/hair_*`)

- [x] `ce_material_hair(color)` returns a default material with
  `hair_enabled = true` and `hair.tint` set. `ce_hair_default()` fills
  `ce_hair_settings` with warm brown tint, wind `(1, 0, 0.35)`, density 420,
  length 0.18, thickness 0.008, taper 0.82, clump 0.45, clump scale 7, frizz
  0.38, flow 0.55, gravity 0.55, wind strength 0.35, roughness 0.38, 5 segments
  and seed 12345.
- [x] Any opaque mesh in the forward pass grows GPU ribbons: a compute shader
  samples roots by triangle area from a per-mesh CDF and writes packed strand
  descriptors into a shared SSBO, which the ribbon shader expands into
  multi-segment tapered strands. Strands support clumping, flow, frizz,
  gravity, wind, per-strand variation, Kajiya-Kay-style tangent lighting,
  directional shadow-map reception, up to four point lights and fog. Final
  colour is `material.tint * hair.tint`; strands discard below alpha 0.02.
- [x] `ce_hair_kernel` selects AUTO, GENERIC, ten AMD kernels (Vega GCN, RX
  Vega 8, Radeon 680M/760M, RX 6500 XT/6600/6600 XT/6700/6700 XT, RDNA3), ten
  NVIDIA kernels (GTX 1080/1080 Ti, RTX 3050/3050 Ti/3060/3060 Ti/3070/3080+,
  RTX 4060 Ti/4070+) and PS5 — 22 compute kernels in total.
  `ce_hair_detect_kernel()` maps a renderer/vendor string to a kernel,
  `ce_hair_kernel_name()` names it, and `ce_renderer_set_hair_kernel()` /
  `ce_renderer_hair_kernel()` set and read the requested kernel. AUTO falls
  back to the generic kernel when a specialized program fails to build.
- [x] Render stats expose `hair_draws`, `hair_strands`, `hair_kernel` and
  `hair_specialized`. Hair is forward-only: ignored when ray tracing is enabled,
  does not cast directional, GI or planar-reflection shadows, and water
  materials take precedence.
- [x] Fixed a multi-draw hazard on the shared strand SSBO: a
  `glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT)` now orders the ribbon draw's
  buffer reads before the next slot's compute dispatch overwrites the buffer.
  Without it, a later hair slot could draw its strands with an earlier slot's
  model matrix (a stray hair ring around whichever mesh was drawn first).
  Covered by the new render test `test_hair_multi_draw`, which fails without
  the barrier.
- [x] New `examples/hair_demo` showcase (`./cebs run hair`, capture action
  `./cebs run hair-capture` → `build/hair_capture.png`): coral sphere, teal
  capsule, lavender torus and amber box on a checker ground, with orbit/zoom
  and `1`–`4` kernel switching. The editor Inspector exposes a Hair strands
  toggle, colour, density, length, thickness, taper, clump, clump scale, frizz,
  flow, gravity, wind strength/direction, roughness, segments and seed.

### Voxel grids and streaming (`src/voxel.c`, `src/kernels/voxel_greedy.comp`)

- [x] Dense bounded 3D grids of 16-bit block ids (`ce_voxel_grid_*`, id 0 is
  air) with world/cell conversion, box and world-space sphere fills,
  deterministic fBm terrain filling, Amanatides-Woo DDA raycasts (hit cell,
  face normal, block, distance, world point), face-culled mesh extraction with
  outward normals and 0..1 face UVs, GPU mesh upload, world-space AABB overlap
  checks and X/Z/Y axis-separated swept AABB movement. Caps: 1024 cells per
  axis, 16,777,216 cells total.
- [x] Sparse `ce_voxel_world_*` chunk streaming: 16×16×16 chunks loaded and
  evicted around a focus inside a circular XZ view radius and fixed vertical
  range, nearest-first budgeted loading, optional generator callback, global
  get/set with neighbour dirty tracking, resident-only collision checks and
  cumulative load/evict stats.
- [x] `ce_voxel_gpu_mesher_*` runs one portable GLSL compute greedy-meshing
  kernel (no vendor variants) with a one-block neighbour halo for seamless
  chunk borders. It writes chunk-local `ce_vertex` meshes with block-unit UVs;
  the world owns and destroys them. Requires OpenGL 4.3+; rebuilds are render
  only (`ce_mesh_raycast()` returns false for GPU chunk meshes). See
  [docs/voxel.md](voxel.md).

### Runtime shader loading (`src/shaderloader.c`)

- [x] `ce_shader_sources_load()` reads a vertex/fragment file pair, expands
  recursive quoted `#include "file"` directives (including-file directory
  first, then optional `include_dirs`, up to 16 nested levels, cycles
  rejected), honors `#pragma once`, strips UTF-8 BOMs and normalizes CRLF.
  `ce_shader_load()` / `ce_shader_load_ex()` compile and link GLSL from disk;
  `ce_shader_reload()` builds the replacement first and keeps the previous
  program and uniform cache if compilation fails. Language detection rejects
  mixed stages; HLSL/Cg sources are rejected at runtime with a pointer to
  `tools/hlsl2glsl.py`.

### 3D navigation and physics

- [x] `ce_navgraph_*` replaces the removed 2D navgrid: up to 256 nodes and
  1024 directed edges, persistent node handles, directed or atomic
  bidirectional edges (zero/non-positive cost uses Euclidean distance), nearest
  node lookup and A* pathfinding with an admissible scaled Euclidean heuristic.
- [x] Physics bodies gain `layer`/`mask` collision filters (default layer 1,
  mask `0xFFFFFFFF`), readable and editable with `ce_physics_body_filter()` /
  `ce_physics_set_body_filter()`. The world adds filtered raycasts
  (`ce_physics_raycast()`) and sphere/box overlap queries (fixed-capacity
  output, triggers excluded, ground treated as layer 1), and the kinematic
  capsule character controller has configurable filters
  (`ce_character_controller_set_filter()`).
- [x] Static triangle-mesh colliders (`CE_BODY_MESH`): descriptors reference
  `mesh_vertices` / `mesh_indices`, copied at creation (up to 65,536 vertices
  and 196,608 indices). Colliders are static-only (mass ≤ 0), solid,
  non-trigger geometry tested by brute force against dynamic bodies, the
  character controller, raycasts and overlap queries. They are runtime-only
  and not serialized.

### Scene LOD (`src/scene.c`, `src/renderer.c`)

- [x] Entities can register up to `CE_SCENE_MAX_LOD_LEVELS` (4) meshes with
  `ce_scene_set_lod()` (base mesh first, non-negative non-decreasing distances)
  and query/clear them with `ce_scene_clear_lod()`,
  `ce_scene_lod_level_count()`, `ce_scene_lod_select()`,
  `ce_scene_lod_selected()` and `ce_scene_lod_mesh()`. Selection uses distance
  to the entity origin with threshold hysteresis.
- [x] The renderer selects the level once per frame and uses it for opaque,
  transparent and water passes, directional shadows, GI, planar reflections and
  hair, while bounds and picking keep the base mesh; instanced batches ignore
  LOD. Stats add `lod_entities` and `lod_draws`. LOD is runtime-only.

### Input-map introspection and persistence (`src/inputmap.c`)

- [x] `ce_input_map_binding_at()`, `ce_input_map_binding_count()`,
  `ce_input_map_set_binding()`, `ce_input_map_remove_binding()`,
  `ce_input_map_find_conflict()` and `ce_input_map_rebind()` inspect, edit and
  rebind actions with conflict detection.
- [x] `ce_input_map_serialize()` / `ce_input_map_deserialize()` round-trip the
  whole map (actions, bindings and order, scales, deadzones, haptics and
  trigger feedback) as a versioned text document;
  `ce_input_map_save()` / `ce_input_map_load()` persist it atomically through
  `<path>.tmp` + rename. Malformed or incompatible documents leave the map
  unchanged; live input state is not serialized.

### Scene format, prefabs and editor

- [x] Scene JSON version 3 (`cardboard-scene` v3) stores CPU instance
  transforms (`"instances": {"mesh", "transforms"}`), material hair settings
  and physics collision layers/masks. v1 and v2 documents still load; static
  mesh colliders remain runtime-only.
- [x] Prefab snapshots use `CEPREF03` whenever an item has hair enabled (and
  always include the per-item instance section), carrying the hair fields.
  `CEPREF01` and `CEPREF02` snapshots still load.
- [x] Cardboard Workshop returns to a single-row five-tab panel —
  **Inspector**, **World**, **Assets**, **Animate** and **Python** — dropping
  the RC5 Gameplay, 2D, AI, Audio and Events tabs. Mesh, material, hair,
  light, physics-body, emitter, motion and tag editing stay in the Inspector;
  the World, Assets, Animate and Python tabs are unchanged apart from the 2D
  and navgrid/steering hooks. The editor remains desktop-only.

### Documentation and other changes

- [x] Added [docs/voxel.md](voxel.md), expanded
  [docs/rendering.md](rendering.md) with Scene LOD and GPU hair sections, and
  updated [docs/ai.md](ai.md) for the 3D navgraph and
  [docs/scripting-and-shaders.md](scripting-and-shaders.md) for runtime shader
  loading.
- [x] README feature list, demo commands, editor description, limitations,
  layout table and release table updated for RC6; `docs/cebs.md` version bumped.
- [x] `tools/embed_hair_kernels.py` and `tools/embed_voxel_kernels.py` generate
  `src/hair_kernels.h` and `src/voxel_kernels.h` (checked in and declared as
  `hair-kernels` / `voxel-kernels` generators in `cebs.toml`). `Makefile.ps5`
  lists both generated headers plus `src/shader_prefabs_gen.h` as object
  dependencies.

## Compatibility

- All additions other than the 2D removal are additive public functions, types
  and constants; existing 3D signatures and defaults are unchanged.
- Removed APIs: `ce_camera2d_*`, `ce_physics2d_*`, `ce_navgrid_*`,
  `ce_steering_*`, `ce_tilemap_*`, `ce_sprite_*` and `ce_spatial2d_*`, together
  with their sources (`src/camera2d.c`, `src/navgrid.c`, `src/physics2d.c`,
  `src/spatial.c`, `src/sprite.c`, `src/steering.c`, `src/tilemap.c`), tests,
  docs and editor panels. Code using them should migrate to the 3D physics
  world, `ce_navgraph_*`, the batcher and the input map.
- New sources `src/hair.c`, `src/voxel.c`, `src/navgraph.c` and
  `src/shaderloader.c` are picked up by the desktop wildcard and the PS5
  `SOURCES` wildcard. Device kernels are embedded through the generated headers
  (run the two Python generators after editing anything under
  `src/kernels/`).
- Headless host checks: `./cebs --plain run test` passes **8,799 unit checks**
  (including the new mesh-collider, LOD and input-map persistence tests) and
  **4,245 render checks** (including hair single-draw, multi-draw regression,
  GPU shader loader, voxel GPU meshing and LOD renderer checks).
  `./cebs --plain build all` succeeds. `hair-capture`, `editor-capture` and
  `arcade-capture` render successfully.
- PS5: `physics.c`, `scene.c`, `renderer.c`, `inputmap.c`, `scene_json.c`,
  `prefab.c`, `gfx.c`, `hair.c`, `voxel.c`, `navgraph.c` and `shaderloader.c`
  pass `-DCE_PLATFORM_PS5 -fsyntax-only` against host headers.
- Unverified: no real PS5 hardware build was run (the PS5 SDK is not installed
  here). GPU hair was run on the local AMD Radeon/radeonsi GPU, where AUTO chose
  the specialized AMD RX Vega 8 kernel; the NVIDIA kernels, the PS5 kernel and
  the other AMD variants were compiled but not executed on their hardware.
  Generic-kernel hair, the GPU voxel mesher and shader loading were exercised in
  the hidden-window render tests. Editor changes were checked through
  `editor-capture` and the host/unit tests rather than interactive input.

## Known limits

- Hair is forward-only, does not appear in ray-traced output or cast shadows,
  regenerates its shared strand buffer each frame, and strands discard below
  alpha 0.02. Water takes precedence over hair on mixed materials.
- Voxel chunks are fixed 16×16×16 cubes with no LOD, background threads or
  serialization; generation and GPU meshing run synchronously, GPU chunk meshes
  have no CPU copy for picking, and greedy merging is per 2D slice rather than
  arbitrary 3D boxes. Dense-grid collision is limited to AABB overlap and swept
  movement. See [docs/voxel.md](voxel.md#limits).
- `CE_BODY_MESH` colliders are static-only, brute-force tested and
  runtime-only; convex bodies do not rotate and joints are not serialized.
- Navigation graphs are waypoint-only (no navmesh generation, line-of-sight
  checks or path smoothing) and use a linear open-set scan in A*.
- Scene LOD is runtime-only, referenced rather than copied, ignores instanced
  batches for selection and stores only up to four levels.
- Input-map persistence covers the map definition, not live down/pressed/value
  state; loading does not create parent directories.
- The standalone editor is desktop-only and its physics bodies, particle
  emitters, animation clips/players and prefabs remain session data rather
  than scene JSON content.
