# Cardboard Engine 1.0.0 Beta 1

This is the first beta of the 1.0 line and a very large update compared with
1.0.0 Internal Alpha 3. It promotes the engine from internal alpha to public
beta while keeping the existing 1.0 APIs, scene files, save format and demos
working.

`CE_VERSION_STRING` remains `"1.0.0"`; `CE_VERSION_STATUS` is set to
`"1.0.0b1"`.

## Beta 1 feature bucket list

The 1.0.0 Beta 1 public surface is 791 `ce_*` functions across the platform,
renderer, gameplay, audio, UI, asset and save systems.

### Platform, core and diagnostics

- [x] GLFW desktop windowing with OpenGL 4.6 core on Linux.
- [x] PS5 EGL 1080p fullscreen backend with ScePad controller input.
- [x] Unified keyboard, mouse, gamepad button, trigger and analog-stick input
  snapshot.
- [x] Logging with Info/Warn/Error levels and a custom log callback.
- [x] Bump-pointer arena allocator with aligned, zeroed and string allocation.
- [x] Deterministic RNG with float, range, integer and chance helpers.
- [x] Monotonic time, platform delta time, frame counter, window sizing and
  title control, mouse capture and close requests.
- [x] `make ps5-syntax`, `make ps5` and `make ps5-elf` build targets.
- [x] Headless host tests and hidden-window render regression tests.

### Math, noise and procedural motion

- [x] 2D/3D/4D vectors, colours, column-major 4×4 matrices and quaternions.
- [x] Vector dot/cross/length/normalize/add/sub/scale/negate/lerp/distance.
- [x] Vector reflect, project, reject and rotate-around helpers.
- [x] Quaternion axis-angle and Euler constructors, multiply, normalize, rotate
  and matrix conversion.
- [x] Matrix identity, multiply, translate, rotate X/Y/Z, scale, transpose,
  inverse, look-at, orthographic, perspective, point and direction transforms.
- [x] Perspective and orbit and fly cameras with camera projection/unprojection
  and screen-to-world rays.
- [x] Frustum extraction and sphere/AABB culling.
- [x] Ray tests against AABBs, spheres, planes and mesh triangles.
- [x] AABB construction, expansion, union, transform, point/sphere overlap and
  sphere-versus-AABB contact resolution.
- [x] Catmull-Rom and cubic Bezier splines.
- [x] HSV/RGB colour conversion, colour lerp and colour scale.
- [x] Scalar remap, smoothstep, approach, wrap and ping-pong helpers.
- [x] Damped springs with impulse support.
- [x] Frame-rate-independent scalar and vector SmoothDamp.
- [x] Trauma-based camera shake with add/update/apply helpers.
- [x] 2D/3D value noise, 2D/3D fBm and 2D Worley cellular noise.

### Easing, tweens and scheduling

- [x] 19 easing curves covering quad, cubic, sine, smoothstep, back, bounce and
  elastic families.
- [x] Reusable tween timer with delay, looping, ping-pong, finish/active/value
  queries and stop.
- [x] Float, vector and colour tween interpolation helpers.
- [x] One-shot `after` and repeating `every` timers with handles and
  cancellation.
- [x] Pausable scheduler time scale, pending count, clear and safe
  schedule/cancel from inside callbacks.

### Scene graph and gameplay components

- [x] Entity/component scene with up to 2048 entities and stable handles.
- [x] Local and world transforms, world matrix, world position and world
  forward accessors.
- [x] Parent/child hierarchy with depth queries and keep-world reparenting.
- [x] Mesh renderer components referencing meshes and materials.
- [x] Instanced draw batches attached to scene entities.
- [x] Model spawning into one entity per model part.
- [x] Spin/bob motion components with velocity, spin and bob phase.
- [x] Up to four point lights per scene.
- [x] Contact-shadow components and per-entity directional shadow-caster flags.
- [x] Entity names, search, listing and entity-count queries.
- [x] 32-bit tag masks with add/remove/has/set/find-with-tag.
- [x] Hierarchical active flag that pauses motion and hides descendants from
  rendering, picking, raycasts and overlap tests.
- [x] Local bounds and transformed world bounds.
- [x] Sphere-overlap queries and closest-hit world-space mesh raycasts.
- [x] Entity cloning, despawning and recursive subtree despawn.
- [x] Duplicate entity names and missing entities handled deterministically.

### Particles

