#pragma once

// Scripts running in a game (Milestone 6, D2): one runtime for a play session's scene, and an instance for each entity
// whose Script component names a script. The host calls it at two fixed points of each tick, after the game's own:
//
//   pre_physics()    start() for instances that have not started, then tick(dt)
//   physics, animation, Game::post_physics()
//   post_physics()   on_hit, on_trigger_enter and _exit, on_damage, on_death, on_clip_event, on_interact and
//                    on_object_state as they came, then late_tick(dt)
//
// What scripts change in the scene is gathered and applied at the end of each of the two, through the same command
// bus as gameplay, so physics and the next frame see it, and Stop throws it away with the play session's copy of the
// scene. Reads see the changes at once. Nothing here reads a clock or a frame: a run repeats exactly.

#include <engine/commands/CommandBus.hpp>
#include <engine/gameplay/game.h>
#include <engine/gameplay/interaction_choice.h>
#include <engine/physics/scene_physics.h>
#include <engine/scripting/scene_values.h>
#include <engine/scripting/script_host.h>
#include <engine/scripting/script_runtime.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace engine::scripting {

// A clip a script asked an entity to play, for the host's animation system.
struct ClipRequest {
	EntityId entity = 0;
	std::string clip;
	double blend_seconds = 0.2;
	bool loop = true; // False: played once, holding its last pose (Milestone 10).
};

// The kind of an animation graph parameter (Milestone 11): a float is a number to scripts.
enum class GraphParamKind : std::uint8_t { Number, Bool, Trigger };

// A write a script made to an entity's animation graph, for the host's animation system (Milestone 11).
struct GraphRequest {
	EntityId entity = 0;
	std::string name;
	GraphParamKind kind = GraphParamKind::Number; // Trigger: sets the trigger; `value` unused.
	double value = 0;                             // Bool: 0 or 1.
};

// A graph animator as the host's animation system has it now, for scripts' reads and the checks of their writes.
struct GraphView {
	struct Param {
		std::string name;
		GraphParamKind kind = GraphParamKind::Number;
		double value = 0;
		bool fed = false; // A `from character.*` parameter a character sets every tick: scripts cannot write it.
	};
	std::string state;         // The target state; empty while a clip Entity:play started holds the animator.
	std::vector<Param> params; // In the graph's order.
	// The animator runs, but its graph could not be used (missing, unreadable, or its clips do not check): it plays its
	// clip instead, and every graph call on it is an error.
	bool broken = false;
};

class ScriptWorld final : public ScriptHost {
public:
	struct Setup {
		ScriptLoader loader;
		AssetNamer names;          // A scene's script reference as the package name to load it by.
		RuntimeLimits limits;
		std::uint64_t random_seed = 1;
		// The game's input names (Milestone 10): what engine.input knows besides the fixed actions. Null: the defaults.
		std::shared_ptr<const gameplay::InputBindings> input;
		bool keep_texts = false; // ScriptRuntime::keep_texts(), for a debugger's host.
		// The host's graph animators (Milestone 11): an entity's as its animation system runs it now (`broken` when it
		// runs but its graph could not be used), nullopt while it has no animator yet (spawned since the last frame).
		// Null: none ever, so graph writes wait and reads give nil.
		std::function<std::optional<GraphView>(EntityId)> graphs;
		// Told of each entity a script destroys, just before it goes with all under it. Null: nobody asks.
		std::function<void(EntityId)> removing;
		// What characters do with things, and the played one's choice (Milestone 14, slice 4). Null: the scene has none of it.
		// Both must outlive this, which takes the events of the first.
		gameplay::Interactions* interactions = nullptr;
		gameplay::InteractionChooser* chooser = nullptr;
		// Records what the scripts cost from their loading on (ScriptRuntime::record, costs()); the clock is a test's.
		bool record = false;
		RecordClock record_clock = nullptr;
	};
	// Null when no entity of the scene has a script to run. `game` may be null: a scene without one runs scripts too.
	static std::unique_ptr<ScriptWorld> create(Scene& scene, commands::CommandBus& bus, physics::ScenePhysics& physics,
		gameplay::Game* game, std::chrono::nanoseconds fixed_step, Setup setup);
	~ScriptWorld() override;
	ScriptWorld(const ScriptWorld&) = delete;
	ScriptWorld& operator=(const ScriptWorld&) = delete;

	// Input for the next tick; presses are kept until a tick has seen them. Simulate gives none.
	void set_input(const gameplay::InputFrame& input);
	// Takes an action out of it, held and pressed: the press was for the list of what can be done (Milestone 14).
	void take_out_input(std::string_view action);
	void pre_physics();
	void post_physics(std::span<const gameplay::AnimationNotice> notices);
	// on_stop() on every running instance, before the session ends.
	void stop();

