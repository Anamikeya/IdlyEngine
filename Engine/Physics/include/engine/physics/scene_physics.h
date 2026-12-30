#pragma once

// Bridge between engine::physics and the engine::core scene (stable EntityIds on Flecs).
// Contracts C-1..C-4 in docs/integration/m2-contracts.md define the ownership rules implemented here.
//
// Authoring lives in the scene: RigidBodyComponent and ColliderComponent on each entity, edited through
// commands (undoable, saved with the scene). sync() builds bodies from them; an entity with colliders but
// no body is a static collider. Physics never mutates managed scene components directly: poses reach the
// scene only as commands::SetTransform batches executed on a CommandBus the host supplies.

#include "engine/physics/physics_world.h"
#include "engine/physics/ragdoll.h"

#include <engine/commands/CommandBus.hpp>
#include <engine/scene/Scene.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace engine::physics {

// Body settings as built from the scene. Initial velocities apply whenever the body is (re)built.
struct RigidBody {
	BodyType type = BodyType::Dynamic;
	Vec3 linear_velocity;
	Vec3 angular_velocity;
	float linear_damping = 0.0f;
	float angular_damping = 0.0f;
	float gravity_scale = 1.0f;
	bool enable_sleep = true;
	bool is_bullet = false;
	bool lock_rotation = false;

	friend bool operator==(const RigidBody&, const RigidBody&) = default;
};

// Collider in the entity's unscaled local frame. World scale is baked in when the body is built.
using Collider = ColliderDesc;

// Conversions from the scene's authoring components. No component means a static body.
[[nodiscard]] RigidBody to_rigid_body(const std::optional<RigidBodyComponent>& body) noexcept;
// A Mesh or Hull collider comes out with no triangles (MeshShape/HullShape::data null): ScenePhysics fills them in from
// its GeometrySource.
[[nodiscard]] Collider to_collider(const ColliderComponent& collider) noexcept;

// The triangles of a model a Mesh or Hull collider names (Milestone 10), for ScenePhysics to build them from; null with
// the reason in `problem` when there are none (the model is missing, skinned, or not loaded by this host).
using GeometrySource = std::function<std::shared_ptr<const TriangleSoup>(const AssetRef& model, std::string& problem)>;

// The corners of the box around a model, in its own space: what a set of placed pieces that collides by `box` stands on
// (Milestone 12, slice 4). Unlike a GeometrySource it may answer for a skinned model. Empty with the reason in `problem`.
struct ModelBounds {
	::engine::Vec3 low, high;
};
using BoundsSource = std::function<std::optional<ModelBounds>(const AssetRef& model, std::string& problem)>;

// A box collider around a model. A flat model still gets a volume.
[[nodiscard]] ColliderComponent bounds_collider(const ModelBounds& bounds);
// The collider every piece of an instance set has, which is also the one that stands for it on an entity with the same mesh
// (the editor's Break Out). `model_box`: bounds_collider of the mesh's model; without it, a model collides as a cube of 1 m.
// Empty for InstanceCollision::None.
[[nodiscard]] std::optional<ColliderComponent> instance_collider(InstanceCollision collide, const MeshComponent& mesh,
	const std::optional<ColliderComponent>& model_box);

// The box round one piece of an instance set as built, in the world.
struct InstanceBounds {
	EntityId entity = 0; // The set.
	Vec3 low, high;
};

// What stands on the ground, seen from above (Milestone 12, slice 6; ScenePhysics::ground_outlines).
struct GroundPoint {
	float x = 0, z = 0;
};
struct GroundExtent {
	GroundPoint low, high;
};
using GroundVisitor = std::function<void(std::span<const GroundPoint>)>;

struct CollisionEvent {
	enum class Kind : std::uint8_t {
		ContactBegin,
		ContactEnd,
		Hit,
		SensorBegin,
		SensorEnd,
	};

