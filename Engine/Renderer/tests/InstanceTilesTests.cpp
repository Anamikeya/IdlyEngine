// How an instance set is cut into tiles and which placements a frame draws (Milestone 12, slice 2b), without a GPU.
// Run by RenderSnapshotTests.cpp's main.
#include <engine/renderer/InstanceTiles.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::renderer;
namespace {
void check(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}
constexpr std::array<double, 3> middle{0, 0.25, 0}, half{0.5, 0.75, 0.5};
struct Random {
    std::mt19937 engine;
    explicit Random(unsigned seed) : engine(seed) {}
    double operator()(double low, double high) { return low + (high - low) * double(engine()) / 4294967295.0; }
};
// Two numbers are never drawn in one call's arguments, nor on both sides of a matrix product: the compiler chooses which comes
// first there. They go into variables, in the order MSVC took when this was written.
// A placement on a district's ground; `mirror`: some are mirrored.
Transform placement(Random &random, double size, bool mirror = false) {
    Transform t;
    t.position = {random(-size, size), random(0, 5), random(-size, size)};
    const double qz = random(-1, 1), qy = random(-1, 1), qx = random(-1, 1), qw = random(-1, 1);
    const auto q = glm::normalize(glm::dquat(qw, qx, qy, qz));
    t.rotation = {q.x, q.y, q.z, q.w};
    t.scale = {random(0.3, 9), random(0.3, 20), random(0.3, 9)};
    if (mirror && random(0, 1) < 0.3) t.scale.x = -t.scale.x;
    return t;
}
InstanceList list(std::size_t count, double size, unsigned seed, bool mirror = false) {
    Random random(seed);
    std::vector<Transform> all(count);
    for (auto &t : all) t = placement(random, size, mirror);
    return InstanceList(all);
}
WorldTransform to_world(const glm::dmat4 &m) {
    WorldTransform out;
    std::copy_n(glm::value_ptr(m), 16, out.matrix.begin());
    return out;
}
RenderCamera camera(Random &random, bool orthographic) {
    RenderCamera c;
    c.lens.far_plane = 200;
    const double pitch = random(-1.4, 1.4), yaw = random(-3.1, 3.1);
    const auto turn = glm::rotate(glm::dmat4(1), yaw, glm::dvec3(0, 1, 0)) * glm::rotate(glm::dmat4(1), pitch, glm::dvec3(1, 0, 0));
    const double z = random(-100, 100), y = random(1, 30), x = random(-100, 100);
    const auto world = glm::translate(glm::dmat4(1), glm::dvec3(x, y, z)) * turn;
    c.world = to_world(world);
    c.view = to_world(glm::inverse(world));
    c.projection = to_world(orthographic ? glm::orthoRH_NO(-16.0, 16.0, -9.0, 9.0, 0.1, 200.0) : glm::perspectiveRH_NO(1.0, 16.0 / 9, 0.1, 200.0));
    return c;
}
bool in_view(const RenderCamera &c, const glm::dvec3 &p, double furthest) {
    const auto view = glm::make_mat4(c.view.matrix.data()) * glm::dvec4(p, 1);
    if (-view.z > furthest) return false;
    const auto clip = glm::make_mat4(c.projection.matrix.data()) * view;
    return std::abs(clip.x) <= clip.w && std::abs(clip.y) <= clip.w && std::abs(clip.z) <= clip.w;
}
std::array<glm::dvec3, 8> corners(const Transform &t) {
    const glm::dquat q(t.rotation.w, t.rotation.x, t.rotation.y, t.rotation.z);
    std::array<glm::dvec3, 8> out;
    for (int i = 0; i < 8; ++i) {
        const glm::dvec3 local(middle[0] + (i & 1 ? half[0] : -half[0]), middle[1] + (i & 2 ? half[1] : -half[1]), middle[2] + (i & 4 ? half[2] : -half[2]));
        out[std::size_t(i)] = q * (glm::dvec3(t.scale.x, t.scale.y, t.scale.z) * local) + glm::dvec3(t.position.x, t.position.y, t.position.z);
    }
    return out;
}
bool holds(const InstanceBox &box, const glm::dvec3 &p) {
    for (int a = 0; a < 3; ++a)
        if (std::abs(p[a] - double(box.center[std::size_t(a)])) > double(box.half[std::size_t(a)])) return false;
    return true;
}
} // namespace

