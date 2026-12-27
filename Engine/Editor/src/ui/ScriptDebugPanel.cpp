// The Script Debugger panel and the breakpoint column (Milestone 13, slice 3e). ScriptDebugView makes what they show; this draws
// it and hands clicks and keys to it and to the session. The stopped script is shown here from the text that runs, read-only,
// so what is typed in the Script Editor and not saved is never touched.
#include "EditorUI.hpp"

#include <engine/remote/json.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>

namespace engine::editor {
namespace {
using Owner = EditorSession::BreakpointOwner;
constexpr ImVec4 amber{0.95f, 0.75f, 0.3f, 1}, red{0.95f, 0.45f, 0.35f, 1};
constexpr ImU32 person_color = IM_COL32(226, 74, 64, 255), agent_color = IM_COL32(110, 170, 250, 255), stop_color = IM_COL32(250, 210, 70, 255);
std::string place(const std::string &script, int line) { return script.substr(script.rfind('/') + 1) + ":" + std::to_string(line); }
} // namespace

// ---- Commands ----

void EditorUI::bind_debug_commands() {
    const auto bind = [this](const char *id, std::function<void()> execute, std::function<bool()> can_execute = {}, std::function<bool()> is_checked = {}) {
        if (const auto bound = registry.bind(id, std::move(execute), std::move(can_execute), std::move(is_checked)); !bound) throw std::runtime_error(bound.error().message);
    };
    // A paused game goes on too, and a step runs its next tick up to a script's line.
    const auto can_go_on = [this] { return stopped() || session.play_state() == PlayState::Paused; };
    bind("Debug.Continue", [this] {
        if (stopped()) go_on_from_stop();
        else report(session.play(), "Resumed");
    }, can_go_on);
    bind("Debug.StepOver", [this] { go_on_from_stop(scripting::Resume::Over); }, can_go_on);
    bind("Debug.StepInto", [this] { go_on_from_stop(scripting::Resume::Into); }, can_go_on);
    bind("Debug.StepOut", [this] { go_on_from_stop(scripting::Resume::Out); }, can_go_on);
    bind("Debug.Break", [this] {
        report(session.break_script(), session.play_state() == PlayState::Paused ? "The game stops at the next line of a script, once it goes on" : "The game stops at the next line of a script");
    }, [this] { return playing() && !stopped(); });
    bind("Debug.BreakOnErrors", [this] {
        const bool on = !session.break_on_script_error(Owner::Person);
        session.set_break_on_script_error(on);
        log(on ? "Script errors stop the game where they happen" : "Script errors do not stop the game");
    }, {}, [this] { return session.break_on_script_error(Owner::Person); });
    bind("Debug.ClearBreakpoints", [this] {
        session.clear_script_breakpoints(Owner::Person);
        if (remembered_breakpoints) remembered_breakpoints->forget_missing();
        log("Your breakpoints are removed");
    }, [this] { return (remembered_breakpoints && remembered_breakpoints->missing()) || std::ranges::any_of(script_debug.breakpoints(), [](const BreakpointRow &row) { return row.owner == Owner::Person; }); });
    // At the cursor of the panel that has the keyboard; from a menu, of the Script Editor.
    const auto in_debugger = [this] { return debug_text && script_debug.stopped() && !script_debug.source_script().empty() && (focused_context == context::script_debugger || !script_edit.text || script_edit.graph); };
    bind("Debug.ToggleBreakpoint", [this, in_debugger] {
        if (in_debugger()) toggle_breakpoint(script_debug.source_script(), int(debug_text->GetMainCursorPosition().line) + 1);
        else toggle_script_line(int(script_edit.text->GetMainCursorPosition().line) + 1, false);
    }, [this, in_debugger] { return in_debugger() || (show_script && script_edit.text && !script_edit.graph); });
}

// ---- Breakpoints ----

void EditorUI::watch_breakpoints() {
    if (remembered_breakpoints)
        for (auto &said : remembered_breakpoints->sync(session)) log(Severity::Warning, std::move(said));
    script_debug.update(session, ImGui::GetTime());
    for (auto &said : script_debug.take_notes()) log(std::move(said));
}

void EditorUI::toggle_breakpoint(const std::string &script, int line) {
    const auto toggled = script_debug.toggle_breakpoint(session, script, line);
    if (!toggled) { notify(Severity::Warning, "No breakpoint at " + place(script, line) + ": " + toggled.error().message); return; }
    const auto &[set, at] = toggled.value();
    log((set ? "Breakpoint at " : "Removed the breakpoint at ") + place(script, at) + (set && at != line ? ", the next line with code after " + std::to_string(line) : ""));
}

void EditorUI::open_breakpoint_menu(const std::string &script, int line) {
    menu_script = script;
    menu_line = line;
    menu_error.clear();
    menu_condition.fill(0);
    for (const auto &row : script_debug.breakpoints())
        if (row.owner == Owner::Person && row.script == script && row.line == line) std::snprintf(menu_condition.data(), menu_condition.size(), "%s", row.condition.c_str());
    menu_requested = true;
}

void EditorUI::breakpoint_menu() {
    if (std::exchange(menu_requested, false)) ImGui::OpenPopup("##breakpoint-menu");
    if (!ImGui::BeginPopup("##breakpoint-menu")) return;
    bool mine = false, agents = false;
    for (const auto &row : script_debug.breakpoints())
        if (row.script == menu_script && row.line == menu_line) (row.owner == Owner::Person ? mine : agents) = true;
    ImGui::Text("%s %s", mine ? "Breakpoint at" : "New breakpoint at", place(menu_script, menu_line).c_str());
    ImGui::TextUnformatted("Stop only when (empty: always)");
    ImGui::SetNextItemWidth(px(280));
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    bool accept = ImGui::InputTextWithHint("##condition", "self.hp < 10", menu_condition.data(), menu_condition.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    mark("Breakpoint.Condition");
    ImGui::TextDisabled("A value by its path, one comparison and a constant:\nself.open == true   self.target ~= nil   count >= 3");
    if (!menu_error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, red);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + px(330));
        ImGui::TextUnformatted(menu_error.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }
    accept |= ImGui::Button(mine ? "Change" : "Set");
    mark("Breakpoint.Set");
    if (accept) {
        const auto set = script_debug.set_condition(session, menu_script, menu_line, menu_condition.data());
        if (!set) menu_error = set.error().message;
        else {
            log("Breakpoint at " + place(menu_script, set.value().line) + (menu_condition[0] ? std::string(" if ") + menu_condition.data() : std::string()));
            ImGui::CloseCurrentPopup();
        }
    }
    const auto removal = [&](Owner owner, const char *label, const char *control) {
        ImGui::SameLine();
        if (ImGui::Button(label)) {
            script_debug.remove(session, menu_script, menu_line, owner);
            log("Removed the breakpoint " + std::string(owner == Owner::Agent ? "set over MCP " : "") + "at " + place(menu_script, menu_line));
            ImGui::CloseCurrentPopup();
        }
        mark(control);
    };
    if (mine) removal(Owner::Person, "Remove", "Breakpoint.Remove");
    if (agents) removal(Owner::Agent, "Remove the one set over MCP", "Breakpoint.RemoveAgents");
    ImGui::EndPopup();
}

// ---- The column beside a text's line numbers ----

void EditorUI::draw_column(TextEditor::Decorator &row) {
    const int line = int(row.line) + 1;
    const auto at = ImGui::GetCursorScreenPos();
    const ImVec2 size{row.width, row.height};
    ImGui::InvisibleButton("##break", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) column_clicked = line;
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) column_menu = line;
    if (ui_map.enabled()) mark(std::string(column_name) + ".Break." + std::to_string(line));
    const auto found = std::ranges::find(column_lines, line, &ColumnLine::line);
    const bool hovered = ImGui::IsItemHovered(), marked = found != column_lines.end() && found->mark.line;
    auto *draw = ImGui::GetWindowDrawList();
    const float radius = std::min(row.height * 0.36f, row.width * 0.30f);
    const ImVec2 center{at.x + radius + 1, at.y + row.height * 0.5f};
    if (marked) {
        const auto &m = found->mark;
        const ImU32 color = m.person ? person_color : agent_color;
        // Hollow: nothing stops there. A blue ring round a red one: an agent has one here too. A bar in it: a condition.
        if (m.stops) draw->AddCircleFilled(center, radius, color);
        else draw->AddCircle(center, radius - 0.5f, color, 0, 1.5f);
        if (m.person && m.agent) draw->AddCircle(center, radius + 0.5f, agent_color, 0, 2);
        if (m.conditional) draw->AddRectFilled({center.x - radius * 0.55f, center.y - radius * 0.18f}, {center.x + radius * 0.55f, center.y + radius * 0.18f}, m.stops ? IM_COL32(255, 255, 255, 255) : color);
    } else if (hovered) draw->AddCircleFilled(center, radius, (person_color & ~IM_COL32_A_MASK) | IM_COL32(0, 0, 0, 90));
    if (found != column_lines.end() && found->stopped) {
        const float left = at.x + radius * 2 + 3, right = at.x + row.width - 1, half = std::min(row.height * 0.32f, right - left);
        draw->AddTriangleFilled({left, center.y - half}, {right, center.y}, {left, center.y + half}, stop_color);
    }
    if (hovered) {
        ImGui::PushFont(ImGui::GetIO().Fonts->Fonts[0], 0);
        ImGui::SetTooltip("%s", marked ? found->mark.tip.c_str() : "Click to stop here (F9). Right-click for a condition.");
        ImGui::PopFont();
    }
}

