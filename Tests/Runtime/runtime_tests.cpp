// The game's runtime without an editor (Milestone 7, slice 0): the sample played on a runtime::PlaySession from its
// folder, what a frame of it draws, the same run twice, and Game.project. Real Scene, CommandBus, asset database, Box3D,
// ozz, Lua and game; no window.
#include "engine/test/test.h"

#include <engine/assets/content_pack.h>
#include <engine/runtime/content_loading.h>
#include <engine/runtime/frame_parts.h>
#include <engine/runtime/game_content.h>
#include <engine/runtime/phone_graphics.h>
#include <engine/runtime/play_session.h>
#include <engine/runtime/project_settings.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace engine;
using namespace engine::runtime;
namespace fs = std::filesystem;

namespace {

const fs::path sample = fs::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter";

SceneSnapshot read_sample(const char* name)
{
	std::ifstream file(sample / name, std::ios::binary);
	auto snapshot = read_scene(file);
	ENGINE_REQUIRE(static_cast<bool>(snapshot));
	return snapshot.value();
}

EntityId find(const Scene& scene, const std::string& name)
{
	for (const auto& e : scene.snapshot().entities)
		if (e.name == name) return e.id;
	return 0;
}

Vec3 position(const Scene& scene, EntityId id)
{
	const auto w = scene.world_transform(id);
	ENGINE_REQUIRE(w.has_value());
	return {w->matrix[12], w->matrix[13], w->matrix[14]};
}

// What a host does each frame before it draws: the scene's animators and emitters to their systems, then its parts.
SceneParts frame(PlaySession& run, std::vector<std::string>& problems)
{
	const auto problem = [&](const std::string& text) {
		if (std::ranges::find(problems, text) == problems.end()) problems.push_back(text);
	};
	const auto entities = run.scene().snapshot().entities;
	const auto view = run.view();
	run.animation().set_animators(view.animator_inputs(entities, [](const EntityRecord&) { return true; }, problem));
	auto parts = scene_parts(view, entities, {}, problem);
	run.particles().set_emitters(view.emitter_inputs(entities, [](EntityId) { return true; }, problem));
	(void)particle_parts(run.particles(), view.content(), problem);
	return parts;
}

gameplay::InputFrame firing_forward()
{
	gameplay::InputFrame input;
	input.held[std::size_t(gameplay::Action::Fire)] = true;
	input.held[std::size_t(gameplay::Action::MoveForward)] = true;
	return input;
}

} // namespace

ENGINE_TEST(a_play_session_plays_the_sample_from_its_folder_with_no_editor)
{
	GameContent content;
	ENGINE_REQUIRE(content.open(sample / "Assets"));
	auto started = PlaySession::start(read_sample("physics_shooter.scene"), content);
	ENGINE_REQUIRE(static_cast<bool>(started));
	auto& run = *started.value();
	ENGINE_REQUIRE(run.game() != nullptr);
	ENGINE_CHECK(run.game()->setup_issues().empty());
	run.game()->start();
	ENGINE_REQUIRE(run.scripts() != nullptr);
	ENGINE_CHECK_EQ(run.scripts()->runtime().instances().size(), std::size_t{2}); // The vault's gate and button.
	const EntityId enemy = find(run.scene(), "Enemy 2");
	ENGINE_REQUIRE(enemy != 0);
	const Vec3 start = position(run.scene(), enemy);
	std::vector<std::string> problems;
	SceneParts parts;
	for (int i = 0; i < 120; ++i) {
		parts = frame(run, problems);
		run.update(PlaySession::fixed_step);
	}
	ENGINE_CHECK_EQ(run.ticks(), std::uint64_t{120});
	ENGINE_CHECK(run.game()->phase() == gameplay::GamePhase::Playing);
	const Vec3 now = position(run.scene(), enemy);
	ENGINE_CHECK(std::hypot(now.x - start.x, now.z - start.z) > 1.0); // Two seconds of patrol at a walk.
	ENGINE_CHECK(run.game()->counters().footsteps > 0);              // Its clip's events reach the game.
	ENGINE_CHECK(run.issues().empty());
	ENGINE_CHECK(run.physics_error().empty());
	// Every model, material, texture and the sky found, from the folder alone.
	ENGINE_CHECK(problems.empty());
	ENGINE_CHECK(parts.meshes.size() > 50);
	ENGINE_CHECK(!parts.lights.empty());
	ENGINE_CHECK(parts.environment.image.index != 0);
	ENGINE_CHECK(run.view().shown_pose(enemy) != nullptr); // Its animator poses it.
	const auto entities = run.scene().snapshot().entities;
	const auto* camera = primary_camera(entities);
	ENGINE_REQUIRE(camera != nullptr);
	ENGINE_CHECK_EQ(camera->name, std::string("Camera"));
}

// What the editor's Play and the player rely on: a run depends only on its scene and its input.
ENGINE_TEST(the_same_scene_and_input_give_the_same_run)
{
	GameContent content;
	ENGINE_REQUIRE(content.open(sample / "Assets"));
	const auto snapshot = read_sample("physics_shooter.scene");
	auto a = PlaySession::start(snapshot, content), b = PlaySession::start(snapshot, content);
	ENGINE_REQUIRE(static_cast<bool>(a) && static_cast<bool>(b));
	std::vector<std::string> problems;
	for (auto* run : {a.value().get(), b.value().get()}) run->game()->start();
	for (int i = 0; i < 240; ++i) {
		for (auto* run : {a.value().get(), b.value().get()}) {
			(void)frame(*run, problems);
			run->game()->look(i % 40 < 20 ? 3.0 : -3.0, 0.5);
			run->set_input(firing_forward());
			run->update(PlaySession::fixed_step);
		}
		const auto left = a.value()->scene().snapshot(), right = b.value()->scene().snapshot();
		ENGINE_REQUIRE(left.entities.size() == right.entities.size());
		for (std::size_t e = 0; e < left.entities.size(); ++e) ENGINE_REQUIRE(left.entities[e] == right.entities[e]);
		const auto ha = a.value()->game()->hud(), hb = b.value()->game()->hud();
		ENGINE_REQUIRE(ha.score == hb.score && ha.ammo == hb.ammo && ha.time_remaining == hb.time_remaining && ha.targets_remaining == hb.targets_remaining);
	}
	ENGINE_CHECK(a.value()->game()->shots().size() + a.value()->game()->counters().muzzle_flashes > 0);
}

