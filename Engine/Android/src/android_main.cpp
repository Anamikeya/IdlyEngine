// The Android game host (Milestone 8): a NativeActivity that plays the game packed in its APK.
//
// At start the APK's game/Game.pak and materials/*.filamat are copied to the app's storage, where the engine reads
// files, unless they are there already. The game opens on its start screen with its scene waiting behind it, as the
// Windows player does. The renderer lives while Android gives the app a window: it is made when the window comes and
// let go when it goes (home, the screen turning off), and the game pauses then. Back pauses and resumes. What goes
// wrong is written to logcat under the tag "GameEngine".
#include "apk_files.h"
#include "phone_host.h"
#include "touch_input.h"

#include <engine/gameplay/input.h>
#include <engine/player/game_hud.h>
#include <engine/player/player_game.h>
#include <engine/renderer/DesktopRenderer.hpp>

#include <android/configuration.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdarg>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {
using namespace engine;
using namespace engine::player;
using namespace engine::android_host;
namespace fs = std::filesystem;

constexpr const char *tag = "GameEngine";
void log_line(int priority, const std::string &text) { __android_log_write(priority, tag, text.c_str()); }
void info(const std::string &text) { log_line(ANDROID_LOG_INFO, text); }
void warn(const std::string &text) { log_line(ANDROID_LOG_WARN, text); }
void error(const std::string &text) { log_line(ANDROID_LOG_ERROR, text); }

constexpr ImU32 white = IM_COL32(240, 244, 250, 255), dim = IM_COL32(190, 200, 215, 255);

// An on-screen button: a circle that holds a device code of the game's input map down while a finger is on it.
struct TouchButton {
	const char *label;
	int code;
	ImVec2 centre;
	float radius;
	bool held;
};

struct Host {
	android_app *app = nullptr;
	fs::path storage;
	std::unique_ptr<PlayerGame> game;
	std::unique_ptr<renderer::DesktopRenderer> renderer;
	TouchInput touch;
	// The touch controls, laid out each frame for the window: the actions they make, the buttons, the pause button.
	gameplay::InputMap map = gameplay::InputMap::shooter_defaults();
	std::vector<TouchButton> buttons;
	ImVec2 pause_min{}, pause_max{};
	ImVec2 move_hint{};
	float stick_radius = 140;
	bool controls_live = false;
	std::string fatal; // Shown in place of the game when it cannot run.
	float density = 2;  // Android's density, 1 at 160 dpi.
	PhoneGraphics graphics;
	bool visible = false, focused = false;
	bool imgui = false;
	std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now(), last = started;
	std::uint64_t frames = 0, fps_frames = 0;
	std::chrono::steady_clock::time_point fps_from = std::chrono::steady_clock::now();
	bool first_frame_logged = false;

	~Host()
	{
		renderer.reset();
		if (imgui) {
			ImGui::DestroyContext();
		}
	}
};

// The files the game needs, out of the APK.
std::string unpack(Host &host)
{
	AAssetManager *assets = host.app->activity->assetManager;
	if (auto problem = copy_asset(assets, "game/Game.pak", host.storage / "Game.pak"); !problem.empty()) {
		return problem;
	}
	const auto materials = asset_folder(assets, "materials");
	for (const auto name : renderer::material_files) {
		if (std::find(materials.begin(), materials.end(), std::string(name)) == materials.end()) {
			return "the APK has no materials/" + std::string(name);
		}
		if (auto problem = copy_asset(assets, "materials/" + std::string(name), host.storage / "materials" / name); !problem.empty()) {
			return problem;
		}
	}
	return {};
}

void start_imgui(Host &host)
{
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	host.imgui = true;
	auto &io = ImGui::GetIO();
	io.IniFilename = nullptr;
	io.ConfigFlags |= ImGuiConfigFlags_IsTouchScreen;
	ImGui::StyleColorsDark();
	auto &style = ImGui::GetStyle();
	style.WindowRounding = 0;
	style.FrameRounding = 6;
	style.FramePadding = {12, 10};
	style.ItemSpacing = {12, 12};
	style.TouchExtraPadding = {4, 4};
	style.Colors[ImGuiCol_Button] = {0.13f, 0.23f, 0.34f, 0.92f};
	style.Colors[ImGuiCol_ButtonHovered] = {0.20f, 0.36f, 0.52f, 1};
	style.Colors[ImGuiCol_ButtonActive] = {0.26f, 0.45f, 0.64f, 1};
	style.ScaleAllSizes(host.density);
	ImFontConfig font;
	font.SizePixels = 13 * host.density;
	io.Fonts->AddFontDefaultVector(&font);
}

