# Milestone 12 limits: scene and editor

Measured on 2026-12-18, branch `milestone-12` (`5347e9a`), with the existing Release binaries in
`build-m8-windows-msvc-release/bin`. No engine code was changed and nothing was built. Every number below was measured
on this PC unless it says "read from code" or "derived":

> **CPU** AMD Ryzen 7 5800X (8 cores, 16 threads) · **GPU** NVIDIA GeForce RTX 3080 10 GB, driver 576.28 (OpenGL 4.5)
> · 128 GiB DDR4-3600 · Windows 10 Pro 22H2. Details: `docs/evidence/m12-audit/baseline/hardware.txt`. Scratch projects
> on the NVMe SSD (`%TEMP%\m12-limits-se`, 1.1 GB, left in place), programs on the hard disk.

All rows are 5800X / 3080 (the GPU is used only by the editor runs; headless player, packaging: CPU only). Nothing was
shown or focused: the editor ran with `--hidden --config-dir <scratch>`, the player with `--headless` and no capture.
Raw logs are in `docs/evidence/m12-limits/scene-editor/`; the scripts that made them in its `tools/` (run with
`python -I`). The machine ran nothing else of ours during the runs.

Test content (`tools/gen.py`): the M12 district (`tools/district/generate_district.py`'s `district()`, called past its
own 99,000-piece check: every piece is a root entity with a cube MESH and a static box COLLIDER, plus 7 other
entities); single parent chains N deep; a project of N `.material` assets each used by one piece; and one file per
reader limit, just under and just over it.

## 1. The first thing that breaks

In order of the entity count at which it happens:

1. **The editor's editing frame passes 16.7 ms at about 1,450 entities** (1,000: 11.1 ms, 1,500: 17.4 ms, 2,000: 23.0 ms,
   3,000: 34.3 ms; about 11.7 microseconds per entity per frame). Every edit, undo and MCP call waits for a frame, so
   all editing slows with it.
2. **Editor Play passes 16.7 ms mean at about 3,000 entities** (58.7 fps, CPU frame 17.0 ms); its p99 is already over
   (21.6 ms) at 1,000.
3. **The headless 60 Hz tick passes 16.7 ms at about 6,500 entities** (derived from the audit's 5,000: 13.4 ms and
   10,000: 25.0 ms per tick).
4. **A hierarchy deeper than about 550-600 crashes the editor** (stack overflow, `0xC00000FD`), whatever the entity
   count. The headless player and the packager take a 99,993-deep chain. *Fixed since (fix F1,
   `../fixes/F1/runs.txt`): the Hierarchy drew itself recursively; it and every walk a deep chain reaches now go
   without recursion and without entities-times-depth work; the editor opens and plays 99,993 deep.*
5. **Entering and leaving Play stalls for minutes on big scenes**: the first frame after Play (and after Stop) took
   6.2 s at 20,000 entities, 39 s at 50,000 and 108 s at 100,000 (render submit; Filament's command arena at 150-290 %
   of its size).
6. **The hard cap: 100,000 entities** (`Scene.hpp:283`), refused cleanly everywhere tested.

The worst correctness problem found: **the editor saves files it cannot open again.** A valid 100,000-entity scene
of 61.7 MB loads, saves as 73.3 MB (the writer uses 17 significant digits) and is then refused on open, by the
editor and by the player, with the misleading message "Malformed COLLIDER record": the reader stops at 64 MiB
(`Serialization.cpp:35`) and reports whatever record it was reading. *Fixed since (fix F3, `fixes/F3/runs.txt`):
reader and writer share a 256 MiB limit (`max_scene_file_bytes`, the player's own read limit); the 73.3 MB save opens
in the editor and the player, a scene that would save over 256 MiB is refused with nothing written, and a file over
the limit is refused as "over 256 MiB" wherever the limit falls.*

## 2. Hard limits

"Tested" results come from the headless player (`reader_limits_headless.txt`, one tick on a file just under and just
over each limit) or from MCP on a hidden editor (`mcp_*.txt`). The reader's limits apply to the editor too (same
`read_scene`).

