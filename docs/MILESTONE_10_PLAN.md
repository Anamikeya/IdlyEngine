# Milestone 10 plan: an agent toolkit and a third-person core

Branch `milestone-10`, worktree `D:\AI\GameEngine-Integration`, from `main` at `2cc7074` (Milestones 7, 8 and 9 merged
and pushed 2026-12-12). **Status: approved 2026-12-12** ("yes start": the recommended option on decisions 1-5; no answer on a gamepad, so gamepads are tested with synthetic state only). Do not merge into `main` or push without
the user's approval.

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

- **Actions defined by the game.** `Game.project` gains an `[input]` section of named actions (buttons) and axes, each
  bound to keys, mouse buttons and movement, and gamepad buttons and sticks. Dead zones and inversion are
  settings. Templates and the shooter get the bindings they use today, so nothing changes for them. The fixed enum
  stays as a fallback for scenes with no `[input]`.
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
