# Cardboard Engine 1.0.0 Release Candidate 1

This is the first release candidate of the 1.0 line. It keeps the Beta 2 APIs,
1.0 scene formats, save/load documents and demos working, and adds the first
full on-screen scene editor: **Cardboard Workshop**, a standalone OpenGL
application built with Dear ImGui on top of the existing renderer, scene JSON
and headless Workshop editing core.

`CE_VERSION_STRING` remains `"1.0.0"`; `CE_VERSION_STATUS` is set to
`"1.0.0rc1"`.

## What is new in RC1

### Cardboard Workshop editor (`examples/editor/main.cpp`)

- [x] Standalone OpenGL 4.6 / GLFW app built as `build/cardboard_editor`.
- [x] Full-window engine renderer viewport with orbit (RMB or Alt+LMB), pan
  (MMB) and zoom (wheel) camera controls, a ground grid, light beacons, entity
  name labels, selection brackets that follow rotated bounds, an orientation
  gizmo and an animated frame-selected / frame-all camera.
- [x] Toolbar and menu bar with File (New, Open, Save, Save As, Exit), Edit
  (Undo, Redo, Duplicate, Delete, Clear Selection, Frame Selected, Frame All),
  Create (built-in primitives and point lights), View (Reset Camera, Sun
  Shadows, Post Processing, Light Beacons, Ground Grid) and Help (Keyboard
  Shortcuts, About) commands.
- [x] Hierarchy panel with live search, entity-kind icons, double-click to
  frame, selection, context menu (rename, duplicate, delete, frame, toggle
  visible) and an Add menu for the built-in primitive meshes and point lights.
- [x] Inspector panel with name, position/rotation/scale, material preset
  picker and live tint/roughness/metallic/emissive/cutoff editing, point light
  add/edit/remove, spin/bob motion add/edit/remove, visibility and active
  flags, 8 tag bits and unparent. Every widget edit is an undo step that
  updates the renderer live.
- [x] Move / Rotate / Scale gizmos that drag along world X/Y/Z axes through the
  headless Workshop gizmo API, plus click-to-pick raycast selection.
- [x] Keyboard shortcuts: W/E/R gizmo modes, F frame selected, Shift+F frame
  all, Esc clear selection, Delete/Backspace delete, Ctrl+D duplicate,
  Ctrl+Z undo, Ctrl+Shift+Z or Ctrl+Y redo, Ctrl+N new, Ctrl+O open, Ctrl+S
  save, Ctrl+Shift+S save as, Ctrl+Q quit.
- [x] Open / Save As / Rename / unsaved-changes / About / Shortcuts dialogs,
  status bar with save state and renderer stats, and transient toasts.
- [x] A built-in registry of primitive meshes (`crate`, `ground`, `sphere`,
  `cylinder`, `cone`, `torus`, `capsule`, `disc`), procedural textures
  (`cardboard`, `checker`) and material presets (`Cardboard`, `Cardboard Dark`,
  `Tape`, `Studio Floor`, `Ceramic`, `Amber`, `Teal`). Scenes save meshes,
  textures and matching materials by registry name, so files stay portable.
- [x] Starter scene (studio floor, cardboard crates, tape roll, ceramic sphere,
  amber cone and ring, teal pillar, key and rim lights) on launch and after
  File > New.
- [x] Headless capture mode for checks and screenshots:
  `./build/cardboard_editor --capture out.png --size 1600x900 --frames 3`.
  `--open FILE` loads a scene at startup and `--hidden` hides the window.
  Capture mode fails when the frame is less than 20% non-uniform.

### Editor-facing engine API additions

- `ce_platform_native_window()` returns the desktop `GLFWwindow *` (or `NULL`
  on PS5) so tooling can attach a UI backend to the existing platform window.
- Scene component accessors for tools: `ce_scene_get_mesh()`,
  `ce_scene_set_material()`, `ce_scene_is_visible()`,
  `ce_scene_casts_shadow()`, `ce_scene_has_motion()`,
  `ce_scene_get_motion()`, `ce_scene_clear_motion()`, `ce_scene_has_light()`,
  `ce_scene_get_light()` and `ce_scene_clear_light()`.
- `ce_workshop_checkpoint()` records the current scene as one undo step for
  custom edits made directly through the scene API (material, light and motion
  widgets), clearing the redo stack like any other edit.
