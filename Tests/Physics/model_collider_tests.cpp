// Mesh and hull colliders (Milestone 10, slice 6) against the real scene, command bus and Box3D world: triangles from a
// geometry source standing in for the game's models, bodies built from them, walked on, dropped, refused.

#include "engine/physics/scene_physics.h"
#include "engine/test/test.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace engine::physics;
namespace commands = engine::commands;
using engine::AssetRef;
using engine::BodyKind;
using engine::ColliderComponent;
using engine::ColliderShape;
using engine::Components;
using engine::EntityId;
using engine::RigidBodyComponent;
using engine::Scene;
using engine::Transform;

namespace {

const commands::Context context{"test", 3};

Transform at(double x, double y, double z, double scale = 1)
{
	Transform t;
	t.position = {x, y, z};
	t.scale = {scale, scale, scale};
	return t;
}

// A flat floor of 2 m squares at y = 0, `half` metres each way, faces up.
std::shared_ptr<const TriangleSoup> floor_grid(float half)
{
	std::vector<Vec3> points;
	std::vector<std::uint32_t> indices;
	const int cells = int(half);
	for (int i = 0; i <= cells; ++i)
		for (int j = 0; j <= cells; ++j) points.push_back({-half + 2.0f * float(i), 0.0f, -half + 2.0f * float(j)});
	const auto corner = [&](int i, int j) { return std::uint32_t(i * (cells + 1) + j); };
	for (int i = 0; i < cells; ++i)
		for (int j = 0; j < cells; ++j) {
			// Counter-clockwise seen from above.
			indices.insert(indices.end(), {corner(i, j), corner(i, j + 1), corner(i + 1, j + 1)});
			indices.insert(indices.end(), {corner(i, j), corner(i + 1, j + 1), corner(i + 1, j)});
		}
	return make_triangle_soup(std::move(points), std::move(indices));
}

// A 1 m cube's corners and its face triangles, centred on its origin, plus points inside that the hull leaves out.
std::shared_ptr<const TriangleSoup> cube()
{
	std::vector<Vec3> points;
	for (int i = 0; i < 8; ++i) points.push_back({(i & 1) ? 0.5f : -0.5f, (i & 2) ? 0.5f : -0.5f, (i & 4) ? 0.5f : -0.5f});
	points.push_back({0.1f, 0.2f, -0.1f});
	points.push_back({0.0f, 0.0f, 0.0f});
	std::vector<std::uint32_t> indices{0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5};
	return make_triangle_soup(std::move(points), std::move(indices));
}

ColliderComponent model_collider(ColliderShape shape, const char* path)
{
	ColliderComponent c;
	c.shape = shape;
	c.model = AssetRef{0x1000 + std::uint64_t(path[0]), path};
	return c;
}

RigidBodyComponent body(BodyKind kind)
{
	RigidBodyComponent b;
	b.kind = kind;
	b.enable_sleep = false;
	return b;
}

struct World {
	Scene scene;
	commands::CommandBus bus{scene, 0};
	ScenePhysics physics = [] {
		auto created = ScenePhysics::create();
		ENGINE_REQUIRE(static_cast<bool>(created));
		return std::move(created.value());
	}();
	std::map<std::string, std::shared_ptr<const TriangleSoup>> models{{"floor.obj", floor_grid(20)}, {"cube.obj", cube()}};
	int asked = 0;

	World()
	{
		physics.set_geometry_source([this](const AssetRef& ref, std::string& problem) -> std::shared_ptr<const TriangleSoup> {
			++asked;
			const auto found = models.find(ref.path);
			if (found == models.end()) {
				problem = "no such model";
				return nullptr;
			}
			return found->second;
		});
		physics.set_simulation_enabled(true);
	}

	EntityId add(const char* name, Transform t, Components c)
	{
		auto r = bus.execute(context, bus.revision(), commands::CreateEntity{name, t, 0, 0, std::move(c)});
		ENGINE_REQUIRE(static_cast<bool>(r));
		return r.value().created.front();
	}

	void ticks(int count)
	{
		for (int i = 0; i < count; ++i) ENGINE_REQUIRE(static_cast<bool>(physics.fixed_update(physics.config().fixed_timestep, scene, bus, context)));
	}

	Vec3 position(EntityId id) const
	{
		const auto p = scene.inspect(id)->transform.position;
		return {float(p.x), float(p.y), float(p.z)};
	}

	std::string issue(EntityId id) const
	{
		for (const auto& issue : physics.diagnostics().issues)
			if (issue.entity == id) return issue.message;
		return {};
	}
};

} // namespace

