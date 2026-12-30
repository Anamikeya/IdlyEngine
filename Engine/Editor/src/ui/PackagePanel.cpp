// File > Package Project (Milestone 7, D5): the folder to package the game into and what is there now, then the package
// as it runs, in the task toasts with a progress bar and Cancel. engine::package does the work, on the session's worker,
// from the project's files as saved.
#include "EditorUI.hpp"
#include "FileDialog.hpp"
#include <cstdio>

namespace engine::editor {
namespace {
std::string megabytes(std::uint64_t bytes) {
    char text[32];
    std::snprintf(text, sizeof text, "%.1f MB", double(bytes) / (1024.0 * 1024.0));
    return text;
}
constexpr std::size_t most_logged_findings = 100;
std::string text_of(const std::filesystem::path &path) {
    const auto text = path.u8string();
    return {reinterpret_cast<const char *>(text.data()), text.size()};
}
// The folder as typed, without spaces round it or the quotes Explorer's Copy as path puts round it.
std::filesystem::path folder_of(std::string_view typed) {
    while (!typed.empty() && (typed.front() == ' ' || typed.front() == '\t')) typed.remove_prefix(1);
    while (!typed.empty() && (typed.back() == ' ' || typed.back() == '\t')) typed.remove_suffix(1);
    if (typed.size() >= 2 && typed.front() == '"' && typed.back() == '"') typed = typed.substr(1, typed.size() - 2);
    return utf8_path(typed);
}
}

void EditorUI::open_package_dialog() {
    package_prompt = true;
    // The folder this project was packaged into last, if it was.
    if (settings.text_of("package.project") == text_of(session.project()))
        std::snprintf(package_path.data(), package_path.size(), "%s", settings.text_of("package.folder").c_str());
    package_checked_at = -1;
}

void EditorUI::package_dialog() {
    if (std::exchange(package_prompt, false)) ImGui::OpenPopup("Package Project");
    package_open = ImGui::IsPopupOpen("Package Project");
    if (!ImGui::BeginPopupModal("Package Project", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + px(600));
    const auto game = session.project_settings();
    ImGui::Text("%s %s, starting with %s", game.name.c_str(), game.version.c_str(), game.start_scene.empty() ? "(no scene)" : game.start_scene.c_str());
    if (!session.has_project_settings()) ImGui::TextDisabled("The project has no Game.project, so these are its defaults: Edit > Project Settings sets them.");
    ImGui::TextDisabled("The folder gets the player, named after the game, its content in one pack, and what they need: the game runs from it on "
                        "its own, and can be copied anywhere.");
    ImGui::Separator();
    ImGui::TextUnformatted("Folder to package into:");
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(px(480));
    const bool entered = ImGui::InputText("##package_folder", package_path.data(), package_path.size(), ImGuiInputTextFlags_EnterReturnsTrue);
    mark("Package.Folder");
    ImGui::SameLine();
    if (tip_button("Browse...", "Choose the folder in a window of the system's")) {
        const auto start = package_path[0] ? folder_of(package_path.data()) : session.project();
        if (const auto chosen = choose_folder_dialog(window, L"Package Project: the folder to package into", start))
            std::snprintf(package_path.data(), package_path.size(), "%s", text_of(*chosen).c_str());
    }
    mark("Package.Browse");
    // What is there now: looked at again when the text changes, and every second, as it may change outside the editor.
    if (const double now = ImGui::GetTime(); package_checked != package_path.data() || now - package_checked_at > 1) {
        package_checked = package_path.data();
        package_checked_at = now;
        if (const auto folder = folder_of(package_path.data()); !folder.empty()) package_state = session.inspect_package_folder(folder);
        else package_state = {package::PackageFolder::Kind::Refused, {}, "Choose a folder: an empty one, or one a game was packaged into before."};
    }
    using Kind = package::PackageFolder::Kind;
    if (package_state.kind == Kind::Missing) ImGui::TextDisabled("The folder will be made.");
    else if (package_state.kind == Kind::Empty) ImGui::TextDisabled("An empty folder.");
    else if (package_state.kind == Kind::Earlier)
        ImGui::TextWrapped("%s %s was packaged here before: its files are replaced, and anything else in the folder is left alone.",
                           package_state.manifest->game.c_str(), package_state.manifest->version.c_str());
    else {
        // engine::package's messages are written to go inside others; here one stands alone.
        auto problem = package_state.problem;
        if (!problem.empty() && problem.back() != '.') problem += '.';
        ImGui::TextColored({1, 0.55f, 0.45f, 1}, "%s", problem.c_str());
    }
    mark("Package.Status");
    const bool dirty = session.dirty();
    if (dirty) ImGui::TextColored({0.95f, 0.78f, 0.35f, 1}, "The scene has unsaved changes. A package holds the scenes as they are saved.");
    ImGui::PopTextWrapPos();
    ImGui::Separator();
    const bool can = !folder_of(package_path.data()).empty() && package_state.usable() && !session.packaging();
    ImGui::BeginDisabled(!can);
    if (ImGui::Button("Package") || (entered && can)) {
        ImGui::CloseCurrentPopup();
        start_package(false);
    }
    mark("Package.Package");
    if (dirty && !playing()) {
        ImGui::SameLine();
        if (ImGui::Button("Save and Package")) {
            ImGui::CloseCurrentPopup();
            start_package(true);
        }
        mark("Package.SaveAndPackage");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    mark("Package.Cancel");
    ImGui::EndPopup();
}

void EditorUI::start_package(bool save_first) {
    if (save_first && !announce(session.save(scene_path.data()), "Scene saved")) return;
    const auto folder = folder_of(package_path.data());
    const auto game = session.project_settings().name;
    if (const auto started = session.begin_package(folder); !started) {
        log_error("Package Project: " + started.error().message);
        return;
    }
    package_task = tasks.begin("Packaging " + game, true);
    package_started = std::chrono::steady_clock::now();
    last_package = "packaging";
    settings.set_text("package.project", text_of(session.project()));
    settings.set_text("package.folder", package_path.data());
    save_settings();
    log("Packaging " + game + " into " + text_of(folder) + "...");
}

void EditorUI::finish_package() {
    if (!package_task) return;
    if (const auto progress = session.package_progress(); progress >= 0) tasks.set_progress(package_task, progress);
    auto finished = session.poll_package();
    if (!finished) return;
    tasks.finish(package_task);
    package_task = 0;
    package_checked_at = -1;
    if (finished->cancelled) {
        last_package = "cancelled";
        notify(Severity::Info, "Package Project: cancelled. The folder is as it was.");
        return;
    }
    for (const auto &note : finished->notes) log(Severity::Warning, "Package Project: " + note);
    // The script checker's advice on the packaged scripts, which stopped nothing: a line each in the log, linked to its place.
    const auto lines = package::finding_lines(finished->script_findings, most_logged_findings);
    for (const auto &line : lines) {
        const auto script = line.script.empty() ? Result<assets::AssetId>(fail(ErrorCode::NotFound, "")) : session.script_named(std::string(EditorSession::game_mount) + "/" + line.script);
        log(line.warning ? Severity::Warning : Severity::Info, "Package Project: " + line.text,
            script ? LogLink::script(script.value().value, line.line > 0 ? line.script + ":" + std::to_string(line.line) : line.script, line.line) : LogLink{});
    }
    if (!finished->result) {
        last_package = "failed";
        log_error("Package Project: " + finished->result.error().message);
        // The message names the first few; the log has them all.
        if (finished->problems.size() > 3)
            for (const auto &problem : finished->problems) log(Severity::Error, "Package Project: " + problem);
        return;
    }
    last_package = "ok";
    const auto &report = finished->result.value();
    const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - package_started).count();
    char took[32];
    std::snprintf(took, sizeof took, "%.1f s", seconds);
    notify(Severity::Success, "Packaged " + finished->game + " into " + text_of(finished->folder) + ": " + std::to_string(report.manifest.files.size() + 1) +
                                  " files, " + megabytes(report.bytes) + ", in " + took + ". Run " + finished->game + ".exe there to play it.");
    if (!report.removed.empty()) {
        std::string removed;
        for (const auto &file : report.removed) removed += (removed.empty() ? "" : ", ") + file;
        log("Removed what the earlier package had and this one has not: " + removed);
    }
    if (!report.unused.empty())
        log(std::to_string(report.unused.size()) + " of the project's assets are not used by the game's scenes, and were left out.");
    for (const auto &fixed : report.fixed) log("Packaged past a redirector: " + fixed);
}
} // namespace engine::editor
