# Third Person

A third-person starting point (Milestone 10): the Mannequin walked by a `character_mover`, a `third_person_camera`
behind it, and a test level to the goal.

- **Controls.** W A S D or the left stick to move (half a stick walks), the mouse or the right stick to turn the camera,
  Space or A to jump, Shift or the left stick's click to sprint, C, the right mouse button or B to roll, Q or the right
  bumper to change shoulders. They are `input_action` and `input_axis` lines in `Game.project` (the engine's
  `docs/PLAYER.md`, "Input").
- **The level** (`Scenes/level.scene`), along -Z from the start: steps of 0.2 and 0.35 m, a 30 degree slope to a 1 m
  ledge and a 45 degree one to a 2 m ledge, a slope down, a narrow corridor with a low ceiling over its far half, a yard
  with crates to push and a rock on a mesh collider, and the goal. Red means too high or too steep: the 0.5 m step and
  the 55 degree slope beside the way stop the character (it climbs 0.4 m and 50 degrees: the Player's
  `character_mover` values `step_height` and `max_slope`).
- **Scripts.** `Assets/Scripts/CharacterAnimation.lua` picks the Mannequin's clips by speed and state (idle, walk, jog,
  sprint, jump start, loop and land, roll) and crossfades between them. `Assets/Scripts/Goal.lua` shows "Goal reached"
  on the HUD when the Player gets to the Goal entity, then wins the game.
- **A check.** `Tests/walk_to_goal.txt` is a recorded walk to the goal for the headless player:

  ```powershell
  <engine bin>\engine_player.exe --headless . --input Tests\walk_to_goal.txt --ticks 900 | Out-Null
  <engine bin>\engine_player.exe --headless . --input Tests\walk_to_goal.txt --ticks 900 --state state.json
  ```

  The last line of `state.json` has `"phase":"won"` and `"last_event":"Goal reached"`. Rerun it after changing the
  way to the goal, or record a new walk.

## Asking an assistant to extend it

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

   Every change the assistant makes is a named undo step (`MCP: Create Platform`...), so **Edit > Undo** takes it back;
   it saves only when asked (`scene_save`). It can play the game in your editor (`play`, `game_input`,
   `game_state`) and look at it (`viewport_capture`).
5. Afterwards, rerun the recorded walk above, or ask the assistant to record a new one in `Tests/`.

Good things to tell an assistant about this level: the floor's top is y = 0 and the way runs along -Z at x = 0; static
boxes are an entity with a cube mesh and a Box collider (scale sets their size); slopes are boxes turned about X; the
Player's capsule is 0.3 m round and 1.8 m tall.
