// What a new project gives an assistant to start with (Milestone 14, slice T2): AGENTS.md, CLAUDE.md, the list of Lua
// functions with .luarc.json, and .mcp.json, from Templates/Starter for every template alike. The guide is read here as an
// assistant reads it: each command, switch, tool, path, function and word in it must exist, its examples are written to
// the files they name, and its commands are run by PowerShell as they stand there, in a project made from each template.
// No window is shown: the commands open none, and the editor of the last test is started with --hidden.
#include "engine/test/test.h"

#include <engine/editor/EditorSession.hpp>
#include <engine/editor/RemoteTools.hpp>
#include <engine/package/cook.h>
#include <engine/package/package.h>
#include <engine/remote/json.h>
#include <engine/remote/jsonrpc.h>
#include <engine/remote/tools.h>
#include <engine/runtime/project_settings.h>
#include <engine/runtime/project_templates.h>

#ifdef GAMEENGINE_HAVE_PROGRAMS
#include "child_process.h"
#endif

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <variant>
#include <vector>

using namespace engine;
using namespace engine::editor;
using remote::Json;
namespace fs = std::filesystem;

namespace {

const fs::path source = fs::path(GAMEENGINE_TEST_SOURCE_DIR);
const fs::path templates = source / "Templates";
const std::vector<std::string> template_ids{"Blank", "PhysicsShooter", "Horde", "ThirdPerson", "Room"};

bool has(const std::string &text, std::string_view part) { return text.find(part) != std::string::npos; }

void problem(const std::string &what) { engine::test::report_failure(__FILE__, __LINE__, what); }

std::string utf8(const fs::path &path)
{
	const auto text = path.generic_u8string();
	return {reinterpret_cast<const char *>(text.data()), text.size()};
}

fs::path from_utf8(const std::string &text) { return fs::path(std::u8string(text.begin(), text.end())); }

std::string file_text(const fs::path &file)
{
	std::ifstream in(file, std::ios::binary);
	if (!in) problem(utf8(file) + " cannot be read");
	std::ostringstream text;
	text << in.rdbuf();
	return text.str();
}

void write(const fs::path &file, const std::string &text)
{
	fs::create_directories(file.parent_path());
	std::ofstream(file, std::ios::binary) << text;
}

// A folder of the test's own, removed when it ends.
struct Scratch {
	fs::path folder;
	explicit Scratch(const std::string &name) : folder(fs::temp_directory_path() / from_utf8("engine-starter-" + name))
	{
		fs::remove_all(folder);
		fs::create_directories(folder);
	}
	~Scratch()
	{
		std::error_code ec;
		fs::remove_all(folder, ec);
	}
	Scratch(const Scratch &) = delete;
	Scratch &operator=(const Scratch &) = delete;
};

// The engine_mcp.exe beside this program, as the Project Browser gives it.
fs::path relay() { return package::program_folder() / "engine_mcp.exe"; }

runtime::ProjectTemplate template_named(const std::string &id)
{
	std::vector<std::string> problems;
	const auto list = runtime::find_project_templates(templates, &problems);
	ENGINE_CHECK(problems.empty()); // The Starter folder is no broken template.
	const auto found = std::ranges::find_if(list, [&](const auto &t) { return t.id == id; });
	ENGINE_REQUIRE(found != list.end());
	return *found;
}

fs::path make(const std::string &id, const fs::path &parent, const std::string &name, const fs::path &mcp = relay())
{
	const auto made = runtime::create_project_from_template(template_named(id), parent, name, mcp);
	if (!made) problem(made.error().message);
	ENGINE_REQUIRE(static_cast<bool>(made));
	return made.value();
}

struct Block {
	std::string language, text;
};

// The guide's fenced blocks, in order; `prose` is what is left.
std::vector<Block> blocks_of(const std::string &guide, std::string *prose = nullptr)
{
	std::vector<Block> blocks;
	std::istringstream lines(guide);
	std::string line;
	bool inside = false;
	while (std::getline(lines, line)) {
		if (line.starts_with("```")) {
			inside = !inside;
			if (inside) blocks.push_back({line.substr(3), {}});
		} else if (inside) {
			blocks.back().text += line + "\n";
		} else if (prose) {
			*prose += line + "\n";
		}
	}
	ENGINE_CHECK(!inside);
	return blocks;
}

// An example names its file in its first line, a comment: "# Tests/start.test", "-- Assets/Scripts/Lift.lua".
std::string example_file(const Block &block)
{
	const auto space = block.text.find(' ');
	return block.text.substr(space + 1, block.text.find('\n') - space - 1);
}

std::vector<std::string> in_backticks(const std::string &text)
{
	std::vector<std::string> out;
	for (std::size_t at = text.find('`'); at != std::string::npos;) {
		const auto end = text.find('`', at + 1);
		ENGINE_REQUIRE(end != std::string::npos);
		out.push_back(text.substr(at + 1, end - at - 1));
		at = text.find('`', end + 1);
	}
	return out;
}

// Whether a file of the project fits a pattern with one star: "*.scene" anywhere, "Tests/*.test" in that folder.
bool any_file_fits(const fs::path &project, const std::string &pattern)
{
	const auto star = pattern.find('*');
	const std::string before = pattern.substr(0, star), after = pattern.substr(star + 1);
	for (const auto &entry : fs::recursive_directory_iterator(project)) {
		const auto path = utf8(fs::relative(entry.path(), project));
		if (entry.is_regular_file() && path.starts_with(before) && path.ends_with(after)) return true;
	}
	return false;
}

// The guide's line that puts its script on an entity in a scene file, and the asset id in it.
std::string script_line(const std::string &guide)
{
	const auto at = guide.find("\n`SCRIPT ");
	ENGINE_REQUIRE(at != std::string::npos);
	return guide.substr(at + 2, guide.find('`', at + 2) - at - 2);
}

std::string script_id(const std::string &guide)
{
	std::istringstream words(script_line(guide));
	std::string id;
	words >> id >> id >> id;
	return id;
}

std::map<std::string, std::string> contents(const fs::path &folder)
{
	std::map<std::string, std::string> out;
	for (const auto &entry : fs::recursive_directory_iterator(folder))
		if (entry.is_regular_file()) out[utf8(fs::relative(entry.path(), folder))] = file_text(entry.path());
	return out;
}

} // namespace

