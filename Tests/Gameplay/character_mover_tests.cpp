// The character mover (Milestone 10, slice 4) against the real scene, command bus and Box3D world, with no window:
// levels built from scene commands, a character driven through Game as a play session ticks it, positions read back.

#include "engine/gameplay/game.h"
#include "engine/test/test.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::gameplay;

namespace {

constexpr std::chrono::nanoseconds fixed_step{16'666'667};

Transform at(double x, double y, double z)
{
	Transform t;
	t.position = {x, y, z};
	return t;
}

ColliderComponent box(Vec3 half, double density = 1000, double friction = 0.7)
{
	ColliderComponent c;
	c.half_extents = half;
	c.density = density;
	c.friction = friction;
	return c;
}

RigidBodyComponent body(BodyKind kind)
{
	RigidBodyComponent b;
	b.kind = kind;
	b.enable_sleep = false;
	return b;
}

struct Level {
	Scene scene;
	commands::CommandBus bus{scene, 0};
	commands::Context context{"test", 3};
	std::unique_ptr<physics::ScenePhysics> world;
	std::unique_ptr<Game> game;
	EntityId hero = 0;

	Level()
	{
		auto created = physics::ScenePhysics::create();
		ENGINE_REQUIRE(static_cast<bool>(created));
		world = std::make_unique<physics::ScenePhysics>(std::move(created.value()));
		world->set_simulation_enabled(true);
	}

	EntityId add(const char* name, Transform t, Components c = {}, EntityId parent = 0)
	{
		auto r = bus.execute(context, bus.revision(), commands::Command(commands::CreateEntity{name, t, parent, 0, std::move(c)}));
		ENGINE_REQUIRE(static_cast<bool>(r));
		return r.value().created.front();
	}

	// The floor's top is y = 0.
	EntityId floor()
	{
		Components c;
		c.colliders = {box({40, 0.5, 40})};
		return add("Floor", at(0, -0.5, 0), c);
	}

	// A static block from the floor up to `height`, filling z in [z_far, z_near], 8 m wide.
	EntityId block(double height, double z_near, double z_far)
	{
		Components c;
		c.colliders = {box({4, height / 2, (z_near - z_far) / 2})};
		return add("Block", at(0, height / 2, (z_near + z_far) / 2), c);
	}

	// A ramp of `degrees` whose top face starts at the floor at z = -2 and rises towards -Z for 12 m.
	EntityId ramp(double degrees)
	{
		const double a = degrees * std::numbers::pi / 180;
		const double half_length = 6, half_thickness = 0.5;
		// The top face's middle, then the box's centre below it along the face's normal (0, cos a, sin a).
		const double sy = half_length * std::sin(a), sz = -2 - half_length * std::cos(a);
		Transform t = at(0, sy - half_thickness * std::cos(a), sz - half_thickness * std::sin(a));
		t.rotation = {std::sin(a / 2), 0, 0, std::cos(a / 2)};
		Components c;
		c.colliders = {box({4, half_thickness, half_length})};
		return add("Ramp", t, c);
	}

	// A point on that ramp's top face, `along` metres up it from its foot.
	static Vec3 on_ramp(double degrees, double along)
	{
		const double a = degrees * std::numbers::pi / 180;
		return {0, along * std::sin(a), -2 - along * std::cos(a)};
	}

	// A character whose feet are at its origin: a kinematic capsule of radius 0.3, 1.8 m tall, driven by the game.
	EntityId character(Vec3 feet, std::vector<std::pair<std::string, double>> values = {})
	{
		Components c;
		c.body = body(BodyKind::Kinematic);
		ColliderComponent capsule;
		capsule.shape = ColliderShape::Capsule;
		capsule.radius = 0.3;
		capsule.half_height = 0.6;
		capsule.center = {0, 0.9, 0};
		c.colliders = {capsule};
		c.behaviors = {{"character_mover", std::move(values)}};
		hero = add("Hero", at(feet.x, feet.y, feet.z), c);
		return hero;
	}

	void begin()
	{
		ENGINE_REQUIRE(static_cast<bool>(world->sync(scene)));
		game = Game::create(scene, bus, *world, fixed_step);
		ENGINE_REQUIRE(game != nullptr);
		ENGINE_CHECK(game->setup_issues().empty());
		ENGINE_REQUIRE(game->is_character(hero));
		game->start();
	}

	// One tick as PlaySession runs it: the game, then (scripts and) the characters, the step, the rules.
	void tick(double x = 0, double z = 0, bool jump = false)
	{
		game->set_input({});
		game->pre_physics();
		if (x != 0 || z != 0) {
			game->character_move(hero, x, z);
		}
		if (jump) {
			game->character_jump(hero);
		}
		game->move_characters();
		ENGINE_REQUIRE(static_cast<bool>(world->fixed_update(fixed_step, scene, bus, context)));
		game->post_physics();
	}

	void ticks(int count, double x = 0, double z = 0)
	{
		for (int i = 0; i < count; ++i) {
			tick(x, z);
		}
	}

	Vec3 position(EntityId id) const { return scene.inspect(id)->transform.position; }
	const CharacterState& state() const { return *game->character(hero); }
};

// Walks the character at the given step height for two seconds; where its feet end up.
Vec3 walk_onto_step(double height)
{
	Level l;
	l.floor();
	l.block(height, -2, -6);
	l.character({0, 0, 0});
	l.begin();
	l.ticks(10);
	l.ticks(120, 0, -3);
	return l.position(l.hero);
}

} // namespace

ENGINE_TEST(a_character_stands_on_the_floor_and_walks)
{
	Level l;
	l.floor();
	l.character({0, 0.2, 0});
	l.begin();
	l.ticks(30);
	ENGINE_CHECK(l.state().grounded);
	const Vec3 rest = l.position(l.hero);
	ENGINE_CHECK_NEAR(rest.y, 0.0, 0.02);
	l.ticks(60, 3, 0);
	const Vec3 walked = l.position(l.hero);
	// A second at 3 m/s, less the tenth of a second it takes to reach that speed at 30 m/s^2.
	ENGINE_CHECK_NEAR(walked.x, 2.85, 0.05);
	ENGINE_CHECK_NEAR(walked.y, rest.y, 0.01);
	const physics::Vec3 velocity = l.state().velocity;
	ENGINE_CHECK_NEAR(velocity.x, 3.0, 1e-3);
	// It turned to face +X: yaw of +90 degrees about +Y.
	ENGINE_CHECK_NEAR(l.state().yaw, std::numbers::pi / 2, 0.01);
}

ENGINE_TEST(a_character_climbs_a_step_of_34_cm_and_not_one_of_36)
{
	const Vec3 low = walk_onto_step(0.34);
	ENGINE_CHECK(low.z < -3.0);
	ENGINE_CHECK_NEAR(low.y, 0.34, 0.02);
	const Vec3 high = walk_onto_step(0.36);
	ENGINE_CHECK(high.z > -2.0);
	ENGINE_CHECK_NEAR(high.y, 0.0, 0.02);
}

