# Milestone 12 report: district-scale levels

Branch `milestone-12`, plan `docs/MILESTONE_12_PLAN.md`, on `milestone-11`'s tip `7469abc`. The plan was approved on 2026-12-22,
every decision on its recommended option; work closed on 2026-12-26. Slices 0, 1a to 1d, 2a to 2c, 3, 4, 6 and 9 are done.
Nothing is pushed or merged. **Before anything else:**
- **Slices 5 (placement import) and 7 (input fuzzing) were postponed by the user on 2026-12-26.** Their criteria are not judged:
  15 and 17, and the fuzzing parts of 5 and 14 and the Houdini guide of 20.
- **The phone was measured on 2026-12-26, after this report was first written.** The provisional budget is **missed**: 18.2 fps at 6,000 pieces with
  shadows, against 30. Without shadows it is 30.4, and at half resolution too 32.6 with no 10 s under 30. See `docs/evidence/m12-phone/README.txt`.
- **No real mouse or keyboard was used.** Editing instances was tested through the session behind the editor only.
- **Six targets were missed** in whole or in part; they are listed under the verdict.

Numbers: every time was measured on this PC, an AMD Ryzen 7 5800X with an NVIDIA RTX 3080 (driver 576.28), Release build. "5800X / 3080" means
the GPU drew, "5800X / -" that it took no part. What was not measured is marked "reasoned".

## Verdict

**The main target is met on the PC.** 20,000 pieces from 200 models, colliding by box, with 500 agents, at 1920x1080 over the whole 60 s tour:
173, 171 and 170 fps, p95 10.5 to 10.6 ms (at most 16.7 wanted), all 3,600 ticks run (5800X / 3080). The same scene as entities gave 6.5 fps and p95 170 ms at
the start. A gizmo step takes 0.002 ms at 20,000 entities and at most 0.012 ms in instance sets (under 4 wanted; 5800X / -).
The runs were hidden, in a window never shown; nobody has watched the target scene run.

What works, by tests and hidden runs on Windows:
- **Scenes cost what changes.** Edits, undo, ticks and frames no longer copy the scene. 20,000 pieces open in 185 to 215 ms and save in 53 to 69.
- **Instance sets**: a mesh placed many times by one entity; saved, undone, drawn, picked, edited, hidden and collided with.
- **Levels of detail**, made at import, with no visible pop by the plan's bound.
- **Horde navigation** in tiles, with avoidance, for large levels; on the tour no navigation step over 0.31 ms, and the horde's whole step at most 0.70 (5800X / 3080).

**Missed, with the numbers:**

| Target | Measured |
|---|---|
| Triangles on the tour at least 3 times fewer with levels of detail | For the camera 3.3 times, met. **With shadows 2.65 to 2.95, missed** (the counts are measured; 2.65 supposes every caster in all three shadow maps, reasoned) |
| Play start under 300 ms at 20,000 pieces (5800X / -) | **By `mesh` 889 to 892 ms** with models of 5,538 triangles, and **515 to 518 ms** with a horde on `horde_navigation` and models of 454. By box and hull met everywhere it was measured |
| Editor frame while dragging at most 33 ms with 20,000 separate entities | **36.7 ms** (5800X / 3080, slice 1b; not measured again since). With instance sets the 16.7 is met |
| 95 % of 500 agents reach the player within 60 s | **17.6 % as worded.** All do within 300 s |
| An agent among 4,000 costs at most 20 % more than among 500 | **+21 % with `avoidance 0`** (test runs +19 to +20). With avoidance +15 %, met |
| Horde level built in under 200 ms at 20,000 pieces | **About 400 ms by `mesh`** with the district's models, **reasoned**: Play start takes 515 to 518 ms with a horde and 115 to 117 without. Measured alone only with a model of 8 triangles: 127. Box 79 and hull 77 ms (measured), met |

