# M12 audit: fact-check of `docs/MILESTONE_12_PLAN.md`

2026-12-17, branch `milestone-12` (`7469abc`). Nothing was edited, built or committed. Every claim below was checked
against the source at the cited lines, against `D:\AI\GameEngine\resources` (read only), and against the raw logs in
`docs/evidence/m12-audit/`. Runs were made with the existing binaries in `build-m8-windows-msvc-release/bin`, headless
only (no window, no dialog), scratch output in `%TEMP%\claude\...\scratchpad\factcheck`. Machine: Ryzen 7 5800X /
RTX 3080 (not used: nothing drew).

## What was run for this check

- `python -I tools/district/generate_district.py --pieces 20000 --seed 1 --out <scratch>/d20k_a` and again into `d20k_b`:
  both exit 0, "20007 entities, 40009 component records", `cmp` equal, `district.scene` 5,572,061 bytes (the same as
  `baseline.md`), LF only (0 CR), `Game.project` with `window 1920 1080`, `vsync 0`.
- `engine_player.exe --headless <d20k_a> --ticks 600 --input walk.txt` (`tick 1-600: hold MoveForward Sprint`): exit 0,
  empty stderr, tick 600, phase `playing`, 0 script errors, 0 issues, no content problems, grounded, player at z
  -33.555 moving at 8.5 m/s, 20,007 entities in the state, state line 4,067,976 bytes (the same as the baseline). So the
  generator runs and its output loads.
- `engine_player.exe --headless Samples/PhysicsShooter --scene horde_arena.scene --ticks 1500 --state-every 300`:
  `horde_alive` 22, 48, 74, 94, 94 (phase `lost` from 1200), as `renderer.md` says; 94 - 48 skinned = 46 in crowds.
- `matc.exe -p desktop|mobile -a opengl` on `vertex_texture_proof/vertex_texture.mat`: exit 0, 66,077 and 68,628 bytes;
  the mobile `--print` has 18 shaders with `texelFetch(materialParams_table`. As the plan says.
- Python scans of the generated scene (lane intrusion) and of the 11 tracked `.scene` files (number formatting); scripts
  inline in this check, results below.

## Wrong or unsupported claims

1. **The editor Play table's split columns and tick count at 10,000 and 20,000 include the Play-start stall (1.1).**
   `PerformanceLog::rendered` drops the first 11 drawn frames after Play from `frame_ms` and `cpu_frame_ms`
   (`Engine/Player/src/run_logs.cpp:89`, `if (frames++ > 10)`), but `update_ms_mean` and `ui_and_snapshot_ms_mean` are
   totals over all loops and `render_submit_ms_mean` a total over all frames (`run_logs.cpp:84-85, 102, 138-139`).
   At 20,000 the first counted frame ends 8.37 s into the run (`frames_over_100ms_at_s`). 62 counted frames x 192.15 ms
   is 11.9 s of the 20.1 s run, so the first 11 frames after Play took about 8.2 s. At 10,000 they took about 2.6 s,
   and at 5,000 about 0.9 s (measured from the logs; arithmetic below). Consequences:
   - "render submit 103.45 ms" at 20,000 is not a per-frame cost. The slowest counted frame's render was 20.95 ms
     (`slowest_frame_render_ms`). update + UI + render = 275 ms, more than the 192 ms CPU frame they are shown beside.
   - "365 ticks in 20 s" includes about 8 s of Play start.
   - At 1,000 pieces `update` and `UI + snapshot` are per loop (3,485 loops, 1,203 frames), not per frame.
   - The plan never reports the measured Play-start stall itself: about 8.2 s at 20,000 pieces.

   | Pieces | frames | steady s ((frames-11) x frame mean) | (update+UI+render) x frames | first 11 frames |
   |---|---|---|---|---|
   | 5,000 | 557 | 19.15 | 20.01 | 0.86 s |
   | 10,000 | 193 | 17.41 | 20.05 | 2.64 s |
   | 20,000 | 73 | 11.91 | 20.10 | 8.18 s |

2. **"The middle 6 m of every street is kept clear" (1.1) is false for the kerbside "cars".** In the 20,000-piece,
   seed-1 district, 1,203 "street" pieces cut into the central 6 m lane: 1,012 on inner streets and 191 on the edge
   streets. Each cuts in by up to 0.84 m (measured: exact x/z projection of each turned box, against lanes at
   x, z = -150 + 50k +- 3). Cause: `offset = half + uniform(0.3, kerb_band - 0.3)` with `kerb_band` 3 m, for pieces up
   to 2.4 m wide (`tools/district/generate_district.py:121-123, 84-86`), so up to 0.9 m can enter the lane. The clear
   width is at least about 4.3 m. The other three categories never enter a lane. The walk down x = 0 is not affected.

