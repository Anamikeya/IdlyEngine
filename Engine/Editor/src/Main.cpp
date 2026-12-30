#define GLFW_EXPOSE_NATIVE_WIN32
#define GLFW_INCLUDE_NONE
#define NOMINMAX
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <ImGuizmo.h>
#include "ui/EditorUI.hpp"
#include "UiSteps.hpp"
#include <engine/editor/EditorPrefs.hpp>
#include "RenderTest.hpp"
#include <engine/player/run_logs.h>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
using namespace engine;
using namespace engine::editor;
struct Host {
    GLFWwindow *window = nullptr;
    bool glfw = false, imgui = false, backend = false;
    ImGuiStyle base_style; // Unscaled.
    float font_scale = 1, ui_scale = 0;
    ~Host() {
        if (backend) ImGui_ImplGlfw_Shutdown();
        if (imgui) ImGui::DestroyContext();
        if (window) glfwDestroyWindow(window);
        if (glfw) glfwTerminate();
    }
    // `hidden` (--hidden, for tests): the window is made but never shown and never takes the focus.
    void start(bool hidden = false) {
        glfwSetErrorCallback([](int code, const char *message) { std::cerr << "GLFW " << code << ": " << message << '\n'; });
        if (!glfwInit()) throw std::runtime_error("GLFW initialization failed");
        glfw = true;
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        if (hidden) {
            glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);
            glfwWindowHint(GLFW_FOCUS_ON_SHOW, GLFW_FALSE);
        }
        // 1440x900 at the monitor's scale, kept within its work area.
        GLFWmonitor *monitor = glfwGetPrimaryMonitor();
        float scale = 1, unused = 1;
        int area_x = 0, area_y = 0, area_width = 1440, area_height = 900;
        if (monitor) { glfwGetMonitorContentScale(monitor, &scale, &unused); glfwGetMonitorWorkarea(monitor, &area_x, &area_y, &area_width, &area_height); }
        const float fit = std::min({std::max(scale, 1.f), 0.9f * float(area_width) / 1440, 0.9f * float(area_height) / 900});
        const int window_width = std::max(int(1440 * fit), 640), window_height = std::max(int(900 * fit), 400);
        window = glfwCreateWindow(window_width, window_height, "GameEngine Editor", nullptr, nullptr);
        if (!window) throw std::runtime_error("Window creation failed");
        if (monitor) glfwSetWindowPos(window, area_x + std::max(area_width - window_width, 0) / 2, area_y + std::max(area_height - window_height, 0) / 2);
        if (!hidden) glfwShowWindow(window);
        IMGUI_CHECKVERSION(); ImGui::CreateContext(); imgui = true;
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
        // A drag in the viewport is navigation, and must not move a floating viewport window.
        ImGui::GetIO().ConfigWindowsMoveFromTitleBarOnly = true;
        // Number fields: drag to scrub, click to type.
        ImGui::GetIO().ConfigDragClickToInputText = true;
        // The viewport draws its own drag readout, with a background, beside the cursor.
        ImGuizmo::GetStyle().Colors[ImGuizmo::TEXT] = {0, 0, 0, 0};
        ImGuizmo::GetStyle().Colors[ImGuizmo::TEXT_SHADOW] = {0, 0, 0, 0};
        ImGui::StyleColorsDark();
        auto &style = ImGui::GetStyle();
        apply_theme(style);
        // Docked tabs shrink further before the bar scrolls, so the right-hand dock's four tabs all stay in sight: with
        // ImGui's 80, the Inspector's tab was scrolled out of view.
        style.TabMinWidthShrink = 40;
        base_style = style;
        // The renderer uploads the font atlas once, so the font is built for the scale the editor opens at;
        // follow_monitor() scales it on another monitor.
        font_scale = std::max(scale, 1.f);
        load_fonts(base_font_size * font_scale);
        follow_monitor();
        backend = ImGui_ImplGlfw_InitForOther(window, true);
        if (!backend) throw std::runtime_error("ImGui GLFW initialization failed");
    }
    // Charcoal panels, one blue for what is selected or active, and a little more room than ImGui's defaults.
    static void apply_theme(ImGuiStyle &style) {
        style.WindowRounding = 4; style.ChildRounding = 4; style.FrameRounding = 4; style.PopupRounding = 4;
        style.GrabRounding = 3; style.TabRounding = 4; style.ScrollbarRounding = 6;
        style.WindowPadding = {10, 8}; style.FramePadding = {7, 5}; style.ItemSpacing = {8, 6}; style.ItemInnerSpacing = {6, 4};
        style.ScrollbarSize = 13; style.GrabMinSize = 10; style.IndentSpacing = 16;
        style.WindowBorderSize = 1; style.PopupBorderSize = 1; style.FrameBorderSize = 0;
        style.TabBarOverlineSize = 2; style.DockingSeparatorSize = 2; style.SeparatorTextBorderSize = 1;
        style.WindowTitleAlign = {0, 0.5f};
        const ImVec4 text{0.90f, 0.91f, 0.93f, 1}, muted{0.54f, 0.56f, 0.60f, 1};
        const ImVec4 deep{0.075f, 0.078f, 0.086f, 1}, panel{0.115f, 0.120f, 0.130f, 1}, raised{0.150f, 0.156f, 0.170f, 1};
        const ImVec4 field{0.185f, 0.192f, 0.210f, 1}, field_hot{0.235f, 0.245f, 0.270f, 1}, field_on{0.280f, 0.295f, 0.330f, 1};
        const ImVec4 line{0.235f, 0.245f, 0.265f, 1};
        const ImVec4 accent{0.26f, 0.53f, 0.96f, 1}, accent_soft{0.20f, 0.38f, 0.66f, 1}, accent_bright{0.47f, 0.70f, 1.0f, 1};
        const auto with_alpha = [](ImVec4 c, float a) { c.w = a; return c; };
        auto &c = style.Colors;
        c[ImGuiCol_Text] = text; c[ImGuiCol_TextDisabled] = muted;
        c[ImGuiCol_WindowBg] = panel; c[ImGuiCol_ChildBg] = {0, 0, 0, 0}; c[ImGuiCol_PopupBg] = with_alpha(raised, 0.98f);
        c[ImGuiCol_Border] = line; c[ImGuiCol_BorderShadow] = {0, 0, 0, 0};
        c[ImGuiCol_FrameBg] = field; c[ImGuiCol_FrameBgHovered] = field_hot; c[ImGuiCol_FrameBgActive] = field_on;
        c[ImGuiCol_TitleBg] = deep; c[ImGuiCol_TitleBgActive] = deep; c[ImGuiCol_TitleBgCollapsed] = deep;
        c[ImGuiCol_MenuBarBg] = deep;
        c[ImGuiCol_ScrollbarBg] = {0, 0, 0, 0}; c[ImGuiCol_ScrollbarGrab] = field_hot; c[ImGuiCol_ScrollbarGrabHovered] = field_on; c[ImGuiCol_ScrollbarGrabActive] = accent_soft;
        c[ImGuiCol_CheckMark] = accent_bright; c[ImGuiCol_SliderGrab] = accent; c[ImGuiCol_SliderGrabActive] = accent_bright;
        c[ImGuiCol_Button] = field; c[ImGuiCol_ButtonHovered] = field_on; c[ImGuiCol_ButtonActive] = accent_soft;
        c[ImGuiCol_Header] = with_alpha(accent_soft, 0.75f); c[ImGuiCol_HeaderHovered] = with_alpha(accent_soft, 0.50f); c[ImGuiCol_HeaderActive] = accent_soft;
        c[ImGuiCol_Separator] = line; c[ImGuiCol_SeparatorHovered] = accent_soft; c[ImGuiCol_SeparatorActive] = accent;
        c[ImGuiCol_ResizeGrip] = {0, 0, 0, 0}; c[ImGuiCol_ResizeGripHovered] = accent_soft; c[ImGuiCol_ResizeGripActive] = accent;
        c[ImGuiCol_Tab] = deep; c[ImGuiCol_TabHovered] = field_hot; c[ImGuiCol_TabSelected] = panel; c[ImGuiCol_TabSelectedOverline] = accent;
        c[ImGuiCol_TabDimmed] = deep; c[ImGuiCol_TabDimmedSelected] = panel; c[ImGuiCol_TabDimmedSelectedOverline] = line;
        c[ImGuiCol_DockingPreview] = with_alpha(accent, 0.55f); c[ImGuiCol_DockingEmptyBg] = deep;
        c[ImGuiCol_TableHeaderBg] = raised; c[ImGuiCol_TableBorderStrong] = line; c[ImGuiCol_TableBorderLight] = with_alpha(line, 0.6f);
        c[ImGuiCol_TableRowBg] = {0, 0, 0, 0}; c[ImGuiCol_TableRowBgAlt] = {1, 1, 1, 0.025f};
        c[ImGuiCol_TextSelectedBg] = with_alpha(accent, 0.40f); c[ImGuiCol_DragDropTarget] = accent_bright;
        c[ImGuiCol_NavCursor] = accent_bright; c[ImGuiCol_ModalWindowDimBg] = {0, 0, 0, 0.55f};
        c[ImGuiCol_PlotHistogram] = accent; c[ImGuiCol_PlotLines] = accent_bright;
    }
    // The interface's font and, second, a fixed-width one for code (code_font()). Windows' own Segoe UI and Consolas
    // when they are there; ImGui's built-in font for both otherwise.
    static void load_fonts(float size) {
        auto &fonts = *ImGui::GetIO().Fonts;
        const auto add = [&](const char *file) -> ImFont * {
            std::error_code ignored;
#ifdef _WIN32
            wchar_t folder[MAX_PATH] = L"";
            if (!GetWindowsDirectoryW(folder, MAX_PATH)) return nullptr;
            const auto path = std::filesystem::path(folder) / "Fonts" / file;
            if (!std::filesystem::exists(path, ignored)) return nullptr;
            ImFontConfig config;
            config.SizePixels = size;
            return fonts.AddFontFromFileTTF(path.string().c_str(), size, &config);
#else
            (void)file; (void)ignored;
            return nullptr;
#endif
        };
        const auto built_in = [&] {
            ImFontConfig config;
            config.SizePixels = size;
            return size > base_font_size ? fonts.AddFontDefaultVector(&config) : fonts.AddFontDefaultBitmap(&config);
        };
        if (!add("segoeui.ttf")) built_in();
        if (!add("consola.ttf")) built_in();
    }
    // Between frames: sizes and text follow the content scale of the monitor the window is on.
    void follow_monitor() {
        float scale = 0, unused = 0;
        glfwGetWindowContentScale(window, &scale, &unused);
        if (scale <= 0 || scale == ui_scale) return;
        ui_scale = scale;
        auto &style = ImGui::GetStyle();
        style = base_style;
        style.ScaleAllSizes(scale);
        style.FontScaleDpi = scale / font_scale;
    }
};
}
// What the session is doing, as text, for acceptance runs (--game-log): 20 lines a second of state, and once a second
// where every body is. Real-input runs read it to check results that a capture cannot show exactly.
struct StateLog {
    std::ofstream out;
    std::chrono::steady_clock::time_point last_line{}, last_bodies{};
    std::uint64_t errors_written = 0; // Script errors already given a script_error= line.
    void write(const editor::EditorSession &session, const std::string &ui_fields) {
        if (!out.is_open()) return;
        const auto now = std::chrono::steady_clock::now();
        if (now - last_line < std::chrono::milliseconds(50)) return;
        last_line = now;
        const char *state = session.play_state() == editor::PlayState::Editing ? "editing" : session.play_state() == editor::PlayState::Paused ? "paused" : "playing";
        out << "state=" << state << " tick=" << session.runtime_ticks() << " entities=" << session.scene().size() << " revision=" << session.commands().revision() << " dirty=" << (session.dirty() ? 1 : 0)
            << " selected=" << session.selected().size() << " history=" << session.history_position() << '/' << session.history_names().size() << ui_fields
            << " camera=" << session.camera.target.x << ',' << session.camera.target.y << ',' << session.camera.target.z;
        if (const auto w = session.selection_world()) out << " primary=" << w->matrix[12] << ',' << w->matrix[13] << ',' << w->matrix[14];
        if (const auto &sets = session.selected().instances(); !sets.empty()) { // Milestone 12: placements selected by themselves.
            std::size_t count = 0;
            for (const auto &set : sets) count += set.second.size();
            out << " instances=" << count;
            if (const auto index = session.selected().primary_instance()) out << " primary_instance=" << *index;
        }
        // Slice 7: who is selected, the Flecs tags mirroring it, and the redirectors in the asset folder.
        if (const auto record = session.scene().inspect(session.selection())) {
            std::string name = record->name;
            std::ranges::replace(name, ' ', '_');
            out << " primary_name=" << name;
            if (record->components.mesh && !record->components.mesh->material.empty()) out << " primary_material=" << record->components.mesh->material.path;
        }
        if (session.script_stop()) out << " stopped=" << session.script_stop_text(); // Milestone 13: a script, half way through a tick.
        out << " tags=" << session.scene().ecs().native().count<editor::SelectedTag>() << " redirectors=" << session.redirectors().size();
        if (session.play_state() != editor::PlayState::Editing) player::write_scene_field(out, session.play_scene());
        if (const auto *game = session.shown_game()) player::write_game_fields(out, session.scene(), *game);
        // Milestone 6: the entities running scripts, where they are, and the script errors since Play began.
        if (session.play_state() != editor::PlayState::Editing) player::write_script_fields(out, session.scene(), session.script_instances(), session.script_errors_since_play());
        out << '\n';
        // Each script error's text once, on a line of its own; a new Play starts the count again.
        if (session.play_state() == editor::PlayState::Editing) errors_written = 0;
        else player::write_script_errors(out, session.recent_script_errors(), session.script_errors_since_play(), errors_written);
        if (session.shown_game() && now - last_bodies >= std::chrono::seconds(1)) {
            last_bodies = now;
            player::write_bodies(out, session.scene());
        }
        out.flush();
    }
};
// Frame, physics and render timings over the run, for --perf-log: the same as the player's.
using player::PerformanceLog;
namespace {
std::string text_of(const std::filesystem::path &path) {
    const auto text = path.u8string();
    return {reinterpret_cast<const char *>(text.data()), text.size()};
}
// --package <project> <folder>: Package Project with no window, for scripts and builds. The project's Game.project, or
// its defaults when it has none, says what is packaged; the player and what goes beside it come from beside this program.
// --textures astc|bc|none: whose graphics chip the textures of a project with `textures compressed` are compressed for.
int package_from_command_line(const std::filesystem::path &project, const std::filesystem::path &folder, package::TextureTarget textures) {
    auto read = runtime::read_project_settings(project);
    if (!read && read.error().code != ErrorCode::NotFound) {
        std::cerr << "Package Project: " << read.error().message << '\n';
        return 1;
    }
    const auto settings = read ? read.value() : runtime::default_project_settings(project);
    if (!read) std::cout << "The project has no Game.project: packaging it with its defaults, as " << settings.name << ", starting with " << settings.start_scene << ".\n";
    const auto plan = package::plan_package(project, settings, package::player_kit(package::program_folder()), {.textures = textures});
    for (const auto &note : plan.cook.notes) std::cout << "warning: " << note << '\n';
    if (const auto lines = package::finding_lines(plan.cook.script_findings, plan.cook.script_findings.size() + 1000); !lines.empty()) {
        std::cout << "The script checker says (advice: it stops no package):\n";
        for (const auto &line : lines) std::cout << "  " << (line.warning ? "warning: " : line.line ? "hint: " : "") << line.text << '\n';
    }
    if (!plan.ok()) {
        std::cerr << "Package Project: the game cannot be packaged:\n";
        for (const auto &problem : plan.problems) std::cerr << "  " << problem << '\n';
        return 1;
    }
    std::cout << "Packaging " << settings.name << ' ' << settings.version << " into " << text_of(folder) << ": " << plan.cook.scenes.size() << " scenes, "
              << plan.cook.assets.size() << " assets (" << plan.cook.unused.size() << " left out as unused), " << plan.runtime_dlls.size() << " runtime DLLs.\n";
    package::PackageProgress progress;
    const auto written = package::write_package(plan, folder, &progress);
    if (!written) {
        std::cerr << "Package Project: " << written.error().message << '\n';
        return 1;
    }
    const auto &report = written.value();
    for (const auto &file : report.manifest.files) std::cout << "  " << file.path << "  " << file.size << " bytes  " << assets::to_hex(file.hash) << '\n';
    for (const auto &file : report.removed) std::cout << "  removed " << file << ", which the earlier package had\n";
    for (const auto &fixed : report.fixed) std::cout << "  packaged past a redirector: " << fixed << '\n';
    if (report.textures.textures)
        std::cout << "  " << report.textures.textures << " textures compressed for " << (textures == package::TextureTarget::Astc ? "phones" : "PCs") << " (" << report.textures.from_cache
                  << " from Saved/TextureCache), " << report.textures.bytes << " bytes.\n";
    std::cout << "Packaged " << settings.name << (report.over_earlier ? " over the earlier package" : "") << ": " << report.manifest.files.size() + 1 << " files, "
              << report.bytes << " bytes.\n";
    return 0;
}
} // namespace
int main(int argc, char **argv) {
    try {
        const auto program_start = std::chrono::steady_clock::now();
        bool smoke = false, open_sample_at_start = false, project_given = false, show_browser = false, allow_mcp = false, hidden = false;
        int horde_skinned = -1; // --horde-skinned: agents drawn with a skeleton; the rest in crowds.
        int screenshot_frame = 240; // --screenshot-frame: the frame drawn before the capture.
        std::string select_name, front_panel, open_script; // With --screenshot: the entity selected and the panel brought to the front.
        std::optional<ImVec2> front_panel_size; // --panel-size: that panel's, in pixels, for one that floats.
        std::map<std::string, std::vector<editor::EditorSession::ScriptBreakpoint>> breakpoints; // --break-at, by a script's package name: for tests of a stopped run (Milestone 13).
        std::vector<std::string> run_commands; // With --screenshot or --perf-run: editor commands run first, such as Window.Horde.
        double perf_run_seconds = 0; // --perf-run: plays the scene, untouched, for this long, then quits.
        bool perf_edit = false; // --perf-edit: the timed run stays in editing instead of starting Play (Milestone 12).
        bool perf_scripts = false;
        std::string perf_drag;  // --perf-drag: with --perf-edit, the entity dragged a little every frame, as a gizmo drag does.
        std::optional<std::uint32_t> select_instance;
        std::optional<std::uint32_t> perf_drag_instance; // --perf-drag-instance: that entity is an instance set, and this one of its instances is dragged.
        std::filesystem::path project = std::filesystem::current_path(), render_test_output, perf_log, game_log, start_scene, config_folder, ui_map_file, shortcuts_file, screenshot_file, projects_folder, ui_steps_file;
        std::filesystem::path package_project, package_folder, mcp_folder;
        std::optional<package::TextureTarget> package_textures;
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg = argv[i];
            if (arg == "--smoke") smoke = true;
            else if (arg == "--project" && i + 1 < argc) { project = utf8_path(argv[++i]); project_given = true; }
            else if (arg == "--sample") open_sample_at_start = true;
            else if (arg == "--render-test" && i + 1 < argc) render_test_output = utf8_path(argv[++i]);
            else if (arg == "--perf-log" && i + 1 < argc) perf_log = utf8_path(argv[++i]);
            else if (arg == "--perf-run" && i + 1 < argc) {
                perf_run_seconds = std::atof(argv[++i]);
                if (!(perf_run_seconds > 0 && perf_run_seconds <= 3600)) throw std::runtime_error("--perf-run takes seconds, above 0 and at most 3600");
            }
            else if (arg == "--perf-edit") perf_edit = true;
            else if (arg == "--perf-scripts") perf_scripts = true; // Milestone 13: the timed run records what each script costs.
            else if (arg == "--perf-drag" && i + 1 < argc) perf_drag = argv[++i];
            else if (arg == "--perf-drag-instance" && i + 1 < argc) perf_drag_instance = std::uint32_t(std::strtoul(argv[++i], nullptr, 10));
            else if (arg == "--game-log" && i + 1 < argc) game_log = utf8_path(argv[++i]);
            else if (arg == "--scene" && i + 1 < argc) start_scene = utf8_path(argv[++i]);
            else if (arg == "--config-dir" && i + 1 < argc) config_folder = utf8_path(argv[++i]);
            else if (arg == "--ui-map" && i + 1 < argc) ui_map_file = utf8_path(argv[++i]);
            else if (arg == "--dump-shortcuts" && i + 1 < argc) shortcuts_file = utf8_path(argv[++i]);
            else if (arg == "--screenshot" && i + 1 < argc) screenshot_file = utf8_path(argv[++i]);
            else if (arg == "--projects-dir" && i + 1 < argc) projects_folder = utf8_path(argv[++i]);
            else if (arg == "--screenshot-frame" && i + 1 < argc) screenshot_frame = std::max(60, std::atoi(argv[++i]));
            else if (arg == "--horde-skinned" && i + 1 < argc) horde_skinned = std::max(0, std::atoi(argv[++i]));
            else if (arg == "--browser") show_browser = true;
            else if (arg == "--mcp") allow_mcp = true; // Edit > Allow MCP Control from the start (docs/MCP.md).
            else if (arg == "--mcp-dir" && i + 1 < argc) mcp_folder = utf8_path(argv[++i]); // Where the MCP discovery file goes; tests use their own.
            else if (arg == "--hidden") hidden = true; // Tests: a window never shown or focused, no settings, no dialogs.
            else if (arg == "--select" && i + 1 < argc) select_name = argv[++i];
            else if (arg == "--select-instance" && i + 1 < argc) select_instance = std::uint32_t(std::strtoul(argv[++i], nullptr, 10)); // Of the set --select names.
            else if (arg == "--panel" && i + 1 < argc) front_panel = argv[++i];
            else if (arg == "--panel-size" && i + 2 < argc) { const float w = std::stof(argv[++i]); front_panel_size = ImVec2(w, std::stof(argv[++i])); }
            else if (arg == "--open-script" && i + 1 < argc) open_script = argv[++i]; // With --screenshot: this script in the Script Editor, "Scripts/Gate.lua" or "Scripts/Gate.lua:12".
            else if (arg == "--break-at" && i + 1 < argc) {
                std::string at = argv[++i], condition;
                if (const auto when = at.find(" if "); when != std::string::npos) condition = at.substr(when + 4), at.resize(when);
                const auto colon = at.rfind(':');
                const int line = colon == std::string::npos ? 0 : std::atoi(at.c_str() + colon + 1);
                if (line < 1) throw std::runtime_error("--break-at takes a script and a line, /Game/Scripts/Gate:12, and a condition if there is one: \"/Game/Scripts/Gate:12 if self.hp < 10\"");
                breakpoints[at.substr(0, colon)].push_back({line, std::move(condition)});
            }
            else if (arg == "--ui-steps" && i + 1 < argc) ui_steps_file = utf8_path(argv[++i]); // Tests, with --hidden: UiSteps.hpp.
            else if (arg == "--run" && i + 1 < argc) run_commands.emplace_back(argv[++i]);
            else if (arg == "--package" && i + 2 < argc) { package_project = utf8_path(argv[++i]); package_folder = utf8_path(argv[++i]); }
            else if (arg == "--textures" && i + 1 < argc) {
                package_textures = package::texture_target(argv[++i]);
                if (!package_textures) throw std::runtime_error("--textures takes astc (for phones), bc (for PCs) or none");
            }
            else throw std::runtime_error("Usage: engine_editor [--project <folder>] [--scene <file>] [--sample] [--smoke] [--render-test <folder>] [--perf-log <file>] [--perf-run <seconds> [--perf-scripts] [--perf-edit [--perf-drag <entity name> [--perf-drag-instance <index>]]] [--run <command id>]...] [--game-log <file>] [--config-dir <folder>] [--ui-map <file>] [--dump-shortcuts <file>] [--screenshot <file.ppm> [--select <entity name> [--select-instance <index>]] [--panel <panel title> [--panel-size <width> <height>]] [--open-script <path in Assets>[:<line>]] [--run <command id>]...] [--browser] [--projects-dir <folder>] [--mcp] [--mcp-dir <folder>] [--break-at <script>:<line>]... [--hidden] [--package <project> <folder> [--textures astc|bc|none]]");
        }
        if (package_textures && package_project.empty()) throw std::runtime_error("--textures needs --package");
        if (!package_project.empty()) return package_from_command_line(package_project, package_folder, package_textures.value_or(package::TextureTarget::Bc));
        if (perf_run_seconds > 0 && (start_scene.empty() || perf_log.empty())) throw std::runtime_error("--perf-run needs --scene and --perf-log");
        if (perf_edit && !(perf_run_seconds > 0)) throw std::runtime_error("--perf-edit needs --perf-run");
        if (perf_scripts && (!(perf_run_seconds > 0) || perf_edit)) throw std::runtime_error("--perf-scripts needs --perf-run, without --perf-edit");
        if (!perf_drag.empty() && !perf_edit) throw std::runtime_error("--perf-drag needs --perf-edit");
        if (perf_drag_instance && perf_drag.empty()) throw std::runtime_error("--perf-drag-instance needs --perf-drag");
        // The logs are tried before anything starts, so a run whose numbers could not be kept fails at once, saying why,
        // instead of running and exiting 0 with nothing written (Milestone 12, fix F3).
        // A file the try made is removed again, so a run that stops before writing it leaves none behind, as before.
        for (const auto &[option, file] : {std::pair{"--perf-log", &perf_log}, std::pair{"--game-log", &game_log}}) {
            if (file->empty()) continue;
            std::error_code ec;
            const bool existed = std::filesystem::exists(*file, ec);
            if (!std::ofstream(*file, std::ios::app))
                throw std::runtime_error(std::string(option) + " cannot write " + text_of(*file) + ": its folder does not exist or cannot be written");
            if (!existed) std::filesystem::remove(*file, ec);
        }
        if (!shortcuts_file.empty()) {
            const auto table = default_command_table();
            const auto written = write_text_file(shortcuts_file, shortcuts_markdown(table));
            if (!written) throw std::runtime_error(written.error().message);
            return 0;
        }
        // Test runs neither read nor change the user's settings.
        const bool automated = hidden || smoke || !render_test_output.empty() || perf_run_seconds > 0 || !screenshot_file.empty();
#ifdef _WIN32
        // A hidden editor is run by tests on a desktop someone is using: a crash or an abort must not put up a dialog.
        if (hidden) {
            SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
            _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
        }
#endif
        if (!automated && config_folder.empty()) config_folder = default_config_folder();
        // ImGui keeps a pointer to this name and saves the layout to it when its context is destroyed, in ~Host: so it
        // is declared first, to be destroyed after the host. The other way round, the editor read freed memory as it
        // closed, and now and then crashed (Milestone 7, slice 6).
        std::string layout_file;
        Host host; host.start(hidden);
        if (automated) ImGui::GetIO().IniFilename = nullptr;
        else {
            std::error_code error;
            std::filesystem::create_directories(config_folder, error);
            const auto utf8 = (config_folder / "layout.ini").u8string();
            layout_file.assign(reinterpret_cast<const char *>(utf8.data()), utf8.size());
            ImGui::GetIO().IniFilename = error ? nullptr : layout_file.c_str();
        }
        if (!render_test_output.empty()) return editor::run_render_test(host.window, EDITOR_MATERIAL_DIR, render_test_output);
        glfwSetDropCallback(host.window, [](GLFWwindow *, int count, const char **paths) {
            for (int i = 0; i < count; ++i) dropped_files.push_back(utf8_path(paths[i]));
        });
        editor::EditorSession session;
        if (perf_run_seconds > 0) session.set_script_recording(perf_scripts); // Off, so its times compare with older versions'.
        // Started with nothing that says which project, a person gets the Project Browser (Milestone 9); test runs, and
        // anything given a project, sample or scene, open as before. --browser shows it anyway.
        const bool browser = show_browser || (!automated && !project_given && !open_sample_at_start && start_scene.empty());
        // Not fatal: the editor works without a project, and imports then say why they cannot run.
        const auto project_opened = browser ? Result<void>{} : session.open_project(project);
        if (horde_skinned >= 0) session.horde_draw_options.skinned_budget = std::size_t(horde_skinned);
        renderer::DesktopRenderer renderer(glfwGetWin32Window(host.window), EDITOR_MATERIAL_DIR);
        renderer.resize_viewport(800, 600);
        GameInput game_input;
        EditorUI ui(session, renderer, game_input, host.window);
        if (!automated) { ui.config_folder = config_folder; ui.load_keymap(); ui.load_settings(); }
        ui.templates_folder = ENGINE_TEMPLATES_DIR;
        ui.projects_folder = projects_folder;
        if (!config_folder.empty()) ui.recent_projects = std::make_unique<editor::RecentProjects>(config_folder / "projects.txt");
        if (!automated && !config_folder.empty()) ui.remembered_breakpoints = std::make_unique<editor::RememberedBreakpoints>(config_folder / "breakpoints.txt");
        if (browser) ui.open_launcher();
        editor::UiSteps ui_steps;
        if (!ui_steps_file.empty()) {
            if (!hidden || ui_map_file.empty()) throw std::runtime_error("--ui-steps works a hidden editor only, by its UI map: give --hidden and --ui-map too");
            ui_steps.read(ui_steps_file);
        }
        ui.ui_map.set_file(ui_map_file);
        if (!project_opened) ui.log_error(project_opened.error().message);
        if (open_sample_at_start) ui.open_sample(true);
        // --scene, else --project's start scene (Undo History empty after either), else the starter cube (Milestone 11).
        // Behind the Project Browser, when it is shown, the cube as before: the project it opens brings its own scene.
        // --sample's scene, once loaded, is the start-up scene: no start scene is read again over it and no cube is made.
        // --smoke always wants its cube, as before, whatever start scene the project names.
        const bool sample_opened = open_sample_at_start && !session.document().empty();
        const EntityId cube = ui.start_up(start_scene, project_given && !smoke && !sample_opened);
        if (smoke && !cube) throw std::runtime_error("Smoke: the starter cube was not made");
        for (auto &[script, lines] : breakpoints)
            if (const auto set = session.set_script_breakpoints(script, std::move(lines)); !set) throw std::runtime_error("--break-at " + script + ": " + set.error().message);
        ui.mcp_folder = mcp_folder;
        if (allow_mcp) ui.set_mcp(true);
        StateLog state_log;
        if (!game_log.empty()) state_log.out.open(game_log);
        int frame = 0, rendered = 0;
        SceneSnapshot before_play;
        std::uint64_t revision_before_play = 0;
        EntityId probe = 0;
        std::array<int, 3> probe_color{}, lit_color{}, texture_top{}, texture_bottom{};
        std::string shown_title;
        auto last = std::chrono::steady_clock::now();
        PerformanceLog performance;
        std::optional<std::chrono::steady_clock::time_point> perf_run_start;
        // --perf-edit's drag and what it cost: the entity goes 2 m out along x and back, two seconds a round.
        std::uint64_t drag_updates = 0;
        std::chrono::nanoseconds drag_took{0};
        // Between the update and the UI, which the CPU frame leaves out: the title asks whether the scene is dirty, and after
        // an edit that compares the whole scene.
        std::chrono::nanoseconds title_took{0};
        std::vector<std::pair<std::string, double>> edit_ms; // One-off times of a --perf-edit run, for the log.
        const auto timed_ms = [](auto &&work) {
            const auto began = std::chrono::steady_clock::now();
            work();
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
        };
        while (!ui.quit) {
            glfwPollEvents();
            if (glfwWindowShouldClose(host.window)) {
                if (smoke) break;
                game_input.release(host.window);
                // Closing goes through the unsaved-changes prompt; restore first so a minimized window shows it.
                glfwSetWindowShouldClose(host.window, GLFW_FALSE);
                if (glfwGetWindowAttrib(host.window, GLFW_ICONIFIED)) glfwRestoreWindow(host.window);
                ui.request(Pending::Quit);
                if (ui.quit) break;
            }
            const auto now = std::chrono::steady_clock::now();
            const auto elapsed = now - last; last = now;
            // Losing the window gives the mouse back and pauses. A click on the view takes it again.
            if (game_input.captured && !glfwGetWindowAttrib(host.window, GLFW_FOCUSED)) {
                ui.free_mouse();
                if (session.game() && session.game()->phase() == gameplay::GamePhase::Playing) ui.report(session.pause(), "Paused");
            }
            // --perf-run: once the editor has drawn its first frames, Play starts and the game with it, with nobody at the
            // controls. The run ends after the time asked for; the log then holds Play alone, apart from start-up.
            if (perf_run_seconds > 0) {
                if (!perf_run_start && rendered >= 120) { // Two seconds in: the scene's models and textures are on the GPU.
                    const auto play_began = std::chrono::steady_clock::now();
                    if (!perf_edit) {
                        if (const auto played = session.play(); !played) throw std::runtime_error("--perf-run could not start Play: " + played.error().message);
                        if (auto *started = session.game()) started->start();
                    } else if (!perf_drag.empty()) {
                        const auto entities = session.scene().snapshot().entities;
                        const auto found = std::ranges::find(entities, perf_drag, &EntityRecord::name);
                        if (found == entities.end()) throw std::runtime_error("--perf-drag: the scene has no entity named " + perf_drag);
                        edit_ms.emplace_back("select_ms", timed_ms([&] {
                            if (perf_drag_instance) session.select_instance(found->id, *perf_drag_instance);
                            else session.select(found->id);
                        }));
                        if (perf_drag_instance && !session.selected().primary_instance()) throw std::runtime_error("--perf-drag-instance: " + perf_drag + " has no such instance");
                        edit_ms.emplace_back("drag_begin_ms", timed_ms([&] {
                            if (const auto begun = session.begin_drag("Move"); !begun) throw std::runtime_error("--perf-drag could not start: " + begun.error().message);
                        }));
                    }
                    const auto startup = performance.startup;
                    performance = PerformanceLog{};
                    performance.startup = startup;
                    if (!perf_edit) performance.play_start = performance.began - play_began;
                    session.reset_frame_timing();
                    ui.panel_time.clear();
                    ui.frames_timed = 0;
                    ui.script_profile_refreshes = ui.script_profile_over = 0;
                    ui.script_profile_refresh_time = ui.script_profile_longest = ui.script_debug_longest = {};
                    ui.script_debug_frames = 0;
                    perf_run_start = std::chrono::steady_clock::now();
                } else if (perf_run_start && now - *perf_run_start >= std::chrono::duration<double>(perf_run_seconds)) break;
            }
            // MCP calls run here, between frames, before the update: they see what the user saw last frame.
            ui.pump_mcp();
            // Whenever Play runs with the mouse held, game or not: a scene of characters and scripts alone reads input too.
            if (game_input.captured && session.play_state() != editor::PlayState::Editing) {
                game_input.use(session.game_input_bindings());
                session.set_game_input(game_input.feed(host.window, session.game(), std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed)));
            }
            const auto update_start = std::chrono::steady_clock::now();
            if (perf_run_start && session.dragging() && !perf_drag.empty()) {
                const double round = std::chrono::duration<double>(update_start - *perf_run_start).count() / 2;
                WorldTransform delta;
                delta.matrix = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 2 * (1 - std::abs(2 * (round - std::floor(round)) - 1)), 0, 0, 1};
                if (const auto moved = session.update_drag(delta); !moved) throw std::runtime_error("--perf-drag stopped: " + moved.error().message);
                drag_took += std::chrono::steady_clock::now() - update_start;
                ++drag_updates;
            }
            const auto scripts_before = session.timing().scripts;
            session.update(elapsed);
            const auto update_took = std::chrono::steady_clock::now() - update_start;
            const auto scripts_took = session.timing().scripts - scripts_before;
            // Asked for again: a scene a script loaded in that update brings a game of its own.
            if (auto *game = session.game()) game->update_view();
            ui.watch_script_stop();
            if (state_log.out.is_open()) state_log.write(session, ui.log_fields());
            if (const auto title = ui.title(); title != shown_title) { glfwSetWindowTitle(host.window, title.c_str()); shown_title = title; }
            host.follow_monitor();
            int width, height; glfwGetFramebufferSize(host.window, &width, &height);
            if (width <= 0 || height <= 0) { glfwWaitEventsTimeout(0.05); continue; }
            const auto build_start = std::chrono::steady_clock::now();
            if (perf_run_start) title_took += build_start - update_start - update_took;
            ImGui_ImplGlfw_NewFrame();
            if (ui_steps.any() && rendered > 90 && ui_steps.frame(ui)) break; // Its events are this frame's.
            ui.popup_before_frame = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
            ui.apply_pending_layout();
            ImGui::NewFrame(); ImGuizmo::BeginFrame();
            ui.draw(); ImGui::Render();
            if (!ui.frame) { auto f = session.frame(4.0 / 3); if (f) ui.frame = f.value(); }
            const auto render_start = std::chrono::steady_clock::now();
            const bool drawn = ui.frame && renderer.render(*ui.frame, session.resources(), ImGui::GetDrawData(), width, height);
            if (drawn) { ++rendered; ui.frame_drawn(); }
            if (drawn && ui_steps.any())
                if (const auto file = ui_steps.take_capture(); !file.empty()) renderer.capture(ui_map_file.parent_path() / utf8_path(file), unsigned(width), unsigned(height));
            performance.rendered(drawn, std::chrono::steady_clock::now() - render_start, update_took, scripts_took, render_start - build_start, renderer.stats(),
                                 session.physics_bridge().body_count(), session.animation().stats().animators);
            if (rendered == 1 && drawn && !perf_run_start) performance.startup = std::chrono::steady_clock::now() - program_start;
            // --screenshot: the whole window as it stands once the scene's models and thumbnails have had time to load,
            // with the default layout and settings; then the editor closes.
            if ((!screenshot_file.empty() || perf_run_seconds > 0) && drawn && rendered == 60 && !perf_run_start) {
                if (!select_name.empty())
                    for (const auto &entity : session.scene().snapshot().entities)
                        if (entity.name == select_name) {
                            if (select_instance) session.select_instance(entity.id, *select_instance);
                            else session.select(entity.id);
                            break;
                        }
                for (const auto &id : run_commands)
                    if (!ui.registry.run(id)) {
                        // A timed run without it would measure something else.
                        if (perf_run_seconds > 0) throw std::runtime_error("--run: no command '" + id + "' can run now");
                        std::fprintf(stderr, "--run: no command '%s' can run now\n", id.c_str());
                    }
                if (!open_script.empty()) {
                    // As a click on a script's name in a panel or in the log opens it; "Scripts/Gate.lua:12" at that line.
                    int line = 0;
                    if (const auto colon = open_script.rfind(':'); colon != std::string::npos) {
                        const auto *const end = open_script.data() + open_script.size();
                        if (const auto read = std::from_chars(open_script.data() + colon + 1, end, line); read.ec == std::errc() && read.ptr == end) open_script.resize(colon);
                        else line = 0;
                    }
                    if (const auto script = session.script_named(std::string(editor::EditorSession::game_mount) + "/" + open_script)) ui.open_script(script.value(), line);
                    else std::fprintf(stderr, "--open-script: %s\n", script.error().message.c_str());
                }
                if (!front_panel.empty()) ImGui::SetWindowFocus(front_panel.c_str());
            }
            // Once the panel a command opened is there, with the size it starts with.
            if (front_panel_size && !front_panel.empty() && rendered == 70) ImGui::SetWindowSize(front_panel.c_str(), *front_panel_size);
            // A stop puts the Script Debugger in front, maybe over the panel the capture is of.
            if (!screenshot_file.empty() && !front_panel.empty() && session.script_stop() && rendered == screenshot_frame - 10) ImGui::SetWindowFocus(front_panel.c_str());
            if (!screenshot_file.empty() && drawn && rendered == screenshot_frame) {
                renderer.capture(screenshot_file, unsigned(width), unsigned(height));
                break;
            }
            if (!drawn && !smoke) std::this_thread::sleep_for(std::chrono::milliseconds(1)); // The GPU is behind: wait, do not spin.
            if (smoke) {
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
                if (frame == 15) {
                    Transform t; t.position = {1.5,0.75,0}; t.scale = {1.5,1.5,1.5};
                    if (!session.execute(commands::SetTransform{cube,t})) throw std::runtime_error("Smoke transform failed");
                }
                if (frame == 25 && !session.undo()) throw std::runtime_error("Smoke undo failed");
                if (frame == 35 && !session.redo()) throw std::runtime_error("Smoke redo failed");
                if (frame == 45) {
                    if (!session.save("smoke.scene") || !session.load("smoke.scene")) throw std::runtime_error("Smoke persistence failed");
                    session.select(cube); session.focus();
                    glfwSetWindowSize(host.window, 1280, 800);
                }
                if (frame == 65) glfwIconifyWindow(host.window);
                if (frame == 65) { glfwPollEvents(); glfwRestoreWindow(host.window); }
                if (frame == 70) {
                    before_play = session.editor_scene().snapshot(); revision_before_play = session.commands().revision();
                    if (!session.play()) throw std::runtime_error("Smoke play failed");
                }
                if (frame == 72) {
                    Transform t; t.position = {-2,0.5,0};
                    if (!session.execute(commands::SetTransform{cube,t}) || !session.create("RuntimeOnly")) throw std::runtime_error("Smoke runtime edit failed");
                }
                if (frame == 80) {
                    if (!session.runtime_ticks() || renderer.object_count() != 2) throw std::runtime_error("Smoke runtime scene not ticking or not rendered");
                    if (!session.stop()) throw std::runtime_error("Smoke stop failed");
                    if (session.editor_scene().snapshot() != before_play || session.commands().revision() != revision_before_play)
                        throw std::runtime_error("Smoke play mode changed the editor scene");
                }
                // Surface color and scene lights reach the GPU: read the viewport center back and check its hue.
                // `offset` is a fraction of the viewport height below the center.
                const auto center_pixel = [&](float offset = 0) {
                    const auto pixels = renderer.readback(width, height);
                    const auto scale = ImGui::GetIO().DisplayFramebufferScale;
                    const auto x = std::clamp(int(ui.viewport_center.x * scale.x), 0, width - 1);
                    const auto y = std::clamp(int((ui.viewport_center.y + offset * ui.viewport_size.y) * scale.y), 0, height - 1);
                    const auto *p = pixels.data() + (std::size_t(y) * width + x) * 4;
                    return std::array<int, 3>{p[0], p[1], p[2]};
                };
                // Read after the display transform, which compresses ratios: 2 here is about 5 in linear light.
                const auto dominant = [](const std::array<int, 3> &c, int channel) {
                    return c[channel] > 60 && c[channel] > 2 * c[(channel + 1) % 3] && c[channel] > 2 * c[(channel + 2) % 3];
                };
                if (frame == 82) {
                    // No image-based light and no tone curve, so the hues below are the surface's and the light's alone.
                    EnvironmentComponent plain;
                    plain.source = EnvironmentSource::None; plain.tone_mapping = ToneMapping::Linear; plain.bloom = false; plain.ambient_occlusion = false; plain.shadow_quality = ShadowQuality::Off;
                    if (!session.set_environment(plain)) throw std::runtime_error("Smoke environment failed");
                    Transform t; t.position = {-3,0.5,0};
                    auto r = session.execute(commands::CreateEntity{"Probe", t, 0, 0, {MeshComponent{BuiltinMesh::Cube, {1,0,0}, 0.9, 0}, {}, {}}});
                    if (!r) throw std::runtime_error("Smoke probe creation failed");
                    probe = r.value().created.front();
                    session.select(probe); session.focus(); session.select(0); // No gizmo over the sampled pixel.
                }
                if (frame == 86 && !dominant(probe_color = center_pixel(), 0))
                    throw std::runtime_error("Smoke: red surface not visible under editor lighting");
                if (frame == 87) {
                    // White surface lit only by a blue scene light shining along the view direction.
                    const auto q = glm::quat_cast(glm::make_mat4(session.camera.world().matrix.data()));
                    Transform t; t.rotation = {q.x, q.y, q.z, q.w};
                    if (!session.execute(commands::SetMesh{probe, MeshComponent{BuiltinMesh::Cube, {1,1,1}, 0.9, 0}}) ||
                        !session.execute(commands::CreateEntity{"Blue light", t, 0, 0, {{}, {}, LightComponent{LightType::Directional, {0,0,1}, 100000, 10}}}))
                        throw std::runtime_error("Smoke component edit failed");
                }
                if (frame == 91 && (!dominant(lit_color = center_pixel(), 2) || renderer.light_count() != 1))
                    throw std::runtime_error("Smoke: scene light did not replace editor lighting");
                // An imported texture reaches the GPU the right way up: a plane seen from above, with -Z up the screen,
                // shows the image's first row (red) at the top.
                if (frame == 100) {
                    namespace fs = std::filesystem;
                    fs::remove_all("smoke-project"); fs::remove_all("smoke-source");
                    fs::create_directories("smoke-project"); fs::create_directories("smoke-source");
                    {
                        std::ofstream image("smoke-source/two_tone.ppm", std::ios::binary);
                        image << "P6\n2 2\n255\n";
                        for (const auto *pixel : {"\xff\x01\x01", "\xff\x01\x01", "\x01\x01\xff", "\x01\x01\xff"}) image.write(pixel, 3);
                    }
                    const auto opened = session.open_project("smoke-project");
                    const auto imported = session.import_asset("smoke-source/two_tone.ppm");
                    if (!opened || !imported || !session.new_scene()) throw std::runtime_error("Smoke import failed");
                    EnvironmentComponent plain;
                    plain.source = EnvironmentSource::None; plain.tone_mapping = ToneMapping::Linear; plain.bloom = false; plain.ambient_occlusion = false; plain.shadow_quality = ShadowQuality::Off;
                    if (!session.set_environment(plain)) throw std::runtime_error("Smoke environment failed");
                    Transform t; t.position = {0,0.05,0}; t.scale = {4,1,4}; // Above the grid's axis lines.
                    auto plane = session.execute(commands::CreateEntity{"Textured", t, 0, 0, {MeshComponent{BuiltinMesh::Plane, {1,1,1}, 0.9, 0}, {}, {}}});
                    if (!plane || !session.assign_asset(plane.value().created.front(), imported.value().id)) throw std::runtime_error("Smoke texture assignment failed");
                    session.select(0);
                    session.camera.target = {0,0,0}; session.camera.yaw = 0; session.camera.pitch = 1.5; session.camera.distance = 6;
                }
                if (frame == 105) {
                    texture_top = center_pixel(-0.12f); texture_bottom = center_pixel(0.12f);
                    if (!dominant(texture_top, 0) || !dominant(texture_bottom, 2) || renderer.asset_texture_count() != 1)
                        throw std::runtime_error("Smoke: imported texture not shown upright: top " + std::to_string(texture_top[0]) + "," + std::to_string(texture_top[2]) +
                                                 ", bottom " + std::to_string(texture_bottom[0]) + "," + std::to_string(texture_bottom[2]));
                }
                if (++frame == 112) {
                    const auto meshes = std::ranges::count_if(session.scene().snapshot().entities, [](const EntityRecord &e) { return e.components.mesh.has_value(); });
                    if (rendered < 20 || renderer.object_count() != std::size_t(meshes)) throw std::runtime_error("Smoke renderer did not reconcile: rendered=" + std::to_string(rendered) + " objects=" + std::to_string(renderer.object_count()));
                    renderer.capture("editor-smoke.ppm", width, height);
                    std::cout << "GPU smoke passed: " << rendered << " frames; transform, undo/redo, save/load, play/stop isolation, resize, "
                                 "surface color (" << probe_color[0] << ',' << probe_color[1] << ',' << probe_color[2] << "), scene light ("
                              << lit_color[0] << ',' << lit_color[1] << ',' << lit_color[2] << "), imported texture (top "
                              << texture_top[0] << ',' << texture_top[1] << ',' << texture_top[2] << "; bottom "
                              << texture_bottom[0] << ',' << texture_bottom[1] << ',' << texture_bottom[2] << ") and capture.\n";
                    break;
                }
            } else if (!game_input.captured && !perf_run_start) glfwWaitEventsTimeout(0.005); // A perf run plays as a captured game does: no wait.
        }
        game_input.release(host.window);
        if (perf_edit && perf_run_start) {
            if (session.dragging()) edit_ms.emplace_back("drag_release_ms", timed_ms([&] { (void)session.end_drag(); }));
            if (ui.frame) { // What a click on the view costs: the middle, then a point near the edge.
                constexpr std::array<std::array<double, 2>, 2> points{{{0, 0}, {0.8, -0.5}}};
                double total = 0;
                for (int i = 0; i < 10; ++i) total += timed_ms([&] { (void)session.pick(*ui.frame, points[std::size_t(i % 2)][0], points[std::size_t(i % 2)][1]); });
                edit_ms.emplace_back("pick_ms_mean", total / 10);
            }
        }
        if (!perf_log.empty()) {
            if (!performance.write(perf_log, session.timing(), session.script_instances().size(), &session.frame_timing()))
                throw std::runtime_error("--perf-log could not be written to " + text_of(perf_log));
            std::ofstream imports(perf_log, std::ios::app);
            player::write_memory(imports, player::count_memory(renderer.stats(), renderer.largest_assets(session.resources(), player::max_largest_assets), session.content()), renderer.texture_formats());
            for (const auto &[path, ms] : ui.import_times) imports << "import_ms " << ms << ' ' << path << '\n';
            int width = 0, height = 0;
            glfwGetFramebufferSize(host.window, &width, &height);
            // Milestone 12, slice 0: each large panel's drawing time per frame (part of ui_and_snapshot; the viewport's holds
            // session_frame), and what a --perf-edit run timed.
            for (const auto &[panel, took] : ui.panel_time)
                imports << "panel_" << panel << "_ms_mean " << std::chrono::duration<double, std::milli>(took).count() / double(std::max<std::uint64_t>(1, ui.frames_timed)) << '\n';
            if (ui.script_profile_refreshes) // The Script Performance panel, when it is open (--run Window.ScriptPerformance).
                imports << "panel_script_performance_refreshes " << ui.script_profile_refreshes << "\npanel_script_performance_refresh_ms_mean "
                        << std::chrono::duration<double, std::milli>(ui.script_profile_refresh_time).count() / double(ui.script_profile_refreshes) << "\npanel_script_performance_ms_max "
                        << std::chrono::duration<double, std::milli>(ui.script_profile_longest).count() << "\npanel_script_performance_frames_over_half_ms " << ui.script_profile_over << "\npanel_script_performance_view " << (ui.script_profile.recent() ? "last_seconds" : "whole_run") << "\npanel_script_performance_rows " << ui.script_profile.rows().size() << '\n';
            if (ui.script_debug_frames) // The Script Debugger panel, open once a script was stopped (--break-at).
                imports << "panel_script_debugger_frames " << ui.script_debug_frames << "\npanel_script_debugger_ms_max " << std::chrono::duration<double, std::milli>(ui.script_debug_longest).count()
                        << "\npanel_script_debugger_values " << ui.script_debug.values().size() << "\nscript_stopped_at " << (session.script_stop() ? session.script_stop_text() : std::string("-")) << '\n';
            if (perf_run_start) imports << "title_ms_mean " << std::chrono::duration<double, std::milli>(title_took).count() / double(std::max<std::uint64_t>(1, ui.frames_timed)) << '\n';
            if (drag_updates)
                imports << "drag_updates " << drag_updates << "\ndrag_update_ms_mean " << std::chrono::duration<double, std::milli>(drag_took).count() / double(drag_updates) << '\n';
            for (const auto &[name, ms] : edit_ms) imports << name << ' ' << ms << '\n';
            const auto scale = ImGui::GetIO().DisplayFramebufferScale;
            imports << "window " << width << 'x' << height << "\nviewport " << int(ui.viewport_size.x * scale.x) << 'x' << int(ui.viewport_size.y * scale.y) << '\n';
            if (perf_run_start)
                imports << "perf_run_s " << std::chrono::duration<double>(std::chrono::steady_clock::now() - *perf_run_start).count() << "\nphase "
                        << (session.shown_game() ? gameplay::to_string(session.shown_game()->phase()) : "none") << '\n';
            if (const auto report = session.script_report(); report.scripts) player::write_script_costs(imports, report.scene, report.costs, report.limits, report.memory);
        }
        if (smoke && frame != 112) throw std::runtime_error("Smoke run closed before completing all checks");
        std::cout << "Editor stopped cleanly.\n";
        // Closed while a script is stopped (Milestone 13): the run ends as with Stop, and what on_stop printed is logged.
        if (session.script_stop()) {
            (void)session.take_script_output();
            const auto stopped_run = session.stop();
            if (state_log.out.is_open()) {
                state_log.out << "closed_while_stopped=" << (stopped_run ? "ok" : stopped_run.error().message) << " errors=" << session.take_script_errors().size() << '\n';
                for (const auto &line : session.take_script_output()) state_log.out << "script_said " << line.text << '\n';
            }
        }
        return 0;
    } catch (const std::exception &e) { std::cerr << "Editor failed: " << e.what() << '\n'; return 1; }
}
