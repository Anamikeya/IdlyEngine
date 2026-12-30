// Interactive objects in the editor, without a window (Milestone 14, slice 5a): object files with undo, points moved by hand,
// objects placed and made, what the panel says of them, the preview, and files that change while the game runs. On the
// interaction proof's room and mannequin, in a copy of its project for each case.
#include "engine/test/test.h"
#include "child_process.h"

#include <engine/editor/EditorPrefs.hpp>
#include <engine/editor/EditorSession.hpp>
#include <engine/editor/InteractionView.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::editor;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {
void note(const std::string& text)
{
	if (!text.empty()) std::printf("    %s\n", text.c_str());
}
struct Room {
	fs::path folder;
	EditorSession s;
	InteractionView view;
	double now = 0;
	explicit Room(const std::string& name, const char* scene = "third_person.scene") : folder(fs::temp_directory_path() / ("engine-editor-interactions-" + name))
	{
		fs::remove_all(folder);
		fs::copy(GAMEENGINE_PROOF_PROJECT, folder, fs::copy_options::recursive);
		ENGINE_REQUIRE(s.open_project(folder));
		ENGINE_REQUIRE(s.load(folder / "Scenes" / scene));
	}
	~Room()
	{
		std::error_code ec;
		fs::remove_all(folder, ec);
	}
	fs::path file(const std::string& name) const { return folder / "Assets" / "objects" / (name + ".object"); }
	std::string text(const std::string& name) const
	{
		const auto read = read_text_file(file(name));
		ENGINE_REQUIRE(read);
		return read.value();
	}
	// As another program saves it: later than what was there, whatever the disk's clock says.
	void write(const std::string& name, const std::string& text)
	{
		const auto before = fs::last_write_time(file(name));
		std::ofstream(file(name), std::ios::binary) << text;
		fs::last_write_time(file(name), before + 2s);
	}
	EntityId object(const std::string& key) const
	{
		const auto id = s.scene().find_by_key(key);
		ENGINE_REQUIRE(id != 0);
		return id;
	}
	assets::AssetId asset(const std::string& path)
	{
		const auto meta = s.content().database()->find(path);
		ENGINE_REQUIRE(meta);
		return meta->id;
	}
	// Frames of the panel until what is wrong with the scene is known again.
	void look(EntityId id)
	{
		s.select(id);
		for (int i = 0; i < 400 && (i < 2 || !view.findings_known()); ++i) view.update(s, now += 0.05);
		ENGINE_REQUIRE(view.findings_known());
	}
	const InteractionView::Row& action(const std::string& id) const
	{
		const auto row = std::ranges::find(view.actions(), id, &InteractionView::Row::id);
		ENGINE_REQUIRE(row != view.actions().end());
		return *row;
	}
	const SpotMarker& marker(const std::string& name) const
	{
		const auto m = std::ranges::find_if(view.markers(), [&](const SpotMarker& each) { return each.spot.name == name; });
		ENGINE_REQUIRE(m != view.markers().end());
		return *m;
	}
};
WorldTransform moved(WorldTransform w, double x, double y, double z)
{
	w.matrix[12] += x;
	w.matrix[13] += y;
	w.matrix[14] += z;
	return w;
}
// Turned about the world's up axis, where it is.
WorldTransform turned(WorldTransform w, double degrees)
{
	const double a = degrees * 3.14159265358979 / 180, c = std::cos(a), s = std::sin(a);
	for (int axis = 0; axis < 3; ++axis) {
		const double x = w.matrix[axis * 4], z = w.matrix[axis * 4 + 2];
		w.matrix[axis * 4] = c * x + s * z;
		w.matrix[axis * 4 + 2] = -s * x + c * z;
	}
	return w;
}
std::vector<std::string> lines_of(const std::string& text)
{
	std::vector<std::string> out{""};
	for (const char c : text) {
		if (c == '\n') out.emplace_back();
		else out.back() += c;
	}
	return out;
}
// The one line in which two texts differ; the case stops when it is not one.
std::pair<std::string, std::string> changed_line(const std::string& before, const std::string& after)
{
	const auto a = lines_of(before), b = lines_of(after);
	ENGINE_REQUIRE(a.size() == b.size());
	std::pair<std::string, std::string> out;
	int count = 0;
	for (std::size_t i = 0; i < a.size(); ++i)
		if (a[i] != b[i]) {
			++count;
			out = {a[i], b[i]};
		}
	ENGINE_REQUIRE(count == 1);
	return out;
}
double distance(const WorldTransform& a, const WorldTransform& b) { return std::hypot(a.matrix[12] - b.matrix[12], a.matrix[13] - b.matrix[13], a.matrix[14] - b.matrix[14]); }
const renderer::RenderObject* drawn(const renderer::FrameSnapshot& frame, EntityId id)
{
	const auto at = std::ranges::find(frame.objects, id, &renderer::RenderObject::entity);
	return at == frame.objects.end() ? nullptr : &*at;
}
} // namespace

ENGINE_TEST(a_dragged_point_changes_its_line_alone_in_one_step) {
	Room r("drag");
	const auto before = r.text("chair");
	const auto chair = r.object("chair");
	const SpotRef seat{chair, "seat"};
	const auto start = r.s.spot_world(seat);
	ENGINE_REQUIRE(start);
	const auto steps = r.s.history_position();
	const auto scene = r.s.scene_revision();

	ENGINE_REQUIRE(r.s.begin_spot_drag(seat));
	ENGINE_CHECK(!r.s.begin_spot_drag(seat));
	for (int i = 1; i <= 10; ++i) ENGINE_CHECK(r.s.update_spot_drag(moved(*start, 0.005 * i, 0, 0.003 * i)));
	const auto shown = r.s.spot_world(seat);
	ENGINE_REQUIRE(shown);
	ENGINE_CHECK_NEAR(distance(*shown, moved(*start, 0.05, 0, 0.03)), 0, 0.001);
	ENGINE_CHECK_EQ(r.text("chair"), before); // Nothing is written on the way.
	ENGINE_REQUIRE(r.s.end_spot_drag());
	ENGINE_CHECK(!r.s.dragging_spot());

	const auto after = r.text("chair");
	const auto line = changed_line(before, after);
	ENGINE_CHECK_EQ(line.first, std::string("point seat at 0 0 0.235 yaw 0                # to be held: the clip's hips are so far behind the feet"));
	// The chair is turned half round: what goes to +X in the world goes to -X in it.
	ENGINE_CHECK_EQ(line.second, std::string("point seat at -0.05 0 0.205 yaw 0            # to be held: the clip's hips are so far behind the feet"));
	ENGINE_CHECK_EQ(r.s.history_position(), steps + 1);
	ENGINE_CHECK(r.s.history_names().back() == std::string("Move Point seat of chair"));
	ENGINE_CHECK_EQ(r.s.scene_revision(), scene);

	ENGINE_REQUIRE(r.s.undo());
	ENGINE_CHECK_EQ(r.text("chair"), before);
	ENGINE_CHECK_NEAR(distance(*r.s.spot_world(seat), *start), 0, 1e-9);
	ENGINE_REQUIRE(r.s.redo());
	ENGINE_CHECK_EQ(r.text("chair"), after);
}

