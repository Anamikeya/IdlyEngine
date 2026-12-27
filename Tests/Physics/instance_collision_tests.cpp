// Milestone 12, slice 4: the placements of instance sets collide. Real scenes, commands and Box3D worlds, no window. What
// a bridge that followed a set's edits has is compared with a bridge made afresh.

#include "engine/physics/scene_physics.h"
#include "engine/test/test.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <map>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

using namespace engine::physics;
namespace commands = engine::commands;
using engine::BodyKind;
using engine::BuiltinMesh;
using engine::ColliderComponent;
using engine::ColliderShape;
using engine::Components;
using engine::EntityId;
using engine::InstanceCollision;
using engine::InstanceList;
using engine::InstancesComponent;
using engine::MeshComponent;
using engine::RigidBodyComponent;
using engine::Transform;

namespace {

Transform at(double x, double y, double z, double sx = 1, double sy = 1, double sz = 1)
{
	Transform t;
	t.position = {x, y, z};
	t.scale = {sx, sy, sz};
	return t;
}

Transform turned(Transform t, double degrees)
{
	const double a = degrees * std::numbers::pi / 360;
	t.rotation = {0, std::sin(a), 0, std::cos(a)};
	return t;
}

// `count` placements 2 m apart along x, from 0.
std::vector<Transform> row(int count)
{
	std::vector<Transform> out;
	for (int i = 0; i < count; ++i) out.push_back(at(2.0 * i, 0, 0));
	return out;
}

using Models = std::map<std::string, std::shared_ptr<const TriangleSoup>>;

// A wedge: a 2 x 2 m floor at y = 0 that rises to 1 m along the edge x = 1. Its box is full where it is not: above x = -1.
std::shared_ptr<const TriangleSoup> wedge()
{
	return make_triangle_soup({{-1, 0, -1}, {1, 0, -1}, {1, 0, 1}, {-1, 0, 1}, {1, 1, -1}, {1, 1, 1}},
		{0, 1, 2, 0, 2, 3, 0, 3, 5, 0, 5, 4, 1, 4, 5, 1, 5, 2, 0, 4, 1, 3, 2, 5});
}

// Two flat roofs at y = 1 with a gap between x = -0.5 and 0.5: its hull closes the gap, its triangles do not.
std::shared_ptr<const TriangleSoup> gap()
{
	return make_triangle_soup({{-1, 1, -1}, {-0.5f, 1, -1}, {-0.5f, 1, 1}, {-1, 1, 1}, {0.5f, 1, -1}, {1, 1, -1}, {1, 1, 1}, {0.5f, 1, 1},
								  {-1, 0, 0}, {-0.9f, 0, 0}, {-1, 0, 0.1f}},
		{0, 2, 1, 0, 3, 2, 4, 6, 5, 4, 7, 6, 8, 9, 10});
}

struct World {
	engine::Scene scene;
	commands::CommandBus editor{scene};
	commands::CommandBus runtime{scene, 0};
	commands::Context context{"test", 3};
	Models models{{"wedge.obj", wedge()}, {"gap.obj", gap()}};
	std::optional<ScenePhysics> physics;

	World() { physics.emplace(make()); }

	ScenePhysics make() const
	{
		auto made = ScenePhysics::create();
		ENGINE_REQUIRE(static_cast<bool>(made));
		made.value().set_geometry_source([this](const engine::AssetRef& ref, std::string& problem) -> std::shared_ptr<const TriangleSoup> {
			const auto found = models.find(ref.path);
			if (found != models.end()) return found->second;
			problem = "no such model";
			return nullptr;
		});
		return std::move(made.value());
	}

	bool run(commands::Command command) { return static_cast<bool>(editor.execute(context, editor.revision(), command)); }

	EntityId create(const char* name, Transform t, Components c, EntityId parent = 0)
	{
		auto made = editor.execute(context, editor.revision(), commands::Command(commands::CreateEntity{name, t, parent, 0, std::move(c)}));
		ENGINE_REQUIRE(static_cast<bool>(made));
		return made.value().created.front();
	}

	EntityId set(InstanceCollision collide, const std::vector<Transform>& placements, Transform t = {}, const std::string& model = {},
		BuiltinMesh mesh = BuiltinMesh::Cube, EntityId parent = 0)
	{
		Components c;
		c.mesh = MeshComponent{};
		c.mesh->mesh = mesh;
		if (!model.empty()) c.mesh->mesh_asset = engine::AssetRef{0x55, model};
		c.instances = InstancesComponent{collide, true, InstanceList(placements)};
		return create("set", t, std::move(c), parent);
	}

	EntityId crate(Transform t, double half = 0.25)
	{
		Components c;
		c.body = RigidBodyComponent{};
		c.body->kind = BodyKind::Dynamic;
		ColliderComponent box;
		box.half_extents = {half, half, half};
		c.colliders = {box};
		return create("crate", t, std::move(c));
	}

	void sync() { ENGINE_REQUIRE(static_cast<bool>(physics->sync(scene))); }
	TickReport tick()
	{
		const auto report = physics->fixed_update(physics->config().fixed_timestep, scene, runtime, context);
		ENGINE_REQUIRE(static_cast<bool>(report));
		return report.value();
	}
	void ticks(int n)
	{
		for (int i = 0; i < n; ++i) tick();
	}
	// What a ray straight down over (x, z) meets, by height; -100 for nothing.
	float top(double x, double z) const { return top_of(*physics, x, z); }
	static float top_of(const ScenePhysics& p, double x, double z)
	{
		const auto hit = p.raycast({float(x), 50, float(z)}, {0, -1, 0}, 100);
		return hit ? hit->point.y : -100.0f;
	}
	std::string issue() const
	{
		const auto issues = physics->issues();
		return issues.empty() ? std::string() : issues.front().message;
	}
};

// The same bodies' outlines, counts, issues and answers to rays as a bridge that never saw an edit.
void check_like_fresh(const World& w)
{
	ScenePhysics fresh = w.make();
	ENGINE_REQUIRE(static_cast<bool>(fresh.sync(w.scene)));
	const auto a = w.physics->diagnostics(), b = fresh.diagnostics();
	ENGINE_CHECK_EQ(a.instance_sets, b.instance_sets);
	ENGINE_CHECK_EQ(a.instance_bodies, b.instance_bodies);
	ENGINE_CHECK_EQ(a.instance_pieces, b.instance_pieces);
	ENGINE_CHECK_EQ(a.world.body_count, b.world.body_count);
	ENGINE_CHECK_EQ(a.world.collider_count, b.world.collider_count);
	ENGINE_CHECK_EQ(w.physics->body_count(), a.world.body_count);
	ENGINE_REQUIRE(a.issues.size() == b.issues.size());
	for (std::size_t i = 0; i < a.issues.size(); ++i) {
		ENGINE_CHECK_EQ(a.issues[i].entity, b.issues[i].entity);
		ENGINE_CHECK_EQ(a.issues[i].message, b.issues[i].message);
	}
	const auto lines = w.physics->debug_geometry().lines, expected = fresh.debug_geometry().lines;
	ENGINE_REQUIRE(lines.size() == expected.size());
	for (std::size_t i = 0; i < lines.size(); ++i) {
		ENGINE_REQUIRE(lines[i].entity == expected[i].entity);
		ENGINE_CHECK_NEAR(lines[i].a.x, expected[i].a.x, 1e-3);
		ENGINE_CHECK_NEAR(lines[i].a.y, expected[i].a.y, 1e-3);
		ENGINE_CHECK_NEAR(lines[i].a.z, expected[i].a.z, 1e-3);
	}
	// The world itself, not only what the bridge wrote down.
	for (double x = -11.3; x < 12; x += 1.7) {
		for (double z = -11.1; z < 12; z += 1.7) {
			ENGINE_CHECK_NEAR(w.top(x, z), World::top_of(fresh, x, z), 1e-3);
		}
	}
}

double ms_of(const auto& work)
{
	const auto began = std::chrono::steady_clock::now();
	work();
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
}

double median_of(std::vector<double> values)
{
	std::sort(values.begin(), values.end());
	return values[values.size() / 2];
}

} // namespace

