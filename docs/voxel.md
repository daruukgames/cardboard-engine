# Voxel grids

The voxel module has two layers:

- `ce_voxel_grid_*`: a dense, bounded 3D grid of `uint16_t` block ids for
  editing, raycasting and collision in a fixed region.
- `ce_voxel_world_*` / `ce_voxel_chunk_*`: sparse 16 x 16 x 16 chunks streamed
  around a focus point, with optional procedural generation and GPU compute
  greedy meshing.

Id `0` (`CE_VOXEL_EMPTY`) is air; every other id is solid. Cell `(x, y, z)` in
a dense grid spans the world-space box

    [origin + (x, y, z) * voxel_size, origin + (x + 1, y + 1, z + 1) * voxel_size]

Each dense grid axis is capped at `CE_VOXEL_MAX_DIM` (1024) cells and the whole
grid at `CE_VOXEL_MAX_CELLS` (16,777,216 cells, 32 MiB of block storage).

## Dense grids

Start from `ce_voxel_grid_desc_default()` (16 x 16 x 16, voxel size 1, origin
at zero) and override fields:

```c
ce_voxel_grid_desc desc = ce_voxel_grid_desc_default();
desc.width = 32;
desc.height = 16;
desc.depth = 32;
desc.voxel_size = 0.5f;
desc.origin = ce_v3_make(-8.0f, 0.0f, -8.0f);
ce_voxel_grid *grid = ce_voxel_grid_create(&desc);
```

`ce_voxel_grid_create()` rejects non-positive or out-of-range dimensions,
non-finite/non-positive voxel sizes, non-finite origins and grids above the cell
cap. Free the grid with `ce_voxel_grid_destroy()`.

| Function | Purpose |
| --- | --- |
| `ce_voxel_get` / `ce_voxel_set` | Read or write one cell (bounds checked; out-of-bounds reads return air). |
| `ce_voxel_is_solid` | True for a non-empty in-bounds cell. |
| `ce_voxel_fill` | Fill the whole grid with one block id. |
| `ce_voxel_fill_box` | Fill a clipped box given a minimum cell and a cell count per axis. |
| `ce_voxel_fill_sphere` | Write cells whose centres lie inside a world-space sphere. |
| `ce_voxel_fill_terrain` | Clear the grid and build a 4-octave fBm heightmap column by column. |
| `ce_voxel_world_to_cell`, `ce_voxel_cell_min`, `ce_voxel_cell_center` | Convert between cell indices and world space. |
| `ce_voxel_is_solid_at`, `ce_voxel_aabb_overlaps_solid` | World-space solid queries. |

Fill functions write every in-bounds cell in their region without comparing the
previous value and return the number of cells written. Passing `CE_VOXEL_EMPTY`
to a fill erases cells.

`ce_voxel_fill_terrain(grid, seed, base_level, amplitude, frequency, block)`
clears the grid first and fills each XZ column from `y = 0` up to a height in
`[base_level, base_level + amplitude]` derived from `ce_noise2` at
`(x * frequency, z * frequency)`. The same inputs always produce the same grid.

## Raycasting and dense-grid collision

`ce_voxel_raycast()` traverses the grid with Amanatides-Woo DDA. The direction
is normalized internally, `max_distance` is in world units, and the hit reports
the entered cell, the integer face normal, the block id, the distance along the
normalized ray and the world-space hit point:

```c
ce_voxel_hit hit;
if (ce_voxel_raycast(grid, origin, direction, 64.0f, &hit)) {
    /* hit.x, hit.y, hit.z, hit.block, hit.distance, hit.position */
    /* hit.normal_x, hit.normal_y, hit.normal_z */
}
```

A ray whose origin starts inside a solid cell hits at distance 0 with a zero
normal. Pass `NULL` for `hit` to test occlusion only. Out-of-bounds reads are
air, so rays only hit cells inside the grid.

`ce_voxel_aabb_overlaps_solid(grid, min, size)` tests a world-space AABB against
solid cells. `ce_voxel_move_aabb(grid, min, size, delta, &hit_x, &hit_y, &hit_z)`
moves an AABB by `delta`, resolving collisions one axis at a time in X, Z, Y
order. It returns the resolved minimum corner and sets each hit flag when that
axis was stopped by solid geometry. Cells outside the grid count as open air,
so the AABB is never clamped to the grid bounds.

## CPU mesh extraction

`ce_voxel_extract_mesh()` emits one quad per exposed solid-cell face (a face is
exposed when the neighbouring cell is air or outside the grid). Faces are not
greedy-merged. Each quad has four vertices with an axis-aligned unit normal and
0..1 UVs; triangles wind counter-clockwise when viewed from outside.

```c
ce_voxel_mesh mesh;
if (ce_voxel_extract_mesh(grid, &mesh)) {
    /* mesh.vertices / mesh.vertex_count, mesh.indices / mesh.index_count */
    ce_voxel_mesh_free(&mesh);
}
ce_mesh *gpu_mesh = ce_voxel_create_mesh(grid); /* needs a GL context */
```

`ce_voxel_extract_mesh()` returns false and zeroes `out` for an empty grid or on
allocation failure. `ce_voxel_create_mesh()` uploads through `ce_mesh_create()`
and needs a current OpenGL context.

## Chunk streaming

Streamed worlds divide the infinite voxel grid into fixed
`CE_VOXEL_CHUNK_SIZE` (16) cubed chunks of `uint16_t` blocks. World block
coordinates `(x, y, z)` map to chunk
`(floor_div(x, 16), floor_div(y, 16), floor_div(z, 16))` and local coordinates
in `0..15` (negative block coordinates use floor division). The world-space
minimum corner of block `(0, 0, 0)` is `desc.origin`.

