// Scene files in a project (Milestone 9, slice 0): listed from every folder, made the start scene, duplicated, renamed
// with Game.project following, and deleted only when neither open nor the start scene. Real EditorSession and files.
#include "engine/test/test.h"

#include <engine/editor/EditorSession.hpp>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::editor;
namespace fs = std::filesystem;

namespace {

fs::path fresh_project(const std::string &name)
{
	const auto folder = fs::temp_directory_path() / ("engine-scenes-" + name);
	fs::remove_all(folder);
	fs::create_directories(folder / "Assets");
	return folder;
}

bool has(const std::vector<std::string> &list, const std::string &item)
{
	return std::find(list.begin(), list.end(), item) != list.end();
}

// A project with main.scene at its root and two levels in Scenes/, main.scene open.
void three_scenes(EditorSession &s, const fs::path &folder)
{
	ENGINE_REQUIRE(s.open_project(folder));
	ENGINE_REQUIRE(s.create());
	fs::create_directories(folder / "Scenes");
	ENGINE_REQUIRE(s.save(folder / "Scenes" / "level 1.scene"));
	ENGINE_REQUIRE(s.save(folder / "Scenes" / "level 2.scene"));
	ENGINE_REQUIRE(s.save(folder / "main.scene"));
}

} // namespace

ENGINE_TEST(scenes_are_listed_from_every_folder_of_the_project)
{
	const auto folder = fresh_project("list");
	EditorSession s;
	three_scenes(s, folder);
	ENGINE_CHECK(s.project_scenes() == (std::vector<std::string>{"Scenes/level 1.scene", "Scenes/level 2.scene", "main.scene"}));
	ENGINE_CHECK_EQ(s.scene_name(), std::string("main.scene"));
	ENGINE_CHECK(fs::exists(s.project_scene_path("Scenes/level 1.scene")));
}

ENGINE_TEST(a_scene_becomes_the_start_scene)
{
	const auto folder = fresh_project("start");
	EditorSession s;
	three_scenes(s, folder);
	auto settings = s.project_settings();
	settings.package_scenes = {"Scenes/level 2.scene"};
	ENGINE_REQUIRE(s.save_project_settings(settings));
	ENGINE_REQUIRE(s.set_start_scene("Scenes/level 2.scene"));
	ENGINE_CHECK_EQ(s.project_settings().start_scene, std::string("Scenes/level 2.scene"));
	ENGINE_CHECK(s.project_settings().package_scenes.empty()); // The start scene is always packaged.
	ENGINE_CHECK(!s.set_start_scene("Scenes/missing.scene"));
}

ENGINE_TEST(a_duplicate_gets_the_next_free_copy_name)
{
	const auto folder = fresh_project("duplicate");
	EditorSession s;
	three_scenes(s, folder);
	const auto first = s.duplicate_scene("Scenes/level 1.scene");
	ENGINE_REQUIRE(first);
	ENGINE_CHECK_EQ(first.value(), std::string("Scenes/level 1 copy.scene"));
	const auto second = s.duplicate_scene("Scenes/level 1.scene");
	ENGINE_REQUIRE(second);
	ENGINE_CHECK_EQ(second.value(), std::string("Scenes/level 1 copy 2.scene"));
	ENGINE_CHECK(fs::file_size(folder / "Scenes" / "level 1 copy 2.scene") == fs::file_size(folder / "Scenes" / "level 1.scene"));
	ENGINE_CHECK(!s.duplicate_scene("nowhere.scene"));
}

ENGINE_TEST(a_rename_moves_game_project_and_the_open_scene_with_it)
{
	const auto folder = fresh_project("rename");
	EditorSession s;
	three_scenes(s, folder);
	auto settings = s.project_settings();
	settings.start_scene = "main.scene";
	settings.package_scenes = {"Scenes/level 1.scene"};
	ENGINE_REQUIRE(s.save_project_settings(settings));

	const auto level = s.rename_scene("Scenes/level 1.scene", "  The Docks ");
	ENGINE_REQUIRE(level);
	ENGINE_CHECK_EQ(level.value(), std::string("Scenes/The Docks.scene"));
	ENGINE_CHECK(fs::exists(folder / "Scenes" / "The Docks.scene") && !fs::exists(folder / "Scenes" / "level 1.scene"));
	ENGINE_CHECK(s.project_settings().package_scenes == (std::vector<std::string>{"Scenes/The Docks.scene"}));

	// The open scene: its file and the start scene follow, so Save writes the new file.
	const auto start = s.rename_scene("main.scene", "Title.scene");
	ENGINE_REQUIRE(start);
	ENGINE_CHECK_EQ(s.scene_name(), std::string("Title.scene"));
	ENGINE_CHECK_EQ(s.project_settings().start_scene, std::string("Title.scene"));

	ENGINE_CHECK(!s.rename_scene("Title.scene", "Scenes/elsewhere"));        // No folders.
	ENGINE_CHECK(!s.rename_scene("Title.scene", "   "));                     // A name is needed.
	ENGINE_CHECK(!s.rename_scene("Scenes/level 2.scene", "The Docks.scene")); // Taken.
	ENGINE_CHECK(has(s.project_scenes(), "Scenes/level 2.scene"));
}

ENGINE_TEST(the_open_and_start_scenes_are_not_deleted_and_others_are)
{
	const auto folder = fresh_project("delete");
	EditorSession s;
	three_scenes(s, folder);
	auto settings = s.project_settings();
	settings.start_scene = "Scenes/level 1.scene";
	settings.package_scenes = {"Scenes/level 2.scene"};
	ENGINE_REQUIRE(s.save_project_settings(settings));

	// The tests delete outright: the editor's Recycle Bin is the user's.
	ENGINE_CHECK(!s.delete_scene("main.scene", false));           // Open.
	ENGINE_CHECK(!s.delete_scene("Scenes/level 1.scene", false)); // The start scene.
	ENGINE_CHECK(has(s.project_scenes(), "main.scene") && has(s.project_scenes(), "Scenes/level 1.scene"));

	ENGINE_REQUIRE(s.delete_scene("Scenes/level 2.scene", false));
	ENGINE_CHECK(!fs::exists(folder / "Scenes" / "level 2.scene"));
	ENGINE_CHECK(!has(s.project_scenes(), "Scenes/level 2.scene"));
	ENGINE_CHECK(s.project_settings().package_scenes.empty());
	ENGINE_CHECK(!s.delete_scene("Scenes/level 2.scene", false)); // Already gone.
}
