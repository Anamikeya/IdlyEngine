# The guide's topics

What the MCP tool `guide` answers, one topic a section (docs/MCP.md, "The guide"). It is built into engine_mcp.exe and the
editor. A section is `## <name>`, a line that says what it is about, a line `words:` with what else people call it, then the
answer. Keep an answer under 2,000 bytes. `agent_guide_tests` checks every name in it and runs every example, in this order, in
a new Third Person project: a block that is a file names it beside its fence; `mcp` blocks are calls; `@PLAYER@` and `@EDITOR@` stand for the programs.

## basics
How to work: look, change, try, save
words: begin, start, workflow, loop, first steps, how to, help, overview, mcp, editor

1. **Look:** `editor_status` first, then `scene_entities`, `entity_get`, `assets_list`, `script_read`.
2. **Change:** `entity_create`, `entity_set`, `asset_assign`; `script_check`, then `script_write`.
3. **Try:** `play`, `game_input`, `game_state` (its `script_errors`, `issues` and `content_problems` should be empty), `viewport_capture`, `stop`.
4. **Keep:** `scene_save`, then `tests_run`. Write a test for what you built (topic `tests`).

`play` starts the game and it runs on by itself; `pause` it, then `step` and `game_input` run exact ticks, 60 a second, at once.
Units are metres, Y is up. A camera looks along its -Z. A character faces its +Z: not turned, it looks along +Z, and so must its model.
Without an open editor, change the files and play them with `engine_player.exe` (topics `scenes`, `headless`).

```mcp
editor_status {}
scene_entities {"component": "script"}
```

## scenes
Scene files, by hand or by a program
words: scene, level, levels, map, world file, format, record

A `.scene` is text: the first line has the version, the next free id and the number of entities; then one `ENTITY` line each (id, parent
or 0, name, position, rotation x y z w, scale); then `COMPONENTS`, the number of records, and the records. A wrong number is refused with a message.
Ids are never used again. Assets are named by the id in their `.meta` file and their path.

With the editor open use `scene_open`, `scene_save` and the entity tools instead: the editor does not notice a scene file you change,
and its next save overwrites it. To play one scene alone: `engine_player.exe --headless . --scene Scenes/room.scene`. A script goes on to
another scene with `engine.game.load_scene`. `Game.project` names the first one in `start_scene`.

```text Scenes/room.scene
ENGINE_SCENE 8 5 4
ENTITY 1 0 "Sun" 0 5 0 -0.5 0 0 0.8660254037844386 1 1 1
ENTITY 2 0 "Floor" 0 -0.5 0 0 0 0 1 10 1 10
ENTITY 3 0 "Crate" 0 3 0 0 0 0 1 1 1 1
ENTITY 4 0 "Camera" 0 2 8 0 0 0 1 1 1 1
COMPONENTS 7
LIGHT 1 directional 1 1 1 85000 10 25 35 1
MESH 2 cube 0.6 0.6 0.6 0.8 0 - - - 1 1
COLLIDER 2 box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 18446744073709551615 18446744073709551615
MESH 3 cube 0.7 0.5 0.3 0.7 0 - - - 1 1
BODY 3 dynamic 0 0 0 0 0 0 0 0 1 1 0 0
COLLIDER 3 box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 200 0.6 0 0 0 18446744073709551615 18446744073709551615
CAMERA 4 60 0.05 300 1
```

## entities
Making and changing things in the open scene
words: create, add, make, new, delete, remove, change, entity, object, objects, component, components, transform, place, parent, child, hierarchy, mesh, cube, box, walls, floor, room

An entity has a name, a place and components. `entity_get` gives each component as text; change a line and send it back with `entity_set`: only what
you name changes, and a component it lacks is added. The names are `Transform`, `Mesh Renderer`, `Camera`, `Light`, `Rigid Body`, `Collider`, `Environment`,
`Particle Emitter`, `Animator`, `Attach To Bone`, `Ragdoll` and `Instance Set`. A line is property, kind, value: `scale vector 2 2 0.2`, `intensity number 1500`,
`sensor bool 1`, `shape choice 1`. A `choice` counts from 0. Rules of the engine are `BEHAVIOR <type>` and lines of `<key> <number>`.

A script or another asset is put on with `asset_assign`. Children move with their parent; `entity_reparent` keeps the place in the world.
The answer to `entity_create` has the new id: 31 here.

```mcp
entity_create {"name": "Door", "position": [3, 1, 0], "components": ["COMPONENT Transform\nscale vector 2 2 0.2\n", "COMPONENT Rigid Body\nkind choice 1\n", "COMPONENT Collider\nshape choice 1\n"]}
entity_set {"id": 31, "component": "COMPONENT Mesh Renderer\ncolor vector 0.5 0.3 0.2\n"}
```

## scripts
A Lua script: a class whose functions the engine calls
words: script, lua, class, code, gate, move, tick, callback, callbacks, event, function, logic, timer, wait, delay

A script returns a table. Each entity that has the script gets its own `self`, with the properties' values and `self.entity`. The engine calls
`start` once, `tick` 60 times a second before physics, `late_tick` after it, and the events `on_hit`, `on_trigger_enter`, `on_trigger_exit`, `on_damage`, `on_death`,
`on_clip_event` and `on_stop` (of interactive objects: topic `interactions`). Keep what changes in `self`; the top of the file only declares. A timer is a number in `self` that `tick` adds `dt` to.

