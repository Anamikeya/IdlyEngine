#pragma once

// What the script debugger reads of a stopped script (Milestone 13, part 3; docs/MILESTONE_13_PLAN.md, 2.3): its stack, its
// values by their path, conditions on them, and the lines of a text a breakpoint can be at. ScriptDebugger answers with
// these; no Lua in sight.
//
// Reading makes nothing in the script's state and runs none of its code, metamethods included, so the run goes on as it would
// have. Values are named by a path from a function of the stack, never held.

#include <engine/scripting/script_types.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::scripting {

// A value by its path, as text:
//   self   self.target.x   list[3]   names["two words"]   flags[true]
// It starts with a name the function sees: a local, a variable of a function around it that it uses, or a global. (Lua keeps
// no other: one it does not use is looked for among the globals, and is nil, DebugValue::unknown, when none has its name.) What a script can write is
// read as the script would, following an __index that is a table; one that is a function is not called, which is an error.
// Pages of values (DebugValue::path) also use, for what no script can name:
//   (globals)       the script's own globals            (local 2)   the function's second local, hidden by a later one
//   (upvalue 1)     its first variable from outside     (vararg 1)  the first value of its '...'
//   list[#4]        the fourth entry in the table's own order, for keys such as tables; true until the script goes on
//   (entity 12)     the `self` of an entity's script, whatever runs
struct DebugPath {
	struct Step {
		enum class Kind : std::uint8_t { Local, Upvalue, Vararg, Globals, Entity, Name, Text, Integer, Number, Boolean, Position };
		Kind kind = Kind::Text;
		std::string text;         // Name (the first step), Text
		std::int64_t integer = 0; // Local, Upvalue, Vararg, Entity, Integer, Position, Boolean
		double number = 0;        // Number
		friend bool operator==(const Step&, const Step&) = default;
	};
	std::vector<Step> steps; // At least one.
	[[nodiscard]] static Result<DebugPath> parse(std::string_view text);
	friend bool operator==(const DebugPath&, const DebugPath&) = default;
};

// A function that runs, from the one that stopped outwards.
struct DebugFrame {
	std::string script;   // Empty for one of Lua's or the engine's own, such as sort, which has no values to read.
	int line = 0;         // The line it is at; 0 for those.
	std::string function; // Its name where it was called, or the callback's; "top level" of a module; empty when it has none.
	int begins = 0;       // The line the function is written at; 0 for a top level and for Lua's own.
	bool tail = false;    // It runs in the place of the one that called it ("return f()"), which is not listed.
	friend bool operator==(const DebugFrame&, const DebugFrame&) = default;
};
struct DebugStack {
	std::vector<DebugFrame> frames;
	bool more = false; // There are functions after these.
};

struct DebugValue {
	enum class Kind : std::uint8_t { Local, Upvalue, Globals, Entry };
	Kind kind = Kind::Entry; // Of value(), for a path of one name: where that was found, Globals for any global.
	std::string name; // As a script writes it: hp, [3], ["two words"], [table].
	std::string path; // To ask for it, or for what is in it.
	std::string type; // Lua's name, or Vec3, Color, Quat, Entity, Asset; "userdata" for any other object.
	std::string text; // 3, 3.0, Vec3(1, 2, 3); a string as it is, without quotes; "table"; "function /Game/Scripts/Gate:12".
	bool cut = false; // A string longer than max_debug_text bytes, of which these are the first.
	bool opens = false; // Has something in it, to ask for with its path.
	// Of value(), for a path of one name: a nil that is no variable this function uses and no global that is set. A misspelt name
	// is one, and so is a script's local this function does not use, whatever that holds.
	bool unknown = false;
	friend bool operator==(const DebugValue&, const DebugValue&) = default;
};
inline constexpr std::size_t max_debug_text = 4096;
struct DebugPage {
	std::vector<DebugValue> values;
	bool more = false; // There are values after these.
};
inline constexpr std::size_t max_debug_page = 1000; // The most of one answer, of a stack too.

// A breakpoint's: a path and a constant, "self.hp < 10". == and ~= compare any value, the four others two numbers or two texts.
// The constant is a number, a "text", true, false or nil. Nothing else: no arithmetic, no "and", no calls.
// A name that is no variable of the function and no global (DebugValue::unknown) is only ever "== nil"; anything else cannot be compared.
// A field with a text for its key is found by going through its table (making the key could take memory), so on a table of
// thousands of entries a condition costs that much each time its line is reached.
struct DebugCondition {
	enum class Compare : std::uint8_t { Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual };
	enum class Type : std::uint8_t { Nil, Boolean, Integer, Number, Text };
	DebugPath path;
	Compare compare = Compare::Equal;
	Type type = Type::Nil;
	std::int64_t integer = 0; // And a Boolean's.
	double number = 0;
	std::string text;
	[[nodiscard]] static Result<DebugCondition> parse(std::string_view text);
	friend bool operator==(const DebugCondition&, const DebugCondition&) = default;
};

// How often a line with a breakpoint was reached since it was set, for those who wonder why it does not stop.
struct BreakpointUse {
	int line = 0;
	std::uint64_t reached = 0, stopped = 0;
	// How often a condition could not be compared, which does not stop, and why the last time: "self.target is nil: nothing is in it".
	// Both stay until the script's breakpoints are set again, as other entities may do better at the same line.
	// (A condition that held where no script can be stopped, inside a C++ catch block, leaves a reason too, and is not counted.)
	std::uint64_t failed = 0;
	std::string problem;
	friend bool operator==(const BreakpointUse&, const BreakpointUse&) = default;
};

// The lines of a script's text a breakpoint can stop at. The text is compiled in a Lua state of its own and not run, so it says
// where code is, not who runs it: a function that runs only in a coroutine, or only while its script loads, has possible
// lines too, and no stop ever comes there (script_debug_hook.h).
class ScriptLines {
public:
	// Fails with Lua's message for a text that is no Lua, or is larger than a script may be.
	[[nodiscard]] static Result<ScriptLines> of(const ScriptSource& source);

	enum class Spot : std::uint8_t {
		Here,     // The line has code.
		Moved,    // It has none: the next line that has some.
		TopLevel, // It has code only of the script's top level, which is not stopped in (see script_debug_hook.h).
		Nowhere,  // No line from here on can be stopped at.
	};
	struct Place {
		int line = 0; // 0 for TopLevel and Nowhere.
		Spot spot = Spot::Nowhere;
		// The line is only of a function written as the script's on_stop, "function S:on_stop()" or "on_stop = function": when
		// the engine calls that, it is not stopped in. A stop comes only if the script calls it itself, from a tick.
		bool on_stop = false;
		friend bool operator==(const Place&, const Place&) = default;
	};
	// Where a breakpoint asked for at `line` goes. `module`: the text is one that a callback requires, whose top level can be
	// stopped in the one time it runs.
	[[nodiscard]] Place place(int line, bool module) const;

	[[nodiscard]] const std::vector<int>& in_functions() const noexcept { return in_functions_; }
	[[nodiscard]] const std::vector<int>& in_top_level() const noexcept { return in_top_level_; }

private:
	std::vector<int> in_functions_, in_top_level_; // Ascending. A line can be in both.
	std::vector<int> in_on_stop_; // Those of in_functions_ that only on_stop has.
};

} // namespace engine::scripting
