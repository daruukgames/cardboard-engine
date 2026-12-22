# Cardboard Engine 1.0.0 Release Candidate 3

Third release candidate of the 1.0 line. All Beta 2, RC1 and RC2 APIs, scene
formats, save documents and demos keep working. RC3 adds four engine
subsystems that close large gaps with general-purpose engines: a worker-pool
job system with parallel loops and deferred calls, audio bus routing with
effect chains, an impulse-based 2D rigid-body physics world, and a multiplayer
networking stack (deterministic network simulator, optional UDP transport,
reliable/unreliable channels, RPCs, serialization helpers and
server-authoritative state replication). The host unit suite grows from 5,326
to 6,929 checks.

`CE_VERSION_STRING` remains `"1.0.0"`; `CE_VERSION_STATUS` is set to
`"1.0.0rc3"`.

## What is new in RC3

### Jobs and parallel loops (`src/jobs.c`)

- [x] `ce_jobs` worker pool (`ce_jobs_create()` with 0 = CPUs − 1, a fixed
  count clamped to `CE_JOBS_MAX_WORKERS` (16), or a negative count for an
  inline pool; `ce_jobs_destroy()`).
- [x] `ce_jobs_run()` queues one-off jobs (`ce_job_fn(user)`) without blocking
  the caller; the queue holds `CE_JOBS_QUEUE_CAPACITY` (1024) pending tasks and
  rejects overflow. `ce_jobs_wait_idle()` blocks a non-worker thread until all
  queued and running jobs finish.
- [x] `ce_jobs_parallel_for()` splits `[0, count)` into chunks (explicit
  `chunk_size` or about four chunks per worker), runs helper chunks on workers
  and executes chunks on the calling thread too, so it makes progress even when
  every worker is busy. Nested calls from a pool worker, `jobs == NULL` and
  unthreaded pools run inline in the same order.
- [x] Thread-safe deferred calls: `ce_jobs_defer()` returns a handle (0 when
  the 1024-entry queue is full), `ce_jobs_cancel_deferred()` drops a pending
  call, and `ce_jobs_flush_deferred()` runs calls queued before the flush on
  the caller's thread (calls deferred during a flush wait for the next one);
  `ce_jobs_deferred_count()` reports pending entries.
- [x] Introspection: `ce_jobs_worker_count()`, `ce_jobs_threaded()` and
  `ce_jobs_pending()`. On builds without thread support (PS5) pools always
  have 0 workers and every call runs inline deterministically.

### Audio buses and effect chains (`src/audio.c`, `src/audiofx.c`, `src/audiofx.h`)

- [x] Every voice plays on a bus. The four built-in buses (music, SFX, UI,
  voice) gain gain/mute/solo flags, a parent route and ordered effect chains;
  custom buses (ids 4..15) are added with `ce_audio_mixer_bus_add(name,
  parent_bus)` up to `CE_AUDIO_MAX_BUSES` (16) and removed with
  `ce_audio_mixer_bus_remove()`, which re-parents children and moves voices to
  the removed bus's parent (or the master). Built-in buses cannot be removed.
- [x] Queries and routing: `bus_count`, case-insensitive `bus_find`, `bus_name`
  (including `"Master"`), `bus_exists`, `bus_set_parent` / `bus_parent`
  (rejects self-parenting, unknown buses and cycles),
  `bus_set_gain`/`bus_gain` (0..4), `bus_set_mute`/`bus_muted`,
  `bus_set_solo`/`bus_soloed`. When any bus is soloed, only soloed buses and
  the buses on their route to the master are audible.
- [x] Signal flow per mix block: voices sum into their bus before bus gain and
  effects, each bus runs its effect chain, scales by its gain and adds into its
  parent; buses process children-before-parent. The master bus
  (`CE_AUDIO_BUS_MASTER`) applies its own gain, then its effect chain, then the
  existing master reverb, then hard clipping. Default routing with no effects
  matches the old four-bus mixer output.
- [x] Seven bus effects (`ce_audio_fx_type`): stereo delay with feedback and
  ping-pong, chorus, tanh distortion, 3-band EQ (low shelf, peaking mid, high
  shelf), stereo-linked compressor (soft knee, attack/release, makeup),
  limiter (instant attack, smooth release, ceiling) and stereo width. Each
  effect has a `mix` dry/wet control, and all parameters are defined in
  `ce_audio_fx_params` with per-type defaults from
  `ce_audio_fx_params_default()` and sanitized ranges.
