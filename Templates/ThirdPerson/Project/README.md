# Third Person

A third-person starting point (Milestone 10): the Mannequin walked by a `character_mover` and animated by an animation
graph (Milestone 11), a `third_person_camera` behind it, and a test level to the goal.

- **Controls.** W A S D or the left stick to move (half a stick walks), the mouse or the right stick to turn the camera,
  Space or A to jump, Shift or the left stick's click to sprint, C, the right mouse button or B to roll, Q or the right
  bumper to change shoulders. They are `input_action` and `input_axis` lines in `Game.project` (the engine's
  `docs/PLAYER.md`, "Input").
- **The level** (`Scenes/level.scene`), along -Z from the start: steps of 0.2 and 0.35 m, a 30 degree slope to a 1 m
  ledge and a 45 degree one to a 2 m ledge, a slope down, a narrow corridor with a low ceiling over its far half, a yard
  with crates to push and a rock on a mesh collider, and the goal. Red means too high or too steep: the 0.5 m step and
  the 55 degree slope beside the way stop the character (it climbs 0.4 m and 50 degrees: the Player's
  `character_mover` values `step_height` and `max_slope`).
- **Animation.** `Assets/Animation/Character.animgraph` is the Player's Animator's graph: states (idle, a walk, jog and
  sprint blend space, jump start, loop and land, roll) and the transitions between them, crossfaded. The
  `character_mover` feeds its `speed`, `vertical_speed`, `grounded` and `air_time` every tick.
- **Scripts.** `Assets/Scripts/CharacterAnimation.lua` starts a roll on the Roll action: it fires the graph's `roll`
  trigger and carries the character for 1.1 s. `Assets/Scripts/Goal.lua` shows "Goal reached" on the HUD when the
  Player gets to the Goal entity, then wins the game.
- **Tests.** `Tests/level.test` says in plain text what must stay true: the walk reaches the goal and wins, a jump lands, a
  roll ends, the high step stops the character. Run them after a change:

  ```powershell
  <engine bin>\engine_player.exe --test . | Out-Host
  ```

  Add your own there or in another `.test` file in `Tests/` (the engine's `docs/SCRIPT_TESTS.md`). They are not packaged.
- **A recorded walk.** `Tests/walk_to_goal.txt`, which the first test plays, is a recorded walk to the goal for the headless player:

  ```powershell
  <engine bin>\engine_player.exe --headless . --input Tests\walk_to_goal.txt --ticks 900 | Out-Null
  <engine bin>\engine_player.exe --headless . --input Tests\walk_to_goal.txt --ticks 900 --state state.json
  ```

  The last line of `state.json` has `"phase":"won"` and `"last_event":"Goal reached"`. Rerun it after changing the
  way to the goal, or record a new walk.

## Changing the animation

The graph is plain text (the engine's `docs/architecture/006-scene-format.md`, "Animation graph files"). Double-click
`Animation/Character.animgraph` in the Asset Browser to open it in the editor's text editor: it is checked as you type,
with an error marked on its line, and Ctrl+S saves it (text that does not read is not saved). Animators using it start
it again from the next frame, in Play too. With the Player selected, the Animation panel's **Graph** block shows the
state it is in, the fade between states, the parameters (which you can set, and the `roll` trigger, which you can fire,
in the preview or the running game only) and which transitions can be taken now.

For example: `point move 4.5 "Jog_Fwd_Loop"` is where the jog shows alone; `transition idle move when speed > 0.3` is
how fast the character must go before it stops standing; `blend 0.2` is how long a crossfade takes. A clip name must be
one of the Mannequin's (the Animation panel lists them); a state whose clip the model lacks holds the rest pose and the
editor says so. An assistant reads, checks and changes the graph with MCP's `script_read`, `script_check` (with
`"model": "models/Mannequin.glb"` it also checks the clip names) and `script_write`.

## Asking an assistant to extend it

A project made in the editor has an `AGENTS.md`, the assistant's guide: the commands above with their full paths, the tools, the
mistakes to avoid. What is said here is about this level.

This folder has a `.mcp.json` for Claude Code: it starts the engine's MCP relay, `engine_mcp.exe`, which drives the
editor that has this project open (the engine's `docs/MCP.md`).

1. Check the relay's path. A project made with the editor's **New Project** has the full path of the `engine_mcp.exe`
   beside that editor in `.mcp.json`'s `command`. A copy made another way says `engine_mcp.exe`: put the engine's `bin`
   folder on `PATH`, or write the full path there (forward slashes, or doubled backslashes).
2. Open this project in the editor and turn on **Edit > Allow MCP Control** (or start it with
   `engine_editor --mcp --project <this folder>`). It is off by default and never remembered.
3. Start Claude Code in this folder and approve the `gameengine` server when it asks. **MCP connected** shows in the
   editor's menu bar once it is attached.
4. Ask for changes in plain words, for example:
   - "Add a platform 1.5 m high after the slope down, with a 40 degree ramp up to it, and keep the way to the goal."
   - "Add a door across the corridor that slides open when the Player comes within 3 m: a script on the door."
   - "Move the goal to the top of the new platform, then play to it with game_input and show me a capture."

   Every change the assistant makes to the level is a named undo step (`MCP: Create Platform`...), so **Edit > Undo** takes it
   back; the scripts it writes are files, which undo does not change. It saves the level only when asked (`scene_save`). It can play the game in your editor (`play`, `game_input`,
   `game_state`) and look at it (`viewport_capture`).
5. Afterwards, ask it to save and to run the tests (`tests_run`), and to add one for what it built.

Good things to tell an assistant about this level: the floor's top is y = 0 and the way runs along -Z at x = 0; static
boxes are an entity with a cube mesh and a Box collider (scale sets their size); slopes are boxes turned about X; the
Player's capsule is 0.3 m round and 1.8 m tall.
