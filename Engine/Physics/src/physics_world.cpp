#include "engine/physics/physics_world.h"

#include <box3d/box3d.h>
#include <box3d/collision.h>
#include <box3d/constants.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace engine::physics {

std::shared_ptr<const TriangleSoup> make_triangle_soup(std::vector<Vec3> points, std::vector<std::uint32_t> indices)
{
	auto soup = std::make_shared<TriangleSoup>();
	soup->points = std::move(points);
	soup->indices = std::move(indices);
	if (!soup->points.empty()) {
		soup->bounds_min = soup->bounds_max = soup->points.front();
		for (const Vec3 p : soup->points) {
			soup->bounds_min = {std::min(soup->bounds_min.x, p.x), std::min(soup->bounds_min.y, p.y), std::min(soup->bounds_min.z, p.z)};
			soup->bounds_max = {std::max(soup->bounds_max.x, p.x), std::max(soup->bounds_max.y, p.y), std::max(soup->bounds_max.z, p.z)};
		}
	}
	return soup;
}

namespace {

constexpr int max_sub_steps = 64;

// Box3D's log lines go to stdout as its own default does, except on a thread that is making a hull: those are kept, as
// a hull it refuses is tried again with fewer corners and only the last refusal matters.
thread_local std::string* kept_box3d_line = nullptr;

void box3d_log(const char* message)
{
	if (kept_box3d_line) {
		*kept_box3d_line = message;
		return;
	}
	std::printf("Box3D: %s\n", message);
}

std::once_flag box3d_log_set;

// The convex hull of the points for Box3D, which takes at most B3_MAX_HULL_EDGES edges (256 half-edges). Up to 64
// corners first, as always; a hull of so many can have more edges than that (a round bottle: 366 half-edges), so then
// fewer corners: at 44 any hull fits (Euler: at most 3 * 44 - 6 = 126 edges), and fewer still for points it refuses
// for another reason. Null, with Box3D's last reason in `refused`, when none works.
b3HullData* make_hull(const std::vector<b3Vec3>& points, std::string& refused)
{
	kept_box3d_line = &refused;
	b3HullData* data = nullptr;
	for (const int corners : {64, 44, 32, 16}) {
		refused.clear();
		data = b3CreateHull(points.data(), static_cast<int>(points.size()), corners);
		if (data) {
			break;
		}
	}
	kept_box3d_line = nullptr;
	return data;
}

b3Vec3 to_b3(Vec3 v) noexcept
{
	return b3Vec3{v.x, v.y, v.z};
}

b3Quat to_b3(Quat q) noexcept
{
	return b3Quat{b3Vec3{q.x, q.y, q.z}, q.w};
}

Vec3 from_b3(b3Vec3 v) noexcept
{
	return Vec3{v.x, v.y, v.z};
}

Quat from_b3(b3Quat q) noexcept
{
	return Quat{q.v.x, q.v.y, q.v.z, q.s};
}

Pose from_b3(b3WorldTransform t) noexcept
{
	return Pose{from_b3(b3ToVec3(t.p)), from_b3(t.q)};
}

b3WorldTransform to_b3_world(const Pose& pose) noexcept
{
	return b3WorldTransform{b3ToPos(to_b3(pose.position)), to_b3(pose.rotation)};
}

bool is_finite(float f) noexcept
{
	return std::isfinite(f);
}

bool is_finite(Vec3 v) noexcept
{
	return is_finite(v.x) && is_finite(v.y) && is_finite(v.z);
}

bool is_finite_non_negative(float f) noexcept
{
	return is_finite(f) && f >= 0.0f;
}

bool is_finite_positive(float f) noexcept
{
	return is_finite(f) && f > 0.0f;
}

// Box3D asserts on non-unit quaternions; accept any non-degenerate input and normalize it.
bool normalized(Quat q, Quat& out) noexcept
{
	if (!is_finite(q.x) || !is_finite(q.y) || !is_finite(q.z) || !is_finite(q.w)) {
		return false;
	}
	const float length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
	if (length < 1.0e-6f) {
		return false;
	}
	out = Quat{q.x / length, q.y / length, q.z / length, q.w / length};
	return true;
}

std::uint64_t encode(std::int32_t index1, std::uint16_t world0, std::uint16_t generation) noexcept
{
	return static_cast<std::uint64_t>(static_cast<std::uint32_t>(index1)) |
		(static_cast<std::uint64_t>(world0) << 32) | (static_cast<std::uint64_t>(generation) << 48);
}

BodyHandle encode(b3BodyId id) noexcept
{
	return BodyHandle{B3_IS_NULL(id) ? 0 : encode(id.index1, id.world0, id.generation)};
}

ColliderHandle encode(b3ShapeId id) noexcept
{
	return ColliderHandle{B3_IS_NULL(id) ? 0 : encode(id.index1, id.world0, id.generation)};
}

b3BodyId decode(BodyHandle handle) noexcept
{
	return b3BodyId{static_cast<std::int32_t>(handle.value & 0xffff'ffffu), static_cast<std::uint16_t>(handle.value >> 32),
		static_cast<std::uint16_t>(handle.value >> 48)};
}

b3ShapeId decode(ColliderHandle handle) noexcept
{
	return b3ShapeId{static_cast<std::int32_t>(handle.value & 0xffff'ffffu), static_cast<std::uint16_t>(handle.value >> 32),
		static_cast<std::uint16_t>(handle.value >> 48)};
}

JointHandle encode(b3JointId id) noexcept
{
	return JointHandle{B3_IS_NULL(id) ? 0 : encode(id.index1, id.world0, id.generation)};
}

b3JointId decode(JointHandle handle) noexcept
{
	return b3JointId{static_cast<std::int32_t>(handle.value & 0xffff'ffffu), static_cast<std::uint16_t>(handle.value >> 32),
		static_cast<std::uint16_t>(handle.value >> 48)};
}

// Box3D's own bounds for twist and hinge limits.
constexpr float max_twist = 0.99f * 3.14159265f;
constexpr float max_cone = 3.14159265f;

bool valid_frame(const Pose& frame) noexcept
{
	Quat q;
	return is_finite(frame.position) && normalized(frame.rotation, q);
}

b3Transform to_b3_local(const Pose& frame) noexcept
{
	Quat q;
	normalized(frame.rotation, q);
	return b3Transform{to_b3(frame.position), to_b3(q)};
}

b3BodyType to_b3(BodyType type) noexcept
{
	switch (type) {
	case BodyType::Static:
		return b3_staticBody;
	case BodyType::Kinematic:
		return b3_kinematicBody;
	case BodyType::Dynamic:
		break;
	}
	return b3_dynamicBody;
}

bool valid_config(const WorldConfig& config) noexcept
{
	return is_finite(config.gravity) && config.fixed_timestep.count() > 0 && config.sub_steps >= 1 &&
		config.sub_steps <= max_sub_steps && config.worker_count >= 1 && config.max_steps_per_advance >= 1;
}

struct ShapeValidator {
	bool operator()(const SphereShape& s) const noexcept { return is_finite_positive(s.radius) && is_finite(s.center); }

	bool operator()(const BoxShape& b) const noexcept
	{
		Quat q;
		return is_finite_positive(b.half_extents.x) && is_finite_positive(b.half_extents.y) &&
			is_finite_positive(b.half_extents.z) && is_finite(b.local_pose.position) && normalized(b.local_pose.rotation, q);
	}

	bool operator()(const CapsuleShape& c) const noexcept
	{
		return is_finite_positive(c.radius) && is_finite(c.point_a) && is_finite(c.point_b);
	}

	// How a mesh or hull is placed, without its points. Milestone 10: a mesh is never mirrored (its faces would turn
	// inside out); a hull may be.
	static bool nonzero(float v) noexcept { return is_finite(v) && std::abs(v) > 1.0e-6f; }
	static bool placement(const MeshShape& m) noexcept
	{
		const auto larger = [](float v) { return v > 0.0f && nonzero(v); };
		return m.data && valid_frame(m.local_pose) && larger(m.scale.x) && larger(m.scale.y) && larger(m.scale.z);
	}
	static bool placement(const HullShape& h) noexcept
	{
		return h.data && valid_frame(h.local_pose) && nonzero(h.scale.x) && nonzero(h.scale.y) && nonzero(h.scale.z);
	}

	bool operator()(const MeshShape& m) const noexcept
	{
		if (!placement(m)) {
			return false;
		}
		const auto& soup = *m.data;
		if (soup.points.size() < 3 || soup.points.size() > max_soup_points || soup.indices.size() < 3 || soup.indices.size() % 3 != 0 ||
			soup.indices.size() / 3 > max_soup_triangles) {
			return false;
		}
		return std::all_of(soup.indices.begin(), soup.indices.end(), [&](std::uint32_t i) { return i < soup.points.size(); }) &&
			std::all_of(soup.points.begin(), soup.points.end(), [](Vec3 p) { return is_finite(p); });
	}

	bool operator()(const HullShape& h) const noexcept
	{
		if (!placement(h)) {
			return false;
		}
		const auto& points = h.data->points;
		return points.size() >= 4 && points.size() <= max_soup_points && std::all_of(points.begin(), points.end(), [](Vec3 p) { return is_finite(p); });
	}
};

bool valid_material(const ColliderDesc& desc) noexcept
{
	return is_finite_non_negative(desc.density) && is_finite_non_negative(desc.friction) && is_finite_non_negative(desc.restitution);
}

// A point of a mesh or hull as its collider places it in the body: rotated and moved by the local pose, then scaled.
b3Vec3 placed(Vec3 p, const Pose& pose, Quat rotation, Vec3 scale) noexcept
{
	const b3Vec3 turned = b3RotateVector(to_b3(rotation), to_b3(p));
	return b3Vec3{(turned.x + pose.position.x) * scale.x, (turned.y + pose.position.y) * scale.y, (turned.z + pose.position.z) * scale.z};
}

// Box3D takes any scale below 0.01 for 0.01, so a model in millimetres would collide ten times too large. This much of a
// scale goes into the points a hull or mesh is made from, and Box3D is given the rest: 1 for ordinary scales, else a power
// of 1/64, so the pieces of a set, each with a scale of its own, still share a few shapes.
Vec3 baked_part(Vec3 scale) noexcept
{
	const auto of = [](float v) {
		float baked = 1.0f;
		while (std::abs(v) < 0.01f * baked && baked > 1.0e-9f) {
			baked /= 64.0f;
		}
		return baked;
	};
	return {of(scale.x), of(scale.y), of(scale.z)};
}

// Marks a shape made with ColliderDesc::ignore_dynamic; only its address matters.
const char ignore_dynamic_mark = 0;

bool ignores_dynamic(b3ShapeId shape) noexcept
{
	return b3Shape_GetUserData(shape) == &ignore_dynamic_mark;
}

// Box3D asks this only for pairs where a shape has custom filtering, which only ignore_dynamic shapes have.
bool custom_filter(b3ShapeId a, b3ShapeId b, void*)
{
	if (b3Shape_IsSensor(a) || b3Shape_IsSensor(b)) {
		return true;
	}
	const bool a_dynamic = b3Body_GetType(b3Shape_GetBody(a)) == b3_dynamicBody;
	const bool b_dynamic = b3Body_GetType(b3Shape_GetBody(b)) == b3_dynamicBody;
	return !((ignores_dynamic(a) && b_dynamic) || (ignores_dynamic(b) && a_dynamic));
}

} // namespace

const char* to_string(PhysicsError error) noexcept
{
	switch (error) {
	case PhysicsError::None:
		return "none";
	case PhysicsError::InvalidConfig:
		return "invalid world config";
	case PhysicsError::WorldLimitReached:
		return "physics world limit reached";
	case PhysicsError::InvalidWorld:
		return "invalid physics world";
	case PhysicsError::InvalidBody:
		return "invalid body";
	case PhysicsError::InvalidCollider:
		return "invalid collider";
	case PhysicsError::InvalidArgument:
		return "invalid argument";
	case PhysicsError::InvalidJoint:
		return "invalid joint";
	}
	return "unknown physics error";
}

struct PhysicsWorld::Impl {
	b3WorldId world = b3_nullWorldId;
	WorldConfig config;
	float fixed_dt = 0.0f;
	std::chrono::nanoseconds accumulator{0};
	std::uint64_t step_count = 0;
	// Why the last add_collider refused its shape, when there is more to say than its error code.
	std::string refusal;

	// Indexed by b3BodyId::index1; Box3D reuses slots, create_body overwrites.
	std::vector<std::uint64_t> body_keys;

	std::vector<BodyMoved> moved;
	std::unordered_map<std::uint64_t, std::size_t> moved_slots;
	std::vector<ContactBegin> contact_begins;
	std::vector<ContactEnd> contact_ends;
	std::vector<ContactHit> contact_hits;
	std::vector<SensorOverlap> sensor_begins;
	std::vector<SensorOverlap> sensor_ends;

	// Triangle meshes built for mesh colliders (Milestone 10). Box3D's shapes point into them, so each lives while a
	// shape uses it; one per soup, pose and baked_part, as many colliders can share a model. Each counts its shapes (Milestone 12)
	// and is freed with the last of them, so a world that lives long (the editor's) and rebuilds its bodies keeps only
	// what is in use, the soups it held can be freed by their owner, and destroying a body costs its own shapes.
	struct BuiltMesh {
		std::shared_ptr<const TriangleSoup> soup;
		Pose pose;
		Vec3 baked;
		std::size_t users = 0;
	};
	std::unordered_map<const b3MeshData*, BuiltMesh> meshes;
	std::unordered_multimap<const TriangleSoup*, b3MeshData*> meshes_of; // The same meshes by model.
	bool keep_meshes = false;                 // PhysicsWorld::keep_meshes...
	std::vector<const b3MeshData*> maybe_unused; // ...and what lost its last shape meanwhile.
	std::uint64_t meshes_made = 0;

	// Convex hulls made for hull colliders (Milestone 12), one per soup, pose and scale: quickhull is what a hull collider
	// costs, and many colliders share a model. Box3D's shapes keep copies of their own, so these are only for the next
	// collider: the max_hulls made last are kept, and none keeps its soup alive.
	struct HullKey {
		const TriangleSoup* soup = nullptr;
		Pose pose;
		Vec3 scale;
		friend bool operator==(const HullKey&, const HullKey&) = default;
	};
	struct HullKeyHash {
		std::size_t operator()(const HullKey& key) const noexcept
		{
			std::size_t h = std::hash<const void*>{}(key.soup);
			for (const float v : {key.pose.position.x, key.pose.position.y, key.pose.position.z, key.pose.rotation.x, key.pose.rotation.y,
					 key.pose.rotation.z, key.pose.rotation.w, key.scale.x, key.scale.y, key.scale.z}) {
				h = h * 1000003u ^ std::hash<float>{}(v);
			}
			return h;
		}
	};
	struct HullFree {
		void operator()(b3HullData* data) const noexcept { b3DestroyHull(data); }
	};
	struct BuiltHull {
		std::weak_ptr<const TriangleSoup> soup; // A freed soup's address can come back for another one.
		std::unique_ptr<b3HullData, HullFree> data; // Null: Box3D refuses these points...
		std::string refused;                        // ...for this reason.
	};
	static constexpr std::size_t max_hulls = 1024;
	std::unordered_map<HullKey, BuiltHull, HullKeyHash> hulls;
	std::deque<HullKey> hull_order; // The same hulls, the oldest first.
	std::uint64_t hulls_made = 0;
	int bodies = 0;

	~Impl()
	{
		if (b3World_IsValid(world)) {
			b3DestroyWorld(world);
		}
		for (const auto& [soup, data] : meshes_of) {
			(void)soup;
			b3DestroyMesh(data);
		}
	}

	// Frees a mesh no shape uses.
	void free_if_unused(const b3MeshData* data)
	{
		const auto mesh = meshes.find(data);
		if (mesh == meshes.end() || mesh->second.users > 0) {
			return;
		}
		if (keep_meshes) {
			maybe_unused.push_back(data);
			return;
		}
		const auto [first, last] = meshes_of.equal_range(mesh->second.soup.get());
		const auto entry = std::find_if(first, last, [&](const auto& of) { return of.second == data; });
		b3MeshData* const owned = entry->second;
		meshes_of.erase(entry);
		meshes.erase(mesh);
		b3DestroyMesh(owned);
	}

	// The built mesh a live shape points into; null for the other shapes.
	static const b3MeshData* mesh_of(b3ShapeId shape) { return b3Shape_GetType(shape) == b3_meshShape ? b3Shape_GetMesh(shape).data : nullptr; }

	// A shape that pointed into the mesh is gone.
	void release_mesh(const b3MeshData* data)
	{
		if (const auto mesh = meshes.find(data); mesh != meshes.end()) {
			--mesh->second.users;
			free_if_unused(data);
		}
	}

	b3MeshData* mesh_for(const MeshShape& shape, Vec3 baked)
	{
		const auto [first, last] = meshes_of.equal_range(shape.data.get());
		for (auto it = first; it != last; ++it) {
			if (const auto& built = meshes.at(it->second); built.pose == shape.local_pose && built.baked == baked) {
				return it->second;
			}
		}
		Quat rotation;
		normalized(shape.local_pose.rotation, rotation);
		const auto& soup = *shape.data;
		std::vector<b3Vec3> points(soup.points.size());
		for (std::size_t i = 0; i < points.size(); ++i) {
			points[i] = placed(soup.points[i], shape.local_pose, rotation, baked);
		}
		std::vector<int32_t> indices(soup.indices.begin(), soup.indices.end());
		b3MeshDef def{};
		def.vertices = points.data();
		def.indices = indices.data();
		def.vertexCount = static_cast<int>(points.size());
		def.triangleCount = static_cast<int>(indices.size() / 3);
		// Models split corners by normal and texture: welded back together, the triangles know their neighbours, so a
		// character slides over the edges between them.
		def.weldVertices = true;
		def.weldTolerance = 0.0005f;
		def.identifyEdges = true;
		b3MeshData* data = b3CreateMesh(&def, nullptr, 0);
		if (!data) {
			return nullptr;
		}
		++meshes_made;
		meshes.emplace(data, BuiltMesh{shape.data, shape.local_pose, baked, 0});
		meshes_of.emplace(shape.data.get(), data);
		return data;
	}

	// The kept hull of a shape whose soup is still the one it was made from.
	const BuiltHull* kept_hull(const HullShape& shape) const
	{
		const auto kept = hulls.find(HullKey{shape.data.get(), shape.local_pose, shape.scale});
		return kept != hulls.end() && kept->second.soup.lock() == shape.data ? &kept->second : nullptr;
	}

	// The hull of the shape's points, placed and scaled first, so a mirrored or squashed hull is still convex.
	const BuiltHull& hull_for(const HullShape& shape)
	{
		if (const auto* kept = kept_hull(shape)) {
			return *kept;
		}
		Quat rotation;
		normalized(shape.local_pose.rotation, rotation);
		const auto& source = shape.data->points;
		std::vector<b3Vec3> points(source.size());
		for (std::size_t i = 0; i < points.size(); ++i) {
			points[i] = placed(source[i], shape.local_pose, rotation, shape.scale);
		}
		BuiltHull built{shape.data, nullptr, {}};
		built.data.reset(make_hull(points, built.refused));
		++hulls_made;
		const HullKey key{shape.data.get(), shape.local_pose, shape.scale};
		const auto [entry, added] = hulls.insert_or_assign(key, std::move(built));
		if (added) {
			hull_order.push_back(key);
			if (hull_order.size() > max_hulls) {
				hulls.erase(hull_order.front());
				hull_order.pop_front();
			}
		}
		return entry->second;
	}

	// Said through last_refusal(), not on stdout: a headless run's state can be on stdout.
	void refuse_hull(const BuiltHull& hull)
	{
		refusal = "Box3D cannot make a convex hull of its model's points, even with 16 corners";
		if (!hull.refused.empty()) {
			refusal += " (Box3D: " + hull.refused + ")";
		}
	}

	// is_valid(), without going through a mesh or hull's points again when one was made from them before.
	bool accepts(const ColliderDesc& desc) const
	{
		if (const auto* mesh = std::get_if<MeshShape>(&desc.shape); mesh && mesh->data && meshes_of.contains(mesh->data.get())) {
			return ShapeValidator::placement(*mesh) && valid_material(desc);
		}
		if (const auto* hull = std::get_if<HullShape>(&desc.shape); hull && hull->data && kept_hull(*hull)) {
			return ShapeValidator::placement(*hull) && valid_material(desc);
		}
		return physics::is_valid(desc);
	}

	bool owns(b3BodyId id) const noexcept
	{
		return id.index1 != 0 && id.world0 + 1 == world.index1 && b3Body_IsValid(id);
	}

	bool owns(b3ShapeId id) const noexcept
	{
		return id.index1 != 0 && id.world0 + 1 == world.index1 && b3Shape_IsValid(id);
	}

	bool owns(b3JointId id) const noexcept
	{
		return id.index1 != 0 && id.world0 + 1 == world.index1 && b3Joint_IsValid(id);
	}

	std::uint64_t key_of(b3BodyId id) const noexcept
	{
		const auto index = static_cast<std::size_t>(id.index1);
		return index < body_keys.size() ? body_keys[index] : 0;
	}

	// Resolves the owning body of a shape that may already be destroyed.
	void resolve(b3ShapeId shape, BodyHandle& body, std::uint64_t& key) const noexcept
	{
		if (owns(shape)) {
			const b3BodyId body_id = b3Shape_GetBody(shape);
			body = encode(body_id);
			key = key_of(body_id);
		}
	}

	void clear_events() noexcept
	{
		moved.clear();
		moved_slots.clear();
		contact_begins.clear();
		contact_ends.clear();
		contact_hits.clear();
		sensor_begins.clear();
		sensor_ends.clear();
	}

	void step_once()
	{
		b3World_Step(world, fixed_dt, config.sub_steps);
		++step_count;
		collect_events();
	}

	void collect_events()
	{
		const b3BodyEvents body_events = b3World_GetBodyEvents(world);
		for (int i = 0; i < body_events.moveCount; ++i) {
			const b3BodyMoveEvent& e = body_events.moveEvents[i];
			const BodyHandle handle = encode(e.bodyId);
			const BodyMoved record{handle, key_of(e.bodyId), from_b3(e.transform), e.fellAsleep};
			const auto [it, inserted] = moved_slots.try_emplace(handle.value, moved.size());
			if (inserted) {
				moved.push_back(record);
			} else {
				moved[it->second] = record;
			}
		}

		const b3ContactEvents contacts = b3World_GetContactEvents(world);
		for (int i = 0; i < contacts.beginCount; ++i) {
			const b3ContactBeginTouchEvent& e = contacts.beginEvents[i];
			ContactBegin record{encode(e.shapeIdA), encode(e.shapeIdB), {}, {}, 0, 0};
			resolve(e.shapeIdA, record.body_a, record.user_key_a);
			resolve(e.shapeIdB, record.body_b, record.user_key_b);
			contact_begins.push_back(record);
		}
		for (int i = 0; i < contacts.endCount; ++i) {
			const b3ContactEndTouchEvent& e = contacts.endEvents[i];
			ContactEnd record{encode(e.shapeIdA), encode(e.shapeIdB), {}, {}, 0, 0};
			resolve(e.shapeIdA, record.body_a, record.user_key_a);
			resolve(e.shapeIdB, record.body_b, record.user_key_b);
			contact_ends.push_back(record);
		}
		for (int i = 0; i < contacts.hitCount; ++i) {
			const b3ContactHitEvent& e = contacts.hitEvents[i];
			ContactHit record{encode(e.shapeIdA), encode(e.shapeIdB), {}, {}, 0, 0, from_b3(b3ToVec3(e.point)),
				from_b3(e.normal), e.approachSpeed};
			resolve(e.shapeIdA, record.body_a, record.user_key_a);
			resolve(e.shapeIdB, record.body_b, record.user_key_b);
			contact_hits.push_back(record);
		}

		const b3SensorEvents sensors = b3World_GetSensorEvents(world);
		for (int i = 0; i < sensors.beginCount; ++i) {
			const b3SensorBeginTouchEvent& e = sensors.beginEvents[i];
			SensorOverlap record{encode(e.sensorShapeId), encode(e.visitorShapeId), {}, {}, 0, 0};
			resolve(e.sensorShapeId, record.sensor_body, record.sensor_user_key);
			resolve(e.visitorShapeId, record.visitor_body, record.visitor_user_key);
			sensor_begins.push_back(record);
		}
		for (int i = 0; i < sensors.endCount; ++i) {
			const b3SensorEndTouchEvent& e = sensors.endEvents[i];
			SensorOverlap record{encode(e.sensorShapeId), encode(e.visitorShapeId), {}, {}, 0, 0};
			resolve(e.sensorShapeId, record.sensor_body, record.sensor_user_key);
			resolve(e.visitorShapeId, record.visitor_body, record.visitor_user_key);
			sensor_ends.push_back(record);
		}
	}
};

PhysicsResult<PhysicsWorld> PhysicsWorld::create(const WorldConfig& config)
{
	if (!valid_config(config)) {
		return PhysicsError::InvalidConfig;
	}
	// b3GetMaxWorldCount() is a high-water mark, not a capacity; Box3D asserts past B3_MAX_WORLDS.
	if (b3GetWorldCount() >= B3_MAX_WORLDS) {
		return PhysicsError::WorldLimitReached;
	}

	std::call_once(box3d_log_set, [] { b3SetLogFcn(&box3d_log); });
	b3WorldDef def = b3DefaultWorldDef();
	def.gravity = to_b3(config.gravity);
	def.enableSleep = config.enable_sleep;
	def.enableContinuous = config.enable_continuous;
	def.workerCount = static_cast<std::uint32_t>(config.worker_count);

	auto impl = std::make_unique<Impl>();
	impl->world = b3CreateWorld(&def);
	if (!b3World_IsValid(impl->world)) {
		return PhysicsError::WorldLimitReached;
	}
	b3World_SetCustomFilterCallback(impl->world, &custom_filter, nullptr);
	impl->config = config;
	impl->fixed_dt = static_cast<float>(std::chrono::duration<double>(config.fixed_timestep).count());
	return PhysicsWorld(std::move(impl));
}

PhysicsWorld::PhysicsWorld() noexcept = default;
PhysicsWorld::PhysicsWorld(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
PhysicsWorld::~PhysicsWorld() = default;
PhysicsWorld::PhysicsWorld(PhysicsWorld&& other) noexcept = default;
PhysicsWorld& PhysicsWorld::operator=(PhysicsWorld&& other) noexcept = default;

bool PhysicsWorld::valid() const noexcept
{
	return impl_ != nullptr && b3World_IsValid(impl_->world);
}

const WorldConfig& PhysicsWorld::config() const noexcept
{
	static const WorldConfig empty{};
	return impl_ ? impl_->config : empty;
}

void PhysicsWorld::reset() noexcept
{
	impl_.reset();
}

PhysicsError PhysicsWorld::step()
{
	if (!valid()) {
		return PhysicsError::InvalidWorld;
	}
	impl_->clear_events();
	impl_->step_once();
	return PhysicsError::None;
}

AdvanceReport PhysicsWorld::advance(std::chrono::nanoseconds elapsed)
{
	AdvanceReport report;
	if (!valid()) {
		return report;
	}
	impl_->clear_events();

	const std::chrono::nanoseconds tick = impl_->config.fixed_timestep;
	if (elapsed.count() > 0) {
		impl_->accumulator += elapsed;
	}

	std::int64_t due = impl_->accumulator / tick;
	if (due > impl_->config.max_steps_per_advance) {
		const std::int64_t excess = due - impl_->config.max_steps_per_advance;
		report.dropped = tick * excess;
		impl_->accumulator -= report.dropped;
		due = impl_->config.max_steps_per_advance;
	}

	for (std::int64_t i = 0; i < due; ++i) {
		impl_->step_once();
		impl_->accumulator -= tick;
	}
	report.steps = static_cast<int>(due);
	report.interpolation_alpha = static_cast<float>(
		static_cast<double>(impl_->accumulator.count()) / static_cast<double>(tick.count()));
	return report;
}

PhysicsResult<BodyHandle> PhysicsWorld::create_body(const BodyDesc& desc)
{
	if (!valid()) {
		return PhysicsError::InvalidWorld;
	}
	Quat rotation;
	if (!is_finite(desc.pose.position) || !normalized(desc.pose.rotation, rotation) || !is_finite(desc.linear_velocity) ||
		!is_finite(desc.angular_velocity) || !is_finite_non_negative(desc.linear_damping) ||
		!is_finite_non_negative(desc.angular_damping) || !is_finite(desc.gravity_scale)) {
		return PhysicsError::InvalidArgument;
	}

	b3BodyDef def = b3DefaultBodyDef();
	def.type = to_b3(desc.type);
	def.position = b3ToPos(to_b3(desc.pose.position));
	def.rotation = to_b3(rotation);
	def.linearVelocity = to_b3(desc.linear_velocity);
	def.angularVelocity = to_b3(desc.angular_velocity);
	def.linearDamping = desc.linear_damping;
	def.angularDamping = desc.angular_damping;
	def.gravityScale = desc.gravity_scale;
	def.enableSleep = desc.enable_sleep;
	def.isBullet = desc.is_bullet;
	def.motionLocks.angularX = desc.lock_rotation;
	def.motionLocks.angularY = desc.lock_rotation;
	def.motionLocks.angularZ = desc.lock_rotation;

	const b3BodyId id = b3CreateBody(impl_->world, &def);
	if (B3_IS_NULL(id)) {
		return PhysicsError::InvalidWorld;
	}
	const auto index = static_cast<std::size_t>(id.index1);
	if (index >= impl_->body_keys.size()) {
		impl_->body_keys.resize(index + 1, 0);
	}
	impl_->body_keys[index] = desc.user_key;
	++impl_->bodies;
	return encode(id);
}

PhysicsError PhysicsWorld::destroy_body(BodyHandle body)
{
	if (!valid()) {
		return PhysicsError::InvalidWorld;
	}
	const b3BodyId id = decode(body);
	if (!impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	impl_->body_keys[static_cast<std::size_t>(id.index1)] = 0;
	std::vector<const b3MeshData*> used; // By its shapes, which go with it. Only a static body has any.
	if (!impl_->meshes.empty() && b3Body_GetType(id) == b3_staticBody) {
		std::vector<b3ShapeId> shapes(static_cast<std::size_t>(b3Body_GetShapeCount(id)));
		b3Body_GetShapes(id, shapes.data(), static_cast<int>(shapes.size()));
		for (const b3ShapeId shape : shapes) {
			if (const auto* mesh = Impl::mesh_of(shape)) {
				used.push_back(mesh);
			}
		}
	}
	b3DestroyBody(id);
	--impl_->bodies;
	for (const auto* mesh : used) {
		impl_->release_mesh(mesh);
	}
	return PhysicsError::None;
}

bool PhysicsWorld::is_valid(BodyHandle body) const noexcept
{
	return valid() && impl_->owns(decode(body));
}

PhysicsError PhysicsWorld::set_body_enabled(BodyHandle body, bool enabled)
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	if (b3Body_IsEnabled(id) != enabled) {
		if (enabled) {
			b3Body_Enable(id);
		} else {
			b3Body_Disable(id);
		}
	}
	return PhysicsError::None;
}

PhysicsResult<bool> PhysicsWorld::is_enabled(BodyHandle body) const
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	return b3Body_IsEnabled(id);
}

PhysicsResult<JointHandle> PhysicsWorld::create_joint(const JointDesc& desc)
{
	if (!valid()) {
		return PhysicsError::InvalidWorld;
	}
	const b3BodyId a = decode(desc.body_a);
	const b3BodyId b = decode(desc.body_b);
	if (!impl_->owns(a) || !impl_->owns(b)) {
		return PhysicsError::InvalidBody;
	}
	if (desc.body_a == desc.body_b || !physics::is_valid(desc)) {
		return PhysicsError::InvalidArgument;
	}

	const auto base = [&](b3JointDef& def) {
		def.bodyIdA = a;
		def.bodyIdB = b;
		def.localFrameA = to_b3_local(desc.frame_a);
		def.localFrameB = to_b3_local(desc.frame_b);
		def.collideConnected = desc.collide_connected;
	};
	b3JointId id = b3_nullJointId;
	switch (desc.type) {
	case JointType::Spherical: {
		b3SphericalJointDef def = b3DefaultSphericalJointDef();
		base(def.base);
		def.enableConeLimit = desc.limit_cone;
		def.coneAngle = desc.cone;
		def.enableTwistLimit = desc.limit_twist;
		def.lowerTwistAngle = desc.twist_lower;
		def.upperTwistAngle = desc.twist_upper;
		def.enableSpring = desc.spring_hertz > 0.0f;
		def.hertz = desc.spring_hertz;
		def.dampingRatio = desc.spring_damping;
		// A motor held at zero speed with a torque cap is joint friction.
		def.enableMotor = desc.friction_torque > 0.0f;
		def.maxMotorTorque = desc.friction_torque;
		def.motorVelocity = b3Vec3{0.0f, 0.0f, 0.0f};
		id = b3CreateSphericalJoint(impl_->world, &def);
		break;
	}
	case JointType::Revolute: {
		b3RevoluteJointDef def = b3DefaultRevoluteJointDef();
		base(def.base);
		def.enableLimit = desc.limit_twist;
		def.lowerAngle = desc.twist_lower;
		def.upperAngle = desc.twist_upper;
		def.enableSpring = desc.spring_hertz > 0.0f;
		def.hertz = desc.spring_hertz;
		def.dampingRatio = desc.spring_damping;
		def.enableMotor = desc.friction_torque > 0.0f;
		def.maxMotorTorque = desc.friction_torque;
		def.motorSpeed = 0.0f;
		id = b3CreateRevoluteJoint(impl_->world, &def);
		break;
	}
	case JointType::Filter: {
		b3FilterJointDef def = b3DefaultFilterJointDef();
		base(def.base);
		def.base.collideConnected = false;
		id = b3CreateFilterJoint(impl_->world, &def);
		break;
	}
	}
	if (B3_IS_NULL(id)) {
		return PhysicsError::InvalidArgument;
	}
	return encode(id);
}

PhysicsError PhysicsWorld::destroy_joint(JointHandle joint)
{
	if (!valid()) {
		return PhysicsError::InvalidWorld;
	}
	const b3JointId id = decode(joint);
	if (!impl_->owns(id)) {
		return PhysicsError::InvalidJoint;
	}
	b3DestroyJoint(id, true);
	return PhysicsError::None;
}

bool PhysicsWorld::is_valid(JointHandle joint) const noexcept
{
	return valid() && impl_->owns(decode(joint));
}

PhysicsResult<JointState> PhysicsWorld::joint_state(JointHandle joint) const
{
	const b3JointId id = decode(joint);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidJoint;
	}
	JointState state;
	switch (b3Joint_GetType(id)) {
	case b3_sphericalJoint:
		state.type = JointType::Spherical;
		state.cone = b3SphericalJoint_GetConeAngle(id);
		state.twist = b3SphericalJoint_GetTwistAngle(id);
		break;
	case b3_revoluteJoint:
		state.type = JointType::Revolute;
		state.twist = b3RevoluteJoint_GetAngle(id);
		break;
	default:
		state.type = JointType::Filter;
		return state;
	}
	state.linear_separation = b3Joint_GetLinearSeparation(id);
	state.angular_separation = b3Joint_GetAngularSeparation(id);
	return state;
}

namespace {

b3ShapeDef shape_def(const ColliderDesc& desc)
{
	b3ShapeDef def = b3DefaultShapeDef();
	def.density = desc.density;
	def.baseMaterial.friction = desc.friction;
	def.baseMaterial.restitution = desc.restitution;
	def.isSensor = desc.is_sensor;
	def.enableSensorEvents = desc.enable_sensor_events;
	def.enableContactEvents = desc.enable_contact_events;
	def.enableHitEvents = desc.enable_hit_events;
	def.filter.categoryBits = desc.filter.category_bits;
	def.filter.maskBits = desc.filter.mask_bits;
	def.filter.groupIndex = desc.filter.group;
	if (desc.ignore_dynamic) {
		def.enableCustomFiltering = true;
		def.userData = const_cast<char*>(&ignore_dynamic_mark);
	}
	return def;
}

} // namespace

PhysicsResult<ColliderHandle> PhysicsWorld::add_collider(BodyHandle body, const ColliderDesc& desc)
{
	if (!valid()) {
		return PhysicsError::InvalidWorld;
	}
	impl_->refusal.clear();
	const b3BodyId body_id = decode(body);
	if (!impl_->owns(body_id)) {
		return PhysicsError::InvalidBody;
	}
	if (!impl_->accepts(desc)) {
		return PhysicsError::InvalidArgument;
	}

	const b3ShapeDef def = shape_def(desc);
	b3ShapeId shape = b3_nullShapeId;
	if (const auto* sphere = std::get_if<SphereShape>(&desc.shape)) {
		const b3Sphere geometry{to_b3(sphere->center), sphere->radius};
		shape = b3CreateSphereShape(body_id, &def, &geometry);
	} else if (const auto* box = std::get_if<BoxShape>(&desc.shape)) {
		Quat rotation;
		normalized(box->local_pose.rotation, rotation);
		const b3Transform local{to_b3(box->local_pose.position), to_b3(rotation)};
		// b3BoxHull is self-contained; Box3D copies it into the shape, so a stack value is fine.
		const b3BoxHull hull = b3MakeTransformedBoxHull(box->half_extents.x, box->half_extents.y, box->half_extents.z, local);
		shape = b3CreateHullShape(body_id, &def, &hull.base);
	} else if (const auto* capsule = std::get_if<CapsuleShape>(&desc.shape)) {
		// Box3D degrades a capsule with coincident points into a sphere.
		const b3Capsule geometry{to_b3(capsule->point_a), to_b3(capsule->point_b), capsule->radius};
		shape = b3CreateCapsuleShape(body_id, &def, &geometry);
	} else if (const auto* mesh = std::get_if<MeshShape>(&desc.shape)) {
		// Box3D makes contacts for meshes on static bodies alone.
		if (b3Body_GetType(body_id) != b3_staticBody) {
			return PhysicsError::InvalidArgument;
		}
		const Vec3 baked = baked_part(mesh->scale);
		b3MeshData* built = impl_->mesh_for(*mesh, baked);
		if (!built) {
			return PhysicsError::InvalidArgument;
		}
		shape = b3CreateMeshShape(body_id, &def, built, b3Vec3{mesh->scale.x / baked.x, mesh->scale.y / baked.y, mesh->scale.z / baked.z});
		if (B3_IS_NULL(shape)) {
			impl_->free_if_unused(built);
		} else {
			++impl_->meshes.at(built).users;
		}
	} else if (const auto* hull = std::get_if<HullShape>(&desc.shape)) {
		const auto& built = impl_->hull_for(*hull);
		if (!built.data) {
			impl_->refuse_hull(built);
			return PhysicsError::InvalidArgument;
		}
		shape = b3CreateHullShape(body_id, &def, built.data.get()); // Box3D clones it.
	}

	if (B3_IS_NULL(shape)) {
		return PhysicsError::InvalidArgument;
	}
	return encode(shape);
}

PhysicsResult<ColliderHandle> PhysicsWorld::add_placed_hull(BodyHandle body, const ColliderDesc& desc, const Pose& pose, Vec3 scale)
{
	const auto* tiny = std::get_if<HullShape>(&desc.shape);
	if (const Vec3 baked = baked_part(scale); tiny && !(baked == Vec3{1.0f, 1.0f, 1.0f}) && ShapeValidator::placement(HullShape{tiny->data, pose, scale})) {
		ColliderDesc made = desc;
		Vec3& own = std::get<HullShape>(made.shape).scale;
		own = {own.x * baked.x, own.y * baked.y, own.z * baked.z};
		return add_placed_hull(body, made, pose, {scale.x / baked.x, scale.y / baked.y, scale.z / baked.z});
	}
	if (!valid()) {
		return PhysicsError::InvalidWorld;
	}
	impl_->refusal.clear();
	const b3BodyId body_id = decode(body);
	if (!impl_->owns(body_id)) {
		return PhysicsError::InvalidBody;
	}
	const auto* hull = std::get_if<HullShape>(&desc.shape);
	Quat rotation;
	if (!hull || !impl_->accepts(desc) || !ShapeValidator::placement(HullShape{hull->data, pose, scale}) || !normalized(pose.rotation, rotation)) {
		return PhysicsError::InvalidArgument;
	}
	const auto& built = impl_->hull_for(*hull);
	if (!built.data) {
		impl_->refuse_hull(built);
		return PhysicsError::InvalidArgument;
	}
	const b3ShapeDef def = shape_def(desc);
	const b3ShapeId shape = b3CreateTransformedHullShape(body_id, &def, built.data.get(), b3Transform{to_b3(pose.position), to_b3(rotation)}, to_b3(scale));
	if (B3_IS_NULL(shape)) {
		impl_->refusal = "Box3D cannot make its hull at this size";
		return PhysicsError::InvalidArgument;
	}
	return encode(shape);
}

std::uint64_t PhysicsWorld::hulls_made() const noexcept
{
	return impl_ ? impl_->hulls_made : 0;
}

void PhysicsWorld::keep_meshes(bool keep)
{
	if (!impl_) {
		return;
	}
	impl_->keep_meshes = keep;
	if (!keep) {
		for (const auto* mesh : std::exchange(impl_->maybe_unused, {})) {
			impl_->free_if_unused(mesh);
		}
	}
}

std::uint64_t PhysicsWorld::meshes_made() const noexcept
{
	return impl_ ? impl_->meshes_made : 0;
}

const std::string& PhysicsWorld::last_refusal() const noexcept
{
	static const std::string none;
	return impl_ ? impl_->refusal : none;
}

PhysicsError PhysicsWorld::destroy_collider(ColliderHandle collider)
{
	if (!valid()) {
		return PhysicsError::InvalidWorld;
	}
	const b3ShapeId id = decode(collider);
	if (!impl_->owns(id)) {
		return PhysicsError::InvalidCollider;
	}
	const auto* mesh = Impl::mesh_of(id);
	b3DestroyShape(id, true);
	impl_->release_mesh(mesh);
	return PhysicsError::None;
}

bool PhysicsWorld::is_valid(ColliderHandle collider) const noexcept
{
	return valid() && impl_->owns(decode(collider));
}

BodyHandle PhysicsWorld::collider_body(ColliderHandle collider) const noexcept
{
	const b3ShapeId id = decode(collider);
	if (!valid() || !impl_->owns(id)) {
		return {};
	}
	return encode(b3Shape_GetBody(id));
}

PhysicsResult<Pose> PhysicsWorld::body_pose(BodyHandle body) const
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	return from_b3(b3Body_GetTransform(id));
}

PhysicsError PhysicsWorld::set_body_pose(BodyHandle body, const Pose& pose)
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	Quat rotation;
	if (!is_finite(pose.position) || !normalized(pose.rotation, rotation)) {
		return PhysicsError::InvalidArgument;
	}
	b3Body_SetTransform(id, b3ToPos(to_b3(pose.position)), to_b3(rotation));
	return PhysicsError::None;
}

