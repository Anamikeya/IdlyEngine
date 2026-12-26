// Milestone 12, slice 6: engine::horde::HordeWorld by itself on a generated district (tools/district, --mode instances,
// cubes: its boxes are read from the scene), with the whole flow field and with tiles. Built by build_bench.cmd.
//   nav_bench <district.scene> [level|steps|scaling|arrive|seeds|pile|agree|wide|print]...
// AVOID=<seconds> in the environment: how far ahead agents look, else as the engine has it.
#include <engine/horde/horde.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <cstdlib>
#include <windows.h>

using namespace engine::horde;
using Clock = std::chrono::steady_clock;
static double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }
static std::uint32_t rng = 1, places = 31337; // places: the seed of where agents start.
static float rnd() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return float(rng >> 8) / float(1u << 24); }
static const Box bounds{{-161, -161}, {161, 161}};

// The pieces that reach into the height agents walk at, as turned rectangles, and as the boxes round them.
static Outlines outlines;
static std::vector<Box> boxes;
static void read(const char *path)
{
	std::ifstream in(path);
	std::string line;
	while (std::getline(in, line)) {
		if (line.rfind("I ", 0) != 0) continue;
		std::istringstream words(line.substr(2));
		double p[3], q[4], s[3];
		for (auto *a : {&p[0], &p[1], &p[2], &q[0], &q[1], &q[2], &q[3], &s[0], &s[1], &s[2]}) words >> *a;
		if (p[1] + s[1] / 2 <= 0.4 || p[1] - s[1] / 2 >= 2.0) continue;
		const double yaw = 2 * std::atan2(q[1], q[3]), c = std::cos(yaw), n = std::sin(yaw);
		Box box{{1e9f, 1e9f}, {-1e9f, -1e9f}};
		for (int k = 0; k < 4; ++k) {
			const double x = (k == 1 || k == 2 ? 0.5 : -0.5) * s[0], z = (k >= 2 ? 0.5 : -0.5) * s[2];
			const Vec2 at{float(p[0] + x * c + z * n), float(p[2] - x * n + z * c)};
			outlines.points.push_back(at);
			box.min = {std::min(box.min.x, at.x), std::min(box.min.z, at.z)};
			box.max = {std::max(box.max.x, at.x), std::max(box.max.z, at.z)};
		}
		outlines.ends.push_back(std::uint32_t(outlines.points.size()));
		boxes.push_back(box);
	}
}

enum class Mode { Full, Tiles, Avoiding };
static const char *name(Mode m) { return m == Mode::Full ? "whole field" : m == Mode::Tiles ? "tiles, push only" : "tiles, avoidance"; }
static HordeWorld world(Mode mode, std::uint32_t seed = 0x5eed)
{
	Settings s;
	s.seed = seed;
	s.tiles = mode == Mode::Full ? 0 : 16;
	s.avoidance = mode == Mode::Avoiding;
	if (const char *t = std::getenv("AVOID")) s.avoid_seconds = float(std::atof(t));
	HordeWorld w(s);
	if (mode == Mode::Full) w.set_level(bounds, boxes);
	else w.set_outlined_level(bounds, outlines);
	return w;
}
static AgentKind kind()
{
	AgentKind k;
	k.runner_chance = 0.1f;
	return k;
}
// On the clear lanes of the streets, no nearer to `from` than `least` and no further than `most`, by the streets.
static void place(HordeWorld &w, int agents, Vec2 from, float least, float most)
{
	rng = places;
	for (int made = 0; made < agents;) {
		const float across = -150.0f + float(int(rnd() * 7.0f)) * 50.0f + rnd() * 5.0f - 2.5f, along = rnd() * 300.0f - 150.0f;
		const Vec2 at = rnd() < 0.5f ? Vec2{across, along} : Vec2{along, across};
		const float way = std::abs(at.x - from.x) + std::abs(at.z - from.z);
		if (std::abs(at.x) > 152 || std::abs(at.z) > 152 || way < least || way > most) continue;
		made += w.spawn(kind(), at).has_value();
	}
}

