# Cardboard Engine 1.0.0 Release Candidate 2

Second release candidate of the 1.0 line. All Beta 2 and RC1 APIs, scene
formats, save documents and demos keep working. RC2 roughly doubles the API of
six portable subsystems (easing/tweens, scheduler, event bus, localization,
CPU image operations and the 2D camera) with 120 additive public functions,
adds opt-in bodies of water to the procedural SDF terrain with 7 new public
functions, and extends the host unit suite from 4,608 to 5,326 checks.

`CE_VERSION_STRING` remains `"1.0.0"`; `CE_VERSION_STATUS` is set to
`"1.0.0rc2"`.

## What is new in RC2

### Easing and tween sequences (`src/easing.c`)

- [x] 15 new curves: in/out/in-out quart, quint, expo and circ, plus
  in-out bounce, in-out elastic and `CE_EASE_STEP` (34 total).
- [x] Curve utilities: `ce_ease_lerp()`, `ce_ease_count()`,
  `ce_ease_name()`, case-insensitive `ce_ease_from_name()` (accepts `ease_`,
  `ce_ease_` and `CE_EASE_` prefixes) and `ce_ease_mirror()`.
- [x] Tween controls: `ce_tween_progress()` (raw pre-easing progress),
  live `set_duration` / `set_delay` / `set_easing` / `set_flags`,
  `ce_tween_restart()`, `ce_tween_finish()`, `ce_tween_reset()` and
  `ce_tween_remaining()`.
- [x] `ce_tween_seq`: up to 16 steps with per-step duration, delay and easing;
  overshoot carries into the next step; overall value is
  `(step + eased_step) / count`; loop and reverse ping-pong playback (a
  non-looping ping-pong finishes at 0); start/stop/update/value queries,
  remaining time and float/vector/colour lerp helpers.

### Scheduler (`src/scheduler.c`)

- [x] `ce_scheduler_repeat()` / `_tagged()`: finite repeat counts; the timer
  frees its slot before its last callback.
- [x] `ce_scheduler_after_range()`: uniform random delay from a caller RNG or
  the scheduler's internal generator.
- [x] Tags: `after_tagged`, `every_tagged`, `repeat_tagged` and
  `ce_scheduler_cancel_tag()` (tag 0 never matches); `cancel_all()` returns the
  removed count.
- [x] Pause/resume with `ce_scheduler_paused()`.
- [x] Queries: `ce_scheduler_exists()`, `ce_scheduler_remaining()` (seconds,
  0 when due, -1 when unknown), `ce_scheduler_total_fired()`.
- [x] `ce_scheduler_step()` returns how many callbacks fired; `update()` is
  the same call without the count. NULL callbacks are rejected.

### Event bus (`src/eventbus.c`)

- [x] Listener priorities (`subscribe_priority`, `subscribe_once_priority`);
  higher priority runs first and equal priorities keep subscription order.
- [x] Wildcard `"*"` subscriptions run after named handlers.
- [x] Event cancellation with `ce_event_cancel()` / `ce_event_cancelled()`
  stops remaining named and wildcard handlers; `ce_event` gained a `cancelled`
  field.
- [x] Sticky events: `emit_sticky`, `subscribe_sticky` (immediate replay),
  `sticky` getter, `clear_sticky(NULL = all)` and `sticky_count` (64 names).
- [x] Delayed queue: `enqueue_delayed`, bus clock `advance()`,
  `pending_ready()`, `next_due()` and `discard(name / NULL)`.
- [x] History (last 32 emitted events with names and numbers),
  `total_emitted` / `total_calls` counters; `clear()` resets sticky/queue/
  history/counters and listeners.

### Localization (`src/localization.c`)

- [x] Entry listing and removal: `key_at`, `value_at`, `remove_entry`,
  `remove_language` (clears active/fallback when removed).
- [x] Plurals by explicit key suffix: `get_plural` / `format_plural` try
  `<key>.zero` (count 0), `<key>.one` (count 1 or -1) and `<key>.other`
  through the active/fallback chain before the plain key.
- [x] Locale number formatting: `set_number_format`, `format_number`
  (fixed decimals 0..9, optional thousands grouping, nan/inf handling) and
  `format_int`.
- [x] Missing-key tracking: `missing_count`, `missing_at`, `clear_missing`
  (deduplicated first-seen order, up to 256 keys; cleared by
  `ce_localization_clear`).
- [x] `ce_localization_negotiate()` parses Accept-Language lists with q
  weights and picks an exact or primary-subtag match.
- [x] Serialization: `save_string` (key=value with `\\`, `\n`, `\t`, `\r`
  escapes), `save_file` and `load_multilang` for `[language]` sections.

### Image processing toolkit (`src/imageops.c`)

- [x] Colour grading: `adjust_rgba` (brightness/contrast/saturation),
  `gamma_rgba`, `threshold_rgba`, `sepia_rgba`, `posterize_rgba`,
  `invert_rgba`.
