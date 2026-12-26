// M12 audit scratch benchmark: Box3D (pinned f36d061) with thousands of static colliders on a 300 m street grid.
// Uses the box3d.lib of build-m8-windows-msvc-release as built (worker count 1, as the engine's WorldConfig default).
#include <box3d/box3d.h>
#include <box3d/collision.h>

#include <windows.h>
#include <psapi.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <vector>

using Clock = std::chrono::steady_clock;
static double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

static std::uint32_t rng = 12345;
static float rnd() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return float(rng >> 8) / float(1u << 24); }

static std::size_t private_bytes()
{
	PROCESS_MEMORY_COUNTERS_EX pmc{};
	GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));
	return pmc.PrivateUsage;
}

// 300 m x 300 m, blocks of 40 m with 10 m streets: 6 x 6 blocks. A piece lies inside a block.
struct Piece { float x, z, hx, hy, hz, yaw; };
static std::vector<Piece> make_pieces(int n)
{
	std::vector<Piece> out;
	rng = 777;
	for (int i = 0; i < n; ++i) {
		const int block = i % 36;
		const float bx = -150.0f + 5.0f + float(block % 6) * 50.0f, bz = -150.0f + 5.0f + float(block / 6) * 50.0f;
		Piece p;
		p.hx = 0.5f + rnd() * 3.5f; p.hz = 0.5f + rnd() * 3.5f; p.hy = 1.5f + rnd() * 12.0f;
		p.x = bx + p.hx + rnd() * (40.0f - 2 * p.hx);
		p.z = bz + p.hz + rnd() * (40.0f - 2 * p.hz);
		p.yaw = (rnd() < 0.3f) ? rnd() * 3.14159f : 0.0f;
		out.push_back(p);
	}
	return out;
}

static b3Quat yaw_quat(float yaw) { return b3Quat{b3Vec3{0, std::sin(yaw * 0.5f), 0}, std::cos(yaw * 0.5f)}; }

struct Closest { float fraction = 1; bool hit = false; };
static float ray_report(b3ShapeId, b3Pos, b3Vec3, float fraction, uint64_t, int, int, void* ctx)
{
	auto* c = static_cast<Closest*>(ctx); c->fraction = fraction; c->hit = true; return fraction;
}
static int plane_total = 0;
static bool plane_report(b3ShapeId, const b3PlaneResult*, int count, void*) { plane_total += count; return true; }
static bool mover_filter(b3ShapeId, void*) { return true; }

enum class Kind { Box, MeshShared, HullPerCollider };

// A 'building' model: a box of 12 triangles, or a finer one (a grid of quads on each face) of `subdiv`.
static void make_box_model(int subdiv, std::vector<b3Vec3>& v, std::vector<int32_t>& idx)
{
	v.clear(); idx.clear();
	for (int face = 0; face < 6; ++face) {
		const int axis = face / 2; const float sign = (face % 2) ? 1.0f : -1.0f;
		const int base = int(v.size());
		for (int a = 0; a <= subdiv; ++a) for (int b = 0; b <= subdiv; ++b) {
			const float s = -1.0f + 2.0f * float(a) / float(subdiv), t = -1.0f + 2.0f * float(b) / float(subdiv);
			b3Vec3 p{};
			if (axis == 0) p = {sign, s, t}; else if (axis == 1) p = {s, sign, t}; else p = {s, t, sign};
			v.push_back(p);
		}
		for (int a = 0; a < subdiv; ++a) for (int b = 0; b < subdiv; ++b) {
			const int i0 = base + a * (subdiv + 1) + b, i1 = i0 + 1, i2 = i0 + subdiv + 1, i3 = i2 + 1;
			if (sign > 0) { idx.insert(idx.end(), {i0, i2, i1, i1, i2, i3}); } else { idx.insert(idx.end(), {i0, i1, i2, i1, i3, i2}); }
		}
	}
}

