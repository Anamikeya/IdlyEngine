#pragma once
#include <deque>
#include <engine/scene/Scene.hpp>
#include <functional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <variant>
namespace engine::commands {
enum class Capability : std::uint32_t { Inspect = 1, Edit = 2 };
struct Context {
    std::string actor;
    std::uint32_t grants = 0; // Trusted host sets this, never accept it from remote clients.
    bool allows(Capability p) const noexcept {
        return (grants & static_cast<std::uint32_t>(p)) != 0;
    }
};
struct CreateEntity {
    std::string name;
    Transform transform;
    EntityId parent = 0;
    EntityId requested_id = 0;
    Components components;
};
// Makes many entities as one command, each as a CreateEntity in this order would (Milestone 12, slice 1c): an import of
// 20,000 pieces is one batch, one commit and one undo step. A parent may be one made earlier in it, or later in the
// batch: count the IDs up from Scene::next_id() and name them in requested_id. At least one; Receipt::created lists all.
// An error of one of them names its place in the list, and as every refusal, changes nothing.
struct CreateEntities {
    std::vector<CreateEntity> entities;
};
struct DeleteEntity {
    EntityId id;
};
struct RenameEntity {
    EntityId id;
    std::string name;
};
struct SetTransform {
    EntityId id;
    Transform transform;
};
struct SetParent {
    EntityId id;
    EntityId parent;
};
struct ReplaceScene {
    SceneSnapshot snapshot;
};
// Component commands add or replace a component; an empty optional removes it.
struct SetMesh {
    EntityId id;
    std::optional<MeshComponent> mesh;
};
struct SetCamera {
    EntityId id;
    std::optional<CameraComponent> camera;
};
struct SetLight {
    EntityId id;
    std::optional<LightComponent> light;
};
// Copies the entity and its whole subtree, components included, under the same parent. Copies get new
// stable IDs in breadth-first order (Receipt::created, the copy of `id` first). An empty name keeps the
// original name for the copied root; descendants always keep theirs. Script properties naming an entity of the
// subtree name its copy; those naming anything else are kept. An interactive object's copy gets the next free key
// (next_free_key), and links to a key of the subtree follow that copy; without `keys` the copies have no key, and such
// links go.
struct DuplicateEntity {
    EntityId id;
    std::string name;
    bool keys = true;
};
struct SetRigidBody {
    EntityId id;
    std::optional<RigidBodyComponent> body;
};
// Replaces the entity's whole collider list; an empty list removes all colliders.
struct SetColliders {
    EntityId id;
    std::vector<ColliderComponent> colliders;
};
struct SetEnvironment {
    EntityId id;
    std::optional<EnvironmentComponent> environment;
};
// Replaces the entity's whole behavior list; an empty list removes them all.
struct SetBehaviors {
    EntityId id;
    std::vector<BehaviorComponent> behaviors;
};
struct SetParticleEmitter {
    EntityId id;
    std::optional<ParticleEmitterComponent> emitter;
};
struct SetAnimator {
    EntityId id;
    std::optional<AnimatorComponent> animator;
};
struct SetAttachToBone {
    EntityId id;
    std::optional<AttachToBoneComponent> attach;
};
struct SetRagdoll {
    EntityId id;
    std::optional<RagdollComponent> ragdoll;
};
struct SetScript {
    EntityId id;
    std::optional<ScriptComponent> script;
};
// ---- Instance sets (Milestone 12, slice 2a) ----
// The set as a whole: adds one, changes its own fields, or removes it. The three below edit its placements; they run in
// place and undo keeps only what they changed (InstanceList). The entity needs a mesh.
struct SetInstances {
    EntityId id;
    std::optional<InstancesComponent> instances;
};
// At the end of the set of entity `id`; no index moves. At least one.
struct AddInstances {
    EntityId id;
    std::vector<Transform> transforms;
};
// `indices`: at least one, in any order, each once. The set closes up: every later index moves down by the number of
// removed ones before it. One left with none stays, empty.
struct RemoveInstances {
    EntityId id;
    std::vector<std::uint32_t> indices;
};
// The transform of each index named, in the order they are named; no index moves.
struct SetInstanceTransforms {
    EntityId id;
    std::vector<std::uint32_t> indices;
    std::vector<Transform> transforms;
};
// ---- Interactive objects (Milestone 14, slice 2a) ----
// A key another entity has, and links that make a ring, are refused.
struct SetInteract {
    EntityId id;
    std::optional<InteractComponent> interact;
};
using Command = std::variant<CreateEntity, DeleteEntity, RenameEntity, SetTransform, SetParent,
                             ReplaceScene, SetMesh, SetCamera, SetLight, DuplicateEntity,
                             SetRigidBody, SetColliders, SetEnvironment, SetBehaviors, SetParticleEmitter,
                             SetAnimator, SetAttachToBone, SetRagdoll, SetScript, CreateEntities,
                             SetInstances, AddInstances, RemoveInstances, SetInstanceTransforms, SetInteract>;
struct CommandDescriptor {
    std::string_view name;
    Capability permission;
    std::string_view contract;
    std::string_view label; // What undo history calls it when the caller names nothing better.
};
std::span<const CommandDescriptor> registry() noexcept;
const CommandDescriptor &describe(const Command &) noexcept;
struct Receipt {
    std::uint64_t revision = 0;
    std::vector<EntityId> created;
    std::size_t changed_entities = 0;
};
class CommandBus final {
  public:
    // Told of each entity a committed change changed, as it was and as it is now; null where it did not exist.
    using ChangeListener = std::function<void(EntityId, const EntityRecord *before, const EntityRecord *after)>;

