// docs/lua/engine.lua, the LuaLS stubs of the scripting API, against the bindings a real runtime makes (Milestone 10,
// slice 0). Both ways: every name a script can reach has a stub, and every stub names something that is there. The
// conventions the stub file follows are at its top. Since Milestone 13 the types too: the script checker knows the engine
// from this file, so every function, field and operator is tried with every kind of value (slice 2b).
#include "engine/test/test.h"

#include "stub_host.h"

#include <engine/remote/guide.h>
#include <engine/scripting/api_model.h>
#include <engine/scripting/script_loader.h>
#include <engine/scripting/script_runtime.h>
#include <engine/scripting/script_types.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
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

bool contains(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }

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

// ---- Types ----

using check::ApiFunction;
using check::ApiModel;
using check::Member;
using check::Owner;
using check::Param;
using check::StubType;

// One value of every kind, as Lua writes it in the script below, and what `kind` there calls it.
struct Sample {
	const char* text;
	const char* kind;
};
constexpr Sample samples[] = {{"nil", "nil"}, {"true", "boolean"}, {"1", "integer"}, {"1.5", "float"}, {"2.0", "float"}, {"'5'", "string"},
	{"{}", "table"}, {"print", "function"}, {"Vec3()", "Vec3"}, {"Color()", "Color"}, {"Quat()", "Quat"}, {"Asset()", "Asset"}, {"me", "Entity"}};

const char* prelude = R"lua(
local kinds = {}
for name, make in pairs({Vec3 = Vec3, Color = Color, Quat = Quat, Asset = Asset, Entity = Entity}) do kinds[getmetatable(make())] = name end
local function kind(value)
	if type(value) == "number" then return math.type(value) end
	if type(value) == "userdata" then return kinds[getmetatable(value)] or "userdata" end
	return type(value)
end
local lines = {}
local function try(f, ...)
	local got = table.pack(pcall(f, ...))
	local line = got[1] and "ok" or "refused"
	if got[1] then for i = 2, got.n do line = line .. " " .. kind(got[i]) end end
	lines[#lines + 1] = line
end
local Tries = {}
function Tries:start()
	local me = SPAWNS and engine.spawn(self.entity) or self.entity
	TRIES
	print("#" .. table.concat(lines, "\n"))
end
return Tries
)lua";

std::string replaced(std::string text, std::string_view what, std::string_view with)
{
	text.replace(text.find(what), what.size(), with);
	return text;
}

// Runs each piece of Lua, the body of a function, by itself in a running script. What each gives: "refused" when it
// raised an error, else "ok" and the kind of each value it returned.
std::vector<std::string> tried(const std::vector<std::string>& bodies, StubHost& host)
{
	std::vector<std::string> results;
	for (std::size_t from = 0; from < bodies.size(); from += 100) {
		const std::size_t to = std::min(from + 100, bodies.size());
		std::string tries;
		for (std::size_t i = from; i < to; ++i) tries += "try(function() " + bodies[i] + " end)\n";
		const std::map<std::string, std::string, std::less<>> scripts{{"/Game/Scripts/Module", "return {}"},
			{"/Game/Scripts/Tries", replaced(replaced(prelude, "SPAWNS", host.some() ? "false" : "true"), "TRIES", tries)}};
		ScriptRuntime runtime(memory_loader(scripts), {}, 1, &host);
		const auto loaded = runtime.load("/Game/Scripts/Tries");
		if (!loaded) {
			engine::test::report_failure(__FILE__, __LINE__, loaded.error().message);
			return std::vector<std::string>(bodies.size());
		}
		ENGINE_CHECK(runtime.attach(1, "/Game/Scripts/Tries"));
		runtime.call("start");
		for (const auto& error : runtime.take_errors()) engine::test::report_failure(__FILE__, __LINE__, error.located());
		for (const auto& line : runtime.take_output()) {
			if (!line.text.starts_with("#")) continue; // What a tried print or log wrote.
			std::istringstream lines(line.text.substr(1));
			for (std::string result; std::getline(lines, result);) results.push_back(result);
		}
	}
	if (results.size() != bodies.size()) {
		engine::test::report_failure(__FILE__, __LINE__, std::to_string(results.size()) + " results of " + std::to_string(bodies.size()));
		results.resize(bodies.size());
	}
	return results;
}

