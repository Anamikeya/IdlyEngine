// Integration tests: engine::physics bridged to Codex's real engine::core Scene and CommandBus.
// No mocks: every case runs a Box3D world against a Flecs-backed scene.

#include "engine/physics/scene_physics.h"
#include "engine/test/test.h"

#include <engine/core/Application.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

// physics::Vec3 (float) is the unqualified Vec3 here; the scene's double Vec3 is never named directly.
using namespace engine::physics;
using namespace std::chrono_literals;
namespace commands = engine::commands;
using engine::Application;
using engine::ApplicationClient;
using engine::BodyKind;
using engine::ColliderComponent;
using engine::ColliderShape;
using engine::Components;
using engine::EntityId;
using engine::ErrorCode;
using engine::FixedUpdate;
using engine::LoopConfig;
using engine::Result;
using engine::RigidBodyComponent;
using engine::Scene;
using engine::SceneSnapshot;
using engine::Transform;

namespace {

constexpr std::uint32_t all_grants =
	static_cast<std::uint32_t>(commands::Capability::Inspect) | static_cast<std::uint32_t>(commands::Capability::Edit);

ScenePhysics make_physics(WorldConfig config = {})
{
	auto result = ScenePhysics::create(config);
	ENGINE_REQUIRE(static_cast<bool>(result));
	return std::move(result.value());
}

Transform at(double x, double y, double z)
{
	Transform t;
	t.position = {x, y, z};
	return t;
}

// Authoring helpers produce the scene's physics components; the bridge converts them when it syncs.
ColliderComponent sphere(float radius, bool events = false)
{
	ColliderComponent c;
	c.shape = ColliderShape::Sphere;
	c.radius = double(radius);
	c.events = events;
	return c;
}

ColliderComponent box(Vec3 half_extents, bool events = false)
{
	ColliderComponent c;
	c.shape = ColliderShape::Box;
	c.half_extents = {double(half_extents.x), double(half_extents.y), double(half_extents.z)};
	c.events = events;
	return c;
}

RigidBodyComponent body_of(BodyType type)
{
	RigidBodyComponent b;
	b.kind = type == BodyType::Static ? BodyKind::Static : type == BodyType::Kinematic ? BodyKind::Kinematic : BodyKind::Dynamic;
	return b;
}

Components physical(std::optional<RigidBodyComponent> body, std::vector<ColliderComponent> colliders)
{
	Components c;
	c.body = body;
	c.colliders = std::move(colliders);
	return c;
}

// One scene with an editor bus (undo history) and a history-free runtime bus for physics (contract C-1).
struct Fixture {
	Scene scene;
	commands::CommandBus editor{scene};
	commands::CommandBus runtime{scene, 0};
	commands::Context editor_ctx{"editor", all_grants};
	commands::Context physics_ctx{"physics", all_grants};
	ScenePhysics physics = make_physics();

	EntityId create(const char* name, Transform transform = {}, EntityId parent = 0, Components components = {})
	{
		auto receipt =
			editor.execute(editor_ctx, editor.revision(), commands::CreateEntity{name, transform, parent, 0, std::move(components)});
		ENGINE_REQUIRE(static_cast<bool>(receipt));
		return receipt.value().created.front();
	}

	// Sets body and colliders as one editor transaction, as the Inspector does.
	Result<commands::Receipt> author(EntityId id, std::optional<RigidBodyComponent> body, std::vector<ColliderComponent> colliders)
	{
		const commands::Command batch[] = {commands::SetRigidBody{id, body}, commands::SetColliders{id, std::move(colliders)}};
		return editor.execute(editor_ctx, editor.revision(), std::span<const commands::Command>(batch));
	}

	void set_colliders(EntityId id, std::vector<ColliderComponent> colliders)
	{
		ENGINE_REQUIRE(static_cast<bool>(editor.execute(editor_ctx, editor.revision(), commands::SetColliders{id, std::move(colliders)})));
	}

	void move(EntityId id, Transform transform)
	{
		ENGINE_REQUIRE(static_cast<bool>(editor.execute(editor_ctx, editor.revision(), commands::SetTransform{id, transform})));
	}

	EntityId ground()
	{
		return create("ground", at(0, -0.5, 0), 0, physical(body_of(BodyType::Static), {box({50.0f, 0.5f, 50.0f}, true)}));
	}

	EntityId ball(double y, float radius = 0.5f, bool contact_events = false)
	{
		return create("ball", at(0, y, 0), 0, physical(body_of(BodyType::Dynamic), {sphere(radius, contact_events)}));
	}

	TickReport tick()
	{
		auto report = physics.fixed_update(physics.config().fixed_timestep, scene, runtime, physics_ctx);
		ENGINE_REQUIRE(static_cast<bool>(report));
		return report.value();
	}

	void ticks(int count)
	{
		for (int i = 0; i < count; ++i) {
			tick();
		}
	}

	Vec3 world_position(EntityId id) const
	{
		const auto w = scene.world_transform(id);
		ENGINE_REQUIRE(w.has_value());
		return {static_cast<float>(w->matrix[12]), static_cast<float>(w->matrix[13]), static_cast<float>(w->matrix[14])};
	}
};

} // namespace

// ---- Mapping, stepping and publishing ----------------------------------------------------------

ENGINE_TEST(dynamic_body_publishes_pose_to_scene_entity)
{
	Fixture f;
	const EntityId ball = f.ball(10.0);
	f.physics.set_simulation_enabled(true);

	const std::uint64_t editor_revision = f.editor.revision();
	const int steps = 30;
	f.ticks(steps);

	// Free fall under -9.81 m/s^2 for 30 ticks of 1/60 s (semi-implicit Euler, so not exactly analytic).
	const double t = steps / 60.0;
	ENGINE_CHECK_NEAR(f.world_position(ball).y, 10.0 - 0.5 * 9.81 * t * t, 0.1);
	ENGINE_CHECK_NEAR(f.scene.inspect(ball)->transform.position.y, f.world_position(ball).y, 1e-6);

	const auto state = f.physics.body_state(ball);
	ENGINE_REQUIRE(state.has_value());
	ENGINE_CHECK_NEAR(state->pose.position.y, f.world_position(ball).y, 1e-6);
	ENGINE_CHECK(state->linear_velocity.y < -2.0f);
	ENGINE_CHECK(state->mass > 0.0f);

	// Physics writes never reach the editor's revision or undo history (C-1).
	ENGINE_CHECK_EQ(f.editor.revision(), editor_revision);
	ENGINE_CHECK_EQ(f.editor.undo_size(), std::size_t{1});
	ENGINE_CHECK_EQ(f.runtime.undo_size(), std::size_t{0});
	ENGINE_CHECK_EQ(f.runtime.revision(), static_cast<std::uint64_t>(steps));
}

ENGINE_TEST(static_and_edit_mode_bodies_never_publish)
{
	Fixture f;
	f.ground();
	const EntityId ball = f.ball(5.0);

	// Edit mode: bodies exist but the world is not stepped and nothing is written.
	const TickReport report = f.tick();
	ENGINE_CHECK(!report.stepped);
	ENGINE_CHECK_EQ(report.published, std::size_t{0});
	ENGINE_CHECK_EQ(f.physics.diagnostics().active_bodies, std::size_t{2});
	ENGINE_CHECK_EQ(f.physics.diagnostics().simulated_ticks, std::uint64_t{0});
	f.ticks(10);
	ENGINE_CHECK_EQ(f.world_position(ball).y, 5.0f);
	ENGINE_CHECK_EQ(f.runtime.revision(), std::uint64_t{0});
}

ENGINE_TEST(edit_mode_bodies_follow_scene_edits)
{
	Fixture f;
	const EntityId ball = f.ball(1.0);
	f.tick();
	f.move(ball, at(3, 4, 5));
	const TickReport report = f.tick();
	ENGINE_CHECK_EQ(report.scene_updates, std::size_t{1});
	const auto state = f.physics.body_state(ball);
	ENGINE_REQUIRE(state.has_value());
	ENGINE_CHECK(state->pose.position == (Vec3{3.0f, 4.0f, 5.0f}));
}

ENGINE_TEST(fixed_update_rejects_mismatched_delta)
{
	Fixture f;
	auto result = f.physics.fixed_update(10ms, f.scene, f.runtime, f.physics_ctx);
	ENGINE_REQUIRE(!result);
	ENGINE_CHECK(result.error().code == ErrorCode::InvalidArgument);
	ENGINE_CHECK_EQ(f.physics.diagnostics().ticks, std::uint64_t{0});
}

ENGINE_TEST(simulation_is_deterministic_under_fixed_timestep)
{
	const auto run = [] {
		Fixture f;
		f.ground();
		for (int i = 0; i < 6; ++i) {
			const EntityId id = f.create("box", at(0.1 * i, 0.6 + 1.05 * i, 0.05 * i));
			ENGINE_REQUIRE(static_cast<bool>(f.author(id, body_of(BodyType::Dynamic), {box({0.5f, 0.5f, 0.5f})})));
		}
		f.physics.set_simulation_enabled(true);
		f.ticks(180);
		return f.scene.snapshot();
	};
	const SceneSnapshot first = run();
	const SceneSnapshot second = run();
	ENGINE_CHECK(first == second);
	// The stack actually moved, so the comparison is meaningful.
	ENGINE_CHECK(first.entities.back().transform.position.y < 0.6 + 1.05 * 5);
}

// ---- Feedback-loop guard (C-1) -----------------------------------------------------------------

ENGINE_TEST(published_poses_are_not_treated_as_scene_edits)
{
	Fixture f;
	f.ground();
	const EntityId ball = f.ball(3.0);
	f.physics.set_simulation_enabled(true);
	f.tick();
	for (int i = 0; i < 60; ++i) {
		const TickReport report = f.tick();
		ENGINE_CHECK(report.published <= 1);
		ENGINE_CHECK_EQ(report.scene_updates, std::size_t{0});
	}

	// An editor drag during play is an external edit: exactly one teleport, then physics resumes.
	f.move(ball, at(0, 8, 0));
	const TickReport dragged = f.tick();
	ENGINE_CHECK_EQ(dragged.scene_updates, std::size_t{1});
	ENGINE_CHECK(f.world_position(ball).y > 7.5f);
	ENGINE_CHECK_EQ(f.tick().scene_updates, std::size_t{0});
}

ENGINE_TEST(kinematic_body_follows_scene_without_teleport_and_stops)
{
	Fixture f;
	const EntityId platform = f.create("platform", at(0, 0, 0));
	ENGINE_REQUIRE(static_cast<bool>(f.author(platform, body_of(BodyType::Kinematic), {box({1.0f, 0.1f, 1.0f})})));
	f.physics.set_simulation_enabled(true);
	f.tick();

	f.move(platform, at(1, 0, 0));
	f.tick();
	auto state = f.physics.body_state(platform);
	ENGINE_REQUIRE(state.has_value());
	ENGINE_CHECK_NEAR(state->pose.position.x, 1.0, 1e-4);
	ENGINE_CHECK(state->linear_velocity.x > 1.0f); // Moved by velocity, not teleported.

	// No new target: the platform stops at the target instead of coasting.
	f.ticks(10);
	state = f.physics.body_state(platform);
	ENGINE_CHECK_NEAR(state->pose.position.x, 1.0, 1e-3);
	ENGINE_CHECK_EQ(state->linear_velocity.x, 0.0f);
	// Kinematic poses are scene-owned and never published.
	ENGINE_CHECK_EQ(f.runtime.revision(), std::uint64_t{0});
}