**Two things that were hoped for and did not happen:**
- **Levels of detail do not speed up drawing this district; they slow it slightly:** 264 and 263 fps with them, 279 and 276 without (5800X / 3080). They save GPU
  time (2.6 to 2.0 ms) but add draws (798 to 1,039), and the CPU is the limit. With 500 agents it was the other way round: 170 to 173 with levels, 164 without
  (one run); its GPU frame was 5.1 ms with and 5.5 without. The models have only 454 triangles on average, so what levels are worth for real art is not known.
- **Dragging pieces that collide by hull or mesh meets the 16.7 ms only narrowly:** means 15.3 to 16.3 ms with the district's models, and p95 is over 16.7 in three
  of the four cases (16.6, 17.4, 18.0, 18.6). By box 6.7 to 7.4. The time goes into outlining the colliders, on by default.

## What was built

| Slice | Commit | What |
|---|---|---|
| Plan | `5347e9a`, `c7b05f5` | Audit, the district generator, first measurements; the engine's limits written down (`docs/evidence/m12-limits/LIMITS.md`) |
| Fixes F1 to F5 | `7d63a9c`, `a0ea8ba`, `b78a27e`, `ecb03c6`, `132f0af`, `afa0733` | Limits found while planning: the editor aborting at about 750 animated characters and on deep hierarchies; Lua library calls that no budget stopped; scenes that could be saved and not opened; entering Play stalling for seconds; a stray collider making the horde's level huge; caps that were silent |
| 0 | `045f11f` | Measuring: the hidden 1080p player run, more in the perf logs, the generator's tour, models and horde, byte-for-byte references of the games' JSON and of every `.scene`, the baseline |
| 1a | `c225ffb` | The editor reads without copying the scene: `dirty()`, Hierarchy, Quick Open, picks, MCP `scene_entities`, Lua `find` |
| 1b | `7ece0ae` | A tick costs what moved: `Scene::watch`, physics sync and interpolation on it |
| 1c | `8037806` | A change costs what it changes: `Scene::commit_structure`, `CreateEntities` |
| 1d | `72661ee` | Scenes read and written in a third of the time and less, with the same bytes |
| 2a | `e3f9391` | Instance sets as data: `INSTANCES` in scenes (still version 8), four commands, two MCP tools |
| 2b | `2f94581` | Instance sets drawn in tiles, culled one placement at a time, for the camera and for shadows |
| 2c | `3cf26ba` | Instances in the editor: pick, select, move, duplicate, copy, delete, hide, Break Out Instances, Gather into Instance Set |
| 3 | `fc5acb8` | Levels of detail with meshoptimizer, by `lod.*` in a model's `.meta` |
| Checkpoint | `08802c1` | Drawing alone meets the target: slice 8 (occlusion culling) is not needed and was not built |
| 4 | `1e9bcf9` | Collision for instance sets by box, hull or mesh; the hull cache |
| 6 | `efe9a48` | `horde_navigation`: the flow field in tiles, walls by their outlines, ORCA avoidance. The full target judged |
| 5, 7 | none | Postponed by the user |
| 9 | (this report) | `district_apk` and what it needs to be measured, the docs, the final builds, this report |

The plan's section 11 has each slice in detail, with its tests, its review's fixes and its numbers.

## Decisions the user took

| Decision | Taken |
|---|---|
| 1. Many copies of one mesh | An `INSTANCES` component on an entity, placements in the `.scene` |
| 2. Scene version | Kept at 8; scenes without a set save the same bytes |
| 3. Simplifier | meshoptimizer 0.18, the copy inside the pinned Filament; nothing fetched |
| 4. Horde navigation | Flow-field tiles with ORCA, opt-in by a behavior |
| 5. Placement file | The text format of the plan's 2.5. Not built: slice 5 is postponed |
| 6. Phone budget | Measured in slice 9 if the phone is paired; until then provisionally 6,000 pieces, 150 agents, 30 fps, with one shadow cascade and 16 skinned agents. It was not paired |
| 7. Occlusion culling | Only if the drawing misses its target. It did not |
| 8. Responsive editing | A gizmo step under 4 ms, and an editor frame target while dragging (16.7 ms sets, 33 ms entities) |
| 9. How 1080p is measured | Hidden 1920x1080 player runs |
| 10. "60 frames a second" | p95 at most 16.7 ms and mean at least 60 fps over the tour, vsync off |
| On 2026-12-26 | Slices 5 and 7 postponed |