void EditorUI::script_column() {
    auto &e = script_edit;
    column_lines.clear();
    column_name = "Script";
    if (e.graph) return;
    const auto script = script_label(e.id);
    // What breakpoints go by is another text than the one typed: the saved one, or what runs.
    bool again = e.text->GetUndoIndex() != e.lines_undo;
    if (session.breakpoints_revision() != e.lines_breakpoints || session.script_texts_revision() != e.lines_texts || ImGui::GetTime() >= e.lines_at) {
        e.lines_breakpoints = session.breakpoints_revision();
        e.lines_texts = session.script_texts_revision();
        e.lines_at = ImGui::GetTime() + ScriptDebugView::file_seconds;
        auto judged = session.script_texts(script).judged().value_or(std::string());
        if (judged != e.lines_from) e.lines_from = std::move(judged), again = true;
    }
    if (again) {
        e.lines_undo = e.text->GetUndoIndex();
        e.lines = line_map(e.lines_from, e.text->GetText());
    }
    const auto typed = [&](int line) { return line > 0 && std::size_t(line) <= e.lines.size() ? e.lines[std::size_t(line) - 1] : 0; };
    for (auto &m : script_debug.marks(script))
        if (const int line = typed(m.line)) column_lines.push_back({line, std::move(m), false});
    if (!script_debug.stopped() || script_debug.source_script() != script) return;
    if (const int line = typed(script_debug.source_line())) {
        const auto known = std::ranges::find(column_lines, line, &ColumnLine::line);
        if (known != column_lines.end()) known->stopped = true;
        else column_lines.push_back({line, {}, true});
    }
}

