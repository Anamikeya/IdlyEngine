# Milestone 7 report: the standalone player and packaging

Branch `milestone-7`, worktree `D:\AI\GameEngine-Integration`. Plan: [`MILESTONE_7_PLAN.md`](MILESTONE_7_PLAN.md). The
player: [`PLAYER.md`](PLAYER.md). Scene loads for script authors: [`SCRIPTING.md`](SCRIPTING.md#loading-another-scene).
Every result below was produced at commit `5277197` (code, tests, sample), with two exceptions. The earlier slices'
own real-input runs were made on their slices' commits and are listed with them. The build times come from empty folders
at `db8fcaa`, as `5277197` changed only two source files and a test script after it. The commit after `5277197` adds
only documents and evidence. **Not merged into `main`, and not pushed:** both wait for your approval.

## Verdict

**Done: every acceptance criterion is met.** A project packages, from the File menu or the command line, into a folder
that runs on its own: the player as `<Game>.exe`, one pack checked with SHA-256, its materials, the four runtime DLLs it
imports, the licence notices and a manifest. The shipped shooter, unzipped outside the repository and the build, was won
and lost with real input, its scripted vault included, and kept its settings between starts. Scripts can load another
scene, and the same inputs give the same run in the editor's Play and in the player, tick for tick.
- **Builds and tests:** both presets build from empty folders and pass all 665 tests, 49 more than `main`.
- **Real input:** at the final commit, the shipped game, Package Project, the player, and Milestones 5's and 6's shooter
  runs in the editor all passed on their first attempt.
- **The shipped game:** 30.2 MB in 17 files, 20.9 MB zipped. Its first frame comes about 0.8 s after it starts. It runs
  at 60 fps with vsync on, the display's rate, and at 571 to 581 fps with vsync off. No frame took 100 ms.

The final runs found two faults, both fixed: the editor could crash as it closed, a fault there since 2026-10-30, and
the player's F12 capture for tests could be lost.

Open:
- **Another PC:** the shipped game has run only on this one, which has Visual Studio. What it loads shows it uses
  nothing of Visual Studio's, but no PC without it has run it.
- **Frame pacing with vsync on:** a frame now and then takes two of the display's intervals, more often while the
  desktop is busy.
- **The slow frame of Milestone 5** is still unexplained in the editor; the player does not have it.
- **The Colliders display** decision is still yours, from Milestone 5.

## What it added

| Slice | What | Evidence |
|---|---|---|
| 0 | `Engine/Runtime`: Play's runtime moved out of `EditorSession` with no change in what it does (`PlaySession`, `GameContent`, `SceneView`, a frame's parts); project settings in `Game.project` and **Edit > Project Settings** | `runtime_tests`, `editor_package_tests`; every earlier test unchanged |
| 1 | Content sources and the content pack: one file with an index and SHA-256 of every file; the asset database and scripts read through either a folder or a pack, and a pack refuses writes | `asset_tests` (`content_pack_tests.cpp`), `runtime_tests` |
| 2 | Cooking: from the scenes a game packages, every reference followed, redirectors resolved and not shipped, a reference to nothing named with where it is; the same project gives the same pack, byte for byte | `package_tests` |
| 3 | `engine_player.exe`: the start screen, pause menu and settings, the log, error messages, vsync, fullscreen at the screen's own resolution; the HUD, the game's input and the run logs shared with the editor | `player_tests`, [`evidence/m7-player`](evidence/m7-player) |
| 4 | **File > Package Project** and `engine_editor --package`: the player as `<Game>.exe`, the pack, the materials, Visual Studio's runtime DLLs it imports, the licence notices and a manifest, in a folder it never writes outside of | `package_tests`, `editor_package_tests`, [`evidence/m7-package`](evidence/m7-package) |
| 5 | `engine.game.load_scene`, its cook, and the same run in the editor's Play and in the player, compared tick for tick | `play_parity_tests`, `runtime_tests`, `script_world_tests`, `package_tests` |
| 6 | The shipped shooter, played and measured; fresh builds; this report | [`evidence/m7-shipped`](evidence/m7-shipped), [`evidence/m7-performance`](evidence/m7-performance) |

