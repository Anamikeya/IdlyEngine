# Milestone 12 limits: rendering and physics

Measured on 2026-12-18, branch `milestone-12` (`5347e9a`), with the existing Release binaries in
`build-m8-windows-msvc-release/bin`. No engine code was changed and nothing was built. Every number was measured on
this PC unless it says "code" (read from source at file:line) or "derived" (worked out from measured numbers):

> **CPU** AMD Ryzen 7 5800X (8 cores, 16 threads) · **GPU** NVIDIA GeForce RTX 3080 10 GB, driver 576.28 (OpenGL 4.5)
> · 128 GiB DDR4-3600 · Windows 10 Pro 22H2 (`docs/evidence/m12-audit/baseline/hardware.txt`). Scratch projects on the
> NVMe SSD (`%TEMP%\m12-limits-rp`, 2.1 GB, left in place), programs on the hard disk.

Every row below is 5800X / 3080. The headless player uses only the CPU. The editor runs (`--hidden --config-dir
<scratch> --scene ... --perf-run 8`, or 10) draw on the 3080 in a window that is never shown or focused. The `--capture`
runs draw one frame in a hidden window. Nothing else of ours ran during the timings.

How it was measured (scripts in `render-physics/tools/`, run with `python -I`):
- `gen.py` writes one project per case: cubes, point and spot lights, Mannequins playing `Walk_Loop`, particle
  emitters, a textured cube, dynamic boxes and spheres dropped in jittered columns, dynamic hulls, ragdolls (a script
  calls `ragdoll()` on tick 10), `character_mover` capsules, and a script that casts N rays per tick.
- `run.py headless` runs each project for 1, 121 and 601 ticks (best of 1 or 2). The cost per tick is
  (wall(T) - wall(1)) / (T - 1), so loading and the state JSON cancel out. The tool reads the wall time every 50 ms,
  so over 600 ticks a figure is good to about ±0.1 ms per tick.
- `run.py editor` collects the editor's perf log: frame, CPU frame, `ui_and_snapshot`, `render_submit`, `update`,
  `physics_step`, peak working set.
- `run_capture.py` uses the player's `--capture`. `hard_limits.py` plays one file just under and one just over each
  limit.
- **GPU caveat:** the hidden editor waits for vsync, so `fps_mean` stops at 60 and `gpu_frame_ms` includes the swap
  wait (14-16 ms even for an empty scene; `m12-audit/renderer.md`). A GPU cost shows only once the frame passes
  16.7 ms. In every run that missed the budget, the CPU frame was the cause and `gpu_frame_ms` was below 16.7. **The
  RTX 3080 was never the limit.**

Raw logs: `render-physics/editor/` (perf log and distinct console lines for each run), `render-physics/editor_repeat/`
(the crash repeats), `render-physics/headless_*.txt`, `capture_*.txt`, `hard_limits_headless.txt`, `captures/`.

## 1. The first thing that breaks

Ordered by how soon each one bites:

1. **The hidden editor aborts with 750-820 skinned Mannequins on screen.** It exits with code 3 about 0.76 s after
   start. Filament reports "Backend CommandStream overflow. Commands are corrupted and unrecoverable ... Space used:
   2740016 bytes, overflow: 461208 bytes". This happened in 7 of 8 runs at 800, 2 of 2 at 750, 780 and 820, and never
   at 400, 600, 700, 850, 900, 1000, 1200 or 1600 (36 runs in `editor/` and `editor_repeat/`). Cause: Filament's default 3 MiB command buffer; the
   engine passes no `Engine::Config` (`DesktopRenderer.cpp:471`). Why only this band crashes is not traced. The
   player's `--capture` of the same scenes does not crash (`capture_skinned.txt`).
   *Fixed since (fix F1, `../fixes/F1/runs.txt`). The cause above was wrong: the build's ring is 6 MiB, at least 2 MiB
   of it free when a batch starts. Every animated character's bones went into one batch a frame; the band 750-820 was
   the render thread's timing, and from about 1,840 every frame overflowed. The renderer now hands the stream over at
   1 MiB; no count aborts, frames slow down instead.*
