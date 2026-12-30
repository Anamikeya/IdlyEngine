#include "EditorUI.hpp"
#include <engine/assets/importers.h>
#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <string>
#include <system_error>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// The Script Editor (Milestone 6, D9): one script at a time, in Lua colors, checked as it is typed, saved with Ctrl+S.
// In Play, saving reloads the running scripts at once (D8). What is typed stays here until it is saved: the file, and
// what Details and Play read, change only then. Animation graphs (.animgraph, Milestone 11) open here too: checked as they
// would be read, with the error on its line; saving one that does not read is refused, and the animators using a saved
// graph start it again from the next frame, in Play too.
namespace engine::editor {
namespace {
std::filesystem::file_time_type written_at(const std::filesystem::path &file) {
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(file, ec);
    return ec ? std::filesystem::file_time_type{} : time;
}
// "/Game/Scripts/Gate:4: unexpected symbol" -> 4, when the message names the script.
int line_in(const std::string &message, const std::string &script) {
    const auto at = message.find(script + ":");
    if (at == std::string::npos) return 0;
    std::size_t digit = at + script.size() + 1;
    int line = 0;
    while (digit < message.size() && std::isdigit(static_cast<unsigned char>(message[digit]))) line = line * 10 + (message[digit++] - '0');
    return line;
}
// "Invalid animation graph: line 7: ..." -> 7.
int graph_line(const std::string &message) {
    const auto at = message.find("line ");
    if (at == std::string::npos) return 0;
    std::size_t digit = at + 5;
    int line = 0;
    while (digit < message.size() && digit < at + 14 && std::isdigit(static_cast<unsigned char>(message[digit]))) line = line * 10 + (message[digit++] - '0');
    return digit < message.size() && message[digit] == ':' ? line : 0;
}
const TextEditor::Language *object_language() {
    static const TextEditor::Language language = [] {
        TextEditor::Language l = *TextEditor::Language::Lua();
        l.name = "Object file";
        l.singleLineComment = "#";
        l.commentLevelStart = nullptr;
        l.commentLevelEnd = nullptr;
        l.hasSingleQuotedStrings = false;
        l.stringLevelStart = nullptr;
        l.stringLevelEnd = nullptr;
        l.stringEscape = 0;
        l.keywords = {"ENGINE_OBJECT", "based_on", "name", "character", "state", "part", "pose", "show", "point", "place", "carry", "size", "tag", "page", "action", "kind", "when", "from",
                      "uses", "first", "stand", "exit", "hold", "posture", "reach", "enter", "loop", "leave", "hand", "set", "after", "take", "put", "read", "say", "at", "rot", "yaw", "on",
                      "time", "upper_body", "arm", "leg", "mirror"};
        l.identifiers.clear();
        return l;
    }();
    return &language;
}
// The graph format's words in the keyword color, '#' comments and quoted clip names as in Lua.
const TextEditor::Language *graph_language() {
    static const TextEditor::Language language = [] {
        TextEditor::Language l = *TextEditor::Language::Lua();
        l.name = "Animation graph";
        l.singleLineComment = "#";
        l.commentLevelStart = nullptr;
        l.commentLevelEnd = nullptr;
        l.hasSingleQuotedStrings = false;
        l.stringLevelStart = nullptr;
        l.stringLevelEnd = nullptr;
        l.stringEscape = 0;
        l.keywords = {"ENGINE_ANIMGRAPH", "param", "blend", "start", "state", "point", "transition", "when", "and", "any", "clip", "blend1d", "loop",
                      "sync", "speed", "exit", "exit_ratio", "from", "float", "bool", "trigger"};
        l.identifiers.clear();
        return l;
    }();
    return &language;
}
// Where the script defines a function: "function Gate:tick(" or "function Gate.tick(", 1-based; 0 when not found.
int definition_line(const TextEditor &text, const std::string &function) {
    for (std::size_t line = 0; line < text.GetLineCount(); ++line) {
        const auto source = text.GetLineText(line);
        const auto at = source.find("function");
        if (at == std::string::npos) continue;
        for (const char separator : {':', '.'})
            if (source.find(std::string(1, separator) + function + "(", at) != std::string::npos) return int(line) + 1;
    }
    return 0;
}
// Runs a command line without a console window and without waiting for it.
bool launch(const std::string &command) {
    std::string line = "cmd.exe /c " + command;
    const int length = MultiByteToWideChar(CP_UTF8, 0, line.c_str(), -1, nullptr, 0);
    if (length <= 0) return false;
    std::wstring wide(std::size_t(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, line.c_str(), -1, wide.data(), length);
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, wide.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &startup, &process)) return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}
} // namespace

