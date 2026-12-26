# Milestone 12 limits: networking, the player and packaging, Android

Measured on 2026-12-18, branch `milestone-12` (`5347e9a`), with the existing Release binaries in
`build-m8-windows-msvc-release/bin`. No engine code was changed and nothing was built. Each number is marked as one of:
**measured** (run on this PC), **code** (read from source at file:line) or **derived** (worked out from code and
measured numbers).

> **CPU** AMD Ryzen 7 5800X (8 cores, 16 threads) · **GPU** NVIDIA GeForce RTX 3080 10 GB, driver 576.28 · 128 GiB
> DDR4-3600 · Windows 10 Pro 22H2 (`docs/evidence/m12-audit/baseline/hardware.txt`). Scratch projects on the NVMe SSD
> (`%TEMP%\m12-limits-npa`, left in place apart from the 4 GiB pack, which was deleted), programs on the hard disk.

Every measured row is on the 5800X. **No run in this area used the GPU.** The headless player, the test programs and
`dead_signal.exe --bots` make no window. No other program of ours ran during the timings.

How it was measured (scripts in `network-player-android/tools/`, run with `python -I`):
- `measure.py` (copied from `render-physics/tools`) records wall time, exit code and the whole-life peak working set
  of a process.
- `run_net_tests.py` runs each case of `networking_tests` (54), `networking_gns_tests` (9) and `dead_signal_tests`
  (16) on its own (`net_tests.txt`). All three programs bind 127.0.0.1 only. They were run from the working build
  folder, where the firewall has already been answered, so no prompt appeared.
- `run_bots.py` runs `dead_signal.exe --bots N --join 127.0.0.1:27999` with no host listening, for N from 1 to
  16,384 (`bots_no_host*.txt`).
- `snapshot_bytes.py` works out snapshot sizes from the wire format (derived, `snapshot_bytes_blob*.txt`).
- `player_limits.py` covers the headless player's switches, `--ticks` up to 10^7, `--state-every 1`, input files,
  `Game.project` limits, the 256 MiB scene read, and `.pak` files it writes in the engine's own format (one has its
  files past 4 GiB, others have damaged headers). Results are in `args.txt`, `ticks.txt`, `state.txt`, `input.txt`,
  `bigfile.txt`, `project.txt`, `scene.txt` and `pack.txt`.
- Android: there is no phone (`adb devices` listed nothing; that call started the adb daemon, which was stopped again
  with `adb kill-server`). Numbers come from code, from `build-m8-android-arm64/apk` and from the M8 and M11
  evidence (`android.txt`).

**What could not be run.** `dead_signal.exe` can host only from its windowed App: `--bots` is the only mode without a
window (`Games/DeadSignal/src/windows/main.cpp:130-197`, `glfwCreateWindow` at :236). Its host also listens on every
interface, because `listen_address` is empty (`gns_transport.h:23-26`, `session.cpp:78`). So no live host was run.
No test program measures replication with more than 4 players or with large entity counts. Those limits are therefore
code reads plus the derived wire sizes below. Measuring them needs a benchmark program, which means a code change.

## 1. The first thing that breaks

1. **Replication: a host with more than 1,024 replicated entities disconnects every client.** The host encodes up to
   about 11,000 entities in its 256 KiB writer (`replication.cpp:477-488`). Each client decodes with
   `read_snapshot(r)`, whose default is 1,024 entities (`replication.h:97`, used at `replication.cpp:655`). A larger
   count is "malformed": the handler fails the reader, and ConnectionManager treats a reader that is not fully read
   as a protocol violation and closes the connection (`connection_manager.cpp:269-273`). Nothing on the host warns
   about this. The decoder's refusal of an oversized count is tested (`replication_rejects_malformed_snapshots`). The
   host sending 1,025 entities is code-read only. Dead Signal stays far below it: at most 4 survivors and 40 zombies
   (`dead_signal_sim.h:48-49`).
2. **Before that: about 560 entities fill GNS's default 256 KiB/s per connection** (derived). One entity takes 22-24
   bytes (`replication.cpp:102-122`), and the host sends 20 snapshots a second. The engine sets no GNS send rate
   (`gns_transport.cpp:40-48`), so GNS uses its default of 256 KiB/s for both minimum and maximum
   (`csteamnetworkingsockets.cpp:84-85` in resources). Past that, snapshots queue behind one another and arrive late.
   Once the 512 KiB send buffer (`:78`) is full, sends fail. Separately, any snapshot over about 1,300 bytes (about 50
   entities) is split into several UDP packets (`steamnetworkingsockets_internal.h:266`). Losing any one packet loses
   the whole unreliable snapshot. A Dead Signal wave at its full 44 entities, plus up to 32 shots in its game blob, is
   about 1.7 KB: 2 packets.
