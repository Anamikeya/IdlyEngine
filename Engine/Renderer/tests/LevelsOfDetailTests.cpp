// Which level of detail a size on the screen gets (Milestone 12, slice 3), without a GPU. Run by RenderSnapshotTests.cpp's
// main.
#include <engine/renderer/LevelsOfDetail.hpp>
#include <cmath>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <limits>
#include <stdexcept>
#include <vector>

using namespace engine;
using namespace engine::renderer;
namespace {
void check(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}
bool close(double a, double b, double within = 1e-6) { return std::abs(a - b) <= within * std::max(1.0, std::abs(b)); }
WorldTransform to_world(const glm::dmat4 &m) {
    WorldTransform out;
    std::copy_n(glm::value_ptr(m), 16, out.matrix.begin());
    return out;
}
RenderCamera camera(const glm::dvec3 &eye, double turn, bool orthographic = false) {
    RenderCamera c;
    const auto world = glm::translate(glm::dmat4(1), eye) * glm::rotate(glm::dmat4(1), turn, glm::dvec3(0, 1, 0));
    c.world = to_world(world);
    c.view = to_world(glm::inverse(world));
    if (orthographic) c.lens.orthographic_half_height = 10;
    // 90 degrees high: at 1 m, 2 m fill the viewport's height.
    c.projection = to_world(orthographic ? glm::orthoRH_NO(-10.0, 10.0, -10.0, 10.0, 0.1, 500.0) : glm::perspectiveRH_NO(glm::radians(90.0), 1.0, 0.1, 500.0));
    return c;
}
InstanceBox box(float x, float y, float z, float half = 1) { return {{x, y, z}, {half, half, half}}; }
} // namespace

void level_by_size() {
    const auto of = level_thresholds(std::vector<double>{0.01, 0.04});
    check(of.size() == 2 && close(of[0] * 0.01, level_error_pixels) && close(of[1] * 0.04, level_error_pixels), "a level strays by level_error_pixels at its threshold");
    const std::vector<double> thresholds{250, 50};
    check(choose_level(251, thresholds, no_level) == 0, "above the first threshold: the model");
    check(choose_level(250, thresholds, no_level) == 1, "at the first");
    check(choose_level(51, thresholds, no_level) == 1, "above the second");
    check(choose_level(50, thresholds, no_level) == 2 && choose_level(0, thresholds, no_level) == 2, "at the second and below");
    check(choose_level(std::numeric_limits<double>::infinity(), thresholds, no_level) == 0, "from inside its box");
    check(choose_level(std::numeric_limits<double>::infinity(), thresholds, 2) == 0, "and drawn coarser before");
    check(choose_level(1, {}, no_level) == 0 && choose_level(1, {}, 0) == 0, "a mesh without levels");
    // A level said to stray by nothing still waits for least_level_error; a worse one never comes before a better one.
    const auto odd = level_thresholds(std::vector<double>{0, 0.02, 0.01});
    check(close(odd[0], level_error_pixels / least_level_error) && close(odd[1], level_error_pixels / 0.02) && odd[2] == odd[1], "thresholds descend from a finite one");
    // Of levels that come in at one size only the coarsest is ever chosen, so only it is worth having.
    using Kept = std::vector<std::size_t>;
    check(levels_drawn(of) == Kept({0, 1}) && levels_drawn({}).empty(), "each at its size");
    check(levels_drawn(odd) == Kept({0, 2}), "two that stray as much");
    check(levels_drawn(level_thresholds(std::vector<double>{0.001, 0.004, 0.005})) == Kept({2}), "all under the least error");
}

