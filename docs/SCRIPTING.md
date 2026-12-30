# Scripting

Game behavior can be written in Lua 5.4 scripts. A script is an asset, a `.lua` file in the project's `Assets` folder,
known by its package name like any other (`/Game/Scripts/Gate`). An entity runs a script when its **Script** component
names it. Scripts run in Play and Simulate, not while editing.

To begin one, type a name in the Asset Browser and press **New script**: it makes `Scripts/<name>.lua` from a template.
To run it, select an entity and use **Add Component > Script** (with the script selected in the Asset Browser), or
**Assign to selection**.

## Editing and changing scripts while playing

Double-click a script in the Asset Browser to open it in the **Script Editor**. Its text is checked a moment after you
stop typing, and a mistake is marked at its line before anything is saved: in red what Lua refuses, in amber what the
checker advises (below). **Ctrl+S** saves it. Any other editor works
too: **Open in External Editor** opens the file at the cursor's line, VS Code by default.

Saving while playing changes the running game within half a second, with no restart: every entity running the script
keeps its `self`, so what it has counted or stored carries on; a property that is new gets its default; and the new
functions run from the next call. A module that another script `require`s can be changed the same way: the scripts that
require it are run again so that each uses the new one. A script saved with a mistake keeps the last good code running,
and the error goes to the Message Log and stays marked in the Script Editor. Stop and Play again for a clean start.
A script saved while one is stopped (`EDITOR_GUIDE.md`, "Stopping in a script") is taken when the stopped tick has ended.

## Testing scripts

A project can keep tests of its scripts: text files that play a scene with input and say what must then be true.
[SCRIPT_TESTS.md](SCRIPT_TESTS.md) says how to write them and run them with one command.

## Types in your editor

`docs/lua/engine.lua` describes every binding below for the Lua Language Server (LuaLS, the VS Code "Lua" extension):
the `engine` table, `Vec3`, `Color`, `Quat`, `Entity`, `Asset`, `log`, and the functions the engine calls, with their
types. A project made since Milestone 14 has a copy, `EngineApi/engine.lua`, and a `.luarc.json` that names it, so it works
at once; the copy is of the day the project was made. In an older project add the `docs/lua` folder to `workspace.library` in
its `.luarc.json` (`docs/lua/.luarc.json` is an example). Annotate a script's class as `---@class Gate : EngineScript` so `self.entity` and the callbacks are typed
too. `script_stub_tests` fails when a binding and the stubs differ, in a name or in a type, so a binding added or changed
must be changed in the file; its first lines say how. The engine's own checker (below) reads the same file.

## A script is a class

A script returns a table. Its `properties` are what Details shows; its functions are what the engine calls. Each entity
running the script gets its own instance, `self`, which holds the properties' values and `self.entity`.

```lua
local Gate = {
  properties = {
    open_height = 3.0,
    speed = 1.5,
    trigger = Entity(),
    message = "The gate opens",
  },
}

function Gate:start()
  self.closed_y = self.entity.position.y
end

function Gate:tick(dt)
  if engine.game.targets_left() == 0 then
    local p = self.entity.position
    local top = self.closed_y + self.open_height
    self.entity.position = Vec3(p.x, math.min(p.y + self.speed * dt, top), p.z)
  end
end

return Gate
```

Anything else in the table is the script's own: helper functions, constants. The script's top level runs once when it
is loaded, so it should only declare things; it has no world yet.

### Properties

A property is a name and a default. The default's type is the property's type:

| Type | Default written as | Details shows |
|---|---|---|
| number | `1.5` | A number field |
| boolean | `false` | A checkbox |
| text | `"hello"` | A text field, one line, at most 4096 bytes |
| Vec3 | `Vec3(0, 1, 0)` | Three number fields |
| Color | `Color(1, 0.5, 0)` or `Color(1, 0.5, 0, 0.8)` | A color picker with alpha, sRGB |
| Entity | `Entity()` | A list of the scene's entities |
| Asset | `Asset()` or `Asset("/Game/Sounds/Creak")` | An asset field |

Names are Lua names of 1 to 64 bytes, not Lua's own words and not `entity`; a script has at most 64. Details lists them
in the order the script's text first assigns them.

An entity keeps only the values that differ from the defaults. Change a default in the script and every entity that
kept it changes too. The arrow beside a value takes it back to the default. A value for a property the script no longer
declares, after a rename, is kept and shown dimmed with **Remove**, so nothing is lost by accident.