// Slice 1: the sample's assets in a content pack play exactly as from the folder, scripts included.
ENGINE_TEST(the_sample_plays_the_same_from_a_content_pack_as_from_its_folder)
{
	const auto assets_folder = sample / "Assets";
	const auto folder = fs::temp_directory_path() / "engine-runtime-pack";
	fs::remove_all(folder);
	fs::create_directories(folder);
	const auto source = assets::folder_content(assets_folder);
	ENGINE_REQUIRE(static_cast<bool>(source));
	const auto listed = source.value()->list();
	ENGINE_REQUIRE(static_cast<bool>(listed));
	std::vector<assets::PackFile> files;
	for (const auto& f : listed.value()) files.push_back({f.path, assets_folder / fs::path(std::u8string(f.path.begin(), f.path.end()))});
	ENGINE_REQUIRE(static_cast<bool>(assets::write_pack(folder / "Physics Shooter.pak", files)));
	const auto pack = assets::ContentPack::open(folder / "Physics Shooter.pak");
	ENGINE_REQUIRE(static_cast<bool>(pack));
	GameContent from_folder, from_pack;
	ENGINE_REQUIRE(from_folder.open(assets_folder));
	ENGINE_REQUIRE(from_pack.open(std::shared_ptr<const assets::ContentSource>(pack.value())));
	ENGINE_CHECK(from_pack.folder().empty());
	ENGINE_CHECK(from_pack.package_name_of(from_pack.database()->assets().front().id).starts_with("/Game/"));
	const auto snapshot = read_sample("physics_shooter.scene");
	auto a = PlaySession::start(snapshot, from_folder), b = PlaySession::start(snapshot, from_pack);
	ENGINE_REQUIRE(static_cast<bool>(a) && static_cast<bool>(b));
	ENGINE_REQUIRE(b.value()->scripts() != nullptr);
	ENGINE_CHECK_EQ(b.value()->scripts()->runtime().instances().size(), std::size_t{2});
	std::vector<std::string> folder_problems, pack_problems;
	for (auto* run : {a.value().get(), b.value().get()}) run->game()->start();
	for (int i = 0; i < 180; ++i) {
		const auto left = frame(*a.value(), folder_problems), right = frame(*b.value(), pack_problems);
		ENGINE_REQUIRE(left.meshes.size() == right.meshes.size());
		for (auto* run : {a.value().get(), b.value().get()}) {
			run->game()->look(i % 60 < 30 ? 2.0 : -2.0, 0.3);
			run->set_input(firing_forward());
			run->update(PlaySession::fixed_step);
		}
		const auto x = a.value()->scene().snapshot(), y = b.value()->scene().snapshot();
		ENGINE_REQUIRE(x.entities.size() == y.entities.size());
		for (std::size_t e = 0; e < x.entities.size(); ++e) ENGINE_REQUIRE(x.entities[e] == y.entities[e]);
		ENGINE_REQUIRE(a.value()->game()->hud().score == b.value()->game()->hud().score);
	}
	ENGINE_CHECK(pack_problems.empty());
	ENGINE_CHECK(folder_problems == pack_problems);
	ENGINE_CHECK(b.value()->game()->counters().footsteps > 0);
	ENGINE_CHECK(b.value()->scripts()->runtime().take_errors().empty());
	fs::remove_all(folder);
}

// ---- Game.project (D2) ----

ENGINE_TEST(project_settings_round_trip_and_keep_their_defaults)
{
	ProjectSettings s;
	s.name = "Physics Shooter";
	s.start_scene = "physics_shooter.scene";
	ENGINE_CHECK(validate_project_settings(s));
	const auto text = write_project_settings(s);
	ENGINE_CHECK_EQ(text, std::string("ENGINE_PROJECT 1\nname \"Physics Shooter\"\nversion \"1.0\"\nstart_scene \"physics_shooter.scene\"\nwindow 1600 900\nfullscreen 0\nvsync 1\n"));
	const auto read = parse_project_settings(text);
	ENGINE_REQUIRE(static_cast<bool>(read));
	ENGINE_CHECK(read.value() == s);
	// Only what is required, CRLF endings and blank lines: the rest keeps its defaults.
	const auto least = parse_project_settings("ENGINE_PROJECT 1\r\nname \"Tiny\"\r\n\r\nstart_scene \"levels/one.scene\"\r\n");
	ENGINE_REQUIRE(static_cast<bool>(least));
	ENGINE_CHECK_EQ(least.value().version, std::string("1.0"));
	ENGINE_CHECK(least.value().window_width == 1600 && least.value().window_height == 900 && least.value().vsync && !least.value().fullscreen);
	ProjectSettings more = s;
	more.version = "2.1-beta+3";
	more.package_scenes = {"levels/a.scene", "levels/b.scene"};
	more.window_width = 1280;
	more.window_height = 720;
	more.fullscreen = true;
	more.vsync = false;
	more.credits = "docs/CREDITS.md";
	ENGINE_CHECK(write_project_settings(more).find("\ncredits \"docs/CREDITS.md\"\n") != std::string::npos);
	const auto again = parse_project_settings(write_project_settings(more));
	ENGINE_REQUIRE(static_cast<bool>(again));
	ENGINE_CHECK(again.value() == more);
}

ENGINE_TEST(project_settings_with_touch_lines_round_trip_at_engine_release_11)
{
	// Milestone 11: this engine writes release 11, and touch lines after the input lines they name.
	ENGINE_CHECK_EQ(current_engine_release, 11);
	ProjectSettings s;
	s.name = "Climber";
	s.start_scene = "Scenes/level.scene";
	s.engine_release = current_engine_release;
	s.input.actions = {{"Roll", {{gameplay::InputSource::Key, 'C', 1}}}};
	s.input.axes = {{"move_x", {}}, {"move_y", {}}, {"look_x", {}}, {"look_y", {}}};
	s.touch.stick = gameplay::TouchStickDef{true, "move_x", "move_y", ""};
	s.touch.look = gameplay::TouchLookDef{"look_x", "look_y", 1.5f};
	s.touch.buttons = {{"Roll", 168, 52.5f, true, false, 28, "ROLL"}};
	ENGINE_REQUIRE(validate_project_settings(s));
	const auto text = write_project_settings(s);
	ENGINE_CHECK(text.find("\nengine 11\n") != std::string::npos);
	ENGINE_CHECK(text.ends_with("input_axis \"look_y\"\ntouch_stick right move_x move_y\ntouch_look look_x look_y scale 1.5\n"
								"touch_button \"Roll\" at 168 52.5 left radius 28 label \"ROLL\"\n"));
	const auto read = parse_project_settings(text);
	ENGINE_REQUIRE(static_cast<bool>(read));
	ENGINE_CHECK(read.value() == s);
	// Without touch lines a project is written as before, but for its release.
	ProjectSettings plain = s;
	plain.touch = {};
	const auto plain_text = write_project_settings(plain);
	ENGINE_CHECK(plain_text.find("touch_") == std::string::npos);
	ENGINE_CHECK(plain_text.ends_with("input_axis \"look_y\"\n"));
	// A stick whose axis is gone is refused when saved.
	auto broken = s;
	broken.input.axes.pop_back();
	broken.touch.look.reset();
	broken.touch.stick->y_axis = "look_y";
	ENGINE_CHECK(!validate_project_settings(broken));
}

