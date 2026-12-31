// Lua 5.4.9 and sol2 3.5.0 as the engine builds them: Lua compiled as C++, a fixed string hash seed, every sol2
// safety check on. These are the guarantees Engine/Scripting is built on; the sandbox and the engine API come later.
#include "engine/test/test.h"

#include <engine/scripting/script_runtime.h>
#include <sol/sol.hpp>

#include <engine_lua_budget.h>

#include <memory>
#include <stdexcept>
#include <string>

namespace {

struct Vec {
	double x = 0, y = 0, z = 0;
	Vec() = default;
	Vec(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}
};

// Opens only what scripts will be given: no io, os, debug or package.
void open_script_libraries(sol::state& lua)
{
	lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table, sol::lib::utf8);
}

std::string error_of(const sol::protected_function_result& result)
{
	if (result.valid()) return {};
	const sol::error error = result;
	return error.what();
}

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

} // namespace

ENGINE_TEST(lua_is_the_pinned_release)
{
	ENGINE_CHECK_EQ(LUA_VERSION_NUM, 504);
	ENGINE_CHECK_EQ(std::string(LUA_RELEASE), std::string("Lua 5.4.9"));
	sol::state lua;
	open_script_libraries(lua);
	const std::string version = lua["_VERSION"];
	ENGINE_CHECK_EQ(version, std::string("Lua 5.4"));
}

ENGINE_TEST(scripts_get_only_the_libraries_opened)
{
	sol::state lua;
	open_script_libraries(lua);
	for (const char* name : {"io", "os", "debug", "package", "require"}) {
		const auto value = lua[name].get<sol::object>();
		ENGINE_CHECK(value.get_type() == sol::type::lua_nil);
	}
	for (const char* name : {"math", "string", "table", "utf8", "pcall"}) {
		const auto value = lua[name].get<sol::object>();
		ENGINE_CHECK(value.get_type() != sol::type::lua_nil);
	}
}

ENGINE_TEST(a_script_calls_into_cpp_and_back)
{
	sol::state lua;
	open_script_libraries(lua);
	lua.new_usertype<Vec>("Vec", sol::constructors<Vec(), Vec(double, double, double)>(),
		"x", &Vec::x, "y", &Vec::y, "z", &Vec::z,
		sol::meta_function::addition, [](const Vec& a, const Vec& b) { return Vec{a.x + b.x, a.y + b.y, a.z + b.z}; });
	int calls = 0;
	lua.set_function("scaled", [&calls](const Vec& v, double by) { ++calls; return Vec{v.x * by, v.y * by, v.z * by}; });

	const auto result = lua.safe_script(R"(
		local v = scaled(Vec.new(1, 2, 3), 2) + Vec.new(0.5, 0, 0)
		function length_squared(a) return a.x * a.x + a.y * a.y + a.z * a.z end
		return v
	)", sol::script_pass_on_error, "@vectors.lua");
	ENGINE_REQUIRE(result.valid());
	const Vec v = result;
	ENGINE_CHECK_NEAR(v.x, 2.5, 1e-12);
	ENGINE_CHECK_NEAR(v.y, 4.0, 1e-12);
	ENGINE_CHECK_NEAR(v.z, 6.0, 1e-12);
	ENGINE_CHECK_EQ(calls, 1);

	// C++ calls a function the script defined.
	const auto length_squared = lua["length_squared"].get<sol::protected_function>();
	const auto length = length_squared(Vec{1, 2, 2});
	ENGINE_REQUIRE(length.valid());
	ENGINE_CHECK_NEAR(length.get<double>(), 9.0, 1e-12);
}

ENGINE_TEST(errors_name_the_script_and_line)
{
	sol::state lua;
	open_script_libraries(lua);
	const auto runtime = lua.safe_script("local gate = nil\nreturn gate.height\n", sol::script_pass_on_error, "@gate.lua");
	ENGINE_CHECK(!runtime.valid());
	const std::string message = error_of(runtime);
	ENGINE_CHECK(contains(message, "gate.lua:2:"));
	ENGINE_CHECK(contains(message, "gate"));

	const auto syntax = lua.safe_script("function open(\n", sol::script_pass_on_error, "@broken.lua");
	ENGINE_CHECK(!syntax.valid());
	ENGINE_CHECK(contains(error_of(syntax), "broken.lua:"));

	// The state is still usable after both.
	const auto after = lua.safe_script("return 1 + 1", sol::script_pass_on_error);
	ENGINE_REQUIRE(after.valid());
	ENGINE_CHECK_EQ(after.get<int>(), 2);
}