ENGINE_TEST(a_character_walks_up_44_degrees_and_not_up_46)
{
	{
		Level l;
		l.floor();
		l.ramp(44);
		l.character({0, 0, 0});
		l.begin();
		l.ticks(10);
		l.ticks(90, 0, -3);
		const Vec3 p = l.position(l.hero);
		ENGINE_CHECK(p.y > 1.5);
		ENGINE_CHECK(l.state().grounded);
	}
	{
		Level l;
		l.floor();
		l.ramp(46);
		l.character({0, 0, 0});
		l.begin();
		l.ticks(10);
		l.ticks(90, 0, -3);
		const Vec3 p = l.position(l.hero);
		ENGINE_CHECK(p.y < 0.3);
		ENGINE_CHECK(p.z > -2.5);
	}
}

// Milestone 11: the limit itself can be walked, though the ramp's normal may come out a rounding steeper.
ENGINE_TEST(a_character_walks_up_a_slope_of_exactly_its_max_slope)
{
	for (const double degrees : {45.0, 40.0}) {
		Level l;
		l.floor();
		l.ramp(degrees);
		l.character({0, 0, 0}, {{"max_slope", degrees}});
		l.begin();
		l.ticks(10);
		l.ticks(90, 0, -3);
		ENGINE_CHECK(l.position(l.hero).y > 1.5);
		ENGINE_CHECK(l.state().grounded);
	}
}

ENGINE_TEST(a_character_stands_on_44_degrees_and_slides_down_46)
{
	const auto stand = [](double degrees) {
		Level l;
		l.floor();
		l.ramp(degrees);
		const Vec3 start = Level::on_ramp(degrees, 4);
		l.character({start.x, start.y + 0.05, start.z});
		l.begin();
		l.ticks(120);
		return std::pair{start, l.position(l.hero)};
	};
	const auto [start44, end44] = stand(44);
	ENGINE_CHECK(std::abs(end44.y - start44.y) < 0.1);
	ENGINE_CHECK(std::abs(end44.z - start44.z) < 0.1);
	const auto [start46, end46] = stand(46);
	ENGINE_CHECK(end46.y < start46.y - 1.5);
	ENGINE_CHECK(end46.z > start46.z + 1.5);
}

ENGINE_TEST(a_character_keeps_to_the_ground_down_30_degrees_at_8_m_per_s)
{
	Level l;
	l.floor();
	l.ramp(30);
	const Vec3 start = Level::on_ramp(30, 11);
	l.character({start.x, start.y + 0.02, start.z}, {{"acceleration", 200}});
	l.begin();
	l.ticks(10);
	ENGINE_REQUIRE(l.state().grounded);
	int airborne = 0, ticks = 0;
	while (l.position(l.hero).z < -2.5 && ticks < 300) {
		l.tick(0, 8);
		++ticks;
		if (!l.state().grounded) {
			++airborne;
		}
	}
	ENGINE_CHECK(ticks < 300);
	ENGINE_CHECK_EQ(airborne, 0);
	const physics::Vec3 velocity = l.state().velocity;
	ENGINE_CHECK_NEAR(velocity.z, 8.0, 0.01);
}

ENGINE_TEST(a_character_does_not_tunnel_through_a_5_cm_wall_at_20_m_per_s)
{
	Level l;
	l.floor();
	Components wall;
	wall.colliders = {box({4, 1.5, 0.025})};
	l.add("Wall", at(0, 1.5, -3), wall);
	l.character({0, 0, 0}, {{"acceleration", 2000}});
	l.begin();
	l.ticks(10);
	for (int i = 0; i < 60; ++i) {
		l.tick(0, -20);
		ENGINE_CHECK(l.position(l.hero).z > -3.0 + 0.025 + 0.3 - 0.02);
	}
}

ENGINE_TEST(a_jump_rises_its_jump_height)
{
	for (const double height : {1.2, 0.5}) {
		Level l;
		l.floor();
		l.character({0, 0, 0}, {{"jump_height", height}});
		l.begin();
		l.ticks(20);
		const double ground = l.position(l.hero).y;
		l.tick(0, 0, true);
		ENGINE_CHECK(l.state().jumped);
		double top = ground;
		for (int i = 0; i < 90; ++i) {
			top = std::max(top, l.position(l.hero).y);
			l.tick();
		}
		ENGINE_CHECK_NEAR(top - ground, height, 0.02);
		// And it landed again.
		ENGINE_CHECK(l.state().grounded);
		ENGINE_CHECK_NEAR(l.position(l.hero).y, ground, 0.02);
	}
}

// Milestone 11: the air time a graph is fed is 0 at the end of every grounded tick, and one step more at the end of each
// tick in the air, from the jump to the landing.
ENGINE_TEST(air_time_is_zero_on_the_ground_and_one_step_more_each_tick_in_the_air)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.begin();
	l.ticks(20);
	ENGINE_REQUIRE(l.state().grounded);
	ENGINE_CHECK_EQ(l.state().air_time, 0.0);
	const double step = std::chrono::duration<double>(fixed_step).count();
	l.tick(0, 0, true);
	double previous = 0;
	int airborne = 0;
	bool landed = false;
	for (int i = 0; i < 120 && !landed; ++i) {
		const CharacterState s = l.state();
		if (s.grounded) {
			ENGINE_CHECK_EQ(s.air_time, 0.0);
			landed = airborne > 0;
		} else {
			++airborne;
			ENGINE_CHECK_NEAR(s.air_time, previous + step, 1e-9);
			previous = s.air_time;
		}
		if (!landed) l.tick();
	}
	ENGINE_CHECK(airborne > 10);
	ENGINE_CHECK(landed);
	ENGINE_CHECK_NEAR(previous, airborne * step, 1e-9);
}

ENGINE_TEST(a_jump_works_within_coyote_time_of_walking_off_a_ledge)
{
	// Runs off a 2 m ledge and presses jump `late` ticks after leaving it; whether it jumped.
	const auto off_ledge = [](int late) {
		Level l;
		l.floor();
		l.block(2, 2, -2);
		l.character({0, 2, 0});
		l.begin();
		l.ticks(10);
		ENGINE_REQUIRE(l.state().grounded);
		int guard = 0;
		while (l.state().grounded && guard++ < 120) {
			l.tick(0, -4);
		}
		ENGINE_REQUIRE(!l.state().grounded);
		for (int i = 0; i < late; ++i) {
			l.tick(0, -4);
		}
		l.tick(0, -4, true);
		return l.state().jumped && l.state().velocity.y > 0;
	};
	ENGINE_CHECK(off_ledge(0));
	ENGINE_CHECK(off_ledge(3));
	ENGINE_CHECK(!off_ledge(9));
}

ENGINE_TEST(a_jump_pressed_just_before_landing_is_kept_for_the_jump_buffer)
{
	// Falls from 1.5 m; presses jump `early` ticks before the tick it lands on (or none); whether it jumped after.
	const auto fall = [](int early) {
		Level l;
		l.floor();
		l.character({0, 1.5, 0});
		l.begin();
		int landed = 0;
		{
			Level probe;
			probe.floor();
			probe.character({0, 1.5, 0});
			probe.begin();
			while (!probe.state().grounded && landed < 200) {
				probe.tick();
				++landed;
			}
		}
		bool jumped = false;
		for (int i = 1; i <= landed + 10; ++i) {
			l.tick(0, 0, early > 0 && i == landed - early);
			jumped = jumped || l.state().jumped;
		}
		return jumped;
	};
	ENGINE_CHECK(fall(3));
	ENGINE_CHECK(!fall(12));
}