// Milestone 11: a kinematic body put back at a far start arrives there at once and at rest. Swept there it would take
// the whole distance as one step's speed, more than the world's speed limit lets it cover.
ENGINE_TEST(a_placed_kinematic_body_arrives_at_rest_where_a_swept_one_falls_short)
{
	Fixture f;
	const EntityId swept = f.create("swept", at(0, -30, 0));
	const EntityId placed = f.create("placed", at(5, -30, 0));
	ENGINE_REQUIRE(static_cast<bool>(f.author(swept, body_of(BodyType::Kinematic), {box({0.3f, 0.9f, 0.3f})})));
	ENGINE_REQUIRE(static_cast<bool>(f.author(placed, body_of(BodyType::Kinematic), {box({0.3f, 0.9f, 0.3f})})));
	f.physics.set_simulation_enabled(true);
	f.tick();
	// Moving down first, as a falling character does.
	f.move(swept, at(0, -30.1, 0));
	f.move(placed, at(5, -30.1, 0));
	f.tick();

	ENGINE_CHECK(!f.physics.place(EntityId{999999}));
	ENGINE_CHECK(f.physics.place(placed));
	f.move(swept, at(0, 1, 0));
	f.move(placed, at(5, 1, 0));
	f.tick();
	const auto p = f.physics.body_state(placed);
	ENGINE_REQUIRE(p.has_value());
	ENGINE_CHECK_NEAR(p->pose.position.y, 1.0, 1e-4);
	ENGINE_CHECK_EQ(p->linear_velocity.x, 0.0f);
	ENGINE_CHECK_EQ(p->linear_velocity.y, 0.0f);
	ENGINE_CHECK_EQ(p->linear_velocity.z, 0.0f);
	const auto s = f.physics.body_state(swept);
	ENGINE_REQUIRE(s.has_value());
	ENGINE_CHECK(s->pose.position.y < 0.5f);
	ENGINE_CHECK(s->linear_velocity.y > 100.0f);

	// Only that sync: its next move from the scene is a sweep again.
	f.move(placed, at(5, 1.1, 0));
	f.tick();
	const auto again = f.physics.body_state(placed);
	ENGINE_REQUIRE(again.has_value());
	ENGINE_CHECK_NEAR(again->pose.position.y, 1.1, 1e-4);
	ENGINE_CHECK(again->linear_velocity.y > 1.0f);
}

// Milestone 12, slice 1b: a sync visits a placed body even when nothing moved it, so the placing does not wait for, and
// swallow the sweep of, a move that comes later.
ENGINE_TEST(placing_a_body_that_does_not_move_leaves_its_next_move_a_sweep)
{
	Fixture f;
	const EntityId lift = f.create("lift", at(0, 1, 0), 0, physical(body_of(BodyType::Kinematic), {box({1, 0.1f, 1})}));
	f.physics.set_simulation_enabled(true);
	f.ticks(2);
	ENGINE_CHECK(f.physics.place(lift));
	f.ticks(3);
	f.move(lift, at(0, 1.05, 0));
	f.tick();
	const auto state = f.physics.body_state(lift);
	ENGINE_REQUIRE(state.has_value());
	ENGINE_CHECK_NEAR(state->linear_velocity.y, 3.0, 1e-2); // 0.05 m in a tick.
	ENGINE_CHECK_NEAR(state->pose.position.y, 1.05, 1e-4);
}

// ---- Hierarchy and scale -----------------------------------------------------------------------

ENGINE_TEST(parented_dynamic_body_publishes_local_transform)
{
	Fixture f;
	Transform parent_transform = at(5, 2, 0);
	const double half = std::numbers::pi / 4.0; // 90 degrees about +Y.
	parent_transform.rotation = {0, std::sin(half), 0, std::cos(half)};
	parent_transform.scale = {2, 2, 2};
	const EntityId parent = f.create("pivot", parent_transform);
	Transform child_local = at(1, 3, 0);
	child_local.scale = {0.5, 0.5, 0.5};
	const EntityId child = f.create("ball", child_local, parent);
	ENGINE_REQUIRE(static_cast<bool>(f.author(child, body_of(BodyType::Dynamic), {sphere(0.5f)})));

	f.physics.set_simulation_enabled(true);
	f.ticks(20);
	const auto state = f.physics.body_state(child);
	ENGINE_REQUIRE(state.has_value());
	const Vec3 world = f.world_position(child);
	ENGINE_CHECK_NEAR(world.x, state->pose.position.x, 1e-4);
	ENGINE_CHECK_NEAR(world.y, state->pose.position.y, 1e-4);
	ENGINE_CHECK_NEAR(world.z, state->pose.position.z, 1e-4);
	// Falling along world -Y only: x/z stay at the initial world position (parent pivot + rotated offset).
	ENGINE_CHECK_NEAR(world.x, 5.0, 1e-4);
	ENGINE_CHECK_NEAR(world.z, -2.0, 1e-4);
	ENGINE_CHECK(world.y < 8.0f);
	// Physics never changes local scale.
	ENGINE_CHECK(f.scene.inspect(child)->transform.scale == child_local.scale);
	ENGINE_CHECK(f.physics.diagnostics().issues.empty());
}

ENGINE_TEST(unsupported_hierarchies_are_reported_not_simulated)
{
	Fixture f;
	const EntityId outer = f.ball(5.0);
	const EntityId nested = f.create("nested", at(0, 2, 0), outer);
	ENGINE_REQUIRE(static_cast<bool>(f.author(nested, body_of(BodyType::Dynamic), {sphere(0.25f)})));

	Transform stretched = at(10, 0, 0);
	stretched.scale = {1, 3, 1};
	const EntityId stretched_parent = f.create("stretched", stretched);
	const EntityId under_stretch = f.create("child", at(0, 1, 0), stretched_parent);
	ENGINE_REQUIRE(static_cast<bool>(f.author(under_stretch, body_of(BodyType::Dynamic), {})));

	f.tick();
	const PhysicsDiagnostics d = f.physics.diagnostics();
	ENGINE_CHECK_EQ(d.active_bodies, std::size_t{1});
	ENGINE_REQUIRE(d.issues.size() == 2);
	ENGINE_CHECK_EQ(d.issues[0].entity, nested);
	ENGINE_CHECK_EQ(d.issues[1].entity, under_stretch);
	ENGINE_CHECK(!f.physics.body_state(nested).has_value());
}

// The verdict can change while the entity's own world matrix stays exactly the same.
ENGINE_TEST(hierarchy_issues_follow_changes_that_keep_the_world_transform)
{
	Fixture f;
	const EntityId outer = f.ball(5.0);
	const EntityId ball = f.ball(2.0);
	f.tick();
	ENGINE_CHECK(f.physics.diagnostics().issues.empty());

	// Reparented under a dynamic body, world pose unchanged (as the editor's reparent does).
	const commands::Command under[] = {commands::SetParent{ball, outer}, commands::SetTransform{ball, at(0, -3, 0)}};
	ENGINE_REQUIRE(static_cast<bool>(f.editor.execute(f.editor_ctx, f.editor.revision(), std::span<const commands::Command>(under))));
	ENGINE_CHECK_EQ(f.world_position(ball).y, 2.0f);
	f.tick();
	auto issues = f.physics.diagnostics().issues;
	ENGINE_REQUIRE(issues.size() == 1);
	ENGINE_CHECK_EQ(issues[0].entity, ball);
	ENGINE_CHECK(!f.physics.body_state(ball).has_value());

	// Moved back out, world pose unchanged: the issue clears and the body returns.
	const commands::Command out[] = {commands::SetParent{ball, 0}, commands::SetTransform{ball, at(0, 2, 0)}};
	ENGINE_REQUIRE(static_cast<bool>(f.editor.execute(f.editor_ctx, f.editor.revision(), std::span<const commands::Command>(out))));
	f.tick();
	ENGINE_CHECK(f.physics.diagnostics().issues.empty());
	ENGINE_REQUIRE(f.physics.body_state(ball).has_value());
	ENGINE_CHECK_EQ(f.physics.body_state(ball)->pose.position.y, 2.0f);

	// A parent that becomes dynamic flags its child; turning it static again clears the issue.
	const EntityId holder = f.create("holder", at(10, 0, 0));
	const EntityId child = f.ball(1.0);
	const commands::Command adopt[] = {commands::SetParent{child, holder}, commands::SetTransform{child, at(-10, 1, 0)}};
	ENGINE_REQUIRE(static_cast<bool>(f.editor.execute(f.editor_ctx, f.editor.revision(), std::span<const commands::Command>(adopt))));
	f.tick();
	ENGINE_CHECK(f.physics.diagnostics().issues.empty());
	ENGINE_REQUIRE(static_cast<bool>(f.author(holder, body_of(BodyType::Dynamic), {sphere(0.5f)})));
	f.tick();
	issues = f.physics.diagnostics().issues;
	ENGINE_REQUIRE(issues.size() == 1);
	ENGINE_CHECK_EQ(issues[0].entity, child);
	ENGINE_REQUIRE(static_cast<bool>(f.author(holder, body_of(BodyType::Static), {sphere(0.5f)})));
	f.tick();
	ENGINE_CHECK(f.physics.diagnostics().issues.empty());
	ENGINE_CHECK(f.physics.body_state(child).has_value());
}

ENGINE_TEST(world_scale_is_baked_into_colliders)
{
	Fixture f;
	f.ground();
	Transform scaled = at(0, 4, 0);
	scaled.scale = {2, 2, 2};
	const EntityId ball = f.create("big ball", scaled);
	ENGINE_REQUIRE(static_cast<bool>(f.author(ball, body_of(BodyType::Dynamic), {sphere(0.5f)})));
	f.physics.set_simulation_enabled(true);
	f.ticks(240);
	// Radius 0.5 * scale 2 rests with its centre ~1 m above the ground.
	ENGINE_CHECK_NEAR(f.world_position(ball).y, 1.0, 0.02);

	// A scale edit rebuilds the collider.
	scaled = f.scene.inspect(ball)->transform;
	scaled.scale = {1, 1, 1};
	f.move(ball, scaled);
	ENGINE_CHECK_EQ(f.tick().rebuilt, std::size_t{1});
	f.ticks(240);
	ENGINE_CHECK_NEAR(f.world_position(ball).y, 0.5, 0.02);
}

ENGINE_TEST(non_uniform_scale_accepts_axis_aligned_boxes_only)
{
	Fixture f;
	Transform stretched = at(0, 0, 0);
	stretched.scale = {1, 2, 3};
	const EntityId a = f.create("stretched box", stretched);
	ENGINE_REQUIRE(static_cast<bool>(f.author(a, body_of(BodyType::Static), {box({0.5f, 0.5f, 0.5f})})));
	stretched.position = {5, 0, 0};
	const EntityId b = f.create("stretched sphere", stretched);
	ENGINE_REQUIRE(static_cast<bool>(f.author(b, body_of(BodyType::Static), {sphere(0.5f)})));
	f.tick();

	ENGINE_CHECK(f.physics.body_state(a).has_value());
	ENGINE_CHECK(!f.physics.body_state(b).has_value());
	const auto issues = f.physics.diagnostics().issues;
	ENGINE_REQUIRE(issues.size() == 1);
	ENGINE_CHECK_EQ(issues[0].entity, b);

	// The stretched box spans y in [-1, 1].
	const DebugGeometry g = f.physics.debug_geometry();
	float max_y = -100.0f;
	for (const DebugLine& line : g.lines) {
		max_y = std::max({max_y, line.a.y, line.b.y});
	}
	ENGINE_CHECK_NEAR(max_y, 1.0, 1e-5);
}

// ---- Entity lifetime and cleanup (C-2) ---------------------------------------------------------

