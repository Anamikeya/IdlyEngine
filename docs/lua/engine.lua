---@meta
-- LuaLS type stubs for the engine's Lua API (docs/SCRIPTING.md tells what each does).
-- The bindings are in Engine/Scripting/src/script_runtime.cpp; the callbacks are `callback_names` in
-- Engine/Scripting/include/engine/scripting/script_types.h. This file is never run.
--
-- Tests/Scripting/script_stub_tests.cpp compares this file with the live bindings, both ways, so it cannot go stale.
-- It reads names from three kinds of line, each starting at column 0:
--   function engine.horde.spawn(...) end    declares `engine.horde.spawn` (`A:b(` declares `A.b`)
--   engine.horde = {}                        declares `engine.horde` (any `dotted.name =` assignment)
--   ---@field name type                     declares `<Class>.name`, when its `---@class` block is followed directly
--                                            by an assignment: `---@class Vec3` ... `Vec3 = {}` gives `Vec3.<field>`.
-- A `---@class` block followed by anything else (a blank line, a function) only describes a shape, such as
-- RaycastHit, and is not compared. Other `---@...` lines are free.
--
-- To add a binding: add a line of one of those kinds here. A new table under `engine` needs `engine.<name> = {}`;
-- a new usertype needs a class bound to its global, with its fields and methods. What is compared:
--   - every global that is not Lua's own (print, require, log, engine, Vec3, ...), and every key under it, recursively;
--   - for a usertype (a global made with new_usertype), every key of its values' metatable that is a plain name:
--     fields, properties and methods alike. sol2's own `new` is not compared;
--   - EngineScript: `entity`, `properties` and every callback in callback_names;
--   - the types (Milestone 13): each function is called with every kind of value its `@param`s do not name, and without
--     each required one, and must refuse; what it gives back, and each field, must be of its `@return` or `@field` type.
--
-- The script checker (Engine/Scripting/src/script_check.cpp) knows the engine from this file alone, which is built into
-- it. For it: a `@field` whose text begins with "Read only" cannot be assigned; a function has a `@param` for each of its
-- parameters, in their order; and the aliases engine.Action, Axis, ScriptName, AssetName, SceneName, ObjectKey,
-- ObjectAction, ObjectState and ObjectValue mark the texts that name something of the project.
--
-- Two things the bindings let pass, which are never meant, so the checker reports them: arguments after the last one are
-- ignored (types' constructors refuse them), and an optional argument of the wrong type counts as not given.

-- ---- Globals ---------------------------------------------------------------------------------------------------

--- Writes its arguments, separated by tabs, to the Message Log, with the script and line.
---@param ... any
function print(...) end

---@alias engine.ScriptName string

--- Another script, by package name, run once; returns what it returned (true when it returned nothing).
--- Errors in it become errors at the require.
---@param name engine.ScriptName Such as "/Game/Scripts/util".
---@return any
function require(name) end

---@class log
log = {}

--- Writes to the Message Log, as print does.
---@param ... any
function log.info(...) end

--- Writes a warning to the Message Log.
---@param ... any
function log.warn(...) end

-- ---- Values ----------------------------------------------------------------------------------------------------

--- A vector, a value: its fields cannot be assigned. `+ - * /` (by a number, which for `*` may also come first), unary
--- `-`, `==` and tostring work.
---@class Vec3
---@overload fun(): Vec3
---@overload fun(x: number, y: number, z: number): Vec3
---@operator add(Vec3): Vec3
---@operator sub(Vec3): Vec3
---@operator mul(number): Vec3
---@operator div(number): Vec3
---@operator unm: Vec3
---@field x number Read only.
---@field y number Read only.
---@field z number Read only.
Vec3 = {}

---@return number
function Vec3:length() end

--- This vector at length 1, or Vec3(0, 0, 0) for the zero vector.
---@return Vec3
function Vec3:normalized() end

---@param other Vec3
---@return number
function Vec3:dot(other) end

---@param other Vec3
---@return Vec3
function Vec3:cross(other) end

--- A color, a value: its fields cannot be assigned. `==` and tostring work.
---@class Color
---@overload fun(): Color
---@overload fun(r: number, g: number, b: number, a?: number): Color
---@field r number Read only.
---@field g number Read only.
---@field b number Read only.
---@field a number Read only; 1 unless given.
Color = {}

--- A rotation, a value. Euler angles are in degrees, as Details shows them (x, then y, then z).
--- `a * b` composes two rotations; `==` and tostring work.
---@class Quat
---@overload fun(): Quat
---@overload fun(x: number, y: number, z: number, w: number): Quat Normalized.
---@operator mul(Quat): Quat
---@field x number Read only.
---@field y number Read only.
---@field z number Read only.
---@field w number Read only.
Quat = {}

--- A rotation from Euler angles in degrees.
---@param x number
---@param y number
---@param z number
---@return Quat
function Quat.from_euler(x, y, z) end

--- A rotation of `degrees` about an axis; Quat() for a zero axis.
---@param axis Vec3
---@param degrees number
---@return Quat
function Quat.axis_angle(axis, degrees) end

--- Its Euler angles in degrees.
---@return Vec3
function Quat:euler() end

---@param v Vec3
---@return Vec3
function Quat:rotate(v) end

---@return Quat
function Quat:inverse() end

---@alias engine.AssetName string

--- An asset by package name. `==` and tostring work.
---@class Asset
---@overload fun(): Asset
---@overload fun(name: engine.AssetName): Asset
---@field name string Read only; "" for no asset.
Asset = {}

-- ---- Entities --------------------------------------------------------------------------------------------------

--- A handle to an entity. `Entity()` names none. Using one whose entity is gone is an error at that line, and
--- anything but `id` and `valid` needs a running game (Play or Simulate).
---@class Entity
---@overload fun(): Entity
---@field id integer Read only; 0 for no entity.
---@field name string Read only.
---@field valid boolean Read only: whether the entity is still there.
---@field parent Entity? Read only; nil at the root.
---@field position Vec3 Relative to its parent; can be set.
---@field rotation Quat Relative to its parent; can be set.
---@field scale Vec3 Relative to its parent; can be set.
---@field world_position Vec3 In the world; can be set.
---@field world_rotation Quat Read only.
---@field velocity Vec3? Its body's velocity, nil without a body; can be set on a body that moves.
---@field dynamic boolean Read only: it has a body that physics moves.
---@field health number? Read only; nil without a health behavior.
---@field script EngineScript? Read only: its own script instance, nil when it runs none or that one failed.
Entity = {}

--- Its children, in ID order.
---@return Entity[]
function Entity:children() end

--- Removes it and what is under it, at the end of the phase.
function Entity:destroy() end

--- A push in N·s at its position or a world point. False when it has no body that moves.
---@param impulse Vec3
---@param point? Vec3
---@return boolean
function Entity:apply_impulse(impulse, point) end

--- Crossfades its animator to a clip over `blend` seconds (0.2 by default). With `loop` false (Milestone 10) it plays
--- once and holds its last pose; it loops by default.
---@param clip string
---@param blend? number
---@param loop? boolean
function Entity:play(clip, blend, loop) end

--- Fires its particle emitter's effect once: at its position, upward, strength 1 by default.
---@param point? Vec3
---@param direction? Vec3
---@param strength? number
function Entity:fire_effect(point, direction, strength) end

--- Falls as its Ragdoll from the pose it is in.
function Entity:ragdoll() end

--- Sets a parameter of its Animator's animation graph (Milestone 11): a number for a float, a boolean for a bool.
--- Set in `tick` it acts on this tick's pose; in `late_tick`, on the next tick's. An unknown name, the wrong type, a
--- parameter its character feeds (`from character.*`) or a graph that could not be used is an error.
---@param name string
---@param value number|boolean
function Entity:set_param(name, value) end

--- Sets a trigger of its animation graph: it stays set until a transition uses it or the graph's next evaluation
--- ends. Set in `tick` it acts this tick; in `late_tick`, on the next tick, once.
---@param name string
function Entity:trigger(name) end

--- A parameter of its animation graph now, with this call's writes: a number for a float, a boolean for a bool or
--- trigger. nil only for an entity spawned since the last frame, until a frame binds its animator.
---@param name string
---@return number|boolean|nil
function Entity:param(name) end

--- The state its animation graph is in or fading into; "" while a clip `play` started holds the animator, nil until
--- a frame binds the animator of an entity spawned since the last one.
---@return string?
function Entity:anim_state() end

---@alias engine.ObjectState string
---@alias engine.ObjectValue string

--- What a state of this interactive object is now (Milestone 14; docs/INTERACTIONS.md): "open". Also of a character whose
--- file has states. An entity without an object file, or a state its file does not have, is an error.
---@param name engine.ObjectState
---@return string
function Entity:object_state(name) end

--- Gives a state of this interactive object another value, now; states that follow it change too, and on_object_state comes at
--- the end of the tick. Its parts take their poses' time, and it goes back by itself when somebody stands in their way for two
--- seconds. With `at_once` they are there now, whoever is in the way. Whether an action's conditions hold is not asked. An
--- entity without an object file, a state or a value its file does not have is an error.
---@param name engine.ObjectState
---@param value engine.ObjectValue
---@param at_once? boolean
function Entity:set_object_state(name, value, at_once) end

--- Hurts it through the game's rules, at its position: needs a health behavior.
---@param amount number
function Entity:damage(amount) end

-- ---- engine ----------------------------------------------------------------------------------------------------

---@class engine
engine = {}

--- The first entity, by ID, with this name, or nil. Keep the result: finding looks through the scene.
---@param name string
---@return Entity?
function engine.find(name) end

--- A copy of the entity and what is under it, at the root, at its place unless given; its scripts start next tick.
--- A copied interactive object has no key, and its links to objects copied with it are dropped.
---@param entity Entity
---@param position? Vec3
---@param rotation? Quat
---@return Entity
function engine.spawn(entity, position, rotation) end

--- What engine.raycast hits.
---@class RaycastHit
---@field entity Entity? nil for a collider of no entity, such as debris. For a piece of an instance set: the set.
---@field point Vec3
---@field normal Vec3
---@field distance number

--- The first collider along the ray, within `distance` metres (1000 by default), or nil.
---@param origin Vec3
---@param direction Vec3
---@param distance? number
---@param ignore? Entity
---@return RaycastHit?
function engine.raycast(origin, direction, distance, ignore) end

--- Fixed steps since Play began.
---@return integer
function engine.ticks() end

--- Seconds since Play began: ticks times the fixed step.
---@return number
function engine.time() end

---@alias engine.Action "MoveForward"|"MoveBack"|"MoveLeft"|"MoveRight"|"Jump"|"Sprint"|"Fire"|"Reload"|"Interact"|"InteractNext"|"PutDown"|"Shoulder"|string

---@alias engine.Axis "move_x"|"move_y"|"look_x"|"look_y"|string

--- Input by action or axis, only while the game has the mouse. The names are the game's own (Game.project's
--- input_action and input_axis lines, docs/PLAYER.md) and the fixed actions above. Unknown names are an error.
---@class engine.input
engine.input = {}