ENGINE_TEST(an_engine_exception_becomes_a_lua_error)
{
	sol::state lua;
	open_script_libraries(lua);
	lua.set_function("find_entity", [](int id) -> int { throw std::runtime_error("no entity " + std::to_string(id)); });

	// Uncaught by the script: C++ sees it as a failed call with the exception's message.
	const auto uncaught = lua.safe_script("return find_entity(42)", sol::script_pass_on_error, "@finder.lua");
	ENGINE_CHECK(!uncaught.valid());
	ENGINE_CHECK(contains(error_of(uncaught), "no entity 42"));

	// The script can catch it with pcall, like any Lua error, and carry on.
	const auto caught = lua.safe_script(R"(
		local ok, why = pcall(find_entity, 7)
		return ok, why
	)", sol::script_pass_on_error, "@finder.lua");
	ENGINE_REQUIRE(caught.valid());
	const bool ok = caught[0];
	const std::string why = caught[1];
	ENGINE_CHECK(!ok);
	ENGINE_CHECK(contains(why, "no entity 7"));
}

namespace {
struct Guard {
	bool* destroyed;
	~Guard() { *destroyed = true; }
};

int raise_holding_a_guard(lua_State* L)
{
	Guard guard{static_cast<bool*>(lua_touserdata(L, lua_upvalueindex(1)))};
	return luaL_error(L, "raised while holding a guard");
}
} // namespace

// Lua is compiled as C++, so lua_error throws: a C++ object alive in the function that raised it is destroyed.
// (Linking this file at all also shows it: the Lua functions it calls have C++ names, not C ones.)
ENGINE_TEST(a_lua_error_unwinds_cpp_frames)
{
	sol::state lua;
	lua_State* L = lua.lua_state();
	bool destroyed = false;
	lua_pushlightuserdata(L, &destroyed);
	lua_pushcclosure(L, raise_holding_a_guard, 1);
	const int status = lua_pcall(L, 0, 0, 0);
	ENGINE_CHECK_EQ(status, LUA_ERRRUN);
	ENGINE_CHECK(destroyed);
	const std::string message = lua_tostring(L, -1);
	ENGINE_CHECK(contains(message, "raised while holding a guard"));
	lua_pop(L, 1);
	ENGINE_CHECK_EQ(lua_gettop(L), 0);
}

// Lua seeds string hashing from the time and addresses unless told not to. Two states alive at once sit at different
// addresses, so with a random seed they would visit the same table in different orders.
ENGINE_TEST(table_order_is_the_same_in_every_state)
{
	const char* order = R"(
		local t = {}
		for i = 1, 64 do t["key" .. i] = i end
		local keys = {}
		for k in pairs(t) do keys[#keys + 1] = k end
		return table.concat(keys, ",")
	)";
	sol::state first;
	sol::state second;
	open_script_libraries(first);
	open_script_libraries(second);
	const auto a = first.safe_script(order, sol::script_pass_on_error);
	const auto b = second.safe_script(order, sol::script_pass_on_error);
	ENGINE_REQUIRE(a.valid() && b.valid());
	const std::string first_order = a;
	const std::string second_order = b;
	ENGINE_CHECK_EQ(first_order, second_order);
	ENGINE_CHECK(contains(first_order, "key64"));
}

// Fix F2: the C library's loops charge their work to the host (cmake/thirdparty/lua_budget), but only a state of the
// engine's script runtime is charged: in a plain state, even one with a count hook of its own, the same work runs to
// the end once a runtime has installed the charge function.
ENGINE_TEST(only_the_engines_states_are_charged_for_library_work)
{
	engine::scripting::ScriptRuntime runtime([](std::string_view) -> engine::Result<engine::scripting::ScriptSource> {
		return engine::fail(engine::ErrorCode::NotFound, "none");
	});
	ENGINE_CHECK(engine_lua_charge != nullptr);
	sol::state lua;
	open_script_libraries(lua);
	lua_sethook(lua.lua_state(), [](lua_State*, lua_Debug*) {}, LUA_MASKCOUNT, 1000);
	const auto result = lua.safe_script(R"(
		local s = string.rep("a", 600)
		local found = string.find(s, ".-.-b")
		local t = {} for i = 1, 1000 do t[i] = -i end
		table.sort(t)
		return tostring(found) .. " " .. #string.rep("", 1 << 20) .. " " .. t[1]
	)", sol::script_pass_on_error);
	ENGINE_REQUIRE(result.valid());
	const std::string text = result;
	ENGINE_CHECK_EQ(text, std::string("nil 0 -1000"));
}

