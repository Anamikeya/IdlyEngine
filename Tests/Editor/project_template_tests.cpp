// Projects made from templates (Milestone 9, slice 1): the engine's Templates folder lists them; a new project is a copy
// in a folder of its own that opens, loads its start scene, plays and packages, and editing it leaves the template as it
// was. Game.project records the engine release and the template; a project from a newer engine is refused.
#include "engine/test/test.h"

#include <engine/editor/EditorSession.hpp>
#include <engine/editor/RecentProjects.hpp>
#include <engine/player/game_hud.h>
#include <engine/player/headless.h>
#include <engine/player/player_game.h>
#include <engine/runtime/project_settings.h>
#include <engine/runtime/project_templates.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

using namespace engine;
using namespace engine::editor;
namespace fs = std::filesystem;

namespace {

const fs::path templates = fs::path(GAMEENGINE_TEST_TEMPLATES_DIR);

fs::path fresh(const std::string &name)
{
	const auto folder = fs::temp_directory_path() / ("engine-templates-" + name);
	fs::remove_all(folder);
	fs::create_directories(folder);
	return folder;
}

const runtime::ProjectTemplate *by_id(const std::vector<runtime::ProjectTemplate> &list, const std::string &id)
{
	for (const auto &t : list) {
		if (t.id == id) {
			return &t;
		}
	}
	return nullptr;
}

// Every file under a folder, by its path there, with its size and time: what "unchanged" means here.
std::map<std::string, std::pair<std::uintmax_t, fs::file_time_type>> stamps(const fs::path &folder)
{
	std::map<std::string, std::pair<std::uintmax_t, fs::file_time_type>> out;
	for (const auto &entry : fs::recursive_directory_iterator(folder)) {
		if (entry.is_regular_file()) {
			out[fs::relative(entry.path(), folder).generic_string()] = {entry.file_size(), entry.last_write_time()};
		}
	}
	return out;
}

std::string file_text(const fs::path &file)
{
	std::ifstream in(file, std::ios::binary);
	std::ostringstream text;
	text << in.rdbuf();
	return text.str();
}

// Every file under a folder, by its path there, with a hash of its bytes (FNV-1a): unchanged means the same bytes.
std::map<std::string, std::uint64_t> contents(const fs::path &folder)
{
	std::map<std::string, std::uint64_t> out;
	for (const auto &entry : fs::recursive_directory_iterator(folder)) {
		if (entry.is_regular_file()) {
			std::uint64_t hash = 14695981039346656037ull;
			for (const char c : file_text(entry.path())) {
				hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
			}
			out[fs::relative(entry.path(), folder).generic_string()] = hash;
		}
	}
	return out;
}

EntityId named(const Scene &scene, const std::string &name)
{
	for (const auto &e : scene.snapshot().entities) {
		if (e.name == name) {
			return e.id;
		}
	}
	return 0;
}

Vec3 where(const Scene &scene, EntityId id)
{
	const auto w = scene.world_transform(id);
	ENGINE_REQUIRE(w.has_value());
	return {w->matrix[12], w->matrix[13], w->matrix[14]};
}

// A Third Person project made from the template in a folder of the test's own.
fs::path third_person_project(const std::string &folder, const std::string &name = "My Third Person")
{
	const auto list = runtime::find_project_templates(templates);
	const auto *third = by_id(list, "ThirdPerson");
	ENGINE_REQUIRE(third != nullptr);
	const auto made = runtime::create_project_from_template(*third, fresh(folder), name);
	ENGINE_REQUIRE(made);
	return made.value();
}

} // namespace

ENGINE_TEST(the_engine_lists_its_templates_in_order)
{
	std::vector<std::string> problems;
	const auto list = runtime::find_project_templates(templates, &problems);
	ENGINE_CHECK(problems.empty());
	ENGINE_REQUIRE(list.size() >= 2);
	ENGINE_CHECK_EQ(list[0].id, std::string("Blank"));
	ENGINE_CHECK_EQ(list[1].id, std::string("PhysicsShooter"));
	ENGINE_CHECK_EQ(list[1].name, std::string("Physics Shooter"));
	ENGINE_CHECK(!list[1].description.empty());
	ENGINE_CHECK(fs::exists(list[1].project / "Game.project"));
}

ENGINE_TEST(project_names_are_checked_as_folder_names)
{
	ENGINE_CHECK(runtime::project_name_problem("My Shooter").empty());
	ENGINE_CHECK(runtime::project_name_problem("Zombie Test 2").empty());
	ENGINE_CHECK(!runtime::project_name_problem("").empty());
	ENGINE_CHECK(!runtime::project_name_problem("a/b").empty());
	ENGINE_CHECK(!runtime::project_name_problem("what?").empty());
	ENGINE_CHECK(!runtime::project_name_problem(" padded").empty());
	ENGINE_CHECK(!runtime::project_name_problem("ends.").empty());
	ENGINE_CHECK(!runtime::project_name_problem("con").empty());
	ENGINE_CHECK(!runtime::project_name_problem(std::string(65, 'x')).empty());
}

