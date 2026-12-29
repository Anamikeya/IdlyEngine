#pragma once

// Engine-facing physics value types. Box3D types never appear in public headers.
// Conventions match engine::core: right-handed, meters, +Y up, quaternion (x, y, z, w).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <variant>
#include <vector>

namespace engine::physics {

struct Vec3 {
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;

	friend bool operator==(const Vec3&, const Vec3&) = default;
};

struct Quat {
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
	float w = 1.0f;

	friend bool operator==(const Quat&, const Quat&) = default;
};

struct Pose {
	Vec3 position;
	Quat rotation;

	friend bool operator==(const Pose&, const Pose&) = default;
};

enum class PhysicsError : std::uint8_t {
	None = 0,
	InvalidConfig,
	WorldLimitReached,
	InvalidWorld,
	InvalidBody,
	InvalidCollider,
	InvalidArgument,
	InvalidJoint,
};

const char* to_string(PhysicsError error) noexcept;

// Value-or-error. Kept local to physics until engine::core publishes a shared Result type.
template <typename T>
class PhysicsResult {
public:
	PhysicsResult(T value) : value_(std::move(value)) {}
	PhysicsResult(PhysicsError error) : value_(), error_(error) {}

	[[nodiscard]] bool ok() const noexcept { return error_ == PhysicsError::None; }
	explicit operator bool() const noexcept { return ok(); }
	[[nodiscard]] PhysicsError error() const noexcept { return error_; }
	[[nodiscard]] T& value() & noexcept { return value_; }
	[[nodiscard]] const T& value() const& noexcept { return value_; }
	// By value: a reference into a temporary result would dangle at the end of the statement.
	[[nodiscard]] T value() && noexcept { return std::move(value_); }

private:
	T value_;
	PhysicsError error_ = PhysicsError::None;
};

// Opaque generational handles. A handle stays invalid forever once its object is destroyed,
// even if the underlying slot is reused. Value 0 is the null handle.
struct BodyHandle {
	std::uint64_t value = 0;

	[[nodiscard]] bool is_null() const noexcept { return value == 0; }
	friend bool operator==(const BodyHandle&, const BodyHandle&) = default;
};

struct ColliderHandle {
	std::uint64_t value = 0;

	[[nodiscard]] bool is_null() const noexcept { return value == 0; }
	friend bool operator==(const ColliderHandle&, const ColliderHandle&) = default;
};

struct JointHandle {
	std::uint64_t value = 0;