static void run(int n, Kind kind, int subdiv)
{
	const auto pieces = make_pieces(n);
	const std::size_t mem0 = private_bytes();
	const std::int64_t bytes0 = b3GetByteCount();
	b3WorldDef def = b3DefaultWorldDef();
	def.workerCount = 1;
	b3WorldId world = b3CreateWorld(&def);

	// Ground.
	{
		b3BodyDef bd = b3DefaultBodyDef();
		bd.position = b3ToPos(b3Vec3{0, -0.5f, 0});
		b3BodyId ground = b3CreateBody(world, &bd);
		b3ShapeDef sd = b3DefaultShapeDef();
		const b3BoxHull g = b3MakeBoxHull(160, 0.5f, 160);
		b3CreateHullShape(ground, &sd, &g.base);
	}

	std::vector<b3Vec3> mv; std::vector<int32_t> mi;
	b3MeshData* shared_mesh = nullptr;
	double mesh_build_ms = 0;
	int tris = 0;
	if (kind != Kind::Box) {
		make_box_model(subdiv, mv, mi);
		tris = int(mi.size() / 3);
	}
	if (kind == Kind::MeshShared) {
		const auto t = Clock::now();
		b3MeshDef md{};
		md.vertices = mv.data(); md.indices = mi.data(); md.vertexCount = int(mv.size()); md.triangleCount = tris;
		md.weldVertices = true; md.weldTolerance = 0.0005f; md.identifyEdges = true;
		shared_mesh = b3CreateMesh(&md, nullptr, 0);
		mesh_build_ms = ms_since(t);
	}

	const auto t0 = Clock::now();
	double hull_ms = 0;
	for (const Piece& p : pieces) {
		b3BodyDef bd = b3DefaultBodyDef();
		bd.position = b3ToPos(b3Vec3{p.x, p.hy, p.z});
		bd.rotation = yaw_quat(p.yaw);
		b3BodyId body = b3CreateBody(world, &bd);
		b3ShapeDef sd = b3DefaultShapeDef();
		if (kind == Kind::Box) {
			const b3BoxHull h = b3MakeBoxHull(p.hx, p.hy, p.hz);
			b3CreateHullShape(body, &sd, &h.base);
		} else if (kind == Kind::MeshShared) {
			b3CreateMeshShape(body, &sd, shared_mesh, b3Vec3{p.hx, p.hy, p.hz});
		} else {
			// As PhysicsWorld::add_collider does for a hull: the model's points scaled, b3CreateHull, max 64 vertices.
			const auto th = Clock::now();
			std::vector<b3Vec3> pts(mv.size());
			for (std::size_t i = 0; i < mv.size(); ++i) pts[i] = b3Vec3{mv[i].x * p.hx, mv[i].y * p.hy, mv[i].z * p.hz};
			b3HullData* h = b3CreateHull(pts.data(), int(pts.size()), 64);
			hull_ms += ms_since(th);
			if (h) { b3CreateHullShape(body, &sd, h); b3DestroyHull(h); }
		}
	}
	const double create_ms = ms_since(t0);
	const std::size_t mem1 = private_bytes();
	const std::int64_t bytes1 = b3GetByteCount();

	// A few dynamic boxes and 10 falling crates: a step with static-only content plus a little motion.
	b3World_Step(world, 1.0f / 60.0f, 4);
	const auto t_static = Clock::now();
	for (int i = 0; i < 300; ++i) b3World_Step(world, 1.0f / 60.0f, 4);
	const double static_step_ms = ms_since(t_static) / 300;
	// 100 dynamic crates that never sleep, dropped across the district (onto roofs and streets).
	rng = 4242;
	for (int i = 0; i < 100; ++i) {
		b3BodyDef bd = b3DefaultBodyDef();
		bd.type = b3_dynamicBody;
		bd.enableSleep = false;
		bd.position = b3ToPos(b3Vec3{-140.0f + rnd() * 280.0f, 30.0f + rnd() * 5.0f, -140.0f + rnd() * 280.0f});
		b3BodyId b = b3CreateBody(world, &bd);
		b3ShapeDef sd = b3DefaultShapeDef();
		const b3BoxHull h = b3MakeBoxHull(0.3f, 0.3f, 0.3f);
		b3CreateHullShape(b, &sd, &h.base);
	}
	b3World_Step(world, 1.0f / 60.0f, 4); // First step: pair finding against the fresh static tree.
	const auto ts = Clock::now();
	const int steps = 300;
	for (int i = 0; i < steps; ++i) b3World_Step(world, 1.0f / 60.0f, 4);
	const double step_ms = ms_since(ts) / steps;

	// Rays: horizontal at 1.5 m from street points, 50 m long, random directions.
	rng = 99;
	const int rays = 20000;
	int hits = 0;
	const auto tr = Clock::now();
	for (int i = 0; i < rays; ++i) {
		const int lane = int(rnd() * 7.0f);
		const float sx = -150.0f + float(lane) * 50.0f, sz = -150.0f + rnd() * 300.0f;
		const float a = rnd() * 6.2831853f;
		Closest c;
		b3World_CastRay(world, b3ToPos(b3Vec3{(i & 1) ? sx : sz, 1.5f, (i & 1) ? sz : sx}), b3Vec3{std::cos(a) * 50.0f, 0, std::sin(a) * 50.0f},
			b3DefaultQueryFilter(), &ray_report, &c);
		hits += c.hit ? 1 : 0;
	}
	const double ray_us = ms_since(tr) * 1000.0 / rays;

	// Mover queries: a 1.8 m capsule of radius 0.35 near the kerbs (2.5 m into the street).
	const int movers = 20000;
	plane_total = 0;
	const b3Capsule cap{b3Vec3{0, 0.35f, 0}, b3Vec3{0, 1.45f, 0}, 0.35f};
	const auto tm = Clock::now();
	for (int i = 0; i < movers; ++i) {
		// Anywhere inside a block, standing on the ground: among the pieces, the worst case.
		const int block = int(rnd() * 36.0f);
		const float sx = -145.0f + float(block % 6) * 50.0f + rnd() * 40.0f, sz = -145.0f + float(block / 6) * 50.0f + rnd() * 40.0f;
		b3World_CollideMover(world, b3ToPos(b3Vec3{sx, -0.02f, sz}), &cap, b3DefaultQueryFilter(), &plane_report, nullptr);
	}
	const double collide_us = ms_since(tm) * 1000.0 / movers;
	const auto tc = Clock::now();
	for (int i = 0; i < movers; ++i) {
		const int block = int(rnd() * 36.0f);
		const float sx = -145.0f + float(block % 6) * 50.0f + rnd() * 40.0f, sz = -145.0f + float(block / 6) * 50.0f + rnd() * 40.0f;
		const float a = rnd() * 6.2831853f;
		b3World_CastMover(world, b3ToPos(b3Vec3{sx, 0.05f, sz}), &cap, b3Vec3{std::cos(a) * 0.1f, 0, std::sin(a) * 0.1f}, b3DefaultQueryFilter(), &mover_filter, nullptr);
	}
	const double cast_us = ms_since(tc) * 1000.0 / movers;

	const auto td = Clock::now();
	b3DestroyWorld(world);
	const double destroy_ms = ms_since(td);
	if (shared_mesh) b3DestroyMesh(shared_mesh);

	const char* name = kind == Kind::Box ? "box" : kind == Kind::MeshShared ? "mesh-shared" : "hull-per-collider";
	std::printf("%-18s n=%6d tris=%5d | create %8.2f ms (%.2f us/body; hull calc %.2f ms) mesh build %.3f ms | box3d bytes %8.1f KiB (%.0f B/body) private %+8.1f KiB | step static-only %.4f ms, +100 awake crates %.3f ms | ray %.2f us (%d hits) | collide_mover %.2f us (%d planes) | cast_mover %.2f us | destroy %.2f ms\n",
		name, n, tris, create_ms, create_ms * 1000.0 / n, hull_ms, mesh_build_ms, double(bytes1 - bytes0) / 1024.0,
		double(bytes1 - bytes0) / n, (double(mem1) - double(mem0)) / 1024.0, static_step_ms, step_ms, ray_us, hits, collide_us, plane_total, cast_us, destroy_ms);
	std::fflush(stdout);
}

