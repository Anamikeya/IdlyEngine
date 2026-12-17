// M12 audit scratch benchmark: engine::horde::HordeWorld (engine_horde.lib of build-m8-windows-msvc-release, unchanged)
// on a 300 m x 300 m street grid, walls made as Game::parse_horde makes them (the ground footprint of each box).
#include <engine/horde/horde.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace engine::horde;
using Clock = std::chrono::steady_clock;
static double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

static std::uint32_t rng = 777;
static float rnd() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return float(rng >> 8) / float(1u << 24); }

// The same pieces as box3d_bench.cpp: 6 x 6 blocks of 40 m, streets of 10 m; 30% turned by a random yaw.
static std::vector<Box> walls_for(int n)
{
	std::vector<Box> out;
	rng = 777;
	for (int i = 0; i < n; ++i) {
		const int block = i % 36;
		const float bx = -150.0f + 5.0f + float(block % 6) * 50.0f, bz = -150.0f + 5.0f + float(block / 6) * 50.0f;
		const float hx = 0.5f + rnd() * 3.5f, hz = 0.5f + rnd() * 3.5f;
		(void)rnd(); // hy
		const float x = bx + hx + rnd() * (40.0f - 2 * hx), z = bz + hz + rnd() * (40.0f - 2 * hz);
		const float yaw = (rnd() < 0.3f) ? rnd() * 3.14159f : 0.0f;
		// The box's ground footprint as parse_horde takes it: the bounds of its turned corners.
		const float c = std::abs(std::cos(yaw)), s = std::abs(std::sin(yaw));
		const float ex = hx * c + hz * s, ez = hx * s + hz * c;
		out.push_back({{x - ex, z - ez}, {x + ex, z + ez}});
	}
	return out;
}

static void run(int walls_n, int agents, float cell, bool far_target, int steps = 600)
{
	Settings settings;
	settings.seed = 0x5eed;
	settings.cell = cell;
	HordeWorld h(settings);
	auto walls = walls_for(walls_n);
	// The ground (300 m + 1 m margin each side, as parse_horde adds 1 m).
	const Box bounds{{-151, -151}, {151, 151}};
	const auto tl = Clock::now();
	h.set_level(bounds, std::move(walls));
	const double level_ms = ms_since(tl);

	const Vec2 player = far_target ? Vec2{147.0f, 147.0f} : Vec2{0.0f, 0.0f};
	h.set_targets({Target{1, player, 0.45f, true}});
	const double first_flow_ms = h.stats().flow_ms;

	AgentKind kind;
	kind.runner_chance = 0.15f;
	kind.attack_damage = 0;
	rng = 31337;
	int placed = 0;
	for (int i = 0; i < agents; ++i) {
		// A random point on a street (the lanes x or z = -150 + 50k, +-4 m).
		const int lane = int(rnd() * 7.0f);
		const float across = -150.0f + float(lane) * 50.0f + (rnd() * 8.0f - 4.0f), along = -148.0f + rnd() * 296.0f;
		const Vec2 at = (i & 1) ? Vec2{across, along} : Vec2{along, across};
		if (h.spawn(kind, at)) ++placed;
	}
	int unreachable0 = 0;
	double dist0 = 0;
	for (const Vec2 p : h.positions()) {
		const auto d = h.distance_to_target(p);
		if (d) dist0 += *d; else ++unreachable0;
	}
	double total = 0, worst = 0, flow_total = 0;
	std::uint32_t rebuilds0 = h.stats().flow_rebuilds;
	for (int i = 0; i < steps; ++i) {
		const auto t = Clock::now();
		h.step(1.0f / 60.0f);
		const double ms = ms_since(t);
		total += ms;
		worst = std::max(worst, ms);
		(void)h.take_events();
	}
	flow_total = 0;
	const std::uint32_t rebuilds = h.stats().flow_rebuilds - rebuilds0;
	int unreachable1 = 0, blocked1 = 0, near_target = 0, stalled = 0;
	for (std::size_t i = 0; i < h.size(); ++i) {
		const auto d = h.distance_to_target(h.positions()[i]);
		if (h.states()[i] == State::Chase && h.speeds()[i] < 0.15f && (!d || *d > 5.0f)) ++stalled;
	}
	double dist1 = 0;
	for (const Vec2 p : h.positions()) {
		if (h.blocked(p)) ++blocked1;
		const auto d = h.distance_to_target(p);
		if (d) { dist1 += *d; if (*d < 3.0f) ++near_target; } else ++unreachable1;
	}
	const int n = int(h.size());
	std::printf("walls=%6d cell=%.2f grid=%dx%d agents=%4d(%4d placed) target=%s steps=%d | set_level %9.1f ms | flow rebuild %7.2f ms (x%u in %d steps) | step mean %.3f ms worst %.3f ms | mean dist to target %.1f -> %.1f m, no path %d -> %d, near target %d, in blocked cell %d, stalled far from it %d\n",
		walls_n, cell, int(std::ceil(302.0f / cell)), int(std::ceil(302.0f / cell)), agents, placed, far_target ? "corner" : "centre", steps, level_ms,
		first_flow_ms, rebuilds, steps, total / steps, worst, (n - unreachable0) ? dist0 / (n - unreachable0) : 0.0,
		(n - unreachable1) ? dist1 / (n - unreachable1) : 0.0, unreachable0, unreachable1, near_target, blocked1, stalled);
	(void)flow_total;
	std::fflush(stdout);
}

int main()
{
	for (int w : {1000, 5000, 20000}) run(w, 500, 0.5f, false);
	run(20000, 500, 0.5f, true);
	run(20000, 2000, 0.5f, true);
	run(20000, 4096, 0.5f, true);
	run(20000, 500, 1.0f, true);
	run(0, 500, 0.5f, true);
	run(20000, 500, 0.5f, false, 3600);
	run(20000, 2000, 0.5f, false, 3600);
	return 0;
}
