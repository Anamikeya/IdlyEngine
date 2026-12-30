// The standalone player (Milestone 7, D6): <Game>.exe, beside <Game>.pak and materials\. It opens the pack, a window as
// the settings say, and the game's start screen, with the game's scene waiting behind it. Esc pauses. The Settings
// screen's choices are kept in %LOCALAPPDATA%\<Game>\settings.ini, and what goes wrong in %LOCALAPPDATA%\<Game>\Logs.
// An error that stops the game is logged and shown in a message box that says what to do.
//
// For development and tests:
//   --pack <file>        the pack, when it is not <exe name>.pak beside the exe
//   --project <folder>   a project folder instead of a pack, as the editor has it
//   --user-dir <folder>  where the settings and logs go, instead of %LOCALAPPDATA%\<Game>
//   --game-log <file>    the game's state as text, 20 lines a second, as the editor writes it
//   --perf-log <file>    timings when the program ends; with --perf-run <seconds>, Play starts by itself, untouched, and
//                        the program ends after that long
//   --perf-ticks <n>     with --perf-run: the program ends once the game has run n ticks; the seconds are then the most
//                        it may take (Milestone 12, slice 0)
//   --hidden             with --perf-run: the run in a window that is never shown and never takes the focus, at
//                        1920 x 1080 with vsync off, whatever the game or the person set (Milestone 12, slice 0)
//   --time-pictures <t,..> with --perf-run: the game is played to each of these ticks, their frames are timed one by one
//                        (picture_timing.h), and the program ends; the results go to the perf log (Milestone 14)
//   --ui-map <file>      where the menus' buttons are, for real-input runs
//   --capture-dir <dir>  F12 saves the frame as the GPU drew it, capture-<n>.ppm: a screen capture cannot see a
//                        fullscreen window that bypasses the desktop's compositor
//   --no-dialogs         an error that stops the game goes to the log and stderr only
//   --interaction-proof  plays the interaction proof from interaction-proof\ beside the exe, at once and with its hints on the
//                        screen (Milestone 14, slice 2c; interaction_proof.h); with --headless too
//
// Headless (Milestone 10, docs/PLAYER.md): --headless [<project folder or .pak>] plays the game with no window for
// --ticks fixed ticks, with --input's actions, and writes its state as JSON lines to --state (or stdout); --capture
// draws one tick into a window that is never shown and saves it as a PNG. Errors go to stderr, never a dialog, and
// the exit code is not 0.
//
// Script tests (Milestone 14, docs/SCRIPT_TESTS.md): --test [<project folder>] runs the project's tests the same way, those
// --only names or all, says what failed on stdout and with --results as JSON. Exit code 0 when every test passed, 1 when
// one failed, 2 when a test has a mistake in it or could not be run.
#include <engine/player/game_hud.h>
#include <engine/player/page_picture.h>
#include <engine/player/game_input.h>
#include <engine/player/headless.h>
#include <engine/player/interaction_proof.h>
#include <engine/player/log_file.h>
#include <engine/player/picture_timing.h>
#include <engine/player/player_game.h>
#include <engine/player/run_logs.h>
#include <engine/player/script_test.h>
#include <engine/player/ui_map.h>
#include <engine/player/user_settings.h>
#include <engine/remote/png.h>
#include <engine/renderer/DesktopRenderer.hpp>
#define GLFW_EXPOSE_NATIVE_WIN32
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <fcntl.h>
#include <io.h>
#include <shellapi.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {
using namespace engine;
using namespace engine::player;
namespace fs = std::filesystem;

std::wstring wide(std::string_view text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
    std::wstring out(std::size_t(std::max(size, 0)), L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), out.data(), size);
    return out;
}
std::string narrow(std::wstring_view text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(std::size_t(std::max(size, 0)), '\0');
    if (size > 0) WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}
fs::path executable_path() {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
        if (length == 0) return {};
        if (length < buffer.size()) { buffer.resize(length); return fs::path(buffer); }
        buffer.resize(buffer.size() * 2);
    }
}

struct Arguments {
    fs::path pack, project, user_dir, game_log, perf_log, ui_map, capture_dir;
    double perf_run_seconds = 0;
    bool no_dialogs = false, hidden = false, interaction_proof = false;
    // Script tests (Milestone 14).
    bool test = false;
    std::vector<std::string> only;
    fs::path results;
    // Headless (Milestone 10).
    bool headless = false, capture_ui = false, capture_touch = false;
    std::uint64_t capture_width = 1024, capture_height = 576; // The headless frames' 16:9.
    std::string scene;
    fs::path input, state, capture;
    std::uint64_t ticks = 600, state_every = 0, capture_tick = 0;
    std::uint64_t perf_ticks = 0; // 0: a timed run ends by its seconds alone.
    std::vector<std::uint64_t> time_pictures;
};
constexpr const char *usage =
    "Usage: <game> [--pack <file> | --project <folder>] [--user-dir <folder>] [--game-log <file>] [--perf-log <file>] [--perf-run <seconds> [--perf-ticks <n> | --time-pictures <tick,...>] [--hidden]] [--ui-map <file>] [--capture-dir <folder>] [--no-dialogs] [--interaction-proof]\n"
    "       <game> --headless [<project folder or .pak>] [--scene <file>] [--ticks <n>] [--input <file>] [--state <file.json>] [--state-every <n>] [--capture <file.png> [--capture-tick <n>] [--capture-size <width>x<height>] [--capture-ui | --capture-touch]] [--user-dir <folder>]\n"
    "       <game> --test [<project folder>] [--only <test file or name>]... [--results <file.json>]";
