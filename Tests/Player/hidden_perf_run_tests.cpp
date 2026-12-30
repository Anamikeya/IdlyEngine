// The hidden timed run (Milestone 12, slice 0): engine_player.exe --hidden --perf-run plays a game at 1920 x 1080 in a
// window that is never shown and never has the focus, whatever the person's settings ask for, and writes its times. The
// real player, started as a child: it needs OpenGL 4.1, as the hidden editor's tests do.
#include "engine/test/test.h"

#include "child_process.h"

#include <engine/assets/block_texture.h>
#include <engine/assets/content_pack.h>
#include <engine/player/user_settings.h>

#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using namespace engine::player;

namespace {
// What a child's windows did while it ran.
struct Watch {
	std::uint32_t pid = 0;
	int windows = 0, visible = 0, focused = 0;
	void look()
	{
		if (!pid) return;
		EnumWindows([](HWND window, LPARAM self) -> BOOL {
			auto& watch = *reinterpret_cast<Watch*>(self);
			DWORD owner = 0;
			GetWindowThreadProcessId(window, &owner);
			if (owner != watch.pid) return TRUE;
			++watch.windows;
			if (IsWindowVisible(window)) ++watch.visible;
			return TRUE;
		}, reinterpret_cast<LPARAM>(this));
		DWORD owner = 0;
		if (const HWND front = GetForegroundWindow()) GetWindowThreadProcessId(front, &owner);
		if (owner == pid) ++focused;
	}
};
std::string text_of(const fs::path& file)
{
	std::ifstream in(file, std::ios::binary);
	std::ostringstream text;
	text << in.rdbuf();
	return text.str();
}
} // namespace

