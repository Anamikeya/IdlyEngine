# The MCP bridge

An MCP client such as Claude Code can read and change the scene in a running editor (Milestone 10, plan section 2.3).
Two programs take part:

```text
Claude Code --stdio--> engine_mcp.exe --named pipe--> engine_editor.exe (--mcp, or Edit > Allow MCP Control)
                       handshake, tool list,          the pipe on its own thread; calls queued and run
                       forwards each call             on the main thread between frames
```

- `engine_mcp.exe` is the MCP server the client starts. It speaks MCP's stdio transport (JSON-RPC 2.0, one message a
  line), answers `initialize`, `ping`, `tools/list` and the tool `guide` itself, and forwards every other `tools/call` to the editor. Only
  protocol goes to its stdout; what it says goes to stderr.
- The editor runs the tools, on its main thread between frames, so a call never races the UI. You keep your own editor
  window; the client works in the same scene you see.

Every tool runs: slice 2 of Milestone 10 added the read tools, slice 3 the changes, Play and the view.

## Turn it on in the editor

MCP control is off by default: with it off the editor opens no pipe and writes no file. Turn it on for one session:

- start the editor with `engine_editor --mcp --project <folder>` (it opens the project's start scene from
  `Game.project`, with nothing in Undo History; add `--scene <folder>/Scenes/<file>` for another scene, and a project
  with no `Game.project` gets a starter cube), or
- choose **Edit > Allow MCP Control** in a running editor (choose it again to turn it off).

It is never remembered. While a client is attached, **MCP connected** shows at the right of the main menu bar, and the
Message Log says when a client connects and leaves.

## Add it to Claude Code

The relay is `engine_mcp.exe` beside the editor, in the build's `bin` folder (for example
`D:\AI\GameEngine-Integration\build-m8-windows-msvc-release\bin\engine_mcp.exe`).

From a command line in the game's project folder:

```powershell
claude mcp add gameengine -- D:\AI\GameEngine-Integration\build-m8-windows-msvc-release\bin\engine_mcp.exe --project .
```

Add `--scope project` to write it into the project's `.mcp.json` instead, to share it with everyone who opens the
project. That file looks like this:

```json
{
  "mcpServers": {
    "gameengine": {
      "type": "stdio",
      "command": "D:/AI/GameEngine-Integration/build-m8-windows-msvc-release/bin/engine_mcp.exe",
      "args": ["--project", "."]
    }
  }
}
```

Claude Code starts MCP servers in the folder it was started in, so `--project .` is that folder. Then start the editor
with MCP control on, and ask Claude to call `editor_status`.

### engine_mcp switches

| Switch | |
|---|---|
| `--project <folder>` | Use the editor that has this project open (any spelling of the same folder). Without it, the only editor that allows MCP control; with several, the relay names them and asks for `--project` |
| `--discovery-dir <folder>` | Where to look for editors; `%LOCALAPPDATA%\GameEngine\mcp` by default. Tests use their own |
| `--call-timeout <seconds>` | How long to wait for the editor's answer to one call (default 120) |
| `--version` | Writes the version to stderr and ends |

The relay finds the editor when the first tool is called, not at start, so it can be started before the editor. If the
editor quits, the next call finds whichever editor is running then.

## In a new project

A project made from any template (**File > Project Browser...**, Milestone 14) has all an assistant needs to start, from
`Templates/Starter`, one place for all templates:

| File | |
|---|---|
| `AGENTS.md` | A short guide: the files, how to test, play and check the game without a window, the tools below, a script as it should be, the mistakes agents make most. Its commands have the full paths of this engine's programs, so they can be run as they stand |
| `CLAUDE.md` | For Claude Code: takes in `AGENTS.md` and says nothing of its own |
| `EngineApi/engine.lua`, `.luarc.json` | Every function a script can call, for the assistant and the Lua editor (`docs/SCRIPTING.md`, "Types in your editor") |
| `.mcp.json` | Starts the relay beside the editor that made the project |

They are the project's to change. A file that a template has itself is kept, and nothing is added to projects that are there
already: copy the files in by hand if you want them. No packed game holds them. When the engine moves, change its paths in `AGENTS.md` and `.mcp.json`.

## Try it with the Third Person template

The Third Person template (Milestone 10) carries a `.mcp.json` like the one above, with `"command": "engine_mcp.exe"`; the
other templates' projects get the same one. A project made from it in the editor (**File > Project Browser...**, or `create_project_from_template` given the relay's
path) gets the full path of the `engine_mcp.exe` beside that editor in its copy, with forward slashes, so Claude Code
started in the new project's folder finds the relay wherever the project was made. A copy made by hand keeps
`engine_mcp.exe`: put the editor's `bin` folder on `PATH`, or write the full path into `command`.

1. Make a project from Third Person and open it in the editor; choose **Edit > Allow MCP Control**.
2. Start Claude Code in the project's folder, approve the `gameengine` server, and ask it to call `editor_status`.
3. Ask it to extend the level, for example "add a platform 1.5 m high after the slope down with a ramp up to it, then
   play to the goal with `game_input` and show me a capture". The project's `README.md` has more, and what is where in
   the level.

