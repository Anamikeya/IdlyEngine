// The Android game host (Milestone 8): a NativeActivity that plays the game packed in its APK.
//
// At start the APK's game/Game.pak and materials/*.filamat are copied to the app's storage, where the engine reads
// files, unless they are there already. The game opens on its start screen with its scene waiting behind it, as the
// Windows player does; what the scene needs is loaded a part at a time behind a loading screen (Milestone 14, slice 6c),
// again when the renderer is made again. The renderer lives while Android gives the app a window: it is made when the window comes and
// let go when it goes (home, the screen turning off), and the game pauses then. Back pauses and resumes. What goes
// wrong is written to logcat under the tag "GameEngine".
#include "apk_files.h"
#include "phone_host.h"
#include "touch_input.h"

#include <engine/gameplay/input.h>
#include <engine/gameplay/touch_controls.h>
#include <engine/player/game_hud.h>
#include <engine/player/page_picture.h>
#include <engine/player/memory_fill.h>
#include <engine/player/picture_timing.h>
#include <engine/player/player_game.h>
#include <engine/player/resume_when_back.h>
#include <engine/player/run_logs.h>
#include <engine/renderer/DesktopRenderer.hpp>

#include <android/configuration.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/window.h>
#include <android_native_app_glue.h>
#include <sys/mman.h>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdarg>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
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

// The memory test's side of Android. The app's own memory is its share as dumpsys counts TOTAL PSS, moved out pages included;
// graphics memory is nearly all outside it, so MemoryFill adds what the renderer counts.
long read_mib(const char *file, std::initializer_list<std::string_view> names)
{
	std::ifstream in(file);
	long kib = 0;
	for (std::string line; std::getline(in, line);) {
		for (const auto name : names) {
			if (line.starts_with(name)) {
				kib += std::strtol(line.c_str() + name.size(), nullptr, 10);
			}
		}
	}
	return kib / 1024;
}
MemorySystem phone_memory()
{
	return {[] { return read_mib("/proc/self/smaps_rollup", {"Pss:", "SwapPss:"}); }, [] { return read_mib("/proc/meminfo", {"MemAvailable:"}); },
		[](std::size_t bytes) {
			void *block = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
			return block == MAP_FAILED ? nullptr : block;
		},
		[](void *block, std::size_t bytes) { munmap(block, bytes); }};
}

constexpr ImU32 white = IM_COL32(240, 244, 250, 255);

