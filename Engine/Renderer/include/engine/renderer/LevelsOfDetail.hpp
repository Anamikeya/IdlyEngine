#pragma once
#include <engine/renderer/InstanceTiles.hpp>
#include <engine/renderer/RenderSnapshot.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// Which level of detail something is drawn in (Milestone 12, slice 3): by how large it is on the screen. Plain CPU code: the
// renderer keeps the choices, tests make them without a GPU. Drawing only: no tick, collision or saved state reads any of it.
//
// A level strays from its model by a known share of the model's longest side (assets::MeshLevel::error). It is good enough
// while that share of the size on the screen is at most level_error_pixels, so a level's threshold is a size in pixels:
// level_error_pixels / error. The size goes by the distance from the eye, not by the depth into the view, so turning the
// camera never changes a level.
namespace engine::renderer {

// How far, in pixels of the viewport, a level may stray from the model. The host's bias multiplies it. At 4
// every switch on the district's models stays within Milestone 12's bound for a visible pop (docs/evidence/m12-lod).
inline constexpr double level_error_pixels = 4;
#ifdef __ANDROID__
inline constexpr double default_level_bias = 2; // A phone's pixels are far smaller to the eye than a monitor's, and its GPU slower.
#else
inline constexpr double default_level_bias = 1;
#endif
// A finer level is taken as soon as the one drawn is no longer good enough; a coarser one only once the size is this share
// below its threshold, so that something standing at a threshold does not change back and forth.
inline constexpr double level_hysteresis = 0.1;
// The error is one of shape only. A level that strays less than this is taken to stray this much, or it would be drawn from
// up close, where its shading tells: nothing larger than level_error_pixels / this (667 pixels) is drawn in a level.
inline constexpr double least_level_error = 0.006;
inline constexpr std::uint8_t no_level = 255; // Not chosen yet.

// Whence sizes on the screen are judged.
struct LevelView {
    std::array<double, 3> eye{};
    double pixels = 0;         // A metre a metre away takes this many (in an orthographic view: a metre anywhere).
    bool orthographic = false;
    bool operator==(const LevelView &) const = default;
};
// `bias` above 1 takes coarser levels earlier, below 1 later; 0 always draws the model itself.
LevelView level_view(const RenderCamera &camera, unsigned viewport_height, double bias);
// The same view in the space whose points `world` places, for sizes and boxes in that space. Under a stretch, sizes come
// out as large as they can be.
LevelView in_space_of(const LevelView &view, const WorldTransform &world);
// How many pixels something `longest` metres long takes, in a box: by the box's nearest point, infinite from inside it.
double pixels_on_screen(const LevelView &view, const InstanceBox &box, double longest);

// The size in pixels at and below which each level after the model may be drawn, from the levels' errors. Descending.
std::vector<double> level_thresholds(std::span<const double> errors);
// Which of those levels are ever drawn, ascending: one that comes in no sooner than the next, coarser one never is.
std::vector<std::size_t> levels_drawn(std::span<const double> thresholds);
// The level for a size on the screen: 0 is the model. `current` is what it was drawn in, or no_level.
std::uint8_t choose_level(double pixels, std::span<const double> thresholds, std::uint8_t current);

} // namespace engine::renderer
