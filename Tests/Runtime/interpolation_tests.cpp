// Render interpolation (Milestone 10, slice 5): what a frame draws between a run's last two fixed ticks. The history on
// its own, then a play session drawn at 144 Hz: drawn positions lie between the two tick states, a third-person camera
// never repeats or goes back, and drawing changes nothing the run does. Real Scene, CommandBus, Box3D and game; no window.
#include "engine/test/test.h"

#include <engine/runtime/frame_parts.h>
#include <engine/runtime/game_content.h>
#include <engine/runtime/play_session.h>
#include <engine/runtime/transform_history.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::runtime;

namespace {

constexpr std::chrono::nanoseconds frame_144{6'944'444};

Transform at(double x, double y, double z)
{
	Transform t;
	t.position = {x, y, z};
	return t;
}

struct Edits {
	Scene scene;
	commands::CommandBus bus{scene, 0};
	commands::Context context{"test", 3};

	EntityId add(const char* name, Transform t, Components c = {}, EntityId parent = 0)
	{
		auto r = bus.execute(context, bus.revision(), commands::Command(commands::CreateEntity{name, t, parent, 0, std::move(c)}));
		ENGINE_REQUIRE(static_cast<bool>(r));
		return r.value().created.front();
	}
	void move(EntityId id, Transform t) { ENGINE_REQUIRE(static_cast<bool>(bus.execute(context, bus.revision(), commands::Command(commands::SetTransform{id, t})))); }
};

Vec3 origin(const WorldTransform& w) { return {w.matrix[12], w.matrix[13], w.matrix[14]}; }

// Where a run draws an entity now: interpolated, or its scene transform.
Vec3 drawn(const PlaySession& run, EntityId id)
{
	if (const auto w = run.drawn_world(id)) return origin(*w);
	const auto w = run.scene().world_transform(id);
	ENGINE_REQUIRE(w.has_value());
	return origin(*w);
}

// A floor, a box falling from 20 m, a character on the floor and its third-person camera, the primary one.
struct Arena {
	SceneSnapshot snapshot;
	EntityId box = 0, hero = 0, camera = 0;
	Arena()
	{
		Edits e;
		Components floor;
		ColliderComponent slab;
		slab.half_extents = {40, 0.5, 40};
		floor.colliders = {slab};
		floor.mesh = MeshComponent{};
		e.add("Floor", at(0, -0.5, 0), floor);
		Components falling;
		falling.body = RigidBodyComponent{};
		falling.body->kind = BodyKind::Dynamic;
		falling.body->enable_sleep = false;
		ColliderComponent cube;
		cube.half_extents = {0.5, 0.5, 0.5};
		falling.colliders = {cube};
		falling.mesh = MeshComponent{};
		box = e.add("Box", at(6, 20, 0), falling);
		Components character;
		character.body = RigidBodyComponent{};
		character.body->kind = BodyKind::Kinematic;
		ColliderComponent capsule;
		capsule.shape = ColliderShape::Capsule;
		capsule.radius = 0.3;
		capsule.half_height = 0.6;
		capsule.center = {0, 0.9, 0};
		character.colliders = {capsule};
		character.mesh = MeshComponent{};
		character.behaviors = {{"character_mover", {}}};
		hero = e.add("Hero", at(0, 0, 0), character);
		Components lens;
		lens.camera = CameraComponent{};
		lens.camera->primary = true;
		lens.behaviors = {{"third_person_camera", {{"shoulder", 0}}}};
		camera = e.add("Camera", at(0, 2, 4), lens);
		snapshot = e.scene.snapshot();
	}
};

gameplay::InputFrame forward()
{
	gameplay::InputFrame input;
	input.held[std::size_t(gameplay::Action::MoveForward)] = true;
	return input;
}

std::unique_ptr<PlaySession> start(const Arena& arena, GameContent& content)
{
	auto started = PlaySession::start(arena.snapshot, content);
	ENGINE_REQUIRE(static_cast<bool>(started));
	auto run = std::move(started.value());
	ENGINE_REQUIRE(run->game() != nullptr);
	ENGINE_CHECK(run->game()->setup_issues().empty());
	run->game()->start();
	return run;
}

} // namespace