struct Times {
	std::vector<double> step, navigation;
	void add(const HordeWorld &w) { step.push_back(w.stats().step_ms); navigation.push_back(w.stats().navigation_ms); }
	static double at(std::vector<double> v, double p) { std::sort(v.begin(), v.end()); return v[std::min(v.size() - 1, std::size_t(p * double(v.size())))]; }
	static double mean(const std::vector<double> &v) { double s = 0; for (double x : v) s += x; return s / double(v.size()); }
	void print() const { std::printf("step mean %.3f p99 %.3f worst %.3f ms, navigation mean %.3f worst %.3f ms", mean(step), at(step, 0.99), at(step, 1), mean(navigation), at(navigation, 1)); }
};

static void level()
{
	for (Mode m : {Mode::Full, Mode::Tiles}) {
		std::vector<double> took;
		std::size_t nodes = 0, tiles = 0;
		for (int i = 0; i < 9; ++i) {
			const auto t = Clock::now();
			auto w = world(m);
			took.push_back(ms_since(t));
			if (w.flow_tiles()) nodes = w.flow_tiles()->node_count(), tiles = w.flow_tiles()->tile_count();
		}
		std::printf("level of %zu walls, %s: %.1f ms (median of 9), %zu tiles, %zu nodes\n", boxes.size(), name(m), Times::at(took, 0.5), tiles, nodes);
	}
}

// Agents all over the district, 20 s; the target stands, or runs round a block at 8.5 m/s.
static void steps()
{
	for (bool runs : {false, true}) {
		for (Mode m : {Mode::Full, Mode::Tiles, Mode::Avoiding}) {
			auto w = world(m);
			w.set_targets({{1, {0, 50}, 0.45f, true}});
			place(w, 500, {0, 50}, 5, 1000);
			Times times;
			float along = 0;
			for (int i = 0; i < 1200; ++i) {
				if (runs) {
					along = std::fmod(along + 8.5f / 60, 200.0f);
					const float side = std::fmod(along, 50.0f);
					const Vec2 at = along < 50 ? Vec2{side, 50} : along < 100 ? Vec2{50, 50 - side} : along < 150 ? Vec2{50 - side, 0} : Vec2{0, side};
					w.set_targets({{1, at, 0.45f, true}});
				}
				w.step(1.0f / 60);
				(void)w.take_events();
				times.add(w);
			}
			std::printf("500 agents, target %s, %s: ", runs ? "running" : "standing", name(m));
			times.print();
			std::printf(", searches %u", w.stats().flow_rebuilds);
			if (w.flow_tiles()) std::printf(", fields made %llu kept %llu", (unsigned long long)w.flow_tiles()->counters().fields_made, (unsigned long long)w.flow_tiles()->counters().fields_kept);
			std::printf("\n");
		}
	}
}

// The cost of an agent when there are more of them, as densely: 125 in each of the first squares of 50 m, each a crossing
// and the halves of its streets, all alike.
static void scaling()
{
	for (Mode m : {Mode::Tiles, Mode::Avoiding}) {
		double first = 0;
		for (int n : {500, 1000, 2000, 4000}) {
			std::vector<double> best;
			for (int again = 0; again < 5; ++again) {
				auto w = world(m);
				w.set_targets({{1, {-150, -150}, 0.45f, true}});
				rng = 99;
				for (int made = 0; made < n;) {
					const int square = made / 125;
					const Vec2 middle{-100.0f + 50.0f * float(square % 6), -100.0f + 50.0f * float(square / 6)};
					const float across = rnd() * 5.0f - 2.5f, along = rnd() * 50.0f - 25.0f;
					made += w.spawn(kind(), middle + (rnd() < 0.5f ? Vec2{across, along} : Vec2{along, across})).has_value();
				}
				w.settle_navigation();
				Times times;
				for (int i = 0; i < 120; ++i) {
					w.step(1.0f / 60);
					(void)w.take_events();
					if (i >= 30) times.add(w);
				}
				best.push_back(Times::at(times.step, 0.5));
			}
			const double ms = Times::at(best, 0.5), each = ms * 1000 / n;
			if (n == 500) first = each;
			std::printf("%4d agents, %s: %.3f ms a step, %.3f us an agent (%+.0f %%)\n", n, name(m), ms, each, 100 * (each / first - 1));
		}
	}
}

