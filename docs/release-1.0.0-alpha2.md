# Cardboard Engine 1.0.0 Internal Alpha 2

This is the second alpha of the 1.0 line. It keeps the Alpha 1 scene graph,
renderer, audio mixer, immediate-mode UI and JSON save format working as
before, and closes the main gaps documented in the Alpha 1 release notes:
per-voice audio filtering, UI text input with clipping and scrolling, and
serialization of runtime state (particles, physics and animation players).

## Highlights

### Per-voice audio filters (`src/audio.c`)

- Each voice has optional low-pass and high-pass filters, set when starting a
  voice through `ce_audio_voice_desc` (`lowpass_cutoff`, `lowpass_resonance`,
  `highpass_cutoff`, `highpass_resonance`) or live via
  `ce_audio_voice_set_lowpass()`, `ce_audio_voice_set_highpass()` and
  `ce_audio_voice_set_filters()`.
- Filters are RBJ biquad sections with independent state per channel, run
  before pan and volume so they shape the source signal. Cutoff 0, negative or
  non-finite bypasses the filter; active cutoffs clamp to 20 Hz..0.45x the
  mixer sample rate. Resonance clamps to 0.1..10 with 0.7071 as the default.
- Changing a filter resets only that filter's state, avoiding clicks from stale
  history. The mix stays deterministic and software-only.

### UI text input, clipping and scrolling (`src/ui.c`, `src/render2d.c`)

- `ce_ui_text_input()` adds a single-line editable field (`CE_UI_KIND_TEXT_INPUT`)
  with the same label/box layout as sliders and selectors. It accepts
  printable ASCII, supports Left/Right/Home/End caret movement and
  Backspace/Delete, reports submission through its `submitted` output and
  keeps the caret visible with horizontal scrolling inside the box.
- When a text input is focused, W/A/S/D type into it instead of moving focus;
  arrow keys, d-pad and sticks still navigate between widgets. Widgets other
  than the editing one draw with a neutral scroll offset.
- A nested clip stack is available on the batcher
  (`ce_batcher_push_clip()` / `ce_batcher_pop_clip()`) and the UI
  (`ce_ui_push_clip()` / `ce_ui_pop_clip()`). `ce_ui_is_clipped()` reports
  whether a point lies outside any active clip; clipped widgets do not react
  to pointer input.
- `ce_ui_scroll_begin()` / `ce_ui_scroll_end()` provide a manual scroll
  container: the mouse wheel scrolls when the pointer is over the viewport and
  not clipped, Up/Down scroll when the container itself is focused
  (the scroll container is itself a focusable widget), the offset clamps to
  the content height and the
  returned offset is subtracted from content coordinates by the caller.

### Runtime state in version 2 scene JSON (`src/scene_json.c`, `src/resources.c`)

- `ce_scene_to_json_ex()`, `ce_scene_from_json_ex()`, `ce_scene_save_json_ex()`
  and `ce_scene_load_json_ex()` take a `ce_scene_runtime` describing the
  particle system, physics world and animation players to include. A non-NULL
  runtime descriptor writes a version 2 document with a top-level `"runtime"`
  object; the original non-`_ex` functions keep writing and reading version 1
  unchanged, and `_ex` with a NULL runtime delegates to them.
- The `"runtime"` block always carries `particles` (object or null, including
  the exact RNG state so emission continues deterministically), `physics`
  (object or null with gravity, ground settings, timestep/iteration settings,
  next handle and every body with its entity binding) and `anim_players` (an
  array with each player's registry clip name, entity index, time, speed,
  loop/ping-pong flags and eight custom channels). Floats are written with
  round-trip precision.
- `ce_resource_registry_bind_anim_clip()` registers named clips so players can
  reference them by name. Saving fails cleanly for non-finite timing or custom
  values, unbound or null clips, non-null player arrays with bad pointers and
  scenes that still contain instanced batches.
- Loading is atomic. The parser accepts versions 1 and 2 (version 2 requires
  the runtime object), stages entities and runtime, and validates every
  cross-reference before mutating the target. Particle state is restored
  first, then the scene is swapped, the physics world restored and players
  copied. A failed load leaves the existing scene and runtime untouched;
  version 2 documents loaded without a runtime descriptor load the entities
  only and leave target runtime state alone. Physics contact
  callbacks/user pointers and animation player callbacks/user pointers remain
  owned by the target, and entity handles in the runtime are resolved against
  the newly staged scene.

### Cardboard Arcade showcase (`examples/arcade_demo/main.c`)

- The control panel now includes a text input for the player name (with
  submit feedback), a compacted 3x3 pad grid and a clipped, scrollable event
  log fed by a status history; the mouse wheel or a focused log scrolls it.
- Hit and miss cues and the background hum use per-voice low-pass/high-pass
  filters for a warmer, less synthetic tone.
- Save/load now uses the version 2 runtime APIs: the scene, particle pool,
  physics world and the lamp's looping rotation animation player are saved and
  restored together. `make arcade` plays it; `make arcade-capture` renders a
  frame in a hidden window.

## Compatibility and testing

- Alpha 1 APIs and behaviour are preserved: version 1 documents resave
  byte-for-byte as before, the existing 0.3.0 demos still build and run, and
  version 2 documents written without runtime state still emit the required
  `"runtime"` object.
- Host tests grow from 1775 to 2241 checks. New coverage includes the biquad
  response/bypass/clamping/state-reset behaviour, UI text editing, caret
  scrolling, clip intersections and scroll input, animation clip registry
  bindings, and extensive version 2 serialization tests: deterministic output,
  v1 delegation, particle/physics/player round-trips, target callback
  preservation, nullable runtime fields, legacy/version compatibility, atomic
  failure cases and writer validation failures.
- Render regression tests remain at 4074 checks.

## Known limitations

- Audio still has no disk streaming, compressed codecs or reverb/other effects
  DSP, and PS5 audio output is not wired up.
- UI text input is single-line ASCII; the toolkit has no automatic layout
  engine and no custom font loading. Scrolling containers are manual
  (`ce_ui_scroll_begin` / `ce_ui_scroll_end`) and clip rectangles are
  axis-aligned.
- Runtime serialization does not cover instanced batches (runtime GPU state)
  or callbacks/user pointers, which stay target-owned. Skeletal animation and
  skinning remain out of scope.
