#include "debug_reader.h"

#include "engine/scripting/script_runtime.h"

#include <sol/sol.hpp> // For the names of its metatables and how its values lie in memory; nothing of it is called on a state.

#include <engine_lua_budget.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <type_traits>
#include <utility>
#include <vector>

namespace engine::scripting {

namespace {

using Kind = DebugPath::Step::Kind;

constexpr int room = 18;                 // Of the stack: a hook and a message handler both have more than 20 free.
constexpr std::size_t sorted_size = 1000; // Tables of at most this many entries are listed in the order of their keys.
constexpr std::size_t longest_key = 200;  // Of a text key that is shown, and named in a path.

std::string format_number(double value, const char* format = "%.14g")
{
	if (std::isnan(value)) return "nan";
	char text[40];
	std::snprintf(text, sizeof text, format, value);
	return text;
}

bool is_name(std::string_view text)
{
	const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
	return !text.empty() && letter(text[0]) && std::all_of(text.begin(), text.end(), [&](char c) { return letter(c) || (c >= '0' && c <= '9'); });
}

// The places of a function's stack that are no variable, which come after all that are.
bool is_temporary(std::string_view name) { return name.ends_with("temporary)"); }

std::string in_quotes(std::string_view text)
{
	std::string out = "\"";
	for (const char c : text) {
		const auto byte = static_cast<unsigned char>(c);
		if (c == '"' || c == '\\') out += '\\', out += c;
		else if (byte >= 32 && byte != 127) out += c;
		else {
			char number[8];
			std::snprintf(number, sizeof number, "\\%03d", byte);
			out += number;
		}
	}
	return out + '"';
}

// The front of a text, not cut within a character of UTF-8.
std::string front(std::string_view text, std::size_t most)
{
	if (text.size() <= most) return std::string(text);
	std::size_t end = most;
	while (end > 0 && most - end < 3 && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
	return std::string(text.substr(0, end));
}

std::string written(const DebugPath::Step& step)
{
	switch (step.kind) {
	case Kind::Local: return "(local " + std::to_string(step.integer) + ")";
	case Kind::Upvalue: return "(upvalue " + std::to_string(step.integer) + ")";
	case Kind::Vararg: return "(vararg " + std::to_string(step.integer) + ")";
	case Kind::Globals: return "(globals)";
	case Kind::Entity: return "(entity " + std::to_string(static_cast<EntityId>(step.integer)) + ")";
	case Kind::Name: return step.text;
	case Kind::Text: return is_name(step.text) ? "." + step.text : "[" + in_quotes(step.text) + "]";
	case Kind::Integer: return "[" + std::to_string(step.integer) + "]";
	case Kind::Number: return "[" + format_number(step.number, "%.17g") + "]";
	case Kind::Boolean: return step.integer ? "[true]" : "[false]";
	case Kind::Position: return "[#" + std::to_string(step.integer) + "]";
	}
	return {};
}

// A Lua string is given as it lies there; only for values that are strings, so none is converted.
std::string_view string_at(lua_State* L, int index)
{
	std::size_t length = 0;
	const char* text = lua_tolstring(L, index, &length);
	return {text, length};
}

template <class T>
const T& object_at(lua_State* L, int index)
{
	return **static_cast<T**>(sol::detail::align_usertype_pointer(lua_touserdata(L, index)));
}

// Collects the rows of a page out of all there are, in turn.
struct Pager {
	std::size_t first, count;
	DebugPage page;
	std::size_t seen = 0;
	bool full = false;
	// Is the next row one of the page's? Once `full`, no later one is.
	bool wants()
	{
		const std::size_t row = seen++;
		if (row < first) return false;
		if (row - first < count) return true;
		page.more = full = true;
		return false;
	}
};

// One reading. What a function leaves on the state's stack is said beside it.
class Look {
public:
	Look(lua_State* state, const DebugPlace& place, const ScriptRuntime& runtime, EngineTypes& types) : L(state), place_(place), runtime_(runtime), types_(types) {}

	std::string error;
	bool unknown = false; // The path's first name is none the function sees.
	DebugValue::Kind found_in = DebugValue::Kind::Entry; // Where the path begins.
	bool raw = false; // Only a table's own entries, whatever its metatable says.

	// ---- The stack ----

	bool first_frame(lua_Debug& at) const
	{
		for (bool some = lua_getstack(L, 0, &at) != 0; some; some = engine_lua_caller(L, &at) != 0)
			if (lua_getinfo(L, "Sl", &at) && at.currentline > 0 && !is_sandbox({at.source, at.srclen})) return true;
		return false;
	}
	// The sandbox's own functions are left out, with Lua's pcall that each calls.
	bool next_frame(lua_Debug& at) const
	{
		while (engine_lua_caller(L, &at)) {
			lua_getinfo(L, "S", &at);
			if (is_sandbox({at.source, at.srclen})) continue;
			if (at.what[0] != 'C') return true;
			lua_Debug caller = at;
			if (!engine_lua_caller(L, &caller)) return true;
			lua_getinfo(L, "S", &caller);
			if (!is_sandbox({caller.source, caller.srclen})) return true;
		}
		return false;
	}
	bool frame(int index, lua_Debug& at)
	{
		bool found = index >= 0 && first_frame(at);
		for (int i = 0; found && i < index; ++i) found = next_frame(at);
		if (!found) error = "there is no function " + std::to_string(index) + " on the stack";
		return found;
	}
	DebugFrame described(lua_Debug at) const
	{
		lua_getinfo(L, "Slnt", &at);
		DebugFrame out;
		out.tail = at.istailcall != 0;
		if (at.name) out.function = at.name;
		if (at.what[0] == 'C') return out;
		out.script = script_name(at);
		out.line = std::max(at.currentline, 0);
		out.begins = at.linedefined;
		if (at.what[0] == 'm') out.function = "top level";
		lua_Debug caller = at;
		if (out.function.empty() && !out.tail && !engine_lua_caller(L, &caller)) out.function = place_.callback;
		return out;
	}

	// ---- Values by path ----

	// Leaves the value on the stack, but an asset's name, which is not in the state, in `own`.
	bool resolve(int frame_index, const DebugPath& path, std::optional<std::string>& own)
	{
		const auto& root = path.steps.front();
		if (root.kind == Kind::Entity) {
			if (!runtime_.push_self(static_cast<EntityId>(root.integer))) return failed("entity " + std::to_string(static_cast<EntityId>(root.integer)) + " runs no script");
		} else {
			lua_Debug at{};
			if (!frame(frame_index, at) || !push_root(at, root)) return false;
		}
		std::string so_far = written(root);
		for (std::size_t i = 1; i < path.steps.size(); ++i) {
			const auto& step = path.steps[i];
			if (own) return failed(so_far + " is a string: nothing is in it");
			if (const int type = engine_type(-1); type >= 0) {
				if (step.kind != Kind::Text || !push_field(type, step.text, own)) return failed(so_far + ", " + with_article(type_names[type]) + ", has no field " + written(step) + " that can be read here");
				lua_replace(L, -2);
			} else if (lua_type(L, -1) == LUA_TTABLE) {
				if (!find(step)) return failed(so_far + written(step) + " is made by a function of the script's, and none is run here");
			} else {
				return failed(so_far + what_it_is(luaL_typename(L, -1), i == 1) + ": nothing is in it");
			}
			so_far += written(step);
		}
		return true;
	}

	// ---- Describing ----

	void describe(DebugValue& out, const std::optional<std::string>& own = std::nullopt)
	{
		const int type = own ? LUA_TSTRING : lua_type(L, -1);
		out.type = lua_typename(L, type);
		switch (type) {
		case LUA_TNIL: out.text = "nil"; break;
		case LUA_TBOOLEAN: out.text = lua_toboolean(L, -1) ? "true" : "false"; break;
		case LUA_TNUMBER: out.text = number_text(L, -1); break;
		case LUA_TSTRING: {
			const std::string_view text = own ? std::string_view(*own) : string_at(L, -1);
			out.text = front(text, max_debug_text);
			out.cut = out.text.size() < text.size();
			break;
		}
		case LUA_TTABLE:
			out.text = "table";
			lua_pushnil(L);
			out.opens = lua_next(L, -2) != 0;
			if (out.opens) lua_pop(L, 2);
			break;
		case LUA_TFUNCTION: {
			lua_Debug at{};
			lua_pushvalue(L, -1);
			lua_getinfo(L, ">S", &at);
			out.text = at.what[0] == 'C' ? std::string("function of the engine's") : "function " + script_name(at) + ":" + std::to_string(at.linedefined);
			break;
		}
		default:
			out.text = out.type;
			if (const int known = engine_type(-1); known >= 0) {
				out.type = type_names[known];
				out.text = object_text(known);
				out.opens = true;
			}
		}
	}

	std::optional<Value> plain(const std::optional<std::string>& own)
	{
		if (own) return Value{*own};
		switch (lua_type(L, -1)) {
		case LUA_TNUMBER: return Value{static_cast<double>(lua_tonumber(L, -1))};
		case LUA_TBOOLEAN: return Value{lua_toboolean(L, -1) != 0};
		case LUA_TSTRING: return Value{std::string(string_at(L, -1))};
		default: break;
		}
		switch (engine_type(-1)) {
		case vec3: return Value{object_at<Vector3>(L, -1)};
		case color: return Value{object_at<Color>(L, -1)};
		case entity: return Value{object_at<EntityRef>(L, -1)};
		case asset: return Value{object_at<AssetRef>(L, -1)};
		default: return std::nullopt;
		}
	}

	// ---- Pages ----

	// A function's locals, with its '...', its variables from outside, and its globals as one row.
	void list_frame(lua_Debug at, Pager& pager)
	{
		std::vector<std::string> names; // Of its locals, in Lua's numbering.
		while (const char* name = lua_getlocal(L, &at, static_cast<int>(names.size()) + 1)) {
			names.emplace_back(name);
			lua_pop(L, 1);
			if (is_temporary(name)) break;
		}
		const auto last = [&](std::string_view name) { return static_cast<std::size_t>(std::find(names.rbegin(), names.rend(), name).base() - names.begin()); }; // From 1.
		for (std::size_t n = 1; n <= names.size() && !pager.full; ++n) {
			if (!is_name(names[n - 1]) || names[n - 1] == "_ENV") continue; // Lua's own: "(temporary)", "(for state)".
			if (!pager.wants()) continue;
			lua_getlocal(L, &at, static_cast<int>(n));
			add(pager, DebugValue::Kind::Local, names[n - 1], last(names[n - 1]) == n ? names[n - 1] : "(local " + std::to_string(n) + ")");
		}
		if (lua_getinfo(L, "u", &at) && at.isvararg && lua_getinfo(L, "S", &at) && at.what[0] != 'C') {
			for (int n = 1; !pager.full && lua_getlocal(L, &at, -n); ++n) {
				if (pager.wants()) add(pager, DebugValue::Kind::Local, "...[" + std::to_string(n) + "]", "(vararg " + std::to_string(n) + ")");
				else lua_pop(L, 1);
			}
		}
		lua_getinfo(L, "f", &at);
		if (!lua_iscfunction(L, -1)) {
			for (int n = 1; !pager.full; ++n) {
				const char* name = lua_getupvalue(L, -1, n);
				if (!name) break;
				const std::string_view its = name;
				if (its != "_ENV" && pager.wants()) add(pager, DebugValue::Kind::Upvalue, std::string(its), last(its) == 0 ? std::string(its) : "(upvalue " + std::to_string(n) + ")");
				else lua_pop(L, 1);
			}
		}
		lua_pop(L, 1);
		if (!pager.full && push_globals(at)) {
			if (pager.wants()) add(pager, DebugValue::Kind::Globals, "(globals)", "(globals)");
			else lua_pop(L, 1);
		}
	}

	// What is in the value on the stack, whose path is `path`.
	void list_children(const std::string& path, Pager& pager)
	{
		if (const int type = engine_type(-1); type >= 0) {
			for (const char* name : field_names[type]) {
				if (!name || !pager.wants()) continue;
				std::optional<std::string> own;
				push_field(type, name, own);
				add(pager, DebugValue::Kind::Entry, name, path + "." + name, own);
			}
			return;
		}
		if (lua_type(L, -1) != LUA_TTABLE) return;
		struct Key {
			int rank; // Numbers, texts, then the rest in the table's order.
			double number;
			std::string text;
			std::size_t position;
		};
		std::vector<Key> keys;
		walk([&](std::size_t position) {
			Key key{2, 0, {}, position};
			if (lua_type(L, -2) == LUA_TNUMBER) key.rank = 0, key.number = lua_tonumber(L, -2);
			else if (lua_type(L, -2) == LUA_TSTRING) key.rank = 1, key.text = front(string_at(L, -2), longest_key);
			keys.push_back(std::move(key));
			return keys.size() > sorted_size;
		});
		if (keys.size() > sorted_size) {
			walk([&](std::size_t position) {
				if (pager.wants()) add_entry(pager, path, position);
				return pager.full;
			});
			return;
		}
		std::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) {
			if (a.rank != b.rank) return a.rank < b.rank;
			if (a.number != b.number) return a.number < b.number;
			if (const int order = a.text.compare(b.text)) return order < 0;
			return a.position < b.position;
		});
		std::vector<std::pair<std::size_t, std::size_t>> wanted; // The position in the table of each row of the page.
		for (const auto& key : keys)
			if (pager.wants()) wanted.emplace_back(key.position, wanted.size());
		std::sort(wanted.begin(), wanted.end());
		pager.page.values.resize(wanted.size());
		auto next = wanted.begin();
		walk([&](std::size_t position) {
			if (next == wanted.end()) return true;
			if (position == next->first) pager.page.values[next++->second] = entry(path, position);
			return false;
		});
	}

