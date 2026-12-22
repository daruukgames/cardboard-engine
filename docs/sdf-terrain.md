# Procedural SDF terrain

`ce_sdf_terrain_*` builds terrain from an analytic signed distance field:
negative inside solid ground, positive in open air and zero on the surface.
The XZ footprint is `[-size_x/2, size_x/2] x [-size_z/2, size_z/2]` and Y
spans `[0, height]`. The field stays continuous at the bounds: query points
outside are clamped onto the bounds, the surface field is evaluated there, and
the larger of that value and the exact box distance is returned. Near the
footprint walls this reads as a cut face through solid ground; far outside it
approaches the box distance, so rays and gradients behave sensibly from any
direction. Solid ground fills the volume below the surface inside the bounds,
so the lower side and bottom faces are part of the zero set as well.

## Field generation

Start from `ce_sdf_terrain_desc_default()` or one of the presets
(`ce_sdf_terrain_desc_preset()`), then override fields and call
`ce_sdf_terrain_create()`:

```c
ce_sdf_terrain_desc desc = ce_sdf_terrain_desc_preset(CE_SDF_TERRAIN_MOUNTAINS);
desc.seed = 2026u;
desc.terrace_step = 3.0f;      /* optional stepped plateaus */
desc.island_falloff = 0.3f;    /* optional border falloff to the floor */
ce_sdf_terrain *terrain = ce_sdf_terrain_create(&desc);
```

Presets:

| Preset | Character |
| --- | --- |
| `CE_SDF_TERRAIN_HILLS` | Rolling fBm hills (64 x 64 x 32) |
| `CE_SDF_TERRAIN_MOUNTAINS` | Sharp ridged peaks up to 48 units |
| `CE_SDF_TERRAIN_ISLANDS` | Border falloff, mild ridging, small overhangs |
| `CE_SDF_TERRAIN_CANYONS` | Terraced plateaus with strong warp and overhangs |

The elevation field combines domain-warped layered value noise with a ridge
mix (`ridge_mix` 0 = rolling fBm, 1 = squared ridged peaks), optional stepped
terraces (`terrace_step`), and an island falloff mask that lowers the border
toward the elevation floor. An optional 3D fBm displacement (`overhang`,
`overhang_frequency`) perturbs the surface off the heightfield to carve
overhangs and caves. Elevation is clamped inside 2%..98% of `height` minus a
vertical margin of `min(overhang * amplitude, 45% of that band)`, so the
displacement can never push the surface into the top or bottom bounds face.

Out-of-range values are sanitized rather than rejected: dimensions must be
finite and positive (otherwise `ce_sdf_terrain_create()` returns `NULL`);
octaves clamp to 1..8, `ridge_mix` and `overhang` to 0..1, `warp` to 0..2,
`island_falloff` to 0..1, and `uv_tiling` falls back to 1 when not positive.
`voxel_size` 0 selects an automatic size; `skirt` defaults to on. Water is off
by default: `water_level <= 0` (or non-finite) disables it and leaves the
field unchanged, `water_bodies` clamps to 0..12, `water_depth` and `water_size`
fall back to automatic values when not positive, and an enabled `water_level`
is clamped into the usable elevation band above the floor margin.

## Queries

```c
float d = ce_sdf_terrain_distance(terrain, ce_v3_make(4.0f, 12.0f, -3.0f));
bool solid = ce_sdf_terrain_contains(terrain, point);
ce_v3 normal = ce_sdf_terrain_normal(terrain, point);   /* unit, toward air */
ce_v3 gradient = ce_sdf_terrain_gradient(terrain, point);

float surface_y;
if (ce_sdf_terrain_height_at(terrain, x, z, &surface_y)) { /* topmost surface */ }

ce_sdf_terrain_hit hit;
if (ce_sdf_terrain_raycast(terrain, origin, direction, 200.0f, &hit)) {
    /* hit.distance, hit.position, hit.normal */
}
```