ENGINE_TEST(a_project_from_every_template_gets_the_guide_the_function_list_and_the_bridge)
{
	const Scratch scratch("files");
	const auto engine_before = contents(templates), sample_before = contents(source / "Samples" / "PhysicsShooter");
	for (const auto &id : template_ids) {
		const auto t = template_named(id);
		const auto project = make(id, scratch.folder, "Game from " + id);
		const auto guide = file_text(project / "AGENTS.md");
		ENGINE_CHECK(guide.starts_with("# Game from " + id + "\n"));
		ENGINE_CHECK(has(guide, "**" + t.name + "** template. " + t.description));
		ENGINE_CHECK(has(guide, "& '" + utf8(package::program_folder() / "engine_player.exe") + "' --test . | Out-Host\n"));
		for (const char *word : {"@NAME@", "@TEMPLATE@", "@ABOUT@", "@PLAYER@", "@EDITOR@", "@DOCS@", "\r"}) ENGINE_CHECK(!has(guide, word));
		ENGINE_CHECK(guide.size() < 9000); // Short: an assistant holds it in its context all the time.
		// Claude Code reads CLAUDE.md, whose line @AGENTS.md puts the guide in its place.
		ENGINE_CHECK(has(file_text(project / "CLAUDE.md"), "\n@AGENTS.md\n"));

		// The list of functions, and the Lua editor's settings that name its folder.
		ENGINE_CHECK(file_text(project / "EngineApi" / "engine.lua") == file_text(source / "docs" / "lua" / "engine.lua"));
		const auto lua = remote::parse_json(file_text(project / ".luarc.json"));
		ENGINE_REQUIRE(lua);
		const Json *library = lua.value().find("workspace.library");
		ENGINE_REQUIRE(library != nullptr && library->size() == 1);
		ENGINE_CHECK(fs::exists(project / (*library)[0].as_string() / "engine.lua"));

		const auto mcp = remote::parse_json(file_text(project / ".mcp.json"));
		ENGINE_REQUIRE(mcp);
		const std::string command = mcp.value().find("mcpServers")->find("gameengine")->find("command")->as_string();
		ENGINE_CHECK_EQ(command, utf8(relay()));
		ENGINE_CHECK(fs::is_directory(project / "Saved"));

		// Nothing of it goes into a game.
		const auto settings = runtime::read_project_settings(project);
		ENGINE_REQUIRE(settings);
		const auto plan = package::plan_cook(project, settings.value());
		ENGINE_CHECK(plan.ok() && !plan.files.empty());
		for (const auto &file : plan.files)
			for (const char *starter : {"AGENTS.md", "CLAUDE.md", "engine.lua", ".luarc.json", ".mcp.json"})
				if (has(file.path, starter)) problem(id + ": " + file.path + " is in the pack");
		for (const auto &unused : plan.unused)
			if (has(unused, "engine.lua")) problem(id + ": the function list is taken for an asset: " + unused);
	}
	// The engine's own files are as they were, and hold no path of this machine.
	ENGINE_CHECK(contents(templates) == engine_before && contents(source / "Samples" / "PhysicsShooter") == sample_before);
	for (const auto &[path, text] : contents(templates / "Starter"))
		for (const char *machine : {":/", ":\\", "Users", "GameEngine-"})
			if (has(text, machine)) problem("Templates/Starter/" + path + " holds '" + machine + "'");
	// Third Person has had a .mcp.json of its own since Milestone 10: the same one.
	ENGINE_CHECK(file_text(templates / "ThirdPerson" / "Project" / ".mcp.json") == file_text(templates / "Starter" / ".mcp.json"));
}