	// ---- Conditions ----

	bool holds(const DebugCondition& condition)
	{
		std::optional<std::string> own;
		if (!resolve(0, condition.path, own)) return false;
		// Of a name that is nothing here only "== nil" is true: "speed ~= 3" would stop each time for a `speed` this function does not use.
		if (unknown && condition.path.steps.size() == 1 && (condition.compare != DebugCondition::Compare::Equal || condition.type != DebugCondition::Type::Nil))
			return failed(written(condition.path.steps.front()) + what_it_is("nil", true));
		using Compare = DebugCondition::Compare;
		using Type = DebugCondition::Type;
		const int type = own ? LUA_TSTRING : lua_type(L, -1);
		const bool number = condition.type == Type::Integer || condition.type == Type::Number;
		if (type == LUA_TNUMBER && number) {
			if (condition.type == Type::Integer) lua_pushinteger(L, condition.integer);
			else lua_pushnumber(L, condition.number);
			switch (condition.compare) { // Of two numbers it calls nothing.
			case Compare::Equal: return lua_compare(L, -2, -1, LUA_OPEQ) != 0;
			case Compare::NotEqual: return lua_compare(L, -2, -1, LUA_OPEQ) == 0;
			case Compare::Less: return lua_compare(L, -2, -1, LUA_OPLT) != 0;
			case Compare::LessEqual: return lua_compare(L, -2, -1, LUA_OPLE) != 0;
			case Compare::Greater: return lua_compare(L, -1, -2, LUA_OPLT) != 0;
			case Compare::GreaterEqual: return lua_compare(L, -1, -2, LUA_OPLE) != 0;
			}
		}
		if (type == LUA_TSTRING && condition.type == Type::Text) {
			const int order = (own ? std::string_view(*own) : string_at(L, -1)).compare(condition.text);
			switch (condition.compare) {
			case Compare::Equal: return order == 0;
			case Compare::NotEqual: return order != 0;
			case Compare::Less: return order < 0;
			case Compare::LessEqual: return order <= 0;
			case Compare::Greater: return order > 0;
			case Compare::GreaterEqual: return order >= 0;
			}
		}
		const bool same = (type == LUA_TNIL && condition.type == Type::Nil)
			|| (type == LUA_TBOOLEAN && condition.type == Type::Boolean && (lua_toboolean(L, -1) != 0) == (condition.integer != 0));
		if (condition.compare == Compare::Equal) return same;
		if (condition.compare == Compare::NotEqual) return !same;
		DebugValue value;
		describe(value, own);
		std::string path;
		for (const auto& step : condition.path.steps) path += written(step);
		static constexpr const char* constants[] = {"nil", "a boolean", "a number", "a number", "a string"};
		return failed(path + what_it_is(value.type.c_str(), false) + ", which cannot be less or greater than " + constants[static_cast<std::size_t>(condition.type)]);
	}

private:
	enum : int { vec3, color, quat, entity, asset };
	static constexpr const char* type_names[] = {"Vec3", "Color", "Quat", "Entity", "Asset"};
	static constexpr const char* field_names[][4] = {{"x", "y", "z"}, {"r", "g", "b", "a"}, {"x", "y", "z", "w"}, {"id"}, {"name"}};