PhysicsError PhysicsWorld::move_kinematic(BodyHandle body, const Pose& target)
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	if (b3Body_GetType(id) != b3_kinematicBody) {
		return PhysicsError::InvalidArgument;
	}
	Pose normalized_target{target.position, {}};
	if (!is_finite(target.position) || !normalized(target.rotation, normalized_target.rotation)) {
		return PhysicsError::InvalidArgument;
	}
	b3Body_SetTargetTransform(id, to_b3_world(normalized_target), impl_->fixed_dt, true);
	return PhysicsError::None;
}

PhysicsResult<Vec3> PhysicsWorld::linear_velocity(BodyHandle body) const
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	return from_b3(b3Body_GetLinearVelocity(id));
}

PhysicsError PhysicsWorld::set_linear_velocity(BodyHandle body, Vec3 velocity)
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	if (!is_finite(velocity)) {
		return PhysicsError::InvalidArgument;
	}
	b3Body_SetLinearVelocity(id, to_b3(velocity));
	return PhysicsError::None;
}

PhysicsResult<Vec3> PhysicsWorld::angular_velocity(BodyHandle body) const
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	return from_b3(b3Body_GetAngularVelocity(id));
}

PhysicsError PhysicsWorld::set_angular_velocity(BodyHandle body, Vec3 velocity)
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	if (!is_finite(velocity)) {
		return PhysicsError::InvalidArgument;
	}
	b3Body_SetAngularVelocity(id, to_b3(velocity));
	return PhysicsError::None;
}