- Light-only and empty entities now receive an identity transform when they
  have none, so their position and light survive scene save/load.
- Loading a scene through `ce_workshop_load()` leaves selection invalid for the
  caller to reselect, and does not clear undo history. A load fails and leaves
  the live scene untouched when a referenced mesh, texture or material is not
  bound in the registry.

### Build

- Dear ImGui 1.91.9b (MIT) is vendored under `third_party/imgui` with its GLFW
  and OpenGL 3 backends and licence text.
- New Makefile targets:
  - `make editor` builds and opens Cardboard Workshop (needs a C++17 compiler
    and GLFW 3 headers/libraries).
  - `make editor-capture` builds and renders `build/editor_capture.png` in a
    hidden window.
- The default `make` build and the PS5 build are unchanged; the editor is a
  desktop-only target and is not part of the PS5 build.

## Compatibility and testing

- Existing Beta 2 and earlier APIs and behaviour are preserved; existing scene
  files, v1 save documents, v2 runtime documents and v3 instance documents
  continue to load.
- Host unit tests pass at 4504 checks, including new coverage for the scene
  component accessors, `ce_workshop_checkpoint()` undo, and save/load
  round-trips of meshes, materials, transforms, lights, motion and light-only
  entities. Render regression tests pass at 4093 checks on the desktop build.
- `make ps5-syntax`, `make all` and `make build/cardboard_editor` pass.
- `make editor-capture` renders a 1600×900 frame at 98% non-uniform samples.
  A scene saved by `ce_scene_save_json()` was opened in the editor with
  `--open` and captured to confirm the open/selection path.

## Known limitations

- Cardboard Workshop is a desktop Linux app: it needs the GLFW/OpenGL platform
  window and a C++17 compiler. `ce_platform_native_window()` returns `NULL` on
  PS5, so there is no console editor UI.
- Physics bodies, particle emitter definitions, keyframe animation clips and
  imported model ownership live as editor session data alongside the v1 scene
  JSON; scenes still save and load through the portable v1 format.
- Single selection only; no multi-select, copy/paste or hierarchy drag-drop.
  Gizmos operate on world axes, and selection brackets use rotated local
  bounds.
- The undo history keeps 32 snapshot steps, and a gizmo drag is one step.
- Entity names are limited to 31 characters by the scene layer, and the UI
  uses a small ASCII-only label set (plus `·`, `°` and `×`) with system
  DejaVu/Liberation/Noto fallback fonts.
- Capture mode draws the editor UI and 3D scene into a framebuffer; it does
  not exercise interactive input or saving.

## Update: Cardboard Workshop editor feature expansion

The editor now wraps the wider 1.0.0 RC1 engine feature set:

- **Play mode**: Play/Pause/Stop/Step with a pre-play scene snapshot restored
  on Stop; physics, motion, particles and animation players advance together.
- **Rigid bodies**: per-entity sphere/box/capsule body definitions (mass,
  radius, half extents, restitution, friction, damping, gravity, trigger,
  velocity) rebuilt into a `ce_physics` world on play; global gravity and an
  optional ground plane live in the World tab and Simulation menu.
- **Particle emitters**: per-entity `ce_particle_desc` editing with enabled,
  one-shot burst or stream rate, burst amount, size/life/velocity/gravity/drag/
  spin/colour fields, four presets (dust, sparks, smoke, fire), and a Burst Now
  preview attached to the scene through `ce_scene_set_particles()`.
- **Animation**: an Animate tab with keyframe clip library, tracks
  (position/rotation/scale) with step/linear/smooth interpolation, key editing,
  entity binding, loop and time scrubbing preview.
- **Assets**: model import via `ce_model_load()` with part meshes and textures
  bound into the registry for portable saves, model spawning/removal, texture
  import and albedo application, and prefab capture, instantiate, save and load
  with a session library.
- **World additions**: TAA, full shadow configuration (mode, cascades, lambda,
  distance, bias, point shadows/resolution/range), volumetric clouds and
  presets, cirrus/cirrocumulus layer, time of day, light shafts, cloud temporal
  reprojection and an optional ray tracing toggle.
- **Inspector additions**: normal maps and strength, per-material render state
  (depth test/write, cull, blend), water material toggle and water settings,
  and contact shadow add/edit/remove.
