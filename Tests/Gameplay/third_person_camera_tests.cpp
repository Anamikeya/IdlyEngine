// The third-person camera (Milestone 10, slice 5) against the real scene, command bus and Box3D world, with no window:
// a test level of walls and a low ceiling built from scene commands, a character and its camera driven through Game as
// a play session ticks them, the camera's pose read back from the scene.

#include "engine/gameplay/game.h"
#include "engine/test/test.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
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

ColliderComponent box(Vec3 half)
{
	ColliderComponent c;
	c.half_extents = half;
	return c;
}

double distance(Vec3 a, Vec3 b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }

struct Level {
	Scene scene;
	commands::CommandBus bus{scene, 0};
	commands::Context context{"test", 3};
	std::unique_ptr<physics::ScenePhysics> world;
	std::unique_ptr<Game> game;
	EntityId hero = 0, camera = 0;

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
	void remove(EntityId id) { ENGINE_REQUIRE(static_cast<bool>(bus.execute(context, bus.revision(), commands::Command(commands::DeleteEntity{id})))); }

	// A static box from its centre and half extents.
	EntityId solid(const char* name, Vec3 centre, Vec3 half)
	{
		Components c;
		c.colliders = {box(half)};
		return add(name, at(centre.x, centre.y, centre.z), c);
	}
	// The floor's top is y = 0.
	void floor() { solid("Floor", {0, -0.5, 0}, {40, 0.5, 40}); }
	// The test level: a corridor 2.4 m wide along Z from z = 6 to z = -14 whose second half has a ceiling 2.2 m up, a
	// wall across its end, and a pillar beside the way in.
	void corridor()
	{
		floor();
		solid("Wall left", {-1.45, 2, -4}, {0.25, 2, 10});
		solid("Wall right", {1.45, 2, -4}, {0.25, 2, 10});
		solid("Low ceiling", {0, 2.45, -9}, {1.7, 0.25, 5});
		solid("End wall", {0, 2, -14.25}, {1.7, 2, 0.25});
		solid("Pillar", {0.8, 1, 3}, {0.2, 1, 0.2});
	}

	// A character whose feet are at its origin: a kinematic capsule of radius 0.3, 1.8 m tall.
	EntityId character(Vec3 feet)
	{
		Components c;
		c.body = RigidBodyComponent{};
		c.body->kind = BodyKind::Kinematic;
		c.body->enable_sleep = false;
		ColliderComponent capsule;
		capsule.shape = ColliderShape::Capsule;
		capsule.radius = 0.3;
		capsule.half_height = 0.6;
		capsule.center = {0, 0.9, 0};
		c.colliders = {capsule};
		c.behaviors = {{"character_mover", {}}};
		hero = add("Hero", at(feet.x, feet.y, feet.z), c);
		return hero;
	}
	// The primary camera, with the behavior and these values over its defaults.
	EntityId orbit(std::vector<std::pair<std::string, double>> values = {}, Transform t = at(0, 3, 5))
	{
		Components c;
		c.camera = CameraComponent{};
		c.camera->primary = true;
		c.behaviors = {{"third_person_camera", std::move(values)}};
		camera = add("Camera", t, c);
		return camera;
	}

	void begin(bool expect_clean = true)
	{
		ENGINE_REQUIRE(static_cast<bool>(world->sync(scene)));
		game = Game::create(scene, bus, *world, fixed_step);
		ENGINE_REQUIRE(game != nullptr);
		if (expect_clean) {
			for (const auto& issue : game->setup_issues()) std::fprintf(stderr, "issue: %s\n", issue.c_str());
			ENGINE_CHECK(game->setup_issues().empty());
		}
		game->start();
	}

	// One tick as PlaySession runs it.
	void tick(InputFrame input = {}, double x = 0, double z = 0)
	{
		game->set_input(input);
		game->pre_physics();
		if (x != 0 || z != 0) {
			game->character_move(hero, x, z);
		}
		game->move_characters();
		ENGINE_REQUIRE(static_cast<bool>(world->fixed_update(fixed_step, scene, bus, context)));
		game->post_physics();
	}

	Vec3 position(EntityId id) const { return scene.inspect(id)->transform.position; }
	const ThirdPersonState& view() const { return game->third_person_camera()->state(); }

	// Whether a sphere at the camera, nearly the arm's, touches anything but the character.
	bool camera_in_geometry() const
	{
		const Vec3 p = position(camera);
		physics::RaycastFilter filter;
		filter.ignore = hero;
		const float r = float(game->third_person_camera()->settings().radius * 0.95);
		return world->cast_sphere({float(p.x), float(p.y), float(p.z)}, r, {0, 0.001f, 0}, filter).has_value();
	}
};