PhysicsError PhysicsWorld::apply_force(BodyHandle body, Vec3 force)
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	if (!is_finite(force)) {
		return PhysicsError::InvalidArgument;
	}
	b3Body_ApplyForceToCenter(id, to_b3(force), true);
	return PhysicsError::None;
}

PhysicsError PhysicsWorld::apply_linear_impulse(BodyHandle body, Vec3 impulse)
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	if (!is_finite(impulse)) {
		return PhysicsError::InvalidArgument;
	}
	b3Body_ApplyLinearImpulseToCenter(id, to_b3(impulse), true);
	return PhysicsError::None;
}

PhysicsError PhysicsWorld::apply_linear_impulse_at(BodyHandle body, Vec3 impulse, Vec3 world_point)
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	if (!is_finite(impulse) || !is_finite(world_point) || b3Body_GetType(id) != b3_dynamicBody) {
		return PhysicsError::InvalidArgument;
	}
	b3Body_ApplyLinearImpulse(id, to_b3(impulse), b3ToPos(to_b3(world_point)), true);
	return PhysicsError::None;
}

PhysicsError PhysicsWorld::apply_angular_impulse(BodyHandle body, Vec3 impulse)
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	if (!is_finite(impulse) || b3Body_GetType(id) != b3_dynamicBody) {
		return PhysicsError::InvalidArgument;
	}
	b3Body_ApplyAngularImpulse(id, to_b3(impulse), true);
	return PhysicsError::None;
}

