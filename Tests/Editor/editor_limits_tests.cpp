// Fixes for the engine limits found before Milestone 12 (docs/evidence/m12-limits/LIMITS.md, issues 1 and 2):
// a hierarchy of any depth walks without recursion, the editor's session works on a parent chain as deep as a scene can
// be, and the real editor, started with --hidden (its window never shown or focused, no settings read, no dialogs),
// draws a 5,000-deep chain and 2,400 animated Mannequins without aborting.
#include "engine/test/test.h"

#include <engine/editor/EditorSession.hpp>
#include <engine/editor/RemoteTools.hpp>
#include <engine/editor/TreeWalk.hpp>

#if defined(ENGINE_EDITOR_EXE)
#include "child_process.h"
#endif

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::editor;
namespace fs = std::filesystem;

namespace {

fs::path scratch(const std::string &name)
{
	const auto folder = fs::temp_directory_path() / ("editor_limits_tests_" + name);
	fs::remove_all(folder);
	fs::create_directories(folder / "Assets");
	return folder;
}

std::string read_file(const fs::path &path)
{
	std::ifstream in(path, std::ios::binary);
	std::ostringstream text;
	text << in.rdbuf();
	return text.str();
}

void write_file(const fs::path &path, const std::string &text)
{
	std::ofstream out(path, std::ios::binary);
	out << text;
}

// One parent chain: entity 1 at the root, each next one the child of the one before, 1 m above it.
std::string chain_scene(std::size_t depth)
{
	std::string text = "ENGINE_SCENE 8 " + std::to_string(depth + 1) + " " + std::to_string(depth) + "\n";
	for (std::size_t id = 1; id <= depth; ++id)
		text += "ENTITY " + std::to_string(id) + " " + std::to_string(id - 1) + " \"Link " + std::to_string(id) + "\" 0 1 0 0 0 0 1 1 1 1\n";
	text += "COMPONENTS 0\n";
	return text;
}

// The order a recursive walk gives, for comparison.
void recursive_order(int node, const std::map<int, std::vector<int>> &children, const std::set<int> &closed, std::vector<std::string> &out)
{
	out.push_back("enter " + std::to_string(node));
	if (closed.contains(node)) return;
	const auto kids = children.find(node);
	if (kids != children.end())
		for (const int kid : kids->second) recursive_order(kid, children, closed, out);
	out.push_back("leave " + std::to_string(node));
}

} // namespace

ENGINE_TEST(walk_tree_gives_the_order_of_a_recursive_walk)
{
	// Two roots, branches of different depths, a node with no children that is entered, and one not entered (closed).
	const std::map<int, std::vector<int>> children{{1, {2, 5, 6}}, {2, {3, 4}}, {6, {7}}, {7, {8, 9}}, {10, {11}}, {11, {}}};
	const std::set<int> closed{5, 9};
	std::vector<std::string> expected;
	for (const int root : {1, 10}) recursive_order(root, children, closed, expected);
	std::vector<std::string> walked;
	walk_tree(std::vector<int>{1, 10}, [&](int node, std::vector<int> &inside) {
		walked.push_back("enter " + std::to_string(node));
		if (closed.contains(node)) return false;
		if (const auto kids = children.find(node); kids != children.end()) inside = kids->second;
		return true;
	}, [&](int node) { walked.push_back("leave " + std::to_string(node)); });
	ENGINE_CHECK(walked == expected);
}

ENGINE_TEST(walk_tree_walks_a_chain_a_million_deep)
{
	// A recursive walk of this depth overflows any thread's stack; this one keeps its own on the heap.
	constexpr int depth = 1000000;
	int entered = 0, left = 0, deepest = 0, last_left = -1;
	bool in_order = true;
	walk_tree(std::vector<int>{1}, [&](int node, std::vector<int> &inside) {
		in_order = in_order && node == entered + 1;
		++entered;
		deepest = node;
		if (node < depth) inside.push_back(node + 1);
		return true;
	}, [&](int node) {
		// Left from the deepest up.
		in_order = in_order && (last_left < 0 ? node == depth : node == last_left - 1);
		last_left = node;
		++left;
	});
	ENGINE_CHECK_EQ(entered, depth);
	ENGINE_CHECK_EQ(left, depth);
	ENGINE_CHECK_EQ(deepest, depth);
	ENGINE_CHECK_EQ(last_left, 1);
	ENGINE_CHECK(in_order);
}