	// What scripts asked of animation, effects and ragdolls since the last pre_physics(), for the host to carry out.
	[[nodiscard]] const std::vector<ClipRequest>& clip_requests() const noexcept { return clips_; }
	[[nodiscard]] const std::vector<gameplay::EffectEvent>& effect_requests() const noexcept { return effects_; }
	[[nodiscard]] const std::vector<EntityId>& ragdoll_requests() const noexcept { return ragdolls_; }
	// Graph writes since the last take, in the order made (Milestone 11). The host takes them after pre_physics(), so
	// those of tick() act in this tick, and after post_physics(), so those of late_tick() act in the next. Untaken ones are
	// dropped by the next pre_physics().
	std::vector<GraphRequest> take_graph_requests() { return std::exchange(graph_requests_, {}); }
	// Scene commands that failed, such as a destroy of what the game had removed already.
	std::vector<std::string> take_issues();
	// The scene a script asked to go on in, by engine.game.load_scene, since the last take; the last asked wins.
	std::optional<std::string> take_scene_request() { return std::exchange(scene_request_, std::nullopt); }
	ScriptRuntime& runtime() noexcept { return *runtime_; }
	const ScriptRuntime& runtime() const noexcept { return *runtime_; }

	// ---- ScriptHost ----
	bool exists(EntityId entity) const override;
	std::string name(EntityId entity) const override;
	EntityId find(std::string_view name) const override;
	EntityId parent(EntityId entity) const override;
	std::vector<EntityId> children(EntityId entity) const override;
	LocalTransform local(EntityId entity) const override;
	void set_local(EntityId entity, const LocalTransform& transform) override;
	Vector3 world_position(EntityId entity) const override;
	Quaternion world_rotation(EntityId entity) const override;
	void set_world_position(EntityId entity, const Vector3& position) override;
	EntityId spawn(EntityId original, const Vector3& position, const Quaternion& rotation) override;
	void destroy(EntityId entity) override;
	std::optional<RayHit> raycast(const Vector3& origin, const Vector3& direction, double distance, EntityId ignore) const override;
	bool apply_impulse(EntityId entity, const Vector3& impulse, const Vector3& point) override;
	std::optional<Vector3> velocity(EntityId entity) const override;
	bool set_velocity(EntityId entity, const Vector3& velocity) override;
	bool is_dynamic(EntityId entity) const override;
	bool held(std::string_view action) const override;
	bool pressed(std::string_view action) const override;
	double axis(std::string_view name) const override;
	void play_clip(EntityId entity, std::string_view clip, double blend_seconds, bool loop) override;
	void fire_effect(EntityId entity, const Vector3& point, const Vector3& direction, double strength) override;
	void ragdoll(EntityId entity) override;
	void set_graph_param(EntityId entity, std::string_view name, double value) override;
	void set_graph_param(EntityId entity, std::string_view name, bool value) override;
	void graph_trigger(EntityId entity, std::string_view name) override;
	std::optional<GraphParamValue> graph_param(EntityId entity, std::string_view name) const override;
	std::optional<std::string> graph_state(EntityId entity) const override;
	bool has_game() const override { return game_ != nullptr; }
	bool has_horde() const override { return game_ && game_->horde(); }
	InteractAnswer interact_can(EntityId actor, EntityId object, std::string_view action) override;
	InteractAnswer interact_use(EntityId actor, EntityId object, std::string_view action) override;
	bool interact_cancel(EntityId actor) override;
	std::optional<InteractNow> interact_current(EntityId actor, std::string_view channel) override;
	EntityId interact_target() const override;
	EntityId interact_held(EntityId actor, std::string_view hand) override;
	void interact_suspend(std::string_view reason) override;
	void interact_resume(std::string_view reason) override;
	EntityId interact_find(std::string_view key) override;
	std::string object_state(EntityId entity, std::string_view name) override;
	void set_object_state(EntityId entity, std::string_view name, std::string_view value, bool at_once) override;
	std::size_t horde_alive() const override;
	std::uint64_t horde_kills() const override;
	std::size_t horde_spawn(EntityId spawner, std::size_t count) override;
	void horde_set_spawning(EntityId spawner, bool on) override;
	std::size_t horde_damage(const Vector3& center, double radius, double amount) override;
	void horde_kill_all() override;
	void character_move(EntityId entity, double x, double z) override;
	void character_jump(EntityId entity) override;
	bool character_grounded(EntityId entity) const override;
	Vector3 character_velocity(EntityId entity) const override;
	bool has_camera() const override { return game_ && game_->third_person_camera(); }
	EntityId camera_entity() const override;
	EntityId camera_target() const override;
	void camera_set_target(EntityId target) override;
	double camera_yaw() const override;
	double camera_pitch() const override;
	void camera_turn(double yaw, double pitch) override;
	void camera_set_angles(double yaw, double pitch) override;
	void camera_switch_shoulder() override;
	double camera_side() const override;
	double camera_distance() const override;
	void camera_set_distance(double distance) override;
	Vector3 camera_forward() const override;
	Vector3 camera_position() const override;
	int score() const override;
	void add_score(int points, std::string_view message) override;
	void announce(std::string_view message) override;
	void damage(EntityId entity, double amount, const Vector3& point) override;
	std::optional<double> health(EntityId entity) const override;
	double time_left() const override;
	void add_time(double seconds) override;
	void give_ammo(int rounds) override;
	int targets_left() const override;
	std::vector<EntityId> targets() const override;
	EntityId player() const override;
	EntityId controlled() const override;
	std::string phase() const override;
	void win() override;
	void lose() override;
	void load_scene(std::string_view scene) override;
	std::uint64_t ticks() const override { return ticks_; }
	double step_seconds() const override { return dt_; }

private:
	ScriptWorld(Scene& scene, commands::CommandBus& bus, physics::ScenePhysics& physics, gameplay::Game* game, double dt, Setup setup);
	gameplay::Game& game() const;
	// Instances for the scripted entities that have none yet, which start on the next pre_physics().
	void attach_new();
	// Applies what scripts changed. Safe during a call (spawn does it).
	void apply();
	// Forgets the instances whose entities are gone. Only between calls: never while one of them runs.
	void forget_gone();
	// Calls an event callback (on_hit, on_damage...), or, once the tick's script budget is spent, keeps it for the next
	// tick (RuntimeLimits::instructions_per_tick).
	void deliver(EntityId entity, std::string callback, std::vector<Value> args);
	std::optional<EntityRecord> record(EntityId entity) const;
	// The file of a thing or a character with states, its Interactions up to date; throws when it is none.
	const assets::ObjectData& object_file(EntityId entity);
	// Throws unless these can be asked: a character, a thing, and an action of its file.
	void check_request(EntityId actor, EntityId object, std::string_view action);
	void check_character(EntityId actor) const;
	InteractAnswer reply(EntityId actor, EntityId object, std::string_view action, const gameplay::InteractionAnswer& answer) const;
	// Its local transform as scripts see it, without copying the rest of the entity.
	Transform transform_of(EntityId entity) const;
	std::array<double, 16> world_matrix(EntityId entity) const;
	// The entity's graph as the host runs it; throws when its Animator has no graph, nullopt while none runs.
	std::optional<GraphView> graph_of(EntityId entity) const;
	// Queues a graph write once the graph (when it runs) has the parameter with that kind; throws otherwise.
	void write_graph(EntityId entity, std::string_view name, GraphParamKind kind, double value);

