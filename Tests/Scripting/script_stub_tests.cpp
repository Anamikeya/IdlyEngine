// docs/lua/engine.lua, the LuaLS stubs of the scripting API, against the bindings a real runtime makes (Milestone 10,
// slice 0). Both ways: every name a script can reach has a stub, and every stub names something that is there. The
// conventions the stub file follows are at its top.
#include "engine/test/test.h"

#include <engine/scripting/script_loader.h>
#include <engine/scripting/script_runtime.h>
#include <engine/scripting/script_types.h>

#include <cctype>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifndef GAMEENGINE_TEST_LUA_STUBS
#error "GAMEENGINE_TEST_LUA_STUBS must name docs/lua/engine.lua (Tests/CMakeLists.txt)"
#endif

using namespace engine;
using namespace engine::scripting;

namespace {

// Walks what a script sees and prints one dotted name per line: every global that is not Lua's own and each key under
// it, recursively; and for a usertype (a global table with a metatable whose call makes a userdata), the plain keys of
// its values' metatable, where sol2 puts every field, property and method. sol2's own entries are left out.
const char* walker_script = R"lua(
local lua_own = {}
for _, name in ipairs({"_G", "_VERSION", "base", "assert", "collectgarbage", "coroutine", "error", "getmetatable", "ipairs",
	"load", "math", "next", "pairs", "pcall", "rawequal", "rawget", "rawlen", "rawset", "select", "setmetatable",
	"string", "table", "tonumber", "tostring", "type", "utf8", "xpcall"}) do
	lua_own[name] = true
end
local sol2_own = {new = true, next = true, class_check = true, class_cast = true}
local function plain(key)
	return type(key) == "string" and key:match("^[%a_][%w_]*$") ~= nil and key:sub(1, 2) ~= "__"
end
local names, seen = {}, {}
-- sol2 opens the base library as a global "base" that is _G itself, so _G is never walked into.
seen[_G] = true
local function walk(prefix, t)
	if seen[t] then return end
	seen[t] = true
	for key, value in next, t do
		if plain(key) then
			local name = prefix .. "." .. key
			names[#names + 1] = name
			if type(value) == "table" and getmetatable(value) == nil then walk(name, value) end
		end
	end
end
for key, value in next, _G do
	if plain(key) and not lua_own[key] then
		names[#names + 1] = key
		if type(value) == "table" then
			if getmetatable(value) == nil then
				walk(key, value)
			else
				local made, instance = pcall(value)
				local meta = made and type(instance) == "userdata" and getmetatable(instance)
				if type(meta) == "table" then
					for member in next, meta do
						if plain(member) and not sol2_own[member] then names[#names + 1] = key .. "." .. member end
					end
				end
			end
		end
	end
end
print(table.concat(names, "\n"))
return {}
)lua";

std::set<std::string> live_names(std::string& problem)
{
	const std::map<std::string, std::string, std::less<>> scripts{{"/Game/Scripts/StubWalker", walker_script}};
	ScriptRuntime runtime(memory_loader(scripts));
	const auto loaded = runtime.load("/Game/Scripts/StubWalker");
	std::set<std::string> names;
	if (!loaded) {
		problem = "the walker script failed: " + loaded.error().message;
		return names;
	}
	for (const auto& line : runtime.take_output()) {
		std::istringstream lines(line.text);
		for (std::string name; std::getline(lines, name);)
			if (!name.empty()) names.insert(name);
	}
	// The class a script returns is the script's own table, so it cannot be walked: its contract is these names.
	names.insert("EngineScript");
	names.insert("EngineScript.entity");
	names.insert("EngineScript.properties");
	for (const char* callback : callback_names) names.insert(std::string("EngineScript.") + callback);
	return names;
}

bool is_name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// `engine.horde.spawn` from the front of `text`: names joined by '.' (or ':', read as '.'). Empty when it starts with
// no name.
std::string dotted_name(std::string_view text, std::size_t& end)
{
	std::string name;
	std::size_t at = 0;
	if (text.empty() || !(std::isalpha(static_cast<unsigned char>(text[0])) || text[0] == '_')) {
		end = 0;
		return name;
	}
	while (at < text.size()) {
		if (is_name_char(text[at])) {
			name += text[at++];
		} else if ((text[at] == '.' || text[at] == ':') && at + 1 < text.size() && is_name_char(text[at + 1])) {
			name += '.';
			++at;
		} else {
			break;
		}
	}
	end = at;
	return name;
}

// The names the stub file declares, by the conventions at its top.
std::set<std::string> stub_names(const std::string& text)
{
	std::set<std::string> names;
	bool in_class = false;
	std::vector<std::string> fields;
	std::istringstream lines(text);
	for (std::string line; std::getline(lines, line);) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		const std::string_view view(line);
		if (view.starts_with("---@class ")) {
			in_class = true;
			fields.clear();
			continue;
		}
		if (view.starts_with("---@field ")) {
			if (in_class) {
				std::size_t end = 0;
				const std::string field = dotted_name(view.substr(10), end);
				if (!field.empty()) fields.push_back(field);
			}
			continue;
		}
		if (view.starts_with("---")) continue; // Other annotations and doc lines keep a class block going.
		std::string declared;
		if (view.starts_with("function ")) {
			std::size_t end = 0;
			const std::string name = dotted_name(view.substr(9), end);
			if (!name.empty() && view.substr(9 + end).starts_with("(")) names.insert(name);
		} else {
			std::size_t end = 0;
			const std::string name = dotted_name(view, end);
			std::size_t at = end;
			while (at < view.size() && (view[at] == ' ' || view[at] == '\t')) ++at;
			if (!name.empty() && at < view.size() && view[at] == '=' && (at + 1 >= view.size() || view[at + 1] != '=')) {
				names.insert(name);
				declared = name;
			}
		}
		if (in_class && !declared.empty())
			for (const auto& field : fields) names.insert(declared + "." + field);
		in_class = false;
		fields.clear();
	}
	return names;
}

std::string listed(const std::vector<std::string>& names)
{
	std::string text;
	for (const auto& name : names) text += "\n    " + name;
	return text;
}

} // namespace

ENGINE_TEST(the_lua_stubs_name_every_binding_and_nothing_else)
{
	std::ifstream file(GAMEENGINE_TEST_LUA_STUBS, std::ios::binary);
	ENGINE_REQUIRE(file.good());
	std::ostringstream read;
	read << file.rdbuf();
	const std::string text = read.str();
	ENGINE_CHECK(text.starts_with("---@meta"));

	std::string problem;
	const std::set<std::string> live = live_names(problem);
	if (!problem.empty()) engine::test::report_failure(__FILE__, __LINE__, problem);
	ENGINE_REQUIRE(problem.empty());
	// The walk must have seen the bindings at all, or the comparison below proves nothing.
	ENGINE_CHECK(live.contains("engine.find"));
	ENGINE_CHECK(live.contains("engine.horde.spawn"));
	ENGINE_CHECK(live.contains("Vec3.length"));
	ENGINE_CHECK(live.contains("Entity.position"));

	const std::set<std::string> stubbed = stub_names(text);
	std::vector<std::string> unstubbed, gone;
	for (const auto& name : live)
		if (!stubbed.contains(name)) unstubbed.push_back(name);
	for (const auto& name : stubbed)
		if (!live.contains(name)) gone.push_back(name);
	if (!unstubbed.empty())
		engine::test::report_failure(__FILE__, __LINE__,
			"bound for Lua but missing from docs/lua/engine.lua (add a stub, see the file's top):" + listed(unstubbed));
	if (!gone.empty())
		engine::test::report_failure(__FILE__, __LINE__,
			"in docs/lua/engine.lua but not bound (remove or rename the stub):" + listed(gone));
	ENGINE_CHECK(unstubbed.empty());
	ENGINE_CHECK(gone.empty());
}

ENGINE_TEST(the_stub_reader_follows_the_conventions)
{
	const std::string text = "---@meta\n"
		"---@class Thing\n"
		"---@overload fun(): Thing\n"
		"---@field size number A size.\n"
		"---@field label? string\n"
		"Thing = {}\n"
		"function Thing:grow(by) end\n"
		"function Thing.make() end\n"
		"---@class Shape\n"
		"---@field corners integer\n"
		"\n"
		"---@class engine.extra\n"
		"engine.extra = {}\n"
		"function engine.extra.go(a, b) end\n"
		"-- function commented.out() end\n"
		"if a == b then end\n";
	const std::set<std::string> names = stub_names(text);
	const std::set<std::string> expected{"Thing", "Thing.size", "Thing.label", "Thing.grow", "Thing.make", "engine.extra",
		"engine.extra.go"};
	ENGINE_CHECK(names == expected);
}
