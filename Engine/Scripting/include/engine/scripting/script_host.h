#pragma once

// What scripts can do to the world they run in (Milestone 6, D5). The runtime binds it as the `engine` table and the
// methods of entity handles; a host implements it over a scene, its physics and its game (script_world.h), and tests
// can implement it over anything. Every call comes from a script, on the runtime's thread, during a call the host
// made. A call that cannot be carried out throws std::runtime_error with a message for the script's author: the runtime
// turns it into a Lua error at the line that made it.

#include <engine/scripting/script_types.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::scripting {

struct LocalTransform {
	Vector3 position;
	Quaternion rotation;
	Vector3 scale{1, 1, 1};
};

struct RayHit {
	EntityId entity = 0; // 0: something that is no entity, such as a piece of debris.
	Vector3 point;
	Vector3 normal;
	double distance = 0;
};

// A parameter of an animation graph as scripts read it (Milestone 11): a number, or a bool or trigger as true or false.
struct GraphParamValue {
	bool boolean = false; // A bool or trigger: `value` is 0 or 1.
	double value = 0;
};

// What a character may do with a thing, or why not (Milestone 14, slice 4).
struct InteractAnswer {
	bool ok = true;
	std::string reason; // "in_use", "unavailable"...: a word of a fixed list, empty when ok.
	std::string text;   // Why, for whoever writes the script; empty when ok.
};
// What a character does now.
struct InteractNow {
	EntityId object = 0;
	std::string action, step, posture; // "sit", "loop", "sitting".
	bool leaving = false;              // It is on its way out of it.
};

class ScriptHost {
public:
	virtual ~ScriptHost() = default;

	// ---- Entities. Those that do not exist throw, except exists() ----
	[[nodiscard]] virtual bool exists(EntityId entity) const = 0;
	[[nodiscard]] virtual std::string name(EntityId entity) const = 0;
	// The first entity, by ID, with this name; 0 when there is none.
	[[nodiscard]] virtual EntityId find(std::string_view name) const = 0;
	[[nodiscard]] virtual EntityId parent(EntityId entity) const = 0;
	[[nodiscard]] virtual std::vector<EntityId> children(EntityId entity) const = 0; // Ascending.
	// Local to the parent. A change shows at once to scripts and reaches the scene when the host next applies them.
	[[nodiscard]] virtual LocalTransform local(EntityId entity) const = 0;
	virtual void set_local(EntityId entity, const LocalTransform& transform) = 0;
	[[nodiscard]] virtual Vector3 world_position(EntityId entity) const = 0;
	[[nodiscard]] virtual Quaternion world_rotation(EntityId entity) const = 0;
	virtual void set_world_position(EntityId entity, const Vector3& position) = 0;
	// A copy of the entity and what is under it, at the root, placed there. Its scripts start on the next tick.
	virtual EntityId spawn(EntityId original, const Vector3& position, const Quaternion& rotation) = 0;
	virtual void destroy(EntityId entity) = 0;

	// ---- Physics ----
	[[nodiscard]] virtual std::optional<RayHit> raycast(const Vector3& origin, const Vector3& direction, double distance, EntityId ignore) const = 0;
	// False when the entity has no body that moves.
	virtual bool apply_impulse(EntityId entity, const Vector3& impulse, const Vector3& point) = 0;
	[[nodiscard]] virtual std::optional<Vector3> velocity(EntityId entity) const = 0;
	virtual bool set_velocity(EntityId entity, const Vector3& velocity) = 0;
	// Its body is moved by physics (not static, not kinematic).
	[[nodiscard]] virtual bool is_dynamic(EntityId entity) const = 0;

	// ---- Input: actions and axes by name ("Fire", "Interact", "move_x"), never devices. Unknown names throw ----
	// The game's own (Game.project's input_action and input_axis, Milestone 10) and the fixed actions.
	[[nodiscard]] virtual bool held(std::string_view action) const = 0;
	[[nodiscard]] virtual bool pressed(std::string_view action) const = 0;
	[[nodiscard]] virtual double axis(std::string_view name) const = 0;