ENGINE_TEST(a_drag_let_go_where_it_began_or_cancelled_changes_nothing) {
	Room r("cancel");
	const auto before = r.text("chair");
	const SpotRef seat{r.object("chair"), "seat"};
	const auto start = *r.s.spot_world(seat);
	const auto steps = r.s.history_position();
	ENGINE_REQUIRE(r.s.begin_spot_drag(seat));
	ENGINE_CHECK(r.s.update_spot_drag(moved(start, 1, 0, 0)));
	ENGINE_CHECK(r.s.update_spot_drag(start));
	ENGINE_CHECK(r.s.end_spot_drag());
	ENGINE_REQUIRE(r.s.begin_spot_drag(seat));
	ENGINE_CHECK(r.s.update_spot_drag(moved(start, 1, 0, 0)));
	r.s.cancel_spot_drag();
	ENGINE_CHECK_NEAR(distance(*r.s.spot_world(seat), start), 0, 1e-12);
	ENGINE_CHECK(!r.s.end_spot_drag());
	ENGINE_CHECK(!r.s.begin_spot_drag({r.object("chair"), "nothing"}));
	ENGINE_CHECK(!r.s.begin_spot_drag({r.s.scene().ids().front(), "seat"}));
	ENGINE_CHECK_EQ(r.text("chair"), before);
	ENGINE_CHECK_EQ(r.s.history_position(), steps);
}

ENGINE_TEST(points_are_turned_as_their_use_allows) {
	Room r("turn");
	const auto chair = r.object("chair");
	const auto turn = [&](const SpotRef& spot, double degrees) {
		const auto start = *r.s.spot_world(spot);
		const auto to = turned(start, degrees);
		ENGINE_REQUIRE(r.s.begin_spot_drag(spot));
		ENGINE_REQUIRE(r.s.update_spot_drag(to));
		ENGINE_REQUIRE(r.s.end_spot_drag());
		const auto now = *r.s.spot_world(spot);
		double off = 0;
		for (int i = 0; i < 12; ++i) off = std::max(off, std::abs(now.matrix[i] - to.matrix[i]));
		return off;
	};
	ENGINE_CHECK(turn({chair, "seat"}, 30) < 0.002);
	ENGINE_CHECK(r.text("chair").find("point seat at 0 0 0.235 yaw 30 ") != std::string::npos);
	ENGINE_CHECK(turn({chair, "rail"}, 25) < 0.003); // `rot -25 180 0`
	ENGINE_CHECK(r.text("chair").find("point rail at 0 0.86 -0.205 rot ") != std::string::npos);
	// On a part that is turned itself, and a place, which had no turn and gets one.
	ENGINE_CHECK(turn({r.object("door"), "handle_near"}, -40) < 0.003);
	ENGINE_CHECK(turn({r.object("drawer"), "inside", true}, 15) < 0.003);
	ENGINE_CHECK(r.s.history_names().back() == std::string("Move Place inside of drawer"));
	// One that stands does not get to lie down: a tilt is left out.
	const SpotRef left{chair, "left"};
	auto tilted = *r.s.spot_world(left);
	std::swap(tilted.matrix[4], tilted.matrix[8]);
	std::swap(tilted.matrix[5], tilted.matrix[9]);
	std::swap(tilted.matrix[6], tilted.matrix[10]);
	ENGINE_REQUIRE(r.s.begin_spot_drag(left));
	ENGINE_REQUIRE(r.s.update_spot_drag(tilted));
	ENGINE_REQUIRE(r.s.end_spot_drag());
	const auto data = r.s.object_data(chair);
	const auto turned_to = data->point("left")->rotation.value();
	ENGINE_CHECK_EQ(turned_to[0], 0.0);
	ENGINE_CHECK_EQ(turned_to[2], 0.0);
}

ENGINE_TEST(forty_chairs_follow_one_file) {
	Room r("forty");
	const auto chair = r.object("chair");
	const auto component = *r.s.scene().inspect(chair)->components.interact;
	commands::CreateEntities many;
	for (int i = 0; i < 39; ++i) {
		commands::CreateEntity c;
		c.name = "Chair " + std::to_string(i);
		c.transform.position = {20.0 + i, 0, 5};
		c.components.interact = component;
		c.components.interact->key = "row_" + std::to_string(i);
		many.entities.push_back(c);
	}
	const auto made = r.s.execute(std::move(many), "Chairs");
	ENGINE_REQUIRE(made);
	auto chairs = made.value().created;
	chairs.push_back(chair);
	ENGINE_REQUIRE(chairs.size() == std::size_t(40));
	std::vector<WorldTransform> before;
	for (const auto id : chairs) before.push_back(*r.s.spot_world({id, "eye"}));
	const auto steps = r.s.history_position();
	ENGINE_REQUIRE(r.s.begin_spot_drag({chairs[7], "eye"}));
	ENGINE_REQUIRE(r.s.update_spot_drag(moved(before[7], 0, 0.1, 0)));
	for (std::size_t i = 0; i < chairs.size(); ++i) ENGINE_CHECK_NEAR(distance(*r.s.spot_world({chairs[i], "eye"}), before[i]), 0.1, 1e-6); // Under the hand already.
	ENGINE_REQUIRE(r.s.end_spot_drag());
	for (std::size_t i = 0; i < chairs.size(); ++i) ENGINE_CHECK_NEAR(distance(*r.s.spot_world({chairs[i], "eye"}), before[i]), 0.1, 1e-6);
	ENGINE_CHECK_EQ(r.s.history_position(), steps + 1);
	ENGINE_REQUIRE(r.s.undo());
	for (std::size_t i = 0; i < chairs.size(); ++i) ENGINE_CHECK_NEAR(distance(*r.s.spot_world({chairs[i], "eye"}), before[i]), 0, 1e-9);
}

ENGINE_TEST(another_scene_that_shares_the_file_sees_it_too) {
	Room r("scenes");
	const SpotRef eye{r.object("chair"), "eye"};
	const auto start = *r.s.spot_world(eye);
	ENGINE_REQUIRE(r.s.begin_spot_drag(eye));
	ENGINE_REQUIRE(r.s.update_spot_drag(moved(start, 0, 0.05, 0)));
	ENGINE_REQUIRE(r.s.end_spot_drag());
	ENGINE_CHECK(!r.s.dirty()); // The file is saved, and the scene is as it was.
	ENGINE_REQUIRE(r.s.load(r.folder / "Scenes" / "first_person.scene"));
	const auto there = r.object("chair");
	ENGINE_CHECK_NEAR(r.s.object_data(there)->point("eye")->at[1], 1.35, 1e-9);
}