| Limit | Value | Where (file:line) | Tested? Result |
|---|---|---|---|
| Entities in a scene | 100,000 | `Engine/Scene/include/engine/scene/Scene.hpp:283`; reader `Engine/Scene/src/Serialization.cpp:446`; validate `Engine/Scene/src/Scene.cpp:289`; create/duplicate `Engine/Commands/src/CommandBus.cpp:235,255` | Yes. 100,000 loads (player, editor, package). 100,001: refused at once, "Scene entity limit exceeded" (player exit 1; editor logs it and starts with the cube; `--package` exits 1, "the scene cannot be read"). MCP `entity_create` at 100,000: refused, same text. |
| Scene file bytes | 64 MiB (67,108,864) | `Serialization.cpp:35`, `take()` :40-44 | Yes. 63 MiB file (trailing spaces) loads, 1.5 s, 133 MiB peak; 65 MiB refused, "Trailing scene content or input limit exceeded". **Fails badly when the limit is hit inside a record**: the message names that record ("Malformed COLLIDER record"). The writer has no matching limit, so the editor saves files over 64 MiB that nothing can read (section 1). |
| Header entity count field | must parse as a number below the limit | `Serialization.cpp:442-447` | Yes. 2^64 refused ("Invalid scene header"); 100,001 refused; 100,000 in the header over a 7-entity file: refused ("Malformed entity record") after `reserve(100000)`, no harm. |
| Component records | 411 per entity (v8: 11 + 64 + 64 + 16 + 256) times entities | `Serialization.cpp:472-480` | Yes. A count of 10^15 refused at once, "Too many component records". In practice the 64 MiB file limit comes first (about 600,000 COLLIDER records). |
| Token length (numbers, keywords) | 64 characters | `Serialization.cpp:60` | Yes. 64 read, 65 refused ("Malformed entity record or input limit exceeded"). |
| Entity name | 1-256 bytes, no control characters | reader `Serialization.cpp:79`; validate `Scene.cpp:265` | Yes. 256 loads, 257 refused (reader). MCP: 256 accepted, 257 and a name with a tab refused, "Names must contain 1..256 non-control bytes". A 15 MiB name over MCP reaches the editor and is refused the same way. |
| Asset path in a ref | 1,024 bytes | `Scene.hpp:57`; `Serialization.cpp:105`; importers `Engine/Assets/src/importers.cpp:16` | Yes. 1,024 loads (the missing material is reported, the scene plays); 1,025 refused, "Malformed MESH record". |
| Colliders per entity | 64 | `Scene.hpp:141`; `Serialization.cpp:543` | Yes. 64 loads, 65 refused, "Too many COLLIDER records for one entity". |
| Material slots per mesh | 64 | `Scene.hpp:64`; `Serialization.cpp:566` | Yes. 64 loads, 65 refused, "Duplicate MATSLOT record for one entity" (wrong wording: it is the count). |
| Behaviors per entity / values per behavior | 16 / 32 | `Scene.hpp:149`; `Serialization.cpp:591-592` | Yes. 16 and 32 load; 17 refused "Duplicate BEHAVIOR record for one entity" (wrong wording), 33 refused "Malformed BEHAVIOR record". |
| Script properties / script text value | 64 / 4,096 bytes | `Scene.hpp:222`; `Serialization.cpp:166,655` | Yes. 64 and 4,096 load; 65 and 4,097 refused, "Malformed SCRIPT record". |
| Clip and bone names; ragdoll bones | 256 bytes; 256 bones | `Scene.hpp:174,192` | Read from code only. |
| Entity ids | 64-bit, sorted, below `next_id`; the last id 2^64-2 | `Scene.hpp:18`; `Scene.cpp:297`; `CommandBus.cpp:232` | Yes. A scene whose entity is 2^64-2 and `next_id` 2^64-1 loads; MCP `entity_create` on it is refused, "Requested ID is recycled or exhausted". |
| MCP integer arguments (ids) | at most 2^63-1 | `Engine/Remote/src/json_reader.cpp:381-385` (integers kept only if they fit in int64), `:34-39` (`as_integer` refuses 2^63 and over) | Yes. **Entities with ids of 2^63 or more cannot be reached over MCP**: `entity_get`/`entity_set` with id 18446744073709551614 answer "\"id\" must be an integer". *Fixed since (fix F3): ids up to 2^64 - 1 are read and written exactly (`fixes/F3/mcp_probes.txt`).* |
| Hierarchy depth | no limit in the scene (breadth-first, `Scene.cpp:310-322`); editor: about 550-600 | Editor Hierarchy draws recursively, `Engine/Editor/src/ui/HierarchyPanel.cpp:99-185` (`tree_node` calls itself at :182) | Yes. Headless player: 99,993 deep loads and ticks (2.0 s for one tick, 1,017 MiB). Package: 1,000 deep packs. **Editor: 550 works, 600 crashes** with `0xC00000FD` (stack overflow) about 0.3 s after start, no dialog, no log line. Over MCP, `scene_open` of a 600-deep scene answers OK (607 entities) and the editor dies before the next call: the load is fine, the frame after it overflows. That the recursion is the Hierarchy's is inferred, not traced (no symbols). *Fixed since (F1): the Hierarchy walks without recursion; 99,993 deep opens and plays in the editor.* |
| Undo history | 128 steps | `Engine/Commands/include/engine/commands/CommandBus.hpp:146` (default), drop at `CommandBus.cpp:155`; the editor uses the default (`EditorSession.hpp:121`) | Yes. After 130 `entity_set` calls: 128 steps, the 129th undo "There is nothing to undo". **Oldest steps are dropped silently.** |
| Commands in one transaction | 256 | `CommandBus.hpp:149`; refused at `CommandBus.cpp:212` | Yes. MCP `entity_delete` with 257 root ids: refused, "Transaction must contain 1..256 commands"; 256 work and undo as one step. The editor's own multi-moves and edits split into 256-command batches inside one undo step (`EditorSession.cpp:639,1044,1160`), so one step can hold every entity (memory per step not measured). |
| MCP message size | 16 MiB per line, both ends | `Engine/Remote/include/engine/remote/json.h:129` (and depth 64, :130); `jsonrpc.h:57`; relay `Engine/Remote/src/mcp_main.cpp:228-230`; editor `Engine/Editor/src/McpServer.cpp:83-85` | Yes. 17 MiB: the relay answers in 10 ms, "A message over 16 MiB" (id null), and keeps working. 15 MiB: passed to the editor, answered (name refused) in 0.4-2.0 s. An editor answer over 16 MiB would be skipped by the relay until its timeout (`mcp_main.cpp:179`); no tool answer came near that (largest seen: 40 KB). |
| MCP call timeout | 120 s default; 1-3,600 s | `mcp_main.cpp:57,205-211` | Yes. 0 and 3,601 refused (exit 2); 1.5 taken. With 1 s, a save at 50,000 and 100,000 entities answers "The editor did not answer within 1 s"; the relay drops the connection so a late answer is not taken for the next call (`mcp_main.cpp:171`). With the default 120 s, `game_state` in Play at 100,000 entities timed out once (below). |
| MCP page sizes | `scene_entities` 200, `assets_list` and `log_read` 500 | `Engine/Remote/src/tools.cpp:51,131,26` | Yes. 201 and 501 refused by the schema before reaching the editor (0.1 ms). |
| MCP other caps | `step` 300 ticks, `game_input` 600 ticks, `viewport_capture` 1,024 px wide, material names 64 | `tools.cpp:200,212,223`; `Engine/Editor/src/RemoteTools.cpp:1108` | Read from code only. |
| Content pack | 1,000,000 files, index 512 MiB | `Engine/Assets/include/engine/assets/content_pack.h:49`; `Engine/Assets/src/content_pack.cpp:19` | Not reached: 50,000 materials packed into one 29.9 MB pack. |
| Package | program 512 MiB, notices 4 MiB, credits 1 MiB, manifest 4 MiB | `Engine/Package/src/package.cpp:26-27` | Read from code only. |
| Asset import | source 64 MiB, 4M vertices, 16M indices, textures 16,384 px | `Engine/Assets/include/engine/assets/asset_types.h:60-63` | Read from code only (other areas). |

