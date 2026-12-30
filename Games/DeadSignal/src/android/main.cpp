// Dead Signal on Android (Milestone 8, slice 4): a NativeActivity around the game's App.
//
// At start the APK's game/Game.pak and materials are copied to the app's storage, where the engine reads files. The
// renderer lives while Android gives the app a window. While the game is played the left half of the screen is a
// floating move stick and the right half an aim stick that fires when pushed far; elsewhere touches are the UI's. Back
// opens and closes the menu. What happens is written to logcat under "DeadSignal".
#include "app.h"

#include "apk_files.h"
#include "phone_host.h"
#include "touch_input.h"

#include <engine/net/gns_transport.h>
#include <engine/player/game_hud.h>
#include <engine/renderer/DesktopRenderer.hpp>
#include <engine/renderer/ResourceRegistry.hpp>

#include <android/configuration.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android_native_app_glue.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

namespace {
using namespace dead_signal;
using namespace engine::android_host;
namespace fs = std::filesystem;

constexpr const char *tag = "DeadSignal";
void info(const std::string &text) { __android_log_write(ANDROID_LOG_INFO, tag, text.c_str()); }
void error(const std::string &text) { __android_log_write(ANDROID_LOG_ERROR, tag, text.c_str()); }

struct Host {
	android_app *activity = nullptr;
	fs::path storage;
	std::optional<engine::player::GameFiles> files; // What the game was opened from.
	std::unique_ptr<App> app;
	std::unique_ptr<engine::renderer::DesktopRenderer> renderer;
	TouchInput touch;
	std::string fatal; // Shown in place of the game when it cannot run.
	float density = 2;
	bool visible = false;
	bool imgui = false;
	std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now(), last = started, fps_from = started;
	std::uint64_t frames = 0, fps_frames = 0;
	double update_ms = 0, ui_ms = 0, build_ms = 0, render_ms = 0; // Summed over the fps window.
	bool first_frame_logged = false;
	engine::runtime::PhoneGraphics graphics;
	bool aim_on_fire = false;  // The aim finger came down on the fire button: it fires as well as aims.