// Agents that get to attack are killed, as a player would; when each came against when it could have at the soonest.
static void arrive(float least, float most, float seconds, bool kill, std::vector<Mode> modes = {Mode::Full, Mode::Tiles, Mode::Avoiding}, std::uint32_t seed = 0x5eed)
{
	for (Mode m : modes) {
		auto w = world(m, seed);
		const Vec2 target{0, 50};
		w.set_targets({{1, target, 0.45f, true}});
		place(w, 500, target, least, most);
		w.settle_navigation();
		const std::size_t n = w.size();
		const std::uint32_t first = w.ids().front();
		std::vector<float> came(n, -1), still(n, 0), longest(n, 0), near_at(n, -1);
		int unreachable = 0;
		float way_most = 0;
		for (const Vec2 p : w.positions()) {
			const auto d = w.distance_to_target(p);
			if (!d) ++unreachable;
			else way_most = std::max(way_most, *d);
		}
		Times times;
		int in_wall = 0;
		std::size_t queued_at_end = 0;
		const int ticks = int(seconds * 60);
		for (int i = 0; i < ticks; ++i) {
			w.step(1.0f / 60);
			times.add(w);
			for (const auto &e : w.take_events()) {
				if (e.kind != EventKind::Attacked) continue;
				if (came[e.agent - first] < 0) came[e.agent - first] = float(i) / 60;
				if (kill) w.damage(e.agent, 1e9f);
			}
			for (std::size_t k = 0; k < w.size(); ++k) {
				const std::uint32_t a = w.ids()[k] - first;
				const Vec2 p = w.positions()[k];
				in_wall += w.blocked(p) ? 1 : 0;
				const float gap = length(p - target);
				if (gap < 5 && near_at[a] < 0) near_at[a] = float(i) / 60;
				const bool stalled = w.states()[k] == State::Chase && w.speeds()[k] < 0.15f && gap > 5;
				still[a] = stalled ? still[a] + 1.0f / 60 : 0;
				longest[a] = std::max(longest[a], still[a]);
			}
		}
		std::vector<float> sorted;
		int never = 0, within = 0, near_within = 0, stalled = 0;
		for (std::size_t k = 0; k < n; ++k) {
			if (came[k] < 0) ++never;
			else sorted.push_back(came[k]);
			within += came[k] >= 0 && came[k] <= 60 ? 1 : 0;
			near_within += near_at[k] >= 0 && near_at[k] <= 60 ? 1 : 0;
			stalled += longest[k] > 10 ? 1 : 0;
		}
		for (std::size_t k = 0; k < w.size(); ++k) queued_at_end += w.states()[k] == State::Chase && w.speeds()[k] < 0.15f ? 1 : 0;
		std::sort(sorted.begin(), sorted.end());
		std::printf("500 agents %g to %g m off (ways to %.0f m, %d without one), %s, %s: attacked within 60 s %.1f %%, came within 5 m of it %.1f %%, never attacked %d in %g s, "
					"95 %% by %.1f s; stalled over 10 s %d (longest %.1f s); in a wall %d; standing at the end %zu; ",
			least, most, way_most, unreachable, kill ? "killed when they attack" : "the player stands and dies not", name(m), 100.0 * within / double(n), 100.0 * near_within / double(n), never, seconds,
			sorted.size() >= n * 95 / 100 ? sorted[n * 95 / 100 - 1] : -1.0f, stalled, *std::max_element(longest.begin(), longest.end()), in_wall, queued_at_end);
		times.print();
		std::printf("\n");
	}
}

// The tiles' distances against the whole field's, over the same walls.
static void agree()
{
	Settings s;
	HordeWorld full(s);
	full.set_outlined_level(bounds, outlines);
	s.tiles = 16;
	HordeWorld tiles(s);
	tiles.set_outlined_level(bounds, outlines);
	for (const Vec2 target : {Vec2{0, 50}, Vec2{149, 149}, Vec2{-100, 23}}) {
		full.set_targets({{1, target, 0.4f, true}});
		full.step(0.25f);
		tiles.set_targets({{1, target, 0.4f, true}});
		tiles.settle_navigation();
		int cells = 0, differ = 0;
		double longer = 0, most = 0, shortest = 0;
		for (float z = -160.75f; z < 161; z += 1.5f) {
			for (float x = -160.75f; x < 161; x += 1.5f) {
				const auto a = full.distance_to_target({x, z}), b = tiles.distance_to_target({x, z});
				if (a.has_value() != b.has_value()) ++differ;
				if (!a || !b || *a < 5) continue;
				++cells;
				longer += double(*b / *a - 1);
				most = std::max(most, double(*b / *a - 1));
				shortest = std::min(shortest, double(*b / *a - 1));
			}
		}
		std::printf("target (%g, %g): %d places, ways in tiles longer by %.2f %% on average, %.1f %% at most, %.2f %% at least; %d differ in whether there is a way\n", double(target.x), double(target.z),
			cells, 100 * longer / cells, 100 * most, 100 * shortest, differ);
	}
}