---@param action engine.Action
---@return boolean
function engine.input.held(action) end

--- The same as held.
---@param action engine.Action
---@return boolean
function engine.input.down(action) end

--- Pressed during this tick.
---@param action engine.Action
---@return boolean
function engine.input.pressed(action) end

--- An axis's value this tick: keys, buttons, sticks and triggers give -1 to 1, mouse movement adds its movement in
--- device units since the previous tick (each movement is seen by one tick only, however many frames or ticks there
--- are). move_x and move_y also come from the move actions.
---@param name engine.Axis
---@return number
function engine.input.axis(name) end

--- The game's rules, when the scene runs a game (an entity has a game_mode or player behavior). Without one, all but
--- active() are an error.
---@class engine.game
engine.game = {}

---@return boolean
function engine.game.active() end

---@return integer
function engine.game.score() end

---@param points integer
---@param message? string
function engine.game.add_score(points, message) end

---@param message string
function engine.game.announce(message) end

--- Seconds left; `math.huge` in a game of characters alone, which has no time limit.
---@return number
function engine.game.time_left() end

---@param seconds number
function engine.game.add_time(seconds) end

---@param rounds integer
function engine.game.give_ammo(rounds) end

---@return integer
function engine.game.targets_left() end

--- The targets still standing, in ID order.
---@return Entity[]
function engine.game.targets() end