ENGINE_TEST(a_blank_project_opens_on_its_start_scene_and_plays)
{
	const auto list = runtime::find_project_templates(templates);
	const auto *blank = by_id(list, "Blank");
	ENGINE_REQUIRE(blank != nullptr);
	const auto parent = fresh("blank");
	const auto made = runtime::create_project_from_template(*blank, parent, "My Level");
	ENGINE_REQUIRE(made);
	ENGINE_CHECK(made.value() == parent / "My Level");
	ENGINE_CHECK(fs::is_directory(made.value() / "Assets"));

	const auto settings = runtime::read_project_settings(made.value());
	ENGINE_REQUIRE(settings);
	ENGINE_CHECK_EQ(settings.value().name, std::string("My Level"));
	ENGINE_CHECK_EQ(settings.value().start_scene, std::string("Scenes/main.scene"));
	ENGINE_CHECK_EQ(settings.value().engine_release, runtime::current_engine_release);
	ENGINE_CHECK_EQ(settings.value().template_name, std::string("Blank"));

	EditorSession s;
	ENGINE_REQUIRE(s.open_project(made.value()));
	ENGINE_REQUIRE(s.load(s.project_scene_path(settings.value().start_scene)));
	ENGINE_CHECK_EQ(s.scene().size(), std::size_t(4)); // Environment, sun, floor, camera.
	ENGINE_REQUIRE(s.play());
	for (int i = 0; i < 30; ++i) {
		s.update(std::chrono::milliseconds(16));
	}
	ENGINE_CHECK(s.runtime_ticks() > 0);
	ENGINE_REQUIRE(s.stop());
#ifdef GAMEENGINE_HAVE_PLAYER_KIT
	// And it packages, as a game of its own name.
	const auto out = parent / "Packaged";
	ENGINE_REQUIRE(s.begin_package(out));
	auto finished = s.wait_for_package();
	ENGINE_REQUIRE(finished.has_value());
	ENGINE_REQUIRE(static_cast<bool>(finished->result));
	ENGINE_CHECK(finished->problems.empty());
	ENGINE_CHECK_EQ(finished->game, std::string("My Level"));
	ENGINE_CHECK(fs::exists(out / "My Level.exe") && fs::exists(out / "My Level.pak"));
#endif
}

ENGINE_TEST(a_physics_shooter_project_is_a_copy_the_template_never_sees_changed)
{
	const auto list = runtime::find_project_templates(templates);
	const auto *shooter = by_id(list, "PhysicsShooter");
	ENGINE_REQUIRE(shooter != nullptr);
	const auto before = stamps(shooter->project);
	const auto parent = fresh("shooter");
	const auto made = runtime::create_project_from_template(*shooter, parent, "My Shooter");
	ENGINE_REQUIRE(made);

	// Every file came, the .meta files with them, so the scenes find their assets by the same IDs.
	const auto copied = stamps(made.value());
	for (const auto &[path, stamp] : before) {
		if (path != "Game.project") {
			ENGINE_CHECK(copied.contains(path));
		}
	}
	const auto settings = runtime::read_project_settings(made.value());
	ENGINE_REQUIRE(settings);
	ENGINE_CHECK_EQ(settings.value().name, std::string("My Shooter"));
	ENGINE_CHECK_EQ(settings.value().start_scene, std::string("physics_shooter.scene"));
	ENGINE_CHECK_EQ(settings.value().template_name, std::string("PhysicsShooter"));

	EditorSession s;
	ENGINE_REQUIRE(s.open_project(made.value()));
	ENGINE_REQUIRE(s.load(s.project_scene_path("physics_shooter.scene")));
	ENGINE_CHECK(s.scene().size() > 80);
	ENGINE_REQUIRE(s.create("Edited in the copy"));
	ENGINE_REQUIRE(s.save(s.project_scene_path("physics_shooter.scene")));
	auto renamed = s.project_settings();
	renamed.version = "2.0";
	ENGINE_REQUIRE(s.save_project_settings(renamed));
#ifdef GAMEENGINE_HAVE_PLAYER_KIT
	// The copy packages as a game of its own, edits and all.
	const auto out = made.value().parent_path() / "Packaged";
	ENGINE_REQUIRE(s.begin_package(out));
	auto finished = s.wait_for_package();
	ENGINE_REQUIRE(finished.has_value());
	ENGINE_REQUIRE(static_cast<bool>(finished->result));
	ENGINE_CHECK(finished->problems.empty());
	ENGINE_CHECK_EQ(finished->result.value().manifest.version, std::string("2.0"));
	ENGINE_CHECK(fs::exists(out / (finished->game + ".exe")) && fs::exists(out / (finished->game + ".pak")));
#endif

	// The engine's own copy is as it was.
	ENGINE_CHECK(stamps(shooter->project) == before);
}

ENGINE_TEST(play_s_start_screen_is_titled_with_the_open_project_s_name)
{
	const auto list = runtime::find_project_templates(templates);
	// The shooter, opened where the engine keeps it: its Game.project names it Physics Shooter.
	const auto *shooter = by_id(list, "PhysicsShooter");
	ENGINE_REQUIRE(shooter != nullptr);
	{
		EditorSession s;
		ENGINE_REQUIRE(s.open_project(shooter->project));
		ENGINE_REQUIRE(s.load(s.project_scene_path("physics_shooter.scene")));
		ENGINE_CHECK(s.play_game_name().empty()); // Nothing plays yet.
		ENGINE_REQUIRE(s.play());
		ENGINE_REQUIRE(s.game() != nullptr);
		const auto title = player::hud_title(s.play_game_name());
		ENGINE_CHECK_EQ(title, std::string("PHYSICS SHOOTER"));
		const auto hud = s.game()->hud();
		ENGINE_CHECK(hud.timed && player::hud_shows_score(hud)); // The shooter keeps its score and clock.
		ENGINE_REQUIRE(s.stop());
		ENGINE_CHECK(s.play_game_name().empty());
	}
	// A Third Person project, in a folder of its own, named as the template's Game.project names it.
	const auto *third = by_id(list, "ThirdPerson");
	ENGINE_REQUIRE(third != nullptr);
	{
		const auto own = runtime::read_project_settings(third->project);
		ENGINE_REQUIRE(own);
		ENGINE_CHECK_EQ(own.value().name, std::string("Third Person"));
		EditorSession s;
		ENGINE_REQUIRE(s.open_project(third_person_project("title", own.value().name)));
		ENGINE_REQUIRE(s.load(s.project_scene_path("Scenes/level.scene")));
		ENGINE_REQUIRE(s.play());
		const auto title = player::hud_title(s.play_game_name());
		ENGINE_CHECK_EQ(title, std::string("THIRD PERSON"));
		// Restart keeps the name.
		ENGINE_REQUIRE(s.restart());
		const auto again = player::hud_title(s.play_game_name());
		ENGINE_CHECK_EQ(again, std::string("THIRD PERSON"));
	}
	// No project: the scene file's name.
	{
		const auto folder = fresh("loose-scene");
		EditorSession s;
		ENGINE_REQUIRE(s.save(folder / "arena_test.scene"));
		ENGINE_REQUIRE(s.play());
		ENGINE_CHECK_EQ(s.play_game_name(), std::string("arena_test"));
	}
}

