// Render interpolation (Milestone 10, slice 5): what a frame draws between a run's last two fixed ticks. The history on
// its own, then a play session drawn at 144 Hz: drawn positions lie between the two tick states, a third-person camera
// never repeats or goes back, and drawing changes nothing the run does. Milestone 11 (slice 7): skinned poses, ragdolls,
// horde agents and emitters drawn between ticks too, through PlaySession::frame_view(). Real Scene, CommandBus, Box3D,
// ozz and game, the sample's content; no window.
#include "engine/test/test.h"

#include <engine/runtime/frame_parts.h>
#include <engine/runtime/game_content.h>
#include <engine/runtime/horde_parts.h>
#include <engine/runtime/play_session.h>
#include <engine/runtime/transform_history.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <span>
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

namespace {
// A chain `depth` links deep, chain[k] k + 1 levels deep and k metres up (each link 1 m above its parent).
std::vector<EntityId> make_chain(Edits& e, std::size_t depth)
{
	SceneSnapshot whole;
	std::vector<EntityId> chain;
	for (std::size_t i = 0; i < depth; ++i) {
		EntityRecord link;
		link.id = EntityId(i + 1);
		link.parent = i ? EntityId(i) : 0;
		link.name = "Link";
		link.transform = at(0, i ? 1.0 : 0.0, 0);
		whole.entities.push_back(link);
		chain.push_back(link.id);
	}
	whole.next_id = EntityId(depth + 1);
	ENGINE_REQUIRE(static_cast<bool>(e.bus.execute(e.context, e.bus.revision(), commands::Command(commands::ReplaceScene{whole}))));
	return chain;
}
}

ENGINE_TEST(a_chain_of_any_depth_is_drawn_blended_down_to_its_last_link)
{
	// Engine limits fixes (docs/evidence/m12-limits/LIMITS.md, issue 2). A chain 5,000 deep, a link near its top moving:
	// everything under it is carried, the deepest link too (once composed from only part of its chain, then not blended).
	Edits e;
	const std::size_t depth = 5000;
	const auto chain = make_chain(e, depth);
	const auto still = e.add("Still", at(5, 0, 0));
	const std::size_t moving = 100;
	TransformHistory h;
	h.begin_tick(e.scene);
	e.move(chain[moving], at(1, 1, 0));
	h.end_tick(e.scene);
	ENGINE_CHECK(h.moving(chain[moving]));
	for (const std::size_t k : {moving, std::size_t(4095), std::size_t(4096), depth - 1}) {
		const auto drawn = h.drawn_world(e.scene, chain[k], 0.5);
		ENGINE_REQUIRE(drawn.has_value());
		ENGINE_CHECK_NEAR(drawn->matrix[12], 0.5, 1e-9);
		ENGINE_CHECK_NEAR(drawn->matrix[13], double(k), 1e-9);
	}
	// At alpha 0 the deepest link is exactly where the scene had it before the tick; later alphas follow.
	const auto begun = h.drawn_world(e.scene, chain.back(), 0.0);
	ENGINE_REQUIRE(begun.has_value());
	ENGINE_CHECK_NEAR(begun->matrix[12], 0.0, 1e-9);
	const auto later = h.drawn_world(e.scene, chain.back(), 0.75);
	ENGINE_REQUIRE(later.has_value());
	ENGINE_CHECK_NEAR(later->matrix[12], 0.75, 1e-9);
	// Above the moving link, and beside the chain: nothing to blend.
	ENGINE_CHECK(!h.drawn_world(e.scene, chain[moving - 1], 0.5).has_value());
	ENGINE_CHECK(!h.drawn_world(e.scene, still, 0.5).has_value());
	// Reparented between ticks under the moving link: carried as the scene now stands.
	ENGINE_REQUIRE(static_cast<bool>(e.bus.execute(e.context, e.bus.revision(), commands::Command(commands::SetParent{still, chain[moving]}))));
	const auto adopted = h.drawn_world(e.scene, still, 0.5);
	ENGINE_REQUIRE(adopted.has_value());
	ENGINE_CHECK_NEAR(adopted->matrix[12], 5.5, 1e-9);
	// A host's write between ticks to a link that did not move is drawn at once, under the blended link.
	e.move(chain[moving + 1], at(0, 2, 0));
	const auto written = h.drawn_world(e.scene, chain[moving + 1], 0.5);
	ENGINE_REQUIRE(written.has_value());
	ENGINE_CHECK_NEAR(written->matrix[13], double(moving) + 2.0, 1e-9);
	const auto under_written = h.drawn_world(e.scene, chain.back(), 0.5);
	ENGINE_REQUIRE(under_written.has_value());
	ENGINE_CHECK_NEAR(under_written->matrix[13], double(depth), 1e-9);
	// After clear() nothing is blended.
	h.clear();
	ENGINE_CHECK(!h.drawn_world(e.scene, chain.back(), 0.5).has_value());
}

