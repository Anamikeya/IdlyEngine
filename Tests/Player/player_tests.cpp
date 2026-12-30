// The standalone player without its window (Milestone 7, slice 3): the settings it keeps, its log, the game's files
// from a folder and from a pack, damaged and missing packs, and the screens a person moves between with the run behind
// them. The real sample, scene, physics, game and scripts; no window, GPU or ImGui.
#include "engine/test/test.h"

#include <engine/assets/block_texture.h>
#include <engine/assets/content_pack.h>
#include <engine/package/cook.h>
#include <engine/physics/scene_physics.h>
#include <engine/player/game_hud.h>
#include <engine/player/log_file.h>
#include <engine/player/memory_fill.h>
#include <engine/player/picture_timing.h>
#include <engine/player/player_game.h>
#include <engine/player/resume_when_back.h>
#include <engine/player/run_logs.h>
#include <engine/player/user_settings.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace engine;
using namespace engine::player;
namespace fs = std::filesystem;

namespace {

const fs::path sample = fs::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter";

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
bool any_contains(const std::vector<std::string>& lines, const std::string& part)
{
	return std::ranges::any_of(lines, [&](const std::string& line) { return contains(line, part); });
}

fs::path fresh_folder(const std::string& name)
{
	const auto folder = fs::temp_directory_path() / ("engine-player-" + name);
	fs::remove_all(folder);
	fs::create_directories(folder);
	return folder;
}

std::string file_text(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	std::ostringstream text;
	text << in.rdbuf();
	return text.str();
}

runtime::ProjectSettings sample_settings()
{
	const auto read = runtime::read_project_settings(sample);
	ENGINE_REQUIRE(static_cast<bool>(read));
	return read.value();
}

// The sample cooked into a pack, as Package Project ships it.
fs::path cooked_sample(const fs::path& folder)
{
	const auto plan = package::plan_cook(sample, sample_settings());
	ENGINE_REQUIRE(plan.ok());
	const auto pack = folder / "Physics Shooter.pak";
	ENGINE_REQUIRE(static_cast<bool>(package::write_cooked_pack(plan, pack)));
	return pack;
}

std::unique_ptr<PlayerGame> open_sample()
{
	auto files = open_game_folder(sample);
	ENGINE_REQUIRE(static_cast<bool>(files));
	auto game = PlayerGame::open(std::move(files.value()));
	ENGINE_REQUIRE(static_cast<bool>(game));
	return std::move(game.value());
}

void play(PlayerGame& game, int ticks)
{
	for (int i = 0; i < ticks; ++i) game.update(runtime::PlaySession::fixed_step);
}

} // namespace

ENGINE_TEST(user_settings_start_from_the_project_and_survive_a_round_trip)
{
	auto project = sample_settings();
	project.window_width = 1280;
	project.window_height = 720;
	project.fullscreen = true;
	project.vsync = false;
	const auto defaults = default_user_settings(project);
	ENGINE_CHECK_EQ(defaults.width, 1280);
	ENGINE_CHECK_EQ(defaults.height, 720);
	ENGINE_CHECK(defaults.fullscreen && !defaults.vsync && defaults.mouse_sensitivity == 1 && !defaults.invert_y);

	UserSettings chosen;
	chosen.width = 1920;
	chosen.height = 1080;
	chosen.fullscreen = false;
	chosen.vsync = true;
	chosen.mouse_sensitivity = 0.35;
	chosen.invert_y = true;
	const auto text = write_user_settings(chosen);
	ENGINE_CHECK(contains(text, "[display]\nwidth = 1920\nheight = 1080\nfullscreen = 0\nvsync = 1\n"));
	ENGINE_CHECK(contains(text, "[controls]\nmouse_sensitivity = 0.35\ninvert_y = 1\n"));
	std::vector<std::string> problems;
	ENGINE_CHECK(parse_user_settings(text, defaults, &problems) == chosen);
	ENGINE_CHECK(problems.empty());

	// Written to a folder and read back; nothing is left beside it.
	const auto folder = fresh_folder("settings") / "Physics Shooter";
	ENGINE_CHECK(load_user_settings(folder, defaults) == defaults); // No file yet.
	ENGINE_REQUIRE(static_cast<bool>(save_user_settings(folder, chosen)));
	ENGINE_CHECK(load_user_settings(folder, defaults) == chosen);
	chosen.mouse_sensitivity = 2;
	ENGINE_REQUIRE(static_cast<bool>(save_user_settings(folder, chosen)));
	ENGINE_CHECK(load_user_settings(folder, defaults) == chosen);
	std::vector<std::string> names;
	for (const auto& entry : fs::directory_iterator(folder)) names.push_back(path_text(entry.path().filename()));
	ENGINE_CHECK(names == std::vector<std::string>{"settings.ini"});
	fs::remove_all(folder.parent_path());
}

ENGINE_TEST(a_damaged_settings_file_keeps_the_defaults_for_what_it_cannot_use)
{
	UserSettings defaults;
	const char* text =
		"# a person's edits\r\n"
		"[display]\r\n"
		"width = 1280\r\n"
		"height = 100\r\n"      // Too small.
		"fullscreen = maybe\r\n"
		"vsync = 0\r\n"
		"width = 1600\r\n"      // Twice: the first is kept.
		"colour = blue\r\n"
		"[controls]\r\n"
		"mouse_sensitivity = 9\r\n" // Above 5.
		"invert_y = true\r\n"
		"no equals sign\r\n"
		"[audio]\r\n"
		"volume = 3\r\n";
	std::vector<std::string> problems;
	const auto s = parse_user_settings(text, defaults, &problems);
	ENGINE_CHECK_EQ(s.width, 1280);
	ENGINE_CHECK_EQ(s.height, defaults.height);
	ENGINE_CHECK_EQ(s.fullscreen, defaults.fullscreen);
	ENGINE_CHECK(!s.vsync);
	ENGINE_CHECK_EQ(s.mouse_sensitivity, defaults.mouse_sensitivity);
	ENGINE_CHECK(s.invert_y);
	for (const auto* part : {"'height' cannot be '100'", "'fullscreen' cannot be 'maybe'", "'width' is set twice", "Unknown setting 'colour'",
	                         "'mouse_sensitivity' cannot be '9'", "Line 12 has no '='", "Unknown section [audio]", "Unknown setting 'volume' in [audio]"})
		ENGINE_CHECK(any_contains(problems, part));
	ENGINE_CHECK_EQ(problems.size(), std::size_t{8});
	// Nothing at all, or rubbish: the defaults, and the game still starts.
	ENGINE_CHECK(parse_user_settings("", defaults) == defaults);
	ENGINE_CHECK(parse_user_settings(std::string(1000, '\xff'), defaults) == defaults);
}

ENGINE_TEST(the_settings_screen_offers_sizes_that_fit_the_screen_and_the_current_one)
{
	const auto sizes = offered_resolutions(1920, 1080, {1600, 900});
	ENGINE_CHECK(sizes.front() == std::make_pair(1280, 720));
	ENGINE_CHECK(sizes.back() == std::make_pair(1920, 1080));
	ENGINE_CHECK(std::ranges::find(sizes, std::make_pair(1600, 900)) != sizes.end());
	ENGINE_CHECK(std::ranges::none_of(sizes, [](const auto& s) { return s.first > 1920 || s.second > 1080; }));
	ENGINE_CHECK(std::ranges::is_sorted(sizes, [](const auto& a, const auto& b) { return std::int64_t(a.first) * a.second < std::int64_t(b.first) * b.second; }));
	// A size the person chose that is not a common one stays on the list.
	const auto odd = offered_resolutions(1366, 768, {1000, 700});
	ENGINE_CHECK(std::ranges::find(odd, std::make_pair(1000, 700)) != odd.end());
	ENGINE_CHECK(odd.back() == std::make_pair(1366, 768));
}

ENGINE_TEST(the_log_is_one_file_a_day_with_each_run_added_to_it)
{
	const auto folder = fresh_folder("log");
	const auto name = log_file_name(std::chrono::system_clock::now());
	ENGINE_CHECK_EQ(name.size(), std::string("2026-11-07.log").size());
	ENGINE_CHECK(name.ends_with(".log") && name[4] == '-' && name[7] == '-');
	{
		LogFile log;
		ENGINE_REQUIRE(log.open(folder, "Physics Shooter 1.0, from the test"));
		ENGINE_CHECK(log.file() == folder / "Logs" / name);
		log.write("error", "The scene a.scene cannot be read\nsecond line");
	}
	{
		LogFile log;
		ENGINE_REQUIRE(log.open(folder, "the second run"));
		log.write("info", "again");
	}
	const auto text = file_text(folder / "Logs" / name);
	ENGINE_CHECK(contains(text, "start  Physics Shooter 1.0, from the test\n"));
	ENGINE_CHECK(contains(text, "error  The scene a.scene cannot be read\n                    second line\n"));
	ENGINE_CHECK(contains(text, "start  the second run\n"));
	ENGINE_CHECK(contains(text, "info   again\n"));
	ENGINE_CHECK(text.find("the second run") > text.find("second line")); // Added, not replaced.
	fs::remove_all(folder);
}

ENGINE_TEST(the_game_opens_from_its_folder_and_from_its_pack_alike)
{
	const auto folder = fresh_folder("pack");
	const auto pack = cooked_sample(folder);
	auto from_folder = open_game_folder(sample);
	auto from_pack = open_game_pack(pack);
	ENGINE_REQUIRE(static_cast<bool>(from_folder) && static_cast<bool>(from_pack));
	ENGINE_CHECK(from_folder.value().settings == from_pack.value().settings);
	ENGINE_CHECK_EQ(from_pack.value().settings.name, std::string("Physics Shooter"));
	ENGINE_CHECK_EQ(from_pack.value().where, path_text(pack));
	const auto a = read_game_scene(*from_folder.value().root, "physics_shooter.scene");
	const auto b = read_game_scene(*from_pack.value().root, "physics_shooter.scene");
	ENGINE_REQUIRE(static_cast<bool>(a) && static_cast<bool>(b));
	ENGINE_CHECK(a.value() == b.value());
	// The pack's game plays: its start screen, then Play.
	auto game = PlayerGame::open(std::move(from_pack.value()));
	ENGINE_REQUIRE(static_cast<bool>(game));
	auto& g = *game.value();
	ENGINE_REQUIRE(g.game() != nullptr);
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Play)));
	play(g, 60);
	ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{60});
	const auto frame = g.frame(16.0 / 9);
	ENGINE_REQUIRE(static_cast<bool>(frame));
	ENGINE_CHECK(!frame.value()->objects.empty());
	const auto messages = g.take_messages();
	for (const auto& m : messages) std::fprintf(stderr, "%s\n", m.c_str());
	ENGINE_CHECK(messages.empty()); // Every asset found, and no script error.
	game.value().reset();
	fs::remove_all(folder);
}