ENGINE_TEST(a_project_is_not_made_over_someone_s_files)
{
	const auto list = runtime::find_project_templates(templates);
	const auto parent = fresh("taken");
	fs::create_directories(parent / "Taken");
	std::ofstream(parent / "Taken" / "notes.txt") << "mine";
	ENGINE_CHECK(!runtime::create_project_from_template(list.front(), parent, "Taken"));
	ENGINE_CHECK(fs::exists(parent / "Taken" / "notes.txt") && !fs::exists(parent / "Taken" / "Game.project"));
	// An empty folder is fine.
	fs::create_directories(parent / "Empty");
	ENGINE_CHECK(runtime::create_project_from_template(list.front(), parent, "Empty"));
	ENGINE_CHECK(!runtime::create_project_from_template(list.front(), parent, "bad|name"));
}

ENGINE_TEST(game_project_keeps_the_engine_release_and_a_newer_one_is_refused)
{
	runtime::ProjectSettings settings;
	settings.name = "Old";
	settings.start_scene = "main.scene";
	// A file from before Milestone 9 has neither line, and reads as release 0.
	const auto old = runtime::parse_project_settings(runtime::write_project_settings(settings));
	ENGINE_REQUIRE(old);
	ENGINE_CHECK_EQ(old.value().engine_release, 0);
	ENGINE_CHECK(old.value().template_name.empty());
	settings.engine_release = 9;
	settings.template_name = "Blank";
	const auto text = runtime::write_project_settings(settings);
	ENGINE_CHECK(text.find("engine 9\n") != std::string::npos && text.find("template \"Blank\"\n") != std::string::npos);
	const auto read = runtime::parse_project_settings(text);
	ENGINE_REQUIRE(read);
	ENGINE_CHECK(read.value() == settings);

	const auto folder = fresh("newer");
	fs::create_directories(folder / "Assets");
	settings.engine_release = runtime::current_engine_release + 1;
	ENGINE_REQUIRE(runtime::save_project_settings(folder, settings));
	EditorSession s;
	const auto opened = s.open_project(folder);
	ENGINE_CHECK(!opened);
	ENGINE_CHECK(!opened && opened.error().message.find("newer engine") != std::string::npos);
}

ENGINE_TEST(recent_projects_are_kept_newest_first)
{
	const auto folder = fresh("recent");
	const auto file = folder / "config" / "projects.txt";
	{
		RecentProjects recent(file);
		ENGINE_CHECK(recent.list().empty());
		recent.opened(folder / "One", "One", 100);
		recent.opened(folder / "Two", "Two \"quoted\"", 200);
		recent.opened(folder / "One", "One again", 300); // Again: to the front, once.
		ENGINE_REQUIRE(recent.save());
	}
	RecentProjects read(file);
	ENGINE_REQUIRE(read.list().size() == 2);
	ENGINE_CHECK_EQ(read.list()[0].name, std::string("One again"));
	ENGINE_CHECK(read.list()[0].opened == 300);
	ENGINE_CHECK_EQ(read.list()[1].name, std::string("Two quoted"));
	ENGINE_CHECK(read.list()[1].folder == fs::absolute(folder / "Two").lexically_normal());
	read.forget(folder / "Two");
	ENGINE_CHECK(read.list().size() == 1);
	for (int i = 0; i < 30; ++i) {
		read.opened(folder / ("P" + std::to_string(i)), "P", 400 + i);
	}
	ENGINE_CHECK(read.list().size() == RecentProjects::limit);
	ENGINE_CHECK_EQ(when_text(1000, 1030), std::string("just now"));
	ENGINE_CHECK_EQ(when_text(1000, 1000 + 7200), std::string("2 hours ago"));
	ENGINE_CHECK_EQ(when_text(1000, 1000 + 90000), std::string("yesterday"));
	ENGINE_CHECK(default_projects_folder().filename() == "GameEngine Projects");
}