ENGINE_TEST(drawing_every_link_of_a_deep_moving_chain_costs_the_chain_not_its_square)
{
	// Review of the engine limits fixes: with the top of a chain 50,000 deep moving, every link was found by walking up
	// to its root and composing every matrix on the way, each frame: about 1.25e9 matrix products for one frame here. A
	// frame now composes each link once. Several frames, each at a new alpha, well inside a generous time.
	Edits e;
	const std::size_t depth = 50000;
	const auto chain = make_chain(e, depth);
	TransformHistory h;
	h.begin_tick(e.scene);
	e.move(chain[0], at(1, 0, 0));
	h.end_tick(e.scene);
	const auto started = std::chrono::steady_clock::now();
	for (const double alpha : {0.25, 0.5, 0.75}) {
		std::size_t blended = 0;
		for (const auto id : chain)
			if (h.drawn_world(e.scene, id, alpha)) ++blended;
		ENGINE_CHECK_EQ(blended, depth);
		const auto last = h.drawn_world(e.scene, chain.back(), alpha);
		ENGINE_REQUIRE(last.has_value());
		ENGINE_CHECK_NEAR(last->matrix[12], alpha, 1e-9);
		ENGINE_CHECK_NEAR(last->matrix[13], double(depth - 1), 1e-9);
	}
	const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
	std::printf("three frames of a moving chain %zu deep: %.3f s\n", depth, seconds);
	ENGINE_CHECK(seconds < 10.0);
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

// Milestone 14, slice 1c: a first-person view that the tick turned (a held character sitting down) and the mouse turned
// since. It keeps the tick's blend, with the mouse's turn on top; dropping the blend made it jump ahead and back.
ENGINE_TEST(a_look_between_ticks_is_drawn_on_top_of_the_ticks_own_turn)
{
	const auto facing = [](double degrees) {
		Transform t = at(0, 1.6, 0);
		const double half = degrees * std::numbers::pi / 360;
		t.rotation = {0, std::sin(half), 0, std::cos(half)};
		return t;
	};
	const auto degrees_of = [](const Transform& t) { return 2 * std::atan2(t.rotation.y, t.rotation.w) * 180 / std::numbers::pi; };
	Edits e;
	const auto eye = e.add("Eye", facing(0));
	TransformHistory h;
	h.begin_tick(e.scene);
	e.move(eye, facing(10));
	h.end_tick(e.scene);
	const auto quiet = h.drawn_local(e.scene, eye, 0.5);
	ENGINE_REQUIRE(quiet.has_value());
	ENGINE_CHECK_NEAR(degrees_of(*quiet), 5.0, 1e-3);
	e.move(eye, facing(12)); // The mouse: 2 degrees more.
	for (const double alpha : {0.0, 0.5, 1.0}) {
		const auto looked = h.drawn_local(e.scene, eye, alpha);
		ENGINE_REQUIRE(looked.has_value());
		ENGINE_CHECK_NEAR(degrees_of(*looked), 10 * alpha + 2, 1e-2);
	}
	// A host that moved it too has put it somewhere: it is drawn there.
	Transform put = facing(12);
	put.position.x = 1;
	e.move(eye, put);
	const auto there = h.drawn_local(e.scene, eye, 0.5);
	ENGINE_REQUIRE(there.has_value());
	ENGINE_CHECK(*there == put);
}

// Milestone 12, slice 1b: the history is told what the tick's commits touched. It must say what comparing every entity
// before and after the tick says, whatever happened in between.
ENGINE_TEST(the_history_says_what_comparing_the_whole_scene_says)
{
	Edits e;
	std::mt19937 random(7);
	const auto roll = [&](std::size_t n) { return std::size_t(random() % n); };
	// Never two in one call's arguments, where each compiler chooses its own order: into variables, in the one MSVC took.
	const auto place = [&] {
		const double z = double(roll(2)) * 5, y = double(roll(3)) * 0.4, x = double(roll(5)) * 0.4;
		return at(x, y, z);
	};
	for (int i = 0; i < 10; ++i) e.add("Start", place());
	TransformHistory h;
	int moving = 0, still = 0;
	for (int tick = 0; tick < 300; ++tick) {
		if (roll(5) == 0) { // Between ticks: not the tick's.
			const auto to = place();
			e.move(e.scene.ids()[roll(e.scene.size())], to);
		}
		h.begin_tick(e.scene);
		const auto whole = e.scene.snapshot();
		std::map<EntityId, Transform> before;
		for (const auto& r : whole.entities) before.emplace(r.id, r.transform);
		const auto edits = roll(5);
		for (std::size_t i = 0; i < edits; ++i) {
			const auto ids = e.scene.ids();
			const auto id = ids[roll(ids.size())];
			switch (roll(8)) {
			case 0: {
				const EntityId parent = roll(2) ? id : 0;
				e.add("Born", place(), {}, parent);
				break;
			}
			case 1:
				if (ids.size() > 6) ENGINE_REQUIRE(static_cast<bool>(e.bus.execute(e.context, e.bus.revision(), commands::Command(commands::DeleteEntity{id}))));
				break;
			case 2: // Everything back as the tick found it: entities removed in it return under their IDs.
				ENGINE_REQUIRE(static_cast<bool>(e.bus.execute(e.context, e.bus.revision(), commands::Command(commands::ReplaceScene{whole}))));
				break;
			case 3: { // A rename and a move in one batch, the way that commits whole records.
				const commands::Command both[] = {commands::RenameEntity{id, "Renamed"}, commands::SetTransform{id, place()}};
				ENGINE_REQUIRE(static_cast<bool>(e.bus.execute(e.context, e.bus.revision(), std::span<const commands::Command>(both))));
				break;
			}
			default: e.move(id, place()); break;
			}
		}
		h.end_tick(e.scene);
		e.scene.for_each([&](const EntityView& now) {
			const auto was = before.find(now.id());
			bool moved = was != before.end() && was->second != now.transform();
			if (moved) {
				const auto &a = was->second.position, &b = now.transform().position;
				moved = std::hypot(b.x - a.x, b.y - a.y, b.z - a.z) <= TransformHistory::teleport_distance;
			}
			ENGINE_CHECK_EQ(h.moving(now.id()), moved);
			if (moved) ENGINE_CHECK((h.drawn_local(e.scene, now.id(), 0) == was->second));
			++(moved ? moving : still);
		});
		for (const auto& [id, t] : before)
			if (!e.scene.contains(id)) ENGINE_CHECK(!h.moving(id));
	}
	ENGINE_CHECK(moving > 100 && still > 1000);
}

ENGINE_TEST(a_history_that_goes_on_in_another_scene_starts_anew_there)
{
	TransformHistory h;
	{
		Edits first;
		const auto id = first.add("Mover", at(0, 0, 0));
		h.begin_tick(first.scene);
		first.move(id, at(1, 0, 0));
		h.end_tick(first.scene);
		ENGINE_CHECK(h.moving(id));
	}
	Edits second;
	const auto id = second.add("Mover", at(0, 0, 0));
	h.end_tick(second.scene); // No tick of this scene began.
	ENGINE_CHECK(!h.moving(id));
	h.begin_tick(second.scene);
	second.move(id, at(0, 1, 0));
	h.end_tick(second.scene);
	ENGINE_CHECK(h.moving(id));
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

// ---- Poses, ragdolls, horde agents and emitters between ticks (Milestone 11, slice 7) ----
namespace {

namespace fs = std::filesystem;
const fs::path sample = fs::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter";

SceneSnapshot read_sample(const char* name)
{
	std::ifstream file(sample / name, std::ios::binary);
	auto snapshot = read_scene(file);
	ENGINE_REQUIRE(static_cast<bool>(snapshot));
	return snapshot.value();
}

EntityId named(const Scene& scene, const std::string& name)
{
	for (const auto& e : scene.snapshot().entities)
		if (e.name == name) return e.id;
	ENGINE_REQUIRE(false);
	return 0;
}

std::unique_ptr<PlaySession> start_sample(const char* scene, GameContent& content)
{
	auto started = PlaySession::start(read_sample(scene), content);
	ENGINE_REQUIRE(static_cast<bool>(started));
	auto run = std::move(started.value());
	ENGINE_REQUIRE(run->game() != nullptr);
	ENGINE_CHECK(run->game()->setup_issues().empty());
	run->game()->start();
	return run;
}

// What a host draws each frame: animators bound from the tick's view, then the models, the horde and the emitters from
// the frame's, between the ticks.
SceneParts draw(PlaySession& run, std::vector<std::string>& problems)
{
	const auto problem = [&](const std::string& text) {
		if (std::ranges::find(problems, text) == problems.end()) problems.push_back(text);
	};
	const auto entities = run.scene().snapshot().entities;
	run.animation().set_animators(run.view().animator_inputs(entities, [](const EntityRecord&) { return true; }, problem));
	const auto shown = run.frame_view();
	ScenePartsOptions options;
	options.debris = run.drawn_debris();
	options.world = [&](EntityId id) { return run.drawn_world(id); };
	auto parts = scene_parts(shown, entities, options, problem);
	if (const auto* game = run.game()) run.horde_drawing().add(parts, shown, *game, problem, run.interpolation_alpha());
	run.particles().set_emitters(shown.emitter_inputs(entities, [](EntityId) { return true; }, problem));
	(void)particle_parts(run.particles(), shown.content(), problem);
	return parts;
}

std::array<double, 3> joint_at(const renderer::Pose& pose, std::size_t j) { return {double((*pose)[j][12]), double((*pose)[j][13]), double((*pose)[j][14])}; }

// Every joint of `drawn` where blending `before` into `after` at `alpha` puts it: their translations lerped.
int joints_off(const renderer::Pose& drawn, const renderer::Pose& before, const renderer::Pose& after, double alpha)
{
	ENGINE_REQUIRE(drawn && before && after && drawn->size() == after->size() && before->size() == after->size());
	int off = 0;
	for (std::size_t j = 0; j < after->size(); ++j) {
		const auto a = joint_at(before, j), b = joint_at(after, j), d = joint_at(drawn, j);
		for (std::size_t k = 0; k < 3; ++k)
			if (std::abs(d[k] - (a[k] + (b[k] - a[k]) * alpha)) > 1e-4) ++off;
	}
	return off;
}

const renderer::MeshBinding* binding_of(const SceneParts& parts, std::uint64_t entity)
{
	const auto found = std::ranges::find_if(parts.meshes, [&](const renderer::MeshBinding& m) { return m.entity == entity; });
	return found == parts.meshes.end() ? nullptr : &*found;
}

} // namespace

ENGINE_TEST(a_skinned_model_and_a_ragdoll_are_drawn_between_their_tick_poses)
{
	GameContent content;
	ENGINE_REQUIRE(content.open(sample / "Assets"));
	auto run = start_sample("physics_shooter.scene", content);
	const EntityId enemy = named(run->scene(), "Enemy 2");
	std::vector<std::string> problems;
	// Walking: each frame's pose between the poses before and after the last tick, the frame's mesh drawn with it.
	int blended = 0;
	for (int f = 0; f < 144; ++f) {
		run->update(frame_144);
		const auto parts = draw(*run, problems);
		if (run->ticks() < 2) continue;
		const double alpha = run->interpolation_alpha();
		const auto drawn = run->frame_view().shown_pose(enemy);
		const auto before = run->animation().previous_pose(enemy), after = run->animation().pose(enemy);
		ENGINE_CHECK(run->view().shown_pose(enemy) == after); // The tick side keeps the tick's pose.
		ENGINE_CHECK_EQ(joints_off(drawn, before, after, alpha), 0);
		const auto* mesh = binding_of(parts, enemy);
		ENGINE_REQUIRE(mesh != nullptr);
		ENGINE_CHECK(mesh->pose == drawn); // Kept per tick and alpha: the frame's binding is the same pose.
		if (alpha > 0.05 && alpha < 0.95 && *before != *after) {
			ENGINE_CHECK(drawn != after && drawn != before);
			++blended;
		}
	}
	ENGINE_CHECK(blended > 50);
	// Fallen as a ragdoll: drawn between the pose its bodies gave it in the last tick and the one before.
	ENGINE_REQUIRE(static_cast<bool>(run->start_ragdoll(enemy)));
	std::map<std::uint64_t, renderer::Pose> lying; // By the tick that left it.
	lying[run->ticks()] = run->ragdoll_pose(enemy);
	blended = 0;
	for (int f = 0; f < 144; ++f) {
		const auto ticks = run->ticks();
		run->update(frame_144);
		for (auto t = ticks + 1; t <= run->ticks(); ++t) ENGINE_REQUIRE(t == run->ticks()); // One tick a frame at most.
		lying[run->ticks()] = run->ragdoll_pose(enemy);
		const auto parts = draw(*run, problems);
		const double alpha = run->interpolation_alpha();
		const auto drawn = run->frame_view().shown_pose(enemy);
		ENGINE_CHECK(drawn == run->drawn_ragdoll_pose(enemy));
		ENGINE_CHECK(run->view().shown_pose(enemy) == run->ragdoll_pose(enemy));
		ENGINE_REQUIRE(binding_of(parts, enemy) != nullptr);
		ENGINE_CHECK(binding_of(parts, enemy)->pose == drawn);
		if (!lying.contains(run->ticks() - 1)) continue;
		const auto before = lying[run->ticks() - 1], after = lying[run->ticks()];
		ENGINE_CHECK_EQ(joints_off(drawn, before, after, alpha), 0);
		if (alpha > 0.05 && alpha < 0.95 && *before != *after) ++blended;
	}
	ENGINE_CHECK(blended > 30); // It fell, and was drawn falling between the ticks.
	// Paused early in a tick, every pose as its last tick left it.
	for (int f = 0; f < 10 && run->interpolation_alpha() > 0.4; ++f) run->update(frame_144);
	ENGINE_REQUIRE(run->interpolation_alpha() <= 0.4);
	run->pause();
	ENGINE_CHECK(run->frame_view().shown_pose(enemy) == run->ragdoll_pose(enemy));
	const EntityId other = named(run->scene(), "Enemy 1");
	ENGINE_CHECK(run->frame_view().shown_pose(other) == run->animation().pose(other));
	// Resumed, drawn as it is until a tick has run, never behind the paused frame.
	run->resume();
	const auto paused_at = run->ticks();
	run->update(std::chrono::milliseconds(1));
	ENGINE_REQUIRE(run->ticks() == paused_at);
	ENGINE_CHECK(run->interpolation_alpha() > 0 && run->interpolation_alpha() < 1);
	ENGINE_CHECK(run->frame_view().shown_pose(other) == run->animation().pose(other));
	ENGINE_CHECK(run->frame_view().shown_pose(enemy) == run->ragdoll_pose(enemy));
	// Once a tick has run, drawn between again.
	while (run->ticks() == paused_at) run->update(frame_144);
	if (run->interpolation_alpha() > 0.05 && *run->animation().previous_pose(other) != *run->animation().pose(other))
		ENGINE_CHECK(run->frame_view().shown_pose(other) != run->animation().pose(other));
	ENGINE_CHECK(run->issues().empty());
	ENGINE_CHECK(problems.empty());
}

ENGINE_TEST(a_horde_agent_is_drawn_between_its_ticks_unless_it_is_new_jumped_or_changed_its_clip)
{
	HordeAgentState before;
	before.id = 4;
	before.position = {1, 2};
	before.yaw = 3.0f;
	before.clip = horde::Clip::Walk;
	before.clip_time = 1.0f;
	HordeAgentState after = before;
	after.position = {1.5f, 1.0f};
	after.yaw = -3.0f; // 0.28 rad on, the short way through pi.
	after.clip_time = 1.5f;
	const auto half = HordeDrawing::between(&before, after, 0.5);
	ENGINE_CHECK_NEAR(half.position.x, 1.25, 1e-6);
	ENGINE_CHECK_NEAR(half.position.z, 1.5, 1e-6);
	ENGINE_CHECK_NEAR(std::remainder(double(half.yaw) - std::numbers::pi, 2 * std::numbers::pi), 0.0, 1e-5);
	ENGINE_CHECK_NEAR(half.clip_time, 1.25, 1e-6);
	ENGINE_CHECK(half.clip == horde::Clip::Walk && half.id == 4);
	const auto same = [](const HordeAgentState& a, const HordeAgentState& b) {
		return a.id == b.id && a.position.x == b.position.x && a.position.z == b.position.z && a.yaw == b.yaw && a.clip == b.clip && a.clip_time == b.clip_time;
	};
	ENGINE_CHECK(same(HordeDrawing::between(&before, after, 0), before));
	ENGINE_CHECK(same(HordeDrawing::between(&before, after, 1), after));
	// New in the tick, jumped more than 2 m, a new clip, or its clip started over: drawn where the tick left it.
	ENGINE_CHECK(same(HordeDrawing::between(nullptr, after, 0.5), after));
	HordeAgentState jumped = after;
	jumped.position = {1, 4.1f};
	ENGINE_CHECK(same(HordeDrawing::between(&before, jumped, 0.5), jumped));
	HordeAgentState attacking = after;
	attacking.clip = horde::Clip::Attack;
	attacking.clip_time = 0.01f;
	ENGINE_CHECK(same(HordeDrawing::between(&before, attacking, 0.5), attacking));
	HordeAgentState again = after;
	again.clip_time = 0.01f;
	ENGINE_CHECK(same(HordeDrawing::between(&before, again, 0.5), again));

	// A horde arena drawn at 144 Hz, every agent skinned: each drawn between its two tick states, found by its id.
	GameContent content;
	ENGINE_REQUIRE(content.open(sample / "Assets"));
	auto run = start_sample("horde_arena.scene", content);
	run->horde_drawing().options.crowds = false;
	std::map<std::uint32_t, HordeAgentState> was, now; // Before and after the last tick.
	const auto agents = [&] {
		std::map<std::uint32_t, HordeAgentState> out;
		const auto* h = run->game()->horde();
		ENGINE_REQUIRE(h != nullptr);
		for (std::size_t i = 0; i < h->size(); ++i) out[h->ids()[i]] = {h->ids()[i], h->positions()[i], h->yaws()[i], h->clips()[i], h->clip_times()[i]};
		return out;
	};
	now = agents();
	std::vector<std::string> problems;
	int between = 0, snapped = 0;
	for (int f = 0; f < 1000; ++f) {
		const auto ticks = run->ticks();
		run->update(frame_144);
		if (run->ticks() != ticks) {
			was = std::move(now);
			now = agents();
		}
		const auto parts = draw(*run, problems);
		const double alpha = run->interpolation_alpha();
		for (const auto& [id, ticked] : now) {
			const auto* mesh = binding_of(parts, renderer::runtime_object_base + 0x100000000ull + id);
			ENGINE_REQUIRE(mesh != nullptr && mesh->world.has_value());
			const auto found = was.find(id);
			const auto expected = HordeDrawing::between(found == was.end() ? nullptr : &found->second, ticked, alpha);
			ENGINE_CHECK_NEAR(mesh->world->matrix[12], expected.position.x, 1e-5);
			ENGINE_CHECK_NEAR(mesh->world->matrix[14], expected.position.z, 1e-5);
			if (alpha > 0.05 && alpha < 0.95) {
				if (found == was.end()) ++snapped;
				else if (expected.position.x != ticked.position.x || expected.position.z != ticked.position.z) ++between;
			}
		}
	}
	ENGINE_CHECK(between > 500);
	ENGINE_CHECK(snapped > 0); // Agents spawned in the tick before the frame.
	ENGINE_CHECK(now.size() > 5);
	ENGINE_CHECK(problems.empty());
}

ENGINE_TEST(an_emitter_on_a_moving_entity_is_drawn_where_the_entity_is_drawn)
{
	// A local-space effect whose particles stay at its emitter: they are drawn wherever the emitter is drawn.
	// Its own folder, so two runs at once (two build folders) never share it.
	const auto folder = fs::temp_directory_path() / ("engine-interpolation-emitter-" + std::to_string(std::random_device{}()));
	fs::remove_all(folder);
	fs::create_directories(folder / "Assets" / "effects");
	std::ofstream(folder / "Assets" / "effects" / "carried.effect", std::ios::binary)
		<< "ENGINE_EFFECT 1\nduration 1\nrate 30\nlifetime 0.5 0.5\nspeed 0 0\nacceleration 0 0 0\nworld_space 0\n";
	GameContent content;
	ENGINE_REQUIRE(content.open(folder / "Assets"));
	Arena arena;
	{
		Edits e;
		ENGINE_REQUIRE(static_cast<bool>(e.bus.execute(e.context, 0, commands::Command(commands::ReplaceScene{arena.snapshot}))));
		ParticleEmitterComponent emitter;
		emitter.effect = AssetRef{0x51ce5eed51ce5eedull, "effects/carried.effect"};
		ENGINE_REQUIRE(static_cast<bool>(e.bus.execute(e.context, e.bus.revision(), commands::Command(commands::SetParticleEmitter{arena.box, emitter}))));
		arena.snapshot = e.scene.snapshot();
	}
	auto run = start(arena, content);
	std::vector<std::string> problems;
	int checked = 0, apart = 0;
	for (int f = 0; f < 120; ++f) {
		run->update(frame_144);
		(void)draw(*run, problems);
		const auto entities = run->scene().snapshot().entities;
		const auto inputs = run->frame_view().emitter_inputs(entities, [](EntityId) { return true; }, [&](const std::string& text) { problems.push_back(text); });
		ENGINE_REQUIRE(inputs.size() == 1);
		const Vec3 at = drawn(*run, arena.box);
		ENGINE_CHECK_NEAR(inputs[0].world[13], at.y, 1e-12);
		// The tick's view keeps the scene transform, for the tick side.
		const auto tick = run->view().emitter_inputs(entities, [](EntityId) { return true; }, [](const std::string&) {});
		ENGINE_REQUIRE(tick.size() == 1);
		ENGINE_CHECK_EQ(tick[0].world[13], run->scene().world_transform(arena.box)->matrix[13]);
		if (std::abs(tick[0].world[13] - at.y) > 1e-4) ++apart;
		for (const auto& batch : particle_parts(run->particles(), content, [&](const std::string& text) { problems.push_back(text); }))
			for (const auto& p : batch.particles) {
				ENGINE_CHECK_NEAR(p.position[1], at.y, 1e-4);
				++checked;
			}
	}
	ENGINE_CHECK(checked > 100);
	ENGINE_CHECK(apart > 50); // Falling: the frame's box is above where the tick left it.
	ENGINE_CHECK(problems.empty());
	run.reset();
	fs::remove_all(folder);
}

ENGINE_TEST(drawing_poses_ragdolls_the_horde_and_emitters_changes_nothing_the_run_does)
{
	GameContent content;
	ENGINE_REQUIRE(content.open(sample / "Assets"));
	// The sample (walking enemies, one of them felled as a ragdoll) and the horde arena: one run drawn at 144 Hz with
	// everything between the ticks, one ticked whole and never drawn.
	for (const char* scene : {"physics_shooter.scene", "horde_arena.scene"}) {
		const bool horde = std::string(scene) == "horde_arena.scene";
		auto drawn_run = start_sample(scene, content), plain = start_sample(scene, content);
		gameplay::InputFrame input;
		input.held[std::size_t(gameplay::Action::MoveForward)] = true;
		input.held[std::size_t(gameplay::Action::Fire)] = true;
		std::vector<std::string> problems;
		std::size_t ragdolls = 0;
		for (int f = 0; f < 1500; ++f) {
			drawn_run->set_input(input);
			const auto before = drawn_run->ticks();
			drawn_run->update(frame_144);
			(void)draw(*drawn_run, problems);
			for (auto t = before; t < drawn_run->ticks(); ++t) {
				plain->set_input(input);
				plain->update(PlaySession::fixed_step);
			}
			ENGINE_REQUIRE(drawn_run->ticks() == plain->ticks());
			ENGINE_REQUIRE(drawn_run->scene().snapshot() == plain->scene().snapshot());
			if (!horde && drawn_run->ticks() == 120 && before != 120) {
				// Felled between the same two ticks in both.
				for (auto* run : {drawn_run.get(), plain.get()}) ENGINE_REQUIRE(static_cast<bool>(run->start_ragdoll(named(run->scene(), "Enemy 2"))));
			}
			ENGINE_REQUIRE(drawn_run->ragdolled_entities() == plain->ragdolled_entities());
			ragdolls = std::max(ragdolls, drawn_run->ragdolled_entities().size());
			for (const auto id : drawn_run->ragdolled_entities()) ENGINE_REQUIRE(*drawn_run->ragdoll_pose(id) == *plain->ragdoll_pose(id));
			if (const auto *a = drawn_run->game()->horde(), *b = plain->game()->horde(); a || b) {
				ENGINE_REQUIRE(a && b && a->ids() == b->ids());
				for (std::size_t i = 0; i < a->size(); ++i)
					ENGINE_REQUIRE(a->positions()[i].x == b->positions()[i].x && a->positions()[i].z == b->positions()[i].z && a->clip_times()[i] == b->clip_times()[i]);
			}
			ENGINE_REQUIRE(drawn_run->game()->counters().footsteps == plain->game()->counters().footsteps);
		}
		ENGINE_CHECK(drawn_run->ticks() > 600);
		ENGINE_CHECK(drawn_run->game()->counters().muzzle_flashes > 0);
		if (horde) ENGINE_CHECK(drawn_run->game()->horde()->size() > 5);
		else ENGINE_CHECK(ragdolls > 0);
		ENGINE_CHECK(drawn_run->issues() == plain->issues());
		ENGINE_CHECK(problems.empty());
	}
}

ENGINE_TEST(an_item_attached_to_a_joint_follows_the_drawn_parent_and_joint)
{
	// A box held on the joint of a walking enemy that turns most at rest: drawn at the parent's drawn place times the
	// joint as drawn times the box's own transform, not off by where the tick left the parent.
	GameContent content;
	ENGINE_REQUIRE(content.open(sample / "Assets"));
	Edits e;
	ENGINE_REQUIRE(static_cast<bool>(e.bus.execute(e.context, 0, commands::Command(commands::ReplaceScene{read_sample("physics_shooter.scene")}))));
	const EntityId enemy = named(e.scene, "Enemy 2");
	const auto record = e.scene.inspect(enemy);
	ENGINE_REQUIRE(record && record->components.mesh);
	const auto model = content.model(record->components.mesh->mesh_asset);
	ENGINE_REQUIRE(model && !model->skin.empty());
	std::string bone;
	{
		animation::AnimationSystem none;
		const SceneView rest(e.scene, content, none);
		double most = -1;
		for (const auto& joint : model->skin.joints) {
			const auto m = rest.joint_model(enemy, joint.name);
			ENGINE_REQUIRE(m.has_value());
			double turn = 0;
			constexpr std::size_t turned[] = {1, 2, 4, 6, 8, 9};
			for (const auto k : turned) turn += double(std::abs((*m)[k]));
			if (turn > most) { most = turn; bone = joint.name; }
		}
	}
	ENGINE_REQUIRE(!bone.empty());
	Components held;
	held.mesh = MeshComponent{};
	const EntityId item = e.add("Held", at(0.1, 0.2, 0.3), held, enemy);
	ENGINE_REQUIRE(static_cast<bool>(e.bus.execute(e.context, e.bus.revision(), commands::Command(commands::SetAttachToBone{item, AttachToBoneComponent{bone}}))));
	auto started = PlaySession::start(e.scene.snapshot(), content);
	ENGINE_REQUIRE(static_cast<bool>(started));
	auto run = std::move(started.value());
	ENGINE_REQUIRE(run->game() != nullptr);
	run->game()->start();
	const auto product = [](const std::array<double, 16>& a, const std::array<double, 16>& b) {
		std::array<double, 16> out{};
		for (int c = 0; c < 4; ++c)
			for (int r = 0; r < 4; ++r)
				for (int k = 0; k < 4; ++k) out[std::size_t(4 * c + r)] += a[std::size_t(4 * k + r)] * b[std::size_t(4 * c + k)];
		return out;
	};
	std::vector<std::string> problems;
	int checked = 0, apart = 0;
	for (int f = 0; f < 288; ++f) {
		run->update(frame_144);
		const auto parts = draw(*run, problems);
		if (run->ticks() < 2) continue;
		const auto shown = run->frame_view();
		const auto parent = run->drawn_world(enemy) ? run->drawn_world(enemy) : run->scene().world_transform(enemy);
		const auto joint = shown.joint_model(enemy, bone);
		ENGINE_REQUIRE(parent.has_value() && joint.has_value());
		std::array<double, 16> j{}, local{};
		for (std::size_t k = 0; k < 16; ++k) j[k] = double((*joint)[k]);
		local = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.1, 0.2, 0.3, 1};
		const auto expected = product(product(parent->matrix, j), local);
		const auto* mesh = binding_of(parts, item);
		ENGINE_REQUIRE(mesh != nullptr && mesh->world.has_value());
		for (std::size_t k = 0; k < 16; ++k) ENGINE_CHECK_NEAR(mesh->world->matrix[k], expected[k], 1e-5);
		// The frame view's own answer agrees, and emitters and lights placed through it with it.
		const auto through_view = shown.drawn_world(item);
		ENGINE_REQUIRE(through_view.has_value());
		for (std::size_t k = 0; k < 16; ++k) ENGINE_CHECK_NEAR(through_view->matrix[k], expected[k], 1e-5);
		++checked;
		const auto tick_parent = run->scene().world_transform(enemy);
		ENGINE_REQUIRE(tick_parent.has_value());
		if (std::abs(tick_parent->matrix[12] - parent->matrix[12]) + std::abs(tick_parent->matrix[14] - parent->matrix[14]) > 1e-4) ++apart;
	}
	ENGINE_CHECK(checked > 200);
	ENGINE_CHECK(apart > 50); // The enemy walked: its drawn place was not where the tick left it.
	ENGINE_CHECK(run->issues().empty());
	ENGINE_CHECK(problems.empty());
}