InputFrame holding(Action action)
{
	InputFrame input;
	input.held[std::size_t(action)] = true;
	return input;
}

} // namespace

ENGINE_TEST(cast_sphere_finds_what_a_sphere_sweeps_into_and_what_it_starts_in)
{
	Level l;
	l.floor();
	l.solid("Wall", {0, 1, -5}, {2, 1, 0.5});
	ENGINE_REQUIRE(static_cast<bool>(l.world->sync(l.scene)));
	const auto hit = l.world->cast_sphere({0, 1, 0}, 0.25f, {0, 0, -10});
	ENGINE_REQUIRE(hit.has_value());
	ENGINE_CHECK_NEAR(double(hit->distance), 4.25, 0.02); // The wall's face at z = -4.5, less the radius.
	ENGINE_CHECK_NEAR(double(hit->normal.z), 1.0, 1e-3);
	ENGINE_CHECK(!l.world->cast_sphere({0, 1, 0}, 0.25f, {0, 0, 10}).has_value());
	// Starting inside the floor: a hit at once. No translation: nothing.
	const auto inside = l.world->cast_sphere({0, 0.1f, 0}, 0.25f, {1, 0, 0});
	ENGINE_REQUIRE(inside.has_value());
	ENGINE_CHECK_NEAR(double(inside->distance), 0.0, 1e-6);
	ENGINE_CHECK(!l.world->cast_sphere({0, 0.1f, 0}, 0.25f, {0, 0, 0}).has_value());
}

ENGINE_TEST(the_camera_follows_its_character_from_behind_at_its_distance)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.orbit({{"shoulder", 0}});
	l.begin();
	ENGINE_CHECK_EQ(l.game->third_person_target(), l.hero);
	ENGINE_CHECK_EQ(l.game->third_person_camera_entity(), l.camera);
	l.tick();
	const auto& v = l.view();
	ENGINE_CHECK(!v.blocked);
	ENGINE_CHECK_NEAR(v.arm, 4.0, 1e-9);
	ENGINE_CHECK_NEAR(distance(l.position(l.camera), v.focus), 4.0, 1e-6);
	// The scene's camera is where the orbit put it, looking at the focus.
	const auto w = l.scene.world_transform(l.camera);
	ENGINE_REQUIRE(w.has_value());
	const Vec3 cam = l.position(l.camera);
	const Vec3 to{v.focus.x - cam.x, v.focus.y - cam.y, v.focus.z - cam.z};
	const double n = std::hypot(to.x, to.y, to.z);
	ENGINE_CHECK_NEAR(-w->matrix[8], to.x / n, 1e-6);
	ENGINE_CHECK_NEAR(-w->matrix[9], to.y / n, 1e-6);
	ENGINE_CHECK_NEAR(-w->matrix[10], to.z / n, 1e-6);
	// Walking off, it follows smoothly: behind, then caught up.
	for (int i = 0; i < 60; ++i) l.tick({}, 0, -3);
	const Vec3 hero = l.position(l.hero);
	ENGINE_CHECK(hero.z < -2.5);
	ENGINE_CHECK(l.view().pivot.z > hero.z); // Still catching up.
	for (int i = 0; i < 120; ++i) l.tick();
	ENGINE_CHECK_NEAR(l.view().pivot.z, l.position(l.hero).z, 1e-3);
}

ENGINE_TEST(a_scripted_orbit_of_the_test_level_never_puts_the_camera_inside_geometry)
{
	Level l;
	l.corridor();
	l.character({0, 0, 4});
	l.orbit();
	l.begin();
	int blocked = 0, checked = 0;
	// Down the corridor, under the low ceiling and up to the end wall, the camera swung all the way round and up and
	// down the whole time.
	for (int t = 0; t < 900; ++t) {
		const double dx = 60 * std::sin(t * 0.05) + 25;
		const double dy = 80 * std::sin(t * 0.031);
		l.game->look(dx, dy);
		if (t % 200 == 100) l.game->switch_shoulder();
		const double z = l.position(l.hero).z > -12.5 ? -2.0 : 0.0;
		l.tick({}, 0, z);
		++checked;
		if (l.view().blocked) ++blocked;
		if (l.camera_in_geometry()) {
			const Vec3 p = l.position(l.camera);
			std::fprintf(stderr, "tick %d: the camera at (%.3f, %.3f, %.3f) is inside something\n", t, p.x, p.y, p.z);
			ENGINE_REQUIRE(false);
		}
		ENGINE_REQUIRE(l.view().arm <= l.view().free + 1e-9);
	}
	ENGINE_CHECK(l.position(l.hero).z < -11); // It got under the ceiling and to the end.
	ENGINE_CHECK(blocked > 100);              // The walls and ceiling pulled it in, often.
	ENGINE_CHECK(blocked < checked);
}

