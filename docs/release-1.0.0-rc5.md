# Cardboard Engine 1.0.0 Release Candidate 5

Fifth release candidate of the 1.0 line. All Alpha, Beta, RC1, RC2, RC3 and
RC4 APIs, scene formats, save documents and demos keep working. RC5 adds five
portable gameplay subsystems — card decks, slot inventories, checksummed save
slots, sprite-sheet animation and a 2D spatial hash — and expands Cardboard
Workshop with five new panels that exercise them alongside the existing 2D
physics, AI, audio and event/localization systems. The host unit suite grows
from 8,078 to 12,694 checks while the 4,100 render checks stay green.

`CE_VERSION_STRING` remains `"1.0.0"`; `CE_VERSION_STATUS` is set to
`"1.0.0rc5"`.

## What is new in RC5

### Card decks (`src/cards.c`)

- [x] `ce_card_library` holds up to `CE_CARDS_MAX_DEFS` (128) card definitions
  with name (31 bytes), type, text, cost, value and a 32-bit tag mask.
  Definitions are added with `ce_card_library_add()` (returns the new index,
  rejects empty/duplicate names and a full table), counted, fetched by index
  and looked up by case-sensitive name with `ce_card_library_find()`.
- [x] `ce_deck` is a library view plus up to `CE_CARDS_MAX_PILES` (8) named
  piles (add, count, name, lookup, size), each holding up to
  `CE_CARDS_MAX_PILE_CARDS` (256) definition indices top-last, so the top card
  is `from_top = 0`. `ce_deck_create()` takes a library for definition
  validation or `NULL` to skip it, and owns a deterministic `ce_rng` seeded
  with 0 (`ce_deck_seed()` resets it). `ce_deck_card_count()` and
  `ce_deck_count_def()` total cards across piles.
- [x] Pile edits: `ce_deck_add_card()` / `ce_deck_add_cards()` add on top or
  at the bottom (partial adds return how many fit); `ce_deck_peek()`,
  `ce_deck_find_def()` and `ce_deck_remove_top()` / `ce_deck_remove_at()`
  inspect and remove; `ce_deck_draw()` / `ce_deck_draw_n()` move the top card
  or a run between piles; `ce_deck_draw_matching()` moves the topmost card
  with a given definition; `ce_deck_move()` relocates a card by top-relative
  index to either end of another pile; `ce_deck_shuffle()` runs a Fisher-Yates
  shuffle of one pile with the deck RNG (empty piles succeed).

### Inventories (`src/inventory.c`)

- [x] `ce_inventory` owns up to `CE_INVENTORY_MAX_DEFS` (128) item definitions
  (id, name, category, weight, stack limit clamped to 1..9999, value and tags)
  and a fixed number of slots (1..`CE_INVENTORY_MAX_SLOTS`, default 64 max).
  Registration rejects empty or duplicate ids and non-finite weights;
  definitions are queried by index or case-sensitive id, and capacity and
  occupied-slot counts are exposed.
- [x] `ce_inventory_add()` fills partially filled stacks in slot order before
  using empty slots and returns how many fit; `ce_inventory_remove()` takes
  from the highest slot index downward and returns how many were removed;
  `ce_inventory_count()` sums a definition across slots.
- [x] Slot access: `ce_inventory_slot_at()` reads a slot without touching the
  outputs on failure; `ce_inventory_set_slot()` clears on `def < 0` or
  `count <= 0` and clamps to the item's stack limit otherwise;
  `ce_inventory_clear_slot()` and `ce_inventory_clear()` reset slots.
  `ce_inventory_move_slot()` moves a stack into an empty slot, merges a
  matching item up to its stack limit or swaps the two slots.
- [x] `ce_inventory_transfer()` moves up to `count` items from one slot into a
  different inventory, filling partial stacks before empty slots, and returns
  the moved amount. `ce_inventory_sort()` merges partial stacks (lowest slot
  first), orders occupied slots by category then id (case-sensitive ascending)
  and pushes empty slots to the end. `ce_inventory_total_weight()` sums
  weight × count over occupied slots.

### Save slots (`src/savegame.c`)

- [x] Versioned, checksummed save container: a fixed 280-byte little-endian
  header (`CE_SAVEGAME_HEADER_SIZE`) holding magic, format version 1, the
  game's own version and flags, payload size, CRC32 of the payload, Unix
  timestamp, playtime (clamped to ≥ 0 on write), slot, title and summary,
  followed by the raw payload bytes.
