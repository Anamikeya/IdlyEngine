# The player

`engine_player.exe` plays a game without the editor (Milestone 7). Package Project ships it renamed as `<Game>.exe`,
beside the game's pack `<Game>.pak` and the rest of the package folder (below). It needs 64-bit Windows 10 or later and a
graphics driver with OpenGL 4.1, and nothing installed.

## What a person sees

- **Loading screen** (Milestone 14): the game's name and a bar while the first scene is loaded, about 30 ms of work between
  two pictures. Nothing of the game runs until all of it is there and on the graphics card. A scene loaded later, by a script,
  Restart or Start screen, shows it only when that takes over a quarter of a second; until then the last picture stays, and what
  is loaded already takes no time at all. Losing the window meanwhile pauses the game that was being played.
- **Start screen:** the game's name over its scene, with **Play**, **Settings** and **Quit**, and the keys along the
  bottom: those the game binds in `Game.project` (Milestone 14; of a gamepad while one is used, and on a phone what the thumbs do), also in the pause menu, or the shooter's for a game without input lines. The game waits behind it at its first moment, so Play starts it exactly as a fresh one.
- **Playing:** the game holds the mouse. **Esc** pauses, and so does switching to another window.
- **Pause menu:** **Resume** (or Esc again), **Restart** for a fresh game, **Settings**, **Start screen** and **Quit**.
- **A game won or lost** shows its score with **Play again**, **Start screen** and **Quit**; R plays again too. A game
  without a time limit (characters alone, such as the Third Person template) shows a score only once a script scored.
- **Another scene:** a script's `engine.game.load_scene` goes on in another scene of the pack once the tick ends, the
  game going as it was (`docs/SCRIPTING.md`). Restart and Play again start the scene being played again; Start screen
  goes back to the first. A scene the pack does not have is written to the log, and the game goes on where it is.