ENGINE_TEST(a_set_collides_with_a_body_a_tile)
{
	World w;
	const EntityId set = w.set(InstanceCollision::Box, row(300), at(0, 1, 0));
	w.sync();
	const auto d = w.physics->diagnostics();
	ENGINE_CHECK_EQ(d.instance_sets, std::size_t(1));
	ENGINE_CHECK_EQ(d.instance_bodies, std::size_t(3)); // 128, 128 and 44.
	ENGINE_CHECK_EQ(d.instance_pieces, std::size_t(300));
	ENGINE_CHECK_EQ(d.world.collider_count, 300);
	ENGINE_CHECK_EQ(d.authored_entities, std::size_t(0));
	ENGINE_CHECK(d.issues.empty());

	for (const int i : {0, 127, 128, 299}) {
		const auto hit = w.physics->raycast({float(2 * i), 5, 0}, {0, -1, 0}, 100);
		ENGINE_REQUIRE(hit.has_value());
		ENGINE_CHECK_EQ(hit->entity, set);
		ENGINE_CHECK_NEAR(hit->point.y, 1.5, 1e-5);
	}
	ENGINE_CHECK_EQ(w.top(1, 0), -100.0f); // Between two.
	// All of the set is left out, whichever body a piece is on; so is it for a sphere and a mover.
	for (const float x : {0.0f, 598.0f}) {
		ENGINE_CHECK(!w.physics->raycast({x, 5, 0}, {0, -1, 0}, 100, {.ignore = set}).has_value());
		ENGINE_CHECK(w.physics->cast_sphere({x, 5, 0}, 0.2f, {0, -9, 0}).has_value());
		ENGINE_CHECK(!w.physics->cast_sphere({x, 5, 0}, 0.2f, {0, -9, 0}, {.ignore = set}).has_value());
		const MoverCapsule capsule{{0, 0, 0}, {0, 1, 0}, 0.3f};
		ENGINE_CHECK(w.physics->cast_mover({x, 5, 0}, capsule, {0, -9, 0}) < 1.0f);
		ENGINE_CHECK_EQ(w.physics->cast_mover({x, 5, 0}, capsule, {0, -9, 0}, {.ignore = set}), 1.0f);
		MoverPlane planes[4];
		ENGINE_REQUIRE(w.physics->collide_mover({x, 1.7f, 0}, capsule, {}, planes) > 0);
		ENGINE_CHECK_EQ(planes[0].user_key, std::uint64_t(set));
		ENGINE_CHECK_EQ(w.physics->collide_mover({x, 1.7f, 0}, capsule, {.ignore = set}, planes), std::size_t(0));
	}
	// Nothing changed, nothing done.
	ENGINE_CHECK_EQ(w.tick().rebuilt, std::size_t(0));
	ENGINE_CHECK_EQ(w.tick().scene_updates, std::size_t(0));

	ENGINE_REQUIRE(w.run(commands::DeleteEntity{set}));
	w.sync();
	ENGINE_CHECK_EQ(w.physics->diagnostics().world.body_count, 0);
	ENGINE_CHECK(static_cast<bool>(w.editor.undo(w.context, w.editor.revision())));
	w.sync();
	ENGINE_CHECK_EQ(w.physics->diagnostics().instance_pieces, std::size_t(300));
}

ENGINE_TEST(a_change_to_one_instance_builds_only_its_tile_anew)
{
	World w;
	const EntityId set = w.set(InstanceCollision::Box, row(1000));
	w.sync();
	ENGINE_REQUIRE(w.run(commands::SetInstanceTransforms{set, {500}, {at(1000, 3, 0)}}));
	ENGINE_CHECK_EQ(w.tick().rebuilt, std::size_t(1));
	ENGINE_CHECK_NEAR(w.top(1000, 0), 3.5, 1e-4);
	ENGINE_CHECK_EQ(w.tick().rebuilt, std::size_t(0));
	ENGINE_REQUIRE(static_cast<bool>(w.editor.undo(w.context, w.editor.revision())));
	ENGINE_CHECK_EQ(w.tick().rebuilt, std::size_t(1));
	ENGINE_CHECK_NEAR(w.top(1000, 0), 0.5, 1e-4);

	ENGINE_REQUIRE(w.run(commands::RemoveInstances{set, {3}}));
	ENGINE_CHECK_EQ(w.tick().rebuilt, std::size_t(1)); // Every later index moves down; no other piece does.
	ENGINE_CHECK_EQ(w.top(6, 0), -100.0f);
	ENGINE_REQUIRE(w.run(commands::AddInstances{set, {at(6, 1, 0)}}));
	ENGINE_CHECK(w.tick().rebuilt <= 1);
	ENGINE_CHECK_NEAR(w.top(6, 0), 1.5, 1e-4);
	ENGINE_CHECK_EQ(w.physics->diagnostics().instance_pieces, std::size_t(1000));

	// Another entity's edit, or the set's shadows, is none of its business.
	const EntityId other = w.crate(at(0, 9, 0));
	ENGINE_CHECK_EQ(w.tick().rebuilt, std::size_t(1)); // The crate.
	ENGINE_REQUIRE(w.run(commands::RenameEntity{other, "box"}));
	auto instances = *w.scene.inspect(set)->components.instances;
	instances.cast_shadows = false;
	ENGINE_REQUIRE(w.run(commands::SetInstances{set, instances}));
	ENGINE_CHECK_EQ(w.tick().rebuilt, std::size_t(0));
	// A collision kind is the whole set's.
	instances.collide = InstanceCollision::None;
	ENGINE_REQUIRE(w.run(commands::SetInstances{set, instances}));
	w.tick();
	ENGINE_CHECK_EQ(w.physics->diagnostics().instance_sets, std::size_t(0));
	ENGINE_CHECK_EQ(w.physics->diagnostics().world.body_count, 1);
}

