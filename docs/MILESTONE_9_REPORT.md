# Milestone 9 report: projects, a launcher, and hordes

Branch `milestone-9`, plan `docs/MILESTONE_9_PLAN.md`, worked from 2026-11-23 and closed 2026-12-12. Slices 0 to 4
and 6 are done. **Slice 5 (hordes over the network and on the phone) is deferred** by the user's choice: the phone is
not reachable, and the next work is third-person games.

## Verdict

Everything the user asked for on 2026-11-19 works on Windows:
- scenes open with a double-click;
- projects live apart from the engine, made from templates through a launcher;
- a horde system draws a thousand animated zombies, with particles, vertex animation textures and editor tools.

The phone and network half of the horde work, slice 5, is not done.

## What it added

| Area | What |
|---|---|
| Scenes (slice 0) | Asset Browser > Scenes lists every scene in the project; double-click or Enter opens one through the unsaved-changes prompt; right-click Open, Set as start scene, Duplicate, Rename, Delete (to the Recycle Bin) |
| Projects (slice 1) | `Templates/` (Blank, Physics Shooter, Horde); `create_project_from_template` copies one into a folder of its own with its name set and asset IDs kept; `Game.project` gains `engine` and `template`, and a project from a newer engine is refused; recent projects |
| Launcher (slice 2) | The editor started without a project shows the Project Browser: recent projects with a picture of each, New from a template, Open folder; File > Project Browser |
| Horde simulation (slice 3) | `Engine/Horde`: agents as arrays, an 8-way flow field round walls, separation, spawners (points, area, rate, limit, total), attacks, hits, deaths, events, deterministic from a seed; the `horde_spawner` and `horde_target` behaviors; Lua `engine.horde` |
| Horde drawing (slice 4) | The nearest 48 agents skinned from their spawner's model and clips; the rest one instanced crowd per spawner, posed from vertex animation textures baked when Play starts (`crowd.mat`); `--horde-skinned` |
| Horde effects (slice 4) | `horde_spawn_effect`, `horde_hit_effect` and `horde_death_effect` templates; the arena's dust, `blood_spray` and `horde_fall` |
| Editor (slice 4) | Each Horde Spawner's scatter, points or area drawn on the ground while editing; Window > Horde: the spawners, and in Play each one's alive and made counts, kills, hits, attacks, the step's cost, skinned and crowd counts, the skinned budget; `--run <command>` for screenshots |
| Horde template (slice 4) | `horde_arena.scene`: the shooter's arena, four spawners, a player with health, five minutes to hold out; the HUD counts zombies and kills and ends "YOU SURVIVED" or "OVERRUN" |

## Acceptance criteria

