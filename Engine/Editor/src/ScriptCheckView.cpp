#include <engine/editor/ScriptCheckView.hpp>
#include <algorithm>
#include <map>

namespace engine::editor {
using scripting::check::Severity;

std::vector<ScriptMark> script_marks(int problem_line, const std::string &problem, std::span<const scripting::ScriptError> played,
                                     std::span<const scripting::check::Finding> findings) {
    std::map<int, ScriptMark> by_line;
    const auto add = [&](int line, bool error, const std::string &text) {
        if (line <= 0) return;
        auto &mark = by_line[line];
        mark.line = line;
        mark.error |= error;
        mark.text += (mark.text.empty() ? "" : "\n") + text;
    };
    add(problem_line, true, problem);
    for (const auto &error : played) add(error.line, true, error.message + (error.callback.empty() ? std::string() : "  (in " + error.callback + ", while playing)"));
    for (const auto &finding : findings) add(finding.line, false, (finding.severity == Severity::Hint ? "Hint: " : "Warning: ") + finding.message + "  (" + finding.code + ")");
    std::vector<ScriptMark> marks;
    for (auto &[line, mark] : by_line) marks.push_back(std::move(mark));
    return marks;
}

std::string script_findings_line(const scripting::check::Checked &checked) {
    if (!checked.not_analysed.empty()) return "Script checker: " + checked.not_analysed;
    const auto hints = std::ranges::count(checked.findings, Severity::Hint, &scripting::check::Finding::severity);
    const auto warnings = std::ptrdiff_t(checked.findings.size()) - hints;
    const auto count = [](std::ptrdiff_t n, const char *what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); };
    if (!warnings && !hints) return {};
    return (warnings ? count(warnings, "warning") : std::string()) + (warnings && hints ? ", " : "") + (hints ? count(hints, "hint") : std::string());
}

std::string script_finding_row(const scripting::check::Finding &finding) {
    return std::to_string(finding.line) + ":" + std::to_string(finding.column) + "  " + finding.message;
}

std::size_t character_of(std::string_view line_text, int column) {
    const auto bytes = std::min(line_text.size(), std::size_t(std::max(column, 1) - 1));
    return std::size_t(std::ranges::count_if(line_text.substr(0, bytes), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}
} // namespace engine::editor
