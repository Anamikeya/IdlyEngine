#pragma once
#include <array>
#include <cstdint>
#include <engine/core/Result.hpp>
#include <engine/ecs/World.hpp>
#include <functional>
#include <iosfwd>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>
namespace engine::commands {
class CommandBus;
}
namespace engine {
using EntityId = std::uint64_t;
struct Vec3 {
    double x = 0, y = 0, z = 0;
    bool operator==(const Vec3 &) const = default;
};
struct Quaternion {
    double x = 0, y = 0, z = 0, w = 1;
    bool operator==(const Quaternion &) const = default;
};
struct Transform {
    Vec3 position;
    Quaternion rotation;
    Vec3 scale{1, 1, 1};
    bool operator==(const Transform &) const = default;
};
struct StableId {
    EntityId value;
};
struct Name {
    std::string value;
};
struct Parent {
    EntityId value = 0;
};
struct WorldTransform {
    std::array<double, 16> matrix{};
};
// ---- Authoring components. Each is optional per entity and part of the entity record, so commands,
// undo/redo, play-mode copies and scene files carry them like the transform. Colors are sRGB in [0, 1]
// as picked in the editor; hosts convert to linear for rendering.
enum class BuiltinMesh : std::uint8_t { Cube = 1, Sphere = 2, Plane = 3 }; // Unit size, centered at the origin.
// A reference to an imported asset: its stable ID, and its path in the asset folder for when the ID is gone
// (a deleted .meta). Both empty, or both set. The scene never loads anything; hosts resolve references.
struct AssetRef {
    std::uint64_t id = 0;
    std::string path;
    bool empty() const noexcept { return id == 0; }
    bool operator==(const AssetRef &) const = default;
};
inline constexpr std::size_t max_asset_path_bytes = 1024;
// A material asset for one part of a model, overriding `MeshComponent::material` and the part's own material.
struct MaterialSlot {
    std::uint32_t slot = 0; // Index of the model's part; 0 for a built-in mesh.
    AssetRef material;
    bool operator==(const MaterialSlot &) const = default;
};
inline constexpr std::size_t max_material_slots = 64;
struct MeshComponent {
    BuiltinMesh mesh = BuiltinMesh::Cube; // Ignored while mesh_asset is set.
    Vec3 color{0.53, 0.78, 0.96}; // Tints the material.
    double roughness = 0.65, metallic = 0; // Models carry their own; these apply to built-in meshes and OBJ files.
    AssetRef mesh_asset; // Empty: draw the built-in mesh.
    AssetRef texture;    // Empty: the model's own base color image, if any.
    AssetRef material;   // Material asset for the whole mesh. Empty: the model's own, or the values above.
    std::vector<MaterialSlot> material_slots; // Ascending by slot, each at most once.
    double uv_scale_u = 1, uv_scale_v = 1; // Tiling, multiplied with the material's.
    bool operator==(const MeshComponent &) const = default;
};
// Looks down the entity's local -Z axis. The entity's world transform must be rigid (no scale) to render.
struct CameraComponent {
    double vertical_fov_degrees = 60, near_plane = 0.1, far_plane = 1000;
    bool primary = true; // Play mode renders through the first primary camera, by entity ID.
    bool operator==(const CameraComponent &) const = default;
};
enum class LightType : std::uint8_t { Directional = 1, Point = 2, Spot = 3 };
// Directional and spot lights shine along the entity's local -Z axis; point and spot lights emit from its position.
struct LightComponent {
    LightType type = LightType::Directional;
    Vec3 color{1, 1, 1};
    double intensity = 100000; // Directional: lux. Point and spot: lumens.
    double range = 10;         // Point and spot falloff radius in meters.
    double inner_cone_degrees = 25, outer_cone_degrees = 35; // Spot half angles; 0 <= inner <= outer <= 90.
    bool cast_shadows = false;
    bool operator==(const LightComponent &) const = default;
};
// How a scene is lit and exposed; the first one by entity ID applies. A scene without one uses the defaults below.
enum class EnvironmentSource : std::uint8_t { None = 0, Procedural = 1, Image = 2 };
enum class ToneMapping : std::uint8_t { Aces = 1, Filmic = 2, Agx = 3, PbrNeutral = 4, Linear = 5 };
enum class ShadowQuality : std::uint8_t { Off = 0, Low = 1, Medium = 2, High = 3 };
struct EnvironmentComponent {
    EnvironmentSource source = EnvironmentSource::Procedural;
    AssetRef image; // Equirectangular .hdr, for EnvironmentSource::Image.
    Vec3 sky_color{0.32, 0.5, 0.82}, horizon_color{0.78, 0.84, 0.92}, ground_color{0.3, 0.27, 0.24}; // Procedural sky.
    double intensity = 25000;  // Image-based lighting strength, in lux for a white sky.
    double rotation_degrees = 0; // Around +Y.
    bool show_skybox = true;
    double ev100 = 15; // Camera exposure. Sunny 16 is about 15; a lit room about 6.
    ToneMapping tone_mapping = ToneMapping::Aces;
    ShadowQuality shadow_quality = ShadowQuality::Medium;
    double shadow_distance = 60; // Meters from the camera that directional shadows cover.
    bool ambient_occlusion = true, bloom = true;
    bool operator==(const EnvironmentComponent &) const = default;
};
// Physics body simulated in Play mode. An entity with colliders but no body is a static collider.
enum class BodyKind : std::uint8_t { Static = 1, Kinematic = 2, Dynamic = 3 };
struct RigidBodyComponent {
    BodyKind kind = BodyKind::Dynamic;
    Vec3 linear_velocity, angular_velocity; // Initial world-space velocities (m/s, rad/s) when Play starts.
    double linear_damping = 0, angular_damping = 0, gravity_scale = 1;
    bool enable_sleep = true, is_bullet = false;
    bool lock_rotation = false; // Keeps a dynamic body upright, as a character's capsule must be.
    bool operator==(const RigidBodyComponent &) const = default;
};
// Collision shape placed in the entity's unscaled local frame; the physics bridge applies world scale.
// Box uses half_extents; sphere uses radius; capsule uses radius and half_height (segment along local Y).
// Milestone 10: Mesh and Hull take their shape from `model`'s triangles when Play builds the body: Mesh as they are
// (static only: no body, or a static one), Hull as their convex hull (static, kinematic or dynamic). Both are placed
// by center and rotation, as the other shapes are. A skinned model cannot be either.
enum class ColliderShape : std::uint8_t { Sphere = 1, Box = 2, Capsule = 3, Mesh = 4, Hull = 5 };
struct ColliderComponent {
    ColliderShape shape = ColliderShape::Box;
    AssetRef model; // Mesh and Hull: the model whose triangles they are made of. Empty for the other shapes.
    Vec3 center;
    Quaternion rotation;
    Vec3 half_extents{0.5, 0.5, 0.5};
    double radius = 0.5, half_height = 0.5;
    double density = 1000, friction = 0.6, restitution = 0; // kg/m^3; restitution in [0, 1].
    bool sensor = false; // Detects overlaps without colliding.
    bool events = false; // Reports contact, hit and sensor events for this collider.
    // Collision filter: two colliders touch when each one's mask has a bit of the other's category. Raycasts use it too.
    std::uint64_t category = ~std::uint64_t(0), mask = ~std::uint64_t(0);
    bool operator==(const ColliderComponent &) const = default;
};
inline constexpr std::size_t max_colliders_per_entity = 64;
// Named numeric settings a runtime system reads when Play starts. The scene gives them no meaning, so a project
// pays nothing for systems it does not use. Type and keys: 1..32 of [a-z0-9_].
struct BehaviorComponent {
    std::string type;
    std::vector<std::pair<std::string, double>> values; // Each key at most once.
    bool operator==(const BehaviorComponent &) const = default;
};
inline constexpr std::size_t max_behaviors_per_entity = 16, max_behavior_values = 32;
// Plays a particle effect asset (.effect) at the entity. Particles are visual only: they never touch physics,
// gameplay or the scene, so a run plays the same with or without them.
struct ParticleEmitterComponent {
    AssetRef effect;       // Empty: nothing is emitted.
    bool auto_play = true; // Starts by itself in Play and in the editor's preview. Off: only gameplay fires it.
    bool loop = true;      // Starts again each time the effect's duration ends.
    double rate_scale = 1; // Multiplies the effect's rate and bursts; within [0, 1000].
    bool operator==(const ParticleEmitterComponent &) const = default;
};
// Plays a clip of a skinned or animated model on the entity's own model. The pose is visual and lives in the animation
// runtime, never in the scene (Milestone 5, D1); gameplay changes clips at run time without editing this.
struct AnimatorComponent {
    AssetRef clips;        // The model whose clips play. Empty: the entity's own model. Another model's clips play on
                           // the joints whose names match.
    std::string clip;      // Played from the start. Empty: the model rests until gameplay plays something.
    double speed = 1;      // Multiplies time; within [-10, 10]. Negative plays backwards.
    bool loop = true;
    double start_time = 0; // Seconds into the clip where playing starts; within [0, 3600].
    bool preview = true;   // Plays in the editor while editing. Off: it holds still (at its start when first shown).
    // An animation graph (.animgraph, Milestone 11) that picks the clips instead of `clip`, `loop` and `start_time`.
    // Empty: the authored clip plays. Written as its own ANIMGRAPH record, only when set.
    AssetRef graph;
    bool operator==(const AnimatorComponent &) const = default;
};
inline constexpr std::size_t max_clip_name_bytes = 256;
// Draws the entity, and what is under it, on a joint of its parent's skeleton: its transform is relative to that joint.
// Resolved when a frame is drawn, never written to the scene (D2). Physics and gameplay see the plain parent transform.
struct AttachToBoneComponent {
    std::string bone; // A joint name of the parent's model: 1 to 256 bytes. Unknown names leave it on the parent.
    bool operator==(const AttachToBoneComponent &) const = default;
};
// How one bone of a ragdoll is treated, over what is generated for it (D7).
enum class RagdollBody { Auto, Own, None };
struct RagdollBone {
    std::string bone;              // A joint of the entity's model: 1 to 256 bytes.
    RagdollBody body = RagdollBody::Auto; // Own: a body of its own. None: neither body nor capsule; it follows its parent.
    double radius = 0;             // Of its capsule, meters within [0, 100]. 0: sized from the skin.
    double density = 0;            // kg/m^3 within [0, 100000]. 0: the ragdoll's.
    double swing_degrees = -1;     // How far it swings from its rest direction, within [0, 180]. -1: the ragdoll's.
    double twist_degrees = -1;     // How far it turns about itself either way, within [0, 178]. -1: the ragdoll's.
    bool operator==(const RagdollBone &) const = default;
};
inline constexpr std::size_t max_ragdoll_bones = 256;
enum class RagdollTrigger { OnDeath, OnDemand, Never };
// Turns the entity's skinned model into jointed bodies that fall from its pose (Milestone 5, D7). The bodies are
// generated from the skeleton when it happens and live in the run's physics, never in the scene: a capsule per long
// enough bone, ball joints with cone and twist limits. Hands and feet ride on the bones above them.
struct RagdollComponent {
    RagdollTrigger trigger = RagdollTrigger::OnDeath; // On demand: only when gameplay or the editor asks.
    double density = 1000;       // kg/m^3 of every part, within [1, 100000]: water's, which a body is close to.
    double swing_degrees = 40;   // Within [0, 180].
    double twist_degrees = 20;   // Within [0, 178].
    double joint_friction = 0.5; // How much the joints resist turning, within [0, 10]: a fraction of each part's weight.
    std::vector<RagdollBone> bones; // Settings for single bones, each at most once.
    bool operator==(const RagdollComponent &) const = default;
};
// A script property's value as the scene stores it (Milestone 6, D6). The scene gives it no meaning beyond its type:
// number, boolean, text, vector, color, entity or asset, in that order of the variant.
struct ScriptColor {
    double r = 1, g = 1, b = 1, a = 1; // sRGB in [0, 1]; alpha is linear.
    bool operator==(const ScriptColor &) const = default;
};
struct EntityLink {
    EntityId id = 0; // 0: none. May name an entity that no longer exists; the runtime reports it when used.
    bool operator==(const EntityLink &) const = default;
};
using ScriptValue = std::variant<double, bool, std::string, Vec3, ScriptColor, EntityLink, AssetRef>;
struct ScriptProperty {
    std::string name; // A Lua name: a letter or '_', then letters, digits or '_'; 1 to 64 bytes.
    ScriptValue value;
    bool operator==(const ScriptProperty &) const = default;
};
inline constexpr std::size_t max_script_properties = 64, max_script_text_bytes = 4096;
// Runs a Lua script asset (.lua) on the entity in Play and Simulate (Milestone 6). It holds only the values that differ
// from the script's defaults, so a default changed in the script reaches every entity that kept it. Text values are
// one line: no control characters.
struct ScriptComponent {
    AssetRef script;                        // Empty: nothing runs.
    std::vector<ScriptProperty> properties; // Each name at most once.
    const ScriptProperty *find(std::string_view property) const noexcept {
        for (const auto &p : properties)
            if (p.name == property)
                return &p;
        return nullptr;
    }
    bool operator==(const ScriptComponent &) const = default;
};
// The placements of an instance set, in order (Milestone 12, slice 2a): a value, as a vector of Transform is, whose copies
// share what they hold. The placements lie in blocks of at most block_size that nothing writes to once they are made; a
// change makes new blocks where it changes something and keeps the others. So copying a record, a scene or an undo step
// costs nothing of the set's size, an undo step keeps alive only the blocks its edit replaced, comparing two lists looks
// only into blocks they do not share, and whether the placements are valid is asked of a block once, when it is made.
class InstanceList {
    struct Block {
        std::vector<Transform> items;             // Never empty.
        std::size_t invalid = 0, mirrored = 0;    // The first a scene refuses, and the first with a scale not above 0; items.size(): none.
        double reach = 0;                         // The largest number of any position or scale, without its sign.
    };
    struct Part {
        std::shared_ptr<const Block> block;
        std::size_t end = 0; // The index after its last.
    };
    std::shared_ptr<const std::vector<Part>> parts_; // Null: empty.
    std::uint64_t numbering_ = 0;
    static std::shared_ptr<const Block> make_block(std::vector<Transform>);
    static void push(std::vector<Part> &, std::shared_ptr<const Block>);
    void take(std::vector<Part>);
    std::optional<std::size_t> first(std::size_t Block::*) const noexcept;

