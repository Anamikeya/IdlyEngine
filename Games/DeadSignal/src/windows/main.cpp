// Dead Signal on Windows (Milestone 8, slice 4): a window with the keyboard and mouse, or bots with no window.
//
//   dead_signal [--project <folder> | --pack <file>] [--name <name>]
//               [--solo | --host | --join <address>] [--start-with <players>] [--seconds <s>]
//               [--capture <file.ppm> --capture-at <s>] [--log <file>] [--autopilot]
//   dead_signal --bots <n> --join <address> [--seconds <s>] [--log <file>]
//
// The game is "Dead Signal.pak" beside the program, or the project folder given. WASD moves, the mouse aims, the left
// button fires, Escape opens the menu. --solo, --host and --join press the title screen's buttons; --start-with starts
// a hosted run once that many have joined; --seconds quits after so long; --capture saves a frame as the GPU drew it.
// --autopilot has a bot play this window's player, and starts and restarts a solo run by itself.
// A window started with any of those does not take the keyboard from whatever has it. --bots plays <n> bots in this
// process, joined to a host, with no window: the 4-player test on one PC.
#include "app.h"
#include "arena_from_scene.h"
#include "bot.h"

#include <engine/net/gns_transport.h>
#include <engine/renderer/DesktopRenderer.hpp>

#define GLFW_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>

#include <windows.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace dead_signal;
using namespace std::chrono_literals;