bool allows(const ApiModel& api, const StubType& type, std::string_view kind)
{
	if (type.any) return true;
	if (kind == "nil") return type.nil;
	if (kind == "boolean") return (type.basic & check::Boolean) != 0;
	if (kind == "integer") return (type.basic & check::Integer) != 0;
	if (kind == "float") return (type.basic & check::Float) != 0;
	if (kind == "string") return (type.basic & check::Text) != 0;
	if (kind == "function") return (type.basic & check::Callable) != 0;
	const auto owner_is = [&](auto test) { return std::ranges::any_of(type.owners, [&](int i) { return test(api.owners[static_cast<std::size_t>(i)]); }); };
	// A list, a RaycastHit and a script are tables to Lua.
	if (kind == "table") return (type.basic & check::Table) != 0 || type.element >= 0 || owner_is([](const Owner& o) { return o.kind != Owner::Kind::Type; });
	return owner_is([&](const Owner& o) { return o.name == kind; });
}

// A value that is right for a parameter.
std::string right(const ApiModel& api, const Param& param)
{
	if (param.type.names == check::NameKind::Script) return "'/Game/Scripts/Module'";
	for (const Sample& sample : samples)
		if (std::string_view(sample.kind) != "nil" && allows(api, param.type, sample.kind)) return sample.text;
	return "nil";
}

std::vector<std::string> right_arguments(const ApiModel& api, const std::vector<Param>& params)
{
	std::vector<std::string> made;
	for (const Param& param : params) made.push_back(right(api, param));
	return made;
}

// A value of a type, by its name.
std::string value_of(std::string_view type) { return type == "Entity" ? "me" : std::string(type) + "()"; }

std::string call(const std::string& name, const std::vector<std::string>& arguments)
{
	std::string text = name;
	if (const std::size_t colon = name.find(':'); colon != std::string::npos) text = "(" + value_of(name.substr(0, colon)) + ")" + name.substr(colon);
	text += "(";
	for (std::size_t i = 0; i < arguments.size(); ++i) text += (i ? ", " : "") + arguments[i];
	return text + ")";
}

struct Try {
	std::string what;
	std::string body;
	bool refused = false; // What it should be.
};

// Runs them all and tells each that did not go as it should. What they gave.
std::vector<std::string> expect(const std::vector<Try>& tries, StubHost& host)
{
	std::vector<std::string> bodies;
	for (const Try& each : tries) bodies.push_back(each.body);
	const std::vector<std::string> results = tried(bodies, host);
	for (std::size_t i = 0; i < tries.size(); ++i)
		if ((results[i] == "refused") != tries[i].refused)
			engine::test::report_failure(__FILE__, __LINE__, tries[i].what + ": " + tries[i].body + " gives '" + results[i] + "'");
	return results;
}

// The engine's functions but the callbacks, which it calls itself.
std::vector<const ApiFunction*> engine_functions(const ApiModel& api)
{
	std::vector<const ApiFunction*> found;
	for (const ApiFunction& function : api.functions)
		if (function.checked && (api.script < 0 || function.owner != api.script)) found.push_back(&function);
	return found;
}

