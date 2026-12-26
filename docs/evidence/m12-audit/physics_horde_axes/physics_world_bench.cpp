// M12 audit scratch benchmark: engine::physics::PhysicsWorld (engine_physics.lib, unchanged) with N static bodies whose
// mesh colliders share one model, then destroyed one by one (what ScenePhysics does on a rebuild or reset), against
// the same with box colliders. Shows the cost of PhysicsWorld::destroy_body -> release_unused_meshes.
#include "engine/physics/physics_world.h"

#include <chrono>
#include <cstdio>
#include <vector>

using namespace engine::physics;
using Clock = std::chrono::steady_clock;
static double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

static void run(int n, bool mesh)
{
	auto world = PhysicsWorld::create(WorldConfig{});
	if (!world) { std::printf("world failed\n"); return; }
	PhysicsWorld& w = world.value();
	// A 12-triangle box model as a soup, shared by every collider (as GameContent::collision_geometry shares one per model).
	std::vector<Vec3> p{{-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}, {-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}};
	std::vector<std::uint32_t> i{0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 3, 7, 6, 3, 6, 2, 0, 4, 7, 0, 7, 3, 1, 2, 6, 1, 6, 5};
	auto soup = make_triangle_soup(p, i);
	std::vector<BodyHandle> bodies;
	const auto t0 = Clock::now();
	for (int k = 0; k < n; ++k) {
		BodyDesc d;
		d.type = BodyType::Static;
		d.pose.position = {float(k % 300) - 150.0f, 2.0f, float(k / 300) * 3.0f - 150.0f};
		auto b = w.create_body(d);
		ColliderDesc c;
		if (mesh) c.shape = MeshShape{soup, Pose{}, {1.0f + float(k % 7) * 0.1f, 2.0f, 1.0f}};
		else c.shape = BoxShape{{1.0f + float(k % 7) * 0.1f, 2.0f, 1.0f}, Pose{}};
		(void)w.add_collider(b.value(), c);
		bodies.push_back(b.value());
	}
	const double create_ms = ms_since(t0);
	const auto t1 = Clock::now();
	for (const BodyHandle b : bodies) (void)w.destroy_body(b);
	const double destroy_ms = ms_since(t1);
	std::printf("%-4s n=%6d | create %8.1f ms | destroy one by one %9.1f ms (%.2f us/body)\n", mesh ? "mesh" : "box", n, create_ms, destroy_ms,
		destroy_ms * 1000.0 / n);
	std::fflush(stdout);
}

int main()
{
	for (int n : {1000, 5000, 10000, 20000}) run(n, false);
	for (int n : {1000, 5000, 10000, 20000}) run(n, true);
	return 0;
}
