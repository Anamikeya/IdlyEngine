# Milestone 11 report: the animation graph

Branch `milestone-11`, plan `docs/MILESTONE_11_PLAN.md`. Work ran from 2026-12-14 (draft plan `efdebb3`, approved the
same day as `8e303db`: every decision on its recommended option) and closed on 2026-12-14. Slices 0 to 11 are done.
Nothing on the plan's cut list was cut. **Three checks were not made or only partly made:**
- The phone (a Xiaomi, paired on 2026-12-16 after the milestone closed) ran the device tests and started all three
  APKs, but it refused every synthetic touch from adb, so no game got past its title screen and the touch controls
  were never tried on it by the checks (`docs/evidence/m11-phone/`). The user then played it by hand on the phone
  the same day and reported "played it works"; nothing of that play was recorded.
- No gamepad was on hand.
- Claude Code was started from an `--mcp-config` file, not set up the way `docs/MCP.md` describes.

## Verdict

All four tracks of the plan work on Windows:
- **The animation graph.** The Third Person Mannequin is animated by `Character.animgraph`, a plain-text graph of states,
  transitions and a synced 1D blend space, fed by the character mover in the same tick. `CharacterAnimation.lua` no
  longer picks clips. The recorded walk still reaches the goal. Claude Code read, checked and changed the graph through
  MCP by itself, and the change showed in Play.
- **The shooter's player.** The Physics Shooter's player moves on `CharacterMover`. It climbs a 0.35 m step and walks up
  a 45 degree slope. The game is still won through `game_input`. With real keys and mouse, the shooter's acceptance
  script and the Milestone 6 vault script pass on the kinematic player.
- **Drawing between ticks, and the camera.** Skinned poses, ragdolls, horde agents and emitters are drawn between their
  tick states, and a run drawn so is identical tick for tick to one never drawn. Lua turns, swaps, zooms and retargets
  the third-person camera through `engine.camera`.
- **Touch.** Touch controls give a game its own named actions and axes. This is checked by tests on Windows only.

The Milestone 10 checks that were still open are made:
- the template walked to the goal with real keys;
- the editor's busy wait held against a real drag;
- `engine_editor --project` opening the project's level with nothing in Undo History.

## What was built

| Slice | Commit | What |
|---|---|---|
| 0 | `7ff69e0` | GNS clients connecting to a loopback address bind loopback. `cmake/thirdparty/gns_loopback` builds a patched copy of GNS's socket thread at configure time (`resources` untouched). New test `gns_client_to_loopback_binds_only_loopback` |
| 1 | `9a8c075` | The `.animgraph` asset. Type, parser, writer and checks in `Engine/Assets/src/animgraph.cpp`. Every parse error names its line. Caps on states, transitions, parameters, points and conditions. The asset database loads, creates, saves and reloads graphs. `assets_list` can filter on `animgraph` |
| 2 | `f2e5b0d` | The graph in `AnimationSystem`: a fade stack of up to three states with no pop when a fade is interrupted, 1D blend spaces with one synced phase, parameters, triggers, transitions in file order, status, clip events from the reported clip only, `play` on a graph animator. Animators without a graph run the old code unchanged |
| 3a | `e7d5343` | `ANIMGRAPH <id> <graph ref>` in scenes. Still version 8, and a scene with no graph is byte for byte as before. Graphs are cooked into packs. A Graph field in the Inspector and in MCP `entity_get`/`entity_set`. Graph problems are shown for as long as the graph is bound. `game_state` lists `content_problems` |
| 3b | `645e483` | The character feed: `speed`, `vertical_speed`, `grounded` and `air_time` reach the graph in the tick the character moves. Lua `set_param`, `trigger`, `param`, `anim_state`, with stubs. An `animators` array in the headless state and in MCP `game_state` |
| 4 | `a4a4041` | Third Person on `Character.animgraph`: idle, a move blend space (Walk, Jog, Sprint), jump start, loop and land, and roll on a trigger. Graphs open in the Script Editor, which colours them and checks them as you type. A Graph block in the Animation panel shows the state, the fade stack, the parameters and the transitions. MCP `script_read`, `script_check` (new `model` argument, `missing_clips`) and `script_write` take graphs. `asset_assign` gives a graph to an Animator |
| 5 | `017a718` | A kinematic path in the `player` behavior on a `CharacterMover`, with its setup check and seven new mover keys. `CharacterMover::teleport` and `turn` off. `ScenePhysics::place` for the respawn. The dynamic path is unchanged |
| 6 | `21a685d` | The sample's player body switched to kinematic. The Physics Shooter and Horde templates and the shooter APK follow, because they use the sample. Every test of the plan's list passed unchanged on the first run |
| 7 | `5582312` | `blend_poses` and `AnimationSystem::drawn_pose`, ragdolls' previous poses, `HordeDrawing` (agents lerped by id; new, teleported and clip-changed agents snap), emitters on drawn entities, `PlaySession::frame_view()`. The editor and the player draw from it. Headless state hashes are unchanged |
| 8 | `764859e` | `engine.camera` (14 functions, in degrees). `ThirdPersonCamera::set_angles`, `set_distance` (capped at 1000 m), `Game::set_third_person_target` |
| 9 | `0e6a1db` | `CommandBus::clear_history`. `EditorSession::open_startup_scene`: `--project` alone opens `Game.project`'s `start_scene` with an empty history. The elevated-editor message in the discovery file and from the relay. Docs on ids not being reused. Longer wall-clock waits in the MCP tests |
| 10 | `b07a2ec` | `TouchFingers` moved out of the Android host. `ScreenTouch` and `Device::Screen` in `InputMap`. `touch_controls.h`: layouts, `touch_stick`/`touch_look`/`touch_button` lines in `Game.project` (engine release 11), a layout made from the bindings when there are none, the shooter's layout as before. Headless `touch` and `stick` statements. The Android host on the game's own map. `third_person_apk` |
| 11 | (this report) | Real input (four scripts, one new: `Tests/RealInput/milestone11.ps1`), Claude Code end to end, the final Windows and Android builds, this report |