ENGINE_TEST(a_hidden_timed_run_draws_1080p_and_shows_no_window)
{
	const auto folder = fs::temp_directory_path() / "engine-player-hidden-perf-run";
	fs::remove_all(folder);
	fs::create_directories(folder);
	UserSettings asked;
	asked.width = 800;
	asked.height = 600;
	asked.fullscreen = true;
	asked.vsync = true;
	ENGINE_REQUIRE(static_cast<bool>(save_user_settings(folder / "user", asked)));
	const auto settings_before = text_of(folder / "user" / "settings.ini");
	const auto log = folder / "perf.txt";
	Watch watch;
	const auto run = engine::test::run_child(fs::path(ENGINE_PLAYER_EXE).wstring(),
		{L"--project", (fs::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter").wstring(), L"--user-dir", (folder / "user").wstring(), L"--hidden",
			L"--perf-run", L"20", L"--perf-ticks", L"60", L"--perf-log", log.wstring(), L"--capture-dir", (folder / "captures").wstring()}, {}, [&] { watch.look(); }, 50000, &watch.pid);
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK(!run.timed_out);
	if (run.exit_code != 0) engine::test::report_failure(__FILE__, __LINE__, "The player exited with " + std::to_string(run.exit_code) + ": " + run.err);
	ENGINE_CHECK_EQ(watch.visible, 0);
	ENGINE_CHECK_EQ(watch.focused, 0);
	ENGINE_CHECK(watch.windows > 0); // The watch did see its windows.
	ENGINE_CHECK_EQ(text_of(folder / "user" / "settings.ini"), settings_before);

	std::map<std::string, std::string> fields;
	std::istringstream lines(text_of(log));
	for (std::string line; std::getline(lines, line);) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		if (const auto space = line.find(' '); space != std::string::npos) fields[line.substr(0, space)] = line.substr(space + 1);
	}
	ENGINE_CHECK_EQ(fields["window"], std::string("1920x1080"));
	ENGINE_CHECK_EQ(fields["hidden"], std::string("1"));
	ENGINE_CHECK_EQ(fields["vsync"], std::string("0"));
	ENGINE_CHECK_EQ(fields["phase"], std::string("playing"));
	// A second of game time, whatever the frame rate: it ended by its ticks, at most an update's five over.
	ENGINE_CHECK_EQ(fields["perf_ticks_asked"], std::string("60"));
	ENGINE_CHECK_EQ(fields["perf_run_ended_by"], std::string("ticks"));
	ENGINE_REQUIRE(fields.contains("ticks"));
	ENGINE_CHECK(std::stoi(fields["ticks"]) >= 60 && std::stoi(fields["ticks"]) < 65);
	// Milestone 13, slice 1b: with --perf-log the player records what the sample's scripts cost, over the same ticks.
	ENGINE_CHECK_EQ(fields["script_costs_ticks"], fields["ticks"]);
	ENGINE_CHECK_EQ(fields["script_costs_scene"], std::string("physics_shooter.scene"));
	ENGINE_CHECK(fields.contains("script_cost") && fields.contains("script_instance_cost"));
	for (const char* key : {"frame_ms_mean", "frame_ms_p95", "frame_ms_p99", "frame_ms_max", "counted_frames", "counted_update_ms_mean", "counted_ui_and_snapshot_ms_mean",
			"counted_render_submit_ms_mean", "session_frame_snapshot_ms_mean", "session_frame_parts_ms_mean", "session_frame_extract_ms_mean", "session_frame_cleanup_ms_mean", "session_frame_ms_mean",
			"play_start_ms", "play_first_frame_ms"})
		if (!fields.contains(key)) engine::test::report_failure(__FILE__, __LINE__, std::string("the perf log has no ") + key);
	ENGINE_REQUIRE(fields.contains("play_start_ms") && fields.contains("play_first_frame_ms"));
	ENGINE_CHECK(std::stod(fields["play_start_ms"]) > 0);
	ENGINE_CHECK(std::stod(fields["play_first_frame_ms"]) >= std::stod(fields["play_start_ms"]));
	// Milestone 14, slice 6c: loaded in steps, with pictures of a loading screen before the game's first. How long they stood is
	// measured, not judged here.
	for (const char* key : {"loading_first_picture_ms", "loading_game_picture_ms", "loading_pictures", "loading_longest_ms", "loading_over_100ms", "loading_over_500ms", "loading_picture_ms"})
		if (!fields.contains(key)) engine::test::report_failure(__FILE__, __LINE__, std::string("the perf log has no ") + key);
	ENGINE_REQUIRE(fields.contains("loading_pictures") && fields.contains("loading_game_picture_ms"));
	ENGINE_CHECK(std::stoi(fields["loading_pictures"]) >= 3);
	ENGINE_CHECK(std::stod(fields["loading_first_picture_ms"]) < std::stod(fields["loading_game_picture_ms"]));
	// One of them is kept, whole and of the window's size: a PNG says it in its first 24 bytes.
	const auto png = text_of(folder / "captures" / "loading.png");
	ENGINE_REQUIRE(png.size() > 1000);
	ENGINE_CHECK(png.starts_with("\x89PNG\r\n\x1a\n"));
	ENGINE_CHECK(png.substr(16, 8) == std::string("\0\0\x07\x80\0\0\x04\x38", 8)); // 1920 x 1080
	ENGINE_CHECK(png.substr(png.size() - 8, 4) == "IEND");
	fs::remove_all(folder);
}

