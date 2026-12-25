#pragma once
#include <engine/renderer/RenderSnapshot.hpp>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

// How an instance set is cut into the renderables that draw it, and which of its placements a frame has to draw
// (Milestone 12, slice 2b). Plain CPU code: the renderer keeps the results, tests read them without a GPU.
//
// Everything is in the set's own space, that of its placements. What a frame sees is brought there instead, so a set that
// moves keeps its tiles and boxes.
namespace engine::renderer {

// A box by its middle and half its size. Floats, padded so that they never hold less than the exact box.
struct InstanceBox {
    std::array<float, 3> center{}, half{};
};
// The box of a placed mesh. `center` and `half` are the mesh's own.
InstanceBox placed_box(const Transform &placement, const std::array<double, 3> &center, const std::array<double, 3> &half);
InstanceBox box_around(const InstanceBox &a, const InstanceBox &b);

// A placement whose scale turns the mesh inside out: its triangles wind the other way, which is a renderable's setting.
bool mirrored(const Transform &placement);

struct InstanceTile {
    std::uint32_t first = 0, count = 0; // Its places in InstanceTiles::order.
    bool mirrored = false;              // All of its placements, or none.
    InstanceBox box;                    // Around all of them.
};
// The placements of a set in groups that lie together, each drawn by one renderable. A group of 2 * min_tile_instances or
// more is halved at the middle of its longest side, so each half keeps at least min_tile_instances. A large set's keep more,
// a max_set_tiles-th of the set, or a scene of 200,000 placements would have thousands of renderables. Mirrored placements
// are cut apart from the others, so they may add one tile with fewer. No tile comes near the 32,767 instances above which
// Filament silently draws fewer.
inline constexpr std::size_t min_tile_instances = 64, max_set_tiles = 64;
struct InstanceTiles {
    std::vector<std::uint32_t> order; // Every index of the set once, tile after tile.
    std::vector<std::uint32_t> place; // Where in `order` an index is.
    std::vector<InstanceBox> boxes;   // By place, not by index: a tile's boxes lie side by side.
    std::vector<InstanceTile> tiles;
};
InstanceTiles tile_instances(const InstanceList &placements, const std::array<double, 3> &mesh_center, const std::array<double, 3> &mesh_half);

// A convex volume by its planes: a point p is inside when dot(xyz, p) + w >= 0 for each.
struct CullVolume {
    std::vector<std::array<double, 4>> planes;
    bool operator==(const CullVolume &) const = default;
};
// What the camera sees.
CullVolume camera_volume(const RenderCamera &camera);
// Where something must be to cast a shadow of a directional light into the part of the camera's view that has shadows: that
// part, up to `shadow_distance` from the camera, swept towards the light. `margin` metres are added all round, for the soft
// edge a shadow map gives.
CullVolume shadow_volume(const RenderCamera &camera, const Vec3 &light_direction, double shadow_distance, double margin);
// The box a point or spot light reaches.
CullVolume range_volume(const Vec3 &position, double range);
// The same volume in the space whose points `world` places.
CullVolume in_space_of(const CullVolume &volume, const WorldTransform &world);

// Appends to `visible` the places (in InstanceTiles::order) of a tile's boxes that reach into any of the volumes,
// ascending. A box is only left out when it is wholly outside a plane, so a few too many are kept and none too few.
void cull_tile(const InstanceTiles &tiles, const InstanceTile &tile, std::span<const CullVolume> volumes, std::vector<std::uint32_t> &visible);

} // namespace engine::renderer