- [x] Effect chain management per bus (master included): `effect_add` (up to
  `CE_AUDIO_MAX_EFFECTS_PER_BUS` (8), returns chain index or -1),
  `effect_remove`, `effect_count`, `effect_type`,
  `effect_set_params`/`effect_params`, `effect_set_enabled`/`effect_enabled`
  (disabled effects pass audio through and keep state),
  `ce_audio_fx_type_name()` and `ce_audio_mixer_reset_effects()` to clear
  delay/chorus/filter/envelope state. Buses and effects are runtime-only and
  are not serialized.

### 2D rigid-body physics (`src/physics2d.c`)

- [x] `ce_physics2d` impulse-based world for circles and oriented boxes with
  static, dynamic and kinematic bodies. Fixed capacities:
  `CE_PHYSICS2D_MAX_BODIES` (1024) bodies and `CE_PHYSICS2D_MAX_JOINTS` (128)
  joints; handles are unique for the world's lifetime and never reused.
- [x] `ce_physics2d_body_desc_default()` plus descriptor fields for type,
  shape, position, angle, radius, half extents, velocity, angular velocity,
  density/mass, restitution, friction, gravity scale, damping, sensor flag,
  layers/masks and a user tag. `add_body`, `remove_body`, `body_exists`,
  `body_count`, gravity (default `(0, -9.81)` m/s²), solver iterations
  (`CE_PHYSICS2D_DEFAULT_ITERATIONS` = 8), `step(dt)`.
- [x] Collision detection for circle–circle, circle–box and oriented box–box
  with layer/mask filtering (`(a.layer & b.mask) && (b.layer & a.mask)`),
  sequential impulse resolution, Coulomb friction, restitution threshold,
  positional correction and angular velocity/torque integration. Contact
  callbacks receive both handles, the manifold normal (from body A toward
  body B), contact point and penetration depth; a pair has at most 2 contact
  points and up to 4096 contact points are solved per step. `step(dt)` clamps
  dt to 0..0.1 s and solver iterations are 1..64.
- [x] Sensors never collide, push or move; they report overlaps through the
  sensor callback once on entry (`entered = true`) and once on exit
  (`entered = false`) for each sensor/non-sensor pair matching layers.
- [x] Body state queries and setters (`position`, `angle`, `velocity`,
  `angular_velocity`, `mass`, `set_body_position/angle/velocity/
  angular_velocity`) and forces (`apply_force`, `apply_torque`, `apply_impulse`,
  `apply_impulse_at`).
- [x] Queries: `ce_physics2d_raycast()` (closest hit with point, normal,
  distance, fraction and body handle; mask and sensor filtering),
  `ce_physics2d_overlap_circle()` and `ce_physics2d_overlap_box()` returning
  body handles.
- [x] Joints: pin (two-axis point constraint), distance and spring (stiffness
  and damping, applied explicitly at the start of a step), with
  `remove_joint` and `joint_count`. Worlds are deterministic for a fixed call
  sequence and runtime-only (not serialized).

### Networking (`src/net.c`)

- [x] Deterministic in-process network simulator (`ce_netsim_create/destroy`,
  `set_latency`/`set_jitter`/`set_loss`/`set_duplicate`, `latency`,
  `advance(dt)`). Time moves only in `ce_netsim_advance()`; packets are
  delivered into node inboxes and consumed by `ce_net_node_poll()`. Defaults:
  50 ms latency, zero jitter/loss/duplication.
- [x] Nodes (`ce_net_node_create(sim, address, events, user)`): with a
  simulator the address is the endpoint name (unique, up to 63 bytes); without
  a simulator on desktop builds the node binds a non-blocking IPv4 UDP socket
  (`"host:port"`, `":port"` or NULL for all interfaces and an ephemeral port,
  reported by `ce_net_node_local_port()`). On PS5 or with `CE_NO_SOCKETS` only
  the simulator backend exists and non-simulator creation returns NULL.
- [x] Server/client model: `ce_net_node_listen()` (server id
  `CE_NET_SERVER_ID` = 1), `ce_net_node_connect(address)` (handshake with
  nonce, retry every 0.15 s, 10 s connect timeout emitting
  `CE_NET_EVENT_ERROR`), `ce_net_node_poll(dt)` (timers, retransmits, pings,
  timeouts, receive), `ce_net_node_disconnect(peer)` (one peer, or
  `CE_NET_BROADCAST` for all) and timeout/disconnect events. Client ids are
  assigned from 2..`CE_NET_MAX_PEERS` (32); `CE_NET_BROADCAST` (0) targets all
  clients from the server and means the server from a client.