void EditorUI::toggle_script_line(int typed_line, bool menu) {
    auto &e = script_edit;
    if (!e.text || e.graph) return;
    const int line = line_before(e.lines, typed_line);
    if (!line) {
        notify(Severity::Warning, "Save the script first: line " + std::to_string(typed_line) + " is not in the text " + (playing() ? "that runs" : "that is saved"));
        return;
    }
    if (menu) open_breakpoint_menu(script_label(e.id), line);
    else toggle_breakpoint(script_label(e.id), line);
}

// ---- The panel ----

void EditorUI::script_debug_panel() {
    if (!show_debugger) return;
    const auto began = std::chrono::steady_clock::now();
    // A saved layout from before this panel has no place for it: beside the Inspector.
    if (const auto *inspector = ImGui::FindWindowByName("Inspector"); inspector && inspector->DockId) ImGui::SetNextWindowDockID(inspector->DockId, ImGuiCond_FirstUseEver);
    if (std::exchange(focus_debugger, false)) ImGui::SetNextWindowFocus();
    const bool open = begin_panel("Script Debugger", "Script Debugger", context::script_debugger, &show_debugger);
    if (raise_debugger) { // Its tab in front, and the keyboard where it is. The tab bar has a new window from its second frame on.
        auto *panel = ImGui::GetCurrentWindow();
        if (panel->DockTabIsVisible || !panel->DockIsActive) raise_debugger = false;
        else if (panel->DockNode && panel->DockNode->TabBar) panel->DockNode->TabBar->NextSelectedTabId = panel->TabId;
    }
    debug_text_focused = false;
    if (open) {
        const float right_edge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        const auto flow = [&](const char *label, float extra = 0) {
            ImGui::SameLine();
            if (ImGui::GetCursorScreenPos().x + ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2 + extra > right_edge) ImGui::NewLine();
        };
        command_button("Debug.Continue", "Continue");
        for (const auto &[id, label] : {std::pair{"Debug.StepOver", "Over"}, {"Debug.StepInto", "Into"}, {"Debug.StepOut", "Out"}, {"Debug.Break", "Break"}}) {
            flow(label);
            command_button(id, label);
        }
        flow("Break on errors", ImGui::GetFrameHeight());
        command_checkbox("Debug.BreakOnErrors", "Break on errors");
        if (!script_debug.stopped()) {
            ImGui::TextWrapped("%s", script_debug.message().c_str());
            debug_breakpoints();
        } else {
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(stop_color));
            ImGui::TextWrapped("%s", script_debug.headline().c_str());
            ImGui::PopStyleColor();
            mark("Debug.Headline");
            if (!script_debug.where().empty()) ImGui::TextWrapped("%s", script_debug.where().c_str());
            if (script_debug.running_text_older()) {
                ImGui::PushStyleColor(ImGuiCol_Text, amber);
                ImGui::TextWrapped("The running text is older than the script's file. A saved one that loads is taken when this tick has ended.");
                ImGui::PopStyleColor();
                mark("Debug.Older");
            }
            // The stack and the breakpoints take the rows they have, up to a few; the text and the values share the rest.
            // What those rows took is known from the frame before.
            const float rest = ImGui::GetContentRegionAvail().y - debug_rows_height, top = ImGui::GetCursorPosY();
            const float source = std::max(px(110), std::floor(rest * 0.45f)), values = std::max(px(110), std::floor(rest * 0.55f));
            debug_source(source);
            debug_stack();
            debug_values(values);
            debug_breakpoints();
            debug_rows_height = ImGui::GetCursorPosY() - top - source - values;
        }
    }
    ImGui::End();
    ++script_debug_frames;
    script_debug_longest = std::max<std::chrono::nanoseconds>(script_debug_longest, std::chrono::steady_clock::now() - began);
}