namespace {

struct Args {
	fs::path project, pack, log, capture;
	std::string name = "PC", join;
	bool solo = false, host = false, autopilot = false;
	int bots = 0, start_with = 0;
	double seconds = 0, capture_at = 0;
};

std::string narrow(const std::wstring &w)
{
	if (w.empty()) {
		return {};
	}
	const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
	std::string s(static_cast<std::size_t>(n), '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
	return s;
}

std::optional<Args> parse(int argc, wchar_t **argv, std::string &error)
{
	Args a;
	for (int i = 1; i < argc; ++i) {
		const std::wstring arg = argv[i];
		const bool more = i + 1 < argc;
		if (arg == L"--project" && more) a.project = argv[++i];
		else if (arg == L"--pack" && more) a.pack = argv[++i];
		else if (arg == L"--log" && more) a.log = argv[++i];
		else if (arg == L"--capture" && more) a.capture = argv[++i];
		else if (arg == L"--capture-at" && more) a.capture_at = _wtof(argv[++i]);
		else if (arg == L"--name" && more) a.name = narrow(argv[++i]);
		else if (arg == L"--join" && more) a.join = narrow(argv[++i]);
		else if (arg == L"--solo") a.solo = true;
		else if (arg == L"--autopilot") a.autopilot = true;
		else if (arg == L"--host") a.host = true;
		else if (arg == L"--bots" && more) a.bots = _wtoi(argv[++i]);
		else if (arg == L"--start-with" && more) a.start_with = _wtoi(argv[++i]);
		else if (arg == L"--seconds" && more) a.seconds = _wtof(argv[++i]);
		else {
			error = "Unknown argument: " + narrow(arg);
			return std::nullopt;
		}
	}
	return a;
}

struct Log {
	std::ofstream file;
	void write(const std::string &line)
	{
		const auto t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
		char stamp[32];
		std::snprintf(stamp, sizeof stamp, "[%.3f] ", t);
		std::fprintf(stderr, "%s%s\n", stamp, line.c_str());
		if (file) {
			file << stamp << line << '\n';
			file.flush();
		}
	}
};

engine::net::NetResult<std::unique_ptr<engine::net::ITransport>> gns()
{
	auto t = engine::net::GnsTransport::create();
	if (!t) {
		return t.error();
	}
	return std::unique_ptr<engine::net::ITransport>(std::move(t).value());
}

engine::Result<engine::player::GameFiles> game_files(const Args &args, const fs::path &exe_folder)
{
	if (!args.project.empty()) {
		return engine::player::open_game_folder(args.project);
	}
	if (!args.pack.empty()) {
		return engine::player::open_game_pack(args.pack);
	}
	if (fs::exists(exe_folder / "Dead Signal.pak")) {
		return engine::player::open_game_pack(exe_folder / "Dead Signal.pak");
	}
	return engine::player::open_game_folder(DEAD_SIGNAL_PROJECT_DIR);
}

// --bots: n players joined to a host, playing as bots, with no window.
int run_bots(const Args &args, const fs::path &exe_folder, Log &log)
{
	auto files = game_files(args, exe_folder);
	if (!files) {
		log.write("error: " + files.error().message);
		return 1;
	}
	auto scene = engine::player::read_game_scene(*files.value().root, files.value().settings.start_scene);
	if (!scene) {
		log.write("error: " + scene.error().message);
		return 1;
	}
	const Arena arena = arena_from_scene(scene.value());
	struct Player {
		std::unique_ptr<Session> session;
		Bot bot;
		Session::Status last = Session::Status::Connecting;
	};
	std::vector<Player> players;
	std::string address = args.join;
	if (address.find(':') == std::string::npos) {
		address += ":" + std::to_string(default_port);
	}
	for (int i = 0; i < args.bots; ++i) {
		auto transport = gns();
		if (!transport) {
			log.write(std::string("error: the network could not start: ") + engine::net::to_string(transport.error()));
			return 1;
		}
		auto s = Session::join(arena, "Bot " + std::to_string(i + 1), std::move(transport).value(), address);
		if (!s) {
			log.write("error: cannot join " + address);
			return 1;
		}
		players.push_back({std::move(s).value(), Bot(static_cast<std::uint32_t>(i + 11))});
	}
	log.write("bots: " + std::to_string(args.bots) + " joining " + address);
	const auto start = std::chrono::steady_clock::now();
	auto next_report = start + 5s;
	while (args.seconds <= 0 || std::chrono::steady_clock::now() - start < std::chrono::duration<double>(args.seconds)) {
		const auto now = std::chrono::steady_clock::now().time_since_epoch();
		bool any = false;
		for (auto &p : players) {
			const auto view = p.session->view(now);
			p.session->update(now, p.bot.think(view, arena));
			if (p.session->status() != p.last) {
				p.last = p.session->status();
				log.write("bot slot " + std::to_string(p.session->client()->slot()) + ": " +
						  (p.last == Session::Status::Playing ? std::string("joined") : "ended: " + p.session->ended_because()));
			}
			any = any || p.session->status() != Session::Status::Ended;
		}
		if (!any) {
			break;
		}
		if (std::chrono::steady_clock::now() >= next_report) {
			next_report += 5s;
			const auto v = players.front().session->view(now);
			char line[160];
			std::snprintf(line, sizeof line, "state: %s wave %u, %u kills, %zu players, ping %d ms", to_string(v.state.phase),
				static_cast<unsigned>(v.state.wave), v.state.kills, v.roster.size(), players.front().session->ping_ms());
			log.write(line);
		}
		std::this_thread::sleep_for(5ms);
	}
	return 0;
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
	wchar_t exe_path[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
	const fs::path exe_folder = fs::path(exe_path).parent_path();
	std::string error;
	const auto parsed = parse(argc, argv, error);
	Log log;
	if (!parsed) {
		log.write("error: " + error);
		return 2;
	}
	const Args &args = *parsed;
	if (!args.log.empty()) {
		log.file.open(args.log);
	}
	if (args.bots > 0) {
		return run_bots(args, exe_folder, log);
	}

	auto files = game_files(args, exe_folder);
	if (!files) {
		log.write("error: " + files.error().message);
		return 1;
	}
	if (!glfwInit()) {
		log.write("error: the window system could not start");
		return 1;
	}
	const bool automated = args.solo || args.host || !args.join.empty() || args.seconds > 0;
	glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
	glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
	if (automated) {
		glfwWindowHint(GLFW_FOCUS_ON_SHOW, GLFW_FALSE); // Nobody is at the controls: leave the keyboard where it is.
	}
	GLFWwindow *window = glfwCreateWindow(1280, 720, ("Dead Signal - " + args.name).c_str(), nullptr, nullptr);
	if (!window) {
		log.write("error: the window could not be made");
		glfwTerminate();
		return 1;
	}
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	auto &io = ImGui::GetIO();
	io.IniFilename = nullptr;
	ImGui::StyleColorsDark();
	auto &style = ImGui::GetStyle();
	style.WindowRounding = 0;
	style.FrameRounding = 6;
	style.Colors[ImGuiCol_Button] = {0.13f, 0.23f, 0.34f, 0.92f};
	style.Colors[ImGuiCol_ButtonHovered] = {0.20f, 0.36f, 0.52f, 1};
	style.Colors[ImGuiCol_ButtonActive] = {0.26f, 0.45f, 0.64f, 1};
	const float scale = 1.6f; // The UI's dp at 720 lines.
	style.ScaleAllSizes(scale);
	ImFontConfig font;
	font.SizePixels = 13 * scale;
	io.Fonts->AddFontDefaultVector(&font);
	ImGui_ImplGlfw_InitForOther(window, true);

	int exit_code = 0;
	{
		std::unique_ptr<engine::renderer::DesktopRenderer> renderer;
		try {
			renderer = std::make_unique<engine::renderer::DesktopRenderer>(glfwGetWin32Window(window), exe_folder / "materials");
		} catch (const std::exception &e) {
			log.write(std::string("error: the graphics could not start: ") + e.what());
			return 1;
		}
		if (const auto problem = engine::player::textures_problem(files.value(), renderer->texture_formats()); !problem.empty()) {
			log.write("error: " + problem);
			return 1;
		}
		renderer->set_vsync(true);
		Platform platform;
		platform.player_name = args.name;
		platform.ui_scale = scale;
		platform.make_transport = gns;
		platform.quit = [window] { glfwSetWindowShouldClose(window, GLFW_TRUE); };
		platform.log = [&log](const std::string &line) { log.write(line); };
		auto opened = App::open(std::move(files.value()), platform);
		if (!opened) {
			log.write("error: " + opened.error().message);
			return 1;
		}
		App &app = *opened.value();
		app.set_autopilot(args.autopilot);
		if (args.solo) {
			app.play_solo();
		} else if (args.host) {
			app.host_game();
		} else if (!args.join.empty()) {
			app.join_game(args.join);
		}
		const auto start = std::chrono::steady_clock::now();
		auto last = start;
		bool captured = false, started = false;
		std::uint64_t frames = 0;
		auto fps_from = start;
		std::uint64_t fps_frames = 0;
		while (!glfwWindowShouldClose(window)) {
			glfwPollEvents();
			const auto wall = std::chrono::steady_clock::now();
			const double seconds = std::chrono::duration<double>(wall - last).count();
			last = wall;
			const double elapsed = std::chrono::duration<double>(wall - start).count();
			if (args.seconds > 0 && elapsed >= args.seconds) {
				break;
			}
			int width = 0, height = 0;
			glfwGetFramebufferSize(window, &width, &height);
			if (width <= 0 || height <= 0) {
				std::this_thread::sleep_for(20ms);
				continue;
			}
			// Keyboard and mouse, only while the window has the keyboard and the game is being played.
			Controls controls;
			const bool focused = glfwGetWindowAttrib(window, GLFW_FOCUSED) != 0;
			if (focused && app.controls_live() && !io.WantCaptureMouse) {
				controls.move_x = static_cast<float>((glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) - (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS));
				controls.move_y = static_cast<float>((glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) - (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS));
				double mx = 0, my = 0;
				glfwGetCursorPos(window, &mx, &my);
				int ww = 0, wh = 0;
				glfwGetWindowSize(window, &ww, &wh);
				const double sx = ww > 0 ? double(width) / ww : 1, sy = wh > 0 ? double(height) / wh : 1;
				controls.aim_screen = std::array<float, 2>{static_cast<float>(mx * sx), static_cast<float>(my * sy)};
				controls.fire = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
			}
			if (!focused && !automated) {
				app.focus_lost();
			}
			app.update(wall.time_since_epoch(), seconds, controls, static_cast<float>(width), static_cast<float>(height));
			if (args.start_with > 0 && !started && app.session() && app.session()->mode() == Mode::Host && app.session()->server() &&
				app.session()->server()->player_count() >= static_cast<std::size_t>(args.start_with)) {
				started = true;
				app.session()->start();
				log.write("started with " + std::to_string(args.start_with) + " players");
			}

			ImGui_ImplGlfw_NewFrame();
			io.DisplaySize = {static_cast<float>(width), static_cast<float>(height)};
			io.DisplayFramebufferScale = {1, 1};
			if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
				app.back();
			}
			ImGui::NewFrame();
			renderer->resize_viewport(static_cast<unsigned>(width), static_cast<unsigned>(height));
			app.ui(static_cast<float>(width), static_cast<float>(height), renderer->viewport_texture());
			ImGui::Render();
			auto frame = app.frame(double(width) / double(height));
			bool drawn = false;
			if (frame) {
				drawn = renderer->render(*frame.value(), app.resources(), ImGui::GetDrawData(), static_cast<unsigned>(width), static_cast<unsigned>(height));
			} else {
				log.write("frame: " + frame.error().message);
			}
			for (const auto &issue : renderer->take_issues()) {
				log.write("renderer: " + issue);
			}
			if (drawn) {
				++frames;
				++fps_frames;
				if (!args.capture.empty() && !captured && elapsed >= args.capture_at) {
					renderer->capture(args.capture, static_cast<unsigned>(width), static_cast<unsigned>(height));
					captured = true;
					log.write("captured " + args.capture.string());
				}
			} else {
				std::this_thread::sleep_for(1ms);
			}
			if (wall - fps_from >= 5s) {
				const double fps = double(fps_frames) / std::chrono::duration<double>(wall - fps_from).count();
				fps_from = wall;
				fps_frames = 0;
				if (const Session *s = app.session()) {
					const auto v = s->simulation() ? s->simulation()->state() : GameState{};
					char line[200];
					std::snprintf(line, sizeof line, "%.1f fps, %s, phase %s, wave %u, %u kills, %zu players", fps,
						s->mode() == Mode::Client ? "client" : s->mode() == Mode::Host ? "host" : "solo", to_string(s->phase()),
						static_cast<unsigned>(v.wave), v.kills, s->server() ? s->server()->player_count() : std::size_t{1});
					log.write(line);
				}
			}
		}
		log.write("frames drawn: " + std::to_string(frames));
	}
	ImGui_ImplGlfw_Shutdown();
	ImGui::DestroyContext();
	glfwDestroyWindow(window);
	glfwTerminate();
	return exit_code;
}
