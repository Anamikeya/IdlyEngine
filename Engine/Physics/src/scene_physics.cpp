#include "engine/physics/scene_physics.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace engine::physics {
namespace {

using SceneVec3 = ::engine::Vec3;

// Relative tolerance for treating a world scale as uniform and for detecting a scale change.
constexpr double scale_tolerance = 1.0e-6;
// Maximum |dot| between normalized basis columns before a matrix counts as sheared.
constexpr double shear_tolerance = 1.0e-6;

struct DVec3 {
	double x = 0.0;
	double y = 0.0;
	double z = 0.0;
};

DVec3 operator+(DVec3 a, DVec3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
DVec3 operator-(DVec3 a, DVec3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
DVec3 operator*(DVec3 a, double s) noexcept { return {a.x * s, a.y * s, a.z * s}; }
double dot(DVec3 a, DVec3 b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
DVec3 cross(DVec3 a, DVec3 b) noexcept { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double length(DVec3 a) noexcept { return std::sqrt(dot(a, a)); }

struct DQuat {
	double x = 0.0;
	double y = 0.0;
	double z = 0.0;
	double w = 1.0;
};

DQuat normalize(DQuat q) noexcept
{
	const double n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
	return {q.x / n, q.y / n, q.z / n, q.w / n};
}

DQuat conjugate(DQuat q) noexcept { return {-q.x, -q.y, -q.z, q.w}; }

DQuat operator*(DQuat a, DQuat b) noexcept
{
	return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
		a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

DVec3 rotate(DQuat q, DVec3 v) noexcept
{
	const DVec3 u{q.x, q.y, q.z};
	const DVec3 t = cross(u, v) * 2.0;
	return v + t * q.w + cross(u, t);
}

Vec3 rotate(Quat q, Vec3 v) noexcept
{
	const DVec3 r = rotate(DQuat{double(q.x), double(q.y), double(q.z), double(q.w)}, DVec3{double(v.x), double(v.y), double(v.z)});
	return {static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.z)};
}

Vec3 add(Vec3 a, Vec3 b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 sub(Vec3 a, Vec3 b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 to_float(const SceneVec3& v) noexcept { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }
Vec3 scale(Vec3 v, float s) noexcept { return {v.x * s, v.y * s, v.z * s}; }

Vec3 transform_point(const Pose& pose, Vec3 local) noexcept
{
	return add(pose.position, rotate(pose.rotation, local));
}

// A world matrix split into translation, rotation and positive per-axis scale.
struct Decomposed {
	DVec3 translation;
	DQuat rotation;
	DVec3 scale;

	[[nodiscard]] bool uniform() const noexcept
	{
		const double hi = std::max({scale.x, scale.y, scale.z});
		const double lo = std::min({scale.x, scale.y, scale.z});
		return hi - lo <= scale_tolerance * hi;
	}
};

// Rejects shear, reflection and degenerate scale: physics poses are rigid.
std::optional<Decomposed> decompose(DVec3 c0, DVec3 c1, DVec3 c2, DVec3 translation) noexcept
{
	Decomposed out;
	out.translation = translation;
	out.scale = {length(c0), length(c1), length(c2)};
	if (!(out.scale.x > 1.0e-12) || !(out.scale.y > 1.0e-12) || !(out.scale.z > 1.0e-12)) {
		return std::nullopt;
	}
	c0 = c0 * (1.0 / out.scale.x);
	c1 = c1 * (1.0 / out.scale.y);
	c2 = c2 * (1.0 / out.scale.z);
	if (std::abs(dot(c0, c1)) > shear_tolerance || std::abs(dot(c1, c2)) > shear_tolerance ||
		std::abs(dot(c0, c2)) > shear_tolerance || dot(c0, cross(c1, c2)) <= 0.0) {
		return std::nullopt;
	}

	// r[row][col], columns are the rotated basis vectors.
	const double r00 = c0.x, r10 = c0.y, r20 = c0.z;
	const double r01 = c1.x, r11 = c1.y, r21 = c1.z;
	const double r02 = c2.x, r12 = c2.y, r22 = c2.z;
	const double trace = r00 + r11 + r22;
	DQuat q;
	if (trace > 0.0) {
		const double s = std::sqrt(trace + 1.0) * 2.0;
		q = {(r21 - r12) / s, (r02 - r20) / s, (r10 - r01) / s, 0.25 * s};
	} else if (r00 > r11 && r00 > r22) {
		const double s = std::sqrt(1.0 + r00 - r11 - r22) * 2.0;
		q = {0.25 * s, (r01 + r10) / s, (r02 + r20) / s, (r21 - r12) / s};
	} else if (r11 > r22) {
		const double s = std::sqrt(1.0 + r11 - r00 - r22) * 2.0;
		q = {(r01 + r10) / s, 0.25 * s, (r12 + r21) / s, (r02 - r20) / s};
	} else {
		const double s = std::sqrt(1.0 + r22 - r00 - r11) * 2.0;
		q = {(r02 + r20) / s, (r12 + r21) / s, 0.25 * s, (r10 - r01) / s};
	}
	out.rotation = normalize(q);
	return out;
}

std::optional<Decomposed> decompose(const WorldTransform& world) noexcept
{
	const auto& m = world.matrix; // Column-major.
	return decompose({m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}, {m[12], m[13], m[14]});
}

Pose to_pose(const Decomposed& d) noexcept
{
	return Pose{{static_cast<float>(d.translation.x), static_cast<float>(d.translation.y), static_cast<float>(d.translation.z)},
		{static_cast<float>(d.rotation.x), static_cast<float>(d.rotation.y), static_cast<float>(d.rotation.z),
			static_cast<float>(d.rotation.w)}};
}

bool same_scale(DVec3 a, DVec3 b) noexcept
{
	const auto close = [](double x, double y) { return std::abs(x - y) <= scale_tolerance * std::max(std::abs(x), std::abs(y)); };
	return close(a.x, b.x) && close(a.y, b.y) && close(a.z, b.z);
}

bool is_identity(Quat q) noexcept
{
	return std::abs(q.x) < 1.0e-6f && std::abs(q.y) < 1.0e-6f && std::abs(q.z) < 1.0e-6f;
}

Vec3 mul(Vec3 v, DVec3 s) noexcept
{
	return {static_cast<float>(double(v.x) * s.x), static_cast<float>(double(v.y) * s.y), static_cast<float>(double(v.z) * s.z)};
}

// Bakes world scale into a collider. Returns an error message when the shape cannot represent it exactly.
std::optional<std::string> scale_collider(const Collider& in, const Decomposed& d, Collider& out)
{
	out = in;
	const bool uniform = d.uniform();
	const auto s = static_cast<float>(d.scale.x);
	if (auto* sphere = std::get_if<SphereShape>(&out.shape)) {
		if (!uniform) {
			return "sphere colliders require uniform world scale";
		}
		sphere->radius *= s;
		sphere->center = scale(sphere->center, s);
	} else if (auto* box = std::get_if<BoxShape>(&out.shape)) {
		// is_valid() rejected degenerate quaternions, so this normalization is safe.
		const DQuat q = normalize(DQuat{double(box->local_pose.rotation.x), double(box->local_pose.rotation.y), double(box->local_pose.rotation.z),
			double(box->local_pose.rotation.w)});
		box->local_pose.rotation = {static_cast<float>(q.x), static_cast<float>(q.y), static_cast<float>(q.z), static_cast<float>(q.w)};
		if (!uniform && !is_identity(box->local_pose.rotation)) {
			return "rotated box colliders require uniform world scale";
		}
		box->half_extents = mul(box->half_extents, d.scale);
		box->local_pose.position = mul(box->local_pose.position, d.scale);
	} else if (auto* capsule = std::get_if<CapsuleShape>(&out.shape)) {
		if (!uniform) {
			return "capsule colliders require uniform world scale";
		}
		capsule->point_a = scale(capsule->point_a, s);
		capsule->point_b = scale(capsule->point_b, s);
		capsule->radius *= s;
	} else if (auto* mesh = std::get_if<MeshShape>(&out.shape)) {
		// Any scale, placed then scaled as a box's center is; but never mirrored, which turns a mesh's faces inside out.
		if (d.scale.x <= 0 || d.scale.y <= 0 || d.scale.z <= 0) {
			return "mesh colliders cannot be mirrored (a negative world scale): use a hull";
		}
		mesh->scale = mul(mesh->scale, d.scale);
	} else if (auto* hull = std::get_if<HullShape>(&out.shape)) {
		hull->scale = mul(hull->scale, d.scale);
	}
	return std::nullopt;
}

bool is_finite(Vec3 v) noexcept
{
	return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool valid_body(const RigidBody& b) noexcept
{
	return is_finite(b.linear_velocity) && is_finite(b.angular_velocity) && std::isfinite(b.linear_damping) &&
		b.linear_damping >= 0.0f && std::isfinite(b.angular_damping) && b.angular_damping >= 0.0f &&
		std::isfinite(b.gravity_scale);
}

} // namespace

std::array<float, 4> default_color(DebugCategory category) noexcept
{
	switch (category) {
	case DebugCategory::Static:
		return {0.45f, 0.70f, 0.45f, 1.0f};
	case DebugCategory::Kinematic:
		return {0.40f, 0.60f, 1.00f, 1.0f};
	case DebugCategory::DynamicAwake:
		return {1.00f, 0.60f, 0.20f, 1.0f};
	case DebugCategory::DynamicAsleep:
		return {0.55f, 0.45f, 0.35f, 1.0f};
	case DebugCategory::Sensor:
		return {1.00f, 1.00f, 0.20f, 0.5f};
	case DebugCategory::Ragdoll:
		return {0.85f, 0.45f, 1.00f, 1.0f};
	}
	return {1.0f, 0.0f, 1.0f, 1.0f};
}

namespace {

// How far a shape comes from the origin of the body it is on, at most.
float reach_of(const ShapeDesc& shape)
{
	const auto length = [](Vec3 v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); };
	return std::visit(
		[&](const auto& s) -> float {
			using T = std::decay_t<decltype(s)>;
			if constexpr (std::is_same_v<T, SphereShape>) {
				return length(s.center) + s.radius;
			} else if constexpr (std::is_same_v<T, BoxShape>) {
				return length(s.local_pose.position) + length(s.half_extents);
			} else if constexpr (std::is_same_v<T, CapsuleShape>) {
				return std::max(length(s.point_a), length(s.point_b)) + s.radius;
			} else {
				if (!s.data) {
					return 0.0f;
				}
				const auto far_side = [](float lo, float hi) { return std::max(std::abs(lo), std::abs(hi)); };
				const Vec3 corner{far_side(s.data->bounds_min.x, s.data->bounds_max.x), far_side(s.data->bounds_min.y, s.data->bounds_max.y),
					far_side(s.data->bounds_min.z, s.data->bounds_max.z)};
				const float scale = std::max({std::abs(s.scale.x), std::abs(s.scale.y), std::abs(s.scale.z)});
				return (length(s.local_pose.position) + length(corner)) * scale;
			}
		},
		shape);
}

} // namespace

namespace {

Vec3 to_float(DVec3 v) noexcept { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }
Quat to_float(DQuat q) noexcept { return {static_cast<float>(q.x), static_cast<float>(q.y), static_cast<float>(q.z), static_cast<float>(q.w)}; }
Pose compose(const Pose& outer, const Pose& inner) noexcept
{
	const DQuat a{double(outer.rotation.x), double(outer.rotation.y), double(outer.rotation.z), double(outer.rotation.w)};
	const DQuat b{double(inner.rotation.x), double(inner.rotation.y), double(inner.rotation.z), double(inner.rotation.w)};
	return {transform_point(outer, inner.position), to_float(normalize(a * b))};
}

// An instance set's world matrix in two: a rigid frame, where its bodies stand, and what is left of the matrix, which goes
// into the pieces. A set that is mirrored or sheared has a frame that is not turned.
struct SetFrame {
	Pose pose;
	std::array<DVec3, 3> rest; // Columns: world = frame * rest.

	static SetFrame of(const WorldTransform& world) noexcept
	{
		const auto& m = world.matrix;
		if (const auto d = decompose(world)) {
			return {to_pose(*d), {DVec3{d->scale.x, 0, 0}, DVec3{0, d->scale.y, 0}, DVec3{0, 0, d->scale.z}}};
		}
		return {Pose{{static_cast<float>(m[12]), static_cast<float>(m[13]), static_cast<float>(m[14])}, {}},
			{DVec3{m[0], m[1], m[2]}, DVec3{m[4], m[5], m[6]}, DVec3{m[8], m[9], m[10]}}};
	}

	// Pieces built for one stand right in the other: the set was only moved or turned.
	bool same_rest(const SetFrame& other) const noexcept
	{
		double most = 0, off = 0;
		for (std::size_t i = 0; i < 3; ++i) {
			most = std::max({most, std::abs(rest[i].x), std::abs(rest[i].y), std::abs(rest[i].z)});
			const DVec3 d = rest[i] - other.rest[i];
			off = std::max({off, std::abs(d.x), std::abs(d.y), std::abs(d.z)});
		}
		return off <= 1.0e-12 * most;
	}

	DVec3 apply(DVec3 v) const noexcept { return rest[0] * v.x + rest[1] * v.y + rest[2] * v.z; }
};

// A placement in its set's frame. The scale is signed: at most x is below 0, and then the piece is mirrored.
struct PlacedPiece {
	Pose pose;
	Vec3 scale{1.0f, 1.0f, 1.0f};
	bool built = false;
};

// False when the set's scale shears the piece, or flattens it to nothing.
bool place_piece(const SetFrame& frame, const Transform& t, PlacedPiece& out) noexcept
{
	const DQuat q = normalize(DQuat{t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w});
	DVec3 c0 = frame.apply(rotate(q, DVec3{t.scale.x, 0, 0}));
	const DVec3 c1 = frame.apply(rotate(q, DVec3{0, t.scale.y, 0}));
	const DVec3 c2 = frame.apply(rotate(q, DVec3{0, 0, t.scale.z}));
	const bool mirrored = dot(c0, cross(c1, c2)) < 0.0;
	if (mirrored) {
		c0 = c0 * -1.0;
	}
	const auto d = decompose(c0, c1, c2, frame.apply(DVec3{t.position.x, t.position.y, t.position.z}));
	if (!d) {
		return false;
	}
	out.pose = to_pose(*d);
	out.scale = to_float(DVec3{mirrored ? -d->scale.x : d->scale.x, d->scale.y, d->scale.z});
	return true;
}

// What a piece of a set is before it is placed: a box or a ball, or a model's hull or triangles. As placed and scaled, but
// not yet turned or moved.
Collider scaled_piece(const Collider& unit, Vec3 s) noexcept
{
	const auto by = [&](Vec3 v) { return Vec3{v.x * s.x, v.y * s.y, v.z * s.z}; };
	Collider out = unit;
	if (auto* box = std::get_if<BoxShape>(&out.shape)) {
		box->half_extents = {box->half_extents.x * std::abs(s.x), box->half_extents.y * std::abs(s.y), box->half_extents.z * std::abs(s.z)};
		box->local_pose.position = by(box->local_pose.position);
	} else if (auto* ball = std::get_if<SphereShape>(&out.shape)) {
		ball->radius *= std::abs(s.y);
		ball->center = by(ball->center);
	} else if (auto* mesh = std::get_if<MeshShape>(&out.shape)) {
		mesh->scale = s;
	} else if (auto* hull = std::get_if<HullShape>(&out.shape)) {
		hull->scale = s;
	}
	return out;
}

// The box round a piece before it is placed.
void bounds_of(const Collider& unit, Vec3& low, Vec3& high) noexcept
{
	if (const auto* box = std::get_if<BoxShape>(&unit.shape)) {
		low = sub(box->local_pose.position, box->half_extents);
		high = add(box->local_pose.position, box->half_extents);
	} else if (const auto* ball = std::get_if<SphereShape>(&unit.shape)) {
		low = sub(ball->center, {ball->radius, ball->radius, ball->radius});
		high = add(ball->center, {ball->radius, ball->radius, ball->radius});
	} else {
		const auto* mesh = std::get_if<MeshShape>(&unit.shape);
		const auto* hull = std::get_if<HullShape>(&unit.shape);
		const auto& soup = mesh ? mesh->data : hull->data;
		low = soup->bounds_min;
		high = soup->bounds_max;
	}
}

} // namespace

struct ScenePhysics::Impl {
	struct Entry {
		// Scene components the body was converted from; a difference at sync marks the entry dirty.
		std::optional<RigidBodyComponent> body_source;
		std::vector<ColliderComponent> collider_source;
		RigidBody body;
		std::vector<Collider> colliders;
		// Authoring changed since the body was built.
		bool dirty = true;
		// Set when converted values are not accepted by the physics layer.
		std::string authoring_issue;
		// The body is withheld because of its place in the hierarchy; rebuilt once that is resolved.
		bool hierarchy_issue = false;
		// A kinematic target was set this tick; its velocity must be cleared once the scene stops moving it.
		bool kinematic_target = false;
		// ScenePhysics::place (Milestone 11): the next sync puts the body where the scene has it, at rest, even when
		// it is kinematic and the world is simulating.
		bool place = false;
		BodyHandle handle;
		// Colliders as built: world scale baked in. Used for debug geometry.
		std::vector<Collider> built;
		float reach = 0.0f; // How far from the body's origin they come at most.
		DVec3 built_scale{1.0, 1.0, 1.0};
		// Scene world matrix the body currently corresponds to. A different scene matrix is an external edit.
		std::optional<WorldTransform> synced_world;
		std::string issue;
	};

	// Bodies the run owns (D7, D11). Their user key is the owning entity (0 for debris), so contacts name it and the
	// moved-body pass, which matches handles, never mistakes them for the entity's own body.
	struct Part {
		BodyHandle body;
		JointHandle joint;
		int bone = -1;
		std::vector<CapsuleShape> shapes;
	};
	struct Ragdoll {
		EntityId owner = 0;
		std::vector<Part> parts;
		bool owner_disabled = false;
	};
	struct Piece {
		std::uint64_t id = 0;
		EntityId look = 0;
		BodyHandle body;
		Collider built;
		double lifetime = 0.0, age = 0.0, asleep = 0.0;
	};

	// One block of a set's placements and the bodies that carry them: one, or for a mesh one a piece built.
	struct Tile {
		std::size_t first = 0; // The index of its first placement.
		std::shared_ptr<const std::vector<Transform>> block;
		std::vector<BodyHandle> bodies;
		std::vector<PlacedPiece> pieces; // As its placements.
		std::size_t refused = 0, refused_at = 0; // How many do not collide, the first one's place in the block, and why.
		std::string refusal;
	};
	// An instance set that collides.
	struct Set {
		// What the pieces were made from.
		InstanceCollision collide = InstanceCollision::None;
		BuiltinMesh mesh = BuiltinMesh::Cube;
		AssetRef model;
		Collider piece;           // Unplaced.
		std::string shape_issue;  // Why `piece` is none.
		std::string standing_issue; // Why the set cannot stand still.
		InstanceList placements;
		std::uint64_t mirrored = 0; // The scene structure it was last seen in.
		std::vector<Tile> tiles;  // In the order of the placements.
		SetFrame frame;           // What the tiles are built in, moves of the whole set apart: only its pose follows those.
		std::optional<WorldTransform> synced_world;
		bool due = true;          // To be looked at by the next sync.
		bool rebuild = true;      // Every tile, not only the new ones.
		bool retile = true;       // The placements changed.
		// Moved whole while the world stood still. An editor drags a set of thousands every frame and asks its world
		// nothing, so the bodies follow when they are asked (catch_up)...
		bool behind = false;
		// ...and the set is built anew once the world runs: moving a static body wakes nothing that slept on it.
		bool moved_still = false;
		std::string issue;
	};

	PhysicsWorld world;
	std::map<EntityId, Entry> entries;
	std::map<EntityId, Set> sets;
	bool sets_due = false, sets_behind = false, sets_moved_still = false; // Any of them.
	// Entries and sets whose issue is not empty, so asking for issues every frame costs nothing while there are none.
	std::size_t failing = 0;
	// Bumped whenever an entity's issue appears, changes or goes, so a host rebuilds its list only then.
	std::uint64_t issue_revision = 0;
	// The scene structure the entries were last mirrored from (Scene::structure_revision); 0 for none yet.
	std::uint64_t mirrored_structure = 0;
	// What moved in the scene since the last sync (Milestone 12, slice 1b). With `due` it says which entries a sync has
	// to look at: every other one is as the last sync left it, so a static district costs a tick nothing.
	std::shared_ptr<TransformWatch> scene_moves;
	// Entries to look at in the next sync whether they moved or not: marked dirty or placed, or swept by the last one.
	std::vector<EntityId> due;
	bool all_due = true;
	std::vector<EntityId> visits; // The entries of the sync under way, ascending. Kept for its memory.
	bool simulating = false;
	std::uint64_t ticks = 0;
	std::uint64_t simulated_ticks = 0;
	TickReport report;
	std::vector<CollisionEvent> events;
	std::vector<std::pair<EntityId, Pose>> pending;
	std::map<std::uint64_t, Ragdoll> ragdolls;
	std::map<EntityId, std::uint64_t> ragdoll_owners;
	std::vector<Piece> pieces; // Oldest first.
	// By body handle: (ragdoll, part) or debris id.
	std::map<std::uint64_t, std::pair<std::uint64_t, std::size_t>> part_bodies;
	std::map<std::uint64_t, std::uint64_t> piece_bodies;
	// Entities whose bodies a character mover moves (set_character).
	std::set<EntityId> characters;
	std::set<EntityId> left_out; // leave_out.
	// Where Mesh and Hull colliders' triangles come from (Milestone 10).
	GeometrySource geometry;
	BoundsSource model_bounds;
	std::uint64_t next_runtime_id = 1;
	std::uint64_t debris_spawned = 0, debris_expired = 0, debris_replaced = 0;

	bool owner_disabled(EntityId id) const noexcept
	{
		const auto it = ragdoll_owners.find(id);
		return it != ragdoll_owners.end() && ragdolls.at(it->second).owner_disabled;
	}

	void destroy_ragdoll(std::map<std::uint64_t, Ragdoll>::iterator it) noexcept
	{
		for (auto part = it->second.parts.rbegin(); part != it->second.parts.rend(); ++part) {
			part_bodies.erase(part->body.value);
			if (world.is_valid(part->body)) {
				world.destroy_body(part->body); // Its joints go with it.
			}
		}
		if (it->second.owner_disabled) {
			if (const Entry* e = find(it->second.owner); e && world.is_valid(e->handle)) {
				world.set_body_enabled(e->handle, true);
			}
		}
		ragdoll_owners.erase(it->second.owner);
		ragdolls.erase(it);
	}

	void remove_piece(std::size_t index) noexcept
	{
		piece_bodies.erase(pieces[index].body.value);
		if (world.is_valid(pieces[index].body)) {
			world.destroy_body(pieces[index].body);
		}
		pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(index));
	}

	void clear_runtime_bodies() noexcept
	{
		while (!ragdolls.empty()) {
			destroy_ragdoll(ragdolls.begin());
		}
		while (!pieces.empty()) {
			remove_piece(pieces.size() - 1);
		}
	}

	// Ages debris by one simulated tick and removes what has slept long enough or outlived its lifetime.
	void age_debris(double dt)
	{
		for (std::size_t i = 0; i < pieces.size();) {
			Piece& piece = pieces[i];
			piece.age += dt;
			const auto awake = world.is_awake(piece.body);
			piece.asleep = awake && !awake.value() ? piece.asleep + dt : 0.0;
			if (piece.age >= piece.lifetime || piece.asleep >= debris_sleep_seconds) {
				remove_piece(i);
				++debris_expired;
			} else {
				++i;
			}
		}
	}

	Entry* find(EntityId id) noexcept
	{
		const auto it = entries.find(id);
		return it == entries.end() ? nullptr : &it->second;
	}

	const Entry* find(EntityId id) const noexcept
	{
		const auto it = entries.find(id);
		return it == entries.end() ? nullptr : &it->second;
	}

	void destroy_body(Entry& e) noexcept
	{
		if (world.is_valid(e.handle)) {
			world.destroy_body(e.handle);
		}
		e.handle = {};
		e.built.clear();
		e.synced_world.reset();
		e.kinematic_target = false;
	}

	// Empty: none now.
	void change_issue(std::string& issue, std::string message) noexcept
	{
		failing -= !issue.empty();
		failing += !message.empty();
		issue_revision += issue != message;
		issue = std::move(message);
	}

	void fail(Entry& e, std::string message) noexcept
	{
		destroy_body(e);
		change_issue(e.issue, std::move(message));
	}

	void clear_issue(Entry& e) noexcept { change_issue(e.issue, {}); }

	// ---- Instance sets (Milestone 12, slice 4) ----

	void destroy_tile(Tile& tile) noexcept
	{
		for (const BodyHandle body : tile.bodies) {
			if (world.is_valid(body)) {
				world.destroy_body(body);
			}
		}
		tile.bodies.clear();
	}

	void clear_set(Set& set) noexcept
	{
		for (Tile& tile : set.tiles) {
			destroy_tile(tile);
		}
		set.tiles.clear();
		set.synced_world.reset();
		set.rebuild = true;
		set.behind = set.moved_still = false;
	}

	// Brings the bodies of sets moved in a still world where their sets are. Before anything asks the world.
	void catch_up() noexcept
	{
		if (!std::exchange(sets_behind, false)) {
			return;
		}
		for (auto& [id, set] : sets) {
			(void)id;
			if (!std::exchange(set.behind, false)) {
				continue;
			}
			for (const Tile& tile : set.tiles) {
				if (!std::holds_alternative<MeshShape>(set.piece.shape)) {
					for (const BodyHandle body : tile.bodies) {
						world.set_body_pose(body, set.frame.pose);
					}
					continue;
				}
				auto body = tile.bodies.begin();
				for (const PlacedPiece& piece : tile.pieces) {
					if (piece.built) {
						world.set_body_pose(*body++, compose(set.frame.pose, piece.pose));
					}
				}
			}
		}
	}

	// The collider of a set's pieces, from its model where it needs one.
	void make_piece(Set& set, const MeshComponent& mesh)
	{
		set.shape_issue.clear();
		std::string problem;
		std::optional<ColliderComponent> model_box;
		std::shared_ptr<const TriangleSoup> soup;
		if (!mesh.mesh_asset.empty()) {
			if (set.collide == InstanceCollision::Box && model_bounds) {
				if (const auto bounds = model_bounds(mesh.mesh_asset, problem)) {
					model_box = bounds_collider(*bounds);
				}
			} else if (geometry) {
				if ((soup = geometry(mesh.mesh_asset, problem))) {
					const Vec3 low = soup->bounds_min, high = soup->bounds_max;
					model_box = bounds_collider({{double(low.x), double(low.y), double(low.z)}, {double(high.x), double(high.y), double(high.z)}});
				}
			} else {
				problem = "cannot be built here (no models are loaded)";
			}
			if (!model_box) {
				set.shape_issue = "instances do not collide: '" + mesh.mesh_asset.path + "': " + (problem.empty() ? "has no triangles" : problem);
				return;
			}
		}
		set.piece = to_collider(*instance_collider(set.collide, mesh, model_box));
		if (auto* triangles = std::get_if<MeshShape>(&set.piece.shape)) {
			triangles->data = soup;
		} else if (auto* hull = std::get_if<HullShape>(&set.piece.shape)) {
			hull->data = soup;
		}
		if (!is_valid(set.piece)) {
			set.shape_issue = "instances do not collide: the model's size or points are not accepted by the physics world";
		}
	}

	// Why a set's pieces would have to move, which they cannot: they are static.
	static std::string moving_above(const Scene& scene, EntityId id)
	{
		EntityId at = id;
		for (std::size_t depth = 0; at != 0 && depth < Scene::max_entities; ++depth) {
			const auto entity = scene.view(at);
			const auto* body = entity ? entity->get<RigidBodyComponent>() : nullptr;
			if (body && body->kind != BodyKind::Static) {
				return at == id ? "instances do not collide: the set has a body that moves, and they stand still"
								: "instances do not collide: the set is under an entity whose body moves, and they stand still";
			}
			at = scene.parent_of(at).value_or(0);
		}
		return {};
	}

	// Notes what the scene's structure says of a set.
	void mirror_set(const Scene& scene, EntityId id, const InstancesComponent& instances, const MeshComponent& mesh)
	{
		const auto [at, created] = sets.try_emplace(id);
		Set& set = at->second;
		set.mirrored = mirrored_structure;
		if (created || set.collide != instances.collide || set.mesh != mesh.mesh || set.model != mesh.mesh_asset) {
			set.collide = instances.collide;
			set.mesh = mesh.mesh;
			set.model = mesh.mesh_asset;
			make_piece(set, mesh);
			set.rebuild = set.due = true;
		}
		if (auto standing = moving_above(scene, id); standing != set.standing_issue) {
			set.standing_issue = std::move(standing);
			set.due = true;
		}
		// The blocks of the list as last seen, held by it, tell what changed.
		std::vector<const void*> before;
		set.placements.for_each_block([&](std::size_t, const auto& block) { before.push_back(block.get()); });
		std::size_t same = 0, blocks = 0;
		instances.placements.for_each_block([&](std::size_t, const auto& block) {
			same += blocks < before.size() && before[blocks] == block.get();
			++blocks;
		});
		if (same != blocks || blocks != before.size()) {
			set.placements = instances.placements;
			set.retile = set.due = true;
		}
		sets_due |= set.due;
	}

	void build_tile(EntityId id, const Set& set, Tile& tile)
	{
		const auto& block = *tile.block;
		tile.pieces.assign(block.size(), {});
		tile.refused = tile.refused_at = 0;
		tile.refusal.clear();
		const auto refuse = [&](std::size_t i, std::string why) {
			if (tile.refused++ == 0) {
				tile.refused_at = i;
				tile.refusal = std::move(why);
			}
		};
		const auto new_body = [&](const Pose& pose) {
			BodyDesc desc;
			desc.type = BodyType::Static;
			desc.pose = pose;
			desc.user_key = id;
			auto body = world.create_body(desc);
			if (body) {
				tile.bodies.push_back(body.value());
				++report.rebuilt;
			}
			return body;
		};
		const bool meshes = std::holds_alternative<MeshShape>(set.piece.shape);
		const bool hulls = std::holds_alternative<HullShape>(set.piece.shape);
		const bool balls = std::holds_alternative<SphereShape>(set.piece.shape);
		BodyHandle shared;
		for (std::size_t i = 0; i < block.size(); ++i) {
			PlacedPiece& piece = tile.pieces[i];
			if (!place_piece(set.frame, block[i], piece)) {
				refuse(i, "the set's scale shears it, or its size is 0");
				continue;
			}
			const Vec3 size{std::abs(piece.scale.x), piece.scale.y, piece.scale.z};
			if (balls && std::max({size.x, size.y, size.z}) - std::min({size.x, size.y, size.z}) > 1.0e-6f * std::max({size.x, size.y, size.z})) {
				refuse(i, "a ball needs the same scale along every axis: collide by box");
				continue;
			}
			if (meshes && piece.scale.x <= 0.0f) {
				refuse(i, "a mesh cannot be mirrored: collide by hull or box");
				continue;
			}
			if (meshes || shared.is_null()) {
				auto body = new_body(meshes ? compose(set.frame.pose, piece.pose) : set.frame.pose);
				if (!body) {
					refuse(i, std::string("body rejected: ") + to_string(body.error()));
					continue;
				}
				shared = body.value();
			}
			PhysicsResult<ColliderHandle> added = PhysicsError::InvalidArgument;
			if (hulls) {
				added = world.add_placed_hull(shared, set.piece, piece.pose, piece.scale);
			} else {
				Collider placed = scaled_piece(set.piece, piece.scale);
				if (auto* box = std::get_if<BoxShape>(&placed.shape)) {
					box->local_pose = compose(piece.pose, box->local_pose);
				} else if (auto* ball = std::get_if<SphereShape>(&placed.shape)) {
					ball->center = transform_point(piece.pose, ball->center);
				}
				added = world.add_collider(shared, placed);
			}
			if (added) {
				piece.built = true;
				continue;
			}
			refuse(i, world.last_refusal().empty() ? "its shape is too small, too large or too far away" : world.last_refusal());
			if (meshes) {
				world.destroy_body(shared);
				tile.bodies.pop_back();
			}
		}
	}

	void sync_set(const Scene& scene, EntityId id, Set& set)
	{
		const auto scene_world = scene.world_transform(id);
		if (!scene_world || !set.shape_issue.empty() || !set.standing_issue.empty()) {
			clear_set(set);
			change_issue(set.issue, !scene_world ? "entity has no world transform" : !set.shape_issue.empty() ? set.shape_issue : set.standing_issue);
			return;
		}
		if (!set.synced_world || set.synced_world->matrix != scene_world->matrix) {
			const SetFrame now = SetFrame::of(*scene_world);
			if (set.rebuild || !set.synced_world || simulating || !now.same_rest(set.frame)) {
				set.frame = now;
				set.rebuild = true;
			} else {
				set.frame.pose = now.pose;
				set.behind = set.moved_still = sets_behind = sets_moved_still = true;
				++report.scene_updates;
			}
			set.synced_world = *scene_world;
		}
		if (!set.rebuild && !set.retile) {
			return;
		}
		// A list may hold one block twice.
		std::unordered_multimap<const void*, Tile> kept;
		for (Tile& tile : set.tiles) {
			if (set.rebuild) {
				destroy_tile(tile);
			} else {
				kept.emplace(tile.block.get(), std::move(tile));
			}
		}
		set.tiles.clear();
		set.placements.for_each_block([&](std::size_t first, const std::shared_ptr<const std::vector<Transform>>& block) {
			Tile tile;
			if (const auto old = kept.find(block.get()); old != kept.end()) {
				tile = std::move(old->second);
				kept.erase(old);
			} else {
				tile.block = block;
			}
			tile.first = first;
			set.tiles.push_back(std::move(tile));
		});
		// The old ones first, in the order they were made.
		std::vector<Tile*> gone;
		for (auto& [block, tile] : kept) {
			(void)block;
			gone.push_back(&tile);
		}
		std::sort(gone.begin(), gone.end(), [](const Tile* a, const Tile* b) { return a->first < b->first; });
		for (Tile* tile : gone) {
			destroy_tile(*tile);
		}
		std::size_t refused = 0;
		const Tile* first_refused = nullptr;
		for (Tile& tile : set.tiles) {
			if (tile.pieces.empty()) {
				build_tile(id, set, tile);
			}
			refused += tile.refused;
			if (tile.refused && !first_refused) {
				first_refused = &tile;
			}
		}
		if (std::exchange(set.rebuild, false)) {
			set.behind = set.moved_still = false;
		}
		set.retile = false;
		change_issue(set.issue, !refused ? std::string()
			: std::to_string(refused) + " of " + std::to_string(set.placements.size()) + (refused == 1 ? " instances does" : " instances do") +
				" not collide: instance " + std::to_string(first_refused->first + first_refused->refused_at) + ": " + first_refused->refusal);
	}

	// For a query about to be made: which bodies it skips, an entity's own and, when it is an instance set, those of its
	// pieces.
	RayFilter ray_filter(const RaycastFilter& filter)
	{
		catch_up();
		RayFilter ray{filter.category, filter.mask, {}, 0, filter.beside};
		if (const auto* ignored = find(filter.ignore)) {
			ray.ignore_body = ignored->handle;
		}
		if (sets.contains(filter.ignore)) {
			ray.ignore_user_key = filter.ignore;
		}
		return ray;
	}

	// Whether what was moved in the scene since the last sync, `but` and `beside` apart, is in the way where it goes: the world
	// still has it where it was.
	template <typename Touches> bool moved_into(const Scene& scene, EntityId but, std::span<const EntityId> beside, const Touches& touches) const
	{
		if (!scene_moves || !scene_moves->of(scene)) {
			return false;
		}
		for (const EntityId id : scene_moves->worlds) {
			const auto* e = id == but || std::find(beside.begin(), beside.end(), id) != beside.end() ? nullptr : find(id);
			if (!e || !world.is_valid(e->handle)) {
				continue;
			}
			const auto now = scene.world_transform(id);
			if (!now || (e->synced_world && e->synced_world->matrix == now->matrix)) {
				continue;
			}
			const auto d = decompose(*now);
			if (d && touches(e->handle, to_pose(*d))) {
				return true;
			}
		}
		return false;
	}

	// Dynamic bodies publish world poses as local transforms; that needs a rigid, uniformly scaled
	// parent chain with no other dynamic body above (C-1).
	std::optional<std::string> check_dynamic_hierarchy(const Scene& scene, EntityId parent) const
	{
		if (parent != 0) {
			const auto parent_world = scene.world_transform(parent);
			const auto d = parent_world ? decompose(*parent_world) : std::nullopt;
			if (!d || !d->uniform()) {
				return "dynamic bodies require a rigid, uniformly scaled parent";
			}
		}
		for (std::size_t depth = 0; parent != 0 && depth < Scene::max_entities; ++depth) {
			const Entry* ancestor = find(parent);
			if (ancestor && ancestor->body.type == BodyType::Dynamic) {
				return "dynamic bodies cannot be nested under another dynamic body";
			}
			parent = scene.parent_of(parent).value_or(0);
		}
		return std::nullopt;
	}

	void build(EntityId id, Entry& e, const Decomposed& d, bool keep_velocity)
	{
		Vec3 linear = e.body.linear_velocity;
		Vec3 angular = e.body.angular_velocity;
		if (keep_velocity && world.is_valid(e.handle)) {
			linear = world.linear_velocity(e.handle).value();
			angular = world.angular_velocity(e.handle).value();
		}
		destroy_body(e);

		std::vector<Collider> scaled(e.colliders.size());
		for (std::size_t i = 0; i < e.colliders.size(); ++i) {
			if (auto error = scale_collider(e.colliders[i], d, scaled[i])) {
				fail(e, "collider " + std::to_string(i) + ": " + *error);
				return;
			}
			scaled[i].ignore_dynamic = characters.contains(id);
			if (std::holds_alternative<MeshShape>(scaled[i].shape) && e.body.type != BodyType::Static) {
				fail(e, "collider " + std::to_string(i) + ": a mesh collider only works on a static body; a body that moves takes a hull");
				return;
			}
		}

		BodyDesc desc;
		desc.type = e.body.type;
		desc.pose = to_pose(d);
		desc.linear_velocity = linear;
		desc.angular_velocity = angular;
		desc.linear_damping = e.body.linear_damping;
		desc.angular_damping = e.body.angular_damping;
		desc.gravity_scale = e.body.gravity_scale;
		desc.enable_sleep = e.body.enable_sleep;
		desc.is_bullet = e.body.is_bullet;
		desc.lock_rotation = e.body.lock_rotation;
		desc.user_key = id;
		auto body = world.create_body(desc);
		if (!body) {
			fail(e, std::string("body rejected: ") + to_string(body.error()));
			return;
		}
		e.handle = body.value();
		for (std::size_t i = 0; i < scaled.size(); ++i) {
			auto collider = world.add_collider(e.handle, scaled[i]);
			if (!collider) {
				// A hull Box3D refuses even with 16 corners (points on a plane or a line, say) is said as such, with Box3D's reason.
				const auto& refusal = world.last_refusal();
				fail(e, "collider " + std::to_string(i) + " rejected: " + (refusal.empty() ? std::string(to_string(collider.error())) : refusal));
				return;
			}
		}
		e.built = std::move(scaled);
		e.reach = 0.0f;
		for (const Collider& collider : e.built) {
			e.reach = std::max(e.reach, reach_of(collider.shape));
		}
		e.built_scale = d.scale;
		clear_issue(e);
		// A rebuilt body stays out while its entity lies as a ragdoll.
		if (owner_disabled(id)) {
			world.set_body_enabled(e.handle, false);
		}
		++report.rebuilt;
	}

	void sync_entry(const Scene& scene, EntityId id, Entry& e)
	{
		const bool place = std::exchange(e.place, false);
		const auto parent = scene.parent_of(id);
		if (!parent) {
			destroy_body(e);
			return;
		}
		if (left_out.contains(id)) {
			destroy_body(e);
			e.dirty = true;
			e.synced_world.reset();
			return;
		}
		if (!e.authoring_issue.empty()) {
			fail(e, e.authoring_issue);
			return;
		}
		const auto scene_world = scene.world_transform(id);
		if (!scene_world) {
			fail(e, "entity has no world transform");
			return;
		}
		// Checked whenever anything above it may have changed: a reparent that keeps the world transform, or a parent's
		// body changing, alters this verdict without changing the entity's own world matrix. Both change the scene's
		// structure, after which sync looks at every dynamic body.
		if (e.body.type == BodyType::Dynamic) {
			if (auto error = check_dynamic_hierarchy(scene, *parent)) {
				fail(e, *error);
				e.synced_world = *scene_world;
				e.hierarchy_issue = true;
				return;
			}
		}
		if (e.hierarchy_issue) {
			e.hierarchy_issue = false;
			e.dirty = true;
		}
		const bool has_body = world.is_valid(e.handle);
		if (!e.dirty && has_body && e.synced_world && e.synced_world->matrix == scene_world->matrix) {
			if (e.kinematic_target) {
				// The scene stopped moving it: stop instead of coasting past the last target.
				world.set_linear_velocity(e.handle, {});
				world.set_angular_velocity(e.handle, {});
				e.kinematic_target = false;
			}
			return;
		}
		if (!has_body && !e.dirty && !e.issue.empty() && e.synced_world && e.synced_world->matrix == scene_world->matrix) {
			return; // Still failing for the same input; keep the recorded issue.
		}

		const auto d = decompose(*scene_world);
		e.synced_world = *scene_world;
		if (!d) {
			fail(e, "world transform has shear, reflection or zero scale");
			e.synced_world = *scene_world;
			return;
		}

		if (e.dirty || !has_body || !same_scale(d->scale, e.built_scale)) {
			// Scale-only rebuilds during simulation keep momentum; authoring edits restart from authored values.
			build(id, e, *d, simulating && !e.dirty && has_body);
			e.dirty = false;
			e.synced_world = *scene_world;
			return;
		}

		const Pose pose = to_pose(*d);
		if (simulating && e.body.type == BodyType::Kinematic && !place) {
			world.move_kinematic(e.handle, pose);
			e.kinematic_target = true;
		} else {
			world.set_body_pose(e.handle, pose);
			if (place) {
				world.set_linear_velocity(e.handle, {});
				world.set_angular_velocity(e.handle, {});
				e.kinematic_target = false;
			}
		}
		++report.scene_updates;
	}

	// Brings the entries that may differ from the scene in line with it, in ID order as if every one was looked at:
	// Box3D's results depend on the order bodies are made and moved in.
	void sync_entries(const Scene& scene, bool structure_changed)
	{
		// What is built anew here is destroyed first, and its model's triangles are often its alone.
		struct Keep {
			PhysicsWorld& world;
			explicit Keep(PhysicsWorld& w) : world(w) { world.keep_meshes(true); }
			~Keep() { world.keep_meshes(false); }
			Keep(const Keep&) = delete;
			Keep& operator=(const Keep&) = delete;
		} const keep(world);
		if (!scene_moves || !scene_moves->of(scene)) {
			scene_moves = scene.watch(TransformWatch::What::Worlds);
			all_due = true;
		}
		visits.clear();
		if (all_due) {
			for (const auto& [id, e] : entries) {
				(void)e;
				visits.push_back(id);
			}
		} else {
			visits.assign(due.begin(), due.end());
			visits.insert(visits.end(), scene_moves->worlds.begin(), scene_moves->worlds.end());
			if (structure_changed) {
				for (const auto& [id, e] : entries) {
					if (e.body.type == BodyType::Dynamic) {
						visits.push_back(id);
					}
				}
			}
			std::sort(visits.begin(), visits.end());
			visits.erase(std::unique(visits.begin(), visits.end()), visits.end());
		}
		due.clear();
		if (!sets.empty()) {
			if (all_due) {
				for (auto& [id, set] : sets) {
					(void)id;
					set.due = sets_due = true;
				}
			} else {
				for (const EntityId id : scene_moves->worlds) {
					if (const auto set = sets.find(id); set != sets.end()) {
						set->second.due = sets_due = true;
					}
				}
			}
		}
		if (simulating && std::exchange(sets_moved_still, false)) {
			for (auto& [id, set] : sets) {
				(void)id;
				if (set.moved_still) {
					set.rebuild = set.due = sets_due = true;
				}
			}
		}
		scene_moves->worlds.clear();
		all_due = false;
		for (const EntityId id : visits) {
			Entry* e = find(id);
			if (!e) {
				continue;
			}
			sync_entry(scene, id, *e);
			if (e->kinematic_target) {
				due.push_back(id); // To be stopped by the next sync, should the scene stop moving it.
			}
		}
		if (std::exchange(sets_due, false)) {
			for (auto& [id, set] : sets) {
				if (std::exchange(set.due, false)) {
					sync_set(scene, id, set);
				}
			}
		}
	}

	void collect_events()
	{
		for (const ContactBegin& c : world.contact_begins()) {
			events.push_back({CollisionEvent::Kind::ContactBegin, c.user_key_a, c.user_key_b, {}, {}, 0.0f});
		}
		for (const ContactEnd& c : world.contact_ends()) {
			events.push_back({CollisionEvent::Kind::ContactEnd, c.user_key_a, c.user_key_b, {}, {}, 0.0f});
		}
		for (const ContactHit& c : world.contact_hits()) {
			events.push_back({CollisionEvent::Kind::Hit, c.user_key_a, c.user_key_b, c.point, c.normal, c.approach_speed});
		}
		for (const SensorOverlap& s : world.sensor_begins()) {
			events.push_back({CollisionEvent::Kind::SensorBegin, s.sensor_user_key, s.visitor_user_key, {}, {}, 0.0f});
		}
		for (const SensorOverlap& s : world.sensor_ends()) {
			events.push_back({CollisionEvent::Kind::SensorEnd, s.sensor_user_key, s.visitor_user_key, {}, {}, 0.0f});
		}

		for (const BodyMoved& moved : world.moved_bodies()) {
			const Entry* e = find(moved.user_key);
			if (e && e->handle == moved.body && e->body.type == BodyType::Dynamic) {
				pending.emplace_back(moved.user_key, moved.pose);
			}
		}
		std::sort(pending.begin(), pending.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
	}
};

ScenePhysics::ScenePhysics(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
ScenePhysics::~ScenePhysics() = default;
ScenePhysics::ScenePhysics(ScenePhysics&& other) noexcept = default;
ScenePhysics& ScenePhysics::operator=(ScenePhysics&& other) noexcept = default;

Result<ScenePhysics> ScenePhysics::create(const WorldConfig& config)
{
	auto world = PhysicsWorld::create(config);
	if (!world) {
		return fail(world.error() == PhysicsError::InvalidConfig ? ErrorCode::InvalidArgument : ErrorCode::InvalidState,
			to_string(world.error()));
	}
	auto impl = std::make_unique<Impl>();
	impl->world = std::move(world).value();
	return ScenePhysics(std::move(impl));
}

RigidBody to_rigid_body(const std::optional<RigidBodyComponent>& body) noexcept
{
	RigidBody out;
	if (!body) {
		out.type = BodyType::Static;
		return out;
	}
	out.type = body->kind == BodyKind::Static ? BodyType::Static : body->kind == BodyKind::Kinematic ? BodyType::Kinematic : BodyType::Dynamic;
	out.linear_velocity = to_float(body->linear_velocity);
	out.angular_velocity = to_float(body->angular_velocity);
	out.linear_damping = static_cast<float>(body->linear_damping);
	out.angular_damping = static_cast<float>(body->angular_damping);
	out.gravity_scale = static_cast<float>(body->gravity_scale);
	out.enable_sleep = body->enable_sleep;
	out.is_bullet = body->is_bullet;
	out.lock_rotation = body->lock_rotation;
	return out;
}

Collider to_collider(const ColliderComponent& collider) noexcept
{
	Collider out;
	const Vec3 center = to_float(collider.center);
	const Quat rotation{static_cast<float>(collider.rotation.x), static_cast<float>(collider.rotation.y),
		static_cast<float>(collider.rotation.z), static_cast<float>(collider.rotation.w)};
	const auto radius = static_cast<float>(collider.radius);
	switch (collider.shape) {
	case ColliderShape::Sphere:
		out.shape = SphereShape{radius, center};
		break;
	case ColliderShape::Capsule: {
		const Vec3 axis = rotate(rotation, Vec3{0.0f, static_cast<float>(collider.half_height), 0.0f});
		out.shape = CapsuleShape{sub(center, axis), add(center, axis), radius};
		break;
	}
	case ColliderShape::Mesh:
		out.shape = MeshShape{nullptr, Pose{center, rotation}, {1.0f, 1.0f, 1.0f}};
		break;
	case ColliderShape::Hull:
		out.shape = HullShape{nullptr, Pose{center, rotation}, {1.0f, 1.0f, 1.0f}};
		break;
	default:
		out.shape = BoxShape{to_float(collider.half_extents), Pose{center, rotation}};
		break;
	}
	out.density = static_cast<float>(collider.density);
	out.friction = static_cast<float>(collider.friction);
	out.restitution = static_cast<float>(collider.restitution);
	out.is_sensor = collider.sensor;
	// Box3D needs the sensor-event flag on both the sensor and its visitors.
	out.enable_sensor_events = collider.events;
	out.enable_contact_events = collider.events;
	out.enable_hit_events = collider.events;
	out.filter.category_bits = collider.category;
	out.filter.mask_bits = collider.mask;
	return out;
}

ColliderComponent bounds_collider(const ModelBounds& bounds)
{
	const auto half = [](double low, double high) { return std::max((high - low) / 2.0, 0.001); };
	ColliderComponent c;
	c.center = {(bounds.low.x + bounds.high.x) / 2.0, (bounds.low.y + bounds.high.y) / 2.0, (bounds.low.z + bounds.high.z) / 2.0};
	c.half_extents = {half(bounds.low.x, bounds.high.x), half(bounds.low.y, bounds.high.y), half(bounds.low.z, bounds.high.z)};
	return c;
}

std::optional<ColliderComponent> instance_collider(InstanceCollision collide, const MeshComponent& mesh, const std::optional<ColliderComponent>& model_box)
{
	if (collide == InstanceCollision::None) {
		return std::nullopt;
	}
	ColliderComponent c;
	if (!mesh.mesh_asset.empty()) {
		if (collide == InstanceCollision::Box) {
			return model_box.value_or(c);
		}
		c.shape = collide == InstanceCollision::Hull ? ColliderShape::Hull : ColliderShape::Mesh;
		c.model = mesh.mesh_asset;
	} else if (mesh.mesh == BuiltinMesh::Plane) { // Flat: a little under it, as a new floor has.
		c.half_extents = {0.5, 0.05, 0.5};
		c.center = {0, -0.05, 0};
	} else if (mesh.mesh == BuiltinMesh::Sphere && collide != InstanceCollision::Box) {
		c.shape = ColliderShape::Sphere;
	}
	return c;
}

std::optional<RigidBody> ScenePhysics::rigid_body(EntityId entity) const
{
	const auto* e = impl_->find(entity);
	return e ? std::optional<RigidBody>(e->body) : std::nullopt;
}

std::span<const Collider> ScenePhysics::colliders(EntityId entity) const
{
	const auto* e = impl_->find(entity);
	return e ? std::span<const Collider>(e->colliders) : std::span<const Collider>{};
}

std::vector<EntityId> ScenePhysics::authored_entities() const
{
	std::vector<EntityId> ids;
	ids.reserve(impl_->entries.size());
	for (const auto& [id, e] : impl_->entries) {
		(void)e;
		ids.push_back(id);
	}
	return ids;
}

void ScenePhysics::set_simulation_enabled(bool enabled) noexcept
{
	impl_->simulating = enabled;
	if (!enabled) {
		impl_->pending.clear();
	}
}

bool ScenePhysics::simulation_enabled() const noexcept
{
	return impl_->simulating;
}

Result<void> ScenePhysics::reset_simulation(const Scene& scene)
{
	impl_->clear_runtime_bodies();
	for (auto& [id, e] : impl_->entries) {
		(void)id;
		e.dirty = true;
	}
	for (auto& [id, set] : impl_->sets) {
		(void)id;
		set.rebuild = true;
	}
	impl_->all_due = true;
	impl_->events.clear();
	impl_->pending.clear();
	return sync(scene);
}

Result<void> ScenePhysics::sync(const Scene& scene)
{
	if (!scene.on_owner_thread()) {
		return fail(ErrorCode::WrongThread, "Physics sync requires the scene owner thread");
	}
	// A ragdoll goes with its entity.
	for (auto it = impl_->ragdolls.begin(); it != impl_->ragdolls.end();) {
		const auto next = std::next(it);
		if (!scene.native(it->second.owner)) {
			impl_->destroy_ragdoll(it);
		}
		it = next;
	}
	// Mirror the scene's physics components: add or update entries, then drop entities that lost them. Only when the
	// scene's structure changed since the last time, as nothing else changes them; moves are followed below, so a tick
	// costs what moved in it, not what the scene holds.
	auto& entries = impl_->entries;
	const bool structure_changed = scene.structure_revision() != impl_->mirrored_structure;
	if (structure_changed) {
		impl_->mirrored_structure = scene.structure_revision();
		// Both are in ID order, so one walk goes through the two side by side. `at`: the first entry not walked yet.
		auto at = entries.begin();
		const auto drop = [&] {
			impl_->destroy_body(at->second);
			impl_->clear_issue(at->second);
			std::erase_if(impl_->pending, [id = at->first](const auto& p) { return p.first == id; });
			at = entries.erase(at);
		};
		scene.for_each([&](const EntityView& entity) {
			if (const auto* instances = entity.get<InstancesComponent>(); instances && instances->collide != InstanceCollision::None) {
				if (const auto* mesh = entity.get<MeshComponent>()) {
					impl_->mirror_set(scene, entity.id(), *instances, *mesh);
				}
			}
			const auto* body = entity.get<RigidBodyComponent>();
			const auto colliders = entity.colliders();
			if (!body && colliders.empty()) {
				return;
			}
			while (at != entries.end() && at->first < entity.id()) {
				drop(); // The scene's next one comes after it: gone, or without physics now.
			}
			const bool created = at == entries.end() || at->first != entity.id();
			if (created) {
				at = entries.try_emplace(at, entity.id());
			}
			Impl::Entry& e = at->second;
			++at;
			const bool same_body = body ? e.body_source == *body : !e.body_source;
			if (created || !same_body || !std::ranges::equal(e.collider_source, colliders)) {
				e.body_source = body ? std::optional(*body) : std::nullopt;
				e.collider_source.assign(colliders.begin(), colliders.end());
				e.body = to_rigid_body(e.body_source);
				e.colliders.clear();
				e.authoring_issue.clear();
				for (const ColliderComponent& collider : e.collider_source) {
					Collider k = to_collider(collider);
					// Mesh and hull colliders: the model's triangles, or why there are none.
					auto* mesh = std::get_if<MeshShape>(&k.shape);
					auto* hull = std::get_if<HullShape>(&k.shape);
					if ((mesh || hull) && e.authoring_issue.empty()) {
						const std::string what = std::string(mesh ? "mesh" : "hull") + " collider " + std::to_string(e.colliders.size());
						std::string problem;
						std::shared_ptr<const TriangleSoup> soup;
						if (collider.model.empty()) problem = "names no model";
						else if (!impl_->geometry) problem = "cannot be built here (no models are loaded)";
						else if (!(soup = impl_->geometry(collider.model, problem)) && problem.empty()) problem = "has no triangles";
						if (soup) (mesh ? mesh->data : hull->data) = soup;
						else e.authoring_issue = what + (collider.model.empty() ? std::string() : " of '" + collider.model.path + "'") + ": " + problem;
					}
					e.colliders.push_back(std::move(k));
				}
				if (e.authoring_issue.empty() &&
					(!valid_body(e.body) || !std::all_of(e.colliders.begin(), e.colliders.end(), [](const Collider& k) { return is_valid(k); }))) {
					e.authoring_issue = "rigid body or collider values are not accepted by the physics world";
				}
				e.dirty = true;
				impl_->due.push_back(entity.id());
			}
		});
		while (at != entries.end()) {
			drop();
		}
		std::erase_if(impl_->sets, [&](auto& item) {
			Impl::Set& set = item.second;
			if (set.mirrored == impl_->mirrored_structure) {
				return false;
			}
			impl_->clear_set(set);
			impl_->change_issue(set.issue, {});
			return true;
		});
	}
	impl_->sync_entries(scene, structure_changed);
	return {};
}

void ScenePhysics::set_geometry_source(GeometrySource source, BoundsSource bounds)
{
	impl_->geometry = std::move(source);
	impl_->model_bounds = std::move(bounds);
	for (auto& [id, set] : impl_->sets) {
		(void)id;
		set.collide = InstanceCollision::None; // The next sync takes it for changed.
	}
	impl_->mirrored_structure = 0; // The next sync converts every collider again...
	for (auto& [id, e] : impl_->entries) {
		(void)id;
		// ...as changed, so mesh and hull colliders are built anew.
		e.collider_source.clear();
		e.body_source.reset();
	}
}

Result<void> ScenePhysics::step()
{
	impl_->events.clear();
	impl_->pending.clear();
	if (!impl_->simulating) {
		return {};
	}
	impl_->catch_up();
	if (const PhysicsError error = impl_->world.step(); error != PhysicsError::None) {
		return fail(ErrorCode::InvalidState, to_string(error));
	}
	++impl_->simulated_ticks;
	impl_->report.stepped = true;
	impl_->collect_events();
	impl_->age_debris(std::chrono::duration<double>(impl_->world.config().fixed_timestep).count());
	return {};
}

std::vector<commands::SetTransform> ScenePhysics::pending_transforms(const Scene& scene) const
{
	std::vector<commands::SetTransform> out;
	out.reserve(impl_->pending.size());
	for (const auto& [id, pose] : impl_->pending) {
		const auto parent_id = scene.parent_of(id);
		if (!parent_id) {
			continue;
		}
		DVec3 position{double(pose.position.x), double(pose.position.y), double(pose.position.z)};
		DQuat rotation = normalize(DQuat{double(pose.rotation.x), double(pose.rotation.y), double(pose.rotation.z), double(pose.rotation.w)});
		if (*parent_id != 0) {
			// sync() guaranteed a rigid, uniformly scaled parent when the body was built.
			const auto parent_world = scene.world_transform(*parent_id);
			const auto parent = parent_world ? decompose(*parent_world) : std::nullopt;
			if (!parent || !parent->uniform()) {
				continue;
			}
			const DQuat inverse = conjugate(parent->rotation);
			position = rotate(inverse, position - parent->translation) * (1.0 / parent->scale.x);
			rotation = normalize(inverse * rotation);
		}
		Transform local = *scene.local_transform(id);
		local.position = {position.x, position.y, position.z};
		local.rotation = {rotation.x, rotation.y, rotation.z, rotation.w};
		out.push_back({id, local});
	}
	return out;
}

Result<std::size_t> ScenePhysics::publish(Scene& scene, commands::CommandBus& bus, const commands::Context& context)
{
	const auto transforms = pending_transforms(scene);
	std::size_t published = 0;
	std::vector<commands::Command> batch;
	for (std::size_t first = 0; first < transforms.size(); first += commands::CommandBus::max_transaction) {
		const std::size_t last = std::min(transforms.size(), first + commands::CommandBus::max_transaction);
		batch.assign(transforms.begin() + static_cast<std::ptrdiff_t>(first), transforms.begin() + static_cast<std::ptrdiff_t>(last));
		auto receipt = bus.execute(context, bus.revision(), std::span<const commands::Command>(batch));
		if (!receipt) {
			mark_published(scene);
			return receipt.error();
		}
		published += batch.size();
		++impl_->report.transactions;
	}
	impl_->report.published += published;
	mark_published(scene);
	return published;
}

void ScenePhysics::mark_published(const Scene& scene)
{
	for (const auto& [id, pose] : impl_->pending) {
		(void)pose;
		auto* e = impl_->find(id);
		const auto world = scene.world_transform(id);
		if (e && world) {
			e->synced_world = *world;
		}
	}
	impl_->pending.clear();
}

Result<TickReport> ScenePhysics::fixed_update(std::chrono::nanoseconds delta, Scene& scene, commands::CommandBus& bus,
	const commands::Context& context)
{
	if (delta != impl_->world.config().fixed_timestep) {
		return fail(ErrorCode::InvalidArgument, "Fixed delta does not match the physics fixed timestep");
	}
	impl_->report = {};
	++impl_->ticks;
	if (auto synced = sync(scene); !synced) {
		return synced.error();
	}
	if (auto stepped = step(); !stepped) {
		return stepped.error();
	}
	if (auto published = publish(scene, bus, context); !published) {
		return published.error();
	}
	return impl_->report;
}

std::optional<BodyState> ScenePhysics::body_state(EntityId entity) const
{
	const auto* e = impl_->find(entity);
	if (!e || !impl_->world.is_valid(e->handle)) {
		return std::nullopt;
	}
	const PhysicsWorld& w = impl_->world;
	BodyState state;
	state.entity = entity;
	state.type = e->body.type;
	state.pose = w.body_pose(e->handle).value();
	state.linear_velocity = w.linear_velocity(e->handle).value();
	state.angular_velocity = w.angular_velocity(e->handle).value();
	state.mass = w.mass(e->handle).value();
	state.awake = w.is_awake(e->handle).value();
	return state;
}

std::optional<RaycastHit> ScenePhysics::raycast(Vec3 origin, Vec3 direction, float max_distance, const RaycastFilter& filter) const
{
	const float squared = direction.x * direction.x + direction.y * direction.y + direction.z * direction.z;
	if (!(max_distance > 0.0f) || !std::isfinite(max_distance) || !(std::abs(squared - 1.0f) < 1.0e-3f)) {
		return std::nullopt;
	}
	const RayFilter ray = impl_->ray_filter(filter);
	const RayHit hit = impl_->world.cast_ray(origin, scale(direction, max_distance), ray);
	if (!hit.hit) {
		return std::nullopt;
	}
	RaycastHit out{hit.user_key, hit.point, hit.normal, hit.fraction * max_distance};
	if (const auto part = impl_->part_bodies.find(hit.body.value); part != impl_->part_bodies.end()) {
		out.ragdoll = part->second.first;
		out.bone = impl_->ragdolls.at(part->second.first).parts[part->second.second].bone;
	} else if (const auto piece = impl_->piece_bodies.find(hit.body.value); piece != impl_->piece_bodies.end()) {
		out.debris = piece->second;
		out.entity = 0;
	}
	return out;
}

std::optional<RaycastHit> ScenePhysics::cast_sphere(Vec3 origin, float radius, Vec3 translation, const RaycastFilter& filter) const
{
	const float length = std::sqrt(translation.x * translation.x + translation.y * translation.y + translation.z * translation.z);
	if (!(length > 0.0f) || !std::isfinite(length) || !(radius > 0.0f) || !std::isfinite(radius)) {
		return std::nullopt;
	}
	const RayFilter ray = impl_->ray_filter(filter);
	const RayHit hit = impl_->world.cast_sphere(origin, radius, translation, ray);
	if (!hit.hit) {
		return std::nullopt;
	}
	RaycastHit out{hit.user_key, hit.point, hit.normal, hit.fraction * length};
	if (const auto part = impl_->part_bodies.find(hit.body.value); part != impl_->part_bodies.end()) {
		out.ragdoll = part->second.first;
		out.bone = impl_->ragdolls.at(part->second.first).parts[part->second.second].bone;
	} else if (const auto piece = impl_->piece_bodies.find(hit.body.value); piece != impl_->piece_bodies.end()) {
		out.debris = piece->second;
		out.entity = 0;
	}
	return out;
}

bool ScenePhysics::place(EntityId entity)
{
	auto* e = impl_->find(entity);
	if (!e) {
		return false;
	}
	e->place = true;
	impl_->due.push_back(entity);
	return true;
}

void ScenePhysics::set_character(EntityId entity, bool character)
{
	if (character ? !impl_->characters.insert(entity).second : impl_->characters.erase(entity) == 0) {
		return;
	}
	if (auto* e = impl_->find(entity)) {
		e->dirty = true;
		impl_->due.push_back(entity);
	}
}

void ScenePhysics::leave_out(EntityId entity, bool out)
{
	if (out ? !impl_->left_out.insert(entity).second : impl_->left_out.erase(entity) == 0) {
		return;
	}
	if (auto* e = impl_->find(entity)) {
		e->dirty = true;
		impl_->due.push_back(entity);
	}
}

std::optional<MoverCapsule> ScenePhysics::character_capsule(EntityId entity) const
{
	const auto* e = impl_->find(entity);
	if (!e || !impl_->world.is_valid(e->handle)) {
		return std::nullopt;
	}
	for (const Collider& collider : e->built) {
		// A sensor capsule (a trigger around the character) is not what it walks with.
		const auto* capsule = std::get_if<CapsuleShape>(&collider.shape);
		if (capsule && !collider.is_sensor) {
			const Quat rotation = impl_->world.body_pose(e->handle).value().rotation;
			return MoverCapsule{rotate(rotation, capsule->point_a), rotate(rotation, capsule->point_b), capsule->radius};
		}
	}
	return std::nullopt;
}

std::size_t ScenePhysics::collide_mover(Vec3 origin, const MoverCapsule& capsule, const RaycastFilter& filter, std::span<MoverPlane> out) const
{
	const RayFilter query = impl_->ray_filter(filter);
	return impl_->world.collide_mover(origin, capsule, query, out);
}

float ScenePhysics::cast_mover(Vec3 origin, const MoverCapsule& capsule, Vec3 translation, const RaycastFilter& filter) const
{
	const RayFilter query = impl_->ray_filter(filter);
	return impl_->world.cast_mover(origin, capsule, translation, query);
}

bool ScenePhysics::character_fits(const Scene& scene, EntityId entity, Vec3 origin, std::span<const EntityId> beside) const
{
	auto capsule = character_capsule(entity);
	if (!capsule) {
		return false;
	}
	capsule->radius = std::max(capsule->radius - fit_tolerance, 0.5f * capsule->radius);
	const RayFilter query = impl_->ray_filter({~std::uint64_t{0}, ~(ragdoll_category | debris_category), entity, beside});
	return !impl_->world.overlap_capsule(origin, *capsule, query) && !impl_->moved_into(scene, entity, beside, [&](BodyHandle body, const Pose& pose) {
		return impl_->world.overlap_capsule_with(body, pose, origin, *capsule, query);
	});
}

bool ScenePhysics::box_free(const Scene& scene, const Pose& box, Vec3 half_extents, std::span<const EntityId> beside) const
{
	const RayFilter query = impl_->ray_filter({~std::uint64_t{0}, ~debris_category, 0, beside});
	return !impl_->world.overlap_box(box, half_extents, query) && !impl_->moved_into(scene, 0, beside, [&](BodyHandle body, const Pose& pose) {
		return impl_->world.overlap_box_with(body, pose, box, half_extents, query);
	});
}

float ScenePhysics::depth_in(EntityId entity, const WorldTransform& world, EntityId character) const
{
	const auto* e = impl_->find(entity);
	const auto capsule = character_capsule(character);
	const auto* body = impl_->find(character);
	const auto d = decompose(world);
	if (!e || !impl_->world.is_valid(e->handle) || !capsule || !body || !d) {
		return 0;
	}
	const auto at = impl_->world.body_pose(body->handle);
	if (!at) {
		return 0;
	}
	const auto touches = [&](float less) {
		MoverCapsule thinner = *capsule;
		thinner.radius -= less;
		return impl_->world.overlap_capsule_with(e->handle, to_pose(*d), at.value().position, thinner, {});
	};
	float in = 0.001f, out = 0.95f * capsule->radius;
	if (!touches(in)) {
		return 0;
	}
	while (out - in > 0.0005f) {
		const float middle = 0.5f * (in + out);
		(touches(middle) ? in : out) = middle;
	}
	return in;
}

std::vector<ScenePhysics::InSolid> ScenePhysics::capsule_in(const Scene& scene, Vec3 a, Vec3 b, float radius, const RaycastFilter& filter) const
{
	std::vector<InSolid> out;
	const RayFilter query = impl_->ray_filter(filter);
	const MoverCapsule capsule{{}, {b.x - a.x, b.y - a.y, b.z - a.z}, radius};
	// A little wider than asked: a part on its way is by now elsewhere than its body.
	MoverCapsule wider = capsule;
	wider.radius += 0.05f;
	for (const auto& [body, key] : impl_->world.touched_by(a, wider, query)) {
		const auto pose = impl_->world.body_pose(body);
		if (key == 0 || !pose) {
			continue;
		}
		Pose stands = pose.value();
		if (const auto* e = impl_->find(key); e && e->handle == body) {
			const auto now = scene.world_transform(key);
			if (const auto d = now ? decompose(*now) : std::nullopt) {
				stands = to_pose(*d);
			}
		}
		const auto touches = [&](float less) {
			MoverCapsule thinner = capsule;
			thinner.radius -= less;
			return impl_->world.overlap_capsule_with(body, stands, a, thinner, query);
		};
		float in = 0.001f, beyond = radius;
		if (radius <= in || !touches(in)) {
			continue;
		}
		if (touches(radius - 0.0005f)) {
			in = radius;
		} else {
			while (beyond - in > 0.0005f) {
				const float middle = 0.5f * (in + beyond);
				(touches(middle) ? in : beyond) = middle;
			}
		}
		const auto known = std::find_if(out.begin(), out.end(), [&](const InSolid& i) { return i.entity == key; });
		if (known == out.end()) {
			out.push_back({key, in});
		} else {
			known->depth = std::max(known->depth, in);
		}
	}
	std::sort(out.begin(), out.end(), [](const InSolid& x, const InSolid& y) { return x.depth != y.depth ? x.depth > y.depth : x.entity < y.entity; });
	return out;
}

bool ScenePhysics::apply_impulse(EntityId entity, Vec3 impulse, Vec3 world_point)
{
	if (const std::uint64_t ragdoll = ragdoll_of(entity)) {
		return apply_ragdoll_impulse(ragdoll, impulse, world_point);
	}
	const auto* e = impl_->find(entity);
	return e && impl_->world.apply_linear_impulse_at(e->handle, impulse, world_point) == PhysicsError::None;
}

namespace {

bool valid_pose(const Pose& pose) noexcept
{
	const Quat& q = pose.rotation;
	const float n = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
	return is_finite(pose.position) && std::isfinite(n) && n > 1.0e-6f;
}

bool finite_non_negative(float value) noexcept
{
	return std::isfinite(value) && value >= 0.0f;
}

// Distance from a point to a capsule's surface, negative inside.
float capsule_distance(const Pose& pose, const CapsuleShape& capsule, Vec3 point) noexcept
{
	const Vec3 a = transform_point(pose, capsule.point_a), b = transform_point(pose, capsule.point_b);
	const DVec3 ab{double(b.x - a.x), double(b.y - a.y), double(b.z - a.z)}, ap{double(point.x - a.x), double(point.y - a.y), double(point.z - a.z)};
	const double squared = dot(ab, ab);
	const double t = squared > 1.0e-12 ? std::clamp(dot(ap, ab) / squared, 0.0, 1.0) : 0.0;
	return static_cast<float>(length(ap - ab * t)) - capsule.radius;
}

} // namespace

Result<std::uint64_t> ScenePhysics::create_ragdoll(EntityId owner, const RagdollDesc& desc)
{
	auto& m = *impl_;
	if (!owner) {
		return fail(ErrorCode::InvalidArgument, "A ragdoll needs the entity it belongs to");
	}
	if (m.ragdoll_owners.contains(owner)) {
		return fail(ErrorCode::InvalidState, "The entity is already a ragdoll");
	}
	if (m.ragdolls.size() >= max_ragdolls) {
		return fail(ErrorCode::InvalidState, "There can be at most " + std::to_string(max_ragdolls) + " ragdolls");
	}
	if (desc.parts.empty() || desc.parts.size() > max_ragdoll_parts) {
		return fail(ErrorCode::InvalidArgument, "A ragdoll has 1 to " + std::to_string(max_ragdoll_parts) + " parts");
	}
	if (!finite_non_negative(desc.linear_damping) || !finite_non_negative(desc.angular_damping)) {
		return fail(ErrorCode::InvalidArgument, "Ragdoll damping must be finite and not negative");
	}
	std::vector<int> bones;
	for (std::size_t i = 0; i < desc.parts.size(); ++i) {
		const RagdollPart& p = desc.parts[i];
		const std::string which = "Ragdoll part " + std::to_string(i) + ": ";
		if (p.parent < -1 || (p.parent >= 0 && static_cast<std::size_t>(p.parent) >= i)) {
			return fail(ErrorCode::InvalidArgument, which + "a part's parent comes before it");
		}
		if (p.bone < 0 || std::find(bones.begin(), bones.end(), p.bone) != bones.end()) {
			return fail(ErrorCode::InvalidArgument, which + "each part stands for a different bone");
		}
		bones.push_back(p.bone);
		if (!valid_pose(p.pose) || !is_finite(p.linear_velocity) || !is_finite(p.angular_velocity)) {
			return fail(ErrorCode::InvalidArgument, which + "its pose and velocities must be finite");
		}
		ColliderDesc shape;
		shape.shape = p.capsule;
		shape.density = p.density;
		shape.friction = p.friction;
		bool shapes_valid = is_valid(shape) && p.more.size() < 16;
		for (const CapsuleShape& more : p.more) {
			shape.shape = more;
			shapes_valid = shapes_valid && is_valid(shape);
		}
		if (!shapes_valid || !(p.density > 0.0f)) {
			return fail(ErrorCode::InvalidArgument, which + "its capsules, density or friction are not accepted");
		}
		JointDesc joint;
		joint.frame_a = p.frame_parent;
		joint.frame_b = p.frame_child;
		joint.cone = p.cone;
		joint.twist_lower = p.twist_lower;
		joint.twist_upper = p.twist_upper;
		joint.friction_torque = p.friction_torque;
		if (i > 0 && !is_valid(joint)) {
			return fail(ErrorCode::InvalidArgument, which + "its joint frames or limits are not accepted");
		}
	}

	const std::uint64_t id = m.next_runtime_id++;
	Impl::Ragdoll ragdoll;
	ragdoll.owner = owner;
	// One negative group per ragdoll: its parts never collide with each other.
	const int group = -static_cast<int>(1 + id % 0x3fff'ffffu);
	const auto undo = [&](const std::string& why) -> Result<std::uint64_t> {
		for (auto part = ragdoll.parts.rbegin(); part != ragdoll.parts.rend(); ++part) {
			m.world.destroy_body(part->body);
		}
		return fail(ErrorCode::InvalidState, why);
	};
	for (const RagdollPart& p : desc.parts) {
		BodyDesc body;
		body.type = BodyType::Dynamic;
		body.pose = p.pose;
		body.linear_velocity = p.linear_velocity;
		body.angular_velocity = p.angular_velocity;
		body.linear_damping = desc.linear_damping;
		body.angular_damping = desc.angular_damping;
		body.user_key = owner;
		auto created = m.world.create_body(body);
		if (!created) {
			return undo(std::string("Ragdoll body rejected: ") + to_string(created.error()));
		}
		std::vector<CapsuleShape> shapes{p.capsule};
		shapes.insert(shapes.end(), p.more.begin(), p.more.end());
		ragdoll.parts.push_back({created.value(), {}, p.bone, shapes});
		for (const CapsuleShape& capsule : shapes) {
			ColliderDesc collider;
			collider.shape = capsule;
			collider.density = p.density;
			collider.friction = p.friction;
			collider.filter = {ragdoll_category, desc.mask, group};
			if (auto added = m.world.add_collider(created.value(), collider); !added) {
				return undo(std::string("Ragdoll collider rejected: ") + to_string(added.error()));
			}
		}
		if (p.parent >= 0) {
			JointDesc joint;
			joint.type = JointType::Spherical;
			joint.body_a = ragdoll.parts[static_cast<std::size_t>(p.parent)].body;
			joint.body_b = created.value();
			joint.frame_a = p.frame_parent;
			joint.frame_b = p.frame_child;
			joint.cone = p.cone;
			joint.twist_lower = p.twist_lower;
			joint.twist_upper = p.twist_upper;
			joint.friction_torque = p.friction_torque;
			auto made = m.world.create_joint(joint);
			if (!made) {
				return undo(std::string("Ragdoll joint rejected: ") + to_string(made.error()));
			}
			ragdoll.parts.back().joint = made.value();
		}
	}
	if (desc.disable_owner) {
		ragdoll.owner_disabled = true;
		if (const Impl::Entry* e = m.find(owner); e && m.world.is_valid(e->handle)) {
			m.world.set_body_enabled(e->handle, false);
		}
	}
	for (std::size_t i = 0; i < ragdoll.parts.size(); ++i) {
		m.part_bodies[ragdoll.parts[i].body.value] = {id, i};
	}
	m.ragdoll_owners[owner] = id;
	m.ragdolls.emplace(id, std::move(ragdoll));
	return id;
}

bool ScenePhysics::destroy_ragdoll(std::uint64_t id)
{
	const auto it = impl_->ragdolls.find(id);
	if (it == impl_->ragdolls.end()) {
		return false;
	}
	impl_->destroy_ragdoll(it);
	return true;
}

std::uint64_t ScenePhysics::ragdoll_of(EntityId owner) const
{
	const auto it = impl_->ragdoll_owners.find(owner);
	return it == impl_->ragdoll_owners.end() ? 0 : it->second;
}

std::optional<RagdollState> ScenePhysics::ragdoll(std::uint64_t id) const
{
	const auto it = impl_->ragdolls.find(id);
	if (it == impl_->ragdolls.end()) {
		return std::nullopt;
	}
	const PhysicsWorld& w = impl_->world;
	RagdollState state;
	state.id = id;
	state.owner = it->second.owner;
	for (const Impl::Part& part : it->second.parts) {
		RagdollPartState s;
		s.bone = part.bone;
		s.pose = w.body_pose(part.body).value();
		s.linear_velocity = w.linear_velocity(part.body).value();
		s.angular_velocity = w.angular_velocity(part.body).value();
		state.awake = state.awake || w.is_awake(part.body).value();
		state.parts.push_back(s);
	}
	return state;
}

std::vector<std::uint64_t> ScenePhysics::ragdolls() const
{
	std::vector<std::uint64_t> ids;
	for (const auto& [id, ragdoll] : impl_->ragdolls) {
		(void)ragdoll;
		ids.push_back(id);
	}
	return ids;
}

std::vector<JointState> ScenePhysics::ragdoll_joints(std::uint64_t id) const
{
	std::vector<JointState> joints;
	const auto it = impl_->ragdolls.find(id);
	if (it == impl_->ragdolls.end()) {
		return joints;
	}
	for (const Impl::Part& part : it->second.parts) {
		if (const auto state = impl_->world.joint_state(part.joint)) {
			joints.push_back(state.value());
		}
	}
	return joints;
}

bool ScenePhysics::apply_ragdoll_impulse(std::uint64_t id, Vec3 impulse, Vec3 world_point, int bone)
{
	const auto it = impl_->ragdolls.find(id);
	if (it == impl_->ragdolls.end() || !is_finite(impulse) || !is_finite(world_point)) {
		return false;
	}
	const Impl::Part* chosen = nullptr;
	float nearest = 0.0f;
	for (const Impl::Part& part : it->second.parts) {
		if (bone >= 0) {
			if (part.bone == bone) {
				chosen = &part;
			}
			continue;
		}
		const Pose pose = impl_->world.body_pose(part.body).value();
		float distance = std::numeric_limits<float>::max();
		for (const CapsuleShape& capsule : part.shapes) {
			distance = std::min(distance, capsule_distance(pose, capsule, world_point));
		}
		if (!chosen || distance < nearest) {
			chosen = &part;
			nearest = distance;
		}
	}
	return chosen && impl_->world.apply_linear_impulse_at(chosen->body, impulse, world_point) == PhysicsError::None;
}

Result<std::uint64_t> ScenePhysics::spawn_debris(const Debris& piece)
{
	auto& m = *impl_;
	if (!valid_pose(piece.pose) || !is_finite(piece.linear_velocity) || !is_finite(piece.angular_velocity)) {
		return fail(ErrorCode::InvalidArgument, "Debris pose and velocities must be finite");
	}
	if (!std::isfinite(piece.lifetime) || !(piece.lifetime > 0.0) || piece.lifetime > 600.0) {
		return fail(ErrorCode::InvalidArgument, "Debris lifetime must be within (0, 600] seconds");
	}
	if (!is_valid(piece.collider) || piece.collider.is_sensor || !(piece.collider.density > 0.0f)) {
		return fail(ErrorCode::InvalidArgument, "Debris needs a solid shape with a positive density");
	}
	if (m.pieces.size() >= max_debris) {
		m.remove_piece(0);
		++m.debris_replaced;
	}
	BodyDesc body;
	body.type = BodyType::Dynamic;
	body.pose = piece.pose;
	body.linear_velocity = piece.linear_velocity;
	body.angular_velocity = piece.angular_velocity;
	auto created = m.world.create_body(body);
	if (!created) {
		return fail(ErrorCode::InvalidState, std::string("Debris body rejected: ") + to_string(created.error()));
	}
	Collider collider = piece.collider;
	collider.filter.category_bits = debris_category;
	collider.filter.group = 0;
	collider.enable_sensor_events = false;
	collider.enable_contact_events = false;
	collider.enable_hit_events = false;
	if (auto added = m.world.add_collider(created.value(), collider); !added) {
		m.world.destroy_body(created.value());
		return fail(ErrorCode::InvalidState, std::string("Debris collider rejected: ") + to_string(added.error()));
	}
	const std::uint64_t id = m.next_runtime_id++;
	m.pieces.push_back({id, piece.look, created.value(), collider, piece.lifetime});
	m.piece_bodies[created.value().value] = id;
	++m.debris_spawned;
	return id;
}

bool ScenePhysics::remove_debris(std::uint64_t id)
{
	auto& pieces = impl_->pieces;
	const auto it = std::find_if(pieces.begin(), pieces.end(), [&](const Impl::Piece& p) { return p.id == id; });
	if (it == pieces.end()) {
		return false;
	}
	impl_->remove_piece(static_cast<std::size_t>(it - pieces.begin()));
	return true;
}

std::vector<DebrisState> ScenePhysics::debris() const
{
	std::vector<DebrisState> out;
	for (const Impl::Piece& p : impl_->pieces) {
		out.push_back({p.id, p.look, impl_->world.body_pose(p.body).value(), p.age, p.asleep});
	}
	return out;
}

bool ScenePhysics::set_linear_velocity(EntityId entity, Vec3 velocity)
{
	const auto* e = impl_->find(entity);
	return e && e->body.type != BodyType::Static && impl_->world.set_linear_velocity(e->handle, velocity) == PhysicsError::None;
}

std::span<const CollisionEvent> ScenePhysics::events() const noexcept
{
	return impl_->events;
}

std::uint64_t ScenePhysics::issues_revision() const noexcept
{
	return impl_->issue_revision;
}

std::vector<EntityIssue> ScenePhysics::issues() const
{
	std::vector<EntityIssue> out;
	if (impl_->failing == 0) {
		return out;
	}
	for (const auto& [id, e] : impl_->entries) {
		if (!e.issue.empty()) {
			out.push_back({id, e.issue});
		}
	}
	const auto entities = static_cast<std::ptrdiff_t>(out.size());
	for (const auto& [id, set] : impl_->sets) {
		if (!set.issue.empty()) {
			out.push_back({id, set.issue});
		}
	}
	std::inplace_merge(out.begin(), out.begin() + entities, out.end(), [](const EntityIssue& a, const EntityIssue& b) { return a.entity < b.entity; });
	return out;
}

std::vector<InstanceBounds> ScenePhysics::instance_bounds() const
{
	std::vector<InstanceBounds> out;
	for (const auto& [id, set] : impl_->sets) {
		if (set.tiles.empty()) {
			continue;
		}
		Vec3 low, high;
		bounds_of(set.piece, low, high);
		for (const auto& tile : set.tiles) {
			for (const PlacedPiece& piece : tile.pieces) {
				if (!piece.built) {
					continue;
				}
				const Pose pose = compose(set.frame.pose, piece.pose);
				constexpr float most = std::numeric_limits<float>::max();
				InstanceBounds b{id, {most, most, most}, {-most, -most, -most}};
				for (int k = 0; k < 8; ++k) {
					const Vec3 p = transform_point(pose, {((k & 1) ? high.x : low.x) * piece.scale.x, ((k & 2) ? high.y : low.y) * piece.scale.y,
						((k & 4) ? high.z : low.z) * piece.scale.z});
					b.low = {std::min(b.low.x, p.x), std::min(b.low.y, p.y), std::min(b.low.z, p.z)};
					b.high = {std::max(b.high.x, p.x), std::max(b.high.y, p.y), std::max(b.high.z, p.z)};
				}
				out.push_back(b);
			}
		}
	}
	return out;
}

namespace {

// The extents of colliders on the ground, or their outlines (ScenePhysics::ground_extents, ground_outlines).
class GroundPlanner {
public:
	explicit GroundPlanner(std::vector<GroundExtent>& extents) : extents_(&extents) {}
	GroundPlanner(const GroundVisitor& visit, float low, float high) : visit_(&visit), low_(low), high_(high) {}

	// A collider scaled as it is built, standing at `pose`.
	void add(const Collider& collider, const Pose& pose)
	{
		std::visit(
			[&](const auto& s) {
				using T = std::decay_t<decltype(s)>;
				if constexpr (std::is_same_v<T, BoxShape>) {
					add_box(Placing(compose(pose, s.local_pose), {1.0f, 1.0f, 1.0f}), {-s.half_extents.x, -s.half_extents.y, -s.half_extents.z}, s.half_extents);
				} else if constexpr (std::is_same_v<T, SphereShape>) {
					add_round(transform_point(pose, s.center), transform_point(pose, s.center), s.radius);
				} else if constexpr (std::is_same_v<T, CapsuleShape>) {
					add_round(transform_point(pose, s.point_a), transform_point(pose, s.point_b), s.radius);
				} else if (s.data) {
					// Points go by the local pose, then the scale, then the body's pose.
					Placing at(pose, s.scale);
					at.first(s.local_pose);
					if constexpr (std::is_same_v<T, HullShape>) add_hull(at, *s.data);
					else add_mesh(at, *s.data);
				}
			},
			collider.shape);
	}

private:
	// p -> rows * p + move, in floats: a district has millions of corners.
	struct Placing {
		std::array<Vec3, 3> columns;
		Vec3 move;

		Placing(const Pose& pose, Vec3 s) :
			columns{scale(rotate(pose.rotation, Vec3{1.0f, 0.0f, 0.0f}), s.x), scale(rotate(pose.rotation, Vec3{0.0f, 1.0f, 0.0f}), s.y),
				scale(rotate(pose.rotation, Vec3{0.0f, 0.0f, 1.0f}), s.z)},
			move(pose.position)
		{
		}
		Vec3 turn(Vec3 v) const noexcept { return physics::add(physics::add(scale(columns[0], v.x), scale(columns[1], v.y)), scale(columns[2], v.z)); }
		Vec3 operator()(Vec3 p) const noexcept { return physics::add(turn(p), move); }
		float height(Vec3 p) const noexcept { return columns[0].y * p.x + columns[1].y * p.y + columns[2].y * p.z + move.y; }
		// Puts another placing before it.
		void first(const Pose& pose) noexcept
		{
			if (is_identity(pose.rotation) && pose.position.x == 0.0f && pose.position.y == 0.0f && pose.position.z == 0.0f) return;
			const std::array<Vec3, 3> turned{turn(rotate(pose.rotation, Vec3{1.0f, 0.0f, 0.0f})), turn(rotate(pose.rotation, Vec3{0.0f, 1.0f, 0.0f})),
				turn(rotate(pose.rotation, Vec3{0.0f, 0.0f, 1.0f}))};
			move = (*this)(pose.position);
			columns = turned;
		}
		// Straight up stays straight up.
		bool upright() const noexcept
		{
			const float most = 1.0e-4f * std::abs(columns[1].y);
			return std::abs(columns[1].x) <= most && std::abs(columns[1].z) <= most && std::abs(columns[0].y) <= most && std::abs(columns[2].y) <= most;
		}
	};

	void add_box(const Placing& at, Vec3 low, Vec3 high)
	{
		corners_.clear();
		float bottom = std::numeric_limits<float>::max(), top = -bottom;
		for (int k = 0; k < 8; ++k) {
			const Vec3 p = at({(k & 1) ? high.x : low.x, (k & 2) ? high.y : low.y, (k & 4) ? high.z : low.z});
			corners_.push_back({p.x, p.z});
			bottom = std::min(bottom, p.y);
			top = std::max(top, p.y);
		}
		outline(bottom, top);
	}

	void add_round(Vec3 a, Vec3 b, float radius)
	{
		constexpr int sides = 16;
		corners_.clear();
		for (int k = 0; k < sides; ++k) {
			const double angle = 2.0 * std::numbers::pi * k / sides;
			const float x = radius * static_cast<float>(std::cos(angle)), z = radius * static_cast<float>(std::sin(angle));
			corners_.push_back({a.x + x, a.z + z});
			corners_.push_back({b.x + x, b.z + z});
		}
		outline(std::min(a.y, b.y) - radius, std::max(a.y, b.y) + radius);
	}

	void add_hull(const Placing& at, const TriangleSoup& soup)
	{
		corners_.clear();
		float bottom = std::numeric_limits<float>::max(), top = -bottom;
		if (at.upright()) {
			// Its outline is its model's, turned, moved and scaled.
			for (const GroundPoint p : model_outline(soup)) {
				const Vec3 w = at({p.x, 0.0f, p.z});
				corners_.push_back({w.x, w.z});
			}
			const float a = at.height(soup.bounds_min), b = at.height(soup.bounds_max);
			outline(std::min(a, b), std::max(a, b));
			return;
		}
		for (const Vec3 point : soup.points) {
			const Vec3 p = at(point);
			corners_.push_back({p.x, p.z});
			bottom = std::min(bottom, p.y);
			top = std::max(top, p.y);
		}
		outline(bottom, top);
	}

	void add_mesh(const Placing& at, const TriangleSoup& soup)
	{
		const bool upright = at.upright();
		if (upright) {
			const float a = at.height(soup.bounds_min), b = at.height(soup.bounds_max);
			if (visit_ && (std::max(a, b) <= low_ || std::min(a, b) >= high_)) return;
			if (extents_) {
				corners_.clear();
				for (int k = 0; k < 4; ++k) {
					const Vec3 p = at({(k & 1) ? soup.bounds_max.x : soup.bounds_min.x, 0.0f, (k & 2) ? soup.bounds_max.z : soup.bounds_min.z});
					corners_.push_back({p.x, p.z});
				}
				extend();
				return;
			}
		}
		if (extents_) {
			corners_.clear();
			for (const Vec3 point : soup.points) {
				const Vec3 p = at(point);
				corners_.push_back({p.x, p.z});
			}
			extend();
			return;
		}
		for (std::size_t t = 0; t + 2 < soup.indices.size(); t += 3) {
			const Vec3 &pa = soup.points[soup.indices[t]], &pb = soup.points[soup.indices[t + 1]], &pc = soup.points[soup.indices[t + 2]];
			// The heights first: most of a building is above the band.
			const float ya = at.height(pa), yb = at.height(pb), yc = at.height(pc);
			const float bottom = std::min(std::min(ya, yb), yc), top = std::max(std::max(ya, yb), yc);
			if (top <= low_ || bottom >= high_) continue;
			const Vec3 a = at(pa), b = at(pb), c = at(pc);
			if (bottom >= low_ && top <= high_) {
				(*visit_)(std::array<GroundPoint, 3>{{{a.x, a.z}, {b.x, b.z}, {c.x, c.z}}});
				continue;
			}
			// Cut to the band: at most five corners.
			std::array<Vec3, 8> cut{a, b, c}, next{};
			std::size_t count = 3;
			for (const float sign : {1.0f, -1.0f}) {
				const float limit = sign > 0.0f ? low_ : -high_;
				std::size_t kept = 0;
				for (std::size_t k = 0; k < count; ++k) {
					const Vec3 p = cut[k], q = cut[(k + 1) % count];
					const float over = sign * p.y - limit, next_over = sign * q.y - limit;
					if (over >= 0.0f) next[kept++] = p;
					if ((over >= 0.0f) != (next_over >= 0.0f)) next[kept++] = physics::add(p, scale(sub(q, p), over / (over - next_over)));
				}
				cut = next;
				count = kept;
			}
			if (count == 0) continue;
			std::array<GroundPoint, 8> part;
			for (std::size_t k = 0; k < count; ++k) part[k] = {cut[k].x, cut[k].z};
			(*visit_)(std::span(part).first(count));
		}
	}

	// The box round corners_.
	void extend()
	{
		constexpr float most = std::numeric_limits<float>::max();
		GroundExtent extent{{most, most}, {-most, -most}};
		for (const GroundPoint p : corners_) {
			extent.low = {std::min(extent.low.x, p.x), std::min(extent.low.z, p.z)};
			extent.high = {std::max(extent.high.x, p.x), std::max(extent.high.z, p.z)};
		}
		extents_->push_back(extent);
	}

	// What goes round corners_, of something between these heights.
	void outline(float bottom, float top)
	{
		if (extents_) {
			extend();
		} else if (top > low_ && bottom < high_) {
			around(corners_, hull_);
			(*visit_)(hull_);
		}
	}

	// The convex outline of some points, which it sorts (Andrew's monotone chain).
	static void around(std::vector<GroundPoint>& points, std::vector<GroundPoint>& out)
	{
		std::sort(points.begin(), points.end(), [](GroundPoint a, GroundPoint b) { return a.x < b.x || (a.x == b.x && a.z < b.z); });
		points.erase(std::unique(points.begin(), points.end(), [](GroundPoint a, GroundPoint b) { return a.x == b.x && a.z == b.z; }), points.end());
		out.clear();
		if (points.size() < 3) {
			out = points;
			return;
		}
		const auto left_turn = [&](GroundPoint p) {
			const GroundPoint a = out[out.size() - 2], b = out.back();
			return (double(b.x) - double(a.x)) * (double(p.z) - double(a.z)) - (double(b.z) - double(a.z)) * (double(p.x) - double(a.x)) > 0.0;
		};
		for (const GroundPoint p : points) {
			while (out.size() >= 2 && !left_turn(p)) out.pop_back();
			out.push_back(p);
		}
		const std::size_t lower = out.size() + 1;
		for (std::size_t i = points.size() - 1; i-- > 0;) {
			while (out.size() >= lower && !left_turn(points[i])) out.pop_back();
			out.push_back(points[i]);
		}
		out.pop_back();
	}

	// The outline of a model's points seen from above, made once.
	const std::vector<GroundPoint>& model_outline(const TriangleSoup& soup)
	{
		const auto [at, made] = outlines_.try_emplace(&soup);
		if (made) {
			std::vector<GroundPoint> points;
			points.reserve(soup.points.size());
			for (const Vec3 p : soup.points) points.push_back({p.x, p.z});
			around(points, at->second);
		}
		return at->second;
	}

	std::vector<GroundExtent>* extents_ = nullptr; // One of the two.
	const GroundVisitor* visit_ = nullptr;
	float low_ = 0, high_ = 0;
	std::vector<GroundPoint> corners_, hull_;
	std::map<const TriangleSoup*, std::vector<GroundPoint>> outlines_; // By address: only looked up.
};

template <class Impl>
void plan_ground(const Impl& impl, GroundPlanner& planner)
{
	for (const auto& [id, e] : impl.entries) {
		(void)id;
		if (e.body.type == BodyType::Dynamic || !impl.world.is_valid(e.handle)) {
			continue;
		}
		const auto pose = impl.world.body_pose(e.handle);
		for (const Collider& collider : e.built) {
			const bool round = std::holds_alternative<SphereShape>(collider.shape) || std::holds_alternative<CapsuleShape>(collider.shape);
			if (pose && !collider.is_sensor && !(round && e.body.type != BodyType::Static)) {
				planner.add(collider, pose.value());
			}
		}
	}
	for (const auto& [id, set] : impl.sets) {
		(void)id;
		for (const auto& tile : set.tiles) {
			for (const PlacedPiece& piece : tile.pieces) {
				if (piece.built) {
					planner.add(scaled_piece(set.piece, piece.scale), compose(set.frame.pose, piece.pose));
				}
			}
		}
	}
}

} // namespace

std::vector<GroundExtent> ScenePhysics::ground_extents() const
{
	std::vector<GroundExtent> extents;
	GroundPlanner planner(extents);
	plan_ground(*impl_, planner);
	return extents;
}

void ScenePhysics::ground_outlines(float low, float high, const GroundVisitor& visit) const
{
	GroundPlanner planner(visit, low, high);
	plan_ground(*impl_, planner);
}

PhysicsDiagnostics ScenePhysics::diagnostics() const
{
	PhysicsDiagnostics d;
	d.simulation_enabled = impl_->simulating;
	d.ticks = impl_->ticks;
	d.simulated_ticks = impl_->simulated_ticks;
	d.world = impl_->world.stats();
	d.authored_entities = impl_->entries.size();
	d.last_tick = impl_->report;
	for (const auto& [id, e] : impl_->entries) {
		(void)id;
		if (impl_->world.is_valid(e.handle)) {
			++d.active_bodies;
		}
	}
	d.issues = issues();
	d.instance_sets = impl_->sets.size();
	for (const auto& [id, set] : impl_->sets) {
		(void)id;
		for (const auto& tile : set.tiles) {
			d.instance_bodies += tile.bodies.size();
			d.instance_pieces += tile.pieces.size() - tile.refused;
		}
	}
	d.hulls_made = impl_->world.hulls_made();
	d.meshes_made = impl_->world.meshes_made();
	d.ragdolls = impl_->ragdolls.size();
	for (const auto& [id, ragdoll] : impl_->ragdolls) {
		(void)id;
		d.ragdoll_parts += ragdoll.parts.size();
	}
	d.debris = impl_->pieces.size();
	d.debris_spawned = impl_->debris_spawned;
	d.debris_expired = impl_->debris_expired;
	d.debris_replaced = impl_->debris_replaced;
	return d;
}

int ScenePhysics::body_count() const noexcept
{
	return impl_->world.body_count();
}

const WorldConfig& ScenePhysics::config() const noexcept
{
	return impl_->world.config();
}

namespace {

struct LineSink {
	std::vector<DebugLine>& lines;
	const Pose& pose;
	EntityId entity;
	DebugCategory category;

	void line(Vec3 a, Vec3 b) const { lines.push_back({transform_point(pose, a), transform_point(pose, b), entity, category}); }

	// Arc of `segments` lines from angle `from`, sweeping `sweep` radians in the (u, v) plane.
	void arc(Vec3 center, Vec3 u, Vec3 v, float radius, int segments, double from, double sweep) const
	{
		const auto point = [&](int k) {
			const double angle = from + sweep * k / segments;
			return add(center, add(scale(u, radius * static_cast<float>(std::cos(angle))), scale(v, radius * static_cast<float>(std::sin(angle)))));
		};
		for (int k = 0; k < segments; ++k) {
			line(point(k), point(k + 1));
		}
	}
};

constexpr double two_pi = 2.0 * std::numbers::pi;

void emit(const LineSink& sink, const SphereShape& sphere, int segments)
{
	const Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
	sink.arc(sphere.center, x, y, sphere.radius, segments, 0.0, two_pi);
	sink.arc(sphere.center, y, z, sphere.radius, segments, 0.0, two_pi);
	sink.arc(sphere.center, z, x, sphere.radius, segments, 0.0, two_pi);
}

void emit(const LineSink& sink, const BoxShape& box, int)
{
	std::array<Vec3, 8> corners;
	for (int i = 0; i < 8; ++i) {
		const Vec3 local{(i & 1) ? box.half_extents.x : -box.half_extents.x, (i & 2) ? box.half_extents.y : -box.half_extents.y,
			(i & 4) ? box.half_extents.z : -box.half_extents.z};
		corners[static_cast<std::size_t>(i)] = transform_point(box.local_pose, local);
	}
	for (int i = 0; i < 8; ++i) {
		for (int bit = 1; bit < 8; bit <<= 1) {
			if ((i & bit) == 0) {
				sink.line(corners[static_cast<std::size_t>(i)], corners[static_cast<std::size_t>(i | bit)]);
			}
		}
	}
}

void emit(const LineSink& sink, const CapsuleShape& capsule, int segments)
{
	const Vec3 axis{capsule.point_b.x - capsule.point_a.x, capsule.point_b.y - capsule.point_a.y, capsule.point_b.z - capsule.point_a.z};
	const float len = std::sqrt(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
	if (len < 1.0e-6f) {
		emit(sink, SphereShape{capsule.radius, capsule.point_a}, segments);
		return;
	}
	const Vec3 n = scale(axis, 1.0f / len);
	// Any unit vector not parallel to n, then an orthonormal (u, v) basis around the axis.
	const Vec3 helper = std::abs(n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
	const DVec3 du = cross(DVec3{double(helper.x), double(helper.y), double(helper.z)}, DVec3{double(n.x), double(n.y), double(n.z)});
	const DVec3 dun = du * (1.0 / length(du));
	const Vec3 u{static_cast<float>(dun.x), static_cast<float>(dun.y), static_cast<float>(dun.z)};
	const DVec3 dv = cross(DVec3{double(n.x), double(n.y), double(n.z)}, dun);
	const Vec3 v{static_cast<float>(dv.x), static_cast<float>(dv.y), static_cast<float>(dv.z)};
	const float r = capsule.radius;
	const int half = (segments + 1) / 2;

	sink.arc(capsule.point_a, u, v, r, segments, 0.0, two_pi);
	sink.arc(capsule.point_b, u, v, r, segments, 0.0, two_pi);
	for (const Vec3 side : {u, v, scale(u, -1.0f), scale(v, -1.0f)}) {
		sink.line(add(capsule.point_a, scale(side, r)), add(capsule.point_b, scale(side, r)));
	}
	// Hemisphere caps: half arcs bulging outward along +n at b and -n at a.
	sink.arc(capsule.point_b, u, n, r, half, 0.0, std::numbers::pi);
	sink.arc(capsule.point_b, v, n, r, half, 0.0, std::numbers::pi);
	sink.arc(capsule.point_a, u, scale(n, -1.0f), r, half, 0.0, std::numbers::pi);
	sink.arc(capsule.point_a, v, scale(n, -1.0f), r, half, 0.0, std::numbers::pi);
}

// A point of a mesh or hull as its collider places it: by the local pose, then scaled.
Vec3 model_point(Vec3 p, const Pose& pose, Vec3 scale_by)
{
	const Vec3 placed = transform_point(pose, p);
	return {placed.x * scale_by.x, placed.y * scale_by.y, placed.z * scale_by.z};
}

// The box around a mesh or hull's points, as placed.
void emit_bounds(const LineSink& sink, const TriangleSoup* soup, const Pose& pose, Vec3 scale_by)
{
	if (!soup || soup->points.empty()) {
		return;
	}
	std::array<Vec3, 8> corners;
	for (int i = 0; i < 8; ++i) {
		const Vec3 local{(i & 1) ? soup->bounds_max.x : soup->bounds_min.x, (i & 2) ? soup->bounds_max.y : soup->bounds_min.y,
			(i & 4) ? soup->bounds_max.z : soup->bounds_min.z};
		corners[static_cast<std::size_t>(i)] = model_point(local, pose, scale_by);
	}
	for (int i = 0; i < 8; ++i) {
		for (int bit = 1; bit < 8; bit <<= 1) {
			if ((i & bit) == 0) {
				sink.line(corners[static_cast<std::size_t>(i)], corners[static_cast<std::size_t>(i | bit)]);
			}
		}
	}
}

void emit(const LineSink& sink, const MeshShape& mesh, int)
{
	emit_bounds(sink, mesh.data.get(), mesh.local_pose, mesh.scale);
}

void emit(const LineSink& sink, const HullShape& hull, int)
{
	emit_bounds(sink, hull.data.get(), hull.local_pose, hull.scale);
}

// Every triangle's edges, while `budget` lasts; false when it ran out (the rest is left undrawn).
bool emit_triangles(const LineSink& sink, const TriangleSoup* soup, const Pose& pose, Vec3 scale_by, std::size_t& budget)
{
	if (!soup) {
		return true;
	}
	for (std::size_t t = 0; t + 2 < soup->indices.size(); t += 3) {
		if (budget < 3) {
			return false;
		}
		budget -= 3;
		const Vec3 a = model_point(soup->points[soup->indices[t]], pose, scale_by);
		const Vec3 b = model_point(soup->points[soup->indices[t + 1]], pose, scale_by);
		const Vec3 c = model_point(soup->points[soup->indices[t + 2]], pose, scale_by);
		sink.line(a, b);
		sink.line(b, c);
		sink.line(c, a);
	}
	return true;
}

} // namespace

DebugGeometry ScenePhysics::debug_geometry(const DebugGeometryOptions& options) const
{
	DebugGeometry geometry;
	const int segments = std::clamp(options.circle_segments, 4, 256);
	std::size_t budget = options.max_detailed_lines;
	// Sorted, or a large selection is gone through for every body.
	const auto sorted = [](std::span<const EntityId> ids) {
		std::vector<EntityId> out(ids.begin(), ids.end());
		std::sort(out.begin(), out.end());
		return out;
	};
	const std::vector<EntityId> only = sorted(options.only), detailed = sorted(options.detailed);
	const auto listed = [](const std::vector<EntityId>& ids, EntityId id) { return std::binary_search(ids.begin(), ids.end(), id); };
	if (options.all_up_to > 0) {
		std::size_t colliders = 0;
		if (only.empty()) {
			for (const auto& [id, e] : impl_->entries) {
				(void)id;
				colliders += e.built.size();
			}
		}
		for (const auto& [id, set] : impl_->sets) {
			if (!set.tiles.empty() && (only.empty() || listed(only, id))) {
				colliders += set.placements.size();
			}
		}
		geometry.only_near = colliders > options.all_up_to;
	}
	const auto near_eye = [&](const auto& e) {
		if (!e.synced_world) {
			return true;
		}
		const auto& m = e.synced_world->matrix;
		const double x = m[12] - double(options.eye.x), y = m[13] - double(options.eye.y), z = m[14] - double(options.eye.z);
		const double most = double(options.near_distance) + double(e.reach);
		return x * x + y * y + z * z <= most * most;
	};
	for (const auto& [id, e] : impl_->entries) {
		if (!impl_->world.is_valid(e.handle)) {
			continue;
		}
		if (!only.empty() && !listed(only, id)) {
			continue;
		}
		if (geometry.only_near && only.empty() && !near_eye(e) && !listed(detailed, id)) {
			continue;
		}
		if (e.body.type == BodyType::Static && !options.include_static) {
			continue;
		}
		DebugCategory body_category = DebugCategory::Static;
		if (e.body.type == BodyType::Kinematic) {
			body_category = DebugCategory::Kinematic;
		} else if (e.body.type == BodyType::Dynamic) {
			body_category = impl_->world.is_awake(e.handle).value() ? DebugCategory::DynamicAwake : DebugCategory::DynamicAsleep;
		}
		const Pose pose = impl_->world.body_pose(e.handle).value();
		for (const Collider& collider : e.built) {
			if (collider.is_sensor && !options.include_sensors) {
				continue;
			}
			const auto* mesh = std::get_if<MeshShape>(&collider.shape);
			const auto* hull = std::get_if<HullShape>(&collider.shape);
			if (options.model_shapes_only && !mesh && !hull) {
				continue;
			}
			const LineSink sink{geometry.lines, pose, id, collider.is_sensor ? DebugCategory::Sensor : body_category};
			// A selected mesh or hull edge by edge (a hull by its model's triangles, which its hull wraps).
			if ((mesh || hull) && listed(detailed, id)) {
				const std::size_t before = geometry.lines.size();
				const bool whole = mesh ? emit_triangles(sink, mesh->data.get(), mesh->local_pose, mesh->scale, budget)
										: emit_triangles(sink, hull->data.get(), hull->local_pose, hull->scale, budget);
				if (whole) {
					continue;
				}
				geometry.lines.resize(before); // Too many to draw: its box instead.
			}
			std::visit([&](const auto& shape) { emit(sink, shape, segments); }, collider.shape);
		}
	}
	for (const auto& [id, set] : impl_->sets) {
		const auto* mesh = std::get_if<MeshShape>(&set.piece.shape);
		const auto* hull = std::get_if<HullShape>(&set.piece.shape);
		if (set.tiles.empty() || (!only.empty() && !listed(only, id)) || !options.include_static || (options.model_shapes_only && !mesh && !hull)) {
			continue;
		}
		const bool edges = (mesh || hull) && listed(detailed, id);
		const float reach = reach_of(set.piece.shape);
		for (const auto& tile : set.tiles) {
			for (const PlacedPiece& piece : tile.pieces) {
				if (!piece.built) {
					continue;
				}
				const Pose pose = compose(set.frame.pose, piece.pose);
				if (geometry.only_near) {
					const Vec3 d = sub(pose.position, options.eye);
					const float most = options.near_distance + reach * std::max({std::abs(piece.scale.x), piece.scale.y, piece.scale.z});
					if (d.x * d.x + d.y * d.y + d.z * d.z > most * most) {
						continue;
					}
				}
				const LineSink sink{geometry.lines, pose, id, DebugCategory::Static};
				if (edges) {
					const std::size_t before = geometry.lines.size();
					if (emit_triangles(sink, (mesh ? mesh->data : hull->data).get(), Pose{}, piece.scale, budget)) {
						continue;
					}
					geometry.lines.resize(before);
				}
				std::visit([&](const auto& shape) { emit(sink, shape, segments); }, scaled_piece(set.piece, piece.scale).shape);
			}
		}
	}
	if (!options.only.empty()) {
		return geometry;
	}
	for (const auto& [ragdoll_id, ragdoll] : impl_->ragdolls) {
		(void)ragdoll_id;
		for (const auto& part : ragdoll.parts) {
			const Pose pose = impl_->world.body_pose(part.body).value();
			for (const CapsuleShape& capsule : part.shapes) {
				append_shape_lines(geometry.lines, capsule, pose, ragdoll.owner, DebugCategory::Ragdoll, segments);
			}
		}
	}
	for (const auto& piece : impl_->pieces) {
		const auto category = impl_->world.is_awake(piece.body).value() ? DebugCategory::DynamicAwake : DebugCategory::DynamicAsleep;
		append_shape_lines(geometry.lines, piece.built.shape, impl_->world.body_pose(piece.body).value(), 0, category, segments);
	}
	return geometry;
}

void append_shape_lines(std::vector<DebugLine>& lines, const ShapeDesc& shape, const Pose& pose, EntityId entity,
	DebugCategory category, int circle_segments)
{
	const LineSink sink{lines, pose, entity, category};
	const int segments = std::clamp(circle_segments, 4, 256);
	std::visit([&](const auto& s) { emit(sink, s, segments); }, shape);
}

} // namespace engine::physics
