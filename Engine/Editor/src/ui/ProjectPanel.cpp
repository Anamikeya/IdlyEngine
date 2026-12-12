// Edit > Project Settings (Milestone 7, D2): the game's name and version, its start scene and the scenes its package holds,
// and how its window opens, kept in <project>/Game.project.
#include "EditorUI.hpp"
#include <algorithm>
#include <array>

namespace engine::editor {
namespace {
// A text field over a std::string, at most `size - 1` bytes.
template <std::size_t size> bool edit_text(const char *label, std::string &value) {
    std::array<char, size> buffer{};
    std::copy_n(value.data(), std::min(value.size(), size - 1), buffer.data());
    if (!ImGui::InputText(label, buffer.data(), buffer.size())) return false;
    value = buffer.data();
    return true;
}
}

void EditorUI::project_settings_panel() {
    if (!show_project_settings) { project_draft.reset(); return; }
    // Read again when it opens, and when another project opens under it.
    if (!project_draft || project_draft_for != session.project()) {
        project_draft = session.project_settings();
        project_scene_list = session.project_scenes();
        project_draft_for = session.project();
        project_message.clear();
    }
    ImGui::SetNextWindowSize({px(480), px(500)}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, {0.5f, 0.5f});
    if (!begin_panel("Project Settings", "Project Settings", context::global, &show_project_settings)) { ImGui::End(); return; }
    if (session.project().empty()) {
        ImGui::TextDisabled("Open a project first: File > Open Project.");
        ImGui::End();
        return;
    }
    auto &s = *project_draft;
    ImGui::TextWrapped("%s", (session.project() / std::string(runtime::project_file_name)).generic_string().c_str());
    if (const auto problem = session.project_settings_problem(); !problem.empty())
        ImGui::TextColored({1, 0.55f, 0.45f, 1}, "It cannot be read (%s), so these are the defaults.", problem.c_str());
    else if (!session.has_project_settings())
        ImGui::TextDisabled("The project has none yet: these are its defaults, written when you save.");
    ImGui::Separator();
    const float field = px(260);
    ImGui::SetNextItemWidth(field);
    edit_text<65>("Name", s.name);
    mark("ProjectSettings.Name");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The window's title, and the name of the package's files.");
    ImGui::SetNextItemWidth(field);
    edit_text<33>("Version", s.version);
    mark("ProjectSettings.Version");
    ImGui::SetNextItemWidth(field);
    if (ImGui::BeginCombo("Start scene", s.start_scene.empty() ? "(none)" : s.start_scene.c_str())) {
        for (const auto &scene : project_scene_list)
            if (ImGui::Selectable(scene.c_str(), scene == s.start_scene)) {
                s.start_scene = scene;
                std::erase(s.package_scenes, scene);
            }
        ImGui::EndCombo();
    }
    mark("ProjectSettings.StartScene");
    ImGui::TextUnformatted("Scenes the package also holds");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Levels a script loads, besides the start scene, which is always packaged.");
    ImGui::Indent();
    bool any = false;
    for (const auto &scene : project_scene_list) {
        if (scene == s.start_scene) continue;
        any = true;
        bool packaged = std::ranges::find(s.package_scenes, scene) != s.package_scenes.end();
        if (ImGui::Checkbox(scene.c_str(), &packaged)) {
            if (packaged) s.package_scenes.push_back(scene);
            else std::erase(s.package_scenes, scene);
            std::ranges::sort(s.package_scenes);
        }
        mark("ProjectSettings.Package." + scene);
    }
    if (!any) ImGui::TextDisabled("No other scene files in the project.");
    ImGui::Unindent();
    ImGui::SetNextItemWidth(field);
    edit_text<1025>("Credits", s.credits);
    mark("ProjectSettings.Credits");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("A text file in the project, such as CREDITS.txt: the credits and licences of the game's assets. The package's\n"
                          "THIRD_PARTY_NOTICES.txt carries its text after the engine's libraries. Empty for none.");
    ImGui::Separator();
    int size[2] = {s.window_width, s.window_height};
    ImGui::SetNextItemWidth(field);
    if (ImGui::InputInt2("Window", size)) { s.window_width = size[0]; s.window_height = size[1]; }
    mark("ProjectSettings.Window");
    ImGui::Checkbox("Fullscreen", &s.fullscreen);
    mark("ProjectSettings.Fullscreen");
    ImGui::SameLine();
    ImGui::Checkbox("Vsync", &s.vsync);
    mark("ProjectSettings.Vsync");
    ImGui::Separator();
    if (ImGui::Button("Save")) {
        if (const auto saved = session.save_project_settings(s)) {
            project_message = "Saved to " + std::string(runtime::project_file_name);
            project_message_error = false;
            log(Severity::Success, "Project settings saved");
        } else {
            project_message = saved.error().message;
            project_message_error = true;
        }
    }
    mark("ProjectSettings.Save");
    ImGui::SameLine();
    if (ImGui::Button("Revert")) project_draft.reset();
    mark("ProjectSettings.Revert");
    if (!project_message.empty()) {
        ImGui::SameLine();
        if (project_message_error) ImGui::TextColored({1, 0.55f, 0.45f, 1}, "%s", project_message.c_str());
        else ImGui::TextColored({0.45f, 0.85f, 0.45f, 1}, "%s", project_message.c_str());
    }
    ImGui::End();
}

} // namespace engine::editor
