// What makes a project a game that can be packaged (Milestone 7), in the editor without a window. Slice 0: the project's
// settings, from Game.project or the defaults. Real EditorSession, asset database and files.
#include "engine/test/test.h"

#include <engine/editor/EditorSession.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::editor;
namespace fs = std::filesystem;

namespace {
const fs::path sample = fs::path(GAMEENGINE_TEST_SAMPLES_DIR) / "PhysicsShooter";

fs::path fresh_project(const std::string &name)
{
	const auto folder = fs::temp_directory_path() / ("engine-package-" + name);
	fs::remove_all(folder);
	fs::create_directories(folder / "Assets");
	return folder;
}
} // namespace

ENGINE_TEST(project_settings_come_from_game_project)
{
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(sample));
	ENGINE_CHECK(s.has_project_settings());
	ENGINE_CHECK(s.project_settings_problem().empty());
	const auto settings = s.project_settings();
	ENGINE_CHECK_EQ(settings.name, std::string("Physics Shooter"));
	ENGINE_CHECK_EQ(settings.start_scene, std::string("physics_shooter.scene"));
	ENGINE_CHECK(settings.window_width == 1600 && settings.window_height == 900 && settings.vsync && !settings.fullscreen);
	const auto scenes = s.project_scenes();
	ENGINE_CHECK(std::find(scenes.begin(), scenes.end(), "physics_shooter.scene") != scenes.end());
}

ENGINE_TEST(a_project_without_settings_gets_defaults_until_they_are_saved)
{
	const auto folder = fresh_project("defaults");
	EditorSession s;
	ENGINE_REQUIRE(s.open_project(folder));
	ENGINE_CHECK(!s.has_project_settings());
	ENGINE_CHECK(s.project_settings_problem().empty());
	ENGINE_CHECK_EQ(s.project_settings().name, std::string("engine-package-defaults"));
	ENGINE_CHECK(s.project_settings().start_scene.empty());
	// The open scene is where a new game starts.
	ENGINE_REQUIRE(s.create());
	fs::create_directories(folder / "levels");
	ENGINE_REQUIRE(s.save(folder / "levels" / "first.scene"));
	ENGINE_CHECK_EQ(s.project_settings().start_scene, std::string("levels/first.scene"));
	ENGINE_CHECK(s.project_scenes() == (std::vector<std::string>{"levels/first.scene"}));
	auto settings = s.project_settings();
	settings.name = "First Light";
	settings.fullscreen = true;
	ENGINE_REQUIRE(s.save_project_settings(settings));
	ENGINE_CHECK(s.has_project_settings());
	ENGINE_CHECK(s.project_settings() == settings);
	ENGINE_CHECK(fs::is_regular_file(folder / "Game.project"));
	// Refused values are not written.
	auto bad = settings;
	bad.start_scene = "../outside.scene";
	ENGINE_CHECK(!s.save_project_settings(bad));
	ENGINE_CHECK(s.project_settings() == settings);
	// A file that does not read gives the defaults, and says why.
	std::ofstream(folder / "Game.project", std::ios::trunc) << "ENGINE_PROJECT 1\nname \"Broken\n";
	ENGINE_CHECK(!s.has_project_settings());
	ENGINE_CHECK(!s.project_settings_problem().empty());
	ENGINE_CHECK_EQ(s.project_settings().name, std::string("engine-package-defaults"));
	fs::remove_all(folder);
}

ENGINE_TEST(project_settings_need_a_project)
{
	EditorSession s;
	ENGINE_CHECK(!s.has_project_settings());
	ENGINE_CHECK(s.project_scenes().empty());
	runtime::ProjectSettings settings;
	settings.name = "Game";
	settings.start_scene = "main.scene";
	ENGINE_CHECK(!s.save_project_settings(settings));
}