ENGINE_TEST(a_session_edits_a_chain_as_deep_as_a_scene_can_be)
{
	// 100,000 entities, the scene's limit, each the child of the one before. Every step below walks the whole chain.
	const std::size_t depth = Scene::max_entities;
	const auto folder = scratch("chain");
	write_file(folder / "chain.scene", chain_scene(depth));
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	ENGINE_REQUIRE(s.load(folder / "chain.scene"));
	ENGINE_CHECK_EQ(s.scene().size(), depth);
	const EntityId deepest = depth;
	const auto drawn = s.drawn_world(deepest);
	ENGINE_REQUIRE(drawn.has_value());
	const double deepest_y = drawn->matrix[13];
	ENGINE_CHECK_NEAR(deepest_y, double(depth), 1e-6);
	// Hiding the root hides all of it; showing it shows all of it.
	s.set_hidden(1, true);
	ENGINE_CHECK_EQ(s.view_state().hidden.size(), depth);
	s.set_hidden(1, false);
	ENGINE_CHECK(s.view_state().hidden.empty());
	// All selected: one root, and a copy of the selection is the whole scene.
	s.select_all();
	const auto roots = s.selection_roots();
	ENGINE_CHECK((roots == std::vector<EntityId>{1}));
	const auto copied = s.copy_selection();
	ENGINE_REQUIRE(copied);
	std::istringstream copied_text(copied.value());
	const auto copied_scene = read_scene(copied_text);
	ENGINE_REQUIRE(copied_scene);
	ENGINE_CHECK_EQ(copied_scene.value().entities.size(), depth);
	// The deepest one to the root, keeping where it is, then back.
	s.select(deepest);
	ENGINE_CHECK((s.selection_roots() == std::vector<EntityId>{deepest}));
	ENGINE_REQUIRE(s.reparent(deepest, 0));
	ENGINE_CHECK_EQ(s.scene().parent_of(deepest).value_or(1), EntityId(0));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(s.scene().parent_of(deepest).value_or(0), deepest - 1);
	// A link under itself is refused.
	ENGINE_CHECK(!s.reparent(1, deepest));
	// Saved, loaded and saved again: the same bytes.
	ENGINE_REQUIRE(s.save(folder / "saved.scene"));
	ENGINE_REQUIRE(s.load(folder / "saved.scene"));
	ENGINE_REQUIRE(s.save(folder / "saved again.scene"));
	const auto saved = read_file(folder / "saved.scene"), saved_again = read_file(folder / "saved again.scene");
	ENGINE_CHECK(!saved.empty());
	ENGINE_CHECK(saved == saved_again);
	// Deleting the root takes the whole chain, as one step; undo brings all of it back.
	s.select(1);
	ENGINE_REQUIRE(s.delete_selection());
	ENGINE_CHECK_EQ(s.scene().size(), std::size_t(0));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(s.scene().size(), depth);
	const auto restored = s.drawn_world(deepest);
	ENGINE_REQUIRE(restored.has_value());
	const double restored_y = restored->matrix[13];
	ENGINE_CHECK_NEAR(restored_y, double(depth), 1e-6);
	fs::remove_all(folder);
}

ENGINE_TEST(the_hierarchy_search_finds_the_rows_above_every_match_in_one_pass)
{
	// The Scene Hierarchy's search keeps every match and the rows that lead to it. On a chain a million deep with every
	// link matching, walking up from each to the root took about 5e11 steps; each walk now stops where an earlier one
	// passed, so every link is looked up at most once.
	constexpr EntityId depth = 1000000;
	std::size_t lookups = 0;
	const auto up = [&](EntityId at) {
		++lookups;
		return at > 1 ? at - 1 : EntityId(0);
	};
	std::set<EntityId> passes;
	for (EntityId id = 1; id <= depth; ++id) add_with_ancestors(passes, id, up);
	ENGINE_CHECK_EQ(passes.size(), std::size_t(depth));
	ENGINE_CHECK(lookups <= std::size_t(depth));
	// Only the deepest matching: the whole chain above it, walked once; another match below the first walk adds nothing.
	passes.clear();
	lookups = 0;
	add_with_ancestors(passes, depth, up);
	ENGINE_CHECK_EQ(passes.size(), std::size_t(depth));
	add_with_ancestors(passes, depth / 2, up);
	ENGINE_CHECK_EQ(passes.size(), std::size_t(depth));
	ENGINE_CHECK_EQ(lookups, std::size_t(depth));
	// A match whose parent is not in the tree (up gives 0): itself only.
	std::set<EntityId> alone;
	add_with_ancestors(alone, 7, [](EntityId) { return EntityId(0); });
	ENGINE_CHECK((alone == std::set<EntityId>{7}));
}

ENGINE_TEST(subtrees_topmost_and_mcp_deletes_on_a_deep_chain_cost_the_chain)
{
	// The Inspector's Parent list (which entities would make a cycle) and MCP's entity_delete (which ids the others go
	// with) walked up from every entity or id: entities or ids times depth, a frozen editor on a deep chain. Both now go
	// down once (with_descendants, topmost).
	const std::size_t depth = 50000;
	const auto folder = scratch("chain_delete");
	write_file(folder / "chain.scene", chain_scene(depth));
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	ENGINE_REQUIRE(s.load(folder / "chain.scene"));
	const auto started = std::chrono::steady_clock::now();
	ENGINE_CHECK_EQ(with_descendants(s.scene(), {1}).size(), depth);
	ENGINE_CHECK_EQ(with_descendants(s.scene(), {EntityId(depth - 9)}).size(), std::size_t(10));
	std::set<EntityId> every;
	for (EntityId id = 1; id <= EntityId(depth); ++id) every.insert(id);
	ENGINE_CHECK((topmost(s.scene(), every) == std::vector<EntityId>{1}));
	ENGINE_CHECK((topmost(s.scene(), {5, 70, EntityId(depth)}) == std::vector<EntityId>{5}));
	// Every id of the chain deleted through MCP: one delete, of the root, as one step.
	RemoteHost host;
	RemoteTools tools(s, host);
	remote::Json ids = remote::Json::array();
	for (const auto id : every) ids.push(std::uint64_t(id));
	const auto result = tools.call("entity_delete", remote::Json::object({{"ids", std::move(ids)}}));
	ENGINE_REQUIRE(result.content.size() == 1);
	if (result.is_error) engine::test::report_failure(__FILE__, __LINE__, result.content[0].text);
	ENGINE_REQUIRE(!result.is_error);
	ENGINE_CHECK(result.content[0].text.find("\"deleted\":[1]") != std::string::npos);
	ENGINE_CHECK_EQ(s.scene().size(), std::size_t(0));
	ENGINE_REQUIRE(s.undo());
	ENGINE_CHECK_EQ(s.scene().size(), depth);
	const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
	std::printf("subtrees, topmost and an MCP delete of a chain %zu deep: %.2f s\n", depth, seconds);
	ENGINE_CHECK(seconds < 60.0);
	fs::remove_all(folder);
}