2. **Dynamic bodies are the tightest budget.** Each active body in a pile costs about 4-6 µs per tick headless.
   Box3D's own step is about 3.3-3.6 µs per body on its single worker thread.
   - The headless 60 Hz tick passes 16.7 ms at about **3,300 boxes** (2,000: 8.2 ms; 4,000: 20.2 ms).
   - Editor Play passes 16.7 ms between **1,000 (60 fps) and 2,000 (34 fps)**.
   - Past the budget, editor Play runs in slow motion rather than dropping frames: at most 5 ticks per frame, and the
     rest is thrown away (`play_session.h:56`, `play_session.cpp:159-161`). 16,000 boxes ran 70 ticks in 10 s, which
     is 12 % speed.
3. **Some Hull colliders are refused without any message the game shows.** The engine asks Box3D for a 64-point hull
   (`physics_world.cpp:812`), but Box3D allows at most 128 edges, which is 256 half-edges (`hull.c:2171`). The shooter
   sample's own `WaterBottle.glb` makes 366 half-edges, so every bottle body is refused. The bottle hangs where it
   was placed: y = 1 after 120 ticks. The only sign is one Box3D line per collider on stdout ("hull final half edge
   count of 366 exceeds limit of 256"; it goes to stderr when the state goes to stdout). Nothing appears in the game
   log, the exit code is 0, and the player shows nothing. A 34-point cylinder works. *Fixed since (fix F3,
   `fixes/F3/runs.txt`): a hull Box3D refuses at 64 corners is made again with 44, 32 or 16 (at 44 any hull fits); the
   bottles fall and lie on the ground. A hull refused even so, and any other entity physics gives no body, is a
   content problem and a game log line (`Physics: <name>: ...`).*
4. **Editor frames are bound by the CPU per thing drawn.** Each case passes 16.7 ms at about:

   | What | Count at 16.7 ms |
   |---|---|
   | Skinned Mannequins | ~450 (400: 15.6 ms CPU; 800: 19.4 ms) |
   | Particles | ~45,000 (40,000: 16.0 ms; 100,000 peak: 27.7 ms) |
   | Lights (each is an entity) | ~2,000 (1,024: 14.9 ms; 4,096: 24.2 ms) |
   | Cubes | ~3,800 (4,000: 17.8 ms) |

   Shadow quality makes no measurable difference on this GPU.
5. **Silent caps.** None of these is reported:
   - Filament keeps the 255 nearest lights in view.
   - It shadows at most 10 point or 60 spot lights.
   - Only one directional light is shadowed.
   - The renderer draws at most 200,000 particles a frame and truncates the rest.
6. **Hard caps that are refused cleanly:**
   - 64 ragdolls at once. The 65th gets "Game: There can be at most 64 ragdolls" and keeps standing.
   - Textures over 16,384 px. The cube shows magenta, with "the image exceeds the dimension limit".
   - The effect, emitter and animator ranges.
   - A Lua call over 10M instructions. The script is stopped for good.

## 2. Hard limits

Engine paths are relative to the repo. Filament is `D:\AI\GameEngine\resources\filament` (commit `4e2df5e2`); Box3D is
`resources\box3d` (`f36d061b`). "Tested" rows are from `hard_limits_headless.txt` unless another log is named.

### Rendering

| Limit | Value | Where | Tested? Result |
|---|---|---|---|
| Filament backend command buffer | 3 MiB (1 MiB min x 3); engine passes no Config | Filament `filament/include/filament/Engine.h:90-95,294`; engine `Engine/Renderer/src/desktop/DesktopRenderer.cpp:471` | **Yes: crash.** Editor abort (exit 3, "CommandStream overflow ... unrecoverable") with 750-820 Mannequins, reproducible (`editor_repeat/`). No dialog with `--hidden`. *Fixed since (F1): the build's sizes are 2 MiB min, 6 MiB ring; the engine now passes them and hands the stream over in parts.* |
| Filament handle arena (OpenGL) | 4 MiB | Filament `filament/backend/src/opengl/OpenGLDriver.h:72-73` | Yes. "HandleAllocator arena is full, using slower system heap" once, then the run goes on: 8,000 cubes, 16,000 boxes, 4,000 emitters (`editor/*console.txt`). Not at 4,000 cubes or 1,600 skinned. |
| Filament per-render-pass arena / per-frame commands | 3 MiB / 2 MiB | Filament `Engine.h:82-87` | Not hit here. The renderer audit hit them at 20,000 cubes (`m12-audit/renderer.md`). |
| Lights per view | 255 point and spot, nearest kept; the rest dropped silently | Filament `libs/filabridge/include/private/filament/EngineEnums.h:113`; `filament/src/details/View.cpp:1510-1511` | Partly. 256, 1,024, 4,096 and 16,384 lights draw with no message (`editor_point_*`). That far lights go dark was not checked by image. |
| Shadow-casting point and spot lights | 64 shadow layers minus 4 for cascades: 60 spot, or 10 point (6 maps each); extras unshadowed silently | `EngineEnums.h:138,147,150`; `View.cpp:473-509`; `Engine.cpp:1622-1624` | Yes, by cost. `render_submit` rises to 1.90 ms at 10 shadowed point lights and stays flat at 11, 16, 32 and 64. Spots: 1.84 ms at 60, 1.81 at 61, 1.82 at 64. Nothing printed. |
| Directional lights | 1 shadowed sun + 4 unshadowed | `EngineEnums.h:160`; `filament/src/details/Scene.h:441` | Yes. 8 directional lights with shadows on load and play with no message (which one wins not checked). |
| Shadow cascades and map size | Low 1 x 1,024, Medium 3 x 2,048, High 4 x 4,096; point/spot 512 or 1,024 | `DesktopRenderer.cpp:1115-1120`; Filament max 4 cascades `EngineEnums.h:150` | Yes: no fps change from Off to High at 1,000-8,000 cubes (see 3.1). |
| Bones per skinned renderable | 256 (Filament); a model with more is drawn **unskinned** | `Engine/Assets/include/engine/assets/asset_types.h:179`; `DesktopRenderer.cpp:352`; Filament `EngineEnums.h:181` | Code only (no model with more than 256 joints at hand). |
| Joints in a pose | 1,024; refused for the frame | `Engine/Renderer/include/engine/renderer/RenderSnapshot.hpp:61`; `RenderSnapshot.cpp:130` | Code only. |
| Crowd instances per crowd | 4,096 | `RenderSnapshot.hpp:86`; `RenderSnapshot.cpp:148` | Code only (horde area). |
| Particles drawn per frame | 200,000; batches past it are **truncated silently** | `RenderSnapshot.hpp:209`; `RenderSnapshot.cpp:71-72` | Yes. 10, 11 and 20 emitters of 20,000 all peak at exactly 200,000 drawn; 1,000 and 4,000 emitters of 500 also peak at 200,000 (2M simulated at 4,000). |
| Particles per effect / rate / burst | 20,000 alive / 100,000 per s / 20,000 | `asset_types.h:306`; `Engine/Assets/src/importers.cpp:1163,1185` | Yes. 20,000, 100,000 and 20,000 load. 20,001, 100,001 and 20,001: "Effect ... cannot be used: ... max particles must be within [1, 20000]" (or the rate/burst text). The scene still plays and the emitter draws nothing. |
| Effect file / keys | 64 KiB / 8 size and 8 color keys | `importers.cpp:1253`; `asset_types.h:305` | Code only. |
| Emitter rate scale | [0, 1000] | `Engine/Scene/src/Scene.cpp:97` | Yes. 1000 loads; 1001: scene refused, "Emitter rate scale must be within [0, 1000]", exit 1. |
| One-shot effects alive | 256; oldest replaced | `Engine/Effects/src/particles.cpp:15,302` | Code only. |
| Particle step | clamped to [0, 0.1] s; 64 cycles per update | `particles.cpp:16,320` | Code only. |
| Animator speed / start time | [-10, 10] / [0, 3,600] s | `Scene.cpp:109` | Yes. 10 loads; 10.5: refused, exit 1. |
| Texture size | importer 16,384 px; GPU `getMaxTextureSize` checked after | `asset_types.h:63`; `DesktopRenderer.cpp:325-327` | Yes (`capture_textures.txt`). 16,384 x 16,384 draws: 1.7 s, **2,452 MiB peak** for one texture. 16,385: "the image exceeds the dimension limit", magenta cube (`captures/texture_16385.png`). |
| Model import | source 64 MiB, 4M vertices, 16M indices | `asset_types.h:60-62` | Code only. |
| Viewport | clamped to 1-4,096 px a side | `DesktopRenderer.cpp:1257` | Code only. |

### Physics

| Limit | Value | Where | Tested? Result |
|---|---|---|---|
| Box3D shapes per world | 4,194,304 (2^22) | Box3D `include/box3d/constants.h:136-138` | Unreachable from a scene: the 64 MiB scene file holds about 600,000 COLLIDER records (`scene-editor.md`). |
| Box3D bodies / joints | no fixed cap besides shapes | Box3D `constants.h` | Code only. 32,000 dynamic boxes ran (387 MiB). |
| Worlds | 128 | Box3D `constants.h:64`; checked at `Engine/Physics/src/physics_world.cpp:462` | Code only. |
| Worker threads | **1** (Box3D allows 32) | `Engine/Physics/include/engine/physics/physics_world.h:19`; `physics_world.cpp:470` | Code; the reason the solver is the limit (3.2). |
| Sub-steps / steps per advance | 4 (max 64) / 8 | `physics_world.h:17,21`; `physics_world.cpp:32,529-533` | Code only. |
| Ticks per frame (editor, player) | 5; the rest dropped = slow motion | `Engine/Runtime/include/engine/runtime/play_session.h:56`; `play_session.cpp:159-161` | Yes. Editor Play ran 601 ticks in 10 s at 1,000 boxes; 437 at 4,000; 70 at 16,000. Cylinder hulls at 4,000: 283 in 8 s. Particles at 4,000 emitters: 95 in 8.4 s. |
| Hull points | engine asks for 64; Box3D max 128 vertices, 128 faces, 128 edges (256 half-edges) | `physics_world.cpp:812`; Box3D `constants.h:121-127`, `src/hull.c:2157-2174` | **Yes: fails quietly.** `WaterBottle.glb`: "hull final half edge count of 366 exceeds limit of 256" on stdout. No body, the entity stays in the air, exit 0, nothing in the game log. The issue is kept per entity (`scene_physics.cpp:389`, listed at `:1347`); the headless player does not print it. A 34-point cylinder works. |
| Mesh collider on a moving body | refused | `Scene.cpp:194` | Yes. Scene refused, exit 1, with a clear message. |
| Mesh soup | 2,000,000 triangles, 4,000,000 points | `Engine/Physics/include/engine/physics/types.h:187` | Code only. |
| Triangles one convex shape meets | 512 | Box3D `constants.h:145` | Code only. |
| Ragdolls at once | 64 | `scene_physics.h:104`; `scene_physics.cpp:1053-1054` | Yes. 64 fall. Asking for a 65th and 66th prints "Game: There can be at most 64 ragdolls" (stderr and log), exit 0; they stay standing (`captures/ragdolls_66_tick90.png`). |
| Parts per ragdoll | 64; shortest bones dropped | `Engine/Physics/include/engine/physics/ragdoll.h:17`; `ragdoll.cpp:302-307` | Code only (the Mannequin makes 15). |
| RAGBONE records | 256 per entity | `Scene.hpp:192`; `Serialization.cpp:645,679` | Yes. 256 load; 257: "Too many RAGBONE records for one entity", exit 1. |
| Debris pieces | 64; oldest replaced silently | `scene_physics.h:105`; `scene_physics.cpp:1272-1274` | Code only. |
| Mover solver planes | 64 per query; more are cut | `physics_world.cpp:1190-1194` | Code only. |
| Lua instructions per call / memory | 10,000,000 / 256 MiB | `Engine/Scripting/include/engine/scripting/script_runtime.h:33-35` | Yes. 1,000,000 rays in one `tick`: "took too long: more than 10000000 instructions in one call"; the script stays stopped, and the run goes on (1.5 ms per tick after that). |

## 3. Soft limits

### 3.1 Rendering (hidden editor in Play, 8-10 s, viewport 1221x742; 5800X / 3080)

"CPU" is `cpu_frame_ms_mean`, "snap" is `ui_and_snapshot_ms_mean`, "submit" is `render_submit_ms_mean`, and
"mem" is the peak working set. The verdict is against 16.7 ms.

| Case | Count | fps | frame ms | CPU ms | snap / submit ms | mem | Verdict |
|---|---|---|---|---|---|---|---|
| Cubes, sun shadows Off / High | 1,000 | 60.0 / 60.0 | 16.7 | 12.8 / 13.1 | 3.2 / 1.06-1.27 | 309-317 MiB | ok |
| | 2,000 | 60.0 / 60.0 | 16.7 | 15.2 / 15.2 | 6.5 / 2.0-2.25 | 329-332 MiB | ok, at the edge |
| | 4,000 | 56.0 / 55.1 | 17.8 / 18.1 | 17.8 / 18.1 | 13.6 / 4.2-4.3 | 386-391 MiB | **over** |
| | 8,000 | 25.7 / 25.7 | 38.9 | 38.9 | 28.9 / 13.1-13.2 | 455-470 MiB | over; handle arena full |
| Shadow Low / Medium / High / High 500 m | 1,000 cubes | 60 | 16.7 | 12.8-13.1 | submit 1.24 / 1.26 / 1.27 / 1.45 | 315-317 MiB | no measurable cost on the 3080 |
| Point lights, no shadows (+400 cubes) | 1 / 64 / 255 / 256 | 60 | 16.6-16.7 | 8.4 / 9.5 / 10.7 / 10.8 | | 301-313 MiB | ok |
| | 1,024 | 60.1 | 16.6 | 14.9 | 5.2 / 2.1 | 322 MiB | ok |
| | 4,096 | 41.2 | 24.3 | 24.2 | 17.5 / 5.7 | 394 MiB | **over**: lights are entities |
| | 16,384 | 9.4 | 106 | 106 | 71.8 / 21.4 | 664 MiB | over |
| Shadowed point lights | 1 / 4 / 10 / 11 / 64 | 60 | 16.7 | 8.5-10.1 | submit 0.77 / 1.24 / 1.90 / 1.90 / 1.84 | 302-311 MiB | ok; flat past 10 = cap |
| Shadowed spot lights | 1 / 16 / 32 / 60 / 61 / 64 / 128 / 256 | 60 | 16.6-16.7 | 8.5-11.4 | submit 0.64 / 0.94 / 1.28 / 1.84 / 1.81 / 1.82 / 2.02 / 2.13 | 301-314 MiB | ok; flat past 60 = cap |
| Spot lights, no shadows | 256 / 4,096 | 60 / 41.7 | 16.7 / 24.0 | 10.9 / 23.9 | | 308 / 412 MiB | 4,096 over |
| Skinned Mannequins (`Walk_Loop`) | 10 / 50 / 100 / 200 | 60 | 16.7 | 4.8 / 8.0 / 10.6 / 13.4 | anim 0.04 / 0.17 / 0.34 / 0.65 | 292-364 MiB | ok |
| | 400 | 60.0 | 16.7 | 15.6 | 5.3 / 2.9; anim 1.31 | 351 MiB | ok, at the edge |
| | 800 | 51.6 (1 run of 8) | 19.4 | 19.3 | | 384 MiB | **over; 7 of 8 runs abort at start** |
| | 1,200 | 29.8 | 33.5 | 33.5 | | 424 MiB | over |
| | 1,600 | 18.8 | 53.3 | 53.3 | 22.8 / 13.4; anim 5.4, update 18.0 | 486 MiB | over |
| Particles, 20,000-particle emitters | 1 (18,680 mean) | 60.0 | 16.7 | 14.5 | 3.8 / 2.1; update 0.07 | 290 MiB | ok |
| | 2 (37,327) | 60.0 | 16.7 | 16.0 | 7.2 / 3.4 | 298 MiB | ok, at the edge |
| | 5 (89,219) | 36.1 | 27.7 | 27.6 | 16.6 / 6.8 | 325 MiB | **over** |
| | 10 / 11 / 20 (cap 200,000) | 19.2 / 18.0 / 11.0 | 52-91 | 52-91 | 31-60 / 12-13 | 394-454 MiB | over |
| Particles, 500-particle emitters | 100 (46,441) | 59.9 | 16.7 | 16.3 | 8.8 / 3.5 | 298 MiB | edge |
| | 1,000 (178,478) | 7.5 | 134 | 134 | 93 / 16; update 4.7 | 513 MiB | over |
| | 4,000 (187,579 drawn, 2M simulated) | 1.6 | 638 | 638 | 386 / 28; update 27 | 1,103 MiB | over |
| Texture (headless `--capture`, one frame) | 1,024 / 4,096 / 8,192 / 16,384 px | | wall 461 / 513 / 766 / 1,679 ms | | | 121 / 253 / 697 / **2,452 MiB** | 16,384 ok but 2.4 GiB of RAM for one texture |

What costs the time: the CPU work per entity, particle and skinned pose in `ui_and_snapshot`, plus Filament's
`render_submit`. The GPU never set the limit (`gpu_frame_ms` 6-16 ms in every run that missed). Derived: one entity
drawn costs about 3.4 µs of snapshot; one particle about 0.18 µs of snapshot plus 0.07 µs of submit per frame; one
skinned Mannequin about 13 µs of snapshot plus 7 µs of submit plus 3.3 µs of animation.

Headless, with no drawing, the frame is still built every tick (`docs/PLAYER.md`). So particles cost the headless
player a lot: 10 emitters of 20,000 take 40.9 ms per tick. 1,600 skinned take 12.9 ms per tick (400: 2.7 ms)
(`headless_skinned_particles.txt`).

### 3.2 Physics (headless player, per 60 Hz tick; editor `physics_step_ms_mean` where run; 5800X, 1 Box3D thread)

| Case | Count | Per tick 1..121 / 1..601 ms | Editor physics step ms (mean / max) | Peak memory (headless) | Verdict |
|---|---|---|---|---|---|
| Dynamic boxes, sleep on | 500 | 2.53 / 1.86 | | 16 MiB | ok |
| | 1,000 | 4.23 / 4.14 | 3.26 / 6.4 (editor 60 fps) | 23 MiB (editor 319) | ok |
| | 2,000 | 9.27 / 8.19 | 6.73 / 11.5 (editor 34 fps) | 36 MiB | headless ok, **editor over** |
| | 4,000 | 19.8 / 20.2 | 14.6 / 25.5 (editor 8.8 fps) | 59 MiB | **over** |
| | 8,000 | 41.4 / 41.9 | | 106 MiB | over |
| | 16,000 | 87.5 / 90.8 | 53.8 / 78.6 (editor 1.9 fps, 12 % speed) | 200 MiB (editor 689) | over |
| | 32,000 | 186.7 / 197.7 | | 387 MiB | over (10 s took 120 s) |
| Dynamic boxes, sleep off | 500 … 16,000 | within 0-8 % of sleep on (2.11, 4.31, 8.79, 20.1, 41.5, 91.0) | | same | The pile is still moving at 10 s, so sleep never comes in |
| Dynamic spheres | 1,000 / 4,000 / 16,000 | 4.24 / 4.14; 17.8 / 19.5; 78.6 / 86.2 | | 22 / 59 / 204 MiB | as boxes |
| Dynamic hulls (34-point cylinder) | 250 / 1,000 / 4,000 | 1.69 / 1.01; 5.49 / 4.30; 26.2 / 22.3 | 4,000: 19.0 / 28.5 (editor 6.9 fps) | 14 / 24 / 65 MiB | over at about 3,100 (derived) |
| Ragdolls (Mannequin, 15 parts each; fall at tick 10) | 1 / 8 / 16 / 32 / 64 | 0.00 / 0.43 / 0.86 / 1.28 / 2.96 (1..601: 1.43 at 64) | 64: 0.76 / 3.17; editor **49.5 fps** (CPU 20.2, snapshot 13.2) | 28-34 MiB | The hard cap of 64 comes first headless; editor Play misses at 64 |
| Character movers walking (`hold MoveForward`) | 1 / 10 / 100 / 500 / 1,000 | 0.00 / 0.09 / 0.85 / 4.23 / 7.58 | 1,000 standing: 1.05, gameplay 3.36; editor 60.9 fps | 10-23 MiB | ok |
| | 2,000 | 16.5 / 16.2 | | 34 MiB | **at the edge** |
| | 4,000 | 35.0 / 35.9 | | 60 MiB | over |
| Lua raycasts per tick (100 m down, 1,000 static boxes) | 0 / 100 / 1,000 | 1.28 / 1.52; 1.70; 3.40 | | 20-21 MiB | ok |
| | 10,000 | 20.7 / 21.4 | script 19.4 ms per tick, physics 0.48; editor 9.3 fps | 21 MiB | **over**; about 2.0 µs per ray, so about 7,700 rays fill a tick (derived) |
| | 100,000 | 194.6 / 198.6 | | 20 MiB | over |
| | 1,000,000 | stopped by the Lua budget on tick 1 | | 21 MiB | hard limit, clean |
| Static colliders (box) | 20,000 | 16.7 ms of bridge per tick (audit) | | 233 MiB | from `m12-audit/physics_horde_axes.md` (same PC), not re-run |
| Static mesh / hull build | 20,000 | 41 ms to create mesh shapes; 52-393 ms of quickhull | | | from the same audit, not re-run |

What costs the time:
- **Box3D solving active bodies on its one worker thread.** In the editor, `physics_step` is 3.3-3.6 µs per active
  body: 1,000 boxes 3.26 ms, 4,000 14.6 ms, 16,000 53.8 ms. Box3D allows 32 workers; the engine uses 1
  (`physics_world.h:19`).
- **The engine's per-body work outside the step** adds about 1-2 µs per body headless. In the editor it is far more:
  `update_ms` 78 ms against a 14.6 ms step at 4,000 boxes. That is several catch-up ticks per frame, plus the
  per-entity snapshot (scene-editor area).
- Headless, a pile costs about 4.2 µs per body per tick at 1,000 and 5.7 µs at 16,000: slightly worse than linear.
- Movers cost about 8 µs per walking character per tick. Rays cost about 2 µs each from Lua.

## 4. Notes

- Memory never came near the 16 GiB stop. The largest were the 16,384 px texture (2.45 GiB, `--capture`) and the
  editor with 4,000 emitters (1.1 GiB). Nothing was killed for time or memory. The longest run was 32,000 boxes for
  601 ticks: 120 s.
- No window was shown or focused and no dialog appeared. The skinned abort happened in the hidden editor, which shows
  no crash dialog. Whether a normal (shown) editor would show one at that point was not tried.
- Not measured: GPU time below the vsync wait, video memory (a 16,384 px RGBA texture with mips is about 1.3 GiB, so
  about 7 fit in the 3080's 10 GB; derived), Filament dropping lights past 255 shown by image, the phone.