ENGINE_TEST(a_wall_behind_the_camera_pulls_it_in_within_one_tick_and_it_eases_back_out)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.orbit({{"shoulder", 0}});
	l.begin();
	for (int i = 0; i < 10; ++i) l.tick();
	ENGINE_CHECK_NEAR(l.view().arm, 4.0, 1e-9);
	// A wall between the character and the camera, 1.5 m behind the character.
	const auto wall = l.solid("Wall", {0, 1.5, 1.5}, {3, 1.5, 0.1});
	l.tick();
	const double pulled = l.view().arm;
	ENGINE_CHECK(l.view().blocked);
	ENGINE_CHECK(pulled < 1.5);
	ENGINE_CHECK(l.position(l.camera).z < 1.21); // In front of the wall's face, by the sphere's radius.
	ENGINE_CHECK(!l.camera_in_geometry());
	// Gone again: out, a little each tick, never jumping.
	l.remove(wall);
	double last = pulled;
	l.tick();
	ENGINE_CHECK(!l.view().blocked);
	ENGINE_CHECK(l.view().arm > last);
	ENGINE_CHECK(l.view().arm < last + 0.25);
	last = l.view().arm;
	for (int i = 0; i < 30; ++i) {
		l.tick();
		ENGINE_CHECK(l.view().arm > last);
		last = l.view().arm;
	}
	for (int i = 0; i < 240; ++i) l.tick();
	ENGINE_CHECK_NEAR(l.view().arm, 4.0, 1e-3);
}

ENGINE_TEST(look_input_orbits_within_the_pitch_limits_and_moves_the_character_its_way)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.orbit({{"sensitivity", 0.01}, {"pitch_min", -30}, {"pitch_max", 20}, {"shoulder", 0}});
	l.begin();
	l.tick();
	// 157 units right at 0.01: a quarter turn right, the camera now looks down +X.
	l.game->look(50 * std::numbers::pi, 0);
	ENGINE_CHECK_NEAR(l.view().yaw, -std::numbers::pi / 2, 1e-9);
	l.game->look(0, 1000);
	ENGINE_CHECK_NEAR(l.view().pitch, -30 * std::numbers::pi / 180, 1e-9);
	l.game->look(0, -5000);
	ENGINE_CHECK_NEAR(l.view().pitch, 20 * std::numbers::pi / 180, 1e-9);
	// Forward is where the camera looks, at once: +X.
	for (int i = 0; i < 60; ++i) l.tick(holding(Action::MoveForward));
	const Vec3 hero = l.position(l.hero);
	ENGINE_CHECK(hero.x > 2);
	ENGINE_CHECK_NEAR(hero.z, 0.0, 1e-3);
	// The camera is then behind it, west of it.
	ENGINE_CHECK(l.position(l.camera).x < hero.x - 2);
}

ENGINE_TEST(the_shoulder_action_moves_the_camera_to_the_other_side)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.orbit();
	l.begin();
	for (int i = 0; i < 30; ++i) l.tick();
	// Looking down -Z, the right shoulder is +X.
	ENGINE_CHECK_NEAR(l.view().shoulder, 0.5, 1e-3);
	ENGINE_CHECK(l.position(l.camera).x > 0.45);
	InputFrame swap;
	swap.held[std::size_t(Action::Shoulder)] = swap.pressed[std::size_t(Action::Shoulder)] = true;
	l.tick(swap);
	ENGINE_CHECK_NEAR(l.view().side, -1.0, 1e-12);
	ENGINE_CHECK(l.view().shoulder < 0.5 && l.view().shoulder > -0.5); // On its way, not jumped.
	for (int i = 0; i < 60; ++i) l.tick();
	ENGINE_CHECK_NEAR(l.view().shoulder, -0.5, 1e-3);
	ENGINE_CHECK(l.position(l.camera).x < -0.45);
}