	bool failed(std::string why)
	{
		error = std::move(why);
		return false;
	}
	// A local a function around it has counts only if the function uses it: then nothing of it is kept here.
	std::string what_it_is(const char* type, bool root) const
	{
		return root && unknown ? " is no variable this function uses and no global" : " is " + with_article(type);
	}
	static std::string with_article(const char* type)
	{
		if (std::string_view(type) == "nil") return type;
		return (std::string_view("AEIOaeio").find(type[0]) != std::string_view::npos ? "an " : "a ") + std::string(type);
	}

	// ---- Tables ----

	// Every entry of the table on the stack, its key and value above it for `visit(position)`, until that answers true.
	template <class Visit>
	bool walk(const Visit& visit)
	{
		const int table = lua_gettop(L);
		std::size_t position = 0;
		for (lua_pushnil(L); lua_next(L, table); lua_pop(L, 1)) // Its keys come from the table, so it raises nothing.
			if (visit(++position)) {
				lua_settop(L, table);
				return true;
			}
		return false;
	}
	// The table's own entry for a step, or nil, on top of it. A text is compared with the keys: pushing it would make it.
	void push_own(const DebugPath::Step& step)
	{
		switch (step.kind) {
		case Kind::Integer: lua_rawgeti(L, -1, step.integer); return;
		case Kind::Number:
			lua_pushnumber(L, step.number);
			lua_rawget(L, -2);
			return;
		case Kind::Boolean:
			lua_pushboolean(L, step.integer != 0);
			lua_rawget(L, -2);
			return;
		case Kind::Position: push_first([&](std::size_t position) { return position == static_cast<std::size_t>(step.integer); }); return;
		default: push_first([&](std::size_t) { return lua_type(L, -2) == LUA_TSTRING && string_at(L, -2) == step.text; }); return;
		}
	}
	template <class Match>
	void push_first(const Match& match)
	{
		const int table = lua_gettop(L);
		std::size_t position = 0;
		for (lua_pushnil(L); lua_next(L, table); lua_pop(L, 1))
			if (match(++position)) {
				lua_replace(L, -2); // Over its key.
				return;
			}
		lua_pushnil(L);
	}