ENGINE_TEST(a_horde_project_starts_on_its_arena_and_its_horde_plays)
{
	const auto list = runtime::find_project_templates(templates);
	const auto *horde = by_id(list, "Horde");
	ENGINE_REQUIRE(horde != nullptr);
	ENGINE_CHECK_EQ(horde->start_scene, std::string("horde_arena.scene"));
	const auto parent = fresh("horde");
	const auto made = runtime::create_project_from_template(*horde, parent, "Last Stand");
	ENGINE_REQUIRE(made);
	const auto settings = runtime::read_project_settings(made.value());
	ENGINE_REQUIRE(settings);
	ENGINE_CHECK_EQ(settings.value().start_scene, std::string("horde_arena.scene"));
	ENGINE_CHECK_EQ(settings.value().template_name, std::string("Horde"));

	EditorSession s;
	ENGINE_REQUIRE(s.open_project(made.value()));
	ENGINE_REQUIRE(s.load(s.project_scene_path("horde_arena.scene")));
	// While editing, the view draws where each spawner's agents appear: a circle of its scatter round it.
	const auto guides = s.horde_guides();
	ENGINE_REQUIRE(guides.size() == 4);
	ENGINE_CHECK_EQ(guides.front().lines.size(), std::size_t(24));
	ENGINE_CHECK_EQ(guides.front().label, std::string("1.6/s, 30 at most, at itself"));
	ENGINE_CHECK(!s.horde_stats().playing);
	ENGINE_REQUIRE(s.play());
	ENGINE_REQUIRE(s.game() != nullptr);
	ENGINE_CHECK(s.game()->setup_issues().empty());
	ENGINE_REQUIRE(s.game()->horde() != nullptr);
	ENGINE_CHECK_EQ(s.game()->horde_spawners().size(), std::size_t(4));
	s.game()->start();
	for (int i = 0; i < 60 * 8; ++i) {
		s.update(std::chrono::microseconds(16667));
	}
	ENGINE_CHECK(s.game()->horde()->alive() > 10);
	// Drawn: each agent a posed copy of its spawner's Mannequin.
	const auto frame = s.frame(16.0 / 9);
	ENGINE_REQUIRE(frame);
	const auto drawn = s.horde_drawn();
	ENGINE_CHECK_EQ(drawn.drawn, s.game()->horde()->size());
	ENGINE_CHECK_EQ(drawn.posed, drawn.drawn); // The Mannequin's clips were found.
	// The Horde panel's numbers: every spawner, their alive adding up to the horde's.
	const auto stats = s.horde_stats();
	ENGINE_CHECK(stats.playing);
	ENGINE_REQUIRE(stats.spawners.size() == 4);
	std::size_t alive = 0;
	for (const auto &spawner_stats : stats.spawners) {
		alive += spawner_stats.alive;
		ENGINE_CHECK(spawner_stats.active);
		ENGINE_CHECK_EQ(spawner_stats.max_alive, 30u);
	}
	ENGINE_CHECK_EQ(alive, stats.alive);
	ENGINE_CHECK_EQ(stats.drawn.skinned + stats.drawn.crowd, stats.agents);
	// The right ones among its 47: starting with the word wins, then the shortest.
	const EntityId spawner = s.game()->horde_spawners().front();
	ENGINE_CHECK_EQ(s.horde_clip(spawner, horde::Clip::Idle), std::string("Idle_Loop"));
	ENGINE_CHECK_EQ(s.horde_clip(spawner, horde::Clip::Walk), std::string("Walk_Loop"));
	ENGINE_CHECK_EQ(s.horde_clip(spawner, horde::Clip::Run), std::string("Jog_Fwd_Loop"));
	ENGINE_CHECK_EQ(s.horde_clip(spawner, horde::Clip::Attack), std::string("Punch_Jab"));
	ENGINE_CHECK_EQ(s.horde_clip(spawner, horde::Clip::Hit), std::string("Hit_Head"));
	ENGINE_CHECK_EQ(s.horde_clip(spawner, horde::Clip::Die), std::string("Death01"));
	ENGINE_REQUIRE(s.stop());
}

// ---- The Third Person template (Milestone 10, slice 7) ----

ENGINE_TEST(the_third_person_template_comes_after_the_others)
{
	std::vector<std::string> problems;
	const auto list = runtime::find_project_templates(templates, &problems);
	ENGINE_CHECK(problems.empty());
	ENGINE_REQUIRE(list.size() >= 4);
	ENGINE_CHECK_EQ(list[3].id, std::string("ThirdPerson"));
	ENGINE_CHECK_EQ(list[3].name, std::string("Third Person"));
	ENGINE_CHECK(!list[3].description.empty());
	ENGINE_CHECK(list[3].project == (templates / "ThirdPerson" / "Project").lexically_normal());
	for (const char *file : {"Game.project", "Scenes/level.scene", ".mcp.json", "README.md", "ASSET_LICENSES.md", "Tests/walk_to_goal.txt", "Tests/level.test",
		     "Assets/models/Mannequin.glb", "Assets/models/rock.obj", "Assets/Scripts/CharacterAnimation.lua", "Assets/Scripts/Goal.lua",
		     "Assets/Animation/Character.animgraph"})
		ENGINE_CHECK(fs::exists(list[3].project / file));
}