Check the text with `script_check`, save it with `script_write`, and put it on an entity with `asset_assign`: a script without one never runs.
A script saved during Play goes on with its `self`. An error stops that instance only; `log_read` and `game_state` show it.
Ask this guide for any function by name, such as `engine.raycast`.

```lua Assets/Scripts/Door.lua
local Door = {
  properties = { reach = 2.5, height = 2.2, speed = 2.0 },
}

function Door:start()
  self.bottom = self.entity.position.y
  self.open = false
end

function Door:tick(dt)
  local who = engine.game.controlled()
  if who and engine.input.pressed("Interact")
    and (who.world_position - self.entity.world_position):length() < self.reach then
    self.open = not self.open
  end
  local p = self.entity.position
  local rest = self.bottom + (self.open and self.height or 0) - p.y
  local step = math.max(-self.speed * dt, math.min(self.speed * dt, rest))
  self.entity.position = Vec3(p.x, p.y + step, p.z)
end

return Door
```

## interactions
Doors, drawers and other things that characters use
words: interaction, interact, interactive, object file, door, drawer, cupboard, wardrobe, fridge, lid, hinge, open, close, use

An `.object` file says what a thing is: states, parts that move, points to stand and grip, actions. An `INTERACT` line in the scene makes an entity one, with a key of its own.
The engine outlines it, lists its actions, and has the character walk there, use its hands and let go. Over MCP: topic `fitting`.
Entity 3 is the box below by `INTERACT 3 00000000000000b0 "objects/box.object" "box" 0 0`. **Topic `seats` has a chair, `carrying` a note to take and read.** A whole small game of them is `docs/INTERACTIONS.md` in the engine's folder.

Its script hears `on_interact` and `on_object_state`. A script has somebody use it with `engine.interact.use`: walking there takes many ticks. What cannot be
done now is an answer that says why; a wrong name is an error that lists the right ones. A condition is a state: change one with `Entity:set_object_state`.
A child that moves and has a collider needs a kinematic body.

```text Assets/objects/box.object
ENGINE_OBJECT 1
name "Box"
state lid shut open
part lid "Lid"
pose lid lid shut at 0 0 0
pose lid lid open at 0 0 0 rot -80 0 0 time 0.6
point front at 0 0 0.8 yaw 180
action open "Open the box"
  when lid shut
  stand front
  set lid open at 0.3
```

```text Assets/objects/box.object.meta
version = 1
id = 00000000000000b0
```

```lua Assets/Scripts/Box.lua
local Box = { properties = { opened_by = "" } }

function Box:on_interact(action, phase, actor)
  if action == "open" and phase == "end" and actor.valid then self.opened_by = actor.name end
end

return Box
```

## seats
A chair, a sofa or a bed: what a character stays in
words: sit, sitting, chair, sofa, seat, bench, stool, bed, lie, lying, posture

A seat is an interactive object (topic `interactions`) whose action is `kind stay`: `enter` leads into it, `loop` goes on until they get up, `leave` leads out.
It needs a point to stand on before it, one where the feet are while seated, and an `exit`: free floor to get up to.
The entity is the chair: its zero is on the floor, +Z is where one looks when seated, and what one sees are children with a scale of their own.
Entity 6 is one by `INTERACT 6 00000000000000c1 "objects/chair.object" "chair" 0 0`.

The clips are those of the character's model; without them the body only goes there. The player gets up by walking on, a script lets somebody get up with
`engine.interact.cancel`. Several points in `stand` or `exit` are several ways: the first that is free is taken.
`on_interact` says "loop" once they sit and "end" when they are up again.

```text Assets/objects/chair.object
ENGINE_OBJECT 1
name "Chair"
point before at 0 0 0.62 yaw 0
point seat at 0 0 0.33 yaw 0
point focus at 0 0.7 0
action sit "Sit down"
  kind stay
  stand before
  hold seat
  posture sitting
  enter "Sitting_Enter"
  loop "Sitting_Idle_Loop"
  leave "Sitting_Exit"
  exit before
```

```text Assets/objects/chair.object.meta
version = 1
id = 00000000000000c1
```

## carrying
Things to take, to read and to put down
words: carry, take, pick up, item, items, book, read, note, letter, hold, hand, hands, put down, shelf, table

What can be carried is an interactive object (topic `interactions`) with a `size` and `carry hand`; it needs no body and no collider. `uses hands` leaves the legs free: one walks and
sits meanwhile. It is put down on a `place` of another object: `place top at 0 0.75 0 size 0.8 0.4 0.6` in a table's file is the middle of its top and the room over it.
In the scene the thing is a child of the table: entity 8 is the note by `INTERACT 8 00000000000000c2 "objects/note.object" "note" 0 0`.

`engine.interact.held` gives what is in a hand. `on_object_state` hears `seen yes` once it is read. Whoever is destroyed lays down what they carry.

