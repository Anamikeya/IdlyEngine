#pragma once
// The way to a thing: a straight line, else round the corners of what is in it (Milestone 14, slice 2b). For one room, on one
// floor: nothing here knows of doors, stairs or the next room.

#include <engine/physics/scene_physics.h>
#include <engine/scene/Scene.hpp>

#include <optional>
#include <vector>

namespace engine::gameplay {

class WayFinder {
public:
	WayFinder(const Scene& scene, const physics::ScenePhysics& physics, const physics::BoundsSource& bounds) : scene_(scene), physics_(physics), bounds_(bounds) {}

	// `feet` are points on the floor. Whether the character's capsule gets from one to the other in a straight line, over
	// what is lower than a step.
	[[nodiscard]] bool clear(EntityId actor, physics::Vec3 from, physics::Vec3 to) const;
	// The points to walk to, the last being `to`; nothing when no way was found. `object`: what is walked to, whose corners are
	// looked at first.
	[[nodiscard]] std::optional<std::vector<physics::Vec3>> find(EntityId actor, EntityId object, physics::Vec3 from, physics::Vec3 to) const;

private:
	struct Box {
		double x0 = 1e9, z0 = 1e9, x1 = -1e9, z1 = -1e9;
	};
	void widen(Box& box, EntityId entity, bool below) const;

	const Scene& scene_;
	const physics::ScenePhysics& physics_;
	const physics::BoundsSource& bounds_;
};

} // namespace engine::gameplay