### What the engine calls

All are optional. They are called on the instances in the order of their entities' IDs (while the scripts run over
their tick's budget, those a tick skipped go first: see "The sandbox").

| Function | When |
|---|---|
| `start()` | Once, on the first tick the instance runs: the first of Play, or the one after it was spawned |
| `tick(dt)` | Every fixed step, 60 times a second, before physics. `dt` is the step in seconds |
| `late_tick(dt)` | Every step, after physics and the game's rules |
| `on_hit(other, speed, point, normal)` | A collider of this entity hit another hard enough to report (colliders with **Events** on) |
| `on_trigger_enter(other)` | Another entity's collider entered this entity's sensor, or this one entered another's |
| `on_trigger_exit(other)` | It left |
| `on_damage(amount, cause, point)` | This entity's health was hurt: cause `"weapon"`, `"impact"`, `"script"` or `"horde"` |
| `on_death()` | Its health ran out. The entity may already be gone, so this should not use `self.entity` |
| `on_clip_event(name, point)` | Its animation crossed a clip event, such as a footstep, at `point`. At most 1,024 clip events are heard a tick, for all animators together: past that the oldest are dropped, and the run says so once among its issues (1,100 animators stepping together cross 1,100 events in one tick: 76 are dropped; 1,000 are all heard) |
| `on_interact(action, phase, actor)` | A character does something with this interactive object: `phase` is `"begin"`, `"loop"` (it stays in it now), `"end"` (it was done, also when it was broken off after its change) or `"cancelled"` (Milestone 14; "Interactive objects") |
| `on_object_state(name, value, before)` | A state of this interactive object or character has changed, whoever changed it |
| `on_stop()` | Play is stopping |

A collision or sensor event is not passed on when the game removed one of its two entities in the same tick, as the
game's own sensors ignore it then: a target destroyed by a hit does not also enter a zone.

## Values

`Vec3` and `Color` are values: their fields cannot be assigned, so `v.x = 1` is an error and sharing one never changes
another. Make a new one instead.

| | |
|---|---|
| `Vec3(x, y, z)`, `.x .y .z` | `+ - * /` (by a number), unary `-`, `==`, `tostring` |
| `v:length()`, `v:normalized()`, `a:dot(b)`, `a:cross(b)` | |
| `Color(r, g, b[, a])`, `.r .g .b .a` | `==`, `tostring` |
| `Quat(x, y, z, w)`, `Quat.from_euler(x, y, z)`, `Quat.axis_angle(axis, degrees)` | Euler angles in degrees, as Details shows them |
| `q:euler()`, `q:rotate(v)`, `q:inverse()`, `a * b` | |
| `Entity()` | No entity |
| `Asset(name)`, `.name` | An asset by package name |

## Entities

`self.entity`, and every entity a property, a call or an event gives, is a handle. Using one whose entity is gone is an
error at that line; `entity.valid` says whether it is still there.

| | |
|---|---|
| `id`, `name`, `valid` | Read only |
| `position`, `rotation`, `scale` | Relative to its parent; can be set |
| `world_position` | In the world; can be set |
| `world_rotation` | Read only |
| `parent`, `children()` | `nil` for no parent |
| `destroy()` | Removes it and what is under it, at the end of the phase. What a character carries is not removed with them but laid down |
| `velocity` | Its body's speed and direction, `nil` without one; can be set on one that moves |
| `dynamic` | It has a body that physics moves |
| `apply_impulse(impulse[, point])` | A push in N·s, at its position or a world point |
| `play(clip[, blend[, loop]])` | Crossfades its animator to a clip, over `blend` seconds (0.2); `loop` false plays it once and holds its last pose |
| `fire_effect([point[, direction[, strength]]])` | Fires its particle emitter's effect once. At most 256 effects fired this way play at once: one more replaces the oldest, with no message |
| `ragdoll()` | Falls as its Ragdoll from the pose it is in |
| `damage(amount)`, `health` | Through the game's rules: needs a health behavior |
| `script` | Its own script instance, to read its fields or call its functions; `nil` when it runs none |
| `set_param(name, value)` | Sets a parameter of its Animator's animation graph (Milestone 11): a number for a float parameter, a boolean for a bool |
| `trigger(name)` | Sets a trigger of its animation graph |
| `param(name)` | A parameter of its animation graph now: a number, or a boolean for a bool or trigger; `nil` for an entity spawned since the last frame, until a frame binds its animator |
| `anim_state()` | The state its animation graph is in or fading into; `""` while a clip `play` started holds the animator; `nil` as for `param` |