## 3. Soft limits

### 3.1 Editing frame (hidden editor, nothing playing; MCP `editor_status`, which answers on the next frame)

Steady-state median of 13 calls (the first 3 of 16 dropped) for 1,000-3,000 (`mcp_editing_frame.txt`); median of 10
for 20,000-100,000 (`mcp_<N>.txt`). The audit's 5,000 and 10,000 (59.2 and 121.3 ms) fit the same line.

| Entities | Editing frame ms | Peak working set (editor) | Verdict (16.7 ms) | CPU / GPU |
|---|---|---|---|---|
| 1,007 | 11.1 | 170 MiB | within | 5800X / 3080 |
| 1,507 | 17.4 | 186 MiB | over | 5800X / 3080 |
| 2,007 | 23.0 | 201 MiB | over | 5800X / 3080 |
| 3,007 | 34.3 | 240 MiB | over | 5800X / 3080 |
| 20,007 | 255 | 885 MiB | over (15x) | 5800X / 3080 |
| 50,007 | 690 | 1,685 MiB | over (41x) | 5800X / 3080 |
| 100,000 | 1,401 | 3,137 MiB | over (84x) | 5800X / 3080 |

(Peaks for 1,000-3,000 are from the `--perf-run` processes; 20,000+ from the MCP runs, which also saved and reopened.)

