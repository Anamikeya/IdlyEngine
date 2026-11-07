# Milestone 7 plan: the standalone player and packaging

Branch `milestone-7`, worktree `D:\AI\GameEngine-Integration`, created from `main` at `0f378c0` (the Milestone 6 merge).
**Status: approved 2026-11-06; done 2026-11-07** ([`MILESTONE_7_REPORT.md`](MILESTONE_7_REPORT.md)). Do not merge into
`main` without the user's approval.

Decisions (2026-11-06), the recommended option each time: Play's runtime moves into `Engine/Runtime`, shared by the
editor and the player; content ships as one pack with an index and hashes, in the assets' own formats; Visual Studio's
runtime DLLs ship beside the player; the player has a start screen, a pause menu and settings; scripts can load scenes.

Goal: a game made in the editor ships as a folder that runs on its own, as Unreal's **Package Project** makes one. The
player is a small executable with no editor in it. It opens the game's start scene from a single content pack, plays it
with the same code as the editor's Play, scripts included, and gives the player a start screen, a pause menu and their
own settings. **Package Project** in the editor, or one command line, gathers what the game's scenes use, writes the
pack and puts the player, its shaders, the C++ runtime and the licence notices beside it. The Physics Shooter is packaged
and played from a folder outside the repository, won and lost with real input.

## 1. Audit

### Git

| Check | Result |
|---|---|
| `main` | `0f378c0` *Merge Milestone 6: scripting*, pushed to `origin` with `milestone-6` (`c63d800`) |
| This worktree | `milestone-7`, new, at `main`. Untracked files from earlier runs (`audit.txt`, `build-log.txt`, `smoke-*`, `imgui.ini`, `docs/UNREAL_UX_REFERENCE.md`) are left alone |
| Tests | 616 CTest entries pass at `7a9aace`, whose files `main` matches |

### What exists

| Area | State after Milestone 6 | What the player needs |
|---|---|---|
| Play | `EditorSession` (`Engine/Editor`, 2,880 lines) holds Play's runtime: a copy of the scene with its own command bus, physics, `Game`, `ScriptWorld`, animation, particles and ragdolls, the fixed tick, Restart, and the frame it draws. About a third of the file is that runtime, woven with edit-mode work (previews, selection, undo) | The same runtime without the editor |
| Projects | A project is a folder with an `Assets` folder; nothing says which scene starts the game, what it is called or how its window opens | Project settings |
| Assets | `AssetDatabase` catalogues a folder and imports on first use. The importers are pure functions over bytes, but the database itself reads files and directories with `std::filesystem`. Scanning only reads; writing happens only on import, create, rename and saves | Reading from a pack, and nothing written |
| Scripts | `package_loader` reads scripts through the `VirtualFileSystem`'s `/Game` mount, which maps names to files on disk | The same, from a pack |
| Renderer | `DesktopRenderer` draws the scene into the viewport's image, and ImGui draws the UI over the window with it. Nine Filament materials are compiled by `matc` at build time into the build folder, and the editor finds them by an absolute path compiled in (`EDITOR_MATERIAL_DIR`). The sample is found the same way (`ENGINE_SAMPLES_DIR`) | Materials found beside the executable, and no build path compiled in |
| Window and input | `Main.cpp`: GLFW, ImGui, the editor's UI. `GameInput` turns keys and mouse into actions while the game holds the mouse; `draw_game_hud` draws the HUD with ImGui | The same input and HUD in a window of its own |
| Executable | `engine_editor.exe`, 8.8 MB, links Filament, GLFW and everything else statically, but the MSVC runtime dynamically (`/MD`): `VCRUNTIME140.dll`, `VCRUNTIME140_1.dll`, `MSVCP140.dll`, `MSVCP140_2.dll`, which a clean Windows does not have. The `api-ms-win-crt-*` files are Windows 10's own | The runtime DLLs shipped, or not needed |
| The sample | 22.4 MB in 122 files: two GLB models (14.9 MB), twelve JPEG textures (5.9 MB), one HDR sky (1.4 MB), four scenes, 30 materials, effects and scripts. Every scene and material names its assets by ID and path | All of it, as the shooter uses all of it |

