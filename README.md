# Cardboard Engine

A small, from-scratch OpenGL game engine written in C11. It runs on Linux for
development and targets **PlayStation 5 homebrew** through the
[PS5 OpenGL](https://github.com/blackbearreloaded/ps5-opengl) 4.6 SDK. The
included demo is a cardboard-box diorama rendered with kraft-paper textures, a
forward lit renderer, an optional in-house ray tracer with dedicated GCN 5.1,
Cyan Skillfish (PS5/RDNA2) and experimental TeraScale 3 kernels plus a CPU
fallback, a real-time directional shadow map, a raymarched volumetric cloud
layer, one-bounce global illumination, an FXAA post pass with optional lens
effects, a CPU particle system and a bitmap-font HUD.

![Cardboard Engine demo](docs/screenshot.jpg)

## What is in the box

- **Platform layer**: GLFW/OpenGL 4.6 on desktop; EGL 1080p fullscreen and
  ScePad input on PS5. One input model for keyboard, mouse and controllers.
- **Math**: vectors, column-major matrices, quaternions, cameras, orbit and fly
  cameras, camera projection/unprojection and screen rays, frustum and
  sphere/AABB culling, ray tests against AABBs, spheres, planes and mesh
  triangles, plus transformed bounds. Vector helpers include reflect, project,
  reject, rotate-around and distance; splines cover Catmull-Rom and cubic
  Bezier; colour helpers cover HSV conversion, lerp and scale; scalar helpers
  include remap, smoothstep, approach, wrap and ping-pong. Springs
  (`ce_spring`), frame-rate independent `ce_smooth_damp` (scalar/vector) and a
  trauma-based `ce_camera_shake` add common procedural motion, and noise
  covers 2D/3D value noise, fBm and Worley cellular noise.
- **Scene**: a compact entity/component world with transforms, parent/child
  hierarchy, mesh renderers, spin/bob motion, point lights, optional contact
  shadows and per-entity shadow-caster flags. Entities can be named, searched,
  listed, tested for bounds/sphere overlap and picked with a raycast. Entities
  carry 32-bit tag masks (`ce_scene_add_tag`, `ce_scene_find_with_tag`), a
  hierarchical active flag (`ce_scene_set_active`) that pauses motion and skips
  invisible/inactive entities in rendering, raycasts and overlap tests, plus
  `ce_scene_clone()`, recursive `ce_scene_despawn_recursive()` and
  `ce_scene_set_parent_keep_world()`.
- **Easing and tweens**: 34 easing curves (quad, cubic, quart, quint, sine,
  expo, circ, smoothstep, back, bounce, elastic and step, with in/out/in-out
  variants), curve names and name lookup, mirroring, lerp helpers, a reusable
  tween timer (delay, loop, ping-pong, live duration/delay/easing edits,
  restart/finish/reset and remaining time) and a 16-step tween sequence with
  per-step delay, duration and easing plus loop/ping-pong playback.
- **Particles**: a fixed-capacity CPU particle pool with deterministic seeding,
  box or radial emission, per-particle gravity and drag, size/colour
  interpolation and swap-remove expiry. Attach a system to the scene and the
  renderer draws its live particles as soft camera-facing billboards after
  transparent geometry.
- **Physics**: a lightweight fixed-timestep rigid-body world for spheres and
  boxes with a ground plane, gravity, restitution, friction, linear damping,
  position correction, impulse helpers, contact callbacks and optional binding
  of bodies to scene entities (positions are written back each step).
- **2D physics**: a separate impulse-based 2D world (`ce_physics2d_*`) for
  circles and oriented boxes with static, dynamic and kinematic bodies, layers
  and masks, friction, restitution, torque/angular velocity, positional
  correction, contact and sensor enter/exit callbacks, force/torque/impulse
  helpers, raycast and circle/box overlap queries, and pin, distance and
  spring joints (up to 1024 bodies and 128 joints per world).
- **Keyframe animation**: clips made of position/rotation/scale/custom (0–7)
  tracks with step, linear and Catmull-Rom smooth interpolation, sorted keys,
  timeline events, and a player with play/pause/resume/stop/seek, looping,
  ping-pong, variable speed/direction and direct application to scene entities.
- **Input action mapping**: named actions (up to 32) with up to 8 bindings each
  across keyboard keys, mouse buttons, gamepad buttons, triggers and analog
  axes, with per-binding scale, deadzones and `down` / `pressed` / `released` /
  analog value queries so gameplay code never touches raw device state.
- **Timers and scheduler**: one-shot `after`, repeating `every`, finite
  `repeat` (fires N times) and random-range timers, group tags with
  `ce_scheduler_cancel_tag()`, pause/resume, existence/remaining/total-fired
  queries, `step()` fired counts, handles, cancellation, clearing, pending
  counts and a pausable time scale; safe to schedule or cancel timers from
  inside callbacks.
- **Jobs and threading**: a fixed-size worker pool (`ce_jobs_create()`, up to
  16 workers) with non-blocking one-off jobs, `ce_jobs_parallel_for()` range
  splitting (also executed inline on the caller when workers are busy or in
  nested calls), and a thread-safe deferred-call queue drained on the main
  thread with `ce_jobs_flush_deferred()`; pools without workers (including
  PS5 builds) run inline deterministically.
- **Networking**: a deterministic in-process network simulator (latency,
  jitter, loss, duplication) and an optional non-blocking IPv4 UDP backend on
  desktop; server/client nodes with handshake, events and disconnect/timeout
  handling; 8 channels with exactly-once ordered reliable messages up to
  64 KiB (fragmented/reassembled), unreliable sequenced messages, adaptive
  retransmission, RPCs by name, little-endian blob serialization helpers and
  server-authoritative entity/property replication (`ce_net_*`,
  `ce_blob_*`). PS5 builds are simulator-only.
- **3D renderer**: forward rendering with GGX PBR specular and tangent-free
  normal maps (procedural or glTF `normalTexture`), a directional sun with a
  per-frame light-space fitted 2048² shadow map (3×3 PCF or opt-in
  contact-hardening soft shadows), up to four point lights, hemispheric
  ambient, fog, a procedural or cubemap sky, and an FXAA post pass with
  vignette, grain, optional scanlines and radial chromatic aberration
  (`ce_post_fx`) that composites into the caller's framebuffer. Opt-in HDR
  half-resolution bloom and depth-based SSAO, exposure/contrast/saturation
  grading and Reinhard, ACES or AgX tone mapping share the same post pass;
  mipmapped textures request anisotropic filtering. An
  optional world-space cloud layer raymarches a tileable weather map and 3D
  Perlin-Worley shape volumes inside a long, thin box and can cast drifting
  shadows onto geometry, with a separate high-altitude cirrus/cirrocumulus
  sheet that renders combed ice-crystal filaments or rippled rows of small ice
  cloudlets and composites by depth; an optional reflective shadow map adds
  one-bounce diffuse colour bleed.
- **Shader prefabs**: 44 ready-to-compile GLSL 4.60 vertex/fragment pairs
  exposed through `ce_shader_prefab_*`, authored in HLSL under
  `shaders/prefabs/` and translated at build time by `tools/hlsl2glsl.py`
  (HLSL is the primary shading language, GLSL is secondary and Cg is accepted
  through the same front-end), grouped into 22 post-processing image
  effects (grayscale, sepia, invert, posterize, pixelate, blur, sharpen, Sobel
  edge, emboss, vignette, scanlines, chromatic split, CRT, film grain, ordered
  dither, halftone, kaleidoscope, wave, thermal, duotone, bloom, night vision),
  12 graphics surface shaders (solid, textured, Blinn-Phong lit, toon, Fresnel,
  rim-lit, hologram, dissolve, UV scroll, gradient, emissive pulse, checker)
  and 10 general utilities (fullscreen copy, solid/textured, UV gradient,
  normal/UV debug, depth fade, vertex wave, fractal noise, alpha cutout).
  `ce_shader_prefab_create()` (or `..._create_named()`) compiles one,
  `ce_draw_fullscreen()` draws the post/general fullscreen prefabs with a
  `gl_VertexID` triangle, and catalog helpers (`ce_shader_prefab_count()`,
  `info_at()`, `get()`, `find()`, `category_name()`) expose metadata. Parameters
  are plain uniforms with tuned zero-value defaults, so the shaders work
  immediately and can be adjusted per draw. `ce_shader_prefab_source_language()`
  reports `CE_SHADER_LANGUAGE_HLSL`, and `ce_shader_language_*` helpers name,
  detect and map extensions for HLSL/GLSL/Cg sources.
- **Scripting**: Python 3.14 scripting on desktop through embedded CPython
  (`ce_pyscript_*`, sandboxed builtins, numeric host callbacks and error
  line/message reporting), plus Pypperoni-style ahead-of-time `.pyce` blobs
  sealed and checksummed by `tools/pypperoni.py` and loaded with
  `ce_pyscript_exec_blob()`. When CPython development files are not available
  (including PS5), the engine builds stubs with `ce_pyscript_available() ==
  false`, and the deterministic numeric `ce_script_*` interpreter remains as
  the portable fallback. See [docs/scripting-and-shaders.md](docs/scripting-and-shaders.md).
- **Ray tracing (optional)**: an opt-in in-house ray tracer that shares
  scenes, meshes, instancing, materials, cameras, fog and sun/ambient/sky
  settings with the forward renderer. Opaque and alpha-cutout geometry is
  flattened into a cached SAH BVH; traversal traces sun shadow rays, sky
  ambient, glossy/metal reflections, optional diffuse global illumination
  (cosine-weighted hemisphere rays with direct sun, emissive and multi-bounce
  colour bleed) and fog. Kernels cover GCN 5.1 (8×8
  wave64 compute), Cyan Skillfish/PS5 (16×8 four-wave32 compute), an
  experimental TeraScale 3 fragment path and a CPU fallback. Enable it per
  renderer with `ce_renderer_set_raytracing_enabled()` or drive a
  `ce_raytracer` directly; post-processing still applies over its output.
- **Materials and render state**: per-material depth, stencil, blend and
  face-culling state, alpha-cutout and back-to-front alpha blending, albedo and
  normal maps, MSAA targets with resolve, CPU-precomputed instanced normal
  matrices, exposure / contrast / saturation grading with optional Reinhard,
  ACES and AgX tone mapping, analytical height fog, instanced draws, and
  RGBA8/RGBA16F framebuffers with optional depth, stencil and multisampling.
- **Water**: `ce_material_water()` enables a dedicated forward water shader on
  any plane with a `+Y` normal. Seven analytic wave trains displace subdivided
  `ce_mesh_plane_grid()` surfaces and drive chromatic refraction, Fresnel sky
  and planar mirror reflection, per-channel absorption from shallow to deep
  colours with lit scattering, caustics on submerged geometry, shoreline foam
  and a shadowed sparkle sun glint. The mirror costs one half-resolution scene pass that is skipped when
  `reflection` is 0. Tune it through `material.water` (`ce_water_settings`) and
  read `ce_render_stats.water_draws` and `reflection_draws`.
- **Procedural SDF terrain**: analytic signed-distance terrain fields
  (`ce_sdf_terrain_*`) built from layered 2D fBm or ridged noise with domain
  warping, stepped terraces, island border falloff and optional 3D noise
  displacement for overhangs and caves. Descriptors cover seed, footprint,
  height, elevation, frequency, octaves, lacunarity, gain, ridge mix, warp,
  terrace step, falloff and overhang, with hills, mountains, islands and
  canyons presets. Query the field with signed distance, solid containment,
  gradients/normals, topmost surface height and sphere-traced ray casts with
  bisection refinement; extract smooth-shaded quad meshes with Surface Nets
  (`ce_sdf_terrain_extract_mesh()` for CPU data,
  `ce_sdf_terrain_create_mesh()` for a GPU mesh with gradient normals,
  planar UVs and optional skirt walls that close the footprint sides down to
  the base). The field stays continuous across the bounds, keeps a vertical
  margin for overhang displacement and auto-coarsens large grids. Opt-in water
  (`water_level`, `water_depth`, `water_bodies`, `water_size`) submerges low
  ground, deterministically carves seeded lake basins that only ever lower the
  field, queries coverage/depth, classifies connected `ce_sdf_water_body`
  components on a cached 128-cell grid, and extracts a closed volumetric water
  mesh (top, bed-following underside and shoreline/boundary walls) sized for
  `ce_material_water()`. The `cardboard_sdf_terrain` demo cycles
  presets and seeds on a lit diorama with generated lakes.
- **2D overlay**: batched sprites, lines, triangles, circles and circle
  outlines, rounded rectangles, filled polygons, arcs, dashed lines, gradient
  rectangles, progress bars, screen-space images/texture regions (including
  mirrored regions) and a built-in 5x7 bitmap font for HUDs, panels and debug
  text, with left, centered, right-aligned and word-wrapped text helpers
  (`ce_batcher_text_wrapped()` / `ce_batcher_text_wrap_height()`). A nested
  scissor clip stack (`ce_batcher_push_clip()` / `ce_batcher_pop_clip()`)
  clips subsequent primitives. No font assets required.
- **2D gameplay**: a world-space navigation grid with A* pathfinding, cost
  cells, 4/8-way movement, corner-cut prevention, rectangle/disc/segment
  blockers, line-of-sight checks and smoothed paths (`ce_navgrid_*`); a Y-down
  2D camera with zoom, rotation, view/projection matrices, visibility tests,
  deadzone follow, bounds clamping, zoom limits, smooth zoom follow,
  zoom-to-fit, focus/zoom-around-point, lookahead follow, parallax transforms,
  pixel snapping, direction/view-size helpers and deterministic trauma shake
  (`ce_camera2d_*`); a flagged tilemap with solid cells, swept AABB
  collision and camera-culled batcher drawing (`ce_tilemap_*`); and the
  `ce_physics2d_*` 2D rigid-body world described above.
- **AI and navigation**: a typed fixed-capacity blackboard (`ce_blackboard_*`,
  128 entries for floats, ints, bools, vec2, vec3 and strings); a
  handle-indexed behavior-tree runtime (`ce_bt_*`, 256 nodes with sequence,
  selector, parallel, invert, repeat, retry, cooldown, timeout, force
  success/failure decorators and callback conditions/actions); 2D steering
  agents with seek/flee/arrive/pursue/evade, deterministic wander,
  layer/mask-filtered neighbours, separation/alignment/cohesion crowds, circle
  obstacle avoidance, path following and force integration (`ce_steering_*`);
  and Dijkstra flow fields over the navigation grid
  (`ce_navgrid_build_flow_field()` and helpers) so groups can share one goal.
  See [docs/ai.md](docs/ai.md).
- **Cards, inventories and saves (RC5)**: a card-game model with a card
  library (128 definitions) and decks of up to 8 named piles (256 cards each),
  top-last piles with library validation, draw/move/matching helpers and a
  seeded Fisher-Yates shuffle (`ce_card_library_*`, `ce_deck_*`); a
  slot inventory with up to 64 slots and 128 item definitions, stack limits,
  ordered add/remove, slot moves/swaps, cross-inventory transfers, stack
  merging and category/id sorting (`ce_inventory_*`); and a versioned,
  CRC32-checksummed save-slot container with a 280-byte little-endian header,
  atomic write-then-rename files (`<slot>.cesav`), corrupt-file rejection and
  newest-first slot listing (`ce_savegame_*`).
- **Sprite-sheet animation and 2D spatial hash (RC5)**: equal-grid sprite
  sheets with UV lookups; clips of up to 64 frames with per-frame durations,
  looping or one-shot playback and up to 16 named frame-entry events; a
  player with play/pause/resume/stop, clamping seek, speed control and
  event-counting update (`ce_sprite_*`); and a bounded XY spatial hash for up
  to 4096 AABB items and 16384 cells with upsert/remove, boundary folding and
  deduplicated, id-sorted point, box and circle queries (`ce_spatial2d_*`).
- **Developer tooling**: an in-game console with commands, typed cvars,
  quotes/escapes, output log, history, completion and batcher drawing
  (`ce_console_*`); a named event bus with immediate/queued/delayed dispatch,
  priority ordering, wildcard `"*"` listeners, event cancellation, sticky
  events, a queue clock, discard-by-name, emission history and counters
  (`ce_eventbus_*`); and per-language localization tables with fallback,
  `{name}` formatting, `.zero/.one/.other` plural keys, locale number
  formatting, missing-key tracking, Accept-Language negotiation, entry/language
  removal and key=value / `[language]` serialization (`ce_localization_*`).
- **Image processing and time of day**: CPU RGBA8 resize, crop, flip,
  rotate90, blend (source-over and additive), fill, tint, grayscale, blur,
  bilinear sample, brightness/contrast/saturation adjust, gamma, threshold,
  sepia, posterize, invert, pixelate, Sobel edges, emboss, sharpen, blit,
  alpha bounds, luma histogram and premultiply/unpremultiply helpers
  (`ce_image_*`), plus an analytic sun/moon/sky/fog time-of-day model
  (`ce_time_of_day_*`) that `ce_renderer_set_time_of_day()` applies to the
  renderer's existing sun, ambient, fog and backdrop settings.
- **Audio**: a portable 32-bit float software mixer with per-bus volume
  (music, SFX, UI, voice), polyphonic voices with pitch, pan, loop, fade-in,
  fade-out and start offset, 3D attenuation/panning against a listener, and
  deterministic `ce_audio_mixer_mix()` output that needs no platform backend.
  Uncompressed RIFF/WAVE loading covers PCM 8/16/24/32-bit, 32-bit float and
  extensible headers; `ce_audio_sound_create_tone()` synthesizes sine, square,
  triangle, sawtooth and noise tones. Each voice has optional RBJ biquad
  low-pass and high-pass filters (cutoff, resonance, live `_set_*` updates)
  applied before pan and volume. An optional master reverb
  (`ce_audio_mixer_set_reverb()`, disabled by default) feeds a stereo
  eight-comb/four-allpass tail from each voice's `reverb_send` (also settable
  live with `ce_audio_voice_set_reverb_send()`), with room size, damping, wet,
  dry and stereo width controls plus tail reset and enable toggles. Every voice
  plays on a bus: the four built-in buses and up to 12 custom buses can be
  routed into each other, with gain, mute and solo, and each bus (including
  the master) has an ordered chain of up to 8 effects from `ce_audio_fx_type`
  (delay, chorus, distortion, 3-band EQ, compressor, limiter, stereo width);
  buses process children-before-parent and default routing matches the plain
  four-bus output. On desktop builds with OpenAL installed,
  `ce_audio_device_start()` streams the mix to the default output device on a
  background thread; otherwise the build stays software-only.