3. **"The horde has never run on the phone ... 500 agents would be the first horde on Android" (1.9) overstates.**
   On the phone, `horde_tests` passed 8/8 and `gameplay_tests` 71/71 (`docs/evidence/m11-phone/device_tests.txt`).
   `gameplay_tests` includes horde-arena cases (`Tests/Gameplay/gameplay_tests.cpp:1570`). So the horde simulation has
   run on Android. What has never happened there is a horde drawn in a game (and so a crowd drawn).

4. **The "58 µs against 7 µs" mover comparison uses a different query from the table above it (1.5).** The table row
   is labelled `b3World_CastMover` (0.62 / 9.09 µs). But 58.45 µs vs 7.15 µs is `collide_mover`
   (`b3World_CollideMover`). For `cast_mover` the 4,800-triangle mesh case is **25.11 µs** against 9.09 µs for boxes
   (`physics_horde_axes/box3d_bench.out.txt`).

5. **Filament "v1.80.0 plus 6 commits" (1.2) is imprecise.** The resources checkout has no `v1.80.0` tag (nor
   `v1.79.0`). `git describe` gives `rc/1.80.0-cut-6-g4e2df5e24`: six commits on `main` after the 1.80.0 release
   branch was cut, dated 2026-10-26. `RELEASE_NOTES.md`'s top header is `v1.80.0`. Correct wording: "main at the 1.80.0
   cut plus 6 commits (material version 80)". Also, "OpenGL backend only" is our build's setting
   (`cmake/GameEngineSceneRenderer.cmake:21-23`), not a property of the pinned Filament.

6. **"The parts that were measured add up to about 110 ms" (1.4) includes 26.4 ms that was reasoned.** The 110 ms is
   21.9 + 12.2 + 12.3 + 9.5 + 7.0 + 13.2 + 7.3 + 13.2 (markers) + 13.2 (horde guides). `scale_costs.md` marks the
   markers and horde-guide figures "(r: one snapshot)": they were not timed. The timed parts add up to about **83.4 ms**.

7. **The horde table (1.6) mixes targets, and the stall figure is reinterpreted.** In `horde_bench.out.txt` the
   "20,000 walls, 500 agents" row has `target=centre`, but the "4,096 agents" row has `target=corner`.
   - The 0.15 µs per agent is correct, but it comes from corner 500 (0.796 ms) against corner 4,096 (1.321 ms). Read
     from the plan's two rows, it would be 0.106 µs.
   - "4 of 2,000 agents stalled in the crowd round the target": the bench counts agents that are chasing, slower than
     0.15 m/s and **more than 5 m from the target** (`horde_bench.cpp:88`, printed as "stalled far from it 4"). That
     they were in the crowd is an interpretation, not a measurement.