---@return Entity?
function engine.game.player() end

--- The entity the person plays (Milestone 14): the built-in game's `player`, else what the third-person camera follows.
--- nil when the scene has neither, or once it is gone.
---@return Entity?
function engine.game.controlled() end

---@return "ready"|"playing"|"paused"|"won"|"lost"
function engine.game.phase() end

function engine.game.win() end

function engine.game.lose() end

---@alias engine.SceneName string

--- Goes on in another scene of the project when this tick ends: a scene file relative to the project, `/`-separated.
---@param scene engine.SceneName Such as "levels/two.scene".
function engine.game.load_scene(scene) end

--- What characters do with the interactive things of the scene (Milestone 14; docs/INTERACTIONS.md): entities with an INTERACT
--- record that names an .object file. An actor is a character: engine.game.controlled(), or any with a character_mover.
--- What cannot be done now is an answer; a mistake is an error that says what there is: an entity that is no character or no such
--- thing, an action its file does not have.
---@class engine.interact
engine.interact = {}

---@alias engine.ObjectKey string
---@alias engine.ObjectAction string

--- Whether engine.interact.use would begin it now; when not, the reason and what is missing. Changes nothing.
---@param actor Entity
---@param object Entity
---@param action engine.ObjectAction As its object file names it: "open".
---@return boolean
---@return "unavailable"|"not_clear"|"in_use"|"busy"|"hands_full"|"no_room"|"too_far"|nil
---@return string? The same for whoever writes the script: "It cannot be done now: 'open' needs lock unlocked, and it is locked".
function engine.interact.can(actor, object, action) end

