// The guide over MCP (Milestone 14, slice T3): what the tool `guide` answers. An assistant builds from these texts without checking them,
// so everything in them is tried here: each name must exist, each line of Lua is checked and run, and the topics' examples and one call of
// every tool are made through engine_mcp.exe in a hidden editor on a new Third Person project, then played.
// No window is shown: the editor is started with --hidden, and the commands open none.
#include "engine/test/test.h"

#include <engine/editor/EditorSession.hpp>
#include <engine/editor/PropertyMeta.hpp>
#include <engine/editor/RemoteTools.hpp>
#include <engine/gameplay/game.h>
#include <engine/package/package.h>
#include <engine/remote/guide.h>
#include <engine/remote/json.h>
#include <engine/remote/tools.h>
#include <engine/runtime/project_templates.h>

#include "child_process.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace engine;
using namespace engine::editor;
using remote::Json;
namespace guide = engine::remote::guide;
namespace fs = std::filesystem;

namespace {

const fs::path source = fs::path(GAMEENGINE_TEST_SOURCE_DIR);

bool has(const std::string &text, std::string_view part) { return text.find(part) != std::string::npos; }

void problem(const std::string &what) { engine::test::report_failure(__FILE__, __LINE__, what); }

std::string file_text(const fs::path &file)
{
	std::ifstream in(file, std::ios::binary);
	if (!in) problem(file.string() + " cannot be read");
	std::ostringstream text;
	text << in.rdbuf();
	return text.str();
}

void write(const fs::path &file, const std::string &text)
{
	fs::create_directories(file.parent_path());
	std::ofstream(file, std::ios::binary) << text;
}

// A folder of the test's own, removed when it ends, and a new Third Person project in it.
struct Scratch {
	fs::path folder, project;
	explicit Scratch(const std::string &name) : folder(fs::temp_directory_path() / ("engine-guide " + name))
	{
		fs::remove_all(folder);
		fs::create_directories(folder);
		const auto list = runtime::find_project_templates(source / "Templates");
		const auto found = std::ranges::find_if(list, [](const auto &t) { return t.id == "ThirdPerson"; });
		ENGINE_REQUIRE(found != list.end());
		const auto made = runtime::create_project_from_template(*found, folder, "Guided", package::program_folder() / "engine_mcp.exe");
		if (!made) problem(made.error().message);
		ENGINE_REQUIRE(static_cast<bool>(made));
		project = made.value();
	}
	~Scratch()
	{
		std::error_code ec;
		fs::remove_all(folder, ec);
	}
	Scratch(const Scratch &) = delete;
	Scratch &operator=(const Scratch &) = delete;
};

// A fenced example: ```lua Assets/Scripts/Door.lua. `file` is empty where it is none.
struct Block {
	std::string language, file, text;
};

std::vector<Block> blocks_of(const std::string &answer, std::string *prose = nullptr)
{
	std::vector<Block> blocks;
	std::istringstream lines(answer);
	std::string line;
	bool inside = false;
	while (std::getline(lines, line)) {
		if (line.starts_with("```")) {
			inside = !inside;
			const auto space = line.find(' ');
			if (inside) blocks.push_back({line.substr(3, space - 3), space == std::string::npos ? std::string() : line.substr(space + 1), {}});
		} else if (inside) {
			blocks.back().text += line + "\n";
		} else if (prose) {
			*prose += line + "\n";
		}
	}
	ENGINE_CHECK(!inside);
	return blocks;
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

struct Call {
	std::string tool, arguments;
};

std::vector<Call> calls_of(const std::string &text)
{
	std::vector<Call> calls;
	for (const auto &line : engine::test::lines_of(text))
		if (!line.empty() && line.front() != '#') calls.push_back({line.substr(0, line.find(' ')), line.substr(line.find(' ') + 1)});
	return calls;
}

// Everything the tool can answer when it knows what is asked, by what was asked.
std::map<std::string, std::string> all_answers()
{
	std::map<std::string, std::string> all{{"", guide::answer("", {})}};
	for (const auto &topic : guide::topics()) all[topic.name] = guide::answer(topic.name, {});
	for (const auto &name : guide::lua_names()) all[name.name] = guide::answer(name.name, {});
	for (const auto &tool : remote::tool_table()) all[std::string(tool.name)] = guide::answer(tool.name, {});
	return all;
}

std::string first_line(const std::string &text) { return text.substr(0, text.find('\n')); }

} // namespace

ENGINE_TEST(the_guide_s_texts_are_read_whole_and_its_answers_are_short)
{
	for (const auto &what : guide::problems()) problem(what);
	ENGINE_CHECK_EQ(guide::topics().size(), std::size_t(32));
	std::map<std::string, std::string> meant;
	for (const auto &topic : guide::topics()) {
		if (topic.about.empty() || topic.about.size() > 80) problem(topic.name + ": its line in the list");
		if (topic.text.size() > 2000) problem(topic.name + " has " + std::to_string(topic.text.size()) + " bytes");
		if (blocks_of(topic.text).empty() || !topic.text.ends_with("```")) problem(topic.name + " does not end in an example");
		if (!meant.emplace(topic.name, topic.name).second) problem("two topics " + topic.name);
	}
	// A word that is another topic's name, or stands in two, would lead to whichever comes first.
	for (const auto &topic : guide::topics())
		for (const auto &word : topic.words)
			if (const auto [at, first] = meant.emplace(word, topic.name); !first) problem("\"" + word + "\" stands for " + at->second + " and " + topic.name);
	for (const auto &[asked, text] : all_answers())
		if (text.size() > 5000 || !text.ends_with("\n")) problem("the answer to \"" + asked + "\" has " + std::to_string(text.size()) + " bytes");
}

// The player and a packaged game have no use for it.
ENGINE_TEST(the_player_does_not_hold_the_guide)
{
	const std::string text = guide::topics().front().about;
	ENGINE_CHECK(has(file_text(package::program_folder() / "engine_editor.exe"), text));
	ENGINE_CHECK(has(file_text(package::program_folder() / "engine_mcp.exe"), text));
	ENGINE_CHECK(!has(file_text(package::program_folder() / "engine_player.exe"), text));
}

ENGINE_TEST(every_lua_name_and_every_tool_has_an_example)
{
	ENGINE_CHECK(guide::lua_names().size() > 100);
	for (const auto &name : guide::lua_names()) {
		const auto text = guide::answer(name.name, {});
		if (!text.starts_with("`" + name.signature)) problem(name.name + " is answered with " + first_line(text));
		if (!has(text, "```lua\n") || has(text, "```lua\n\n")) problem(name.name + " has no example");
		if (!name.group && name.example.empty()) problem(name.name + " has no line in docs/guide/functions.txt");
	}
	for (const auto &tool : remote::tool_table()) {
		if (guide::example_calls(tool.name).empty()) problem(std::string(tool.name) + " has no line in docs/guide/calls.txt");
		for (const auto &text : guide::example_calls(tool.name)) {
			const auto arguments = remote::parse_json(text);
			if (!arguments || !remote::check_arguments(tool, arguments.value())) problem(std::string(tool.name) + " does not take " + text);
		}
	}
}

ENGINE_TEST(every_name_in_an_answer_exists)
{
	std::set<std::string> lua, topics, kinds{"vector", "number", "bool", "choice"}, properties, components, behaviors;
	for (const auto &name : guide::lua_names()) lua.insert(name.name);
	for (const auto &topic : guide::topics()) topics.insert(topic.name);
	const auto table = [&](const auto &t) {
		components.insert(std::string(t.name));
		for (const auto &property : t.properties) properties.insert(std::string(property.id));
	};
	table(transform_properties()); table(mesh_properties()); table(camera_properties()); table(light_properties());
	table(body_properties()); table(collider_properties()); table(environment_properties()); table(emitter_properties());
	table(animator_properties()); table(attach_properties()); table(ragdoll_properties()); table(instances_properties());
	components.insert("Interactive Object"); // Lines of its own, in RemoteTools.cpp.
	std::set<std::string> keys;
	for (const auto &behavior : gameplay::behavior_templates()) {
		behaviors.insert(behavior.type);
		for (const auto &[key, value] : behavior.values) keys.insert(key);
	}

	// Lua the texts speak of: tried in what_the_topics_say_of_lua_is_so, not looked up.
	std::set<std::string> tried{"self", "nil", "io", "os", ".", ":", "10 / 2", "10 // 2", "entity:destroy()", "self.entity.position.y = 2", "self.open == true", "dt",
		"self.entity.world_rotation:rotate(Vec3(0, 0, 1))"};
	// Words that are none of these, and the source that knows them.
	std::map<std::string, std::string> texts;
	const auto known_in = [&](const std::string &file, const std::string &part) {
		if (!texts.contains(file)) texts[file] = file_text(source / file);
		return has(texts[file], part);
	};
	const std::map<std::string, std::pair<std::string, std::string>> words{
		{"script_errors", {"Engine/Editor/src/RemoteTools.cpp", "\"script_errors\""}},
		{"issues", {"Engine/Player/src/headless.cpp", "\"issues\""}},
		{"content_problems", {"Engine/Player/src/headless.cpp", "\"content_problems\""}},
		{"script_error_count", {"Engine/Player/src/headless.cpp", "\"script_error_count\""}},
		{"last_event", {"Engine/Player/src/headless.cpp", "\"last_event\""}},
		{"previous_text", {"Engine/Editor/src/RemoteTools.cpp", "\"previous_text\""}},
		{"MCP: ...", {"Engine/Editor/src/RemoteTools.cpp", "\"MCP: \""}},
		{"confirm: true", {"Engine/Remote/src/tools.cpp", "\"confirm\""}},
		{"\"component\": \"script\"", {"Engine/Remote/src/tools.cpp", "\"component\""}},
		{"\"mesh\": \"none\"", {"Engine/Remote/src/tools.cpp", "\"none\""}},
		{"\"model\"", {"Engine/Remote/src/tools.cpp", "\"model\""}},
		{"cursor", {"Engine/Remote/src/tools.cpp", "\"cursor\""}},
		{"next_cursor", {"Engine/Editor/src/RemoteTools.cpp", "\"next_cursor\""}},
		{"slot", {"Engine/Remote/src/tools.cpp", "\"slot\""}},
		{".scene", {"Templates/ThirdPerson/Project/Game.project", ".scene\""}},
		{"Game.project", {"Engine/Runtime/include/engine/runtime/project_settings.h", "Game.project"}},
		{"start_scene", {"Templates/ThirdPerson/Project/Game.project", "start_scene "}},
		{"package_scene", {"Engine/Runtime/src/project_settings.cpp", "package_scene"}},
		{"textures compressed", {"Engine/Runtime/src/project_settings.cpp", "textures compressed"}},
		{"input_action", {"Templates/ThirdPerson/Project/Game.project", "input_action "}},
		{"input_axis", {"Templates/ThirdPerson/Project/Game.project", "input_axis "}},
		{"touch_button", {"Engine/Gameplay/src/touch_controls.cpp", "touch_button"}},
		{"ENTITY", {"Templates/ThirdPerson/Project/Scenes/level.scene", "\nENTITY 1 0"}},
		{"COMPONENTS", {"Templates/ThirdPerson/Project/Scenes/level.scene", "\nCOMPONENTS "}},
		{".meta", {"Engine/Assets/src/asset_database.cpp", "\".meta\""}},
		{"choice", {"Engine/Editor/src/PropertyTables.cpp", "\"choice"}},
		{"BEHAVIOR <type>", {"Engine/Editor/src/RemoteTools.cpp", "\"BEHAVIOR "}},
		{"<key> <number>", {"Engine/Editor/src/RemoteTools.cpp", "\"BEHAVIOR "}},
		{"SCRIPT <id> \"<path>\"", {"Engine/Editor/src/RemoteTools.cpp", "\"SCRIPT "}},
		{".glb", {"Engine/Assets/src/asset_database.cpp", "supported: .glb, .obj, .png, .jpg, .jpeg, .tga, .ppm, .material, .effect, .lua, .animgraph, .hdr"}},
		{".obj", {"Engine/Assets/src/asset_database.cpp", "supported: .glb, .obj, .png, .jpg, .jpeg, .tga, .ppm, .material, .effect, .lua, .animgraph, .hdr"}},
		{".png", {"Engine/Assets/src/asset_database.cpp", "supported: .glb, .obj, .png, .jpg, .jpeg, .tga, .ppm, .material, .effect, .lua, .animgraph, .hdr"}},
		{".jpg", {"Engine/Assets/src/asset_database.cpp", "supported: .glb, .obj, .png, .jpg, .jpeg, .tga, .ppm, .material, .effect, .lua, .animgraph, .hdr"}},
		{".tga", {"Engine/Assets/src/asset_database.cpp", "supported: .glb, .obj, .png, .jpg, .jpeg, .tga, .ppm, .material, .effect, .lua, .animgraph, .hdr"}},
		{".hdr", {"Engine/Assets/src/asset_database.cpp", "supported: .glb, .obj, .png, .jpg, .jpeg, .tga, .ppm, .material, .effect, .lua, .animgraph, .hdr"}},
		{"self.entity", {"docs/lua/engine.lua", "---@field entity Entity"}},
		{"self.<name>", {"docs/lua/engine.lua", "---@field properties"}},
		{"door.script.open", {"docs/lua/engine.lua", "---@field script"}},
		{".object", {"docs/architecture/006-scene-format.md", "## Object files"}},
		{"INTERACT", {"Engine/Scene/src/Serialization.cpp", "\"INTERACT \""}},
		{"INTERACT 3 00000000000000b0 \"objects/box.object\" \"box\" 0 0", {"Tests/Editor/agent_guide_tests.cpp", "the_topics_examples_work_as_written"}}, // Played there.
		{"INTERACT 6 00000000000000c1 \"objects/chair.object\" \"chair\" 0 0", {"Tests/Editor/agent_guide_tests.cpp", "the_topics_examples_work_as_written"}}, // Played there.
		{"INTERACT 8 00000000000000c2 \"objects/note.object\" \"note\" 0 0", {"Tests/Editor/agent_guide_tests.cpp", "the_topics_examples_work_as_written"}}, // Played there.
		{"place top at 0 0.75 0 size 0.8 0.4 0.6", {"Tests/Editor/agent_guide_tests.cpp", "the_topics_examples_work_as_written"}}, // Played there.
		{"place", {"Engine/Assets/src/object_file.cpp", "\"place\""}},
		{"docs/INTERACTIONS.md", {"docs/INTERACTIONS.md", "**`Assets/objects/cabinet.object`**"}},
		{"(a.world_position - b.world_position):length()", {"docs/lua/engine.lua", "function Vec3:length("}},
		{"param speed float 0 from character.speed", {"Templates/ThirdPerson/Project/Assets/Animation/Character.animgraph", "param speed float 0 from character.speed"}},
		{"*.effect", {"Engine/Assets/src/asset_database.cpp", "\".effect\""}},
		{"size", {"Engine/Assets/src/importers.cpp", "\"size\""}},
		{"Assets", {"Engine/Runtime/src/project_templates.cpp", "\"Assets\""}},
		{"base_color r g b a", {"Engine/Assets/src/importers.cpp", "\"base_color\""}},
		{"emissive r g b", {"Engine/Assets/src/importers.cpp", "\"emissive\""}},
		{"emissive_strength", {"Engine/Assets/src/importers.cpp", "\"emissive_strength\""}},
		{"alpha_mode", {"Engine/Assets/src/importers.cpp", "alpha_mode"}},
		{"opaque", {"Engine/Assets/src/importers.cpp", "\"opaque\""}},
		{"blend", {"Engine/Assets/src/importers.cpp", "\"blend\""}},
		{"uv_scale", {"Engine/Assets/src/importers.cpp", "\"uv_scale\""}},
		{"base_color_map", {"Engine/Assets/src/importers.cpp", "\"base_color_map\""}},
		{"normal_map", {"Engine/Assets/src/importers.cpp", "\"normal_map\""}},
		{"<id> \"<path>\"", {"Templates/ThirdPerson/Project/Scenes/level.scene", " \"materials/"}},
		{"Tests/*.test", {"docs/SCRIPT_TESTS.md", "`.test`"}},
		{"within 130 ticks", {"docs/SCRIPT_TESTS.md", "within 130 ticks"}},
		{"tick 1-60:", {"docs/SCRIPT_TESTS.md", "tick 1-60: expect"}},
		{"script <field>", {"docs/SCRIPT_TESTS.md", "`script <field>`"}},
		{"|", {"docs/SCRIPT_TESTS.md", "| Out-Host"}},
		{".exe", {"docs/PLAYER.md", ".exe`"}},
		{".pak", {"docs/PLAYER.md", ".pak`"}},
		{"callback", {"Engine/Remote/src/tools.cpp", "\"callback\""}},
		{"instance", {"Engine/Remote/src/tools.cpp", "\"instance\""}},
		{"instructions", {"Engine/Remote/src/tools.cpp", "\"instructions\""}},
		{"instance_revision", {"Engine/Editor/src/RemoteTools.cpp", "\"instance_revision\""}},
		{"MoveForward", {"Engine/Gameplay/src/input.cpp", "\"MoveForward\""}},
		{"MoveBack", {"Engine/Gameplay/src/input.cpp", "\"MoveBack\""}},
		{"MoveLeft", {"Engine/Gameplay/src/input.cpp", "\"MoveLeft\""}},
		{"MoveRight", {"Engine/Gameplay/src/input.cpp", "\"MoveRight\""}},
		{"Jump", {"Engine/Gameplay/src/input.cpp", "\"Jump\""}},
		{"Sprint", {"Engine/Gameplay/src/input.cpp", "\"Sprint\""}},
		{"Fire", {"Engine/Gameplay/src/input.cpp", "\"Fire\""}},
		{"Reload", {"Engine/Gameplay/src/input.cpp", "\"Reload\""}},
		{"\"object\"", {"Engine/Remote/src/tools.cpp", "\"object\""}},
		{"\"objects/hero.object\"", {"Tests/Editor/agent_guide_tests.cpp", "the_topics_examples_work_as_written"}}, // Written there.
		{"hand right handle from 0 to 0.5", {"docs/architecture/006-scene-format.md", "[from <seconds>"}},
		{"enter reach", {"docs/architecture/006-scene-format.md", "  enter reach "}},
		{"to_mend", {"Engine/Editor/src/RemoteTools.cpp", "\"to_mend\""}},
		{"part", {"Engine/Assets/src/object_file.cpp", "\"part\""}},
		{"\"Tests/box.test\"", {"docs/SCRIPT_TESTS.md", "`.test`"}},
		{"tick 5: use \"box\" open", {"docs/INTERACTIONS.md", "use \"cabinet\" open"}},
		{"tick 5: expect object \"box\" lid is open within 400 ticks", {"docs/INTERACTIONS.md", "expect object \"cabinet\" door is open within 400 ticks"}},
		{"key \"chest\"", {"Engine/Editor/src/RemoteTools.cpp", "\"key\""}},
		{"state lid open", {"Engine/Editor/src/RemoteTools.cpp", "\"state\""}},
		{"link light \"switch\" light", {"Engine/Editor/src/RemoteTools.cpp", "\"link\""}},
		{"Interact", {"Engine/Gameplay/src/input.cpp", "\"Interact\""}},
		{"Shoulder", {"Engine/Gameplay/src/input.cpp", "\"Shoulder\""}},
		{"InteractNext", {"Engine/Gameplay/src/input.cpp", "\"InteractNext\""}},
		{"PutDown", {"Engine/Gameplay/src/input.cpp", "\"PutDown\""}},
		{"move_x", {"Engine/Gameplay/src/input.cpp", "\"move_x\""}},
		{"move_y", {"Engine/Gameplay/src/input.cpp", "\"move_y\""}},
		{"look_x", {"Engine/Gameplay/src/input.cpp", "\"look_x\""}},
		{"look_y", {"Engine/Gameplay/src/input.cpp", "\"look_y\""}}};

	const std::string player = file_text(source / "Engine/Player/src/main.cpp"), editor = file_text(source / "Engine/Editor/src/Main.cpp"),
			  relay = file_text(source / "Engine/Remote/src/mcp_main.cpp");
	std::size_t checked = 0;
	std::set<std::string> used, tried_ones;
	for (const auto &topic : guide::topics()) {
		std::string prose;
		const auto blocks = blocks_of(topic.text, &prose);
		for (const auto &name : in_backticks(prose)) {
			++checked;
			const auto first = name.substr(0, name.find(' '));
			const auto rest = name.size() > first.size() ? name.substr(first.size() + 1) : std::string();
			if (remote::find_tool(name) || topics.contains(name) || lua.contains(name) || lua.contains("EngineScript:" + name) || components.contains(name) || properties.contains(name) ||
				behaviors.contains(name) || keys.contains(name))
				continue;
			if (name.starts_with("COMPONENT ") && components.contains(rest)) continue;
			if (name.starts_with("BEHAVIOR ") && behaviors.contains(rest)) continue;
			if (std::ranges::any_of(blocks, [&](const auto &block) { // "distance n 4", of the topic's own script.
				    return block.language == "lua" && has(block.text, "\n    " + first + " = ") && rest.size() > 2 && std::string_view("nbtvcea").find(rest[0]) != std::string_view::npos && rest[1] == ' ';
			    }))
				continue;
			if (std::ranges::any_of(blocks, [&](const auto &block) { // "kind stay", of the topic's own object file.
				    return block.text.starts_with("ENGINE_OBJECT 1\n") && (has(block.text, "\n" + name + " ") || has(block.text, " " + name + " ") || has(block.text, " " + name + "\n"));
			    }))
				continue;
			if (name.starts_with("engine_player.exe") || name.starts_with("engine_editor.exe") || name.starts_with("--")) continue; // Switches: below, with those in the examples.
			if (tried.contains(name)) {
				tried_ones.insert(name);
				continue;
			}
			if (properties.contains(first) && !rest.empty() && (rest == "choice" || property_from_text(rest))) continue; // "sensor bool 1"
			if (keys.contains(first) && !rest.empty() && rest.find_first_not_of("0123456789.-") == std::string::npos) continue; // "input 0"
			if (const auto word = words.find(name); word != words.end()) {
				used.insert(name);
				if (!known_in(word->second.first, word->second.second)) problem(topic.name + ": `" + name + "` is not in " + word->second.first);
				continue;
			}
			problem(topic.name + " names `" + name + "`, which nothing knows");
		}
	}
	ENGINE_CHECK(checked > 200);
	for (const auto &[word, where] : words)
		if (!used.contains(word)) problem("no topic names `" + word + "`");
	ENGINE_CHECK(tried_ones == tried);

	// In every answer, examples and all: whatever begins with "engine.", each switch, and each tool called in an example. A switch must be one of the
	// program named last before it.
	const std::vector<std::pair<std::string, const std::string *>> programs{{"engine_player.exe", &player}, {"engine_editor.exe", &editor}, {"engine_mcp.exe", &relay}};
	std::size_t functions = 0, switches = 0;
	for (const auto &[asked, text] : all_answers()) {
		for (std::size_t at = text.find("engine."); at != std::string::npos; at = text.find("engine.", at + 1)) {
			auto end = at;
			while (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '_' || text[end] == '.')) ++end;
			auto name = text.substr(at, end - at);
			while (name.ends_with('.')) name.pop_back();
			if (name == "engine" || (at > 0 && (std::isalnum(static_cast<unsigned char>(text[at - 1])) || text[at - 1] == '_'))) continue;
			if (!lua.contains(name)) problem("the answer to \"" + asked + "\" names " + name);
			++functions;
		}
		for (std::size_t at = text.find("--"); at != std::string::npos; at = text.find("--", at + 2)) {
			auto end = at + 2;
			while (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '-')) ++end;
			const auto option = "\"" + text.substr(at, end - at) + "\"";
			if (option.size() == 4 || option == "\"---\"") continue; // A comment of Lua's, or one for its tools.
			std::size_t last = 0;
			const std::pair<std::string, const std::string *> *named = nullptr;
			for (const auto &program : programs)
				if (const auto found = text.rfind(program.first, at); found != std::string::npos && (!named || found > last)) {
					last = found;
					named = &program;
				}
			if (!named) problem("the answer to \"" + asked + "\" names " + option + " of no program");
			else if (!has(*named->second, option)) problem("the answer to \"" + asked + "\" names " + option + ", which " + named->first + " does not have");
			++switches;
		}
		for (const auto &block : blocks_of(text))
			if (block.language == "mcp")
				for (const auto &call : calls_of(block.text)) {
					const auto *tool = remote::find_tool(call.tool);
					const auto arguments = remote::parse_json(call.arguments);
					if (!tool || !arguments || !remote::check_arguments(*tool, arguments.value())) problem("the answer to \"" + asked + "\" calls " + call.tool + " " + call.arguments);
				}
	}
	ENGINE_CHECK(functions > 200);
	ENGINE_CHECK(switches > 10);
}

