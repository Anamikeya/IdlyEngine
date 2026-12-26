#pragma once
#include <engine/scripting/script_check.h>
#include <engine/scripting/script_types.h>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace engine::editor {
// What the Script Editor shows of a script's errors and of the checker's findings, without a window (Milestone 13, slice 2c).
// The panel only draws it.

// A line's marker. The text widget has one a line, so what there is about a line is put together, and an error's red wins over
// a finding's amber.
struct ScriptMark {
    int line = 0; // From 1.
    bool error = false;
    std::string text; // One line for each thing said, errors first.
    friend bool operator==(const ScriptMark &, const ScriptMark &) = default;
};
// `problem` is what Lua says against the text (at line 0 it has no place, so no marker); `played` what went wrong in Play.
// By line, ascending.
std::vector<ScriptMark> script_marks(int problem_line, const std::string &problem, std::span<const scripting::ScriptError> played,
                                     std::span<const scripting::check::Finding> findings);
// The line above the list: "2 warnings, 1 hint", or why the text was not analysed; empty when there is nothing to say.
std::string script_findings_line(const scripting::check::Checked &checked);
// A row of the list: "12:9  engine has no 'gmae'; did you mean 'game'?"
std::string script_finding_row(const scripting::check::Finding &finding);
// A finding's column counts bytes; the text widget's cursor counts characters. From 0, and never past the line's end.
std::size_t character_of(std::string_view line_text, int column);
} // namespace engine::editor