ENGINE_TEST(a_step_is_undone_though_the_file_was_changed_since) {
	Room r("foreign");
	const SpotRef seat{r.object("chair"), "seat"};
	const auto start = *r.s.spot_world(seat);
	const auto move = [&](double by) {
		ENGINE_REQUIRE(r.s.begin_spot_drag(seat));
		ENGINE_REQUIRE(r.s.update_spot_drag(moved(start, 0, 0, by)));
		ENGINE_REQUIRE(r.s.end_spot_drag());
	};
	move(-0.05);
	// Somebody adds a line and mends another point.
	auto text = r.text("chair");
	text.replace(text.find("point eye at 0 1.30"), 19, "point eye at 0 1.40");
	text += "# a note of theirs\n";
	r.write("chair", text);
	r.s.update(600ms);
	ENGINE_REQUIRE(r.s.undo());
	const auto after = r.text("chair");
	ENGINE_CHECK(after.find("point seat at 0 0 0.235 yaw 0") != std::string::npos);
	ENGINE_CHECK(after.find("point eye at 0 1.40") != std::string::npos);
	ENGINE_CHECK(after.find("# a note of theirs") != std::string::npos);
	ENGINE_REQUIRE(r.s.redo());
	ENGINE_CHECK_EQ(r.text("chair"), text);
	// The seat itself was put elsewhere: the step is left out, says so, and is in nobody's way.
	auto theirs = text;
	theirs.replace(theirs.find("point seat at 0 0 0.285"), 23, "point seat at 0 0 0.111");
	r.write("chair", theirs);
	r.s.update(600ms);
	const auto steps = r.s.history_position();
	const auto undone = r.s.undo();
	ENGINE_REQUIRE(!undone);
	ENGINE_CHECK(undone.error().message.find("objects/chair.object has been changed by something else since") != std::string::npos);
	ENGINE_CHECK_EQ(r.text("chair"), theirs);
	ENGINE_CHECK_EQ(r.s.history_position(), steps - 1);
}

// Theirs came a moment ago: nobody has looked at the file since.
ENGINE_TEST(another_programs_move_is_not_undone_though_it_was_not_seen_yet) {
	Room r("unseen");
	const SpotRef seat{r.object("chair"), "seat"};
	ENGINE_REQUIRE(r.s.begin_spot_drag(seat));
	ENGINE_REQUIRE(r.s.update_spot_drag(moved(*r.s.spot_world(seat), 0, 0, -0.05)));
	ENGINE_REQUIRE(r.s.end_spot_drag());
	ENGINE_REQUIRE(r.s.object_data(r.object("chair"))); // Read, and kept.
	auto theirs = r.text("chair");
	theirs.replace(theirs.find("point seat at 0 0 0.285"), 23, "point seat at 0 0 0.111");
	r.write("chair", theirs);
	ENGINE_CHECK(!r.s.undo());
	ENGINE_CHECK_EQ(r.text("chair"), theirs);
	ENGINE_CHECK_NEAR(r.s.object_data(r.object("chair"))->point("seat")->at[2], 0.111, 1e-9);
}

// A file that had a mistake is a mistake again when its mending is undone, and older steps can still be.
ENGINE_TEST(a_mended_file_does_not_stop_undo) {
	Room r("mended");
	ENGINE_REQUIRE(r.s.create("Cube"));
	const auto cubes = r.s.scene().ids().size();
	const auto good = r.text("chair"), broken = "nonsense\n" + good;
	r.write("chair", broken);
	const auto id = r.asset("objects/chair.object");
	ENGINE_REQUIRE(r.s.save_object(id, good));
	ENGINE_CHECK(r.s.object_data(r.object("chair")));
	ENGINE_REQUIRE(r.s.undo());
	ENGINE_CHECK_EQ(r.text("chair"), broken); // To the letter.
	std::string why;
	ENGINE_CHECK(!r.s.object_data(r.object("chair"), &why));
	ENGINE_CHECK(!why.empty());
	ENGINE_REQUIRE(r.s.undo());
	ENGINE_CHECK_EQ(r.s.scene().ids().size(), cubes - 1);
	ENGINE_REQUIRE(r.s.redo());
	ENGINE_REQUIRE(r.s.redo());
	ENGINE_CHECK_EQ(r.text("chair"), good);
	ENGINE_CHECK(r.s.object_data(r.object("chair")));

	// The file it was based on is gone when its text comes back.
	const auto base = r.s.create_object("objects/base.object", "ENGINE_OBJECT 1\nname \"Base\"\n");
	ENGINE_REQUIRE(base);
	const std::string on_base = "ENGINE_OBJECT 1\nbased_on \"objects/base.object\"\nname \"One\"\n", alone = "ENGINE_OBJECT 1\nname \"One\"\n";
	const auto one = r.s.create_object("objects/one.object", on_base);
	ENGINE_REQUIRE(one);
	ENGINE_REQUIRE(r.s.save_object(one.value(), alone));
	fs::remove(r.file("base"));
	fs::remove(r.folder / "Assets/objects/base.object.meta");
	ENGINE_REQUIRE(r.s.rescan_assets());
	ENGINE_REQUIRE(r.s.undo());
	ENGINE_CHECK_EQ(r.text("one"), on_base);
	ENGINE_REQUIRE(r.s.redo());
	ENGINE_CHECK_EQ(r.text("one"), alone);
}

ENGINE_TEST(an_object_file_is_text_in_the_editor) {
	Room r("text");
	const auto id = r.asset("objects/chair.object");
	const auto before = r.s.script_text(id);
	ENGINE_REQUIRE(before);
	auto text = before.value();
	text.replace(text.find("name \"Chair\""), 12, "name \"Stool\"");
	ENGINE_REQUIRE(r.s.save_script(id, text));
	ENGINE_CHECK(r.s.object_data(r.object("chair"))->name == std::string("Stool"));
	const auto steps = r.s.history_position();
	const auto refused = r.s.save_script(id, text + "point again\n");
	ENGINE_REQUIRE(!refused);
	ENGINE_CHECK(refused.error().message.find("line ") != std::string::npos);
	ENGINE_CHECK_EQ(r.text("chair"), text);
	ENGINE_CHECK_EQ(r.s.history_position(), steps);
	ENGINE_REQUIRE(r.s.undo());
	ENGINE_CHECK_EQ(r.text("chair"), before.value());
}

// The Inspector's file field, and what the Script Editor asks while one types.
ENGINE_TEST(another_file_is_given_to_an_object) {
	Room r("assign");
	const auto lamp = r.object("lamp");
	ENGINE_REQUIRE(!r.s.scene().inspect(lamp)->components.interact->links.empty());
	const auto steps = r.s.history_position();
	ENGINE_REQUIRE(r.s.assign_object(lamp, r.asset("objects/chair.object")));
	ENGINE_CHECK_EQ(r.s.history_position(), steps + 1);
	const auto now = *r.s.scene().inspect(lamp)->components.interact;
	ENGINE_CHECK(now.object.path == std::string("objects/chair.object"));
	ENGINE_CHECK_EQ(now.key, std::string("lamp")); // What scripts and links call it by stays.
	ENGINE_CHECK(now.links.empty() && now.states.empty()); // A chair has no 'light'.
	const auto all = r.s.assets();
	const auto material = std::ranges::find(all, assets::AssetType::Material, &assets::AssetMetadata::type);
	ENGINE_REQUIRE(material != all.end());
	ENGINE_CHECK(!r.s.assign_object(lamp, material->id));
	ENGINE_REQUIRE(r.s.undo());
	ENGINE_CHECK(!r.s.scene().inspect(lamp)->components.interact->links.empty());

	const auto text = r.text("chair");
	const auto revision = r.s.objects_revision();
	auto longer = text;
	longer.insert(longer.find("point seat"), "point more at 0 0 0\n");
	const auto good = r.s.check_object(r.asset("objects/chair.object"), longer);
	if (!good) note(good.error().message);
	ENGINE_REQUIRE(good);
	ENGINE_CHECK(good.value()->point("more") != nullptr);
	ENGINE_CHECK(!r.s.check_object(r.asset("objects/chair.object"), text + "point\n"));
	ENGINE_CHECK_EQ(r.text("chair"), text);
	ENGINE_CHECK_EQ(r.s.objects_revision(), revision);
	ENGINE_CHECK(r.s.object_data(r.object("chair"))->point("more") == nullptr);
}

