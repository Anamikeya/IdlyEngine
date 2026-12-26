// The Script Performance panel (Milestone 13, slice 1c): what each script costs, in Play and after Stop until the next one.
// ScriptProfileView makes the rows and texts, a few times a second; this draws them, and hands clicks to the session.
#include "EditorUI.hpp"

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <string>

namespace engine::editor {

void EditorUI::script_profile_panel() {
    if (!show_script_profile) return;
    const auto began = std::chrono::steady_clock::now();
    auto &view = script_profile;
    const auto asked_before = view.refreshes();
    const auto &display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({display.x * 0.19f, display.y * 0.40f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({display.x * 0.64f, display.y * 0.54f}, ImGuiCond_FirstUseEver);
    if (std::exchange(focus_script_profile, false)) ImGui::SetNextWindowFocus();
    // Nothing is asked for while the panel is collapsed or behind another tab.
    if (begin_panel("Script Performance", "Script Performance", context::global, &show_script_profile)) {
        view.update(session, ImGui::GetTime());
        if (!view.message().empty()) ImGui::TextWrapped("%s", view.message().c_str());
        else script_profile_table();
    }
    ImGui::End();
    const auto took = std::chrono::steady_clock::now() - began;
    if (view.refreshes() != asked_before) ++script_profile_refreshes, script_profile_refresh_time += took;
    if (took > std::chrono::microseconds(500)) ++script_profile_over; // The target of slice 1c.
    script_profile_longest = std::max<std::chrono::nanoseconds>(script_profile_longest, took);
}

void EditorUI::script_profile_table() {
    auto &view = script_profile;
    const auto &style = ImGui::GetStyle();
    ImGui::TextWrapped("%s", view.run_line().c_str());
    if (!view.headline().empty()) ImGui::TextWrapped("%s", view.headline().c_str());
    mark("ScriptCosts.Costliest");
    ImGui::PushStyleColor(ImGuiCol_Text, style.Colors[ImGuiCol_TextDisabled]);
    ImGui::TextWrapped("%s", view.ticks_line().c_str());
    if (!view.note().empty()) ImGui::TextWrapped("%s", view.note().c_str());
    ImGui::TextWrapped("Time says whether a script matters; instructions, which repeat exactly, whether a change made it do less. "
                       "Calling another script's function counts for the caller.");
    ImGui::PopStyleColor();
    if (ImGui::RadioButton("Whole run", !view.recent())) view.set_recent(false);
    mark("ScriptCosts.WholeRun");
    ImGui::SameLine();
    if (ImGui::RadioButton("Last 5 seconds", view.recent())) view.set_recent(true);
    ImGui::SetItemTooltip("The last 300 ticks, by script only: callbacks and entities are added up over the whole run");
    mark("ScriptCosts.Recent");
    ImGui::TextDisabled("%s", view.graph_label().c_str());
    ImGui::SetNextItemWidth(-1);
    ImGui::PlotLines("##script-costs-graph", view.graph().data(), int(view.graph().size()), 0, nullptr, 0, FLT_MAX, {0, px(36)});
    mark("ScriptCosts.Graph");

    constexpr auto flags = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY |
                           ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings;
    // The names take what the numbers leave; in a narrow panel the table scrolls sideways instead of cutting them.
    const float inner = std::max(ImGui::GetContentRegionAvail().x - style.ScrollbarSize, px(840));
    if (!ImGui::BeginTable("##script-costs", int(script_columns), flags, {0, std::max(ImGui::GetContentRegionAvail().y, px(120))}, inner)) return;
    ImGui::TableSetupScrollFreeze(1, 1);
    for (std::size_t i = 0; i < script_columns; ++i) {
        const auto column = ScriptColumn(i);
        const auto sorting = column == ScriptColumn::Name ? ImGuiTableColumnFlags_WidthStretch
                                                          : ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending | (column == ScriptColumn::Own ? ImGuiTableColumnFlags_DefaultSort : 0);
        ImGui::TableSetupColumn(script_column_title(column), sorting, column == ScriptColumn::Name ? 1.0f : px(column == ScriptColumn::Instructions ? 70.f : 60.f));
    }
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    for (std::size_t i = 0; i < script_columns; ++i) {
        ImGui::TableSetColumnIndex(int(i));
        ImGui::TableHeader(script_column_title(ScriptColumn(i)));
        ImGui::SetItemTooltip("%s", script_column_tip(ScriptColumn(i)));
        if (ui_map.enabled()) mark(std::string("ScriptCosts.Column.") + script_column_title(ScriptColumn(i)));
    }
    if (auto *order = ImGui::TableGetSortSpecs(); order && order->SpecsDirty && order->SpecsCount > 0) {
        view.sort(ScriptColumn(order->Specs[0].ColumnIndex), order->Specs[0].SortDirection == ImGuiSortDirection_Descending);
        order->SpecsDirty = false;
    }
    view.update(session, ImGui::GetTime()); // Puts a new order in place this frame already.

    // What a click does waits until the rows are drawn: it may change them.
    std::string toggled, opened;
    const ScriptCostRow *picked = nullptr;
    ImGuiListClipper clipper;
    clipper.Begin(int(view.rows().size()));
    while (clipper.Step())
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const auto &row = view.rows()[std::size_t(i)];
            using Kind = ScriptCostRow::Kind;
            const char *label = row.texts[0].c_str();
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            const bool child = row.kind != Kind::Script && row.kind != Kind::Part;
            if (child) ImGui::Indent(ImGui::GetTreeNodeToLabelSpacing() * 1.5f);
            if (row.kind == Kind::Script) {
                ImGui::SetNextItemOpen(row.open, ImGuiCond_Always);
                ImGui::TreeNodeEx("##row", ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth | (view.recent() ? ImGuiTreeNodeFlags_Leaf : 0), "%s", label);
                if (ImGui::IsItemToggledOpen()) toggled = row.script;
                else if (ImGui::IsItemClicked()) opened = row.script;
            } else if (row.kind == Kind::Callback || row.kind == Kind::Instance) {
                // The label is drawn by itself: as a Selectable's own, an entity's name would end at a "##" in it.
                const bool entity = row.kind == Kind::Instance;
                const auto at = ImGui::GetCursorScreenPos();
                if (ImGui::Selectable("##row", entity && session.selected().contains(row.entity))) {
                    if (entity) picked = &row;
                    else opened = row.script;
                }
                ImGui::GetWindowDrawList()->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), label);
            } else
                ImGui::TextDisabled("%s", label);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) ImGui::SetTooltip("%s", script_row_tip(row).c_str());
            if (ui_map.enabled()) mark("ScriptCosts.Row." + std::to_string(i));
            if (child) ImGui::Unindent(ImGui::GetTreeNodeToLabelSpacing() * 1.5f);
            for (std::size_t column = 1; column < script_columns; ++column) {
                const auto &text = row.texts[column];
                if (text.empty()) continue;
                ImGui::TableSetColumnIndex(int(column));
                const float room = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(text.c_str()).x;
                if (room > 0) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room);
                const bool trouble = (ScriptColumn(column) == ScriptColumn::Errors || ScriptColumn(column) == ScriptColumn::Skipped) && row.values[column] > 0;
                if (trouble) ImGui::PushStyleColor(ImGuiCol_Text, {0.95f, 0.45f, 0.35f, 1});
                ImGui::TextUnformatted(text.c_str(), text.c_str() + text.size());
                if (trouble) ImGui::PopStyleColor();
            }
            ImGui::PopID();
        }
    ImGui::EndTable();
    if (picked)
        if (const auto selected = session.select_script_instance(picked->entity, picked->entity_name, picked->script); !selected) log_error(selected.error().message);
    if (!toggled.empty()) view.toggle(toggled);
    if (!opened.empty()) {
        if (const auto found = session.resolve_package(opened)) open_script(found.value().id);
        else log_error("The script cannot be opened: " + found.error().message);
    }
}

// For real-input runs: whether the panel is open, its rows, and the first one's script.
std::string EditorUI::script_profile_fields() const {
    const auto &rows = script_profile.rows();
    return " script_costs_panel=" + std::to_string(show_script_profile ? 1 : 0) + " script_costs_rows=" + std::to_string(rows.size()) + " script_costs_recent=" + std::to_string(script_profile.recent() ? 1 : 0) +
           " script_costs_first=" + (rows.empty() || rows.front().script.empty() ? std::string("-") : rows.front().script);
}

} // namespace engine::editor