Each change to the scene is an undo step named `MCP: ...`; saving, and writing a script, are not. After saving, `tests_run` plays the project's own tests (`Tests/level.test`) and
says what a change broke. The project's `Tests/walk_to_goal.txt` is a recorded walk to the goal for
`engine_player --headless` (`docs/PLAYER.md`): rerun it after a change to see that the goal is still reached
(`"phase":"won"` in the last state line). `--input` is a path from the current folder, not from the project, so run it
from the project folder (`engine_player.exe --headless . --input Tests/walk_to_goal.txt --ticks 900`, the project's
`README.md`) or give the file's full path.

## How it finds the editor

Each editor that allows MCP control has:

- a named pipe `\\.\pipe\GameEngine.Editor.<pid>`, and
- a discovery file `%LOCALAPPDATA%\GameEngine\mcp\<pid>.json`, such as
  `{"version":1,"pid":1234,"pipe":"\\\\.\\pipe\\GameEngine.Editor.1234","project":"D:/Games/Arena","scene":"arena.scene"}`.
  It follows the open project and scene, and is removed when MCP control is turned off or the editor closes. The project
  is always an absolute path, even when the editor was started with a relative `--project`, so a relay started in
  another folder still matches it. A rewrite that fails (another program holding the file) is tried again next frame.
  Files left by an editor that crashed are skipped, and removed by the next editor that turns MCP control on.

The relay believes a file only if its pipe is that pid's, and checks that the process serving the pipe is that pid.

## The tools

Arguments are checked against each tool's input schema before anything runs (unknown arguments, wrong types and values
out of range are refused with the argument's name). A tool that fails returns a result with `isError: true` and a
sentence saying why; an unknown tool or a broken message is a JSON-RPC error.

