#pragma once

#include "engine/physics/types.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace engine::physics {

struct WorldConfig {
	Vec3 gravity{0.0f, -9.81f, 0.0f};
	// Simulation tick. Integer nanoseconds to match the engine::core fixed-step scheduler.
	std::chrono::nanoseconds fixed_timestep{16'666'667};
	int sub_steps = 4;
	// 1 keeps the simulation single threaded. >1 lets Box3D start its own worker threads.
	int worker_count = 1;
	// Upper bound on ticks per advance() call; excess time is dropped and reported.
	int max_steps_per_advance = 8;
	bool enable_sleep = true;
	bool enable_continuous = true;
};

struct AdvanceReport {
	int steps = 0;
	std::chrono::nanoseconds dropped{0};
	// Fraction of a tick left in the accumulator, for render interpolation. [0, 1)
	float interpolation_alpha = 0.0f;
};

struct WorldStats {
	int body_count = 0;
	int collider_count = 0;
	int contact_count = 0;
	int joint_count = 0;
	int awake_body_count = 0;
	std::uint64_t step_count = 0;
};

// Owns one Box3D world. Move-only; destroying it destroys every body and collider it owns.
// Not thread safe: call from the thread that owns the simulation tick.
class PhysicsWorld {
public:
	static PhysicsResult<PhysicsWorld> create(const WorldConfig& config = {});

	PhysicsWorld() noexcept;
	~PhysicsWorld();
	PhysicsWorld(PhysicsWorld&& other) noexcept;
	PhysicsWorld& operator=(PhysicsWorld&& other) noexcept;
	PhysicsWorld(const PhysicsWorld&) = delete;
	PhysicsWorld& operator=(const PhysicsWorld&) = delete;

	[[nodiscard]] bool valid() const noexcept;
	[[nodiscard]] const WorldConfig& config() const noexcept;
	// Destroys the world early. Idempotent.
	void reset() noexcept;

	// Exactly one fixed tick. Use this when engine::core's Application drives on_fixed_update.
	PhysicsError step();
	// Accumulates wall time and runs as many fixed ticks as fit, for standalone hosts.
	AdvanceReport advance(std::chrono::nanoseconds elapsed);

	PhysicsResult<BodyHandle> create_body(const BodyDesc& desc);
	// Destroys the body and all of its colliders.
	PhysicsError destroy_body(BodyHandle body);
	[[nodiscard]] bool is_valid(BodyHandle body) const noexcept;

	// Out of the simulation without being destroyed: it neither moves, collides nor blocks rays, and keeps its velocity
	// for when it is enabled again. Enabling an enabled body, or disabling a disabled one, does nothing.
	PhysicsError set_body_enabled(BodyHandle body, bool enabled);
	[[nodiscard]] PhysicsResult<bool> is_enabled(BodyHandle body) const;

	// Joints. Destroying either body destroys its joints too, and their handles stay invalid.
	PhysicsResult<JointHandle> create_joint(const JointDesc& desc);
	PhysicsError destroy_joint(JointHandle joint);
	[[nodiscard]] bool is_valid(JointHandle joint) const noexcept;
	[[nodiscard]] PhysicsResult<JointState> joint_state(JointHandle joint) const;