3. **Players: 64 is the most a ReplicationServer can have, even though `max_players` is a u8.** Clients refuse a
   roster of more than 64 players as malformed (`replication.cpp:645`) and are disconnected the same way as in item 1.
   Dead Signal's cap is 4 (`dead_signal_sim.h:48`), and a fifth player is told the game is full. That is tested and
   passes (`dead_signal_a_fifth_player_is_told_the_game_is_full`,
   `replication_players_take_slots_and_a_fifth_is_turned_away`, `server_full_rejects_extra_clients`).
4. **One process can run at most about 16,000 GNS clients.** Each `--bots` client is its own GnsTransport with its own
   UDP socket, and Windows has 16,384 dynamic UDP ports (`android.txt`). 4,096 bots ran (76 MiB). 16,384 bots failed
   cleanly after 75 s with "error: cannot join 127.0.0.1:27999", exit 1. `--bots` has no cap of its own
   (`Games/DeadSignal/src/windows/main.cpp:81`). This matters only for load tests. A real game has a few players.
5. **Headless input files: the cost of every tick grows with the number of statements.** `InputScript::at()` scans
   every hold, press and look statement for every action on every tick (`input_script.cpp:226-279`). 100,000 statements
   add 6.8 ms to each tick, and 1,000,000 add 110 ms. The 16.7 ms tick is passed at about 150,000-250,000 statements.
   There is no limit on the file's size or its statement count: a 1 GiB file is read whole (1.4 GiB peak).
6. **The phone misses 60 fps in Dead Signal's waves** (M8 evidence, older build). On the Adreno 611 at the defaults
   (60 % scale, no MSAA, low shadows to 30 m) it ran 55.5-56.7 fps with a bot playing and 52.8-55.3 fps played by the
   user. At full size with 4x MSAA it ran 18.5-18.8 fps. The phone is bound by fill rate
   (`docs/evidence/m8-android/slice4_dead_signal.txt`). In M11 all three APKs reached 59.8-59.9 fps on their title or
   menu screens (`docs/evidence/m11-phone/phone_checks.txt`). Nothing was measured in play in M11.

Everything else in this area refused cleanly with a message that names the problem (section 2). The only exceptions
are the silent clamps noted there.

## 2. Hard limits

### 2.1 Networking