ENGINE_TEST(q_is_the_shoulder_key_and_swaps_shoulders_through_the_default_input_map)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.orbit();
	l.begin();
	InputMap map = InputMap::shooter_defaults();
	for (int i = 0; i < 30; ++i) l.tick(map.take());
	ENGINE_CHECK_NEAR(l.view().side, 1.0, 1e-12);
	// Q down, as GameInput::feed reports it: one press, then held.
	map.set(code::q, true);
	InputFrame pressed = map.take();
	ENGINE_CHECK(pressed.was_pressed(Action::Shoulder));
	l.tick(pressed);
	ENGINE_CHECK_NEAR(l.view().side, -1.0, 1e-12);
	// Held, it does not swap back; released and pressed again, it does.
	for (int i = 0; i < 10; ++i) l.tick(map.take());
	ENGINE_CHECK_NEAR(l.view().side, -1.0, 1e-12);
	map.set(code::q, false);
	l.tick(map.take());
	map.set(code::q, true);
	l.tick(map.take());
	ENGINE_CHECK_NEAR(l.view().side, 1.0, 1e-12);
}

ENGINE_TEST(walking_back_or_sideways_with_the_keys_does_not_spin_the_camera)
{
	// Moving relative to the camera while it drifts behind the character must settle, not chase itself round: the way
	// a held key goes is kept while it stays held and the mouse is still.
	struct Case {
		Action key;
		double settled_yaw; // Behind the character once it has turned to where it goes.
		double dx, dz;      // The way it goes, from yaw 0.
	};
	const Case cases[] = {{Action::MoveBack, std::numbers::pi, 0, 1}, {Action::MoveRight, -std::numbers::pi / 2, 1, 0},
		{Action::MoveLeft, std::numbers::pi / 2, -1, 0}};
	for (const auto& c : cases) {
		Level l;
		l.floor();
		l.character({0, 0, 0});
		l.orbit({{"shoulder", 0}});
		l.begin();
		l.tick();
		ENGINE_CHECK_NEAR(l.view().yaw, 0.0, 1e-9);
		std::vector<double> yaws;
		for (int i = 0; i < 400; ++i) {
			l.tick(holding(c.key));
			yaws.push_back(l.view().yaw);
		}
		// It went one way, straight: nearly seven seconds at 4.5 m/s, none of it across.
		const Vec3 hero = l.position(l.hero);
		const double along = hero.x * c.dx + hero.z * c.dz, across = hero.x * c.dz - hero.z * c.dx;
		ENGINE_CHECK(along > 20);
		ENGINE_CHECK(std::abs(across) < 0.1);
		// The camera came round behind it and stopped there.
		ENGINE_CHECK_NEAR(std::abs(std::remainder(yaws.back() - c.settled_yaw, 2 * std::numbers::pi)), 0.0, 0.02);
		double turned = 0;
		for (std::size_t i = yaws.size() - 60; i < yaws.size(); ++i) turned += std::abs(std::remainder(yaws[i] - yaws[i - 1], 2 * std::numbers::pi));
		ENGINE_CHECK(turned < 0.02); // Without the kept way: about 4.6 rad in a second walking back.
		// Changing keys goes by the camera as it is now: forward is where it looks.
		const Vec3 before = l.position(l.hero);
		for (int i = 0; i < 30; ++i) l.tick(holding(Action::MoveForward));
		const Vec3 after = l.position(l.hero);
		const double yaw = l.view().yaw;
		const double moved_x = after.x - before.x, moved_z = after.z - before.z, moved = std::hypot(moved_x, moved_z);
		ENGINE_REQUIRE(moved > 0.5);
		ENGINE_CHECK_NEAR(moved_x / moved, -std::sin(yaw), 0.05);
		ENGINE_CHECK_NEAR(moved_z / moved, -std::cos(yaw), 0.05);
	}
}

ENGINE_TEST(a_third_person_camera_that_is_not_the_primary_one_leaves_the_look_and_movement_alone)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	// The primary camera looks down +X; the orbit is a second, non-primary camera.
	Components view;
	view.camera = CameraComponent{};
	view.camera->primary = true;
	Transform facing_x = at(0, 5, 0);
	facing_x.rotation = {0, -std::sin(std::numbers::pi / 4), 0, std::cos(std::numbers::pi / 4)};
	l.add("View", facing_x, view);
	Components spectator;
	spectator.camera = CameraComponent{};
	spectator.behaviors = {{"third_person_camera", {{"shoulder", 0}}}};
	l.camera = l.add("Spectator", at(0, 3, 5), spectator);
	l.begin(false);
	bool said = false;
	for (const auto& issue : l.game->setup_issues()) said = said || issue.find("not the primary camera") != std::string::npos;
	ENGINE_CHECK(said);
	ENGINE_REQUIRE(l.game->third_person_camera() != nullptr);
	l.tick();
	// The mouse does not turn it.
	l.game->look(500, 200);
	ENGINE_CHECK_NEAR(l.view().yaw, 0.0, 1e-12);
	ENGINE_CHECK_NEAR(l.view().pitch, 0.0, 1e-12);
	// Forward is the primary camera's +X, not the orbit's -Z.
	for (int i = 0; i < 60; ++i) l.tick(holding(Action::MoveForward));
	const Vec3 hero = l.position(l.hero);
	ENGINE_CHECK(hero.x > 2);
	ENGINE_CHECK_NEAR(hero.z, 0.0, 1e-3);
	// It still follows its target.
	for (int i = 0; i < 60; ++i) l.tick();
	ENGINE_CHECK_NEAR(l.view().pivot.x, l.position(l.hero).x, 1e-2);
}