ENGINE_TEST(what_is_asked_finds_its_answer)
{
	const auto starts = [](const std::string &asked, const std::string &expected) {
		const auto text = guide::answer(asked, {});
		if (!text.starts_with(expected)) problem("\"" + asked + "\" is answered with \"" + first_line(text) + "\", not \"" + expected + "\"");
	};
	// Every topic by its name and by each of its other words, however written.
	for (const auto &topic : guide::topics()) {
		starts(topic.name, "# " + topic.name + ":");
		for (const auto &word : topic.words)
			if (!remote::find_tool(word)) starts(word, "# " + topic.name + ":");
	}
	starts(" Physics\n", "# physics:");
	starts("`triggers`?", "# triggers:");
	// Lua by its whole name, its end, as it is called, and in other capitals.
	for (const char *asked : {"engine.raycast", "raycast", "engine.raycast(from, way)", "`engine.raycast`", "ENGINE.RAYCAST"}) starts(asked, "`engine.raycast(origin: Vec3");
	starts("self.entity:play(\"Walk\")", "`Entity:play(clip: string");
	starts("Vec3.length", "`Vec3:length(): number`");
	starts("game.win", "`engine.game.win()`");
	starts("engine.input", "`engine.input`");
	starts("on_hit", "`EngineScript:on_hit(");
	starts("door.velocity", "`Entity.velocity: Vec3?`");
	ENGINE_CHECK(has(guide::answer("engine.input", {}), "- `engine.input.pressed(action: string): boolean`"));
	ENGINE_CHECK(has(guide::answer("velocity", {}), "engine.character.velocity("));
	// A tool, and a word that is a topic and more.
	starts("entity_create", "`entity_create`, an MCP tool (Scene). ");
	ENGINE_CHECK(has(guide::answer("entity_create", {}), "- `name` (needed): "));
	ENGINE_CHECK(has(guide::answer("undo", {}), "\nAlso an MCP tool: `undo`\n"));
	ENGINE_CHECK(has(guide::answer("trigger", {}), "- `Entity:trigger(name: string)`"));
	// A question.
	for (const auto &[asked, topic] : std::vector<std::pair<std::string, std::string>>{{"how do I open a door", "interactions"}, {"notice when the player enters a zone", "triggers"},
			 {"make a wooden material", "materials"}, {"play a sound", "missing"}, {"take a picture without a window", "headless"}, {"my script does nothing, find the error", "debugging"}, {"write a test for my script", "tests"}, {"sit on a chair", "seats"}, {"collision between player and wall", "physics"},
			 {"many trees", "instances"}, {"which key is pressed", "input"}, {"package the game for windows", "packaging"}, {"smoke from a chimney", "effects"}, {"walk animation blend", "animation"},
			 // Words of a house, and of what stands in it.
			 {"open a drawer", "interactions"}, {"a cupboard with a lid", "interactions"}, {"wait five seconds", "scripts"}, {"turn on a lamp", "lights"}, {"switch the light off", "lights"}, {"the shadow is missing", "lights"},
			 {"import a model", "models"}, {"where do I put a glb file", "models"}, {"teleport the player", "characters"}, {"climb stairs", "characters"}, {"which way does the character face", "characters"},
			 {"a platform that moves up and down", "behaviors"}, {"take a book from the shelf into the inventory", "carrying"}, {"sit on the sofa", "seats"}, {"pick up an item", "carrying"}, {"open the fridge", "interactions"}, {"an inventory", "missing"}, {"a sliding gate", "scripts"}, {"build a room with walls", "entities"}, {"enemy with a gun", "shooter"}})
		if (!has(guide::answer(asked, {}), "\n# " + topic + ":")) problem("\"" + asked + "\" is answered with \"" + first_line(guide::answer(asked, {})) + "\"");
}