### 3.2 Edits, saves, loads over MCP (median ms per call, round trip, includes one editing frame)

| Entities | `entity_set` (1 step) | undo / redo | `scene_entities` page (first / last / filter scan) | `select` all | `entity_delete` 256 / its undo | `scene_save` (bytes) | `scene_open` | start to first answer | CPU / GPU |
|---|---|---|---|---|---|---|---|---|---|
| 1,007 | - | - | - | - | - | 32.5 (390,618) | 39.1 | - | 5800X / 3080 |
| 2,007 | - | - | - | - | - | 64.3 (783,499) | 77.1 | - | 5800X / 3080 |
| 3,007 | - | - | - | - | - | 95.8 (1,175,122) | 111.9 | - | 5800X / 3080 |
| 20,007 | 272 | 362 / 357 | 267 / 265 / 265 | 374 | 524 / 378 | 687 (7,888,106) | 823 | 2.1 s | 5800X / 3080 |
| 50,007 | 740 | 972 / 967 | 737 / 764 / 742 | 1,131 | 1,339 / 1,013 | 1,745 (19,768,380) | 2,074 | 8.8 s | 5800X / 3080 |
| 100,000 | 1,475 | 1,951 / 2,000 | 1,451 / 1,453 / 1,503 | 2,632 | 3,132 / 2,113 | 3,522 (39,567,800) | 4,164 | 30.4 s | 5800X / 3080 |

- Paging is not the cost: the last page costs what the first does, and a filter that scans everything costs the same
  again. The frame is the cost.
- The discovery file appears before the scene is loaded (1.4 s at 50,000, 2.5 s at 100,000); the first call then waits
  for the load (7.4 s, 27.9 s). "Start to first answer" adds both.
