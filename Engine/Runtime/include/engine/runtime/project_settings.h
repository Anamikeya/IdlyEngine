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
//   input_action "Jump" key:Space pad:A   (Milestone 10: the game's own input, any number; see gameplay/input.h)
//   input_axis "move_y" keys:S,W pad:LeftY- dead_zone 0.2
//   touch_stick left move_x move_y sprint "Sprint"        (Milestone 11: the phone's controls, naming the game's own
//   touch_look look_x look_y scale 1                       actions and axes; see gameplay/touch_controls.h. Stick and
//   touch_button "Roll" at 168 52 radius 28 label "ROLL"   look once each, buttons any number)
//   phone_graphics scale 0.5 shadows 0 skinned 16         (Milestone 13: how heavy a picture a phone is given, where the
//                                                          engine's defaults do not fit; see phone_graphics.h)
//   highlight 1 0.667 0.157                               (Milestone 14: the colour drawn round what the player can use,
//                                                          red, green and blue 0 to 1, or none; this orange if left out)
//   textures compressed                                   (Milestone 14, slice 6a: a package holds this game's textures
//                                                          compressed for the graphics chip; package/texture_cook.h)
//
// name and start_scene are required; the others keep their defaults when left out. Unknown or repeated keys (but
// package_scene, input_action, input_axis and touch_button) and values out of range are errors. A project with no input
// lines plays with gameplay::InputBindings::shooter_defaults(), the fixed actions on the keys they always had; one with
// no touch lines gets a layout made from its bindings (gameplay::effective_touch_layout).
#include <engine/core/Result.hpp>
#include <engine/gameplay/input.h>
#include <engine/gameplay/touch_controls.h>
#include <engine/runtime/phone_graphics.h>
#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::runtime {

inline constexpr std::array<double, 3> default_highlight{1, 0.667, 0.157};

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
    // The game's named actions and axes; empty for the default ones (gameplay::effective_bindings).
    gameplay::InputBindings input;
    // The game's touch controls as its touch lines give them; empty for a layout made from the bindings.
    gameplay::TouchLayout touch;
    // What the game changes of the phone's graphics; empty for the engine's defaults.
    ProjectPhoneGraphics phone;
    // The outline of what the played character can use, on a screen's scale; empty for none. A phone draws none: it costs more
    // than 1 ms there (docs/evidence/m14-baseline).
    std::optional<std::array<double, 3>> highlight = default_highlight;
    // Whether a package holds the textures compressed; the game's files stay as they are.
    bool compress_textures = false;
    bool operator==(const ProjectSettings &) const = default;
};

inline constexpr std::string_view project_file_name = "Game.project";
// This engine's release, written into each Game.project it saves.
inline constexpr int current_engine_release = 11;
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