// The rules the engine has ready: who asks for one by its type is told of it, and not to write it.
ENGINE_TEST(every_behavior_is_told_of)
{
	std::string prose;
	for (const auto &topic : guide::topics()) blocks_of(topic.text, &prose);
	std::set<std::string> told;
	for (const auto &name : in_backticks(prose)) told.insert(name.starts_with("BEHAVIOR ") ? name.substr(9) : name);
	for (const auto &behavior : gameplay::behavior_templates()) {
		if (!told.contains(behavior.type)) problem("no topic names the behavior " + behavior.type);
		const auto text = guide::answer(behavior.type, {});
		if (!text.starts_with("# ") || (!has(text, "`" + behavior.type + "`") && !has(text, "`BEHAVIOR " + behavior.type + "`"))) problem("\"" + behavior.type + "\" is answered with \"" + first_line(text) + "\"");
	}
	for (const char *asked : {"behavior", "BEHAVIOR", "behaviors", "behaviour"}) ENGINE_CHECK(guide::answer(asked, {}).starts_with("# behaviors:"));
	// The one that is easily taken for more than it is.
	ENGINE_CHECK(has(guide::answer("pickup", {}), "A `character_mover` has no use of `weapon` and collects no `pickup`"));
}

ENGINE_TEST(an_example_that_fits_one_project_says_so)
{
	const std::string note = "those of a new Third Person project";
	for (const char *asked : {"entity_reparent", "entity_set", "entity_delete", "asset_assign", "select", "script_read", "debug_breakpoints", "triggers", "instances", "materials"})
		if (!has(guide::answer(asked, {}), note)) problem(std::string(asked) + " does not say whose ids it shows");
	for (const char *asked : {"command_run", "entity_create", "play", "physics", "engine.raycast"})
		if (has(guide::answer(asked, {}), note)) problem(std::string(asked) + " speaks of ids it does not show");
}