```text Assets/objects/note.object
ENGINE_OBJECT 1
name "Note"
size 0.15 0.01 0.2
carry hand at 0 0.02 -0.08
carry chest at 0 -0.1 0.33 rot 45 180 0
state seen no yes
page "The key is under the mat."
action take "Take the note"
  kind take
  when self free
  from standing sitting
  uses hands
  reach 1.2
  enter reach
  take any at touch
action read "Read the note"
  kind stay
  when self held
  from standing sitting
  uses hands
  hold_at chest
  read
  set seen yes at 0.3
action put "Put the note down"
  kind put
  when self held
  from standing sitting
  uses hands
  reach 1.2
  enter reach
  put at touch
```

```text Assets/objects/note.object.meta
version = 1
id = 00000000000000c2
```

## properties
Values of a script that each entity can have its own of
words: property, setting, settings, parameter, parameters, variable, default, inspector, field

A property is a name and a default in the script's `properties`; the default gives its type: number, boolean, text, `Vec3`, `Color`, `Entity` or `Asset`.
Functions read it as `self.<name>`. An entity keeps only what differs from the default, so a new default reaches all the others.

Over MCP, `entity_get` gives the script's line, `SCRIPT <id> "<path>"`; send it back with `entity_set` and a line for each value:
`distance n 4`, `once b 1`, `text t "Hello"`, `offset v 0 2 0`, `color c 1 0 0 1`, `reader e 8` (an entity's id), `picture a <id> "<path>"` (an asset).
Another script reads them through `Entity.script`: `door.script.open`.

```lua Assets/Scripts/Sign.lua
local Sign = {
  properties = {
    text = "Welcome",
    distance = 2.0,
    once = true,
    offset = Vec3(0, 1, 0),
    color = Color(1, 0.8, 0.2),
    reader = Entity(),
    picture = Asset(),
  },
}

function Sign:tick(dt)
  local who = self.reader.valid and self.reader or engine.game.controlled()
  if self.shown or not who then return end
  if (who.world_position - self.entity.world_position):length() < self.distance then
    engine.game.announce(self.text)
    self.shown = self.once
  end
end

return Sign
```

## input
Actions and axes, keys, gamepad, touch
words: key, keys, keyboard, mouse, button, press, gamepad, controller, pad, touch, action, actions, axis, axes, control, controls, binding

A game names its input in `Game.project`: `input_action` for what is pressed, `input_axis` for what has a strength. Scripts ask for the name, never for a key:
`engine.input.pressed` (on the tick it goes down), `engine.input.held`, `engine.input.axis`.

A project without any such line has `MoveForward`, `MoveBack`, `MoveLeft`, `MoveRight`, `Jump`, `Sprint`, `Fire`, `Reload`, `Interact` (E), `InteractNext` (Tab), `PutDown` (G), `Shoulder` and the axes
`move_x`, `move_y`, `look_x`, `look_y`. One that has a line must name every action it wants a key for: Third Person has no `Interact`, so a door that
is opened with it needs the line below. On a phone each action gets a button by itself; `touch_button` places it. What can be done with an interactive object has buttons
of its own there, and a tap on the object works too: neither needs a line.

`Game.project` is read when Play starts. No tool changes it: edit the file. To try input use `game_input`, or an input file (topic `headless`).

```text a line of Game.project
input_action "Interact" key:E pad:Y
```

## physics
Bodies, colliders, pushes and rays
words: body, bodies, rigid body, collider, collision, collide, gravity, mass, force, impulse, dynamic, kinematic, static, ray, fall, friction, bounce

A thing collides when it has a `Collider`; `shape choice` 0 sphere, 1 box, 2 capsule, 3 mesh (its triangles, still things only), 4 hull. A box's size is
`half_extents`, times the entity's scale: 0.5 fits a cube. Without a `Rigid Body` it stands still. `kind choice` 1 is kinematic: moved by a script, pushed by
nothing. Use it for doors and lifts. 2 is dynamic: gravity and pushes move it. Weight is `density` (kg a cubic metre) times size.

In Lua: `Entity.velocity`, `Entity:apply_impulse`, `engine.raycast` (sensors do not stop a ray). `on_hit` tells of a hard hit when the collider has `events bool 1`.
Do not set `Entity.position` of a dynamic body every tick: push it or set its velocity.

```mcp
entity_create {"name": "Heavy crate", "position": [2, 3, -2], "components": ["COMPONENT Rigid Body\nkind choice 2\n", "COMPONENT Collider\nshape choice 1\ndensity number 400\nevents bool 1\n"]}
```

## triggers
Zones that notice who comes in
words: trigger, sensor, sensors, zone, area, enter, exit, overlap, volume

A trigger is a `Collider` with `sensor bool 1`: things pass through it. Its script gets `on_trigger_enter` and `on_trigger_exit` with the other entity.

**Both** colliders need `events bool 1`, the zone's and that of what comes in; else nothing is told and there is no error. Third Person's Player has it off,
so the example turns it on. A place that only needs a distance can do without: `(a.world_position - b.world_position):length()`.

The zone: `entity_create` with `"mesh": "none"` and `COMPONENT Collider`, `shape choice 1`, `half_extents vector 1 1 1`, `sensor bool 1`, `events bool 1`; then `asset_assign` the script.

```mcp
entity_set {"id": 8, "component": "COMPONENT Collider\nevents bool 1\n"}
```

```lua Assets/Scripts/Zone.lua
local Zone = { properties = { message = "You are in" } }

function Zone:on_trigger_enter(other)
  if other == engine.game.controlled() then
    engine.game.announce(self.message)
    self.inside = true
  end
end

function Zone:on_trigger_exit(other)
  if other == engine.game.controlled() then self.inside = false end
end

return Zone
```

## characters
Somebody who walks: the player, or one a script moves
words: character, player, walk, walking, run, jump, npc, person, movement, follow, facing, stairs, stair, slope, teleport

A character is an entity with `BEHAVIOR character_mover`, a kinematic `Rigid Body` and an upright capsule `Collider`. With `input 1`, the default, it walks by the
player's actions; with `input 0` a script says where to with `engine.character.move`, every tick. Its keys: `speed`, `sprint_speed`, `jump_height`, `step_height`, `max_slope`.

It faces its +Z, and turns to where it goes: `self.entity.world_rotation:rotate(Vec3(0, 0, 1))` is ahead of it. It climbs steps up to `step_height`. Setting `Entity.position` puts it elsewhere at once.

`engine.game.controlled` gives the one the person plays; `engine.game.player` is only for the first-person `player` (topic `shooter`), whose body does not turn: it looks where its camera does.
There is no path finding for single characters: this one goes straight. Crowds that find their way are `engine.horde`.

```lua Assets/Scripts/Follower.lua
local Follower = { properties = { speed = 2.0, distance = 1.5 } }

function Follower:tick(dt)
  local who = engine.game.controlled()
  if not who then return end
  local way = who.world_position - self.entity.world_position
  way = Vec3(way.x, 0, way.z)
  if way:length() > self.distance then
    local go = way:normalized() * self.speed
    engine.character.move(self.entity, go.x, go.z)
  else
    engine.character.move(self.entity, 0, 0)
  end
end

return Follower
```

## camera
The camera that follows, and changing its view
words: cameras, view, third person, zoom, aim, shoulder, look, first person

A scene needs one `Camera` with `primary bool 1`. `BEHAVIOR third_person_camera` on it, at the root, follows the first character from behind; its keys are `distance`,
`height`, `shoulder`, `pitch_min`, `pitch_max`, `target` (an entity's id). Walls pull it in. A camera without it stands still, or moves by a script of yours.

Scripts steer it with `engine.camera`: `engine.camera.set_distance`, `engine.camera.turn`, `engine.camera.set_target`. `engine.camera.forward` is the way it looks along the ground.
`viewport_capture` shows the editor's own view while editing and the game's in Play. `camera_focus` moves only the editor's.

```lua Assets/Scripts/Zoom.lua
local Zoom = { properties = { near_by = 2.0 } }

function Zoom:start()
  self.normal = engine.camera.active() and engine.camera.distance() or nil
end

function Zoom:tick(dt)
  if not self.normal then return end
  engine.camera.set_distance(engine.input.held("Interact") and self.near_by or self.normal)
end

return Zoom
```

## animation
Clips, and the graph that chooses between them
words: animations, animate, animator, clip, clips, graph, animgraph, state, states, blend, transition, skeleton, pose, anim

An `Animator` plays a clip of its entity's model. `Entity:play` in a script changes to another clip. For anything with states use an animation graph: a text file whose states
name clips and whose transitions say when to go on.

`param speed float 0 from character.speed` is fed by a `character_mover`; others are set by scripts with `Entity:set_param` and `Entity:trigger`. `Entity:anim_state` reads the state.
Write a graph with `script_write`, after `script_check` with `"model"`: that names the clips the model does not have. Give it to the Animator with `asset_assign`.
`asset_info` of a graph lists what is in it. The clips of the templates' model are in the Animation panel of the editor.

```text Assets/Animation/Walker.animgraph
ENGINE_ANIMGRAPH 1
param speed float 0 from character.speed
param wave trigger
blend 0.2
start idle
state idle clip "Idle_Loop"
state walk clip "Walk_Loop"
state wave clip "Interact" loop 0
transition idle walk when speed > 0.3
transition walk idle when speed <= 0.3
transition idle wave when wave
transition wave idle exit_ratio 0.95
```

## effects
Particles: smoke, sparks, dust
words: effect, particle, particles, smoke, fire, sparks, dust, emitter

An effect is a text file `*.effect`; every key may be left out. An entity shows it with a `Particle Emitter`: by itself with `auto_play bool 1`, or once when a script calls
`Entity:fire_effect`. Effects are only seen: they touch nothing and light nothing.

No tool writes an effect file. Write it into the project's `Assets` folder; an open editor sees it after a person presses **Rescan** in the Asset Browser. Then
`entity_create` with `COMPONENT Particle Emitter`, and `asset_assign`.
Pairs are least and most. `size` and `color` go by the particle's life, from 0 to 1.

```text Assets/effects/smoke.effect
ENGINE_EFFECT 1
duration 2
rate 20
lifetime 1 2
speed 0.3 0.8
cone 15
acceleration 0 0.4 0
size 0 0.1 1 0.6
color 0 0.6 0.6 0.6 0.5 1 0.6 0.6 0.6 0
blend alpha
```

## materials
How a surface looks
words: material, colour, color, texture, textures, shiny, metal, glass, transparent, roughness

For one plain colour set `color`, `roughness` and `metallic` of the `Mesh Renderer`. A material is a file that many things share: `material_create`, then `asset_assign`,
with `slot` for one part of a model. `material_set` changes it wherever it is used, not during Play.

Its lines: `base_color r g b a`, `metallic`, `roughness`, `emissive r g b` with `emissive_strength`, `alpha_mode` (`opaque`, `mask` or `blend`), `uv_scale`, and the pictures `base_color_map`,
`normal_map` and others, each `<id> "<path>"`. Colours go from 0 to 1. `assets_list` with the type `texture` gives the ids.

```mcp
material_create {"name": "Oak", "text": "base_color 0.45 0.3 0.18 1\nroughness 0.7\n"}
asset_assign {"entity": 31, "asset": "materials/Oak.material"}
```

## models
Bringing in a model or a picture
words: model, import, importing, glb, gltf, obj, fbx, asset, assets, rescan, folder, folders, blender, furniture, png, jpg

No MCP tool brings a file in. Copy it into the project's `Assets` folder; an open editor sees it after a person presses **Rescan** in the Asset Browser. A person can also drop the
file on the editor's window. Models are `.glb` (also with a skeleton and clips) or `.obj`, pictures `.png`, `.jpg`, `.tga` or `.hdr`; at most 64 MB each.

`assets_list` then names it (a model's type is `mesh`), `asset_info` tells what is in it, and `asset_assign` puts it on an entity. A model has no collision of its own: add a `Collider` (topic `physics`).
A character's model must look along its +Z. The `.meta` file beside each asset has the id that scenes use: move both together.

```mcp
assets_list {"type": "mesh"}
asset_info {"asset": "models/rock.obj"}
asset_assign {"entity": 32, "asset": "models/rock.obj"}
```

## lights
Sun, lamps, shadows and the sky
words: light, lamp, lamps, sun, sunlight, shadow, shadows, sky, skybox, bright, brightness, dark, darkness, night, exposure, environment

A `Light` has `type choice` 0 directional (the sun; `intensity` in lux), 1 point or 2 spot (both in lumens, as far as `range`). Directional and spot lights shine along their -Z.
`cast_shadows bool 1` lets one cast shadows.

One entity has the `Environment`: the sky (`sky_color`, `horizon_color`), its light from all around (`intensity`), and `ev100`, how much light the picture is made for: about 15 for a sunny day, 6 for a
lit room. At 15 a lamp of 800 lumens is not seen.

Scripts cannot change a light. To switch a lamp off, move it out of reach, as here; the entity has the light and no mesh. `Interact` must be named in `Game.project` (topic `input`).

```mcp
entity_create {"name": "Lamp", "position": [0, 3, -2], "mesh": "none", "components": ["COMPONENT Light\ntype choice 1\nintensity number 800\nrange number 8\n"]}
```

```lua Assets/Scripts/Lamp.lua
local Lamp = { properties = { reach = 4.0 } }

function Lamp:start()
  self.place = self.entity.position
  self.on = true
end

function Lamp:tick(dt)
  local who = engine.game.controlled()
  if who and engine.input.pressed("Interact") and (who.world_position - self.place):length() < self.reach then
    self.on = not self.on
    self.entity.position = self.on and self.place or self.place + Vec3(0, -500, 0)
  end
end

return Lamp
```

## rules
Points, winning and losing, messages, the next scene
words: rule, score, points, win, lose, goal, message, hud, text, health, damage, time

A scene runs a game when an entity has the behavior `game_mode`, `player`, `character_mover` or `third_person_camera`. Then scripts have `engine.game`: `engine.game.add_score`,
`engine.game.announce` (a line on the screen), `engine.game.win`, `engine.game.lose`, `engine.game.phase`, `engine.game.load_scene`. In a scene without a game all but
`engine.game.active` are errors.

`BEHAVIOR health` with `max 50` lets a thing be hurt with `Entity:damage`; its script gets `on_damage` and `on_death`. `game_state` shows the score, the phase and `last_event`,
the last message.

```lua Assets/Scripts/Treasure.lua
local Treasure = { properties = { points = 100, reach = 1.5 } }

function Treasure:tick(dt)
  local who = engine.game.controlled()
  if self.taken or not who then return end
  if (who.world_position - self.entity.world_position):length() < self.reach then
    self.taken = true
    engine.game.add_score(math.floor(self.points), "Treasure!")
    engine.game.win()
    self.entity:destroy()
  end
end

return Treasure
```

## behaviors
Ready-made rules: lifts, health, targets, breaking
words: behavior, behaviour, behaviours, built-in, ready-made, mover, lift, elevator, platform, platforms, target, breakable, impact_damage, bonus_zone, game_mode, character_mover, third_person_camera

A behavior is a rule of the engine that an entity has, with numbers: `BEHAVIOR <type>` and lines of `<key> <number>`; a key left out has its default. They work in a scene that runs a
game (topic `rules`). `issues` of `game_state` says what is wrong with one.

- `mover`: a kinematic body goes from `ax`, `ay`, `az` to `bx`, `by`, `bz` and back, at `speed`. They are places in the world; one left out is where it stands.
- `health` (`max`): `Entity:damage` and shots hurt it; with none left it is removed.
- `impact_damage` (`min_speed`, `scale`): hard hits hurt it too. Its collider needs `events bool 1`.
- `target` (`points`), with `health`: when every one is destroyed the game is won.
- `breakable` (`shards`), with `health`: breaks into pieces that look like the entity with `shard`; without one there are none.
- `bonus_zone` (`points`): a sensor that gives points once for each dynamic body that comes in, the player's excepted.
- `game_mode` (`time_limit`): a clock; the game is lost when it runs out.
- `character_mover` and `third_person_camera`: topics `characters` and `camera`. Weapons, pickups, enemies: topic `shooter`.

A door or a drawer that somebody opens is a script (topic `scripts`).

```mcp
entity_create {"name": "Lift", "position": [-8, 0.2, -8], "components": ["COMPONENT Transform\nscale vector 2 0.2 2\n", "COMPONENT Rigid Body\nkind choice 1\n", "COMPONENT Collider\nshape choice 1\n", "BEHAVIOR mover\nby 3.2\nspeed 1\n"]}
```

## shooter
First-person shooting: weapon, pickups, enemies, hordes
words: shoot, shooting, weapon, weapons, gun, ammo, bullet, bullets, pickup, pickups, enemy, enemies, zombie, zombies, horde, hordes, first person shooter, weapon_view, muzzle_effect, impact_effect, footstep_effect, dust_effect, shard, horde_spawner, horde_target, horde_navigation, horde_spawn_effect, horde_hit_effect, horde_death_effect

These behaviors go with the first-person `player`. A `character_mover` has no use of `weapon` and collects no `pickup`: for it, write a script like the one of topic `rules`.

- `player` (`walk_speed`, `jump_speed`): a root entity with a dynamic or kinematic body and a capsule; a `Camera` under it is its eyes.
- `weapon` (`damage`, `magazine`, `range`) on the same entity: `Fire` and `Reload`. `weapon_view`: the gun that is seen, under the camera.
- `pickup` (`ammo`, `time`): a sensor; touched by the player it gives these and is gone. Both colliders need `events bool 1`.
- `enemy` (`walk_speed`, `ax`, `az`, `bx`, `bz`): walks between two places, on a kinematic body. It does not attack.
- `horde_spawner` (`rate`, `max_alive`): a crowd that finds its way to the player or to each `horde_target` and hurts it; `horde_navigation` once, for large levels. In Lua: `engine.horde`.
- Entities whose `Particle Emitter` the rules fire: `muzzle_effect`, `impact_effect`, `footstep_effect`, `dust_effect`, `horde_spawn_effect`, `horde_hit_effect`, `horde_death_effect`. `shard`: the look of a `breakable`'s pieces.

The template Physics Shooter has most of them at work.

```mcp
entity_create {"name": "Barrel", "position": [8, 0.5, -8], "components": ["COMPONENT Collider\nshape choice 1\n", "BEHAVIOR health\nmax 30\n", "BEHAVIOR target\npoints 50\n"]}
```

## tests
Script tests: say what must stay true
words: test, testing, expect, check, verify, regression

A test is text in `Tests/*.test`: a scene, input by ticks, and what must then be true. `tests_run` plays them in the open editor, `engine_player.exe --test .` without it. A failure names the file, the line,
the tick, what was expected and what there was. An error in a script fails a test too. `tests_run` stops after about two seconds: while its answer has a `next_cursor`, call it again with that as `cursor`.

They play the files **as saved**: `scene_save` first. `within 130 ticks` waits for something; `tick 1-60:` means on every one of these ticks. `script <field>` reads what a script keeps in
`self`; let a script work out into a field what is hard to say in a line.
No tool writes a test: write the file.

```text Tests/door.test
test "E opens the door, and it stays open"
tick 1-20: hold MoveRight
tick 30: expect "Door" script open is no
tick 40: press Interact
tick 40: expect "Door" script open is yes
tick 40: expect "Door" y above 3 within 90 ticks
tick 200-260: expect "Door" y above 3
```

## headless
Playing without a window, for a check or a picture
words: command, command line, terminal, json, picture, screenshot, input file, without window, engine_player

`engine_player.exe --headless <folder>` plays the saved project for `--ticks` ticks, 60 a second, much faster than real time, and writes the game's state as JSON. `--input` gives the keys, `--capture` a
picture of the last tick, `--scene` another scene, `--state-every` a line of state every so many ticks. The same files give the same JSON.

`--capture-ui` puts the player's HUD into the picture, `--capture-touch` a phone's buttons instead, `--capture-size 1280x720` gives it another size. The input may hold expect lines too, written as in a script test: one that is not met ends the run with exit code 1.
The exit code is 0 even when a script failed: look at `script_error_count`, `issues` and `content_problems`.
Never leave out `--headless` or `--test`: a window would open. In PowerShell the `|` makes it wait.

```text Saved/input.txt
tick 1-60: hold MoveForward
tick 70: press Jump
```

```powershell
@PLAYER@ --headless . --input Saved/input.txt --ticks 120 --state Saved/state.json --capture Saved/picture.png | Out-Host
```

## packaging
Making the finished game
words: package, pack, export, build, release, exe, ship, publish, distribute, android, apk

`engine_editor.exe --package` makes a folder with the game's `.exe`, its `.pak` and what they need; it runs on a PC without the engine. It holds the start scene, the scenes a script names in `engine.game.load_scene`, those in
`package_scene` lines of `Game.project`, and the assets they use. Tests and guides stay out.

It takes the files as saved. It first says what the script checker found; the exit code is 0 all the same. An empty folder, or one it packaged into before.
The line `textures compressed` in `Game.project` makes textures take a quarter to a ninth of the graphics memory. The package then plays only on the kind of chip it was made for: `--textures bc` for PCs (without the switch too), `--textures astc` for phones; `--textures none` leaves them as they are.
In the editor a person does it with **File > Package Project...**; there is no MCP tool for it. An Android app is built from the engine's sources, not by this command.

```powershell
@EDITOR@ --package . Saved/Game | Out-Host
```

## undo
What can be taken back, and what cannot
words: redo, save, saving, saved, history, revert, take back, confirm, overwrite, unsaved

Each change to the scene or to a material's values is one undo step named `MCP: ...`; `undo` takes back the latest one, whoever made it, so look at `editor_status` first.

**Not undo steps:** `scene_save`, `script_write` and `material_create` write files, and `select` only selects. `script_write` over a script gives its `previous_text`: keep it if you may want it
back. `scene_save` saves everything unsaved in the scene, the person's changes too. What you change in the scene during Play is gone after `stop`.

`confirm: true` is needed to overwrite a script or another scene's file, and to open a scene over unsaved changes. Think before you give it: nobody else is asked.

```mcp
entity_create {"name": "Mistake"}
undo {}
```

## debugging
Finding out why something does not work
words: debug, bug, bugs, error, errors, wrong, broken, fix, problem, breakpoint, nil, crash

In this order:
1. `log_read`: script errors with file and line, and what `print` wrote.
2. `game_state` in Play: `script_errors`, `issues`, `content_problems`, and what each script's properties hold.
3. `scripts_check`: misspelled names, which Lua takes for `nil` without an error.
4. Is the script on an entity? `scene_entities` with `"component": "script"`. Is the game playing, and is the action named in `Game.project`?
5. Stop in the script: set `debug_breakpoints`, then `step` or `game_input`. The answer says where it stopped; `debug_variables` reads values, `debug_continue` goes on line by line. While it is stopped
   most changes are refused; `stop` ends it.

A condition compares one value with a constant: `self.open == true`.

```mcp
debug_breakpoints {"script": "Scripts/Goal.lua", "breakpoints": [{"line": 32}]}
play {}
debug_state {}
stop {}
debug_breakpoints {"script": "Scripts/Goal.lua", "breakpoints": []}
```

## speed
What scripts and assets cost
words: performance, slow, fast, cost, profile, profiler, optimise, optimize, memory, fps, budget, lag

`script_profile` lists the costliest scripts of the run, also after `stop`; `by` `callback` or `instance` looks closer. Count `instructions` to see whether a change helped: they repeat, time does not.
`editor_status` has the memory of the assets and the largest ones.

- Call `engine.find` once in `start` and keep what it gives; it goes through the whole scene.
- A script with nothing to do each tick should have no `tick`.
- Many equal things are one instance set (topic `instances`).
- All scripts of a tick together may run 20 million instructions, one call 10 million: past that it is stopped with an error.

```mcp
play {}
game_input {"hold": ["MoveForward"], "ticks": 120}
script_profile {"by": "callback", "sort": "instructions"}
stop {}
```

## instances
The same mesh many times: trees, chairs, walls
words: instance, instance set, many, copies, repeat, duplicate, forest, crowd

For many equal things that stand still, one entity with an `Instance Set` draws its mesh at each placement, far cheaper than an entity each. `collide choice` 0 none, 1 box, 2 hull, 3 mesh.
`instances_set` adds, changes and removes placements, relative to the entity; `instances_get` reads them and gives the `instance_revision` that a change or removal needs.

A placement has no name, script or body: what is opened, taken or pushed must be an entity. During play a script copies an entity with `engine.spawn`; the copy's scripts
start on the next tick, and `Entity:destroy` removes it.

```mcp
entity_create {"name": "Posts", "position": [6, 0.5, -4], "components": ["COMPONENT Instance Set\ncollide choice 1\n"]}
instances_set {"id": 37, "add": [{"position": [0, 0, 0]}, {"position": [0, 0, -2]}, {"position": [0, 0, -4], "rotation": [0, 45, 0]}]}
```

## reaching
The character file: how a character sits, reaches and puts its hands on things
words: character file, arm, arms, leg, legs, feet, reach, joints, mannequin, palm, no numbers

Without one a character still uses things, but its hands do not go to them, its feet are not set down and `interaction_preview` has no numbers. It is an `.object` file with a `character` line where a thing has its name, given to the character itself (`"objects/hero.object"` below).
It names joints of the character's model: `arm` and `leg` for the left side, `mirror` for the right. This one fits the Mannequin of the template; `asset_info` lists the clips of another model, and `script_check` with `"model"` names those that are missing.

A `reach` line has the heights of grips in metres that a clip is for, the hand that it uses, and when that touches. An action with `enter reach` leaves the clip to the height of its grip.

```text Assets/objects/hero.object
ENGINE_OBJECT 1
character "Hero"
upper_body "DEF-spine.001"
arm left "DEF-upper_arm.L" "DEF-forearm.L" "DEF-hand.L" bend -1 0 0 palm 0.032 0.092 0.005 fingers 0 1 0 faces 1 0 0
leg left "DEF-thigh.L" "DEF-shin.L" "DEF-foot.L" "DEF-toe.L" bend -1 0 0 stand "Idle_Loop"
mirror ".L" ".R"
reach low 0.00 to 0.70 "Crouch_Idle_Loop" left touch 0.40
reach mid 0.70 to 1.10 "PickUp_Table" left touch 0.28
reach high 1.10 to 1.60 "Interact" left touch 0.83
posture sitting camera 1.30 cone 110 pitch 70
```

```text Assets/objects/hero.object.meta
version = 1
id = 00000000000000c4
```

```mcp
asset_assign {"entity": 8, "asset": "objects/hero.object"}
```

## fitting
Making a usable thing over MCP, and fitting it to the body
words: fit, preview, previews, interactive object, grip, hinge point, reach the handle, usable, use an object, test an object

1. `script_write` the `.object` file (topics `interactions`, `seats`, `carrying`); a new one is made with its `.meta`. A mistake is named by its line.
2. `entity_create` with `"object"` places it: the entity with a key, and a child for each `part`. Give the children a place, a mesh, a `Collider` and, if they move, a kinematic `Rigid Body` with `entity_set`. What stands still are more children.
3. `interaction_preview` plays an action and shows it, in numbers too. `to_mend` says what is wrong: move the point in the file and ask again. Best is a grip 50 to 70 cm before the character, to the side of the hand that takes it.
4. `play`, `interaction_use`; it runs the ticks itself, from at most 10 m away. `interactions_list` says what can be done, and why not.
5. `script_write` a test, `"Tests/box.test"`: `tick 5: use "box" open`, `tick 5: expect object "box" lid is open within 400 ticks`. Then `scene_save`, `tests_run`.

Its component is `Interactive Object`, for `entity_set`: `key "chest"`, `state lid open` for what it starts with, `link light "switch" light` to follow another's state. Numbers need a character with a character file: topic `reaching`.
A door that swings at whoever opens it: stand beside its swing, and let go soon after the touch, `hand right handle from 0 to 0.5`. Never before it, or the door opens by itself: the file in `reaching` touches at 0.28 s for a grip 0.7 to 1.1 m high, at 0.40 s below and 0.83 s above; there let go at 0.6 and 1.0. To shut it, grip its edge.

```mcp
entity_create {"name": "Box", "object": "objects/box.object", "position": [-3, 0, 5]}
interaction_preview {"object": "box", "action": "open"}
play {}
interaction_use {"object": "box", "action": "open"}
stop {}
```

## mistakes
What goes wrong most often
words: mistake, common mistakes, pitfall, pitfalls, gotcha, advice, tips, rules of thumb, best practice

- **Guessing a name.** A field that does not exist is `nil`, not an error. Ask this guide, or run `script_check`. There is no `io` and no `os`.
- **Changing a part of a value.** `self.entity.position.y = 2` is an error: make a new `Vec3`, as below.
- **`.` for `:`** in `entity:destroy()`; functions of `engine` take the dot.
- **A script that is on no entity,** and an action that `Game.project` does not name.
- **A trigger with `events` off** on one of the two colliders (topic `triggers`).
- **Testing what is not saved:** `tests_run` and `engine_player.exe` play the saved files.
- **Changing a scene file while it is open** in the editor: the next save overwrites it.
- **Using an entity that is gone:** ask `Entity.valid` before.
- **A fraction where a whole number is needed:** `10 / 2` is one to Lua; write `10 // 2`.
- **Saying it works without having played it.**

```lua Assets/Scripts/Bob.lua
local Bob = { properties = { height = 0.2 } }

function Bob:start()
  self.rest = self.entity.position
end

function Bob:tick(dt)
  self.entity.position = self.rest + Vec3(0, math.sin(engine.time() * 2) * self.height, 0)
end

return Bob
```

## missing
What the engine does not have, so do not look for it
words: crouch, inventory, sound, audio, music, voice, menu, ui, button on screen, save game, savegame, load game, file, files, http, internet, prefab, video, navmesh, navigation, pathfinding, path

- **Sound:** none at all.
- **Things on the screen from scripts:** only a message, `engine.game.announce`. No buttons, pictures or menus.
- **Saved games:** scripts cannot write files or remember anything after the game ends. Between scenes nothing is carried over either.
- **Files, programs and the network** from scripts: none.
- **Crouching, and an inventory:** none. A character carries what is in its two hands (topic `carrying`). The behavior `pickup` is only for the first-person `player` (topic `shooter`).
- **Prefabs:** copy an entity that is in the scene with `engine.spawn`.
- **Ways round obstacles for one character:** none; only hordes find their way.
- **Tools for making models or pictures,** and an MCP tool that brings them in (topic `models`).
- **Lights and materials from scripts:** they cannot be changed during play (topic `lights` has a way round it).

Say so to the person instead of writing something that only looks like it works.

```lua Assets/Scripts/Note.lua
local Note = { properties = { text = "The key is under the mat" } }

function Note:tick(dt)
  if engine.input.pressed("Interact") then engine.game.announce(self.text) end
end

return Note
```
