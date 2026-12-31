#include "engine/scripting/script_runtime.h"

#include <sol/sol.hpp>

#include <engine_lua_budget.h> // The patched C library's charges (cmake/thirdparty/lua_budget).

#include "script_recorder.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <new>
#include <numbers>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace engine::scripting {

ValueType type_of(const Value& value) noexcept { return static_cast<ValueType>(value.index()); }

const char* to_string(ValueType type) noexcept
{
	switch (type) {
	case ValueType::Number: return "number";
	case ValueType::Boolean: return "boolean";
	case ValueType::Text: return "text";
	case ValueType::Vector: return "Vec3";
	case ValueType::Color: return "Color";
	case ValueType::Entity: return "Entity";
	case ValueType::Asset: return "Asset";
	}
	return "unknown";
}

bool ScriptInfo::defines(std::string_view callback) const
{
	return std::find(callbacks.begin(), callbacks.end(), callback) != callbacks.end();
}

const PropertyDecl* ScriptInfo::property(std::string_view wanted) const
{
	for (const auto& decl : properties)
		if (decl.name == wanted) return &decl;
	return nullptr;
}

std::string ScriptError::located() const
{
	if (script.empty()) return message;
	if (line > 0) return script + ":" + std::to_string(line) + ": " + message;
	return script + ": " + message;
}

namespace {

constexpr int hook_interval = 1000; // Instructions between two looks at the budget.

std::uint64_t saturating_add(std::uint64_t a, std::uint64_t b)
{
	return b > std::numeric_limits<std::uint64_t>::max() - a ? std::numeric_limits<std::uint64_t>::max() : a + b;
}

bool is_identifier_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

bool is_lua_keyword(std::string_view name)
{
	static constexpr std::array<std::string_view, 22> keywords{"and", "break", "do", "else", "elseif", "end", "false",
		"for", "function", "goto", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until",
		"while"};
	return std::find(keywords.begin(), keywords.end(), name) != keywords.end();
}

bool is_property_name(std::string_view name)
{
	if (name.empty() || name.size() > 64) return false;
	if (std::isdigit(static_cast<unsigned char>(name[0]))) return false;
	return std::all_of(name.begin(), name.end(), is_identifier_char) && !is_lua_keyword(name);
}

// Counts what the state holds and refuses to grow past the limit. Lua then collects garbage and tries again before it
// raises "not enough memory". Shrinking never fails, as Lua requires.
struct Allocator {
	std::size_t used = 0;
	std::size_t limit = 0;
	std::uint64_t grown = 0, shrunk = 0; // Every change of `used`, added up, for the recorder.
};

void* limited_alloc(void* data, void* block, std::size_t old_size, std::size_t new_size)
{
	auto& allocator = *static_cast<Allocator*>(data);
	const std::size_t old_bytes = block ? old_size : 0; // Without a block, old_size is the kind of object.
	if (new_size == 0) {
		std::free(block);
		allocator.used -= old_bytes;
		allocator.shrunk += old_bytes;
		return nullptr;
	}
	if (new_size > old_bytes && allocator.used - old_bytes + new_size > allocator.limit) return nullptr;
	void* grown = std::realloc(block, new_size);
	if (!grown) return new_size <= old_bytes ? block : nullptr;
	allocator.used = allocator.used - old_bytes + new_size;
	if (new_size > old_bytes) allocator.grown += new_size - old_bytes;
	else allocator.shrunk += old_bytes - new_size;
	return grown;
}

std::string format_number(double value)
{
	char text[32];
	std::snprintf(text, sizeof text, "%.14g", value);
	return text;
}

// The sandbox's own versions of what it keeps from the base library. Runs once, before any script.
// A call over its budget must end even when the script catches the error, so everything that catches errors passes
// that one on: pcall, xpcall, coroutine.resume and close, and load (which catches its reader's errors).
constexpr const char* sandbox_setup = R"lua(
local raw_load, raw_collect, raw_seed = load, collectgarbage, math.randomseed
local raw_pcall, raw_xpcall, raw_resume, raw_close = pcall, xpcall, coroutine.resume, coroutine.close
local over_budget, charge_collect, type, error, tostring = __over_budget, __charge_collect, type, error, tostring
__over_budget, __charge_collect = nil, nil
dofile, loadfile, string.dump, warn = nil, nil, nil, nil
local function pass_on(ok, ...)
	if not ok and over_budget() then error((...), 0) end
	return ok, ...
end
pcall = function(...) return pass_on(raw_pcall(...)) end
xpcall = function(...) return pass_on(raw_xpcall(...)) end
coroutine.resume = function(...) return pass_on(raw_resume(...)) end
coroutine.close = function(...) return pass_on(raw_close(...)) end
load = function(chunk, name, mode, env)
	if type(chunk) ~= "string" and type(chunk) ~= "function" then
		error("bad argument #1 to 'load' (string or function expected)", 2)
	end
	local loaded, why = raw_load(chunk, name, "t", env)
	if loaded == nil and over_budget() then error(why, 0) end
	return loaded, why
end
collectgarbage = function(option, ...)
	option = option or "collect"
	if option == "collect" or option == "step" then charge_collect(option, ...) end
	if option == "count" or option == "collect" or option == "step" then return raw_collect(option, ...) end
	error("collectgarbage(\"" .. tostring(option) .. "\") is not allowed in scripts", 2)
end
math.randomseed = function(x, y)
	if type(x) ~= "number" then error("math.randomseed needs a number: scripts cannot seed from the clock", 2) end
	return raw_seed(x, y)
end
)lua";

} // namespace

struct ScriptRuntime::Impl {
	struct LoadedScript {
		ScriptInfo info;
		sol::table cls;           // What the script returned.
		sol::table instance_meta; // {__index = cls}, shared by its instances.
		bool about = false;       // Uses coroutines (ScriptProfile::about).
		int row = 0;              // The recorder's, while it records.
		std::uint32_t callbacks = 0; // info.callbacks, as bits of callback_index().
		std::string text;            // While texts are kept.
	};
	struct Instance {
		std::string script;
		LoadedScript* loaded = nullptr; // Its script's, in `scripts`, which never loses one: a call looks nothing up.
		sol::table self;
		bool enabled = true;
		int row = Recorder::no_row; // The recorder's, while it records.
	};
	// Where the last error happened, as the message handler saw the stack.
	struct ErrorPlace {
		std::string script;
		int line = 0;
		std::string traceback;
	};

	ScriptLoader loader;
	RuntimeLimits limits;
	ScriptHost* host = nullptr;
	Allocator allocator; // Before the state, which it outlives.
	sol::state lua;
	// After the state: these hold references into it, so they go first.
	std::set<const sol::u_detail::binding_base*> type_bindings; // The engine's methods and fields of its types,
	std::vector<std::unique_ptr<sol::u_detail::binding_base>> replaced; // and those of them that scripts wrote over.
	std::map<std::string, LoadedScript> scripts;
	std::map<std::string, sol::object> modules;
	std::set<std::string> coroutine_modules; // Those that use coroutines, or require one that does.
	std::vector<std::string> requiring;
	std::map<EntityId, Instance> instances;
	std::vector<std::string> chunk_names; // Every script and module ever compiled, for reading error messages.
	std::vector<ScriptError> errors;
	std::vector<ScriptOutput> output;
	std::uint64_t instructions = 0; // This call's, its nested calls' included.
	int call_depth = 0;             // protected_call()s running: a script's top level can run inside a call (a spawn).
	int loading = 0;                // build_class()es running: a script's top level, which the tick's budget spares.
	int raising = 0;                // Set while a budget error or the message handler makes its message.
	std::uint64_t pending = 0;      // Work charged where there was no lua_State (engine_lua_charge_later).
	bool hook_soon = false;         // The main thread's hook is set to look at the next instruction.
	bool tick_running = false;      // Since the first begin_tick().
	std::uint64_t tick_used = 0;    // Every call's since the last begin_tick().
	std::map<EntityId, std::uint64_t> tick_by_entity; // Each instance's calls since the last begin_tick().
	std::uint64_t tick_serial = 0;                    // begin_tick()s so far.
	std::map<EntityId, std::uint64_t> starved;        // Skipped by a spent tick, with the tick: they go first next.
	ErrorPlace last_place;
	// For the recorder; kept whether it records or not, and read by nothing else.
	Recorder recorder;
	std::uint64_t counted = 0; // The main thread's instructions up to where its hook's count last began, and coroutines' steps.
	std::uint64_t library = 0; // Library work since the innermost frame opened.
	bool coroutine_seen = false; // Since the call or the load that runs began: a text that names them, or a step in one.
	// For a debugger (script_debug_hook.h); null and None without one.
	struct DebugCall {
		EntityId entity;
		const char* callback;
		bool can_stop; // Not in on_stop.
	};
	DebugHook* debugger = nullptr;
	const DebugCall* debug_call = nullptr; // The callback that runs, while there is a debugger.
	DebugEvents watched = DebugEvents::None;
	std::uint64_t debug_events = 0;
	bool aborting = false; // abort_calls().
	bool held = false;     // The debugger stopped the script that runs.
	bool keep_texts = false;
	std::map<std::string, std::string, std::less<>> module_texts; // Of those run last, while texts are kept.
	std::uint64_t texts_revision = 0;
	bool looked_at = false; // While the debugger is told of something: nothing may be made in the state.