	Kind kind = Kind::ContactBegin;
	// Sensor events: a is the sensor entity, b the visitor. 0 when the collider was destroyed before the event.
	EntityId a = 0;
	EntityId b = 0;
	// Hit events only.
	Vec3 point;
	Vec3 normal;
	float approach_speed = 0.0f;
};

// Which colliders a scene raycast can hit. Sensors never block a ray.
struct RaycastFilter {
	std::uint64_t category = ~std::uint64_t{0};
	std::uint64_t mask = ~std::uint64_t{0};
	// This entity's body is skipped, for example the shooter; for an instance set, all of its pieces.
	EntityId ignore = 0;
	// And these entities' (Milestone 14: a chair that will be elsewhere by then).
	std::span<const EntityId> beside;
};

struct RaycastHit {
	// A ragdoll's hit gives the entity it belongs to; a piece of debris gives 0; a piece of an instance set gives the set.
	EntityId entity = 0;
	Vec3 point;
	Vec3 normal;
	float distance = 0.0f;
	std::uint64_t ragdoll = 0; // The ragdoll hit, if any.
	int bone = -1;             // Of a ragdoll: the skeleton joint whose body was hit.
	std::uint64_t debris = 0;  // The piece of debris hit, if any.
};

// ---- Bodies owned by the run, not the scene (Milestone 5, D7, D11) ----
// They mirror no entity, never reach the scene or its history, and go with reset_simulation. Their contacts report
// the entity a ragdoll belongs to, and 0 for debris; sensors do not see them.

// A ragdoll part's category is ragdoll_category alone, and a piece of debris's debris_category alone, so rays can
// leave them out.
inline constexpr std::uint64_t ragdoll_category = std::uint64_t{1} << 62;
inline constexpr std::uint64_t debris_category = std::uint64_t{1} << 63;
inline constexpr std::size_t max_ragdolls = 64;
inline constexpr std::size_t max_debris = 64;
// How far a character may be inside something and still fit there, in m (Milestone 14): one that stands rests up to
// Box3D's linear slop (5 mm) inside the ground.
inline constexpr float fit_tolerance = 0.01f;
// Debris asleep this long, in seconds of simulation, is removed.
inline constexpr double debris_sleep_seconds = 2.0;

struct RagdollPartState {
	int bone = -1;
	Pose pose;
	Vec3 linear_velocity;
	Vec3 angular_velocity;
};

struct RagdollState {
	std::uint64_t id = 0;
	EntityId owner = 0;
	std::vector<RagdollPartState> parts; // In the order they were described.
	bool awake = false;                  // Any part.
};

struct Debris {
	EntityId look = 0; // Echoed back for the host to draw the piece with; physics never interprets it.
	Pose pose;
	Vec3 linear_velocity;
	Vec3 angular_velocity;
	// Shape and material. The filter's category gains debris_category; debris collide with each other.
	ColliderDesc collider;
	double lifetime = 10.0; // Seconds of simulation, within (0, 600].
};

struct DebrisState {
	std::uint64_t id = 0;
	EntityId look = 0;
	Pose pose;
	double age = 0.0;    // Seconds of simulation.
	double asleep = 0.0; // Seconds it has been asleep for.
};

struct BodyState {
	EntityId entity = 0;
	BodyType type = BodyType::Dynamic;
	// World space, unscaled.
	Pose pose;
	Vec3 linear_velocity;
	Vec3 angular_velocity;
	float mass = 0.0f;
	bool awake = false;
};

// An authored entity whose body could not be built, with the reason; or an instance set of which some pieces do not
// collide, with how many and why. Cleared once the cause is fixed.
struct EntityIssue {
	EntityId entity = 0;
	std::string message;
};

struct TickReport {
	bool stepped = false;
	// Bodies moved to follow a scene edit (teleport, or kinematic target while simulating).
	std::size_t scene_updates = 0;
	// Bodies (re)built this tick.
	std::size_t rebuilt = 0;
	// Scene transforms written from dynamic bodies, and the transactions used to write them.
	std::size_t published = 0;
	std::size_t transactions = 0;
};

