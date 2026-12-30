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

// ---- Held and guided characters (Milestone 14, Game::hold_character and walk_character_to) ----

// One rule for facing, whichever kind the character is: radians about +Y, 0 towards +Z, a quarter turn towards +X. A
// camera's yaw is the other way round: 0 looks down -Z.
[[nodiscard]] double facing_of_view(double view_yaw) noexcept;
[[nodiscard]] double view_of_facing(double facing) noexcept;

// Where a character stands: the point under it, at the height of its capsule's lowest point, and where it faces.
struct CharacterPlace {
	physics::Vec3 feet;
	double facing = 0;
};

// One tick's way of a held body towards a place, in a straight line and through anything: at most `speed` m/s and
// `turn_rate` rad/s, exactly there at the end; infinity is at once.
struct HeldPose {
	physics::Vec3 position;
	double facing = 0;
	bool arrived = false;
};
[[nodiscard]] HeldPose step_held(physics::Vec3 position, double facing, physics::Vec3 to, double to_facing, double speed, double turn_rate, double dt) noexcept;

// How fast to walk with `left` m to go, in m/s: `speed`, less near the end, so that braking at half the acceleration stops
// there and no tick passes it.
[[nodiscard]] double approach_speed(double left, double speed, double acceleration, double dt) noexcept;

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

	// One tick of being held (Milestone 14) in place of tick(): nothing is asked of the physics, it is where it is told.
	// It counts as grounded, and `velocity` is how it moved, so a graph fed by it stands or walks. Its yaw follows
	// `facing` unless it keeps its facing (settings().turn).
	void hold(physics::Vec3 position, physics::Vec3 velocity, double facing);
	// Let go at `position`: at rest, no jump kept, and on the ground if there is any within snap_distance, else in the air.
	void let_go(physics::ScenePhysics& physics, EntityId self, physics::Vec3 position);

	[[nodiscard]] const CharacterState& state() const noexcept { return state_; }
	[[nodiscard]] const CharacterSettings& settings() const noexcept { return settings_; }

private:
	CharacterSettings settings_;
	CharacterState state_;
};

} // namespace engine::gameplay
