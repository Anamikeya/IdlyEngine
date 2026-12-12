# The player

`engine_player.exe` plays a game without the editor (Milestone 7). Package Project ships it renamed as `<Game>.exe`,
beside the game's pack `<Game>.pak` and the rest of the package folder (below). It needs 64-bit Windows 10 or later and a
graphics driver with OpenGL 4.1, and nothing installed.

## What a person sees

- **Start screen:** the game's name over its scene, with **Play**, **Settings** and **Quit**, and the keys along the
  bottom. The game waits behind it at its first moment, so Play starts it exactly as a fresh one.
- **Playing:** the game holds the mouse. **Esc** pauses, and so does switching to another window.
- **Pause menu:** **Resume** (or Esc again), **Restart** for a fresh game, **Settings**, **Start screen** and **Quit**.
- **A game won or lost** shows its score with **Play again**, **Start screen** and **Quit**; R plays again too.
- **Another scene:** a script's `engine.game.load_scene` goes on in another scene of the pack once the tick ends, the
  game going as it was (`docs/SCRIPTING.md`). Restart and Play again start the scene being played again; Start screen
  goes back to the first. A scene the pack does not have is written to the log, and the game goes on where it is.
- **Settings:** the window's resolution, fullscreen, vsync, the mouse's sensitivity (0.1 to 5 times the game's own) and
  invert Y. Each takes effect at once and is saved at once. Fullscreen uses the screen's own resolution, so the display
  never changes mode; the resolution is the window's.

## Where it keeps things

| | |
|---|---|
| `%LOCALAPPDATA%\<Game>\settings.ini` | The Settings screen's choices. The game's `Game.project` gives the first values; a value that is missing or cannot be used keeps its default, and the log says which |
| `%LOCALAPPDATA%\<Game>\Logs\<date>.log` | One a day, each run added: when it started and from where, the window, its first frame's time, settings changed, script errors and output, what the game or its content could not do, and how it ended |

An error that stops the game, such as a missing or damaged pack, a missing material or no OpenGL 4.1, goes to the log
and to a message box that says what to do. Script errors and the game's problems are logged and the game goes on, as in
the editor's Play.

## Switches

For development and tests; a person never needs them.

| | |
|---|---|
| `--pack <file>` | The pack, when it is not `<exe name>.pak` beside the exe |
| `--project <folder>` | A project folder instead of a pack, read as the editor has it: `Game.project`, the scenes, `Assets` |
| `--user-dir <folder>` | Settings and logs there instead of `%LOCALAPPDATA%\<Game>` |
| `--game-log <file>` | The game's state as text, 20 lines a second: the editor's Play fields, with the player's screen, window, settings and the scene being played (`scene=`) in front and where the camera looks. Each script error is said once, on a line of its own after the state line: `script_error=<file>:<line>: <message>` (line breaks as spaces, at most 300 bytes after `=`); `script_errors=N` on the state line still counts them |
| `--perf-log <file>` | Timings when the program ends, as the editor writes them |
| `--perf-run <seconds>` | With `--perf-log`: Play starts by itself two seconds in, nobody at the controls, and the program ends after that long. It neither takes the mouse nor the keyboard's focus |
| `--ui-map <file>` | Where the menus' controls are, for real-input runs |
| `--capture-dir <folder>` | F12 saves the frame as the GPU drew it, `capture-<n>.ppm`. A screen capture cannot see a fullscreen window, which bypasses the desktop's compositor |
| `--no-dialogs` | An error that stops the game goes to the log and stderr only |

## The package

**File > Package Project...** in the editor, or `engine_editor --package <project> <folder>`, writes:

| | |
|---|---|
| `<Game>.exe` | The player, renamed: it opens the pack named as itself |
| `<Game>.pak` | `Game.project`, the scenes and the assets they use, cooked (`Engine/Package/include/engine/package/cook.h`) |
| `materials\*.filamat` | The renderer's nine Filament materials |
| `vcruntime140.dll`, `vcruntime140_1.dll`, `msvcp140.dll`, `msvcp140_2.dll` | Visual Studio's C++ runtime: the DLLs of it the player imports, as its import table names them |
| `THIRD_PARTY_NOTICES.txt` | The licence of each library in the player, then the project's credits file (`credits` in `Game.project`) |
| `PACKAGE_MANIFEST.txt` | Each file Package Project wrote, with its size and SHA-256 |

Every other DLL the player imports must be part of Windows: Package Project reads its import table, and refuses a player
that needs one that is neither Windows' nor beside it, or a Debug player, whose runtime may not be shipped.

It packages into an empty folder, or one it packaged into before, and replaces or removes only the files that package's
manifest lists: anything else in the folder stays, and anything else where one of its files would go stops it. It never
packages inside the project's asset folder. Everything is written into `.package-staging` in the folder first, and moved
into place once it is all there, so a package that fails or is cancelled leaves the folder as it was; one whose program
is running, which Windows will not let anyone replace, stops before anything changes and says so. The same project and
player give the same folder, byte for byte.

## How it is built

`Engine/Player` holds three targets. `engine_player_core` is the game behind the menus without a window: the files from
a pack or a folder, the screens and what each choice does to the run, the settings file and the log; `player_tests`
drive it. `engine_play_frontend` is the HUD, the game's input and the UI map, on ImGui and GLFW, which the editor's Play
uses too, so both show the same HUD and read the mouse the same way. `engine_player` is the program. Both run the game
on `runtime::PlaySession`. The player finds its materials and its pack beside itself; no path from the build is
compiled into it, and it does not link the packager.

`player_kit` puts what Package Project takes beside the editor, in the build's `bin` folder: the player and its
`materials`, `msvc-runtime\` (Visual Studio's runtime DLLs from the Redist folder matching the compiler, as CMake's
`InstallRequiredSystemLibraries` finds it; in a folder of their own, so the build's programs keep using the system's) and
`THIRD_PARTY_NOTICES.txt`, which `Engine/Player/ThirdPartyNotices.cmake` writes from the libraries' own licence files
and the commits they are pinned at. The libraries it lists are those the Release player's link map showed.
