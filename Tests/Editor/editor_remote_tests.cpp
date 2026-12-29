// The MCP bridge's editor end (Milestone 10, slices 2 and 3), without a window: every tool on an EditorSession with the
// Physics Shooter sample's scenes (and scratch projects for the tools that write files), the JSON-RPC handling, the busy
// wait, the pipe and its discovery file, and engine_mcp.exe connected to it end to end as a child process. Real
// EditorSession, scenes, assets and Lua; a stand-in RemoteHost. The last test starts the real editor with --hidden: its
// window is never shown or focused.
#include "engine/test/test.h"

#include "child_process.h"

#include <engine/assets/importers.h>
#include <engine/editor/EditorCommands.hpp>
#include <engine/editor/EditorSession.hpp>
#include <engine/editor/PropertyMeta.hpp>
#include <engine/editor/RemoteTools.hpp>
#include <engine/gameplay/game.h>
#include <engine/remote/guide.h>
#include <engine/remote/jsonrpc.h>
#include <engine/remote/pipe.h>
#include <engine/remote/png.h>
#include <engine/remote/tools.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <map>
#include <string>
#include <thread>
#include <variant>
#include <vector>

using namespace engine;
using namespace engine::editor;
using remote::Json;

namespace {

const std::filesystem::path sample = std::filesystem::path(GAMEENGINE_TEST_SAMPLES_DIR) / "PhysicsShooter";
const std::filesystem::path relay = std::filesystem::path(ENGINE_MCP_EXE);

struct FakeHost final : RemoteHost {
	MessageLog lines;
	CommandRegistry *commands = nullptr;
	bool is_busy = false;
	std::optional<DrawnMemory> drawn; // What a renderer would say; none without one.
	std::optional<DrawnMemory> drawn_memory() const override { return drawn; }
	std::string script_with_changes; // What the Script Editor holds unsaved.
	std::string unsaved_script() const override { return script_with_changes; }
	std::function<bool()> busy_when; // Also busy while this says so (a drag in the session, say).
	std::vector<std::filesystem::path> documents;
	const MessageLog *messages() const override { return &lines; }
	const CommandRegistry *registry() const override { return commands; }
	bool busy() const override { return is_busy || (busy_when && busy_when()); }
	void log(Severity severity, std::string text, LogLink link) override { lines.add({severity, std::move(text), std::move(link)}); }
	void document_changed(const std::filesystem::path &file) override { documents.push_back(file); }
};

// The sample open in the editor, with its main scene loaded.
struct Editor {
	EditorSession s;
	FakeHost host;
	RemoteTools tools{s, host};
	explicit Editor(const char *scene = "physics_shooter.scene")
	{
		ENGINE_REQUIRE(s.open_project(sample));
		ENGINE_REQUIRE(s.load(sample / scene));
	}
	// An empty project of its own in `folder`, for the tools that write files (never the sample's).
	Editor(const std::filesystem::path &folder, std::nullptr_t)
	{
		std::filesystem::create_directories(folder / "Assets");
		ENGINE_REQUIRE(s.open_project(folder));
	}
	// A tool's result, which must not be an error, read as JSON.
	Json call(std::string_view tool, std::string_view arguments = "{}")
	{
		auto args = remote::parse_json(arguments);
		ENGINE_REQUIRE(args);
		const auto result = tools.call(tool, args.value());
		ENGINE_REQUIRE(result.content.size() == 1);
		if (result.is_error) engine::test::report_failure(__FILE__, __LINE__, std::string(tool) + ": " + result.content[0].text);
		ENGINE_REQUIRE(!result.is_error);
		auto value = remote::parse_json(result.content[0].text);
		ENGINE_REQUIRE(value);
		return value.value();
	}
	// A tool's error text, which it must be.
	std::string refused(std::string_view tool, std::string_view arguments = "{}")
	{
		auto args = remote::parse_json(arguments);
		ENGINE_REQUIRE(args);
		const auto result = tools.call(tool, args.value());
		ENGINE_REQUIRE(result.is_error);
		ENGINE_REQUIRE(result.content.size() == 1);
		return result.content[0].text;
	}
	EntityId find(const std::string &name) const
	{
		for (const auto &e : s.scene().snapshot().entities)
			if (e.name == name) return e.id;
		return 0;
	}
};

bool mentions(const std::string &text, std::string_view part) { return text.find(part) != std::string::npos; }

std::filesystem::path scratch(const std::string &name)
{
	const auto folder = std::filesystem::temp_directory_path() / ("editor_remote_tests_" + name + "_" + std::to_string(remote::current_process_id()));
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder);
	return folder;
}

std::uint64_t count(const Json &value) { return std::uint64_t(value.as_integer().value_or(-1)); }

} // namespace

// ---- The read tools ----

// Milestone 14, slice T3: a client of the pipe itself gets the guide too, with no project open and in Play, and nothing changes by it.
ENGINE_TEST(the_editor_answers_the_guide_as_the_relay_does)
{
	EditorSession s;
	RemoteHost host;
	RemoteTools tools(s, host);
	const auto asked = [&](const std::string &about) {
		const auto result = tools.call("guide", about.empty() ? Json::object() : Json::object({{"about", about}}));
		ENGINE_CHECK(!result.is_error);
		ENGINE_REQUIRE(result.content.size() == 1);
		ENGINE_CHECK_EQ(result.content[0].text, remote::guide::answer(about, package::program_folder()));
		return result.content[0].text;
	};
	ENGINE_CHECK(mentions(asked(""), "- `triggers`: "));
	const auto steps = s.commands().undo_size();
	ENGINE_REQUIRE(s.play());
	ENGINE_CHECK(mentions(asked("engine.game.win"), "`engine.game.win()`"));
	ENGINE_CHECK(mentions(asked("phisics"), "The nearest topics:\n- `physics`: "));
	ENGINE_CHECK(mentions(asked("nonsense word"), "No topic is near it. All of them:\n- `basics`: "));
	s.stop();
	ENGINE_CHECK_EQ(s.commands().undo_size(), steps);
}

ENGINE_TEST(editor_status_says_what_is_open)
{
	Editor e;
	e.s.select(e.s.scene().snapshot().entities.front().id);
	e.host.is_busy = true;
	const auto status = e.call("editor_status");
	ENGINE_CHECK(mentions(status.find("project")->as_string(), "PhysicsShooter"));
	ENGINE_CHECK_EQ(status.find("scene")->as_string(), std::string("physics_shooter.scene"));
	ENGINE_CHECK(mentions(status.find("scene_file")->as_string(), "physics_shooter.scene"));
	ENGINE_CHECK_EQ(status.find("play_state")->as_string(), std::string("editing"));
	ENGINE_CHECK_EQ(count(*status.find("entities")), std::uint64_t(e.s.scene().size()));
	ENGINE_CHECK(*status.find("dirty") == Json(false));
	ENGINE_CHECK(*status.find("busy") == Json(true));
	ENGINE_CHECK_EQ(status.find("selection")->size(), std::size_t(1));
	ENGINE_CHECK(status.find("history")->find("latest")->size() >= 1); // "Load Scene".
	ENGINE_CHECK(status.find("tools_ready")->size() >= 8);
}

// Milestone 14, slice 0: what the assets take, and more of it where there is a renderer.
ENGINE_TEST(editor_status_counts_the_memory_of_the_assets)
{
	Editor e;
	const auto alone = e.call("editor_status");
	const auto *memory = alone.find("memory");
	ENGINE_REQUIRE(memory != nullptr);
	ENGINE_CHECK_EQ(count(*memory->find("decoded_assets")), std::uint64_t(e.s.content().held_bytes().total()));
	ENGINE_CHECK(memory->find("gpu") == nullptr);
	DrawnMemory drawn;
	drawn.gpu.texture_bytes = 100;
	drawn.gpu.mesh_bytes = 20;
	drawn.gpu.target_bytes = 3;
	drawn.gpu.other_bytes = 4;
	drawn.formats.bc5 = true;
	const auto bottle = e.s.content().database()->find("models/WaterBottle.glb");
	ENGINE_REQUIRE(bottle.has_value());
	drawn.largest.push_back({bottle->id, assets::AssetType::Mesh, 90});
	e.host.drawn = drawn;
	const auto status = e.call("editor_status");
	memory = status.find("memory");
	ENGINE_REQUIRE(memory != nullptr && memory->find("largest") != nullptr);
	ENGINE_CHECK_EQ(count(*memory->find("gpu")), std::uint64_t(127));
	ENGINE_CHECK_EQ(count(*memory->find("gpu_textures")), std::uint64_t(100));
	ENGINE_CHECK_EQ(count(*memory->find("gpu_meshes")), std::uint64_t(20));
	ENGINE_CHECK_EQ(count(*memory->find("gpu_targets")), std::uint64_t(3));
	ENGINE_CHECK_EQ(count(*memory->find("gpu_other")), std::uint64_t(4));
	ENGINE_REQUIRE(memory->find("largest")->size() == 1);
	const auto &first = memory->find("largest")->items().front();
	ENGINE_CHECK_EQ(first.find("asset")->as_string(), std::string("models/WaterBottle.glb"));
	ENGINE_CHECK_EQ(count(*first.find("bytes")), std::uint64_t(90));
	ENGINE_CHECK(mentions(memory->find("texture_formats")->as_string(), "BC5 yes"));
}

ENGINE_TEST(scene_entities_pages_and_filters)
{
	Editor e;
	const auto all = e.s.scene().snapshot().entities;
	const auto first = e.call("scene_entities");
	ENGINE_CHECK_EQ(count(*first.find("total")), std::uint64_t(all.size()));
	ENGINE_CHECK_EQ(first.find("entities")->size(), std::min<std::size_t>(all.size(), 200));
	// Pages of 5 from a cursor cover every entity once, in scene order.
	std::vector<std::uint64_t> seen;
	Json cursor(0);
	while (!cursor.is_null()) {
		const auto page = e.call("scene_entities", "{\"limit\":5,\"cursor\":" + remote::to_json(cursor) + "}");
		ENGINE_CHECK(page.find("entities")->size() <= 5);
		for (const auto &entity : page.find("entities")->items()) seen.push_back(count(*entity.find("id")));
		cursor = *page.find("cursor");
	}
	ENGINE_REQUIRE(seen.size() == all.size());
	for (std::size_t i = 0; i < all.size(); ++i) ENGINE_CHECK_EQ(seen[i], std::uint64_t(all[i].id));
	// By component: exactly the entities with a camera; each says it has one.
	std::size_t cameras = 0;
	for (const auto &entity : all) cameras += entity.components.camera ? 1 : 0;
	ENGINE_REQUIRE(cameras > 0);
	const auto with_camera = e.call("scene_entities", "{\"component\":\"camera\"}");
	ENGINE_CHECK_EQ(count(*with_camera.find("total")), std::uint64_t(cameras));
	for (const auto &entity : with_camera.find("entities")->items()) {
		bool has = false;
		for (const auto &c : entity.find("components")->items()) has = has || c.as_string() == "camera";
		ENGINE_CHECK(has);
	}
	// An interactive object says so (Milestone 14).
	ENGINE_CHECK_EQ(count(*e.call("scene_entities", "{\"component\":\"interact\"}").find("total")), std::uint64_t(0));
	ENGINE_REQUIRE(e.s.execute(commands::SetInteract{all.front().id, InteractComponent{{5, "chair.object"}, "chair", {}, {}}}));
	const auto objects = e.call("scene_entities", "{\"component\":\"interact\"}");
	ENGINE_REQUIRE(objects.find("entities")->size() == 1);
	const auto &object = objects.find("entities")->items().front();
	ENGINE_CHECK_EQ(count(*object.find("id")), std::uint64_t(all.front().id));
	ENGINE_CHECK_EQ(object.find("components")->items().back().as_string(), std::string("interact"));
	// By name, in any case.
	const auto &named = all.front().name;
	std::string upper = named;
	for (auto &c : upper) c = char(std::toupper(static_cast<unsigned char>(c)));
	const auto by_name = e.call("scene_entities", "{\"filter\":" + remote::json_quote(upper) + "}");
	ENGINE_CHECK(count(*by_name.find("total")) >= 1);
	ENGINE_CHECK(e.call("scene_entities", "{\"filter\":\"no entity is called this\"}").find("entities")->size() == 0);
	ENGINE_CHECK(mentions(e.refused("scene_entities", "{\"component\":\"wheel\"}"), "must be one of"));
}

namespace {
// What scene_entities answered before Milestone 12's slice 1a, from a copy of the scene: every match from the cursor on.
struct PageBefore { std::vector<std::uint64_t> ids; std::size_t total = 0; };
PageBefore page_before(const Scene &scene, const std::string &filter, bool cameras, std::size_t cursor, std::size_t limit)
{
	PageBefore page;
	for (const auto &e : scene.snapshot().entities) {
		if (e.name.find(filter) == std::string::npos || (cameras && !e.components.camera)) continue;
		if (page.total++ < cursor || page.ids.size() >= limit) continue;
		page.ids.push_back(e.id);
	}
	return page;
}
} // namespace

ENGINE_TEST(scene_entities_cursor_keeps_its_meaning)
{
	Editor e;
	for (int i = 0; i < 40; ++i) ENGINE_REQUIRE(e.s.create("paged_" + std::to_string(i % 7), 0, i % 5 ? Components{} : Components{{}, CameraComponent{}, {}}));
	for (const std::string filter : {"", "paged_3", "paged_"})
		for (const bool cameras : {false, true})
			for (const std::size_t cursor : {0, 1, 7, 39, 40, 1000})
				for (const std::size_t limit : {1, 6, 200}) {
					const auto want = page_before(e.s.scene(), filter, cameras, cursor, limit);
					const auto page = e.call("scene_entities", "{\"filter\":\"" + filter + "\",\"cursor\":" + std::to_string(cursor) + ",\"limit\":" + std::to_string(limit) +
						(cameras ? ",\"component\":\"camera\"}" : "}"));
					std::vector<std::uint64_t> ids;
					for (const auto &entity : page.find("entities")->items()) ids.push_back(count(*entity.find("id")));
					ENGINE_CHECK((ids == want.ids));
					ENGINE_CHECK_EQ(count(*page.find("total")), std::uint64_t(want.total));
					// The next cursor counts matches, not entities; none after the last page.
					if (cursor + ids.size() < want.total) ENGINE_CHECK_EQ(count(*page.find("cursor")), std::uint64_t(cursor + ids.size()));
					else ENGINE_CHECK(page.find("cursor")->is_null());
				}
}

// Milestone 12, slice 1a: one page at 20,000 entities within 2 ms (5800X). The median; run with no other test beside it.
ENGINE_TEST(a_page_of_twenty_thousand_entities_meets_its_time)
{
	Editor e(scratch("page_time"), nullptr);
	SceneSnapshot scene;
	for (int i = 0; i < 20000; ++i) {
		EntityRecord piece;
		piece.id = EntityId(i + 1);
		piece.name = "Piece " + std::to_string(i);
		piece.components.mesh = MeshComponent{};
		piece.components.body = RigidBodyComponent{};
		piece.components.body->kind = BodyKind::Static;
		piece.components.colliders.push_back(ColliderComponent{});
		scene.entities.push_back(std::move(piece));
	}
	scene.next_id = 20001;
	ENGINE_REQUIRE(e.s.execute(commands::ReplaceScene{std::move(scene)}));
	const auto median = [&](const std::string &arguments) {
		auto args = remote::parse_json(arguments);
		ENGINE_REQUIRE(args);
		std::vector<double> took;
		for (int i = 0; i < 21; ++i) {
			const auto start = std::chrono::steady_clock::now();
			const auto result = e.tools.call("scene_entities", args.value());
			took.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
			ENGINE_REQUIRE(!result.is_error);
		}
		std::ranges::sort(took);
		return took[took.size() / 2];
	};
	const double first = median("{}"), last = median("{\"cursor\":19800}"), filtered = median("{\"filter\":\"piece 1234\"}"), component = median("{\"component\":\"collider\"}");
	std::printf("20000 entities, one scene_entities page, medians: first %.2f ms, last %.2f, by name %.2f, by component %.2f\n", first, last, filtered, component);
#ifdef NDEBUG
	ENGINE_CHECK(first <= 2);
	ENGINE_CHECK(last <= 2);
	ENGINE_CHECK(filtered <= 2);
	ENGINE_CHECK(component <= 2);
#endif
	std::filesystem::remove_all(e.s.project());
}

// Milestone 12, fix F3: ids are unsigned 64-bit, but the tools read them as signed: an entity of id 2^63 or more could
// not be got, set, moved, selected or deleted ("\"id\" must be an integer").
ENGINE_TEST(tools_reach_entities_with_ids_past_int64)
{
	const auto folder = scratch("big_ids");
	Editor e(folder, nullptr);
	const std::string past = "9223372036854775813", last = "18446744073709551614";
	{
		std::ofstream scene(folder / "big_ids.scene", std::ios::binary);
		scene << "ENGINE_SCENE 8 18446744073709551615 2\nENTITY " << past << " 0 \"Past int64\" 0 0 0 0 0 0 1 1 1 1\nENTITY " << last << ' ' << past
			  << " \"Last id\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 0\n";
	}
	ENGINE_REQUIRE(e.s.load(folder / "big_ids.scene"));
	const EntityId past_id = 9223372036854775813ull, last_id = 18446744073709551614ull;
	const auto got = e.call("entity_get", "{\"id\":" + last + "}");
	ENGINE_CHECK_EQ(got.find("name")->as_string(), std::string("Last id"));
	ENGINE_CHECK(got.find("id")->as_unsigned() == std::uint64_t(last_id));
	ENGINE_CHECK(e.call("entity_get", "{\"name\":\"Last id\"}").find("id")->as_unsigned() == std::uint64_t(last_id));
	const auto listed = e.call("scene_entities");
	ENGINE_REQUIRE(listed.find("entities")->size() == 2);
	ENGINE_CHECK((*listed.find("entities"))[1].find("parent")->as_unsigned() == std::uint64_t(past_id));
	e.call("entity_set", "{\"id\":" + last + ",\"position\":[1,2,3]}");
	ENGINE_CHECK_NEAR(e.s.scene().inspect(last_id)->transform.position.y, 2.0, 1e-12);
	e.call("entity_reparent", "{\"id\":" + last + ",\"parent\":0}");
	ENGINE_CHECK_EQ(e.s.scene().inspect(last_id)->parent, EntityId(0));
	e.call("entity_reparent", "{\"id\":" + last + ",\"parent\":" + past + "}");
	ENGINE_CHECK_EQ(e.s.scene().inspect(last_id)->parent, past_id);
	e.call("select", "{\"ids\":[" + past + "]}");
	ENGINE_CHECK(e.s.selected().size() == 1 && e.s.selection() == past_id);
	e.call("camera_focus", "{\"ids\":[" + last + "]}");
	ENGINE_CHECK(mentions(e.refused("entity_get", "{\"id\":18446744073709551613}"), "No entity has the id 18446744073709551613"));
	ENGINE_CHECK(mentions(e.refused("entity_get", "{\"id\":18446744073709551616}"), "must be an integer"));
	e.call("entity_delete", "{\"ids\":[" + past + "]}");
	ENGINE_CHECK(e.s.scene().size() == 0);
	std::filesystem::remove_all(folder);
}

// Milestone 12, fix F3: a save that fails (a scene too big to open again is now one) left the session naming the file
// it could not write, so editor_status and the title showed a scene that was not there. The name changes on success.
ENGINE_TEST(a_failed_save_keeps_the_scene_s_name)
{
	const auto folder = scratch("failed_save");
	Editor e(folder, nullptr);
	e.call("entity_create", "{\"name\":\"Kept\"}");
	ENGINE_REQUIRE(e.s.save(folder / "first.scene"));
	ENGINE_CHECK(e.s.document() == folder / "first.scene");
	e.call("entity_create", "{\"name\":\"Unsaved\"}");
	ENGINE_CHECK(!e.s.save(folder / "no such folder" / "second.scene"));
	ENGINE_CHECK(e.s.document() == folder / "first.scene");
	ENGINE_CHECK(e.s.dirty());
	ENGINE_CHECK(!std::filesystem::exists(folder / "no such folder"));
	std::filesystem::remove_all(folder);
}

// Milestone 12, fix F3 (issue 7): a scene that would write out past max_scene_file_bytes, which no reader would open
// again, is refused by the save itself: the old file stays as it was, no .tmp is left, the message names the size and
// the session still names the scene it had. Scripts with 64 text properties of 4000 bytes make it big with few
// entities (1100 of about 260 KB each).
ENGINE_TEST(a_scene_too_big_to_open_again_is_not_saved)
{
	const auto folder = scratch("too_big_to_save");
	Editor e(folder, nullptr);
	e.call("entity_create", "{\"name\":\"Kept\"}");
	ENGINE_REQUIRE(e.s.save(folder / "first.scene"));
	const auto read_all = [](const std::filesystem::path &file) {
		std::ifstream in(file, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(in), {});
	};
	const auto before = read_all(folder / "first.scene");
	{
		SceneSnapshot big;
		ScriptComponent script;
		script.script = AssetRef{0x0123456789abcdefull, "Scripts/big.lua"};
		for (std::size_t i = 0; i < max_script_properties; ++i) script.properties.push_back({"p" + std::to_string(i), std::string(4000, 'x')});
		for (EntityId id = 1; id <= 1100; ++id) {
			big.entities.push_back({id, "Big " + std::to_string(id), 0, {}});
			big.entities.back().components.script = script;
		}
		big.next_id = 1101;
		ENGINE_REQUIRE(e.s.execute(commands::ReplaceScene{std::move(big)}, "Make it big"));
	}
	for (const auto &target : {folder / "first.scene", folder / "other.scene"}) {
		const auto saved = e.s.save(target);
		ENGINE_REQUIRE(!saved);
		const std::string message = saved.error().message;
		ENGINE_CHECK(mentions(message, "too big to save") && mentions(message, "256 MiB") && mentions(message, "the scene file was not changed"));
		auto temp = target;
		temp += ".tmp";
		ENGINE_CHECK(!std::filesystem::exists(temp));
		ENGINE_CHECK(e.s.document() == folder / "first.scene");
		ENGINE_CHECK(e.s.dirty());
	}
	ENGINE_CHECK(read_all(folder / "first.scene") == before);
	ENGINE_CHECK(!std::filesystem::exists(folder / "other.scene"));
	std::filesystem::remove_all(folder);
}

// Milestone 12, fix F3 (review): only entity ids take whole numbers past 2^63 - 1. Every other integer argument is
// read as a signed number, so such a value is refused, not read as the default (collider 0, slot 0, the first line).
ENGINE_TEST(integers_past_int64_are_refused_where_they_are_not_entity_ids)
{
	Editor e;
	const auto before = e.s.scene().snapshot();
	EntityId with_collider = 0;
	for (const auto &entity : before.entities)
		if (!entity.components.colliders.empty()) {
			with_collider = entity.id;
			break;
		}
	ENGINE_REQUIRE(with_collider != 0);
	const auto id = std::to_string(with_collider);
	const std::string past = "18446744073709551615";
	ENGINE_CHECK(mentions(e.refused("entity_set", "{\"id\":" + id + ",\"remove\":\"collider\",\"index\":" + past + "}"), "\"index\" must be at most 9223372036854775807"));
	ENGINE_CHECK(mentions(e.refused("entity_set", "{\"id\":" + id + ",\"remove\":\"behavior\",\"index\":9223372036854775808}"), "\"index\" must be at most"));
	ENGINE_CHECK(mentions(e.refused("asset_assign", "{\"entity\":" + id + ",\"asset\":\"materials/none.material\",\"slot\":" + past + "}"), "\"slot\" must be at most"));
	ENGINE_CHECK(mentions(e.refused("log_read", "{\"cursor\":" + past + "}"), "\"cursor\" must be at most"));
	ENGINE_CHECK(mentions(e.refused("scene_entities", "{\"cursor\":" + past + "}"), "\"cursor\" must be at most"));
	ENGINE_CHECK(e.s.scene().snapshot() == before);
	// Ids still reach 2^64 - 1, and no further.
	ENGINE_CHECK(mentions(e.refused("entity_get", "{\"id\":" + past + "}"), "No entity has the id " + past));
	ENGINE_CHECK(mentions(e.refused("select", "{\"ids\":[" + past + "]}"), "No entity has the id " + past));
	ENGINE_CHECK(mentions(e.refused("entity_get", "{\"id\":18446744073709551616}"), "must be an integer"));
}