// A whole number from 1 to `most`, or nothing.
std::optional<std::uint64_t> count_argument(const wchar_t *text, std::uint64_t most) {
    if (!text || !std::iswdigit(text[0])) return std::nullopt;
    wchar_t *end = nullptr;
    const auto value = std::wcstoull(text, &end, 10);
    if (*end != L'\0' || value == 0 || value > most) return std::nullopt;
    return value;
}
Result<Arguments> parse_arguments(int argc, wchar_t **argv) {
    Arguments a;
    constexpr std::uint64_t most_ticks = 10'000'000; // Nearly two days of play: a typo, not a test.
    bool ticks_given = false, headless_only = false, sized = false;
    // One game per run: a second --pack, --project or --headless <game> would otherwise replace the first unseen.
    const auto second_game = [&]() -> Result<Arguments> {
        return fail(ErrorCode::InvalidArgument, "A run plays one game: --pack, --project and the game after --headless are given once, and only one of them");
    };
    for (int i = 1; i < argc; ++i) {
        const std::wstring_view arg = argv[i];
        const bool more = i + 1 < argc;
        if ((arg == L"--pack" || arg == L"--project") && more && (!a.pack.empty() || !a.project.empty())) return second_game();
        const auto count = [&](const char *name, std::uint64_t most) -> Result<std::uint64_t> {
            headless_only = true;
            if (const auto n = more ? count_argument(argv[++i], most) : std::nullopt) return *n;
            return fail(ErrorCode::InvalidArgument, std::string(name) + " takes a whole number from 1 to " + std::to_string(most));
        };
        if (arg == L"--test") {
            a.test = true;
            if (more && !std::wstring_view(argv[i + 1]).starts_with(L"--")) {
                if (!a.pack.empty() || !a.project.empty()) return second_game();
                a.project = argv[++i];
            }
        } else if (arg == L"--only" && more) a.only.push_back(narrow(argv[++i]));
        else if (arg == L"--results" && more) a.results = argv[++i];
        else if (arg == L"--headless") {
            a.headless = true;
            // The game may follow: a project folder, or a pack.
            if (more && !std::wstring_view(argv[i + 1]).starts_with(L"--")) {
                if (!a.pack.empty() || !a.project.empty()) return second_game();
                const fs::path game = argv[++i];
                std::error_code ec;
                if (fs::is_directory(game, ec)) a.project = game;
                else a.pack = game;
            }
        } else if (arg == L"--scene" && more) { a.scene = narrow(argv[++i]); headless_only = true; }
        else if (arg == L"--input" && more) { a.input = argv[++i]; headless_only = true; }
        else if (arg == L"--state" && more) { a.state = argv[++i]; headless_only = true; }
        else if (arg == L"--capture" && more) { a.capture = argv[++i]; headless_only = true; }
        else if (arg == L"--ticks") {
            auto n = count("--ticks", most_ticks);
            if (!n) return n.error();
            a.ticks = n.value();
            ticks_given = true;
        } else if (arg == L"--state-every") {
            auto n = count("--state-every", most_ticks);
            if (!n) return n.error();
            a.state_every = n.value();
        } else if (arg == L"--capture-tick") {
            auto n = count("--capture-tick", most_ticks);
            if (!n) return n.error();
            a.capture_tick = n.value();
        } else if (arg == L"--capture-ui") {
            a.capture_ui = true;
            headless_only = true;
        } else if (arg == L"--capture-touch") {
            a.capture_touch = true;
            headless_only = true;
        } else if (arg == L"--capture-size") {
            headless_only = true;
            const std::wstring size = more ? argv[++i] : L"";
            const auto by = size.find(L'x');
            const auto width = by == std::wstring::npos ? std::nullopt : count_argument(size.substr(0, by).c_str(), 4096), height = by == std::wstring::npos ? std::nullopt : count_argument(size.substr(by + 1).c_str(), 4096);
            if (!width || !height || *width < 160 || *height < 90) return fail(ErrorCode::InvalidArgument, "--capture-size takes a width and a height, from 160x90 to 4096x4096: --capture-size 1280x720");
            a.capture_width = *width;
            a.capture_height = *height;
            sized = true;
        }
        else if (arg == L"--pack" && more) a.pack = argv[++i];
        else if (arg == L"--project" && more) a.project = argv[++i];
        else if (arg == L"--user-dir" && more) a.user_dir = argv[++i];
        else if (arg == L"--game-log" && more) a.game_log = argv[++i];
        else if (arg == L"--perf-log" && more) a.perf_log = argv[++i];
        else if (arg == L"--ui-map" && more) a.ui_map = argv[++i];
        else if (arg == L"--capture-dir" && more) a.capture_dir = argv[++i];
        else if (arg == L"--perf-run" && more) {
            a.perf_run_seconds = std::wcstod(argv[++i], nullptr);
            if (!(a.perf_run_seconds > 0 && a.perf_run_seconds <= 3600)) return fail(ErrorCode::InvalidArgument, "--perf-run takes seconds, above 0 and at most 3600");
        } else if (arg == L"--perf-ticks" && more) {
            const auto asked = count_argument(argv[++i], most_ticks);
            if (!asked) return fail(ErrorCode::InvalidArgument, "--perf-ticks takes a whole number from 1 to " + std::to_string(most_ticks));
            a.perf_ticks = *asked;
        } else if (arg == L"--time-pictures") {
            auto ticks = runtime::parse_timed_ticks(more ? narrow(argv[++i]) : std::string());
            if (!ticks) return fail(ErrorCode::InvalidArgument, "--time-pictures: " + ticks.error().message);
            a.time_pictures = std::move(ticks.value());
        } else if (arg == L"--no-dialogs") a.no_dialogs = true;
        else if (arg == L"--hidden") a.hidden = true;
        else if (arg == L"--interaction-proof") a.interaction_proof = true;
        else return fail(ErrorCode::InvalidArgument, std::string("Unknown argument '") + narrow(arg) + "'. " + usage);
    }
    if (a.test) {
        const bool other = a.headless || headless_only || a.interaction_proof || a.hidden || a.perf_run_seconds > 0 || a.perf_ticks || !a.time_pictures.empty() || !a.user_dir.empty() ||
                           !a.game_log.empty() || !a.perf_log.empty() || !a.ui_map.empty() || !a.capture_dir.empty();
        if (other) return fail(ErrorCode::InvalidArgument, "--test takes only a project folder, --only and --results: a test's file says its scene, its input and how long it is played");
        if (!a.pack.empty()) return fail(ErrorCode::InvalidArgument, "--test needs a project's folder: a packed game holds no tests");
        std::error_code ec;
        if (a.project.empty()) a.project = L".";
        if (!fs::is_directory(a.project, ec)) return fail(ErrorCode::InvalidArgument, "--test needs a project's folder, and " + path_text(a.project) + " is not one");
        return a;
    }
    if (!a.only.empty() || !a.results.empty()) return fail(ErrorCode::InvalidArgument, "--only and --results need --test");
    if (a.interaction_proof && (!a.pack.empty() || !a.project.empty())) return second_game();
    if (a.perf_run_seconds > 0 && a.perf_log.empty()) return fail(ErrorCode::InvalidArgument, "--perf-run needs --perf-log");
    if (a.perf_ticks && !(a.perf_run_seconds > 0)) return fail(ErrorCode::InvalidArgument, "--perf-ticks needs --perf-run");
    if (!a.time_pictures.empty() && (!(a.perf_run_seconds > 0) || a.perf_ticks))
        return fail(ErrorCode::InvalidArgument, "--time-pictures needs --perf-run, and takes no --perf-ticks: it ends when the pictures are timed");
    if (a.hidden && !(a.perf_run_seconds > 0)) return fail(ErrorCode::InvalidArgument, "--hidden is for a timed run: it needs --perf-run and --perf-log");
    if (headless_only && !a.headless) return fail(ErrorCode::InvalidArgument, "--scene, --ticks, --input, --state, --state-every, --capture, --capture-tick, --capture-size, --capture-ui and --capture-touch need --headless");
    if (a.headless) {
        if (!a.game_log.empty() || !a.perf_log.empty() || !a.ui_map.empty() || !a.capture_dir.empty())
            return fail(ErrorCode::InvalidArgument, "--headless writes its state with --state; --game-log, --perf-log, --perf-run, --ui-map and --capture-dir need a window");
        if (a.capture_tick && a.capture.empty()) return fail(ErrorCode::InvalidArgument, "--capture-tick needs --capture <file.png>");
        if ((a.capture_ui || a.capture_touch || sized) && a.capture.empty()) return fail(ErrorCode::InvalidArgument, "--capture-ui, --capture-touch and --capture-size need --capture <file.png>");
        if (a.capture_ui && a.capture_touch) return fail(ErrorCode::InvalidArgument, "--capture-ui draws the screen of a PC and --capture-touch a phone's: give one of them");
        if (!a.capture.empty() && !a.capture_tick) a.capture_tick = a.ticks; // The last tick.
        if (a.capture_tick > a.ticks)
            return fail(ErrorCode::InvalidArgument, "--capture-tick " + std::to_string(a.capture_tick) + " is after the last tick, " + std::to_string(a.ticks) + (ticks_given ? "" : " (--ticks' default)"));
        if (a.state_every > a.ticks) return fail(ErrorCode::InvalidArgument, "--state-every is more than --ticks");
    } else {
        // The logs are tried before the window opens, so a run whose log cannot be kept fails at once, saying why, as the
        // editor's does (Milestone 12, fix F3); a file the try made is removed again.
        for (const auto &[option, file] : {std::pair{"--perf-log", &a.perf_log}, std::pair{"--game-log", &a.game_log}}) {
            if (file->empty()) continue;
            std::error_code ec;
            const bool existed = fs::exists(*file, ec);
            if (!std::ofstream(*file, std::ios::app))
                return fail(ErrorCode::InvalidArgument, std::string(option) + " cannot write " + path_text(*file) + ": its folder does not exist or cannot be written");
            if (!existed) fs::remove(*file, ec);
        }
    }
    return a;
}

// The size a hidden timed run draws at: the 1080p the milestone's targets are judged at.
constexpr int hidden_width = 1920, hidden_height = 1080;