What a script changes shows at once to every script, and reaches the scene at the end of the phase it was made in: at
the end of the ticks before physics, and at the end of the events and late ticks after it.

### Animation graphs

`set_param`, `trigger`, `param` and `anim_state` work on an entity whose Animator has an animation graph
(`docs/architecture/006-scene-format.md`, "Animation graph files"); on any other entity they are an error at that line.
- Writes are carried out after the phase they were made in, in the order made. One made in `tick` acts on this tick's
  pose: the graph is evaluated after physics. One made in `late_tick` (or an event) comes after this tick's animation,
  so it acts on the next tick's. A trigger stays set until a transition uses it or the graph's next evaluation ends, so
  a trigger set in `late_tick` is seen by the next tick's graph exactly once.
- `play` is carried out later than graph writes: after the events and late ticks, whichever phase asked, as before. So
  a `trigger` made in `tick` acts on this tick's animation, and a `play` made in the same `tick` acts after it and wins
  over the state the trigger led to.
- `param` reads back a write at once, before it is carried out, as the other changes a script makes do.
- The graphs run from the first tick: a run binds the scene's animators when it starts, in the editor and the player
  alike. An entity spawned during the run has its animator bound by the next frame; until then `param` and
  `anim_state` on it are `nil` and its writes wait, unchecked, the last per parameter. A write that waits for more than
  a second (its model cannot be used, so the animator never binds) is dropped, with one issue for the entity.
- A parameter the graph does not have, a value of the wrong type, or any graph call on an animator whose graph could
  not be used (missing, unreadable or not matching its model's clips; it plays its clip instead) is an error at that
  line.
- A parameter declared `from character.*` is set every tick, just before the graph is evaluated, from the character
  (an entity with a `character_mover` behavior) on the animator's entity or its nearest ancestor that has one:
  `speed` (horizontal m/s), `vertical_speed`, `grounded` and `air_time` (seconds since it was last grounded). The graph
  sees the tick's movement in the same tick. A script cannot write such a parameter while a character feeds it (an
  error at that line); with no character above the animator it is an ordinary parameter.
- `play` on a graph animator holds it in that clip (`anim_state()` is `""`) until an `any` transition takes it out.
- An example: the Third Person template's `Scripts/CharacterAnimation.lua` fires its graph's `roll` trigger in `tick`
  and starts its own 1.1 s timer in the same tick, which carries the character while it runs. It does not wait for
  `anim_state() == "roll"`: that is read a tick late, and the roll would start a tick later. Its timer ends a tick
  before the graph's `exit 1.1`, and a trigger fired on the tick the graph leaves `roll` would be spent there (an `any`
  transition never goes into the state it is in), so a press on that tick waits one tick. The graph,
  `Animation/Character.animgraph`, picks every other clip from what the character feeds it.

## The engine