ENGINE_TEST(entity_delete_destroys_body_and_undo_restores_it)
{
	Fixture f;
	const EntityId ball = f.ball(2.0);
	f.tick();
	ENGINE_CHECK_EQ(f.physics.diagnostics().world.body_count, 1);

	ENGINE_REQUIRE(static_cast<bool>(f.editor.execute(f.editor_ctx, f.editor.revision(), commands::DeleteEntity{ball})));
	f.tick();
	PhysicsDiagnostics d = f.physics.diagnostics();
	ENGINE_CHECK_EQ(d.world.body_count, 0);
	// Authoring lives in the scene record, so the deleted entity takes it along...
	ENGINE_CHECK_EQ(d.authored_entities, std::size_t{0});

	// ...and undo brings both back.
	ENGINE_REQUIRE(static_cast<bool>(f.editor.undo(f.editor_ctx, f.editor.revision())));
	f.tick();
	d = f.physics.diagnostics();
	ENGINE_CHECK_EQ(d.world.body_count, 1);
	ENGINE_CHECK_EQ(d.authored_entities, std::size_t{1});
	ENGINE_CHECK_EQ(f.physics.colliders(ball).size(), std::size_t{1});
	ENGINE_CHECK_EQ(f.physics.body_state(ball)->pose.position.y, 2.0f);
}

ENGINE_TEST(entities_that_lose_physics_components_are_dropped)
{
	Fixture f;
	const EntityId keep = f.ball(1.0);
	const EntityId gone = f.ball(2.0);
	f.tick();
	ENGINE_REQUIRE(static_cast<bool>(f.editor.execute(f.editor_ctx, f.editor.revision(), commands::DeleteEntity{gone})));
	f.tick();
	ENGINE_CHECK(f.physics.authored_entities() == (std::vector<EntityId>{keep}));
	ENGINE_CHECK_EQ(f.physics.diagnostics().world.body_count, 1);

	// Removing the components (not the entity) destroys the body too, and undo restores it.
	ENGINE_REQUIRE(static_cast<bool>(f.author(keep, std::nullopt, {})));
	f.tick();
	ENGINE_CHECK(f.physics.authored_entities().empty());
	ENGINE_CHECK_EQ(f.physics.diagnostics().world.body_count, 0);
	ENGINE_CHECK(!f.physics.rigid_body(keep).has_value());
	ENGINE_REQUIRE(static_cast<bool>(f.editor.undo(f.editor_ctx, f.editor.revision())));
	f.tick();
	ENGINE_CHECK(f.physics.authored_entities() == (std::vector<EntityId>{keep}));
	ENGINE_CHECK_EQ(f.physics.diagnostics().world.body_count, 1);

	// Replacing the scene (a load) drops bodies of entities that are not in the new scene.
	ENGINE_REQUIRE(static_cast<bool>(f.editor.execute(f.editor_ctx, f.editor.revision(), commands::ReplaceScene{SceneSnapshot{}})));
	f.tick();
	ENGINE_CHECK(f.physics.authored_entities().empty());
	ENGINE_CHECK_EQ(f.physics.diagnostics().world.body_count, 0);
}

ENGINE_TEST(physics_resources_are_released)
{
	const int worlds_before = live_world_count();
	const std::int64_t bytes_before = allocated_bytes();
	{
		Fixture f;
		f.ground();
		std::vector<EntityId> balls;
		for (int i = 0; i < 20; ++i) {
			balls.push_back(f.ball(1.0 + i));
		}
		f.physics.set_simulation_enabled(true);
		f.ticks(30);
		ENGINE_CHECK_EQ(live_world_count(), worlds_before + 1);
		for (EntityId id : balls) {
			ENGINE_CHECK(static_cast<bool>(f.author(id, std::nullopt, {})));
		}
		f.tick();
		ENGINE_CHECK_EQ(f.physics.diagnostics().world.body_count, 1);
		// Authoring a deleted entity is refused by the scene.
		ENGINE_REQUIRE(static_cast<bool>(f.editor.execute(f.editor_ctx, f.editor.revision(), commands::DeleteEntity{balls.front()})));
		const auto missing = f.author(balls.front(), body_of(BodyType::Dynamic), {sphere(0.5f)});
		ENGINE_CHECK(!missing && missing.error().code == ErrorCode::NotFound);
	}
	ENGINE_CHECK_EQ(live_world_count(), worlds_before);
	ENGINE_CHECK_EQ(allocated_bytes(), bytes_before);
}

// ---- Collision events --------------------------------------------------------------------------

ENGINE_TEST(collision_events_report_entity_ids)
{
	Fixture f;
	const EntityId ground = f.ground();
	const EntityId ball = f.ball(2.0, 0.5f, true);
	f.physics.set_simulation_enabled(true);

	bool began = false;
	for (int i = 0; i < 120 && !began; ++i) {
		f.tick();
		for (const CollisionEvent& e : f.physics.events()) {
			if (e.kind == CollisionEvent::Kind::ContactBegin) {
				began = true;
				ENGINE_CHECK((e.a == ground && e.b == ball) || (e.a == ball && e.b == ground));
			}
		}
	}
	ENGINE_CHECK(began);
}

ENGINE_TEST(sensor_events_report_entity_ids)
{
	Fixture f;
	const EntityId zone = f.create("trigger", at(0, 0, 0));
	ColliderComponent trigger = box({2.0f, 0.5f, 2.0f});
	trigger.sensor = true;
	trigger.events = true;
	ENGINE_REQUIRE(static_cast<bool>(f.author(zone, body_of(BodyType::Kinematic), {trigger})));

	const EntityId ball = f.create("ball", at(0, 3, 0));
	const ColliderComponent visitor = sphere(0.25f, true);
	ENGINE_REQUIRE(static_cast<bool>(f.author(ball, body_of(BodyType::Dynamic), {visitor})));

	f.physics.set_simulation_enabled(true);
	bool entered = false;
	bool left = false;
	for (int i = 0; i < 240; ++i) {
		f.tick();
		for (const CollisionEvent& e : f.physics.events()) {
			if (e.kind == CollisionEvent::Kind::SensorBegin) {
				entered = e.a == zone && e.b == ball;
			}
			if (e.kind == CollisionEvent::Kind::SensorEnd) {
				left = e.a == zone && e.b == ball;
			}
		}
	}
	ENGINE_CHECK(entered);
	ENGINE_CHECK(left);
}

// ---- Editor-facing API (C-4) -------------------------------------------------------------------

ENGINE_TEST(physics_components_are_validated_by_the_scene)
{
	Fixture f;
	const EntityId id = f.create("thing");
	const auto error_of = [&](commands::Command command) {
		const auto revision = f.editor.revision();
		auto result = f.editor.execute(f.editor_ctx, revision, std::move(command));
		ENGINE_CHECK(f.editor.revision() == revision);
		return result ? std::optional<ErrorCode>{} : std::optional<ErrorCode>(result.error().code);
	};
	ENGINE_CHECK(error_of(commands::SetRigidBody{999, RigidBodyComponent{}}) == ErrorCode::NotFound);
	ENGINE_CHECK(error_of(commands::SetColliders{999, {sphere(0.5f)}}) == ErrorCode::NotFound);
	RigidBodyComponent bad;
	bad.linear_damping = -1.0;
	ENGINE_CHECK(error_of(commands::SetRigidBody{id, bad}) == ErrorCode::InvalidArgument);
	bad = {};
	bad.linear_velocity.x = std::numeric_limits<double>::infinity();
	ENGINE_CHECK(error_of(commands::SetRigidBody{id, bad}) == ErrorCode::InvalidArgument);
	ENGINE_CHECK(error_of(commands::SetColliders{id, {sphere(-1.0f)}}) == ErrorCode::InvalidArgument);
	ColliderComponent zero_quat = box({1, 1, 1});
	zero_quat.rotation = {0, 0, 0, 0};
	ENGINE_CHECK(error_of(commands::SetColliders{id, {zero_quat}}) == ErrorCode::InvalidArgument);
	ColliderComponent bouncy = sphere(0.5f);
	bouncy.restitution = 1.5;
	ENGINE_CHECK(error_of(commands::SetColliders{id, {bouncy}}) == ErrorCode::InvalidArgument);
	const std::vector<ColliderComponent> too_many(engine::max_colliders_per_entity + 1, sphere(0.5f));
	ENGINE_CHECK(error_of(commands::SetColliders{id, too_many}) == ErrorCode::InvalidArgument);

	// Colliders without a body form a static collider.
	f.set_colliders(id, {sphere(0.5f)});
	f.tick();
	ENGINE_REQUIRE(f.physics.rigid_body(id).has_value());
	ENGINE_CHECK(f.physics.rigid_body(id)->type == BodyType::Static);
	ENGINE_REQUIRE(f.physics.body_state(id).has_value());
	ENGINE_CHECK(f.physics.body_state(id)->type == BodyType::Static);
	// Replacing the list updates the built colliders; an empty list removes the body.
	f.set_colliders(id, {sphere(1.0f), box({1, 1, 1})});
	f.tick();
	ENGINE_REQUIRE(f.physics.colliders(id).size() == 2);
	ENGINE_CHECK_EQ(std::get<SphereShape>(f.physics.colliders(id)[0].shape).radius, 1.0f);
	f.set_colliders(id, {});
	f.tick();
	ENGINE_CHECK(f.physics.colliders(id).empty());
	ENGINE_CHECK(!f.physics.rigid_body(id).has_value());
	ENGINE_CHECK(!f.physics.body_state(id).has_value());
}

ENGINE_TEST(scene_components_convert_to_physics_descriptions)
{
	ColliderComponent capsule;
	capsule.shape = ColliderShape::Capsule;
	capsule.center = {1, 2, 3};
	const double half = std::numbers::pi / 4.0; // 90 degrees about +Z: the local Y segment lies along -X.
	capsule.rotation = {0, 0, std::sin(half), std::cos(half)};
	capsule.radius = 0.25;
	capsule.half_height = 2;
	capsule.density = 10;
	capsule.friction = 0.2;
	capsule.restitution = 0.4;
	capsule.events = true;
	const Collider c = to_collider(capsule);
	const auto& shape = std::get<CapsuleShape>(c.shape);
	ENGINE_CHECK_NEAR(shape.point_a.x, 3.0, 1e-5);
	ENGINE_CHECK_NEAR(shape.point_b.x, -1.0, 1e-5);
	ENGINE_CHECK_NEAR(shape.point_a.y, 2.0, 1e-5);
	ENGINE_CHECK_NEAR(shape.point_b.z, 3.0, 1e-5);
	ENGINE_CHECK_EQ(shape.radius, 0.25f);
	ENGINE_CHECK(c.density == 10.0f && c.friction == 0.2f && c.restitution == 0.4f);
	ENGINE_CHECK(c.enable_contact_events && c.enable_sensor_events && !c.is_sensor);

	ColliderComponent offset_box = box({1, 2, 3});
	offset_box.center = {0, 1, 0};
	const auto offset_collider = to_collider(offset_box);
	const auto& b = std::get<BoxShape>(offset_collider.shape);
	ENGINE_CHECK(b.half_extents == (Vec3{1, 2, 3}) && b.local_pose.position == (Vec3{0, 1, 0}));
	ENGINE_CHECK(std::get<SphereShape>(to_collider(sphere(0.75f)).shape).radius == 0.75f);

	RigidBodyComponent thrown;
	thrown.kind = BodyKind::Kinematic;
	thrown.linear_velocity = {1, 2, 3};
	thrown.gravity_scale = 0.5;
	thrown.is_bullet = true;
	const RigidBody r = to_rigid_body(thrown);
	ENGINE_CHECK(r.type == BodyType::Kinematic && r.linear_velocity == (Vec3{1, 2, 3}) && r.gravity_scale == 0.5f && r.is_bullet);
	ENGINE_CHECK(to_rigid_body(std::nullopt).type == BodyType::Static);
}

ENGINE_TEST(collider_edits_rebuild_the_body)
{
	Fixture f;
	const EntityId ball = f.ball(1.0, 0.5f);
	f.tick();
	const float small_mass = f.physics.body_state(ball)->mass;
	f.set_colliders(ball, {sphere(1.0f)});
	ENGINE_CHECK_EQ(f.tick().rebuilt, std::size_t{1});
	ENGINE_CHECK_NEAR(f.physics.body_state(ball)->mass / small_mass, 8.0, 1e-3);
	ENGINE_CHECK_EQ(f.tick().rebuilt, std::size_t{0});
}