// The window and ImGui, torn down in reverse.
struct Host {
    GLFWwindow *window = nullptr;
    bool glfw = false, imgui = false, backend = false;
    ImGuiStyle base_style;
    float font_scale = 1, ui_scale = 0;
    ~Host() {
        if (backend) ImGui_ImplGlfw_Shutdown();
        if (imgui) ImGui::DestroyContext();
        if (window) glfwDestroyWindow(window);
        if (glfw) glfwTerminate();
    }
};
GLFWmonitor *monitor_of(GLFWwindow *window) {
    if (GLFWmonitor *full = glfwGetWindowMonitor(window)) return full;
    int x = 0, y = 0, width = 0, height = 0;
    glfwGetWindowPos(window, &x, &y);
    glfwGetWindowSize(window, &width, &height);
    int count = 0;
    GLFWmonitor **monitors = glfwGetMonitors(&count);
    for (int i = 0; i < count; ++i) {
        int mx = 0, my = 0;
        glfwGetMonitorPos(monitors[i], &mx, &my);
        const GLFWvidmode *mode = glfwGetVideoMode(monitors[i]);
        if (mode && x + width / 2 >= mx && x + width / 2 < mx + mode->width && y + height / 2 >= my && y + height / 2 < my + mode->height) return monitors[i];
    }
    return glfwGetPrimaryMonitor();
}
// Fullscreen at the screen's own resolution, so the display never changes mode; windowed, centered in its work area.
void apply_window_mode(GLFWwindow *window, const UserSettings &s) {
    GLFWmonitor *monitor = monitor_of(window);
    const GLFWvidmode *mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
    if (s.fullscreen && monitor && mode) {
        glfwSetWindowMonitor(window, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
        return;
    }
    int area_x = 0, area_y = 0, area_width = s.width, area_height = s.height;
    if (monitor) glfwGetMonitorWorkarea(monitor, &area_x, &area_y, &area_width, &area_height);
    glfwSetWindowMonitor(window, nullptr, area_x + std::max(area_width - s.width, 0) / 2, area_y + std::max(area_height - s.height, 0) / 2, s.width, s.height, GLFW_DONT_CARE);
}

const char *choice_id(Choice c) {
    switch (c) {
    case Choice::Play: return "Play";
    case Choice::Settings: return "Settings";
    case Choice::Quit: return "Quit";
    case Choice::Resume: return "Resume";
    case Choice::Restart: return "Restart";
    case Choice::StartScreen: return "StartScreen";
    case Choice::Back: return "Back";
    }
    return "";
}
const char *screen_id(Screen s) {
    switch (s) {
    case Screen::Start: return "Start";
    case Screen::Playing: return "Playing";
    case Screen::Paused: return "Paused";
    case Screen::Ended: return "Ended";
    case Screen::Settings: return "Settings";
    }
    return "";
}

constexpr ImU32 white = IM_COL32(240, 244, 250, 255), dim = IM_COL32(190, 200, 215, 255);

// The game's own drawing over the view while it is played: its HUD and what can be done now. The window's and the captures'; with
// `touch` a phone's, whose buttons say what can be done.
void draw_play(ImDrawList *draw, const PlayerGame &game, ImVec2 origin, ImVec2 size, bool captured, bool gamepad, HudPage page, const gameplay::TouchControls *touch = nullptr) {
    const auto *g = game.game();
    if (!g) return;
    HudOptions hud;
    const std::string ready_title = hud_title(game.settings().name);
    hud.title = ready_title.c_str();
    hud.overlays = false;
    if (const auto *chooser = game.run().chooser(); chooser && !touch && game.screen() == Screen::Playing) {
        const InteractionHud with{game.input_bindings().get(), gamepad, target_on_screen(game, origin, size)};
        hud.list = chooser->offer().page ? draw_page(draw, origin, size, chooser->offer(), with, page) : draw_interactions(draw, origin, size, chooser->offer(), with);
    }
    if (const auto *chooser = game.run().chooser(); chooser && touch && game.screen() == Screen::Playing) {
        page.room = page_room(*touch, origin, size);
        hud.list = draw_page(draw, origin, size, chooser->offer(), {}, page);
    }
    auto state = g->hud();
    if (game.keys()) state.timed = false; // The proof has no clock, targets or shots, though its first person is the shooter's.
    (void)draw_game_hud(state, origin, size, captured, hud);
    if (touch) {
        if (game.screen() != Screen::Playing) return;
        draw_touch_controls(draw, *touch, {}, target_on_screen(game, origin, size));
        // The Android host's pause button is one of ImGui's; here a picture of it.
        const float u = touch->density(), s = gameplay::touch_pause_size * u, margin = gameplay::touch_pause_margin * u;
        const ImVec2 low{origin.x + size.x - margin - s, origin.y + margin};
        draw->AddRectFilled(low, {low.x + s, low.y + s}, IM_COL32(33, 59, 87, 235), 6 * u);
        hud_centered(draw, {low.x + s / 2, low.y + s / 2}, 13 * u, white, "II");
        return;
    }
    if (game.keys() && game.screen() == Screen::Playing) {
        const float unit = ImGui::GetFontSize() / 13;
        const std::string view = hud_key(*game.input_bindings(), "View", gamepad) + "  other view";
        hud_text(draw, {origin.x + 18 * unit, origin.y + size.y - 36 * unit}, 18 * unit, white, view.c_str());
    }
}

// The game's state as text for acceptance runs (--game-log): what the editor writes in Play, with the player's screen
// and settings in front of it.
struct StateLog {
    std::ofstream out;
    std::chrono::steady_clock::time_point last_line{}, last_bodies{};
    std::uint64_t errors_written = 0; // Script errors already given a script_error= line.
    void write(PlayerGame &game, const GameInput &input, const UserSettings &settings, int width, int height) {
        if (!out.is_open()) return;
        const auto now = std::chrono::steady_clock::now();
        if (now - last_line < std::chrono::milliseconds(50)) return;
        last_line = now;
        auto &run = game.run();
        out << "screen=" << to_string(game.screen()) << " state=" << (run.paused() ? "paused" : "playing") << " tick=" << run.ticks() << " entities=" << run.scene().size()
            << " runs=" << game.runs() << " captured=" << (input.captured ? 1 : 0) << " window=" << width << 'x' << height << " fullscreen=" << (settings.fullscreen ? 1 : 0)
            << " vsync=" << (settings.vsync ? 1 : 0) << " sensitivity=" << settings.mouse_sensitivity << " invert_y=" << (settings.invert_y ? 1 : 0);
        write_scene_field(out, game.scene_name());
        if (auto *g = game.game()) {
            write_game_fields(out, run.scene(), *g);
            // Where the camera looks, so a run can check the mouse's sensitivity and invert Y.
            if (const auto w = run.scene().world_transform(g->camera())) out << " look=" << -w->matrix[8] << ',' << -w->matrix[9] << ',' << -w->matrix[10];
        }
        const auto scripted = run.scripts() ? run.scripts()->runtime().instances() : std::vector<EntityId>{};
        write_script_fields(out, run.scene(), scripted, game.script_errors());
        out << '\n';
        write_script_errors(out, game.recent_script_errors(), game.script_errors(), errors_written);
        if (game.game() && now - last_bodies >= std::chrono::seconds(1)) {
            last_bodies = now;
            write_bodies(out, run.scene());
        }
        out.flush();
    }
};

// The player is a window program with no console of its own. Headless runs are command-line runs: one started from a
// console writes to that console, and one whose stdout and stderr are redirected (CTest, a pipe) keeps them.
void attach_console() {
    const auto usable = [](DWORD which) {
        const HANDLE h = GetStdHandle(which);
        return h != nullptr && h != INVALID_HANDLE_VALUE;
    };
    const bool out = usable(STD_OUTPUT_HANDLE), err = usable(STD_ERROR_HANDLE);
    if ((!out || !err) && AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE *reopened = nullptr;
        if (!out) (void)freopen_s(&reopened, "CONOUT$", "w", stdout);
        if (!err) (void)freopen_s(&reopened, "CONOUT$", "w", stderr);
    }
    // State lines end in LF on stdout as in a --state file, so both give the same bytes.
    if (const int fd = _fileno(stdout); fd >= 0) (void)_setmode(fd, _O_BINARY);
}

std::optional<std::string> read_text_file(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) return std::nullopt;
    return text;
}