// Milestone 13: how heavy a picture a phone is given.
ENGINE_TEST(phone_graphics_line_round_trips_and_is_checked)
{
	ProjectSettings s;
	s.name = "District";
	s.start_scene = "district.scene";
	const auto plain = write_project_settings(s);
	ENGINE_CHECK(plain.find("phone_graphics") == std::string::npos); // A project without the line is written as before.
	s.phone.scale = 0.5f;
	s.phone.shadows = 0;
	s.phone.skinned = 16;
	const auto text = write_project_settings(s);
	ENGINE_CHECK_EQ(text, plain + "phone_graphics scale 0.5 shadows 0 skinned 16\n");
	const auto read = parse_project_settings(text);
	ENGINE_REQUIRE(static_cast<bool>(read));
	ENGINE_CHECK(read.value() == s);
	s.phone = {0.75f, 2, false, 3, 4096};
	const auto all = write_project_settings(s);
	ENGINE_CHECK(all.ends_with("\nphone_graphics scale 0.75 msaa 2 fxaa 0 shadows 3 skinned 4096\n"));
	const auto again = parse_project_settings(all);
	ENGINE_REQUIRE(static_cast<bool>(again));
	ENGINE_CHECK(again.value() == s);
	// Any order. The ends of each range are inside it.
	ENGINE_CHECK(static_cast<bool>(parse_project_settings(plain + "phone_graphics skinned 0 fxaa 1 scale 0.25 msaa 4\n")));
	for (const char* bad : {"", " ", " scale", " scale 0.5 shadows", " scale half", " scale nan", " scale 0.24", " scale 1.01", " msaa 0", " msaa 5", " msaa 1.5",
		     " fxaa yes", " fxaa 2", " shadows -1", " shadows 4", " skinned -1", " skinned 4097", " bloom 1", " scale 0.5 scale 0.5", " fxaa 1 fxaa 1",
		     " shadows 0 shadows 0", " skinned 1\nphone_graphics skinned 1"}) {
		const auto refused = parse_project_settings(plain + "phone_graphics" + bad + "\n");
		ENGINE_CHECK(!refused);
		if (!refused) {
			const std::string message = refused.error().message;
			ENGINE_CHECK(message.find("line ") == 0 && message.find("phone_graphics") != std::string::npos);
		}
	}
	// What a program sets is checked when it is saved, too.
	s.phone = {};
	s.phone.scale = 2.0f;
	ENGINE_CHECK(!validate_project_settings(s));
}

ENGINE_TEST(phone_graphics_defaults_then_the_project_then_the_extras)
{
	std::map<std::string, std::string> extras;
	const auto extra = [&](const char* name) {
		const auto found = extras.find(name);
		return found == extras.end() ? std::string() : found->second;
	};
	// Nothing said: what the games had before the line existed.
	const auto plain = phone_graphics({}, extra);
	ENGINE_CHECK(plain.scale == 0.6f && plain.msaa == 1 && plain.fxaa && plain.shadows == 1 && plain.shadow_distance == 30 && plain.skinned == -1);
	ENGINE_CHECK(!plain.autopilot && plain.scene.empty());
	ENGINE_CHECK_EQ(describe(plain), std::string("Graphics: scale 0.60, msaa 1, fxaa 1, shadows up to 1 within 30 m"));
	// The project's numbers over them, and only those it names.
	ProjectPhoneGraphics district;
	district.scale = 0.5f;
	district.shadows = 0;
	district.skinned = 16;
	const auto budget = phone_graphics(district, extra);
	ENGINE_CHECK_EQ(describe(budget), std::string("Graphics: scale 0.50, msaa 1, fxaa 1, shadows up to 0 within 30 m, at most 16 agents skinned"));
	const auto others = phone_graphics({std::nullopt, 4, false, std::nullopt, std::nullopt}, extra);
	ENGINE_CHECK(others.msaa == 4 && !others.fxaa && others.scale == 0.6f && others.shadows == 1 && others.skinned == -1);
	// An extra wins over both, one by one.
	extras = {{"shadows", "1"}, {"skinned", "48"}, {"autopilot", "1"}, {"scene", "district_2000.scene"}};
	const auto asked = phone_graphics(district, extra);
	ENGINE_CHECK_EQ(describe(asked), std::string("Graphics: scale 0.50, msaa 1, fxaa 1, shadows up to 1 within 30 m, autopilot, at most 48 agents skinned, scene district_2000.scene"));
	extras = {{"scale", "0.6"}, {"msaa", "2"}, {"fxaa", "1"}};
	const auto more = phone_graphics({0.5f, 4, false, 0, 16}, extra);
	ENGINE_CHECK(more.scale == 0.6f && more.msaa == 2 && more.fxaa && more.shadows == 0 && more.skinned == 16);
	// Extras past their range are taken as the nearest end, and what is no number as 0, as before.
	extras = {{"scale", "nan"}, {"msaa", "99"}, {"fxaa", "0"}, {"shadows", "-4"}, {"skinned", "9999"}, {"autopilot", "yes"}};
	const auto odd = phone_graphics({}, extra);
	ENGINE_CHECK(odd.scale == 0.25f && odd.msaa == 4 && !odd.fxaa && odd.shadows == 0 && odd.skinned == 4096 && !odd.autopilot);
}

// Milestone 14, slice 0: the extras that measure.
ENGINE_TEST(phone_extras_that_measure_are_read_and_bounded)
{
	std::map<std::string, std::string> extras;
	const auto extra = [&](const char* name) {
		const auto found = extras.find(name);
		return found == extras.end() ? std::string() : found->second;
	};
	const auto plain = phone_graphics({}, extra);
	ENGINE_CHECK(plain.time_pictures.empty() && !plain.resume && plain.fill_memory == 0);
	extras = {{"time_pictures", "60,900,1800"}, {"resume", "1"}, {"fill_memory", "1200"}};
	const auto asked = phone_graphics({}, extra);
	ENGINE_CHECK((asked.time_pictures == std::vector<std::uint64_t>{60, 900, 1800}));
	ENGINE_CHECK_EQ(describe(asked), std::string("Graphics: scale 0.60, msaa 1, fxaa 1, shadows up to 1 within 30 m, pictures timed at ticks 60,900,1800, resumes by itself, fills memory up to 1200 MiB"));
	extras = {{"time_pictures", "soon"}, {"resume", "yes"}, {"fill_memory", "99999"}};
	const auto odd = phone_graphics({}, extra);
	ENGINE_CHECK(odd.time_pictures.empty() && !odd.resume && odd.fill_memory == max_fill_memory);
	extras = {{"fill_memory", "-5"}};
	ENGINE_CHECK_EQ(phone_graphics({}, extra).fill_memory, 0);
	for (const char* bad : {"", "0", "5,5", "9,3", "5,", ",5", "5;6", "5 6", "-5", "1.5", "99999999999", "1,2,3,4,5,6,7,8,9"}) {
		const auto refused = parse_timed_ticks(bad);
		if (refused) engine::test::report_failure(__FILE__, __LINE__, std::string("taken: ") + bad);
	}
	const auto eight = parse_timed_ticks("1,2,3,4,5,6,7,8");
	ENGINE_REQUIRE(static_cast<bool>(eight));
	ENGINE_CHECK_EQ(eight.value().size(), max_timed_pictures);
}