	Scene& scene_;
	commands::CommandBus& bus_;
	physics::ScenePhysics& physics_;
	gameplay::Game* game_;
	double dt_;
	Setup setup_;
	std::unique_ptr<ScriptRuntime> runtime_;
	std::uint64_t ticks_ = 0;
	gameplay::InputFrame input_;
	std::shared_ptr<const gameplay::InputBindings> input_names_;
	std::map<EntityId, Transform> moved_;  // Local transforms scripts set, not applied yet.
	std::set<EntityId> destroyed_;         // Not applied yet.
	std::set<EntityId> waiting_;           // Attached, not started.
	// find()'s index: the entities of each name, ascending, as of a structure revision; and the revision last searched
	// without it. 0: none yet.
	mutable std::unordered_map<std::string, std::vector<EntityId>> by_name_;
	mutable std::uint64_t names_revision_ = 0, searched_revision_ = 0;
	struct DeferredEvent {
		EntityId entity = 0;
		std::string callback;
		std::vector<Value> args;
	};
	static constexpr std::size_t max_deferred_events = 4096;
	std::vector<DeferredEvent> deferred_;  // Events a tick over its script budget could not deliver, oldest first.
	bool deferred_overflowed_ = false;     // Reported that some were dropped, until none wait.
	std::vector<ClipRequest> clips_;
	std::vector<gameplay::EffectEvent> effects_;
	std::vector<EntityId> ragdolls_;
	std::vector<GraphRequest> graph_requests_;
	std::vector<std::string> issues_;
	std::optional<std::string> scene_request_;
};

} // namespace engine::scripting