#if defined(ENGINE_EDITOR_EXE) && defined(GAMEENGINE_TEST_SAMPLES_DIR)
namespace {
// engine_editor.exe --hidden --perf-run: draws the scene for 120 frames while editing (every panel, the Scene Hierarchy
// among them), then plays it for `seconds`, then quits. The perf log's fields, or none if it wrote no log.
struct PerfRun {
	engine::test::ChildRun run;
	std::map<std::string, std::string> fields;
};
PerfRun perf_run(const fs::path &folder, const fs::path &scene, const char *seconds, const std::vector<std::wstring> &more = {})
{
	const auto config = folder / "cfg";
	fs::create_directories(config);
	const auto log = folder / "perf.txt";
	PerfRun result;
	std::vector<std::wstring> arguments{L"--hidden", L"--config-dir", config.wstring(), L"--scene", scene.wstring(), L"--perf-log", log.wstring(), L"--perf-run",
		std::wstring(seconds, seconds + std::char_traits<char>::length(seconds))};
	arguments.insert(arguments.end(), more.begin(), more.end());
	result.run = engine::test::run_child(fs::path(ENGINE_EDITOR_EXE).wstring(), arguments, {}, {}, 240000);
	std::istringstream lines(read_file(log));
	for (std::string line; std::getline(lines, line);) {
		if (!line.empty() && line.back() == '\r') line.pop_back(); // The log is a text-mode stream: CRLF.
		const auto space = line.find(' ');
		if (space != std::string::npos) result.fields[line.substr(0, space)] = line.substr(space + 1);
	}
	return result;
}
} // namespace

ENGINE_TEST(the_hidden_editor_draws_a_hierarchy_5000_deep)
{
	// The Scene Hierarchy drew itself recursively and overflowed the stack at about 600 deep (exit 0xC00000FD).
	const auto folder = scratch("hidden_chain");
	write_file(folder / "Game.project", "ENGINE_PROJECT 1\nname \"Chain\"\nstart_scene \"chain.scene\"\n");
	write_file(folder / "chain.scene", chain_scene(5000));
	const auto result = perf_run(folder, folder / "chain.scene", "1");
	ENGINE_REQUIRE(result.run.started);
	ENGINE_CHECK(!result.run.timed_out);
	if (result.run.exit_code != 0) engine::test::report_failure(__FILE__, __LINE__, "The editor exited with " + std::to_string(result.run.exit_code) + ": " + result.run.err);
	ENGINE_CHECK_EQ(result.run.exit_code, DWORD(0));
	ENGINE_CHECK(result.fields.contains("ticks"));
	// The editor drew frames, the Hierarchy's chain among them, not only the first.
	const auto frames = result.fields.find("frames_drawn");
	ENGINE_REQUIRE(frames != result.fields.end());
	ENGINE_CHECK(std::stoull(frames->second) > 1);
	fs::remove_all(folder);
}

ENGINE_TEST(a_timed_editing_run_drags_and_times_the_panels)
{
	// Milestone 12, slice 0: --perf-edit stays in editing, with Quick Open open and an entity dragged every frame, and the
	// log says where the time went. The scene file is left alone; a Play run has the start of Play instead.
	const auto folder = scratch("perf_edit");
	write_file(folder / "Game.project", "ENGINE_PROJECT 1\nname \"Edit\"\nstart_scene \"chain.scene\"\n");
	const auto text = chain_scene(50);
	write_file(folder / "chain.scene", text);
	const auto edited = perf_run(folder, folder / "chain.scene", "1", {L"--perf-edit", L"--perf-drag", L"Link 1", L"--run", L"Palette.QuickOpen"});
	ENGINE_REQUIRE(edited.run.started);
	if (edited.run.exit_code != 0) engine::test::report_failure(__FILE__, __LINE__, "The editor exited with " + std::to_string(edited.run.exit_code) + ": " + edited.run.err);
	for (const char *key : {"session_frame_physics_ms_mean", "session_frame_extract_ms_mean", "session_frame_ms_mean", "panel_hierarchy_ms_mean", "panel_viewport_ms_mean",
			"panel_picker_ms_mean", "panel_asset_browser_ms_mean", "title_ms_mean", "drag_updates", "drag_update_ms_mean", "drag_begin_ms", "drag_release_ms", "select_ms", "pick_ms_mean"})
		if (!edited.fields.contains(key)) engine::test::report_failure(__FILE__, __LINE__, std::string("the perf log has no ") + key);
	ENGINE_CHECK(!edited.fields.contains("play_start_ms"));
	ENGINE_REQUIRE(edited.fields.contains("ticks"));
	ENGINE_CHECK_EQ(edited.fields.at("ticks"), std::string("0"));
	ENGINE_CHECK_EQ(read_file(folder / "chain.scene"), text);
	const auto played = perf_run(folder, folder / "chain.scene", "1");
	ENGINE_REQUIRE(played.run.started);
	ENGINE_CHECK(played.fields.contains("play_start_ms"));
	ENGINE_CHECK(played.fields.contains("play_first_frame_ms"));
	ENGINE_CHECK(!played.fields.contains("drag_updates"));
	// Quick Open was open: drawing it takes many times what looking at whether it is open does, as the Play run did.
	ENGINE_REQUIRE(edited.fields.contains("panel_picker_ms_mean") && played.fields.contains("panel_picker_ms_mean"));
	const double picker_open = std::stod(edited.fields.at("panel_picker_ms_mean")), picker_closed = std::stod(played.fields.at("panel_picker_ms_mean"));
	if (!(picker_open > 5 * picker_closed))
		engine::test::report_failure(__FILE__, __LINE__, "Quick Open does not seem open: " + std::to_string(picker_open) + " ms a frame against " + std::to_string(picker_closed) + " closed");
	// A command that cannot run stops the run instead of leaving a log of something else.
	const auto mistaken = perf_run(folder, folder / "chain.scene", "1", {L"--perf-edit", L"--run", L"Palette.NoSuchThing"});
	ENGINE_CHECK_EQ(mistaken.run.exit_code, DWORD(1));
	ENGINE_CHECK(mistaken.run.err.find("Palette.NoSuchThing") != std::string::npos);
	const auto refused = perf_run(folder, folder / "chain.scene", "1", {L"--perf-drag", L"Link 1"});
	ENGINE_CHECK_EQ(refused.run.exit_code, DWORD(1));
	fs::remove_all(folder);
}