  public:
    static constexpr std::size_t block_size = 128;
    InstanceList() = default;
    explicit InstanceList(std::span<const Transform> placements);
    std::size_t size() const noexcept {
        return parts_ ? parts_->back().end : 0;
    }
    bool empty() const noexcept {
        return !parts_;
    }
    const Transform &operator[](std::size_t index) const; // Below size(). Good until the list changes or goes.
    // Calls `read(std::size_t index, const Transform &)` for each, in order: faster than by index.
    template <class Read> void for_each(Read &&read) const {
        std::size_t index = 0;
        if (parts_)
            for (const auto &part : *parts_)
                for (const auto &placement : part.block->items)
                    read(index++, placement);
    }
    // Calls `read(std::size_t first, std::shared_ptr<const std::vector<Transform>>)` for each block, in order, `first` being
    // the index of its first placement. An unchanged block is the same pointer in every copy of the list, so a system that
    // mirrors placements holds the blocks it has built from and builds again only for those that are new (Milestone 12, slice 4).
    template <class Read> void for_each_block(Read &&read) const {
        std::size_t first = 0;
        if (parts_)
            for (const auto &part : *parts_) {
                read(first, std::shared_ptr<const std::vector<Transform>>(part.block, &part.block->items));
                first = part.end;
            }
    }
    void append(std::span<const Transform>);
    // `ascending`: indices below size(), each once. Those after a removed one move down.
    void remove(std::span<const std::uint32_t> ascending);
    void set(std::span<const std::uint32_t> ascending, std::span<const Transform> values); // One value for each index.
    // Kept by append() and set(), which move no index, and new after a removal: with it Scene knows whether an index still
    // means the placement it did (Scene::instance_revision). Not content: neither compared nor saved.
    std::uint64_t numbering() const noexcept {
        return numbering_;
    }
    InstanceList renumbered() const; // The same placements, numbered anew.
    // The first a scene refuses (a number that is not finite, a rotation not of unit length, a scale of 0).
    std::optional<std::size_t> first_invalid() const noexcept {
        return first(&Block::invalid);
    }
    // The first with a scale that is not above 0 on every axis.
    std::optional<std::size_t> first_mirrored() const noexcept {
        return first(&Block::mirrored);
    }
    // No position or scale has a number further from 0.
    double reach() const noexcept;
    // Appends to `changed`, ascending, the indices whose placement is not the one `before` has there, looking only into
    // blocks the two do not share. False, with nothing appended, when placements came or went between the two or they are
    // cut into blocks differently: then any may have changed.
    bool changes_since(const InstanceList &before, std::vector<std::uint32_t> &changed) const;
    // How many of its placements lie in blocks the other list holds too: what the two keep in memory once.
    std::size_t shared_with(const InstanceList &) const;
    bool operator==(const InstanceList &) const; // By placements, however they are cut into blocks.
};
inline constexpr std::size_t max_instances_per_set = 65536, max_instances_per_scene = 200000;
// What an instance set collides with, per placement: nothing, the mesh's box, its convex hull or its triangles.
enum class InstanceCollision : std::uint8_t { None = 0, Box = 1, Hull = 2, Mesh = 3 };
// The entity's MeshComponent, which it needs, placed many times without an entity each (Milestone 12, decision 1). The
// placements are relative to the entity and are addressed by their index. Edited by commands::AddInstances,
// RemoveInstances and SetInstanceTransforms.
struct InstancesComponent {
    InstanceCollision collide = InstanceCollision::None; // Mesh needs scales above 0.
    bool cast_shadows = true;
    InstanceList placements;
    bool operator==(const InstancesComponent &) const = default;
};
// ---- Interactive objects (Milestone 14, slice 2a) ----
inline constexpr std::size_t max_interact_states = 16, max_interact_links = 16, max_interact_key_bytes = 64;
struct ObjectStateValue {
    std::string state, value;
    bool operator==(const ObjectStateValue &) const = default;
};
// The entity's `state` follows the state `other` of the entity whose key is `key`. That entity need not be there.
struct ObjectLink {
    std::string state, key, other;
    bool operator==(const ObjectLink &) const = default;
};
// What an object file (engine/assets/object_file.h) says of its kind holds for this entity.
struct InteractComponent {
    AssetRef object;
    std::string key;                      // Its name in saves and tests: unique in the scene, or empty.
    std::vector<ObjectStateValue> states; // Where it does not start as the file says; each state once.
    std::vector<ObjectLink> links;        // Each own state once, and never in a ring.
    bool operator==(const InteractComponent &) const = default;
};
// What names a key, a state or a value: 1 to 64 letters, digits or '_', not starting with a digit.
bool valid_interact_name(std::string_view name) noexcept;
// The key a copy of `key` gets: "chair" gives "chair_2", then "chair_3"; "chair_7" gives "chair_8". The first not taken.
std::string next_free_key(std::string_view key, const std::function<bool(const std::string &)> &taken);
struct Components {
    std::optional<MeshComponent> mesh;
    std::optional<CameraComponent> camera;
    std::optional<LightComponent> light;
    std::optional<RigidBodyComponent> body;
    std::vector<ColliderComponent> colliders;
    std::optional<EnvironmentComponent> environment;
    std::vector<BehaviorComponent> behaviors; // Each type at most once.
    std::optional<ParticleEmitterComponent> emitter;
    std::optional<AnimatorComponent> animator;
    std::optional<AttachToBoneComponent> attach;
    std::optional<RagdollComponent> ragdoll;
    std::optional<ScriptComponent> script;
    std::optional<InstancesComponent> instances;
    std::optional<InteractComponent> interact;
    bool operator==(const Components &) const = default;
};
struct EntityRecord {
    EntityId id = 0;
    std::string name;
    EntityId parent = 0;
    Transform transform;
    Components components;
    bool operator==(const EntityRecord &) const = default;
};
struct SceneSnapshot {
    EntityId next_id = 1;
    std::vector<EntityRecord> entities;
    bool operator==(const SceneSnapshot &) const = default;
};
// One entity of a scene, read where it is instead of copied (Milestone 12, slice 1a): what Scene::for_each() and view()
// give. Everything it returns is the scene's own, valid until the scene's next commit; owner thread only.
class EntityView {
    flecs::entity entity_;
    EntityId id_ = 0;
    friend class Scene;
    EntityView(flecs::entity entity, EntityId id) : entity_(entity), id_(id) {}