- **Immediate-mode UI**: a `ce_batcher`-drawn widget layer with panels, labels,
  buttons, toggles, checkboxes, sliders, selectors, progress bars, single-line
  text inputs and clipped scrolling containers keyed by stable string IDs.
  Mouse press/release, wheel and drag, keyboard arrows/WASD, Enter/Space,
  Home/End, Backspace/Delete and gamepad d-pad/sticks and Cross/Circle are
  handled, with spatial focus navigation, a customisable warm cardboard
  `ce_ui_theme`, and a headless mode (`batcher == NULL`) so menus run in host
  tests. Explicit nested clip rectangles are available for both the batcher
  (`ce_batcher_push_clip()` / `ce_batcher_pop_clip()`) and the UI
  (`ce_ui_push_clip()` / `ce_ui_pop_clip()`, `ce_ui_scroll_begin()` /
  `ce_ui_scroll_end()`). Wrapped labels (`ce_ui_text_wrapped()` /
  `ce_ui_text_wrap_height()`, using the theme `line_spacing`) and a small
  stack-only layout cursor (`ce_ui_layout_make()`, `_row()`, `_columns()`,
  `_space()`, `_remaining()`, plus `ce_ui_panel_content()`) place rows and
  equal-width columns without manual coordinate arithmetic.
- **Scene save and load**: `ce_scene_save_json()` / `ce_scene_load_json()`
  write and read a versioned `"cardboard-scene"` JSON document covering
  hierarchy, transforms, names, tags, flags, lights, motion (including bob
  phase), contact shadows, render/water state and mesh or inline material
  references. The `_ex` variants take a `ce_scene_runtime` descriptor and emit
  version 2 with a `"runtime"` block containing the attached particle system
  (including RNG state), physics world (settings and bodies with entity
  bindings) and keyframe animation players; `ce_resource_registry` also binds
  animation clips by name. A named `ce_resource_registry` binds meshes,
  textures and materials so files stay small and portable. Loading validates
  the whole document and runtime before touching the scene, so failed loads
  leave the scene and runtime intact; instanced batches are runtime GPU state
  and are rejected on save.
- **Assets on demand**: box, plane, sphere, cylinder, cone, torus, capsule and
  disc meshes; checker, kraft paper, gradient, tileable noise, cellular (Worley)
  and radial glow textures generated on the CPU; TGA/PNG texture loading and
  Wavefront OBJ/MTL, glTF 2.0 GLB and Collada DAE model loading.
- **Screenshot capture**: render a deterministic frame to an offscreen
  framebuffer and save a TGA, useful for CI and headless checks.
  `ce_image_write_png()` also exports RGBA8 image buffers as valid PNG files
  (stored, uncompressed deflate blocks) with optional vertical flipping.

The engine itself bundles no third-party code. The desktop build links the
system GLFW and OpenGL libraries; the PS5 build uses the ps5-opengl SDK. The
optional Cardboard Workshop editor vendors Dear ImGui 1.91.9b (MIT) under
`third_party/imgui`; see `THIRD_PARTY_NOTICES.md`.

## Build and run (Linux)