`ce_sdf_terrain_gradient()` and `ce_sdf_terrain_normal()` use central
differences with an epsilon derived from `feature_size`. `height_at()` casts
down from the top of the bounds and returns the highest surface point, which
is deterministic and works with overhangs. `raycast()` sphere-traces the
continuous field: outside the bounds it steps exactly by the box distance,
above the surface inside the bounds it applies a conservative Lipschitz scale,
and sign-changing crossings are refined with bisection. Rays at or below a
side's surface elevation hit the cut face where the zero set meets the
footprint wall; rays flying above the terrain pass over the bounds without a
false box hit. An origin already inside solid ground hits at distance 0.
`ce_sdf_terrain_bounds()` returns the footprint/diorama AABB.

## Bodies of water

Water is opt-in through four descriptor fields:

| Field | Meaning |
| --- | --- |
| `water_level` | Water surface height in terrain space; `<= 0` disables water. Clamped into the usable elevation band. |
| `water_bodies` | Number of seeded basins to carve below `water_level` (clamped to 0..12). `0` leaves the field unmodified so only natural low ground is submerged. |
| `water_depth` | Maximum basin depth below `water_level`; `<= 0` selects an automatic depth (60% of the available band). |
| `water_size` | Nominal basin radius in world units; `<= 0` selects an automatic size from `feature_size` and the footprint. |

When carving is requested, basin centres are placed with a deterministic RNG
seeded from `desc.seed` and kept apart when space allows; if no separated
candidate fits after a bounded number of attempts, the most separated candidate
is used. Each basin only ever lowers ground: a smooth radial blend runs from the
basin floor up to the surrounding surface at the basin edge, and the floor is
clamped above the elevation floor. Because the field changes smoothly and the
Lipschitz bound adds the basin slope, `distance`, ray casts, `height_at` and
mesh extraction all see the carved terrain.

```c
ce_sdf_terrain_desc desc = ce_sdf_terrain_desc_preset(CE_SDF_TERRAIN_HILLS);
desc.seed = 2026u;
desc.water_level = desc.base_height - desc.amplitude * 0.22f;
desc.water_bodies = 3;       /* carve three lakes; 0 = natural low ground only */
ce_sdf_terrain *terrain = ce_sdf_terrain_create(&desc);

bool wet = ce_sdf_terrain_water_at(terrain, x, z, &depth); /* topmost surface < water_level */
float level = ce_sdf_terrain_water_level(terrain);
int bodies = ce_sdf_terrain_water_body_count(terrain);
ce_sdf_water_body body;
ce_sdf_terrain_water_body(terrain, 0, &body); /* bounds, area, max_depth, water_level */
```

Water covers an XZ point when it lies inside the footprint and the topmost
terrain surface is below `water_level` (so overhangs are classified by their
top surface, and exposed low land along the footprint edge is submerged too).
`ce_sdf_terrain_water_at()` reports depth as `water_level - surface_y`.

Connected bodies are found by sampling the topmost surface on an XZ grid
capped at 128 cells per axis and flood-filling submerged cells. The result is
cached on first use and returned in deterministic row-major scan order (not
sorted by size). `area` counts wet cells times cell area and `bounds` spans
their XZ cells with Y from the deepest sampled bed to `water_level`, so values
are approximate and very small puddles can be skipped. Natural depressions
count as bodies in addition to carved basins, so the body count is usually
larger than `desc.water_bodies`.

To render water, extract a closed volumetric mesh and draw it with
`ce_material_water()`:

```c
ce_sdf_mesh water;
if (ce_sdf_terrain_extract_water_mesh(terrain, &water)) {
    ce_mesh *water_mesh = ce_mesh_create(water.vertices, water.vertex_count,
                                         water.indices, water.index_count);
    ce_sdf_mesh_free(&water);
    /* Entity mesh = water_mesh, material = ce_material_water(),
     * entity position y = ce_sdf_terrain_water_level(terrain). */
}
```

Only grid cells with at least one submerged corner contribute water. The top
surface lies on local `y = 0` with `+Y` normals and UVs across `0..uv_tiling`;
an underside with `-Y` normals follows the submerged bed (lowered by a small
clearance and clamped above the terrain bounds floor), and vertical walls with
horizontal outward normals close the wet region where it meets dry land or the
mesh boundary. Interior shorelines close where the top and underside converge
at dry corners, and a wall edge with one dry endpoint collapses to the
waterline as a single triangle. Top faces, underside faces and walls are
emitted deterministically and oriented against their vertex normals.