// Milestone 13, slice gc: a type whose metatable is locked keeps its C++ finalizer whatever a script tries, and a state
// that locks nothing runs __gc as Lua does.
ENGINE_TEST(a_locked_metatable_keeps_the_types_own_finalizer)
{
	struct Counted {
		int* destroyed;
		explicit Counted(int* count) : destroyed(count) {}
		Counted(const Counted&) = delete;
		~Counted() { ++*destroyed; }
	};
	int destroyed = 0;
	sol::state lua;
	open_script_libraries(lua);
	lua.new_usertype<Counted>("Counted", sol::no_constructor);
	lua["make"] = [&destroyed] { return std::make_unique<Counted>(&destroyed); };
	lua_State* L = lua.lua_state();
	const auto plain = lua.safe_script("local n = 0 setmetatable({}, {__gc = function() n = n + 1 end}) collectgarbage() return n", sol::script_pass_on_error);
	ENGINE_REQUIRE(plain.valid());
	const int ran = plain;
	ENGINE_CHECK_EQ(ran, 1);

	ENGINE_REQUIRE(lua.safe_script("meta = getmetatable(make())", sol::script_pass_on_error).valid());
	lua_getglobal(L, "meta");
	engine_lua_lock_gc(L, -1);
	lua_pop(L, 1);
	const char* tries[] = {"meta.__gc = print", "meta.__gc = nil", "rawset(meta, '__gc', print)", "rawset(meta, '__gc', nil)",
		"local k = '__gc' meta[k] = print"};
	for (const char* text : tries) {
		const auto refused = lua.safe_script(text, sol::script_pass_on_error);
		ENGINE_CHECK(!refused.valid());
		const std::string why = error_of(refused);
		ENGINE_CHECK(contains(why, ENGINE_LUA_NO_GC));
	}
	ENGINE_CHECK(lua.safe_script("meta.other = 1 meta.other = 2 rawset(meta, 'other', 3) assert(meta.other == 3)", sol::script_pass_on_error).valid());
	ENGINE_REQUIRE(lua.safe_script("collectgarbage()", sol::script_pass_on_error).valid());
	const int before = destroyed;
	ENGINE_CHECK_EQ(before, 1); // The one whose metatable was taken.
	ENGINE_REQUIRE(lua.safe_script("for i = 1, 10 do make() end collectgarbage()", sol::script_pass_on_error).valid());
	ENGINE_CHECK_EQ(destroyed, 11);
}

// Slice crash: a finalizer in C can tell the collector's call from a script's, also when the collector works inside the
// count hook, as it does when the budget's message is made there, and when the state closes.
ENGINE_TEST(a_finalizer_knows_who_called_it)
{
	static int counts[3];
	counts[0] = counts[1] = counts[2] = 0;
	const int &script = counts[ENGINE_LUA_BY_HAND], &collector = counts[ENGINE_LUA_COLLECTING], &closing = counts[ENGINE_LUA_CLOSING];
	{
		sol::state lua;
		open_script_libraries(lua);
		lua.open_libraries(sol::lib::coroutine);
		lua_State* L = lua.lua_state();
		lua_pushcfunction(L, [](lua_State* state) {
			lua_newuserdatauv(state, 1, 0);
			if (luaL_newmetatable(state, "counted")) {
				lua_pushcfunction(state, [](lua_State* called) {
					++counts[engine_lua_finalizing(called)];
					return 0;
				});
				lua_setfield(state, -2, "__gc");
			}
			lua_setmetatable(state, -2);
			return 1;
		});
		lua_setglobal(L, "make");
		const auto by_hand = lua.safe_script(
			"local v = make() local gc = getmetatable(v).__gc gc(v) gc() v = pcall(gc, v) coroutine.wrap(gc)() local x = setmetatable({}, {__index = gc}).x "
			"do local y <close> = setmetatable({}, {__close = gc}) end return (function() return gc() end)()", sol::script_pass_on_error);
		ENGINE_REQUIRE(by_hand.valid());
		ENGINE_CHECK_EQ(script, 7);
		ENGINE_CHECK_EQ(collector, 0);
		ENGINE_REQUIRE(lua.safe_script("collectgarbage() collectgarbage()", sol::script_pass_on_error).valid());
		ENGINE_CHECK_EQ(collector, 1);
		lua_sethook(L, [](lua_State* state, lua_Debug*) { lua_gc(state, LUA_GCCOLLECT); }, LUA_MASKCOUNT, 100);
		ENGINE_REQUIRE(lua.safe_script("make() for i = 1, 1000 do end", sol::script_pass_on_error).valid());
		lua_sethook(L, nullptr, 0, 0);
		ENGINE_CHECK_EQ(collector, 2);
		ENGINE_REQUIRE(lua.safe_script("kept = make()", sol::script_pass_on_error).valid());
		ENGINE_CHECK_EQ(closing, 0);
	}
	ENGINE_CHECK_EQ(closing, 1);
	ENGINE_CHECK_EQ(collector, 2);
	ENGINE_CHECK_EQ(script, 7);
}