## Acceptance

The criteria are the plan's section 8, shortened. "E/" is `docs/evidence/`.

| # | Criterion | Result | Evidence |
|---|---|---|---|
| 1 | Windows and Android builds with no warnings | **Pass.** After every C/C++ source, header and material was touched: Windows 297 steps, Android 266, 0 lines with "warning". In existing build folders, not fresh ones | `E/m12-builds/slice9/` |
| 2 | Every existing test passes, none removed or weakened | **Pass.** 1,191 of 1,191. All 979 of Milestone 11's names are in the list. Counts that existing tests check went up with what was added (commands 19 to 24, MCP tools 31 to 33, package files 18 to 22) | `E/m12-builds/slice9/ctest_summary.txt`, `ctest_list.txt` |
| 3 | Scenes without the new features save byte for byte as before | **Pass.** `repo_scenes_round_trip_byte_for_byte`; and slice 1d's trace of 156,597 results against the older code | `E/m12-baseline/`, `E/m12-scale/slice1d/trace.txt` |
| 4 | The JSON of the three games unchanged after every slice | **Pass.** All eight recorded cases, script stress and Dead Signal among them, are the same on the final build. The references were made at `afa0733`, not `7469abc` | `E/m12-builds/slice9/references_after.txt` |
| 5 | Runs are deterministic, the district with 500 agents too | **Pass:** 3,600 ticks twice, the same JSON, by box, hull and mesh; the JSON does not hold the agents' places, so those were compared by sums in a bench. **Fuzzing: not judged, postponed** | `E/m12-nav/twice.txt` |
| 6 | Dead Signal builds and passes | **Pass.** 16 of 16 tests, `DeadSignal.apk` built. Not run on a phone | `E/m12-builds/slice9/` |
| 7 | The target scene at 1080p: p95 at most 16.7 ms, mean at least 60 fps | **Pass.** 173.0, 170.7 and 170.5 fps; p95 10.49, 10.55, 10.48; p99 11.1; worst frame 52 to 56 ms; at most 654 renderables of 4,000; 1,037 draws (5800X / 3080). Drawing alone: 264 and 263 fps | `E/m12-nav/player_1080p/`, `E/m12-checkpoint/` |
| 8 | A gizmo step under 4 ms at 20,000 | **Pass.** 0.002 ms with entities, 0.012 and 0.009 with sets (5800X / -, asserted) | `E/m12-scale/slice1a/`, `E/m12-instances/slice2c/step_times.txt` |
| 9 | Editor's mean CPU frame while dragging: sets 16.7 ms, entities 33 ms | **Sets: pass**, by box 6.7 to 7.4 ms, by hull 15.3 and 16.0, by mesh 15.7 and 16.3 (one set of 20,000 only by box). **Entities: missed, 36.7 ms** (49.2 before slice 1b) (5800X / 3080) | `E/m12-collision/editor/`, `dense/`; `E/m12-scale/slice1b/editor/edit_20000_drag_after.txt` |
| 10 | 20,000 entities: open 250 ms, save 200, undo and single edits 2, static tick 2, Play start 300 | **Pass but for Play start by mesh.** Open 185 to 188 and 211 to 215 ms (turned and scaled), save 53 to 55 and 68 to 69; undo 0.003; edits 0.02 to 0.10; static tick 0.0003 in the test, and 0.006 in the player (that one 5800X / 3080). Play start: entities 254 to 261, sets by box 58 to 61, hull 73 to 74, mesh 115 to 117. **Missed: mesh with large models 889 to 892, mesh with a horde 515 to 518.** Three earlier opens missed too: 298, 355 and 411 ms (Known issues) (5800X / -) | `E/m12-scale/`, `E/m12-collision/`, `E/m12-nav/player_1080p/` |
| 11 | Undo, transactions and redo as before | **Pass.** 60,378 random steps against the older code give the same results. One wanted difference: undoing a move no longer counts as a change of structure | `E/m12-scale/slice1c/trace.txt` |
| 12 | Instances picked, selected, moved, duplicated, deleted, hidden; one undo step each; indices right; sets survive save, load and pack | **Pass by tests** (`editor_instances_tests`, 31 cases, and others). Hiding is a view state with no undo step, as for entities. **Not tried with a real mouse and keyboard** | `E/m12-instances/slice2c/` |
| 13 | Levels at import, opt-in, no visible pop, the JSON identical | **Pass.** At worst a mean of 1.13/255 and 0.38 % of pixels over 16 (2 and 0.5 % allowed), over 412 switches; the JSON is the same with levels on and off. Slice 3's triangle target: missed with shadows (above) | `E/m12-lod/` |
| 14 | Player and horde stopped by placed buildings | **Pass.** The player stops where it does among entities, to 0.3 mm; no agent inside a wall in any run of the bench or the tests. **Fuzzing: not judged, postponed** | `E/m12-collision/walk.txt`, `E/m12-nav/` |
| 15 | Placement import | **Not judged: postponed** | none |
| 16 | 95 % of 500 agents there within 60 s | **Missed: 17.6 %** (whole field 18.2). All by 300 s, 95 % by 211 s. From 15 to 55 m of street away 100 % within 60 s (5800X / -) | `E/m12-nav/nav_bench.txt` |
| 16 | No agent stalled over 10 s | **Pass.** 0.8 s; 5.1 s with a player who stands and kills nobody | the same |
| 16 | No navigation step over 2 ms | **Pass.** 0.31 ms at most on the tour (whole field 12 and 16), 0.46 on open ground of 1,024 m square | the same, `player_1080p/` |
| 16 | Cost of an agent within 20 % | **Pass with avoidance, +15 %; missed with `avoidance 0`, +21 %** | the same, `timed_tests.txt` |
| 16 | Level build under 200 ms | **Pass by box and hull (79, 77 ms); missed by mesh, about 400 ms** with models of 454 triangles. That is reasoned, Play start with a horde (515 to 518) less without (115 to 117); measured alone is 127, with a model of 8 triangles | `timed_tests.txt`; `E/m12-nav/player_1080p/start_navigation_mesh_*`, `E/m12-collision/player_1080p/start_models_mesh_*` |
| 17 | The fuzzer | **Not judged: postponed** | none |
| 18 | A texture read in the vertex stage | **Pass on the PC**: compiled for desktop and mobile, and the horde arena's crowd drawn. **Phone: pass**, the crowd is drawn in its poses | `E/m12-audit/vertex_texture_proof/`, `E/m12-phone/crowd_only.png` |
| 19 | The district on the phone, and a budget | **Measured 2026-12-26; the provisional budget is missed.** 6,000 pieces with shadows 18.2 fps, without 30.4; 20,000 14.7 and 25.0 | `E/m12-phone/README.txt` |
| 20 | Docs | **Done** for the editor guide, MCP, scene format, player, engine overview and test guide. No script binding was added or changed by the slices. **The Houdini guide is postponed with slice 5** | `E/m12-builds/slice9/docs_diff_stat.txt` |