ENGINE_TEST(a_third_person_project_loads_plays_and_packages_and_its_template_is_unchanged)
{
	const auto list = runtime::find_project_templates(templates);
	const auto *third = by_id(list, "ThirdPerson");
	ENGINE_REQUIRE(third != nullptr);
	const auto before = contents(templates / "ThirdPerson");
	const auto parent = fresh("third-person");
	// As the launcher makes it: its .mcp.json names this engine's relay.
	const auto relay = fs::path(u8"C:/Engine \u00e9/bin/engine_mcp.exe");
	const auto made = runtime::create_project_from_template(*third, parent, "Climber", relay);
	ENGINE_REQUIRE(made);
	const auto config = file_text(made.value() / ".mcp.json");
	ENGINE_CHECK(config.find("\"command\": \"C:/Engine \xc3\xa9/bin/engine_mcp.exe\"") != std::string::npos);
	ENGINE_CHECK(config.find("\"args\": [\"--project\", \".\"]") != std::string::npos);
	ENGINE_CHECK(file_text(third->project / ".mcp.json").find("\"command\": \"engine_mcp.exe\"") != std::string::npos);
	ENGINE_CHECK_EQ(runtime::point_mcp_config_at("{\"command\": \"engine_mcp.exe\"}", "D:\\a\"b\\engine_mcp.exe"),
		std::string("{\"command\": \"D:/a\\\"b/engine_mcp.exe\"}"));
	ENGINE_CHECK_EQ(runtime::point_mcp_config_at("{\"command\": \"engine_mcp.exe\"}", {}), std::string("{\"command\": \"engine_mcp.exe\"}"));

	const auto settings = runtime::read_project_settings(made.value());
	ENGINE_REQUIRE(settings);
	ENGINE_CHECK_EQ(settings.value().name, std::string("Climber"));
	ENGINE_CHECK_EQ(settings.value().start_scene, std::string("Scenes/level.scene"));
	ENGINE_CHECK_EQ(settings.value().template_name, std::string("ThirdPerson"));
	// Its own input: keyboard, mouse and gamepad bindings, with a Roll the fixed actions do not have.
	const auto &input = settings.value().input;
	ENGINE_REQUIRE(input.action_index("Roll").has_value());
	ENGINE_CHECK(input.action_index("Jump").has_value() && input.action_index("Sprint").has_value() && input.action_index("Shoulder").has_value());
	ENGINE_CHECK(input.axis_index("move_x").has_value() && input.axis_index("move_y").has_value() && input.axis_index("look_x").has_value() &&
		input.axis_index("look_y").has_value());
	const auto &roll = input.actions[*input.action_index("Roll")].bindings;
	const auto has = [&](gameplay::InputSource source) {
		return std::any_of(roll.begin(), roll.end(), [&](const gameplay::InputBinding &b) { return b.source == source; });
	};
	ENGINE_CHECK(has(gameplay::InputSource::Key) && has(gameplay::InputSource::MouseButton) && has(gameplay::InputSource::PadButton));

	EditorSession s;
	ENGINE_REQUIRE(s.open_project(made.value()));
	ENGINE_REQUIRE(s.load(s.project_scene_path("Scenes/level.scene")));
	ENGINE_CHECK(s.scene().size() >= 25);
	for (const char *name : {"Player", "Camera", "Step 0.2 m", "Step 0.35 m", "Step 0.5 m (too high)", "Slope 30", "Slope 45", "Slope 55 (too steep)",
		     "Corridor Left", "Low Ceiling", "Crate 1", "Rock", "Goal"})
		ENGINE_CHECK(named(s.scene(), name) != 0);
	const auto rock = s.scene().inspect(named(s.scene(), "Rock"));
	ENGINE_REQUIRE(rock.has_value() && rock->components.colliders.size() == 1);
	ENGINE_CHECK(rock->components.colliders[0].shape == ColliderShape::Mesh);
	ENGINE_REQUIRE(s.play());
	ENGINE_REQUIRE(s.game() != nullptr);
	// Its start screen is titled with the project's name, and a walk with nothing scored shows no score.
	const std::string game_name = s.play_game_name();
	ENGINE_CHECK_EQ(game_name, std::string("Climber"));
	const auto title = player::hud_title(game_name);
	ENGINE_CHECK_EQ(title, std::string("CLIMBER"));
	const auto ready = s.game()->hud();
	ENGINE_CHECK(ready.phase == gameplay::GamePhase::Ready && !ready.timed);
	ENGINE_CHECK(!player::hud_shows_score(ready));
	for (const auto &issue : s.game()->setup_issues()) std::fprintf(stderr, "issue: %s\n", issue.c_str());
	ENGINE_CHECK(s.game()->setup_issues().empty());
	const EntityId player = named(s.play_session()->scene(), "Player");
	ENGINE_CHECK(s.game()->is_character(player));
	ENGINE_CHECK_EQ(s.game()->third_person_target(), player);
	ENGINE_CHECK_EQ(s.game()->third_person_camera_entity(), named(s.play_session()->scene(), "Camera"));
	s.game()->start();
	for (int i = 0; i < 30; ++i) {
		s.update(runtime::PlaySession::fixed_step);
	}
	ENGINE_CHECK(s.runtime_ticks() >= 30);
	ENGINE_CHECK(s.play_session()->issues().empty());
	ENGINE_CHECK_EQ(s.script_errors_since_play(), std::size_t(0));
	ENGINE_REQUIRE(s.frame(16.0 / 9)); // A frame gives the animators to the animation system.
	s.update(runtime::PlaySession::fixed_step);
	const auto status = s.play_session()->animation().status(player);
	ENGINE_REQUIRE(status.has_value());
	ENGINE_CHECK_EQ(status->clip, std::string("Idle_Loop"));
	// Milestone 11: the Mannequin runs its graph, standing in its start state.
	ENGINE_CHECK(status->graph);
	ENGINE_CHECK_EQ(status->state, std::string("idle"));
	ENGINE_CHECK(s.asset_problems().empty());
	ENGINE_REQUIRE(s.stop());

	// Edited and saved in the copy.
	ENGINE_REQUIRE(s.create("Edited in the copy"));
	ENGINE_REQUIRE(s.save(s.project_scene_path("Scenes/level.scene")));
#ifdef GAMEENGINE_HAVE_PLAYER_KIT
	// It packages as a game of its own, the rock's model and the scripts in it.
	const auto out = parent / "Packaged";
	ENGINE_REQUIRE(s.begin_package(out));
	auto finished = s.wait_for_package();
	ENGINE_REQUIRE(finished.has_value());
	ENGINE_REQUIRE(static_cast<bool>(finished->result));
	for (const auto &problem : finished->problems) std::fprintf(stderr, "package: %s\n", problem.c_str());
	ENGINE_CHECK(finished->problems.empty());
	ENGINE_CHECK_EQ(finished->game, std::string("Climber"));
	ENGINE_CHECK(fs::exists(out / "Climber.exe") && fs::exists(out / "Climber.pak"));
#endif
	// The engine's template is as it was, byte for byte.
	ENGINE_CHECK(contents(templates / "ThirdPerson") == before);
}

