#pragma once
// A project's settings (Milestone 7, D2): <project>/Game.project, a versioned text file like the scene and asset files.
// The editor writes it, the packager copies it into a package, and the player reads it there.
//
//   ENGINE_PROJECT 1
//   name "Physics Shooter"
//   version "1.0"
//   start_scene "physics_shooter.scene"
//   package_scene "levels/two.scene"     (any number, each once)
//   credits "ASSET_LICENSES.md"
//   window 1600 900
//   fullscreen 0
//   vsync 1
//   engine 9                              (Milestone 9: the engine release that last wrote it; none before)
//   template "PhysicsShooter"             (the template the project was made from; none for older projects)
//
// name and start_scene are required; the others keep their defaults when left out. Unknown or repeated keys (but
// package_scene) and values out of range are errors.
#include <engine/core/Result.hpp>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace engine::runtime {

struct ProjectSettings {
    // The game's name: its window's title and the name of its package's files. 1 to 64 bytes that a file name can hold.
    std::string name;
    std::string version = "1.0"; // 1 to 32 letters, digits, '.', '-', '_' or '+'.
    // A scene file, relative to the project folder and '/'-separated: the scene the game starts with.
    std::string start_scene;
    // More scenes a package holds besides the start scene, such as levels a script loads.
    std::vector<std::string> package_scenes;
    // A text file in the project, relative and '/'-separated, that a package's THIRD_PARTY_NOTICES.txt carries after the
    // engine's libraries: the credits and licences of the game's assets. Empty for none.
    std::string credits;
    int window_width = 1600, window_height = 900; // The window's first size: 640x360 to 16384x16384.
    bool fullscreen = false, vsync = true;
    // The engine release that last wrote the file: 0 for files from before Milestone 9. An editor refuses a project from
    // a newer release than its own (current_engine_release).
    int engine_release = 0;
    // The template the project was made from (project_templates.h), for the record; empty for projects made otherwise.
    std::string template_name;
    bool operator==(const ProjectSettings &) const = default;
};

inline constexpr std::string_view project_file_name = "Game.project";
// This engine's release, written into each Game.project it saves.
inline constexpr int current_engine_release = 9;
// A project's asset folder, and where a game's pack keeps it.
inline constexpr std::string_view project_assets_folder = "Assets";
inline constexpr std::size_t max_package_scenes = 256;

Result<void> validate_project_settings(const ProjectSettings &);
Result<ProjectSettings> parse_project_settings(std::string_view text);
std::string write_project_settings(const ProjectSettings &);
// <project>/Game.project. NotFound when the project has none.
Result<ProjectSettings> read_project_settings(const std::filesystem::path &project);
// Validated, then written in one step.
Result<void> save_project_settings(const std::filesystem::path &project, const ProjectSettings &);
// For a project without settings: named after its folder (made fit for a file name), starting with `scene` when it is
// a scene file in the project, else the first scene file found in it, in path order.
ProjectSettings default_project_settings(const std::filesystem::path &project, const std::filesystem::path &scene = {});
// The project's scene files, as start_scene names them, in path order; at most 8 folders deep.
std::vector<std::string> project_scene_files(const std::filesystem::path &project);

} // namespace engine::runtime