ENGINE_TEST(left_alone_the_camera_drifts_round_behind_a_moving_character)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.orbit({{"shoulder", 0}});
	l.begin();
	l.tick();
	ENGINE_CHECK_NEAR(l.view().yaw, 0.0, 1e-9);
	// Walking east (+X) while nobody turns the camera: its yaw goes to -pi/2, looking east.
	for (int i = 0; i < 60; ++i) l.tick({}, 3, 0);
	ENGINE_CHECK(std::abs(l.view().yaw) < 0.2); // Not before recenter_delay.
	for (int i = 0; i < 360; ++i) l.tick({}, 3, 0);
	ENGINE_CHECK_NEAR(l.view().yaw, -std::numbers::pi / 2, 0.05);
	// Turning it starts the wait again.
	l.game->look(100, 0);
	const double turned = l.view().yaw;
	for (int i = 0; i < 30; ++i) l.tick({}, 3, 0);
	ENGINE_CHECK_NEAR(l.view().yaw, turned, 1e-9);
	// Standing still, it stays where it was put.
	for (int i = 0; i < 300; ++i) l.tick();
	const double still = l.view().yaw;
	for (int i = 0; i < 60; ++i) l.tick();
	ENGINE_CHECK_NEAR(l.view().yaw, still, 1e-12);
}

ENGINE_TEST(with_nothing_to_follow_the_camera_stays_as_authored)
{
	Level l;
	l.floor();
	l.orbit({}, at(1, 2, 3));
	l.begin(false);
	ENGINE_CHECK(l.game->third_person_camera() == nullptr);
	bool said = false;
	for (const auto& issue : l.game->setup_issues()) said = said || issue.find("nothing to follow") != std::string::npos;
	ENGINE_CHECK(said);
	ENGINE_CHECK(!l.game->switch_shoulder());
	for (int i = 0; i < 30; ++i) {
		l.game->set_input({});
		l.game->pre_physics();
		l.game->move_characters();
		ENGINE_REQUIRE(static_cast<bool>(l.world->fixed_update(fixed_step, l.scene, l.bus, l.context)));
		l.game->post_physics();
	}
	const Vec3 p = l.position(l.camera);
	ENGINE_CHECK(p.x == 1.0 && p.y == 2.0 && p.z == 3.0);
}

ENGINE_TEST(a_target_value_picks_what_the_camera_follows)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	const auto crate = l.solid("Crate", {5, 0.5, 0}, {0.5, 0.5, 0.5});
	l.orbit({{"target", double(crate)}, {"shoulder", 0}});
	l.begin();
	ENGINE_CHECK_EQ(l.game->third_person_target(), crate);
	l.tick();
	ENGINE_CHECK_NEAR(l.view().pivot.x, 5.0, 1e-9);
}

ENGINE_TEST(the_same_ticks_and_looks_give_the_same_camera)
{
	std::vector<Vec3> runs[2];
	for (auto& positions : runs) {
		Level l;
		l.corridor();
		l.character({0, 0, 4});
		l.orbit();
		l.begin();
		for (int t = 0; t < 300; ++t) {
			l.game->look(40 * std::sin(t * 0.07), 30 * std::cos(t * 0.05));
			l.tick({}, 0.5 * std::sin(t * 0.03), -2);
			positions.push_back(l.position(l.camera));
		}
	}
	ENGINE_REQUIRE(runs[0].size() == runs[1].size());
	for (std::size_t i = 0; i < runs[0].size(); ++i) ENGINE_REQUIRE(runs[0][i] == runs[1][i]);
}

