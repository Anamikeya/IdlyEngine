#include <algorithm>
#include <array>
#include <engine/commands/CommandBus.hpp>
#include <iterator>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <type_traits>
namespace engine::commands {
namespace {
constexpr std::array<CommandDescriptor, 25> descriptors{
    {{"entity.create", Capability::Edit, "name, transform, parent, optional new stable ID, components", "Create Entity"},
     {"entity.delete", Capability::Edit, "stable ID; deletes subtree", "Delete Entity"},
     {"entity.rename", Capability::Edit, "stable ID, name", "Rename Entity"},
     {"transform.set", Capability::Edit, "stable ID, finite local TRS", "Change Transform"},
     {"hierarchy.reparent", Capability::Edit, "stable ID, parent; preserves local transform", "Reparent Entity"},
     {"scene.replace", Capability::Edit, "validated versioned snapshot", "Replace Scene"},
     {"component.mesh.set", Capability::Edit, "stable ID, built-in mesh and surface, or none to remove", "Change Mesh"},
     {"component.camera.set", Capability::Edit, "stable ID, perspective lens and primary flag, or none to remove", "Change Camera"},
     {"component.light.set", Capability::Edit, "stable ID, light type, color, intensity, range, or none to remove", "Change Light"},
     {"entity.duplicate", Capability::Edit, "stable ID, optional name for the copy; copies the subtree with new IDs", "Duplicate Entity"},
     {"component.body.set", Capability::Edit, "stable ID, rigid body kind and initial motion, or none to remove", "Change Rigid Body"},
     {"component.colliders.set", Capability::Edit, "stable ID, complete collider list (empty removes all)", "Change Colliders"},
     {"component.environment.set", Capability::Edit, "stable ID, environment lighting, exposure and shadow settings, or none to remove", "Change Environment"},
     {"component.behaviors.set", Capability::Edit, "stable ID, complete behavior list (empty removes all)", "Change Behaviors"},
     {"component.emitter.set", Capability::Edit, "stable ID, particle effect, auto play, loop and rate scale, or none to remove", "Change Particle Emitter"},
     {"component.animator.set", Capability::Edit, "stable ID, clip source model, clip, speed, loop, start time and edit preview, or none to remove", "Change Animator"},
     {"component.attach.set", Capability::Edit, "stable ID, joint name of the parent's model, or none to remove", "Change Attach To Bone"},
     {"component.ragdoll.set", Capability::Edit, "stable ID, ragdoll trigger, density, joint limits and friction, and settings per bone, or none to remove", "Change Ragdoll"},
     {"component.script.set", Capability::Edit, "stable ID, script asset and the property values that differ from its defaults, or none to remove", "Change Script"},
     {"entity.create_many", Capability::Edit, "a list of entity.create, at least one, made in its order", "Create Entities"},
     {"component.instances.set", Capability::Edit, "stable ID, instance set (collision, shadows, placements), or none to remove; needs a mesh", "Change Instance Set"},
     {"instances.add", Capability::Edit, "stable ID of a set, finite TRS each, at least one; appended", "Add Instances"},
     {"instances.remove", Capability::Edit, "stable ID of a set, indices, each once; later indices move down", "Remove Instances"},
     {"instances.set", Capability::Edit, "stable ID of a set, indices, each once, and a finite TRS for each", "Change Instances"},
     {"component.interact.set", Capability::Edit, "stable ID, object file, key (unique in the scene, or empty), states that differ from the file's, links, or none to remove",
      "Change Interactive Object"}}};
struct Guard {
    bool &busy;
    explicit Guard(bool &b) : busy(b) {
        busy = true;
    }
    ~Guard() {
        busy = false;
    }
};
using Records = std::map<EntityId, EntityRecord>;
Records records(const SceneSnapshot &s) {
    Records r;
    for (const auto &e : s.entities)
        r.emplace(e.id, e);
    return r;
}
SceneSnapshot snapshot(const Records &r, EntityId next) {
    SceneSnapshot s;
    s.next_id = next;
    s.entities.reserve(r.size());
    for (const auto &[id, e] : r) {
        (void)id;
        s.entities.push_back(e);
    }
    return s;
}
SceneSnapshot snapshot(Records &&r, EntityId next) {
    SceneSnapshot s;
    s.next_id = next;
    s.entities.reserve(r.size());
    for (auto &entry : r)
        s.entities.push_back(std::move(entry.second));
    return s;
}
std::optional<EntityRecord> get(const Records &r, EntityId id) {
    auto i = r.find(id);
    if (i == r.end())
        return std::nullopt;
    return i->second;
}
// Commands that change one entity's name, transform or a component, and nothing that adds, removes or moves
// entities in the hierarchy: a batch of only these runs in place.
template <class T>
constexpr bool in_place_command = !std::is_same_v<T, CreateEntity> && !std::is_same_v<T, CreateEntities> && !std::is_same_v<T, DeleteEntity> &&
                                  !std::is_same_v<T, SetParent> && !std::is_same_v<T, ReplaceScene> &&
                                  !std::is_same_v<T, DuplicateEntity>;
bool in_place(const Command &c) noexcept {
    return std::visit([](const auto &cmd) { return in_place_command<std::decay_t<decltype(cmd)>>; }, c);
}
// The places in `indices` by ascending index, once it is known that the set has each of them and none is named twice.
Result<std::vector<std::size_t>> ascending(const std::vector<std::uint32_t> &indices, std::size_t size) {
    if (indices.empty())
        return fail(ErrorCode::InvalidArgument, "Changing instances needs at least one index");
    std::vector<std::size_t> order(indices.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::ranges::sort(order, {}, [&](std::size_t place) { return indices[place]; });
    if (const auto last = indices[order.back()]; last >= size)
        return fail(ErrorCode::NotFound, "Instance " + std::to_string(last) + " does not exist: the set has " + std::to_string(size) + ", counted from 0");
    const auto twice = std::ranges::adjacent_find(order, {}, [&](std::size_t place) { return indices[place]; });
    if (twice != order.end())
        return fail(ErrorCode::InvalidArgument, "Instance " + std::to_string(indices[*twice]) + " is named twice");
    return order;
}
// A command on the placements of a set. What they hold is checked when the batch is committed, as every transform is.
template <class T> Result<void> change_placements(EntityRecord &e, const T &cmd) {
    if (!e.components.instances)
        return fail(ErrorCode::NotFound, "Entity has no instance set");
    auto &placements = e.components.instances->placements;
    if constexpr (std::is_same_v<T, AddInstances>) {
        if (cmd.transforms.empty())
            return fail(ErrorCode::InvalidArgument, "Adding instances needs at least one");
        if (cmd.transforms.size() > max_instances_per_set - std::min(placements.size(), max_instances_per_set))
            return fail(ErrorCode::InvalidArgument, "An instance set holds at most " + std::to_string(max_instances_per_set) + " instances, and this one would have " +
                                                        std::to_string(placements.size() + cmd.transforms.size()));
        placements.append(cmd.transforms);
    } else {
        if constexpr (std::is_same_v<T, SetInstanceTransforms>)
            if (cmd.indices.size() != cmd.transforms.size())
                return fail(ErrorCode::InvalidArgument, "Changing instances needs one transform for each index");
        const auto order = ascending(cmd.indices, placements.size());
        if (!order)
            return order.error();
        std::vector<std::uint32_t> indices;
        indices.reserve(order.value().size());
        for (const auto place : order.value())
            indices.push_back(cmd.indices[place]);
        if constexpr (std::is_same_v<T, SetInstanceTransforms>) {
            std::vector<Transform> values;
            values.reserve(order.value().size());
            for (const auto place : order.value())
                values.push_back(cmd.transforms[place]);
            placements.set(indices, values);
        } else
            placements.remove(indices);
    }
    return {};
}
// What a command of one entity changes in its record.
template <class T> Result<void> change(EntityRecord &e, const T &cmd) {
    if constexpr (std::is_same_v<T, RenameEntity>)
        e.name = cmd.name;
    else if constexpr (std::is_same_v<T, SetTransform>)
        e.transform = cmd.transform;
    else if constexpr (std::is_same_v<T, SetParent>)
        e.parent = cmd.parent;
    else if constexpr (std::is_same_v<T, SetMesh>)
        e.components.mesh = cmd.mesh;
    else if constexpr (std::is_same_v<T, SetCamera>)
        e.components.camera = cmd.camera;
    else if constexpr (std::is_same_v<T, SetLight>)
        e.components.light = cmd.light;
    else if constexpr (std::is_same_v<T, SetRigidBody>)
        e.components.body = cmd.body;
    else if constexpr (std::is_same_v<T, SetColliders>)
        e.components.colliders = cmd.colliders;
    else if constexpr (std::is_same_v<T, SetEnvironment>)
        e.components.environment = cmd.environment;
    else if constexpr (std::is_same_v<T, SetBehaviors>)
        e.components.behaviors = cmd.behaviors;
    else if constexpr (std::is_same_v<T, SetParticleEmitter>)
        e.components.emitter = cmd.emitter;
    else if constexpr (std::is_same_v<T, SetAnimator>)
        e.components.animator = cmd.animator;
    else if constexpr (std::is_same_v<T, SetAttachToBone>)
        e.components.attach = cmd.attach;
    else if constexpr (std::is_same_v<T, SetRagdoll>)
        e.components.ragdoll = cmd.ragdoll;
    else if constexpr (std::is_same_v<T, SetScript>)
        e.components.script = cmd.script;
    else if constexpr (std::is_same_v<T, SetInteract>)
        e.components.interact = cmd.interact;
    else if constexpr (std::is_same_v<T, SetInstances>) {
        const auto was = std::move(e.components.instances);
        e.components.instances = cmd.instances;
        // A list from elsewhere may have grown from the same one as the set's own, so its numbering says nothing here.
        if (auto &now = e.components.instances; now && !(was && now->placements == was->placements))
            now->placements = now->placements.renumbered();
        else if (now)
            now->placements = was->placements;
    } else if constexpr (std::is_same_v<T, AddInstances> || std::is_same_v<T, RemoveInstances> || std::is_same_v<T, SetInstanceTransforms>)
        return change_placements(e, cmd);
    else
        static_assert(!sizeof(T), "not a command of one entity");
    return {};
}
// The key of an entity's interactive object; empty without one.
std::string key_of(const EntityRecord &e) {
    return e.components.interact ? e.components.interact->key : std::string{};
}
// What the commands of a batch work on, one after another: the whole scene as a copy, or the scene as it is with a copy
// of only what the batch names. Both answer alike, so a command does not know which it has.
class WholeScene {
    Records records_;

  public:
    explicit WholeScene(const Records &all) : records_(all) {}
    std::size_t size() const { return records_.size(); }
    bool contains(EntityId id) const { return records_.contains(id); }
    std::optional<EntityRecord> copy(EntityId id) const { return get(records_, id); }
    bool key_taken(const std::string &key) const {
        return std::ranges::any_of(records_, [&](const auto &entry) { return entry.second.components.interact && entry.second.components.interact->key == key; });
    }
    // Changes an entity it has. `apply` gives a Result: once it refuses, the batch is over and the copy with it.
    template <class Change> Result<void> edit(EntityId id, const Change &apply) { return apply(records_.at(id)); }
    void add(EntityRecord e) { records_.emplace(e.id, std::move(e)); }
    void erase(EntityId id) { records_.erase(id); }
    void replace(const SceneSnapshot &s) {
        auto now = records(s);
        // As for SetInstances: a list of a scene from elsewhere may have grown from the same one as the set's own. Renumbered
        // here, and so in the history too, it is told from the set's own when the replacement is undone and redone as well.
        // Where the placements are the same, the scene sees that and keeps the revision.
        for (auto &entry : now)
            if (auto &set = entry.second.components.instances)
                set->placements = set->placements.renumbered();
        records_ = std::move(now);
    }
    // Every entity's children as they are now, ascending.
    auto children() const {
        std::map<EntityId, std::vector<EntityId>> all;
        for (const auto &[id, e] : records_)
            all[e.parent].push_back(id);
        return [all = std::move(all)](EntityId id) {
            const auto found = all.find(id);
            return found == all.end() ? std::vector<EntityId>{} : found->second;
        };
    }
    const Records &all() const { return records_; }
    Records take() { return std::move(records_); }
};
class PartOfScene {
    const Scene &scene_;
    std::map<EntityId, std::optional<EntityRecord>> touched_; // Empty: removed.
    std::map<EntityId, std::set<EntityId>> under_;            // The touched ones by parent.
    std::map<std::string, std::size_t> keys_;                 // Those of the touched ones, and how many have each.
    std::size_t size_;
    void count_key(const std::string &key, bool there) {
        if (key.empty())
            return;
        if (there)
            ++keys_[key];
        else if (const auto found = keys_.find(key); --found->second == 0)
            keys_.erase(found);
    }

  public:
    explicit PartOfScene(const Scene &scene) : scene_(scene), size_(scene.size()) {}
    std::size_t size() const { return size_; }
    bool contains(EntityId id) const {
        const auto found = touched_.find(id);
        return found == touched_.end() ? scene_.contains(id) : found->second.has_value();
    }
    std::optional<EntityRecord> copy(EntityId id) const {
        const auto found = touched_.find(id);
        return found == touched_.end() ? scene_.inspect(id) : found->second;
    }
    bool key_taken(const std::string &key) const {
        const EntityId holder = scene_.find_by_key(key);
        return keys_.contains(key) || (holder && !touched_.contains(holder));
    }
    template <class Change> Result<void> edit(EntityId id, const Change &apply) {
        auto found = touched_.find(id);
        if (found == touched_.end()) {
            found = touched_.emplace(id, scene_.inspect(id)).first;
            under_[found->second->parent].insert(id);
            count_key(key_of(*found->second), true);
        }
        const EntityId was = found->second->parent;
        const std::string key = key_of(*found->second);
        if (auto applied = apply(*found->second); !applied)
            return applied;
        if (const std::string now = key_of(*found->second); now != key) {
            count_key(key, false);
            count_key(now, true);
        }
        if (const EntityId now = found->second->parent; now != was) {
            under_[was].erase(id);
            under_[now].insert(id);
        }
        return {};
    }
    void add(EntityRecord e) {
        const EntityId id = e.id;
        count_key(key_of(e), true);
        auto &under = under_[e.parent];
        under.insert(under.end(), id); // New IDs ascend.
        touched_.insert_or_assign(id, std::move(e));
        ++size_;
    }
    void erase(EntityId id) {
        if (!contains(id))
            return;
        --size_;
        auto &record = touched_[id];
        if (record) {
            under_[record->parent].erase(id);
            count_key(key_of(*record), false);
        }
        record.reset();
    }
    // Only for as long as nothing is changed; the whole scene's stay as they were instead. Whoever changes entities
    // while going through them leaves out what it made.
    auto children() const {
        return [this](EntityId id) {
            std::vector<EntityId> all;
            if (const auto *kids = scene_.children_of(id))
                std::ranges::copy_if(*kids, std::back_inserter(all), [this](EntityId kid) { return !touched_.contains(kid); });
            if (const auto touched = under_.find(id); touched != under_.end() && !touched->second.empty()) {
                const auto middle = std::ptrdiff_t(all.size());
                all.insert(all.end(), touched->second.begin(), touched->second.end());
                std::inplace_merge(all.begin(), all.begin() + middle, all.end());
            }
            return all;
        };
    }
    // Everything the batch touched, ascending. It may be moved from: the batch is done.
    std::map<EntityId, std::optional<EntityRecord>> &touched() { return touched_; }
};
Error at_place(Error e, std::size_t place, std::size_t count) {
    e.message = "Entity " + std::to_string(place + 1) + " of " + std::to_string(count) + ": " + e.message;
    return e;
}
// One command of a batch, on either.
template <class Staged> Result<void> create(Staged &staged, const CreateEntity &cmd, EntityId &next, Receipt &receipt) {
    const EntityId id = cmd.requested_id ? cmd.requested_id : next;
    if (id < next || id == std::numeric_limits<EntityId>::max())
        return fail(ErrorCode::InvalidArgument, "Requested ID is recycled or exhausted");
    if (staged.size() >= Scene::max_entities)
        return fail(ErrorCode::InvalidArgument, "Scene entity limit exceeded");
    staged.add(EntityRecord{id, cmd.name, cmd.parent, cmd.transform, cmd.components});
    next = id + 1;
    receipt.created.push_back(id);
    return {};
}
template <class Staged> Result<void> run(Staged &staged, const Command &command, EntityId &next, Receipt &receipt) {
    return std::visit(
        [&](const auto &cmd) -> Result<void> {
            using T = std::decay_t<decltype(cmd)>;
            if constexpr (std::is_same_v<T, CreateEntity>) {
                return create(staged, cmd, next, receipt);
            } else if constexpr (std::is_same_v<T, CreateEntities>) {
                if (cmd.entities.empty())
                    return fail(ErrorCode::InvalidArgument, "Creating many entities needs at least one");
                for (std::size_t i = 0; i < cmd.entities.size(); ++i)
                    if (auto made = create(staged, cmd.entities[i], next, receipt); !made)
                        return at_place(made.error(), i, cmd.entities.size());
                return {};
            } else if constexpr (std::is_same_v<T, ReplaceScene>) {
                if constexpr (std::is_same_v<Staged, WholeScene>) {
                    if (auto valid = Scene::validate(cmd.snapshot); !valid)
                        return valid.error();
                    staged.replace(cmd.snapshot);
                    next = std::max(next, cmd.snapshot.next_id);
                    return {};
                } else
                    return fail(ErrorCode::Internal, "Replacing the scene needs all of it");
            } else {
                if (!staged.contains(cmd.id))
                    return fail(ErrorCode::NotFound, "Entity does not exist");
                if constexpr (std::is_same_v<T, DuplicateEntity>) {
                    const auto children = staged.children();
                    const EntityId first_copy = next;
                    // (original, parent of its copy), breadth first; parents are always copied first.
                    std::vector<std::pair<EntityId, EntityId>> queue{{cmd.id, staged.copy(cmd.id)->parent}};
                    std::map<EntityId, bool> visited; // A staged cycle must not loop forever.
                    std::map<EntityId, EntityId> copy_of;
                    std::map<std::string, std::string> key_now; // The keys in the subtree, and those of the copies.
                    for (std::size_t i = 0; i < queue.size(); ++i) {
                        const auto [original, parent] = queue[i];
                        if (!visited.emplace(original, true).second)
                            continue;
                        if (staged.size() >= Scene::max_entities || next == std::numeric_limits<EntityId>::max())
                            return fail(ErrorCode::InvalidArgument, "Scene entity limit exceeded");
                        auto copy = *staged.copy(original);
                        copy.id = next++;
                        copy.parent = parent;
                        if (i == 0 && !cmd.name.empty())
                            copy.name = cmd.name;
                        if (auto &interact = copy.components.interact; interact && !interact->key.empty()) {
                            auto key = cmd.keys ? next_free_key(interact->key, [&](const std::string &k) { return staged.key_taken(k); }) : std::string{};
                            key_now.emplace(interact->key, key);
                            interact->key = std::move(key);
                        }
                        receipt.created.push_back(copy.id);
                        copy_of.emplace(original, copy.id);
                        for (const auto child : children(original))
                            if (child < first_copy)
                                queue.emplace_back(child, copy.id);
                        staged.add(std::move(copy));
                    }
                    // A script property naming an entity of the subtree now names its copy, as the parents do, and so does a
                    // link of an interactive object. One whose copy has no key cannot be followed: the link goes.
                    for (const auto &entry : copy_of) {
                        auto linked = staged.edit(entry.second, [&](EntityRecord &copy) -> Result<void> {
                            if (auto &interact = copy.components.interact) {
                                for (auto &link : interact->links)
                                    if (const auto copied = key_now.find(link.key); copied != key_now.end())
                                        link.key = copied->second;
                                std::erase_if(interact->links, [](const ObjectLink &link) { return link.key.empty(); });
                            }
                            if (!copy.components.script)
                                return {};
                            for (auto &property : copy.components.script->properties)
                                if (auto *link = std::get_if<EntityLink>(&property.value))
                                    if (const auto copied = copy_of.find(link->id); copied != copy_of.end())
                                        link->id = copied->second;
                            return {};
                        });
                        if (!linked)
                            return linked;
                    }
                } else if constexpr (std::is_same_v<T, DeleteEntity>) {
                    const auto children = staged.children();
                    std::vector<EntityId> remove{cmd.id};
                    // Temporary invalid cycles must not make deletion loop forever.
                    std::map<EntityId, bool> visited;
                    for (std::size_t i = 0; i < remove.size(); ++i) {
                        const auto id = remove[i];
                        if (!visited.emplace(id, true).second)
                            continue;
                        const auto below = children(id);
                        remove.insert(remove.end(), below.begin(), below.end());
                        staged.erase(id);
                    }
                } else
                    return staged.edit(cmd.id, [&](EntityRecord &e) { return change(e, cmd); });
                return {};
            }
        },
        command);
}
// An error at a command of the batch.
Error at(Result<void> failed, std::size_t operation) {
    auto err = failed.error();
    err.operation = operation;
    return err;
}
} // namespace
std::span<const CommandDescriptor> registry() noexcept {
    return descriptors;
}
const CommandDescriptor &describe(const Command &c) noexcept {
    return descriptors[c.index()];
}
CommandBus::CommandBus(Scene &s, std::size_t limit) : scene_(s), history_limit_(limit) {}
Result<void> CommandBus::authorize(const Context &c, Capability p) const {
    if (!scene_.on_owner_thread())
        return fail(ErrorCode::WrongThread, "Command access requires the world owner thread");
    if (executing_)
        return fail(ErrorCode::InvalidState, "Reentrant command execution is prohibited");
    if (c.actor.empty() || c.actor.size() > 128)
        return fail(ErrorCode::InvalidArgument,
                    "Actor identifier is required and limited to 128 bytes");
    if (!c.allows(p))
        return fail(ErrorCode::PermissionDenied,
                    "Required capability was not granted by the trusted host");
    return {};
}
Result<SceneSnapshot> CommandBus::inspect(const Context &c) const {
    auto auth = authorize(c, Capability::Inspect);
    if (!auth)
        return auth.error();
    return scene_.snapshot();
}
void CommandBus::merge_into_open(std::vector<Delta> deltas) {
    for (auto &delta : deltas) {
        const auto [at, added] = open_at_.try_emplace(delta.id, open_->deltas.size());
        if (added)
            open_->deltas.push_back(std::move(delta));
        else
            open_->deltas[at->second].after = std::move(delta.after);
    }
}
CommandBus::History CommandBus::close_transaction() {
    auto history = std::move(*open_);
    open_.reset();
    open_at_.clear();
    return history;
}
void CommandBus::tell(const std::vector<Delta> &deltas, bool backwards) const {
    if (!listener_)
        return;
    const auto pointer = [](const std::optional<EntityRecord> &record) { return record ? &*record : nullptr; };
    for (const auto &d : deltas)
        listener_(d.id, pointer(backwards ? d.after : d.before), pointer(backwards ? d.before : d.after));
}
void CommandBus::record(History history) {
    redo_.clear();
    if (!history_limit_)
        return;
    undo_.push_back(std::move(history));
    ++recorded_;
    while (undo_.size() > history_limit_) {
        undo_.pop_front();
        ++dropped_;
    }
}
Result<void> CommandBus::clear_history() {
    if (open_)
        return fail(ErrorCode::InvalidState, "Finish the transaction before clearing the history");
    undo_.clear();
    redo_.clear();
    return {};
}
Result<void> CommandBus::begin_transaction(std::string name) {
    if (open_)
        return fail(ErrorCode::InvalidState, "A transaction is already open");
    open_ = History{std::move(name), {}};
    return {};
}
Result<void> CommandBus::end_transaction() {
    if (!open_)
        return fail(ErrorCode::InvalidState, "No transaction is open");
    auto history = close_transaction();
    std::erase_if(history.deltas, [](const Delta &d) { return d.before == d.after; });
    if (!history.deltas.empty())
        record(std::move(history));
    return {};
}
Result<Receipt> CommandBus::abort_transaction(const Context &ctx) {
    auto auth = authorize(ctx, Capability::Edit);
    if (!auth)
        return auth.error();
    if (!open_)
        return fail(ErrorCode::InvalidState, "No transaction is open");
    if (!history_limit_)
        return fail(ErrorCode::InvalidState, "A bus without history cannot restore a transaction");
    const auto history = close_transaction();
    Guard lock(executing_);
    if (auto applied = restore(history.deltas, true); !applied)
        return applied.error();
    ++revision_;
    tell(history.deltas, true);
    return Receipt{revision_, {}, history.deltas.size()};
}
Result<Receipt> CommandBus::execute(const Context &ctx, std::uint64_t expected,
                                    std::span<const Command> batch, std::string_view name) {
    auto auth = authorize(ctx, Capability::Edit);
    if (!auth)
        return auth.error();
    if (expected != revision_)
        return fail(ErrorCode::Conflict, "Stale scene revision");
    if (batch.empty() || batch.size() > max_transaction)
        return fail(ErrorCode::InvalidArgument, "Transaction must contain 1..256 commands");
    if (revision_ == std::numeric_limits<std::uint64_t>::max())
        return fail(ErrorCode::InvalidState, "Revision space exhausted");
    Guard lock(executing_);
    if (whole_scenes_ || std::any_of(batch.begin(), batch.end(), [](const Command &c) { return std::holds_alternative<ReplaceScene>(c); }))
        return execute_whole_scene(batch, name);
    if (std::all_of(batch.begin(), batch.end(), [](const Command &c) { return std::holds_alternative<SetTransform>(c); }))
        return execute_moves(batch, name);
    if (std::all_of(batch.begin(), batch.end(), in_place))
        return execute_in_place(batch, name);
    return execute_structural(batch, name);
}
Result<Receipt> CommandBus::execute_whole_scene(std::span<const Command> batch, std::string_view name) {
    const auto before = scene_.snapshot();
    const auto original = records(before);
    WholeScene scene(original);
    auto next = before.next_id;
    Receipt receipt;
    for (std::size_t index = 0; index < batch.size(); ++index)
        if (auto done = run(scene, batch[index], next, receipt); !done)
            return at(done, index);
    const auto &staged = scene.all();
    History history{std::string(name.empty() ? describe(batch.front()).label : name), {}};
    for (const auto &[id, e] : original) {
        auto dest = get(staged, id);
        if (!dest || *dest != e)
            history.deltas.push_back({id, e, std::move(dest)});
    }
    for (const auto &[id, e] : staged)
        if (!original.contains(id))
            history.deltas.push_back({id, std::nullopt, e});
    if (history.deltas.empty() && next == before.next_id) {
        receipt.revision = revision_;
        return receipt;
    }
    // The commit checks the whole scene before it changes anything.
    if (auto applied = scene_.commit(snapshot(scene.take(), next)); !applied)
        return at(applied, batch.size() - 1);
    const std::size_t changed = history.deltas.size();
    return finish(std::move(history), std::move(receipt), changed);
}
// What the batch names is copied and changed; the scene checks and commits that, with the outcome and the errors the whole
// scene's way has (CoreTests compares the two).
Result<Receipt> CommandBus::execute_structural(std::span<const Command> batch, std::string_view name) {
    PartOfScene staged(scene_);
    auto next = scene_.next_id();
    Receipt receipt;
    for (std::size_t index = 0; index < batch.size(); ++index)
        if (auto done = run(staged, batch[index], next, receipt); !done)
            return at(done, index);
    History history{std::string(name.empty() ? describe(batch.front()).label : name), {}};
    history.deltas.reserve(staged.touched().size());
    for (auto &[id, now] : staged.touched()) {
        if (now ? scene_.holds(*now) : !scene_.contains(id))
            continue; // As it was, or made and removed in this batch.
        // Without history nothing is kept of what an entity was.
        history.deltas.push_back({id, history_limit_ ? scene_.inspect(id) : std::nullopt, std::move(now)});
    }
    if (history.deltas.empty() && next == scene_.next_id()) {
        receipt.revision = revision_;
        return receipt;
    }
    std::vector<Scene::Change> changes;
    changes.reserve(history.deltas.size());
    for (const auto &delta : history.deltas)
        changes.push_back({delta.id, delta.after ? &*delta.after : nullptr});
    if (auto applied = scene_.commit_structure(changes, next); !applied)
        return at(applied, batch.size() - 1);
    const std::size_t changed = history.deltas.size();
    return finish(std::move(history), std::move(receipt), changed);
}
Receipt CommandBus::finish(History history, Receipt receipt, std::size_t changed) {
    receipt.revision = ++revision_;
    receipt.changed_entities = changed;
    if (history_limit_)
        tell(history.deltas, false); // Before the deltas move into the history below.
    if (open_) {
        // Physics publishes through a history-free bus every tick, so nothing is kept where it cannot be used.
        if (history_limit_)
            merge_into_open(std::move(history.deltas));
    } else
        record(std::move(history));
    return receipt;
}
// Every command names an entity the scene has, and changes it where it is. What the whole-scene path validates of
// the rest of the scene is as it was, so only the changed entities are checked, in ID order as that path checks
// them, with the same errors; a batch that changes nothing commits nothing and keeps the revision.
Result<Receipt> CommandBus::execute_in_place(std::span<const Command> batch, std::string_view name) {
    std::map<EntityId, EntityRecord> original, staged;
    for (std::size_t index = 0; index < batch.size(); ++index) {
        const EntityId id = std::visit(
            [](const auto &cmd) -> EntityId {
                if constexpr (in_place_command<std::decay_t<decltype(cmd)>>)
                    return cmd.id;
                else
                    return 0;
            },
            batch[index]);
        auto it = staged.find(id);
        if (it == staged.end()) {
            auto record = scene_.inspect(id);
            if (!record)
                return at(fail(ErrorCode::NotFound, "Entity does not exist"), index);
            original.emplace(id, *record);
            it = staged.emplace(id, std::move(*record)).first;
        }
        auto done = std::visit(
            [&](const auto &cmd) -> Result<void> {
                if constexpr (in_place_command<std::decay_t<decltype(cmd)>>)
                    return change(it->second, cmd);
                else
                    return {};
            },
            batch[index]);
        if (!done)
            return at(done, index);
    }
    History history{std::string(name.empty() ? describe(batch.front()).label : name), {}};
    std::map<EntityId, EntityRecord> changed;
    for (auto &[id, e] : staged) {
        const auto &was = original.at(id);
        if (e == was)
            continue;
        if (history_limit_)
            history.deltas.push_back({id, was, e});
        changed.emplace(id, std::move(e));
    }
    if (changed.empty())
        return Receipt{revision_, {}, 0};
    if (auto applied = scene_.commit_in_place(changed); !applied)
        return at(applied, batch.size() - 1);
    return finish(std::move(history), Receipt{}, changed.size());
}
// Moves alone: the transforms are all that is read, compared and committed. A bus without history keeps no record.
Result<Receipt> CommandBus::execute_moves(std::span<const Command> batch, std::string_view name) {
    std::map<EntityId, Transform> before, moved;
    for (std::size_t index = 0; index < batch.size(); ++index) {
        const auto &cmd = std::get<SetTransform>(batch[index]);
        auto it = moved.find(cmd.id);
        if (it == moved.end()) {
            const auto current = scene_.local_transform(cmd.id);
            if (!current)
                return at(fail(ErrorCode::NotFound, "Entity does not exist"), index);
            before.emplace(cmd.id, *current);
            it = moved.emplace(cmd.id, *current).first;
        }
        it->second = cmd.transform;
    }
    std::erase_if(moved, [&](const auto &entry) { return before.at(entry.first) == entry.second; });
    if (moved.empty())
        return Receipt{revision_, {}, 0};
    History history{std::string(name.empty() ? describe(batch.front()).label : name), {}};
    if (history_limit_)
        for (const auto &[id, transform] : moved) {
            auto record = scene_.inspect(id);
            auto after = *record;
            after.transform = transform;
            history.deltas.push_back({id, std::move(record), std::move(after)});
        }
    if (auto applied = scene_.commit_transforms(moved); !applied)
        return at(applied, batch.size() - 1);
    return finish(std::move(history), Receipt{}, moved.size());
}
Result<void> CommandBus::restore(const std::vector<Delta> &deltas, bool backwards) {
    if (whole_scenes_) {
        const auto current = scene_.snapshot();
        auto staged = records(current);
        for (const auto &d : deltas) {
            if (const auto &value = backwards ? d.before : d.after)
                staged[d.id] = *value;
            else
                staged.erase(d.id);
        }
        return scene_.commit(snapshot(staged, current.next_id));
    }
    std::vector<Scene::Change> changes;
    changes.reserve(deltas.size());
    for (const auto &d : deltas) {
        const auto &value = backwards ? d.before : d.after;
        changes.push_back({d.id, value ? &*value : nullptr});
    }
    std::ranges::sort(changes, {}, &Scene::Change::id); // A transaction's are in the order they were made.
    return scene_.commit_structure(changes, scene_.next_id());
}
Result<Receipt> CommandBus::replay(const Context &ctx, std::uint64_t expected, bool is_undo) {
    auto auth = authorize(ctx, Capability::Edit);
    if (!auth)
        return auth.error();
    if (expected != revision_)
        return fail(ErrorCode::Conflict, "Stale scene revision");
    if (open_)
        return fail(ErrorCode::InvalidState, "Finish the transaction before undo or redo");
    auto &from = is_undo ? undo_ : redo_;
    auto &to = is_undo ? redo_ : undo_;
    if (from.empty())
        return fail(ErrorCode::InvalidState, "History is empty");
    if (revision_ == std::numeric_limits<std::uint64_t>::max())
        return fail(ErrorCode::InvalidState, "Revision space exhausted");
    Guard lock(executing_);
    for (const auto &d : from.back().deltas) {
        const auto &required = is_undo ? d.after : d.before;
        if (required ? !scene_.holds(*required) : scene_.contains(d.id))
            return fail(ErrorCode::Conflict, "Managed scene state changed outside command history");
    }
    if (auto applied = restore(from.back().deltas, is_undo); !applied)
        return applied.error();
    Receipt r{++revision_, {}, from.back().deltas.size()};
    tell(from.back().deltas, is_undo);
    to.push_back(std::move(from.back()));
    from.pop_back();
    return r;
}
} // namespace engine::commands