void EditorUI::debug_source(float height) {
    const auto &view = script_debug;
    if (view.source().empty()) {
        ImGui::TextDisabled("%s", view.source_script().empty() ? "This function is not a script's." : "This text was made by load(), and is not kept.");
        return;
    }
    if (!debug_text) {
        debug_text = std::make_unique<TextEditor>();
        debug_text->SetLanguage(TextEditor::Language::Lua());
        debug_text->SetTabSize(4);
        debug_text->SetReadOnlyEnabled(true);
        debug_text->SetShowMiniMapEnabled(false);
        debug_text->SetLineDecorator(3, [this](TextEditor::Decorator &row) { draw_column(row); });
    }
    if (debug_text_shown != view.source_revision()) {
        debug_text_shown = view.source_revision();
        const bool another = debug_text_from != view.source();
        if (another) {
            debug_text_from = view.source();
            debug_text->SetText(debug_text_from);
        }
        debug_text->ClearMarkers();
        if (view.source_line() > 0) {
            const auto line = std::size_t(view.source_line()) - 1;
            debug_text->AddMarker(line, IM_COL32(150, 112, 20, 255), IM_COL32(250, 210, 70, 45), "Stopped at line " + std::to_string(view.source_line()), "");
            debug_text->SetCursor({line, 0});
            // A step nearby leaves the text where it is.
            if (another || line < debug_text->GetFirstVisibleRow() + 1 || line + 2 > debug_text->GetLastVisibleRow()) debug_text->ScrollToLine(line);
        }
    }
    const std::string &script = view.source_script();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s, as it runs", script.c_str());
    ImGui::SameLine();
    if (ImGui::GetCursorPosX() + ImGui::CalcTextSize("Edit").x > ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x) ImGui::NewLine();
    const bool edit = tip_small_button("Edit", "Open it in the Script Editor at this line");
    mark("Debug.Edit");
    column_lines.clear();
    column_name = "Debug";
    column_clicked = column_menu = 0;
    for (auto &m : view.marks(script)) column_lines.push_back({m.line, std::move(m), false});
    const auto here = std::ranges::find(column_lines, view.source_line(), &ColumnLine::line);
    if (here != column_lines.end()) here->stopped = true;
    else if (view.source_line() > 0) column_lines.push_back({view.source_line(), {}, true});
    ImGui::PushFont(code_font(), 0);
    debug_text->Render("##debug-text", {ImGui::GetContentRegionAvail().x, height});
    ImGui::PopFont();
    mark("Debug.Text");
    debug_text_focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::IsWindowFocused();
    const std::string shown = script; // A click makes the view's texts again.
    const int line = view.source_line();
    if (const int clicked = std::exchange(column_clicked, 0)) toggle_breakpoint(shown, clicked);
    if (const int clicked = std::exchange(column_menu, 0)) open_breakpoint_menu(shown, clicked);
    if (edit) show_script_line(shown, line);
}