ENGINE_TEST(only_the_district_changes_the_phones_graphics)
{
	const auto root = sample.parent_path().parent_path();
	for (const char* project : {"Samples/PhysicsShooter", "Templates/ThirdPerson/Project", "Games/DeadSignal/project"}) {
		const auto settings = read_project_settings(root / project);
		ENGINE_REQUIRE(static_cast<bool>(settings));
		ENGINE_CHECK(settings.value().phone.empty());
	}
	// The district's project is written by its script when the APK is built: the line there is one this engine reads, with the
	// budget the user accepted.
	std::ifstream in(root / "tools/district/phone_district.py", std::ios::binary);
	std::ostringstream read;
	read << in.rdbuf();
	const auto script = read.str();
	const std::string before = "lines.append(\"phone_graphics ";
	const auto start = script.find(before);
	ENGINE_REQUIRE(start != std::string::npos);
	const auto end = script.find('"', start + before.size());
	ENGINE_REQUIRE(end != std::string::npos);
	const auto line = parse_phone_graphics(std::string_view(script).substr(start + before.size(), end - start - before.size()));
	ENGINE_REQUIRE(static_cast<bool>(line));
	ProjectPhoneGraphics budget;
	budget.scale = 0.5f;
	budget.shadows = 0;
	budget.skinned = 16;
	ENGINE_CHECK(line.value() == budget);
}

ENGINE_TEST(project_settings_refuse_what_a_package_could_not_use)
{
	const auto refused = [](auto change) {
		ProjectSettings s;
		s.name = "Game";
		s.start_scene = "main.scene";
		change(s);
		return !validate_project_settings(s);
	};
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.name = ""; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.name = std::string(65, 'a'); }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.name = "Space: The Game"; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.name = "Game/2"; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.name = "Trailing."; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.name = " Leading"; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.name = "con"; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.name = "LPT1.txt"; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.version = "1 0"; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.start_scene = ""; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.start_scene = "C:/games/main.scene"; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.start_scene = "../main.scene"; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.start_scene = "levels\\main.scene"; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.start_scene = "main.txt"; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.package_scenes = {"main.scene"}; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.package_scenes = {"a.scene", "a.scene"}; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.window_width = 639; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.window_height = 20000; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.credits = "../CREDITS.txt"; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.credits = "C:/CREDITS.txt"; }));
	ENGINE_CHECK(refused([](ProjectSettings& s) { s.credits = "docs\\CREDITS.txt"; }));
	ENGINE_CHECK(!refused([](ProjectSettings& s) { s.credits = "docs/CREDITS.txt"; }));
	ENGINE_CHECK(!refused([](ProjectSettings& s) { s.name = "Physics Shooter 2 - Remastered"; }));
	// Files that are not settings.
	for (const char* text : {"", "ENGINE_PROJECT 2\nname \"A\"\nstart_scene \"a.scene\"\n", "ENGINE_PROJECT 1\nstart_scene \"a.scene\"\n",
		     "ENGINE_PROJECT 1\nname \"A\"\n", "ENGINE_PROJECT 1\nname \"A\"\nname \"B\"\nstart_scene \"a.scene\"\n",
		     "ENGINE_PROJECT 1\nname \"A\"\nstart_scene \"a.scene\"\ncolour 1\n", "ENGINE_PROJECT 1\nname A\nstart_scene \"a.scene\"\n",
		     "ENGINE_PROJECT 1\nname \"A\"\nstart_scene \"a.scene\"\nwindow 800\n", "ENGINE_PROJECT 1\nname \"A\"\nstart_scene \"a.scene\"\nvsync yes\n",
		     "ENGINE_PROJECT 1\nname \"A\\\"\"\nstart_scene \"a.scene\"\n",
		     "ENGINE_PROJECT 1\nname \"A\"\nstart_scene \"a.scene\"\ncredits \"a.txt\"\ncredits \"b.txt\"\n"})
		ENGINE_CHECK(!parse_project_settings(text));
}

ENGINE_TEST(project_settings_files_and_defaults)
{
	// The sample's own.
	const auto shooter = read_project_settings(sample);
	ENGINE_REQUIRE(static_cast<bool>(shooter));
	ENGINE_CHECK_EQ(shooter.value().name, std::string("Physics Shooter"));
	ENGINE_CHECK_EQ(shooter.value().start_scene, std::string("physics_shooter.scene"));
	ENGINE_CHECK(shooter.value().package_scenes.empty());
	ENGINE_CHECK_EQ(shooter.value().credits, std::string("ASSET_LICENSES.md"));
	const auto scenes = project_scene_files(sample);
	ENGINE_CHECK(scenes == (std::vector<std::string>{"Tests/scripts.scene", "horde_arena.scene", "lighting_test.scene", "physics_shooter.scene", "script_stress.scene", "stress_test.scene"}));
	// A project without one: named after its folder, starting with the scene given, or the first there is.
	const auto folder = fs::temp_directory_path() / "engine-runtime-project" / "My Game";
	fs::remove_all(folder.parent_path());
	fs::create_directories(folder / "levels");
	ENGINE_CHECK(read_project_settings(folder).error().code == ErrorCode::NotFound);
	ENGINE_CHECK_EQ(default_project_settings(folder).start_scene, std::string());
	for (const char* name : {"levels/two.scene", "levels/one.scene"}) std::ofstream(folder / name) << "ENGINE_SCENE 8 1 0\nCOMPONENTS 0\n";
	const auto defaults = default_project_settings(folder);
	ENGINE_CHECK_EQ(defaults.name, std::string("My Game"));
	ENGINE_CHECK_EQ(defaults.start_scene, std::string("levels/one.scene"));
	ENGINE_CHECK_EQ(default_project_settings(folder, folder / "levels" / "two.scene").start_scene, std::string("levels/two.scene"));
	ENGINE_CHECK_EQ(default_project_settings(folder, fs::temp_directory_path() / "elsewhere.scene").start_scene, std::string("levels/one.scene"));
	// Saved and read back; refused values leave the file as it was.
	auto settings = defaults;
	settings.package_scenes = {"levels/two.scene"};
	ENGINE_REQUIRE(save_project_settings(folder, settings));
	const auto back = read_project_settings(folder);
	ENGINE_REQUIRE(static_cast<bool>(back));
	ENGINE_CHECK(back.value() == settings);
	auto broken = settings;
	broken.name = "a|b";
	ENGINE_CHECK(!save_project_settings(folder, broken));
	ENGINE_CHECK(read_project_settings(folder).value() == settings);
	std::ofstream(folder / "Game.project", std::ios::trunc) << "ENGINE_PROJECT 1\nname \"A\"\n";
	const auto unreadable = read_project_settings(folder);
	ENGINE_CHECK(!unreadable && unreadable.error().message.starts_with("Game.project: "));
	fs::remove_all(folder.parent_path());
}

// ---- Scene loads (Milestone 7, slice 5, D7) ----

namespace {

// Two small scenes with a game each, and the scripts they run in an asset folder of their own. In the first, Door asks
// for the second at tick 30 and says when it is stopped; in the second, Hello says what the game is doing as it starts.
struct TwoScenes {
	// A folder for each test: CTest runs the cases as separate processes at once, and a shared folder was rewritten by
	// one while the other read its scripts.
	fs::path project;
	SceneSnapshot one, two;
	GameContent content;