// Milestone 13, slice 1b: a timed run records what scripts cost only when asked, so its times compare with older ones.
ENGINE_TEST(a_timed_run_records_script_costs_only_when_asked)
{
	const auto folder = scratch("perf_scripts");
	const auto scene = fs::path(GAMEENGINE_TEST_SAMPLES_DIR) / "PhysicsShooter" / "physics_shooter.scene";
	const auto plain = perf_run(folder, scene, "1");
	ENGINE_REQUIRE(plain.run.started);
	if (plain.run.exit_code != 0) engine::test::report_failure(__FILE__, __LINE__, "The editor exited with " + std::to_string(plain.run.exit_code) + ": " + plain.run.err);
	ENGINE_REQUIRE(plain.fields.contains("script_instances"));
	ENGINE_CHECK(plain.fields.at("script_instances") != "0");
	ENGINE_CHECK(!plain.fields.contains("script_costs_ticks") && !plain.fields.contains("script_cost"));
	const auto recorded = perf_run(folder, scene, "1", {L"--perf-scripts"});
	ENGINE_REQUIRE(recorded.run.started);
	ENGINE_CHECK_EQ(recorded.run.exit_code, DWORD(0));
	ENGINE_REQUIRE(recorded.fields.contains("script_costs_ticks"));
	ENGINE_CHECK_EQ(recorded.fields.at("script_costs_ticks"), recorded.fields.at("ticks"));
	ENGINE_CHECK_EQ(recorded.fields.at("script_costs_scene"), std::string("physics_shooter.scene"));
	ENGINE_CHECK(recorded.fields.contains("script_cost") && recorded.fields.contains("script_instance_cost"));
	// Slice 1c: with the Script Performance panel open, what it takes is in the log, and closed it is not.
	const auto panel = perf_run(folder, scene, "1", {L"--perf-scripts", L"--run", L"Window.ScriptPerformance"});
	ENGINE_CHECK_EQ(panel.run.exit_code, DWORD(0));
	for (const char *key : {"panel_script_performance_ms_mean", "panel_script_performance_refreshes", "panel_script_performance_refresh_ms_mean", "panel_script_performance_ms_max", "panel_script_performance_view", "panel_script_performance_frames_over_half_ms", "panel_script_performance_rows"})
		if (!panel.fields.contains(key)) engine::test::report_failure(__FILE__, __LINE__, std::string("the perf log has no ") + key);
	ENGINE_REQUIRE(panel.fields.contains("panel_script_performance_rows"));
	ENGINE_CHECK(std::stoi(panel.fields.at("panel_script_performance_rows")) > 3); // Scripts, not only the parts.
	ENGINE_CHECK(std::stoi(panel.fields.at("panel_script_performance_refreshes")) <= 6); // Not every frame.
	ENGINE_CHECK(!recorded.fields.contains("panel_script_performance_rows"));
	const auto last = perf_run(folder, scene, "1", {L"--perf-scripts", L"--run", L"Window.ScriptPerformance", L"--run", L"Window.ScriptPerformanceRecent"});
	ENGINE_CHECK_EQ(last.run.exit_code, DWORD(0));
	ENGINE_CHECK_EQ(panel.fields.at("panel_script_performance_view"), std::string("whole_run"));
	ENGINE_REQUIRE(last.fields.contains("panel_script_performance_view"));
	ENGINE_CHECK_EQ(last.fields.at("panel_script_performance_view"), std::string("last_seconds"));
	const auto mistaken = perf_run(folder, scene, "1", {L"--run", L"Window.NoSuchPanel"});
	ENGINE_CHECK_EQ(mistaken.run.exit_code, DWORD(1));
	const auto refused = perf_run(folder, scene, "1", {L"--perf-edit", L"--perf-scripts"});
	ENGINE_CHECK_EQ(refused.run.exit_code, DWORD(1));
	ENGINE_CHECK(refused.run.err.find("--perf-scripts needs --perf-run") != std::string::npos);
	fs::remove_all(folder);
}

