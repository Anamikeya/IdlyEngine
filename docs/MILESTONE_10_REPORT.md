# Milestone 10 report: an agent toolkit and a third-person core

Branch `milestone-10`, plan `docs/MILESTONE_10_PLAN.md`, worked from 2026-12-12 (plan `af88d07`, approved the same
day) and closed 2026-12-13. Slices 0 to 7 are done; slice 8 is done except its first item. **One acceptance item is
only half checked:** Claude Code itself never ran a model turn against the editor, because the Claude Code CLI on this
PC is signed out. It connected and listed the tools. The same steps were then driven through the real relay by a small
scripted client, and they all passed. That is not the same check: the scripted client's calls were written in
advance (positions, script, the prompt's route), where Claude Code would have had to choose them.
**Checked after the merge (2026-12-14):** once the user signed the CLI in, Claude Code ran the same prompt against a
hidden editor and did the whole task itself (see "Claude Code run, 2026-12-14" below).

## Verdict

Both tracks of the plan work on Windows:
- an MCP client can work in the user's open editor through `engine_mcp.exe` and 31 tools: read and change the scene
  as undo steps, write scripts, play with its own input, read the game's state and capture the view (checked with a
  scripted client; Claude Code connected and listed the tools but did not run a turn);
- `engine_player --headless` runs a game for a set number of ticks from recorded input and writes its state as JSON,
  the same every time;
- the Third Person template plays: the Mannequin on a character mover walks, jogs, sprints, jumps and rolls over steps
  and slopes, with an orbiting camera on a spring arm that keeps out of walls (checked with recorded input; with real
  input only the mouse orbit was checked).

Not done: Claude Code's own run (it needs a sign-in, see "Not verified"), a real gamepad, and anything on the phone
(no phone was reachable; both APKs build).

## What was built

| Slice | Commit | What |
|---|---|---|
| 0 | `b32f15f` | `CLAUDE.md` at the root; `tools/msvc.cmd` and `tools/android.cmd`; `docs/lua/engine.lua` (LuaLS stubs for every binding) and `script_stub_tests`, which compares them with the live bindings both ways; `script_error=<script>:<line>: <message>` lines in both game logs |
| 1 | `4e5e7d1` | `engine_player --headless` with `--scene`, `--ticks`, `--input`, `--state`, `--state-every`, `--capture`, `--capture-tick`: one fixed step a tick, no wall clock, errors on stderr with exit code 1; the input file format; the state JSON; `Engine/Remote` starts (JSON writer, PNG through `stb_image_write`) |
| 2 | `0321322` | `Engine/Remote`: a strict JSON reader, JSON-RPC 2.0 a line at a time, the table of 31 tools with input schemas. `engine_mcp.exe`, the relay: handshake, `tools/list`, calls forwarded over `\\.\pipe\GameEngine.Editor.<pid>` (current user only, no remote clients, one client). The discovery file. `--mcp` and Edit > Allow MCP Control, off by default; **MCP connected** in the menu bar; the read tools |
| 3 | `0321322` | The change, script, play and view tools: each change one transaction named `MCP: <what>`; strict component text; paths kept inside the project, `confirm: true` to overwrite; `command_run` with its refusals; a change waits up to 2 s while the user is busy, then says so; `play`, `stop`, `pause`, `step`, `game_input`, `game_state`; `viewport_capture` from the viewport's own render target; `camera_focus`; editor switches `--hidden` and `--mcp-dir` for tests |
| 4 | `67f7b9f`, `fdad3e1` | `CharacterMover` and the `character_mover` behavior: a kinematic capsule on Box3D's mover queries, steps, slope limit and sliding, ground snap, jump with coyote time and a buffer, air control, turning, pushing with a capped force, riding platforms and lifts; Lua `engine.character` |
| 5 | `eba7ba0`, `75448e6` | Render interpolation (`transform_history.h`): frames drawn between a tick's two states at `interpolation_alpha`; `PhysicsWorld::cast_sphere`; `ThirdPersonCamera` and the `third_person_camera` behavior: orbit with pitch limits, a shoulder that Q swaps, a smoothed pivot, a sphere-swept spring arm, a drift round behind |
| 6 | `e853c6b` | Input the game names: `input_action` and `input_axis` lines in `Game.project` with key, mouse and pad bindings, dead zones, scale and inversion; gamepads through GLFW, the last device touched drives; Lua `engine.input.down`, `pressed`, `axis`; headless `axis` statements and MCP `game_input` axes; Mesh (static) and Hull (static or dynamic) colliders from a model's mesh, drawn as wireframes when selected |
| 7 | `a93b94c` | `Templates/ThirdPerson`: its own project (Mannequin, `CharacterAnimation.lua` picking eight clips by speed and state, `Goal.lua`), a test level written by `tools/generate_project.py`, `.mcp.json` pointed at the relay beside the editor by `create_project_from_template`, a `README.md`, `Tests/walk_to_goal.txt`; `Entity:play(clip, blend, loop)` |
| 8 | (this report) | Claude Code end to end (MCP side only, see below), the same steps through the relay, a fresh Windows build, the Android build, the real-input script `Tests/RealInput/milestone10.ps1`; fixes listed under "Defects found and fixed" |