| Group | Tool | What it does |
|---|---|---|
| Guide | `guide` | How to build something with the engine: a short answer with an example, for a topic or a word (`about`: "triggers", "door"), a Lua function ("engine.raycast", with its signature) or a tool ("entity_set"). With nothing asked it lists the topics. Works without an editor, and while a script is stopped ("The guide", below) |
| Editor | `editor_status` | The project, the scene and its file, unsaved changes, play state and tick, entity count, selection (and `selected_instances`, when some instances of a set are selected by themselves: the set's id, how many, and the first 100 indices), the latest undo steps, whether the user is busy, and `memory`, in bytes: `decoded_assets` in main memory, and from an editor that draws `gpu` with its parts (`gpu_textures`, `gpu_meshes`, `gpu_targets`, `gpu_other`), the ten `largest` assets on the GPU and the `texture_formats` the graphics card takes |
| | `log_read` | The Message Log from a `cursor` (each line has a sequence number; pass back the `cursor` returned), at most `limit` lines; lines that dropped out of the log are counted as `dropped`. Also the script errors since Play began, with their text. Limits reached with no error are `warning` lines, each once: the oldest undo step dropped (Undo History keeps 128 scene changes, and 128 each of material, effect and clip event edits; said once per kind), and in Play `Game: ...` for the horde full, clip events dropped and slow motion (Milestone 12, fix F5) |
| | `commands_list` | The editor's commands: id, label, category, shortcut, whether each can run now, toggles that are on, and whether `command_run` takes it (`"allowed"` or `"refused: <why>"`); `filter` by text |
| | `command_run` | Runs a command by `id` as its menu item would, as one undo step `MCP: <label>`. In Play, what it changes in the scene is the running game's, but what it changes in files stays, and the result says so. Refused: every `File.*` command (quitting, dialogs, unsaved-changes prompts: `scene_open` and `scene_save` do files), `Debug.*` (the user's debugger: `debug_breakpoints` and `debug_continue` are a client's), `Play.*` (the play tools do it without taking the mouse), commands whose label ends in "...", the keymap and layout (`Window.KeyboardShortcuts`, `Window.SaveLayout`, `Window.ResetLayout`), the clipboard and typing (`Edit.Copy`, `Edit.Paste`, `Edit.Rename`, `Asset.Rename`), commands that move the keyboard to a field or panel (`Outliner.NewFolder`, `Assets.ToggleDrawer`, `Assets.EditAsset`, `Asset.Edit`), the user's favorites (`Asset.ToggleFavorite`), `Edit.Undo`/`Edit.Redo` (the `undo`/`redo` tools), `Edit.AllowMcp`, `Script.Save`, `Script.OpenExternal`, `Assets.FixUpRedirectors`, the palette, console, help and the camera's held keys. While a script is stopped, only commands that look or select run (the view, the gizmo, snapping, the panels, `Bookmark.Go...`); `commands_list` says so of each |
| Scene | `scene_entities` | The shown scene's entities in scene order, 200 at most a page from `cursor`: id, name, parent, components; `filter` by name, `component` by kind |
| | `entity_get` | One entity by `id` or unique `name`: parent, children, world position, and each component as the Inspector's text (`COMPONENT Mesh Renderer`, then one `property value` a line; behaviors as `BEHAVIOR <type>`, scripts as `SCRIPT <ref>` with the scene file's value syntax). An instance set's entry also has its `count`, `instance_revision` and `bounds` (the box in the world round everything it places; `null` when empty) |
| | `entity_create` | A new entity `name`, under `parent`, at `position`, with a built-in `mesh` (`cube` by default, or `sphere`, `plane`, `none`) and `components` as text (each Collider text adds a collider, in order); selected. Every text is checked before the entity is made. One step `MCP: Create <name>`. With `object` (an `.object` file) it places an interactive object instead, standing at `position` in the world: the entity with its component and a free key, and a child for each `part` line with the model and collider the line names. The answer has the `key`, the `parts` with their ids, and `problems`. One step `MCP: Place <name>` |
| | `entity_set` | One entity's `name`, `position`, `rotation` (Euler degrees) and `scale`, a `component` as text (below), or `remove` a component (`index` says which collider or behavior). All of it is checked first and applied as one batch. For an interactive object the answer has `problems`, what is now wrong with it, and `problems_elsewhere`, with those whose links name the key it had or has. Another `object` file takes away the states and links it does not have. One step `MCP: Edit <name>` |
| | `instances_get` | The placements of `id`'s instance set, 200 (at most 1,000 with `limit`) a page from `cursor`: `index`, `position`, `rotation` (a quaternion x, y, z, w) and `scale`, relative to the entity; with the set's `total` and `instance_revision` (below) |
| | `instances_set` | Changes placements of `id`'s instance set: `set` some by `index` (what is not given of one stays), `remove` some by index, `add` some at the end (`rotation` is a quaternion or three Euler degrees). `set` and `remove` need the `instance_revision` the indices were read with. All of it or nothing; the result has the new `count`, `instance_revision` and `first_added`. One step `MCP: Edit Instances of <name>` |
| | `entity_delete` | Entities `ids` and their children. One step `MCP: Delete <name>` or `MCP: Delete <n> Entities` |
| | `entity_reparent` | Moves `id` under `parent` (0: the root), keeping its place in the world. One step `MCP: Move <name> under <parent>` |
| | `select` | Selects `ids` (the first is the primary one; `[]` clears). Not an undo step |
| | `undo`, `redo` | The editor's own Undo and Redo, whoever made the step: `{"undone": "<step>"}` |
| | `scene_open` | Opens a `scene` of the project (`"Scenes/level.scene"`). Over unsaved changes it needs `confirm: true`; the open is one step `MCP: Open <scene>`, so Undo brings the old scene back, and with it the old scene's file: a save after the Undo writes the old file, not the one opened |
| | `scene_save` | Saves the open scene to its file, or to `scene`. Overwriting a file that is not the open scene's needs `confirm: true`. Writing a file is not an undo step |
| Assets | `assets_list` | The project's assets, a page at a time: id, path (relative to `Assets/`), type; `type` and `filter` |
| | `asset_info` | One asset by path or 16-digit hex id: type, size, import state, the scene's entities that use it; a material's values as its file holds them; a script's properties, defaults and callbacks; a graph's states, parameters and transitions (`graph`, as `script_check` gives them), or why it does not read (`graph_error`); what an object file holds (`object`, or `object_error`); a model's box in metres and its clips with their length (`model`) |
| | `asset_assign` | Gives `entity` the `asset`: a model or texture to its mesh, a material (to one part with `slot`), an effect to an emitter, a script, an animation graph to its Animator (which it must have), an object file, which makes it an interactive object with a free key. One step `MCP: Assign <file> to <name>` |
| | `material_create` | A new `materials/<name>.material` (never over an existing one), with `text` values over the defaults |
| | `material_set` | Changes a material's values: `text` lines `key value` as the file holds them; only those named change. Saved, and one step `MCP: Edit Material <name>`: Undo writes the old values back. Refused in Play: a file would outlive Stop |
| Scripts | `script_read` | The text of a script, an animation graph (`.animgraph`), an object file (`.object`) or a script test (`Tests/<name>.test`), as its file holds it |
| | `script_check` | Compiles `text` as the script would be, without saving: `{"ok":false,"error":...,"line":n}` or its declared properties and callbacks. A script not made yet is named by the path `script_write` will give it (`"Scripts/Door.lua"`), so a new script can be checked first; the result then says `"new": true`. A graph's text is read as it would be saved: `{"ok":false,"kind":"animgraph","error":...,"line":n}`, or `"ok":true` with its `start`, `states` (name, kind, clips, loop), `parameters` (name, type, `from`), `transitions` (each as its line) and `clips`. With `model` (a model's path or id) it also gives `missing_clips`: each state whose clip the model lacks, which would hold the rest pose. A script's result has `findings` too (below). An object file is read in the same way (`"kind":"object"`): its `states`, `parts`, `points`, `places` and `actions`, each with what it `does` in a sentence; with `model` the clips its actions name that the model lacks. A script test (`Tests/<name>.test`) gives its `tests` and `mistakes`, each with its line; it is not played |
| | `scripts_check` | Checks every Lua script of the project as saved, for errors and `findings` (below). The counts `checked`, `clean`, `errors` (scripts that would not run), `warnings` and `hints` are of the whole project; `scripts` lists those with something to say, errors first, then by path, each with `path`, `id`, `ok`, `error` and `line` if it has one, and `findings`; at most `limit` findings in all (200), and `scripts_left_out` says how many scripts are not listed |
| | `script_write` | Checks `text`, then saves it; in Play the running scripts reload it. A new `Scripts/<name>.lua` is created; overwriting an existing script needs `confirm: true`, and the result holds its `previous_text`. Text that does not compile is not saved; text with `findings` (below) is. Not an undo step. A graph is written the same way, comments kept: a new one is created by its extension (`"Animation/Hero.animgraph"`, any folders), text that does not read is not saved, and the animators using it start it again from the next frame, in Play too. So is an object file (`"objects/cupboard.object"`): the running game goes by it from its next tick, the answer has the `problems` of the objects in the open scene that use it, and changing one that is there **is** an undo step, `MCP: Edit Object <file>`. A script test is a file of the project, `Tests/<name>.test`, for `tests_run` |
| Play | `game_state` | In Play, the running game's state as the headless runner writes it (`docs/PLAYER.md`, "Headless"), with its `animators` (each graph's state, clip and parameters) and with `content_problems` from the last frame the editor drew (an animator that cannot play, an animator's graph that cannot be read or names a clip its model lacks); while editing, `{"play_state":"editing"}` |
| | `interactions_list` | The scene's interactive objects, while editing and in Play: `key`, `states`, `points` and `places` in the world, and for each action whether a character `can` do it now, else the `reason` and `why`; `problems`: what is wrong with it. `object` for one, `near` a point with a `radius` for those there, `actor` for another character than the played one; a page of `limit` (20) from `cursor`. `actors` has everybody's posture, what they do and what is in their hands |
| | `interaction_use` | In Play: a character does an `action` of an `object`, at most 10 m away, and ticks run until it is over. `outcome`: `done`, `stays` (sitting, reading: `leave: true` gets them out, and breaks off what is still being done), `failed` with `why`, `running` when `ticks` (1500) were not enough, or `stopped` at a breakpoint. `steps` with their ticks, and the states that `changed`. What cannot be begun is an error that says why |
| | `interaction_set` | In Play: gives an object's `state` a `value`, and what is linked to it follows. The parts move there in the next ticks, or are there `at_once` |
| | `interaction_preview` | While editing: an action played on a copy of the scene, as a picture and in numbers. See "Fitting an object to the body" below |
| | `script_profile` | What each script of the run costs, the costliest first, while it runs and after Stop until the next Play: `by` `script` (default; each row also names its costliest callback and entity), `callback` or `instance`; `sort` by `time` (default), `instructions` or `allocations`; only the last `ticks` (1 to 300, by script only), one `script`, at most `limit` rows (20). See "What scripts cost" below |
| | `tests_run` | Runs the project's script tests ([SCRIPT_TESTS.md](SCRIPT_TESTS.md)): all, or `only` the files (`"Tests/goal.test"`) and tests named. Counts `passed`, `failed` and `errors` (a mistake in a test, or one that could not run), then each test with its `problems`: line, tick, what was expected and what there was. Each plays the files **as saved**, in a game of its own: the open scene, Undo History, Play and a stopped script are left as they are. An unsaved scene or script is therefore not tested, and `unsaved` names it. The editor stands still meanwhile, so a call begins no further test after two seconds: `next_cursor` goes on; a test that takes over ten seconds is given up |
| | `play` | Starts Play and the game, as the Play button does but without taking the mouse; resumes when paused |
| | `stop`, `pause` | Stop (the editor scene is as it was) and Pause |
| | `step` | Runs `ticks` fixed ticks (1/60 s each) of the game, then leaves it paused. A script that stops (`EDITOR_GUIDE.md`, "Stopping in a script") ends the ticks there: `stopped_at` and `stopped` say where and why, in the answers of `play` and `game_input` too, `ticks` counts those that ended, and the last tick of `runtime_ticks` is then unfinished. Until it goes on, every tool that would change something is refused with that place; reading, `script_check`, `stop`, saving a script and the Debugger tools work |
| | `game_input` | `hold` actions for `ticks` ticks, `press` actions on the first, `axes` (an object of the game's axis names and values from -1000 to 1000, a stick giving -1 to 1) for all of them, and `look` (mouse x and y, `look_sensitivity` radians a unit) on the first; then lets go. The ticks run at once, between two frames; a game that was playing carries on, a paused one stays paused. The actions and axes are the game's own (`input_action` and `input_axis` in `Game.project`, `docs/PLAYER.md`); without any, `MoveForward`, `MoveBack`, `MoveLeft`, `MoveRight`, `Jump`, `Sprint`, `Fire`, `Reload`, `Interact`, `Shoulder` and the axes `move_x`, `move_y`, `look_x`, `look_y`. The fixed action names are always accepted. A `look_x` or `look_y` axis turns as a stick held there, `1000` units a second times its value. A scene with scripts and no built-in game takes it too |
| Debugger | `debug_breakpoints` | Your breakpoints of one `script`, in place of those you set for it before: each a `line`, with a `condition` if it has one; `[]` takes them away, with no `script` everywhere. `break_on_error` also stops at script errors nothing catches. The answer says for each where it `stops_at`, or `why` it cannot, and how often it was reached. With no arguments it lists them all. See "Debugging a script" below |
| | `debug_state` | Whether a script is stopped: `stopped` (reason, script, line, entity, callback, an error's message), the `stack` (100 functions a page from `cursor`) and the values of the function that stopped |
| | `debug_variables` | What is in the value at `path`, `limit` (100) a page from `cursor`; without a path what the function `frame` sees |
| | `debug_continue` | `how`: `into`, `over` and `out` answer with the new place, or that the tick finished, in the same call; `continue` goes on; `break` stops a running game at the next script line |
| View | `viewport_capture` | The viewport as the last frame drew it: an MCP image (`type: "image"`, base64 PNG) at most `width` (at most 1024) pixels wide, and its size as text. Drawn again from the viewport's own target, so it works when the window is covered or hidden. With `ui: true` what is drawn over the scene too: in Play the HUD, hints and pages (a paused game shows its pause menu, so capture while it plays), while editing the grid's labels and the marks of objects |
| | `camera_focus` | Frames `ids` in the editor's view, as Focus Selected does; the selection is left as it was |

### What the script checker finds

`script_check`, `script_write` and `scripts_check` give the script checker's `findings` (Milestone 13): misspelled names of
the engine, wrong arguments, scripts, assets, scenes, actions and axes the project does not have. `docs/SCRIPTING.md`, "What the
checker finds", has every code and what the checker does not see.

```json
{"ok":true,"properties":[],"callbacks":["tick"],
 "findings":[{"line":3,"column":9,"code":"undefined-field","severity":"warning",
              "message":"engine has no 'gmae'; did you mean 'game'?","suggestion":"game"}]}
```

- They are advice. `ok` says what it said before, whether the script would run, and nothing is refused for a finding. A `hint` is less sure than a `warning`.
- `line` and `column` count from 1, the column in bytes. `suggestion` is what to write instead, or empty.
- At most 100 a script; `findings_left_out` says how many more there are.
- `not_analysed` says why the checker did not look (text that is no Lua, over 256 KB, or nested very deeply). Then an empty list means nothing.

### Component text

`entity_set`'s `component` and `entity_create`'s `components` take what `entity_get` gives, so a client can read a
component, change a line and send it back. Several blocks may follow one another:

```text
COMPONENT Light            the Inspector's name: Transform, Mesh Renderer, Camera, Light, Rigid Body, Collider,
type choice 1              Environment, Particle Emitter, Animator, Attach To Bone, Ragdoll, Ragdoll Bone,
                           Instance Set, Interactive Object
intensity number 1500      <property> <kind> <value>; kinds: bool, number, vector, rotation, choice, asset, bits, text
BEHAVIOR pickup            a behavior by type (added if the entity has none of it); <key> <number> lines
ammo 25
SCRIPT d92d56840e9e75b3 "Scripts/Gate.lua"     the script (assigned if it differs); <property> <value> lines
speed n 3                                       n 1.5 | b 1 | t "text" | v x y z | c r g b a | e <id> | a <asset>
open_offset v 0 4 0
```

Only the properties named change; a component the entity lacks is added. Every line must mean something: an unknown
component or property, a value of the wrong kind (`intensity vector 1 2 3`) or out of the Inspector's range, a behavior
type or key the game's rules do not read (`gameplay::behavior_templates`, which the Inspector's Add Behavior lists), a
script property the script does not declare or of another kind, and a line before any header are refused with what is
wrong, and nothing changes. A behavior key or script property the entity already holds passes unchanged, so
`entity_get`'s text always reads back. A script value equal to the script's default is not kept: the entity follows the
default. A collider is the first one unless `index` says another (the count adds one; a second Collider block in the
same text is the next collider); in `entity_create` each Collider block adds one. A behavior is matched by its type
(an entity has each type once). Ragdoll Bone blocks follow their Ragdoll, one for each bone in order. An Animator's
`graph` is its animation graph (Milestone 11): `graph asset <decimal id> <path>` as `entity_get` writes it, or
`graph asset 0 ` for none.

An interactive object's component has lines of its own:

```text
COMPONENT Interactive Object
object cfd36c060f7efde9 "objects/lamp.object"   the file, by its id; asset_assign takes a path
key "hall_lamp"                                 its name in the scene; a component added without one gets a free one
state shade tilted                              a state it starts with otherwise than the file says
link light "switch" light                       its state follows a state of the object with that key
```

A state or link is changed by its name; `state shade -` and `link light -` take one away. The file has to declare the state and its value.

### Instance sets

An instance set (Milestone 12) places its entity's mesh many times without an entity each. `COMPONENT Instance Set` in
`entity_create` or `entity_set` makes an empty one on an entity with a mesh, and changes its own two fields, `collide`
(`choice` 0 none, 1 box, 2 hull, 3 mesh) and `cast_shadows`; its placements are read and changed with `instances_get` and
`instances_set`, at most 65,536 a set and 200,000 a scene. A placement so far out, or so large, that its numbers in the world
would overflow is refused, "Instance 3: World transform overflow", as is moving or scaling the set, or what is above it, so
that one would.

A placement has no ID, only its index, and removing one moves the later ones down. So each set has an
`instance_revision`: while it stays the same, every index means the placement it did. Adding and changing placements keep
it, and so do the redo of an addition and the undo of a removal that emptied the set: no index that was in use under it
means another placement then. A removal gives a new one, and so do the undo of an addition, any other undo of a removal, the
redo of a removal, and other placements put in the set's place. So the same revision says that indices hold, not that nothing
changed: read the placements again after an undo or redo. `instances_set` refuses a call whose revision is not the set's,
with nothing changed: read the set again. In one call every index is as it was read, so
`"set"` index 9 and `"remove"` index 2 name what `instances_get` showed there. A revision counts only in the editor that gave
it, while it runs, and the running game's set has another than the edited scene's. It is not in the scene file.

The mesh is drawn at each placement, not at the entity: a set with no placements shows nothing. Each placement collides by
`collide`: the model's box, its convex hull or its triangles. The set must stand still for that: no Rigid Body that moves on it or above it.

### What scripts cost

The editor records what scripts cost in every Play and Simulate (Milestone 13), so `script_profile` can be asked at any
moment, and after Stop, about what already happened. **Window > Script Performance** shows a person the same numbers. One call finds a slow script: the first row is the costliest, with
`costliest_callback` and `costliest_instance` (entity and name) in it.

```text
run            number (each Play and Restart is one), scene ("" when not saved in the project), state playing, paused
               or stopped; scenes_before when a script loaded another scene: the numbers are the last scene's only
tick           the time of the ticks and its parts, each as ms, ms_a_tick and share_percent: callbacks, applying (what
               scripts changed, put into the scene), loading (scripts a spawn needed first) and unexplained_rest; the
               longest tick, and the heaviest: the budget it used of the 20 million instructions a tick may run
rows           each with "repeats" (calls, failures, skipped, instructions, library work: the same whenever the run is)
               and "measured" (time and bytes, which are not)
left_out       rows past the limit; by instance also those that are gone
outside_the_ticks   loading at the start and for hot reloads, and on_stop with all it did
memory         of all scripts together, against its limit
```

- **`own` and `total`.** A script that spawns applies what waits and may load another script inside its own call. That is in
  its `total_ms` but not in its `own_ms`; applying and loading have their own parts of `tick`. So the `own_ms` of the
  callbacks and the parts add up to the ticks' time, and nothing is counted twice. Rows are sorted and shares made by own cost.
- **Instructions are not time.** A raycast, `engine.find` or a spawn takes time and hardly any instructions; compare
  instructions to see whether a change made a script do less, and time to see whether it matters. `library_work` is what the
  C library's work counts as in the budget (`docs/SCRIPTING.md`, "The sandbox").
- **`budget_used` is not the sum of the rows.** The budget counts in thousands, and with long strings as table keys it can
  be far lower (`docs/architecture/010-scripting.md`).
- **`calls_that_freed_memory`:** Lua clears memory in whichever call comes when it is due, so a `longest_ms` may be that.
- **A script that calls another's function** through `Entity.script` pays for it itself.
- **`on_stop`** is no part of the ticks: by callback it comes last, marked `outside_the_ticks`, without a share. An entity's
  row has its part beside its cost, not in it, as `on_stop_ms`, so Stop changes neither the numbers nor the order. An entity its own
  `on_stop` destroys is still listed.
- **A script saved while it runs** starts its row again (`hot_reloads`, `since_tick`), and its share is of the ticks since.
- **`about`:** the script uses coroutines, whose instructions are counted in steps of 1,000, so they are under `measured`.
- An entity that is gone is counted in its script's `removed_instances`; past 10,000 living at once, new ones share one sum
  (`left_out`, `instances_past_10000`; `on_stop` is in that one).
- `{"recorded": false}` with a `note`: nothing was played, no entity has a script, or the editor was started for a timed run
  (`--perf-run`) without `--perf-scripts`.

### Fitting an object to the body

`interaction_preview` plays an action of the scene as it is edited: the character walks there, does it and comes back out of it. Nothing in the scene changes. Scripts do not run in it.

- **When.** `tick` counts 60 to a second from the beginning, and `phases` says from which tick to which it does what. Without `tick` it is the moment that matters: where one stays seated, or where the hand touches.
- **The picture** is taken from the character's `side`, or `other_side`, `front`, `back`, `above`, or from the `editor`'s camera. A view with a wall in it is not taken, and `above` stays below a ceiling, with a wider lens; walls and ceilings count if they have a collider. `picture_from` says where it was taken from.
- **`now`** has the numbers of that moment, in centimetres: `hands_on_grips` with `palm_to_grip_cm` and `reach_left_cm` (what the arm could still stretch), `feet` over the floor (less than 0: in it), `hips` over the seat, and `body_goes_into`,
  the limbs that are in something and how deep.
- **`worst`** has the same over the whole action, each with its `tick`, and **`to_mend`** says in words what is out of the ordinary: an action that is broken off on its way, no palm on a grip at the touch that moves the thing, a palm more than 2 cm off, an arm quite straight, a foot 3 cm in or over the floor, hips 4 cm over or 6 cm in the seat, a limb
  more than 1 cm in something. An empty list means none of these. It does not mean that it looks right: look at the picture too.
- **What is not measured.** Head and hands. The body of clothes: limbs are taken a little thinner than the mannequin's. And things without a collider on them or above them: a drawn table with none is not noticed.
- A character without a character file (the lines `arm` and `leg`; the guide's topic `reaching` has one for the Mannequin) has no numbers, only the picture. An editor without a window has no picture, only the numbers.

One round goes: `script_write` the object file, `interaction_preview`, change the point that `to_mend` names, and again. Then `play` and `interaction_use`.

### Debugging a script

A client can stop the game between two lines of a script and read its values (Milestone 13). What stopping means for the editor
is in `docs/EDITOR_GUIDE.md`, "Stopping in a script".

```text
debug_breakpoints {"script":"Scripts/Gate.lua","breakpoints":[{"line":12,"condition":"self.open == false"}]}
play              then debug_state until it has "stopped"; or step, which answers with the stop itself
debug_variables   {"path":"self"}
debug_continue    {"how":"over"}      the answer has the next line, the stack and the values
stop
```

- **Breakpoints have an owner.** A client sets and removes only its own; the user's are listed as `users_breakpoints`, and a client cannot take
  them away. The user sees a client's in the Script Debugger panel, in blue, and can remove them there. Both stop the same run, and either may go on: `breakpoint_of` in `stopped` says whose it was (`"you"`, `"the user"`):
  on a line both have, whose has no condition or one that held. For a script error or a `break`, `asked_by` says who wanted it. All a client set, `break_on_error` and a `break`
  not come to yet too, stays when it leaves and comes back, and goes when MCP control is turned off or another project is opened. Nothing is written to a file.
- **`stops_at`** is the line it will stop at: a line without code goes to the next that has some. It is `null`, with `why`, for a line that
  only runs while the script loads, or with no code from it on. `running_text_older`: the script was saved while stopped, and lines are still those of the text that runs.
- **A condition** compares one value with a constant (`self.hp < 10`, `self.target.name == "Door"`). It runs no code. `failed` counts the times it could not
  be compared, which do not stop; `problem` is the last reason. The counts are of the line, whoever set it. `reached` and `stopped` run since the line first got a breakpoint, for as long as it has one;
  `failed` and `problem` start anew when anyone changes the script's breakpoints, at Play, and when scripts are reloaded.
- **Where nothing stops:** in a coroutine (an error inside one is shown at the line that resumed it), while a script loads, and in `on_stop`.
- **Values are only read.** Each has a `name`, a `path` to ask for it with, a `type` and a `text`; `opens` when there is something in it. `unknown` marks a name no
  variable and no global has.
- **Any byte.** In a `name` or `path`, a byte that is not UTF-8 is written as Lua does, `\255`, and the path works as given. A text with such bytes has them
  written so too, with each backslash doubled, and the object's `escaped` names it (`["text"]`). `stopped_at`, refusals and the Message Log write them as in a name. `cut` names texts of which only the first 4,096 bytes are here.
- **`debug_continue`** answers `went`: `stopped`, `tick finished` (the game is then paused; `into`, `over` and `out` run the next tick to its first script line) or `goes on`. `break` answers `asked`.
- The Message Log has a line for every breakpoint change, step and stop, with an error's message, and says of each when it was a client that asked.

## Safety

- **Only you, only this machine.** The pipe's access list lets in only the Windows user who started the editor, and it
  refuses clients on other machines (`PIPE_REJECT_REMOTE_CLIENTS`). Nothing listens on the network.
- **Off unless you turn it on,** for one session; nothing is remembered. Turned off, it takes what a client asked of the script debugger with it.
- **One client at a time.** The pipe has one instance: a second relay is told another client is connected.
- **Calls run between frames** on the editor's main thread; the pipe's thread only queues them. Calls of a client that
  has gone (killed, restarted, or a relay that gave up waiting) are dropped, not run, and an answer meant for one client
  never reaches the next.
- **The user wins.** While you drag a gizmo, type in a field, answer a dialog, have the Project Browser open or play
  the game with the mouse held, a tool that changes something waits, up to two seconds, then answers "the editor is
  busy" and changes nothing. A call that waits holds the client's later calls, so they still run in the order sent.
  Tools that only read answer at once, with `busy` in `editor_status`; only `tests_run` and `interaction_preview` change nothing and wait too, as the
  editor stands still while they run.
- **Changes to the scene and to materials can be taken back; files written cannot.** Each change to the scene or to a
  material's values is one step in Undo History named `MCP: <what>`, and the Message Log gets a line for every change, save, Play control and undo. Opening a scene over
  unsaved changes and overwriting a file (a scene other than the open one's, an existing script) need `confirm: true`.
  Saving a scene, a script or a script test and making a material or an object file write a file and are no undo step (changing an object file is one); `script_write` returns the text it replaced. Nothing
  deletes a file. In Play, changes to the scene go to the running game and are gone at Stop, and the result says so;
  `material_set` is refused in Play, and `command_run` says that what it changed in files stays.
- **A failed change changes nothing.** Each change is checked whole and made with one command or one batch, so a
  call refused halfway (a bad component text after a rename, say) leaves the scene as it was, while editing and in Play.
  A tool that fails inside the editor answers with an error; it never closes the editor.
- **Paths stay inside the project.** Scenes are named relative to the project folder, assets by their path under
  `Assets/` or by id. A path that leads out (`..`, another folder, a link elsewhere) is refused. No tool runs programs or
  shell commands, and Lua runs only in the game's sandbox.
- **Limits.** A message is at most 16 MiB and 64 levels deep; anything that is not exactly JSON is refused with where
  and why. A tool whose answer would be longer (`game_state` of about 100,000 entities) answers with an error saying
  so, at once, instead of nothing.

An editor run as administrator makes a pipe that a relay started without elevation cannot open (Windows' integrity
levels): run both the same way. Such an editor writes `"elevated": true` in its discovery file and warns in the Message
Log when MCP control is turned on; the relay, not elevated, refused by that pipe, then answers every call with "The
editor runs as administrator; start Claude Code the same way, or the editor without elevation." When it fails for
another reason (the pipe is not there yet, or has gone), it gives its usual answer and adds that the editor's
discovery file says it runs as administrator. The pipe's access is not widened.

**Entity ids are never reused.** A scene's next id only grows: deleting an entity, or undoing its creation, does not
give its id back, so an id a client holds never comes to mean another entity, redo brings an entity back under its own
id, and script links (`e <id>`) stay right. After an undo, a new entity gets a new, higher id. Ask `scene_entities` or
`entity_get` again rather than guessing ids. Ids are unsigned 64-bit: the tools take and give any id up to
18446744073709551615 exactly, as JSON integers (before Milestone 12's fix F3 an id of 2^63 or more was refused,
"\"id\" must be an integer"); the relay passes such numbers on unchanged. Only entity ids take whole numbers past 2^63 - 1 (their schemas' `maximum` is
18446744073709551615); every other integer argument (`index`, `slot`, `cursor`...) refuses one, "must be at most
9223372036854775807".

## The guide

`guide` answers from text that is built into `engine_mcp.exe` and the editor: no network, no language model, no project. The relay
answers it itself, so an assistant that has no open editor can ask too. The same question always gets the same answer.

| Asked | Answered |
|---|---|
| nothing | The topics, a line each, and Lua's tables and types |
| a topic or a word (`triggers`, `zone`, `door`) | The topic, with an example |
| a Lua function, field, event, table or type (`engine.raycast`, `raycast`, `on_hit`, `Entity`) | Its signature, what it does and a line that uses it; of a table or type, everything in it |
| a tool (`entity_set`) | Its arguments and a call that works in a new Third Person project; where it holds that project's ids, the answer says so |
| several words (`notice when the player enters a zone`) | The topic with the most to do with them, and the names of the next ones |
| a word spelled nearly like one it knows (`phisics`) | The three nearest topics, and Lua names spelled nearly so |
| anything else | That there is nothing, and every topic |

It is for looking up: it does not read the project, and it says only what is in these files, which are built in:

- `docs/guide/topics.md`: the topics. Its first lines say how a section is written.
- `docs/guide/functions.txt`: one line of Lua for every name; the signatures and descriptions come from `docs/lua/engine.lua`.
- `docs/guide/calls.txt`: a call of every tool, two of one that is used for two things; the descriptions come from the tool table.

A new binding needs a line in `functions.txt`, a new tool one in `calls.txt`, and a new behavior a place in a topic: `agent_guide_tests` fails without. It also checks that
every name and tool in an answer exists and every switch is one of the program named before it, runs every line of Lua, makes every call through the relay in a hidden editor on a new Third Person
project, and plays what the topics' examples built there. It cannot tell whether a sentence is right: read the code before you write one.

## Testing

`remote_tests` covers the JSON reader, JSON-RPC, the tool table and its schemas, the pipe and discovery files, and runs
`engine_mcp.exe` as a child process with no window (handshake, tool list, no editor, faults, an editor that goes
mid-call). `editor_remote_tests` runs every tool on an `EditorSession` with no window: the Physics Shooter sample for
the scene, Play and read tools, and a scratch project of each test's own for the tools that write files. It checks
that each change is one undo step with its name that undoes and redoes, and that undoing them all gives back the scene
it started from; that component text from `entity_get` reads back unchanged and bad text is refused; that paths
outside the project and the refused commands are refused; the busy wait, with a gizmo drag in progress and a clock of
the test's own; and that the shooter sample is won through `play`, `game_state` and `game_input` alone. It serves the
tools over the pipe to the relay in-process, and starts the real editor with `--hidden --mcp --mcp-dir <scratch>`
(a window made and never shown or focused) for the relay to drive end to end, `viewport_capture` included: the PNG
is decoded and checked. The tools for interactive objects run on a copy of the room of `Samples/InteractionProof` (`editor_remote_interaction_tests.cpp`, a part of the same program). It also covers what Edit > Allow MCP Control drives (`McpControl`): off until turned on, and
the Message Log lines for a client that connects, leaves or is cut off.