### Tools

Nothing new needs fetching. `matc` is built with Filament, as now; the C++ runtime DLLs come from Visual Studio's own
redistributable folder (`VC\Redist\MSVC\14.44.35112\x64\Microsoft.VC143.CRT`), which Microsoft lets applications ship
beside themselves. Texture compression (KTX2, Basis) would need new tools, which is why it is not in this milestone.

## 2. Architecture

```text
Engine/Runtime (new)   PlaySession: a play session's scene copy, bus, physics, game, scripts, animation, particles,
                       ragdolls, the fixed tick, Restart, scene loads and the frame; ContentServices for the assets
Engine/Assets          ContentSource: a folder (read and write) or a pack (read only); AssetDatabase and the VFS read
                       through it. The pack format, its writer and reader. Cooking: what a set of scenes needs
Engine/Project (new)   ProjectSettings: Game.project, read and written
Engine/Editor          EditorSession runs Play on a PlaySession; Project Settings; Package Project
Player (new)           engine_player.exe: the window, the view, input, the HUD, the start screen, pause menu, settings
Tools                  engine_editor --package <project> <folder>: the same packaging without a window
```

**D1. One runtime for Play and the player.** Play's runtime moves out of `EditorSession` into `Engine/Runtime` as
`PlaySession`, without changing what it does: the editor's Play, Simulate, Restart, scripts, ragdolls and effects run on
it, and so does the player. `PlaySession` gets its models, clips, effects and scripts from a `ContentServices` interface,
which the editor implements over its asset database and the player over the pack. So a game plays the same in the editor
and packaged, and a test can show it: the same input, tick for tick, in both.