- [x] Fixed-capacity CPU particle pool with create/destroy/clear/capacity/count.
- [x] Deterministic seeding and one-at-a-time or batched emission.
- [x] Box and radial emission volumes with configurable velocity ranges.
- [x] Per-particle gravity, drag, lifetime, size and colour interpolation.
- [x] Swap-remove expiry and stable live-particle iteration.
- [x] Scene attachment and automatic billboard rendering after transparent
  geometry.
- [x] Particle RNG state included in runtime scene snapshots.

### Physics

- [x] Fixed-timestep sphere/box rigid-body world with sub-step cap.
- [x] Gravity, infinite ground plane, restitution, friction and linear damping.
- [x] Sphere–sphere, sphere–box, box–box and ground collision resolution.
- [x] Impulse responses, position correction and solver iteration controls.
- [x] Body creation/removal, position/velocity setters and grounded queries.
- [x] Impulse helper and contact callback with contact normals and depth.
- [x] Optional body-to-entity binding that writes positions back each step.
- [x] Physics settings, bodies and entity bindings included in runtime scene
  snapshots.

### Keyframe animation

- [x] Named animation clips with position, rotation, scale and eight custom
  channels.
- [x] Step, linear and Catmull-Rom smooth interpolation.
- [x] Sorted keys, clip duration and track-count queries.
- [x] Timeline events with player callbacks.
- [x] Player play/pause/resume/stop/seek, looping, ping-pong, speed, direction
  and finished state.
- [x] Direct application of sampled tracks to scene entities.
- [x] Registry clip-name bindings and animation player state in runtime scene
  snapshots.

### Input action mapping

- [x] Up to 32 named actions with up to 8 bindings each.
- [x] Keyboard, mouse button, gamepad button, trigger and analog-axis bindings.
- [x] Per-binding scale, action deadzones and analog value normalization.
- [x] Down/pressed/released/analog value queries without touching raw devices.
- [x] Action lookup, count, name, binding clearing and update pass.

### 3D renderer

- [x] Forward PBR renderer with GGX specular and tangent-free normal maps.
- [x] Procedural and glTF normal-map input.
- [x] Directional sun with per-frame light-space shadow-map fitting.
- [x] 2048² shadow map with 3×3 PCF and opt-in contact-hardening soft shadows.
- [x] Up to four point lights, hemispheric ambient, fog and analytical height
  fog.
- [x] Procedural sky and cubemap skybox selection.
- [x] FXAA post pass with vignette, film grain, scanlines and radial chromatic
  aberration.
- [x] Opt-in half-resolution HDR bloom and depth-based SSAO.
- [x] Exposure, contrast and saturation grading.
- [x] Reinhard, ACES and AgX tone mapping.
- [x] Alpha-cutout discard, back-to-front alpha blending, additive blending and
  multiply blending.
- [x] Per-material depth, stencil, blend and face-culling state with apply
  helper.
- [x] GPU instancing with CPU-precomputed normal matrices.
- [x] MSAA targets with resolve, RGBA8/RGBA16F framebuffers and optional
  depth/stencil attachments.
- [x] Anisotropic filtering requests for mipmapped textures.
- [x] Shadow, post-process, GI, bloom, SSAO, sky-scale and post-FX toggles with
  live renderer setters.
- [x] Render statistics covering draws, shadow state, post, clouds, water,
  particles and ray tracing.

### Water rendering

- [x] Dedicated forward water material enabled on any +Y plane.
- [x] Seven analytic wave trains driving vertex displacement on subdivided
  plane grids.
- [x] Chromatic refraction and Fresnel sky reflection.
- [x] Half-resolution planar mirror reflection that is skipped when reflection
  is zero.
- [x] Per-channel shallow-to-deep absorption with lit scattering.
- [x] Submerged-geometry caustics, shoreline foam and shadowed sun glint.
- [x] Water settings struct, defaults and water/reflection draw statistics.

### Volumetric clouds and cirrus

- [x] World-space cloud deck raymarched in a configurable box.
- [x] Tileable weather map plus 64³ Perlin-Worley shape and 32³ detail volumes.
- [x] Five cloud presets: cumulus, stratus, cumulonimbus, cirrus and
  stratocumulus.
- [x] Coverage, density, speed, detail, warp, evolution, step-count and wind
  controls.
- [x] Multi-octave scattering, powder darkening, silver lining and horizon haze.
- [x] Cloud shadows on scene geometry with configurable strength and softness.
- [x] Separate high-altitude cirrus and cirrocumulus layer with presets and
  depth-aware compositing in either entry order.