## Slice 9 in detail

- **`district_apk`** (`Engine/Android/CMakeLists.txt`) packs a generated project as `District.apk` with every Android build. The project is
  written into the build folder by `tools/district/phone_district.py`, so nothing generated is in git: districts of 2,000, 6,000, 10,000 and
  20,000 pieces as instance sets sharing the same 200 models, each with the tour and 150 agents on `horde_navigation`. 150 is the provisional phone
  budget's number, not the PC target's 500. Where Python 3 is missing the target is left out, and CMake says so.
- **What measuring needs on the phone's side.** It refuses taps sent by adb, so the start's intent extras do it: `autopilot 1` presses Play and keeps
  the screen on, `scene` picks the district, `skinned` sets how many agents have a skeleton of their own (48 if not given; the budget has 16). Every 10 s a log line says the
  frame rate, where a frame's time went, the ticks run and what was drawn (`docs/PLAYER.md`). Built, never run.
- **Checked on the PC:** the pack from inside the final `District.apk`, played headless, each of the four scenes 1,800 ticks twice: the same JSON, no script
  error, no issue (`E/m12-phone/pack_check.txt`).
- **No automated test was added:** the plan's row lists none beyond the full suite, the changed code is the Android host's, and that runs only on a device.

## Deviations from the plan and the brief