| Limit | Value | Where | Tested? Result |
|---|---|---|---|
| Players in a replicated game (default) | 4 | `Engine/Networking/include/engine/net/replication.h:44` | Yes (tests). A fifth player is turned away: `replication_players_take_slots_and_a_fifth_is_turned_away` passes, 54 ms. |
| Players a client accepts in a roster | 64 | `Engine/Networking/src/replication.cpp:645` | Code only. A host configured with more than 64 players would get every client disconnected for a malformed message once the 65th player joins (section 1, item 3). |
| Dead Signal players | 4 | `Games/DeadSignal/src/sim/dead_signal_sim.h:48`, `net/session.cpp:23` | Yes (test). `dead_signal_a_fifth_player_is_told_the_game_is_full` passes. |
| Dead Signal zombies alive | 40 | `dead_signal_sim.h:49`, spawn check `dead_signal_sim.cpp:410` | Code. The test `dead_signal_four_players_play_waves_together` reaches wave 9 (264 kills) under this cap. |
| Dead Signal shots in a snapshot's game blob | 32 newest | `dead_signal_sim.cpp:207` | Code. Silent: older shots are dropped from the blob. |
| Peers on a ConnectionManager (default) | 32; ReplicationServer sets it to `max_players` | `connection_manager.h:50`; `replication.cpp:55` | Yes (test). `server_full_rejects_extra_clients`: the extra client is closed with ServerFull. |
| Message size, ConnectionManager (default) | 64 KiB | `connection_manager.h:52`; check `connection_manager.cpp:235` | Yes (tests). `oversized_message_rejected` and `oversized_and_runt_messages_are_violations` pass. |
| Message size, replication | 256 KiB | `replication.cpp:58` | Code. |
| Message size, GNS transport | 512 KiB (`k_cbMaxSteamNetworkingSocketsMessageSizeSend`) | `gns_transport.cpp:287, 359-362`; `steamnetworkingtypes.h:846` (resources) | Code. Returns MessageTooLarge. The 256 KiB replication limit comes first. |
| Message size, loopback transport | 512 KiB | `loopback_transport.h:15`, `loopback_transport.cpp:175` | Code. |
| Messages per peer per poll | 512, then "message flood" and a disconnect | `connection_manager.h:54`, `connection_manager.cpp:231-233` | Yes (test). `message_flood_is_violation` passes. |
| Handshake timeout | 10 s | `connection_manager.h:56` | Yes (test). `handshake_timeout_closes_silent_peer` passes. |
| GNS connect and connected timeouts | 10 s each | `gns_transport.h:17-18` | Yes (measured). With no host, every bot ended after 10.1-10.9 s (1-1,024 bots) with "The connection to the host was lost (Timed out attempting to connect)". One single-bot run said "The host did not answer." Exit 0 either way. |
| Snapshot entities a client decodes | 1,024 | `replication.h:97`, `replication.cpp:124-131`, call `:655` | Partly (test). A count of 2^30 is refused before anything is allocated. The host sending more than 1,024 is code only (section 1, item 1). |
| Snapshot size the host can encode | 256 KiB writer, about 11,000 entities | `replication.cpp:477-488` | Code/derived. `send_snapshot` returns MessageTooLarge. |
| Snapshot game blob | 16 KiB | `replication.cpp:14, 155` | Code. |
| Inputs in one input message | 16 | `replication.cpp:13, 441` | Code. A larger count is malformed. |
| Inputs queued per player at the host | 6; older ones dropped | `replication.h:49`, `replication.cpp:375, 468` | Yes (test). `replication_a_silent_player_keeps_the_last_input_and_the_queue_is_bounded`. |
| Snapshots buffered by a client | 32 | `replication.h:103`, `replication.cpp:223` | Code. Older ones are dropped. |
| Player name | 32 bytes, cut silently | `replication.cpp:11, 346, 611` | Code. `substr` counts bytes, so it can split a UTF-8 character. |
| Game name and version in a join | 64 bytes | `replication.cpp:12, 397` | Yes (test). `replication_turns_away_another_game_or_version`. |
| Default ByteWriter | 64 KiB; a string longer than the buffer does not allocate | `byte_stream.h:19`, `byte_stream.cpp:10-16, 238-244` | Yes (tests). `writer_enforces_max_size`, `string_length_beyond_buffer_does_not_allocate`. |
| LAN beacon datagram | 512 bytes; game and session names 64 bytes each (cut silently by `substr`) | `lan_beacon.cpp:34, 98-130` | Yes (tests). `beacon_round_trip_and_rejections`, `beacon_heard_over_udp_on_this_machine` (127.0.0.1). |
| Beacons read per listener poll | 64 | `lan_beacon.cpp:231` | Code. More wait for the next poll. |
| Games a listener remembers | no limit. One entry per `ip:port` is kept forever; `games()` only filters by age | `lan_beacon.cpp:252, 256-263` | Code. A LAN that keeps sending beacons from new ports grows the map without bound. In practice it is bounded by senders times ports. |
| UDP sockets per process (GNS clients) | about 16,384, Windows' dynamic UDP ports, less those in use | Windows (`android.txt`); no engine cap (`Games/DeadSignal/src/windows/main.cpp:81`) | Yes (measured). 4,096 bots: fine. 16,384 bots: "cannot join", exit 1 after 75 s (section 3.1). |

### 2.2 The headless player, Game.project, scenes and packs