namespace {

// The bodies a query skips: one by its handle, and all with a user key.
struct Ignored {
	const std::vector<std::uint64_t>* body_keys = nullptr; // Impl::body_keys.
	b3BodyId body = b3_nullBodyId;
	bool has_body = false;
	std::uint64_t user_key = 0;
	std::span<const std::uint64_t> user_keys;

	Ignored() = default;
	Ignored(const RayFilter& filter, const std::vector<std::uint64_t>& keys) noexcept
		: body_keys(&keys), body(decode(filter.ignore_body)), has_body(!filter.ignore_body.is_null()), user_key(filter.ignore_user_key),
		  user_keys(filter.ignore_user_keys)
	{
	}

	bool contains(b3ShapeId shape) const
	{
		if (!has_body && user_key == 0 && user_keys.empty()) {
			return false;
		}
		const b3BodyId id = b3Shape_GetBody(shape);
		if (has_body && id.index1 == body.index1 && id.world0 == body.world0 && id.generation == body.generation) {
			return true;
		}
		const auto index = static_cast<std::size_t>(id.index1);
		const std::uint64_t key = index < body_keys->size() ? (*body_keys)[index] : 0;
		return key != 0 && (key == user_key || std::find(user_keys.begin(), user_keys.end(), key) != user_keys.end());
	}
};

// b3World_CastRay reports every candidate; returning the fraction clips the ray there, -1 skips the shape.
struct ClosestRay {
	Ignored ignore;
	b3ShapeId shape = b3_nullShapeId;
	b3Pos point{};
	b3Vec3 normal{};
	float fraction = 1.0f;
	bool hit = false;

