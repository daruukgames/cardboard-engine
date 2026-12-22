# Cardboard Engine 1.0.0 Internal Alpha 1

This is the first alpha of the 1.0 line and a substantial step beyond 0.3.0.
The renderer, scene graph, demos and tests from 0.3.0 are unchanged in
behaviour; 1.0 adds an audio system, an immediate-mode UI toolkit, JSON scene
save/load built on a named resource registry, and a new playable showcase.

## Highlights

### Audio (`src/audio.c`)

- Portable 32-bit float software mixer: `ce_audio_mixer_create()` (48 kHz
  default, 32 voices) or `create_ex(sample_rate, max_voices)`.
- Buses (music, SFX, UI, voice), master and per-bus gains, and stereo pull
  mixing through `ce_audio_mixer_mix()`. Output is deterministic and needs no
  platform backend, which makes it unit-testable on the host.
- Voices with volume, pitch (0.25x-4x), pan, loop, fade-in, fade-out and start
  offset; live updates via `ce_audio_voice_set_*`; pause/resume/stop and
  per-bus or full stops.
- Spatial voices attenuate and pan against a listener
  (`ce_audio_mixer_set_listener()`, min/max distance and rolloff).
- Sounds from memory or file as uncompressed RIFF/WAVE (PCM 8/16/24/32-bit,
  32-bit IEEE float, `WAVE_FORMAT_EXTENSIBLE`, mono/stereo with downmix) or
  synthesized with `ce_audio_sound_create_tone()` (sine, square, triangle,
  sawtooth, noise).
- Optional desktop output: when `pkg-config openal` is available the build
  defines `CE_AUDIO_BACKEND_OPENAL` and `ce_audio_device_start()` streams the
  mix to the default device on a background thread. Without OpenAL the
  library builds and runs software-only, and `ce_audio_backend_name()`
  reports the active backend.

### Immediate-mode UI (`src/ui.c`)

- Widgets drawn with the existing `ce_batcher`: panels with title strips,
  labels, buttons, toggles, checkboxes, sliders, selectors and progress bars.
- Stable string IDs keep focus across label changes; `ce_ui_focus()` and
  `ce_ui_reset()` manage navigation when screens change.
- Mouse press/release and slider dragging, arrow keys / WASD focus movement,
  Enter/Space activation, left/right adjustment on sliders and selectors, and
  gamepad d-pad, sticks and Cross/Circle/back.
- `ce_ui_theme_default()` provides a warm cardboard palette (corner radius 8,
  font size 2.5, padding 12); every colour and metric can be overridden with
  `ce_ui_set_theme()`.
- A `NULL` batcher runs all interaction logic without drawing, so menus are
  covered by host tests.

### Scene save/load and resource registry (`src/resources.c`, `src/scene_json.c`)

- `ce_resource_registry` binds meshes, textures and (copied) materials to
  names. Lookups are kind-checked, rebinding the same kind replaces in place,
  and cross-kind name conflicts are rejected.
- `ce_scene_to_json()` / `ce_scene_save_json()` write a deterministic
  `"cardboard-scene"` version 1 document containing each entity's name, tags,
  visible/active/casts-shadow flags, local transform, parent index, mesh and
  material references, motion (including bob phase), light, contact shadow,
  and render/water settings.
- Materials matching a bound registry material are saved by name; other
  materials are saved inline with albedo/normal-map texture names. Saving
  fails if any referenced mesh, texture or inline-material texture is not
  bound, or if an entity owns an instanced batch (runtime GPU state).
- `ce_scene_from_json()` / `ce_scene_load_json()` validate the entire document
  before replacing the scene, so a bad or truncated file leaves the current
  scene untouched. Unknown fields are skipped for forward compatibility.
  Entity handles are invalidated on success; the scene's particle system
  pointer is preserved.
- Particles, physics bodies, animation players and other runtime links are
  not serialized.

### Cardboard Arcade showcase (`examples/arcade_demo/main.c`)

- New playable example built on the three systems: nine bobbing crates with
  one glowing target. Hit it with the on-screen pads, keys `1`-`9`, or
  keyboard/gamepad UI navigation.
- The control panel exercises buttons, a 3x3 pad grid, a progress timer,
  mode selector, master/SFX sliders and an ambience toggle, with tinted
  emissive materials for the hot crate.
- Hits emit GPU particles and spatial triangle/sawtooth/square tones with a
  combo-based pitch rise; misses cost two seconds.
- Save/load writes the whole stage to JSON through the registry, storing
  score, best and mode in the tag masks of hidden meta entities.
- Build and play with `make arcade`; render a frame with
  `make arcade-capture` (`--capture`, `--size WxH`, `--frames N`, `--hidden`,
  `--save PATH` are supported).

## Compatibility and testing

- Version macros are now `1.0.0` (`CE_VERSION_MAJOR 1`, `MINOR 0`, `PATCH 0`).
- Existing 0.3.0 APIs and their behaviour are unchanged; the 0.3.0 demos still
  build and run.
- Host tests grow from 1248 to 1775 checks, covering the mixer, WAV parsing,
  UI headless interaction, the resource registry, scene JSON round-trips,
  deterministic resave, handle invalidation, unbound/instanced save failures
  and malformed-document rejection.
- Render regression tests remain at 4074 checks.

## Known limitations

- Audio has no disk streaming, compressed codecs, reverb/filter DSP or per-voice
  low-pass/high-pass control; PS5 audio output is not wired up.
- UI lacks text input, scrolling/clipping regions, layout engines and custom
  fonts.
- Scene serialization does not cover particle systems, physics bodies,
  animation players or instanced batches.