ENGINE_TEST(an_unknown_word_gives_the_nearest_topics)
{
	std::set<std::string> topics;
	for (const auto &topic : guide::topics()) topics.insert(topic.name);
	const auto named = [&](const std::string &text) {
		int count = 0;
		for (const auto &word : in_backticks(text)) count += topics.contains(word);
		return count;
	};
	const auto unknown = [&](const std::string &asked, const std::string &expected) {
		const auto text = guide::answer(asked, {});
		if (named(text) < 3) problem("\"" + asked.substr(0, 40) + "\" gives no three topics: " + text);
		if (!has(text, expected)) problem("\"" + asked.substr(0, 40) + "\" does not give " + expected + ": " + text);
	};
	unknown("phisics", "- `physics`: ");
	unknown("trigers", "- `triggers`: ");
	unknown("anmation", "- `animation`: ");
	unknown("flibbergibbet", "The guide has nothing under \"flibbergibbet\".");
	unknown("???!", "- `basics`: "); // Nothing asked: the list.
	// Nothing is spelled nearly so: every topic, not three taken at random.
	for (const char *asked : {"flibbergibbet", "xylophone", "engine.zzz.qqq"})
		if (const auto text = guide::answer(asked, {}); named(text) != int(topics.size()) || !has(text, "No topic is near it.")) problem(std::string(asked) + ": " + text);
	if (const auto text = guide::answer("phisics", {}); named(text) != 3) problem("phisics: " + text);
	unknown("engine.raycst", "`engine.raycast(");
	unknown("engine.sound.play", "The engine has no \"engine.sound.play\" in Lua.");
	// Only one topic has to do with it, and no other is offered beside it.
	if (const auto text = guide::answer("Entity.colour", {}); !text.starts_with("The engine has no \"Entity.colour\" in Lua.") || !has(text, "- `materials`: ") || named(text) != 1) problem("Entity.colour: " + text);
	// Whatever it is: other alphabets, control characters, bytes that are no text, a whole book.
	for (const std::string &asked : {std::string("\xd0\xb4\xd0\xb2\xd0\xb5\xd1\x80\xd1\x8c"), std::string("\x01\x02\xff\xfe"), std::string("..:.."), std::string("()"), std::string("a b c d"), std::string(1, '\0'),
			 std::string(100000, 'x'), std::string("\\n\\t%s%n")}) {
		const auto text = guide::answer(asked, {});
		if (named(text) < 3 || text.size() > 3000) problem("an odd question of " + std::to_string(asked.size()) + " bytes: " + text);
	}
}

