# Milestone 12 limits: hordes, scripting and animation graphs

Measured on 2026-12-18, branch `milestone-12` (`5347e9a`), with the existing Release binaries in
`build-m8-windows-msvc-release/bin`. No engine code was changed and nothing was built. Every number was measured on
this PC unless it says "code" (read from source at file:line) or "derived" (worked out from measured numbers):

> **CPU** AMD Ryzen 7 5800X (8 cores, 16 threads) · **GPU** NVIDIA GeForce RTX 3080 10 GB, driver 576.28 (OpenGL 4.5)
> · 128 GiB DDR4-3600 · Windows 10 Pro 22H2 (`docs/evidence/m12-audit/baseline/hardware.txt`). Scratch projects on the
> NVMe SSD (`%TEMP%\m12-limits-hs`, left in place), programs on the hard disk.

Every row below is 5800X / 3080. The headless player (`engine_player.exe --headless`) uses only the CPU, on one thread
for the game. The editor runs (`engine_editor.exe --hidden --config-dir <scratch> --scene ... --perf-log ...
--perf-run 10`) draw on the 3080 in a window that is never shown or focused. The `--capture` runs draw one frame in a
hidden window. Nothing else of ours ran during the timings.

How it was measured (scripts in `horde-scripting/tools/`, run with `python -I`):
- `gen.py` writes one project per case: hordes (a floor, random box walls, a player with health 1e12 so the round never
  ends, `horde_spawner` entities with the shooter's Mannequin and rate 1e6, so every agent appears on the first playing
  tick, anywhere on the floor), N scripted cubes, sandbox probes, engine API probes, N Mannequins with an animation
  graph or a plain clip, clip-event counters and animation graphs just over each reader limit.
- `run.py headless` (copied from render-physics) runs each project for 1 tick and for T ticks; per-tick cost =
  (wall(T) - wall(1)) / (T - 1), so loading and the state JSON cancel out. Wall time is polled every 50 ms, so small
  per-tick numbers are good to about ±0.1 ms (over 600 ticks) or ±0.4 ms (over 120). `run.py editor` collects the
  editor's perf log. `measure.py` kills a run past 10 minutes or 16 GiB and records the peak working set.
- `sandbox.py` plays the sandbox probes and reads the script errors and the instances' properties from the state JSON.
- The editor's `gpu_frame_ms` includes the vsync wait (14-16 ms even when idle, `m12-audit/renderer.md`), so a GPU cost
  shows only once a frame passes 16.7 ms.

Raw logs in `horde-scripting/`: `headless_*.txt`, `editor/` (perf log and console per run), `sandbox.txt`,
`hordewrap.txt`, `badgraph.txt`, `clipevents.txt`, `capture_horde.txt`, `captures/`.

## 1. The first thing that breaks

In order of how soon each one hits:

1. **The script sandbox does not stop time spent inside Lua's C library.** The 10 million instruction limit counts Lua
   instructions only. `string.find(s, ".-.-b")` is one instruction. On a 1,000-character string the call took 0.71 s,
   on 2,000 it took 6.0 s and on 4,000 it took 48.6 s: 8x for every doubling, never stopped, no error. At 20,000
   characters the run was still in the first tick when the 600 s limit killed it. The call runs again every tick, so
   the game hangs. A script can do this without meaning to, with an unlucky pattern on a long string.
2. **There is no budget per tick, only per call.** Sixteen instances that each run just under the 10 M instruction limit
   (4.9 M loop steps) cost 595 ms every tick, forever, with no error. Four of them cost 145 ms and one costs 36 ms.
3. **`engine.spawn` and `engine.find` are slow.**
   - `engine.spawn` costs about 5-20 ms per call: 6 ms each at 10 a tick in a 1,000-entity scene, and 20 ms each at
     100 a tick as the scene grew to about 7,000 entities. A script that spawns 2 copies a tick in a 1,000-entity
     scene uses the whole 16.7 ms.
   - `engine.find` copies the whole scene snapshot on every call (`script_world.cpp:267`). That is 0.34 ms a call with
     1,000 entities and 3.4 ms with 10,000, the same for a name near the start. Five calls a tick in a 10,000-entity
     scene use the whole budget.