struct PhysicsDiagnostics {
	bool simulation_enabled = false;
	std::uint64_t ticks = 0;
	std::uint64_t simulated_ticks = 0;
	WorldStats world;
	std::size_t authored_entities = 0;
	std::size_t active_bodies = 0; // Of the authored entities.
	// Instance sets that collide, the bodies their pieces are in and the pieces built (Milestone 12).
	std::size_t instance_sets = 0, instance_bodies = 0, instance_pieces = 0;
	std::uint64_t hulls_made = 0, meshes_made = 0; // PhysicsWorld's counts of the same names.
	std::size_t ragdolls = 0, ragdoll_parts = 0, debris = 0;
	std::uint64_t debris_spawned = 0, debris_expired = 0, debris_replaced = 0;
	TickReport last_tick;
	std::vector<EntityIssue> issues;
};

enum class DebugCategory : std::uint8_t {
	Static,
	Kinematic,
	DynamicAwake,
	DynamicAsleep,
	Sensor,
	Ragdoll, // Ragdoll parts, live or planned.
};

struct DebugLine {
	Vec3 a;
	Vec3 b;
	EntityId entity = 0;
	DebugCategory category = DebugCategory::Static;
};

struct DebugGeometryOptions {
	// Segments per full circle, clamped to [4, 256]. Odd values are rounded up for capsule half arcs.
	int circle_segments = 16;
	bool include_static = true;
	bool include_sensors = true;
	// Mesh and hull colliders of these entities are drawn edge by edge, up to max_detailed_lines lines all together;
	// the others as the box around them (Milestone 10). The editor passes its selection.
	std::span<const EntityId> detailed;
	std::size_t max_detailed_lines = 60'000;
	// When not empty, only these entities' colliders (no ragdolls or debris).
	std::span<const EntityId> only;
	// Only mesh and hull colliders.
	bool model_shapes_only = false;
	// In a scene with more colliders than this, only those of `detailed` entities and those near `eye` (Milestone 12):
	// of bodies whose colliders, taken as one ball around the body, come within near_distance meters of it. 0: all.
	// Each piece of an instance set counts and is looked at by itself, also when its set is in `detailed`. With `only`, just
	// the pieces of those sets are counted, and just those left out.
	std::size_t all_up_to = 0;
	Vec3 eye;
	float near_distance = 50.0f;
};

// World-space line list. Renderer-agnostic CPU data; drawing it is the renderer's job (C-4).
struct DebugGeometry {
	std::vector<DebugLine> lines;
	bool only_near = false; // More colliders than all_up_to: the far ones were left out.
};

// Linear RGBA suggestion per category. Renderers are free to use their own palette.
[[nodiscard]] std::array<float, 4> default_color(DebugCategory category) noexcept;
// Appends the outline of a shape placed at `pose`, as debug_geometry draws colliders.
void append_shape_lines(std::vector<DebugLine>& lines, const ShapeDesc& shape, const Pose& pose, EntityId entity,
	DebugCategory category, int circle_segments = 16);

// Owns one PhysicsWorld whose bodies mirror the physics components of one scene, keyed by stable EntityId.
//
// Instance sets (Milestone 12, slice 4). The placements of an InstancesComponent collide as its `collide` says, with the
// default material and filter of a ColliderComponent, on static bodies whose user key is the set's entity. A body carries a
// tile: one block of the InstanceList, at most 128 placements, so an edit builds only the tiles anew whose blocks it
// touched, and a set nothing happened to costs a tick nothing. Mesh pieces take a body each, as Box3D's mesh shapes have no
// place of their own. A set collides only while it and everything above it stands still (no kinematic or dynamic body).
// body_state, rigid_body, colliders and authored_entities tell of entities' own bodies, not of a set's.
// Move-only. Every call must happen on the scene owner thread.
class ScenePhysics {
public:
	static Result<ScenePhysics> create(const WorldConfig& config = {});

