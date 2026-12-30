// Interactive objects over MCP (Milestone 14, slice 5b): their component as text, objects placed from their file, object files and
// script tests written, what can be done, an action done in Play and its preview, on a copy of the interaction proof's
// project for each case; and a breakpoint in on_interact, which an action waits at without hanging.
#include "engine/test/test.h"

#include "child_process.h"

#include <engine/assets/importers.h>
#include <engine/editor/EditorPrefs.hpp>
#include <engine/editor/EditorSession.hpp>
#include <engine/editor/RemoteTools.hpp>
#include <engine/remote/jsonrpc.h>
#include <engine/remote/pipe.h>
#include <engine/remote/tools.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <thread>
#include <vector>

using namespace engine;
using namespace engine::editor;
using remote::Json;
namespace fs = std::filesystem;

namespace {

bool says(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

struct Host final : RemoteHost {
	std::vector<std::string> lines;
	void log(Severity, std::string text, LogLink) override { lines.push_back(std::move(text)); }
};

struct Room {
	fs::path folder;
	EditorSession s;
	Host host;
	RemoteTools tools{s, host};
	explicit Room(const std::string& name) : folder(fs::temp_directory_path() / ("editor-remote-interactions-" + name + "-" + std::to_string(remote::current_process_id())))
	{
		fs::remove_all(folder);
		fs::copy(GAMEENGINE_PROOF_PROJECT, folder, fs::copy_options::recursive);
		ENGINE_REQUIRE(s.open_project(folder));
		ENGINE_REQUIRE(s.load(folder / "Scenes" / "third_person.scene"));
	}
	~Room()
	{
		std::error_code ec;
		fs::remove_all(folder, ec);
	}
	Json call(std::string_view tool, const Json& arguments = Json::object({}))
	{
		const auto result = tools.call(tool, arguments);
		ENGINE_REQUIRE(!result.content.empty());
		const auto& text = result.content.back().text;
		if (result.is_error) engine::test::report_failure(__FILE__, __LINE__, std::string(tool) + ": " + text);
		ENGINE_REQUIRE(!result.is_error);
		auto value = remote::parse_json(text);
		ENGINE_REQUIRE(value);
		return value.value();
	}
	std::string refused(std::string_view tool, const Json& arguments)
	{
		const auto result = tools.call(tool, arguments);
		ENGINE_REQUIRE(!result.content.empty());
		if (!result.is_error) engine::test::report_failure(__FILE__, __LINE__, std::string(tool) + " was not refused: " + result.content.back().text);
		return result.content.back().text;
	}
	EntityId object(const std::string& key) const
	{
		const auto id = s.scene().find_by_key(key);
		ENGINE_REQUIRE(id != 0);
		return id;
	}
	// The Interactive Object's text as entity_get gives it; empty for none.
	std::string interact(EntityId id)
	{
		const auto got = call("entity_get", Json::object({{"id", std::uint64_t(id)}}));
		for (const auto& each : got.find("components")->items())
			if (each.find("component")->as_string() == "interact") return each.find("text")->as_string();
		return {};
	}
	Json set(EntityId id, const std::string& lines) { return call("entity_set", Json::object({{"id", std::uint64_t(id)}, {"component", "COMPONENT Interactive Object\n" + lines}})); }
	std::string set_refused(EntityId id, const std::string& lines) { return refused("entity_set", Json::object({{"id", std::uint64_t(id)}, {"component", "COMPONENT Interactive Object\n" + lines}})); }
	std::string state(const std::string& key, const std::string& name)
	{
		const auto listed = call("interactions_list", Json::object({{"object", key}}));
		const Json object = (*listed.find("objects"))[0];
		return object.find("states")->find(name)->as_string();
	}
};

std::string text_of(const Json& object, std::string_view name)
{
	const auto* value = object.find(name);
	ENGINE_REQUIRE(value != nullptr);
	return value->as_string();
}
double number_of(const Json& object, std::string_view name)
{
	const auto* value = object.find(name);
	ENGINE_REQUIRE(value != nullptr);
	return value->as_number();
}
const Json& in(const Json& object, std::initializer_list<std::string_view> names)
{
	const Json* at = &object;
	for (const auto name : names) {
		at = at->find(name);
		if (!at) engine::test::report_failure(__FILE__, __LINE__, "no " + std::string(name) + " in " + remote::to_json(object));
		ENGINE_REQUIRE(at != nullptr);
	}
	return *at;
}
std::string joined(const Json& list)
{
	std::string out;
	for (const auto& each : list.items()) out += each.as_string() + "\n";
	return out;
}

} // namespace

ENGINE_TEST(an_interactive_object_is_read_and_changed_as_text)
{
	Room r("text");
	const auto lamp = r.object("lamp"), chair = r.object("chair");
	const auto text = r.interact(lamp);
	ENGINE_CHECK(text.starts_with("COMPONENT Interactive Object\nobject "));
	ENGINE_CHECK(says(text, "\nkey \"lamp\"\n"));
	ENGINE_CHECK(says(text, "\nlink light \"switch\" light\n"));
	// Every one of them reads back as it was.
	const auto before = r.s.scene().snapshot();
	for (const auto id : r.s.scene().with<InteractComponent>()) (void)r.call("entity_set", Json::object({{"id", std::uint64_t(id)}, {"component", r.interact(id)}}));
	ENGINE_CHECK((r.s.scene().snapshot() == before));

	const auto steps = r.s.commands().undo_size();
	(void)r.set(chair, "key \"my_chair\"\nstate spot out\n");
	ENGINE_CHECK_EQ(r.s.commands().undo_size(), steps + 1);
	auto now = *r.s.scene().view(chair)->get<InteractComponent>();
	ENGINE_CHECK_EQ(now.key, std::string("my_chair"));
	ENGINE_CHECK((now.states == std::vector<ObjectStateValue>{{"spot", "out"}}));
	(void)r.set(chair, "state spot near\n"); // The same state: its value is replaced.
	now = *r.s.scene().view(chair)->get<InteractComponent>();
	ENGINE_CHECK((now.states == std::vector<ObjectStateValue>{{"spot", "near"}}));
	(void)r.set(chair, "state spot -\n");
	now = *r.s.scene().view(chair)->get<InteractComponent>();
	ENGINE_CHECK(now.states.empty());
	(void)r.set(lamp, "link light -\n");
	now = *r.s.scene().view(lamp)->get<InteractComponent>();
	ENGINE_CHECK(now.links.empty());
	(void)r.set(lamp, "link light \"switch\" light\n");
	ENGINE_CHECK_EQ(r.interact(lamp), text);

	// What does not fit the file is refused with what would, and nothing changes.
	const auto kept = r.s.scene().snapshot();
	ENGINE_CHECK(says(r.set_refused(chair, "state spot under\n"), "is one of tucked, out, near, not \"under\""));
	ENGINE_CHECK(says(r.set_refused(chair, "state place out\n"), "has no state \"place\"; it has spot"));
	ENGINE_CHECK(says(r.set_refused(chair, "link place \"switch\" light\n"), "has no state \"place\"; it has spot"));
	ENGINE_CHECK(says(r.set_refused(chair, "colour red\n"), "it has object, key, state, link"));
	ENGINE_CHECK(says(r.set_refused(chair, "state spot\n"), "state <name> <value>"));
	ENGINE_CHECK(says(r.set_refused(chair, "key chair two\n"), "key \"<name>\""));
	ENGINE_CHECK(says(r.set_refused(chair, "object 00000000000000ff\n"), "No asset has the id 00000000000000ff"));
	const auto wood = r.s.content().database()->find("materials/oak.material");
	ENGINE_REQUIRE(wood);
	ENGINE_CHECK(says(r.set_refused(chair, "object " + assets::to_string(wood->id) + "\n"), "is not an object file"));
	ENGINE_CHECK(says(r.set_refused(chair, "key \"lamp\"\n"), "lamp")); // Taken.
	ENGINE_CHECK((r.s.scene().snapshot() == kept));

	// Taken away and given again: whoever names no key gets a free one.
	(void)r.call("entity_set", Json::object({{"id", std::uint64_t(chair)}, {"remove", "interact"}}));
	ENGINE_CHECK_EQ(r.interact(chair), std::string());
	ENGINE_CHECK(says(r.refused("entity_set", Json::object({{"id", std::uint64_t(chair)}, {"remove", "interact"}})), "interact"));
	(void)r.call("asset_assign", Json::object({{"entity", std::uint64_t(chair)}, {"asset", "objects/chair.object"}}));
	ENGINE_CHECK(says(r.interact(chair), "\nkey \"chair\"\n"));
}

// Another file for one that is there leaves nothing of the old one's behind, as asset_assign does; and the answer says what the change broke.
ENGINE_TEST(entity_set_gives_another_file_and_says_what_it_broke)
{
	Room r("other_file");
	const auto id_of = [&](const char* path) {
		const auto meta = r.s.content().database()->find(path);
		ENGINE_REQUIRE(meta);
		return assets::to_string(meta->id);
	};
	const auto drawer = r.object("drawer"), sign = r.object("switch"), lamp = r.object("lamp"), hall = r.object("hall_lamp");
	const auto opened = r.set(drawer, "state drawer open\n");
	ENGINE_CHECK_EQ(in(opened, {"problems"}).size(), std::size_t(0));
	ENGINE_CHECK(opened.find("problems_elsewhere") == nullptr);
	(void)r.set(drawer, "object " + id_of("objects/door.object") + "\n");
	auto now = *r.s.scene().view(drawer)->get<InteractComponent>();
	ENGINE_CHECK(now.states.empty());
	ENGINE_CHECK_EQ(now.key, std::string("drawer"));
	// Its whole text with another file's id: the states in it are of the file before.
	(void)r.set(drawer, "state door open\n");
	auto text = r.interact(drawer);
	const auto door = id_of("objects/door.object");
	ENGINE_REQUIRE(says(text, door));
	text.replace(text.find(door), door.size(), id_of("objects/drawer.object"));
	ENGINE_CHECK(says(r.refused("entity_set", Json::object({{"id", std::uint64_t(drawer)}, {"component", text}})), "has no state \"door\""));
	(void)r.set(lamp, "object " + id_of("objects/drawer.object") + "\n");
	now = *r.s.scene().view(lamp)->get<InteractComponent>();
	ENGINE_CHECK(now.links.empty());
	(void)r.call("undo");
	(void)r.set(drawer, "object " + id_of("objects/mannequin.object") + "\n");
	now = *r.s.scene().view(drawer)->get<InteractComponent>();
	ENGINE_CHECK_EQ(now.key, std::string());
	(void)r.set(drawer, "object " + id_of("objects/drawer.object") + "\n");
	now = *r.s.scene().view(drawer)->get<InteractComponent>();
	ENGINE_CHECK_EQ(now.key, std::string("drawer"));

	// The lamps follow the switch by its key.
	const auto told = [&](const Json& answer) {
		std::vector<EntityId> who;
		for (const auto& each : in(answer, {"problems_elsewhere"}).items()) {
			who.push_back(EntityId(*in(each, {"entity"}).as_unsigned()));
			ENGINE_CHECK(says(text_of(each, "problem"), "switch"));
		}
		return who;
	};
	ENGINE_CHECK((told(r.set(sign, "key \"button\"\n")) == std::vector<EntityId>{lamp, hall}));
	(void)r.call("undo");
	ENGINE_CHECK((told(r.call("entity_set", Json::object({{"id", std::uint64_t(sign)}, {"remove", "interact"}}))) == std::vector<EntityId>{lamp, hall}));
	(void)r.call("undo");
	const auto wrong = r.set(lamp, "link light \"swich\" light\n");
	ENGINE_CHECK(says(joined(in(wrong, {"problems"})), "swich"));
	// Whoever is no interactive object hears nothing of them.
	ENGINE_CHECK(r.call("entity_set", Json::object({{"id", std::uint64_t(r.object("chair"))}, {"name", "Seat"}})).find("problems") == nullptr);
}

ENGINE_TEST(entity_create_places_an_object_from_its_file)
{
	Room r("place");
	const auto before = r.s.scene().snapshot().entities; // Not the next id, which undo leaves.
	const auto steps = r.s.commands().undo_size();
	const auto placed = r.call("entity_create", Json::object({{"name", "Second Chest"}, {"object", "objects/drawer.object"}, {"position", Json::array({Json(2), Json(0), Json(1)})}}));
	const auto id = EntityId(*in(placed, {"id"}).as_unsigned());
	ENGINE_CHECK_EQ(text_of(placed, "key"), std::string("drawer_2"));
	const auto parts = in(placed, {"parts"});
	ENGINE_REQUIRE(parts.size() == 1);
	ENGINE_CHECK_EQ(text_of(parts[0], "name"), std::string("Drawer"));
	ENGINE_REQUIRE(placed.find("problems") != nullptr);
	const std::string named(r.s.scene().view(id)->name());
	ENGINE_CHECK_EQ(named, std::string("Second Chest"));
	ENGINE_CHECK_EQ(r.s.commands().undo_size(), steps + 1);
	(void)r.call("undo");
	ENGINE_CHECK((r.s.scene().snapshot().entities == before));

	// Everything else entity_create takes goes with it, in the same one step; and refused halfway, nothing is left of it.
	const auto table = r.object("table");
	const auto under = r.call("entity_create", Json::object({{"name", "Chest"}, {"object", "objects/drawer.object"}, {"parent", std::uint64_t(table)}, {"components", Json::array({Json("COMPONENT Interactive Object\nkey \"mine\"\nstate drawer open\n")})}}));
	ENGINE_CHECK_EQ(text_of(under, "key"), std::string("mine"));
	const auto under_id = EntityId(*in(under, {"id"}).as_unsigned());
	ENGINE_CHECK_EQ(r.s.scene().view(under_id)->parent(), table);
	(void)r.call("undo");
	ENGINE_CHECK((r.s.scene().snapshot().entities == before));
	(void)r.refused("entity_create", Json::object({{"name", "Chest"}, {"object", "objects/drawer.object"}, {"components", Json::array({Json("COMPONENT Interactive Object\nstate drawer ajar\n")})}}));
	ENGINE_CHECK((r.s.scene().snapshot().entities == before));
	ENGINE_CHECK_EQ(r.s.commands().undo_size(), steps);
	ENGINE_CHECK(says(r.refused("entity_create", Json::object({{"name", "Chest"}, {"object", "objects/drawer.object"}, {"mesh", "cube"}})), "mesh does not go with object"));
	ENGINE_CHECK(says(r.refused("entity_create", Json::object({{"name", "Chest"}, {"object", "materials/oak.material"}})), "is not an object file"));
	ENGINE_CHECK(says(r.refused("entity_create", Json::object({{"name", "Chest"}, {"object", "objects/none.object"}})), "No asset objects/none.object"));
	ENGINE_CHECK((r.s.scene().snapshot().entities == before));

	// In Play it is the running scene's alone.
	(void)r.call("play");
	const auto in_play = r.call("entity_create", Json::object({{"name", "Chest"}, {"object", "objects/drawer.object"}, {"position", Json::array({Json(2), Json(0), Json(1)})}}));
	ENGINE_CHECK_EQ(text_of(in_play, "key"), std::string("drawer_2"));
	(void)r.refused("entity_create", Json::object({{"name", "Chest"}, {"object", "objects/drawer.object"}, {"components", Json::array({Json("COMPONENT Interactive Object\nstate drawer ajar\n")})}}));
	ENGINE_CHECK_EQ(r.s.scene().find_by_key("drawer_3"), EntityId{0});
	(void)r.call("stop");
	ENGINE_CHECK((r.s.scene().snapshot().entities == before));
}

ENGINE_TEST(object_files_are_read_checked_and_written_as_scripts_are)
{
	Room r("files");
	const std::string path = "objects/box.object";
	const std::string good = "ENGINE_OBJECT 1\nname \"Box\"\nstate lid shut open\npoint front at 0 0 0.6 yaw 180\naction open \"Open the box\"\n  when lid shut\n  stand front\n  enter \"Nod\"\n  set lid open at 0.1\n";
	std::string bad = good;
	bad.replace(bad.find("when lid shut"), 13, "when lid shot");
	const auto check = [&](const std::string& asset, const std::string& text) { return r.call("script_check", Json::object({{"asset", asset}, {"text", text}})); };
	const auto wrong = check(path, bad);
	ENGINE_CHECK(in(wrong, {"ok"}) == Json(false));
	ENGINE_CHECK_EQ(number_of(wrong, "line"), 6.0);
	const auto right = check(path, good);
	ENGINE_CHECK(in(right, {"ok"}) == Json(true));
	ENGINE_CHECK_EQ(text_of(right, "kind"), std::string("object"));
	const Json action = in(right, {"actions"})[0];
	ENGINE_CHECK(says(text_of(action, "does"), "lid becomes open"));
	const auto with_model = r.call("script_check", Json::object({{"asset", path}, {"text", good}, {"model", "models/Mannequin.glb"}}));
	ENGINE_CHECK_EQ(joined(in(with_model, {"missing_clips"})), std::string("action 'open' plays 'Nod'\n"));
	ENGINE_CHECK(!fs::exists(r.folder / "Assets" / "objects" / "box.object"));

	const auto write = [&](const std::string& asset, const std::string& text, bool confirm) { return Json::object({{"asset", asset}, {"text", text}, {"confirm", confirm}}); };
	(void)r.refused("script_write", write(path, bad, false));
	ENGINE_CHECK(!fs::exists(r.folder / "Assets" / "objects" / "box.object"));
	const auto made = r.call("script_write", write(path, good, false));
	ENGINE_CHECK(in(made, {"created"}) == Json(true));
	const auto read = r.call("script_read", Json::object({{"asset", path}}));
	ENGINE_CHECK_EQ(text_of(read, "text"), good);
	ENGINE_CHECK(says(r.refused("script_write", write(path, good, false)), "confirm: true"));
	// A path that differs only in its capitals makes a file of another name, and the answer names that one.
	const auto beside = r.call("script_write", write("Objects/Box.object", good, false));
	const auto other_path = text_of(beside, "path");
	ENGINE_CHECK(other_path != "Objects/Box.object" && other_path != path);
	ENGINE_CHECK_EQ(text_of(r.call("script_read", Json::object({{"asset", other_path}})), "id"), text_of(beside, "id"));
	ENGINE_CHECK(says(r.host.lines.back(), other_path));
	// Another text for one that is there is an undo step; the files' own words stay in the answer.
	const auto steps = r.s.history_position();
	auto other = good;
	other.replace(other.find("0 0 0.6"), 7, "0 0 0.7");
	const auto changed = r.call("script_write", write(path, other, true));
	ENGINE_CHECK_EQ(text_of(changed, "previous_text"), good);
	ENGINE_CHECK_EQ(r.s.history_position(), steps + 1);
	ENGINE_CHECK_EQ(text_of(r.call("script_read", Json::object({{"asset", path}})), "text"), other);
	(void)r.call("undo");
	ENGINE_CHECK_EQ(text_of(r.call("script_read", Json::object({{"asset", path}})), "text"), good);
	// What it is wrong for is told of the objects that use it.
	const auto chair = text_of(r.call("script_read", Json::object({{"asset", "objects/chair.object"}})), "text");
	auto far_rail = chair;
	far_rail.replace(far_rail.find("point rail at 0 0.86"), 20, "point rail at 0 2.86");
	const auto told = r.call("script_write", write("objects/chair.object", far_rail, true));
	const Json problems = in(told, {"problems"});
	ENGINE_CHECK(problems.size() > 0);
	if (problems.size()) ENGINE_CHECK_EQ(EntityId(*in(problems[0], {"entity"}).as_unsigned()), r.object("chair"));
	const auto info = r.call("asset_info", Json::object({{"asset", "objects/drawer.object"}}));
	ENGINE_CHECK_EQ(in(info, {"object", "actions"}).size(), std::size_t(2));
	const auto model = r.call("asset_info", Json::object({{"asset", "models/Mannequin.glb"}}));
	ENGINE_CHECK(in(model, {"model", "clips"}).size() > 10);
	ENGINE_CHECK_NEAR(in(model, {"model", "max"})[1].as_number(), 1.8, 0.1);
}

ENGINE_TEST(script_tests_are_written_and_run_over_mcp)
{
	Room r("tests");
	const std::string path = "Tests/drawer.test", good = "test \"The drawer opens\"\ntick 5: use \"drawer\" open\ntick 5: expect object \"drawer\" drawer is open within 400 ticks\n";
	const auto wrong = r.call("script_check", Json::object({{"asset", path}, {"text", "test \"x\"\ntick 5: expekt object \"drawer\" drawer is open\n"}}));
	ENGINE_CHECK(in(wrong, {"ok"}) == Json(false));
	const Json mistake = in(wrong, {"mistakes"})[0];
	ENGINE_CHECK_EQ(number_of(mistake, "line"), 2.0);
	const auto empty = r.call("script_check", Json::object({{"asset", path}, {"text", "# nothing\n"}}));
	ENGINE_CHECK(in(empty, {"ok"}) == Json(false));
	const auto made = r.call("script_write", Json::object({{"asset", path}, {"text", good}}));
	ENGINE_CHECK(in(made, {"created"}) == Json(true));
	ENGINE_CHECK_EQ(text_of(r.call("script_read", Json::object({{"asset", path}})), "text"), good);
	ENGINE_CHECK(says(r.refused("script_write", Json::object({{"asset", path}, {"text", good}})), "confirm: true"));
	const auto ran = r.call("tests_run", Json::object({{"only", Json::array({Json(path)})}}));
	ENGINE_CHECK_EQ(number_of(ran, "passed"), 1.0);
	for (const auto* outside : {"Tests/../../x.test", "Tests/a/../../../x.test", "x.test", "Tests/.test", "Tests//x.test", "Tests/C:/x.test"}) {
		(void)r.refused("script_write", Json::object({{"asset", outside}, {"text", good}}));
		ENGINE_CHECK(!fs::exists(r.folder.parent_path() / "x.test"));
	}
}

ENGINE_TEST(interactions_list_says_what_can_be_done_while_editing_and_in_play)
{
	Room r("list");
	const auto before = r.s.scene().snapshot();
	const auto all = r.call("interactions_list");
	ENGINE_CHECK_EQ(number_of(all, "total"), 12.0);
	ENGINE_CHECK_EQ(in(all, {"objects"}).size(), std::size_t(12));
	ENGINE_CHECK_EQ(text_of(all, "asked_for"), std::string("Player"));
	const auto page = r.call("interactions_list", Json::object({{"limit", 5}, {"cursor", 10}}));
	ENGINE_CHECK_EQ(in(page, {"objects"}).size(), std::size_t(2));
	ENGINE_CHECK(in(page, {"cursor"}).is_null());
	const auto close = r.call("interactions_list", Json::object({{"near", Json::array({Json(0), Json(0), Json(0)})}, {"radius", 0.3}}));
	ENGINE_REQUIRE(in(close, {"objects"}).size() == 1);
	const Json chair = in(close, {"objects"})[0];
	ENGINE_CHECK_EQ(text_of(chair, "key"), std::string("chair"));
	ENGINE_CHECK_EQ(text_of(in(chair, {"states"}), "spot"), std::string("tucked"));
	// Turned half round with its entity: its back, 0.735 behind it, is at +0.735.
	ENGINE_CHECK_NEAR(in(chair, {"points", "back", "at"})[2].as_number(), 0.735, 0.002);
	ENGINE_CHECK_NEAR(std::abs(number_of(in(chair, {"points", "back"}), "yaw")), 180, 0.2);
	std::map<std::string, std::string> answers;
	for (const auto& action : in(chair, {"actions"}).items()) answers[text_of(action, "id")] = in(action, {"can"}).as_bool() ? "yes" : text_of(action, "reason") + ": " + text_of(action, "why");
	ENGINE_CHECK_EQ(answers["sit"], std::string("yes"));
	ENGINE_CHECK_EQ(answers["pull"], std::string("yes"));
	ENGINE_CHECK(says(answers["push"], "needs spot out, and it is tucked"));
	ENGINE_CHECK(says(r.refused("interactions_list", Json::object({{"object", "sofa"}})), "the keys are table, "));
	ENGINE_CHECK(says(r.refused("interactions_list", Json::object({{"object", "chair"}, {"actor", "Nobody"}})), "the characters are Player"));
	ENGINE_CHECK((r.s.scene().snapshot() == before));

	// A mistake in the scene is told with the object.
	const auto links = r.object("lamp");
	(void)r.set(links, "link light \"swich\" light\n");
	const auto lamp = r.call("interactions_list", Json::object({{"object", "lamp"}}));
	const Json shown = in(lamp, {"objects"})[0];
	ENGINE_CHECK(says(joined(in(shown, {"problems"})), "swich"));
	(void)r.call("undo");

	(void)r.call("play");
	(void)r.call("pause");
	(void)r.call("interaction_set", Json::object({{"object", "chair"}, {"state", "spot"}, {"value", "out"}, {"at_once", true}}));
	const auto now = r.call("interactions_list", Json::object({{"object", "chair"}}));
	const Json live = in(now, {"objects"})[0];
	ENGINE_CHECK_EQ(text_of(in(live, {"states"}), "spot"), std::string("out"));
	for (const auto& action : in(live, {"actions"}).items())
		if (text_of(action, "id") == "push") ENGINE_CHECK(in(action, {"can"}) == Json(true)); // Of a paused game too.
	ENGINE_CHECK_EQ(text_of(now, "play_state"), std::string("paused"));
	ENGINE_CHECK_EQ(text_of(r.call("interactions_list"), "play_state"), std::string("paused"));
}

ENGINE_TEST(interaction_use_runs_an_action_until_it_is_done_stays_or_fails)
{
	Room r("use");
	const auto use = [](const char* object, const char* action) { return Json::object({{"object", object}, {"action", action}}); };
	ENGINE_CHECK(says(r.refused("interaction_use", use("chair", "sit")), "call play first"));
	(void)r.call("play");
	(void)r.call("pause");
	const auto sat = r.call("interaction_use", use("chair", "sit"));
	ENGINE_CHECK_EQ(text_of(sat, "outcome"), std::string("stays"));
	ENGINE_CHECK_EQ(text_of(in(sat, {"actor"}), "posture"), std::string("sitting"));
	ENGINE_CHECK_EQ(text_of(sat, "play_state"), std::string("paused")); // As it was.
	std::vector<std::string> steps;
	double ticks = 0;
	for (const auto& step : in(sat, {"steps"}).items()) {
		steps.push_back(text_of(step, "action") + " " + text_of(step, "step"));
		ticks += number_of(step, "ticks");
	}
	ENGINE_CHECK((steps == std::vector<std::string>{"pull approach", "pull align", "pull enter", "pull leave", "sit approach", "sit align", "sit enter", "sit loop"}));
	ENGINE_CHECK_EQ(ticks, number_of(sat, "ticks"));
	const Json moved = in(sat, {"changed"})[0];
	ENGINE_CHECK_EQ(text_of(moved, "to"), std::string("near"));
	ENGINE_CHECK(says(r.refused("interaction_use", use("drawer", "open")), "Not while sitting"));
	ENGINE_CHECK(says(r.refused("interaction_use", Json::object({{"leave", true}, {"object", "chair"}})), "leave goes without"));
	ENGINE_CHECK(says(r.refused("interaction_use", Json::object({})), "needs an object and an action"));
	const auto up = r.call("interaction_use", Json::object({{"leave", true}}));
	ENGINE_CHECK_EQ(text_of(up, "outcome"), std::string("done")); // Though something was refused before.
	ENGINE_CHECK_EQ(text_of(in(up, {"actor"}), "posture"), std::string("standing"));
	ENGINE_CHECK(says(r.refused("interaction_use", Json::object({{"leave", true}})), "in nothing that can be left"));

	const auto opened = r.call("interaction_use", use("drawer", "open"));
	ENGINE_CHECK_EQ(text_of(opened, "outcome"), std::string("done"));
	ENGINE_CHECK_EQ(r.state("drawer", "drawer"), std::string("open"));
	ENGINE_CHECK(says(r.refused("interaction_use", use("drawer", "opne")), "its actions are open, close"));
	ENGINE_CHECK(says(r.refused("interaction_use", use("drawer", "open")), "needs drawer closed, and it is open"));
	// Cut short, it goes on with step.
	const auto began = r.call("interaction_use", Json::object({{"object", "drawer"}, {"action", "close"}, {"ticks", 3}}));
	ENGINE_CHECK_EQ(text_of(began, "outcome"), std::string("running"));
	ENGINE_CHECK_EQ(number_of(began, "ticks"), 3.0);
	(void)r.call("step", Json::object({{"ticks", 300}}));
	ENGINE_CHECK_EQ(r.state("drawer", "drawer"), std::string("closed"));
	// Two at once are not done, and the answer says how to end the first over MCP.
	const auto start = r.call("interaction_use", Json::object({{"object", "door"}, {"action", "open"}, {"ticks", 5}}));
	ENGINE_CHECK_EQ(text_of(start, "outcome"), std::string("running"));
	const auto busy = r.refused("interaction_use", use("drawer", "open"));
	ENGINE_CHECK(says(busy, "Not begun (busy)") && says(busy, "interaction_use with leave: true") && !says(busy, "engine.interact"));
	const auto left = r.call("interaction_use", Json::object({{"leave", true}}));
	ENGINE_CHECK_EQ(text_of(left, "outcome"), std::string("done"));
	ENGINE_CHECK_EQ(r.state("door", "door"), std::string("closed"));
	// A playing game goes on playing.
	for (int i = 0; i < 3; ++i) (void)r.call("step", Json::object({{"ticks", 300}}));
	(void)r.call("play");
	const auto taken = r.call("interaction_use", use("folder", "take"));
	ENGINE_CHECK_EQ(text_of(taken, "outcome"), std::string("done"));
	ENGINE_CHECK_EQ(text_of(taken, "play_state"), std::string("playing"));
	ENGINE_CHECK_EQ(text_of(in(taken, {"actor"}), "left_hand"), std::string("folder"));
}

ENGINE_TEST(interaction_use_says_why_an_action_failed_and_when_the_scene_is_another)
{
	{
		Room r("failed");
		// Who opens the door from the hall stays where its leaf swings, so it goes back.
		(void)r.call("entity_set", Json::object({{"id", std::uint64_t(r.s.scene().find_by_name("Player"))}, {"position", Json::array({Json(4.3), Json(0), Json(1.3)})}}));
		auto text = text_of(r.call("script_read", Json::object({{"asset", "objects/door.object"}})), "text");
		text.replace(text.find("point near on leaf"), 18, "point near");
		(void)r.call("script_write", Json::object({{"asset", "objects/door.object"}, {"text", text}, {"confirm", true}}));
		(void)r.call("play");
		(void)r.call("pause");
		const auto failed = r.call("interaction_use", Json::object({{"object", "door"}, {"action", "open"}}));
		ENGINE_CHECK_EQ(text_of(failed, "outcome"), std::string("failed"));
		ENGINE_CHECK_EQ(text_of(failed, "reason"), std::string("blocked"));
		ENGINE_CHECK(says(text_of(failed, "why"), "in the way"));
		ENGINE_CHECK_EQ(in(failed, {"changed"}).size(), std::size_t(0));
		ENGINE_CHECK_EQ(r.state("door", "door"), std::string("closed"));
	}
	Room r("gone");
	(void)r.call("script_write", Json::object({{"asset", "Scripts/Leaves.lua"}, {"text", "local Leaves = {}\nfunction Leaves:on_interact(action, phase, actor)\n  if phase == \"begin\" then engine.game.load_scene(\"Scenes/first_person.scene\") end\nend\nreturn Leaves\n"}}));
	(void)r.call("asset_assign", Json::object({{"entity", std::uint64_t(r.object("drawer"))}, {"asset", "Scripts/Leaves.lua"}}));
	(void)r.call("play");
	(void)r.call("pause");
	const auto gone = r.call("interaction_use", Json::object({{"object", "drawer"}, {"action", "open"}}));
	ENGINE_CHECK_EQ(text_of(gone, "outcome"), std::string("gone"));
	ENGINE_CHECK(in(gone, {"object"}).is_null());
	ENGINE_CHECK(says(text_of(gone, "note"), "Another scene"));
}

ENGINE_TEST(interaction_set_moves_the_parts_or_puts_them_there)
{
	Room r("set");
	const auto set = [](const char* object, const char* state, const char* value, bool at_once) { return Json::object({{"object", object}, {"state", state}, {"value", value}, {"at_once", at_once}}); };
	ENGINE_CHECK(says(r.refused("interaction_set", set("door", "door", "open", false)), "call play first"));
	(void)r.call("play");
	(void)r.call("pause");
	const auto drawer = r.object("drawer");
	const auto* children = r.s.scene().children_of(drawer);
	ENGINE_REQUIRE(children != nullptr);
	const auto tray = *std::ranges::find_if(*children, [&](EntityId id) { return r.s.scene().view(id)->name() == "Drawer"; });
	const auto along = [&] { return r.s.scene().local_transform(tray)->position.z; };
	const double shut = along();
	(void)r.call("interaction_set", set("drawer", "drawer", "open", false));
	(void)r.call("step", Json::object({{"ticks", 10}}));
	const double way = along() - shut;
	ENGINE_CHECK(way > 0.005 && way < 0.3); // On its way.
	(void)r.call("step", Json::object({{"ticks", 60}}));
	ENGINE_CHECK_NEAR(along() - shut, 0.39, 1e-4);
	(void)r.call("interaction_set", set("drawer", "drawer", "closed", true));
	(void)r.call("step", Json::object({{"ticks", 1}}));
	ENGINE_CHECK_NEAR(along(), shut, 1e-4);
	// What is linked follows, and is told of.
	const auto lit = r.call("interaction_set", set("switch", "light", "on", true));
	const auto changed = remote::to_json(in(lit, {"changed"}));
	ENGINE_CHECK(says(changed, "\"switch\""));
	(void)r.call("step", Json::object({{"ticks", 2}}));
	ENGINE_CHECK_EQ(r.state("hall_lamp", "light"), std::string("on"));
	ENGINE_CHECK(says(r.refused("interaction_set", set("drawer", "drawer", "ajar", false)), "its values are closed, open"));
	ENGINE_CHECK(says(r.refused("interaction_set", set("drawer", "lid", "open", false)), "its states are drawer"));
}

// The proof was fitted by eye and by its own tests: the numbers find nothing out of the ordinary in it, and do when it is spoiled.
ENGINE_TEST(interaction_preview_measures_how_the_body_fits)
{
	Room r("preview");
	const auto preview = [&](const char* object, const char* action, std::int64_t tick = -1) {
		Json arguments = Json::object({{"object", object}, {"action", action}, {"picture", false}});
		if (tick >= 0) arguments.set("tick", tick);
		return r.call("interaction_preview", arguments);
	};
	const auto before = r.s.scene().snapshot();
	const auto steps = r.s.commands().undo_size();
	const auto sat = preview("chair", "sit");
	ENGINE_CHECK_EQ(text_of(sat, "phase"), std::string("stays"));
	ENGINE_CHECK_EQ(joined(in(sat, {"to_mend"})), std::string()); // Its legs are under the table, whose collider is one box.
	ENGINE_CHECK_NEAR(number_of(in(sat, {"now", "hips"}), "above_cm"), 0, 1.5);
	ENGINE_CHECK_EQ(text_of(in(sat, {"now", "hips", "over"}), "name"), std::string("Chair"));
	ENGINE_CHECK_NEAR(number_of(in(sat, {"now", "feet", "left"}), "above_cm"), 0, 1.0);
	ENGINE_CHECK_EQ(text_of(in(sat, {"now", "feet", "left", "over"}), "name"), std::string("Floor"));
	const auto held = in(preview("chair", "sit", 40), {"now", "hands_on_grips", "left"});
	ENGINE_CHECK_EQ(text_of(held, "on"), std::string("rail"));
	ENGINE_CHECK(number_of(held, "palm_to_grip_cm") < 2);
	ENGINE_CHECK(says(r.refused("interaction_preview", Json::object({{"object", "chair"}, {"action", "sit"}, {"tick", 9000}})), "The action is over at tick "));
	for (const auto& [object, action] : {std::pair{"drawer", "open"}, {"switch", "on"}, {"folder", "take"}, {"edge_right", "sit"}}) {
		const auto mend = joined(in(preview(object, action), {"to_mend"}));
		if (!mend.empty()) engine::test::report_failure(__FILE__, __LINE__, std::string(object) + ": " + mend);
	}
	// With no window there is no picture, and the numbers are there all the same.
	const auto blind = r.call("interaction_preview", Json::object({{"object", "drawer"}, {"action", "open"}}));
	ENGINE_CHECK(says(text_of(blind, "no_picture"), "no window"));
	ENGINE_CHECK((r.s.scene().snapshot() == before));
	ENGINE_CHECK_EQ(r.s.commands().undo_size(), steps);

	// The seat ten centimetres lower.
	const auto chair = r.object("chair");
	EntityId seat = 0;
	for (const auto id : *r.s.scene().children_of(chair))
		if (r.s.scene().view(id)->name() == "Chair Seat") seat = id;
	ENGINE_REQUIRE(seat != 0);
	auto lower = *r.s.scene().local_transform(seat);
	lower.position.y -= 0.1;
	ENGINE_REQUIRE(r.s.execute(commands::SetTransform{seat, lower}));
	const auto low = preview("chair", "sit");
	ENGINE_CHECK_NEAR(number_of(in(low, {"now", "hips"}), "above_cm"), number_of(in(sat, {"now", "hips"}), "above_cm") + 10, 0.2);
	ENGINE_CHECK(says(joined(in(low, {"to_mend"})), "the seat is too low"));
	(void)r.call("undo");
	// The table's top ten centimetres lower: in the thighs.
	const auto table = r.object("table");
	EntityId top = 0;
	for (const auto id : *r.s.scene().children_of(table))
		if (r.s.scene().view(id)->name() == "Table Top") top = id;
	auto down = *r.s.scene().local_transform(top);
	down.position.y -= 0.16;
	ENGINE_REQUIRE(r.s.execute(commands::SetTransform{top, down}));
	ENGINE_CHECK(says(joined(in(preview("chair", "sit"), {"to_mend"})), "thigh goes "));
	(void)r.call("undo");
	// The place it stands at 35 cm further back: the palm does not get there.
	auto text = text_of(r.call("script_read", Json::object({{"asset", "objects/drawer.object"}})), "text");
	text.replace(text.find("-0.97 0.705"), 11, "-0.97 1.055");
	(void)r.call("script_write", Json::object({{"asset", "objects/drawer.object"}, {"text", text}, {"confirm", true}}));
	const auto away = preview("drawer", "open");
	ENGINE_CHECK(says(joined(in(away, {"to_mend"})), "palm stays "));
	ENGINE_CHECK(says(joined(in(away, {"to_mend"})), "off 'grip'"));
	// The hand gone from the handle before the door moves: it would open by itself.
	(void)r.call("undo");
	text = text_of(r.call("script_read", Json::object({{"asset", "objects/door.object"}})), "text");
	const std::string hand = "hand any handle_near handle_far";
	auto early = text;
	early.replace(early.find(hand), hand.size(), hand + " from 0 to 0.2");
	(void)r.call("script_write", Json::object({{"asset", "objects/door.object"}, {"text", early}, {"confirm", true}}));
	ENGINE_CHECK(says(joined(in(preview("door", "open"), {"to_mend"})), "No palm is on a grip at the touch"));
	(void)r.call("undo");
	auto late = text;
	late.replace(late.find(hand), hand.size(), hand + " from 0 to 0.5");
	(void)r.call("script_write", Json::object({{"asset", "objects/door.object"}, {"text", late}, {"confirm", true}}));
	ENGINE_CHECK(!says(joined(in(preview("door", "open"), {"to_mend"})), "No palm is on a grip"));
	// Who opens the door stays where its leaf swings: it goes back, and that is the first thing to mend.
	(void)r.call("undo");
	text = text_of(r.call("script_read", Json::object({{"asset", "objects/door.object"}})), "text");
	text.replace(text.find("point near on leaf"), 18, "point near");
	(void)r.call("script_write", Json::object({{"asset", "objects/door.object"}, {"text", text}, {"confirm", true}}));
	ENGINE_CHECK(says(joined(in(preview("door", "open"), {"to_mend"})), "It is broken off and undone: Somebody is in the way."));
	(void)r.call("play");
	ENGINE_CHECK(says(r.refused("interaction_preview", Json::object({{"object", "chair"}, {"action", "sit"}})), "call stop first"));
}

// The plan's 5b: "a breakpoint in on_interact does not hang it".
ENGINE_TEST(a_breakpoint_in_on_interact_stops_interaction_use_and_the_action_goes_on)
{
	Room r("breakpoint");
	(void)r.call("script_write", Json::object({{"asset", "Scripts/Safe.lua"}, {"text", "local Safe = { properties = { told = \"\" } }\nfunction Safe:start() self.told = \"\" end\nfunction Safe:on_interact(action, phase, actor)\n  self.told = self.told .. phase .. \" \"\nend\nreturn Safe\n"}}));
	(void)r.call("asset_assign", Json::object({{"entity", std::uint64_t(r.object("drawer"))}, {"asset", "Scripts/Safe.lua"}}));
	(void)r.call("debug_breakpoints", Json::object({{"script", "Scripts/Safe.lua"}, {"breakpoints", Json::array({Json::object({{"line", 4}})})}}));
	(void)r.call("play");
	(void)r.call("pause");
	const auto stopped = r.call("interaction_use", Json::object({{"object", "drawer"}, {"action", "open"}}));
	ENGINE_CHECK_EQ(text_of(stopped, "outcome"), std::string("stopped"));
	ENGINE_CHECK(says(text_of(stopped, "note"), "stopped at Safe:4"));
	ENGINE_CHECK_EQ(text_of(stopped, "stopped_at"), std::string("Safe:4"));
	ENGINE_CHECK(says(r.refused("interaction_use", Json::object({{"object", "drawer"}, {"action", "open"}})), "stopped at Safe:4; continue or stop first"));
	ENGINE_CHECK(!in(r.call("interactions_list"), {"objects"}).items().empty());
	(void)r.call("debug_breakpoints", Json::object({{"script", "Scripts/Safe.lua"}, {"breakpoints", Json::array({})}}));
	(void)r.call("debug_continue", Json::object({{"how", "continue"}}));
	for (int i = 0; i < 4; ++i) (void)r.call("step", Json::object({{"ticks", 120}}));
	ENGINE_CHECK_EQ(r.state("drawer", "drawer"), std::string("open"));
	const auto state = remote::to_json(r.call("game_state"));
	ENGINE_CHECK(says(state, "begin end "));
}

#ifdef ENGINE_EDITOR_EXE
// The pictures, which only a renderer makes: the preview's own camera, the HUD with `ui`, and the editor's view as it was after them.
ENGINE_TEST(previews_and_the_hud_are_seen_through_a_hidden_editor)
{
	Room r("hidden");
	const auto discovery = r.folder / "mcp";
	fs::create_directories(discovery);
	engine::test::BackgroundChild editor(fs::path(ENGINE_EDITOR_EXE).wstring(),
		{L"--hidden", L"--config-dir", (r.folder / "cfg").wstring(), L"--mcp", L"--mcp-dir", discovery.wstring(), L"--project", r.folder.wstring()}, (r.folder / "editor.log").wstring());
	ENGINE_REQUIRE(editor.started);
	const auto file = discovery / (std::to_string(editor.pid()) + ".json");
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(90);
	while (!fs::exists(file) && editor.running() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(50));
	ENGINE_REQUIRE(fs::exists(file));
	std::this_thread::sleep_for(std::chrono::milliseconds(1500)); // Its panels find their places in the first frames.
	std::string input = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"t\",\"version\":\"1\"}}}\n";
	int next = 1;
	const auto ask = [&](const char* tool, const char* arguments) {
		input += "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(++next) + ",\"method\":\"tools/call\",\"params\":{\"name\":\"" + tool + "\",\"arguments\":" + arguments + "}}\n";
		return next;
	};
	const int plain = ask("viewport_capture", R"({"width":320})");
	const int side = ask("interaction_preview", R"({"object":"chair","action":"sit","width":320})");
	const int above = ask("interaction_preview", R"({"object":"chair","action":"sit","width":320,"view":"above"})");
	const int after = ask("viewport_capture", R"({"width":320})");
	// A ceiling over it all: from above is from under it.
	ask("entity_create", R"({"name":"Ceiling","position":[0,2.55,0],"components":["COMPONENT Transform\nscale vector 12 0.1 12\n","COMPONENT Collider\nshape choice 1\n"]})");
	const int under = ask("interaction_preview", R"({"object":"chair","action":"sit","width":320,"view":"above"})");
	ask("undo", "{}");
	ask("play", "{}");
	const int used = ask("interaction_use", R"({"object":"chair","action":"sit"})");
	const int bare = ask("viewport_capture", R"({"width":640})");
	const int hud = ask("viewport_capture", R"({"width":640,"ui":true})");
	ask("stop", "{}");
	const auto run = engine::test::run_child(fs::path(ENGINE_MCP_EXE).wstring(), {L"--discovery-dir", discovery.wstring(), L"--project", r.folder.wstring()}, input, {}, 120000);
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK(!run.timed_out);
	std::map<std::int64_t, Json> results;
	for (const auto& line : engine::test::lines_of(run.out)) {
		auto read = remote::rpc::read_message(line);
		ENGINE_REQUIRE(std::holds_alternative<remote::rpc::Message>(read));
		const auto& message = std::get<remote::rpc::Message>(read);
		results[message.id.as_integer().value_or(-1)] = message.result;
	}
	editor.stop();
	const auto picture = [&](int id) {
		const auto* content = results[id].find("content");
		ENGINE_REQUIRE(content != nullptr && content->size() > 0);
		const auto* data = (*content)[0].find("data");
		if (!data) engine::test::report_failure(__FILE__, __LINE__, remote::to_json(results[id]));
		ENGINE_REQUIRE(data != nullptr);
		static constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		std::vector<std::uint8_t> png;
		std::uint32_t bits = 0;
		int held = 0;
		for (const char c : data->as_string()) {
			if (c == '=') break;
			bits = bits << 6 | std::uint32_t(alphabet.find(c));
			if ((held += 6) >= 8) png.push_back(std::uint8_t(bits >> (held -= 8)));
		}
		auto decoded = assets::import_image(png);
		ENGINE_REQUIRE(decoded);
		return std::move(decoded.value());
	};
	// How much of one picture is another colour in the other, in hundredths.
	const auto differs = [](const assets::TextureData& a, const assets::TextureData& b) {
		const std::size_t count = std::size_t(std::min(a.width, b.width)) * std::min(a.height, b.height);
		if (a.width != b.width) engine::test::report_failure(__FILE__, __LINE__, std::to_string(a.width) + " x " + std::to_string(a.height) + " and " + std::to_string(b.width) + " x " + std::to_string(b.height));
		ENGINE_REQUIRE(a.width == b.width && a.pixels.size() >= count * 4 && b.pixels.size() >= count * 4);
		std::size_t other = 0;
		for (std::size_t i = 0; i < count; ++i) {
			int apart = 0;
			for (std::size_t c = 0; c < 3; ++c) apart = std::max(apart, std::abs(int(a.pixels[i * 4 + c]) - int(b.pixels[i * 4 + c])));
			other += apart > 24;
		}
		return 100.0 * double(other) / double(count);
	};
	const auto first = picture(plain), then = picture(after), from_side = picture(side), from_above = picture(above);
	const double kept = differs(first, then), sideways = differs(first, from_side), down = differs(from_side, from_above);
	std::printf("    after the previews %.2f %% of the editor's view is another colour; the preview differs by %.0f %%, from above by %.0f %%\n", kept, sideways, down);
	ENGINE_CHECK(kept < 1);
	ENGINE_CHECK(sideways > 20);
	ENGINE_CHECK(down > 20);
	const auto from_under = picture(under);
	std::size_t other = 0;
	for (std::size_t i = 4; i < from_under.pixels.size(); i += 4)
		for (std::size_t c = 0; c < 3; ++c)
			if (std::abs(int(from_under.pixels[i + c]) - int(from_under.pixels[c])) > 24) {
				++other;
				break;
			}
	std::printf("    from under a ceiling %.0f %% is another colour than its corner\n", 400.0 * double(other) / double(from_under.pixels.size()));
	ENGINE_CHECK(other * 4 > from_under.pixels.size() / 5);
	ENGINE_CHECK(says(remote::to_json(results[under]), "under what is over it"));
	ENGINE_CHECK(!says(remote::to_json(results[above]), "under what is over it"));
	ENGINE_CHECK(says(remote::to_json(results[used]), "stays"));
	const auto scene = picture(bare), with_hud = picture(hud);
	const double drawn = differs(scene, with_hud);
	std::printf("    the HUD is %.2f %% of the view\n", drawn);
	ENGINE_CHECK(drawn > 0.3 && drawn < 30);
}
#endif