ENGINE_TEST(entity_get_gives_components_as_the_inspectors_text)
{
	Editor e;
	EntityRecord with_mesh;
	for (const auto &entity : e.s.scene().snapshot().entities)
		if (entity.components.mesh && entity.parent == 0 && !entity.name.empty()) {
			with_mesh = entity;
			break;
		}
	ENGINE_REQUIRE(with_mesh.id != 0);
	const auto got = e.call("entity_get", "{\"id\":" + std::to_string(with_mesh.id) + "}");
	ENGINE_CHECK_EQ(got.find("name")->as_string(), with_mesh.name);
	ENGINE_CHECK(got.find("world")->find("position")->size() == 3);
	const Json &components = *got.find("components");
	ENGINE_REQUIRE(components.size() >= 2);
	ENGINE_CHECK_EQ(components[0].find("component")->as_string(), std::string("transform"));
	// The transform's text reads back into the same transform, as the Inspector's Paste Component would.
	Transform read;
	ENGINE_REQUIRE(component_from_text(transform_properties(), components[0].find("text")->as_string(), read));
	ENGINE_CHECK_NEAR(read.position.x, with_mesh.transform.position.x, 1e-9);
	ENGINE_CHECK_NEAR(read.position.y, with_mesh.transform.position.y, 1e-9);
	ENGINE_CHECK_NEAR(read.scale.z, with_mesh.transform.scale.z, 1e-9);
	const auto mesh_text = components[1].find("text")->as_string();
	ENGINE_CHECK(mesh_text.starts_with("COMPONENT Mesh Renderer\n"));
	MeshComponent mesh;
	ENGINE_REQUIRE(component_from_text(mesh_properties(), mesh_text, mesh));
	ENGINE_CHECK((mesh.color == with_mesh.components.mesh->color));

	// By name, when the name is the only one.
	std::map<std::string, int> names;
	for (const auto &entity : e.s.scene().snapshot().entities) ++names[entity.name];
	std::string unique;
	for (const auto &[name, n] : names)
		if (n == 1 && !name.empty()) { unique = name; break; }
	ENGINE_REQUIRE(!unique.empty());
	ENGINE_CHECK_EQ(count(*e.call("entity_get", "{\"name\":" + remote::json_quote(unique) + "}").find("id")), std::uint64_t(e.find(unique)));
	ENGINE_CHECK(mentions(e.refused("entity_get", "{\"id\":999999}"), "No entity has the id 999999"));
	ENGINE_CHECK(mentions(e.refused("entity_get", "{\"name\":\"nobody\"}"), "No entity is called"));
	ENGINE_CHECK(mentions(e.refused("entity_get"), "needs an id or a name"));
}

ENGINE_TEST(entity_get_shows_scripts_and_behaviors)
{
	Editor e;
	bool script = false, behavior = false;
	for (const auto &entity : e.s.scene().snapshot().entities) {
		if (!(entity.components.script && !script) && !(!entity.components.behaviors.empty() && !behavior)) continue;
		const auto got = e.call("entity_get", "{\"id\":" + std::to_string(entity.id) + "}");
		for (const auto &c : got.find("components")->items()) {
			const auto &text = c.find("text")->as_string();
			if (c.find("component")->as_string() == "script") {
				ENGINE_CHECK(text.starts_with("SCRIPT " + assets::to_string(assets::AssetId{entity.components.script->script.id})));
				script = true;
			}
			if (c.find("component")->as_string() == "behavior") {
				ENGINE_CHECK(text.starts_with("BEHAVIOR "));
				behavior = true;
			}
		}
	}
	ENGINE_CHECK(script);
	ENGINE_CHECK(behavior);
}

ENGINE_TEST(assets_list_and_asset_info_describe_the_project)
{
	Editor e;
	const auto all = e.call("assets_list");
	ENGINE_CHECK_EQ(count(*all.find("total")), std::uint64_t(e.s.assets().size()));
	const auto scripts = e.call("assets_list", "{\"type\":\"script\"}");
	ENGINE_REQUIRE(count(*scripts.find("total")) >= 5);
	for (const auto &a : scripts.find("assets")->items()) ENGINE_CHECK_EQ(a.find("type")->as_string(), std::string("script"));
	const auto page = e.call("assets_list", "{\"limit\":2}");
	ENGINE_CHECK_EQ(page.find("assets")->size(), std::size_t(2));
	ENGINE_CHECK(count(*page.find("cursor")) == 2);

	// A script: by path (with or without Assets/) and by id, with what it declares.
	const auto gate = e.call("asset_info", "{\"asset\":\"Scripts/Gate.lua\"}");
	ENGINE_CHECK_EQ(gate.find("type")->as_string(), std::string("script"));
	ENGINE_REQUIRE(gate.find("script") != nullptr);
	ENGINE_CHECK(gate.find("script")->find("callbacks")->size() >= 1);
	const auto id = gate.find("id")->as_string();
	ENGINE_CHECK_EQ(std::string(e.call("asset_info", "{\"asset\":\"" + id + "\"}").find("path")->as_string()), std::string("Scripts/Gate.lua"));
	ENGINE_CHECK_EQ(std::string(e.call("asset_info", "{\"asset\":\"Assets/Scripts/Gate.lua\"}").find("id")->as_string()), id);
	// The scene's entities that use it.
	std::size_t users = 0;
	for (const auto &entity : e.s.scene().snapshot().entities) users += entity.components.script && entity.components.script->script.path == "Scripts/Gate.lua" ? 1 : 0;
	ENGINE_CHECK_EQ(gate.find("used_by")->size(), users);
	// A material, with its values as the file writes them.
	const auto glass = e.call("asset_info", "{\"asset\":\"materials/glass.material\"}");
	ENGINE_CHECK_EQ(glass.find("type")->as_string(), std::string("material"));
	ENGINE_CHECK(mentions(glass.find("material")->as_string(), "ENGINE_MATERIAL"));
	ENGINE_CHECK(mentions(e.refused("asset_info", "{\"asset\":\"nothing/here.png\"}"), "No asset nothing/here.png"));
	ENGINE_CHECK(mentions(e.refused("asset_info", "{\"asset\":\"../Game.project\"}"), "No asset"));
}