	~ScenePhysics();
	ScenePhysics(ScenePhysics&& other) noexcept;
	ScenePhysics& operator=(ScenePhysics&& other) noexcept;
	ScenePhysics(const ScenePhysics&) = delete;
	ScenePhysics& operator=(const ScenePhysics&) = delete;

	// Where Mesh and Hull colliders get their triangles (Milestone 10). Without one they are reported as issues and
	// build no body. Setting it rebuilds what the next sync finds.
	// `bounds` gives the boxes of instance sets that collide by `box`; without it they come from `source`'s triangles.
	void set_geometry_source(GeometrySource source, BoundsSource bounds = {});

	// ---- Authoring as last synced from the scene (edit it through scene commands) ----

	[[nodiscard]] std::optional<RigidBody> rigid_body(EntityId entity) const;
	// Unscaled, as authored. Valid until the next sync.
	[[nodiscard]] std::span<const Collider> colliders(EntityId entity) const;
	// Entities with a body or colliders at the last sync, ascending.
	[[nodiscard]] std::vector<EntityId> authored_entities() const;

	// ---- Simulation ----

	// Disabled by default (edit mode): bodies follow the scene and the world is not stepped.
	// Disabling pauses: velocities are kept. Use reset_simulation to restart from authored state.
	void set_simulation_enabled(bool enabled) noexcept;
	[[nodiscard]] bool simulation_enabled() const noexcept;
	// Rebuilds every body at its current scene pose with authored initial velocities, and removes ragdolls and debris.
	Result<void> reset_simulation(const Scene& scene);

	// One fixed tick (C-3): sync(scene), step() when enabled, publish(scene, bus, context).
	// delta must equal WorldConfig::fixed_timestep.
	Result<TickReport> fixed_update(std::chrono::nanoseconds delta, Scene& scene, commands::CommandBus& bus,
		const commands::Context& context);

	// The pieces of fixed_update, for hosts that need to interleave their own work.
	// Brings bodies in line with the scene: reads body and collider components, then builds, rebuilds,
	// destroys and teleports bodies, and removes the ragdolls of entities that are gone. Never writes the scene.
	Result<void> sync(const Scene& scene);
	// Steps the world once if simulation is enabled, then collects events and dynamic poses to publish.
	Result<void> step();
	// The SetTransform batch for the poses collected by the last step(), ascending by entity.
	[[nodiscard]] std::vector<commands::SetTransform> pending_transforms(const Scene& scene) const;
	// Executes pending_transforms() on bus in transactions of at most CommandBus::max_transaction,
	// then records the resulting scene matrices so the next sync does not treat them as edits.
	Result<std::size_t> publish(Scene& scene, commands::CommandBus& bus, const commands::Context& context);
	// For hosts that wrote pending_transforms() through another sink: records the scene matrices.
	void mark_published(const Scene& scene);

	// ---- Queries ----

	[[nodiscard]] std::optional<BodyState> body_state(EntityId entity) const;
	// Closest collider along a unit direction. Sees the world as of the last sync and step. Empty on a miss, or for
	// a direction that is not unit length.
	[[nodiscard]] std::optional<RaycastHit> raycast(Vec3 origin, Vec3 direction, float max_distance, const RaycastFilter& filter = {}) const;
	// The closest collider a sphere of `radius` meets swept from origin to origin + translation (Milestone 10, for the
	// third-person camera's spring arm). `distance` is how far the sphere's center got before touching it: 0 when it
	// starts inside something. A zero translation finds nothing. Empty on a miss; entities as raycast gives them.
	[[nodiscard]] std::optional<RaycastHit> cast_sphere(Vec3 origin, float radius, Vec3 translation, const RaycastFilter& filter = {}) const;