void tiles_of_a_set() {
    for (const std::size_t count : {0, 1, 63, 127, 128, 129, 1000, 20000, 65536})
        for (const bool mirror : {false, true}) {
            const auto placements = list(count, 150, unsigned(count) + 7, mirror);
            const auto tiles = tile_instances(placements, middle, half);
            check(tiles.order.size() == count && tiles.boxes.size() == count && tiles.place.size() == count, "every placement has a place");
            std::vector<int> seen(count);
            std::size_t next = 0, least = count, turned = 0;
            for (const auto &tile : tiles.tiles) {
                check(tile.first == next && tile.count > 0, "tiles follow each other");
                next += tile.count;
                least = std::min<std::size_t>(least, tile.count);
                turned += tile.mirrored;
                check(tile.count <= 32767, "no more than Filament draws");
                for (std::uint32_t at = tile.first; at < next; ++at) {
                    const auto index = tiles.order[at];
                    ++seen[index];
                    check(tiles.place[index] == at, "a placement knows its place");
                    check(mirrored(placements[index]) == tile.mirrored, "mirrored placements are apart");
                    for (const auto &corner : corners(placements[index])) check(holds(tiles.boxes[at], corner) && holds(tile.box, corner), "boxes hold the mesh");
                }
            }
            check(next == count && std::ranges::all_of(seen, [](int n) { return n == 1; }), "each placement once");
            check(tiles.tiles.size() <= max_set_tiles + 1, "a bounded number of tiles");
            if (!mirror) {
                check(turned == 0, "none is mirrored");
                if (count) check(tiles.tiles.size() == 1 || least >= min_tile_instances, "a tile keeps 64");
                if (count && count < 128) check(tiles.tiles.size() == 1, "a set under 128 is one tile");
                if (count >= 128) check(tiles.tiles.size() > 1, "a set of 128 is cut");
            }
            const auto again = tile_instances(placements, middle, half);
            check(again.order == tiles.order, "cut the same way each time");
        }
    // Tiles lie apart: those of a large set cover far less than the set each.
    const auto tiles = tile_instances(list(20000, 150, 3), middle, half);
    double area = 0;
    for (const auto &tile : tiles.tiles) area += 4.0 * double(tile.box.half[0]) * double(tile.box.half[2]);
    check(area < 4 * 300.0 * 300.0, "tiles are pieces of the ground");
    // Placed all in one spot, they still come to an end.
    const std::vector<Transform> same(5000);
    check(tile_instances(InstanceList(same), middle, half).tiles.size() <= max_set_tiles + 1, "placements in one spot");
}

