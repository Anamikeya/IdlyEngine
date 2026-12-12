// The Horde panel (Milestone 9, slice 4): the scene's Horde Spawners and what they are set to while editing; in Play,
// how many agents each has alive and made, the horde's kills and attacks, its cost a tick, and how they are drawn.
#include "EditorUI.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace engine::editor {

void EditorUI::horde_panel() {
    if (!show_horde) return;
    const auto &display = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowPos({display.x * 0.70f, display.y * 0.45f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({display.x * 0.26f, display.y * 0.42f}, ImGuiCond_FirstUseEver);
    if (std::exchange(focus_horde, false)) ImGui::SetNextWindowFocus();
    const bool open = begin_panel("Horde", "Horde", context::details, &show_horde);
    if (!open) { ImGui::End(); return; }
    const auto stats = session.horde_stats();
    if (!stats.playing) {
        const auto guides = session.horde_guides();
        if (guides.empty()) {
            ImGui::TextWrapped("This scene has no Horde Spawner. Give an entity with a model and an Animator the horde_spawner behavior "
                               "in the Inspector, and its agents appear in Play. The Horde template starts with four.");
            ImGui::End();
            return;
        }
        ImGui::TextDisabled("%zu spawner%s. In Play this shows what each has alive.", guides.size(), guides.size() == 1 ? "" : "s");
        for (const auto &guide : guides) {
            const auto record = session.scene().inspect(guide.spawner);
            const std::string spawner_name = record ? record->name : std::to_string(guide.spawner);
            if (ImGui::Selectable((spawner_name + "##horde-" + std::to_string(guide.spawner)).c_str(), session.selected().contains(guide.spawner))) session.select(guide.spawner);
            mark("Horde.Spawner." + spawner_name);
            ImGui::SameLine();
            ImGui::TextDisabled("%s", guide.label.c_str());
        }
        ImGui::End();
        return;
    }
    ImGui::Text("Alive %zu", stats.alive);
    ImGui::SameLine();
    ImGui::TextDisabled("(%zu with the dying)", stats.agents);
    ImGui::Text("Kills %llu   Hits %llu   Attacks %llu", static_cast<unsigned long long>(stats.kills), static_cast<unsigned long long>(stats.hits),
                static_cast<unsigned long long>(stats.attacks));
    ImGui::TextDisabled("Step %.2f ms, flow field %.2f ms", stats.step_ms, stats.flow_ms);
    ImGui::SeparatorText("Spawners");
    if (ImGui::BeginTable("##horde-spawners", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Spawner");
        ImGui::TableSetupColumn("Alive");
        ImGui::TableSetupColumn("Made");
        ImGui::TableSetupColumn("On");
        ImGui::TableHeadersRow();
        for (const auto &s : stats.spawners) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable((s.name + "##horde-row-" + std::to_string(s.spawner)).c_str(), session.selected().contains(s.spawner),
                                  ImGuiSelectableFlags_SpanAllColumns))
                session.select(s.spawner);
            mark("Horde.Row." + s.name);
            ImGui::TableNextColumn();
            ImGui::Text("%u / %u", s.alive, s.max_alive);
            ImGui::TableNextColumn();
            if (s.total) ImGui::Text("%u / %u", s.spawned, s.total);
            else ImGui::Text("%u", s.spawned);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(s.active ? "yes" : "no");
        }
        ImGui::EndTable();
    }
    ImGui::SeparatorText("Drawing");
    ImGui::Text("Skinned %zu   In crowds %zu", stats.drawn.skinned, stats.drawn.crowd);
    ImGui::TextDisabled("%zu spawner%s baked into vertex animations", stats.drawn.baked, stats.drawn.baked == 1 ? "" : "s");
    int budget = int(std::min<std::size_t>(session.horde_draw_options.skinned_budget, 4096));
    ImGui::SetNextItemWidth(px(140));
    if (ImGui::DragInt("Skinned at most", &budget, 1, 0, 4096)) session.horde_draw_options.skinned_budget = std::size_t(std::max(budget, 0));
    mark("Horde.SkinnedBudget");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The agents nearest the camera drawn with their own skeleton; the rest share one instanced crowd per spawner.");
    ImGui::Checkbox("Crowds for the rest", &session.horde_draw_options.crowds);
    mark("Horde.Crowds");
    ImGui::End();
}

void EditorUI::horde_guides_overlay(ImVec2 origin, ImVec2 size) {
    auto *draw = ImGui::GetWindowDrawList();
    for (const auto &guide : session.horde_guides()) {
        if (session.hidden(guide.spawner)) continue;
        const bool selected = session.selected().contains(guide.spawner);
        const ImU32 color = selected ? IM_COL32(255, 120, 90, 255) : IM_COL32(220, 90, 70, 170);
        for (const auto &[a, b] : guide.lines) {
            const auto pa = project({a.x, a.y, a.z}, origin, size), pb = project({b.x, b.y, b.z}, origin, size);
            if (pa && pb) draw->AddLine(*pa, *pb, color, selected ? px(2) : px(1));
        }
        if (selected)
            if (const auto at = project({guide.label_at.x, guide.label_at.y, guide.label_at.z}, origin, size))
                draw->AddText(*at, color, guide.label.c_str());
    }
}

} // namespace engine::editor