	[[nodiscard]] bool is_null() const noexcept { return value == 0; }
	friend bool operator==(const JointHandle&, const JointHandle&) = default;
};

enum class BodyType : std::uint8_t {
	Static,
	Kinematic,
	Dynamic,
};

enum class JointType : std::uint8_t {
	// Ball and socket: body b turns about the shared point, within a cone and a twist range.
	Spherical,
	// Hinge: body b turns about the z axis of the frames, within the twist range.
	Revolute,
	// No constraint: the two bodies stop colliding with each other.
	Filter,
};

// Two bodies held together (Milestone 5, D7). Each frame is in its body's local space; the joint is at rest when both
// coincide in world space. Angles are radians.
struct JointDesc {
	JointType type = JointType::Spherical;
	BodyHandle body_a;
	BodyHandle body_b;
	Pose frame_a;
	Pose frame_b;
	// Spherical: how far frame b's z axis may swing away from frame a's, within [0, pi].
	bool limit_cone = true;
	float cone = 0.7f;
	// Spherical: turning of frame b about its own z axis. Revolute: the hinge angle. Within [-0.99 pi, 0.99 pi].
	bool limit_twist = true;
	float twist_lower = -0.35f;
	float twist_upper = 0.35f;
	// Torque in N*m that resists turning either way, like friction in the joint. 0 turns freely.
	float friction_torque = 0.0f;
	// A spring pulling the joint back towards rest; 0 Hz is none.
	float spring_hertz = 0.0f;
	float spring_damping = 0.7f;
	// Whether the two bodies still collide with each other. Filter joints never let them.
	bool collide_connected = false;
};

// Where a joint is now, for checking that limits hold.
struct JointState {
	JointType type = JointType::Spherical;
	float cone = 0.0f;  // Spherical: the swing angle.
	float twist = 0.0f; // Spherical: the twist angle. Revolute: the hinge angle.
	// How far the frames' origins have drifted apart in meters, and their axes in radians beyond what the joint allows.
	float linear_separation = 0.0f;
	float angular_separation = 0.0f;
};

struct BodyDesc {
	BodyType type = BodyType::Dynamic;
	Pose pose;
	Vec3 linear_velocity;
	Vec3 angular_velocity;
	float linear_damping = 0.0f;
	float angular_damping = 0.0f;
	float gravity_scale = 1.0f;
	bool enable_sleep = true;
	bool is_bullet = false;
	// Keeps a dynamic body from rotating, as a character's capsule must be.
	bool lock_rotation = false;
	// Opaque engine key echoed in events (e.g. a scene stable id). Physics never interprets it.
	std::uint64_t user_key = 0;
};

struct SphereShape {
	float radius = 0.5f;
	Vec3 center;
};

struct BoxShape {
	Vec3 half_extents{0.5f, 0.5f, 0.5f};
	Pose local_pose;
};

// Capsule between two local points.
struct CapsuleShape {
	Vec3 point_a{0.0f, -0.5f, 0.0f};
	Vec3 point_b{0.0f, 0.5f, 0.0f};
	float radius = 0.25f;
};

// Triangles a model gives for a mesh or hull collider (Milestone 10): counter-clockwise front faces, three indices a
// triangle. Shared and never changed once made, so many colliders and worlds can hold one; make_triangle_soup fills
// the bounds.
struct TriangleSoup {
	std::vector<Vec3> points;
	std::vector<std::uint32_t> indices;
	Vec3 bounds_min, bounds_max;
};
std::shared_ptr<const TriangleSoup> make_triangle_soup(std::vector<Vec3> points, std::vector<std::uint32_t> indices);
// Box3D's limit on a triangle mesh's size, and on the points a hull is made from.
inline constexpr std::size_t max_soup_triangles = 2'000'000, max_soup_points = 4'000'000;

// The triangles as they are, placed by `local_pose` then scaled (no mirroring). Touches only from a static body.
struct MeshShape {
	std::shared_ptr<const TriangleSoup> data;
	Pose local_pose;
	Vec3 scale{1.0f, 1.0f, 1.0f};
};

// The convex hull of the points, placed by `local_pose` then scaled (mirroring allowed); at most 64 corners, fewer (down
// to 16) when Box3D refuses a hull with that many, as it does past 256 half-edges.
struct HullShape {
	std::shared_ptr<const TriangleSoup> data;
	Pose local_pose;
	Vec3 scale{1.0f, 1.0f, 1.0f};
};

using ShapeDesc = std::variant<SphereShape, BoxShape, CapsuleShape, MeshShape, HullShape>;

struct CollisionFilter {
	std::uint64_t category_bits = ~std::uint64_t{0};
	std::uint64_t mask_bits = ~std::uint64_t{0};
	// Same positive group always collides, same negative group never collides.
	int group = 0;
};

struct ColliderDesc {
	ShapeDesc shape = SphereShape{};
	float density = 1000.0f; // kg/m^3
	float friction = 0.6f;
	float restitution = 0.0f;
	// Sensors detect overlap but never collide. Sensors cannot be added to static bodies' compounds.
	bool is_sensor = false;
	// Required on both the sensor and any collider that should be detected by sensors.
	bool enable_sensor_events = false;
	bool enable_contact_events = false;
	bool enable_hit_events = false;
	CollisionFilter filter;
	// No contacts with dynamic bodies: a character's capsule, whose mover pushes them with a set force instead of the
	// unlimited push of a kinematic body. Sensors, rays and mover queries still see it.
	bool ignore_dynamic = false;
};

// Which colliders a ray can hit. Sensors never block a ray.
struct RayFilter {
	// The ray hits a collider when mask has a bit of the collider's category, and the collider's mask has a bit of category.
	std::uint64_t category_bits = ~std::uint64_t{0};
	std::uint64_t mask_bits = ~std::uint64_t{0};
	// Skipped entirely, for example the shooter's own body.
	BodyHandle ignore_body;
	// Not 0: every body with this user key is skipped as well (Milestone 12: an instance set has many bodies).
	std::uint64_t ignore_user_key = 0;
	// And every body with one of these (Milestone 14: a door and all that hangs on it).
	std::span<const std::uint64_t> ignore_user_keys;
};

struct RayHit {
	bool hit = false;
	BodyHandle body;
	ColliderHandle collider;
	std::uint64_t user_key = 0;
	Vec3 point;
	Vec3 normal;
	// Along the ray: point = origin + fraction * translation.
	float fraction = 1.0f;
};

// ---- Character movers (Milestone 10): a capsule moved by queries, not by the solver ----

// Its segment's ends, relative to the position it is queried at, and its radius.
struct MoverCapsule {
	Vec3 a;
	Vec3 b;
	float radius = 0.0f;
};

// A surface the mover touches or is inside, as Box3D's mover queries give it.
struct MoverPlane {
	Vec3 normal;        // Out of the surface, towards the mover.
	float offset = 0.0f; // How deep the mover is in it, along the normal.
	Vec3 point;         // The closest point of the surface, in the world.
	float push = 0.0f;  // How far solve_planes pushed the mover out along the normal.
	BodyHandle body;
	std::uint64_t user_key = 0;
	bool dynamic = false; // The body is dynamic, so the mover can push it.
};

// Events below are produced by PhysicsWorld::step()/advance() and are valid until the next call.

struct BodyMoved {
	BodyHandle body;
	std::uint64_t user_key = 0;
	Pose pose;
	bool fell_asleep = false;
};

struct ContactBegin {
	ColliderHandle collider_a;
	ColliderHandle collider_b;
	BodyHandle body_a;
	BodyHandle body_b;
	std::uint64_t user_key_a = 0;
	std::uint64_t user_key_b = 0;
};

// Either collider may already be destroyed: handles are kept, bodies/keys are null/0 in that case.
struct ContactEnd {
	ColliderHandle collider_a;
	ColliderHandle collider_b;
	BodyHandle body_a;
	BodyHandle body_b;
	std::uint64_t user_key_a = 0;
	std::uint64_t user_key_b = 0;
};

struct ContactHit {
	ColliderHandle collider_a;
	ColliderHandle collider_b;
	BodyHandle body_a;
	BodyHandle body_b;
	std::uint64_t user_key_a = 0;
	std::uint64_t user_key_b = 0;
	Vec3 point;
	Vec3 normal;
	float approach_speed = 0.0f;
};

// Same destruction rules as ContactEnd for the end event.
struct SensorOverlap {
	ColliderHandle sensor;
	ColliderHandle visitor;
	BodyHandle sensor_body;
	BodyHandle visitor_body;
	std::uint64_t sensor_user_key = 0;
	std::uint64_t visitor_user_key = 0;
};

} // namespace engine::physics