	// ---- Animation, effects and ragdolls: visual, carried out by the host after the call ----
	// `loop` false plays the clip once and holds its last pose.
	virtual void play_clip(EntityId entity, std::string_view clip, double blend_seconds, bool loop) = 0;
	// Fires the effect of the entity's particle emitter at a point along a direction.
	virtual void fire_effect(EntityId entity, const Vector3& point, const Vector3& direction, double strength) = 0;
	virtual void ragdoll(EntityId entity) = 0;

	// ---- Animation graphs (Milestone 11): an entity whose Animator has a graph. Any other entity throws ----
	// Writes are carried out by the host after the call that made them: one made in tick() acts on this tick's pose, one
	// made in late_tick() on the next tick's. A name the graph does not have, a value of the wrong type, a parameter a
	// character feeds, or a graph that could not be used throws; on an animator not bound yet (an entity spawned since
	// the last frame) the write waits for it.
	virtual void set_graph_param(EntityId entity, std::string_view name, double value) = 0; // A float parameter.
	virtual void set_graph_param(EntityId entity, std::string_view name, bool value) = 0;   // A bool parameter.
	virtual void graph_trigger(EntityId entity, std::string_view name) = 0;
	// A parameter's value now, with the writes of this call that are not carried out yet; nullopt until the animator is
	// bound.
	[[nodiscard]] virtual std::optional<GraphParamValue> graph_param(EntityId entity, std::string_view name) const = 0;
	// The state the graph is in or fading into: empty while a clip Entity:play started holds it; nullopt until the
	// animator is bound.
	[[nodiscard]] virtual std::optional<std::string> graph_state(EntityId entity) const = 0;

	// ---- The game's rules, when the scene runs a game (game_mode or player). Without one they throw ----
	[[nodiscard]] virtual bool has_game() const = 0;
	[[nodiscard]] virtual int score() const = 0;
	virtual void add_score(int points, std::string_view message) = 0;
	virtual void announce(std::string_view message) = 0;
	// Hurts an entity with health as a hit would; its death is reported to scripts like any other.
	virtual void damage(EntityId entity, double amount, const Vector3& point) = 0;
	[[nodiscard]] virtual std::optional<double> health(EntityId entity) const = 0;
	[[nodiscard]] virtual double time_left() const = 0;
	virtual void add_time(double seconds) = 0;
	virtual void give_ammo(int rounds) = 0;
	[[nodiscard]] virtual int targets_left() const = 0;
	// The targets still standing, ascending: not destroyed and not fallen into a ragdoll.
	[[nodiscard]] virtual std::vector<EntityId> targets() const = 0;
	[[nodiscard]] virtual EntityId player() const = 0;
	// The entity the person plays (Milestone 14): the player, else what the third-person camera follows, else 0.
	[[nodiscard]] virtual EntityId controlled() const = 0;
	[[nodiscard]] virtual std::string phase() const = 0; // "ready", "playing", "paused", "won", "lost".
	virtual void win() = 0;
	virtual void lose() = 0;

	// ---- Interactions (Milestone 14, slice 4): what characters do with the things that have an object file. A mistake throws and
	// says what would work: an entity that is no character or no such thing, an action, state or value its file does not have.
	// What is only not possible now is an answer. In a scene without such things target, held, current and find give nothing ----
	[[nodiscard]] virtual InteractAnswer interact_can(EntityId actor, EntityId object, std::string_view action) = 0;
	virtual InteractAnswer interact_use(EntityId actor, EntityId object, std::string_view action) = 0;
	// Ends what the character does, body and hands; false when it did nothing.
	virtual bool interact_cancel(EntityId actor) = 0;
	// `channel`: "body" or "hands"; empty: what was begun last.
	[[nodiscard]] virtual std::optional<InteractNow> interact_current(EntityId actor, std::string_view channel) = 0;
	[[nodiscard]] virtual EntityId interact_target() const = 0; // What a press of the played character would be for; 0: nothing.
	// `hand`: "left" or "right"; empty: what was taken last. 0: nothing.
	[[nodiscard]] virtual EntityId interact_held(EntityId actor, std::string_view hand) = 0;
	virtual void interact_suspend(std::string_view reason) = 0; // The played character's choice and its list, until resumed.
	virtual void interact_resume(std::string_view reason) = 0;
	[[nodiscard]] virtual EntityId interact_find(std::string_view key) = 0; // The thing with this key; 0 for none.
	[[nodiscard]] virtual std::string object_state(EntityId entity, std::string_view name) = 0;
	virtual void set_object_state(EntityId entity, std::string_view name, std::string_view value, bool at_once) = 0;