4. **A horde's cost follows the level's area, not its agents.** The flow field covers the whole level at 0.5 m cells and
   is rebuilt every 0.2 s. The spatial hash covers the whole level at 1 m cells and is rebuilt every step. With 1,000
   agents the headless tick passes 16.7 ms at about **700 m square** (derived: 500 m takes 7.2 ms, 1,000 m takes 30 ms,
   2,000 m takes 152 ms). The level is the box around **every** non-dynamic box collider, so one stray 0.2 m box 4 km
   away makes a 60 m arena take 0.7 s a tick and 8.3 s to load. At 10 km the load takes 64 s and 2.7 GB.
5. **The horde's crowd drawing hits the GPU at 2,000 to 2,500 agents** in the hidden editor. At 2,000 agents the editor
   runs at 60 fps with a CPU frame of 8.8 ms. At 2,500 it runs at 40 fps with a CPU frame of 13.7 ms and a GPU frame of
   23.0 ms. At 4,096 (the most there can be) it runs at 37 fps. The simulation itself is cheap: 4,096 agents cost 2.2 to
   4.5 ms a tick headless.
6. **Script instances that tick:** each instance of the shooter's `Mover` costs 3.1 to 4.5 µs a tick.
   - Headless, the tick passes 16.7 ms at about **3,500 movers**. Editor Play passes it at about **1,000**: 60 fps
     with a 99th-percentile frame of 31 ms. At 4,000 the editor runs at 10.8 fps and in slow motion (527 ticks in 10 s).
7. **Animators with graphs:** about 11.5 µs each per tick headless (a 3-clip synced blend space), against 8.4 µs for a
   plain clip.
   - Headless, the tick passes 16.7 ms at about **1,500 graph animators** (2,100 with plain clips). In the editor that
     happens at about **500**: 500 run at 60 fps with a CPU frame of 16.2 ms, and 1,000 run at 28.6 fps.
8. **Silent caps and one wrap**, none of which reports anything:
   - Hordes stop at 4,096 agents.
   - A spawner's `max_alive` above 4,096 is clamped.
   - Clip events past 1,024 in one update are dropped. 1,100 animators in step delivered 2,048 events, not 2,200.
   - **Spawner 257 and later share the model and points of spawner (index mod 256).** With 257 spawners, the kills of
     spawner 256 scored spawner 0's 7 points instead of its own 1,000.

## 2. Hard limits

"Tested" says what happened when the limit was passed. The source of each value is in the second column.

### Hordes

| Limit | Value | Where | Tested? Result |
|---|---|---|---|
| Agents in one horde (all spawners together) | 4,096 | `Settings::max_agents`, `horde.h:88`; never changed by the game (`game.cpp:894-896`); `spawn` refuses past it, `horde.cpp:238` | **Yes**. One spawner with `max_alive 8192`: 4,096 alive. Two spawners of 4,096: 4,096. Sixteen spawners: 4,096. `engine.horde.spawn(spawner, 10000)` returned 4,096. Clean, but **silent**: no issue and no message (`headless_horde_caps.txt`) |
| A spawner's `max_alive` | clamped to 0..4,096 | `game.cpp:914` | **Yes**. 8,192 is clamped with no message |
| A spawner's `variations` | clamped to 1..16 | `game.cpp:903` | Code only |
| Spawners | 256 different looks; `look` is a `uint8_t` | `horde.h:42`, `game.cpp:902`; used as the spawner index for points (`game.cpp:288`) and for drawing (`horde_parts.cpp:180`, `:196`) | **Yes, wraps.** With 257 and 300 spawners, kills of spawner 256 (1,000 points) scored 7 each, spawner 0's points: score 70 instead of 5,035 (`hordewrap.txt`). Its agents are also drawn with spawner 0's model (code). No message. *Fixed since (fix F3): 32 bits; 257 and 300 spawners score 5,035 (`fixes/F3/hordewrap.txt`)* |
| Flow-field grid | no cap. Cells = (level / 0.5 m)²; 5 bytes per cell (`blocked_` + `distance_`), plus a 1 m hash of 4 bytes per m² reallocated every step | `horde.cpp:63-87`, `:455`; cell size `horde.h:83` | **Yes, no limit.** Cost and memory grow with area (section 3). A stray box 10 km out: 64 s to load, 2.7 GB (`headless_horde_stray.txt`) |
| Grid index | `int` products `r * columns_` overflow past 2³¹ cells (about 23 km square) | `horde.cpp:160`, `:166`, `:171` | Code only. Not run: it would need more than 12 GB and more than 10 minutes. Expected: out-of-range reads in `rebuild_flow` |
| Level bounds | the box around every box collider with no dynamic body, plus 1 m; 60 m x 60 m if there is none | `game.cpp:878-897` | **Yes.** One far collider widens the whole level (section 3) |
| Spawn point inside a wall | searched on rings up to 8 m, else the agent is refused | `horde.cpp:240-254` | Code only |
| Skinned agents | the nearest 48 are skinned; the rest are drawn as vertex-animated crowds. A fixed option, not settable from a project | `horde_parts.h:48`, `horde_parts.cpp:163-176` | **Yes**: `skinned_objects_peak 48` from 100 to 4,096 agents |
| Instances in one crowd | 4,096; a larger crowd is refused by the snapshot | `RenderSnapshot.hpp:86`, `RenderSnapshot.cpp:148-151` | Not reachable: a horde has at most 4,096 agents |

