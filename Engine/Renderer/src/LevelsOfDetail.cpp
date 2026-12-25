#include <engine/renderer/LevelsOfDetail.hpp>
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <limits>

namespace engine::renderer {

LevelView level_view(const RenderCamera &camera, unsigned viewport_height, double bias) {
    LevelView view;
    const auto &m = camera.world.matrix;
    view.eye = {m[12], m[13], m[14]};
    view.orthographic = camera.lens.orthographic_half_height > 0;
    // The projection's second row takes half the viewport's height to 1.
    const double pixels = std::abs(camera.projection.matrix[5]) * double(viewport_height) / 2;
    view.pixels = bias > 0 ? pixels / bias : std::numeric_limits<double>::infinity();
    return view;
}

LevelView in_space_of(const LevelView &view, const WorldTransform &world) {
    const auto m = glm::make_mat4(world.matrix.data());
    const glm::dmat3 turn(m);
    std::array<double, 3> scale{};
    for (int a = 0; a < 3; ++a) scale[std::size_t(a)] = glm::length(turn[a]);
    const auto [least, most] = std::ranges::minmax(scale);
    LevelView out = view;
    const double det = glm::determinant(turn);
    if (!(least > 0) || !std::isfinite(most) || !std::isfinite(det) || det == 0) {
        out.pixels = std::numeric_limits<double>::infinity(); // Flattened: nothing to judge by.
        return out;
    }
    const auto eye = glm::inverse(turn) * (glm::dvec3(view.eye[0], view.eye[1], view.eye[2]) - glm::dvec3(m[3]));
    out.eye = {eye.x, eye.y, eye.z};
    // A size over a distance is the same in both spaces, but for a stretch. Without a distance only the size changes.
    out.pixels = view.pixels * (view.orthographic ? most : most / least);
    return out;
}

double pixels_on_screen(const LevelView &view, const InstanceBox &box, double longest) {
    if (view.orthographic) return longest * view.pixels;
    double square = 0;
    for (std::size_t a = 0; a < 3; ++a) {
        const double beyond = std::max(std::abs(view.eye[a] - double(box.center[a])) - double(box.half[a]), 0.0);
        square += beyond * beyond;
    }
    return square > 0 ? longest * view.pixels / std::sqrt(square) : std::numeric_limits<double>::infinity();
}

std::vector<double> level_thresholds(std::span<const double> errors) {
    std::vector<double> out;
    for (const double error : errors) {
        const double at = level_error_pixels / std::max(error, least_level_error);
        out.push_back(out.empty() ? at : std::min(at, out.back()));
    }
    return out;
}

std::vector<std::size_t> levels_drawn(std::span<const double> thresholds) {
    std::vector<std::size_t> out;
    for (std::size_t k = 0; k < thresholds.size(); ++k)
        if (k + 1 == thresholds.size() || thresholds[k] > thresholds[k + 1]) out.push_back(k);
    return out;
}

std::uint8_t choose_level(double pixels, std::span<const double> thresholds, std::uint8_t current) {
    const auto coarsest = [&](double size) {
        std::uint8_t level = 0;
        while (level < thresholds.size() && size <= thresholds[level]) ++level;
        return level;
    };
    const auto allowed = coarsest(pixels);
    if (current == no_level || allowed < current) return allowed;
    return std::max(current, coarsest(pixels / (1 - level_hysteresis)));
}

} // namespace engine::renderer
