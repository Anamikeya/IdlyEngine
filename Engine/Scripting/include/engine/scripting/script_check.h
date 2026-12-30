#pragma once

// Finds mistakes in a script without running it (Milestone 13, slice 2b, engine_script_check): misspelled names, wrong
// arguments and the like, from the script's text and the engine's API (api_model.h). docs/SCRIPTING.md, "What the checker
// finds", tells it for people who write scripts.
//
// The rule it is built on: a value whose type is not certain is unknown, and unknown never gives a finding. So no
// findings does not mean no mistakes. A finding is advice and blocks nothing.
//
// No Lua state, no file access and no clock: the same text always gives the same findings.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::scripting::check {

class ApiModel;

enum class Severity : std::uint8_t { Warning, Hint };

struct Finding {
	int line = 1;   // Both count from 1; a column is a byte of the line.
	int column = 1;
	std::string code; // One of finding_codes: what `---@diagnostic disable-next-line: <code>` names.
	Severity severity = Severity::Warning;
	std::string message;    // One line of printable ASCII.
	std::string suggestion; // What to write there instead, where one is likely; else empty.
	friend bool operator==(const Finding&, const Finding&) = default;
};
// "Scripts/Gate.lua:12:9: engine has no 'gmae'; did you mean 'game'? (undefined-field)", for logs.
[[nodiscard]] std::string located(std::string_view script, const Finding& finding);

// undefined-*, assign-type-mismatch and *-parameter, param-type-mismatch are the codes of LuaLS for the same mistakes, so
// that one comment silences both.
inline constexpr const char* finding_codes[] = {
	"undefined-global",     // A global that nothing sets, or that the sandbox has not.
	"undefined-field",      // A name that an engine table, a type or a value of a known type does not have.
	"read-only-field",      // An assignment to a field that cannot be set.
	"assign-type-mismatch", // A field set to a value of the wrong type.
	"missing-parameter",    //
	"redundant-parameter",  //
	"param-type-mismatch",  // Also a fraction where a whole number is needed.
	"method-call",          // `.` written for `:`, or the reverse.
	"near-callback",        // A function whose name is nearly one the engine calls.
	"unknown-name",         // A script, asset, scene, input action or axis, or a name of an interactive object, that the project does not have.
	"unset-field",          // A hint: a field of self that is read and never set.
};

// Names of one kind that a project has. Without `has` they are not known, and nothing is said about them.
struct NameList {
	std::function<bool(std::string_view)> has; // As the engine would find it.
	std::function<std::vector<std::string>()> names; // To suggest from: asked for only when a name is not there.
};

struct ProjectNames {
	NameList scripts; // require
	NameList assets;  // Asset
	NameList scenes;  // engine.game.load_scene
	NameList actions; // engine.input.held, down and pressed: the fixed ones too
	NameList axes;    // engine.input.axis: the fixed ones too
	// Of interactive objects (Milestone 14): which object a call is about is not known, so each is any name a file or a scene has.
	NameList object_keys;    // engine.interact.find
	NameList object_actions; // engine.interact.use and can
	NameList object_states;  // Entity:object_state and set_object_state
	NameList object_values;  // The values of those states
};

struct Checked {
	std::vector<Finding> findings; // In the order of the text.
	std::string not_analysed;      // Why nothing was looked at ("not analysed: ..."), which is no mistake; else empty.
};

// Meant for text Lua's compiler accepted: what it refuses is not analysed.
[[nodiscard]] Checked check_script(std::string_view source, const ProjectNames& project = {});
[[nodiscard]] Checked check_script(std::string_view source, const ProjectNames& project, const ApiModel& api);

} // namespace engine::scripting::check