Cardboard Engine is built with **CEBS** (Cardboard Engine Build System). The
old Makefile build commands are retired: running any of them prints a notice
pointing at CEBS, and `make cebs`, `make cebs-test` and `make cebs-doctor`
forward to `./cebs`.

Requirements: a JDK 17 or newer (the `./cebs` launcher compiles CEBS on first
use), a C11 compiler, `pkg-config`, GLFW 3 and an OpenGL 4.6 driver. On
Debian/Arch, install `glfw` and the Mesa/AMD/NVIDIA GL driver. The editor
targets additionally need a C++17 compiler (`c++`/`g++`). Python 3.14
development headers/libraries (`python3-dev`, found through `pkg-config python3`
or `python3-config --embed`) enable the embedded Python scripting runtime; without
them the engine still builds with scripting stubs. Python 3 is also used by the
checked-in code generators.

```sh
./cebs              # opens the interactive build dashboard
./cebs build demo   # builds build/libcardboard.a and build/cardboard_demo
./cebs run demo     # opens the demo at 1600x900
./cebs run clouds   # opens the standalone on-screen cloud viewer
./cebs run water    # opens the on-screen water shader demo
./cebs run sdf-terrain  # opens the procedural SDF terrain demo (1-4 presets, R reseed)
./cebs run raytrace # opens the ray-tracing demo with RTGI enabled
./cebs test         # host unit tests plus hidden-window render regression tests
./cebs run capture  # renders build/cardboard_capture.tga without opening a window
./cebs run arcade   # plays Cardboard Arcade, the 1.0 UI/audio/save showcase
./cebs run arcade-capture  # renders build/arcade_capture.png without opening a window
./cebs run tanks    # plays Cardboard Tanks, a small ricochet tank game
./cebs run tanks-capture  # renders build/tanks_capture.png without opening a window
./cebs run editor   # opens Cardboard Workshop, the standalone ImGui scene editor
./cebs run editor-capture  # renders build/editor_capture.png without opening a window
./cebs --force build shader-prefabs  # regenerate GLSL prefabs from shaders/prefabs/*.hlsl
python3 tools/build_shader_prefabs.py --validate  # validate prefabs with glslangValidator
python3 tools/pypperoni.py gameplay.py -o gameplay.pyce  # seal a script into a .pyce blob
```

To render a frame at another size:

```sh
./build/cardboard_demo --capture frame.tga --size 1920x1080 --frames 4
```

The capture path uses a hidden window and an offscreen framebuffer, so it is
suitable for automated checks. `--frames N` also works without `--capture` for
a bounded windowed run.

### CEBS dashboard and CLI

CEBS (Cardboard Engine Build System) is a self-contained Java build system
that reads `cebs.toml` and offers an interactive terminal dashboard. It needs
only a JDK 17+ to start (the `./cebs` launcher compiles it on first use). The
former Makefile build commands no longer build anything; they print a notice
pointing at CEBS, while `make cebs`, `make cebs-test` and `make cebs-doctor`
forward to `./cebs`.

```sh
./cebs             # dashboard: pick targets, press Enter, watch the build
./cebs build all   # every library, executable and generator
./cebs test        # host unit tests plus render regression tests
./cebs plan test   # print the task graph without building
./cebs clean       # remove build/ and .cebs/state
./cebs doctor      # check compiler, libraries and terminal support
```

The dashboard uses `↑`/`↓` or `j`/`k` to move, `Tab` to switch panes, `Space`
to multi-select, `Enter` to build, `a` to build all artifacts, `x` to cancel,
`c` to clean (with confirmation), `?` for help and `q` to quit. `--plain`
skips the TUI, `--no-color` disables colour, `--ascii` uses ASCII glyphs, and
`-j N`, `--force`, `--debug`, `--release` and `-v` work as expected. Tasks are
cached by SHA-256 signatures of their commands, inputs and compiler depfiles,
so rebuilds are content based. Actions that open a window or read the keyboard
are best run from the CLI, since the dashboard captures their output.

![CEBS dashboard showing the target list, status, task board, log and recent builds](artifacts/cebs/dashboard.png)

See [docs/cebs.md](docs/cebs.md) for the `cebs.toml` reference, the full key
map and the caching model.

### Controls

| Input | Action |
| --- | --- |
| Left/right mouse drag | Orbit the camera |
| `W` `A` `S` `D` | Pan the camera target |
| `Q` / `E` | Lower / raise the target |
| Mouse wheel | Zoom |
| Gamepad right stick | Orbit |
| Gamepad left stick | Pan |
| Gamepad L2/R2 | Zoom |
| `H` | Toggle the HUD |
| `Esc` or gamepad Options | Exit |

## Using the engine

```c
#include "cardboard.h"

int main(void)
{
    ce_app_config config = {
        .title = "My Cardboard Game",
        .width = 1600,
        .height = 900,
        .vsync = true,
    };
    if (!ce_platform_init(&config))
        return 1;

    ce_renderer *renderer = ce_renderer_create();
    ce_scene *scene = ce_scene_create();
    ce_mesh *box = ce_mesh_box(ce_v3_make(1, 1, 1), 2.0f);
    ce_texture *paper = ce_texture_cardboard(512, 7);
    ce_material material = ce_material_default();
    material.albedo = paper;

    ce_entity entity = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, entity, ce_v3_make(0, 0.5f, 0),
                           ce_v3_make(0, 20, 0), ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(scene, entity, box, &material);

    ce_orbit_camera orbit;
    ce_orbit_camera_init(&orbit, ce_v3_make(0, 0.5f, 0), 8.0f);
    ce_camera camera = ce_camera_create(ce_v3_make(0, 3, 8), ce_v3_make(0, 0.5f, 0), 16.0f / 9.0f);

    while (ce_platform_poll()) {
        const ce_input *input = ce_platform_input();
        if (input->key_pressed[CE_KEY_ESCAPE])
            break;

        float dt = ce_platform_delta_time();
        ce_orbit_camera_update(&orbit, &camera, input, dt, true);
        ce_scene_update(scene, dt);

        camera.aspect = (float)ce_platform_width() / (float)ce_platform_height();
        ce_renderer_begin(renderer, &camera, ce_platform_width(), ce_platform_height(),
                          (float)ce_platform_time());
        ce_renderer_draw_scene(renderer, scene);
        ce_renderer_end(renderer);
        ce_platform_present();
    }

    ce_renderer_destroy(renderer);
    ce_mesh_destroy(box);
    ce_texture_destroy(paper);
    ce_scene_destroy(scene);
    ce_platform_shutdown();
    return 0;
}
```

The public API lives in [`include/cardboard.h`](include/cardboard.h). The
renderer, batcher, scene and platform are single-context; create them after
`ce_platform_init()` and destroy them before `ce_platform_shutdown()`.

Shadows and post-processing are enabled by default. The shadow fit is rebuilt
from the current casters every frame, so moving the sun or adding, removing,
moving, or toggling casters cannot leave a stale shadow volume. Use
`ce_scene_set_shadow_caster()` to keep large receivers such as floors and
backdrops out of the shadow map, and
`ce_renderer_set_shadows_enabled()` / `ce_renderer_set_post_process_enabled()`
to toggle the passes at runtime. Draw HUD or debug overlays after
`ce_renderer_end()` so the post pass does not filter them.

Volumetric clouds are off by default, and their CPU noise volumes are only
generated when clouds or cirrus are first enabled. Configure the main layer with
`ce_cloud_settings_default()` (or a tuned `ce_cloud_settings_preset()` such as
cumulus, stratus, cumulonimbus, cirrus or stratocumulus) and
`ce_renderer_set_clouds()`, then call `ce_renderer_set_clouds_enabled()`.
The default cumulus deck is a `900 x 84 x 900` box at `y = 44` with coverage
`0.64`, density `0.18` and 56 steps. `CE_CLOUD_PRESET_STRATOCUMULUS` gives a
low broken deck tuned for lumpy cells and ragged gaps. `center` and `size`
place the world-space box (use a wide, moderately deep box for a cloud deck),
while `coverage`, `density`, `speed`, `steps`, `wind_direction`, `detail`,
`warp` and `evolution` control the shape, opacity, wind, morphing and raymarch
quality. Density comes from a tileable weather map plus 64³ Perlin-Worley
shape and 32³ detail volumes, generated once when clouds are first enabled, so
the marching path is mostly texture fetches. Low-frequency weather sets cloud
systems, coverage is a smooth threshold, and each cloud's top grows from its
local weather strength and the 3D shape field over a flat base; the shape is
sampled at three scales (sized to the deck thickness, so deep storm boxes grow
broad towers rather than thin spires) and carved by two-scale Worley fBm
erosion that is stronger at the base. `light_steps`, `scattering`,
`silver_lining`, `powder` and `brightness` tune the scattering model: sun
light marches to the cloud-box exit through a cheaper matching density field
(capped at 0.8 of the box height), multiple-scattering octaves fade toward
isotropic, a Beer-powder term darkens wispy edges, and silver lining adds
forward scattering around the sun. The sky pass intersects the camera ray with
the box, marches it with perspective-weighted steps and interleaved-gradient
(blue-noise-like) jitter, and writes cloud opacity into sky alpha so the
composite pass can apply a small alpha-weighted blur that melts raymarch grain
and softens cloud edges without bleeding the clear sky. The procedural sky
uses an exponential horizon falloff with a soft solar aureole, and aerial haze
fades distant deck edges into it.

High-altitude cirrus is a separate layer: configure it with
`ce_cirrus_settings_default()` and `ce_renderer_set_cirrus()`, then enable it
with `ce_renderer_set_cirrus_enabled()`. It defaults to a thin `1800 x 60 x
1800` sheet at `y = 180` with coverage `0.46`, density `0.016` and 16 steps
(clamped to 4–32). Its `pattern` selects `CE_CIRRUS_PATTERN_CIRRUS` (stretched
wind-aligned weather bands, a slow domain warp, shape erosion and Worley-ridge
filaments) or `CE_CIRRUS_PATTERN_CIRROCUMULUS` (patches of small rounded ice
cloudlets arranged in rippled rows, a "mackerel sky"). Both are lit with
ice-phase forward scattering and blue zenith fill; `ce_cirrus_settings_preset()`
returns tuned settings for either pattern (cirrocumulus uses 28 steps for the
small cells). The layer can render while the main cloud layer is disabled,
composites with it in entry-depth order, is reported in
`ce_render_stats.cirrus_steps`, and does not cast ground shadows.

Clouds can also shade the scene: `shadow_strength` (0–1) makes the mesh shader
march `shadow_steps` samples toward the sun through the same density field, so
moving cloud shadows of the deck darken direct sunlight on the ground and
props. `shadow_softness` controls the penumbra. The march is skipped entirely
while the strength is zero, which is the default.

