#pragma once
// What is seen of a thing, as triangles in the world (Milestone 14, slice 5b). A table is one box to whoever walks round it, and
// has room for the knees to whoever sits at it: how a body fits is measured on what is drawn.
#include <engine/runtime/game_content.h>
#include <engine/scene/Scene.hpp>
#include <array>
#include <cstdint>
#include <vector>

namespace engine::runtime {

class DrawnSolid {
public:
    using Point = std::array<double, 3>;
    // Of the entity and what is under it, but not of children that collide for themselves. Only the triangles within `radius` of
    // `middle` are kept. `shown`: whether an entity is drawn.
    template <typename Shown>
    DrawnSolid(const Scene &scene, const GameContent &content, EntityId id, const Point &middle, double radius, const Shown &shown) : middle_(middle), radius_(radius) {
        std::vector<EntityId> waiting{id};
        for (std::size_t i = 0; i < waiting.size(); ++i) {
            const auto view = scene.view(waiting[i]);
            if (!view || (i > 0 && has_collider(scene, waiting[i]))) continue;
            if (shown(waiting[i])) add(scene, content, waiting[i]);
            if (const auto *children = scene.children_of(waiting[i])) waiting.insert(waiting.end(), children->begin(), children->end());
        }
    }
    // False when nothing of it is drawn, or not in a way that is known here: its colliders are all there is to go by.
    bool known() const { return known_; }
    // How deep a capsule is in it, up to `radius`, which also stands for more; 0 when it does not touch it.
    double depth(const Point &a, const Point &b, double radius) const;
    // How far straight down from a point its first face is, or `most`.
    double below(const Point &from, double most) const;

private:
    struct Piece {
        std::vector<std::array<Point, 3>> faces;
    };
    static bool has_collider(const Scene &, EntityId);
    void add(const Scene &, const GameContent &, EntityId);
    Point middle_;
    double radius_;
    std::vector<Piece> pieces_;
    bool known_ = false;
};

} // namespace engine::runtime