	// Puts what a script would read of the table on the stack in its place, as long as no function has to be called.
	bool find(const DebugPath::Step& step)
	{
		static const DebugPath::Step index{Kind::Text, "__index", 0, 0};
		for (int tables = 0; tables < 100; ++tables) {
			push_own(step);
			if (!lua_isnil(L, -1) || raw || step.kind == Kind::Position || !lua_getmetatable(L, -2)) {
				lua_replace(L, -2);
				return true;
			}
			lua_replace(L, -2); // The metatable, over the nil.
			push_own(index);
			lua_replace(L, -2);
			if (lua_isnil(L, -1)) {
				lua_replace(L, -2);
				return true;
			}
			if (lua_type(L, -1) != LUA_TTABLE) return false;
			lua_replace(L, -2);
		}
		return false;
	}

	std::pair<std::string, std::string> name_and_step(std::size_t position) // Of the key below the top.
	{
		DebugPath::Step step{Kind::Position, {}, static_cast<std::int64_t>(position), 0};
		switch (lua_type(L, -2)) {
		case LUA_TSTRING: {
			const std::string_view text = string_at(L, -2);
			if (text.size() > longest_key) return {"[" + in_quotes(front(text, longest_key)) + "...]", written(step)};
			step = {Kind::Text, std::string(text), 0, 0};
			return {is_name(text) ? step.text : written(step), written(step)};
		}
		case LUA_TBOOLEAN: step = {Kind::Boolean, {}, lua_toboolean(L, -2), 0}; break;
		case LUA_TNUMBER:
			if (lua_isinteger(L, -2)) step = {Kind::Integer, {}, lua_tointeger(L, -2), 0};
			else if (std::isfinite(lua_tonumber(L, -2))) step = {Kind::Number, {}, 0, lua_tonumber(L, -2)};
			else return {"[" + number_text(L, -2) + "]", written(step)};
			break;
		default: {
			DebugValue key;
			lua_pushvalue(L, -2);
			describe(key);
			lua_pop(L, 1);
			return {"[" + key.text + "]", written(step)};
		}
		}
		return {written(step), written(step)};
	}
	DebugValue entry(const std::string& path, std::size_t position)
	{
		DebugValue out;
		auto [name, step] = name_and_step(position);
		out.name = std::move(name);
		out.path = path + step;
		describe(out);
		return out;
	}
	void add_entry(Pager& pager, const std::string& path, std::size_t position) { pager.page.values.push_back(entry(path, position)); }
	// Takes the value off the stack.
	void add(Pager& pager, DebugValue::Kind kind, std::string name, std::string path, const std::optional<std::string>& own = std::nullopt)
	{
		DebugValue out;
		out.kind = kind;
		out.name = std::move(name);
		out.path = std::move(path);
		describe(out, own);
		pager.page.values.push_back(std::move(out));
		lua_pop(L, 1);
	}