	// ---- Character movers (Milestone 10). The planes' user_key is the entity, as for every body of an entity ----

	// The next sync puts the entity's body where the scene has it and stops it (Milestone 11, a character put back at
	// its start), where a kinematic body would otherwise sweep there in one step with the speed that takes, clamped by
	// the world's speed limit. Only the next sync; the scene is moved as usual. False when the entity has no body
	// entry yet.
	bool place(EntityId entity);

	// Marks an entity's body as a character's: its colliders stop touching dynamic bodies (ColliderDesc::ignore_dynamic),
	// so only its mover pushes them. The body is rebuilt at the next sync; the mark stays until it is cleared.
	void set_character(EntityId entity, bool character);
	// Leaves an entity's body and colliders out of the world (Milestone 14, slice 3a: a thing somebody carries), or has them
	// built again by the next sync, where the scene has the entity then. The scene's components stay as they are; the mark stays
	// until it is taken back or the entity is gone. An instance set stays.
	void leave_out(EntityId entity, bool out);
	// The entity's first solid (not sensor) capsule collider as a mover, with world scale and the body's rotation,
	// relative to its body's origin. Empty without a built body or such a capsule.
	[[nodiscard]] std::optional<MoverCapsule> character_capsule(EntityId entity) const;
	// PhysicsWorld::collide_mover and cast_mover, skipping filter.ignore's body.
	std::size_t collide_mover(Vec3 origin, const MoverCapsule& capsule, const RaycastFilter& filter, std::span<MoverPlane> out) const;
	[[nodiscard]] float cast_mover(Vec3 origin, const MoverCapsule& capsule, Vec3 translation, const RaycastFilter& filter = {}) const;
	// Whether the entity's capsule (character_capsule) has room with its body's origin at `origin` (Milestone 14): nothing
	// solid but its own body, ragdolls and debris is more than fit_tolerance inside it. False without such a capsule, and
	// for an origin that is not finite. A model's Mesh collider is its surface alone, so inside a closed one there is room.
	// What was moved in `scene` since the last sync counts twice, where its body still is and where the scene has it now,
	// so a door moved in this tick is in the way at both places. Bodies made, scaled or given other colliders since, and
	// instance sets moved since, count only as the last sync left them.
	// `beside`: entities whose bodies are looked past, such as the door the character goes through with.
	[[nodiscard]] bool character_fits(const Scene& scene, EntityId entity, Vec3 origin, std::span<const EntityId> beside = {}) const;
	// The same question for a box, whose middle and turn are `box`: nothing solid in it but the bodies of `beside` and debris.
	// Without the tolerance: what stands beside or under it must be beside or under it (Milestone 14, slice 2c).
	[[nodiscard]] bool box_free(const Scene& scene, const Pose& box, Vec3 half_extents, std::span<const EntityId> beside = {}) const;
	// How deep an entity's solid colliders would have a character's capsule in them, with the entity at `world` and the
	// character where its body is, to about half a millimetre: 0 up to a millimetre, and without a body or a capsule.
	[[nodiscard]] float depth_in(EntityId entity, const WorldTransform& world, EntityId character) const;
	// What a capsule from `a` to `b` is in, by entity, and how deep to about half a millimetre: from a millimetre up to `radius`, which
	// also stands for more, as the capsule's own middle line is in it then. Things are where the scene has them, which a part
	// that moves is a tick before its body (Milestone 14, slice 5b).
	struct InSolid {
		EntityId entity = 0;
		float depth = 0;
	};
	[[nodiscard]] std::vector<InSolid> capsule_in(const Scene& scene, Vec3 a, Vec3 b, float radius, const RaycastFilter& filter = {}) const;
	// Every piece of the instance sets that collides, by set in ID order and by index: what the built-in horde walks round.
	[[nodiscard]] std::vector<InstanceBounds> instance_bounds() const;
	// From above, the solid colliders as built that no force moves: box, hull and mesh colliders of entities without a
	// dynamic body, round ones only of those that stand still (a character is a capsule), and the pieces of instance sets.
	// First the box round each, floors and roofs too. Then, to `visit`, convex outlines of what reaches above `low` and
	// below `high` metres: of all of a box or hull, turned as it is, and of a mesh one a triangle, of its part between the
	// two, so one can walk under an arch. A district of models has millions, hence not a list. As the last sync left them.
	[[nodiscard]] std::vector<GroundExtent> ground_extents() const;
	void ground_outlines(float low, float high, const GroundVisitor& visit) const;

