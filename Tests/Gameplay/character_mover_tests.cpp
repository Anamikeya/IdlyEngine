// The character mover (Milestone 10, slice 4) against the real scene, command bus and Box3D world, with no window:
// levels built from scene commands, a character driven through Game as a play session ticks it, positions read back.

#include "engine/gameplay/game.h"
#include "engine/test/test.h"

#include <chrono>
#include <cmath>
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