std::string EditorUI::script_label(assets::AssetId id) const {
    const auto catalogue = session.assets();
    const auto meta = std::ranges::find(catalogue, id, &assets::AssetMetadata::id);
    if (meta != catalogue.end() && (meta->type == assets::AssetType::AnimGraph || meta->type == assets::AssetType::Object)) return meta->path;
    return session.package_name_of(id);
}

bool EditorUI::script_unsaved() const { return script_edit.text && script_edit.text->GetUndoIndex() != script_edit.saved_undo; }

bool EditorUI::load_script_text(assets::AssetId id) {
    const auto text = session.script_text(id);
    if (!text) { log_error("The script cannot be opened: " + text.error().message); return false; }
    auto &e = script_edit;
    e = ScriptEdit{};
    e.id = id;
    const auto catalogue = session.assets();
    e.graph = std::ranges::any_of(catalogue, [&](const assets::AssetMetadata &m) { return m.id == id && (m.type == assets::AssetType::AnimGraph || m.type == assets::AssetType::Object); });
    e.object = std::ranges::any_of(catalogue, [&](const assets::AssetMetadata &m) { return m.id == id && m.type == assets::AssetType::Object; });
    e.text = std::make_unique<TextEditor>();
    e.text->SetLanguage(e.object ? object_language() : e.graph ? graph_language() : TextEditor::Language::Lua());
    e.text->SetTabSize(4);
    // The widget skips a closing bracket it added only when it is typed at once: typing "f(x)" would give "f(x))".
    e.text->SetCompletePairedGlyphs(false);
    if (!e.graph) e.text->SetLineDecorator(3, [this](TextEditor::Decorator &row) { draw_column(row); }); // Breakpoints (Milestone 13).
    e.text->SetText(text.value());
    e.saved_undo = e.seen_undo = e.text->GetUndoIndex();
    e.file_time = written_at(session.script_file(id));
    return true;
}

void EditorUI::open_script(assets::AssetId id, int line) {
    if (id != script_edit.id && script_unsaved()) {
        notify(Severity::Warning, script_label(script_edit.id) + " has unsaved changes: save it, or revert it, before opening another script");
        show_script = focus_script = true;
        return;
    }
    if ((id != script_edit.id || !script_edit.text) && !load_script_text(id)) return;
    script_edit.go_to = line;
    show_script = focus_script = true;
}

void EditorUI::save_open_script() {
    auto &e = script_edit;
    if (!e.text) return;
    const auto script_name = script_label(e.id);
    const char *done = e.object ? (playing() ? "Object file saved: the game uses it from its next tick" : "Object file saved") : e.graph ? (playing() ? "Animation graph saved: the animators using it start it again" : "Animation graph saved")
                               : (stopped() ? "Script saved: the running scripts use it once the stopped tick has ended" : playing() ? "Script saved: the running scripts use it now" : "Script saved");
    if (!report(session.save_script(e.id, e.text->GetText()), done)) return;
    e.saved_undo = e.text->GetUndoIndex();
    e.file_time = written_at(session.script_file(e.id));
    e.changed_on_disk = false;
    // Errors Play reported were about the old text.
    script_problems.erase(script_name);
    e.markers_stale = true;
    script_debug.follow(session); // Your breakpoints go with their lines; in Play they did as the run took the text.
    e.lines_at = 0;
}

void EditorUI::open_script_externally() {
    const auto &e = script_edit;
    const auto file = session.script_file(e.id);
    if (file.empty()) { log_error("No script is open in the Script Editor"); return; }
    const int line = e.text ? int(e.text->GetMainCursorPosition().line) + 1 : 1;
    const auto command = EditorSession::external_command(settings.text_of("script.external_editor"), file, line);
    if (launch(command)) log("Opened in the external editor: " + command);
    else log_error("The external editor could not be started: " + command);
}