- [x] Sky-resolution scaling for the whole sky/cloud march.
- [x] Cloud and cirrus step statistics.

### Global illumination

- [x] Opt-in one-bounce diffuse GI from a 512² reflective shadow map.
- [x] Outgoing radiance and normal storage with world-space gather in the mesh
  shader.
- [x] GI enable and strength controls independent of shadow/post toggles.

### Optional ray tracer

- [x] Opt-in in-house ray tracer sharing scene, mesh, instancing, material,
  camera, fog and sky settings with the forward renderer.
- [x] Cached SAH BVH over opaque and alpha-cutout geometry.
- [x] Sun shadow rays, sky ambient, glossy/metal reflections, diffuse GI and
  fog.
- [x] Cosine-weighted hemisphere GI with direct sun, emissive and multi-bounce
  colour bleed.
- [x] GCN 5.1 8×8 wave64 compute kernel.
- [x] Cyan Skillfish/PS5 16×8 four-wave32 compute kernel.
- [x] Experimental TeraScale 3 fragment path.
- [x] Deterministic scalar CPU fallback.
- [x] Variance-guided à-trous GI denoiser with prefilter and geometry-aware
  weights on GPU and CPU mirrors.
- [x] Samples, reflection bounces, GI rays/strength, denoiser iterations and
  feature toggles through ray-trace settings.
- [x] Banded GPU passes, per-frame trace statistics and kernel-name reporting.

### Shader prefabs

- [x] 22 post-processing prefabs: grayscale, sepia, invert, posterize, pixelate,
  blur, sharpen, Sobel edge, emboss, vignette, scanlines, chromatic split, CRT,
  film grain, ordered dither, halftone, kaleidoscope, wave, thermal, duotone,
  bloom and night vision.
- [x] 12 graphics surface prefabs: solid, textured, Blinn-Phong lit, toon,
  Fresnel, rim-lit, hologram, dissolve, UV scroll, gradient, emissive pulse and
  checker.
- [x] 10 general utility prefabs: fullscreen copy, solid, textured, UV
  gradient, normal debug, UV debug, depth fade, vertex wave, fractal noise and
  alpha cutout.
- [x] Prefab catalog metadata, lookup by id or name, category names, source
  access and compile/create helpers.
- [x] Fullscreen `gl_VertexID` triangle draw helper.

### 2D batcher and HUD

- [x] Batched sprites, lines, triangles, circles and circle outlines.
- [x] Rects, outlined rects, rounded rects, gradient rects, progress bars and
  filled polygons.
- [x] Arcs, dashed lines, images and texture regions including mirrored
  regions.
- [x] Built-in 5×7 bitmap font with left, centered and right-aligned text.
- [x] Text measuring, word-wrapped text and wrapped-height helpers.
- [x] Nested scissor clip stack.
- [x] Batcher begin/end and GPU resource ownership.

### Audio and reverb

- [x] Portable 32-bit float software mixer with deterministic stereo mix.
- [x] Configurable sample rate and maximum voice count.
- [x] Music, SFX, UI and voice buses with master and per-bus gains.
- [x] Polyphonic voices with volume, pitch, pan, loop, fade-in, fade-out and
  start offset.
- [x] Pause, resume, stop, per-voice time/state queries and bus/all stops.
- [x] 3D spatial voices with listener position/orientation, attenuation,
  rolloff, min/max distance and panning.
- [x] Uncompressed RIFF/WAVE loading for PCM 8/16/24/32-bit, 32-bit float and
  extensible headers, mono/stereo with downmix.
- [x] Memory and file WAV loading plus PCM sound creation.
- [x] Synthesized sine, square, triangle, sawtooth and deterministic noise
  tones.
- [x] Per-voice RBJ biquad low-pass and high-pass filters with live cutoff and
  resonance updates.
- [x] Master stereo reverb with eight damped combs and four allpasses per
  channel, per-voice sends and room/damping/wet/dry/width controls.
- [x] Live reverb enable, reset, get/set and send updates with tail handling.
- [x] Optional OpenAL background output thread on desktop builds, with backend
  name reporting and software-only fallback.

### Immediate-mode UI