// ---- Touch controls ------------------------------------------------------------------------------------------------
// While the game plays: the left part of the screen is a floating move stick (WASD; pushed to the rim forward, it
// sprints), a drag on the right turns the view, and the buttons sit bottom right: Fire, Jump, Reload and Use (E).
// A finger on Fire that slides also turns the view, so one thumb aims and shoots.

void layout_controls(Host &host, float width, float height)
{
	using namespace gameplay::code;
	const float u = host.density; // One dp.
	host.stick_radius = 55 * u;
	host.touch.set_stick_radius(host.stick_radius);
	const float s = 44 * u, margin = 12 * u;
	host.pause_min = {width - s - margin, margin};
	host.pause_max = {width - margin, margin + s};
	host.move_hint = {95 * u, height - 95 * u};
	const auto at = [&](float right, float bottom) { return ImVec2{width - right * u, height - bottom * u}; };
	host.buttons = {
		{"FIRE", mouse_left, at(78, 92), 42 * u, false},
		{"JUMP", space, at(168, 52), 28 * u, false},
		{"RELOAD", r, at(162, 138), 26 * u, false},
		{"USE", e, at(78, 182), 24 * u, false},
	};
}

TouchRole classify_touch(const Host &host, float x, float y)
{
	if (!host.controls_live) {
		return TouchRole::Ui;
	}
	if (x >= host.pause_min.x && x <= host.pause_max.x && y >= host.pause_min.y && y <= host.pause_max.y) {
		return TouchRole::Ui;
	}
	for (const auto &b : host.buttons) {
		const float dx = x - b.centre.x, dy = y - b.centre.y, reach = b.radius * 1.2f;
		if (dx * dx + dy * dy <= reach * reach) {
			return TouchRole::Button;
		}
	}
	const float width = host.app->window ? float(ANativeWindow_getWidth(host.app->window)) : 0.0f;
	return x < width * 0.42f ? TouchRole::MoveStick : TouchRole::Look;
}

// The touches to the game's actions and view, once a frame before it advances.
void feed_controls(Host &host, PlayerGame &game)
{
	using namespace gameplay::code;
	const Stick &stick = host.touch.move();
	constexpr float dead = 0.35f;
	host.map.set(a, stick.held && stick.dx < -dead);
	host.map.set(d, stick.held && stick.dx > dead);
	host.map.set(w, stick.held && stick.dy < -dead);
	host.map.set(s, stick.held && stick.dy > dead);
	host.map.set(left_shift, stick.held && stick.amount > 0.97f && stick.dy < -0.7f);

	const auto held = host.touch.buttons_held();
	const auto taps = host.touch.take_button_taps();
	const auto inside = [](const TouchButton &b, const Point &p) {
		const float dx = p.x - b.centre.x, dy = p.y - b.centre.y, reach = b.radius * 1.2f;
		return dx * dx + dy * dy <= reach * reach;
	};
	for (auto &b : host.buttons) {
		b.held = std::any_of(held.begin(), held.end(), [&](const Point &p) { return inside(b, p); });
		const bool tapped = std::any_of(taps.begin(), taps.end(), [&](const Point &p) { return inside(b, p); });
		if (tapped && !b.held) {
			host.map.set(b.code, true); // Down and up within one frame: still a press for the next tick.
		}
		host.map.set(b.code, b.held);
	}

	const Point turn = host.touch.take_look();
	if (auto *g = game.game()) {
		// Pixels to the game's mouse units: a drag across a 160 dp hand-width turns about 50 degrees.
		const double k = 2.5 / double(host.density);
		g->look(double(turn.x) * k, double(turn.y) * k);
	}
	game.set_input(host.map.take());
}

