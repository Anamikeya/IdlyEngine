// Hordes (Milestone 9, slice 3): agents go round walls to a target, spread apart, spawn at a rate up to a limit, attack
// what they reach, flinch and die, and do the same again from the same seed. 1,000 of them step in well under a
// millisecond on a PC.
#include "engine/test/test.h"

#include <engine/horde/horde.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace engine::horde;

namespace {

constexpr float step = 1.0f / 30;

// A 30 x 30 m level with a wall across the middle, open only at its west end.
HordeWorld walled(std::uint32_t seed = 1)
{
	Settings s;
	s.seed = seed;
	HordeWorld w(s);
	w.set_level({{-15, -15}, {15, 15}}, {{{-11, -0.5f}, {15, 0.5f}}});
	return w;
}

float min_spacing(const HordeWorld &w)
{
	float best = 1e9f;
	const auto &p = w.positions();
	for (std::size_t i = 0; i < p.size(); ++i) {
		for (std::size_t j = i + 1; j < p.size(); ++j) {
			best = std::min(best, length(p[i] - p[j]));
		}
	}
	return best;
}

} // namespace

ENGINE_TEST(agents_go_round_a_wall_to_their_target)
{
	auto w = walled();
	w.set_targets({{1, {5, 10}, 0.4f, true}});
	AgentKind kind;
	kind.speed_min = kind.speed_max = 2.0f;
	const auto id = w.spawn(kind, {5, -10});
	ENGINE_REQUIRE(id.has_value());
	// Straight north is through the wall; the flow field goes round its open end.
	const auto start = w.distance_to_target({5, -10});
	ENGINE_REQUIRE(start.has_value());
	ENGINE_CHECK(*start > 30); // Far longer than the 20 m straight line.
	bool attacked = false;
	float westmost = 1e9f;
	for (int i = 0; i < 30 * 40 && !attacked; ++i) {
		w.step(step);
		westmost = std::min(westmost, w.positions()[0].x);
		ENGINE_CHECK(!w.blocked(w.positions()[0]));
		for (const auto &e : w.take_events()) {
			attacked |= e.kind == EventKind::Attacked && e.target == 1;
		}
	}
	ENGINE_CHECK(attacked);
	ENGINE_CHECK(westmost < -11); // It went round the end of the wall.
	ENGINE_CHECK(w.clips()[0] == Clip::Attack);
}

ENGINE_TEST(a_crowd_spreads_instead_of_stacking)
{
	HordeWorld w;
	w.set_level({{-20, -20}, {20, 20}}, {});
	w.set_targets({{1, {0, 15}, 0.4f, true}});
	AgentKind kind;
	for (int i = 0; i < 60; ++i) {
		ENGINE_REQUIRE(w.spawn(kind, {0, -10}).has_value()); // All on one spot.
	}
	ENGINE_CHECK(min_spacing(w) < 0.01f);
	for (int i = 0; i < 60; ++i) {
		w.step(step);
	}
	ENGINE_CHECK(min_spacing(w) > 0.25f);
}

ENGINE_TEST(spawners_keep_to_their_rate_their_limit_and_their_total)
{
	HordeWorld w;
	w.set_level({{-20, -20}, {20, 20}}, {});
	w.set_targets({{1, {0, 0}, 0.4f, true}});
	Spawner s;
	s.points = {{-15, -15}, {15, 15}};
	s.rate = 10;
	s.max_alive = 12;
	s.total = 30;
	w.add_spawner(s);
	for (int i = 0; i < 30; ++i) {
		w.step(step); // One second: about ten.
	}
	ENGINE_CHECK(w.size() >= 9 && w.size() <= 11);
	for (int i = 0; i < 60; ++i) {
		w.step(step);
	}
	ENGINE_CHECK_EQ(w.size(), std::size_t(12)); // The limit alive.
	// Kill them as they come: the total is the most there ever are.
	std::size_t spawned = 0;
	for (int round = 0; round < 40; ++round) {
		for (const auto &e : w.take_events()) {
			spawned += e.kind == EventKind::Spawned;
		}
		w.kill_all();
		for (int i = 0; i < 70; ++i) {
			w.step(step);
		}
	}
	for (const auto &e : w.take_events()) {
		spawned += e.kind == EventKind::Spawned;
	}
	ENGINE_CHECK_EQ(spawned, std::size_t(30));
	ENGINE_CHECK_EQ(w.stats().spawned, 30u);
}