ENGINE_TEST(a_pack_for_the_other_kind_of_chip_is_told_apart)
{
	const auto folder = fresh_folder("other-chip");
	const std::string project = "ENGINE_PROJECT 1\nname \"Chips\"\nstart_scene \"a.scene\"\n";
	const auto packed = [&](const std::string& name, std::vector<assets::BlockFormat> formats, const std::string& damaged = {}) {
		std::vector<assets::PackFile> files{{"Game.project", std::vector<std::uint8_t>(project.begin(), project.end())}};
		for (std::size_t i = 0; i < formats.size(); ++i) {
			assets::BlockTexture one;
			one.use = formats[i] == assets::BlockFormat::Bc5 ? assets::TextureUse::Normal : assets::TextureUse::Color;
			one.format = formats[i];
			one.width = one.height = 1;
			one.blocks.assign(assets::block_bytes(one.format), 0);
			files.push_back({"Textures/" + std::to_string(i) + ".btex", assets::write_block_texture(one)});
		}
		if (!damaged.empty()) files.push_back({"Textures/x.btex", std::vector<std::uint8_t>(damaged.begin(), damaged.end())});
		ENGINE_REQUIRE(static_cast<bool>(assets::write_pack(folder / name, files)));
		auto opened = open_game_pack(folder / name);
		ENGINE_REQUIRE(static_cast<bool>(opened));
		return opened.value();
	};
	using assets::BlockFormat;
	renderer::TextureFormats pc, phone;
	pc.bc1_bc3 = pc.bc5 = pc.bc7 = true;
	phone.astc = phone.etc2 = true;
	const auto for_phones = packed("phones.pak", {BlockFormat::Astc6x6, BlockFormat::Astc5x5}), for_pcs = packed("pcs.pak", {BlockFormat::Bc5, BlockFormat::Bc1});
	ENGINE_CHECK_EQ(textures_problem(for_phones, phone), std::string());
	ENGINE_CHECK_EQ(textures_problem(for_pcs, pc), std::string());
	ENGINE_CHECK_EQ(textures_problem(for_phones, pc),
		std::string("This game was packaged for phones: its textures are compressed as ASTC, which this graphics chip cannot draw. Package it again with --textures bc for a PC, or with --textures none."));
	ENGINE_CHECK_EQ(textures_problem(for_pcs, phone),
		std::string("This game was packaged for PCs: its textures are compressed as BC, which this graphics chip cannot draw. Package it again with --textures astc for a phone, or with --textures none."));
	auto old_pc = pc;
	old_pc.bc5 = false; // Normal maps need it.
	ENGINE_CHECK(!textures_problem(for_pcs, old_pc).empty());
	// Nothing compressed fits every chip, and one damaged texture is the renderer's to tell of.
	ENGINE_CHECK_EQ(textures_problem(packed("plain.pak", {}), renderer::TextureFormats{}), std::string());
	ENGINE_CHECK_EQ(textures_problem(packed("damaged.pak", {}, "no texture"), phone), std::string());
	const auto project_folder = open_game_folder(sample);
	ENGINE_REQUIRE(static_cast<bool>(project_folder));
	ENGINE_CHECK_EQ(textures_problem(project_folder.value(), renderer::TextureFormats{}), std::string());
	fs::remove_all(folder);
}

ENGINE_TEST(a_missing_or_damaged_pack_is_refused_with_what_to_do)
{
	const auto folder = fresh_folder("damaged");
	const auto missing = open_game_pack(folder / "Physics Shooter.pak");
	ENGINE_CHECK(!missing && missing.error().code == ErrorCode::NotFound);
	ENGINE_CHECK(contains(missing.error().message, "Physics Shooter.pak") && contains(missing.error().message, "copy the whole folder"));

	const auto pack = cooked_sample(folder);
	auto bytes = [&] {
		std::ifstream in(pack, std::ios::binary);
		return std::vector<char>(std::istreambuf_iterator<char>(in), {});
	}();
	const auto write = [&](const std::vector<char>& data) {
		std::ofstream out(pack, std::ios::binary | std::ios::trunc);
		out.write(data.data(), std::streamsize(data.size()));
	};
	// A changed byte in the middle, in some asset's bytes: the pack's hashes find it.
	auto changed = bytes;
	changed[changed.size() / 2] = char(changed[changed.size() / 2] ^ 0x5a);
	write(changed);
	auto damaged = open_game_pack(pack);
	ENGINE_REQUIRE(static_cast<bool>(damaged)); // The index is whole: the file whose bytes changed is refused when it is read.
	auto opened = PlayerGame::open(std::move(damaged.value()));
	std::string said = opened ? std::string() : opened.error().message;
	if (opened) {
		for (int i = 0; i < 3; ++i) (void)opened.value()->frame(16.0 / 9);
		for (const auto& m : opened.value()->take_messages()) said += m + '\n';
		opened.value().reset();
	}
	ENGINE_CHECK(contains(said, "does not match its hash"));
	// A cut-off pack, and a header that is not a pack's.
	write(std::vector<char>(bytes.begin(), bytes.begin() + std::ptrdiff_t(bytes.size() / 3)));
	const auto cut = open_game_pack(pack);
	ENGINE_CHECK(!cut && contains(cut.error().message, "is damaged") && contains(cut.error().message, "Copy the game's folder again"));
	auto header = bytes;
	header[0] = 'X';
	write(header);
	const auto not_a_pack = open_game_pack(pack);
	ENGINE_CHECK(!not_a_pack && contains(not_a_pack.error().message, "is damaged"));
	fs::remove_all(folder);
}

ENGINE_TEST(the_start_screen_waits_with_the_run_at_its_first_tick)
{
	auto game = open_sample();
	auto& g = *game;
	ENGINE_CHECK(g.screen() == Screen::Start);
	ENGINE_CHECK((g.choices() == std::vector<Choice>{Choice::Play, Choice::Settings, Choice::Quit}));
	ENGINE_CHECK(!g.wants_mouse());
	ENGINE_CHECK(g.run().paused());
	ENGINE_REQUIRE(g.game() != nullptr);
	ENGINE_CHECK(g.game()->phase() == gameplay::GamePhase::Ready);
	play(g, 30);
	ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{0});
	ENGINE_CHECK(static_cast<bool>(g.frame(16.0 / 9))); // The scene shows behind the menu.
	// What the screen does not offer changes nothing.
	ENGINE_CHECK(!g.choose(Choice::Resume));
	ENGINE_CHECK(!g.choose(Choice::Back));
	g.escape();
	ENGINE_CHECK(g.screen() == Screen::Start);
	// Settings, and back where it came from.
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Settings)));
	ENGINE_CHECK(g.screen() == Screen::Settings && g.settings_return() == Screen::Start);
	ENGINE_CHECK((g.choices() == std::vector<Choice>{Choice::Back}));
	g.escape();
	ENGINE_CHECK(g.screen() == Screen::Start);
	ENGINE_CHECK_EQ(g.runs(), std::uint64_t{1});
}

ENGINE_TEST(play_pause_settings_restart_and_the_start_screen)
{
	auto game = open_sample();
	auto& g = *game;
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Play)));
	ENGINE_CHECK(g.screen() == Screen::Playing && g.wants_mouse());
	ENGINE_CHECK(g.game()->phase() == gameplay::GamePhase::Playing);
	ENGINE_CHECK(g.choices().empty());
	// The input reaches the run while playing: forward for a second moves the player.
	const auto player = g.game()->player();
	const auto start = g.run().scene().world_transform(player)->matrix;
	gameplay::InputFrame forward;
	forward.held[std::size_t(gameplay::Action::MoveForward)] = true;
	for (int i = 0; i < 60; ++i) {
		g.set_input(forward);
		g.update(runtime::PlaySession::fixed_step);
	}
	ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{60});
	const auto moved = g.run().scene().world_transform(player)->matrix;
	ENGINE_CHECK(std::abs(moved[12] - start[12]) + std::abs(moved[14] - start[14]) > 1.0);

	// Esc pauses: the run stops, and what was held is let go.
	g.escape();
	ENGINE_CHECK(g.screen() == Screen::Paused && !g.wants_mouse() && g.run().paused());
	ENGINE_CHECK(g.game()->phase() == gameplay::GamePhase::Paused);
	ENGINE_CHECK((g.choices() == std::vector<Choice>{Choice::Resume, Choice::Restart, Choice::Settings, Choice::StartScreen, Choice::Quit}));
	play(g, 30);
	ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{60});
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Settings)));
	ENGINE_CHECK(g.screen() == Screen::Settings && g.settings_return() == Screen::Paused);
	play(g, 30);
	ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{60}); // Still paused behind the settings.
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Back)));
	ENGINE_CHECK(g.screen() == Screen::Paused);
	g.escape(); // Esc again resumes.
	ENGINE_CHECK(g.screen() == Screen::Playing && g.game()->phase() == gameplay::GamePhase::Playing);
	const auto before_still = g.run().scene().world_transform(player)->matrix;
	play(g, 30); // Forward was let go on pause, so the player stands still.
	const auto still = g.run().scene().world_transform(player)->matrix;
	ENGINE_CHECK(std::abs(still[12] - before_still[12]) + std::abs(still[14] - before_still[14]) < 0.5);
	ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{90});

	// Losing the window pauses; input sent then is not passed on.
	g.focus_lost();
	ENGINE_CHECK(g.screen() == Screen::Paused);
	g.set_input(forward);
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Resume)));
	ENGINE_CHECK(g.screen() == Screen::Playing);

	// Restart: a fresh run, playing at once.
	ENGINE_CHECK(!g.choose(Choice::Settings)); // Not while playing.
	g.escape();
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Restart)));
	ENGINE_CHECK(g.screen() == Screen::Playing && g.runs() == 2 && g.run().ticks() == 0 && !g.run().paused());
	ENGINE_CHECK(g.game()->phase() == gameplay::GamePhase::Playing);
	const auto restarted = g.run().scene().world_transform(g.game()->player())->matrix;
	ENGINE_CHECK(restarted == start);
	play(g, 10);

	// The start screen: a fresh run waits again.
	g.escape();
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::StartScreen)));
	ENGINE_CHECK(g.screen() == Screen::Start && g.runs() == 3 && g.run().ticks() == 0 && g.run().paused());
	ENGINE_CHECK(g.game()->phase() == gameplay::GamePhase::Ready);
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Quit)));
	ENGINE_CHECK(g.quit());
}

// ---- Loading in steps (Milestone 14, slice 6c) ----

namespace {

// A game of two scenes, each with a falling crate and a script: the first asks for `next` at tick 30.
struct TwoScenes {
	fs::path folder;
	explicit TwoScenes(const std::string& test, const std::string& next = "two.scene")
		: folder(fresh_folder("in-steps-" + test))
	{
		fs::create_directories(folder / "Assets" / "Scripts");
		const auto write = [&](const char* file, const std::string& text) { std::ofstream(folder / file, std::ios::binary) << text; };
		write("Game.project", "ENGINE_PROJECT 1\nname \"Two Scenes\"\nstart_scene \"one.scene\"\npackage_scene \"two.scene\"\n");
		write("Assets/Scripts/Door.lua", "local S = {}\nfunction S:tick()\n\tif engine.ticks() == 30 then engine.game.load_scene(\"" + next + "\") end\nend\nfunction S:on_stop()\n\tprint(\"door stopped\")\nend\nreturn S\n");
		write("Assets/Scripts/Hello.lua", "local S = {}\nfunction S:start()\n\tprint(\"hello from \" .. engine.game.phase())\nend\nreturn S\n");
		const auto level = [](const std::string& script) {
			return "ENGINE_SCENE 8 5 4\nENTITY 1 0 \"Camera\" 0 2 8 0 0 0 1 1 1 1\nENTITY 2 0 \"Rules\" 0 0 0 0 0 0 1 1 1 1\nENTITY 3 0 \"Crate\" 0 30 0 0 0 0 1 1 1 1\n"
				"ENTITY 4 0 \"Script\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 5\nCAMERA 1 60 0.1 100 1\nBEHAVIOR 2 game_mode 1 time_limit 90\n"
				"BODY 3 dynamic 0 0 0 0 0 0 0 0 1 1 0 0\nCOLLIDER 3 box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 1 18446744073709551615\nSCRIPT 4 " + script + " 0\n";
		};
		write("one.scene", level("8167b41c20f16e01 \"Scripts/Door.lua\""));
		write("two.scene", level("8167b41c20f16e02 \"Scripts/Hello.lua\""));
	}
	~TwoScenes() { fs::remove_all(folder); }
	std::unique_ptr<PlayerGame> open(Loading how) const
	{
		auto files = open_game_folder(folder);
		ENGINE_REQUIRE(static_cast<bool>(files));
		auto game = PlayerGame::open(std::move(files.value()), false, {}, how);
		if (!game) std::fprintf(stderr, "%s\n", game.error().message.c_str());
		ENGINE_REQUIRE(static_cast<bool>(game));
		return std::move(game.value());
	}
};

// Puts a frame "on the GPU" in so many calls.
struct SlowGpu {
	int calls = 0, each = 10;
	void serve(PlayerGame& game)
	{
		game.set_preparer([this](const renderer::Frame&, const renderer::ResourceRegistry&, std::chrono::nanoseconds) {
			++calls;
			return calls % each == 0 ? 1.0 : double(calls % each) / each;
		});
	}
};
// Every physics world there can be, taken: a run cannot start then. No scene file that reads well has another way to fail.
struct NoWorldsLeft {
	std::vector<physics::ScenePhysics> taken;
	NoWorldsLeft()
	{
		while (taken.size() < 5000) {
			auto one = physics::ScenePhysics::create({});
			if (!one) return;
			taken.push_back(std::move(one.value()));
		}
		ENGINE_REQUIRE(false);
	}
};
double crate_height(PlayerGame& game) { return game.run().scene().world_transform(3)->matrix[13]; }

} // namespace