- **Settings:** the window's resolution, fullscreen, vsync, the mouse's sensitivity (0.1 to 5 times the game's own) and
  invert Y. Each takes effect at once and is saved at once. Fullscreen uses the screen's own resolution, so the display
  never changes mode; the resolution is the window's.

## Input

A game names its own actions and axes in `Game.project` (Milestone 10), one line each, any number of them:

```
input_action "Jump" key:Space pad:A
input_action "Fire" mouse:Left pad:RightTrigger
input_axis "move_y" keys:S,W pad:LeftY- dead_zone 0.2
input_axis "look_x" mouse:X pad:RightX scale 1.5 invert 0
```

- A name is 1 to 32 letters, digits or `_`, starting with a letter; actions and axes share names, so each is named
  once. At most 64 actions, 64 axes and 16 bindings each.
- Bindings: `key:<key>`, `mouse:<button>`, `pad:<button>` and `pad:<axis>`; an axis also takes `keys:<negative>,<positive>`
  (two keys against each other) and `mouse:X` / `mouse:Y` (the mouse's movement). A trailing `-` counts a binding the
  other way (`pad:LeftY-`: the stick pushed forward, which GLFW reads as negative, is +1). Names are read in any case.
- An action is down while any of its bindings is: a key or button held, or a stick or trigger past half way (in its
  direction).
- An axis adds its bindings, a key giving 1 (times its sign), a stick or trigger its position past `dead_zone`
  (default 0.15) rescaled to reach 1; the sum is kept within -1 to 1, then times `scale` (default 1), then turned
  over by `invert 1`. The mouse's movement is added after that clamp, in device units, as the look takes it; a stick
  bound to a look axis turns it as `1000` device units a second at full tilt.
- Keys: `A`-`Z`, `0`-`9`, `Space`, `Enter`, `Tab`, `Backspace`, `Insert`, `Delete`, `Left`, `Right`, `Up`, `Down`,
  `PageUp`, `PageDown`, `Home`, `End`, `CapsLock`, `F1`-`F7`, `F9`-`F12`, `Keypad0`-`Keypad9`, `LeftShift`, `LeftControl`,
  `LeftAlt`, `RightShift`, `RightControl`, `RightAlt`, `Apostrophe`, `Comma`, `Minus`, `Period`, `Slash`, `Semicolon`,
  `Equal`, `LeftBracket`, `Backslash`, `RightBracket`, `Grave`. Esc (pause) and F8 (the editor's eject) are the
  engine's own.
- Mouse: `Left`, `Right`, `Middle`, `Button4`-`Button8`; `X` and `Y` for axes.
- Gamepad buttons: `A`, `B`, `X`, `Y`, `LeftBumper`, `RightBumper`, `Back`, `Start`, `Guide`, `LeftThumb`, `RightThumb`,
  `DpadUp`, `DpadDown`, `DpadLeft`, `DpadRight`; axes: `LeftX`, `LeftY`, `RightX`, `RightY` (-1 to 1, down and right
  positive), `LeftTrigger`, `RightTrigger` (0 to 1). Names are the Xbox layout's, as GLFW's gamepad mappings give them.
- A mistake stops the game from opening, with its line: `line 7: 'Spcae' is not a key name (in 'key:Spcae'; ...)`.

A project with no `input_action` or `input_axis` line plays with the engine's fixed actions on their old keys, exactly
as before: `MoveForward` W, `MoveBack` S, `MoveLeft` A, `MoveRight` D, `Jump` Space, `Sprint` LeftShift, `Fire` the left
button, `Reload` R, `Interact` E, `Shoulder` Q, the mouse to look; and on a gamepad the D-pad and left stick to move,
A to jump, the left stick's click to sprint, the right trigger to fire, X to reload, Y to interact, the right bumper for
the shoulder and the right stick to look. `InteractNext` (Milestone 14) is on Tab and the left bumper, and `PutDown` on G; on a gamepad it has no button here, since X reloads. A game that names its input names them all: the defaults are not added to it.

### Using things

In a scene with interactive objects (Milestone 14, slice 2d; `INTERACT` in the scene) the engine chooses what the player can use: the thing within
1.9 m that is nearest and most looked at, if nothing hides it. It is outlined, and a short list beside it says what can be done, at the bottom of
the screen when the thing is out of the picture. At most four lines are the thing's.

- `Interact` does the marked line, `InteractNext` marks the next one. "Stand up" (or "Stop" on the way) has a line of its own below the others and is
  always there; a new push to walk does the same.
- **Taking and putting down** (slice 3a). What is in a hand has lines of its own after the thing's, at the most four together, or alone where nothing is chosen. `PutDown` puts down what was taken last whatever is marked: on the place that is looked at, at the
  free spot nearest to the look. Where there is no place nothing can be put down; where there is no room the line says so, up to 10 ticks after the room has gone or come, and the press goes by what is there then; after one that is refused the line says so at once. `Interact` marks what is in the hand last of all, after "Stand up", so a press on a chair does not drop it.
  An open drawer and what lies in it have each other's lines.
  A hand that holds something opens and shuts nothing: the other one does. Who dies, falls or is removed leaves the thing on the floor beside them.
- **Reading** (slice 3b). A thing with pages is read from the hand ("Read the folder"), standing or seated. The page is large on the screen. `Interact` turns to the next and stops after the last, `InteractNext` turns back, `PutDown` stops at once. So does a new push to walk; who was already walking when they pressed `Interact` walks on and reads.
  For 15 ticks after a press that stopped it no key and no button does anything, so a double press neither gets up nor puts the thing down.
  Who reads in a chair stops reading first and gets up with the next press. Nothing else can be chosen until then.
- A line that is grey says why it cannot be done just now, such as "Something is in the way". It is never marked; when there is no other, `Interact` says the reason again.
- **A press that was for a thing is not seen by scripts;** one with nothing to use is. So is `InteractNext` where there are not two lines to choose from, and `Interact` while something only goes on by
  itself ("Getting up"), but for a second press within 15 ticks. A scene with no interactive object has its input as before.
- A game with `input_action` lines of its own needs both: `input_action "Interact" key:E pad:Y` and `input_action "InteractNext" key:Tab pad:LeftBumper`, and with things to carry `input_action "PutDown" key:G pad:X`.
  Without them, or with two actions on one key, button or trigger, the run says so in its issues and Package Project in its notes. Neither stops anything.
- **On a phone** (slice 2e) every line is a button with its text, and so is the way out, framed in yellow and always in the same place, the lowest; a small ring marks the thing. A finger does that line at once, whatever is marked; on a grey one it has the
  reason said. **A tap on the thing itself** (at most 200 ms and 10 dp, not on a button nor in the circle where the stick is drawn; anything more turns the view or walks) does what it has one line for, also from across the room: the character walks there, round
  corners too, at most 10 m. With several lines, or one that cannot be done now, the thing's buttons show and stay until the person walks away from it (0.3 m, but not in the first 2 s, so a thumb may stay on the stick), turns away, taps on something else or 10 s are over. A tap within 25 dp of a thing means it, unless something hides it.
- `highlight 1 0.667 0.157` in `Game.project` is the outline's colour (red, green, blue, 0 to 1; this orange when the line is left out), `highlight none`
  draws none. A phone never draws it: there it costs more than 1 ms a frame. An engine from before it refuses the file.

The built-in rules read the fixed names when the game has them: `MoveForward`... `Shoulder` as actions, and the axes
`move_x`, `move_y` (walking at the stick's speed, so half a stick is half the speed), `look_x` and `look_y`. Scripts read
any name through `engine.input` (`docs/SCRIPTING.md`).

The first gamepad GLFW knows a mapping for plays, while the game holds the mouse. Whichever device was touched last
drives: a key or button, or the mouse moved, gives the keyboard and mouse; a pad button, or a stick or trigger pushed past
half way, gives the pad. Only the driving device's holds and axes count, so a stick resting a little off centre does
not walk someone who is using the keyboard; a press counts from either. While the pad drives, the mouse's movement is
kept and added up: once it comes to 2 device units the mouse drives again, with all of that movement, so slow aiming
is never lost. On a phone the screen is a device of its own in the same rule (below).

### Touch controls (Android)

On a phone the game's own actions and axes are on the screen (Milestone 11). `Game.project` may place them, naming the
game's actions (in quotes) and axes:

```
touch_stick left move_x move_y sprint "Sprint"
touch_look look_x look_y scale 1
touch_button "Roll" at 168 52 radius 28 label "ROLL"
touch_button "Map" at 24 24 left top radius 22 label "MAP"
```

- `touch_stick <left|right> <across axis> <forward axis> [sprint "<action>"]`: a floating stick on that side of the
  screen (its 42%); the thumb comes down anywhere there. Its push goes into the two axes through each axis's
  `dead_zone` and `scale`: inside the dead zone 0, outside it the push itself, so half a push is half the axis (and half
  the walking speed). Pushed to the rim, forward, it holds the sprint action. Once. Unlike a pad's stick the push is
  not rescaled past the dead zone, so it jumps from 0 to the dead zone's value at its edge.
- `touch_stick <left|right> actions [sprint "<action>"]`: the same stick for a game with `MoveForward`, `MoveBack`,
  `MoveLeft` and `MoveRight` actions and no move axes: each is held while the push that way is past 0.35, at full
  walking speed, as the phone's stick held W, S, A and D before Milestone 11.
- `touch_look <across axis> <down axis> [scale <s>]`: a drag on the rest of the screen moves the two axes as the mouse
  does (2.5 device units a dp, times `scale`; a drag across a 160 dp hand-width turns about 50 degrees). A finger that
  came down on a button and slides turns the view too. Once.
- `touch_button "<action>" at <x> <y> [left] [top] [radius <dp>] [label "<text>"]`: a button for an action, its centre
  `x` and `y` dp from the bottom-right corner, or from the left and/or top edge. `radius` 8 to 200 (28 when left out);
  a finger within 1.2 of it is on the button. `label` 1 to 16 bytes of UTF-8 text (16 letters of plain ASCII, fewer
  with accents), the action's name in capitals when left out.
  Any number of fingers, on any buttons at once; a tap shorter than a frame still presses. At most 16 buttons, one per
  action.
- Every name must be one of the game's (with no input lines, the fixed ones); a line naming anything else stops the
  game from opening, with its line. Settings saved by the editor keep them, after the input lines, with every button's
  `radius` and `label` written out.

Any touch line replaces the whole automatic layout: the lines are the layout. A game that writes only a
`touch_button` line has no stick and no look drag, and so cannot walk or turn on a phone; write `touch_stick` and
`touch_look` lines as well.

With no touch line the layout is made from the bindings: a left stick on `move_x`/`move_y` sprinting with `Sprint`
(without those axes, a stick on the `Move...` actions if the game has any, as `touch_stick left actions`), a look drag on `look_x`/`look_y`, and a button for each other action except the `Move...` ones and `Sprint`, at most six,
in an arc at the bottom right in the order the actions are named (the first is the largest). The Third Person template
gets JUMP, ROLL and SHOULDER. A game with no input lines at all keeps the phone's layout from before: FIRE, JUMP,
RELOAD and USE (`Interact`), no button for `Shoulder`. The pause button stays at the top right.

In a scene with things to use (Milestone 14, slice 2e; "Using things" above) up to four buttons of 116 x 44 dp for what can be done and one for the way out stand beside the free thumb,
wherever the layout's own buttons, the pause button and the stick's side leave room, in columns from the edge inward. They are made smaller, to 0.7 of that, where a game's layout leaves less, and lie over its buttons only when even
that does not fit. `Interact`, `InteractNext` and `PutDown` have no button of their own there, whatever the layout says: `Interact`'s comes back while nothing can be done, if the scene has scripts that may want it.
While something is read the page stands between the stick and the buttons, and these are "Next page", "Page back" and "Stop reading", always in the same places.
The buttons come and go without touching a finger that is down: the thumb on the stick walks on, and a finger resting where a new button appears does not press it. For 0.3 s after a button has gone
a finger that comes down in its place does nothing, so a double tap on "Stop" is one press. There a finger's first movement counts from the moment it is no tap any more, with all it moved until then: after 10 dp or 200 ms, up to 250 ms
(and a frame) for one that rests. A thumb that comes down in the stick's drawn circle walks at once; elsewhere on the stick's side a short touch is a tap.

While a finger drives (an action going down or tapped, the stick leaving the centre, a drag), only the screen's holds
and axes count, as with the gamepad; a key or pad button takes over again. A thumb that stays on the stick meanwhile
takes the screen back when it pushes past the axis's dead zone or moves a quarter of the stick's travel from where it
was. In a frame where both the screen and a key or pad button were touched, the one touched last drives that frame, and
a drag in it is not used. The look reaches scripts as `look_x` and
`look_y`, and the game turns the view from them as it does from the mouse.

### Graphics on a phone

A game on the phone is drawn at 0.6 of the screen's resolution, with FXAA, no MSAA and low shadows to 30 m. `Game.project` may
change that for a game that is too heavy for it, or light enough for more (Milestone 13):

```
phone_graphics scale 0.5 shadows 0 skinned 16
```

- `scale` 0.25 to 1; `msaa` 1 to 4; `fxaa` 0 or 1; `shadows` 0 (off) to 3 (high), the most a scene gets; `skinned` 0 to 4096, how many
  of a horde's nearest agents get a skeleton of their own (48 when left out; Dead Signal's own host has no such horde and does not
  use it). Each once, in any order, at least one; what is left out keeps the default. A value out of its range or an unknown word is an error with its line.
- One line. The Windows player and the editor do not use it; settings saved by the editor keep it. An engine from before it refuses the file.
- The template Room has `phone_graphics shadows 0`. The District has the budget accepted for the Adreno 611, with which it runs at about 32 fps there (`docs/evidence/m13-phone/README.txt`).

These can also be set when the app is started with intent string extras (`adb shell am start -n
<package>/android.app.NativeActivity --es scale 0.75 --es msaa 2`): `scale` (the drawn resolution against the screen's), `msaa`,
`fxaa` (`0` turns it off) and `shadows` (the most shadow quality, 0 off to 3 high). They win over the game's line. Values past their range are taken as
the nearest end, with no error: `scale` 0.25 to 1, `msaa` 1 to 4, `shadows` 0 to 3; text that is not a number (`nan`
included) reads as 0 and is clamped the same way. The `Graphics:` line the app writes to logcat once the game's files are open says what was used; when they do not open, it says so, without the game's line.

Three more are for measuring. `autopilot 1` keeps the screen on and presses Play once the app has the focus (Dead Signal plays
itself instead, as before); it does not press Play again after the app lost the focus and paused. Games run by the engine's own
host, not Dead Signal, also take `scene` (a scene to open with instead of `start_scene`, one the package holds) and `skinned`
(how many of a horde's nearest agents get a skeleton of their own, 0 to 4096). Every 10 s the engine's host writes a line to logcat (tag
`GameEngine`): frames a second; the milliseconds a frame spent in the update, the UI, building and rendering, and the slowest
frame; the ticks run (600 in 10 s is full speed, fewer is slow motion); the horde's agents; and for the last frame the
renderables, the instances drawn and the GPU's time (that one frame's, not a mean; `GPU time not known` when the driver does not say). `docs/evidence/m13-phone/measure.py` runs an app with them and reads these lines; its README beside it, and `docs/evidence/m12-phone/README.txt` for the other sizes and settings, measure the District APK.

Since Milestone 14 (slice 0) the same host also says what a game holds in memory. When the renderer starts, `Compressed textures:`
names the formats the driver offers (ASTC, ETC2, BC1 and BC3, BC5, BC7). With each 10-second line comes `memory:`, in MiB: what the renderer has
uploaded, by kind (textures, meshes, render targets, and the rest: the sky, lists of placements, the UI), and the images, models and clips kept decoded in main memory;
and, when that changed, the ten assets that take the most. These are the sizes of what we made ourselves, exact for that; what the driver
adds is not in them. Android's low-memory warning is logged. In a scene with things to use a line `interactions:` follows the first (slice 8a): the milliseconds a tick took on average for choosing and doing, and beside
them for the clips and hands that show it; how many of these ticks took over 1 ms, the budget of a phone; and the longest of both since the start. `docs/evidence/m14-phone/tools/phone_run.py` reads all of this for the full room. Three more extras measure:

- `time_pictures 300,900,1800` (1 to 8 ticks, rising): when the game has passed the last of them, it waits while each of those frames is timed, the scene
  alone at the drawn resolution, the whole picture on a target of the window's size, and the whole picture with the outline on the object nearest the
  middle. The way is the one of the lab (`AI_Filament`), so the numbers compare: batches of pictures drawn off screen, at most
  four under way, from an idle graphics chip to an idle one, less a short batch, in 15 rounds of shuffled order; a line gives the median and the
  middle half. It ends with a check, that twice the pictures take twice as long, and with `The pictures are timed`. The GPU's time in the 10-second line is one frame's and cannot be compared with these.
- `resume 1`: a game that was being played when the app lost the front goes on by itself once it is back. A pause made with Back or the pause button stays.
- `fill_memory 1200` (MiB, at most 1220): 10 s after the start the app fills 100 MiB of main memory every 2 s, the last block only what is missing, until it
  and the graphics memory counted reach that much together (its own part as Android's `TOTAL PSS` counts it); holds it for 60 s and gives it back. If Android warns, less than 150 MiB are left or the app
  loses the front or its window, all of it is given back at once and the test is over. **Android may close other apps for it**, so ask the phone's owner first.

## Where it keeps things

| | |
|---|---|
| `%LOCALAPPDATA%\<Game>\settings.ini` | The Settings screen's choices. The game's `Game.project` gives the first values; a value that is missing or cannot be used keeps its default, and the log says which |
| `%LOCALAPPDATA%\<Game>\Logs\<date>.log` | One a day, each run added: when it started and from where, the window, its first frame's time, settings changed, script errors and output, what the game or its content could not do, and how it ended |

An error that stops the game, such as a missing or damaged pack, a missing material or no OpenGL 4.1, goes to the log
and to a message box that says what to do. Script errors and the game's problems are logged and the game goes on, as in
the editor's Play.

Limits a run reaches that change what it does without an error are logged once, as `Game:` lines (Milestone 12, fix
F5): the horde full (4,096 agents; spawns past that are refused, and `engine.horde.spawn` returns how many came), more
than 1,024 clip events in one tick (the oldest are dropped), and the game in slow motion (its ticks take longer than
real time; at most five run a frame and the time left over is dropped; said after 30 such frames in a row, or after
three or more that took five seconds together, and counted
in the perf log as `slow_motion_updates` and `slow_motion_dropped_s`). More than 200,000 particles alive at once (a
frame draws 200,000) is a content problem, and lights past what the renderer lights or shadows (the 255 point and spot
lights nearest the camera, one shadowed directional light, 60 shadow maps shared by point lights at 6 each and spot
lights at 1) are `warning` lines, once a scene. Debris (64 pieces) and effects fired once (256) replace their oldest
past their limits with nothing logged. A headless run feeds whole ticks, so it is never in slow motion.

## Switches

For development and tests; a person never needs them.

| | |
|---|---|
| `--pack <file>` | The pack, when it is not `<exe name>.pak` beside the exe |
| `--project <folder>` | A project folder instead of a pack, read as the editor has it: `Game.project`, the scenes, `Assets` |
| `--user-dir <folder>` | Settings and logs there instead of `%LOCALAPPDATA%\<Game>` |
| `--game-log <file>` | The game's state as text, 20 lines a second: the editor's Play fields, with the player's screen, window, settings and the scene being played (`scene=`) in front and where the camera looks. Each script error is said once, on a line of its own after the state line: `script_error=<file>:<line>: <message>` (line breaks as spaces, at most 300 bytes after `=`); `script_errors=N` on the state line still counts them |
| `--perf-log <file>` | Timings when the program ends, as the editor writes them. Since slice 6 of Milestone 12 `horde_step_ms_mean` and `_max`, the horde's part of the gameplay tick, and `horde_navigation_ms_mean` and `_max`, what of that went into finding ways round the walls. Since Milestone 12 (slice 2b) also `renderables_peak` and what instance sets drew (`instance_sets`, `instances`, `instances_drawn_mean` for the camera, `instances_casting_mean` into shadow maps, `instance_draws_mean`, `instance_uploads`). Since slice 3 also the triangles a drawn frame held, before Filament leaves out whole renderables: `object_triangles_mean` for entities, `instance_triangles_mean` for sets in the camera's view and `instance_shadow_triangles_mean` for sets casting shadows (each caster once, though the sun's shadow has 1 to 4 maps by its quality and draws a caster into each it reaches), each with a `_full_mean` saying what full detail would take, and `level_switches`, how often something changed its level of detail. A `--perf-log` or `--game-log` whose folder does not exist is refused before the window opens (Milestone 12, fix F3). Since Milestone 13 the player records what each script costs while this switch is given, never without it, and the log ends with it: see "What scripts cost" below. Since Milestone 14 (slice 0) also what the game holds at the end: `gpu_texture_bytes`, `gpu_mesh_bytes`, `gpu_target_bytes` and `gpu_other_bytes` (what the renderer made, not what the driver adds), `decoded_asset_bytes` in main memory, `texture_formats`, and up to ten `largest_asset <bytes> <path>` lines. Since slice 8a also what interactive objects cost a tick: `interactions_ms_mean` and `_max` for choosing and doing, `interaction_figures_ms_mean` and `_max` for the clips, palms and feet that show it, and `interaction_ticks_over_200us` and `_over_1000us`, the ticks in which both together took longer than a PC's and a phone's budget; all 0 without such objects |
| `--perf-run <seconds>` | With `--perf-log`: Play starts by itself two seconds in, nobody at the controls, and the program ends after that long. It neither takes the mouse nor the keyboard's focus. Since Milestone 12 (slice 0) this Play starts the start scene anew instead of resuming the run behind the start screen, so the log holds the run's own start and first frames |
| `--perf-ticks <n>` | With `--perf-run` (Milestone 12, slice 0): the program ends once the game has run `n` ticks, and `--perf-run`'s seconds are the most it may take. A camera that moves by ticks is then drawn over the same way however slow the frames are. The log says which ended it: `perf_run_ended_by ticks` or `seconds` |
| `--time-pictures <tick,...>` | With `--perf-run` and without `--perf-ticks` (Milestone 14, slice 0): the frames of these ticks (1 to 8, rising) are timed one by one, as the phone's extra `time_pictures` does ("Graphics on a phone"), and the program ends after it. The perf log gets a `picture` line for each case. The time the game waited is in that run's frame times, so take those from another run; what the timing drew into is freed before the memory is counted. A run whose seconds end before the last tick has timed nothing: the log and stderr say so, and the exit code is 1 |
| `--hidden` | Only with `--perf-run` (Milestone 12, slice 0): the timed run draws at 1920 x 1080 with vsync off, whatever the game or the person set, in a window that is made hidden and never shown or focused, and shows no dialog. It reads no settings and changes none, and keeps a log file only with `--user-dir`. If the window does not come out at 1920 x 1080 the run stops with exit code 1. With `--capture-dir` it also keeps `loading.png`, the first picture of the loading screen drawn with the bar half full or more; a load that short of pictures leaves none. Keeping it takes over 100 ms, so do not time loading in the same run |
| `--ui-map <file>` | Where the menus' controls are, for real-input runs |
| `--capture-dir <folder>` | F12 saves the frame as the GPU drew it, `capture-<n>.ppm`. A screen capture cannot see a fullscreen window, which bypasses the desktop's compositor |
| `--no-dialogs` | An error that stops the game goes to the log and stderr only |
| `--interaction-proof` | Milestone 14's proof: plays the project in `interaction-proof\` beside the program at once, a room with a chair, a table, a drawer, a door and a light switch to use ("Using things"). The switch adds one key of its own, V, for the view through one's own eyes and back; without it the same project plays as any other. It takes no `--pack` or `--project`; `--headless` works with it. With `--hidden`, `--perf-run` and `--capture-dir` it saves one picture by itself, a second in. The keys are in `docs/evidence/m14-proof/README.md`. |

### What loading looked like

With `--perf-log` the log also says how the first scene's loading looked (Milestone 14, slice 6c). `startup_ms` stays the time to the game's own
first picture.

- `loading_first_picture_ms`, `loading_game_picture_ms`: the loading screen's first picture and the game's, since the program started.
- `loading_pictures`: pictures of the loading screen. `loading_longest_ms`: the longest any stood, `loading_over_100ms` and `loading_over_500ms`
  how many stood longer than that, the game's own first ten counted too, as they are the last that can stall.
- `loading_picture_ms`: every one of those times, in order.

The other lines, `frame_ms_mean` and the like, leave the loading screen out: they begin with the game's own first picture, and a scene a script
loads later is one long frame, as it was before the loading screen. So logs without `--perf-run` compare with older ones too.

The program's log, and logcat on a phone, has the same as a sentence ("First picture after ..."), and a line for every load, later ones too:
`Loaded main.scene in 1520 ms: 1234 assets in 45 steps, the longest 48 ms (reading); longest asset 21 ms, model a.glb; the run started in 6 ms`.
One that could not start says `Could not start main.scene, loaded in ...` instead, beside the reason.
`docs/evidence/m14-loading/tools/measure_pc.py` measures it. Headless runs and script tests load all at once and have none of this.

### What scripts cost

With `--perf-log` the player records what each script costs (Milestone 13; about 0.06 to 0.15 us a call on a Ryzen 7 5800X,
`docs/evidence/m13-profile`), and the log ends with it. The editor's perf log has the same lines, but for a timed run
(`--perf-run`) only with `--perf-scripts`. A game with no script has none. They are of the last run and scene that was played: Restart
and a scene a script loads start again, and the run waiting behind the start screen does not count until someone plays it.
So since Milestone 13 the script and frame times of the player's timed runs hold the cost of recording: compare them with older
logs only with that in mind.

- `script_costs_<name> <value>`: `scene`, `ticks`; the scripts' time a tick, `all_ms_a_tick`, and its parts `callbacks_`,
  `applying_` (what scripts changed, put into the scene), `loading_` and `rest_ms_a_tick`, what none of these explains, also as
  `rest_percent`; `outside_loading_ms` and `outside_on_stop_ms`, which are no part of the ticks; `heaviest_tick` with
  `heaviest_tick_budget_used` of `tick_budget`; `longest_tick` and `longest_tick_ms`; `memory_bytes` and `memory_limit_bytes`.
- `script_cost callback=tick percent=61.2 own_ms=... script=/Game/Scripts/Mover`: a line for each callback of a script, the
  costliest 20, by `own_ms`, which leaves out the applying and loading done inside it (`total_ms` has them); `percent` is of
  the scripts' time in the ticks. Then the longest call and its tick, `calls`, `failures`, `skipped`, `instructions`,
  `library_work`, bytes `allocated` and `freed`, all of the callback's own; `about=1` when the script uses coroutines, whose
  instructions are not exact; `reloads` and `since_tick` when a hot reload (in the editor) started its numbers again after that
  tick, so they are of the ticks since. The script's name comes last, as it may hold spaces.
- `script_instance_cost entity=12 own_ms=... script=...`: the same for the 20 costliest entities still there at the end, all
  their callbacks together, but `on_stop`, which has its own `on_stop_ms` when there was one.
- `script_costs_left_out` and `script_costs_instances_left_out`: how many more there were.

`docs/MCP.md`, "What scripts cost", says how to read the numbers.

## Script tests

`engine_player --test [<project folder>]` plays the project's script tests, `Tests/*.test`, without a window and says what
was not as expected: [SCRIPT_TESTS.md](SCRIPT_TESTS.md). It takes `--only <test file or name>` (repeatable) and
`--results <file.json>` and nothing else. The exit code is 0 when all passed, 1 when one failed, 2 when a test has a mistake in
it or could not be run. A pack has no tests and is refused.

## Headless

`engine_player --headless [<project folder or .pak>]` plays a game with no window, no renderer and no wall clock, for a
set number of fixed ticks (60 a second), with input from a text file, and writes the game's state as JSON (Milestone
10). It is how a script or an assistant plays a game and checks what happened. The same game, input and tick count give
the same JSON, byte for byte, on every run.

| | |
|---|---|
| `--headless [<game>]` | Headless. The game may follow it: a folder is read as `--project`, anything else as `--pack`. Without one, `--project`, `--pack` or `<exe name>.pak` as usual |
| `--scene <file>` | Play this scene of the game instead of its `start_scene` (a path relative to the project folder, as in `Game.project`) |
| `--ticks <n>` | How many ticks to play, 1 to 10,000,000; 600 (ten seconds) when not given |
| `--input <file>` | What is held and pressed on each tick (below). Without it nothing is |
| `--state <file.json>` | The state goes there instead of stdout |
| `--state-every <n>` | A state line every `n` ticks, and after the last; without it one line after the last tick |
| `--capture <file.png>` | Draws one tick's frame, 1024 x 576, and saves it as a PNG. The frame is drawn into a window that is created hidden and never shown or focused, and read back from the renderer's own offscreen target. Needs `materials\` beside the exe and OpenGL 4.1; the state is the same with or without it |
| `--capture-tick <n>` | The tick `--capture` draws; the last tick when not given |
| `--capture-size <width>x<height>` | Another size for `--capture`, such as `1280x720`, or `1640x720` for a phone's shape (Milestone 14) |
| `--capture-ui` | `--capture` also draws what the player draws over the game: its HUD and the list of what can be done (Milestone 14). Without it the picture is the scene alone, with the outline of what can be used |
| `--capture-touch` | Instead of `--capture-ui`: what a phone draws over the game, its stick, buttons and pause button, for a screen 360 dp high, and no outline: `--capture-touch --capture-size 1640x720` (Milestone 14) |
| `--user-dir <folder>` | A log there; without it a headless run writes nothing but its state and capture |

`--game-log`, `--perf-log`, `--perf-run`, `--ui-map` and `--capture-dir` need a window and are refused with
`--headless`; the headless switches are refused without it. A run plays one game: a second `--pack`, `--project` or
game after `--headless` is refused, not used in place of the first.

The run presses Play on the start screen, then each tick does what the window's loop does, in the same order: the
mouse's look and the actions, one fixed step of the game, the camera's view, the frame (which poses animations and
places effects, so it is made each tick even with nothing to draw). A won or lost game goes on to the end screen and the
ticks go on with nothing held, so a run always writes the lines it was asked for.

A window's frames are drawn between the last two ticks (render interpolation, Milestone 10: each moving entity, debris
and the camera at how far the clock is into the next tick; Milestone 11: skinned poses, ragdolls, horde agents and
particle emitters too, so an item attached to a joint, such as a weapon in a hand, and an emitter on a moving entity
follow the same blend; effects a tick fires, such as footstep dust, start where that tick placed them), so motion is smooth
at any refresh rate. A cut (a clip started with no crossfade, a jump in a clip's time, a horde agent that is new, changed
its clip or moved more than 2 m in a tick) is drawn where it lands, never smeared across. A headless frame
follows a whole tick and is drawn as that tick left it. Interpolation is only drawn: ticks, the state JSON and replays
are the same with it or without it.

Errors go to stderr, never to a dialog, and the exit code is 1; a run that went to the end exits with 0, whatever
happened in the game. The player is a Windows program, not a console one: from a console it writes to that console, and
redirected (CTest, a pipe, `> file`) it writes where it was sent. Git Bash and CTest wait for it to end; PowerShell
waits only when its output is piped or redirected, for example `.\engine_player.exe --headless ... | Out-Null` or
`Start-Process -Wait`. What libraries print as they start (Filament's banner with `--capture`) goes to stderr, so stdout
holds the state alone.

### The input file

One statement per line; `#` starts a comment to the end of the line, and blank lines are skipped. Ticks count from 1,
the first tick played, and statements go in tick order (of their first tick, so a range starting on tick 1 comes before
`tick 30`). A tick after `--ticks` is refused. A UTF-8 byte order mark (Notepad, PowerShell 5.1's `-Encoding utf8`) is
skipped.

```
tick 1-150: hold MoveForward        # held on ticks 1 to 150, both included
tick 1-60: look 2.5 0.35            # the mouse's movement on each of those ticks
tick 30: hold Sprint Fire           # held from tick 30 until released
tick 40: press Jump                 # held on tick 40 only
tick 95: release Sprint Fire        # not held from tick 95
tick 120: hold move_y -1.0          # the old form for the move axes, until released
tick 160: axis move_y 0.5 move_x 0  # the game's axes: half a stick forward, until their next statement
tick 170-180: axis look_x 0.25      # a range: 0.25 on those ticks, 0 after
tick 182: touch "Jump"              # the phone: JUMP tapped within the tick
tick 184-188: touch "Fire" Reload   # fingers on two buttons on those ticks
tick 190: stick move 0 0.5          # the touch stick half way forward, until the next stick statement
tick 196: stick move 0 0            # the thumb lifted
tick 197: tap 0.1 -0.2              # a tap on the open screen, a little right of its middle and below it
tick 198: interact "sit"            # a finger on the button of that line of what can be done
tick 200: interact leave            # and on the way out's
```

- `hold`, `press` and `release` take one or more of the game's actions (its `input_action` names, or without any the
  fixed `MoveForward`, `MoveBack`, `MoveLeft`, `MoveRight`, `Jump`, `Sprint`, `Fire`, `Reload`, `Interact`,
  `Shoulder`), as Lua's `engine.input` names them; the fixed names are always accepted. An action is pressed on the
  first tick it is held. `hold` takes a single tick (held until released) or a range; `press` and `release` take a
  single tick.
- `axis <name> <value>` (Milestone 10, slice 6) sets one or more of the game's axes (`move_x`, `move_y` and its
  `input_axis` names) to a value from -1000 to 1000 (a stick gives -1 to 1), as the game reads it after the dead zone,
  scale and inversion. A single tick lasts until the axis's next statement; a range ends after it. `move_x` and `move_y`
  move at that speed; `look_x` and `look_y` turn as a stick held there would, `1000` device units a second times the
  value.
- `hold move_x <v>` and `hold move_y <v>` are the form from before axes, and still mean what they did: `move_y` 0.5 or
  more is `MoveForward`, -0.5 or less `MoveBack`; `move_x` 0.5 or more is `MoveRight`, -0.5 or less `MoveLeft`; nearer
  0 is nothing. `release move_y` releases whichever of the two is held.
- `look <x> <y>` is the mouse's movement in device units, as `Game::look` takes it, without the player's sensitivity or
  invert Y. Two looks on the same tick add up.
- `touch "<action>"...` (Milestone 11) puts a finger on the touch buttons of those actions (the game's layout, "Touch
  controls" above; quotes optional): on a single tick a tap (pressed, not held), over a range held, pressed on its first
  tick. `stick move <x> <y>` puts the thumb on the touch stick at `x` (right) and `y` (forward), each -1 to 1: its axes
  through their dead zones, and sprinting at the rim forward, as on the phone. A single tick lasts until the next
  `stick` statement, a range ends after it; `stick move 0 0` lifts it. Both go through the game's input as the phone's
  touches do; on a tick the stick is down its axes are the stick's.
- `use "<key>" <action>` (Milestone 14, slice 2b) has the character that is played do something with an object, by the object's key
  (`INTERACT` in the scene) and the action's name in its object file: `tick 60: use "desk_drawer" open`. `as "<entity name>"` at
  the end has another character do it. It takes one tick. One that is refused (`in_use`, `no_room`...) goes to stderr, and the run
  goes on. A key no object has, an action it does not have or a name nobody has ends the run.
- `interact` (Milestone 14, slice 2d) presses `Interact` for one tick (a game with input lines of its own must have that action, and `InteractNext` for `interact next`), so the marked line of what can be done is done, and `interact next`
  presses `InteractNext`, which marks the next line: `tick 60: interact`. The same as `press Interact`, whatever key it is on. What
  the list has is in the state (`target`, `offers`, `way_out`) and in `expect actor target is chair`.
- `interact "<action>"` (slice 2e) is a finger on that line's own button on a phone, whatever is marked: the action's name, in quotes, of the thing that is the target, or `next_page` and `page_back` while something is read. `interact leave` is one on the way out's. Neither needs an input action.
- `tap <right> <up>` (slice 2e) is a tap on the screen, away from every button: right and up of the picture's middle, in halves of its height, so `tap 0 1` is the middle of the upper edge whatever the shape. In a picture 720 pixels high
  the pixel `x`, `y` is `(x - width / 2) / 360` and `(360 - y) / 360`. It takes one tick and is used only in a scene with things to use.
- `expect ...` says what must be true, with the checks of a script test ([SCRIPT_TESTS.md](SCRIPT_TESTS.md), "What can be expected"),
  also over a range of ticks and `within <n> ticks`: `tick 90: expect object "desk_drawer" drawer is open`. The first one that
  is not met ends the run after that tick, writes that tick's state, says what was expected and what there was
  (`input.txt: line 4: tick 90: expected object "desk_drawer" drawer is open; it was "closed"`), and the exit code is 1.
  Unlike in a script test, an error in a script does not fail the run by itself: `tick 1-600: expect no error` does.
- A mistake stops the run before it starts, with the file and its line: `input.txt: line 2: there is no action 'Fly':
  MoveForward, ...` (the game's names are listed).

### The state

One JSON object per line, LF-terminated, keys always in this order. Numbers are the shortest text that reads back as the
same value; nothing in it is a time of day, a path or a timing.

| Key | |
|---|---|
| `tick` | Ticks played by this run (a scene load does not restart it) |
| `run_ticks` | Ticks of the scene being played |
| `scene`, `screen`, `paused` | The scene, the screen (`playing` or `ended` in a headless run), and whether the run is paused (a physics error pauses it) |
| `game` | `null` for a scene without the built-in game; otherwise the HUD (`phase`, `score`, `targets_remaining`, `time_remaining`, `ammo`, `reserve`, `health`...), `grounded`, `game_ticks`, `counters`, `player` (`entity`, `position`, `velocity`, `eye`, `look`; a kinematic player's `velocity` and `grounded` are its character mover's, Milestone 11) and `standing_targets` |
| `entities` | Every named entity in scene order: `id`, `name`, `parent`, its own `position`, `rotation` (x y z w) and `scale`, and its `world` position |
| `scripts` | Each script instance: `entity`, `name`, `script`, `enabled`, and `properties`, each declared property with what `self` holds now (numbers, booleans, text, `[x,y,z]`, `[r,g,b,a]`, `{"entity":id}`, `{"asset":name}`) |
| `animators` | Every animator posed now, in scene order (Milestone 11): `entity`, `name`, `state` (its animation graph's state or the one it fades into; `""` while a clip played by a script or the game holds it; `null` without a graph), `clip` (with a graph, the heaviest clip of that state) and its `time`, `fading_from` (the clip fading out, `""` for none) and `fade` (1 when not fading), and `parameters`, the graph's by name (numbers for floats, booleans for bools and triggers; `{}` without a graph) |
| `interactions` | Only in a scene that has interactive objects (Milestone 14). `actors`, every character that has a character file, busy or not, and any other that does something or was last refused something: `entity`, `name`, `posture`, `body` and `hands` (each `null` or the `object`'s key, its `entity`, `action`, `step` (`approach`, `align`, `enter`, `loop`, `leave`), `ticks` in that step, `leaving`, and while something is read `page` and `pages`, the number shown and how many there are), `holding` (`left` and `right`, each `null` or the key of what is in that hand), their own `states`, and `refused` (`null`, or `why` and `text`). `objects`, all of them: `entity`, `name`, `key`, `states`, for a thing that can be carried `held_by` (`null` or the character's `entity`) and `lies_in` (`null` or the `key` of the object and its `place`), and `reserved`, what somebody is using: `what` (`point`, `state`, `part`), `name`, `actor`. What the player can do now: `target` (`null`, or its `entity` and `key`), `offers`, the list's lines (`entity`, whose line it is: the target's or that of a thing in the hand; `action`, `text`, `why_not`, `marked`), `way_out` (`null`, or its `text` and `marked`), and `suspended`, true while something switched choosing off. `remembered` (slice 3b): the names and texts `Interactions::remember()` would give now, of what differs from the scene as authored |
| `script_error_count`, `script_errors` | How many script errors since the start, and the newest 64 with `script`, `line`, `message`, `callback`, `entity` and `text` (as the log's `script_error=` line) |
| `issue_count`, `issues` | What the scene being played could not do (a ragdoll or clip that failed, a script's change that could not be made, a `load_scene` that could not load) and the limits it reached (the horde full, clip events dropped; once each, Milestone 12, fix F5): how many since the scene started, and the newest 64 |
| `content_problems` | What the last tick's frame could not use from the content, sorted: a missing mesh, texture or material, an animator or emitter that cannot be used, an animator's graph that cannot be read or names a clip its model lacks (listed for as long as the animator keeps that graph), no primary camera, an entity physics could not give a body (`Physics: <name>: <why>`, such as a hull Box3D cannot make, with Box3D's reason, or a model that cannot be used; the first 32 by name, then `Physics: <n> more entities have no body`; Milestone 12, fix F3), more particles alive than a frame draws (`Effects: more than 200000 particles...`; fix F5). The same text as stderr's `Content:` lines, but there each problem is said once while it lasts, and here every line has all that last for that tick |
| `physics_error` | The physics error that paused the run (empty when none) |

Strings are UTF-8; a byte that is not part of valid UTF-8 (from a script's text, for example) is written as U+FFFD.

## The package

**File > Package Project...** in the editor, or `engine_editor --package <project> <folder> [--textures astc|bc|none]`, writes:

| | |
|---|---|
| `<Game>.exe` | The player, renamed: it opens the pack named as itself |
| `<Game>.pak` | `Game.project`, the scenes and the assets they use, cooked (`Engine/Package/include/engine/package/cook.h`) |
| `materials\*.filamat` | The renderer's fourteen Filament materials |
| `vcruntime140.dll`, `vcruntime140_1.dll`, `msvcp140.dll`, `msvcp140_2.dll` | Visual Studio's C++ runtime: the DLLs of it the player imports, as its import table names them |
| `THIRD_PARTY_NOTICES.txt` | The licence of each library in the player, then the project's credits file (`credits` in `Game.project`) |
| `PACKAGE_MANIFEST.txt` | Each file Package Project wrote, with its size and SHA-256 |

**Compressed textures** (Milestone 14). A project with the line `textures compressed` in its `Game.project` is packed with textures
in the graphics chip's own formats, which take a quarter to a ninth of the graphics memory and no main memory: the player reads each
from the pack when it goes to the graphics card, and again when Android has taken the window away and given it back. A project
without the line packs as it always did. `engine_editor --package <project> <folder> --textures astc|bc|none` says whose chip:
`astc` for phones, which the APK build passes, `bc` for PCs, which it is without the switch, `none` to leave them as they are.

A pack is for one kind of chip. On the other the player does not start, or `--capture` ends with exit code 1: "This game was packaged for
phones: its textures are compressed as ASTC, which this graphics chip cannot draw. Package it again with --textures bc for a PC, or with
--textures none." A phone shows it on a dark screen under "The game could not start". A headless run draws nothing, so it plays either. A single texture that is damaged, or missing from the pack, is shown
white and named once in the log. While you edit and play in the editor nothing is compressed, so look at a game's package before you
give it away: fine grain and smooth slopes of colour lose the most.

| The picture is used as | Phone | PC |
|---|---|---|
| base colour, emissive | ASTC 6x6 | BC1, or BC3 where something is not opaque |
| normal | ASTC 5x5 | BC5 |
| occlusion, roughness, metal | ASTC 6x6 | BC1 |

An image's `.meta`, or a model's for the pictures inside it, can say otherwise: `texture.compress = high` (4x4 on a phone: nearer to the
original, and larger), `small` (8x8), `off` (packed as it is) or `auto`; `texture.compress_normals` with the same words for normal maps
alone, `high` for shiny metal and for things held close; `texture.max_size = 1024` makes a longer side that long. On a PC `high` and `small`
are `auto`. The pictures of object files' pages stay as they are drawn, since they are read. The same picture in ten models is packed once.
The first packing encodes with all processor threads, at less than normal priority, and takes minutes for hundreds of large textures; the results stay in the
project's `Saved/TextureCache`, so the next takes seconds. That folder can be deleted at any time and does not belong in Git.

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
drive it. It holds the headless runner too (`headless.h`: the input file, the tick loop and the state JSON), which
`headless_tests` run in-process; `engine.player.headless_command_line` runs the program itself, `--capture` included.
`script_test.h` reads and plays the script tests with it. `engine_play_frontend` is the HUD, the game's input and the UI map, on ImGui and GLFW, which the editor's Play
uses too, so both show the same HUD and read the mouse the same way. `engine_player` is the program. Both run the game
on `runtime::PlaySession`. The player finds its materials and its pack beside itself; no path from the build is
compiled into it, and it does not link the packager.

`player_kit` puts what Package Project takes beside the editor, in the build's `bin` folder: the player and its
`materials`, `msvc-runtime\` (Visual Studio's runtime DLLs from the Redist folder matching the compiler, as CMake's
`InstallRequiredSystemLibraries` finds it; in a folder of their own, so the build's programs keep using the system's) and
`THIRD_PARTY_NOTICES.txt`, which `Engine/Player/ThirdPartyNotices.cmake` writes from the libraries' own licence files
and the commits they are pinned at. The libraries it lists are those the Release player's link map showed.
