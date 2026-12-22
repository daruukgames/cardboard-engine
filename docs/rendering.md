# Rendering: materials, shadows, clouds, GI and post-processing

Cardboard Engine uses a forward mesh pass with per-material render state, one
fitted directional shadow map, an optional ray marched cloud deck with an
independent high-altitude cirrus/cirrocumulus layer, optional reflective-shadow-map
diffuse GI, and optional MSAA and full-screen post
passes. The renderer owns the GL state and resets it at the start of every
frame.

## Render state and material passes

Every `ce_material` carries a `ce_render_state` with depth testing/writing, the
depth function, stencil test/function/reference/masks/operations, blend mode and
face culling. `ce_material_default()` enables depth testing and writing,
back-face culling and CCW front faces, and disables stencil and blending. Use
`ce_render_state_default()` when you need the same defaults for a custom draw;
`ce_render_state_apply(state)` applies a state or restores the defaults when
passed `NULL`.

Fog is distance based by default. `ce_renderer_set_height_fog(height, falloff)`
switches the mesh shader to exponential height fog: density is multiplied by
`exp(-falloff * (world_y - height))` and integrated analytically along the view
ray, so mist can pool near the ground while tall or distant-above geometry
stays clear. `falloff = 0` (the default) restores uniform fog.

The mesh pass is split into three groups:

- materials with `state.blend == CE_BLEND_NONE` render first in scene order;
  if any visible water material has `reflection > 0`, one half-resolution
  planar reflection pass of the opaque geometry above the nearest water plane
  runs after opaque geometry and contact shadows;