| Limit | Value | Where | Tested? Result |
|---|---|---|---|
| `--ticks`, `--state-every`, `--capture-tick` | 1 to 10,000,000 | `Engine/Player/src/main.cpp:101-107, 110, 139-150` | Yes. 0, -5, `1e3`, 10,000,001 and 2^64+1 are each refused at once with "--ticks takes a whole number from 1 to 10000000", exit 1. 10,000,000 runs (41.4 s, Blank). |
| `--state-every` greater than `--ticks`; `--capture-tick` greater than `--ticks` | refused | `Engine/Player/src/main.cpp:173-175` | Yes. "--state-every is more than --ticks"; "--capture-tick 11 is after the last tick, 10". |
| Input file size and statement count | **no limit**; the whole file is read into memory | `Engine/Player/src/main.cpp:296-302`; `input_script.cpp:68-210` | Yes. 1 GiB of comment lines: read and parsed in 7.0 s, 1,474 MiB peak, exit 0. Cost per tick grows with the statement count (section 3.3). |
| Input statements in tick order | refused when out of order | `input_script.cpp:96` | Code (also `headless_tests`). |
| Axis value | -1000 to 1000 | `input_script.cpp:117` | Code. |
| Issues listed in the state | the newest 64 | `Engine/Player/src/headless.cpp:14, 213` | Code (`headless_tests.issues_that_come_every_tick_list_only_the_newest_64`). |
| State output | no limit: one line per `--state-every` ticks | `headless.cpp:251` | Yes. Blank: 807-811 bytes a line. Shooter sample: 19,367-19,371 bytes a line. At the 10^7 cap with `--state-every 1` that would be 8.1 GB (Blank) or 194 GB (shooter) of JSON; disk space is the only limit (derived). |
| `Game.project` file | 1 MiB | `Engine/Player/src/player_game.cpp:13, 18` | Yes. Exactly 1,048,576 bytes loads. 1,048,577 is refused: "Game.project ... cannot be read: source file exceeds the size limit". |
| Game name | 1-64 bytes | `Engine/Runtime/src/project_settings.cpp:21` | Yes. 64 loads; 65 is refused: "A game's name is 1 to 64 bytes". |
| Version | 1-32 characters | `project_settings.cpp:66-68` | Yes. 32 loads; 33 is refused. |
| Window | 640x360 to 16384x16384 | `project_settings.cpp:81-82`; `user_settings.h:36` | Yes. 16384x16384 loads; 16385x900 and 639x360 are refused. |
| Package scenes | 256 besides the start scene | `project_settings.h:66`, `project_settings.cpp:70` | Yes. 256 loads; 257 is refused. |
| Input actions and axes | 64 each | `Engine/Gameplay/include/engine/gameplay/input.h:72`; `project_settings.cpp:152-154` | Yes. 64 loads; 65 is refused with the line number. |
| Bindings on one input | 16 | `input.h:72`; `Engine/Gameplay/src/input.cpp:249, 278, 311` | Yes. 16 loads; 17 is refused: "'Jump' has more than 16 bindings". |
| Touch buttons | 16, one per action | `touch_controls.h:53`; `project_settings.cpp:128-129` | Yes. 16 loads; 17 is refused: "a game has at most 16 touch buttons". A second button on the same action is refused: "'Jump' has a touch button already". |
| Scene file the player reads | 256 MiB | `player_game.cpp:13, 77` | Yes. 256 MiB + 1 is refused at once, 103 ms. **Exactly 256 MiB is read whole (519 MiB peak, 1.7 s) and then refused by the scene reader's own 64 MiB limit** (`Engine/Scene/src/Serialization.cpp:35`): "Trailing scene content or input limit exceeded". So the 256 MiB read limit never applies. Any scene over 64 MiB is refused only after it has been read. The 64 MiB limit itself is in `scene-editor.md`. |
| Pack format | header: u32 version, **u32 file count**, **u64** index offset and size; index: **u16 path length**, **u64** offset and size, SHA-256 per file | `Engine/Assets/include/engine/assets/content_pack.h:6-8`; `content_pack.cpp:199-216` | Yes. A pack written here with a 4.06 GiB file first, so the project and scene sit past 4 GiB (4,362,077,178 bytes), plays (60 ticks, 105 ms, 10 MiB). Offsets are 64-bit throughout. A path is limited to 65,535 bytes by the u16 length (code). |
| Files in a pack | 1,000,000 | `content_pack.h:49`; `content_pack.cpp:135, 253` | Yes. A header count of 1,000,001 is refused: "its header does not fit the file". 1,000,000 against a 2-file index: "its index ends early". Neither crashed (7 MiB peak). A pack with 50,000 materials is in `scene-editor.md`. |
| Pack index | 512 MiB, read whole into memory | `content_pack.cpp:19, 253-259` | Yes. An index size of 512 MiB + 1 is refused (header). |
| Damaged pack | refused | `content_pack.cpp:244-292, 303-320` | Yes. A truncated file, a 40-byte file ("shorter than its header") and one changed data byte ("'Scenes/main.scene' does not match its hash") are all refused with a message and exit 1. File hashes are checked only when the file is read. |
| One file read from a pack | read whole; the caller's `max_bytes` (1 MiB project, 256 MiB scene) | `content_pack.cpp:303-320` | Code. |
| Package Project | program 512 MiB, notices 4 MiB, credits 1 MiB, manifest 4 MiB | `Engine/Package/src/package.cpp:26-27` | Code only (also `scene-editor.md`). |

