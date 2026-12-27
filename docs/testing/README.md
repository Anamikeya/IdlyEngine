# Testing

## Running

```powershell
./cmake/scripts/dev-shell.ps1 ctest --preset windows-msvc-debug          # everything
./cmake/scripts/dev-shell.ps1 ctest --preset windows-msvc-debug -L physics
./cmake/scripts/dev-shell.ps1 ctest --preset windows-msvc-debug -L smoke          # headless smoke tests
./cmake/scripts/dev-shell.ps1 ctest --preset windows-msvc-debug -R connection_manager
build/windows-msvc-debug/bin/physics_tests.exe --list
build/windows-msvc-debug/bin/physics_tests.exe --run free_fall_matches_gravity
build/windows-msvc-release/bin/engine_editor.exe --smoke                  # GPU smoke; opens a window for a few seconds
```

`engine_editor --smoke` and `--render-test <folder>` are not CTest entries by default, because they need an interactive
desktop. Configure with `-DENGINE_EDITOR_GPU_TESTS=ON` to register them as `engine.editor.gpu` and `engine.editor.render`.

Real mouse and keyboard runs are scripts, on a Release build, with no one using the machine:

```powershell
powershell -ExecutionPolicy Bypass -File Tests/RealInput/shooter_acceptance.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/editor_workflow.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/editor_ux_phase1.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/editor_ux_phase2.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/editor_ux_phase3.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/editor_ux_phase4.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/editor_ux_phase5.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone5_effects.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone5_animation.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone5_ragdoll.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone6_scripts.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone6_shooter.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone7_player.ps1 -Player <engine_player.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone7_package.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone7_shipped.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone11.ps1 -Editor <engine_editor.exe> -Output <folder>
powershell -ExecutionPolicy Bypass -File Tests/RealInput/milestone13_scripts.ps1 -Editor <engine_editor.exe> -Output <folder>
```

