// Dead Signal's rules (Milestone 8, slice 4), headless: movement and walls, shooting, waves, downs and revives, the end
// of a run, the game state on the wire, the arena read from a scene, and that equal inputs give equal games.

#include "arena_from_scene.h"
#include "dead_signal_sim.h"

#include "engine/test/test.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace dead_signal;
using engine::net::InputCommand;

namespace {

Arena test_arena()
{
	Arena a;
	a.half_extent = 20;
	a.walls.push_back({{-1, -6}, {1, -4}}); // A pillar north of the middle.
	a.survivor_starts = {{0, 0}, {2, 0}, {-2, 0}, {0, 2}};
	a.zombie_spawns = {{0, -18}, {18, 0}, {-18, 0}, {0, 18}};
	return a;
}

using Inputs = std::vector<std::pair<std::uint8_t, InputCommand>>;
constexpr std::uint8_t ana = 0, ben = 1;

InputCommand move(float x, float y)
{
	InputCommand in;
	in.move_x = x;
	in.move_y = y;
	return in;
}

InputCommand aim(float x, float y)
{
	InputCommand in;
	in.aim_x = x;
	in.aim_y = y;
	return in;
}

void run(Simulation &sim, int ticks, const Inputs &inputs = {})
{
	for (int i = 0; i < ticks; ++i) {
		sim.tick(inputs);
	}
}

} // namespace

ENGINE_TEST(dead_signal_survivors_move_slide_along_walls_and_stay_inside)
{
	Simulation sim(test_arena());
	sim.add_player(0);
	ENGINE_CHECK_NEAR(sim.survivor(0)->position.x, 0.0f, 1e-6f);
	// One second north at full stick: 4.5 m, but the pillar at z -4 stops it.
	run(sim, 30, {{ana, move(0, -1)}});
	ENGINE_CHECK_NEAR(sim.survivor(0)->position.z, -4.0f + 0.4f, 1e-3f);
	ENGINE_CHECK(sim.survivor(0)->clip == Clip::Run);
	// Pushing north-east slides along the pillar's face.
	const float x0 = sim.survivor(0)->position.x;
	run(sim, 10, {{ana, move(0.7f, -0.7f)}});
	ENGINE_CHECK(sim.survivor(0)->position.x > x0 + 0.5f);
	// Far east for a long time: kept inside the arena.
	run(sim, 300, {{ana, move(1, 0)}});
	ENGINE_CHECK_NEAR(sim.survivor(0)->position.x, 20.0f - 0.4f, 1e-3f);
	// Standing still: idle.
	run(sim, 2);
	ENGINE_CHECK(sim.survivor(0)->clip == Clip::Idle);
}

ENGINE_TEST(dead_signal_rays_stop_at_walls)
{
	const Arena a = test_arena();
	ENGINE_CHECK_NEAR(ray_to_wall(a, {0, 0}, {0, -1}, 30), 4.0f, 1e-4f);
	ENGINE_CHECK_NEAR(ray_to_wall(a, {0, 0}, {1, 0}, 30), 30.0f, 1e-4f);
	ENGINE_CHECK_NEAR(ray_to_wall(a, {3, -5}, {-1, 0}, 30), 2.0f, 1e-4f);
}

