#pragma once

// A character moved by queries, not by the solver (Milestone 10): a kinematic capsule that walks, climbs steps, keeps to
// the ground going down, slides off slopes too steep to stand on, jumps and pushes what it walks into. Each fixed tick it
// sweeps its capsule with Box3D's mover queries (ScenePhysics::collide_mover, solve_planes, cast_mover, clip_vector), as
// Box3D's own mover sample does, and says where its body goes; the host writes that into the scene, and the next physics
// sync moves the kinematic body there, so rays and crates meet it. +Y is up.
//
// Plain logic over ScenePhysics: no clock, no frames, no randomness, so the same ticks give the same positions.

#include <engine/physics/scene_physics.h>
#include <engine/scene/Scene.hpp>

namespace engine::gameplay {

// The character_mover behavior's values, with their defaults.
struct CharacterSettings {
	double speed = 4.5;         // m/s wanted from input.
	double sprint_speed = 7;    // m/s wanted from input with Sprint held.
	double acceleration = 30;   // m/s^2 towards the wanted velocity on the ground.
	double air_control = 0.3;   // Share of acceleration in the air.
	double jump_height = 1.2;   // m the jump rises.
	double gravity_scale = 1;   // Of the world's gravity.
	double terminal_speed = 50; // m/s it falls at most.
	double step_height = 0.35;  // m: higher steps stop it.
	double max_slope = 45;      // Degrees: steeper ground is slid down and cannot be walked up.
	double snap_distance = 0.3; // m it keeps to the ground going down slopes and steps.
	double coyote_time = 0.1;   // s after walking off an edge a jump still works.
	double jump_buffer = 0.1;   // s a jump pressed before landing is kept.
	double turn_rate = 12;      // rad/s it turns towards where it goes.
	double push_force = 400;    // N it pushes dynamic bodies with, at most.
	bool turn = true;           // False: its yaw stays as it began (Milestone 11), for a first-person player whose camera turns.
};

struct CharacterState {
	physics::Vec3 position;          // Of its body's origin, in the world.
	physics::Vec3 velocity;          // m/s.
	physics::Vec3 ground_normal{0, 1, 0};
	double yaw = 0;                  // Radians about +Y; its model's +Z faces that way.
	double coyote = 0, buffer = 0;   // Seconds left.
	bool grounded = false;           // Standing on something walkable at the end of the tick.
	double air_time = 0;             // Seconds since it was last grounded at the end of a tick; 0 while grounded (Milestone 11).
	EntityId ground = 0;             // What it stands on; 0 for none, or for something of no entity.
	bool jumped = false, stepped = false; // In the last tick.
};

class CharacterMover {
public:
	explicit CharacterMover(CharacterSettings settings = {}, double yaw = 0);

	// One fixed tick of `self`, an entity whose body has a capsule collider. `position` is where its body is now (the
	// scene's, so a teleport is followed), `wish` the horizontal velocity wanted in m/s, and `jump` a press this tick.
	// Pushes dynamic bodies it runs into through `physics`; the new pose is state().position and yaw.
	void tick(physics::ScenePhysics& physics, EntityId self, physics::Vec3 position, physics::Vec3 wish, bool jump, double dt);

	// Puts it at `position` at rest (Milestone 11): no velocity, no coyote time, no buffered jump, nothing under it until
	// the next tick finds the ground. A respawn uses it, so a fall's speed is not carried to the start. The host moves
	// the body there itself (the next tick starts from the position it is given).
	void teleport(physics::Vec3 position);

	[[nodiscard]] const CharacterState& state() const noexcept { return state_; }
	[[nodiscard]] const CharacterSettings& settings() const noexcept { return settings_; }

private:
	CharacterSettings settings_;
	CharacterState state_;
};

} // namespace engine::gameplay