	static float report(b3ShapeId shape_id, b3Pos point, b3Vec3 normal, float fraction, std::uint64_t, int, int, void* context)
	{
		auto& self = *static_cast<ClosestRay*>(context);
		if (b3Shape_IsSensor(shape_id) || self.ignore.contains(shape_id)) {
			return -1.0f;
		}
		self.shape = shape_id;
		self.point = point;
		self.normal = normal;
		self.fraction = fraction;
		self.hit = true;
		return fraction;
	}
};

} // namespace

RayHit PhysicsWorld::cast_ray(Vec3 origin, Vec3 translation, const RayFilter& filter) const
{
	RayHit out;
	if (!valid() || !is_finite(origin) || !is_finite(translation)) {
		return out;
	}
	b3QueryFilter query = b3DefaultQueryFilter();
	query.categoryBits = filter.category_bits;
	query.maskBits = filter.mask_bits;
	ClosestRay closest;
	closest.ignore = Ignored(filter, impl_->body_keys);
	b3World_CastRay(impl_->world, b3ToPos(to_b3(origin)), to_b3(translation), query, &ClosestRay::report, &closest);
	if (!closest.hit) {
		return out;
	}
	const b3BodyId body = b3Shape_GetBody(closest.shape);
	out.hit = true;
	out.body = encode(body);
	out.collider = encode(closest.shape);
	out.user_key = impl_->key_of(body);
	out.point = from_b3(b3ToVec3(closest.point));
	out.normal = from_b3(closest.normal);
	out.fraction = closest.fraction;
	return out;
}