	explicit TwoScenes(const std::string& test)
		: project(fs::temp_directory_path() / ("engine-runtime-scene-loads-" + test))
	{
		fs::remove_all(project);
		fs::create_directories(project / "Assets" / "Scripts");
		std::ofstream(project / "Assets" / "Scripts" / "Door.lua", std::ios::binary) << R"lua(local S = {}
function S:tick()
	if engine.ticks() == 30 then engine.game.load_scene("levels/two.scene") end
end
function S:on_stop()
	print("door stopped")
end
return S
)lua";
		std::ofstream(project / "Assets" / "Scripts" / "Hello.lua", std::ios::binary) << R"lua(local S = {}
function S:start()
	print("hello from " .. engine.game.phase())
end
return S
)lua";
		ENGINE_REQUIRE(static_cast<bool>(content.open(project / "Assets")));
		one = level("Door", "Scripts/Door.lua");
		two = level("Hello", "Scripts/Hello.lua");
	}
	~TwoScenes() { fs::remove_all(project); }

	static SceneSnapshot level(const char* name, const char* script)
	{
		Scene scene;
		commands::CommandBus bus{scene, 0};
		const commands::Context context{"test", 3};
		const auto add = [&](const char* entity, Vec3 at, Components c) {
			Transform t;
			t.position = at;
			ENGINE_REQUIRE(static_cast<bool>(bus.execute(context, bus.revision(), commands::Command(commands::CreateEntity{entity, t, 0, 0, std::move(c)}))));
		};
		Components rules;
		rules.behaviors = {{"game_mode", {{"time_limit", 90}}}};
		add("Rules", {}, rules);
		Components floor;
		ColliderComponent ground;
		ground.half_extents = {20, 0.5, 20};
		floor.colliders = {ground};
		add("Floor", {0, -0.5, 0}, floor);
		Components crate;
		crate.mesh = MeshComponent{BuiltinMesh::Cube};
		crate.body = RigidBodyComponent{};
		crate.body->kind = BodyKind::Dynamic;
		crate.colliders = {ColliderComponent{}};
		add("Crate", {0, 3, 0}, crate);
		// An ID the asset folder does not have: the script is found by its path, as references are.
		Components scripted;
		scripted.script = ScriptComponent{AssetRef{std::hash<std::string>{}(script) | 1, script}, {}};
		add(name, {}, scripted);
		return scene.snapshot();
	}
};

} // namespace

ENGINE_TEST(a_scene_load_ends_the_tick_that_asks_and_the_run_goes_on_in_the_new_scene)
{
	TwoScenes p("ends-the-tick");
	PlaySession::Options options;
	options.scene = "one.scene";
	auto started = PlaySession::start(p.one, p.content, options);
	ENGINE_REQUIRE(static_cast<bool>(started));
	auto& one = *started.value();
	ENGINE_CHECK_EQ(one.scene_name(), std::string("one.scene"));
	ENGINE_REQUIRE(one.game() != nullptr && one.scripts() != nullptr);
	one.game()->start();
	// However the frames fall, the first scene's last tick is the one that asked.
	for (int i = 0; i < 12; ++i) one.update(PlaySession::fixed_step * 4);
	ENGINE_CHECK_EQ(one.ticks(), std::uint64_t{30});
	ENGINE_CHECK(one.scene_requested());
	const auto asked = one.take_scene_request();
	ENGINE_REQUIRE(asked == std::optional<std::string>("levels/two.scene"));
	ENGINE_CHECK(!one.scene_requested());
	// The host stops the first scene's scripts, then the second goes on fresh: its own game, going as the first one's
	// was, its own scripts, from tick 0.
	one.stop_scripts();
	const auto stopped = one.scripts()->runtime().take_output();
	ENGINE_REQUIRE(!stopped.empty());
	ENGINE_CHECK_EQ(stopped.back().text, std::string("door stopped"));
	auto loaded = PlaySession::load(one, p.two, *asked);
	ENGINE_REQUIRE(static_cast<bool>(loaded));
	auto& two = *loaded.value();
	ENGINE_CHECK_EQ(two.scene_name(), std::string("levels/two.scene"));
	ENGINE_CHECK_EQ(two.ticks(), std::uint64_t{0});
	ENGINE_CHECK(!two.paused());
	ENGINE_REQUIRE(two.game() != nullptr && two.scripts() != nullptr);
	ENGINE_CHECK(two.game()->phase() == gameplay::GamePhase::Playing);
	ENGINE_CHECK(two.game()->hud().time_remaining == 90.0);
	two.update(PlaySession::fixed_step);
	ENGINE_CHECK_EQ(two.ticks(), std::uint64_t{1});
	const auto hello = two.scripts()->runtime().take_output();
	ENGINE_REQUIRE(hello.size() == 1);
	ENGINE_CHECK_EQ(hello[0].text, std::string("hello from playing"));
	ENGINE_CHECK(find(two.scene(), "Door") == 0 && find(two.scene(), "Hello") != 0);
	ENGINE_CHECK(one.issues().empty() && two.issues().empty());
}

ENGINE_TEST(a_scene_load_keeps_a_waiting_game_waiting_and_a_paused_run_paused)
{
	TwoScenes p("keeps-waiting");
	auto started = PlaySession::start(p.one, p.content);
	ENGINE_REQUIRE(static_cast<bool>(started));
	auto& one = *started.value();
	ENGINE_CHECK(one.scene_name().empty());
	// From C++, as a host may ask: names that are not a scene's are refused, and nothing is asked.
	ENGINE_CHECK(!one.load_scene("../two.scene"));
	ENGINE_CHECK(!one.load_scene("levels/two.txt"));
	ENGINE_CHECK(!one.load_scene("levels\\two.scene"));
	ENGINE_CHECK(!one.scene_requested());
	// Asked while paused: neither an update nor a step ticks it any more.
	one.pause();
	ENGINE_REQUIRE(static_cast<bool>(one.load_scene("levels/two.scene")));
	one.update(PlaySession::fixed_step * 3);
	ENGINE_REQUIRE(static_cast<bool>(one.step()));
	ENGINE_CHECK_EQ(one.ticks(), std::uint64_t{0});
	auto loaded = PlaySession::load(one, p.two, *one.take_scene_request());
	ENGINE_REQUIRE(static_cast<bool>(loaded));
	auto& two = *loaded.value();
	ENGINE_CHECK(two.paused());
	ENGINE_REQUIRE(two.game() != nullptr);
	ENGINE_CHECK(two.game()->phase() == gameplay::GamePhase::Ready); // The first one's had not started.
	two.update(PlaySession::fixed_step * 2);
	ENGINE_CHECK_EQ(two.ticks(), std::uint64_t{0});
	two.resume();
	two.update(PlaySession::fixed_step * 2);
	ENGINE_CHECK_EQ(two.ticks(), std::uint64_t{2});
}

// ---- Milestone 12, fix F5: limits a run reaches say so once (LIMITS.md issues 13, 15 and 17) ----

namespace {

// A floor, the rules and, when asked, a horde spawner that spawns only when told.
SceneSnapshot limits_scene(bool horde)
{
	Scene scene;
	commands::CommandBus bus{scene, 0};
	const commands::Context context{"test", 3};
	const auto add = [&](const char* entity, Vec3 at, Components c) {
		Transform t;
		t.position = at;
		ENGINE_REQUIRE(static_cast<bool>(bus.execute(context, bus.revision(), commands::Command(commands::CreateEntity{entity, t, 0, 0, std::move(c)}))));
	};
	Components rules;
	rules.behaviors = {{"game_mode", {{"time_limit", 90}}}};
	add("Rules", {}, rules);
	Components floor;
	ColliderComponent ground;
	ground.half_extents = {30, 0.5, 30};
	floor.colliders = {ground};
	add("Floor", {0, -0.5, 0}, floor);
	if (horde) {
		Components spawner;
		spawner.behaviors = {{"horde_spawner", {{"rate", 0}, {"scatter", 20}}}};
		add("Spawner", {0, 0, -10}, spawner);
	}
	return scene.snapshot();
}

std::size_t count_containing(const std::vector<std::string>& lines, const std::string& part)
{
	return std::size_t(std::ranges::count_if(lines, [&](const std::string& line) { return line.find(part) != std::string::npos; }));
}

} // namespace