ENGINE_TEST(a_capsule_walks_across_a_mesh_floor)
{
	World w;
	Components ground;
	ground.colliders = {model_collider(ColliderShape::Mesh, "floor.obj")};
	const EntityId floor = w.add("Floor", at(0, 0, 0), ground);
	// A character's upright capsule, pushed along at 3 m/s across many triangles' edges.
	Components hero;
	hero.body = body(BodyKind::Dynamic);
	hero.body->lock_rotation = true;
	ColliderComponent capsule;
	capsule.shape = ColliderShape::Capsule;
	capsule.radius = 0.3;
	capsule.half_height = 0.6;
	capsule.friction = 0;
	hero.colliders = {capsule};
	const EntityId walker = w.add("Hero", at(-10, 1.2, 0.3), hero);
	w.ticks(60);
	ENGINE_CHECK(w.issue(floor).empty());
	ENGINE_CHECK_NEAR(w.position(walker).y, 0.9, 0.02); // Resting on the triangles: radius + half height above y = 0.
	for (int i = 0; i < 180; ++i) {
		ENGINE_CHECK(w.physics.set_linear_velocity(walker, {3, w.physics.body_state(walker)->linear_velocity.y, 0}));
		w.ticks(1);
	}
	const Vec3 walked = w.position(walker);
	ENGINE_CHECK_NEAR(walked.x, -1.0, 0.1); // Three seconds at 3 m/s, never caught on an inner edge.
	ENGINE_CHECK_NEAR(walked.y, 0.9, 0.02);
}

ENGINE_TEST(a_hull_falls_and_rests_on_a_mesh)
{
	World w;
	Components ground;
	ground.colliders = {model_collider(ColliderShape::Mesh, "floor.obj")};
	w.add("Floor", at(0, 0, 0), ground);
	Components crate;
	crate.body = body(BodyKind::Dynamic);
	crate.colliders = {model_collider(ColliderShape::Hull, "cube.obj")};
	const EntityId small = w.add("Crate", at(0, 3, 0), crate);
	// Scaled twice over in the scene: a 2 m crate, its hull built from the scaled points.
	const EntityId big = w.add("Big crate", at(4, 3, 0, 2), crate);
	w.ticks(240);
	ENGINE_CHECK(w.issue(small).empty() && w.issue(big).empty());
	ENGINE_CHECK_NEAR(w.position(small).y, 0.5, 0.02);
	ENGINE_CHECK_NEAR(w.position(big).y, 1.0, 0.02);
	const auto state = w.physics.body_state(small);
	ENGINE_REQUIRE(state.has_value());
	ENGINE_CHECK(std::abs(state->linear_velocity.y) < 0.05f);
	// A hull's mass is its volume's: a 1 m cube at 1000 kg/m^3 (the points inside change nothing).
	ENGINE_CHECK_NEAR(state->mass, 1000.0, 1.0);
}

ENGINE_TEST(a_mesh_on_a_body_that_moves_is_refused_and_a_missing_model_is_an_issue)
{
	World w;
	// The scene itself refuses a Mesh on a dynamic body, with what to do instead.
	Components moving;
	moving.body = body(BodyKind::Dynamic);
	moving.colliders = {model_collider(ColliderShape::Mesh, "cube.obj")};
	auto refused = w.bus.execute(context, w.bus.revision(), commands::CreateEntity{"Bad", at(0, 1, 0), 0, 0, moving});
	ENGINE_REQUIRE(!refused);
	ENGINE_CHECK(refused.error().message.find("only works on a static body") != std::string::npos);
	// The physics world refuses one too, for a host that builds bodies itself.
	auto created = PhysicsWorld::create();
	ENGINE_REQUIRE(static_cast<bool>(created));
	PhysicsWorld& world = created.value();
	BodyDesc desc;
	desc.type = BodyType::Dynamic;
	auto made = world.create_body(desc);
	ENGINE_REQUIRE(static_cast<bool>(made));
	ColliderDesc mesh;
	mesh.shape = MeshShape{cube(), {}, {1, 1, 1}};
	ENGINE_CHECK(!world.add_collider(made.value(), mesh));
	mesh.shape = HullShape{cube(), {}, {1, 1, 1}};
	ENGINE_CHECK(static_cast<bool>(world.add_collider(made.value(), mesh)));
	// A mirrored mesh would turn inside out; a hull may be mirrored.
	BodyDesc still;
	still.type = BodyType::Static;
	auto wall = world.create_body(still);
	ENGINE_REQUIRE(static_cast<bool>(wall));
	mesh.shape = MeshShape{cube(), {}, {-1, 1, 1}};
	ENGINE_CHECK(!world.add_collider(wall.value(), mesh));
	mesh.shape = MeshShape{cube(), {}, {1, 1, 1}};
	ENGINE_CHECK(static_cast<bool>(world.add_collider(wall.value(), mesh)));

	// A model the source does not have, and none named: issues that say which, and no body.
	Components lost;
	lost.colliders = {model_collider(ColliderShape::Mesh, "gone.obj")};
	const EntityId gone = w.add("Gone", at(0, 0, 0), lost);
	Components unnamed;
	unnamed.colliders = {ColliderComponent{}};
	unnamed.colliders[0].shape = ColliderShape::Hull;
	const EntityId nameless = w.add("Nameless", at(3, 0, 0), unnamed);
	w.ticks(1);
	ENGINE_CHECK(w.issue(gone).find("gone.obj") != std::string::npos && w.issue(gone).find("no such model") != std::string::npos);
	ENGINE_CHECK(w.issue(nameless).find("names no model") != std::string::npos);
	ENGINE_CHECK(!w.physics.body_state(gone).has_value());
}