ENGINE_TEST(the_history_draws_what_moved_in_the_tick_between_its_two_states)
{
	Edits e;
	const auto mover = e.add("Mover", at(0, 0, 0));
	const auto rider = e.add("Rider", at(0, 1, 0), {}, mover);
	const auto still = e.add("Still", at(5, 0, 0));
	TransformHistory h;
	h.begin_tick(e.scene);
	Transform turned = at(1, 0, 0);
	turned.rotation = {0, std::sin(std::numbers::pi / 4), 0, std::cos(std::numbers::pi / 4)}; // 90 degrees about +Y.
	e.move(mover, turned);
	h.end_tick(e.scene);
	ENGINE_CHECK(h.moving(mover));
	ENGINE_CHECK(!h.moving(rider) && !h.moving(still));
	// A quarter of the way: a quarter of the move and of the turn.
	const auto w = h.drawn_world(e.scene, mover, 0.25);
	ENGINE_REQUIRE(w.has_value());
	ENGINE_CHECK_NEAR(w->matrix[12], 0.25, 1e-12);
	const auto local = h.drawn_local(e.scene, mover, 0.25);
	ENGINE_REQUIRE(local.has_value());
	ENGINE_CHECK_NEAR(local->rotation.y, std::sin(std::numbers::pi / 16), 1e-9);
	// The rider is carried: its own local, under its parent as drawn.
	const auto r = h.drawn_world(e.scene, rider, 0.5);
	ENGINE_REQUIRE(r.has_value());
	ENGINE_CHECK_NEAR(r->matrix[12], 0.5, 1e-12);
	ENGINE_CHECK_NEAR(r->matrix[13], 1.0, 1e-12);
	// What did not move, and anything at alpha 1, is drawn at its scene transform.
	ENGINE_CHECK(!h.drawn_world(e.scene, still, 0.5).has_value());
	ENGINE_CHECK(!h.drawn_world(e.scene, mover, 1.0).has_value());
	// At alpha 0, exactly where the tick began.
	const auto begun = h.drawn_world(e.scene, mover, 0.0);
	ENGINE_REQUIRE(begun.has_value());
	ENGINE_CHECK(begun->matrix[12] == 0.0 && begun->matrix[0] == 1.0);
}

ENGINE_TEST(teleports_new_entities_and_host_writes_are_drawn_where_they_are)
{
	Edits e;
	const auto jumper = e.add("Jumper", at(0, 0, 0));
	const auto walker = e.add("Walker", at(0, 0, 0));
	TransformHistory h;
	h.begin_tick(e.scene);
	e.move(jumper, at(0, 0, 5)); // A respawn, or a script putting it elsewhere.
	e.move(walker, at(0, 0, 1));
	const auto born = e.add("Born", at(3, 0, 0));
	h.end_tick(e.scene);
	ENGINE_CHECK(!h.moving(jumper));
	ENGINE_CHECK(!h.drawn_world(e.scene, jumper, 0.5).has_value());
	ENGINE_CHECK(!h.drawn_world(e.scene, born, 0.5).has_value());
	ENGINE_CHECK(h.drawn_world(e.scene, walker, 0.5).has_value());
	// A host moving it between ticks (the first-person view's write) wins over the tick's states.
	e.move(walker, at(0, 0, 3));
	const auto local = h.drawn_local(e.scene, walker, 0.5);
	ENGINE_REQUIRE(local.has_value());
	ENGINE_CHECK_EQ(local->position.z, 3.0);
	// And snap() draws it where it is.
	e.move(walker, at(0, 0, 1));
	ENGINE_CHECK(h.drawn_world(e.scene, walker, 0.5).has_value());
	h.snap(walker);
	ENGINE_CHECK(!h.drawn_world(e.scene, walker, 0.5).has_value());
}

ENGINE_TEST(drawn_positions_lie_between_the_two_fixed_step_states)
{
	const Arena arena;
	GameContent content;
	auto run = start(arena, content);
	std::map<std::uint64_t, Vec3> after; // Where each tick left the box.
	after[0] = run->scene().inspect(arena.box)->transform.position;
	std::optional<double> last_y;
	int checked = 0;
	for (int f = 0; f < 120; ++f) {
		run->set_input({});
		run->update(frame_144);
		const auto t = run->ticks();
		after[t] = run->scene().inspect(arena.box)->transform.position;
		if (t < 2) continue;
		ENGINE_REQUIRE(after.contains(t - 1)); // At 144 Hz no update runs two ticks.
		const double alpha = run->interpolation_alpha();
		ENGINE_CHECK(alpha >= 0 && alpha < 1);
		const double a = after[t - 1].y, b = after[t].y;
		const Vec3 p = drawn(*run, arena.box);
		ENGINE_CHECK(p.y <= std::max(a, b) + 1e-9 && p.y >= std::min(a, b) - 1e-9);
		ENGINE_CHECK_NEAR(p.y, a + (b - a) * alpha, 1e-9);
		// The frame's parts draw it there too.
		std::vector<std::string> problems;
		ScenePartsOptions options;
		options.world = [&](EntityId id) { return run->drawn_world(id); };
		const auto parts = scene_parts(run->view(), run->scene().snapshot().entities, options, [&](const std::string& text) { problems.push_back(text); });
		const auto binding = std::ranges::find_if(parts.meshes, [&](const renderer::MeshBinding& m) { return m.entity == arena.box; });
		ENGINE_REQUIRE(binding != parts.meshes.end());
		ENGINE_REQUIRE(binding->world.has_value());
		ENGINE_CHECK_NEAR(binding->world->matrix[13], p.y, 1e-12);
		// Falling, every frame lower than the last: never the same twice, never back up.
		if (last_y) ENGINE_CHECK(p.y < *last_y);
		last_y = p.y;
		++checked;
	}
	ENGINE_CHECK(checked > 100);
	// Paused, the last tick as it left things.
	run->pause();
	ENGINE_CHECK_EQ(run->interpolation_alpha(), 1.0);
	ENGINE_CHECK(!run->drawn_world(arena.box).has_value());
}