// Everything that takes arguments: the functions, and the types' constructors.
struct Callee {
	std::string name;
	std::vector<Param> params;
	bool constructor = false;
};
std::vector<Callee> callees(const ApiModel& api)
{
	std::vector<Callee> found;
	for (const ApiFunction* function : engine_functions(api))
		if (!function->signature.vararg) found.push_back({function->name, function->signature.params, false});
	for (const Owner& owner : api.owners)
		for (const auto& signature : owner.constructors) found.push_back({owner.name, signature.params, true});
	return found;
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

// ---- Types (Milestone 13, slice 2b) ----

ENGINE_TEST(the_checker_holds_the_stub_file_and_reads_all_of_it)
{
	std::ifstream file(GAMEENGINE_TEST_LUA_STUBS, std::ios::binary);
	const std::string text{std::istreambuf_iterator<char>(file), {}};
	ENGINE_CHECK(!text.empty());
	ENGINE_CHECK(check::engine_stub() == text);
	const ApiModel& api = check::engine_api();
	for (const auto& problem : api.problems) engine::test::report_failure(__FILE__, __LINE__, problem);
	// The same names as the other test's reader finds.
	std::set<std::string> names;
	const std::set<std::string> lua_own{"math", "string", "table", "utf8", "coroutine"};
	const auto add = [&](const auto& self, const std::string& prefix, const std::map<std::string, Member, std::less<>>& members) -> void {
		for (const auto& [name, member] : members) {
			const bool lua = prefix.empty() && (lua_own.contains(name) || (member.kind == Member::Kind::Value) ||
				(member.kind == Member::Kind::Function && !api.functions[static_cast<std::size_t>(member.index)].checked));
			if (lua) continue;
			names.insert(prefix + name);
			if (member.kind == Member::Kind::Table) self(self, prefix + name + ".", api.owners[static_cast<std::size_t>(member.index)].members);
		}
	};
	add(add, "", api.globals);
	ENGINE_REQUIRE(api.script >= 0);
	names.insert("EngineScript");
	add(add, "EngineScript.", api.owners[static_cast<std::size_t>(api.script)].members);
	const std::set<std::string> stubbed = stub_names(text);
	for (const auto& name : stubbed)
		if (!names.contains(name)) engine::test::report_failure(__FILE__, __LINE__, "the checker has not read " + name);
	ENGINE_CHECK_EQ(names.size(), stubbed.size());
	const std::vector<std::string> called(std::begin(callback_names), std::end(callback_names));
	ENGINE_CHECK(std::set<std::string>(called.begin(), called.end()) == std::set<std::string>(api.callbacks.begin(), api.callbacks.end()));
}

// The MCP tool `guide` reads the stub file by itself, to show a function with its signature (Milestone 14, slice T3): the same names as
// the checker has, each function with the same parameters, optional ones marked, and read-only fields said to be so.
ENGINE_TEST(the_guide_knows_every_function_with_its_parameters)
{
	for (const auto& problem : engine::remote::guide::problems()) engine::test::report_failure(__FILE__, __LINE__, problem);
	const auto dotted = [](std::string name) { std::ranges::replace(name, ':', '.'); return name; };
	std::ifstream file(GAMEENGINE_TEST_LUA_STUBS, std::ios::binary);
	const std::string text{std::istreambuf_iterator<char>(file), {}};
	std::map<std::string, const engine::remote::guide::LuaName*> known;
	std::set<std::string> names;
	for (const auto& name : engine::remote::guide::lua_names()) {
		known[name.name] = &name;
		if (!names.insert(dotted(name.name)).second) engine::test::report_failure(__FILE__, __LINE__, "twice: " + name.name);
	}
	// `RaycastHit` and its like are no globals: the stub reader of this test leaves the ones without a value out.
	for (const auto& name : stub_names(text))
		if (!names.contains(name)) engine::test::report_failure(__FILE__, __LINE__, "the guide does not know " + name);

	const ApiModel& api = check::engine_api();
	std::size_t functions = 0, fields = 0;
	for (const auto& function : api.functions) {
		if (!function.checked && function.name != "print") continue; // Lua's own.
		const auto found = known.find(function.name);
		if (found == known.end()) {
			engine::test::report_failure(__FILE__, __LINE__, "the guide does not know " + function.name);
			continue;
		}
		// "name(" and each parameter as "a: " or "a?: ", in order.
		const std::string& signature = found->second->signature;
		std::size_t at = function.name.size() + 1;
		ENGINE_CHECK(signature.starts_with(function.name + "("));
		for (const auto& param : function.signature.params) {
			const auto part = param.name + (param.optional ? "?: " : ": ");
			const auto next = signature.find(part, at);
			if (next == std::string::npos) {
				engine::test::report_failure(__FILE__, __LINE__, "no \"" + part + "\" in " + signature);
				break;
			}
			at = next + part.size();
		}
		ENGINE_CHECK_EQ(signature.find("): ") != std::string::npos, !function.returns.empty());
		++functions;
	}
	for (const auto& owner : api.owners)
		for (const auto& [name, member] : owner.members) {
			if (member.kind != Member::Kind::Value || owner.kind == check::Owner::Kind::Library) continue;
			const auto found = known.find(owner.name + "." + name);
			if (found == known.end()) {
				engine::test::report_failure(__FILE__, __LINE__, "the guide does not know " + owner.name + "." + name);
				continue;
			}
			ENGINE_CHECK_EQ(found->second->about.starts_with("Read only"), member.read_only);
			++fields;
		}
	ENGINE_CHECK(functions > 70);
	ENGINE_CHECK(fields > 25);
}

ENGINE_TEST(a_stub_the_checker_cannot_follow_is_told)
{
	const auto problem = [](const std::string& text) {
		const ApiModel model(text);
		return model.problems.empty() ? std::string("none") : model.problems.front();
	};
	const std::string start = "---@class T\nT = {}\n";
	ENGINE_CHECK_EQ(problem(start + "---@param a number\nfunction T.f(a) end\n"), std::string("none"));
	ENGINE_CHECK(problem(start + "function T.f(a) end\n") != "none");
	ENGINE_CHECK(problem(start + "---@param b number\nfunction T.f(a) end\n") != "none");
	ENGINE_CHECK(problem(start + "---@param a number\n---@param b number\nfunction T.f(a) end\n") != "none");
	ENGINE_CHECK(problem(start + "---@return Thing\nfunction T.f() end\n") != "none");
	ENGINE_CHECK(problem(start + "function U.f() end\n") != "none");
	ENGINE_CHECK(problem("U = {}\n") != "none");
	ENGINE_CHECK(problem("U = {\n") != "none");
}

// Every parameter with every kind of value: what its type names is taken, and what it does not is refused. The bindings
// let two things pass, and docs/lua/engine.lua says so at its top: an optional argument of another type counts as not
// given, and what comes after the last parameter is ignored, but by the types' constructors.
ENGINE_TEST(every_function_refuses_the_arguments_its_stub_forbids)
{
	const ApiModel& api = check::engine_api();
	StubHost host;
	std::vector<Try> tries;
	std::size_t wrong = 0, missing = 0, ignored = 0, extra = 0;
	for (const Callee& callee : callees(api)) {
		const std::vector<std::string> good = right_arguments(api, callee.params);
		tries.push_back({"right arguments", call(callee.name, good)});
		std::size_t needed = 0;
		for (std::size_t i = 0; i < callee.params.size(); ++i) {
			const Param& param = callee.params[i];
			if (!param.optional) needed = i + 1;
			for (const Sample& sample : samples) {
				if (std::string_view(sample.kind) == "nil") continue;
				std::vector<std::string> given = good;
				given[i] = sample.text;
				if (allows(api, param.type, sample.kind)) {
					if (param.type.names == check::NameKind::Script) continue; // No script has that name.
					tries.push_back({param.name + " may be " + sample.kind, call(callee.name, given)});
				} else if (param.optional && !callee.constructor) {
					tries.push_back({param.name + " is optional: " + sample.kind + " counts as not given", call(callee.name, given)});
					++ignored;
				} else {
					tries.push_back({param.name + " may not be " + sample.kind, call(callee.name, given), true});
					++wrong;
				}
			}
			std::vector<std::string> given = good;
			given[i] = "nil";
			// Color(1, 1, 1, nil) is refused, though Color(1, 1, 1) is not: sol2 counts a constructor's arguments.
			tries.push_back({param.name + " is nil", call(callee.name, given), !param.optional || callee.constructor});
		}
		for (std::size_t count = 0; count < callee.params.size(); ++count) {
			if (count == 0 && callee.constructor) continue; // Each type can be made from nothing.
			tries.push_back({"only " + std::to_string(count), call(callee.name, {good.begin(), good.begin() + static_cast<std::ptrdiff_t>(count)}), count < needed});
			if (count < needed) ++missing;
		}
		if (callee.constructor && callee.params.empty()) continue; // One more is another constructor's.
		std::vector<std::string> given = good;
		given.push_back("1");
		tries.push_back({"one too many", call(callee.name, given), callee.constructor});
		++extra;
	}
	const auto results = expect(tries, host);
	// What the bindings let pass, for whoever runs this by hand.
	for (std::size_t i = 0; i < tries.size(); ++i)
		if (tries[i].what == "one too many" || contains(tries[i].what, "is optional"))
			std::printf("%-8s %s   (%s)\n", results[i] == "refused" ? "refused" : "ignored", tries[i].body.c_str(), tries[i].what.c_str());
	std::printf("%zu calls: %zu of a wrong type and %zu without a needed argument, all refused; %zu optional ones of a wrong type, ignored; %zu with one too many\n",
		tries.size(), wrong, missing, ignored, extra);
	ENGINE_CHECK(wrong > 500);
	ENGINE_CHECK(missing > 30);
	ENGINE_CHECK(ignored > 50);

	// "Counts as not given", in what arrives.
	const auto spawned = tried({"assert(engine.horde.spawn(me, 5) == 5)", "assert(engine.horde.spawn(me, 'x') == 1)", "assert(engine.horde.spawn(me, 2.0) == 1)"}, host);
	ENGINE_CHECK(spawned == std::vector<std::string>(3, "ok"));
	tried({"engine.game.add_score(1, 'text')"}, host);
	ENGINE_CHECK_EQ(host.last_message, std::string("text"));
	tried({"engine.game.add_score(1, 5)"}, host);
	ENGINE_CHECK_EQ(host.last_message, std::string());
}

ENGINE_TEST(functions_give_what_their_stubs_say)
{
	const ApiModel& api = check::engine_api();
	std::set<std::string> nil_seen;
	for (const StubHost::Has has : {StubHost::Has::All, StubHost::Has::Nothing, StubHost::Has::Debris}) {
		StubHost host(has);
		std::vector<Try> tries;
		std::vector<const StubType*> types;
		const auto add = [&](const std::string& what, const std::string& body, const StubType& type) {
			tries.push_back({what, body});
			types.push_back(&type);
			// Into what it gives: a list's values, a RaycastHit's fields.
			if (type.element >= 0 && host.some()) {
				static const auto of_owner = [](int owner) {
					StubType made;
					made.owners.push_back(owner);
					return made;
				};
				static std::map<int, StubType> elements;
				tries.push_back({what + "[1]", "return (" + body.substr(7) + ")[1]"});
				types.push_back(&elements.emplace(type.element, of_owner(type.element)).first->second);
			}
			for (const int index : type.owners) {
				const Owner& owner = api.owners[static_cast<std::size_t>(index)];
				if (owner.kind != Owner::Kind::Shape || !host.some()) continue;
				for (const auto& [name, member] : owner.members) {
					tries.push_back({owner.name + "." + name, "return (" + body.substr(7) + ")." + name});
					types.push_back(&member.type);
				}
			}
		};
		std::vector<Try> silent;
		for (const ApiFunction* function : engine_functions(api)) {
			const std::string body = "return " + call(function->name, right_arguments(api, function->signature.params));
			if (function->returns.empty()) silent.push_back({function->name, body});
			else add(function->name, function->returns.size() == 1 ? body : "return (" + body.substr(7) + ")", function->returns[0]);
			// Each of several values, and no more of them than the stub says.
			for (std::size_t i = 1; i < function->returns.size(); ++i)
				add(function->name + '#' + std::to_string(i + 1), "return (select(" + std::to_string(i + 1) + ", " + body.substr(7) + "))", function->returns[i]);
			if (function->returns.size() > 1)
				silent.push_back({function->name, "assert(select('#', " + body.substr(7) + ") == " + std::to_string(function->returns.size()) + ")"});
		}
		for (const Owner& owner : api.owners) {
			if (owner.kind != Owner::Kind::Type) continue;
			for (const auto& [name, member] : owner.members)
				if (member.kind == Member::Kind::Value) add(owner.name + "." + name, "return (" + value_of(owner.name) + ")." + name, member.type);
		}
		const auto results = expect(tries, host);
		for (std::size_t i = 0; i < tries.size(); ++i) {
			const std::string kind = results[i].size() > 3 ? results[i].substr(3) : "nothing";
			if (kind == "nil") nil_seen.insert(tries[i].what);
			if (!allows(api, *types[i], kind))
				engine::test::report_failure(__FILE__, __LINE__, tries[i].what + ": " + tries[i].body + " gives " + kind + ", which its stub does not say");
		}
		for (const std::string& result : expect(silent, host)) ENGINE_CHECK_EQ(result, std::string("ok"));
	}
	// Whatever is marked `?` can be nil. The parameter's kind is told by its graph, and `any` by nobody.
	const auto check_nil = [&](const std::string& name, const StubType& type) {
		if (type.nil && !type.any && !nil_seen.contains(name)) engine::test::report_failure(__FILE__, __LINE__, name + " is never nil");
	};
	for (const ApiFunction* function : engine_functions(api))
		for (std::size_t i = 0; i < function->returns.size(); ++i) check_nil(function->name + (i ? '#' + std::to_string(i + 1) : ""), function->returns[i]);
	for (const Owner& owner : api.owners)
		if (owner.kind == Owner::Kind::Type || owner.kind == Owner::Kind::Shape)
			for (const auto& [name, member] : owner.members) check_nil(owner.name + "." + name, member.type);
}

ENGINE_TEST(fields_can_be_set_as_their_stubs_say)
{
	const ApiModel& api = check::engine_api();
	StubHost host;
	std::vector<Try> tries;
	std::size_t read_only = 0;
	for (const Owner& owner : api.owners) {
		if (owner.kind != Owner::Kind::Type) continue;
		const std::string value = "local value = " + value_of(owner.name) + " value.";
		for (const auto& [name, member] : owner.members) {
			if (member.kind != Member::Kind::Value) continue;
			read_only += member.read_only;
			for (const Sample& sample : samples) {
				// Not even nil: `velocity` can be nil when it is read, but not be set to it.
				const bool taken = !member.read_only && std::string_view(sample.kind) != "nil" && allows(api, member.type, sample.kind);
				tries.push_back({owner.name + "." + name, value + name + " = " + sample.text, !taken});
			}
		}
		tries.push_back({"no such field", value + "no_such_field = 1", true});
		tries.push_back({"no such field reads as nil", "assert((" + value_of(owner.name) + ").no_such_field == nil)"});
	}
	expect(tries, host);
	ENGINE_CHECK(read_only > 15);
}

ENGINE_TEST(operators_work_as_their_stubs_say)
{
	const ApiModel& api = check::engine_api();
	StubHost host;
	const std::pair<const char*, const char*> signs[] = {{"add", "+"}, {"sub", "-"}, {"mul", "*"}, {"div", "/"}, {"mod", "%"}, {"pow", "^"}, {"idiv", "//"}};
	std::vector<Try> tries;
	std::vector<const StubType*> types;
	for (const Owner& owner : api.owners) {
		if (owner.kind != Owner::Kind::Type) continue;
		const auto declared = [&](std::string_view name) {
			const auto found = std::ranges::find(owner.operators, name, &check::TypeOperator::name);
			return found == owner.operators.end() ? nullptr : &*found;
		};
		const std::string value = value_of(owner.name);
		const auto* minus = declared("unm");
		tries.push_back({owner.name, "return -(" + value + ")", !minus});
		types.push_back(minus ? &minus->result : nullptr);
		for (const auto& [name, sign] : signs) {
			const auto* op = declared(name);
			for (const Sample& sample : samples) {
				const bool works = op && allows(api, op->operand, sample.kind);
				tries.push_back({owner.name, "return (" + value + ") " + sign + " (" + sample.text + ")", !works});
				types.push_back(works ? &op->result : nullptr);
				// The number may come first only where the order does not matter.
				const bool same = sample.kind == owner.name;
				const bool turned = works && (same || std::string_view(name) == "mul");
				tries.push_back({owner.name, "return (" + std::string(sample.text) + ") " + sign + " (" + value + ")", !turned});
				types.push_back(turned ? &op->result : nullptr);
			}
		}
	}
	const auto results = expect(tries, host);
	for (std::size_t i = 0; i < tries.size(); ++i)
		if (types[i] && results[i].size() > 3 && !allows(api, *types[i], results[i].substr(3)))
			engine::test::report_failure(__FILE__, __LINE__, tries[i].body + " gives " + results[i]);
}

// The checker's own table of Lua's libraries (api_model.cpp) against the sandbox: the names both ways, and what those it
// knows the results of give.
ENGINE_TEST(luas_own_names_are_those_of_the_sandbox)
{
	const ApiModel& api = check::engine_api();
	StubHost host;
	std::vector<Try> tries;
	std::vector<const StubType*> types;
	const std::map<std::string, std::vector<std::string>> calls{
		{"error", {}}, {"rawequal", {"1, 1"}}, {"rawlen", {"{}"}}, {"tostring", {"1"}}, {"type", {"1"}}, {"math.abs", {"-1", "-1.5"}}, {"math.acos", {"1"}},
		{"math.asin", {"1"}}, {"math.atan", {"1", "1, 2"}}, {"math.ceil", {"1.5", "1"}}, {"math.cos", {"0"}}, {"math.deg", {"1"}}, {"math.exp", {"0"}},
		{"math.floor", {"1.5", "2"}}, {"math.fmod", {"5, 3", "5.5, 3"}}, {"math.log", {"1", "8, 2"}}, {"math.max", {"1, 2", "1, 2.5"}},
		{"math.min", {"1, 2", "0.5, 2"}}, {"math.modf", {"1.5", "2"}}, {"math.rad", {"1"}}, {"math.random", {"", "5", "1, 5"}}, {"math.sin", {"0"}},
		{"math.sqrt", {"4"}}, {"math.tan", {"0"}}, {"math.ult", {"1, 2"}}, {"string.char", {"65"}}, {"string.format", {"'%d', 1"}},
		{"string.gsub", {"'a', 'b', 'c'"}}, {"string.len", {"'a'"}}, {"string.lower", {"'A'"}}, {"string.pack", {"'i4', 1"}}, {"string.packsize", {"'i4'"}},
		{"string.rep", {"'a', 2"}}, {"string.reverse", {"'ab'"}}, {"string.sub", {"'ab', 1"}}, {"string.upper", {"'a'"}}, {"table.concat", {"{1, 2}"}},
		{"table.insert", {"{}, 1"}}, {"table.pack", {"1, 2"}}, {"table.sort", {"{2, 1}"}}, {"utf8.char", {"65"}}, {"coroutine.isyieldable", {""}},
		{"coroutine.status", {"coroutine.create(print)"}}};
	const auto look = [&](const std::string& prefix, const std::map<std::string, Member, std::less<>>& members) {
		for (const auto& [name, member] : members) {
			const std::string full = prefix + name;
			tries.push_back({full + " is there", "assert(" + full + " ~= nil)"});
			types.push_back(nullptr);
			if (member.kind == Member::Kind::Value) {
				tries.push_back({full, "return " + full});
				types.push_back(&member.type);
			}
			if (member.kind != Member::Kind::Function) continue;
			const ApiFunction& function = api.functions[static_cast<std::size_t>(member.index)];
			if (function.checked) continue;
			const bool told = function.returns.empty() || !function.returns[0].any;
			const auto sample = calls.find(full);
			if (told && sample == calls.end()) engine::test::report_failure(__FILE__, __LINE__, "no call to try " + full + " with");
			if (sample == calls.end()) continue;
			for (const std::string& arguments : sample->second) {
				tries.push_back({full, "return " + full + "(" + arguments + ")"});
				types.push_back(function.returns.empty() ? nullptr : &function.returns[0]);
				if (function.result_count >= 0) {
					tries.push_back({full + " always gives as many", "assert(select('#', " + full + "(" + arguments + ")) == " + std::to_string(function.result_count) + ")"});
					types.push_back(nullptr);
				}
			}
		}
	};
	look("", api.globals);
	std::string all = "local all = {";
	for (const auto& [name, member] : api.globals) all += "['" + name + "'] = true, ";
	for (const Owner& owner : api.owners) {
		if (owner.kind != Owner::Kind::Library) continue;
		look(owner.name + ".", owner.members);
		for (const auto& [name, member] : owner.members) all += "['" + owner.name + "." + name + "'] = true, ";
	}
	// The other way round.
	all += "} local function look(prefix, t) for key in next, t do if type(key) == 'string' and key:match('^[%a_][%w_]*$') and not all[prefix .. key] "
		   "then error('the checker does not know ' .. prefix .. key) end end end ";
	std::string walk = "look('', _G) ";
	for (const Owner& owner : api.owners)
		if (owner.kind == Owner::Kind::Library) walk += "look('" + owner.name + ".', " + owner.name + ") ";
	tries.push_back({"every name is known", all + walk});
	types.push_back(nullptr);
	const auto results = expect(tries, host);
	for (std::size_t i = 0; i < tries.size(); ++i) {
		if (!types[i]) continue;
		std::istringstream kinds(results[i]);
		std::string ok, first;
		kinds >> ok >> first;
		if (!allows(api, *types[i], first)) engine::test::report_failure(__FILE__, __LINE__, tries[i].body + " gives " + results[i]);
	}
	ENGINE_CHECK(tries.size() > 150);
}

// The scripts the checker must have nothing to say about (script_check_tests) are correct: each loads, starts and ticks.
ENGINE_TEST(the_unusual_scripts_of_the_checkers_tests_run)
{
	int ran = 0;
	for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(GAMEENGINE_TEST_SOURCE_DIR) / "Tests/Scripting/unusual")) {
		std::ifstream file(entry.path(), std::ios::binary);
		const std::map<std::string, std::string, std::less<>> scripts{{"/Game/Scripts/Unusual", {std::istreambuf_iterator<char>(file), {}}}};
		StubHost host;
		ScriptRuntime runtime(memory_loader(scripts), {}, 1, &host);
		const auto loaded = runtime.load("/Game/Scripts/Unusual");
		const std::string name = entry.path().filename().string();
		if (!loaded) {
			engine::test::report_failure(__FILE__, __LINE__, name + ": " + loaded.error().message);
			continue;
		}
		ENGINE_CHECK(runtime.attach(1, "/Game/Scripts/Unusual"));
		runtime.call("start");
		const Value dt[] = {1.0 / 60};
		for (int i = 0; i < 3; ++i) runtime.call("tick", dt);
		for (const auto& error : runtime.take_errors()) engine::test::report_failure(__FILE__, __LINE__, name + ": " + error.located());
		++ran;
	}
	ENGINE_CHECK(ran >= 17);
}