`ce_renderer_set_sky_scale()` is the main performance control: it renders the
whole sky/cloud march at a fraction of the viewport and upscales the result.
0.5 cuts cloud fragment work by 4× and suits integrated GPUs such as the Vega 8;
0.75 keeps edges crisper; 1.0 (the default) raymarches at native resolution.
Geometry, shadows and the 2D overlay stay full resolution, and
`ce_render_stats.sky_scale_percent` reports the effective sky resolution.
Sun-transmittance taps and ground cloud shadows use a cheaper weather+shape
lookup (with the same box-edge fade, without warp or detail erosion), so
self-shadowing no longer dominates the cloud cost. The model is adapted from
the MIT-licensed @takram/three-clouds; see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

`./cebs run clouds` opens [`examples/cloud_view`](examples/cloud_view/main.c), a
windowed orbit view of the cumulus deck and the cirrus sheet above it. It is
the same render path as any other frame: the sky pass draws into the window's
default framebuffer and `ce_platform_present()` shows it — no offscreen
capture target is involved. The viewer defaults to `sky_scale = 0.75`,
coverage `0.64` and enables both layers; `--preset NAME` selects cumulus,
stratus, cumulonimbus, cirrus or stratocumulus, `--cirrus-pattern
cirrus|cirrocumulus` (or `--cirrocumulus`) switches the high layer, and
`--coverage F`, `--no-cirrus`, `--cirrus-only` (main deck off),
`--cirrus-coverage F` and `--target-y Y` help compare and frame captures.

`./cebs run water` opens [`examples/water_demo`](examples/water_demo/main.c), an
orbitable cardboard pond that shows the water material in context: displaced
swells on a subdivided surface, a checker-tile bed seen through chromatic
refraction and moving caustics, a pillar and crates cutting the waterline and
mirrored in the surface, floating crates, a bobbing buoy and sunken props that
reveal the refraction offset and absorption gradient. Drag to orbit, use the
wheel to zoom, `H` toggles the HUD and Escape quits. `--capture PATH` (TGA, or
PNG with a `.png` suffix), `--size WxH`, `--frames N`, `--time SECONDS`,
`--hidden`, `--no-post` and `--msaa N` behave as in the other demos:

```sh
./build/cardboard_water --capture water.png --size 1280x720 --frames 3
```

Ray tracing is opt-in and off by default:

```c
ce_renderer_set_raytracing_enabled(renderer, true);
ce_raytracer *tracer = ce_renderer_raytracer(renderer);
ce_raytracer_set_kernel(tracer, CE_RAYTRACE_KERNEL_AUTO); /* or an explicit kernel */
/* Render frames as usual; ce_renderer_end() still runs post-process and blit. */
```

While enabled, `ce_renderer_draw_scene()` replaces the forward mesh pass with a
traced frame using the renderer's sun, ambient, backdrop, fog, shadow and
GI-toggle settings; `ce_render_stats` reports `raytracer_passes`,
`raytracer_kernel` and `raytracer_triangles`. In ray-traced mode
`ce_renderer_set_gi_enabled()` and `ce_renderer_set_gi_strength()` switch the
ray tracer's diffuse global illumination instead of the forward RSM bounce.

`ce_raytrace_settings_default()`/`ce_raytracer_set_settings()` also control
samples (1–8), reflection bounces (0–4), shadows, reflections, global
illumination (`global_illumination`, `gi_rays` 1–8, `gi_strength` 0–2), the
non-ML RTGI denoiser (`denoise`, `denoise_iterations` 1–5), internal trace
resolution (`render_scale` 0.25–1.0) and GI band downsampling
(`gi_downsample` 1–4) for direct `ce_raytracer_trace()` use. With GI enabled,
cosine-weighted hemisphere rays replace the hemispheric ambient term at the
primary hit only, bouncing sun and emissive colour through up to
`max_bounces` diffuse hits; sampling is deterministic per pixel and matches
between the GPU kernels and CPU fallback, and raising `gi_rays` or `samples`
reduces noise.

The defaults target interactive 60 FPS on integrated GPUs such as Vega 8:
one reflection bounce, one GI ray, denoising on with 2 iterations, internal
tracing at `render_scale` 0.35 and GI traced on every other 8-row band
(`gi_downsample` 2). A wave-aligned fill pass expands the band GI vertically
before the denoiser, a single-gather 5×5 prefilter feeds cheaper 3×3 (0.25 /
0.5 / 0.25) a-trous wavelet iterations, and the resolver only shades GI on
primary hits. Raise `render_scale` and `gi_downsample` to 1.0 for
full-resolution stills; on the Vega 8 test machine the 1280×720 default runs
around 20 ms/frame instead of seconds per frame before the BVH split fix and
downsampling.

When GI and `denoise` are both on (the default, two iterations), a classical
variance-guided à-trous wavelet denoiser filters the demodulated GI
irradiance while leaving direct light untouched: a robust geometry-weighted
5×5 prefilter clamps fireflies, shading-normal/tangent-plane weights stop edges
at geometry boundaries, and residual-variance luminance weights smooth the
remaining noise without darkening sparse GI. The same filter runs as banded
fragment passes on the GPU and as a C mirror on the CPU; `ce_raytrace_stats`
reports `denoised` and the process is deterministic on both paths. Blended
materials, point lights, particles, clouds and cubemaps are not part of the
ray-traced frame, and albedo textures are resampled to 256². The
GCN/Cyan/TeraScale kernels compile and match the CPU reference on the desktop
Radeon test machine, but the Cyan Skillfish/PS5 and TeraScale 3 hardware paths
are experimental and unvalidated on real hardware; an unavailable kernel falls
back to CPU and reports it in its stats. See [docs/rendering.md](docs/rendering.md).

`./cebs run raytrace` opens [`examples/raytrace_demo`](examples/raytrace_demo/main.c),
an orbitable scene built to show traced reflections and ray-traced global
illumination at once: red, green and blue emissive pillars beside matte
painted blocks, a cardboard crate and a mirror-like metal sphere. RTGI is on
by default (1 GI ray, 1 reflection bounce, one primary sample, denoiser on
with 2 iterations, `render_scale` 0.35 and `gi_downsample` 2); in the window
drag to orbit, use WASD/QE to pan and the wheel to zoom, `G` toggles GI, `D`
toggles the denoiser, `K` cycles the requested kernel (auto, GCN 5.1, Cyan,
TeraScale, CPU), `P` toggles post-processing, `H` hides the HUD and Escape
quits. The demo also accepts `--size WxH`, `--frames N`, `--hidden`,
`--yaw/--pitch/--distance/--fov`, `--kernel auto|gcn51|cyan|terascale|cpu`,
`--gi-rays 1..8`, `--gi-strength 0..2`, `--bounces 0..4`, `--samples 1..8`,
`--denoise-iterations 1..5`, `--render-scale 0.25..1`,
`--gi-downsample 1..4`, `--no-gi`, `--no-denoise`, `--no-post`, and
`--capture PATH` to render deterministically to a TGA or PNG (`.png` suffix)
offscreen, e.g.:

```sh
./build/cardboard_raytrace --capture raytrace.png --size 1280x720 --gi-rays 4
```

The denoiser removes most single-sample RTGI grain; use `--no-denoise` to
compare the raw estimate or raise `--samples`/`--gi-rays` for converged
captures. Traced frames and denoiser passes are split into horizontal bands so
large GI frames do not trip a GPU watchdog on modest hardware.

Global illumination is also opt-in: `ce_renderer_set_gi_enabled()` and
`ce_renderer_set_gi_strength()` (0–2) enable the reflective-shadow-map bounce.
The RSM stores outgoing radiance and normals for opaque geometry at
512², and the mesh shader gathers nearby texels using world positions. This is
diffuse one-bounce GI only; it is independent of shadow-map and post toggles.

Alpha-cutout materials (`alpha_cutoff > 0`) are alpha-tested in the shadow
depth pass, so cutout props cast shadows with real holes and single-sided cards
still occlude. Blended materials (`state.blend != CE_BLEND_NONE`) and
semi-transparent tints (`tint.w < 1`) are excluded automatically from the
shadow map because the depth pass has no blending. The mesh shader supports
alpha-cutout discard and alpha, additive or multiply blending; blended
materials are sorted and drawn after opaque geometry. The full rules and
render-test coverage are in [docs/rendering.md](docs/rendering.md).

Particles are CPU-simulated and drawn by the renderer. Create a pool, describe
the puff, then attach it to the scene so `ce_renderer_draw_scene()` submits the
live particles as soft billboards after transparent geometry (stats:
`particle_draws` and `particles_drawn`):

```c
ce_particles *sparks = ce_particles_create(512);
ce_particle_desc puff = ce_particle_desc_default();
puff.position = ce_v3_make(0, 1, 0);
puff.color_start = ce_color_make(1.0f, 0.5f, 0.1f, 1.0f);
ce_scene_set_particles(scene, sparks);

/* Per frame: */
ce_particles_update(sparks, dt);
ce_particles_emit(sparks, &puff, 4);
```

`ce_tween_start()` / `ce_tween_update()` give delayed, looping or ping-pong
eased values for driving transforms and UI; `ce_ease()` exposes the raw curves.
Hierarchy, bounds and picking are available through `ce_scene_set_parent()`,
`ce_scene_world_position()`, `ce_scene_entity_bounds()`,
`ce_scene_overlap_sphere()` and `ce_scene_raycast()` (with `ce_mesh_raycast()`
for standalone meshes). `ce_post_fx_default()` and
`ce_renderer_set_post_fx()` control vignette, grain, scanlines and chromatic
aberration without changing the default look.

## Gameplay systems

The gameplay modules are portable C11 with no OpenGL dependency, so they can
be unit-tested on the host and reused on PS5:

```c
/* Physics: fixed 60 Hz steps, spheres and boxes, optional ground plane. */
ce_physics *world = ce_physics_create();
ce_physics_set_ground(world, true, 0.0f);
ce_physics_body_desc body = ce_physics_body_desc_default();
body.position = ce_v3_make(0, 4, 0);
body.radius = 0.5f;
body.restitution = 0.4f;
body.entity = crate_entity;           /* optional scene binding */
int id = ce_physics_add_body(world, &body);
/* Per frame: */
ce_physics_update(world, scene, dt);

/* Keyframe animation with events. */
ce_anim_clip *clip = ce_anim_clip_create("door");
int track = ce_anim_clip_add_track(clip, CE_ANIM_POSITION, CE_ANIM_SMOOTH);
ce_anim_clip_add_key(clip, track, 0.0f, ce_v3_make(0, 0, 0));
ce_anim_clip_add_key(clip, track, 1.0f, ce_v3_make(0, 3, 0));
ce_anim_clip_add_event(clip, 0.5f, "creak");
ce_anim_player player;
ce_anim_player_init(&player, clip);
player.entity = door_entity;
player.on_event = my_event_callback;  /* (name, time, user) */
ce_anim_player_play(&player, false, true);   /* looping ping-pong */
/* Per frame: */
ce_anim_player_update(&player, scene, dt);

/* Input action map: bind keys, mouse, pad buttons, sticks and triggers. */
ce_input_map *actions = ce_input_map_create();
int move = ce_input_map_add_action(actions, "move", 0.0f);
int jump = ce_input_map_add_action(actions, "jump", 0.0f);
int look = ce_input_map_add_action(actions, "look", 0.2f);  /* deadzone */
ce_input_map_bind_key(actions, move, CE_KEY_W, 1.0f);
ce_input_map_bind_key(actions, move, CE_KEY_S, -1.0f);
ce_input_map_bind_pad(actions, jump, CE_PAD_CROSS, 1.0f);
ce_input_map_bind_pad_axis(actions, look, CE_PAD_AXIS_RIGHT_X, 1.0f);
/* Per frame: */
ce_input_map_update(actions, &input);
if (ce_input_map_pressed(actions, jump)) { /* ... */ }

/* Timers and scheduler. */
uint32_t spawn = ce_scheduler_every(scheduler, 2.0f, spawn_enemy_cb, state);
ce_scheduler_after(scheduler, 10.0f, end_wave_cb, state);
ce_scheduler_cancel(scheduler, spawn);
ce_scheduler_update(scheduler, dt);

/* Jobs: parallel loops and main-thread deferred calls. */
ce_jobs *jobs = ce_jobs_create(0);            /* 0 = CPUs - 1 */
ce_jobs_parallel_for(jobs, count, 0, update_chunk, &chunk_state);
ce_jobs_run(jobs, background_job, job_state);
ce_jobs_defer(jobs, apply_on_main_thread, result);
ce_jobs_wait_idle(jobs);
ce_jobs_flush_deferred(jobs);

/* Audio: bus routing and per-bus effect chains. */
int sfx_bus = ce_audio_mixer_bus_find(mixer, "sfx");
int custom = ce_audio_mixer_bus_add(mixer, "Ambience", sfx_bus);
ce_audio_mixer_bus_set_gain(mixer, custom, 0.8f);
ce_audio_fx_params delay = ce_audio_fx_params_default(CE_AUDIO_FX_DELAY);
ce_audio_mixer_effect_add(mixer, CE_AUDIO_BUS_MASTER, CE_AUDIO_FX_LIMITER, NULL);
ce_audio_mixer_effect_add(mixer, custom, CE_AUDIO_FX_DELAY, &delay);

/* 2D physics: circles and oriented boxes, sensors, queries and joints. */
ce_physics2d *world2d = ce_physics2d_create();
ce_physics2d_body_desc floor = ce_physics2d_body_desc_default();
floor.type = CE_PHYSICS2D_STATIC;
floor.shape = CE_PHYSICS2D_BOX;
floor.half_extents = ce_v2_make(10.0f, 0.5f);
floor.position = ce_v2_make(0.0f, -0.5f);
int floor_id = ce_physics2d_add_body(world2d, &floor);
ce_physics2d_body_desc player = ce_physics2d_body_desc_default();
player.radius = 0.4f;
player.position = ce_v2_make(0.0f, 3.0f);
int player_id = ce_physics2d_add_body(world2d, &player);
ce_physics2d_hit hit;
ce_physics2d_raycast(world2d, ce_v2_make(0, 3), ce_v2_make(0, -1), 10.0f,
                     0xFFFFFFFFu, false, &hit);
ce_physics2d_step(world2d, dt);              /* dt clamped to 0..0.1 s */
(void)floor_id; (void)player_id;

/* Networking: simulator for tests/offline, UDP when sim is NULL. */
ce_netsim *sim = ce_netsim_create(1234u);
ce_net_node *server_node = ce_net_node_create(sim, "server", on_event, NULL);
ce_net_node *client_node = ce_net_node_create(sim, "client", on_event, NULL);
ce_net_node_listen(server_node);
ce_net_node_connect(client_node, "server");
ce_net_rpc_register(server_node, "add", on_add_rpc, NULL);
ce_net_node_poll(server_node, dt);
ce_net_node_poll(client_node, dt);
ce_netsim_advance(sim, dt);

/* AI: typed blackboard, behavior tree, steering and a navgrid flow field. */
ce_blackboard *board = ce_blackboard_create();
ce_blackboard_set_float(board, "speed", 2.5f);
ce_bt *bt = ce_bt_create(board);
int root = ce_bt_add_node(bt, CE_BT_SEQUENCE, "patrol");
int move = ce_bt_add_node(bt, CE_BT_ACTION, "move");
ce_bt_add_child(bt, root, move);
ce_bt_set_action(bt, move, patrol_action, patrol_state);
ce_bt_status ai_status = ce_bt_tick(bt, dt);

ce_steering *steering = ce_steering_create();
ce_steering_agent_desc agent_desc = ce_steering_agent_desc_default();
agent_desc.wander_seed = 1234u;
int agent = ce_steering_add_agent(steering, &agent_desc);
ce_v2 seek = ce_steering_seek(steering, agent, ce_v2_make(10.0f, 0.0f));
ce_steering_crowd_desc crowd = ce_steering_crowd_desc_default();
int neighbors = 0;
ce_v2 group = ce_steering_crowd(steering, agent, &crowd, &neighbors);
ce_steering_apply(steering, agent, ce_v2_make(seek.x + group.x, seek.y + group.y), dt);

ce_navgrid_build_flow_field(navgrid, ce_v2_make(42.0f, 18.0f));
ce_v2 flow_dir;
if (ce_navgrid_flow_direction(navgrid, agent_pos, &flow_dir)) {
    ce_steering_apply(steering, agent,
                      ce_v2_make(flow_dir.x * 8.0f, flow_dir.y * 8.0f), dt);
}
(void)ai_status; (void)neighbors;
```

`ce_physics_update()` advances a fixed-timestep accumulator (with a substep
cap) and writes the interpolated body positions back to bound entities. Bodies
are spheres or oriented boxes; collisions include sphere–sphere, sphere–box,
box–box and ground contacts, resolved with impulses (restitution and Coulomb
friction) plus positional correction. Triggers are not simulated as sensors
yet, and there is no shape rotation integration beyond the transform you set.

`ce_physics2d_step()` clamps its timestep to 0..0.1 s, applies gravity and
accumulated forces, solves contacts and joints with sequential impulses, then
integrates positions and emits sensor enter/exit edges. Bodies and joints are
runtime-only handles owned by the world. The job pool never blocks the caller
of `ce_jobs_run()`; deferred calls run on whichever thread calls
`ce_jobs_flush_deferred()`. The networking stack is driven by per-frame
`ce_net_node_poll()` calls, with `ce_netsim_advance()` moving simulated time,
and replication uses channel 7 (`CE_NET_REPLICATION_CHANNEL`) for spawn,
despawn and dirty state updates while clients keep read-only mirror copies.

The AI helpers are runtime-only state. `ce_blackboard_*` stores up to 128 typed
entries in insertion order; getters fail on a type mismatch and strings are
truncated to 127 bytes. Behavior trees use handle-indexed nodes (256 maximum,
16 children each), tick from the root with a `dt` and keep finished child
statuses until the next run; leaves are caller callbacks. Steering forces do
not mutate agents until `ce_steering_apply()`, neighbour queries require
matching layers/masks both ways, and `ce_steering_crowd()` combines
separation, alignment and cohesion using `ce_steering_crowd_desc`. Flow fields
are built once from a snapped goal and answer per-cell cost and direction
queries until walkability, costs or movement rules change; pair them with
steering for movement.

Scene helpers for gameplay code: `ce_scene_set_tags()` / `ce_scene_add_tag()` /
`ce_scene_has_tag()` / `ce_scene_find_with_tag()` search by tag bitmask;
`ce_scene_set_active()` pauses motion and hides an entity together with its
children in the renderer and picking; `ce_scene_clone()` duplicates an entity's
transform, renderer, light, shadow, motion and tags into a
fresh independent entity; `ce_scene_despawn_recursive()` removes a subtree; and
`ce_scene_set_parent_keep_world()` reparents (or unparents) while preserving the
world transform.

Procedural motion and noise helpers live alongside the existing math API:
`ce_spring_init/update/impulse`, `ce_smooth_damp` / `ce_smooth_damp_v3`,
`ce_camera_shake_default/add/update/apply` (feed trauma, apply after the camera
update), `ce_noise3`, `ce_fbm3`, `ce_worley2`, `ce_catmull_rom_v3`,
`ce_bezier3_v3`, `ce_v3_reflect/project/reject/rotate_around`, HSV colour
conversion and `ce_rng_int` / `ce_rng_chance`. `ce_texture_cellular()` builds a
tileable Worley-pattern texture. The HUD batcher adds `ce_batcher_rounded_rect`,
`ce_batcher_polygon`, `ce_batcher_arc`, `ce_batcher_dashed_line`,
`ce_batcher_text_centered` and `ce_batcher_text_right`.

RC5 adds the card, inventory, save-slot, sprite-sheet and spatial-hash
helpers; they are equally portable and follow the same create/use/destroy
pattern:

```c
/* Card deck: library definitions, named piles, seeded shuffle. */
ce_card_library *lib = ce_card_library_create();
ce_card_def strike = {"Strike", "Attack", "Deal 6 damage", 1, 6, 0};
int strike_def = ce_card_library_add(lib, &strike);
ce_deck *deck = ce_deck_create(lib);
int draw = ce_deck_add_pile(deck, "draw");
int hand = ce_deck_add_pile(deck, "hand");
ce_deck_seed(deck, 42);
ce_deck_add_cards(deck, draw, strike_def, 10, false);
ce_deck_shuffle(deck, draw);
ce_deck_draw_n(deck, draw, hand, 5);

/* Inventory: stack limits, transfers and sorting. */
ce_inventory *bag = ce_inventory_create(24);
ce_item_def potion = {"potion", "Potion", "consumable", 0.5f, 5, 25, 0};
int potion_def = ce_inventory_register_item(bag, &potion);
ce_inventory_add(bag, potion_def, 12);   /* 5 + 5 + 2 across slots */
ce_inventory_sort(bag);

/* Save slot: any payload bytes plus metadata, CRC32 checked on load. */
ce_savegame_meta meta = ce_savegame_meta_default();
copy_text(meta.title, sizeof(meta.title), "Floor 3");
meta.timestamp = 1700000000u;
uint8_t state[4] = {1, 2, 3, 4};
ce_savegame_save("/path/to/saves", "slot_1", &meta, state, sizeof(state));
void *loaded = NULL;
size_t loaded_size = 0;
if (ce_savegame_load("/path/to/saves", "slot_1", &meta, &loaded, &loaded_size)) {
    /* use loaded; */
    ce_savegame_free(loaded);
}

/* Sprite clip and player; events fire when entering a frame. */
ce_sprite_sheet *sheet = ce_sprite_sheet_create(4, 2);
ce_sprite_clip_desc walk = ce_sprite_clip_desc_default();
walk.frame_count = 8;
for (int i = 0; i < 8; ++i) {
    walk.frames[i] = i;
    walk.durations[i] = 0.1f;
}
ce_sprite_anim *anim = ce_sprite_anim_create(sheet, &walk);
ce_sprite_player *sprite = ce_sprite_player_create(anim);
ce_sprite_player_play(sprite);
/* Per frame: */
ce_sprite_player_update(sprite, dt, on_sprite_event, user);
float u0, v0, u1, v1;
ce_sprite_player_uv(sprite, &u0, &v0, &u1, &v1);

/* Spatial hash: upsert boxes, query a circle, ids sorted ascending. */
ce_spatial2d *grid = ce_spatial2d_create(-50, -50, 100, 100, 4.0f);
ce_spatial2d_upsert(grid, 7, ce_v2_make(1, 2), ce_v2_make(3, 4));
int hits[16];
int hit_count = ce_spatial2d_query_circle(grid, ce_v2_make(2, 3), 1.5f, hits, 16);
```

