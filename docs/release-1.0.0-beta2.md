# Cardboard Engine 1.0.0 Beta 2

This is the second beta of the 1.0 line. It keeps the Beta 1 APIs, 1.0 scene
formats, save/load documents and demos working, and adds a portable 2D
gameplay and tooling layer: navigation grids and A* pathfinding, a 2D camera, a
tilemap with collision, a developer console, an event bus, localization string
tables, CPU image processing and a time-of-day sky model wired into the
renderer.

`CE_VERSION_STRING` remains `"1.0.0"`; `CE_VERSION_STATUS` is set to
`"1.0.0b2"`.

## Beta 2 feature bucket list

The 1.0.0 Beta 2 public surface is 942 `ce_*` functions, 151 more than Beta 1's
791, across the existing platform, renderer, gameplay, audio, UI, asset and
save systems plus the new Beta 2 modules.

### Navigation grid and A* pathfinding (`src/navgrid.c`)

- [x] Rectangular walkable-cell grids up to 1024×1024 with configurable cell
  size and world origin (`ce_navgrid_create()`, `ce_navgrid_create_ex()`).
- [x] Per-cell walkability and movement cost multipliers, clear/reset and
  bounds/cell-cost queries.
- [x] Four-way and eight-way movement with optional corner-cut prevention and
  Manhattan, octile or Euclidean heuristics.
- [x] Indexed binary-heap A* over world positions or cell coordinates
  (`ce_navgrid_find_path()`, `ce_navgrid_find_path_cells()`).
- [x] Blocking from world rectangles, discs and line segments
  (`ce_navgrid_block_rect()`, `ce_navgrid_block_circle()`,
  `ce_navgrid_block_segment()`).
- [x] Largest-search snapping to the nearest walkable cell
  (`ce_navgrid_nearest_walkable()`).
- [x] Line-of-sight checks, redundant-waypoint path smoothing and polyline
  length (`ce_navgrid_line_of_sight()`, `ce_navgrid_smooth_path()`,
  `ce_navgrid_path_length()`).
- [x] World/cell conversion and last-search visited/open-peak statistics.

### 2D camera (`src/camera2d.c`)

- [x] World-to-screen mapping with Y-down convention, zoom and rotation
  (`ce_camera2d_create()`, `ce_camera2d_set_*()`).
- [x] Pixel-space view matrix, clip-space projection and view-projection
  matrices.
- [x] World/screen transform helpers, visible world bounds and conservative
  visibility tests for discs.
- [x] Deadzone follow with smooth catch-up, snap-to and bounds clamping
  (`ce_camera2d_follow()`, `ce_camera2d_snap_to()`,
  `ce_camera2d_clamp_to_bounds()`).

### Tilemap (`src/tilemap.c`)

- [x] Tile grids up to 4096×4096 with per-cell tile ids (0 = empty) and flags
  for horizontal flip, vertical flip and solidity.
- [x] Cell and tile queries, fills, clear, origin changes and world/tile
  conversions.
- [x] Solid-cell point and AABB overlap tests (`ce_tilemap_is_solid_at()`,
  `ce_tilemap_rect_overlaps_solid()`).
- [x] Swept AABB movement resolving X then Y cell by cell so thin walls are not
  tunneled (`ce_tilemap_move_aabb()`).
- [x] Camera-culled tile drawing through `ce_batcher`, with atlas region
  tiles (flips swap UVs) or tinted rectangles when no atlas is supplied.

### Developer console (`src/console.c`)

- [x] Command registry with lowercase normalised names, help text and
  user-data callbacks (`ce_console_register()`, `ce_console_unregister()`).
- [x] Tokenizer with double quotes, backslash escapes and `#` comments.
- [x] Built-in `help`, `echo`, `clear`, `set` and `get` commands.
- [x] Typed console variables (bool, int, float, string) with get/set/parse
  helpers and string validation.
- [x] Output ring log with levels, input history with deduplication and
  history stepping, and case-insensitive command/cvar completion.
- [x] Batcher-drawn output and prompt with measurement-only mode
  (`ce_console_draw()`).

### Event bus (`src/eventbus.c`)

- [x] Named events with immediate dispatch in subscription order
  (`ce_eventbus_emit()`).
- [x] One-shot subscriptions removed before their handler runs.
- [x] Safe subscribe/unsubscribe/clear while dispatching via snapshot
  iteration.
- [x] Queued dispatch with copied event names, pending counts and flush
  (`ce_eventbus_enqueue()`, `ce_eventbus_flush()`); events queued by handlers
  wait for the next flush.
- [x] Subscriber/listener counts, queue clearing and full bus reset.

### Localization string tables (`src/localization.c`)

- [x] Per-language key=value tables loaded from strings or files
  (`ce_localization_load_string()`, `ce_localization_load_file()`).
- [x] Comment lines, duplicate-key overwrite and `\n`, `\t`, `\r`, `\\` escape
  decoding in values.
- [x] Active language plus fallback language lookup, returning the key itself
  when a key is missing.
- [x] Runtime entry edits, `has`/`get` lookups, language and entry counts and
  clear.
- [x] `{name}` placeholder formatting from parallel name/value arrays with
  safe truncation and verbatim unknown placeholders
  (`ce_localization_format()`).

### Image processing toolkit (`src/imageops.c`)

- [x] Nearest and bilinear RGBA8 resizing (`ce_image_resize_rgba()`).
- [x] Cropping with transparent-black out-of-bounds pixels
  (`ce_image_crop_rgba()`).
- [x] Horizontal/vertical flips and 90-degree rotations with output-dimension
  reporting (`ce_image_flip_rgba()`, `ce_image_rotate90_rgba()`).