ENGINE_TEST(files_the_template_has_itself_are_kept)
{
	const Scratch scratch("own");
	const auto engine = scratch.folder / "engine";
	const std::string own_config = "{\"mcpServers\": {\"mine\": {\"command\": \"mine.exe\"}}}\n";
	fs::create_directories(engine / "Templates");
	fs::copy(templates / "Starter", engine / "Templates" / "Starter");
	write(engine / "Templates" / "Mine" / "Template.txt", "TEMPLATE 1\nname \"Mine\"\ndescription \"Its own files.\"\n");
	fs::copy(templates / "Blank" / "Project", engine / "Templates" / "Mine" / "Project", fs::copy_options::recursive);
	write(engine / "Templates" / "Mine" / "Project" / "AGENTS.md", "my own guide\n");
	write(engine / "Templates" / "Mine" / "Project" / ".mcp.json", own_config);
	write(engine / "Templates" / "Mine" / "Project" / "EngineApi" / "engine.lua", "-- my own list\n");
	const auto list = runtime::find_project_templates(engine / "Templates");
	ENGINE_REQUIRE(list.size() == 1);

	// The engine's list of functions is missing: said, not left out.
	auto other = list.front();
	other.project = templates / "Blank" / "Project"; // Has no list of its own.
	const auto failed = runtime::create_project_from_template(other, scratch.folder, "Failed");
	ENGINE_REQUIRE(!failed);
	if (!has(failed.error().message, "engine.lua")) problem(failed.error().message);
	ENGINE_CHECK(!fs::exists(scratch.folder / "Failed")); // Nothing is left that would stop a second try under that name.

	write(engine / "docs" / "lua" / "engine.lua", "-- the engine's\n");
	const auto made = runtime::create_project_from_template(list.front(), scratch.folder, "Mine", "C:/bin/engine_mcp.exe");
	if (!made) problem(made.error().message);
	ENGINE_REQUIRE(made);
	ENGINE_CHECK_EQ(file_text(made.value() / "AGENTS.md"), std::string("my own guide\n"));
	ENGINE_CHECK_EQ(file_text(made.value() / ".mcp.json"), own_config);
	ENGINE_CHECK_EQ(file_text(made.value() / "EngineApi" / "engine.lua"), std::string("-- my own list\n"));
	ENGINE_CHECK(fs::exists(made.value() / "CLAUDE.md") && fs::exists(made.value() / ".luarc.json")); // What it lacks still comes.

	// A folder that holds anything is refused, and what is in it stays.
	write(scratch.folder / "Taken" / "AGENTS.md", "a person's\n");
	ENGINE_CHECK(!runtime::create_project_from_template(list.front(), scratch.folder, "Taken"));
	ENGINE_CHECK_EQ(file_text(scratch.folder / "Taken" / "AGENTS.md"), std::string("a person's\n"));
	ENGINE_CHECK(!fs::exists(scratch.folder / "Taken" / "CLAUDE.md"));

	// A templates folder without a Starter: the copy alone, as before.
	fs::remove_all(engine / "Templates" / "Starter");
	const auto plain = runtime::find_project_templates(engine / "Templates");
	ENGINE_REQUIRE(plain.size() == 1 && plain.front().starter.empty());
	const auto alone = runtime::create_project_from_template(plain.front(), scratch.folder, "Alone");
	ENGINE_REQUIRE(alone);
	ENGINE_CHECK(!fs::exists(alone.value() / "CLAUDE.md"));
}