// Milestone 11, slice 8: what engine.camera calls, on the camera itself and through Game.
ENGINE_TEST(set_angles_wraps_the_yaw_keeps_the_pitch_within_its_limits_and_counts_as_a_look)
{
	ThirdPersonSettings settings;
	settings.pitch_min = -30;
	settings.pitch_max = 20;
	ThirdPersonCamera camera(settings);
	camera.set_angles(1.5 * std::numbers::pi, 0.1);
	ENGINE_CHECK_NEAR(camera.state().yaw, -0.5 * std::numbers::pi, 1e-12);
	ENGINE_CHECK_NEAR(camera.state().pitch, 0.1, 0);
	camera.set_angles(0, 1);
	ENGINE_CHECK_NEAR(camera.state().pitch, 20 * std::numbers::pi / 180, 1e-12);
	camera.set_angles(0, -1);
	ENGINE_CHECK_NEAR(camera.state().pitch, -30 * std::numbers::pi / 180, 1e-12);
	// turn() keeps to the same limits, and both reset the time since the last look.
	camera.turn(0, 5);
	ENGINE_CHECK_NEAR(camera.state().pitch, 20 * std::numbers::pi / 180, 1e-12);
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.orbit();
	l.begin();
	for (int i = 0; i < 10; ++i) l.tick();
	ENGINE_CHECK(l.view().idle > 0.1);
	l.game->third_person_camera()->set_angles(0.5, 0);
	ENGINE_CHECK_NEAR(l.view().idle, 0.0, 0);
	ENGINE_CHECK_NEAR(l.view().yaw, 0.5, 0);
}

ENGINE_TEST(a_shorter_distance_pulls_the_arm_in_at_once_and_a_longer_one_eases_out)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.orbit({{"shoulder", 0}});
	l.begin();
	for (int i = 0; i < 10; ++i) l.tick();
	ENGINE_CHECK_NEAR(l.view().arm, 4.0, 1e-9);
	auto* camera = l.game->third_person_camera();
	camera->set_distance(2);
	ENGINE_CHECK_NEAR(camera->settings().distance, 2.0, 0);
	l.tick();
	ENGINE_CHECK_NEAR(l.view().arm, 2.0, 1e-9);
	ENGINE_CHECK(!l.view().blocked);
	ENGINE_CHECK_NEAR(distance(l.position(l.camera), l.view().focus), 2.0, 1e-6);
	camera->set_distance(6);
	l.tick();
	ENGINE_CHECK(l.view().arm > 2.0 && l.view().arm < 2.3);
	ENGINE_CHECK(!l.view().blocked);
	for (int i = 0; i < 300; ++i) l.tick();
	ENGINE_CHECK_NEAR(l.view().arm, 6.0, 1e-3);
	// Never below 0.
	camera->set_distance(-3);
	ENGINE_CHECK_NEAR(camera->settings().distance, 0.0, 0);
	l.tick();
	ENGINE_CHECK_NEAR(l.view().arm, 0.0, 1e-9);
}

ENGINE_TEST(a_new_target_is_followed_from_the_next_tick_with_the_behaviors_checks)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	const auto crate = l.solid("Crate", {5, 0.5, 0}, {0.5, 0.5, 0.5});
	l.orbit({{"shoulder", 0}});
	l.begin();
	for (int i = 0; i < 10; ++i) l.tick();
	ENGINE_CHECK_EQ(l.game->third_person_target(), l.hero);
	// Not itself, not nothing, not an entity the scene does not have.
	ENGINE_CHECK(!l.game->set_third_person_target(l.camera));
	ENGINE_CHECK(!l.game->set_third_person_target(0));
	ENGINE_CHECK(!l.game->set_third_person_target(crate + 1000));
	ENGINE_CHECK_EQ(l.game->third_person_target(), l.hero);
	ENGINE_CHECK(l.game->set_third_person_target(crate));
	ENGINE_CHECK_EQ(l.game->third_person_target(), crate);
	// The pivot glides there.
	l.tick();
	const double first = l.view().pivot.x;
	ENGINE_CHECK(first > 0.5 && first < 5);
	for (int i = 0; i < 240; ++i) l.tick();
	ENGINE_CHECK_NEAR(l.view().pivot.x, 5.0, 1e-6);
	ENGINE_CHECK_NEAR(l.view().pivot.y, 0.5, 1e-6);
	// A target that goes stops the camera where it is.
	l.remove(crate);
	const Vec3 before = l.position(l.camera);
	for (int i = 0; i < 10; ++i) l.tick();
	const Vec3 after = l.position(l.camera);
	ENGINE_CHECK(before == after);
	// A camera with nothing to follow is no third-person camera: there is nothing to set.
	Level none;
	none.floor();
	const auto box = none.solid("Box", {0, 0.5, 0}, {0.5, 0.5, 0.5});
	none.orbit({}, at(1, 2, 3));
	none.begin(false);
	ENGINE_CHECK(none.game->third_person_camera() == nullptr);
	ENGINE_CHECK(!none.game->set_third_person_target(box));
}