// A line of the text breakpoints are judged by, in the Script Editor: where it is now in what is typed there.
void EditorUI::show_script_line(const std::string &script, int line) {
    const auto found = session.script_named(script);
    if (!found) { log_error(found.error().message); return; }
    if (found.value() == script_edit.id && script_edit.text && line > 0 && std::size_t(line) <= script_edit.lines.size())
        if (const int typed = script_edit.lines[std::size_t(line) - 1]) line = typed;
    open_script(found.value(), line);
}

void EditorUI::debug_stack() {
    ImGui::SeparatorText("Stack");
    const auto &frames = script_debug.frames();
    const float line = ImGui::GetTextLineHeightWithSpacing(), box = ImGui::GetStyle().WindowPadding.y * 2;
    int chosen = -1;
    if (ImGui::BeginChild("##debug-stack", {0, line * float(std::clamp<std::size_t>(frames.size() + script_debug.more_frames(), 1, 4)) + box}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar))
        for (std::size_t i = 0; i < frames.size(); ++i) {
            ImGui::PushID(int(i));
            ImGui::BeginDisabled(frames[i].script.empty());
            const auto at = ImGui::GetCursorScreenPos(); // Drawn by itself: a Selectable's own label ends at a "##".
            if (ImGui::Selectable("##frame", int(i) == script_debug.frame())) chosen = int(i);
            ImGui::GetWindowDrawList()->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), frames[i].text.c_str());
            ImGui::EndDisabled();
            if (ui_map.enabled()) mark("Debug.Frame." + std::to_string(i));
            ImGui::PopID();
        }
    if (script_debug.more_frames()) ImGui::TextDisabled("and more");
    ImGui::EndChild();
    if (chosen >= 0) script_debug.choose_frame(session, chosen);
}