- **Console and Python**: new console commands for simulation, bodies,
  emitters, animation clips, time of day, renderer toggles, model/texture
  import and prefabs; Python host callbacks for `play()`, `pause()`, `stop()`,
  `add_body()`, `set_gravity()`, `emit()` and `set_time_of_day()`.
- **Engine API**: added `ce_scene_get_shadow()` and `ce_scene_clear_shadow()`
  for reading and removing contact-shadow components.

## Update: Python scripting and HLSL shaders

`CE_VERSION_STRING` / `CE_VERSION_STATUS` are unchanged; the current RC1 tree
also includes the scripting and shading-language pipeline.

### Python scripting (`ce_pyscript_*`)

- Desktop builds that find CPython 3.14 development files through
  `pkg-config python3` (or `python3-config --embed --ldflags`) compile
  `src/pyscript.c` with `CE_ENABLE_PYSCRIPT`, link `libpython` and expose
  `ce_pyscript_create/destroy/register_host/exec/exec_blob/call/get_number/
  set_number/error_line/error_message/available`. Builds without CPython
  (including PS5) compile stubs and keep the numeric `ce_script_*` runtime.
- Scripts execute in a restricted namespace: a whitelisted builtins table with
  no imports, file access, `eval`/`exec`/`compile`, reflection or class
  creation; `print` goes to the engine log. Host callbacks take and return
  `double` and can fail with `RuntimeError`.
- **No upstream Pypperoni fork supports Python 3.14** (upstream last updated
  for Python 3.6-era bytecode). Instead of claiming upstream Pypperoni
  compatibility, `tools/pypperoni.py` implements a Pypperoni-style
  ahead-of-time compiler/sealer for CPython 3.14: Python source is compiled to
  a marshalled code object, wrapped in a `CEPYPP01` header with format version,
  lengths and an FNV-1a 64 checksum, and XOR-obfuscated with an xorshift64*
  keystream. `ce_pyscript_exec_blob()` verifies and runs the blob; tampered,
  truncated or foreign blobs are rejected. This is an integrity/obfuscation
  seal, not encryption, and blobs are tied to the CPython 3.14 bytecode format.
- `make script SCRIPT=file.py` compiles a script to `file.pyce`; the CLI also
  supports `--check`, `--inspect` and `--run`. Tests compile
  `tests/fixtures/pypperoni_demo.py` to `build/script_fixture.pyce` and cover
  execution, host callbacks, sandbox rejection, error line/message reporting,
  blob loading and tamper detection.
- CPython is linked from the system, not vendored; see
  `THIRD_PARTY_NOTICES.md`.

### HLSL-first shader prefabs

- The 44 built-in shader prefabs are now authored in HLSL under
  `shaders/prefabs/` (`post.*`, `graphics.*`, `general.*`, plus shared
  `post_vertex.hlsl`, `mesh_vertex.hlsl`, `general.vertex_wave.vertex.hlsl`
  and the `post_common.hlsl` / `mesh_common.hlsl` preludes).
- `tools/hlsl2glsl.py` is a self-contained HLSL/Cg→GLSL 460 translator
  (structs with semantics, `cbuffer` flattening, textures/samplers, control
  flow, intrinsics, `#include`), with a `--validate` mode calling
  `glslangValidator`. `tools/build_shader_prefabs.py` regenerates the
  checked-in `src/shader_prefabs_gen.h`; `make shaders` regenerates and
  validates it. No new build dependencies are required for normal builds.
- `src/shader_prefabs.c` keeps the catalog metadata and looks up generated
  GLSL by name; `ce_shader_prefab_vertex_source()/fragment_source()` still
  return `#version 460 core` GLSL for `ce_shader_create()`.
- New language helpers in `include/cardboard.h` and `src/shaderlang.c`:
  `ce_shader_language` (`HLSL` primary, `GLSL` secondary, `CG` tertiary,
  `AUTO`), `ce_shader_language_name()`, `ce_shader_language_from_name()`,
  `ce_shader_language_detect()`, `ce_shader_language_extension()` and
  `ce_shader_prefab_source_language()`.
- Renderer-internal shaders and ray-tracing kernels remain GLSL for now;
  `ce_shader_create()` still consumes GLSL source strings.

### Verification