void draw_controls(Host &host, ImDrawList *draw)
{
	const float u = host.density;
	const Stick &stick = host.touch.move();
	if (stick.held) {
		const ImVec2 c{stick.centre_x, stick.centre_y};
		draw->AddCircleFilled(c, host.stick_radius, IM_COL32(20, 26, 36, 90), 48);
		draw->AddCircle(c, host.stick_radius, IM_COL32(230, 236, 245, 120), 48, 2 * u);
		draw->AddCircleFilled({c.x + stick.dx * host.stick_radius, c.y + stick.dy * host.stick_radius}, 24 * u,
			IM_COL32(230, 236, 245, 170), 32);
	} else {
		draw->AddCircle(host.move_hint, host.stick_radius, IM_COL32(230, 236, 245, 60), 48, 2 * u);
		draw->AddCircleFilled(host.move_hint, 20 * u, IM_COL32(230, 236, 245, 50), 32);
		hud_centered(draw, {host.move_hint.x, host.move_hint.y + host.stick_radius + 10 * u}, 11 * u,
			IM_COL32(230, 236, 245, 110), "MOVE");
	}
	for (const auto &b : host.buttons) {
		draw->AddCircleFilled(b.centre, b.radius, b.held ? IM_COL32(70, 110, 160, 190) : IM_COL32(20, 26, 36, 120), 40);
		draw->AddCircle(b.centre, b.radius, IM_COL32(230, 236, 245, b.held ? 230 : 140), 40, 2 * u);
		hud_centered(draw, b.centre, (b.radius > 35 * u ? 15.0f : 11.0f) * u, white, b.label);
	}
}