ENGINE_TEST(dead_signal_a_shot_kills_a_zombie_and_counts)
{
	Simulation sim(test_arena());
	sim.add_player(0);
	Zombie &z = sim.spawn_zombie({6, 0});
	const std::uint32_t id = z.id;
	// The aim stick pushed east past the fire threshold fires; two hits of 34 kill a 58-health zombie.
	run(sim, 1, {{ana, aim(1, 0)}});
	ENGINE_CHECK(sim.survivor(0)->clip == Clip::Shoot);
	ENGINE_CHECK_NEAR(sim.survivor(0)->yaw, -1.5707964f, 1e-4f); // Facing +x.
	const auto snap = sim.snapshot();
	const auto state = read_game_state(snap.game);
	ENGINE_REQUIRE(state.has_value());
	ENGINE_REQUIRE(state->shots.size() == 1);
	ENGINE_CHECK(state->shots[0].hit_zombie);
	ENGINE_CHECK_NEAR(state->shots[0].to.x, 6.0f - 0.5f, 0.05f);
	run(sim, 10, {{ana, aim(1, 0)}});
	ENGINE_CHECK_EQ(sim.survivor(0)->kills, 1u);
	ENGINE_CHECK_EQ(sim.state().kills, 1u);
	// It falls, then is gone.
	ENGINE_CHECK(!sim.zombies().empty() && sim.zombies()[0].clip == Clip::ZombieDeath);
	run(sim, 60);
	ENGINE_CHECK(std::none_of(sim.zombies().begin(), sim.zombies().end(), [&](const Zombie &x) { return x.id == id; }));
	// A shot into the pillar stops there and hits nothing behind it.
	Simulation walled(test_arena());
	walled.add_player(0);
	walled.spawn_zombie({0, -8});
	run(walled, 15, {{ana, aim(0, -1)}});
	ENGINE_CHECK_EQ(walled.survivor(0)->kills, 0u);
}

ENGINE_TEST(dead_signal_waves_come_and_clear)
{
	Simulation sim(test_arena());
	sim.add_player(0);
	ENGINE_CHECK(sim.phase() == Phase::Lobby);
	run(sim, 60);
	ENGINE_CHECK(sim.zombies().empty()); // Nothing attacks in the lobby.
	sim.start();
	ENGINE_CHECK(sim.phase() == Phase::Intermission);
	run(sim, 3 * 30 + 1);
	ENGINE_CHECK(sim.phase() == Phase::Wave);
	ENGINE_CHECK_EQ(sim.state().wave, std::uint16_t{1});
	ENGINE_CHECK_EQ(sim.state().zombies_left, std::uint16_t{5});
	run(sim, 10 * 30);
	ENGINE_CHECK_EQ(sim.zombies().size() + 0, std::size_t{5}); // All five came, one at a time.
	// Clear the wave by hand: the next intermission follows.
	for (auto &z : sim.zombies_mut()) {
		z.health = 0;
		z.dying = 0.01f;
	}
	run(sim, 3);
	ENGINE_CHECK(sim.phase() == Phase::Intermission);
	run(sim, 5 * 30 + 1);
	ENGINE_CHECK_EQ(sim.state().wave, std::uint16_t{2});
	ENGINE_CHECK_EQ(sim.state().zombies_left, std::uint16_t{8});
}

ENGINE_TEST(dead_signal_downs_revives_and_the_end_of_a_run)
{
	Simulation sim(test_arena());
	sim.add_player(0);
	sim.add_player(1);
	sim.start();
	run(sim, 3 * 30 + 1);
	// A zombie next to Ana knocks her down in nine hits.
	sim.zombies_mut().clear();
	Survivor *ana_survivor = sim.survivor_mut(0);
	Zombie &z = sim.spawn_zombie(ana_survivor->position + Vec2{-0.8f, 0});
	z.health = z.max_health = 10000;
	// Ben (east of Ana) walks further east, so the zombie picks Ana, and stays clear of reviving.
	run(sim, 20, {{ben, move(1, 0)}});
	run(sim, 400);
	ENGINE_CHECK(sim.survivor(0)->down);
	ENGINE_CHECK_EQ(sim.survivor(0)->downs, 1u);
	ENGINE_CHECK(sim.survivor(0)->clip == Clip::Down);
	// Zombies leave the downed: it goes for Ben now. Take it away and let Ben come back.
	sim.zombies_mut().clear();
	sim.spawn_zombie({15, 15}).speed = 0; // Keeps the wave going.
	const Vec2 ana_at = sim.survivor(0)->position;
	for (int i = 0; i < 300 && distance(sim.survivor(1)->position, ana_at) > 1.0f; ++i) {
		const Vec2 to = ana_at - sim.survivor(1)->position;
		const float l = length(to);
		sim.tick(Inputs{{ben, move(to.x / l, to.z / l)}});
	}
	ENGINE_REQUIRE(distance(sim.survivor(1)->position, ana_at) <= 1.6f);
	run(sim, 45);
	ENGINE_CHECK(sim.survivor(0)->down); // Half way.
	const auto state = read_game_state(sim.snapshot().game);
	ENGINE_CHECK(state->players.at(0).revive_percent >= 40);
	ENGINE_CHECK(sim.survivor(1)->clip == Clip::Revive);
	run(sim, 50);
	ENGINE_CHECK(!sim.survivor(0)->down);
	ENGINE_CHECK_NEAR(sim.survivor(0)->health, 40.0f, 1e-3f);
	ENGINE_CHECK_EQ(sim.survivor(1)->revives, 1u);

	// Alone, a down ends the run.
	Simulation solo(test_arena());
	solo.add_player(0);
	solo.start();
	run(solo, 3 * 30 + 1);
	solo.zombies_mut().clear();
	solo.survivor_mut(0)->health = 5;
	solo.spawn_zombie(solo.survivor(0)->position + Vec2{0.8f, 0});
	run(solo, 60);
	ENGINE_CHECK(solo.phase() == Phase::Over);
	ENGINE_CHECK_EQ(solo.state().best_wave, std::uint16_t{1});
	// Nothing moves once it is over; then back to the lobby.
	const Vec2 at = solo.survivor(0)->position;
	run(solo, 10, {{ana, move(1, 0)}});
	ENGINE_CHECK(solo.survivor(0)->position == at);
	solo.restart();
	ENGINE_CHECK(solo.phase() == Phase::Lobby);
	ENGINE_CHECK(solo.zombies().empty());
	ENGINE_CHECK(!solo.survivor(0)->down);
}