  public:
    EntityId id() const noexcept { return id_; }
    const std::string &name() const;
    EntityId parent() const;
    const Transform &transform() const;
    // The component, or nullptr when the entity has none. Colliders and behaviors are lists: the two below.
    template <class Component> const Component *get() const {
        static_assert(!std::is_same_v<Component, ColliderComponent> && !std::is_same_v<Component, BehaviorComponent>, "colliders() or behaviors()");
        return entity_.try_get<Component>();
    }
    std::span<const ColliderComponent> colliders() const;
    std::span<const BehaviorComponent> behaviors() const;
};
class Scene;
// What a scene's commits did to transforms since its reader last looked (Milestone 12, slice 1b), so a system following
// them pays for what moved and not for what the scene holds. Scene::watch() gives one; each reader has its own, clears
// it when it has read it, and lets go of it to stop. Whatever is not read is kept, at most once per entity.
class TransformWatch {
    std::uint64_t scene_ = 0;
    friend class Scene;

  public:
    enum class What { Worlds, Locals }; // Which of the two below is gathered.
    // Worlds: every entity whose world transform changed, and every new one. Every commit but the replacing of a whole
    // scene lists everything under what moved, also an entity whose own move kept it where it was.
    std::unordered_set<EntityId> worlds;
    // Locals: every entity whose local transform changed, with what it was before the first change; empty for an entity
    // that was not there then. An entity removed since is listed too, with what it was.
    std::map<EntityId, std::optional<Transform>> locals;
    What what = What::Worlds;
    // Whether it watches this scene: false once that scene is gone, whatever took its place in memory.
    bool of(const Scene &) const noexcept;
};
class Scene final {
    ecs::World world_;
    std::map<EntityId, flecs::entity_t> entities_;
    // Ascending; rebuilt by commit(), kept by commit_in_place() and commit_transforms(), and by commit_structure() for
    // the parents it touches.
    std::map<EntityId, std::vector<EntityId>> children_;
    EntityId next_id_ = 1;
    std::uint64_t structure_revision_ = 0;
    std::uint64_t revision_ = 0;
    std::uint64_t identity_ = 0; // No two scenes share it.
    std::size_t instances_ = 0;  // Placements in all instance sets, at most max_instances_per_scene.
    std::map<std::string, EntityId, std::less<>> keys_; // Of the interactive objects that have one.
    mutable std::vector<std::weak_ptr<TransformWatch>> watches_;
    friend class commands::CommandBus;
    friend class TransformWatch;
    // Told by every commit as it writes: a world transform worked out, a local one replaced (`was` empty: a new entity).
    void note_world(EntityId) const;
    void note_local(EntityId, const std::optional<Transform> &was) const;
    Result<void> commit(const SceneSnapshot &);
    // The command bus's paths for changes that keep every entity, ID and parent: names, transforms and components.
    // Each checks the changed entities as validate() checks a scene, then the world transforms of their subtrees, and
    // reads and writes nothing else, so its cost is that of what changed, not of the scene. The outcome is the same as
    // commit() of the whole scene with those changes.
    Result<void> commit_in_place(const std::map<EntityId, EntityRecord> &changed);
    Result<void> commit_transforms(const std::map<EntityId, Transform> &moved);
    // The bus's path for any other change (Milestone 12, slice 1c): entities that come or go, take another parent, and
    // what the two above do, in one commit. It checks and writes only what `changes` names, what lies under it and the
    // lists of children it touches; refusals, their order and the outcome are those of commit() with the whole scene. One
    // difference in what is counted: transforms alone keep the structure revision here, as they do in place.
    struct Change {
        EntityId id = 0;
        const EntityRecord *now = nullptr; // As it is to be; null: removed.
    };
    Result<void> commit_structure(std::span<const Change> changes, EntityId next_id); // Ascending by ID, each once.
    // Writes a new entity, or what differs in one that is there. True when more than its transform did.
    bool write(const EntityRecord &);
    // The scene's placements with `now` (null: removed) in place of what the entity is, added to `count`.
    void count_instances(EntityId, const EntityRecord *now, std::size_t &count) const;
    // Refuses a key two entities would have, and links that would make a ring, with `changes` made. It looks at what
    // changes and at what that is linked with.
    Result<void> check_interacts(std::span<const Change> changes) const;
    void forget_key(EntityId, flecs::entity);
    // Whether the entity is there and is exactly this, without copying it.
    bool holds(const EntityRecord &) const;
    // The world transforms of what moves, and of everything under it, with `moved` as their new local transforms.
    struct MovedWorld {
        EntityId id = 0;
        flecs::entity_t native = 0;
        WorldTransform world;
    };
    Result<std::vector<MovedWorld>> moved_worlds(const std::map<EntityId, Transform> &moved) const;
    // Refuses an instance set that would have a placement without a finite world matrix, among the sets that move
    // (`worlds`) and those `changes` names (ascending by ID); the others are as they were checked.
    Result<void> check_placed(std::span<const MovedWorld> worlds, std::span<const Change> changes) const;
    void require_owner() const; // Throws on any other thread, as snapshot() does.