ENGINE_TEST(every_line_of_lua_is_checked_and_runs)
{
	const Scratch scratch("lua");
	write(scratch.project / "Assets/effects/puff.effect", "ENGINE_EFFECT 1\nburst 5\n");
	write(scratch.project / "Assets/objects/line.object", "ENGINE_OBJECT 1\nname \"Box\"\nstate lid shut open\npoint front at 0 0 0.8 yaw 180\naction open \"Open\"\n  stand front\n  set lid open at 0.3\n");
	write(scratch.project / "Assets/Animation/Mood.animgraph", "ENGINE_ANIMGRAPH 1\nparam mood float 0\nstart idle\nstate idle clip \"Idle_Loop\"\n");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(scratch.project));
	ENGINE_REQUIRE(s.load(s.project_scene_path("Scenes/level.scene")));
	RemoteHost host;
	RemoteTools tools(s, host);
	const auto call = [&](std::string_view tool, const std::string &arguments = "{}") {
		const auto read = remote::parse_json(arguments);
		ENGINE_REQUIRE(read);
		const auto result = tools.call(tool, read.value());
		ENGINE_REQUIRE(result.content.size() == 1);
		if (result.is_error) problem(std::string(tool) + " " + arguments + ": " + result.content[0].text);
		ENGINE_REQUIRE(!result.is_error);
		return remote::parse_json(result.content[0].text).value();
	};
	const auto id_of = [](const Json &made) { return std::to_string(made.find("id")->as_unsigned().value_or(0)); };
	// What the lines speak of, beside what the template's level has.
	const auto smoke = id_of(call("entity_create", R"({"name":"Smoke","components":["COMPONENT Particle Emitter\nauto_play bool 0\n"]})"));
	call("asset_assign", "{\"entity\":" + smoke + ",\"asset\":\"effects/puff.effect\"}");
	call("entity_set", R"({"id":8,"component":"COMPONENT Ragdoll\n"})");
	const auto actor = id_of(call("entity_create", R"({"name":"Actor","position":[8,0,0]})"));
	call("asset_assign", "{\"entity\":" + actor + ",\"asset\":\"models/Mannequin.glb\"}");
	call("entity_set", "{\"id\":" + actor + ",\"component\":\"COMPONENT Animator\\n\"}");
	call("asset_assign", "{\"entity\":" + actor + ",\"asset\":\"Animation/Mood.animgraph\"}");
	call("entity_create", R"({"name":"Target","position":[-8,1,0],"components":["COMPONENT Collider\n","BEHAVIOR health\nmax 50\n"]})");
	call("entity_create", R"({"name":"Spawner","position":[9,0,-9],"mesh":"none","components":["BEHAVIOR horde_spawner\n"]})");

	const auto box = std::stoull(id_of(call("entity_create", R"({"name":"Box","position":[-8,0,8],"mesh":"none"})")));
	call("asset_assign", "{\"entity\":" + std::to_string(box) + ",\"asset\":\"objects/line.object\"}");
	call("entity_set", "{\"id\":" + std::to_string(box) + ",\"component\":\"COMPONENT Interactive Object\\nkey \\\"box\\\"\\n\"}");

	// How the engine calls each event, for the lines that define one.
	const std::map<std::string, std::string> events{{"start", ""}, {"tick", "1 / 60"}, {"late_tick", "1 / 60"}, {"on_hit", "self.entity, 5, Vec3(), Vec3(0, 1, 0)"}, {"on_trigger_enter", "self.entity"},
		{"on_trigger_exit", "self.entity"}, {"on_damage", "10, \"weapon\", Vec3()"}, {"on_death", ""}, {"on_clip_event", "\"footstep\", Vec3()"}, {"on_interact", "\"open\", \"end\", self.entity"}, {"on_object_state", "\"door\", \"open\", \"closed\""}, {"on_stop", ""}};
	std::size_t ran = 0;
	bool first = true;
	for (const auto &name : guide::lua_names()) {
		if (name.example.empty()) continue;
		std::string script = "local Door = {}\nfunction Door:tick(dt)\n  " + name.example + "\n  self.ran = true\nend\nreturn Door\n";
		if (name.example.starts_with("local Door = ")) {
			script = name.example + "\nfunction Door:tick(dt) self.ran = self.speed == 2.0 and self.message == \"It opens\" end\nreturn Door\n";
		} else if (name.example.starts_with("function Door:")) {
			const auto event = name.example.substr(14, name.example.find('(') - 14);
			ENGINE_REQUIRE(events.contains(event));
			ENGINE_CHECK_EQ(name.name, "EngineScript:" + event);
			script = "local Door = {}\n" + name.example + "\nfunction Door:" + (event == "tick" ? "late_tick" : "tick") + "(dt) self:" + event + "(" + events.at(event) + ") self.ran = true end\nreturn Door\n";
		}
		// The line itself must use the name: `.yaw`, `:play`, `Vec3(`. A RaycastHit is what engine.raycast gives, and a class has its properties.
		const auto separator = name.name.find_last_of(".:");
		const auto last = name.name.substr(separator + 1);
		const bool used = name.name == "RaycastHit" ? has(name.example, "engine.raycast(") : name.name == "Interaction" ? has(name.example, "engine.interact.current(") : name.name == "EngineScript.properties" ? has(name.example, "{ properties = {") :
			separator == std::string::npos ? has(name.example, last + "(") : has(name.example, "." + last) || has(name.example, ":" + last);
		if (!used) problem("the example of " + name.name + " does not use it: " + name.example);
		const auto checked = call("script_check", remote::to_json(Json::object({{"asset", "Scripts/Line.lua"}, {"text", script}})));
		if (checked.find("findings")->size() != 0) problem("the example of " + name.name + ": " + remote::to_json(checked));
		Json arguments = Json::object({{"asset", "Scripts/Line.lua"}, {"text", script}, {"confirm", true}});
		const auto written = tools.call("script_write", arguments);
		if (written.is_error) {
			problem("the example of " + name.name + ": " + written.content[0].text);
			continue;
		}
		if (first) call("asset_assign", R"({"entity":8,"asset":"Scripts/Line.lua"})");
		first = false;
		call("play");
		call("pause");
		const auto stepped = tools.call("step", Json::object({{"ticks", 3}}));
		if (stepped.is_error) problem("the example of " + name.name + ": " + stepped.content[0].text);
		const auto state = call("game_state");
		if (state.find("script_error_count")->as_integer() != std::int64_t(0)) problem("the example of " + name.name + " fails: " + remote::to_json(*state.find("script_errors")));
		call("stop");
		++ran;
	}
	ENGINE_CHECK(ran > 100);
	std::printf("%zu lines of Lua ran\n", ran);
}

namespace {

// A script on the Third Person template's Player, played with a key held; what its property `said` is then.
std::string said_in_play(const std::string &name, const std::string &script, const std::string &input)
{
	const Scratch scratch(name);
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(scratch.project));
	ENGINE_REQUIRE(s.load(s.project_scene_path("Scenes/level.scene")));
	RemoteHost host;
	RemoteTools tools(s, host);
	const auto call = [&](std::string_view tool, const Json &arguments = Json::object({})) {
		const auto result = tools.call(tool, arguments);
		ENGINE_REQUIRE(result.content.size() == 1);
		if (result.is_error) problem(std::string(tool) + ": " + result.content[0].text);
		return result.content[0].text;
	};
	call("script_write", Json::object({{"asset", "Scripts/Said.lua"}, {"text", script}}));
	call("asset_assign", Json::object({{"entity", 8}, {"asset", "Scripts/Said.lua"}}));
	call("play");
	call("pause");
	call("game_input", remote::parse_json(input).value());
	const auto state = call("game_state");
	if (!has(state, "\"script_error_count\":0")) problem(state.substr(0, 3000));
	call("stop");
	const auto at = state.find("\"said\":\"");
	if (at == std::string::npos) return state;
	return state.substr(at + 8, state.find('"', at + 8) - at - 8);
}

} // namespace