ENGINE_TEST(hits_make_agents_flinch_and_enough_kill_them)
{
	HordeWorld w;
	w.set_level({{-20, -20}, {20, 20}}, {});
	w.set_targets({{1, {0, 10}, 0.4f, true}});
	AgentKind kind;
	kind.health = 50;
	const auto id = *w.spawn(kind, {0, 0});
	ENGINE_CHECK(!w.damage(id, 20));
	ENGINE_CHECK(w.states()[0] == State::Hit && w.clips()[0] == Clip::Hit);
	for (int i = 0; i < 20; ++i) {
		w.step(step);
	}
	ENGINE_CHECK(w.states()[0] == State::Chase);
	ENGINE_CHECK(w.damage(id, 40));
	ENGINE_CHECK(w.states()[0] == State::Dying && w.clips()[0] == Clip::Die);
	ENGINE_CHECK(!w.damage(id, 40)); // The dead take nothing more.
	ENGINE_CHECK_EQ(w.alive(), std::size_t(0));
	ENGINE_CHECK_EQ(w.size(), std::size_t(1)); // Still there, playing its death...
	for (int i = 0; i < 70; ++i) {
		w.step(step);
	}
	ENGINE_CHECK_EQ(w.size(), std::size_t(0)); // ...then gone.
	bool died = false, removed = false;
	for (const auto &e : w.take_events()) {
		died |= e.kind == EventKind::Died && e.agent == id;
		removed |= e.kind == EventKind::Removed && e.agent == id;
	}
	ENGINE_CHECK(died && removed);
}

ENGINE_TEST(attacks_come_at_their_interval_and_downed_targets_are_left)
{
	HordeWorld w;
	w.set_level({{-20, -20}, {20, 20}}, {});
	w.set_targets({{7, {0, 1}, 0.4f, true}});
	AgentKind kind;
	kind.attack_interval = 1.0f;
	kind.attack_damage = 12;
	w.spawn(kind, {0, 0});
	int attacks = 0;
	for (int i = 0; i < 30 * 5; ++i) {
		w.step(step);
		for (const auto &e : w.take_events()) {
			if (e.kind == EventKind::Attacked) {
				++attacks;
				ENGINE_CHECK(e.target == 7 && e.amount == 12);
			}
		}
	}
	ENGINE_CHECK(attacks >= 4 && attacks <= 6);
	w.set_targets({{7, {0, 1}, 0.4f, false}}); // Down.
	attacks = 0;
	for (int i = 0; i < 30 * 3; ++i) {
		w.step(step);
		for (const auto &e : w.take_events()) attacks += e.kind == EventKind::Attacked;
	}
	ENGINE_CHECK_EQ(attacks, 0);
}

ENGINE_TEST(the_same_seed_and_calls_give_the_same_horde)
{
	const auto run = [](std::uint32_t seed) {
		auto w = walled(seed);
		w.set_targets({{1, {0, 12}, 0.4f, true}, {2, {-8, 12}, 0.4f, true}});
		Spawner s;
		s.area = {{-14, -14}, {14, -6}};
		s.kind.runner_chance = 0.3f;
		s.kind.variations = 4;
		s.rate = 20;
		s.max_alive = 80;
		w.add_spawner(s);
		for (int i = 0; i < 300; ++i) {
			w.step(step);
			if (i % 50 == 0 && w.size()) w.damage(w.ids()[0], 25, {0.3f, 0});
		}
		return w;
	};
	const auto a = run(42), b = run(42), c = run(43);
	ENGINE_REQUIRE(a.size() == b.size() && a.size() > 50);
	bool same = true;
	for (std::size_t i = 0; i < a.size(); ++i) {
		same &= a.ids()[i] == b.ids()[i] && a.positions()[i].x == b.positions()[i].x && a.positions()[i].z == b.positions()[i].z &&
				a.clips()[i] == b.clips()[i] && a.variations()[i] == b.variations()[i];
	}
	ENGINE_CHECK(same);
	bool different = a.size() != c.size();
	for (std::size_t i = 0; !different && i < a.size(); ++i) different = a.positions()[i].x != c.positions()[i].x;
	ENGINE_CHECK(different);
	// Variations and runners come out of the spawner's ranges.
	const auto &v = a.variations();
	ENGINE_CHECK(*std::max_element(v.begin(), v.end()) <= 3 && *std::max_element(v.begin(), v.end()) > 0);
}

ENGINE_TEST(a_ray_finds_the_first_agent_on_it)
{
	HordeWorld w;
	w.set_level({{-20, -20}, {20, 20}}, {});
	AgentKind kind;
	const auto near = *w.spawn(kind, {0, -5});
	const auto far = *w.spawn(kind, {0, -9});
	(void)far;
	const auto hit = w.raycast({0, 0}, {0, -1}, 20);
	ENGINE_REQUIRE(hit.has_value());
	ENGINE_CHECK(hit->first == near && std::fabs(hit->second - (5 - kind.radius * w.scales()[0])) < 0.05f);
	ENGINE_CHECK(!w.raycast({0, 0}, {1, 0}, 20).has_value());
	ENGINE_CHECK(!w.raycast({0, 0}, {0, -1}, 3).has_value()); // Out of range.
	ENGINE_CHECK(w.nearest({0, -8}, 5) == far);
}