ENGINE_TEST(a_third_person_project_walks_its_level_to_the_goal_with_its_recorded_input)
{
	const auto project = third_person_project("third-person-walk");
	const auto text = file_text(project / "Tests" / "walk_to_goal.txt");
	ENGINE_REQUIRE(!text.empty());
	constexpr std::uint64_t ticks = 900;
	const auto open = [&] {
		auto files = player::open_game_folder(project);
		ENGINE_REQUIRE(static_cast<bool>(files));
		auto game = player::PlayerGame::open(std::move(files.value()));
		ENGINE_REQUIRE(static_cast<bool>(game));
		return std::move(game.value());
	};
	auto game = open();
	auto input = player::InputScript::parse(text, ticks, game->input_bindings());
	if (!input) std::fprintf(stderr, "%s\n", input.error().message.c_str());
	ENGINE_REQUIRE(static_cast<bool>(input));

	// The run as run_headless plays it, looked at after every tick.
	game->set_interpolation(false);
	ENGINE_REQUIRE(game->choose(player::Choice::Play));
	auto *g = game->game();
	ENGINE_REQUIRE(g != nullptr);
	ENGINE_CHECK(g->setup_issues().empty());
	const auto &scene = game->run().scene();
	const EntityId hero = named(scene, "Player"), camera = g->third_person_camera_entity();
	ENGINE_REQUIRE(hero != 0 && camera != 0 && g->third_person_target() == hero);
	ENGINE_REQUIRE(g->third_person_camera() != nullptr);
	const float clearance = float(g->third_person_camera()->settings().radius * 0.95);
	physics::RaycastFilter filter;
	filter.ignore = hero;
	std::set<std::string> clips, states;
	bool blended = false, once = false, pulled_in = false, won = false, graph_throughout = true;
	double highest = 0;
	std::uint64_t inside = 0, reached = 0;
	for (std::uint64_t tick = 1; tick <= ticks; ++tick) {
		const auto given = input.value().at(tick);
		if (game->screen() == player::Screen::Playing && (given.look_x != 0 || given.look_y != 0)) g->look(given.look_x, given.look_y);
		game->set_input(given.input);
		game->update(runtime::PlaySession::fixed_step);
		g->update_view();
		ENGINE_REQUIRE(game->frame(16.0 / 9.0));
		if (won) {
			continue;
		}
		// The camera is never inside anything but the character, whatever is round it.
		const Vec3 c = where(scene, camera);
		if (game->run().physics().cast_sphere({float(c.x), float(c.y), float(c.z)}, clearance, {0, 0.001f, 0}, filter)) {
			if (inside++ < 5) std::fprintf(stderr, "tick %llu: the camera at %.3f %.3f %.3f is inside geometry\n", static_cast<unsigned long long>(tick), c.x, c.y, c.z);
		}
		pulled_in = pulled_in || g->third_person_camera()->state().blocked;
		highest = std::max(highest, where(scene, hero).y);
		if (const auto status = game->run().animation().status(hero)) {
			clips.insert(status->clip);
			// Milestone 11: the graph picks every clip; the script plays none (a played clip would leave the state empty).
			states.insert(status->state);
			graph_throughout = graph_throughout && status->graph && !status->state.empty();
			blended = blended || !status->fading_from.empty();
			once = once || (status->clip == "Roll" && !status->loop);
		}
		const auto hud = g->hud();
		if (!reached && hud.last_event == "Goal reached") reached = tick;
		won = hud.phase == gameplay::GamePhase::Won;
	}
	ENGINE_CHECK_EQ(inside, std::uint64_t(0));
	ENGINE_CHECK(pulled_in);                // The corridor and the low ceiling pulled the arm in.
	ENGINE_CHECK(highest > 1.95);           // Up the 30 and 45 degree slopes to the 2 m ledge.
	ENGINE_CHECK(reached > 0 && won);       // Announced on the HUD, then won.
	ENGINE_CHECK(game->screen() == player::Screen::Ended);
	for (const char *clip : {"Idle_Loop", "Walk_Loop", "Jog_Fwd_Loop", "Sprint_Loop", "Jump_Start", "Jump_Loop", "Jump_Land", "Roll"}) {
		if (!clips.contains(clip)) std::fprintf(stderr, "never played: %s\n", clip);
		ENGINE_CHECK(clips.contains(clip));
	}
	ENGINE_CHECK(blended && once);
	ENGINE_CHECK(graph_throughout);
	for (const char *state : {"idle", "move", "jump_start", "jump_loop", "land", "roll"}) {
		if (!states.contains(state)) std::fprintf(stderr, "never in: %s\n", state);
		ENGINE_CHECK(states.contains(state));
	}
	ENGINE_CHECK_EQ(game->script_errors(), std::uint64_t(0));
	ENGINE_CHECK(game->run().issues().empty());

	// The state JSON says so, and run_headless plays the same game: the same last line as this loop's.
	const auto state = player::state_json(ticks, *game);
	ENGINE_CHECK(state.find("\"screen\":\"ended\"") != std::string::npos);
	ENGINE_CHECK(state.find("\"phase\":\"won\"") != std::string::npos);
	ENGINE_CHECK(state.find("\"last_event\":\"Goal reached\"") != std::string::npos);
	ENGINE_CHECK(state.find("\"animators\":[{\"entity\":" + std::to_string(hero) + ",\"name\":\"Player\",\"state\":\"") != std::string::npos);
	auto again = open();
	player::HeadlessOptions options;
	options.ticks = ticks;
	options.input = std::move(input.value());
	std::ostringstream lines;
	ENGINE_REQUIRE(player::run_headless(*again, options, lines));
	ENGINE_CHECK(lines.str() == state + "\n");
}