// Milestone 13, slice 2c: the real panel, in a window never shown, lists the findings of the script it opens and marks its
// rows; and --package, with no window at all, prints them and packages the game. What they say is tested without either.
ENGINE_TEST(the_hidden_editor_lists_a_scripts_findings_and_package_prints_them)
{
	const auto folder = scratch("script_findings");
	write_file(folder / "Game.project", "ENGINE_PROJECT 1\nname \"Slip\"\nstart_scene \"main.scene\"\n");
	write_file(folder / "main.scene", "ENGINE_SCENE 8 2 1\nENTITY 1 0 \"Gate\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 1\nSCRIPT 1 00000000000000aa \"Scripts/Gate.lua\" 0\n");
	fs::create_directories(folder / "Assets" / "Scripts");
	write_file(folder / "Assets" / "Scripts" / "Gate.lua", "local Gate = {}\nfunction Gate:tick(dt)\n\tengine.gmae.win()\nend\nreturn Gate\n");
	write_file(folder / "Assets" / "Scripts" / "Gate.lua.meta", "version = 1\nid = 00000000000000aa\n");
	const auto capture = [&](const std::wstring &script) {
		const auto map = folder / "map.txt";
		fs::remove(map);
		const auto run = engine::test::run_child(fs::path(ENGINE_EDITOR_EXE).wstring(), {L"--hidden", L"--config-dir", (folder / "cfg").wstring(), L"--scene", (folder / "main.scene").wstring(),
			L"--open-script", script, L"--ui-map", map.wstring(), L"--screenshot", (folder / "shot.ppm").wstring(), L"--screenshot-frame", L"240"}, {}, {}, 120000);
		ENGINE_REQUIRE(run.started);
		ENGINE_CHECK_EQ(run.exit_code, DWORD(0));
		return std::pair{read_file(map), run.err};
	};
	const auto [marks, err] = capture(L"Scripts/Gate.lua:3");
	ENGINE_CHECK(err.empty());
	for (const char *mark : {"Script.Text", "Script.Findings", "Script.Finding.0"})
		if (marks.find(mark) == std::string::npos) engine::test::report_failure(__FILE__, __LINE__, std::string("the panel has no ") + mark + ":\n" + marks);
	ENGINE_CHECK(marks.find("Script.Finding.1") == std::string::npos);
	const auto [none, missing] = capture(L"Scripts/Gone.lua");
	ENGINE_CHECK(missing.find("--open-script") != std::string::npos && missing.find("/Game/Scripts/Gone.lua") != std::string::npos);
	ENGINE_CHECK(none.find("Script.Findings") == std::string::npos);

	const auto packaged = engine::test::run_child(fs::path(ENGINE_EDITOR_EXE).wstring(), {L"--package", folder.wstring(), (folder / "out").wstring()}, {}, {}, 120000);
	ENGINE_REQUIRE(packaged.started);
	if (packaged.err.find("not beside the editor") == std::string::npos) { // The player is built with everything, not with this test.
		if (packaged.exit_code != 0) engine::test::report_failure(__FILE__, __LINE__, "--package exited with " + std::to_string(packaged.exit_code) + ": " + packaged.err);
		ENGINE_CHECK(fs::exists(folder / "out" / "Slip.exe"));
	}
	ENGINE_CHECK(packaged.out.find("warning: Scripts/Gate.lua:3:9: ") != std::string::npos);
	ENGINE_CHECK(packaged.out.find("did you mean 'game'?") != std::string::npos);
	fs::remove_all(folder);
}

ENGINE_TEST(the_hidden_editor_draws_a_deep_chain_in_folders_nested_deep)
{
	// The editor's folders (its view state, never content) drew themselves recursively too. 1,000 folders each in the one
	// before, a 2,000-deep chain filed in the innermost, and a folder named twice in the file (drawn once, never looping).
	const auto folder = scratch("hidden_folders");
	write_file(folder / "Game.project", "ENGINE_PROJECT 1\nname \"Folders\"\nstart_scene \"chain.scene\"\n");
	write_file(folder / "chain.scene", chain_scene(2000));
	constexpr int folders = 1000;
	std::string view = "EDITORVIEW 1\nNEXTFOLDER " + std::to_string(folders + 1) + "\n";
	for (int f = 1; f <= folders; ++f) view += "FOLDER " + std::to_string(f) + " " + std::to_string(f - 1) + " Folder " + std::to_string(f) + "\n";
	view += "FOLDER 2 1 Folder 2 again\n";
	view += "MEMBER 1 " + std::to_string(folders) + "\n";
	write_file(folder / "chain.scene.editor", view);
	const auto result = perf_run(folder, folder / "chain.scene", "1");
	ENGINE_REQUIRE(result.run.started);
	ENGINE_CHECK(!result.run.timed_out);
	if (result.run.exit_code != 0) engine::test::report_failure(__FILE__, __LINE__, "The editor exited with " + std::to_string(result.run.exit_code) + ": " + result.run.err);
	ENGINE_CHECK_EQ(result.run.exit_code, DWORD(0));
	const auto frames = result.fields.find("frames_drawn");
	ENGINE_REQUIRE(frames != result.fields.end());
	ENGINE_CHECK(std::stoull(frames->second) > 1);
	fs::remove_all(folder);
}