ENGINE_TEST(a_game_loads_in_steps_behind_a_bar_that_only_grows)
{
	auto files = open_game_folder(sample);
	ENGINE_REQUIRE(static_cast<bool>(files));
	auto opened = PlayerGame::open(std::move(files.value()), false, {}, Loading::InSteps);
	ENGINE_REQUIRE(static_cast<bool>(opened));
	auto& g = *opened.value();
	SlowGpu gpu;
	gpu.serve(g);
	ENGINE_CHECK(g.loading() && g.loading_screen()); // There is no picture to leave on the screen meanwhile.
	ENGINE_CHECK_EQ(g.runs(), std::uint64_t{0});
	g.update({}); // The screen first, and only then the first asset.
	ENGINE_CHECK_EQ(g.loading_fraction(), 0.0);
	ENGINE_CHECK(g.loading() && g.content().database()->cached_count() == 0);
	int updates = 1;
	double shown = 0;
	gameplay::InputFrame forward;
	forward.held[std::size_t(gameplay::Action::MoveForward)] = true;
	while (g.loading() && updates < 5000) {
		ENGINE_CHECK(g.choices().empty());
		ENGINE_CHECK(!g.choose(Choice::Play));
		g.escape(); // Nothing to pause.
		g.set_input(forward);
		g.update(std::chrono::seconds(5)); // However long it took, none of it is played.
		++updates;
		ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{0});
		ENGINE_CHECK(g.loading_fraction() >= shown && g.loading_fraction() <= 1);
		shown = g.loading_fraction();
	}
	ENGINE_REQUIRE(!g.loading());
	ENGINE_CHECK(updates >= gpu.each);
	ENGINE_CHECK_NEAR(shown, 1, 0);
	ENGINE_CHECK(!g.loading_screen());
	ENGINE_CHECK_EQ(g.runs(), std::uint64_t{1});
	const auto reports = g.take_load_reports();
	ENGINE_REQUIRE(reports.size() == 1);
	ENGINE_CHECK(!reports[0].failed);
	ENGINE_CHECK_EQ(reports[0].steps, std::size_t(updates));
	ENGINE_CHECK(reports[0].assets > 20 && !reports[0].slowest.what.empty());
	ENGINE_CHECK(load_text(reports[0]).starts_with("Loaded physics_shooter.scene in "));
	ENGINE_CHECK(g.take_load_reports().empty());
	// The start screen, as after loading at once.
	ENGINE_CHECK(g.screen() == Screen::Start && g.run().paused());
	ENGINE_CHECK((g.choices() == std::vector<Choice>{Choice::Play, Choice::Settings, Choice::Quit}));
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Play)));
	g.update(std::chrono::seconds(5)); // The last step's own time: not played either.
	ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{0});
	play(g, 30);
	ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{30});
	// Restart: all of it is there still, so it plays on in the same call, but for the frame the GPU is asked about.
	g.escape();
	gpu.each = 1;
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Restart)));
	ENGINE_CHECK_EQ(g.runs(), std::uint64_t{2});
	for (int i = 0; g.loading() && i < 100; ++i) g.update({});
	ENGINE_CHECK(g.screen() == Screen::Playing && !g.run().paused());
	ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{0});
}

ENGINE_TEST(a_script_goes_on_in_another_scene_the_same_in_steps_as_at_once)
{
	const TwoScenes project("same");
	std::vector<std::string> said[2];
	double height[2]{};
	for (const bool steps : {false, true}) {
		auto game = project.open(steps ? Loading::InSteps : Loading::AtOnce);
		auto& g = *game;
		SlowGpu gpu;
		if (steps) gpu.serve(g);
		for (int i = 0; g.loading() && i < 1000; ++i) g.update({});
		ENGINE_REQUIRE(!g.loading() && static_cast<bool>(g.choose(Choice::Play)));
		if (steps) g.update({}); // What came after loading counts no time.
		play(g, 30);
		if (steps) {
			// The new scene is on its way to the GPU: no tick of it runs, and for a moment no loading screen flashes.
			ENGINE_CHECK(g.loading() && !g.loading_screen());
			ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{0});
			for (int i = 0; g.loading() && i < 1000; ++i) g.update(runtime::PlaySession::fixed_step);
			ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{0});
			g.update(runtime::PlaySession::fixed_step);
		}
		ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{0});
		ENGINE_CHECK_EQ(g.scene_name(), std::string("two.scene"));
		ENGINE_CHECK(g.screen() == Screen::Playing);
		play(g, 40);
		ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{40});
		height[steps] = crate_height(g);
		said[steps] = g.take_messages();
		ENGINE_CHECK(g.take_refused_scenes().empty());
	}
	ENGINE_CHECK(height[0] < 29);
	ENGINE_CHECK_EQ(height[0], height[1]); // To the last bit.
	ENGINE_CHECK(any_contains(said[0], "door stopped") && any_contains(said[0], "hello from playing") && any_contains(said[0], "Scene: two.scene loaded"));
	ENGINE_CHECK(said[0] == said[1]);
}

ENGINE_TEST(a_scene_that_cannot_be_loaded_in_steps_leaves_the_game_where_it_is)
{
	for (const bool missing : {true, false}) {
		const TwoScenes project(missing ? "missing" : "unstarted", missing ? "three.scene" : "two.scene");
		std::vector<std::string> refused[2];
		for (const bool steps : {false, true}) {
			auto game = project.open(steps ? Loading::InSteps : Loading::AtOnce);
			auto& g = *game;
			for (int i = 0; g.loading() && i < 1000; ++i) g.update({});
			ENGINE_REQUIRE(!g.loading() && static_cast<bool>(g.choose(Choice::Play)));
			g.update({});
			std::optional<NoWorldsLeft> full;
			if (!missing) full.emplace();
			for (int i = 0; i < 1000 && g.run().ticks() < 45; ++i) g.update(runtime::PlaySession::fixed_step);
			ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{45});
			ENGINE_CHECK_EQ(g.scene_name(), std::string("one.scene"));
			ENGINE_CHECK(g.screen() == Screen::Playing && !g.loading());
			ENGINE_CHECK(g.load_failure().empty());
			refused[steps] = g.take_refused_scenes();
			// The log does not say that it was loaded. One that cannot be read never was on its way.
			const auto reports = g.take_load_reports();
			ENGINE_CHECK_EQ(reports.size(), std::size_t(!steps ? 0 : missing ? 1 : 2));
			for (const auto& report : reports) {
				const bool start = report.scene == "one.scene";
				ENGINE_CHECK_EQ(report.failed, !start);
				const auto text = load_text(report);
				ENGINE_CHECK(text.starts_with(start ? "Loaded one.scene in " : "Could not start two.scene, loaded in "));
				ENGINE_CHECK_EQ(contains(text, "the run started in"), start);
			}
		}
		ENGINE_REQUIRE(refused[0].size() == 1);
		ENGINE_CHECK(contains(refused[0][0], missing ? "three.scene" : "cannot start"));
		ENGINE_CHECK(refused[0] == refused[1]);
	}
}

ENGINE_TEST(a_start_scene_that_cannot_start_says_so_after_loading)
{
	const TwoScenes project("start");
	auto files = open_game_folder(project.folder);
	ENGINE_REQUIRE(static_cast<bool>(files));
	auto game = project.open(Loading::InSteps);
	const NoWorldsLeft full;
	const auto at_once = PlayerGame::open(files.value());
	ENGINE_REQUIRE(!at_once);
	for (int i = 0; game->loading() && i < 1000; ++i) game->update({});
	ENGINE_CHECK(!game->loading());
	ENGINE_CHECK_EQ(game->load_failure(), at_once.error().message);
	const auto reports = game->take_load_reports();
	ENGINE_REQUIRE(reports.size() == 1);
	ENGINE_CHECK(reports[0].failed && load_text(reports[0]).starts_with("Could not start one.scene, loaded in "));
	ENGINE_CHECK(game->choices().empty());
}

ENGINE_TEST(a_window_lost_or_closed_while_loading_pauses_or_ends_the_game)
{
	const TwoScenes project("lost");
	for (const bool closed : {false, true}) {
		auto game = project.open(Loading::InSteps);
		auto& g = *game;
		SlowGpu gpu;
		gpu.serve(g);
		g.focus_lost(); // On the way to the start screen: nothing to pause.
		for (int i = 0; g.loading() && i < 1000; ++i) g.update({});
		ENGINE_CHECK(g.screen() == Screen::Start);
		ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Play)));
		g.update({});
		play(g, 30);
		ENGINE_REQUIRE(g.loading());
		if (closed) {
			ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Quit)));
			ENGINE_CHECK(g.quit() && !g.loading());
			continue;
		}
		g.focus_lost();
		for (int i = 0; g.loading() && i < 1000; ++i) g.update({});
		ENGINE_CHECK_EQ(g.scene_name(), std::string("two.scene"));
		ENGINE_CHECK(g.screen() == Screen::Paused && g.run().paused());
		play(g, 10);
		ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{0});
		ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Resume)));
		play(g, 10);
		ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{10});
		// Android made the renderer again: the same run waits until the new one has everything, a loading screen before it.
		const int before = gpu.calls;
		g.prepare_again();
		ENGINE_CHECK(g.loading() && g.loading_screen());
		for (int i = 0; g.loading() && i < 1000; ++i) g.update(runtime::PlaySession::fixed_step);
		ENGINE_CHECK_EQ(gpu.calls - before, gpu.each);
		ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{10});
		ENGINE_CHECK_EQ(g.scene_name(), std::string("two.scene"));
	}
}

ENGINE_TEST(the_loading_log_counts_the_pictures_and_the_games_first)
{
	using namespace std::chrono_literals;
	const auto start = std::chrono::steady_clock::time_point{} + 1h;
	LoadingLog log(start);
	log.drawn(true, start + 300ms);
	log.drawn(true, start + 340ms);
	log.drawn(true, start + 940ms);
	log.drawn(false, start + 1000ms); // The game's own first, and the nine after it.
	for (int i = 1; i < 10; ++i) {
		ENGINE_CHECK(!log.complete());
		log.drawn(false, start + 1000ms + i * 120ms / 9);
	}
	ENGINE_CHECK(log.complete());
	log.drawn(false, start + 9s); // Counted no more, nor what loads later.
	log.drawn(true, start + 20s);
	ENGINE_CHECK_EQ(log.text(), std::string("First picture after 300 ms; the game's after 1000 ms; 3 pictures while loading, the longest 600 ms, 1 over 100 ms, 1 over 500 ms"));
	std::ostringstream lines;
	log.write(lines);
	const auto text = lines.str();
	ENGINE_CHECK(text.starts_with("loading_first_picture_ms 300\nloading_game_picture_ms 1000\nloading_pictures 3\nloading_longest_ms 600\nloading_over_100ms 1\nloading_over_500ms 1\nloading_picture_ms 40 600 60 "));
	// A game that was loaded at once has none.
	LoadingLog none(start);
	none.drawn(false, start + 1s);
	std::ostringstream nothing;
	none.write(nothing);
	ENGINE_CHECK(nothing.str().empty());
}