// The front of a character and of a camera: what the lines of Lua call "ahead" is where they go and look.
ENGINE_TEST(ahead_is_where_a_character_walks_and_a_camera_looks)
{
	std::set<std::string> lines;
	for (const char *name : {"Quat:rotate", "Entity.world_rotation"}) lines.insert(std::ranges::find(guide::lua_names(), name, &guide::LuaName::name)->example);
	ENGINE_REQUIRE(lines.size() == 1);
	ENGINE_CHECK(has(guide::answer("characters", {}), "`self.entity.world_rotation:rotate(Vec3(0, 0, 1))` is ahead of it"));
	ENGINE_CHECK(has(*lines.begin(), "local ahead = self.entity.world_rotation:rotate(Vec3(0, 0, 1))"));
	for (const auto &text : {guide::answer("basics", {}), file_text(source / "Templates/Starter/AGENTS.md.in")}) ENGINE_CHECK(has(text, "A camera looks along its -Z") && has(text, "not turned") && has(text, "looks along +Z"));
	const std::string script = "local Said = { properties = { said = \"\" } }\nfunction Said:late_tick(dt)\n  " + *lines.begin() +
		"\n  local going = engine.character.velocity(self.entity)\n  local seen = engine.camera.entity().world_rotation:rotate(Vec3(0, 0, -1))\n"
		"  local flat = Vec3(seen.x, 0, seen.z):normalized()\n"
		"  self.said = string.format(\"%.2f %.2f %s\", ahead:dot(going:normalized()), flat:dot(engine.camera.forward()), going:length() > 3)\nend\nreturn Said\n";
	for (const char *way : {"MoveForward", "MoveLeft", "MoveBack"}) {
		const auto said = said_in_play("ahead", script, "{\"hold\":[\"" + std::string(way) + "\"],\"ticks\":60}");
		if (said != "1.00 1.00 true") problem(std::string(way) + ": " + said);
	}
}