**D2. Project settings.** `Game.project` at the project's root, a versioned key/value text file like the others: the
game's name and version, its start scene, the scenes to package, and the window's first size, mode and vsync. The editor
creates it for a project that has none (the Physics Shooter's start scene is `physics_shooter.scene`) and edits it in
**Edit > Project Settings**. The player reads the copy in the package.

**D3. The content pack.** One file, `<Game>.pak`: a header, the files' bytes one after another, and an index of their
paths, offsets, sizes and SHA-256. Nothing is compressed. The player mounts it as `/Game`; a file whose hash does not
match, or a path that leaves the root, is refused. `AssetDatabase` and the script loader read through a `ContentSource`,
so a pack and a folder look alike to them, except that a pack cannot be written. The files keep their formats (PNG, JPEG,
GLB, HDR, Lua, scenes, materials, `.meta`), so packaged content imports exactly as it does in the editor.

**D4. Cooking: what the game uses, and only that.** From the scenes the project packages, the cook follows every
reference: models and their `.meta` (clip events), materials and their maps, environments, effects and their images,
scripts and what they `require`, and assets that script properties name. Redirectors are followed and not shipped. A
reference to nothing stops the cook with the scene, entity and component it came from; an unused asset is listed and
left out. The cook is deterministic: the same project gives the same pack, byte for byte.

**D5. Package Project.** **File > Package Project...** asks for a folder and runs as a task with a progress bar and
Cancel; `engine_editor --package <project> <folder>` does the same from a command line. The folder holds `<Game>.exe`
(the player, renamed), `<Game>.pak`, `Game.project`, `materials\` (the nine `.filamat` files), the MSVC runtime DLLs
(decision 3), and `THIRD_PARTY_NOTICES.txt`, built from the licences of every library linked in and the assets' credits.
The Release player ships; the folder can be zipped and runs from anywhere. The packager writes into an empty folder, or
one it made before, and never deletes anything else.

**D6. The player.** `engine_player.exe` reads `Game.project` beside it, mounts the pack, opens a window (size, fullscreen
or windowed, vsync from the settings) and draws the view filling it, with the HUD over it, through `DesktopRenderer` as
the editor does. Then, with decision 4:
- **Start screen:** the game's name, **Play**, **Settings** and **Quit**.
- **Pause menu** on Esc: **Resume**, **Restart**, **Settings**, **Quit to the start screen**, and **Quit**. Losing the
  window pauses, as in the editor.
- **Settings:** resolution, fullscreen, vsync, mouse sensitivity and invert Y, kept in
  `%LOCALAPPDATA%\<Game>\settings.ini`.

Errors go to `%LOCALAPPDATA%\<Game>\Logs\<date>.log`; one that stops the game, such as a damaged pack or no OpenGL 4.1,
also shows a message box saying what to do. Script errors and the game's issues are logged and the game goes on, as in
Play. `--game-log`, `--perf-run` and `--perf-log` work as in the editor, so tests can read and time the packaged game.

**D7. Loading another scene** (decision 5): `engine.game.load_scene("/Game/Levels/Two")` from a script, and the same
from C++, replaces the play session's scene at the end of the tick and starts it fresh. In the editor's Play, Stop still
returns to the scene being edited. The cook packages each scene a script names in a `load_scene` call written as a
literal, and the scenes listed in the project settings.

**D8. Out of scope:** other platforms, an installer, code signing, a custom icon or version resource in the executable,
compressed or GPU-ready textures, streaming, mods, multiplayer, and a shipping build with assertions and test switches
removed.

## 3. Slices

| # | Slice | Done when |
|---|---|---|
| 0 | **The runtime:** `Engine/Runtime` and `PlaySession`, Play's runtime moved out of `EditorSession` with no change in behavior; `ContentServices`; `Game.project` and Project Settings | Every existing test passes unchanged. `runtime_tests`: a session plays the sample from a folder without an editor; editor tests read and write project settings |
| 1 | **Content sources and the pack:** `ContentSource` (folder, pack), `AssetDatabase` and the script loader reading through it, the pack writer and reader | `asset_tests`: round trips, every asset type imported from a pack, damaged headers, hashes, offsets and paths refused, writes refused, the same catalogue from a folder and its pack |
| 2 | **Cooking:** the dependency walk of D4, its report, the deterministic pack | `asset_tests` and `editor_package_tests`: the sample's scenes need exactly the files they use; a missing reference named with its scene, entity and component; the same pack twice |
| 3 | **The player:** window, view, input, HUD, the start screen, pause menu and settings, logs, error messages, `--game-log` and the timing switches | `player_tests` without a window (settings files, menus' state); the player runs the sample from its folder with real input |
| 4 | **Package Project:** the menu and task, `--package`, the folder of D5, the notices | `editor_package_tests`: the folder's contents, nothing outside it written, a second package over the first; real input packages the sample from the menu |
| 5 | **Scene loads** (decision 5) and **the same run in both:** `load_scene` from scripts, its cook; a test that the editor's Play and the player give the same run | `runtime_tests` and `scripting_tests`; the sample's scripted inputs played in both, compared tick for tick |
| 6 | **The shipped shooter, fresh builds, report:** the sample packaged and played from a folder outside the repository, won and lost with real input; start-up time, pack size, frame rate in the player | The report from runs made in this milestone |

Cut order if time runs short: scene loads, then the settings screen (the file stays), then the start screen (the player
starts in the game).

## 4. Tests

| Area | Where |
|---|---|
| `PlaySession` with no editor: the sample's run, Restart, scripts, ragdolls, effects | `runtime_tests` (new) |
| Everything Play did before the move, unchanged | The existing editor, gameplay and scripting tests, unchanged |
| Project settings: defaults, round trip, bad values refused | `editor_package_tests` (new) |
| Pack format: writing, reading, damage and escapes refused, read only | `asset_tests` |
| Cooking: what a scene needs, missing references, determinism | `asset_tests`, `editor_package_tests` |
| The package folder and `THIRD_PARTY_NOTICES.txt` | `editor_package_tests` |
| Player settings and menus, without a window | `player_tests` (new) |
| The same run in the editor's Play and the player | `runtime_tests` |
| Real input: the packaged shooter won and lost from outside the repository; Package Project from the menu | `Tests/RealInput/milestone7_player.ps1`, `milestone7_package.ps1`, with the focus and idle guards |

## 5. Risks

- **Moving Play's runtime** touches everything Play does. It goes first, as a move with no change in behavior, guarded
  by the 616 tests and the real-input runs of Milestones 5 and 6.
- **The asset database's file access.** It reads, lists and writes files in many places; all of them go through
  `ContentSource`, and writing is refused rather than half done for a pack.
- **Paths compiled into the build.** The editor finds its materials and the sample by absolute paths. The player must not;
  a test runs the package from a folder far from the build, and the player's code has no such path.
- **Other machines.** The player needs OpenGL 4.1 and a 64-bit Windows 10 or later. Only this PC is here; the report will
  say so. An unsigned executable may be stopped by SmartScreen on another PC.
- **Real input** needs a free desktop; the packaged runs use the same guards.

## 6. Decisions for the user

1. **One runtime for Play and the player.** Recommended: move Play's runtime out of the editor into `Engine/Runtime` (D1),
   so the player carries no editor and both play the same code. Alternative: the player runs the editor's session without
   a window. That is quicker to build, but ships the editor's undo, import and project code inside every game.
2. **What the content looks like.** Recommended: one pack file with an index and hashes (D3), in the assets' own formats.
   Alternatives: the files loose in a `Content` folder, which is simplest but easy to change by hand; or, in addition,
   converting textures to compressed GPU formats and models to an engine format at cook time, which loads faster and uses
   less video memory but needs tools not in `resources`.
3. **The C++ runtime.** Recommended: ship Visual Studio's four runtime DLLs beside the player (Microsoft allows it), so
   the folder runs on a clean Windows. Alternatives: require the Visual C++ Redistributable to be installed; or build the
   player and everything it links with the static runtime (`/MT`), which means a second build of Filament and every
   library.
4. **The player's menus.** Recommended: a start screen, a pause menu and a settings screen (D6). Alternative: straight
   into the game, Esc to quit, settings only in the file.
5. **Loading scenes from scripts.** Recommended: `engine.game.load_scene` in this milestone (D7), so a game can have more
   than one level. Alternative: one scene a game until a later milestone.

## 7. Acceptance

- Both MSVC presets build from fresh folders. Every existing test passes, and none is removed or weakened.
- The editor's Play, Simulate and Restart behave as before, on the new runtime.
- **Package Project** writes a folder from which the Physics Shooter runs, copied to a folder outside the repository and
  the build, with no build path, resources folder or Visual Studio needed by it.
- The packaged shooter is won and lost with real input, its scripted vault included, and its settings are kept between
  runs.
- The same inputs give the same run, tick for tick, in the editor's Play and in the player.
- The pack holds what the scenes use and nothing else; a damaged pack is refused with a message, not a crash.
- The report gives the package's size, start-up time and frame rate, lists what was verified, how, and what was not.

## 8. Progress

### Slice 0: the runtime and project settings (done 2026-11-07)

- **`Engine/Runtime`** (`engine::runtime`), moved out of `EditorSession` in four steps, each built with warnings as errors
  and passing every test before the next:
  - `GameContent` (`game_content.h`): the asset folder's catalogue, the renderer's registry and the resolved references,
    package names, the skeletons, clips and ragdoll flesh built from models, and resource release. Material and effect
    drafts reach it through hooks the editor sets.
  - `SceneView` (`scene_view.h`): how any scene is drawn now, the editor's while editing or a run's: the pose an entity is
    drawn with (the host's, its ragdoll's, its animator's), joints and attachments, where things are drawn, the lowest
    joint, clip sets, what a Ragdoll would build, and what animators and emitters give their systems.
  - `scene_parts` and `particle_parts` (`frame_parts.h`): a frame's models, lights, debris, environment and particle
    batches. The editor adds its outlines, hidden entities, grid and camera; a game's camera is `primary_camera`.
  - `PlaySession` (`play_session.h`): the run itself, with its own scene, bus, physics, game, scripts, particles,
    animation and ragdolls; the fixed tick with its timings, pause and step; what the game and scripts ask of clips,
    ragdolls and effects. The editor keeps selection, script hot reload, the messages it shows and Play's identity, and
    after a run's ticks takes their clip events, script messages and physics error.
  - `EditorSession.cpp` went from 2,880 lines to 2,170; the runtime is about 1,600.
- **Project settings** live in `Engine/Runtime` (`project_settings.h`), not in an `Engine/Project` of their own, as the
  player and the packager both need them and they are small. `Game.project` is a versioned key/value file: name,
  version, start scene, the scenes a package holds besides it, and the window's size, mode and vsync. A name must be
  usable as a file name (no `\/:*?"<>|`, no device names, no leading space or trailing dot or space); scenes are paths
  inside the project. **Edit > Project Settings** edits it, with the project's scene files to choose from; a project
  without one gets defaults named after its folder, starting with the open scene. The sample's generator writes the
  sample's: "Physics Shooter", starting with `physics_shooter.scene`.
- **Tests:** `runtime_tests` (5, new): the sample played on a `PlaySession` from its folder with no editor, two runs from
  one scene and input agreeing tick for tick, and `Game.project`. `editor_package_tests` (3, new): the editor's project
  settings. Both presets pass 624 of 624; the 616 before are unchanged.
- **The real editor on it:** `--smoke` and `--render-test` (75 of 75, Fox falling as a ragdoll in Play among them) and
  the vault's real-input run (14 of 14) pass on the Release build. Milestone 5's shooter run waits for slice 1's checks,
  as the desktop was in use.

### Slice 1: content sources and the pack (done 2026-11-07)

- **`ContentSource`** (`content_source.h`): what an asset database reads, listed and read by asset path. `folder_content`
  is a folder, with the database's old checks (a link out of the folder is refused); writes go to its folder.
- **`ContentPack`** (`content_pack.h`): the format of D3. `write_pack` sorts the files by path, takes bytes or a file to
  copy from, hashes each with SHA-256 as it copies, and renames a temporary file into place, so the same files give the
  same pack and a pack is never half written. `ContentPack::open` checks the magic, the version, that the header fits
  the file, the index's hash, and every entry: an asset path, ascending, inside the data. A read checks the file's hash;
  each read has a stream of its own, so reads need nothing shared. SHA-256 is the engine's own (FIPS 180-4), checked
  against the standard digests.
- **`AssetDatabase`** opens over any source: its scan lists the source, and every read goes through it. On a pack every
  write (create, save, move, clip events, import, removing redirectors) fails with InvalidState naming the pack, and
  changes nothing; `find_missing` finds nothing missing in a pack.
- **Scripts** load through the database's source (`package_loader` with a source), so `require` works from a pack.
  `GameContent::open` takes a source too.
- **Found while testing:** a loop over `list().value()` of a temporary `Result` dangles in C++20 and saw no files; the
  test holds the listing first.
- **Tests:** `asset_tests` (6, `content_pack_tests.cpp`): SHA-256, round trips and identical bytes, refused paths, every
  kind of damage refused with a message, the sample's whole asset folder read from a pack as from the folder, and a pack's
  database refusing writes. `runtime_tests` (1): the sample played from a pack exactly as from its folder, tick for tick,
  scripts included. Both presets pass 631 of 631.

### Slice 2: cooking (done 2026-11-07)

- **The pack mirrors the project:** `Game.project` and the scenes at its root, the asset folder under `Assets/`. So the
  scenes travel in the pack with everything else, and the player reads `Assets/` through `sub_content`, a read-only view
  of a folder in another source. The plan had `Game.project` beside the pack (D5); inside it, it is checked like the rest.
- **`Engine/Package`** (`engine::package`, new): `plan_cook` reads a project and its settings and lists what the pack
  holds; `write_cooked_pack` writes it, and refuses a plan with problems, naming the first three. The editor and its
  command line use it; a game never links it.
- **The walk (D4):** each scene's references (models, textures, materials and their slots, the environment's image when
  it is set to one, effects, clip sources, scripts and asset values of scripts), then each asset's own: a material's
  maps, an effect's image, and in a script `require "..."` and `Asset("...")` written as text, line comments left out.
  Each asset goes with its `.meta`. References are found as the runtime finds them: by ID, then path, then package
  names, which follow redirectors. One only a redirector finds is written into the packaged scene or material pointing at
  the asset, as no redirector is shipped. A reference to nothing is a problem with its file, entity and component.
