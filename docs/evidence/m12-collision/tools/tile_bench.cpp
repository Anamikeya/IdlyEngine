// Slice 4: one static body a piece against one a tile of up to 128 pieces, for boxes and hulls. 20,000 pieces of 200 kinds.
#include <box3d/box3d.h>
#include <box3d/collision.h>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>
using Clock = std::chrono::steady_clock;
static double ms(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }
static std::uint32_t rng = 1;
static float rnd() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return float(rng >> 8) / float(1u << 24); }
struct P { b3Vec3 p; b3Quat q; b3Vec3 s; };
struct C { float f = 1; bool hit = false; };
static float ray(b3ShapeId, b3Pos, b3Vec3, float f, uint64_t, int, int, void* c) { ((C*)c)->f = f; ((C*)c)->hit = true; return f; }
static bool planes(b3ShapeId, const b3PlaneResult*, int n, void* c) { *(int*)c += n; return true; }
static bool any(b3ShapeId, void*) { return true; }
static void run(int corners, bool tiles, bool scaled) {
	rng = 777;
	std::vector<std::vector<P>> sets(200);
	for (int i = 0; i < 20000; ++i) {
		const int block = (i * 7919) % 36;
		const float h = 1.5f + rnd() * 6;
		const float a = rnd() < 0.3f ? rnd() * 3.14f : 0.0f;
		P p{{-145.f + (block % 6) * 50.f + rnd() * 40, h, -145.f + (block / 6) * 50.f + rnd() * 40}, {{0, std::sin(a / 2), 0}, std::cos(a / 2)}, {1, 1, 1}};
		if (scaled) p.s = {0.8f + rnd() * .4f, 0.8f + rnd() * .4f, 0.8f + rnd() * .4f};
		sets[i % 200].push_back(p);
	}
	std::vector<b3HullData*> hulls;
	for (int k = 0; k < 200; ++k) {
		std::vector<b3Vec3> v;
		const float x = 0.5f + rnd() * 3, y = 1.5f + rnd() * 6, z = 0.5f + rnd() * 3;
		if (corners == 8) for (int i = 0; i < 8; ++i) v.push_back({i & 1 ? x : -x, i & 2 ? y : -y, i & 4 ? z : -z});
		else for (int i = 0; i < corners; ++i) { const float a = 6.283f * (i / 2) / (corners / 2); v.push_back({x * std::cos(a), i & 1 ? y : -y, z * std::sin(a)}); }
		hulls.push_back(b3CreateHull(v.data(), (int)v.size(), 64));
		if (!hulls.back()) { std::printf("no hull\n"); return; }
	}
	b3WorldDef wd = b3DefaultWorldDef(); wd.workerCount = 1;
	const auto b0 = b3GetByteCount();
	b3WorldId w = b3CreateWorld(&wd);
	b3ShapeDef sd = b3DefaultShapeDef();
	{ b3BodyDef bd = b3DefaultBodyDef(); bd.position = b3ToPos({0, -0.5f, 0}); auto g = b3CreateBody(w, &bd); auto h = b3MakeBoxHull(160, .5f, 160); b3CreateHullShape(g, &sd, &h.base); }
	std::vector<b3BodyId> bodies;
	const b3Vec3 one{1, 1, 1};
	auto t = Clock::now();
	for (int k = 0; k < 200; ++k) {
		auto& set = sets[k];
		b3BodyId body{};
		for (std::size_t i = 0; i < set.size(); ++i) {
			b3BodyDef bd = b3DefaultBodyDef();
			if (!tiles) {
				bd.position = b3ToPos(set[i].p); bd.rotation = set[i].q; body = b3CreateBody(w, &bd); bodies.push_back(body);
				if (scaled) b3CreateTransformedHullShape(body, &sd, hulls[k], b3Transform{{0, 0, 0}, {{0, 0, 0}, 1}}, set[i].s);
				else b3CreateHullShape(body, &sd, hulls[k]);
			} else {
				if (i % 128 == 0) { body = b3CreateBody(w, &bd); bodies.push_back(body); }
				b3CreateTransformedHullShape(body, &sd, hulls[k], b3Transform{set[i].p, set[i].q}, set[i].s);
			}
		}
	}
	const double create = ms(t);
	const auto bytes = b3GetByteCount() - b0;
	(void)one;
	t = Clock::now(); b3World_Step(w, 1 / 60.f, 4); const double first = ms(t);
	rng = 4242;
	for (int i = 0; i < 100; ++i) { b3BodyDef bd = b3DefaultBodyDef(); bd.type = b3_dynamicBody; bd.enableSleep = false; bd.position = b3ToPos({-140 + rnd() * 280, 20 + rnd() * 5, -140 + rnd() * 280}); auto b = b3CreateBody(w, &bd); auto h = b3MakeBoxHull(.3f, .3f, .3f); b3CreateHullShape(b, &sd, &h.base); }
	t = Clock::now(); for (int i = 0; i < 300; ++i) b3World_Step(w, 1 / 60.f, 4); const double step = ms(t) / 300;
	int n = 0; rng = 99;
	t = Clock::now();
	for (int i = 0; i < 20000; ++i) { C c; const float a = rnd() * 6.28f; b3World_CastRay(w, b3ToPos({-150 + rnd() * 300, 1.5f, -150 + rnd() * 300}), {std::cos(a) * 50, 0, std::sin(a) * 50}, b3DefaultQueryFilter(), &ray, &c); n += c.hit; }
	const double r = ms(t) / 20;
	const b3Capsule cap{{0, .35f, 0}, {0, 1.45f, 0}, .35f}; int found = 0;
	t = Clock::now();
	for (int i = 0; i < 20000; ++i) b3World_CollideMover(w, b3ToPos({-150 + rnd() * 300, 0, -150 + rnd() * 300}), &cap, b3DefaultQueryFilter(), &planes, &found);
	const double cm = ms(t) / 20;
	t = Clock::now();
	for (int i = 0; i < 20000; ++i) b3World_CastMover(w, b3ToPos({-150 + rnd() * 300, 0, -150 + rnd() * 300}), &cap, {.1f, 0, .05f}, b3DefaultQueryFilter(), &any, nullptr);
	const double ct = ms(t) / 20;
	t = Clock::now(); for (auto b : bodies) b3DestroyBody(b); const double gone = ms(t);
	b3DestroyWorld(w); for (auto* h : hulls) b3DestroyHull(h);
	std::printf("%2d corners %-9s %-8s | %5zu bodies, create %6.1f ms, first step %5.2f, %7.0f KiB | 100 crates %.3f ms/step | ray %.2f us (%d hits) collide %.2f us (%d) cast %.2f us | destroy %.1f ms\n",
		corners, tiles ? "a tile" : "a piece", scaled ? "scaled" : "unscaled", bodies.size(), create, first, bytes / 1024.0, step, r, n, cm, found, ct, gone);
}
int main() {
	for (int round = 0; round < 2; ++round)
		for (int corners : {8, 24, 44}) for (bool scaled : {false, true}) for (bool tiles : {false, true}) run(corners, tiles, scaled);
}