	PhysicsResult<ColliderHandle> add_collider(BodyHandle body, const ColliderDesc& desc);
	// The hull desc's shape names, placed by `pose` after `scale` (mirroring allowed), for bodies that carry many copies of
	// one hull (Milestone 12): it is made once and each copy is a transform of it, where add_collider makes a hull a scale.
	// Refused as add_collider refuses, and when desc's shape is no hull.
	PhysicsResult<ColliderHandle> add_placed_hull(BodyHandle body, const ColliderDesc& desc, const Pose& pose, Vec3 scale);
	// Hulls made from points so far (each costs a run of quickhull); those found in the cache are not counted.
	[[nodiscard]] std::uint64_t hulls_made() const noexcept;
	// A mesh made for mesh colliders is freed with the last of them. While kept, not: for code that destroys colliders and
	// makes them again at once. Turned off, what is still unused is freed.
	void keep_meshes(bool keep);
	// Meshes made from triangles so far (some 3 ms for 5,000 triangles); those found in use are not counted.
	[[nodiscard]] std::uint64_t meshes_made() const noexcept;
	// Why the last add_collider or add_placed_hull refused its shape when its error code does not say it all (a hull Box3D cannot make, with
	// Box3D's own reason when it gave one); empty after any other result.
	[[nodiscard]] const std::string& last_refusal() const noexcept;
	PhysicsError destroy_collider(ColliderHandle collider);
	[[nodiscard]] bool is_valid(ColliderHandle collider) const noexcept;
	[[nodiscard]] BodyHandle collider_body(ColliderHandle collider) const noexcept;

	[[nodiscard]] PhysicsResult<Pose> body_pose(BodyHandle body) const;
	// Teleport. Wakes the body and breaks existing contacts; prefer move_kinematic for animated bodies.
	PhysicsError set_body_pose(BodyHandle body, const Pose& pose);
	// Sets velocity on a kinematic body so it reaches target by the end of the next tick.
	PhysicsError move_kinematic(BodyHandle body, const Pose& target);
	[[nodiscard]] PhysicsResult<Vec3> linear_velocity(BodyHandle body) const;
	PhysicsError set_linear_velocity(BodyHandle body, Vec3 velocity);
	[[nodiscard]] PhysicsResult<Vec3> angular_velocity(BodyHandle body) const;
	PhysicsError set_angular_velocity(BodyHandle body, Vec3 velocity);
	PhysicsError apply_force(BodyHandle body, Vec3 force);
	PhysicsError apply_linear_impulse(BodyHandle body, Vec3 impulse);
	// N*s at a world point, so an off-center hit also spins the body. Wakes it. Static and kinematic bodies do not
	// respond to impulses: InvalidArgument.
	PhysicsError apply_linear_impulse_at(BodyHandle body, Vec3 impulse, Vec3 world_point);
	// N*m*s about the body's center of mass. Wakes it. Dynamic bodies only, as above.
	PhysicsError apply_angular_impulse(BodyHandle body, Vec3 impulse);
	// Closest collider along origin..origin + translation. Reads the world as of the last step; safe at any time
	// between steps, never during one.
	[[nodiscard]] RayHit cast_ray(Vec3 origin, Vec3 translation, const RayFilter& filter = {}) const;
	// The closest collider a sphere of `radius` meets swept from origin to origin + translation (b3World_CastShape);
	// point = where it touches, fraction = how far along the sphere's center got. A sphere that starts inside something
	// hits it at fraction 0. Sensors and the filter's ignore_body are skipped, as for cast_ray (Milestone 10).
	[[nodiscard]] RayHit cast_sphere(Vec3 origin, float radius, Vec3 translation, const RayFilter& filter = {}) const;
	// Character movers (b3World_CollideMover, b3World_CastMover). Sensors and the filter's ignore_body are skipped; like
	// cast_ray, they read the world as of the last step.
	// The surfaces a capsule at `origin` touches or is inside, up to out.size(); returns how many were written.
	std::size_t collide_mover(Vec3 origin, const MoverCapsule& capsule, const RayFilter& filter, std::span<MoverPlane> out) const;
	// How far along `translation` the capsule can sweep, as a fraction in [0, 1]. Surfaces it already overlaps do not
	// stop it: collide_mover and solve_planes push it out of those.
	[[nodiscard]] float cast_mover(Vec3 origin, const MoverCapsule& capsule, Vec3 translation, const RayFilter& filter = {}) const;
	// Whether anything solid touches a capsule at `origin` or has it inside (b3World_OverlapShape, Milestone 14). Unlike
	// collide_mover, which gives no plane for a box or hull the capsule's segment runs through. A mesh is its surface
	// alone: a capsule wholly within a closed one touches nothing. True too for what cannot be asked, such as an origin
	// that is not finite: no answer is never "free".
	[[nodiscard]] bool overlap_capsule(Vec3 origin, const MoverCapsule& capsule, const RayFilter& filter = {}) const;
	// The same of one body alone, with its colliders as built, as if it stood at `pose`. Nothing is moved.
	[[nodiscard]] bool overlap_capsule_with(BodyHandle body, const Pose& pose, Vec3 origin, const MoverCapsule& capsule, const RayFilter& filter = {}) const;
	// The bodies that are solid where such a capsule is, each once, with its user key. Empty for what cannot be asked.
	[[nodiscard]] std::vector<std::pair<BodyHandle, std::uint64_t>> touched_by(Vec3 origin, const MoverCapsule& capsule, const RayFilter& filter = {}) const;
	// The same two for a box whose middle and turn are `box` (Milestone 14, slice 2c).
	[[nodiscard]] bool overlap_box(const Pose& box, Vec3 half_extents, const RayFilter& filter = {}) const;
	[[nodiscard]] bool overlap_box_with(BodyHandle body, const Pose& pose, const Pose& box, Vec3 half_extents, const RayFilter& filter = {}) const;
	[[nodiscard]] PhysicsResult<float> mass(BodyHandle body) const;
	[[nodiscard]] PhysicsResult<bool> is_awake(BodyHandle body) const;
	[[nodiscard]] PhysicsResult<std::uint64_t> user_key(BodyHandle body) const;
	PhysicsError set_gravity(Vec3 gravity);