	Impl(ScriptLoader script_loader, RuntimeLimits runtime_limits, std::uint64_t seed, ScriptHost* world_host)
		: loader(std::move(script_loader))
		, limits(runtime_limits)
		, host(world_host)
		, allocator{0, runtime_limits.memory_bytes, 0, 0}
		, lua(sol::default_at_panic, &limited_alloc, &allocator)
	{
		lua_State* L = lua.lua_state();
		*static_cast<Impl**>(lua_getextraspace(L)) = this; // Copied into every coroutine the state makes.
		lua.open_libraries(sol::lib::base, sol::lib::coroutine, sol::lib::math, sol::lib::string, sol::lib::table,
			sol::lib::utf8);
		bind_values();
		lua_pushcfunction(L, &is_over_budget);
		lua_setglobal(L, "__over_budget"); // Taken into the sandbox's own functions, then removed.
		lua_pushcfunction(L, &charge_collect);
		lua_setglobal(L, "__charge_collect");
		const auto setup = lua.safe_script(sandbox_setup, sol::script_pass_on_error, "=sandbox");
		if (!setup.valid()) throw std::runtime_error("the script sandbox could not be set up");
		const auto seed_random = lua["math"]["randomseed"].get<sol::protected_function>();
		const auto seeded = seed_random(static_cast<lua_Integer>(seed & 0x7fff'ffff'ffff'ffffu));
		if (!seeded.valid()) throw std::runtime_error("the script random generator could not be seeded");
		lua.set_function("print", [this](sol::variadic_args args, sol::this_state state) { print(state, args, false); });
		sol::table log = lua.create_named_table("log");
		log.set_function("info", [this](sol::variadic_args args, sol::this_state state) { print(state, args, false); });
		log.set_function("warn", [this](sol::variadic_args args, sol::this_state state) { print(state, args, true); });
		lua.set_function("require", [this](const std::string& name) { return require(name); });
		lua_pushcfunction(L, &set_metatable);
		lua_setglobal(L, "setmetatable");
		guard_types();
		lock_finalizers();
		lua_sethook(L, &count_instructions, LUA_MASKCOUNT, hook_interval);
		// Lua's patched sources charge their work here. Installed once for every runtime: the functions tell states of
		// a runtime by their hook, and charge only the call that runs on this thread, so a Lua state made elsewhere (a
		// test's) is never charged.
		static const bool installed = (engine_lua_charge = &charge_library_work, engine_lua_later = &charge_later, true);
		(void)installed;
	}

	static Impl& of(lua_State* L) { return **static_cast<Impl**>(lua_getextraspace(L)); }

	// ---- Finalizers ----------------------------------------------------------------------------------------------

	// A script cannot run the engine's own either: they trust what they are given, and calling one by hand crashed the
	// game (Milestone 13, slice crash). Each asks this first.
	static bool called_by_hand(lua_State* L) { return engine_lua_finalizing(L) == ENGINE_LUA_BY_HAND; }
	static int refuse_by_hand(lua_State* L)
	{
		return luaL_error(L, "scripts cannot call __gc: only Lua's garbage collector ends a value");
	}

	// Asset's. The value stays one after it: a script can still find it, as the key of a weak table, until the next cycle.
	static int finalize_asset(lua_State* L)
	{
		if (called_by_hand(L)) return refuse_by_hand(L);
		static AssetRef none;
		AssetRef*& value = *static_cast<AssetRef**>(sol::detail::align_usertype_pointer(lua_touserdata(L, 1)));
		std::destroy_at(std::exchange(value, &none));
		return 0;
	}

	// That of the storage sol2 keeps behind a type. Only a global holds it, which a script can set to nil, while the type's
	// functions go on using it through bare pointers. So it stays until the state closes: before that its finalizer only
	// asks to be called again, which keeps it for another cycle.
	template <class T>
	static int finalize_storage(lua_State* L)
	{
		if (called_by_hand(L)) return refuse_by_hand(L);
		if (engine_lua_finalizing(L) == ENGINE_LUA_CLOSING) return sol::u_detail::destroy_usertype_storage<T>(L);
		lua_getmetatable(L, 1);
		lua_setmetatable(L, 1);
		return 0;
	}

	// Puts a finalizer in the place of the one a metatable has. A plain C function: it takes no memory.
	static void replace_finalizer(lua_State* L, int metatable, lua_CFunction finalizer)
	{
		metatable = lua_absindex(L, metatable);
		lua_pushliteral(L, "__gc");
		if (lua_rawget(L, metatable) != LUA_TFUNCTION) throw std::runtime_error("a type has no finalizer to replace");
		lua_pop(L, 1);
		lua_pushliteral(L, "__gc");
		lua_pushcfunction(L, finalizer);
		lua_rawset(L, metatable);
	}

	// Lua runs a __gc function with hooks off, so the instruction budget never stopped a loop in one, and it hung the
	// editor or the game (Milestone 13, slice gc; docs/evidence/m13-gc). So scripts cannot set one. Lua looks for it
	// when a metatable is put on an object, and a script's own table gets one only through setmetatable: a __gc added
	// to the metatable afterwards never runs. Metatables the engine puts on objects itself are locked instead.

	// The base library's setmetatable, but it refuses a metatable with a __gc. Whatever the field holds: a placeholder
	// marks the object too, and the function could be put in its place later.
	static int set_metatable(lua_State* L)
	{
		const int type = lua_type(L, 2);
		luaL_checktype(L, 1, LUA_TTABLE);
		luaL_argexpected(L, type == LUA_TNIL || type == LUA_TTABLE, 2, "nil or table");
		if (luaL_getmetafield(L, 1, "__metatable") != LUA_TNIL) return luaL_error(L, "cannot change a protected metatable");
		lua_settop(L, 2);
		if (type == LUA_TTABLE) {
			lua_pushliteral(L, "__gc");
			if (lua_rawget(L, 2) != LUA_TNIL) return luaL_error(L, "%s", ENGINE_LUA_NO_GC);
			lua_pop(L, 1);
		}
		lua_setmetatable(L, 1);
		return 1;
	}

	// Locks the __gc of every metatable made so far that a script can reach: sol2 keeps those of its values in the
	// registry by name; a type's own table, with its metatable, and the storage behind it (a userdata) are globals; and
	// strings have one. The other globals (_G, math, engine...) have no metatable and are none: they stay plain tables.
	// The engine's finalizers, all C, stay where they are and go on working.
	void lock_finalizers()
	{
		lua_State* L = lua.lua_state();
		const auto lock_metatable = [L] {
			if (!lua_getmetatable(L, -1)) return false;
			engine_lua_lock_gc(L, -1);
			lua_pop(L, 1);
			return true;
		};
		const auto lock_fields = [L](const auto& lock) {
			const int table = lua_gettop(L);
			for (lua_pushnil(L); lua_next(L, table) != 0; lua_pop(L, 1))
				if (lua_type(L, -2) == LUA_TSTRING) lock();
			lua_pop(L, 1);
		};
		lua_pushvalue(L, LUA_REGISTRYINDEX);
		lock_fields([&] {
			engine_lua_lock_gc(L, -1); // Only a table's.
			lock_metatable();
		});
		lua_pushglobaltable(L);
		lock_fields([&] {
			if (lock_metatable()) engine_lua_lock_gc(L, -1);
		});
		lua_pushliteral(L, "");
		lock_metatable();
		lua_pop(L, 1);
	}

	// ---- What sol2 keeps where scripts reach it --------------------------------------------------------------------

	// A write through a value (Vec3().sum = f, self.entity.target = nil) to a field scripts added, as sol2 does it but under
	// the main thread. sol2 takes over the state of the coroutine that wrote a nil, and used it after that one's end.
	static int assign_type_field(lua_State* L, void* field)
	{
		*static_cast<sol::reference*>(field) = sol::reference(sol::main_reference(L, sol::raw_index(3)));
		return 0;
	}

	// A write to a type itself (Vec3.sum = f), as sol2 does it, but for three things that crashed. It destroys the engine's
	// method that was there, which one a script took from the type before still uses: that is kept. (Only the engine's: what
	// a script wrote is a Lua value, and keeping each would take memory without end.) It remembers the coroutine that
	// wrote, and uses it after its end: here it is always the main thread, now and at later writes through a value. And it compares keys that are no text where an
	// error, as an __eq can raise, ends the program: keys that can have an __eq are refused.
	static int set_type_field(lua_State* L, void* storage)
	{
		auto& type = *static_cast<sol::u_detail::usertype_storage_base*>(storage);
		const int key = lua_type(L, 2);
		if (key == LUA_TTABLE || key == LUA_TUSERDATA) return luaL_error(L, "a %s cannot be the key of a field of a type", luaL_typename(L, 2));
		if (key == LUA_TSTRING) {
			std::size_t length = 0;
			const char* name = lua_tolstring(L, 2, &length);
			if (const auto old = type.string_keys.find(std::string_view(name, length)); old != type.string_keys.end()) {
				const auto binding = std::find_if(type.storage.begin(), type.storage.end(), sol::u_detail::binding_data_equals(old->second.binding_data));
				if (binding != type.storage.end() && of(L).type_bindings.contains(binding->get())) {
					of(L).replaced.push_back(std::move(*binding));
					type.storage.erase(binding);
				}
			}
		}
		type.set(L, sol::reference(sol::main_reference(L, sol::raw_index(2))), sol::reference(sol::main_reference(L, sol::raw_index(3))));
		if (key == LUA_TSTRING) {
			std::size_t length = 0;
			const char* name = lua_tolstring(L, 2, &length);
			if (const auto field = type.string_keys.find(std::string_view(name, length)); field != type.string_keys.end()) {
				field->second.new_index = &assign_type_field;
				// __newindex and its like for the type itself: sol2 has just made the field the target of every other write.
				for (auto* others : {&type.base_index, &type.static_base_index})
					if (others->new_binding_data == field->second.binding_data) others->new_index = &assign_type_field;
			}
		}
		return 0;
	}

	// sol2 calls whatever address the global of its exception handler holds, and scripts can write that global. They find
	// no address to put there: sol2 leaves some in the type's tables, which only types with base classes need. They are
	// set to false and not removed, so the tables keep their size.
	template <class T>
	void guard_type()
	{
		static_assert(!sol::derive<T>::value, "sol2 needs class_check and class_cast of a type with bases");
		lua_State* L = lua.lua_state();
		auto& type = sol::u_detail::get_usertype_storage<T>(L);
		type.static_base_index.new_index = &set_type_field;
		for (const auto& binding : type.storage) type_bindings.insert(binding.get());
		type.for_each_table(L, [](lua_State* state, sol::u_detail::submetatable_type, sol::stateless_reference& table) {
			table.push(state);
			for (const char* field : {&sol::detail::base_class_check_key()[0], &sol::detail::base_class_cast_key()[0],
					 sol::to_string(sol::meta_function::storage).c_str()}) {
				lua_pushstring(state, field);
				if (lua_rawget(state, -2) == LUA_TLIGHTUSERDATA) {
					lua_pushstring(state, field);
					lua_pushboolean(state, 0);
					lua_rawset(state, -4);
				}
				lua_pop(state, 1);
			}
			lua_pop(state, 1);
		});
		lua_getglobal(L, sol::usertype_traits<T>::gc_table().c_str());
		if (!lua_getmetatable(L, -1)) throw std::runtime_error("a type's storage has no metatable");
		replace_finalizer(L, -1, &finalize_storage<T>);
		lua_pop(L, 2);
	}
	void guard_types()
	{
		guard_type<Vector3>();
		guard_type<Color>();
		guard_type<Quaternion>();
		guard_type<EntityRef>();
		guard_type<AssetRef>();
	}

	// ---- Values -------------------------------------------------------------------------------------------------

	// Vec3 and Color are values: their fields cannot be assigned, so sharing one never changes another's.
	void bind_values()
	{
		lua.new_usertype<Vector3>("Vec3",
			sol::call_constructor,
			sol::factories([] { return Vector3{}; }, [](double x, double y, double z) { return Vector3{x, y, z}; }),
			"x", sol::readonly(&Vector3::x), "y", sol::readonly(&Vector3::y), "z", sol::readonly(&Vector3::z),
			"length", [](const Vector3& v) { return std::hypot(v.x, v.y, v.z); },
			"normalized",
			[](const Vector3& v) {
				const double length = std::hypot(v.x, v.y, v.z);
				return length > 0 ? Vector3{v.x / length, v.y / length, v.z / length} : Vector3{};
			},
			"dot", [](const Vector3& a, const Vector3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; },
			"cross",
			[](const Vector3& a, const Vector3& b) {
				return Vector3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
			},
			sol::meta_function::addition, [](const Vector3& a, const Vector3& b) { return Vector3{a.x + b.x, a.y + b.y, a.z + b.z}; },
			sol::meta_function::subtraction, [](const Vector3& a, const Vector3& b) { return Vector3{a.x - b.x, a.y - b.y, a.z - b.z}; },
			sol::meta_function::multiplication,
			sol::overload([](const Vector3& v, double s) { return Vector3{v.x * s, v.y * s, v.z * s}; },
				[](double s, const Vector3& v) { return Vector3{v.x * s, v.y * s, v.z * s}; }),
			sol::meta_function::division, [](const Vector3& v, double s) { return Vector3{v.x / s, v.y / s, v.z / s}; },
			sol::meta_function::unary_minus, [](const Vector3& v) { return Vector3{-v.x, -v.y, -v.z}; },
			sol::meta_function::equal_to, [](const Vector3& a, const Vector3& b) { return a == b; },
			sol::meta_function::to_string,
			[](const Vector3& v) { return "Vec3(" + format_number(v.x) + ", " + format_number(v.y) + ", " + format_number(v.z) + ")"; });
		lua.new_usertype<Color>("Color",
			sol::call_constructor,
			sol::factories([] { return Color{}; }, [](double r, double g, double b) { return Color{r, g, b, 1}; },
				[](double r, double g, double b, double a) { return Color{r, g, b, a}; }),
			"r", sol::readonly(&Color::r), "g", sol::readonly(&Color::g), "b", sol::readonly(&Color::b),
			"a", sol::readonly(&Color::a),
			sol::meta_function::equal_to, [](const Color& a, const Color& b) { return a == b; },
			sol::meta_function::to_string,
			[](const Color& c) {
				return "Color(" + format_number(c.r) + ", " + format_number(c.g) + ", " + format_number(c.b) + ", " + format_number(c.a) + ")";
			});
		auto entity = lua.new_usertype<EntityRef>("Entity",
			sol::call_constructor, sol::factories([] { return EntityRef{}; }),
			"id", sol::property([](const EntityRef& e) { return static_cast<lua_Integer>(e.id); }),
			sol::meta_function::equal_to, [](const EntityRef& a, const EntityRef& b) { return a == b; },
			sol::meta_function::to_string,
			[](const EntityRef& e) { return e.id ? "Entity(" + std::to_string(e.id) + ")" : std::string("Entity(none)"); });
		lua.new_usertype<AssetRef>("Asset",
			sol::call_constructor,
			sol::factories([] { return AssetRef{}; }, [](const std::string& name) { return AssetRef{0, name}; }),
			"name", sol::property([](const AssetRef& a) { return a.name; }),
			sol::meta_function::equal_to, [](const AssetRef& a, const AssetRef& b) { return a == b; },
			sol::meta_function::to_string,
			[](const AssetRef& a) { return a.name.empty() ? std::string("Asset(none)") : "Asset(" + a.name + ")"; });
		bind_rotations();
		bind_world(entity);
		// sol2 gives every type a finalizer, even one with nothing to destroy, and Lua keeps every object with a
		// finalizer on a list it walks each cycle and frees each one a cycle later. Scripts make these values by the
		// thousand each tick, so collecting them was slow and came in long pauses (36 to 51 ms with 500 movers). They
		// own nothing, so they go without one.
		without_finalizer<Vector3>();
		without_finalizer<Color>();
		without_finalizer<Quaternion>();
		without_finalizer<EntityRef>();
		lua_State* L = lua.lua_state();
		luaL_getmetatable(L, sol::usertype_traits<AssetRef>::metatable().c_str());
		replace_finalizer(L, -1, &finalize_asset);
		lua_pop(L, 1);
		quick_vector_operators();
	}

	// Vec3's operators are what scripts use most, a few times each tick of each instance, and sol2's checks and overload
	// resolution made each cost 0.25 µs, most of a mover's arithmetic. These do the same arithmetic as plain C functions
	// for two Vec3 values, or a value and a number, and hand anything else to sol2's own, kept as their second upvalue,
	// so other operands still work or fail as they did.
	void quick_vector_operators()
	{
		lua_State* L = lua.lua_state();
		if (luaL_getmetatable(L, sol::usertype_traits<Vector3>::metatable().c_str()) != LUA_TTABLE)
			throw std::runtime_error("Vec3 has no metatable to speed up");
		const int meta = lua_gettop(L);
		const std::pair<const char*, lua_CFunction> operators[] = {{"__add", &vector_add}, {"__sub", &vector_subtract},
			{"__mul", &vector_multiply}, {"__div", &vector_divide}, {"__unm", &vector_negate}, {"__eq", &vector_equal}};
		for (const auto& [key, function] : operators) {
			lua_pushstring(L, key);
			lua_pushvalue(L, meta); // Upvalue 1: what a Vec3 value's metatable is.
			lua_pushstring(L, key);
			lua_rawget(L, meta); // Upvalue 2: sol2's function.
			if (lua_type(L, -1) != LUA_TFUNCTION) throw std::runtime_error(std::string("Vec3 has no ") + key);
			lua_pushcclosure(L, function, 2);
			lua_rawset(L, meta);
		}
		lua_pop(L, 1);
	}

	// The Vec3 value at an index of the stack, when it is one: a full userdata whose metatable is Vec3's.
	static bool vector_at(lua_State* L, int index, Vector3& out)
	{
		if (lua_type(L, index) != LUA_TUSERDATA || !lua_getmetatable(L, index)) return false;
		const bool vector = lua_rawequal(L, -1, lua_upvalueindex(1));
		lua_pop(L, 1);
		if (!vector) return false;
		out = **static_cast<Vector3**>(sol::detail::align_usertype_pointer(lua_touserdata(L, index)));
		return true;
	}
	// A new Vec3 value, laid out as sol2 lays out its own.
	static int push_vector(lua_State* L, const Vector3& v)
	{
		new (sol::detail::usertype_allocate<Vector3>(L)) Vector3(v);
		lua_pushvalue(L, lua_upvalueindex(1));
		lua_setmetatable(L, -2);
		return 1;
	}
	static int sol2_instead(lua_State* L)
	{
		const int args = lua_gettop(L);
		lua_pushvalue(L, lua_upvalueindex(2));
		lua_insert(L, 1);
		lua_call(L, args, LUA_MULTRET);
		return lua_gettop(L);
	}
	static int vector_add(lua_State* L)
	{
		Vector3 a{}, b{};
		if (!vector_at(L, 1, a) || !vector_at(L, 2, b)) return sol2_instead(L);
		return push_vector(L, {a.x + b.x, a.y + b.y, a.z + b.z});
	}
	static int vector_subtract(lua_State* L)
	{
		Vector3 a{}, b{};
		if (!vector_at(L, 1, a) || !vector_at(L, 2, b)) return sol2_instead(L);
		return push_vector(L, {a.x - b.x, a.y - b.y, a.z - b.z});
	}
	static int vector_multiply(lua_State* L)
	{
		Vector3 v{};
		if (lua_type(L, 2) == LUA_TNUMBER && vector_at(L, 1, v)) {
			const double s = lua_tonumber(L, 2);
			return push_vector(L, {v.x * s, v.y * s, v.z * s});
		}
		if (lua_type(L, 1) == LUA_TNUMBER && vector_at(L, 2, v)) {
			const double s = lua_tonumber(L, 1);
			return push_vector(L, {v.x * s, v.y * s, v.z * s});
		}
		return sol2_instead(L);
	}
	static int vector_divide(lua_State* L)
	{
		Vector3 v{};
		if (lua_type(L, 2) != LUA_TNUMBER || !vector_at(L, 1, v)) return sol2_instead(L);
		const double s = lua_tonumber(L, 2);
		return push_vector(L, {v.x / s, v.y / s, v.z / s});
	}
	static int vector_negate(lua_State* L)
	{
		Vector3 v{};
		if (!vector_at(L, 1, v)) return sol2_instead(L);
		return push_vector(L, {-v.x, -v.y, -v.z});
	}
	static int vector_equal(lua_State* L)
	{
		Vector3 a{}, b{};
		if (!vector_at(L, 1, a) || !vector_at(L, 2, b)) return sol2_instead(L);
		lua_pushboolean(L, a == b);
		return 1;
	}

	// Takes the finalizer off the metatables of a type's values, so new ones are not marked for finalization.
	template <class T>
	void without_finalizer()
	{
		static_assert(std::is_trivially_destructible_v<T>, "a type that owns something needs its finalizer");
		lua_State* L = lua.lua_state();
		for (const std::string* name : {&sol::usertype_traits<T>::metatable(), &sol::usertype_traits<const T>::metatable()}) {
			if (luaL_getmetatable(L, name->c_str()) == LUA_TTABLE) {
				lua_pushliteral(L, "__gc");
				lua_pushnil(L);
				lua_rawset(L, -3);
			}
			lua_pop(L, 1);
		}
	}

	// Quat: rotations, with Euler angles in degrees as Details shows them (glm's convention: x, then y, then z).
	void bind_rotations()
	{
		constexpr double to_radians = 3.14159265358979323846 / 180, to_degrees = 180 / 3.14159265358979323846;
		const auto normalized = [](Quaternion q) {
			const double length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
			return length > 0 ? Quaternion{q.x / length, q.y / length, q.z / length, q.w / length} : Quaternion{};
		};
		const auto multiply = [](const Quaternion& a, const Quaternion& b) {
			return Quaternion{a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
				a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
		};
		lua.new_usertype<Quaternion>("Quat",
			sol::call_constructor,
			sol::factories([] { return Quaternion{}; }, [normalized](double x, double y, double z, double w) { return normalized({x, y, z, w}); }),
			"x", sol::readonly(&Quaternion::x), "y", sol::readonly(&Quaternion::y), "z", sol::readonly(&Quaternion::z),
			"w", sol::readonly(&Quaternion::w),
			"from_euler",
			[](double x_degrees, double y_degrees, double z_degrees) {
				const double cx = std::cos(x_degrees * to_radians / 2), cy = std::cos(y_degrees * to_radians / 2), cz = std::cos(z_degrees * to_radians / 2);
				const double sx = std::sin(x_degrees * to_radians / 2), sy = std::sin(y_degrees * to_radians / 2), sz = std::sin(z_degrees * to_radians / 2);
				return Quaternion{sx * cy * cz - cx * sy * sz, cx * sy * cz + sx * cy * sz, cx * cy * sz - sx * sy * cz, cx * cy * cz + sx * sy * sz};
			},
			"axis_angle",
			[](const Vector3& axis, double degrees) {
				const double length = std::hypot(axis.x, axis.y, axis.z);
				if (length <= 0) return Quaternion{};
				const double s = std::sin(degrees * to_radians / 2) / length;
				return Quaternion{axis.x * s, axis.y * s, axis.z * s, std::cos(degrees * to_radians / 2)};
			},
			"euler",
			[](const Quaternion& q) {
				const double pitch = std::atan2(2 * (q.y * q.z + q.w * q.x), q.w * q.w - q.x * q.x - q.y * q.y + q.z * q.z);
				const double yaw = std::asin(std::clamp(-2 * (q.x * q.z - q.w * q.y), -1.0, 1.0));
				const double roll = std::atan2(2 * (q.x * q.y + q.w * q.z), q.w * q.w + q.x * q.x - q.y * q.y - q.z * q.z);
				return Vector3{pitch * to_degrees, yaw * to_degrees, roll * to_degrees};
			},
			"rotate",
			[](const Quaternion& q, const Vector3& v) {
				const Vector3 u{q.x, q.y, q.z};
				const auto cross = [](const Vector3& a, const Vector3& b) { return Vector3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
				const Vector3 t = cross(u, v);
				const Vector3 twice{2 * t.x, 2 * t.y, 2 * t.z};
				const Vector3 c = cross(u, twice);
				return Vector3{v.x + q.w * twice.x + c.x, v.y + q.w * twice.y + c.y, v.z + q.w * twice.z + c.z};
			},
			"inverse", [](const Quaternion& q) { return Quaternion{-q.x, -q.y, -q.z, q.w}; },
			sol::meta_function::multiplication, multiply,
			sol::meta_function::equal_to, [](const Quaternion& a, const Quaternion& b) { return a == b; },
			sol::meta_function::to_string,
			[](const Quaternion& q) {
				return "Quat(" + format_number(q.x) + ", " + format_number(q.y) + ", " + format_number(q.z) + ", " + format_number(q.w) + ")";
			});
	}

	ScriptHost& world() const
	{
		if (!host) throw std::runtime_error("this needs a running game: scripts reach the world only in Play and Simulate");
		return *host;
	}
	// The world, once it is known that the entity is in it.
	ScriptHost& world_of(const EntityRef& entity) const
	{
		ScriptHost& w = world();
		if (!entity.id) throw std::runtime_error("this Entity() names no entity");
		if (!w.exists(entity.id)) throw std::runtime_error("entity " + std::to_string(entity.id) + " no longer exists");
		return w;
	}
	sol::object entity_or_nil(EntityId id) { return id ? sol::make_object(lua, EntityRef{id}) : sol::make_object(lua, sol::lua_nil); }

	// What scripts can do, through the host (script_host.h): methods of Entity, and the engine, input and game tables.
	void bind_world(sol::usertype<EntityRef>& entity)
	{
		entity["valid"] = sol::property([this](const EntityRef& e) { return host && e.id && host->exists(e.id); });
		entity["name"] = sol::property([this](const EntityRef& e) { return world_of(e).name(e.id); });
		entity["parent"] = sol::property([this](const EntityRef& e) { return entity_or_nil(world_of(e).parent(e.id)); });
		entity["children"] = [this](const EntityRef& e) {
			std::vector<EntityRef> children;
			for (const EntityId id : world_of(e).children(e.id)) children.push_back(EntityRef{id});
			return sol::as_table(std::move(children));
		};
		entity["position"] = sol::property([this](const EntityRef& e) { return world_of(e).local(e.id).position; },
			[this](const EntityRef& e, const Vector3& position) {
				auto& w = world_of(e);
				auto t = w.local(e.id);
				t.position = position;
				w.set_local(e.id, t);
			});
		entity["rotation"] = sol::property([this](const EntityRef& e) { return world_of(e).local(e.id).rotation; },
			[this](const EntityRef& e, const Quaternion& rotation) {
				auto& w = world_of(e);
				auto t = w.local(e.id);
				t.rotation = rotation;
				w.set_local(e.id, t);
			});
		entity["scale"] = sol::property([this](const EntityRef& e) { return world_of(e).local(e.id).scale; },
			[this](const EntityRef& e, const Vector3& scale) {
				auto& w = world_of(e);
				auto t = w.local(e.id);
				t.scale = scale;
				w.set_local(e.id, t);
			});
		entity["world_position"] = sol::property([this](const EntityRef& e) { return world_of(e).world_position(e.id); },
			[this](const EntityRef& e, const Vector3& position) { world_of(e).set_world_position(e.id, position); });
		entity["world_rotation"] = sol::property([this](const EntityRef& e) { return world_of(e).world_rotation(e.id); });
		entity["destroy"] = [this](const EntityRef& e) { world_of(e).destroy(e.id); };
		entity["velocity"] = sol::property(
			[this](const EntityRef& e) {
				const auto v = world_of(e).velocity(e.id);
				return v ? sol::make_object(lua, *v) : sol::make_object(lua, sol::lua_nil);
			},
			[this](const EntityRef& e, const Vector3& velocity) {
				if (!world_of(e).set_velocity(e.id, velocity)) throw std::runtime_error("entity " + std::to_string(e.id) + " has no body that moves");
			});
		entity["dynamic"] = sol::property([this](const EntityRef& e) { return world_of(e).is_dynamic(e.id); });
		entity["apply_impulse"] = [this](const EntityRef& e, const Vector3& impulse, sol::optional<Vector3> point) {
			auto& w = world_of(e);
			return w.apply_impulse(e.id, impulse, point ? *point : w.world_position(e.id));
		};
		entity["play"] = [this](const EntityRef& e, const std::string& clip, sol::optional<double> blend, sol::optional<bool> loop) {
			world_of(e).play_clip(e.id, clip, blend.value_or(0.2), loop.value_or(true));
		};
		entity["fire_effect"] = [this](const EntityRef& e, sol::optional<Vector3> point, sol::optional<Vector3> direction, sol::optional<double> strength) {
			auto& w = world_of(e);
			w.fire_effect(e.id, point ? *point : w.world_position(e.id), direction.value_or(Vector3{0, 1, 0}), strength.value_or(1.0));
		};
		entity["ragdoll"] = [this](const EntityRef& e) { world_of(e).ragdoll(e.id); };
		// Its Animator's graph (Milestone 11): parameters by name, triggers, and the state it is in.
		entity["set_param"] = [this](const EntityRef& e, const std::string& name, const sol::object& value) {
			auto& w = world_of(e);
			if (value.get_type() == sol::type::boolean) w.set_graph_param(e.id, name, value.as<bool>());
			else if (value.get_type() == sol::type::number) w.set_graph_param(e.id, name, value.as<double>());
			else throw std::runtime_error("set_param takes a number or a boolean for '" + name + "'");
		};
		entity["trigger"] = [this](const EntityRef& e, const std::string& name) { world_of(e).graph_trigger(e.id, name); };
		entity["param"] = [this](const EntityRef& e, const std::string& name) -> sol::object {
			const auto now = world_of(e).graph_param(e.id, name);
			if (!now) return sol::make_object(lua, sol::lua_nil);
			return now->boolean ? sol::make_object(lua, now->value != 0) : sol::make_object(lua, now->value);
		};
		entity["anim_state"] = [this](const EntityRef& e) -> sol::object {
			const auto state = world_of(e).graph_state(e.id);
			return state ? sol::make_object(lua, *state) : sol::make_object(lua, sol::lua_nil);
		};
		// Its states as its object file names them (Milestone 14, slice 4).
		entity["object_state"] = [this](const EntityRef& e, const std::string& name) { return world_of(e).object_state(e.id, name); };
		entity["set_object_state"] = [this](const EntityRef& e, const std::string& name, const std::string& value, sol::optional<bool> at_once) {
			world_of(e).set_object_state(e.id, name, value, at_once.value_or(false));
		};
		entity["damage"] = [this](const EntityRef& e, double amount) {
			auto& w = world_of(e);
			w.damage(e.id, amount, w.world_position(e.id));
		};
		entity["health"] = sol::property([this](const EntityRef& e) {
			const auto health = world_of(e).health(e.id);
			return health ? sol::make_object(lua, *health) : sol::make_object(lua, sol::lua_nil);
		});
		// Another entity's script instance, to read its fields or call its functions; nil when it has none running.
		entity["script"] = sol::property([this](const EntityRef& e) -> sol::object {
			const auto found = instances.find(e.id);
			if (found == instances.end() || !found->second.enabled) return sol::make_object(lua, sol::lua_nil);
			return found->second.self;
		});

		sol::table engine = lua.create_named_table("engine");
		engine.set_function("find", [this](const std::string& name) { return entity_or_nil(world().find(name)); });
		engine.set_function("spawn", [this](const EntityRef& original, sol::optional<Vector3> position, sol::optional<Quaternion> rotation) {
			auto& w = world_of(original);
			return EntityRef{w.spawn(original.id, position ? *position : w.world_position(original.id), rotation ? *rotation : w.world_rotation(original.id))};
		});
		engine.set_function("raycast", [this](const Vector3& origin, const Vector3& direction, sol::optional<double> distance, sol::optional<EntityRef> ignore) -> sol::object {
			const auto hit = world().raycast(origin, direction, distance.value_or(1000.0), ignore ? ignore->id : 0);
			if (!hit) return sol::make_object(lua, sol::lua_nil);
			sol::table result = lua.create_table();
			result["entity"] = entity_or_nil(hit->entity);
			result["point"] = hit->point;
			result["normal"] = hit->normal;
			result["distance"] = hit->distance;
			return result;
		});
		engine.set_function("ticks", [this] { return static_cast<lua_Integer>(world().ticks()); });
		engine.set_function("time", [this] {
			const auto& w = world();
			return static_cast<double>(w.ticks()) * w.step_seconds();
		});
		sol::table input = lua.create_table();
		input.set_function("held", [this](const std::string& action) { return world().held(action); });
		input.set_function("pressed", [this](const std::string& action) { return world().pressed(action); });
		// Milestone 10: down is held by another name, as the plan names it; axis reads the game's named axes.
		input.set_function("down", [this](const std::string& action) { return world().held(action); });
		input.set_function("axis", [this](const std::string& name) { return world().axis(name); });
		engine["input"] = input;
		sol::table game = lua.create_table();
		game.set_function("active", [this] { return host && host->has_game(); });
		game.set_function("score", [this] { return world().score(); });
		game.set_function("add_score", [this](int points, sol::optional<std::string> message) { world().add_score(points, message.value_or(std::string())); });
		game.set_function("announce", [this](const std::string& message) { world().announce(message); });
		game.set_function("time_left", [this] { return world().time_left(); });
		game.set_function("add_time", [this](double seconds) { world().add_time(seconds); });
		game.set_function("give_ammo", [this](int rounds) { world().give_ammo(rounds); });
		game.set_function("targets_left", [this] { return world().targets_left(); });
		game.set_function("targets", [this] {
			std::vector<EntityRef> standing;
			for (const EntityId id : world().targets()) standing.push_back(EntityRef{id});
			return sol::as_table(std::move(standing));
		});
		game.set_function("player", [this] { return entity_or_nil(world().player()); });
		game.set_function("controlled", [this] { return entity_or_nil(world().controlled()); });
		game.set_function("phase", [this] { return world().phase(); });
		game.set_function("win", [this] { world().win(); });
		game.set_function("lose", [this] { world().lose(); });
		game.set_function("load_scene", [this](const std::string& scene) { world().load_scene(scene); });
		engine["game"] = game;
		// What characters do with things (Milestone 14, slice 4): engine.interact.
		sol::table interact = lua.create_table();
		const auto answered = [this](const InteractAnswer& answer) {
			const auto text = [this](const std::string& s) { return s.empty() ? sol::make_object(lua, sol::lua_nil) : sol::make_object(lua, s); };
			return std::make_tuple(answer.ok, text(answer.reason), text(answer.text));
		};
		// What engine.find and engine.interact.find gave is nil for a name that is not there: said so, where it is used.
		const auto given = [](const sol::object& value, const char* who) {
			if (value.is<EntityRef>()) return value.as<EntityRef>();
			const std::string type = value.valid() ? sol::type_name(value.lua_state(), value.get_type()) : "nil";
			throw std::runtime_error("the " + std::string(who) + " must be an entity, not " + (type == "nil" ? "nil: nothing has the name or the key it was looked up by, or it was left out" : "a " + type));
		};
		interact.set_function("can", [this, answered, given](const sol::object& who, const sol::object& what, const std::string& action) {
			const EntityRef actor = given(who, "actor"), object = given(what, "object");
			(void)world_of(object);
			return answered(world_of(actor).interact_can(actor.id, object.id, action));
		});
		interact.set_function("use", [this, answered, given](const sol::object& who, const sol::object& what, const std::string& action) {
			const EntityRef actor = given(who, "actor"), object = given(what, "object");
			(void)world_of(object);
			return answered(world_of(actor).interact_use(actor.id, object.id, action));
		});
		interact.set_function("cancel", [this, given](const sol::object& who) {
			const EntityRef actor = given(who, "actor");
			return world_of(actor).interact_cancel(actor.id);
		});
		interact.set_function("current", [this, given](const sol::object& who, sol::optional<std::string> channel) -> sol::object {
			const EntityRef actor = given(who, "actor");
			const auto now = world_of(actor).interact_current(actor.id, channel.value_or(std::string()));
			if (!now) return sol::make_object(lua, sol::lua_nil);
			sol::table result = lua.create_table();
			result["object"] = entity_or_nil(now->object);
			result["action"] = now->action;
			result["step"] = now->step;
			result["posture"] = now->posture;
			result["leaving"] = now->leaving;
			return result;
		});
		interact.set_function("target", [this] { return entity_or_nil(world().interact_target()); });
		interact.set_function("held", [this, given](const sol::object& who, sol::optional<std::string> hand) {
			const EntityRef actor = given(who, "actor");
			return entity_or_nil(world_of(actor).interact_held(actor.id, hand.value_or(std::string())));
		});
		interact.set_function("suspend", [this](const std::string& reason) { world().interact_suspend(reason); });
		interact.set_function("resume", [this](const std::string& reason) { world().interact_resume(reason); });
		interact.set_function("find", [this](const std::string& key) { return entity_or_nil(world().interact_find(key)); });
		engine["interact"] = interact;
		// Hordes (Milestone 9): engine.horde.
		sol::table horde = lua.create_table();
		horde.set_function("active", [this] { return host && host->has_horde(); });
		horde.set_function("count", [this] { return static_cast<lua_Integer>(world().horde_alive()); });
		horde.set_function("kills", [this] { return static_cast<lua_Integer>(world().horde_kills()); });
		horde.set_function("spawn", [this](const EntityRef& spawner, sol::optional<lua_Integer> count) {
			return static_cast<lua_Integer>(world().horde_spawn(spawner.id, static_cast<std::size_t>(std::max<lua_Integer>(count.value_or(1), 0))));
		});
		horde.set_function("set_spawning", [this](const EntityRef& spawner, bool on) { world().horde_set_spawning(spawner.id, on); });
		horde.set_function("damage", [this](const Vector3& center, double radius, double amount) {
			return static_cast<lua_Integer>(world().horde_damage(center, radius, amount));
		});
		horde.set_function("kill_all", [this] { world().horde_kill_all(); });
		engine["horde"] = horde;
		// Characters (Milestone 10): engine.character, on entities with a character_mover behavior.
		sol::table character = lua.create_table();
		character.set_function("move", [this](const EntityRef& e, double x, double z) { world_of(e).character_move(e.id, x, z); });
		character.set_function("jump", [this](const EntityRef& e) { world_of(e).character_jump(e.id); });
		character.set_function("grounded", [this](const EntityRef& e) { return world_of(e).character_grounded(e.id); });
		character.set_function("velocity", [this](const EntityRef& e) { return world_of(e).character_velocity(e.id); });
		engine["character"] = character;
		// The third-person camera (Milestone 11): engine.camera. Scripts speak degrees, the camera radians.
		static constexpr double degrees = 180.0 / std::numbers::pi;
		sol::table camera = lua.create_table();
		camera.set_function("active", [this] { return host && host->has_camera(); });
		camera.set_function("entity", [this] { return entity_or_nil(world().camera_entity()); });
		camera.set_function("target", [this] { return entity_or_nil(world().camera_target()); });
		camera.set_function("set_target", [this](const EntityRef& target) { world_of(target).camera_set_target(target.id); });
		camera.set_function("yaw", [this] { return world().camera_yaw() * degrees; });
		camera.set_function("pitch", [this] { return world().camera_pitch() * degrees; });
		camera.set_function("turn", [this](double yaw, double pitch) { world().camera_turn(yaw / degrees, pitch / degrees); });
		camera.set_function("set_angles", [this](double yaw, double pitch) { world().camera_set_angles(yaw / degrees, pitch / degrees); });
		camera.set_function("switch_shoulder", [this] { world().camera_switch_shoulder(); });
		camera.set_function("side", [this] { return static_cast<lua_Integer>(world().camera_side()); });
		camera.set_function("distance", [this] { return world().camera_distance(); });
		camera.set_function("set_distance", [this](double distance) { world().camera_set_distance(distance); });
		camera.set_function("forward", [this] { return world().camera_forward(); });
		camera.set_function("position", [this] { return world().camera_position(); });
		engine["camera"] = camera;
	}

	// Whole numbers go in as Lua integers, so a property of 3 prints as 3, not 3.0.
	sol::object make_object(const Value& value)
	{
		return std::visit(
			[this](const auto& v) -> sol::object {
				using T = std::decay_t<decltype(v)>;
				if constexpr (std::is_same_v<T, double>) {
					if (std::floor(v) == v && std::fabs(v) < 9007199254740992.0)
						return sol::make_object(lua, static_cast<lua_Integer>(v));
					return sol::make_object(lua, v);
				} else {
					return sol::make_object(lua, v);
				}
			},
			value);
	}

	static std::optional<Value> to_value(const sol::object& object)
	{
		switch (object.get_type()) {
		case sol::type::number: return Value{object.as<double>()};
		case sol::type::boolean: return Value{object.as<bool>()};
		case sol::type::string: return Value{object.as<std::string>()};
		case sol::type::userdata:
			if (object.is<Vector3>()) return Value{object.as<Vector3>()};
			if (object.is<Color>()) return Value{object.as<Color>()};
			if (object.is<EntityRef>()) return Value{object.as<EntityRef>()};
			if (object.is<AssetRef>()) return Value{object.as<AssetRef>()};
			return std::nullopt;
		default: return std::nullopt;
		}
	}

	// ---- Running ------------------------------------------------------------------------------------------------

	[[nodiscard]] bool tick_over() const noexcept
	{
		return tick_running && limits.instructions_per_tick != 0 && tick_used > limits.instructions_per_tick;
	}

	// A script's top level (loading or reloading it) is spared the tick's budget, never the call's: a load must not fail
	// because other scripts spent the tick, and an endless loop at the top level must still stop.
	// An aborted call counts as over it, at a top level too: that is what makes pcall and the like pass the error on.
	[[nodiscard]] bool over_budget() const noexcept
	{
		return aborting || instructions > limits.instructions_per_call || (tick_over() && loading == 0);
	}

	// The runtime whose call runs on this thread: work charged without a lua_State goes to it.
	static inline thread_local Impl* running = nullptr;

	// Counts `work` instructions, and what was charged for later, against the call and the tick. Once either is over,
	// every later look raises again, so a script that catches the error still stops. Outside a call (compiling a script
	// at the top level, the host pushing values) nothing counts and nothing is raised.
	static void charge(lua_State* L, std::uint64_t work)
	{
		Impl& self = of(L);
		if (self.call_depth == 0) return;
		work = saturating_add(work, std::exchange(self.pending, 0));
		self.instructions = saturating_add(self.instructions, work);
		if (self.tick_running) self.tick_used = saturating_add(self.tick_used, work);
		if (self.raising) return; // The message of a budget error, or the message handler: count only.
		if (self.aborting) raise_abort(L);
		if (self.instructions > self.limits.instructions_per_call) {
			raise(L, "took too long: more than " + std::to_string(self.limits.instructions_per_call) + " instructions in one call");
		} else if (self.tick_over() && self.loading == 0) {
			raise(L, "took too long: the scripts ran more than " + std::to_string(self.limits.instructions_per_tick)
				+ " instructions in this tick, " + std::to_string(self.instructions)
				+ " of them in this call; the calls left in this tick are skipped");
		}
	}

	// Work outside the instructions: charged, and added up apart for the recorder.
	static void charge_work(lua_State* L, std::uint64_t work)
	{
		Impl& self = of(L);
		if (self.call_depth > 0) self.library = saturating_add(self.library, work);
		charge(L, work);
	}

	// Sets the main thread's hook, which starts its count again; what it had counted is kept for the recorder.
	void restart_hook(int every)
	{
		lua_State* L = lua.lua_state();
		counted += static_cast<std::uint64_t>(engine_lua_counted(L));
		lua_sethook(L, &count_instructions, lua_gethookmask(L), every);
	}

	// Which events the main thread's hook comes for; its count goes on. The only place that adds or drops any.
	void arm_hook()
	{
		int mask = LUA_MASKCOUNT;
		if (watched != DebugEvents::None || aborting) mask |= LUA_MASKLINE;
		if (watched == DebugEvents::LinesAndCalls) mask |= LUA_MASKCALL;
		lua_State* L = lua.lua_state();
		if (lua_gethookmask(L) != mask) engine_lua_set_events(L, mask);
	}

	// Calls no message handler of a script's: hooks are off inside the count hook, so a loop in one would never stop. The
	// sandbox's xpcall passes the error on, and the engine's handler notes the place then.
	static void raise(lua_State* L, const std::string& message)
	{
		engine_lua_raise(L, message.c_str(), &of(L).raising, &message_handler);
	}

	static void raise_abort(lua_State* L) { raise(L, "stopped by the debugger"); }

	// The one hook. Every `hook_interval` instructions, or at the next one when work was charged for later; and, armed for
	// a debugger, at lines and calls.
	static void count_instructions(lua_State* L, lua_Debug* event)
	{
		if (event->event != LUA_HOOKCOUNT) return debug_event(L, event);
		const int every = lua_gethookcount(L);
		if (every != hook_interval) lua_sethook(L, &count_instructions, lua_gethookmask(L), hook_interval);
		Impl& self = of(L);
		self.hook_soon = false;
		self.counted += static_cast<std::uint64_t>(every);
		if (L != self.lua.lua_state()) self.coroutine_seen = true;
		charge(L, static_cast<std::uint64_t>(every));
	}

	// ---- Debugging ----------------------------------------------------------------------------------------------

	// On the main thread, that is.
	[[nodiscard]] bool can_stop() const { return debugger && debug_call && debug_call->can_stop && loading == 0 && !aborting; }
	[[nodiscard]] DebugPlace debug_place(lua_State* L, lua_Debug* event) const { return {L, event, debug_call->entity, debug_call->callback}; }
	// While a debugger looks or a script is stopped, no call of this runtime runs on the thread: what the host does
	// meanwhile (compiling a script to check it) is not charged to the stopped one.
	struct NotRunning {
		Impl& impl;
		Impl* const was = std::exchange(running, nullptr);
		explicit NotRunning(Impl& looked) : impl(looked) { impl.looked_at = true; }
		~NotRunning()
		{
			impl.looked_at = false;
			running = was;
		}
		NotRunning(const NotRunning&) = delete;
		NotRunning& operator=(const NotRunning&) = delete;
	};

	// A line or a call. It charges nothing. Once the calls are aborted it raises at each, so nothing a script does on the
	// way out (a __close function) runs on.
	static void debug_event(lua_State* L, lua_Debug* event)
	{
		Impl& self = of(L);
		++self.debug_events;
		if (L != self.lua.lua_state()) {
			engine_lua_set_events(L, LUA_MASKCOUNT); // A coroutine made while armed copied the events: it is not debugged.
		} else if (self.can_stop()) {
			const NotRunning paused(self);
			if (event->event == LUA_HOOKLINE) self.debugger->on_line(self.debug_place(L, event));
			else self.debugger->on_call(self.debug_place(L, event));
		}
		if (self.aborting) raise_abort(L);
	}

	// Around a callback, while there is a debugger.
	struct DebugScope {
		Impl& impl;
		const bool on;
		DebugCall call;
		const DebugCall* outer;
		DebugScope(Impl& owner, EntityId entity, std::size_t index) : impl(owner), on(owner.debugger != nullptr)
		{
			if (!on) return;
			call = {entity, callback_names[index], std::string_view(callback_names[index]) != "on_stop"};
			outer = std::exchange(impl.debug_call, &call);
		}
		~DebugScope()
		{
			if (!on) return;
			impl.debug_call = outer;
			if (!outer && impl.debugger) impl.debugger->on_call_end();
		}
		DebugScope(const DebugScope&) = delete;
		DebugScope& operator=(const DebugScope&) = delete;
	};

	// ---- Work outside the instructions ----------------------------------------------------------------------------

	// What a patched part of Lua did (engine_lua_budget.h). Only for states of a runtime, which all have this hook;
	// a coroutine has its state's.
	static void charge_library_work(lua_State* L, std::size_t work)
	{
		if (lua_gethook(L) != &count_instructions) return;
		charge_work(L, work);
	}

	// Work done where there is no lua_State (comparing long strings in a table lookup). It is charged at the next
	// charge or hook; the main thread's hook is set to come at its next instruction, so a script stops as soon as the
	// work is over its budget (in a coroutine, within `hook_interval` instructions).
	static void charge_later(std::size_t work)
	{
		Impl* self = running;
		if (!self || self->call_depth == 0) return;
		self->pending = saturating_add(self->pending, work);
		self->library = saturating_add(self->library, work);
		if (self->pending >= hook_interval && !self->hook_soon) {
			self->hook_soon = true;
			self->restart_hook(1);
		}
	}

	// collectgarbage("collect") walks the whole heap, and "step" up to as much as it is asked for: neither is a Lua
	// instruction, and a loop of them would otherwise run for as long as it liked. 1 per 32 bytes walked.
	static int charge_collect(lua_State* L)
	{
		Impl& self = of(L);
		std::size_t walked = self.allocator.used;
		if (std::string_view(luaL_checkstring(L, 1)) == "step") {
			const lua_Integer kilobytes = lua_tointegerx(L, 2, nullptr);
			const std::size_t asked = kilobytes > 0 && kilobytes < (lua_Integer{1} << 40) ? static_cast<std::size_t>(kilobytes) << 10 : 0;
			walked = std::min(walked, asked + (std::size_t{64} << 10));
		}
		charge_work(L, walked / 32);
		return 0;
	}

	static int is_over_budget(lua_State* L)
	{
		lua_pushboolean(L, of(L).over_budget());
		return 1;
	}

	// Records where the error happened, before the stack unwinds. Runs no Lua: a __tostring could raise again. The
	// traceback it makes is counted, never stopped. Lua calls it only for an error that no pcall between catches.
	static int message_handler(lua_State* L)
	{
		Impl& self = of(L);
		if (self.can_stop()) { // Only the engine's own calls have this handler, so this is the main thread.
			const NotRunning paused(self);
			self.debugger->on_error(self.debug_place(L, nullptr));
		}
		const int was_raising = std::exchange(self.raising, 1);
		self.last_place = {};
		lua_Debug frame{};
		for (int level = 1; lua_getstack(L, level, &frame); ++level) {
			if (!lua_getinfo(L, "Sl", &frame) || frame.currentline <= 0) continue;
			std::string source = frame.source ? frame.source : "";
			if (!source.empty() && (source[0] == '@' || source[0] == '=')) source.erase(0, 1);
			// The sandbox's own pcall passes a budget error on: the place is the script's line that called it.
			if (source == "sandbox") continue;
			self.last_place.script = std::move(source);
			self.last_place.line = frame.currentline;
			break;
		}
		luaL_traceback(L, L, nullptr, 1);
		self.last_place.traceback = lua_tostring(L, -1);
		lua_pop(L, 1);
		if (!lua_isstring(L, 1)) lua_pushfstring(L, "(the error is a %s value, not a message)", luaL_typename(L, 1));
		else lua_pushvalue(L, 1);
		self.raising = was_raising;
		return 1;
	}

	// ---- Recording ----------------------------------------------------------------------------------------------

	[[nodiscard]] WorkSum reading() const
	{
		return {{}, counted + static_cast<std::uint64_t>(engine_lua_counted(lua.lua_state())), 0, allocator.grown, allocator.shrunk};
	}
	// Opens a frame, and gives the library work of the frame around it, to hand back to close_reading().
	std::uint64_t open_frame(Recorder::Kind kind, bool in_turn = false)
	{
		if (!in_turn || !recorder.open_in_turn()) recorder.open(kind, reading());
		return std::exchange(library, 0);
	}
	WorkSum close_reading(std::uint64_t outer_library)
	{
		const auto time = recorder.now();
		WorkSum now = reading();
		now.time = time;
		now.library = std::exchange(library, outer_library);
		return now;
	}
	// A frame around one call or one load, closed however it is left; failed unless told otherwise.
	struct Recording {
		Impl& impl;
		const bool on;
		const Recorder::Kind kind;
		int script, row;
		std::size_t callback;
		std::uint64_t outer_library = 0;
		bool failed = true;
		Recording(Impl& owner, Recorder::Kind what, int script_row, std::size_t callback_index = 0, int instance_row = 0, bool in_turn = false)
			: impl(owner), on(owner.recorder.on()), kind(what), script(script_row), row(instance_row), callback(callback_index)
		{
			if (!on) return;
			if (kind == Recorder::Kind::Call) impl.recorder.count(row);
			outer_library = impl.open_frame(kind, in_turn);
		}
		~Recording()
		{
			if (!on) return;
			const WorkSum now = impl.close_reading(outer_library);
			if (kind == Recorder::Kind::Call) impl.recorder.close_call(now, script, callback, row, failed);
			else impl.recorder.close_load(now, script, failed);
		}
		Recording(const Recording&) = delete;
		Recording& operator=(const Recording&) = delete;
	};
	// Watches for coroutines while it lives, apart from the call or load around it.
	struct CoroutineWatch {
		bool& seen;
		const bool outer = std::exchange(seen, false);
		~CoroutineWatch() { seen = outer; }
	};

	void record(bool on, RecordClock clock)
	{
		if (!on) return recorder.stop(tick_used);
		recorder.start(clock);
		for (auto& [name, script] : scripts) {
			script.row = recorder.script(name);
			recorder.about(script.row, script.about);
		}
		for (auto& [entity, instance] : instances) instance.row = recorder.attach(entity, instance.loaded->row);
	}

	void forget(const Instance& instance)
	{
		if (recorder.on()) recorder.detach(instance.loaded->row, instance.row);
	}

	// Calls what is on the stack: a function and `nargs` arguments. The call's budget starts again; one inside another
	// (a script's top level, run when a script spawns an entity) counts towards the outer one too.
	int protected_call(int nargs, int nresults)
	{
		lua_State* L = lua.lua_state();
		const int base = lua_gettop(L) - nargs;
		lua_pushcfunction(L, &message_handler);
		lua_insert(L, base);
		const std::uint64_t outer = call_depth > 0 ? instructions : 0;
		instructions = 0;
		last_place = {};
		++call_depth;
		Impl* const previous = std::exchange(running, this);
		const int status = lua_pcall(L, nargs, nresults, base);
		running = previous;
		--call_depth;
		raising = 0; // A message whose making failed (out of memory) left it set.
		instructions = saturating_add(outer, instructions);
		if (call_depth == 0) {
			pending = 0;
			if (hook_soon) restart_hook(hook_interval);
			hook_soon = false;
		}
		lua_remove(L, base);
		return status;
	}

	// "/Game/Scripts/Gate:12: boom" -> the script, 12 and "boom", when the front names a script compiled here. Lua
	// shortens long names to "..." and their end.
	bool split_location(std::string& message, std::string& script, int& line) const
	{
		const auto colon = message.find(": ");
		if (colon == std::string::npos) return false;
		const auto line_start = message.rfind(':', colon - 1);
		if (line_start == std::string::npos || line_start + 1 >= colon) return false;
		const std::string where = message.substr(0, line_start);
		const std::string digits = message.substr(line_start + 1, colon - line_start - 1);
		if (!std::all_of(digits.begin(), digits.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }))
			return false;
		for (const auto& name : chunk_names) {
			const bool same = where == name;
			const bool shortened = where.starts_with("...") && name.ends_with(where.substr(3));
			if (!same && !shortened) continue;
			script = name;
			line = std::atoi(digits.c_str());
			message.erase(0, colon + 2);
			return true;
		}
		return false;
	}

	ScriptError error_from_stack(int status, std::string_view fallback_script)
	{
		lua_State* L = lua.lua_state();
		ScriptError error;
		if (status == LUA_ERRMEM) {
			error.message = "ran out of memory: the scripts of a game may use at most "
				+ std::to_string(limits.memory_bytes >> 20) + " MB";
		} else {
			error.message = lua_isstring(L, -1) ? lua_tostring(L, -1) : "unknown error";
		}
		lua_pop(L, 1);
		if (!split_location(error.message, error.script, error.line)) {
			error.script = last_place.script;
			error.line = last_place.line;
		}
		if (error.script.empty()) error.script = fallback_script;
		error.traceback = last_place.traceback;
		return error;
	}

	void remember_chunk(const std::string& name)
	{
		if (std::find(chunk_names.begin(), chunk_names.end(), name) == chunk_names.end()) chunk_names.push_back(name);
	}

	// Compiles a script's text with its own globals, which fall back to the shared libraries, and leaves the chunk on
	// the stack. On a syntax error, gives the error and leaves nothing.
	std::optional<ScriptError> compile(const ScriptSource& source)
	{
		lua_State* L = lua.lua_state();
		remember_chunk(source.name);
		if (source.text.find("coroutine") != std::string::npos) coroutine_seen = true;
		if (source.text.size() > max_script_bytes) {
			ScriptError error;
			error.script = source.name;
			error.message = "is larger than " + std::to_string(max_script_bytes >> 20) + " MB";
			return error;
		}
		const std::string chunk = "@" + source.name;
		const int status = luaL_loadbufferx(L, source.text.data(), source.text.size(), chunk.c_str(), "t");
		if (status != LUA_OK) {
			last_place = {};
			return error_from_stack(status, source.name);
		}
		sol::table globals = lua.create_table();
		sol::table fallback = lua.create_table();
		fallback["__index"] = lua.globals();
		globals[sol::metatable_key] = fallback;
		globals.push(L);
		lua_setupvalue(L, -2, 1); // The chunk's _ENV.
		return std::nullopt;
	}

	void print(sol::this_state state, const sol::variadic_args& args, bool warning)
	{
		lua_State* L = state;
		ScriptOutput line;
		line.warning = warning;
		lua_Debug frame{};
		if (lua_getstack(L, 1, &frame) && lua_getinfo(L, "Sl", &frame)) {
			std::string source = frame.source ? frame.source : "";
			if (!source.empty() && (source[0] == '@' || source[0] == '=')) source.erase(0, 1);
			line.script = std::move(source);
			line.line = frame.currentline;
		}
		for (std::size_t i = 0; i < args.size(); ++i) {
			if (i) line.text += '\t';
			std::size_t length = 0;
			const char* text = luaL_tolstring(L, args.stack_index() + static_cast<int>(i), &length);
			line.text.append(text, length);
			lua_pop(L, 1);
		}
		const std::size_t bytes = line.text.size();
		output.push_back(std::move(line));
		charge_work(L, bytes / 8); // Copied twice: a long line printed in a loop counts.
	}

	// `require`: runs a module once and keeps what it returned. Errors become Lua errors at the require.
	sol::object require(const std::string& name)
	{
		auto source = loader(name);
		if (!source) throw std::runtime_error("require \"" + name + "\": " + source.error().message);
		const std::string canonical = source.value().name;
		if (const auto known = modules.find(canonical); known != modules.end()) {
			if (coroutine_modules.contains(canonical)) coroutine_seen = true;
			return known->second;
		}
		if (std::find(requiring.begin(), requiring.end(), canonical) != requiring.end()) {
			std::string chain;
			for (const auto& step : requiring) chain += step + " -> ";
			throw std::runtime_error("require cycle: " + chain + canonical);
		}
		// What this module names is its own, and then that of whatever requires it too.
		struct Uses {
			bool& seen;
			const bool outer = std::exchange(seen, false);
			~Uses() { seen = seen || outer; }
		} uses{coroutine_seen};
		if (auto failed = compile(source.value())) throw std::runtime_error(failed->located());
		// Its text is the running one from here on, as its top level can be stopped in; if that fails, what ran before still does.
		struct Text {
			Impl& r;
			const std::string& name;
			std::optional<std::string> before{};
			bool ran = false;
			~Text()
			{
				if (!r.keep_texts || ran) return;
				const auto kept = r.module_texts.find(name);
				if (before) kept->second.swap(*before);
				else r.module_texts.erase(kept);
				++r.texts_revision;
			}
		} text{*this, canonical};
		if (keep_texts) {
			const auto [kept, first] = module_texts.try_emplace(canonical);
			if (!first) text.before = std::move(kept->second);
			kept->second = std::move(source.value().text);
			++texts_revision;
		}
		requiring.push_back(canonical);
		struct Pop {
			std::vector<std::string>& stack;
			~Pop() { stack.pop_back(); }
		} pop{requiring};
		lua_State* L = lua.lua_state();
		lua_call(L, 0, 1); // Its errors pass on to the script that required it.
		sol::object result = sol::stack::pop<sol::object>(L);
		if (result.get_type() == sol::type::lua_nil) result = sol::make_object(lua, true);
		modules.emplace(canonical, result);
		text.ran = true;
		if (coroutine_seen) coroutine_modules.insert(canonical);
		else coroutine_modules.erase(canonical);
		return result;
	}

	// ---- Scripts ------------------------------------------------------------------------------------------------

	Result<ScriptInfo> load(std::string_view name)
	{
		auto source = loader(name);
		if (!source) return source.error();
		const ScriptSource& script = source.value();
		if (const auto known = scripts.find(script.name); known != scripts.end()) return known->second.info;
		auto built = build_class(script);
		if (!built) return built.error();
		auto& [info, cls, about, row] = built.value();
		sol::table meta = lua.create_table();
		meta["__index"] = cls;
		meta.push(); // attach() puts it on every instance, and a script reaches it with getmetatable(self).
		engine_lua_lock_gc(lua.lua_state(), -1);
		lua_pop(lua.lua_state(), 1);
		scripts[script.name] = LoadedScript{info, cls, meta, about, row, callback_bits(info), keep_texts ? script.text : std::string()};
		if (keep_texts) ++texts_revision;
		return info;
	}

	struct Built {
		ScriptInfo info;
		sol::table cls;
		bool about = false;
		int row = 0;
	};
	// Runs a script's top level and reads the class it returns, storing nothing.
	Result<Built> build_class(const ScriptSource& script)
	{
		++loading;
		struct Done {
			int& depth;
			~Done() { --depth; }
		} done{loading};
		CoroutineWatch watch{coroutine_seen};
		const int row = recorder.on() ? recorder.script(script.name) : 0;
		Recording recording(*this, Recorder::Kind::Load, row);
		const auto failed_with = [this](ScriptError error) -> Result<Built> {
			const std::string message = error.located();
			if (!aborting) errors.push_back(std::move(error));
			return fail(ErrorCode::ParseError, message);
		};
		lua_State* L = lua.lua_state();
		const int top = lua_gettop(L);
		if (auto failed = compile(script)) return failed_with(std::move(*failed));
		if (const int status = protected_call(0, 1); status != LUA_OK) return failed_with(error_from_stack(status, script.name));
		auto invalid = [&](std::string message) {
			lua_settop(L, top);
			ScriptError error;
			error.script = script.name;
			error.message = std::move(message);
			return failed_with(std::move(error));
		};
		if (!lua_istable(L, -1))
			return invalid(std::string("must return a table, its class; it returned ") + luaL_typename(L, -1));
		sol::table cls(L, -1);
		lua_settop(L, top);

		ScriptInfo info;
		info.name = script.name;
		const sol::object properties = cls.raw_get<sol::object>("properties");
		if (properties.get_type() != sol::type::lua_nil) {
			if (properties.get_type() != sol::type::table) return invalid("its properties must be a table of names and defaults");
			for (const auto& [key, value] : properties.as<sol::table>()) {
				if (key.get_type() != sol::type::string) return invalid("its properties must be named by text");
				const std::string property = key.as<std::string>();
				if (!is_property_name(property) || property == "entity")
					return invalid("'" + property + "' cannot be a property name: use a letter or '_', then letters, digits or '_' (not a Lua word or 'entity')");
				auto converted = to_value(value);
				if (!converted)
					return invalid("property '" + property + "' must be a number, boolean, text, Vec3, Color, Entity or Asset; it is a " + std::string(sol::type_name(L, value.get_type())));
				if (const auto* text = std::get_if<std::string>(&*converted); text && text->size() > max_text_property_bytes)
					return invalid("property '" + property + "' is longer than " + std::to_string(max_text_property_bytes) + " bytes");
				info.properties.push_back({property, std::move(*converted)});
			}
			if (info.properties.size() > max_properties)
				return invalid("has more than " + std::to_string(max_properties) + " properties");
			std::sort(info.properties.begin(), info.properties.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
			order_by_source(info.properties, script.text);
		}
		for (const char* callback : callback_names) {
			const sol::object function = cls.raw_get<sol::object>(callback);
			if (function.get_type() == sol::type::lua_nil) continue;
			if (function.get_type() != sol::type::function) return invalid(std::string("its '") + callback + "' must be a function");
			info.callbacks.emplace_back(callback);
		}
		recording.failed = false;
		if (recorder.on()) recorder.about(row, coroutine_seen);
		return Built{std::move(info), std::move(cls), coroutine_seen, row};
	}

	// Runs a script again and swaps its class under every instance (D8). Instances keep their `self`, and gain the
	// defaults of properties that are new. On a failure the old class stays, and the error is reported.
	Result<ScriptInfo> reload_class(LoadedScript& loaded, const ScriptSource& source)
	{
		auto built = build_class(source);
		if (!built) return built.error();
		auto& [info, cls, about, row] = built.value();
		std::vector<const PropertyDecl*> added;
		for (const auto& decl : info.properties)
			if (!loaded.info.property(decl.name)) added.push_back(&decl);
		for (auto& [entity, instance] : instances) {
			if (instance.script != loaded.info.name) continue;
			for (const auto* decl : added)
				if (instance.self.raw_get<sol::object>(decl->name).get_type() == sol::type::lua_nil) instance.self[decl->name] = make_object(decl->default_value);
		}
		loaded.cls = cls;
		loaded.info = std::move(info);
		loaded.callbacks = callback_bits(loaded.info);
		loaded.instance_meta["__index"] = cls;
		loaded.about = about;
		if (keep_texts) loaded.text = source.text, ++texts_revision;
		if (recorder.on()) recorder.restart(loaded.row);
		return loaded.info;
	}

	Result<void> reload(std::string_view name)
	{
		auto source = loader(name);
		if (!source) return source.error();
		const std::string canonical = source.value().name;
		if (const auto found = scripts.find(canonical); found != scripts.end()) {
			auto reloaded = reload_class(found->second, source.value());
			if (!reloaded) return reloaded.error();
			return {};
		}
		// A module: run it again when next required, and run every script again so each requires the new one.
		if (modules.erase(canonical)) {
			std::optional<Error> first;
			for (auto& [script_name, loaded] : scripts) {
				auto again = loader(script_name);
				if (!again) { if (!first) first = again.error(); continue; }
				if (auto reloaded = reload_class(loaded, again.value()); !reloaded && !first) first = reloaded.error();
			}
			if (first) return *first;
			return {};
		}
		return fail(ErrorCode::NotFound, canonical + " is not loaded");
	}

	Result<void> attach(EntityId entity, std::string_view name, std::span<const PropertyOverride> overrides)
	{
		auto loaded = load(name);
		if (!loaded) return loaded.error();
		LoadedScript& script = scripts.at(loaded.value().name);
		sol::table self = lua.create_table();
		for (const auto& decl : script.info.properties) {
			const Value* value = &decl.default_value;
			for (const auto& [key, given] : overrides) {
				if (key != decl.name) continue;
				if (type_of(given) == type_of(decl.default_value)) {
					value = &given;
				} else {
					ScriptError error;
					error.script = script.info.name;
					error.entity = entity;
					error.message = "property '" + decl.name + "' is a " + to_string(type_of(decl.default_value))
						+ ", but the scene gives a " + to_string(type_of(given)) + "; the default is used";
					errors.push_back(std::move(error));
				}
			}
			self[decl.name] = make_object(*value);
		}
		self["entity"] = EntityRef{entity};
		self[sol::metatable_key] = script.instance_meta;
		if (const auto old = instances.find(entity); old != instances.end()) forget(old->second);
		instances[entity] = Instance{script.info.name, &script, std::move(self), true, recorder.on() ? recorder.attach(entity, script.row) : Recorder::no_row};
		return {};
	}

	// Of one of callback_names, which is all a script can define; anything else is past the last.
	static std::size_t callback_index(std::string_view callback)
	{
		return static_cast<std::size_t>(std::find(std::begin(callback_names), std::end(callback_names), callback) - std::begin(callback_names));
	}
	static std::uint32_t callback_bits(const ScriptInfo& info)
	{
		std::uint32_t bits = 0;
		for (const auto& callback : info.callbacks) bits |= std::uint32_t{1} << callback_index(callback);
		return bits;
	}

	// `index` is the callback's. `in_turn`: a call made on every instance (tick, late_tick), whose skipped and stopped instances go first next time.
	bool call(EntityId entity, Instance& instance, std::string_view callback, std::size_t index, std::span<const Value> args, bool in_turn)
	{
		LoadedScript& script = *instance.loaded;
		if (!instance.enabled || !(script.callbacks >> index & 1)) {
			recorder.break_turn();
			return false;
		}
		if (aborting) return false;
		if (tick_over()) {
			// Skipped: this tick's budget is spent. The instance runs again next tick, among the first.
			if (in_turn) starved.try_emplace(entity, tick_serial);
			if (recorder.on()) recorder.skip(script.row, index, instance.row);
			return false;
		}
		const DebugScope debugged(*this, entity, index);
		CoroutineWatch watch{coroutine_seen};
		Recording recording(*this, Recorder::Kind::Call, script.row, index, instance.row, in_turn);
		lua_State* L = lua.lua_state();
		const int top = lua_gettop(L);
		const sol::object function = script.cls.raw_get<sol::object>(callback);
		function.push(L);
		instance.self.push(L);
		for (const auto& arg : args) make_object(arg).push(L);
		const int status = protected_call(1 + static_cast<int>(args.size()), 0);
		if (tick_running) tick_by_entity[entity] = saturating_add(tick_by_entity[entity], instructions);
		if (status != LUA_OK && !aborting) { // An aborted call is nobody's error.
			ScriptError error = error_from_stack(status, instance.script);
			error.callback = std::string(callback);
			error.entity = entity;
			// Stopped by the tick's budget alone: this call happened to be the one that crossed it, so the instance is
			// not to blame and stays enabled; it keeps its place among those waiting (first, if it was waiting already).
			// The error names the instance that ran most this tick.
			if (tick_over() && instructions <= limits.instructions_per_call) {
				error.message += "; " + heaviest_of_tick();
				if (in_turn) starved.try_emplace(entity, tick_serial);
			} else {
				instance.enabled = false;
				starved.erase(entity);
			}
			errors.push_back(std::move(error));
		}
		if (status == LUA_OK && in_turn) starved.erase(entity);
		if (coroutine_seen && !script.about) {
			script.about = true;
			if (recorder.on()) recorder.about(script.row, true);
		}
		recording.failed = status != LUA_OK;
		lua_settop(L, top);
		return status == LUA_OK;
	}

	// "the most this tick: entity 4 (/Game/Scripts/Busy), 900000 instructions"
	std::string heaviest_of_tick() const
	{
		EntityId most = 0;
		std::uint64_t used = 0;
		for (const auto& [entity, count] : tick_by_entity) {
			if (count <= used) continue;
			most = entity;
			used = count;
		}
		const auto found = instances.find(most);
		const std::string script = found != instances.end() ? found->second.script : std::string("?");
		return "the most this tick: entity " + std::to_string(most) + " (" + script + "), " + std::to_string(used) + " instructions";
	}
};

namespace {

Error stopped_error(const char* what) { return fail(ErrorCode::InvalidState, std::string(what) + ": a script is stopped in the debugger"); }

} // namespace

ScriptRuntime::ScriptRuntime(ScriptLoader loader, RuntimeLimits limits, std::uint64_t random_seed, ScriptHost* host)
	: impl_(std::make_unique<Impl>(std::move(loader), limits, random_seed, host))
{
}

ScriptRuntime::~ScriptRuntime()
{
	if (impl_->debugger) impl_->debugger->on_runtime_gone();
}

Result<ScriptInfo> ScriptRuntime::load(std::string_view name)
{
	if (impl_->held) return stopped_error("cannot load a script");
	return impl_->load(name);
}

std::vector<std::string> ScriptRuntime::loaded() const
{
	std::vector<std::string> names;
	for (const auto& entry : impl_->scripts) names.push_back(entry.first);
	for (const auto& entry : impl_->modules) names.push_back(entry.first);
	std::sort(names.begin(), names.end());
	return names;
}

Result<void> ScriptRuntime::reload(std::string_view name)
{
	if (impl_->held) return stopped_error("cannot reload a script");
	return impl_->reload(name);
}

Result<void> ScriptRuntime::attach(EntityId entity, std::string_view script, std::span<const PropertyOverride> overrides)
{
	if (impl_->held) return stopped_error("cannot give an entity a script");
	return impl_->attach(entity, script, overrides);
}

void ScriptRuntime::detach(EntityId entity)
{
	if (impl_->held) return;
	if (const auto found = impl_->instances.find(entity); found != impl_->instances.end()) impl_->forget(found->second);
	impl_->instances.erase(entity);
	impl_->starved.erase(entity);
}

bool ScriptRuntime::has_instance(EntityId entity) const { return impl_->instances.contains(entity); }

bool ScriptRuntime::enabled(EntityId entity) const
{
	const auto found = impl_->instances.find(entity);
	return found != impl_->instances.end() && found->second.enabled;
}

std::vector<EntityId> ScriptRuntime::instances() const
{
	std::vector<EntityId> ids;
	ids.reserve(impl_->instances.size());
	for (const auto& [id, instance] : impl_->instances) ids.push_back(id);
	return ids;
}

void ScriptRuntime::begin_tick()
{
	if (impl_->held) return;
	++impl_->tick_serial;
	if (impl_->recorder.on()) impl_->recorder.begin_tick(impl_->tick_serial, impl_->tick_used);
	impl_->tick_running = true;
	impl_->tick_used = 0;
	impl_->tick_by_entity.clear();
}

bool ScriptRuntime::tick_spent() const noexcept { return impl_->tick_over(); }

std::uint64_t ScriptRuntime::tick_instructions() const noexcept { return impl_->tick_used; }

std::size_t ScriptRuntime::call(std::string_view callback, std::span<const Value> args)
{
	if (impl_->held) return 0;
	// The instances there were when the call began: one a script attaches meanwhile (a spawned copy) waits for the next.
	// Entity order, but those a spent tick skipped go first, the longest waiting first: while the scripts run over their
	// tick's budget, each instance still gets its turn.
	std::vector<EntityId> order = instances();
	if (!impl_->starved.empty()) {
		const auto since = [this](EntityId entity) {
			const auto found = impl_->starved.find(entity);
			return found != impl_->starved.end() ? found->second : std::numeric_limits<std::uint64_t>::max();
		};
		std::stable_sort(order.begin(), order.end(), [&](EntityId a, EntityId b) { return since(a) < since(b); });
	}
	const std::size_t index = Impl::callback_index(callback);
	impl_->recorder.break_turn();
	std::size_t succeeded = 0;
	for (const EntityId entity : order) {
		const auto found = impl_->instances.find(entity);
		if (found != impl_->instances.end() && impl_->call(entity, found->second, callback, index, args, true)) ++succeeded;
	}
	return succeeded;
}

bool ScriptRuntime::call(EntityId entity, std::string_view callback, std::span<const Value> args)
{
	if (impl_->held) return false;
	const auto found = impl_->instances.find(entity);
	return found != impl_->instances.end() && impl_->call(entity, found->second, callback, Impl::callback_index(callback), args, false);
}

void ScriptRuntime::record(bool on, RecordClock clock)
{
	if (!impl_->held) impl_->record(on, clock);
}

ScriptCosts ScriptRuntime::costs(std::size_t recent_ticks) const { return costs(CostsScope{recent_ticks}); }

ScriptCosts ScriptRuntime::costs(const CostsScope& scope) const { return impl_->recorder.report(scope, impl_->tick_used); }

std::vector<InstanceProfile> ScriptRuntime::heaviest_instances(std::string_view script, std::size_t count, CostWeight weight) const
{
	return impl_->recorder.heaviest(script, count, weight);
}

ScriptRuntime::Measuring::Measuring(ScriptRuntime& runtime, HostWork work) : runtime_(runtime.impl_->recorder.on() ? &runtime : nullptr)
{
	if (!runtime_) return;
	using Kind = Recorder::Kind;
	outer_library_ = runtime.impl_->open_frame(work == HostWork::Tick ? Kind::Tick : work == HostWork::Apply ? Kind::Apply : Kind::Stop);
}

ScriptRuntime::Measuring::~Measuring()
{
	if (runtime_) runtime_->impl_->recorder.close_host(runtime_->impl_->close_reading(outer_library_));
}

void ScriptRuntime::set_debug_hook(DebugHook* hook) noexcept
{
	DebugHook* const was = std::exchange(impl_->debugger, hook);
	if (was && hook && was != hook) was->on_runtime_gone();
}

void ScriptRuntime::watch(DebugEvents events)
{
	impl_->watched = events;
	impl_->arm_hook();
}

std::uint64_t ScriptRuntime::debug_events() const noexcept { return impl_->debug_events; }

void ScriptRuntime::abort_calls()
{
	impl_->aborting = true;
	impl_->arm_hook();
}

void ScriptRuntime::clear_abort()
{
	impl_->aborting = false;
	impl_->arm_hook();
}

bool ScriptRuntime::aborting() const noexcept { return impl_->aborting; }

void ScriptRuntime::hold(bool stopped)
{
	if (stopped == std::exchange(impl_->held, stopped) || !impl_->recorder.on()) return;
	if (stopped) impl_->recorder.hold();
	else impl_->recorder.go_on();
}

bool ScriptRuntime::held() const noexcept { return impl_->held; }

void ScriptRuntime::keep_texts() noexcept { impl_->keep_texts = true; }

ScriptRuntime::RunningText ScriptRuntime::text_of(std::string_view name) const
{
	if (!impl_->keep_texts) return {};
	if (const auto script = impl_->scripts.find(std::string(name)); script != impl_->scripts.end()) return {&script->second.text, false};
	if (const auto module = impl_->module_texts.find(name); module != impl_->module_texts.end()) return {&module->second, true};
	return {};
}

std::uint64_t ScriptRuntime::texts_revision() const noexcept { return impl_->texts_revision; }

bool ScriptRuntime::push_self(EntityId entity) const
{
	const auto found = impl_->instances.find(entity);
	if (found == impl_->instances.end()) return false;
	found->second.self.push(impl_->lua.lua_state());
	return true;
}

std::optional<Value> ScriptRuntime::field(EntityId entity, std::string_view name) const
{
	if (impl_->looked_at) return std::nullopt; // It makes a string, and keeps the value, in the state.
	const auto found = impl_->instances.find(entity);
	if (found == impl_->instances.end()) return std::nullopt;
	return Impl::to_value(found->second.self.raw_get<sol::object>(name));
}

ScriptRuntime::FieldNow ScriptRuntime::field_now(EntityId entity, std::string_view name) const
{
	FieldNow now;
	if (impl_->looked_at) return now;
	const auto found = impl_->instances.find(entity);
	if (found == impl_->instances.end()) return now;
	lua_State* L = impl_->lua.lua_state();
	const int top = lua_gettop(L), table = top + 1;
	found->second.self.push(L);
	// The instance, its class, and what a class may stand on: raw reads, so no script runs. A ring of them ends.
	for (int depth = 0; depth < 16; ++depth) {
		lua_pushlstring(L, name.data(), name.size());
		if (lua_rawget(L, table) != LUA_TNIL) {
			now.type = luaL_typename(L, -1);
			now.value = Impl::to_value(sol::object(L, -1));
			break;
		}
		if (!lua_getmetatable(L, table)) break;
		lua_pushliteral(L, "__index");
		if (lua_rawget(L, -2) != LUA_TTABLE) break;
		lua_replace(L, table);
		lua_settop(L, table);
	}
	lua_settop(L, top);
	return now;
}

std::string ScriptRuntime::script_of(EntityId entity) const
{
	const auto found = impl_->instances.find(entity);
	return found == impl_->instances.end() ? std::string() : found->second.script;
}

std::vector<PropertyDecl> ScriptRuntime::properties(EntityId entity) const
{
	const auto found = impl_->instances.find(entity);
	if (found == impl_->instances.end()) return {};
	const auto script = impl_->scripts.find(found->second.script);
	return script == impl_->scripts.end() ? std::vector<PropertyDecl>{} : script->second.info.properties;
}

std::vector<ScriptError> ScriptRuntime::take_errors() { return std::exchange(impl_->errors, {}); }

std::vector<ScriptOutput> ScriptRuntime::take_output() { return std::exchange(impl_->output, {}); }

std::size_t ScriptRuntime::memory_used() const noexcept { return impl_->allocator.used; }

const RuntimeLimits& ScriptRuntime::limits() const noexcept { return impl_->limits; }

Result<ScriptInfo> inspect_script(std::string_view name, const ScriptLoader& loader)
{
	ScriptRuntime runtime(loader, RuntimeLimits{std::size_t{32} << 20, 1'000'000});
	return runtime.load(name);
}

void order_by_source(std::vector<PropertyDecl>& properties, std::string_view text)
{
	auto first_assignment = [&](std::string_view name) {
		for (std::size_t at = text.find(name); at != std::string_view::npos; at = text.find(name, at + 1)) {
			if (at > 0 && (is_identifier_char(text[at - 1]) || text[at - 1] == '.')) continue;
			std::size_t next = at + name.size();
			if (next < text.size() && is_identifier_char(text[next])) continue;
			while (next < text.size() && (text[next] == ' ' || text[next] == '\t')) ++next;
			if (next < text.size() && text[next] == '=' && (next + 1 >= text.size() || text[next + 1] != '=')) return at;
		}
		return std::string_view::npos;
	};
	std::vector<std::pair<std::size_t, PropertyDecl>> placed;
	placed.reserve(properties.size());
	for (auto& decl : properties) placed.emplace_back(first_assignment(decl.name), std::move(decl));
	std::stable_sort(placed.begin(), placed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
	properties.clear();
	for (auto& [at, decl] : placed) properties.push_back(std::move(decl));
}

} // namespace engine::scripting
