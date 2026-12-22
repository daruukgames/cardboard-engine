# Cardboard Engine 1.0.0 Internal Alpha 3

This is the third alpha of the 1.0 line and keeps the Alpha 1/2 scene graph,
renderer, audio mixer, UI toolkit, save format and demos working as before.
It closes the two remaining gaps called out in the Alpha 2 release notes:
master reverb DSP for the software mixer, and layout/wrapped-text helpers for
the 2D batcher and immediate-mode UI.

`CE_VERSION_STRING` remains `"1.0.0"`; `CE_VERSION_STATUS` is added and set to
`"1.0.0ia3"`.

## Highlights

### Master reverb and per-voice sends (`src/audio.c`)

- The mixer has one optional stereo master reverb, disabled by default, using
  a Freeverb-style topology of eight damped comb filters and four allpass
  sections per channel with a 23-sample stereo spread. Delay lengths scale with
  the mixer sample rate.
- `ce_audio_reverb_settings` (with `ce_audio_reverb_settings_default()`)
  controls `enabled`, `room_size` (0..0.98, default 0.72), `damping` (0..1,
  default 0.35), `wet` and `dry` (0..4, default 0.25 and 1.0) and stereo
  `width` (0 = mono tail, 1 = full stereo, default 1). Out-of-range values are
  clamped and non-finite fields fall back to their defaults.
- `ce_audio_mixer_set_reverb()`, `ce_audio_mixer_get_reverb()`,
  `ce_audio_mixer_set_reverb_enabled()`, `ce_audio_mixer_reverb_enabled()` and
  `ce_audio_mixer_reset_reverb()` configure the reverb live. Passing NULL
  settings disables it. Live parameter changes keep the current tail; enabling
  from disabled (or resetting) clears the reverb buffers.
- Each voice has a post-fader `reverb_send` (0..1, default 0) in
  `ce_audio_voice_desc`, also adjustable live with
  `ce_audio_voice_set_reverb_send()`. Sends are summed into a separate stereo
  send bus, so enabling the reverb without sends leaves the dry mix unchanged.
- The dry/wet tail is deterministic and software-only, works with or without
  the OpenAL backend, stays finite and bounded under extreme settings, and
  produces the same output whether mixed in one large block or many small
  blocks.

### Wrapped text and layout helpers (`src/render2d.c`, `src/ui.c`)

- `ce_batcher_text_wrapped()` draws word-wrapped text and returns the number
  of emitted lines; `ce_batcher_text_wrap_height()` returns the total height.
  Words wrap at ASCII spaces, `'\n'` forces a break, spaces at a wrap point
  are dropped and overlong words split by character. Lines advance by
  `ce_batcher_text_height(pixel_size) + line_spacing` (negative or non-finite
  spacing becomes 0, huge spacing clamps). A NULL batcher counts lines without
  drawing, and empty text or non-positive width/size emits nothing.
- `ce_ui_theme` gains `line_spacing` (default 4) and the UI adds
  `ce_ui_text_wrapped()` / `ce_ui_text_wrap_height()` using the theme font size
  and line spacing.
- `ce_ui_panel_content()` returns the inner rectangle of a titled or untitled
  panel, matching the padding and header height `ce_ui_panel()` draws.
- `ce_ui_layout` is a small stack-owned vertical layout cursor:
  `ce_ui_layout_make()` starts it at an area and gap,
  `ce_ui_layout_row()` returns full-width rows,
  `ce_ui_layout_columns()` splits a row into equal-width columns separated by
  a gap (clamped so columns never overflow the area),
  `ce_ui_layout_space()` advances without emitting a row and
  `ce_ui_layout_remaining()` reports the space left. Rows advance by height
  plus gap and are not clipped to the area.

### Cardboard Arcade showcase (`examples/arcade_demo/main.c`)

- The control panel is now driven by `ce_ui_panel_content()` and
  `ce_ui_layout`: the 3x3 pad grid uses a nested layout with columns, the
  save/load buttons use a two-column row, and the event log takes the
  remaining space.
- Status text and event-log entries are word-wrapped with
  `ce_ui_text_wrapped()`; the scrollable log computes its content height from
  the wrapped height of each entry.
- The audio bank enables the master reverb with a tuned arena setting; spatial
  hits send more signal than UI/non-spatial cues, the ambience hum sends a
  light amount, and a REVERB toggle in the panel enables or bypasses the tail
  live.
- `make arcade` plays the showcase; `make arcade-capture` still renders a
  non-blank 1600x900 frame, and `artifacts/arcade_capture.png` is refreshed
  from this build.

## Compatibility and testing

- Alpha 1 and Alpha 2 APIs and behaviour are preserved. New fields were
  appended to `ce_audio_voice_desc` and `ce_ui_theme`; existing defaults keep
  reverb disabled, sends at 0 and the UI line spacing at 4.
- Host tests grow from 2241 to 2435 checks. New coverage includes reverb
  defaults and null handling, dry-mix bypass with zero sends/wet, impulse tail
  delay/decay and stereo width, send scaling, dry gain, tail reset and
  disable/enable clearing, settings and descriptor clamping/non-finite
  fallbacks, live send updates, one-block versus chunked mixing equivalence,
  48 kHz finite/in-range stress, wrapped-text line counts/heights and edge
  cases, theme spacing, panel content insets, and layout rows, columns,
  capacity limits, gaps, space and remaining calculations.
- Render regression tests remain at 4074 checks.

## Known limitations

- Audio still has no disk streaming, compressed codecs, convolution or
  per-voice impulse responses, and PS5 audio output is not wired up. The
  reverb is a single master algorithmic tail; there is no separate reverb return
  filtering or multiple reverb zones.
- Wrapping is ASCII-only (spaces and newlines; no tabs or hyphenation). The
  layout cursor does not measure widgets, wrap columns onto new rows, or clip
  rows to its area, and custom font loading is still absent.
- Scene serialization (v2) still covers the scene graph, materials, particles,
  physics bodies and animation players, but not instanced batches or
  callbacks/user pointers. Skeletal animation and skinning remain out of scope.