| | |
|---|---|
| `engine.find(name)` | The first entity, by ID, with this name, or `nil`. Keep the result: finding looks through the scene |
| `engine.spawn(entity[, position[, rotation]])` | A copy of the entity and what is under it, at the root; its scripts start on the next tick. A copied interactive object has no key, and its links to objects copied with it are dropped |
| `engine.raycast(origin, direction[, distance[, ignore]])` | The first collider along the ray, as `{entity, point, normal, distance}`, or `nil`. A piece of an instance set gives the set's entity, and `ignore` leaves out all of a set's pieces |
| `engine.ticks()`, `engine.time()` | Steps, and seconds, since Play began |
| `engine.input.held(action)` (or `down(action)`), `engine.input.pressed(action)` | The game's actions, as `Game.project` names them (`input_action`, `docs/PLAYER.md`); without any, `MoveForward`, `MoveBack`, `MoveLeft`, `MoveRight`, `Jump`, `Sprint`, `Fire`, `Reload`, `Interact` (E), `Shoulder` (Q). These fixed names are always known. `InteractNext` (Tab) and `PutDown` (G) are known in a project without input lines or with one for them. In a scene with interactive objects a press that was for one of them is not seen here (Milestone 14, `docs/PLAYER.md`, "Using things"). `pressed` is true on the tick an action went down. Only while the game has the mouse |
| `engine.input.axis(name)` | The game's axis now, after its dead zone, scale and inversion (`input_axis`): a stick gives -1 to 1, a mouse axis its movement since the previous tick (each movement is read by one tick only, so the total does not depend on the frame rate). `move_x` and `move_y` are always known: what the movement keys or the left stick say (on a phone, the touch stick), right and forward positive. An unknown name is an error, as for actions (Milestone 10) |
| `engine.game.active()` | The scene runs a game: an entity has a `game_mode`, `player`, `character_mover` or `third_person_camera` behavior |
| `engine.game.score()`, `add_score(points[, message])`, `announce(message)` | |
| `engine.game.time_left()`, `add_time(seconds)`, `give_ammo(rounds)`, `targets_left()` | A game of characters alone (no `game_mode` or `player`) has no time limit: `time_left()` is `math.huge` |
| `engine.game.targets()` | The targets still standing, as entities in ID order: not destroyed, and not fallen into a ragdoll |
| `engine.game.controlled()` | The entity the person plays, in either kind of game: the built-in game's `player`, else what the third-person camera follows, else nil; nil too once it is gone |
| `engine.game.player()`, `phase()`, `win()`, `lose()` | `phase()` is `"ready"`, `"playing"`, `"paused"`, `"won"` or `"lost"` |
| `engine.game.load_scene("levels/two.scene")` | Go on in another scene of the project, named as `Game.project` names scenes. See below |
| `engine.horde.active()` | The scene has a horde: an entity has a `horde_spawner` behavior |
| `engine.horde.count()`, `kills()` | Agents alive now; agents killed since the run began |
| `engine.horde.spawn(spawner[, count])` | `count` agents (1 by default) from a spawner entity now, at its points; how many came. A horde holds at most 4,096 agents: asked for more, it makes what fits (`spawn(s, 10000)` on an empty horde returns 4,096), and the run says once, among its issues (the game log, the Message Log, the headless `issues`), that the horde is full |
| `engine.horde.set_spawning(spawner, on)` | Whether a spawner spawns by itself, at its rate (it also waits for the round to start) |
| `engine.horde.damage(point, radius, amount)` | Hurts every agent within `radius` metres of a point, scored as shots are; how many died |
| `engine.horde.kill_all()` | Every agent dies now, the end of a wave |
| `engine.character.move(character, x, z)` | A character (an entity with a `character_mover` behavior) heads for this horizontal velocity, m/s along world X and Z, this tick, in place of the input. Call it every tick |
| `engine.character.jump(character)` | A jump press: it jumps on the ground, within its coyote time of leaving it, or on landing within its jump buffer |
| `engine.character.grounded(character)`, `velocity(character)` | Whether it stood on walkable ground after the last tick; its velocity then, a `Vec3` |
| `engine.camera.active()` | The scene has a third-person camera: an entity with a `third_person_camera` behavior that has something to follow. Without one every other `engine.camera` call is an error (Milestone 11) |
| `engine.camera.entity()`, `target()`, `set_target(entity)` | The camera entity; what it follows (either `nil` once that entity is gone: the camera then stays where it was); follow another entity from the next tick, its pivot gliding there at `follow_rate` (before the camera's first tick it starts there). The camera itself, an entity under it, or an entity gone is an error |
| `engine.camera.yaw()`, `pitch()` | Its angles in degrees: yaw about +Y (0 looks down -Z, 90 down -X), pitch up from level |
| `engine.camera.turn(yaw, pitch)`, `set_angles(yaw, pitch)` | Turn by degrees, or look along them; the pitch is kept within `pitch_min` and `pitch_max`. As the mouse does, either stops the drift behind the target for `recenter_delay`, and characters walk the new way in the same tick when called from `tick` |
| `engine.camera.switch_shoulder()`, `side()` | Over the other shoulder, as the Shoulder action does; `1` over the right, `-1` over the left |
| `engine.camera.distance()`, `set_distance(metres)` | The arm's length when nothing is in the way, 0 to 1000 (an aim zoom; more is an error): shorter is pulled in on the next tick, longer eases out at `return_rate` |
| `engine.camera.forward()`, `position()` | Where it looks flattened onto the ground (a unit `Vec3` along its yaw); where its last tick put it |
| `print(...)`, `log.info(...)`, `log.warn(...)` | To the Message Log, with the script and line |
| `require "/Game/Scripts/util"` | Another script, run once; returns what it returned |

The rest of Lua that a script gets: the base functions, `math`, `string`, `table`, `utf8` and `coroutine`.

### Loading another scene

`engine.game.load_scene("levels/two.scene")` ends the scene being played when the current tick ends, and the game goes on
in the one named, started fresh: its own entities, scripts and game, with the game going if this one's was. Nothing
carries over: a score to keep goes in the new scene's own rules. The name is a scene file of the project, relative to
it and `/`-separated, as **Edit > Project Settings** names scenes; anything else is an error at the call. A scene without
a game may load one too. The last call in a tick wins.

- **In the editor's Play,** the open scene is loaded as it is in the editor, unsaved changes included, and any other as
  saved in the project. **Stop** returns to the scene you were editing, and **Restart** starts again the scene being
  played.
- **In a packaged game,** the scene must be in the pack. Package Project packs every scene a script names in a
  `load_scene("...")` written as text, with what it uses; a name built in a variable is not followed, so list such
  scenes in Project Settings under **Scenes the package also holds**. **Restart** starts again the scene being played,
  and **Start screen** goes back to the first.
- **While it loads** (Milestone 14) no tick runs in either scene, and the player may show a loading screen: the old scene's
  `on_stop` and the new one's `start` come when all of it is there. A script cannot tell how long it took.
- A scene that is not there, or cannot be read, is reported (a script error in the editor, a line in the player's log),
  and the game goes on in the scene it is in.

The editor's Play and the player run a game the same way, tick for tick, scene loads included, so what plays in one plays
in the other.

### Interactive objects

What characters do with chairs, doors and things to carry (Milestone 14). How to make such a thing, with its scripts, from nothing: [INTERACTIONS.md](INTERACTIONS.md).

| | |
|---|---|
| `engine.interact.use(actor, object, action)` | The character does it: walks there, and all that follows. `true`, or `false`, why not (`"unavailable"`, `"not_clear"`, `"in_use"`, `"busy"`, `"hands_full"`, `"no_room"`, `"too_far"`) and what is missing, for you to read. Begins in this tick when asked in `tick`, else in the next |
| `engine.interact.can(actor, object, action)` | The same answer, and nothing is begun |
| `engine.interact.cancel(actor)` | Ends what it does with body and hands: it gets up, or stops. `false` when it did nothing |
| `engine.interact.current(actor[, "body" or "hands"])` | What it does now: `object`, `action`, `step` (`"approach"`, `"align"`, `"enter"`, `"loop"`, `"leave"`), `posture`, `leaving`; `nil` for nothing |
| `engine.interact.held(actor[, "left" or "right"])` | The thing in a hand, or `nil` |
| `engine.interact.target()` | The thing the player's list is about now, or `nil` |
| `engine.interact.suspend(reason)`, `resume(reason)` | No list and no outline until every reason was given back, or the scene ends |
| `engine.interact.find(key)` | The object with this key, or `nil` |
| `entity:object_state(name)` | A state of an interactive object or a character, now |
| `entity:set_object_state(name, value[, at_once])` | Changes one. Its parts take their time, or are there at once with `true` |

An `actor` is a character: `engine.game.controlled()`, or any entity with a `character_mover`. What cannot be done now is an answer; what never could, an action or a state that the
object's file does not have, an entity that is no object or no character, is an error that lists what there is. At most 4,096 things that happened to objects are told of in a tick; the
run says so among its issues if there were more. Two callbacks that change each other's states go on for ever, one change a tick: the tick itself always ends.

## The shooter's scripts

The Physics Shooter sample has five, in `Samples/PhysicsShooter/Assets/Scripts`, to read and copy:

| Script | What it does |
|---|---|
| `Mover` | Moves its entity back and forth between `a` and `b` at `speed`: the `mover` behavior |
| `Pickup` | Collected when the player walks into its sensor: `ammo` rounds and `time` seconds, then it is gone: the `pickup` behavior |
| `BonusZone` | Scores `points` once for each body physics moves that falls into its sensor, not the player: the `bonus_zone` behavior |
| `Gate` | Slides by `open_offset` at `speed` once every target standing in its room, a box from `room_min` to `room_max`, has fallen, or when a button presses it |
| `Button` | Pressed with E from within `reach`: sinks by `travel`, gives `points` and `time`, shows `message`, and calls `press()` on its `target`'s script. `once`, or again after half a second |

The first three play exactly as the C++ behaviors of those names do with the same values. The sample's scene keeps the
C++ behaviors; `Tests/Gameplay/scripted_behavior_tests.cpp` plays each both ways side by side, and the whole sample too,
comparing every entity's transform and the HUD after every tick. They agree to the last bit, and one changed space in a
message, or a speed changed by a part in ten million, fails them at once. The one difference that remains is timing
within a tick: a C++ behavior acts during the game's own events, before it decides whether time has run out, while a
script hears events after that, so time added by a scripted pickup on the very tick the clock reaches zero comes too
late.

The vault, through the west wall by the start, is the gate and the button. Its gate's room is the west wing, which
holds the pillar's target and Enemy 1: shoot both and it slides open. Inside, E at the button gives 300 points and 20
seconds, once.

## What a script costs

The editor records it in every Play (Milestone 13): calls, time, Lua instructions, memory, by script, callback and entity.
**Window > Script Performance** shows it, during Play and after Stop (`docs/EDITOR_GUIDE.md`, "Write scripts"); an MCP client
asks with `script_profile` (`docs/MCP.md`, "What scripts cost"); the player writes it at the end of its `--perf-log`. Recording changes nothing a script can see.

## Stopping a script

The editor can stop a script between two lines, show its values and go on line by line (Milestone 13): in the **Script Debugger**
panel (`docs/EDITOR_GUIDE.md`, "Stopping in a script") or over MCP (`docs/MCP.md`, "Debugging a script"). The player and the phone cannot.

- A script cannot tell that it was stopped: the run ends as one that was not (tested with 100 stops). The two exceptions are a script that overflows
  Lua's stack, which does so some calls earlier while there is a breakpoint anywhere, and one that asks for the memory in use or has weak tables (reasoned).
- Nothing stops in a coroutine, while a script loads, or in an `on_stop` that the engine calls. An error inside a coroutine is shown at the line that resumed it.
- Values can be read, not changed. A condition compares one value with a constant (`self.hp < 10`) and runs no code of yours: no function is called and no `__index` function either.

## What the checker finds

The engine has a checker of its own that reads a script without running it (Milestone 13). A finding is advice. It never
blocks a save, Play or a package. They are shown:

- **in the Script Editor**, a moment after you stop typing: a list above the text, whose rows go to the place, and amber
  lines. A line with an error too is red. The text is checked again within about a second when what the project has changes: an action or axis in `Game.project`, a
  script or asset made, renamed or deleted, a scene the script names, or an object file or a key in a scene when it names an action, state, value or key. A script or asset that another program adds counts after **Rescan** in the Asset Browser;
- **in the Message Log when Play or Simulate starts:** one line with the number of warnings in the scripts that run then, the modules they require included, and the
  first of them. Hints are not counted, and Restart does not say it again;
- **over MCP:** `script_check` and `script_write` give them for one text, `scripts_check` for the whole project (`docs/MCP.md`);
- **by Package Project,** in the Message Log, and by `engine_editor --package` on its output: those of the scripts that go
  into the package.

| Code | What it finds |
|---|---|
| `undefined-field` | A name that `engine`, `log`, one of their tables, a type (`Vec3`...) or a value of a known type does not have, also through a local: `engine.gmae`, `self.entity.postion`, `hit.entity.nmae`. For Lua's own tables only a slip that makes no word (`math.flor`, `math.Floor`), or a name of an older Lua (`math.pow`): `math.tau` or `string.chars` may be another script's |
| `undefined-global` | A global the script reads and never sets, or that the sandbox does not have (`io`, `os`). A local that is out of reach there is named |
| `read-only-field`, `assign-type-mismatch` | `v.x = 1`; `self.entity.position = 5` |
| `missing-parameter`, `redundant-parameter`, `param-type-mismatch` | Too few or too many arguments, or one of the wrong type. A whole number is needed for `points`, `rounds` and `count`, and `10 / 2` is a fraction to Lua: write `10 // 2` or `math.floor` |
| `method-call` | `.` written for `:` (`self.entity.destroy()`), the reverse (`engine.game:win()`), or a field called (`entity:name()`) |
| `near-callback` | A function whose name is nearly one the engine calls: `on_triger_enter`, `Tick` |
| `unknown-name` | A script, asset, scene, action or axis, written out in the call, that the project does not have. Of interactive objects: a key no scene has, and an action, state or value that no object file has (which object it is asked of is not known, so one that another object has passes). Not inside a function given to `pcall` |
| `unset-field` (a hint) | A field of `self` that the script reads and never sets |

To silence a line, write `---@diagnostic disable-next-line: <code>` above it (several codes with commas, or none for
all). LuaLS uses the same comment, and the same codes for `undefined-global`, `undefined-field`, `assign-type-mismatch` and the
three about arguments; the others are the engine's own.

**It says only what it is sure of**, so no findings does not mean no mistakes. It is silent when:

- a value may be one of several things: a variable's type is taken over everything the script writes to it, wherever
  that is, and a field of `self` may always be nil still. What the script's own functions take and give is not followed at all;
- the script asks first: `if engine.sound then`, `x ~= nil`, `type(x)`, `assert(x)` anywhere in the file, also through a variable
  (`local m = engine.sound`, then `if m then`). But `if entity.dynamc then`, close to a field's name, is reported;
- names can arrive unseen: `load`, `_ENV` or `_G` as a value turn off the rule for globals; `self[key] = value` with a key that
  is worked out, or `self` stored or given to any function but the engine's, those for `self`'s fields; `getmetatable` those for the
  types; an engine table stored or given away, those for that table; `require`, all for Lua's own tables, and for the engine's tables and types
  all but slips, as a module may add names (`Vec3.normalize`);
- the script makes objects of its class (`setmetatable({}, Class)`), or its functions may be called with another `self`
  (`button.on_click = self.open`): then nothing is taken to be known of `self`, not even `self.entity`, nor of what callbacks get.

It looks at one file, so a correct script can still get a finding when another script has a part in it. A field that **only another script sets** (`door.script.locked =
true`) gives the hint `unset-field` in the door's script. So set it there first, in `properties` or `start`, or silence the line; `false` or `nil` will do, and
then nothing is said about what it holds. But a field that this script sets to one kind of thing (`self.target = 0`) and **another script to another**
(an entity) is taken to hold the first. A name that
another script adds to **the engine's own tables** (`engine.extra = {}`) is a finding where it is used, unless the script asks for it first; giving it to a function that asks, or returning it, does not count as asking.
And a **callback that another script calls** with something else than the engine gives is still taken to get
what the engine gives, unless it asks for the type. Not looked for: what may be `nil`, locals that are never used, and the arguments of
`string.format` and Lua's other functions. Text over 256 KB, or nested very deeply (a chain of about 500 links such as `a + b + ...` too),
is "not analysed", which is no finding.

## The sandbox

Scripts cannot reach files, other programs or the network: there is no `io`, `os`, `debug` or `package`, `load` takes
text only, and `require` finds only the project's scripts. Each script has its own globals.

- **Runaway loops** are stopped: a call that runs more than 10 million Lua instructions (about 40 ms) fails, even if it
  catches the error. The message handler you give `xpcall` is not called for that error (since Milestone 13): Lua would
  run it uncounted, so a loop in it hung the game. For any other error it is called as usual, and counts.
- **Work outside the instructions counts too** (Milestone 12, fix F2). Lua's hook sees only its own instructions, so
  the engine builds Lua with copies of some of its sources patched to charge the work a script decides, in about the
  Lua instructions it is worth: pattern matching (`string.find`, `match`, `gmatch`, `gsub`, plain `find`),
  `string.rep`, `upper`, `lower`, `reverse`, `pack` and `unpack`, `table.insert`, `remove`, `move`, `concat` and
  `sort`, `utf8.len` and `utf8.offset`, every long string made (`..`, `sub`, `tostring`, any string result), `<`, `<=`
  and `==` on long strings (a table lookup by a long string key too), returning or spreading (`...`) more than 64
  values, the text `load` parses or `print` writes, and `collectgarbage("collect")` and `"step"` (the heap they walk). So
  `string.find(string.rep("a", 4000), ".-.-b")`, which ran for 48 s, and a loop of `s:upper()` on a 16 MB string fail
  after tens of milliseconds like any loop. Work whose size is known first is charged before it starts:
  `string.rep("", 1 << 62)`, or `table.insert` on a table whose `__len` says it is huge, fails at once. Ordinary
  string and table work costs a few hundred instructions. (`cmake/thirdparty/lua_budget` has the patches and their
  weights.) Not charged: the engine's own functions (`engine.find`, `engine.spawn`, raycasts...), and the garbage
  collector's work as you allocate, which follows what you allocate.
- **A tick has a budget** (fix F2): all the calls of one tick together, of every instance (`start`, `tick`, the
  events and `late_tick`), may run 20 million instructions (about 80 ms). The call that goes over is stopped part way,
  as above, and reported with the instance that ran most that tick ("took too long: the scripts ran more than 20000000
  instructions in this tick, ... of them in this call; the calls left in this tick are skipped; the most this tick:
  entity 5 (/Game/Scripts/Spawner), 9800000 instructions"). Its own instance only crossed the line, so it is **not**
  disabled. The calls left in that tick are skipped without an error: a skipped `start`, `on_hit`, trigger,
  `on_damage`, `on_death`, `on_clip_event`, `on_interact` or `on_object_state` comes the next tick, in order, before anything new (at most 4,096 wait;
  past that they are dropped and the Message Log says so); a skipped `tick` or `late_tick` is simply missed. In `tick`
  and `late_tick` the instances a tick skipped, and the one stopped, go first the next tick, so while the scripts keep
  running over, each still gets its turn. A script's top level (loading or hot reloading it, or the first `engine.spawn` of it) is spared the
  tick's budget, never the call's. Counted in instructions, not time, so a run still repeats exactly. `on_stop` has a
  budget of its own.
- **No `__gc`** (Milestone 13). Lua runs a finalizer, a metatable's `__gc` function, with the hook that counts
  instructions off, so a loop in one was never stopped and hung the editor or the game for good
  (`docs/evidence/m13-gc`). So a script cannot set one: `setmetatable` with a metatable that has a `__gc` (whatever it
  holds), and writing `__gc` into a metatable the engine made (a `Vec3`'s, an `Asset`'s or any other engine value's, a
  type's own table such as `Asset`, a string's, or a script instance's), fail with "scripts cannot set __gc: Lua runs a
  finalizer outside the instruction budget, so a loop in it would never be stopped". A `__gc` added to your own
  metatable after `setmetatable` is no error, but Lua never calls it. Every other field of a metatable works as in plain
  Lua. To clean up, use `on_stop`, or a closing variable (`local x <close>`): its `__close` function counts against the
  budget like any other, also in a coroutine the budget stopped. Nor can a script **call** a `__gc` the engine has
  (`Asset("a"):__gc()`): "scripts cannot call __gc: only Lua's garbage collector ends a value". An `Asset` that the
  collector has ended, which a script can still meet as the key of a weak table, is `Asset()`.
- **Changing the engine's types** (`Vec3.sum = function(v) ... end`) works as before, but a table or an engine value
  cannot be the key of such a field ("a table cannot be the key of a field of a type"): text, numbers and the rest can.
- **Memory**: the scripts of a game share 256 MB.
- **Errors** stop only the instance that made them (a call stopped by the tick's budget alone stops no instance). The
  Message Log shows the script, line and function, and a toast appears; the other instances and the game go on. Stop
  and Play again to start it afresh.
- **`table.sort`** takes a fixed pivot where Lua would take one from the clock, so the same input sorts the same way,
  with the same comparisons, every run. Input built to defeat the pivot takes quadratic time, stopped by the budget like
  any loop.

## What scripts cost

Measured in Release on a Ryzen 7 5800X (`script_benchmark`, Milestone 6 slice 6), per call or operation:

| | |
|---|---|
| Calling an instance's `tick` | 0.3 µs |
| Arithmetic on numbers, `math.fmod`, reading a field of `self` | 0.05 µs |
| Reading `v.x` of a `Vec3` | 0.1 µs |
| `+`, `-`, `*` or `/` on a `Vec3`, or making one | 0.15 to 0.2 µs |
| `:length()` and the other methods of a `Vec3` | 0.25 µs |
| Reading `self.entity.position` | about 0.5 µs |
| Setting it, and the scene taking the move at the end of the phase | about 1.7 µs |

500 entities running `Mover` take about 1.4 ms a tick, and 1.75 ms in the editor, a tenth of a frame at 60 frames a second. So:

- An instance only costs what its functions do: a script with nothing to do every tick should have no `tick`.
- Keep what `engine.find` returns: finding looks through the whole scene.
- In a loop that runs often, numbers are cheaper than vectors.
- Set a position once a tick, not once per step of a calculation.

## Determinism

A run repeats exactly, which tests rely on. No clock reaches a script; `dt` is the fixed step. `math.random` is seeded
the same way every run, and `math.randomseed` needs a number. Table order is the same every run. Scripts run inside the
fixed tick, at the same points of it as the game's own behaviors.
