#pragma once
// Where things are drawn between two fixed ticks (Milestone 10): render interpolation. A run moves its entities once a
// tick, 60 times a second, and a screen draws at its own rate; drawing each entity between where the last tick found it
// and where it left it, at how far the clock is into the next tick, makes motion smooth at any frame rate.
//
// The history only watches: the simulation never reads it, so ticks, replays and the headless runner's JSON are what
// they were. It keeps each entity's local transform at the start and end of the last tick, and draws an entity that
// moved in that tick at the blend of the two (positions and scales lerped, rotations slerped), composed up its parents;
// so a camera the host turns between ticks, under a body that is interpolated, keeps both. An entity that jumped more
// than `teleport_distance` in one tick (a respawn, a script putting it somewhere), one that is new, and every entity of
// a run just started or loaded are drawn where they are, never smeared across the jump.
#include <engine/scene/Scene.hpp>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace engine::runtime {

class TransformHistory {
public:
    // A move longer than this in one tick, in metres of local position, is a teleport: drawn at once.
    static constexpr double teleport_distance = 2.0;

    // Around each fixed tick: before it changes anything, and after everything in it has.
    void begin_tick(const Scene &);
    void end_tick(const Scene &);
    // Forgets the last tick: everything is drawn where it is until the next one ends.
    void clear();
    // Draws the entity where it is until the next tick ends.
    void snap(EntityId);

    // Whether the entity moved (not teleported) in the last tick.
    bool moving(EntityId id) const { return moved_.contains(id); }
    // The entity's local transform as drawn at `alpha` (0: where the last tick found it, 1: where it left it); its scene
    // transform when it did not move. Empty for no such entity.
    std::optional<Transform> drawn_local(const Scene &, EntityId, double alpha) const;
    // Its world transform as drawn: its own and its ancestors' drawn locals composed. Empty when neither it nor an
    // ancestor moved in the last tick, so callers use its scene transform unchanged, to the bit.
    std::optional<WorldTransform> drawn_world(const Scene &, EntityId, double alpha) const;

    // a and b blended at t: positions and scales lerped, rotations slerped the short way.
    static Transform blend(const Transform &a, const Transform &b, double t);

private:
    std::uint64_t revision_ = 0;
    bool known_ = false;                          // ids_ is the scene's at revision_.
    std::vector<EntityId> ids_;                   // Every entity, ascending.
    std::vector<std::optional<Transform>> before_; // Their locals when the tick began; empty for one that was not there.
    std::map<EntityId, std::pair<Transform, Transform>> moved_; // Before and after the last tick.
    void refresh(const Scene &);
};

} // namespace engine::runtime