ENGINE_TEST(the_hidden_editor_draws_only_the_rows_in_sight)
{
	// Milestone 12, slice 1a: the Scene Hierarchy and Quick Open draw the rows in sight. RowAt.<n> is still a row's place in
	// tree order, and Picker.Item.<n> its place in the ranked list, one under the other.
	const auto folder = scratch("rows_in_sight");
	write_file(folder / "Game.project", "ENGINE_PROJECT 1\nname \"Rows\"\nstart_scene \"rows.scene\"\n");
	constexpr int count = 3000; // Every third one a root, the next two under it.
	std::string text = "ENGINE_SCENE 8 3001 3000\n";
	for (int id = 1; id <= count; ++id)
		text += "ENTITY " + std::to_string(id) + " " + std::to_string(id % 3 == 1 ? 0 : id - 1) + " \"Piece " + std::to_string(id - 1) + "\" 0 1 0 0 0 0 1 1 1 1\n";
	write_file(folder / "rows.scene", text + "COMPONENTS 0\n");
	const auto map = folder / "map.txt";
	const auto result = perf_run(folder, folder / "rows.scene", "1", {L"--perf-edit", L"--ui-map", map.wstring(), L"--run", L"Palette.QuickOpen"});
	ENGINE_REQUIRE(result.run.started);
	if (result.run.exit_code != 0) engine::test::report_failure(__FILE__, __LINE__, "The editor exited with " + std::to_string(result.run.exit_code) + ": " + result.run.err);
	std::map<std::string, std::array<double, 4>> marks;
	std::istringstream lines(read_file(map));
	for (std::string line; std::getline(lines, line);) {
		const auto tab = line.find('\t');
		if (tab == std::string::npos) continue;
		std::istringstream numbers(line.substr(tab + 1));
		auto &r = marks[line.substr(0, tab)];
		numbers >> r[0] >> r[1] >> r[2] >> r[3];
	}
	const auto check_rows = [&](const std::string &prefix, const std::function<void(int, const std::array<double, 4> &)> &each) {
		int shown = 0;
		double step = 0;
		for (int n = 0; marks.contains(prefix + std::to_string(n)); ++n, ++shown) {
			const auto &at = marks.at(prefix + std::to_string(n));
			if (n > 0) {
				const double down = at[1] - marks.at(prefix + std::to_string(n - 1))[1];
				if (n == 1) step = down;
				ENGINE_CHECK_NEAR(down, step, 0.01);
			}
			each(n, at);
		}
		std::printf("%s0 to %d in sight\n", prefix.c_str(), shown - 1);
		ENGINE_CHECK(shown > 5);
		ENGINE_CHECK(shown < 200);
		ENGINE_CHECK(step > 5);
		std::size_t all = 0;
		for (const auto &[name, r] : marks) all += name.starts_with(prefix);
		ENGINE_CHECK_EQ(all, std::size_t(shown)); // From the top down without a gap, and no other.
	};
	check_rows("RowAt.", [&](int n, const std::array<double, 4> &at) {
		const auto named = marks.find("Row.Piece " + std::to_string(n));
		ENGINE_REQUIRE(named != marks.end());
		ENGINE_CHECK_NEAR(named->second[1], at[1], 0.01);
	});
	check_rows("Picker.Item.", [](int, const std::array<double, 4> &) {});
	fs::remove_all(folder);
}

ENGINE_TEST(the_hidden_editor_scrolls_its_hierarchy_to_a_far_row_being_renamed)
{
	// Milestone 12, slice 1a: renaming asks for the keyboard on a row far out of sight, which the list has to draw for that;
	// the panel then scrolls to it. RowAt.<n> is the row's place in the tree there too, not its place on the screen. The
	// entity is a grandchild, so the rows are indented.
	const auto folder = scratch("far_row");
	write_file(folder / "Game.project", "ENGINE_PROJECT 1\nname \"Far\"\nstart_scene \"rows.scene\"\n");
	std::string text = "ENGINE_SCENE 8 3001 3000\n"; // Every third one a root, the next two under it.
	for (int id = 1; id <= 3000; ++id)
		text += "ENTITY " + std::to_string(id) + " " + std::to_string(id % 3 == 1 ? 0 : id - 1) + " \"Piece " + std::to_string(id - 1) + "\" 0 1 0 0 0 0 1 1 1 1\n";
	write_file(folder / "rows.scene", text + "COMPONENTS 0\n");
	const auto map = folder / "map.txt";
	const auto result = perf_run(folder, folder / "rows.scene", "1", {L"--perf-edit", L"--ui-map", map.wstring(), L"--select", L"Piece 2000", L"--run", L"Edit.Rename"});
	ENGINE_REQUIRE(result.run.started);
	if (result.run.exit_code != 0) engine::test::report_failure(__FILE__, __LINE__, "The editor exited with " + std::to_string(result.run.exit_code) + ": " + result.run.err);
	std::map<int, double> rows; // Place in the tree: how far down the screen.
	std::map<std::string, double> names;
	bool field = false;
	std::istringstream lines(read_file(map));
	for (std::string line; std::getline(lines, line);) {
		const auto tab = line.find('\t');
		if (tab == std::string::npos) continue;
		const auto name = line.substr(0, tab);
		std::istringstream numbers(line.substr(tab + 1));
		double left = 0, top = 0;
		numbers >> left >> top;
		if (name.starts_with("RowAt.")) rows[std::stoi(name.substr(6))] = top;
		if (name.starts_with("Row.Piece ")) names[name.substr(4)] = top;
		field = field || name == "Rename.Field";
	}
	ENGINE_CHECK(field);
	ENGINE_REQUIRE(rows.contains(2000));
	std::printf("%zu rows in sight, from RowAt.%d to RowAt.%d\n", rows.size(), rows.begin()->first, rows.rbegin()->first);
	ENGINE_CHECK(rows.size() > 5);
	ENGINE_CHECK(rows.size() < 200);
	ENGINE_CHECK_EQ(rows.size(), names.size());
	ENGINE_CHECK(rows.begin()->first > 1000); // Scrolled: the top is out of sight.
	const int span = rows.rbegin()->first - rows.begin()->first + 1;
	ENGINE_CHECK_EQ(std::size_t(span), rows.size()); // Without a gap.
	double step = 0;
	for (auto at = rows.begin(), next = std::next(at); next != rows.end(); ++at, ++next) {
		const double down = next->second - at->second;
		if (step == 0) step = down;
		ENGINE_CHECK_NEAR(down, step, 0.01);
	}
	ENGINE_CHECK(step > 5);
	for (const auto &[place, top] : rows) {
		const auto named = names.find("Piece " + std::to_string(place));
		ENGINE_REQUIRE(named != names.end());
		ENGINE_CHECK_NEAR(named->second, top, 0.01);
	}
	fs::remove_all(folder);
}

