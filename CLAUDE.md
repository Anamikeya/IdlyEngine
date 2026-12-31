# CLAUDE.md

Guide for AI coding agents working in this repository. Read it before you build, test or change anything.

## What this is

An agent-first C++20 game engine for Windows (MSVC) and Android (arm64): Filament renderer, Box3D physics, flecs ECS,
ozz-animation, Lua 5.4 through sol2, an ImGui editor, a standalone player, packaging, LAN networking over
GameNetworkingSockets (GNS). All content is plain text, so code can read and write it.

Milestones run in order; the current one is Milestone 14, interactions: sitting, opening, taking and
reading in one room, and compressed textures (`docs/MILESTONE_14_PLAN.md`; all slices are approved; 0 to 1c, T1 to T3 and
2a to 8a are built, its section 11 says how far it is; 8b, measuring on the phone and closing the report, is left). The
last one merged is Milestone 14 up to slice 8a (2026-12-31, before the phone was measured).
Reports `docs/MILESTONE_<N>_REPORT.md` say what was done and what was not.

## Layout

| Path | What it is |
|---|---|
| `Engine/Core` | `engine::core` (`engine_core`): `Application`, `Result`, diagnostics; also compiles `ECS`, `Scene` and `Commands`. Tests in `Engine/Core/tests` |
| `Engine/ECS` | `engine::ecs::World`, a thin owner-thread wrapper over flecs |
| `Engine/Scene` | `Scene.hpp` (entities, components, `SceneSnapshot`), `Serialization.cpp` (the `.scene` reader and writer) |
| `Engine/Commands` | `CommandBus`: typed, validated scene changes with undo and redo |
| `Engine/Renderer` | `RenderSnapshot` (`engine::renderer`), the Filament desktop renderer (`DesktopRenderer`, WGL, ImGui backend) and `materials/` |
| `Engine/Physics` | `engine::physics` on Box3D, `scene_physics.h` (`engine::physics_scene`, the scene bridge), ragdolls |
| `Engine/Gameplay` | `game.h`: the built-in rules driven by `BEHAVIOR` records (player, weapon, enemy, pickup, mover, horde_spawner...); `character_mover.h` (a kinematic capsule on Box3D's mover queries, the `character_mover` behavior); `third_person_camera.h` (orbit, shoulder and spring arm, the `third_person_camera` behavior); holding, turning and stepping a character from the host (`Game::hold_character`, `step_character`, `character_fits`; `Game::player_view()` is where the first-person player looks, for a tick to go by; Milestone 14); `object_use.h` (whether an `INTERACT` record fits its object file and its scene; packaging asks it); `interactions.h` (Milestone 14, slice 2b): "this character does this with that object" from the check to the release. It alone holds a character, a reservation, a hand or a thing in one (slice 3a: a child of its holder, drawn on the hand); every way out goes through `release()`; what lasts of a scene is `remember()` and `recall()`, names and texts, and a new thing a character or object can have must go through both (slice 3b); it reads no clock, frame or drawn pose; what happened to things is kept as `InteractionEvent`s for scripts; `interaction_choice.h` (slice 2d): the one target a tick for the played character, its list, and the press, which scripts then do not see (`suspend(reason)` switches it off); a phone's buttons and taps reach it as `InputFrame::line` and `tap` (slice 2e); `input.h` (actions, axes, `Game.project` bindings, `InputMap` from keys, mouse and a gamepad; `src/input.cpp`) |
| `Engine/Assets` | `engine::assets`: asset database, `.meta` ids, importers (glTF, OBJ, images, `.material`, `.effect`), object files (`object_file.h`: reader, writer, checks; Milestone 14), compressed textures as a pack holds them (`block_texture.h`; `packed_texture.h`: `TextureData` without pixels, read from the pack when a renderer uploads it: ask `packed_for()` before you read `pixels`), content packs, virtual paths |
| `Engine/Effects` | CPU particles from `.effect` assets, visual only |
| `Engine/Animation` | Skeletal animation on ozz (poses for skinning; never stored in the scene); `.animgraph` graphs run here (fade stack, 1D blend spaces, parameters, transitions; Milestone 11). The action layer (Milestone 14) plays a clip over them on the whole or upper body, also mirrored, and puts palms on grips (`play_action`, `reach`); it needs what `character_rig.h` says of the model's arms and sides |
| `Engine/Horde` | Crowds simulated as one group, plain C++: the whole flow field with a spatial hash, or with a `horde_navigation` behavior the field in tiles (`flow_tiles.h`) with ORCA avoidance (`orca.h`) |
| `Engine/Scripting` | Lua runtime, sandbox and per-entity script instances (`script_world.h`); bindings in `src/script_runtime.cpp` (`engine.interact`: Milestone 14, slice 4); what scripts cost (`script_profile.h`, `src/script_recorder.h`). `engine_script_check` is a library of its own without Lua or the engine: a Lua 5.4 parser (`lua_syntax.h`), the rules (`script_check.h`) and the engine's names (`src/api_model.cpp`, from `docs/lua/engine.lua`, built in). `engine_script_debug` is the debugger's library: `script_debugger.h` (breakpoints, steps, the stop) and `debug_values.h` (reading stack and values without making anything in the scripts' Lua state); the runtime holds only the null pointer of `script_debug_hook.h`. **The player and games must link neither** (`script_check_tests` and `script_debug_tests` look) |
| `Engine/Runtime` | `content_loading.h` (a scene's assets listed and loaded a part at a time; what a scene newly refers to must be listed there too, or its first frame stops for it; Milestone 14, slice 6c), `play_session.h` (a running game, shared by the editor's Play and the player; `Options::before_interactions` lets a host ask for actions in a tick, today only the proof's change of view; `chooser()` is what the player can use; `shown()` is what an object's state hides), `src/interaction_figures.h` (draws what `Interactions` decides: clips, palms, feet; nothing in the game reads it; `body_fit` measures how it fits, for the editor, against what is drawn: `src/drawn_solid.h`), `transform_history.h` (render interpolation: frames drawn between the last two ticks), `project_settings.h` (`Game.project`), `project_templates.h` (new projects, with what `Templates/Starter` gives them) |
| `Engine/Package` | Cooking (`cook.h`) and Package Project (`package.h`): `<Game>.exe` + `<Game>.pak`; `texture_cook.h`, compressed textures (Milestone 14, slice 6a), whose encoders **the player must not link** (`package_tests` looks); `script_names.h`, a project's names as the script checker needs them, also the actions, states and keys of its object files and scenes |
| `Engine/Player` | `engine_player.exe`, the standalone player (`docs/PLAYER.md`); `PlayerGame` loads at once (headless, tests) or in steps behind a loading screen (`Loading::InSteps`, both windowed hosts: while `loading()` nothing ticks, no choice is offered and `frame()` is not asked for); it lets clip keys go (`GameContent::release_clip_keys`), which the editor must not do; script tests (`script_test.h`, `docs/SCRIPT_TESTS.md`); `interaction_proof.cpp`, the change of view of Milestone 14's proof |
| `Engine/Editor` | `engine_editor.exe`; `EditorSession` (no window, testable) in `include/engine/editor`, panels in `src/ui`. Panels only draw: what they show comes from classes testable without a window (`ScriptProfileView`, `ScriptCheckView`, `ScriptDebugView`, `InteractionView`: points, findings and the preview of object files, Milestone 14). `TickFiber.hpp` runs a tick on its own stack while the debugger is armed |
| `Engine/Networking` | `engine::networking` (transports, connection manager, replication, LAN beacon); `engine::networking_gns` when GNS is on |
| `Engine/Remote` | `engine::remote`: what programs outside the engine read (Milestone 10): JSON (writer, strict reader), PNG encoding, JSON-RPC, the MCP tool table, the named pipe and discovery files; `engine_mcp.exe`, the MCP relay (`docs/MCP.md`); `engine::guide` (`guide.h`), what the tool `guide` answers, built from `docs/guide/` and `docs/lua/engine.lua` and not in the player. Tests in `Tests/Remote`; the editor's end (`RemoteTools.hpp`) in `Tests/Editor/editor_remote_tests.cpp` |
| `Engine/OnlineServices` | `engine::online_services`: identity interface, `NullOnlineService` only |
| `Engine/Android` | NativeActivity host, Android's touch events, APK assembly (`gameengine_add_apk`: `physics_shooter_apk`, `third_person_apk`, `room_apk`, `district_apk`, `full_room_apk`); built only by the Android build. The touch tracking and controls are platform-free in `Engine/Gameplay` (`touch_fingers.h`, `touch_controls.h`), tested on Windows |
| `Templates/` | New-project templates: `<id>/Template.txt` plus a project folder (Blank, Third Person and Room have their own; Physics Shooter and Horde point at the sample). `ThirdPerson/tools/generate_project.py` writes Third Person's level, materials and rock, `Room/tools/generate_project.py` all of Room but its script, README and tests: a house of object files (Milestone 14, slice 7). `Starter` is no template: `AGENTS.md`, `CLAUDE.md`, `.mcp.json` and more that every new project gets (`*.in`: words in `@` filled in) |
| `Samples/PhysicsShooter` | The reference project: first-person arena, scripts, ragdolls, effects, hordes. `tools/*.py` generate its scenes |
| `Samples/InteractionProof` | A room of object files (chair, table edges, drawer, door, switch, two lamps and a folder to carry) to try with `engine_player --interaction-proof` (`docs/evidence/m14-proof/README.md`); `tools/generate_project.py` writes it; its mannequin is copied in by the build |
| `Games/DeadSignal` | Milestone 8's 1-4 player zombie game (Windows and Android, GNS); `project/` is its content, `tools/generate_project.py` writes it |
| `Tests/` | One folder per area, `Tests/Framework` (the test macros), `Tests/RealInput` (real mouse/keyboard scripts) |
| `cmake/` | Dependencies, compiler options, test discovery; `cmake/scripts` (`dev-shell.ps1`, `build_apk.ps1`, `run_android_tests.ps1`, `fetch_dependencies.py`) |
| `tools/` | `msvc.cmd` and `android.cmd`, the build wrappers below |
| `tools/district` | `generate_district.py` writes large scenes to measure (up to 99,000 pieces, 200,000 as instances); `phone_district.py` writes the project of `district_apk` |
| `tools/room` | `generate_full_room.py` writes a room of up to 300 different objects, for `full_room_apk` too; `--interactive` (`interactive_room.py`) the same with every object usable and somebody using them, to time interactions (`interactions_ms_mean` in a perf log) |
| `docs/` | `build/` (building, dependencies), `architecture/` (decision records, `006-scene-format.md`), `SCRIPTING.md`, `INTERACTIONS.md` (making an interactive object from nothing; `script_test_tests` writes its files out and plays them), `SCRIPT_TESTS.md`, `PLAYER.md`, `MCP.md`, `guide/` (the MCP guide's texts), `EDITOR_GUIDE.md`, `EDITOR_SHORTCUTS.md`, `testing/README.md`, milestone plans and reports, `evidence/` |

## Build (Windows)

- Third-party sources live in `GAMEENGINE_RESOURCES_DIR`, here `D:\AI\GameEngine\resources`. It is **read-only**: never
  add, update or delete anything in it without asking the user. All output goes into build folders.
- **Always run MSVC commands through `tools\msvc.cmd`.** It loads `vcvars64.bat` (found with vswhere), clears `MSYSTEM`
  (Filament refuses Git Bash's), defaults `GAMEENGINE_RESOURCES_DIR`, changes to the repo root and runs its arguments.
  `cmake/scripts/dev-shell.ps1` breaks when its output is redirected in PowerShell 5.1, so do not use it from an agent.
- The working build folder is `build-m8-windows-msvc-release` (Ninja, Release, `GAMEENGINE_WITH_GNS=ON`). Reuse it;
  configuring a new one rebuilds Filament and protobuf (a long time).

```powershell
# Build everything, or one target. Redirect into a log; builds print a lot.
cmd /c "tools\msvc.cmd cmake --build build-m8-windows-msvc-release > build.log 2>&1"
cmd /c "tools\msvc.cmd cmake --build build-m8-windows-msvc-release --target scripting_tests > build.log 2>&1"

# A fresh folder (only if needed): a preset, a folder name of your own, GNS on.
# (build-m10-windows-msvc-release already exists: Milestone 10's fresh-build check. Pick another name.)
cmd /c "tools\msvc.cmd cmake --preset windows-msvc-release -B build-m11-windows-msvc-release -DGAMEENGINE_WITH_GNS=ON"
```

- Windows Defender Firewall asks the user (a "Windows Security Alert" dialog) the first time a program with no rule
  binds a UDP socket to a non-loopback address; a rule is per program path, so every new build folder asks again.
  Tests that open sockets bind 127.0.0.1: GNS listen sockets through `GnsConfig::listen_address = "127.0.0.1"`, the
  LAN beacon test through `BeaconListener::create(port, "127.0.0.1")`. GNS's *client* sockets
  (`ConnectByIPAddress`) bound 0.0.0.0 in GNS as shipped; since Milestone 11 a patched copy of GNS's socket thread
  (`cmake/thirdparty/gns_loopback`, made at configure time; resources untouched) binds loopback when the remote is
  loopback, and `gns_client_to_loopback_binds_only_loopback` checks it (`docs/evidence/m11-firewall/`). No run from a
  new folder has confirmed that no prompt appears, so still run `-L gns` in the working folder and `-LE gns` in a new
  one. A prompt is the user's to answer; never click it, and say so in the report.

- Presets (`CMakePresets.json`): `windows-msvc-debug`, `windows-msvc-release`, `windows-msvc-ci` (RelWithDebInfo,
  warnings as errors, strict dependency lock), `linux-gcc-debug` (unverified), `android-arm64-release`. Presets put
  output in `build/<preset>`; this machine uses `-B build-<tag>-<preset>` folders instead (both are gitignored).
- `GAMEENGINE_WITH_GNS` is OFF by default. Without it `networking_gns_tests` (9 tests) and the `dead_signal` game are
  not built. Keep it ON in the working folder.
- Other options: `GAMEENGINE_WITH_PHYSICS`, `_ANIMATION`, `_SCRIPTING`, `GAMEENGINE_BUILD_EDITOR` (all ON),
  `GAMEENGINE_WARNINGS_AS_ERRORS`. See `docs/build/building.md`.
- Keep the build folder on drive D: (Filament needs it on the same drive as the resources).
- Outputs: executables and test programs in `<build>/bin`, e.g. `engine_editor.exe`, `engine_player.exe`,
  `dead_signal.exe`, `*_tests.exe`.
- In cmd, start programs as `.\name.exe`: a bare name fails here (exit 9009, `NoDefaultCurrentDirectoryInExePath`).
- Milestones are finished with no compiler warnings; do not add any.

## Build (Android)

`tools\android.cmd` sets `ANDROID_HOME` (default `%LOCALAPPDATA%\Android\Sdk`), `GAMEENGINE_RESOURCES_DIR`,
`GAMEENGINE_HOST_BUILD_DIR` (default `<repo>/build-m8-windows-msvc-release`) and puts the SDK's CMake and Ninja
first on `PATH`. The cross build runs host tools from the Windows build (with GNS), so build that first.

```powershell
cmd /c "tools\android.cmd cmake --preset android-arm64-release -B build-m8-android-arm64"   # once
cmd /c "tools\android.cmd cmake --build build-m8-android-arm64 > android.log 2>&1"
```

APKs land in `build-m8-android-arm64/apk/` (`physics_shooter_apk`, `third_person_apk`, `room_apk`, `dead_signal_apk`, `district_apk`, `full_room_apk`). Device tests:
`powershell -File cmake/scripts/run_android_tests.ps1 -BuildDir build-m8-android-arm64`. The phone is only reachable
when the user has paired it; installing a new app needs the user's tap on the phone.
`district_apk` (Milestone 12) packs districts of 2,000 to 20,000 pieces, generated into the build folder; intent extras
`autopilot`, `scene` and `skinned` measure it (`docs/PLAYER.md`; steps in `docs/evidence/m12-phone/README.txt`,
`docs/evidence/m13-phone/measure.py`); without extras it starts at the accepted budget: 6,000 pieces, half resolution, no
shadows, 16 skinned. Three more extras measure (Milestone 14, `docs/PLAYER.md`): `time_pictures`, `resume` and `fill_memory`, which may make Android close
other apps: ask first. `docs/evidence/m14-baseline/` has how. All of Milestone 14's phone lines are one resumable script, `docs/evidence/m14-phone/tools/phone_run.py` (its README first); change it only with `test_phone_run.py` beside it passing. It wants the full room under the District's package: `-DGAMEENGINE_FULL_ROOM_PACKAGE=com.gameengine.district`, set in the working Android folder. Device tests on 2026-12-27: 781 passed, 0 failed (`docs/evidence/m13-phone/README.txt`). This
build also compiles the test programs: look for warnings in its log too.

## Tests

- Every case is its own CTest test, named `<program>.<case>`, discovered after each build (`cmake/GameEngineTesting.cmake`).
- Labels: `unit`, `integration`, `smoke`, `physics`, `gameplay`, `animation`, `scripting`, `runtime`, `package`,
  `player`, `horde`, `effects`, `networking`, `gns`, `dead_signal`, `editor`, `assets`, `online`;
  `gpu` (draws, needs OpenGL 4.1) and `timing` (asserts a time), the two that the hosted CI leaves out.

```powershell
cmd /c "tools\msvc.cmd ctest --test-dir build-m8-windows-msvc-release -j 8 --output-on-failure > test.log 2>&1"
cmd /c "tools\msvc.cmd ctest --test-dir build-m8-windows-msvc-release -j 8 -L scripting"
cmd /c "tools\msvc.cmd ctest --test-dir build-m8-windows-msvc-release -R editor_ux_tests"
```

- One program by hand, from its `bin` folder (from the repo root some tests leave `*_tmp` folders behind):
  `.\scripting_tests.exe --list`, `.\scripting_tests.exe --run <case>`, or no arguments for every case.
- Add a test program with `gameengine_add_test_executable(<name> LABELS ... SOURCES ... LIBRARIES ...)` in
  `Tests/CMakeLists.txt`. Never remove or weaken an existing test. A case that asserts a time goes in its
  `SERIAL_CASES ...` too: CTest then runs it with no other test beside it. A case that draws, also through a hidden editor or
  player or `--capture`, goes in `GPU_CASES ...`.
- `headless_tests.reference_json_unchanged` and `engine_core_tests` compare the games' JSON and every `.scene` in the
  repository with `docs/evidence/m12-baseline/`, byte for byte. Make a reference again only when an output changes on
  purpose. A new `.scene` needs a reference, or a line in `reference_scenes/not_compared.txt`.
- `script_check_tests` checks every shipped `.lua` and every script inside a test: a finding in a shipped or evidence
  script fails it (mend the script); a deliberate mistake inside a test goes in its written list.
- `agent_guide_tests` checks every name and runs every example of the MCP guide: a new Lua binding needs a line in `docs/guide/functions.txt`, a new tool one in
  `docs/guide/calls.txt`, a new behavior a place in a topic of `docs/guide/topics.md`. Sentences are not tested: check them against the code by hand when you write or change one.
- Not tests, but pictures to look at: `action_stills` (hands on grips, mirrored clips) and `proof_stills` (the proof or the room as it plays, and how the body fits; `--record <project> <plan> <file>` writes a plan as input: `Templates/Room/Project/Tests/whole_round.test` is made so from `docs/evidence/m14-room/whole_round.plan`, anew after moving a thing in the room; `other_ways.plan` beside it is what that round leaves out).
- Time things with nothing else running: `engine_player --hidden --perf-run <s> --perf-ticks 3600 --perf-log <file>`
  (1080p; `--time-pictures <tick,...>` instead of `--perf-ticks` times single frames in the way that compares with the phone), editing with `engine_editor --hidden --perf-run <s> --perf-edit [--perf-drag <entity>
  [--perf-drag-instance <n>]]`. `script_benchmark` takes `--record`, `--only <name>` and `--debug
  attached|armed|same_line|condition`; five rounds cannot show a small difference, `docs/evidence/m13-profile/record_series.py`
  and `docs/evidence/m13-debug/debug_series.py` can. Timed tests fail when other programs load the PC: look at the load first. `texture_cook_report` times compressing textures. Write the CPU, GPU and load beside every number.

Writing tests (`#include <engine/test/test.h>`):

```cpp
ENGINE_TEST(gate_opens_when_button_pressed) {
	auto scene = load_fixture();          // hold Results and temporaries in locals
	ENGINE_REQUIRE(scene);                // stops the case
	const std::string label(session.commands().latest_name());
	ENGINE_CHECK_EQ(label, std::string("Move"));
	ENGINE_CHECK((ids == std::vector<int>{1, 2}));   // brace lists need the extra parentheses
	ENGINE_CHECK_NEAR(y, 3.0, 1e-6);
}
```

Pitfalls that have each cost a failed run:
- `const auto& x = f()->y` dangles when `f()` returns an optional or a `Result` by value (`world_transform`, `inspect`).
  Copy it. `ENGINE_CHECK_EQ(f()->y, ...)` is safe: it is a call.
- `for (auto& x : f().value())` over a temporary `Result` dangles in C++20. Hold the `Result` in a local.
- A brace list inside `ENGINE_CHECK` splits the macro at its commas: add a second pair of parentheses.
- Never draw random numbers inside one call's arguments: their order differs between MSVC and clang.
- `small`, `near` and `far` are Windows macros: never name anything that.
- CMake's `file(WRITE)` writes CRLF on Windows; C++ reading such files must normalize line endings.
- The player's `--game-log` is a text-mode stream: its lines end in CRLF. Readers keep only lines ending in `\r`
  (which also skips a half-written last line).

## Content formats

All plain text, generated freely by scripts (see `Samples/PhysicsShooter/tools/generate_project.py`,
`make_horde_arena.py`, `Games/DeadSignal/tools/generate_project.py`; run with `python -I`). Asset paths are relative to
the project's `Assets/` folder; scene and project paths to the project folder.

**`.scene`** (reader/writer `Engine/Scene/src/Serialization.cpp`, types `Engine/Scene/include/engine/scene/Scene.hpp`,
`docs/architecture/006-scene-format.md`). Whitespace-separated tokens; names and paths quoted.

```
ENGINE_SCENE <version=8> <next_id> <entity count>
ENTITY <id> <parent id, 0 = root> "<name>" <px py pz> <qx qy qz qw> <sx sy sz>     one per entity
COMPONENTS <record count>
MESH <id> <cube|sphere|plane> <r g b> <roughness> <metallic> <mesh ref> <texture ref> <material ref> <uv_u> <uv_v>
MATSLOT <id> <slot> <material ref>
CAMERA <id> <vfov deg> <near> <far> <primary 0|1>
LIGHT <id> <directional|point|spot> <r g b> <intensity> <range> <inner deg> <outer deg> <shadows 0|1>
BODY <id> <static|kinematic|dynamic> <vel xyz> <angvel xyz> <lin damp> <ang damp> <gravity> <sleep> <bullet> <lock rot>
COLLIDER <id> <box|sphere|capsule|mesh|hull> <center xyz> <rot xyzw> <half extents xyz> <radius> <half height> <density> <friction> <restitution> <sensor> <events> <category> <mask> [<model ref>, mesh and hull only]
ENVIRONMENT, EMITTER, ANIMATOR, ATTACH, RAGDOLL, RAGBONE   see the writer for their fields
ANIMGRAPH <id> <graph ref>                              an animator's .animgraph; only with a graph, needs the ANIMATOR (M11)
BEHAVIOR <id> <type> <n> <key value>...                 built-in game rules (Engine/Gameplay/src/game.cpp)
SCRIPT <id> <script ref> <n> <name value>...            values: n 1.5 | b 1 | t "text" | v x y z | c r g b a | e <entity id> | a <ref>
INSTANCES <id> <none|box|hull|mesh> <shadows 0|1> <n>    then n lines I <px py pz> <qx qy qz qw> <sx sy sz>: the entity's MESH placed n times;
                                                        one record in COMPONENTS, its I lines not counted (M12)
INTERACT <id> <object ref> "<key>" <n> [<state> <value>]... <m> [<state> "<key>" <state>]...    an interactive object: its .object, its own name
                                                        (unique, or empty), states it starts with, states that follow another's (M14)
```

A set's pieces collide as its record says (`none`, `box`, `hull`, `mesh`). `BEHAVIOR <id> horde_navigation 5 tile 16 cell 0.5
avoidance 1 area_x 0 area_z 0` on one entity gives the scene's horde the tile field (large levels).

An asset ref is `-` (none) or `<16 hex digit id> "<path>"`, e.g. `8167b41c20f16e69 "materials/glass.material"`.
The reader checks counts, ids and limits and rejects trailing content; after editing a scene by hand, load it in a
test or the editor. `*.scene.editor` files are one person's view state, never content.

**`.meta`** beside every asset: `version = 1`, `id = <16 hex>` and import settings (`parse_meta` in
`Engine/Assets/src/importers.cpp`). The id is what scenes reference; keep it when moving files. Without a `.meta` the
id is derived from the path. The generators derive ids from the path (SHA-1, first 16 hex digits). A model's levels of
detail are opt-in there: `lod.count` (1 to 4, default 1), `lod.ratio`, `lod.error` (Milestone 12; `docs/architecture/007`). How packing compresses an image,
or a model's images: `texture.compress auto|high|small|off`, `texture.compress_normals`, `texture.max_size` (with `=`; Milestone 14, `docs/PLAYER.md`).

**`.material`**: `ENGINE_MATERIAL 1`, then `key value` lines (`base_color r g b a`, `metallic`, `roughness`,
`emissive`, `alpha_mode`, `uv_scale`, `*_map <ref or ->`...). **`.effect`**: `ENGINE_EFFECT 1`, then `duration`,
`rate`, `burst`, `lifetime`, `speed`, `size`, `color` keys and so on. Both parsed in `Engine/Assets/src/importers.cpp`;
copy an existing file from `Samples/PhysicsShooter/Assets` as a starting point. **`.animgraph`** (Milestone 11):
`ENGINE_ANIMGRAPH 1`, then `param`, `blend`, `start`, `state`, `point` and `transition` lines naming clips by name
(`Engine/Assets/src/animgraph.cpp`; the format and an example in `docs/architecture/006-scene-format.md`). **`.object`** (Milestone 14):
`ENGINE_OBJECT 1`, then what a kind of thing is: `state`, `part`, `pose`, `point`, `place` and `action` lines and more, or `based_on "<file>"` and
what differs (`Engine/Assets/src/object_file.cpp`; same document; examples in `docs/evidence/m14-objects/Objects`). It names other files by path
alone, so moving one by hand breaks it; the editor's rename mends it. `Interactions` plays them; a part that moves and
has colliders needs a kinematic body, and its `pose` is a shift and turn in the part's own axes from where the scene has it.
A thing to carry has its zero in the middle of its `size`, +Z towards who takes it, and `carry hand` in the left palm's axes; what lies in a drawer is a child of the part that moves.

**`Game.project`** (`Engine/Runtime/src/project_settings.cpp`): `ENGINE_PROJECT 1`, then `name "..."` and
`start_scene "..."` (required), `version`, `package_scene` (repeatable), `credits`, `window <w> <h>`,
`fullscreen 0|1`, `vsync 0|1`, `engine <release>`, `template "..."`, and the game's input (repeatable, Milestone 10):
`input_action "Jump" key:Space pad:A`, `input_axis "move_y" keys:S,W pad:LeftY- dead_zone 0.2 scale 1 invert 0`
(names and bindings in `docs/PLAYER.md`, "Input"; none at all: the shooter's fixed actions and keys), and the phone's
touch controls naming them (Milestone 11, optional; `gameplay/touch_controls.h`): `touch_stick left move_x move_y sprint
"Sprint"`, `touch_look look_x look_y scale 1`, `touch_button "Roll" at 168 52 radius 28 label "ROLL"` (none: a layout
made from the bindings; `docs/PLAYER.md`, "Touch controls"), and what a phone's graphics change for this game (Milestone 13, optional):
`phone_graphics scale 0.5 shadows 0 skinned 16`, also `msaa` and `fxaa` (`Engine/Runtime`, `phone_graphics.h`); `highlight r g b` or `none`, the outline of what can be used (Milestone 14);
`textures compressed` (Milestone 14, slices 6a and 6b): packing compresses the textures for one kind of chip (`--textures`), which the player then needs (`textures_problem()`), into the cache `<project>/Saved/TextureCache` (ignored by Git).

**`.test`** (Milestone 14, `docs/SCRIPT_TESTS.md`): a project's script tests in `Tests/`: input by ticks and what must then be true. The Physics Shooter's,
Third Person's and Room's are real ones. `engine_player.exe --test <project> [--only <file or name>] [--results <file.json>]` plays them with no window (exit code 0, 1 failed,
2 a mistake in a test); `tests_run` over MCP.

**Templates**: `Templates/<id>/Template.txt` (`TEMPLATE 1`, `name`, `description`, `project`, optional `picture`,
`order`, `start_scene`; see `project_templates.h`). A new project is a copy (`create_project_from_template`, or
File > Project Browser in the editor) and keeps every asset id. A template's `.mcp.json` whose command is
`"engine_mcp.exe"` gets the full path of the relay beside the editor in the copy. Third Person
(`Templates/ThirdPerson/Project`) has its own input lines, scripts, an animation graph
(`Assets/Animation/Character.animgraph`, Milestone 11), a `README.md` and a recorded walk to its goal
(`Tests/walk_to_goal.txt`, played by `project_template_tests`).

**Line endings:** LF everywhere (`core.autocrlf=false`; `.gitattributes` only pins `docs/EDITOR_SHORTCUTS.md`).
New files LF, UTF-8 without BOM (a few existing files have a BOM: keep it). `.cmd` files are CRLF. Check endings
before a report; PowerShell `Set-Content`/`>` rewrite them, so use the Edit and Write tools.

## The editor

- **Every scene change goes through `EditorSession::execute` (the `CommandBus`)** so it is one named undo step. Never
  write `Scene` components directly from editor or tool code. Several commands that belong together are one
  `execute(span, label)` transaction.
- Code that runs every frame reads the scene with `Scene::view`, `for_each`, `ids` and `children_of`, not `snapshot()`
  (it copies every entity), and keeps lists keyed on `structure_revision()` (Milestone 12).
- An instance set with only some placements selected is in `selected()` too: code that acts on whole entities asks
  `selected().wholly(id)` or `selection_roots()`, and `selected_instances()` for the placements (Milestone 12, slice 2c).
- A commit path added to `Scene` must tell `Scene::watch` what transforms it changed, or physics and interpolation miss it.
  Commands commit in place (`Scene::commit_structure`); only `ReplaceScene` commits the whole scene. Many new entities
  are one `CreateEntities`.
- Instances have no ids: a removal renumbers the ones after it. Code that keeps indices follows the commands, as
  `EditorSession` does.
- Never ask `ScenePhysics::diagnostics()` every frame (1 ms at 20,000 pieces); `body_count()` is free.
- A script can be stopped in the middle of a tick (Milestone 13). A session function that changes the run, the scene, the
  project or its assets starts with `not_stopped()`; `game()` and `animation_controls()` are null while stopped,
  `shown_game()` and `animation()` are for reading; only `replace_run()` ends or replaces the run. A new MCP tool goes in
  one of the two lists of `editor_debug_tests` (works or refused while stopped), and in `RemoteTools::call` if it changes
  something and should still work; a new command that only looks goes in `runs_while_stopped` (`RemoteTools.cpp`).
  Breakpoints have an owner, `Person` or `Agent`; a person's are kept in `breakpoints.txt` of their settings folder.
- An object file is changed through `EditorSession` too (`save_object`, `begin_spot_drag`; `src/EditorObjects.cpp`): one undo step in the same history, saved at once. The preview of an action
  is `set_stand_ins()`, drawn in place of entities and never in the scene; `try_out()` runs a copy of a scene without touching the session (Milestone 14, slice 5a).
- ImGuizmo gets its matrices from `EditorUI::gizmo_camera()`: with OpenGL's depth a drag in an orthographic view goes 1000 m off.
- Shortcut contexts are asked in the order of `context_stack()`: the debugger's keys come before the viewport's when the
  Script Editor or the Script Debugger has the keyboard.
- A new panel's key goes at the end of `EditorUI::panel_keys`, in the order of `panel_flags()`.
- `EditorSession` runs without a window, so editor behaviour is tested headless (`Tests/Editor/*`).
- `engine_editor.exe` switches (`Engine/Editor/src/Main.cpp`):
  `--project <folder>`, `--scene <file>`, `--sample`, `--browser`, `--projects-dir <folder>`, `--config-dir <folder>`,
  `--screenshot <file.ppm>` (with `--screenshot-frame <n>`, `--select <entity name>` and `--select-instance <index>` of a set, `--panel <panel title>`,
  `--panel-size <width> <height>` with `--panel`, `--open-script <path in Assets>[:<line>]`,
  `--break-at "<script>:<line>[ if <condition>]"` repeatable, `--ui-steps <file>` (tests, with `--hidden` and `--ui-map`:
  clicks, drags and keys given to ImGui alone, `run <command id>` and `capture <file.ppm>`, `UiSteps.hpp`; no substitute for real input),
  `--run <command id>` repeatable, e.g. `Window.Horde`; `--run` works in a timed run too), `--game-log <file>`, `--perf-log <file>`,
  `--perf-run <seconds>` (needs `--scene` and `--perf-log`; `--perf-scripts` also records what scripts cost), `--ui-map <file>`, `--dump-shortcuts <file>`,
  `--package <project> <folder> [--textures astc|bc|none]` (no window), `--smoke`, `--render-test <folder>`, `--horde-skinned <n>`,
  `--mcp` (MCP control on for the session: the pipe and discovery file of `docs/MCP.md`; off by default),
  `--mcp-dir <folder>` (where that discovery file goes; tests use a scratch folder), `--hidden` (tests: the window is
  made but never shown or focused, no settings are read, crashes and aborts show no dialog). The scene it starts with
  (Milestone 11, `EditorSession::open_startup_scene`): `--scene` wins; else, with `--project` and a readable
  `Game.project` whose `start_scene` exists, that scene; else a starter cube (`--smoke` always gets the cube). A
  `--scene` alone opens its own project first, and is not loaded if that project refuses. Undo History is empty after
  a scene opened this way (and `--sample`'s, the Project Browser's and File > Open Project's); the cube's "Create Cube"
  step is kept, so real-input scripts that start on a scratch project with no `Game.project` still get the cube and
  its step.
- `engine_mcp.exe` (console, the MCP relay a client starts): `--project <folder>`, `--discovery-dir <folder>`,
  `--call-timeout <seconds>`, `--version`. stdout carries only JSON-RPC; tests run it with `--discovery-dir` in a
  scratch folder and serve the editor's end in-process (`McpServer`), or start the real editor with
  `--hidden --mcp --mcp-dir <scratch>` (`editor_remote_tests`, `relay_drives_a_hidden_editor_end_to_end`).
- Neither program has a `--help`: an unknown switch opens a window or an error dialog on the user's screen.
- `engine_player.exe` switches: `--pack <file>` | `--project <folder>`, `--user-dir`, `--game-log`, `--perf-log`,
  `--perf-run`, `--ui-map`, `--capture-dir`, `--no-dialogs` (`docs/PLAYER.md`). `--perf-log`
  also says how loading looked (`loading_` lines) and records what scripts cost (`script_cost` lines), so its timed runs include that recording.
- `engine_player.exe --interaction-proof` plays Milestone 14's proof from `interaction-proof\` beside it (also with `--headless`; else it opens a window).
- Headless player, no window (`docs/PLAYER.md`, "Headless"): `engine_player.exe --headless [<project folder or .pak>]`
  with `--scene <file>`, `--ticks <n>` (default 600), `--input <file>` (`tick 30-90: hold MoveForward Fire`,
  `tick 40: press Jump`, `tick 1-60: look 2.5 0`, `tick 50: axis move_y 0.5`, `tick 60: touch "Roll"`,
  `tick 70: stick move 0 0.5`, `tick 80: use "chair" sit`, `tick 85: interact` or `interact next` (the keys of the list), `interact "sit"`, `interact leave` and `tap 0.1 -0.2` (a phone's buttons and a tap on the picture), `tick 90: expect ...` as in a script test: one not met ends the run,
  exit code 1), `--state <file.json>` (else stdout), `--state-every <n>`,
  `--capture <file.png>` with `--capture-tick <n>`, `--capture-size 1280x720` and `--capture-ui` (the HUD too) or `--capture-touch` (a phone's controls instead; look at them at 1640x720) (drawn in a window created hidden, never shown or focused).
  Deterministic: the same game, input and ticks give the same JSON. Errors on stderr, exit code 1, no dialogs. From
  PowerShell pipe its output (`| Out-Null`) or it is not waited for.
- Every editor mode but `--package` and `--dump-shortcuts`, and every player mode but `--test` and `--headless` without
  `--capture`, opens a window (the editor's stays hidden with `--hidden`). Pass `--config-dir`/`--user-dir` with a scratch
  folder so runs never read or change the user's settings.
- Command ids (`File.*`, `Edit.*`, `Window.*`) are in `Engine/Editor/src/EditorCommands.cpp`.
  `docs/EDITOR_SHORTCUTS.md` is generated: after changing a command or shortcut, run
  `.\engine_editor.exe --dump-shortcuts <repo>\docs\EDITOR_SHORTCUTS.md`; `editor_ux_tests` fails when it is stale.

## Lua scripting

Read `docs/SCRIPTING.md` (script classes, properties, the `engine` API, the sandbox, determinism) before writing
scripts or bindings. Examples: `Samples/PhysicsShooter/Assets/Scripts/*.lua`. `docs/lua/engine.lua` (added in
Milestone 10) holds LuaLS type stubs for every binding; `script_stub_tests` compares them with the bindings, so
update the stub with every binding you add or change. The script checker reads the same file, and the test tries every
parameter, field and operator: `@param`, `@return` and `@field` must be right, with "Read only" first in the text of a
field that cannot be set; the aliases `engine.ScriptName`, `AssetName` and `SceneName` mark texts that name something of
the project. Scripts cannot set or call `__gc`, nor use a table or an engine value as the key of a type's
field (Milestone 13). A newly bound type needs `guard_type<T>()`, and one that owns memory a finalizer like
`finalize_asset`; afterwards run `python -I docs/evidence/m13-gc/crash_probe.py <bin folder>`, and again with `sweep`.
`lua_getglobal` is a raw read in the engine's Lua. Change hook events only through `arm_hook()`: a plain `lua_sethook` loses
up to 999 counted instructions.

Over MCP (`docs/MCP.md`): `.object` files and `Tests/<name>.test` go through `script_read`, `script_check` and `script_write`; `entity_create` with `object` places one, `interaction_preview` shows and measures how the body fits (Milestone 14, slice 5b), `interactions_list` says what can be done, while editing too; `interaction_use` and `interaction_set` are for Play. `guide` answers how to do something, or a Lua function by name, without an editor too; `tests_run` plays the project's script tests; `scripts_check` finds mistakes in all scripts, `script_check` and `script_write` answer with
`findings` for one, and `script_profile` names the slowest script, callback and entity in Play and after Stop. `debug_breakpoints`,
`debug_state`, `debug_variables` and `debug_continue` stop a script, read it and step it; `play`, `step` and `game_input`
then also answer `stopped`.

## Working rules

- **Never merge into `main` or push** without the user's explicit approval for that merge or push.
- Work on the milestone branch (`milestone-14` now) and commit each finished, tested slice there; nothing is
  committed to `main` directly.
- **Real input** (moving the user's mouse or pressing keys) only through `Tests/RealInput/InputDriver.psm1` and scripts
  built on it: it waits for an idle desktop and stops when the target loses focus, the cursor moves or another window
  (a dialog that took no focus) covers the point it would press. The user works
  on this PC while agents run. Never take or force focus; if a run stops, report it and retry when the desktop is
  idle. A locked desktop means wait, not fail.
- Leave the `D:\AI\GameEngine-Codex` worktree untouched. `D:\AI\GameEngine` is the main checkout and holds `resources`.
- Milestone workflow: a plan in `docs/MILESTONE_<N>_PLAN.md` with decisions for the user, then the user's approval, then
  slices (one commit each, tests with each), then `docs/MILESTONE_<N>_REPORT.md`. Evidence (logs, captures, real-input
  output) goes into `docs/evidence/<mN-topic>/`.
- Ask before fetching any new dependency, and before anything that installs, downloads or deletes outside the repo.
- Write docs as the existing ones are written: plain, concrete, no marketing.