void culling_keeps_what_is_seen() {
    Random random(11);
    const auto placements = list(3000, 150, 5);
    const auto tiles = tile_instances(placements, middle, half);
    std::size_t kept = 0, needed = 0, casting = 0, casters = 0;
    for (int round = 0; round < 60; ++round) {
        const auto eye = camera(random, round % 5 == 4);
        // The set itself stands somewhere, turned and stretched.
        const double scale_z = -random(0.5, 2), scale_x = random(0.5, 2);
        const double axis_z = random(-1, 1), axis_x = random(-1, 1), angle = random(-3, 3);
        const double z = random(-20, 20), y = random(-3, 3), x = random(-20, 20);
        const auto world = glm::translate(glm::dmat4(1), glm::dvec3(x, y, z)) *
                           glm::rotate(glm::dmat4(1), angle, glm::normalize(glm::dvec3(axis_x, 1, axis_z))) * glm::scale(glm::dmat4(1), glm::dvec3(scale_x, 1, scale_z));
        const Vec3 light{random(-1, 1), random(-1, -0.1), random(-1, 1)};
        const double shadows = random(20, 90);
        const auto pick = [&](const CullVolume &volume) {
            const auto here = in_space_of(volume, to_world(world));
            std::vector<std::uint32_t> places;
            for (const auto &tile : tiles.tiles) cull_tile(tiles, tile, {&here, 1}, places);
            std::vector<char> chosen(placements.size());
            for (const auto place : places) {
                check(!chosen[tiles.order[place]], "a placement is listed once");
                chosen[tiles.order[place]] = 1;
            }
            return chosen;
        };
        const auto seen = pick(camera_volume(eye)), shading = pick(shadow_volume(eye, light, shadows, 0));
        kept += std::size_t(std::ranges::count(seen, 1));
        casting += std::size_t(std::ranges::count(shading, 1));
        const auto down = glm::normalize(glm::dvec3(light.x, light.y, light.z));
        placements.for_each([&](std::size_t i, const Transform &t) {
            // Points through the box: one in view means it is seen, one whose shadow falls into view that it casts.
            const auto c = corners(t);
            bool visible = false, shade = false;
            for (int k = 0; k < 27; ++k) {
                const glm::dvec3 f(k % 3 * 0.5, k / 3 % 3 * 0.5, k / 9 * 0.5);
                const auto p = glm::dvec3(world * glm::dvec4(glm::mix(glm::mix(glm::mix(c[0], c[1], f.x), glm::mix(c[2], c[3], f.x), f.y), glm::mix(glm::mix(c[4], c[5], f.x), glm::mix(c[6], c[7], f.x), f.y), f.z), 1));
                visible = visible || in_view(eye, p, 200);
                for (double along = 0; along < 300 && !shade; along += 3) shade = in_view(eye, p + down * along, shadows);
            }
            needed += visible;
            casters += shade;
            if (visible && !seen[i]) throw std::runtime_error("a placement in view was left out");
            if (shade && !shading[i]) throw std::runtime_error("a placement whose shadow is in view was left out");
        });
    }
    // Not by keeping everything: a few more than needed, as boxes are looser than points.
    if (kept > needed * 2 || casting > casters * 2)
        throw std::runtime_error("too much is kept: " + std::to_string(kept) + " for " + std::to_string(needed) + " seen, " + std::to_string(casting) + " for " + std::to_string(casters) + " casting");
}

void changes_of_a_list() {
    auto now = list(1000, 50, 1);
    const auto before = now;
    std::vector<std::uint32_t> changed;
    check(now.changes_since(before, changed) && changed.empty(), "the same list");
    Transform moved;
    moved.position = {1, 2, 3};
    now.set(std::vector<std::uint32_t>{3, 700}, std::vector<Transform>{moved, moved});
    check(now.changes_since(before, changed) && changed == std::vector<std::uint32_t>{3, 700}, "two changed");
    changed.clear();
    now.append(std::vector<Transform>{moved});
    check(!now.changes_since(before, changed) && changed.empty(), "one more");
    now = before;
    now.remove(std::vector<std::uint32_t>{5});
    check(!now.changes_since(before, changed) && changed.empty(), "one less");
    check(!now.changes_since({}, changed) && InstanceList().changes_since({}, changed), "empty lists");
}

// Desktop shaders hold every parameter in full, so no picture taken here would show it: on a phone a parameter of no stated
// precision may have 16 bits, too few for `base`, which counts through the placements of every set in the scene.
void set_materials_are_precise() {
    for (const std::string name : {"pbr_instanced.mat", "selection_mask_instanced.mat"}) {
        std::ifstream in(std::string(ENGINE_RENDERER_MATERIALS_DIR) + "/" + name);
        std::string line;
        int found = 0;
        while (std::getline(in, line))
            for (const std::string parameter : {"name: base,", "name: base}", "name: slots", "name: placements"})
                if (line.find(parameter) != std::string::npos) {
                    ++found;
                    if (line.find("precision: high") == std::string::npos) throw std::runtime_error(name + ": not high precision:" + line);
                }
        if (found != 3) throw std::runtime_error(name + ": base, slots and placements were not all found");
    }
}