## Audio, UI and scene save/load

The 1.0 alpha adds three portable subsystems alongside the renderer:

```c
/* Audio: a software mixer; the OpenAL device is optional. */
ce_audio_mixer *mixer = ce_audio_mixer_create(48000);
ce_audio_sound *echo = ce_audio_sound_load_wav("assets/echo.wav");
ce_audio_sound *blip = ce_audio_sound_create_tone(880.0f, 0.1f, 0.6f,
                                                  CE_AUDIO_WAVE_TRIANGLE);
ce_audio_voice_desc desc = ce_audio_voice_desc_default();
desc.bus = CE_AUDIO_BUS_SFX;
desc.spatial = true;
desc.position = crate_position;
desc.lowpass_cutoff = 6000.0f;        /* optional per-voice filters */
desc.lowpass_resonance = 0.9f;
desc.highpass_cutoff = 120.0f;
ce_audio_mixer_play(mixer, echo, &desc);
ce_audio_device_start(mixer);         /* streams the mix if OpenAL is built in */

/* UI: immediate mode, keyed by stable string ids. */
ce_ui *ui = ce_ui_create();
/* Each frame, after the 3D pass: */
ce_batcher_begin(batcher, width, height);
ce_ui_begin(ui, batcher, width, height, input, dt);
ce_ui_panel(ui, (ce_ui_rect){20, 20, 360, 300}, "SETTINGS");
if (ce_ui_button(ui, "start", "START ROUND", (ce_ui_rect){32, 70, 200, 48}))
    start_round();
ce_ui_slider(ui, "master", "MASTER", (ce_ui_rect){32, 130, 200, 48},
             &master_volume, 0.0f, 1.0f);
bool submitted = false;
ce_ui_text_input(ui, "name", "PLAYER", (ce_ui_rect){32, 190, 200, 46},
                 player_name, sizeof(player_name), &submitted);
ce_ui_rect log_rect = {32, 250, 200, 80};
float offset = ce_ui_scroll_begin(ui, "log", log_rect, log_content,
                                  &log_scroll);   /* clips + handles wheel/keys */
/* draw log lines at y - offset ... */
ce_ui_scroll_end(ui);
ce_ui_end(ui);
ce_batcher_end(batcher);

/* Scene save/load with named resources and optional runtime state. */
ce_resource_registry *registry = ce_resource_registry_create();
ce_resource_registry_bind_mesh(registry, "crate", crate_mesh);
ce_resource_registry_bind_material(registry, "crate_mat", &crate_material);
ce_resource_registry_bind_texture(registry, "cardboard", cardboard_texture);
ce_resource_registry_bind_anim_clip(registry, "lamp_spin", lamp_clip);
ce_scene_runtime runtime = {physics, players, player_count};
ce_scene_save_json_ex(scene, registry, &runtime, "save.json"); /* v2 */
ce_scene_load_json_ex(scene, registry, &runtime, "save.json");
/* scene + particles + physics + players unchanged on error */
```

Bind every mesh and every texture used by a material before saving. Materials
whose addresses or values match a bound material are stored by name; other
materials are written inline with their texture names. Entity handles change
after a successful load, so look entities up again with `ce_scene_find()`.
The plain `ce_scene_save_json()` / `ce_scene_load_json()` pair keeps writing
and reading version 1 documents; passing a non-NULL runtime descriptor to the
`_ex` variants writes version 2 with a `"runtime"` object, and loading either
version accepts the `_ex` API. Version 2 covers the attached particle pool
(including RNG state so emission continues deterministically), the physics
world (settings, bodies and entity bindings) and keyframe animation players
(referencing registry clips plus time, speed, loop/ping-pong flags and custom
channels). Callbacks and user pointers on physics contacts and animation
players stay owned by the target and are never serialized. Scenes containing
instanced batches are still rejected on save.

`./cebs run arcade` (source: [`examples/arcade_demo`](examples/arcade_demo/main.c))
ties the systems together in a small reaction game: name yourself in the text
input, hit the glowing crate by clicking its pad or pressing `1`-`9`, tune the
controls in the panel, scroll through the clipped event log, and save or load
the whole stage plus particles, physics and the lamp animation player, with
score, best score and mode stored in entity tags. `./cebs run arcade-capture`
renders a deterministic PNG frame in a hidden window instead.

`./cebs run tanks` (source: [`examples/tanks`](examples/tanks/main.c)) is a small
complete game: four missions of ricocheting shells, mines, breakable crates and
six kinds of enemy tank. Drive with WASD, aim with the mouse, fire with left
click and lay mines with Space. `--autoplay` lets the AI play for you. The rules
in `sim.c` never touch rendering or audio, so runs are deterministic per seed.

## Cardboard Workshop editor

`./cebs run editor` (source: [`examples/editor/main.cpp`](examples/editor/main.cpp))
opens **Cardboard Workshop**, a standalone OpenGL scene editor built with the
vendored Dear ImGui 1.91.9b on top of the engine renderer and the headless
Workshop editing core. It opens on a starter studio scene and lets you:

- orbit (right-drag or Alt+left-drag), pan (middle-drag) and zoom (wheel) the
  viewport, click entities to select them and frame the selection with `F`
  (`Shift+F` frames everything);
- move, rotate and scale the selection with world-axis gizmos (`W` / `E` / `R`)
  or edit exact values in the inspector;
- switch material presets or edit tint, roughness, metalness, emissive,
  cutoff, normal maps, render state (depth, cull, blend), water materials and
  contact shadows live, and add or remove point lights, spin/bob motion, tag
  bits and visibility/active flags;
- manage the hierarchy (search, rename, duplicate with `Ctrl+D`, delete,
  unparent) and add built-in primitive meshes or lights from the Add menu;
- undo and redo every edit with `Ctrl+Z` / `Ctrl+Shift+Z`, and open, save or
  save-as `cardboard-scene` JSON with `Ctrl+O` / `Ctrl+S` / `Ctrl+Shift+S`;
- play the scene with **Play** (F5), **Pause** (F6), **Stop/restore**
  (Shift+F5) and single-frame **Step** (F7), simulating motion, rigid-body
  physics, particle emitters and animation players; add per-entity box,
  sphere or capsule bodies, dust/sparks/smoke/fire particle emitters and bind
  keyframe animation clips to entities;
- work in a right-hand tabbed panel: **Inspector** (default), **World** with
  live renderer settings (sun, ambient, fog, exposure, tone mapping, shadows,
  cascades, TAA, SSAO, bloom, GI, clouds, cirrus, time of day, light shafts,
  cloud temporal reprojection, ray tracing toggle and simulation gravity),
  **Assets** for importing models and textures, spawning models, applying
  textures and capturing/instantiating/saving/loading prefabs, **Animate** for
  authoring keyframe clips/tracks/keys and scrubbing bound entities, and
  **Python** with a scratchpad that runs through the engine's
  `ce_pyscript_*` host callbacks and exposes numeric scene queries, playback
  and physics helpers;
- work across five more right-panel tabs (the strip wraps into two rows):
  **Gameplay** for a card deck workbench, inventory slot editor and scene
  save slots under `/tmp/opencode/cardboard_editor_saves` (save, list, load
  back into the editor and delete); **2D** for a live `ce_physics2d` preview
  with run/pause and add-body controls, a spatial-hash preview with
  box/circle/point queries and a sprite-sheet animation preview with timeline
  scrubbing and fired-event log; **AI** for a clickable navgrid with A* path
  and optional flow-field arrows, steering agents that chase a target while
  the scene plays, an inline-editable blackboard and a behavior-tree view with
  Tick/Reset; **Audio** for master volume, optional device output (disabled
  during capture), bus gains/mute/solo/routing, custom buses, master reverb
  settings, per-bus effect chains and a 440 Hz sine test tone; and **Events**
  for the event bus (emit, sticky, queue, delayed, flush, history and a
  wildcard listener log) plus localization tables, formatting samples and the
  missing-key list;
- manage a multi-selection hierarchy with collapse arrows, `Ctrl`-click
  selection, drag-and-drop reparenting, an eye column for visibility and
  context menus, and add labels to undo checkpoints;