- [x] Panels with title strips and content-rectangle helper.
- [x] Labels, centered labels and word-wrapped labels.
- [x] Buttons, toggles and checkboxes.
- [x] Sliders, selectors and progress bars.
- [x] Single-line text inputs with caret movement, editing and submit result.
- [x] Clipped scrolling containers with wheel and focused-keyboard scrolling.
- [x] Nested UI clip rectangles and `ce_ui_is_clipped()` hit testing.
- [x] Stable string IDs, explicit focus control, reset and back-pressed query.
- [x] Mouse click/drag/wheel, keyboard arrows/WASD, Enter/Space, Home/End,
  Backspace/Delete and gamepad d-pad/sticks/Cross/Circle input.
- [x] Spatial focus navigation and typed-text capture while editing.
- [x] Customizable warm cardboard theme, default theme and line-spacing metric.
- [x] Stack layout cursor for rows, equal-width columns, spacing and remaining
  space.
- [x] Headless mode with a NULL batcher for host-tested menus.

### Scene save/load and resources

- [x] Named resource registry for meshes, textures, materials and animation
  clips.
- [x] Kind-checked lookup, in-place same-kind rebinding, cross-kind conflict
  rejection and unbind.
- [x] Deterministic `"cardboard-scene"` version 1 JSON writer/reader covering
  hierarchy, transforms, names, tags, flags, lights, motion, contact shadows,
  render/water state and mesh/material references.
- [x] Inline material serialization with texture names and registry-material
  lookup.
- [x] Version 2 runtime snapshots covering particles with exact RNG state,
  physics settings/bodies/entity bindings and animation players.
- [x] Round-trip float precision and deterministic resave.
- [x] Atomic load validation for document shape and cross-references, leaving
  the scene and runtime untouched on failure.
- [x] Forward-compatible unknown-field skipping and malformed-document
  rejection.
- [x] Clean save failures for unbound resources, instanced batches, bad timing
  values, missing clips and invalid runtime pointers.

### Assets and images

- [x] Procedural box, plane, grid plane, sphere, cylinder, cone, torus, capsule
  and disc meshes.
- [x] Procedural checker, stripes, kraft cardboard, gradient, tileable noise,
  cellular/Worley and radial-glow textures.
- [x] TGA loading (uncompressed and RLE, 24/32-bit) and TGA writing.
- [x] PNG loading (greyscale, RGB, palette, grey+alpha, RGBA at 1/2/4/8/16
  bits, non-interlaced) and RGBA8 PNG writing.
- [x] Texture loading by file extension.
- [x] Wavefront OBJ/MTL loading with triangulation, generated normals and
  diffuse maps.
- [x] glTF 2.0 binary GLB and JSON `.gltf` loading with baked transforms, strip
  and fan expansion, PBR factors and embedded/external PNG textures.
- [x] Collada DAE loading for triangles, polylists and polygons with baked node
  transforms, material colours and PNG/TGA textures.
- [x] Cubemap loading, creation, size query and destruction.
- [x] Framebuffer offscreen capture with pixel readback.

### Demos, tooling and documentation

- [x] Cardboard demo with orbit/fly controls, physics, particles, animation,
  input map, scheduler, UI, audio, save/load and HUD.
- [x] Standalone cloud viewer with presets, cirrus/cirrocumulus switching and
  capture options.
- [x] Water demo with orbitable pond, refraction, caustics, floating props and
  capture options.
- [x] Ray-tracing demo with RTGI, denoiser, kernel cycling and CLI options.
- [x] Cardboard Arcade showcase combining UI, audio, reverb, particles,
  physics, animation and runtime save/load.
- [x] Deterministic offscreen capture paths for all demos, including PNG
  output where supported.
- [x] Ray-tracer kernel embedding tool.
- [x] README API guide, layout table and limitations list.
- [x] Rendering reference in `docs/rendering.md` and PS5 guide in `docs/ps5.md`.
- [x] Alpha 1, Alpha 2, Alpha 3 and Beta 1 release notes.
- [x] Host unit suite at 3360 checks and render regression suite at 4074 checks,
  including frame-time benchmarks.

## Unique features added in Beta 1