ENGINE_TEST(each_kind_of_collision_is_the_shape_it_names)
{
	// The wedge's box is 1 m high all over, its hull rises towards +x.
	{
		World w;
		w.set(InstanceCollision::Box, {at(0, 0, 0)}, {}, "wedge.obj");
		w.sync();
		ENGINE_CHECK_NEAR(w.top(-0.5, 0), 1.0, 1e-4);
		ENGINE_CHECK_NEAR(w.top(0.5, 0), 1.0, 1e-4);
	}
	{
		World w;
		w.set(InstanceCollision::Hull, {at(0, 0, 0), turned(at(10, 0, 0), 180), at(20, 0, 0, -1), at(30, 1, 0, 2, 3, 1)}, {}, "wedge.obj");
		w.sync();
		ENGINE_CHECK(w.issue().empty());
		ENGINE_CHECK_NEAR(w.top(-0.5, 0), 0.25, 1e-2);
		ENGINE_CHECK_NEAR(w.top(0.5, 0), 0.75, 1e-2);
		ENGINE_CHECK_NEAR(w.top(9.5, 0), 0.75, 1e-2);  // Turned about.
		ENGINE_CHECK_NEAR(w.top(19.5, 0), 0.75, 1e-2); // Mirrored.
		ENGINE_CHECK_NEAR(w.top(31, 0), 1 + 3 * 0.75, 1e-2);
		ENGINE_CHECK_NEAR(w.top(29, 0), 1 + 3 * 0.25, 1e-2);
		ENGINE_CHECK_EQ(w.physics->diagnostics().hulls_made, std::uint64_t(1));
		ENGINE_CHECK_EQ(w.physics->diagnostics().instance_bodies, std::size_t(1));
	}
	{
		World w;
		w.set(InstanceCollision::Hull, {at(0, 0, 0)}, {}, "gap.obj");
		w.set(InstanceCollision::Mesh, {at(10, 0, 0), turned(at(20, 2, 0, 2, 2, 1), 90), at(30, 0, 0)}, {}, "gap.obj");
		w.sync();
		ENGINE_CHECK(w.issue().empty());
		ENGINE_CHECK_NEAR(w.top(0, 0), 1.0, 1e-2); // The hull closes the gap...
		ENGINE_CHECK_EQ(w.top(10, 0), -100.0f);    // ...the triangles leave it open...
		ENGINE_CHECK_NEAR(w.top(10.75, 0), 1.0, 1e-3);
		ENGINE_CHECK_EQ(w.top(20, 0.9), -100.0f);  // ...along z once turned, twice as wide...
		ENGINE_CHECK_NEAR(w.top(20, 1.5), 4.0, 1e-3); // ...and twice as high.
		ENGINE_CHECK_EQ(w.physics->diagnostics().instance_bodies, std::size_t(4)); // A mesh piece has a body of its own.
	}
	{
		World w;
		w.set(InstanceCollision::Hull, {at(0, 0, 0, 2, 2, 2)}, {}, {}, BuiltinMesh::Sphere);
		w.set(InstanceCollision::Box, {at(5, 0, 0)}, {}, {}, BuiltinMesh::Sphere);
		w.set(InstanceCollision::Box, {at(10, 0, 0, 4, 1, 4)}, {}, {}, BuiltinMesh::Plane);
		w.sync();
		ENGINE_CHECK_NEAR(w.top(0, 0), 1.0, 1e-3);
		ENGINE_CHECK_EQ(w.top(0.9, 0.9), -100.0f);
		ENGINE_CHECK_NEAR(w.top(5.45, 0.45), 0.5, 1e-3);
		ENGINE_CHECK_NEAR(w.top(11.9, 1.9), 0.0, 1e-3);
	}
	{
		World w; // The set's own place, turn and stretch, on a turned piece where nothing shears.
		w.set(InstanceCollision::Box, {turned(at(1, 0, 0, 1, 1, 3), 90)}, turned(at(5, 0, 0, 2, 1, 1), 90));
		w.sync();
		ENGINE_CHECK(w.issue().empty());
		// The piece: 3 along the set's x, doubled to 6, at x = 2; the set turns that x to -z.
		ENGINE_CHECK_NEAR(w.top(5, -4.9), 0.5, 1e-4);
		ENGINE_CHECK_NEAR(w.top(5, 0.9), 0.5, 1e-4);
		ENGINE_CHECK_EQ(w.top(5, 1.1), -100.0f);
		ENGINE_CHECK_EQ(w.top(5.6, -2), -100.0f);
	}
}

ENGINE_TEST(a_piece_that_cannot_collide_is_named_and_leaves_the_others)
{
	World w;
	const EntityId mesh = w.set(InstanceCollision::Mesh, {at(0, 0, 0), at(3, 0, 0), at(6, 0, 0)}, at(0, 0, 0, -1), "gap.obj");
	w.sync();
	ENGINE_CHECK_EQ(w.issue(), std::string("3 of 3 instances do not collide: instance 0: a mesh cannot be mirrored: collide by hull or box"));
	ENGINE_CHECK_EQ(w.physics->diagnostics().world.body_count, 0);
	ENGINE_REQUIRE(w.run(commands::SetTransform{mesh, {}}));
	w.sync();
	ENGINE_CHECK(w.issue().empty());
	ENGINE_CHECK_EQ(w.physics->diagnostics().instance_pieces, std::size_t(3));
	ENGINE_REQUIRE(w.run(commands::DeleteEntity{mesh}));

	// A stretched set shears what is turned in it, and nothing else.
	auto placements = row(200);
	placements[150] = turned(placements[150], 45);
	const EntityId stretched = w.set(InstanceCollision::Box, placements, at(0, 0, 0, 3, 1, 1));
	w.sync();
	ENGINE_CHECK_EQ(w.issue(), std::string("1 of 200 instances does not collide: instance 150: the set's scale shears it, or its size is 0"));
	ENGINE_CHECK_EQ(w.physics->diagnostics().instance_pieces, std::size_t(199));
	const auto revision = w.physics->issues_revision();
	ENGINE_REQUIRE(w.run(commands::RemoveInstances{stretched, {0}}));
	w.sync();
	ENGINE_CHECK_EQ(w.issue(), std::string("1 of 199 instances does not collide: instance 149: the set's scale shears it, or its size is 0"));
	ENGINE_CHECK(w.physics->issues_revision() != revision);
	ENGINE_REQUIRE(w.run(commands::DeleteEntity{stretched}));

	w.set(InstanceCollision::Hull, {at(0, 0, 0, 1, 2, 1), at(4, 0, 0)}, {}, {}, BuiltinMesh::Sphere);
	w.sync();
	ENGINE_CHECK_EQ(w.issue(), std::string("1 of 2 instances does not collide: instance 0: a ball needs the same scale along every axis: collide by box"));
	ENGINE_CHECK_NEAR(w.top(4, 0), 0.5, 1e-3);
	w.set(InstanceCollision::Box, {at(8, 0, 0)}, {}, "missing.obj");
	w.sync();
	const auto issues = w.physics->issues();
	ENGINE_REQUIRE(issues.size() == 2);
	ENGINE_CHECK_EQ(issues[1].message, std::string("instances do not collide: 'missing.obj': no such model"));
}

