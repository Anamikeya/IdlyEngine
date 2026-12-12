// Projects made from templates (Milestone 9, slice 1): the engine's Templates folder lists them; a new project is a copy
// in a folder of its own that opens, loads its start scene, plays and packages, and editing it leaves the template as it
// was. Game.project records the engine release and the template; a project from a newer engine is refused.
#include "engine/test/test.h"

#include <engine/editor/EditorSession.hpp>
#include <engine/editor/RecentProjects.hpp>
#include <engine/runtime/project_settings.h>
#include <engine/runtime/project_templates.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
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
