#pragma once

// A world for a script to call that takes everything and gives the plainest value there is (Milestone 13).
#include <engine/scripting/script_host.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::scripting {

class StubHost : public ScriptHost {
public:
	enum class Has {
		All,     // Whatever can be missing is there.
		Nothing, // It is not: no parent, no body, no health...
		Debris,  // All, but what a ray hits belongs to no entity.
	};
	explicit StubHost(Has what = Has::All) : has(what) {}
	Has has;
	std::string last_message = "none yet";
	[[nodiscard]] EntityId some() const { return has == Has::Nothing ? 0 : 1; }

	bool exists(EntityId) const override { return true; }
	std::string name(EntityId) const override { return "it"; }
	EntityId find(std::string_view) const override { return some(); }
	EntityId parent(EntityId) const override { return some(); }
	std::vector<EntityId> children(EntityId) const override { return some() ? std::vector<EntityId>{1} : std::vector<EntityId>{}; }
	LocalTransform local(EntityId) const override { return {}; }
	void set_local(EntityId, const LocalTransform&) override {}
	Vector3 world_position(EntityId) const override { return {}; }
	Quaternion world_rotation(EntityId) const override { return {}; }
	void set_world_position(EntityId, const Vector3&) override {}
	EntityId spawn(EntityId, const Vector3&, const Quaternion&) override { return 2; }
	void destroy(EntityId) override {}
	std::optional<RayHit> raycast(const Vector3&, const Vector3&, double, EntityId) const override
	{
		if (has == Has::Nothing) return std::nullopt;
		return RayHit{has == Has::Debris ? 0u : 1u, {}, {}, 1};
	}
	bool apply_impulse(EntityId, const Vector3&, const Vector3&) override { return true; }
	std::optional<Vector3> velocity(EntityId) const override { return some() ? std::optional(Vector3{}) : std::nullopt; }
	bool set_velocity(EntityId, const Vector3&) override { return true; }
	bool is_dynamic(EntityId) const override { return true; }
	bool held(std::string_view) const override { return true; }
	bool pressed(std::string_view) const override { return true; }
	double axis(std::string_view) const override { return 0; }
	void play_clip(EntityId, std::string_view, double, bool) override {}
	void fire_effect(EntityId, const Vector3&, const Vector3&, double) override {}
	void ragdoll(EntityId) override {}
	void set_graph_param(EntityId, std::string_view, double) override {}
	void set_graph_param(EntityId, std::string_view, bool) override {}
	void graph_trigger(EntityId, std::string_view) override {}
	std::optional<GraphParamValue> graph_param(EntityId, std::string_view) const override { return some() ? std::optional(GraphParamValue{}) : std::nullopt; }
	std::optional<std::string> graph_state(EntityId) const override { return some() ? std::optional<std::string>("idle") : std::nullopt; }
	bool has_game() const override { return true; }
	int score() const override { return 0; }
	void add_score(int, std::string_view message) override { last_message = message; }
	void announce(std::string_view) override {}
	void damage(EntityId, double, const Vector3&) override {}
	std::optional<double> health(EntityId) const override { return some() ? std::optional(1.0) : std::nullopt; }
	double time_left() const override { return 1; }
	void add_time(double) override {}
	void give_ammo(int) override {}
	int targets_left() const override { return 1; }
	std::vector<EntityId> targets() const override { return children(1); }
	EntityId player() const override { return some(); }
	EntityId controlled() const override { return some(); }
	std::string phase() const override { return "playing"; }
	void win() override {}
	void lose() override {}
	InteractAnswer interact_can(EntityId, EntityId, std::string_view) override { return some() ? InteractAnswer{} : InteractAnswer{false, "in_use", "Somebody else is using it"}; }
	InteractAnswer interact_use(EntityId actor, EntityId object, std::string_view action) override { return interact_can(actor, object, action); }
	bool interact_cancel(EntityId) override { return true; }
	std::optional<InteractNow> interact_current(EntityId, std::string_view) override
	{
		if (has == Has::Nothing) return std::nullopt;
		return InteractNow{has == Has::Debris ? 0u : 1u, "sit", "loop", "sitting", false};
	}
	EntityId interact_target() const override { return some(); }
	EntityId interact_held(EntityId, std::string_view) override { return some(); }
	void interact_suspend(std::string_view) override {}
	void interact_resume(std::string_view) override {}
	EntityId interact_find(std::string_view) override { return some(); }
	std::string object_state(EntityId, std::string_view) override { return "open"; }
	void set_object_state(EntityId, std::string_view, std::string_view, bool) override {}
	bool has_horde() const override { return true; }
	std::size_t horde_alive() const override { return 1; }
	std::uint64_t horde_kills() const override { return 1; }
	std::size_t horde_spawn(EntityId, std::size_t count) override { return count; }
	void horde_set_spawning(EntityId, bool) override {}
	std::size_t horde_damage(const Vector3&, double, double) override { return 1; }
	void horde_kill_all() override {}
	void character_move(EntityId, double, double) override {}
	void character_jump(EntityId) override {}
	bool character_grounded(EntityId) const override { return true; }
	Vector3 character_velocity(EntityId) const override { return {}; }
	bool has_camera() const override { return true; }
	EntityId camera_entity() const override { return some(); }
	EntityId camera_target() const override { return some(); }
	void camera_set_target(EntityId) override {}
	double camera_yaw() const override { return 0; }
	double camera_pitch() const override { return 0; }
	void camera_turn(double, double) override {}
	void camera_set_angles(double, double) override {}
	void camera_switch_shoulder() override {}
	double camera_side() const override { return 1; }
	double camera_distance() const override { return 1; }
	void camera_set_distance(double) override {}
	Vector3 camera_forward() const override { return {}; }
	Vector3 camera_position() const override { return {}; }
	void load_scene(std::string_view) override {}
	std::uint64_t ticks() const override { return 1; }
	double step_seconds() const override { return 1.0 / 60; }
};

} // namespace engine::scripting