// The widest level a horde may have, 1,024 m square, open ground.
static void wide()
{
	Settings s;
	s.tiles = 16;
	s.avoidance = true;
	HordeWorld w(s);
	const auto t = Clock::now();
	w.set_outlined_level({{-512, -512}, {512, 512}}, {});
	const double built = ms_since(t);
	w.set_targets({{1, {500, 500}, 0.45f, true}});
	rng = 5;
	for (int i = 0; i < 500; ++i) w.spawn(kind(), {rnd() * 1000 - 500, rnd() * 1000 - 500});
	Times times;
	int first_way = -1;
	for (int i = 0; i < 1200; ++i) {
		if (i == 600) w.set_targets({{1, {-500, 500}, 0.45f, true}});
		w.step(1.0f / 60);
		times.add(w);
		if (first_way < 0 && w.flow_tiles()->counters().searches) first_way = i + 1;
	}
	std::printf("open 1,024 m square: built in %.1f ms, the first search ends after %d steps; ", built, first_way);
	times.print();
	std::printf("\n");
}

// What a run of 3,600 steps comes to, bit by bit: every agent's place, way and state after each step, the target running
// and agents falling and being made again. Two runs of the program must print the same.
static void print_run()
{
	for (Mode m : {Mode::Full, Mode::Tiles, Mode::Avoiding}) {
		auto w = world(m);
		place(w, 500, {0, 50}, 5, 1000);
		std::uint64_t sum = 14695981039346656037ull;
		const auto add = [&](const void *at, std::size_t bytes) {
			for (std::size_t i = 0; i < bytes; ++i) sum = (sum ^ static_cast<const unsigned char *>(at)[i]) * 1099511628211ull;
		};
		std::size_t fell = 0;
		for (int i = 0; i < 3600; ++i) {
			const float along = std::fmod(8.5f / 60 * float(i), 100.0f);
			w.set_targets({{1, along < 50 ? Vec2{along, 50} : Vec2{100 - along, 50}, 0.45f, true}});
			w.step(1.0f / 60);
			for (const auto &e : w.take_events()) {
				if (e.kind != EventKind::Attacked || !w.damage(e.agent, 40)) continue;
				++fell;
				w.spawn(kind(), {-150.0f, -150.0f + float(fell % 300)});
			}
			add(w.positions().data(), w.size() * sizeof(Vec2));
			add(w.yaws().data(), w.size() * sizeof(float));
			add(w.states().data(), w.size() * sizeof(State));
		}
		std::printf("%s: %zu agents, %zu fell, sum %016llx\n", name(m), w.size(), fell, (unsigned long long)sum);
	}
}

int main(int count, char **words)
{
	if (count < 2) return 1;
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT); // No dialog, whatever happens.
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
	read(words[1]);
	const auto asked = [&](const char *what) {
		for (int i = 2; i < count; ++i)
			if (!std::strcmp(words[i], what)) return true;
		return count == 2;
	};
	if (asked("level")) level();
	if (asked("agree")) agree();
	if (asked("steps")) steps();
	if (asked("scaling")) scaling();
	if (asked("arrive")) {
		arrive(15, 55, 90, true);
		arrive(5, 1000, 300, true);
	}
	if (asked("seeds")) {
		for (std::uint32_t seed = 1; seed <= 8; ++seed) {
			places = 31337 + seed;
			std::printf("seed %u: ", seed);
			arrive(15, 55, 90, true, {Mode::Avoiding}, seed);
		}
		places = 31337;
	}
	if (asked("pile")) arrive(15, 55, 90, false);
	if (asked("wide")) wide();
	if (asked("print")) print_run();
	return 0;
}