// What the topics say of Lua itself, and of the mistakes in it.
ENGINE_TEST(what_the_topics_say_of_lua_is_so)
{
	const std::string script = R"(local Said = { properties = { said = "" } }
function Said:tick(dt)
  self.age = (self.age or 0) + dt
  if self.age < 0.5 or self.done then return end
  self.done = true
  local wrong = {}
  local function check(what, holds) if not holds then wrong[#wrong + 1] = what end end
  check("half a second is thirty ticks", engine.ticks() >= 29 and engine.ticks() <= 32)
  check("no io and no os", _G["io"] == nil and _G["os"] == nil)
  check("a fraction", math.type(10 / 2) == "float")
  check("a whole number", math.type(10 // 2) == "integer")
  local field = "positoin"
  check("no such field is nil", self.entity[field] == nil)
  check("a part of a value", not pcall(function() local p = "position"; self.entity[p].y = 2 end))
  local crate, destroy = engine.find("Crate 1"), "destroy"
  if crate then
    check("a point for a colon", not pcall(function() crate[destroy]() end))
    check("still there", crate.valid)
    crate:destroy()
  end
  self.said = #wrong == 0 and "all so" or table.concat(wrong, ", ")
end
return Said
)";
	ENGINE_CHECK_EQ(said_in_play("said", script, R"({"ticks":40})"), std::string("all so"));

	// The debugger takes the condition that `debugging` writes.
	const Scratch scratch("condition");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(scratch.project));
	RemoteHost host;
	RemoteTools tools(s, host);
	ENGINE_CHECK(has(guide::answer("debugging", {}), "`self.open == true`"));
	const auto set = tools.call("debug_breakpoints", remote::parse_json(R"({"script":"Scripts/Goal.lua","breakpoints":[{"line":32,"condition":"self.open == true"}]})").value());
	if (set.is_error || has(set.content[0].text, "\"error\"")) problem(set.content[0].text);
}

namespace {

// engine_editor.exe, hidden, on a project, and engine_mcp.exe talking to it as an assistant's client does.
struct Assistant {
	std::unique_ptr<engine::test::BackgroundChild> editor;
	std::unique_ptr<engine::test::TalkingChild> relay;
	int asked = 0;

	explicit Assistant(const Scratch &scratch)
	{
		const auto found = scratch.folder / "mcp";
		fs::create_directories(found);
		const auto programs = package::program_folder();
		editor = std::make_unique<engine::test::BackgroundChild>((programs / "engine_editor.exe").wstring(),
			std::vector<std::wstring>{L"--mcp", L"--project", scratch.project.wstring(), L"--hidden", L"--mcp-dir", found.wstring(), L"--config-dir", (scratch.folder / "config").wstring()},
			(scratch.folder / "editor.log").wstring());
		ENGINE_REQUIRE(editor->started);
		const auto file = found / (std::to_string(editor->pid()) + ".json");
		const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(90);
		while (!fs::exists(file) && editor->running() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(50));
		ENGINE_REQUIRE(fs::exists(file));
		relay = std::make_unique<engine::test::TalkingChild>((programs / "engine_mcp.exe").wstring(), std::vector<std::wstring>{L"--discovery-dir", found.wstring(), L"--project", scratch.project.wstring()});
		ENGINE_REQUIRE(relay->started);
	}

	// The answer's text, "<type>" for a picture; an error is a failure of the test.
	std::string call(const std::string &tool, const std::string &arguments = "{}")
	{
		const auto line = relay->ask("{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(++asked) + ",\"method\":\"tools/call\",\"params\":{\"name\":\"" + tool + "\",\"arguments\":" + arguments + "}}");
		const auto answer = remote::parse_json(line);
		const Json *result = answer ? answer.value().find("result") : nullptr;
		if (!result) {
			problem(tool + " " + arguments + ": " + line);
			return {};
		}
		const Json &content = (*result->find("content"))[0];
		const Json *text = content.find("text");
		const std::string said = text ? text->as_string() : "<" + content.find("type")->as_string() + ">";
		if (*result->find("isError") == Json(true)) problem(tool + " " + arguments + ": " + said);
		return said;
	}
};

struct InFolder { // Programs are started in this process's current folder.
	fs::path before = fs::current_path();
	explicit InFolder(const fs::path &folder) { fs::current_path(folder); }
	~InFolder() { fs::current_path(before); }
	InFolder(const InFolder &) = delete;
	InFolder &operator=(const InFolder &) = delete;
};

} // namespace

ENGINE_TEST(one_call_of_every_tool_works_as_the_guide_shows_it)
{
	const Scratch scratch("calls");
	Assistant assistant(scratch);
	std::set<std::string> called;
	std::map<std::string, std::string> said;
	for (const auto &call : calls_of(file_text(source / "docs/guide/calls.txt"))) {
		// Each is what the tool's answer shows.
		ENGINE_CHECK(std::ranges::count(guide::example_calls(call.tool), call.arguments) == 1);
		ENGINE_CHECK(has(guide::answer(call.tool, {}), "\n" + call.tool + " " + call.arguments + "\n"));
		called.insert(call.tool);
		said[call.tool] = assistant.call(call.tool, call.arguments);
	}
	ENGINE_CHECK_EQ(called.size(), remote::tool_table().size());
	// The answers of a few, so that a call that works but does something else is seen.
	const auto says = [&](const std::string &tool, const std::string &part) {
		if (!has(said[tool], part)) problem(tool + " does not say " + part + ": " + said[tool].substr(0, 400));
	};
	says("guide", "`engine.raycast(");
	says("entity_create", "\"id\":31");
	says("commands_list", "Edit.SnapToFloor");
	says("instances_get", "\"total\":2");
	says("script_check", "\"findings\":[]");
	says("tests_run", "\"passed\":1,\"failed\":0,\"errors\":0");
	says("debug_state", "\"line\":32");
	says("debug_variables", "radius");
	says("viewport_capture", "<image>");
	says("undo", "Delete");
}

ENGINE_TEST(the_topics_examples_work_as_written)
{
	const Scratch scratch("topics");
	const auto &project = scratch.project;
	// The files first, as the guide says: an open editor does not look for new ones.
	for (const auto &topic : guide::topics())
		for (const auto &block : blocks_of(topic.text)) {
			if (block.language != "text") continue;
			const auto &file = block.file;
			if (file == "a line of Game.project") write(project / "Game.project", file_text(project / "Game.project") + block.text);
			else {
				ENGINE_CHECK(!fs::exists(project / file));
				write(project / file, block.text);
			}
		}
	std::set<std::string> written;
	std::vector<Block> commands;
	{
		Assistant assistant(scratch);
		for (const auto &topic : guide::topics())
			for (const auto &block : blocks_of(topic.text)) {
				if (block.language == "mcp") {
					for (const auto &call : calls_of(block.text)) {
						auto said = assistant.call(call.tool, call.arguments);
						// The run starts with the editor's next frame, and stops at the breakpoint then.
						for (int i = 0; call.tool == "debug_state" && !has(said, "\"line\":32") && i < 200; ++i) {
							std::this_thread::sleep_for(std::chrono::milliseconds(20));
							said = assistant.call(call.tool, call.arguments);
						}
						if (call.tool == "debug_state" && !has(said, "\"line\":32")) problem("the breakpoint does not stop: " + said);
						if (call.tool == "script_profile" && !has(said, "/Game/Scripts/Goal\"")) problem("script_profile: " + said);
					}
				} else if (block.language == "lua") {
					const auto &file = block.file;
					ENGINE_REQUIRE(file.starts_with("Assets/"));
					const auto arguments = Json::object({{"asset", file.substr(7)}, {"text", block.text}});
					const auto checked = assistant.call("script_check", remote::to_json(arguments));
					if (!has(checked, "\"findings\":[]")) problem(file + ": " + checked);
					assistant.call("script_write", remote::to_json(arguments));
					written.insert(file.substr(15));
				} else if (block.language == "powershell") {
					commands.push_back(block);
				} else if (block.language != "text") {
					problem(topic.name + " has an example in " + block.language);
				}
			}
		ENGINE_CHECK((written == std::set<std::string>{"Door.lua", "Sign.lua", "Zone.lua", "Follower.lua", "Zoom.lua", "Treasure.lua", "Bob.lua", "Note.lua", "Lamp.lua", "Box.lua"}));
		// The ids the examples speak of are those they made.
		for (const auto &[id, name] : std::vector<std::pair<int, std::string>>{{8, "Player"}, {31, "Door"}, {32, "Heavy crate"}, {33, "Lamp"}, {34, "Lift"}, {35, "Barrel"}, {37, "Posts"}})
			ENGINE_CHECK(has(assistant.call("entity_get", "{\"id\":" + std::to_string(id) + "}"), "\"name\":\"" + name + "\""));
		if (has(assistant.call("scene_entities"), "Mistake")) problem("undo did not take back the last entity");

		// Everything written is put into the level, as the topics say, and played by the tests below.
		const auto create = [&](const std::string &name, const std::string &place, const std::string &more) {
			const auto made = remote::parse_json(assistant.call("entity_create", "{\"name\":\"" + name + "\",\"position\":[" + place + "]" + more + "}"));
			ENGINE_REQUIRE(made);
			return std::to_string(made.value().find("id")->as_unsigned().value_or(0));
		};
		const auto assign = [&](const std::string &id, const std::string &asset) { return assistant.call("asset_assign", "{\"entity\":" + id + ",\"asset\":\"" + asset + "\"}"); };
		assign("31", "Scripts/Door.lua");
		assign("33", "Scripts/Lamp.lua");
		// What the test does to things of the examples: hurts the barrel, puts the player elsewhere.
		assistant.call("script_write", remote::to_json(Json::object({{"asset", "Scripts/Hand.lua"}, {"text", R"(local Hand = {}
function Hand:tick(dt)
  if engine.input.pressed("Reload") then engine.find("Barrel"):damage(40) end
  if engine.input.pressed("Fire") then engine.game.controlled().position = Vec3(12, 0, -3) end
end
return Hand
)"}})));
		assign(create("Hand", "0, 0, 11", R"(,"mesh":"none")"), "Scripts/Hand.lua");
		assign(create("Zone", "-5, 1, 0", R"(,"mesh":"none","components":["COMPONENT Collider\nshape choice 1\nhalf_extents vector 1 1 1\nsensor bool 1\nevents bool 1\n"])"), "Scripts/Zone.lua");
		assign(create("Treasure", "4, 0.5, 4", ""), "Scripts/Treasure.lua");
		assign(create("Zoom", "0, 0, 9", R"(,"mesh":"none")"), "Scripts/Zoom.lua");
		assign(create("Bob", "9, 2, 5", ""), "Scripts/Bob.lua");
		assign(create("Note", "9, 2, 7", ""), "Scripts/Note.lua");
		const auto follower = create("Follower", "0, 0, 7", R"(,"components":["BEHAVIOR character_mover\ninput 0\n","COMPONENT Rigid Body\nkind choice 1\n","COMPONENT Collider\nshape choice 2\ncenter vector 0 0.9 0\nradius number 0.3\nhalf_height number 0.6\n","COMPONENT Animator\n"])");
		assign(follower, "models/Mannequin.glb");
		assign(follower, "Animation/Walker.animgraph");
		assign(follower, "Scripts/Follower.lua");
		assign(create("Chimney", "-9, 3, 5", R"(,"mesh":"none","components":["COMPONENT Particle Emitter\nauto_play bool 1\n"])"), "effects/smoke.effect");
		// The properties of a script as the topic writes them.
		const auto sign = create("Sign", "0, 1, 3", "");
		assign(sign, "Scripts/Sign.lua");
		const auto of_sign = remote::parse_json(assistant.call("entity_get", "{\"id\":" + sign + "}"));
		ENGINE_REQUIRE(of_sign);
		std::string script_line;
		for (const auto &component : of_sign.value().find("components")->items()) {
			const Json *text = component.is_object() ? component.find("text") : &component;
			if (text && text->as_string().starts_with("SCRIPT ")) script_line = first_line(text->as_string());
		}
		ENGINE_REQUIRE(!script_line.empty());
		std::string values = "\n", prose;
		blocks_of(std::ranges::find(guide::topics(), "properties", &guide::Topic::name)->text, &prose);
		for (auto value : in_backticks(prose)) // As the topic has them: `distance n 4`.
			if (const auto space = value.find(' '); space != std::string::npos && value.size() > space + 2 && value[space + 2] == ' ') {
				if (const auto asset = value.find("<id> \"<path>\""); asset != std::string::npos) value.replace(asset, 13, "6f9ee8089e763412 \"materials/crate.material\"");
				values += value + "\n";
			}
		ENGINE_CHECK_EQ(std::ranges::count(values, '\n'), std::ptrdiff_t(8));
		assistant.call("entity_set", remote::to_json(Json::object({{"id", std::int64_t(std::stoll(sign))}, {"component", script_line + values}})));
		assistant.call("scene_save");

		// The box, the chair and the note of the topics on interactive objects, by their own lines for the scene; the table by its `place`.
		const auto quoted_in = [&](const std::string &topic, const std::string &start) {
			std::string topic_prose;
			blocks_of(std::ranges::find(guide::topics(), topic, &guide::Topic::name)->text, &topic_prose);
			for (const auto &value : in_backticks(topic_prose))
				if (value.starts_with(start)) return value;
			problem(topic + " has no line " + start);
			return std::string();
		};
		const std::string box_line = quoted_in("interactions", "INTERACT 3 "), chair_line = quoted_in("seats", "INTERACT 6 "), note_line = quoted_in("carrying", "INTERACT 8 ");
		write(project / "Assets/objects/table.object", "ENGINE_OBJECT 1\nname \"Table\"\n" + quoted_in("carrying", "place top ") + "\n");
		write(project / "Assets/objects/table.object.meta", "version = 1\nid = 00000000000000c3\n");
		const auto id_in = [&](const std::string &asset) {
			const auto meta = file_text(project / "Assets" / (asset + ".meta"));
			const auto at = meta.find("id = ");
			ENGINE_REQUIRE(at != std::string::npos);
			return meta.substr(at + 5, 16);
		};
		ENGINE_REQUIRE(!box_line.empty());
		const std::string solid = " 0.5 0.5 1000 0.6 0 0 0 18446744073709551615 18446744073709551615\n";
		write(project / "Scenes/box.scene", "ENGINE_SCENE 8 10 9\nENTITY 1 0 \"Floor\" 0 -0.5 0 0 0 0 1 1 1 1\nENTITY 2 0 \"Player\" 0 0 3 0 1 0 0 1 1 1\nENTITY 3 0 \"Box\" 0 0 0 0 0 0 1 1 1 1\n"
			"ENTITY 4 3 \"Lid\" 0 0.5 -0.2 0 0 0 1 1 1 1\nENTITY 5 0 \"Eye\" 0 2 6 0 0 0 1 1 1 1\nENTITY 6 0 \"Chair\" -2 0 0 0 0 0 1 1 1 1\n"
			"ENTITY 7 0 \"Table\" 2 0 0 0 0 0 1 1 1 1\nENTITY 8 7 \"Note\" 0 0.757 0.15 0 0 0 1 1 1 1\nENTITY 9 7 \"Table Block\" 0 0.375 0 0 0 0 1 0.8 0.75 0.6\nCOMPONENTS 12\nCOLLIDER 1 box 0 0 0 0 0 0 1 10 0.5 10" + solid +
			"BODY 2 kinematic 0 0 0 0 0 0 0 0 1 0 0 0\nCOLLIDER 2 capsule 0 0.9 0 0 0 0 1 0.5 0.5 0.5 0.3 0.6 1000 0.6 0 0 0 18446744073709551615 18446744073709551615\nBEHAVIOR 2 character_mover 0\n" + box_line + "\n" + chair_line + "\n" + note_line +
			"\nINTERACT 7 00000000000000c3 \"objects/table.object\" \"table\" 0 0\nCOLLIDER 9 box 0 0 0 0 0 0 1 0.5 0.5 0.5" + solid + "SCRIPT 3 " + id_in("Scripts/Box.lua") + " \"Scripts/Box.lua\" 0\nCAMERA 5 60 0.05 300 1\nBEHAVIOR 5 third_person_camera 0\n");

		write(project / "Tests/examples.test", R"(test "The sign's reader is the player, and its text is the entity's own"
tick 2: expect "Sign" script text is "Hello"
tick 2: expect "Sign" script distance is 4
tick 2: expect "Sign" script offset is near 0 2 0 within 0.01
tick 2: expect "Sign" script reader is "Player"
tick 2: expect "Sign" script picture is not none
tick 2: expect "Sign" script shown is yes
tick 2: expect game last_event is "Hello"

test "The zone notices who comes in and who goes out"
tick 1-240: hold MoveLeft
tick 1: expect "Zone" script inside is yes within 100 ticks
tick 150: expect "Zone" script inside is no within 90 ticks
tick 240: expect game last_event is "You are in"

test "The treasure is taken, gives points and wins"
tick 1-100: hold MoveRight MoveBack
tick 1: expect game score is 100 within 100 ticks
tick 100: expect game phase is won
tick 100: expect "Treasure" is gone

test "The follower walks up and stops, and its graph shows it"
tick 20: expect "Follower" animation state is walk
tick 1: expect "Follower" near "Player" within 1.6 m within 240 ticks
tick 300: expect "Follower" animation state is idle
tick 300: expect "Follower" is not near "Player" within 1.2 m

test "The camera comes near while E is held, and Bob moves"
tick 1: expect "Zoom" script normal is 4
tick 10-60: hold Interact
tick 1: expect "Bob" y above 2.1 within 200 ticks
tick 1: expect "Bob" y below 1.9 within 200 ticks
tick 12: expect game last_event is "The key is under the mat"
tick 200: expect log has no "Content:"

test "The lamp goes out and on again"
tick 5: expect "Lamp" y near 3 within 0.01
tick 10: press Interact
tick 12: expect "Lamp" y below -400
tick 20: press Interact
tick 22: expect "Lamp" y near 3 within 0.01

test "The lift goes up and comes back, straight up from its place"
tick 1: expect "Lift" y above 3.1 within 200 ticks
tick 200: expect "Lift" y below 0.3 within 200 ticks
tick 1-300: expect "Lift" x near -8 within 0.01
tick 1-300: expect "Lift" z near -8 within 0.01

test "The barrel is hurt, goes, and it was the only target"
tick 5: expect game phase is playing
tick 10: press Reload
tick 15: expect "Barrel" is gone
tick 15: expect game score is 50
tick 15: expect game phase is won

test "Setting the position puts the player elsewhere at once, and it stays there"
tick 10: press Fire
tick 12-60: expect "Player" near 12 0 -3 within 0.05 m

test "The written scene plays by itself"
scene "Scenes/room.scene"
tick 1: expect "Crate" y below 0.6 within 120 ticks
tick 120: expect "Crate" y above 0.4
tick 120: expect log has no "Content:"

test "The box is opened, and its script knows who did it"
scene "Scenes/box.scene"
tick 5: use "box" open
tick 5: expect object "box" lid is open within 300 ticks
tick 5: expect "Box" script opened_by is "Player" within 400 ticks

test "One sits down on the chair, and gets up again"
scene "Scenes/box.scene"
tick 5: use "chair" sit
tick 5: expect actor posture is sitting within 400 ticks
tick 400: press MoveForward
tick 400: expect actor posture is standing within 200 ticks

test "The note is taken, read and put down"
scene "Scenes/box.scene"
tick 5: use "note" take
tick 5: expect actor left_hand is note within 400 ticks
tick 420: use "note" read
tick 420: expect object "note" seen is yes within 100 ticks
tick 530: interact leave
tick 560: use "note" put
tick 560: expect actor left_hand is none within 200 ticks
)");
		// One call plays as many as fit in its time; the next begins where it left off.
		std::int64_t passed = 0;
		std::string names;
		for (std::optional<std::int64_t> from = 0; from;) {
			const auto tests = assistant.call("tests_run", "{\"cursor\":" + std::to_string(*from) + "}");
			const auto read = remote::parse_json(tests);
			ENGINE_REQUIRE(read);
			if (!has(tests, "\"failed\":0,\"errors\":0")) problem("tests_run: " + tests);
			passed += read.value().find("passed")->as_integer().value_or(0);
			names += tests;
			const Json *next = read.value().find("next_cursor");
			from = next ? next->as_integer() : std::nullopt;
		}
		ENGINE_CHECK_EQ(passed, std::int64_t(19)); // The template's five, one of the topic `tests`, and the thirteen above.
		ENGINE_CHECK(has(names, "E opens the door, and it stays open"));
		assistant.call("play");
		assistant.call("pause");
		assistant.call("step", "{\"ticks\":60}");
		const auto state = assistant.call("game_state");
		if (!has(state, "\"content_problems\":[]") || !has(state, "\"script_error_count\":0")) problem("game_state: " + state.substr(0, 2000));
		assistant.call("stop");
		const auto scripts = assistant.call("scripts_check");
		if (has(scripts, "\"severity\"")) problem("scripts_check: " + scripts);
	}

	// The commands, in the project's folder, by PowerShell.
	const InFolder here(project);
	wchar_t system[MAX_PATH]{};
	ENGINE_REQUIRE(GetSystemDirectoryW(system, MAX_PATH) != 0);
	const auto powershell = fs::path(system) / "WindowsPowerShell/v1.0/powershell.exe";
	std::size_t ran = 0;
	for (const auto &topic : guide::topics())
		for (const auto &block : blocks_of(guide::answer(topic.name, package::program_folder())))
			if (block.language == "powershell") {
				ENGINE_CHECK(has(block.text, " --headless ") || has(block.text, " --package ")); // Neither opens a window.
				std::string command = block.text;
				command.back() = ';';
				command += " exit $LASTEXITCODE";
				const auto run = engine::test::run_child(powershell.wstring(), {L"-NoProfile", L"-NonInteractive", L"-Command", fs::path(std::u8string(command.begin(), command.end())).wstring()}, {});
				if (!run.started || run.timed_out || run.exit_code != 0) problem(block.text + "ended with " + std::to_string(run.exit_code) + "\n" + run.out + run.err);
				++ran;
			}
	ENGINE_CHECK_EQ(ran, commands.size());
	ENGINE_CHECK_EQ(ran, std::size_t(2));
	const auto state = remote::parse_json(file_text(project / "Saved/state.json"));
	ENGINE_REQUIRE(state);
	ENGINE_CHECK(*state.value().find("tick") == Json(120));
	ENGINE_CHECK(*state.value().find("script_error_count") == Json(0));
	ENGINE_CHECK(fs::file_size(project / "Saved/picture.png") > 1000);
	ENGINE_CHECK(fs::exists(project / "Saved/Game/Guided.exe") && fs::exists(project / "Saved/Game/Guided.pak"));
}