ENGINE_TEST(a_run_in_slow_motion_says_so_once_and_counts_the_time_it_dropped)
{
	GameContent content;
	SimulationTiming timing;
	PlaySession::Options options;
	options.timing = &timing;
	auto started = PlaySession::start(limits_scene(false), content, options);
	ENGINE_REQUIRE(started);
	auto& run = *started.value();
	// Whole ticks, as a headless run feeds them: never slow.
	for (int i = 0; i < 600; ++i) run.update(PlaySession::fixed_step);
	ENGINE_CHECK_EQ(run.ticks(), std::uint64_t(600));
	ENGINE_CHECK(run.warnings().empty());
	ENGINE_CHECK_EQ(timing.slow_updates, std::uint64_t(0));
	// One stall, then frames on time: not slow motion.
	run.update(std::chrono::seconds(2));
	for (int i = 0; i < 100; ++i) run.update(PlaySession::fixed_step);
	ENGINE_CHECK(run.warnings().empty());
	ENGINE_CHECK_EQ(timing.slow_updates, std::uint64_t(1));
	// Frames of 150 ms: five ticks (83 ms) each, and the rest dropped. Said at the 30th in a row (4.5 s), once.
	for (int i = 1; i < PlaySession::slow_updates_before_warning; ++i) run.update(std::chrono::milliseconds(150));
	ENGINE_CHECK(run.warnings().empty());
	run.update(std::chrono::milliseconds(150));
	ENGINE_REQUIRE(run.warnings().size() == 1);
	ENGINE_CHECK_EQ(count_containing(run.warnings(), "slow motion"), std::size_t(1));
	ENGINE_CHECK_EQ(count_containing(run.issues(), "slow motion"), std::size_t(1));
	for (int i = 0; i < 100; ++i) run.update(std::chrono::milliseconds(150));
	ENGINE_CHECK_EQ(run.warnings().size(), std::size_t(1));
	ENGINE_CHECK_EQ(timing.slow_updates, std::uint64_t(1 + PlaySession::slow_updates_before_warning + 100));
	const double dropped = std::chrono::duration<double>(timing.dropped).count();
	// 1.9 s of the stall; 50 ms of the first slow frame, then 66.7 ms of each (the tick's worth kept is spent next time).
	ENGINE_CHECK_NEAR(dropped, 1.9 + 0.05 + 129.0 / 15, 0.01);
}

ENGINE_TEST(slow_frames_say_slow_motion_once_a_few_have_taken_five_seconds)
{
	GameContent content;
	auto started = PlaySession::start(limits_scene(false), content);
	ENGINE_REQUIRE(started);
	auto& run = *started.value();
	// Frames of two seconds: the third in a row ends 6 s of them.
	run.update(std::chrono::seconds(2));
	run.update(std::chrono::seconds(2));
	ENGINE_CHECK(run.warnings().empty());
	run.update(std::chrono::seconds(2));
	ENGINE_CHECK_EQ(run.warnings().size(), std::size_t(1));
	// A frame on time between stalls starts the count again.
	auto again = PlaySession::start(limits_scene(false), content);
	ENGINE_REQUIRE(again);
	for (int i = 0; i < 10; ++i) {
		again.value()->update(std::chrono::seconds(3));
		again.value()->update(PlaySession::fixed_step);
	}
	ENGINE_CHECK(again.value()->warnings().empty());
}

ENGINE_TEST(a_full_horde_is_a_warning_of_the_run_once)
{
	GameContent content;
	auto started = PlaySession::start(limits_scene(true), content);
	ENGINE_REQUIRE(started);
	auto& run = *started.value();
	ENGINE_REQUIRE(run.game() != nullptr && run.game()->horde() != nullptr);
	const auto spawner = run.game()->horde_spawners().front();
	ENGINE_CHECK_EQ(run.game()->spawn_horde(spawner, 4096), std::size_t(4096));
	run.update(PlaySession::fixed_step);
	ENGINE_CHECK(run.warnings().empty()); // Full, but nothing refused.
	ENGINE_CHECK_EQ(run.game()->spawn_horde(spawner, 10), std::size_t(0));
	run.update(PlaySession::fixed_step);
	ENGINE_REQUIRE(run.warnings().size() == 1);
	ENGINE_CHECK_EQ(run.warnings()[0], std::string("Horde: a horde holds at most 4096 agents, so spawns past that are refused (spawners wait for room; "
		"engine.horde.spawn returns how many it made)"));
	ENGINE_CHECK_EQ(count_containing(run.issues(), "Horde: a horde holds"), std::size_t(1));
	(void)run.game()->spawn_horde(spawner, 10);
	for (int i = 0; i < 10; ++i) run.update(PlaySession::fixed_step);
	ENGINE_CHECK_EQ(run.warnings().size(), std::size_t(1));
}

ENGINE_TEST(particles_past_what_a_frame_draws_are_a_content_problem)
{
	GameContent content;
	auto effect = std::make_shared<assets::EffectData>();
	effect->rate = 0;
	effect->burst = assets::max_effect_particles;
	effect->max_particles = assets::max_effect_particles;
	effect->duration = 100;
	effect->lifetime = {50, 50};
	const auto alive_problems = [&](std::size_t emitters) {
		effects::ParticleSystem particles{1};
		std::vector<effects::EmitterInput> inputs(emitters);
		for (std::size_t i = 0; i < emitters; ++i) {
			inputs[i].entity = i + 1;
			inputs[i].effect = effect;
			inputs[i].asset = 1;
		}
		particles.set_emitters(inputs);
		particles.update(0.1);
		std::vector<std::string> problems;
		const auto batches = particle_parts(particles, content, [&](const std::string& text) { problems.push_back(text); });
		std::size_t total = 0;
		for (const auto& batch : batches) total += batch.particles.size();
		return std::make_pair(total, problems);
	};
	const auto [ten, ten_problems] = alive_problems(10); // 200,000: all drawn.
	ENGINE_CHECK_EQ(ten, std::size_t(200000));
	ENGINE_CHECK(ten_problems.empty());
	const auto [eleven, eleven_problems] = alive_problems(11);
	ENGINE_CHECK_EQ(eleven, std::size_t(220000));
	ENGINE_REQUIRE(eleven_problems.size() == 1);
	ENGINE_CHECK_EQ(eleven_problems[0], std::string("Effects: more than 200000 particles are alive at once; a frame draws 200000 and leaves the rest out"));
}