ENGINE_TEST(pause_keeps_velocity_and_reset_restores_authored_state)
{
	Fixture f;
	const EntityId ball = f.create("ball", at(0, 50, 0));
	RigidBodyComponent thrown = body_of(BodyType::Dynamic);
	thrown.linear_velocity = {3.0, 0.0, 0.0};
	ENGINE_REQUIRE(static_cast<bool>(f.author(ball, thrown, {sphere(0.5f)})));
	f.physics.set_simulation_enabled(true);
	f.ticks(30);
	const BodyState moving = *f.physics.body_state(ball);
	ENGINE_CHECK(moving.linear_velocity.y < -1.0f);

	f.physics.set_simulation_enabled(false);
	f.ticks(5);
	ENGINE_CHECK(f.physics.body_state(ball)->linear_velocity == moving.linear_velocity);
	ENGINE_CHECK(f.physics.body_state(ball)->pose == moving.pose);

	ENGINE_REQUIRE(static_cast<bool>(f.physics.reset_simulation(f.scene)));
	ENGINE_CHECK(f.physics.body_state(ball)->linear_velocity == (Vec3{3.0f, 0.0f, 0.0f}));
	ENGINE_CHECK(f.physics.events().empty());
}

ENGINE_TEST(debug_geometry_outlines_each_shape)
{
	Fixture f;
	const EntityId s = f.create("s", at(0, 0, 0));
	const EntityId b = f.create("b", at(5, 0, 0));
	const EntityId c = f.create("c", at(10, 0, 0));
	const EntityId t = f.create("t", at(15, 0, 0));
	ENGINE_REQUIRE(static_cast<bool>(f.author(s, body_of(BodyType::Static), {sphere(1.0f)})));
	ENGINE_REQUIRE(static_cast<bool>(f.author(b, body_of(BodyType::Kinematic), {box({1, 2, 3})})));
	ColliderComponent capsule; // Segment from (0, -1, 0) to (0, 1, 0).
	capsule.shape = ColliderShape::Capsule;
	capsule.radius = 0.5;
	capsule.half_height = 1;
	ENGINE_REQUIRE(static_cast<bool>(f.author(c, body_of(BodyType::Dynamic), {capsule})));
	ColliderComponent trigger = sphere(1.0f);
	trigger.sensor = true;
	ENGINE_REQUIRE(static_cast<bool>(f.author(t, body_of(BodyType::Kinematic), {trigger})));
	f.tick();

	DebugGeometryOptions options;
	options.circle_segments = 16;
	const DebugGeometry g = f.physics.debug_geometry(options);
	const auto count = [&](EntityId id) {
		return std::count_if(g.lines.begin(), g.lines.end(), [id](const DebugLine& l) { return l.entity == id; });
	};
	ENGINE_CHECK_EQ(count(s), 3 * 16);
	ENGINE_CHECK_EQ(count(b), 12);
	ENGINE_CHECK_EQ(count(c), 2 * 16 + 4 + 4 * 8);
	ENGINE_CHECK_EQ(count(t), 3 * 16);

	for (const DebugLine& line : g.lines) {
		if (line.entity == s) {
			ENGINE_CHECK(line.category == DebugCategory::Static);
			ENGINE_CHECK_NEAR(std::sqrt(line.a.x * line.a.x + line.a.y * line.a.y + line.a.z * line.a.z), 1.0, 1e-5);
		} else if (line.entity == b) {
			ENGINE_CHECK(line.category == DebugCategory::Kinematic);
			ENGINE_CHECK_NEAR(std::abs(line.a.x - 5.0f), 1.0, 1e-5);
		} else if (line.entity == c) {
			ENGINE_CHECK(line.category == DebugCategory::DynamicAwake);
			ENGINE_CHECK(line.a.y <= 1.5f + 1e-5f && line.a.y >= -1.5f - 1e-5f);
		} else if (line.entity == t) {
			ENGINE_CHECK(line.category == DebugCategory::Sensor);
		}
	}

	options.include_static = false;
	options.include_sensors = false;
	const DebugGeometry filtered = f.physics.debug_geometry(options);
	ENGINE_CHECK_EQ(filtered.lines.size(), static_cast<std::size_t>(12 + 2 * 16 + 4 + 4 * 8));
	const float sensor_alpha = default_color(DebugCategory::Sensor)[3];
	ENGINE_CHECK_EQ(sensor_alpha, 0.5f);
}

// ---- Play/stop workflow with the editor's undo history (C-1) -----------------------------------

ENGINE_TEST(play_stop_restore_keeps_editor_undo_valid)
{
	Fixture f;
	f.ground();
	const EntityId ball = f.ball(4.0);
	const std::size_t editor_history = f.editor.undo_size();

	const SceneSnapshot before_play = f.scene.snapshot();
	f.physics.set_simulation_enabled(true);
	f.ticks(60);
	ENGINE_CHECK(f.world_position(ball).y < 3.0f);

	// While physics owns the pose, undoing the editor change that created it is refused, not corrupted.
	const auto conflicted = f.editor.undo(f.editor_ctx, f.editor.revision());
	ENGINE_REQUIRE(!conflicted);
	ENGINE_CHECK(conflicted.error().code == ErrorCode::Conflict);

	// Stop: restore the pre-play scene through the runtime bus, then rebuild bodies from it.
	f.physics.set_simulation_enabled(false);
	ENGINE_REQUIRE(static_cast<bool>(f.runtime.execute(f.physics_ctx, f.runtime.revision(), commands::ReplaceScene{before_play})));
	ENGINE_REQUIRE(static_cast<bool>(f.physics.reset_simulation(f.scene)));
	ENGINE_CHECK_EQ(f.world_position(ball).y, 4.0f);
	ENGINE_CHECK_EQ(f.physics.body_state(ball)->pose.position.y, 4.0f);

	ENGINE_CHECK_EQ(f.editor.undo_size(), editor_history);
	ENGINE_CHECK(static_cast<bool>(f.editor.undo(f.editor_ctx, f.editor.revision())));
	ENGINE_CHECK(!f.scene.inspect(ball).has_value());
}

ENGINE_TEST(large_publish_is_split_into_bounded_transactions)
{
	Fixture f;
	const int count = 300;
	std::vector<commands::Command> creates;
	for (int i = 0; i < count; ++i) {
		creates.push_back(commands::CreateEntity{"ball", at(3.0 * (i % 20), 5.0, 3.0 * (i / 20)), 0, 0,
			physical(body_of(BodyType::Dynamic), {sphere(0.5f)})});
		if (creates.size() == commands::CommandBus::max_transaction || i == count - 1) {
			ENGINE_REQUIRE(static_cast<bool>(f.editor.execute(f.editor_ctx, f.editor.revision(), std::span<const commands::Command>(creates))));
			creates.clear();
		}
	}
	f.physics.set_simulation_enabled(true);
	const TickReport report = f.tick();
	ENGINE_CHECK_EQ(report.published, static_cast<std::size_t>(count));
	ENGINE_CHECK_EQ(report.transactions, std::size_t{2});
	ENGINE_CHECK_EQ(f.runtime.revision(), std::uint64_t{2});
}

ENGINE_TEST(calls_from_another_thread_are_rejected)
{
	Fixture f;
	f.ball(1.0);
	Result<void> result;
	std::thread worker([&] { result = f.physics.sync(f.scene); });
	worker.join();
	ENGINE_REQUIRE(!result);
	ENGINE_CHECK(result.error().code == ErrorCode::WrongThread);
}

// ---- Driven by engine::core's Application fixed-step scheduler (C-3) ---------------------------

namespace {

struct PhysicsClient final : ApplicationClient {
	std::optional<ScenePhysics> physics;
	std::unique_ptr<commands::CommandBus> runtime;
	EntityId ball = 0;
	std::uint64_t fixed_ticks = 0;
	bool failed = false;

	Result<void> on_start(Application& app) override
	{
		WorldConfig config;
		config.fixed_timestep = 10ms;
		auto created = ScenePhysics::create(config);
		if (!created) {
			return created.error();
		}
		physics.emplace(std::move(created.value()));
		runtime = std::make_unique<commands::CommandBus>(*app.scene(), 0);
		const commands::Context ctx{"host", all_grants};
		auto receipt = app.commands()->execute(ctx, app.commands()->revision(),
			commands::CreateEntity{"ball", at(0, 20, 0), 0, 0, physical(RigidBodyComponent{}, {sphere(0.5f)})});
		if (!receipt) {
			return receipt.error();
		}
		ball = receipt.value().created.front();
		physics->set_simulation_enabled(true);
		return {};
	}

	void on_fixed_update(Application& app, const FixedUpdate& update) override
	{
		++fixed_ticks;
		const commands::Context ctx{"physics", all_grants};
		if (!physics->fixed_update(update.delta, *app.scene(), *runtime, ctx)) {
			failed = true;
		}
	}

	void on_stop(Application&) noexcept override
	{
		// The runtime bus references the scene, which Application destroys after on_stop (C-3).
		runtime.reset();
		physics.reset();
	}
};

} // namespace

ENGINE_TEST(application_fixed_step_drives_scene_physics)
{
	PhysicsClient client;
	LoopConfig loop;
	loop.fixed_step = 10ms;
	loop.max_catch_up = 200;
	loop.max_frame = 2s;
	Application app(client, loop);
	ENGINE_REQUIRE(static_cast<bool>(app.start()));
	ENGINE_REQUIRE(static_cast<bool>(app.advance(1s)));
	ENGINE_CHECK_EQ(client.fixed_ticks, std::uint64_t{100});
	ENGINE_CHECK(!client.failed);
	const auto record = app.scene()->inspect(client.ball);
	ENGINE_REQUIRE(record.has_value());
	// 1 s of free fall from 20 m.
	ENGINE_CHECK_NEAR(record->transform.position.y, 20.0 - 0.5 * 9.81, 0.1);
	ENGINE_CHECK(static_cast<bool>(app.shutdown()));
	ENGINE_CHECK(!client.physics.has_value());
}

// ---- Runtime queries and forces ------------------------------------------------------------------

ENGINE_TEST(raycast_maps_hits_back_to_entities)
{
	Fixture f;
	const EntityId wall = f.create("wall", at(0, 0, -5), 0, physical(std::nullopt, {box({1, 1, 0.5f})}));
	const EntityId crate = f.create("crate", at(0, 0, -2), 0, physical(body_of(BodyType::Dynamic), {box({0.5f, 0.5f, 0.5f})}));
	f.physics.set_simulation_enabled(true);
	ENGINE_REQUIRE(static_cast<bool>(f.physics.sync(f.scene)));
	const auto hit = f.physics.raycast({0, 0, 0}, {0, 0, -1}, 20);
	ENGINE_REQUIRE(hit.has_value());
	ENGINE_CHECK_EQ(hit->entity, crate);
	ENGINE_CHECK_NEAR(hit->distance, 1.5f, 1e-3f);
	ENGINE_CHECK_NEAR(hit->normal.z, 1.0f, 1e-3f);
	RaycastFilter filter;
	filter.ignore = crate;
	const auto past = f.physics.raycast({0, 0, 0}, {0, 0, -1}, 20, filter);
	ENGINE_REQUIRE(past.has_value());
	ENGINE_CHECK_EQ(past->entity, wall);
	ENGINE_CHECK(!f.physics.raycast({0, 0, 0}, {0, 0, 1}, 20).has_value());
	ENGINE_CHECK(!f.physics.raycast({0, 0, 0}, {0, 0, -1}, 1).has_value()); // Too short.
	ENGINE_CHECK(!f.physics.raycast({0, 0, 0}, {0, 0, -3}, 20).has_value()); // Not a unit direction.
}

