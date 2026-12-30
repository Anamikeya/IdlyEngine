#pragma once

// What scripts can reach, for the checker (Milestone 13, engine_script_check): the engine's API as docs/lua/engine.lua
// describes it, put into the library when it is built, and the names of Lua's own libraries. script_stub_tests compares
// all of it with the live bindings: the names, the arguments each function refuses, and what each gives back.

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace engine::scripting::check {

// Kinds of plain values, as bits: a type is any of several. A whole number is a Lua integer (3, not 3.0).
enum Basic : std::uint8_t {
	Boolean = 1,
	Integer = 2,
	Float = 4,
	Number = Integer | Float,
	Text = 8,
	Table = 16,
	Callable = 32,
};

// A literal text that names something of the project.
enum class NameKind : std::uint8_t { None, Action, Axis, Script, Asset, Scene, ObjectKey, ObjectAction, ObjectState, ObjectValue };

// A type as the stub file writes it: `number`, `Entity?`, `number|boolean|nil`, `Entity[]`.
struct StubType {
	bool any = false; // Also what is not told apart.
	bool nil = false;
	std::uint8_t basic = 0;     // Basic bits.
	std::vector<int> owners;    // Values of these types: ApiModel::owners.
	int element = -1;           // An array of this owner's values.
	NameKind names = NameKind::None;
};

struct Param {
	std::string name;
	StubType type;
	bool optional = false;
};

struct Signature {
	std::vector<Param> params; // Without a method's self.
	bool vararg = false;
};

struct ApiFunction {
	std::string name;                // "engine.game.win", "Vec3:length"
	int owner = -1;                  // Of a method: the type of its self.
	bool method = false;             // Called with `:`.
	bool checked = true;             // False for Lua's own functions: only what they return is known.
	Signature signature;
	std::vector<StubType> returns;
	int result_count = -1;           // How many values a call gives, where that is always the same.
	int line = 0;                    // In the stub file.
};

struct Member {
	enum class Kind : std::uint8_t { Value, Function, Table };
	Kind kind = Kind::Value;
	StubType type;          // Value
	bool read_only = false; // Value
	int index = -1;         // Function: ApiModel::functions. Table: ApiModel::owners.
};

struct TypeOperator {
	std::string name;   // LuaLS's: "add", "sub", "mul", "div", "unm"
	StubType operand;   // The other side; none for unm.
	StubType result;
};

// Anything with members.
struct Owner {
	enum class Kind : std::uint8_t {
		Table,   // engine, engine.game, log
		Library, // math, string...
		Type,    // Vec3: a global that makes values
		Shape,   // RaycastHit: a table a function gives
		Script,  // EngineScript: what a script returns; no global
	};
	Kind kind = Kind::Table;
	std::string name;
	std::map<std::string, Member, std::less<>> members;
	std::vector<Signature> constructors; // Type
	std::vector<TypeOperator> operators;     // Type
};

class ApiModel {
public:
	// Reads a stub file. What it cannot follow is in problems.
	explicit ApiModel(std::string_view stub);

	std::vector<Owner> owners;
	std::vector<ApiFunction> functions;
	std::map<std::string, Member, std::less<>> globals; // Lua's own too.
	std::vector<std::string> callbacks;                 // EngineScript's functions, in the file's order.
	int script = -1;                                    // EngineScript.
	int text = -1;                                      // `string`, whose functions are the methods of a text.
	std::vector<std::string> problems;

	[[nodiscard]] int find_owner(std::string_view name) const;
	[[nodiscard]] const Member* member(int owner, std::string_view name) const;
	[[nodiscard]] const Member* global(std::string_view name) const;
};

// docs/lua/engine.lua as it was when this was built.
[[nodiscard]] std::string_view engine_stub();
[[nodiscard]] const ApiModel& engine_api();

} // namespace engine::scripting::check