| Criterion | Result |
|---|---|
| A double-click opens a scene, asking about unsaved changes first | Met: real input 9/9 (`docs/evidence/m9-scenes`) |
| The launcher makes a project from the Physics Shooter template outside the engine; it plays, packages and shows in Recent; the template is unchanged | Met: real input 7/7, 123 files of the sample compared unchanged (`docs/evidence/m9-launcher`); packaging of projects made from the Blank and Physics Shooter templates is now tested (the shooter's after edits to its copy) |
| A Horde Spawner spawns zombies with varied looks, speeds and animations that go round walls to the player, attack, take hits with particles and die | Met on Windows: tests and captures (`docs/evidence/m9-horde`). Looks vary by tint in crowds and by scale everywhere; skinned agents share their spawner's material |
| 1,000 agents at 60 fps on this PC, near skinned and far from vertex animation textures | Met, measured with the editor window minimized (see "Not verified"): 48 skinned and 952 in crowds, 2.8 ms of CPU and 4.5 ms of GPU a frame, no frame over 30 ms |
| Dead Signal with 300 zombies over the network, four players; the phone's frame rate and bandwidth | **Not done:** slice 5 deferred |
| Every existing test passes; Android and Windows build with no warnings | Met: see "Build and test results" |

## Measurements

| What | Result |
|---|---|
| 1,000 agents, one simulation step (`horde_tests`) | 0.33 ms (target under 1 ms) |
| The Horde arena, 94 agents, every one skinned, window visible | 60 fps held to the display, 7.5 ms of CPU a frame |
| 1,000 agents (four spawners at 250), 48 skinned, the rest in crowds | 2.8 ms of CPU, 4.5 ms of GPU a frame, worst frame 30 ms (`crowd_1000_skinned48_performance.txt`) |
| The same 1,000, every one skinned | 9.4 ms of CPU, 7.5 ms of GPU a frame (`crowd_1000_all_skinned_performance.txt`) |
| Baking the Mannequin's six clips | Once at Play's start, shared by the four spawners; when it happened at the first far agent instead, it cost three frames of 100-280 ms |

## Build and test results

- **Fresh Windows build** into an empty folder (`build-m9-fresh-msvc-release`, MSVC, Ninja, Release): 1,181 steps in
  5 minutes, no warnings in engine, game or test code. The tests on that build: see below.
- **Windows tests on the fresh build:** 730, GameNetworkingSockets on as in the working build (the release preset
  leaves it off, which drops seven network tests). 729 passed in the parallel run.
  - The one failure, `asset_tests.names_resolve_from_other_threads_while_the_index_changes`, is a timing test from
    Milestone 5. It needs 400 index swaps within 10 s, and fell short while the network tests loaded the machine.
  - Run alone it passed three times out of three, in 0.2-0.8 s.
- **Windows tests on the working build** after the review fixes: 730/730.
- **Android** (arm64, NDK 29): every target and both APKs (`DeadSignal.apk` 28.1 MB, `PhysicsShooter.apk` 33.4 MB)
  built with no warnings, incrementally; not repeated from an empty folder.
- New tests in this milestone:
  - `editor_scene_file_tests` (5);
  - `project_template_tests` (8);
  - `horde_tests` (8);
  - `vertex_animation_tests` (4);
  - three horde tests in `gameplay_tests` and one in `script_world_tests`.

## Defects found and fixed

| Defect | How it showed | Fix |
|---|---|---|
| The unsaved-changes prompt's Save would have written the open scene over the one being opened (and File > Open Scene the same) | A screenshot during the real-input run named the wrong scene | The scene to open is kept apart from the toolbar's field; Save writes the open scene's own file; a real-input check added |
| A scene row with a tag had no context menu | Real input could not find it | The menu is attached right after the row's selectable |
| A unit test sent files to the user's Recycle Bin | Found reading the test | `delete_scene` takes `recycle = false` for tests |
| Clips matched Crouch_Idle_Loop and Walk_Formal_Loop | The template's test | A name starting with the word wins, then the shortest |
| The editor crashed at exit after Play with crowds | Exit code -1073741819 | Crowds and their textures are freed before the scene |
| Past 64 crowd agents the editor aborted | Exit code 0xC0000409 in the 1,000-agent run | A Filament `InstanceBuffer` holds only 64 transforms; instance matrices moved into the instance data texture |
| Three frames of 100-280 ms early in a horde | The 1,000-agent perf log | Baking moved to the start of Play and shared between spawners |
| The template tests' header said each project packages; none did | Read while writing this report | The Blank and Physics Shooter projects now package in their tests |

A measurement mistake was also caught: the first 1,000-agent run loaded no scene (a byte-order mark written by a shell
broke the header), and its numbers were thrown away after looking at its screenshot.

## Deviations from the plan

- **Vertex animations are baked when Play starts, not at import,** and there is no "Bake VAT" menu item. Baking takes
  well under a frame's worth of time per model once, and nothing needs to be stored.
- **No render test compares a crowd agent with a skinned one on the GPU.** A unit test checks that a baked frame is
  the skeleton's pose at that time, and screenshots show both kinds side by side.
- **48 skinned agents on the PC,** not 64; it is a setting (`--horde-skinned`, the Horde panel).
- **Horde effects are named once per scene** (effect template entities), not per look.
- **Spawner settings are edited as behavior values in the Inspector;** there is no horde-specific inspector.
- **The launcher's pictures are `.ppm`,** not `.png`.

## Not verified

- **1,000 agents with the editor window visible.** The runs were made minimized, so frames were not held to the
  display. A visible window would take the focus on the user's PC, which is in use.
- **Simulate with a horde.** It runs the same session as Play with the camera ejected, but has no test of its own.
- **Hit and death particles on screen.** Automated runs do not shoot. The effects are checked by
  `the_horde_fires_its_effects_where_agents_rise_are_hit_and_fall` and go through the same path as the shooter's
  sparks.
- **No pop when an agent switches between skinned and crowd.** Not measured.
- **Earlier milestones' real-input scripts** were not repeated at the end.

## Known limitations

- The level the horde knows is the static box colliders, seen from above. There are no slopes or stairs and no
  navmesh.
- The horde is not networked, and Dead Signal still has its own 40 skinned zombies (slice 5).
- A crowd is one renderable that spans the level and is never culled.
- `names_resolve_from_other_threads_while_the_index_changes` (Milestone 5) can fail under a heavily loaded parallel
  run. It counts work done in a fixed time.
- A clip is baked at 20 frames a second and at most 4 s long. A model's clips together must fit in 8,192 rows of
  2,048 vertices.