ENGINE_TEST(an_object_is_placed_from_its_file_in_one_step) {
	Room r("place");
	const std::string models = "models/block.obj"; // Its zero is in its middle: a quarter of a metre below it is its foot.
	fs::create_directories(r.folder / "Assets" / "models");
	std::ofstream(r.folder / "Assets" / models, std::ios::binary)
		<< "v -0.2 -0.25 -0.2\nv 0.2 -0.25 -0.2\nv 0.2 0.25 -0.2\nv -0.2 0.25 0.2\nf 1 3 2\nf 1 2 4\nf 2 3 4\nf 3 1 4\n";
	ENGINE_REQUIRE(r.s.rescan_assets());
	const auto cabinet = [&](const std::string& model) {
		return "ENGINE_OBJECT 1\nname \"Cabinet\"\nstate door closed open\npart body \"Body\" model \"" + model + "\" collide box\npart leaf \"Leaf\" model \"" + model +
			"\" collide hull\npose leaf door open at 0 0 0 rot 0 90 0 time 1\n";
	};
	const auto without = r.s.create_object("Objects/nothing.object", cabinet("models/none.glb"));
	ENGINE_REQUIRE(without);
	const auto refused = r.s.place_asset_at(without.value(), {});
	ENGINE_REQUIRE(!refused);
	ENGINE_CHECK(refused.error().message.find("models/none.glb") != std::string::npos);
	const auto id = r.s.create_object("Objects/cabinet.object", cabinet(models));
	ENGINE_REQUIRE(id);
	const auto count = r.s.scene().ids().size();
	const auto steps = r.s.history_position();
	const auto placed = r.s.place_asset_at(id.value(), {1, 0, 1});
	ENGINE_REQUIRE(placed);
	ENGINE_REQUIRE(placed.value().created.size() == std::size_t(3));
	const auto root = placed.value().created.front();
	ENGINE_CHECK_EQ(r.s.selection(), root);
	const auto record = *r.s.scene().inspect(root);
	ENGINE_CHECK_EQ(record.name, std::string("Cabinet"));
	ENGINE_REQUIRE(record.components.interact);
	ENGINE_CHECK_EQ(record.components.interact->key, std::string("cabinet"));
	ENGINE_CHECK_NEAR(record.transform.position.x, 1, 1e-9);
	ENGINE_CHECK_NEAR(record.transform.position.y, 0.25, 1e-6); // Its foot is on the ground it was put on.
	const auto data = r.s.object_data(root);
	const auto body = *r.s.scene().inspect(object_part(r.s.scene(), root, *data, "body")), leaf = *r.s.scene().inspect(object_part(r.s.scene(), root, *data, "leaf"));
	ENGINE_CHECK(body.components.mesh && body.components.mesh->mesh_asset.path == models);
	ENGINE_REQUIRE(body.components.colliders.size() == std::size_t(1));
	ENGINE_CHECK(body.components.colliders[0].shape == ColliderShape::Box);
	ENGINE_CHECK(!body.components.body); // It stands still.
	ENGINE_REQUIRE(leaf.components.colliders.size() == std::size_t(1));
	ENGINE_CHECK(leaf.components.colliders[0].shape == ColliderShape::Hull);
	ENGINE_CHECK(leaf.components.body && leaf.components.body->kind == BodyKind::Kinematic);
	ENGINE_CHECK_EQ(r.s.history_position(), steps + 1);
	const auto again = r.s.place_asset_at(id.value(), {2, 0, 1});
	ENGINE_REQUIRE(again);
	ENGINE_CHECK(r.s.scene().inspect(again.value().created.front())->components.interact->key == std::string("cabinet_2"));
	ENGINE_REQUIRE(r.s.undo());
	ENGINE_REQUIRE(r.s.undo());
	ENGINE_CHECK_EQ(r.s.scene().ids().size(), count);
	// A character's file is for a character.
	ENGINE_CHECK(!r.s.place_asset_at(r.asset("objects/mannequin.object"), {}));
}

ENGINE_TEST(each_point_says_what_it_is_for) {
	Room r("markers");
	r.look(r.object("chair"));
	using Kind = SpotMarker::Kind;
	ENGINE_CHECK_EQ(r.view.markers().size(), std::size_t(7));
	ENGINE_CHECK(r.marker("seat").kind == Kind::Body);
	ENGINE_CHECK_EQ(r.marker("seat").label, std::string("sits here"));
	ENGINE_CHECK(r.marker("left").kind == Kind::Stand);
	ENGINE_CHECK_EQ(r.marker("left").text, std::string("One stands here to begin 'Sit down'. One stands here again after 'Sit down'."));
	ENGINE_CHECK(r.marker("rail").kind == Kind::Hand);
	ENGINE_CHECK(r.marker("eye").kind == Kind::Look);
	ENGINE_CHECK_EQ(r.action("sit").title, std::string("Sit down"));
	ENGINE_CHECK_EQ(r.action("sit").text, std::string("First does 'Pull the chair out' if that can be done, walks to left or right, moves to seat, plays 'Sitting_Enter', spot becomes near, "
		"stays until one moves away, then stands at left or right, then spot is out."));
	// The outline is the mannequin's in the clip: its head over the seat, as high as somebody sitting.
	double top = -1e9;
	for (const auto& [a, b] : r.marker("seat").lines) top = std::max({top, a.y, b.y});
	ENGINE_CHECK(top > 1.1 && top < 1.5);
	ENGINE_CHECK(r.marker("seat").lines.size() > 20);
	// A child of it shows its object; nothing of a wall.
	r.s.select(r.s.scene().children_of(r.object("chair"))->front());
	r.view.update(r.s, r.now += 0.05);
	ENGINE_CHECK_EQ(r.view.object(), r.object("chair"));
	r.look(r.object("drawer"));
	ENGINE_CHECK(r.marker("inside").kind == Kind::Place);
	ENGINE_CHECK_EQ(r.marker("inside").lines.size(), std::size_t(12));
	r.s.select(3);
	r.view.update(r.s, r.now += 0.05);
	ENGINE_CHECK_EQ(r.view.object(), EntityId(0));
	ENGINE_CHECK(r.view.markers().empty());
}