ENGINE_TEST(the_guide_takes_awkward_names_and_paths_as_they_are)
{
	const Scratch scratch("awkward");
	const auto project = make("Blank", scratch.folder, "@DOCS@ $x `it's`", from_utf8("C:/It's \xc3\xa9 $HOME/bin/engine_mcp.exe"));
	const auto guide = file_text(project / "AGENTS.md");
	ENGINE_CHECK(guide.starts_with("# @DOCS@ $x `it's`\n")); // A name that looks like a word to fill in is a name.
	// In single quotes PowerShell takes all but the quote itself, which is written twice.
	ENGINE_CHECK(has(guide, "\n& 'C:/It''s \xc3\xa9 $HOME/bin/engine_player.exe' --test . | Out-Host\n"));
	ENGINE_CHECK(has(guide, "\n& 'C:/It''s \xc3\xa9 $HOME/bin/engine_editor.exe' --mcp --project .\n"));
	// PowerShell takes the curly ones, U+2018 to U+201B, for quotes too. U+2013 and U+201C beside them are none.
	const auto curly = make("Blank", scratch.folder, "Curly", from_utf8("C:/\xe2\x80\x98" "a\xe2\x80\x99" "b\xe2\x80\x9a" "c\xe2\x80\x9b" "d\xe2\x80\x93" "e\xe2\x80\x9c/engine_mcp.exe"));
	ENGINE_CHECK(has(file_text(curly / "AGENTS.md"),
		"\n& 'C:/\xe2\x80\x98\xe2\x80\x98" "a\xe2\x80\x99\xe2\x80\x99" "b\xe2\x80\x9a\xe2\x80\x9a" "c\xe2\x80\x9b\xe2\x80\x9b" "d\xe2\x80\x93" "e\xe2\x80\x9c/engine_player.exe' --test . | Out-Host\n"));
	// No relay known: the programs are looked for on PATH, as .mcp.json's is.
	const auto on_path = make("Blank", scratch.folder, "On path", {});
	ENGINE_CHECK(has(file_text(on_path / "AGENTS.md"), "\n& 'engine_player.exe' --test . | Out-Host\n"));
	ENGINE_CHECK(has(file_text(on_path / ".mcp.json"), "\"command\": \"engine_mcp.exe\""));
}

