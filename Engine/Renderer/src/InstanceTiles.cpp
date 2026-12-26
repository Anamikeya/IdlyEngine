#include <engine/renderer/InstanceTiles.hpp>
#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <numeric>

namespace engine::renderer {
namespace {
// Numbers a float holds, with room for the sums made of them.
constexpr double largest = 1e30;
InstanceBox padded(const glm::dvec3 &center, const glm::dvec3 &half) {
    InstanceBox box;
    for (int a = 0; a < 3; ++a) {
        const double c = std::clamp(center[a], -largest, largest), h = std::clamp(half[a], 0.0, largest);
        box.center[std::size_t(a)] = float(c);
        // What rounding the middle and the half to floats can lose, and what making the box lost before.
        box.half[std::size_t(a)] = float(h + (std::abs(c) + h) * 2.4e-7);
    }
    return box;
}
enum class Side { Outside, Across, Inside };
Side side(const InstanceBox &box, const CullVolume &volume) {
    bool inside = true;
    for (const auto &p : volume.planes) {
        const double middle = p[0] * double(box.center[0]) + p[1] * double(box.center[1]) + p[2] * double(box.center[2]) + p[3];
        const double reach = std::abs(p[0]) * double(box.half[0]) + std::abs(p[1]) * double(box.half[1]) + std::abs(p[2]) * double(box.half[2]);
        if (middle + reach < 0) return Side::Outside;
        inside = inside && middle - reach >= 0;
    }
    return inside ? Side::Inside : Side::Across;
}
std::array<double, 4> plane(const glm::dvec4 &p) { return {p.x, p.y, p.z, p.w}; }
// The frustum of projection * view as planes facing inwards, of unit length: left, right, bottom, top, near, far.
std::array<glm::dvec4, 6> frustum(const RenderCamera &camera) {
    const auto clip = glm::make_mat4(camera.projection.matrix.data()) * glm::make_mat4(camera.view.matrix.data());
    const auto row = [&](int r) { return glm::dvec4(clip[0][r], clip[1][r], clip[2][r], clip[3][r]); };
    std::array<glm::dvec4, 6> planes{row(3) + row(0), row(3) - row(0), row(3) + row(1), row(3) - row(1), row(3) + row(2), row(3) - row(2)};
    for (auto &p : planes)
        if (const double length = glm::length(glm::dvec3(p)); length > 0) p /= length;
    return planes;
}
} // namespace

bool mirrored(const Transform &t) { return (t.scale.x < 0) != ((t.scale.y < 0) != (t.scale.z < 0)); }

InstanceBox placed_box(const Transform &t, const std::array<double, 3> &center, const std::array<double, 3> &half) {
    const auto turn = glm::mat3_cast(glm::dquat(t.rotation.w, t.rotation.x, t.rotation.y, t.rotation.z));
    const glm::dvec3 scale(t.scale.x, t.scale.y, t.scale.z);
    const auto middle = turn * (scale * glm::dvec3(center[0], center[1], center[2])) + glm::dvec3(t.position.x, t.position.y, t.position.z);
    const glm::dvec3 reach = glm::abs(scale) * glm::dvec3(half[0], half[1], half[2]);
    return padded(middle, glm::abs(turn[0]) * reach.x + glm::abs(turn[1]) * reach.y + glm::abs(turn[2]) * reach.z);
}

InstanceBox box_around(const InstanceBox &a, const InstanceBox &b) {
    glm::dvec3 low, high;
    for (int i = 0; i < 3; ++i) {
        const auto k = std::size_t(i);
        low[i] = std::min(double(a.center[k]) - double(a.half[k]), double(b.center[k]) - double(b.half[k]));
        high[i] = std::max(double(a.center[k]) + double(a.half[k]), double(b.center[k]) + double(b.half[k]));
    }
    return padded((low + high) * 0.5, (high - low) * 0.5);
}

InstanceTiles tile_instances(const InstanceList &placements, const std::array<double, 3> &mesh_center, const std::array<double, 3> &mesh_half) {
    InstanceTiles out;
    const std::size_t count = placements.size();
    std::vector<InstanceBox> boxes(count);
    out.order.resize(count);
    std::iota(out.order.begin(), out.order.end(), 0u);
    std::vector<char> turned(count);
    placements.for_each([&](std::size_t i, const Transform &t) {
        boxes[i] = placed_box(t, mesh_center, mesh_half);
        turned[i] = mirrored(t) ? 1 : 0;
    });
    const auto middle = std::stable_partition(out.order.begin(), out.order.end(), [&](std::uint32_t i) { return !turned[i]; });
    const auto split_at = std::uint32_t(middle - out.order.begin());
    // Halving stops below twice this, so each half keeps at least this many.
    const std::size_t least = std::max(min_tile_instances, (count + max_set_tiles - 1) / max_set_tiles);
    std::vector<InstanceTile> open;
    if (split_at < count) open.push_back({split_at, std::uint32_t(count) - split_at, true, {}});
    if (split_at) open.push_back({0, split_at, false, {}});
    while (!open.empty()) {
        auto tile = open.back();
        open.pop_back();
        const auto begin = out.order.begin() + std::ptrdiff_t(tile.first), end = begin + std::ptrdiff_t(tile.count);
        if (tile.count >= 2 * least) {
            std::array<float, 3> low = boxes[*begin].center, high = low;
            for (auto i = begin; i != end; ++i)
                for (std::size_t a = 0; a < 3; ++a) {
                    low[a] = std::min(low[a], boxes[*i].center[a]);
                    high[a] = std::max(high[a], boxes[*i].center[a]);
                }
            std::size_t axis = 0;
            for (std::size_t a = 1; a < 3; ++a)
                if (high[a] - low[a] > high[axis] - low[axis]) axis = a;
            const auto half = tile.count / 2;
            std::nth_element(begin, begin + std::ptrdiff_t(half), end, [&](std::uint32_t a, std::uint32_t b) {
                const float x = boxes[a].center[axis], y = boxes[b].center[axis];
                return x != y ? x < y : a < b; // By index where they are level, so the same set is always cut the same way.
            });
            open.push_back({tile.first + half, tile.count - half, tile.mirrored, {}});
            open.push_back({tile.first, half, tile.mirrored, {}});
            continue;
        }
        std::sort(begin, end);
        glm::dvec3 low(largest * 2), high(-largest * 2);
        for (auto i = begin; i != end; ++i)
            for (int a = 0; a < 3; ++a) {
                const double c = boxes[*i].center[std::size_t(a)], h = boxes[*i].half[std::size_t(a)];
                low[a] = std::min(low[a], c - h);
                high[a] = std::max(high[a], c + h);
            }
        tile.box = padded((low + high) * 0.5, (high - low) * 0.5);
        out.tiles.push_back(tile);
    }
    out.place.resize(count);
    out.boxes.resize(count);
    for (std::size_t at = 0; at < count; ++at) {
        out.place[out.order[at]] = std::uint32_t(at);
        out.boxes[at] = boxes[out.order[at]];
    }
    return out;
}

CullVolume camera_volume(const RenderCamera &camera) {
    CullVolume volume;
    for (const auto &p : frustum(camera)) volume.planes.push_back(plane(p));
    return volume;
}

CullVolume shadow_volume(const RenderCamera &camera, const Vec3 &light_direction, double shadow_distance, double margin) {
    auto planes = frustum(camera);
    const auto &m = camera.world.matrix;
    const glm::dvec3 eye(m[12], m[13], m[14]), forward(-m[8], -m[9], -m[10]);
    // The view with its far end no further than shadows are drawn.
    if (shadow_distance < camera.lens.far_plane) planes[5] = glm::dvec4(-forward, glm::dot(forward, eye) + shadow_distance);
    const glm::dvec3 light = glm::normalize(glm::dvec3(light_direction.x, light_direction.y, light_direction.z));
    CullVolume volume;
    // A plane the light shines out through still bounds what is upstream of it; one it shines in through does not.
    std::array<bool, 6> kept{};
    for (std::size_t i = 0; i < planes.size(); ++i) {
        kept[i] = glm::dot(glm::dvec3(planes[i]), light) <= 0;
        if (kept[i]) volume.planes.push_back(plane(planes[i] + glm::dvec4(0, 0, 0, margin)));
    }
    // Where a kept plane meets one that was dropped, the edge between them, drawn out along the light, bounds it.
    glm::dvec3 middle(0);
    std::array<std::array<std::array<glm::dvec3, 2>, 2>, 2> corner; // [right][top][far]
    bool whole = true;
    for (std::size_t x = 0; x < 2; ++x)
        for (std::size_t y = 0; y < 2; ++y)
            for (std::size_t z = 0; z < 2; ++z) {
                const glm::dvec3 a(planes[x]), b(planes[2 + y]), c(planes[4 + z]);
                const double det = glm::dot(a, glm::cross(b, c));
                whole = whole && std::abs(det) > 1e-9;
                corner[x][y][z] = whole ? -(planes[x].w * glm::cross(b, c) + planes[2 + y].w * glm::cross(c, a) + planes[4 + z].w * glm::cross(a, b)) / det : glm::dvec3(0);
                middle += corner[x][y][z] / 8.0;
            }
    if (!whole) return volume;
    const auto edge = [&](std::size_t one, std::size_t other, const glm::dvec3 &from, const glm::dvec3 &to) {
        if (kept[one] == kept[other]) return;
        const auto normal = glm::cross(to - from, light);
        const double length = glm::length(normal);
        if (!(length > 1e-9 * glm::length(to - from))) return; // Along the light: nothing to bound.
        glm::dvec4 p(normal / length, -glm::dot(normal, from) / length);
        if (glm::dot(glm::dvec3(p), middle) + p.w < 0) p = -p;
        p.w += margin;
        volume.planes.push_back(plane(p));
    };
    for (std::size_t i = 0; i < 2; ++i)
        for (std::size_t j = 0; j < 2; ++j) {
            edge(i, 2 + j, corner[i][j][0], corner[i][j][1]);
            edge(i, 4 + j, corner[i][0][j], corner[i][1][j]);
            edge(2 + i, 4 + j, corner[0][i][j], corner[1][i][j]);
        }
    return volume;
}

CullVolume range_volume(const Vec3 &p, double range) {
    return {{{1, 0, 0, range - p.x}, {-1, 0, 0, range + p.x}, {0, 1, 0, range - p.y}, {0, -1, 0, range + p.y}, {0, 0, 1, range - p.z}, {0, 0, -1, range + p.z}}};
}

CullVolume in_space_of(const CullVolume &volume, const WorldTransform &world) {
    const auto to_world = glm::transpose(glm::make_mat4(world.matrix.data()));
    CullVolume out;
    out.planes.reserve(volume.planes.size());
    for (const auto &p : volume.planes) out.planes.push_back(plane(to_world * glm::dvec4(p[0], p[1], p[2], p[3])));
    return out;
}

void cull_tile(const InstanceTiles &tiles, const InstanceTile &tile, std::span<const CullVolume> volumes, std::vector<std::uint32_t> &visible) {
    std::vector<const CullVolume *> across;
    for (const auto &volume : volumes) {
        const auto found = side(tile.box, volume);
        if (found == Side::Inside) {
            for (std::uint32_t i = 0; i < tile.count; ++i) visible.push_back(tile.first + i);
            return;
        }
        if (found == Side::Across) across.push_back(&volume);
    }
    if (across.empty()) return;
    for (std::uint32_t at = tile.first; at < tile.first + tile.count; ++at)
        if (std::ranges::any_of(across, [&](const CullVolume *volume) { return side(tiles.boxes[at], *volume) != Side::Outside; })) visible.push_back(at);
}
} // namespace engine::renderer
