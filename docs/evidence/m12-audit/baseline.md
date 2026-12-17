# Milestone 12 audit: the baseline

Measured on 2026-12-17, on branch `milestone-12` (milestone-11's tip, `7469abc`), with the existing Release binaries in
`build-m8-windows-msvc-release/bin`. No engine code was changed and nothing was built. Every number below was measured
on this PC:

> **CPU** AMD Ryzen 7 5800X (8 cores, 16 threads) · **GPU** NVIDIA GeForce RTX 3080 10 GB, driver 576.28 (OpenGL 4.5,
> as Filament reports it) · 128 GiB DDR4-3600 · Windows 10 Pro 22H2 (19045) · scene files on an NVMe SSD, programs on a
> hard disk.

Details in `baseline/hardware.txt`. **Phone:** `adb devices -l` listed no device, so nothing was measured on the phone.

Raw logs are in `docs/evidence/m12-audit/baseline/`; the scripts that made them are there too (`editor_perf.ps1`,
`headless_times.ps1`, `mcp_times.py`).

## 1. The generator

`tools/district/generate_district.py` (new; run with `python -I`):

```
python -I tools/district/generate_district.py --pieces 20000 --seed 1 --out <project folder> [--kinds 200]
```

- Writes a whole project: `Game.project` (`start_scene "district.scene"`, `window 1920 1080`, `vsync 0`), `district.scene`
  (version 8, LF) and an empty `Assets/`. Nothing else, nothing outside `--out`.
- A 300 m x 300 m district centred on the origin, Y up, metres: 6 x 6 blocks of 38 m with 12 m streets. Pieces are
  root entities with a built-in `cube` MESH (scaled to size, one colour per kind) and a static box COLLIDER (no BODY,
  half extents 0.5 scaled by the entity). 200 kinds by default, each a category (building 4-16 m wide and 6-45 m tall,
  wall, pavement clutter 0.3-2.6 m, kerbside "car" boxes) with a size range and a colour. At 20,000 pieces: 4,136
  buildings, 10,107 clutter, 3,840 street pieces, 1,917 walls, all 200 kinds used. The middle 6 m of every street is
  meant to be kept clear, but kerbside "cars" reach into it: 1,203 of them (1,012 on inner streets) cut into the lane
  by up to 0.84 m, leaving at least about 4.3 m clear (correction from `plan_factcheck.md` 2; cause at
  `generate_district.py:121-123, 84-86`).
- 7 entities besides the pieces: Game Rules (`game_mode`, time limit 3600 s), a procedural Environment, a Sun
  (directional, shadows on), a 320 m ground slab with a box collider, a Player (kinematic capsule, `player` behavior:
  the Milestone 11 character mover) at the crossing (0, 1, 50) with its Camera (68 degrees, 0.1-600 m), and an empty
  "District" marker. So `--pieces 20000` gives 20,007 entities and 40,009 component records.
- Deterministic: the same `--pieces`, `--seed`, `--kinds` give the same bytes (`cmp` of two 1,000-piece runs: equal).
- Every number it writes is one the engine's reader takes; quaternions are written in full, since the reader wants unit
  length within 1e-6 (`Engine/Scene/src/Scene.cpp:257`).
- What it does not represent: there is no art, so all pieces draw the same built-in cube and its 200 "kinds" differ
  only by size and colour (the brief's 200 meshes are not exercised); there is no horde.

**It loads.** `engine_player.exe --headless <district_N> --ticks 600 --input walk.txt` (`tick 1-600: hold MoveForward
Sprint`) exits 0 at all four sizes with no stderr output. The state's phase is `playing`, the player is grounded, and it
sprinted from z = 50 to z = -33.55 down the clear street, the same at 1,000 and 20,000 pieces. Two 120-tick runs of the
5,000-piece district with `--state-every 30` gave identical files (SHA-256 `387C11B4...BB4D9`). The editor loaded all
four in `--hidden` runs.

## 2. How it was measured

- **Editor `--perf-run`** (`Engine/Editor/src/Main.cpp:380-390`): `engine_editor.exe --hidden --config-dir <scratch>
  --scene <district.scene> --perf-log <file> --perf-run 20`. After 120 drawn frames it starts Play (the game and the
  player's camera) and logs 20 s of Play, nobody at the controls, then quits. `--hidden` creates the window with
  `GLFW_VISIBLE`, `GLFW_FOCUSED` and `GLFW_FOCUS_ON_SHOW` off and never calls `glfwShowWindow` (`Main.cpp:46-66`);
  nothing was shown or focused. The log is `PerformanceLog::write` (`Engine/Player/src/run_logs.cpp:112-152`) plus the
  window and viewport sizes (`Main.cpp:548-558`).
- **Resolution: not 1080p.** The hidden editor window is 1440x900 times the monitor's content scale (`Main.cpp:57-63`):
  2160x1350 here, and the scene's viewport inside it was **1221x742** framebuffer pixels (0.91 MP; 1080p is 2.07 MP).
  There is no switch to size it. The player draws at its `Game.project` window size, but a non-headless player shows
  its window (`Engine/Player/src/main.cpp:528`, `glfwShowWindow`), so it was **not run**. The headless `--capture`
  window is hidden but fixed at 1024x576 and times nothing (`main.cpp:305`).
- **Vsync:** the editor never sets the swap interval and keeps the driver's own (`Engine/Renderer/src/desktop/WglPlatform.hpp:3`);
  at 1,000 pieces Play ran at exactly 60.0 fps, so that number is a cap, not headroom.
- **Headless player:** `engine_player.exe --headless <project> --ticks T --state <file>` (plus the walking input for T > 1),
  timed from outside (process start to exit, `System.Diagnostics.Process`), three runs each at T = 1, 60, 600. It has no
  timer of its own. Each headless tick also builds the render frame (`game.frame(...)`, `Engine/Player/src/headless.cpp:249`),
  so its tick cost includes the frame extract.
- **Edit, save, load:** the hidden editor with `--mcp --mcp-dir <scratch>`, driven by `engine_mcp.exe --discovery-dir
  <scratch>` over stdio from `mcp_times.py`, timing each `tools/call` round trip. Calls run between frames on the main
  thread (`docs/MCP.md`, "Safety"), so each round trip is about one editor frame plus the call's own work. The editor
  was killed at the end (no `File.Quit` through MCP).
- **A live drag step:** the only existing harness is `editor_ux_tests` `live_drag_cost_on_ten_thousand_entities`
  (`Tests/Editor/editor_ux_tests.cpp:843-865`): 10,000 entities with a bare MeshComponent, 20 `update_drag` steps each
  followed by `dirty()`. It is fixed at 10,000 and cannot be run at other sizes without a build.

## 3. Results

All on Ryzen 7 5800X + RTX 3080 (driver 576.28), Release, `build-m8-windows-msvc-release`.

### Editor Play (`--perf-run 20`, hidden, viewport 1221x742)

| Pieces (entities) | fps mean | frame ms mean / p99 | CPU frame ms mean | GPU frame ms mean (Filament) | update ms | UI + snapshot ms | render submit ms | physics step ms / tick | gameplay ms / tick | ticks in 20 s (1,200 due) | startup ms | CPU / GPU |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 1,000 (1,007) | 60.0 (vsync cap) | 16.65 / 23.19 | 13.76 | 15.28 | 0.23 | 3.90 | 1.09 | 0.48 | 0.17 | 1,201 | 271 | 5800X / 3080 |
| 5,000 (5,007) | 28.5 | 35.07 / 47.94 | 35.04 | 7.98 | 7.67 | 22.40 | 5.86 | 2.87 | 0.74 | 1,182 | 502 | 5800X / 3080 |
| 10,000 (10,007) | 10.5 | 95.66 / 114.83 | 95.62 | 16.07 | 36.15 | 48.96 | 18.77 | 5.79 | 1.44 | 965 | 912 | 5800X / 3080 |
| 20,000 (20,007) | 5.2 | 192.15 / 203.07 | 192.13 | 19.29 | 74.08 | 97.76 | 103.45 | 11.76 | 3.06 | 365 | 2,149 | 5800X / 3080 |

`update` is the update per loop (ticks and the rest), `UI + snapshot` the ImGui frame and the render snapshot,
`render submit` the `renderer.render` call; `CPU frame` is all loops since the previous drawn frame.
Correction (from `plan_factcheck.md` 1): fps, frame and CPU frame skip the first 11 drawn frames after Play
(`Engine/Player/src/run_logs.cpp:89`), but the update, UI + snapshot and render submit means are totals over all loops
or frames (`run_logs.cpp:84-85`), so at 10,000 and 20,000 they include the Play-start stall and do not add up to the CPU
frame. That stall is about 8.2 s at 20,000 (the first counted frame ends at 8.37 s of the 20.1 s run), about 2.6 s at
10,000 and 0.9 s at 5,000 (derived from the logs). The 20,000 row's 103.45 ms render submit is not a per-frame cost
(the slowest counted frame's render was 20.95 ms), and its 365 ticks include about 8 s of Play start. Every run ended in
phase `playing`; bodies = pieces + 2, Filament objects = primitives = material instances = pieces + 1 (one material
instance per mesh). At 10,000 and 20,000 pieces Filament printed `HandleAllocator arena is full, using slower system heap.
Please increase ... FILAMENT_OPENGL_HANDLE_ARENA_SIZE_IN_MB`; at 20,000 it also printed `Command Arena arena: High
watermark 1814592 bytes (86%)` 69 times (`baseline/editor_perf_console.txt`).

### Headless player (wall time per process, median of 3)

| Pieces | 1 tick ms | 60 ticks ms | 600 ticks ms | per tick ms, (600 - 1) / 599 | per tick ms, (60 - 1) / 59 | state JSON bytes | CPU / GPU |
|---|---|---|---|---|---|---|---|
| 1,000 | 107 | 230 | 1,329 | 2.04 | 2.08 | 202,234 | 5800X / (none) |
| 5,000 | 280 | 1,090 | 8,326 | 13.43 | 13.73 | 1,012,042 | 5800X / (none) |
| 10,000 | 557 | 2,192 | 15,552 | 25.03 | 27.70 | 2,022,970 | 5800X / (none) |
| 20,000 | 882 | 3,829 | 31,444 | 51.02 | 49.92 | 4,067,976 | 5800X / (none) |

The 1-tick run is process start, project open, scene read, physics build, one tick and one 4 MB state write: an upper
bound on load. A 60 Hz game has 16.7 ms a tick; the headless tick is over it from about 5,000 pieces.

### Editing, saving and loading (MCP round trips on the hidden editor, median)

| Pieces | editor_status (one editing frame) ms | entity_set (1 undo step) ms | undo ms | scene_entities page ms | scene_save ms | scene_open ms | editor start to MCP up ms | CPU / GPU |
|---|---|---|---|---|---|---|---|---|
| 1,000 | 11.7 | 12.2 | 15.9 | 12.1 | 33.2 | 36.5 | 278 | 5800X / 3080 |
| 5,000 | 59.2 | 63.1 | 83.5 | 66.9 | 163.1 | 186.5 | 355 | 5800X / 3080 |
| 10,000 | 121.3 | 130.6 | 169.0 | 131.2 | 328.9 | 381.4 | 452 | 5800X / 3080 |
| 20,000 | 263.4 | 274.5 | 366.4 | 275.1 | 691.9 | 810.9 | 702 | 5800X / 3080 |

Subtracting one editing frame (the `editor_status` median) gives an estimate of each call's own work (reasoned, not
measured directly): save 22 / 104 / 208 / 429 ms, open (read, physics, undo step) 25 / 127 / 260 / 548 ms, undo 4 / 24 /
48 / 103 ms, `entity_set` 0.5 / 4 / 9 / 11 ms (noisy: within the frame-to-frame spread).

**The editing frame itself is the problem:** with nothing playing, the editor drew one frame in about 12 ms at 1,000
pieces, 59 ms at 5,000, 121 ms at 10,000 and 263 ms at 20,000 (about 13 microseconds per entity per frame). A gizmo
drag cannot step faster than a frame, so at 20,000 pieces one live step is at least about 260 ms today, against the
brief's 4 ms. Which part of the frame grows (the Hierarchy drawing every row, the render snapshot, the dirty check,
the frame extract) is not split out by any existing log; the Play numbers above suggest the UI + snapshot part and the
render submit grow fastest.

**The existing drag harness** (`live_drag_10000.txt`): one live drag step plus `dirty()` at 10,000 entities took 3.50,
3.46 and 3.52 ms in three runs. `docs/EDITOR_UX_PLAN.md:325` records about 32 ms for this test; the same binary
measures about a ninth of that today. Its entities carry only a MeshComponent (no collider, short names), so it
costs less than the district's pieces would; it does not include drawing a frame.

### Scene files

| Pieces | generated `district.scene` bytes | saved by the engine bytes | saved bytes per entity | CPU / GPU |
|---|---|---|---|---|
| 1,000 | 273,621 | 390,589 | 388 | 5800X / 3080 |
| 5,000 | 1,380,605 | 1,960,176 | 391 | 5800X / 3080 |
| 10,000 | 2,763,521 | 3,920,902 | 392 | 5800X / 3080 |
| 20,000 | 5,572,061 | 7,888,106 | 394 | 5800X / 3080 |

The engine writes doubles with 17 significant digits (`Engine/Scene/src/Serialization.cpp:303-304`), so its file is
about 40 % larger than the generator's. The reader refuses files over 64 MiB (`Serialization.cpp:35`) and scenes over
100,000 entities (`Engine/Scene/include/engine/scene/Scene.hpp:283`); at about 394 bytes a piece, 64 MiB is about
170,000 pieces, so the entity limit is the first one hit.

## 4. What this says (reasoned from the numbers above)

- Everything measured grows about linearly with entity count, and the 20,000-piece target misses by a wide margin
  today: Play at 5.2 fps against 60, editing at about 4 frames a second, a headless tick of 51 ms against 16.7 ms.
- The GPU is not the limit at these sizes: Filament's GPU frame time stayed at 8-19 ms while the CPU frame went to 192 ms.
- Static bodies are not free: the physics step per tick rose from 0.48 ms to 11.76 ms with nothing moving but the
  player, about 0.58 microseconds per static body per tick. Its cause was not looked for here (the physics topic of the
  audit should).
- At 20,000 pieces the game cannot keep its 60 Hz ticks in the editor (365 ticks in 20 s instead of 1,200).
- Filament itself warns at 10,000 renderables or more (handle arena full, command arena at 86 %): one renderable per
  piece does not scale to the target without instancing or larger arenas.

## 5. Not measured, and why

- **1080p:** not available hidden. The editor's viewport was 1221x742; the windowed player, which honours
  `window 1920 1080`, shows a window and was not run.
- **The phone:** not connected (`adb devices` empty).
- **200 different meshes and 500 horde agents:** the placeholder has neither (all pieces are the built-in cube; no horde
  in the scene).
- **One live gizmo step at 1,000 / 5,000 / 20,000:** no existing harness does it at those sizes without a build; only
  the 10,000-entity test ran. The MCP numbers bound it from below by the editing frame.
- **The windowed player's `--perf-run`:** would show a window; not run.
- Single runs of each editor perf size (20 s each); headless and MCP figures are medians of 3 to 15 runs. Another
  agent may have been using the machine; the spread is in the raw logs.