ENGINE_TEST(a_character_pushes_a_light_crate_but_not_a_heavy_one)
{
	// A crate in its way; how far the crate went in two seconds of walking into it.
	const auto push = [](double half, double density) {
		Level l;
		l.floor();
		Components c;
		c.body = body(BodyKind::Dynamic);
		c.colliders = {box({half, half, half}, density, 0.3)};
		const auto crate = l.add("Crate", at(0, half, -2), c);
		l.character({0, 0, 0});
		l.begin();
		l.ticks(10);
		const double before = l.position(crate).z;
		l.ticks(120, 0, -3);
		// It never walked into the crate.
		ENGINE_CHECK(l.position(l.hero).z > l.position(crate).z + half + 0.3 - 0.03);
		return before - l.position(crate).z;
	};
	// 12.5 kg: 400 N is well over its friction.
	ENGINE_CHECK(push(0.25, 100) > 1.0);
	// 2 t: 400 N is under its friction, and the character's own body does not shove it either.
	ENGINE_CHECK(push(0.5, 2000) < 0.02);
}

ENGINE_TEST(a_character_rides_a_moving_kinematic_box)
{
	Level l;
	l.floor();
	Components platform;
	platform.body = body(BodyKind::Kinematic);
	platform.colliders = {box({1.5, 0.25, 1.5})};
	platform.behaviors = {{"mover", {{"ax", 0}, {"ay", 0.25}, {"az", 0}, {"bx", 10}, {"by", 0.25}, {"bz", 0}, {"speed", 1}}}};
	const auto box_id = l.add("Platform", at(0, 0.25, 0), platform);
	l.character({0, 0.55, 0});
	l.begin();
	l.ticks(20);
	ENGINE_REQUIRE(l.state().grounded);
	ENGINE_CHECK_EQ(l.state().ground, box_id);
	const Vec3 start = l.position(l.hero);
	const double box_start = l.position(box_id).x;
	l.ticks(120);
	const double carried = l.position(l.hero).x - start.x;
	const double moved = l.position(box_id).x - box_start;
	ENGINE_CHECK_NEAR(moved, 2.0, 0.05);
	ENGINE_CHECK_NEAR(carried, moved, 0.05);
	ENGINE_CHECK_NEAR(l.position(l.hero).y, start.y, 0.02);
	ENGINE_CHECK(l.state().grounded);
}

ENGINE_TEST(a_character_rides_a_lift_up_and_down_on_its_top)
{
	// A lift from y 0.25 to 3.25 and back at 2 m/s: 90 ticks each way.
	Level l;
	l.floor();
	Components platform;
	platform.body = body(BodyKind::Kinematic);
	platform.colliders = {box({1.5, 0.25, 1.5})};
	platform.behaviors = {{"mover", {{"ax", 0}, {"ay", 0.25}, {"az", 0}, {"bx", 0}, {"by", 3.25}, {"bz", 0}, {"speed", 2}}}};
	const auto lift = l.add("Lift", at(0, 0.25, 0), platform);
	l.character({0, 0.55, 0});
	l.begin();
	// Settle at the bottom first: the lift runs from the first tick, so the character lands on it rising.
	l.ticks(10);
	ENGINE_REQUIRE(l.state().grounded);
	double worst = 0;
	int off = 0;
	for (int i = 0; i < 200; ++i) {
		l.tick();
		const double top = l.position(lift).y + 0.25;
		const double gap = l.position(l.hero).y - top;
		// The tick after the lift turns, the character still follows the velocity of the step before (a known
		// one-tick error); everywhere else its feet stay on the lift's top, neither sunk into it nor left behind.
		const bool turning = std::abs(top - 3.5) < 0.1 || std::abs(top - 0.5) < 0.1;
		if (!turning) {
			worst = std::max(worst, std::abs(gap));
		}
		off += l.state().grounded && l.state().ground == lift ? 0 : 1;
	}
	ENGINE_CHECK(worst < 0.012);
	ENGINE_CHECK_EQ(off, 0);
	// It went up and came down with the lift.
	ENGINE_CHECK(l.position(lift).y < 3.0);
}

ENGINE_TEST(a_sensor_capsule_is_not_what_a_character_walks_with)
{
	// A trigger capsule of radius 1.5 listed before the solid one of 0.3: the character still stops 0.3 m from a wall.
	Level l;
	l.floor();
	l.block(2, -2, -6);
	Components c;
	c.body = body(BodyKind::Kinematic);
	ColliderComponent trigger;
	trigger.shape = ColliderShape::Capsule;
	trigger.radius = 1.5;
	trigger.half_height = 0.2;
	trigger.center = {0, 1.7, 0};
	trigger.sensor = true;
	ColliderComponent solid;
	solid.shape = ColliderShape::Capsule;
	solid.radius = 0.3;
	solid.half_height = 0.6;
	solid.center = {0, 0.9, 0};
	c.colliders = {trigger, solid};
	c.behaviors = {{"character_mover", {}}};
	l.hero = l.add("Hero", at(0, 0, 0), c);
	l.begin();
	const auto capsule = l.world->character_capsule(l.hero);
	ENGINE_REQUIRE(capsule.has_value());
	ENGINE_CHECK_NEAR(capsule->radius, 0.3, 1e-6);
	l.ticks(10);
	l.ticks(90, 0, -3);
	const Vec3 p = l.position(l.hero);
	ENGINE_CHECK_NEAR(p.z, -2.0 + 0.3, 0.03);
	ENGINE_CHECK_NEAR(p.y, 0.0, 0.02);
}

ENGINE_TEST(a_game_of_characters_alone_has_no_time_limit)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.begin();
	l.ticks(60);
	const HudState hud = l.game->hud();
	ENGINE_CHECK(!hud.timed);
	ENGINE_CHECK_EQ(hud.time_limit, 0.0);
	ENGINE_CHECK_EQ(hud.time_remaining, 0.0);
	ENGINE_CHECK(l.game->phase() == GamePhase::Playing);
	// A game_mode makes it the timed game it was.
	Level timed;
	timed.floor();
	Components rules;
	rules.behaviors = {{"game_mode", {{"time_limit", 30}}}};
	timed.add("Rules", at(0, 0, 0), rules);
	timed.character({0, 0, 0});
	timed.begin();
	timed.ticks(60);
	const HudState clock = timed.game->hud();
	ENGINE_CHECK(clock.timed);
	ENGINE_CHECK_NEAR(clock.time_limit, 30.0, 1e-9);
	ENGINE_CHECK_NEAR(clock.time_remaining, 29.0, 0.02);
}

ENGINE_TEST(the_same_inputs_give_the_same_positions_bit_for_bit)
{
	const auto run = [] {
		Level l;
		l.floor();
		l.block(0.3, -3, -5);
		l.ramp(30);
		Components c;
		c.body = body(BodyKind::Dynamic);
		c.colliders = {box({0.25, 0.25, 0.25}, 100, 0.3)};
		l.add("Crate", at(1, 0.25, -1), c);
		l.character({0, 0, 2});
		l.begin();
		std::vector<Vec3> path;
		for (int i = 0; i < 240; ++i) {
			const double t = i / 60.0;
			l.tick(2 * std::sin(t), -4 * std::cos(0.5 * t), i % 50 == 25);
			path.push_back(l.position(l.hero));
		}
		return path;
	};
	const auto first = run();
	const auto second = run();
	ENGINE_REQUIRE(first.size() == second.size());
	bool same = true;
	for (std::size_t i = 0; i < first.size(); ++i) {
		same = same && first[i].x == second[i].x && first[i].y == second[i].y && first[i].z == second[i].z;
	}
	ENGINE_CHECK(same);
	// It went somewhere.
	ENGINE_CHECK(std::abs(first.back().z - first.front().z) > 1.0);
}