ENGINE_TEST(a_selected_mesh_is_drawn_edge_by_edge_and_the_others_by_their_box)
{
	World w;
	Components ground;
	ground.colliders = {model_collider(ColliderShape::Mesh, "floor.obj")};
	const EntityId floor = w.add("Floor", at(0, 0, 0), ground);
	Components crate;
	crate.colliders = {model_collider(ColliderShape::Hull, "cube.obj")};
	const EntityId box = w.add("Crate", at(0, 3, 0), crate);
	w.ticks(1);
	const auto count = [&](const DebugGeometry& g, EntityId id) {
		return std::count_if(g.lines.begin(), g.lines.end(), [&](const DebugLine& l) { return l.entity == id; });
	};
	const auto plain = w.physics.debug_geometry();
	ENGINE_CHECK_EQ(count(plain, floor), 12); // Its box.
	ENGINE_CHECK_EQ(count(plain, box), 12);
	const EntityId chosen[] = {floor};
	DebugGeometryOptions options;
	options.detailed = chosen;
	const auto detailed = w.physics.debug_geometry(options);
	ENGINE_CHECK_EQ(count(detailed, floor), 20 * 20 * 2 * 3); // 20 x 20 cells, two triangles each, three edges.
	ENGINE_CHECK_EQ(count(detailed, box), 12);
	// Too many lines for the budget: the box after all.
	options.max_detailed_lines = 10;
	ENGINE_CHECK_EQ(count(w.physics.debug_geometry(options), floor), 12);
	// Only the selection's mesh and hull colliders, for the editor with Colliders off.
	DebugGeometryOptions only;
	only.only = chosen;
	only.model_shapes_only = true;
	const auto selected = w.physics.debug_geometry(only);
	ENGINE_CHECK_EQ(count(selected, box), 0);
	ENGINE_CHECK_EQ(std::ptrdiff_t(selected.lines.size()), count(selected, floor));
}

// Review fix: a built mesh lives while a shape uses it, not as long as the world. The editor's world lives for the
// session; dragging a Mesh collider's center rebuilt it at each new pose and kept every copy, with its model's triangles.
ENGINE_TEST(a_mesh_no_shape_uses_is_freed_with_its_model)
{
	// The physics world alone: two walls share a mesh, which goes with the second of them.
	auto created = PhysicsWorld::create();
	ENGINE_REQUIRE(static_cast<bool>(created));
	PhysicsWorld& world = created.value();
	auto soup = floor_grid(4);
	const std::weak_ptr<const TriangleSoup> watched = soup;
	BodyDesc still;
	still.type = BodyType::Static;
	auto first = world.create_body(still);
	auto second = world.create_body(still);
	ENGINE_REQUIRE(static_cast<bool>(first) && static_cast<bool>(second));
	ColliderDesc mesh;
	mesh.shape = MeshShape{soup, {}, {1, 1, 1}};
	ENGINE_REQUIRE(static_cast<bool>(world.add_collider(first.value(), mesh)));
	auto collider = world.add_collider(second.value(), mesh);
	ENGINE_REQUIRE(static_cast<bool>(collider));
	mesh = {};
	soup.reset();
	ENGINE_CHECK(!watched.expired());
	ENGINE_CHECK(world.destroy_body(first.value()) == PhysicsError::None);
	ENGINE_CHECK(!watched.expired()); // The second wall still stands on it.
	ENGINE_CHECK(world.destroy_collider(collider.value()) == PhysicsError::None);
	ENGINE_CHECK(watched.expired());

	// Through the scene: the collider's center dragged across many poses, then the model replaced. Only what is in use
	// is kept, so the old model's triangles are freed.
	World w;
	const std::weak_ptr<const TriangleSoup> old_floor = w.models["floor.obj"];
	Components ground;
	ground.colliders = {model_collider(ColliderShape::Mesh, "floor.obj")};
	const EntityId floor = w.add("Floor", at(0, 0, 0), ground);
	w.ticks(1);
	for (int step = 1; step <= 30; ++step) {
		auto colliders = ground.colliders;
		colliders[0].center = {0.01 * step, 0, 0};
		ENGINE_REQUIRE(static_cast<bool>(w.bus.execute(context, w.bus.revision(), commands::SetColliders{floor, colliders})));
		w.ticks(1);
	}
	ENGINE_CHECK(w.issue(floor).empty());
	w.models["floor.obj"] = floor_grid(6);
	w.physics.set_geometry_source([&w](const AssetRef& ref, std::string&) { return w.models.at(ref.path); });
	w.ticks(1);
	ENGINE_CHECK(old_floor.expired());
	// The new floor still holds things up.
	Components crate;
	crate.body = body(BodyKind::Dynamic);
	crate.colliders = {model_collider(ColliderShape::Hull, "cube.obj")};
	const EntityId box = w.add("Crate", at(1, 2, 0), crate);
	w.ticks(120);
	ENGINE_CHECK_NEAR(w.position(box).y, 0.5, 0.02);
}