ENGINE_TEST(assets_list_filters_by_every_asset_type)
{
	// The schema's enum names every type the database gives, so each can be asked for and none is answered unlisted.
	const auto *tool = remote::find_tool("assets_list");
	ENGINE_REQUIRE(tool != nullptr);
	auto schema = remote::parse_json(tool->input_schema);
	ENGINE_REQUIRE(schema);
	const Json *allowed = schema.value().find("properties")->find("type")->find("enum");
	ENGINE_REQUIRE(allowed != nullptr);
	std::vector<std::string> names;
	for (const auto &name : allowed->items()) names.emplace_back(name.as_string());
	for (int t = 0; t <= int(assets::AssetType::Object); ++t) {
		const std::string name = assets::to_string(assets::AssetType(t));
		ENGINE_CHECK(std::count(names.begin(), names.end(), name) == 1);
	}
	ENGINE_CHECK_EQ(names.size(), std::size_t(int(assets::AssetType::Object) + 1));

	// An animation graph is listed under its type and described.
	const auto folder = scratch("animgraph");
	std::filesystem::create_directories(folder / "Assets" / "Animation");
	{
		std::ofstream graph(folder / "Assets" / "Animation" / "Hero.animgraph", std::ios::binary);
		graph << "ENGINE_ANIMGRAPH 1\nstate idle clip \"Idle\"\n";
	}
	{
		Editor e(folder, nullptr);
		const auto graphs = e.call("assets_list", "{\"type\":\"animgraph\"}");
		ENGINE_CHECK_EQ(count(*graphs.find("total")), std::uint64_t(1));
		ENGINE_REQUIRE(graphs.find("assets")->size() == 1);
		const auto &graph = (*graphs.find("assets"))[0];
		ENGINE_CHECK_EQ(graph.find("path")->as_string(), std::string("Animation/Hero.animgraph"));
		ENGINE_CHECK_EQ(graph.find("type")->as_string(), std::string("animgraph"));
		const auto info = e.call("asset_info", "{\"asset\":\"Animation/Hero.animgraph\"}");
		ENGINE_CHECK_EQ(info.find("type")->as_string(), std::string("animgraph"));
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(script_read_gives_the_files_text)
{
	Editor e;
	const auto read = e.call("script_read", "{\"asset\":\"Scripts/Gate.lua\"}");
	const auto text = e.s.script_text(*assets::parse_asset_id(read.find("id")->as_string()));
	ENGINE_REQUIRE(text);
	ENGINE_CHECK_EQ(read.find("text")->as_string(), text.value());
	ENGINE_CHECK(mentions(e.refused("script_read", "{\"asset\":\"materials/glass.material\"}"), "is not a script"));
}

ENGINE_TEST(commands_list_lists_the_editors_commands)
{
	Editor e;
	// With no registry: the default table, none runnable.
	const auto table = e.call("commands_list");
	ENGINE_CHECK(table.find("commands")->size() > 50);
	const auto mcp = e.call("commands_list", "{\"filter\":\"allow mcp\"}");
	ENGINE_REQUIRE(mcp.find("commands")->size() == 1);
	ENGINE_CHECK_EQ((*mcp.find("commands"))[0].find("id")->as_string(), std::string("Edit.AllowMcp"));
	// With the editor's registry: whether each can run now, and toggles that are on.
	CommandRegistry registry;
	for (auto info : default_command_table()) ENGINE_REQUIRE(registry.add(std::move(info)));
	ENGINE_REQUIRE(registry.bind("Edit.AllowMcp", [] {}, [] { return true; }, [] { return true; }));
	e.host.commands = &registry;
	const auto bound = e.call("commands_list", "{\"filter\":\"Edit.AllowMcp\"}");
	ENGINE_REQUIRE(bound.find("commands")->size() == 1);
	const Json &row = (*bound.find("commands"))[0];
	ENGINE_CHECK(*row.find("enabled") == Json(true));
	ENGINE_CHECK(*row.find("checked") == Json(true));
	const auto save = e.call("commands_list", "{\"filter\":\"File.Save\"}");
	ENGINE_REQUIRE(save.find("commands")->size() >= 1);
	ENGINE_CHECK_EQ((*save.find("commands"))[0].find("shortcut")->as_string(), std::string("Ctrl+S"));
}

ENGINE_TEST(log_read_follows_the_message_log_from_a_cursor)
{
	Editor e;
	auto &log = e.host.lines;
	log.add({Severity::Info, "first"});
	log.add({Severity::Warning, "second", LogLink::entity(7, "Seven")});
	log.add({Severity::Info, "typed in the console", {}, true});
	const auto read = e.call("log_read");
	ENGINE_REQUIRE(read.find("entries")->size() == 2); // The Console's own lines are left out.
	ENGINE_CHECK_EQ((*read.find("entries"))[0].find("text")->as_string(), std::string("first"));
	ENGINE_CHECK_EQ((*read.find("entries"))[1].find("severity")->as_string(), std::string("warning"));
	ENGINE_CHECK_EQ(count(*(*read.find("entries"))[1].find("link")->find("id")), std::uint64_t(7));
	const auto cursor = count(*read.find("cursor"));
	ENGINE_CHECK_EQ(cursor, std::uint64_t(3));
	// Only what came since; clearing the log does not start the count again.
	ENGINE_CHECK(e.call("log_read", "{\"cursor\":3}").find("entries")->size() == 0);
	log.clear();
	log.add({Severity::Error, "third"});
	const auto after = e.call("log_read", "{\"cursor\":3}");
	ENGINE_REQUIRE(after.find("entries")->size() == 1);
	ENGINE_CHECK_EQ((*after.find("entries"))[0].find("text")->as_string(), std::string("third"));
	ENGINE_CHECK_EQ(count(*(*after.find("entries"))[0].find("seq")), std::uint64_t(3));
	// A limit, then the rest from the cursor it gives.
	for (int i = 0; i < 10; ++i) log.add({Severity::Info, "line " + std::to_string(i)});
	const auto some = e.call("log_read", "{\"cursor\":4,\"limit\":4}");
	ENGINE_CHECK_EQ(some.find("entries")->size(), std::size_t(4));
	const auto rest = e.call("log_read", "{\"cursor\":" + std::to_string(count(*some.find("cursor"))) + "}");
	ENGINE_CHECK_EQ(rest.find("entries")->size(), std::size_t(6));
	ENGINE_CHECK_EQ((*rest.find("entries"))[0].find("text")->as_string(), std::string("line 4"));
	// Lines that fell out of the log are counted as dropped.
	for (std::size_t i = 0; i < MessageLog::limit; ++i) log.add({Severity::Info, "flood"});
	const auto late = e.call("log_read", "{\"cursor\":0,\"limit\":1}");
	ENGINE_CHECK(count(*late.find("dropped")) > 0);
}

ENGINE_TEST(game_state_is_the_headless_runners_json_in_play)
{
	Editor e;
	const auto editing = e.call("game_state");
	ENGINE_CHECK_EQ(editing.find("play_state")->as_string(), std::string("editing"));
	ENGINE_REQUIRE(e.s.play());
	(void)e.s.frame(1.5);
	ENGINE_REQUIRE(e.s.game() != nullptr);
	e.s.game()->start();
	for (int i = 0; i < 30; ++i) {
		(void)e.s.frame(1.5);
		e.s.update(EditorSession::fixed_step);
	}
	const auto state = e.call("game_state");
	ENGINE_CHECK_EQ(count(*state.find("tick")), std::uint64_t(e.s.runtime_ticks()));
	ENGINE_CHECK_EQ(state.find("screen")->as_string(), std::string("playing"));
	ENGINE_REQUIRE(state.find("game")->is_object());
	ENGINE_CHECK_EQ(state.find("game")->find("phase")->as_string(), std::string("playing"));
	ENGINE_CHECK(state.find("entities")->size() > 0);
	ENGINE_CHECK(state.find("scripts")->size() > 0);
	ENGINE_CHECK(state.find("script_errors")->is_array());
	// The same tick gives the same bytes.
	const auto again = e.tools.call("game_state", Json::object());
	auto reread = remote::parse_json(again.content[0].text);
	ENGINE_REQUIRE(reread);
	ENGINE_CHECK((reread.value() == state));
	ENGINE_REQUIRE(e.s.stop());
}

// Milestone 11 slice 3a: game_state lists what the last frame could not use from the content, as the headless runner
// does (an animator that cannot play, an animator's graph that names a clip its model lacks).
ENGINE_TEST(game_state_lists_the_last_frames_content_problems)
{
	Editor e;
	ENGINE_REQUIRE(e.s.play());
	(void)e.s.frame(1.5);
	Components lonely;
	lonely.animator = AnimatorComponent{};
	ENGINE_REQUIRE(e.s.execute(commands::CreateEntity{"Lonely", {}, 0, 0, lonely}));
	(void)e.s.frame(1.5);
	const auto state = e.call("game_state");
	const auto *problems = state.find("content_problems");
	ENGINE_REQUIRE(problems != nullptr && problems->is_array());
	ENGINE_CHECK_EQ(problems->size(), e.s.asset_problems().size());
	bool listed = false;
	for (const auto &p : problems->items()) listed = listed || p.as_string().starts_with("Animator on 'Lonely' cannot play");
	ENGINE_CHECK(listed);
	ENGINE_REQUIRE(e.s.stop());
}

ENGINE_TEST(every_tool_runs_and_bad_arguments_are_errors)
{
	// Slice 2 answered "not available yet" for the tools slice 3 adds; now every tool of the table runs.
	Editor e;
	for (const auto &tool : remote::tool_table()) ENGINE_CHECK(tool.ready);
	const auto before = e.s.editor_scene().snapshot();
	const auto history = e.s.history_names();
	// A change that cannot be made changes nothing and adds no step.
	ENGINE_CHECK(mentions(e.refused("entity_delete", "{\"ids\":[999999]}"), "No entity has the id 999999"));
	ENGINE_CHECK((e.s.editor_scene().snapshot() == before));
	ENGINE_CHECK((e.s.history_names() == history));
	ENGINE_CHECK(mentions(e.refused("no_such_tool"), "No tool no_such_tool"));
	ENGINE_CHECK(mentions(e.refused("scene_entities", "{\"limit\":0}"), "at least 1"));
	ENGINE_CHECK(mentions(e.refused("editor_status", "{\"x\":1}"), "no argument \"x\""));
	ENGINE_CHECK(mentions(e.refused("entity_create", "{}"), "needs the argument \"name\""));
}

ENGINE_TEST(jsonrpc_calls_are_answered_by_id)
{
	Editor e;
	namespace rpc = remote::rpc;
	const auto answer = [&](std::string_view line) {
		auto read = rpc::read_message(e.tools.handle(line));
		ENGINE_REQUIRE(std::holds_alternative<rpc::Message>(read));
		return std::get<rpc::Message>(read);
	};
	const auto status = answer("{\"jsonrpc\":\"2.0\",\"id\":41,\"method\":\"tools/call\",\"params\":{\"name\":\"editor_status\",\"arguments\":{}}}");
	ENGINE_CHECK(status.id == Json(41));
	ENGINE_CHECK(*status.result.find("isError") == Json(false));
	ENGINE_CHECK(answer("{\"jsonrpc\":\"2.0\",\"id\":\"x\",\"method\":\"ping\"}").id == Json("x"));
	ENGINE_CHECK(answer("{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/list\"}").result == remote::tool_list());
	ENGINE_CHECK(answer("{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"other\"}").error.has_value());
	ENGINE_CHECK(answer("{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"x\"}}").error.has_value());
	ENGINE_CHECK(answer("broken").error.has_value());
	ENGINE_CHECK(e.tools.handle("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/cancelled\"}").empty());
}

// Milestone 12, fix F4: game_state of 100,000 entities made an answer over the pipe's 16 MiB, which the relay dropped
// and then waited for until its timeout. An answer that long is now an error the client gets at once.
ENGINE_TEST(an_answer_over_16_mib_is_an_error_not_silence)
{
	const auto folder = scratch("big_answer");
	std::filesystem::create_directories(folder / "Assets" / "Scripts");
	{
		std::ofstream big(folder / "Assets" / "Scripts" / "Big.lua", std::ios::binary);
		big << "-- " << std::string(17u << 20, 'x') << "\nreturn {}\n";
	}
	Editor e(folder, nullptr);
	namespace rpc = remote::rpc;
	const auto line = e.tools.handle("{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/call\",\"params\":{\"name\":\"script_read\",\"arguments\":{\"asset\":\"Scripts/Big.lua\"}}}");
	ENGINE_CHECK(line.size() < 4096);
	auto read = rpc::read_message(line);
	ENGINE_REQUIRE(std::holds_alternative<rpc::Message>(read));
	const auto &answer = std::get<rpc::Message>(read);
	ENGINE_CHECK(answer.id == Json(7));
	ENGINE_CHECK(*answer.result.find("isError") == Json(true));
	const auto text = remote::to_json(answer.result);
	ENGINE_CHECK(mentions(text, "The answer of script_read is about 18 MiB, over the 16 MiB a message may be"));
	std::filesystem::remove_all(folder);
}

// ---- The pipe and the discovery file ----

ENGINE_TEST(mcp_off_opens_no_pipe_and_writes_no_file)
{
	const auto folder = scratch("off");
	{
		McpServer server;
		ENGINE_CHECK(!server.running());
		ENGINE_CHECK(!server.connected());
		ENGINE_CHECK(std::filesystem::is_empty(folder));
		remote::PipeClient client;
		const auto none = client.connect(remote::editor_pipe_name(remote::current_process_id()), 0, 100);
		ENGINE_REQUIRE(!none);
		ENGINE_CHECK(none.error().code == ErrorCode::NotFound);
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(mcp_server_serves_one_client_and_removes_its_file)
{
	Editor e;
	const auto folder = scratch("server");
	McpServer server;
	ENGINE_REQUIRE(server.start(folder));
	server.describe(e.s.project(), e.s.scene_name());
	const auto file = server.discovery_file();
	ENGINE_REQUIRE(std::filesystem::exists(file));
	const auto endpoints = remote::find_endpoints(folder);
	ENGINE_REQUIRE(endpoints.size() == 1);
	ENGINE_CHECK_EQ(endpoints[0].pid, remote::current_process_id());
	ENGINE_CHECK_EQ(endpoints[0].scene, std::string("physics_shooter.scene"));
	ENGINE_CHECK(mentions(endpoints[0].project, "PhysicsShooter"));
	ENGINE_CHECK_EQ(endpoints[0].pipe, server.pipe_name());

	remote::PipeClient client, second;
	ENGINE_REQUIRE(client.connect(server.pipe_name(), remote::current_process_id(), 10000));
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (!server.connected() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(2));
	ENGINE_CHECK(server.connected());
	// A second client is refused while the first is attached.
	const auto refused = second.connect(server.pipe_name(), remote::current_process_id(), 200);
	ENGINE_REQUIRE(!refused);
	ENGINE_CHECK(refused.error().code == ErrorCode::Conflict);
	// A call goes in, runs when the server is pumped, and its answer comes back.
	ENGINE_REQUIRE(client.send(remote::rpc::request(Json(5), "tools/call", Json::object({{"name", "scene_entities"}, {"arguments", Json::object({{"limit", 3}})}}))));
	std::size_t handled = 0;
	while (handled == 0 && std::chrono::steady_clock::now() < until + std::chrono::seconds(10)) {
		handled = server.pump(e.tools);
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	ENGINE_CHECK_EQ(handled, std::size_t(1));
	auto line = client.receive(10000);
	ENGINE_REQUIRE(line);
	auto read = remote::rpc::read_message(line.value().text);
	ENGINE_REQUIRE(std::holds_alternative<remote::rpc::Message>(read));
	const auto &message = std::get<remote::rpc::Message>(read);
	ENGINE_CHECK(message.id == Json(5));
	auto page = remote::parse_json((*message.result.find("content"))[0].find("text")->as_string());
	ENGINE_REQUIRE(page);
	ENGINE_CHECK_EQ(page.value().find("entities")->size(), std::size_t(3));
	// Another scene: the discovery file follows.
	server.describe(e.s.project(), "horde_arena.scene");
	ENGINE_CHECK_EQ(std::string(remote::find_endpoints(folder)[0].scene), std::string("horde_arena.scene"));
	server.stop();
	ENGINE_CHECK(!std::filesystem::exists(file));
	ENGINE_CHECK(!server.running());
	std::filesystem::remove_all(folder);
}

namespace {

bool wait_for(const std::function<bool()> &done)
{
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (!done()) {
		if (std::chrono::steady_clock::now() > until) return false;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	return true;
}

std::string file_text(const std::filesystem::path &file)
{
	std::ifstream in(file, std::ios::binary);
	std::stringstream text;
	text << in.rdbuf();
	return text.str();
}

} // namespace

ENGINE_TEST(project_opened_by_a_relative_path_is_absolute_in_the_discovery_file_and_status)
{
	// `engine_editor --mcp --project ..\..\Games\Arena`: the relay, in another working directory, must still match it.
	auto relative = std::filesystem::relative(sample, std::filesystem::current_path());
	ENGINE_REQUIRE(!relative.empty());
	ENGINE_REQUIRE(relative.is_relative());
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(relative));
	ENGINE_REQUIRE(s.load(relative / "physics_shooter.scene"));
	const auto expected = std::filesystem::weakly_canonical(sample);
	const auto same = [&](const std::string &utf8) {
		const std::filesystem::path path(std::u8string(utf8.begin(), utf8.end()));
		std::error_code ignored;
		return path.is_absolute() && std::filesystem::equivalent(path, expected, ignored);
	};
	FakeHost host;
	RemoteTools tools(s, host);
	auto read = remote::parse_json(tools.call("editor_status", Json::object({})).content[0].text);
	ENGINE_REQUIRE(read);
	const auto status = read.value();
	ENGINE_CHECK(same(status.find("project")->as_string()));
	const std::string scene_file = status.find("scene_file")->as_string();
	ENGINE_CHECK(std::filesystem::path(std::u8string(scene_file.begin(), scene_file.end())).is_absolute());

	const auto folder = scratch("relative");
	{
		McpServer server;
		ENGINE_REQUIRE(server.start(folder));
		server.describe(s.project(), s.scene_name());
		const auto endpoints = remote::find_endpoints(folder);
		ENGINE_REQUIRE(endpoints.size() == 1);
		ENGINE_CHECK(same(endpoints[0].project));
		// What the relay does with --project: the editor is found by the folder however it was spelled.
		ENGINE_CHECK(remote::choose_endpoint(endpoints, sample));
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(discovery_file_rewrite_that_failed_is_tried_again)
{
	Editor e;
	const auto folder = scratch("retry");
	{
		McpServer server;
		ENGINE_REQUIRE(server.start(folder));
		server.describe(e.s.project(), "physics_shooter.scene");
		const auto file = server.discovery_file();
		ENGINE_CHECK(mentions(file_text(file), "physics_shooter.scene"));
		// A reader (or a virus scanner) holds the file without FILE_SHARE_DELETE: the rename over it fails.
		HANDLE held = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		ENGINE_REQUIRE(held != INVALID_HANDLE_VALUE);
		server.describe(e.s.project(), "horde_arena.scene");
		ENGINE_CHECK(mentions(file_text(file), "physics_shooter.scene"));
		CloseHandle(held);
		// The same description again, as the next frame gives it: written now.
		server.describe(e.s.project(), "horde_arena.scene");
		ENGINE_CHECK(mentions(file_text(file), "horde_arena.scene"));
		const auto endpoints = remote::find_endpoints(folder);
		ENGINE_REQUIRE(endpoints.size() == 1);
		ENGINE_CHECK_EQ(endpoints[0].scene, std::string("horde_arena.scene"));
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(mcp_server_drops_the_calls_of_a_client_that_left)
{
	// A relay sends a call while the editor's loop is stalled, and is killed; the next relay, whose ids also start at 1,
	// must get only answers to its own calls, and the first relay's call must not run.
	Editor e;
	const auto folder = scratch("left");
	std::atomic<int> woken{0};
	{
		McpServer server;
		ENGINE_REQUIRE(server.start(folder));
		server.set_wake([&] { ++woken; });
		remote::PipeClient first, second;
		ENGINE_REQUIRE(first.connect(server.pipe_name(), remote::current_process_id(), 10000));
		ENGINE_CHECK(wait_for([&] { return server.connected(); }));
		ENGINE_REQUIRE(first.send(remote::rpc::request(Json(1), "tools/call", Json::object({{"name", "scene_entities"}, {"arguments", Json::object({})}}))));
		ENGINE_CHECK(wait_for([&] { return woken.load() >= 2; })); // One wake for the client, one for its call.
		first.close();
		ENGINE_CHECK(wait_for([&] { return !server.connected(); }));
		ENGINE_REQUIRE(second.connect(server.pipe_name(), remote::current_process_id(), 10000));
		ENGINE_CHECK(wait_for([&] { return server.connected(); }));
		ENGINE_REQUIRE(second.send(remote::rpc::request(Json(1), "tools/call", Json::object({{"name", "editor_status"}, {"arguments", Json::object({})}}))));
		std::size_t handled = 0;
		ENGINE_CHECK(wait_for([&] {
			handled += server.pump(e.tools);
			return handled > 0;
		}));
		ENGINE_CHECK_EQ(handled, std::size_t(1));
		auto line = second.receive(10000);
		ENGINE_REQUIRE(line);
		auto read = remote::rpc::read_message(line.value().text);
		ENGINE_REQUIRE(std::holds_alternative<remote::rpc::Message>(read));
		const auto &message = std::get<remote::rpc::Message>(read);
		ENGINE_CHECK(message.id == Json(1));
		auto status = remote::parse_json((*message.result.find("content"))[0].find("text")->as_string());
		ENGINE_REQUIRE(status);
		ENGINE_CHECK(status.value().find("play_state") != nullptr); // editor_status's answer, not scene_entities'.
		ENGINE_CHECK(status.value().find("entities") == nullptr || !status.value().find("entities")->is_array());
		const auto nothing = second.receive(100);
		ENGINE_REQUIRE(!nothing);
		ENGINE_CHECK(nothing.error().code == ErrorCode::Conflict);
		server.stop();
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(mcp_control_is_off_until_turned_on)
{
	// What Edit > Allow MCP Control and --mcp drive: made, pumped and given scene changes, it opens nothing.
	Editor e;
	const auto folder = scratch("control_off");
	std::vector<std::string> notes;
	{
		McpControl control(e.s, e.host, [&](Severity, std::string text) { notes.push_back(std::move(text)); });
		control.discovery_folder = folder;
		ENGINE_CHECK(!control.on());
		for (int frame = 0; frame < 3; ++frame) control.pump();
		ENGINE_REQUIRE(e.s.load(sample / "horde_arena.scene"));
		control.pump();
		control.set(false);
		ENGINE_CHECK(!control.on());
		ENGINE_CHECK(control.server() == nullptr);
		ENGINE_CHECK(std::filesystem::is_empty(folder));
		ENGINE_CHECK(notes.empty());
		remote::PipeClient client;
		const auto none = client.connect(remote::editor_pipe_name(remote::current_process_id()), 0, 100);
		ENGINE_REQUIRE(!none);
		ENGINE_CHECK(none.error().code == ErrorCode::NotFound);
		// Turned on, the pipe and the file appear; off again, both go.
		control.set(true);
		ENGINE_REQUIRE(control.on());
		ENGINE_CHECK(std::filesystem::exists(control.server()->discovery_file()));
		ENGINE_REQUIRE(client.connect(remote::editor_pipe_name(remote::current_process_id()), remote::current_process_id(), 10000));
		client.close();
		control.set(false);
		ENGINE_CHECK(!control.on());
		ENGINE_CHECK(std::filesystem::is_empty(folder));
		const auto gone = client.connect(remote::editor_pipe_name(remote::current_process_id()), 0, 100);
		ENGINE_REQUIRE(!gone);
		ENGINE_CHECK(gone.error().code == ErrorCode::NotFound);
	}
	// The command is there to turn it on, and no shortcut turns it on by accident.
	const auto table = default_command_table();
	const auto allow = std::ranges::find_if(table, [](const auto &command) { return command.id == std::string_view("Edit.AllowMcp"); });
	ENGINE_REQUIRE(allow != table.end());
	ENGINE_CHECK(allow->default_chords.empty());
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(mcp_control_logs_a_client_coming_going_and_cut_off)
{
	Editor e;
	const auto folder = scratch("control_notes");
	std::vector<std::string> notes;
	const auto count_of = [&](std::string_view part) {
		return std::ranges::count_if(notes, [&](const std::string &note) { return mentions(note, part); });
	};
	{
		McpControl control(e.s, e.host, [&](Severity, std::string text) { notes.push_back(std::move(text)); });
		control.discovery_folder = folder;
		control.set(true);
		ENGINE_REQUIRE(control.on());
		ENGINE_CHECK_EQ(count_of("MCP control is on"), std::ptrdiff_t(1));
		remote::PipeClient client;
		ENGINE_REQUIRE(client.connect(control.server()->pipe_name(), remote::current_process_id(), 10000));
		ENGINE_CHECK(wait_for([&] {
			control.pump();
			return control.connected();
		}));
		control.pump();
		ENGINE_CHECK_EQ(count_of("An MCP client connected"), std::ptrdiff_t(1));
		// Turned off while the client is attached: the log says it was cut off.
		control.set(false);
		ENGINE_CHECK_EQ(count_of("was disconnected: MCP control is off"), std::ptrdiff_t(1));
		ENGINE_CHECK_EQ(count_of("MCP control is off: the pipe is closed"), std::ptrdiff_t(1));
		const auto closed = client.receive(10000);
		ENGINE_REQUIRE(!closed);
		ENGINE_CHECK(closed.error().code == ErrorCode::InvalidState);
		// On again with no client: no disconnect is made up.
		control.set(true);
		for (int frame = 0; frame < 5; ++frame) control.pump();
		ENGINE_CHECK_EQ(count_of("The MCP client disconnected"), std::ptrdiff_t(0));
		ENGINE_CHECK_EQ(count_of("An MCP client connected"), std::ptrdiff_t(1));
		// A client that comes and goes on its own is logged both ways.
		remote::PipeClient again;
		ENGINE_REQUIRE(again.connect(control.server()->pipe_name(), remote::current_process_id(), 10000));
		ENGINE_CHECK(wait_for([&] {
			control.pump();
			return count_of("An MCP client connected") == 2;
		}));
		again.close();
		ENGINE_CHECK(wait_for([&] {
			control.pump();
			return count_of("The MCP client disconnected") == 1;
		}));
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(an_elevated_editor_says_so_in_its_discovery_file_and_warns)
{
	// The flag is set here, as tests set it: no elevated process is started (that would raise a UAC prompt).
	Editor e;
	const auto folder = scratch("control_elevated");
	for (const bool elevated : {true, false}) {
		e.s.elevated = elevated;
		std::vector<std::pair<Severity, std::string>> notes;
		McpControl control(e.s, e.host, [&](Severity severity, std::string text) { notes.emplace_back(severity, std::move(text)); });
		control.discovery_folder = folder;
		control.set(true);
		ENGINE_REQUIRE(control.on());
		const auto endpoints = remote::find_endpoints(folder);
		ENGINE_REQUIRE(endpoints.size() == 1);
		ENGINE_CHECK_EQ(endpoints[0].elevated, elevated);
		ENGINE_CHECK(mentions(file_text(control.server()->discovery_file()), elevated ? "\"elevated\":true" : "\"elevated\":false"));
		// The scene changing rewrites the file; the field stays.
		ENGINE_REQUIRE(e.s.load(sample / "horde_arena.scene"));
		control.pump();
		const auto rewritten = remote::find_endpoints(folder);
		ENGINE_REQUIRE(rewritten.size() == 1);
		ENGINE_CHECK_EQ(rewritten[0].scene, std::string("horde_arena.scene"));
		ENGINE_CHECK_EQ(rewritten[0].elevated, elevated);
		const auto warnings = std::ranges::count_if(notes, [](const auto &note) {
			return note.first == Severity::Warning && mentions(note.second, "runs as administrator") && mentions(note.second, "Claude Code");
		});
		ENGINE_CHECK_EQ(warnings, std::ptrdiff_t(elevated ? 1 : 0));
		// The pipe is not opened wider: this (same) user still connects as before.
		remote::PipeClient client;
		ENGINE_REQUIRE(client.connect(control.server()->pipe_name(), remote::current_process_id(), 10000));
		client.close();
		control.set(false);
		ENGINE_CHECK(std::filesystem::is_empty(folder));
		ENGINE_REQUIRE(e.s.load(sample / "physics_shooter.scene"));
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(relay_reaches_the_editor_end_to_end)
{
	// engine_mcp.exe as Claude Code starts it, finding this "editor" through the discovery folder; the editor's end is
	// pumped on this thread as the editor's loop would between frames.
	Editor e;
	const auto folder = scratch("end_to_end");
	McpServer server;
	ENGINE_REQUIRE(server.start(folder));
	server.describe(e.s.project(), e.s.scene_name());
	std::string input;
	for (const auto *line : {"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"t\",\"version\":\"1\"}}}",
			 "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}",
			 "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"editor_status\",\"arguments\":{}}}",
			 "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"entity_get\",\"arguments\":{\"id\":999999}}}",
			 "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"redo\",\"arguments\":{}}}"})
		input += std::string(line) + "\n";
	const auto project = e.s.project().wstring();
	const auto run = engine::test::run_child(relay.wstring(), {L"--discovery-dir", folder.wstring(), L"--project", project}, input, [&] { server.pump(e.tools); });
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK(!run.timed_out);
	ENGINE_CHECK_EQ(run.exit_code, DWORD(0));
	std::vector<remote::rpc::Message> answers;
	for (const auto &line : engine::test::lines_of(run.out)) {
		auto read = remote::rpc::read_message(line);
		ENGINE_REQUIRE(std::holds_alternative<remote::rpc::Message>(read));
		answers.push_back(std::get<remote::rpc::Message>(read));
	}
	ENGINE_REQUIRE(answers.size() == 4);
	ENGINE_CHECK(answers[1].id == Json(2));
	ENGINE_CHECK(*answers[1].result.find("isError") == Json(false));
	auto status = remote::parse_json((*answers[1].result.find("content"))[0].find("text")->as_string());
	ENGINE_REQUIRE(status);
	ENGINE_CHECK_EQ(status.value().find("scene")->as_string(), std::string("physics_shooter.scene"));
	ENGINE_CHECK(*answers[2].result.find("isError") == Json(true));
	ENGINE_CHECK(*answers[3].result.find("isError") == Json(true));
	ENGINE_CHECK(mentions(run.err, "connected to the editor"));
	// The client went away when the relay ended: the editor sees it leave.
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (server.connected() && std::chrono::steady_clock::now() < until) {
		server.pump(e.tools);
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	ENGINE_CHECK(!server.connected());
	server.stop();
	std::filesystem::remove_all(folder);
}

// ---- Slice 3: the tools that change things ----

namespace {

std::string args(const Json &value) { return remote::to_json(value); }

std::string latest_step(const EditorSession &s)
{
	const auto names = s.history_names();
	return s.history_position() ? names[s.history_position() - 1] : std::string();
}

std::string text_of(const remote::ToolResult &result)
{
	for (const auto &c : result.content)
		if (c.kind == remote::ToolContent::Kind::Text) return c.text;
	return {};
}

bool logged(const FakeHost &host, std::string_view part)
{
	return std::ranges::any_of(host.lines.entries(), [&](const LogEntry &entry) { return mentions(entry.text, part); });
}

// A call that must add exactly one undo step, named `label`, which undoes to the scene before and redoes to the scene
// after; it is left applied.
Json one_step(Editor &e, std::string_view tool, const Json &arguments, const std::string &label)
{
	// Entities only: ids are never used again, so the scene's next id stays where a create took it.
	const auto before = e.s.editor_scene().snapshot().entities;
	const auto position = e.s.history_position();
	auto result = e.call(tool, args(arguments));
	ENGINE_CHECK_EQ(e.s.history_position(), position + 1);
	const auto name = latest_step(e.s);
	ENGINE_CHECK_EQ(name, label);
	const Json *step = result.find("undo_step");
	ENGINE_REQUIRE(step != nullptr);
	ENGINE_CHECK_EQ(step->as_string(), label);
	ENGINE_CHECK(logged(e.host, label));
	const auto after = e.s.editor_scene().snapshot().entities;
	ENGINE_CHECK(!(after == before));
	ENGINE_REQUIRE(e.s.undo());
	ENGINE_CHECK((e.s.editor_scene().snapshot().entities == before));
	ENGINE_REQUIRE(e.s.redo());
	ENGINE_CHECK((e.s.editor_scene().snapshot().entities == after));
	return result;
}

std::string read_file(const std::filesystem::path &file)
{
	std::ifstream in(file, std::ios::binary);
	std::ostringstream text;
	text << in.rdbuf();
	return text.str();
}

} // namespace

ENGINE_TEST(each_change_is_one_named_undo_step_and_undoing_them_all_restores_the_scene)
{
	Editor e;
	const auto start = e.s.editor_scene().snapshot().entities;
	const auto start_position = e.s.history_position();

	// Created with a light given as the Inspector's text, at a position, as a sphere.
	const auto created = one_step(e, "entity_create",
		Json::object({{"name", "MCP Lamp"}, {"position", Json::array({1.0, 2.0, 3.0})}, {"mesh", "sphere"},
			{"components", Json::array({"COMPONENT Light\ntype choice 1\nintensity number 1234\n"})}}),
		"MCP: Create MCP Lamp");
	const auto lamp = EntityId(count(*created.find("id")));
	{
		const auto record = e.s.scene().inspect(lamp);
		ENGINE_REQUIRE(record.has_value());
		ENGINE_CHECK(record->components.mesh && record->components.mesh->mesh == BuiltinMesh::Sphere);
		ENGINE_REQUIRE(record->components.light.has_value());
		ENGINE_CHECK_NEAR(record->components.light->intensity, 1234.0, 1e-9);
		ENGINE_CHECK_NEAR(record->transform.position.z, 3.0, 1e-9);
	}
	// Renamed, moved, turned and a component changed: one step.
	one_step(e, "entity_set",
		Json::object({{"id", std::uint64_t(lamp)}, {"name", "MCP Lamp 2"}, {"position", Json::array({4.0, 5.0, 6.0})}, {"rotation", Json::array({0.0, 90.0, 0.0})},
			{"component", "COMPONENT Light\nrange number 7.5\n"}}),
		"MCP: Edit MCP Lamp");
	{
		const auto record = e.s.scene().inspect(lamp);
		ENGINE_CHECK_EQ(record->name, std::string("MCP Lamp 2"));
		ENGINE_CHECK_NEAR(record->components.light->range, 7.5, 1e-9);
		ENGINE_CHECK_NEAR(record->components.light->intensity, 1234.0, 1e-9); // Only the properties named change.
		ENGINE_CHECK_NEAR(record->transform.rotation.y, std::sqrt(0.5), 1e-9);
	}
	// A component removed.
	one_step(e, "entity_set", Json::object({{"id", std::uint64_t(lamp)}, {"remove", "light"}}), "MCP: Edit MCP Lamp 2");
	ENGINE_CHECK(!e.s.scene().inspect(lamp)->components.light.has_value());
	// Under another entity, keeping its place in the world; then to the root again.
	EntityId other = 0;
	for (const auto &entity : e.s.scene().snapshot().entities)
		if (entity.parent == 0 && entity.id != lamp && entity.components.mesh) { other = entity.id; break; }
	ENGINE_REQUIRE(other != 0);
	const std::string other_name = e.s.scene().inspect(other)->name;
	one_step(e, "entity_reparent", Json::object({{"id", std::uint64_t(lamp)}, {"parent", std::uint64_t(other)}}), "MCP: Move MCP Lamp 2 under " + other_name);
	const auto parent = e.s.scene().inspect(lamp)->parent;
	ENGINE_CHECK_EQ(parent, other);
	// A material given to it.
	const auto materials = e.call("assets_list", "{\"type\":\"material\"}");
	ENGINE_REQUIRE(materials.find("assets")->size() >= 1);
	const auto material = (*materials.find("assets"))[0].find("path")->as_string();
	one_step(e, "asset_assign", Json::object({{"entity", std::uint64_t(lamp)}, {"asset", material}}),
		"MCP: Assign " + std::filesystem::path(material).filename().string() + " to MCP Lamp 2");
	ENGINE_CHECK(e.s.scene().inspect(lamp)->components.mesh->material.id != 0);
	// Two deleted at once, one step; one of them with its children.
	EntityId third = 0;
	for (const auto &entity : e.s.scene().snapshot().entities)
		if (entity.parent == 0 && entity.id != other && entity.id != lamp) { third = entity.id; break; }
	ENGINE_REQUIRE(third != 0);
	one_step(e, "entity_delete", Json::object({{"ids", Json::array({std::uint64_t(other), std::uint64_t(third), std::uint64_t(lamp)})}}), "MCP: Delete 2 Entities");
	ENGINE_CHECK(!e.s.scene().inspect(lamp).has_value());

	// Undo through the undo tool until every MCP step is undone: the scene is as it started.
	while (e.s.history_position() > start_position) {
		const auto undone = e.call("undo");
		ENGINE_CHECK(undone.find("undone")->as_string().starts_with("MCP: "));
	}
	ENGINE_CHECK((e.s.editor_scene().snapshot().entities == start));
	ENGINE_CHECK(logged(e.host, "MCP: Undo MCP: Create MCP Lamp"));
	// And redone through redo, to where it ended.
	const auto redone = e.call("redo");
	ENGINE_CHECK_EQ(redone.find("redone")->as_string(), std::string("MCP: Create MCP Lamp"));
	ENGINE_CHECK(e.s.scene().inspect(lamp).has_value());
	ENGINE_REQUIRE(e.s.undo());
	ENGINE_CHECK((e.s.editor_scene().snapshot().entities == start));
}

ENGINE_TEST(component_text_from_entity_get_reads_back_unchanged_and_bad_text_is_refused)
{
	Editor e;
	const auto start = e.s.editor_scene().snapshot();
	const auto position = e.s.history_position();
	// Every component of every entity with a script or behaviors, given back as entity_get wrote it, changes nothing.
	int given = 0;
	for (const auto &entity : start.entities) {
		if (!entity.components.script && entity.components.behaviors.empty() && entity.components.colliders.empty()) continue;
		const auto got = e.call("entity_get", "{\"id\":" + std::to_string(entity.id) + "}");
		std::size_t collider = 0, behavior = 0;
		for (const auto &c : got.find("components")->items()) {
			const auto kind = c.find("component")->as_string();
			const std::size_t index = kind == "collider" ? collider++ : kind == "behavior" ? behavior++ : 0;
			const auto result = e.call("entity_set", args(Json::object({{"id", std::uint64_t(entity.id)}, {"component", c.find("text")->as_string()}, {"index", std::uint64_t(index)}})));
			ENGINE_CHECK(result.find("note") != nullptr);
			++given;
		}
		if (given > 60) break;
	}
	ENGINE_CHECK(given > 10);
	ENGINE_CHECK((e.s.editor_scene().snapshot() == start));
	ENGINE_CHECK_EQ(e.s.history_position(), position);
	// A behavior's value changed through the same text: a key the game's rules read for that type.
	for (const auto &entity : start.entities) {
		if (entity.components.behaviors.empty()) continue;
		const auto &behavior = entity.components.behaviors.front();
		const auto known = std::ranges::find(gameplay::behavior_templates(), behavior.type, &BehaviorComponent::type);
		if (known == gameplay::behavior_templates().end() || known->values.empty()) continue;
		const std::string key = known->values.front().first;
		e.call("entity_set", args(Json::object({{"id", std::uint64_t(entity.id)}, {"component", "BEHAVIOR " + behavior.type + "\n" + key + " 2.5\n"}})));
		const auto record = e.s.scene().inspect(entity.id);
		ENGINE_REQUIRE(record.has_value());
		const auto values = record->components.behaviors.front().values;
		ENGINE_CHECK(std::ranges::any_of(values, [&](const auto &v) { return v.first == key && v.second == 2.5; }));
		// A key it does not read is refused, not stored: an agent's typo must not pass for a change.
		ENGINE_CHECK(mentions(e.refused("entity_set", args(Json::object({{"id", std::uint64_t(entity.id)}, {"component", "BEHAVIOR " + behavior.type + "\n" + key + "x 9\n"}}))),
			"has no key \"" + key + "x\""));
		break;
	}
	ENGINE_CHECK_EQ(e.s.history_position(), position + 1);
	// A script property the script declares is set; one it does not declare is refused.
	for (const auto &entity : start.entities) {
		if (!entity.components.script || entity.components.script->script.empty()) continue;
		const auto info = e.s.script_info(assets::AssetId{entity.components.script->script.id});
		if (!info) continue;
		const auto number = std::ranges::find_if(info.value().properties, [](const auto &p) { return std::holds_alternative<double>(p.default_value); });
		if (number == info.value().properties.end()) continue;
		const auto got = e.call("entity_get", "{\"id\":" + std::to_string(entity.id) + "}");
		std::string header;
		for (const auto &c : got.find("components")->items())
			if (c.find("component")->as_string() == "script") header = c.find("text")->as_string().substr(0, c.find("text")->as_string().find('\n') + 1);
		ENGINE_REQUIRE(!header.empty());
		const double wanted = std::get<double>(number->default_value) + 1.25;
		e.call("entity_set", args(Json::object({{"id", std::uint64_t(entity.id)}, {"component", header + number->name + " n " + remote::json_number(wanted) + "\n"}})));
		const auto record = e.s.scene().inspect(entity.id);
		const auto *stored = record->components.script->find(number->name);
		ENGINE_REQUIRE(stored != nullptr);
		ENGINE_CHECK((stored->value == ScriptValue(wanted)));
		ENGINE_CHECK(mentions(e.refused("entity_set", args(Json::object({{"id", std::uint64_t(entity.id)}, {"component", header + number->name + "x n 9\n"}}))), "declares no property"));
		ENGINE_CHECK(mentions(e.refused("entity_set", args(Json::object({{"id", std::uint64_t(entity.id)}, {"component", header + number->name + " b 1\n"}}))), "is a number"));
		ENGINE_CHECK(record->components.script->find(number->name + "x") == nullptr);
		break;
	}
	ENGINE_CHECK_EQ(e.s.history_position(), position + 2);
	// Each refused with what is wrong, and nothing changes.
	const auto id = std::to_string(start.entities.front().id);
	const auto before = e.s.editor_scene().snapshot();
	ENGINE_CHECK(mentions(e.refused("entity_set", "{\"id\":" + id + ",\"component\":\"COMPONENT Light\\nbrightness number 3\\n\"}"), "Light has no property \"brightness\""));
	ENGINE_CHECK(mentions(e.refused("entity_set", "{\"id\":" + id + ",\"component\":\"COMPONENT Light\\nintensity vector 1 2 3\\n\"}"), "takes a value like \"number"));
	ENGINE_CHECK(mentions(e.refused("entity_set", "{\"id\":" + id + ",\"component\":\"COMPONENT Wheel\\nsize number 3\\n\"}"), "No component is called \"Wheel\""));
	ENGINE_CHECK(mentions(e.refused("entity_set", "{\"id\":" + id + ",\"component\":\"intensity number 3\\n\"}"), "comes before any"));
	ENGINE_CHECK(mentions(e.refused("entity_set", "{\"id\":" + id + ",\"component\":\"COMPONENT Collider\\nradius number 1\\n\",\"index\":40}"), "past the end"));
	ENGINE_CHECK(mentions(e.refused("entity_set", "{\"id\":" + id + ",\"component\":\"BEHAVIOR playr\\nhealth 5\\n\"}"), "No behavior is called \"playr\""));
	ENGINE_CHECK(mentions(e.refused("entity_set", "{\"id\":" + id + ",\"component\":\"BEHAVIOR pickup\\nvalue 25\\n\"}"), "has no key \"value\"; it takes ammo, time"));
	ENGINE_CHECK((e.s.editor_scene().snapshot() == before));
	ENGINE_CHECK_EQ(e.s.history_position(), position + 2);
}

ENGINE_TEST(files_are_written_inside_the_project_with_confirm_to_overwrite)
{
	const auto folder = scratch("files");
	{
		Editor e(folder, nullptr);
		const auto position = e.s.history_position();
		// A new scene saved, then saved again without confirm (its own file).
		e.call("entity_create", "{\"name\":\"Floor\",\"mesh\":\"plane\"}");
		const auto saved = e.call("scene_save", "{\"scene\":\"Scenes/level.scene\"}");
		ENGINE_CHECK_EQ(saved.find("scene")->as_string(), std::string("Scenes/level.scene"));
		ENGINE_CHECK(std::filesystem::is_regular_file(folder / "Scenes" / "level.scene"));
		ENGINE_CHECK(!e.s.dirty());
		ENGINE_REQUIRE(!e.host.documents.empty());
		ENGINE_CHECK(logged(e.host, "MCP: Saved Scenes/level.scene"));
		e.call("scene_save");
		// Another file is not overwritten without confirm.
		{ std::ofstream other(folder / "other.scene", std::ios::binary); other << "not a scene"; }
		ENGINE_CHECK(mentions(e.refused("scene_save", "{\"scene\":\"other.scene\"}"), "confirm: true"));
		ENGINE_CHECK_EQ(read_file(folder / "other.scene"), std::string("not a scene"));
		// Opening over unsaved changes needs confirm; with it, opening is one undo step.
		e.call("scene_save", "{\"scene\":\"empty.scene\"}");
		e.call("entity_create", "{\"name\":\"Unsaved\"}");
		ENGINE_CHECK(e.s.dirty());
		ENGINE_CHECK(mentions(e.refused("scene_open", "{\"scene\":\"Scenes/level.scene\"}"), "unsaved changes"));
		one_step(e, "scene_open", Json::object({{"scene", "Scenes/level.scene"}, {"confirm", true}}), "MCP: Open Scenes/level.scene");
		ENGINE_CHECK(e.s.scene_name().ends_with("level.scene"));
		ENGINE_CHECK(e.s.history_position() > position);

		// A material made, then changed: the change is one undo step that puts the file back.
		const auto made = e.call("material_create", "{\"name\":\"Glass\",\"text\":\"roughness 0.1\\nmetallic 0.5\\n\"}");
		const auto path = made.find("path")->as_string();
		ENGINE_CHECK_EQ(path, std::string("materials/Glass.material"));
		const auto file = folder / "Assets" / "materials" / "Glass.material";
		ENGINE_CHECK(mentions(read_file(file), "roughness 0.1"));
		const auto before = read_file(file);
		const auto steps = e.s.history_position();
		e.call("material_set", "{\"asset\":\"materials/Glass.material\",\"text\":\"roughness 0.75\"}");
		ENGINE_CHECK_EQ(e.s.history_position(), steps + 1);
		const auto name = latest_step(e.s);
		ENGINE_CHECK_EQ(name, std::string("MCP: Edit Material Glass"));
		ENGINE_CHECK(mentions(read_file(file), "roughness 0.75"));
		ENGINE_CHECK(mentions(read_file(file), "metallic 0.5")); // Only what was named changes.
		ENGINE_REQUIRE(e.call("undo").find("undone"));
		ENGINE_CHECK_EQ(read_file(file), before);
		ENGINE_CHECK(mentions(e.refused("material_set", "{\"asset\":\"materials/Glass.material\",\"text\":\"shininess 3\"}"), "shininess"));

		// A script: checked without saving, created new, and overwritten only with confirm.
		const std::string good = "local Lamp = {\n  properties = {\n    brightness = 3,\n  },\n}\n\nfunction Lamp:tick(dt)\nend\n\nreturn Lamp\n";
		const std::string broken = "local Lamp = {\n  properties = {\n    brightness = = 3,\n  },\n}\nreturn Lamp\n";
		const auto written = e.call("script_write", args(Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", good}})));
		ENGINE_CHECK(*written.find("created") == Json(true));
		const auto script = folder / "Assets" / "Scripts" / "Lamp.lua";
		ENGINE_CHECK_EQ(read_file(script), good);
		const auto checked = e.call("script_check", args(Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", broken}})));
		ENGINE_CHECK(*checked.find("ok") == Json(false));
		ENGINE_CHECK(count(*checked.find("line")) == 3);
		ENGINE_CHECK_EQ(read_file(script), good); // Checking saves nothing.
		const auto fine = e.call("script_check", args(Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", good}})));
		ENGINE_CHECK(*fine.find("ok") == Json(true));
		ENGINE_CHECK_EQ((*fine.find("properties"))[0].find("name")->as_string(), std::string("brightness"));
		const std::string better = good + "-- brighter\n";
		ENGINE_CHECK(mentions(e.refused("script_write", args(Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", better}}))), "confirm: true"));
		// A script that does not compile is not saved, even with confirm.
		const auto refused = e.tools.call("script_write", Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", broken}, {"confirm", true}}));
		ENGINE_CHECK(refused.is_error);
		ENGINE_CHECK_EQ(read_file(script), good);
		const auto overwritten = e.call("script_write", args(Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", better}, {"confirm", true}})));
		ENGINE_CHECK_EQ(overwritten.find("previous_text")->as_string(), good);
		ENGINE_CHECK_EQ(read_file(script), better);
		ENGINE_CHECK(logged(e.host, "MCP: Saved the script Scripts/Lamp.lua"));
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(paths_outside_the_project_are_refused)
{
	const auto root = scratch("outside");
	const auto folder = root / "Game";
	{
		Editor e(folder, nullptr);
		e.call("entity_create", "{\"name\":\"Thing\"}");
		e.call("scene_save", "{\"scene\":\"main.scene\"}");
		{ std::ofstream other(root / "secret.scene", std::ios::binary); other << "ENGINE_SCENE 8 1 0\nCOMPONENTS 0\n"; }
		const auto outside = (root / "secret.scene").generic_string();
		const auto elsewhere = (root / "elsewhere.scene").generic_string();
		for (const auto &tool_args : {std::pair<std::string, std::string>{"scene_open", "{\"scene\":\"../secret.scene\",\"confirm\":true}"},
				 {"scene_open", args(Json::object({{"scene", outside}, {"confirm", true}}))},
				 {"scene_save", "{\"scene\":\"../elsewhere.scene\",\"confirm\":true}"},
				 {"scene_save", args(Json::object({{"scene", elsewhere}, {"confirm", true}}))},
				 {"scene_save", "{\"scene\":\"Scenes/../../elsewhere.scene\",\"confirm\":true}"}})
			ENGINE_CHECK(mentions(e.refused(tool_args.first, tool_args.second), "outside the project"));
		ENGINE_CHECK(!std::filesystem::exists(root / "elsewhere.scene"));
		ENGINE_CHECK(mentions(e.refused("material_create", "{\"name\":\"../evil\"}"), "without folders"));
		ENGINE_CHECK(mentions(e.refused("material_create", "{\"name\":\"a/b\"}"), "without folders"));
		ENGINE_CHECK(mentions(e.refused("script_write", "{\"asset\":\"../../evil.lua\",\"text\":\"return {}\"}"), "Scripts/<name>.lua"));
		ENGINE_CHECK(mentions(e.refused("script_write", "{\"asset\":\"Scripts/../../evil.lua\",\"text\":\"return {}\"}"), "Scripts/<name>.lua"));
		ENGINE_CHECK(mentions(e.refused("script_read", "{\"asset\":\"../../Game.project\"}"), "No asset"));
		ENGINE_CHECK(!std::filesystem::exists(root / "evil.lua"));
		ENGINE_CHECK(!std::filesystem::exists(root / "evil.material"));
		ENGINE_CHECK(!std::filesystem::exists(folder / "evil.lua"));
	}
	std::filesystem::remove_all(root);
}

ENGINE_TEST(command_run_refuses_quitting_files_layout_keymap_and_typing)
{
	Editor e;
	CommandRegistry registry;
	for (const auto &info : default_command_table()) ENGINE_REQUIRE(registry.add(info));
	bool quit = false;
	for (const auto &command : registry.commands()) ENGINE_REQUIRE(registry.bind(command.info.id, [&] { quit = quit || command.info.id == "File.Quit"; }));
	ENGINE_REQUIRE(registry.bind("Create.Cube", [&] { (void)e.s.create("Cube"); }));
	e.host.commands = &registry;
	const auto history = e.s.history_names();
	for (const char *id : {"File.Quit", "File.OpenScene", "File.SaveAs", "File.NewScene", "File.OpenSample", "File.PackageProject", "Window.SaveLayout",
			 "Window.ResetLayout", "Window.KeyboardShortcuts", "Edit.AllowMcp", "Edit.Rename", "Edit.Copy", "Edit.Paste", "Edit.ProjectSettings",
			 "Play.Play", "Camera.FlyForward", "Palette.Commands", "Console.Toggle", "Script.OpenExternal", "Assets.FixUpRedirectors",
			 // These take the keyboard into a field or panel, or change the user's own settings.
			 "Outliner.NewFolder", "Assets.ToggleDrawer", "Assets.EditAsset", "Asset.Edit", "Asset.ToggleFavorite"})
		ENGINE_CHECK(mentions(e.refused("command_run", args(Json::object({{"id", id}}))), "does not run"));
	ENGINE_CHECK(!quit);
	ENGINE_CHECK((e.s.history_names() == history));
	ENGINE_CHECK(mentions(e.refused("command_run", "{\"id\":\"No.Such\"}"), "No command No.Such"));
	// commands_list says which command_run takes.
	const auto list = e.call("commands_list", "{\"filter\":\"File.Quit\"}");
	ENGINE_REQUIRE(list.find("commands")->size() >= 1);
	ENGINE_CHECK((*list.find("commands"))[0].find("command_run")->as_string().starts_with("refused"));
	// One that is allowed runs as one step named after it.
	one_step(e, "command_run", Json::object({{"id", "Create.Cube"}}), "MCP: Cube");
}

// Milestone 14, slice T1: the project's script tests over MCP, in games of their own.
ENGINE_TEST(tests_run_leaves_the_scene_its_history_and_play_alone)
{
	Editor e;
	const auto floor = e.find("Floor");
	e.call("entity_set", args(Json::object({{"id", std::uint64_t(floor)}, {"name", "Ground"}})));
	const auto scene_now = [&] {
		std::ostringstream out;
		ENGINE_REQUIRE(static_cast<bool>(write_scene(out, e.s.scene().snapshot())));
		return out.str();
	};
	const auto scene = scene_now();
	const auto history = e.s.history_names();
	const auto all = e.call("tests_run");
	ENGINE_CHECK(count(*all.find("passed")) == 4 && count(*all.find("failed")) == 0 && count(*all.find("errors")) == 0 && count(*all.find("of")) == 4);
	ENGINE_CHECK(!all.find("next_cursor"));
	// The renamed floor is not saved, and the answer says that the tests did not see it.
	ENGINE_REQUIRE(all.find("unsaved") && all.find("unsaved")->size() == 1);
	ENGINE_CHECK(mentions((*all.find("unsaved"))[0].as_string(), "the open scene"));
	ENGINE_CHECK(mentions(all.find("unsaved_note")->as_string(), "as saved"));
	ENGINE_CHECK(scene_now() == scene && e.s.history_names() == history && e.s.dirty() && !e.s.play_session());
	ENGINE_CHECK(mentions(e.host.lines.entries().back().text, "MCP: Ran 4 tests: 4 passed"));
	// In Play: the user's run stands where it stood.
	ENGINE_REQUIRE(e.s.play());
	for (int i = 0; i < 20; ++i) e.s.update(EditorSession::fixed_step);
	const auto ticks = e.s.runtime_ticks();
	const auto state = remote::to_json(e.call("game_state"));
	ENGINE_CHECK(count(*e.call("tests_run", "{\"only\":[\"E out of reach does nothing\"]}").find("passed")) == 1);
	ENGINE_CHECK(e.s.play_session() && e.s.runtime_ticks() == ticks);
	ENGINE_CHECK_EQ(remote::to_json(e.call("game_state")), state);
	e.s.stop();
	ENGINE_CHECK(scene_now() == scene && e.s.history_names() == history);
	// A name that is none, with the nearest; and it waits for a busy user, as it holds the editor still.
	ENGINE_CHECK(mentions(e.refused("tests_run", "{\"only\":[\"Tests/script.test\"]}"), "did you mean \"Tests/scripts.test\"?"));
	e.host.is_busy = true;
	ENGINE_CHECK(mentions(e.refused("tests_run"), "busy"));
}

ENGINE_TEST(tests_run_says_what_failed_and_goes_on_where_it_stopped)
{
	const auto folder = scratch("tests_run");
	{
		Editor e(folder, nullptr);
		const auto none = e.call("tests_run");
		ENGINE_CHECK(count(*none.find("of")) == 0 && mentions(none.find("note")->as_string(), "has no tests"));
		const auto write = [&](const char *file, const char *text) {
			std::filesystem::create_directories((folder / file).parent_path());
			std::ofstream(folder / file, std::ios::binary | std::ios::trunc) << text;
		};
		write("Game.project", "ENGINE_PROJECT 1\nname \"Small\"\nstart_scene \"main.scene\"\n");
		write("main.scene", "ENGINE_SCENE 8 2 1\nENTITY 1 0 \"Box\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 0\n");
		write("Tests/box.test", "test \"one\"\ntick 1: expect \"Box\" exists\ntest \"two\"\ntick 3: expect \"Box\" x is 1\ntest \"three\"\ntick 1: expect \"Bix\" exists\n");
		e.host.script_with_changes = "Scripts/Lamp.lua";
		const auto all = e.call("tests_run");
		ENGINE_CHECK(count(*all.find("passed")) == 1 && count(*all.find("failed")) == 1 && count(*all.find("errors")) == 1);
		const Json &two = (*(*all.find("tests"))[1].find("problems"))[0], &three = (*(*all.find("tests"))[2].find("problems"))[0];
		ENGINE_CHECK_EQ(remote::to_json(two), std::string("{\"kind\":\"check\",\"line\":4,\"tick\":3,\"expected\":\"\\\"Box\\\" x is 1\",\"actual\":\"it was 0\"}"));
		ENGINE_CHECK(three.find("kind")->as_string() == "mistake" && count(*three.find("line")) == 6);
		ENGINE_CHECK(mentions((*all.find("unsaved"))[0].as_string(), "Scripts/Lamp.lua, in the user's Script Editor"));
		// With no time left after the first, one test a call.
		e.tools.tests_time = std::chrono::milliseconds(0);
		const auto first = e.call("tests_run");
		ENGINE_CHECK(first.find("tests")->size() == 1 && count(*first.find("next_cursor")) == 1);
		const auto second = e.call("tests_run", "{\"cursor\":1}");
		ENGINE_CHECK((*second.find("tests"))[0].find("name")->as_string() == "two" && count(*second.find("next_cursor")) == 2);
		const auto last = e.call("tests_run", "{\"cursor\":2}");
		ENGINE_CHECK(last.find("tests")->size() == 1 && !last.find("next_cursor"));
		ENGINE_CHECK(mentions(e.refused("tests_run", "{\"cursor\":3}"), "no test at cursor 3"));
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(a_change_waits_while_the_user_drags_then_reports_busy)
{
	Editor e;
	e.host.busy_when = [&] { return e.s.dragging(); };
	auto now = RemoteTools::Clock::time_point{} + std::chrono::hours(1);
	e.tools.clock = [&] { return now; };
	const auto cube = e.find("Floor") ? e.find("Floor") : e.s.scene().snapshot().entities.front().id;
	e.s.select(cube);
	// The user starts dragging the gizmo.
	ENGINE_REQUIRE(e.s.begin_drag("Move"));
	ENGINE_REQUIRE(e.s.dragging());
	const auto history = e.s.history_names();
	const std::string create = "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/call\",\"params\":{\"name\":\"entity_create\",\"arguments\":{\"name\":\"Late\"}}}";
	const std::string status = "{\"jsonrpc\":\"2.0\",\"id\":8,\"method\":\"tools/call\",\"params\":{\"name\":\"editor_status\",\"arguments\":{}}}";
	const auto arrived = now;
	// A read is answered at once, saying the user is busy.
	const auto read = e.tools.handle_when_free(status, arrived);
	ENGINE_REQUIRE(read.has_value());
	ENGINE_CHECK(mentions(*read, "\\\"busy\\\":true"));
	// The change waits...
	ENGINE_CHECK(!e.tools.handle_when_free(create, arrived).has_value());
	now += std::chrono::milliseconds(1900);
	ENGINE_CHECK(!e.tools.handle_when_free(create, arrived).has_value());
	// ...and after two seconds is answered busy, having changed nothing.
	now += std::chrono::milliseconds(200);
	const auto busy = e.tools.handle_when_free(create, arrived);
	ENGINE_REQUIRE(busy.has_value());
	ENGINE_CHECK(mentions(*busy, "busy"));
	ENGINE_CHECK(mentions(*busy, "\"isError\":true"));
	ENGINE_CHECK(e.find("Late") == 0);
	// Called directly while busy, a change is refused at once.
	ENGINE_CHECK(mentions(e.refused("entity_create", "{\"name\":\"Late\"}"), "busy"));
	// A change that arrives during the drag runs once the drag ends, inside the wait.
	const auto second = now;
	ENGINE_CHECK(!e.tools.handle_when_free(create, second).has_value());
	ENGINE_REQUIRE(e.s.end_drag());
	now += std::chrono::milliseconds(500);
	const auto ran = e.tools.handle_when_free(create, second);
	ENGINE_REQUIRE(ran.has_value());
	ENGINE_CHECK(mentions(*ran, "\"isError\":false"));
	ENGINE_CHECK(e.find("Late") != 0);
	ENGINE_CHECK_EQ(latest_step(e.s), std::string("MCP: Create Late"));
}

ENGINE_TEST(play_step_and_game_input_run_the_game_and_stop_puts_it_back)
{
	Editor e;
	const auto authored = e.s.editor_scene().snapshot();
	ENGINE_CHECK(mentions(e.refused("game_input", "{\"hold\":[\"Fire\"]}"), "call play first"));
	ENGINE_CHECK(mentions(e.refused("step"), "call play first"));
	auto played = e.call("play");
	ENGINE_CHECK_EQ(played.find("play_state")->as_string(), std::string("playing"));
	ENGINE_CHECK_EQ(played.find("game_phase")->as_string(), std::string(gameplay::to_string(gameplay::GamePhase::Playing)));
	// step pauses and runs exactly that many ticks.
	const auto ticks = e.s.runtime_ticks();
	const auto stepped = e.call("step", "{\"ticks\":30}");
	ENGINE_CHECK_EQ(stepped.find("play_state")->as_string(), std::string("paused"));
	ENGINE_CHECK_EQ(e.s.runtime_ticks(), ticks + 30);
	// Walking forward for a second moves the player; then the input is let go.
	const auto state = [&] {
		const auto result = e.tools.call("game_state", Json::object());
		auto value = remote::parse_json(result.content.front().text);
		ENGINE_REQUIRE(value);
		return value.value();
	};
	const auto before = state();
	const double z0 = (*before.find("game")->find("player")->find("position"))[2].as_number();
	const auto walked = e.call("game_input", "{\"hold\":[\"MoveForward\"],\"ticks\":60}");
	ENGINE_CHECK_EQ(count(*walked.find("ticks")), std::uint64_t(60));
	ENGINE_CHECK_EQ(e.s.runtime_ticks(), ticks + 90);
	const auto after = state();
	const double z1 = (*after.find("game")->find("player")->find("position"))[2].as_number();
	ENGINE_CHECK(std::abs(z1 - z0) > 1.0);
	ENGINE_CHECK(mentions(e.refused("game_input", "{\"hold\":[\"Fly\"]}"), "No action \"Fly\""));
	// The game's axes (Milestone 10, slice 6): move_y back at full tilt walks the other way, as a stick would.
	const auto backed = e.call("game_input", "{\"axes\":{\"move_y\":-1},\"ticks\":60}");
	ENGINE_CHECK_EQ(count(*backed.find("ticks")), std::uint64_t(60));
	const auto back = state();
	const double z2 = (*back.find("game")->find("player")->find("position"))[2].as_number();
	ENGINE_CHECK(std::abs(z2 - z1) > 1.0 && (z2 - z1) * (z1 - z0) < 0);
	ENGINE_CHECK(mentions(e.refused("game_input", "{\"axes\":{\"yaw\":1}}"), "No axis \"yaw\""));
	ENGINE_CHECK(mentions(e.refused("game_input", "{\"axes\":{\"move_y\":\"fast\"}}"), "move_y"));
	ENGINE_CHECK(mentions(e.refused("game_input", "{\"axes\":{\"move_y\":5000}}"), "move_y"));
	// While paused, changes go to the running game and say so; stop puts the editor scene back.
	const auto changed = e.call("entity_create", "{\"name\":\"Runtime Only\"}");
	ENGINE_CHECK(mentions(changed.find("note")->as_string(), "running game only"));
	ENGINE_CHECK(mentions(e.refused("undo"), "Play"));
	ENGINE_CHECK(mentions(e.refused("scene_save"), "call stop first"));
	e.call("stop");
	ENGINE_CHECK((e.s.editor_scene().snapshot() == authored));
	ENGINE_CHECK(e.find("Runtime Only") == 0);
	ENGINE_CHECK(logged(e.host, "MCP: Play"));
	ENGINE_CHECK(logged(e.host, "MCP: Stop"));
}

ENGINE_TEST(the_shooter_sample_is_won_through_game_input_alone)
{
	// Only MCP calls: play, game_state to see, game_input to look, walk, fire and reload. Nothing else touches the game.
	Editor e;
	e.call("play");
	const auto state = [&] {
		const auto result = e.tools.call("game_state", Json::object());
		auto value = remote::parse_json(result.content.front().text);
		ENGINE_REQUIRE(value);
		return value.value();
	};
	const auto vec = [](const Json &v) { return Vec3{v[0].as_number(), v[1].as_number(), v[2].as_number()}; };
	const double sensitivity = 0.0022; // The sample player's look_sensitivity.
	int calls = 0, shots_at_target = 0, stuck = 0;
	std::uint64_t aimed_at = 0;
	double last_distance = 1e9;
	for (int round = 0; round < 1500; ++round) {
		const auto now = state();
		const Json &game = *now.find("game");
		if (game.find("phase")->as_string() != "playing") break;
		const Json &player = *game.find("player");
		const auto eye = vec(*player.find("eye")), look = vec(*player.find("look"));
		// The nearest target still standing.
		std::map<std::uint64_t, Vec3> where;
		for (const auto &entity : now.find("entities")->items()) where[std::uint64_t(entity.find("id")->as_integer().value_or(0))] = vec(*entity.find("world"));
		std::uint64_t target = 0;
		double distance = 1e9;
		for (const auto &item : game.find("standing_targets")->items()) {
			const auto id = std::uint64_t(item.as_integer().value_or(0));
			const auto at = where[id];
			if (const double d = std::hypot(at.x - eye.x, at.z - eye.z); d < distance) { distance = d; target = id; }
		}
		if (!target) break;
		if (target != aimed_at) { aimed_at = target; shots_at_target = 0; stuck = 0; last_distance = 1e9; }
		const auto at = where[target];
		const double dx = at.x - eye.x, dy = at.y - eye.y, dz = at.z - eye.z;
		const bool walk = distance > 3.5 && stuck < 3;
		// Where the view looks now, and where it should; the mouse turns it by sensitivity radians a unit.
		const double yaw = std::atan2(-look.x, -look.z), pitch = std::asin(std::clamp(look.y, -1.0, 1.0));
		const double want_yaw = std::atan2(-dx, -dz), want_pitch = walk ? 0.0 : std::atan2(dy, distance);
		const double turn = std::remainder(yaw - want_yaw, 2 * 3.14159265358979323846);
		Json input = Json::object({{"look", Json::array({turn / sensitivity, (pitch - want_pitch) / sensitivity})}});
		if (count(*game.find("ammo")) == 0) {
			input.set("press", Json::array({"Reload"}));
			input.set("ticks", 80);
		} else if (walk || shots_at_target > 12) {
			// Too far, or something is in the way: walk to it, sideways when walking straight gets nowhere.
			const bool blocked = distance > last_distance - 0.2;
			stuck = blocked ? stuck + 1 : 0;
			last_distance = distance;
			input.set("hold", Json::array({shots_at_target > 12 || stuck > 0 ? (round % 2 ? "MoveLeft" : "MoveRight") : "MoveForward"}));
			input.set("ticks", 20);
			if (shots_at_target > 12) shots_at_target = 0;
		} else {
			input.set("hold", Json::array({"Fire"}));
			input.set("ticks", 6);
			++shots_at_target;
		}
		e.call("game_input", args(input));
		++calls;
	}
	const auto end = state();
	const Json &game = *end.find("game");
	ENGINE_CHECK_EQ(game.find("phase")->as_string(), std::string("won"));
	ENGINE_CHECK_EQ(count(*game.find("targets_remaining")), std::uint64_t(0));
	ENGINE_CHECK(count(*game.find("score")) >= 1850);
	ENGINE_CHECK(calls > 0);
	e.call("stop");
}

ENGINE_TEST(viewport_capture_needs_a_viewport_and_camera_focus_frames)
{
	Editor e;
	// No window here: the editor says it draws no viewport. A real one is captured by the hidden editor below.
	ENGINE_CHECK(mentions(e.refused("viewport_capture"), "no viewport"));
	const auto id = e.s.scene().snapshot().entities.front().id;
	const auto selection = e.s.selected().items();
	const auto framed = e.call("camera_focus", args(Json::object({{"ids", Json::array({std::uint64_t(id)})}})));
	ENGINE_CHECK(framed.find("target")->size() == 3);
	ENGINE_CHECK((e.s.selected().items() == selection)); // Framing leaves the selection as it was.
	{
		// From a camera far away, with two other entities selected: the view ends where Focus Selected on that entity
		// puts it, and the selection, its order and its primary are as they were.
		const auto &entities = e.s.scene().snapshot().entities;
		ENGINE_REQUIRE(entities.size() >= 3);
		EntityId target = 0;
		for (const auto &entity : entities)
			if (entity.components.mesh && entity.id != entities[0].id && entity.id != entities[1].id) { target = entity.id; break; }
		ENGINE_REQUIRE(target != 0);
		e.call("select", args(Json::object({{"ids", Json::array({std::uint64_t(entities[1].id), std::uint64_t(entities[0].id)})}})));
		const auto kept = e.s.selected().items();
		const auto primary = e.s.selection();
		ENGINE_CHECK_EQ(primary, entities[1].id);
		e.s.select(target);
		const auto goal = e.s.focus_goal();
		ENGINE_REQUIRE(goal.has_value());
		e.call("select", args(Json::object({{"ids", Json::array({std::uint64_t(entities[1].id), std::uint64_t(entities[0].id)})}})));
		e.s.camera.target = {500.0, 500.0, 500.0};
		e.s.camera.distance = 900.0;
		const auto focused = e.call("camera_focus", args(Json::object({{"ids", Json::array({std::uint64_t(target)})}})));
		ENGINE_CHECK_NEAR(e.s.camera.target.x, goal->target.x, 1e-9);
		ENGINE_CHECK_NEAR(e.s.camera.target.y, goal->target.y, 1e-9);
		ENGINE_CHECK_NEAR(e.s.camera.target.z, goal->target.z, 1e-9);
		ENGINE_CHECK_NEAR(e.s.camera.distance, goal->distance, 1e-9);
		ENGINE_CHECK_NEAR((*focused.find("target"))[0].as_number(), goal->target.x, 1e-9);
		ENGINE_CHECK((e.s.selected().items() == kept));
		ENGINE_CHECK_EQ(e.s.selection(), primary);
		ENGINE_CHECK(logged(e.host, "MCP: Framed 1 entity"));
	}
	const auto chosen = e.call("select", args(Json::object({{"ids", Json::array({std::uint64_t(id)})}})));
	ENGINE_CHECK_EQ(e.s.selection(), id);
	ENGINE_CHECK_EQ(count(*chosen.find("primary")), std::uint64_t(id));
	e.call("select", "{\"ids\":[]}");
	ENGINE_CHECK(e.s.selected().empty());
	// The shrinking keeps the shape: 2048 x 1000 becomes 1024 x 500.
	std::vector<std::uint8_t> pixels(std::size_t(2048) * 1000 * 4, 200);
	std::uint32_t w = 0, h = 0;
	const auto small_image = shrink_rgba(pixels, 2048, 1000, 1024, w, h);
	ENGINE_CHECK_EQ(w, std::uint32_t(1024));
	ENGINE_CHECK_EQ(h, std::uint32_t(500));
	ENGINE_CHECK_EQ(small_image.size(), std::size_t(1024) * 500 * 4);
	ENGINE_CHECK_EQ(int(small_image[4000]), 200);
}

ENGINE_TEST(a_change_refused_halfway_changes_nothing_while_editing_or_in_play)
{
	Editor e;
	const auto lamp = e.find("Floor") ? e.find("Floor") : e.s.scene().snapshot().entities.front().id;
	const std::string lamp_name = e.s.scene().inspect(lamp)->name;
	const auto check = [&](const char *when) {
		const auto before = e.s.scene().snapshot();
		const auto position = e.s.history_position();
		// A new entity whose second text is wrong: not made.
		ENGINE_CHECK(mentions(e.refused("entity_create", "{\"name\":\"Half Made\",\"components\":[\"COMPONENT Light\\nintensity number 5\\n\",\"COMPONENT Wheel\\n\"]}"), "No component is called \"Wheel\""));
		// A rename and a move with a wrong component: neither happens.
		ENGINE_CHECK(mentions(e.refused("entity_set", args(Json::object({{"id", std::uint64_t(lamp)}, {"name", "Renamed"}, {"position", Json::array({9.0, 9.0, 9.0})},
			{"component", "COMPONENT Light\nbrightness number 3\n"}}))), "no property \"brightness\""));
		ENGINE_CHECK(mentions(e.refused("entity_set", args(Json::object({{"id", std::uint64_t(lamp)}, {"name", "Renamed"}, {"component", "BEHAVIOR playr\n"}}))), "No behavior"));
		const auto after = e.s.scene().snapshot();
		if (!(after == before)) engine::test::report_failure(__FILE__, __LINE__, std::string("the scene changed ") + when);
		ENGINE_CHECK(e.find("Half Made") == 0);
		const std::string name_now = e.s.scene().inspect(lamp)->name;
		ENGINE_CHECK_EQ(name_now, lamp_name);
		ENGINE_CHECK_EQ(e.s.history_position(), position);
	};
	check("while editing");
	e.call("play");
	e.call("pause");
	check("in Play");
	// What works in Play still works: one call, one change, in the running game.
	const auto made = e.call("entity_create", "{\"name\":\"Whole\",\"components\":[\"COMPONENT Light\\nintensity number 5\\n\"]}");
	ENGINE_CHECK(mentions(made.find("note")->as_string(), "running game only"));
	const auto whole = e.find("Whole");
	ENGINE_REQUIRE(whole != 0);
	ENGINE_CHECK(e.s.scene().inspect(whole)->components.light.has_value());
	e.call("stop");
	ENGINE_CHECK(e.find("Whole") == 0);
}

ENGINE_TEST(in_play_files_are_not_changed_as_if_they_were_the_running_games)
{
	const auto folder = scratch("play_files");
	{
		Editor e(folder, nullptr);
		e.call("entity_create", "{\"name\":\"Floor\",\"mesh\":\"plane\"}");
		e.call("scene_save", "{\"scene\":\"main.scene\"}");
		e.call("material_create", "{\"name\":\"Glass\",\"text\":\"roughness 0.1\\n\"}");
		const auto file = folder / "Assets" / "materials" / "Glass.material";
		const auto text = read_file(file);
		CommandRegistry registry;
		for (const auto &info : default_command_table()) ENGINE_REQUIRE(registry.add(info));
		ENGINE_REQUIRE(registry.bind("Create.Cube", [&] { (void)e.s.create("Cube"); }));
		e.host.commands = &registry;
		e.call("play");
		const auto history = e.s.history_names();
		// A material is a file, which Stop would not put back: refused in Play.
		ENGINE_CHECK(mentions(e.refused("material_set", "{\"asset\":\"materials/Glass.material\",\"text\":\"roughness 0.9\"}"), "call stop first"));
		ENGINE_CHECK_EQ(read_file(file), text);
		ENGINE_CHECK((e.s.history_names() == history));
		// A command says that what it changed in files would stay.
		const auto ran = e.call("command_run", "{\"id\":\"Create.Cube\"}");
		ENGINE_CHECK(mentions(ran.find("note")->as_string(), "Ran in Play"));
		ENGINE_CHECK(e.find("Cube") != 0);
		e.call("stop");
		ENGINE_CHECK(e.find("Cube") == 0);
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(entity_create_rebuilds_every_collider_entity_get_lists)
{
	Editor e;
	const auto made = e.call("entity_create", args(Json::object({{"name", "Two Colliders"},
		{"components", Json::array({"COMPONENT Collider\nradius number 0.25\n", "COMPONENT Collider\nradius number 0.75\n"})}})));
	const auto id = EntityId(count(*made.find("id")));
	const auto record = e.s.scene().inspect(id);
	ENGINE_REQUIRE(record.has_value());
	ENGINE_REQUIRE(record->components.colliders.size() == 2);
	ENGINE_CHECK_NEAR(record->components.colliders[0].radius, 0.25, 1e-9);
	ENGINE_CHECK_NEAR(record->components.colliders[1].radius, 0.75, 1e-9);
	// entity_set's index picks the second; a second block in the same text goes to the one after.
	const auto radii = [&] {
		const auto now = e.s.scene().inspect(id);
		return std::vector<double>{now->components.colliders.at(0).radius, now->components.colliders.at(1).radius};
	};
	e.call("entity_set", args(Json::object({{"id", std::uint64_t(id)}, {"component", "COMPONENT Collider\nradius number 0.5\n"}, {"index", 1}})));
	ENGINE_CHECK((radii() == std::vector<double>{0.25, 0.5}));
	e.call("entity_set", args(Json::object({{"id", std::uint64_t(id)}, {"component", "COMPONENT Collider\nradius number 0.3\nCOMPONENT Collider\nradius number 0.6\n"}})));
	ENGINE_CHECK((radii() == std::vector<double>{0.3, 0.6}));
	// Every component of it, as entity_get gives them, makes the same entity again.
	const auto got = e.call("entity_get", "{\"id\":" + std::to_string(id) + "}");
	Json texts = Json::array();
	for (const auto &c : got.find("components")->items()) texts.push(c.find("text")->as_string());
	const auto copy = e.call("entity_create", args(Json::object({{"name", "Copy"}, {"mesh", "none"}, {"components", texts}})));
	const auto original = e.s.scene().inspect(id);
	const auto rebuilt = e.s.scene().inspect(EntityId(count(*copy.find("id"))));
	ENGINE_REQUIRE(rebuilt.has_value());
	ENGINE_CHECK((rebuilt->components == original->components));
	ENGINE_CHECK((rebuilt->transform == original->transform));
}

ENGINE_TEST(undoing_a_scene_open_points_save_back_at_the_old_file)
{
	const auto folder = scratch("undo_open");
	{
		Editor e(folder, nullptr);
		e.call("entity_create", "{\"name\":\"A\"}");
		e.call("scene_save", "{\"scene\":\"a.scene\"}");
		e.call("entity_create", "{\"name\":\"B\"}");
		e.call("scene_save", "{\"scene\":\"b.scene\"}");
		const auto b_text = read_file(folder / "b.scene");
		e.call("scene_open", "{\"scene\":\"a.scene\"}");
		e.call("entity_create", "{\"name\":\"Unsaved\"}");
		e.call("scene_open", "{\"scene\":\"b.scene\",\"confirm\":true}");
		ENGINE_CHECK(std::filesystem::equivalent(e.s.document(), folder / "b.scene"));
		// Undo brings a.scene back, with its unsaved entity, and the editor's file with it.
		const auto undone = e.call("undo");
		const std::string step = undone.find("undone")->as_string();
		ENGINE_CHECK_EQ(step, std::string("MCP: Open b.scene"));
		ENGINE_CHECK(e.find("Unsaved") != 0);
		ENGINE_CHECK(std::filesystem::equivalent(e.s.document(), folder / "a.scene"));
		ENGINE_CHECK(e.s.dirty());
		// So a save with no file named writes a.scene, and b.scene is untouched.
		const auto saved = e.call("scene_save");
		ENGINE_CHECK_EQ(saved.find("scene")->as_string(), std::string("a.scene"));
		ENGINE_CHECK_EQ(read_file(folder / "b.scene"), b_text);
		ENGINE_CHECK(mentions(read_file(folder / "a.scene"), "Unsaved"));
		// Redo opens b.scene again, and the file is b.scene's again.
		e.call("redo");
		ENGINE_CHECK(std::filesystem::equivalent(e.s.document(), folder / "b.scene"));
		ENGINE_CHECK(e.find("Unsaved") == 0);
		// The same through the session's own Undo, as Ctrl+Z does.
		ENGINE_REQUIRE(e.s.undo());
		ENGINE_CHECK(std::filesystem::equivalent(e.s.document(), folder / "a.scene"));
		ENGINE_REQUIRE(e.s.redo());
		ENGINE_CHECK(std::filesystem::equivalent(e.s.document(), folder / "b.scene"));
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(script_check_checks_a_new_script_before_script_write_makes_it)
{
	// Found by the Milestone 10 end-to-end run: script_check refused a script that did not exist yet, so a client could
	// not check a new script before writing it.
	const auto folder = scratch("script_new_check");
	{
		Editor e(folder, nullptr);
		const auto script = folder / "Assets" / "Scripts" / "Door.lua";
		const std::string good = "local Door = {\n  properties = {\n    radius = 3,\n  },\n}\n\nfunction Door:tick(dt)\nend\n\nreturn Door\n";
		const auto fine = e.call("script_check", args(Json::object({{"asset", "Scripts/Door.lua"}, {"text", good}})));
		ENGINE_CHECK(*fine.find("ok") == Json(true));
		ENGINE_CHECK(*fine.find("new") == Json(true));
		ENGINE_CHECK_EQ((*fine.find("properties"))[0].find("name")->as_string(), std::string("radius"));
		const auto broken = e.call("script_check", args(Json::object({{"asset", "Scripts/Door.lua"}, {"text", "local Door = {}\n\nDoor = = 1\nreturn Door\n"}})));
		ENGINE_CHECK(*broken.find("ok") == Json(false));
		ENGINE_REQUIRE(broken.find("line") != nullptr);
		ENGINE_CHECK_EQ(count(*broken.find("line")), std::uint64_t(3));
		// Checking makes nothing: no file, no asset.
		ENGINE_CHECK(!std::filesystem::exists(script));
		ENGINE_CHECK(e.tools.call("asset_info", Json::object({{"asset", "Scripts/Door.lua"}})).is_error);
		// What script_write would not make is refused, as before.
		ENGINE_CHECK(mentions(e.refused("script_check", args(Json::object({{"asset", "Scripts/sub/Door.lua"}, {"text", good}}))), "Scripts/<name>.lua"));
		ENGINE_CHECK(mentions(e.refused("script_check", args(Json::object({{"asset", "../Door.lua"}, {"text", good}}))), "Scripts/<name>.lua"));
		// Then it is written, and checked as the asset it now is.
		const auto written = e.call("script_write", args(Json::object({{"asset", "Scripts/Door.lua"}, {"text", good}})));
		ENGINE_CHECK(*written.find("created") == Json(true));
		const auto again = e.call("script_check", args(Json::object({{"asset", "Scripts/Door.lua"}, {"text", good}})));
		ENGINE_CHECK(*again.find("ok") == Json(true));
		ENGINE_CHECK(again.find("new") == nullptr);
	}
	std::filesystem::remove_all(folder);
}

// Milestone 13, slice 2c: the script checker's findings beside what script_check and script_write said before, and the
// whole project with scripts_check. `ok` means what it meant, and nothing is refused for a finding.
ENGINE_TEST(the_script_tools_give_the_checkers_findings)
{
	const auto folder = scratch("script_findings");
	{
		Editor e(folder, nullptr);
		const std::string slipped = "local Lamp = {}\nfunction Lamp:tick(dt)\n\tengine.gmae.win()\nend\nreturn Lamp\n", good = "return {}\n";
		const auto is_the_slip = [](const Json &result) {
			ENGINE_CHECK(*result.find("ok") == Json(true));
			ENGINE_REQUIRE(result.find("findings") && result.find("findings")->size() == 1);
			const Json &f = (*result.find("findings"))[0];
			ENGINE_CHECK((f.keys() == std::vector<std::string>{"line", "column", "code", "severity", "message", "suggestion"}));
			ENGINE_CHECK(count(*f.find("line")) == 3 && count(*f.find("column")) == 9);
			ENGINE_CHECK_EQ(f.find("code")->as_string(), std::string("undefined-field"));
			ENGINE_CHECK_EQ(f.find("severity")->as_string(), std::string("warning"));
			ENGINE_CHECK(mentions(f.find("message")->as_string(), "did you mean 'game'?"));
			ENGINE_CHECK_EQ(f.find("suggestion")->as_string(), std::string("game"));
		};
		// Before it is made, as it is written, and as the asset it then is.
		is_the_slip(e.call("script_check", args(Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", slipped}}))));
		is_the_slip(e.call("script_write", args(Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", slipped}}))));
		ENGINE_CHECK_EQ(read_file(folder / "Assets" / "Scripts" / "Lamp.lua"), slipped); // Saved all the same.
		is_the_slip(e.call("script_check", args(Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", slipped}}))));
		const auto clean = e.call("script_check", args(Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", good}})));
		ENGINE_CHECK(*clean.find("ok") == Json(true) && clean.find("findings")->size() == 0 && !clean.find("not_analysed"));
		// Text Lua refuses: as before, and the empty list says that nobody looked.
		const auto broken = e.call("script_check", args(Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", "local Lamp = = 1\n"}})));
		ENGINE_CHECK(*broken.find("ok") == Json(false) && count(*broken.find("line")) == 1 && broken.find("findings")->size() == 0);
		ENGINE_CHECK(broken.find("not_analysed") && mentions(broken.find("not_analysed")->as_string(), "not analysed"));
		// Text that compiles and fails when its top level runs has both.
		const auto top = e.call("script_check", args(Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", "engine.gmae.win()\n"}})));
		ENGINE_CHECK(*top.find("ok") == Json(false) && top.find("findings")->size() == 1);
		// At most 100, and how many more.
		std::string many = "local Lamp = {}\nfunction Lamp:tick(dt)\n";
		for (int i = 0; i < 130; ++i) many += "print(wrong" + std::to_string(i) + ")\n";
		const auto cut = e.call("script_check", args(Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", many + "end\nreturn Lamp\n"}})));
		ENGINE_CHECK(cut.find("findings")->size() == 100 && count(*cut.find("findings_left_out")) == 30);

		// The project: errors first, then by path; the clean ones are only counted.
		e.call("script_write", args(Json::object({{"asset", "Scripts/Clean.lua"}, {"text", good}})));
		e.call("script_write", args(Json::object({{"asset", "Scripts/Hinted.lua"}, {"text", "local H = {}\nfunction H:tick(dt) print(self.nothing) end\nreturn H\n"}})));
		e.call("script_write", args(Json::object({{"asset", "Scripts/Zed.lua"}, {"text", good}})));
		{
			std::ofstream(folder / "Assets" / "Scripts" / "Zed.lua", std::ios::binary | std::ios::trunc) << "return {}\n\nreturn = 1\n"; // As another program would leave it.
		}
		e.host.is_busy = true; // It only reads, so it does not wait for the user.
		const auto all = e.call("scripts_check");
		ENGINE_CHECK((all.keys() == std::vector<std::string>{"checked", "clean", "errors", "warnings", "hints", "scripts"}));
		ENGINE_CHECK(count(*all.find("checked")) == 4 && count(*all.find("clean")) == 1 && count(*all.find("errors")) == 1);
		ENGINE_CHECK(count(*all.find("warnings")) == 1 && count(*all.find("hints")) == 1);
		const Json &rows = *all.find("scripts");
		ENGINE_REQUIRE(rows.size() == 3);
		ENGINE_CHECK_EQ(rows[0].find("path")->as_string(), std::string("Scripts/Zed.lua"));
		ENGINE_CHECK(*rows[0].find("ok") == Json(false) && !rows[0].find("error")->as_string().empty());
		ENGINE_CHECK_EQ(rows[1].find("path")->as_string(), std::string("Scripts/Hinted.lua"));
		ENGINE_CHECK_EQ((*rows[1].find("findings"))[0].find("severity")->as_string(), std::string("hint"));
		ENGINE_CHECK_EQ(rows[2].find("path")->as_string(), std::string("Scripts/Lamp.lua"));
		is_the_slip(rows[2]);
		// A limit cuts the list, never the counts.
		const auto two = e.call("scripts_check", "{\"limit\":2}");
		ENGINE_CHECK(two.find("scripts")->size() == 2 && count(*two.find("scripts_left_out")) == 1 && count(*two.find("warnings")) == 1);
		e.host.is_busy = false;
		// The limit is for the findings listed: those a script has over its 100 take no place of the next script's.
		const auto slips = [](int n) {
			std::string text = "local A = {}\nfunction A:tick(dt)\n";
			for (int i = 0; i < n; ++i) text += "print(wrong" + std::to_string(i) + ")\n";
			return text + "end\nreturn A\n";
		};
		for (const auto& [name, n] : {std::pair{"A1", 150}, std::pair{"A2", 90}, std::pair{"A3", 5}})
			e.call("script_write", args(Json::object({{"asset", std::string("Scripts/") + name + ".lua"}, {"text", slips(n)}})));
		const auto listed = [&](int limit) { // The findings of each script listed, then the scripts left out.
			const auto result = e.call("scripts_check", "{\"limit\":" + std::to_string(limit) + "}");
			std::vector<std::int64_t> sizes;
			const Json &of = *result.find("scripts");
			for (std::size_t i = 0; i < of.size(); ++i) sizes.push_back(std::int64_t(of[i].find("findings")->size()));
			sizes.push_back(result.find("scripts_left_out") ? count(*result.find("scripts_left_out")) : 0);
			return sizes;
		};
		// First Zed.lua, whose error takes one place; last Hinted.lua and Lamp.lua with one finding each.
		ENGINE_CHECK((listed(1000) == std::vector<std::int64_t>{0, 100, 90, 5, 1, 1, 0}));
		ENGINE_CHECK((listed(200) == std::vector<std::int64_t>{0, 100, 90, 5, 1, 1, 0})); // 198 places.
		ENGINE_CHECK((listed(161) == std::vector<std::int64_t>{0, 100, 60, 3}));
		ENGINE_CHECK((listed(121) == std::vector<std::int64_t>{0, 100, 20, 3}));
		ENGINE_CHECK((listed(101) == std::vector<std::int64_t>{0, 100, 4}));
		ENGINE_CHECK((listed(51) == std::vector<std::int64_t>{0, 50, 4}));
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(script_check_reads_the_line_from_where_lua_says_not_from_the_text)
{
	const auto folder = scratch("script_line");
	{
		Editor e(folder, nullptr);
		e.call("script_write", args(Json::object({{"asset", "Scripts/Probe.lua"}, {"text", "local Probe = {\n  properties = {\n    brightness = 3,\n  },\n}\n\nfunction Probe:tick(dt)\nend\n\nreturn Probe\n"}})));
		// A property name that looks like a location, with more digits than any integer holds: once this ended the
		// editor through an uncaught std::out_of_range. It is an error with no line.
		for (const std::string digits : {"99999999999999999999", "12"}) {
			const auto checked = e.call("script_check", args(Json::object({{"asset", "Scripts/Probe.lua"},
				{"text", "return { properties = { [\":" + digits + ":\"] = 1 } }\n"}})));
			ENGINE_CHECK(*checked.find("ok") == Json(false));
			ENGINE_CHECK(checked.find("line") == nullptr);
		}
		// A real error still has its line.
		const auto broken = e.call("script_check", args(Json::object({{"asset", "Scripts/Probe.lua"}, {"text", "local Probe = {}\n\nProbe = = 1\nreturn Probe\n"}})));
		ENGINE_CHECK(*broken.find("ok") == Json(false));
		ENGINE_REQUIRE(broken.find("line") != nullptr);
		ENGINE_CHECK_EQ(count(*broken.find("line")), std::uint64_t(3));
	}
	std::filesystem::remove_all(folder);
}

#if defined(ENGINE_EDITOR_EXE)
// Milestone 12, fix F3: --perf-log into a folder that does not exist ran, wrote nothing and exited 0. Now the editor
// tries its logs before anything starts (no window is made) and exits 1 saying which; --game-log too.
ENGINE_TEST(perf_and_game_logs_into_a_missing_folder_fail_at_once)
{
	const auto folder = scratch("missing_log_folder");
	for (const std::string option : {"--perf-log", "--game-log"}) {
		const auto run = engine::test::run_child(std::filesystem::path(ENGINE_EDITOR_EXE).wstring(),
			{L"--hidden", L"--config-dir", (folder / "cfg").wstring(), L"--project", sample.wstring(), L"--scene", (sample / "physics_shooter.scene").wstring(),
				std::wstring(option.begin(), option.end()), (folder / "no such folder" / "log.txt").wstring()},
			{}, {}, 60000);
		ENGINE_REQUIRE(run.started);
		ENGINE_CHECK(!run.timed_out);
		ENGINE_CHECK_EQ(run.exit_code, DWORD(1));
		ENGINE_CHECK(mentions(run.err, option + " cannot write"));
		ENGINE_CHECK(mentions(run.err, "no such folder"));
		ENGINE_CHECK(!std::filesystem::exists(folder / "no such folder"));
	}
	// A log that can be written is only tried: a run that ends before writing it (here --dump-shortcuts, which opens no
	// window) leaves no empty file behind.
	const auto run = engine::test::run_child(std::filesystem::path(ENGINE_EDITOR_EXE).wstring(),
		{L"--config-dir", (folder / "cfg").wstring(), L"--dump-shortcuts", (folder / "shortcuts.md").wstring(), L"--perf-log", (folder / "perf.txt").wstring(),
			L"--game-log", (folder / "game.txt").wstring()},
		{}, {}, 60000);
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK_EQ(run.exit_code, DWORD(0));
	ENGINE_CHECK(std::filesystem::exists(folder / "shortcuts.md"));
	ENGINE_CHECK(!std::filesystem::exists(folder / "perf.txt"));
	ENGINE_CHECK(!std::filesystem::exists(folder / "game.txt"));
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(relay_drives_a_hidden_editor_end_to_end)
{
	// engine_editor.exe started as a person would with --mcp, but --hidden: its window is never shown or focused, it reads
	// no settings and shows no dialogs. engine_mcp.exe finds it through a discovery folder of this test's own, and
	// changes, plays and captures its viewport.
	const auto folder = scratch("hidden_editor");
	const auto discovery = folder / "mcp";
	std::filesystem::create_directories(discovery);
	engine::test::BackgroundChild editor(std::filesystem::path(ENGINE_EDITOR_EXE).wstring(),
		{L"--hidden", L"--mcp", L"--mcp-dir", discovery.wstring(), L"--project", sample.wstring(), L"--scene", (sample / "physics_shooter.scene").wstring()},
		(folder / "editor.log").wstring());
	ENGINE_REQUIRE(editor.started);
	const auto file = discovery / (std::to_string(editor.pid()) + ".json");
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(90);
	while (!std::filesystem::exists(file) && editor.running() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(50));
	if (!std::filesystem::exists(file)) engine::test::report_failure(__FILE__, __LINE__, "The hidden editor never allowed MCP control: " + read_file(folder / "editor.log"));
	ENGINE_REQUIRE(std::filesystem::exists(file));
	const auto call = [](int id, std::string_view tool, std::string_view arguments) {
		return "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) + ",\"method\":\"tools/call\",\"params\":{\"name\":\"" + std::string(tool) + "\",\"arguments\":" +
		       std::string(arguments) + "}}\n";
	};
	std::string input = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"t\",\"version\":\"1\"}}}\n";
	input += call(2, "entity_create", "{\"name\":\"From MCP\",\"position\":[0,1,0]}");
	input += call(3, "editor_status", "{}");
	input += call(4, "viewport_capture", "{\"width\":320}");
	input += call(5, "undo", "{}");
	input += call(6, "play", "{}");
	input += call(7, "game_input", "{\"hold\":[\"MoveForward\"],\"ticks\":30}");
	input += call(8, "game_state", "{}");
	input += call(9, "stop", "{}");
	input += call(10, "command_run", "{\"id\":\"File.Quit\"}");
	const auto run = engine::test::run_child(relay.wstring(), {L"--discovery-dir", discovery.wstring(), L"--project", sample.wstring()}, input, {}, 120000);
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK(!run.timed_out);
	std::map<std::int64_t, Json> results;
	for (const auto &line : engine::test::lines_of(run.out)) {
		auto read = remote::rpc::read_message(line);
		ENGINE_REQUIRE(std::holds_alternative<remote::rpc::Message>(read));
		const auto &message = std::get<remote::rpc::Message>(read);
		results[message.id.as_integer().value_or(-1)] = message.result;
	}
	ENGINE_REQUIRE(results.size() == 10);
	const auto text = [&](std::int64_t id) { return (*results[id].find("content"))[0].find("text") ? (*results[id].find("content"))[0].find("text")->as_string() : std::string(); };
	const auto ok = [&](std::int64_t id) { return *results[id].find("isError") == Json(false); };
	ENGINE_CHECK(ok(2));
	ENGINE_CHECK(mentions(text(2), "MCP: Create From MCP"));
	ENGINE_CHECK(mentions(text(3), "MCP: Create From MCP")); // The step is in the history the status shows.
	ENGINE_CHECK(mentions(text(3), "\"busy\":false"));
	// The viewport, as an MCP image: a PNG 320 wide that decodes.
	ENGINE_CHECK(ok(4));
	const Json &image = (*results[4].find("content"))[0];
	ENGINE_CHECK_EQ(image.find("type")->as_string(), std::string("image"));
	ENGINE_CHECK_EQ(image.find("mimeType")->as_string(), std::string("image/png"));
	const auto &data = image.find("data")->as_string();
	static constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::vector<std::uint8_t> png;
	std::uint32_t bits = 0;
	int held = 0;
	for (const char c : data) {
		if (c == '=') break;
		bits = bits << 6 | std::uint32_t(alphabet.find(c));
		if ((held += 6) >= 8) png.push_back(std::uint8_t(bits >> (held -= 8)));
	}
	const auto header = remote::read_png_header(png);
	ENGINE_REQUIRE(header.has_value());
	ENGINE_CHECK_EQ(header->width, std::uint32_t(320));
	ENGINE_CHECK(header->height > 0);
	// Decoded whole by the asset importer's PNG reader: a picture of the scene, not one flat colour.
	const auto decoded = assets::import_image(png);
	ENGINE_REQUIRE(decoded);
	ENGINE_CHECK_EQ(decoded.value().width, std::uint32_t(320));
	ENGINE_CHECK_EQ(decoded.value().height, header->height);
	const auto &pixels = decoded.value().pixels;
	ENGINE_REQUIRE(pixels.size() >= std::size_t(320) * header->height * 4);
	bool varied = false;
	for (std::size_t i = 4; i < std::size_t(320) * header->height * 4 && !varied; i += 4) varied = pixels[i] != pixels[0] || pixels[i + 1] != pixels[1] || pixels[i + 2] != pixels[2];
	ENGINE_CHECK(varied);
	ENGINE_CHECK(ok(5));
	ENGINE_CHECK(mentions(text(5), "MCP: Create From MCP"));
	ENGINE_CHECK(ok(6));
	ENGINE_CHECK(mentions(text(6), "playing"));
	ENGINE_CHECK(ok(7));
	ENGINE_CHECK(mentions(text(7), "\"ticks\":30"));
	ENGINE_CHECK(mentions(text(8), "\"standing_targets\""));
	ENGINE_CHECK(ok(9));
	ENGINE_CHECK(!ok(10));
	ENGINE_CHECK(mentions(text(10), "does not run File.Quit"));
	ENGINE_CHECK(editor.running()); // Still there: File.Quit was refused.
	editor.stop();
	std::filesystem::remove_all(folder);
}

// Milestone 13, slice 3d: an agent's whole session with the script debugger, through the relay, in the real editor whose window
// is never shown: a breakpoint, Play, the values, steps, every command tried at the stop, and what the Message Log says.
ENGINE_TEST(an_agent_debugs_a_script_in_a_hidden_editor)
{
	const auto folder = scratch("debug_hidden"), discovery = folder / "mcp", project = folder / "project";
	std::filesystem::create_directories(discovery);
	std::filesystem::create_directories(project / "Assets" / "Scripts");
	{
		std::ofstream(project / "Assets" / "Scripts" / "S.lua", std::ios::binary) << "local S = {}\nfunction S:start() self.count = 0 end\nfunction S:tick(dt)\n\tlocal before = self.count\n"
																					 "\tself.count = before + 1\n\tself.last = before\nend\nfunction S:on_stop() print('ended at ' .. self.count) end\nreturn S\n";
		EditorSession s;
		ENGINE_REQUIRE(s.open_project(project));
		const auto made = s.execute(commands::CreateEntity{"A", {}, 0, 0, {MeshComponent{BuiltinMesh::Cube}, {}, {}}});
		ENGINE_REQUIRE(made);
		ENGINE_REQUIRE(s.assign_script(made.value().created.front(), s.assets().front().id));
		ENGINE_REQUIRE(s.save(project / "one.scene"));
	}
	engine::test::BackgroundChild editor(std::filesystem::path(ENGINE_EDITOR_EXE).wstring(),
		{L"--hidden", L"--config-dir", (folder / "cfg").wstring(), L"--mcp", L"--mcp-dir", discovery.wstring(), L"--project", project.wstring(), L"--scene", (project / "one.scene").wstring()},
		(folder / "editor.log").wstring());
	ENGINE_REQUIRE(editor.started);
	const auto file = discovery / (std::to_string(editor.pid()) + ".json");
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(90);
	while (!std::filesystem::exists(file) && editor.running() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(20));
	if (!std::filesystem::exists(file)) engine::test::report_failure(__FILE__, __LINE__, "The hidden editor never allowed MCP control: " + read_file(folder / "editor.log"));
	ENGINE_REQUIRE(std::filesystem::exists(file));
	const std::vector<std::wstring> to_editor{L"--discovery-dir", discovery.wstring(), L"--project", project.wstring()};
	std::map<std::string, double> took; // The longest of each tool, with the relay and the pipe.
	int number = 0;
	const auto ask = [&](engine::test::TalkingChild &client, const std::string &tool, const std::string &arguments = "{}") -> std::pair<bool, std::string> {
		const auto began = std::chrono::steady_clock::now();
		const auto line = client.ask("{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(++number) + ",\"method\":\"tools/call\",\"params\":{\"name\":\"" + tool + "\",\"arguments\":" + arguments + "}}");
		took[tool] = std::max(took[tool], std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
		auto read = remote::rpc::read_message(line);
		ENGINE_REQUIRE(std::holds_alternative<remote::rpc::Message>(read));
		const auto &message = std::get<remote::rpc::Message>(read);
		ENGINE_REQUIRE(message.id == Json(number));
		const Json *text = (*message.result.find("content"))[0].find("text");
		return {*message.result.find("isError") == Json(false), text ? text->as_string() : std::string()};
	};
	const auto good = [&](engine::test::TalkingChild &client, const std::string &tool, const std::string &arguments = "{}") {
		const auto [ok, text] = ask(client, tool, arguments);
		if (!ok) engine::test::report_failure(__FILE__, __LINE__, tool + ": " + text);
		auto value = remote::parse_json(text);
		ENGINE_REQUIRE(value);
		return value.value();
	};
	const auto text_of = [](const Json &value, const char *key) { return value.find(key) ? value.find(key)->as_string() : std::string(); };
	{
		engine::test::TalkingChild client(relay.wstring(), to_editor);
		ENGINE_REQUIRE(client.started);
		const auto set = good(client, "debug_breakpoints", R"({"script":"Scripts/S.lua","breakpoints":[{"line":5,"condition":"self.count == 3"}]})");
		ENGINE_CHECK(*(*(*set.find("scripts"))[0].find("breakpoints"))[0].find("stops_at") == Json(5));
	}
	// Another client, as after a restart: what was set is still there.
	engine::test::TalkingChild client(relay.wstring(), to_editor);
	ENGINE_REQUIRE(client.started);
	ENGINE_CHECK_EQ(good(client, "debug_breakpoints").find("scripts")->size(), std::size_t(1));
	good(client, "play");
	Json state;
	int asked = 0;
	for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30); std::chrono::steady_clock::now() < end; ++asked) {
		state = good(client, "debug_state");
		if (state.find("stopped")) break;
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	}
	ENGINE_CHECK_EQ(text_of(state, "stopped_at"), std::string("S:5"));
	const auto value = good(client, "debug_variables", R"({"path":"self.count"})");
	ENGINE_CHECK_EQ(text_of(*value.find("value"), "text"), std::string("3"));
	// The answer of the same call has the next place.
	state = good(client, "debug_continue", R"({"how":"over"})");
	ENGINE_CHECK_EQ(text_of(state, "went"), std::string("stopped"));
	ENGINE_CHECK_EQ(text_of(state, "stopped_at"), std::string("S:6"));
	ENGINE_CHECK_EQ(text_of(*good(client, "debug_variables", R"({"path":"self.count"})").find("value"), "text"), std::string("4"));
	// The editor goes on around it: the view is drawn, and every command that may run leaves the game as it was.
	ENGINE_CHECK(ask(client, "viewport_capture", R"({"width":64})").first);
	const auto game = ask(client, "game_state").second;
	int ran = 0, refused = 0;
	for (const auto &info : default_command_table()) {
		const auto [ok, said] = ask(client, "command_run", "{\"id\":\"" + info.id + "\"}");
		if (ok) ++ran;
		else ++refused;
		if (!ok && !mentions(said, "stopped at S:6; continue or stop first") && !mentions(said, "does not run") && !mentions(said, "cannot run now")) engine::test::report_failure(__FILE__, __LINE__, info.id + ": " + said);
		if (ask(client, "game_state").second != game) engine::test::report_failure(__FILE__, __LINE__, info.id + " changed the stopped game");
	}
	ENGINE_CHECK(ran > 40);
	const auto status = good(client, "editor_status");
	ENGINE_CHECK_EQ(text_of(status, "stopped_at"), std::string("S:6"));
	ENGINE_CHECK(*status.find("dirty") == Json(false) && *status.find("history")->find("applied") == Json(0));
	state = good(client, "debug_continue", R"({"how":"out"})");
	ENGINE_CHECK_EQ(text_of(state, "went"), std::string("tick finished"));
	ENGINE_CHECK_EQ(text_of(state, "play_state"), std::string("paused"));
	state = good(client, "debug_continue", R"({"how":"into"})");
	ENGINE_CHECK_EQ(text_of(state, "stopped_at"), std::string("S:4"));
	ENGINE_CHECK_EQ(text_of(good(client, "stop"), "play_state"), std::string("editing"));
	good(client, "debug_breakpoints", R"({"breakpoints":[]})");
	// The Message Log: who did what, and each stop once, from the loop or from the tool that ran into it.
	std::map<std::string, int> lines;
	std::string all;
	const auto log = good(client, "log_read", R"({"limit":500})");
	for (const auto &entry : log.find("entries")->items()) {
		++lines[text_of(entry, "text")];
		all += text_of(entry, "text") + "\n";
	}
	for (const char *line : {"MCP: Breakpoints in S at 5 if self.count == 3", "MCP: Play", "Stopped at S:5 (breakpoint set over MCP)", "MCP: Step over from S:5, stopped at S:6 (step)",
			 "MCP: Step out from S:6, tick finished", "MCP: Step into, stopped at S:4 (step)", "MCP: Stop", "MCP: No breakpoints"})
		if (lines[line] != 1) engine::test::report_failure(__FILE__, __LINE__, "\"" + std::string(line) + "\" is " + std::to_string(lines[line]) + " times in the log:\n" + all);
	ENGINE_CHECK(mentions(all, "ended at 4"));
	ENGINE_CHECK(!mentions(all, "Stopped at S:6") && !mentions(all, "Stopped at S:4"));
	ENGINE_CHECK(editor.running());
	std::printf("an agent's session: %d calls, stopped after %d looks; at the stop %d commands ran, %d were refused; the longest call, ms:", number, asked + 1, ran, refused);
	for (const auto &[tool, ms] : took) std::printf(" %s %.1f", tool.c_str(), ms);
	std::printf("\n");
	editor.stop();
	std::filesystem::remove_all(folder);
}
#endif

// Milestone 13, slice 3e: a stop is shared (decision 11), so one at the user's own breakpoint opens the Script Debugger for them though a
// client's step ran into it; one at the client's does not. And a script a client writes while the game runs takes the user's
// breakpoint along before a tick runs it.
#if defined(ENGINE_EDITOR_EXE)
ENGINE_TEST(the_users_breakpoint_reached_by_an_agents_step_opens_the_debugger)
{
	const auto folder = scratch("debug_shared"), discovery = folder / "mcp", project = folder / "project", state_log = folder / "game.log";
	std::filesystem::create_directories(discovery);
	std::filesystem::create_directories(project / "Assets" / "Scripts");
	// Line 7 never runs; with three lines on top it is the `if`, which always does.
	const std::string body = "local S = {}\\nfunction S:start() self.n = 0 end\\nfunction S:tick()\\n\\tself.n = self.n + 1\\n\\tself.m = self.n\\n\\tif self.n < 0 then\\n\\t\\tself.dead = 1\\n\\tend\\nend\\nreturn S\\n";
	const std::string quoted = "\"" + body + "\"", longer = "\"--\\n--\\n--\\n" + body + "\"";
	{
		const auto text = remote::parse_json(quoted);
		ENGINE_REQUIRE(text);
		std::ofstream(project / "Assets" / "Scripts" / "S.lua", std::ios::binary) << text.value().as_string();
		EditorSession s;
		ENGINE_REQUIRE(s.open_project(project));
		const auto made = s.execute(commands::CreateEntity{"A", {}, 0, 0, {MeshComponent{BuiltinMesh::Cube}, {}, {}}});
		ENGINE_REQUIRE(made);
		ENGINE_REQUIRE(s.assign_script(made.value().created.front(), s.assets().front().id));
		ENGINE_REQUIRE(s.save(project / "one.scene"));
	}
	engine::test::BackgroundChild editor(std::filesystem::path(ENGINE_EDITOR_EXE).wstring(),
		{L"--hidden", L"--config-dir", (folder / "cfg").wstring(), L"--mcp", L"--mcp-dir", discovery.wstring(), L"--project", project.wstring(), L"--scene", (project / "one.scene").wstring(),
			L"--game-log", state_log.wstring(), L"--break-at", L"/Game/Scripts/S:5 if self.n == 1200", L"--break-at", L"/Game/Scripts/S:7"},
		(folder / "editor.log").wstring());
	ENGINE_REQUIRE(editor.started);
	const auto file = discovery / (std::to_string(editor.pid()) + ".json");
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(90);
	while (!std::filesystem::exists(file) && editor.running() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(20));
	if (!std::filesystem::exists(file)) engine::test::report_failure(__FILE__, __LINE__, "The hidden editor never allowed MCP control: " + read_file(folder / "editor.log"));
	ENGINE_REQUIRE(std::filesystem::exists(file));
	engine::test::TalkingChild client(relay.wstring(), {L"--discovery-dir", discovery.wstring(), L"--project", project.wstring()});
	ENGINE_REQUIRE(client.started);
	int number = 0;
	const auto ask = [&](const std::string &tool, const std::string &arguments = "{}") {
		const auto line = client.ask("{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(++number) + ",\"method\":\"tools/call\",\"params\":{\"name\":\"" + tool + "\",\"arguments\":" + arguments + "}}");
		auto read = remote::rpc::read_message(line);
		ENGINE_REQUIRE(std::holds_alternative<remote::rpc::Message>(read));
		const auto &message = std::get<remote::rpc::Message>(read);
		const Json *text = (*message.result.find("content"))[0].find("text");
		const std::string said = text ? text->as_string() : std::string();
		if (!(*message.result.find("isError") == Json(false))) engine::test::report_failure(__FILE__, __LINE__, tool + ": " + said);
		return said;
	};
	// The first line of the log with that many stops says what the panel did at the last of them.
	const auto panel_at_stop = [&](int stops) {
		const std::string wanted = " debug_stops=" + std::to_string(stops) + " ";
		for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20); std::chrono::steady_clock::now() < end; std::this_thread::sleep_for(std::chrono::milliseconds(20))) {
			const auto text = read_file(state_log);
			const auto at = text.find(wanted);
			if (at == std::string::npos || text.find("\r\n", at) == std::string::npos) continue;
			const auto from = text.rfind('\n', at) + 1;
			const auto line = text.substr(from, text.find("\r\n", at) - from);
			return mentions(line, " debug_panel=1") ? 1 : mentions(line, " debug_panel=0") ? 0 : -1;
		}
		return -2;
	};
	ask("debug_breakpoints", R"({"script":"Scripts/S.lua","breakpoints":[{"line":5,"condition":"self.n == 600"}]})");
	ask("play");
	ask("pause");
	const auto step_to_stop = [&] {
		for (int i = 0; i < 6; ++i)
			if (const auto said = ask("step", R"({"ticks":300})"); mentions(said, "S:5")) return said;
		return std::string();
	};
	ENGINE_CHECK(mentions(step_to_stop(), "\"you\""));
	ENGINE_CHECK_EQ(panel_at_stop(1), 0);
	ENGINE_CHECK(mentions(ask("debug_continue", R"({"how":"over"})"), "S:6")); // The end of the agent's own step: nobody's breakpoint.
	ENGINE_CHECK_EQ(panel_at_stop(2), 0);
	ask("debug_continue", R"({"how":"out"})");
	ENGINE_CHECK(mentions(step_to_stop(), "\"the user\""));
	ENGINE_CHECK_EQ(panel_at_stop(3), 1);
	// Said once, by the tool.
	ENGINE_CHECK(!mentions(ask("log_read", R"({"limit":500})"), "\"Stopped at S:"));
	// Running again: each write is taken and may be followed by a tick at once.
	ask("debug_continue", R"({"how":"continue"})");
	ask("play");
	for (int i = 0; i < 60; ++i) ask("script_write", "{\"asset\":\"Scripts/S.lua\",\"text\":" + (i % 2 ? quoted : longer) + ",\"confirm\":true}");
	const auto state = ask("debug_state");
	if (mentions(state, "stopped_at")) engine::test::report_failure(__FILE__, __LINE__, "It stopped where the user has no breakpoint: " + state);
	ENGINE_CHECK(mentions(read_file(state_log), " first_breakpoint=S:8 ")); // They moved, and back.
	ENGINE_CHECK(editor.running());
	editor.stop();
	std::filesystem::remove_all(folder);
}
#endif

// Milestone 11 slice 3a: an Animator's Graph through entity_get and entity_set, one undo step each way, and the entities
// asset_info says use the graph.
ENGINE_TEST(an_animators_graph_is_set_through_entity_set_as_one_undo_step)
{
	const auto folder = scratch("graph-field");
	std::filesystem::create_directories(folder / "Assets" / "Animation");
	{
		std::ofstream graph(folder / "Assets" / "Animation" / "Hero.animgraph", std::ios::binary);
		graph << "ENGINE_ANIMGRAPH 1\nstate idle clip \"Idle\"\n";
	}
	{
		Editor e(folder, nullptr);
		const auto info = e.call("asset_info", "{\"asset\":\"Animation/Hero.animgraph\"}");
		const std::uint64_t graph_id = std::stoull(info.find("id")->as_string(), nullptr, 16);
		ENGINE_CHECK_EQ(info.find("used_by")->size(), std::size_t{0});
		const auto created = e.call("entity_create", args(Json::object({{"name", "Hero"}, {"components", Json::array({"COMPONENT Animator\nclip text Idle\n"})}})));
		const auto hero = EntityId(count(*created.find("id")));
		const std::string line = "graph asset " + std::to_string(graph_id) + " Animation/Hero.animgraph\n";
		one_step(e, "entity_set", Json::object({{"id", std::uint64_t(hero)}, {"component", "COMPONENT Animator\n" + line}}), "MCP: Edit Hero");
		{
			const auto record = e.s.scene().inspect(hero);
			ENGINE_REQUIRE(record.has_value() && record->components.animator.has_value());
			ENGINE_CHECK((record->components.animator->graph == AssetRef{graph_id, "Animation/Hero.animgraph"}));
			ENGINE_CHECK_EQ(record->components.animator->clip, std::string("Idle")); // Only the line named changes.
		}
		// entity_get gives it on the Animator's text, which reads back unchanged.
		const auto got = e.call("entity_get", "{\"id\":" + std::to_string(hero) + "}");
		std::string animator;
		for (const auto &c : got.find("components")->items())
			if (c.find("component")->as_string() == "animator") animator = c.find("text")->as_string();
		ENGINE_CHECK(animator.find("\n" + line) != std::string::npos);
		const auto position = e.s.history_position();
		e.call("entity_set", args(Json::object({{"id", std::uint64_t(hero)}, {"component", animator}})));
		ENGINE_CHECK_EQ(e.s.history_position(), position);
		const auto used = e.call("asset_info", "{\"asset\":\"Animation/Hero.animgraph\"}");
		ENGINE_REQUIRE(used.find("used_by")->size() == 1);
		ENGINE_CHECK_EQ(count((*used.find("used_by"))[0]), std::uint64_t(hero));
		// And taken away again: the clip plays.
		one_step(e, "entity_set", Json::object({{"id", std::uint64_t(hero)}, {"component", "COMPONENT Animator\ngraph asset 0 \n"}}), "MCP: Edit Hero");
		ENGINE_CHECK(e.s.scene().inspect(hero)->components.animator->graph.empty());
	}
	std::filesystem::remove_all(folder);
}

// Milestone 11 slice 4: an animation graph through the script tools. script_check reads a graph's text as it would be
// saved (its line on an error; with a model, the clips it lacks), before the file exists too; script_write makes a new
// one by its extension and overwrites one with confirm, keeping the text as typed; script_read and asset_info read it;
// asset_assign gives it to an Animator; and a graph rewritten in Play is what the running game shows next.
ENGINE_TEST(script_tools_read_check_and_write_animation_graphs_and_play_shows_the_change)
{
	const auto folder = scratch("graph-text");
	std::filesystem::create_directories(folder / "Assets" / "models");
	std::filesystem::copy_file(sample / "Assets" / "models" / "Mannequin.glb", folder / "Assets" / "models" / "Mannequin.glb");
	std::filesystem::create_directories(folder / "Assets" / "Scripts");
	std::ofstream(folder / "Assets" / "Scripts" / "Lamp.lua", std::ios::binary) << "return {}\n";
	const std::string standing = "ENGINE_ANIMGRAPH 1\n# Typed by an assistant.\nparam go bool 0\nstart idle\nstate idle clip \"Idle_Loop\"\n"
	                             "state walk clip \"Walk_Loop\"\ntransition idle walk when go\n";
	const std::string walking = "ENGINE_ANIMGRAPH 1\nparam go bool 1\nstart walk\nstate idle clip \"Idle_Loop\"\nstate walk clip \"Walk_Loop\"\n"
	                            "transition walk idle when go == 0\n";
	const std::string broken = "ENGINE_ANIMGRAPH 1\nstate idle clip \"Idle_Loop\"\n\ntransition idle nowhere exit 1\n";
	{
		Editor e(folder, nullptr);
		const auto file = folder / "Assets" / "Animation" / "Hero.animgraph";
		// Checked before it exists: what it holds, and with the model the clip it lacks.
		const auto fine = e.call("script_check", args(Json::object({{"asset", "Animation/Hero.animgraph"}, {"text", standing}})));
		ENGINE_CHECK(*fine.find("ok") == Json(true));
		ENGINE_CHECK(*fine.find("new") == Json(true));
		ENGINE_CHECK_EQ(fine.find("kind")->as_string(), std::string("animgraph"));
		ENGINE_CHECK_EQ(fine.find("start")->as_string(), std::string("idle"));
		ENGINE_REQUIRE(fine.find("states")->size() == 2);
		ENGINE_CHECK_EQ((*fine.find("states"))[1].find("name")->as_string(), std::string("walk"));
		ENGINE_CHECK_EQ((*(*fine.find("states"))[1].find("clips"))[0].as_string(), std::string("Walk_Loop"));
		ENGINE_CHECK_EQ((*fine.find("parameters"))[0].find("type")->as_string(), std::string("bool"));
		ENGINE_CHECK_EQ((*fine.find("transitions"))[0].as_string(), std::string("transition idle walk when go"));
		ENGINE_CHECK(fine.find("missing_clips") == nullptr);
		const std::string flying = standing + "state fly clip \"Fly_Loop\"\ntransition walk fly exit 2\n";
		const auto lacking = e.call("script_check", args(Json::object({{"asset", "Animation/Hero.animgraph"}, {"text", flying}, {"model", "models/Mannequin.glb"}})));
		ENGINE_CHECK(*lacking.find("ok") == Json(true));
		ENGINE_CHECK_EQ(lacking.find("model")->as_string(), std::string("models/Mannequin.glb"));
		ENGINE_REQUIRE(lacking.find("missing_clips")->size() == 1);
		ENGINE_CHECK_EQ((*lacking.find("missing_clips"))[0].as_string(), std::string("state 'fly' plays 'Fly_Loop'"));
		// Both notes: what a missing clip does, and that the file is not made yet.
		ENGINE_REQUIRE(lacking.find("note") != nullptr);
		ENGINE_CHECK(mentions(lacking.find("note")->as_string(), "rest pose"));
		ENGINE_CHECK(mentions(lacking.find("note")->as_string(), "is not made yet"));
		const auto all_there = e.call("script_check", args(Json::object({{"asset", "Animation/Hero.animgraph"}, {"text", standing}, {"model", "models/Mannequin.glb"}})));
		ENGINE_CHECK_EQ(all_there.find("missing_clips")->size(), std::size_t{0});
		const auto bad = e.call("script_check", args(Json::object({{"asset", "Animation/Hero.animgraph"}, {"text", broken}})));
		ENGINE_CHECK(*bad.find("ok") == Json(false));
		ENGINE_REQUIRE(bad.find("line") != nullptr);
		ENGINE_CHECK_EQ(count(*bad.find("line")), std::uint64_t(4));
		ENGINE_CHECK(mentions(e.refused("script_check", args(Json::object({{"asset", "Animation/Hero.animgraph"}, {"text", standing}, {"model", "Scripts/Lamp.lua"}}))), "is not a model"));
		ENGINE_CHECK(mentions(e.refused("script_check", args(Json::object({{"asset", "Scripts/Lamp.lua"}, {"text", "return {}\n"}, {"model", "models/Mannequin.glb"}}))), "for animation graphs"));
		ENGINE_CHECK(!std::filesystem::exists(file)); // Checking makes nothing.
		// Paths a new graph cannot have.
		for (const char *path : {"../Hero.animgraph", "Animation/../../Hero.animgraph", "Animation/He.ro.animgraph", "/Hero.animgraph"})
			ENGINE_CHECK(mentions(e.refused("script_write", args(Json::object({{"asset", path}, {"text", standing}}))), "Scripts/<name>.lua"));

		// Written new by its extension, as typed; text that does not read makes nothing.
		const auto refused = e.tools.call("script_write", Json::object({{"asset", "Animation/Hero.animgraph"}, {"text", broken}}));
		ENGINE_CHECK(refused.is_error);
		ENGINE_CHECK(mentions(text_of(refused), "line 4"));
		ENGINE_CHECK(!std::filesystem::exists(file));
		const auto written = e.call("script_write", args(Json::object({{"asset", "Animation/Hero.animgraph"}, {"text", standing}})));
		ENGINE_CHECK(*written.find("created") == Json(true));
		ENGINE_CHECK_EQ(written.find("path")->as_string(), std::string("Animation/Hero.animgraph"));
		ENGINE_CHECK_EQ(read_file(file), standing);
		ENGINE_CHECK(logged(e.host, "MCP: Saved the animation graph Animation/Hero.animgraph"));
		const auto read = e.call("script_read", "{\"asset\":\"Animation/Hero.animgraph\"}");
		const std::string read_text = read.find("text")->as_string();
		ENGINE_CHECK_EQ(read_text, standing);
		const auto info = e.call("asset_info", "{\"asset\":\"Animation/Hero.animgraph\"}");
		ENGINE_CHECK_EQ(info.find("type")->as_string(), std::string("animgraph"));
		ENGINE_REQUIRE(info.find("graph") != nullptr);
		ENGINE_CHECK_EQ(info.find("graph")->find("states")->size(), std::size_t{2});
		const auto again = e.call("script_check", args(Json::object({{"asset", "Animation/Hero.animgraph"}, {"text", walking}})));
		ENGINE_CHECK(*again.find("ok") == Json(true) && again.find("new") == nullptr);

		// Given to an Animator: one undo step; an entity with no Animator is refused.
		assets::AssetId mannequin;
		for (const auto &meta : e.s.assets())
			if (meta.path == "models/Mannequin.glb") mannequin = meta.id;
		const auto placed = e.s.place_asset(mannequin);
		ENGINE_REQUIRE(placed);
		const EntityId hero = placed.value().created.front();
		ENGINE_REQUIRE(e.s.scene().inspect(hero)->components.animator.has_value());
		const auto hero_name = e.s.scene().inspect(hero)->name;
		one_step(e, "asset_assign", Json::object({{"entity", std::uint64_t(hero)}, {"asset", "Animation/Hero.animgraph"}}), "MCP: Assign Hero.animgraph to " + hero_name);
		const std::string given = e.s.scene().inspect(hero)->components.animator->graph.path;
		ENGINE_CHECK_EQ(given, std::string("Animation/Hero.animgraph"));
		const auto plain = e.call("entity_create", "{\"name\":\"Plain\"}");
		ENGINE_CHECK(mentions(e.refused("asset_assign", args(Json::object({{"entity", count(*plain.find("id"))}, {"asset", "Animation/Hero.animgraph"}}))), "no Animator"));

		// In Play: the running game stands, then walks once the graph is rewritten.
		e.call("play");
		ENGINE_REQUIRE(e.s.frame(1.0));
		e.call("step", "{\"ticks\":5}");
		const auto animator_state = [&] {
			const auto state = e.tools.call("game_state", Json::object());
			auto value = remote::parse_json(state.content.front().text);
			ENGINE_REQUIRE(value);
			for (const auto &a : value.value().find("animators")->items())
				if (count(*a.find("entity")) == hero) return a.find("state")->as_string();
			return std::string("none");
		};
		ENGINE_CHECK_EQ(animator_state(), std::string("idle"));
		ENGINE_CHECK(mentions(e.refused("script_write", args(Json::object({{"asset", "Animation/Hero.animgraph"}, {"text", walking}}))), "confirm: true"));
		const auto unread = e.tools.call("script_write", Json::object({{"asset", "Animation/Hero.animgraph"}, {"text", broken}, {"confirm", true}}));
		ENGINE_CHECK(unread.is_error);
		ENGINE_CHECK_EQ(read_file(file), standing);
		const auto rewritten = e.call("script_write", args(Json::object({{"asset", "Animation/Hero.animgraph"}, {"text", walking}, {"confirm", true}})));
		ENGINE_CHECK_EQ(rewritten.find("previous_text")->as_string(), standing);
		ENGINE_CHECK(mentions(rewritten.find("note")->as_string(), "next frame"));
		ENGINE_CHECK_EQ(read_file(file), walking);
		ENGINE_REQUIRE(e.s.frame(1.0));
		e.call("step", "{\"ticks\":2}");
		ENGINE_CHECK_EQ(animator_state(), std::string("walk"));
		e.call("stop");
	}
	std::filesystem::remove_all(folder);
}

// Milestone 12, slice 2a: instance sets through the tools.
namespace {
const Json &component_of(const Json &entity, std::string_view kind)
{
	for (const auto &c : entity.find("components")->items())
		if (c.find("component")->as_string() == kind) return c;
	static const Json none;
	return none;
}
Json placement(double x, double y = 0, double z = 0) { return Json::object({{"position", Json::array({x, y, z})}}); }
// The x of every placement, as instances_get gives them page by page.
std::vector<double> xs(Editor &e, EntityId id, int limit = 1000)
{
	std::vector<double> all;
	Json cursor(0);
	while (!cursor.is_null()) {
		const auto page = e.call("instances_get", "{\"id\":" + std::to_string(id) + ",\"limit\":" + std::to_string(limit) + ",\"cursor\":" + remote::to_json(cursor) + "}");
		for (const auto &item : page.find("instances")->items()) {
			ENGINE_CHECK_EQ(count(*item.find("index")), std::uint64_t(all.size()));
			all.push_back((*item.find("position"))[0].as_number());
		}
		cursor = *page.find("cursor");
	}
	return all;
}
} // namespace

ENGINE_TEST(instance_sets_are_made_read_and_edited_as_one_undo_step_each)
{
	const auto folder = scratch("instances");
	{
		Editor e(folder, nullptr);
		// A set is a component of an entity with a mesh; made empty, by the Inspector's text.
		const auto made = one_step(e, "entity_create",
			Json::object({{"name", "Rocks"}, {"position", Json::array({10.0, 0.0, 0.0})}, {"components", Json::array({"COMPONENT Instance Set\ncollide choice 1\n"})}}), "MCP: Create Rocks");
		const auto id = EntityId(count(*made.find("id")));
		const std::uint64_t key = id;
		ENGINE_CHECK(mentions(e.refused("entity_create", "{\"name\":\"Bare\",\"mesh\":\"none\",\"components\":[\"COMPONENT Instance Set\\n\"]}"), "needs a mesh"));
		const auto get = [&] { return component_of(e.call("entity_get", "{\"id\":" + std::to_string(id) + "}"), "instances"); };
		auto entry = get();
		ENGINE_CHECK(entry.find("text")->as_string() == "COMPONENT Instance Set\ncollide choice 1\ncast_shadows bool 1\n");
		ENGINE_CHECK_EQ(count(*entry.find("count")), std::uint64_t{0});
		ENGINE_CHECK(entry.find("bounds")->is_null());
		// Added without a revision: nothing kept can land wrong. Euler degrees, a quaternion, and what is not given.
		const auto added = one_step(e, "instances_set",
			Json::object({{"id", key}, {"add", Json::array({placement(0),
				Json::object({{"position", Json::array({1.0, 2.0, 3.0})}, {"rotation", Json::array({0.0, 90.0, 0.0})}, {"scale", Json::array({4.0, 1.0, 1.0})}}),
				Json::object({{"position", Json::array({2.0, 0.0, 0.0})}, {"rotation", Json::array({0.0, 0.0, 1.0, 0.0})}}), placement(3)})}}),
			"MCP: Edit Instances of Rocks");
		ENGINE_CHECK_EQ(count(*added.find("count")), std::uint64_t{4});
		ENGINE_CHECK_EQ(count(*added.find("first_added")), std::uint64_t{0});
		const auto page = e.call("instances_get", "{\"id\":" + std::to_string(id) + "}");
		ENGINE_CHECK_EQ(count(*page.find("total")), std::uint64_t{4});
		ENGINE_CHECK_NEAR((*(*page.find("instances"))[1].find("rotation"))[1].as_number(), std::sqrt(0.5), 1e-12);
		ENGINE_CHECK_NEAR((*(*page.find("instances"))[2].find("rotation"))[2].as_number(), 1.0, 1e-12);
		ENGINE_CHECK_NEAR((*(*page.find("instances"))[3].find("scale"))[2].as_number(), 1.0, 1e-12);
		// Bounds in the world: the entity is at x 10; the turned one's length of 4 lies along z.
		entry = get();
		ENGINE_CHECK_EQ(count(*entry.find("count")), std::uint64_t{4});
		const Json low = *entry.find("bounds")->find("min"), high = *entry.find("bounds")->find("max");
		ENGINE_CHECK_NEAR(low[0].as_number(), 9.5, 1e-9);
		ENGINE_CHECK_NEAR(high[0].as_number(), 13.5, 1e-9);
		ENGINE_CHECK_NEAR(high[1].as_number(), 2.5, 1e-9);
		ENGINE_CHECK_NEAR(low[2].as_number(), -0.5, 1e-9);
		ENGINE_CHECK_NEAR(high[2].as_number(), 5.0, 1e-9);
		// Changed, removed and added in one call and one step, every index as it was read.
		const auto revision = count(*page.find("instance_revision"));
		ENGINE_CHECK_EQ(count(*entry.find("instance_revision")), revision);
		const auto edited = one_step(e, "instances_set",
			Json::object({{"id", key}, {"instance_revision", revision}, {"set", Json::array({Json::object({{"index", 3}, {"position", Json::array({30.0, 0.0, 0.0})}})})},
				{"remove", Json::array({2, 0})}, {"add", Json::array({placement(40)})}}),
			"MCP: Edit Instances of Rocks");
		ENGINE_CHECK((xs(e, id) == std::vector<double>{1, 30, 40}));
		ENGINE_CHECK_EQ(count(*edited.find("first_added")), std::uint64_t{2});
		// What is not given of a placement stays.
		const auto now = count(*e.call("instances_get", "{\"id\":" + std::to_string(id) + "}").find("instance_revision"));
		e.call("instances_set", args(Json::object({{"id", key}, {"instance_revision", now}, {"set", Json::array({Json::object({{"index", 0}, {"position", Json::array({5.0, 5.0, 5.0})}})})}})));
		const auto kept = e.s.scene().inspect(id)->components.instances->placements[0];
		ENGINE_CHECK_NEAR(kept.scale.x, 4.0, 1e-12);
		ENGINE_CHECK_NEAR(kept.rotation.y, std::sqrt(0.5), 1e-12);
		// The set's own fields through entity_set, which leaves the placements, and what entity_get gives reads back as no change.
		one_step(e, "entity_set", Json::object({{"id", key}, {"component", "COMPONENT Instance Set\ncollide choice 2\ncast_shadows bool 0\n"}}), "MCP: Edit Rocks");
		{
			const auto record = e.s.scene().inspect(id);
			ENGINE_CHECK(record->components.instances->collide == InstanceCollision::Hull);
			ENGINE_CHECK(!record->components.instances->cast_shadows);
			ENGINE_CHECK_EQ(record->components.instances->placements.size(), std::size_t{3});
		}
		// Found by the component, saved and opened as it was, and dirty in between.
		ENGINE_CHECK_EQ(count(*e.call("scene_entities", "{\"component\":\"instances\"}").find("total")), std::uint64_t{1});
		const auto file = folder / "rocks.scene";
		ENGINE_REQUIRE(e.s.save(file));
		const auto saved = e.s.scene().snapshot().entities;
		ENGINE_CHECK(!e.s.dirty());
		e.call("instances_set", args(Json::object({{"id", key}, {"add", Json::array({placement(7)})}})));
		ENGINE_CHECK(e.s.dirty());
		e.call("undo");
		ENGINE_CHECK(!e.s.dirty());
		ENGINE_REQUIRE(e.s.load(file));
		ENGINE_CHECK((e.s.scene().snapshot().entities == saved));
		// Taken away as any component.
		one_step(e, "entity_set", Json::object({{"id", key}, {"remove", "instances"}}), "MCP: Edit Rocks");
		ENGINE_CHECK(!e.s.scene().inspect(id)->components.instances);
		ENGINE_CHECK(mentions(e.refused("instances_get", "{\"id\":" + std::to_string(id) + "}"), "has no instance set"));
		ENGINE_CHECK(mentions(e.refused("instances_set", args(Json::object({{"id", key}, {"add", Json::array({placement(7)})}}))), "has no instance set"));
	}
	std::filesystem::remove_all(folder);
}

ENGINE_TEST(a_stale_instance_revision_is_refused_and_indices_stay_true_through_undo)
{
	const auto folder = scratch("instances_stale");
	{
		Editor e(folder, nullptr);
		Components parts;
		parts.mesh = MeshComponent{};
		std::vector<Transform> row(450);
		for (std::size_t i = 0; i < row.size(); ++i) row[i].position.x = double(i);
		parts.instances = InstancesComponent{InstanceCollision::None, true, InstanceList(row)};
		ENGINE_REQUIRE(e.s.create("Row", 0, parts));
		const auto id = e.find("Row");
		const std::uint64_t key = id;
		const auto revision = [&] { return count(*e.call("instances_get", "{\"id\":" + std::to_string(id) + ",\"limit\":1}").find("instance_revision")); };
		const auto edit = [&](std::uint64_t at, const char *what, Json list) { return args(Json::object({{"id", key}, {"instance_revision", at}, {what, std::move(list)}})); };
		const auto all = xs(e, id, 200); // Three pages.
		ENGINE_CHECK_EQ(all.size(), std::size_t{450});
		ENGINE_CHECK(e.call("instances_get", "{\"id\":" + std::to_string(id) + ",\"cursor\":9000}").find("instances")->size() == 0);
		const auto refused = [&](const std::string &arguments, std::string_view why) {
			const auto before = e.s.editor_scene().snapshot().entities;
			const auto position = e.s.history_position();
			const auto said = e.refused("instances_set", arguments);
			if (!mentions(said, why)) engine::test::report_failure(__FILE__, __LINE__, said);
			ENGINE_CHECK((e.s.editor_scene().snapshot().entities == before));
			ENGINE_CHECK_EQ(e.s.history_position(), position);
		};
		const auto first = revision();
		// A removal moves indices: what was read before it is refused, by set and by remove.
		e.call("instances_set", edit(first, "remove", Json::array({0, 449, 200})));
		const auto second = revision();
		ENGINE_CHECK(second != first);
		refused(edit(first, "remove", Json::array({5})), "numbered anew");
		refused(edit(first, "set", Json::array({Json::object({{"index", 5}, {"position", Json::array({0.0, 0.0, 0.0})}})})), "Nothing was changed");
		refused(edit(first, "add", Json::array({placement(1)})), "numbered anew"); // Given, it is held to.
		ENGINE_CHECK_NEAR(xs(e, id)[0], 1.0, 0);
		// Undo and redo move them again, so neither revision of before holds; what undo gives is as it was, index by index.
		e.call("undo");
		ENGINE_CHECK((xs(e, id) == all));
		const auto third = revision();
		ENGINE_CHECK(third != first && third != second);
		refused(edit(second, "remove", Json::array({5})), "numbered anew");
		e.call("redo");
		refused(edit(third, "remove", Json::array({5})), "numbered anew");
		refused(edit(second, "remove", Json::array({5})), "numbered anew");
		// Changing, adding, moving the entity and its fields leave them where they are.
		const auto stays = revision();
		e.call("instances_set", edit(stays, "set", Json::array({Json::object({{"index", 5}, {"position", Json::array({0.0, 9.0, 0.0})}})})));
		e.call("instances_set", edit(stays, "add", Json::array({placement(1000)})));
		e.call("entity_set", "{\"id\":" + std::to_string(id) + ",\"position\":[1,2,3],\"component\":\"COMPONENT Instance Set\\ncast_shadows bool 0\\n\"}");
		ENGINE_CHECK_EQ(revision(), stays);
		// The running game's set is another: an index read while editing is not for it, nor the other way.
		e.call("play");
		refused(edit(stays, "remove", Json::array({5})), "numbered anew");
		e.call("stop");
		ENGINE_CHECK_EQ(revision(), stays);
		// The other refusals.
		refused("{\"id\":" + std::to_string(id) + "}", "needs \"set\", \"remove\" or \"add\"");
		refused("{\"id\":" + std::to_string(id) + ",\"remove\":[1]}", "needs the \"instance_revision\"");
		refused("{\"id\":" + std::to_string(id) + ",\"set\":[{\"index\":1}]}", "needs the \"instance_revision\"");
		refused(edit(stays, "remove", Json::array({1, 448})), "Instance 448 does not exist: the set has 448");
		refused(edit(stays, "remove", Json::array({1, 1})), "named twice");
		refused(edit(stays, "set", Json::array({Json::object({{"index", 448}})})), "does not exist");
		refused(edit(stays, "add", Json::array({Json::object({{"position", Json::array({0.0, 0.0, 0.0})}, {"scale", Json::array({0.0, 1.0, 1.0})}})})), "Instance 448: Scale must be invertible");
		refused(edit(stays, "add", Json::array({Json::object({{"position", Json::array({0.0, 0.0, 0.0})}, {"rotation", Json::array({1.0, 1.0, 0.0, 0.0})}})})), "unit length");
		// All of a call or none of it: a good change beside a bad removal.
		refused(args(Json::object({{"id", key}, {"instance_revision", stays}, {"set", Json::array({Json::object({{"index", 0}, {"position", Json::array({77.0, 0.0, 0.0})}})})},
			{"remove", Json::array({9999})}})), "does not exist");
	}
	std::filesystem::remove_all(folder);
}

// Milestone 12, slice 2c: instances the user selected by themselves are told apart from a whole set, and framing over MCP
// gives them back, or the user's next Delete would take the set.
ENGINE_TEST(selected_instances_are_in_the_status_and_survive_camera_focus)
{
	Editor e;
	const auto other = e.s.scene().snapshot().entities.front().id;
	Components c;
	c.mesh = MeshComponent{};
	std::vector<Transform> places(150);
	for (std::size_t i = 0; i < places.size(); ++i) places[i].position.x = double(i) * 3;
	c.instances = InstancesComponent{InstanceCollision::None, true, InstanceList(places)};
	const auto created = e.s.execute(commands::CreateEntity{"Posts", {}, 0, 0, c});
	ENGINE_REQUIRE(created);
	const auto set = created.value().created.front();
	e.s.select(set);
	const auto whole = e.call("editor_status");
	ENGINE_CHECK(whole.find("selected_instances") == nullptr);
	e.s.select(other);
	e.s.click({set, 7}, true);
	e.s.click({set, 2}, true);
	const auto kept = e.s.selected().items();
	const auto status = e.call("editor_status");
	const auto *some = status.find("selected_instances");
	ENGINE_REQUIRE(some && some->size() == 1);
	ENGINE_CHECK_EQ(count(*(*some)[0].find("id")), std::uint64_t(set));
	ENGINE_CHECK_EQ(count(*(*some)[0].find("count")), std::uint64_t(2));
	const auto *indices = (*some)[0].find("indices");
	ENGINE_REQUIRE(indices && indices->size() == 2);
	ENGINE_CHECK_EQ(count((*indices)[0]), std::uint64_t(7));
	ENGINE_CHECK_EQ(count((*indices)[1]), std::uint64_t(2));
	for (const auto id : {other, set}) {
		e.call("camera_focus", "{\"ids\":[" + std::to_string(id) + "]}");
		ENGINE_CHECK((e.s.selected().items() == kept));
		ENGINE_CHECK(!e.s.selected().wholly(set));
		ENGINE_CHECK(e.s.selected().wholly(other));
		const auto *now = e.s.selected().instances(set);
		ENGINE_REQUIRE(now != nullptr);
		ENGINE_CHECK((*now == std::vector<std::uint32_t>{7, 2}));
		ENGINE_CHECK(e.s.selected().primary_instance() == 2u);
	}
	// Of many the first 100 are listed, and all are counted.
	std::vector<std::uint32_t> all(150);
	for (std::uint32_t i = 0; i < 150; ++i) all[i] = i;
	e.s.selection_set().set_instances(set, all);
	const auto many = e.call("editor_status");
	const auto *listed = many.find("selected_instances");
	ENGINE_REQUIRE(listed && listed->size() == 1);
	ENGINE_CHECK_EQ(count(*(*listed)[0].find("count")), std::uint64_t(150));
	ENGINE_CHECK_EQ((*listed)[0].find("indices")->size(), std::size_t(100));
}

// ---- What scripts cost: script_profile (Milestone 13, slice 1b) ----

namespace {
// A project of its own with the scripts given, and one entity for each name with its script.
struct ScriptedEditor {
	std::filesystem::path folder;
	Editor e;
	std::map<std::string, assets::AssetId> scripts;
	ScriptedEditor(const std::string &name, const std::vector<std::pair<std::string, std::string>> &texts) : folder(scratch(name)), e(folder, nullptr)
	{
		for (const auto &[script, text] : texts) {
			const auto made = e.s.create_script(script);
			ENGINE_REQUIRE(made);
			ENGINE_REQUIRE(e.s.save_script(made.value(), text));
			scripts[script] = made.value();
		}
	}
	~ScriptedEditor()
	{
		std::error_code ec;
		std::filesystem::remove_all(folder, ec);
	}
	EntityId add(const std::string &name, const std::string &script)
	{
		const auto made = e.s.execute(commands::CreateEntity{name, {}, 0, 0, {}});
		ENGINE_REQUIRE(made);
		const auto id = made.value().created.front();
		if (!script.empty()) ENGINE_REQUIRE(e.s.assign_script(id, scripts.at(script)));
		return id;
	}
	void run(int ticks)
	{
		for (int i = 0; i < ticks; ++i) e.s.update(EditorSession::fixed_step);
	}
};
const Json &at(const Json &value, std::initializer_list<std::string_view> path)
{
	const Json *found = &value;
	for (const auto key : path) {
		found = found->find(key);
		if (!found) engine::test::report_failure(__FILE__, __LINE__, "no \"" + std::string(key) + "\" in " + remote::to_json(value).substr(0, 2000));
		ENGINE_REQUIRE(found != nullptr);
	}
	return *found;
}
double number(const Json &value, std::initializer_list<std::string_view> path) { return at(value, path).as_number(); }
std::string text(const Json &value, std::initializer_list<std::string_view> path) { return at(value, path).as_string(); }
} // namespace

ENGINE_TEST(script_profile_names_the_slow_script_its_callback_and_its_entity)
{
	ScriptedEditor w("profile", {{"Quick", R"lua(local Quick = {}
function Quick:tick(dt) self.t = (self.t or 0) + dt end
return Quick
)lua"},
		{"Slow", R"lua(local Slow = {}
function Slow:tick(dt) self.t = (self.t or 0) + dt end
function Slow:late_tick(dt)
	local sum = 0
	for i = 1, self.entity.name == "Culprit" and 300000 or 10 do sum = sum + i end
	self.sum = sum
end
function Slow:on_stop() for i = 1, 200000 do end end
return Slow
)lua"},
		{"Hoarder", R"lua(local Hoarder = {}
function Hoarder:tick() self.text = string.rep("x", 5000) .. engine.ticks() end
return Hoarder
)lua"}});
	auto &e = w.e;
	ENGINE_CHECK(mentions(text(e.call("script_profile"), {"note"}), "Nothing has been played"));
	w.add("Quick one", "Quick");
	w.add("Bystander", "Slow");
	const auto culprit = w.add("Culprit", "Slow");
	w.add("Another", "Slow");
	w.add("Keeper", "Hoarder");
	ENGINE_REQUIRE(e.s.play());
	w.run(60);
	e.host.is_busy = true; // A tool that only reads answers all the same.

	// One call names the script, the callback and the entity; the same after Stop.
	const auto names_it = [&](const Json &profile) {
		const Json &rows = at(profile, {"rows"});
		ENGINE_REQUIRE(rows.size() == 3);
		const Json &slow = rows[0];
		ENGINE_CHECK_EQ(text(slow, {"script"}), std::string("/Game/Scripts/Slow"));
		ENGINE_CHECK_EQ(number(slow, {"instances"}), 3.0);
		ENGINE_CHECK_EQ(number(slow, {"repeats", "calls"}), 360.0); // tick and late_tick of three, 60 times; on_stop is outside.
		ENGINE_CHECK_EQ(text(slow, {"costliest_callback", "callback"}), std::string("late_tick"));
		ENGINE_CHECK_EQ(text(slow, {"costliest_instance", "name"}), std::string("Culprit"));
		ENGINE_CHECK_EQ(at(slow, {"costliest_instance", "entity"}).as_unsigned().value_or(0), std::uint64_t(culprit));
		ENGINE_CHECK(number(slow, {"repeats", "own_instructions"}) > 60 * 300000);
		ENGINE_CHECK(number(slow, {"measured", "share_percent"}) > 50);
		ENGINE_CHECK_EQ(number(profile, {"tick", "ticks"}), 60.0);
		ENGINE_CHECK(number(profile, {"tick", "heaviest", "budget_used"}) >= 300000);
		ENGINE_CHECK_EQ(number(profile, {"tick", "heaviest", "budget"}), 20'000'000.0);
		ENGINE_CHECK(number(profile, {"memory", "bytes"}) > 0 && number(profile, {"memory", "limit_bytes"}) == double(256u << 20));
		ENGINE_CHECK_EQ(number(profile, {"left_out", "rows"}), 0.0);
		ENGINE_CHECK_EQ(number(profile, {"run", "number"}), 1.0);
	};
	const auto running = e.call("script_profile");
	names_it(running);
	ENGINE_CHECK_EQ(text(running, {"run", "state"}), std::string("playing"));

	// The other orders: the instructions, and the bytes, which are Hoarder's.
	ENGINE_CHECK_EQ(text(at(e.call("script_profile", "{\"sort\":\"instructions\"}"), {"rows"})[0], {"script"}), std::string("/Game/Scripts/Slow"));
	ENGINE_CHECK_EQ(text(at(e.call("script_profile", "{\"sort\":\"allocations\"}"), {"rows"})[0], {"script"}), std::string("/Game/Scripts/Hoarder"));

	// By callback and by entity, a few rows, saying what was left out.
	const auto callbacks = e.call("script_profile", "{\"by\":\"callback\",\"sort\":\"instructions\",\"limit\":1}");
	ENGINE_REQUIRE(at(callbacks, {"rows"}).size() == 1);
	ENGINE_CHECK_EQ(text(at(callbacks, {"rows"})[0], {"callback"}), std::string("late_tick"));
	ENGINE_CHECK_EQ(number(callbacks, {"left_out", "rows"}), 3.0);
	const auto entities = e.call("script_profile", "{\"by\":\"instance\",\"script\":\"Scripts/Slow.lua\",\"sort\":\"instructions\",\"limit\":2}");
	ENGINE_REQUIRE(at(entities, {"rows"}).size() == 2);
	ENGINE_CHECK_EQ(text(at(entities, {"rows"})[0], {"name"}), std::string("Culprit"));
	ENGINE_CHECK_EQ(number(entities, {"left_out", "rows"}), 1.0); // Of Slow's three.
	// The script by its name alone, or as the runtime has it.
	for (const char *name : {"Quick", "/Game/Scripts/Quick"}) {
		const auto only = e.call("script_profile", "{\"script\":\"" + std::string(name) + "\"}");
		ENGINE_REQUIRE(at(only, {"rows"}).size() == 1);
		ENGINE_CHECK_EQ(text(at(only, {"rows"})[0], {"script"}), std::string("/Game/Scripts/Quick"));
	}
	const auto unknown = e.refused("script_profile", "{\"script\":\"Nobody\"}");
	ENGINE_CHECK(mentions(unknown, "No script of the run is Nobody") && mentions(unknown, "/Game/Scripts/Slow"));
	ENGINE_CHECK(mentions(e.refused("script_profile", "{\"by\":\"callback\",\"ticks\":5}"), "by: \"script\" only"));
	ENGINE_CHECK(mentions(e.refused("script_profile", "{\"ticks\":301}"), "at most 300"));

	ENGINE_REQUIRE(e.s.stop());
	const auto stopped = e.call("script_profile");
	names_it(stopped);
	ENGINE_CHECK_EQ(text(stopped, {"run", "state"}), std::string("stopped"));
	ENGINE_CHECK(number(stopped, {"outside_the_ticks", "on_stop_ms"}) > 0);
	// on_stop is a callback, but no part of the ticks: it comes last, with no share, though it ran far more than Quick's.
	const auto all = e.call("script_profile", "{\"by\":\"callback\",\"sort\":\"instructions\"}");
	const Json &last = at(all, {"rows"})[at(all, {"rows"}).size() - 1];
	ENGINE_CHECK_EQ(text(last, {"callback"}), std::string("on_stop"));
	ENGINE_CHECK(at(last, {"outside_the_ticks"}).as_bool() && !at(last, {"measured"}).find("share_percent"));

	// What repeats is the same in the next run of as many ticks, digit for digit.
	const auto repeats = [&](const Json &profile) {
		std::map<std::string, std::string> found;
		for (const auto &row : at(profile, {"rows"}).items()) found[text(row, {"script"}) + "." + text(row, {"callback"})] = remote::to_json(at(row, {"repeats"}));
		return found;
	};
	ENGINE_REQUIRE(e.s.play());
	w.run(60);
	ENGINE_REQUIRE(e.s.stop());
	const auto again = e.call("script_profile", "{\"by\":\"callback\"}");
	ENGINE_CHECK_EQ(number(again, {"run", "number"}), 2.0);
	ENGINE_CHECK((repeats(again) == repeats(all)));
}

// on_stop is no part of the ticks: an entity that is slow only there is not what made the game slow, and one that is gone
// by its own on_stop still is. So Stop changes no entity's cost, nor which is named.
ENGINE_TEST(script_profile_after_stop_does_not_blame_an_entity_for_its_on_stop)
{
	ScriptedEditor w("profile_on_stop", {{"Works", R"lua(local Works = {}
function Works:tick()
	for i = 1, self.entity.name == "Slow tick" and 20000 or 10 do end
end
function Works:on_stop()
	if self.entity.name == "Slow stop" then for i = 1, 5000000 do end end
	if self.entity.name == "Slow tick" then self.entity:destroy() end
end
return Works
)lua"}});
	auto &e = w.e;
	w.add("Slow stop", "Works");
	const auto slow = w.add("Slow tick", "Works");
	w.add("Neither", "Works");
	ENGINE_REQUIRE(e.s.play());
	w.run(30);
	const auto entities = [&](const Json &profile) {
		std::map<std::string, std::string> found;
		for (const auto &row : at(profile, {"rows"}).items()) found[text(row, {"name"})] = remote::to_json(at(row, {"repeats"})) + std::to_string(number(row, {"measured", "own_ms"}));
		return found;
	};
	const auto before = entities(e.call("script_profile", "{\"by\":\"instance\"}"));
	ENGINE_CHECK_EQ(before.size(), std::size_t{3});
	ENGINE_REQUIRE(e.s.stop());
	for (const char *sort : {"time", "instructions"}) {
		const auto profile = e.call("script_profile", "{\"sort\":\"" + std::string(sort) + "\"}");
		const Json &row = at(profile, {"rows"})[0];
		ENGINE_CHECK_EQ(text(row, {"costliest_instance", "name"}), std::string("Slow tick"));
		ENGINE_CHECK_EQ(at(row, {"costliest_instance", "entity"}).as_unsigned().value_or(0), std::uint64_t(slow));
		ENGINE_CHECK(number(row, {"costliest_instance", "measured", "own_ms"}) <= number(row, {"measured", "own_ms"}));
		ENGINE_CHECK_EQ(number(row, {"instances"}), 3.0);
		const auto by_entity = e.call("script_profile", "{\"by\":\"instance\",\"sort\":\"" + std::string(sort) + "\"}");
		ENGINE_CHECK_EQ(text(at(by_entity, {"rows"})[0], {"name"}), std::string("Slow tick"));
		ENGINE_CHECK((entities(by_entity) == before));
		for (const auto &entity : at(by_entity, {"rows"}).items())
			ENGINE_CHECK((number(entity, {"measured", "on_stop_ms"}) > 1) == (text(entity, {"name"}) == "Slow stop"));
	}
	ENGINE_CHECK_EQ(e.s.script_errors_since_play(), std::size_t{0});
}

// A spawn applies what waits and loads the copy's script inside the callback that asked: whoever adds the rows' own
// costs and the ticks' other parts up gets the ticks' time, to the nanosecond, so nothing is in it twice.
ENGINE_TEST(script_profile_counts_a_spawns_work_once)
{
	ScriptedEditor w("profile_spawn", {{"Spawner", R"lua(local Spawner = {}
function Spawner:tick()
	self.entity.position = Vec3(engine.ticks(), 0, 0)
	if engine.ticks() % 2 == 0 then engine.spawn(self.entity:children()[1], Vec3(0, 0, 0)) end
end
return Spawner
)lua"},
		{"Spark", R"lua(local work = 0
for i = 1, 20000 do work = work + i end
local Spark = {}
function Spark:tick() if engine.ticks() % 5 == 0 and not self.entity.parent then self.entity:destroy() end end
return Spark
)lua"}});
	auto &e = w.e;
	const auto spawner = w.add("Spawner", "Spawner");
	const auto child = w.add("Original", "");
	ENGINE_REQUIRE(e.s.reparent(child, spawner));
	ENGINE_REQUIRE(e.s.play());
	// The running game's child gets its script once the scripts are loaded, so the first spawn is what loads it.
	ENGINE_REQUIRE(e.s.execute(commands::SetScript{child, ScriptComponent{AssetRef{w.scripts.at("Spark").value, "Scripts/Spark.lua"}, {}}}));
	w.run(4);
	ENGINE_REQUIRE(e.s.pause());
	for (const bool over : {false, true}) {
		if (over) {
			ENGINE_REQUIRE(e.s.play());
			w.run(40);
			ENGINE_REQUIRE(e.s.stop());
		}
		const auto profile = e.call("script_profile", "{\"by\":\"callback\"}");
		double rows = 0;
		for (const auto &row : at(profile, {"rows"}).items())
			if (text(row, {"callback"}) != "on_stop") rows += number(row, {"measured", "own_ms"});
		const double all = number(profile, {"tick", "all", "ms"});
		ENGINE_CHECK(all > 0);
		ENGINE_CHECK(number(profile, {"tick", "loading", "ms"}) > 0 && number(profile, {"tick", "applying", "ms"}) > 0);
		// The spawner's total has the load in it, its own has not.
		const auto spawning = e.call("script_profile", "{\"script\":\"Spawner\"}");
		const Json &row = at(spawning, {"rows"})[0];
		ENGINE_CHECK(number(row, {"repeats", "total_instructions"}) > 20000 + number(row, {"repeats", "own_instructions"}));
		ENGINE_CHECK(number(row, {"measured", "total_ms"}) >= number(row, {"measured", "own_ms"}) + number(profile, {"tick", "loading", "ms"}) - 1e-6);
		ENGINE_CHECK_NEAR(rows, number(profile, {"tick", "callbacks", "ms"}), 1e-6);
		ENGINE_CHECK_NEAR(rows + number(profile, {"tick", "applying", "ms"}) + number(profile, {"tick", "loading", "ms"}) + number(profile, {"tick", "unexplained_rest", "ms"}), all, 1e-6);
		// The same with the instructions, which repeat: applying and what is left run none.
		const auto costs = e.s.script_report().costs;
		std::uint64_t own = costs.applying.instructions + costs.rest.instructions;
		for (const auto &script : costs.scripts) own += script.in_ticks().own.instructions + script.loading.own.instructions;
		ENGINE_CHECK_EQ(own, costs.tick.instructions);
	}
	ENGINE_CHECK_EQ(e.s.script_errors_since_play(), std::size_t{0});
	const auto gone = e.call("script_profile", "{\"by\":\"instance\"}");
	ENGINE_CHECK(number(gone, {"left_out", "removed_instances"}) > 0);
	const auto spark = e.call("script_profile", "{\"script\":\"Spark\"}");
	ENGINE_CHECK_EQ(number(at(spark, {"rows"})[0], {"removed_instances", "instances"}), number(gone, {"left_out", "removed_instances"}));
}

ENGINE_TEST(script_profile_looks_at_the_last_ticks_and_past_a_hot_reload)
{
	const auto looping = [](int early, int late) {
		return "local S = {}\nfunction S:tick()\n\tlocal n = 0\n\tfor i = 1, engine.ticks() <= 50 and " + std::to_string(early) + " or " + std::to_string(late) +
		       " do n = n + i end\n\tself.n = n\nend\nreturn S\n";
	};
	// Fades is the costliest of the whole run, Grows of the last ticks.
	ScriptedEditor w("profile_ticks", {{"Fades", looping(20000, 10)}, {"Grows", looping(10, 2000)}});
	auto &e = w.e;
	w.add("Fading", "Fades");
	w.add("Growing", "Grows");
	ENGINE_REQUIRE(e.s.play());
	w.run(70);
	const auto first = [&](const std::string &arguments) { return text(at(e.call("script_profile", arguments), {"rows"})[0], {"script"}); };
	ENGINE_CHECK_EQ(first("{\"sort\":\"instructions\"}"), std::string("/Game/Scripts/Fades"));
	ENGINE_CHECK_EQ(first("{\"sort\":\"instructions\",\"ticks\":10}"), std::string("/Game/Scripts/Grows"));
	const auto window = e.call("script_profile", "{\"ticks\":10}");
	ENGINE_CHECK_EQ(number(window, {"tick", "ticks"}), 10.0);
	ENGINE_CHECK_EQ(number(window, {"tick", "first"}), 61.0);
	ENGINE_CHECK_EQ(number(window, {"tick", "last"}), 70.0);
	ENGINE_CHECK_EQ(number(at(window, {"rows"})[0], {"repeats", "calls"}), 10.0);
	ENGINE_CHECK(number(window, {"tick", "heaviest", "tick"}) > 60);
	ENGINE_CHECK(number(window, {"tick", "all", "ms"}) < number(e.call("script_profile"), {"tick", "all", "ms"}));

	// Saved while it runs: its row starts again, over the ticks and the time since, in the window as well.
	ENGINE_REQUIRE(e.s.save_script(w.scripts.at("Fades"), looping(1, 3000)));
	w.run(4);
	for (const char *arguments : {"{\"script\":\"Fades\"}", "{\"script\":\"Fades\",\"ticks\":10}"}) {
		const auto reloaded = e.call("script_profile", arguments);
		const Json &row = at(reloaded, {"rows"})[0];
		ENGINE_CHECK_EQ(number(row, {"hot_reloads"}), 1.0);
		ENGINE_CHECK_EQ(number(row, {"since_tick"}), 70.0);
		ENGINE_CHECK_EQ(number(row, {"ticks"}), 4.0);
		ENGINE_CHECK_EQ(number(row, {"repeats", "calls"}), 4.0);
		ENGINE_CHECK(mentions(remote::to_json(at(reloaded, {"notes"})), "since_tick"));
		// Its share is of the four ticks, all but a little of which the two scripts took.
		const double share = number(row, {"measured", "share_percent"});
		ENGINE_CHECK(share > 0 && share <= 100);
		ENGINE_CHECK_NEAR(number(row, {"measured", "own_ms_a_tick"}), number(row, {"measured", "own_ms"}) / 4, 1e-6);
	}
	for (const char *by : {"callback", "instance"}) {
		const auto reloaded = e.call("script_profile", "{\"script\":\"Fades\",\"by\":\"" + std::string(by) + "\"}");
		ENGINE_CHECK_EQ(number(at(reloaded, {"rows"})[0], {"since_tick"}), 70.0);
	}
	ENGINE_REQUIRE(e.s.stop());
}

ENGINE_TEST(script_profile_says_why_it_has_no_numbers_and_what_is_not_exact)
{
	ScriptedEditor w("profile_none", {{"Waits", R"lua(local Waits = {}
function Waits:tick()
	self.co = self.co or coroutine.wrap(function() while true do coroutine.yield() end end)
	self.co()
end
return Waits
)lua"}});
	auto &e = w.e;
	const auto plain = w.add("Plain", "");
	ENGINE_REQUIRE(e.s.play());
	ENGINE_REQUIRE(e.s.stop());
	const auto none = e.call("script_profile");
	ENGINE_CHECK(!at(none, {"recorded"}).as_bool());
	ENGINE_CHECK(mentions(text(none, {"note"}), "No entity of the scene has a script"));
	ENGINE_REQUIRE(e.s.assign_script(plain, w.scripts.at("Waits")));
	e.s.set_script_recording(false);
	ENGINE_REQUIRE(e.s.play());
	const auto off = e.call("script_profile");
	ENGINE_CHECK(!at(off, {"recorded"}).as_bool());
	ENGINE_CHECK(mentions(text(off, {"note"}), "--perf-scripts"));
	ENGINE_REQUIRE(e.s.stop());
	// A script with coroutines: its instructions are with the measured, for they do not repeat exactly.
	e.s.set_script_recording(true);
	ENGINE_REQUIRE(e.s.play());
	w.run(5);
	const auto about = e.call("script_profile");
	const Json &row = at(about, {"rows"})[0];
	ENGINE_CHECK(at(row, {"about"}).as_bool());
	ENGINE_CHECK(at(row, {"measured"}).find("own_instructions") && !at(row, {"repeats"}).find("own_instructions"));
	ENGINE_CHECK(mentions(remote::to_json(at(about, {"notes"})), "coroutines"));
	ENGINE_REQUIRE(e.s.stop());
}

// Milestone 13's limit for the time in the ticks that no row explains, on the sample's Mover scene (500 of them): 10 %.
// Run with no other test beside it.
ENGINE_TEST(scripts_leave_under_a_tenth_of_their_time_unexplained)
{
	Editor e("script_stress.scene");
	ENGINE_REQUIRE(e.s.play());
	if (auto *game = e.s.game()) game->start();
	for (int i = 0; i < 600; ++i) e.s.update(EditorSession::fixed_step);
	ENGINE_REQUIRE(e.s.stop());
	const auto profile = e.call("script_profile");
	const Json &mover = at(profile, {"rows"})[0];
	ENGINE_CHECK_EQ(text(mover, {"script"}), std::string("/Game/Scripts/Mover"));
	ENGINE_CHECK(number(mover, {"instances"}) >= 500);
	const double rest = number(profile, {"tick", "unexplained_rest", "share_percent"});
	std::printf("script_stress.scene, 600 ticks: scripts %.4f ms a tick; callbacks %.1f %%, applying %.1f %%, unexplained %.2f %%\n", number(profile, {"tick", "all", "ms_a_tick"}),
		number(profile, {"tick", "callbacks", "share_percent"}), number(profile, {"tick", "applying", "share_percent"}), rest);
	ENGINE_CHECK(rest > 0);
#ifdef NDEBUG
	ENGINE_CHECK(rest < 10);
#endif
}