- Saved files are 395 bytes per entity at 100,000 (the generator's 280): 64 MiB holds about 170,000 district pieces,
  so the entity cap comes first for this content; with 256-byte names it is about 91,500 (section 1).
- Undo depth costs little memory for small steps: 130 single-entity edits at 20,000 entities left the working set
  where it was (759 to 747 MiB).

### 3.3 Editor Play (`--perf-run`, hidden; viewport 1221x742, not 1080p; vsync on, so 60 fps is a cap)

| Entities | Play fps mean | frame ms mean / p99 | CPU frame ms | GPU frame ms (Filament) | physics ms / tick | Startup ms | Peak working set | Verdict | CPU / GPU |
|---|---|---|---|---|---|---|---|---|---|
| 1,001 objects | 60.0 | 16.66 / 21.59 | 13.44 | 15.54 | 0.48 | 288 | 170 MiB | within (mean) | 5800X / 3080 |
| 1,501 | 60.1 | 16.63 / 25.29 | 14.91 | 16.12 | 0.72 | 294 | 186 MiB | within (mean) | 5800X / 3080 |
| 2,001 | 60.0 | 16.67 / 24.51 | 15.85 | 15.08 | 0.96 | 309 | 201 MiB | within (mean) | 5800X / 3080 |
| 3,001 | 58.7 | 17.03 / 26.08 | 17.00 | 7.37 | 1.53 | 363 | 240 MiB | over | 5800X / 3080 |
| 20,001 | 5.1 | 195.3 / 209.4 | 195.3 | 17.8 | 11.84 | 2,122 | 790 MiB | over; 355 of 1,200 ticks | 5800X / 3080 |
| 50,001 | 0 counted | first Play frame: render submit 38,286 ms | - | 26.9 | 30.4 | 8,796 | 1,572 MiB | broken: 1 frame and 5 ticks in 20 s | 5800X / 3080 |
| 99,994 | 0 counted | first Play frame: render submit 107,095 ms | - | 28.5 | 64.0 | 30,501 | 3,013 MiB | broken: 1 frame and 5 ticks in 20 s | 5800X / 3080 |

Whole runs took 54.8 s (20,000), 137.1 s (50,000) and 309.3 s (100,000) for a 20 s Play: the 120 editing frames
before Play took about 0.75 s each at 50,000 and 1.4 s at 100,000 (derived from the wall times; they match the MCP
editing frames). Filament printed "HandleAllocator arena is full" and "RenderPass arena is full" at 50,000 and 100,000,
and "Command Arena ... High watermark" at 150-163 % (50,000) and 225-290 % (100,000) of the arena
(`editor_perf_d*.console.txt`).

Play and Stop over MCP (`mcp_play_*.txt`): the call answers at once and the next call waits for the first frame.

| Entities | `play` | next call after `play` | `game_state` in Play | `stop` | next call after `stop` | CPU / GPU |
|---|---|---|---|---|---|---|
| 20,007 | 624 ms | 6,242 ms | 263-323 ms | 226 ms | 6,514 ms | 5800X / 3080 |
| 50,007 | 1,629 ms | 39,133 ms | 699-807 ms | 562 ms | 38,897 ms | 5800X / 3080 |
| 100,000 | 3,291 ms | 108,234 ms | **no answer within 120 s** (one try) | 842 ms | 97,545 ms | 5800X / 3080 |

The Play/Stop stall grows faster than the scene (x6.3 from 20,000 to 50,000, x2.8 from 50,000 to 100,000). The 100,000
`game_state` timeout was seen once and its cause was not isolated (the call before it answered in 1.0 s).

### 3.4 Headless player (wall time per process; 600-tick runs hold MoveForward and Sprint)

| Entities | 1 tick ms | 60 ticks ms | 600 ticks ms | per tick ms (600-1)/599 | Peak working set | State JSON bytes | Verdict (16.7 ms) | CPU / GPU |
|---|---|---|---|---|---|---|---|---|
| 20,007 | 865 | 3,681 | 29,671 | 48.1 | 237 MiB | 4,067,976 | over (2.9x) | 5800X / none |
| 50,007 | 2,107 | 9,239 | 74,723 | 121.2 | 557 MiB | 10,189,458 | over (7.3x) | 5800X / none |
| 100,000 | 4,017 | 18,784 | 147,389 | 239.4 | 1,154 MiB | 20,388,945 | over (14x) | 5800X / none |
| 100,001 | 106, exit 1 | - | - | - | 60 MiB | - | refused, "Scene entity limit exceeded" | 5800X / none |

Medians of 2 runs for 20,000 and 50,000, one run for 100,000. Linear: about 2.4 microseconds per entity per tick and
11.6 KiB of working set per entity. The audit's 1,000 / 5,000 / 10,000 per-tick figures (2.0 / 13.4 / 25.0 ms) agree.

Deep chains (`chain_headless.txt`; cube meshes, no colliders): 100 deep 106 ms, 1,000 deep 155 ms, 10,000 deep 308 ms
(1 tick), 99,993 deep 2,031 ms for 1 tick and 10,567 ms for 60 (145 ms a tick), 1,017 MiB. No depth limit was found
outside the editor.

### 3.5 Asset counts and packaging

Projects of N `.material` assets (each with a `.meta`), each used by one of N district pieces, so the package cooks
all of them. Second runs (`assets_and_package_*second_run.txt`); the first run after writing the files was much
slower for the player reading the project folder (4.2 s, 36.3 s and 187.0 s), likely the antivirus reading new files
for the first time (not verified).

| Assets (= pieces) | Headless 1 tick from the folder | Headless 1 tick from the `.pak` | `--package` ms (peak) | `.pak` bytes | Editor start to first answer | Editing frame | `assets_list` 500 (first / last page / filter scan) | Editor peak | CPU / GPU |
|---|---|---|---|---|---|---|---|---|---|
| 1,000 | 459 ms, 21 MiB | 206 ms | 614 (17 MiB) | 592,928 | 584 ms | 12 ms | 13 / 2 / 12 ms | 161 MiB | 5800X / 3080 |
| 10,000 | 3,347 ms, 125 MiB | 1,220 ms | 4,462 (47 MiB) | 5,953,829 | 3,836 ms | 140 ms | 159 / 58 / 138 ms | 450 MiB | 5800X / 3080 |
| 50,000 | 16,846 ms, 591 MiB | 5,780 ms | 21,757 (199 MiB) | 29,934,940 | 23,819 ms | 808 ms | 835 / 370 / 829 ms | 1,506 MiB | 5800X / 3080 |

Packaging big scenes (`package_district.txt`): 20,000 entities 511 ms, 100,000 entities 1,828 ms (226 MiB peak, a
28.0 MB pack), the 61.7 MB long-name scene 2,788 ms (367 MiB). Each pack plays headless in the same time as its
project folder. A 100,001-entity project is refused in 257 ms (exit 1). No hard limit of the asset database or the
pack was reached; the soft limit is load time, about 0.33 ms per asset from a folder and 0.12 ms from a pack
(derived), and the editor's frame, which grows with the pieces, not the assets.

## 4. How things fail

- **Refused cleanly** (a message, exit 1 or an MCP error, nothing changed): every reader limit, the 100,000-entity
  cap in the player, the editor and the packager, id exhaustion, 257-command transactions, 201/501 page sizes,
  over-16-MiB MCP messages, bad `--call-timeout` values.
- **Misleading message**: the 64 MiB limit reached inside a record names that record ("Malformed COLLIDER record");
  65 material slots and 17 behaviors say "Duplicate ... record". Fixed since (F3).
- **Silent**: undo history drops its oldest step after 128; the editor's `--perf-log` into a folder that does not
  exist writes nothing and still exits 0 (seen once by mistake: a relative path from the `bin` folder; fixed since,
  F3: exit 1, and the message names the option).
- **Crash**: the editor at a hierarchy 600 deep (stack overflow, no message, unsaved work lost). Fixed since (F1).
- **Writes what it cannot read**: scene save over 64 MiB. Fixed since (F3).
- **Unreachable**: entities with ids of 2^63 or more over MCP. Fixed since (F3).
- **Stalls**: Play/Stop at 50,000+ entities (39-108 s with no frame); MCP calls wait for those frames, and a 1 s
  `--call-timeout` fails every call at 50,000.

## 5. Not measured, and why

- Memory of one undo step holding a whole-scene move (the editor's multi-select drag): no MCP tool moves many
  entities in one step, and no build was allowed.
- Which code overflows the stack on a deep hierarchy: no symbols, no debugger run; inferred from where the editor died.
- The 100,000-entity `game_state` timeout: one try, cause not isolated.
- 1080p and the windowed player: would show a window (as in the audit).
- Single runs for the 100,000-entity headless timings and every editor `--perf-run`; 2 runs for the 20,000 and 50,000
  headless timings; the spread is in the logs.

## 6. Files

- `scene-editor/reader_limits_headless.txt`: every reader limit, under and over.
- `scene-editor/chain_headless.txt`, `scene-editor/chain_editor.txt`: hierarchy depth.
- `scene-editor/headless_district_{20000,50000,100000}.txt`: headless timings, and the 100,001 refusal.
- `scene-editor/editor_perf_d{1000,1500,2000,3000,20000,50000,100000}.txt` and `.console.txt`: the editor's perf logs
  and Filament's messages.
- `scene-editor/mcp_{20000,50000,100000}.txt`, `mcp_quick_{1000,2000,3000}.txt`, `mcp_editing_frame.txt`,
  `mcp_play_{20000,50000,100000}.txt`, `mcp_probes.txt`, `mcp_call_timeout_args.txt`: MCP timings and limit probes.
- `scene-editor/mcp_save_over_64mib.txt`, `save_over_64mib_headless.txt`: the save that cannot be reopened.
- `scene-editor/assets_and_package_*.txt`, `package_district.txt`: assets and packaging.
- `scene-editor/tools/`: `gen.py` (content), `measure.py` (wall time and peak working set through
  `K32GetProcessMemoryInfo`), `run_reader_limits.py`, `run_headless.py`, `run_editor_perf.py`, `mcp_limits.py`,
  `mcp_probe.py`, `assets_test.py`.