### Scripting

| Limit | Value | Where | Tested? Result |
|---|---|---|---|
| Instructions per call | 10,000,000, checked every 1,000 instructions | `script_runtime.h:35`, `script_runtime.cpp:59`, `:671-679` | **Yes.** `while true do end` stops in about 40-50 ms with "took too long: more than 10000000 instructions in one call"; that instance stops, and the other instances go on. Catching the error in `pcall` does not help (`pass_on` in the sandbox setup, `script_runtime.cpp:116-123`): also stopped. 5.1 M loop steps are stopped and 4.9 M are not (`sandbox.txt`) |
| Instructions per tick (all instances) | **none** | — | **Yes, missing.** 16 instances under the per-call limit: 595 ms a tick, no error |
| Time in C library functions | **not counted** | the count hook only sees Lua instructions | **Yes, a hang.** `string.find` with `.-.-b`: 0.71 s at 1,000 characters, 6.0 s at 2,000, 48.6 s at 4,000, killed at 600 s at 20,000. No error |
| Memory, all scripts of a game together | 256 MB, one shared pool | `script_runtime.h:33`, allocator `script_runtime.cpp:85-99`, message `:752-754` | **Yes.** `string.rep("x", 3e8)` and `2e8` were both refused cleanly ("ran out of memory: the scripts of a game may use at most 256 MB"). The 200 MB string fails too, because `string.rep`'s buffer grows past the final size (peak working set 201 MiB). A script that keeps 8 MB a tick failed on tick 21, after holding 160 MB. Three other instances that allocate every tick ran on (60 of 60 ticks), but what the failed script stored stays held: its table is referenced by the script itself (reasoned). The pool is shared, so a leak in one script takes memory from all of them |
| Lua stack (recursion) | Lua's own `LUAI_MAXSTACK` (1,000,000 slots) | Lua 5.4 | **Yes.** Unbounded recursion gives "stack overflow" with a 0.4-0.5 s hitch and a 79 MiB peak; the instance stops |
| C stack (recursion through metamethods) | Lua's own `LUAI_MAXCCALLS` (200) | Lua 5.4 | **Yes.** An `__index` function that recurses gives "C stack overflow" at once; the instance stops |
| Script file | 1 MiB | `script_types.h:98`, `script_loader.cpp:20`, `script_runtime.cpp:779` | Code only |
| Properties per script; text property | 64; 4,096 bytes | `script_types.h:57-58`, `Scene.hpp:222`, `Serialization.cpp:655` | Code only |
| Script instances | one SCRIPT per entity, so at most the 100,000 entities a scene may have | `Serialization.cpp` (`duplicate = c.script.has_value()`), `Scene.hpp:283` | Tested up to 16,000 instances (section 3). 100,000 not reached: the soft limit comes long before |
| Moves a script makes, per command-bus transaction | 256; more are split into batches | `CommandBus.hpp:149`, `script_world.cpp:214-215` | Code only |
| Timers | **no timer API exists**; scripts count `dt` themselves (`docs/SCRIPTING.md`, "The engine") | — | Nothing to test |
| Clip events per animation update | 1,024; the oldest beyond that are dropped | `animation.cpp:38`, `:1063-1065` | **Yes, silent drop.** In-step Walk_Loop footsteps: 1,000 animators delivered 2,000 events (all of them); 1,100 delivered 2,048 instead of 2,200; 2,000 delivered 2,048 instead of 4,000. No issue, no error (`clipevents.txt`) |