ENGINE_TEST(the_hidden_editor_says_when_far_colliders_are_left_out)
{
	// Over 2,000 colliders, only those near the camera and the selection's are outlined, and the viewport says so.
	const auto folder = scratch("colliders_note");
	write_file(folder / "Game.project", "ENGINE_PROJECT 1\nname \"Note\"\nstart_scene \"many.scene\"\n");
	for (const int count : {2000, 2001}) {
		std::string text = "ENGINE_SCENE 8 " + std::to_string(count + 1) + " " + std::to_string(count) + "\n", components;
		for (int id = 1; id <= count; ++id) {
			text += "ENTITY " + std::to_string(id) + " 0 \"Box\" " + std::to_string(id * 2) + " 0 0 0 0 0 1 1 1 1\n";
			components += "COLLIDER " + std::to_string(id) + " box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 1 18446744073709551615\n";
		}
		write_file(folder / "many.scene", text + "COMPONENTS " + std::to_string(count) + "\n" + components);
		const auto map = folder / "map.txt";
		const auto result = perf_run(folder, folder / "many.scene", "1", {L"--perf-edit", L"--ui-map", map.wstring()});
		ENGINE_REQUIRE(result.run.started);
		if (result.run.exit_code != 0) engine::test::report_failure(__FILE__, __LINE__, "The editor exited with " + std::to_string(result.run.exit_code) + ": " + result.run.err);
		const auto marks = read_file(map);
		ENGINE_CHECK(!marks.empty());
		ENGINE_CHECK_EQ(marks.find("Viewport.CollidersNote\t") != std::string::npos, count > 2000);
	}
	fs::remove_all(folder);
}

ENGINE_TEST(the_hidden_editor_draws_2400_animated_mannequins)
{
	// Each animated Mannequin adds about 3.4 KB of bones to Filament's command stream every frame. 2,400 of them are 8.2 MB
	// a frame, more than the whole 6 MiB ring: before the renderer handed the stream over in parts, every such run
	// aborted on its second frame ("Backend CommandStream overflow", exit 3).
	const auto folder = scratch("hidden_mannequins");
	const fs::path models = fs::path(GAMEENGINE_TEST_SAMPLES_DIR) / "PhysicsShooter" / "Assets" / "models";
	fs::create_directories(folder / "Assets" / "models");
	for (const char *file : {"Mannequin.glb", "Mannequin.glb.meta"}) fs::copy_file(models / file, folder / "Assets" / "models" / file);
	write_file(folder / "Game.project", "ENGINE_PROJECT 1\nname \"Mannequins\"\nstart_scene \"walkers.scene\"\n");
	constexpr int count = 2400, side = 49;
	std::string entities, components;
	entities += "ENTITY 1 0 \"Sun\" 0 50 0 -0.42261826 0 0 0.90630779 1 1 1\n";
	components += "LIGHT 1 directional 1 0.95 0.86 85000 10 25 35 1\n";
	entities += "ENTITY 2 0 \"Camera\" 0 45 70 -0.30070580 0 0 0.95371695 1 1 1\n";
	components += "CAMERA 2 68 0.1 1000 1\n";
	for (int k = 0; k < count; ++k) {
		const int id = k + 3;
		entities += "ENTITY " + std::to_string(id) + " 0 \"Walker " + std::to_string(k) + "\" " + std::to_string(-side + (k / side) * 2) + " 0 " +
			std::to_string(-side + (k % side) * 2) + " 0 0 0 1 1 1 1\n";
		components += "MESH " + std::to_string(id) + " cube 1 1 1 0.65 0 3587bebaf186dc15 \"models/Mannequin.glb\" - - 1 1\n";
		components += "ANIMATOR " + std::to_string(id) + " - \"Walk_Loop\" 1 1 " + std::to_string((k % 97) / 97.0) + " 1\n";
	}
	write_file(folder / "walkers.scene", "ENGINE_SCENE 8 " + std::to_string(count + 3) + " " + std::to_string(count + 2) + "\n" + entities + "COMPONENTS " +
		std::to_string(2 + 2 * count) + "\n" + components);
	const auto result = perf_run(folder, folder / "walkers.scene", "2");
	ENGINE_REQUIRE(result.run.started);
	ENGINE_CHECK(!result.run.timed_out);
	if (result.run.exit_code != 0) engine::test::report_failure(__FILE__, __LINE__, "The editor exited with " + std::to_string(result.run.exit_code) + ": " + result.run.err);
	ENGINE_CHECK_EQ(result.run.exit_code, DWORD(0));
	ENGINE_CHECK(result.run.err.find("CommandStream overflow") == std::string::npos);
	ENGINE_CHECK(result.run.out.find("CommandStream overflow") == std::string::npos);
	const auto skinned = result.fields.find("skinned_objects_peak");
	ENGINE_REQUIRE(skinned != result.fields.end());
	ENGINE_CHECK_EQ(skinned->second, std::to_string(count));
	const auto frames = result.fields.find("frames_drawn");
	ENGINE_REQUIRE(frames != result.fields.end());
	ENGINE_CHECK(std::stoull(frames->second) > 1);
	// 8.2 MB of bones a frame, handed over in parts of at most 1 MiB: several early hand-overs in a frame, which the
	// renderer also says once as an issue.
	const auto flushes = result.fields.find("command_stream_flushes_peak");
	ENGINE_REQUIRE(flushes != result.fields.end());
	ENGINE_CHECK(std::stoull(flushes->second) >= 4);
	fs::remove_all(folder);
}
#endif