ENGINE_TEST(the_behavior_needs_a_kinematic_root_with_a_capsule)
{
	Level l;
	l.floor();
	Components c;
	c.body = body(BodyKind::Dynamic);
	c.colliders = {box({0.3, 0.9, 0.3})};
	c.behaviors = {{"character_mover", {}}};
	const auto wrong = l.add("Wrong", at(0, 1, 0), c);
	ENGINE_REQUIRE(static_cast<bool>(l.world->sync(l.scene)));
	auto game = Game::create(l.scene, l.bus, *l.world, fixed_step);
	ENGINE_REQUIRE(game != nullptr);
	ENGINE_CHECK(!game->is_character(wrong));
	const auto issues = game->setup_issues();
	ENGINE_REQUIRE(issues.size() == 1);
	ENGINE_CHECK(issues[0].find("kinematic body, a capsule collider") != std::string::npos);
	ENGINE_CHECK(!game->character_move(wrong, 1, 0));
	ENGINE_CHECK(game->character(wrong) == nullptr);
}

ENGINE_TEST(input_moves_a_character_relative_to_the_view)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	// A camera looking down +X (yaw -90 degrees about +Y turns -Z to +X).
	Components view;
	view.camera = CameraComponent{};
	view.camera->primary = true;
	Transform t = at(-4, 2, 0);
	t.rotation = {0, std::sin(-std::numbers::pi / 4), 0, std::cos(-std::numbers::pi / 4)};
	l.add("Camera", t, view);
	l.begin();
	l.ticks(10);
	InputFrame forward;
	forward.held[static_cast<std::size_t>(Action::MoveForward)] = true;
	for (int i = 0; i < 60; ++i) {
		l.game->set_input(forward);
		l.game->pre_physics();
		l.game->move_characters();
		ENGINE_REQUIRE(static_cast<bool>(l.world->fixed_update(fixed_step, l.scene, l.bus, l.context)));
		l.game->post_physics();
	}
	const Vec3 p = l.position(l.hero);
	ENGINE_CHECK(p.x > 3.5);
	ENGINE_CHECK(std::abs(p.z) < 0.01);
}

// Milestone 10, slice 6: a ramp of a model's triangles (a Mesh collider) is walked up as a box ramp is.
ENGINE_TEST(a_character_walks_up_a_mesh_ramp)
{
	Level l;
	l.floor();
	// 30 degrees, 8 m wide, rising towards -Z from the floor at z = -2 for 12 m along its face.
	const float rise = 6.0f, run = 12.0f * std::cos(30.0f * std::numbers::pi_v<float> / 180);
	std::vector<physics::Vec3> points{{-4, 0, -2}, {4, 0, -2}, {4, rise, -2 - run}, {-4, rise, -2 - run}};
	auto ramp = physics::make_triangle_soup(std::move(points), {0, 1, 3, 1, 2, 3});
	l.world->set_geometry_source([ramp](const AssetRef& model, std::string& problem) -> std::shared_ptr<const physics::TriangleSoup> {
		if (model.path == "ramp.obj") return ramp;
		problem = "no such model";
		return nullptr;
	});
	ColliderComponent mesh;
	mesh.shape = ColliderShape::Mesh;
	mesh.model = AssetRef{1, "ramp.obj"};
	Components c;
	c.colliders = {mesh};
	l.add("Ramp", at(0, 0, 0), c);
	l.character({0, 0, 0});
	l.begin();
	ENGINE_CHECK(l.world->diagnostics().issues.empty());
	l.ticks(10);
	l.ticks(120, 0, -3);
	const Vec3 p = l.position(l.hero);
	ENGINE_CHECK(p.z < -4.0);
	// On the face: its height there is (distance past the foot) * tan 30.
	ENGINE_CHECK_NEAR(p.y, (-2 - p.z) * std::tan(30.0 * std::numbers::pi / 180), 0.05);
	ENGINE_CHECK(l.state().grounded);
}

// Milestone 12, slice 4: placed pieces stop a character and carry it, though they are no entities. Beyond the 128th, so on
// a second body, one is stepped up onto and one blocks.
ENGINE_TEST(a_character_is_blocked_by_an_instance_and_stands_on_one)
{
	Level l;
	std::vector<Transform> placements;
	for (int i = 0; i < 130; ++i) placements.push_back(at(0, 0, 100 + 3 * i)); // Out of the way.
	placements.push_back(at(0, -0.5, 0));      // What it starts on: the top at y = 0.
	placements.back().scale = {8, 1, 8};
	placements.push_back(at(0, -0.35, -8));    // 15 cm higher.
	placements.back().scale = {8, 1, 8};
	placements.push_back(at(0, 1.5, -9));      // A wall across it, its near face at z = -8.8.
	placements.back().scale = {8, 3, 0.4};
	Components c;
	c.mesh = MeshComponent{};
	c.instances = InstancesComponent{InstanceCollision::Box, true, InstanceList(placements)};
	const EntityId set = l.add("Street", {}, c);
	l.character({0, 0, 0});
	l.begin();
	l.ticks(10);
	ENGINE_CHECK(l.state().grounded);
	ENGINE_CHECK_EQ(l.state().ground, set);
	ENGINE_CHECK_NEAR(l.position(l.hero).y, 0.0, 0.02);
	l.ticks(240, 0, -4);
	const Vec3 p = l.position(l.hero);
	ENGINE_CHECK_NEAR(p.y, 0.15, 0.02);
	ENGINE_CHECK_NEAR(p.z, -8.5, 0.03); // The capsule's radius from the wall.
	ENGINE_CHECK(l.state().grounded);
	// The wall is taken away, and the way is free.
	ENGINE_REQUIRE(static_cast<bool>(l.bus.execute(l.context, l.bus.revision(), commands::Command(commands::RemoveInstances{set, {132}}))));
	l.ticks(60, 0, -2);
	ENGINE_CHECK(l.position(l.hero).z < -10);
}

// Milestone 10, slice 6: the move axes from a stick walk a character at the speed they say.
ENGINE_TEST(a_stick_half_way_walks_a_character_at_half_speed)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.begin();
	l.ticks(10);
	for (int i = 0; i < 60; ++i) {
		InputFrame in;
		in.move_y = 0.5f;
		l.game->set_input(in);
		l.game->pre_physics();
		l.game->move_characters();
		ENGINE_REQUIRE(static_cast<bool>(l.world->fixed_update(fixed_step, l.scene, l.bus, l.context)));
		l.game->post_physics();
	}
	// With no camera, forward is -Z; half of the 4.5 m/s walk.
	const physics::Vec3 v = l.state().velocity;
	ENGINE_CHECK_NEAR(v.z, -2.25, 1e-3);
	ENGINE_CHECK_NEAR(v.x, 0.0, 1e-3);
	// Let go: it stops.
	l.ticks(30);
	ENGINE_CHECK_NEAR(l.state().velocity.z, 0.0, 1e-3);
}