- Host tests pass at 4504 checks (shader-language helpers and prefab language
  reporting, Python scripting, sandboxing, error reporting and `.pyce` blob
  loading/tampering). Render tests pass at 4093 checks, including all 44
  prefabs compiled from their translated GLSL 460 sources.
- All prefab HLSL vertex/fragment pairs translate and validate with
  `glslangValidator` (`python3 tools/build_shader_prefabs.py --validate`).
- `make all`, `make editor`, `make ps5-syntax` and `make editor-capture`
  pass. The `src/pyscript.c` no-CPython stub path (used by PS5 builds) is
  compile-checked without `CE_ENABLE_PYSCRIPT`.
- See [scripting-and-shaders.md](scripting-and-shaders.md) for usage and
  caveats.

## Update: Workshop UI features and RTGI performance

### Cardboard Workshop interface batch

- Right-hand tabbed panel: **Inspector** (default layout), **World** (live
  renderer settings: sun, ambient, fog, exposure, tone mapping, shadows, AO,
  bloom, GI toggle/strength, applied each frame) and **Python** (scratchpad
  running through `ce_pyscript_*` with numeric host callbacks for scene
  queries).
- Hierarchy upgrades: collapse arrows, `Ctrl`-click multi-selection,
  drag-and-drop reparenting, eye column for visibility, context menus, and
  command parsing; selections can be duplicated, deleted, framed and hidden
  together.
- Console panel with captured engine logs, command history and the engine
  command parser; hidden by default for capture-safe layouts and toggled with
  `` ` `` or View > Console.
- Toolbar buttons for Snap, Views and Console; status bar shows SELECTED and
  SNAP; undo checkpoints carry labels.
- New shortcuts: `Ctrl+A` select all, `Tab` / `Shift+Tab` cycle entities, `G`
  snap transforms, `H` hide selection and `` ` `` toggle console.

### Ray-tracing performance

- Fixed BVH split selection to use one axis per node with SAH binning and a
  median fallback, cutting 720p no-GI trace time from hundreds of
  milliseconds to tens of milliseconds per frame.
- GI is now traced only at the primary hit in both CPU and GPU kernels; the
  GPU kernel previously computed GI on every reflection bounce.
- New `render_scale` (0.25–1.0) internal trace resolution and
  `gi_downsample` (1–4) wave-aligned 8-row GI band downsampling with a
  dedicated vertical fill pass before denoising.
- Denoiser prefilter gathers its 5×5 neighborhood once and the wavelet uses
  cheaper 3×3 à-trous iterations (mirrored on the CPU); defaults are now 1
  bounce, 1 GI ray, 2 denoise iterations, `render_scale` 0.35 and
  `gi_downsample` 2. Raise both to 1.0 for full-resolution stills.
- CPU output is now uploaded as RGBA16F, matching the GPU HDR path so
  upscaled CPU/GPU frames stay in parity; `cardboard_raytrace --parity`
  passes on the desktop Radeon test machine.
- The demo accepts `--render-scale` and `--gi-downsample` and shows them in
  the HUD. On the Vega 8 test laptop the default 1280×720 RTGI frame runs at
  roughly 16–20 ms/frame (interactive 60 FPS) instead of seconds per frame.
- Host tests pass at 4504 checks and render tests at 4093 checks, including
  updated default/clamp checks for the new settings.

## Update: Prefab shader and instance parity

- Prefabs now preserve the complete shader-driven entity state. Material
  capture and `CEPREF01`/`CEPREF02` snapshots cover albedo and normal-map
  textures, `normal_strength`, `alpha_cutoff`, every `ce_render_state` field
  (depth, stencil, blend, cull, winding), and `water_enabled` with all
  `ce_water_settings` values.
- Instanced draw batches (`ce_instances`) are captured with their mesh and CPU
  transforms, recreated as fresh CPU batches on instantiate, and serialized in
  a new `CEPREF02` snapshot format. Prefabs without instances still write
  `CEPREF01`; the loader accepts both versions and validates instance counts,
  mesh bindings, render-state enum ranges and trailing bytes atomically.
- Scene JSON v1/v2/v3 semantics, workshop snapshot undo and the prefab public
  API are unchanged.
- Host tests expanded for full material shader round-trips, instance batch
  capture/instantiate/save/load, missing-binding save/load failures and
  `CEPREF01`/`CEPREF02` compatibility.