	// ---- Hordes (Milestone 9): when the game has horde_spawner entities. Without a horde they throw ----
	[[nodiscard]] virtual bool has_horde() const = 0;
	[[nodiscard]] virtual std::size_t horde_alive() const = 0;
	[[nodiscard]] virtual std::uint64_t horde_kills() const = 0;
	// Agents from a spawner entity now; how many came. A spawner that is not one throws.
	virtual std::size_t horde_spawn(EntityId spawner, std::size_t count) = 0;
	virtual void horde_set_spawning(EntityId spawner, bool on) = 0;
	// Damage to every agent within `radius` of a point, scored like shots; how many it killed.
	virtual std::size_t horde_damage(const Vector3& center, double radius, double amount) = 0;
	virtual void horde_kill_all() = 0;

	// ---- Characters (Milestone 10): entities with a character_mover behavior. Any other entity throws ----
	// The horizontal velocity it should go at in the next tick, in m/s along world X and Z, in place of the input.
	virtual void character_move(EntityId entity, double x, double z) = 0;
	// A jump press for the next tick; it waits the jump buffer for the ground.
	virtual void character_jump(EntityId entity) = 0;
	[[nodiscard]] virtual bool character_grounded(EntityId entity) const = 0;
	[[nodiscard]] virtual Vector3 character_velocity(EntityId entity) const = 0;

	// ---- The third-person camera (Milestone 11): when the game has one (a third_person_camera behavior with something
	// to follow). Without one all but has_camera() throw. Angles are in radians, as ThirdPersonCamera keeps them: yaw
	// about +Y (0 looks down -Z), pitch up from level; the runtime gives scripts degrees. Changes act at once on the
	// camera's angles and settings; its next tick places the camera entity ----
	[[nodiscard]] virtual bool has_camera() const = 0;
	// 0 once that entity is gone (the camera then stays where it was).
	[[nodiscard]] virtual EntityId camera_entity() const = 0;
	[[nodiscard]] virtual EntityId camera_target() const = 0;
	// An entity of the scene that is neither the camera nor under it, or it throws.
	virtual void camera_set_target(EntityId target) = 0;
	[[nodiscard]] virtual double camera_yaw() const = 0;
	[[nodiscard]] virtual double camera_pitch() const = 0;
	// By these angles, the pitch kept within the camera's limits; as a look does, it stops the drift behind the target
	// for the camera's recenter_delay. Numbers that are not finite throw.
	virtual void camera_turn(double yaw, double pitch) = 0;
	virtual void camera_set_angles(double yaw, double pitch) = 0;
	virtual void camera_switch_shoulder() = 0;
	[[nodiscard]] virtual double camera_side() const = 0; // +1: over the right shoulder, -1: the left.
	// The arm's length when nothing is in the way, m. A distance that is not finite, or outside 0 to
	// ThirdPersonCamera::max_distance (1000), throws.
	[[nodiscard]] virtual double camera_distance() const = 0;
	virtual void camera_set_distance(double distance) = 0;
	// Where the camera looks, flattened onto the ground: a unit vector along its yaw.
	[[nodiscard]] virtual Vector3 camera_forward() const = 0;
	// Where its last tick put it; before its first tick, where the camera entity is.
	[[nodiscard]] virtual Vector3 camera_position() const = 0;

	// ---- Scenes (Milestone 7, D7). With or without a game ----
	// Asks for the run to go on in another scene of the project, named as Game.project names scenes ("levels/two.scene"):
	// once this tick ends, the host starts that scene fresh in place of this one. The last call in a tick wins. A name
	// that is not a scene's throws; one the host cannot find is reported by it, and the run goes on where it is.
	virtual void load_scene(std::string_view scene) = 0;

	// ---- Time: fixed ticks since the run began ----
	[[nodiscard]] virtual std::uint64_t ticks() const = 0;
	[[nodiscard]] virtual double step_seconds() const = 0;
};

} // namespace engine::scripting