ENGINE_TEST(pictures_of_the_loading_screen_are_no_frames_of_the_game)
{
	using namespace std::chrono_literals;
	const renderer::RendererStats stats;
	PerformanceLog log;
	const auto made = log.began;
	std::this_thread::sleep_for(2ms);
	for (int i = 0; i < 30; ++i) log.loading(10ms, 500ms, 5ms);
	ENGINE_CHECK_EQ(log.loops, std::uint64_t{0});
	ENGINE_CHECK_EQ(log.frames, std::uint64_t{0});
	ENGINE_CHECK_EQ(log.update_ms_total, 0.0);
	ENGINE_CHECK(log.began > made); // Its times count from the game's first picture, not from the loading before it.
	const auto began = log.began;
	for (int i = 0; i < 12; ++i) log.rendered(true, 3ms, 1ms, 0ms, 4ms, stats, 0, 0);
	ENGINE_REQUIRE(log.cpu_frame_ms.size() == 1);
	ENGINE_CHECK_NEAR(log.cpu_frame_ms[0], 8, 1e-3);
	// A scene a script loads later: one long frame of the game, however many pictures of the loading screen it had.
	for (int i = 0; i < 20; ++i) log.loading(10ms, 30ms, 5ms);
	ENGINE_CHECK_EQ(log.frames, std::uint64_t{12});
	log.rendered(true, 3ms, 1ms, 0ms, 4ms, stats, 0, 0);
	ENGINE_REQUIRE(log.cpu_frame_ms.size() == 2 && log.frame_ms.size() == 2);
	ENGINE_CHECK_NEAR(log.cpu_frame_ms[1], 908, 1e-2);
	ENGINE_CHECK(log.began == began);
}

ENGINE_TEST(the_loading_screen_fits_on_every_screen)
{
	auto* context = ImGui::CreateContext();
	auto& io = ImGui::GetIO();
	io.IniFilename = nullptr;
	io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
	for (const ImVec2 screen : {ImVec2{1920, 1080}, ImVec2{1640, 720}, ImVec2{1280, 720}, ImVec2{3840, 2160}, ImVec2{640, 360}, ImVec2{200, 120}}) {
		io.DisplaySize = screen;
		ImGui::NewFrame();
		auto* draw = ImGui::GetBackgroundDrawList();
		float before = 0;
		for (const double fraction : {-1.0, 0.0, 0.01, 0.5, 0.99, 1.0, 7.0}) {
			const int from = draw->VtxBuffer.Size;
			hud_loading(draw, {0, 0}, screen, std::max(screen.y / 900, 0.5f), "The House at the End of the Long Road by the River", fraction);
			// After the four corners of the ground: everything inside the picture, the bar never shorter than it was.
			float right = 0;
			for (int i = from; i < draw->VtxBuffer.Size; ++i) {
				const auto& v = draw->VtxBuffer[i];
				if (v.pos.x < -0.5f || v.pos.x > screen.x + 0.5f || v.pos.y < -0.5f || v.pos.y > screen.y + 0.5f) {
					engine::test::report_failure(__FILE__, __LINE__, "something is drawn outside the picture");
					break;
				}
				if (v.col == IM_COL32(255, 205, 90, 255)) right = std::max(right, v.pos.x);
			}
			ENGINE_CHECK(right >= before && right > screen.x * 0.15f && right < screen.x * 0.85f);
			before = right;
		}
		ImGui::EndFrame();
	}
	ImGui::DestroyContext(context);
}

ENGINE_TEST(a_timed_run_plays_a_run_of_its_own_from_the_start)
{
	// Milestone 12, slice 0: Play resumes the run behind the start screen, whose first frames were drawn there. A timed
	// run starts anew, so the renderer meets a scene it has not drawn and the start can be timed.
	auto game = open_sample();
	auto& g = *game;
	const auto waiting = g.frame(16.0 / 9);
	ENGINE_REQUIRE(static_cast<bool>(waiting));
	ENGINE_REQUIRE(static_cast<bool>(g.play_afresh()));
	ENGINE_CHECK(g.screen() == Screen::Playing);
	ENGINE_CHECK(g.game()->phase() == gameplay::GamePhase::Playing);
	ENGINE_CHECK_EQ(g.runs(), std::uint64_t{2});
	ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{0});
	ENGINE_CHECK(g.run_start_time().count() > 0);
	const auto played = g.frame(16.0 / 9);
	ENGINE_REQUIRE(static_cast<bool>(played));
	ENGINE_CHECK(played.value()->stamp.scene != waiting.value()->stamp.scene);
	play(g, 60);
	ENGINE_CHECK_EQ(g.run().ticks(), std::uint64_t{60});
}

ENGINE_TEST(a_game_won_or_lost_ends_on_its_own_screen)
{
	auto game = open_sample();
	auto& g = *game;
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Play)));
	play(g, 5);
	g.game()->win();
	play(g, 1);
	ENGINE_CHECK(g.screen() == Screen::Ended && !g.wants_mouse());
	ENGINE_CHECK(g.game()->phase() == gameplay::GamePhase::Won);
	ENGINE_CHECK((g.choices() == std::vector<Choice>{Choice::Restart, Choice::StartScreen, Choice::Quit}));
	g.escape(); // Nothing to pause.
	ENGINE_CHECK(g.screen() == Screen::Ended);
	const auto ticks = g.run().ticks();
	play(g, 10); // The world goes on behind the scores.
	ENGINE_CHECK(g.run().ticks() == ticks + 10);
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Restart)));
	ENGINE_CHECK(g.screen() == Screen::Playing && g.game()->phase() == gameplay::GamePhase::Playing && g.runs() == 2);
	g.game()->lose();
	play(g, 1);
	ENGINE_CHECK(g.screen() == Screen::Ended && g.game()->phase() == gameplay::GamePhase::Lost);
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::StartScreen)));
	ENGINE_CHECK(g.screen() == Screen::Start && g.game()->phase() == gameplay::GamePhase::Ready);
}

ENGINE_TEST(the_hud_of_a_game_without_a_time_limit_mentions_no_time_targets_or_weapon)
{
	gameplay::HudState hud;
	hud.timed = false;
	const std::string briefing = engine::player::hud_briefing(hud);
	ENGINE_CHECK(briefing.find("targets in") == std::string::npos);
	ENGINE_CHECK(briefing.find("seconds") == std::string::npos);
	const std::string controls = engine::player::hud_controls(hud);
	ENGINE_CHECK(controls.find("fire") == std::string::npos);
	ENGINE_CHECK(controls.find("reload") == std::string::npos);
	hud.phase = gameplay::GamePhase::Lost;
	const auto ending = engine::player::hud_ending(hud);
	ENGINE_CHECK_EQ(std::string(ending.title), std::string("GAME OVER"));
	ENGINE_CHECK(ending.detail.find("targets") == std::string::npos);
	// The timed game says what it did.
	hud.timed = true;
	hud.targets_total = 3;
	hud.time_limit = 90;
	const std::string timed = engine::player::hud_briefing(hud);
	ENGINE_CHECK(timed.find("Destroy all 3 targets in 90 seconds") != std::string::npos);
	ENGINE_CHECK_EQ(std::string(engine::player::hud_ending(hud).title), std::string("TIME'S UP"));
}

// Milestone 14, slice 7: a game with input lines of its own says its own keys on the start screen, by keyboard, gamepad and touch.
ENGINE_TEST(the_start_screen_says_the_game_s_own_keys)
{
	using engine::player::hud_keys;
	ENGINE_CHECK_EQ(hud_keys({}, false), std::string());
	ENGINE_CHECK_EQ(hud_keys(gameplay::InputBindings::shooter_defaults(), false), std::string()); // Its line is written by hand.
	gameplay::InputBindings own;
	for (const char* action : {"\"MoveForward\" key:W pad:DpadUp", "\"MoveBack\" key:S", "\"MoveLeft\" key:A", "\"MoveRight\" key:D", "\"Sprint\" key:LeftShift pad:LeftThumb", "\"Interact\" key:E pad:Y",
			 "\"InteractNext\" key:Tab pad:LeftBumper", "\"PutDown\" key:G pad:X", "\"Nowhere\" pad:B"}) {
		const auto line = gameplay::parse_input_action(action);
		ENGINE_REQUIRE(line);
		own.actions.push_back(line.value());
	}
	for (const char* axis : {"\"move_y\" keys:S,W pad:LeftY-", "\"look_x\" mouse:X pad:RightX", "\"look_y\" mouse:Y pad:RightY"}) {
		const auto line = gameplay::parse_input_axis(axis);
		ENGINE_REQUIRE(line);
		own.axes.push_back(line.value());
	}
	ENGINE_CHECK_EQ(hud_keys(own, false), std::string("W A S D move   |   Mouse look   |   E use   |   Tab next choice   |   Shift faster   |   G put down   |   Esc pause"));
	ENGINE_CHECK_EQ(hud_keys(own, false, false), std::string("W A S D move   |   Mouse look   |   E use   |   Tab next choice   |   Shift faster   |   G put down"));
	ENGINE_CHECK(hud_keys(own, false, true, true).ends_with("Esc pause   |   F8 look around")); // The editor's.
	ENGINE_CHECK(hud_keys(own, true, true, true).ends_with("B nowhere   |   F8 look around"));
	ENGINE_CHECK_EQ(hud_keys(own, true), std::string("Left stick move   |   Right stick look   |   Y use   |   LB next choice   |   Left stick pressed faster   |   X put down   |   B nowhere"));
	const auto layout = gameplay::effective_touch_layout({}, own);
	ENGINE_CHECK_EQ(engine::player::hud_touch_keys(layout, true), std::string("Left thumb: move   |   Right thumb: look round   |   To use a thing, tap it or its button"));
	ENGINE_CHECK_EQ(engine::player::hud_touch_keys({}, false), std::string());
}

ENGINE_TEST(the_start_screen_is_titled_with_the_game_s_name)
{
	// The sample is the Physics Shooter by its own Game.project; the Third Person template is its name too.
	const auto shooter = hud_title(sample_settings().name);
	ENGINE_CHECK_EQ(shooter, std::string("PHYSICS SHOOTER"));
	const auto template_settings = runtime::read_project_settings(fs::path(GAMEENGINE_SAMPLES_DIR) / ".." / "Templates" / "ThirdPerson" / "Project");
	ENGINE_REQUIRE(static_cast<bool>(template_settings));
	const auto walker = hud_title(template_settings.value().name);
	ENGINE_CHECK_EQ(walker, std::string("THIRD PERSON"));
	const auto own = hud_title("My Walk 2");
	ENGINE_CHECK_EQ(own, std::string("MY WALK 2"));
	const auto unnamed = hud_title("");
	ENGINE_CHECK_EQ(unnamed, std::string("GAME"));
	// Letters beyond ASCII stay as they are, whole.
	const auto accented = hud_title("Caf\xC3\xA9");
	ENGINE_CHECK_EQ(accented, std::string("CAF\xC3\xA9"));
	// No built-in title is left for a host that knows the game.
	const HudOptions defaults;
	ENGINE_CHECK(std::string(defaults.title) != "PHYSICS SHOOTER");
}