### Animation graphs and animators

| Limit | Value | Where | Tested? Result |
|---|---|---|---|
| States | 64 | `asset_types.h:340` | **Yes**: "line 69: at most 64 states". Clean: the animator plays its clip, and the problem is reported once in `content_problems` and on stderr |
| Transitions | 256 | `asset_types.h:341` | **Yes**: "line 263: at most 256 transitions", the same handling |
| Parameters | 32 | `asset_types.h:342` | **Yes**: "line 34: at most 32 parameters", the same |
| Points in one blend space | 8 | `asset_types.h:343` | **Yes**: "blend space 's0' has more than 8 points", the same |
| Conditions per transition | 8 | `asset_types.h:344` | **Yes**: "line 7: at most 8 conditions", the same |
| Name length | 64 bytes | `asset_types.h:345` | Code only |
| Graph file | 64 KiB | `animgraph.cpp:18`, `:558` | **Yes**: "the file is larger than 64 KiB", the same (`badgraph.txt`) |
| States blended at once | 3; another pushes out the lightest | `animation.cpp:42`, `:758` | Code only |
| Animator speed | -10..10 | `Scene.cpp:110` | **Yes**: speed 20 refuses the whole scene ("Animator speed must be within [-10, 10]"), exit 1 |
| Skeleton joints | 1,024 | `asset_types.h:180` | Code only |

## 3. Soft limits

### Horde agents (60 m arena, 20 walls, one spawner, all agents chasing the player)

Headless per tick, ticks 1-601 (`headless_horde_agents.txt`, `headless_horde_caps.txt`):

| Agents | ms per tick | Peak working set | Verdict |
|---|---|---|---|
| 100 | 0.42 | 49 MiB | fine |
| 500 | 0.51 | 49 MiB | fine |
| 1,000 | 0.68 | 49 MiB | fine |
| 2,000 | 1.10 | 50 MiB | fine |
| 4,096 | 2.19 (ticks 601-3601 once packed round the player: 4.5) | 50-52 MiB | fine: the cap comes first |
| 8,192 asked | 2.28: 4,096 made | 51 MiB | capped |

Hidden editor Play, 10 s (`editor/editor_horde_*.txt`):

| Agents | fps | Frame mean / p99 | CPU frame | GPU frame (with vsync wait) | Gameplay tick | Verdict |
|---|---|---|---|---|---|---|
| 100 | 60.0 | 16.7 / 19.4 ms | 7.6 ms | 14.4 ms | 0.17 ms | fine |
| 1,000 | 59.9 | 16.7 / 19.3 ms | 7.9 ms | 14.7 ms | 0.41 ms | fine |
| 2,000 | 59.9 | 16.7 / 19.2 ms | 8.8 ms | 14.7 ms | — | fine |
| 2,500 | 40.0 | 25.0 / 29.3 ms | 13.7 ms | 23.0 ms | — | **misses: GPU** |
| 3,000 | 38.8 | 25.8 / 29.6 ms | 14.9 ms | 23.5 ms | — | misses: GPU |
| 4,096 | 37.0 | 27.0 / 31.8 ms | 17.0 ms | 24.9 ms | 1.63 ms | misses: GPU, CPU just over |

Peak working set 212-216 MiB at every count. 48 agents are skinned and the rest are drawn in one crowd per spawner.
The hidden `--capture` of 4,096 agents works: 2.3 s, 189 MiB, no error (`captures/horde_4096_tick30.png`,
`capture_horde.txt`). What exactly costs the GPU (crowd vertex animation, shadows) was not split.