- **The first baseline was not at 1080p** (plan 1.1): the brief asks for it. Slice 0 measured it again at 1080p, on `afa0733`, before any slice's change.
- **The phone was not measured before the plan's decisions** (plan 1.9), nor in slice 9, but after it, on 2026-12-26.
- **Slices 5 and 7 are missing** by the user's decision; slice 8 by the plan's own criterion.
- **References made at `afa0733`,** after the fixes F1 to F5, not at `7469abc`. How far the two are known to be equal is in `docs/evidence/m12-baseline/references.txt`.
- **Instance tiles are not squares of ground.** Drawing culls each placement (2b); collision puts at most 128 placements, by their order, on one body (4).
- **Two renderables a tile,** one for the camera and one for shadows (2b), and one more pair for each level in use (3).
- **The reader takes a scene in pieces of 64 KiB,** not as one text; `Scene.cpp`'s whole-scene check was made faster too (1d).
- **The error of a level is measured by us,** as meshoptimizer's figure is a mean; levels are never drawn above 667 pixels in size (3).
- **Avoidance stops within 3 m of a target** and looks 0.3 s ahead: as the paper has it, agents never closed in on the player (6).
- **`horde_navigation` searches also while a target moves inside its tile,** at most every 0.2 s (6).
- **From the cut list only slice 8** went by the plan. Hull collision, avoidance, Break Out and Gather are all in.

## Not verified

- **On the phone:** heat over ten minutes, the level bias of 2, repeated runs, and the device tests. The rest was measured on 2026-12-26:
  `docs/evidence/m12-phone/README.txt`.
- **Real mouse and keyboard use of the instance editing.** Plan section 11, slice 2c, lists what a real-input script should cover. Also not run: the older
  scripts in `Tests/RealInput`, although slice 1a changed the lists they click in.
- **How avoidance looks.** Nobody has watched it. Numbers say that agents do not enter walls or stall.
- **The collider outlines and messages in the editor's panels** (slice 4): only what the session hands to the panels is tested.
- **The target scene in a shown window.** All runs were hidden. The plan left one shown run to the user.
- **The pop bound between frames of the tour itself.** It was taken with the camera nearly still, at 640x360.
- **A drag in one set of 20,000 that collides by hull or mesh.**
- **A build from a fresh folder.** The rules of this slice forbid a new Windows folder, because each one can raise a firewall prompt. The working folders were used, with every
  source compiled again.
- **Real art.** Every district here is generated, from simple models.

## Known issues

- **One slow frame of 39 to 57 ms in most runs with levels of detail and a horde,** unexplained. Tours: 44 to 56 ms in six of the seven with levels on, and 13.9 in the one
  by mesh. Of nine 5 s runs, eight had one of 39 to 57 ms, by mesh too, and one 28.5; so mesh does not avoid it, as slice 6's entry could be read. In the navigation runs the update
  took 0.4 to 0.6 ms of it; the rest is building and drawing the frame. With levels off the worst was 14.5 ms with navigation (24.6 without), and without a horde 8.6 and 11.2.