- water materials (`water_enabled`) render next, sorted back-to-front, through
  the dedicated water shader described under [Water](#water);
- materials with alpha, additive or multiply blending are collected, sorted
  back-to-front by their world-space bounding centres, and rendered after
  opaque geometry, contact shadows and water. Their depth writes are forced off
  so they do not hide later transparent surfaces.

Available blend modes are `CE_BLEND_NONE`, `CE_BLEND_ALPHA`,
`CE_BLEND_ADDITIVE` and `CE_BLEND_MULTIPLY`. Stencil/depth/cull state is applied
per material, so one scene can combine stencil masks, two-sided props and
different depth functions without custom draw code. `ce_cull_mode` supports
`CE_CULL_NONE`, `CE_CULL_BACK` and `CE_CULL_FRONT`; `front_face_ccw` selects the
winding convention.

## Framebuffers and anti-aliasing

`ce_framebuffer_create(width, height, depth)` keeps the simple RGBA8 + optional
depth form. `ce_framebuffer_create_ex()` takes a `ce_framebuffer_desc` with
depth, stencil and `samples` fields. Requested sample counts are clamped to the
driver's `GL_MAX_SAMPLES`; a target that cannot be completed falls back to a
non-MSAA target. MSAA targets use a multisampled colour renderbuffer and a
separate resolve framebuffer whose colour texture is available through
`ce_framebuffer_texture()`. `ce_framebuffer_resolve()` performs the blit, and
`ce_framebuffer_read_pixels()` resolves automatically. Stencil and depth
availability are exposed by the getters. Materials that enable stencil testing
need a target with a stencil attachment (or a default framebuffer with stencil
bits).

`ce_renderer_set_msaa_samples(renderer, 2/4/8)` requests MSAA for the scene
target; 0 or 1 disables it. The renderer allocates an offscreen scene target
when either post-processing or MSAA is active, resolves MSAA before FXAA, and
blits the resolved colour to the caller's framebuffer when post is disabled.
`ce_renderer_msaa_samples()` returns the requested count and
`ce_render_stats.msaa_samples` reports the effective count after driver
clamping. FXAA remains the default post pass and can be combined with MSAA.

## Cubemaps and instancing

`ce_cubemap_create()` uploads six faces (+X, -X, +Y, -Y, +Z, -Z) as an RGBA8
cube texture; `ce_cubemap_load()` loads the same faces from TGA or PNG files.
`ce_shader_set_cubemap()` binds one to a `samplerCube`, and
`ce_renderer_set_skybox()` uses one as the sky. Passing `NULL` restores the
procedural paper backdrop.

`ce_instances_create(mesh, transforms, count)` builds a reusable batch of model
matrices and `ce_scene_set_instances()` attaches it to an entity. The batch is
drawn with `glDrawElementsInstanced`, its transforms are relative to the
entity transform, and its aggregate bounds are used for frustum and shadow-fit
testing. The CPU packs each batch's model matrix together with its
inverse-transpose normal matrix, so lit and RSM vertex shaders combine the
entity and instance normal matrices instead of inverting per vertex.
`ce_instances_update()` replaces both in place. The mesh must outlive the
batch. Prefabs capture and instantiate instance batches too: instantiation
builds a fresh CPU batch from the captured transforms, and prefab saves use
`CEPREF02` (keeping `CEPREF01` when no entity has instances) to store the
instance mesh name and transforms; loading accepts both versions.

## Directional shadow map

- The map is a 2048² `GL_DEPTH_COMPONENT24` texture with compare sampling,
  `GL_CLAMP_TO_BORDER`, and a 3×3 PCF lookup. Setting
  `ce_renderer_set_shadow_softness()` above 0 switches the mesh shader to
  contact-hardening PCSS: a 4-tap blocker search estimates the average blocker
  depth, converts the receiver-to-blocker gap into a penumbra width, and runs
  an 8-tap rotated Poisson PCF kernel; contact points stay crisp while distant
  casters spread and peter-panning is avoided by the blocker early-out.
  Softness 0 keeps the original 3×3 PCF look.
- Every frame the renderer recomputes a **light-space orthographic fit** from all
  eligible casters. The fit uses each caster's world bounding sphere, projects
  those spheres into light view space, and adds padding before building the
  orthographic bounds. It is not a stale world-space AABB: adding, removing,
  moving, or toggling casters and moving the sun all rebuild it.
- The fit keeps a conservative near/far depth range so floor receivers are
  inside the orthographic volume, while the tight X/Y bounds keep texel density
  high when casters are spread across a large scene.
- The shadow pass renders with front-face culling and polygon offset. Bias is
  expressed in normalized light-clip depth and is derived from the actual texel
  footprint and the fit's depth range.
- Casters are selected by the scene's `casts_shadow` flag (default true). The
  shadow pass draws all eligible casters in the fit; it does not apply the
  camera frustum, because an off-camera caster can still cast a visible shadow.
- Large receivers such as floors and backdrops should be marked with
  `ce_scene_set_shadow_caster(scene, entity, false)`.

`ce_renderer_set_shadows_enabled(renderer, false)` skips the shadow render and
clears the shadow contribution for that frame. Enabling it again rebuilds the
fit from the current scene.

## Alpha and transparency

The main mesh shader discards samples whose texture alpha times `tint.w` falls
below `alpha_cutoff`; blended materials output the surviving alpha. Materials
with `state.blend != CE_BLEND_NONE` take the sorted transparent pass described
above. Opaque materials write alpha 1 so their final framebuffer alpha is not
affected by texture alpha.

The directional shadow depth pass samples the material's albedo texture when
`alpha_cutoff > 0` and discards shadow texels whose texture alpha times
`tint.w` falls below the cutoff, so alpha-cutout props cast perforated shadows
that match their visible silhouette. Cutout casters are drawn without face
culling in the depth pass so single-sided cards and the near face of cutout
shapes still occlude; solid casters keep the acne-safe front-face culling.
Alpha-cutout materials are also part of the fitted shadow volume and of the
reflective shadow map's source set.

The depth pass has no blending, so materials are excluded automatically from
the directional shadow map when either of these is true:

- `ce_material.tint.w < 0.999` (a semi-transparent material);
- `state.blend != CE_BLEND_NONE` (a blended material);
- `water_enabled` (water surfaces, which are never shadow casters).

Use `ce_scene_set_shadow_caster(false)` for any other geometry that should not
cast. The reflective shadow map remains solid-only for opaque materials and
uses the same discard for cutout sources; blended materials are excluded from
both passes.

Contact/blob shadows are a separate optional pass and are not affected by the
directional shadow rules.

## Water

Any material with `water_enabled` set is drawn by a dedicated forward water
shader instead of the lit mesh shader. Build one with `ce_material_water()` and
tune the `material.water` (`ce_water_settings`) fields afterwards:

```c
ce_material water = ce_material_water();
water.water.shallow_color = ce_color_make(0.08f, 0.39f, 0.42f, 1.0f);
water.water.deep_color = ce_color_make(0.02f, 0.09f, 0.24f, 1.0f);
water.water.clarity = 2.0f;       /* absorption distance in world units */
water.water.wave_strength = 0.7f; /* normal perturbation, 0..2 */
ce_scene_set_mesh(scene, entity, plane_mesh, &water); /* normal facing +Y */
```

`ce_water_default()` returns the defaults: teal shallow and navy deep colours,
`clarity = 2`, `wave_scale = 1`, `wave_strength = 0.6`, `wave_speed = 1`,
`refraction = 0.025`, `dispersion = 1`, `reflection = 1`, `foam = 0.35`,
`specular = 1` and `caustics = 1`. The renderer clamps every value, so
`reflection = 0` turns Fresnel reflection and the planar mirror pass off,
`dispersion = 0` gives colour-matched refraction, `caustics = 0` disables
focused sunlight under water, and `wave_speed = 0` freezes the surface.
`wave_scale` multiplies every wave frequency (higher values give smaller
ripples); `clarity` is the distance over which light is absorbed, so small
values give opaque, murky water. Use `ce_mesh_plane_grid()` for the surface
when real displaced waves are wanted; a plain `ce_mesh_plane()` is four
vertices, so the vertex shader moves it as a single tilted sheet while the
fragment shader still shades ripples.

The shader is still one forward draw with no normal-map or noise-texture
fetches:

- **Waves**: seven deep-water trains from long swell to capillary ripple, each
  with a closed-form gradient (`cos` of direction × frequency − dispersion ×
  time). The water vertex shader integrates the same trains into a height
  field and applies that height to every vertex by `wave_strength`, so a
  closed water volume (top, sides and underside) rises and falls as one body
  and `ce_mesh_plane_grid()` shows real swell and silhouette changes at the
  horizon. The fragment shader adds the gradient to the interpolated normal
  only on upward-facing free-surface faces (`base_normal.y > 0.5`); horizontal
  and downward faces keep their base normal and skip wave gradients, ripple
  normals, refraction offset and planar reflection, with Fresnel and sun glint
  reduced so they read as a water cross-section rather than a mirror. A second
  band of five fine ripple trains (24–81 rad per unit) shades normals only and
  fades with view distance, breaking reflections and the sun glint into
  sparkle without aliasing the horizon.
- **Refraction, dispersion and absorption**: the refracted bed colour is
  sampled at a screen-space offset scaled by the surface normal and the view
  depth, with a depth test that rejects samples in front of the water. Red and
  blue sample slightly further out along that offset (`dispersion` 0..1) and
  sharp edges under the surface split into colour fringes. Light is attenuated
  per channel by Beer-Lambert extinction (`exp(-thickness * sigma)` with red
  absorbed fastest), so shallow water keeps the bed's own colours while deeper
  water shifts toward `deep_color`. In-scattered light blends from
  `shallow_color` to `deep_color` and is lit by the sun (shadowed) and ambient,
  so the water body responds to the scene lighting instead of sitting flat.
- **Reflection**: Fresnel blends a base sky reflection (cubemap when one is
  set, otherwise the renderer's backdrop gradient and a soft sun halo) with a
  planar mirror image. The mirror pass renders every opaque object above the
  nearest visible water plane at half resolution from a camera reflected across
  the plane, clipping geometry below the water with `CLIP_DISTANCE0`, and
  stores alpha 0 in uncovered sky pixels. The water shader shifts the lookup
  slightly with the wave normal, picks a logarithmic mip level from view
  distance and wave strength so nearby reflections stay crisp while far ones
  blur, and fills uncovered pixels with the analytic sky.
- **Caustics**: submerged opaque geometry receives focused sunlight derived
  from the curvature of five ripple trains matching the water field. The focus
  gain concentrates light into moving filaments, fades with depth, and is
  driven by the nearest visible water plane's height and `caustics` (0..2).
  Only geometry inside that water mesh's transformed XZ footprint receives
  caustics, so objects beside a finite pond or diorama (and cut walls outside
  the water) stay normally lit. Caustics multiply the sun's diffuse term
  before shadows, so they only show where direct sun lands on the submerged
  surface.
- **Foam and glint**: a moving sine-ripple mask breaks foam into lobes where
  the water depth above the bed falls below a `foam`-controlled width. The sun
  glint is a tight sparkle lobe plus a wider sheen, both masked by the
  directional shadow map and softened with distance so far highlights do not
  crawl; the ripple detail is what breaks the highlight into glitter. Foam is
  lit by the sun and ambient as well. Alpha coverage fades to zero at the depth
  intersection so the water edge blends into the bank.
- **Fog**: the same uniform or height fog as the mesh shader is applied before
  output.

To refract the scene behind it without a texture feedback loop, the renderer
keeps one internal capture framebuffer (matching the scene target's size and
colour format). The first time a frame has water, it blits the scene target's
colour and depth into that capture and draws every water material with alpha
blending over the scene. The planar reflection pass is the only extra scene
pass: it runs once per frame for the nearest visible water surface when
`reflection > 0`, uses a half-resolution colour texture with mipmaps and a
depth-stencil renderbuffer, and is skipped entirely when reflection is off.
Both the capture and the mirror see only opaque geometry (plus sky), so water
does not reflect other water, blended geometry or submerged objects. Water is
excluded from directional and reflective shadow-map source sets automatically
and never writes to them.

If the water program fails to compile or the capture is unavailable, the
renderer logs a warning and falls back to drawing water materials through the
ordinary alpha-blended mesh path. `ce_render_stats.water_draws` reports how
many water materials used the water shader in the last frame and
`ce_render_stats.reflection_draws` counts geometry draws in the planar
reflection pass (0 when no mirror ran); `mesh_draws`, `triangles`,
`entities_drawn` and `instances` include water draws but not mirror-pass draws.

`./cebs run water` opens [`examples/water_demo`](examples/water_demo/main.c), a
cardboard pond built on a subdivided grid so the swells displace the surface
line: a checker-tile bed seen through chromatic refraction, caustics moving
over the bed and sunken props, a pillar and crates rising through the waterline
and reflected in a planar mirror, floating crates, a bobbing red buoy and a
distant shoreline. Drag to orbit, use the wheel to zoom, `H` toggles the HUD and
Escape quits. `--capture PATH` (TGA or `.png` by suffix), `--size WxH`,
`--frames N`, `--time SECONDS`, `--hidden`, `--no-post` and `--msaa N` work as
in the other demos:

```sh
./build/cardboard_water --capture water.png --size 1280x720 --frames 3
```

## Scene LOD

Mesh entities can carry a distance-based level-of-detail component with up to
`CE_SCENE_MAX_LOD_LEVELS` (4) meshes. Set the entity's base mesh first, then
register the levels with `ce_scene_set_lod()`:

```c
const ce_mesh *levels[3] = {high_mesh, mid_mesh, low_mesh};
float distances[2] = {18.0f, 60.0f};
ce_scene_set_lod(scene, entity, levels, 3, distances, 1.0f);
```

`meshes[0]` must be the entity's current base mesh, every level mesh must be
non-NULL, and `distances` holds `level_count - 1` finite, non-negative,
non-decreasing thresholds. `distances[i]` is where selection switches from
level `i` to `i + 1`. Changing the entity's base mesh with
`ce_scene_set_mesh()` clears its LOD component. Meshes are referenced, not
copied.

`ce_scene_lod_select()` takes a camera position, measures Euclidean distance to
the entity's world origin and returns the selected level (`0..level_count-1`,
or `-1` when the entity has no LOD). Selection only changes level after
crossing a threshold by more than `hysteresis`: moving away switches up when
`distance > distances[level] + hysteresis`, and moving closer switches down
when `distance < distances[level-1] - hysteresis`. This avoids flicker at a
threshold; with zero hysteresis equality does not switch.
`ce_scene_lod_selected()` reads the current level, `ce_scene_lod_level_count()`
returns the configured level count and `ce_scene_lod_mesh()` returns a level's
mesh; `ce_scene_clear_lod()` removes the component.

In each raster frame the renderer runs LOD selection once from its camera and
draws the selected mesh for the main opaque, transparent and water passes as
well as directional shadows, GI and planar-reflection captures (and hair uses
the selected mesh). Bounds, culling and picking always use the base mesh.
Instanced batches keep their instance mesh and ignore LOD. The component is
runtime-only and is not stored in scene JSON. `ce_render_stats.lod_entities`
counts visible LOD-bearing mesh entities selected this frame and
`ce_render_stats.lod_draws` counts main-pass draws that used a level above 0
(reflection, shadow and GI passes are not counted).

## GPU hair strands

Any opaque material with `hair_enabled` set grows GPU hair strands on its mesh
in the forward pass. Build one with `ce_material_hair(color)` (which sets
`hair_enabled = true` and `hair.tint = color` on top of `ce_material_default()`)
and tune `material.hair` (`ce_hair_settings`) afterwards:

```c
ce_material fur = ce_material_hair(ce_color_make(0.95f, 0.36f, 0.28f, 1.0f));
fur.hair.density = 1000.0f;   /* strands per square unit of surface */
fur.hair.length = 0.28f;      /* mesh-local units */
fur.hair.thickness = 0.013f;  /* root ribbon width, mesh-local */
fur.hair.segments = 6;        /* ribbon segments, clamped to 2..12 */
ce_scene_set_mesh(scene, entity, sphere_mesh, &fur);
```

`ce_hair_default()` returns warm brown `tint`, `wind = (1, 0, 0.35)`,
`density = 420`, `length = 0.18`, `thickness = 0.008`, `taper = 0.82`,
`clump = 0.45`, `clump_scale = 7`, `frizz = 0.38`, `flow = 0.55`,
`gravity = 0.55`, `wind_strength = 0.35`, `roughness = 0.38`, `segments = 5`
and `seed = 12345`. The final strand colour is `material.tint * hair.tint` and
the combined alpha controls opacity; strands are drawn in the forward opaque
pass and discard below alpha `0.02` (so alpha `0` hides them). Water takes
precedence over hair: a material with `water_enabled` never grows strands.
Hair is ignored when ray tracing is enabled, and does not cast directional,
GI or planar-water-reflection shadows in this version; strands still receive
the directional shadow map, up to four point lights, ambient sky/ground and
uniform or height fog.

**Strand growth and shading.** A compute shader builds one packed descriptor
per strand on the GPU. Roots are sampled by triangle area from a per-mesh CDF
(not by vertex density), and each strand gets deterministic variation from
`seed` in length, width, direction and curl. A smooth value-noise lock field
(`clump_scale`) pulls neighbouring strands into coherent tufts, while
`flow` controls how much strands lie along the surface, `frizz` adds per-strand
curl and stray-hair bends, `gravity` droops tips in world space and
`wind_strength` sways them over time along `wind`. The vertex shader expands
each descriptor into a tapered, camera-facing ribbon that arcs along the local
surface curvature (so combed hair wraps around spheres, capsules and tori
instead of shooting off flat); the fragment shader uses Kajiya-Kay-style
tangent shading with root/tip tone shifts and per-strand variation. Strand
roots start slightly proud of the skin and an optional albedo/undercoat mesh
still renders beneath the strands. Mesh instances are supported through the
per-instance transform/normal VBO.

**Kernel selection.** Strand generation has 22 concrete compute kernels: the
portable `GENERIC` kernel plus per-GPU AMD, integrated AMD, NVIDIA and PS5
variants that trade workgroup shape and lock-field octave count (2–4 octaves
of value noise) for throughput. Each kernel's compute program compiles lazily
on first use, and its workgroup size is queried from the linked program.
`ce_renderer_set_hair_kernel()` requests a kernel; `CE_HAIR_KERNEL_AUTO`
classifies `GL_RENDERER`/`GL_VENDOR` via `ce_hair_detect_kernel()` (matching
compact names such as `RX 6700 XT`, `680M`, `760M`, `RTX 3070`, `GTX 1080 Ti`,
RDNA3/Navi or `PS5`/Cyan; unlisted GPUs use `GENERIC`). A specialized kernel
that fails to compile logs once and falls back to `GENERIC`; an explicit
request for a kernel that cannot compile also falls back to `GENERIC`. Hair is
available on any OpenGL 4.3+ context; without that context `ce_renderer_create`
logs a warning and hair materials draw only their base mesh. Use
`ce_hair_kernel_name()`, `ce_renderer_hair_kernel()` and
`ce_hair_detect_kernel()` to inspect selection. `GENERIC` caps a mesh at
40,000 strands and specialized kernels at 120,000; `density * surface_area`
is clamped to that cap, minimum one strand.

**Stats.** `ce_render_stats.hair_draws` counts hair-bearing meshes rendered in
the frame, `hair_strands` the strand instances generated and drawn,
`hair_kernel` the kernel that actually ran (never `AUTO` when hair drew) and
`hair_specialized` is `1` when a hardware-specific kernel ran (the generic
fallback clears it). When the hair program is unavailable the counters stay at
zero.

**Limitations.** Strands are view-dependent ribbons generated per frame rather
than simulated or persisted; there is no physics, collision, LOD, transparency
sorting between strands, or hair shadow casting, and the feature is disabled in
the ray-traced path. Mesh data is cached in 64 GPU slots; meshes beyond that
reuse entries, so changing geometry requires replacing the mesh (updating
vertex data in place is not detected). Prefab snapshots with any hair material
use the `CEPREF03` layout, and Scene JSON stores the hair fields per material.

`./cebs run hair` opens [`examples/hair_demo`](examples/hair_demo/main.c): a
coral sphere, teal capsule and lavender torus covered in dense GPU-grown hair
plus a small amber box on a checker-tiled ground plane, lit by a warm sun, cool
ambient light and a point light. Drag to orbit, use the wheel to zoom, press
`1`–`4` to cycle requested kernels (AUTO, GENERIC and two specialized kernels),
`H` toggles the HUD and Escape quits. `--capture PATH` (TGA or `.png` by
suffix), `--size WxH`, `--frames N`, `--time SECONDS`, `--hidden`, `--no-post`
and `--msaa N` work as in the other demos:

```sh
./cebs hair-capture
./build/cardboard_hair --capture hair.png --size 1280x720 --frames 3
```

## Volumetric clouds

`ce_cloud_settings_default()` returns a disabled cumulus deck with a centre of
`(0, 44, 0)`, a `(900, 84, 900)` box, coverage `0.64`, density `0.18`, wind
speed `2.5`, 56 raymarch steps, `detail 0.75`, `warp 0.80`, `evolution 0.35`,
6 light steps, `silver_lining 0.90`, `powder 0.45` and `brightness 0.90`. Pass
a customised copy to `ce_renderer_set_clouds()` and enable it with
`ce_renderer_set_clouds_enabled()`. `ce_cloud_settings_preset()` returns tuned
starting points: `CE_CLOUD_PRESET_CUMULUS`, `CE_CLOUD_PRESET_STRATUS`,
`CE_CLOUD_PRESET_CUMULONIMBUS`, `CE_CLOUD_PRESET_CIRRUS` (a single-layer wispy
look for projects that do not use the dedicated cirrus sheet described below)
and `CE_CLOUD_PRESET_STRATOCUMULUS`. The presets use deeper boxes than a flat
sheet because cloud tops grow out of the 3D shape field: stratus is a wide,
shallow overcast (`1200 x 34 x 1200` at `y = 26`, coverage `0.90`, density
`0.15`, 32 steps, `detail 0.28`, `warp 0.20`, 4 light steps, `brightness
0.88`), the cirrus preset is a thin high layer (`1400 x 40 x 1400` at
`y = 140`, density `0.06`, 28 steps), and cumulonimbus is a towering storm
(`1800 x 360 x 1800` at `y = 180`, coverage `0.80`, density `0.24`, 64 steps,
`detail 0.62`, `warp 0.42`, 8 light steps, `brightness 0.90`). The
stratocumulus preset is a low, broken deck: a `1400 x 52 x 1400` box centred
at `y = 30`, coverage `0.72`, density `0.17`, wind speed `4.5`, 40 steps,
`detail 0.55`, `warp 0.35`, 6 light steps and `brightness 0.88` so the deck
shows lumpy cells and ragged gaps rather than cumulus towers or a flat
overcast sheet. The sky shader intersects the view ray with the world-space
box; a large X/Z extent and a moderate Y extent produce a long cloud deck
without adding geometry or a framebuffer.

The density model is adapted from `@takram/three-clouds` (MIT): a tileable
weather map gates a 64³ Perlin-Worley shape volume, which is eroded by a 32³
Worley detail volume. Three octaves of the weather texture (weights 0.68,
0.24, 0.08) form the synoptic field, which is remapped from 0.34–0.90. Coverage
is a smooth threshold over that remapped field, `1.0 - coverage * 0.76`, with
a soft band that widens from 0.20 to 0.30 as coverage rises, so presets
produce distinct broken decks instead of near-overcast sheets. Inside a cloud
the vertical profile starts from a nearly flat condensation base at 3.5% of
the box and a top that rises with local weather strength (`0.20` to `0.95`)
and is then nudged by the 3D shape, so strong cells grow domed crowns while
weak cells stay shallow puffs. The 3D shape field is a blend of three scales
(broad masses 0.58, medium lobes 0.30, small billows 0.12), remapped from
0.52–0.94; the threshold falls toward the base and rises toward the crown
(`local = presence * profile * 0.84`,
`smoothstep(1 - local - 0.16, 1 - local + 0.16, shape)`), which opens rounded
billows and creases between them. Shape and detail frequencies are scaled by
the deck thickness (`clamp(1 - (size.y - 100) / 310, 0.16, 1)`) so a deep
convective box grows kilometre-scale towers instead of needle-thin spires,
while thin cumulus decks keep the base scale. In a deep box the weather-driven
crown range is compressed (`0.80–0.90` instead of `0.20–0.95`), the shape's
contribution to the top is damped by the same factor so tall columns do not
extrude pillars, and the small lobe and billow octaves fade out (broad 0.82,
lobes 0.18, no billow) because the longer march steps of a tall box alias those
finer scales into streaks. `warp` displaces the shape
sample with a slow, gently height-coupled domain warp (the vertical term is
kept small so the deck does not streak vertically), `detail` drives two-scale
Worley fBm erosion (stronger at low altitude so bases fray before tops), and
`evolution` morphs the deck. The sample position is scrolled by `speed` along
`wind_direction`. Box edges feather over only the outer 7.5% in X/Z (3.5% in
Y), and the cheaper light/shadow density includes the same weather, warp,
profile, shape, coarse detail octave and edge fade so self-shadowing and
ground shadows match the visible volume. The three noise textures are
generated on the CPU once, lazily on the first call that enables either the
main cloud layer or the cirrus layer, and uploaded as `GL_R8` 2D/3D textures;
renderer creation alone does not pay the startup cost. The shaders then spend
a handful of texture fetches per sample instead of evaluating procedural FBM.

The shader marches the full intersected box segment in up to 64 steps,
offset by interleaved-gradient noise so the jitter pattern is blue-noise-like
and survives the reconstruction filter. Steps are gently perspective-weighted
(`s^0.90`), keeping extra samples in the near half of the deck while still
covering the far side of deep boxes. The sky fragment shader writes the combined cloud/cirrus opacity into
alpha, and the sky composite pass applies a 3×3 alpha-weighted blur (clear-sky
taps carry zero weight) so raymarch grain melts and cloud edges soften,
including when the sky is rendered at native resolution. Sun transmittance
uses `light_steps` taps (1–8, default 6) sampled along the sun ray to the
cloud-box exit, with the optical depth capped at `0.80` of the box height so
dense decks do not turn into flat grey overcast. Each sample is shaded with a
dual-lobe Henyey-Greenstein phase function (0.72 forward, 0.28 back lobe,
blended 66% toward the physical lobe) and a four-octave multiple-scattering
approximation whose energy, extinction and anisotropy each halve per octave
and are normalised so the energy does not depend on octave count. A
Beer-powder term darkens optically thin sun-facing edges, and `silver_lining`
adds a narrow forward-scattering rim on thin edges around the sun. Lighting is
graded by a vertical profile (dimmer bases, brighter tops), darkened with
density, and combined with a height-graded sky ambient that leans on the
horizon colour near cloud bases and the zenith colour on the tops. Samples are
composited with bounded Beer–Lambert alpha over the procedural sky or skybox;
distant decks fade toward the horizon and zenith haze (plus a forward-scattered
sun term) using an exponential distance haze. The procedural sky uses an
exponential horizon falloff (reaching deep zenith blue by roughly 25°), a
three-part solar glow (tight disc, soft aureole, broad warm bloom around the
sun direction), and settles into a muted aerial haze below the horizon so gaps
under a deck read as atmosphere rather than a flat floor. `scattering` scales
the sky ambient term and `brightness` the overall cloud radiance; the sun
contribution uses the renderer's sun colour and intensity, matching the mesh
lighting.

`shadow_strength` (0–1, off by default) makes the deck cast drifting shadows
onto scene geometry. The mesh shader marches `shadow_steps` (1–16) samples from
the surface toward the sun through the same density field, so shadows follow
the wind, the coverage and the sun angle; `shadow_softness` widens the
penumbra. The march only runs while the strength is above zero. Clouds remain
a sky-only effect in the colour buffer, but they now occlude direct sunlight on
cast surfaces.

The renderer reports the sky budget in `ce_render_stats.cloud_steps` and the
ground-shadow budget in `ce_render_stats.cloud_shadow_steps` (0 when disabled).

### Cirrus layer

Cirrus is a separate, independently enabled high-altitude layer on top of the
main cloud deck. Configure it with `ce_cirrus_settings_default()` and
`ce_renderer_set_cirrus()`, then toggle it with
`ce_renderer_set_cirrus_enabled()` / `ce_renderer_cirrus_enabled()`. Its
defaults are an `1800 x 60 x 1800` box centred at `y = 180`, coverage `0.46`,
density `0.016`, wind speed `8`, 16 steps, wind direction `34°`, stretch `7.5`,
detail `0.72`, evolution `0.18`, brightness `1.15`, scattering `0.90` and
`pattern = CE_CIRRUS_PATTERN_CIRRUS`. `steps` is clamped to `4..32`; the other
fields are clamped like the main cloud settings, and an unknown pattern falls
back to fibre cirrus. The box edge fades the sheet in slowly toward its floor
(a quadratic lower fade over most of the thickness) and peaks the vertical
profile mid-sheet, so grazing rays dissolve into the sky instead of ending on a
hard horizontal cut at the bottom of the box.

The shader intersects the camera ray with its own tall, wide box and raymarches
the sheet independently, so it can render while the main cloud layer is
disabled. It shares the lazily generated weather, shape and detail volumes but
has two density patterns:

- `CE_CIRRUS_PATTERN_CIRRUS` (default): weather is renormalised from the
  texture's 0.38–0.86 range, broad patches gate narrow bands stretched along
  `wind_direction`, a low-frequency domain warp bends the bands into sweeps,
  the shape volume erodes torn holes along them, and the detail volume's Worley
  ridges carve feathery filaments. The march concentrates samples toward the
  entry (`s^1.25`). `stretch` controls elongation along the wind.
- `CE_CIRRUS_PATTERN_CIRROCUMULUS`: a patchy sheet of small rounded ice
  cloudlets arranged in rippled rows ("mackerel sky"). Medium weather patches
  open blue lanes, a warped ~42 m ripple gates the cloudlets into crests, and
  peaks of the 3D detail volume's Worley cells form compact puffs with no
  height shear (so they stay rounded instead of streaming into wisps). The
  march is even across the sheet at the same step budget, and `stretch` only
  gently elongates the cells along the wind.

`detail` controls how strongly gaps open around the cloudlets/filaments and
`evolution` morphs the sheet over time. Lighting is ice-phase: a strongly
forward-scattering Henyey-Greenstein lobe blended with a weak back lobe and
isotropic floor, a narrow silver-lining term around the sun, and a deep-blue
zenith ambient fill. The march is capped by the sheet thickness for extinction
and adds light aerial haze with distance.

`ce_cirrus_settings_preset(CE_CIRRUS_PATTERN_CIRROCUMULUS)` returns a tuned
cirrocumulus sheet: a `1900 x 45 x 1900` box centred at `y = 190`, coverage
`0.52`, density `0.026`, 28 steps, wind direction `34°`, stretch `1.8`, detail
`0.86`, evolution `0.26`, brightness `1.15` and scattering `0.95`. The extra
steps and even march resolve the small cloudlets; the default fibre cirrus
preset keeps 16 steps.

Cirrus is composited with the main clouds by entry distance: whichever layer
the view ray enters farther is blended first, then the nearer layer over it.
The sky ray stops at the first opaque layer only through the bounded
transmittances, so gaps show the layer behind. Cirrus does not cast ground
shadows; only the main cloud deck's `shadow_strength` affects scene geometry.
The sample budget is reported in `ce_render_stats.cirrus_steps` (0 when
disabled), independently of `cloud_steps`. Both layers share the sky pass and
`ce_renderer_set_sky_scale()` resolution.

`./cebs run clouds` enables the cirrus layer in its showcase framing by default:
the sun sits low from the back-left, the camera looks slightly down on the
deck from a distance of 260 at full sky resolution, and the cumulus preset
uses `coverage 0.70`, 64 steps and 8 light steps. The viewer's cirrus sheet is
lifted to `y = 600` so it stays a distant veil above that view, and the
`cirrus` / `--cirrus-only` views aim the camera up at it (or at the lower
cirrocumulus sheet). It accepts `--preset NAME` (`cumulus`, `stratus`,
`cumulonimbus`, `cirrus` or `stratocumulus`), `--coverage F`,
`--cirrus-pattern cirrus|cirrocumulus` (or `--cirrocumulus`),
`--cirrus-coverage F`, `--no-cirrus` and `--cirrus-only` (which disables the
main cloud deck while keeping the high layer visible) for side-by-side
captures. The HUD names the active main-cloud preset and high pattern.

### Cloud performance

Three controls keep the cloud march affordable:

- `steps` and `light_steps` set the raymarch and self-shadow tap budgets; the
  cirrus layer has its own `steps` budget (4–32, default 16; the cirrocumulus
  preset uses 28), so it can stay cheap while the main deck gets more samples
  (or vice versa);
- `ce_renderer_set_sky_scale()` renders the whole sky/cloud pass at a fraction
  of the viewport and composites it with a bilinear upscale. 0.5 quarters the
  cloud fragment count and suits integrated GPUs, 0.75 keeps edges sharper,
  and the default 1.0 raymarches at native resolution. Geometry, the shadow map
  and the 2D overlay are unaffected; `ce_render_stats.sky_scale_percent`
  reports the effective sky resolution.
- sun-transmittance taps and ground cloud shadows use
  `cloud_light_density()`, a shared weather, warp, profile, shape, coarse-detail
  and box-edge lookup that skips only the second micro-erosion octave, so
  self-shadowing costs a fraction of a full sample while tracking the beauty
  pass's billows.

Because clouds are a sky effect, lowering `sky_scale` only softens cloud and
sky detail; it does not blur scene geometry. The cloud-alpha composite blur
adds one 3×3 pass over the upscaled sky whenever clouds or cirrus are active.

Cloud density, shaping and scattering are adapted from
[`@takram/three-clouds`](https://github.com/takram-design-engineering/three-geospatial)
(MIT, Copyright (c) 2024 Shota Matsuda), which in turn derives the tileable
noise volumes from
[sebh/TileableVolumeNoise](https://github.com/sebh/TileableVolumeNoise)
(MIT, Copyright (c) 2017 Sébastien Hillaire). See
[THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md).

## Reflective shadow map GI

`ce_renderer_set_gi_enabled()` enables one-bounce diffuse global illumination;
`ce_renderer_set_gi_strength()` scales it from 0 to 2. The renderer keeps a
512² reflective shadow map with two `RGBA16F` attachments (outgoing radiance
and world normal) plus a depth texture. A separate light-space fit is centred
on shadow casters and non-shadow-casting emissive objects, so an emissive prop
can bounce light even when it is excluded from the directional shadow map. The
fit is independent of the shadow-map fit, MSAA and post-processing.

Each opaque or alpha-cutout, non-blended material is rendered once into the RSM
with its albedo, tint and alpha-test cutoff plus its emissive terms. Receivers
gather 24 rotated disk samples (up to 96
RSM texels) in the mesh shader, reconstruct each sample's world position from
the RSM depth and inverse light matrix, and weight it by receiver albedo, both
`N·L` terms and inverse-square-ish distance attenuation. The result is added
to the material's direct lighting; `ce_render_stats.gi_passes` and
`gi_geometry_draws` report the pass. This is a world-space gather, so it does
not produce the screen-space ghost copies of a G-buffer SSGI pass. It is still
an approximation: only light-facing RSM surfaces contribute, and only diffuse
bounce is simulated.

## Ray tracing

The forward renderer stays the default. Ray tracing is an optional, in-house
world-space path that shares the scene, meshes, instances, materials, camera,
fog and sun/ambient/backdrop settings. Enable it per renderer with
`ce_renderer_set_raytracing_enabled(renderer, true)`; while enabled the raster
mesh pass, shadow map, cloud and GI passes are skipped and the ray-traced frame
replaces the scene target. `ce_renderer_set_backdrop()` still supplies the sky
gradient, the sun, ambient, fog and height-fog settings, the shadow toggle and
the GI toggle/strength (`ce_renderer_set_gi_enabled()`,
`ce_renderer_set_gi_strength()`) are forwarded automatically, and FXAA, colour
grading, tone mapping, lens effects and the final blit still run in
`ce_renderer_end()` over the ray tracer's private `RGBA16F` output. In
ray-traced mode the renderer's `ce_renderer_set_gi_enabled()` switches the ray
tracer's global illumination instead of the forward reflective-shadow-map GI,
so `ce_render_stats.gi_passes` stays 0 while `raytracer_passes` is 1. `ce_renderer_raytracing_enabled()` reports
the mode and `ce_renderer_raytracer()` returns the renderer-owned tracer so an
app can select a kernel or change bounce/sample settings. `ce_render_stats`
reports `raytracer_passes` (0 or 1), `raytracer_kernel` and
`raytracer_triangles`. Disabling ray tracing restores the forward path.

The standalone API is `ce_raytracer_create()` / `ce_raytracer_destroy()`,
`ce_raytracer_set_kernel()` / `ce_raytracer_kernel()`,
`ce_raytracer_set_settings()` / `ce_raytracer_settings()`,
`ce_raytracer_trace(scene, camera, target, settings)` and
`ce_raytracer_get_stats()`. `ce_raytracer_trace()` renders into the tracer's
private target and scales it to the supplied `ce_framebuffer` (RGBA8 or
RGBA16F). `ce_raytrace_settings_default()` returns defaults tuned for
interactive 60 FPS on integrated GPUs (Vega 8): one reflection bounce, one
primary sample per pixel, shadows, reflections and denoising on with 2
wavelet iterations, global illumination off with 1 GI ray and strength 1,
internal tracing at `render_scale` 0.35 (linearly upscaled) and GI traced on
every other 8-row band (`gi_downsample` 2). `samples` is clamped to 1..8 with
subpixel jitter, `max_bounces` to 0..4, `gi_rays` to 1..8, `gi_strength` to
0..2, `denoise_iterations` to 1..5, `render_scale` to 0.25..1.0 and
`gi_downsample` to 1..4. Set `render_scale = 1.0` and `gi_downsample = 1` for
full-resolution stills. `ce_raytrace_settings` also carries `shadows`,
`reflections`, `global_illumination`, `denoise`, the sun direction and colour
(pre-multiplied by intensity), hemispheric ambient, sky top/horizon, and fog
colour, density, height and falloff.

What is traced:

- Opaque and alpha-cutout meshes (`state.blend == CE_BLEND_NONE`), including
  mesh instances, are flattened to world-space triangles with their instance
  transforms and packed into a binned-SAH BVH. Each node picks a single split
  axis (largest centroid extent) and partitions triangles by SAH bin with a
  median fallback, which keeps traversal cheap on dense scenes. Blended materials
  (`state.blend != CE_BLEND_NONE`) are skipped. Alpha-cutout materials use the
  cutoff during traversal so holes let both view and shadow rays through.
- Albedo textures are resampled to a fixed 256×256 RGBA8 `sampler2DArray`;
  layer 0 is a reserved white texture. Materials hash albedo, tint, roughness,
  metallic, emissive, alpha cutoff and blend state. Emissive surfaces add their
  emissive colour times albedo.
- Shading uses direct sun lighting with traced shadow rays, hemispheric sky/
  ground ambient, a procedural sky gradient, roughness/metallic specular and
  deterministic glossy/metal reflection rays up to `max_bounces`, plus
  exponential or height fog along the primary ray.
- Global illumination (`global_illumination = true`) replaces the hemispheric
  ambient approximation with traced diffuse indirect light. GI is traced only
  at the primary hit (`bounce == 0`); reflection bounces reuse the direct
  shading. With `gi_downsample > 1` only every Nth 8-row band traces GI so
  work stays aligned to GPU waves, and a full-resolution fill pass
  interpolates the skipped rows vertically before denoising; the CPU mirror
  applies the same band rule and interpolation. `gi_rays`
  cosine-weighted hemisphere rays are shot from each shaded hit; each follows
  up to `max(1, max_bounces)` diffuse bounces, adding direct sun (with shadow
  rays) and emissive light at every hit and returning the procedural sky when
  the path escapes. The average is scaled by `gi_strength` and multiplied by
  the surface's diffuse albedo, so shadowed surfaces darken and sunlit or
  emissive geometry bleeds its colour into nearby surfaces, including through
  multiple diffuse bounces. GI skips metallic-only hits. Sampling uses a fixed
  per-pixel PCG hash sequence that is identical in the GPU kernels and CPU
  fallback, so the same scene produces matching images on every backend; at
  low `gi_rays`/`samples` the single-path estimate is visibly noisy, and
  raising either smooths it at proportional cost.
- RTGI denoising (`denoise = true` with `global_illumination`, default on,
  `denoise_iterations` 1-5 default 2) is a non-ML, variance-guided a-trous
  wavelet filter on the irradiance obtained by dividing primary GI
  radiance by diffuse albedo. A first pass takes the 5x5 geometry-weighted
  local luma mean/variance, clamps samples outside mean +/- 3 sigma in luma
  (keeping each sample's colour ratio) as firefly suppression, and outputs the
  robust averaged irradiance plus residual variance divided by the kernel's
  effective sample count. Subsequent ping-pong passes at steps 1, 2, 4, 8...
  combine 3×3 à-trous spatial weights (0.25 / 0.5 / 0.25) with shading-normal
  and depth-scaled tangent-plane
  geometry weights and a luminance edge-stop driven by the residual variance,
  then re-multiply by diffuse albedo and add the untouched direct light. The
  guide uses shading normal, primary hit distance, diffuse albedo and hit mask
  from sample 0, so geometry silhouettes and albedo detail stay sharp while
  sparse GI is smoothed without a darkening bias. The GPU path runs these as
  banded fragment passes on RGBA16F intermediates and the CPU fallback mirrors
  the same math; `ce_raytrace_stats.denoised` reports whether it ran.
- The flattened scene, BVH and texture array are cached per tracer and keyed on
  scene, mesh, material and instance revisions/contents. Moving or editing a
  mesh, material, entity or instance rebuilds the cache on the next trace;
  unchanged scenes reuse it (`cache_hit` in `ce_raytrace_stats`). Each tracer
  caches one scene at a time. The binned-SAH build falls back to a median split
  when the best bin split is lopsided (real scenes often contain one huge
  ground-plane triangle that would otherwise make the SAH peel one bin per
  level down to the depth cap, leaving enormous leaves).

The tracer is an approximation, not a full path tracer: point lights,
particles, volumetric clouds/cirrus, the cubemap skybox and contact shadows are
not included, specular reflections are deterministic (no stochastic glossy
sampling), and GI rays trace diffuse bounces only (no specular or
transmission lobes inside the indirect path). GI also does not use next-event
estimation toward emissive triangles other than through the path hits, so small
or distant emitters need more GI rays to converge.

### Kernels

The kernels live in `src/kernels/` and have matching C struct layouts
(`RtNode` 32 bytes, `RtTri` 80 bytes, `RtMaterial` 48 bytes, static-asserted).
`tools/embed_raytracer_kernels.py` embeds them into
`src/raytracer_kernels.h`; the Makefiles regenerate that header when a kernel
changes.

- `CE_RAYTRACE_KERNEL_GCN51`: GCN 5.1 (Vega) compute kernel with 8×8
  workgroups (one wave64), SSBO scene buffers, an `RGBA16F` image output and
  per-lane LDS BVH traversal stacks (slot-major so lanes hit different LDS
  banks).
- `CE_RAYTRACE_KERNEL_CYAN_SKILLFISH`: Cyan Skillfish (PS5/RDNA2) compute kernel
  with 16×8 workgroups (four wave32s) over the same shared traversal/shading
  code.
- `CE_RAYTRACE_KERNEL_TERASCALE3`: experimental TeraScale 3 fragment path using
  GLSL 4.20, a fullscreen triangle and `usamplerBuffer` texture-buffer objects
  for the BVH nodes, triangles and materials.
- `CE_RAYTRACE_KERNEL_CPU`: scalar C fallback mirroring the GPU traversal and
  shading; produces the same image apart from alpha-cutout edge rounding.

Large frames are traced in horizontal bands of at most 32768 pixels, with a
flush between bands, so one long GI dispatch or draw never holds a GPU
submission long enough to trip the driver's ring watchdog on modest hardware.

`CE_RAYTRACE_KERNEL_AUTO` inspects the GL renderer string, preferring Cyan
Skillfish/PS5/RDNA2, then TeraScale 3, then GCN/Vega/Renoir. If the string is
not recognized it tries the compute path on GL 4.3+, then the TeraScale
fragment path on GL 4.2, and finally CPU. A specifically requested kernel that
cannot be compiled or created falls back to CPU; `ce_raytrace_stats.kernel` and
`cpu_fallback` report what actually rendered, and `ce_raytrace_kernel_name()`
returns the display name.

The GCN/Cyan compute kernels and the TeraScale fragment path have been run on
the desktop Radeon development machine and match each other and the CPU
reference. PS5/Cyan Skillfish and TeraScale 3 hardware were not available for
validation, so those hardware-specific paths remain experimental and should be
checked on real hardware.

## Post-processing and overlays

- The renderer renders the scene into a `GL_RGBA16F` color target while post or
  MSAA is enabled, falling back to RGBA8 if the driver cannot complete the
  floating-point target. This keeps bright/emissive values intact through FXAA;
  the caller's framebuffer is still the final RGBA8 destination.
- The post shader applies FXAA, then optional chromatic aberration, vignette,
  grain and scanlines. FXAA is skipped for extremely bright regions
  (`luma > 16`) to avoid smearing highlights. The lens/screen effects live in
  `ce_post_fx` (`ce_post_fx_default()`, `ce_renderer_set_post_fx()`,
  `ce_renderer_post_fx()`): the red and blue channels are sampled radially
  apart by up to 0.05 of the half-frame (`chromatic_aberration`), the edges are
  darkened by `vignette` scaled by squared distance from the centre, `grain`
  adds per-pixel hash noise, and `scanlines` multiplies alternating screen rows.
  Defaults (vignette 0.07, grain 0.004, chromatic aberration 0, scanlines 0)
  reproduce the previous look, and all four values are clamped to their valid
  ranges.
- Color grading runs after FXAA and before the lens/screen effects:
  `ce_renderer_set_exposure()` scales HDR radiance (clamped to 0..16),
  `ce_renderer_set_color_grade()` sets contrast and saturation (each 0..4, with
  contrast pivoting around 0.5), and `ce_renderer_set_tone_mapping()` selects
  `CE_TONE_MAPPING_NONE`, `CE_TONE_MAPPING_REINHARD` (`x / (1 + x)`),
  `CE_TONE_MAPPING_ACES` (fitted filmic curve) or `CE_TONE_MAPPING_AGX`
  (Filament/three.js AgX chain with Rec.2020 inset/outset and the punchy look;
  scene values are pre-exposed by 1.6 before the log encode). Defaults are
  exposure 1, contrast 1, saturation 1 and no tone mapping, so existing output
  is unchanged until an app opts in. Exposure and tone mapping make HDR values
  above 1 roll off instead of clipping when the scene target is RGBA16F.
- HDR bloom (`ce_bloom_settings`, `ce_renderer_set_bloom()` /
  `ce_renderer_set_bloom_enabled()`, off by default) runs before the final
  post draw: a soft-knee prefilter writes a six-level half-resolution RGBA16F
  mip chain using a 13-tap downsample, then additive 9-tap tent upsamples
  accumulate the glow back to half resolution. `ce_render_stats.bloom_passes`
  reports the mip passes; bloom is skipped without post processing.
- Half-resolution depth-based SSAO (`ce_ssao_settings`,
  `ce_renderer_set_ssao()` / `ce_renderer_set_ssao_enabled()`, off by default)
  reconstructs view-space position and normals from the scene depth texture,
  takes 12 rotated hemisphere samples with range checks, then applies a
  depth-aware 3×3 bilateral blur. It needs post processing, a single-sample
  scene target and the raster path; MSAA or ray-traced frames skip it and
  report `ce_render_stats.ssao_passes == 0` / `ssao_active == 0`.
- Materials support tangent-free normal mapping: `material.normal_map` and
  `normal_strength` (0..4) perturb the surface normal using screen-space
  derivatives instead of authored tangents, and glTF
  `normalTexture.index` / `scale` load into those fields. Sun and point lights
  use a GGX microfacet specular lobe with Schlick Fresnel and Smith geometry
  over a Lambert diffuse term. Mipmapped textures request anisotropic filtering
  up to 8× when the driver exposes it.
- `ce_renderer_end()` runs the post pass and binds the caller's original output
  framebuffer. Draw HUD/debug overlays **after** `ce_renderer_end()`; the 2D
  batcher writes to that already-composited framebuffer, so overlays are not
  FXAA-filtered.
- Disabling both post and MSAA skips the scene target and draws directly to the
  caller's framebuffer. Re-enabling either reuses or recreates the target at the
  current viewport size; toggling between frames is supported.
- Screenshot capture works with both modes because the renderer records the
  caller's framebuffer at `ce_renderer_begin()`.

## Shader prefabs

Besides the renderer's fixed pipeline, the engine ships a catalog of 44
standalone GLSL 4.60 shader prefabs in `src/shader_prefabs.c`. They are
independent of `ce_renderer` and are created with `ce_shader_prefab_create()`
(or `ce_shader_prefab_create_named("post.grayscale")`) and destroyed with
`ce_shader_destroy()`. Query metadata with `ce_shader_prefab_count()`,
`ce_shader_prefab_info_at()`, `ce_shader_prefab_get()`,
`ce_shader_prefab_find()` and `ce_shader_prefab_category_name()`; raw sources
are available from `ce_shader_prefab_vertex_source()` and
`ce_shader_prefab_fragment_source()`.

- **Post-processing** (`post.*`, 22 prefabs): grayscale, sepia, invert,
  posterize, pixelate, blur, sharpen, edge (Sobel), emboss, vignette, scanlines,
  chromatic, crt, film_grain, dither (Bayer 4x4), halftone, kaleidoscope, wave,
  thermal, duotone, bloom and night_vision. They draw a fullscreen triangle
  with `gl_VertexID` and sample `u_texture`. Common uniforms are `u_texel`
  (defaults to 1/resolution), `u_resolution` (defaults to the texture size) and
  `u_time`; per-effect parameters are listed in each prefab description and
  fall back to the tuned default when left zero.
- **Graphics** (`graphics.*`, 12 prefabs): solid, textured, lit (Blinn-Phong),
  toon, fresnel, rim_lit, hologram, dissolve, uv_scroll, gradient,
  emissive_pulse and checker. They use the mesh vertex layout
  (`a_position`, `a_normal`, `a_uv`) and the uniforms `u_model`,
  `u_view_projection`, `u_texture`, `u_tint`, `u_camera_position` and
  `u_time`. A zero `u_tint` means opaque white, so tinting is optional.
- **General** (`general.*`, 10 prefabs): fullscreen copy, solid, textured,
  uv_gradient, normal_debug, uv_debug, depth_fade, vertex_wave, noise and
  alpha_cutout.

Post and general fullscreen prefabs pair with `ce_draw_fullscreen(shader)`,
which binds a cached empty VAO and draws the three-vertex triangle:

```c
ce_shader *fx = ce_shader_prefab_create(CE_SHADER_PREFAB_POST_INVERT);
ce_framebuffer_bind(target);
glViewport(0, 0, width, height);
glDisable(GL_DEPTH_TEST);
glDisable(GL_BLEND);
ce_shader_begin(fx);
ce_shader_set_texture(fx, "u_texture", 0, ce_framebuffer_texture(source));
ce_shader_set_float(fx, "u_amount", 1.0f);
ce_draw_fullscreen(fx);
ce_shader_destroy(fx);
```

The helper does not change viewport, depth, blend or culling state and leaves
no program or VAO bound. Lighting prefabs transform normals with
`mat3(u_model)`, so use uniform scale with those prefabs.

## Temporal, extended shadow and cloud controls (portable core)

Beta 1 adds portable math and renderer configuration for four extended rendering
features. Their settings are stored on `ce_renderer` with defaults off/low-cost,
and their math is host-tested; the GPU shader/history integration is **partial**
and still uses the existing pipeline:

- **TAA and motion vectors**: `ce_taa_settings_default()`,
  `ce_taa_jitter_offset()`, `ce_motion_vector_project()` and
  `ce_taa_resolve_pixel()` provide Halton subpixel jitter, previous/current
  projection motion vectors and neighborhood-clamped history resolve. Configure
  the renderer with `ce_renderer_set_taa()` / `ce_renderer_set_taa_enabled()`.
  The post chain still runs FXAA; no TAA history textures or shader resolve are
  wired into `ce_renderer_end()`.
- **Cascaded and point-light shadows**:
  `ce_shadow_settings_default()`, `ce_shadow_cascade_splits()` and
  `ce_shadow_point_matrices()` supply split computation and six cube-face
  view-projections. `ce_renderer_set_shadow_settings()` also mirrors
  `softness` with `ce_renderer_set_shadow_softness()`. The shadow pass still
  renders the single fitted 2048² directional map; cascaded and point-light
  cube-map shaders are not wired.
- **Cloud temporal reprojection and light shafts**:
  `ce_cloud_temporal_settings_default()`, `ce_cloud_temporal_reproject()`,
  `ce_cloud_ray_box()`, `ce_light_shaft_settings_default()` and
  `ce_light_shaft_integrate()` provide history reprojection, history clamp
  settings, cloud-box interval tests and in-scattering integration. Renderer
  setters/getters exist (`ce_renderer_set_cloud_temporal()`,
  `ce_renderer_set_light_shafts()`), but the cloud march still has no temporal
  history buffer and there is no volumetric god-ray post pass.

Scene JSON version 3 now serializes CPU instance transforms alongside the mesh
resource name (`"instances": {"mesh", "transforms"}`); version 1 and version 2
documents continue to load unchanged.

## Time-of-day sky model (Beta 2)

`ce_time_of_day_eval()` derives an analytic lighting state from `time_hours`
(0–24, wrapped), `latitude_degrees` (clamped to ±66°), `day_of_year` (1–365,
wrapped) and intensity/fog/star settings: unit sun and moon directions, active
sun-or-moon light direction, sun/moon colours pre-multiplied by intensity,
sky/ground ambient, sky top and horizon colours, fog colour/density, sun
elevation/azimuth and daylight/star factors. `ce_time_of_day_settings_default()`
returns noon at latitude 45 on day 172.

`ce_renderer_set_time_of_day()` evaluates the settings and applies the result
through the existing renderer sun, ambient, fog and backdrop setters; the
settings are stored on the renderer and returned by
`ce_renderer_time_of_day()`. Passing `NULL` settings restores the default noon
sky. This is a lighting/colour model only: it does not add a GPU sky pass,
move cloud layers, animate stars or add volumetric god-rays.

## Tests and benchmark

`./cebs test` runs the platform-independent unit tests plus
`tests/render_tests.c`, which needs a hidden desktop OpenGL context. The render
tests cover:

- fitted bounds for moving suns, toggled casters, moved/added/removed objects,
  an edge caster, and a scene with no casters;
- a stress diorama with many casters, scales, distances and off-camera casters;
- pixel checks for contact shadows and caster acne;
- alpha-tested cutout shadows (holes and solid coverage compared against a
  solid caster), inclusion of cutout casters in the shadow fit, and automatic
  exclusion of semi-transparent and blended casters;
- volumetric-cloud raymarch statistics, the cloud presets, drifting cloud
  shadows on geometry, the half-resolution sky scale path, and the independent
  cirrus layer (rendering while the main clouds are off, step clamping, its own
  sample-budget statistic, and the cirrocumulus pattern producing a distinct
  pixel image from fibre cirrus);
- GI on/off statistics, floor colour bleed, and MSAA independence;
- ray-tracer renderer integration (statistics, non-forward draw path,
  shadow/fog/post forwarding, forward restore), explicit kernel fallback
  reporting, scene cache hits and invalidation, and GPU-vs-CPU image agreement
  across the GCN 5.1, Cyan Skillfish, TeraScale 3 and CPU paths; ray-traced
  global illumination (emissive colour bleed, strength scaling, settings
  clamping, GPU/CPU GI image agreement and the renderer's GI toggle forwarding)
  and RTGI denoising (defaults/clamping, stats, error reduction against a
  high-sample reference, no smearing into sky/background, GPU/CPU agreement
  with the denoiser enabled and the renderer post-process path);
- face-culling and alpha/additive/multiply blending pixel checks,
  stencil-masked rendering, MSAA framebuffer resolve/readback, a cubemap
  skybox, and instanced draws with aggregate bounds;
- water shading checks: draw statistics, exclusion from shadow casters, clear
  water transmitting the emissive bed, murky water absorbing it into the deep
  colour, wave animation producing distinct frames, and a pillar remaining in
  front of the surface; planar reflection draw accounting and mirrored pillar
  colour, chromatic dispersion on submerged stripes, caustic gain on a
  submerged lit slab, and displaced grid-plane swell;
- shadow/post toggles, capture-FBO reads, an overlay drawn after post, and a
  bright emissive scene;
- batcher primitives (lines, triangles, gradient rectangles, circles, rings,
  progress bars, images and mirrored texture regions), the post-FX controls
  (vignette falloff, alternating scanlines, chromatic channel split and
  clamping), and procedural assets, mesh/scene raycasts, bounds and overlap
  queries, entity visibility and particle billboard rendering with its stats;
- every shader prefab compiles and links, catalog metadata and lookups (including
  unique names, categories and unknown ids), plus end-to-end fullscreen draws of
  `post.invert`, `post.grayscale` and `general.fullscreen` checked pixel by
  pixel;
- bloom, SSAO, soft-shadow, AgX, normal-map and GGX checks (defaults,
  clamping, stats, MSAA/post fallbacks and pixel differences), glTF
  `normalTexture` loading, and a quality-stack timing comparison;
- time-of-day renderer defaults, custom settings, NULL reset and NULL
  renderer/argument safety;
- frame timings for all four shadow/post combinations.

The render test saves `build/cardboard_stress.tga` and
`build/cardboard_stress_noshadow.tga` for visual comparison. Benchmark output is
printed at the end of the test run.