ENGINE_TEST(a_game_without_a_time_limit_shows_a_score_only_once_it_scored)
{
	gameplay::HudState hud;
	ENGINE_CHECK(hud_shows_score(hud)); // The timed game always does, from 0.
	hud.timed = false;
	ENGINE_CHECK(!hud_shows_score(hud));
	hud.phase = gameplay::GamePhase::Won;
	const auto won = hud_ending(hud);
	ENGINE_CHECK_EQ(std::string(won.title), std::string("YOU WIN"));
	ENGINE_CHECK(!contains(won.detail, "score"));
	ENGINE_CHECK(!won.detail.empty());
	hud.score = 40; // A script that scores puts the score back.
	ENGINE_CHECK(hud_shows_score(hud));
	ENGINE_CHECK(contains(hud_ending(hud).detail, "Final score 40."));
}

ENGINE_TEST(the_frame_looks_through_the_scene_camera_and_the_logs_read_the_run)
{
	auto game = open_sample();
	auto& g = *game;
	ENGINE_REQUIRE(static_cast<bool>(g.choose(Choice::Play)));
	play(g, 30);
	const auto frame = g.frame(16.0 / 9);
	ENGINE_REQUIRE(static_cast<bool>(frame));
	ENGINE_CHECK(frame.value()->camera.lens.entity == g.game()->camera());
	ENGINE_CHECK(frame.value()->objects.size() > 20);
	ENGINE_CHECK(g.take_messages().empty());
	// The game log's fields, as the editor writes them.
	std::ostringstream line;
	write_game_fields(line, g.run().scene(), *g.game());
	write_script_fields(line, g.run().scene(), g.run().scripts()->runtime().instances(), g.script_errors());
	const auto text = line.str();
	for (const auto* part : {" phase=playing ", " score=0 ", " targets=", " ammo=", " eye=", " event=", " scripts=2 script_errors=0", " s:"})
		ENGINE_CHECK(contains(text, part));
	std::ostringstream bodies;
	write_bodies(bodies, g.run().scene());
	ENGINE_CHECK(bodies.str().starts_with("bodies ") && bodies.str().ends_with("\n"));
}

namespace {
scripting::ScriptError script_error(std::string script, int line, std::string message)
{
	scripting::ScriptError error;
	error.script = std::move(script);
	error.line = line;
	error.message = std::move(message);
	error.callback = "tick";
	return error;
}
} // namespace

ENGINE_TEST(the_game_log_says_each_script_error_once_on_its_own_line)
{
	std::vector<scripting::ScriptError> errors{script_error("/Game/Scripts/Gate", 12, "attempt to index a nil value")};
	std::uint64_t written = 0;
	// The state line keeps " script_errors=N" as it was, and the error follows it on a line of its own.
	std::ostringstream first;
	first << "screen=Playing";
	const Scene scene;
	write_script_fields(first, scene, std::vector<EntityId>{}, 1);
	first << '\n';
	write_script_errors(first, errors, errors.size(), written);
	const std::string first_text = first.str();
	ENGINE_CHECK_EQ(first_text, std::string("screen=Playing scripts=0 script_errors=1\nscript_error=/Game/Scripts/Gate:12: attempt to index a nil value\n"));
	ENGINE_CHECK_EQ(written, std::uint64_t{1});
	// A second write with no new error adds no error line.
	std::ostringstream second;
	write_script_errors(second, errors, errors.size(), written);
	const std::string second_text = second.str();
	ENGINE_CHECK(second_text.empty());
	// A new one is said, and only it; from a capped list too, which keeps only the newest.
	errors.push_back(script_error("/Game/Scripts/Lift", 3, "bad argument"));
	std::ostringstream third;
	write_script_errors(third, errors, errors.size(), written);
	const std::string third_text = third.str();
	ENGINE_CHECK_EQ(third_text, std::string("script_error=/Game/Scripts/Lift:3: bad argument\n"));
	const std::vector<scripting::ScriptError> newest{script_error("/Game/Scripts/Lift", 4, "worse argument")};
	std::ostringstream capped;
	write_script_errors(capped, newest, 3, written);
	const std::string capped_text = capped.str();
	ENGINE_CHECK_EQ(capped_text, std::string("script_error=/Game/Scripts/Lift:4: worse argument\n"));
	ENGINE_CHECK_EQ(written, std::uint64_t{3});
	// A new run counts from 0 again.
	std::ostringstream again;
	write_script_errors(again, newest, 1, written);
	const std::string again_text = again.str();
	ENGINE_CHECK_EQ(again_text, std::string("script_error=/Game/Scripts/Lift:4: worse argument\n"));
}

ENGINE_TEST(a_script_error_line_is_flattened_and_capped)
{
	const std::string flat = script_error_line(script_error("Gate", 7, "first\nsecond\r\nthird"));
	ENGINE_CHECK_EQ(flat, std::string("script_error=Gate:7: first second  third"));
	const std::string unknown = script_error_line(script_error("", 0, "no place"));
	ENGINE_CHECK_EQ(unknown, std::string("script_error=-:0: no place"));
	const std::string long_line = script_error_line(script_error("Gate", 1, std::string(1000, 'x')));
	ENGINE_CHECK(long_line.starts_with("script_error=Gate:1: xxx"));
	ENGINE_CHECK_EQ(long_line.size(), std::string("script_error=").size() + max_script_error_text);
	ENGINE_CHECK(long_line.find('\n') == std::string::npos);
	// A cut never splits a UTF-8 character: "\xc3\xa9" is two bytes, and the 300th byte would be its first.
	const std::string prefix = "Gate:1: ";
	const std::string accented = script_error_line(script_error("Gate", 1, std::string(max_script_error_text - prefix.size() - 1, 'x') + "\xc3\xa9"));
	ENGINE_CHECK_EQ(accented.size(), std::string("script_error=").size() + max_script_error_text - 1);
}

ENGINE_TEST(the_perf_log_splits_the_counted_frames_and_times_the_start)
{
	// Milestone 12, slice 0. The first 11 frames after the log begins are slow, as the start of Play is: the means of the
	// counted frames leave them out, and the older totals hold them.
	using namespace std::chrono_literals;
	PerformanceLog log;
	log.play_start = 40ms;
	const renderer::RendererStats stats;
	for (int i = 0; i < 11; ++i) log.rendered(true, 90ms, 50ms, 0ms, 70ms, stats, 0, 0);
	for (int i = 0; i < 100; ++i) {
		log.rendered(false, 1ms, 1ms, 0ms, 1ms, stats, 0, 0); // Skipped by the renderer: its time is the next frame's.
		log.rendered(true, 3ms, 1ms, 0ms, 4ms, stats, 0, 0);
	}
	runtime::FrameTiming built;
	built.frames = 4;
	built.parts[std::size_t(runtime::FramePart::Snapshot)] = 8ms;
	built.parts[std::size_t(runtime::FramePart::Extract)] = 4ms;
	built.parts[std::size_t(runtime::FramePart::Cleanup)] = 2ms;
	const auto folder = fresh_folder("perf-log");
	runtime::SimulationTiming ticked; // Milestone 12, slice 6: the horde's own share of the ticks.
	ticked.ticks = 4;
	ticked.horde = 6ms;
	ticked.horde_max = 3ms;
	ticked.horde_navigation = 2ms;
	ticked.horde_navigation_max = 1ms;
	ENGINE_REQUIRE(log.write(folder / "perf.txt", ticked, 0, &built));
	std::istringstream lines(file_text(folder / "perf.txt"));
	const auto value = [&](const std::string& key) {
		lines.clear();
		lines.seekg(0);
		for (std::string name, rest; lines >> name && std::getline(lines, rest);)
			if (name == key) return std::stod(rest);
		engine::test::report_failure(__FILE__, __LINE__, "no " + key);
		return -1.0;
	};
	ENGINE_CHECK_NEAR(value("counted_frames"), 100, 0);
	ENGINE_CHECK_NEAR(value("counted_update_ms_mean"), 2, 1e-4);
	ENGINE_CHECK_NEAR(value("counted_ui_and_snapshot_ms_mean"), 5, 1e-4);
	ENGINE_CHECK_NEAR(value("counted_render_submit_ms_mean"), 4, 1e-4);
	ENGINE_CHECK_NEAR(value("cpu_frame_ms_mean"), 11, 1e-3);
	ENGINE_CHECK(value("ui_and_snapshot_ms_mean") > 5); // Every loop, the start included, as before.
	ENGINE_CHECK_NEAR(value("session_frame_snapshot_ms_mean"), 2, 1e-4);
	ENGINE_CHECK_NEAR(value("session_frame_extract_ms_mean"), 1, 1e-4);
	ENGINE_CHECK_NEAR(value("session_frame_cleanup_ms_mean"), 0.5, 1e-4);
	ENGINE_CHECK_NEAR(value("session_frame_ms_mean"), 3.5, 1e-4);
	ENGINE_CHECK_NEAR(value("play_start_ms"), 40, 1e-4);
	ENGINE_CHECK_NEAR(value("horde_step_ms_mean"), 1.5, 1e-4);
	ENGINE_CHECK_NEAR(value("horde_step_ms_max"), 3, 1e-4);
	ENGINE_CHECK_NEAR(value("horde_navigation_ms_mean"), 0.5, 1e-4);
	ENGINE_CHECK_NEAR(value("horde_navigation_ms_max"), 1, 1e-4);
	ENGINE_CHECK(value("play_first_frame_ms") >= 40);
	ENGINE_CHECK(value("play_counted_from_ms") >= value("play_first_frame_ms"));
	ENGINE_CHECK(value("frame_ms_p95") <= value("frame_ms_p99"));

	// A log with no run timed and nothing built has none of the lines.
	ENGINE_REQUIRE(PerformanceLog{}.write(folder / "plain.txt", runtime::SimulationTiming{}, 0));
	const auto plain = file_text(folder / "plain.txt");
	ENGINE_CHECK(!contains(plain, "play_start_ms"));
	ENGINE_CHECK(!contains(plain, "session_frame"));
	fs::remove_all(folder);
}

// Milestone 14, slice 8a: what the interactions cost, for the phone's ten seconds and in the perf log.
ENGINE_TEST(what_interactions_cost_is_told_for_ten_seconds_and_in_the_perf_log)
{
	using namespace std::chrono_literals;
	runtime::SimulationTiming before, now;
	before.ticks = 100;
	before.interactions = 50ms;
	before.interaction_figures = 5ms;
	before.interactions_over_pc = 7;
	before.interactions_over_phone = 1;
	now = before;
	ENGINE_CHECK_EQ(interactions_text(now, before), std::string()); // Paused: no tick ran.
	now.ticks = 700;
	ENGINE_CHECK_EQ(interactions_text(now, before), std::string()); // A scene without interactive objects.
	now.interactions += 24600us;
	now.interaction_figures += 7200us;
	now.interactions_max = 1520us;
	now.interaction_figures_max = 310us;
	now.interactions_over_pc += 20;
	now.interactions_over_phone += 3;
	ENGINE_CHECK_EQ(interactions_text(now, before), std::string("interactions: 0.041 ms a tick, their clips and hands 0.012; 3 of 600 ticks over 1 ms; the longest since the start 1.52 and 0.31 ms"));

	const auto folder = fresh_folder("interactions-cost");
	fs::create_directories(folder);
	PerformanceLog log;
	ENGINE_REQUIRE(log.write(folder / "perf.txt", now, 0));
	const auto text = file_text(folder / "perf.txt");
	for (const char* line : {"\ninteractions_ms_max 1.52", "\ninteraction_figures_ms_max 0.31", "\ninteraction_ticks_over_200us 27", "\ninteraction_ticks_over_1000us 4"}) ENGINE_CHECK(contains(text, line));
	ENGINE_CHECK(contains(text, "\ninteractions_ms_mean 0.10657")); // 74.6 ms in 700 ticks.
	ENGINE_CHECK(contains(text, "\ninteraction_figures_ms_mean 0.0174286"));
	fs::remove_all(folder);
}

