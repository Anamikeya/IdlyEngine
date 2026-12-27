#pragma once

// A camera that follows a character from behind and over a shoulder (Milestone 10): the `third_person_camera` behavior.
// It orbits a pivot that follows the target smoothly, turned by the look input within pitch limits, and drifts round
// behind the target while it moves and the player is not turning the camera. A spring arm keeps it out of walls: each
// tick it sweeps a sphere from the target out to the shoulder, then back along the arm (ScenePhysics::cast_sphere). When
// something is in the way the arm is pulled in at once, the same tick; when it clears, the arm eases back out. +Y is up;
// the camera looks down its -Z, as every camera does.
//
// Plain logic over ScenePhysics: no clock, no frames, no randomness, so the same ticks and looks give the same poses.
// The game turns it with the mouse between ticks and moves it in its ticks; render interpolation smooths what is drawn.

#include <engine/physics/scene_physics.h>
#include <engine/scene/Scene.hpp>

#include <optional>

namespace engine::gameplay {

// The third_person_camera behavior's values, with their defaults.
struct ThirdPersonSettings {
	double distance = 4;          // m from the pivot to the camera when nothing is in the way.
	double height = 1.6;          // m above the target's origin the camera looks from.
	double shoulder = 0.5;        // m to the side of the target; switch_shoulder() swaps sides.
	double pitch_min = -60;       // Degrees: looking down at most (the camera is then above).
	double pitch_max = 70;        // Degrees: looking up at most.
	double radius = 0.2;          // m: the sphere the arm sweeps, kept clear of everything.
	double follow_rate = 10;      // 1/s: how quickly the pivot catches up with the target, and the shoulder swaps.
	double return_rate = 4;       // 1/s: how quickly a pulled-in arm eases back out.
	double recenter_delay = 1.5;  // s without look input before the camera drifts behind a moving target.
	double recenter_rate = 1.5;   // 1/s: how quickly it drifts.
	double sensitivity = 0.0025;  // Radians per unit of look input (the host's mouse units).
};

struct ThirdPersonState {
	Vec3 position;               // Of the camera, in the world.
	Quaternion rotation;         // Looking along yaw and pitch.
	Vec3 pivot;                  // The followed point: the target's origin, smoothed.
	Vec3 focus;                  // Where the arm starts: above the pivot and out to the shoulder, kept clear.
	double yaw = 0, pitch = 0;   // Radians: yaw about +Y (0 looks down -Z), pitch up from level.
	double arm = 0;              // m from the focus to the camera now.
	double free = 0;             // m the arm could reach this tick before touching something.
	double side = 1;             // +1: over the right shoulder, -1: the left.
	double shoulder = 0;         // m to the side now (eases between sides).
	double height = 0;           // m above the target's origin now (eases to a posture's and back, Milestone 14).
	double idle = 0;             // s since the last look input.
	bool blocked = false;        // Something kept the arm short this tick.
	bool started = false;        // Has had a tick.
};

class ThirdPersonCamera {
public:
	explicit ThirdPersonCamera(ThirdPersonSettings settings = {}, double yaw = 0, double pitch = 0);

	// Look input in the host's units (mouse counts), times the sensitivity: right turns right, down looks down.
	void look(double dx, double dy);
	// Turns by radians, as look() does without the sensitivity.
	void turn(double yaw, double pitch);
	// Looks along these angles in radians (yaw wrapped, pitch within the limits), as a turn there would (Milestone 11).
	void set_angles(double yaw, double pitch);
	void switch_shoulder();
	// The arm's length when nothing is in the way, in m, from 0 to max_distance (Milestone 11: an aim zoom). A shorter
	// arm is pulled in on the next tick; a longer one eases out at return_rate, as after a wall.
	void set_distance(double distance);
	// While the target is held, sitting or lying say (Milestone 14): it looks from this many m above the target's origin
	// in place of `height`, gliding there and back at follow_rate; nothing keeps `height`. Held, the target may be inside a
	// chair or a table, so with or without a height the arm then starts straight above it as high as the camera looks from,
	// at most at the upper end of its capsule's segment, and not at the capsule's middle.
	void set_held(bool held, std::optional<double> height = std::nullopt);

	// One fixed tick following `target`, whose origin is at `position` facing `facing` (radians about +Y; its +Z is
	// forward) and moving at `speed` m/s across the ground. The target's own body is ignored by the arm.
	void tick(const physics::ScenePhysics& physics, EntityId target, Vec3 position, double facing, double speed, double dt);

	[[nodiscard]] const ThirdPersonState& state() const noexcept { return state_; }
	[[nodiscard]] const ThirdPersonSettings& settings() const noexcept { return settings_; }

	// The space kept between the swept sphere and what it touches, in m.
	static constexpr double skin = 0.02;
	// The longest arm, in m: the swept sphere measures in float, and far longer casts would pass through walls.
	static constexpr double max_distance = 1000;

private:
	ThirdPersonSettings settings_;
	ThirdPersonState state_;
	std::optional<double> posture_height_;
	bool held_ = false;
};

} // namespace engine::gameplay