### 2.3 Android (no phone: code and earlier evidence)

| Limit | Value | Where | Tested? Result |
|---|---|---|---|
| GLES | 3.0 required (`glEsVersion 0x00030000`) | `Engine/Android/AndroidManifest.xml.in:7` | Read from evidence. The only phone tried (Adreno 611) reports OpenGL ES 3.2 (`m11-phone/*_logcat.txt` line 5). No GLES 3.0-only device has been tried. |
| Android API | 29 (Android 10) minimum | `CMakePresets.json:69` (`ANDROID_PLATFORM android-29`) | Code. Only Android 16 has been tried. |
| ABI | arm64-v8a only | APK contents (`android.txt`) | Read from the APKs. |
| Graphics settings from intent extras | scale 0.25-1, MSAA 1-4, shadows 0-3. Out-of-range values are **clamped silently**; the chosen values are logged on the "Graphics:" line | `Engine/Android/src/phone_host.cpp:144-153, 162`; defaults `phone_host.h:25-29` | Code. |
| The game's pack on the phone | copied from the APK to app storage at start, so the phone stores it twice. Unchanged packs are recognised by size plus the first and last 64 KiB | `Engine/Android/src/apk_files.cpp:13-58`; `android_main.cpp:3, 87` | Code. |
| APK size (measured on disk) | DeadSignal 30.3 MB, PhysicsShooter 35.9 MB, ThirdPerson 19.3 MB. Everything is stored uncompressed: `libgame.so` 12.2 MB (`libdeadsignal.so` 15.6 MB) plus the `Game.pak` (6.7-23.3 MB) | `build-m8-android-arm64/apk` (`android.txt`) | Measured (file sizes). The engine has no APK size limit. Store limits were not checked. |
| Memory on the phone | **unknown**: no PSS or heap figure was ever recorded | none in M8 or M11 evidence | Not measured. It needs the phone: `adb shell dumpsys meminfo <package>` during play. |

## 3. Soft limits

### 3.1 Networking

| What | Count | Time | Memory | Verdict (5800X) |
|---|---|---|---|---|
| Dead Signal, 4 players, 3 minutes simulated through the in-process loopback transport (`dead_signal_four_players_play_waves_together`) | 4 players, up to 44 entities, 5,400 ticks, wave 9, 264 kills | 97-155 ms for the whole case: about **0.02-0.03 ms per 30 Hz tick** for simulation and replication | 4 MiB | Far inside the 33 ms tick (30 Hz) |
| Replication over GNS on 127.0.0.1 with 2.5 % fake loss and 100 ms fake lag (`replication_four_players_over_gns_with_loss_and_lag`) | host plus 3 clients, 240 ticks | 8.0 s (real time: the case waits on the network) | 6 MiB | Passes. 203 bytes a snapshot to all clients (its `[info]` line) |
| Snapshot bytes per client (derived, `snapshot_bytes.py`) | 4 / 44 / 256 / 557 / 1,024 entities, 64-byte blob | 164 / 1,044 / 5,838 / 12,761 / 23,502 bytes; 3.2 / 20.4 / 114 / 249 / 459 KiB/s at 20 Hz | - | GNS's default 256 KiB/s is passed at **about 560 entities**. The client refuses more than **1,024**. More than 1,300 bytes (**about 50 entities**) means more than one packet |
| Dead Signal's worst snapshot (derived) | 44 entities plus a full blob (32 shots, about 750 bytes) | about 1.7-1.8 KB, 2 UDP packets; about 34 KiB/s per client, 3 clients: about 100 KiB/s from the host | - | Fine, but one lost packet loses the snapshot |
| `dead_signal.exe --bots N`, no host (`bots_no_host*.txt`) | 1 / 4 / 16 / 64 / 256 / 1,024 / 4,096 / 16,384 | 10.1 / 10.1 / 10.2 / 10.2 / 10.2 / 10.9 / 23.8 / 74.8 s | 8 / 8 / 9 / 9 / 13 / 26 / 76 / 144 MiB | All bots end cleanly up to 4,096. **16,384 fails ("cannot join", exit 1)**: out of UDP ports. Making each client takes longer as the count grows (4,096 needed about 13 s more than the 10 s timeout) |