- **What the sample's pack holds:** its one scene and what it draws, with the other scenes' assets and the three scripts
  it does not run left out.
- **Tests:** `package_tests` (5, new). Both presets pass 636 of 636.

### Slice 3: the player (done 2026-11-07)

- **`Engine/Player`** (new), three targets:
  - `engine_player_core`, with no window: the game's files from its pack or a project folder (`open_game_pack`,
    `open_game_folder`), `PlayerGame` (the screens of D6 and what each choice does to the run), the settings file, the
    log, and the run logs.
  - `engine_play_frontend`: the HUD, the game's input and the UI map, moved out of the editor, which now links them. The
    HUD takes its title and can leave its overlays to a host with menus of its own; the input takes a sensitivity and
    invert Y. The editor's `--game-log` and `--perf-log` are written by the same code as the player's, line for line.
  - `engine_player`: the program, a window application with `wmain`, so paths in any language work.
- **The run behind the menus:** the start screen shows the scene with a run waiting at its first tick, so Play starts it
  exactly as a fresh one; Restart and the start screen each start a new run. Esc and losing the window pause and let go
  of every key held. A run that fails to start leaves the one before it in place.
- **The window:** the settings' size, not resizable by dragging. Fullscreen uses the screen's own resolution, so the
  display never changes mode. **Vsync** needed one addition to the renderer: Filament's WGL platform never sets a swap
  interval, so `DesktopRenderer` now runs on a subclass that sets it on the render thread (`WglPlatform.cpp`) when a host
  asks (`set_vsync`). The editor never asks, so it keeps the driver's. Measured: 60 frames a second with it on, 572
  without, on the sample.
