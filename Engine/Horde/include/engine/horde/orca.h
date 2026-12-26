#pragma once
// Optimal reciprocal collision avoidance (Milestone 12, slice 6): van den Berg, Guy, Lin and Manocha, "Reciprocal n-body
// collision avoidance", 2011. Each neighbour rules out the velocities that would lead to touching it within a time, half
// of the way out being left to the neighbour; of what is left, the velocity nearest the wanted one is taken. Only
// arithmetic and square roots, in the order the neighbours are given, so the same input gives the same velocity.
#include <engine/horde/horde.h>

#include <cstddef>
#include <span>

namespace engine::horde {

inline constexpr std::size_t orca_neighbours = 10; // The most that are looked at.

struct OrcaNeighbour {
	Vec2 offset;      // From the agent to it.
	Vec2 velocity;
	float reach = 0;  // Both radii together.
	float share = 0.5f; // Of the way out, what the agent takes: 1 for a neighbour that stands and will not give way.
};

// The velocity to take. `horizon`: the seconds ahead within which not to touch; `part`: the seconds in which two that
// overlap already come apart. At most orca_neighbours are used, the first ones.
Vec2 orca_velocity(Vec2 velocity, Vec2 wanted, float most_speed, std::span<const OrcaNeighbour> neighbours, float horizon, float part);

} // namespace engine::horde