int main()
{
	for (int n : {1000, 5000, 10000, 20000}) run(n, Kind::Box, 0);
	for (int n : {1000, 20000}) run(n, Kind::MeshShared, 1);
	for (int n : {1000, 20000}) run(n, Kind::MeshShared, 20);
	for (int n : {1000, 20000}) run(n, Kind::HullPerCollider, 1);
	for (int n : {1000, 20000}) run(n, Kind::HullPerCollider, 8);
	// The mesh build alone, for a model the size of a detailed building piece.
	for (int sub : {20, 40, 64}) {
		std::vector<b3Vec3> v; std::vector<int32_t> i;
		make_box_model(sub, v, i);
		b3MeshDef md{};
		md.vertices = v.data(); md.indices = i.data(); md.vertexCount = int(v.size()); md.triangleCount = int(i.size() / 3);
		md.weldVertices = true; md.weldTolerance = 0.0005f; md.identifyEdges = true;
		const std::int64_t b0 = b3GetByteCount();
		const auto t = Clock::now();
		b3MeshData* m = b3CreateMesh(&md, nullptr, 0);
		const double ms = ms_since(t);
		std::printf("b3CreateMesh tris=%6d verts=%6d : %.2f ms, %.1f KiB\n", md.triangleCount, md.vertexCount, ms, double(b3GetByteCount() - b0) / 1024.0);
		b3DestroyMesh(m);
	}
	return 0;
}