ENGINE_TEST(what_is_wrong_stands_by_what_it_is_about) {
	Room r("findings");
	r.look(r.object("chair"));
	for (const auto& f : r.view.findings()) note(f.text());
	ENGINE_CHECK(r.view.findings().empty());
	// The rail goes out of the hand's reach, a clip is misspelt, and the key is gone.
	const SpotRef rail{r.object("chair"), "rail"};
	ENGINE_REQUIRE(r.s.begin_spot_drag(rail));
	ENGINE_REQUIRE(r.s.update_spot_drag(moved(*r.s.spot_world(rail), 0, 0, -0.9)));
	ENGINE_REQUIRE(r.s.end_spot_drag());
	auto text = r.text("chair");
	text.replace(text.find("Sitting_Enter"), 13, "Sitting_Entre");
	ENGINE_REQUIRE(r.s.save_object(r.asset("objects/chair.object"), text));
	auto interact = *r.s.scene().inspect(r.object("chair"))->components.interact;
	const auto chair = r.object("chair");
	interact.key.clear();
	ENGINE_REQUIRE(r.s.execute(commands::SetInteract{chair, interact}, "No Key"));
	ENGINE_CHECK((r.view.update(r.s, r.now += 0.01), !r.view.findings_known())); // Not at once.
	r.look(chair);
	ENGINE_CHECK_EQ(r.view.problems_of(r.marker("rail")).size(), std::size_t(2)); // In both actions that use it.
	ENGINE_CHECK(!r.action("pull").problems.empty());
	ENGINE_CHECK_EQ(r.action("sit").problems.size(), std::size_t(1)); // The clip.
	for (const auto& p : r.view.problems()) note(p);
	ENGINE_REQUIRE(r.view.problems().size() == std::size_t(1));
	ENGINE_CHECK(r.view.problems()[0] == std::string("it has a state or a place and no key, so nothing about it is remembered"));
	ENGINE_CHECK(std::ranges::any_of(r.view.findings(), [](const auto& f) { return f.what.find("Sitting_Entre") != std::string::npos; }));
}

// The scene is asked by running it, so many objects are many to ask; the time is printed, not judged.
ENGINE_TEST(one_chair_among_three_hundred_is_found_wrong) {
	Room r("many");
	const auto chair = r.object("chair");
	r.look(chair);
	note(std::to_string(r.s.scene().ids().size()) + " entities asked in " + std::to_string(r.view.findings_ms()) + " ms");
	EntityId last = 0;
	for (int i = 0; i < 300; ++i) {
		r.s.select(chair);
		ENGINE_REQUIRE(r.s.duplicate_selection());
		last = r.s.selection();
		auto at = *r.s.scene().local_transform(last);
		at.position = {20.0 + 2 * (i % 20), 0, 2.0 * (i / 20)};
		ENGINE_REQUIRE(r.s.execute(commands::SetTransform{last, at}));
	}
	auto keyless = *r.s.scene().inspect(last)->components.interact;
	keyless.key.clear();
	ENGINE_REQUIRE(r.s.execute(commands::SetInteract{last, keyless}, "No Key"));
	r.look(last);
	note(std::to_string(r.s.scene().ids().size()) + " entities asked in " + std::to_string(r.view.findings_ms()) + " ms");
	const auto unnamed = std::ranges::count_if(r.view.findings(), [](const auto& f) { return f.what.find("no key") != std::string::npos; });
	ENGINE_CHECK_EQ(unnamed, std::ptrdiff_t(1));
	ENGINE_CHECK(std::ranges::any_of(r.view.findings(), [&](const auto& f) { return f.entity == last && f.what.find("no key") != std::string::npos; }));
}

ENGINE_TEST(every_action_of_the_room_is_previewed) {
	Room r("preview");
	const auto scene = r.s.scene_revision();
	const auto steps = r.s.history_position();
	int played = 0;
	for (const auto id : r.s.scene().with<InteractComponent>()) {
		const auto data = r.s.object_data(id);
		if (data->character) continue;
		for (const auto& action : data->actions) {
			const auto shown = rehearse(r.s, id, action.id);
			note(std::to_string(id) + " " + data->name + "." + action.id + ": " + std::to_string(shown.frames.size()) + " ticks, " + std::to_string(int(shown.took_ms)) + " ms, looks at " + std::to_string(shown.start) + " " + shown.note + shown.problem);
			if (id == 23) { // The cup stands on the table there.
				ENGINE_CHECK(shown.problem.starts_with("Something is in the way"));
				continue;
			}
			ENGINE_CHECK_EQ(shown.problem, std::string());
			ENGINE_CHECK(shown.frames.size() > 20 && shown.frames.size() < 1000);
			ENGINE_CHECK(shown.start > 0);
			ENGINE_CHECK(!shown.phases.empty());
			++played;
		}
	}
	ENGINE_CHECK(played >= 10);
	ENGINE_CHECK_EQ(r.s.scene_revision(), scene);
	ENGINE_CHECK_EQ(r.s.history_position(), steps);
}

ENGINE_TEST(the_preview_is_what_is_drawn) {
	Room r("stand_in");
	const auto chair = r.object("chair");
	r.look(chair);
	EntityId person = 0;
	for (const auto id : r.s.scene().with<AnimatorComponent>()) person = id;
	const auto stood = *r.s.shown_world(person);
	r.view.preview(r.s, "sit");
	ENGINE_REQUIRE(r.view.shown_preview());
	ENGINE_REQUIRE(!r.view.shown_preview()->frames.empty());
	r.view.update(r.s, r.now += 0.05);
	ENGINE_CHECK_EQ(r.view.phase(), std::string("stays"));
	// Where the file keeps the body, as the marker says, and drawn so.
	const auto seat = r.marker("seat").world;
	const auto sits = *r.s.shown_world(person);
	ENGINE_CHECK_NEAR(distance(sits, seat), 0, 0.02);
	ENGINE_CHECK(distance(sits, stood) > 0.3);
	{
		const auto frame = r.s.frame(1.0);
		ENGINE_REQUIRE(frame);
		const auto* body = drawn(*frame.value(), person);
		ENGINE_REQUIRE(body && body->pose);
		ENGINE_CHECK_NEAR(distance(body->world, sits), 0, 1e-9);
	}
	// Through its times, and to the end by itself.
	r.view.set_time(0);
	r.view.update(r.s, r.now += 0.05);
	ENGINE_CHECK(distance(*r.s.shown_world(person), seat) > 0.2);
	r.view.run(true);
	for (int i = 0; i < 2000 && r.view.running(); ++i) r.view.update(r.s, r.now += 0.02);
	ENGINE_CHECK_EQ(r.view.time() + 1, r.view.shown_preview()->frames.size());
	// The seat is moved with the preview on: the body goes along under the hand.
	r.view.set_time(r.view.shown_preview()->start);
	r.view.update(r.s, r.now += 0.05);
	const SpotRef spot{chair, "seat"};
	const auto from = *r.s.spot_world(spot);
	ENGINE_REQUIRE(r.s.begin_spot_drag(spot));
	ENGINE_REQUIRE(r.s.update_spot_drag(moved(from, 0, 0, -0.05)));
	r.view.update(r.s, r.now += 5);
	ENGINE_CHECK_NEAR(distance(*r.s.shown_world(person), moved(from, 0, 0, -0.05)), 0, 0.02);
	ENGINE_CHECK_EQ(r.view.phase(), std::string("stays")); // The way there is another; the moment looked at is the same.
	r.s.cancel_spot_drag();
	r.view.update(r.s, r.now += 5);
	// The same with a way that is a good deal longer: as far into the same part of it.
	const auto last = r.view.shown_preview()->phases.back();
	r.view.set_time(last.from + 3);
	const SpotRef back{chair, "back"};
	const auto stand = *r.s.spot_world(back);
	ENGINE_REQUIRE(r.s.begin_spot_drag(back));
	ENGINE_REQUIRE(r.s.update_spot_drag(moved(stand, 0, 0, 0.3)));
	r.view.update(r.s, r.now += 5);
	const auto longer = r.view.shown_preview()->phases.back();
	ENGINE_CHECK_EQ(longer.name, last.name);
	ENGINE_CHECK(longer.from != last.from);
	ENGINE_CHECK_EQ(r.view.time(), longer.from + 3);
	r.s.cancel_spot_drag();
	// Something else is selected, or the game starts: all is where the scene has it.
	r.s.select(3);
	r.view.update(r.s, r.now += 0.05);
	ENGINE_CHECK(!r.view.shown_preview());
	ENGINE_CHECK(r.s.stand_ins().empty());
	ENGINE_CHECK_NEAR(distance(*r.s.shown_world(person), stood), 0, 1e-12);
}