	// ---- A function's variables ----

	// Each leaves the value on the stack, or nothing and false.
	bool push_local(const lua_Debug& at, std::string_view name)
	{
		int found = 0;
		for (int n = 1; const char* its = lua_getlocal(L, &at, n); ++n) {
			if (its == name) found = n;
			lua_pop(L, 1);
			if (is_temporary(its)) break;
		}
		return found && lua_getlocal(L, &at, found);
	}
	// Of the function on the stack, in its place.
	bool push_upvalue(std::string_view name)
	{
		if (!lua_iscfunction(L, -1))
			for (int n = 1; const char* its = lua_getupvalue(L, -1, n); ++n) {
				if (its == name) {
					lua_replace(L, -2);
					return true;
				}
				lua_pop(L, 1);
			}
		lua_pop(L, 1);
		return false;
	}
	// A function has its script's globals only if it uses one. Another's of the same script are asked then: the callbacks'.
	bool push_globals(lua_Debug at)
	{
		lua_getinfo(L, "Sf", &at);
		if (at.what[0] == 'C') {
			lua_pop(L, 1);
			return false;
		}
		if (push_upvalue("_ENV") || push_local(at, "_ENV")) {
			if (lua_type(L, -1) == LUA_TTABLE) return true;
			lua_pop(L, 1); // A script can have a variable of this name, too.
			return false;
		}
		const int top = lua_gettop(L);
		const std::string_view source(at.source, at.srclen);
		if (runtime_.push_self(place_.entity) && lua_getmetatable(L, -1)) {
			push_own({Kind::Text, "__index", 0, 0});
			if (lua_type(L, -1) == LUA_TTABLE) {
				const bool found = [&] {
					const int cls = lua_gettop(L);
					for (lua_pushnil(L); lua_next(L, cls); lua_pop(L, 1)) {
						if (lua_type(L, -1) != LUA_TFUNCTION || lua_iscfunction(L, -1)) continue;
						lua_Debug other{};
						lua_pushvalue(L, -1);
						lua_getinfo(L, ">S", &other);
						if (std::string_view(other.source, other.srclen) != source) continue;
						lua_pushvalue(L, -1);
						if (!push_upvalue("_ENV")) continue;
						if (lua_type(L, -1) == LUA_TTABLE) return true;
						lua_pop(L, 1);
					}
					return false;
				}();
				if (found) {
					lua_replace(L, top + 1);
					lua_settop(L, top + 1);
					return true;
				}
			}
		}
		lua_settop(L, top);
		return false;
	}
	bool push_root(lua_Debug& at, const DebugPath::Step& root)
	{
		const int n = static_cast<int>(std::clamp<std::int64_t>(root.integer, 0, 1 << 24));
		switch (root.kind) {
		case Kind::Local:
			found_in = DebugValue::Kind::Local;
			if (const char* name = lua_getlocal(L, &at, n); name && is_name(name)) return true; // Others may hold what is no value any more.
			break;
		case Kind::Vararg:
			found_in = DebugValue::Kind::Local;
			if (n > 0 && lua_getinfo(L, "S", &at) && at.what[0] != 'C' && lua_getlocal(L, &at, -n)) return true;
			break;
		case Kind::Upvalue:
			found_in = DebugValue::Kind::Upvalue;
			lua_getinfo(L, "f", &at);
			if (!lua_iscfunction(L, -1) && lua_getupvalue(L, -1, n)) {
				lua_replace(L, -2);
				return true;
			}
			break;
		case Kind::Globals:
			found_in = DebugValue::Kind::Globals;
			if (push_globals(at)) return true;
			return failed("no function of this script that is known here uses a global");
		default:
			lua_getinfo(L, "Sf", &at);
			if (at.what[0] == 'C') return failed("a function of Lua's or the engine's has no values to read");
			lua_pop(L, 1);
			found_in = DebugValue::Kind::Local;
			if (push_local(at, root.text)) return true;
			found_in = DebugValue::Kind::Upvalue;
			lua_getinfo(L, "f", &at);
			if (push_upvalue(root.text)) return true;
			found_in = DebugValue::Kind::Globals;
			if (!push_globals(at)) return failed(root.text + " is no variable of this function, and its script's globals cannot be found from here");
			if (!find({Kind::Text, root.text, 0, 0})) return failed(root.text + " is made by a function of the script's, and none is run here");
			unknown = lua_isnil(L, -1);
			return true;
		}
		return failed("there is no " + written(root) + " in this function");
	}