Position the entity at `y = ce_sdf_terrain_water_level()`; the built-in water
shader reads that translation for its clip plane, planar reflection and
caustics. With `desc.skirt` enabled the grid is inset by one cell so it never
pokes through the Surface Nets cut walls; with `skirt` off it spans the full
footprint. `ce_sdf_terrain_create_water_mesh()` uploads the same mesh directly
(requires an OpenGL context). Both return false/`NULL` when water is disabled.

## Mesh extraction

```c
ce_sdf_terrain_extract_mesh(terrain, &cpu_mesh);   /* CPU arrays, free with ce_sdf_mesh_free() */
ce_mesh *mesh = ce_sdf_terrain_create_mesh(terrain); /* uploads with ce_mesh_create() */
```

Extraction runs Surface Nets over a voxel grid sized from `desc.voxel_size`
(automatic when 0; the automatic size also resolves overhang noise by capping
it at `0.25 / overhang_frequency`). Grids are coarsened automatically to stay
within 256 cells per axis and 2,000,000 samples. Each sign-changing cell
produces one vertex averaged from its edge crossings; sign-changing grid edges
join the four surrounding cells into quads, split into two triangles. Vertex
normals come from the field gradient, so shading is smooth without a normal
map, and UVs map the footprint across `0..uv_tiling`.

With `desc.skirt` enabled (the default) the open boundary loop on the four
footprint sides is continued down to `y = 0` by vertical skirt walls with
horizontal outward normals and matching UV tiling, so the diorama reads as a
solid cut block. Set `desc.skirt = false` for the bare surface. Triangles are
oriented against the SDF normals, and the bottom stays open either way.
`ce_sdf_terrain_extract_mesh()` is deterministic for a given descriptor and is
covered by the host tests.

## Demo

`./cebs run sdf-terrain` opens the showcase. `1`-`4` switch presets, `R` advances
the seed, mouse drag orbits, the wheel zooms, `H` toggles the HUD and `Escape`
exits. The HUD shows seed, mesh counts, build time, frame rate, the generated
water body count and level, and a preset legend with the active preset
highlighted. The demo always enables water (`water_bodies = 3`, level at 22% of
amplitude below `base_height`, automatic depth and size) and renders the
volumetric water mesh with `ce_material_water()`. CLI options: `--preset`, `--seed`,
`--voxel`, `--capture PATH`, `--size WxH`, `--frames N`, `--hidden`,
`--no-post` and `--msaa N` (MSAA defaults to 4; pass `--msaa 0` to disable).

## Tuning notes

- `feature_size` is the world size of the largest noise octave; smaller values
  add more, narrower hills and raise the Lipschitz bound used for ray tracing.
- Raise `octaves` for finer detail or `gain`/`lacunarity` to change how quickly
  detail fades.
- `warp` bends ridgelines and valley floors; very high values can fold the
  heightfield and stretch triangle shapes.
- Terraces narrow the transition around each riser into a soft cliff, leaving
  most of each step as a flat plateau.
- Overhang displacement is bounded in strength so the field stays usable for
  sphere tracing, but it is not an exact distance; expect slightly more ray
  steps and less precise `distance` magnitudes near deep caves.
- `voxel_size` 0 picks a resolution from the footprint, height, feature size
  and overhang frequency; explicit values are honored until the axis cap or
  sample budget forces coarsening.
- Leave `skirt` on for diorama-style meshes with closed sides. Disable it when
  you need only the terrain surface, for example to blend into another mesh.
- Set `water_level` relative to `base_height` and `amplitude` (for example
  `base_height - amplitude * 0.22f`) so the level sits in low ground across
  presets and seeds. Raise `water_depth` for deeper lakes or lower
  `water_bodies`/`water_size` when basins merge in small footprints. Water
  bodies are classified on a fixed 128-cell-per-axis grid, so tiny puddles on
  very large footprints may not be reported.