--- Has the character do it: walk there, and all that follows, over many ticks. Asked for in `tick` it begins in this tick, in
--- `late_tick` or a callback in the next. Gives whether it was begun, else why not, as `can` does. How it goes on: `current`, and
--- on_interact on the object's script.
---@param actor Entity
---@param object Entity
---@param action engine.ObjectAction
---@return boolean
---@return "unavailable"|"not_clear"|"in_use"|"busy"|"hands_full"|"no_room"|"too_far"|nil
---@return string?
function engine.interact.use(actor, object, action) end

--- Ends what the character does, with the body and the hands: they get up, or stop where they are. That takes a moment. False when
--- they did nothing.
---@param actor Entity
---@return boolean
function engine.interact.cancel(actor) end

--- What a character does now.
---@class Interaction
---@field object Entity? nil once it is gone.
---@field action string Of its file. An action that comes first, such as pulling the chair out, has its own turn here.
---@field step "approach"|"align"|"enter"|"loop"|"leave" Walks there, turns to it, does it, stays, comes away.
---@field posture string "standing", "sitting"...
---@field leaving boolean It was asked to end.

--- What the character does now with the body, or with the hands meanwhile; without `channel` what was begun last. nil: nothing.
---@param actor Entity
---@param channel? "body"|"hands"
---@return Interaction?
function engine.interact.current(actor, channel) end

--- The thing a press of the played character would be for: it is outlined, and the list is about it.
---@return Entity?
function engine.interact.target() end

--- What the character has in a hand; without `hand` what was taken last.
---@param actor Entity
---@param hand? "left"|"right"
---@return Entity?
function engine.interact.held(actor, hand) end

--- The interactive object with this key, the name its INTERACT record gives it.
---@param key engine.ObjectKey
---@return Entity?
function engine.interact.find(key) end

--- Turns the played character's choice off, its outline and its list, for a conversation or a menu. Presses are the scripts' then.
--- It stays off until each reason given here was given to `resume`, or the scene ends.
---@param reason string Such as "talking".
function engine.interact.suspend(reason) end

---@param reason string As `suspend` had it.
function engine.interact.resume(reason) end

--- Hordes (Milestone 9), when the scene has a horde_spawner. Without one, all but active() are an error.
---@class engine.horde
engine.horde = {}

---@return boolean
function engine.horde.active() end

--- Agents alive now.
---@return integer
function engine.horde.count() end

--- Agents killed since the run began.
---@return integer
function engine.horde.kills() end

--- Spawns `count` agents (1 by default) from a spawner now, at its points; how many came. A horde holds at most 4,096
--- agents: past that, fewer come than asked (none once it is full), and the run's issues say so once.
---@param spawner Entity
---@param count? integer
---@return integer
function engine.horde.spawn(spawner, count) end

--- Whether a spawner spawns by itself, at its rate.
---@param spawner Entity
---@param on boolean
function engine.horde.set_spawning(spawner, on) end

--- Hurts every agent within `radius` metres of a point, scored as shots are; how many died.
---@param point Vec3
---@param radius number
---@param amount number
---@return integer
function engine.horde.damage(point, radius, amount) end

--- Every agent dies now.
function engine.horde.kill_all() end

--- Characters (Milestone 10): entities with a character_mover behavior. Any other entity is an error.
---@class engine.character
engine.character = {}

--- The horizontal velocity it should go at in the next tick, in m/s along world X and Z, in place of the input. Call
--- it every tick it should keep going; it accelerates there at its `acceleration`.
---@param character Entity
---@param x number
---@param z number
function engine.character.move(character, x, z) end

--- A jump press for the next tick: it jumps when on the ground, or within its coyote time of leaving it, or on landing
--- within its jump buffer.
---@param character Entity
function engine.character.jump(character) end

--- Whether it stood on walkable ground at the end of the last tick.
---@param character Entity
---@return boolean
function engine.character.grounded(character) end

--- Its velocity after the last tick, m/s.
---@param character Entity
---@return Vec3
function engine.character.velocity(character) end