RayHit PhysicsWorld::cast_sphere(Vec3 origin, float radius, Vec3 translation, const RayFilter& filter) const
{
	RayHit out;
	if (!valid() || !is_finite(origin) || !is_finite(translation) || !is_finite_positive(radius)) {
		return out;
	}
	b3QueryFilter query = b3DefaultQueryFilter();
	query.categoryBits = filter.category_bits;
	query.maskBits = filter.mask_bits;
	// The same closest-hit sink as rays: CastShape reports through the same callback type.
	ClosestRay closest;
	closest.ignore = Ignored(filter, impl_->body_keys);
	// One point at the query's origin with a radius: a sphere. Proxy points are relative to the origin.
	const b3Vec3 center{0.0f, 0.0f, 0.0f};
	const b3ShapeProxy proxy{&center, 1, radius};
	b3World_CastShape(impl_->world, b3ToPos(to_b3(origin)), &proxy, to_b3(translation), query, &ClosestRay::report, &closest);
	if (!closest.hit) {
		return out;
	}
	const b3BodyId body = b3Shape_GetBody(closest.shape);
	out.hit = true;
	out.body = encode(body);
	out.collider = encode(closest.shape);
	out.user_key = impl_->key_of(body);
	out.point = from_b3(b3ToVec3(closest.point));
	out.normal = from_b3(closest.normal);
	out.fraction = closest.fraction;
	return out;
}