- [x] Queries and stats: `is_server`, `listening`, `is_connected`, `local_id`,
  `peer_count`, `peer_connected`, `local_port`, `rtt`, `address` and
  `ce_net_node_stats()` (packets sent/received/dropped/retransmitted and
  bytes sent/received).
- [x] Transport: 8 channels (`CE_NET_CHANNEL_COUNT`), reliable messages up to
  `CE_NET_MAX_MESSAGE_SIZE` (64 KiB) fragmented into up to 64 packets and
  reassembled, unreliable messages up to `CE_NET_MAX_UNRELIABLE_SIZE` (1169
  bytes, single packet). Reliable delivery is packet-level acknowledged with
  32-bit ack bitfields, retransmission ring and adaptive RTO (0.08–1.0 s), and
  per-channel sequence numbers give exactly-once, in-order delivery per
  channel without head-of-line blocking across channels. Unreliable messages
  are delivered at most once and stale packets are dropped.
- [x] Events: `CE_NET_EVENT_CONNECTED`, `DISCONNECTED`, `MESSAGE` (peer,
  channel, reliable flag, data valid for the callback only) and `ERROR`.
  Channel `CE_NET_REPLICATION_CHANNEL` (7) is reserved for replication when
  replication is in use.
- [x] RPCs by case-sensitive name (up to 63 bytes, 64 handlers per node;
  re-registering replaces the handler): `ce_net_rpc_register`,
  `ce_net_rpc_unregister`, `ce_net_rpc_call(node, peer, name, data, size,
  reliable)` (broadcast supported from the server). Handlers receive the
  sending peer id; unknown names are dropped on receipt.
- [x] Little-endian serialization helpers: `ce_blob_writer` and
  `ce_blob_reader` for u8/u16/u32/u64/f32/v2/v3, length-prefixed strings and
  raw bytes, with size checks, truncation failure (`ce_blob_reader_ok()`) and
  string-destination capacity checks (`ce_blob_read_string()`).
- [x] Server-authoritative replication: both sides create
  `ce_net_replication` with the same fixed property layout (1..32 properties,
  each 1..1024 bytes). The server spawns entities with a game-defined type
  (`ce_net_replication_spawn`, up to 256 entities), writes typed properties
  (`set`, `set_i32/f32/v2/v3`) and calls `ce_net_replication_tick()` to send
  dirty properties; spawns and despawns travel reliably on channel 7 and
  pending spawns are retained until a client is connected. Clients receive
  read-only mirror copies updated by spawn/despawn/state callbacks from
  `ce_net_node_poll()` (spawn before state) and readable through
  `get`/`get_i32/f32/v2/v3`; client spawn/set/despawn calls are rejected.
  `has_entity` and `destroy` (also clears the node's replication pointer) round
  out the API.

## Compatibility

- All RC3 additions are additive and live in new public functions, types and
  constants appended to `include/cardboard.h`; existing signatures, struct
  fields and default behaviour are unchanged.
- The desktop Makefile now compiles with `-pthread` for the job pool, and the
  host test binary links the new modules (`jobs`, `audiofx`, `physics2d`,
  `net`). The PS5 build files compile `src/jobs.c`, `src/audiofx.c`,
  `src/physics2d.c` and `src/net.c` with `-DCE_PLATFORM_PS5` (no pthreads and
  no sockets); all four pass a host `-DCE_PLATFORM_PS5 -fsyntax-only` check.
- Headless host checks: `make test` passes **6,929 unit checks** and **4,100
  render checks**. `make all` and `make ps5-syntax` pass.
- Unverified: no real PS5 hardware build was run (the PS5 SDK is not installed
  here), so the console build was only syntax-checked against host headers.
  The UDP loopback test runs on localhost and does not exercise real network
  conditions; latency/loss/jitter/duplication behaviour was verified through
  the deterministic simulator. Audio effect output was verified with
  numeric/buffer assertions and not by listening; the network stack was not
  tested across different machines, NAT or firewalls.
- Known limits: replication requires matching property layouts on both sides
  and has no automatic late-join resync for entities spawned before a client
  connected; there is no delta compression, encryption or bandwidth
  estimation; networking is IPv4 UDP only on desktop and simulator-only on
  PS5; physics2d worlds and audio buses/effects are runtime-only and not
  serialized.