ENGINE_TEST(a_roll_pressed_as_the_last_one_ends_shows_its_roll_animation)
{
	// CharacterAnimation.lua's timer ends a tick before the graph's `exit 1.1`. A trigger fired on the tick the graph
	// leaves `roll` would be spent there (no transition into the state it is in), and the script would carry the
	// character through a roll the graph never shows. The recorded walk rolls at tick 600; press again round 666.
	const auto project = third_person_project("third-person-second-roll");
	const auto walk = file_text(project / "Tests" / "walk_to_goal.txt");
	ENGINE_REQUIRE(!walk.empty());
	constexpr std::uint64_t ticks = 900;
	for (const std::uint64_t again : {std::uint64_t(665), std::uint64_t(666), std::uint64_t(667)}) {
		auto files = player::open_game_folder(project);
		ENGINE_REQUIRE(static_cast<bool>(files));
		auto opened = player::PlayerGame::open(std::move(files.value()));
		ENGINE_REQUIRE(static_cast<bool>(opened));
		auto game = std::move(opened.value());
		const std::string text = walk + "tick " + std::to_string(again) + ": press Roll\n";
		auto input = player::InputScript::parse(text, ticks, game->input_bindings());
		if (!input) std::fprintf(stderr, "%s\n", input.error().message.c_str());
		ENGINE_REQUIRE(static_cast<bool>(input));
		game->set_interpolation(false);
		ENGINE_REQUIRE(game->choose(player::Choice::Play));
		auto *g = game->game();
		ENGINE_REQUIRE(g != nullptr);
		const EntityId hero = named(game->run().scene(), "Player");
		ENGINE_REQUIRE(hero != 0);
		std::vector<std::uint64_t> entered;   // Ticks the graph went into `roll`.
		std::uint64_t last_roll = 0;          // The last tick it was in `roll`.
		std::string was;
		for (std::uint64_t tick = 1; tick <= ticks; ++tick) {
			const auto given = input.value().at(tick);
			if (game->screen() == player::Screen::Playing && (given.look_x != 0 || given.look_y != 0)) g->look(given.look_x, given.look_y);
			game->set_input(given.input);
			game->update(runtime::PlaySession::fixed_step);
			g->update_view();
			if (game->screen() != player::Screen::Playing) {
				break;
			}
			const auto status = game->run().animation().status(hero);
			ENGINE_REQUIRE(status.has_value());
			const std::string now = status->state;
			if (now == "roll" && was != "roll") entered.push_back(tick);
			if (now == "roll") last_roll = tick;
			was = now;
		}
		std::fprintf(stderr, "press at %llu: rolls entered at", static_cast<unsigned long long>(again));
		for (const auto t : entered) std::fprintf(stderr, " %llu", static_cast<unsigned long long>(t));
		std::fprintf(stderr, ", last in roll at %llu\n", static_cast<unsigned long long>(last_roll));
		ENGINE_REQUIRE(!entered.empty());
		ENGINE_CHECK_EQ(entered.front(), std::uint64_t(600));
		if (again == 665) {
			// Still rolling on 665: the press is ignored, as it always was.
			ENGINE_CHECK_EQ(entered.size(), std::size_t(1));
		} else {
			// 666, the tick the graph leaves `roll`: held for one tick. 667: at once. Either way the roll shows whole.
			ENGINE_CHECK_EQ(entered.size(), std::size_t(2));
			if (entered.size() == 2) {
				ENGINE_CHECK_EQ(entered[1], std::uint64_t(667));
				ENGINE_CHECK(last_roll >= 667 + 60);   // The whole 1.1 s, not cut short.
			}
		}
		ENGINE_CHECK_EQ(game->script_errors(), std::uint64_t(0));
	}
}

ENGINE_TEST(by_touch_the_third_person_template_walks_at_half_speed_on_half_a_stick_rolls_and_swaps_its_shoulder)
{
	// Milestone 11, slice 10: the phone's controls fed in as the Android host feeds them (fingers, TouchControls, the
	// game's own InputMap), on the layout the template's bindings make: no touch lines in its Game.project.
	const auto project = third_person_project("third-person-touch");
	auto files = player::open_game_folder(project);
	ENGINE_REQUIRE(static_cast<bool>(files));
	auto opened = player::PlayerGame::open(std::move(files.value()));
	ENGINE_REQUIRE(static_cast<bool>(opened));
	auto game = std::move(opened.value());
	const auto &layout = *game->touch_layout();
	ENGINE_REQUIRE(layout.buttons.size() == 3);
	gameplay::TouchFingers fingers;
	gameplay::TouchControls controls(layout);
	gameplay::InputMap map(*game->input_bindings());
	controls.arrange(1600, 720, 2);
	fingers.set_stick_radius(controls.stick_radius());
	fingers.set_classifier([&](float x, float y) { return controls.classify(x, y); });
	const auto button = [&](const char *action) {
		for (const auto &b : controls.buttons())
			if (b.action == action) return gameplay::Point{b.x, b.y};
		ENGINE_REQUIRE(false);
		return gameplay::Point{};
	};

	game->set_interpolation(false);
	ENGINE_REQUIRE(game->choose(player::Choice::Play));
	auto *g = game->game();
	ENGINE_REQUIRE(g != nullptr && g->third_person_camera() != nullptr);
	const auto &scene = game->run().scene();
	const EntityId hero = named(scene, "Player");
	ENGINE_REQUIRE(hero != 0);
	const auto tick = [&] {
		controls.feed(fingers, map);
		const auto input = map.take(std::chrono::duration<double>(runtime::PlaySession::fixed_step).count());
		g->look(input.look_x, input.look_y);
		game->set_input(input);
		game->update(runtime::PlaySession::fixed_step);
		g->update_view();
	};
	// Metres a second across the ground over the next `ticks` ticks.
	const auto speed = [&](int ticks) {
		const Vec3 from = where(scene, hero);
		for (int i = 0; i < ticks; ++i) tick();
		const Vec3 to = where(scene, hero);
		return std::hypot(to.x - from.x, to.z - from.z) / (ticks / 60.0);
	};

	// The thumb at 0.9 of the stick (short of the rim, so not sprinting), then half that: half the speed.
	const float r = controls.stick_radius(), x = 300, y = 500;
	fingers.down(1, x, y);
	fingers.moved(1, x, y - r * 0.9f);
	(void)speed(40);
	const double fast = speed(20);
	fingers.moved(1, x, y - r * 0.45f);
	(void)speed(40);
	const double slow = speed(20);
	std::fprintf(stderr, "by touch: %.3f m/s at 0.9 of the stick, %.3f at 0.45\n", fast, slow);
	ENGINE_CHECK(fast > 3.5);
	ENGINE_CHECK_NEAR(slow / fast, 0.5, 0.03);
	ENGINE_CHECK(map.device() == gameplay::InputMap::Device::Screen);

	// ROLL tapped within a frame: the graph rolls.
	const auto roll = button("Roll");
	fingers.down(2, roll.x, roll.y);
	fingers.up(2);
	bool rolled = false;
	for (int i = 0; i < 10 && !rolled; ++i) {
		tick();
		const auto status = game->run().animation().status(hero);
		rolled = status && status->state == "roll";
	}
	ENGINE_CHECK(rolled);

	// SHOULDER: the camera goes over the other shoulder.
	const double side = g->third_person_camera()->state().side;
	const auto shoulder = button("Shoulder");
	fingers.down(3, shoulder.x, shoulder.y);
	tick();
	fingers.up(3);
	tick();
	ENGINE_CHECK_EQ(g->third_person_camera()->state().side, -side);
	ENGINE_CHECK_EQ(game->script_errors(), std::uint64_t(0));
}