ENGINE_TEST(raycast_honors_scene_collision_filters)
{
	Fixture f;
	ColliderComponent decor = box({1, 1, 0.5f});
	decor.category = 4;
	const EntityId decoration = f.create("decor", at(0, 0, -2), 0, physical(std::nullopt, {decor}));
	const EntityId wall = f.create("wall", at(0, 0, -5), 0, physical(std::nullopt, {box({1, 1, 0.5f})}));
	ENGINE_REQUIRE(static_cast<bool>(f.physics.sync(f.scene)));
	ENGINE_CHECK_EQ(f.physics.raycast({0, 0, 0}, {0, 0, -1}, 20)->entity, decoration);
	RaycastFilter skip;
	skip.mask = ~std::uint64_t{4};
	ENGINE_CHECK_EQ(f.physics.raycast({0, 0, 0}, {0, 0, -1}, 20, skip)->entity, wall);
}

ENGINE_TEST(impulses_reach_dynamic_bodies_only_and_keep_no_scene_history)
{
	Fixture f;
	const EntityId crate = f.create("crate", at(0, 0.5, 0), 0, physical(body_of(BodyType::Dynamic), {box({0.5f, 0.5f, 0.5f})}));
	const EntityId wall = f.create("wall", at(5, 1, 0), 0, physical(std::nullopt, {box({0.5f, 1, 2})}));
	const EntityId platform = f.create("platform", at(-5, 1, 0), 0, physical(body_of(BodyType::Kinematic), {box({1, 0.2f, 1})}));
	f.ground();
	f.physics.set_simulation_enabled(true);
	f.ticks(5);
	const auto undo_steps = f.editor.undo_size();
	ENGINE_CHECK(f.physics.apply_impulse(crate, {5000, 0, 0}, {0, 0.5f, 0})); // 5 m/s on 1000 kg.
	ENGINE_CHECK(!f.physics.apply_impulse(wall, {500, 0, 0}, {5, 1, 0}));
	ENGINE_CHECK(!f.physics.apply_impulse(platform, {500, 0, 0}, {-5, 1, 0}));
	ENGINE_CHECK(!f.physics.apply_impulse(EntityId{9999}, {500, 0, 0}, {0, 0, 0}));
	ENGINE_CHECK(!f.physics.set_linear_velocity(wall, {1, 0, 0}));
	const float start = f.world_position(crate).x;
	f.ticks(30);
	ENGINE_CHECK(f.world_position(crate).x > start + 0.1f);
	ENGINE_CHECK_NEAR(f.world_position(wall).x, 5.0f, 1e-6f);
	ENGINE_CHECK_EQ(f.editor.undo_size(), undo_steps);
}

ENGINE_TEST(forces_after_an_entity_is_removed_are_refused_safely)
{
	Fixture f;
	const EntityId crate = f.create("crate", at(0, 3, 0), 0, physical(body_of(BodyType::Dynamic), {box({0.5f, 0.5f, 0.5f})}));
	f.physics.set_simulation_enabled(true);
	f.ticks(2);
	ENGINE_REQUIRE(static_cast<bool>(f.runtime.execute(f.physics_ctx, f.runtime.revision(), commands::DeleteEntity{crate})));
	// Before the next sync the body still exists, and touching it is harmless.
	(void)f.physics.apply_impulse(crate, {1, 0, 0}, {0, 3, 0});
	f.tick();
	ENGINE_CHECK(!f.physics.apply_impulse(crate, {1, 0, 0}, {0, 3, 0}));
	ENGINE_CHECK(!f.physics.body_state(crate).has_value());
	ENGINE_CHECK(!f.physics.raycast({0, 3, 5}, {0, 0, -1}, 20).has_value());
}

ENGINE_TEST(hit_events_report_impacts_above_the_threshold)
{
	Fixture f;
	f.ground();
	const EntityId crate = f.create("crate", at(0, 5, 0), 0, physical(body_of(BodyType::Dynamic), {box({0.5f, 0.5f, 0.5f}, true)}));
	f.physics.set_simulation_enabled(true);
	float fastest = 0.0f;
	for (int i = 0; i < 90; ++i) {
		f.tick();
		for (const CollisionEvent& e : f.physics.events()) {
			if (e.kind == CollisionEvent::Kind::Hit && (e.a == crate || e.b == crate)) {
				fastest = std::max(fastest, e.approach_speed);
			}
		}
	}
	ENGINE_CHECK(fastest > 8.0f); // Falling 4.5 m: about 9.4 m/s.
}

ENGINE_TEST(reset_and_restart_return_bodies_to_the_scene)
{
	Fixture f;
	f.ground();
	const EntityId crate = f.create("crate", at(0, 3, 0), 0, physical(body_of(BodyType::Dynamic), {box({0.5f, 0.5f, 0.5f})}));
	const SceneSnapshot authored = f.scene.snapshot();
	f.physics.set_simulation_enabled(true);
	f.ticks(60);
	ENGINE_CHECK(f.world_position(crate).y < 2.0f);
	ENGINE_REQUIRE(static_cast<bool>(f.runtime.execute(f.physics_ctx, f.runtime.revision(), commands::ReplaceScene{authored})));
	ENGINE_REQUIRE(static_cast<bool>(f.physics.reset_simulation(f.scene)));
	ENGINE_CHECK_NEAR(f.physics.body_state(crate)->pose.position.y, 3.0f, 1e-4f);
	ENGINE_CHECK_NEAR(f.physics.body_state(crate)->linear_velocity.y, 0.0f, 1e-5f);
}

// ---- Milestone 12, slice 1b: a sync looks only at what may have changed ------------------------------

namespace {

Transform scaled(double x, double y, double z, double sx, double sy, double sz)
{
	Transform t = at(x, y, z);
	t.scale = {sx, sy, sz};
	return t;
}

void check_pose(const std::optional<BodyState>& a, const std::optional<BodyState>& b)
{
	ENGINE_REQUIRE(a.has_value() == b.has_value());
	if (!a) {
		return;
	}
	ENGINE_CHECK(a->type == b->type);
	ENGINE_CHECK_NEAR(a->pose.position.x, b->pose.position.x, 1e-4);
	ENGINE_CHECK_NEAR(a->pose.position.y, b->pose.position.y, 1e-4);
	ENGINE_CHECK_NEAR(a->pose.position.z, b->pose.position.z, 1e-4);
	const Quat &p = a->pose.rotation, &q = b->pose.rotation;
	ENGINE_CHECK_NEAR(std::abs(p.x * q.x + p.y * q.y + p.z * q.z + p.w * q.w), 1.0, 1e-4);
	ENGINE_CHECK_NEAR(a->mass, b->mass, 1e-2 * (1.0 + double(b->mass)));
}

// What a bridge that followed every edit holds is what one made now builds from the scene.
void check_like_a_fresh_one(const Scene& scene, const ScenePhysics& followed, const GeometrySource& models = {})
{
	ScenePhysics fresh = make_physics();
	if (models) {
		fresh.set_geometry_source(models);
	}
	ENGINE_REQUIRE(static_cast<bool>(fresh.sync(scene)));
	const auto ids = fresh.authored_entities();
	ENGINE_REQUIRE((followed.authored_entities() == ids));
	for (const EntityId id : ids) {
		check_pose(followed.body_state(id), fresh.body_state(id));
	}
	const auto issues = followed.issues(), expected = fresh.issues();
	ENGINE_REQUIRE(issues.size() == expected.size());
	for (std::size_t i = 0; i < issues.size(); ++i) {
		ENGINE_CHECK_EQ(issues[i].entity, expected[i].entity);
		ENGINE_CHECK_EQ(issues[i].message, expected[i].message);
	}
	// The outlines are the colliders as built, world scale and all, at their bodies.
	const auto lines = followed.debug_geometry().lines, built = fresh.debug_geometry().lines;
	ENGINE_REQUIRE(lines.size() == built.size());
	for (std::size_t i = 0; i < lines.size(); ++i) {
		ENGINE_REQUIRE(lines[i].entity == built[i].entity);
		ENGINE_CHECK_NEAR(lines[i].a.x, built[i].a.x, 1e-3);
		ENGINE_CHECK_NEAR(lines[i].a.y, built[i].a.y, 1e-3);
		ENGINE_CHECK_NEAR(lines[i].a.z, built[i].a.z, 1e-3);
	}
}

double ms_of(const auto& work)
{
	const auto began = std::chrono::steady_clock::now();
	work();
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
}

double median_of(std::vector<double> values)
{
	std::sort(values.begin(), values.end());
	return values[values.size() / 2];
}

} // namespace

ENGINE_TEST(bodies_follow_a_moved_scaled_or_changed_parent)
{
	Fixture f;
	// Two groups with no physics of their own between the root and the bodies.
	const EntityId outer = f.create("outer", at(10, 0, 0));
	const EntityId inner = f.create("inner", at(0, 1, 0), outer);
	const EntityId wall = f.create("wall", at(0, 0, 2), inner, physical(body_of(BodyType::Static), {box({1, 1, 1})}));
	const EntityId crate = f.create("crate", at(3, 0, 0), inner, physical(body_of(BodyType::Dynamic), {sphere(0.5f)}));
	const EntityId other = f.create("other", at(0, 0, 50));
	const auto rebuilt = [&] { return f.tick().rebuilt; };
	ENGINE_CHECK_EQ(rebuilt(), std::size_t{2});
	ENGINE_CHECK_EQ(f.physics.body_state(wall)->pose.position.x, 10.0f);

	f.move(outer, at(20, 0, 0));
	TickReport report = f.tick();
	ENGINE_CHECK_EQ(report.scene_updates, std::size_t{2});
	ENGINE_CHECK_EQ(report.rebuilt, std::size_t{0});
	ENGINE_CHECK_EQ(f.physics.body_state(wall)->pose.position.x, 20.0f);
	ENGINE_CHECK_EQ(f.physics.body_state(crate)->pose.position.x, 23.0f);
	report = f.tick(); // Nothing moved: nothing to do.
	ENGINE_CHECK_EQ(report.scene_updates + report.rebuilt, std::size_t{0});

	// A parent's scale is baked into the colliders under it, so both are built anew.
	f.move(outer, scaled(20, 0, 0, 2, 2, 2));
	ENGINE_CHECK_EQ(rebuilt(), std::size_t{2});
	const auto hit = f.physics.raycast({20, 20, 4}, {0, -1, 0}, 40);
	ENGINE_REQUIRE(hit.has_value());
	ENGINE_CHECK_EQ(hit->entity, wall);
	ENGINE_CHECK_NEAR(hit->point.y, 4.0, 1e-3); // Up 1 x 2, and 1 x 2 of box.
	// Not uniform: the static box can take it, the dynamic body cannot.
	f.move(outer, scaled(20, 0, 0, 2, 1, 1));
	f.tick();
	ENGINE_CHECK_EQ(f.physics.issues().size(), std::size_t{1});
	ENGINE_CHECK(f.physics.body_state(wall).has_value() && !f.physics.body_state(crate).has_value());
	f.move(outer, at(20, 0, 0));
	f.tick();
	ENGINE_CHECK(f.physics.issues().empty() && f.physics.body_state(crate).has_value());

	// Its parent's scale stops being uniform in a move that keeps the body itself where it is, to the bit.
	const commands::Command squash[] = {commands::SetTransform{inner, scaled(0, 1, 0, 1, 2, 1)},
		commands::SetTransform{crate, scaled(3, 0, 0, 1, 0.5, 1)}};
	const auto before = f.scene.world_transform(crate)->matrix;
	ENGINE_REQUIRE(static_cast<bool>(f.editor.execute(f.editor_ctx, f.editor.revision(), std::span<const commands::Command>(squash))));
	ENGINE_REQUIRE((f.scene.world_transform(crate)->matrix == before));
	f.tick();
	ENGINE_CHECK_EQ(f.physics.issues().size(), std::size_t{1});
	ENGINE_REQUIRE(static_cast<bool>(f.editor.undo(f.editor_ctx, f.editor.revision())));
	f.tick();
	ENGINE_CHECK(f.physics.issues().empty());

	// Another parent: the body goes along, and follows the new one from then on.
	ENGINE_REQUIRE(static_cast<bool>(f.editor.execute(f.editor_ctx, f.editor.revision(), commands::SetParent{wall, other})));
	f.tick();
	ENGINE_CHECK_EQ(f.physics.body_state(wall)->pose.position.z, 52.0f);
	f.move(other, at(0, 0, 60));
	f.tick();
	ENGINE_CHECK_EQ(f.physics.body_state(wall)->pose.position.z, 62.0f);
	check_like_a_fresh_one(f.scene, f.physics);
}