	~Host()
	{
		app.reset();
		renderer.reset();
		if (imgui) {
			ImGui::DestroyContext();
		}
	}
};

std::string unpack(Host &host)
{
	AAssetManager *assets = host.activity->activity->assetManager;
	if (auto problem = copy_asset(assets, "game/Game.pak", host.storage / "Game.pak"); !problem.empty()) {
		return problem;
	}
	for (const auto name : engine::renderer::material_files) {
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
	style.TouchExtraPadding = {4, 4};
	style.Colors[ImGuiCol_Button] = {0.13f, 0.23f, 0.34f, 0.92f};
	style.Colors[ImGuiCol_ButtonHovered] = {0.20f, 0.36f, 0.52f, 1};
	style.Colors[ImGuiCol_ButtonActive] = {0.26f, 0.45f, 0.64f, 1};
	style.ScaleAllSizes(host.density);
	ImFontConfig font;
	font.SizePixels = 13 * host.density;
	io.Fonts->AddFontDefaultVector(&font);
}

// The fire button: a circle low on the right, clear of the navigation bar when it shows. x, y and radius in pixels.
std::array<float, 3> fire_button(const Host &host)
{
	const float u = host.density;
	const float width = host.activity->window ? float(ANativeWindow_getWidth(host.activity->window)) : 0.0f;
	const float height = host.activity->window ? float(ANativeWindow_getHeight(host.activity->window)) : 0.0f;
	const float margin = system_bars_hidden() ? 0.0f : 48 * u; // The navigation bar, when it shows.
	return {width - margin - 92 * u, height - 88 * u, 50 * u};
}

void draw_controls(Host &host)
{
	if (!host.app || !host.app->controls_live()) {
		return;
	}
	ImDrawList *draw = ImGui::GetForegroundDrawList();
	const float u = host.density, r = 55 * u;
	const ImU32 knob = IM_COL32(230, 236, 245, 170);
	const auto stick = [&](const Stick &s) {
		if (!s.held) {
			return;
		}
		const ImVec2 c{s.centre_x, s.centre_y};
		draw->AddCircleFilled(c, r, IM_COL32(20, 26, 36, 80), 48);
		draw->AddCircle(c, r, IM_COL32(230, 236, 245, 120), 48, 2 * u);
		draw->AddCircleFilled({c.x + s.dx * r, c.y + s.dy * r}, 22 * u, knob, 32);
	};
	stick(host.touch.move());
	const Stick &aim = host.touch.aim();
	const bool firing = aim.held && host.aim_on_fire;
	if (aim.held && !firing) {
		stick(aim);
	}
	const auto [fx, fy, fr] = fire_button(host);
	draw->AddCircleFilled({fx, fy}, fr, firing ? IM_COL32(235, 80, 55, 200) : IM_COL32(150, 40, 30, 120), 48);
	draw->AddCircle({fx, fy}, fr, IM_COL32(255, 220, 210, firing ? 230 : 140), 48, 2.5f * u);
	if (firing && aim.amount > 0.3f) {
		// Where the thumb is steering the shots.
		draw->AddCircleFilled({fx + aim.dx * fr * 0.7f, fy + aim.dy * fr * 0.7f}, 12 * u, IM_COL32(255, 240, 230, 220), 24);
	}
	ImFont *font = ImGui::GetFont();
	const float size = 15 * u;
	const ImVec2 text = font->CalcTextSizeA(size, 1e9f, 0, "FIRE");
	draw->AddText(font, size, {fx - text.x / 2, fy - text.y / 2}, IM_COL32(255, 245, 240, 235), "FIRE");
}

// In place of the game: why there is none.
void show_problem(Host &host, int width, int height)
{
	auto &io = ImGui::GetIO();
	io.DisplaySize = {static_cast<float>(width), static_cast<float>(height)};
	io.DeltaTime = 1.0f / 60;
	ImGui::NewFrame();
	engine::player::hud_problem(ImGui::GetForegroundDrawList(), {0, 0}, io.DisplaySize, host.density, host.fatal.c_str());
	ImGui::Render();
	static const engine::renderer::ResourceRegistry nothing;
	host.renderer->resize_viewport(16, 16); // An empty scene behind it.
	if (!host.renderer->render({}, nothing, ImGui::GetDrawData(), static_cast<unsigned>(width), static_cast<unsigned>(height))) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
}

void frame(Host &host)
{
	if (!host.renderer || !host.visible || (!host.app && host.fatal.empty())) {
		return;
	}
	ANativeWindow *window = host.activity->window;
	const int width = ANativeWindow_getWidth(window), height = ANativeWindow_getHeight(window);
	if (width <= 0 || height <= 0) {
		return;
	}
	if (!host.app) {
		show_problem(host, width, height);
		return;
	}
	const auto now = std::chrono::steady_clock::now();
	const double seconds = std::chrono::duration<double>(now - host.last).count();
	host.last = now;

	Controls controls;
	if (host.app->controls_live()) {
		controls.move_x = host.touch.move().dx;
		controls.move_y = host.touch.move().dy;
		// The aim stick turns the survivor (0.5 is past the sim's turning dead zone and short of its firing push); the
		// fire button fires, and aims too when the thumb slides on it, or else turns to the nearest zombie.
		const Stick &aim = host.touch.aim();
		if (aim.held && aim.amount > 0.3f) {
			controls.aim_x = aim.dx / aim.amount * 0.5f;
			controls.aim_y = aim.dy / aim.amount * 0.5f;
		}
		controls.fire = aim.held && host.aim_on_fire;
		controls.aim_assist = true;
	}
	using clock = std::chrono::steady_clock;
	const auto ms_since = [](clock::time_point from) { return std::chrono::duration<double, std::milli>(clock::now() - from).count(); };
	auto mark = clock::now();
	host.app->update(now.time_since_epoch(), seconds, controls, static_cast<float>(width), static_cast<float>(height));

	host.update_ms += ms_since(mark);
	mark = clock::now();
	auto &io = ImGui::GetIO();
	io.DisplaySize = {static_cast<float>(width), static_cast<float>(height)};
	io.DeltaTime = static_cast<float>(std::max(1e-4, seconds));
	io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
	io.AddMousePosEvent(host.touch.ui_x(), host.touch.ui_y());
	io.AddMouseButtonEvent(0, host.touch.ui_down());
	ImGui::NewFrame();
	host.renderer->resize_viewport(static_cast<unsigned>(std::lround(float(width) * host.graphics.scale)),
		static_cast<unsigned>(std::lround(float(height) * host.graphics.scale)));
	host.app->ui(static_cast<float>(width), static_cast<float>(height), host.renderer->viewport_texture());
	draw_controls(host);
	ImGui::Render();
	host.ui_ms += ms_since(mark);
	mark = clock::now();

	auto f = host.app->frame(double(width) / double(height));
	host.build_ms += ms_since(mark);
	mark = clock::now();
	const bool drawn = f && host.renderer->render(*f.value(), host.app->resources(), ImGui::GetDrawData(), static_cast<unsigned>(width),
								static_cast<unsigned>(height));
	host.render_ms += ms_since(mark);
	if (!f) {
		error("frame: " + f.error().message);
	}
	for (const auto &issue : host.renderer->take_issues()) {
		error("renderer: " + issue);
	}
	if (drawn) {
		++host.frames;
		++host.fps_frames;
		if (!host.first_frame_logged) {
			host.first_frame_logged = true;
			info("First frame after " +
				 std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - host.started).count()) +
				 " ms, " + std::to_string(width) + "x" + std::to_string(height));
			info(system_bars_hidden() ? std::string("The system bars are hidden") : "The system bars stay: " + system_bars_problem());
		}
	} else {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (now - host.fps_from >= std::chrono::seconds(10)) {
		const double fps = double(host.fps_frames) / std::chrono::duration<double>(now - host.fps_from).count();
		const double n = double(std::max<std::uint64_t>(host.fps_frames, 1));
		char line[240];
		const Session *s = host.app->session();
		std::snprintf(line, sizeof line, "%.1f fps, screen %d, %s; ms a frame: update %.1f, ui %.1f, build %.1f, render %.1f", fps,
			static_cast<int>(host.app->screen()), s ? to_string(s->phase()) : "no game", host.update_ms / n, host.ui_ms / n,
			host.build_ms / n, host.render_ms / n);
		info(line);
		host.fps_from = now;
		host.fps_frames = 0;
		host.update_ms = host.ui_ms = host.build_ms = host.render_ms = 0;
	}
}

void on_command(android_app *activity, std::int32_t command)
{
	auto &host = *static_cast<Host *>(activity->userData);
	switch (command) {
	case APP_CMD_INIT_WINDOW:
		if (!host.renderer && activity->window) {
			try {
				host.renderer = std::make_unique<engine::renderer::DesktopRenderer>(activity->window, host.storage / "materials");
				host.renderer->set_antialiasing(host.graphics.msaa, host.graphics.fxaa);
				info("Renderer started on a " + std::to_string(ANativeWindow_getWidth(activity->window)) + "x" +
					 std::to_string(ANativeWindow_getHeight(activity->window)) + " window");
				if (host.app && host.files) {
					if (auto problem = engine::player::textures_problem(*host.files, host.renderer->texture_formats()); !problem.empty()) {
						host.fatal = std::move(problem);
						error(host.fatal);
						host.app.reset();
					}
				}
			} catch (const std::exception &e) {
				host.fatal = std::string("The graphics could not start: ") + e.what();
				error(host.fatal);
			}
		}
		host.visible = true;
		host.last = std::chrono::steady_clock::now();
		break;
	case APP_CMD_TERM_WINDOW:
		host.visible = false;
		host.renderer.reset();
		host.touch.reset();
		if (host.app) {
			host.app->focus_lost();
		}
		break;
	case APP_CMD_LOST_FOCUS:
	case APP_CMD_PAUSE:
		host.touch.reset();
		if (host.app) {
			host.app->focus_lost();
		}
		break;
	case APP_CMD_GAINED_FOCUS:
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

std::int32_t on_input(android_app *activity, AInputEvent *event)
{
	auto &host = *static_cast<Host *>(activity->userData);
	if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_KEY && AKeyEvent_getKeyCode(event) == AKEYCODE_BACK) {
		if (AKeyEvent_getAction(event) == AKEY_EVENT_ACTION_UP && host.app) {
			host.app->back();
			host.touch.reset();
		}
		return 1;
	}
	return host.touch.handle(event) ? 1 : 0;
}

engine::net::NetResult<std::unique_ptr<engine::net::ITransport>> gns()
{
	auto t = engine::net::GnsTransport::create();
	if (!t) {
		return t.error();
	}
	return std::unique_ptr<engine::net::ITransport>(std::move(t).value());
}

} // namespace

void android_main(android_app *activity)
{
	Host host;
	host.activity = activity;
	activity->userData = &host;
	activity->onAppCmd = on_command;
	activity->onInputEvent = on_input;
	host.storage = fs::path(activity->activity->internalDataPath);
	if (AConfiguration *config = AConfiguration_new()) {
		AConfiguration_fromAssetManager(config, activity->activity->assetManager);
		if (const std::int32_t d = AConfiguration_getDensity(config); d > 0 && d != ACONFIGURATION_DENSITY_ANY && d != ACONFIGURATION_DENSITY_NONE) {
			host.density = std::clamp(float(d) / 160.0f, 1.0f, 4.0f);
		}
		AConfiguration_delete(config);
	}
	host.touch.set_stick_radius(55 * host.density);
	host.touch.set_classifier([&host](float x, float y) {
		if (!host.app || !host.app->controls_live() || host.app->ui_at(x, y)) {
			return TouchRole::Ui;
		}
		const float width = host.activity->window ? float(ANativeWindow_getWidth(host.activity->window)) : 0.0f;
		if (x < width / 2) {
			return TouchRole::MoveStick;
		}
		if (!host.touch.aim().held) {
			const auto [fx, fy, fr] = fire_button(host);
			host.aim_on_fire = std::hypot(x - fx, y - fy) < fr * 1.35f; // A thumb lands loosely.
		}
		return TouchRole::AimStick;
	});
	start_imgui(host);
	keep_system_bars_hidden(activity);
	host.graphics = phone_graphics(activity, {}); // The game's own numbers come with its pack, below.
	const bool autopilot = host.graphics.autopilot;

	bool graphics_said = false;
	try {
		if (auto problem = unpack(host); !problem.empty()) {
			host.fatal = "Its files could not be unpacked: " + problem;
		} else if (auto files = engine::player::open_game_pack(host.storage / "Game.pak"); !files) {
			host.fatal = files.error().message;
		} else {
			host.graphics = phone_graphics(activity, files.value().settings.phone);
			info(describe(host.graphics));
			graphics_said = true;
			Platform platform;
			platform.player_name = "Phone";
			platform.touch = true;
			platform.mobile = true;
			platform.ui_scale = host.density;
			platform.make_transport = gns;
			platform.quit = [&host] { ANativeActivity_finish(host.activity->activity); };
			platform.log = [](const std::string &line) { info(line); };
			host.files = files.value();
			auto opened = App::open(std::move(files.value()), platform);
			if (!opened) {
				host.fatal = opened.error().message;
			} else {
				host.app = std::move(opened.value());
				host.app->view().set_shadow_limits(static_cast<engine::ShadowQuality>(host.graphics.shadows), host.graphics.shadow_distance);
				info("Dead Signal opened");
				if (autopilot) {
					host.app->set_autopilot(true);
					host.app->play_solo();
				}
			}
		}
	} catch (const std::exception &e) {
		host.fatal = std::string("The game stopped because of an error: ") + e.what();
	}
	if (!host.fatal.empty()) {
		if (!graphics_said) {
			info(describe(host.graphics) + " (without the game's own: its files did not open)");
		}
		error(host.fatal);
	}

	while (!activity->destroyRequested) {
		for (;;) {
			android_poll_source *source = nullptr;
			int events = 0;
			const int timeout = host.visible && host.renderer && (host.app || !host.fatal.empty()) ? 0 : -1;
			if (ALooper_pollOnce(timeout, nullptr, &events, reinterpret_cast<void **>(&source)) < 0) {
				break;
			}
			if (source) {
				source->process(activity, source);
			}
			if (activity->destroyRequested) {
				break;
			}
		}
		if (activity->destroyRequested) {
			break;
		}
		try {
			frame(host);
		} catch (const std::exception &e) {
			if (!host.app) {
				host.renderer.reset(); // Not even the message can be drawn: until the next window nothing is tried again.
			}
			host.fatal = std::string("The game stopped because of an error: ") + e.what();
			error(host.fatal);
			host.app.reset();
		}
	}
	info("Stopped after " + std::to_string(host.frames) + " frames");
}
