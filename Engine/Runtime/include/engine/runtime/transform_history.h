#pragma once
// Where things are drawn between two fixed ticks (Milestone 10): render interpolation. A run moves its entities once a
// tick, 60 times a second, and a screen draws at its own rate; drawing each entity between where the last tick found it
// and where it left it, at how far the clock is into the next tick, makes motion smooth at any frame rate.
//
// The history only watches: the simulation never reads it, so ticks, replays and the headless runner's JSON are what
// they were. It keeps the local transforms, at the start and end of the last tick, of what the tick's commits moved
// (Milestone 12: a TransformWatch gathers them, so a tick costs what moved and not what the scene holds), and draws an
// entity that moved in that tick at the blend of the two (positions and scales lerped, rotations slerped), composed up
// its parents; so a camera the host turns between ticks, under a body that is interpolated, keeps both. An entity that
// jumped more than `teleport_distance` in one tick (a respawn, a script putting it somewhere), one that is new, and
// every entity of a run just started or loaded are drawn where they are, never smeared across the jump.
#include <engine/scene/Scene.hpp>
#include <cstdint>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>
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
    // transform when it did not move, or when a host has moved it since. One that a host has only turned since (a look, of a
    // camera the tick turned too) is drawn at the blend with that turn on top. Empty for no such entity.
    std::optional<Transform> drawn_local(const Scene &, EntityId, double alpha) const;
    // Its world transform as drawn: its own and its ancestors' drawn locals composed. Empty when neither it nor an
    // ancestor moved in the last tick, so callers use its scene transform unchanged, to the bit. The first call for a
    // frame (an alpha, a scene state) works out every entity that moved and everything under them at once, down from
    // the topmost that moved, and later calls look them up: a frame costs what moved and is under it, however deep.
    std::optional<WorldTransform> drawn_world(const Scene &, EntityId, double alpha) const;

    // a and b blended at t: positions and scales lerped, rotations slerped the short way.
    static Transform blend(const Transform &a, const Transform &b, double t);

private:
    std::shared_ptr<TransformWatch> touched_; // What the tick under way changed, and from what.
    std::map<EntityId, std::pair<Transform, Transform>> moved_; // Before and after the last tick.
    std::uint64_t epoch_ = 0;                                   // Changes with moved_.
    // drawn_world's answers for one frame: every moved entity and everything under it, keyed by what they depend on.
    struct Drawn {
        WorldTransform world;
        bool finite = true;
    };
    struct Frame {
        bool known = false;
        std::uint64_t scene = 0, epoch = 0; // The scene's revision() and epoch_ they were made at.
        double alpha = 0;
        std::unordered_map<EntityId, Drawn> worlds;
    };
    mutable Frame frame_;
    void draw_frame(const Scene &, double alpha) const;
};

} // namespace engine::runtime