	// Results of the most recent step()/advance(). Spans stay valid until the next step/advance/reset.
	// Moved bodies are de-duplicated across an advance(); each entry carries the latest pose.
	[[nodiscard]] std::span<const BodyMoved> moved_bodies() const noexcept;
	[[nodiscard]] std::span<const ContactBegin> contact_begins() const noexcept;
	[[nodiscard]] std::span<const ContactEnd> contact_ends() const noexcept;
	[[nodiscard]] std::span<const ContactHit> contact_hits() const noexcept;
	[[nodiscard]] std::span<const SensorOverlap> sensor_begins() const noexcept;
	[[nodiscard]] std::span<const SensorOverlap> sensor_ends() const noexcept;

	// Not for every frame: Box3D goes through every hull it holds to count its bytes, 1 ms for 20,000 (Milestone 12).
	[[nodiscard]] WorldStats stats() const noexcept;
	// stats().body_count alone, which costs nothing.
	[[nodiscard]] int body_count() const noexcept;

private:
	struct Impl;
	explicit PhysicsWorld(std::unique_ptr<Impl> impl) noexcept;
	std::unique_ptr<Impl> impl_;
};

// True when add_collider would accept the description's shape and material values.
[[nodiscard]] bool is_valid(const ColliderDesc& desc) noexcept;
// True when create_joint would accept the description's frames, limits and torques (the bodies are not checked).
[[nodiscard]] bool is_valid(const JointDesc& desc) noexcept;

// The move nearest `target_delta` that keeps a mover out of the planes collide_mover found at its position (b3SolvePlanes).
// Writes each plane's push.
[[nodiscard]] Vec3 solve_planes(Vec3 target_delta, std::span<MoverPlane> planes) noexcept;
// A velocity with the part going into each plane solve_planes pushed along taken away (b3ClipVector).
[[nodiscard]] Vec3 clip_vector(Vec3 vector, std::span<const MoverPlane> planes) noexcept;

// Number of live Box3D worlds in the process, for leak checks.
int live_world_count() noexcept;
// Bytes currently allocated by Box3D across all worlds, for leak checks.
std::int64_t allocated_bytes() noexcept;

} // namespace engine::physics