ENGINE_TEST(hidden_is_only_for_a_timed_run)
{
	const auto run = engine::test::run_child(fs::path(ENGINE_PLAYER_EXE).wstring(),
		{L"--project", (fs::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter").wstring(), L"--hidden"}, {}, {}, 20000);
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK(!run.timed_out);
	ENGINE_CHECK_EQ(run.exit_code, DWORD(1));
	ENGINE_CHECK(run.err.find("--perf-run") != std::string::npos);
}

// Milestone 14, slice 0: the frames asked for timed one by one, by the real renderer; the run ends by itself. How long they
// take is not judged here, only that each was timed.
ENGINE_TEST(a_hidden_run_times_the_pictures_asked_for)
{
	const auto folder = fs::temp_directory_path() / "engine-player-timed-pictures";
	fs::remove_all(folder);
	fs::create_directories(folder);
	const auto sample = (fs::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter").wstring();
	const auto log = folder / "perf.txt";
	Watch watch;
	const auto run = engine::test::run_child(fs::path(ENGINE_PLAYER_EXE).wstring(),
		{L"--project", sample, L"--user-dir", (folder / "user").wstring(), L"--hidden", L"--perf-run", L"40", L"--time-pictures", L"30", L"--perf-log", log.wstring()}, {},
		[&] { watch.look(); }, 110000, &watch.pid);
	ENGINE_REQUIRE(run.started);
	ENGINE_CHECK(!run.timed_out);
	if (run.exit_code != 0) engine::test::report_failure(__FILE__, __LINE__, "The player exited with " + std::to_string(run.exit_code) + ": " + run.err);
	ENGINE_CHECK_EQ(watch.visible, 0);
	ENGINE_CHECK_EQ(watch.focused, 0);
	const auto text = text_of(log);
	for (const char* part : {"picture tick 3", " scene 1920x1080: ", " whole 1920x1080: ", " outlined 1920x1080: ", " the outline adds ", "picture check: twice the pictures took ", "\ngpu_texture_bytes ",
			"\ndecoded_asset_bytes ", "\ntexture_formats ASTC ", "models/WaterBottle.glb"})
		if (text.find(part) == std::string::npos) engine::test::report_failure(__FILE__, __LINE__, std::string("the perf log has no \"") + part + "\"");
	// What the timing drew into is gone from the count: the viewport and the mask of 1920 x 1080, the preview, the thumbnails' depth.
	ENGINE_CHECK(text.find("\ngpu_target_bytes " + std::to_string(1920 * 1080 * 16 + 256 * 256 * 8 + 128 * 128 * 4)) != std::string::npos);
	// A run that ends before its frame comes has timed nothing, and says so.
	const auto short_run = engine::test::run_child(fs::path(ENGINE_PLAYER_EXE).wstring(),
		{L"--project", sample, L"--user-dir", (folder / "user").wstring(), L"--hidden", L"--perf-run", L"1", L"--time-pictures", L"9000000", L"--perf-log", log.wstring()}, {}, {}, 60000);
	ENGINE_REQUIRE(short_run.started);
	ENGINE_CHECK_EQ(short_run.exit_code, DWORD(1));
	ENGINE_CHECK(short_run.err.find("--time-pictures: nothing was timed") != std::string::npos);
	// Asked for without a timed run, or with a number of ticks as well, or as no list, it is refused before a window opens.
	for (const std::vector<std::wstring>& bad : {std::vector<std::wstring>{L"--time-pictures", L"30"}, {L"--perf-run", L"5", L"--perf-log", log.wstring(), L"--hidden", L"--time-pictures", L"9,3"},
			 {L"--perf-run", L"5", L"--perf-log", log.wstring(), L"--hidden", L"--perf-ticks", L"60", L"--time-pictures", L"30"}}) {
		std::vector<std::wstring> arguments{L"--project", sample, L"--no-dialogs"};
		arguments.insert(arguments.end(), bad.begin(), bad.end());
		const auto refused = engine::test::run_child(fs::path(ENGINE_PLAYER_EXE).wstring(), arguments, {}, {}, 20000);
		ENGINE_REQUIRE(refused.started);
		ENGINE_CHECK_EQ(refused.exit_code, DWORD(1));
		ENGINE_CHECK(refused.err.find("--time-pictures") != std::string::npos);
	}
	fs::remove_all(folder);
}

// A pack for phones on a PC (Milestone 14, slice 6b): it is not drawn wrong, a sentence says why. Every desktop's card reads BC, and
// hardly any reads ASTC; one that does draws both, so the player is asked first.
ENGINE_TEST(a_pack_for_phones_is_refused_where_it_would_be_drawn)
{
	const auto folder = fs::temp_directory_path() / "engine-player-pack-for-phones";
	fs::remove_all(folder);
	fs::create_directories(folder);
	const auto bytes = [](const std::string& text) { return std::vector<std::uint8_t>(text.begin(), text.end()); };
	for (const bool phone : {true, false}) {
		engine::assets::BlockTexture one;
		one.format = phone ? engine::assets::BlockFormat::Astc6x6 : engine::assets::BlockFormat::Bc3;
		one.width = one.height = 1;
		one.blocks.assign(16, 0);
		ENGINE_REQUIRE(static_cast<bool>(engine::assets::write_pack(folder / (phone ? "phones.pak" : "pcs.pak"),
			{{"Game.project", bytes("ENGINE_PROJECT 1\nname \"Chips\"\nstart_scene \"a.scene\"\n")},
				{"a.scene", bytes("ENGINE_SCENE 8 2 1\nENTITY 1 0 \"Camera\" 0 1 5 0 0 0 1 1 1 1\nCOMPONENTS 1\nCAMERA 1 60 0.1 100 1\n")},
				{"Textures/a.btex", engine::assets::write_block_texture(one)}})));
	}
	const auto play = [&](std::vector<std::wstring> arguments) {
		auto run = engine::test::run_child(fs::path(ENGINE_PLAYER_EXE).wstring(), arguments, {}, [] {}, 50000);
		ENGINE_REQUIRE(run.started && !run.timed_out);
		return run;
	};
	const auto hidden = [&](const wchar_t* pack) {
		return play({L"--pack", (folder / pack).wstring(), L"--user-dir", (folder / "user").wstring(), L"--hidden", L"--no-dialogs", L"--perf-run", L"20", L"--perf-ticks", L"5",
			L"--perf-log", (folder / "perf.txt").wstring()});
	};
	const auto headless = [&](const wchar_t* pack, bool draw) {
		std::vector<std::wstring> arguments{L"--headless", (folder / pack).wstring(), L"--ticks", L"3", L"--state", (folder / "state.json").wstring()};
		if (draw) arguments.insert(arguments.end(), {L"--capture", (folder / "picture.png").wstring(), L"--capture-tick", L"2"});
		return play(arguments);
	};
	const auto fits = hidden(L"pcs.pak");
	if (fits.exit_code != 0) engine::test::report_failure(__FILE__, __LINE__, fits.err);
	const auto log = text_of(folder / "perf.txt");
	ENGINE_REQUIRE(log.find("texture_formats ASTC ") != std::string::npos);
	const bool reads_astc = log.find("texture_formats ASTC yes") != std::string::npos;
	ENGINE_CHECK_EQ(headless(L"pcs.pak", true).exit_code, 0u);
	fs::remove(folder / "picture.png");

	const std::string sentence = "This game was packaged for phones";
	ENGINE_CHECK_EQ(headless(L"phones.pak", false).exit_code, 0u); // Nothing is drawn, so nothing is wrong with it.
	const auto drawn = headless(L"phones.pak", true);
	ENGINE_CHECK_EQ(drawn.exit_code == 0, reads_astc);
	ENGINE_CHECK_EQ(drawn.err.find("--capture: " + sentence) == std::string::npos, reads_astc);
	ENGINE_CHECK_EQ(fs::exists(folder / "picture.png"), reads_astc);
	const auto window = hidden(L"phones.pak");
	ENGINE_CHECK_EQ(window.exit_code == 0, reads_astc);
	std::string logs = window.err;
	for (const auto& file : fs::recursive_directory_iterator(folder / "user"))
		if (file.is_regular_file()) logs += text_of(file.path());
	ENGINE_CHECK_EQ(logs.find(sentence) == std::string::npos, reads_astc);
	fs::remove_all(folder);
}