ENGINE_TEST(pieces_of_a_set_that_moves_do_not_collide)
{
	World w;
	Components lift;
	lift.body = RigidBodyComponent{};
	lift.body->kind = BodyKind::Kinematic;
	const EntityId parent = w.create("lift", {}, lift);
	const EntityId middle = w.create("middle", {}, {}, parent);
	const EntityId set = w.set(InstanceCollision::Box, row(5), {}, {}, BuiltinMesh::Cube, middle);
	w.sync();
	ENGINE_CHECK(w.issue().find("under an entity whose body moves") != std::string::npos);
	ENGINE_CHECK_EQ(w.physics->diagnostics().instance_bodies, std::size_t(0));
	auto body = *lift.body;
	body.kind = BodyKind::Static;
	ENGINE_REQUIRE(w.run(commands::SetRigidBody{parent, body}));
	w.sync();
	ENGINE_CHECK(w.issue().empty());
	ENGINE_CHECK_EQ(w.physics->diagnostics().instance_pieces, std::size_t(5));
	body.kind = BodyKind::Dynamic;
	ENGINE_REQUIRE(w.run(commands::SetRigidBody{set, body}));
	w.sync();
	ENGINE_CHECK(w.issue().find("has a body that moves") != std::string::npos);
	ENGINE_CHECK_EQ(w.physics->diagnostics().instance_bodies, std::size_t(0));
	ENGINE_REQUIRE(w.run(commands::SetRigidBody{set, std::nullopt}));
	w.sync();
	check_like_fresh(w);
}

ENGINE_TEST(crates_rest_on_pieces_and_fall_when_those_go)
{
	for (const auto collide : {InstanceCollision::Box, InstanceCollision::Hull, InstanceCollision::Mesh}) {
		World w;
		const std::string model = collide == InstanceCollision::Box ? "" : "gap.obj";
		const double height = model.empty() ? 0.5 : 1.0, off = model.empty() ? 0.0 : 0.75;
		const EntityId set = w.set(collide, {at(0, 0, 0), at(4, 0, 0), at(8, 0, 0)}, {}, model);
		std::vector<EntityId> crates;
		for (int i = 0; i < 3; ++i) crates.push_back(w.crate(at(4.0 * i + off, height + 0.2, 0), 0.2));
		w.physics->set_simulation_enabled(true);
		w.ticks(180);
		const auto y = [&](int i) { return w.physics->body_state(crates[std::size_t(i)])->pose.position.y; };
		for (int i = 0; i < 3; ++i) {
			ENGINE_CHECK_NEAR(y(i), height + 0.2, 0.02);
			ENGINE_CHECK(!w.physics->body_state(crates[std::size_t(i)])->awake);
		}
		// The first piece goes and the second is lowered; the third crate stays.
		ENGINE_REQUIRE(w.run(commands::SetInstanceTransforms{set, {1}, {at(4, -1, 0)}}));
		ENGINE_REQUIRE(w.run(commands::RemoveInstances{set, {0}}));
		w.ticks(120);
		ENGINE_CHECK(y(0) < -5);
		ENGINE_CHECK_NEAR(y(1), height - 0.8, 0.02);
		ENGINE_CHECK_NEAR(y(2), height + 0.2, 0.02);
		// The whole set sinks by 1 m, and then the scene is put back as Stop does.
		w.ticks(60);
		ENGINE_CHECK(!w.physics->body_state(crates[2])->awake);
		ENGINE_REQUIRE(w.run(commands::SetTransform{set, at(0, -1, 0)}));
		w.ticks(120);
		ENGINE_CHECK_NEAR(y(2), height - 0.8, 0.02);
		ENGINE_REQUIRE(static_cast<bool>(w.physics->reset_simulation(w.scene)));
		check_like_fresh(w);
	}
}

ENGINE_TEST(a_set_moved_while_the_world_stands_still_is_right_when_it_runs_and_when_it_is_asked)
{
	for (const auto collide : {InstanceCollision::Box, InstanceCollision::Mesh}) {
		World w;
		const bool mesh = collide == InstanceCollision::Mesh;
		const double height = mesh ? 1.0 : 0.5, off = mesh ? 0.75 : 0.0;
		const EntityId set = w.set(collide, {at(0, 0, 0), at(4, 0, 0)}, {}, mesh ? "gap.obj" : "");
		const EntityId crate = w.crate(at(off, height + 0.2, 0), 0.2);
		w.physics->set_simulation_enabled(true);
		w.ticks(180);
		ENGINE_REQUIRE(!w.physics->body_state(crate)->awake);
		// Paused, the set is lowered. Nothing is built, and every kind of query finds it where it is.
		w.physics->set_simulation_enabled(false);
		ENGINE_REQUIRE(w.run(commands::SetTransform{set, at(0, -1, 0)}));
		const auto report = w.tick();
		ENGINE_CHECK_EQ(report.rebuilt, std::size_t(0));
		ENGINE_CHECK_EQ(report.scene_updates, std::size_t(1));
		const float x = float(4 + off);
		ENGINE_CHECK_NEAR(w.top(double(x), 0), height - 1, 1e-3);
		ENGINE_REQUIRE(w.run(commands::SetTransform{set, at(0, -2, 0)}));
		w.tick();
		ENGINE_CHECK_NEAR(w.physics->cast_sphere({x, 5, 0}, 0.1f, {0, -20, 0})->point.y, height - 2, 1e-2);
		ENGINE_REQUIRE(w.run(commands::SetTransform{set, at(0, -3, 0)}));
		w.tick();
		const MoverCapsule capsule{{0, 0, 0}, {0, 1, 0}, 0.1f};
		ENGINE_CHECK_NEAR(5 - 20 * w.physics->cast_mover({x, 5, 0}, capsule, {0, -20, 0}), height - 3 + 0.1, 0.03);
		ENGINE_REQUIRE(w.run(commands::SetTransform{set, at(0, -1, 0)}));
		w.tick();
		MoverPlane planes[4];
		ENGINE_CHECK(w.physics->collide_mover({x, float(height) - 0.95f, 0}, capsule, {}, planes) > 0);
		check_like_fresh(w);
		// The crate slept on it, and falls once the world runs.
		w.physics->set_simulation_enabled(true);
		w.ticks(120);
		ENGINE_CHECK_NEAR(w.physics->body_state(crate)->pose.position.y, height - 0.8, 0.02);
	}
}

ENGINE_TEST(how_a_list_is_cut_into_blocks_changes_nothing_that_falls)
{
	// The same placements, made at once and with one too many that is removed, give lists cut elsewhere.
	const auto run = [](bool pieced) {
		World w;
		std::vector<Transform> floor;
		for (int x = 0; x < 20; ++x)
			for (int z = 0; z < 20; ++z) floor.push_back(turned(at(x * 0.9, 0.02 * ((x * 7 + z * 3) % 5), z * 0.9), 10 * x));
		EntityId set;
		if (!pieced) {
			set = w.set(InstanceCollision::Box, floor, at(-9, 0, -9));
		} else {
			std::vector<Transform> start = floor;
			start.insert(start.begin() + 30, at(500, 0, 0));
			set = w.set(InstanceCollision::Box, start, at(-9, 0, -9));
			ENGINE_REQUIRE(w.run(commands::RemoveInstances{set, {30}}));
		}
		const auto placements = w.scene.inspect(set)->components.instances->placements;
		ENGINE_REQUIRE((placements == InstanceList(floor)));
		std::vector<std::size_t> cuts;
		placements.for_each_block([&](std::size_t first, const auto&) { cuts.push_back(first); });
		std::vector<EntityId> crates;
		for (int i = 0; i < 40; ++i) crates.push_back(w.crate(turned(at(-6 + 1.5 * (i % 8), 1.5 + 0.7 * (i / 8), -4 + 1.7 * (i / 8)), 7 * i)));
		w.physics->set_simulation_enabled(true);
		w.ticks(240);
		std::vector<Transform> out;
		for (const EntityId id : crates) out.push_back(w.scene.inspect(id)->transform);
		return std::pair{out, cuts};
	};
	const auto whole = run(false), again = run(false), pieced = run(true);
	ENGINE_CHECK((whole.second != pieced.second));
	ENGINE_CHECK((whole.first == again.first));
	ENGINE_CHECK((whole.first == pieced.first));
}