### Horde level size (1,000 agents, no walls; ticks 1-121, `headless_horde_level.txt`)

| Level (square) | Flow cells | ms per tick | Load (1 tick) | Peak working set | Verdict |
|---|---|---|---|---|---|
| 60 m | 122² | 0.42 | 0.36 s | 49 MiB | fine |
| 120 m | 242² | 0.44 | 0.41 s | 49 MiB | fine |
| 250 m | 502² | 1.69 | 0.41 s | 50 MiB | fine |
| 500 m | 1,002² | 7.18 | 0.46 s | 56 MiB | fine |
| 1,000 m | 2,002² | 30.3 | 0.77 s | 75 MiB | **misses** (16.7 ms at about 700 m, derived) |
| 2,000 m | 4,002² | 152 | 2.3 s | 156 MiB | misses by 9x |

A stray 0.2 m box collider at (D, D) beside a 60 m arena (`headless_horde_stray.txt`): at D = 1 km the tick takes
33.6 ms (77 MiB). At 4 km it takes 698 ms, the load takes 8.3 s and the peak is 483 MiB. At 10 km the load takes 64 s
and the peak is 2,736 MiB. That run's per-tick figure is not usable: the 3-tick run was shorter than the 1-tick one.

### Horde walls (300 m level, 1,000 agents; ticks 1-601, `headless_horde_walls.txt`)

| Walls | ms per tick, horde | ms per tick, same level without horde | Load, horde / without | Peak working set | Horde share |
|---|---|---|---|---|---|
| 0 | 3.04 | — | 0.41 s / 0.11 s | 51 MiB | 3.0 ms per tick |
| 1,000 | 4.15 | — | 0.76 s / — | 60 MiB | — |
| 4,000 | 10.06 | 7.36 | 1.73 s / 0.26 s | 87 MiB | +2.7 ms per tick, +1.5 s load |
| 16,000 | 34.3 | 33.6 | 5.27 s / 0.66 s | 194 MiB | +0.7 ms per tick, **+4.6 s load** |

With many walls the tick budget goes to the static colliders and meshes themselves (the physics bridge and per-entity
work: render-physics and scene-editor), not to the horde. The horde's part is the load: the wall grid is
O(cells x walls) (`horde.cpp:68-80`).

### Script instances (cubes, no physics; ticks 1-601, `headless_scripts.txt`)

| Instances | Mover, ms per tick | No tick (`Empty`), ms per tick | No script, ms per tick | Mover's own cost per instance (derived) | Load, Mover / none | Peak working set, Mover / none | Verdict (Mover) |
|---|---|---|---|---|---|---|---|
| 100 | 0.34 | 0.09 | 0.09 | 2.5 µs | 0.16 / 0.11 s | 12 / 10 MiB | fine |
| 1,000 | 4.15 | 1.35 | 1.02 | 3.1 µs | 0.31 / 0.16 s | 21 / 18 MiB | fine |
| 4,000 | 19.2 | 5.66 | 4.49 | 3.7 µs | 0.81 / 0.21 s | 56 / 50 MiB | **misses** (16.7 ms at about 3,500, derived) |
| 8,000 | 43.2 | 11.9 | 9.11 | 4.3 µs | 1.57 / 0.26 s | 98 / 81 MiB | misses |
| 16,000 | 92.4 | 27.3 | 20.1 | 4.5 µs | 2.99 / 0.41 s | 185 / 160 MiB | misses by 5.5x |

- An instance with no `tick` still costs 0.3-0.45 µs a tick.
- Starting an instance costs about 160 µs: 2.6 s for 16,000.
- Each instance takes about 1.6 KB (derived from the working sets).

Hidden editor Play (`editor/editor_scripts_*.txt`):

| Instances | fps | Frame p99 | CPU frame | Script tick (mean / max) | Script time per frame | Verdict |
|---|---|---|---|---|---|---|
| 1,000 Mover | 60.0 | 31.5 ms | 15.0 ms | 3.4 / 6.2 ms | 3.4 ms | at the limit |
| 4,000 Mover | 10.8 | 108 ms | 92.6 ms | 12.8 / 23.0 ms | 64 ms | misses: 527 of 600 ticks in 10 s (slow motion) |
| 4,000 Empty | 45.0 | 34.7 ms | 22.2 ms | 0.97 / 1.9 ms | 1.3 ms | misses, but not because of scripts (`ui_and_snapshot` 16.5 ms for 4,000 objects) |