// Milestone 14, slice 6a: whether a package compresses the textures.
ENGINE_TEST(the_textures_line_round_trips_and_is_checked)
{
	ProjectSettings s;
	s.name = "House";
	s.start_scene = "house.scene";
	const auto plain = write_project_settings(s);
	ENGINE_CHECK(plain.find("textures") == std::string::npos);
	s.compress_textures = true;
	const auto text = write_project_settings(s);
	ENGINE_CHECK_EQ(text, plain + "textures compressed\n");
	const auto read = parse_project_settings(text);
	ENGINE_REQUIRE(static_cast<bool>(read));
	ENGINE_CHECK(read.value() == s);
	for (const char* bad : {"", " plain", " compressed 1", " compressed\ntextures compressed"}) {
		ENGINE_CHECK(!parse_project_settings(plain + "textures" + bad + "\n"));
	}
}

// Milestone 14, slice 2d: the colour round what can be used.
ENGINE_TEST(the_highlight_line_round_trips_and_is_checked)
{
	ProjectSettings s;
	s.name = "House";
	s.start_scene = "house.scene";
	const auto plain = write_project_settings(s);
	ENGINE_CHECK(plain.find("highlight") == std::string::npos); // Left at its colour, the file is as before.
	s.highlight = std::array{0.0, 0.5, 1.0};
	const auto text = write_project_settings(s);
	ENGINE_CHECK_EQ(text, plain + "highlight 0 0.5 1\n");
	const auto read = parse_project_settings(text);
	ENGINE_REQUIRE(static_cast<bool>(read));
	ENGINE_CHECK(read.value() == s);
	s.highlight.reset();
	ENGINE_CHECK_EQ(write_project_settings(s), plain + "highlight none\n");
	const auto none = parse_project_settings(plain + "highlight none\n");
	ENGINE_REQUIRE(static_cast<bool>(none));
	ENGINE_CHECK(!none.value().highlight.has_value());
	for (const char* bad : {"", " red", " 1 1", " 1 1 1 1", " 1 1 1.5", " -0.1 0 0", " nan 0 0", " none 1", " 1 1 1\nhighlight none"}) {
		const auto refused = parse_project_settings(plain + "highlight" + bad + "\n");
		ENGINE_CHECK(!refused);
		if (refused) std::fprintf(stderr, "taken: 'highlight%s'\n", bad);
	}
	s.highlight = std::array{0.0, 2.0, 0.0};
	ENGINE_CHECK(!validate_project_settings(s));
}

// ---- Loading in steps (Milestone 14, slice 6c) ----

ENGINE_TEST(a_scene_loaded_in_steps_leaves_nothing_for_its_first_frame)
{
	for (const char* name : {"physics_shooter.scene", "horde_arena.scene"}) {
		const auto scene = read_sample(name);
		GameContent content;
		ENGINE_REQUIRE(static_cast<bool>(content.open(sample / "Assets")));
		ContentLoading loading(content, scene);
		ENGINE_REQUIRE(loading.size() > 5);
		ENGINE_CHECK_NEAR(loading.fraction(), 0.0, 1e-9);
		// With no time at all each step still loads one, and the bar only grows.
		double before = 0;
		std::size_t steps = 0;
		while (!loading.step(std::chrono::nanoseconds(0))) {
			ENGINE_REQUIRE(++steps < 10000);
			ENGINE_CHECK(loading.fraction() >= before);
			ENGINE_CHECK(loading.fraction() < 1);
			before = loading.fraction();
		}
		ENGINE_CHECK_EQ(steps + 1, loading.size());
		ENGINE_CHECK_NEAR(loading.fraction(), 1.0, 0);
		ENGINE_CHECK(!loading.slowest().what.empty());
		ENGINE_CHECK(loading.step(std::chrono::nanoseconds(0))); // Done stays done.
		const std::size_t loaded = content.database()->cached_count();
		const auto held = content.held_bytes().total();
		ENGINE_CHECK(loaded > 5);
		// Neither starting the run nor its first frame reads anything more. What scripts bring in comes with the ticks.
		auto run = PlaySession::start(scene, content, {});
		ENGINE_REQUIRE(static_cast<bool>(run));
		std::vector<std::string> problems;
		(void)frame(*run.value(), problems);
		ENGINE_CHECK_EQ(content.database()->cached_count(), loaded);
		ENGINE_CHECK_EQ(content.held_bytes().total(), held);
	}
}

// No file that names others: nothing to read before the list is there, and it is as long as it will be from the start.
ENGINE_TEST(a_scene_without_materials_is_loaded_in_steps_too)
{
	for (const std::string what : {"models", "texture", "animator", "environment"}) {
		GameContent content;
		ENGINE_REQUIRE(static_cast<bool>(content.open(sample / "Assets")));
		const auto ref = [&](const char* path) {
			const auto meta = content.database()->find(std::string_view(path));
			ENGINE_REQUIRE(meta.has_value());
			return AssetRef{meta->id.value, meta->path};
		};
		SceneSnapshot scene;
		const auto add = [&](const char* name) -> EntityRecord& {
			EntityRecord e;
			e.id = scene.entities.size() + 1;
			e.name = name;
			scene.entities.push_back(e);
			scene.next_id = scene.entities.size() + 1;
			return scene.entities.back();
		};
		add("Camera").components.camera = CameraComponent{};
		std::size_t expected = 0;
		if (what == "models") {
			for (const char* model : {"models/WaterBottle.glb", "models/Mannequin.glb", "models/WaterBottle.glb"}) {
				auto& e = add("Thing");
				e.components.mesh = MeshComponent{};
				e.components.mesh->mesh_asset = ref(model);
			}
			expected = 2;
		} else if (what == "texture") {
			auto& e = add("Crate");
			e.components.mesh = MeshComponent{};
			e.components.mesh->texture = ref("textures/floor_base.jpg");
			expected = 1;
		} else if (what == "animator") {
			auto& e = add("Someone");
			e.components.mesh = MeshComponent{};
			e.components.mesh->mesh_asset = ref("models/Mannequin.glb");
			e.components.animator = AnimatorComponent{};
			expected = 2; // The model, and its clips.
		} else {
			auto& e = add("Sky");
			e.components.environment = EnvironmentComponent{};
			e.components.environment->source = EnvironmentSource::Image;
			e.components.environment->image = ref("environments/sky_1k.hdr");
			expected = 1;
		}
		ContentLoading loading(content, scene);
		ENGINE_CHECK(!loading.done());
		ENGINE_CHECK_EQ(loading.size(), expected);
		ENGINE_CHECK_NEAR(loading.fraction(), 0.0, 0);
		ENGINE_CHECK_EQ(content.database()->cached_count(), std::size_t(0));
		// One asset a step when there is no time at all.
		double before = 0;
		for (std::size_t step = 1; step <= expected; ++step) {
			ENGINE_CHECK_EQ(loading.step(std::chrono::nanoseconds(0)), step == expected);
			ENGINE_CHECK(loading.fraction() > before);
			before = loading.fraction();
			if (what == "models") ENGINE_CHECK_EQ(content.database()->cached_count(), step);
		}
		ENGINE_CHECK(loading.done());
		ENGINE_CHECK_NEAR(loading.fraction(), 1.0, 0);
		ENGINE_CHECK_EQ(loading.size(), expected);
		const std::size_t loaded = content.database()->cached_count();
		const auto held = content.held_bytes().total();
		ENGINE_CHECK(loaded > 0);
		auto run = PlaySession::start(scene, content, {});
		ENGINE_REQUIRE(static_cast<bool>(run));
		std::vector<std::string> problems;
		(void)frame(*run.value(), problems);
		ENGINE_CHECK(problems.empty());
		ENGINE_CHECK_EQ(content.database()->cached_count(), loaded);
		ENGINE_CHECK_EQ(content.held_bytes().total(), held);
	}
}