// The object itself is dragged while its preview is on: it and who sits on it go along before the button is let go.
ENGINE_TEST(a_preview_follows_its_object_under_the_hand) {
	Room r("drag_previewed");
	const auto chair = r.object("chair");
	r.look(chair);
	EntityId person = 0;
	for (const auto id : r.s.scene().with<AnimatorComponent>()) person = id;
	r.view.preview(r.s, "sit");
	r.view.update(r.s, r.now += 0.05);
	const auto sat = *r.s.shown_world(person), stood = *r.s.shown_world(chair);
	WorldTransform by;
	for (int i = 0; i < 16; ++i) by.matrix[i] = i % 5 == 0;
	by.matrix[14] = 0.2;
	ENGINE_REQUIRE(r.s.begin_drag("Move"));
	ENGINE_REQUIRE(r.s.update_drag(by));
	r.view.update(r.s, r.now += 5);
	ENGINE_REQUIRE(r.view.shown_preview() && !r.view.shown_preview()->frames.empty());
	ENGINE_CHECK_NEAR(distance(*r.s.shown_world(chair), moved(stood, 0, 0, 0.2)), 0, 0.02);
	ENGINE_CHECK_NEAR(distance(*r.s.shown_world(person), moved(sat, 0, 0, 0.2)), 0, 0.02);
	ENGINE_REQUIRE(r.s.cancel_drag());
	r.view.update(r.s, r.now += 5);
	ENGINE_CHECK_NEAR(distance(*r.s.shown_world(chair), stood), 0, 0.02);
}

ENGINE_TEST(a_preview_says_why_it_cannot_be) {
	Room r("no_preview");
	const auto chair = r.object("chair");
	EntityId person = 0;
	for (const auto id : r.s.scene().with<AnimatorComponent>()) person = id;
	ENGINE_CHECK(rehearse(r.s, chair, "fly").problem.find("no action") != std::string::npos);
	ENGINE_REQUIRE(r.s.execute(commands::DeleteEntity{person}));
	const auto nobody = rehearse(r.s, chair, "sit");
	ENGINE_CHECK(nobody.frames.empty());
	ENGINE_CHECK(nobody.problem.find("nobody to do it") != std::string::npos);
	ENGINE_REQUIRE(r.s.undo());
	// Closed in on all sides.
	commands::CreateEntity wall;
	wall.name = "Block";
	wall.transform.position = {0, 1, 0};
	ColliderComponent box;
	box.half_extents = {3, 1, 3};
	wall.components.colliders = {box};
	ENGINE_REQUIRE(r.s.execute(wall));
	const auto shut = rehearse(r.s, chair, "sit");
	note(shut.problem);
	ENGINE_CHECK(!shut.problem.empty());
}

ENGINE_TEST(a_first_person_scene_is_previewed_too) {
	Room r("first_person", "first_person.scene");
	const auto shown = rehearse(r.s, r.object("drawer"), "open");
	note(shown.note + shown.problem);
	ENGINE_CHECK_EQ(shown.problem, std::string());
	ENGINE_CHECK(shown.note.find("Nobody is seen") != std::string::npos);
}

// The slice's gate, by the calls the buttons make: a chair is made of a plain model and fitted without a number typed.
ENGINE_TEST(a_chair_is_made_and_fitted_without_a_number) {
	Room r("make");
	const auto chair = r.object("chair");
	ENGINE_REQUIRE(r.s.execute(commands::SetInteract{chair, std::nullopt}, "Remove"));
	r.look(chair);
	ENGINE_CHECK_EQ(r.view.object(), EntityId(0));
	auto away = *r.s.scene().local_transform(chair); // From the table, as one would pull it to work on it.
	away.position.z += 0.9;
	ENGINE_REQUIRE(r.s.execute(commands::SetTransform{chair, away}));
	const auto steps = r.s.history_position();
	const auto made = r.s.make_object(chair, ObjectStarter::Seat);
	if (!made) note(made.error().message);
	ENGINE_REQUIRE(made);
	ENGINE_CHECK_EQ(r.s.history_position(), steps + 1);
	const auto path = r.s.content().database()->find(made.value())->path;
	ENGINE_CHECK_EQ(path, std::string("objects/chair_1.object")); // Where the project keeps them, and none is overwritten.
	r.look(chair);
	for (const auto& f : r.view.findings()) note(f.text());
	ENGINE_CHECK(r.view.findings().empty());
	r.view.preview(r.s, "sit");
	note(r.view.shown_preview()->problem);
	ENGINE_REQUIRE(!r.view.shown_preview()->frames.empty());
	// Fitted by the gizmo: 3 cm back.
	const SpotRef seat{chair, "seat"};
	const auto from = *r.s.spot_world(seat);
	ENGINE_REQUIRE(r.s.begin_spot_drag(seat));
	ENGINE_REQUIRE(r.s.update_spot_drag(moved(from, 0, 0, -0.03)));
	ENGINE_REQUIRE(r.s.end_spot_drag());
	ENGINE_CHECK_EQ(r.s.history_position(), steps + 2);
	const auto fitted = read_text_file(r.folder / "Assets" / path);
	ENGINE_REQUIRE(fitted);
	ENGINE_CHECK(fitted.value().find("# where the feet are of who sits on it") != std::string::npos);
	ENGINE_REQUIRE(r.s.undo());
	ENGINE_REQUIRE(r.s.undo());
	ENGINE_CHECK(!r.s.scene().inspect(chair)->components.interact);
	ENGINE_REQUIRE(r.s.redo());
	ENGINE_CHECK(r.s.scene().inspect(chair)->components.interact->key == std::string("chair"));
	ENGINE_CHECK(!r.s.make_object(chair, ObjectStarter::Seat)); // It is one.
}

