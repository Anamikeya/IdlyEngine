# Milestone 10 plan: an agent toolkit and a third-person core

Branch `milestone-10`, worktree `D:\AI\GameEngine-Integration`, from `main` at `2cc7074` (Milestones 7, 8 and 9 merged
and pushed 2026-12-12). **Status: closed 2026-12-13, one acceptance item half checked** (Claude Code's own run);
report in `docs/MILESTONE_10_REPORT.md`. Approved 2026-12-12 ("yes start": the recommended option on decisions 1-5; no
answer on a gamepad, so gamepads are tested with synthetic state only). Do not merge into `main` or push without the user's approval.

Goal: the first of the milestones toward **story-driven third-person games made with AI help** (the roadmap of
2026-12: M10 agent toolkit and third-person core, M11 animation graph, M12 story runtime, M13 cinematics and NPCs, M14
combat and world scale). By the end of this milestone:
- an AI assistant such as Claude Code can work inside the user's open editor through MCP: read and change the scene,
  write scripts, play the game with its own input and look at the result;
- a game can be run headless from a command line for a set number of ticks, with recorded input, writing its state as
  JSON;
- a **Third Person** project template plays: the Mannequin walks, jogs, sprints and jumps over steps and slopes, with
  a camera that orbits and never ends up inside walls, on keyboard and mouse or a gamepad.

## 1. Audit: what is there now

Taken from the gap audit of 2026-12 (six auditors and a verifier) and checked again today.

### For an AI assistant

- All content is text: scenes, `.material`, `.effect`, `.meta`, `Game.project` and Lua. Content can be generated from
  code (`Samples/PhysicsShooter/tools/generate_project.py`), and Lua hot-reloads when any program saves a script.
- **There is no way in from outside.** The typed `CommandBus` (with undo) is reachable only from C++ in the same
  process. There is no MCP, socket, pipe or stdin interface.
- **No headless runner.** Every mode opens a window; `--game-log` writes key=value lines; screenshots are `.ppm`
  of the editor's view; `--perf-run` uses wall-clock time. Headless deterministic runs exist only inside C++ tests
  (`Tests/Integration/play_parity_tests.cpp`).
- **No guide for agents:** no `CLAUDE.md` or `AGENTS.md`. The build needs a `.cmd` wrapper round vcvars, and the test
  pitfalls are known only from earlier sessions.
- `--game-log` records `script_errors=N` but not the errors' text.
- An earlier draft designed an editor MCP server in detail (`docs/drafts/EDITOR_MCP_PLAN_DRAFT.md`, 2026-11-10). This
  plan takes its design (sections 2.2 to 2.4), trimmed.

### For a third-person game

- **The only player is a first-person capsule** (`Engine/Gameplay/src/game.cpp`, the player's update): a dynamic body
  whose velocity is set each tick, grounded by a ray. It has no stair stepping and no slope limit.
- Box3D (pinned `f36d061`) already has a character mover that the engine never calls: `b3World_CastMover`,
  `b3World_CollideMover`, `b3SolvePlanes` and `b3ClipVector` (`box3d.h:108-128`, `collision.h:686-690`), plus
  `b3World_CastShape` for the camera.
- **No follow camera in the engine.** Dead Signal has a smoothed chase camera in its own code
  (`Games/DeadSignal/src/game/arena_view.cpp`), with no orbit and no collision. Physics offers `cast_ray` only.
- **Render interpolation is computed and unused:** `interpolation_alpha` (`physics_world.cpp:411`) reaches no
  renderer. A follow camera on a 60 Hz fixed step would judder on any other refresh rate.
- **Input is a fixed enum of digital actions** (`input.h`); no gamepad, no analog axes, nothing a game defines.
- **Colliders are spheres, boxes and capsules only.** Box3D's mesh and hull shapes (`b3CreateMeshShape`,
  `b3CreateHullShape`) are unused, so a level modelled in Blender cannot be walked on.
- The Mannequin (`Samples/PhysicsShooter/Assets/models/Mannequin.glb`) already has the clips a third-person
  character needs: `Idle_Loop`, `Walk_Loop`, `Jog_Fwd_Loop`, `Sprint_Loop`, `Jump_Start`, `Jump_Loop`, `Jump_Land`,
  `Roll`, `Crouch_Idle_Loop`, `Crouch_Fwd_Loop`. No new asset is needed.

## 2. Design

### 2.1 `CLAUDE.md` and smaller aids (slice 0)

- A `CLAUDE.md` at the repository root:
  - how to build and test on Windows and Android, the `.cmd` wrapper and `GAMEENGINE_RESOURCES_DIR`;
  - the layout of `Engine/`, `Templates/`, `Samples/` and `Games/`;
  - the scene, material, effect and project formats, with pointers to their parsers;
  - the test pitfalls (dangling references in `ENGINE_CHECK_EQ`, LF endings, the `small` macro);
  - the rules: undo through `CommandBus`, never move the user's mouse outside `Tests/RealInput`.
- `docs/lua/engine.lua`: LuaLS type stubs for every binding, so an editor or an assistant sees the Lua API with types.
  A test compares the stub with the bindings, so it cannot go stale.
- `--game-log` gains `script_error=<file>:<line>: <message>` lines.

### 2.2 The headless runner (slice 1)

`engine_player --headless <project or folder> [options]`, the same program packaged games use:
- `--scene <path>`, `--ticks N` at the fixed step, with no window and no renderer;
- `--input <file>`: actions and axes held per tick, as text an assistant can write (`tick 30: hold move_y 1.0`);
- `--state <file.json>`: written at the end, or every `--state-every N` ticks, as JSON lines. It holds the game's
  phase, score and timers, the player's position and velocity, every named entity's transform, script properties,
  and script errors with their text;
- `--capture <file.png> --capture-tick N`: renders that one frame into a hidden window, never shown or focused, and
  saves a PNG.

The same project, input and tick count give the same JSON, byte for byte; a test runs it twice and compares.

### 2.3 The MCP bridge (slices 2 and 3)

```text
Claude Code --stdio--> engine_mcp.exe --named pipe--> engine_editor.exe (--mcp, or Edit > Allow MCP Control)
                       handshake, tool list,          the pipe on its own thread; calls queued and run
                       forwards each call             on the main thread between frames
```

- **The editor runs the tools; a small relay speaks MCP.** Claude Code starts MCP servers as child processes over
  stdio. If the editor were that server, the user could not keep their own editor window. So `engine_mcp.exe`
  answers the handshake and `tools/list`, and forwards each call to the user's running editor.
- **The channel.** A named pipe that only the current Windows user can open, with nothing on the network. It listens
  only when the editor is started with `--mcp` or after **Edit > Allow MCP Control**, for that session only. The menu
  bar shows **MCP connected** while a client is attached. One client at a time.
- **Calls run between frames on the main thread,** so they never race the UI. While the user drags a gizmo, types in
  a field or answers a dialog, a call that changes something waits up to two seconds, then reports that the editor
  is busy; the user always wins.
- **Every change is undoable:** one call is one step in Undo History, labelled `MCP: <what>`. The Message Log gets a
  line for each change. Opening a scene over unsaved changes, and deleting or overwriting a file, need
  `confirm: true`.
- **Paths stay inside the project.** The tools never run programs or shell commands, and Lua runs only in the game's
  sandbox.
- **JSON** is read and written by a small library of our own in `Engine/Remote`, tested like the scene format.
- **The tools:**

| Group | Tools |
|---|---|
| Editor | `editor_status`, `log_read` (Message Log and script errors from a cursor), `commands_list`, `command_run` (refusing quit, file dialogs, keymap and layout) |
| Scene | `scene_entities` (paged, filtered), `entity_get`, `entity_create`, `entity_set` (transform, or a component's text as the Inspector shows it), `entity_delete`, `entity_reparent`, `select`, `undo`, `redo`, `scene_open`, `scene_save` |
| Assets | `assets_list`, `asset_info`, `asset_assign` (mesh, material, effect or script to an entity), `material_create`, `material_set` |
| Scripts | `script_read`, `script_check` (compiles; returns errors and properties), `script_write` (checks, then saves; hot reloads in Play) |
| Play | `play`, `stop`, `pause`, `step` (n ticks), `game_input` (actions and axes held for n ticks), `game_state` (the headless runner's JSON) |
| View | `viewport_capture` (PNG, at most 1024 pixels wide), `camera_focus` |

`docs/MCP.md` says how to add the relay to Claude Code (`claude mcp add`, or a `.mcp.json` in a project) and lists
every tool. New projects from templates get that `.mcp.json`.

Left for later: packaging through MCP, MCP resources and prompts, other machines, and a headless editor.

### 2.4 The character mover (slice 4)

`CharacterMover`, a component and a C++ class in `Engine/Gameplay`, is a kinematic capsule moved each fixed tick with
Box3D's mover functions:
- `b3World_CollideMover` gathers planes, `b3SolvePlanes` resolves them, and `b3World_CastMover` sweeps the rest.
  The capsule never tunnels and never pushes through walls.
- **Steps** up to `step_height` (0.35 m by default): it tries the move raised by that height, then snaps down.
- **Slopes:** walks up to `max_slope` (45 degrees) and slides down steeper ones.
- **Ground snap:** keeps to the ground going down slopes and steps at running speed.
- **Jump** with coyote time (0.1 s) and a jump buffer (0.1 s); gravity, air control and terminal speed.
- **Rotation:** turns towards the direction of movement at `turn_rate`.
- **Pushes dynamic bodies** with a set force, and rides boxes it stands on (position only; no moving platforms yet).
- Settings are behavior values edited in the Inspector, as the horde's are. Lua gets
  `engine.character.move(id, x, z)`, `jump(id)`, `grounded(id)` and `velocity(id)`.

The shooter's first-person player stays on its own code this milestone; its feel is tuned and its tests pass.
Decision 4 asks whether it should move over.

### 2.5 Camera and interpolation (slice 5)

- **Render interpolation:** the renderer draws every moving body, the character and the camera between their last
  two fixed-step states, at `interpolation_alpha`. The simulation itself is unchanged, so replays and tests are too.
- **`ThirdPersonCamera`** (a behavior on the camera entity):
  - orbits a target entity with the mouse or the right stick, with pitch limits;
  - a shoulder offset that can switch sides;
  - a spring arm that sweeps a sphere (`b3World_CastShape`, wrapped as `PhysicsWorld::cast_sphere`), pulls in at
    once when something is in the way and eases back out;
  - smoothing on follow; and while the player is not turning it, it drifts round behind the character.
- With no target, the camera behaves as today.

### 2.6 Input and colliders (slice 6)

- **Actions defined by the game.** `Game.project` gains repeatable `input_action "Name" <bindings>` and
  `input_axis "name" <bindings> dead_zone <d> scale <s> invert 0|1` lines (as built in slice 6; there is no `[input]`
  section, and the reader refuses one as an unknown key), each bound to keys, mouse buttons and movement, and gamepad
  buttons and sticks. `docs/PLAYER.md` ("Input") has the binding words. A project with no input lines plays with
  `InputBindings::shooter_defaults()`: the fixed actions on the keys they always had, plus a gamepad, so the shooter,
  Dead Signal and the Blank, Physics Shooter and Horde templates carry no bindings and nothing changes for them. The
  Third Person template (slice 7) names its own: its `Game.project` has `input_action` and `input_axis` lines
  (`Roll` among them), and since a game that names its input names it all, the fixed defaults (`R`, `E`, `Fire`...)
  are not bound there; its controls are changed in its `Game.project`. The fixed enum stays: a named action
  with one of its names drives it too.
- **Gamepads** through GLFW's gamepad API (`glfwGetGamepadState`, which maps XInput and most pads). The first pad
  plays; the player switches between keyboard and pad by whichever was touched last.
- Lua gets `engine.input.down(name)`, `pressed(name)` and `axis(name)`.
- **Mesh and hull colliders.** A collider can be `Mesh` (static only) or `Hull` (static or dynamic), taken from a
  model's mesh at load. The Inspector picks the model; the editor draws the collider's wireframe when selected.

### 2.7 The Third Person template (slice 7)

`Templates/ThirdPerson/`:
- The Mannequin with `CharacterMover`, a `ThirdPersonCamera` behind it, and a script that picks clips by speed and
  state: idle, walk, jog, sprint, jump start, loop and land, roll on a button. Crossfades use the existing blender.
  M11 replaces this with an animation graph.
- A small test level of steps at 0.2, 0.35 and 0.5 m, slopes at 30, 45 and 55 degrees, a narrow corridor and a low
  ceiling to test the camera, some pushable crates, a rock on a mesh collider, and a goal marker the HUD announces.
- The template carries a `.mcp.json` and a short `README.md` on asking an assistant to extend it.

## 3. Slices

| # | Slice | Done when |
|---|---|---|
| 0 | `CLAUDE.md`, Lua stubs, script error text in the game log | A stub test fails when a binding is added without its stub; the error text appears in the log |
| 1 | The headless runner | The shooter's scene runs 600 ticks headless with recorded input; two runs give identical JSON; a hidden-window capture decodes as PNG |
| 2 | MCP: `Engine/Remote` (JSON, JSON-RPC), `engine_mcp.exe`, the pipe, `--mcp` and the menu item, the read tools | The relay's handshake and tool list checked through its stdio; read tools answer for the sample scenes; a second client is refused |
| 3 | MCP: the change, script, play and view tools | Each change is one named undo step and undoes; the shooter is won through `game_input` alone; a call during a drag waits, then reports busy; paths outside the project are refused |
| 4 | The character mover | Mover tests (section 4) pass; Lua bindings tested |
| 5 | Render interpolation and the third-person camera | The camera tests pass; a 144 Hz frame sequence shows no repeated positions |
| 6 | Game-defined input, gamepads, mesh and hull colliders | Input and collider tests pass; the shooter plays as before |
| 7 | The Third Person template | Its project test walks the level by recorded input to the goal; the template is unchanged by use |
| 8 | Claude Code end to end, builds, the report | Claude Code connected through `docs/MCP.md` extends the Third Person level and wins it; fresh Windows build and Android build with no warnings; every test passes; `docs/MILESTONE_10_REPORT.md` |

Cut order if time runs short:
1. `viewport_capture` in the editor (headless capture stays);
2. hull colliders on dynamic bodies;
3. rolling in the template;
4. `command_run`.

## 4. Tests

| Area | Tests |
|---|---|
| JSON and JSON-RPC: round trips, bad, deep and huge input refused, every tool's schema valid | `remote_tests` (new) |
| The relay as a child process: handshake, list, forwarding, no editor, editor gone mid-call; nothing but protocol on stdout | `remote_tests` |
| Every tool on an `EditorSession` with no window: results, undo labels, refusals, the busy wait | `editor_remote_tests` (new) |
| Headless runs: identical JSON twice; the input file's format and errors; `--capture` | `headless_tests` (new), CTest |
| Mover: steps of 0.34 m climbed and 0.36 m refused; 44 degrees climbed and 46 slid down; grounded down a 30 degree slope at 8 m/s; no tunnelling through a 5 cm wall at 20 m/s; jump height within 2 cm of the setting; coyote time and buffer; crates pushed | `character_mover_tests` (new) |
| Camera: never inside geometry over a scripted orbit of the test level; pulled in within one frame; eases back out | `third_person_camera_tests` (new) |
| Interpolation: drawn positions lie between the two fixed-step states; replays unchanged | `runtime_tests`, `play_parity_tests` |
| Input: bindings parsed; axes with dead zones; a synthetic gamepad; the shooter's bindings give its old actions | `input_tests` (new), `player_tests` |
| Colliders: a mesh collider is walked on; a hull falls and rests | `physics_scene_tests` |
| Templates: Third Person created, played to the goal headless, packaged | `project_template_tests` |
| Lua stubs match the bindings | `scripting_tests` |
| Real input: Edit > Allow MCP Control, **MCP connected**, orbiting the camera with the mouse in the template | `Tests/RealInput/milestone10.ps1`, with the focus and idle guards |
| Everything before this milestone | Unchanged; none removed or weakened |

## 5. Risks

- **Two hands on one editor.** Calls run between frames, wait for the user's drags and dialogs, and are undo steps.
- **stdout must stay clean.** The relay writes only protocol to stdout and logs to stderr; a test reads all of it.
- **MCP revisions change.** The relay states the revision it speaks, and the tests pin it.
- **Big answers.** Lists are paged, captures capped at 1024 pixels wide, logs read from a cursor.
- **Who may connect.** Only the current Windows user, only when turned on, never from the network.
- **A hidden window for headless captures** must not take the focus on the user's PC. The capture is checked with
  the editor in use, and if Filament cannot render to it without showing it, headless capture is cut and the editor's
  `viewport_capture` stays.
- **Box3D's mover API is young** (it has no tests of its own in our pin). If it misbehaves, the mover falls back to
  shape casts and our own plane clipping, which `b3ClipVector` already does.
- **Gamepad.** Tests use synthetic gamepad state. A real pad is checked only if the user has one (decision 6).
- **Scope.** This is two tracks in one milestone. The cut order above, and decision 1, keep it in hand.

## 6. Decisions for the user

1. **Scope.** Recommended: both tracks in M10, the agent toolkit first (slices 0 to 3), so the third-person work can
   be done and checked through it. Alternative: M10 is the agent toolkit only, and the third-person core is M11.
2. **Where MCP tools run.** Recommended: in the user's editor, through a small relay (2.3), so the user watches and can
   undo every change. Alternative: the relay runs its own windowless session, which is simpler but invisible.
3. **What the assistant may change through MCP.** Recommended: everything the UI can, inside the project, as undo
   steps, only after the user turns MCP on for that session. Alternative: read, play and capture only in this
   milestone.
4. **The shooter's first-person player.** Recommended: keep its code this milestone, and move it onto
   `CharacterMover` in M11 once the mover has been used. Alternative: move it now, so there is one character path.
5. **Template animation.** Recommended: clips picked by speed in a script now, the animation graph in M11.
   Alternative: wait for M11 and ship the template with idle and jog only.
6. **Gamepad.** Do you have a gamepad on this PC to check with once? If not, gamepads are tested only with synthetic
   state.

## 7. Acceptance

- The fresh Windows build and the Android build finish with no warnings. Every existing test passes, and none is removed
  or weakened.
- With MCP off, the editor behaves exactly as before and opens no pipe.
- Claude Code, set up as `docs/MCP.md` says, lists the tools. Working in the user's open editor, it extends the
  Third Person level (a platform, a ramp, a scripted door) and plays it with `game_input` to the goal. It looks at a
  capture, and saves. Every change is a named undo step, and undoing them all returns the scene to where it started.
- `engine_player --headless` gives the same JSON twice for the same project, input and ticks.
- In the Third Person template, on keyboard and mouse (and a gamepad, if one is on hand), the Mannequin walks, jogs,
  sprints, jumps, climbs 0.35 m steps and 45 degree slopes, and stops at higher ones. The camera orbits and never
  shows the inside of a wall.
- `CLAUDE.md` is enough for a fresh assistant session to build, run the tests and make a project from a template.

## 8. Progress

### Slice 0: the agent guide, Lua stubs, script errors in the log (done)

- `CLAUDE.md` at the root: layout, Windows and Android builds, tests and their pitfalls, the content formats, the
  editor's and player's switches, and the working rules. `tools/msvc.cmd` and `tools/android.cmd` are the build
  wrappers it names (vcvars found with vswhere; settings already made are kept). Both were used for this slice's builds.
- `docs/lua/engine.lua`: LuaLS stubs for every global, table, function and usertype member scripts can reach, and the
  script contract (`EngineScript`: its fields and ten callbacks). `script_stub_tests` walks the live bindings and
  compares both ways; a stub deleted on purpose was named in the failure. Argument types are not compared.
- Both game logs (`engine_player` and `engine_editor --game-log`) write each script error once, on its own line:
  `script_error=<script>:<line>: <message>`, flattened and capped at 300 bytes. `script_errors=N` is unchanged.
- Windows 734/734; Android 0 warnings.

### Slice 1: the headless runner (done)

- `engine_player --headless <folder or .pak>` with `--scene`, `--ticks`, `--input`, `--state` (or stdout),
  `--state-every`, `--capture <png>` and `--capture-tick`. One fixed step per tick, the window loop's order, no wall
  clock. Errors go to stderr with exit code 1, never a dialog.
- The input file: `tick N` or `tick A-B` with `hold`, `press`, `release`, `look x y`; `move_x`/`move_y` map onto the
  digital actions until slice 6. Errors name the line. A test parses the example in `docs/PLAYER.md`.
- The state JSON: the HUD and counters, the player, every named entity, script instances with their declared
  properties, script errors with text (newest 64), issues (newest 64), content problems and the physics error.
- `Engine/Remote` (`engine::remote`): a JSON writer (shortest round-trip numbers, checked UTF-8) and PNG writing
  through `stb_image_write` from Filament's third-party folder, read in place. `--capture` renders into a window that
  is never shown and reads the offscreen target back.
- Tests: `headless_tests` (the sample twice for 600 ticks gives identical JSON, and more), `remote_tests`, and a CTest
  that runs the real program (stdout, `--capture` PNG, error exits). Windows 753/753.

### Slice 4: the character mover (done)

- `CharacterMover` (`Engine/Gameplay`), the `character_mover` behavior: a kinematic capsule moved each tick with
  Box3D's mover queries (wrapped in `PhysicsWorld`: `collide_mover`, `cast_mover`, `solve_planes`, `clip_vector`).
  Steps, slope limit and sliding, ground snap, jump with coyote time and a buffer, air control, turning, pushing with
  a capped force (its own body ignores dynamic bodies), riding platforms, lifts included.
- It moves after the scripts' pre-physics step, so a Lua `engine.character.move/jump` acts in the same tick; the
  game's input moves it relative to the primary camera. A game of characters alone has no time limit, targets or
  weapon on its HUD.
- `character_mover_tests` (15 cases: the plan's steps, slopes, snap, tunnelling, jump height, coyote and buffer,
  pushing, riding, determinism) and Lua tests. Built in its own worktree and merged.
- Found while merging: two `runtime_tests` cases shared one temporary folder and failed when CTest ran them at once
  (now one folder each); and `engine_player --no-dialogs` still showed a dialog for a bad argument (now no dialog
  when `--no-dialogs`, `--headless` or a headless switch is given). Windows 772/772.

### Slice 2: the MCP bridge, first half (done)

- `Engine/Remote` grows a JSON value type and a strict reader (RFC 8259: no comments, trailing commas, leading zeros,
  bad UTF-8, lone surrogates or duplicate keys; 16 MiB and 64 levels at most; errors say what and where), JSON-RPC 2.0
  one message a line with a line reader that drops over-long lines as they come, and the tool table: all 31 tools of
  section 2.3 with descriptions and JSON input schemas, shared by the relay and the editor, and an argument check
  against them. The read tools are marked ready; the rest answer "not available yet" until slice 3.
- `engine_mcp.exe`, a console relay: `initialize` (the client's protocol version when it is one of 2025-06-18,
  2025-03-26 and 2024-11-05, otherwise 2025-06-18), `ping` and `tools/list` itself; `tools/call` forwarded over the pipe.
  Binary stdout with protocol only, logs on stderr. With no editor a call is an `isError` result naming
  `engine_editor --mcp` and Edit > Allow MCP Control; another client attached, an editor gone mid-call and a timeout
  are results too. Switches `--project`, `--discovery-dir`, `--call-timeout`, `--version`.
- The channel: `\\.\pipe\GameEngine.Editor.<pid>`, one instance, a DACL for the current user only,
  `PIPE_REJECT_REMOTE_CLIENTS`; overlapped I/O on its own thread, which only queues lines. The discovery file
  `%LOCALAPPDATA%\GameEngine\mcp\<pid>.json` (pid, pipe, project, scene) follows the open scene and is removed on exit;
  stale ones are skipped and cleaned up. The relay picks the editor for `--project` or the only one, believes a file
  only for its own pid's pipe, and checks the pipe's server pid.
- In the editor: `--mcp` and **Edit > Allow MCP Control** (a registered command; `docs/EDITOR_SHORTCUTS.md`
  regenerated), off by default with no pipe opened; calls run in the main loop before the update, also while
  minimized, woken by `glfwPostEmptyEvent`; **MCP connected** at the right of the main menu bar; connect and leave in
  the Message Log. `RemoteTools` and `McpServer` (`engine_editor_session`) need no window. `MessageLog` keeps a
  sequence count that survives `clear()` for `log_read`'s cursor; the input block of the last frame is kept for
  busy detection (reported by `editor_status` now, used by slice 3's waits).
- Read tools working: `editor_status`, `scene_entities` (pages of 200, name and component filters), `entity_get`
  (components as the Inspector's text; behaviors and scripts in the scene file's syntax), `assets_list`, `asset_info`
  (users in the scene, a material's text, a script's declarations), `commands_list`, `log_read`, `game_state` (the
  headless runner's state JSON, now `player::write_state(StateSource)` for any `PlaySession`; the player's output is
  unchanged), and `script_read`, which reads only and was cheap to add now.
- Tests: `remote_tests` (+19 cases: reader round trips and refusals, deep and 16 MiB input, JSON-RPC codes, line
  framing, every schema JSON-Schema-shaped, argument checks, base64, discovery files, the pipe both ways, a second
  client refused, the relay as a child with `CREATE_NO_WINDOW`: handshake, list, no editor, faults, an editor gone
  mid-call). `editor_remote_tests` (new, 14 cases): each read tool on the sample's scenes with no window, JSON-RPC
  handling, no pipe or file with MCP off, the server's file written and removed and a second client refused, and the
  relay talking to an in-process `McpServer` end to end. No test starts the editor's window. Windows 805/805, no
  warnings.
- Not done here: the change, script, play and view tools (slice 3); `.mcp.json` in templates (with the Third Person
  template, slice 7); the real-input check of the menu item and **MCP connected** (slice 8's real-input script). An
  elevated editor cannot be reached by a relay that is not elevated (integrity levels); `docs/MCP.md` says so.

### Slice 2 review fixes (done)

- The discovery file and `editor_status` (`project`, `scene_file`) and `assets_list` give absolute paths
  (`remote::absolute_utf8`), so an editor started with a relative `--project` is still found by a relay started in the
  project folder.
- A client's calls are tied to it: the pipe numbers its clients, empties what it received and queued whenever one comes
  or goes, and `McpServer::pump` stops running a batch once its client has gone and sends each answer only to the client
  that asked (`PipeServer::take_batch`, `attached`, `send_to`). A killed or timed-out relay's call no longer runs later or
  answers the next relay's request of the same id.
- `McpServer::describe` keeps a new project or scene only once the file is written, so a rewrite that failed (the file
  held open by a reader or a virus scanner) is tried again next frame.
- `McpControl` (`engine_editor_session`, no window) now holds what Edit > Allow MCP Control and `--mcp` drive: on/off,
  the server, the tools and the Message Log lines. Turning it off while a client is attached logs that the client was
  disconnected; turning it on again no longer logs a disconnect that did not happen. `EditorUI` only wraps it.
- Tests: `remote_tests` +1 (a gone client's lines and answers never reach the next client), `editor_remote_tests` +5
  (relative project absolute in the file and status, failed rewrite retried, a gone client's calls dropped,
  `McpControl` off until turned on with nothing opened or written, its connect/leave/cut-off log lines).
- Not covered: the one line in `Main.cpp` that turns MCP on for `--mcp` is still only reached by running the editor,
  which these tests do not do (no windows); everything it calls is tested.

### Slice 3: the MCP bridge, second half (done)

- Every tool of section 2.3 now runs; `tools.cpp` marks all 31 ready, and `destructiveHint` is set only on the two
  that overwrite files (`scene_save`, `script_write`).
- Changes: `entity_create`, `entity_set`, `entity_delete`, `entity_reparent`, `asset_assign`, `material_set`,
  `scene_open` and `command_run` each run inside one `EditorSession` transaction named `MCP: <what>` (`Create Crate`,
  `Edit Crate`, `Delete 3 Entities`, `Move Lamp under Room`, `Assign glass.material to Crate`, `Edit Material glass`,
  `Open Scenes/level.scene`, a command's label); `rename_latest_step` names the step `save_material` pushes. A failure
  cancels the transaction, a call that changed nothing adds no step and says so, and every change, save, Play control
  and undo is a Message Log line. In Play the changes go to the running game and the result says Stop puts them back.
  `select`, `undo`, `redo` use the editor's own selection and history.
- Component text: `entity_set` and `entity_create` take the text `entity_get` writes (`COMPONENT <table>` blocks of
  `<property> <kind> <value>`, `BEHAVIOR`, `SCRIPT`), strictly: unknown tables or properties, wrong kinds, values out
  of the Inspector's range and read-only properties are refused with the names it knows, before anything changes.
  `remove` drops a component (`index` for colliders and behaviors).
- Files: paths are resolved inside the project (`weakly_canonical`, then refused if they lead out); `scene_open` over
  unsaved changes, `scene_save` over a file that is not the open scene's, and `script_write` over an existing script
  need `confirm: true`. `script_check` compiles without saving; `script_write` checks first and returns the old text.
  `material_create` never overwrites. Nothing deletes a file. Saves are file writes, not undo steps.
- `command_run` runs a registry command as its menu item would, and refuses `File.*`, `Play.*`, labels ending in
  "...", the keymap and layout, the clipboard and typing, undo/redo, `Edit.AllowMcp`, `Script.Save`/`OpenExternal`,
  `Assets.FixUpRedirectors`, the palette, console and help; `commands_list` says which and why.
- The user wins: while the editor is busy (an input block from the last frame, a popup, a gizmo drag, a field being
  edited, an open transaction, the Project Browser) a change waits in `McpServer`'s queue, keeping the client's order,
  for up to 2 s (`RemoteTools::handle_when_free`, with a clock tests can set), then answers that the editor is busy.
  Reads answer at once.
- Play: `play` (starts the game too), `stop`, `pause`; `step` and `game_input` run their ticks at once between two
  frames, each one fixed update of the session and the follow camera, the game resumed for them if paused and left as
  it was. `game_input` holds and presses the input actions, applies `look` on the first tick, and lets go after.
- View: `viewport_capture` reads the viewport's own render target back (`DesktopRenderer::readback_viewport`, new
  `viewport_extent`), so a covered or hidden window works; shrunk to at most 1024 (or `width`) wide with a box filter
  and sent as an MCP base64 PNG image block plus its size. Without a window it says there is no viewport.
  `camera_focus` frames entities and leaves the selection as it was.
- Editor switches `--hidden` (window created with `GLFW_VISIBLE`, `GLFW_FOCUSED` and `GLFW_FOCUS_ON_SHOW` false and
  never shown; no crash or abort dialogs; counts as automated, so no settings are read) and `--mcp-dir <folder>` (the
  discovery folder), both for tests.
- Tests: `editor_remote_tests` +10 (29 cases; the slice 2 case that expected "not available yet" became
  `every_tool_runs_and_bad_arguments_are_errors`): each change is one named undo step that undoes and redoes, and
  undoing them all restores the scene; component text reads back unchanged and bad text is refused; files only inside
  the project, with confirm to overwrite; paths outside refused; `command_run` refusals; the 2 s busy wait during a
  gizmo drag; Play, step and `game_input` move the player and Stop restores the scene; the Physics Shooter sample won
  through `play`, `game_state` and `game_input` alone; `viewport_capture` without a viewport and `camera_focus`; and
  `relay_drives_a_hidden_editor_end_to_end`, which starts `engine_editor.exe --hidden --mcp --mcp-dir <scratch>`
  (no window shown, no focus taken) and drives it through `engine_mcp.exe`: create, status, a 320-wide capture
  decoded and checked for varied pixels, undo, play, input, state, stop, and `File.Quit` refused. `remote_tests`: the
  tool-table case now checks every tool ready and `changes` exactly for the tools that are not reads. Windows
  821/821, no warnings.
- Not done here: analog `game_input` axes (with the third-person input of slice 6); `.mcp.json` in templates (slice 7);
  the real-input check of the menu item and of the busy wait against a real drag (slice 8).

### Slice 3 review fixes (done)

- `script_check` and `script_write` read an error's line only from the location before the first `": "`
  (`<script>:<line>: `), with at most 9 digits and `std::from_chars`. Before, the first `:<digits>:` anywhere in the
  message was passed to `std::stoll`, so a property name such as `":99999999999999999999:"` in the checked text threw
  `std::out_of_range` through the editor's loop and closed it. `RemoteTools::call` now also answers any exception from a
  tool as an error result instead of letting it reach the editor.
- A change refused halfway changes nothing, in Play too. `entity_create` and `entity_set` apply all their texts to a
  copy of the entity first and change the scene with one `CreateEntity` or one batch; a SCRIPT block becomes part of
  that batch (`SetScript`) instead of `assign_script` and `set_script_property` calls made after the rest. In Play the
  running game's bus keeps no history, so the old cancel-the-transaction path could not put anything back.
- Undoing a scene open (or New Scene) puts the scene's file back: `EditorSession`'s history step carries the document
  before and after, filed with the step when it is recorded (inside a transaction, when it ends). The toolbar's scene
  field follows `document()` when it changes, so Ctrl+S after an undo writes the old file, not the one opened.
- Component text is strict for behaviors and scripts too: a behavior type or key the game's rules do not read
  (`gameplay::behavior_templates`) and a script property the script does not declare, or of another kind, are refused.
  A key or property the entity already holds passes, so `entity_get`'s text still reads back unchanged. A script value
  equal to the default is not kept, as `set_script_property` does.
- In Play, `material_set` is refused (a material is a file that Stop would not put back), and `command_run` says that
  what it changed in files stays; a step it adds to the editor's history is named `MCP: <label>` in Play too.
- `command_run` also refuses `Outliner.NewFolder` (it puts the keyboard in the folder's name field), `Assets.ToggleDrawer`,
  `Assets.EditAsset`, `Asset.Edit` (they move the keyboard to a panel) and `Asset.ToggleFavorite` (the user's settings).
- `entity_create` adds a collider for each Collider text, so all of `entity_get`'s texts make the same entity again;
  in `entity_set` a further Collider block in one text goes to the next collider. A BEHAVIOR text goes to the behavior of
  its type; the `index` description and `docs/MCP.md` say so. `camera_focus` lost an error branch it could not reach.
- Tests: `editor_remote_tests` +5 (34 cases): `a_change_refused_halfway_changes_nothing_while_editing_or_in_play`,
  `in_play_files_are_not_changed_as_if_they_were_the_running_games`, `entity_create_rebuilds_every_collider_entity_get_lists`,
  `undoing_a_scene_open_points_save_back_at_the_old_file` (through the tools and the session's own Undo), and
  `script_check_reads_the_line_from_where_lua_says_not_from_the_text`. The component-text case now sets a behavior key
  the rules read (it set an unknown `mcp_test` key, which is now refused) and checks unknown types, keys and script
  properties are refused and a declared script property is set; the `command_run` case checks the five new refusals;
  the `camera_focus` case checks the camera ends at Focus Selected's goal from far away and that a two-entity selection
  keeps its order and primary. Windows 826/826, no warnings.
- Not done here: the toolbar field does not follow a redone New Scene (the document is then empty, and the field keeps
  the last file, as before this slice); viewport toggles in `command_run` still save the user's view settings, as the
  menu items do.

### Slice 5: render interpolation and the third-person camera (done)

- Render interpolation (`Engine/Runtime/transform_history.h`): a play session keeps each entity's local transform at
  the start and end of every tick, and the debris' poses before it. Frames draw what moved in the last tick between the
  two, at `PlaySession::interpolation_alpha()` (what `update()` has left over the fixed step; 1 while paused), composed
  up the parents, so the first-person view the host turns between ticks stays live under an interpolated body. The
  player and the editor's Play both use it through `ScenePartsOptions::world` and the explicit-camera
  `extract_frame`. A move of more than 2 m in one tick (a respawn, a script putting something elsewhere), a new entity
  and a new or loaded run are drawn where they are. Ticks never read the history, so runs, replays and the headless
  JSON are unchanged; the headless runner draws each frame as its tick left it.
- `PhysicsWorld::cast_sphere` (`b3World_CastShape` with a one-point proxy) and `ScenePhysics::cast_sphere`.
- `ThirdPersonCamera` (`Engine/Gameplay/third_person_camera.h`), the `third_person_camera` behavior on a root camera:
  orbits `target` (an entity ID; 0: the first character) with the look input at its own sensitivity, within
  `pitch_min`/`pitch_max`; a shoulder offset that the new `Shoulder` action (Q) swaps, easing across; a pivot that
  follows smoothly; a spring arm that sweeps a sphere from inside the target to the shoulder and back along the arm,
  in at once when blocked, out at `return_rate`; and a drift round behind a moving target after `recenter_delay`
  without look input. Characters then move relative to its yaw. With nothing to follow it reports it and stays put.
- Tests: `third_person_camera_tests` (10 cases: `cast_sphere`, following, a scripted orbit of a corridor with a low
  ceiling never inside geometry, pulled in within one tick and eased back out, pitch limits and look-relative
  movement, shoulder swap, drift behind, no target, a `target` value, determinism); in `runtime_tests` the history
  (blending, parents, teleports, new entities, host writes), drawn positions between the two tick states at 144 Hz,
  a third-person camera at 144 Hz with no repeated or backwards positions, and a run drawn at 144 Hz equal tick for
  tick to one never drawn; in `play_parity_tests` the editor's Play and the player drawing identical frames at 144 Hz
  with the camera between its two tick states. Windows 781/781 (this build has GNS off, so without the 7
  `networking_gns_tests`).
- Not done: ragdoll joint poses, skinned poses and horde agents are drawn as their last tick left them (they are
  posed per tick on other paths); gamepad orbit waits for slice 6's input; no `engine.camera` Lua table (the game's
  `switch_shoulder()` and the Shoulder action cover it for now). The camera moves in ticks; the mouse turns its yaw at
  once for movement, and the drawn view catches up through interpolation.

### Slice 5 review fixes (done)

- Q was never bound: `InputMap::shooter_defaults()` had no Shoulder binding, so the key did nothing in the player, the
  editor's Play or on Android (the earlier test wrote the action straight into the input frame). Now bound.
- Walking back or sideways with the keys spun the camera without end: the drift behind the character turned the
  camera, which turned the way the keys move it, which turned the character. The way a held move key goes is now kept
  while the same keys stay held and the mouse is still; changing keys or turning the camera takes the camera's yaw
  again. The camera now comes round behind and stops.
- A `third_person_camera` that is not the primary camera took all the look and steering. It now does so only as the
  primary camera (or when there is none); otherwise it follows its target, the look and movement go by the primary
  camera as before, and setup reports it.
- Resuming a paused or stepped run drew the first frames between the last tick's two states, behind the paused frame.
  `PlaySession::resume()` now forgets the last tick's history, so frames start from where the paused ones were.
- Tests: in `third_person_camera_tests` Q through the default input map, keys back/right/left that settle (with the
  old code the camera ended 2 rad off and still turning, the character off its line), and a non-primary orbit; in
  `runtime_tests` resuming at 144 Hz, after a pause and after a step, never drawing behind. Each new test was checked
  to fail with its fix taken out. Windows 785/785 (GNS off in this build, as above).

### Slice 6: game-defined input, gamepads, mesh and hull colliders (done)

- Input defined by the game (`Engine/Gameplay/input.h`, `src/input.cpp`): `Game.project` takes repeatable flat lines
  rather than an `[input]` section, as the rest of the file is written: `input_action "Name" <bindings>` and
  `input_axis "name" <bindings> [dead_zone x] [scale y] [invert 0|1]`. Bindings are `key:`, `keys:<neg>,<pos>` (axes),
  `mouse:` (buttons; `X`/`Y` movement for axes) and `pad:` (buttons, sticks, triggers), with a trailing `-` to count one
  the other way. Mistakes are refused with their line; the writer gives the same text back. A project with no input
  lines (the shooter, Dead Signal, the templates) plays with `InputBindings::shooter_defaults()`: the fixed actions on
  their old keys, which a test checks action by action, plus pad bindings. Nothing was written into their
  `Game.project`s, so they stay as they were. `engine` release is now 10.
- `InputMap` maps device state to a frame; polling stays outside it (`game_input.h` polls GLFW's keys, mouse buttons
  and the first `glfwJoystickIsGamepad` pad, `poll_gamepad()`), so tests feed synthetic pad state. Whichever device was
  touched last drives (a key, button or mouse move; a pad button or a stick or trigger past half way); only its holds
  and axes count, presses from either. The frame carries the game's names (`InputFrame::names`, shared), named holds
  and presses, axes, analog `move_x`/`move_y` and `look_x`/`look_y`; the fixed enum is filled from the names that
  match it, so every built-in consumer still reads it. Movement uses `forward()`/`right()`: half a stick walks at half
  speed. A stick on a look axis turns 1000 device units a second at full tilt, through the same `Game::look` as the
  mouse, so the third-person camera orbits with the right stick.
- The editor's Play now feeds input whenever it runs with the mouse captured, also in a scene of scripts with no
  `game_mode` or `player` (a double-click in the view captures the mouse there, `EditorSession::scripts_take_input`,
  so a single click still selects as before); letting go sends an empty frame.
- Lua: `engine.input.down(name)` (`held`), `pressed(name)` and `axis(name)` over the game's names; an unknown name is an
  error naming the known ones. Stubs in `docs/lua/engine.lua`.
- Headless `--input`: the game's action names, and `axis <name> <value>` (until the axis's next statement, or a range).
  `hold move_y -0.8` keeps its old digital meaning, so the recorded runs give the same JSON. MCP `game_input` takes the
  game's actions and an `axes` object, and runs for a scene with scripts and no built-in game.
- Mesh and hull colliders: `ColliderShape::Mesh` and `Hull` with `ColliderComponent::model`. `COLLIDER` lines of those
  shapes end in the model reference; other lines are unchanged and the version stays 8 (an older reader refuses the
  new shape words). The scene refuses Mesh on a kinematic or dynamic body ("A Mesh collider only works on a static body
  (or no body): make it a Hull to move, or make the body static"), and the physics world does too. `GameContent` turns a
  model's mesh into a `TriangleSoup` (cached, not for skinned models), given to `ScenePhysics` as a geometry source by
  the play session and the editor. A mesh is built once per soup and pose (`b3CreateMesh`, pose baked in, the scale
  given to Box3D, no mirroring) and freed when no shape uses it any more, so the editor's long-lived world does not
  keep a copy per edit; a hull from the posed and scaled points (`b3CreateHull`, at most 64 points). A model
  that is missing, skinned or empty is an issue with the entity's name and no body. Cooking and the editor's
  reference fixes follow collider models.
- Inspector: Shape lists Mesh and Hull, with a Model field for them. The view draws the selected entities' mesh and hull
  colliders edge by edge (up to 60000 lines, else their box), with Colliders on or off; others as bounding boxes.
- Tests: `input_tests` (7 cases: bindings read and written, bad lines with their line, the shooter's defaults against
  the old actions, dead zones, scale and inversion, a synthetic gamepad, last-device switching, presses kept between
  ticks); in `physics_scene_tests` a capsule walking across a mesh floor, a hull (also scaled) falling to rest on it,
  Mesh refused on a moving body and a missing model reported, and the selection's wireframe; in `character_mover_tests`
  a mesh ramp walked up and a half stick walking at half speed; in `engine_core_tests` the `COLLIDER` round trip with
  models; in `script_world_tests` names, `down` and `axis`; in `headless_tests` the game's names and `axis`; in
  `editor_remote_tests` `game_input` axes. Windows 861/861 (GNS on, so the 7 `networking_gns_tests` included).
- Not done: Android's touch controls still give the fixed actions through `InputMap::shooter_defaults()` (a game's
  own names are not mapped to touch); the pad is read only while the game holds the mouse; no real gamepad was tried
  (decision 6); the editor's wireframe and the scripts-only capture were not looked at on screen (no visible windows
  in this run).
- Review fixes: built meshes are freed with the last shape that uses them (they were kept until the world went, with
  their soups, so dragging a Mesh collider's center in the editor piled up copies); a mouse axis carries movement
  (`InputFrame::axis_motion`): frames that ran no tick add theirs up and a tick uses it up (`use_motion`), so
  `engine.input.axis` turns a script's camera by the same amount at any frame rate; while the pad drives, mouse
  movement adds up until it comes to `mouse_touch` and then counts in full, so slow aiming is not dropped; the
  scripts-only capture moved from a click to a double-click; plan 2.6 and `Scene.hpp` say what was built. Tests:
  `input_tests` (2 more cases), `script_world_tests` (`mouse_movement_on_an_axis_is_read_once_whatever_the_frame_rate`),
  `physics_scene_tests` (`a_mesh_no_shape_uses_is_freed_with_its_model`), and `editor_script_tests` checks
  `scripts_take_input` in Play, paused, ejected and Simulate.

### Slice 7: the Third Person template (done)

- `Templates/ThirdPerson/`: `Template.txt` (order 4, after Blank, Physics Shooter and Horde) and a project of its own in
  `Project/`, so a new project copies only what it needs: `Game.project` with its input lines (`MoveForward`...
  `MoveRight`, `Jump`, `Sprint`, `Roll`, `Shoulder` on keys, mouse buttons and pad buttons; `move_x`, `move_y`,
  `look_x`, `look_y` on keys, the mouse and the sticks), the Mannequin (the same file and ID, `3587bebaf186dc15`, as
  the shooter's; `ASSET_LICENSES.md` says so), plain materials, a rock model, two scripts, `Scenes/level.scene`, a
  `.mcp.json`, a `README.md` and `Tests/walk_to_goal.txt`. `tools/generate_project.py` (beside `Project/`, so not
  copied; `python -I`) writes the level, the materials, the `.meta` files and `models/rock.obj` (a lumpy icosphere),
  IDs from the paths' SHA-1 as the shooter's generator does. `.gitignore` lets `Templates/**/*.obj` in.
- The character: the Mannequin on a kinematic capsule (0.3 m round, 1.8 m tall) with `character_mover`
  (`step_height 0.4`, `max_slope 50`, so the level's 0.35 m and 45 degrees are well within it and 0.5 m and 55 degrees
  well beyond), and a primary camera with `third_person_camera`. `CharacterAnimation.lua` picks clips by speed and state
  as plan 2.7 asks: `Idle_Loop`, `Walk_Loop`, `Jog_Fwd_Loop`, `Sprint_Loop`, `Jump_Start`, `Jump_Loop`, `Jump_Land`
  and `Roll` (all in the glb, none missing), crossfading 0.2 s through the animator's blender; a roll on `Roll` carries
  the character 5 m/s along its facing for 1.1 s through `engine.character.move`. For the one-shot clips,
  `Entity:play(clip, blend, loop)` gained its third argument (false: once, holding the last pose); the stub and
  `docs/SCRIPTING.md` say so.
- The level, along -Z: steps of 0.2 and 0.35 m, a 30 degree slope to a 1 m ledge, 45 degrees to a 2 m ledge, 30 degrees
  down, a corridor 1.8 m wide with a ceiling 2.2 m up over its far half, a yard of five dynamic crates (one alone, three
  stacked) and the rock on a Mesh collider, and the goal; beside the way, red, a 0.5 m step and a 55 degree slope; a low
  wall round it all. `Goal.lua` announces "Goal reached" on the HUD (the untimed HUD's `last_event`) when the Player is
  within 1.2 m, and wins 1.5 s later, so the message shows before YOU WIN.
- `.mcp.json` runs `"command": "engine_mcp.exe"` with `--project .`. `create_project_from_template` takes the relay's
  path (`mcp_relay`), and the Project Browser passes the `engine_mcp.exe` beside the editor: the copy's command becomes
  that full path with forward slashes (`point_mcp_config_at`), so Claude Code started in a new project finds the relay
  wherever the project is. A copy made by hand keeps `engine_mcp.exe` (PATH); the README and `docs/MCP.md` say how.
- Tests in `project_template_tests` (4 new cases, 12 in all): the template listed fourth with its files; a project made
  from it (its `.mcp.json` pointed at a relay path with a non-ASCII folder, the escaping of `point_mcp_config_at`, the
  input bindings with keyboard, mouse and pad), loaded in an `EditorSession`, played with no setup issues, script errors
  or run issues on `Idle_Loop`, edited, saved and packaged, with the template's every file hashed before and after
  (unchanged); the recorded walk played in-process as `run_headless` plays it, checked after every tick: the camera
  never inside anything but the character (a sphere of 95% of its radius), its arm pulled in somewhere, the character up
  on the 2 m ledge, every one of the eight clips played with a crossfade and `Roll` once, "Goal reached" on the HUD and
  then won, `"phase":"won"` and `"last_event":"Goal reached"` in the state JSON, and `run_headless` giving the same last
  line; and from the editor's Play, the 0.5 m step stopping the character at its face, the 55 degree slope at its foot
  (never above the ground), the 0.35 m step climbed, and a crate pushed half a metre.
  Windows 869/869 (GNS on).
- Docs: `CLAUDE.md` (layout, Templates), `docs/EDITOR_GUIDE.md` ("The Third Person template"), `docs/MCP.md` ("Try it
  with the Third Person template"), `docs/SCRIPTING.md` and `docs/lua/engine.lua` (`play`'s `loop`).
- Not done: the template was not opened or played in a visible editor window, and its look (lighting, the materials,
  the Mannequin's crossfades on screen) and the gamepad bindings on a real pad were not seen (no visible windows in this
  run); no picture for the Project Browser (`picture` is optional). Claude Code driving the template end to end is
  slice 8.
- Review fixes: the 55 degree slope case now checks the character grounded on every tick, never above 1 cm, and
  stopped within half a metre short of the slope's foot (it ends at z = -15.85; it allowed 0.45 m of climb before), and
  the 0.5 m step case checks it grounded too; `script_world_tests` gains
  `play_loops_by_default_and_plays_once_when_asked` (`Entity:play` with no `loop` loops with the 0.2 s blend,
  `play(clip, nil, false)` plays once and keeps the 0.2 s blend); `Tests/walk_to_goal.txt`'s header and `docs/MCP.md`
  say that `--input` is a path from the current folder, so the walk is run from the project folder or by full path;
  plan 2.6 says the Third Person template names its own input. Windows 870/870 (GNS on).

### Slice 8: Claude Code end to end, builds, the report (done but for Claude Code's own run)

- Claude Code end to end (`docs/evidence/m10-mcp`): a project made from the Third Person template in a scratch folder,
  the editor started with `--hidden --mcp --mcp-dir <scratch> --project <project> --scene <project>/Scenes/level.scene`
  (with `--project` alone it opens a starter scene, not the start scene). Claude Code CLI 2.1.318 started the relay
  from an MCP config and listed the 31 tools, but both runs stopped before the first model turn: the CLI on this PC is
  signed out. The same steps were driven through the real relay by a scripted JSON-RPC client (`scripts/`): a platform,
  a 27 degree ramp and a door with `Scripts/Door.lua`, each a named `MCP:` step; the level won through `game_input` at
  tick 800; captures in Play and after `camera_focus`; saved, and the saved project still won by
  `Tests/walk_to_goal.txt` headless; four undos back to the start, every entity as before.
- Found and fixed there: `script_check` refused a script that did not exist yet, so a new script could not be checked
  before `script_write` made it. A path `script_write` would create is now checked under that name and the result
  says `"new": true` (`EditorSession::check_new_script`; `docs/MCP.md`). Test
  `editor_remote_tests.script_check_checks_a_new_script_before_script_write_makes_it`.
- Fresh Windows build `build-m10-windows-msvc-release` (GNS on): 0 warnings in our code, 871/871; the working
  folder 871/871 (`docs/evidence/m10-builds/windows.txt`). The Milestone 5 timing test
  `names_resolve_from_other_threads_while_the_index_changes` was made robust under load with its checks unchanged.
- Android (`build-m8-android-arm64`): 22 distinct warnings in M10 code (`-Wdouble-promotion`, one `-Wreorder-ctor` in
  `json.h`) fixed by writing the conversions out; 0 warnings, both APKs built. No phone reachable, so no device tests
  (`docs/evidence/m10-builds/android.txt`).
- Real input (`Tests/RealInput/milestone10.ps1`, `docs/evidence/m10-realinput`): Edit > Allow MCP Control, the relay's
  `initialize` and `editor_status`, **MCP connected** shown and gone, Play, the mouse orbiting the camera round the
  character, Stop, a clean close: 12/12 on the third run. Run 1 stopped when a Windows Firewall prompt (from another
  run's `networking_gns_tests.exe`) lay over the editor; `InputDriver.psm1` now refuses to press on a point another
  window covers. Run 2 failed two checks on the script's own bugs (a byte-order mark before the first message; a
  whole-window picture comparison), fixed.
- Not done: Claude Code's own model run (needs `claude auth login`, then step 3 of the evidence README again); the
  template walked with real keys; a real gamepad; anything on the phone. Known issue seen: the template's Play opens on
  the built-in start screen titled "PHYSICS SHOOTER". All in `docs/MILESTONE_10_REPORT.md`.