struct Host {
	android_app *app = nullptr;
	fs::path storage;
	std::optional<GameFiles> files; // What the game was opened from.
	std::unique_ptr<PlayerGame> game;
	std::unique_ptr<renderer::DesktopRenderer> renderer;
	TouchInput touch;
	// The touch controls (Milestone 11): the game's own layout and bindings, placed each frame for the window, and the
	// pause button. `bindings` and `layout` are what `map` and `controls` were made from.
	gameplay::InputMap map = gameplay::InputMap::shooter_defaults();
	gameplay::TouchControls controls{gameplay::shooter_touch_layout()};
	std::shared_ptr<const gameplay::InputBindings> bindings;
	std::shared_ptr<const gameplay::TouchLayout> layout;
	ImVec2 pause_min{}, pause_max{};
	bool controls_live = false;
	std::string fatal; // Shown in place of the game when it cannot run.
	float density = 2;  // Android's density, 1 at 160 dpi.
	runtime::PhoneGraphics graphics;
	bool visible = false, focused = false;
	bool imgui = false;
	std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now(), last = started;
	std::uint64_t frames = 0, fps_frames = 0;
	std::chrono::steady_clock::time_point fps_from = std::chrono::steady_clock::now();
	// Over the fps window (Milestone 12, slice 9): where the thread's time went, the longest time between two frames
	// drawn, and what the game had taken before it.
	double update_ms = 0, ui_ms = 0, build_ms = 0, render_ms = 0, slowest_ms = 0;
	std::chrono::steady_clock::time_point last_drawn{};
	runtime::SimulationTiming before; // The game's own, before the fps window.
	bool first_frame_logged = false;
	std::optional<LoadingLog> loading; // The first load's pictures, as this host was started.
	bool autoplay = false; // The autopilot has yet to press Play.
	// Milestone 14, slice 0: what the assets take, said when it changed; the frames timed one by one; the memory test.
	std::size_t assets_said = 0;
	std::optional<PictureTiming> timing;
	MemoryFill fill{phone_memory()};
	ResumeWhenBack resume; // Used with the extra resume only.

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

// The game opening with another of its scenes than Game.project's start scene, when one was asked for.
GameFiles with_scene(GameFiles files, const std::string &scene)
{
	if (!scene.empty()) {
		files.settings.start_scene = scene;
	}
	return files;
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
// While the game plays, the game's own touch layout (Game.project's touch lines, or one made from its bindings; the
// shooter's FIRE, JUMP, RELOAD and USE where they always were): a floating move stick on one side, a drag on the rest
// that turns the view, the buttons bottom right. A finger on a button that slides also turns the view, so one thumb
// aims and shoots. gameplay::TouchControls makes the game's input from the fingers; the host only places and draws.

// The game's bindings and layout, when they are not the ones the map and controls were made from: the game opened, or
// it changed them.
void use_game_input(Host &host, const PlayerGame &game)
{
	if (game.input_bindings() != host.bindings) {
		host.bindings = game.input_bindings();
		host.map = gameplay::InputMap(*host.bindings);
	}
	if (game.touch_layout() != host.layout) {
		host.layout = game.touch_layout();
		host.controls = gameplay::TouchControls(*host.layout);
		host.touch.reset();
	}
}

void layout_controls(Host &host, float width, float height)
{
	const float u = host.density; // One dp.
	host.controls.arrange(width, height, u); // Changes nothing while the window stays as it is.
	host.touch.set_stick_radius(host.controls.stick_radius());
	const float s = gameplay::touch_pause_size * u, margin = gameplay::touch_pause_margin * u;
	host.pause_min = {width - s - margin, margin};
	host.pause_max = {width - margin, margin + s};
}

TouchRole classify_touch(const Host &host, float x, float y)
{
	if (!host.controls_live) {
		return TouchRole::Ui;
	}
	if (x >= host.pause_min.x && x <= host.pause_max.x && y >= host.pause_min.y && y <= host.pause_max.y) {
		return TouchRole::Ui;
	}
	return host.controls.classify(x, y);
}

// The touches to the game's actions, axes and view, once a frame before it advances; the look turns the view as the
// Windows player's GameInput::apply does.
void feed_controls(Host &host, PlayerGame &game, double seconds)
{
	host.touch.pass(std::chrono::steady_clock::now().time_since_epoch()); // Android stamps its touches by the same clock.
	host.controls.feed(host.touch, host.map);
	const auto input = host.map.take(seconds);
	if (auto *g = game.game()) {
		g->look(input.look_x, input.look_y);
	}
	game.set_input(input);
}

// The ten seconds the next fps line speaks of begin now.
void begin_fps_window(Host &host)
{
	host.fps_from = std::chrono::steady_clock::now();
	host.fps_frames = 0;
	host.update_ms = host.ui_ms = host.build_ms = host.render_ms = host.slowest_ms = 0;
	host.last_drawn = {};
	host.before = host.game ? host.game->timing() : runtime::SimulationTiming{};
}

// How fast it has been drawing, for the log: at 60 ticks a second a full window has 600 of them, fewer is slow motion.
void log_fps(Host &host)
{
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - host.fps_from).count();
	const double n = double(std::max<std::uint64_t>(host.fps_frames, 1));
	std::size_t agents = 0;
	std::uint64_t ticks = 0;
	if (host.game) {
		ticks = host.game->timing().ticks - host.before.ticks;
		if (const auto *g = host.game->game(); g && g->horde()) {
			agents = g->horde()->alive();
		}
	}
	const auto stats = host.renderer ? host.renderer->stats() : renderer::RendererStats{};
	char gpu[32] = "GPU time not known"; // The driver need not say; a 0 would read as a measurement.
	if (stats.gpu_frame_ms > 0) {
		std::snprintf(gpu, sizeof gpu, "GPU %.1f ms", stats.gpu_frame_ms);
	}
	char line[384];
	std::snprintf(line, sizeof line,
		"%.1f fps; ms a frame: update %.1f, ui %.1f, build %.1f, render %.1f, slowest frame %.0f; %llu ticks in %.1f s; %zu agents; last frame: %zu "
		"renderables, %zu instances drawn, %s",
		double(host.fps_frames) / seconds, host.update_ms / n, host.ui_ms / n, host.build_ms / n, host.render_ms / n, host.slowest_ms,
		static_cast<unsigned long long>(ticks), seconds, agents, stats.renderables, stats.instances_drawn,
		gpu);
	info(line);
	if (host.game) {
		if (const auto text = interactions_text(host.game->timing(), host.before); !text.empty()) {
			info(text);
		}
	}
	if (host.renderer && host.game) {
		const auto memory = count_memory(stats, host.renderer->largest_assets(host.game->resources(), max_largest_assets), host.game->content());
		info("memory: " + memory_text(memory));
		if (const auto held = memory.gpu.texture_bytes + memory.gpu.mesh_bytes; held != host.assets_said) {
			host.assets_said = held;
			info("memory, " + largest_text(memory));
		}
	}
}

// The frames that time_pictures asked for, timed one after the other while the game waits; true while it does.
bool time_pictures(Host &host, unsigned width, unsigned height)
{
	auto &timing = *host.timing;
	if (!timing.measuring()) {
		return false;
	}
	timing.step([&](const renderer::FrameSnapshot &shot, renderer::PicturePart part, unsigned count) {
		return host.renderer->time_pictures(shot, host.game->resources(), ImGui::GetDrawData(), width, height, part, count);
	});
	if (timing.done()) {
		const auto [w, h] = host.renderer->viewport_extent();
		for (const auto &line : timing.lines(std::to_string(w) + "x" + std::to_string(h), std::to_string(width) + "x" + std::to_string(height))) {
			info(line);
		}
		host.renderer->end_timing();
		info("The pictures are timed");
		host.last = std::chrono::steady_clock::now(); // The game goes on from where it waited.
		begin_fps_window(host);
	}
	return true;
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
	using clock = std::chrono::steady_clock;
	const auto ms_since = [](clock::time_point from) { return std::chrono::duration<double, std::milli>(clock::now() - from).count(); };
	const auto now = clock::now();
	const auto elapsed = now - host.last;
	host.last = now;

	auto &io = ImGui::GetIO();
	io.DisplaySize = {float(width), float(height)};
	io.DeltaTime = std::max(1e-4f, std::chrono::duration<float>(elapsed).count());
	io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
	io.AddMousePosEvent(host.touch.ui_x(), host.touch.ui_y());
	io.AddMouseButtonEvent(0, host.touch.ui_down());

	PlayerGame *game = host.game.get();
	if (game && !game->load_failure().empty()) {
		host.fatal = game->load_failure();
		error(host.fatal);
		host.game.reset();
		game = nullptr;
	}
	const bool was_loading = game && game->loading();
	if (game && !was_loading && host.autoplay && host.focused) {
		// A game that is measured with nobody's finger on it (the phone may refuse touches sent over adb).
		host.autoplay = false;
		if (const auto played = game->choose(Choice::Play); !played) {
			warn("The autopilot could not press Play: " + played.error().message);
		} else {
			info("The autopilot pressed Play");
		}
		begin_fps_window(host);
	}
	if (game && !was_loading && host.graphics.resume && host.resume.wants(game->screen(), host.focused)) {
		if (const auto resumed = game->choose(Choice::Resume); !resumed) {
			warn("The game could not be resumed: " + resumed.error().message);
		} else {
			info("Resumed by itself, back in front");
		}
		begin_fps_window(host);
	}
	if (host.fill.running() && !was_loading) {
		for (const auto &line : host.fill.step(std::size_t(host.renderer->stats().gpu_bytes()), now)) {
			info(line);
		}
	}
	if (game) {
		use_game_input(host, *game);
		if (host.graphics.skinned >= 0) {
			game->run().horde_drawing().options.skinned_budget = std::size_t(host.graphics.skinned); // Each run has its own.
		}
	}
	layout_controls(host, float(width), float(height));
	const bool live = game && !was_loading && game->screen() == Screen::Playing;
	if (live != host.controls_live) {
		// Into or out of play: fingers keep no stale role, and nothing stays held.
		host.controls_live = live;
		host.touch.reset();
		host.map.release_all();
		(void)host.map.take();
	}
	if (game) {
		if (live) {
			feed_controls(host, *game, double(io.DeltaTime));
		}
		const auto updating = clock::now();
		if (!host.timing || !host.timing->measuring()) {
			game->update(elapsed);
		}
		host.update_ms += ms_since(updating);
		if (auto *g = game->game()) {
			g->update_view();
		}
		// What can be done now, on buttons: drawn below, and pressed from the next frame on.
		const auto *chooser = game->run().chooser();
		host.controls.show_offer(chooser ? &chooser->offer() : nullptr, game->run().scripts() != nullptr);
		for (const auto &m : game->take_messages()) {
			info("game: " + m);
		}
		for (const auto &load : game->take_load_reports()) {
			info(load_text(load));
			begin_fps_window(host); // How fast it draws is asked of the game, not of its loading.
		}
	}
	const bool loading = game && game->loading();

	auto mark = clock::now();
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
		hud_problem(draw, origin, size, unit, host.fatal.c_str());
	} else if (game->loading_screen()) {
		hud_loading(draw, origin, size, unit, game->settings().name.c_str(), game->loading_fraction());
	} else if (loading) {
		ImGui::Image(ImTextureRef(host.renderer->viewport_texture()), size, {0, 1}, {1, 0}); // A moment: the last picture stays.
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
			if (const auto *chooser = game->run().chooser()) {
				auto page = page_picture(*host.renderer, game->content(), chooser);
				page.room = page_room(host.controls, origin, size);
				if (screen == Screen::Playing) {
					hud.list = draw_page(draw, origin, size, chooser->offer(), {}, page);
				}
			}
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
			const bool things = game->input_bindings()->action_index(gameplay::interact_action).has_value();
			const std::string keys = hud_touch_keys(host.controls.layout(), things);
			hud_centered(draw, {center.x, origin.y + size.y - 30 * unit}, 14 * unit, IM_COL32(190, 200, 215, 255), keys.c_str(), size.x * 0.9f);
		} else if (screen == Screen::Playing) {
			if (host.controls_live) {
				draw_touch_controls(draw, host.controls, host.touch.move(), target_on_screen(*game, origin, size));
			}
			// The pause button, top right.
			const float s = gameplay::touch_pause_size * unit, margin = gameplay::touch_pause_margin * unit;
			ImGui::SetCursorScreenPos({origin.x + size.x - s - margin, origin.y + margin});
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
	host.ui_ms += ms_since(mark);

	bool drawn = false;
	if (loading) {
		drawn = host.renderer->render_ui(ImGui::GetDrawData(), unsigned(width), unsigned(height));
		for (const auto &issue : host.renderer->take_issues()) {
			warn(issue);
		}
		if (drawn) {
			++host.frames;
			host.loading->drawn(true);
		} else {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return;
	}
	if (game) {
		mark = clock::now();
		auto f = game->frame(double(width) / double(height));
		host.build_ms += ms_since(mark);
		if (f && host.timing && game->screen() == Screen::Playing) {
			host.timing->offer(f.value(), game->timing().ticks);
			if (time_pictures(host, unsigned(width), unsigned(height))) {
				return;
			}
		}
		mark = clock::now();
		drawn = f && host.renderer->render(*f.value(), game->resources(), ImGui::GetDrawData(), unsigned(width), unsigned(height));
		host.render_ms += ms_since(mark);
		for (const auto &issue : host.renderer->take_issues()) {
			warn(issue);
		}
	} else {
		// Nothing but the message: an empty scene behind it.
		static const renderer::ResourceRegistry nothing;
		host.renderer->resize_viewport(16, 16);
		drawn = host.renderer->render({}, nothing, ImGui::GetDrawData(), unsigned(width), unsigned(height));
	}
	if (drawn) {
		++host.frames;
		if (const bool counting = !host.loading->complete(); counting && game) {
			host.loading->drawn(false);
			if (host.loading->complete()) {
				info(host.loading->text());
			}
		}
		if (!host.first_frame_logged) {
			host.first_frame_logged = true;
			const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - host.started).count();
			info("First frame after " + std::to_string(ms) + " ms, " + std::to_string(width) + "x" + std::to_string(height));
			info(system_bars_hidden() ? std::string("The system bars are hidden") : "The system bars stay: " + system_bars_problem());
		}
		++host.fps_frames;
		if (host.last_drawn != clock::time_point{}) {
			host.slowest_ms = std::max(host.slowest_ms, ms_since(host.last_drawn));
		}
		host.last_drawn = clock::now();
	} else {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	// Every ten seconds, how fast it is drawing, for the log.
	if (clock::now() - host.fps_from >= std::chrono::seconds(10)) {
		log_fps(host);
		begin_fps_window(host);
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
		const auto takes = host.renderer->texture_formats();
		info("Compressed textures: " + renderer::describe(takes));
		if (host.game && host.files) {
			if (auto problem = textures_problem(*host.files, takes); !problem.empty()) {
				host.fatal = std::move(problem);
				error(host.fatal);
				host.game.reset();
			}
		}
		if (host.game) {
			host.game->prepare_again(); // Nothing of it is on this renderer yet.
		}
	} catch (const std::exception &e) {
		host.fatal = std::string("The graphics could not start: ") + e.what();
		error(host.fatal);
	}
}

// Without a window no frame is drawn, so what the memory test holds is given back from here.
void end_memory_test(Host &host, const char *why)
{
	for (const auto &line : host.fill.end(why)) {
		info(line);
	}
}

void went_away(Host &host, const char *why)
{
	end_memory_test(host, why);
	host.touch.reset();
	if (host.game) {
		host.resume.away(host.game->screen());
		host.game->focus_lost();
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
		went_away(host, "the app lost its window");
		break;
	case APP_CMD_LOST_FOCUS:
	case APP_CMD_PAUSE:
		host.focused = false;
		went_away(host, "the app lost the front");
		break;
	case APP_CMD_GAINED_FOCUS:
		host.focused = true;
		host.last = std::chrono::steady_clock::now();
		break;
	case APP_CMD_LOW_MEMORY:
		end_memory_test(host, "Android warned that memory is low"); // First of all.
		warn("Android says the phone is low on memory" +
			 (host.renderer && host.game ? ": " + memory_text(count_memory(host.renderer->stats(), {}, host.game->content())) : std::string()));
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
	host.loading.emplace(host.started);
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
	host.graphics = phone_graphics(app, {}); // The game's own numbers come with its pack, below.
	host.autoplay = host.graphics.autopilot;
	if (host.autoplay) {
		// Nobody touches a game that plays itself: without this the phone's screen goes off after a while, and it pauses.
		ANativeActivity_setWindowFlags(app->activity, AWINDOW_FLAG_KEEP_SCREEN_ON, 0);
	}
	start_imgui(host);

	bool graphics_said = false;
	try {
		if (auto problem = unpack(host); !problem.empty()) {
			host.fatal = "Its files could not be unpacked: " + problem;
		} else if (auto files = open_game_pack(host.storage / "Game.pak"); !files) {
			host.fatal = files.error().message;
		} else {
			host.graphics = phone_graphics(app, files.value().settings.phone);
			info(describe(host.graphics));
			graphics_said = true;
			host.files = files.value();
			if (auto opened = PlayerGame::open(with_scene(std::move(files.value()), host.graphics.scene), false, {}, Loading::InSteps); !opened) {
				host.fatal = opened.error().message;
			} else {
				host.game = std::move(opened.value());
				host.game->set_preparer([&host](const renderer::Frame &frame, const renderer::ResourceRegistry &registry, std::chrono::nanoseconds budget) {
					return host.renderer->prepare(*frame, registry, budget); // Only frame() loads, and it needs the renderer too.
				});
				runtime::ScenePartsOptions limits;
				limits.ambient_occlusion = false;
				limits.bloom = false;
				limits.max_shadow_quality = static_cast<ShadowQuality>(host.graphics.shadows);
				limits.max_shadow_distance = host.graphics.shadow_distance;
				host.game->set_view_limits(limits);
				host.game->set_highlight(false); // 3 ms a frame on the phone (docs/evidence/m14-baseline).
				if (!host.graphics.time_pictures.empty()) {
					host.timing.emplace(PictureTimingOptions{.ticks = host.graphics.time_pictures});
				}
				if (host.graphics.fill_memory) {
					host.fill.start(host.graphics.fill_memory, std::chrono::steady_clock::now());
				}
				info("Opened " + host.game->settings().name + " " + host.game->settings().version + ", scene " + host.game->scene_name());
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
			if (!host.game) {
				host.renderer.reset(); // Not even the message can be drawn: until the next window nothing is tried again.
			}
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
