#pragma once
// What a person chose on the player's Settings screen (Milestone 7, D6), kept between runs in
// %LOCALAPPDATA%\<Game>\settings.ini. The game's Game.project gives the first values.
//
//   [display]
//   width = 1600
//   height = 900
//   fullscreen = 0
//   vsync = 1
//
//   [controls]
//   mouse_sensitivity = 1
//   invert_y = 0
//
// A value that is missing, unknown or out of range keeps its default, so a damaged file never stops the game.
#include <engine/core/Result.hpp>
#include <engine/runtime/project_settings.h>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::player {

struct UserSettings {
    int width = 1600, height = 900; // The window's size; fullscreen uses the screen's own.
    bool fullscreen = false, vsync = true;
    double mouse_sensitivity = 1; // Times the game's own, min_sensitivity to max_sensitivity.
    bool invert_y = false;
    bool operator==(const UserSettings &) const = default;
};

inline constexpr std::string_view user_settings_file = "settings.ini";
inline constexpr double min_sensitivity = 0.1, max_sensitivity = 5;
inline constexpr int min_width = 640, min_height = 360, max_size = 16384;

// The game's window settings, with the controls at their defaults.
UserSettings default_user_settings(const runtime::ProjectSettings &);
// Reads what it can over `defaults`. Each value it could not use is named in `problems`.
UserSettings parse_user_settings(std::string_view text, const UserSettings &defaults, std::vector<std::string> *problems = nullptr);
std::string write_user_settings(const UserSettings &);
// <folder>/settings.ini over `defaults`; the defaults alone when there is no file.
UserSettings load_user_settings(const std::filesystem::path &folder, const UserSettings &defaults, std::vector<std::string> *problems = nullptr);
// Written in one step, making the folder when it is not there.
Result<void> save_user_settings(const std::filesystem::path &folder, const UserSettings &);

// %LOCALAPPDATA%\<game name>: where a game keeps its settings and its logs.
Result<std::filesystem::path> default_user_folder(std::string_view game_name);
// The window sizes the Settings screen offers on a screen this large, smallest first, `current` among them.
std::vector<std::pair<int, int>> offered_resolutions(int screen_width, int screen_height, std::pair<int, int> current);

// Writes a whole file or nothing: to a temporary beside it, then renamed over it.
Result<void> write_file_atomically(const std::filesystem::path &, std::string_view text);
// A UTF-8 name as a path, and back.
std::filesystem::path utf8_path(std::string_view);
std::string path_text(const std::filesystem::path &);

} // namespace engine::player