// Sets, their parents, their models and their placements edited at random, undone, redone and given up, checked against a
// bridge made afresh; once in an editor's still world and once in one that runs, with crates about.
ENGINE_TEST(following_random_edits_of_sets_gives_what_a_fresh_bridge_builds)
{
	for (const bool running : {false, true}) {
		World w;
		std::uint32_t state = running ? 4242u : 99u;
		const auto roll = [&](std::size_t n) {
			state = state * 1664525u + 1013904223u;
			return std::size_t(state >> 16) % n;
		};
		const auto random_place = [&] {
			static constexpr double sizes[] = {1, 1, 1, 0.5, 2, -1};
			const double s = sizes[roll(6)];
			// Into variables, in MSVC's order: within one call's arguments each compiler chooses its own.
			const double sy = roll(4) == 0 ? 2 : std::abs(s);
			const double z = double(roll(20)) - 10, y = double(roll(6)) - 3, x = double(roll(20)) - 10;
			Transform t = at(x, y, z, s, sy, std::abs(s));
			return roll(2) ? turned(t, 45.0 * double(roll(8))) : t;
		};
		const auto places = [&](std::size_t n) {
			std::vector<Transform> out;
			for (std::size_t i = 0; i < n; ++i) out.push_back(random_place());
			return out;
		};
		// Mesh placements must not be mirrored; the scene says so, and those commands are then refused.
		const auto kind = [&] { return static_cast<InstanceCollision>(roll(4)); };
		const EntityId parent = w.create("parent", {}, {});
		std::vector<EntityId> sets;
		for (int i = 0; i < 3; ++i) sets.push_back(w.set(InstanceCollision::Box, places(150 + roll(150)), {}, i == 0 ? "" : "wedge.obj"));
		if (running) {
			for (int i = 0; i < 6; ++i) w.crate(at(3.0 * i - 8, 6, 0));
			w.physics->set_simulation_enabled(true);
		}
		int accepted = 0, whole = 0, partly = 0;
		for (int step = 0; step < 160; ++step) {
			for (std::size_t edits = 1 + roll(3); edits > 0; --edits) {
				const EntityId id = sets[roll(sets.size())];
				const auto record = w.scene.inspect(id);
				const std::size_t count = record && record->components.instances ? record->components.instances->placements.size() : 0;
				bool done = false;
				switch (roll(11)) {
				case 0: done = w.run(commands::AddInstances{id, places(1 + roll(40))}); break;
				case 1:
				case 2:
					if (count > 40) {
						std::vector<std::uint32_t> gone;
						for (std::size_t n = 1 + roll(20), i = roll(count); n > 0 && i < count; --n, i += 1 + roll(3)) gone.push_back(std::uint32_t(i));
						done = w.run(commands::RemoveInstances{id, gone});
					}
					break;
				case 3:
				case 4:
					if (count > 0) done = w.run(commands::SetInstanceTransforms{id, {std::uint32_t(roll(count))}, {random_place()}});
					break;
				case 5: done = w.run(commands::SetTransform{id, random_place()}); break;
				case 6: done = w.run(commands::SetTransform{parent, random_place()}); break;
				case 7: done = w.run(commands::SetParent{id, roll(2) ? parent : EntityId(0)}); break;
				case 8:
					if (record && record->components.instances) {
						auto instances = *record->components.instances;
						instances.collide = kind();
						done = w.run(commands::SetInstances{id, instances});
					}
					break;
				case 9:
					if (roll(2)) {
						done = static_cast<bool>(w.editor.undo(w.context, w.editor.revision()));
					} else {
						done = static_cast<bool>(w.editor.redo(w.context, w.editor.revision()));
					}
					break;
				default:
					if (roll(3) == 0) {
						done = w.run(commands::DeleteEntity{id}) && static_cast<bool>(w.editor.undo(w.context, w.editor.revision()));
					} else {
						std::optional<RigidBodyComponent> body;
						if (roll(3) == 0) {
							body.emplace();
							body->kind = BodyKind::Kinematic;
						}
						done = w.run(commands::SetRigidBody{parent, body});
					}
				}
				accepted += done;
			}
			const auto report = w.tick();
			whole += report.scene_updates > 0;
			partly += report.rebuilt > 0;
			check_like_fresh(w);
			ENGINE_CHECK_EQ(w.tick().rebuilt, std::size_t(0));
		}
		std::cout << (running ? "running: " : "still: ") << accepted << " edits, " << whole << " ticks that moved a set whole, " << partly << " that built\n";
		ENGINE_CHECK(accepted > 160 && partly > 60 && (running || whole > 5));
	}
}