### 3.2 The headless player (Blank template project, CPU only)

| What | Count | Time | Memory | Verdict (5800X) |
|---|---|---|---|---|
| `--ticks` (`ticks.txt`) | 1 / 10^4 / 10^5 / 10^6 / 10^7 | 0.105 / 0.156 / 0.51 / 4.15 / 41.4 s; **4.05-4.13 µs a tick** | 10 MiB flat | The 10^7 cap runs in 41 s. It is not a practical limit for an empty game. For the shooter's own cost per tick see `render-physics.md` |
| `--state-every 1` (`state.txt`) | Blank 10^5 ticks; shooter sample 6,000 ticks | 1.43 s (81 MB of JSON); 3.2 s (116 MB) | 10 MiB; 165 MiB | Output grows by 0.8 KB (Blank) or 19.4 KB (shooter) a tick. Disk space is the limit |

### 3.3 Headless input files (`input.txt`; N `tick 1: press Jump` lines, 601 ticks)

| Statements | File | Parse (1-tick run) | Extra per tick | Peak | Verdict (5800X) |
|---|---|---|---|---|---|
| 100 | 1.9 KB | 105 ms (same as none) | 0.005 ms | 10 MiB | fine |
| 1,000 | 19 KB | 103 ms | 0.088 ms | 10 MiB | fine |
| 10,000 | 190 KB | 106 ms | 0.68 ms | 10 MiB | fine |
| 100,000 | 1.9 MB | 154 ms | 6.8 ms | 21 MiB | 40 % of the 16.7 ms tick |
| 1,000,000 | 19 MB | 760 ms | **110 ms** | 117 MiB | **misses the tick 6.6 times over**; 601 ticks took 67 s |
| comment lines only | 1 GiB | 7.0 s | - | 1,474 MiB | read whole, no limit |

The cost is in `InputScript::at()`. For each fixed action it calls `held()` and `pressed()`, and each of those scans
every hold and press statement (`input_script.cpp:226-243`). The cost is the same on ticks where nothing is pressed.
The headless player has no frame budget, since it runs as fast as it can. This matters only for very long recorded
inputs, for example a converted real-input log at 60 Hz: about 250,000 statements is about one hour of one
statement per tick.

### 3.4 Android (from the M8 and M11 evidence; Adreno 611, 1640x720)

| What | Setting | Result | Source |
|---|---|---|---|
| Dead Signal in waves, a bot playing | full size, 4x MSAA + FXAA, medium shadows | 18.5-18.8 fps (render 11.8-12.9 ms, build 8.8-10.9 ms) | `m8-android/slice4_dead_signal.txt` |
| | 60 % scale, no MSAA, low shadows to 30 m (today's defaults) | 55.5-56.7 fps; the user's own play 52.8-55.3 fps | same |
| Title or menu screens, all three APKs (M11 build) | defaults | 59.8-59.9 fps after loading; first frame after 3.97-4.50 s | `m11-phone/phone_checks.txt`, `*_logcat.txt` |
| Memory, thermal throttling, long sessions | - | **unknown** | never measured |

## 4. What is known and what is not

- **Known (measured here):** every hard limit in the player, `Game.project` and pack tables refuses cleanly with a
  message that names it. 64-bit pack offsets work past 4 GiB. Networking caps that have tests pass. GNS clients time
  out cleanly after 10 s. One process runs at most about 16,000 GNS clients.
- **Code only:** the 64-player roster cliff and the 1,024-entity snapshot cliff (both disconnect every client with a
  "malformed" violation, not a clear message). GNS's 256 KiB/s default rate. The snapshot writer's 256 KiB. The
  unbounded LAN listener map. Silent cuts of names (32 or 64 bytes, possibly mid-character) and of shots (32).
- **Not measured, and why:** live hosting with more than 4 players or large entity counts (no windowless host and no
  benchmark program; that needs code), bandwidth on a real LAN or Wi-Fi, and everything on the phone (not connected:
  memory, sustained frame rate, heat).