- use the console panel (hidden by default, toggle with `` ` `` or
  View > Console) with captured engine logs, history and commands for
  selection, spawning, transforms, lighting, playback (`sim`), rigid bodies
  (`body`), particle emitters (`emitter`, `emit`), clips (`anim`), time of day
  (`tod`), renderer toggles (`taa`, `rt`, `clouds`, `cirrus`, `shafts`) and
  asset imports/prefabs, plus toolbar toggles for Snap, Views and Console;
- delete, duplicate and frame multi-selections, hold `G` to snap transforms,
  press `H` to hide/show the selection, `Ctrl+A` to select all, `Tab` /
  `Shift+Tab` to cycle entities and `` ` `` to toggle the console.

Scenes reference the editor's built-in meshes, textures and material presets by
registry name (or inline material data), so they stay portable JSON.
`./cebs run editor-capture` renders the editor window to `build/editor_capture.png`
in a hidden window; `./build/cardboard_editor --help` lists `--open`, `--size`,
`--frames` and `--hidden`.

The editor is desktop-only: it needs the GLFW/OpenGL native window and a C++17
compiler, and it is not part of the PS5 build. Physics bodies, particle
emitters, animation clips/players and imported asset ownership are editor
session data; scene files remain portable cardboard-scene v1 JSON, so undo and
save/load continue to work through the headless Workshop core. The World tab
exposes the optional ray tracing toggle alongside the rest of the renderer
feature set.

## Textures and models

`ce_texture_load()` reads a PNG or TGA file into a mipmapped texture, choosing
the decoder from the file extension. `ce_model_load()` chooses a loader from
the model extension:

- `.obj` reads the Wavefront file plus the `.mtl` libraries it references.
  Faces are triangulated, missing normals are generated from the geometry, and
  each material becomes a part with its `map_Kd` diffuse map loaded relative to
  the MTL file.
- `.glb` reads a binary glTF 2.0 container; `.gltf` reads the JSON form with
  external buffers. Node transforms are baked into the vertices, triangle
  strips and fans are expanded, and PBR base colour, metallic, roughness and
  emissive factors become engine materials. Embedded and external PNG textures
  are decoded; JPEG textures are skipped with a warning.
- `.dae` reads Collada geometry (`triangles`, `polylist` and `polygons`) and
  bakes the visual-scene node transforms. Lambert/phong/blinn diffuse colours
  and textures are supported through the usual surface/sampler/image chain;
  PNG/TGA textures are loaded relative to the DAE, and JPEG is skipped.

All three loaders produce the same model parts, so the scene API is unchanged.

```c
ce_texture *paper = ce_texture_load("assets/paper.png");
ce_model *crate = ce_model_load("assets/crate.obj");

/* One entity per material part, all sharing the transform. */
ce_scene_spawn_model(scene, crate, ce_v3_make(0, 0, 0), ce_v3_make(0, 25, 0),
                     ce_v3_make(1, 1, 1));
```

Use `ce_model_part_at()` for read access to each part's mesh, material and
name; copy the material if you want to tweak it for an entity. The model owns
its meshes and textures: destroy the entities first, then call
`ce_model_destroy(crate)`. Loading is synchronous and requires the OpenGL
context. PNG decoding supports non-interlaced greyscale, RGB, palette,
greyscale+alpha and RGBA images at 1/2/4/8/16 bits per sample; 16-bit samples
are reduced to their high byte.

## PlayStation 5

The PS5 backend creates a fullscreen OpenGL 4.6 core context through the
ps5-opengl EGL facade and reads the DualSense through the payload SDK's
ScePad imports. It builds to a relocatable object that the native app
boilerplate links into a folder title; the steps are in
[docs/ps5.md](docs/ps5.md).

```sh
make -f Makefile.ps5 PS5_OPENGL_PREFIX=/path/to/ps5-opengl-sdk/sdk
```

PS5 cross-builds are not part of CEBS yet, so this invokes `Makefile.ps5`
directly. It requires the public PS5 payload SDK and a built ps5-opengl SDK; see
[docs/ps5.md](docs/ps5.md) for prerequisites, packaging and deployment.

## Layout

| Path | Contents |
| --- | --- |
| `include/cardboard.h` | Public API |
| `src/core.c` | Logging, arenas, time, RNG, value/fBm/Worley noise |
| `src/math.c` | Matrices, quaternions, cameras, frustum, ray intersection, splines, HSV, springs, smooth damp, camera shake |
| `src/easing.c` | Easing curves and tween timers |
| `src/particles.c` | CPU particle pool and billboard renderer feed |
| `src/physics.c` | Sphere/box rigid-body physics with fixed timestep and scene binding |
| `src/physics2d.c` | 2D circle/oriented-box rigid-body physics, sensors, queries and joints |
| `src/jobs.c` | Worker-pool job system, parallel loops and deferred calls |
| `src/audiofx.c`, `src/audiofx.h` | Audio bus effect state and DSP (delay, chorus, distortion, EQ, compressor, limiter, width) |
| `src/net.c` | Network simulator, UDP transport, reliable channels, RPCs, blob helpers and replication |
| `src/blackboard.c` | Typed fixed-capacity blackboard for AI state |
| `src/behaviortree.c` | Handle-indexed behavior trees with composites, decorators and callback leaves |
| `src/steering.c` | 2D steering behaviours, crowds, obstacle avoidance and path following |
| `src/cards.c` | Card definition library, multi-pile decks and seeded shuffling |
| `src/inventory.c` | Slot inventories with stacks, transfers and sorting |
| `src/savegame.c` | Versioned, CRC32-checksummed save slots and slot listing |
| `src/sprite.c` | Sprite-sheet grids, clips with events and playback |
| `src/spatial.c` | Bounded 2D spatial hash with exact box/circle/point queries |
| `src/anim.c` | Keyframe animation clips and player |
| `src/inputmap.c` | Named input actions with key/mouse/gamepad bindings |
| `src/scheduler.c` | One-shot and repeating timer scheduler |
| `src/gfx.c` | GL shaders, meshes, instancing, textures, cubemaps, framebuffers |
| `src/shader_prefabs.c` | Built-in shader prefab catalog (metadata; looks up generated GLSL from `shader_prefabs_gen.h`) |
| `src/shader_prefabs_gen.h` | Generated GLSL 460 prefab shader sources (checked in; regenerate with `./cebs --force build shader-prefabs`) |
| `src/shaderlang.c` | Shader language names, extensions and source detection (HLSL/GLSL/Cg) |
| `shaders/prefabs/` | HLSL source for the 44 built-in shader prefabs |
| `tools/hlsl2glsl.py` | Self-contained HLSL/Cg→GLSL 460 translator and validator helper |
| `tools/build_shader_prefabs.py` | Generates `src/shader_prefabs_gen.h` from `shaders/prefabs/` |
| `src/pyscript.c` | Embedded CPython scripting, sandbox, host callbacks and `.pyce` blob loader |
| `tools/pypperoni.py` | Pypperoni-style AOT compiler/sealer for `.pyce` script blobs |
| `src/assets.c` | Primitive meshes and procedural textures |
| `src/image.c` | TGA reader and writer |
| `src/png.c` | PNG reader, deflate inflate and PNG writer |
| `src/model.c` | Wavefront OBJ/MTL loading, model parts and format dispatch |
| `src/gltf.c` | GLB/glTF 2.0 loading |
| `src/dae.c` | Collada DAE loading |
| `src/json.c`, `src/xml.c` | Small JSON and XML parsers used by the model loaders |
| `src/assetio.c`, `src/meshbuild.c` | Asset I/O helpers and indexed mesh construction |
| `src/scene.c` | Entity/component scene and motion |
| `src/renderer.c` | Forward renderer, material passes, MSAA/FXAA, shadows, clouds, GI, sky |
| `src/framefeatures.c` | Portable TAA/motion-vector, cascaded/point shadow, cloud temporal and light-shaft math |
| `src/prefab.c` | Prefab capture/instantiate and CEPREF01/CEPREF02 binary snapshots (full shader material state and instance batches) |
| `src/replay.c`, `src/parity.c` | Replay capture/serialization and image/parity diff reports |
| `src/forge.c`, `src/bundle.c`, `src/watcher.c`, `src/migrate.c` | Material forge, bundles, asset watcher and scene migration |
| `src/script.c`, `src/skin.c`, `src/profiler.c`, `src/font.c`, `src/editor.c` | Scripting, CPU skinning/IK, profiler/debug draw, BDF fonts and Workshop editor core |
| `src/raytracer.c` | Optional in-house ray tracer, BVH, kernel dispatch and CPU fallback |
| `src/kernels/` | GLSL ray-tracing kernels; embedded into `src/raytracer_kernels.h` |
| `tools/embed_raytracer_kernels.py` | Regenerates the embedded kernel header |
| `src/shadow.c` | Light-space shadow/GI fitting and material shadow rules |
| `src/render2d.c` | Batched HUD renderer, shape primitives and 5x7 font |
| `src/navgrid.c` | Navigation grid, blockers, line of sight, A* pathfinding and flow fields |
| `src/camera2d.c` | 2D world/screen camera with zoom, rotation, follow and bounds |
| `src/tilemap.c` | Flagged tilemap, solid overlap, swept AABB collision and drawing |
| `src/sdf_terrain.c` | Procedural SDF terrain fields, raycasts, generated water bodies and Surface Nets mesh extraction |
| `docs/sdf-terrain.md` | SDF terrain field and mesh extraction guide |
| `docs/scripting-and-shaders.md` | Python scripting, Pypperoni-style blobs and HLSL-first shader pipeline |
| `docs/ai.md` | Blackboard, behavior tree, steering and flow-field guide |
| `docs/cebs.md` | CEBS build system guide: `cebs.toml`, CLI, dashboard keys and caching |
| `cebs`, `cebs.toml` | CEBS launcher and declarative build file (the desktop build system) |
| `Makefile`, `Makefile.ps5` | Retired Makefile entry point (prints the CEBS notice) and direct-invocation PS5 cross-build |
| `tools/cebs/` | CEBS Java sources (no third-party dependencies); bootstraps into `tools/cebs/out/` |
| `src/console.c` | Developer console, commands, typed cvars, history and completion |
| `src/eventbus.c` | Immediate and queued named event bus |
| `src/localization.c` | Per-language string tables, fallback and placeholder formatting |
| `src/imageops.c` | CPU RGBA8 resize, crop, flip, rotate, blend, tint, blur and sample |
| `src/timeofday.c` | Analytic time-of-day sun/moon, ambient, sky and fog model |
| `src/platform_glfw.c` | Desktop window, GL context, input |
| `src/platform_ps5.c` | PS5 EGL context and ScePad input |
| `examples/cardboard_demo` | The playable demo |
| `examples/cloud_view` | Standalone on-screen volumetric cloud viewer |
| `examples/water_demo` | Water shader showcase with orbit controls and capture |
| `examples/sdf_terrain_demo` | Procedural SDF terrain showcase with presets and capture |
| `examples/raytrace_demo` | Ray-tracing demo with ray-traced global illumination |
| `examples/arcade_demo` | Cardboard Arcade: UI, audio, particles, runtime scene save/load showcase |
| `examples/tanks` | Cardboard Tanks: a small complete game with navgrid AI, instanced effects and synthesised audio |
| `examples/editor` | Cardboard Workshop: standalone Dear ImGui scene editor |
| `third_party/imgui` | Vendored Dear ImGui 1.91.9b and GLFW/OpenGL3 backends (MIT) |
| `docs/release-1.0.0-alpha1.md` | 1.0.0 Internal Alpha 1 release notes |
| `docs/release-1.0.0-alpha2.md` | 1.0.0 Internal Alpha 2 release notes |
| `docs/release-1.0.0-alpha3.md` | 1.0.0 Internal Alpha 3 release notes |
| `docs/release-1.0.0-beta1.md` | 1.0.0 Beta 1 release notes |
| `docs/release-1.0.0-beta2.md` | 1.0.0 Beta 2 release notes |
| `docs/release-1.0.0-rc1.md` | 1.0.0 Release Candidate 1 release notes |
| `docs/release-1.0.0-rc2.md` | 1.0.0 Release Candidate 2 release notes |
| `docs/release-1.0.0-rc3.md` | 1.0.0 Release Candidate 3 release notes |
| `docs/release-1.0.0-rc4.md` | 1.0.0 Release Candidate 4 release notes |
| `docs/release-1.0.0-rc5.md` | 1.0.0 Release Candidate 5 release notes |
| `tests/ce_tests.c` | Host unit tests |
| `tests/fixtures/pypperoni_demo.py` | Fixture compiled to `build/script_fixture.pyce` for blob tests |

## Limitations

- The desktop backend is Linux-oriented: it links OpenGL entry points directly
  from Mesa/glvnd and uses GLFW for the window. macOS and Windows would need a
  function loader and platform defaults.
- Audio is a software mixer with voice-level low-pass/high-pass biquad filters,
  one master algorithmic reverb (eight damped combs and four allpasses per
  channel), PCM WAV disk streaming and up to 16 world AABB reverb zones. There
  is no Ogg Vorbis/MP3 decoding, convolution or per-voice impulse response, and
  the OpenAL backend is a desktop output path only (PS5 audio output is not
  wired up). Buses and effect chains are runtime-only (not serialized); the
  master algorithmic reverb is separate from the seven bus effects and sits
  after the master effect chain, and each bus's chain is processed serially
  with fixed scratch buffers. The UI toolkit is intentionally small: text input is single-line
  ASCII with horizontal caret scrolling, word wrapping breaks on spaces and
  newlines (no hyphenation), and the layout cursor places rows and equal-width
  columns without measuring widgets or clipping to the area. Custom BDF fonts
  support encodings 0–255 with UI theme integration, but there is no UTF-8
  shaping or complex-script layout.
- Scene serialization covers v1 documents, v2 runtime state and v3 CPU instance
  transforms (`"instances": {"mesh", "transforms"}`), but not callbacks/user
  pointers. Prefabs exclude instanced batches.
- Skeletal animation is CPU-side: joint hierarchies, pose blending, linear-blend
  skinning, two-bone IK and clip state machines are provided, but there is no
  GPU skinning shader path. Desktop Python scripting embeds system CPython
  3.14 when available and runs in a restricted namespace (no imports, file
  access, `eval`/`exec`/`compile` or reflective builtins); the `.pyce` seal is
  checksummed obfuscation rather than cryptographic encryption and is tied to
  the CPython minor version that compiled it. Upstream Pypperoni has no Python
  3.14 fork, so the AOT seal layer is a Cardboard Engine implementation of the
  Pypperoni idea, not the upstream project. PS5 builds have no CPython and use
  the numeric `ce_script_*` interpreter (string literals tokenize to 0, no
  file/system access) with `ce_pyscript_*` stubs. The Workshop editor core
  remains headless. The standalone Cardboard Workshop UI (`examples/editor`)
  is a desktop-only app and is not built for PS5; physics bodies, particle
  emitters, animation clips/players, prefabs and the RC5 gameplay/2D/AI/audio/
  events panel state live only in the editor session and are not stored in
  saved scene JSON (save slots store the scene file itself).
- HLSL is the primary shading language for the built-in prefab catalog: those
  44 prefabs live as HLSL under `shaders/prefabs/` and are compiled to GLSL 460
  by `tools/hlsl2glsl.py` into the checked-in `src/shader_prefabs_gen.h`. The
  translator implements the documented profile used by the prefabs, not the
  full HLSL language, and does not emit SPIR-V; `glslangValidator` is only
  used for optional validation during `python3 tools/build_shader_prefabs.py --validate`. The renderer's internal
  shaders (`src/renderer.c`, `src/render2d.c`, ray-tracing kernels) remain
  GLSL, and `ce_shader_create()` takes GLSL source strings.
- Physics adds capsule and convex-point-set bodies, triggers, runtime-only
  joints and a kinematic character controller. Convex bodies do not rotate,
  joints are not serialized, and the character controller does not push dynamic
  bodies. The CPU particle pool and mesh raycasts are not spatial-accelerated,
  and instanced batches are skipped by scene picking. The separate 2D physics
  world (`ce_physics2d`) supports circles and oriented boxes with static,
  dynamic and kinematic bodies, sensors and pin/distance/spring joints; it has
  fixed capacities (1024 bodies, 128 joints, 4096 contacts and 2048 sensor
  pairs per step), no continuous collision detection, no sleeping, ignores
  sensor-sensor pairs, and its worlds, bodies and joints are runtime-only and
  not serialized or bound to scene entities.
- Jobs on PS5 builds run inline on the calling thread because the console
  build has no pthreads; `ce_jobs_parallel_for()` still makes progress from
  nested calls and when the queue is full, and there are no job priorities or
  work-stealing. Networking is IPv4 UDP only on desktop (no IPv6, encryption
  or NAT traversal) and simulator-only on PS5; replication requires matching
  property layouts on both sides, has no automatic resync for clients that
  join after entities were spawned, and sends dirty properties without delta
  compression; unreliable messages are capped at 1169 bytes and the unreliable
  sequence counter is per peer rather than per channel.
- RC5 subsystem helpers are portable CPU-side runtime state and are not
  serialized by the scene format. Card decks hold 128 definitions, 8 piles and
  256 cards per pile with no deck serialization or rule engine; inventories
  hold 64 slots and 128 definitions, sort only by category then id, and keep
  no history or undo; save slots store opaque bytes without encryption,
  compression, backup rotation or directory creation, and listing scans every
  `.cesav` file in the folder; sprite clips cap at 64 frames and 16 events
  with float timing, carry no atlas packaging or root-motion data, and the
  sheet is only UV metadata over an external texture; the spatial hash is a
  bounded XY grid (4096 items, 16384 cells) that folds border cells and
  answers queries by exact candidate scans in ascending id order, with no
  layers, raycasts or automatic updates.
- AI and navigation helpers are portable CPU-side runtime state and are not
  serialized. Blackboards hold 128 entries with keys up to 31 bytes and strings
  truncated to 127 bytes, with no change notifications. Behavior trees hold at
  most 256 nodes and 16 children per node, leaves are caller callbacks (no
  built-in tasks or serialization), REPEAT and RETRY finish at most one child
  completion per tick, and PARALLEL uses a simple success threshold rather
  than per-child exit conditions. Steering supports 256 agents with O(n)
  neighbour scans (no spatial index), 2D forces and circle obstacle avoidance;
  it does not prevent agent-agent overlap beyond separation or perform
  pathfinding itself. Each navgrid stores one flow field at a time (rebuild it
  when the goal changes); flow costs are in cell-cost units rather than scaled
  by cell size, and fields give per-cell directions without path smoothing or
  local avoidance.
- The renderer uses one 2048² directional shadow map fitted to opaque and
  alpha-cutout shadow casters, with alpha-tested discard for cutout materials.
  Portable APIs for TAA/motion vectors, cascaded/point-light shadows, cloud
  temporal reprojection and light shafts are implemented and host-tested, but
  the GPU shaders/history passes still use FXAA, the single fitted directional
  shadow map, no cloud history buffer and no volumetric god-ray pass.
  Contact shadows remain an optional stylised blob pass. Clouds are two
  independent layers (the main deck plus a high cirrus/cirrocumulus sheet; no
  arbitrary stacked decks), and GI is one diffuse bounce from a 512² RSM rather
  than path-traced global illumination.
- The optional ray tracer traces opaque and alpha-cutout meshes only (blended
  materials are skipped), uses one cached scene per tracer, resamples textures
  to 256×256, and omits point lights, particles, clouds, cubemap skyboxes and
  contact shadows. Its diffuse GI is a sampled hemisphere path (no next-event
  estimation and no specular lobes inside the indirect path), so low
  `gi_rays`/`samples` values are noisy. Its GCN 5.1, Cyan Skillfish and
  TeraScale 3 kernels run on the desktop OpenGL driver, but the PS5/Cyan
  Skillfish and TeraScale 3 hardware-specific paths have not been validated on
  real hardware and are experimental; unsupported kernels fall back to the CPU
  path. `cardboard_raytrace --parity` and `cardboard_image_diff` report per-kernel
  error bounds, but PS5 parity awaits hardware validation.
- The PS5 backend has been type-checked with host EGL/GL headers, but the
  console link and execution have not been run in this repository. The
  `ps5-deploy` loop and DualSense haptics/adaptive-trigger feedback hooks are
  implemented as portable/state plumbing and remain unvalidated on hardware
  (the PS5 backend retains feedback state rather than issuing SDK writes). The
  ps5-opengl stack itself is experimental and not Khronos-certified. See
  [docs/ps5.md](docs/ps5.md).
- The Beta 2 2D modules are portable single-layer helpers: the navigation grid
  is a uniform 2D cell grid (max 1024×1024, no NavMesh, height levels or
  dynamic avoidance), the tilemap is axis-aligned with 16-bit tile ids and its
  draw path ignores camera rotation, and `ce_camera2d_is_visible()` remains a
  conservative rotated-view test (`ce_camera2d_contains_point()` is rotation
  aware; pixel snapping only affects coordinate transforms, not the view
  matrix; zoom-to-fit assumes no rotation). The console, event bus and
  localization tables use fixed or ASCII text buffers and are not wired to
  engine logging; localization plural selection uses explicit
  `.zero/.one/.other` key suffixes (no CLDR plural rules), number formatting is
  ASCII-only, and live tables still need explicit save/load calls to persist.
  The event bus queue/history and sticky storage have fixed capacities (256
  queued, 32 history, 64 sticky). Image processing helpers operate on CPU RGBA8
  buffers only. The time-of-day model sets existing
  renderer sun/ambient/fog/backdrop values (analytic lighting, no GPU sky pass,
  cloud animation or star geometry). SDF terrains are single analytic fields
  over one XZ footprint (no world stitching, LOD or GPU evaluation): the field
  is a bounded approximation suitable for sphere tracing, not an exact unit
  gradient, overhang displacement is not a guaranteed distance bound, and
  extracted meshes close their sides with a skirt by default but stay open at
  the bottom, with Surface Nets resolution capped at 2,000,000 samples
  (auto-coarsened when needed). SDF water is a closed volumetric mesh whose
  top surface is a single level at `water_level` (no flow, tides or separate
  per-lake heights; the underside follows the submerged bed); at most 12
  seeded basins are carved, and body classification samples a grid capped at
  128 cells per axis, so areas/bounds are approximate and tiny puddles may be
  skipped.
- Asset and scene migration, content-hashed bundles (`ce_bundle_*`), the
  poll-based asset watcher (`ce_asset_watcher_*`) and the procedural material
  forge (`ce_forge_*`) are portable tooling APIs; there is no automatic asset
  import/conversion pipeline, and the watcher requires callers to poll it.
  Asset loading itself remains synchronous, and the demo's cardboard textures
  remain procedural. Replay files and diff tooling exist as APIs/CLIs without a
  turnkey headless replay runner in the demos.

## Credits and licence

Cardboard Engine is licensed under **GPL-3.0-or-later**; see [LICENSE](LICENSE).
The PS5 build links against [ps5-opengl](https://github.com/blackbearreloaded/ps5-opengl),
which is also GPL-3.0-or-later, and uses the
[PS5 payload SDK](https://github.com/ps5-payload-dev/sdk). The desktop build
uses [GLFW](https://www.glfw.org/) under its zlib licence. Desktop Python
scripting links the system **CPython** runtime (PSF License Version 2); CPython
is not vendored in this repository. The script seal format is inspired by
Pypperoni but is an independent implementation. See
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

PlayStation and PS5 are trademarks of Sony Interactive Entertainment Inc. This
is an independent homebrew project, not affiliated with or endorsed by Sony.