```c
static void generate_chunk(ce_voxel_chunk *chunk, void *user)
{
    /* Populate with ce_voxel_chunk_set() / ce_voxel_chunk_fill(). */
}

ce_voxel_world_desc desc = ce_voxel_world_desc_default();
desc.voxel_size = 1.0f;
desc.view_radius = 6;          /* XZ chunks, 0..CE_VOXEL_WORLD_MAX_VIEW */
desc.min_chunk_y = 0;
desc.max_chunk_y = 3;
desc.generator = generate_chunk;
desc.generator_user = NULL;

ce_voxel_world *world = ce_voxel_world_create(&desc);
ce_voxel_world_update(world, player_position, 4); /* load up to 4 chunks */
```

`ce_voxel_world_update(world, focus, load_budget)` evicts chunks outside the
circular XZ view radius or vertical chunk range, then loads missing chunks
nearest-first (XZ ring distance, then vertical proximity) up to `load_budget`.
A `load_budget <= 0` fills the whole view in one call. Newly loaded chunks call
`desc.generator` (if set) after starting as all air. Loading or evicting a
chunk marks resident face-neighbours dirty so seams remesh.

| Function | Purpose |
| --- | --- |
| `ce_voxel_world_update` | Stream load/evict around a world-space focus; returns chunks newly loaded. |
| `ce_voxel_world_find_chunk` / `ce_voxel_world_ensure_chunk` | Look up a resident chunk or load one immediately. |
| `ce_voxel_world_get` / `ce_voxel_world_set` | Global block read/write. `set` requires a resident chunk and dirties crossed border neighbours. |
| `ce_voxel_world_get_at` | World-position block read (resident chunks only). |
| `ce_voxel_world_aabb_overlaps_solid` | AABB overlap against resident chunks (missing chunks are air). |
| `ce_voxel_chunk_*` | Chunk coordinates, local get/set/fill, origin and world-space bounds. |
| `ce_voxel_world_get_stats` | Resident/dirty counts and cumulative loaded/evicted totals. |

Worlds are bounded to `CE_VOXEL_WORLD_MAX_VIEW` (32) chunk radius,
`CE_VOXEL_WORLD_MAX_LAYERS` (64) vertical layers and
`CE_VOXEL_WORLD_MAX_CHUNKS` (65,536) resident chunks. Use
`ce_voxel_world_position_to_chunk()` / `ce_voxel_world_block_to_chunk()` for
coordinate conversion.

## GPU compute greedy meshing

One portable GLSL compute shader (`src/kernels/voxel_greedy.comp`, embedded in
`src/voxel_kernels.h`) handles every GPU. There are no vendor- or
architecture-specific meshing kernels and no compiler-extension branches. It
requires an OpenGL 4.3+ compute context; `ce_voxel_gpu_mesher_create()` returns
`NULL` (with a log message) when shader compilation/linking fails.

The dispatch runs 16 slice workgroups per axis and face direction. Each 16 x 16
workgroup masks exposed faces in one chunk slice and thread 0 greedily merges
equal block ids into rectangles, emitting quads into shader storage buffers.
Resident neighbour chunks supply a one-block padded halo, so faces at chunk
borders cull seamlessly.

```c
ce_voxel_gpu_mesher *mesher = ce_voxel_gpu_mesher_create();
ce_voxel_world_update(world, focus, 4);
ce_voxel_world_sync_meshes(world, mesher, 2); /* rebuild up to 2 dirty chunks */

ce_mesh *mesh = ce_voxel_world_chunk_mesh(world, cx, cy, cz);
if (mesh != NULL) {
    ce_v3 origin = ce_voxel_chunk_origin(ce_voxel_world_find_chunk(world, cx, cy, cz));
    /* draw with model = translate(origin) */
}
ce_voxel_gpu_mesher_destroy(mesher);
```

- Output vertices match `ce_vertex` (32 bytes: position, normal, UV) and are in
  **chunk-local** coordinates; place the mesh at the chunk origin.
- Normals are axis-aligned outward and triangles wind counter-clockwise when
  viewed from outside. Greedy UVs span `0..width` / `0..height` in block units
  so textures tile per block.
- `ce_voxel_world_sync_meshes(world, mesher, max_chunks)` rebuilds dirty chunks
  in resident order (`max_chunks <= 0` rebuilds all) and clears their dirty
  flags. Empty chunks clear their dirty flag and own no mesh.
- `ce_voxel_world_gpu_mesh_chunk()` rebuilds one chunk immediately and replaces
  its mesh; the world owns all chunk meshes and destroys them on eviction or
  `ce_voxel_world_destroy()`.
- GPU chunk meshes are render-only (no CPU vertex/index copy), so
  `ce_mesh_raycast()` returns false for them.

## Limits

- Dense grids remain dense and bounded (1024 cells per axis, 16,777,216 cells
  total); use `ce_voxel_world` for sparse loading, not huge dense grids.
- Streamed chunks are fixed 16 x 16 x 16 cubes with no LOD, background
  threading or persistence/serialization; generation runs synchronously when a
  chunk loads. Missing chunks read as air. `ce_voxel_world_aabb_overlaps_solid`
  is the only world-space collision helper; swept movement is on dense grids.
- GPU greedy meshing merges rectangles per 2D slice, not arbitrary 3D boxes.
  Meshes are chunk-local, have no CPU copy for picking, and need GL 4.3+.
- Block ids are plain `uint16_t` values with no built-in material or texture
  lookup. CPU dense-grid mesh UVs span 0..1 per face; GPU greedy UVs span block
  units.
- `ce_voxel_fill_terrain()` produces solid columns only (no caves or overhangs).
- DDA traversal stops at the dense grid boundary; it does not continue through
  an unbounded world.