ENGINE_TEST(everything_the_guide_names_exists)
{
	const Scratch scratch("names");
	std::vector<fs::path> projects;
	for (const auto &id : template_ids) projects.push_back(make(id, scratch.folder, id));
	const auto guide = file_text(projects.front() / "AGENTS.md");
	std::string prose;
	const auto blocks = blocks_of(guide, &prose);
	std::set<std::string> examples;
	for (const auto &block : blocks)
		if (block.language != "powershell") examples.insert(example_file(block));

	// Each switch is one the program of its command knows; those in the text alone are the player's.
	const std::string player = file_text(source / "Engine/Player/src/main.cpp"), editor = file_text(source / "Engine/Editor/src/Main.cpp");
	std::size_t switches = 0;
	const auto check_switches = [&](const std::string &text, const std::string &program, const std::string &name) {
		for (std::size_t at = text.find("--"); at != std::string::npos; at = text.find("--", at + 2)) {
			auto end = at + 2;
			while (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '-')) ++end;
			const auto option = text.substr(at, end - at);
			if (option.size() == 2 || option.find_first_not_of('-') == std::string::npos) continue; // A table's line.
			if (!has(program, "\"" + option + "\"")) problem(name + " has no " + option);
			++switches;
		}
	};
	check_switches(prose, player, "engine_player");
	for (const auto &block : blocks)
		if (block.language == "powershell") {
			ENGINE_CHECK(has(block.text, "engine_player.exe'") != has(block.text, "engine_editor.exe'"));
			check_switches(block.text, has(block.text, "engine_player.exe'") ? player : editor, has(block.text, "engine_player.exe'") ? "engine_player" : "engine_editor");
		}
	ENGINE_CHECK(switches >= 9);

	// Words that are neither tools nor paths, and where each must be found.
	const std::string api = file_text(source / "docs/lua/engine.lua"), input = file_text(source / "Engine/Gameplay/src/input.cpp"),
			  project_file = file_text(templates / "ThirdPerson/Project/Game.project"), state = file_text(source / "Engine/Player/src/headless.cpp"),
			  sandbox = file_text(templates / "Starter/.luarc.json"), bridge = file_text(templates / "Starter/.mcp.json"),
			  scene = file_text(projects.front() / "Scenes/main.scene");
	std::map<std::string, std::pair<const std::string *, std::string>> words{
		{"input_action", {&project_file, "\ninput_action "}}, {"input_axis", {&project_file, "\ninput_axis "}},
		{"script_error_count", {&state, "script_error_count"}}, {"issues", {&state, "\"issues\""}}, {"content_problems", {&state, "content_problems"}},
		{"gameengine", {&bridge, "\"gameengine\": {"}},
		{"start", {&api, "EngineScript:start("}}, {"valid", {&api, "---@field valid "}}, {"Vec3", {&api, "\nVec3 = "}}, {"nil", {&api, "nil"}},
		{"self.entity.position.y = 2", {&api, "---@field position Vec3"}}, {"engine.find", {&api, "\nfunction engine.find("}},
		{"io", {&sandbox, "\"io\": \"disable\""}}, {"os", {&sandbox, "\"os\": \"disable\""}},
		{"COMPONENTS", {&scene, "\nCOMPONENTS "}}, {"ENTITY", {&scene, "\nENTITY 3 "}}, {"&", {&guide, "\n& '"}}, {"|", {&guide, " | Out-Host"}},
		{"'\\''", {&guide, "In Git Bash"}}};
	// Putting a script on an entity by hand: a_script_put_on_by_hand... does what these say.
	const std::set<std::string> by_hand{script_line(guide), "Assets/Scripts/Lift.lua.meta", "version = 1", "id = " + script_id(guide)};
	for (const char *action : {"MoveForward", "MoveBack", "MoveLeft", "MoveRight", "Jump", "Sprint", "Fire", "Reload", "Interact", "InteractNext", "PutDown", "Shoulder"})
		words[action] = {&input, "{\"" + std::string(action) + "\", "};
	std::set<std::string> tools;
	std::size_t paths = 0;
	for (const auto &name : in_backticks(prose)) {
		if (name.starts_with("--") || by_hand.contains(name)) continue; // A switch is checked above.
		if (remote::find_tool(name)) {
			tools.insert(name);
		} else if (const auto word = words.find(name); word != words.end()) {
			if (!has(*word->second.first, word->second.second)) problem("the guide's `" + name + "` is not where it should be found");
		} else if (name.find('*') != std::string::npos) {
			++paths;
			if (std::ranges::none_of(projects, [&](const auto &p) { return any_file_fits(p, name); })) problem("no project has a file `" + name + "`");
		} else if (name == "README.md" || name == "tools") { // "If there is one."
			ENGINE_CHECK(std::ranges::any_of(projects, [&](const auto &p) { return fs::exists(p / name); }));
		} else {
			++paths;
			for (const auto &p : projects)
				if (!fs::exists(p / from_utf8(name))) problem("`" + name + "` is no tool, no known word, and " + utf8(p.filename()) + " has no such file"); // An absolute path is itself.
		}
	}
	ENGINE_CHECK(paths >= 15);
	// A README that came with the template speaks of the level the project starts with, and of no build folder of the engine's.
	for (const auto &p : projects)
		if (fs::exists(p / "README.md")) {
			const auto readme = file_text(p / "README.md");
			const auto settings = runtime::read_project_settings(p);
			ENGINE_REQUIRE(settings);
			if (!has(readme, "`" + settings.value().start_scene + "`") || has(readme, "windows-msvc")) problem(utf8(p.filename()) + "'s README.md is about something else");
		}
	// The tools' table holds nothing but tools, and most of what there is.
	const auto table = prose.find("| look |");
	ENGINE_REQUIRE(table != std::string::npos);
	for (const auto &name : in_backticks(prose.substr(table, prose.find("\n\n", table) - table)))
		if (!remote::find_tool(name)) problem("there is no MCP tool " + name);
	ENGINE_CHECK(tools.size() >= 30);
	// What it says to press.
	ENGINE_CHECK(has(prose, "**Edit > Allow MCP Control**") && has(file_text(source / "Engine/Editor/src/EditorCommands.cpp"), "{\"Edit.AllowMcp\", \"Allow MCP Control\""));
	ENGINE_CHECK(has(prose, "**Rescan**") && has(file_text(source / "Engine/Editor/src/ui/AssetPanel.cpp"), "tip_button(\"Rescan\""));
	ENGINE_CHECK((examples == std::set<std::string>{"Assets/Scripts/Lift.lua", "Saved/input.txt", "Tests/start.test"}));
}