namespace {

// Milestone 11: a mover ticked by hand on a kinematic capsule (feet at its origin) with no behavior, so the test holds it.
struct Bare {
	Level l;
	EntityId body_id = 0;
	CharacterMover mover;
	double dt = std::chrono::duration<double>(fixed_step).count();

	Bare(CharacterSettings settings, double yaw) : mover(settings, yaw)
	{
		l.floor();
		Components c;
		c.body = body(BodyKind::Kinematic);
		ColliderComponent capsule;
		capsule.shape = ColliderShape::Capsule;
		capsule.radius = 0.3;
		capsule.half_height = 0.6;
		capsule.center = {0, 0.9, 0};
		c.colliders = {capsule};
		body_id = l.add("Body", at(0, 0, 0), c);
		ENGINE_REQUIRE(static_cast<bool>(l.world->sync(l.scene)));
	}

	// The mover starts each tick where the last one left it (its body is not moved; its queries skip it).
	void tick(physics::Vec3 wish = {}, bool jump = false) { mover.tick(*l.world, body_id, mover.state().position, wish, jump, dt); }
};

} // namespace

ENGINE_TEST(a_mover_that_does_not_turn_keeps_its_yaw_while_one_that_does_turns)
{
	CharacterSettings fixed;
	fixed.turn = false;
	Bare still(fixed, 0.25);
	Bare turning(CharacterSettings{}, 0.25);
	for (int i = 0; i < 60; ++i) {
		still.tick({3, 0, 0});
		turning.tick({3, 0, 0});
	}
	// Both went the same way at the same speed; only one turned towards it (+X: yaw +90 degrees).
	ENGINE_CHECK(still.mover.state().yaw == 0.25);
	ENGINE_CHECK_NEAR(turning.mover.state().yaw, std::numbers::pi / 2, 0.01);
	const physics::Vec3 a = still.mover.state().position, b = turning.mover.state().position;
	ENGINE_CHECK(a.x == b.x && a.y == b.y && a.z == b.z);
	ENGINE_CHECK(a.x > 2.5f);
}

ENGINE_TEST(teleport_clears_velocity_coyote_time_and_the_jump_buffer)
{
	Bare b(CharacterSettings{}, 0);
	for (int i = 0; i < 20; ++i) {
		b.tick({3, 0, 0});
	}
	ENGINE_REQUIRE(b.mover.state().grounded);
	ENGINE_CHECK(b.mover.state().coyote > 0);
	// Put two metres up: without the teleport, coyote time would still let a jump go from there.
	const physics::Vec3 up{0, 2, 0};
	b.mover.teleport(up);
	const CharacterState& s = b.mover.state();
	ENGINE_CHECK(s.position.x == 0 && s.position.y == 2 && s.position.z == 0);
	ENGINE_CHECK(s.velocity.x == 0 && s.velocity.y == 0 && s.velocity.z == 0);
	ENGINE_CHECK(s.coyote == 0 && s.buffer == 0);
	ENGINE_CHECK(!s.grounded && s.ground == 0 && s.air_time == 0);
	b.tick({}, true);
	ENGINE_CHECK(!b.mover.state().jumped);
	// One tick of gravity from rest, no more, and nowhere sideways.
	ENGINE_CHECK(b.mover.state().velocity.y < 0 && b.mover.state().velocity.y > -0.2f);
	ENGINE_CHECK(b.mover.state().velocity.x == 0);
	// A jump pressed in the air waits in the buffer; a teleport drops it, so landing does not jump.
	b.mover.teleport({0, 0.05f, 0});
	b.tick({}, true);
	ENGINE_CHECK(b.mover.state().buffer > 0);
	b.mover.teleport({0, 0.05f, 0});
	for (int i = 0; i < 30; ++i) {
		b.tick();
		ENGINE_CHECK(!b.mover.state().jumped);
	}
	ENGINE_CHECK(b.mover.state().grounded);
}

// ---- Held and guided characters (Milestone 14, slice 1a) ----

namespace {

struct Room : Level {
	EntityId chair = 0, table = 0, cup = 0;

	// A chair (seat 0.45 m high, a back to 0.9 m) whose middle is the origin, its front to +Z, drawn up to a table 0.75 m
	// high whose edge is above the knees; a cup stands on the table.
	void furniture()
	{
		floor();
		Components c;
		c.body = body(BodyKind::Kinematic);
		ColliderComponent base = box({0.22, 0.225, 0.22}), back = box({0.22, 0.225, 0.02});
		base.center = {0, 0.225, 0};
		back.center = {0, 0.675, -0.2};
		c.colliders = {base, back};
		chair = add("Chair", at(0, 0, 0), c);
		Components t;
		t.colliders = {box({0.7, 0.02, 0.4})};
		table = add("Table", at(0, 0.73, 0.62), t);
		Components loose;
		loose.body = body(BodyKind::Dynamic);
		loose.colliders = {box({0.04, 0.05, 0.04})};
		cup = add("Cup", at(0.1, 0.8, 0.45), loose);
	}

	static constexpr CharacterPlace seat{{0, 0, 0.33f}, 0};

	CharacterStatus status() const
	{
		const auto s = game->character_status(hero);
		ENGINE_REQUIRE(s.has_value());
		return *s;
	}
	double facing() const
	{
		const auto q = scene.inspect(hero)->transform.rotation;
		return 2 * std::atan2(q.y, q.w);
	}
	// Every action held and pressed, and a script that moves it and makes it jump.
	void tick_with_everything_pressed()
	{
		InputFrame all;
		all.held.fill(true);
		all.held[std::size_t(Action::MoveBack)] = false; // Else the move actions cancel out.
		all.held[std::size_t(Action::MoveLeft)] = false;
		all.pressed = all.held;
		game->set_input(all);
		game->pre_physics();
		game->character_move(hero, 5, 3);
		game->character_jump(hero);
		game->move_characters();
		ENGINE_REQUIRE(static_cast<bool>(world->fixed_update(fixed_step, scene, bus, context)));
		game->post_physics();
	}
};

double degrees(double radians) { return radians * 180 / std::numbers::pi; }

} // namespace