ENGINE_TEST(a_kinematic_body_under_a_moved_parent_is_swept_and_stops)
{
	Fixture f;
	const EntityId platform = f.create("platform", at(0, 0, 0));
	const EntityId lift = f.create("lift", at(0, 1, 0), platform, physical(body_of(BodyType::Kinematic), {box({1, 0.1f, 1})}));
	f.physics.set_simulation_enabled(true);
	f.tick();
	for (int i = 1; i <= 5; ++i) {
		f.move(platform, at(0.05 * i, 0, 0));
		f.tick();
		ENGINE_CHECK_NEAR(f.physics.body_state(lift)->linear_velocity.x, 3.0, 1e-2); // 0.05 m a tick.
	}
	f.ticks(2);
	ENGINE_CHECK_EQ(f.physics.body_state(lift)->linear_velocity.x, 0.0f);
	ENGINE_CHECK_NEAR(f.physics.body_state(lift)->pose.position.x, 0.25, 1e-4);
	// Stopped by a sync after a pause too.
	f.move(platform, at(0.3, 0, 0));
	f.tick();
	f.physics.set_simulation_enabled(false);
	f.tick();
	ENGINE_CHECK_EQ(f.physics.body_state(lift)->linear_velocity.x, 0.0f);
}

ENGINE_TEST(following_random_edits_gives_what_a_fresh_bridge_builds)
{
	Fixture f;
	// Our own numbers, the same on every platform. Two of them are never drawn in one call's arguments: the compiler chooses
	// which comes first there. Each into a variable, in the order MSVC took when this was written, so it is still that run.
	std::uint32_t state = 12345;
	const auto roll = [&](std::size_t n) {
		state = state * 1664525u + 1013904223u;
		return std::size_t(state >> 16) % n;
	};
	const auto random_transform = [&] {
		static constexpr double sizes[] = {1, 1, 1, 0.5, 2};
		const double s = sizes[roll(5)];
		const double sy = roll(6) == 0 ? 2 * s : s;
		const double z = double(roll(21)) - 10, y = double(roll(21)) - 10, x = double(roll(21)) - 10;
		Transform t = scaled(x, y, z, s, sy, s);
		const double angle = double(roll(8)) * std::numbers::pi / 4;
		if (roll(2) == 0) {
			t.rotation = {0, std::sin(angle / 2), 0, std::cos(angle / 2)};
		}
		return t;
	};
	const auto random_body = [&]() -> std::optional<RigidBodyComponent> {
		static constexpr BodyType types[] = {BodyType::Static, BodyType::Kinematic, BodyType::Dynamic};
		const auto pick = roll(4);
		return pick == 3 ? std::nullopt : std::optional(body_of(types[pick]));
	};
	const auto random_colliders = [&] {
		std::vector<ColliderComponent> out;
		if (roll(4) != 0) out.push_back(box({0.5f, 1.0f, 0.5f}));
		if (roll(4) == 0) out.push_back(sphere(0.5f));
		return out;
	};
	const auto random_physical = [&] {
		auto colliders = random_colliders();
		const auto body = random_body();
		return physical(body, std::move(colliders));
	};
	for (int i = 0; i < 12; ++i) {
		const auto parts = random_physical();
		f.create("start", random_transform(), 0, parts);
	}
	int accepted = 0;
	for (int step = 0; step < 900; ++step) {
		const auto ids = f.scene.ids();
		const EntityId id = ids.empty() ? 0 : ids[roll(ids.size())];
		const EntityId to = ids.empty() || roll(4) == 0 ? 0 : ids[roll(ids.size())];
		const auto run = [&](commands::Command c) { accepted += static_cast<bool>(f.editor.execute(f.editor_ctx, f.editor.revision(), std::move(c))); };
		// A refused edit (a cycle, say) changes nothing, which is checked as well.
		switch (roll(16)) {
		case 12: // Milestone 12, slice 1c: a copied subtree, several made at once, and structural changes in one batch or given up.
			if (ids.size() < 40) run(commands::DuplicateEntity{id, ""});
			break;
		case 13:
			if (ids.size() < 40) {
				run(commands::CreateEntities{{{"one", random_transform(), to, 0, random_physical()},
					{"two", random_transform(), f.scene.next_id(), 0, random_physical()}}});
			}
			break;
		case 14: {
			const commands::Command batch[] = {commands::SetParent{id, to}, commands::SetTransform{id, random_transform()},
				commands::DeleteEntity{ids[roll(ids.size())]}, commands::CreateEntity{"made", random_transform(), id, 0, random_physical()}};
			accepted += static_cast<bool>(f.editor.execute(f.editor_ctx, f.editor.revision(), std::span<const commands::Command>(batch)));
			break;
		}
		case 15:
			ENGINE_REQUIRE(static_cast<bool>(f.editor.begin_transaction("Given up")));
			for (auto n = roll(5); n > 0; --n) {
				const auto now = f.scene.ids();
				const EntityId one = now[roll(now.size())];
				switch (roll(4)) {
				case 0: run(commands::DeleteEntity{one}); break;
				case 1: run(commands::SetParent{one, now[roll(now.size())]}); break;
				case 2: run(commands::CreateEntity{"made", random_transform(), one, 0, random_physical()}); break;
				default: run(commands::SetTransform{one, random_transform()}); break;
				}
				if (f.scene.ids().empty()) break;
				if (roll(3) == 0) ENGINE_REQUIRE(static_cast<bool>(f.physics.sync(f.scene)));
			}
			ENGINE_REQUIRE(static_cast<bool>(f.editor.abort_transaction(f.editor_ctx)));
			break;
		case 0:
			if (ids.size() < 40) run(commands::CreateEntity{"made", random_transform(), to, 0, random_physical()});
			break;
		case 1:
			if (ids.size() > 8) run(commands::DeleteEntity{id});
			break;
		case 2:
			run(commands::SetParent{id, to});
			break;
		case 3:
			run(commands::SetRigidBody{id, random_body()});
			break;
		case 4:
			run(commands::SetColliders{id, random_colliders()});
			break;
		case 5:
			(void)f.editor.undo(f.editor_ctx, f.editor.revision());
			break;
		case 6:
			(void)f.editor.redo(f.editor_ctx, f.editor.revision());
			break;
		case 7: // A drag given up.
			ENGINE_REQUIRE(static_cast<bool>(f.editor.begin_transaction("Drag")));
			run(commands::SetTransform{id, random_transform()});
			if (roll(2) == 0) ENGINE_REQUIRE(static_cast<bool>(f.physics.sync(f.scene)));
			ENGINE_REQUIRE(static_cast<bool>(f.editor.abort_transaction(f.editor_ctx)));
			break;
		default:
			run(commands::SetTransform{id, random_transform()});
			break;
		}
		if (roll(4) != 0) { // Sometimes several edits between two syncs.
			ENGINE_REQUIRE(static_cast<bool>(f.physics.sync(f.scene)));
			check_like_a_fresh_one(f.scene, f.physics);
		}
	}
	ENGINE_CHECK(accepted > 300);
}

// The same while the world runs: bodies fall and publish, kinematic ones are swept, stopped and placed, and mesh and
// hull colliders come and go. After a tick every body is where the scene has its entity, so a bridge made now agrees.
// Moves are short enough for a sweep to arrive in its tick.
ENGINE_TEST(following_random_edits_while_simulating_gives_what_a_fresh_bridge_builds)
{
	Fixture f;
	std::vector<Vec3> corners;
	for (int i = 0; i < 8; ++i) corners.push_back({(i & 1) ? 0.3f : -0.3f, (i & 2) ? 0.3f : -0.3f, (i & 4) ? 0.3f : -0.3f});
	const auto soup = make_triangle_soup(corners, {0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5});
	const GeometrySource models = [&](const engine::AssetRef&, std::string&) { return soup; };
	f.physics.set_geometry_source(models);
	f.physics.set_simulation_enabled(true);

	std::uint32_t state = 777; // Drawn as in the case above: never two in one call's arguments.
	const auto roll = [&](std::size_t n) {
		state = state * 1664525u + 1013904223u;
		return std::size_t(state >> 16) % n;
	};
	const auto near_home = [&] {
		const double z = double(roll(5)) * 0.25 - 0.5, y = double(roll(5)) * 0.25 - 0.5, x = double(roll(5)) * 0.25 - 0.5;
		return at(x, y, z);
	};
	const auto random_body = [&]() -> std::optional<RigidBodyComponent> {
		static constexpr BodyType types[] = {BodyType::Static, BodyType::Kinematic, BodyType::Kinematic, BodyType::Dynamic};
		const auto pick = roll(5);
		if (pick == 4) return std::nullopt;
		auto body = body_of(types[pick]);
		body.lock_rotation = true;
		return body;
	};
	const auto random_colliders = [&] {
		std::vector<ColliderComponent> out;
		if (roll(5) == 0) return out;
		ColliderComponent c = box({0.25f, 0.25f, 0.25f});
		if (const auto pick = roll(5); pick >= 3) {
			c.shape = pick == 3 ? ColliderShape::Mesh : ColliderShape::Hull;
			c.model = engine::AssetRef{0x77, "block.obj"};
		} else if (pick == 2) {
			c = sphere(0.25f);
		}
		c.category = 2; // They pass through each other and rest on the floor.
		c.mask = 1;
		out.push_back(c);
		return out;
	};
	const auto random_physical = [&] {
		auto colliders = random_colliders();
		const auto body = random_body();
		return physical(body, std::move(colliders));
	};

	ColliderComponent floor = box({50, 0.5f, 50});
	floor.category = 1;
	f.create("floor", at(0, -3, 0), 0, physical(std::nullopt, {floor}));
	std::vector<EntityId> groups; // Only these are parents, and have no physics.
	for (int i = 0; i < 3; ++i) groups.push_back(f.create("group", near_home()));
	const auto is_group = [&](EntityId id) { return std::ranges::find(groups, id) != groups.end(); };
	for (int i = 0; i < 12; ++i) {
		const auto parts = random_physical();
		const EntityId parent = roll(2) ? groups[roll(3)] : 0;
		const auto where = near_home();
		f.create("start", where, parent, parts);
	}
	f.tick();

	int swept = 0, rested = 0, placed_still = 0, fell = 0;
	for (int step = 0; step < 600; ++step) {
		std::vector<std::pair<EntityId, engine::WorldTransform>> before;
		for (const EntityId id : f.physics.authored_entities()) before.emplace_back(id, *f.scene.world_transform(id));
		bool only_moves = true;
		EntityId placed = 0;
		const auto edits = roll(3);
		for (std::size_t i = 0; i < edits; ++i) {
			std::vector<EntityId> pieces;
			for (const EntityId id : f.scene.ids())
				if (id != 1 && !is_group(id)) pieces.push_back(id);
			const EntityId id = pieces[roll(pieces.size())];
			// Refused is a mesh collider on a body that moves; it changes nothing.
			const auto run = [&](commands::Command c) { (void)f.editor.execute(f.editor_ctx, f.editor.revision(), std::move(c)); };
			const auto pick = roll(18);
			only_moves = only_moves && pick >= 7 && pick < 16;
			switch (pick) {
			case 16: // Milestone 12, slice 1c.
				if (pieces.size() < 24) run(commands::DuplicateEntity{id, ""});
				break;
			case 17: // Several structural changes given up, sometimes after a tick that saw them.
				f.ticks(2);
				ENGINE_REQUIRE(static_cast<bool>(f.editor.begin_transaction("Given up")));
				run(commands::CreateEntity{"brief", near_home(), groups[roll(3)], 0, random_physical()});
				run(commands::SetParent{id, roll(2) ? groups[roll(3)] : 0});
				run(commands::DeleteEntity{pieces[roll(pieces.size())]});
				if (roll(2)) f.tick();
				ENGINE_REQUIRE(static_cast<bool>(f.editor.abort_transaction(f.editor_ctx)));
				break;
			case 0:
				if (pieces.size() < 24) run(commands::CreateEntity{"made", near_home(), roll(2) ? groups[roll(3)] : 0, 0, random_physical()});
				break;
			case 1:
				if (pieces.size() > 8) run(commands::DeleteEntity{id});
				break;
			case 2:
				run(commands::SetParent{id, roll(2) ? groups[roll(3)] : 0});
				break;
			case 3:
				run(commands::SetRigidBody{id, random_body()});
				break;
			case 4:
				run(commands::SetColliders{id, random_colliders()});
				break;
			case 5: { // A group's scale is baked into the colliders under it.
				f.ticks(2); // Whatever was swept stops first: a body built anew for its scale keeps its velocity.
				Transform t = near_home();
				t.scale = roll(4) == 0 ? engine::Vec3{1, 1.5, 1} : roll(2) ? engine::Vec3{1.5, 1.5, 1.5} : engine::Vec3{1, 1, 1};
				run(commands::SetTransform{groups[roll(3)], t});
				break;
			}
			case 6:
				f.ticks(2);
				(void)f.editor.undo(f.editor_ctx, f.editor.revision());
				break;
			case 7:
			case 8:
				if (f.physics.place(id)) placed = id;
				break;
			case 9: {
				const EntityId group = groups[roll(3)];
				Transform t = near_home();
				t.scale = f.scene.local_transform(group)->scale;
				run(commands::SetTransform{group, t});
				break;
			}
			default:
				run(commands::SetTransform{id, near_home()});
				break;
			}
		}
		std::vector<std::pair<EntityId, bool>> kinematic; // And whether the edits moved it.
		for (const auto& [id, was] : before) {
			const auto now = f.scene.world_transform(id);
			const auto body = f.physics.body_state(id);
			if (now && body && body->type == BodyType::Kinematic) kinematic.emplace_back(id, now->matrix != was.matrix);
		}
		fell += int(f.tick().published);
		check_like_a_fresh_one(f.scene, f.physics, models);
		if (!only_moves) {
			continue; // A body built anew is not swept.
		}
		for (const auto& [id, moved] : kinematic) {
			const auto body = f.physics.body_state(id);
			ENGINE_REQUIRE(body.has_value());
			const Vec3 v = body->linear_velocity;
			const bool moving = v.x != 0 || v.y != 0 || v.z != 0;
			if (id == placed) {
				ENGINE_CHECK(!moving);
				placed_still += !moved;
			} else if (edits < 2 || placed == 0) { // Two edits may place two, of which the last is known.
				ENGINE_CHECK_EQ(moving, moved);
				++(moved ? swept : rested);
			}
		}
	}
	std::cout << swept << " swept, " << rested << " at rest, " << placed_still << " placed where they were, " << fell << " poses published\n";
	ENGINE_CHECK(swept > 30 && rested > 300 && placed_still > 5 && fell > 300);
}