The progress notes for each slice, with what testing found, are in section 8 of the plan.

## Acceptance criteria

| Criterion (plan section 7) | Result | Evidence |
|---|---|---|
| Both MSVC presets build from fresh folders | Met | [Build and test results](#build-and-test-results) |
| Every existing test passes, and none is removed or weakened | Met: 665 of 665, 49 more than `main`'s 616, none removed or changed | [Existing tests changed](#existing-tests-changed) |
| The editor's Play, Simulate and Restart behave as before, on the new runtime | Met | Every earlier editor test unchanged and passing; on the fresh build, the GPU smoke test, the render test (Fox falling as a ragdoll in Play among its 75 checks), and Milestone 5's and 6's real-input runs of the shooter in the editor's Play ([Real input](#real-input)) |
| **Package Project** writes a folder from which the Physics Shooter runs, copied to a folder outside the repository and the build, with no build path, resources folder or Visual Studio needed by it | Met on this PC | Package Project from the File menu (slice 4) and from the command line; the folder zipped and unzipped elsewhere, every file as the manifest says, the game played there; the running game's 70 modules are its own five and Windows' (the graphics driver's included), none from the build, the dependency tree or Visual Studio. A PC without Visual Studio was not available ([Not verified](#not-verified)) |
| The packaged shooter is won and lost with real input, its scripted vault included, and its settings are kept between runs | Met | `milestone7_shipped.ps1`, 14 of 14: the gate held the player, opened after its room's targets, the button paid once, won with 2,300 points; Play again, lost on the clock; a resolution set in Settings kept when started again ([`evidence/m7-shipped`](evidence/m7-shipped)) |
| The same inputs give the same run, tick for tick, in the editor's Play and in the player | Met | `play_parity_tests`: the sample for 900 ticks, the player's from its cooked pack, and a two-level game with three scene loads, the same after every tick in every entity, the HUD, the particles and the scene |
| The pack holds what the scenes use and nothing else; a damaged pack is refused with a message, not a crash | Met | `package_tests` (the sample's pack: its scene's assets in, the other scenes' and unused scripts out, 19 assets left out); `asset_tests` and `player_tests` (every kind of damage refused, saying what to do); the shipped run refused a pack with one byte changed, exit code 1, with its message |
| The report gives the package's size, start-up time and frame rate, lists what was verified, how, and what was not | Met | [The shipped game](#the-shipped-game), [Not verified](#not-verified) |

## Build and test results

Both MSVC presets were configured and built in empty folders at `db8fcaa` on 2026-11-07, then tested; the table is
that build's. The final real-input runs then found two faults, and the same folders were rebuilt with their fixes at
`5277197` and tested again (below the table). The machine is a Ryzen 7 5800X with 128 GB and an RTX 3080, on Windows 10
Pro, with MSVC 19.44 and Ninja.

| Preset | Folder | Configure | Build | CTest | `--smoke` | `--render-test` |
|---|---|---|---|---|---|---|
| `windows-msvc-release` | `build-m7-windows-msvc-release` | 9 s | 309 s, 1,148 steps | 665 of 665 | Passed, 103 frames | 75 of 75 |
| `windows-msvc-ci` | `build-m7-windows-msvc-ci` | 8 s | 307 s, 1,148 steps | 665 of 665 | Passed, 102 frames | 75 of 75 |

- **At `5277197`:** each folder rebuilt in 4 steps, with no warning (the editor's and the player's `main` compiled and
  linked); 665 of 665 on both; `--smoke` passed on both (103 frames each) and `--render-test` 75 of 75 on both.
- **Warnings:** the CI preset treats warnings in engine code as errors, and it built clean. Its log has 1,256 warnings,
  as Milestone 6's had: 875 are the compiler saying `/std:c++20` overrides `/std:c++latest`, 379 are in Filament, and
  2 are Filament's code instantiated in MSVC's headers. None is in the engine, the player, the packager or the tests.
- **CTest:** 665 entries, each test case its own process, and one for the editor's `--package` command line.
- **Line endings:** every source file, script and document this milestone changed is stored with LF. Of its evidence,
  slice 3's results file is stored with CRLF, as its run wrote it, like Milestone 5's. None of the files that `main`
  stores with a byte order mark was changed.

## Real input

At `5277197`, on the fresh Release build, with the real mouse and keyboard through `Tests/RealInput/InputDriver.psm1`
and its focus and idle guards. Results: [`evidence/m7-shipped`](evidence/m7-shipped) (`real_input_*.txt`).

| Run | What it does | Result |
|---|---|---|
| `milestone7_shipped.ps1` (slice 6) | The sample packaged, zipped and unzipped outside the repository; a damaged copy refused; the unzipped game played from its folder: what it loads, the scripted vault, the win, Play again, the loss, a setting kept between two starts | 14 of 14, the first attempt |
| `milestone7_package.ps1` (slice 4) | **File > Package Project** typed into, packaged outside the repository, again over it, someone's folder refused; the packaged game run from its folder on the runtime beside it | 14 of 14, the first attempt |
| `milestone7_player.ps1` (slice 3) | The player's start screen, Play, Esc and Resume; resolution, invert Y and sensitivity taking effect at once, vsync off and on, fullscreen as the GPU drew it; Restart, the start screen, Quit; started again with the settings it was left with | 18 of 18, the first attempt |
| `milestone6_shooter.ps1` (Milestone 6) | The scripted vault in the editor's Play: the gate, the button, won, restarted with the gate shut, and lost; no script fails; Stop gives back the scene byte for byte; the editor closes cleanly | 14 of 14, the first attempt |
| `shooter_acceptance.ps1` (Milestone 5) | The shooter's 26 steps in the editor's Play: moving, walls, jumping, shooting, glass, crates, the bonus zone, enemies falling as ragdolls, the chain, winning, Restart, Pause, losing, and Stop | 26 of 26, the first attempt |

- **At `db8fcaa`, before the fixes,** the same five runs found the two faults under
  [Defects](#defects-found-and-fixed). The player's run passed 17 of 18, with no frame captured in fullscreen. Milestone
  6's passed 13 of 14: every check of the game passed, then the editor crashed as it closed. The other three passed:
  the shipped game's and Package Project's 14 of 14 each, and Milestone 5's 26 of 26.
- **The shipped game's numbers:** the shut gate held the player at x -16.000. The button paid 300 points and 20 seconds,
  once. The game was won with 2,300 points and 28 s left (29 on its screen, which counts a second begun).
- **A trial of the shipped run,** before the final builds, failed its loss check: someone had used the mouse in the
  game's window during the 90 s it waits with nobody at the controls, firing 73 rounds and destroying four targets. The
  guards looked only before the run's own input; `Wait-Untouched` now stops a run should anyone touch the controls in
  such a wait. A reproduction with a 6 s clock showed the game carries no input into the next one.
- The slices' own runs, on their commits: slice 3's 18 of 18 ([`evidence/m7-player`](evidence/m7-player)), slice 4's
  14 of 14 ([`evidence/m7-package`](evidence/m7-package)); slice 0's and 3's runs of the vault in the editor (14 of 14)
  and of Milestone 5's shooter (26 of 26).

## The shipped game

Measured three times on the fresh Release build at `5277197` by `Tests/Performance/milestone7_performance.ps1`: the
packaged game run with `--perf-run`, unattended and unfocused, each run on an idle desktop
([`evidence/m7-performance`](evidence/m7-performance), each run's numbers apart). MB is 2^20 bytes.

| | |
|---|---|
| **Size** | 17 files, 30.2 MB: the pack 22.2 MB, the program 6.7 MB, Visual Studio's four runtime DLLs 1.0 MB, the nine materials 0.3 MB. Zipped, 20.9 MB |
| **Start-up** | The first frame 777 to 817 ms after the program started, 798 ms at the median, over 15 starts |
| **Frame rate, vsync on** (its own settings: 1600x900, windowed) | 60.0 fps, the display's rate, in every run; frame p99 18.6 ms in two runs and 34.0 ms in the third, the longest frame 33.8 to 35.2 ms; 3.4 ms of CPU a frame |
| **Frame rate, vsync off** | 571 to 581 fps; frame p99 4.1 to 4.3 ms, the longest 6.1 to 28.8 ms; 0.7 ms of CPU and 1.2 ms of GPU a frame |

- No frame took 100 ms in any run. **With vsync on, a frame now and then took two of the display's intervals** (33 ms)
  rather than one, while the game's own work is a fifth of one: 3.4 ms of CPU a frame. In two runs, 1 frame in 100 or
  fewer took over 18.6 ms. In the third, more did: this session was busy through it, writing files, its window
  redrawing beside the game's. The first measurement, at `db8fcaa`, had no such frame (the longest 21.4 ms).
- **The slow frame of Milestone 5,** which comes once 27 s into Play in the editor, nearly all of it in the editor's UI
  and frame snapshot, is not in the player.
- The player's frame costs less than the editor's Play of the same scene (7.0 ms of CPU in Milestone 6): it draws no
  editor panels.
- The sample's pack holds its one scene and what it uses: 38 of the asset folder's 57 assets, with the other scenes'
  and the scripts it does not run left out. The same project gives the same pack, byte for byte: the CI build's and the
  Release build's command lines wrote the same SHA-256, and so did every packaging in slice 6's runs.

## Defects found and fixed

| Defect | Found by | Fix |
|---|---|---|
| **The editor crashed now and then as it closed** (0xC0000005 in `KERNELBASE.dll`): ImGui keeps a pointer to the layout file's name and saves the layout to it when its context is destroyed, but the name was freed before that. There since 2026-10-30; it shows only when the freed memory has been reused | Milestone 6's vault run on the fresh build: every check of the game passed, then the editor crashed on closing | The name is declared before the window and ImGui, so it outlives them |
| **Filament's OpenGL platform on Windows never sets a swap interval,** so vsync was whatever the driver chose, and could not be turned on or off | Slice 3's settings screen | `DesktopRenderer` runs on a subclass of Filament's WGL platform that sets it on the render thread when the host asks (`set_vsync`); the editor never asks, and keeps the driver's |
| The editor's main loop kept the game's pointer across `update()`, which a scene load replaces | Reading the loop for slice 5 | It asks for the game again after the update |
| CMake's `file(WRITE)` writes CRLF on Windows, so the package's notices would have mixed line endings with the credits after them | `package_tests` | The packager writes its copy with LF |
| A package cancelled into a folder whose parent it had also made left that parent behind | Reading `write_package` | It remembers every folder it made, and takes them all away again |
| A package that failed after Cancel was pressed was reported as cancelled, which says the folder is as it was | Reading the editor's job | Cancelled only when Cancel stopped it |
| The Package Project dialog took a path pasted with quotes (Explorer's **Copy as path**) as a folder name | Reading the dialog | Quotes and spaces round the path are taken off |
| The player's F12 capture (`--capture-dir`, for tests) was lost when the frame it was pressed in was not drawn, as Filament skips frames while the GPU catches up just after the window goes fullscreen | The player's real-input run on the fresh build: 17 of 18, no frame captured | The request is kept until a frame is drawn; the run presses F12 again should a press be lost |

Faults in tests and scripts, also fixed: a loop over the listing of a temporary `Result` saw nothing in C++20 (slice 1);
a comparison of iterators from two temporaries, and brace lists splitting the test macros (slice 3); a screen capture
of the fullscreen player showed a stale frame, as a fullscreen OpenGL window bypasses the desktop's compositor, so the
run checks the frame the GPU drew (`--capture-dir`); and the shipped run's first trial could not read a process's exit
code, as PowerShell keeps one only for a process whose handle was taken while it ran.

## Existing tests changed

None was removed, and no existing test case was changed. Changed around them:

| File | Change | Why |
|---|---|---|
| `Tests/CMakeLists.txt` | New executables and tests registered; `player_tests` links the packager it uses to make a pack | New tests |
| `Tests/RealInput/InputDriver.psm1` | F12 among the keys it can press; `Wait-Untouched`, for a wait in which the run sends nothing | The player's frame capture (slice 3); the shipped run's trial, which someone's mouse spoiled (slice 6) |
| `Tests/Scripting/script_world_tests.cpp` | One test added | `engine.game.load_scene` |
| `docs/EDITOR_SHORTCUTS.md`, which `editor_ux_tests` compares with the command table | Two commands added: **Edit > Project Settings** and **File > Package Project** | The new commands; the test is unchanged |

## Deviations from the plan

- **Project settings live in `Engine/Runtime`,** not in an `Engine/Project` of their own (slice 0): the player and the
  packager both need them, and they are small.
- **`Game.project` travels inside the pack,** not beside it (D5, slice 2), so it is checked like everything else.
- **Scenes are named as `Game.project` names them,** relative to the project (`levels/two.scene`), not with a
  `/Game/Levels/Two` name as D7's example had it: scenes live in the project, not in its asset folder.
- **Additions the plan did not have:** a `credits` file in `Game.project`, whose text the notices carry after the
  libraries'; `PACKAGE_MANIFEST.txt`, which lets a package go over an earlier one and nothing else; `--capture-dir` in
  the player, for the GPU's frame; `scene=` in the game logs; Restart replaying the scene being played.
- **The runtime DLLs are chosen by the player's import table,** from the Redist folder CMake finds, rather than named:
  they come out as the four the audit named.
- **The package folder's tests are in `package_tests`**, beside the cook's, and the editor's in `editor_package_tests`,
  where the plan had them all; `engine.editor.package_command_line` tests the command line.
- **The real-input runs are `milestone7_player.ps1`, `milestone7_package.ps1` and `milestone7_shipped.ps1`.** The plan
  named the first for the shipped game.
- **The libraries in the notices** are those the Release player's link map showed, thirteen; four others the player's
  libraries contain (ImGuizmo, ImGuiColorTextEdit, spdlog with fmt, getopt) are not in it.

## Not verified

- **Another PC, and a clean Windows.** Every run was on this one, which has Visual Studio and its runtime installed. The
  shipped game was shown to load the runtime DLLs beside it and nothing from Visual Studio, the build or the dependency
  tree, but no PC without them has run it. Nor has any PC without OpenGL 4.1: the message it would give was tested only
  by `player_tests`, through the code that gives it.
- **SmartScreen.** A program copied from another PC carries a mark that may make Windows warn before running it, as the
  game is not signed. Copies made on this PC carry no such mark.
- **The settings folder of a real profile.** Every run used `--user-dir`, so as not to write into this profile; where
  the game would put them, `%LOCALAPPDATA%\<Game>`, is tested only by `player_tests`.
- **By hand, with real input:** **Browse...**'s system folder window, **Cancel** on a running package (packaging the sample
  takes 0.3 s, too short to reach the button; tests cancel it at every step), packaging over a running game (tested by
  holding the file open), and a scene load in the editor's window (`play_parity_tests` drive the editor's session
  without one, and the player's window was run through four loads unattended).
- **Hosted CI.** No hosted run has been checked from this machine, and `milestone-7` is not pushed.
- **Linux.** The `linux-gcc-debug` preset was not built.
- **Displays other than this one:** a 3840x2160 monitor, which Windows lists at 59 Hz and which took the game's frames
  at 60 a second. Fullscreen on a second monitor was not tried.

## Known limitations

- **Windows only, 64-bit, OpenGL 4.1.** No other platform or graphics API.
- **Out of scope as planned (D8):** an installer, code signing, an icon or version resource in the program, compressed or
  GPU-ready textures, streaming, mods, and a shipping build with the test switches removed.
- **A Debug build cannot package:** its player needs Visual Studio's debug libraries, which may not be shipped.
- **A scene a script names in a variable** is not found by the cook; it must be listed in Project Settings.
- **Nothing carries over a scene load:** the new scene starts its game afresh, its score included.
- **The editor's game issues** (what the game or scripts asked for that could not be done) are still not shown in the
  editor, as before; only a failed scene load is, as a script error. The player logs them all.
- **No crash reports or telemetry:** the log and the message box are all a player has.
- **Frame pacing with vsync on:** a frame now and then takes two of the display's intervals rather than one, more often
  while the desktop is busy ([The shipped game](#the-shipped-game)). Why was not looked into.
- **The Colliders display** decision is still yours, from Milestone 5, and **the slow frame of Milestone 5** is unexplained.
- **No multiplayer.** GameNetworkingSockets is still deferred (it needs protobuf).