- **The mean frame rate rose during slice 6 and nobody knows why:** 136 to 137 fps before its review, 170 to 173 after, with the same p95 and the same horde cost. The GPU's
  mean frame was 6.0 ms then and 5.1 now. The target is met by either.
- **Three opens of a 20,000-entity scene missed the 250 ms** while slice 1d was made: 298 and 355 ms with the final engine code, 411 before the last change. Every part of those runs was
  slow, also code the slice does not touch. Cause not identified; other load is suspected. The test asserts the time, so it can fail that way again.
- **Timed tests can fail while other programs keep the PC busy** (slice 3 saw it in six of ten earlier runs).
- **An older bug, not touched:** a kinematic body whose scale changes in the tick after it was swept is built anew with the sweep's velocity and coasts one tick
  too far (`ScenePhysics::Impl::build`, `keep_velocity`).
- **The first frame of Play** still costs more the larger a scene of separate entities is, about as n^1.5: 164 ms at 20,000, 1,932 at 98,000 (5800X / 3080). Not attributed.
- **Scenes of separate entities stay slow to draw:** 20,000 give 16.7 to 20.8 fps on the tour (5800X / 3080). Use instance sets.
- **A frame after a change of structure** at 20,000 entities takes 63 to 65 ms in the editor instead of 36 to 38 (5800X / 3080).
- **Adding or removing one placement of a very large set** costs the next frame 4 to 5 ms at 20,000 and about 15 at 65,000 (5800X / 3080).
- **`lod.count 3` gives the district one switch a model,** not two: its middle levels are never the right choice.
- **The horde knows one flat ground.** A door that moves blocks where it stood at the start. Cells of 0.5 m close gaps under about 1.1 m. A spawner inside a closed `mesh` model keeps its
  agents there.
- **A query that hits a set names the set,** not the placement.
- **The root `README.md` is old:** it describes Milestone 6 (616 tests, scene versions 1 to 7). It was not in this slice's list and was left.

## Decisions left for the user

1. **Push `milestone-12`, and merge.** Both need your approval. It is built on `milestone-11`, which waits for its merge into `main` too.
2. **Criterion 16's arrival.** Proposed: "of 500 agents that start 15 to 55 m of street from the player and fall when they attack, 95 % attack within 60 s;
   from anywhere on the district, all within 300 s". Measured: 100 % and 100 %. As it is worded it cannot be met: agents walk 66 to 96 m in 60 s and start up to 325 m away.
   **Recommended: accept it.**
3. **The cost of an agent with `avoidance 0`.** Proposed: within 30 % from 500 to 4,000, instead of 20. Measured: +21 %. **Recommended: accept it.**
4. **Play start by mesh with a horde.** Proposed: 600 ms at 20,000 pieces of 454 triangles, or the advice to use `box` or `hull` for what a horde walks round. For large models by mesh without a
   horde (about 890 ms) there is no proposal yet; building their meshes on several threads, or keeping them, would be the way (reasoned). **Recommended: the advice, and no more work until a real level needs it.**
5. **Triangles with shadows** (2.65 to 2.95 against 3). **Recommended: accept it,** as triangles are not what limits this scene, and look again with real art.
6. **A dragged frame at 20,000 separate entities** (36.7 ms against 33). **Recommended: accept it,** as instance sets are the way to such scenes.
7. **Whether the district should use levels of detail at all,** since drawing gets 5 % slower with them and the run with a horde faster. **Recommended: leave them on, and decide on the phone.**
8. **The phone's budget.** Proposed from the measurements: 6,000 pieces, 150 agents, 16 skinned, no shadows, drawn at half resolution, 30 fps (measured
   32.6, lowest 10 s 30.5). **Recommended: accept it for this phone,** and look at cheaper shadows before a real game needs them.
   **Accepted by the user on 2026-12-26.** Since Milestone 13's slice 4 it is what `district_apk` does when it starts with no extras (a `phone_graphics` line in its
   `Game.project`), measured again there: `docs/evidence/m13-phone/README.txt`.