They use a settings folder of their own (`--config-dir`, and the player's `--user-dir`) and find controls by name (`--ui-map`).

They read the editor's `--game-log` and the files on disk, and save captures. `SendInput` goes to whatever has focus, so
`Tests/RealInput/InputDriver.psm1` waits for an idle desktop and stops the run if the editor loses focus or the cursor moves
without it, and, through a wait in which the run sends nothing (`Wait-Untouched`), if anyone uses the mouse or keyboard,
as the game would take their input. A stopped run exits with code 2 and proves nothing either way; run it again.

## Framework

`Tests/Framework` is a small self-registering framework with no third-party dependency, so it
builds wherever the engine builds, including future mobile targets.

```cpp
#include "engine/test/test.h"

ENGINE_TEST(my_case) {
	ENGINE_REQUIRE(setup_ok);         // aborts this case on failure
	ENGINE_CHECK(x == 1);             // records the failure and continues
	ENGINE_CHECK_EQ(a, b);            // prints both values
	ENGINE_CHECK_NEAR(v, 9.81, 1e-3);
}
```

Register an executable with `gameengine_add_test_executable(<target> LABELS ... SOURCES ...
LIBRARIES ...)` (`cmake/GameEngineTesting.cmake`). After each build the executable is asked for
`--list`, and every case becomes its own CTest test named `<target>.<case>`. Each case therefore
runs in a fresh process, which isolates process-global state such as Box3D's world table.
Case names must be unique within an executable. Cases that assert a time are named after
`SERIAL_CASES`; CTest runs them with nothing beside them (`RUN_SERIAL`).

## Current suites (1,191 CTest entries, 2026-12-26)

| Executable | Labels | Cases | Covers |
|---|---|---|---|
| `physics_tests` | physics, unit | 58 | World lifecycle and limits, config validation, move semantics, Box3D memory release, fixed step and catch-up, free-fall accuracy, bitwise determinism, body/collider lifecycle, stale/foreign handles, input validation, mass, rest/sleep, impulses, kinematic targets, filters, moved/contact/hit/sensor events. Milestone 4: raycast hit and miss, ray filters, ignored body and sensors, collision filters, impulse direction and mass response, off-center spin, wake on impulse, static and kinematic refusal, rotation lock. Milestone 5 (`joint_tests.cpp`): ball joints holding their cone and twist limits, a hinge, joint friction, filter joints, bad joints refused, joints going with their bodies, disabled bodies, angular impulses, swing and twist as Box3D measures them; the ragdoll builder on a generated person: which bones get bodies and how they are sized, hands and feet riding on the bones above, joint frames at rest, per-bone settings, problems, the part limit, the handoff velocity, and limits widened to fit the starting pose |
| `physics_scene_tests` | physics, integration | 78 | Real Box3D world against the real `Scene`/`CommandBus`, authored through scene components: entity-to-body mapping, pose publish via a history-free bus, editor revision/undo isolation, feedback-loop guard, edit-mode follow, kinematic targets, parented transforms, unsupported hierarchies, scale rules, delete/undo restore, entities losing their components, resource release, contact and sensor events, collider rebuild, pause/reset, debug geometry, play/stop restore, >256-body publish split, owner-thread enforcement. Milestone 4: raycast entity mapping and filters, impulses, removed entities, hit events, reset. Milestone 5 (`ragdoll_scene_tests.cpp`): a ragdoll settling from six poses with its energy never rising, its joints holding and closing up and ending asleep on the floor; the same fall bit for bit; bodies that mirror no entity and never write the scene; the start velocity; ray hits naming the owner and the bone; shots on the nearest part; the owner's body sitting out; ragdolls going with their entity and a reset; contacts naming the owner; bad ragdolls refused; debris capped at 64 oldest first, gone two seconds asleep or past its lifetime, mirroring no entity and left out by rays; bad debris refused |
| `gameplay_tests` | gameplay, integration | 85 | Input actions, walking, sprint, looking, floors and walls, jump, falling out, fire rate, ammunition, reload, hits, damage, score, impulses and mass, static walls, dynamic and moving targets, impact damage, bonus zones, pickups, win, loss, the clock and pause, determinism. The real sample scene: loads, settles, can be won, lost and restarted, the domino chain, the bonus zone, breaking glass. Milestone 5: an impact template with an emitter asks for particles instead of a mark. Milestone 5: enemies patrol facing the way they walk, stand at each end and ask for idle and walk clips; a shot one flinches and stands; a killed one with a Ragdoll asks for one with the shot's push and stays, without one it goes; footsteps raise dust where the foot lands; shots flash at the muzzle; glass breaks into shards and slivers the same way each time; hard hits raise dust once a cooldown; the sample's enemies patrol, flinch and fall, and the sample is won with them. Milestone 6 (`scripted_behavior_tests.cpp`): the sample's Mover, Pickup and BonusZone scripts against the C++ behaviors, side by side, every entity's transform and the HUD compared exactly after every tick, alone and in the whole sample over 1,200 ticks of shooting and walking; the vault's gate opens only once its room's targets have fallen, holds the player until then and slides into the wall; its button gives its prize once, from within reach; a button presses its target's script |
| `touch_controls_tests` | gameplay, unit | 10 | On-screen touch controls without a device (Milestone 11, slice 10): `Game.project`'s `touch_stick`, `touch_look` and `touch_button` lines read, written back and refused for names the game lacks; the layout for a game with no input lines equal to the Android host's recorded before (FIRE, JUMP, RELOAD, USE, their places and radii); Third Person's JUMP, ROLL and SHOULDER from its bindings; a game with Move actions and no move axes walking by a stick on its actions; a tap inside one frame; half a stick as half an axis, sprint at the rim; a drag as look movement used once; the last device touched driving, the screen never the gamepad; two buttons at once; fingers keeping their roles |
| `character_mover_tests` | gameplay, physics, integration | 24 | The kinematic capsule (Milestone 10): steps, slopes, ground snap, jumps, pushing, platforms; stopped by a placed instance (Milestone 12) |
| `third_person_camera_tests` | gameplay, physics, integration | 18 | The orbit camera (Milestone 10): pitch limits, shoulder, spring arm, and what Lua sets (Milestone 11) |
| `input_tests` | gameplay, unit | 11 | Named actions and axes from `Game.project`, keys, mouse and pad by synthetic state (Milestone 10) |
| `headless_tests` | player, integration | 17 | The headless player (Milestone 10): input files, states, captures, errors; `reference_json_unchanged` and levels of detail leaving the JSON as it is (Milestone 12) |
| `project_template_tests` | editor, unit | 15 | Projects made from templates; Third Person played to its goal, on its graph and by touch (Milestones 9 to 11) |
| `remote_tests` | unit | 35 | JSON, PNG, JSON-RPC, the tool table and the pipe of `Engine/Remote` (Milestone 10) |
| `editor_debug_tests` | editor, scripting, integration | 49 | Stopping a run in a script (Milestone 13, slices 3c to 3e): the tick on its own stack, with its caller's floating-point mode and its exceptions; breakpoints, steps, breaks and errors stopping Play while frames, updates, reading and `script_check` go on; every change refused with the place, the session's and MCP's, whose tools are each in one of two lists; imports, drafts, poses and drags; the selection; input dropped and let go; a script saved meanwhile taken at the tick's end; breakpoints judged by the text that runs; time stopped in no measurement; Stop, Restart, a loaded scene and the session's end, with `on_stop`; the Physics Shooter and Third Person stopped 100 times and ending as without; a hidden editor closed while stopped, its Inspector and its Message Log; the `debug_*` tools: whose a breakpoint is, where each stops or why not, steps answered in the same call, texts of any bytes, pages, and `command_run` with every command at a stop; what the Script Debugger shows (stack, values that open, an error, an older text), clicks that set breakpoints, breakpoints that follow their lines, before a tick runs a changed text, and are remembered, and a session by clicks and keys in a hidden editor (`--ui-steps`, given to ImGui alone) that leaves unsaved text as it was |
| `editor_remote_tests` | editor, integration | 60 | The editor's end of MCP: every tool, waits while the user is busy, the relay with a hidden editor (Milestone 10); instance sets (Milestone 12); `script_profile` (Milestone 13): a slow script, its callback and entity named in one call, after Stop too whatever `on_stop` cost, a spawn's work counted once, the last ticks, a hot reload, what is not recorded or not exact, and, run alone, under 10 % of the scripts' time unexplained on the Mover scene; the script checker's findings in `script_check`, `script_write` and `scripts_check`; an agent's whole debugging session with a hidden editor through the relay, and its Message Log; the panel opening when a client's step runs into the user's breakpoint |
| `editor_limits_tests` | editor, integration | 17 | Large and deep scenes in the editor (Milestone 12): chains of any depth, only the rows in sight drawn, 2,400 characters, warnings said once, a timed editing run, a timed run recording script costs only when asked (Milestone 13); most in a hidden editor; the Script Editor's list of findings, and `--package` printing them (Milestone 13) |
| `editor_scene_file_tests` | editor, unit | 5 | The Asset Browser's Scenes: open, set as start, duplicate, rename, delete (Milestone 9) |
| `fiber_trial_tests` | scripting, unit | 12 | Lua and sol2 on a Windows fiber, stopped and continued (Milestone 13, trial 0b): errors, aborts, stops inside a sort, a call from C++ and an error's handler, stack use, the floating-point mode; no engine code, Windows only |
| `script_stub_tests` | scripting, unit | 10 | `docs/lua/engine.lua` against the bindings: the names (Milestone 10) and the types (Milestone 13): each parameter, field and operator with every kind of value, results, Lua's own libraries; and that the correct but unusual scripts of `Tests/Scripting/unusual` run |
| `script_debug_tests` | scripting, gameplay, integration | 30 | The script debugger's stops (Milestone 13): arming moves no count and no budget stop; breakpoints, steps and break on error in every callback, a sort, a module, a spawned entity's `start`; an overflow of Lua's stack, which comes earlier when armed; coroutines; a tick ended while stopped; a run with stops is the run without; that the player and Dead Signal do not hold it |
| `script_check_tests` | scripting, unit | 34 | The script checker (Milestone 13). Its rules: no finding on the shipped scripts, the evidence scripts and `Tests/Scripting/unusual`, only the listed ones in scripts inside tests; each mistake at its line and column; which local a name means, as Lua's compiler sees it; time (serial); that the player and Dead Signal do not hold it. Its parser against Lua's own compiler: the tree written out as Lua compiles to the same code, for the shipped scripts, Lua's own test suite (read from `resources/lua/testes`, passed over without it), cut-off, damaged and random texts; numbers (under a decimal-comma locale too), strings, places, comments; depth, 1 MB and stack use |
| `dead_signal_tests` | dead_signal, unit | 16 | Dead Signal's rules, bots and replication (Milestone 8); built with GNS only |
| `networking_gns_tests` | networking, gns | 9 | GameNetworkingSockets on 127.0.0.1 (Milestones 8 to 11); built with GNS only |
| `asset_tests` | assets, unit | 103 | Paths and stable ids, OBJ, TGA, PPM, `.meta`, database catalogue (scripts catalogued and copied as text), cache/reload/revision/unload, missing and failed files, scan issues. GLB: geometry, transforms, mirroring, materials, embedded images, warnings, invalid and unsupported files, real models from the dependency tree. PNG and JPEG decoding and rejection. `import_file` naming, ids, and leaving nothing behind on failure. Milestone 4: all five maps and their color spaces, alpha and sides, broken secondary maps, tangents, material text and files, `.hdr`, background import. Milestone 5: `.effect` text round trip, the documented example, rejection of bad files, create, save and reload, preparing and importing. Skins and clips (`skin_tests.cpp`, GLBs built in memory): skeleton math, bind-space vertices and weights, the nodes above the joints and model scale, the 4 strongest influences, rigid parts under a joint, linear, step and cubic clips, refusing what cannot be drawn, split joint matrices, and Fox from the dependency tree. Clip events in `.meta` files: sorted, quoted clip names, bad events refused; saved by the database without re-importing the model, kept by a rescan and a move. The sample's enemy, Quaternius' mannequin: its skeleton and 46 clips. Slice 7 (`virtual_path_tests.cpp`): package names in any case and their file, a bare name two assets share as a conflict that the extension resolves, malformed and unmounted names, redirector chains followed and dangling ones named, loops refused by name, the 32-redirector limit, assets winning over redirectors, mount points, resolving from four threads while the index is replaced, the redirector file format, moves leaving redirectors and taking a name back, and scans cataloguing and removing them. Milestone 7 (`content_pack_tests.cpp`): SHA-256 against the standard digests; a content pack holding its files in path order and the same files giving the same bytes; paths a pack cannot hold refused; a damaged pack refused and saying how (a file's bytes, its index, its header, its length, another file, a later version, and indexes whose hash matches but name a path out of the root, out of order or outside the data); the sample's whole asset folder read from a pack exactly as from the folder, every kind of asset; and a pack's database refusing every write |
| `systems_smoke_tests` | integration, smoke | 1 | OBJ asset sizes a collider, physics drives a scene entity, `extract_frame` sees the published pose |
| `editor_dependency_smoke` | editor, smoke | 3 | `gameengine::imgui` renders frames through ImGui's null backend (no window, no GPU); `gameengine::imgui_text_edit` draws a Lua script with a line marker and keeps its text; `gameengine::glfw` links and reports its version without `glfwInit` |
| `editor_ux_tests` | editor, unit | 78 | The editor's foundation without a window: chords, command registry, context routing, input blocks, conflicts, keymap files, the default command table and its generated document, bus and session transactions, history order and jumps, gizmo drags, selection, property tables |
| `editor_viewport_tests` | editor, unit | 49 | The viewport without a window: the camera state machine and every navigation mode, field of view, eased moves, framing, rays, snapping to the floor, vertex snapping, Alt+drag, hiding, view state files, orthographic views, grid and show flags, settings files. Milestone 5: a pose is drawn but never edits the scene, and picking and vertex snapping follow it |
| `editor_instances_tests` | editor, unit | 31 | Instance sets in the editor, without a window (Milestone 12, slice 2c): clicks find the instance that entities in its place would give; selecting, dragging, Alt+drag, duplicating, deleting, hiding, snapping and copying single instances, each one undo step; selected and hidden indices following every edit, undo, redo and given-up transaction, 400 random ones among them; hidden instances kept by the saved scene's numbering, and shown for good once unhidden; several sets' placements edited together; breaking out and gathering; Play. One serial case asserts a gizmo step of one instance among 20,000 under 4 ms |
| `instanced_drawing_tests` | renderer, integration | 20 | Instance sets through the real renderer in a window never shown (Milestone 12, slices 2b, 2c and 3): the picture of the same pieces as entities, also with hidden and outlined ones; levels of detail by size on the screen, with hysteresis, for shadows and outlines too, and the change of picture at a switch; needs OpenGL 4.1 |
| `editor_panels_tests` | editor, unit | 31 | What the panels stand on, without a window: folders and their undo, lock and hide, copy and paste, grouping, moving assets and fixing references, property and component text, thumbnail decoding, panel shortcuts |
| `editor_workflow_tests` | editor, unit | 39 | Reaching things by typing and running without leaving the editor, without a window: fuzzy scoring and ranking, the real commands found by typing, console variables, actions, suggestions and history, simulate and eject, which keys work while the game holds the keyboard or a text field has it, asset type names |
| `editor_feedback_tests` | editor, unit | 33 | What the editor says and how it answers, without a window: the message log and its filters, links, toasts, tasks, cancelled imports, the cheat sheet, tooltips, typing during a gizmo drag and the exact change it makes |
| `editor_effects_tests` | editor, effects, unit | 11 | Particle effects in the editor, without a window: making and placing an effect, the edit-mode preview and its switch, hidden emitters, live drafts that keep living particles, saving as one undo step, assigning, renaming, a missing effect, Play mode's own particles, restart, an effect's image and its lifetime, the Details table, and how frames clean particle batches |
| `editor_animation_tests` | editor, animation, unit | 10 | Animators in the editor, without a window (GLBs built in memory): placing an animated model gives it an animator that plays while editing and adds nothing to the scene or its history, the preview switches, scrubbing, posed bounds, choosing a clip with undo; Play ticks with the fixed step, crossfades, pause and step, Stop; an entity attached to a joint is drawn, picked, moved by `set_world` and a drag on it, and stays on its parent for an unknown joint; clip events in the `.meta` with undo, firing as the clip plays, read by a new session; clips from another model by joint name and the problems reported; bone lines; the skeleton and clips of a model nothing uses are freed |
| `editor_ragdoll_tests` | editor, physics, unit | 8 | Ragdolls and debris in the editor, without a window, with Fox from the dependency tree: Fox's plan sized as it stands, bone settings and the problems reported, falling in Play from its walk where the pose was and never reaching the scene, moving on as the pose was moving, a shot pushing the part hit, standing up and Restart, going with its entity, the Show Ragdolls outlines, debris drawn like its template, never picked, gone once settled, capped and taken by Stop |
| `editor_script_tests` | editor, scripting, unit | 29 | Scripts in the editor without a window: saving in Play reloading the running script with its state, a broken save keeping the last good code, a change by another editor seen within half a second, and saving while editing changing what Details reads; checking typed text without saving it, and the external editor's command; Play running them with the entity's own values, printing with script and line, `on_stop`, and Stop putting the scene back, and Simulate running them too; an error in Play stopping only the instance that made it, with its line, function and entity, and a script that cannot load reported when Play starts; New Script's template, by package name, read and running; assigning a script in one undo step and only a script; values of all seven types kept only where they differ from the defaults, in name order, refused when of the wrong type, undone, and turned into what the script sees; a value the script no longer declares kept until removed; a broken script's line and reading it again once mended; a script that never ends at its top level stopped; values saved in format 8; copies pointing their links at the copies, keeping links to entities in the scene and clearing those to none; renaming a script updating the component, an asset value and the script's name; instances selected in a level a script loaded not taken for the open scene's (Milestone 12, slice 2c); what scripts cost and the run's times kept after Stop until the next Play, and started again by a scene a script loads (Milestone 13); the script checker (Milestone 13, slice 2c): a misspelled name found and still saved and played, names looked up in the open project and compared with what Play says of each, the one line when Play starts, the whole project (and no finding in the shipped ones), the marks and rows of the Script Editor; the script a row of the Script Performance panel opens; and findings noticed as out of date once an action, script or scene they go by has changed |
| `editor_shooter_tests` | editor, gameplay, unit | 7 | The Physics Shooter sample in Play without a window, the session carrying out what the game asks: enemies walk, flinch on top of their walk and fall as ragdolls that stay down, and stand in their idle clip at the ends of their patrols; footsteps raise dust and shots flash at the muzzle; glass breaks into debris drawn like its shard, gone once settled; Stop leaves the editor scene as it was. The stress scene holds what its performance numbers claim: ten enemies walking and 5,000 particles alive, with animation and particle time counted apart from gameplay. Milestone 6: the vault's scripts run in Play through the project's asset database, its gate opens and its button pays, with no script error, and Stop leaves the scene as it was. Slice 6: the scripting performance scene holds what its numbers claim, 500 cubes each moved by Mover.lua beside the vault's two scripts, at their exact heights after a second, with script time counted apart |
| `editor_package_tests` | editor, unit | 8 | What makes a project a game to package (Milestone 7), without a window: the sample's project settings from its `Game.project`, a project without one getting defaults named after its folder and starting with the open scene until they are saved, refused values left unwritten, a file that does not read giving the defaults and why, and no settings without a project. Slice 4, Package Project as the editor runs it, on its worker with the real player kit: the sample packaged into exactly its 22 files, the program the player byte for byte, each file as the manifest says, the pack holding the game's settings, scene and assets, and the notices the libraries and the sample's credits; nothing written outside the folder, not in the project, the kit or beside the folder, and nothing left over; a second package over the first giving the same bytes and leaving someone's file alone, and a renamed game's old program and pack removed; someone's folder refused and left as it was, one inside the asset folder refused, and Cancel stopping before anything is written; one package at a time, and none without a project or a folder; the script checker's findings beside a package made all the same (Milestone 13) |
| `engine.editor.package_command_line` | editor, package, integration | 1 | `engine_editor --package <project> <folder>` (`Tests/Editor/package_command_line_test.cmake`): the sample packaged into a new folder with its files and no staging folder left, packaged again over it with the same manifest and pack, and refused for a folder with someone's file in it, which is left as it was |
| `editor_asset_path_tests` | editor, assets, unit | 8 | Slice 7 in the session, without a window: the selection mirrored as Flecs tags and the outline marks read from them, which never reach the scene, its history or its file; a selected group outlining its members; Play tagging the runtime copy only; package names in any case; a rename to a package name leaving a redirector that old names follow; a reference whose ID is gone found through the redirector; Fix Up Redirectors rewriting a closed scene file, the open scene as one undo step, and a material, then removing the redirector; loops and dangling redirectors kept, and none of it in Play |
| `animation_tests` | animation, unit | 35 | ozz-animation as the engine builds it (5 cases): a skeleton and clip built in code, sampled, blended, archived, an invalid clip refused. `Engine/Animation` (14): a rig keeps the model's joint order whatever ozz's, broken skeletons refused, clips at known times, looping, speed and playing backwards, crossfades, layered clips as differences, events crossed across loops and backwards, the joint world query, clips from another model by joint name, two-bone IK reaching, out of reach and at weight 0, restarts only on authored changes, bit-for-bit determinism, and every Fox clip. Poses compare at ozz's key precision, about 0.5 mm per metre |
| `scripting_tests` | scripting, unit | 50 | `Engine/Scripting` (20 cases): hot reload keeping each instance and its state, adding a new property's default, and a broken version keeping the last good one; a changed module running again the scripts that require it; a script class and its properties in the order its text names them, instances with defaults, overrides and a wrongly typed override, entity order, `print` with its script and line, a failing call stopping only its instance with the line and a traceback, load errors (syntax, no table, bad names and values, a callback that is not a function), the sandbox (no io, os, debug, package, files or bytecode), separate globals per script, `require` once, missing and in a cycle, runaway loops stopped even through pcall, xpcall, coroutines and load, the default budget timed, the memory limit, seeded random numbers, Vec3 and Color as values, values made by the thousand having no finalizer and gone after one collection (Asset keeping its own), Vec3's operators computing and refusing as they did through sol2, inspecting a script, and finding scripts by package name. Lua 5.4.9 and sol2 as the engine builds them (7): the pinned release, only the libraries opened, a script calling C++ types and functions and C++ calling the script, errors naming the script and line, an engine exception becoming a Lua error that `pcall` catches, a Lua error unwinding C++ frames (Lua is C++), and the same table order in two states (the fixed hash seed). What scripts cost (Milestone 13, 9): a call's instructions exact whatever ran before it, agreeing with the budget's, and exact too where long-string lookups make the budget lose some; recording changing no budget stop, error or count; times (a test's clock), failures, skipped calls and removed instances in their rows; the clock read once between calls in turn; what was recorded staying as it was once recording stops; a hot reload starting again, with the time its share is of; coroutine users marked; the recorder staying bounded |
| `script_world_tests` | scripting, gameplay, integration | 26 | Scripts in a running world: the real scene, command bus, Box3D and game, ticked as a play session ticks them. `start` once before the first `tick`, `late_tick` after physics; moving entities and reading the change at once, world positions under a scaled parent; spawned copies starting on the next tick and destroyed ones stopping; rays, impulses and velocities; triggers and hits reaching both entities; damage and death from the game's rules, score, time and winning; input by action name; a destroyed entity and a missing game as errors at their line; and a run with physics, random pushes and table order repeating tick for tick. Milestone 7: `engine.game.load_scene` asking for a scene at the end of the tick, the last ask of a tick winning, with or without a game, and names that are not a scene's errors at their line. What scripts cost (Milestone 13): every piece of a tick counted once, a spawn's load included, with loading at the start and `on_stop` apart; the same game and the same numbers with recording on, off and with an editor reading values between ticks |
| `runtime_tests` | runtime, integration | 40 | The game's runtime with no editor (Milestone 7, `Engine/Runtime`): the sample played on a `PlaySession` from its folder, its enemies walking with footsteps, the vault's two scripts running, and a frame's models, lights and sky all found; two runs from one scene and one input agreeing tick for tick; the sample played from a content pack exactly as from its folder, scripts included; `Game.project` written and read, its defaults, the names, paths, credits files, windows and lines it refuses, a project's scene files, and a project without one. Slice 5, scene loads: a script's load ending the run at the tick that asked however the frames fall, `on_stop` for the old scene, and the new one going on fresh from tick 0 with its own scripts and game, going as the old one's was; a load asked from C++, names that are not a scene's refused, and a paused run and a waiting game staying so in the new scene, neither an update nor a step ticking the old one once asked; Milestone 13, slice 4: `Game.project`'s `phone_graphics` line read, written back and refused past its ranges, the defaults, the line and the start's extras in their order, and no game but the district having one |
| `play_parity_tests` | editor, player, integration | 7 | The same run in the editor's Play and in the player (Milestone 7, slice 5), each driven as its window drives it, frame, look, keys and update, with one input of walking, turning, firing in bursts, jumping, reloading and using: the sample for 900 ticks, the player's from its cooked pack, every entity, the HUD, the particles alive and the scene the same after every tick; a game whose scripts load a second level and back, three loads in 500 ticks at the ticks that asked, the editor's first level from memory and the second from the project, the player's from its pack, the same tick for tick across each load; Restart starting the scene being played again in both and the player's start screen the first; and a scene that is not there reported by both, the editor as a script error and the player in its log, with the game going on in both, the same |
| `package_tests` | package, integration | 16 | Cooking (Milestone 7, `Engine/Package`): the sample cooking to what its scene uses and nothing else (its models, sky, scripts, materials and their maps in; the other scenes' assets and the scripts it does not run out), each asset with its `.meta`; the cooked pack playing the sample with every asset found, and the same project cooking to the same bytes; a reference to nothing named with its scene, entity and component, and the pack refused; references only a redirector finds, in a scene and in a material, pointed at the asset with no redirector shipped; scripts bringing the modules they require, not one commented out, and a missing one named. Slice 4, the package folder (`package_folder_tests.cpp`, with the player kit the build puts beside the test): the manifest read back, and what is not one refused, paths out of the folder above all; the DLLs Windows has and Visual Studio's, which it does not, and its debug ones; the player importing only Windows' DLLs and the runtime beside it, and programs that are text, cut short or missing refused without reading past their end; the sample's package holding the player, the fourteen materials, the four runtime DLLs it imports and the notices of the thirteen libraries in it with the sample's credits; a kit, runtime, credits file or settings missing named, and nothing written; the folders a package may go into (none, empty, an earlier package's) and those it refuses (someone's, a file, inside the asset folder, someone's file in the way, a damaged manifest, a package that did not finish); Cancel before it starts and four megabytes into its pack, and the program held open as by the game running, each leaving the folder as it was, and then the same bytes again. Slice 5: a scene a script loads by a name written as text packaged with all it uses, one in a comment or a variable not followed, and a name that is not in the project or not a scene the script's problem; the script checker's findings listed and stopping nothing (Milestone 13) |
| `player_tests` | player, integration | 22 | The standalone player without its window (Milestone 7, `Engine/Player`): its settings starting from `Game.project`, written and read back with nothing left beside them, and a damaged `settings.ini` keeping the defaults for each value it cannot use, naming each; the resolutions offered on a screen; the log, one file a day with each run added; the game opened from its folder and from its pack alike, and the pack's game played with every asset found; a missing pack, a cut-off one, one whose header is not a pack's and one with a changed byte refused with what to do; the start screen with the run waiting at its first tick; Play, Esc, Settings and Back, Resume, losing the window, Restart, the start screen and Quit, with what each does to the run and its input; a game won or lost ending on its own screen; the frame through the scene's camera, and the game log's fields; what scripts cost recorded only when asked, kept from the run that was played, and the perf log's lines for it (Milestone 13) |
| `effects_tests` | effects, unit | 15 | The particle system: rate and bursts per cycle, stopping without a loop, motion and death, gravity and drag, the cone and speed range, a rotated emitter, local space, floor bounces, size and color curves in linear light, the particle cap, one-shots and their limit, waiting emitters, following the emitter list and restarting on an edited effect, seeded determinism, bad input |
| `horde_tests` | horde, unit | 29 | `Engine/Horde` by itself. Milestone 9: ways round walls, spreading apart, spawners, hits, attacks, rays, the same horde from the same seed. Milestone 12, slice 6 (`horde_navigation_tests.cpp`): the flow field in tiles against the whole one, turned walls cell by cell, 500 agents through streets, a target that moves, or steps out of its tile and back, a small budget, closed walls with cells of 0.25 to 2 m, ground closed off all round, a target on a wide block, kept fields against new ones, determinism, avoidance; three timed cases, run alone |
| `networking_tests` | networking, unit | 62 | Serialization, loopback transport, connection manager |
| `online_services_tests` | online, unit | 7 | NullOnlineService |
| `engine_core_tests` | none | 1 entry, 51 scenarios | `engine.core.acceptance`: scene, commands, undo, components, serialization of all format versions (version 7's EMITTER, ANIMATOR, ATTACH, RAGDOLL and RAGBONE; version 8's SCRIPT with all seven value types, its command, links following a duplicated subtree, and refused values), malformed input; Milestone 6: batches of names, transforms and components committed in place giving what the whole-scene path gives, to the bit, with the same errors, receipts and undo, with and without history, and the structure revision moving only with more than transforms; Milestone 12, slice 1c: random batches of every command, undo, redo and transactions taken back committed in parts giving what committing the whole scene gives (`structural_commits_match_whole_scenes`), a scene replaced in the middle of a batch against results written out in the test, as that path has nothing else to be compared with, `CreateEntities` as one commit and one undo step (`bulk_create`); slice 1d: numbers written as an `ostream` writes them and read as `from_chars` reads them, scenes read in pieces, cut short, from a stream that breaks and under another locale, and the words of the reader's refusals; slice 2a: the list of placements against a plain vector, the INSTANCES record (round trip, limits, refusals), the commands on instance sets with their undo and refusals, random edits under which an index kept with its revision never means another placement, when that revision stays, placements refused where they would overflow in the world, and an edit's undo step holding only the blocks of placements it changed |
| `engine_renderer_tests` | none | 1 entry, 9 scenarios | `engine.renderer.snapshot`: frame extraction, cameras, lights, handle validation, owner thread |
| `engine_editor_tests` | none | 1 entry, 18 groups | `engine.editor.acceptance`: session behavior without a window, including the 13-step acceptance workflow, Play mode, physics, assets, materials, lighting, background import, resource release, the project a scene file belongs to, and the shooter in Play mode |

The GPU smoke (`engine_editor --smoke`) opens a real window and checks by readback: surface color, scene lights
replacing editor lights, Play and Stop isolation, resize, and the orientation of an imported texture.

`engine_editor --render-test <folder>` opens a real window and compares pixels: base color, sphere winding, map color
space, alpha mask and blend, single and double sides, normal map direction, metallic-roughness, occlusion, emissive, a
missing map, shadows at each quality and off, IBL, intensity, exposure, skybox, sky orientation, spot and point lights, GPU
resource lifecycle, particles (additive light, strength, the soft dot's edge, alpha covering and blending over a lit wall, the
preview switch and freeing a batch's GPU buffers), skinning (a bar at rest against its unskinned twin, a pose moving the
predicted pixels, culling by the pose's box, a pose of the wrong size, freeing, and Fox at rest and in a frame of its Run clip),
animation (placing an animated bar gives it an animator, which poses it from its clip; a cube attached to the tip joint is
drawn on it and follows it; the scene revision does not move; Fox walking through its animator), ragdolls and debris (Fox
falling in Play as a ragdoll and drawn where its bodies lie, posed; debris drawn like its template, and gone on Stop), the
selection outline (a ring all round a selected cube, in orange, with no pixel changed inside its silhouette or away from it, and
the same ring over a wall that hides the cube), a PBR model and the sample's lighting test scene. Captures go to the folder for
inspection.

`Tests/RealInput/milestone5_animation.ps1` drives the Animation panel with real mouse and keyboard input (see
`docs/evidence/m5-animation/`), and `Tests/RealInput/milestone5_ragdoll.ps1` the Ragdoll in Details, Simulate, Ragdoll Selected
and Drop Debris (see `docs/evidence/m5-ragdoll/`). `Tests/RealInput/shooter_acceptance.ps1` plays the shooter: its steps
17 to 22 check Milestone 5's enemies and effects, and winning takes the enemies too. `Tests/RealInput/milestone5_asset_paths.ps1`
(slice 7) selects with a click in the viewport and checks the outline, renames a material to a package name, types the old
name in a Details field and takes it through the redirector, then fixes up redirectors and checks the scene file on disk (see
`docs/evidence/m5-asset-paths/`). `Tests/RealInput/milestone6_scripts.ps1` (Milestone 6, slice 4) makes a script, types it in
the Script Editor, saves it with Ctrl+S, gives it to a target through Details, plays it, saves it again while playing and
broken, follows the error's link to its line, and saves the scene with it (see `docs/evidence/m6-scripts/`).
`Tests/RealInput/milestone6_shooter.ps1` (slice 5) plays the shooter with its scripted vault: the shut gate stops the
player, shooting the west wing's two targets opens it, E at the button inside pays once, then the game is won, restarted
with the gate shut again, and lost; Stop gives back the scene (see `docs/evidence/m6-shooter/`).
`Tests/RealInput/milestone7_player.ps1` (Milestone 7, slice 3) runs the Release player on a copy of the sample's folder:
its start screen, Play, a target shot, Esc and Resume; from the pause menu, Settings sets the resolution, invert Y and
the mouse's sensitivity, turns vsync and fullscreen off and on (fullscreen checked in the frame the GPU drew, F12 with
`--capture-dir`, as a screen capture cannot see it), and the mouse then turns the view as they say; Restart,
the start screen and Quit; and started again, the player opens with the settings it was left with (see
`docs/evidence/m7-player/`). `Tests/RealInput/milestone7_package.ps1` (slice 4) packages a copy of the sample from the
Release editor's File menu into a folder outside the repository: the folder typed into the Package Project dialog, which
says it will be made, then Package; it checks the folder holds the game's 22 files as its manifest lists them, the program
being the Release player, packages again over it from the dialog, which remembers the folder and knows the package there,
and sees the dialog refuse a folder with someone's file in it. Then it runs the packaged game from its folder with no
switch saying where anything is: the start screen, Play, Esc, Quit, and Visual Studio's runtime loaded from beside it (see
`docs/evidence/m7-package/`). `Tests/RealInput/milestone7_shipped.ps1` (slice 6) ships the sample: packaged with
`engine_editor --package`, zipped and unzipped outside the repository and the build, every file checked against the
manifest; a copy with one byte of its pack changed is refused with what to do. The unzipped game is played from its
folder: what it loads (its runtime from its folder, nothing from the build, the dependency tree or Visual Studio), the
scripted vault (the shut gate holding the player, its room's targets opening it, E at the button paying once), the rest of
the targets and the win, Play again with R, the loss when the clock runs out with nobody at the controls, and a resolution
set from the start screen's Settings kept when the game is started again (see `docs/evidence/m7-shipped/`).
`Tests/RealInput/milestone11.ps1` (Milestone 11, slice 11) opens a copy of the Third Person template with `--project`
alone and checks its level opens with nothing in Undo History, walks the character to the goal in Play with real keys
(W, Space, Shift, C), and holds a real gizmo drag while a change is sent through `engine_mcp`: the change waits for the
drag, or is answered "busy" after 2 s while the button is still down (see `docs/evidence/m11-realinput/`).
`Tests/RealInput/milestone13_scripts.ps1` (Milestone 13) clicks a finding in the Script Editor's list, debugs a script by
mouse and keys (a breakpoint in the column, stepping, a condition, F9, text not saved kept, the breakpoint back after a
restart of the editor), and opens Script Performance (see `docs/evidence/m13-realinput/`).

`Tests/Performance/milestone5_performance.ps1` measures the Release editor playing the sample and its stress scene
(`stress_test.scene`: ten enemies in view and ten fountains of 500 particles). Each run is `engine_editor --scene <file>
--perf-run <seconds> --perf-log <file>`, which plays the scene with nobody at the controls, then quits and writes the log. It
sends no input, but waits for an idle desktop and records whether it stayed idle, because someone using the machine
changes the numbers. The log holds frame times (mean, p50, p99, maximum, and when frames over 100 ms happened), the CPU's
share of a frame, physics, gameplay, animation and particle times, and what was drawn. A `--perf-log` or `--game-log` the editor
cannot write (its folder does not exist) stops it at once with exit 1 and says which (Milestone 12, fix F3); before,
the run went on, wrote nothing and exited 0. The player's `--perf-log` and `--game-log` are checked the same way.

Since Milestone 12 (slice 0) a perf log, the editor's or the player's, also holds: `frame_ms_p95`; the counted frames'
CPU time by part (`counted_update_ms_mean`, `counted_ui_and_snapshot_ms_mean`, `counted_render_submit_ms_mean`: the
first 11 frames of Play are left out, so these add up to `cpu_frame_ms_mean`, which the older `update_ms_mean`,
`ui_and_snapshot_ms_mean` and `render_submit_ms_mean` do not); where building a frame went (`session_frame_*_ms_mean`:
physics, snapshot, animators, parts, particles, extract, cleanup, which is freeing the frame's data, and their sum); and the start of Play (`play_start_ms`, starting
the run; `play_first_frame_ms`, until its first frame was drawn; `play_counted_from_ms`, until the frame the frame times
count from). The player's timed run starts the scene anew at Play, as the editor's does, so these are a new run's first
frames in both.
The editor's log adds the drawing time of its large panels (`panel_hierarchy_ms_mean`, `panel_viewport_ms_mean`, which
holds the frame it builds, `panel_picker_ms_mean` for Quick Open, and others) and `title_ms_mean`, the work between the
update and the UI, which `cpu_frame_ms_mean` leaves out: the window's title asks whether the scene is dirty (until
Milestone 12's slice 1a, that compared the whole scene after an edit).

`engine_player --hidden --perf-run <seconds> --perf-log <file>` measures a game at 1920 x 1080 with vsync off and shows no
window (`docs/PLAYER.md`, "Switches"); add `--perf-ticks 3600` to measure the whole of a tour that moves by ticks. `engine_editor --hidden --perf-run <seconds> --perf-edit` measures editing instead of
Play: `--perf-drag <entity name>` drags that entity every frame as the gizmo does, or with `--perf-drag-instance <index>`
one instance of the set it names (`drag_update_ms_mean`, and
`select_ms`, `drag_begin_ms`, `drag_release_ms`), `--run <command id>` runs a command first, such as `Palette.QuickOpen`
(the run stops with exit 1 if it cannot),
and the log has what a click's pick costs (`pick_ms_mean`).

`tools/district/generate_district.py` writes large scenes to measure: up to 99,000 pieces on a 300 m street grid, as cubes
or as 200 generated models (`--models Models`), with a horde (`--horde 500`; `--navigation` adds the `horde_navigation` behavior of slice 6) and a fixed 60 s camera tour (`--tour`); its
docstring says the rest. `tools/district/phone_district.py` writes the project of the `district_apk` with it: four sizes sharing one
set of models. Milestone 12's baseline on them, and the script that measured it
(`tools/run_baseline.py`; `M12_EVIDENCE=<folder>` sends its logs elsewhere), are in `docs/evidence/m12-baseline/`. That folder also holds the JSON and the scene files that
`headless_tests.reference_json_unchanged` and `engine_core_tests` compare with, byte for byte: they are made again only
when an output is changed on purpose, with the two tools beside them. The JSON is compared in MSVC builds only, as it was
made with one. A `.scene` added to the repository needs a reference scene, or a line in `reference_scenes/not_compared.txt`
saying why it has none.

`Tests/Performance/milestone6_performance.ps1` (Milestone 6, slice 6) measures what scripts cost in the Release editor
the same way: the sample, its scripting performance scene (`script_stress.scene`: 500 cubes over the arena, each moved by
`Mover.lua`, 502 scripts with the vault's two) and that scene with the movers' scripts taken out, each played twice. The
log adds the scripts' time per tick and per drawn frame, apart from gameplay, and each drawn frame's CPU time.
`script_benchmark` (built with the tests; a tool that prints times, not a CTest entry) times the same without a window: a
scene snapshot, one tick's moves through the command bus, and 500 instances of six scripts that tell apart the call, the
arithmetic, reading a position, moving, the whole Mover and what a tick costs with no call at all. Since Milestone 13 it
also times a read of the clock, and `engine_editor --hidden --scene <file> --perf-run <seconds> --perf-scripts --perf-log <file>`
writes what each script of a scene costs (`docs/PLAYER.md`, "What scripts cost"); without `--perf-scripts` a timed run does not
record it, so that its times compare with older ones. The player's timed runs always do, so theirs are not quite comparable
with those from before Milestone 13. `docs/evidence/m13-baseline/bench.py` runs it ten times and prints medians and spread, for one
build or for two compared; one run alone says little.

With `--run Window.ScriptPerformance` (a timed run runs `--run` commands in Play too since Milestone 13) the perf log also has
what that panel costs: `panel_script_performance_ms_mean` over all frames, `panel_script_performance_refresh_ms_mean` of the
frames that made its rows again, their number, the longest frame, and how many took over 0.5 ms. A second
`--run Window.ScriptPerformanceRecent` times its last 5 seconds instead of the whole run.
`Tests/Performance/make_script_profile_scene.py` writes the scene it is measured on, 50 scripts with 10 instances each, and
`docs/evidence/m13-profile/panel_bench.py` does it all. For a capture, `--panel <title> --panel-size <width> <height>` gives a
floating panel that size in pixels.

`Tests/Performance/milestone7_performance.ps1` (Milestone 7, slice 6) measures the shipped game: it packages the sample
with the Release editor and reports the folder's, the pack's, the program's and the zip's sizes, then runs the packaged
game with `--perf-run`, unattended and unfocused: five short runs for the time to its first frame, then 60 s with its own
settings (1600x900, vsync on) and 60 s with vsync off in its `settings.ini`.

Fixtures: `Tests/Assets/editor/` (valid editor test content), `Tests/Assets/invalid/` (negative cases) and
`Tests/Assets/images/` (a JPEG), read in place through `GAMEENGINE_TEST_ASSETS_DIR`. Binary textures are regenerated
with `python -I Tests/Assets/tools/generate_textures.py`. Cases that modify files copy fixtures to
`<build>/Tests/asset_tests_tmp/<case>`. GLB and PNG data are built in memory by the tests.

Results for the current milestone are in `docs/MILESTONE_6_REPORT.md`.

`main` is on the `origin` remote, which has `.github/workflows/ci.yml`, but no hosted CI result has been checked from
this machine.

Not covered:
- Real mouse and keyboard runs are not part of CTest, since they need an idle desktop. Results and what they did not reach
  are in the milestone reports.
- GameNetworkingSockets over real UDP (blocked on protobuf; the backend only compiles).
- Cross-compiler determinism. Determinism tests compare two runs within one binary.
- Symlink-escape rejection in `AssetDatabase` is implemented (canonical-path check) but untested:
  creating symlinks on Windows needs elevated rights.
- The build without cgltf and stb_image that the Linux CI job uses has only been compiled with MSVC.

## Conventions

- Tests use only public headers of the module under test.
- No wall clock in assertions. Time is passed explicitly (`advance(ns)`, `poll(now)`).
- No real sockets in unit tests. Use `LoopbackTransport`, which is deterministic and seedable.
- Network integration tests that use real UDP will carry the `integration` label and bind
  `127.0.0.1` on ephemeral ports.