  public:
    static constexpr std::size_t max_entities = 100000;
    // The ID the next new entity gets. A bulk create counts up from it to name its entities, so that later ones can have
    // earlier ones for parents (commands::CreateEntities).
    EntityId next_id() const noexcept {
        return next_id_;
    }
    Scene();
    Scene(const Scene &) = delete;
    Scene &operator=(const Scene &) = delete;
    bool on_owner_thread() const noexcept {
        return world_.on_owner_thread();
    }
    std::size_t size() const noexcept {
        return entities_.size();
    }
    std::optional<EntityRecord> inspect(EntityId) const;
    SceneSnapshot snapshot() const;
    std::optional<WorldTransform> world_transform(EntityId) const;
    // An entity's local transform or parent, without copying the rest of it; nullopt when there is no such entity.
    std::optional<Transform> local_transform(EntityId) const;
    std::optional<EntityId> parent_of(EntityId) const;
    // ---- Reads without a snapshot (Milestone 12, slice 1a). A snapshot copies every record; at 20,000 entities that
    // is over 10 ms, so whoever wants only a part of the scene reads it through these. ----
    bool contains(EntityId id) const noexcept {
        return entities_.contains(id);
    }
    // Every entity's ID, ascending: a snapshot's order.
    std::vector<EntityId> ids() const;
    // The first entity by ID with this name; 0 when there is none. Looks at every name.
    EntityId find_by_name(std::string_view name) const;
    // The entity whose interactive object has this key; 0 when there is none. Looked up, not searched for.
    EntityId find_by_key(std::string_view key) const;
    std::optional<EntityView> view(EntityId) const;
    // Calls `read(const EntityView &)` for every entity, ascending by ID. When it returns a bool, false ends the pass.
    // It must not change the scene.
    template <class Read> void for_each(Read &&read) const {
        require_owner();
        for (const auto &[id, native] : entities_) {
            const EntityView entity(world_.native().entity(native), id);
            if constexpr (std::is_same_v<std::invoke_result_t<Read &, const EntityView &>, bool>) {
                if (!read(entity))
                    return;
            } else
                read(entity);
        }
    }
    // The entities with a component (ColliderComponent, BehaviorComponent: with at least one), ascending.
    template <class Component> std::vector<EntityId> with() const {
        std::vector<EntityId> out;
        for_each([&](const EntityView &e) {
            bool has;
            if constexpr (std::is_same_v<Component, ColliderComponent>)
                has = !e.colliders().empty();
            else if constexpr (std::is_same_v<Component, BehaviorComponent>)
                has = !e.behaviors().empty();
            else
                has = e.template get<Component>() != nullptr;
            if (has)
                out.push_back(e.id());
        });
        return out;
    }
    // Changes when an entity is created, removed, renamed or reparented or a component changes, and not when only
    // transforms do. No two scenes share a value, so a system mirroring components may skip its scan while it stands.
    std::uint64_t structure_revision() const noexcept {
        return structure_revision_;
    }
    // Changes with every committed change, transforms included. Like the structure revision, no two scenes share a value.
    std::uint64_t revision() const noexcept {
        return revision_;
    }
    // Which numbering of an instance set's placements holds: it changes whenever an index that a placement had under it may
    // have come to mean another placement or none. So a removal gives a new one, and so do undoing a removal, undoing
    // an addition, redoing a removal, and other placements in the set's place (SetInstances, ReplaceScene, their undo and
    // redo). It stays when placements are added or changed, when an addition is redone, and when an empty set gets
    // placements, by undo of the removal that emptied it too. Whoever kept indices compares it before using them; it does
    // not tell that a set changed (revision() does). 0: no such entity, or no set. No two sets share a value. Not content:
    // neither saved nor compared.
    std::uint64_t instance_revision(EntityId) const;
    // Placements in all of the scene's instance sets.
    std::size_t instance_count() const noexcept {
        return instances_;
    }
    // From now on the watch gathers what commits do to transforms. Owner thread only, as commits are.
    std::shared_ptr<TransformWatch> watch(TransformWatch::What) const;
    // The children of an entity (0: the roots), ascending; nullptr when it has none. Valid until the next commit.
    const std::vector<EntityId> *children_of(EntityId id) const noexcept {
        const auto it = children_.find(id);
        return it == children_.end() ? nullptr : &it->second;
    }
    ecs::World &ecs() noexcept {
        return world_;
    } // Trusted engine systems only.
    const ecs::World &ecs() const noexcept {
        return world_;
    }
    // The Flecs entity of a stable ID, for trusted systems attaching runtime components; 0 when there is none.
    flecs::entity_t native(EntityId id) const noexcept {
        const auto it = entities_.find(id);
        return it == entities_.end() ? 0 : it->second;
    }
    static Result<void> validate(const SceneSnapshot &);
};
inline bool TransformWatch::of(const Scene &scene) const noexcept {
    return scene_ == scene.identity_;
}
// Text scene format, docs/architecture/006-scene-format.md. Writes the current version; reads 1..current.
inline constexpr unsigned scene_format_version = 8;
// The most bytes a scene file may have: read_scene stops there and says so, and write_scene refuses a scene that would
// be longer, writing nothing, so the engine never saves a file it cannot open again. 256 MiB, the most the player reads
// of a scene (a pack's or a folder's): 2,684 bytes an entity at max_entities, where a 100,000-entity district with
// 256-byte names and a material on every mesh writes about 733.
inline constexpr std::size_t max_scene_file_bytes = std::size_t(256) * 1024 * 1024;
Result<void> write_scene(std::ostream &, const SceneSnapshot &);
Result<SceneSnapshot> read_scene(std::istream &);
} // namespace engine