ENGINE_TEST(dead_signal_players_join_and_leave_a_run)
{
	Simulation sim(test_arena());
	sim.add_player(0);
	sim.start();
	run(sim, 100);
	sim.add_player(2);
	ENGINE_REQUIRE(sim.survivor(2) != nullptr);
	ENGINE_CHECK(distance(sim.survivor(0)->position, sim.survivor(2)->position) > 1.0f);
	ENGINE_CHECK_EQ(sim.state().players.size(), std::size_t{2});
	sim.remove_player(0);
	ENGINE_CHECK(sim.survivor(0) == nullptr);
	ENGINE_CHECK_EQ(sim.snapshot().entities.size() - sim.zombies().size(), std::size_t{1});
}

ENGINE_TEST(dead_signal_game_state_round_trip)
{
	GameState s;
	s.phase = Phase::Wave;
	s.wave = 7;
	s.timer = 1.5f;
	s.zombies_left = 23;
	s.kills = 101;
	s.tick = 9999;
	s.best_wave = 6;
	s.players = {{ana, 50, 2, 1, 0}, {3, 51, 0, 4, 66}};
	s.shots = {{9998, 3, {1, 2}, {3, 4}, true}};
	engine::net::ByteWriter w;
	write_game_state(w, s);
	const auto back = read_game_state(w.bytes());
	ENGINE_REQUIRE(back.has_value());
	ENGINE_CHECK(back->phase == Phase::Wave);
	ENGINE_CHECK_EQ(back->wave, std::uint16_t{7});
	ENGINE_CHECK_EQ(back->kills, 101u);
	ENGINE_CHECK(back->players == s.players);
	ENGINE_REQUIRE(back->shots.size() == 1);
	ENGINE_CHECK_EQ(back->shots[0].tick, 9998u);
	ENGINE_CHECK(back->shots[0].to == (Vec2{3, 4}));
	const auto bytes = w.bytes();
	for (std::size_t n = 0; n < bytes.size(); ++n) {
		ENGINE_CHECK(!read_game_state(bytes.first(n)).has_value());
	}
}