namespace {

// Which shapes a mover query sees. Box3D's mover queries filter on category bits only, so sensors are skipped here.
struct MoverQuery {
	const std::vector<std::uint64_t>* body_keys = nullptr; // Impl::body_keys, for the planes' user keys.
	Ignored ignore;
	Vec3 origin;
	std::span<MoverPlane> out;
	std::size_t count = 0;

	bool accepts(b3ShapeId shape) const
	{
		return !b3Shape_IsSensor(shape) && !ignore.contains(shape);
	}

	static bool filter(b3ShapeId shape, void* context) { return static_cast<MoverQuery*>(context)->accepts(shape); }

	static bool report(b3ShapeId shape, const b3PlaneResult* planes, int count, void* context)
	{
		auto& query = *static_cast<MoverQuery*>(context);
		if (!query.accepts(shape)) {
			return true;
		}
		const b3BodyId body = b3Shape_GetBody(shape);
		const auto index = static_cast<std::size_t>(body.index1);
		for (int i = 0; i < count && query.count < query.out.size(); ++i) {
			MoverPlane& plane = query.out[query.count++];
			plane.normal = from_b3(planes[i].plane.normal);
			plane.offset = planes[i].plane.offset;
			// Box3D gives the point relative to the query's origin.
			const Vec3 relative = from_b3(planes[i].point);
			plane.point = {query.origin.x + relative.x, query.origin.y + relative.y, query.origin.z + relative.z};
			plane.push = 0.0f;
			plane.body = encode(body);
			plane.user_key = index < query.body_keys->size() ? (*query.body_keys)[index] : 0;
			plane.dynamic = b3Body_GetType(body) == b3_dynamicBody;
		}
		return query.count < query.out.size();
	}
};

b3Capsule to_b3(const MoverCapsule& capsule) noexcept
{
	return b3Capsule{to_b3(capsule.a), to_b3(capsule.b), capsule.radius};
}

bool valid_capsule(const MoverCapsule& capsule) noexcept
{
	return is_finite(capsule.a) && is_finite(capsule.b) && is_finite_positive(capsule.radius);
}

} // namespace

std::size_t PhysicsWorld::collide_mover(Vec3 origin, const MoverCapsule& capsule, const RayFilter& filter, std::span<MoverPlane> out) const
{
	if (!valid() || out.empty() || !is_finite(origin) || !valid_capsule(capsule)) {
		return 0;
	}
	b3QueryFilter query = b3DefaultQueryFilter();
	query.categoryBits = filter.category_bits;
	query.maskBits = filter.mask_bits;
	MoverQuery sink;
	sink.body_keys = &impl_->body_keys;
	sink.origin = origin;
	sink.out = out;
	sink.ignore = Ignored(filter, impl_->body_keys);
	const b3Capsule mover = to_b3(capsule);
	b3World_CollideMover(impl_->world, b3ToPos(to_b3(origin)), &mover, query, &MoverQuery::report, &sink);
	return sink.count;
}

float PhysicsWorld::cast_mover(Vec3 origin, const MoverCapsule& capsule, Vec3 translation, const RayFilter& filter) const
{
	if (!valid() || !is_finite(origin) || !is_finite(translation) || !valid_capsule(capsule)) {
		return 1.0f;
	}
	b3QueryFilter query = b3DefaultQueryFilter();
	query.categoryBits = filter.category_bits;
	query.maskBits = filter.mask_bits;
	MoverQuery sink;
	sink.body_keys = &impl_->body_keys;
	sink.ignore = Ignored(filter, impl_->body_keys);
	const b3Capsule mover = to_b3(capsule);
	return b3World_CastMover(impl_->world, b3ToPos(to_b3(origin)), &mover, to_b3(translation), query, &MoverQuery::filter, &sink);
}

namespace {

// Whether anything solid touches the shape round `proxy`, whose points are relative to `origin`.
bool overlaps(b3WorldId world, Vec3 origin, const b3ShapeProxy& proxy, const RayFilter& filter, const std::vector<std::uint64_t>& body_keys)
{
	b3QueryFilter query = b3DefaultQueryFilter();
	query.categoryBits = filter.category_bits;
	query.maskBits = filter.mask_bits;
	struct Overlap {
		Ignored ignore;
		bool found = false;
		static bool report(b3ShapeId shape, void* context)
		{
			auto& self = *static_cast<Overlap*>(context);
			// Stopped, Box3D still asks about the bodies of the other types, so what was found stays found.
			self.found = self.found || (!b3Shape_IsSensor(shape) && !self.ignore.contains(shape));
			return !self.found;
		}
	} sink{Ignored(filter, body_keys)};
	b3World_OverlapShape(world, b3ToPos(to_b3(origin)), &proxy, query, &Overlap::report, &sink);
	return sink.found;
}

// The same of one body as if it stood at `pose`.
bool overlaps_body(b3BodyId id, const Pose& pose, Quat rotation, Vec3 origin, const b3ShapeProxy& proxy, const RayFilter& filter)
{
	if (!b3Body_IsEnabled(id)) {
		return false;
	}
	// Relative to the origin, as Box3D asks its own overlap query.
	const b3Transform place{b3Sub(to_b3(pose.position), to_b3(origin)), to_b3(rotation)};
	std::vector<b3ShapeId> shapes(static_cast<std::size_t>(b3Body_GetShapeCount(id)));
	b3Body_GetShapes(id, shapes.data(), static_cast<int>(shapes.size()));
	return std::any_of(shapes.begin(), shapes.end(), [&](b3ShapeId shape) {
		const b3Filter own = b3Shape_GetFilter(shape);
		if (b3Shape_IsSensor(shape) || (own.categoryBits & filter.mask_bits) == 0 || (own.maskBits & filter.category_bits) == 0) {
			return false;
		}
		switch (b3Shape_GetType(shape)) {
		case b3_sphereShape: {
			const b3Sphere sphere = b3Shape_GetSphere(shape);
			return b3OverlapSphere(&sphere, place, &proxy);
		}
		case b3_capsuleShape: {
			const b3Capsule other = b3Shape_GetCapsule(shape);
			return b3OverlapCapsule(&other, place, &proxy);
		}
		case b3_hullShape:
			return b3OverlapHull(b3Shape_GetHull(shape), place, &proxy);
		case b3_meshShape: {
			const b3Mesh mesh = b3Shape_GetMesh(shape);
			return b3OverlapMesh(&mesh, place, &proxy);
		}
		default:
			return true; // No collider is built as another shape.
		}
	});
}

std::array<b3Vec3, 8> corners(Quat turn, Vec3 half)
{
	const b3Quat q = to_b3(turn);
	std::array<b3Vec3, 8> out;
	for (std::size_t i = 0; i < out.size(); ++i) {
		out[i] = b3RotateVector(q, {i & 1 ? half.x : -half.x, i & 2 ? half.y : -half.y, i & 4 ? half.z : -half.z});
	}
	return out;
}

bool valid_box(const Pose& box, Vec3 half, Quat& turn) noexcept
{
	return is_finite(box.position) && normalized(box.rotation, turn) && is_finite_positive(half.x) && is_finite_positive(half.y) && is_finite_positive(half.z);
}

} // namespace

bool PhysicsWorld::overlap_capsule(Vec3 origin, const MoverCapsule& capsule, const RayFilter& filter) const
{
	if (!valid() || !is_finite(origin) || !valid_capsule(capsule)) {
		return true;
	}
	const b3Vec3 ends[2] = {to_b3(capsule.a), to_b3(capsule.b)};
	return overlaps(impl_->world, origin, {ends, 2, capsule.radius}, filter, impl_->body_keys);
}