- [x] Pure memory helpers: `ce_savegame_write_memory()` serializes a header
  and payload into a malloc-ed buffer; `ce_savegame_read_memory()` validates
  magic, format, header size, payload size and CRC32 and returns a malloc-ed
  payload copy (freed with `ce_savegame_free()`); `ce_savegame_checksum()` is
  IEEE CRC32; `ce_savegame_meta_default()` fills defaults.
- [x] File helpers: slot names are 1..47 bytes of `[A-Za-z0-9_-]` and map to
  `<slot>.cesav` inside a caller-managed directory
  (`ce_savegame_slot_valid()`, `ce_savegame_slot_path()`).
  `ce_savegame_save()` writes `<slot>.cesav.tmp` and renames it into place so
  a failed write never leaves a half-written slot; `ce_savegame_load()`
  rejects corrupt or truncated files; `ce_savegame_exists()` and
  `ce_savegame_delete()` manage slots.
- [x] `ce_savegame_list()` scans a directory, skips invalid or corrupt files
  and writes valid headers newest timestamp first with slot name ascending as
  the tie-break, up to the caller's capacity.

### Sprite-sheet animation (`src/sprite.c`)

- [x] `ce_sprite_sheet` is a row-major grid of equal frames; frame 0 is the
  top-left cell in UV space with `v` growing downward.
  `ce_sprite_sheet_frame_uv()` returns the UV rectangle for a valid frame and
  the grid can be queried for columns, rows and frame count.
- [x] `ce_sprite_anim` clips reference sheet frames with per-frame durations
  (seconds), a loop flag and up to `CE_SPRITE_MAX_EVENTS` (16) named events
  attached to clip-frame indices. Descriptors validate 1..64 frames within the
  sheet, replace non-finite or non-positive durations with 0.1 s and drop
  out-of-range events (compacting the list). Clips return name, frame count,
  duration, loop flag and event accessors and do not own the sheet.
- [x] `ce_sprite_player` references (does not own) a clip. A new player starts
  on clip frame 0, stopped and not finished; `set_anim()` switches clips and
  resets. `play()` rewinds to frame 0 and starts, `pause()` holds position,
  `resume()` continues without rewinding and `stop()` rewinds and stops.
  `seek()` clamps to `[0, duration]` and clears finished before the end;
  `set_speed()` treats negative or non-finite values as 0 (default 1).
- [x] `ce_sprite_player_update(player, dt, callback, user)` advances by
  `dt * speed`, fires frame-entry events in order (including the frame entered
  after a loop wrap) and returns how many fired; `play()` and `seek()` do not
  fire events. One-shot clips stop at the end with `finished` true; looping
  clips wrap. Frame indices, elapsed time, duration, playback flags and the
  current UV rectangle are queryable.

### 2D spatial hash (`src/spatial.c`)

- [x] `ce_spatial2d` is a bounded uniform grid over an AABB in the XY plane
  with a caller-chosen cell size. Creation validates finite, positive extents
  and cell size, up to 128 cells per axis and `CE_SPATIAL2D_MAX_CELLS` (16384)
  total cells.
- [x] Up to `CE_SPATIAL2D_MAX_ITEMS` (4096) items with unique integer ids and
  AABBs: `ce_spatial2d_upsert()` inserts or updates (rejecting non-finite or
  inverted bounds and a full table), `ce_spatial2d_remove()`,
  `ce_spatial2d_has()`, `ce_spatial2d_count()` and `ce_spatial2d_clear()`.
  AABBs are stored unclipped, but cells outside the grid fold onto the
  boundary, so objects straddling the edge remain discoverable.
- [x] Exact queries: `ce_spatial2d_query_point()`, `ce_spatial2d_query_box()`
  (inclusive edges) and `ce_spatial2d_query_circle()`. Each deduplicates the
  candidate cells, tests the exact stored AABB/circle, writes ids in ascending
  order and returns the number written (capped at `capacity`). Invalid
  arguments (NULL grid, non-finite or inverted range, negative radius, NULL
  `out_ids` with positive capacity) return -1; capacity 0 with a NULL output
  returns 0 after validation.

### Cardboard Workshop editor updates (`examples/editor`)

- [x] The right panel now has ten tabs in a compact two-row strip:
  **Inspector**, **World**, **Assets**, **Animate**, **Python**,
  **Gameplay**, **2D**, **AI**, **Audio** and **Events**. The View menu,
  toolbar Views popup and `--help` text list the new panels, and the window
  title/status bar report RC5.