9. **A real-input test of the instance editing,** when the desktop is free: a new script, from slice 2c's list. And one shown run of the target scene, if you want to see it.
10. **When slices 5 and 7 come back.** Slice 5 needs a Houdini export sample or your word on its conventions.
11. **`CLAUDE.md`.** The additions below were not made, as the file is yours.

### Additions to `CLAUDE.md`, ready to paste

In "What this is", instead of the current milestone's sentence:

```
Milestones run in order; the last finished one is Milestone 12 (district-scale levels: instance sets, levels of detail, horde
navigation in tiles; `docs/MILESTONE_12_REPORT.md`).
```

In "Layout":

```
| `Engine/Horde` | Crowds simulated as one group, plain C++: the whole flow field, or with a `horde_navigation` behavior the field in tiles (`flow_tiles.h`) with ORCA avoidance (`orca.h`) |
| `tools/district` | `generate_district.py` writes large scenes to measure (up to 99,000 pieces); `phone_district.py` writes the project of `district_apk` |
```

In "Build (Android)", to the APKs:

```
`district_apk` (Milestone 12) packs districts of 2,000 to 20,000 pieces, generated into the build folder; intent extras
`autopilot`, `scene` and `skinned` measure it (`docs/PLAYER.md`; steps in `docs/evidence/m12-phone/README.txt`).
```

In "Tests":

```
- `headless_tests.reference_json_unchanged` and `engine_core_tests` compare the games' JSON and every `.scene` in the repository with
  `docs/evidence/m12-baseline/`, byte for byte. Make a reference again only when an output changes on purpose. A new `.scene`
  needs a reference, or a line in `reference_scenes/not_compared.txt`.
- Time things with nothing else running: hidden 1080p `engine_player --hidden --perf-run <s> --perf-ticks 3600 --perf-log <file>`, editing with
  `engine_editor --hidden --perf-run <s> --perf-edit [--perf-drag <entity> [--perf-drag-instance <n>]]`. Write the CPU and GPU beside every number.
```

In "Content formats", after `INSTANCES`:

```
A set's pieces collide as its record says (`none`, `box`, `hull`, `mesh`). `BEHAVIOR <id> horde_navigation 5 tile 16 cell 0.5 avoidance 1
area_x 0 area_z 0` on one entity gives the scene's horde the tile field (large levels).
```

In "The editor":

```
- A commit path added to `Scene` must tell `Scene::watch` what transforms it changed, or physics and interpolation miss it.
  Commands commit in place (`Scene::commit_structure`); only `ReplaceScene` commits the whole scene. Many new entities are one `CreateEntities`.
- Instances have no ids: a removal renumbers the ones after it. Code that keeps indices follows the commands, as `EditorSession` does.
- Never ask `ScenePhysics::diagnostics()` every frame (1 ms at 20,000 pieces); `body_count()` is free.
```

In "Working rules", the branch: `milestone-12` instead of `milestone-11`.

## Build and test results

| | Result |
|---|---|
| Windows, `build-m8-windows-msvc-release`, GNS on | 297 steps after 315 sources, headers and materials were touched; exit 0, 0 warnings |
| Android, `build-m8-android-arm64` | 266 steps after the same touch; exit 0, 0 warnings. The review then changed `android_main.cpp`: 5 more steps, 0 warnings. `ThirdPerson.apk` 20,121,230 bytes, `PhysicsShooter.apk` 36,718,223, `DeadSignal.apk` 31,151,766, `District.apk` 27,444,881. None installed or run |
| CTest, `-j 8` | 100 % passed, 0 failed of 1,191 (979 at the end of Milestone 11), GNS tests included |
| Reference JSON | all eight cases the same as before the milestone's slices |
| Device tests, real input, fresh folder | not run |

Tests by slice: 1,043 (0), 1,063 (1a), 1,074 (1b), 1,076 (1c), 1,077 (1d), 1,080 (2a), 1,092 (2b), 1,126 (2c), 1,146 (3), 1,164 (4), 1,191 (6 and 9).