8. **Two figures for "the same finding" (1.4 #9 against 1.5).** One is 12.2 ms: the play_bench's second `sync` call,
   on entities with MESH, BODY and COLLIDER. The other is 16.74 ms: headless, with colliders against without, on
   COLLIDER-only entities (`headless_static.out.txt`: (18387.8 - 857) / 600 - (7920.8 - 431.7) / 600). Both are real.
   They come from different scenes and methods, and neither was profiled.

9. **The citation for packs holding source models is off (2.3).** `cook.cpp:200-211` scans scripts for
   `require`/`Asset`/`load_scene`. The source file is copied as it is at `cook.cpp:212-216`. "Import on first use" is
   `AssetDatabase::load_mesh` (`Engine/Assets/src/asset_database.cpp:511-515`), called from `GameContent`
   (`Engine/Runtime/src/game_content.cpp:83`), not anything in `cook.cpp`. The claim is true; the line range is wrong.

10. **The byte-for-byte test as worded (section 4, `repo_scenes_round_trip_byte_for_byte`, "compared with its bytes at
    `7469abc`") cannot pass if "its bytes" means the file.** The writer prints doubles with `setprecision(17)`
    defaultfloat (`Serialization.cpp:303-304`), which is `%.17g`. In 8 of the 11 tracked `.scene` files, some numbers
    print differently under that format. Examples: `physics_shooter.scene` 398 tokens, `script_stress.scene` 2,698,
    `level.scene` (Third Person) 136, Blank's `main.scene` 18. For instance, `0.1` is written as `0.10000000000000001`.
    So read-then-write today does not reproduce those files (reasoned from the format, not by running the writer). The
    test must compare against what the `7469abc` writer outputs, which is what criterion 3 ("as before") means.

11. **Design caveat on "an older engine refuses [INSTANCES] by name" (2.1, decision 2).** This holds only if the `I`
    lines are not counted in the `COMPONENTS` count. Before it reads any record, the reader refuses
    `components > per_entity * entities` with "Too many component records" (`Serialization.cpp:472-479`; per entity
    11 + colliders + slots + behaviors + ragbones at version 8). A set of 20,000 lines on about 200 entities, counted
    there, would be refused without naming `INSTANCES`. The new reader's cap must change in the same way. If the lines
    are not counted, an old reader stops at "Unsupported component kind 'INSTANCES'" (`:495-497`), as the plan says.

12. **Fuzzer: both horde checks need new state, not only the second (2.7).** The headless state has only `horde`,
    `horde_alive` and `horde_kills` (`headless.cpp:54-56`), plus hit, kill and attack counters (`:66`). There are no
    agent positions, so "an agent inside a wall cell" also needs `--state-horde`. The state also already has a
    `physics_error` key (seen in today's output), which the plan's "non-finite number" check does not mention.

13. **Phone CPU premise (1.9): "Adreno 611 sits in Snapdragon 680-class chips" is unsupported and probably wrong.**
    The evidence records only "Adreno (TM) 611" (`m11-phone/*logcat.txt`). From memory, not checked: the Snapdragon
    680 and 685 have an Adreno 610, and the Adreno 611 is in the Snapdragon 4s Gen 2 (two Cortex-A78 cores). If so,
    "a quarter to a fifth of a 5800X core" is too pessimistic. The SoC should be read from the phone
    (`getprop ro.soc.model`) once it is paired.

14. **Nits:**
    - The `ENTITY` quaternion check is on the squared norm: `|x²+y²+z²+w² - 1| <= 1e-6` (`Scene.cpp:255-258`), not
      "unit length within 1e-6".
    - Mesh-collider BVHs are built whenever a body is created, so also in the editor's edit-mode physics world on
      sync (`EditorSession.cpp:1569-1571`; `mesh_for`, `physics_world.cpp:317-347`), not only "at Play start".
    - Horde walls are also filtered to footprints spanning knee to head height (`high > 0.4 && low < 2.0`,
      `game.cpp:888`), and `parse_horde` builds nothing without a spawner (`game.cpp:873-875`).
    - Milestone 9's 952-crowd figure (2.8 / 4.5 ms) was measured with the editor window minimized
      (`MILESTONE_9_REPORT.md:36`).
    - "Milestone 11's list 'Left for later'" is `MILESTONE_11_PLAN.md` section 9 (its last bullet), not the report.
    - "Mesh colliders share one built Box3D mesh per model": it is per (soup, local pose), found by a linear search
      (`physics_world.cpp:319-323`).

## Checked and correct

- **Citations** (open at the cited line and saying what the plan says):
  - Frame path and picking: `EditorSession.cpp:424-430` (dirty), `:1301`, `:1380`, `:1573-1582` (`pick`), `:707-723`
    (`cast_ray`, O(N) over frame objects), `:2019`; `player_game.cpp:258-259`; `frame_parts.cpp:25-134`;
    `RenderSnapshot.cpp:78-192, 100-104`.
  - Renderer: `DesktopRenderer.cpp:812` (crowds), `:892-967` (`sync_objects`), `:917` (one `createInstance` per part),
    `:1115-1116` (Medium: 3 cascades of 2048).
  - Command bus: `CommandBus.cpp:181-204, 212-224, 340-344, 432-466`; `CommandBus.hpp:149` (`max_transaction = 256`).
  - Scene: `Serialization.cpp:35` (64 MiB), `:303-304`, `:434`; `Scene.hpp:23-26, 283` (100,000), `:318` (version 8);
    `Scene.cpp:259, 272-276, 351-375`.
  - Physics: `scene_physics.cpp:189-191, 472-475, 767-769`; `physics_world.h:14, 19`;
    `physics_world.cpp:305-315, 317-347, 585-597, 802-818`.
  - Editor panels and tools: `Selection.hpp:30, 38-45`; `HierarchyPanel.cpp:258-263`; `ViewportPanel.cpp:510-551`
    (outlines, `show_colliders = true` by default in `EditorUI.hpp:71`); `WorkflowPanels.cpp:33`; `AssetPanel.cpp:398`;
    `RemoteTools.cpp:605-626, 888`.
  - Headless and import: `headless.cpp:120-139, 249`; `InspectorPanel.cpp:27-31`; `script_runtime.cpp:405-409`;
    `gltf_importer.cpp:566, 657`.
  - Gameplay and horde: `character_mover.h:7`; `types.h:214`; `horde.h:2, 45, 83, 84, 88, 138`;
    `horde.cpp:63-87, 134-183, 440-445`; `game.cpp:833-899` (`:843` skips non-box shapes; `:891-893` fall back to 60 m).
  - Android and docs: `android_main.cpp:333-338`; `phone_checks.txt:14`; `editor_ux_tests.cpp:843-866` (added
    `91337e2`, 2026-10-30); `f06fbd7` dated 2026-11-06, which adds `execute_moves` and `execute_in_place`.
- **Filament, read at the pin:**
  - Arena defaults at `CMakeLists.txt:108-120` (3 / 2 / 2 / 4 MB).
  - Instance caps: `MAX_INSTANCE_COUNT = 32767u` (`RenderableManager.cpp:74`), clamped at `:488-489`;
    `CONFIG_MAX_INSTANCES = 64` (`EngineEnums.h:172-176`), used at `:494-495`.
  - `setInstanceCount` (`:1196-1219`, `uint16_t`, 0 allowed). One culling box per renderable
    (`RenderableManager.h:618-619`). Automatic instancing is off by default and needs the same `MaterialInstance`
    (`Engine.h:934-948`); nothing in `Engine/` calls it or passes an `Engine::Config`.
  - Samplers: visible to both stages when the material has a vertex block (`MaterialBuilder.cpp:656-659`); 16/16 at
    feature levels 1-2 (`DriverEnums.h:129-139`); 3 per-renderable vertex samplers (`DescriptorSets.cpp:93-95`);
    `crowd.mat:30-43` uses `getInstanceIndex` and `texelFetch`.
- **Box3D:** pin `f36d061b` (`DependencyLock.cmake:6`); static proxies are not marked moved (`broad_phase.c:58`), and
  only the dynamic and kinematic trees are rebuilt (`:621-628`).
- **meshoptimizer:** 0.18 (`MESHOPTIMIZER_VERSION 180`), MIT, "Copyright (c) 2016-2022 Arseny Kapoulkine",
  `meshopt_SimplifyLockBorder` at `meshoptimizer.h:321`, `meshopt_simplify` at `:339`, added by Filament at
  `CMakeLists.txt:982`.
- **Axes:** glm `qua(vec3)` (`type_quat.inl:207-216`) equals qz*qy*qx (`euler_check.out.txt`). Lua `from_euler` uses
  the same formula, and MCP uses glm. T*R*S and +Y up hold.
- **Numbers against raw logs:**
  - Every figure in the baseline tables (editor perf: fps, CPU, GPU, physics, ticks; headless per-tick
    (median(600) - median(1)) / 599; MCP medians; scene bytes; drag 3.46-3.52 and 3.58-5.26 ms).
  - `scale_bench`, `play_bench`, `rows_bench` and `sel_bench` values in 1.4.
  - Box3D create, heap, step, ray, cast and hull figures, `b3CreateMesh` and the 537 ms destroy.
  - Horde rows, the 46 rebuilds, and headless static 16.74 ms and 425 ms.
  - Arena warnings: the handle arena at 10,000 and 20,000; the command arena at 86 % (baseline, 73 lines; `baseline.md`
    says 69) and 89 % / 111 % (renderer pass).
  - Criterion 10's "548 and 429 ms" (810.9 - 263.4; 691.9 - 263.4).
- **Generator facts:**
  - 4,136 buildings, 10,107 clutter, 3,840 street pieces, 1,917 walls; all 200 kinds used.
  - Building size within 4-16 m by 6-45 m. Pieces are root entities with a `MESH` cube and a box `COLLIDER`, no
    `BODY`.
  - A kinematic capsule player with the `player` behavior; deterministic. Except for item 2, it matches the plan.