ENGINE_TEST(a_third_person_camera_drawn_at_144_hz_never_repeats_or_goes_back)
{
	const Arena arena;
	GameContent content;
	auto run = start(arena, content);
	std::vector<double> camera_z, hero_z;
	for (int f = 0; f < 288; ++f) {
		run->set_input(forward());
		run->update(frame_144);
		camera_z.push_back(drawn(*run, arena.camera).z);
		hero_z.push_back(drawn(*run, arena.hero).z);
	}
	ENGINE_CHECK(run->ticks() >= 119);
	ENGINE_CHECK(hero_z.back() < -5); // Two seconds of walking forward, down -Z.
	// Once the walk is under way (a quarter of a second), every frame is further on than the one before.
	int backwards = 0, repeated = 0;
	for (std::size_t i = 37; i < camera_z.size(); ++i) {
		for (const auto* z : {&camera_z, &hero_z}) {
			if ((*z)[i] > (*z)[i - 1]) ++backwards;
			if ((*z)[i] == (*z)[i - 1]) ++repeated;
		}
		if (camera_z[i] >= camera_z[i - 1]) std::fprintf(stderr, "frame %zu: camera z %.9f after %.9f\n", i, camera_z[i], camera_z[i - 1]);
	}
	ENGINE_CHECK_EQ(backwards, 0);
	ENGINE_CHECK_EQ(repeated, 0);
}

ENGINE_TEST(resuming_a_paused_or_stepped_run_never_draws_behind_the_paused_frame)
{
	const Arena arena;
	GameContent content;
	auto run = start(arena, content);
	for (int stepped = 0; stepped < 2; ++stepped) {
		// Walking forward (-Z), paused part way into a tick, perhaps stepped once, then resumed.
		for (int f = 0; f < 100; ++f) {
			run->set_input(forward());
			run->update(frame_144);
		}
		run->pause();
		if (stepped) {
			run->set_input(forward());
			ENGINE_REQUIRE(static_cast<bool>(run->step()));
		}
		double camera_z = drawn(*run, arena.camera).z, hero_z = drawn(*run, arena.hero).z;
		run->resume();
		int no_tick_frames = 0;
		for (int f = 0; f < 60; ++f) {
			const auto ticks = run->ticks();
			run->set_input(forward());
			run->update(frame_144);
			if (run->ticks() == ticks) ++no_tick_frames;
			const double c = drawn(*run, arena.camera).z, h = drawn(*run, arena.hero).z;
			if (c > camera_z || h > hero_z) std::fprintf(stderr, "frame %d after resuming: camera z %.9f after %.9f, hero z %.9f after %.9f\n", f, c, camera_z, h, hero_z);
			ENGINE_CHECK(c <= camera_z);
			ENGINE_CHECK(h <= hero_z);
			camera_z = c;
			hero_z = h;
		}
		ENGINE_CHECK(no_tick_frames > 0); // Frames that ran no tick were drawn, the case that went back.
	}
}

ENGINE_TEST(drawing_interpolated_frames_changes_nothing_the_run_does)
{
	const Arena arena;
	GameContent content;
	// One run drawn at 144 Hz with everything interpolated, one ticked a whole step at a time and never drawn.
	auto drawn_run = start(arena, content), plain = start(arena, content);
	std::vector<std::string> problems;
	const auto problem = [&](const std::string& text) { problems.push_back(text); };
	std::vector<double> looks; // Since the last tick: the plain run takes them all before the same tick.
	for (int f = 0; f < 300; ++f) {
		drawn_run->set_input(forward());
		looks.push_back(f % 50 < 25 ? 4.0 : -4.0);
		drawn_run->game()->look(looks.back(), 0);
		const auto before = drawn_run->ticks();
		drawn_run->update(frame_144);
		ScenePartsOptions options;
		options.debris = drawn_run->drawn_debris();
		options.world = [&](EntityId id) { return drawn_run->drawn_world(id); };
		(void)scene_parts(drawn_run->view(), drawn_run->scene().snapshot().entities, options, problem);
		for (auto t = before; t < drawn_run->ticks(); ++t) {
			// The same look and input, given before the same tick.
			plain->set_input(forward());
			if (t == before) {
				for (const double dx : looks) plain->game()->look(dx, 0);
				looks.clear();
			}
			plain->update(PlaySession::fixed_step);
		}
		ENGINE_REQUIRE(drawn_run->ticks() == plain->ticks());
		const auto a = drawn_run->scene().snapshot(), b = plain->scene().snapshot();
		ENGINE_REQUIRE(a == b);
	}
	ENGINE_CHECK(drawn_run->ticks() > 120);
	ENGINE_CHECK(drawn_run->issues().empty());
}