ENGINE_TEST(what_cannot_be_loaded_in_steps_is_said_by_the_frame_as_before)
{
	SceneSnapshot scene;
	EntityRecord e;
	e.id = 1;
	e.name = "Crate";
	e.components.mesh = MeshComponent{};
	e.components.mesh->mesh_asset = AssetRef{0x1234, "models/none.glb"};
	e.components.mesh->material = AssetRef{0x1235, "materials/none.material"};
	scene.entities.push_back(e);
	scene.next_id = 2;
	const auto problems_of = [&](bool in_steps) {
		GameContent content;
		ENGINE_REQUIRE(static_cast<bool>(content.open(sample / "Assets")));
		if (in_steps) {
			ContentLoading loading(content, scene);
			for (int i = 0; i < 100 && !loading.step(std::chrono::nanoseconds(0)); ++i) {
			}
			ENGINE_CHECK(loading.done());
		}
		auto run = PlaySession::start(scene, content, {});
		ENGINE_REQUIRE(static_cast<bool>(run));
		std::vector<std::string> problems;
		(void)frame(*run.value(), problems);
		return problems;
	};
	const auto at_once = problems_of(false), in_steps = problems_of(true);
	ENGINE_CHECK_EQ(at_once.size(), std::size_t(2));
	ENGINE_CHECK(at_once == in_steps);
	// A scene with nothing to load is done at once.
	GameContent content;
	ContentLoading nothing(content, SceneSnapshot{});
	ENGINE_CHECK(nothing.done());
	ENGINE_CHECK_NEAR(nothing.fraction(), 1.0, 0);
	ENGINE_CHECK(nothing.step(std::chrono::nanoseconds(0)));
}

ENGINE_TEST(the_mannequins_clips_take_five_mebibytes_less_once_they_are_built)
{
	const fs::path project = fs::path(GAMEENGINE_TEMPLATES_DIR) / "ThirdPerson" / "Project";
	GameContent content;
	ENGINE_REQUIRE(static_cast<bool>(content.open(project / "Assets")));
	const auto meta = content.database()->find(std::string_view("models/Mannequin.glb"));
	ENGINE_REQUIRE(meta.has_value());
	EntityRecord e;
	e.id = 1;
	e.name = "Player";
	e.components.mesh = MeshComponent{};
	e.components.mesh->mesh_asset = AssetRef{meta->id.value, meta->path};
	e.components.animator = AnimatorComponent{};
	std::string problem;
	const auto model = content.model(e.components.mesh->mesh_asset);
	ENGINE_REQUIRE(model != nullptr);
	ENGINE_CHECK_EQ(content.release_clip_keys(), std::size_t(0)); // Nothing is built from them yet.
	const auto clips = content.clips_for(e, problem);
	ENGINE_REQUIRE(clips != nullptr);
	std::vector<std::pair<std::string, float>> names;
	for (const auto& clip : model->clips) names.emplace_back(clip.name, clip.duration);
	// As the code before this slice had them: the keys, and every clip built twice.
	const auto rig = content.rig_for(model, problem);
	const auto twice = animation::ClipSet::build(rig, model->skin, model->clips);
	ENGINE_REQUIRE(static_cast<bool>(twice));
	const std::size_t held = content.held_bytes().total();
	const std::size_t freed = content.release_clip_keys();
	ENGINE_CHECK_EQ(held - content.held_bytes().total(), freed);
	const std::size_t saved = freed + twice.value()->byte_size() - clips->byte_size();
	std::printf("The mannequin's clips: keys %zu bytes, built %zu, before this slice built %zu: %.2f MiB less\n", freed, clips->byte_size(), twice.value()->byte_size(),
		double(saved) / (1 << 20));
	ENGINE_CHECK(saved >= std::size_t(5) << 20);
	ENGINE_CHECK_EQ(content.release_clip_keys(), std::size_t(0));
	// The model is the same data and still says what its clips are called and how long they last.
	ENGINE_CHECK(content.model(e.components.mesh->mesh_asset) == model);
	ENGINE_REQUIRE(model->clips.size() == names.size());
	for (std::size_t i = 0; i < names.size(); ++i) {
		ENGINE_CHECK_EQ(model->clips[i].name, names[i].first);
		ENGINE_CHECK_NEAR(model->clips[i].duration, names[i].second, 0);
		ENGINE_CHECK(model->clips[i].tracks.empty() && model->clips[i].keys_released);
	}
	ENGINE_CHECK(content.clips_for(e, problem) == clips);
}

ENGINE_TEST(clips_asked_for_on_another_model_after_their_keys_are_gone_are_read_again)
{
	const fs::path from = fs::path(GAMEENGINE_TEMPLATES_DIR) / "ThirdPerson" / "Project" / "Assets" / "models" / "Mannequin.glb";
	const fs::path folder = fs::temp_directory_path() / "gameengine_runtime_released_keys";
	std::error_code ec;
	fs::remove_all(folder, ec);
	fs::create_directories(folder);
	fs::copy_file(from, folder / "first.glb");
	fs::copy_file(from, folder / "second.glb");
	{
		GameContent content;
		ENGINE_REQUIRE(static_cast<bool>(content.open(folder)));
		const auto played = [&](const char* model) {
			EntityRecord e;
			e.id = 1;
			e.name = model;
			e.components.mesh = MeshComponent{};
			e.components.mesh->mesh_asset = AssetRef{content.database()->find(std::string_view(model))->id.value, model};
			e.components.animator = AnimatorComponent{};
			e.components.animator->clips = AssetRef{content.database()->find(std::string_view("first.glb"))->id.value, "first.glb"};
			std::string problem;
			const auto clips = content.clips_for(e, problem);
			ENGINE_CHECK_EQ(problem, std::string());
			ENGINE_REQUIRE(clips != nullptr);
			return clips;
		};
		const auto first = played("first.glb");
		ENGINE_CHECK(content.release_clip_keys() > 0);
		const auto held = content.held_bytes().total();
		const auto second = played("second.glb");
		ENGINE_CHECK(second != first);
		ENGINE_CHECK_EQ(second->byte_size(), first->byte_size());
		ENGINE_CHECK_EQ(second->size(), first->size());
		// The keys read again went with the build: only the second model has come, with keys of its own that nothing plays.
		const auto second_model = content.model(AssetRef{content.database()->find(std::string_view("second.glb"))->id.value, "second.glb"});
		ENGINE_REQUIRE(second_model != nullptr);
		ENGINE_CHECK(content.held_bytes().total() > held);
		const auto first_model = content.model(AssetRef{content.database()->find(std::string_view("first.glb"))->id.value, "first.glb"});
		ENGINE_CHECK(first_model->clips.front().keys_released && !second_model->clips.front().keys_released);
	}
	fs::remove_all(folder, ec);
}