ENGINE_TEST(a_character_held_on_a_chair_at_a_table_does_not_move_in_600_ticks)
{
	Room r;
	r.furniture();
	r.character({1.2, 0, 0.33});
	r.begin();
	r.ticks(10);
	ENGINE_REQUIRE(static_cast<bool>(r.game->hold_character(r.hero)));
	ENGINE_REQUIRE(static_cast<bool>(r.game->step_character(r.hero, Room::seat)));
	int steps = 0;
	while (!r.status().arrived && steps < 200) {
		r.tick();
		++steps;
	}
	const Vec3 start = r.position(r.hero), cup = r.position(r.cup), chair = r.position(r.chair);
	const double facing = r.facing();
	ENGINE_CHECK_NEAR(start.x, 0.0, 1e-6);
	ENGINE_CHECK_NEAR(start.z, 0.33, 1e-6);
	// The seat is inside the chair and the table, which is the point: a mover would be pushed out of both.
	ENGINE_CHECK(!r.game->character_fits(r.hero, Room::seat));
	double most = 0, most_turn = 0, body_most = 0;
	for (int i = 0; i < 600; ++i) {
		r.tick_with_everything_pressed();
		const Vec3 p = r.position(r.hero);
		most = std::max(most, std::hypot(p.x - start.x, p.y - start.y, p.z - start.z));
		most_turn = std::max(most_turn, std::abs(degrees(r.facing() - facing)));
		const auto held = r.world->body_state(r.hero);
		ENGINE_REQUIRE(held.has_value());
		body_most = std::max(body_most, std::hypot(double(held->pose.position.x) - start.x, double(held->pose.position.y) - start.y, double(held->pose.position.z) - start.z));
		ENGINE_CHECK(r.state().grounded && r.state().velocity.x == 0 && r.state().velocity.z == 0);
	}
	std::printf("held 600 ticks: moved %.6f m, turned %.6f degrees, its body %.6f m\n", most, most_turn, body_most);
	ENGINE_CHECK(most == 0);
	ENGINE_CHECK(most_turn == 0);
	ENGINE_CHECK(body_most < 1e-5);
	// It overlaps the table and stands beside the cup, which stays. (Physics never moves a kinematic chair.)
	const Vec3 chair_now = r.position(r.chair), cup_now = r.position(r.cup);
	ENGINE_CHECK(chair_now == chair);
	ENGINE_CHECK_NEAR(cup_now.x, cup.x, 1e-3);
	ENGINE_CHECK_NEAR(cup_now.y, cup.y, 5e-3);
	ENGINE_CHECK_NEAR(cup_now.z, cup.z, 1e-3);
}

ENGINE_TEST(a_character_is_never_let_go_where_it_does_not_fit)
{
	Room r;
	r.furniture();
	// A block as large as a cupboard: held in its middle, the capsule's whole segment is inside, where the mover's own
	// query finds no plane at all.
	Components c;
	c.colliders = {box({1, 1.5, 1})};
	r.add("Cupboard", at(5, 1.5, 0), c);
	r.character({0, 0, -3});
	r.begin();
	r.ticks(10);
	ENGINE_REQUIRE(static_cast<bool>(r.game->hold_character(r.hero)));
	const double at_once = std::numeric_limits<double>::infinity();
	for (const CharacterPlace& place : {Room::seat, CharacterPlace{{5, 0, 0}, 0}, CharacterPlace{{5.9f, 0, 0.5f}, 0}, CharacterPlace{{0, -0.5f, -3}, 0}}) {
		ENGINE_REQUIRE(static_cast<bool>(r.game->step_character(r.hero, place, at_once, at_once)));
		r.tick();
		ENGINE_CHECK(r.status().arrived);
		// Put there, metres away in one tick: it did not run, which a graph would show.
		ENGINE_CHECK((r.state().velocity == physics::Vec3{}));
		ENGINE_CHECK(!r.game->character_fits(r.hero, place));
		const auto refused = r.game->release_character(r.hero);
		ENGINE_REQUIRE(!refused);
		ENGINE_CHECK(refused.error().code == ErrorCode::Conflict);
		r.tick_with_everything_pressed();
		ENGINE_CHECK(r.status().control == CharacterControl::Held);
		const Vec3 p = r.position(r.hero);
		ENGINE_CHECK_NEAR(p.x, double(place.feet.x), 1e-6);
		ENGINE_CHECK_NEAR(p.y, double(place.feet.y), 1e-6);
	}
	// Beside the chair there is room, and it is let go.
	const CharacterPlace beside{{0.6f, 0, -0.5f}, 1};
	ENGINE_CHECK(r.game->character_fits(r.hero, beside));
	ENGINE_REQUIRE(static_cast<bool>(r.game->step_character(r.hero, beside, at_once, at_once)));
	r.tick();
	ENGINE_CHECK(static_cast<bool>(r.game->release_character(r.hero)));
	ENGINE_CHECK(r.status().control == CharacterControl::Free);
}

ENGINE_TEST(let_go_a_character_stands_and_walks_again_from_the_same_tick)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.begin();
	l.ticks(30, 3, 0);
	ENGINE_REQUIRE(static_cast<bool>(l.game->hold_character(l.hero)));
	l.ticks(20, 3, 0);
	const Vec3 held = l.position(l.hero);
	ENGINE_REQUIRE(static_cast<bool>(l.game->release_character(l.hero)));
	// A jump pressed while it was held is not kept, and it does not fall for a tick, which a graph would show.
	for (int i = 0; i < 30; ++i) {
		l.tick(0, 3);
		ENGINE_CHECK(l.state().grounded && !l.state().jumped);
		if (i == 0) {
			ENGINE_CHECK(l.position(l.hero).z > held.z);
		}
	}
	ENGINE_CHECK_NEAR(l.position(l.hero).x, held.x, 1e-6);
	ENGINE_CHECK(l.position(l.hero).z > held.z + 1);
	l.tick(0, 0, true);
	ENGINE_CHECK(l.state().jumped);
	// Let go 5 cm above the floor, as at a point that was placed by hand, it is on it in the same tick.
	l.ticks(90);
	ENGINE_REQUIRE(static_cast<bool>(l.game->hold_character(l.hero)));
	ENGINE_REQUIRE(static_cast<bool>(l.game->step_character(l.hero, {{0, 0.05f, 0}, 0}, 100)));
	l.ticks(2);
	ENGINE_REQUIRE(static_cast<bool>(l.game->release_character(l.hero)));
	l.tick();
	ENGINE_CHECK(l.state().grounded && l.state().air_time == 0);
	ENGINE_CHECK_NEAR(l.position(l.hero).y, 0.0, 0.006);
}

ENGINE_TEST(a_held_character_steps_at_1_m_per_s_and_turns_360_degrees_a_second)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.begin();
	l.ticks(10);
	ENGINE_REQUIRE(static_cast<bool>(l.game->hold_character(l.hero)));
	const double y = l.position(l.hero).y;
	// Half a metre away and 0.3 up, the short way round to -90 degrees.
	const CharacterPlace to{{0.5f, 0.3f, 0}, -std::numbers::pi / 2};
	ENGINE_REQUIRE(static_cast<bool>(l.game->step_character(l.hero, to)));
	Vec3 before = l.position(l.hero);
	double yaw = l.state().yaw, fastest = 0, fastest_turn = 0;
	int ticks = 0;
	while (!l.game->character_status(l.hero)->arrived && ticks < 200) {
		l.tick(4, 4);
		++ticks;
		const Vec3 p = l.position(l.hero);
		const double gone = std::hypot(p.x - before.x, p.y - before.y, p.z - before.z) / 0.016666667;
		fastest = std::max(fastest, gone);
		fastest_turn = std::max(fastest_turn, std::abs(std::remainder(l.state().yaw - yaw, 2 * std::numbers::pi)) * 180 / std::numbers::pi / 0.016666667);
		// The graph that shows it walking is fed by this.
		const double told = std::hypot(double(l.state().velocity.x), double(l.state().velocity.y), double(l.state().velocity.z));
		ENGINE_CHECK_NEAR(told, gone, 1e-3);
		before = p;
		yaw = l.state().yaw;
	}
	std::printf("stepped 0.583 m and turned 90 degrees in %d ticks, at most %.4f m/s and %.2f degrees/s\n", ticks, fastest, fastest_turn);
	ENGINE_CHECK(ticks == 35 || ticks == 36); // 0.583 m at 1 m/s, and the few millimetres it stood in the floor.
	ENGINE_CHECK(fastest < 1.001);
	ENGINE_CHECK(fastest_turn < 360.1);
	const Vec3 there = l.position(l.hero);
	ENGINE_CHECK_NEAR(there.x, 0.5, 1e-6);
	ENGINE_CHECK_NEAR(there.y, 0.3, 1e-6 + std::abs(y));
	ENGINE_CHECK_NEAR(l.state().yaw, -std::numbers::pi / 2, 1e-9);
	// Told a place at once each tick, it follows it exactly: a chair that slides takes its sitter along.
	const double at_once = std::numeric_limits<double>::infinity();
	for (int i = 1; i <= 40; ++i) {
		const float x = 0.5f + 0.02f * float(i);
		ENGINE_REQUIRE(static_cast<bool>(l.game->step_character(l.hero, {{x, 0.3f, 0}, 0.01 * i}, at_once, at_once)));
		l.tick();
		const Vec3 p = l.position(l.hero);
		ENGINE_CHECK_NEAR(p.x, double(x), 1e-6);
		ENGINE_CHECK_NEAR(l.state().yaw, 0.01 * i, 1e-9);
	}
}