void EditorUI::debug_values(float height) {
    ImGui::SeparatorText("Values");
    const auto &values = script_debug.values();
    if (values.empty()) { ImGui::TextDisabled("This function has none to show."); return; }
    std::string toggled;
    std::optional<std::string> more; // The top level's path is empty.
    constexpr auto flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_ScrollY | ImGuiTableFlags_NoSavedSettings;
    if (ImGui::BeginTable("##debug-values", 2, flags, {0, height})) {
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 0.45f);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.55f);
        ImGuiListClipper clipper;
        clipper.Begin(int(values.size()));
        while (clipper.Step())
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto &row = values[std::size_t(i)];
                using Kind = DebugValueRow::Kind;
                ImGui::PushID(i);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                const float indent = float(row.depth) * ImGui::GetTreeNodeToLabelSpacing() * 0.6f;
                if (indent > 0) ImGui::Indent(indent);
                if (row.kind == Kind::More) {
                    if (ImGui::Selectable("##more", false, ImGuiSelectableFlags_SpanAllColumns)) more = row.path;
                    ImGui::SameLine(0, 0);
                    ImGui::TextDisabled("...");
                } else if (row.kind == Kind::Value) {
                    ImGui::SetNextItemOpen(row.open, ImGuiCond_Always);
                    ImGui::TreeNodeEx("##value", ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAllColumns | (row.opens ? 0 : ImGuiTreeNodeFlags_Leaf), "%s", row.name.c_str());
                    if (row.opens && ImGui::IsItemClicked()) toggled = row.path;
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                        const std::string &whole = row.whole.empty() ? row.text : row.whole;
                        ImGui::BeginTooltip();
                        ImGui::PushTextWrapPos(px(420));
                        ImGui::TextUnformatted((row.name + "  (" + row.type + ")").c_str());
                        if (whole != row.type) ImGui::TextUnformatted(whole.c_str());
                        ImGui::PopTextWrapPos();
                        ImGui::EndTooltip();
                    }
                }
                if (indent > 0) ImGui::Unindent(indent);
                if (ui_map.enabled()) mark("Debug.Value." + (row.kind == Kind::Value ? remote::escape_bytes(row.path, false) : std::to_string(i)));
                ImGui::TableSetColumnIndex(1);
                if (row.kind == Kind::Problem) ImGui::PushStyleColor(ImGuiCol_Text, red);
                else if (row.kind == Kind::More || row.opens) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                else ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_Text));
                ImGui::TextUnformatted(row.text.c_str(), row.text.c_str() + row.text.size());
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
        ImGui::EndTable();
    }
    if (!toggled.empty()) script_debug.toggle(session, toggled);
    else if (more) script_debug.show_more(session, *more);
}