// Milestone 12, fix F5 (LIMITS.md issue 12): Undo History keeps 128 scene changes. Dropping the oldest is no longer
// silent: the bus counts what it dropped, and the session warns once (the Message Log shows it), again only after the
// history is reset.
ENGINE_TEST(undo_history_warns_once_when_its_oldest_step_drops)
{
	{
		Scene scene;
		commands::CommandBus bus{scene, 3};
		const commands::Context context{"test", 3};
		for (int i = 0; i < 5; ++i)
			ENGINE_REQUIRE(bus.execute(context, bus.revision(), commands::Command(commands::CreateEntity{"E"})));
		ENGINE_CHECK_EQ(bus.history_limit(), std::size_t(3));
		ENGINE_CHECK_EQ(bus.undo_size(), std::size_t(3));
		ENGINE_CHECK_EQ(bus.dropped(), std::uint64_t(2));
	}
	EditorSession s;
	ENGINE_CHECK_EQ(s.commands().history_limit(), std::size_t(128));
	ENGINE_CHECK(s.take_warnings().empty());
	for (int i = 0; i < 128; ++i) ENGINE_REQUIRE(s.create("Box " + std::to_string(i)));
	ENGINE_CHECK(s.take_warnings().empty());
	ENGINE_CHECK_EQ(s.history_position(), std::size_t(128));
	const std::string oldest = s.history_names().front();
	ENGINE_REQUIRE(s.create("Box 128"));
	auto warnings = s.take_warnings();
	ENGINE_REQUIRE(warnings.size() == 1);
	ENGINE_CHECK_EQ(warnings[0], "Undo History keeps the newest 128 scene changes: \"" + oldest +
		"\" can no longer be undone, and each older change drops out the same way from now on");
	ENGINE_CHECK_EQ(s.history_position(), std::size_t(128));
	ENGINE_CHECK_EQ(s.commands().dropped(), std::uint64_t(1));
	for (int i = 0; i < 10; ++i) ENGINE_REQUIRE(s.create("More"));
	ENGINE_CHECK(s.take_warnings().empty());
	ENGINE_CHECK_EQ(s.commands().dropped(), std::uint64_t(11));
	// A history started again says it again when it next fills.
	ENGINE_REQUIRE(s.reset_history());
	for (int i = 0; i < 128; ++i) ENGINE_REQUIRE(s.create("Again"));
	ENGINE_CHECK(s.take_warnings().empty());
	ENGINE_REQUIRE(s.create("Again"));
	ENGINE_CHECK_EQ(s.take_warnings().size(), std::size_t(1));
}

// Material, effect and clip event edits keep their own 128 undo steps beside the scene's: the first of a kind to drop
// says so too, once per kind (review of fix F5).
ENGINE_TEST(undo_history_warns_once_when_its_oldest_material_edit_drops)
{
	const auto folder = scratch("undo_materials");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	const auto material = s.create_material("Steel");
	ENGINE_REQUIRE(material);
	(void)s.take_warnings();
	assets::MaterialData data;
	for (int i = 1; i <= 128; ++i) {
		data.metallic = i / 256.0;
		ENGINE_REQUIRE(s.save_material(material.value(), data));
	}
	ENGINE_CHECK(s.take_warnings().empty());
	ENGINE_CHECK_EQ(s.history_position(), std::size_t(128));
	data.metallic = 0.75;
	ENGINE_REQUIRE(s.save_material(material.value(), data));
	auto warnings = s.take_warnings();
	ENGINE_REQUIRE(warnings.size() == 1);
	ENGINE_CHECK_EQ(warnings[0], std::string("Undo History keeps the newest 128 material edits: \"Edit Material Steel\" can no longer be undone, "
		"and each older change drops out the same way from now on"));
	ENGINE_CHECK_EQ(s.history_position(), std::size_t(128));
	data.metallic = 0.8;
	ENGINE_REQUIRE(s.save_material(material.value(), data));
	ENGINE_CHECK(s.take_warnings().empty());
	// Scene changes are their own kind: their first drop is still said.
	for (int i = 0; i < 128; ++i) ENGINE_REQUIRE(s.create("Box"));
	ENGINE_CHECK(s.take_warnings().empty());
	ENGINE_REQUIRE(s.create("Box"));
	warnings = s.take_warnings();
	ENGINE_REQUIRE(warnings.size() == 1);
	ENGINE_CHECK(warnings[0].starts_with("Undo History keeps the newest 128 scene changes: "));
	fs::remove_all(folder);
}

// The run's warnings reach the session's (and so the Message Log and MCP's log_read), each once, prefixed "Game: ".
ENGINE_TEST(a_run_s_warnings_reach_the_editor_once)
{
	const auto folder = scratch("run_warnings");
	write_file(folder / "horde.scene",
		"ENGINE_SCENE 8 4 3\n"
		"ENTITY 1 0 \"Rules\" 0 0 0 0 0 0 1 1 1 1\n"
		"ENTITY 2 0 \"Floor\" 0 -0.5 0 0 0 0 1 1 1 1\n"
		"ENTITY 3 0 \"Spawner\" 0 0 -10 0 0 0 1 1 1 1\n"
		"COMPONENTS 3\n"
		"COLLIDER 2 box 0 0 0 0 0 0 1 30 0.5 30 0.5 0.5 1 0.5 0 0 0 1 18446744073709551615\n"
		"BEHAVIOR 1 game_mode 1 time_limit 90\n"
		"BEHAVIOR 3 horde_spawner 3 rate 1000000 max_alive 4096 scatter 20\n");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	ENGINE_REQUIRE(s.load(folder / "horde.scene"));
	(void)s.take_warnings();
	ENGINE_REQUIRE(s.play());
	ENGINE_REQUIRE(s.game() != nullptr);
	const auto spawner = EntityId(3);
	ENGINE_CHECK_EQ(s.game()->spawn_horde(spawner, 5000), std::size_t(4096));
	s.update(runtime::PlaySession::fixed_step);
	auto warnings = s.take_warnings();
	ENGINE_REQUIRE(warnings.size() == 1);
	ENGINE_CHECK(warnings[0].starts_with("Game: Horde: a horde holds at most 4096 agents"));
	for (int i = 0; i < 5; ++i) s.update(runtime::PlaySession::fixed_step);
	ENGINE_CHECK(s.take_warnings().empty());
	ENGINE_REQUIRE(s.stop());
	ENGINE_CHECK(s.take_warnings().empty());
}