--- The third-person camera (Milestone 11): the entity with a third_person_camera behavior, when it has something to
--- follow. Without one, all but active() are an error. Angles are in degrees: yaw about +Y (0 looks down -Z, 90 down
--- -X), pitch up from level. Changes act at once on the camera's angles and settings; its next tick moves the camera.
---@class engine.camera
engine.camera = {}

---@return boolean
function engine.camera.active() end

--- The camera entity; nil once it is gone.
---@return Entity?
function engine.camera.entity() end

--- What it follows; nil once that is gone (the camera then stays where it was).
---@return Entity?
function engine.camera.target() end

--- Follows another entity from the next tick; the pivot glides there at the camera's follow_rate (before the camera's
--- first tick it starts there). The camera itself, or an entity under it, is an error.
---@param target Entity
function engine.camera.set_target(target) end

--- Degrees about +Y.
---@return number
function engine.camera.yaw() end

--- Degrees up from level, within the camera's pitch_min and pitch_max.
---@return number
function engine.camera.pitch() end

--- Turns by these degrees (positive yaw to the left, positive pitch up), the pitch kept within its limits. As a look
--- does, it stops the drift behind the target for the camera's recenter_delay.
---@param yaw number
---@param pitch number
function engine.camera.turn(yaw, pitch) end

--- Looks along these angles in degrees, the pitch kept within its limits.
---@param yaw number
---@param pitch number
function engine.camera.set_angles(yaw, pitch) end

--- Over the other shoulder, as the Shoulder action does.
function engine.camera.switch_shoulder() end

--- 1 over the right shoulder, -1 over the left.
---@return integer
function engine.camera.side() end

--- The arm's length when nothing is in the way, m.
---@return number
function engine.camera.distance() end

--- A new arm length, m, 0 to 1000 (an aim zoom): shorter is pulled in on the next tick, longer eases out.
---@param metres number
function engine.camera.set_distance(metres) end

--- Where the camera looks, flattened onto the ground: a unit Vec3 along its yaw.
---@return Vec3
function engine.camera.forward() end

--- Where its last tick put the camera; before its first, where the camera entity is.
---@return Vec3
function engine.camera.position() end

-- ---- Scripts ---------------------------------------------------------------------------------------------------

---@alias PropertyValue number|boolean|string|Vec3|Color|Entity|Asset

--- What a script returns: its class. Annotate yours as `---@class Gate : EngineScript` to get these.
--- Every function is optional; the engine calls them on each instance, `self`, in the order of entity IDs.
---@class EngineScript
---@field entity Entity The entity this instance runs on (on `self`).
---@field properties? table<string, PropertyValue> Names and defaults; the default's type is the property's type.
EngineScript = {}

--- Once, on the first tick the instance runs.
function EngineScript:start() end

--- Every fixed step, before physics.
---@param dt number The step in seconds.
function EngineScript:tick(dt) end

--- Every fixed step, after physics and the game's rules.
---@param dt number
function EngineScript:late_tick(dt) end

--- A collider of this entity hit another hard enough to report (colliders with Events on).
---@param other Entity
---@param speed number
---@param point Vec3
---@param normal Vec3
function EngineScript:on_hit(other, speed, point, normal) end

--- Another entity's collider entered this entity's sensor, or this one entered another's.
---@param other Entity
function EngineScript:on_trigger_enter(other) end

---@param other Entity
function EngineScript:on_trigger_exit(other) end

--- This entity's health was hurt.
---@param amount number
---@param cause "weapon"|"impact"|"script"|"horde"
---@param point Vec3
function EngineScript:on_damage(amount, cause, point) end

--- Its health ran out. The entity may already be gone.
function EngineScript:on_death() end

--- Its animation crossed a clip event.
---@param name string
---@param point Vec3
function EngineScript:on_clip_event(name, point) end

--- A character does something with this interactive object (Milestone 14): "begin", for what one stays in "loop" once they are
--- there, then "end" when it is over and was done, or "cancelled" when it was not. Every "begin" gets one of the two. Done is what
--- has changed its states, taken or put down its thing: broken off after that it still ends with "end".
---@param action string As its object file names it.
---@param phase "begin"|"loop"|"end"|"cancelled"
---@param actor Entity The character; it may be gone by then (`actor.valid`).
function EngineScript:on_interact(action, phase, actor) end

--- A state of this interactive object, or character, has changed, whoever changed it. Not for the values it starts with, nor
--- for those a saved game puts back.
---@param name string
---@param value string
---@param before string
function EngineScript:on_object_state(name, value, before) end

--- Play is stopping.
function EngineScript:on_stop() end