ENGINE_TEST(a_thousand_agents_step_quickly)
{
	Settings s;
	s.max_agents = 2000;
	HordeWorld w(s);
	w.set_level({{-30, -30}, {30, 30}}, {{{-10, -2}, {10, 2}}, {{-25, 10}, {-15, 12}}, {{15, 10}, {25, 12}}});
	w.set_targets({{1, {0, 20}, 0.4f, true}, {2, {-6, 22}, 0.4f, true}, {3, {6, 22}, 0.4f, true}, {4, {0, 25}, 0.4f, true}});
	AgentKind kind;
	kind.runner_chance = 0.2f;
	for (int i = 0; i < 1000; ++i) {
		w.spawn(kind, {-28 + 56 * float(i % 40) / 39, -28 + 20 * float(i / 40) / 24});
	}
	ENGINE_REQUIRE(w.size() == 1000);
	for (int i = 0; i < 30; ++i) w.step(step); // Warm up.
	double total = 0, worst = 0;
	const int frames = 120;
	for (int i = 0; i < frames; ++i) {
		w.step(step);
		total += w.stats().step_ms;
		worst = std::max(worst, w.stats().step_ms);
	}
	const double mean = total / frames;
	std::printf("1000 agents: %.3f ms a step on average, %.3f ms at worst; flow field %.3f ms\n", mean, worst, w.stats().flow_ms);
#ifdef NDEBUG
	ENGINE_CHECK(mean < 1.0);
#endif
}

// Milestone 12, fix F3: the look an agent is drawn with (its spawner's index, as the game gives it) was 8 bits, so
// spawner 256 drew and scored as spawner 0. Kept whole now, through removals that move agents in the arrays.
ENGINE_TEST(an_agent_keeps_a_look_past_255)
{
	HordeWorld w;
	w.set_level({{-20, -20}, {20, 20}}, {});
	std::vector<std::uint32_t> ids;
	for (const std::uint32_t look : {0u, 255u, 256u, 70000u}) {
		AgentKind kind;
		kind.look = look;
		const auto id = w.spawn(kind, {float(ids.size()), 0});
		ENGINE_REQUIRE(id.has_value());
		ids.push_back(*id);
	}
	ENGINE_CHECK((w.looks() == std::vector<std::uint32_t>{0, 255, 256, 70000}));
	// The first dies and is removed: the last takes its place, look and all.
	ENGINE_CHECK(w.damage(ids[0], 1e9f));
	for (int i = 0; i < 30 * 5; ++i) w.step(step);
	ENGINE_REQUIRE(w.size() == 3);
	for (std::size_t i = 0; i < w.size(); ++i) {
		const std::uint32_t expected = w.ids()[i] == ids[1] ? 255u : w.ids()[i] == ids[2] ? 256u : 70000u;
		ENGINE_CHECK_EQ(w.looks()[i], expected);
	}
}

// Milestone 12, fix F4: the level's walls are laid on the grid one run of cells per wall instead of every wall tried
// at every cell (8.3 s to load a level made 4 km wide by one stray box). The cells blocked are exactly the same.
ENGINE_TEST(walls_block_the_same_cells_as_testing_every_cell_against_every_wall)
{
	std::uint32_t seed = 12345;
	const auto random = [&](float low, float high) {
		seed ^= seed << 13;
		seed ^= seed >> 17;
		seed ^= seed << 5;
		return low + (high - low) * float(seed >> 8) / float(1u << 24);
	};
	const Box bounds{{-20.3f, -13.7f}, {17.1f, 21.9f}};
	std::vector<Box> walls;
	for (int i = 0; i < 200; ++i) {
		const float x = random(-30, 30), z = random(-30, 30); // Some outside the level, some across its edge.
		walls.push_back({{x, z}, {x + random(0, 6), z + random(0, 6)}});
	}
	walls.push_back({{-1, -1}, {-1, -1}});                     // A point: the margin still blocks round it.
	walls.push_back({{5, 5}, {4, 4}});                         // Upside down: blocks nothing.
	walls.push_back({{-100, -0.1f}, {100, 0.1f}});             // Wider than the level.
	walls.push_back({{std::nanf(""), 0}, {std::nanf(""), 1}}); // Not a number: blocks nothing.
	HordeWorld w;
	w.set_level(bounds, walls);
	const float cell = Settings{}.cell, margin = 0.3f;
	const int columns = int(std::ceil((bounds.max.x - bounds.min.x) / cell)), rows = int(std::ceil((bounds.max.z - bounds.min.z) / cell));
	int blocked = 0, wrong = 0;
	for (int r = 0; r < rows; ++r) {
		for (int c = 0; c < columns; ++c) {
			const Vec2 centre{bounds.min.x + (float(c) + 0.5f) * cell, bounds.min.z + (float(r) + 0.5f) * cell};
			if (centre.x >= bounds.max.x || centre.z >= bounds.max.z) {
				continue; // The last column and row reach past the bounds, where blocked() says yes to everything.
			}
			bool expected = false;
			for (const auto &wall : walls) {
				if (centre.x > wall.min.x - margin && centre.x < wall.max.x + margin && centre.z > wall.min.z - margin && centre.z < wall.max.z + margin) {
					expected = true;
					break;
				}
			}
			blocked += expected ? 1 : 0;
			wrong += w.blocked(centre) != expected ? 1 : 0;
		}
	}
	ENGINE_CHECK_EQ(wrong, 0);
	ENGINE_CHECK(blocked > 500 && blocked < columns * rows);
}