- [x] **Gameplay**: card deck workbench (deck/library summary, add to
  draw/hand, draw, draw three, shuffle, play matching card, discard, reset and
  pile contents), inventory editor (item picker, add/remove/sort/clear, slot
  readout with per-slot clear and weight) and save slots stored under
  `/tmp/opencode/cardboard_editor_saves` (the current scene JSON is saved,
  loaded back into the editor with undo reset, listed and deleted).
- [x] **2D**: `ce_physics2d` world preview with run/step toggle, gravity,
  add circle/box and reset; spatial hash workbench with ImDrawList preview,
  box/circle/point query modes, hit readout and reset; sprite animation
  preview with sheet grid, clip/frame readout, play/pause/stop/seek controls
  and fired-event log.
- [x] **AI**: navgrid preview (click cells to toggle walls, start/goal
  drag fields, Find Path, optional flow-field arrows, visited/open-peak
  readout), steering preview with add/reset agents targeting a movable point,
  blackboard viewer/editor with inline typed value editing and an add/update
  form, and a behavior tree display with Tick Tree / Reset Tree over a
  selector that attacks while `ammo > 0` and falls back to idle.
- [x] **Audio**: master volume, optional device output toggle (disabled in
  capture mode), bus list with gain/mute/solo/parent routing, add/remove
  custom buses, master reverb settings and tail reset, per-bus effect chain
  editing (add/toggle/remove) and a 440 Hz sine test tone.
- [x] **Events**: event bus panel with name/number/delay/sticky fields,
  Emit / Force Sticky / Enqueue / Enqueue Delayed / Flush / Clear controls, a
  wildcard listener log and a bus history view; localization panel with
  active/fallback language, language chips, entry set/remove/list, direct
  lookup, `greet` format sample and missing-key list.
- [x] Main loop hooks: physics2d steps while its run toggle is on, the sprite
  player advances with its event callback, the event bus flushes queued and
  delayed events every frame, and steering agents arrive at the target while
  the scene is playing. `init_rc5_panels()` / `shutdown_rc5_panels()` own the
  RC5 runtime state.
- [x] Editor captures verify all ten tabs render; RC5 editor state is session
  data and is not written into cardboard-scene JSON.

### Documentation and other changes in this tree

- [x] README feature list, layout table, editor description, limitations and
  release table updated for RC5.

## Compatibility

- All RC5 additions are additive and live in new public functions, types and
  constants appended to `include/cardboard.h`; existing signatures, struct
  fields and default behaviour are unchanged.
- New sources `src/cards.c`, `src/inventory.c`, `src/savegame.c`,
  `src/sprite.c` and `src/spatial.c` are picked up automatically by the
  desktop library wildcard and the PS5 `SOURCES` wildcard. The host test
  binary explicitly links the five new objects.
- Headless host checks: `make all test` passes **12,694 unit checks**
  (up from 8,078 in RC4) and **4,100 render checks**. `make editor` and
  `make editor-capture` succeed; the five new editor tabs and the two-row tab
  strip were checked in 1600×900 captures. The five new C modules were also
  syntax-checked with `-DCE_PLATFORM_PS5 -fsyntax-only` against host headers.
- Unverified: no real PS5 hardware build was run (the PS5 SDK is not installed
  here), so the console build was only syntax-checked against host headers.
  Editor audio was only checked for compiling and rendering controls in
  capture mode; device output and the test tone were not auditioned by ear, and
  interactive mouse/keyboard flows in the new tabs were not driven
  automatically beyond frame captures and the unit-tested modules underneath.
- Known limits: card decks store definition indices with a fixed 8 piles ×
  256 cards and 128 definitions and no serialization; inventories are fixed at
  64 slots × 128 definitions, sorting is category/id only and state is
  runtime-only; save slots store opaque payloads without encryption,
  compression or automatic directory creation, and `ce_savegame_list()` scans
  every `.cesav` file in the directory; sprite clips are capped at 64 frames
  and 16 events per clip, hold floats with no root-motion or atlas packing
  support, and the sheet itself is an external texture; the spatial hash is a
  bounded XY grid with at most 4096 items and 16384 cells, folds out-of-bounds
  cells onto the border, and returns exact queries by linear scan of
  candidates rather than sorted layer/ray results. None of the new RC5
  subsystems are saved by the scene format; the editor panels keep their data
  in session memory, except save slots which store the scene JSON file.