// One frame: the game advances, the UI is built over the scene, and the renderer draws both.
void frame(Host &host)
{
	if (!host.renderer || !host.visible) {
		return;
	}
	ANativeWindow *window = host.app->window;
	const int width = ANativeWindow_getWidth(window), height = ANativeWindow_getHeight(window);
	if (width <= 0 || height <= 0) {
		return;
	}
	const auto now = std::chrono::steady_clock::now();
	const auto elapsed = now - host.last;
	host.last = now;

	auto &io = ImGui::GetIO();
	io.DisplaySize = {float(width), float(height)};
	io.DeltaTime = std::max(1e-4f, std::chrono::duration<float>(elapsed).count());
	io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
	io.AddMousePosEvent(host.touch.ui_x(), host.touch.ui_y());
	io.AddMouseButtonEvent(0, host.touch.ui_down());

	PlayerGame *game = host.game.get();
	layout_controls(host, float(width), float(height));
	const bool live = game && game->screen() == Screen::Playing;
	if (live != host.controls_live) {
		// Into or out of play: fingers keep no stale role, and nothing stays held.
		host.controls_live = live;
		host.touch.reset();
		host.map.release_all();
		(void)host.map.take();
	}
	if (game) {
		if (live) {
			feed_controls(host, *game);
		}
		game->update(elapsed);
		if (auto *g = game->game()) {
			g->update_view();
		}
		for (const auto &m : game->take_messages()) {
			info("game: " + m);
		}
	}

	ImGui::NewFrame();
	ImGui::SetNextWindowPos({0, 0});
	ImGui::SetNextWindowSize(io.DisplaySize);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
	ImGui::Begin("##game", nullptr,
		ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
			ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground);
	ImGui::PopStyleVar(2);
	const ImVec2 origin = ImGui::GetCursorScreenPos(), size = io.DisplaySize;
	auto *draw = ImGui::GetWindowDrawList();
	const float unit = host.density;
	const ImVec2 center{origin.x + size.x / 2, origin.y + size.y / 2};
	std::optional<Choice> chosen;
	if (!game) {
		draw->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, IM_COL32(12, 14, 20, 255));
		hud_centered(draw, {center.x, center.y - 30 * unit}, 28 * unit, white, "The game could not start");
		hud_centered(draw, {center.x, center.y + 10 * unit}, 14 * unit, dim, host.fatal.c_str(), size.x * 0.9f);
	} else {
		// The scene at a part of the window's size, stretched over it; the HUD and menus are drawn at full size.
		host.renderer->resize_viewport(unsigned(std::lround(float(width) * host.graphics.scale)),
			unsigned(std::lround(float(height) * host.graphics.scale)));
		ImGui::Image(ImTextureRef(host.renderer->viewport_texture()), size, {0, 1}, {1, 0});
		const Screen screen = game->screen();
		if (game->game() && screen != Screen::Start && screen != Screen::Settings) {
			HudOptions hud;
			hud.title = game->settings().name.c_str();
			hud.overlays = false;
			(void)draw_game_hud(game->game()->hud(), origin, size, false, hud);
		}
		const auto buttons = [&](float top) {
			float y = top;
			const float w = 200 * unit, h = 44 * unit;
			ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.4f);
			for (const auto c : game->choices()) {
				if (c == Choice::Settings) {
					continue; // The desktop's window and mouse settings mean nothing on a phone.
				}
				const std::string text = c == Choice::Restart && screen == Screen::Ended ? std::string("Play again") : std::string(to_string(c));
				ImGui::SetCursorScreenPos({center.x - w / 2, y});
				if (ImGui::Button(text.c_str(), {w, h})) {
					chosen = c;
				}
				y += h + 10 * unit;
			}
			ImGui::PopFont();
		};
		if (screen == Screen::Start) {
			draw->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, IM_COL32(6, 9, 14, 130));
			hud_centered(draw, {center.x, center.y - 110 * unit}, 40 * unit, white, game->settings().name.c_str(), size.x * 0.9f);
			buttons(center.y - 50 * unit);
		} else if (screen == Screen::Playing) {
			if (host.controls_live) {
				draw_controls(host, draw);
			}
			// The pause button, top right.
			const float s = 44 * unit;
			ImGui::SetCursorScreenPos({origin.x + size.x - s - 12 * unit, origin.y + 12 * unit});
			if (ImGui::Button("II", {s, s})) {
				game->escape();
			}
		} else if (screen == Screen::Paused) {
			draw->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, IM_COL32(6, 9, 14, 160));
			hud_centered(draw, {center.x, center.y - 120 * unit}, 36 * unit, white, "PAUSED");
			buttons(center.y - 80 * unit);
		} else if (screen == Screen::Ended && game->game()) {
			draw->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, IM_COL32(6, 9, 14, 150));
			const auto ending = hud_ending(game->game()->hud());
			hud_centered(draw, {center.x, center.y - 120 * unit}, 36 * unit, ending.color, ending.title);
			hud_centered(draw, {center.x, center.y - 80 * unit}, 16 * unit, white, ending.detail.c_str(), size.x * 0.94f);
			buttons(center.y - 50 * unit);
		}
	}
	ImGui::End();
	if (chosen && game) {
		if (*chosen == Choice::Quit) {
			(void)game->choose(Choice::Quit);
			ANativeActivity_finish(host.app->activity);
		} else if (const auto done = game->choose(*chosen); !done) {
			warn(done.error().message);
		}
	}
	ImGui::Render();

	bool drawn = false;
	if (game) {
		auto f = game->frame(double(width) / double(height));
		drawn = f && host.renderer->render(*f.value(), game->resources(), ImGui::GetDrawData(), unsigned(width), unsigned(height));
		for (const auto &issue : host.renderer->take_issues()) {
			warn(issue);
		}
	}
	if (drawn) {
		++host.frames;
		if (!host.first_frame_logged) {
			host.first_frame_logged = true;
			const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - host.started).count();
			info("First frame after " + std::to_string(ms) + " ms, " + std::to_string(width) + "x" + std::to_string(height));
			info(system_bars_hidden() ? std::string("The system bars are hidden") : "The system bars stay: " + system_bars_problem());
		}
		++host.fps_frames;
	} else {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	// Every ten seconds, how fast it is drawing, for the log.
	if (const auto at = std::chrono::steady_clock::now(); at - host.fps_from >= std::chrono::seconds(10)) {
		char line[64];
		std::snprintf(line, sizeof line, "%.1f fps", double(host.fps_frames) / std::chrono::duration<double>(at - host.fps_from).count());
		info(line);
		host.fps_from = at;
		host.fps_frames = 0;
	}
}

void make_renderer(Host &host)
{
	if (host.renderer || !host.app->window) {
		return;
	}
	try {
		host.renderer = std::make_unique<renderer::DesktopRenderer>(host.app->window, host.storage / "materials");
		host.renderer->set_antialiasing(host.graphics.msaa, host.graphics.fxaa);
		info("Renderer started on a " + std::to_string(ANativeWindow_getWidth(host.app->window)) + "x" +
			 std::to_string(ANativeWindow_getHeight(host.app->window)) + " window");
	} catch (const std::exception &e) {
		host.fatal = std::string("The graphics could not start: ") + e.what();
		error(host.fatal);
	}
}

