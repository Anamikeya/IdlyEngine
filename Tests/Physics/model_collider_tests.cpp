// Mesh and hull colliders (Milestone 10, slice 6) against the real scene, command bus and Box3D world: triangles from a
// geometry source standing in for the game's models, bodies built from them, walked on, dropped, refused.

#include "engine/physics/scene_physics.h"
#include "engine/test/test.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iostream>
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

// `count` points spread over a sphere of `radius` (a Fibonacci lattice), with no triangles a hull needs: a round model
// whose hull of 64 corners has more edges than Box3D takes (about 372 half-edges against its 256).
std::shared_ptr<const TriangleSoup> round_model(int count, float radius)
{
	std::vector<Vec3> points;
	const double golden = 3.14159265358979323846 * (3.0 - std::sqrt(5.0));
	for (int i = 0; i < count; ++i) {
		const double y = 1.0 - 2.0 * (double(i) + 0.5) / double(count), r = std::sqrt(1.0 - y * y), a = golden * double(i);
		const double size = double(radius);
		points.push_back({float(size * r * std::cos(a)), float(size * y), float(size * r * std::sin(a))});
	}
	std::vector<std::uint32_t> indices{0, 1, 2};
	return make_triangle_soup(std::move(points), std::move(indices));
}

// Points all on one plane: no hull has a volume there.
std::shared_ptr<const TriangleSoup> flat_model()
{
	std::vector<Vec3> points;
	for (int i = 0; i < 6; ++i)
		for (int j = 0; j < 6; ++j) points.push_back({float(i) * 0.2f, 0.0f, float(j) * 0.2f});
	return make_triangle_soup(std::move(points), {0, 1, 6});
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
	std::map<std::string, std::shared_ptr<const TriangleSoup>> models{
		{"floor.obj", floor_grid(20)}, {"cube.obj", cube()}, {"round.obj", round_model(400, 0.5f)}, {"flat.obj", flat_model()}};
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

// Milestone 12, fix F3: the shooter's water bottle made a hull of 366 half-edges, which Box3D refuses past 256; no body
// was made, the bottle hung in the air and only Box3D's line on stdout said so. Such a hull is now made with fewer
// corners; one Box3D refuses even so is an issue, which hosts list.
ENGINE_TEST(a_hull_with_more_edges_than_box3d_takes_is_made_with_fewer_corners)
{
	auto created = PhysicsWorld::create();
	ENGINE_REQUIRE(static_cast<bool>(created));
	PhysicsWorld& world = created.value();
	BodyDesc desc;
	desc.type = BodyType::Dynamic;
	auto made = world.create_body(desc);
	ENGINE_REQUIRE(static_cast<bool>(made));
	ColliderDesc round;
	round.shape = HullShape{round_model(400, 0.5f), {}, {1, 1, 1}};
	ENGINE_CHECK(static_cast<bool>(world.add_collider(made.value(), round)));
	ENGINE_CHECK(world.last_refusal().empty());
	round.shape = HullShape{flat_model(), {}, {1, 1, 1}};
	ENGINE_CHECK(!world.add_collider(made.value(), round));
	// Why, for hosts to say: the hull's own words, not a bare "invalid argument" (review of fix F3).
	ENGINE_CHECK(world.last_refusal().starts_with("Box3D cannot make a convex hull of its model's points, even with 16 corners"));
	// Another refusal of the same code is not blamed on a hull: a box with a negative half extent.
	ColliderDesc bad_box;
	bad_box.shape = BoxShape{{-1, 1, 1}, {}};
	ENGINE_CHECK(!world.add_collider(made.value(), bad_box));
	ENGINE_CHECK(world.last_refusal().empty());

	World w;
	ENGINE_CHECK(w.physics.issues().empty());
	Components ground;
	ground.colliders = {model_collider(ColliderShape::Mesh, "floor.obj")};
	w.add("Floor", at(0, 0, 0), ground);
	Components ball;
	ball.body = body(BodyKind::Dynamic);
	ball.colliders = {model_collider(ColliderShape::Hull, "round.obj")};
	const EntityId dropped = w.add("Round", at(0, 2, 0), ball);
	Components plate;
	plate.body = body(BodyKind::Dynamic);
	plate.colliders = {model_collider(ColliderShape::Hull, "flat.obj")};
	const EntityId flat = w.add("Flat", at(5, 2, 0), plate);
	w.ticks(240);
	ENGINE_CHECK(w.issue(dropped).empty());
	ENGINE_REQUIRE(w.physics.body_state(dropped).has_value());
	// Fell from 2 m and lies on the floor: a hull of a 0.5 m ball, its corners on the sphere.
	ENGINE_CHECK(double(w.position(dropped).y) > 0.4 && double(w.position(dropped).y) < 0.51);
	// The flat one has no body, and says why, in issues() as in diagnostics().
	ENGINE_CHECK(!w.physics.body_state(flat).has_value());
	ENGINE_CHECK(w.issue(flat).find("cannot make a convex hull") != std::string::npos);
	const auto issues = w.physics.issues();
	ENGINE_REQUIRE(issues.size() == 1);
	ENGINE_CHECK_EQ(issues.front().entity, flat);
	ENGINE_CHECK_EQ(issues.front().message, w.issue(flat));
	// The revision stands while the issues do, so a host reads them again only when they change.
	const auto revision = w.physics.issues_revision();
	ENGINE_CHECK(revision != 0);
	w.ticks(30);
	ENGINE_CHECK_EQ(w.physics.issues_revision(), revision);
	// Gone with its entity.
	ENGINE_REQUIRE(static_cast<bool>(w.bus.execute(context, w.bus.revision(), commands::DeleteEntity{flat})));
	w.ticks(1);
	ENGINE_CHECK(w.physics.issues().empty());
	ENGINE_CHECK(w.physics.issues_revision() != revision);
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

// Milestone 12, slice 1b: a mesh counts the shapes that use it, and destroying a body looks only at its own.
ENGINE_TEST(a_shared_mesh_is_freed_with_the_last_of_its_shapes)
{
	auto created = PhysicsWorld::create();
	ENGINE_REQUIRE(static_cast<bool>(created));
	PhysicsWorld& world = created.value();
	auto soup = floor_grid(4);
	const std::weak_ptr<const TriangleSoup> watched = soup;
	const auto collider = [&](Pose pose, float scale) {
		ColliderDesc c;
		c.shape = MeshShape{soup, pose, {scale, scale, scale}};
		return c;
	};
	const Pose aside{{3, 0, 0}, {}};
	const auto body = [&] {
		BodyDesc still;
		still.type = BodyType::Static;
		auto made = world.create_body(still);
		ENGINE_REQUIRE(static_cast<bool>(made));
		return made.value();
	};
	const auto add = [&](BodyHandle to, const ColliderDesc& c) {
		auto made = world.add_collider(to, c);
		ENGINE_REQUIRE(static_cast<bool>(made));
		return made.value();
	};
	const auto one = body(), two = body(), three = body();
	// Two shapes of one mesh on a body, with another shape between them, and a second mesh of the same model at another pose.
	add(one, collider({}, 1));
	ColliderDesc ball;
	ball.shape = SphereShape{0.5f, {}};
	add(one, ball);
	add(one, collider({}, 2));
	add(two, collider({}, 1));
	const auto moved = add(two, collider(aside, 1));
	add(three, collider(aside, 1));
	add(three, ball);
	soup.reset();
	ENGINE_CHECK_EQ(watched.use_count(), 2L); // Two meshes, however many shapes.
	ENGINE_CHECK(world.destroy_body(one) == PhysicsError::None);
	ENGINE_CHECK_EQ(watched.use_count(), 2L);
	ENGINE_CHECK(world.destroy_collider(moved) == PhysicsError::None);
	ENGINE_CHECK_EQ(watched.use_count(), 2L);
	ENGINE_CHECK(world.destroy_body(two) == PhysicsError::None);
	ENGINE_CHECK_EQ(watched.use_count(), 1L);
	// The one left still holds a ray up.
	ENGINE_CHECK(world.cast_ray({3.5f, 5, 0.7f}, {0, -10, 0}).hit);
	ENGINE_CHECK(world.destroy_body(three) == PhysicsError::None);
	ENGINE_CHECK(watched.expired());
}

ENGINE_TEST(destroying_twenty_thousand_mesh_bodies_costs_their_number)
{
	auto created = PhysicsWorld::create();
	ENGINE_REQUIRE(static_cast<bool>(created));
	PhysicsWorld& world = created.value();
	auto soup = floor_grid(4);
	const std::weak_ptr<const TriangleSoup> watched = soup;
	ColliderDesc mesh;
	mesh.shape = MeshShape{soup, {}, {1, 1, 1}};
	soup.reset();
	const auto fill = [&](int count) {
		std::vector<BodyHandle> bodies;
		for (int i = 0; i < count; ++i) {
			BodyDesc still;
			still.type = BodyType::Static;
			still.pose.position = {10.0f * float(i % 142), 0, 10.0f * float(i / 142)};
			auto body = world.create_body(still);
			ENGINE_REQUIRE(static_cast<bool>(body) && static_cast<bool>(world.add_collider(body.value(), mesh)));
			bodies.push_back(body.value());
		}
		return bodies;
	};
	const auto bodies = fill(20'000);
	mesh = {};
	const auto began = std::chrono::steady_clock::now();
	for (const BodyHandle body : bodies) ENGINE_CHECK(world.destroy_body(body) == PhysicsError::None);
	const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
	ENGINE_CHECK(watched.expired());
	std::cout << "20000 mesh bodies destroyed one by one in " << took << " ms\n";
#ifdef NDEBUG
	ENGINE_CHECK(took < 100); // 400 ms on a 5800X with the code before slice 1b, which searched every mesh's users.
#endif
}