- [x] In-place source-over blending with opacity, fills, component-wise tints
  and Rec. 709 grayscale.
- [x] Separable box blur with edge clamping (including alpha) and clamped-edge
  bilinear sampling (`ce_image_blur_rgba()`, `ce_image_sample_rgba()`).

### Time-of-day sky model (`src/timeofday.c`, `src/renderer.c`)

- [x] Analytic sun/moon directions, elevation and azimuth from time of day,
  latitude (±66°) and day of year (wrapped) (`ce_time_of_day_eval()`).
- [x] Daylight, twilight, night and star-intensity factors; sun, moon, active
  light, sky/ground ambient, sky top/horizon and fog colours.
- [x] Non-finite input sanitisation and a default noon/45°/day-172 setting
  (`ce_time_of_day_settings_default()`).
- [x] Renderer integration: `ce_renderer_set_time_of_day()` evaluates the
  model and applies sun/ambient/fog/backdrop through the existing renderer
  setters; the renderer stores the settings for
  `ce_renderer_time_of_day()`, and NULL restores the default noon sky.

## Unique features added in Beta 2

All eight Beta 2 additions have working, host-tested portable implementations.
Limits are repeated in [Known limitations](#known-limitations) and the README.

- [x] **Navigation grid and A* pathfinding** — world-space grid with
  walkable/cost cells, 4/8-direction movement, corner-cut prevention,
  heuristic choices, rect/circle/segment blockers, nearest-walkable snapping,
  line of sight, smoothed paths, length and search statistics
  (`ce_navgrid_*`). Host-tested. It is a single-layer 2D grid without
  NavMesh polygons or dynamic obstacle avoidance.
- [x] **2D camera** — Y-down pixel-space camera with zoom, rotation, view and
  projection matrices, world/screen transforms, visible bounds, conservative
  visibility tests, deadzone follow, snap and bounds clamp (`ce_camera2d_*`).
  Host-tested. Visibility is approximate for rotated views.
- [x] **Tilemap** — flagged tile grid with solidity, fills, solid overlap
  tests, swept AABB collision and camera-culled batcher drawing with atlas
  regions or tinted rectangles (`ce_tilemap_*`). Host-tested. Drawing ignores
  camera rotation so tiles stay axis-aligned.
- [x] **Developer console** — command/cvar registry, tokenizer with quotes and
  escapes, built-in `help`/`echo`/`clear`/`set`/`get`, typed cvars, output log,
  history, completion and batcher drawing (`ce_console_*`). Host-tested.
  Capacities are fixed and text is ASCII.
- [x] **Event bus** — named immediate and queued events, one-shot
  subscriptions and mutation-safe dispatch (`ce_eventbus_*`). Host-tested.
  Payloads are caller-owned `void *` pointers plus a `double`.
- [x] **Localization string tables** — per-language `key=value` tables with
  fallback and `{name}` formatting (`ce_localization_*`). Host-tested. There
  is no pluralization, gender or UTF-8 shaping; text is passed through as
  bytes.
- [x] **Image processing toolkit** — CPU-only RGBA8 resize, crop, flip,
  rotate90, blend, fill, tint, grayscale, box blur and bilinear sample
  (`ce_image_*` extensions). Host-tested. No mipmap generation, colour-space
  conversion or GPU upload wrapper.
- [x] **Time-of-day sky model** — analytic sun/moon/ambient/sky/fog/star
  evaluation plus renderer sun/ambient/fog/backdrop wiring
  (`ce_time_of_day_*`, `ce_renderer_set_time_of_day()`,
  `ce_renderer_time_of_day()`). Host-tested and covered by a hidden-window
  render test. It is an analytic lighting model: it does not move the cloud
  layer, add stars as geometry or add a volumetric god-ray pass.

## Compatibility and testing

- Existing Beta 1 and earlier APIs and behaviour are preserved; existing scene
  files, v1 save documents, v2 runtime documents and v3 instance documents
  continue to load.
- Host unit tests pass at 3898 checks and render regression tests pass at 4086
  checks on the desktop build. `make ps5-syntax` and the full `make all` build
  of the library and demo also pass.
- The renderer time-of-day wrappers are exercised by `tests/render_tests.c`;
  the other Beta 2 modules are host-tested without an OpenGL context.

## Known limitations

- The navigation grid is a single-layer 2D grid (max 1024×1024) with uniform
  cell size; there is no NavMesh/polygon nav graph, multi-level/height
  support, or dynamic obstacle avoidance. Snapping searches at most 32 cells
  for `ce_navgrid_find_path()`.
- `ce_tilemap_draw()` ignores camera rotation (tiles stay axis-aligned), and
  the tilemap is axis-aligned with a fixed top-left origin. Cell ids are 16-bit
  (max 65535).
- The developer console has fixed command, cvar, history and output
  capacities, ASCII-only names/text and a single output log per console; it
  does not bind engine log output automatically.
- Event names are copied into fixed-size buffers, and queued events wait for
  the next flush when enqueued from a handler. Event payloads are not owned or
  serialized.
- Localization tables are `key=value` text without pluralization, gender,
  escaping beyond `\n`, `\t`, `\r` and `\\`, or UTF-8 shaping. Formatting
  expands `{name}` placeholders only and truncates on buffer capacity.
- Image operations are CPU-only RGBA8 helpers on top-down buffers; they do not
  generate mipmaps, convert colour spaces, load/save files themselves or upload
  to the GPU.
- The time-of-day model is analytic and evaluated per call; it updates the
  renderer's sun/ambient/fog/backdrop colours and intensities but does not
  animate clouds/stars or provide a GPU sky pass, and the renderer wrappers
  affect only the existing lighting settings.