void EditorUI::debug_breakpoints() {
    ImGui::SeparatorText("Breakpoints");
    const auto &rows = script_debug.breakpoints();
    if (rows.empty()) ImGui::TextDisabled("None.");
    std::optional<BreakpointRow> shown, menu, removed;
    if (!rows.empty()) {
        const float line = ImGui::GetTextLineHeightWithSpacing(), box = ImGui::GetStyle().WindowPadding.y * 2;
        const float most = script_debug.stopped() ? 4.f : 12.f;
        if (ImGui::BeginChild("##debug-breakpoints", {0, line * std::min(float(rows.size()), most) + box}, ImGuiChildFlags_Borders)) {
            for (std::size_t i = 0; i < rows.size(); ++i) {
                const auto &row = rows[i];
                ImGui::PushID(int(i));
                const auto at = ImGui::GetCursorScreenPos();
                const float height = ImGui::GetTextLineHeight(), remove_width = ImGui::CalcTextSize("x").x + ImGui::GetStyle().FramePadding.x * 2;
                if (ImGui::Selectable("##breakpoint", false, ImGuiSelectableFlags_None, {std::max(px(40), ImGui::GetContentRegionAvail().x - remove_width - ImGui::GetStyle().ItemSpacing.x), 0})) shown = row;
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) menu = row;
                if (ui_map.enabled()) mark("Debug.Breakpoint." + std::to_string(i));
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
                    std::string text = row.text + (row.owner == Owner::Agent ? "\nSet over MCP" : "");
                    if (!row.use.empty()) text += "\n" + row.use;
                    if (!row.why.empty()) text += "\n" + row.why;
                    ImGui::SetTooltip("%s\nClick to go there, right-click for its condition.", text.c_str());
                }
                auto *draw = ImGui::GetWindowDrawList();
                const float right = ImGui::GetItemRectMax().x, radius = height * 0.32f;
                const ImU32 color = row.owner == Owner::Person ? person_color : agent_color;
                if (row.stops) draw->AddCircleFilled({at.x + radius + 1, at.y + height / 2}, radius, color);
                else draw->AddCircle({at.x + radius + 1, at.y + height / 2}, radius, color, 0, 1.5f);
                draw->PushClipRect(at, {right, at.y + height + 2}, true);
                std::string text = row.text;
                if (row.owner == Owner::Agent) text += "  (MCP)";
                const float left = at.x + radius * 2 + px(8);
                draw->AddText({left, at.y}, ImGui::GetColorU32(ImGuiCol_Text), text.c_str());
                const std::string note = !row.stops ? "stops nowhere" : row.use;
                draw->AddText({left + ImGui::CalcTextSize(text.c_str()).x + px(12), at.y}, row.stops ? ImGui::GetColorU32(ImGuiCol_TextDisabled) : ImGui::GetColorU32(amber), note.c_str());
                draw->PopClipRect();
                ImGui::SameLine();
                if (tip_small_button("x", "Remove this breakpoint")) removed = row;
                if (ui_map.enabled()) mark("Debug.Breakpoint." + std::to_string(i) + ".Remove");
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
    }
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("Nothing stops in a coroutine, while a script loads, or in on_stop.");
    ImGui::PopStyleColor();
    if (shown) show_script_line(shown->script, shown->line);
    if (menu) open_breakpoint_menu(menu->script, menu->line);
    if (removed) {
        script_debug.remove(session, removed->script, removed->line, removed->owner);
        log("Removed the breakpoint " + std::string(removed->owner == Owner::Agent ? "set over MCP " : "") + "at " + place(removed->script, removed->line));
    }
}

// For real-input runs.
std::string EditorUI::script_debug_fields() const {
    const auto &v = script_debug;
    const auto persons = std::ranges::count(v.breakpoints(), Owner::Person, &BreakpointRow::owner), conditions = std::ranges::count_if(v.breakpoints(), [](const BreakpointRow &row) { return !row.condition.empty(); });
    return " debug_panel=" + std::to_string(show_debugger ? 1 : 0) + " debug_stop=" + (stopped() ? session.script_stop_text() : std::string("-")) + " debug_stops=" + std::to_string(session.script_stops()) +
           " debug_frame=" + std::to_string(v.frame()) + " debug_frames=" + std::to_string(v.frames().size()) + " debug_values=" + std::to_string(v.values().size()) +
           " breakpoints=" + std::to_string(v.breakpoints().size()) + " breakpoints_mine=" + std::to_string(persons) + " breakpoint_conditions=" + std::to_string(conditions) + " first_breakpoint=" + (v.breakpoints().empty() ? std::string("-") : place(v.breakpoints().front().script, v.breakpoints().front().line)) +
           " break_on_errors=" + std::to_string(session.break_on_script_error(Owner::Person) ? 1 : 0) + " debug_older=" + std::to_string(v.running_text_older() ? 1 : 0);
}
} // namespace engine::editor