void level_hysteresis_band() {
    const std::vector<double> thresholds{200, 50};
    // Coarser only a tenth below the threshold, finer as soon as it is passed.
    check(choose_level(199, thresholds, 0) == 0 && choose_level(181, thresholds, 0) == 0, "inside the band it stays");
    check(choose_level(179, thresholds, 0) == 1, "below it, coarser");
    check(choose_level(199, thresholds, 1) == 1 && choose_level(200, thresholds, 1) == 1, "on the way back it stays to the threshold");
    check(choose_level(201, thresholds, 1) == 0, "above it, finer at once");
    check(choose_level(47, thresholds, 1) == 1 && choose_level(44, thresholds, 1) == 2, "the second band");
    check(choose_level(47, thresholds, 0) == 1, "two at once stops at the band of the second");
    check(choose_level(10, thresholds, 0) == 2 && choose_level(1000, thresholds, 2) == 0, "two at once");
    // Shaking by less than the band changes a level once at most; the same size asked again changes nothing.
    std::uint8_t level = 0;
    int changes = 0;
    for (int i = 0; i < 1000; ++i) {
        const auto next = choose_level(200 + 9 * std::sin(i * 1.7), thresholds, level);
        check(choose_level(200 + 9 * std::sin(i * 1.7), thresholds, next) == next, "asked again");
        changes += next != level;
        level = next;
    }
    check(changes <= 1, "no changing back and forth");
    // Never coarser than allowed, from any level at any size.
    for (std::uint8_t from = 0; from < 3; ++from)
        for (double size = 1; size < 400; size += 0.5) {
            const auto got = choose_level(size, thresholds, from);
            check(got == 0 || size <= thresholds[got - 1], "never beyond its threshold");
        }
}

void level_views() {
    const auto view = level_view(camera({0, 0, 0}, 0), 720, 1);
    check(close(view.pixels, 360) && !view.orthographic, "a metre at a metre");
    // 2 m whose nearest point is 9 m off.
    const double size = pixels_on_screen(view, box(0, 0, -10), 2);
    check(close(size, 80), "size by distance");
    check(close(pixels_on_screen(level_view(camera({0, 0, 0}, 0), 1440, 1), box(0, 0, -10), 2), 160), "twice the pixels");
    check(close(pixels_on_screen(level_view(camera({0, 0, 0}, 0), 720, 2), box(0, 0, -10), 2), 40), "a bias of 2");
    for (const double turn : {0.3, 1.5, 3.1}) check(level_view(camera({0, 0, 0}, turn), 720, 1) == view, "turning the camera changes nothing");
    check(std::isinf(pixels_on_screen(view, box(0, 0, 0), 2)) && std::isinf(pixels_on_screen(view, box(1, 0, 0), 2)), "inside, and on its face");
    const auto full = level_view(camera({0, 0, 0}, 0), 720, 0);
    check(choose_level(pixels_on_screen(full, box(0, 0, -400), 2), std::vector<double>{1000}, 1) == 0, "a bias of 0 is full detail");
    // Orthographic: 20 m high, wherever it is.
    const auto flat = level_view(camera({0, 0, 0}, 0, true), 720, 1);
    check(flat.orthographic && close(pixels_on_screen(flat, box(0, 0, -10), 2), 72) && close(pixels_on_screen(flat, box(0, 0, -300), 2), 72), "orthographic");
}

void level_views_in_a_set() {
    // Sizes come out the same in a turned, moved and evenly scaled set; under a stretch never smaller than they are.
    const auto view = level_view(camera({3, 5, 20}, 0.4), 720, 1);
    const auto world = glm::translate(glm::dmat4(1), glm::dvec3(4, -1, 2)) * glm::rotate(glm::dmat4(1), glm::half_pi<double>(), glm::dvec3(0, 1, 0)) *
                       glm::scale(glm::dmat4(1), glm::dvec3(3));
    const auto inside = in_space_of(view, to_world(world));
    const auto at = glm::dvec3(world * glm::dvec4(2, 1, -4, 1));
    const double outside = pixels_on_screen(view, box(float(at.x), float(at.y), float(at.z), 3), 6);
    check(close(pixels_on_screen(inside, box(2, 1, -4), 2), outside, 1e-5), "the same size in the set's space");
    const auto stretched = in_space_of(view, to_world(glm::scale(glm::dmat4(1), glm::dvec3(1, 1, 4))));
    check(close(stretched.pixels, view.pixels * 4), "a stretch counts in full");
    const auto flat = in_space_of(level_view(camera({0, 0, 0}, 0, true), 720, 1), to_world(world));
    check(close(pixels_on_screen(flat, box(0, 0, 0), 2), 6 * 36.0), "orthographic");
    check(std::isinf(in_space_of(view, to_world(glm::scale(glm::dmat4(1), glm::dvec3(1, 0, 1)))).pixels), "flattened");
    check(in_space_of(view, to_world(glm::dmat4(1))) == view, "where nothing is placed");
}