### Calls one script makes per tick (one instance; scene of 1,000 plain entities and a floor; `headless_api.txt`)

Cost per call = (ms per tick - 0.85 ms with no calls) / calls a tick.

| Call | Calls a tick | ms per tick | Per call | Calls that fit in 16.7 ms (derived) |
|---|---|---|---|---|
| `engine.find` (no such name) | 1,000 | 338 | 338 µs | about 50 |
| `engine.find` (name of the 4th entity) | 10,000 | 3,376 | 338 µs | about 50 |
| `engine.find`, 10,000-entity scene | 100 | 336 | 3.3 ms | 5 |
| `engine.raycast` (20 m, hits the floor) | 10,000 | 14.3 | 1.35 µs | about 12,000 |
| `self.entity.position` (read) | 10,000 | 3.37 | 0.25 µs | — |
| `self.entity.position = ...` | 10,000 | 4.22 | 0.34 µs | — |
| `Vec3` add and construct | 100,000 | 32.8 | 0.32 µs | about 50,000 |
| `engine.spawn` | 10 | 60.8 | 6 ms | 2 |
| `engine.spawn` (scene grows to about 7,000) | 100 | 2,040 | 20 ms | 0-1 |
| `engine.horde.spawn(spawner, 1)` (plus the horde it grows) | 100 | 2.58 | under 17 µs | — |

`engine.spawn` in bulk: 2,000 calls on one tick took 9.9 s. The 60-tick run (120,000 spawns, meant to reach the
100,000-entity cap) was killed at the 600 s limit, so the entity cap through `engine.spawn` was not reached. Each spawn
is two command-bus transactions plus `attach_new` (`script_world.cpp:331-348`). Where the time goes was not profiled.

### Animators with graphs (Third Person Mannequin, no physics; ticks 1-301, `headless_graphs.txt`)

`Bench.animgraph` is a 3-point `blend1d` with sync and speed 3, so two clips are blended every tick. "Clip" means
`ANIMATOR` with Walk_Loop alone.

| Animators | Graph, ms per tick | Clip, ms per tick | Peak working set, graph / clip | Verdict (graph) |
|---|---|---|---|---|
| 100 | 0.68 | 0.68 | 31 / 30 MiB | fine |
| 500 | 4.56 | 3.21 | 57 / 48 MiB | fine |
| 1,000 | 10.3 | 7.77 | 87 / 72 MiB | fine |
| 2,000 | 22.1 | 15.6 | 150 / 116 MiB | **misses** (graph at about 1,500; clip at about 2,100, derived) |
| 4,000 | 46.1 | 33.5 | 272 / 206 MiB | misses |

Hidden editor Play: 500 graphs run at 60.2 fps (CPU frame 16.2 ms, p99 29 ms, `animation_tick_ms` 3.1). 1,000 graphs
run at 28.6 fps (CPU frame 34.9 ms, animation 6.2 ms a tick). 1,000 clips run at 37.9 fps (CPU frame 26.3 ms, animation
3.3 ms). The GPU frame stayed at 9-15 ms, so the CPU is the limit (`editor/editor_graphs_*.txt`).

## 4. Not done, and loose ends

- The overflow of the grid index past 2³¹ cells (about 23 km) is from the code only.
- The entity cap was not reached through `engine.spawn` (too slow, see above).
- Physics events (`on_hit`, triggers) per tick were not counted.
- No profiler was run. Where the time goes inside `engine.spawn`, the empty-instance cost and the crowd's GPU frame
  was not traced.
- Clip events at speed 10: 1,000 animators delivered 15,000 events in 60 ticks, where 20,000 were expected (10 laps
  x 2 events x 1,000, with no burst above 1,024). Not explained.
- `pattern40k` was not run, and `pattern20k` did not finish (killed at 600 s, then stopped by hand). No run was left
  behind: the leftover `engine_player.exe` was stopped by its process id.
- Nothing ran on the phone. No GNS or network test was needed for this area.