void EditorUI::script_findings_list() {
    auto &e = script_edit;
    if (e.findings_line.empty()) return;
    const ImVec4 amber{0.95f, 0.75f, 0.3f, 1};
    if (e.finding_rows.empty()) { ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)); ImGui::TextWrapped("%s", e.findings_line.c_str()); ImGui::PopStyleColor(); return; }
    ImGui::TextColored(amber, "%s", e.findings_line.c_str());
    ImGui::SetItemTooltip("From the script checker, which reads the text without running it. Advice: saving, Play and packaging work all the same.\n"
                          "Click a row to go there. A comment on the line above silences one: ---@diagnostic disable-next-line: <code>");
    mark("Script.Findings");
    // A few rows at a time, close together, and in a low panel fewer: the text keeps the most room.
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {ImGui::GetStyle().ItemSpacing.x, px(1)});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {ImGui::GetStyle().WindowPadding.x, px(3)});
    const float row_height = ImGui::GetTextLineHeightWithSpacing(), padding = ImGui::GetStyle().WindowPadding.y * 2;
    const float room = std::max(2.0f, std::floor((ImGui::GetContentRegionAvail().y * 0.4f - padding) / row_height));
    const float shown = std::min({float(e.finding_rows.size()), 5.0f, room});
    if (ImGui::BeginChild("##script-findings", {0, shown * row_height + padding}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
        ImGuiListClipper clipper;
        clipper.Begin(int(e.finding_rows.size()));
        while (clipper.Step())
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto &finding = e.checked.findings[std::size_t(i)];
                const auto &row = e.finding_rows[std::size_t(i)];
                ImGui::PushID(i);
                // The label is drawn by itself: as the Selectable's own it would end at a "##" in it.
                const auto at = ImGui::GetCursorScreenPos();
                if (ImGui::Selectable("##finding", false, ImGuiSelectableFlags_None, {std::max(ImGui::CalcTextSize(row.c_str()).x, ImGui::GetContentRegionAvail().x), 0})) {
                    e.go_to = finding.line;
                    e.go_to_column = finding.column;
                }
                ImGui::SetItemTooltip("%s", finding.code.c_str());
                ImGui::GetWindowDrawList()->AddText(at, ImGui::GetColorU32(finding.severity == scripting::check::Severity::Hint ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled) : amber), row.c_str());
                if (ui_map.enabled()) mark("Script.Finding." + std::to_string(i));
                ImGui::PopID();
            }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
}