#ifdef ENGINE_EDITOR_EXE
// The same in the real editor, by clicks and drags alone: they are given to ImGui, so the user's mouse, keyboard and focus are
// left alone (Tests/RealInput/milestone14_interactions.ps1 does it with those).
ENGINE_TEST(a_chair_is_made_and_fitted_by_clicks_in_the_hidden_editor) {
	Room r("clicks");
	const auto chair = r.object("chair");
	auto away = *r.s.scene().local_transform(chair);
	away.position.z += 0.9;
	ENGINE_REQUIRE(r.s.execute(commands::SetTransform{chair, away}));
	ENGINE_REQUIRE(r.s.execute(commands::SetInteract{chair, std::nullopt}));
	const auto scene = r.folder / "Scenes" / "plain.scene";
	ENGINE_REQUIRE(r.s.save(scene));
	const auto work = [&](const std::string& steps) {
		std::ofstream(r.folder / "steps.txt", std::ios::binary) << steps;
		const auto run = test::run_child(fs::path(ENGINE_EDITOR_EXE).wstring(),
			{L"--hidden", L"--config-dir", (r.folder / "cfg").wstring(), L"--project", r.folder.wstring(), L"--scene", scene.wstring(),
				L"--ui-map", (r.folder / "map.txt").wstring(), L"--ui-steps", (r.folder / "steps.txt").wstring()},
			{}, {}, 120000);
		ENGINE_REQUIRE(run.started);
		ENGINE_CHECK(!run.timed_out);
		if (run.exit_code != 0) test::report_failure(__FILE__, __LINE__, "exit " + std::to_string(run.exit_code) + ": " + run.err);
	};
	work(R"(run Window.Interactions
click Row.Chair
run Viewport.FocusSelected
click Interactions.Make.Seat
expect object=Chair
expect undo_step=Make|Interactive
expect object_problems=0
click Interactions.Preview.sit
expect preview_phase=stays
click Interactions.Point.seat
expect object_point=seat
run Viewport.Top
drag Gizmo.Center 0 -20
expect undo_step=Move|Point|seat|of|chair_1
expect preview_phase=stays
click Interactions.Point.left
drag Gizmo.Center -20 0
expect undo_step=Move|Point|left|of|chair_1
run Edit.Undo
expect undo_step=Move|Point|seat|of|chair_1
click Interactions.Close
expect preview=-
run File.Save
)");
	const auto made = r.text("chair_1");
	note(made);
	ENGINE_CHECK(made.find("# where the feet are of who sits on it") != std::string::npos);
	ENGINE_REQUIRE(r.s.rescan_assets());
	ENGINE_REQUIRE(r.s.load(scene));
	const auto data = r.s.object_data(r.object("chair"));
	ENGINE_REQUIRE(data);
	const auto* seat = data->point("seat");
	const auto* left = data->point("left");
	ENGINE_REQUIRE(seat && left);
	// From above: forward on the floor, and no higher or lower for it.
	ENGINE_CHECK(seat->at[2] > 0.26 && seat->at[2] < 0.6);
	ENGINE_CHECK_NEAR(seat->at[1], 0, 0.002);
	ENGINE_CHECK_NEAR(seat->at[0], 0, 0.002);
	ENGINE_CHECK(made.find("point left at 0.62 0 0.235 yaw 0") != std::string::npos); // Undone, to the letter.

	// An entity dragged by its middle in a view from above stays on the floor too.
	work(R"(run Viewport.Top
click Row.Chair
drag Gizmo.Center 40 -40
expect undo_step=Move|Chair
run File.Save
)");
	ENGINE_REQUIRE(r.s.load(scene));
	const auto moved_to = r.s.scene().local_transform(r.object("chair"))->position;
	ENGINE_CHECK(std::abs(moved_to.x - away.position.x) > 0.02);
	ENGINE_CHECK_NEAR(moved_to.y, away.position.y, 0.01);
}
#endif

ENGINE_TEST(what_is_carried_and_switched_is_made_too) {
	Room r("starters");
	const auto add = [&](const std::string& name, Vec3 at, Vec3 size) {
		commands::CreateEntity e;
		e.name = name;
		e.transform.position = at;
		commands::CreateEntity shape;
		const auto made = r.s.execute(e);
		ENGINE_REQUIRE(made);
		const auto root = made.value().created.front();
		shape.name = "Shape";
		shape.parent = root;
		shape.transform.scale = size;
		shape.components.mesh = MeshComponent{};
		ENGINE_REQUIRE(r.s.execute(shape));
		return root;
	};
	const auto book = add("My Book", {0.45, 0.77, -0.2}, {0.14, 0.03, 0.2});
	ENGINE_REQUIRE(r.s.make_object(book, ObjectStarter::Carry));
	const auto button = add("Button 2", {-1, 1.1, -2.58}, {0.08, 0.08, 0.02});
	ENGINE_REQUIRE(r.s.make_object(button, ObjectStarter::Switch));
	ENGINE_CHECK(r.s.scene().inspect(button)->components.interact->key == std::string("button_2"));
	r.look(book);
	for (const auto& f : r.view.findings()) note(f.text());
	for (const auto& [id, action] : std::vector<std::pair<EntityId, std::string>>{{book, "take"}, {book, "put"}, {button, "on"}, {button, "off"}}) {
		const auto shown = rehearse(r.s, id, action);
		note(action + ": " + shown.note + shown.problem);
		ENGINE_CHECK_EQ(shown.problem, std::string());
	}
	ENGINE_CHECK(!r.s.make_object(1, ObjectStarter::Seat)); // The environment: nothing to measure.
}