ENGINE_TEST(the_guide_s_script_runs_and_its_way_over_the_tools_works)
{
	const Scratch scratch("script");
	const auto project = make("Blank", scratch.folder, "Lift");
	std::string script;
	for (const auto &block : blocks_of(file_text(project / "AGENTS.md")))
		if (block.language == "lua") script = block.text;
		else if (block.language == "text") write(project / example_file(block), block.text);
	ENGINE_REQUIRE(!script.empty());

	EditorSession s;
	ENGINE_REQUIRE(s.open_project(project));
	ENGINE_REQUIRE(s.load(s.project_scene_path("Scenes/main.scene")));
	RemoteHost host;
	RemoteTools tools(s, host);
	const auto call = [&](std::string_view tool, Json arguments = Json::object()) {
		const auto result = tools.call(tool, arguments);
		ENGINE_REQUIRE(result.content.size() == 1);
		if (result.is_error) problem(std::string(tool) + ": " + result.content[0].text);
		ENGINE_REQUIRE(!result.is_error);
		auto value = remote::parse_json(result.content[0].text);
		ENGINE_REQUIRE(value);
		return value.value();
	};
	const auto checked = call("script_check", Json::object({{"asset", "Scripts/Lift.lua"}, {"text", script}}));
	ENGINE_CHECK(*checked.find("ok") == Json(true));
	ENGINE_CHECK_EQ(checked.find("findings")->size(), std::size_t(0));
	call("script_write", Json::object({{"asset", "Scripts/Lift.lua"}, {"text", script}}));
	const auto created = call("entity_create", Json::object({{"name", "Platform"}}));
	call("asset_assign", Json::object({{"entity", *created.find("id")}, {"asset", "Scripts/Lift.lua"}}));
	call("play");
	call("pause");
	call("step", Json::object({{"ticks", 240}}));
	const auto playing = call("game_state");
	ENGINE_CHECK(*playing.find("script_error_count") == Json(0));
	bool risen = false;
	for (const auto &entity : playing.find("entities")->items())
		if (entity.find("name")->as_string() == "Platform") risen = (*entity.find("position"))[1] == Json(3);
	ENGINE_CHECK(risen); // From 0 to its height, 3 m, in 3 of the 4 seconds.
	call("stop");
	call("scene_save");
	const auto tests = call("tests_run");
	ENGINE_CHECK(*tests.find("passed") == Json(1) && *tests.find("failed") == Json(0) && *tests.find("errors") == Json(0));
	ENGINE_CHECK_EQ(call("scripts_check").find("clean")->as_integer().value_or(-1), std::int64_t(1));
}