void EditorUI::script_editor() {
    if (!show_script) return;
    // A saved layout from before this panel has no place for it: beside the Asset Browser, where code has room.
    if (const auto *browser = ImGui::FindWindowByName("Asset Browser"); browser && browser->DockId) ImGui::SetNextWindowDockID(browser->DockId, ImGuiCond_FirstUseEver);
    if (std::exchange(focus_script, false)) ImGui::SetNextWindowFocus();
    auto &e = script_edit;
    e.focused = false;
    const bool open = begin_panel("Script Editor", "Script Editor", context::script_editor, &show_script);
    const auto catalogue = session.assets();
    const auto meta = std::ranges::find_if(catalogue, [&](const assets::AssetMetadata &m) {
        return m.id == e.id && (m.type == assets::AssetType::Script || m.type == assets::AssetType::AnimGraph || m.type == assets::AssetType::Object);
    });
    if (!open || meta == catalogue.end() || !e.text) {
        if (open) ImGui::TextWrapped("Open a script, an animation graph or an object file to edit it: double-click one in the Asset Browser, or press Edit Script in Details. New script there makes one.");
        ImGui::End();
        return;
    }
    const std::string script_name = script_label(e.id);
    // ---- Another editor changed the file ----
    if (const auto now = written_at(session.script_file(e.id)); now != e.file_time) {
        e.file_time = now;
        if (!script_unsaved()) {
            const int line = int(e.text->GetMainCursorPosition().line) + 1;
            if (load_script_text(e.id)) {
                script_edit.go_to = line;
                log("Reloaded " + script_name + ": its file changed");
            }
            ImGui::End();
            return;
        }
        e.changed_on_disk = true;
    }
    // ---- The tools. They wrap, as the dock can be narrow and "(unsaved)" makes the row longer ----
    const bool unsaved = script_unsaved();
    const float right_edge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const auto flow = [&](const char *label, bool compact = false) {
        ImGui::SameLine();
        const float padding = compact ? ImGui::GetStyle().FramePadding.x : ImGui::GetStyle().FramePadding.x * 2;
        if (ImGui::GetCursorScreenPos().x + ImGui::CalcTextSize(label).x + padding > right_edge) ImGui::NewLine();
    };
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(script_name.c_str());
    if (unsaved) { flow("(unsaved)"); ImGui::TextColored({0.95f, 0.75f, 0.3f, 1}, "(unsaved)"); }
    flow("Save");
    command_button("Script.Save", "Save");
    mark("Script.Save");
    flow("Revert");
    ImGui::BeginDisabled(!unsaved);
    if (tip_button("Revert", "Go back to the text as last saved")) {
        const int line = int(e.text->GetMainCursorPosition().line) + 1;
        if (load_script_text(e.id)) script_edit.go_to = line;
    }
    ImGui::EndDisabled();
    mark("Script.Revert");
    flow("Find");
    if (tip_button("Find", "Find and replace in the script (Ctrl+F in the text)")) e.text->OpenFindReplaceWindow();
    mark("Script.Find");
    flow("Open in External Editor");
    command_button("Script.OpenExternal", "Open in External Editor");
    mark("Script.OpenExternal");
    flow("...", true);
    if (ImGui::SmallButton("...")) ImGui::OpenPopup("##script-settings");
    ImGui::SetItemTooltip("Which external editor to use");
    mark("Script.Settings");
    if (ImGui::BeginPopup("##script-settings")) {
        static std::array<char, 512> pattern{};
        if (ImGui::IsWindowAppearing()) {
            const auto saved = settings.text_of("script.external_editor");
            std::snprintf(pattern.data(), pattern.size(), "%s", saved.empty() ? std::string(EditorSession::default_external_editor).c_str() : saved.c_str());
        }
        ImGui::TextUnformatted("External editor command: {file} and {line} are filled in.");
        ImGui::SetNextItemWidth(px(360));
        if (ImGui::InputText("##pattern", pattern.data(), pattern.size(), ImGuiInputTextFlags_EnterReturnsTrue)) {
            settings.set_text("script.external_editor", pattern.data());
            save_settings();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (e.changed_on_disk) {
        ImGui::TextColored({0.95f, 0.75f, 0.3f, 1}, "The file changed on disk while this was unsaved.");
        ImGui::SameLine();
        if (ImGui::SmallButton("Use the file")) { if (load_script_text(e.id)) log("Reloaded " + script_name + " from its file"); ImGui::End(); return; }
        ImGui::SameLine();
        if (ImGui::SmallButton("Keep mine")) e.changed_on_disk = false;
        mark("Script.DiskChanged");
    }
    // ---- What it declares, read from what is typed a moment after typing stops ----
    const auto undo = e.text->GetUndoIndex();
    if (undo != e.seen_undo) { e.seen_undo = undo; e.edited_at = ImGui::GetTime(); }
    // Again, once a second, when the project has changed under the same text: a new action, a renamed asset, a scene made.
    bool project_changed = false;
    if (!e.graph && undo == e.checked_undo && ImGui::GetTime() >= e.look_again_at) {
        e.look_again_at = ImGui::GetTime() + 1;
        project_changed = session.script_findings_stale(e.asked);
    }
    if (project_changed || (undo != e.checked_undo && ImGui::GetTime() - e.edited_at > 0.4)) {
        e.checked_undo = undo;
        if (e.object) {
            const auto checked = session.check_object(e.id, e.text->GetText());
            if (checked) { e.object_check = checked.value(); e.problem.clear(); e.problem_line = 0; }
            else { e.problem = checked.error().message; e.problem_line = graph_line(e.problem); }
        } else if (e.graph) {
            const auto checked = session.check_graph(e.text->GetText());
            if (checked) { e.graph_check = checked.value(); e.problem.clear(); e.problem_line = 0; }
            else { e.problem = checked.error().message; e.problem_line = graph_line(e.problem); }
        } else {
            const auto checked = session.check_script(e.id, e.text->GetText());
            if (checked) { e.declares = checked.value(); e.problem.clear(); e.problem_line = 0; }
            else { e.problem = checked.error().message; e.problem_line = line_in(e.problem, script_name); }
            e.checked = session.script_findings(e.text->GetText(), &e.asked);
            // Where Lua itself refuses the text, its error above says why.
            e.findings_line = !checked && e.checked.findings.empty() ? std::string() : script_findings_line(e.checked);
            e.finding_rows.clear();
            for (const auto &finding : e.checked.findings) e.finding_rows.push_back(script_finding_row(finding));
        }
        e.markers_stale = true;
    }
    if (e.object && e.object_check) {
        const auto &o = *e.object_check;
        ImGui::TextDisabled("%s: %zu states, %zu points, %zu places, %zu actions. The Interactions panel shows them on the selected object.", o.name.c_str(), o.states.size(), o.points.size(), o.places.size(), o.actions.size());
        mark("Script.Object");
    }
    if (e.graph && e.graph_check) {
        const auto &g = e.graph_check->graph;
        ImGui::TextDisabled("States:");
        for (const auto &state : g.states) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s%s", state.name.c_str(), state.name == g.start ? " (start)" : "");
        }
        ImGui::TextDisabled("Parameters:");
        if (g.params.empty()) { ImGui::SameLine(); ImGui::TextDisabled("none"); }
        for (const auto &p : g.params) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s (%s)", p.name.c_str(), assets::to_string(p.type));
        }
        ImGui::TextDisabled("%zu transitions, %zu clips named. The Animation panel shows it running.", g.transitions.size(), e.graph_check->clips.size());
        mark("Script.Graph");
    }
    if (!e.graph && e.declares) {
        // One line that wraps, for a low dock: the functions, which are links, then the properties, the rest of many in a tip.
        ImGui::TextDisabled("Functions:");
        if (e.declares->callbacks.empty()) { ImGui::SameLine(); ImGui::TextDisabled("none the engine calls"); }
        for (const auto &f : e.declares->callbacks) {
            flow(f.c_str(), true);
            if (ImGui::TextLink(f.c_str())) if (const int line = definition_line(*e.text, f)) e.go_to = line;
            mark("Script.Function." + f);
        }
        constexpr std::size_t shown = 4;
        const auto &properties = e.declares->properties;
        std::string names = properties.empty() ? "Properties: none" : "Properties:", all;
        for (std::size_t i = 0; i < properties.size(); ++i) {
            const std::string one = properties[i].name + " (" + scripting::to_string(scripting::type_of(properties[i].default_value)) + ")";
            if (i < shown) names += " " + one;
            all += (i ? "\n" : "") + one;
        }
        if (properties.size() > shown) names += " +" + std::to_string(properties.size() - shown) + " more";
        flow(names.c_str(), true);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextWrapped("%s", names.c_str());
        ImGui::PopStyleColor();
        if (properties.size() > shown) ImGui::SetItemTooltip("%s", all.c_str());
        mark("Script.Properties");
        if (!e.finding_rows.empty()) flow(e.findings_line.c_str(), true);
    }
    if (!e.problem.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.45f, 0.35f, 1));
        ImGui::TextWrapped("%s", e.problem.c_str());
        ImGui::PopStyleColor();
        mark("Script.Problem");
    }
    if (!e.graph) script_findings_list();
    // ---- Markers: the typed text's problem and findings, and what Play reported since the last save ----
    if (e.markers_stale) {
        e.markers_stale = false;
        e.text->ClearMarkers();
        const auto found = script_problems.find(script_name);
        const auto played = found == script_problems.end() ? std::span<const scripting::ScriptError>() : std::span<const scripting::ScriptError>(found->second);
        for (const auto &line : script_marks(e.problem_line, e.problem, played, e.checked.findings)) {
            const ImU32 number = line.error ? IM_COL32(240, 90, 80, 255) : IM_COL32(230, 170, 40, 255), line_color = line.error ? IM_COL32(240, 90, 80, 50) : IM_COL32(230, 170, 40, 40);
            e.text->AddMarker(std::size_t(line.line - 1), number, line_color, "Line " + std::to_string(line.line), line.text);
        }
    }
    // ---- The text ----
    if (e.go_to > 0) {
        const auto line = std::size_t(e.go_to - 1);
        e.text->SetCursor({line, line < e.text->GetLineCount() ? character_of(e.text->GetLineText(line), e.go_to_column) : 0});
        e.text->ScrollToLine(line);
        e.text->SetFocus();
        e.go_to = 0;
        e.go_to_column = 1;
    }
    script_column();
    column_clicked = column_menu = 0;
    ImGui::PushFont(code_font(), 0); // Null keeps the interface's font.
    e.text->Render("##script-text", ImGui::GetContentRegionAvail());
    ImGui::PopFont();
    mark("Script.Text");
    if (const int line = std::exchange(column_clicked, 0)) toggle_script_line(line, false);
    if (const int line = std::exchange(column_menu, 0)) toggle_script_line(line, true);
    // The text area is a child window: focused while it is and the panel itself is not.
    e.focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::IsWindowFocused();
    ImGui::End();
}
} // namespace engine::editor
