#pragma once
// How heavy a picture a phone is given (Milestone 8), and what a project says about it (Milestone 13). A game may carry its
// own numbers in Game.project, for a scene that is too heavy for the defaults:
//
//   phone_graphics scale 0.5 shadows 0 skinned 16
//
// The words are scale, msaa, fxaa, shadows and skinned, each once and in any order, with at least one; what is left out
// keeps the engine's default. The extras a PC passes when it starts the app win over both. Nothing of this reaches the
// Windows player or the editor. No Android here, so it is tested on Windows; the host is Engine/Android/src/phone_host.h.
#include <engine/core/Result.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::runtime {

inline constexpr float min_phone_scale = 0.25f, max_phone_scale = 1.0f;
inline constexpr int max_phone_msaa = 4, max_phone_shadows = 3, max_phone_skinned = 4096;

// How the scene is drawn on a phone. On a Redmi A4 (Adreno 611, 1640x720) a game is held back by the pixels the GPU
// fills, not the CPU: Dead Signal's waves ran at 18-19 fps at full size with 4x MSAA, 41-43 at 60% size, 48-51 without
// MSAA, and 55-57 with low shadows as well.
struct PhoneGraphics {
    float scale = 0.6f;          // Of the window's pixels the scene is drawn at; the UI stays sharp.
    unsigned msaa = 1;           // Samples.
    bool fxaa = true;
    int shadows = 1;             // The most a scene gets: engine::ShadowQuality as a number, 0 (off) to 3.
    double shadow_distance = 30; // The furthest shadows reach, in metres.
    bool autopilot = false;      // The game plays itself, where it can (for measuring); where it cannot, Play is pressed for it.
    int skinned = -1;            // Of a horde, the nearest agents drawn with a skeleton of their own; -1 leaves the engine's number.
    std::string scene;           // The scene the game opens with, by its name in Game.project; empty for the game's own.
    // For measuring (Milestone 14, slice 0; docs/PLAYER.md, "On a phone").
    std::vector<std::uint64_t> time_pictures; // The ticks whose frames are timed (picture_timing.h); empty for none.
    bool resume = false;                      // Resume is pressed for a game that paused, once the app is in front again.
    int fill_memory = 0;                      // Takes memory until the app has this many MiB in all, or the phone warns; 0 for none.
};
inline constexpr int max_fill_memory = 1220; // MiB. The user allowed 1.2 GiB (1228) on the phone, and dumpsys counts about 5 more than the app.
inline constexpr std::size_t max_timed_pictures = 8;
// Ticks as --time-pictures and the time_pictures extra give them: "300,1500,2700", whole numbers from 1 up, each above the
// one before, at most max_timed_pictures.
Result<std::vector<std::uint64_t>> parse_timed_ticks(std::string_view text);

// What a project's phone_graphics line sets.
struct ProjectPhoneGraphics {
    std::optional<float> scale;
    std::optional<int> msaa;
    std::optional<bool> fxaa;
    std::optional<int> shadows;
    std::optional<int> skinned;
    bool empty() const { return *this == ProjectPhoneGraphics{}; }
    bool operator==(const ProjectPhoneGraphics &) const = default;
};

Result<void> validate_phone_graphics(const ProjectPhoneGraphics &);
// The line's value, without the key. Unlike the extras, a value out of range is an error.
Result<ProjectPhoneGraphics> parse_phone_graphics(std::string_view value);
std::string write_phone_graphics(const ProjectPhoneGraphics &);

// The engine's defaults, then the project's line, then the extras: `extra` gives the text of one by its name, or empty.
// Values past their range are taken as the nearest end; text that is no number counts as 0.
PhoneGraphics phone_graphics(const ProjectPhoneGraphics &project, const std::function<std::string(const char *name)> &extra);
std::string describe(const PhoneGraphics &);

} // namespace engine::runtime