void on_command(android_app *app, std::int32_t command)
{
	auto &host = *static_cast<Host *>(app->userData);
	switch (command) {
	case APP_CMD_INIT_WINDOW:
		make_renderer(host);
		host.visible = true;
		host.last = std::chrono::steady_clock::now();
		break;
	case APP_CMD_TERM_WINDOW:
		// Filament's swap chain is the window's; the renderer goes with it and is made again for the next one.
		host.visible = false;
		host.renderer.reset();
		host.touch.reset();
		if (host.game) {
			host.game->focus_lost();
		}
		break;
	case APP_CMD_LOST_FOCUS:
	case APP_CMD_PAUSE:
		host.focused = false;
		host.touch.reset();
		if (host.game) {
			host.game->focus_lost();
		}
		break;
	case APP_CMD_GAINED_FOCUS:
		host.focused = true;
		host.last = std::chrono::steady_clock::now();
		break;
	case APP_CMD_CONFIG_CHANGED:
	case APP_CMD_WINDOW_RESIZED:
		host.touch.reset();
		break;
	default:
		break;
	}
}

std::int32_t on_input(android_app *app, AInputEvent *event)
{
	auto &host = *static_cast<Host *>(app->userData);
	if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_KEY && AKeyEvent_getKeyCode(event) == AKEYCODE_BACK) {
		if (AKeyEvent_getAction(event) == AKEY_EVENT_ACTION_UP && host.game) {
			host.game->escape();
		}
		return 1; // Back never leaves the game; Quit does.
	}
	return host.touch.handle(event) ? 1 : 0;
}

} // namespace

void android_main(android_app *app)
{
	Host host;
	host.app = app;
	app->userData = &host;
	app->onAppCmd = on_command;
	app->onInputEvent = on_input;
	host.storage = fs::path(app->activity->internalDataPath);
	if (AConfiguration *config = AConfiguration_new()) {
		AConfiguration_fromAssetManager(config, app->activity->assetManager);
		if (const std::int32_t d = AConfiguration_getDensity(config); d > 0 && d != ACONFIGURATION_DENSITY_ANY && d != ACONFIGURATION_DENSITY_NONE) {
			host.density = std::clamp(float(d) / 160.0f, 1.0f, 4.0f);
		}
		AConfiguration_delete(config);
	}
	host.touch.set_classifier([&host](float x, float y) { return classify_touch(host, x, y); });
	keep_system_bars_hidden(app);
	host.graphics = phone_graphics(app);
	info(describe(host.graphics));
	start_imgui(host);

	try {
		if (auto problem = unpack(host); !problem.empty()) {
			host.fatal = "Its files could not be unpacked: " + problem;
		} else if (auto files = open_game_pack(host.storage / "Game.pak"); !files) {
			host.fatal = files.error().message;
		} else if (auto opened = PlayerGame::open(std::move(files.value())); !opened) {
			host.fatal = opened.error().message;
		} else {
			host.game = std::move(opened.value());
			runtime::ScenePartsOptions limits;
			limits.ambient_occlusion = false;
			limits.bloom = false;
			limits.max_shadow_quality = static_cast<ShadowQuality>(host.graphics.shadows);
			limits.max_shadow_distance = host.graphics.shadow_distance;
			host.game->set_view_limits(limits);
			info("Opened " + host.game->settings().name + " " + host.game->settings().version);
		}
	} catch (const std::exception &e) {
		host.fatal = std::string("The game stopped because of an error: ") + e.what();
	}
	if (!host.fatal.empty()) {
		error(host.fatal);
	}

	while (!app->destroyRequested) {
		// Wait for events while there is nothing to draw; otherwise take every one waiting, then draw.
		for (;;) {
			android_poll_source *source = nullptr;
			int events = 0;
			const int timeout = host.visible && host.renderer ? 0 : -1;
			if (ALooper_pollOnce(timeout, nullptr, &events, reinterpret_cast<void **>(&source)) < 0) {
				break;
			}
			if (source) {
				source->process(app, source);
			}
			if (app->destroyRequested) {
				break;
			}
		}
		if (app->destroyRequested) {
			break;
		}
		try {
			frame(host);
		} catch (const std::exception &e) {
			host.fatal = std::string("The game stopped because of an error: ") + e.what();
			error(host.fatal);
			host.game.reset();
		}
	}
	if (host.game && !host.game->quit()) {
		(void)host.game->choose(Choice::Quit); // Scripts still hear on_stop.
	}
	info("Stopped after " + std::to_string(host.frames) + " frames");
}