Plan section 8 has each slice in detail, with its review fixes.

## Decisions the user took

From the approval of 2026-12-14 ("Approve all (Recommended)").

| Decision | Taken |
|---|---|
| 1. Where the graph runs | In `AnimationSystem`, with states, transitions and 1D blend spaces |
| 2. How graphs are edited | As text (Script Editor, MCP's script tools), plus an Inspector field and a Graph block. No node editor, no new dependency |
| 3. Scene record | A new `ANIMGRAPH` record, version kept at 8 |
| 4. Hit reactions on graph characters | `play` still plays a clip; the graph takes the character back through an `any` transition or `set_state` |
| 5. The shooter's player | A second, kinematic path in `player`, with the sample, its templates and the APK switched to it. The dynamic path is kept |
| 6. Touch controls | `touch_*` lines naming the game's own actions and axes; the shooter's layout kept; engine release 11 |
| 7. MCP extras | Left for later |
| 8. What only the user can make possible | The CLI was signed in (done). No gamepad. The phone was paired on 2026-12-16, after the milestone closed; it refuses synthetic touches from adb, so only start-up and the device tests were checked on it |

## Acceptance

| Criterion (plan section 7) | Result | Evidence |
|---|---|---|
| The Windows build in the working folder finishes with no warnings | **Pass.** The final build had no work to do, so to get a real count all 280 of the engine's own C/C++ files (Engine, Tests, Games, Samples, Templates) were touched (time stamps only) and rebuilt: 250 steps, exit 0, 0 warning lines | `docs/evidence/m11-builds/windows.txt` |
| The Android build finishes with no warnings | **Pass.** Rebuilt after the same touch: 183 steps, exit 0, 0 warnings. All three APKs built: `ThirdPerson.apk` 19,285,273 bytes, `PhysicsShooter.apk` 35,865,882, `DeadSignal.apk` 30,303,521 (the same sizes as slice 10). Slice 10's first Android build had 64 warnings from slices 7 and 10; they were fixed there, with no value changed | `docs/evidence/m11-builds/android.txt` |
| Every existing test passes, none removed or weakened | **Pass.** 979/979 (`-j 6`, GNS tests included) before and after the rebuild. Two kinds of existing check were changed, neither weakened. (1) Slice 7: one check in `editor_animation_tests` now expects the frame drawn between ticks (tick 29 of 60, same tolerance); the tick's pose is still checked, on the animator. (2) Slice 9: longer wall-clock pipe waits (2 s to 10 s) and a 180 s CTest timeout in the MCP tests; every check is as it was. Other existing tests were restructured or extended with their checks kept: slice 5 moved seven `gameplay_tests` and two `scripted_behavior_tests` cases into shared bodies that still run for the dynamic player under their old names and again for the kinematic one under new names; `project_template_tests` and `play_parity_tests` gained checks | `docs/evidence/m11-builds/windows.txt` |
| The Mannequin is animated by `Character.animgraph`, through a blend space whose points share one phase; it jumps, lands and rolls; `CharacterAnimation.lua` picks no clips; the recorded walk reaches the goal | **Pass.** `animation_tests` covers blend-space weights and synced phase. `project_template_tests`: the recorded walk reaches the goal, and the reported states are `idle`, `move`, `jump_start`, `jump_loop`, `land` and `roll`, with the graph in charge on every tick and no played clip. All eight clips and a crossfade are seen. A Roll pressed as the last one ends still shows its roll. The script only fires the `roll` trigger and keeps its own timer. Cost: 0.011 ms a tick for animation, against 0.008 ms with the M10 script | 979/979 above; `docs/evidence/m11-animgraph/` |
| An assistant can read, check and change a graph through MCP, and the change shows in Play | **Pass.** Test: `editor_remote_tests` `script_tools_read_check_and_write_animation_graphs_and_play_shows_the_change`. Claude Code also did it by itself: it found the graph through `entity_get` and `asset_info`, read it, checked it against `models/Mannequin.glb` (no missing clips), changed `state idle clip "Idle_Loop"` to add `speed 0.5`, checked the new text and saved it. In Play, `game_state` showed the idle clip at 0.7667 s at tick 92 and 1.2667 s at tick 152: half speed. Headless, outside the editor, 120 idle ticks gave clip time 1.0 on the saved project and 2.0 on an untouched copy | `docs/evidence/m11-mcp/claude-code-2026-12-14/` (`Character.animgraph`, `headless_idle_*.json`) |
| The shooter's player climbs a 0.35 m step and walks up 45 degrees; the shooter is still won through `game_input` alone | **Pass.** `gameplay_tests`: `a_kinematic_player_climbs_a_35_cm_step_keeping_its_rotation` and `a_kinematic_player_walks_up_45_degrees_and_not_up_50`. Also `sample_player_moves_on_a_character_mover` and `horde_arena_player_moves_on_a_character_mover`. The MCP bot in `editor_remote_tests` still wins the sample | 979/979; `docs/evidence/m11-shooter/` |
| ... the real-input acceptance steps (walk, wall stop, jump) pass | **Pass.** `shooter_acceptance.ps1`, all 26 steps in attempt 4. Step 3, WASD: W dz -2.58, S +2.58, A dx -2.58, D +2.58. Step 5: stopped at z 15.655 (the wall face is at 16; the capsule radius is 0.35). Step 6: rest 1.58, peak 2.95, landed 1.58. Chain target destroyed, the game won with 11 s left, then lost. Stop gave back the same bytes | `docs/evidence/m11-realinput/shooter_acceptance/` |
| ... and `milestone6_shooter.ps1` (the shut gate stops the player) | **Pass.** 14/14. The shut gate stopped the player at x -16.005 (the gate face is at -16.35). The gate slid open to z 15. E paid out once (score 300 to 600, time 73.78 to 93.25). Won, restarted, lost, 0 script errors | `docs/evidence/m11-realinput/milestone6_shooter/` |
| At 144 Hz, skinned characters, ragdolls and horde agents are drawn between their tick states, and a run drawn so is identical to one never drawn | **Pass.** `runtime_tests` (`interpolation_tests.cpp`): joints, ragdolls, agents, emitters, and `drawing_poses_ragdolls_the_horde_and_emitters_changes_nothing_the_run_does`. `play_parity_tests`: the editor and the player draw the same poses and crowds. The headless JSON of the sample, the horde arena and Third Person is byte for byte unchanged by the slice | 979/979; `docs/evidence/m11-interp/slice7_headless_unchanged.txt` |
| A script can turn the third-person camera, swap its shoulder and change its distance through `engine.camera` | **Pass.** `script_world_tests` (`scripts_turn_zoom_swap_and_retarget_the_third_person_camera` and four more) and `third_person_camera_tests`. The stubs match (`script_stub_tests`) | 979/979 |
| With touch input fed in tests, Third Person rolls, swaps the shoulder and walks at half speed on half a stick; the shooter's layout is unchanged | **Pass.** `project_template_tests` `by_touch_the_third_person_template_walks_at_half_speed_...`: 4.050 m/s at 0.9 of the stick and 2.025 at 0.45; ROLL enters `roll`; SHOULDER swaps the side. `touch_controls_tests` `with_no_input_lines_the_layout_is_the_recorded_host_layout`: the buttons, places, radii and labels are as the host had them. **But** the shooter's stick now works differently: it is analog, where it used to be digital. See Known issues | `docs/evidence/m11-touch/touch_tests.txt` |
| On the phone, if it is paired, the Third Person APK plays | **Partly verified.** On the Xiaomi (1640x720), 2026-12-16: it starts and draws its level and the skinned character behind the title screen at 59.8-59.9 fps (32.0 fps in the first 10 s, while loading; first frame after 4248 ms). **Playing it is not verified:** the phone refuses synthetic input from adb (`INJECT_EVENTS`; Xiaomi's "USB debugging (Security settings)" was not turned on, as it is a phone setting), so the tap on Play did not reach the game; a shot 3 s later is still the title screen. Half and full stick, ROLL, SHOULDER, the look drag, the touch layout in play and the frame rate in play were not tried. Device tests: 598 passed, 2 failed (below, Known issues). **Afterwards the user played it by hand on the phone** (2026-12-16) and reported "played it works"; that is the user's word, with no capture, log or frame rate from it | `docs/evidence/m11-phone/` (`phone_checks.txt`, `thirdperson_logcat.txt`, `tp_01_start.png`, `tp_02_playing.png`, `device_tests.txt`) |
| `engine_editor --project <Third Person project>` opens its level with nothing in Undo History | **Pass.** `editor_workflow_tests` (seven start-up cases). Real input, step 1 of `milestone11.ps1`: 30 entities as in `level.scene`, no cube, not dirty, history 0/0; `editor_status` names `Scenes/level.scene`; the Undo History panel shows only "(Start)" | `docs/evidence/m11-realinput/milestone11/` (`real_input_results.txt`, `m11_02_undo_history_empty.png`) |
| With real keys, the Third Person template is walked to the goal (`milestone11.ps1`) | **Pass**, 17/17 in the final run. Real keys only: W the whole way, Space, Shift and C. It reached the goal in 11.9 s, at z -54.28, widest \|x\| 0.00 m, highest y 2.00 m (the 2 m ledge). The jump rose 1.20 m; speed with Shift held was 6.67 m/s; the roll was pressed. "Goal reached", game won, 0 script errors. Stop gave back the level unchanged | same folder, `m11_04` to `m11_09` |
| ... and the editor's busy wait holds against a real drag | **Pass.** (a) A gizmo drag held 1.00 s: `editor_status` said busy, the `entity_create` sent during the drag was not answered while the button was down, and it ran 0.01 s after release as the step after "Move Step 0.2 m". (b) A drag held 3.52 s: the call was answered "busy" at 2.05 s with the button still down, and nothing was created. All of it was undone through MCP, and the editor closed with no prompt | same folder, `m11_10` to `m11_13`, `relay_transcript.txt` |
| Dead Signal still builds for Android and passes `dead_signal_tests` | **Pass.** `DeadSignal.apk` built, and `dead_signal_tests` passed 16/16 on Windows and 16/16 on the phone. On the phone it reaches its menu at 59.8 fps (Play alone, Host a game, Join a game, Quit). Its touch on a phone is **not verified** (no touch could be sent); nothing was hosted or joined | `docs/evidence/m11-builds/`, `docs/evidence/m11-phone/` |
| If the CLI is signed in: Claude Code, set up as `docs/MCP.md` says, extends the Third Person level and wins it, choosing its own calls | **Pass, with a different set-up.** CLI 2.1.346, signed in. It ran against a hidden editor on a fresh template copy, with only the `gameengine` tools allowed, and chose all 66 calls itself. It made `Yard Platform 1 m`, `Yard Ramp 27` and `Corridor Door`, the door with a new `Scripts/Door.lua` (checked before it was written). It changed the graph (above), played, opened the door, reached the goal (`won`, "Goal reached", 0 script errors), captured the view and saved. Undo history is exactly its three steps. The saved project, played headless with `Tests/walk_to_goal.txt`, also wins, with the door open. Not as `docs/MCP.md` says: the relay came from an `--mcp-config` file, not `claude mcp add` or the template's `.mcp.json` | `docs/evidence/m11-mcp/claude-code-2026-12-14/` |
| If a gamepad is on hand: the template is walked with it once | **Not verified.** No gamepad was on hand. Pads are tested with synthetic state only (`input_tests`, the template's pad bindings) | |

## Slice 11 in detail

### Real input

All four scripts ran against `build-m8-windows-msvc-release`, through `InputDriver.psm1` with its focus and idle
guards. They found no engine defect and needed no engine change. Several attempts stopped because the desktop was in
use; each stop exited with code 2 as designed. Later runs were started by a scratch wrapper (not committed) that waited
for 120 to 180 s of idle, unlocked desktop before it ran the script, unchanged. No firewall prompt or other dialog
was seen.

| Script | Result | Attempts |
|---|---|---|
| `Tests/RealInput/milestone11.ps1` (new) | 17/17 | 3. The first stopped at its first click ("The cursor moved without this driver"), after 3 passing checks; its closing check (the template unchanged) also passed, "4 of 4 passed; the run stopped early". The second passed 17/17. The third also passed 17/17, after the script fix below, and is the evidence |
| `Tests/RealInput/shooter_acceptance.ps1` | all 26 steps | 4. Attempts 1 and 2 stopped on focus loss, attempt 3 on cursor movement. Attempts 1 and 2 each also logged one FAIL before stopping: the chain target and Stack Crate 3. Their game logs (not kept) show the player had been moved off the script's line: in attempt 1 the shots from tick 1974 on hit nothing and the next walk went to the other side of the arena; in attempt 2 the player drifted up to 2.5 m sideways and the next shots hit nothing. That fits someone using the mouse or keys, which this script's relative moves cannot detect. The same steps passed in attempts 3 and 4, so they are not counted as defects |
| `Tests/RealInput/milestone6_shooter.ps1` | 14/14 | 1 |
| `Tests/RealInput/editor_ux_phase1.ps1` | 39/39 | 1. It needed no change for slice 9: its scratch project has no `Game.project`, so it still gets the starter cube and its step (history 1/2 after "Ctrl+Z undoes it") |

The results of the stopped attempts are in `docs/evidence/m11-realinput/stopped_runs/`, with each stop's console line
and what the game logs showed in `stop_reasons.txt`.

Fixed in `milestone11.ps1` between its second and third runs: the second run's `relay_transcript.txt` still had the
scratch path. It was in a doubly escaped JSON form (`\\\\` inside each tool's text), which `Hide-Paths` did not cover. The
function now replaces that form first. The final transcript shows `<scratch>` and no user path.

### Claude Code end to end

- **Set-up.** Claude Code CLI 2.1.346, signed in. The binaries were a copy of `build-m8-windows-msvc-release/bin` at
  `b07a2ec`. The project was a fresh copy of `Templates/ThirdPerson/Project`. The editor ran with `--hidden --mcp
  --mcp-dir <scratch> --config-dir <scratch>`. The CLI ran as `claude -p` with `--strict-mcp-config`, only
  `mcp__gameengine__*` allowed and every built-in tool disallowed.
- **The prompt** was M10's prompt plus a new step 4: read the Player's graph, check it against the model, make one
  small visible change, save it, and confirm the change through `game_state` in Play.
- **Run 1 failed when the editor process was lost; no tool was at fault.** The first editor had been started with
  PowerShell `Start-Process`. Claude's first 18 calls succeeded (the last 9 s after the first); the 19th, 64 s after
  the first, and the 3 after it failed with "No editor allows MCP control": the editor had exited in between, with no
  crash record, Windows Error Reporting event or dump. Its discovery file was left behind, so it did not shut down
  cleanly. Run 2's first 21 calls, on an editor started from a Bash background task, made the same reads (the 18 that
  had succeeded and the 2 distinct calls that had failed) and all succeeded. The most likely cause is the tool host
  ending the detached process; this was not confirmed. Run 1 took 23 turns, 81 s and $0.45 (22 tool calls, 4 of them
  failed); its transcript is kept as `claude_code_run_1_editor_lost.jsonl`.
- **Run 2 succeeded,** on a new template copy with the editor started from a Bash background task: 67 turns, 201 s,
  $1.63, 66 tool calls, no permission denials.
  - Calls: `entity_get` 18, `game_state` 9, `game_input` 9, `entity_create` 4, `step` 4, `script_read` 3,
    `script_check` 3, `log_read` 3, `editor_status` 2, `scene_entities` 2, `script_write` 2, `asset_info` 2, and
    `assets_list`, `play`, `viewport_capture`, `stop`, `scene_save` once each.
  - One tool error: the first `entity_create` of the door wrote `SCRIPT Scripts/Door.lua` with no asset id. The tool
    refused it ("An asset is "-" or its 16-digit hex id and quoted path"), and Claude retried with the id, which worked.
- **What it built** (33 entities, the scene not dirty after the save):
  - `Yard Platform 1 m` (31): a 3 x 1 x 3 m box at (-6, 0.5, -53).
  - `Yard Ramp 27` (32): 2.5 x 0.4 x 2.4 m, tilted 27 degrees.
  - `Corridor Door` (33): 1.8 x 3 x 0.2 m, kinematic. Its `Door.lua` slides it up 2.9 m at 4 m/s once the Player is
    within 3 m. In Play it rose from y 1.5 to 4.4.
- **What it did not do.** It did not walk up its own ramp, and said so. The new platform is out of frame in its
  capture. Its report says Jump was pressed "at tick 30"; Play had already run about 60 ticks before its first `step`.
- **Checked apart from its own report.** The saved project, played headless with the template's
  `Tests/walk_to_goal.txt` for 900 ticks, ends `won`. The Player ends at z -58.7, the door at y 4.4 (open), and
  "Door: opening" is logged on stderr (`headless_walk_after_save.stderr.txt`, from a second run with the same JSON). The saved graph differs from the template's only in the idle line.
- **The evidence** was trimmed of the session id, uuids, other system events and the init event's plugin, skill and
  command lists. Scratch paths are replaced by `<scratch>`. The capture's image data stays inside the transcript, as in
  M10.

### Builds

The final builds were at HEAD `b07a2ec`, with no tracked file modified (`docs/evidence/m11-builds/git_state.txt`).
The numbers are in the acceptance table above. No fix was needed.

## Deviations from the plan

- **Graph issues go through the frame's problem list,** not `PlaySession::issues()`. That list only grows, so it would
  repeat a bind's issue for every run. An issue is shown on every frame while the bind stands (3a).
- **`PlaySession::start` binds the scene's animators itself,** so a graph runs from tick 1 in the editor, the player and
  headless runs alike (3b).
- **MCP `entity_set`'s SCRIPT block does not take graphs** (`apply_script`). A graph reaches an Animator through the
  ANIMATOR `graph` field or `asset_assign` (4).
- **The roll needed a one-tick hold.** A Roll pressed on the tick the graph leaves `roll` was spent, and the character
  rolled with no Roll shown. The script now holds such a press for one tick (4, found in review).
  `Tests/walk_to_goal.txt` is unchanged; the slow span the plan feared was not needed.
- **The kinematic player is not one of `Game`'s characters.** `engine.character` cannot steer it, and the third-person
  camera never takes it as its default target. `turn` is a mover setting, not a `character_mover` key (5).
- **A slope of exactly `max_slope` is now walkable** (taken 1e-5 lower). It was not in the plan and it applies to every
  `character_mover` (see "Decisions left for the user").
- **A stick on Move actions** (`touch_stick <side> actions`) was added in slice 10's review, so a game with `Move*`
  actions and no move axes can still walk on a phone. Also `InputMap::screen_retake`: a thumb resting on the stick
  takes the screen back from keys or a pad.
- **The Third Person template's `Game.project` still says `engine 10`.** A project made from it is stamped 11.
- **Claude Code ran from an `--mcp-config` file,** as in M10, not from `claude mcp add` or `.mcp.json`.
- **Nothing on the cut list was cut:** the headless `touch` and `stick` statements, horde and emitter interpolation, the
  Graph block's states and transitions, `engine.camera` in full and the Third Person APK are all in.

## Not verified

- **Anything on the phone that needs a touch.** The phone (Xiaomi 24116RNC1I, 2026-12-16, `docs/evidence/m11-phone/`)
  refuses synthetic input from adb (`input tap` and `input keyevent`: `SecurityException`, `INJECT_EVENTS`; the raw
  adb output was not saved, the title-screen shot taken after the tap backs it). On Xiaomi this needs the developer
  option "USB debugging (Security settings)", a phone setting, so it was left off. Checked on the phone: the device
  tests (598 passed, 2 failed), and that all three APKs start and draw their title screen or menu at about 60 fps.
  The user then played by hand and reported "played it works" (2026-12-16, nothing recorded). Not verified there by
  the checks themselves:
  - the Third Person APK in play (half and full stick, ROLL, SHOULDER, the look drag, the frame rate in play);
  - the new touch controls (layout in play, feel, reach, real multi-touch). Where they should be on this screen is
    predicted in `phone_checks.txt` from `touch_controls.cpp`, not observed;
  - Dead Signal's twin sticks on the shared `TouchFingers`, hosting and joining;
  - the cost of uploading blended bones every frame on the phone (slice 7).
- **That the phone was left with the games stopped and the launcher in front.** Done (force-stop, then the HOME
  intent, as `input keyevent HOME` is refused too), but its `pidof`/`dumpsys` output was not saved.
- **The shooter's stick change on the phone.** The stick is now analog (see Known issues). Tests check the mapping,
  not how it feels. On the phone the shooter starts and draws at 59.8-59.9 fps, but its touch controls appear only in
  play, which could not be reached, so the layout was not captured or compared with `m8-android/slice2_playing.png`
  and the stick and FIRE were not tried.
- **The two device-test failures' causes** (Known issues).
- **A real gamepad.** None on hand.
- **Drawing between ticks on a 144 Hz screen.** The tests step the play session at 144 frames a second without a
  window. Every windowed run on this PC drew at about 60 (`fps_mean 59.929` in the shooter's
  `performance.txt`, 59.99 in `m11-animgraph/`), so nothing drawn between ticks was looked at on a faster screen.
- **The firewall from a fresh build folder.** No new folder was configured (see "Build and test results"), so it is
  still not confirmed that slice 0's GNS patch keeps the Windows Firewall prompt away there.
- **Claude Code set up as `docs/MCP.md` says** (`claude mcp add`, or the template's `.mcp.json` and its approval
  prompt).
- **Claude Code walking up its own ramp.** It built the ramp but did not use it. The headless check takes the template's
  route.
- **The other real-input scripts** that share `InputDriver.psm1` and slice 9's start-up path were not run:
  `editor_ux_phase2` to `phase5`, `editor_workflow`, `milestone5_*`, `milestone6_scripts`, `milestone7_*`. Slice 9
  checked by reading them that their scratch projects have no `Game.project` and so still get the cube.

## Known issues

- **The shooter's touch stick is now analog.** It used to be digital: past 0.35 of a push it held W/A/S/D at full walk
  speed. Now it drives `move_x`/`move_y` through their 0.15 dead zone, so the shooter walks slower unless the stick is
  pushed to the rim. On the phone, `engine.input.held("MoveForward")` is false; scripts should read
  `engine.input.axis("move_y")`. The buttons, places and sprint at the rim are as before. A game whose `touch_stick`
  names its Move actions keeps the digital feel.
- **Two device tests fail on the phone (arm64).** (1) `animation_tests.an_animator_without_a_graph_is_posed_exactly_as_before`:
  its own check (a pose without a graph equals one beside a graph) passes; the comparison with the trace recorded on
  Windows x64 at 1e-6 fails by up to 1.79e-4 (hand_y 0.466899 against 0.467078), growing through the fade and its
  interruption (ticks 41-47). Why arm64 differs is not verified (ozz's different SIMD code on arm64 would fit). (2)
  `remote_tests.json_numbers_are_the_shortest_that_read_back_the_same`: "stod: out of range" reading back
  4.94e-324 (a subnormal) with `std::stod`; that Android's `strtod` flags it is plausible, not shown. The exception
  ends the loop, so `json_number` is shown neither wrong nor right on arm64. Neither test was changed.
- **Dead Signal's menu hint covers part of Quit on a 720 px high screen.** On the phone (1640x720) the hint line
  ("Left thumb moves. ...") is drawn at about y 677, inside the Quit button (about y 606-690)
  (`docs/evidence/m11-phone/deadsignal_01_start.png`). Not fixed.
- **The 45 degree slope tolerance applies to every character.** `CharacterMover` takes `max_slope` 1e-5 lower, so a
  slope of exactly the limit can be walked (Box3D's normal for a 45 degree ramp was a rounding below cos 45). Third
  Person's characters get it too. Its 44/46 and 34/36 slope cases and its recorded walk are unchanged.
- **Run 1 of the Claude Code check lost its editor** (above). The cause is not confirmed and could not be reproduced:
  the same calls on an editor started another way succeeded.
- **Pose blending in model space** shortens a bone slightly mid-tick (about 0.4% at 10 degrees a tick). Nothing showed
  in the real-input runs; it was not measured on screen.
- **The orbit camera is drawn from the tick's yaw,** up to about two ticks behind the mouse (left for later).
- **`play` during a crossfade still pops on animators without a graph.** They keep the two-layer path.
- **Three older real-input scripts write their results with a BOM and CRLF** (`Set-Content -Encoding utf8`):
  `shooter_acceptance`, `milestone6_shooter` and `editor_ux_phase1`. They always have, and they were left as written.
- **The screenshots show the temp folder's path** in the editor's scene field (and in the asset browser in the phase 1
  shots), as earlier evidence does. The text evidence has scratch paths replaced.
- **The real-input evidence is large:** about 44 MB, mostly PNG and JPG.
- Still from Milestone 10: ids are not reused after undo (now documented); the pad is read only while the game holds the
  mouse; the toolbar's scene field does not follow a redone New Scene; `command_run` view toggles save the user's view
  settings; Third Person has no Project Browser picture.

## Decisions left for the user

1. **The dynamic player's unused keys (slice 5).** The plan (2.5) said a dynamic player reports the kinematic player's
   keys "as unused if set". As built, they are reported only when they **differ from their defaults**, because the
   editor adds every key of the `player` template at its default, and reporting any key that is present would flag every
   player added from the editor. A test checks that the template's values are the mover's defaults. **Recommended:
   keep it as built.**
2. **The slope tolerance (slice 5).** Keep `max_slope` taken 1e-5 lower for every `character_mover`, Third Person
   included? **Recommended: keep it.** It is under a thousandth of a degree, and without it a 45 degree ramp cannot be
   walked at a 45 degree limit.
3. **The shooter's stick on the phone (slice 10).** Keep it analog, or give the shooter `touch_stick left actions`
   for the old digital feel? This is best judged on the phone. On the phone (2026-12-16) the shooter started and drew
   at 59.8-59.9 fps, but the stick could not be tried: the phone refuses synthetic touches, and the controls appear
   only in play. **Recommended: keep analog until it is tried on the phone,** by hand or after turning on "USB
   debugging (Security settings)".
4. **Third Person's `Game.project` says `engine 10`.** Bump it to 11 in the template? It changes nothing for a copy,
   which is stamped 11 anyway.
5. **The phone and a gamepad:** the phone is paired, but it refuses synthetic touches. The user played by hand and
   reported "played it works" (2026-12-16). For recorded touch checks, turn on Xiaomi's "USB debugging (Security
   settings)" (it needs a Mi account sign-in) so they can be rerun. Also: fix the two arm64 test failures (Known issues) and Dead Signal's menu hint
   on 720 px screens? Try a pad once if one turns up.
6. **Merging `milestone-11` into `main` and pushing.** Not done; it needs your approval.

## Build and test results

- **Working Windows build** (`build-m8-windows-msvc-release`, MSVC, Ninja, Release, GNS on): 250 steps after touching
  the engine's sources, exit 0, 0 warnings; 979/979 (`-j 6`, 16.76 s) with the GNS tests. No firewall prompt
  appeared.
- **Android** (`build-m8-android-arm64`): 183 steps, exit 0, 0 warnings; `ThirdPerson.apk` 18.4 MB,
  `PhysicsShooter.apk` 34.2 MB, `DeadSignal.apk` 28.9 MB. Device tests on the phone (2026-12-16,
  `docs/evidence/m11-phone/device_tests.txt`): 598 passed, 2 failed; 23 of 25 programs passed (two of those,
  `engine_core_tests` and `engine_renderer_tests`, show no cases on Android, as in M8). `networking_gns_tests` 8/8: its
  ninth case is Windows only.
- **No fresh build folder** was configured this milestone; section 7 asks for the working folder only. So no run from a
  new folder has yet confirmed that slice 0's GNS patch keeps the firewall prompt away there.
- **Real input:** `milestone11.ps1` 17/17, `shooter_acceptance.ps1` 26 steps, `milestone6_shooter.ps1` 14/14,
  `editor_ux_phase1.ps1` 39/39.
- **Tests:** 979, from 875 at the close of Milestone 10 (+104). Count after each slice: 876 (slice 0), 884, 896, 901, 908,
  913, 931, 934, 944, 954, 964, 979. New program: `touch_controls_tests`. The rest are new cases in existing programs,
  mainly `animation_tests`, `asset_tests`, `gameplay_tests`, `runtime_tests` (`graph_feed_tests.cpp`,
  `interpolation_tests.cpp`), `editor_workflow_tests`, `editor_remote_tests`, `script_world_tests`,
  `third_person_camera_tests`, `character_mover_tests`, `project_template_tests`, `headless_tests`, `play_parity_tests`
  and `input_tests`. Tests by label are in `docs/evidence/m11-builds/windows.txt`.