ENGINE_TEST(the_third_person_level_s_high_step_and_steep_slope_stop_the_character_and_its_crates_are_pushed)
{
	const auto project = third_person_project("third-person-stops");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(project));
	ENGINE_REQUIRE(s.load(s.project_scene_path("Scenes/level.scene")));
	const EntityId player = named(s.scene(), "Player");
	ENGINE_REQUIRE(player != 0);
	gameplay::InputFrame forward;
	forward.held[std::size_t(gameplay::Action::MoveForward)] = true;
	// Stands the character at a place facing -Z, as the camera looks, and walks it forward for `ticks`.
	const auto walk = [&](Vec3 from, int ticks, const char *watched) {
		auto t = s.scene().inspect(player)->transform;
		t.position = from;
		ENGINE_REQUIRE(s.execute(commands::SetTransform{player, t}));
		ENGINE_REQUIRE(s.play());
		ENGINE_REQUIRE(s.game() != nullptr);
		s.game()->start();
		const auto &run = s.play_session()->scene();
		const Vec3 thing_before = watched ? where(run, named(run, watched)) : Vec3{};
		double highest = 0;
		bool always_grounded = true;
		for (int i = 0; i < ticks; ++i) {
			s.set_game_input(forward);
			s.update(runtime::PlaySession::fixed_step);
			highest = std::max(highest, where(run, player).y);
			const auto *state = s.game()->character(player);
			if (state == nullptr || !state->grounded) always_grounded = false;
		}
		const Vec3 end = where(run, player);
		const Vec3 thing = watched ? where(run, named(run, watched)) : Vec3{};
		std::fprintf(stderr, "from %.2f %.2f %.2f: at %.3f %.3f %.3f, at most %.3f high, %s; %s moved %.3f\n", from.x, from.y, from.z, end.x, end.y, end.z,
			highest, always_grounded ? "always grounded" : "left the ground", watched ? watched : "nothing",
			std::hypot(thing.x - thing_before.x, thing.z - thing_before.z));
		ENGINE_REQUIRE(s.stop());
		return std::tuple{end, highest, std::hypot(thing.x - thing_before.x, thing.z - thing_before.z), always_grounded};
	};
	// The 0.5 m step's face is at z = -5: the capsule (radius 0.3) stops against it, on the ground.
	{
		const auto [end, highest, moved, grounded] = walk({-4.5, 0, -2}, 150, nullptr);
		ENGINE_CHECK(end.z > -5.0 && end.z < -4.5);
		ENGINE_CHECK(highest < 0.05);
		ENGINE_CHECK(grounded);
	}
	// The 55 degree slope starts at z = -16 and climbs 1.5 m: never walked up, the character ends at its foot, on the
	// floor and grounded every tick. The capsule's round bottom (radius 0.3) touches the slope while its centre is still
	// short of z = -16, so it stops a little before it; it never rises even a centimetre, far below step_height 0.4.
	{
		const auto [end, highest, moved, grounded] = walk({4.5, 0, -13}, 180, nullptr);
		ENGINE_CHECK(highest < 0.01);
		ENGINE_CHECK(end.y < 0.01);
		ENGINE_CHECK(end.z > -16.0 && end.z < -15.5);
		ENGINE_CHECK(grounded);
	}
	// The 0.35 m step on the way is climbed, as a check that the walk works from a standing start.
	{
		const auto [end, highest, moved, grounded] = walk({0, 0, -8.5}, 60, nullptr);
		ENGINE_CHECK_NEAR(highest, 0.35, 0.03);
	}
	// A crate in the yard is pushed along.
	{
		const auto [end, highest, moved, grounded] = walk({3, 0, -42.5}, 150, "Crate 1");
		ENGINE_CHECK(moved > 0.3);
	}
}