#ifdef GAMEENGINE_HAVE_PROGRAMS
namespace {

struct InFolder { // Programs are started in this process's current folder.
	fs::path before = fs::current_path();
	explicit InFolder(const fs::path &folder) { fs::current_path(folder); }
	~InFolder() { fs::current_path(before); }
	InFolder(const InFolder &) = delete;
	InFolder &operator=(const InFolder &) = delete;
};

// One of the guide's commands, as PowerShell runs it in this process's current folder. The exit code is the program's.
engine::test::ChildRun in_powershell(std::string command)
{
	wchar_t system[MAX_PATH]{};
	ENGINE_REQUIRE(GetSystemDirectoryW(system, MAX_PATH) != 0);
	const auto powershell = fs::path(system) / "WindowsPowerShell/v1.0/powershell.exe";
	command.back() = ';'; // Its line end.
	return engine::test::run_child(powershell.wstring(), {L"-NoProfile", L"-NonInteractive", L"-Command", from_utf8(command + " exit $LASTEXITCODE").wstring()}, {});
}

// Follows the guide of a project made from the template: writes its examples, runs its commands.
void follow_the_guide(const std::string &id)
{
	const Scratch scratch("follow " + id); // With a space, as a person's folder may have.
	const std::string name = "My " + id;
	const auto project = make(id, scratch.folder, name);
	const auto blocks = blocks_of(file_text(project / "AGENTS.md"));
	for (const auto &block : blocks)
		if (block.language != "powershell") write(project / example_file(block), block.text);
	const InFolder here(project);
	std::string said;
	int ran = 0;
	for (const auto &block : blocks) {
		if (block.language != "powershell" || has(block.text, "--mcp")) continue; // That one opens a window: the next test starts it hidden.
		const auto run = in_powershell(block.text);
		if (!run.started || run.timed_out || run.exit_code != 0) problem(id + ": " + block.text + "ended with " + std::to_string(run.exit_code) + "\n" + run.out + run.err);
		said += run.out;
		++ran;
	}
	ENGINE_CHECK_EQ(ran, 3);
	ENGINE_CHECK(has(said, "passed  Tests/start.test  \"The game starts and no script fails\"  (120 ticks)"));
	ENGINE_CHECK(has(said, " 0 failed"));
	const auto state = remote::parse_json(file_text(project / "Saved/state.json"));
	ENGINE_REQUIRE(state);
	ENGINE_CHECK(*state.value().find("tick") == Json(120));
	ENGINE_CHECK(*state.value().find("script_error_count") == Json(0));
	ENGINE_CHECK(state.value().find("issues") != nullptr && state.value().find("content_problems") != nullptr);
	ENGINE_CHECK(fs::file_size(project / "Saved/picture.png") > 1000);
	ENGINE_CHECK(has(said, "Packaged " + name + ": "));
	ENGINE_CHECK(fs::exists(project / "Saved/Game" / (name + ".exe")) && fs::exists(project / "Saved/Game" / (name + ".pak")));
	for (const auto &entry : fs::recursive_directory_iterator(project / "Saved/Game"))
		for (const char *starter : {"AGENTS.md", "CLAUDE.md", "engine.lua", ".luarc.json", ".mcp.json"}) ENGINE_CHECK(entry.path().filename() != starter);
}

} // namespace

ENGINE_TEST(a_blank_project_s_guide_works_as_written) { follow_the_guide("Blank"); }
ENGINE_TEST(a_physics_shooter_project_s_guide_works_as_written) { follow_the_guide("PhysicsShooter"); }
ENGINE_TEST(a_horde_project_s_guide_works_as_written) { follow_the_guide("Horde"); }
ENGINE_TEST(a_third_person_project_s_guide_works_as_written) { follow_the_guide("ThirdPerson"); }