bool PhysicsWorld::overlap_capsule_with(BodyHandle body, const Pose& pose, Vec3 origin, const MoverCapsule& capsule, const RayFilter& filter) const
{
	const b3BodyId id = decode(body);
	Quat rotation;
	if (!valid() || !impl_->owns(id) || !is_finite(origin) || !valid_capsule(capsule) || !is_finite(pose.position) || !normalized(pose.rotation, rotation)) {
		return true;
	}
	const b3Vec3 ends[2] = {to_b3(capsule.a), to_b3(capsule.b)};
	return overlaps_body(id, pose, rotation, origin, {ends, 2, capsule.radius}, filter);
}

std::vector<std::pair<BodyHandle, std::uint64_t>> PhysicsWorld::touched_by(Vec3 origin, const MoverCapsule& capsule, const RayFilter& filter) const
{
	struct Touched {
		Ignored ignore;
		const std::vector<std::uint64_t>* keys;
		std::vector<std::pair<BodyHandle, std::uint64_t>> out;
		static bool report(b3ShapeId shape, void* context)
		{
			auto& self = *static_cast<Touched*>(context);
			if (b3Shape_IsSensor(shape) || self.ignore.contains(shape)) {
				return true;
			}
			const b3BodyId id = b3Shape_GetBody(shape);
			const BodyHandle body = encode(id);
			if (std::none_of(self.out.begin(), self.out.end(), [&](const auto& known) { return known.first == body; })) {
				const auto index = static_cast<std::size_t>(id.index1);
				self.out.emplace_back(body, index < self.keys->size() ? (*self.keys)[index] : 0);
			}
			return true;
		}
	} sink{Ignored(filter, impl_->body_keys), &impl_->body_keys, {}};
	if (!valid() || !is_finite(origin) || !valid_capsule(capsule)) {
		return {};
	}
	b3QueryFilter query = b3DefaultQueryFilter();
	query.categoryBits = filter.category_bits;
	query.maskBits = filter.mask_bits;
	const b3Vec3 ends[2] = {to_b3(capsule.a), to_b3(capsule.b)};
	const b3ShapeProxy proxy{ends, 2, capsule.radius};
	b3World_OverlapShape(impl_->world, b3ToPos(to_b3(origin)), &proxy, query, &Touched::report, &sink);
	return std::move(sink.out);
}

bool PhysicsWorld::overlap_box(const Pose& box, Vec3 half_extents, const RayFilter& filter) const
{
	Quat turn;
	if (!valid() || !valid_box(box, half_extents, turn)) {
		return true;
	}
	const auto points = corners(turn, half_extents);
	return overlaps(impl_->world, box.position, {points.data(), int(points.size()), 0.0f}, filter, impl_->body_keys);
}

bool PhysicsWorld::overlap_box_with(BodyHandle body, const Pose& pose, const Pose& box, Vec3 half_extents, const RayFilter& filter) const
{
	const b3BodyId id = decode(body);
	Quat rotation, turn;
	if (!valid() || !impl_->owns(id) || !valid_box(box, half_extents, turn) || !is_finite(pose.position) || !normalized(pose.rotation, rotation)) {
		return true;
	}
	const auto points = corners(turn, half_extents);
	return overlaps_body(id, pose, rotation, box.position, {points.data(), int(points.size()), 0.0f}, filter);
}

namespace {

// Box3D's planes, rigid (no push limit) and clipping velocity, as the mover sample makes them. At most 64 at a time.
constexpr std::size_t max_solver_planes = 64;

std::size_t to_solver(std::span<const MoverPlane> planes, b3CollisionPlane* out) noexcept
{
	const std::size_t count = std::min(planes.size(), max_solver_planes);
	for (std::size_t i = 0; i < count; ++i) {
		out[i].plane = b3Plane{to_b3(planes[i].normal), planes[i].offset};
		out[i].pushLimit = FLT_MAX;
		out[i].push = planes[i].push;
		out[i].clipVelocity = true;
	}
	return count;
}

} // namespace

Vec3 solve_planes(Vec3 target_delta, std::span<MoverPlane> planes) noexcept
{
	b3CollisionPlane solver[max_solver_planes];
	const std::size_t count = to_solver(planes, solver);
	const b3PlaneSolverResult result = b3SolvePlanes(to_b3(target_delta), solver, static_cast<int>(count));
	for (std::size_t i = 0; i < count; ++i) {
		planes[i].push = solver[i].push;
	}
	return from_b3(result.delta);
}

Vec3 clip_vector(Vec3 vector, std::span<const MoverPlane> planes) noexcept
{
	b3CollisionPlane solver[max_solver_planes];
	const std::size_t count = to_solver(planes, solver);
	return from_b3(b3ClipVector(to_b3(vector), solver, static_cast<int>(count)));
}

PhysicsResult<float> PhysicsWorld::mass(BodyHandle body) const
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	return b3Body_GetMass(id);
}

PhysicsResult<bool> PhysicsWorld::is_awake(BodyHandle body) const
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	return b3Body_IsAwake(id);
}

PhysicsResult<std::uint64_t> PhysicsWorld::user_key(BodyHandle body) const
{
	const b3BodyId id = decode(body);
	if (!valid() || !impl_->owns(id)) {
		return PhysicsError::InvalidBody;
	}
	return impl_->key_of(id);
}

PhysicsError PhysicsWorld::set_gravity(Vec3 gravity)
{
	if (!valid()) {
		return PhysicsError::InvalidWorld;
	}
	if (!is_finite(gravity)) {
		return PhysicsError::InvalidArgument;
	}
	b3World_SetGravity(impl_->world, to_b3(gravity));
	impl_->config.gravity = gravity;
	return PhysicsError::None;
}

std::span<const BodyMoved> PhysicsWorld::moved_bodies() const noexcept
{
	return impl_ ? std::span<const BodyMoved>(impl_->moved) : std::span<const BodyMoved>{};
}

std::span<const ContactBegin> PhysicsWorld::contact_begins() const noexcept
{
	return impl_ ? std::span<const ContactBegin>(impl_->contact_begins) : std::span<const ContactBegin>{};
}

std::span<const ContactEnd> PhysicsWorld::contact_ends() const noexcept
{
	return impl_ ? std::span<const ContactEnd>(impl_->contact_ends) : std::span<const ContactEnd>{};
}

std::span<const ContactHit> PhysicsWorld::contact_hits() const noexcept
{
	return impl_ ? std::span<const ContactHit>(impl_->contact_hits) : std::span<const ContactHit>{};
}

std::span<const SensorOverlap> PhysicsWorld::sensor_begins() const noexcept
{
	return impl_ ? std::span<const SensorOverlap>(impl_->sensor_begins) : std::span<const SensorOverlap>{};
}

std::span<const SensorOverlap> PhysicsWorld::sensor_ends() const noexcept
{
	return impl_ ? std::span<const SensorOverlap>(impl_->sensor_ends) : std::span<const SensorOverlap>{};
}

WorldStats PhysicsWorld::stats() const noexcept
{
	WorldStats stats;
	if (!valid()) {
		return stats;
	}
	const b3Counters counters = b3World_GetCounters(impl_->world);
	stats.body_count = counters.bodyCount;
	stats.collider_count = counters.shapeCount;
	stats.contact_count = counters.contactCount;
	stats.joint_count = counters.jointCount;
	stats.awake_body_count = b3World_GetAwakeBodyCount(impl_->world);
	stats.step_count = impl_->step_count;
	return stats;
}

int PhysicsWorld::body_count() const noexcept
{
	return impl_ ? impl_->bodies : 0;
}

bool is_valid(const ColliderDesc& desc) noexcept
{
	return std::visit(ShapeValidator{}, desc.shape) && valid_material(desc);
}

bool is_valid(const JointDesc& desc) noexcept
{
	if (desc.type != JointType::Spherical && desc.type != JointType::Revolute && desc.type != JointType::Filter) {
		return false;
	}
	if (desc.type == JointType::Filter) {
		return true;
	}
	return valid_frame(desc.frame_a) && valid_frame(desc.frame_b) && is_finite(desc.cone) && desc.cone >= 0.0f &&
		desc.cone <= max_cone && is_finite(desc.twist_lower) && is_finite(desc.twist_upper) && desc.twist_lower <= desc.twist_upper &&
		desc.twist_lower >= -max_twist && desc.twist_upper <= max_twist && is_finite_non_negative(desc.friction_torque) &&
		is_finite_non_negative(desc.spring_hertz) && is_finite_non_negative(desc.spring_damping);
}

int live_world_count() noexcept
{
	return b3GetWorldCount();
}

std::int64_t allocated_bytes() noexcept
{
	return b3GetByteCount();
}

} // namespace engine::physics