// Milestone 14, slice 0: what the assets take, in the perf log's lines and in the phone's.
ENGINE_TEST(the_memory_count_names_the_largest_assets)
{
	const auto folder = fresh_folder("memory-count");
	fs::create_directories(folder / "textures");
	{
		std::ofstream(folder / "textures" / "a.ppm", std::ios::binary) << "P6\n2 2\n255\n" << std::string(12, 'x');
		std::ofstream(folder / "textures" / "a.ppm.meta", std::ios::binary) << "version = 1\nid = 00000000000000a1\n";
	}
	runtime::GameContent content;
	ENGINE_REQUIRE(static_cast<bool>(content.open(folder)));
	ENGINE_CHECK_EQ(content.held_bytes().total(), std::size_t(0));
	const AssetRef picture{0xa1, "textures/a.ppm"};
	ENGINE_REQUIRE(content.resolve(picture, assets::AssetType::Texture).texture.index != 0);
	const auto held = content.held_bytes(); // In the catalogue's cache and in the renderer's copies: once.
	ENGINE_CHECK_EQ(held.textures, std::size_t(16));
	ENGINE_CHECK_EQ(held.total(), std::size_t(16));

	renderer::RendererStats stats;
	stats.texture_bytes = 3 * 1024 * 1024;
	stats.mesh_bytes = 1024 * 1024;
	stats.target_bytes = 512 * 1024;
	stats.other_bytes = 256 * 1024;
	const std::vector<renderer::AssetBytes> largest{{assets::AssetId{0xa1}, assets::AssetType::Texture, 2 * 1024 * 1024}, {assets::AssetId{0xb2}, assets::AssetType::Mesh, 1024 * 1024}};
	const auto count = count_memory(stats, largest, content);
	ENGINE_CHECK_EQ(memory_text(count), std::string("GPU 4.8 MiB: textures 3.0, meshes 1.0, targets 0.5, other 0.2; decoded assets 0.0 MiB"));
	ENGINE_CHECK_EQ(largest_text(count), std::string("largest: 2.0 MiB textures/a.ppm, 1.0 MiB 00000000000000b2"));
	ENGINE_CHECK_EQ(largest_text(MemoryCount{}), std::string());
	std::ostringstream out;
	renderer::TextureFormats formats;
	formats.astc = true;
	write_memory(out, count, formats);
	ENGINE_CHECK_EQ(out.str(), std::string("gpu_texture_bytes 3145728\ngpu_mesh_bytes 1048576\ngpu_target_bytes 524288\ngpu_other_bytes 262144\ndecoded_asset_bytes 16\n"
		"texture_formats ASTC yes, ETC2 no, BC1 and BC3 no, BC5 no, BC7 no\nlargest_asset 2097152 textures/a.ppm\nlargest_asset 1048576 00000000000000b2\n"));
	fs::remove_all(folder);
}

// The one way of timing pictures, against a pretended graphics card: every batch costs 5 ms to begin and end, a picture its
// own time, and once the numbers of pictures are found every seventh batch is held up by another program.
ENGINE_TEST(pictures_are_timed_without_what_a_batch_costs)
{
	using renderer::PicturePart;
	auto plain = std::make_shared<renderer::FrameSnapshot>();
	plain->camera.view.matrix = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
	const auto object = [](EntityId id, double x, double z) {
		renderer::RenderObject o;
		o.entity = id;
		o.world.matrix = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, 0, z, 1};
		return o;
	};
	plain->objects = {object(1, 3, -4), object(2, 0.5, -4), object(3, 0, 4)}; // Beside, nearly ahead, behind.
	PictureTimingOptions options;
	options.ticks = {10, 20};
	options.rounds = 9;
	PictureTiming timing(options);
	timing.offer(plain, 9);
	ENGINE_CHECK(!timing.measuring());
	timing.offer(plain, 12);
	timing.offer(plain, 19); // Not yet the next one's.
	ENGINE_CHECK(!timing.measuring());
	timing.offer(plain, 20);
	ENGINE_REQUIRE(timing.measuring());

	int batches = 0;
	unsigned most = 0;
	bool right_object = true;
	std::vector<int> order; // The cases of the batches, to see that rounds are shuffled.
	const auto measure = [&](const renderer::FrameSnapshot& frame, PicturePart part, unsigned count) {
		const bool outlined = std::ranges::any_of(frame.objects, [](const auto& o) { return o.outline != renderer::Outline::None; });
		if (outlined) right_object = right_object && frame.objects[1].outline == renderer::Outline::Primary && frame.objects[0].outline == renderer::Outline::None;
		const double picture = part == PicturePart::Scene ? 0.004 : outlined ? 0.0075 : 0.007;
		most = std::max(most, count);
		order.push_back(part == PicturePart::Scene ? 0 : outlined ? 2 : 1);
		return renderer::PictureBatch{0.005 + picture * count + (++batches > 6 * 4 && batches % 7 == 0 ? 0.02 : 0), 0.001 * count};
	};
	int steps = 0;
	while (timing.measuring() && steps < 1000) {
		timing.step(measure);
		++steps;
	}
	ENGINE_CHECK(timing.done() && !timing.measuring());
	ENGINE_CHECK(right_object);
	// Six cases: found once, nine rounds, five checks.
	ENGINE_CHECK_EQ(steps, 6 * (1 + 9 + 5));
	ENGINE_CHECK(most == 4 + 2 * 30 || most == 4 + 2 * 31); // 0.12 s of 4 ms pictures, twice, and the lead; 31 by rounding up.
	ENGINE_REQUIRE(timing.cases().size() == 6);
	for (const auto& c : timing.cases()) {
		ENGINE_CHECK_EQ(c.ms.size(), std::size_t(9));
		const auto spread = spread_of(c.ms);
		const double picture = c.name == "scene" ? 4 : c.name == "outlined" ? 7.5 : 7;
		ENGINE_CHECK_NEAR(spread.median, picture, 0.01);
		ENGINE_CHECK_NEAR(spread_of(c.thread_ms).median, 1, 1e-6);
		ENGINE_CHECK_NEAR(spread_of(c.twice).median, 2, 0.35);
	}
	ENGINE_CHECK_NEAR(spread_of(timing.outline_ms(0)).median, 0.5, 0.01);
	ENGINE_CHECK_EQ(timing.outline_ms(1).size(), std::size_t(9));
	const auto lines = timing.lines("984x432", "1640x720");
	ENGINE_CHECK_EQ(lines.size(), std::size_t(6 + 2 + 1));
	ENGINE_CHECK(any_contains(lines, "picture tick 12 scene 984x432: 4.000 ms (middle half 4.000 to "));
	ENGINE_CHECK(any_contains(lines, "picture tick 20 whole 1640x720: 7.000 ms"));
	ENGINE_CHECK(any_contains(lines, "picture tick 12 the outline adds 0.500 ms"));
	ENGINE_CHECK(lines.back().starts_with("picture check: twice the pictures took "));

	// Nothing to time, nothing waited for; nothing to outline, two cases.
	ENGINE_CHECK(PictureTiming({}).done());
	auto empty = std::make_shared<renderer::FrameSnapshot>();
	options.ticks = {1};
	PictureTiming bare(options);
	bare.offer(empty, 1);
	ENGINE_CHECK_EQ(bare.cases().size(), std::size_t(2));
	ENGINE_CHECK(bare.outline_ms(0).empty());
	const auto quarters = spread_of({5, 1, 3, 2, 4});
	ENGINE_CHECK(quarters.least == 1 && quarters.low == 2 && quarters.median == 3 && quarters.high == 4 && quarters.most == 5);
	ENGINE_CHECK_EQ(spread_of({}).median, 0.0);
}

// The phone's memory test, on a pretended phone: it reaches what was asked for and not more, and at the first sign of trouble
// everything is given back at once, also when no frame is drawn any more.
ENGINE_TEST(the_memory_test_reaches_its_total_and_gives_back_at_the_first_trouble)
{
	using namespace std::chrono_literals;
	struct Phone {
		std::vector<std::vector<std::uint64_t>> blocks;
		long own = 180, available = 1300, refuse_after = 100;
		long taken() const
		{
			std::size_t words = 0;
			for (const auto& b : blocks) words += b.size();
			return long(words * 8 / (1024 * 1024));
		}
		MemorySystem system()
		{
			return {[this] { return own + taken(); }, [this] { return available - taken(); },
				[this](std::size_t bytes) -> void* {
					if (long(blocks.size()) >= refuse_after) return nullptr;
					blocks.emplace_back(bytes / 8);
					return blocks.back().data();
				},
				[this](void* block, std::size_t bytes) { std::erase_if(blocks, [&](const auto& b) { return b.data() == block && b.size() * 8 == bytes; }); }};
		}
	};
	constexpr std::size_t gpu = 20 * 1024 * 1024;
	const auto from = MemoryFill::Clock::time_point{} + 1h;
	// Steps every half second until `until`, or the end of the test; what it said.
	const auto play = [&](MemoryFill& fill, std::chrono::milliseconds begin, std::chrono::milliseconds until) {
		std::vector<std::string> said;
		for (auto t = begin; t <= until && fill.running(); t += 500ms)
			for (auto& line : fill.step(gpu, from + t)) said.push_back(line);
		return said;
	};
	{
		Phone phone;
		MemoryFill fill(phone.system());
		ENGINE_CHECK(!fill.running() && fill.step(gpu, from).empty() && fill.end("no test").empty());
		fill.start(530, from);
		ENGINE_CHECK(play(fill, 0ms, 9500ms).empty()); // The game starts first.
		ENGINE_CHECK_EQ(phone.taken(), 0L);
		const auto filled = play(fill, 10s, 30s);
		// 530 less 180 and the 20 on the GPU: three blocks of 100 and one of 30.
		ENGINE_CHECK_EQ(phone.taken(), 330L);
		ENGINE_CHECK_EQ(phone.blocks.size(), std::size_t(4));
		ENGINE_CHECK(any_contains(filled, "full, 530 MiB were asked for; taken 330 MiB; the app holds 530 MiB, 20 of them on the GPU; the phone has 970 MiB available"));
		(void)play(fill, 30500ms, 75s);
		ENGINE_CHECK(fill.running() && phone.taken() == 330); // Full at 18 s, so held to 78 s.
		const auto ended = play(fill, 75500ms, 90s);
		ENGINE_CHECK(any_contains(ended, "held for a minute; taken 330 MiB"));
		ENGINE_CHECK(any_contains(ended, "given back; taken 0 MiB"));
		ENGINE_CHECK(!fill.running() && phone.blocks.empty());
	}
	{ // The app's window goes, or Android warns: the host says so and draws no frame after it.
		Phone phone;
		MemoryFill fill(phone.system());
		fill.start(530, from);
		(void)play(fill, 0ms, 13s);
		ENGINE_CHECK_EQ(phone.taken(), 200L);
		const auto said = fill.end("the app lost its window");
		ENGINE_CHECK(phone.blocks.empty() && !fill.running());
		ENGINE_CHECK(any_contains(said, "over, the app lost its window; taken 200 MiB"));
		ENGINE_CHECK(play(fill, 14s, 40s).empty() && fill.step(gpu, from + 40s).empty());
		ENGINE_CHECK_EQ(phone.taken(), 0L);
	}
	{ // Little is left, while it fills and while it holds.
		Phone phone;
		phone.available = 340;
		MemoryFill fill(phone.system());
		fill.start(1200, from);
		ENGINE_CHECK(any_contains(play(fill, 0ms, 60s), "the phone has little left; taken 200 MiB"));
		ENGINE_CHECK(phone.blocks.empty() && !fill.running());
		phone.available = 1300;
		fill.start(400, from);
		(void)play(fill, 0ms, 30s);
		ENGINE_CHECK(fill.running() && phone.taken() == 200);
		phone.available = 300;
		(void)play(fill, 30500ms, 33s);
		ENGINE_CHECK(phone.blocks.empty() && !fill.running());
	}
	{ // It gives no more; and what is still held goes with the test.
		Phone phone;
		phone.refuse_after = 1;
		{
			MemoryFill fill(phone.system());
			fill.start(1200, from);
			ENGINE_CHECK(any_contains(play(fill, 0ms, 60s), "gave no more; taken 100 MiB"));
			ENGINE_CHECK(phone.blocks.empty());
			fill.start(1200, from);
			(void)play(fill, 0ms, 10s);
			ENGINE_CHECK_EQ(phone.taken(), 100L);
		}
		ENGINE_CHECK(phone.blocks.empty());
	}
}