	// ---- Runtime forces. These act on the live body and keep no scene state, so they fill no undo history. ----

	// N*s at a world point. On an entity with a ragdoll, its part nearest the point takes it. False when the entity has
	// neither a ragdoll nor a dynamic body (a static wall does not move).
	bool apply_impulse(EntityId entity, Vec3 impulse, Vec3 world_point);

	// ---- Ragdolls: jointed bodies standing for an entity's skeleton (D7) ----

	// Builds the bodies and joints, starting where and how fast the parts say. One ragdoll per entity, at most
	// max_ragdolls. Bodies are made in the order of the parts, so the same description falls the same way.
	Result<std::uint64_t> create_ragdoll(EntityId owner, const RagdollDesc& desc);
	// Destroys its bodies and gives the owner its own body back. False when there is no such ragdoll.
	bool destroy_ragdoll(std::uint64_t id);
	// 0 when the entity has none.
	[[nodiscard]] std::uint64_t ragdoll_of(EntityId owner) const;
	[[nodiscard]] std::optional<RagdollState> ragdoll(std::uint64_t id) const;
	// Ascending.
	[[nodiscard]] std::vector<std::uint64_t> ragdolls() const;
	// The joints of a ragdoll, one per part after the root, in the parts' order.
	[[nodiscard]] std::vector<JointState> ragdoll_joints(std::uint64_t id) const;
	// N*s at a world point, on the part standing for `bone`, or on the part nearest the point when bone is -1.
	bool apply_ragdoll_impulse(std::uint64_t id, Vec3 impulse, Vec3 world_point, int bone = -1);

	// ---- Debris: loose pieces that bounce and pile up (D11) ----

	// Past max_debris the oldest piece is removed to make room. A piece goes once asleep for debris_sleep_seconds or
	// past its lifetime, counted in simulated ticks.
	Result<std::uint64_t> spawn_debris(const Debris& piece);
	bool remove_debris(std::uint64_t id);
	// Oldest first.
	[[nodiscard]] std::vector<DebrisState> debris() const;
	// False when the entity has no body, or a static one.
	bool set_linear_velocity(EntityId entity, Vec3 velocity);
	// Events of the last step(). Valid until the next step(), fixed_update or reset_simulation.
	[[nodiscard]] std::span<const CollisionEvent> events() const noexcept;
	// Looks at everything there is (PhysicsWorld::stats): not for every frame of a large scene.
	[[nodiscard]] PhysicsDiagnostics diagnostics() const;
	// diagnostics().world.body_count alone, for a host that logs it every frame.
	[[nodiscard]] int body_count() const noexcept;
	// diagnostics().issues alone: why entities have no body. Costs nothing while there are none, so a host can ask every
	// frame and report them (the player's content problems and game log).
	[[nodiscard]] std::vector<EntityIssue> issues() const;
	// Changes whenever issues() would: an issue appears, changes or goes. Starts at 0 with none.
	[[nodiscard]] std::uint64_t issues_revision() const noexcept;
	[[nodiscard]] DebugGeometry debug_geometry(const DebugGeometryOptions& options = {}) const;
	[[nodiscard]] const WorldConfig& config() const noexcept;

private:
	struct Impl;
	explicit ScenePhysics(std::unique_ptr<Impl> impl) noexcept;
	std::unique_ptr<Impl> impl_;
};

} // namespace engine::physics