	// ---- The engine's values ----

	int engine_type(int index)
	{
		if (lua_type(L, index) != LUA_TUSERDATA || !lua_getmetatable(L, index)) return -1;
		const void* metatable = lua_topointer(L, -1);
		lua_pop(L, 1);
		find_types();
		const auto found = std::find(types_.metatables.begin(), types_.metatables.end(), metatable);
		return found == types_.metatables.end() ? -1 : static_cast<int>(found - types_.metatables.begin());
	}
	// sol2 keeps them in the registry by name, where no script reaches; what a metatable says of itself a script can write.
	void find_types()
	{
		if (types_.known) return;
		const std::string_view names[] = {sol::usertype_traits<Vector3>::metatable(), sol::usertype_traits<Color>::metatable(),
			sol::usertype_traits<Quaternion>::metatable(), sol::usertype_traits<EntityRef>::metatable(), sol::usertype_traits<AssetRef>::metatable()};
		lua_pushvalue(L, LUA_REGISTRYINDEX);
		walk([&](std::size_t) {
			if (lua_type(L, -2) == LUA_TSTRING && lua_type(L, -1) == LUA_TTABLE)
				if (const auto found = std::find(std::begin(names), std::end(names), string_at(L, -2)); found != std::end(names))
					types_.metatables[static_cast<std::size_t>(found - std::begin(names))] = lua_topointer(L, -1);
			return false;
		});
		lua_pop(L, 1);
		types_.known = true;
	}
	// Leaves the field on the stack; for an asset's name a nil, with the name in `own`.
	bool push_field(int type, std::string_view name, std::optional<std::string>& own)
	{
		const auto number = [&](std::string_view field, double value) {
			if (name != field) return false;
			lua_pushnumber(L, value);
			return true;
		};
		switch (type) {
		case vec3: {
			const Vector3& v = object_at<Vector3>(L, -1);
			return number("x", v.x) || number("y", v.y) || number("z", v.z);
		}
		case color: {
			const Color& c = object_at<Color>(L, -1);
			return number("r", c.r) || number("g", c.g) || number("b", c.b) || number("a", c.a);
		}
		case quat: {
			const Quaternion& q = object_at<Quaternion>(L, -1);
			return number("x", q.x) || number("y", q.y) || number("z", q.z) || number("w", q.w);
		}
		case entity:
			if (name != "id") return false;
			lua_pushinteger(L, static_cast<lua_Integer>(object_at<EntityRef>(L, -1).id));
			return true;
		case asset:
			if (name != "name") return false;
			own = object_at<AssetRef>(L, -1).name;
			lua_pushnil(L);
			return true;
		default: return false;
		}
	}
	std::string object_text(int type)
	{
		const auto list = [](const char* name, std::initializer_list<double> values) {
			std::string out = name;
			const char* before = "(";
			for (const double v : values) out += std::exchange(before, ", ") + format_number(v);
			return out + ")";
		};
		switch (type) {
		case vec3: {
			const Vector3& v = object_at<Vector3>(L, -1);
			return list("Vec3", {v.x, v.y, v.z});
		}
		case color: {
			const Color& c = object_at<Color>(L, -1);
			return list("Color", {c.r, c.g, c.b, c.a});
		}
		case quat: {
			const Quaternion& q = object_at<Quaternion>(L, -1);
			return list("Quat", {q.x, q.y, q.z, q.w});
		}
		case entity: {
			const EntityId id = object_at<EntityRef>(L, -1).id;
			return id ? "Entity(" + std::to_string(id) + ")" : "Entity(none)";
		}
		default: {
			const std::string& name = object_at<AssetRef>(L, -1).name;
			return name.empty() ? "Asset(none)" : "Asset(" + front(name, max_debug_text) + ")";
		}
		}
	}