ENGINE_TEST(a_character_walks_to_a_point_and_waits_there_whatever_is_pressed)
{
	for (const Vec3 from : {Vec3{0, 0, -4}, Vec3{3, 0, 2}, Vec3{-0.4, 0, 0.1}}) {
		Room r;
		r.floor();
		r.character(from);
		r.begin();
		r.ticks(10);
		ENGINE_REQUIRE(static_cast<bool>(r.game->walk_character_to(r.hero, {0, 0, 0})));
		int ticks = 0;
		while (!r.status().arrived && ticks < 240) {
			r.tick_with_everything_pressed();
			++ticks;
			ENGINE_CHECK(!r.state().jumped);
		}
		ENGINE_CHECK(r.status().control == CharacterControl::Guided);
		ENGINE_CHECK(r.status().left <= guide_reach);
		std::printf("walked %.2f m in %d ticks\n", std::hypot(from.x, from.z), ticks);
		ENGINE_CHECK(ticks < 90);
		for (int i = 0; i < 120; ++i) {
			r.tick_with_everything_pressed();
			const Vec3 p = r.position(r.hero);
			ENGINE_CHECK(std::hypot(p.x, p.z) <= guide_reach);
		}
		ENGINE_CHECK(r.game->stop_walking(r.hero));
		ENGINE_CHECK(!r.game->stop_walking(r.hero));
		r.ticks(30, 3, 0);
		ENGINE_CHECK(r.position(r.hero).x > 0.5);
	}
}

ENGINE_TEST(a_walk_that_gets_no_nearer_is_told_within_half_a_second)
{
	// Against a wall head on, and already standing at it.
	for (const double from : {4.0, 0.31}) {
		Room r;
		r.floor();
		r.block(3, -1, -1.5);
		r.character({0, 0, -1 + from});
		r.begin();
		r.ticks(10);
		ENGINE_REQUIRE(static_cast<bool>(r.game->walk_character_to(r.hero, {0, 0, -4})));
		int since = 0, ticks = 0;
		double nearest = r.status().left;
		while (r.status().control == CharacterControl::Guided && ticks < 300) {
			r.tick();
			++ticks;
			const Vec3 p = r.position(r.hero);
			const double left = std::hypot(p.x, p.z + 4);
			since = left < nearest - guide_least_speed / 60 ? 0 : since + 1;
			nearest = std::min(nearest, left);
		}
		std::printf("blocked %d ticks after the last step nearer, %d in all\n", since, ticks);
		ENGINE_CHECK(since <= 30);
		ENGINE_CHECK(r.status().blocked);
		ENGINE_CHECK(r.status().control == CharacterControl::Free);
		// Free again: the next tick is a script's or the input's.
		r.ticks(30, 0, 3);
		ENGINE_CHECK(r.position(r.hero).z > 0);
		// A new walk forgets the old one's end.
		ENGINE_REQUIRE(static_cast<bool>(r.game->walk_character_to(r.hero, {1, 0, 1})));
		ENGINE_CHECK(!r.status().blocked);
	}
	// Under a point it cannot climb to, it has not arrived; and a walk of more than 4 s ends.
	Room r;
	r.floor();
	r.character({0, 0, 0});
	r.begin();
	r.ticks(10);
	ENGINE_REQUIRE(static_cast<bool>(r.game->walk_character_to(r.hero, {0, 2, 0})));
	r.ticks(31);
	ENGINE_CHECK(r.status().blocked);
	ENGINE_REQUIRE(static_cast<bool>(r.game->walk_character_to(r.hero, {0, 0, 35})));
	r.ticks(239);
	ENGINE_CHECK(r.status().control == CharacterControl::Guided);
	r.tick();
	ENGINE_CHECK(r.status().blocked);
}

ENGINE_TEST(what_cannot_be_held_is_refused_with_its_reason)
{
	Room r;
	r.furniture();
	r.character({3, 0, 3});
	r.begin();
	ENGINE_CHECK(!r.game->hold_character(r.chair));
	const auto chair = r.game->hold_character(r.chair);
	ENGINE_CHECK(chair.error().message == "'Chair' is no character: give it a character_mover behavior");
	ENGINE_CHECK(!r.game->hold_character(0) && !r.game->hold_character(9999));
	ENGINE_CHECK(!r.game->character_status(r.chair).has_value());
	// Free: nothing to step, to see otherwise or to let go.
	ENGINE_CHECK(!r.game->step_character(r.hero, Room::seat));
	ENGINE_CHECK(!r.game->set_character_view(r.hero, CharacterView{}));
	ENGINE_CHECK(!r.game->release_character(r.hero));
	ENGINE_REQUIRE(static_cast<bool>(r.game->hold_character(r.hero)));
	ENGINE_CHECK(static_cast<bool>(r.game->hold_character(r.hero)));
	ENGINE_CHECK(!r.game->walk_character_to(r.hero, {0, 0, 0}));
	const float nan = std::numeric_limits<float>::quiet_NaN();
	ENGINE_CHECK(!r.game->step_character(r.hero, {{nan, 0, 0}, 0}));
	ENGINE_CHECK(!r.game->step_character(r.hero, Room::seat, -1));
	// A place it could never be sent to is no free place either.
	const float infinite = std::numeric_limits<float>::infinity();
	ENGINE_CHECK(r.game->character_fits(r.hero, {{3, 0, 3}, 0}));
	ENGINE_CHECK(!r.game->character_fits(r.hero, {{nan, 0, 3}, 0}));
	ENGINE_CHECK(!r.game->character_fits(r.hero, {{3, infinite, 3}, 0}));
	ENGINE_CHECK(!r.game->character_fits(r.hero, {{3, 0, 3}, double(nan)}));
	// Destroyed while held: nobody is held, and the ticks go on.
	ENGINE_REQUIRE(static_cast<bool>(r.bus.execute(r.context, r.bus.revision(), commands::Command(commands::DeleteEntity{r.hero}))));
	r.game->pre_physics();
	r.game->move_characters();
	ENGINE_CHECK(!r.game->character_status(r.hero).has_value());
	ENGINE_CHECK(!r.game->release_character(r.hero));
}