ENGINE_TEST(the_arm_is_never_longer_than_max_distance_so_walls_still_stop_it)
{
	ThirdPersonSettings settings;
	settings.distance = 1e20;
	ThirdPersonCamera camera(settings);
	ENGINE_CHECK_NEAR(camera.settings().distance, ThirdPersonCamera::max_distance, 0);
	camera.set_distance(5);
	camera.set_distance(1e20);
	ENGINE_CHECK_NEAR(camera.settings().distance, ThirdPersonCamera::max_distance, 0);
	// The longest arm a script can ask for still stops at a wall behind the target.
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.solid("Wall behind", {0, 2, 3}, {5, 2, 0.25});
	l.orbit({{"shoulder", 0}});
	l.begin();
	l.game->third_person_camera()->set_distance(1e20);
	for (int i = 0; i < 120; ++i) l.tick();
	ENGINE_CHECK(l.view().blocked);
	ENGINE_CHECK(l.view().arm < 3);
	ENGINE_CHECK(l.position(l.camera).z < 2.75);
	ENGINE_CHECK(!l.camera_in_geometry());
}

ENGINE_TEST(neither_the_camera_nor_what_hangs_under_it_can_be_its_target)
{
	Level l;
	l.floor();
	l.character({0, 0, 0});
	l.orbit({{"shoulder", 0}});
	const auto lamp = l.add("Lamp", at(0, 0, -1), {}, l.camera);
	const auto bulb = l.add("Bulb", at(0, 0, -0.5), {}, lamp);
	l.begin();
	ENGINE_CHECK(!l.game->set_third_person_target(l.camera));
	ENGINE_CHECK(!l.game->set_third_person_target(lamp));
	ENGINE_CHECK(!l.game->set_third_person_target(bulb));
	ENGINE_CHECK_EQ(l.game->third_person_target(), l.hero);
	// The behavior's own target is checked the same way: it follows the first character instead, and says why.
	Level authored;
	authored.floor();
	authored.character({0, 0, 0});
	const EntityId lamp_id = authored.hero + 2;
	authored.orbit({{"shoulder", 0}, {"target", double(lamp_id)}});
	ENGINE_REQUIRE(authored.add("Lamp", at(0, 0, -1), {}, authored.camera) == lamp_id);
	authored.begin(false);
	ENGINE_CHECK_EQ(authored.game->third_person_target(), authored.hero);
	const auto& issues = authored.game->setup_issues();
	ENGINE_REQUIRE(issues.size() == 1);
	ENGINE_CHECK(issues[0].find("is the camera or hangs under it") != std::string::npos);
}

ENGINE_TEST(the_camera_comes_down_with_a_character_seated_at_a_table_and_back_up)
{
	Level l;
	l.floor();
	// Where the seated capsule's middle is there is a table: an arm started there would have no length at all.
	const EntityId table = l.solid("Table", {0, 0.73, 0.6}, {0.7, 0.05, 0.4});
	l.character({0, 0, -1.5});
	l.orbit({{"shoulder", 0}});
	l.begin();
	for (int i = 0; i < 60; ++i) l.tick();
	ENGINE_CHECK_NEAR(l.view().focus.y, 1.6, 0.01);
	const double standing = l.view().arm;
	ENGINE_REQUIRE(static_cast<bool>(l.game->hold_character(l.hero)));
	ENGINE_REQUIRE(static_cast<bool>(l.game->step_character(l.hero, {{0, 0, 0.33f}, 0})));
	CharacterView view;
	view.height = 1.15;
	ENGINE_REQUIRE(static_cast<bool>(l.game->set_character_view(l.hero, view)));
	double last = l.view().focus.y, most = 0, shortest = 1e9;
	for (int i = 0; i < 180; ++i) {
		l.tick();
		most = std::max(most, std::abs(l.view().focus.y - last));
		last = l.view().focus.y;
		shortest = std::min(shortest, l.view().arm);
	}
	std::printf("camera looks from %.4f m, at most %.1f mm a tick on the way, its arm never under %.3f of %.3f m\n", l.view().focus.y, most * 1000, shortest, standing);
	ENGINE_CHECK_NEAR(l.view().focus.y, 1.15, 0.001);
	ENGINE_CHECK(most < 0.08);
	ENGINE_CHECK(shortest > 0.9 * standing);
	ENGINE_CHECK(!l.camera_in_geometry());
	ENGINE_CHECK(l.scene.inspect(table).has_value());
	ENGINE_REQUIRE(static_cast<bool>(l.game->step_character(l.hero, {{0, 0, -1.5f}, 0})));
	for (int i = 0; i < 150; ++i) l.tick();
	ENGINE_REQUIRE(static_cast<bool>(l.game->release_character(l.hero)));
	for (int i = 0; i < 90; ++i) l.tick();
	ENGINE_CHECK_NEAR(l.view().focus.y, 1.6, 0.01);
	ENGINE_CHECK(l.view().height == 1.6);
}