	lua_State* L;
	const DebugPlace& place_;
	const ScriptRuntime& runtime_;
	EngineTypes& types_;
};

template <class Read>
bool look(const DebugPlace& place, const ScriptRuntime& runtime, EngineTypes& types, std::string& error, const Read& read)
{
	struct Call {
		const DebugPlace& place;
		const ScriptRuntime& runtime;
		EngineTypes& types;
		std::string& error;
		const Read& read;
	} call{place, runtime, types, error, read};
	const int done = engine_lua_look(place.state, room, [](lua_State* L, void* data) {
		Call& c = *static_cast<Call*>(data);
		Look look(L, c.place, c.runtime, c.types);
		c.read(look);
		c.error = std::move(look.error);
	}, &call);
	if (!done) error = "the script's values could not be read"; // No memory of the engine's, or no room on Lua's stack.
	return error.empty();
}

} // namespace

std::string script_name(const lua_Debug& at)
{
	const std::string_view source(at.source, at.srclen);
	if (!source.empty() && (source[0] == '@' || source[0] == '=')) return std::string(source.substr(1));
	return at.short_src;
}

std::string number_text(lua_State* L, int index)
{
	if (lua_isinteger(L, index)) return std::to_string(lua_tointeger(L, index));
	const double value = lua_tonumber(L, index);
	std::string text = format_number(value);
	if (std::isfinite(value) && text.find_first_not_of("-0123456789") == std::string::npos) text += ".0";
	return text;
}