Plan section 8 has each slice in detail, with its review fixes.

## Decisions the user took

From the approval of 2026-12-12 ("yes start": the recommended option on decisions 1 to 5).

| Decision | Taken |
|---|---|
| 1. Scope | Both tracks in M10, the agent toolkit first |
| 2. Where MCP tools run | In the user's editor, through the `engine_mcp.exe` relay |
| 3. What MCP may change | Everything the UI can, inside the project, as undo steps, only once MCP is turned on for the session |
| 4. The shooter's player | Keeps its first-person code this milestone; onto `CharacterMover` in M11 |
| 5. Template animation | Clips picked by speed in a script now; the animation graph in M11 |
| 6. Gamepad | No answer, so gamepads are tested with synthetic state only |

## Acceptance

| Criterion (plan section 7) | Result | Evidence |
|---|---|---|
| Fresh Windows build with no warnings | **Pass**: `build-m10-windows-msvc-release` from an empty folder, preset `windows-msvc-release`, GNS on, 1,265 steps; 0 warnings in engine, test, game, sample and template code (the 379 warning lines are all Filament's own files). The evidence is the run's summary; the raw build log was not kept. In review, `cmake --build` of that folder at the final working tree had no work to do | `docs/evidence/m10-builds/windows.txt` |
| Android build with no warnings | **Pass**: incremental build of `build-m8-android-arm64`; the first build had 22 distinct warnings in M10 code, fixed (below); the rebuild had 0. Both APKs built. That run came before the last `script_check` change; a review rebuild at the final working tree (11 steps: `tools.cpp`, links, both APKs) had 0 warnings, APK sizes unchanged | `docs/evidence/m10-builds/android.txt` |
| Every existing test passes, none removed or weakened | **Pass**: 871/871 in the fresh folder (`-j 6`) and in the working folder (`-j 8`). Two tests were edited, neither weakened: the Milestone 5 timing test (same checks, see below) and one comparison in `headless_tests` written as `double(0.4f)`, the same value. The timing test's wall-clock cap went from 10 s to 45 s with readers that yield; its counts are unchanged. Review rerun in the working folder: 864/864 with `-LE gns` (the 7 GNS tests left out so no firewall prompt could appear) | `docs/evidence/m10-builds/windows.txt` |
| With MCP off the editor behaves as before and opens no pipe | **Pass**: `editor_remote_tests` (no pipe or discovery file with MCP off; `McpControl` off until turned on); real input checks 1 and 12 (the editor opened with no discovery file; the user's own `%LOCALAPPDATA%\GameEngine\mcp` got no file) | `docs/evidence/m10-realinput/real_input_results.txt` |
| Claude Code, set up as `docs/MCP.md` says, lists the tools | **Pass, with a different set-up:** Claude Code CLI 2.1.318 started the relay from an `--mcp-config` file (the relay's full path, `--project .`, a scratch `--discovery-dir`), the `gameengine` server is `connected` and its 31 tools are listed in the session's init event. Not checked: `claude mcp add` or the template's own `.mcp.json` with its approval prompt, as `docs/MCP.md` describes | `docs/evidence/m10-mcp/claude_code_cli_runs.jsonl` |
| Claude Code, in the open editor, extends the level (platform, ramp, scripted door) | **Not checked with Claude Code**: both CLI runs stopped before the first model turn ("Failed to authenticate"; `claude auth status`: not logged in). **Pass through the relay**: `Platform 1 m`, `Ramp 27` (27 degrees up to it) and `Door` (a kinematic box across the corridor) made in a hidden editor; `Scripts/Door.lua` checked with `script_check`, written with `script_write`, assigned with `asset_assign` | `docs/evidence/m10-mcp/README.md`, `mcp_transcript.jsonl`, `scripts/` |
| ... plays it with `game_input` to the goal | **Pass through the relay**: Play, Pause, 12 `game_input` chunks to the goal (a 13th, after the win, turned the view), a fixed list in `scripts/e2e_play.py` (the route given in the prompt, straight down -Z at x 0), with `game_state` read after each chunk but not used to choose the next; the new platform and ramp were not walked on; the door rose from y 1.3 to 4.3 as the Player came near; at tick 800 `phase` `won`, `last_event` `Goal reached` | `mcp_transcript.jsonl` |
| ... looks at a capture | **Pass through the relay**: `viewport_capture` in Play at the goal, and in the editor after `camera_focus` on the three new entities; the PNGs were looked at afterwards by the session that ran the client, not by a model in the loop | `capture_at_goal.png`, `capture_editor_view.png` |
| ... and saves | **Pass**: `scene_save` wrote entities 31-33 and the door's `SCRIPT` record; `engine_player --headless` on the saved project exits 0 and `Tests/walk_to_goal.txt` still wins with the door in place | `level_saved.scene`, `headless_after_save.txt` |
| Every change is a named undo step | **Pass**: `MCP: Create Platform 1 m`, `MCP: Create Ramp 27`, `MCP: Create Door`, `MCP: Assign Door.lua to Door` (the two lines before them are the editor's start-up steps). Writing a script and saving are file writes, not steps, as `docs/MCP.md` says | `undo_labels.txt` |
| Undoing them all returns the scene to where it started | **Pass**: four `undo` calls undid those steps in reverse; `entity_get` of all 30 entities equals the dump taken before; the scene saved after the undos has every value of the original. The file is not byte-identical: numbers are spelled with 17 digits and the header's next id is 34, not 31 (ids are not reused) | `undo_result.json`, `scene_compare.txt` |
| `engine_player --headless` gives the same JSON twice | **Pass**: `headless_tests` (the shooter's scene twice for 600 ticks with recorded input) and `project_template_tests` (the Third Person walk in-process and through `run_headless` give the same last line) | 871/871 above |
| Third Person on keyboard and mouse: walks, jogs, sprints, jumps, climbs 0.35 m steps and 45 degree slopes, stops at higher ones | **Pass by recorded input** (`project_template_tests`): the walk to the goal climbs the 0.35 m step and the 45 degree slope to the 2 m ledge, plays all eight clips (idle, walk, jog, sprint, the three jump clips, roll); in an `EditorSession`'s Play (no window) the 0.5 m step stops the character at its face and the 55 degree slope at its foot. **Not checked with real keys**: the real-input run did not walk the character | 871/871 above |
| ... with a gamepad, if one is on hand | **Not checked**: no answer on a gamepad (decision 6); a synthetic pad in `input_tests` and pad bindings in the template's test | |
| The camera orbits and never shows the inside of a wall | **Pass**: `third_person_camera_tests` (a scripted orbit of a corridor with a low ceiling never inside geometry) and the template walk (camera never inside anything but the character, checked every tick). Real input: the mouse turned the camera -64.5 degrees round the character, which stayed put, and the viewport on screen changed (2.57 mean pixel difference against 0.24 with no input) | `docs/evidence/m10-realinput/` |
| Edit > Allow MCP Control and **MCP connected** with real input | **Pass**: 12/12 in the final run (menu item, pipe and discovery file, `initialize`, `editor_status`, the label in the menu bar and its going when the relay ends, Play, orbit, Stop with the scene unchanged, the editor closing with no prompt and removing its file, the template unchanged) | `docs/evidence/m10-realinput/real_input_results.txt`, `script_output.txt`; screenshots in `rerun-2026-12-14/` (the first run's were lost, see Known issues) |
| `CLAUDE.md` is enough for a fresh session to build, run the tests and make a project from a template | **Not checked on its own.** Slice 8's build, Android, end-to-end and real-input runs were each made by a new assistant session that worked from `CLAUDE.md` and its task; they configured and built a fresh folder, ran every test, built Android and copied the template into a project (by a script that does what `create_project_from_template` does, not through the editor) | |

## Defects found and fixed in slice 8

| Defect | How it showed | Fix |
|---|---|---|
| `script_check` refused a script that did not exist yet ("No asset Scripts/Door.lua in the project"), so a new script could not be checked before `script_write` made it | The end-to-end run | A path `script_write` would create (`Scripts/<name>.lua`) is checked under that name without making anything; the result says `"new": true` (`EditorSession::check_new_script`; the path rule shared in `RemoteTools.cpp`; tool description and `docs/MCP.md`). Test: `editor_remote_tests.script_check_checks_a_new_script_before_script_write_makes_it` |
| 21 `-Wdouble-promotion` warnings and one `-Wreorder-ctor` (`json.h`, `Json(std::int64_t)`) on Android, all in M10 code | The Android build | The conversions written out (`double(...)`) in `character_mover.cpp`, `input.cpp`, `play_session.cpp`, `script_world.cpp`, `headless_tests.cpp`; the initializers in declaration order. No value changes |
| `asset_tests.names_resolve_from_other_threads_while_the_index_changes` (Milestone 5) failed twice in parallel runs: four readers spinning on the shared lock starved the re-indexing thread short of 400 swaps in 10 s | Full test runs while the machine was loaded | Readers yield after each resolve; the loop runs until 400 swaps and 2,000 resolves are reached; the cap is 45 s, only to fail before CTest's 60 s timeout. Checks unchanged (`resolved >= 2000`, `swaps >= 400`, `wrong == 0`). 20 runs in a loop under load: 20 passed, 72-1,478 ms |
| The real-input driver did not check that the point it pressed was the editor's own: a window of another program that did not have focus (a Windows Firewall prompt) lay over the viewport | Real-input run 1 (`run1_stopped/script_output.txt`): the click meant to give the game the mouse did not (`captured 0`), the prompt then had focus and the focus guard stopped the run. Whether that click hit the prompt is not shown; the prompt was left unanswered | `Assert-Cursor` in `Tests/RealInput/InputDriver.psm1` now requires the window under the cursor to be the editor's own (`WindowFromPoint`, `GetAncestor`) before every click and double-click and at the start of every `Drag-Between`. `Mouse-Press`, `Mouse-Button` and `Move-Relative` still check focus only. Checked only by `milestone10.ps1` runs 2 and 3, not by the older real-input scripts that share the driver |

Earlier slices' defects and review fixes are in plan section 8. The script `milestone10.ps1` also had two bugs of its
own, fixed between runs 2 and 3: Windows PowerShell put a byte-order mark before the first message to the relay
(`initialize` failed in runs 1 and 2; `relay.err.txt`: "unexpected byte 0xEF"), and its picture comparison took the
whole window instead of the 3D Viewport.

## Deviations from the plan

- **Input lines are flat,** `input_action "Name" <bindings>` and `input_axis "name" <bindings> [dead_zone x] [scale y]
  [invert 0|1]` in `Game.project`, not an `[input]` section; the reader refuses one. A game that names its input names
  all of it, so the Third Person template does not get the fixed defaults (`R`, `E`, `Fire`...). Projects with no
  input lines play with `InputBindings::shooter_defaults()` and were not changed.
- **The template's mover uses `step_height 0.4` and `max_slope 50`,** not the defaults 0.35 and 45, so the level's
  0.35 m step and 45 degree slope are inside the limits by a margin and the 0.5 m step and 55 degree slope well outside.
- **`Entity:play` gained a third argument,** `loop` (false: once, holding the last pose), for the jump and roll clips.
- **A Shoulder action on Q** was added for the camera (slice 5); it was not in the plan.
- **The Third Person template has a project of its own** (`Templates/ThirdPerson/Project`), with a generator beside
  it, rather than pointing at the sample; it shares the Mannequin's file and id.
- **`.mcp.json` is rewritten on copy:** `create_project_from_template` points its `engine_mcp.exe` at the relay beside
  the editor (`point_mcp_config_at`); a copy made by hand keeps the bare name (PATH).
- **Slices 2 and 3 were committed together** (`0321322`); slices 4 and 5 were built in worktrees of their own and
  merged.
- **Two editor switches for tests,** `--hidden` and `--mcp-dir`, were added so tests can run the real editor with no
  window shown and no discovery file in the user's folder.
- **The end-to-end check was driven by a scripted client through the relay,** not by Claude Code, for the reason
  above. The relay, pipe, editor and tools were the real ones.
- **Nothing on the cut list was cut:** `viewport_capture`, dynamic hulls, rolling and `command_run` are all in.

## Not verified

- **Claude Code doing the task itself:** not verified at the close; **done on 2026-12-14**, below.
- **Claude Code set up the way `docs/MCP.md` says:** `claude mcp add`, or the project's `.mcp.json` and its approval
  prompt. The CLI runs used an `--mcp-config` file instead.
- **The Third Person template walked with real keys,** and its look on screen while moving (crossfades, lighting,
  materials). The real-input run checked the mouse orbit only.
- **A real gamepad** (decision 6 unanswered).
- **Anything on the phone.** No phone was reachable (`adb devices` listed none), so `run_android_tests.ps1` did not
  run and nothing was installed. There is no Third Person APK.
- **The 2 s busy wait against a real drag.** It is tested with a synthetic gizmo drag in `editor_remote_tests`; the
  real-input script does not drag while a call waits.
- **`CLAUDE.md` by a session given nothing else** (see the acceptance table).

## Moved to Milestone 11

- The animation graph, replacing `CharacterAnimation.lua`'s clip picking (decision 5).
- The shooter's first-person player onto `CharacterMover` (decision 4).
- Android touch controls for a game's own named actions: touch still gives the fixed actions through
  `InputMap::shooter_defaults()`, so the Third Person template's `Roll` and its named axes have no touch mapping.
- The Claude Code run above, once the CLI is signed in; a real gamepad check if one is on hand; the template walked
  with real keys; the busy wait against a real drag.
- Interpolated drawing of ragdoll joint poses, skinned poses and horde agents (drawn as their last tick left them);
  an `engine.camera` Lua table.
- From the plan's "left for later": packaging through MCP, MCP resources and prompts, other machines, a headless
  editor.

## Claude Code run, 2026-12-14

After the merge, with the CLI signed in (claude.ai subscription, CLI 2.1.346), step 3 of
`docs/evidence/m10-mcp/README.md` was run with the unchanged `claude_code_prompt.txt`: a fresh copy of the Third
Person template, the editor started with `--hidden --mcp --mcp-dir <scratch> --config-dir <scratch>`, and
`claude -p` with only the `gameengine` tools allowed. The binaries were a copy of `build-m8-windows-msvc-release/bin`
at `efdebb3` plus Milestone 11 slice 1's uncommitted asset-type work (nothing the MCP tools use).

- Claude Code chose every call itself: 58 turns, 187 s, 52 tool calls, no tool errors (`editor_status` 3,
  `scene_entities` 1, `entity_get` 24, `script_read` 3, `assets_list` 1, `entity_create` 3, `script_check` 1,
  `script_write` 1, `asset_info` 1, `play` 1, `game_input` 10, `game_state` 4, `viewport_capture` 1, `stop` 1,
  `scene_save` 1, `log_read` 1).
- It made `Yard Platform` (31, 3 x 1 x 3 m at x -7, z -53), `Yard Ramp` (32, tilted 27 degrees up to it) and
  `Corridor Door` (33, kinematic, across the corridor entrance) with a new `Scripts/Door.lua` that slides it up when
  the Player is within 3 m; it drove the Player through the opened door to the goal (phase `won`, "Goal reached"),
  captured the viewport at the goal, stopped and saved. Undo history: `MCP: Create Yard Platform`,
  `MCP: Create Yard Ramp`, `MCP: Create Corridor Door`; the scene not dirty after the save.
- Checked apart from its own report: the saved level, played headless with the template's recorded walk
  (`Tests/walk_to_goal.txt`, 900 ticks), ends `won` with the door at y 4.7 (opened); the capture shows the character
  on the goal pad. It said itself that it did not walk up its ramp.
- Not checked: `claude mcp add` or the template's `.mcp.json` with its approval prompt (an `--mcp-config` file again).

Evidence: `docs/evidence/m10-mcp/claude-code-2026-12-14/` (the transcript with the session's plugin and command
lists removed, the config with the scratch path replaced, the saved scene, `Door.lua`, the capture, the final
`editor_status`, the headless state).

## Known issues

- **Fixed after the real-input run:** the Third Person template's Play opened on a start screen titled
  "PHYSICS SHOOTER" with "SCORE 0" (seen in a run-1 screenshot, since lost; the title was the HUD's default in
  `game_hud.h`). The editor's start screen is now titled with the open project's name (`EditorSession::play_game_name`,
  `player::hud_title`: "THIRD PERSON", or the name the project was made with; "PHYSICS SHOOTER" for the sample by its
  own `Game.project`), and a game without a time limit shows no score until something scores. The start screen and
  its click stay: the click gives the game the mouse, as in the shooter. The captures above predate the fix.
- **`engine_editor --project <folder>` alone opens a starter scene with a cube,** not the project's `start_scene`;
  `--scene` opens the level. The starter cube's `Create Cube` stays in Undo History under the loaded scene.
- **`networking_gns_tests.exe` from a new build folder raises Windows Defender Firewall prompts.** Three were open on
  the desktop during slice 8 (from `build-m10-windows-msvc-release`; one showed in a run-1 screenshot, since lost); they
  are the user's to answer, and none was answered by a run. Real-input runs now stop rather than press on a window like
  that. It is a test run putting a dialog on the user's screen, which the project's rules forbid. **Partly fixed:**
  `GnsTransport::listen` bound every interface (`[::]`, dual stack); it now binds `GnsConfig::listen_address` when one
  is set (default unchanged, so Dead Signal still hosts on the LAN), and the GNS tests listen on 127.0.0.1; the LAN
  beacon test binds 127.0.0.1 too (`BeaconListener::create(port, bind_address)`; a sender to a loopback target binds
  127.0.0.1). New test `gns_listen_binds_only_the_configured_address` checks the bound address through GNS's
  `GetListenSocketAddress`. Sampled during runs: `127.0.0.1:29479` (the listen test) and `127.0.0.1:27931` plus
  `127.0.0.1:<ephemeral>` (the beacon test), nothing else (`docs/evidence/m10-firewall/`). **Not fixed:** a GNS client (`ConnectByIPAddress`) always
  binds its own UDP socket to 0.0.0.0 on an ephemeral port (`OpenUDPSocketBoundToHost` in GNS's
  `steamnetworkingsockets_socketthread.cpp` passes no local address), and GNS has no option for it. Windows Filtering
  Platform sees that bind exactly as it sees a server's, so the six connecting cases may still prompt from a new
  folder; they were not run for this fix. **Closed in Milestone 11, slice 0** (`7ff69e0`): `cmake/thirdparty/gns_loopback`
  builds a patched copy of that file in which a loopback remote binds loopback; all six cases then bound only
  127.0.0.1 (`docs/evidence/m11-firewall/`), checked by the new test `gns_client_to_loopback_binds_only_loopback`.
- **The real-input screenshots were lost, then made again.** While converting them from PNG to JPG to shrink the
  evidence, the converting script deleted each PNG after a save that had failed. The text results of that run
  (`real_input_results.txt`, `script_output.txt`) are kept. On 2026-12-14, after the merge, `milestone10.ps1` was run
  again on an idle desktop with the firewall prompts answered: 12/12, with its six screenshots, in
  `docs/evidence/m10-realinput/rerun-2026-12-14/`. That run is after the HUD fix: Play shows the character, not a
  "PHYSICS SHOOTER" screen; the orbit turned the camera -64.5 degrees (mean pixel difference 7.69 against 0.61).
- Ids are not reused after an undo, so a scene saved after undoing additions has a higher next id than before.
- An elevated editor cannot be reached by a relay that is not elevated (Windows integrity levels; `docs/MCP.md`).
- The pad is read only while the game holds the mouse.
- The toolbar's scene field does not follow a redone New Scene; viewport toggles run through `command_run` save the
  user's view settings, as the menu items do.
- No Project Browser picture for the Third Person template (`picture` is optional).

## Build and test results

- **Fresh Windows build** (`build-m10-windows-msvc-release`, MSVC, Ninja, Release, GNS on): configure and 1,265 steps,
  exit 0, 0 warnings in our code; 871/871 tests (`-j 6`, 20.2 s).
- **Working Windows build** (`build-m8-windows-msvc-release`): exit 0, 0 warnings; 871/871 (`-j 8`, 12.8 s). Review
  rerun at the final working tree: build had no work to do; 864/864 with `-LE gns` (11.2 s), the GNS tests not rerun.
  After the firewall and HUD fixes: 875/875 with the GNS tests, run in this folder (whose programs Windows already
  allows); no new prompt appeared. Android rebuilt after them: exit 0, 0 warnings.
- **Android** (`build-m8-android-arm64`, arm64, incremental): exit 0, 0 warnings after the fixes; `PhysicsShooter.apk`
  33.7 MB, `DeadSignal.apk` 28.4 MB. Review rebuild at the final working tree: 0 warnings, same sizes. No device tests.
- **Real input:** `milestone10.ps1`, 12/12 in the final run. Run 1 stopped on its guards (the firewall prompt) after 5
  of 7 checks, `initialize` among the failures; run 2 failed two checks on the script's own bugs; both are kept in `docs/evidence/m10-realinput/run1_stopped` and
  `run2_script_fixes`.
- **Tests:** 871, from 730 at the end of Milestone 9 (+141). New programs:
  - `remote_tests` (27);
  - `editor_remote_tests` (35);
  - `headless_tests` (11);
  - `character_mover_tests` (19);
  - `third_person_camera_tests` (13);
  - `input_tests` (9);
  - `script_stub_tests` (2).

  The other 25 are new cases in programs that were there before, among them `project_template_tests` (8 to 12),
  `runtime_tests`, `physics_scene_tests`, `script_world_tests` and `engine.player.headless_command_line`, the CTest
  that runs the real headless player. Tests per label are in `docs/evidence/m10-builds/windows.txt`.