ENGINE_TEST(a_script_put_on_by_hand_plays_and_the_guide_s_check_shows_its_mistakes)
{
	const Scratch scratch("by hand");
	const auto project = make("Blank", scratch.folder, "By hand");
	const auto guide = file_text(project / "AGENTS.md");
	const std::string line = script_line(guide), id = script_id(guide);
	std::string script, play, check;
	for (const auto &block : blocks_of(guide)) {
		if (block.language == "lua") script = block.text;
		else if (block.language == "text") write(project / example_file(block), block.text);
		else if (has(block.text, "--headless")) play = block.text;
		else if (has(block.text, "--package")) check = block.text;
	}
	ENGINE_REQUIRE(!script.empty() && !play.empty() && !check.empty());

	// As the guide says: the line, the number after COMPONENTS, the .meta with the same id.
	ENGINE_CHECK(has(guide, "`version = 1`") && has(guide, "`id = " + id + "`") && has(guide, "`Assets/Scripts/Lift.lua.meta`"));
	write(project / "Assets/Scripts/Lift.lua", script);
	write(project / "Assets/Scripts/Lift.lua.meta", "version = 1\nid = " + id + "\n");
	auto scene = file_text(project / "Scenes/main.scene");
	const auto count = scene.find("\nCOMPONENTS 5\n");
	ENGINE_REQUIRE(count != std::string::npos);
	scene.replace(count, 14, "\nCOMPONENTS 6\n" + line + "\n");
	write(project / "Scenes/main.scene", scene);

	const InFolder here(project);
	const auto played = in_powershell(play);
	if (played.exit_code != 0) problem(played.out + played.err);
	const auto state = remote::parse_json(file_text("Saved/state.json"));
	ENGINE_REQUIRE(state);
	ENGINE_CHECK(*state.value().find("script_error_count") == Json(0));
	ENGINE_CHECK_EQ(state.value().find("content_problems")->size(), std::size_t(0));
	double height = 0;
	for (const auto &entity : state.value().find("entities")->items())
		if (entity.find("name")->as_string() == "Floor") height = (*entity.find("position"))[1].as_number();
	ENGINE_CHECK_NEAR(height, 1.5, 0.05); // From -0.5, a metre a second for two seconds.

	// The check says nothing of a script without mistakes; with one it does, and still ends with 0, as the guide says.
	const std::string heading = "The script checker says";
	ENGINE_CHECK(has(guide, "The exit code is 0 **even with mistakes in the scripts**") && has(guide, "\"" + heading + "\""));
	const auto clean = in_powershell(check);
	ENGINE_CHECK_EQ(clean.exit_code, 0u);
	ENGINE_CHECK(!has(clean.out, heading));
	const auto field = script.find("self.entity.position.y");
	ENGINE_REQUIRE(field != std::string::npos);
	write(project / "Assets/Scripts/Lift.lua", script.substr(0, field) + "self.entity.postion.y" + script.substr(field + 22));
	const auto mistaken = in_powershell(check);
	ENGINE_CHECK_EQ(mistaken.exit_code, 0u);
	if (!mistaken.out.starts_with(heading) || !has(mistaken.out, "postion")) problem("the check said: " + mistaken.out + mistaken.err);
}

ENGINE_TEST(a_new_project_s_mcp_json_reaches_the_editor_its_guide_starts)
{
	// Both as the project says, in its folder; the editor hidden, and found through a folder of the test's own.
	const Scratch scratch("bridge");
	const auto project = make("Blank", scratch.folder, "Bridge");
	const auto found = scratch.folder / "mcp";
	fs::create_directories(found);
	const InFolder here(project);
	const auto guide = file_text("AGENTS.md");
	const std::string started = "& '" + utf8(package::program_folder() / "engine_editor.exe") + "' --mcp --project .\n";
	ENGINE_REQUIRE(has(guide, "```powershell\n" + started));
	engine::test::BackgroundChild editor((package::program_folder() / "engine_editor.exe").wstring(),
		{L"--mcp", L"--project", L".", L"--hidden", L"--mcp-dir", found.wstring(), L"--config-dir", (scratch.folder / "config").wstring()}, (scratch.folder / "editor.log").wstring());
	ENGINE_REQUIRE(editor.started);
	const auto file = found / (std::to_string(editor.pid()) + ".json");
	const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(90);
	while (!fs::exists(file) && editor.running() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(50));
	ENGINE_REQUIRE(fs::exists(file));

	const auto config = remote::parse_json(file_text(".mcp.json"));
	ENGINE_REQUIRE(config);
	const Json &server = *config.value().find("mcpServers")->find("gameengine");
	std::vector<std::wstring> arguments;
	for (const auto &argument : server.find("args")->items()) arguments.push_back(from_utf8(argument.as_string()).wstring());
	arguments.insert(arguments.end(), {L"--discovery-dir", found.wstring()});
	const std::string input = "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{},\"clientInfo\":{\"name\":\"t\",\"version\":\"1\"}}}\n"
				  "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"editor_status\",\"arguments\":{}}}\n";
	const auto run = engine::test::run_child(from_utf8(server.find("command")->as_string()).wstring(), arguments, input);
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK(!run.timed_out);
	const auto lines = engine::test::lines_of(run.out);
	ENGINE_REQUIRE(lines.size() == 2);
	if (!has(lines[1], "Scenes/main.scene") || !has(lines[1], "\"isError\":false")) problem("editor_status: " + lines[1]);
}
#endif
