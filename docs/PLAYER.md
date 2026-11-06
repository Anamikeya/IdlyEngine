# The player

`engine_player.exe` plays a game without the editor (Milestone 7). Package Project ships it renamed as `<Game>.exe`,
beside the game's pack `<Game>.pak` and a `materials` folder. It needs 64-bit Windows 10 or later and a graphics driver
with OpenGL 4.1.

## What a person sees

- **Start screen:** the game's name over its scene, with **Play**, **Settings** and **Quit**, and the keys along the
  bottom. The game waits behind it at its first moment, so Play starts it exactly as a fresh one.
- **Playing:** the game holds the mouse. **Esc** pauses, and so does switching to another window.
- **Pause menu:** **Resume** (or Esc again), **Restart** for a fresh game, **Settings**, **Start screen** and **Quit**.
- **A game won or lost** shows its score with **Play again**, **Start screen** and **Quit**; R plays again too.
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
| `--game-log <file>` | The game's state as text, 20 lines a second: the editor's Play fields, with the player's screen, window and settings in front and where the camera looks |
| `--perf-log <file>` | Timings when the program ends, as the editor writes them |
| `--perf-run <seconds>` | With `--perf-log`: Play starts by itself two seconds in, nobody at the controls, and the program ends after that long. It neither takes the mouse nor the keyboard's focus |
| `--ui-map <file>` | Where the menus' controls are, for real-input runs |
| `--capture-dir <folder>` | F12 saves the frame as the GPU drew it, `capture-<n>.ppm`. A screen capture cannot see a fullscreen window, which bypasses the desktop's compositor |
| `--no-dialogs` | An error that stops the game goes to the log and stderr only |

## How it is built

`Engine/Player` holds three targets. `engine_player_core` is the game behind the menus without a window: the files from
a pack or a folder, the screens and what each choice does to the run, the settings file and the log; `player_tests`
drive it. `engine_play_frontend` is the HUD, the game's input and the UI map, on ImGui and GLFW, which the editor's Play
uses too, so both show the same HUD and read the mouse the same way. `engine_player` is the program. Both run the game
on `runtime::PlaySession`. The player finds its materials and its pack beside itself; no path from the build is
compiled into it.
