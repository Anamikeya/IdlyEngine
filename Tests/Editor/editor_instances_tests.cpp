// Instance sets in the editor (Milestone 12, slice 2c): picking, selecting, moving, duplicating, deleting and hiding single
// placements, each action one undo step, and the indices the editor keeps following every edit, undo and redo of a set.
// Real Scene, CommandBus and EditorSession; no window, no mocks.
#include "engine/test/test.h"

#include <engine/editor/EditorSession.hpp>
#include <engine/editor/HierarchyRows.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::editor;

namespace {
using Indices = std::vector<std::uint32_t>;
using Hidden = std::set<std::uint32_t>;

Transform at(double x, double y = 0, double z = 0, Vec3 scale = {1, 1, 1}) {
	Transform t;
	t.position = {x, y, z};
	t.scale = scale;
	return t;
}
std::vector<Transform> row(std::size_t count, double apart = 3) {
	std::vector<Transform> out;
	for (std::size_t i = 0; i < count; ++i) out.push_back(at(double(i) * apart));
	return out;
}
EntityId make_set(EditorSession& s, const std::string& name, const std::vector<Transform>& placements, Transform where = {}, EntityId parent = 0, BuiltinMesh mesh = BuiltinMesh::Cube,
	InstanceCollision collide = InstanceCollision::None) {
	Components c;
	c.mesh = MeshComponent{mesh};
	c.instances = InstancesComponent{collide, true, InstanceList(placements)};
	const auto created = s.execute(commands::CreateEntity{name, where, parent, 0, c});
	ENGINE_REQUIRE(created);
	return created.value().created.front();
}
EntityId make(EditorSession& s, const std::string& name, Transform where = {}, EntityId parent = 0, Components c = {MeshComponent{BuiltinMesh::Cube}, {}, {}}) {
	const auto created = s.execute(commands::CreateEntity{name, where, parent, 0, std::move(c)});
	ENGINE_REQUIRE(created);
	return created.value().created.front();
}
InstanceList placements(const EditorSession& s, EntityId id) { return s.scene().inspect(id)->components.instances->placements; }
std::size_t count(const EditorSession& s, EntityId id) { return placements(s, id).size(); }
double x_of(const EditorSession& s, EntityId id, std::uint32_t index) { return s.instance_world(id, index)->matrix[12]; }
double y_of(const EditorSession& s, EntityId id, std::uint32_t index) { return s.instance_world(id, index)->matrix[13]; }
Indices selected(const EditorSession& s, EntityId id) {
	const auto* some = s.selected().instances(id);
	return some ? *some : Indices{};
}
Hidden hidden(const EditorSession& s, EntityId id) {
	const auto* some = s.hidden_instances(id);
	return some ? *some : Hidden{};
}
std::string last_step(const EditorSession& s) { return s.history_position() ? s.history_names()[s.history_position() - 1] : std::string(); }
WorldTransform translation(double x, double y = 0, double z = 0) {
	WorldTransform t;
	t.matrix = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1};
	return t;
}
renderer::Frame frame_of(EditorSession& s, double aspect = 1) {
	const auto f = s.frame(aspect);
	ENGINE_REQUIRE(f);
	return f.value();
}
// Where a world point is on the view, from -1 to 1.
std::pair<double, double> on_view(const renderer::FrameSnapshot& f, Vec3 p) {
	const auto& m = f.camera.projection.matrix;
	const auto& v = f.camera.view.matrix;
	const double x = v[0] * p.x + v[4] * p.y + v[8] * p.z + v[12], y = v[1] * p.x + v[5] * p.y + v[9] * p.z + v[13], z = v[2] * p.x + v[6] * p.y + v[10] * p.z + v[14];
	const double w = m[3] * x + m[7] * y + m[11] * z + m[15];
	return {(m[0] * x + m[4] * y + m[8] * z + m[12]) / w, (m[1] * x + m[5] * y + m[9] * z + m[13]) / w};
}
EditorSession::Picked pick_at(const EditorSession& s, const renderer::Frame& f, Vec3 p) {
	const auto [x, y] = on_view(*f, p);
	return s.pick_object(*f, x, y);
}
void look_at(EditorSession& s, Vec3 target, double distance = 12) {
	s.camera.target = target;
	s.camera.distance = distance;
}
std::filesystem::path fresh_folder(const std::string& name) {
	const auto folder = std::filesystem::temp_directory_path() / ("engine-instances-" + name);
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder);
	return folder;
}
std::string file_text(const std::filesystem::path& file) {
	std::ifstream in(file, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
double ms(const std::function<void()>& work) {
	const auto start = std::chrono::steady_clock::now();
	work();
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}
double median(std::vector<double> v) {
	std::ranges::sort(v);
	return v[v.size() / 2];
}
const renderer::RenderObject& object_of(const renderer::FrameSnapshot& f, EntityId id) {
	const auto found = std::ranges::find(f.objects, id, &renderer::RenderObject::entity);
	ENGINE_REQUIRE(found != f.objects.end());
	return *found;
}
} // namespace

// ---- Picking ----
ENGINE_TEST(a_click_finds_the_instance_under_it) {
	EditorSession s;
	auto places = row(5);
	places.push_back(at(0, 0, 6, {-2, 1, 1})); // Mirrored and stretched.
	Transform where = at(2, 1, 0, {1.5, 1.5, 1.5});
	where.rotation = {0, std::sin(0.3), 0, std::cos(0.3)};
	const auto set = make_set(s, "Posts", places, where);
	look_at(s, {5, 1, 0}, 25);
	const auto f = frame_of(s);
	for (std::uint32_t i = 0; i < 6; ++i) {
		const auto world = *s.instance_world(set, i);
		const auto hit = pick_at(s, f, {world.matrix[12], world.matrix[13], world.matrix[14]});
		ENGINE_CHECK_EQ(hit.entity, set);
		ENGINE_CHECK(hit.instance == i);
	}
	// Between two of them there is nothing, though the set's box is there; pick() gives the set.
	const auto a = *s.instance_world(set, 1), b = *s.instance_world(set, 2);
	const auto between = pick_at(s, f, {(a.matrix[12] + b.matrix[12]) / 2, a.matrix[13], (a.matrix[14] + b.matrix[14]) / 2});
	ENGINE_CHECK_EQ(between.entity, EntityId(0));
	ENGINE_CHECK(!between.instance);
	const auto [x, y] = on_view(*f, {a.matrix[12], a.matrix[13], a.matrix[14]});
	ENGINE_CHECK_EQ(s.pick(*f, x, y), set);
}
ENGINE_TEST(picking_matches_the_same_pieces_as_entities) {
	// Many placements in tiles, against entities standing where they do: the same piece at every point of the view.
	EditorSession sets, entities;
	std::mt19937 random(5);
	const auto between = [&](double low, double high) { return low + (high - low) * double(random()) / 4294967295.0; };
	for (const auto mesh : {BuiltinMesh::Cube, BuiltinMesh::Sphere, BuiltinMesh::Plane}) {
		std::vector<Transform> places;
		for (int i = 0; i < 400; ++i) {
			// Into variables, in MSVC's order: within one call's arguments each compiler chooses its own.
			const Vec3 scale{between(0.3, 2) * (i % 4 ? 1 : -1), between(0.3, 2), between(0.3, 2)};
			const double z = between(-15, 15), y = between(0, 4), x = between(-15, 15);
			auto t = at(x, y, z, scale);
			const double half = between(-1.5, 1.5);
			t.rotation = {std::sin(half) * 0.6, std::sin(half) * 0.8, 0, std::cos(half)};
			places.push_back(t);
		}
		const auto set = make_set(sets, "Set", places, {}, 0, mesh);
		std::map<EntityId, std::uint32_t> index;
		for (std::uint32_t i = 0; i < places.size(); ++i) index[make(entities, "Piece", places[i], 0, {MeshComponent{mesh}, {}, {}})] = i;
		look_at(sets, {0, 1, 0}, 20);
		entities.camera = sets.camera;
		const auto compare = [&] {
			const auto f = frame_of(sets), g = frame_of(entities);
			int hits = 0;
			for (int i = 0; i < 400; ++i) {
				const double x = -0.9 + 1.8 * (i % 20) / 19, y = -0.9 + 1.8 * (i / 20) / 19;
				const auto hit = sets.pick_object(*f, x, y);
				const auto wanted = entities.pick(*g, x, y);
				ENGINE_CHECK_EQ(hit.entity, wanted ? set : EntityId(0));
				if (wanted) { ENGINE_CHECK(hit.instance == index.at(wanted)); ++hits; }
			}
			ENGINE_CHECK(hits > 60);
		};
		compare();
		// Moved ones are found where they are now: a few keep the tiles, many make them anew.
		for (const std::uint32_t moved : {3u, 300u}) {
			commands::SetInstanceTransforms edit{set, {}, {}};
			for (std::uint32_t i = 0; i < moved; ++i) {
				auto t = placements(sets, set)[i];
				t.position = {between(-15, 15), between(0, 4), between(-15, 15)};
				edit.indices.push_back(i);
				edit.transforms.push_back(t);
				for (const auto& [id, at_index] : index)
					if (at_index == i) ENGINE_REQUIRE(entities.execute(commands::SetTransform{id, t}));
			}
			ENGINE_REQUIRE(sets.execute(edit));
			compare();
		}
		ENGINE_REQUIRE(sets.new_scene());
		ENGINE_REQUIRE(entities.new_scene());
	}
}
ENGINE_TEST(hidden_and_locked_instances_are_not_picked) {
	EditorSession s;
	const auto set = make_set(s, "Posts", {at(0, 0, 0), at(0, 0, -3)}); // One behind the other, seen from the front.
	s.camera.yaw = 0;
	s.camera.pitch = 0;
	look_at(s, {0, 0, 0});
	auto f = frame_of(s);
	const auto first = s.pick_object(*f, 0, 0);
	ENGINE_REQUIRE(first.instance);
	const auto front = *first.instance;
	s.click(first, false);
	s.hide_selection();
	f = frame_of(s);
	ENGINE_CHECK(s.pick_object(*f, 0, 0).instance == 1 - front);
	s.set_locked(set, true);
	ENGINE_CHECK_EQ(s.pick_object(*f, 0, 0).entity, EntityId(0));
}

// ---- Selecting ----
ENGINE_TEST(clicks_select_instances_and_ctrl_adds_and_takes_them) {
	EditorSession s;
	const auto a = make_set(s, "A", row(5)), b = make_set(s, "B", row(5), at(0, 0, 9)), plain = make(s, "Plain", at(0, 9));
	const auto steps = s.history_position();
	s.mark_clean();
	s.click({a, 2}, false);
	ENGINE_CHECK((selected(s, a) == Indices{2}));
	ENGINE_CHECK_EQ(s.selection(), a); // The panels show the set.
	ENGINE_CHECK(!s.selected().wholly(a));
	ENGINE_CHECK(s.selected().primary_instance() == 2u);
	s.click({a, 4}, true);
	s.click({b, 1}, true);
	s.click({plain, std::nullopt}, true);
	ENGINE_CHECK((selected(s, a) == Indices{2, 4}));
	ENGINE_CHECK((selected(s, b) == Indices{1}));
	ENGINE_CHECK(s.selected().wholly(plain));
	ENGINE_CHECK(!s.selected().primary_instance()); // An entity is the last one.
	ENGINE_CHECK((s.selection_roots() == std::vector<EntityId>{plain}));
	// Taken away again: the last one of a set takes the set with it, and never selects it wholly.
	s.click({b, 1}, true);
	ENGINE_CHECK(!s.selected().contains(b));
	s.click({a, 4}, true);
	ENGINE_CHECK((selected(s, a) == Indices{2}));
	ENGINE_CHECK_EQ(s.selection(), plain); // Taking one away moves no gizmo.
	// Beside everything: Ctrl keeps the selection, a plain click clears it.
	s.click({}, true);
	ENGINE_CHECK_EQ(s.selected().size(), std::size_t(2));
	s.click({}, false);
	ENGINE_CHECK(s.selected().empty());
	// From the hierarchy it is the whole set, also when some instances were selected; and the other way round.
	s.click({a, 1}, false);
	s.selection_set().toggle(a);
	ENGINE_CHECK(s.selected().wholly(a));
	s.select_instance(a, 3);
	ENGINE_CHECK((selected(s, a) == Indices{3}));
	s.select(a);
	ENGINE_CHECK(s.selected().wholly(a) && selected(s, a).empty());
	// Selecting is no edit.
	ENGINE_CHECK_EQ(s.history_position(), steps);
	ENGINE_CHECK(!s.dirty());
	// A piece of a wholly selected set is selected with it: Ctrl+click takes the set away, as a click on any selected object.
	s.click({plain, std::nullopt}, true);
	s.click({a, 2}, true);
	ENGINE_CHECK(!s.selected().contains(a));
	ENGINE_CHECK(s.selected().wholly(plain));
	s.click({a, 2}, true);
	ENGINE_CHECK((selected(s, a) == Indices{2}));
	// What is not in the set cannot be selected by itself.
	s.select_instance(a, 5);
	ENGINE_CHECK(s.selected().wholly(a));
}
ENGINE_TEST(the_frame_marks_selected_and_hidden_instances) {
	EditorSession s;
	const auto a = make_set(s, "A", row(5));
	s.select_instance(a, 4);
	s.click({a, 1}, true);
	auto f = frame_of(s);
	{
		const auto& object = object_of(*f, a);
		ENGINE_CHECK(object.outline == renderer::Outline::None); // Not the whole set.
		ENGINE_REQUIRE(object.instances->marks);
		ENGINE_CHECK((object.instances->marks->selected == Indices{1, 4}));
		ENGINE_CHECK(object.instances->marks->primary == 1u);
	}
	const auto kept = object_of(*f, a).instances->marks;
	f = frame_of(s);
	ENGINE_CHECK(object_of(*f, a).instances->marks == kept); // Nothing changed: the same marks.
	s.view_flags.outlines = false;
	f = frame_of(s);
	ENGINE_CHECK(!object_of(*f, a).instances->marks);
	s.view_flags.outlines = true;
	s.hide_selection();
	f = frame_of(s);
	ENGINE_REQUIRE(object_of(*f, a).instances->marks);
	ENGINE_CHECK((object_of(*f, a).instances->marks->hidden == Indices{1, 4}));
	ENGINE_CHECK(object_of(*f, a).instances->marks->selected.empty());
	// Play shows everything, as it does hidden entities.
	ENGINE_REQUIRE(s.play());
	f = frame_of(s);
	ENGINE_CHECK(!object_of(*f, a).instances->marks);
	ENGINE_REQUIRE(s.stop());
	f = frame_of(s);
	ENGINE_CHECK(object_of(*f, a).instances->marks != nullptr);
	s.select(a);
	f = frame_of(s);
	ENGINE_CHECK(object_of(*f, a).outline == renderer::Outline::Primary);
}

// ---- Moving ----
ENGINE_TEST(dragging_instances_is_one_step_and_moves_only_them) {
	EditorSession s;
	Transform where = at(5, 0, 0, {2, 2, 2});
	where.rotation = {0, std::sin(0.4), 0, std::cos(0.4)};
	const auto parent = make(s, "Parent", at(1, 2, 3));
	const auto set = make_set(s, "Posts", row(5), where, parent);
	const auto before = placements(s, set);
	const double x1 = x_of(s, set, 1), x3 = x_of(s, set, 3), y3 = y_of(s, set, 3);
	s.select_instance(set, 1);
	s.click({set, 3}, true);
	const auto gizmo = *s.selection_world();
	ENGINE_CHECK_NEAR(gizmo.matrix[12], x3, 1e-12); // On the instance, not the set.
	const auto steps = s.history_position();
	ENGINE_REQUIRE(s.begin_drag("Move"));
	for (int i = 1; i <= 10; ++i) ENGINE_REQUIRE(s.update_drag(translation(i * 0.1, i * 0.2, 0)));
	ENGINE_REQUIRE(s.end_drag());
	ENGINE_CHECK_EQ(s.history_position(), steps + 1);
	ENGINE_CHECK_EQ(last_step(s), std::string("Move 2 Instances of Posts"));
	ENGINE_CHECK_NEAR(x_of(s, set, 1), x1 + 1, 1e-9); // In the world, whatever the set's own transform.
	ENGINE_CHECK_NEAR(x_of(s, set, 3), x3 + 1, 1e-9);
	ENGINE_CHECK_NEAR(y_of(s, set, 3), y3 + 2, 1e-9);
	for (const std::uint32_t i : {0u, 2u, 4u}) ENGINE_CHECK(placements(s, set)[i] == before[i]);
	ENGINE_CHECK((selected(s, set) == Indices{1, 3}));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK(placements(s, set) == before);
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK_NEAR(x_of(s, set, 1), x1 + 1, 1e-9);
	// Cancelled, it is as it was, with no step.
	const auto moved = placements(s, set);
	s.select_instance(set, 0);
	ENGINE_REQUIRE(s.begin_drag("Move"));
	ENGINE_REQUIRE(s.update_drag(translation(9)));
	ENGINE_REQUIRE(s.cancel_drag());
	ENGINE_CHECK(placements(s, set) == moved);
	ENGINE_CHECK_EQ(s.history_position(), steps + 1);
}
ENGINE_TEST(a_drag_takes_instances_of_several_sets_and_entities_together) {
	EditorSession s;
	const auto a = make_set(s, "A", row(3)), b = make_set(s, "B", row(3), at(0, 0, 5)), plain = make(s, "Plain", at(0, 9));
	const auto under = make_set(s, "Under", row(3), {}, plain);
	s.click({a, 1}, false);
	s.click({b, 2}, true);
	s.click({under, 0}, true);
	ENGINE_REQUIRE(s.begin_drag("Move"));
	ENGINE_REQUIRE(s.update_drag(translation(0, 1)));
	ENGINE_REQUIRE(s.end_drag());
	ENGINE_CHECK_EQ(last_step(s), std::string("Move 3 Instances"));
	s.click({plain, std::nullopt}, true);
	// The set under a selected entity goes along with it: its instance is not moved twice.
	const double y = y_of(s, under, 0);
	ENGINE_REQUIRE(s.begin_drag("Move"));
	ENGINE_REQUIRE(s.update_drag(translation(0, 1)));
	ENGINE_REQUIRE(s.end_drag());
	ENGINE_CHECK_EQ(last_step(s), std::string("Move 3 Objects"));
	ENGINE_CHECK_NEAR(y_of(s, under, 0), y + 1, 1e-12);
	ENGINE_CHECK_NEAR(y_of(s, a, 1), 2, 1e-12);
	ENGINE_CHECK_NEAR(y_of(s, b, 2), 2, 1e-12);
}
ENGINE_TEST(a_drag_that_would_shear_an_instance_is_refused_whole) {
	EditorSession s;
	const auto set = make_set(s, "Flat", row(3), at(0, 0, 0, {4, 1, 1}));
	const auto before = placements(s, set);
	s.select_instance(set, 1);
	ENGINE_REQUIRE(s.begin_drag("Rotate"));
	WorldTransform turn;
	const double c = std::cos(0.5), d = std::sin(0.5);
	turn.matrix = {c, d, 0, 0, -d, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
	ENGINE_CHECK(!s.update_drag(turn));
	ENGINE_CHECK(placements(s, set) == before);
	ENGINE_REQUIRE(s.end_drag());
}

// ---- Duplicating and deleting ----
ENGINE_TEST(duplicating_instances_adds_and_selects_copies_in_one_step) {
	EditorSession s;
	const auto set = make_set(s, "Posts", row(5));
	s.click({set, 3}, false);
	s.click({set, 0}, true);
	const auto steps = s.history_position();
	ENGINE_REQUIRE(s.duplicate_selection());
	ENGINE_CHECK_EQ(s.history_position(), steps + 1);
	ENGINE_CHECK_EQ(last_step(s), std::string("Duplicate 2 Instances of Posts"));
	ENGINE_CHECK_EQ(count(s, set), std::size_t(7));
	ENGINE_CHECK((selected(s, set) == Indices{5, 6}));
	ENGINE_CHECK(placements(s, set)[5] == placements(s, set)[3]);
	ENGINE_CHECK(placements(s, set)[6] == placements(s, set)[0]);
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(count(s, set), std::size_t(5));
	ENGINE_CHECK(s.selected().empty()); // The copies are gone, and the set is not selected instead.
	// Alt and a gizmo: the copies move, one step for both.
	s.select_instance(set, 1);
	ENGINE_REQUIRE(s.begin_drag("Move", true));
	ENGINE_REQUIRE(s.update_drag(translation(0, 4)));
	ENGINE_REQUIRE(s.end_drag());
	ENGINE_CHECK_EQ(last_step(s), std::string("Duplicate and Move Instance of Posts"));
	ENGINE_CHECK_EQ(s.history_position(), steps + 1);
	ENGINE_CHECK_NEAR(y_of(s, set, 1), 0, 1e-12);
	ENGINE_CHECK_NEAR(y_of(s, set, 5), 4, 1e-12);
	s.select_instance(set, 1);
	ENGINE_REQUIRE(s.begin_drag("Move", true));
	ENGINE_REQUIRE(s.cancel_drag());
	ENGINE_CHECK_EQ(count(s, set), std::size_t(6));
	ENGINE_CHECK(s.selected().empty());
}
ENGINE_TEST(deleting_remaps_what_is_selected_and_hidden) {
	EditorSession s;
	const auto set = make_set(s, "Posts", row(10));
	s.selection_set().set_instances(set, Indices{1, 4, 8});
	s.hide_selection();
	ENGINE_CHECK((hidden(s, set) == Hidden{1, 4, 8}));
	ENGINE_CHECK(s.selected().empty());
	s.selection_set().set_instances(set, Indices{2, 6, 4});
	ENGINE_REQUIRE(s.delete_selection());
	ENGINE_CHECK_EQ(last_step(s), std::string("Delete 3 Instances of Posts"));
	ENGINE_CHECK_EQ(count(s, set), std::size_t(7));
	ENGINE_CHECK(s.selected().empty());
	ENGINE_CHECK((hidden(s, set) == Hidden{1, 5})); // 8 moved down by three; 4 went.
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK((hidden(s, set) == Hidden{1, 4, 8})); // It came back hidden.
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK((hidden(s, set) == Hidden{1, 5}));
	ENGINE_REQUIRE(s.undo());
	// A selection follows a removal somebody else makes, such as an MCP client's, by placement.
	s.selection_set().set_instances(set, Indices{9, 3});
	const auto nine = placements(s, set)[9], three = placements(s, set)[3];
	ENGINE_REQUIRE(s.execute(commands::RemoveInstances{set, {5, 0}}));
	ENGINE_CHECK((selected(s, set) == Indices{7, 2}));
	ENGINE_CHECK(placements(s, set)[7] == nine && placements(s, set)[2] == three);
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK((selected(s, set) == Indices{9, 3}));
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK((selected(s, set) == Indices{7, 2}));
}
ENGINE_TEST(hidden_instances_follow_where_the_revision_stays) {
	// Scene::instance_revision says nothing in these two cases (slice 2a), so watching it would leave the marks wrong.
	EditorSession s;
	const auto set = make_set(s, "Posts", row(4));
	ENGINE_REQUIRE(s.execute(commands::AddInstances{set, row(3)}));
	s.selection_set().set_instances(set, Indices{1, 5});
	s.hide_selection();
	ENGINE_REQUIRE(s.undo()); // The addition: 5 goes.
	ENGINE_CHECK((hidden(s, set) == Hidden{1}));
	auto revision = s.scene().instance_revision(set);
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK_EQ(s.scene().instance_revision(set), revision);
	ENGINE_CHECK((hidden(s, set) == Hidden{1, 5}));
	// The removal that empties the set, undone.
	ENGINE_REQUIRE(s.execute(commands::RemoveInstances{set, {0, 1, 2, 3, 4, 5, 6}}));
	ENGINE_CHECK(hidden(s, set).empty());
	revision = s.scene().instance_revision(set);
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(s.scene().instance_revision(set), revision);
	ENGINE_CHECK((hidden(s, set) == Hidden{1, 5}));
}
ENGINE_TEST(marks_follow_their_placements_through_random_edits) {
	// Every placement has its own x, so where a mark should be is read off the scene.
	EditorSession s;
	std::mt19937 random(11);
	double next = 0;
	const auto fresh = [&](std::size_t n) {
		std::vector<Transform> out;
		for (std::size_t i = 0; i < n; ++i) out.push_back(at(next += 1));
		return out;
	};
	const auto set = make_set(s, "Posts", fresh(300));
	const auto xs = [&](const auto& indices) {
		const auto list = placements(s, set);
		std::set<double> out;
		for (const auto i : indices) out.insert(list[i].position.x);
		return out;
	};
	{
		Indices some;
		for (std::uint32_t i = 0; i < 300; i += 3) some.push_back(i);
		s.selection_set().set_instances(set, some);
		s.hide_selection();
	}
	const auto marked = xs(hidden(s, set)); // By placement: those that exist are hidden, always.
	const auto check = [&] {
		std::set<double> wanted;
		placements(s, set).for_each([&](std::size_t, const Transform& t) { if (marked.contains(t.position.x)) wanted.insert(t.position.x); });
		ENGINE_CHECK(xs(hidden(s, set)) == wanted);
	};
	const auto removal = [&](std::size_t size) {
		std::set<std::uint32_t> gone;
		const auto n = 1 + random() % 20;
		while (gone.size() < std::min<std::size_t>(n, size)) gone.insert(random() % std::uint32_t(size));
		Indices order(gone.begin(), gone.end());
		std::ranges::shuffle(order, random);
		return order;
	};
	for (int i = 0; i < 400; ++i) {
		const auto size = count(s, set);
		switch (random() % 7) {
		case 0: ENGINE_REQUIRE(s.execute(commands::AddInstances{set, fresh(1 + random() % 9)})); break;
		case 1: if (size) ENGINE_REQUIRE(s.execute(commands::RemoveInstances{set, removal(size)})); break;
		case 2: { // Both in one batch: the second command's indices are those the first left.
			if (size < 60) break;
			const auto first = removal(size);
			const std::vector<commands::Command> batch{commands::RemoveInstances{set, first}, commands::AddInstances{set, fresh(4)}, commands::RemoveInstances{set, removal(size - first.size() + 4)}};
			ENGINE_REQUIRE(s.execute(std::span<const commands::Command>(batch), {}));
			break;
		}
		case 3: { // Given up: as if it never was.
			if (!size) break;
			ScopedTransaction transaction(s, "Given up");
			ENGINE_REQUIRE(s.execute(commands::RemoveInstances{set, removal(size)}));
			ENGINE_REQUIRE(s.execute(commands::AddInstances{set, fresh(3)}));
			transaction.cancel();
			break;
		}
		case 4: { // One step of several commands.
			if (size < 60) break;
			ScopedTransaction transaction(s, "Several");
			const auto first = removal(size);
			ENGINE_REQUIRE(s.execute(commands::RemoveInstances{set, first}));
			ENGINE_REQUIRE(s.execute(commands::AddInstances{set, fresh(3)}));
			break;
		}
		case 5: if (s.can_undo() && s.history_position() > 1) ENGINE_REQUIRE(s.undo()); break;
		default: if (s.can_redo()) ENGINE_REQUIRE(s.redo()); break;
		}
		check();
	}
	while (s.history_position() > 1) { ENGINE_REQUIRE(s.undo()); check(); }
	while (s.can_redo()) { ENGINE_REQUIRE(s.redo()); check(); }
	// A command that is refused changes nothing.
	const auto before = hidden(s, set);
	ENGINE_CHECK(!s.execute(commands::RemoveInstances{set, {0, 100000}}));
	const std::vector<commands::Command> half{commands::RemoveInstances{set, {0}}, commands::DeleteEntity{99999}};
	ENGINE_CHECK(!s.execute(std::span<const commands::Command>(half), {}));
	ENGINE_CHECK(hidden(s, set) == before);
}
ENGINE_TEST(other_placements_in_a_sets_place_drop_its_marks) {
	EditorSession s;
	const auto set = make_set(s, "Posts", row(5));
	s.selection_set().set_instances(set, Indices{1});
	s.hide_selection();
	s.select_instance(set, 2);
	auto component = *s.scene().inspect(set)->components.instances;
	component.cast_shadows = false;
	ENGINE_REQUIRE(s.execute(commands::SetInstances{set, component})); // Its own fields: every index stays.
	ENGINE_CHECK((hidden(s, set) == Hidden{1}));
	ENGINE_CHECK((selected(s, set) == Indices{2}));
	component.placements = InstanceList(row(8, 1));
	ENGINE_REQUIRE(s.execute(commands::SetInstances{set, component}));
	ENGINE_CHECK(hidden(s, set).empty());
	ENGINE_CHECK(s.selected().empty());
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK((hidden(s, set) == Hidden{1}));
	// The set taken off its entity, and the entity deleted.
	ENGINE_REQUIRE(s.execute(commands::SetInstances{set, std::nullopt}));
	ENGINE_CHECK(hidden(s, set).empty());
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK((hidden(s, set) == Hidden{1}));
	s.select_instance(set, 2);
	ENGINE_REQUIRE(s.execute(commands::DeleteEntity{set}));
	ENGINE_CHECK(s.selected().empty());
	(void)frame_of(s);
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK((hidden(s, set) == Hidden{1}));
	(void)frame_of(s);
}

// ---- Hiding ----
ENGINE_TEST(hiding_instances_is_a_view_state_and_no_edit) {
	const auto folder = fresh_folder("hide");
	const auto file = folder / "a.scene";
	EditorSession s;
	const auto set = make_set(s, "Posts", row(6));
	ENGINE_REQUIRE(s.save(file));
	const auto saved = file_text(file);
	const auto steps = s.history_position();
	s.selection_set().set_instances(set, Indices{4, 2});
	s.hide_selection();
	ENGINE_CHECK_EQ(s.history_position(), steps);
	ENGINE_CHECK(!s.dirty());
	ENGINE_REQUIRE(s.save(file));
	ENGINE_CHECK(file_text(file) == saved); // Content does not know.
	{
		EditorSession other;
		ENGINE_REQUIRE(other.load(file));
		ENGINE_CHECK((hidden(other, set) == Hidden{2, 4}));
		other.unhide_instances(set);
		ENGINE_CHECK(hidden(other, set).empty());
		EditorSession again;
		ENGINE_REQUIRE(again.load(file));
		ENGINE_CHECK(hidden(again, set).empty());
	}
	s.selection_set().set_instances(set, Indices{0});
	s.hide_selection();
	s.unhide_all();
	ENGINE_CHECK(s.hidden_instances(set) == nullptr);
	std::filesystem::remove_all(folder);
}
ENGINE_TEST(hidden_instances_in_the_file_go_by_the_scene_in_the_file) {
	// Hidden, then others deleted without saving: closed so, the file must hide the placements it hid, not others.
	const auto folder = fresh_folder("filed");
	const auto file = folder / "a.scene";
	EditorSession s;
	const auto set = make_set(s, "Posts", row(6)), plain = make(s, "Plain");
	ENGINE_REQUIRE(s.save(file));
	const auto reads = [&](const Hidden& wanted) {
		EditorSession other;
		ENGINE_REQUIRE(other.load(file));
		ENGINE_CHECK(hidden(other, set) == wanted);
	};
	s.select_instance(set, 4);
	s.hide_selection();
	reads({4});
	ENGINE_REQUIRE(s.execute(commands::RemoveInstances{set, {0, 1}}));
	ENGINE_CHECK((hidden(s, set) == Hidden{2}));
	s.select(plain);
	s.hide_selection(); // Writes the view state.
	reads({4});
	ENGINE_REQUIRE(s.undo());
	s.unhide_all();
	reads({});
	s.select_instance(set, 5);
	s.hide_selection();
	reads({5});
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK((hidden(s, set) == Hidden{3}));
	ENGINE_REQUIRE(s.save(file)); // Now the scene in the file is this one.
	reads({3});
	// Undone past the save, it is another again.
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK((hidden(s, set) == Hidden{5}));
	s.select(plain);
	s.hide_selection();
	reads({3});
	std::filesystem::remove_all(folder);
}
ENGINE_TEST(undoing_a_saved_addition_keeps_the_hidden_instances_of_the_file) {
	// The file has ten; undone to five, new ones take the indices of those it still has.
	const auto folder = fresh_folder("filed-added");
	const auto file = folder / "a.scene";
	EditorSession s;
	const auto set = make_set(s, "Posts", row(5)), plain = make(s, "Plain");
	ENGINE_REQUIRE(s.execute(commands::AddInstances{set, row(5, 7)}));
	ENGINE_REQUIRE(s.save(file));
	const auto reads = [&](const Hidden& wanted) {
		EditorSession other;
		ENGINE_REQUIRE(other.load(file));
		ENGINE_CHECK(hidden(other, set) == wanted);
	};
	s.select_instance(set, 8);
	s.hide_selection();
	reads({8});
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK(hidden(s, set).empty());
	s.select(plain);
	s.hide_selection(); // Writes the view state: the file's placement 8 is still hidden there.
	reads({8});
	s.selection_set().set_instances(set, Indices{0, 1, 2, 3});
	ENGINE_REQUIRE(s.duplicate_selection());
	s.select_instance(set, 7);
	s.hide_selection(); // Another placement than the file's 7.
	ENGINE_CHECK((hidden(s, set) == Hidden{7}));
	reads({8});
	ENGINE_REQUIRE(s.save(file));
	reads({7});
	// An addition the file never had takes nothing from it: what is hidden then is written at once.
	ENGINE_REQUIRE(s.execute(commands::SetTransform{set, at(0, 1)})); // Not as saved, whatever its placements.
	ENGINE_REQUIRE(s.execute(commands::AddInstances{set, row(2)}));
	ENGINE_REQUIRE(s.undo());
	s.select_instance(set, 3);
	s.hide_selection();
	reads({3, 7});
	std::filesystem::remove_all(folder);
}
ENGINE_TEST(what_was_unhidden_comes_back_shown) {
	EditorSession s;
	const auto set = make_set(s, "Posts", row(6)), other = make_set(s, "Others", row(6)), plain = make(s, "Plain");
	const auto hide = [&](EntityId id, std::uint32_t index) { s.select_instance(id, index); s.hide_selection(); };
	const auto hide_a_copy = [&] {
		s.select_instance(set, 1);
		ENGINE_REQUIRE(s.duplicate_selection());
		hide(set, 6);
		ENGINE_REQUIRE(s.undo());
		ENGINE_CHECK(hidden(s, set).empty());
	};
	// In a redo step, with something else hidden and with nothing.
	hide_a_copy();
	s.select(plain);
	s.hide_selection();
	s.unhide_all();
	ENGINE_CHECK(!s.anything_hidden());
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK(hidden(s, set).empty());
	ENGINE_REQUIRE(s.undo());
	hide_a_copy();
	ENGINE_CHECK(s.anything_hidden()); // So Unhide All can be asked for.
	s.unhide_all();
	ENGINE_CHECK(!s.anything_hidden());
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK(hidden(s, set).empty());
	// In an undo step: removed while hidden. Show is for its own set only.
	hide(set, 2);
	hide(other, 3);
	ENGINE_REQUIRE(s.execute(commands::RemoveInstances{set, {2}}));
	ENGINE_REQUIRE(s.execute(commands::RemoveInstances{other, {3}}));
	s.unhide_instances(set);
	ENGINE_REQUIRE(s.undo());
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK(hidden(s, set).empty());
	ENGINE_CHECK((hidden(s, other) == Hidden{3}));
	// In the open transaction.
	{
		ScopedTransaction transaction(s, "Given up");
		ENGINE_REQUIRE(s.execute(commands::RemoveInstances{other, {3}}));
		s.unhide_all();
		transaction.cancel();
	}
	ENGINE_CHECK(hidden(s, other).empty());
	// Another scene's are its own: Unhide All is of the open one.
	hide(set, 4);
	ENGINE_REQUIRE(s.new_scene());
	ENGINE_CHECK(!s.anything_hidden());
	s.unhide_all();
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK((hidden(s, set) == Hidden{4}));
}
ENGINE_TEST(hidden_instances_go_with_their_scene) {
	const auto folder = fresh_folder("scenes");
	EditorSession s;
	const auto set = make_set(s, "Posts", row(6));
	ENGINE_REQUIRE(s.save(folder / "b.scene"));
	ENGINE_REQUIRE(s.execute(commands::RenameEntity{set, "Pillars"}));
	ENGINE_REQUIRE(s.save(folder / "a.scene"));
	s.select_instance(set, 1);
	s.hide_selection();
	{ // The same scene in another file, with others hidden.
		EditorSession other;
		ENGINE_REQUIRE(other.load(folder / "b.scene"));
		other.select_instance(set, 5);
		other.hide_selection();
	}
	s.select_instance(set, 3);
	ENGINE_REQUIRE(s.load(folder / "b.scene"));
	ENGINE_CHECK((hidden(s, set) == Hidden{5}));
	ENGINE_CHECK(selected(s, set).empty()); // Another scene's placements.
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK((hidden(s, set) == Hidden{1}));
	ENGINE_REQUIRE(s.redo());
	ENGINE_CHECK((hidden(s, set) == Hidden{5}));
	ENGINE_REQUIRE(s.new_scene());
	ENGINE_CHECK(hidden(s, set).empty());
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK((hidden(s, set) == Hidden{5}));
	// A scene that lost placements since: what is not there is not hidden.
	{
		std::ofstream out(folder / "b.scene.editor", std::ios::binary | std::ios::app);
		out << "HIDDENINSTANCES " << set << " 2 0 60\nHIDDENINSTANCES 777 1 0\n";
	}
	EditorSession last;
	ENGINE_REQUIRE(last.load(folder / "b.scene"));
	ENGINE_CHECK((hidden(last, set) == Hidden{0, 5}));
	ENGINE_CHECK(last.hidden_instances(777) == nullptr);
	std::filesystem::remove_all(folder);
}
ENGINE_TEST(hidden_instances_are_read_as_written_and_damage_is_refused) {
	EditorViewState state;
	state.hidden_instances[7] = {0, 3, 65535};
	state.hidden_instances[9] = {2};
	const auto text = write_view_state(state);
	const auto read = read_view_state(text);
	ENGINE_REQUIRE(read);
	ENGINE_CHECK(read.value() == state);
	ENGINE_CHECK(write_view_state({}).find("HIDDENINSTANCES") == std::string::npos);
	const auto header = write_view_state({});
	for (const auto* bad : {"HIDDENINSTANCES 0 1 2\n", "HIDDENINSTANCES 7 0\n", "HIDDENINSTANCES 7 2 1\n", "HIDDENINSTANCES 7 1 65536\n", "HIDDENINSTANCES 7 99999999 1\n"})
		ENGINE_CHECK(!read_view_state(header + bad));
}

// ---- Framing, snapping, copying ----
ENGINE_TEST(focus_and_snap_use_the_placements) {
	EditorSession s;
	const auto floor = make(s, "Floor", at(0, -1, 0, {200, 2, 200}));
	const auto set = make_set(s, "Posts", {at(-10, 5, 0), at(10, 7, 0), at(10, 3, 0)});
	(void)floor;
	s.select_instance(set, 1);
	auto goal = s.focus_goal();
	ENGINE_REQUIRE(goal);
	ENGINE_CHECK_NEAR(goal->target.x, 10, 1e-9);
	ENGINE_CHECK_NEAR(goal->target.y, 7, 1e-9);
	ENGINE_CHECK_NEAR(goal->distance, 1.75 * std::sqrt(3.0), 1e-9);
	s.select(set); // All of them, not the mesh at the set's own place.
	goal = s.focus_goal();
	ENGINE_CHECK_NEAR(goal->target.x, 0, 1e-9);
	ENGINE_CHECK_NEAR(goal->target.y, 5, 1e-9);
	// The upper one lands on the lower one, that on the floor: one step each.
	const auto steps = s.history_position();
	s.select_instance(set, 1);
	ENGINE_REQUIRE(s.snap_selection_to_floor(*frame_of(s)));
	ENGINE_CHECK_EQ(last_step(s), std::string("Snap Instance of Posts to Floor"));
	ENGINE_CHECK_NEAR(y_of(s, set, 1), 4, 1e-6);
	s.select_instance(set, 2);
	ENGINE_REQUIRE(s.snap_selection_to_floor(*frame_of(s)));
	ENGINE_CHECK_NEAR(y_of(s, set, 2), 0.5, 1e-6);
	ENGINE_CHECK_NEAR(y_of(s, set, 0), 5, 1e-12);
	ENGINE_CHECK_EQ(s.history_position(), steps + 2);
	// A whole set goes down until its lowest placement stands.
	ENGINE_REQUIRE(s.undo());
	ENGINE_REQUIRE(s.undo());
	s.select(set);
	ENGINE_REQUIRE(s.snap_selection_to_floor(*frame_of(s)));
	ENGINE_CHECK_NEAR(y_of(s, set, 2), 0.5, 1e-6);
	ENGINE_CHECK_NEAR(y_of(s, set, 1), 4.5, 1e-6);
}
ENGINE_TEST(vertices_snap_to_other_instances_but_not_to_the_dragged_ones) {
	EditorSession s;
	const auto set = make_set(s, "Posts", {at(0), at(3)});
	look_at(s, {1.5, 0, 0});
	const auto f = frame_of(s);
	const Vec3 corner{2.5, 0.5, 0.5};
	const auto [x, y] = on_view(*f, corner);
	const double px = (x + 1) / 2 * 800, py = (1 - y) / 2 * 800;
	s.select_instance(set, 0);
	const auto found = s.nearest_vertex(*f, px, py, 800, 800, 5);
	ENGINE_REQUIRE(found);
	ENGINE_CHECK_NEAR(found->x, corner.x, 1e-9);
	ENGINE_CHECK_NEAR(found->y, corner.y, 1e-9);
	s.select_instance(set, 1);
	const auto own = s.nearest_vertex(*f, px, py, 800, 800, 5);
	ENGINE_CHECK(!own);
}
ENGINE_TEST(copied_instances_paste_as_a_set_of_only_those) {
	EditorSession s;
	const auto set = make_set(s, "Posts", row(6), at(0, 2));
	(void)make(s, "Child", {}, set);
	s.selection_set().set_instances(set, Indices{4, 1});
	const auto text = s.copy_selection();
	ENGINE_REQUIRE(text);
	const auto size = s.scene().size();
	ENGINE_REQUIRE(s.paste(text.value()));
	ENGINE_CHECK_EQ(s.scene().size(), size + 1); // Without the set's children.
	const auto pasted = s.selection();
	ENGINE_CHECK(pasted != set);
	ENGINE_REQUIRE(s.selected().wholly(pasted));
	ENGINE_CHECK_EQ(count(s, pasted), std::size_t(2));
	ENGINE_CHECK_NEAR(x_of(s, pasted, 0), 12, 1e-12);
	ENGINE_CHECK_NEAR(y_of(s, pasted, 0), 2, 1e-12);
	ENGINE_CHECK_NEAR(x_of(s, pasted, 1), 3, 1e-12);
	s.select_instance(set, 0);
	ENGINE_CHECK(!s.group_selection()); // An instance has no parent to change.
}

// ---- Between sets and entities ----
ENGINE_TEST(broken_out_instances_are_entities_where_they_stood) {
	EditorSession s;
	const auto parent = make(s, "Parent", at(1, 2, 3));
	const auto set = make_set(s, "Posts", row(5), at(0, 1, 0, {2, 2, 2}), parent, BuiltinMesh::Sphere, InstanceCollision::Hull);
	const auto before = s.scene().snapshot();
	const auto one = *s.instance_world(set, 1), three = *s.instance_world(set, 3);
	s.selection_set().set_instances(set, Indices{3, 1});
	const auto steps = s.history_position();
	ENGINE_REQUIRE(s.break_out_instances());
	ENGINE_CHECK_EQ(s.history_position(), steps + 1);
	ENGINE_CHECK_EQ(last_step(s), std::string("Break Out 2 Instances of Posts"));
	ENGINE_CHECK_EQ(count(s, set), std::size_t(3));
	const auto made = s.selected().items();
	ENGINE_REQUIRE(made.size() == 2);
	for (std::size_t i = 0; i < 2; ++i) {
		const auto record = *s.scene().inspect(made[i]);
		const auto world = *s.scene().world_transform(made[i]);
		const auto& wanted = i ? one : three;
		for (std::size_t k = 0; k < 16; ++k) ENGINE_CHECK_NEAR(world.matrix[k], wanted.matrix[k], 1e-12);
		ENGINE_CHECK_EQ(record.parent, parent);
		ENGINE_CHECK_EQ(record.name, std::string("Posts"));
		ENGINE_CHECK(record.components.mesh == s.scene().inspect(set)->components.mesh && !record.components.instances);
		ENGINE_REQUIRE(record.components.colliders.size() == 1); // They collide as they did in the set.
		ENGINE_CHECK(record.components.colliders[0].shape == ColliderShape::Sphere);
	}
	// And back into the set: the same placements at its end.
	s.selection_set().set(std::vector<EntityId>{made[0], made[1], set});
	const auto gathered = s.gather_into_set();
	ENGINE_REQUIRE(gathered);
	ENGINE_CHECK_EQ(gathered.value(), set);
	ENGINE_CHECK_EQ(count(s, set), std::size_t(5));
	ENGINE_CHECK(!s.scene().contains(made[0]));
	ENGINE_CHECK_NEAR(x_of(s, set, 3), three.matrix[12], 1e-9);
	ENGINE_REQUIRE(s.undo());
	ENGINE_REQUIRE(s.undo());
	auto after = s.scene().snapshot();
	after.next_id = before.next_id; // Ids are never given twice.
	ENGINE_CHECK(after == before);
	// A stretched set turned under its placements would shear them.
	Transform turned = at(0);
	turned.rotation = {0, std::sin(0.4), 0, std::cos(0.4)};
	const auto flat = make_set(s, "Flat", {turned}, at(0, 0, 0, {4, 1, 1}));
	s.select_instance(flat, 0);
	ENGINE_CHECK(!s.break_out_instances());
	ENGINE_CHECK_EQ(count(s, flat), std::size_t(1));
}
ENGINE_TEST(entities_are_gathered_into_a_new_set_when_nothing_is_lost) {
	EditorSession s;
	const auto parent = make(s, "Parent", at(5));
	std::vector<EntityId> pieces;
	Components look{MeshComponent{BuiltinMesh::Cube}, {}, {}};
	look.colliders = {ColliderComponent{}};
	{ // One step: the history keeps 128.
		ScopedTransaction transaction(s, "Bricks");
		for (int i = 0; i < 300; ++i) pieces.push_back(make(s, "Brick", at(i * 1.1, 0.1 * i), parent, look));
	}
	s.selection_set().set(pieces);
	const auto steps = s.history_position();
	const auto set = s.gather_into_set();
	ENGINE_REQUIRE(set);
	ENGINE_CHECK_EQ(s.history_position(), steps + 1);
	ENGINE_CHECK_EQ(last_step(s), std::string("Gather 300 Entities into Instance Set"));
	const auto record = *s.scene().inspect(set.value());
	ENGINE_CHECK_EQ(record.parent, parent);
	ENGINE_CHECK_EQ(record.components.instances->placements.size(), std::size_t(300));
	ENGINE_CHECK(record.components.instances->placements[7] == at(7 * 1.1, 0.1 * 7)); // To the last bit.
	ENGINE_CHECK(record.components.instances->collide == InstanceCollision::Box);
	ENGINE_CHECK(s.selected().wholly(set.value()));
	ENGINE_CHECK_EQ(s.scene().size(), std::size_t(2));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(s.scene().size(), std::size_t(301));
	// Under different parents the set stands at the root, and they where they stood.
	const auto free = make(s, "Free", at(-3), 0, look);
	s.selection_set().set(std::vector<EntityId>{pieces[2], free});
	const auto mixed = s.gather_into_set();
	ENGINE_REQUIRE(mixed);
	ENGINE_CHECK_EQ(s.scene().inspect(mixed.value())->parent, EntityId(0));
	ENGINE_CHECK_NEAR(x_of(s, mixed.value(), 0), 5 + 2.2, 1e-12);
	ENGINE_CHECK_NEAR(x_of(s, mixed.value(), 1), -3, 1e-12);
	// Refused, and nothing changed: another look, a child, a light.
	const auto revision = s.commands().revision();
	auto red = look;
	red.mesh->color = {1, 0, 0};
	const auto other = make(s, "Red", {}, 0, red);
	const auto mother = make(s, "Mother", {}, 0, look), child = make(s, "Child", {}, mother, look);
	auto lit = look;
	lit.light = LightComponent{};
	const auto lamp = make(s, "Lamp", {}, 0, lit);
	const auto now = s.scene().snapshot();
	for (const auto bad : {other, mother, lamp}) {
		s.selection_set().set(std::vector<EntityId>{child, bad});
		ENGINE_CHECK(!s.gather_into_set());
	}
	ENGINE_CHECK(s.scene().snapshot() == now);
	ENGINE_CHECK(s.commands().revision() > revision);
}

// ---- Play, files, the hierarchy ----
ENGINE_TEST(edits_in_play_leave_the_scenes_marks_alone) {
	EditorSession s;
	const auto set = make_set(s, "Posts", row(6));
	s.select_instance(set, 1);
	s.hide_selection();
	s.select_instance(set, 4);
	ENGINE_REQUIRE(s.play());
	ENGINE_CHECK((selected(s, set) == Indices{4})); // The same placement in the running copy.
	ENGINE_REQUIRE(s.begin_drag("Move"));
	ENGINE_REQUIRE(s.update_drag(translation(0, 2)));
	ENGINE_REQUIRE(s.end_drag());
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK((selected(s, set) == Indices{4})); // No index moved.
	ENGINE_CHECK_NEAR(y_of(s, set, 4), 0, 1e-12);
	ENGINE_REQUIRE(s.play());
	ENGINE_REQUIRE(s.execute(commands::RemoveInstances{set, {0, 1}}));
	ENGINE_CHECK((selected(s, set) == Indices{2}));
	ENGINE_CHECK((hidden(s, set) == Hidden{1})); // The edited scene's.
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK(s.selected().empty()); // 2 is another placement here.
	ENGINE_CHECK((hidden(s, set) == Hidden{1}));
	ENGINE_CHECK_EQ(count(s, set), std::size_t(6));
}
// Milestone 12, slice 4: what the edited scene's pieces collide with follows each edit, and the run's edits stay in the run.
ENGINE_TEST(pieces_collide_as_edited_through_undo_play_and_stop) {
	EditorSession s;
	const auto set = make_set(s, "Posts", row(6), {}, 0, BuiltinMesh::Cube, InstanceCollision::Box);
	const auto top = [&](double x) {
		const auto hit = s.physics_bridge().raycast({float(x), 20, 0}, {0, -1, 0}, 100);
		return hit && hit->entity == set ? double(hit->point.y) : -100.0;
	};
	(void)frame_of(s);
	ENGINE_CHECK_NEAR(top(3), 0.5, 1e-4);
	s.select_instance(set, 1);
	ENGINE_REQUIRE(s.begin_drag("Move"));
	ENGINE_REQUIRE(s.update_drag(translation(0, 2)));
	(void)frame_of(s);
	ENGINE_CHECK_NEAR(top(3), 2.5, 1e-4); // While it is dragged.
	ENGINE_REQUIRE(s.end_drag());
	ENGINE_REQUIRE(s.undo());
	(void)frame_of(s);
	ENGINE_CHECK_NEAR(top(3), 0.5, 1e-4);
	s.selection_set().set(set);
	ENGINE_REQUIRE(s.begin_drag("Move"));
	ENGINE_REQUIRE(s.update_drag(translation(0, 1)));
	ENGINE_REQUIRE(s.end_drag());
	(void)frame_of(s);
	ENGINE_CHECK_NEAR(top(3), 1.5, 1e-4);

	ENGINE_REQUIRE(s.play());
	ENGINE_CHECK_NEAR(top(3), 1.5, 1e-4); // Before the first tick.
	ENGINE_REQUIRE(s.execute(commands::RemoveInstances{set, {1}}));
	s.update(std::chrono::nanoseconds(50'000'000));
	ENGINE_CHECK_EQ(top(3), -100.0);
	ENGINE_CHECK_NEAR(top(6), 1.5, 1e-4);
	ENGINE_REQUIRE(s.stop());
	(void)frame_of(s);
	ENGINE_CHECK_NEAR(top(3), 1.5, 1e-4);
	ENGINE_CHECK(s.physics_bridge().issues().empty());
}
ENGINE_TEST(stop_drops_only_the_selection_of_sets_the_run_renumbered) {
	EditorSession s;
	const auto a = make_set(s, "A", row(6)), b = make_set(s, "B", row(6), at(0, 0, 9)), c = make_set(s, "C", row(6), at(0, 0, 18));
	const auto select_all_three = [&] {
		s.select_instance(a, 1);
		s.click({b, 2}, true);
		s.click({c, 3}, true);
	};
	select_all_three();
	ENGINE_REQUIRE(s.play());
	ENGINE_REQUIRE(s.execute(commands::RemoveInstances{b, {0}}));
	ENGINE_REQUIRE(s.execute(commands::AddInstances{c, row(2)})); // Moves no index.
	s.click({c, 7}, true);
	ENGINE_CHECK((selected(s, c) == Indices{3, 7}));
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK((selected(s, a) == Indices{1}));
	ENGINE_CHECK(!s.selected().contains(b));
	ENGINE_CHECK((selected(s, c) == Indices{3})); // The run's own one went with it.
	// A restarted run numbers them as the scene does again.
	select_all_three();
	ENGINE_REQUIRE(s.play());
	ENGINE_REQUIRE(s.execute(commands::RemoveInstances{b, {0}}));
	ENGINE_REQUIRE(s.restart());
	ENGINE_CHECK(!s.selected().contains(b));
	ENGINE_CHECK((selected(s, a) == Indices{1}));
	s.click({b, 4}, true);
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK((selected(s, b) == Indices{4}));
	ENGINE_CHECK((selected(s, a) == Indices{1}));
	// Hidden in Play: those the scene has, by its numbering, and no others.
	ENGINE_REQUIRE(s.play());
	ENGINE_REQUIRE(s.execute(commands::RemoveInstances{b, {0}}));
	ENGINE_REQUIRE(s.execute(commands::AddInstances{c, row(2)}));
	s.select_instance(a, 5);
	s.click({b, 1}, true);
	s.click({c, 7}, true);
	s.hide_selection();
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK((hidden(s, a) == Hidden{5}));
	ENGINE_CHECK(s.hidden_instances(b) == nullptr);
	ENGINE_CHECK(s.hidden_instances(c) == nullptr);
}
ENGINE_TEST(placements_of_several_sets_are_edited_together) {
	// What the Inspector's Instance section does: every selected placement of every set shown, one command a set.
	EditorSession s;
	const auto a = make_set(s, "A", row(4)), b = make_set(s, "B", row(4), at(0, 0, 9)), whole = make_set(s, "Whole", row(4)), plain = make(s, "Plain");
	s.select_instance(a, 3);
	s.click({a, 1}, true);
	s.click({whole, std::nullopt}, true);
	s.click({plain, std::nullopt}, true);
	s.click({b, 2}, true);
	const auto placed = s.selected_placements(s.selected().items());
	ENGINE_REQUIRE(placed.size() == 3);
	ENGINE_CHECK(placed[0].set == a && placed[0].index == 3u);
	ENGINE_CHECK(placed[1].set == a && placed[1].index == 1u);
	ENGINE_CHECK(placed[2].set == b && placed[2].index == 2u); // The primary one is last.
	ENGINE_CHECK(placed[1].placement == placements(s, a)[1]);
	std::vector<commands::Command> edits;
	for (const auto& p : placed) {
		auto t = p.placement;
		t.position.y = 5;
		edits.emplace_back(commands::SetInstanceTransforms{p.set, {p.index}, {t}});
	}
	edits = merge_instance_edits(std::move(edits));
	ENGINE_CHECK_EQ(edits.size(), std::size_t(2));
	const auto steps = s.history_position();
	ENGINE_REQUIRE(s.execute(std::span<const commands::Command>(edits), "Change Position"));
	ENGINE_CHECK_EQ(s.history_position(), steps + 1);
	for (const std::uint32_t i : {0u, 1u, 2u, 3u}) {
		ENGINE_CHECK_NEAR(placements(s, a)[i].position.y, i == 1 || i == 3 ? 5.0 : 0.0, 1e-12);
		ENGINE_CHECK_NEAR(placements(s, b)[i].position.y, i == 2 ? 5.0 : 0.0, 1e-12);
	}
	const std::vector<EntityId> only{a};
	ENGINE_CHECK_EQ(s.selected_placements(only).size(), std::size_t(2)); // Those of the sets asked for: locked details.
}
ENGINE_TEST(edited_sets_survive_save_and_load) {
	const auto folder = fresh_folder("save");
	EditorSession s;
	const auto set = make_set(s, "Posts", row(40), at(1, 2, 3));
	s.selection_set().set_instances(set, Indices{3, 9, 20});
	ENGINE_REQUIRE(s.begin_drag("Move", true));
	ENGINE_REQUIRE(s.update_drag(translation(0.1, 0.2, 0.3)));
	ENGINE_REQUIRE(s.end_drag());
	s.selection_set().set_instances(set, Indices{0, 41});
	ENGINE_REQUIRE(s.delete_selection());
	ENGINE_REQUIRE(s.save(folder / "a.scene"));
	EditorSession other;
	ENGINE_REQUIRE(other.load(folder / "a.scene"));
	ENGINE_CHECK(other.scene().snapshot() == s.scene().snapshot());
	ENGINE_CHECK_EQ(count(other, set), std::size_t(41));
	std::filesystem::remove_all(folder);
}
ENGINE_TEST(the_hierarchy_has_one_row_a_set_with_its_count) {
	EditorSession s;
	const auto set = make_set(s, "Building_07", row(412));
	const auto plain = make(s, "Plain");
	ENGINE_CHECK_EQ(row_label(*s.scene().inspect(set)), std::string("Building_07: 412 instances"));
	ENGINE_CHECK_EQ(row_label(*s.scene().inspect(plain)), std::string("Plain"));
	HierarchyRows rows;
	ENGINE_CHECK_EQ(rows.update(s.scene(), s.view_state().folders, s.folders_revision(), {}).size(), std::size_t(2));
	auto record = *s.scene().inspect(set);
	record.components.instances->placements = InstanceList(row(1));
	ENGINE_CHECK_EQ(row_label(record), std::string("Building_07: 1 instance"));
}

// ---- Times ----
// Criterion 8 for an instance set: a gizmo step of one placement (the move and the dirty check of the window's title)
// under 4 ms with 20,000 pieces on the reference PC (5800X), in one set and in 200. Picks and the rest are printed. This
// case runs with no other beside it.
ENGINE_TEST(an_instance_of_twenty_thousand_is_dragged_within_its_time) {
	for (const std::size_t sets : {std::size_t(1), std::size_t(200)}) {
		EditorSession s;
		std::vector<EntityId> ids;
		for (std::size_t k = 0; k < sets; ++k) {
			std::vector<Transform> places;
			for (std::size_t i = k; i < 20000; i += sets) places.push_back(at(double(i % 142) * 2, 0, double(i / 142) * 2));
			ids.push_back(make_set(s, "Set " + std::to_string(k), places));
		}
		const auto set = ids[sets / 2];
		const auto index = std::uint32_t(count(s, set) / 2);
		s.mark_clean();
		look_at(s, {142, 0, 142}, 120);
		(void)frame_of(s);
		std::vector<double> steps, frames, picks;
		const double picked_one = ms([&] { s.select_instance(set, index); });
		ENGINE_REQUIRE(s.begin_drag("Move"));
		for (int i = 1; i <= 101; ++i) {
			steps.push_back(ms([&] {
				ENGINE_REQUIRE(s.update_drag(translation(i * 0.1)));
				ENGINE_CHECK(s.dirty());
			}));
			frames.push_back(ms([&] { ENGINE_REQUIRE(s.frame(16.0 / 9)); }));
		}
		ENGINE_REQUIRE(s.update_drag(translation(0)));
		ENGINE_CHECK(!s.dirty()); // Back where it was saved.
		ENGINE_REQUIRE(s.update_drag(translation(1)));
		ENGINE_REQUIRE(s.end_drag());
		const auto frame = frame_of(s, 16.0 / 9);
		const double first_pick = ms([&] { (void)s.pick_object(*frame, 0, 0); });
		for (int i = 0; i < 21; ++i) picks.push_back(ms([&] { (void)s.pick_object(*frame, i * 0.04, -0.2); }));
		const double duplicated = ms([&] { ENGINE_REQUIRE(s.duplicate_selection()); });
		const double removed = ms([&] { ENGINE_REQUIRE(s.delete_selection()); });
		s.select_instance(set, index);
		const double hid = ms([&] { s.hide_selection(); });
		const double step = median(steps);
		std::cout << "20000 pieces in " << sets << " set(s): a drag step of one instance, median " << step << " ms, most " << std::ranges::max(steps) << "; the session's frame during it, median "
				  << median(frames) << "; pick, median " << median(picks) << ", the first " << first_pick << "; select " << picked_one << ", duplicate " << duplicated << ", delete " << removed
				  << ", hide " << hid << " ms\n";
		ENGINE_CHECK(step < 4);
		ENGINE_CHECK(median(picks) < 2);
	}
}