Result<DebugStack> DebugReader::stack(std::size_t first, std::size_t count) const
{
	DebugStack out;
	std::string error;
	count = std::min(count, max_debug_page);
	const bool read = look(place_, runtime_, types_, error, [&](Look& l) {
		lua_Debug at{};
		std::size_t row = 0;
		for (bool some = l.first_frame(at); some; some = l.next_frame(at), ++row) {
			if (row < first) continue;
			if (row - first == count) {
				out.more = true;
				return;
			}
			out.frames.push_back(l.described(at));
		}
	});
	if (!read) return fail(ErrorCode::Internal, error);
	return out;
}

Result<DebugPage> DebugReader::children(int frame, std::string_view path, std::size_t first, std::size_t count) const
{
	std::optional<DebugPath> parsed;
	if (!path.empty()) {
		auto result = DebugPath::parse(path);
		if (!result) return result.error();
		parsed = std::move(result.value());
	}
	Pager pager{first, std::min(count, max_debug_page), {}};
	std::string error;
	const bool read = look(place_, runtime_, types_, error, [&](Look& l) {
		if (!parsed) {
			lua_Debug at{};
			if (l.frame(frame, at)) l.list_frame(at, pager);
			return;
		}
		std::optional<std::string> own;
		std::string front_of;
		for (const auto& step : parsed->steps) front_of += written(step);
		if (l.resolve(frame, *parsed, own) && !own) l.list_children(front_of, pager);
	});
	if (!read) return fail(ErrorCode::NotFound, error);
	return std::move(pager.page);
}

Result<DebugValue> DebugReader::value(int frame, std::string_view path) const
{
	const auto parsed = DebugPath::parse(path);
	if (!parsed) return parsed.error();
	DebugValue out;
	for (const auto& step : parsed.value().steps) out.path += written(step);
	out.name = out.path;
	std::string error;
	const bool read = look(place_, runtime_, types_, error, [&](Look& l) {
		std::optional<std::string> own;
		if (!l.resolve(frame, parsed.value(), own)) return;
		l.describe(out, own);
		if (parsed.value().steps.size() > 1) return;
		out.kind = l.found_in;
		out.unknown = l.unknown;
	});
	if (!read) return fail(ErrorCode::NotFound, error);
	return out;
}

std::optional<Value> DebugReader::field(EntityId entity, std::string_view name) const
{
	std::optional<Value> out;
	std::string error;
	const DebugPath path{{{Kind::Entity, {}, static_cast<std::int64_t>(entity), 0}, {Kind::Text, std::string(name), 0, 0}}};
	look(place_, runtime_, types_, error, [&](Look& l) {
		std::optional<std::string> own;
		l.raw = true;
		if (l.resolve(0, path, own)) out = l.plain(own);
	});
	return out;
}

bool DebugReader::holds(const DebugCondition& condition, std::string& problem) const
{
	bool out = false;
	return look(place_, runtime_, types_, problem, [&](Look& l) { out = l.holds(condition); }) && out;
}

} // namespace engine::scripting