ENGINE_TEST(a_hull_is_made_once_for_all_colliders_that_share_it)
{
	World w;
	const auto hull = [&](double x, double scale) {
		Components c;
		ColliderComponent collider;
		collider.shape = ColliderShape::Hull;
		collider.model = engine::AssetRef{0x55, "wedge.obj"};
		c.colliders = {collider};
		return w.create("wedge", at(x, 0, 0, scale, scale, scale), c);
	};
	for (int i = 0; i < 50; ++i) hull(3.0 * i, 1);
	w.sync();
	ENGINE_CHECK_EQ(w.physics->diagnostics().hulls_made, std::uint64_t(1));
	const EntityId twice = hull(200, 2);
	w.sync();
	ENGINE_CHECK_EQ(w.physics->diagnostics().hulls_made, std::uint64_t(2));
	ENGINE_CHECK_NEAR(w.top(201, 0), 1.5, 1e-2);
	ENGINE_CHECK_NEAR(w.top(147.5, 0), 0.75, 1e-2);
	ENGINE_REQUIRE(static_cast<bool>(w.physics->reset_simulation(w.scene)));
	ENGINE_CHECK_EQ(w.physics->diagnostics().hulls_made, std::uint64_t(2));
	// Another model at the address of one that is gone has a hull of its own.
	TriangleSoup memory;
	const auto in_memory = [&](float high) {
		memory = *make_triangle_soup({{-1, 0, -1}, {1, 0, -1}, {1, 0, 1}, {-1, 0, 1}, {1, high, -1}, {1, high, 1}},
			{0, 1, 2, 0, 2, 3, 0, 3, 5, 0, 5, 4, 1, 4, 5, 1, 5, 2, 0, 4, 1, 3, 2, 5});
		return std::shared_ptr<const TriangleSoup>(&memory, [](const TriangleSoup*) {});
	};
	for (const float high : {3.0f, 5.0f}) {
		w.models["wedge.obj"].reset();
		w.physics->set_geometry_source({});
		w.sync(); // Nothing holds the model any more.
		w.models["wedge.obj"] = in_memory(high);
		w.physics->set_geometry_source([&w](const engine::AssetRef& ref, std::string&) { return w.models.at(ref.path); });
		w.sync();
		ENGINE_CHECK_NEAR(w.top(0.5, 0), 0.75 * double(high), 2e-2);
	}
	// A refusal is kept too, with its words.
	w.models["wedge.obj"] = make_triangle_soup({{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {3, 0, 0}}, {0, 1, 2, 1, 2, 3});
	w.physics->set_geometry_source([&w](const engine::AssetRef& ref, std::string&) { return w.models.at(ref.path); });
	w.sync();
	const auto issues = w.physics->issues();
	ENGINE_REQUIRE(issues.size() == 51);
	ENGINE_CHECK_EQ(issues.front().message, issues[49].message);
	ENGINE_CHECK(issues.front().message.find("convex hull") != std::string::npos);
	ENGINE_CHECK(twice != 0);
}

// A cube whose half side is `half` units.
std::shared_ptr<const TriangleSoup> cube_of(float half)
{
	std::vector<Vec3> corners;
	for (int i = 0; i < 8; ++i) corners.push_back({i & 1 ? half : -half, i & 2 ? half : -half, i & 4 ? half : -half});
	return make_triangle_soup(std::move(corners), {0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3, 0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6});
}

// Box3D takes a scale below 0.01 for 0.01.
ENGINE_TEST(models_in_small_units_collide_at_their_size)
{
	for (const auto collide : {InstanceCollision::Box, InstanceCollision::Hull, InstanceCollision::Mesh}) {
		World w;
		w.models["millimetres.obj"] = cube_of(500);
		w.models["huge.obj"] = cube_of(50'000);
		std::vector<Transform> placements{at(0, 0, 0, 0.001, 0.001, 0.001), at(5, 0, 0, 0.004, 0.001, 0.02), turned(at(10, 0, 0, 0.001, 0.002, 0.003), 90)};
		for (int i = 0; i < 20; ++i) placements.push_back(at(20 + 2 * i, 0, 0, 0.001 + 0.00001 * i, 0.001 + 0.00002 * i, 0.001));
		w.set(collide, placements, {}, "millimetres.obj");
		w.set(collide, {at(0, 0, 0)}, at(0, 0, -20, 1e-5, 2e-5, 1e-5), "huge.obj"); // By the set's own scale.
		if (collide == InstanceCollision::Hull) w.set(collide, {at(0, 0, 20, -0.001, 0.003, 0.001)}, {}, "millimetres.obj");
		// The same as an entity's collider.
		if (collide != InstanceCollision::Box) {
			Components c;
			ColliderComponent collider;
			collider.shape = collide == InstanceCollision::Hull ? ColliderShape::Hull : ColliderShape::Mesh;
			collider.model = engine::AssetRef{0x55, "millimetres.obj"};
			c.colliders = {collider};
			w.create("alone", at(0, 0, 10, 0.001, 0.001, 0.001), c);
		}
		const EntityId crate = w.crate(at(38, 2, 0.1));
		w.sync();
		ENGINE_CHECK(w.issue().empty());
		if (collide != InstanceCollision::Box) {
			ENGINE_CHECK_NEAR(w.top(0, 10), 0.5, 1e-3);
			ENGINE_CHECK_EQ(w.top(0.6, 10), -100.0f);
		}
		if (collide == InstanceCollision::Hull) ENGINE_CHECK_NEAR(w.top(0, 20), 1.5, 1e-3);
		ENGINE_CHECK_NEAR(w.top(0, -20), 1.0, 1e-3);
		ENGINE_CHECK_EQ(w.top(0.6, -20), -100.0f);
		ENGINE_CHECK_NEAR(w.top(0.45, 0.45), 0.5, 1e-3);
		ENGINE_CHECK_EQ(w.top(0.6, 0.6), -100.0f);
		ENGINE_CHECK_NEAR(w.top(6.9, 0), 0.5, 1e-3);
		ENGINE_CHECK_EQ(w.top(7.1, 0), -100.0f);
		ENGINE_CHECK_NEAR(w.top(5, 9.9), 0.5, 1e-3);
		ENGINE_CHECK_NEAR(w.top(11.4, 0.4), 1.0, 1e-3);
		ENGINE_CHECK_EQ(w.top(10, 0.6), -100.0f);
		ENGINE_CHECK_NEAR(w.top(58, 0), 0.5 * (1 + 0.02 * 19), 1e-3);
		// Pieces of nearby scales share what is made from the model's points.
		const auto d = w.physics->diagnostics();
		ENGINE_CHECK(d.hulls_made <= 5 && d.meshes_made <= 4);
		ENGINE_CHECK((collide == InstanceCollision::Hull) == (d.hulls_made > 0));
		ENGINE_CHECK((collide == InstanceCollision::Mesh) == (d.meshes_made > 0));
		w.physics->set_simulation_enabled(true);
		w.ticks(180);
		ENGINE_CHECK_NEAR(w.scene.world_transform(crate)->matrix[13], 0.5 * (1 + 0.02 * 9) + 0.25, 0.02);
	}
}

// Making a model's mesh is what a mesh collider costs: 45 ms a frame of a drag, for a model of 49,000 triangles.
ENGINE_TEST(edits_of_a_mesh_set_do_not_make_its_mesh_anew)
{
	World w;
	const EntityId set = w.set(InstanceCollision::Mesh, {at(0, 0, 0), at(5, 0, 0)}, {}, "gap.obj");
	Components c;
	ColliderComponent collider;
	collider.shape = ColliderShape::Mesh;
	collider.model = engine::AssetRef{0x55, "wedge.obj"};
	c.colliders = {collider};
	const EntityId alone = w.create("alone", at(0, 0, 10), c);
	w.sync();
	const auto made = [&] { return w.physics->diagnostics().meshes_made; };
	ENGINE_CHECK_EQ(made(), std::uint64_t(2));
	for (const bool running : {false, true}) {
		w.physics->set_simulation_enabled(running);
		for (int i = 1; i <= 5; ++i) {
			const double x = running ? -i : i;
			ENGINE_REQUIRE(w.run(commands::SetInstanceTransforms{set, {1}, {at(5, x, 0)}}));
			ENGINE_CHECK(w.tick().rebuilt > 0);
			ENGINE_CHECK_NEAR(w.top(5.75, 0), 1 + x, 1e-3);
			ENGINE_REQUIRE(w.run(commands::SetTransform{set, at(0, x, 0, 1 + 0.1 * i, 1, 1)}));
			ENGINE_REQUIRE(w.run(commands::SetTransform{alone, at(0, 0, 10, 1, 1 + 0.1 * i, 1)}));
			ENGINE_CHECK(w.tick().rebuilt > 0);
			ENGINE_REQUIRE(w.run(commands::SetTransform{set, at(0, 0, 0)}));
			w.tick();
		}
	}
	ENGINE_CHECK_EQ(made(), std::uint64_t(2));
	// Unused, it is freed all the same.
	ENGINE_REQUIRE(w.run(commands::DeleteEntity{set}));
	w.tick();
	w.set(InstanceCollision::Mesh, {at(0, 0, 0)}, {}, "gap.obj");
	w.tick();
	ENGINE_CHECK_EQ(made(), std::uint64_t(3));
}

ENGINE_TEST(pieces_are_outlined_and_their_boxes_told)
{
	World w;
	const EntityId cubes = w.set(InstanceCollision::Box, row(10), at(0, 5, 0));
	const EntityId wedges = w.set(InstanceCollision::Hull, {turned(at(0, 0, 0, 2, 2, 2), 90), at(100, 0, 0)}, {}, "wedge.obj");
	w.sync();
	ENGINE_CHECK_EQ(w.physics->debug_geometry().lines.size(), std::size_t(12 * 12));
	// The selection's hulls edge by edge: 8 triangles each. With nothing else asked for, boxes are left out.
	const EntityId both[] = {cubes, wedges};
	DebugGeometryOptions options;
	options.only = options.detailed = both;
	options.model_shapes_only = true;
	ENGINE_CHECK_EQ(w.physics->debug_geometry(options).lines.size(), std::size_t(2 * 8 * 3));
	options.max_detailed_lines = 30;
	ENGINE_CHECK_EQ(w.physics->debug_geometry(options).lines.size(), std::size_t(8 * 3 + 12));
	// Too many: what is near the eye, piece by piece, of a selected set too.
	options = {};
	options.all_up_to = 11;
	options.eye = {0, 5, 0};
	options.near_distance = 5;
	options.detailed = std::span(both, 1);
	const auto few = w.physics->debug_geometry(options);
	ENGINE_CHECK(few.only_near);
	ENGINE_CHECK_EQ(few.lines.size(), std::size_t(3 * 12 + 12)); // The cubes at 0, 2 and 4 m, and the near wedge.
	options.all_up_to = 12;
	ENGINE_CHECK(!w.physics->debug_geometry(options).only_near);

	const auto boxes = w.physics->instance_bounds();
	ENGINE_REQUIRE(boxes.size() == 12);
	ENGINE_CHECK_EQ(boxes[3].entity, cubes);
	ENGINE_CHECK_NEAR(boxes[3].low.x, 5.5, 1e-5);
	ENGINE_CHECK_NEAR(boxes[3].high.y, 5.5, 1e-5);
	ENGINE_CHECK_EQ(boxes[10].entity, wedges);
	ENGINE_CHECK_NEAR(boxes[10].low.z, -2, 1e-5);
	ENGINE_CHECK_NEAR(boxes[10].high.y, 2, 1e-5);
}

namespace {

struct GroundPlan {
	std::vector<GroundExtent> extents;
	std::vector<GroundPoint> points; // One outline after another, and where each ends.
	std::vector<std::size_t> ends;
};
GroundPlan ground_plan(const ScenePhysics& physics, float low, float high)
{
	GroundPlan plan{physics.ground_extents(), {}, {}};
	physics.ground_outlines(low, high, [&](std::span<const GroundPoint> outline) {
		plan.points.insert(plan.points.end(), outline.begin(), outline.end());
		plan.ends.push_back(plan.points.size());
	});
	return plan;
}

// Whether an outline of a ground plan holds this place; one seen edge-on is a line and holds nothing.
bool covered(const GroundPlan& plan, float x, float z)
{
	std::size_t first = 0;
	for (const std::size_t end : plan.ends) {
		bool left = true, right = true;
		float area = 0;
		for (std::size_t i = first; i < end; ++i) {
			const auto a = plan.points[i], b = plan.points[i + 1 < end ? i + 1 : first];
			const float turn = (b.x - a.x) * (z - a.z) - (b.z - a.z) * (x - a.x);
			area += (a.x - x) * (b.z - z) - (b.x - x) * (a.z - z);
			left = left && turn >= 0;
			right = right && turn <= 0;
		}
		if (std::abs(area) > 1e-3f && (left || right)) return true;
		first = end;
	}
	return false;
}

} // namespace

// Milestone 12, slice 6: what a horde walks round.
ENGINE_TEST(the_ground_plan_has_each_collider_s_own_outline)
{
	World w;
	// A passage 4 m long along z: walls at x = -2 and 2, 3 m high, and a roof over them from 2.5 m up.
	w.models["arch.obj"] = make_triangle_soup(
		{{-2, 0, -2}, {-2, 0, 2}, {-2, 3, -2}, {-2, 3, 2}, {2, 0, -2}, {2, 0, 2}, {2, 3, -2}, {2, 3, 2}, {-2, 2.5f, -2}, {2, 2.5f, -2}, {2, 2.5f, 2}, {-2, 2.5f, 2}},
		{0, 1, 2, 1, 3, 2, 4, 6, 5, 5, 6, 7, 8, 9, 10, 8, 10, 11});
	const auto entity = [&](const char* name, Transform t, ColliderComponent c, std::optional<BodyKind> kind = {}) {
		Components parts;
		if (kind) {
			parts.body = RigidBodyComponent{};
			parts.body->kind = *kind;
		}
		parts.colliders = {std::move(c)};
		return w.create(name, t, std::move(parts));
	};
	const auto box_of = [](double x, double y, double z) {
		ColliderComponent c;
		c.half_extents = {x, y, z};
		return c;
	};
	const auto round = [](ColliderShape shape) {
		ColliderComponent c;
		c.shape = shape;
		c.radius = 0.5;
		c.half_height = 0.5;
		return c;
	};
	const auto model = [](ColliderShape shape, const char* path) {
		ColliderComponent c;
		c.shape = shape;
		c.model = engine::AssetRef{0x55, path};
		return c;
	};
	entity("floor", at(0, -0.5, 0), box_of(40, 0.5, 40));
	entity("roof", at(0, 3, 30), box_of(5, 0.5, 5));
	const EntityId wall_box = entity("wall", turned(at(-20, 1, 0), 45), box_of(4, 1, 0.2));
	entity("door", at(-20, 1, 20), box_of(1, 1, 0.2), BodyKind::Kinematic);
	entity("crate", at(-20, 1, -20), box_of(1, 1, 1), BodyKind::Dynamic);
	ColliderComponent zone = box_of(2, 2, 2);
	zone.sensor = true;
	entity("zone", at(20, 1, 20), zone);
	entity("post", at(20, 1, -20), round(ColliderShape::Capsule));
	entity("walker", at(20, 1, -10), round(ColliderShape::Capsule), BodyKind::Kinematic);
	entity("arch", turned(at(0, 0, 10), 90), model(ColliderShape::Mesh, "arch.obj")); // The passage now goes along x.
	entity("shut", at(0, 0, -10), model(ColliderShape::Hull, "arch.obj"));
	// A collider with a place and a turn of its own on a scaled object: 2 m along x from it, its rise towards -x.
	ColliderComponent aside = model(ColliderShape::Hull, "wedge.obj");
	aside.center = {2, 0, 0};
	aside.rotation = {0, 1, 0, 0};
	entity("aside", at(20, 0, 30, 2, 2, 2), aside);
	w.set(InstanceCollision::Hull, {turned(at(10, 0, 0, 2, 2, 1), 90)}, {}, "wedge.obj");
	w.set(InstanceCollision::Mesh, {at(-3, -0.5, 0)}, at(-5, 0, 0), "wedge.obj");
	w.sync();
	const auto plan = ground_plan(*w.physics, 0.4f, 2.0f);
	// All but the crate, the zone and the walker, floor and roof too; those two block nothing.
	ENGINE_CHECK_EQ(plan.extents.size(), std::size_t(10));
	ENGINE_CHECK(!covered(plan, 0, 30) && !covered(plan, 30, 0));
	ENGINE_CHECK_EQ(plan.extents[0].low.x, -40.0f);
	// The wall as it is turned, not the box round it.
	const float along = 3.9f * std::sqrt(0.5f);
	ENGINE_CHECK(covered(plan, -20 + along, -along) && covered(plan, -20 - along, along));
	ENGINE_CHECK(!covered(plan, -20 + along, along) && !covered(plan, -21, -1));
	ENGINE_CHECK(covered(plan, -20, 20) && !covered(plan, -20, -20) && !covered(plan, 20, 20));
	ENGINE_CHECK(covered(plan, 20.4f, -20) && !covered(plan, 20.4f, -19.6f) && !covered(plan, 20, -10));
	// Through the arch one can walk, its walls stand; its hull is solid.
	ENGINE_CHECK(!covered(plan, 0, 10) && !covered(plan, 1.9f, 10));
	bool wall = false;
	std::size_t first = 0;
	for (const std::size_t end : plan.ends) {
		for (std::size_t i = first; i < end; ++i) wall = wall || (std::abs(plan.points[i].z - 12) < 1e-4f && std::abs(plan.points[i].x) < 2.01f);
		first = end;
	}
	ENGINE_CHECK(wall);
	ENGINE_CHECK(covered(plan, 0, -10) && covered(plan, 1.9f, -8.1f));
	ENGINE_CHECK(covered(plan, 22.2f, 30) && covered(plan, 25.8f, 31.8f) && !covered(plan, 21.8f, 30) && !covered(plan, 26.2f, 30));
	// The wedge turned, its x twice as long: now along z.
	ENGINE_CHECK(covered(plan, 10.9f, 1.9f) && covered(plan, 9.1f, -1.9f) && !covered(plan, 11.5f, 0) && !covered(plan, 10, 2.1f));
	// The mesh wedge reaches 0.5 m, so over 0.4 m only its last fifth stands in the way.
	ENGINE_CHECK(covered(plan, -7.05f, 0) && !covered(plan, -7.4f, 0));
	// It follows what physics has.
	ENGINE_REQUIRE(w.run(commands::SetTransform{wall_box, at(-20, 1, 5)}));
	w.sync();
	ENGINE_CHECK(covered(ground_plan(*w.physics, 0.4f, 2.0f), -17, 5));
	// Another band: the roof stands in one that is as high.
	ENGINE_CHECK(covered(ground_plan(*w.physics, 2.6f, 3.0f), 0, 30));
}

// Times, so by itself.
ENGINE_TEST(the_ground_plan_of_twenty_thousand_pieces_is_made_in_time)
{
	for (const auto collide : {InstanceCollision::Box, InstanceCollision::Hull, InstanceCollision::Mesh}) {
		World w;
		std::vector<Transform> placements;
		for (int i = 0; i < 20'000; ++i) placements.push_back(turned(at(i % 141 * 2.5, 0, i / 141 * 2.5), 37.0 * i));
		w.set(collide, placements, {}, "wedge.obj");
		w.sync();
		std::vector<double> took;
		std::size_t outlines = 0;
		for (int i = 0; i < 5; ++i) {
			took.push_back(ms_of([&] {
				outlines = 0;
				ENGINE_CHECK(w.physics->ground_extents().size() == 20'000);
				w.physics->ground_outlines(0.4f, 2.0f, [&](std::span<const GroundPoint>) { ++outlines; });
			}));
		}
		ENGINE_CHECK(outlines >= 20'000);
		std::cout << (collide == InstanceCollision::Box ? "box" : collide == InstanceCollision::Hull ? "hull" : "mesh") << ": " << median_of(took) << " ms, "
				  << outlines << " outlines\n";
		ENGINE_CHECK(median_of(took) < 100);
	}
}

// Times, so by itself: 20,000 pieces as 200 sets, as the generated district has them.
ENGINE_TEST(twenty_thousand_pieces_collide_within_their_times)
{
	World w;
	std::vector<EntityId> sets;
	for (int kind = 0; kind < 200; ++kind) {
		std::vector<Transform> placements;
		for (int i = 0; i < 100; ++i) placements.push_back(turned(at((kind * 100 + i) % 141 * 2.5, 0, (kind * 100 + i) / 141 * 2.5, 1, 1 + 0.01 * kind, 1), 37.0 * i));
		sets.push_back(w.set(kind % 2 ? InstanceCollision::Hull : InstanceCollision::Box, placements, {}, "wedge.obj"));
	}
	const double first = ms_of([&] { w.sync(); });
	const auto d = w.physics->diagnostics();
	ENGINE_CHECK_EQ(d.instance_pieces, std::size_t(20'000));
	ENGINE_CHECK_EQ(d.instance_bodies, std::size_t(200));
	ENGINE_CHECK_EQ(d.hulls_made, std::uint64_t(1));
	w.physics->set_simulation_enabled(true);
	w.ticks(3);
	std::vector<double> still, one;
	for (int i = 0; i < 101; ++i) still.push_back(ms_of([&] { w.tick(); }));
	for (int i = 0; i < 101; ++i) {
		ENGINE_REQUIRE(w.run(commands::SetInstanceTransforms{sets[std::size_t(i)], {std::uint32_t(i % 100)}, {at(i, 5, 0)}}));
		one.push_back(ms_of([&] { w.tick(); }));
	}
	std::cout << "first sync " << first << " ms; a tick with nothing changed " << median_of(still) << " ms, after an edit of one piece "
			  << median_of(one) << " ms (medians of 101)\n";
	// What a game pays that moves a whole set of 20,000 in every tick. Told, not judged.
	for (const auto collide : {InstanceCollision::Box, InstanceCollision::Hull, InstanceCollision::Mesh}) {
		World moving;
		std::vector<Transform> placements;
		for (int i = 0; i < 20'000; ++i) placements.push_back(at(i % 141 * 2.5, 0, i / 141 * 2.5));
		const EntityId set = moving.set(collide, placements, {}, "wedge.obj");
		moving.sync();
		moving.physics->set_simulation_enabled(true);
		moving.ticks(3);
		std::vector<double> whole;
		for (int i = 1; i <= 7; ++i) {
			ENGINE_REQUIRE(moving.run(commands::SetTransform{set, at(0, 0.1 * i, 0)}));
			whole.push_back(ms_of([&] { ENGINE_CHECK(moving.tick().rebuilt > 0); }));
		}
		std::cout << "a set of 20,000 moved whole, " << (collide == InstanceCollision::Box ? "box" : collide == InstanceCollision::Hull ? "hull" : "mesh") << ": "
				  << median_of(whole) << " ms a tick (median of 7)\n";
	}
	ENGINE_CHECK(first < 150);
	ENGINE_CHECK(median_of(still) < 0.05);
	ENGINE_CHECK(median_of(one) < 2);
}