ENGINE_TEST(dead_signal_equal_inputs_give_equal_games)
{
	const auto play = [] {
		Simulation sim(test_arena(), {}, 42);
		sim.add_player(0);
		sim.add_player(1);
		sim.start();
		std::vector<engine::net::Snapshot> out;
		for (int t = 0; t < 30 * 40; ++t) {
			const float a = static_cast<float>(t) * 0.05f;
			InputCommand p0 = move(std::cos(a), std::sin(a));
			p0.aim_x = std::sin(a * 1.3f);
			p0.aim_y = std::cos(a * 1.3f);
			InputCommand p1 = aim(std::cos(a * 0.7f), -std::sin(a * 0.7f));
			sim.tick(Inputs{{ana, p0}, {ben, p1}});
			if (t % 30 == 0) {
				out.push_back(sim.snapshot());
			}
		}
		return out;
	};
	const auto a = play(), b = play();
	ENGINE_REQUIRE(a.size() == b.size());
	for (std::size_t i = 0; i < a.size(); ++i) {
		ENGINE_CHECK(a[i].entities == b[i].entities);
		ENGINE_CHECK(a[i].game == b[i].game);
	}
	// Something happened in those 40 seconds.
	const auto last = read_game_state(a.back().game);
	ENGINE_CHECK(last->wave >= 1);
	ENGINE_CHECK(last->kills >= 1);
}

ENGINE_TEST(dead_signal_prediction_matches_the_host_without_zombies)
{
	Simulation sim(test_arena());
	sim.add_player(0);
	Vec2 predicted = sim.survivor(0)->position;
	for (int t = 0; t < 120; ++t) {
		const float ft = static_cast<float>(t);
		const InputCommand in = move(std::cos(ft * 0.1f), -std::abs(std::sin(ft * 0.05f)));
		sim.tick(Inputs{{ana, in}});
		predicted = predict_step(sim.arena(), sim.tuning(), predicted, in);
		ENGINE_CHECK_NEAR(predicted.x, sim.survivor(0)->position.x, 1e-5f);
		ENGINE_CHECK_NEAR(predicted.z, sim.survivor(0)->position.z, 1e-5f);
	}
}

ENGINE_TEST(dead_signal_reads_its_arena_from_a_scene)
{
	engine::SceneSnapshot scene;
	const auto add = [&](std::string name, double x, double z, double sx, double sz) {
		engine::EntityRecord e;
		e.id = scene.next_id++;
		e.name = std::move(name);
		e.transform.position = {x, 0, z};
		e.transform.scale = {sx, 1, sz};
		scene.entities.push_back(e);
	};
	add("Floor", 0, 0, 36, 36);
	add("Wall North", 0, -18.5, 38, 1);
	add("Cover Car", 4, 2, 2, 4);
	add("Survivor Start 1", 1, 1, 1, 1);
	add("Zombie Spawn A", 0, -16, 1, 1);
	add("Zombie Spawn B", 16, 0, 1, 1);
	add("Lamp", 3, 3, 1, 1);
	std::vector<std::string> problems;
	const Arena a = arena_from_scene(scene, &problems);
	ENGINE_CHECK(problems.empty());
	ENGINE_CHECK_NEAR(a.half_extent, 18.0f, 1e-6f);
	ENGINE_REQUIRE(a.walls.size() == 2);
	ENGINE_CHECK_NEAR(a.walls[1].min.x, 3.0f, 1e-6f);
	ENGINE_CHECK_NEAR(a.walls[1].max.z, 4.0f, 1e-6f);
	ENGINE_CHECK_EQ(a.survivor_starts.size(), std::size_t{1});
	ENGINE_CHECK_EQ(a.zombie_spawns.size(), std::size_t{2});
	// A scene without the markers still gives an arena, and says what it lacks.
	problems.clear();
	(void)arena_from_scene(engine::SceneSnapshot{}, &problems);
	ENGINE_CHECK_EQ(problems.size(), std::size_t{3});
}

ENGINE_TEST(dead_signal_zombies_find_their_way_round_a_wall)
{
	Arena a = test_arena();
	a.walls = {{{-6, -3}, {6, -2.5f}}}; // A long wall straight between them.
	Simulation sim(a);
	sim.add_player(0);
	sim.start();
	run(sim, 3 * 30 + 1);
	sim.zombies_mut().clear();
	Zombie &z = sim.spawn_zombie({0, -8});
	z.health = z.max_health = 10000;
	z.speed = 1.5f;
	const std::uint32_t id = z.id;
	bool reached = false;
	for (int t = 0; t < 30 * 30 && !reached; ++t) {
		sim.tick({});
		for (const auto &zombie : sim.zombies()) {
			reached = reached || (zombie.id == id && distance(zombie.position, sim.survivor(0)->position) < 1.2f);
		}
	}
	ENGINE_CHECK(reached);
}