ENGINE_TEST(a_held_character_that_a_script_moves_is_back_at_once)
{
	Room r;
	r.floor();
	r.character({0, 0, 0});
	r.begin();
	r.ticks(10);
	ENGINE_REQUIRE(static_cast<bool>(r.game->hold_character(r.hero)));
	r.tick();
	const Vec3 held = r.position(r.hero);
	ENGINE_REQUIRE(static_cast<bool>(r.bus.execute(r.context, r.bus.revision(), commands::Command(commands::SetTransform{r.hero, at(7, 2, 1)}))));
	r.tick();
	ENGINE_CHECK(r.position(r.hero) == held);
}

ENGINE_TEST(let_go_in_the_tick_a_script_moved_it_a_character_starts_where_it_was_held)
{
	Room r;
	r.floor();
	Components c;
	c.colliders = {box({1, 1.5, 1})};
	r.add("Cupboard", at(5, 1.5, 0), c);
	r.character({0, 0, 0});
	r.begin();
	r.ticks(10);
	ENGINE_REQUIRE(static_cast<bool>(r.game->hold_character(r.hero)));
	r.ticks(5);
	const Vec3 held = r.position(r.hero);
	// Into the cupboard, after which its owner lets it go: the room asked for is that of where it was held.
	r.game->set_input({});
	r.game->pre_physics();
	ENGINE_REQUIRE(static_cast<bool>(r.bus.execute(r.context, r.bus.revision(), commands::Command(commands::SetTransform{r.hero, at(5, 0, 0)}))));
	ENGINE_REQUIRE(static_cast<bool>(r.game->release_character(r.hero)));
	ENGINE_CHECK(r.position(r.hero) == held);
	r.game->move_characters();
	ENGINE_REQUIRE(static_cast<bool>(r.world->fixed_update(fixed_step, r.scene, r.bus, r.context)));
	r.game->post_physics();
	r.ticks(10);
	const Vec3 free = r.position(r.hero);
	ENGINE_CHECK_NEAR(free.x, held.x, 1e-3);
	ENGINE_CHECK_NEAR(free.z, held.z, 1e-3);
	ENGINE_CHECK(r.state().grounded);
}

ENGINE_TEST(a_character_is_not_let_go_into_what_was_moved_in_the_same_tick)
{
	Room r;
	r.furniture();
	r.character({2, 0, -2});
	r.begin();
	r.ticks(10);
	ENGINE_REQUIRE(static_cast<bool>(r.game->hold_character(r.hero)));
	r.ticks(2);
	const CharacterPlace here = r.status().place;
	ENGINE_CHECK(r.game->character_fits(r.hero, here));
	// The chair is pushed to where it stands, and it is let go before the physics have seen that.
	ENGINE_REQUIRE(static_cast<bool>(r.bus.execute(r.context, r.bus.revision(), commands::Command(commands::SetTransform{r.chair, at(2, 0, -2)}))));
	ENGINE_CHECK(!r.game->character_fits(r.hero, here));
	const auto refused = r.game->release_character(r.hero);
	ENGINE_REQUIRE(!refused);
	ENGINE_CHECK(refused.error().code == ErrorCode::Conflict);
	r.tick();
	ENGINE_CHECK(!r.game->release_character(r.hero));
	// Moved away, it is still in the way in that tick and no longer after it.
	ENGINE_REQUIRE(static_cast<bool>(r.bus.execute(r.context, r.bus.revision(), commands::Command(commands::SetTransform{r.chair, at(0, 0, -2)}))));
	ENGINE_CHECK(!r.game->release_character(r.hero));
	r.tick();
	ENGINE_CHECK(static_cast<bool>(r.game->release_character(r.hero)));
}

ENGINE_TEST(let_go_in_the_air_a_character_falls_and_cannot_jump_there)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.begin();
	l.ticks(10);
	ENGINE_REQUIRE(static_cast<bool>(l.game->hold_character(l.hero)));
	ENGINE_REQUIRE(static_cast<bool>(l.game->step_character(l.hero, {{0, 1, 0}, 0}, 100)));
	l.ticks(2);
	ENGINE_REQUIRE(static_cast<bool>(l.game->release_character(l.hero)));
	ENGINE_CHECK(!l.state().grounded);
	double last = l.position(l.hero).y;
	ENGINE_CHECK_NEAR(last, 1.0, 1e-6);
	// Jump in the tick it is let go and in those of the coyote time after it.
	for (int i = 0; i < 6; ++i) {
		l.tick(0, 0, true);
		ENGINE_CHECK(!l.state().jumped && !l.state().grounded);
		ENGINE_CHECK(l.position(l.hero).y < last);
		last = l.position(l.hero).y;
	}
	l.ticks(60);
	ENGINE_CHECK(l.state().grounded);
	ENGINE_CHECK_NEAR(l.position(l.hero).y, 0.0, 0.006);
}

ENGINE_TEST(a_walk_that_only_creeps_along_a_wall_is_told_too)
{
	// The point is 2 m behind the wall and to the side, so it slides along the wall ever slower.
	for (const float side : {1.0f, 2.0f}) {
		Room r;
		r.floor();
		r.block(3, -1, -1.5);
		r.character({0, 0, 0});
		r.begin();
		r.ticks(10);
		ENGINE_REQUIRE(static_cast<bool>(r.game->walk_character_to(r.hero, {side, 0, -3})));
		std::vector<double> left{r.status().left};
		while (r.status().control == CharacterControl::Guided && left.size() < 300) {
			r.tick();
			const Vec3 p = r.position(r.hero);
			left.push_back(std::hypot(p.x - double(side), p.z + 3));
		}
		ENGINE_CHECK(r.status().blocked);
		ENGINE_REQUIRE(left.size() > 31);
		// In the half second before it is told it came 3 cm nearer at most, 6 cm/s, and in the one a tick earlier, more
		// than that at its start: neither too early nor late.
		const std::size_t end = left.size() - 1;
		const double gained = left[end - 30] - left[end], before = (left[end - 31] - left[end - 30]) * 60;
		std::printf("along a wall, %.0f m to the side: blocked after %zu ticks, %.1f mm nearer in the last 30, %.3f m/s before them\n",
			double(side), end, gained * 1000, before);
		ENGINE_CHECK(gained <= 0.03);
		ENGINE_CHECK(before > guide_least_speed);
	}
}

ENGINE_TEST(holding_one_character_leaves_another_as_it_was)
{
	// The second one's path, with the first held or walking about far away: the same to the bit.
	const auto path = [](bool hold) {
		Room r;
		r.floor();
		const EntityId other = r.character({5, 0, 0});
		r.character({-5, 0, 0});
		r.begin();
		std::vector<Vec3> at_ticks;
		if (hold) {
			ENGINE_REQUIRE(static_cast<bool>(r.game->hold_character(r.hero)));
		}
		for (int i = 0; i < 120; ++i) {
			r.game->character_move(other, 2, i % 40 < 20 ? 1 : -3);
			r.tick(1, 1);
			at_ticks.push_back(r.position(other));
		}
		return at_ticks;
	};
	ENGINE_CHECK(path(true) == path(false));
}