// --capture: the tick's frame drawn into a window that is never shown and never takes the focus, read back from the
// renderer's own offscreen target, and saved as a PNG. With `ui`, what the player draws over the game as well; with `touch` what
// the Android host draws over it, on a screen 360 dp high, as most phones' are.
struct HeadlessCapture {
    unsigned capture_width = 1024, capture_height = 576;
    bool ui = false, touch = false;
    Host host;
    std::unique_ptr<renderer::DesktopRenderer> renderer;
    fs::path file;

    Result<void> start(const fs::path &exe_folder) {
        for (const auto name : renderer::material_files) {
            std::error_code ec;
            if (!fs::is_regular_file(exe_folder / "materials" / name, ec))
                return fail(ErrorCode::NotFound, "--capture needs the renderer's materials, and " + path_text(exe_folder / "materials") + " has no " + std::string(name));
        }
        glfwSetErrorCallback([](int code, const char *message) { std::fprintf(stderr, "GLFW %d: %s\n", code, message); });
        if (!glfwInit()) return fail(ErrorCode::Internal, "--capture: the window system could not start");
        host.glfw = true;
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);
        glfwWindowHint(GLFW_FOCUS_ON_SHOW, GLFW_FALSE);
        glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);
        glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
        host.window = glfwCreateWindow(int(capture_width), int(capture_height), "capture", nullptr, nullptr);
        if (!host.window) return fail(ErrorCode::Internal, "--capture: the hidden window could not be made");
        // The renderer's UI pass reads ImGui's fonts, so a context exists; only `ui` draws with it.
        ImGui::CreateContext();
        host.imgui = true;
        ImGui::GetIO().IniFilename = nullptr;
        try {
            renderer = std::make_unique<renderer::DesktopRenderer>(glfwGetWin32Window(host.window), exe_folder / "materials");
        } catch (const std::exception &e) {
            return fail(ErrorCode::Internal, std::string("--capture: the renderer could not start: ") + e.what() + ". It needs a driver with OpenGL 4.1");
        }
        renderer->set_vsync(false);
        renderer->resize_viewport(capture_width, capture_height);
        renderer->set_outline_width(2 * std::clamp(float(capture_height) / 900, 0.5f, 4.f));
        return {};
    }

    Result<void> capture(PlayerGame &game, const renderer::Frame &frame) {
        // Filament skips a frame while the GPU is behind, and lights the scene (IBL) over the first ones drawn: draw
        // until two more than the first are drawn, then read.
        int drawn = 0;
        ImDrawData *over = nullptr;
        if (ui || touch) { // As the window's loop draws it: the picture, then what is over it.
            auto &io = ImGui::GetIO();
            io.DisplaySize = {float(capture_width), float(capture_height)};
            const float density = float(capture_height) / 360;
            ImGui::GetStyle().FontScaleDpi = touch ? density : std::clamp(float(capture_height) / 900, 0.5f, 4.f);
            std::optional<gameplay::TouchControls> controls;
            if (touch) {
                controls.emplace(gameplay::effective_touch_layout(game.settings().touch, game.settings().input));
                controls->arrange(io.DisplaySize.x, io.DisplaySize.y, density);
                const auto *chooser = game.run().chooser();
                controls->show_offer(chooser ? &chooser->offer() : nullptr, game.run().scripts() != nullptr);
            }
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize(io.DisplaySize);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
            ImGui::Begin("##game", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
            ImGui::PopStyleVar(2);
            ImGui::Image(ImTextureRef(renderer->viewport_texture()), io.DisplaySize, {0, 1}, {1, 0});
            draw_play(ImGui::GetWindowDrawList(), game, {0, 0}, io.DisplaySize, true, false, page_picture(*renderer, game.content(), game.run().chooser()), controls ? &*controls : nullptr);
            ImGui::End();
            ImGui::Render();
            over = ImGui::GetDrawData();
        }
        for (int attempt = 0; attempt < 600 && drawn < 3; ++attempt) {
            glfwPollEvents();
            if (renderer->render(*frame, game.resources(), over, capture_width, capture_height)) ++drawn;
            else std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (drawn < 3) return fail(ErrorCode::Internal, "--capture: the renderer drew no frame");
        for (const auto &issue : renderer->take_issues()) std::fprintf(stderr, "Capture: %s\n", issue.c_str());
        std::vector<std::uint8_t> pixels;
        for (int attempt = 0; attempt < 600 && pixels.empty(); ++attempt) {
            pixels = ui || touch ? renderer->readback_with_ui(capture_width, capture_height) : renderer->readback_viewport();
            if (pixels.empty()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (pixels.empty()) return fail(ErrorCode::Internal, "--capture: the frame could not be read back");
        // The renderer's target is opaque; its alpha is what the passes left, so the PNG says opaque.
        for (std::size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 255;
        auto png = remote::encode_png(pixels, capture_width, capture_height);
        if (!png) return png.error();
        std::ofstream out(file, std::ios::binary);
        out.write(reinterpret_cast<const char *>(png.value().data()), std::streamsize(png.value().size()));
        if (!out.flush()) return fail(ErrorCode::Internal, "--capture: " + path_text(file) + " could not be written");
        return {};
    }
};

// --headless: the game played for a number of ticks with no window, as headless.h says.
int run_headless_player(const Arguments &args, const fs::path &exe, LogFile &log) {
    const auto failed = [&](const std::string &message) {
        log.write("error", message);
        std::fprintf(stderr, "%s\n", message.c_str());
        std::fflush(stderr);
        return 1;
    };
    auto files = !args.project.empty() ? open_game_folder(args.project) : open_game_pack(args.pack.empty() ? exe.parent_path() / (exe.stem().wstring() + L".pak") : args.pack);
    if (!files) return failed(files.error().message);
    // Only a --user-dir gets a log: a headless run leaves nothing in the person's own folders.
    if (!args.user_dir.empty()) log.open(args.user_dir, files.value().settings.name + " headless, from " + files.value().where);
    if (!args.scene.empty()) files.value().settings.start_scene = args.scene;

    HeadlessOptions options;
    options.ticks = args.ticks;
    options.state_every = args.state_every;
    if (!args.input.empty()) {
        const auto text = read_text_file(args.input);
        if (!text) return failed("The input file " + path_text(args.input) + " cannot be read");
        const auto &settings = files.value().settings;
        auto parsed = InputScript::parse(*text, args.ticks, gameplay::effective_bindings(settings.input),
                                         std::make_shared<const gameplay::TouchLayout>(gameplay::effective_touch_layout(settings.touch, settings.input)));
        if (!parsed) return failed(path_text(args.input) + ": " + parsed.error().message);
        options.input = std::move(parsed.value());
    }

    std::ofstream state_file;
    if (!args.state.empty()) {
        state_file.open(args.state, std::ios::binary | std::ios::trunc);
        if (!state_file) return failed("The state file " + path_text(args.state) + " cannot be written");
    } else if (const int out = _fileno(stdout); out >= 0) {
        // The state goes to stdout, and nothing else may: what libraries print there (Filament's banner) goes to
        // stderr from here, and the state to stdout's own handle, kept aside.
        std::fflush(stdout);
        const int kept = _dup(out);
        FILE *state_out = kept >= 0 ? _fdopen(kept, "wb") : nullptr;
        if (!state_out) return failed("stdout cannot be written");
        if (const int err = _fileno(stderr); err >= 0) (void)_dup2(err, out);
        state_file = std::ofstream(state_out); // MSVC's own constructor; the FILE stays open until the program ends.
    }
    std::ostream &state = state_file.is_open() ? static_cast<std::ostream &>(state_file) : std::cout;

    options.aspect = double(args.capture_width) / double(args.capture_height);
    const auto pack = files.value(); // For textures_problem(); the game takes the other.
    auto opened = PlayerGame::open(std::move(files.value()), false, args.interaction_proof ? std::make_shared<ProofKeys>() : nullptr);
    if (!opened) return failed(opened.error().message);
    auto &game = *opened.value();

    HeadlessCapture capture;
    capture.capture_width = unsigned(args.capture_width);
    capture.capture_height = unsigned(args.capture_height);
    capture.ui = args.capture_ui;
    capture.touch = args.capture_touch;
    if (!args.capture.empty()) {
        if (auto started = capture.start(exe.parent_path()); !started) return failed(started.error().message);
        if (const auto problem = textures_problem(pack, capture.renderer->texture_formats()); !problem.empty()) return failed("--capture: " + problem);
        capture.file = args.capture;
        if (const auto &c = game.settings().highlight) capture.renderer->set_outline_color(float((*c)[0]), float((*c)[1]), float((*c)[2]));
        if (args.capture_touch) game.set_highlight(false); // As the Android host.
        options.capture_tick = args.capture_tick;
        options.capture = [&](PlayerGame &g, const renderer::Frame &frame) { return capture.capture(g, frame); };
    }
    options.message = [&](const std::string &m) {
        log.write("game", m);
        std::fprintf(stderr, "%s\n", m.c_str());
    };

    // What is about a line of the input file names the file.
    if (auto ran = run_headless(game, options, state); !ran)
        return failed((ran.error().message.starts_with("line ") ? path_text(args.input) + ": " : std::string()) + ran.error().message);
    log.write("stop", "The headless run ended after " + std::to_string(args.ticks) + " ticks");
    std::fflush(stderr);
    return 0;
}

// --test: the project's script tests, as script_test.h says.
int run_test_player(const Arguments &args) {
    const auto failed = [](const std::string &message) {
        std::fprintf(stderr, "%s\n", message.c_str());
        std::fflush(stderr);
        return 2;
    };
    // The project is opened once first, so that what is wrong with it is said once and not for each test.
    if (const auto files = open_game_folder(args.project); !files) return failed(files.error().message);
    const auto tests = find_script_tests(args.project, args.only);
    if (!tests) return failed(tests.error().message);
    if (tests.value().empty()) return failed("The project " + path_text(args.project) + " has no tests: they are its Tests/*.test files (docs/SCRIPT_TESTS.md)");
    std::vector<TestResult> results;
    TestCounts counts;
    for (const auto &test : tests.value()) {
        results.push_back(run_script_test(args.project, test));
        counts.add(results.back());
        std::printf("%s\n", result_text(results.back()).c_str());
        std::fflush(stdout);
    }
    std::printf("%s\n", counts.text().c_str());
    std::fflush(stdout);
    if (!args.results.empty()) {
        std::ofstream out(args.results, std::ios::binary | std::ios::trunc);
        out << remote::to_json(results_json(results)) << '\n';
        if (!out.flush()) return failed("The results file " + path_text(args.results) + " cannot be written");
    }
    return counts.errors ? 2 : counts.failed ? 1 : 0;
}

int run_player(int argc, wchar_t **argv) {
    const auto program_start = std::chrono::steady_clock::now();
    const fs::path exe = executable_path();
    const fs::path exe_folder = exe.parent_path();
    const std::string exe_name = path_text(exe.stem());
    LogFile log;
    bool dialogs = true;
    std::string title = exe_name;
    // An error that stops the game: logged, written to stderr, and shown.
    const auto fatal = [&](const std::string &message) {
        log.write("error", message);
        std::fprintf(stderr, "%s\n", message.c_str());
        if (dialogs) {
            std::string text = message;
            if (log.is_open()) text += "\n\nThe log is " + path_text(log.file());
            MessageBoxW(nullptr, wide(text).c_str(), wide(title).c_str(), MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
        }
        return 1;
    };
    const auto open_log = [&](const fs::path &folder, const std::string &line) {
        if (!folder.empty() && !log.is_open()) log.open(folder, line);
    };
    // A headless run never shows a dialog, even for arguments it cannot read. Nor does a run asked for none, or one
    // given a headless switch by mistake: both come from scripts and tests, where a dialog would sit on someone's
    // screen and hold the run until it is clicked. A hidden run shows nothing at all.
    const auto given = [&](std::initializer_list<std::wstring_view> names) {
        return std::any_of(argv + 1, argv + argc, [&](const wchar_t *arg) { return std::ranges::find(names, std::wstring_view(arg)) != names.end(); });
    };
    if (given({L"--headless", L"--test"})) attach_console();
    if (given({L"--headless", L"--test", L"--only", L"--results", L"--no-dialogs", L"--hidden", L"--scene", L"--ticks", L"--input", L"--state", L"--state-every", L"--capture", L"--capture-tick", L"--capture-size", L"--capture-ui", L"--capture-touch"})) dialogs = false;

    auto parsed = parse_arguments(argc, argv);
    if (!parsed) return fatal(parsed.error().message) + (given({L"--test"}) ? 1 : 0); // 2: not a failed test.
    Arguments args = parsed.value();
    if (args.test) return run_test_player(args);
    if (args.interaction_proof) args.project = exe_folder / interaction_proof_folder;
    if (args.headless) return run_headless_player(args, exe, log);
    dialogs = dialogs && !args.no_dialogs;
    if (args.hidden) {
        // Run by scripts on a desktop someone is using: a crash or an abort must not put up a dialog either.
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    }

    // The game's files: its pack, or a project folder.
    auto files = !args.project.empty() ? open_game_folder(args.project) : open_game_pack(args.pack.empty() ? exe_folder / (exe.stem().wstring() + L".pak") : args.pack);
    if (!files) {
        auto early = !args.user_dir.empty() ? Result<fs::path>(args.user_dir) : default_user_folder(exe_name);
        if (early && (!args.hidden || !args.user_dir.empty())) open_log(early.value(), exe_name + " could not start");
        return fatal(files.error().message);
    }
    const auto &project = files.value().settings;
    title = project.name;
    // A hidden run neither reads the person's settings nor leaves anything in their folders: only a --user-dir gets a log.
    auto user_folder = !args.user_dir.empty() ? Result<fs::path>(args.user_dir)
                       : args.hidden          ? Result<fs::path>(fail(ErrorCode::NotFound, "A hidden run without --user-dir keeps no log"))
                                              : default_user_folder(project.name);
    open_log(user_folder ? user_folder.value() : fs::path{}, project.name + " " + project.version + ", from " + files.value().where);
    if (!user_folder && !args.hidden) log.write("warning", user_folder.error().message + "; settings will not be kept");

    // The person's settings over the game's own.
    std::vector<std::string> problems;
    UserSettings settings = user_folder && !args.hidden ? load_user_settings(user_folder.value(), default_user_settings(project), &problems) : default_user_settings(project);
    for (const auto &p : problems) log.write("warning", "settings.ini: " + p);
    if (args.hidden) {
        settings.width = hidden_width;
        settings.height = hidden_height;
        settings.fullscreen = false;
        settings.vsync = false;
    }
    const auto save_settings = [&] {
        if (!user_folder || args.hidden) return;
        if (const auto saved = save_user_settings(user_folder.value(), settings); !saved) log.write("warning", saved.error().message);
    };

    for (const auto name : renderer::material_files) {
        std::error_code ec;
        if (!fs::is_regular_file(exe_folder / "materials" / name, ec))
            return fatal("The game's materials folder (" + path_text(exe_folder / "materials") + ") has no " + std::string(name) + ". Copy the whole folder the game came in.");
    }

    const auto pack = files.value(); // For textures_problem(); the game takes the other.
    // In steps: the window shows a loading screen meanwhile.
    auto opened = PlayerGame::open(std::move(files.value()), !args.perf_log.empty(), // What scripts cost goes in the perf log alone.
                                   args.interaction_proof ? std::make_shared<ProofKeys>() : nullptr, Loading::InSteps);
    if (!opened) return fatal(opened.error().message);
    auto &game = *opened.value();
    for (const auto &m : game.take_messages()) log.write("game", m);

    Host host;
    glfwSetErrorCallback([](int code, const char *message) { std::fprintf(stderr, "GLFW %d: %s\n", code, message); });
    if (!glfwInit()) return fatal("The game's window system could not start. Restart Windows and try again.");
    host.glfw = true;
    // Filament draws with OpenGL 4.1: ask for such a context first, so a machine without one is told so plainly.
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    if (GLFWwindow *probe = glfwCreateWindow(16, 16, "OpenGL", nullptr, nullptr)) glfwDestroyWindow(probe);
    else return fatal("This game needs a graphics card and driver with OpenGL 4.1 or later, and none was found. Update the graphics driver, then start the game again.");
    glfwDefaultWindowHints();
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE); // The size is the Settings screen's choice.
    // A timed run has nobody at the controls, so it leaves the keyboard with whatever has it.
    const bool automated = args.perf_run_seconds > 0;
    if (automated) glfwWindowHint(GLFW_FOCUS_ON_SHOW, GLFW_FALSE);
    if (args.hidden) {
        // No frame either: Windows keeps a framed window within the screen, and this one is 1920 x 1080 on any screen.
        glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);
        glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
    }
    host.window = glfwCreateWindow(settings.width, settings.height, project.name.c_str(), nullptr, nullptr);
    if (!host.window) return fatal("The game's window could not be made.");
    if (!args.hidden) {
        apply_window_mode(host.window, settings);
        glfwShowWindow(host.window);
        if (!automated) glfwFocusWindow(host.window);
    } else {
        int made_width = 0, made_height = 0;
        glfwGetFramebufferSize(host.window, &made_width, &made_height);
        if (made_width != hidden_width || made_height != hidden_height)
            return fatal("--hidden: the window came out " + std::to_string(made_width) + "x" + std::to_string(made_height) + ", not 1920x1080, so its times would not be 1080p's");
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    host.imgui = true;
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    auto &style = ImGui::GetStyle();
    style.WindowRounding = 0; style.FrameRounding = 4; style.FramePadding = {8, 6}; style.ItemSpacing = {10, 10};
    style.Colors[ImGuiCol_Button] = {0.13f, 0.23f, 0.34f, 0.92f};
    style.Colors[ImGuiCol_ButtonHovered] = {0.20f, 0.36f, 0.52f, 1};
    style.Colors[ImGuiCol_ButtonActive] = {0.26f, 0.45f, 0.64f, 1};
    style.Colors[ImGuiCol_FrameBg] = {0.10f, 0.13f, 0.18f, 0.95f};
    host.base_style = style;
    // The font is built once, for the largest screen the game opens on; the UI follows the window's height from there.
    {
        const GLFWvidmode *mode = glfwGetVideoMode(monitor_of(host.window));
        host.font_scale = std::max(1.f, mode ? float(mode->height) / 900 : 1.f);
        ImFontConfig font;
        font.SizePixels = 13 * host.font_scale;
        if (host.font_scale > 1) io.Fonts->AddFontDefaultVector(&font); else io.Fonts->AddFontDefaultBitmap(&font);
    }
    host.backend = ImGui_ImplGlfw_InitForOther(host.window, true);
    if (!host.backend) return fatal("The game's input could not start.");

    std::unique_ptr<renderer::DesktopRenderer> renderer;
    try {
        renderer = std::make_unique<renderer::DesktopRenderer>(glfwGetWin32Window(host.window), exe_folder / "materials");
    } catch (const std::exception &e) {
        return fatal(std::string("The game's graphics could not start: ") + e.what() + ". Update the graphics driver, then start the game again.");
    }
    if (const auto problem = textures_problem(pack, renderer->texture_formats()); !problem.empty()) return fatal(problem);
    renderer->set_vsync(settings.vsync);
    if (const auto &c = game.settings().highlight) renderer->set_outline_color(float((*c)[0]), float((*c)[1]), float((*c)[2]));
    GameInput input;
    input.sensitivity = settings.mouse_sensitivity;
    input.invert_y = settings.invert_y;
    input.use(game.input_bindings()); // The game's own actions and axes (Milestone 10).
    UiMap ui_map;
    ui_map.set_file(args.ui_map);
    StateLog state_log;
    if (!args.game_log.empty()) state_log.out.open(args.game_log);
    PerformanceLog performance;
    LoadingLog loading_log(program_start);
    game.set_preparer([&](const renderer::Frame &frame, const renderer::ResourceRegistry &registry, std::chrono::nanoseconds budget) { return renderer->prepare(*frame, registry, budget); });
    PictureTiming timing({.ticks = args.time_pictures});
    std::size_t picture_width = 0, picture_height = 0; // What the pictures were timed at.
    std::optional<std::chrono::steady_clock::time_point> perf_run_start;
    bool ended_by_ticks = false;
    std::uint64_t rendered = 0;
    std::string last_frame_error;
    int captures = 0;
    bool loading_captured = false;
    // F12 asked for a capture: kept until a frame is drawn, as Filament skips frames while the GPU catches up, as it
    // does just after the window changes to fullscreen.
    bool capture_asked = false;
    auto last = std::chrono::steady_clock::now();
    log.write("info", "Window " + std::to_string(settings.width) + "x" + std::to_string(settings.height) + (args.hidden ? ", hidden" : settings.fullscreen ? ", fullscreen" : ", windowed") +
                          (settings.vsync ? ", vsync on" : ", vsync off"));

    bool press_play = args.interaction_proof; // No menu to click through: the proof is the room.
    while (!game.quit()) {
        glfwPollEvents();
        if (glfwWindowShouldClose(host.window)) break; // The settings are saved as they change, so closing loses nothing.
        const auto now = std::chrono::steady_clock::now();
        const auto elapsed = now - last;
        last = now;
        const bool focused = glfwGetWindowAttrib(host.window, GLFW_FOCUSED) != 0;
        // Nobody is at the controls in a timed run, so it neither pauses nor takes the mouse.
        if (!automated) {
            if (!focused) game.focus_lost();
            if (game.wants_mouse() && !input.captured && focused) input.capture(host.window);
            if (!game.wants_mouse() && input.captured) input.release(host.window);
        }
        if (automated) {
            if (!perf_run_start && rendered >= 120) { // Two seconds in: the scene's models and textures are on the GPU.
                // A run of its own, not the one behind the start screen, so the log has the run's first frames.
                if (const auto played = game.play_afresh(); !played) return fatal("--perf-run could not start the game: " + played.error().message);
                const auto startup = performance.startup;
                performance = PerformanceLog{};
                performance.startup = startup;
                performance.play_start = game.run_start_time();
                game.reset_frame_timing();
                perf_run_start = std::chrono::steady_clock::now();
            } else if (perf_run_start && args.perf_ticks && game.timing().ticks >= args.perf_ticks) {
                ended_by_ticks = true;
                break;
            } else if (timing.measuring()) { // The run ends when they are all timed, whatever its seconds.
            } else if (perf_run_start && !args.time_pictures.empty() && timing.done()) {
                break;
            } else if (perf_run_start && now - *perf_run_start >= std::chrono::duration<double>(args.perf_run_seconds)) break;
        }
        if (input.captured) {
            const auto frame_input = input.feed(host.window, game.game(), std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed));
            game.set_input(frame_input);
        }
        const auto update_start = std::chrono::steady_clock::now();
        const auto scripts_before = game.timing().scripts;
        if (!timing.measuring()) game.update(elapsed);
        const auto update_took = std::chrono::steady_clock::now() - update_start;
        const auto scripts_took = game.timing().scripts - scripts_before;
        if (auto *g = game.game()) g->update_view();
        for (const auto &m : game.take_messages()) log.write("game", m);
        for (const auto &load : game.take_load_reports()) log.write("info", load_text(load));
        if (!game.load_failure().empty()) return fatal(game.load_failure());
        const bool loading = game.loading();
        if (press_play && !loading) {
            press_play = false;
            (void)game.choose(Choice::Play);
        }

        int width = 0, height = 0;
        glfwGetFramebufferSize(host.window, &width, &height);
        if (width <= 0 || height <= 0) { glfwWaitEventsTimeout(0.05); continue; } // Minimized.
        if (const float scale = std::clamp(float(height) / 900, 0.5f, 4.f); scale != host.ui_scale) {
            host.ui_scale = scale;
            style = host.base_style;
            style.ScaleAllSizes(scale);
            style.FontScaleDpi = scale / host.font_scale;
            renderer->set_outline_width(2 * scale);
        }
        state_log.write(game, input, settings, width, height);

        const auto build_start = std::chrono::steady_clock::now();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ui_map.begin_frame();
        const bool popup_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        if (!args.capture_dir.empty() && ImGui::IsKeyPressed(ImGuiKey_F12, false)) capture_asked = true;
        if (!popup_open && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) game.escape();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
        ImGui::Begin("##game", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                            ImGuiWindowFlags_NoBackground);
        ImGui::PopStyleVar(2);
        const ImVec2 origin = ImGui::GetCursorScreenPos(), size = io.DisplaySize;
        renderer->resize_viewport(unsigned(width), unsigned(height));
        ImGui::Image(ImTextureRef(renderer->viewport_texture()), size, {0, 1}, {1, 0});
        auto *draw = ImGui::GetWindowDrawList();
        const float unit = ImGui::GetFontSize() / 13;
        const ImVec2 center{origin.x + size.x / 2, origin.y + size.y / 2};
        const Screen screen = game.screen();
        const bool loading_screen = game.loading_screen();
        if (loading_screen) hud_loading(draw, origin, size, unit, game.settings().name.c_str(), game.loading_fraction());
        else if (loading) {} // A moment: the last picture stays, with nothing to press over it.
        else if (screen != Screen::Start && screen != Screen::Settings) draw_play(draw, game, origin, size, input.captured, input.gamepad, page_picture(*renderer, game.content(), game.run().chooser()));
        // The menus: a dimmed scene, a title, and a column of buttons.
        std::optional<Choice> chosen;
        float y = center.y;
        const auto buttons = [&](float top) {
            y = top;
            const float width_px = 260 * unit, height_px = 42 * unit;
            ImGui::PushFont(nullptr, style.FontSizeBase * 1.45f);
            for (const auto c : game.choices()) {
                const std::string text = c == Choice::Restart && screen == Screen::Ended ? std::string("Play again") : std::string(to_string(c));
                ImGui::SetCursorScreenPos({center.x - width_px / 2, y});
                if (ImGui::Button(text.c_str(), {width_px, height_px})) chosen = c;
                ui_map.mark(std::string(screen_id(screen)) + "." + choice_id(c), ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
                y += height_px + 12 * unit;
            }
            ImGui::PopFont();
        };
        if (loading) {
        } else if (screen == Screen::Start) {
            draw->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, IM_COL32(6, 9, 14, 130));
            hud_centered(draw, {center.x, center.y - 150 * unit}, 64 * unit, white, game.settings().name.c_str(), size.x * 0.9f);
            buttons(center.y - 70 * unit);
            const std::string keys = hud_keys(*game.input_bindings(), input.gamepad);
            hud_centered(draw, {center.x, origin.y + size.y - 40 * unit}, 17 * unit, dim,
                         !args.interaction_proof && !keys.empty() ? keys.c_str()
                         : args.interaction_proof ? "W A S D walk   |   Mouse look   |   Shift faster   |   E use   |   Tab next   |   G put down   |   V other view   |   Esc pause"
                         : "W A S D move   |   Mouse look   |   Left mouse fire   |   Space jump   |   Shift sprint   |   R reload   |   E use   |   Esc pause", size.x * 0.94f);
            const std::string version = "Version " + game.settings().version;
            hud_text(draw, {origin.x + 16 * unit, origin.y + size.y - 28 * unit}, 14 * unit, dim, version.c_str());
        } else if (screen == Screen::Paused) {
            draw->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, IM_COL32(6, 9, 14, 160));
            hud_centered(draw, {center.x, center.y - 170 * unit}, 54 * unit, white, "PAUSED");
            buttons(center.y - 110 * unit);
            if (const std::string keys = hud_keys(*game.input_bindings(), input.gamepad, false); !keys.empty())
                hud_centered(draw, {center.x, origin.y + size.y - 40 * unit}, 17 * unit, dim, keys.c_str(), size.x * 0.94f);
        } else if (screen == Screen::Ended && game.game()) {
            draw->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, IM_COL32(6, 9, 14, 150));
            const auto ending = hud_ending(game.game()->hud());
            hud_centered(draw, {center.x, center.y - 140 * unit}, 54 * unit, ending.color, ending.title);
            hud_centered(draw, {center.x, center.y - 90 * unit}, 20 * unit, white, ending.detail.c_str(), size.x * 0.94f);
            buttons(center.y - 50 * unit);
            if (!popup_open && ImGui::IsKeyPressed(ImGuiKey_R, false)) chosen = Choice::Restart;
        } else if (screen == Screen::Settings) {
            draw->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, IM_COL32(6, 9, 14, 205));
            hud_centered(draw, {center.x, center.y - 200 * unit}, 44 * unit, white, "SETTINGS");
            const float panel = 620 * unit, label_width = 240 * unit;
            float row = center.y - 140 * unit;
            const UserSettings before = settings;
            ImGui::PushFont(nullptr, style.FontSizeBase * 1.3f); // Read from a sofa, not a desk.
            const auto label = [&](const char *text) {
                ImGui::SetCursorScreenPos({center.x - panel / 2, row + style.FramePadding.y});
                ImGui::TextUnformatted(text);
                ImGui::SetCursorScreenPos({center.x - panel / 2 + label_width, row});
                ImGui::SetNextItemWidth(panel - label_width);
            };
            const auto mark = [&](const char *name) { ui_map.mark(name, ImGui::GetItemRectMin(), ImGui::GetItemRectMax()); row += ImGui::GetFrameHeight() + 14 * unit; };
            const GLFWvidmode *mode = glfwGetVideoMode(monitor_of(host.window));
            const auto resolutions = offered_resolutions(mode ? mode->width : settings.width, mode ? mode->height : settings.height, {settings.width, settings.height});
            label("Resolution");
            const std::string current = std::to_string(settings.width) + " x " + std::to_string(settings.height) + (settings.fullscreen ? "  (windowed)" : "");
            if (ImGui::BeginCombo("##resolution", current.c_str())) {
                for (const auto &[w, h] : resolutions) {
                    const std::string item = std::to_string(w) + " x " + std::to_string(h);
                    if (ImGui::Selectable(item.c_str(), w == settings.width && h == settings.height)) { settings.width = w; settings.height = h; }
                    ui_map.mark("Settings.Resolution." + std::to_string(w) + "x" + std::to_string(h), ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
                }
                ImGui::EndCombo();
            }
            mark("Settings.Resolution");
            label("Fullscreen");
            ImGui::Checkbox("##fullscreen", &settings.fullscreen);
            mark("Settings.Fullscreen");
            label("Vsync");
            ImGui::Checkbox("##vsync", &settings.vsync);
            mark("Settings.VSync");
            label("Mouse sensitivity");
            float sensitivity = float(settings.mouse_sensitivity);
            if (ImGui::SliderFloat("##sensitivity", &sensitivity, float(min_sensitivity), float(max_sensitivity), "%.2f", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_Logarithmic))
                settings.mouse_sensitivity = std::clamp(double(sensitivity), min_sensitivity, max_sensitivity);
            mark("Settings.Sensitivity");
            label("Invert mouse Y");
            ImGui::Checkbox("##invert", &settings.invert_y);
            mark("Settings.InvertY");
            ImGui::PopFont();
            if (settings.fullscreen) hud_centered(draw, {center.x, row + 4 * unit}, 15 * unit, dim, "Fullscreen uses the screen's own resolution; Resolution sizes the window.", size.x * 0.94f);
            buttons(row + 40 * unit);
            if (!(settings == before)) {
                const bool window_changed = settings.fullscreen != before.fullscreen || (!settings.fullscreen && (settings.width != before.width || settings.height != before.height));
                if (window_changed) apply_window_mode(host.window, settings);
                if (settings.vsync != before.vsync) renderer->set_vsync(settings.vsync);
                input.sensitivity = settings.mouse_sensitivity;
                input.invert_y = settings.invert_y;
                save_settings();
                log.write("info", "Settings changed: " + std::to_string(settings.width) + "x" + std::to_string(settings.height) + (settings.fullscreen ? ", fullscreen" : ", windowed") +
                                      (settings.vsync ? ", vsync on" : ", vsync off") + ", sensitivity " + std::to_string(settings.mouse_sensitivity) +
                                      (settings.invert_y ? ", Y inverted" : ""));
            }
        }
        ImGui::End();
        if (chosen) {
            if (const auto done = game.choose(*chosen); !done) log.write("error", done.error().message);
            else if (*chosen == Choice::StartScreen || *chosen == Choice::Restart) log.write("info", std::string(to_string(*chosen)) + ": run " + std::to_string(game.runs()));
        }
        ImGui::Render();
        ui_map.flush();

        if (loading) { // The scene is not drawn until all of it is there; what is on the screen is the UI alone.
            const auto render_start = std::chrono::steady_clock::now();
            const bool drawn = renderer->render_ui(ImGui::GetDrawData(), unsigned(width), unsigned(height));
            // A hidden run with a --capture-dir keeps a picture of the loading screen half way, to look at.
            if (drawn && args.hidden && !args.capture_dir.empty() && !loading_captured && loading_screen && game.loading_fraction() >= 0.5) {
                loading_captured = true;
                std::error_code ec;
                fs::create_directories(args.capture_dir, ec);
                if (auto png = remote::encode_png(renderer->readback_ui(unsigned(width), unsigned(height)), unsigned(width), unsigned(height)); png) {
                    std::ofstream out(args.capture_dir / "loading.png", std::ios::binary);
                    out.write(reinterpret_cast<const char *>(png.value().data()), std::streamsize(png.value().size()));
                } else log.write("warning", "The loading screen could not be captured: " + png.error().message);
            }
            for (const auto &issue : renderer->take_issues()) log.write("warning", issue);
            if (drawn) loading_log.drawn(true);
            performance.loading(std::chrono::steady_clock::now() - render_start, update_took, render_start - build_start);
            if (!drawn) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        auto frame = game.frame(double(width) / double(height));
        if (!frame && frame.error().message != last_frame_error) {
            last_frame_error = frame.error().message;
            log.write("error", "The frame could not be drawn: " + last_frame_error);
        }
        if (frame && perf_run_start) timing.offer(frame.value(), game.timing().ticks);
        if (timing.measuring()) {
            picture_width = std::size_t(width); picture_height = std::size_t(height);
            timing.step([&](const renderer::FrameSnapshot &shot, renderer::PicturePart part, unsigned count) {
                return renderer->time_pictures(shot, game.resources(), ImGui::GetDrawData(), unsigned(width), unsigned(height), part, count);
            });
            if (timing.done()) renderer->end_timing();
            continue;
        }
        const auto render_start = std::chrono::steady_clock::now();
        const bool drawn = frame && renderer->render(*frame.value(), game.resources(), ImGui::GetDrawData(), unsigned(width), unsigned(height));
        // The proof's hidden run has nobody to press F12: it takes one picture, a second in. No other timed run does, as reading a
        // frame back would be in its times.
        if (args.interaction_proof && args.hidden && !args.capture_dir.empty() && perf_run_start && captures == 0 && game.timing().ticks >= 60) capture_asked = true;
        if (capture_asked && drawn) {
            capture_asked = false;
            const auto file = args.capture_dir / ("capture-" + std::to_string(++captures) + ".ppm");
            std::error_code ec;
            fs::create_directories(args.capture_dir, ec);
            try {
                renderer->capture(file, unsigned(width), unsigned(height));
                log.write("info", "Captured " + std::to_string(width) + "x" + std::to_string(height) + " to " + path_text(file));
            } catch (const std::exception &e) { log.write("warning", std::string("The capture failed: ") + e.what()); }
        }
        for (const auto &issue : renderer->take_issues()) log.write("warning", issue);
        if (drawn) {
            ++rendered;
            const bool counting = !loading_log.complete();
            loading_log.drawn(false);
            if (counting && loading_log.complete()) log.write("info", loading_log.text());
        }
        performance.rendered(drawn, std::chrono::steady_clock::now() - render_start, update_took, scripts_took, render_start - build_start, renderer->stats(),
                             game.run().physics().body_count(), game.run().animation().stats().animators);
        if (rendered == 1 && drawn && !perf_run_start) {
            performance.startup = std::chrono::steady_clock::now() - program_start;
            log.write("info", "First frame after " + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(performance.startup).count()) + " ms");
        }
        if (!drawn) std::this_thread::sleep_for(std::chrono::milliseconds(1)); // The GPU is behind: wait, do not spin.
    }
    input.release(host.window);
    if (!game.quit()) (void)game.choose(Choice::Quit); // Closed from the window: the scripts still hear on_stop.
    for (const auto &m : game.take_messages()) log.write("game", m);
    if (!args.perf_log.empty()) {
        if (!performance.write(args.perf_log, game.timing(), game.run().scripts() ? game.run().scripts()->runtime().instances().size() : 0, &game.frame_timing())) {
            log.write("error", "--perf-log could not be written to " + path_text(args.perf_log));
            return 1;
        }
        std::ofstream more(args.perf_log, std::ios::app);
        loading_log.write(more);
        int width = 0, height = 0;
        glfwGetFramebufferSize(host.window, &width, &height);
        more << "window " << width << 'x' << height << "\nhidden " << (args.hidden ? 1 : 0) << "\nvsync " << (settings.vsync ? 1 : 0) << '\n';
        if (args.perf_ticks) more << "perf_ticks_asked " << args.perf_ticks << "\nperf_run_ended_by " << (ended_by_ticks ? "ticks" : "seconds") << '\n';
        if (perf_run_start)
            more << "perf_run_s " << std::chrono::duration<double>(std::chrono::steady_clock::now() - *perf_run_start).count() << "\nphase "
                 << (game.game() ? gameplay::to_string(game.game()->phase()) : "none") << '\n';
        write_memory(more, count_memory(renderer->stats(), renderer->largest_assets(game.resources(), max_largest_assets), game.content()), renderer->texture_formats());
        if (!args.time_pictures.empty() && !timing.done()) more << "picture check: nothing was timed, the run ended before its last tick\n";
        if (timing.done() && !args.time_pictures.empty())
            for (const auto &line : timing.lines(std::to_string(picture_width) + "x" + std::to_string(picture_height), std::to_string(picture_width) + "x" + std::to_string(picture_height)))
                more << line << '\n';
        if (const auto scripts = game.script_costs()) write_script_costs(more, scripts->scene, scripts->costs, scripts->limits, scripts->memory);
        if (!args.time_pictures.empty() && !timing.done()) {
            const std::string problem = "--time-pictures: nothing was timed, the run ended at tick " + std::to_string(game.timing().ticks) + ", before its last frame to time, " +
                                        std::to_string(args.time_pictures.back()) + ". Give --perf-run more seconds";
            std::fprintf(stderr, "%s\n", problem.c_str());
            log.write("error", problem);
            return 1;
        }
    }
    log.write("stop", "The game ended normally");
    return 0;
}
} // namespace

int wmain(int argc, wchar_t **argv) {
    try {
        return run_player(argc, argv);
    } catch (const std::exception &e) {
        const std::string message = std::string("The game stopped because of an error: ") + e.what();
        std::fprintf(stderr, "%s\n", message.c_str());
        if (std::none_of(argv + 1, argv + argc, [](const wchar_t *arg) { return std::wstring_view(arg) == L"--no-dialogs" || std::wstring_view(arg) == L"--headless" || std::wstring_view(arg) == L"--test" || std::wstring_view(arg) == L"--hidden"; }))
            MessageBoxW(nullptr, wide(message).c_str(), L"Error", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
        return std::any_of(argv + 1, argv + argc, [](const wchar_t *arg) { return std::wstring_view(arg) == L"--test"; }) ? 2 : 1;
    }
}