  private:
    struct Delta {
        EntityId id;
        std::optional<EntityRecord> before, after;
    };
    struct History {
        std::string name;
        std::vector<Delta> deltas;
    };
    Scene &scene_;
    std::uint64_t revision_ = 0;
    std::deque<History> undo_, redo_;
    std::size_t history_limit_;
    std::optional<History> open_; // Open transaction: what every execute since begin_transaction() changed.
    std::unordered_map<EntityId, std::size_t> open_at_; // Where an entity's delta is in open_.
    std::uint64_t recorded_ = 0, dropped_ = 0;
    bool executing_ = false, whole_scenes_ = false;
    ChangeListener listener_;
    void tell(const std::vector<Delta> &, bool backwards) const;
    void record(History);
    void merge_into_open(std::vector<Delta> deltas);
    History close_transaction();
    Result<void> authorize(const Context &, Capability) const;
    Result<Receipt> replay(const Context &, std::uint64_t, bool undo);
    // Puts what a step changed back (or forward again), in one commit of only that.
    Result<void> restore(const std::vector<Delta> &, bool backwards);
    // A batch that keeps every entity, ID and parent runs in place: only what it names is read, checked and
    // committed, so it costs what it changes rather than what the scene holds. The outcome is the whole-scene path's.
    // Moves alone (SetTransform) copy no record unless the bus keeps history.
    Result<Receipt> execute_in_place(std::span<const Command>, std::string_view name);
    Result<Receipt> execute_moves(std::span<const Command>, std::string_view name);
    // Any other batch without a ReplaceScene (Milestone 12, slice 1c): entities made, copied, removed and put under
    // others, mixed with changes in place. It copies the entities the batch names and commits those.
    Result<Receipt> execute_structural(std::span<const Command>, std::string_view name);
    // The way of every batch once, now of ReplaceScene alone: copies the scene, changes the copy, commits all of it.
    Result<Receipt> execute_whole_scene(std::span<const Command>, std::string_view name);
    // A committed change: the next revision, and the step for undo.
    Receipt finish(History history, Receipt receipt, std::size_t changed);

  public:
    explicit CommandBus(Scene &scene, std::size_t history_limit = 128);
    CommandBus(const CommandBus &) = delete;
    CommandBus &operator=(const CommandBus &) = delete;
    static constexpr std::size_t max_transaction = 256; // Commands in one batch; CreateEntities is one, however many it makes.
    // For tests: from now on every execute, undo, redo and abort copies and commits the whole scene, which is what the
    // incremental paths are compared with. The outcome is the same; only the cost and Scene::structure_revision() differ.
    void commit_whole_scenes(bool on) noexcept {
        whole_scenes_ = on;
    }
    std::uint64_t revision() const noexcept {
        return revision_;
    }
    std::size_t undo_size() const noexcept {
        return undo_.size();
    }
    std::size_t redo_size() const noexcept {
        return redo_.size();
    }
    // Counts the undo steps ever added; an observer compares it to learn that one was.
    std::uint64_t recorded() const noexcept {
        return recorded_;
    }
    // How many undo steps the bus keeps (0: none), and how many it has dropped, oldest first, to stay within that
    // (Milestone 12, fix F5). dropped() is for a host that needs only the count (and for tests): EditorSession keeps a
    // name per step, so it finds the dropped one by comparing its own step count with undo_size() instead.
    std::size_t history_limit() const noexcept {
        return history_limit_;
    }
    std::uint64_t dropped() const noexcept {
        return dropped_;
    }
    // The newest undo step's name; empty when there is none.
    std::string_view latest_name() const noexcept {
        return undo_.empty() ? std::string_view{} : std::string_view(undo_.back().name);
    }
    // One listener, told after each commit: an execute (in a transaction too), an undo, a redo, a transaction taken back
    // (Milestone 12, slice 1a: EditorSession knows what differs from the saved scene from it, without comparing scenes).
    // It must not run commands. A bus without history keeps no record of what it changed, so it tells of nothing.
    void on_change(ChangeListener listener) {
        listener_ = std::move(listener);
    }
    // For a host whose history also holds other kinds of step: a new step of another kind ends the redo chain here too.
    void discard_redo() noexcept {
        redo_.clear();
    }
    // Forgets every undo and redo step, as after opening a document (Milestone 11). The scene, the revision and recorded()
    // are kept, so whoever compares them sees no change. Refused while a transaction is open: its step would be lost half made.
    Result<void> clear_history();
    // Everything executed until end_transaction() becomes one undo step, while each execute still validates and commits,
    // so a live drag is drawn as it happens. Undo and redo are refused meanwhile. A transaction that changes nothing
    // adds no step and keeps the redo history. A bus without history has nothing to merge, so these only track the state.
    bool in_transaction() const noexcept {
        return open_.has_value();
    }
    Result<void> begin_transaction(std::string name);
    Result<void> end_transaction();
    // Restores what the open transaction changed. Refused on a bus without history: it keeps no record to restore from.
    Result<Receipt> abort_transaction(const Context &);
    Result<SceneSnapshot> inspect(const Context &) const;
    // `name` labels the undo step; empty uses the first command's label. Ignored inside a transaction, which has its own.
    Result<Receipt> execute(const Context &, std::uint64_t expected_revision,
                            std::span<const Command>, std::string_view name = {});
    Result<Receipt> execute(const Context &c, std::uint64_t r, Command cmd, std::string_view name = {}) {
        return execute(c, r, std::span<const Command>(&cmd, 1), name);
    }
    Result<Receipt> undo(const Context &c, std::uint64_t r) {
        return replay(c, r, true);
    }
    Result<Receipt> redo(const Context &c, std::uint64_t r) {
        return replay(c, r, false);
    }
};
} // namespace engine::commands