ENGINE_TEST(the_cameras_arm_keeps_its_length_at_the_table_whatever_the_held_characters_view)
{
	Level l;
	l.floor();
	l.solid("Table", {0, 0.73, 0.6}, {0.7, 0.05, 0.4});
	l.character({0, 0, -1.5});
	l.orbit({{"shoulder", 0}});
	l.begin();
	for (int i = 0; i < 60; ++i) l.tick();
	const double standing = l.view().arm;
	double shortest = 1e9;
	const auto watch = [&](int ticks) {
		for (int i = 0; i < ticks; ++i) {
			l.tick();
			shortest = std::min(shortest, l.view().arm);
		}
	};
	// At its seat before it has a view, with one, with only an eye, and with none again as it is about to get up.
	ENGINE_REQUIRE(static_cast<bool>(l.game->hold_character(l.hero)));
	ENGINE_REQUIRE(static_cast<bool>(l.game->step_character(l.hero, {{0, 0, 0.33f}, 0})));
	watch(150);
	ENGINE_CHECK_NEAR(l.view().focus.y, 1.6, 0.001);
	CharacterView view;
	view.height = 1.15;
	ENGINE_REQUIRE(static_cast<bool>(l.game->set_character_view(l.hero, view)));
	watch(90);
	ENGINE_CHECK_NEAR(l.view().focus.y, 1.15, 0.001);
	CharacterView eye;
	eye.eye = physics::Vec3{0, 1.2f, 0.4f};
	ENGINE_REQUIRE(static_cast<bool>(l.game->set_character_view(l.hero, eye)));
	watch(90);
	ENGINE_CHECK_NEAR(l.view().focus.y, 1.6, 0.001);
	ENGINE_REQUIRE(static_cast<bool>(l.game->set_character_view(l.hero, view)));
	watch(90);
	ENGINE_REQUIRE(static_cast<bool>(l.game->set_character_view(l.hero, std::nullopt)));
	watch(90);
	ENGINE_CHECK_NEAR(l.view().focus.y, 1.6, 0.001);
	std::printf("camera at the table, five views: its arm never under %.3f of %.3f m\n", shortest, standing);
	ENGINE_CHECK(shortest > 0.9 * standing);
	ENGINE_CHECK(!l.camera_in_geometry());
}

ENGINE_TEST(a_camera_that_looks_from_above_a_held_characters_head_stays_under_the_ceiling)
{
	Level l;
	l.floor();
	l.solid("Ceiling", {0, 2.25, 0}, {6, 0.25, 6}); // Its underside is 2 m up.
	l.character({0, 0, 0});
	l.orbit({{"shoulder", 0}, {"height", 2.3}});
	l.begin();
	for (int i = 0; i < 60; ++i) l.tick();
	const double standing = l.view().arm, focus = l.view().focus.y;
	ENGINE_CHECK(standing > 1);
	ENGINE_REQUIRE(static_cast<bool>(l.game->hold_character(l.hero)));
	for (int i = 0; i < 60; ++i) l.tick();
	ENGINE_CHECK_NEAR(l.view().arm, standing, 0.01);
	ENGINE_CHECK_NEAR(l.view().focus.y, focus, 0.01);
}

ENGINE_TEST(the_controlled_entity_is_what_the_third_person_camera_follows)
{
	Level l;
	l.floor();
	const EntityId first = l.character({0, 0, 0});
	const EntityId second = l.character({3, 0, 0});
	l.orbit({{"target", double(second)}});
	l.begin();
	ENGINE_CHECK(l.game->controlled() == second);
	ENGINE_CHECK(l.game->set_third_person_target(first));
	ENGINE_CHECK(l.game->controlled() == first);
	l.remove(first);
	ENGINE_CHECK(l.game->controlled() == 0);
	// Without such a camera and without a player, nobody is.
	Level bare;
	bare.floor();
	bare.character({0, 0, 0});
	bare.begin();
	ENGINE_CHECK(bare.game->controlled() == 0);
}