ENGINE_TEST(a_measured_game_resumes_by_itself_only_after_it_was_away)
{
	ResumeWhenBack resume;
	ENGINE_CHECK(!resume.wants(Screen::Paused, true)); // Back or the pause button: it stays paused.
	resume.away(Screen::Playing); // The focus goes, and the window after it, when the game is paused already.
	resume.away(Screen::Paused);
	ENGINE_CHECK(!resume.wants(Screen::Paused, false));
	ENGINE_CHECK(resume.wants(Screen::Paused, true));
	ENGINE_CHECK(!resume.wants(Screen::Paused, true)); // Once: a pause after it stays.
	resume.away(Screen::Paused); // Paused by a person before it went away.
	ENGINE_CHECK(!resume.wants(Screen::Paused, true));
	resume.away(Screen::Start);
	ENGINE_CHECK(!resume.wants(Screen::Start, true));
	resume.away(Screen::Playing);
	ENGINE_CHECK(!resume.wants(Screen::Ended, true)); // Nothing to resume.
}

// Milestone 13, slice 1b: the perf log's lines for what scripts cost, from numbers made up here.
ENGINE_TEST(the_perf_log_names_the_costliest_callbacks_and_instances)
{
	using namespace std::chrono_literals;
	using scripting::CallCost;
	const auto cost = [](std::chrono::nanoseconds own, std::uint64_t calls, std::uint64_t instructions) {
		CallCost c;
		c.calls = calls;
		c.own.time = own;
		c.own.instructions = instructions;
		c.total = c.own;
		c.longest = 1ms;
		c.longest_tick = 7;
		return c;
	};
	scripting::ScriptCosts costs;
	costs.recording = true;
	costs.ticks = 10;
	costs.tick.time = 100ms;
	costs.applying.time = 20ms;
	costs.rest.time = 5ms;
	costs.stopping.time = 60ms;
	costs.heaviest_tick = 7;
	costs.heaviest_budget_used = 5000;
	auto& mover = costs.scripts.emplace_back();
	mover.script = "/Game/Scripts/Big Mover";
	mover.ticks = 10;
	mover.tick_time = 100ms;
	mover.callbacks = {{"start", cost(1ms, 2, 10)}, {"tick", cost(50ms, 20, 900)}, {"on_stop", cost(60ms, 2, 5)}};
	mover.loading.own.time = 4ms;
	for (EntityId id = 1; id <= 25; ++id) costs.instances.push_back({id, mover.script, cost(std::chrono::milliseconds(id), 1, 1), {}});
	std::ostringstream out;
	write_script_costs(out, "levels/one two.scene", costs, scripting::RuntimeLimits{}, 1234);
	const auto text = out.str();
	for (const char* line : {"script_costs_scene levels/one two.scene\n", "script_costs_ticks 10\n", "script_costs_all_ms_a_tick 10\n", "script_costs_callbacks_ms_a_tick 7.1\n",
			"script_costs_applying_ms_a_tick 2\n", "script_costs_loading_ms_a_tick 0.4\n", "script_costs_rest_ms_a_tick 0.5\n", "script_costs_rest_percent 5\n",
			"script_costs_outside_on_stop_ms 60\n", "script_costs_heaviest_tick 7\n", "script_costs_heaviest_tick_budget_used 5000\n", "script_costs_memory_bytes 1234\n",
			"script_cost callback=tick percent=50 own_ms=50 total_ms=50 longest_ms=1 longest_tick=7 calls=20 failures=0 skipped=0 instructions=900 library_work=0 allocated=0 freed=0 about=0 script=/Game/Scripts/Big Mover\n",
			"script_cost callback=on_stop own_ms=60", "script_costs_left_out 0\n", "script_costs_instances_left_out 5\n"})
		if (!contains(text, line)) engine::test::report_failure(__FILE__, __LINE__, std::string("no line: ") + line + " in\n" + text);
	// The costliest first.
	ENGINE_CHECK(text.find("callback=on_stop") < text.find("callback=tick") && text.find("callback=tick") < text.find("callback=start"));
	ENGINE_CHECK(contains(text, "script_instance_cost entity=25 ") && contains(text, "script_instance_cost entity=6 ") && !contains(text, "script_instance_cost entity=5 "));
	ENGINE_CHECK(text.find("entity=25 ") < text.find("entity=24 "));
	// A script with coroutines whose totals a hot reload started again: both said, for its entities as well, and an
	// entity's on_stop beside its cost, not in it: entity 30 is behind 25, though its on_stop took longest of all.
	auto& waits = costs.scripts.emplace_back();
	waits.script = "/Game/Scripts/Waits";
	waits.about = true;
	waits.restarts = 2;
	waits.restarted_tick = 6;
	waits.ticks = 4;
	waits.tick_time = 40ms;
	waits.callbacks = {{"tick", cost(20ms, 4, 90)}};
	costs.instances.push_back({30, waits.script, cost(20ms, 4, 90), cost(900ms, 1, 1)});
	std::ostringstream marked;
	write_script_costs(marked, "", costs, scripting::RuntimeLimits{}, 0);
	const auto both = marked.str();
	for (const char* line : {"script_cost callback=tick percent=50 own_ms=20 total_ms=20 longest_ms=1 longest_tick=7 calls=4 failures=0 skipped=0 instructions=90 library_work=0 allocated=0 freed=0 about=1 reloads=2 since_tick=6 script=/Game/Scripts/Waits\n",
			"script_instance_cost entity=30 own_ms=20 total_ms=20 longest_ms=1 longest_tick=7 calls=4 failures=0 skipped=0 instructions=90 library_work=0 allocated=0 freed=0 on_stop_ms=900 about=1 reloads=2 since_tick=6 script=/Game/Scripts/Waits\n",
			"freed=0 about=0 script=/Game/Scripts/Big Mover\n"})
		if (!contains(both, line)) engine::test::report_failure(__FILE__, __LINE__, std::string("no line: ") + line + " in\n" + both);
	ENGINE_CHECK(both.find("entity=25 ") < both.find("entity=30 "));
	// Not recorded: no line.
	costs.recording = false;
	std::ostringstream none;
	write_script_costs(none, "", costs, scripting::RuntimeLimits{}, 0);
	ENGINE_CHECK(none.str().empty());
}

ENGINE_TEST(the_player_records_script_costs_only_when_asked)
{
	const auto costs_of = [](std::optional<bool> record) {
		auto files = open_game_folder(sample);
		ENGINE_REQUIRE(static_cast<bool>(files));
		auto opened = record ? PlayerGame::open(std::move(files.value()), *record) : PlayerGame::open(std::move(files.value()));
		ENGINE_REQUIRE(static_cast<bool>(opened));
		auto& game = *opened.value();
		ENGINE_REQUIRE(static_cast<bool>(game.play_afresh())); // As a timed run starts it.
		for (int i = 0; i < 10; ++i) game.update(runtime::PlaySession::fixed_step);
		ENGINE_REQUIRE(static_cast<bool>(game.run().scripts()));
		return game.run().scripts()->runtime().costs();
	};
	ENGINE_CHECK(!costs_of(std::nullopt).recording);
	ENGINE_CHECK(!costs_of(false).recording);
	const auto recorded = costs_of(true);
	ENGINE_CHECK(recorded.recording);
	ENGINE_CHECK_EQ(recorded.ticks, std::uint64_t{10});
}

// The start screen has a run waiting that nobody played: the perf log is about the one before it.
ENGINE_TEST(what_scripts_cost_is_of_the_run_that_was_played)
{
	auto files = open_game_folder(sample);
	ENGINE_REQUIRE(static_cast<bool>(files));
	auto opened = PlayerGame::open(std::move(files.value()), true);
	ENGINE_REQUIRE(static_cast<bool>(opened));
	auto& game = *opened.value();
	const auto ticks = [&] {
		const auto costs = game.script_costs();
		ENGINE_REQUIRE(costs.has_value());
		return costs->costs.ticks;
	};
	ENGINE_CHECK_EQ(ticks(), std::uint64_t{0}); // Nothing played yet.
	ENGINE_REQUIRE(static_cast<bool>(game.choose(Choice::Play)));
	play(game, 12);
	ENGINE_CHECK_EQ(ticks(), std::uint64_t{12});
	game.escape();
	ENGINE_REQUIRE(static_cast<bool>(game.choose(Choice::StartScreen)));
	ENGINE_CHECK_EQ(game.run().ticks(), std::uint64_t{0});
	ENGINE_CHECK_EQ(ticks(), std::uint64_t{12});
	// Played again: this run's from its first tick on, and still so after the next Restart and Quit.
	ENGINE_REQUIRE(static_cast<bool>(game.choose(Choice::Play)));
	play(game, 5);
	ENGINE_CHECK_EQ(ticks(), std::uint64_t{5});
	game.escape();
	ENGINE_REQUIRE(static_cast<bool>(game.choose(Choice::StartScreen)));
	ENGINE_REQUIRE(static_cast<bool>(game.choose(Choice::Quit)));
	const auto last = game.script_costs();
	ENGINE_REQUIRE(last.has_value());
	ENGINE_CHECK_EQ(last->costs.ticks, std::uint64_t{5});
	ENGINE_CHECK_EQ(last->scene, std::string("physics_shooter.scene"));
	ENGINE_CHECK(last->memory > 0);
	ENGINE_CHECK(std::ranges::any_of(last->costs.scripts, [](const auto& script) { return script.in_ticks().calls > 0; }));
}