ENGINE_TEST(syncing_another_scene_builds_that_scenes_bodies)
{
	Fixture f;
	const EntityId wall = f.create("wall", at(1, 0, 0), 0, physical(std::nullopt, {box({1, 1, 1})}));
	f.tick();
	Fixture g;
	ENGINE_REQUIRE(g.create("wall", at(7, 0, 0), 0, physical(std::nullopt, {box({1, 1, 1})})) == wall);
	ENGINE_REQUIRE(static_cast<bool>(f.physics.sync(g.scene)));
	ENGINE_CHECK_EQ(f.physics.body_state(wall)->pose.position.x, 7.0f);
	g.move(wall, at(8, 0, 0));
	ENGINE_REQUIRE(static_cast<bool>(f.physics.sync(g.scene)));
	ENGINE_CHECK_EQ(f.physics.body_state(wall)->pose.position.x, 8.0f);
	ENGINE_REQUIRE(static_cast<bool>(f.physics.sync(f.scene)));
	ENGINE_CHECK_EQ(f.physics.body_state(wall)->pose.position.x, 1.0f);
}

ENGINE_TEST(a_tick_of_twenty_thousand_static_boxes_meets_its_time)
{
	SceneSnapshot district;
	constexpr int side = 142;
	for (int i = 0; i < 20'000; ++i) {
		engine::EntityRecord piece;
		piece.id = EntityId(i + 1);
		piece.name = "piece_" + std::to_string(i + 1);
		piece.transform = at(4.0 * (i % side), 1, 4.0 * (i / side));
		piece.components = physical(body_of(BodyType::Static), {box({1, 1, 1})});
		piece.components.mesh = engine::MeshComponent{};
		district.entities.push_back(std::move(piece));
	}
	district.next_id = 20'001;
	const auto run = [&](int crates, bool walker) {
		SceneSnapshot s = district;
		for (int i = 0; i < crates; ++i) {
			engine::EntityRecord crate;
			crate.id = s.next_id++;
			crate.name = "crate";
			crate.transform = at(4.0 * (i % 10) + 2, 1, 4.0 * (i / 10) + 2);
			auto body = body_of(BodyType::Dynamic);
			body.gravity_scale = 0;
			body.linear_velocity = {0, 0.5, 0}; // Awake all along.
			crate.components = physical(body, {box({0.5f, 0.5f, 0.5f})});
			s.entities.push_back(std::move(crate));
		}
		Scene scene;
		commands::CommandBus bus{scene, 0};
		const commands::Context ctx{"test", all_grants};
		ENGINE_REQUIRE(static_cast<bool>(bus.execute(ctx, bus.revision(), commands::ReplaceScene{s})));
		ScenePhysics physics = make_physics();
		physics.set_simulation_enabled(true);
		const double first = ms_of([&] { ENGINE_REQUIRE(static_cast<bool>(physics.sync(scene))); });
		std::vector<double> took;
		for (int i = 0; i < 121; ++i) {
			if (walker) { // One piece moved each tick, as a script would.
				ENGINE_REQUIRE(static_cast<bool>(bus.execute(ctx, bus.revision(), commands::SetTransform{1, at(0.01 * i, 1, 0)})));
			}
			took.push_back(ms_of([&] {
				const auto report = physics.fixed_update(physics.config().fixed_timestep, scene, bus, ctx);
				ENGINE_REQUIRE(static_cast<bool>(report));
				ENGINE_CHECK_EQ(report.value().published, std::size_t(crates));
			}));
		}
		// A tick after a structural change: every component is compared once more. A rename leaves the bridge's entries
		// as they are, a new body adds one and a deleted one takes one out of the middle.
		const auto after = [&](const auto& change) {
			std::vector<double> ticks;
			for (int i = 0; i < 9; ++i) {
				ENGINE_REQUIRE(static_cast<bool>(bus.execute(ctx, bus.revision(), change(i))));
				ticks.push_back(ms_of([&] { ENGINE_REQUIRE(static_cast<bool>(physics.fixed_update(physics.config().fixed_timestep, scene, bus, ctx))); }));
			}
			return median_of(ticks);
		};
		const double renamed = after([](int i) { return commands::Command(commands::RenameEntity{2, "renamed " + std::to_string(i)}); });
		const double came = after([](int i) {
			return commands::Command(commands::CreateEntity{"new", at(-10.0 - 4 * i, 1, 0), 0, 0, physical(body_of(BodyType::Static), {box({1, 1, 1})})});
		});
		const double went = after([](int i) { return commands::Command(commands::DeleteEntity{EntityId(10'000 + i)}); });
		ENGINE_CHECK_EQ(physics.authored_entities().size(), std::size_t(20'000 + crates));
		std::cout << "20000 static boxes, " << crates << " crates awake" << (walker ? ", one box moved a tick" : "") << ": physics takes " << median_of(took)
				  << " ms a tick, " << *std::ranges::max_element(took) << " at most; " << renamed << " in a tick after a rename, " << came
				  << " after a new body, " << went << " after a deleted one; the first sync " << first << " ms\n";
		return std::pair{median_of(took), std::max({renamed, came, went})};
	};
	const auto [still, still_changed] = run(0, false);
	const auto [moving, moving_changed] = run(100, true);
#ifdef NDEBUG // An unoptimized build is not what the times are for.
	ENGINE_CHECK(still < 2);
	ENGINE_CHECK(moving < 2);
	// No target: a loose bound, so that a tick after a structural change does not go back to what it was (28 to 33 ms
	// with the code before slice 1b, 5800X).
	ENGINE_CHECK(still_changed < 15);
	ENGINE_CHECK(moving_changed < 15);
#else
	(void)still;
	(void)moving;
	(void)still_changed;
	(void)moving_changed;
#endif
}

// Milestone 14: whether a character's capsule has room at a place. collide_mover alone cannot say: once the capsule's
// segment is inside a box it gives no plane.
ENGINE_TEST(a_character_fits_only_where_nothing_solid_is_inside_its_capsule)
{
	Scene scene;
	commands::CommandBus bus{scene, 0};
	const commands::Context context{"test", all_grants};
	const auto add = [&](const char* name, Transform t, Components c) {
		auto made = bus.execute(context, bus.revision(), commands::Command(commands::CreateEntity{name, t, 0, 0, std::move(c)}));
		ENGINE_REQUIRE(static_cast<bool>(made));
		return made.value().created.front();
	};
	add("Floor", at(0, -0.5, 0), physical({}, {box({20, 0.5f, 20})}));
	add("Cupboard", at(5, 1.5, 0), physical({}, {box({1, 1.5f, 1})}));
	add("Chair", at(-3, 0.225, 0), physical(body_of(BodyType::Kinematic), {box({0.22f, 0.225f, 0.22f})}));
	add("Crate", at(0, 0.3, 4), physical(body_of(BodyType::Dynamic), {box({0.3f, 0.3f, 0.3f})}));
	auto trigger = box({1, 1, 1});
	trigger.sensor = true;
	add("Trigger", at(0, 1, -5), physical({}, {trigger}));
	ColliderComponent capsule;
	capsule.shape = ColliderShape::Capsule;
	capsule.radius = 0.3;
	capsule.half_height = 0.6;
	capsule.center = {0, 0.9, 0};
	const auto hero = add("Hero", at(0, 0, 0), physical(body_of(BodyType::Kinematic), {capsule}));
	auto physics = make_physics();
	ENGINE_REQUIRE(static_cast<bool>(physics.sync(scene)));

	ENGINE_CHECK(physics.character_fits(scene, hero, {0, 0, 0}));       // Where it stands: the floor and its own body do not count.
	ENGINE_CHECK(physics.character_fits(scene, hero, {0, -0.005f, 0})); // As deep in the floor as one that stands rests.
	ENGINE_CHECK(!physics.character_fits(scene, hero, {0, -0.05f, 0}));
	ENGINE_CHECK(physics.character_fits(scene, hero, {0, 0, -5}));      // A trigger is nothing solid.
	ENGINE_CHECK(!physics.character_fits(scene, hero, {-3, 0, 0}));     // On the chair,
	ENGINE_CHECK(physics.character_fits(scene, hero, {-3, 0, 0.55f}));  // before it,
	ENGINE_CHECK(!physics.character_fits(scene, hero, {0, 0, 4}));      // on the crate,
	ENGINE_CHECK(!physics.character_fits(scene, hero, {4.5f, 0, 0}));   // and well inside the cupboard,
	std::array<MoverPlane, 8> planes;
	const auto mover = physics.character_capsule(hero);
	ENGINE_REQUIRE(mover.has_value());
	RaycastFilter filter;
	filter.ignore = hero;
	const std::size_t found = physics.collide_mover({4.5f, 0.05f, 0}, *mover, filter, planes);
	ENGINE_CHECK(found == 0);                                    // where the mover's query finds nothing.
	const auto floor_like = add("No capsule", at(9, 1, 9), physical({}, {box({0.1f, 0.1f, 0.1f})}));
	ENGINE_REQUIRE(static_cast<bool>(physics.sync(scene)));
	ENGINE_CHECK(!physics.character_fits(scene, floor_like, {0, 0, 0}));
	ENGINE_CHECK(!physics.character_fits(scene, 12345, {0, 0, 0}));
	// No place at all is no free place.
	const float nan = std::numeric_limits<float>::quiet_NaN(), infinite = std::numeric_limits<float>::infinity();
	ENGINE_CHECK(!physics.character_fits(scene, hero, {nan, 0, 0}));
	ENGINE_CHECK(!physics.character_fits(scene, hero, {0, infinite, 0}));
}

// The world sees a move at the next sync. Until then a thing counts where it was and where the scene has it.
ENGINE_TEST(a_character_fits_neither_where_a_moved_thing_was_nor_where_it_goes)
{
	Scene scene;
	commands::CommandBus bus{scene, 0};
	const commands::Context context{"test", all_grants};
	const auto add = [&](const char* name, Transform t, Components c, EntityId parent = 0) {
		auto made = bus.execute(context, bus.revision(), commands::Command(commands::CreateEntity{name, t, parent, 0, std::move(c)}));
		ENGINE_REQUIRE(static_cast<bool>(made));
		return made.value().created.front();
	};
	const auto move = [&](EntityId id, Transform t) {
		ENGINE_REQUIRE(static_cast<bool>(bus.execute(context, bus.revision(), commands::Command(commands::SetTransform{id, t}))));
	};
	ColliderComponent capsule;
	capsule.shape = ColliderShape::Capsule;
	capsule.radius = 0.3;
	capsule.half_height = 0.6;
	capsule.center = {0, 0.9, 0};
	ColliderComponent ball;
	ball.shape = ColliderShape::Sphere;
	ball.radius = 0.4;
	auto trigger = box({0.5f, 0.5f, 0.5f});
	trigger.sensor = true;
	ColliderComponent model;
	model.shape = ColliderShape::Mesh;
	model.model = engine::AssetRef{0x77, "wall.obj"};
	const auto hero = add("Hero", at(0, 0, 0), physical(body_of(BodyType::Kinematic), {capsule}));
	const auto door = add("Door", at(10, 1, 0), physical({}, {box({0.05f, 1, 0.8f})}));
	const auto chair = add("Chair", at(10, 0.5, 5), physical(body_of(BodyType::Kinematic), {ball}));
	const auto other = add("Other", at(10, 0, 10), physical(body_of(BodyType::Kinematic), {capsule}));
	const auto zone = add("Zone", at(10, 1, 15), physical({}, {trigger}));
	const auto wall = add("Wall", at(10, 0, 20), physical({}, {model}));
	const auto desk = add("Desk", at(20, 0, 0), {});
	const auto drawer = add("Drawer", at(0, 0.6, 0), physical(body_of(BodyType::Kinematic), {box({0.2f, 0.1f, 0.2f})}), desk);
	auto physics = make_physics();
	// A square standing up, 2 m wide, seen from both sides.
	const auto soup = make_triangle_soup({{-1, 0, 0}, {1, 0, 0}, {1, 2, 0}, {-1, 2, 0}}, {0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2});
	physics.set_geometry_source([soup](const engine::AssetRef&, std::string&) { return soup; });
	physics.set_simulation_enabled(true);
	ENGINE_REQUIRE(static_cast<bool>(physics.sync(scene)));
	ENGINE_CHECK(physics.issues().empty());
	const Vec3 here{0, 0, 0};
	ENGINE_CHECK(physics.character_fits(scene, hero, here));
	for (const EntityId id : {door, chair, other, wall}) {
		const Transform was = scene.inspect(id)->transform;
		Transform to = was;
		to.position.x = 0.1;
		to.position.z = 0;
		move(id, to);
		ENGINE_CHECK(!physics.character_fits(scene, hero, here));
		ENGINE_CHECK(!physics.character_fits(scene, hero, {float(was.position.x), 0, float(was.position.z)}));
		move(id, was);
		ENGINE_CHECK(physics.character_fits(scene, hero, here));
	}
	// Turned, not moved: a door that swings through the place.
	Transform hinge = at(0, 1, 0.9);
	move(door, hinge);
	ENGINE_CHECK(!physics.character_fits(scene, hero, here));
	hinge.rotation = {0, std::sin(std::numbers::pi / 4), 0, std::cos(std::numbers::pi / 4)};
	move(door, hinge);
	ENGINE_CHECK(physics.character_fits(scene, hero, here));
	// Under a parent that moved; and neither a trigger nor the character's own new place counts.
	move(desk, at(0, 0, 0));
	ENGINE_CHECK(!physics.character_fits(scene, hero, here));
	move(desk, at(20, 0, 0));
	move(zone, at(0, 1, 0));
	move(hero, at(0, 0, 0.1));
	ENGINE_CHECK(physics.character_fits(scene, hero, here));
	ENGINE_CHECK(scene.inspect(drawer).has_value());
	// Asking moved nothing: the bodies are where they were.
	const auto door_body = physics.body_state(door);
	ENGINE_REQUIRE(door_body.has_value());
	ENGINE_CHECK_NEAR(door_body->pose.position.x, 10.0f, 1e-6);
}

// Milestone 14, slice 2c: whether a box is free, how deep a thing would be in somebody, and what stands beside.
ENGINE_TEST(a_box_is_free_and_a_door_is_in_somebody_as_deep_as_it_is)
{
	Scene scene;
	commands::CommandBus bus{scene, 0};
	const commands::Context context{"test", all_grants};
	const auto add = [&](const char* name, Transform t, Components c) {
		auto made = bus.execute(context, bus.revision(), commands::Command(commands::CreateEntity{name, t, 0, 0, std::move(c)}));
		ENGINE_REQUIRE(static_cast<bool>(made));
		return made.value().created.front();
	};
	ColliderComponent capsule;
	capsule.shape = ColliderShape::Capsule;
	capsule.radius = 0.3;
	capsule.half_height = 0.6;
	capsule.center = {0, 0.9, 0};
	auto trigger = box({0.5f, 0.5f, 0.5f});
	trigger.sensor = true;
	const auto hero = add("Hero", at(0, 0, 0), physical(body_of(BodyType::Kinematic), {capsule}));
	const auto table = add("Table", at(5, 0.35, 0), physical({}, {box({0.7f, 0.4f, 0.4f})}));
	add("Zone", at(5, 1.2, 0), physical({}, {trigger}));
	const auto door = add("Door", at(3, 1, 0), physical(body_of(BodyType::Kinematic), {box({0.02f, 1, 0.5f})}));
	auto physics = make_physics();
	physics.set_simulation_enabled(true);
	ENGINE_REQUIRE(static_cast<bool>(physics.sync(scene)));
	const Vec3 half{0.2f, 0.1f, 0.2f};
	const auto free = [&](float x, float y, float z, std::span<const EntityId> beside = {}) { return physics.box_free(scene, Pose{{x, y, z}, {}}, half, beside); };
	ENGINE_CHECK(free(5, 0.86f, 0)); // On the table's top at 0.75, a centimetre over it; in a trigger, which is nothing solid.
	ENGINE_CHECK(!free(5, 0.80f, 0));
	const std::array<EntityId, 1> the_table{table}, the_door{door};
	ENGINE_CHECK(free(5, 0.80f, 0, the_table));
	ENGINE_CHECK(!free(3.1f, 1, 0));
	ENGINE_CHECK(free(3.1f, 1, 0, the_door));
	ENGINE_CHECK(!free(0.4f, 1, 0)); // Somebody stands there.
	// The door 0.02 m thick to each side, beside a capsule of 0.3 m: they touch at 0.32.
	for (const double depth : {-0.05, 0.0, 0.002, 0.03, 0.12}) {
		engine::WorldTransform to = *scene.world_transform(door);
		to.matrix[12] = 0.32 - depth;
		const float in = physics.depth_in(door, to, hero);
		ENGINE_CHECK_NEAR(in, std::max(depth, 0.0), 0.0011);
	}
	ENGINE_CHECK_EQ(physics.depth_in(table, *scene.world_transform(hero), door), 0.0f); // Not a character.
	// Beside: whoever is about to step away from the door is not kept by it.
	ENGINE_CHECK(!physics.character_fits(scene, hero, {3.1f, 0, 0}));
	ENGINE_CHECK(physics.character_fits(scene, hero, {3.1f, 0, 0}, the_door));
}

// Milestone 14, slice 5b: which things a limb is in, and how deep.
ENGINE_TEST(a_capsule_is_in_each_solid_as_deep_as_it_is)
{
	Scene scene;
	commands::CommandBus bus{scene, 0};
	const commands::Context context{"test", all_grants};
	const auto add = [&](const char* name, Transform t, Components c) {
		auto made = bus.execute(context, bus.revision(), commands::Command(commands::CreateEntity{name, t, 0, 0, std::move(c)}));
		ENGINE_REQUIRE(static_cast<bool>(made));
		return made.value().created.front();
	};
	auto trigger = box({5, 5, 5});
	trigger.sensor = true;
	const auto wall = add("Wall", at(1, 1, 0), physical({}, {box({0.1f, 1, 1}), box({0.05f, 1, 1})})); // Its near face at 0.9; two colliders, told of once.
	const auto post = add("Post", at(-1, 1, 0), physical(body_of(BodyType::Kinematic), {box({0.1f, 1, 1})}));
	add("Zone", at(0, 1, 0), physical({}, {trigger}));
	auto physics = make_physics();
	physics.set_simulation_enabled(true);
	ENGINE_REQUIRE(static_cast<bool>(physics.sync(scene)));
	const auto at_x = [&](float x, const RaycastFilter& filter = {}) { return physics.capsule_in(scene, {x, 0.5f, 0}, {x, 1.5f, 0}, 0.1f, filter); };
	ENGINE_CHECK(at_x(0).empty());
	ENGINE_CHECK(at_x(0.79f).empty()); // A centimetre of air.
	const auto in = at_x(0.83f);
	ENGINE_REQUIRE(in.size() == 1);
	ENGINE_CHECK_EQ(in[0].entity, wall);
	ENGINE_CHECK_NEAR(in[0].depth, 0.03, 0.001);
	const auto through = at_x(1.0f);
	ENGINE_REQUIRE(through.size() == 1);
	ENGINE_CHECK_EQ(through[0].depth, 0.1f); // No more is known than all of it.
	RaycastFilter past;
	past.ignore = wall;
	ENGINE_CHECK(at_x(0.83f, past).empty());
	// A part that has moved since the last sync counts where the scene has it.
	auto moved = *scene.local_transform(post);
	moved.position.x = -0.95;
	ENGINE_REQUIRE(static_cast<bool>(bus.execute(context, bus.revision(), commands::Command(commands::SetTransform{post, moved}))));
	const auto now = at_x(-0.80f);
	ENGINE_REQUIRE(now.size() == 1);
	ENGINE_CHECK_NEAR(now[0].depth, 0.05, 0.001);
}