// A model in centimetres, or made half as large by its entity's scale: the room for a person is a person's still.
ENGINE_TEST(what_has_a_scale_is_made_in_metres) {
	Room r("scaled");
	const auto thing = [&](const std::string& name, Vec3 at, Vec3 size, double scale) {
		commands::CreateEntity e;
		e.name = name;
		e.transform.position = at;
		e.transform.scale = {scale, scale, scale};
		const auto made = r.s.execute(e);
		ENGINE_REQUIRE(made);
		const auto root = made.value().created.front();
		commands::CreateEntity shape;
		shape.name = "Shape";
		shape.parent = root;
		shape.transform.scale = {size.x / scale, size.y / scale, size.z / scale};
		shape.components.mesh = MeshComponent{};
		ENGINE_REQUIRE(r.s.execute(shape));
		return root;
	};
	for (const double scale : {1.0, 0.5, 0.01, 2.0}) {
		const auto stool = thing("Stool", {1.6, 0.25, 1.4}, {0.4, 0.5, 0.4}, scale);
		ENGINE_REQUIRE(r.s.make_object(stool, ObjectStarter::Seat));
		const auto from = [&](const char* name) {
			const auto w = r.s.spot_world({stool, name});
			ENGINE_REQUIRE(w);
			return Vec3{w->matrix[12] - 1.6, w->matrix[13], w->matrix[14] - 1.4};
		};
		const auto left = from("left"), seat = from("seat"), eye = from("eye"), front = from("front");
		ENGINE_CHECK_NEAR(left.x, 0.6, 0.002);
		ENGINE_CHECK_NEAR(left.y, 0, 0.002);
		ENGINE_CHECK_NEAR(seat.z, 0.235, 0.002);
		ENGINE_CHECK_NEAR(eye.y, 1.3, 0.002);
		ENGINE_CHECK_NEAR(front.z, 0.6, 0.002);
		r.look(stool);
		for (const auto& f : r.view.findings()) note(std::to_string(scale) + ": " + f.text());
		ENGINE_CHECK(r.view.findings().empty());
		const auto sits = rehearse(r.s, stool, "sit");
		ENGINE_CHECK_EQ(sits.problem, std::string());
		ENGINE_REQUIRE(r.s.execute(commands::DeleteEntity{stool}));

		const auto book = thing("Book", {0.45, 0.77, -0.2}, {0.14, 0.03, 0.2}, scale);
		ENGINE_REQUIRE(r.s.make_object(book, ObjectStarter::Carry));
		const auto data = r.s.object_data(book);
		ENGINE_CHECK_NEAR((*data->size)[2] * scale, 0.2, 0.002);
		ENGINE_CHECK_NEAR(data->carry(assets::ObjectCarry::Where::Hand)->at[2], -0.07, 1e-9); // Metres in the hand.
		ENGINE_CHECK_EQ(rehearse(r.s, book, "take").problem, std::string());
		ENGINE_REQUIRE(r.s.execute(commands::DeleteEntity{book}));

		const auto button = thing("Button", {-1, 1.1, -2.58}, {0.08, 0.08, 0.02}, scale);
		ENGINE_REQUIRE(r.s.make_object(button, ObjectStarter::Switch));
		ENGINE_CHECK_NEAR(r.s.spot_world({button, "front"})->matrix[14], -2.58 + 0.46, 0.002);
		ENGINE_CHECK_EQ(rehearse(r.s, button, "on").problem, std::string());
		ENGINE_REQUIRE(r.s.execute(commands::DeleteEntity{button}));
	}
	// Stretched: what to do instead is said, nothing is written, and doing it works.
	commands::CreateEntity e;
	e.name = "Box";
	e.transform.position = {1.6, 0.25, 1.4};
	e.transform.scale = {0.4, 0.5, 0.4};
	e.components.mesh = MeshComponent{};
	const auto made = r.s.execute(e);
	ENGINE_REQUIRE(made);
	const auto box = made.value().created.front();
	const auto files = r.s.assets().size();
	const auto refused = r.s.make_object(box, ObjectStarter::Seat);
	ENGINE_REQUIRE(!refused);
	note(refused.error().message);
	ENGINE_CHECK(refused.error().message.find("Ctrl+G") != std::string::npos);
	ENGINE_CHECK_EQ(r.s.assets().size(), files);
	r.s.select(box);
	const auto group = r.s.group_selection();
	ENGINE_REQUIRE(group);
	ENGINE_REQUIRE(r.s.make_object(group.value(), ObjectStarter::Seat));
	r.look(group.value());
	ENGINE_CHECK(r.view.findings().empty());
	ENGINE_CHECK_EQ(rehearse(r.s, group.value(), "sit").problem, std::string());
}

ENGINE_TEST(a_file_saved_elsewhere_is_seen_while_editing_and_in_play) {
	Room r("reload");
	const auto chair = r.object("chair");
	r.s.update(600ms); // Knows the files' times.
	auto text = r.text("chair");
	text.replace(text.find("point eye at 0 1.30"), 19, "point eye at 0 1.40");
	r.write("chair", text);
	r.s.update(600ms);
	ENGINE_CHECK_NEAR(r.s.object_data(chair)->point("eye")->at[1], 1.4, 1e-9);

	ENGINE_REQUIRE(r.s.play());
	ENGINE_REQUIRE(r.s.play_session()->interactions()->state(chair, "spot") == std::string("tucked"));
	text.replace(text.find("state spot tucked out near"), 26, "state spot out tucked near");
	text.replace(text.find("name \"Chair\""), 12, "name \"Stool\"");
	r.write("chair", text);
	for (int i = 0; i < 40; ++i) r.s.update(17ms);
	const auto* things = r.s.play_session()->interactions();
	ENGINE_CHECK_EQ(things->data(chair)->name, std::string("Stool"));
	ENGINE_CHECK(things->state(chair, "spot") == std::string("tucked")); // Its value is still one.
	// A mistake changes nothing, and is said.
	r.write("chair", text + "nonsense\n");
	for (int i = 0; i < 40; ++i) r.s.update(17ms);
	ENGINE_CHECK_EQ(things->data(chair)->name, std::string("Stool"));
	const auto& found = r.s.play_session()->interaction_findings();
	ENGINE_CHECK(std::ranges::any_of(found, [](const auto& f) { return f.what.find("go on as they were") != std::string::npos; }));
	r.view.update(r.s, r.now += 0.05);
	ENGINE_CHECK_EQ(r.view.findings().size(), found.size());
	// Mended, it is no longer to mend, and as wrong again it is.
	const auto save = [&](const std::string& now) {
		r.write("chair", now);
		for (int i = 0; i < 40; ++i) r.s.update(17ms);
		r.view.update(r.s, r.now += 0.05);
		for (const auto& f : r.view.findings()) note(f.text());
	};
	save(text);
	ENGINE_CHECK(r.view.findings().empty());
	auto out = text; // The rail out of the hand's reach.
	out.replace(out.find("point rail at 0 0.86 -0.205"), 27, "point rail at 0 0.86 0.905");
	for (int times = 0; times < 2; ++times) {
		save(out);
		ENGINE_CHECK(std::ranges::any_of(r.view.findings(), [](const auto& f) { return f.what.find("does not get to the point 'rail'") != std::string::npos; }));
		save(text);
		ENGINE_CHECK(r.view.findings().empty());
	}
	ENGINE_REQUIRE(r.s.stop());
}

ENGINE_TEST(a_point_moved_in_play_acts_at_the_next_tick) {
	Room r("play_drag");
	const auto chair = r.object("chair");
	ENGINE_REQUIRE(r.s.play());
	const SpotRef eye{chair, "eye"};
	const auto start = *r.s.spot_world(eye);
	ENGINE_REQUIRE(r.s.begin_spot_drag(eye));
	ENGINE_REQUIRE(r.s.update_spot_drag(moved(start, 0, 0.1, 0)));
	r.s.update(17ms);
	ENGINE_CHECK_NEAR(r.s.play_session()->interactions()->data(chair)->point("eye")->at[1], 1.3, 1e-9); // Not before it is let go.
	ENGINE_REQUIRE(r.s.end_spot_drag());
	r.s.update(17ms);
	r.s.update(17ms);
	ENGINE_CHECK_NEAR(r.s.play_session()->interactions()->data(chair)->point("eye")->at[1], 1.4, 1e-9);
	ENGINE_CHECK(!r.s.undo()); // As every undo, after Stop.
	ENGINE_REQUIRE(r.s.stop());
	r.look(chair);
	ENGINE_CHECK_NEAR(distance(r.marker("eye").world, start), 0.1, 1e-6);
	ENGINE_CHECK_NEAR(r.s.object_data(chair)->point("eye")->at[1], 1.4, 1e-9); // A file, not the run's.
	ENGINE_REQUIRE(r.s.undo());
	ENGINE_CHECK_NEAR(r.s.object_data(chair)->point("eye")->at[1], 1.3, 1e-9);
	r.view.update(r.s, r.now += 0.05);
	ENGINE_CHECK_NEAR(distance(r.marker("eye").world, start), 0, 1e-6); // What the panel has follows.
}