All 19 headline additions now have working, host-tested portable implementations.
Features whose GPU/hardware integration is still deliberately limited are marked
**partial** or **unvalidated** below; those limits are also repeated in
[Known limitations](#known-limitations) and the rendering/PS5 guides.

- [x] **Deterministic replay studio** — per-frame `dt`, `ce_input` snapshots and
  optional opaque state blobs are recorded and saved/loaded in a compact binary
  replay file (`ce_replay_*`). `ce_image_diff_rgba()` and the parity report
  compare captures, and `cardboard_image_diff` is the frame-diff CLI. Host-tested.
  Application-level headless replay/diff integration is still up to each demo or
  deploy script.
- [x] **Cardboard material forge** — portable RGBA8 generators for corrugated
  edges, torn paper alpha masks, tape strips, glue seams, marker ink and stamped
  labels (`ce_forge_*`), plus GL texture wrappers (`ce_texture_forge_*`).
  Host-tested.
- [x] **GPU/CPU ray-tracing parity harness** — `cardboard_raytrace --parity`
  renders the CPU reference and every available kernel and reports per-kernel
  MAE, PSNR, max error and verdict through `ce_parity_report_*`; `--parity-report
  PATH` saves it. Unavailable kernels are recorded as failed instead of silently
  compared. Host-tested; actual GPU parity depends on the desktop driver and
  remains unvalidated on PS5 hardware.
- [x] **Live cook-on-save assets** — portable polling watcher
  (`ce_asset_watcher_*`) tracks files and fires reload callbacks on change while
  leaving scene state intact. It is a poll-based hook, not an OS filesystem
  event backend; callers reload through their own asset bindings.
- [x] **Portable asset bundles** — named byte entries saved into one file with
  per-entry CRCs and an overall FNV-1a content hash (`ce_bundle_*`); loading
  rejects corruption or trailing/missing data. Meshes, textures, materials,
  clips and scene JSON are added by name by the caller. Host-tested.
- [x] **One-command PS5 deploy loop** — `tools/ps5_deploy.sh` / `make ps5-deploy`
  build the object, run the native boilerplate packager hook, upload over FTP or
  SCP, optionally launch, capture a console frame and diff it against a desktop
  reference using the shared parity report. The script passes host shell syntax
  checks, but packaging/upload/capture against a real console has not been
  validated in this repository.
- [x] **Temporal anti-aliasing and motion vectors (partial)** — portable TAA
  settings/defaults, Halton subpixel jitter, previous/current projection motion
  vectors and neighborhood-clamped resolve (`ce_taa_*`, `ce_motion_vector_project`)
  with renderer setters/getters are implemented and host-tested. The GPU post
  chain still runs FXAA; TAA history buffers and shader resolve are not wired
  into `ce_renderer_end()`.
- [x] **Cascaded and point-light shadows (partial)** — shadow settings,
  fitted-vs-cascaded mode, split computation, bias/softness/resolution controls
  and six cube-face view-projection matrices (`ce_shadow_*`) are implemented and
  host-tested. The GPU shadow pass still renders the existing single fitted
  2048² directional map; cascaded and cube-map point-light shaders are not wired.
- [x] **Skeletal animation and IK** — joint hierarchies (`ce_skeleton_*`), pose
  blending, CPU linear-blend skinning for positions/normals, iterative two-bone
  IK and clip state machines with parameter triggers are implemented and
  host-tested. Skinning runs on the CPU; there is no GPU skinning shader path.
  Blend trees are composed through pose blending/state transitions.
- [x] **Audio streaming and zone reverb (partial)** — uncompressed PCM WAV disk
  streaming with seek/rewind and streaming mixer voices, plus up to 16 world AABB
  reverb zones that select/blend the listener's reverb without clearing the tail,
  are implemented and host-tested. Ogg Vorbis/compressed codecs, convolution
  reverb and PS5 audio output are not implemented.
- [x] **Lightweight embedded scripting** — deterministic dependency-free
  interpreter with `let`/`var`, functions, `if`/`else`, `while`, arithmetic,
  comparison/logical operators, comments and host callbacks (`ce_script_*`).
  Values are doubles; string literals tokenize but evaluate to 0, and there is no
  file/system access. Host-tested.
- [x] **Cardboard Workshop editor core** — headless editor wrapper over an
  existing scene with selection, transform editing, translate/rotate/scale gizmo
  drag math, property/tag/parent edits, duplicate/delete, 32-snapshot undo/redo
  and v1/v2 JSON save/load (`ce_workshop_*`). Host-tested. An on-screen editor
  front-end/viewport widget set and live material-preview panel are not included.
- [x] **Physics extensions** — capsule and convex-point-set bodies, sphere/box/
  capsule/convex contacts, triggers, runtime joints, kinematic character
  controller and body snapshots in runtime scene saves (`ce_physics_*`).
  Host-tested. Convex bodies use local point sets without body rotation, joints
  are runtime-only and not serialized, and the character controller does not push
  dynamic bodies.
- [x] **Asset and scene migration tool** — atomic v1→v2 scene document upgrade
  with dry-run report and file/memory entry points (`ce_scene_migrate_*`).
  Host-tested. It migrates `"cardboard-scene"` JSON documents; standalone asset
  reference rewriting is not included.
- [x] **Profiler and debug-draw overlay** — frame/section CPU timing, externally
  recorded GPU pass samples, history and a batcher-drawn overlay
  (`ce_profiler_*`), plus 3D debug lines/boxes/spheres/rays/contacts
  (`ce_debug_draw_*`). Host-tested. Renderer passes callers record timings
  explicitly; engine passes are not auto-instrumented.
- [x] **Custom raster font pipeline** — BDF loader, glyph atlas, text drawing,
  measuring, wrapping and UI font override (`ce_font_*`, `ce_ui_set_font()`).
  Host-tested. Encodings 0–255 only (ASCII/Latin-1); no UTF-8 shaping or
  complex-script layout.
- [x] **Cloud temporal reprojection and light shafts (partial)** — portable
  cloud reprojection, history clamp settings, ray/box interval test and light
  shaft in-scattering integrator (`ce_cloud_*`, `ce_light_shaft_*`) with renderer
  setters/getters are implemented and host-tested. GPU cloud history buffers and
  volumetric god-ray shader passes are not wired into the renderer.
- [x] **Instanced-state serialization and prefab snapshots** — instance batches
  keep CPU transform copies, lazily upload GPU buffers on draw, and serialize to
  `"cardboard-scene"` version 3 with mesh resource names and transforms
  (v1/v2 still load). Prefabs capture entity subtrees and instantiate them, with
  `CEPREF01` binary snapshots resolving mesh/texture names through the registry
  (`ce_prefab_*`). Host-tested. Prefabs exclude instanced batches.
- [x] **PS5 input parity (partial/unvalidated)** — input action maps can bind
  haptic and adaptive-trigger feedback; `ce_input_map_feedback()` merges active
  effects and `ce_platform_apply_feedback()` is the shared platform hook. The
  PS5 backend validates/retains the feedback state and reports success; actual
  DualSense vibration/trigger-zone hardware writes are not issued because payload
  SDK bindings vary, and the desktop GLFW backend returns false. Hardware output
  remains unvalidated.

## Compatibility and testing

- Existing Alpha 1, 2 and 3 APIs and behaviour are preserved; existing scene
  files, v1 save documents and v2 runtime documents continue to load.
- Host unit tests pass at 3360 checks and render regression tests pass at
  4074 checks on the desktop build; `make ps5-syntax` and shell syntax checks for
  `tools/ps5_deploy.sh` pass.

## Known limitations

- Audio supports uncompressed PCM WAV disk streaming and zone-based algorithmic
  reverb only. Ogg Vorbis/compressed codecs, convolution, per-voice impulse
  responses and PS5 audio output are not implemented.
- TAA, cascaded/point-light shadows, cloud temporal history and volumetric light
  shafts currently provide portable math/settings APIs and host tests; the GPU
  render path still uses FXAA, one fitted 2048² directional shadow map, and no
  temporal cloud history or god-ray pass. See `docs/rendering.md`.
- Custom fonts load BDF glyphs in encodings 0–255 (ASCII/Latin-1) with wrapping
  on spaces/newlines; there is no UTF-8 shaping or hyphenation. UI layout
  cursors still do not measure widgets or clip rows automatically.
- PS5 hardware paths for the Cyan Skillfish and TeraScale 3 ray-tracing kernels,
  DualSense haptics/adaptive-trigger output and the deploy/packaging loop remain
  unvalidated on real hardware. `ce_platform_apply_feedback()` retains state on
  PS5 rather than issuing hardware writes; unavailable ray-tracing kernels fall
  back to CPU and report it in their stats.
- Scene serialization covers v1 documents, v2 runtime state and v3 CPU instance
  transforms, but not callbacks/user pointers. Prefabs exclude instanced
  batches. Skeletal skinning is CPU-only (no GPU skinning shader), scripting is
  numeric-only, physics joints are runtime-only, convex bodies do not rotate,
  and the Workshop editor provides a headless core rather than a full editor UI.
- Replay files and image/parity diff tooling exist as portable APIs and CLIs;
  demos do not yet ship a turnkey headless replay runner, and desktop-vs-PS5
  replay parity awaits real-console validation.