- **Settings and logs:** `settings.ini` and `Logs\<date>.log` under `%LOCALAPPDATA%\<Game>`, or `--user-dir`. A value in
  the settings that cannot be used keeps its default and is logged. Each change is saved at once, so closing the window
  loses nothing. An error that stops the game is logged and shown in a message box saying what to do (`--no-dialogs` for
  tests): no pack, a damaged pack, a missing material, no OpenGL 4.1 (asked for with a hidden window before Filament
  starts), a scene that does not read. A timed run (`--perf-run`) takes neither the mouse nor the keyboard's focus.
- **Found while testing:** a screen capture of the fullscreen player showed its last windowed frame in a corner of a
  black screen. A fullscreen OpenGL window bypasses the desktop's compositor, which screen captures read; the frame the
  GPU drew was whole. `--capture-dir` makes F12 save that frame, and the real-input run checks it.
- **No build paths:** the player finds `materials\` and `<exe name>.pak` beside itself. The build copies the nine
  materials beside it.
- **Tests:** `player_tests` (10, new). Both presets pass 646 of 646. On the Release build, the editor's `--smoke` and
  `--render-test` (75 of 75) pass after the HUD moved; `Tests/RealInput/milestone7_player.ps1` (18 of 18) plays the
  sample's folder in the player, through every menu, the settings kept between two runs (`docs/evidence/m7-player/`); and the editor's Play, on the moved HUD and input, passes the vault's run (14 of 14) and
  Milestone 5's shooter run (26 of 26), which slice 0 had left for later. Each passed on its first attempt.

### Slice 4: Package Project (done 2026-11-07)

- **The folder (D5)**, written by `package::write_package` (`Engine/Package`, `package.h`): `<Game>.exe` (the player),
  `<Game>.pak`, `materials\` (the nine `.filamat`), the four runtime DLLs, `THIRD_PARTY_NOTICES.txt` and
  `PACKAGE_MANIFEST.txt`, each file's size and SHA-256. `Game.project` is in the pack, as slice 2 decided. The sample's,
  from the Release build: 17 files, 30.2 MB (the player 7.1 MB, the pack 23.3 MB), written in 0.3 s. The same project
  and player give the same folder, byte for byte.
- **The player kit:** the build puts what a package takes beside the editor (`player_kit`): the player and its materials,
  `msvc-runtime\` and the notices. **The runtime DLLs** come from the Redist folder that CMake's
  `InstallRequiredSystemLibraries` matches to the compiler (14.44.35211), into a folder of their own, so the build's
  programs keep using the system's. Package Project reads the player's import table and ships the DLLs of the runtime
  it imports, which are the four the audit named; any other DLL it imports must be one of Windows' own, and a Debug
  player, whose runtime may not be shipped, is refused. **The notices** (`Engine/Player/ThirdPartyNotices.cmake`): the
  licence of each library in the player, read from the dependency tree with its pinned commit, then the project's
  credits file, a new optional `credits` in `Game.project` (the sample's is `ASSET_LICENSES.md`), editable in Project
  Settings. Which libraries: those the Release player's link map showed, thirteen; ImGuizmo, ImGuiColorTextEdit,
  spdlog and getopt are in libraries it links, but none of their code is in it. The player no longer links the packager.
- **Never anything else:** it packages into an empty folder, or one with an earlier package's manifest, and replaces or
  removes only what that manifest lists. Someone's file where one of the package's would go, a damaged manifest, a
  manifest naming a path out of the folder, a folder inside the asset folder, and a staging folder left by a package
  that did not finish all refuse it. Everything is written into `.package-staging` first; Cancel, a failure or a file in
  use (the game running from the folder) before files move leaves the folder as it was. Before they move, the manifest
  lists the earlier package's files and the new ones, so a package that stops halfway is finished by the next.
- **The editor:** **File > Package Project...** opens a dialog with the game's name and start scene, a folder field with
  **Browse...** (the system's folder picker), and what is in the folder now, looked at again as it is typed: it will be
  made, it is empty, an earlier package is there, or why it is refused. **Package**, or **Save and Package** with
  unsaved changes, runs on a worker of the session's, from the files as saved, in the task toasts with a progress bar
  and **Cancel**; the end goes to a toast and the Message Log with the files, size and time, what was removed and what
  was left out. The dialog remembers the folder for the project. `engine_editor --package <project> <folder>` does the
  same without a window and prints each file with its hash.
- **Tests:** `package_tests` (7 more, 12), `editor_package_tests` (4 more, 7) and `engine.editor.package_command_line`
  (new); `runtime_tests` check the credits setting. Both presets pass 658 of 658. On the Release build,
  `Tests/RealInput/milestone7_package.ps1` (14 of 14) packages a copy of the sample from the File menu into a folder outside
  the repository, again over it, sees someone's folder refused, and runs the packaged game from its folder: the start
  screen, Play, Esc and Quit, on the runtime DLLs beside it (`docs/evidence/m7-package/`). It passed on its first
  attempt, and again on the final build, with the editor's `--smoke`.
- **Found while testing:** CMake's `file(WRITE)` writes CRLF on Windows, so the kit's notices arrive with CRLF and the
  package writes its copy with LF, the credits too. One full Release run had a Milestone 5 test,
  `names_resolve_from_other_threads_while_the_index_changes`, run into its 10 s cap as the last of 658, under load; it
  passed alone five times and in the next full run. It times threads against each other, and is left as it is for now.

### Slice 5: scene loads, and the same run in both (done 2026-11-07)

- **`engine.game.load_scene("levels/two.scene")` (D7).** A scene is named as `Game.project` names scenes, relative to
  the project, not with a `/Game/...` name as D7's example had it: scenes live in the project, not in its asset folder.
  The script world takes the ask (the last of a tick wins; a name that is not a scene's is an error at its line), and
  `PlaySession` takes it at the end of the tick and ticks no more. The host reads the scene and calls
  `PlaySession::load`, which starts it fresh with the run's content and options, its game started if the old one's was,
  paused if the old run was; the old run goes on untouched should that fail, and only then are its scripts stopped.
  `PlaySession::load_scene` asks the same from C++. A load ends the tick that asked whatever the frames, and the next
  update plays the new scene's first tick.
- **The editor's Play** loads the open scene as it is in the editor and any other as saved in the project. Stop
  returns to the scene being edited; Restart starts again the scene being played. A scene that cannot be had is the
  script's error, and the game goes on where it is. **The player** loads from its pack; Restart and Play again start the
  scene being played again, Start screen the first; a scene the pack has not is in the log with what to do. Each scene
  loaded is a scene of its own to the renderer. Both hosts' `--game-log` say `scene=`.
- **The cook** packages each scene a script loads by a name written as text, with all it uses; a name built in a
  variable is not followed (Project Settings lists such scenes), and one that is not in the project is the script's
  problem.
- **The same run in both:** `play_parity_tests` drive the editor's `EditorSession` and the player's `PlayerGame` as
  their windows do, frame, look, keys and update, with one input of walking, turning, firing, jumping, reloading and
  using. The sample's 900 ticks, the player's from its cooked pack, and a two-level game loading three times in 500
  ticks, are the same in both after every tick: every entity, the HUD, the particles alive and the scene. They were
  the same on the first run of the test; nothing in either host had to change for it.
- **Through the renderer:** a two-level copy of the sample, packaged with `engine_editor --package` and its game run
  unattended for 10 s (`--perf-run`), loaded its scenes four times, 150 and 120 ticks apart as its scripts asked, with
  600 frames drawn, none over 22 ms, and ended normally.
- **Tests:** `script_world_tests` (1 more), `runtime_tests` (2 more), `package_tests` (1 more) and
  `play_parity_tests` (3, new). Both presets pass 665 of 665.

### Slice 6: the shipped shooter, fresh builds, the report (done 2026-11-07)

- **`Tests/RealInput/milestone7_shipped.ps1`:** the sample packaged with `engine_editor --package`, zipped and unzipped
  outside the repository; a copy with a changed byte refused with its message; the unzipped game played with real input:
  the vault, the win, Play again, the loss, and a resolution kept between two starts. The running game's modules are its
  own five and Windows'. 14 of 14 on the fresh Release build, before the fixes below and after them
  ([`evidence/m7-shipped`](evidence/m7-shipped)).
- **`Tests/Performance/milestone7_performance.ps1`:** the package is 30.2 MB in 17 files (the pack 22.2 MB), 20.9 MB
  zipped. Over three runs at `5277197`, the first frame comes 777 to 817 ms after start; 60 fps with vsync on, 571 to
  581 with it off; no frame over 36 ms. With vsync on, a frame now and then takes two of the display's intervals, more
  often while the desktop is busy ([`evidence/m7-performance`](evidence/m7-performance)).
- **Found while testing:** the run's first trial failed its loss check, as someone used the mouse in the game's window
  while the run waited with nobody at the controls; `InputDriver.psm1` has `Wait-Untouched` for such waits now.
- **Fresh builds** of both presets from empty folders at `db8fcaa`: 665 of 665 each, `--smoke`, and `--render-test` 75 of
  75. On that Release build, the real-input runs of slices 3 and 4 and Milestones 5's and 6's in the editor found two
  faults, both fixed at `5277197`:
  - The editor crashed now and then as it closed. ImGui saves its layout, as its context is destroyed, to a file name
    the editor had already freed; the fault had been there since 2026-10-30. Milestone 6's vault run passed every check
    of the game, then this crash failed its last check.
  - The player's F12 capture for tests was lost when Filament skipped the frame it was pressed in, as the window went
    fullscreen (the player's run: 17 of 18).
- **At `5277197`**, both folders rebuilt and 665 of 665 again, `--smoke` and `--render-test` again. On the Release build,
  every real-input run passed on its first attempt: the shipped game 14 of 14, Package Project 14 of 14, the player 18 of
  18, Milestone 6's vault 14 of 14 and Milestone 5's shooter 26 of 26. The report:
  [`MILESTONE_7_REPORT.md`](MILESTONE_7_REPORT.md).