- [x] Filters returning new buffers: `pixelate_rgba` (block average),
  `edge_rgba` (Sobel luma, alpha 255), `emboss_rgba` (source alpha kept) and
  `sharpen_rgba` (unsharp against a 4-neighbour average).
- [x] Compositing and inspection: clipped `blit_rgba` (raw copy),
  `blend_add_rgba` (additive with screen alpha), `alpha_bounds_rgba`,
  `histogram_rgba` (256-bin Rec. 709 luma) and
  `premultiply_rgba` / `unpremultiply_rgba`.

### 2D camera (`src/camera2d.c`)

- [x] Zoom limits (`set_zoom_limits` / `min_zoom` / `max_zoom`, enforced by
  `set_zoom`) and smooth `zoom_follow()`.
- [x] `zoom_to_fit()` (centres and fits a world rect minus pixel padding),
  `focus()` (project a world point to a chosen screen pixel) and
  `zoom_around()` (keeps a world point fixed on screen).
- [x] `parallax_world_to_screen()` / `parallax_screen_to_world()` with a
  layer factor, plus `vector_to_screen()` / `vector_to_world()` direction
  transforms.
- [x] `view_size()`, `half_extents()`, rotation-aware `contains_point()` and
  `view_corners()`.
- [x] `follow_lookahead()` (leads by velocity × seconds) and pixel snapping
  for `world_to_screen`/parallax outputs.
- [x] Trauma-based screen shake: `add_trauma`, `update_shake`, `stop_shake`,
  `trauma`, `shake_offset`, `shake_angle`, `set_shake_seed`; deterministic
  noise, 1.5 trauma/s decay, peak offset about 24 px at zoom 1, angle up to
  about 0.08 rad. Applied by `world_to_screen`, `screen_to_world` and
  `ce_camera2d_view` (zero trauma is a no-op for existing behaviour).

### SDF terrain water (`src/sdf_terrain.c`)

- [x] Opt-in descriptor fields: `water_level` (`<= 0` disables and leaves the
  field unchanged), `water_depth`, `water_bodies` (0..12 seeded basins; 0
  leaves only natural low ground submerged) and `water_size`.
- [x] Deterministic basin placement and carving: basins are seeded from
  `desc.seed`, spaced apart when space allows, blended radially and only ever
  lower the terrain; the trench slope is added to the Lipschitz bound.
- [x] Queries: `ce_sdf_terrain_has_water()`, `ce_sdf_terrain_water_level()`,
  `ce_sdf_terrain_water_at()` (coverage and depth) and
  `ce_sdf_terrain_water_body_count()` / `ce_sdf_terrain_water_body()` returning
  `ce_sdf_water_body` (`bounds`, `area`, `max_depth`, `water_level`) for
  connected bodies classified on a cached 128-cell-per-axis XZ grid.
- [x] Volumetric water mesh: `ce_sdf_terrain_extract_water_mesh()` /
  `ce_sdf_terrain_create_water_mesh()` emit only wet cells as a closed volume:
  a `y = 0` top with `+Y` normals and UVs `0..uv_tiling`, a underside with `-Y`
  normals following the submerged bed, and vertical walls closing shoreline
  and footprint edges. The grid is inset one cell when `desc.skirt` is on, and
  the mesh is ready for `ce_material_water()` positioned at the water level.
- [x] The water shader moves the whole volume with the wave height and shades
  side/underside faces as a water cross-section (base normal, no refraction
  offset or planar lookup, reduced Fresnel and glint) instead of a free
  surface.
- [x] `cardboard_sdf_terrain` enables water in every preset, renders it with
  the built-in water material and reports body count/level in the HUD. Visual
  captures of hills, mountains, islands and canyons were checked with lakes
  and shorelines rendered.
- [x] Caustics from the water shader are limited to the nearest visible water
  mesh's transformed XZ footprint, so the diorama base board, cut walls and
  other geometry beside a finite water mesh stay normally lit.

## Compatibility

- All additions are additive: existing signatures, struct fields and test
  expectations are unchanged. New `ce_camera2d`, `ce_tween_seq` and
  `ce_eventbus` state is zero-initialized to defaults.
- `ce_camera2d::min_zoom == 0` in a zero-initialized struct falls back to the
  0.01..1024 default range, so old callers keep their clamping behaviour.
- Headless host checks: `make test` passes **5,326 unit checks** and **4,100
  render checks**. `make all` and `make ps5-syntax` pass; nothing in RC2 needs
  GPU or PS5 hardware and all new paths are portable CPU-side code (the SDF
  demo captures used the desktop OpenGL renderer).
- Unverified: shake/zoom/parallax visuals were checked by numeric round-trip
  assertions only, not on-screen; localization number formatting is ASCII
  separators only (no UTF-8 digits or CLDR rules); plural selection uses
  explicit key suffixes rather than locale plural categories.