// Milestone 14, slice 2d: what can be done is on the screen whole, at the sizes games are played in and in smaller ones, wherever
// the thing is. No window or GPU: ImGui lays the text out into a list that nobody draws.
ENGINE_TEST(the_list_of_what_can_be_done_fits_on_every_screen)
{
	auto* context = ImGui::CreateContext();
	auto& io = ImGui::GetIO();
	io.IniFilename = nullptr;
	io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
	gameplay::InteractionOffer seated;
	seated.target = 5;
	seated.lines = {{"a", "Take the cup", "", false}, {"b", "Pull the chair out from under the table", "Something is in the way", false}, {"c", "Read the letter from the bank", "", true}, {"d", "Open", "", false}};
	seated.way_out = "Stand up";
	gameplay::InteractionOffer one;
	one.target = 5;
	one.lines = {{"a", "Open", "", true}};
	gameplay::InteractionOffer walking;
	walking.doing = "Pull the chair out";
	walking.way_out = "Stop";
	walking.way_out_marked = true;
	const auto bindings = gameplay::InputBindings::shooter_defaults();
	for (const ImVec2 screen : {ImVec2{1280, 720}, ImVec2{1640, 720}, ImVec2{1920, 1080}, ImVec2{3840, 2160}, ImVec2{640, 360}, ImVec2{200, 120}}) {
		io.DisplaySize = screen;
		ImGui::GetStyle().FontScaleDpi = std::clamp(screen.y / 900, 0.5f, 4.f);
		ImGui::NewFrame();
		auto* draw = ImGui::GetBackgroundDrawList();
		for (const auto* offer : {&seated, &one, &walking}) {
			for (const bool gamepad : {false, true}) {
				for (const auto& at : {std::optional<ImVec2>{}, std::optional(ImVec2{0, 0}), std::optional(screen), std::optional(ImVec2{screen.x / 2, screen.y / 2}), std::optional(ImVec2{-500, 9000})}) {
					const int before = draw->VtxBuffer.Size;
					const auto box = draw_interactions(draw, {0, 0}, screen, *offer, {&bindings, gamepad, at});
					ENGINE_CHECK(box.low.x >= 0 && box.low.y >= 0 && box.high.x <= screen.x && box.high.y <= screen.y);
					ENGINE_CHECK(box.high.x > box.low.x && draw->VtxBuffer.Size > before);
					// Every letter inside its plate.
					for (int i = before; i < draw->VtxBuffer.Size; ++i) {
						const auto p = draw->VtxBuffer[i].pos;
						if (p.x < box.low.x - 1.5f || p.x > box.high.x + 1.5f || p.y < box.low.y - 1.5f || p.y > box.high.y + 1.5f) {
							engine::test::report_failure(__FILE__, __LINE__, "something is drawn outside the plate");
							break;
						}
					}
					// It leaves the picture to be seen.
					if (screen.y >= 720) ENGINE_CHECK(box.high.y - box.low.y < screen.y * 0.4f && box.high.x - box.low.x < screen.x * 0.6f);
				}
			}
		}
		const auto nothing = draw_interactions(draw, {0, 0}, screen, {}, {&bindings, false, {}});
		ENGINE_CHECK(nothing.high.x == 0 && nothing.high.y == 0);
		ImGui::EndFrame();
	}
	ImGui::DestroyContext(context);
	ENGINE_CHECK_EQ(hud_key(bindings, "Interact", false), std::string("E"));
	ENGINE_CHECK_EQ(hud_key(bindings, "Interact", true), std::string("Y"));
	ENGINE_CHECK_EQ(hud_key(bindings, "InteractNext", false), std::string("Tab"));
	ENGINE_CHECK_EQ(hud_key(bindings, "InteractNext", true), std::string("LB"));
	ENGINE_CHECK_EQ(hud_key(bindings, "Nothing", false), std::string());
}

// Slice 3b: a page is whole on every screen, in letters that can be read on a phone, and clear of the phone's buttons.
ENGINE_TEST(a_page_fits_on_every_screen_and_leaves_the_phones_buttons_free)
{
	auto* context = ImGui::CreateContext();
	auto& io = ImGui::GetIO();
	io.IniFilename = nullptr;
	io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
	const std::string brief = "Kitchen, 3 May\n\nThe tap drips again. I have put the blue cup under it.";
	std::string full;
	while (full.size() < 700) full += "The lamp in the hall was on this morning, and I had turned it off. ";
	const auto reading = [](const std::string& text, std::size_t number, std::size_t count, const std::string& image = {}) {
		gameplay::InteractionOffer offer;
		offer.page = gameplay::InteractionPage{5, "A letter with a name that is far longer than any page is wide, as people write them", number, count, text, image};
		if (count > 1) offer.lines = {{"next_page", "Next page", number == count ? "This is the last page" : ""}, {"page_back", "Page back", number == 1 ? "This is the first page" : ""}};
		offer.way_out = "Stop reading";
		return offer;
	};
	const auto bindings = gameplay::InputBindings::shooter_defaults();
	gameplay::TouchControls controls(gameplay::effective_touch_layout({}, bindings));
	for (const ImVec2 screen : {ImVec2{1640, 720}, ImVec2{1280, 720}, ImVec2{2400, 1080}, ImVec2{1920, 1080}, ImVec2{3840, 2160}, ImVec2{640, 360}, ImVec2{200, 120}}) {
		for (const bool touch : {false, true}) {
			if (touch && screen.y < 720) continue;
			const float density = screen.y / 360;
			io.DisplaySize = screen;
			ImGui::GetStyle().FontScaleDpi = touch ? density : std::clamp(screen.y / 900, 0.5f, 4.f);
			ImGui::NewFrame();
			auto* draw = ImGui::GetBackgroundDrawList();
			for (const auto& offer : {reading(brief, 1, 3), reading(full, 3, 3), reading("One.", 1, 1), reading("Unbreakablewordwithoutanyspaces", 2, 3), reading("", 1, 2, "pages/map.png")}) {
				HudPage page;
				if (touch) {
					controls.arrange(screen.x, screen.y, density);
					controls.show_offer(&offer, false);
					page.room = page_room(controls, {0, 0}, screen);
				}
				const int before = draw->VtxBuffer.Size;
				const auto box = draw_page(draw, {0, 0}, screen, offer, touch ? InteractionHud{} : InteractionHud{&bindings, false, {}}, page);
				ENGINE_CHECK(box.low.x >= 0 && box.low.y >= 0 && box.high.x <= screen.x && box.high.y <= screen.y);
				ENGINE_CHECK(draw->VtxBuffer.Size > before);
				// Letters are quads of their own: the tallest of them, and none outside the sheet but its shadow.
				float tallest = 0;
				const float shadow = 4 * std::max(ImGui::GetFontSize() / 13, screen.y / 420) + 2;
				for (int i = before; i < draw->VtxBuffer.Size; ++i) {
					const auto p = draw->VtxBuffer[i].pos;
					if (p.x < box.low.x - 2 || p.x > box.high.x + shadow || p.y < box.low.y - 2 || p.y > box.high.y + shadow) {
						engine::test::report_failure(__FILE__, __LINE__, "something is drawn outside the page");
						break;
					}
					if (i + 3 < draw->VtxBuffer.Size && draw->VtxBuffer[i].uv.x != draw->VtxBuffer[i + 2].uv.x) tallest = std::max(tallest, draw->VtxBuffer[i + 2].pos.y - p.y);
				}
				ENGINE_CHECK(tallest > 0);
				if (!touch) continue;
				ENGINE_CHECK((box.high.x - box.low.x) * (box.high.y - box.low.y) > screen.x * screen.y * 0.3f); // Large.
				const auto apart = [&](float x, float y, float w, float h) { return x + w <= box.low.x || x - w >= box.high.x || y + h <= box.low.y || y - h >= box.high.y; };
				for (const auto& b : controls.context_buttons()) ENGINE_CHECK(!b.shown || apart(b.x, b.y, b.width / 2, b.height / 2));
				for (const auto& b : controls.buttons()) ENGINE_CHECK(!b.shown || apart(b.x, b.y, b.radius, b.radius));
				ENGINE_CHECK(apart(controls.stick_hint().x, controls.stick_hint().y, controls.stick_radius(), controls.stick_radius()));
				const float pause = (gameplay::touch_pause_size + gameplay::touch_pause_margin) * density;
				ENGINE_CHECK(apart(screen.x - pause / 2, pause / 2, pause / 2, pause / 2));
				ENGINE_CHECK_EQ(std::size_t(std::ranges::count_if(controls.context_buttons(), [](const auto& b) { return b.shown; })), offer.lines.size() + 1);
			}
			const auto nothing = draw_page(draw, {0, 0}, screen, {}, {});
			ENGINE_CHECK(nothing.high.x == 0 && nothing.high.y == 0);
			ImGui::EndFrame();
		}
	}
	ImGui::DestroyContext(context);
}

// Slice 2e: the same on a phone, where each line is a button: every letter of every text inside its own button.
ENGINE_TEST(what_the_phones_buttons_say_fits_on_them)
{
	auto* context = ImGui::CreateContext();
	auto& io = ImGui::GetIO();
	io.IniFilename = nullptr;
	io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
	gameplay::InteractionOffer full, rising;
	full.target = 5;
	full.lines = {{"a", "Take the cup", "", true}, {"b", "Pull the chair out from under the table", "Something is in the way there", false}, {"c", "Read the letter from the bank", "", false}, {"d", "Unbreakablewordwithoutanyspaces", "Not while sitting", false}};
	full.way_out = "Stand up";
	rising.doing = "Getting up from the table by the window";
	gameplay::TouchControls controls(gameplay::effective_touch_layout({}, gameplay::InputBindings::shooter_defaults()));
	for (const ImVec2 screen : {ImVec2{1640, 720}, ImVec2{1280, 720}, ImVec2{2400, 1080}}) {
		const float density = screen.y / 360;
		io.DisplaySize = screen;
		ImGui::GetStyle().FontScaleDpi = density;
		controls.arrange(screen.x, screen.y, density);
		ImGui::NewFrame();
		auto* draw = ImGui::GetBackgroundDrawList();
		for (const auto* offer : {&full, &rising}) {
			controls.show_offer(offer, false);
			const int before = draw->VtxBuffer.Size;
			draw_touch_controls(draw, controls, {}, ImVec2{screen.x / 2, screen.y / 2});
			ENGINE_CHECK(draw->VtxBuffer.Size > before);
			int astray = 0;
			std::array<int, gameplay::max_context_buttons> drawn{};
			for (int i = before; i < draw->VtxBuffer.Size; ++i) {
				const auto p = draw->VtxBuffer[i].pos;
				const auto within = [&](float x, float y, float w, float h) { return std::abs(p.x - x) <= w + 2 && std::abs(p.y - y) <= h + 2; };
				bool inside = within(screen.x / 2, screen.y / 2, 10 * density, 10 * density) || p.x < screen.x * 0.42f; // The ring, and the stick.
				for (const auto& b : controls.buttons()) inside = inside || (b.shown && within(b.x, b.y, b.radius * 1.2f, b.radius * 1.2f));
				for (std::size_t n = 0; n < drawn.size(); ++n) {
					const auto& b = controls.context_buttons()[n];
					if (within(b.x, b.y, b.width / 2, b.height / 2)) {
						inside = true;
						++drawn[n];
					}
				}
				astray += !inside;
			}
			ENGINE_CHECK_EQ(astray, 0);
			for (std::size_t n = 0; n < drawn.size(); ++n) ENGINE_CHECK_EQ(drawn[n] > 0, offer == &full || n + 1 == drawn.size());
		}
		ImGui::EndFrame();
	}
	ImGui::DestroyContext(context);
}

ENGINE_TEST(a_point_of_the_world_is_found_in_the_picture)
{
	auto files = open_game_folder(sample);
	ENGINE_REQUIRE(static_cast<bool>(files));
	auto opened = PlayerGame::open(std::move(files.value()));
	ENGINE_REQUIRE(static_cast<bool>(opened));
	auto& game = *opened.value();
	ENGINE_REQUIRE(static_cast<bool>(game.choose(Choice::Play)));
	play(game, 2);
	const auto camera = game.run().scene().world_transform(game.game()->camera());
	ENGINE_REQUIRE(camera.has_value());
	const auto& m = camera->matrix;
	const auto point = [&](double right, double up, double ahead) {
		const auto one = [&](std::size_t i) { return float(m[12 + i] + m[i] * right + m[4 + i] * up - m[8 + i] * ahead); };
		return physics::Vec3{one(0), one(1), one(2)};
	};
	const auto middle = game.on_screen(point(0, 0, 3), 16.0 / 9);
	ENGINE_REQUIRE(middle.has_value());
	ENGINE_CHECK_NEAR((*middle)[0], 0.5, 2e-3); // Points are of the last tick, the picture up to one before it.
	ENGINE_CHECK_NEAR((*middle)[1], 0.5, 2e-3);
	const auto beside = game.on_screen(point(0.5, 0.5, 3), 16.0 / 9);
	ENGINE_REQUIRE(beside.has_value());
	ENGINE_CHECK((*beside)[0] > 0.55 && (*beside)[1] < 0.45); // Right, and up.
	ENGINE_CHECK(!game.on_screen(point(0, 0, -3), 16.0 / 9).has_value());
}
