#include "engine/gameplay/third_person_camera.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace engine::gameplay {
namespace {

using physics::RaycastFilter;
using physics::ScenePhysics;

Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 mul(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double length(Vec3 a) { return std::hypot(a.x, a.y, a.z); }
physics::Vec3 narrow(Vec3 a) { return {float(a.x), float(a.y), float(a.z)}; }
double radians(double degrees) { return degrees * std::numbers::pi / 180; }
// The share of the way to close in one tick at `rate` per second, the same at any tick length.
double ease(double rate, double dt) { return rate > 0 ? 1 - std::exp(-rate * dt) : 1; }

// How far a sphere from `from` gets along `to - from` before it touches something other than `target`'s body, less the
// skin; the whole way when nothing is there.
double clear_distance(const ScenePhysics& physics, EntityId target, Vec3 from, Vec3 to, double radius)
{
	const Vec3 way = sub(to, from);
	const double whole = length(way);
	if (!(whole > 1e-6)) {
		return 0;
	}
	RaycastFilter filter;
	filter.ignore = target;
	const auto hit = physics.cast_sphere(narrow(from), float(radius), narrow(way), filter);
	if (!hit) {
		return whole;
	}
	return std::clamp(double(hit->distance) - ThirdPersonCamera::skin, 0.0, whole);
}

} // namespace

ThirdPersonCamera::ThirdPersonCamera(ThirdPersonSettings settings, double yaw, double pitch) : settings_(settings)
{
	settings_.pitch_min = std::clamp(settings_.pitch_min, -89.0, 89.0);
	settings_.pitch_max = std::clamp(settings_.pitch_max, settings_.pitch_min, 89.0);
	settings_.distance = std::clamp(settings_.distance, 0.0, max_distance);
	settings_.radius = std::max(settings_.radius, 0.01);
	state_.yaw = std::remainder(yaw, 2 * std::numbers::pi);
	state_.pitch = std::clamp(pitch, radians(settings_.pitch_min), radians(settings_.pitch_max));
	state_.arm = settings_.distance;
	state_.free = settings_.distance;
	state_.shoulder = settings_.shoulder;
	state_.height = settings_.height;
}

void ThirdPersonCamera::look(double dx, double dy)
{
	turn(-dx * settings_.sensitivity, -dy * settings_.sensitivity);
}

void ThirdPersonCamera::turn(double yaw, double pitch)
{
	if (yaw == 0 && pitch == 0) {
		return;
	}
	state_.yaw = std::remainder(state_.yaw + yaw, 2 * std::numbers::pi);
	state_.pitch = std::clamp(state_.pitch + pitch, radians(settings_.pitch_min), radians(settings_.pitch_max));
	state_.idle = 0;
}

void ThirdPersonCamera::set_angles(double yaw, double pitch)
{
	state_.yaw = std::remainder(yaw, 2 * std::numbers::pi);
	state_.pitch = std::clamp(pitch, radians(settings_.pitch_min), radians(settings_.pitch_max));
	state_.idle = 0;
}

void ThirdPersonCamera::switch_shoulder() { state_.side = -state_.side; }

void ThirdPersonCamera::set_distance(double distance) { settings_.distance = std::clamp(distance, 0.0, max_distance); }

void ThirdPersonCamera::set_held(bool held, std::optional<double> height)
{
	held_ = held;
	posture_height_ = held ? height : std::nullopt;
}

void ThirdPersonCamera::tick(const ScenePhysics& physics, EntityId target, Vec3 position, double facing, double speed, double dt)
{
	auto& s = state_;
	const auto& c = settings_;
	// The pivot follows the target, smoothly once it has started.
	if (!s.started) {
		s.pivot = position;
		s.shoulder = s.side * c.shoulder;
		s.started = true;
	} else {
		s.pivot = add(s.pivot, mul(sub(position, s.pivot), ease(c.follow_rate, dt)));
		s.shoulder += (s.side * c.shoulder - s.shoulder) * ease(c.follow_rate, dt);
	}
	if (const double height = posture_height_.value_or(c.height); s.height != height) {
		s.height += (height - s.height) * ease(c.follow_rate, dt);
		if (std::abs(height - s.height) < 1e-4) s.height = height;
	}
	// Left alone while the target moves, it drifts round behind it: the target's +Z is where the camera's -Z should point.
	s.idle += dt;
	if (s.idle >= c.recenter_delay && speed > 0.5) {
		const double behind = std::remainder(facing + std::numbers::pi - s.yaw, 2 * std::numbers::pi);
		s.yaw = std::remainder(s.yaw + behind * ease(c.recenter_rate, dt), 2 * std::numbers::pi);
	}
	const double cy = std::cos(s.yaw), sy = std::sin(s.yaw), cp = std::cos(s.pitch), sp = std::sin(s.pitch);
	const Vec3 forward{-sy * cp, sp, -cy * cp};
	const Vec3 right{cy, 0, -sy};
	// The arm starts at the focus, reached from inside the target (its capsule's middle, or its head while it is held) so
	// it never starts in a wall.
	Vec3 inside = position;
	const auto capsule = physics.character_capsule(target);
	if (held_) {
		inside = add(position, {0, capsule ? std::min(s.height, double(std::max(capsule->a.y, capsule->b.y))) : s.height, 0});
	} else if (capsule) {
		inside = add(position, {double(capsule->a.x + capsule->b.x) / 2, double(capsule->a.y + capsule->b.y) / 2, double(capsule->a.z + capsule->b.z) / 2});
	}
	const Vec3 wanted_focus = add(add(s.pivot, {0, s.height, 0}), mul(right, s.shoulder));
	const Vec3 to_focus = sub(wanted_focus, inside);
	const double focus_way = length(to_focus);
	s.focus = focus_way > 1e-6 ? add(inside, mul(to_focus, clear_distance(physics, target, inside, wanted_focus, c.radius) / focus_way)) : inside;
	// The spring arm: in at once to what blocks it, back out at return_rate.
	s.free = clear_distance(physics, target, s.focus, sub(s.focus, mul(forward, c.distance)), c.radius);
	s.blocked = s.free < c.distance;
	if (s.free <= s.arm) {
		s.arm = s.free;
	} else {
		s.arm = std::min(s.arm + (s.free - s.arm) * ease(c.return_rate, dt), s.free);
	}
	s.position = sub(s.focus, mul(forward, s.arm));
	// Yaw about +Y, then pitch about the turned +X, as the first-person view turns.
	const double hy = s.yaw / 2, hp = s.pitch / 2;
	s.rotation = {std::cos(hy) * std::sin(hp), std::sin(hy) * std::cos(hp), -std::sin(hy) * std::sin(hp), std::cos(hy) * std::cos(hp)};
}

} // namespace engine::gameplay
