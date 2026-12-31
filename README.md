# IdlyEngine

A C++20 game engine for Windows and Android, made for people who build games with AI agents. An agent such as Claude Code can work in
the open editor over MCP: build the level, write and check the scripts, run the tests and play the game. Everything it works on is
plain text. It is built on Filament rendering, Box3D physics, Flecs, ozz-animation and Lua, and comes with a 3D editor, a standalone
player and project templates.

![The Physics Shooter running inside the editor](docs/evidence/m4/02_arena_playing.jpg)

**Status:** Windows x64 with MSVC is the main platform: all 1,867 CTest entries passed there for Milestone 14, on one PC. Android
(arm64) is cross-built from Windows; its tests last ran on a phone for Milestone 13. Linux GCC has a preset but is not verified, and
the hosted CI in `.github/workflows/ci.yml` does not pass yet. There are no ready-made downloads: you build the engine from source.

## Contents

- [What's in it](#whats-in-it)
- [Work with an AI agent](#work-with-an-ai-agent)
- [Build it](#build-it)
- [Run the editor](#run-the-editor)
- [Use the editor](#use-the-editor)
- [Play the sample](#play-the-sample)
- [Play and package a game](#play-and-package-a-game)
- [Test it](#test-it)
- [How it was built](#how-it-was-built)
- [Known limits](#known-limits)
- [Documentation](#documentation)

## What's in it

| Module | Path | What it does |
|---|---|---|
| Core | `Engine/Core` | Application loop, `Result` type, diagnostics |
| ECS | `Engine/ECS` | Entity world on Flecs |
| Scene | `Engine/Scene` | Entities and components, hierarchy, a versioned text scene format (versions 1 to 8 load), and instance sets that place one model many times |
| Commands | `Engine/Commands` | `CommandBus`: every scene edit is a typed command, with named undo steps and transactions |
| Renderer | `Engine/Renderer` | Filament renderer: PBR materials, directional, spot and point lights, shadows, image-based lighting, skybox, tone mapping, bloom, ambient occlusion, skinned meshes, instancing, levels of detail, particle batches, thumbnails, and the ImGui renderer |
| Physics | `Engine/Physics` | Box3D rigid bodies, colliders, joints, raycasts, impulses, contact, hit and sensor events, ragdolls built from a skinned model, and the bridge that keeps scene and physics in step |
| Animation | `Engine/Animation` | Skeletons and clips on ozz-animation: sampling, crossfades, an additive layer, clip events and two-bone IK. Animation graphs (`.animgraph`) with states, transitions, blend spaces and parameters |
| Effects | `Engine/Effects` | Particle effects: `.effect` assets and a CPU simulation with bursts, looping, gravity, drag and floor bounces |
| Assets | `Engine/Assets` | Asset database with stable IDs and `.meta` files. Importers for `.glb` (with skins and clips), `.obj`, `.png`, `.jpg`, `.tga`, `.ppm` and `.hdr`, run in the background. Unreal-style package names (`/Game/Textures/Brick`) and redirectors, resolved by a thread-safe virtual file system |
| Gameplay | `Engine/Gameplay` | Input for keyboard, mouse, gamepad and touch, a character mover, a third-person camera, weapons, damage, targets, enemies that patrol and flinch, score, pickups, win and loss rules. Things characters use, such as doors, chairs and drawers, from `.object` files |
| Hordes | `Engine/Horde` | Crowds that find their way to the player, simulated as one group |
| Scripting | `Engine/Scripting` | Sandboxed Lua 5.4: script classes with typed properties, hot reload, a script checker, a step debugger and a profiler |
| Runtime and player | `Engine/Runtime`, `Engine/Player` | The running game, shared by the editor's Play and the standalone player `engine_player`, which can also play and test a game with no window |
| Packaging | `Engine/Package` | Package Project: a game as one `.exe` and one `.pak`, with the files they need |
| Networking | `Engine/Networking` | LAN multiplayer: a host, clients, replication with prediction, and finding games on the network, over GameNetworkingSockets (off by default, `GAMEENGINE_WITH_GNS`) |
| AI agents | `Engine/Remote` | The MCP server `engine_mcp` and its 45 tools, described in [Work with an AI agent](#work-with-an-ai-agent) |
| Android | `Engine/Android` | The Android host, touch controls and APK assembly |
| Online services | `Engine/OnlineServices` | Online service interface and a null implementation |
| Editor | `Engine/Editor` | The 3D editor (`engine_editor`), described below |

### The editor

![The editor with the Asset Browser and the viewport overlay](docs/evidence/ux-phase3/p3_14_browser.jpg)

The editor's controls are modelled on Unreal Engine's:

- **Commands everywhere.** Every action is a named command. Menus, toolbar buttons, tooltips and the shortcut list are all built from
  one registry, and every key can be rebound in **Window > Keyboard Shortcuts**.
- **Everything can be undone.** One ordered history covers the scene, folders and materials. A drag is a single step, and
  **Window > Undo History** jumps to any step.
- **Viewport.** Fly with the right mouse button and `W` `A` `S` `D`, orbit with Alt, pan, dolly and zoom. There are perspective and
  orthographic views, a game view and camera bookmarks.
- **Gizmos.** Move, rotate and scale in world or local axes. Snap to the grid, the floor or a vertex. Alt+drag makes a copy. You can
  type exact amounts mid-drag, such as `x3` or `y90`. What is selected is outlined around its silhouette, as in Unreal: no box, no
  inner edges, and the outline shows even where something hides it.
- **Panels.** The Details panel (labelled Inspector) is generated from property metadata, and editing several objects at once shows
  differing values as "Multiple Values". The Outliner (labelled Scene Hierarchy) has folders, lock, hide and filters. The Asset
  Browser has thumbnails, and rename and move with references kept; a move leaves a redirector until **Fix Up Redirectors**, and assets can be named and typed as `/Game/...`. There is also a Material Editor, a Script Editor, a Lighting panel, a drawer and named
  layouts.
- **Workflow.** Play, simulate, leave the player and take it back. There is a command palette (`Ctrl+Shift+P`), quick open (`Ctrl+P`)
  and a console with console variables and suggestions.
- **Characters and effects.** Imported characters play their clips in the editor and in Play. The Animation panel scrubs clips
  and edits clip events, and the viewport can show the bones. Props attach to bones, characters turn into ragdolls, and the Effect Editor changes
  particle effects while they play in the viewport.
- **Feedback.** Notices pop up in the corner, and a Message Log can be filtered by severity, with links to the objects and assets
  named. Background tasks show progress and can be cancelled. Hold `F1` for a cheat sheet of the keys that work where the mouse is.

## Work with an AI agent

[Build the engine](#build-it) first. Then:

1. Make a project: **File > Project Browser...** in the editor, and pick a template.
2. Turn on **Edit > Allow MCP Control**. It is off by default and is never remembered.
3. Start Claude Code in the project's folder and approve the `gameengine` server. The template's `.mcp.json` starts it.
4. Ask for what you want, for example "Add a platform after the corridor with a ramp up to it, and a door that opens when the player
   comes near. Then play to the goal and show me a picture."

Every new project also gets `AGENTS.md`, a guide for the agent, and `EngineApi/engine.lua`, every function a script can call.

| The agent can | With |
|---|---|
| Ask how something is done | `guide` |
| Look at the level and the running game | `scene_entities`, `viewport_capture`, `game_state` |
| Build | `entity_create`, `entity_set`, `asset_assign`, `material_create` |
| Write scripts and find mistakes in them | `script_write`, `script_check`, `debug_breakpoints` |
| Play and test | `play`, `game_input`, `tests_run` |

Each change it makes to the scene is an undo step named `MCP: ...`, so you can take it back. Files it writes, such as scripts, are not
undo steps. All 45 tools are in [`docs/MCP.md`](docs/MCP.md). Claude Code is the client it was tried with.

An agent can also work with no editor open: scenes, materials and scripts are text files, and the player checks them without a window:

```powershell
engine_player.exe --test <project> | Out-Host                      # the project's script tests
engine_player.exe --headless <project> --capture picture.png | Out-Host   # ten seconds of play, then a picture
```

### Templates

| Template | What it is |
|---|---|
| Blank | A floor, the sun, a sky and a camera |
| Physics Shooter | A first-person arena with physics, ragdolls and scripts |
| Horde | Five minutes against zombies from four spawners |
| Third Person | A character with a camera behind it and a level of steps, slopes and crates |
| Room | A small house where things are used: a door, a chair, a folder, a drawer, a lamp |

## Build it

### Requirements

- Windows 10 or 11, x64
- Visual Studio 2022 with **Desktop development with C++** (tested with MSVC 14.44 and Windows SDK 10.0.26100)
- CMake 3.30 or later, and Ninja
- Python 3, to fetch the dependencies
- Several GB of free disk space and a long first build, because Filament is built from source

### 1. Fetch the third-party sources

The dependencies are not in this repository. They are checked out at the commits pinned in
[`cmake/DependencyLock.cmake`](cmake/DependencyLock.cmake). From the repository's folder:

```powershell
python -I cmake/scripts/fetch_dependencies.py resources box3d GameNetworkingSockets flecs glm spdlog glfw imgui filament ozz-animation lua sol2 ImGuiColorTextEdit
```

This is what the default build needs. `--all` in place of the names fetches everything in the lock file, which LAN multiplayer and
Android need parts of (`protobuf`, `boringssl`). To keep the sources in another folder, name it instead of `resources` and set
`$env:GAMEENGINE_RESOURCES_DIR` to its full path.

If `GAMEENGINE_RESOURCES_DIR` is not set, the build looks for `resources/` inside the repository, which `.gitignore` excludes.
The build never writes into this folder. Keep it on the **same drive** as the build folder, because Filament needs relative paths
between them.

| Dependency | License | Used for |
|---|---|---|
| Filament | Apache-2.0 | Rendering |
| Box3D | MIT | Physics |
| Flecs | MIT | ECS |
| GLFW | zlib | Windows and input |
| Dear ImGui (docking) | MIT | Editor UI |
| GLM | MIT | Math |
| spdlog | MIT | Logging |
| ozz-animation | MIT | Skeletal animation |
| Lua 5.4 and sol2 | MIT | Scripts |
| ImGuiColorTextEdit (goossens' fork) | MIT | The Script Editor |
| GameNetworkingSockets | BSD-style | LAN multiplayer; the default build uses only its headers |

The full list, with commits, is in [`docs/build/dependencies.md`](docs/build/dependencies.md).

### 2. Configure, build and test

From a **Developer PowerShell for VS 2022**, run the commands directly. From any other PowerShell, prefix them with
`cmake/scripts/dev-shell.ps1`, which loads the MSVC environment:

```powershell
./cmake/scripts/dev-shell.ps1 cmake --preset windows-msvc-release
./cmake/scripts/dev-shell.ps1 cmake --build --preset windows-msvc-release
./cmake/scripts/dev-shell.ps1 ctest --preset windows-msvc-release
```

| Preset | Build type | Notes |
|---|---|---|
| `windows-msvc-debug` | Debug | Box3D asserts on |
| `windows-msvc-release` | Release | Use this one to run the editor and the sample |
| `windows-msvc-ci` | RelWithDebInfo | Warnings are errors on engine targets, and dependencies must be at their pinned commits |
| `linux-gcc-debug` | Debug | Authored, not verified. The editor is off |
| `android-arm64-release` | Release | The Android cross build; see [Android](#android) |

| Option | Default | Meaning |
|---|---|---|
| `GAMEENGINE_BUILD_EDITOR` | ON | Build GLFW, ImGui, Filament and the editor |
| `GAMEENGINE_WITH_PHYSICS` | ON | Build Box3D and the physics module |
| `GAMEENGINE_WITH_ANIMATION` | ON | Build ozz-animation. Needs CMake 3.30 |
| `GAMEENGINE_WITH_SCRIPTING` | ON | Build Lua and the scripting module |
| `GAMEENGINE_BUILD_TESTS` | ON | Build the tests and register them with CTest |
| `GAMEENGINE_WARNINGS_AS_ERRORS` | OFF | Treat warnings as errors on engine targets only |
| `GAMEENGINE_WITH_GNS` | OFF | Build LAN multiplayer and the game Dead Signal. Needs `protobuf` in the dependencies folder |

Build troubleshooting, including what to do when `vcvars64.bat` hangs and the Filament-specific rules, is in
[`docs/build/building.md`](docs/build/building.md).

## Run the editor

The editor is written to `build\<preset>\bin`. Run it from there, because it finds its compiled materials in the build folder.

```powershell
build\windows-msvc-release\bin\engine_editor.exe --sample
```

| Option | What it does |
|---|---|
| (none) | Opens the Project Browser: recent projects, and new ones from templates |
| `--sample` | Opens the Physics Shooter sample |
| `--project <folder>` | Opens this project and its start scene |
| `--scene <file>` | Loads this scene at the start |
| `--mcp` | Allows MCP control from the start |
| `--config-dir <folder>` | Keeps settings here instead of `%APPDATA%\GameEngine\` |
| `--smoke` | GPU smoke test: opens a window for a few seconds and checks what was drawn |
| `--screenshot <file.ppm>` | Saves the whole window with the default layout after about four seconds, then quits. `--select <entity name>` and `--panel <panel title>` choose what it shows |
| `--render-test <folder>` | Pixel tests for materials, lights, shadows, skinning and particles, with captures saved to the folder |
| `--perf-run <seconds> --perf-log <file>` | With `--scene`: plays the scene for this long with nobody at the controls, then quits and writes frame timings |

## Use the editor

### Your first scene

1. **Project... > New Empty Project...** in the toolbar. Type a folder path and press Enter. This creates the folder, an `Assets`
   folder and `main.scene`.
2. **Create...** a **Floor**, then a **Cube**.
3. With the mouse over the viewport, press `W` and drag the red arrow.
4. **Create...** a **Falling Sphere**. It appears 3 m above the floor.
5. `Ctrl+S` saves.
6. `Alt+S` simulates, and the sphere falls onto the floor. `Esc` stops, and everything goes back to where it was.

A plain Cube has no collider. To make something solid, use **Falling Cube** or **Floor**, or add a collider with **Add Component**.

### The keys you'll use most

| Keys | Action |
|---|---|
| RMB + `W` `A` `S` `D` / `Q` `E` | Fly / down, up |
| Alt + LMB, Alt + RMB, MMB | Orbit, dolly, pan |
| Wheel / `F` | Zoom / frame the selection |
| `W` / `E` / `R` / `Space` | Move / rotate / scale gizmo / the next one |
| `` Ctrl+` `` | World or local axes |
| Type during a gizmo drag | An exact amount, such as `x3`, `z-1.5`, `y90` |
| `Ctrl+Z` / `Ctrl+Y` | Undo / redo |
| `Ctrl+D`, `Ctrl+C`, `Ctrl+V`, `Delete` | Duplicate, copy, paste, delete |
| `F2` / `Ctrl+G` / `H` / `End` | Rename / group / hide / drop onto the surface below |
| `Alt+G` `Alt+H` `Alt+J` `Alt+K` | Perspective, front, top, side |
| `Alt+P` / `Alt+S` / `F8` / `Esc` | Play / simulate / leave or rejoin the player / pause, then stop |
| `Ctrl+Shift+P` / `Ctrl+P` / `` ` `` | Command palette / quick open / console |
| Hold `F1` | Cheat sheet of the keys that work here |

Every shortcut is in [`docs/EDITOR_SHORTCUTS.md`](docs/EDITOR_SHORTCUTS.md), which is generated from the command registry. The full
walkthrough, covering assets, materials, lighting, the console and where your files are kept, is in
[`docs/EDITOR_GUIDE.md`](docs/EDITOR_GUIDE.md).

### Assets

Drop a file on the window, or type its path in the Asset Browser. Supported formats are `.glb`, `.obj`, `.png`, `.jpg`, `.tga`, `.ppm`
and `.hdr`, up to 64 MB. Imported files are copied into the project's `Assets` folder, each with a `.meta` file that keeps its ID
stable. Drag a model into the viewport to place it. **New material** creates a material, which you edit in the Material Editor, and
**New effect** creates a particle effect, which you edit in the Effect Editor.

### Where things are kept

| What | Where |
|---|---|
| A scene | The `.scene` file named in the toolbar |
| Assets and materials | `Assets\` in the project folder |
| Hidden objects and camera bookmarks | `<scene>.editor`, beside the scene |
| Keys, layout and settings | `keymap.ini`, `layout.ini` and `editor.ini` in `%APPDATA%\GameEngine\` |

## Play the sample

Open **Project... > Open Physics Shooter Sample**, or start the editor with `--sample`. Press **Play**, then click the view. You have
90 seconds to destroy all 12 targets, three of them enemies walking the arena.

| Input | Action |
|---|---|
| `W` `A` `S` `D` / mouse | Move / look |
| LMB | Fire |
| `Space` / `Shift` | Jump / sprint |
| `R` | Reload, or restart once the game has ended |
| `E` | Interact: what a script makes of it, such as pressing a button |
| `Esc` | Free the mouse and pause. Press it again to stop |

Shots push what they hit. Crates topple, a row of dominoes can knock over the last target, glass breaks, and a crate that lands in the
green zone scores points. Static targets stay put, kinematic ones follow a path, and dynamic ones can also be destroyed by a hard fall.
A shot enemy flinches, and a killed one falls as a ragdoll, pushed the way the shot went. Beside the start, a vault through the west
wall stays shut until the pillar's target and the nearest enemy have fallen; inside, `E` at the green button gives 300 points and 20
seconds. The vault's gate and button are Lua scripts. **Stop** puts the scene back exactly as it was.

Everything specific to the shooter is data in [`Samples/PhysicsShooter`](Samples/PhysicsShooter): the scenes, materials, scripts and
a generator script. Its textures, HDR sky and model are CC0, listed in
[`ASSET_LICENSES.md`](Samples/PhysicsShooter/ASSET_LICENSES.md). The sample opens from the source tree, so to experiment, copy the
folder and open the copy with `--project <copy> --scene <copy>\physics_shooter.scene`.

## Play and package a game

`engine_player` plays a project outside the editor, with a start screen, a pause menu and settings:

```powershell
build\windows-msvc-release\bin\engine_player.exe --project <project>
```

**File > Package Project...** in the editor, or `engine_editor.exe --package <project> <folder>`, writes the game as an `.exe` and a
`.pak` with the files they need. More is in [`docs/PLAYER.md`](docs/PLAYER.md).

### Android

The Android build is a cross build on Windows. It needs the Android SDK with NDK 29, and a finished Windows build with
`GAMEENGINE_WITH_GNS=ON`, whose tools it uses. It makes APKs of the games in this repository, signed with a debug key only. The commands
are in [`CLAUDE.md`](CLAUDE.md), "Build (Android)".

### Dead Signal

[`Games/DeadSignal`](Games/DeadSignal) is a zombie game for one to four players on a local network, on Windows and Android. It is built
when `GAMEENGINE_WITH_GNS` is on. Playing on four phones over Wi-Fi has not been tried.

## Test it

```powershell
./cmake/scripts/dev-shell.ps1 ctest --preset windows-msvc-debug              # everything
./cmake/scripts/dev-shell.ps1 ctest --preset windows-msvc-debug -L physics   # one label
./cmake/scripts/dev-shell.ps1 ctest --preset windows-msvc-debug -L smoke     # headless smoke tests
```

There are **1,867 CTest entries** with `GAMEENGINE_WITH_GNS` on (Milestone 14), covering physics and ragdolls, the scene bridge, animation, particles, Lua scripting, gameplay, interactions, hordes, packaging, the player, the MCP tools, assets and package names, networking,
online services, the core, the renderer snapshot and the editor. The editor tests run without a window: the commands, the viewport camera, the panels, the workflow
and the feedback. Each test case runs in its own process. The test framework in `Tests/Framework` has no third-party dependencies.

**Real-input tests** in `Tests/RealInput` drive a Release editor with real mouse and keyboard input. They cover the Milestone 3
workflow, the shooter from start to win and loss, and each phase of the editor UX work:

```powershell
powershell -ExecutionPolicy Bypass -File Tests/RealInput/editor_ux_phase5.ps1 -Editor <engine_editor.exe> -Output <folder>
```

They wait for the desktop to be idle and stop if the editor loses focus, so don't use the PC while they run. A run that stops exits
with code 2 and proves nothing either way. `Tests/Performance/milestone5_performance.ps1` measures the Release editor playing the
sample and a stress scene, and `milestone6_performance.ps1` what 500 scripts cost; they send no input, but also wait for an idle
desktop.

Details are in [`docs/testing/README.md`](docs/testing/README.md). Results and screenshots from every milestone and phase are in
[`docs/evidence`](docs/evidence).

## How it was built

The engine was built in milestones. Each one has a plan, a report and saved evidence.

| Stage | What it delivered | Docs |
|---|---|---|
| Milestone 1 | Core, ECS, scene, commands, render snapshot, physics, networking and online-service interfaces, the build system and the test framework | `docs/architecture/001` to `004` |
| Milestone 2 | Integration of the parallel work: a first editor, the asset pipeline, and a repair and audit pass | [`MILESTONE_2_INTEGRATION_AUDIT.md`](docs/MILESTONE_2_INTEGRATION_AUDIT.md), `docs/integration/` |
| Milestone 3 | A working 3D editor: hierarchy, inspector, gizmos, Play mode with physics, assets, a scene format, DPI scaling. 146 tests | [`MILESTONE_3_REPORT.md`](docs/MILESTONE_3_REPORT.md) |
| Milestone 4 | PBR materials, lighting, shadows, IBL, a Material Editor, gameplay systems and the Physics Shooter sample. 207 tests | [`MILESTONE_4_REPORT.md`](docs/MILESTONE_4_REPORT.md) |
| Editor UX, phases 1 to 5 | The Unreal-style editor: command registry, rebinding, undo history, viewport feel, generated panels, Play, Simulate and Eject, palette and console, toasts, log and background tasks. 409 tests | [`EDITOR_UX_PLAN.md`](docs/EDITOR_UX_PLAN.md) |
| Milestone 5 | Characters and effects: ozz-animation, skinned models, animators, clip events, bone attachments, ragdolls and debris, particles and the Effect Editor, enemies in the sample, performance runs; then package names, redirectors and a silhouette selection outline. 555 tests | [`MILESTONE_5_REPORT.md`](docs/MILESTONE_5_REPORT.md) |
| Milestone 6 | Lua scripting: a sandbox, script classes with typed properties, the Script Editor and hot reload | [`MILESTONE_6_REPORT.md`](docs/MILESTONE_6_REPORT.md) |
| Milestone 7 | The standalone player and Package Project | [`MILESTONE_7_REPORT.md`](docs/MILESTONE_7_REPORT.md) |
| Milestone 8 | The Android build, LAN multiplayer and Dead Signal | [`MILESTONE_8_REPORT.md`](docs/MILESTONE_8_REPORT.md) |
| Milestone 9 | Templates, the Project Browser and hordes | [`MILESTONE_9_REPORT.md`](docs/MILESTONE_9_REPORT.md) |
| Milestone 10 | The MCP server, the headless player, the character mover, the third-person camera and the Third Person template | [`MILESTONE_10_REPORT.md`](docs/MILESTONE_10_REPORT.md) |
| Milestone 11 | Animation graphs, drawing between ticks and touch controls for any game | [`MILESTONE_11_REPORT.md`](docs/MILESTONE_11_REPORT.md) |
| Milestone 12 | Large levels: instance sets, levels of detail and horde navigation | [`MILESTONE_12_REPORT.md`](docs/MILESTONE_12_REPORT.md) |
| Milestone 13 | Script tools: a profiler, a checker and a step debugger | [`MILESTONE_13_REPORT.md`](docs/MILESTONE_13_REPORT.md) |
| Milestone 14 | Things characters use, the Room template, script tests, guides for agents and compressed textures. Its phone measurements are still open | [`MILESTONE_14_REPORT.md`](docs/MILESTONE_14_REPORT.md) |

Design notes are in [`docs/architecture`](docs/architecture). For example, `006-scene-format.md` describes the scene file, and
`008-editor-ux.md` explains how to add a command or an inspectable property.

## Known limits

- **No downloads yet,** and one PC. The engine has not been tried on other PCs or graphics cards, and Linux is not verified.
- **Multiplayer is for local networks only,** and hordes are not networked.
- **Android needs care with graphics.** Large levels reach 30 fps on the test phone only without shadows.
- **Panels can't be dragged out into separate OS windows.** They float inside the main window.
- **The editor isn't packaged.** Run it from the build folder, where its compiled materials are. Packaged games stand alone.
- **Some work still runs on the main thread:** saving and loading a scene, adding a finished import, and reading material thumbnails.
  The import progress bar shows that an import is running, not how far along it is.
- **Dragging in very large scenes is slow.** A frame took about 37 ms with 20,000 separate entities. Instance sets are much faster.
- **There is no unlit or wireframe view yet.** Their commands are listed but can't be run.
- **Animation has gaps.** Fingers don't close round what a hand holds, foot IK does not follow the ground, and a ragdoll can't blend back
  into animation. `.gltf` files must be re-exported as `.glb`.
- **Particles run on the CPU,** on the main thread, and are unlit.
- **The shooter's enemies only patrol.** They don't see, chase or attack the player. Hordes do chase and attack.
- **Mouse gestures can't be rebound yet,** only keys.

Each milestone report and plan phase lists what was not verified, in full.

## Documentation

| Document | Contents |
|---|---|
| [`docs/EDITOR_GUIDE.md`](docs/EDITOR_GUIDE.md) | How to use the editor |
| [`docs/EDITOR_SHORTCUTS.md`](docs/EDITOR_SHORTCUTS.md) | Every command and its keys |
| [`docs/MCP.md`](docs/MCP.md) | Working in the editor with an AI agent: setup and every tool |
| [`docs/SCRIPTING.md`](docs/SCRIPTING.md) | Lua scripts |
| [`docs/SCRIPT_TESTS.md`](docs/SCRIPT_TESTS.md) | Tests for a game, in plain text |
| [`docs/INTERACTIONS.md`](docs/INTERACTIONS.md) | Things characters use, and how to make one |
| [`docs/PLAYER.md`](docs/PLAYER.md) | The player, input, packaging and playing without a window |
| [`docs/ENGINE_FEATURES.md`](docs/ENGINE_FEATURES.md) | Every feature, by area and milestone |
| [`docs/build/building.md`](docs/build/building.md) | Building, presets, options, troubleshooting |
| [`docs/build/dependencies.md`](docs/build/dependencies.md) | Third-party audit, pinned commits, licenses |
| [`docs/testing/README.md`](docs/testing/README.md) | Test suites, labels, the framework, real-input runs |
| [`docs/architecture/`](docs/architecture) | Design notes for each module and milestone |
| [`Samples/PhysicsShooter/README.md`](Samples/PhysicsShooter/README.md) | The sample game |

## License

No license has been chosen for the engine's own code yet. Third-party dependencies and sample assets keep their own licenses, listed
above.
