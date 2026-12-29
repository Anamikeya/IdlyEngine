#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <engine/core/Application.hpp>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <thread>
using namespace engine;
using namespace engine::commands;
using namespace std::chrono_literals;
namespace {
Context owner{"test-host", 3};
void check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
template <class T> void ok(const Result<T> &r) {
    if (!r)
        throw std::runtime_error(r.error().message);
}
template <class T> void error(const Result<T> &r, ErrorCode code) {
    check(!r, "Expected failure");
    check(r.error().code == code, "Wrong structured error code");
}
EntityId create(CommandBus &bus, std::string name = "Entity", EntityId parent = 0,
                Transform t = {}) {
    auto r = bus.execute(owner, bus.revision(), CreateEntity{std::move(name), t, parent});
    ok(r);
    return r.value().created.at(0);
}
void creation_and_flecs() {
    Scene scene;
    CommandBus bus(scene);
    auto id = create(bus);
    check(id != 0 && scene.size() == 1, "Create failed");
    int count = 0;
    scene.ecs().native().each([&](const StableId &stable, const Transform &t) {
        check(stable.value == id && t.scale.x == 1, "Native components mismatch");
        ++count;
    });
    check(count == 1, "Entity not stored in Flecs");
    check(registry().size() == 25, "Registry incomplete");
    check(describe(Command{DeleteEntity{id}}).name == "entity.delete", "Typed registry mismatch");
    check(describe(Command{SetScript{id, std::nullopt}}).name == "component.script.set", "Typed registry mismatch for scripts");
}
void permissions_and_revision() {
    Scene s;
    CommandBus b(s);
    error(b.execute({"agent", 0}, 0, CreateEntity{"No", {}, 0, 0}), ErrorCode::PermissionDenied);
    error(b.inspect({"agent", 2}), ErrorCode::PermissionDenied);
    error(b.execute({"", 3}, 0, CreateEntity{"No", {}, 0, 0}), ErrorCode::InvalidArgument);
    create(b);
    error(b.execute(owner, 0, RenameEntity{1, "Stale"}), ErrorCode::Conflict);
    check(s.inspect(1)->name == "Entity" && b.revision() == 1, "Stale request mutated scene");
    ok(b.inspect({"reader", 1}));
}
void atomic_batch() {
    Scene s;
    CommandBus b(s);
    auto id = create(b);
    const auto before = s.snapshot();
    Command commands[] = {RenameEntity{id, "Changed"}, SetParent{id, 999}};
    error(b.execute(owner, b.revision(), commands), ErrorCode::NotFound);
    check(s.snapshot() == before && b.revision() == 1 && b.undo_size() == 1,
          "Failed batch was not atomic");
    Command valid[] = {RenameEntity{id, "Changed"}, CreateEntity{"Child", {}, id, 0}};
    auto r = b.execute(owner, b.revision(), valid);
    ok(r);
    check(b.revision() == 2 && s.size() == 2, "Transaction revision count");
    ok(b.undo(owner, 2));
    check(s.size() == 1 && s.inspect(id)->name == "Entity", "Transaction undo");
    ok(b.redo(owner, 3));
    check(s.size() == 2 && s.inspect(id)->name == "Changed", "Transaction redo");
}
void hierarchy_and_cycles() {
    Scene s;
    CommandBus b(s);
    Transform root;
    root.position = {10, 0, 0};
    root.scale = {2, 2, 2};
    auto a = create(b, "Root", 0, root);
    Transform child;
    child.position = {1, 3, 0};
    auto c = create(b, "Child", a, child);
    auto m = s.world_transform(c)->matrix;
    check(m[12] == 12 && m[13] == 6, "Parent/local world composition");
    const auto before = s.snapshot();
    error(b.execute(owner, b.revision(), SetParent{a, c}), ErrorCode::Cycle);
    check(before == s.snapshot(), "Cycle changed scene");
    ok(b.execute(owner, b.revision(), SetParent{c, 0}));
    check(s.world_transform(c)->matrix[12] == 1, "Reparent should preserve local transform");
    ok(b.undo(owner, b.revision()));
    check(s.world_transform(c)->matrix[12] == 12, "Undo reparent");
}
void rotation_composition() {
    Scene s;
    CommandBus b(s);
    Transform t;
    const double h = std::sqrt(0.5);
    t.rotation = {0, 0, h, h};
    auto a = create(b, "Rotated", 0, t);
    Transform child;
    child.position = {1, 0, 0};
    auto c = create(b, "Child", a, child);
    auto m = s.world_transform(c)->matrix;
    check(std::abs(m[12]) < 1e-10 && std::abs(m[13] - 1) < 1e-10, "Quaternion convention");
}
void delete_restore_and_ids() {
    Scene s;
    CommandBus b(s);
    auto root = create(b, "Root"), child = create(b, "Child", root);
    ok(b.execute(owner, b.revision(), DeleteEntity{root}));
    check(s.size() == 0, "Subtree not deleted");
    ok(b.undo(owner, b.revision()));
    check(s.inspect(child)->parent == root, "Subtree IDs not restored");
    ok(b.redo(owner, b.revision()));
    auto newer = create(b, "New");
    check(newer > child, "Stable ID recycled");
    error(b.redo(owner, b.revision()), ErrorCode::InvalidState);
    error(b.execute(owner, b.revision(), CreateEntity{"Recycled", {}, 0, root}),
          ErrorCode::InvalidArgument);
}
// Milestone 6, slice 6: a batch that keeps every entity, ID and parent runs in place, reading, checking and committing
// only what it names. The same batch on a bus that commits whole scenes (with a SetParent to the same parent at its
// end, which chose that way by itself before Milestone 12) must give the same scene, world transforms to the bit,
// receipts, errors and undo history, with and without history; and only a change of more than transforms moves the structure revision.
void in_place_matches_whole_scene() {
    for (const std::size_t history : {std::size_t{128}, std::size_t{0}}) {
        Scene fast_scene, full_scene;
        CommandBus fast(fast_scene, history), full(full_scene, history);
        full.commit_whole_scenes(true);
        // Rotated and scaled roots, children, grandchildren and great-grandchildren.
        std::vector<EntityId> ids;
        const double h = std::sqrt(0.5);
        for (int i = 0; i < 12; ++i) {
            Transform t;
            t.position = {double(i), 0.5 * i, -double(i)};
            if (i % 3 == 1)
                t.rotation = {0, h, 0, h};
            if (i % 4 == 2)
                t.scale = {2, 0.5, 1.5};
            const EntityId parent = i >= 4 ? ids[std::size_t(i - 4)] : 0;
            const std::string name = "Entity " + std::to_string(i);
            const auto a = create(fast, name, parent, t), b = create(full, name, parent, t);
            check(a == b, "Both scenes number their entities alike");
            ids.push_back(a);
        }
        std::uint64_t seed = 42;
        const auto random = [&] {
            seed = seed * 6364136223846793005ull + 1442695040888963407ull;
            return double(seed >> 11) / double(1ull << 53);
        };
        const auto somewhere = [&] {
            Transform t;
            t.position = {random() * 10 - 5, random() * 10 - 5, random() * 10 - 5};
            const double x = random() - 0.5, y = random() - 0.5, z = random() - 0.5, w = random() - 0.5;
            const double length = std::sqrt(x * x + y * y + z * z + w * w);
            t.rotation = {x / length, y / length, z / length, w / length};
            t.scale = {0.5 + random() * 1.5, 0.5 + random() * 1.5, 0.5 + random() * 1.5};
            return t;
        };
        const auto same = [&](const char *what) {
            check(fast_scene.snapshot() == full_scene.snapshot(), what);
            for (const EntityId id : ids)
                check(std::memcmp(fast_scene.world_transform(id)->matrix.data(), full_scene.world_transform(id)->matrix.data(),
                                  sizeof(double) * 16) == 0,
                      what);
            check(fast.revision() == full.revision() && fast.undo_size() == full.undo_size() && fast.redo_size() == full.redo_size(), what);
        };
        const auto run = [&](std::vector<Command> batch, const char *what) {
            auto whole = batch;
            whole.push_back(SetParent{ids[5], *full_scene.parent_of(ids[5])});
            const auto a = fast.execute(owner, fast.revision(), batch);
            const auto b = full.execute(owner, full.revision(), whole);
            check(bool(a) == bool(b), what);
            if (a) {
                check(a.value().revision == b.value().revision && a.value().changed_entities == b.value().changed_entities, what);
            } else {
                check(a.error().code == b.error().code && a.error().message == b.error().message, what);
                // A command's own error names it; what the scene refuses names the last command.
                check(a.error().operation == b.error().operation ||
                          (a.error().operation == batch.size() - 1 && b.error().operation == whole.size() - 1),
                      what);
            }
            same(what);
            return bool(a);
        };
        // Moves of a whole chain at once (each under another that moves), of leaves, and of one entity twice.
        const auto structure = fast_scene.structure_revision();
        for (int round = 0; round < 20; ++round) {
            std::vector<Command> moves;
            for (const std::size_t i : {std::size_t(0), std::size_t(4), std::size_t(8), std::size_t(11), std::size_t(round % 12)})
                moves.push_back(SetTransform{ids[i], somewhere()});
            check(run(moves, "Moves give the same outcome in place"), "Moves are accepted");
        }
        check(fast_scene.structure_revision() == structure, "Moves alone keep the structure revision");
        check(fast_scene.local_transform(ids[3]) == fast_scene.inspect(ids[3])->transform && fast_scene.parent_of(ids[7]) == ids[3],
              "A local transform and parent read alone");
        // Changing nothing: the same transform, and minus zero for zero, commit nothing and keep the revision.
        const auto revision = fast.revision();
        Transform zero = *fast_scene.local_transform(ids[2]);
        run({SetTransform{ids[2], zero}}, "A move to where it is");
        check(fast.revision() == revision, "A move to where it is keeps the revision");
        Transform flat;
        check(run({CreateEntity{"Flat", flat, 0, 0}}, "A new entity at the origin"), "A new entity at the origin");
        ids.push_back(fast_scene.snapshot().entities.back().id);
        flat.position.x = -0.0;
        run({SetTransform{ids.back(), flat}}, "Minus zero for zero");
        check(std::signbit(fast_scene.local_transform(ids.back())->position.x) == std::signbit(full_scene.local_transform(ids.back())->position.x),
              "Minus zero kept alike");
        // Names, components and moves together, in place: they change the structure revision.
        MeshComponent red;
        red.color = {1, 0, 0};
        const auto before_rename = fast_scene.structure_revision();
        check(run({RenameEntity{ids[6], "Renamed"}, SetMesh{ids[6], red}, SetTransform{ids[2], somewhere()}, SetMesh{ids[9], red}},
                  "Names, components and moves in place"),
              "Names, components and moves are accepted");
        check(fast_scene.structure_revision() != before_rename, "A rename and components change the structure revision");
        // Errors, each refused whole, in place as on the whole scene.
        Transform bad = somewhere();
        bad.position.y = std::numeric_limits<double>::quiet_NaN();
        check(!run({SetTransform{ids[1], somewhere()}, SetTransform{ids[3], bad}}, "A position that is not a number"), "NaN refused");
        bad = somewhere();
        bad.scale.z = 0;
        check(!run({SetTransform{ids[3], bad}}, "A scale of zero"), "Zero scale refused");
        bad = somewhere();
        bad.rotation.w += 0.01;
        check(!run({SetTransform{ids[10], bad}}, "A rotation that is not of unit length"), "Long quaternion refused");
        check(!run({SetTransform{ids[1], somewhere()}, SetTransform{9999, somewhere()}}, "An entity that is not there"), "Missing entity refused");
        check(!run({RenameEntity{ids[1], "Fine"}, RenameEntity{ids[2], ""}}, "An empty name"), "Empty name refused");
        MeshComponent glowing;
        glowing.color = {2, 0, 0};
        check(!run({SetMesh{ids[4], glowing}}, "A mesh color out of range"), "Bad mesh refused");
        // A subtree whose world overflows only below what moved.
        Transform huge;
        huge.scale = {1e200, 1e200, 1e200};
        check(!run({SetTransform{ids[0], huge}, SetTransform{ids[4], huge}}, "A world transform that overflows under what moved"),
              "Overflow refused");
        // Undo and redo, and moves gathered into one transaction.
        if (history) {
            ok(fast.begin_transaction("Drag"));
            ok(full.begin_transaction("Drag"));
            for (int i = 0; i < 3; ++i)
                run({SetTransform{ids[7], somewhere()}}, "A drag in place");
            ok(fast.end_transaction());
            ok(full.end_transaction());
            same("One step for the drag");
            for (int i = 0; i < 4; ++i) {
                ok(fast.undo(owner, fast.revision()));
                ok(full.undo(owner, full.revision()));
                same("Undo of a change in place");
            }
            ok(fast.redo(owner, fast.revision()));
            ok(full.redo(owner, full.revision()));
            same("Redo of a change in place");
        } else {
            error(fast.undo(owner, fast.revision()), ErrorCode::InvalidState);
        }
    }
}
// Milestone 12, slice 1c: every command, alone and in mixed batches, with undo, redo and transactions ended or taken back,
// commits what it changes and gives what committing the whole scene gives: the scene, world transforms to the bit, lists of
// children, receipts, errors with their operation, revisions and undo history, what the listener is told and what a watch
// gathers. Two scenes take the same random edits, one whole; hundreds of the batches are refused.
void structural_matches_whole_scene(std::size_t history, std::uint64_t seed) {
    struct Side {
        Scene scene;
        CommandBus bus, outside; // `outside` changes the scene past the other's history, as physics does.
        std::shared_ptr<TransformWatch> worlds = scene.watch(TransformWatch::What::Worlds), locals = scene.watch(TransformWatch::What::Locals);
        struct Told {
            EntityId id;
            std::optional<EntityRecord> before, after;
            bool operator==(const Told &) const = default;
        };
        std::vector<Told> told;
        explicit Side(std::size_t limit) : bus(scene, limit), outside(scene, 0) {
            bus.on_change([this](EntityId id, const EntityRecord *before, const EntityRecord *after) {
                told.push_back({id, before ? std::optional(*before) : std::nullopt, after ? std::optional(*after) : std::nullopt});
            });
        }
    };
    Side fast(history), full(history);
    full.bus.commit_whole_scenes(true);
    full.outside.commit_whole_scenes(true);
    const auto roll = [&](std::uint64_t n) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        return (seed >> 33) % n;
    };
    const auto number = [&] { return double(roll(2001)) / 100 - 10; };
    const auto somewhere = [&] {
        Transform t;
        if (roll(5) == 0)
            return t;
        t.position = {number(), number(), number()};
        if (roll(2)) {
            const double x = number(), y = number(), z = number(), w = 11 + number(), length = std::sqrt(x * x + y * y + z * z + w * w);
            t.rotation = {x / length, y / length, z / length, w / length};
        }
        t.scale = {1 + roll(3) * 0.5, 1, 1 + roll(3) * 0.25};
        if (roll(60) == 0)
            t.scale = {1e160, 1e160, 1e160}; // Overflows under another such, or lets what is put under it overflow.
        if (roll(60) == 0)
            t.scale.y = 0;
        return t;
    };
    std::vector<EntityId> ids, sets; // `sets`: those with an instance set.
    EntityId next = 1;
    // An entity: mostly one there is, else one this batch may have made or removed, or none at all.
    const auto any = [&]() -> EntityId { return !ids.empty() && roll(12) ? ids[roll(ids.size())] : next + roll(4) - (next > 2 ? 2 : 0); };
    const auto parent = [&]() -> EntityId { return roll(3) ? any() : 0; };
    const auto any_set = [&] { return !sets.empty() && roll(12) ? sets[roll(sets.size())] : any(); };
    const auto placements = [&](std::size_t n) {
        std::vector<Transform> made(n);
        for (auto &t : made)
            t = roll(200) ? Transform{{number(), roll(40) ? number() : 1e160, number()}, {}, {1, 2, 1}} : somewhere(); // 1e160 overflows as such a scale does.
        return made;
    };
    const auto indices = [&] {
        std::vector<std::uint32_t> some(roll(12) ? 1 + roll(3) : roll(60));
        const auto below = roll(3) ? 3 : 150;
        for (auto &i : some)
            i = std::uint32_t(roll(below));
        return some;
    };
    const auto parts = [&] {
        Components c;
        if (roll(2))
            c.mesh = MeshComponent{};
        if (roll(4) == 0)
            c.colliders.assign(1 + roll(2), ColliderComponent{});
        if (roll(4) == 0)
            c.behaviors = {BehaviorComponent{"mover", {{"speed", number()}}}};
        if (roll(4) == 0)
            c.script = ScriptComponent{AssetRef{5, "a.lua"}, {{"target", EntityLink{any()}}, {"speed", number()}}};
        if (roll(40) == 0)
            c.mesh = MeshComponent{BuiltinMesh::Cube, {2, 0, 0}};
        if (roll(4) == 0) { // Few keys, so that some are taken, and links enough to make rings.
            const auto key = [&](std::uint64_t below) { return "k" + std::to_string(roll(below)); };
            const auto state = [&] { return std::string(roll(2) ? "a" : "b"); };
            InteractComponent interact{AssetRef{7, "a.object"}, roll(5) ? key(8) : std::string(), {}, {}};
            if (roll(2))
                interact.states.push_back({state(), "on"});
            for (auto n = roll(3); n; --n) {
                auto mine = state();
                auto named = key(3);
                auto other = state();
                interact.links.push_back({std::move(mine), std::move(named), std::move(other)});
            }
            if (roll(40) == 0)
                interact.key = "7th";
            c.interact = std::move(interact);
        }
        if (roll(c.mesh ? 3 : 40) == 0) // Refused without a mesh.
            c.instances = InstancesComponent{InstanceCollision(roll(4)), roll(2) != 0, InstanceList(placements(roll(5) ? roll(6) : 100 + roll(200)))};
        return c;
    };
    const auto name = [&] { return roll(40) ? "N" + std::to_string(roll(5)) : std::string(); };
    const auto created = [&] {
        const EntityId wanted = roll(8) ? 0 : next + roll(6) - (next > 1 && roll(3) == 0 ? 1 : 0);
        return CreateEntity{name(), somewhere(), parent(), wanted, parts()};
    };
    const auto command = [&]() -> Command {
        switch (roll(20)) {
        case 0: case 1: return created();
        case 2: {
            CreateEntities many;
            for (auto n = roll(5); n; --n)
                many.entities.push_back(created());
            // Each under the one before it, by the IDs they will get.
            if (many.entities.size() > 1 && roll(2))
                for (std::size_t i = 0; i < many.entities.size(); ++i) {
                    many.entities[i].requested_id = next + 10 + i;
                    many.entities[i].parent = i ? next + 9 + i : 0;
                }
            return many;
        }
        case 3: return DeleteEntity{any()};
        case 4: case 5: case 6: return SetParent{any(), parent()};
        case 7: {
            const EntityId id = any();
            const auto called = roll(2) ? name() : std::string();
            return DuplicateEntity{id, called, roll(4) != 0};
        }
        case 8: return RenameEntity{any(), name()};
        case 9: return SetColliders{any(), std::vector<ColliderComponent>(roll(3))};
        case 10: return SetScript{any(), parts().script};
        case 11: return SetLight{any(), roll(2) ? std::optional(LightComponent{}) : std::nullopt};
        case 12: {
            // One there is follows another there is: with the links they have, some close a ring.
            if (const auto objects = fast.scene.with<InteractComponent>(); !objects.empty() && roll(2)) {
                const EntityId id = objects[roll(objects.size())];
                auto interact = *fast.scene.inspect(id)->components.interact;
                const auto other = fast.scene.inspect(objects[roll(objects.size())])->components.interact->key;
                if (!other.empty())
                    interact.links = {{"a", other, "a"}};
                return SetInteract{id, interact};
            }
            const EntityId id = any();
            return SetInteract{id, parts().interact};
        }
        case 14: return SetInstances{any(), parts().instances};
        case 15: case 16: return AddInstances{any_set(), placements(roll(12) ? 1 + roll(3) : roll(300))};
        case 17: return RemoveInstances{any_set(), indices()};
        case 18: {
            auto some = indices();
            const auto n = roll(20) ? some.size() : some.size() + 1;
            return SetInstanceTransforms{any_set(), std::move(some), placements(n)};
        }
        case 19: return SetTransform{any_set(), roll(4) ? somewhere() : Transform{{}, {}, {1e160, 1e160, 1e160}}};
        default: return SetTransform{any(), somewhere()};
        }
    };
    std::map<ErrorCode, int> refused;
    int accepted = 0, undone = 0, taken_back = 0, placed_too_far = 0, keys_taken = 0, state_rings = 0;
    std::size_t most_keys = 0;
    std::size_t most_instances = 0;
    std::map<EntityId, std::pair<std::uint64_t, std::uint64_t>> numbered; // Each set's instance revision in the two scenes.
    auto shape = fast.scene.snapshot(); // The scene without its transforms, and its structure revision then.
    auto structure = fast.scene.structure_revision();
    const auto same = [&](const char *what) {
        const auto a = fast.scene.snapshot(), b = full.scene.snapshot();
        check(a == b && fast.scene.next_id() == a.next_id, what);
        std::size_t instances = 0;
        for (const auto &e : a.entities) {
            instances += e.components.instances ? e.components.instances->placements.size() : 0;
            check((fast.scene.instance_revision(e.id) != 0) == e.components.instances.has_value() && (full.scene.instance_revision(e.id) != 0) == e.components.instances.has_value(), what);
            const std::pair revisions{fast.scene.instance_revision(e.id), full.scene.instance_revision(e.id)};
            const auto was = std::exchange(numbered[e.id], revisions);
            check((was.first == revisions.first) == (was.second == revisions.second), "One way numbers a set anew and the other does not");
        }
        most_instances = std::max(most_instances, instances);
        std::size_t keyed = 0;
        for (int k = 0; k < 24; ++k) {
            const std::string key = k < 8 ? "k" + std::to_string(k) : "k" + std::to_string(k % 8) + "_" + std::to_string(k / 8 + 1);
            const auto holds = std::ranges::find_if(a.entities, [&](const EntityRecord &e) { return e.components.interact && e.components.interact->key == key; });
            const EntityId id = holds == a.entities.end() ? 0 : holds->id;
            keyed += id != 0;
            check(fast.scene.find_by_key(key) == id && full.scene.find_by_key(key) == id, "An entity is found by its key, and no key that is gone is");
        }
        most_keys = std::max(most_keys, keyed);
        check(fast.scene.instance_count() == instances && full.scene.instance_count() == instances, "The scene counts its instances");
        const std::vector<EntityId> nobody;
        const auto kids = [&](const Scene &s, EntityId id) { const auto *list = s.children_of(id); return list ? *list : nobody; };
        check((fast.scene.children_of(0) == nullptr) == (full.scene.children_of(0) == nullptr) && kids(fast.scene, 0) == kids(full.scene, 0), what);
        for (EntityId id = 1; id < a.next_id; ++id)
            check((fast.scene.children_of(id) == nullptr) == (full.scene.children_of(id) == nullptr) && kids(fast.scene, id) == kids(full.scene, id), what);
        for (const auto &e : a.entities)
            check(std::memcmp(fast.scene.world_transform(e.id)->matrix.data(), full.scene.world_transform(e.id)->matrix.data(), sizeof(double) * 16) == 0, what);
        check(fast.bus.revision() == full.bus.revision() && fast.bus.undo_size() == full.bus.undo_size() && fast.bus.redo_size() == full.bus.redo_size() &&
                  fast.bus.recorded() == full.bus.recorded() && fast.bus.latest_name() == full.bus.latest_name(), what);
        auto now = a;
        for (auto &e : now.entities)
            e.transform = {};
        check((now.entities == shape.entities) == (fast.scene.structure_revision() == structure), "The structure revision changes with anything but transforms, and only then");
        shape = std::move(now);
        structure = fast.scene.structure_revision();
        check(fast.told == full.told, "The listener is told alike");
        check(fast.locals->locals == full.locals->locals, "The local transforms a watch gathers are alike");
        // Under what moved, one that came out where it was is listed as well, and one gone since may be.
        for (const EntityId id : full.worlds->worlds)
            check(fast.worlds->worlds.contains(id), "A world transform that changed was not told");
        fast.told.clear();
        full.told.clear();
        if (roll(3) == 0)
            for (auto *side : {&fast, &full}) {
                side->locals->locals.clear();
                side->worlds->worlds.clear();
            }
        ids = fast.scene.ids();
        sets = fast.scene.with<InstancesComponent>();
        next = fast.scene.next_id();
    };
    const auto alike = [&](const Result<Receipt> &a, const Result<Receipt> &b, const char *what) {
        check(bool(a) == bool(b), what);
        if (a)
            check(a.value().revision == b.value().revision && a.value().created == b.value().created && a.value().changed_entities == b.value().changed_entities, what);
        else {
            check(a.error().code == b.error().code && a.error().message == b.error().message && a.error().operation == b.error().operation, what);
            ++refused[a.error().code];
            keys_taken += a.error().message.starts_with("Key '") && a.error().message.ends_with("a key is unique in its scene");
            state_rings += a.error().message.starts_with("States follow each other in a ring");
            placed_too_far += a.error().message.starts_with("Instance ") && a.error().message.ends_with("World transform overflow");
        }
        same(what);
        return bool(a);
    };
    const auto batch = [&](std::size_t most) {
        std::vector<Command> commands;
        for (auto n = 1 + roll(most); n; --n)
            commands.push_back(command());
        const auto run = [&](Side &side) { return side.bus.execute(owner, side.bus.revision(), commands, "Batch"); };
        accepted += alike(run(fast), run(full), "A batch gives what the whole scene's way gives");
    };
    for (int step = 0; step < 4000; ++step) {
        switch (roll(10)) {
        case 0: case 1:
            undone += alike(fast.bus.undo(owner, fast.bus.revision()), full.bus.undo(owner, full.bus.revision()), "Undo gives what the whole scene's way gives");
            break;
        case 2:
            alike(fast.bus.redo(owner, fast.bus.revision()), full.bus.redo(owner, full.bus.revision()), "Redo gives what the whole scene's way gives");
            break;
        case 3: case 4: {
            ok(fast.bus.begin_transaction("Several"));
            ok(full.bus.begin_transaction("Several"));
            for (auto n = roll(5); n; --n)
                batch(3);
            if (roll(2)) {
                taken_back += alike(fast.bus.abort_transaction(owner), full.bus.abort_transaction(owner), "A transaction taken back gives what the whole scene's way gives");
                if (!fast.bus.in_transaction())
                    break;
            }
            ok(fast.bus.end_transaction());
            ok(full.bus.end_transaction());
            same("A transaction ended");
            break;
        }
        case 5:
            if (roll(4) == 0) { // Past the history: some undo after it is refused, or finds a parent gone.
                const Command c = command();
                const auto a = fast.outside.execute(owner, fast.outside.revision(), c), b = full.outside.execute(owner, full.outside.revision(), c);
                alike(a, b, "A change from another bus");
            } else if (roll(20) == 0) {
                const auto snapshot = SceneSnapshot{fast.scene.next_id() + 1, {{fast.scene.next_id(), "Replaced", 0, somewhere()}}};
                const std::vector<Command> commands{command(), ReplaceScene{snapshot}, command()};
                alike(fast.bus.execute(owner, fast.bus.revision(), commands), full.bus.execute(owner, full.bus.revision(), commands), "A replaced scene in a batch");
            }
            break;
        default:
            if (ids.size() > 60) {
                const EntityId id = ids[roll(8)];
                accepted += alike(fast.bus.execute(owner, fast.bus.revision(), DeleteEntity{id}), full.bus.execute(owner, full.bus.revision(), DeleteEntity{id}), "A delete");
            }
            else
                batch(roll(2) ? 1 : 6);
        }
    }
    check(accepted > 500 && refused[ErrorCode::InvalidArgument] > 100 && refused[ErrorCode::NotFound] > 100 && refused[ErrorCode::Cycle] > 20, "Too few batches of a kind to compare");
    check(most_instances > 300 && placed_too_far > 3, ("Too few instances to compare: " + std::to_string(most_instances) + ", " + std::to_string(placed_too_far)).c_str());
    check(most_keys > 5 && keys_taken > 30 && state_rings > 5,
          ("Too few interactive objects to compare: " + std::to_string(most_keys) + ", " + std::to_string(keys_taken) + ", " + std::to_string(state_rings)).c_str());
    check(!history || (undone > 100 && taken_back > 100 && refused[ErrorCode::Conflict] > 0), "Too little undone to compare");
}
void structural_commits_match_whole_scenes() {
    for (const std::uint64_t seed : {1u, 2u, 3u})
        structural_matches_whole_scene(128, seed);
    structural_matches_whole_scene(0, 4);
    // What the random edits seldom meet. Each on a scene committed in parts and on one committed whole.
    for (const bool whole : {false, true}) {
        Scene s;
        CommandBus b(s), other(s, 0);
        b.commit_whole_scenes(whole);
        const auto run = [&](std::vector<Command> batch) { return b.execute(owner, b.revision(), batch); };
        const auto top = create(b, "Top"), under = create(b, "Under", top), below = create(b, "Below", under), beside = create(b, "Beside");
        const auto before = s.snapshot();
        // Put back under a parent the batch removed: its record is as it was, and its parent is gone.
        auto refused = run({SetParent{under, 0}, DeleteEntity{top}, SetParent{under, top}});
        error(refused, ErrorCode::NotFound);
        check(refused.error().message == "Parent entity does not exist" && refused.error().operation == 2, "Named as the scene's refusal");
        // A cycle made and undone within a batch is none, and one copied or deleted on the way ends.
        ok(run({SetParent{top, below}, SetParent{top, 0}}));
        check(s.snapshot() == before, "A cycle there and back changed something");
        error(run({SetParent{top, below}}), ErrorCode::Cycle);
        error(run({SetParent{top, below}, DuplicateEntity{under, "Copy"}}), ErrorCode::Cycle);
        ok(run({SetParent{top, below}, DeleteEntity{under}}));
        check(s.size() == 1 && s.contains(beside), "Everything on the cycle goes");
        ok(b.undo(owner, b.revision()));
        check(s.snapshot() == before, "And comes back");
        // An overflow is found before a cycle elsewhere.
        Transform huge;
        huge.scale = {1e200, 1e200, 1e200};
        refused = run({SetParent{top, below}, SetTransform{beside, huge}, CreateEntity{"Far", huge, beside}});
        error(refused, ErrorCode::InvalidArgument);
        check(refused.error().message == "World transform overflow", "Overflow before a cycle");
        // Made and removed in one batch: nothing changed but the next ID, which is still a step.
        const auto next = s.next_id();
        const auto steps = b.undo_size();
        auto made = run({CreateEntity{"Brief"}, DeleteEntity{next}});
        ok(made);
        check(made.value().changed_entities == 0 && s.next_id() == next + 1 && b.undo_size() == steps + 1, "Made and removed at once");
        ok(b.undo(owner, b.revision()));
        // An undo that would leave another bus's entity without its parent is refused, and changes nothing.
        const auto parent = create(b, "Parent");
        ok(other.execute(owner, other.revision(), CreateEntity{"Guest", {}, parent}));
        const auto with_guest = s.snapshot();
        error(b.undo(owner, b.revision()), ErrorCode::NotFound);
        check(s.snapshot() == with_guest, "A refused undo changed the scene");
        // As is one that brings back what stood under an entity gone since.
        ok(other.execute(owner, other.revision(), DeleteEntity{parent}));
        error(b.undo(owner, b.revision()), ErrorCode::Conflict);
    }
}
// A scene replaced in the middle of a batch, against results written out here: every other comparison of it has the same
// code on both sides.
void replace_scene_in_a_batch() {
    Scene s;
    CommandBus b(s);
    std::map<EntityId, int> told; // 1: made, 2: changed, 3: removed.
    const auto at = [](double x) { Transform t; t.position.x = x; return t; };
    const auto gone = create(b, "Gone"), kept = create(b, "Kept"), child = create(b, "Child", kept);
    check(gone == 1 && kept == 2 && child == 3, "The IDs this test counts on");
    b.on_change([&](EntityId id, const EntityRecord *was, const EntityRecord *now) { told[id] = !was ? 1 : now ? 2 : 3; });
    const auto before = s.snapshot();
    const auto revision = b.revision();
    const auto structure = s.structure_revision();
    const SceneSnapshot other{10, {{2, "Kept", 0, at(5)}, {7, "New", 2, at(1)}}};
    const std::vector<Command> batch{CreateEntity{"Before"}, ReplaceScene{other}, CreateEntity{"After", at(1), 7}, DuplicateEntity{2, "Copy"}, DeleteEntity{7}};
    auto done = b.execute(owner, revision, batch);
    ok(done);
    // 4 went with the scene it was made in, 10 with its parent; the copies are of 2, 7 and 10.
    const SceneSnapshot expected{14, {{2, "Kept", 0, at(5)}, {11, "Copy", 0, at(5)}, {12, "New", 11, at(1)}, {13, "After", 12, at(1)}}};
    check(s.snapshot() == expected, "What the batch leaves");
    check(done.value().created == std::vector<EntityId>{4, 10, 11, 12, 13} && done.value().changed_entities == 6 && done.value().revision == revision + 1, "Its receipt");
    check(s.world_transform(13)->matrix[12] == 7 && *s.children_of(0) == std::vector<EntityId>{2, 11} && !s.children_of(2) && *s.children_of(11) == std::vector<EntityId>{12}, "Worlds and children");
    check(told == std::map<EntityId, int>{{1, 3}, {2, 2}, {3, 3}, {11, 1}, {12, 1}, {13, 1}}, "The listener hears of what differs, once each");
    check(b.undo_size() == 4 && b.latest_name() == "Create Entity" && s.structure_revision() != structure, "One step");
    ok(b.undo(owner, b.revision()));
    check(s.snapshot() == SceneSnapshot{14, before.entities}, "Undo brings the old scene back; the next ID stays");
    ok(b.redo(owner, b.revision()));
    check(s.snapshot() == expected, "Redo replaces it again");
    // Refusals name their command, or the last one when it is the outcome that is wrong, and change nothing.
    const auto refused = [&](std::vector<Command> commands, ErrorCode code, std::size_t operation) {
        const auto was = b.revision();
        auto r = b.execute(owner, was, commands);
        error(r, code);
        check(r.error().operation == operation && s.snapshot() == expected && b.revision() == was, "A refused batch with a replaced scene");
    };
    refused({RenameEntity{2, "Else"}, ReplaceScene{{3, {{1, "Lost", 2}}}}, CreateEntity{"After"}}, ErrorCode::NotFound, 1);
    refused({RenameEntity{11, "Else"}, ReplaceScene{other}, RenameEntity{11, "Not there now"}}, ErrorCode::NotFound, 2);
    refused({ReplaceScene{other}, CreateEntity{"Recycled", {}, 0, 13}}, ErrorCode::InvalidArgument, 1);
    refused({ReplaceScene{other}, SetParent{2, 7}, CreateEntity{"After"}}, ErrorCode::Cycle, 2);
    // In a transaction taken back.
    ok(b.begin_transaction("Several"));
    ok(b.execute(owner, b.revision(), RenameEntity{12, "Renamed"}));
    ok(b.execute(owner, b.revision(), ReplaceScene{SceneSnapshot{}}));
    check(s.size() == 0 && s.next_id() == 14, "An empty scene keeps the next ID");
    ok(b.abort_transaction(owner));
    check(s.snapshot() == expected, "Taken back");
}
// Milestone 12, slice 1c: a bulk create is one command, one commit and one undo step.
void bulk_create() {
    Scene s;
    CommandBus b(s);
    const auto group = create(b, "Group");
    CreateEntities many;
    const EntityId first = s.next_id();
    for (EntityId i = 0; i < 1000; ++i) {
        CreateEntity one{"Piece " + std::to_string(i), {}, i % 10 ? first + i - i % 10 : group, first + i};
        one.transform.position.x = double(i % 10);
        many.entities.push_back(std::move(one));
    }
    const auto before = s.snapshot();
    const auto revision = b.revision();
    auto made = b.execute(owner, revision, many);
    ok(made);
    check(made.value().created.size() == 1000 && made.value().created.front() == first && made.value().created.back() == first + 999, "All are listed, in order");
    check(made.value().changed_entities == 1000 && b.revision() == revision + 1 && b.undo_size() == 2 && b.latest_name() == "Create Entities", "One commit, one step");
    check(s.children_of(group)->size() == 100 && s.children_of(first)->size() == 9 && s.world_transform(first + 9)->matrix[12] == 9, "Each under its parent");
    ok(b.undo(owner, b.revision()));
    check(s.snapshot().entities == before.entities && !s.children_of(group), "One undo takes all away");
    ok(b.redo(owner, b.revision()));
    check(s.size() == 1001 && s.inspect(first + 999)->name == "Piece 999", "And one redo brings them back");
    // In a batch: a parent made after its children, by its ID.
    const EntityId next = s.next_id();
    const std::vector<Command> batch{CreateEntities{{{"One", {}, next + 1}}}, CreateEntity{"Its parent"}};
    ok(b.execute(owner, b.revision(), batch));
    check(s.parent_of(next) == next + 1, "A parent may come later in the batch");
    // Refused whole, naming which.
    const auto kept = s.snapshot();
    error(b.execute(owner, b.revision(), CreateEntities{}), ErrorCode::InvalidArgument);
    auto recycled = b.execute(owner, b.revision(), CreateEntities{{{"A"}, {"B", {}, 0, 1}, {"C"}}});
    error(recycled, ErrorCode::InvalidArgument);
    check(recycled.error().message == "Entity 2 of 3: Requested ID is recycled or exhausted", "The refused one is named");
    error(b.execute(owner, b.revision(), CreateEntities{{{"A"}, {"B", {}, 9999999}}}), ErrorCode::NotFound);
    CreateEntities too_many;
    too_many.entities.assign(Scene::max_entities - s.size() + 1, CreateEntity{"Too many"});
    auto over = b.execute(owner, b.revision(), std::move(too_many));
    error(over, ErrorCode::InvalidArgument);
    check(over.error().message.ends_with("Scene entity limit exceeded"), "Too many entities refused");
    check(s.snapshot() == kept, "A refused bulk create changed the scene");
}
void transform_validation() {
    Scene s;
    CommandBus b(s);
    auto id = create(b);
    Transform t;
    t.position.x = std::numeric_limits<double>::quiet_NaN();
    error(b.execute(owner, b.revision(), SetTransform{id, t}), ErrorCode::InvalidArgument);
    t = {};
    t.rotation.w = 2;
    error(b.execute(owner, b.revision(), SetTransform{id, t}), ErrorCode::InvalidArgument);
    t = {};
    t.scale.x = 0;
    error(b.execute(owner, b.revision(), SetTransform{id, t}), ErrorCode::InvalidArgument);
    t = {};
    t.position = {2, 3, 4};
    ok(b.execute(owner, b.revision(), SetTransform{id, t}));
    ok(b.undo(owner, b.revision()));
    check(s.inspect(id)->transform.position.x == 0, "Transform undo");
    error(b.execute(owner, b.revision(), RenameEntity{id, std::string(257, 'x')}),
          ErrorCode::InvalidArgument);
}
void serialization_roundtrip() {
    Scene s;
    CommandBus b(s);
    auto id = create(b, "Quoted \"name\" and \\ path");
    Transform t;
    t.position = {1.23456789012345, -2, 8};
    create(b, "Child", id, t);
    std::ostringstream out;
    ok(write_scene(out, s.snapshot()));
    std::istringstream in(out.str());
    auto loaded = read_scene(in);
    ok(loaded);
    check(loaded.value() == s.snapshot(), "Lossy serialization");
    Scene dest;
    CommandBus bus(dest);
    ok(bus.execute(owner, 0, ReplaceScene{loaded.value()}));
    check(dest.snapshot() == s.snapshot(), "Atomic scene import mismatch");
    std::ostringstream again;
    ok(write_scene(again, dest.snapshot()));
    check(again.str() == out.str(), "Serialization not deterministic");
}
void physics_components() {
    Scene s;
    CommandBus b(s);
    RigidBodyComponent body;
    body.kind = BodyKind::Kinematic;
    body.linear_velocity = {1, 0.5, 0};
    body.angular_damping = 0.25;
    body.enable_sleep = false;
    ColliderComponent floor;
    floor.half_extents = {5, 0.5, 5};
    floor.friction = 0.75;
    ColliderComponent probe;
    probe.shape = ColliderShape::Capsule;
    probe.center = {0, 1, 0};
    probe.radius = 0.25;
    probe.half_height = 0.5;
    probe.sensor = true;
    probe.events = true;
    const auto id = create(b, "Platform");
    ok(b.execute(owner, b.revision(), SetRigidBody{id, body}));
    ok(b.execute(owner, b.revision(), SetColliders{id, {floor, probe}}));
    check(s.inspect(id)->components.body == body && s.inspect(id)->components.colliders == std::vector{floor, probe},
          "Body and colliders stored");
    int mirrored = 0;
    s.ecs().native().each([&](const StableId &stable, const RigidBodyComponent &r) { mirrored += stable.value == id && r == body; });
    check(mirrored == 1, "Rigid body mirrored into Flecs");
    ok(b.execute(owner, b.revision(), SetColliders{id, {}}));
    check(s.inspect(id)->components.colliders.empty(), "Empty list removes colliders");
    ok(b.undo(owner, b.revision()));
    check(s.inspect(id)->components.colliders.size() == 2, "Collider removal undoable");
    // Text round trip, written as documented.
    std::ostringstream out;
    ok(write_scene(out, s.snapshot()));
    check(out.str().find("BODY 1 kinematic 1 0.5 0 0 0 0 0 0.25 1 0 0 0\n") != std::string::npos &&
              out.str().find("COLLIDER 1 box 0 0 0 0 0 0 1 5 0.5 5 0.5 0.5 1000 0.75 0 0 0 18446744073709551615 18446744073709551615\n") != std::string::npos &&
              out.str().find("COLLIDER 1 capsule 0 1 0 0 0 0 1 0.5 0.5 0.5 0.25 0.5 1000 0.59999999999999998 0 1 1 18446744073709551615 18446744073709551615\n") != std::string::npos,
          "Physics records not written as documented");
    std::istringstream in(out.str());
    auto loaded = read_scene(in);
    ok(loaded);
    check(loaded.value() == s.snapshot(), "Lossy physics serialization");
    const std::string head = "ENGINE_SCENE 4 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 ";
    const std::string ok_body = "BODY 1 dynamic 0 0 0 0 0 0 0 0 1 1 0";
    const std::string ok_collider = "COLLIDER 1 sphere 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0";
    for (const std::string &body_text : std::vector<std::string>
         {"COMPONENTS 1 BODY 1 floating 0 0 0 0 0 0 0 0 1 1 0", "COMPONENTS 1 BODY 1 dynamic 0 0 0 0 0 0 -1 0 1 1 0",
          "COMPONENTS 1 BODY 1 dynamic 0 0 0 0 0 0 0 0 1 2 0", "COMPONENTS 2 " + ok_body + " " + ok_body,
          "COMPONENTS 1 COLLIDER 1 cone 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0",
          "COMPONENTS 1 COLLIDER 1 sphere 0 0 0 0 0 0 1 0.5 0.5 0.5 0 0.5 1000 0.6 0 0 0",
          "COMPONENTS 1 COLLIDER 1 sphere 0 0 0 0 0 0 0 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0",
          "COMPONENTS 1 COLLIDER 1 sphere 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 2 0 0",
          "COMPONENTS 1 COLLIDER 1 sphere 0 0 0 0 0 0 1 0.5 0.5", "COMPONENTS 70"}) {
        std::istringstream bad(head + body_text);
        check(!read_scene(bad), "Malformed physics record accepted");
    }
    std::istringstream two(head + "COMPONENTS 3 " + ok_collider + " " + ok_body + " " + ok_collider);
    auto parsed = read_scene(two);
    ok(parsed);
    check(parsed.value().entities[0].components.colliders.size() == 2 && parsed.value().entities[0].components.body,
          "Several colliders and one body per entity");
    // The example in docs/architecture/006-scene-format.md, verbatim: it loads and is what the writer emits.
    const std::string documented = "ENGINE_SCENE 8 5 4\n"
                                   "ENTITY 1 0 \"Ball\" 0 0.5 0 0 0 0 1 1 1 1\n"
                                   "ENTITY 2 0 \"Sun\" 0 4 0 0 0 0 1 1 1 1\n"
                                   "ENTITY 3 0 \"Camera\" 0 1.5 6 0 0 0 1 1 1 1\n"
                                   "ENTITY 4 0 \"Floor\" 0 0 0 0 0 0 1 10 1 10\n"
                                   "COMPONENTS 6\n"
                                   "MESH 1 sphere 1 0.25 0.125 0.5 0 - - - 1 1\n"
                                   "BODY 1 dynamic 0 0 0 0 0 0 0 0 1 1 0 0\n"
                                   "COLLIDER 1 sphere 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.75 0 0 0 18446744073709551615 18446744073709551615\n"
                                   "LIGHT 2 directional 1 1 1 100000 10 25 35 0\n"
                                   "CAMERA 3 60 0.10000000000000001 1000 1\n"
                                   "COLLIDER 4 box 0 -0.5 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.75 0 0 0 18446744073709551615 18446744073709551615\n";
    std::istringstream example(documented);
    auto example_scene = read_scene(example);
    ok(example_scene);
    std::ostringstream example_out;
    ok(write_scene(example_out, example_scene.value()));
    check(example_out.str() == documented, "Documented scene example differs from the writer's output");
    // Physics records did not exist before version 4.
    std::istringstream v3("ENGINE_SCENE 3 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 1 " + ok_body);
    check(!read_scene(v3), "BODY accepted in a version 3 file");
}
// Milestone 10: mesh and hull colliders name a model, written after the other fields; older files and shapes are as
// they were, and a Mesh is refused on a body that moves.
void mesh_and_hull_colliders() {
    Scene s;
    CommandBus b(s);
    ColliderComponent rock;
    rock.shape = ColliderShape::Mesh;
    rock.model = AssetRef{0x1234, "models/rock.obj"};
    rock.center = {0, 0.5, 0};
    ColliderComponent crate;
    crate.shape = ColliderShape::Hull;
    crate.model = AssetRef{0xabcdef, "models/crate model.glb"};
    crate.density = 250;
    const auto ground = create(b, "Rock");
    ok(b.execute(owner, b.revision(), SetColliders{ground, {rock}}));
    RigidBodyComponent dynamic;
    dynamic.kind = BodyKind::Dynamic;
    const auto box = create(b, "Crate");
    ok(b.execute(owner, b.revision(), SetRigidBody{box, dynamic}));
    ok(b.execute(owner, b.revision(), SetColliders{box, {crate}}));
    // A Mesh on a dynamic or kinematic body is refused, with what to do instead.
    auto refused = b.execute(owner, b.revision(), SetColliders{box, {rock}});
    check(!refused && refused.error().message.find("only works on a static body") != std::string::npos, "Mesh collider accepted on a dynamic body");
    auto moved = b.execute(owner, b.revision(), SetRigidBody{ground, dynamic});
    check(!moved, "A Mesh collider's body made dynamic");
    RigidBodyComponent still;
    still.kind = BodyKind::Static;
    ok(b.execute(owner, b.revision(), SetRigidBody{ground, still}));
    std::ostringstream out;
    ok(write_scene(out, s.snapshot()));
    check(out.str().rfind("ENGINE_SCENE " + std::to_string(scene_format_version) + " ", 0) == 0, "Header");
    check(out.str().find("COLLIDER 1 mesh 0 0.5 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.59999999999999998 0 0 0 18446744073709551615 18446744073709551615 0000000000001234 \"models/rock.obj\"\n") != std::string::npos &&
              out.str().find("COLLIDER 2 hull 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 250 0.59999999999999998 0 0 0 18446744073709551615 18446744073709551615 0000000000abcdef \"models/crate model.glb\"\n") != std::string::npos,
          "Mesh and hull colliders not written as documented");
    std::istringstream in(out.str());
    auto loaded = read_scene(in);
    ok(loaded);
    check(loaded.value() == s.snapshot(), "Lossy mesh and hull serialization");
    // A box keeps no model in the file; a mesh without its reference is malformed; a v8 file still loads.
    const std::string head = "ENGINE_SCENE 8 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 1 ";
    std::istringstream missing(head + "COLLIDER 1 mesh 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 1 1");
    check(!read_scene(missing), "Mesh collider without its model reference accepted");
    std::istringstream empty_model(head + "COLLIDER 1 hull 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 1 1 -");
    auto no_model = read_scene(empty_model);
    ok(no_model);
    check(no_model.value().entities[0].components.colliders[0].model.empty(), "A hull with no model yet");
    std::istringstream v8(head + "COLLIDER 1 box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 1 1");
    ok(read_scene(v8));
}
void duplication() {
    Scene s;
    CommandBus b(s);
    const auto holder = create(b, "Holder");
    Transform t; t.position = {1, 2, 3};
    const auto root = create(b, "Root", holder, t);
    const auto child = create(b, "Child", root);
    const auto grandchild = create(b, "Grandchild", child);
    const auto sibling = create(b, "Sibling", root);
    const MeshComponent red{BuiltinMesh::Sphere, {1, 0, 0}, 0.2, 0.3};
    ok(b.execute(owner, b.revision(), SetMesh{grandchild, red}));
    const auto before = s.snapshot();
    auto r = b.execute(owner, b.revision(), DuplicateEntity{root, "Root (copy)"});
    ok(r);
    const auto &created = r.value().created;
    check(created.size() == 4 && s.size() == before.entities.size() + 4, "Whole subtree copied");
    for (const auto id : created)
        check(id >= before.next_id, "Copies get fresh stable IDs");
    const auto copy = *s.inspect(created[0]);
    check(copy.name == "Root (copy)" && copy.parent == holder && copy.transform == t, "Root copy keeps parent and transform, takes the name");
    // Breadth first: the root's children (by ID) come before the grandchild.
    const auto child_copy = *s.inspect(created[1]), sibling_copy = *s.inspect(created[2]), grand_copy = *s.inspect(created[3]);
    check(child_copy.name == "Child" && child_copy.parent == created[0] && sibling_copy.name == "Sibling" &&
              sibling_copy.parent == created[0] && grand_copy.name == "Grandchild" && grand_copy.parent == created[1],
          "Copies are wired to copied parents");
    check(grand_copy.components.mesh == red, "Components copied");
    for (const auto id : {holder, root, child, grandchild, sibling})
        check(*s.inspect(id) == *std::find_if(before.entities.begin(), before.entities.end(), [&](const EntityRecord &e) { return e.id == id; }),
              "Originals untouched");
    ok(b.undo(owner, b.revision()));
    check(s.snapshot().entities == before.entities, "One undo removes every copy");
    ok(b.redo(owner, b.revision()));
    check(s.inspect(created[3]) && s.inspect(created[3])->parent == created[1], "Redo restores the same IDs");
    ok(b.execute(owner, b.revision(), DuplicateEntity{grandchild, ""}));
    check(s.inspect(s.snapshot().entities.back().id)->name == "Grandchild", "Empty name keeps the original");
    error(b.execute(owner, b.revision(), DuplicateEntity{999, ""}), ErrorCode::NotFound);
    error(b.execute(owner, b.revision(), DuplicateEntity{root, std::string(257, 'x')}), ErrorCode::InvalidArgument);
    // Inside a batch, later commands see the copies.
    const auto revision = b.revision();
    const auto next = s.snapshot().next_id;
    const Command batch[] = {DuplicateEntity{sibling, "Twin"}, RenameEntity{next, "Twin renamed"}};
    ok(b.execute(owner, revision, std::span<const Command>(batch)));
    check(s.inspect(next)->name == "Twin renamed" && b.revision() == revision + 1, "Duplicate composes in one transaction");
}
void components() {
    Scene s;
    CommandBus b(s);
    const MeshComponent red{BuiltinMesh::Sphere, {1, 0, 0}, 0.25, 0.5};
    auto created = b.execute(owner, 0, CreateEntity{"Ball", {}, 0, 0, {red, {}, {}}});
    ok(created);
    const auto ball = created.value().created.at(0);
    check(s.inspect(ball)->components == Components{red, {}, {}}, "CreateEntity components");
    const auto lamp = create(b, "Lamp");
    check(s.inspect(lamp)->components == Components{}, "Entities start without components");
    const CameraComponent lens{45, 0.5, 200, false};
    const LightComponent point{LightType::Point, {1, 0.5, 0.25}, 1500, 4};
    ok(b.execute(owner, b.revision(), SetCamera{lamp, lens}));
    ok(b.execute(owner, b.revision(), SetLight{lamp, point}));
    check(s.inspect(lamp)->components == Components{{}, lens, point}, "Set camera and light");
    // The scene mirrors components into Flecs; inspect() reads them back from there.
    int meshes = 0, lights = 0;
    s.ecs().native().each([&](const StableId &id, const MeshComponent &m) { meshes += id.value == ball && m == red; });
    s.ecs().native().each([&](const StableId &id, const LightComponent &l) { lights += id.value == lamp && l == point; });
    check(meshes == 1 && lights == 1, "Components not mirrored into Flecs");
    ok(b.execute(owner, b.revision(), SetLight{lamp, std::nullopt}));
    check(!s.inspect(lamp)->components.light, "Remove light");
    lights = 0;
    s.ecs().native().each([&](const StableId &, const LightComponent &) { ++lights; });
    check(lights == 0, "Removed component still in Flecs");
    ok(b.undo(owner, b.revision()));
    check(s.inspect(lamp)->components.light == point, "Undo remove light");
    ok(b.redo(owner, b.revision()));
    ok(b.undo(owner, b.revision()));
    ok(b.execute(owner, b.revision(), DeleteEntity{ball}));
    ok(b.undo(owner, b.revision()));
    check(s.inspect(ball)->components.mesh == red, "Delete undo restores components");
    // Invalid values are rejected without changing the scene.
    const auto revision = b.revision();
    const auto before = s.snapshot();
    MeshComponent bright = red; bright.color.x = 1.5;
    CameraComponent flat = lens; flat.far_plane = flat.near_plane;
    LightComponent dark = point; dark.intensity = -1;
    MeshComponent unknown = red; unknown.mesh = BuiltinMesh(9);
    error(b.execute(owner, revision, SetMesh{ball, bright}), ErrorCode::InvalidArgument);
    error(b.execute(owner, revision, SetMesh{ball, unknown}), ErrorCode::InvalidArgument);
    error(b.execute(owner, revision, SetCamera{lamp, flat}), ErrorCode::InvalidArgument);
    error(b.execute(owner, revision, SetLight{lamp, dark}), ErrorCode::InvalidArgument);
    error(b.execute(owner, revision, SetMesh{999, red}), ErrorCode::NotFound);
    check(b.revision() == revision && s.snapshot() == before, "Rejected component edit changed the scene");
    // Exact text round trip with every component kind, and a deterministic writer.
    std::ostringstream out;
    ok(write_scene(out, s.snapshot()));
    check(out.str().find("MESH 1 sphere 1 0 0 0.25 0.5 - - - 1 1\n") != std::string::npos &&
              out.str().find("CAMERA 2 45 0.5 200 0\n") != std::string::npos &&
              out.str().find("LIGHT 2 point 1 0.5 0.25 1500 4 25 35 0\n") != std::string::npos,
          "Component lines not written as documented");
    std::istringstream in(out.str());
    auto loaded = read_scene(in);
    ok(loaded);
    check(loaded.value() == s.snapshot(), "Lossy component serialization");
    std::ostringstream again;
    ok(write_scene(again, loaded.value()));
    check(again.str() == out.str(), "Component serialization not deterministic");
    const std::string head = "ENGINE_SCENE 3 3 2 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 ENTITY 2 0 \"B\" 0 0 0 0 0 0 1 1 1 1 ";
    for (const std::string body :
         {"COMPONENTS 1 MESH 7 cube 1 1 1 0.5 0", "COMPONENTS 2 MESH 1 cube 1 1 1 0.5 0 MESH 1 cube 1 1 1 0.5 0",
          "COMPONENTS 1 MESH 1 cone 1 1 1 0.5 0", "COMPONENTS 1 MESH 1 cube 1 1", "COMPONENTS 1 MESH 1 cube 2 1 1 0.5 0",
          "COMPONENTS 1 CAMERA 1 60 0.1 100 2", "COMPONENTS 1 CAMERA 1 60 1 1 1", "COMPONENTS 1 LIGHT 1 spot 1 1 1 1 1",
          "COMPONENTS 1 LIGHT 1 point 1 1 1 1 0", "COMPONENTS 1 AUDIO 1", "COMPONENTS 7", "COMPONENTS 0 MESH 1 cube 1 1 1 0.5 0"}) {
        std::istringstream bad(head + body);
        check(!read_scene(bad), "Malformed component record accepted");
    }
    std::istringstream good(head + "COMPONENTS 2 LIGHT 2 directional 1 1 1 0 10 MESH 1 plane 0 0 0 0 1");
    auto parsed = read_scene(good);
    ok(parsed);
    check(parsed.value().entities[0].components.mesh->mesh == BuiltinMesh::Plane && parsed.value().entities[1].components.light &&
              !parsed.value().entities[0].components.light,
          "Component records in any order");
}
void asset_references() {
    Scene s;
    CommandBus b(s);
    const auto id = create(b, "Model");
    MeshComponent model;
    model.mesh_asset = {0x6a1f0c3e9b2d4a01ull, "models/hel \"met\".glb"};
    model.texture = {0x0000000000000abcull, "t/wood.png"};
    ok(b.execute(owner, b.revision(), SetMesh{id, model}));
    // References are part of the record: undo, snapshot and exact text round trip.
    std::ostringstream out;
    ok(write_scene(out, s.snapshot()));
    check(out.str().find("6a1f0c3e9b2d4a01 \"models/hel \\\"met\\\".glb\" 0000000000000abc \"t/wood.png\" - 1 1\n") != std::string::npos,
          "Asset references not written as documented");
    std::istringstream in(out.str());
    auto loaded = read_scene(in);
    ok(loaded);
    check(loaded.value() == s.snapshot(), "Asset references lost in a round trip");
    ok(b.undo(owner, b.revision()));
    check(!s.inspect(id)->components.mesh, "Undo did not remove the reference");
    ok(b.redo(owner, b.revision()));
    check(s.inspect(id)->components.mesh->texture.path == "t/wood.png", "Redo did not restore the reference");
    // Half a reference, control characters and oversized paths are refused by commands and by the reader.
    const auto revision = b.revision();
    for (const AssetRef &bad : {AssetRef{1, ""}, AssetRef{0, "a.glb"}, AssetRef{1, "a\nb.glb"},
                               AssetRef{1, std::string(max_asset_path_bytes + 1, 'a')}}) {
        MeshComponent wrong;
        wrong.mesh_asset = bad;
        error(b.execute(owner, revision, SetMesh{id, wrong}), ErrorCode::InvalidArgument);
        wrong = {};
        wrong.texture = bad;
        error(b.execute(owner, revision, SetMesh{id, wrong}), ErrorCode::InvalidArgument);
    }
    const std::string head = "ENGINE_SCENE 5 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 1 MESH 1 cube 1 1 1 0.5 0 ";
    for (const std::string &body : std::vector<std::string>
         {"", "-", "- x", "0000000000000001 - -", "0000000000000001", "1 \"a.glb\" -", "000000000000000g \"a.glb\" -",
          "0000000000000000 \"a.glb\" -", "- 0000000000000001 \"\"", "00000000000000001 \"a.glb\" -",
          "0000000000000001 \"" + std::string(max_asset_path_bytes + 1, 'a') + "\" -"}) {
        std::istringstream bad(head + body);
        check(!read_scene(bad), "Malformed asset reference accepted");
    }
    // Version 4 files have no reference fields.
    std::istringstream v4("ENGINE_SCENE 4 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 1 MESH 1 sphere 1 1 1 0.5 0");
    auto old = read_scene(v4);
    ok(old);
    check(old.value().entities[0].components.mesh->mesh == BuiltinMesh::Sphere &&
              old.value().entities[0].components.mesh->mesh_asset.empty(),
          "Version 4 mesh record");
    std::istringstream v4_extra("ENGINE_SCENE 4 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 1 MESH 1 sphere 1 1 1 0.5 0 - -");
    check(!read_scene(v4_extra), "Reference fields accepted in a version 4 file");
}
void format_v6() {
    Scene scene;
    CommandBus b(scene);
    Components all;
    MeshComponent mesh;
    mesh.material = {0x1122334455667788, "materials/a b.material"};
    mesh.material_slots = {{0, {1, "materials/one.material"}}, {3, {2, "materials/two.material"}}};
    mesh.uv_scale_u = 2;
    mesh.uv_scale_v = 0.5;
    all.mesh = mesh;
    LightComponent spot;
    spot.type = LightType::Spot;
    spot.inner_cone_degrees = 10;
    spot.outer_cone_degrees = 20;
    spot.cast_shadows = true;
    all.light = spot;
    RigidBodyComponent body;
    body.lock_rotation = true;
    all.body = body;
    ColliderComponent collider;
    collider.category = 4;
    collider.mask = 3;
    all.colliders = {collider};
    EnvironmentComponent environment;
    environment.source = EnvironmentSource::Image;
    environment.image = {9, "environments/sky.hdr"};
    environment.tone_mapping = ToneMapping::PbrNeutral;
    environment.shadow_quality = ShadowQuality::High;
    environment.ev100 = 7.5;
    environment.bloom = false;
    all.environment = environment;
    all.behaviors = {{"health", {{"max", 50}, {"regen", 0.25}}}, {"target", {}}};
    auto created = b.execute(owner, 0, CreateEntity{"All", {}, 0, 0, all});
    ok(created);
    const auto id = created.value().created.front();
    check(scene.inspect(id)->components == all, "Every new component is stored");
    // Round trip, exact and deterministic.
    std::ostringstream out;
    ok(write_scene(out, scene.snapshot()));
    const std::string text = out.str();
    for (const char *expected : {"ENGINE_SCENE 8 ", "MATSLOT 1 3 0000000000000002 \"materials/two.material\"\n",
                                 "LIGHT 1 spot 1 1 1 100000 10 10 20 1\n", " 1 0 1\n", "ENVIRONMENT 1 image 0000000000000009 \"environments/sky.hdr\" ",
                                 " 7.5 pbr_neutral high 60 1 0\n", "BEHAVIOR 1 health 2 max 50 regen 0.25\n", "BEHAVIOR 1 target 0\n", " 0 0 4 3\n"})
        check(text.find(expected) != std::string::npos, expected);
    std::istringstream in(text);
    auto parsed = read_scene(in);
    ok(parsed);
    check(parsed.value().entities[0].components == all, "Format 6 round trip");
    std::ostringstream again;
    ok(write_scene(again, parsed.value()));
    check(again.str() == text, "Format 6 writes the same text twice");
    // Records in any order: a slot before its mesh.
    std::istringstream shuffled("ENGINE_SCENE 6 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 2 MATSLOT 1 2 0000000000000002 \"b\" MESH 1 cube 1 1 1 0.5 0 - - - 1 1");
    auto reordered = read_scene(shuffled);
    ok(reordered);
    check(reordered.value().entities[0].components.mesh->material_slots.size() == 1, "A slot record may come first");
    // New commands, undoable.
    ok(b.execute(owner, b.revision(), SetBehaviors{id, {}}));
    check(scene.inspect(id)->components.behaviors.empty(), "Behaviors removed");
    ok(b.undo(owner, b.revision()));
    check(scene.inspect(id)->components.behaviors.size() == 2, "Behaviors restored by undo");
    ok(b.execute(owner, b.revision(), SetEnvironment{id, std::nullopt}));
    check(!scene.inspect(id)->components.environment, "Environment removed");
    ok(b.undo(owner, b.revision()));
    check(scene.inspect(id)->components.environment == environment, "Environment restored by undo");
    // Validation guards commands.
    const auto rejected = [&](Components c) { error(b.execute(owner, b.revision(), CreateEntity{"Bad", {}, 0, 0, std::move(c)}), ErrorCode::InvalidArgument); };
    MeshComponent bad_uv; bad_uv.uv_scale_u = 0;
    rejected({bad_uv, {}, {}});
    MeshComponent bad_slots; bad_slots.material_slots = {{1, {1, "a"}}, {1, {2, "b"}}};
    rejected({bad_slots, {}, {}});
    MeshComponent empty_slot; empty_slot.material_slots = {{0, {}}};
    rejected({empty_slot, {}, {}});
    MeshComponent half_ref; half_ref.material = {0, "a"};
    rejected({half_ref, {}, {}});
    LightComponent wide; wide.type = LightType::Spot; wide.outer_cone_degrees = 100;
    rejected({{}, {}, wide});
    LightComponent crossed; crossed.inner_cone_degrees = 40; crossed.outer_cone_degrees = 30;
    rejected({{}, {}, crossed});
    const auto with_environment = [&](EnvironmentComponent e) { Components c; c.environment = e; rejected(c); };
    EnvironmentComponent no_image; no_image.source = EnvironmentSource::Image;
    with_environment(no_image);
    EnvironmentComponent dark; dark.intensity = -1;
    with_environment(dark);
    EnvironmentComponent far_ev; far_ev.ev100 = 99;
    with_environment(far_ev);
    EnvironmentComponent no_distance; no_distance.shadow_distance = 0;
    with_environment(no_distance);
    const auto with_behaviors = [&](std::vector<BehaviorComponent> list) { Components c; c.behaviors = std::move(list); rejected(c); };
    with_behaviors({{"Bad Type", {}}});
    with_behaviors({{"", {}}});
    with_behaviors({{"same", {}}, {"same", {}}});
    with_behaviors({{"a", {{"k", 1}, {"k", 2}}}});
    with_behaviors({{"a", {{"k", std::nan("")}}}});
    with_behaviors({{"a", {{"Bad Key", 1}}}});
    // Malformed records are refused by the reader.
    const std::string head = "ENGINE_SCENE 6 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 ";
    for (const std::string &record : std::vector<std::string>{
             "COMPONENTS 1 MESH 1 cube 1 1 1 0.5 0 - -",                         // Version 5's fields only.
             "COMPONENTS 1 MESH 1 cube 1 1 1 0.5 0 - - - 0 1",                   // UV scale.
             "COMPONENTS 1 LIGHT 1 cone 1 1 1 1 1 10 20 0",
             "COMPONENTS 1 LIGHT 1 spot 1 1 1 1 1 10 20",
             "COMPONENTS 1 LIGHT 1 spot 1 1 1 1 1 10 20 2",
             "COMPONENTS 1 BODY 1 dynamic 0 0 0 0 0 0 0 0 1 1 0",                // No lock flag.
             "COMPONENTS 1 COLLIDER 1 box 0 0 0 0 0 0 1 1 1 1 1 1 1000 0.6 0 0 0", // No filter.
             "COMPONENTS 1 MATSLOT 1 0 -",
             "COMPONENTS 2 MATSLOT 1 0 0000000000000001 \"a\" MATSLOT 1 0 0000000000000002 \"b\"",
             "COMPONENTS 1 ENVIRONMENT 1 candle - 1 1 1 1 1 1 1 1 1 1 0 1 15 aces medium 60 1 1",
             "COMPONENTS 1 ENVIRONMENT 1 procedural - 1 1 1 1 1 1 1 1 1 1 0 1 15 blurry medium 60 1 1",
             "COMPONENTS 1 ENVIRONMENT 1 procedural - 1 1 1 1 1 1 1 1 1 1 0 1 15 aces ultra 60 1 1",
             "COMPONENTS 1 ENVIRONMENT 1 procedural - 1 1 1",
             "COMPONENTS 2 ENVIRONMENT 1 procedural - 1 1 1 1 1 1 1 1 1 1 0 1 15 aces medium 60 1 1 ENVIRONMENT 1 procedural - 1 1 1 1 1 1 1 1 1 1 0 1 15 aces medium 60 1 1",
             "COMPONENTS 1 BEHAVIOR 1 a 1 k",
             "COMPONENTS 1 BEHAVIOR 1 a 99 k 1",
             "COMPONENTS 1 BEHAVIOR 1 a 1 k nan",
             "COMPONENTS 1 BEHAVIOR 7 a 0"}) {
        std::istringstream bad(head + record);
        check(!read_scene(bad), ("Malformed version 6 record accepted: " + record).c_str());
    }
    // New records and values do not exist in older versions.
    for (const char *old : {"ENGINE_SCENE 5 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 1 BEHAVIOR 1 a 0",
                            "ENGINE_SCENE 5 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 1 MATSLOT 1 0 0000000000000001 \"a\"",
                            "ENGINE_SCENE 5 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 1 LIGHT 1 spot 1 1 1 1 1"}) {
        std::istringstream bad(old);
        check(!read_scene(bad), old);
    }
    // Version 5 records keep their meaning, and the defaults fill the new fields.
    std::istringstream v5("ENGINE_SCENE 5 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 3 MESH 1 cube 1 1 1 0.5 0 - - BODY 1 dynamic 0 0 0 0 0 0 0 0 1 1 0 LIGHT 1 point 1 1 1 5 6");
    auto loaded = read_scene(v5);
    ok(loaded);
    const auto &old_components = loaded.value().entities[0].components;
    check(old_components.mesh->material.empty() && old_components.mesh->uv_scale_u == 1 && !old_components.body->lock_rotation && !old_components.light->cast_shadows, "Version 5 defaults");
}
// Milestone 12, fix F3: the editor saved a 73 MB scene the reader, stopping at 64 MiB, then refused as a "Malformed
// COLLIDER record". Reader and writer now share max_scene_file_bytes: the writer refuses a longer scene, writing nothing,
// and the reader names the size when it stops there, wherever it is.
struct EndlessSpaces : std::streambuf {
    std::string prefix;
    std::array<char, 1 << 16> spaces{};
    bool prefix_given = false;
    std::size_t given = 0;
    explicit EndlessSpaces(std::string text) : prefix(std::move(text)) { spaces.fill(' '); }
    int_type underflow() override {
        if (!prefix_given) {
            prefix_given = true;
            setg(prefix.data(), prefix.data(), prefix.data() + prefix.size());
        } else {
            given += spaces.size();
            setg(spaces.data(), spaces.data(), spaces.data() + spaces.size());
        }
        return traits_type::to_int_type(*gptr());
    }
};
void scene_file_size_limit() {
    check(max_scene_file_bytes == std::size_t(256) << 20, "The scene file limit is 256 MiB");
    // Stopped inside a record (a MESH whose fields never come): the size is named, not the record.
    {
        EndlessSpaces source("ENGINE_SCENE 8 2 1\nENTITY 1 0 \"Big\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 1\nMESH 1 cube");
        std::istream in(&source);
        const auto read = read_scene(in);
        check(!read, "A scene past the limit was read");
        check(read.error().message.find("over 256 MiB") != std::string::npos && read.error().message.find("MESH") == std::string::npos,
              ("The size is named, not the record: " + read.error().message).c_str());
        check(source.given >= max_scene_file_bytes - (1 << 16) && source.given <= max_scene_file_bytes + (1 << 16), "The reader stops at the limit");
    }
    // The last byte that fits and the first that does not, as spaces and as something else.
    {
        const std::string scene = "ENGINE_SCENE 8 1 0 COMPONENTS 0";
        struct Padded : EndlessSpaces {
            std::size_t left;
            std::string last;
            Padded(const std::string &text, std::size_t count, std::string end) : EndlessSpaces(text), left(count), last(std::move(end)) {}
            int_type underflow() override {
                if (!prefix_given) return EndlessSpaces::underflow();
                if (!left) {
                    if (last.empty()) return traits_type::eof();
                    prefix = std::exchange(last, {});
                    setg(prefix.data(), prefix.data(), prefix.data() + prefix.size());
                    return traits_type::to_int_type(*gptr());
                }
                const auto count = std::min(left, spaces.size());
                left -= count;
                setg(spaces.data(), spaces.data(), spaces.data() + count);
                return traits_type::to_int_type(*gptr());
            }
        };
        const auto padded = [](const std::string &scene, std::size_t bytes, const std::string &end) {
            Padded source(scene, bytes - scene.size() - end.size(), end);
            std::istream in(&source);
            const auto read = read_scene(in);
            return read ? std::string("read") : read.error().message;
        };
        const std::string trailing = "Trailing scene content or input limit exceeded";
        check(padded(scene, max_scene_file_bytes, "") == "read", "A scene file of just the limit is read");
        check(padded(scene, max_scene_file_bytes + 1, "").find("over 256 MiB") != std::string::npos, "One byte more is refused for the size");
        check(padded(scene, max_scene_file_bytes, "x") == trailing, "What trails in the last byte is refused");
        check(padded(scene, max_scene_file_bytes + 1, "x") == trailing, "What trails right past the limit is not taken for the end");
        const std::string cut = "ENGINE_SCENE 8 1 0 COMPONENTS";
        check(padded(cut, max_scene_file_bytes, "00") == "read", "A number that ends with the limit is read");
        check(padded(cut, max_scene_file_bytes + 1, "00").find("over 256 MiB") != std::string::npos, "One the limit cuts in two is refused for the size");
    }
    // A scene that writes out longer than the limit (64 colliders an entity, numbers of 17 digits: about 26 KB an
    // entity) is refused and nothing reaches the stream; a few entities fewer write and read back.
    SceneSnapshot big;
    ColliderComponent collider;
    collider.center = {0.1, 0.2, 0.3};
    collider.half_extents = {0.7, 0.9, 1.1};
    collider.radius = 0.3;
    collider.half_height = 0.7;
    collider.density = 1000.1;
    collider.friction = 0.3;
    collider.restitution = 0.1;
    collider.category = 0x7fffffffffffffffull;
    // What one entity takes with the shortest id and with the longest the scene below has: bounds either way.
    const auto bytes_of_one = [&](EntityId id) {
        SceneSnapshot single;
        single.next_id = id + 1;
        single.entities.push_back({id, "Rock pile 0000000", 0, {}});
        single.entities.back().components.colliders.assign(max_colliders_per_entity, collider);
        std::ostringstream one;
        ok(write_scene(one, single));
        return one.view().size();
    };
    const std::size_t least = bytes_of_one(1), most = bytes_of_one(99999), entities = max_scene_file_bytes / least + 2;
    big.next_id = entities + 1;
    big.entities.reserve(entities);
    for (std::size_t i = 0; i < entities; ++i) {
        char name[32];
        std::snprintf(name, sizeof name, "Rock pile %07zu", i);
        big.entities.push_back({EntityId(i + 1), name, 0, {}});
        big.entities.back().components.colliders.assign(max_colliders_per_entity, collider);
    }
    std::ostringstream out;
    const auto refused = write_scene(out, big);
    check(!refused, "A scene too big to read again was written");
    check(refused.error().message.find("too big to save") != std::string::npos && refused.error().message.find("256 MiB") != std::string::npos,
          ("The refusal says why: " + refused.error().message).c_str());
    check(out.view().empty() && out.good(), "Nothing was written");
    // Under the limit: written whole and read back the same.
    big.entities.resize(max_scene_file_bytes / most - 2);
    big.next_id = big.entities.size() + 1;
    std::stringstream fits;
    ok(write_scene(fits, big));
    check(fits.view().size() <= max_scene_file_bytes && fits.view().size() > max_scene_file_bytes / 100 * 99, "Close to the limit");
    auto back = read_scene(fits);
    ok(back);
    check(back.value() == big, "A scene just under the limit reads back the same");
}
// Milestone 12, fix F3: a 65th material slot and a 17th behavior were refused as "Duplicate ... record"; it is the count.
void count_limits_are_named() {
    const auto refusal = [](const std::string &records) {
        std::istringstream in("ENGINE_SCENE 8 2 1\nENTITY 1 0 \"E\" 0 0 0 0 0 0 1 1 1 1\n" + records);
        const auto read = read_scene(in);
        return read ? std::string("accepted") : read.error().message;
    };
    const auto many = [](std::size_t count, const std::string &record) {
        std::string text = "COMPONENTS " + std::to_string(count) + "\n";
        for (std::size_t i = 0; i < count; ++i) {
            auto line = record;
            if (const auto at = line.find('#'); at != std::string::npos) line.replace(at, 1, std::to_string(i));
            text += line + "\n";
        }
        return text;
    };
    const std::string slots_65 = refusal(many(65, "MATSLOT 1 # 0123456789abcdef \"s.material\""));
    check(slots_65 == "Too many MATSLOT records for one entity: at most 64", slots_65.c_str());
    check(refusal(many(64, "MATSLOT 1 # 0123456789abcdef \"s.material\"")) == "accepted", "64 material slots load");
    const std::string behaviors_17 = refusal(many(17, "BEHAVIOR 1 b# 0"));
    check(behaviors_17 == "Too many BEHAVIOR records for one entity: at most 16", behaviors_17.c_str());
    check(refusal(many(16, "BEHAVIOR 1 b# 0")) == "accepted", "16 behaviors load");
    const std::string colliders_65 = refusal(many(65, "COLLIDER 1 box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 1 1"));
    check(colliders_65 == "Too many COLLIDER records for one entity: at most 64", colliders_65.c_str());
    std::string values_33 = "COMPONENTS 1\nBEHAVIOR 1 b 33";
    for (int i = 0; i < 33; ++i) values_33 += " k" + std::to_string(i) + " 1";
    const std::string values = refusal(values_33 + "\n");
    check(values == "BEHAVIOR record with 33 values: at most 32", values.c_str());
    const auto bones = [&](std::size_t count) {
        std::string text = many(count, "RAGBONE 1 \"b#\" 0 0 0 -1 -1");
        const std::string first = "COMPONENTS " + std::to_string(count + 1) + "\nRAGDOLL 1 0 1000 30 20 0\n";
        return refusal(first + text.substr(text.find('\n') + 1));
    };
    check(bones(257) == "Too many RAGBONE records for one entity: at most 256", bones(257).c_str());
    check(bones(256) == "accepted", bones(256).c_str());
    // Kinds an entity has once are still duplicates.
    const std::string twice = refusal("COMPONENTS 2\nCAMERA 1 60 0.1 100 1\nCAMERA 1 60 0.1 100 1\n");
    check(twice == "Duplicate CAMERA record for one entity", twice.c_str());
}
void malformed_serialization() {
    for (const auto *text :
         {"WRONG 1 1 0", "ENGINE_SCENE 2 1 0", "ENGINE_SCENE 1 0 0", "ENGINE_SCENE 1 1 100001",
          "ENGINE_SCENE 1 1 0 trailing", "ENGINE_SCENE 1 2 1 ENTITY 1 0 \"x\" 0 0",
          "ENGINE_SCENE 0 1 0", "ENGINE_SCENE 9 1 0 COMPONENTS 0", "ENGINE_SCENE 2 1 0 COMPONENTS",
          "ENGINE_SCENE 2 1 0 COMPONENTS -1", "ENGINE_SCENE 2 1 0 COMPONENTS 1 MESH 1",
          "ENGINE_SCENE 2 1 0 COMPONENTS 0 trailing", "ENGINE_SCENE 1 1 0 COMPONENTS 0"}) {
        std::istringstream in(text);
        check(!read_scene(in), "Malformed scene accepted");
    }
    // Version 1 files (no COMPONENTS section) still load, and are written back as the current version.
    std::istringstream legacy("ENGINE_SCENE 1 3 1\nENTITY 2 0 \"Legacy\" 1 2 3 0 0 0 1 1 1 1\n");
    auto upgraded = read_scene(legacy);
    ok(upgraded);
    check(upgraded.value().next_id == 3 && upgraded.value().entities.size() == 1 &&
              upgraded.value().entities[0].name == "Legacy" &&
              upgraded.value().entities[0].transform.position == Vec3{1, 2, 3},
          "Version 1 scene not read");
    // Before components existed every entity was drawn as the built-in cube; the upgrade keeps that.
    check(upgraded.value().entities[0].components == Components{MeshComponent{}, {}, {}},
          "Version 1 entities must become default cubes");
    std::ostringstream rewritten;
    ok(write_scene(rewritten, upgraded.value()));
    check(rewritten.str().rfind("ENGINE_SCENE " + std::to_string(scene_format_version) + " 3 1\n", 0) == 0 &&
              rewritten.str().find("\nCOMPONENTS 1\nMESH 2 cube ") != std::string::npos,
          "Scene not written in the current format");
    std::istringstream v2("ENGINE_SCENE 2 3 1\nENTITY 2 0 \"S1\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 0\n");
    auto from_v2 = read_scene(v2);
    ok(from_v2);
    check(from_v2.value().entities[0].components.mesh == MeshComponent{}, "Version 2 entities must become default cubes");
    std::istringstream huge("ENGINE_SCENE 1 2 1 ENTITY 1 0 \"" + std::string(1000, 'x') +
                            "\" 0 0 0 0 0 0 1 1 1 1");
    check(!read_scene(huge), "Unbounded name accepted");
    SceneSnapshot cycle{3, {{1, "A", 2, {}}, {2, "B", 1, {}}}};
    error(Scene::validate(cycle), ErrorCode::Cycle);
    SceneSnapshot duplicate{3, {{1, "A", 0, {}}, {1, "B", 0, {}}}};
    error(Scene::validate(duplicate), ErrorCode::InvalidArgument);
}
void history_bound_and_noop() {
    Scene s;
    CommandBus b(s, 2);
    auto id = create(b);
    ok(b.execute(owner, b.revision(), RenameEntity{id, "B"}));
    ok(b.execute(owner, b.revision(), RenameEntity{id, "C"}));
    check(b.undo_size() == 2, "History limit ignored");
    auto rev = b.revision();
    ok(b.execute(owner, rev, RenameEntity{id, "C"}));
    check(b.revision() == rev, "No-op advanced revision");
    ok(b.undo(owner, b.revision()));
    ok(b.undo(owner, b.revision()));
    error(b.undo(owner, b.revision()), ErrorCode::InvalidState);
    check(s.inspect(id)->name == "Entity", "History restoration");
}
// Milestone 11: what an opened document starts with. Undo and redo are empty afterwards; the scene, the revision (the
// editor's clean mark compares against it) and recorded() stay; a transaction must end first; new steps record as before.
void clear_history() {
    Scene s;
    CommandBus b(s);
    auto id = create(b, "A");
    ok(b.execute(owner, b.revision(), RenameEntity{id, "B"}));
    ok(b.execute(owner, b.revision(), RenameEntity{id, "C"}));
    ok(b.undo(owner, b.revision()));
    check(b.undo_size() == 2 && b.redo_size() == 1, "History before clearing");
    const auto revision = b.revision();
    const auto recorded = b.recorded();
    const auto before = s.snapshot();
    ok(b.clear_history());
    check(b.undo_size() == 0 && b.redo_size() == 0, "Clearing leaves undo and redo empty");
    check(b.latest_name().empty(), "No latest step after clearing");
    check(b.revision() == revision, "Clearing keeps the revision");
    check(b.recorded() == recorded, "Clearing keeps the count of recorded steps");
    check(s.snapshot() == before && s.inspect(id)->name == "B", "Clearing leaves the scene as it was");
    error(b.undo(owner, b.revision()), ErrorCode::InvalidState);
    error(b.redo(owner, b.revision()), ErrorCode::InvalidState);
    check(b.revision() == revision, "A refused undo changes nothing");
    // A transaction must end first; its step is then recorded as usual.
    ok(b.begin_transaction("Drag"));
    ok(b.execute(owner, b.revision(), RenameEntity{id, "D"}));
    error(b.clear_history(), ErrorCode::InvalidState);
    ok(b.end_transaction());
    check(b.undo_size() == 1 && b.latest_name() == "Drag" && b.recorded() == recorded + 1, "A step after clearing is recorded");
    ok(b.undo(owner, b.revision()));
    check(s.inspect(id)->name == "B", "Undo after clearing goes back to the cleared state, no further");
    error(b.undo(owner, b.revision()), ErrorCode::InvalidState);
    ok(b.clear_history());
    check(b.redo_size() == 0, "Clearing drops redo steps too");
}
void thread_boundary() {
    Scene s;
    CommandBus b(s);
    bool rejected = false;
    std::thread t([&] {
        auto r = b.execute(owner, 0, CreateEntity{"No", {}, 0, 0});
        rejected = !r && r.error().code == ErrorCode::WrongThread;
    });
    t.join();
    check(rejected && s.size() == 0, "Wrong-thread mutation accepted");
}
struct Counter {
    int value = 0;
};
struct Client : ApplicationClient {
    int starts = 0, stops = 0, updates = 0, native_ticks = 0;
    bool throw_update = false, stop_fixed = false;
    std::vector<std::uint64_t> ticks;
    flecs::entity_t counter = 0;
    Result<void> on_start(Application &a) override {
        ++starts;
        auto &w = a.scene()->ecs().native();
        counter = w.entity().set<Counter>({0}).id();
        w.system<Counter>().each([](Counter &c) { ++c.value; });
        return {};
    }
    void on_fixed_update(Application &a, const FixedUpdate &f) override {
        ticks.push_back(f.tick);
        if (stop_fixed)
            a.request_stop();
    }
    void on_update(Application &, const FrameUpdate &) override {
        ++updates;
        if (throw_update)
            throw std::runtime_error("Injected callback failure");
    }
    void on_stop(Application &a) noexcept override {
        ++stops;
        if (a.scene())
            native_ticks = a.scene()->ecs().native().entity(counter).get<Counter>().value;
    }
};
void deterministic_loop() {
    Client a, b;
    Application one(a), two(b);
    ok(one.start());
    ok(two.start());
    for (auto delta : {3ms, 7ms, 25ms, 5ms})
        ok(one.advance(delta));
    for (auto delta : {10ms, 10ms, 10ms, 10ms})
        ok(two.advance(delta));
    check(a.ticks == b.ticks && one.tick() == 4, "Equal elapsed inputs gave different fixed ticks");
    auto f = one.advance(5ms);
    ok(f);
    check(f.value().interpolation == 0.5, "Interpolation wrong");
    ok(one.shutdown());
    ok(one.shutdown());
    ok(two.shutdown());
    check(a.stops == 1 && b.stops == 1 && a.native_ticks == 4,
          "Shutdown or Flecs scheduling failed");
    check(!one.scene() && !one.commands(), "World not released");
    error(one.start(), ErrorCode::InvalidState);
}
void catchup_and_invalid_time() {
    Client c;
    Application app(c, LoopConfig{10ms, 50ms, 2});
    ok(app.start());
    auto f = app.advance(100ms);
    ok(f);
    check(f.value().fixed_steps == 2 && f.value().dropped == 80ms, "Catch-up limit incorrect");
    error(app.advance(-1ns), ErrorCode::InvalidArgument);
    check(app.tick() == 2, "Negative time changed tick");
    auto next = app.advance(5ms);
    ok(next);
    check(next.value().fixed_steps == 0 && next.value().interpolation == 0.5,
          "Residual time incorrect");
    ok(app.shutdown());
    Client invalid;
    Application bad(invalid, LoopConfig{0ns, 50ms, 2});
    error(bad.start(), ErrorCode::InvalidArgument);
}
void callback_failure_and_stop() {
    Client c;
    c.throw_update = true;
    Application app(c);
    ok(app.start());
    error(app.advance(10ms), ErrorCode::Internal);
    check(app.state() == ApplicationState::Stopped && c.stops == 1,
          "Exception did not safely shut down");
    Client stop;
    stop.stop_fixed = true;
    Application other(stop);
    ok(other.start());
    ok(other.advance(30ms));
    check(other.tick() == 1 && stop.stops == 1 && stop.updates == 0, "Stop request ignored");
}
// Milestone 12, slice 1a: the reads without a snapshot say what a snapshot says.
void reads_agree_with_snapshots() {
    Scene scene;
    CommandBus bus(scene);
    const auto a = create(bus, "A"), b = create(bus, "B", a), twin = create(bus, "B"), last = create(bus, "Last", twin);
    Components lit;
    lit.light = LightComponent{};
    lit.colliders = {ColliderComponent{}, ColliderComponent{}};
    lit.behaviors = {BehaviorComponent{"mover", {{"speed", 2}}}};
    ok(bus.execute(owner, bus.revision(), CreateEntity{"Lit", {}, 0, 0, lit}));
    const auto agrees = [&] {
        const auto s = scene.snapshot();
        std::size_t at = 0;
        scene.for_each([&](const EntityView &e) {
            const auto &r = s.entities.at(at++);
            check(e.id() == r.id && e.name() == r.name && e.parent() == r.parent && e.transform() == r.transform, "A view differs from its record");
            const auto *light = e.get<LightComponent>();
            check((light != nullptr) == r.components.light.has_value() && (!light || *light == *r.components.light), "A view's light differs");
            check(e.get<CameraComponent>() == nullptr, "A view has a component its record has not");
            check(std::ranges::equal(e.colliders(), r.components.colliders) && std::ranges::equal(e.behaviors(), r.components.behaviors), "A view's lists differ");
        });
        check(at == s.entities.size(), "for_each missed an entity");
        const auto ids = scene.ids();
        check(ids.size() == s.entities.size(), "ids() missed an entity");
        for (std::size_t i = 0; i < ids.size(); ++i)
            check(ids[i] == s.entities[i].id, "ids() is out of order");
    };
    agrees();
    check(scene.find_by_name("B") == b && scene.find_by_name("Nobody") == 0, "find_by_name gives the first by ID");
    check(scene.with<LightComponent>().size() == 1 && scene.with<ColliderComponent>() == scene.with<LightComponent>() && scene.with<BehaviorComponent>() == scene.with<LightComponent>() &&
              scene.with<CameraComponent>().empty(), "with<> found the wrong entities");
    check(scene.contains(last) && !scene.contains(999) && scene.view(last)->name() == "Last" && !scene.view(999), "contains or view is wrong");
    int seen = 0;
    scene.for_each([&](const EntityView &) { return ++seen < 2; });
    check(seen == 2, "for_each went on after false");
    ok(bus.execute(owner, bus.revision(), DeleteEntity{b}));
    agrees();
    check(scene.find_by_name("B") == twin, "find_by_name still finds a deleted entity");
    bool threw = false;
    std::thread([&] { try { (void)scene.ids(); } catch (const std::logic_error &) { threw = true; } }).join();
    check(threw, "A read from another thread went through");
}
// The bus tells one listener of every entity a commit changed, and a copy kept from that alone stays the scene.
void change_listener() {
    Scene scene;
    CommandBus bus(scene);
    std::map<EntityId, EntityRecord> copy;
    int told = 0;
    bus.on_change([&](EntityId id, const EntityRecord *before, const EntityRecord *after) {
        ++told;
        const auto kept = copy.find(id);
        check(before ? kept != copy.end() && kept->second == *before : kept == copy.end(), "The listener was told of a state that was not");
        if (after)
            copy.insert_or_assign(id, *after);
        else
            copy.erase(id);
    });
    const auto same = [&] {
        const auto s = scene.snapshot();
        check(copy.size() == s.entities.size() && std::ranges::all_of(s.entities, [&](const EntityRecord &e) { return copy.at(e.id) == e; }), "The listener missed a change");
    };
    const auto a = create(bus, "A"), b = create(bus, "B", a);
    Transform moved;
    moved.position.x = 3;
    ok(bus.execute(owner, bus.revision(), SetTransform{a, moved}));
    ok(bus.execute(owner, bus.revision(), RenameEntity{b, "C"}));
    same();
    const int before = told;
    ok(bus.execute(owner, bus.revision(), RenameEntity{b, "C"})); // Changes nothing.
    error(bus.execute(owner, bus.revision(), RenameEntity{999, "X"}), ErrorCode::NotFound);
    check(told == before, "The listener was told of nothing");
    ok(bus.begin_transaction("Several"));
    ok(bus.execute(owner, bus.revision(), RenameEntity{a, "In it"}));
    ok(bus.execute(owner, bus.revision(), DeleteEntity{b}));
    same();
    ok(bus.abort_transaction(owner));
    same();
    ok(bus.execute(owner, bus.revision(), DeleteEntity{a}));
    same();
    for (int i = 0; i < 3; ++i) {
        ok(bus.undo(owner, bus.revision()));
        same();
    }
    ok(bus.redo(owner, bus.revision()));
    same();
    // Without history nothing is kept to tell of.
    CommandBus quiet(scene, 0);
    quiet.on_change([](EntityId, const EntityRecord *, const EntityRecord *) { check(false, "A bus without history told of a change"); });
    ok(quiet.execute(owner, quiet.revision(), RenameEntity{a, "Quiet"}));
    ok(quiet.execute(owner, quiet.revision(), CreateEntity{"Quiet too"}));
}
// Milestone 12, slice 1b: a watch lists what commits did to transforms, whichever way they were committed.
void transform_watch() {
    using What = TransformWatch::What;
    Scene scene;
    CommandBus bus(scene);
    const auto top = create(bus, "Top"), under = create(bus, "Under", top), alone = create(bus, "Alone");
    const auto at = [](double x) {
        Transform t;
        t.position.x = x;
        return t;
    };
    const auto worlds = scene.watch(What::Worlds), locals = scene.watch(What::Locals);
    check(worlds->of(scene) && worlds->worlds.empty() && locals->locals.empty(), "A new watch has something to say");
    using Ids = std::unordered_set<EntityId>;
    ok(bus.execute(owner, bus.revision(), SetTransform{top, at(1)}));
    ok(bus.execute(owner, bus.revision(), SetTransform{top, at(2)}));
    check(worlds->worlds == Ids{top, under} && worlds->locals.empty(), "A move is its subtree's");
    check(locals->locals.size() == 1 && locals->locals.at(top) == Transform{} && locals->worlds.empty(), "The first local of two moves is kept");
    worlds->worlds.clear();
    locals->locals.clear();
    // Neither a component nor a name moves anything; both with a move go the way of whole records.
    ok(bus.execute(owner, bus.revision(), RenameEntity{alone, "Named"}));
    ok(bus.execute(owner, bus.revision(), SetLight{alone, LightComponent{}}));
    error(bus.execute(owner, bus.revision(), SetTransform{999, at(1)}), ErrorCode::NotFound);
    check(worlds->worlds.empty() && locals->locals.empty(), "Something else than a move was told");
    const Command both[] = {RenameEntity{alone, "Moved"}, SetTransform{alone, at(5)}};
    ok(bus.execute(owner, bus.revision(), both));
    check(worlds->worlds == Ids{alone} && locals->locals.size() == 1 && locals->locals.at(alone) == Transform{}, "A move beside a rename was missed");
    worlds->worlds.clear();
    locals->locals.clear();
    // Undo, a new entity, one removed and one put under another.
    ok(bus.undo(owner, bus.revision()));
    check(worlds->worlds == Ids{alone} && locals->locals.at(alone) == at(5), "An undone move was missed");
    const auto born = create(bus, "Born", top);
    check(worlds->worlds == Ids{alone, born} && locals->locals.contains(born) && !locals->locals.at(born), "A new entity was missed");
    worlds->worlds.clear();
    locals->locals.clear();
    ok(bus.execute(owner, bus.revision(), SetParent{alone, top}));
    check(worlds->worlds == Ids{alone} && locals->locals.empty(), "A new parent moves the world transform alone");
    ok(bus.execute(owner, bus.revision(), DeleteEntity{born}));
    check(locals->locals.size() == 1 && locals->locals.at(born) == Transform{}, "A removed entity was missed");
    const auto clear = [&] {
        worlds->worlds.clear();
        locals->locals.clear();
    };
    clear();
    // Slice 1c's ways: each tells as the change it undoes, repeats or takes back does. A move alone stays one.
    ok(bus.undo(owner, bus.revision()));
    check(worlds->worlds == Ids{born} && locals->locals.size() == 1 && !locals->locals.at(born), "An entity brought back was missed");
    clear();
    ok(bus.redo(owner, bus.revision()));
    check(worlds->worlds.empty() && locals->locals.at(born) == Transform{}, "An entity removed again was missed");
    ok(bus.undo(owner, bus.revision()));
    clear();
    ok(bus.undo(owner, bus.revision())); // The new parent.
    check(worlds->worlds == Ids{alone} && locals->locals.empty(), "A parent put back was missed");
    ok(bus.execute(owner, bus.revision(), SetTransform{top, at(7)}));
    clear();
    const auto structure = scene.structure_revision(), revision = scene.revision();
    ok(bus.undo(owner, bus.revision()));
    check(worlds->worlds == Ids{top, under, born} && locals->locals.size() == 1 && locals->locals.at(top) == at(7), "An undone move is its subtree's");
    check(scene.structure_revision() == structure && scene.revision() != revision, "An undone move changed the scene's structure, or not its revision");
    ok(bus.redo(owner, bus.revision()));
    check(scene.structure_revision() == structure, "A move made again changed the scene's structure");
    clear();
    ok(bus.begin_transaction("Taken back"));
    const auto brief = create(bus, "Brief", under);
    ok(bus.execute(owner, bus.revision(), SetTransform{under, at(3)}));
    ok(bus.execute(owner, bus.revision(), DeleteEntity{born}));
    clear();
    const auto in_it = scene.structure_revision();
    ok(bus.abort_transaction(owner));
    check(worlds->worlds == Ids{under, born} && locals->locals.size() == 3 && locals->locals.at(under) == at(3) && !locals->locals.at(born) &&
              locals->locals.at(brief) == Transform{}, "What was taken back was missed");
    check(scene.structure_revision() != in_it && !scene.contains(brief), "Entities that came and went kept the structure revision");
    clear();
    const EntityId next = scene.next_id();
    ok(bus.execute(owner, bus.revision(), CreateEntities{{{"One", at(1), top}, {"Two", at(1), next}}}));
    check(worlds->worlds == Ids{next, next + 1} && locals->locals.size() == 2, "Entities made together were missed");
    clear();
    // Counter-moves that leave the lower one where it was, to the bit: a reader may care for the parent's scale, so it is
    // told of it when they are undone as when they were made (physics needs it).
    Transform twice, half;
    twice.scale = {1, 2, 1};
    half.scale = {1, 0.5, 1};
    const Command counter[] = {SetTransform{next, twice}, SetTransform{next + 1, half}};
    ok(bus.execute(owner, bus.revision(), SetTransform{next + 1, Transform{}}));
    ok(bus.execute(owner, bus.revision(), SetTransform{next, Transform{}}));
    ok(bus.execute(owner, bus.revision(), counter));
    clear();
    ok(bus.undo(owner, bus.revision()));
    check(worlds->worlds == Ids{next, next + 1} && locals->locals.size() == 2, "What stayed where it was under a move undone was missed");
    // Another scene is not this one, and a watch may outlive its scene.
    std::shared_ptr<TransformWatch> kept;
    {
        Scene gone;
        kept = gone.watch(What::Worlds);
        check(kept->of(gone) && !kept->of(scene) && !worlds->of(gone), "A watch took one scene for another");
    }
    check(!kept->of(scene), "A watch of a scene gone took another for it");
}
void replace_keeps_native_systems() {
    Scene s;
    CommandBus b(s);
    auto &w = s.ecs().native();
    int executions = 0;
    w.entity().set<Counter>({0});
    w.system<Counter>().each([&](Counter &) { ++executions; });
    SceneSnapshot loaded{11, {{10, "Loaded", 0, {}}}};
    ok(b.execute(owner, 0, ReplaceScene{loaded}));
    check(s.ecs().progress(0.01), "World progress failed");
    check(executions == 1 && s.inspect(10).has_value(),
          "Scene replacement destroyed native systems");
    ok(b.undo(owner, b.revision()));
    check(s.size() == 0, "Undo scene replacement failed");
    check(create(b) > 10, "Scene import allocator regressed");
}

void bounded_parser_and_stream_flags() {
    for (const auto &text :
         std::vector<std::string>{std::string(4096, 'X'), "ENGINE_SCENE 1 -1 0",
                                  "ENGINE_SCENE 1 2 1 " + std::string(4096, 'E'),
                                  "ENGINE_SCENE 1 2 1 ENTITY 1 0 \"x\" " + std::string(4096, '1'),
                                  "ENGINE_SCENE 1 2 1 ENTITY 1 0 \"x\" nan 0 0 0 0 0 1 1 1 1"}) {
        std::istringstream in(text);
        check(!read_scene(in), "Hostile input accepted");
    }
    Scene s;
    CommandBus b(s);
    create(b, "Escaped \"x\"");
    std::ostringstream out;
    out << std::hex << std::showpos << std::scientific;
    const auto flags = out.flags();
    ok(write_scene(out, s.snapshot()));
    check(out.flags() == flags, "Caller stream flags changed");
    std::istringstream in(out.str());
    auto parsed = read_scene(in);
    ok(parsed);
    check(parsed.value() == s.snapshot(), "Caller formatting corrupted scene format");
    std::ostringstream broken;
    broken.setstate(std::ios::badbit);
    check(!write_scene(broken, s.snapshot()), "Failed stream reported success");
}
struct StartClient : ApplicationClient {
    int mode = 0, stops = 0;
    bool resources_survived = false;
    Result<void> on_start(Application &a) override {
        if (mode == 0)
            return fail(ErrorCode::InvalidArgument, "Injected startup rejection");
        if (mode == 1)
            throw std::runtime_error("Injected startup exception");
        if (mode == 2)
            throw 17;
        error(a.advance(10ms), ErrorCode::InvalidState);
        ok(a.shutdown());
        resources_survived = a.scene() != nullptr && a.commands() != nullptr;
        return {};
    }
    void on_stop(Application &a) noexcept override {
        ++stops;
        auto ignored = a.shutdown();
        (void)ignored;
    }
};
void startup_failure_and_reentry() {
    for (int mode = 0; mode < 4; ++mode) {
        StartClient c;
        c.mode = mode;
        Application app(c);
        auto result = app.start();
        if (mode == 0)
            error(result, ErrorCode::InvalidArgument);
        else if (mode < 3)
            error(result, ErrorCode::Internal);
        else {
            ok(result);
            check(c.resources_survived, "Startup shutdown destroyed live callback resources");
        }
        check(c.stops == 1 && app.state() == ApplicationState::Stopped && !app.scene(),
              "Startup cleanup incomplete");
        ok(app.shutdown());
        check(c.stops == 1, "Stop callback invoked more than once");
    }
}
void transaction_limits_and_replace_rejection() {
    Scene s;
    CommandBus b(s);
    auto id = create(b);
    const auto before = s.snapshot();
    std::vector<Command> many(257, RenameEntity{id, "x"});
    error(b.execute(owner, b.revision(), std::span<const Command>(many)),
          ErrorCode::InvalidArgument);
    error(b.execute(owner, b.revision(), std::span<const Command>{}), ErrorCode::InvalidArgument);
    SceneSnapshot bad{2, {{1, "Broken", 99, {}}}};
    error(b.execute(owner, b.revision(), ReplaceScene{bad}), ErrorCode::NotFound);
    check(s.snapshot() == before && b.revision() == 1, "Rejected request mutated live state");
    error(b.undo({"reader", 1}, b.revision()), ErrorCode::PermissionDenied);
}
void timing_extremes() {
    Client c;
    Application app(c);
    ok(app.start());
    error(app.advance(Duration::max()), ErrorCode::InvalidArgument);
    check(app.tick() == 0 && app.state() == ApplicationState::Running,
          "Invalid large duration changed state");
    auto frame = app.advance(0ns);
    ok(frame);
    check(frame.value().fixed_steps == 0 && frame.value().interpolation == 0,
          "Zero delta advanced simulation");
    ok(app.shutdown());
    Client other;
    Application invalid(other, LoopConfig{1ns, 10ms, 1025});
    error(invalid.start(), ErrorCode::InvalidArgument);
}

// Version 7: one EMITTER per entity. Older versions refuse it; values are checked.
void format_v7() {
    Scene scene;
    CommandBus b(scene);
    Components all;
    all.emitter = ParticleEmitterComponent{{0x00000000000000ab, "effects/spark s.effect"}, false, true, 2.5};
    auto created = b.execute(owner, 0, CreateEntity{"Sparks", {}, 0, 0, all});
    ok(created);
    const auto id = created.value().created.front();
    check(scene.inspect(id)->components == all, "The emitter is stored");
    std::ostringstream out;
    ok(write_scene(out, scene.snapshot()));
    const std::string text = out.str();
    check(text.find("EMITTER 1 00000000000000ab \"effects/spark s.effect\" 0 1 2.5\n") != std::string::npos, text.c_str());
    std::istringstream in(text);
    auto parsed = read_scene(in);
    ok(parsed);
    check(parsed.value().entities[0].components == all, "Format 7 round trip");
    // Changed and removed through its command, with undo.
    auto changed = all.emitter;
    changed->rate_scale = 0;
    ok(b.execute(owner, b.revision(), SetParticleEmitter{id, changed}));
    check(scene.inspect(id)->components.emitter->rate_scale == 0, "The emitter command changes it");
    ok(b.execute(owner, b.revision(), SetParticleEmitter{id, std::nullopt}));
    check(!scene.inspect(id)->components.emitter, "An empty emitter command removes it");
    ok(b.undo(owner, b.revision()));
    check(scene.inspect(id)->components.emitter == changed, "Undo restores it");
    const std::string head = " 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS ";
    for (const std::string bad : {"ENGINE_SCENE 6" + head + "1 EMITTER 1 - 1 1 1",
                                  "ENGINE_SCENE 7" + head + "2 EMITTER 1 - 1 1 1 EMITTER 1 - 1 1 1",
                                  "ENGINE_SCENE 7" + head + "1 EMITTER 1 - 2 1 1",
                                  "ENGINE_SCENE 7" + head + "1 EMITTER 1 - 1 1 -1",
                                  "ENGINE_SCENE 7" + head + "1 EMITTER 1 - 1 1 1001",
                                  "ENGINE_SCENE 7" + head + "1 EMITTER 1 0000000000000001 1 1 1"}) {
        std::istringstream rejected(bad);
        check(!read_scene(rejected), bad.c_str());
    }
    std::istringstream empty_effect("ENGINE_SCENE 7" + head + "1 EMITTER 1 - 1 0 0");
    auto plain = read_scene(empty_effect);
    ok(plain);
    check(plain.value().entities[0].components.emitter == ParticleEmitterComponent{{}, true, false, 0},
          "An emitter without an effect is allowed");
}

// Version 7 also has one ANIMATOR and one ATTACH per entity (Milestone 5 slice 3).
void format_v7_animation() {
    Scene scene;
    CommandBus b(scene);
    Components character;
    character.animator = AnimatorComponent{{0x00000000000000cd, "chars/walk \"cycle\".glb"}, "Walk \"fast\"", -1.5, false, 0.25, false};
    auto made = b.execute(owner, 0, CreateEntity{"Hero", {}, 0, 0, character});
    ok(made);
    const auto hero = made.value().created.front();
    Components sword;
    sword.attach = AttachToBoneComponent{"hand.R"};
    auto held = b.execute(owner, b.revision(), CreateEntity{"Sword", {}, hero, 0, sword});
    ok(held);
    const auto blade = held.value().created.front();
    check(scene.inspect(hero)->components == character && scene.inspect(blade)->components == sword, "Animator and attachment are stored");
    std::ostringstream out;
    ok(write_scene(out, scene.snapshot()));
    const std::string text = out.str();
    check(text.find("ANIMATOR 1 00000000000000cd \"chars/walk \\\"cycle\\\".glb\" \"Walk \\\"fast\\\"\" -1.5 0 0.25 0\n") != std::string::npos, text.c_str());
    check(text.find("ATTACH 2 \"hand.R\"\n") != std::string::npos, text.c_str());
    std::istringstream in(text);
    auto parsed = read_scene(in);
    ok(parsed);
    check(parsed.value() == scene.snapshot(), "Animator and attachment round trip");
    // The defaults: the model's own clips, no clip yet, speed 1, looping, from the start, previewed.
    auto plain_animator = AnimatorComponent{};
    ok(b.execute(owner, b.revision(), SetAnimator{hero, plain_animator}));
    check(scene.inspect(hero)->components.animator == plain_animator, "The animator command changes it");
    ok(b.execute(owner, b.revision(), SetAttachToBone{blade, std::nullopt}));
    check(!scene.inspect(blade)->components.attach, "An empty attach command removes it");
    ok(b.undo(owner, b.revision()));
    check(scene.inspect(blade)->components.attach == sword.attach, "Undo restores it");
    std::ostringstream again;
    ok(write_scene(again, scene.snapshot()));
    check(again.str().find("ANIMATOR 1 - \"\" 1 1 0 1\n") != std::string::npos, again.str().c_str());
    // Invalid values are refused by the command and by the reader.
    auto fast = plain_animator;
    fast.speed = 11;
    error(b.execute(owner, b.revision(), SetAnimator{hero, fast}), ErrorCode::InvalidArgument);
    error(b.execute(owner, b.revision(), SetAttachToBone{blade, AttachToBoneComponent{""}}), ErrorCode::InvalidArgument);
    const std::string head = " 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS ";
    for (const std::string bad : {"ENGINE_SCENE 6" + head + "1 ANIMATOR 1 - \"\" 1 1 0 1",
                                  "ENGINE_SCENE 6" + head + "1 ATTACH 1 \"hand\"",
                                  "ENGINE_SCENE 7" + head + "2 ANIMATOR 1 - \"\" 1 1 0 1 ANIMATOR 1 - \"\" 1 1 0 1",
                                  "ENGINE_SCENE 7" + head + "2 ATTACH 1 \"a\" ATTACH 1 \"b\"",
                                  "ENGINE_SCENE 7" + head + "1 ANIMATOR 1 - \"\" 1 2 0 1",
                                  "ENGINE_SCENE 7" + head + "1 ANIMATOR 1 - \"\" 1 1 -1 1",
                                  "ENGINE_SCENE 7" + head + "1 ANIMATOR 1 - \"\" -10.5 1 0 1",
                                  "ENGINE_SCENE 7" + head + "1 ANIMATOR 1 - Walk 1 1 0 1",
                                  "ENGINE_SCENE 7" + head + "1 ATTACH 1 \"\"",
                                  "ENGINE_SCENE 7" + head + "1 ATTACH 1"}) {
        std::istringstream rejected(bad);
        check(!read_scene(rejected), bad.c_str());
    }
}

void format_v7_ragdoll() {
    Scene scene;
    CommandBus b(scene);
    Components character;
    RagdollComponent ragdoll;
    ragdoll.trigger = RagdollTrigger::OnDemand;
    ragdoll.density = 985;
    ragdoll.swing_degrees = 35;
    ragdoll.twist_degrees = 17.5;
    ragdoll.joint_friction = 0.25;
    ragdoll.bones = {{"hand \"L\"", RagdollBody::Own, 0.0625, 0, -1, -1}, {"tail", RagdollBody::None, 0, 0, -1, -1},
                     {"spine", RagdollBody::Auto, 0, 1200, 30, 10}};
    character.ragdoll = ragdoll;
    auto made = b.execute(owner, 0, CreateEntity{"Hero", {}, 0, 0, character});
    ok(made);
    const auto hero = made.value().created.front();
    check(scene.inspect(hero)->components == character, "The ragdoll is stored");
    std::ostringstream out;
    ok(write_scene(out, scene.snapshot()));
    const std::string text = out.str();
    check(text.find("COMPONENTS 4\n") != std::string::npos, text.c_str());
    check(text.find("RAGDOLL 1 1 985 35 17.5 0.25\n") != std::string::npos, text.c_str());
    check(text.find("RAGBONE 1 \"hand \\\"L\\\"\" 1 0.0625 0 -1 -1\nRAGBONE 1 \"tail\" 2 0 0 -1 -1\nRAGBONE 1 \"spine\" 0 0 1200 30 10\n") !=
              std::string::npos, text.c_str());
    std::istringstream in(text);
    auto parsed = read_scene(in);
    ok(parsed);
    check(parsed.value() == scene.snapshot(), "Ragdoll and its bones round trip");
    // The defaults: on death, water's density, 40 degrees of swing, 20 of twist, friction 0.5, no bone settings.
    ok(b.execute(owner, b.revision(), SetRagdoll{hero, RagdollComponent{}}));
    check(scene.inspect(hero)->components.ragdoll == RagdollComponent{}, "The ragdoll command changes it");
    std::ostringstream plain;
    ok(write_scene(plain, scene.snapshot()));
    check(plain.str().find("RAGDOLL 1 0 1000 40 20 0.5\n") != std::string::npos && plain.str().find("RAGBONE") == std::string::npos, plain.str().c_str());
    ok(b.execute(owner, b.revision(), SetRagdoll{hero, std::nullopt}));
    check(!scene.inspect(hero)->components.ragdoll, "An empty ragdoll command removes it");
    ok(b.undo(owner, b.revision()));
    check(scene.inspect(hero)->components.ragdoll == RagdollComponent{}, "Undo restores it");
    // Invalid values are refused by the command and by the reader.
    const auto refused = [&](auto change) {
        auto bad = ragdoll;
        change(bad);
        error(b.execute(owner, b.revision(), SetRagdoll{hero, bad}), ErrorCode::InvalidArgument);
    };
    refused([](RagdollComponent &r) { r.density = 0; });
    refused([](RagdollComponent &r) { r.swing_degrees = 181; });
    refused([](RagdollComponent &r) { r.twist_degrees = 179; });
    refused([](RagdollComponent &r) { r.joint_friction = -1; });
    refused([](RagdollComponent &r) { r.trigger = static_cast<RagdollTrigger>(7); });
    refused([](RagdollComponent &r) { r.bones.push_back(r.bones.front()); });
    refused([](RagdollComponent &r) { r.bones.front().bone.clear(); });
    refused([](RagdollComponent &r) { r.bones.front().radius = -0.1; });
    refused([](RagdollComponent &r) { r.bones.front().swing_degrees = -2; });
    refused([](RagdollComponent &r) { r.bones.front().body = static_cast<RagdollBody>(3); });
    refused([](RagdollComponent &r) { r.bones.resize(max_ragdoll_bones + 1, RagdollBone{"x"}); });
    const std::string head = " 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS ";
    for (const std::string bad : {"ENGINE_SCENE 6" + head + "1 RAGDOLL 1 0 1000 40 20 0.5",
                                  "ENGINE_SCENE 7" + head + "1 RAGBONE 1 \"a\" 0 0 0 -1 -1",
                                  "ENGINE_SCENE 7" + head + "2 RAGDOLL 1 0 1000 40 20 0.5 RAGDOLL 1 0 1000 40 20 0.5",
                                  "ENGINE_SCENE 7" + head + "1 RAGDOLL 1 3 1000 40 20 0.5",
                                  "ENGINE_SCENE 7" + head + "1 RAGDOLL 1 0 1000 40 20",
                                  "ENGINE_SCENE 7" + head + "2 RAGDOLL 1 0 1000 40 20 0.5 RAGBONE 1 \"a\" 3 0 0 -1 -1",
                                  "ENGINE_SCENE 7" + head + "3 RAGDOLL 1 0 1000 40 20 0.5 RAGBONE 1 \"a\" 0 0 0 -1 -1 RAGBONE 1 \"a\" 0 0 0 -1 -1",
                                  "ENGINE_SCENE 7" + head + "2 RAGDOLL 1 0 1000 40 20 0.5 RAGBONE 1 a 0 0 0 -1 -1"}) {
        std::istringstream rejected(bad);
        check(!read_scene(rejected), bad.c_str());
    }
}

// Version 8: one SCRIPT per entity, with the property values that differ from the script's defaults (Milestone 6).
void format_v8_scripts() {
    Scene scene;
    CommandBus b(scene);
    Components gate;
    gate.script = ScriptComponent{{0x00000000000000ef, "scripts/gate \"main\".lua"},
                                  {{"speed", 2.5},
                                   {"locked", true},
                                   {"message", std::string("Say \"open\" \\ now")},
                                   {"offset", Vec3{0, 1.5, -2}},
                                   {"tint", ScriptColor{1, 0.5, 0, 0.25}},
                                   {"trigger", EntityLink{1}},
                                   {"sound", AssetRef{0x12, "sounds/creak.wav"}}}};
    auto made = b.execute(owner, 0, CreateEntity{"Gate", {}, 0, 0, gate});
    ok(made);
    const auto id = made.value().created.front();
    check(scene.inspect(id)->components == gate, "The script and its values are stored");
    std::ostringstream out;
    ok(write_scene(out, scene.snapshot()));
    const std::string text = out.str();
    check(text.rfind("ENGINE_SCENE 8 ", 0) == 0, text.c_str());
    check(text.find(R"(SCRIPT 1 00000000000000ef "scripts/gate \"main\".lua" 7 speed n 2.5 locked b 1 message t "Say \"open\" \\ now" )"
                    R"(offset v 0 1.5 -2 tint c 1 0.5 0 0.25 trigger e 1 sound a 0000000000000012 "sounds/creak.wav")" "\n") != std::string::npos,
          text.c_str());
    std::istringstream in(text);
    auto parsed = read_scene(in);
    ok(parsed);
    check(parsed.value() == scene.snapshot(), "Scripts round trip");
    std::ostringstream again;
    ok(write_scene(again, parsed.value()));
    check(again.str() == text, "Format 8 writes the same text twice");
    // Changed and removed through its command, with undo.
    auto changed = gate.script;
    changed->properties.resize(1);
    ok(b.execute(owner, b.revision(), SetScript{id, changed}));
    check(scene.inspect(id)->components.script == changed, "The script command changes it");
    ok(b.execute(owner, b.revision(), SetScript{id, std::nullopt}));
    check(!scene.inspect(id)->components.script, "An empty script command removes it");
    ok(b.undo(owner, b.revision()));
    check(scene.inspect(id)->components.script == changed, "Undo restores it");
    // Duplicating a subtree points its own links at the copies and leaves the others alone.
    const auto door = b.execute(owner, b.revision(), CreateEntity{"Door", {}, 0, 0, {}});
    ok(door);
    const auto door_id = door.value().created.front();
    Components lever;
    lever.script = ScriptComponent{{0x00000000000000ef, "scripts/gate \"main\".lua"}, {{"opens", EntityLink{door_id}}, {"gate", EntityLink{id}}}};
    const auto made_lever = b.execute(owner, b.revision(), CreateEntity{"Lever", {}, door_id, 0, lever});
    ok(made_lever);
    const auto copied = b.execute(owner, b.revision(), DuplicateEntity{door_id, ""});
    ok(copied);
    check(copied.value().created.size() == 2, "The door and its lever are copied");
    const auto lever_copy = scene.inspect(copied.value().created[1]);
    check(lever_copy && lever_copy->components.script, "The lever's copy has the script");
    check(std::get<EntityLink>(lever_copy->components.script->find("opens")->value).id == copied.value().created[0],
          "A link inside the copied subtree names the copy");
    check(std::get<EntityLink>(lever_copy->components.script->find("gate")->value).id == id, "A link outside it is kept");
    check(std::get<EntityLink>(scene.inspect(made_lever.value().created.front())->components.script->find("opens")->value).id == door_id,
          "The original is untouched");
    // Invalid values are refused by the command and by the reader.
    const auto refused = [&](auto change) {
        auto bad = *gate.script;
        change(bad);
        Components c;
        c.script = bad;
        check(!b.execute(owner, b.revision(), CreateEntity{"Bad", {}, 0, 0, c}), "An invalid script component was accepted");
    };
    refused([](ScriptComponent &s) { s.properties.front().name = "2fast"; });
    refused([](ScriptComponent &s) { s.properties.front().name = "two words"; });
    refused([](ScriptComponent &s) { s.properties.push_back(s.properties.front()); });
    refused([](ScriptComponent &s) { s.properties.front().value = std::numeric_limits<double>::infinity(); });
    refused([](ScriptComponent &s) { s.properties.front().value = ScriptColor{1.5, 0, 0, 1}; });
    refused([](ScriptComponent &s) { s.properties.front().value = std::string("two\nlines"); });
    refused([](ScriptComponent &s) { s.properties.front().value = std::string(max_script_text_bytes + 1, 'x'); });
    refused([](ScriptComponent &s) { s.properties.front().value = Vec3{0, std::nan(""), 0}; });
    refused([](ScriptComponent &s) { s.properties.front().value = AssetRef{0, "orphan.lua"}; });
    refused([](ScriptComponent &s) { s.script = AssetRef{0, "orphan.lua"}; });
    refused([](ScriptComponent &s) {
        s.properties.clear();
        for (std::size_t i = 0; i <= max_script_properties; ++i) s.properties.push_back({"p" + std::to_string(i), 1.0});
    });
    const std::string head = " 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS ";
    for (const std::string bad : {"ENGINE_SCENE 7" + head + "1 SCRIPT 1 - 0",
                                  "ENGINE_SCENE 8" + head + "2 SCRIPT 1 - 0 SCRIPT 1 - 0",
                                  "ENGINE_SCENE 8" + head + "1 SCRIPT 1 - 1 speed x 1",
                                  "ENGINE_SCENE 8" + head + "1 SCRIPT 1 - 1 locked b 2",
                                  "ENGINE_SCENE 8" + head + "1 SCRIPT 1 - 2 speed n 1",
                                  "ENGINE_SCENE 8" + head + "1 SCRIPT 1 - 1 tint c 1 1 1",
                                  "ENGINE_SCENE 8" + head + "1 SCRIPT 1 - 1 note t unquoted",
                                  "ENGINE_SCENE 8" + head + "1 SCRIPT 1 - 65"}) {
        std::istringstream rejected(bad);
        check(!read_scene(rejected), bad.c_str());
    }
    std::istringstream empty("ENGINE_SCENE 8" + head + "1 SCRIPT 1 - 0");
    auto plain = read_scene(empty);
    ok(plain);
    check(plain.value().entities[0].components.script == ScriptComponent{}, "A script component without a script is allowed");
}

// An animator's graph (Milestone 11): an ANIMGRAPH record, still version 8, written only when there is a graph.
void format_v8_animgraph() {
    Scene scene;
    CommandBus b(scene);
    Components hero;
    hero.animator = AnimatorComponent{{}, "Idle_Loop", 1, true, 0, true};
    auto made = b.execute(owner, 0, CreateEntity{"Hero", {}, 0, 0, hero});
    ok(made);
    const auto id = made.value().created.front();
    // Without a graph the text is exactly what Milestone 10 wrote: no ANIMGRAPH line, the same ANIMATOR line.
    std::ostringstream plain;
    ok(write_scene(plain, scene.snapshot()));
    const std::string before = "ENGINE_SCENE 8 2 1\nENTITY 1 0 \"Hero\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 1\nANIMATOR 1 - \"Idle_Loop\" 1 1 0 1\n";
    check(plain.str() == before, plain.str().c_str());
    // With one: the ANIMATOR line unchanged, the graph on its own line after it.
    auto graphed = *hero.animator;
    graphed.graph = AssetRef{0x00000000000000ab, "anim/hero \"main\".animgraph"};
    ok(b.execute(owner, b.revision(), SetAnimator{id, graphed}));
    check(scene.inspect(id)->components.animator == graphed, "The animator command sets the graph");
    std::ostringstream out;
    ok(write_scene(out, scene.snapshot()));
    const std::string text = out.str();
    check(text == "ENGINE_SCENE 8 2 1\nENTITY 1 0 \"Hero\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 2\nANIMATOR 1 - \"Idle_Loop\" 1 1 0 1\n"
                  "ANIMGRAPH 1 00000000000000ab \"anim/hero \\\"main\\\".animgraph\"\n",
          text.c_str());
    std::istringstream in(text);
    auto parsed = read_scene(in);
    ok(parsed);
    check(parsed.value() == scene.snapshot(), "The graph round trips");
    std::ostringstream again;
    ok(write_scene(again, parsed.value()));
    check(again.str() == text, "The same text twice");
    // Undo takes the graph away again, and the text is as before.
    ok(b.undo(owner, b.revision()));
    check(scene.inspect(id)->components.animator->graph.empty(), "Undo removes the graph");
    std::ostringstream undone;
    ok(write_scene(undone, scene.snapshot()));
    check(undone.str() == before, undone.str().c_str());
    // Half a reference is refused by the command.
    auto half = graphed;
    half.graph = AssetRef{0, "anim/hero.animgraph"};
    error(b.execute(owner, b.revision(), SetAnimator{id, half}), ErrorCode::InvalidArgument);
    // The record may come before its ANIMATOR.
    const std::string head = " 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS ";
    const std::string graph = "ANIMGRAPH 1 00000000000000ab \"anim/a.animgraph\"";
    std::istringstream first("ENGINE_SCENE 8" + head + "2 " + graph + " ANIMATOR 1 - \"\" 1 1 0 1");
    auto early = read_scene(first);
    ok(early);
    check(early.value().entities[0].components.animator->graph == AssetRef{0xab, "anim/a.animgraph"}, "A graph read before its animator is kept");
    // Refused: without an ANIMATOR, before version 8, twice, without a graph, malformed.
    for (const std::string bad : {"ENGINE_SCENE 8" + head + "1 " + graph,
                                  "ENGINE_SCENE 8" + head + "2 " + graph + " MESH 1 cube 1 1 1 0.5 0 - - - 1 1",
                                  "ENGINE_SCENE 7" + head + "2 ANIMATOR 1 - \"\" 1 1 0 1 " + graph,
                                  "ENGINE_SCENE 8" + head + "3 ANIMATOR 1 - \"\" 1 1 0 1 " + graph + " " + graph,
                                  "ENGINE_SCENE 8" + head + "2 ANIMATOR 1 - \"\" 1 1 0 1 ANIMGRAPH 1 -",
                                  "ENGINE_SCENE 8" + head + "2 ANIMATOR 1 - \"\" 1 1 0 1 ANIMGRAPH 1 ab \"anim/a.animgraph\"",
                                  "ENGINE_SCENE 8" + head + "2 ANIMATOR 1 - \"\" 1 1 0 1 ANIMGRAPH 1 00000000000000ab anim/a.animgraph",
                                  "ENGINE_SCENE 8" + head + "2 ANIMATOR 1 - \"\" 1 1 0 1 ANIMGRAPH 2 00000000000000ab \"anim/a.animgraph\""}) {
        std::istringstream rejected(bad);
        check(!read_scene(rejected), bad.c_str());
    }
    std::istringstream lonely("ENGINE_SCENE 8" + head + "1 " + graph);
    const auto refused = read_scene(lonely);
    check(!refused && refused.error().message.find("no ANIMATOR") != std::string::npos, "A graph without an animator says so");
}

// An interactive object (Milestone 14): an INTERACT record, still version 8, written only when there is one.
void format_v8_interact() {
    Scene scene;
    CommandBus b(scene);
    const auto box = create(b, "Box");
    std::ostringstream plain;
    ok(write_scene(plain, scene.snapshot()));
    const InteractComponent chair{{0xab, "Objects/my \"best\" chair.object"}, "chair_left", {{"spot", "out"}, {"worn", "yes"}}, {{"lock", "desk", "lock"}}};
    ok(b.execute(owner, b.revision(), SetInteract{box, chair}));
    check(scene.inspect(box)->components.interact == chair && scene.find_by_key("chair_left") == box, "The command sets it");
    std::ostringstream out;
    ok(write_scene(out, scene.snapshot()));
    const std::string text = out.str();
    check(text == "ENGINE_SCENE 8 2 1\nENTITY 1 0 \"Box\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 1\n"
                  "INTERACT 1 00000000000000ab \"Objects/my \\\"best\\\" chair.object\" \"chair_left\" 2 spot out worn yes 1 lock \"desk\" lock\n",
          text.c_str());
    std::istringstream in(text);
    const auto parsed = read_scene(in);
    ok(parsed);
    check(parsed.value() == scene.snapshot(), "It round trips");
    std::ostringstream again;
    ok(write_scene(again, parsed.value()));
    check(again.str() == text, "The same text twice");
    // The least there is: no file yet, no key, nothing of its own.
    ok(b.execute(owner, b.revision(), SetInteract{box, InteractComponent{}}));
    std::ostringstream bare;
    ok(write_scene(bare, scene.snapshot()));
    check(bare.str().ends_with("INTERACT 1 - \"\" 0 0\n"), bare.str().c_str());
    std::istringstream bare_in(bare.str());
    const auto bare_read = read_scene(bare_in);
    ok(bare_read);
    check(bare_read.value() == scene.snapshot(), "An empty one round trips");
    // Taken away, and undone to the start: the text is as before to the byte.
    ok(b.execute(owner, b.revision(), SetInteract{box, std::nullopt}));
    std::ostringstream without;
    ok(write_scene(without, scene.snapshot()));
    check(without.str() == plain.str(), "A scene without one is written as before");
    ok(b.undo(owner, b.revision()));
    ok(b.undo(owner, b.revision()));
    check(scene.inspect(box)->components.interact == chair && scene.find_by_key("chair_left") == box, "Undo gives it back, and its key");
    ok(b.undo(owner, b.revision()));
    check(!scene.inspect(box)->components.interact && !scene.find_by_key("chair_left"), "Undone, its key is free");
}
// Keys (Milestone 14): one entity each, a copy gets the next free one, and what follows a copied object follows its copy.
void keys_of_interactive_objects() {
    std::set<std::string> taken;
    const auto next = [&](const char *key) { return next_free_key(key, [&](const std::string &k) { return taken.contains(k); }); };
    check(next("chair") == "chair_2" && next("chair_7") == "chair_8" && next("room_1_chair") == "room_1_chair_2", "The next key");
    check(next("chair_") == "chair__2" && next("chair_07") == "chair_07_2" && next("chair_123456789") == "chair_123456789_2", "What is no count is part of the name");
    taken = {"chair_2", "chair_3", "chair_8"};
    check(next("chair") == "chair_4" && next("chair_7") == "chair_9", "Those taken are passed over");
    const std::string longest(64, 'k');
    check(next(longest.c_str()) == std::string(62, 'k') + "_2" && valid_interact_name(next(longest.c_str())), "A long one is cut");

    Scene s;
    CommandBus b(s);
    const auto keyed = [](std::string key, std::vector<ObjectLink> links = {}) {
        Components c;
        c.interact = InteractComponent{{5, "a.object"}, std::move(key), {}, std::move(links)};
        return c;
    };
    const auto made = b.execute(owner, 0, CreateEntity{"Desk", {}, 0, 0, keyed("desk")});
    ok(made);
    const auto desk = made.value().created.front();
    const auto inside = b.execute(owner, b.revision(), CreateEntity{"Drawer", {}, desk, 0, keyed("drawer", {{"lock", "desk", "lock"}, {"light", "lamp", "light"}})});
    ok(inside);
    const auto drawer = inside.value().created.front();
    ok(b.execute(owner, b.revision(), CreateEntity{"Lamp", {}, 0, 0, keyed("lamp")}));
    const auto copy = b.execute(owner, b.revision(), DuplicateEntity{desk, ""});
    ok(copy);
    const auto of = [&](EntityId id) { return *s.inspect(id)->components.interact; };
    const auto desk2 = copy.value().created[0], drawer2 = copy.value().created[1];
    check(of(desk2).key == "desk_2" && of(drawer2).key == "drawer_2", "A copy gets the next key");
    check(of(drawer2).links == std::vector<ObjectLink>{{"lock", "desk_2", "lock"}, {"light", "lamp", "light"}}, "A link inside the copied subtree follows the copy, one outside is kept");
    check(of(desk).key == "desk" && of(drawer).links[0].key == "desk" && s.find_by_key("desk") == desk && s.find_by_key("desk_2") == desk2, "The originals are untouched");
    ok(b.undo(owner, b.revision()));
    check(!s.find_by_key("desk_2") && s.find_by_key("desk") == desk, "Undo frees the copies' keys");
    ok(b.redo(owner, b.revision()));
    check(s.find_by_key("drawer_2") == drawer2, "Redo gives the same ones");
    // Twice in one batch: each copy sees the ones before it.
    const Command twice[] = {DuplicateEntity{desk, ""}, DuplicateEntity{desk, ""}};
    ok(b.execute(owner, b.revision(), std::span<const Command>(twice)));
    check(s.find_by_key("desk_3") && s.find_by_key("desk_4") && s.find_by_key("drawer_4"), "Copies made in one batch");
    // Without keys, as a script's spawn makes them: nothing in the scene follows or finds them.
    const auto bare = b.execute(owner, b.revision(), DuplicateEntity{desk, "", false});
    ok(bare);
    check(of(bare.value().created[0]).key.empty() && of(bare.value().created[1]).key.empty(), "Copies without keys");
    check(of(bare.value().created[1]).links == std::vector<ObjectLink>{{"light", "lamp", "light"}}, "A link to one without a key is dropped");
    // A key is one entity's: refused, naming both; two change keys in one batch.
    const auto refused = [&](std::vector<Command> batch, ErrorCode code, const std::string &words) {
        const auto before = s.snapshot();
        const auto r = b.execute(owner, b.revision(), std::span<const Command>(batch));
        check(!r && r.error().code == code && r.error().message.find(words) != std::string::npos, (words + ", and: " + (r ? "accepted" : r.error().message)).c_str());
        check(s.snapshot() == before, "Refused whole");
    };
    refused({SetInteract{drawer, keyed("desk").interact}}, ErrorCode::InvalidArgument, "Key 'desk' is that of entity 1 and of entity 2: a key is unique in its scene");
    refused({CreateEntity{"Other", {}, 0, 0, keyed("lamp")}}, ErrorCode::InvalidArgument, "Key 'lamp' is that of entity 3 and of entity");
    const Command swap[] = {SetInteract{desk2, keyed("drawer_2").interact}, SetInteract{drawer2, keyed("desk_2").interact}};
    ok(b.execute(owner, b.revision(), std::span<const Command>(swap)));
    check(s.find_by_key("drawer_2") == desk2 && s.find_by_key("desk_2") == drawer2, "Two change keys at once");
    // Rings of states: of one, of two; two states of one pair of objects that follow opposite ways are none.
    const auto follows = [&](std::string key, std::vector<ObjectLink> links) { return keyed(std::move(key), std::move(links)).interact; };
    refused({SetInteract{desk, follows("desk", {{"lock", "desk", "lock"}})}}, ErrorCode::Cycle, "States follow each other in a ring: 'lock' of 'desk' follows 'lock' of 'desk'");
    refused({SetInteract{desk, follows("desk", {{"lock", "drawer", "lock"}})}}, ErrorCode::Cycle, "States follow each other in a ring");
    ok(b.execute(owner, b.revision(), SetInteract{desk, follows("desk", {{"dirt", "drawer", "dirt"}})}));
    // A link may name a key nobody has yet, so that the parts of a scene can be made in any order.
    ok(b.execute(owner, b.revision(), SetInteract{desk, follows("desk", {{"dirt", "nobody", "dirt"}})}));
    // Names and counts.
    refused({SetInteract{desk, follows("7up", {})}}, ErrorCode::InvalidArgument, "Key '7up': a key is 1 to 64 letters, digits or '_', not starting with a digit, or empty");
    auto twice_said = *keyed("desk").interact;
    twice_said.states = {{"lock", "on"}, {"lock", "off"}};
    refused({SetInteract{desk, twice_said}}, ErrorCode::InvalidArgument, "State 'lock' appears twice");
    refused({SetInteract{desk, follows("desk", {{"lock", "lamp", "a"}, {"lock", "lamp", "b"}})}}, ErrorCode::InvalidArgument, "State 'lock' follows two others");
    auto many = *keyed("desk").interact;
    for (int i = 0; i < 17; ++i)
        many.states.push_back({"s" + std::to_string(i), "on"});
    refused({SetInteract{desk, many}}, ErrorCode::InvalidArgument, "at most 16 states");
}
// What a house of objects costs in a large scene: 20,000 entities, 2,000 of them keyed and each linked to the one before it.
// Printed, not asserted (docs/evidence/m14-objects/README.md has the figures); what is asserted is that all is found.
void many_keys_in_a_large_scene() {
    Scene s;
    CommandBus b(s);
    CreateEntities all;
    for (int i = 0; i < 20000; ++i) {
        CreateEntity e{"E" + std::to_string(i), {}, 0, 0, {}};
        if (i % 10 == 0) {
            const int k = i / 10;
            e.components.interact = InteractComponent{{5, "a.object"}, "k" + std::to_string(k), {}, {}};
            if (k)
                e.components.interact->links = {{"on", "k" + std::to_string(k - 1), "on"}};
        }
        all.entities.push_back(std::move(e));
    }
    ok(b.execute(owner, 0, all));
    const auto time = [](const char *what, int times, auto &&run) {
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < times; ++i)
            run(i);
        std::cout << "  " << what << ": " << std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / times << " us\n";
    };
    std::size_t found = 0;
    std::vector<std::string> keys;
    for (int k = 0; k < 2000; ++k)
        keys.push_back("k" + std::to_string(k));
    time("find_by_key", 200000, [&](int i) { found += s.find_by_key(keys[std::size_t(i) % keys.size()]) == EntityId(i % 2000) * 10 + 1; });
    check(found == 200000, "Every key finds its entity");
    time("moving one keyed entity", 500, [&](int i) {
        Transform t;
        t.position.x = i + 1;
        ok(b.execute(owner, b.revision(), SetTransform{EntityId(i) * 10 + 1, t}));
    });
    time("changing one interactive object", 500, [&](int i) {
        auto interact = *s.inspect(EntityId(i) * 10 + 1)->components.interact;
        interact.states = {{"on", "yes"}};
        ok(b.execute(owner, b.revision(), SetInteract{EntityId(i) * 10 + 1, interact}));
    });
    time("changing one that has none", 500, [&](int i) { ok(b.execute(owner, b.revision(), RenameEntity{EntityId(i) * 10 + 2, "Other"})); });
    // The longest way round there is: the first now follows the last.
    error(b.execute(owner, b.revision(), SetInteract{1, InteractComponent{{5, "a.object"}, "k0", {}, {{"on", "k1999", "on"}}}}), ErrorCode::Cycle);
}

// ---- Milestone 12, slice 1d: the reader and writer without a stream's cost for each number ----
// A scene of one entity whose behaviors hold these numbers: any finite one may be there.
SceneSnapshot scene_of_numbers(const std::vector<double> &numbers) {
    SceneSnapshot s;
    s.next_id = 1;
    for (std::size_t i = 0; i < numbers.size(); ++i) {
        const std::size_t slot = i % (max_behaviors_per_entity * max_behavior_values);
        if (slot == 0)
            s.entities.push_back({s.next_id++, "Numbers", 0, {}, {}});
        auto &behaviors = s.entities.back().components.behaviors;
        if (slot % max_behavior_values == 0)
            behaviors.push_back({"b" + std::to_string(behaviors.size()), {}});
        behaviors.back().values.emplace_back("k" + std::to_string(slot % max_behavior_values), numbers[i]);
    }
    return s;
}
bool same_bits(double a, double b) { return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b); }
// The bytes are an ostream's in the classic locale with 17 digits, which is how they were written before: for the edges
// of a double's range, whole numbers around what an integer and 17 digits hold, short decimals and any bits at all. Each
// reads back to the bit, but for the smallest where the platform's from_chars refuses them, as it did before.
void numbers_are_written_as_an_ostream_writes_them() {
    using Limits = std::numeric_limits<double>;
    std::vector<double> numbers{0.0, 0.1, 0.65, 1.0 / 3, 2.0 / 3, 1e-4, 1e-5, 9.9999999999999991e-5, 123456.789, 0.5, 1.5e300,
                                Limits::max(), Limits::min(), Limits::denorm_min(), Limits::min() - Limits::denorm_min(), Limits::epsilon(),
                                4503599627370496.5, 9223372036854775807.0, 18446744073709551615.0, double(std::numeric_limits<float>::max())};
    for (int e = Limits::min_exponent10 - 15; e <= Limits::max_exponent10; ++e)
        numbers.push_back(std::strtod(("1e" + std::to_string(e)).c_str(), nullptr));
    for (int e = Limits::min_exponent - Limits::digits; e < Limits::max_exponent; ++e) {
        const double power = std::ldexp(1.0, e);
        for (const double near_it : {std::nextafter(power, 0.0), power, std::nextafter(power, Limits::infinity())})
            numbers.push_back(near_it);
    }
    std::mt19937_64 random(12);
    for (int i = 0; i < 40000; ++i) {
        const double any = std::bit_cast<double>(random());
        if (std::isfinite(any))
            numbers.push_back(any);
        numbers.push_back(double(random() % 2000000) / 1000.0);
        numbers.push_back(double(random() >> (random() % 64)));
    }
    for (std::size_t i = 0, count = numbers.size(); i < count; ++i)
        numbers.push_back(-numbers[i]);
    std::erase_if(numbers, [](double v) { return !std::isfinite(v); });
    const auto scene = scene_of_numbers(numbers);
    std::ostringstream out, expected;
    ok(write_scene(out, scene));
    expected.imbue(std::locale::classic());
    expected << std::setprecision(Limits::max_digits10);
    expected << "ENGINE_SCENE 8 " << scene.next_id << ' ' << scene.entities.size() << '\n';
    std::size_t records = 0;
    for (const auto &e : scene.entities) {
        expected << "ENTITY " << e.id << " 0 \"Numbers\" 0 0 0 0 0 0 1 1 1 1\n";
        records += e.components.behaviors.size();
    }
    expected << "COMPONENTS " << records << '\n';
    for (const auto &e : scene.entities)
        for (const auto &b : e.components.behaviors) {
            expected << "BEHAVIOR " << e.id << ' ' << b.type << ' ' << b.values.size();
            for (const auto &[key, value] : b.values)
                expected << ' ' << key << ' ' << value;
            expected << '\n';
        }
    check(out.view() == expected.view(), "A number is written otherwise than an ostream writes it");
    // Whether this library's from_chars takes a subnormal at all: MSVC's does. A phone's was not looked at.
    double smallest = 0;
    const std::string_view text = "4.9406564584124654e-324";
    const bool subnormals = std::from_chars(text.data(), text.data() + text.size(), smallest).ec == std::errc{};
#if defined(_MSC_VER)
    check(subnormals, "from_chars refuses a subnormal");
#endif
    if (!subnormals)
        std::erase_if(numbers, [](double v) { return v != 0 && std::abs(v) < Limits::min(); });
    std::stringstream again;
    ok(write_scene(again, scene_of_numbers(numbers)));
    const auto back = read_scene(again);
    ok(back);
    std::size_t at = 0;
    for (const auto &e : back.value().entities)
        for (const auto &b : e.components.behaviors)
            for (const auto &entry : b.values)
                check(same_bits(entry.second, numbers.at(at++)), "A number is read back otherwise than it was");
    check(at == numbers.size(), "Every number is read back");
}
// What a number may look like and what it is worth are std::from_chars's to say, also where the reader takes a shorter way.
void numbers_are_read_as_from_chars_reads_them() {
    std::vector<std::string> texts{"0", "-0", "00", "007.50", "1.", "-1.", ".5", "-.5", ".", "-", "-.", "+1", "--1", "1-", "1,5", "1.2.3", "1..2", "0x10", "1e5",
                                   "1E-5", "1e", "1e+", "e5", "inf", "-inf", "nan", "infinity", "1f", "0.1", "0.65000000000000002", "9007199254740991",
                                   "9007199254740992", "9007199254740993", "9007199254740.993", "0.9007199254740993", "999999999999999999", "9999999999999999999",
                                   "99999999999999999999999", "0.000000000000000001", "0.0000000000000000001", "0.00000000000000000000000000001", "1e400", "-1e400",
                                   "1e-400", "2.2250738585072011e-308", "4.9406564584124654e-324", "1.7976931348623157e308", "1.7976931348623159e308",
                                   std::string(64, '1'), std::string(65, '1'), "0." + std::string(62, '3'), "\xd9\xa1", "1\xc2\xa0"};
    std::mt19937_64 random(34);
    const auto below = [&](std::uint64_t n) { return random() % n; };
    for (int i = 0; i < 60000; ++i) {
        std::string text = below(3) ? "" : "-";
        for (std::uint64_t n = below(12); n; --n) text += char('0' + below(10));
        if (below(4)) text += '.';
        for (std::uint64_t n = below(12); n; --n) text += char('0' + below(10));
        if (!below(20)) text.insert(below(text.size() + 1), 1, "+-.e,x"[below(6)]);
        if (!text.empty()) texts.push_back(std::move(text));
    }
    std::size_t taken = 0;
    for (const auto &text : texts) {
        std::istringstream in("ENGINE_SCENE 8 2 1 ENTITY 1 0 \"E\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 1 BEHAVIOR 1 b 1 k " + text);
        const auto read = read_scene(in);
        double value = 0;
        const auto [end, failure] = std::from_chars(text.data(), text.data() + text.size(), value);
        const bool number = text.size() <= 64 && failure == std::errc{} && end == text.data() + text.size();
        check(static_cast<bool>(read) == (number && std::isfinite(value)), ("Taken or refused otherwise than from_chars does: " + text).c_str());
        if (!number) check(read.error().message == "Malformed BEHAVIOR record", read.error().message.c_str());
        if (!read) continue;
        ++taken;
        check(same_bits(read.value().entities[0].components.behaviors[0].values[0].second, value), ("Read otherwise than from_chars reads it: " + text).c_str());
    }
    check(taken > 50000, "Most of the texts are numbers");
}
// Gives its text a few bytes at a time, and then ends or breaks.
struct Trickle : std::streambuf {
    std::string text;
    std::size_t step, at = 0;
    bool breaks;
    Trickle(std::string what, std::size_t bytes, bool broken = false) : text(std::move(what)), step(bytes), breaks(broken) {}
    int_type underflow() override {
        if (at == text.size()) {
            if (breaks) throw std::runtime_error("the disk is gone");
            return traits_type::eof();
        }
        const auto count = std::min(step, text.size() - at);
        setg(text.data() + at, text.data() + at, text.data() + at + count);
        at += count;
        return traits_type::to_int_type(*gptr());
    }
};
// The reader looks at 64 KiB at a time: whatever lies across the seam, or however little the stream gives at once, reads
// the same. A stream that breaks is refused even when all of the scene came through; the global locale changes nothing.
void reading_in_pieces() {
    SceneSnapshot scene;
    scene.next_id = 1202;
    for (EntityId id = 1; id <= 1201; ++id) {
        EntityRecord e{id, "Piece \"" + std::to_string(id) + "\" \\ \xc3\xa9", id > 1 ? id / 2 : 0, {}, {}};
        e.transform.position = {double(id) / 7, -double(id), 1e-300 * double(id)};
        e.components.mesh = MeshComponent{};
        e.components.mesh->material = AssetRef{0xfedcba9876543210ull + id, "materials/\"a\" b.material"};
        e.components.script = ScriptComponent{};
        e.components.script->properties = {{"text", std::string("one \"two\" \\three")}, {"at", Vec3{0.1, 2, -0.0}}};
        scene.entities.push_back(std::move(e));
    }
    std::ostringstream out;
    ok(write_scene(out, scene));
    const std::string text = out.str();
    check(text.size() > 3 * (1 << 16), "The scene is longer than a few windows");
    const auto read_with = [&](std::size_t padding, std::size_t step) {
        Trickle source(std::string(padding, '\n') + text, step);
        std::istream in(&source);
        const auto read = read_scene(in);
        ok(read);
        check(read.value() == scene, "A scene read in pieces is the same scene");
    };
    for (std::size_t padding = 0; padding < 400; ++padding) read_with(padding, text.size() + padding); // Every place of a record at a seam.
    for (const std::size_t step : {std::size_t(1), std::size_t(7), std::size_t(1000), std::size_t(65535), std::size_t(65536), std::size_t(65537)}) read_with(3, step);
    // Cut short anywhere it is refused, never a crash or half a scene.
    for (std::size_t length = 0; length + 20 < text.size(); length += 997) {
        std::istringstream in(text.substr(0, length));
        error(read_scene(in), ErrorCode::ParseError);
    }
    for (const std::size_t step : {std::size_t(100), text.size()}) {
        Trickle source(text, step, true);
        std::istream in(&source);
        error(read_scene(in), ErrorCode::ParseError);
    }
    // Breaking just behind a window that holds the whole scene: only the break is left to refuse it for.
    std::string window = "ENGINE_SCENE 8 1 0 COMPONENTS 0";
    window.resize(1 << 16, ' ');
    for (const bool breaks : {false, true}) {
        Trickle source(window, window.size(), breaks);
        std::istream in(&source);
        check(static_cast<bool>(read_scene(in)) != breaks, "A scene is read when its stream ends and refused when it breaks");
    }
    std::istringstream throwing("ENGINE_SCENE 8 2 1");
    throwing.exceptions(std::ios::failbit | std::ios::eofbit);
    const auto thrown = read_scene(throwing);
    check(!thrown && thrown.error().message == "Scene input stream threw an I/O failure", "A stream that throws is refused in the reader's words");
    struct Comma : std::numpunct<char> {
        char do_decimal_point() const override { return ','; }
        char do_thousands_sep() const override { return '.'; }
        std::string do_grouping() const override { return "\3"; }
    };
    const std::locale comma(std::locale::classic(), new Comma), before = std::locale::global(comma);
    std::stringstream elsewhere; // Made with the global locale.
    const auto written = write_scene(elsewhere, scene);
    const bool same = elsewhere.view() == text;
    const auto read = read_scene(elsewhere);
    std::locale::global(before);
    ok(written);
    ok(read);
    check(same && read.value() == scene, "The locale changes neither the file nor what is read");
}
// The reader's refusals, by their words. The rest are elsewhere: too many of a kind for one entity, or of a behavior's
// values, in count_limits_are_named; the file's size in scene_file_size_limit; a stream that throws in reading_in_pieces.
void refusals_keep_their_words() {
    const std::string entity = "ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 ", head = "ENGINE_SCENE 8 2 1 " + entity + "COMPONENTS ";
    const std::string old = "ENGINE_SCENE 3 2 1 " + entity + "COMPONENTS ";
    const std::pair<std::string, std::string> cases[] = {
        {"", "Invalid scene header or unsupported schema version"},
        {"ENGINE_SCENES 8 1 0", "Invalid scene header or unsupported schema version"},
        {"ENGINE_SCENE 9 1 0 COMPONENTS 0", "Invalid scene header or unsupported schema version"},
        {"ENGINE_SCENE 8 1 100001", "Scene entity limit exceeded"},
        {"ENGINE_SCENE 8 2 1 ENTITY 1 0 \"A\" 0 0", "Malformed entity record or input limit exceeded"},
        {"ENGINE_SCENE 8 2 1 ENTITY 1 0 \"" + std::string(257, 'x') + "\" 0 0 0 0 0 0 1 1 1 1", "Malformed entity record or input limit exceeded"},
        {"ENGINE_SCENE 8 2 1 " + entity, "Missing or malformed COMPONENTS section"},
        {head + "99999", "Too many component records"},
        {head + "1", "Malformed component record"},
        {head + "1 A_KIND_WITH_A_LONG_NAME 1", "Malformed component record"},
        {head + "1 WHEELS 1", "Unsupported component kind 'WHEELS'"},
        {"ENGINE_SCENE 7 2 1 " + entity + "COMPONENTS 1 INSTANCES 1 none 1 0", "Unsupported component kind 'INSTANCES'"},
        {head + "1 INSTANCES 2 none 1 0", "INSTANCES record names a missing entity"},
        {head + "1 INSTANCES 1", "Malformed INSTANCES record"},
        {head + "1 INSTANCES 1 sphere 1 0", "Malformed INSTANCES record"},
        {head + "1 INSTANCES 1 box 2 0", "Malformed INSTANCES record"},
        {head + "1 INSTANCES 1 box 1 -1", "Malformed INSTANCES record"},
        {head + "1 INSTANCES 1 box 1 65537", "INSTANCES record with 65537 instances: at most 65536"},
        {head + "1 INSTANCES 1 box 1 18446744073709551615", "INSTANCES record with 18446744073709551615 instances: at most 65536"},
        {head + "1 INSTANCES 1 box 1 65536", "Malformed I line 1 of 65536 in the INSTANCES record of entity 1"},
        {head + "1 INSTANCES 1 none 1 2 I 0 0 0 0 0 0 1 1 1 1 I 0 0 0 0 0 0 1 1 1", "Malformed I line 2 of 2 in the INSTANCES record of entity 1"},
        {head + "2 INSTANCES 1 none 1 1 MESH 1 cube 1 1 1 0.5 0 - - - 1 1", "Malformed I line 1 of 1 in the INSTANCES record of entity 1"},
        {head + "2 INSTANCES 1 none 1 0 I 0 0 0 0 0 0 1 1 1 1", "I line outside an INSTANCES record, or more of them than it counts"},
        {head + "2 INSTANCES 1 none 1 0 INSTANCES 1 none 1 1", "Duplicate INSTANCES record for one entity"},
        {head + "1 INSTANCES 1 none 1 0", "An instance set needs a mesh on its entity: the one it places"},
        {head + "2 MESH 1 cube 1 1 1 0.5 0 - - - 1 1 INSTANCES 1 none 1 2 I 0 0 0 0 0 0 1 1 1 1 I 0 0 0 0 0 0 1.1 1 1 1",
         "Instance 1: Quaternion must have unit length"},
        {head + "2 MESH 1 cube 1 1 1 0.5 0 - - - 1 1 INSTANCES 1 none 1 1 I 0 0 0 0 0 0 1 1 0 1", "Instance 0: Scale must be invertible"},
        {head + "2 MESH 1 cube 1 1 1 0.5 0 - - - 1 1 INSTANCES 1 mesh 1 1 I 0 0 0 0 0 0 1 1 -1 1",
         "Instance 0: a set that collides as its mesh needs scales above 0"},
        {old + "1 BODY 1", "Unsupported component kind 'BODY'"},
        {head + "1 MESH 2", "MESH record names a missing entity"},
        {head + "1 LIGHT x", "LIGHT record names a missing entity"},
        {head + "1 MESH 1 cone", "Malformed MESH record"},
        {head + "1 CAMERA 1 60 0.1 100 2", "Malformed CAMERA record"},
        {head + "1 LIGHT 1 sun 1 1 1 1 1 1 1 0", "Malformed LIGHT record"},
        {head + "1 BODY 1 static 0 0 0 0 0 0 0 0 1 1 0", "Malformed BODY record"},
        {head + "1 COLLIDER 1 box 0 0 0 0 0 0 1 1 1 1 1 1 1 1 1 0 0 -1 1", "Malformed COLLIDER record"},
        {head + "1 MATSLOT 1 0 12 \"a\"", "Malformed MATSLOT record"},
        {head + "1 ENVIRONMENT 1 sky", "Malformed ENVIRONMENT record"},
        {head + "1 BEHAVIOR 1 b 1 k", "Malformed BEHAVIOR record"},
        {head + "1 EMITTER 1 - 1 2 1", "Malformed EMITTER record"},
        {head + "1 ANIMATOR 1 - Idle 1 1 0 1", "Malformed ANIMATOR record"},
        {head + "1 ANIMGRAPH 1 -", "Malformed ANIMGRAPH record"},
        {head + "1 ANIMGRAPH 1 00000000000000ab \"a\"", "ANIMGRAPH record on an entity with no ANIMATOR"},
        {head + "1 ATTACH 1 \"hand", "Malformed ATTACH record"},
        {head + "1 RAGDOLL 1 3 1000 30 20 0", "Malformed RAGDOLL record"},
        {head + "1 RAGBONE 1 \"hand\" 0 0 0 -1 -1", "RAGBONE record before its entity's RAGDOLL"},
        {head + "2 RAGDOLL 1 0 1000 30 20 0 RAGBONE 1 \"hand\" 3 0 0 -1 -1", "Malformed RAGBONE record"},
        {head + "1 SCRIPT 1 - 1 speed q 1", "Malformed SCRIPT record"},
        {head + "2 MESH 1 cube 1 1 1 0.5 0 - - - 1 1 MESH 1 cube 1 1 1 0.5 0 - - - 1 1", "Duplicate MESH record for one entity"},
        {head + "2 ATTACH 1 \"a\" ATTACH 1 \"b\"", "Duplicate ATTACH record for one entity"},
        {"ENGINE_SCENE 7 2 1 " + entity + "COMPONENTS 1 INTERACT 1 - \"\" 0 0", "Unsupported component kind 'INTERACT'"},
        {head + "1 INTERACT 2 - \"\" 0 0", "INTERACT record names a missing entity"},
        {head + "1 INTERACT 1 -", "Malformed INTERACT record"},
        {head + "1 INTERACT 1 - key 0 0", "Malformed INTERACT record"},
        {head + "1 INTERACT 1 - \"\" 17 0", "Malformed INTERACT record"},
        {head + "1 INTERACT 1 - \"\" 1 spot 0", "Malformed INTERACT record"},
        {head + "1 INTERACT 1 - \"\" 0 1 lock desk lock", "Malformed INTERACT record"},
        {head + "2 INTERACT 1 - \"\" 0 0 INTERACT 1 - \"\" 0 0", "Duplicate INTERACT record for one entity"},
        {head + "1 INTERACT 1 - \"a b\" 0 0", "Key 'a b': a key is 1 to 64 letters, digits or '_', not starting with a digit, or empty"},
        {head + "0 more", "Trailing scene content or input limit exceeded"},
        {"ENGINE_SCENE 8 3 2 " + entity + entity + "COMPONENTS 0", "IDs must be sorted, unique, nonzero and below next_id"},
        {"ENGINE_SCENE 8 2 1 ENTITY 1 5 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 0", "Parent entity does not exist"},
        {"ENGINE_SCENE 8 2 1 ENTITY 1 1 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 0", "Transform hierarchy contains a cycle"},
    };
    for (const auto &[text, words] : cases) {
        std::istringstream in(text);
        const auto read = read_scene(in);
        check(!read, ("Accepted: " + text).c_str());
        check(read.error().message == words, (text + ": " + read.error().message + ", and not: " + words).c_str());
    }
}


// ---- Milestone 12, slice 2a: instance sets ----
// A placement told from any other by its scale.x.
Transform placed(double tag, double x = 0) {
    Transform t;
    t.position.x = x;
    t.scale.x = tag;
    return t;
}
std::vector<Transform> placed_row(std::size_t count, double first = 1) {
    std::vector<Transform> row;
    for (std::size_t i = 0; i < count; ++i)
        row.push_back(placed(first + double(i), double(i)));
    return row;
}
std::vector<Transform> listed(const InstanceList &list) {
    std::vector<Transform> all;
    list.for_each([&](std::size_t index, const Transform &t) {
        check(index == all.size() && list[index] == t, "An index and the pass over all differ");
        all.push_back(t);
    });
    check(all.size() == list.size() && list.empty() == all.empty(), "A list miscounts itself");
    return all;
}
// The list against a plain vector, along random edits, with copies kept from before that must not change.
void instance_lists() {
    std::mt19937_64 random(12);
    const auto roll = [&](std::size_t n) { return std::size_t(random() % n); };
    InstanceList list;
    std::vector<Transform> plain;
    std::vector<std::pair<InstanceList, std::vector<Transform>>> kept;
    double tag = 1;
    for (int step = 0; step < 3000; ++step) {
        const auto before = list;
        std::vector<std::uint32_t> some;
        for (std::size_t i = roll(20) ? roll(8) : roll(700); i && !plain.empty(); --i)
            some.push_back(std::uint32_t(roll(plain.size())));
        std::ranges::sort(some);
        some.erase(std::unique(some.begin(), some.end()), some.end());
        switch (roll(plain.size() > 1500 ? 4 : 3)) {
        case 0: {
            const auto more = placed_row(roll(10) ? roll(5) : roll(600), tag);
            tag += double(more.size());
            list.append(more);
            plain.insert(plain.end(), more.begin(), more.end());
            check(before.empty() || list.numbering() == before.numbering(), "Adding moved an index");
            break;
        }
        case 1: {
            std::vector<Transform> values;
            for (const auto i : some) {
                values.push_back(placed(plain[i].scale.x, double(step)));
                plain[i] = values.back();
            }
            list.set(some, values);
            check(list.numbering() == before.numbering(), "Changing moved an index");
            // Only the blocks with a changed placement are new.
            check(list.shared_with(before) + some.size() * InstanceList::block_size >= list.size(), "A change made blocks it did not touch");
            break;
        }
        default:
            list.remove(some);
            for (auto i = some.rbegin(); i != some.rend(); ++i)
                plain.erase(plain.begin() + *i);
            check(some.empty() || list.numbering() != before.numbering(), "Removing kept the numbering");
            check(list.shared_with(before) + (2 * some.size() + 2) * InstanceList::block_size >= list.size(), "A removal made blocks far from it");
        }
        check(listed(list) == plain, "The list and a vector part ways");
        check(list == InstanceList(plain) && InstanceList(plain) == list, "A list cut otherwise is another");
        if (!plain.empty()) {
            auto other = plain;
            other[roll(other.size())].position.y = 1;
            check(!(list == InstanceList(other)) && !(InstanceList(other) == list), "One placement's difference is missed");
        }
        if (roll(100) == 0)
            kept.emplace_back(list, plain);
    }
    for (const auto &[copy, was] : kept)
        check(listed(copy) == was, "A copy changed with the list it came from");
    check(kept.size() > 10, "Too few copies kept");
    // The checks a scene asks of it: the first of either kind, by index.
    auto row = placed_row(1000);
    list = InstanceList(row);
    check(!list.first_invalid() && !list.first_mirrored(), "Good placements are refused");
    row[700].scale.y = -1;
    row[900].scale.y = 0;
    list = InstanceList(row);
    check(list.first_invalid() == 900u && list.first_mirrored() == 700u, "The first bad placement is another");
    const std::uint32_t bad[] = {700, 900};
    list.remove(bad);
    check(!list.first_invalid() && !list.first_mirrored(), "A bad placement outlives its removal");
    // What stays small stays in few blocks: thousands of single removals leave no crumbs.
    list = InstanceList(placed_row(12800));
    while (list.size() > 400) {
        const std::uint32_t one = std::uint32_t(roll(list.size()));
        list.remove(std::span(&one, 1));
    }
    // A block's size is what a change of its first placement does not share.
    std::size_t before = InstanceList::block_size;
    for (std::uint32_t at = 0; at < list.size();) {
        auto touched = list;
        const Transform changed = placed(1, 1);
        touched.set(std::span(&at, 1), std::span(&changed, 1));
        const std::size_t size = list.size() - touched.shared_with(list);
        check(size > 0 && before + size > InstanceList::block_size, "Two neighbouring blocks would fit in one");
        before = size;
        at += std::uint32_t(size);
    }
}
EntityId make_set(CommandBus &bus, std::vector<Transform> placements, InstanceCollision collide = InstanceCollision::None) {
    Components c;
    c.mesh = MeshComponent{};
    c.instances = InstancesComponent{collide, true, InstanceList(placements)};
    auto made = bus.execute(owner, bus.revision(), CreateEntity{"Set", {}, 0, 0, std::move(c)});
    ok(made);
    return made.value().created.front();
}
void format_v8_instances() {
    Scene scene;
    CommandBus b(scene);
    auto row = placed_row(2);
    row[0] = {};
    row[1].position = {0.1, -2, -0.0};
    row[1].rotation = {0, std::sqrt(0.5), 0, std::sqrt(0.5)};
    const auto id = make_set(b, row, InstanceCollision::Hull);
    std::ostringstream out;
    ok(write_scene(out, scene.snapshot()));
    const std::string text = out.str();
    check(text == "ENGINE_SCENE 8 2 1\nENTITY 1 0 \"Set\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 2\n"
                  "MESH 1 cube 0.53000000000000003 0.78000000000000003 0.95999999999999996 0.65000000000000002 0 - - - 1 1\n"
                  "INSTANCES 1 hull 1 2\nI 0 0 0 0 0 0 1 1 1 1\nI 0.10000000000000001 -2 -0 0 0.70710678118654757 0 0.70710678118654757 2 1 1\n",
          text.c_str());
    std::istringstream in(text);
    auto parsed = read_scene(in);
    ok(parsed);
    check(parsed.value() == scene.snapshot(), "A set round trips");
    std::ostringstream again;
    ok(write_scene(again, parsed.value()));
    check(again.str() == text, "The same text twice");
    // An empty set is one, and every kind of collision reads back.
    for (const auto collide : {InstanceCollision::None, InstanceCollision::Box, InstanceCollision::Hull, InstanceCollision::Mesh})
        for (const std::size_t count : {std::size_t(0), std::size_t(1), InstanceList::block_size, 3 * InstanceList::block_size + 1}) {
            ok(b.execute(owner, b.revision(), SetInstances{id, InstancesComponent{collide, false, InstanceList(placed_row(count))}}));
            std::stringstream file;
            ok(write_scene(file, scene.snapshot()));
            const auto back = read_scene(file);
            ok(back);
            check(back.value() == scene.snapshot() && back.value().entities[0].components.instances->placements.size() == count, "A set reads back as another");
        }
    // Without it the text has no trace of a set: what an older engine wrote.
    ok(b.execute(owner, b.revision(), SetInstances{id, std::nullopt}));
    std::ostringstream none;
    ok(write_scene(none, scene.snapshot()));
    check(none.str().find("INSTANCES") == std::string::npos && none.str().find("COMPONENTS 1\n") != std::string::npos, "A scene without a set says something of one");
    // Records come in any order, and the I lines are not counted: more of them than an entity may have records.
    std::string early = "ENGINE_SCENE 8 2 1 ENTITY 1 0 \"A\" 0 0 0 0 0 0 1 1 1 1 COMPONENTS 2 INSTANCES 1 box 0 1000";
    for (int i = 0; i < 1000; ++i)
        early += " I 1 2 3 0 0 0 1 1 1 1";
    std::istringstream first(early + " MESH 1 cube 1 1 1 0.5 0 - - - 1 1");
    const auto read = read_scene(first);
    ok(read);
    check(read.value().entities[0].components.instances->placements.size() == 1000 && !read.value().entities[0].components.instances->cast_shadows, "A set before its mesh is lost");
    // The scene's limit counts what the records announce, so the last one is refused before a line of it is read.
    std::string many = "ENGINE_SCENE 8 5 4";
    for (int i = 1; i <= 4; ++i)
        many += " ENTITY " + std::to_string(i) + " 0 \"A\" 0 0 0 0 0 0 1 1 1 1";
    many += " COMPONENTS 4";
    std::string lines;
    for (std::size_t i = 0; i < max_instances_per_set; ++i)
        lines += " I 0 0 0 0 0 0 1 1 1 1";
    for (int i = 1; i <= 3; ++i)
        many += " INSTANCES " + std::to_string(i) + " none 1 65536" + lines;
    std::istringstream over(many + " INSTANCES 4 none 1 3393");
    const auto refused = read_scene(over);
    check(!refused && refused.error().message == "INSTANCES records with 200001 instances together: at most 200000 in a scene", refused ? "Too many read" : refused.error().message.c_str());
}
void instance_commands() {
    Scene scene;
    CommandBus bus(scene);
    const auto id = make_set(bus, placed_row(300));
    const auto plain = create(bus, "Plain");
    const auto set = [&]() -> const InstancesComponent & { return *scene.view(id)->get<InstancesComponent>(); };
    const auto run = [&](std::vector<Command> batch) { return bus.execute(owner, bus.revision(), batch); };
    const auto refused = [&](std::vector<Command> batch, ErrorCode code, std::string_view words, std::size_t operation = 0) {
        const auto before = scene.snapshot();
        const auto revision = scene.revision();
        const auto steps = bus.undo_size();
        const auto result = run(std::move(batch));
        error(result, code);
        check(result.error().message == words && result.error().operation == operation, (result.error().message + ", and not: " + std::string(words)).c_str());
        check(scene.snapshot() == before && scene.revision() == revision && bus.undo_size() == steps, "A refused edit left something");
    };
    // Each edit is one step in place: no index moves but by a removal, and undo and redo are exact.
    const auto start = scene.snapshot();
    const auto structure = scene.structure_revision(), numbered = scene.instance_revision(id);
    check(numbered && !scene.instance_revision(plain) && !scene.instance_revision(999), "Only a set has a revision");
    ok(run({SetInstanceTransforms{id, {299, 7}, {placed(300, 50), placed(8, 60)}}}));
    check(set().placements[299].position.x == 50 && set().placements[7].position.x == 60 && set().placements[8].position.x == 8, "Values go to the indices they are named with");
    check(scene.structure_revision() != structure, "A change of a component is one of the structure");
    const auto changed = scene.snapshot();
    ok(run({AddInstances{id, placed_row(2, 1000)}}));
    check(set().placements.size() == 302 && set().placements[301].scale.x == 1001 && scene.instance_count() == 302, "Added at the end");
    check(scene.instance_revision(id) == numbered, "Changing and adding move no index");
    const auto added = scene.snapshot();
    ok(run({RemoveInstances{id, {301, 0, 5}}}));
    check(set().placements.size() == 299 && set().placements[0].scale.x == 2 && set().placements[4].scale.x == 7 && set().placements[298].scale.x == 1000, "The later ones move down");
    const auto removed = scene.snapshot();
    const auto after_removal = scene.instance_revision(id);
    check(after_removal != numbered, "A removal moves indices");
    ok(run({SetInstances{id, InstancesComponent{InstanceCollision::Box, false, set().placements}}}));
    check(scene.instance_revision(id) == after_removal && set().collide == InstanceCollision::Box, "The set's own fields move no index");
    check(bus.latest_name() == "Change Instance Set" && bus.undo_size() == 6, "One step each");
    ok(bus.undo(owner, bus.revision()));
    check(scene.snapshot() == removed, "Undo of the set's fields");
    ok(bus.undo(owner, bus.revision()));
    check(scene.snapshot() == added && scene.instance_count() == 302, "Undo of a removal puts each where it was");
    const auto brought_back = scene.instance_revision(id);
    check(brought_back != after_removal && brought_back != numbered, "Indices move back with it");
    ok(bus.undo(owner, bus.revision()));
    check(scene.snapshot() == changed, "Undo of an addition");
    check(scene.instance_revision(id) != brought_back, "An index past the end may come to mean another");
    ok(bus.undo(owner, bus.revision()));
    check(scene.snapshot() == start, "Undo of a change");
    for (const auto *then : {&changed, &added, &removed}) {
        ok(bus.redo(owner, bus.revision()));
        check(scene.snapshot() == *then, "Redo gives what the edit gave");
    }
    // What changes nothing is no step.
    const auto steps = bus.undo_size();
    ok(run({SetInstanceTransforms{id, {3}, {set().placements[3]}}}));
    ok(run({SetInstances{id, InstancesComponent{set().collide, set().cast_shadows, InstanceList(listed(set().placements))}}}));
    check(bus.undo_size() == steps && scene.snapshot() == removed, "Nothing changed, and a step for it");
    // Refusals: at the command, or of the placement by its index once all are made.
    refused({AddInstances{plain, placed_row(1)}}, ErrorCode::NotFound, "Entity has no instance set");
    refused({RenameEntity{id, "X"}, RemoveInstances{plain, {0}}}, ErrorCode::NotFound, "Entity has no instance set", 1);
    refused({AddInstances{77, placed_row(1)}}, ErrorCode::NotFound, "Entity does not exist");
    refused({AddInstances{id, {}}}, ErrorCode::InvalidArgument, "Adding instances needs at least one");
    refused({RemoveInstances{id, {}}}, ErrorCode::InvalidArgument, "Changing instances needs at least one index");
    refused({RemoveInstances{id, {5, 299}}}, ErrorCode::NotFound, "Instance 299 does not exist: the set has 299, counted from 0");
    refused({RemoveInstances{id, {5, 6, 5}}}, ErrorCode::InvalidArgument, "Instance 5 is named twice");
    refused({SetInstanceTransforms{id, {5, 6}, {placed(1)}}}, ErrorCode::InvalidArgument, "Changing instances needs one transform for each index");
    refused({SetInstanceTransforms{id, {5}, {placed(0)}}}, ErrorCode::InvalidArgument, "Instance 5: Scale must be invertible");
    refused({SetMesh{id, std::nullopt}}, ErrorCode::InvalidArgument, "An instance set needs a mesh on its entity: the one it places");
    refused({SetInstances{plain, InstancesComponent{}}}, ErrorCode::InvalidArgument, "An instance set needs a mesh on its entity: the one it places");
    refused({SetInstances{id, InstancesComponent{InstanceCollision(4)}}}, ErrorCode::InvalidArgument, "Unknown instance collision");
    ok(run({SetInstanceTransforms{id, {200}, {placed(-1)}}}));
    refused({SetInstances{id, InstancesComponent{InstanceCollision::Mesh, true, set().placements}}}, ErrorCode::InvalidArgument,
            "Instance 200: a set that collides as its mesh needs scales above 0");
    // Later commands of a batch see what the earlier ones did.
    ok(run({RemoveInstances{id, {200}}, AddInstances{id, {placed(5000)}}, SetInstanceTransforms{id, {298}, {placed(5000, 9)}}}));
    check(set().placements.size() == 299 && set().placements[298] == placed(5000, 9), "A batch works on its own result");
    // The limits, of a set and of a scene, refused with nothing copied into the scene.
    refused({AddInstances{id, placed_row(max_instances_per_set - 298)}}, ErrorCode::InvalidArgument, "An instance set holds at most 65536 instances, and this one would have 65537");
    refused({SetInstances{id, InstancesComponent{InstanceCollision::None, true, InstanceList(placed_row(max_instances_per_set + 1))}}}, ErrorCode::InvalidArgument,
            "An instance set holds at most 65536 instances, and this one would have 65537");
    ok(run({AddInstances{id, placed_row(max_instances_per_set - 299)}}));
    ok(run({DuplicateEntity{id, {}}, DuplicateEntity{id, {}}}));
    check(scene.instance_count() == 3 * max_instances_per_set, "Copies count");
    refused({DuplicateEntity{id, {}}}, ErrorCode::InvalidArgument, "A scene holds at most 200000 instances in all its sets, and this one would have 262144");
    const auto rest = make_set(bus, placed_row(max_instances_per_scene - 3 * max_instances_per_set));
    check(scene.instance_count() == max_instances_per_scene, "A full scene");
    refused({AddInstances{rest, placed_row(1)}}, ErrorCode::InvalidArgument, "A scene holds at most 200000 instances in all its sets, and this one would have 200001");
    refused({SetParent{rest, id}, AddInstances{rest, placed_row(1)}}, ErrorCode::InvalidArgument, "A scene holds at most 200000 instances in all its sets, and this one would have 200001", 1);
    ok(run({RemoveInstances{id, {0}}, AddInstances{rest, placed_row(1)}}));
    auto full = scene.snapshot();
    full.entities.back().components.instances->placements.append(placed_row(1));
    error(Scene::validate(full), ErrorCode::InvalidArgument);
    ok(run({DeleteEntity{rest}}));
    check(scene.instance_count() == 3 * max_instances_per_set - 1, "What is deleted is not counted");
    ok(run({ReplaceScene{start}}));
    check(scene.instance_count() == 300, "A replaced scene is counted anew");
    // A scene put back whose list grew from the same one as the set's own: index 300 is another placement there, though the
    // numbering is the same and the list no shorter.
    ok(run({AddInstances{id, placed_row(1, 7000)}}));
    const auto one_way = scene.snapshot();
    ok(bus.undo(owner, bus.revision()));
    ok(run({AddInstances{id, placed_row(1, 8000)}}));
    const auto other_way = scene.instance_revision(id);
    check(one_way.entities.front().components.instances->placements.numbering() == set().placements.numbering(), "Two lists grown from one");
    ok(run({ReplaceScene{one_way}}));
    check(set().placements[300].scale.x == 7000 && scene.instance_revision(id) != other_way, "An index of the other list passes for one of this");
    // The same as it is undone and redone.
    const auto replaced = scene.instance_revision(id);
    ok(bus.undo(owner, bus.revision()));
    const auto undone = scene.instance_revision(id);
    check(set().placements[300].scale.x == 8000 && undone != replaced && undone != other_way, "Undoing it, too");
    ok(bus.redo(owner, bus.revision()));
    check(set().placements[300].scale.x == 7000 && scene.instance_revision(id) != undone && scene.instance_revision(id) != replaced, "And redoing it");
    // Also where the set is gone by the time its scene is put back.
    ok(bus.undo(owner, bus.revision()));
    const auto again = scene.instance_revision(id);
    ok(run({SetInstances{id, std::nullopt}, ReplaceScene{one_way}}));
    check(set().placements[300].scale.x == 7000 && scene.instance_revision(id) != again, "A set gone and put back in one step");
    // The same placements put back, other entities changed: every index holds.
    const auto kept = scene.instance_revision(id);
    auto renamed = scene.snapshot();
    renamed.entities.front().name = "Renamed";
    renamed.entities.front().components.instances->placements = InstanceList(listed(set().placements));
    ok(run({ReplaceScene{renamed}}));
    check(scene.instance_revision(id) == kept && scene.view(id)->name() == "Renamed", "The same placements are numbered anew");
}
// When a revision stays though something happened: no index a placement had under it means another then (Scene.hpp).
void instance_revision_stays_when_no_index_moves() {
    Scene scene;
    CommandBus bus(scene);
    const auto id = make_set(bus, placed_row(3));
    const auto now = [&] { return scene.instance_revision(id); };
    const auto run = [&](Command command) { ok(bus.execute(owner, bus.revision(), command)); };
    const auto undo = [&] { ok(bus.undo(owner, bus.revision())); };
    const auto redo = [&] { ok(bus.redo(owner, bus.revision())); };
    const auto first = now();
    run(AddInstances{id, placed_row(2, 50)});
    check(now() == first, "An addition");
    undo();
    const auto taken = now();
    check(taken != first, "Undo of an addition: index 3 means none");
    redo();
    check(now() == taken, "Redo of an addition");
    run(RemoveInstances{id, {0, 1, 2, 3, 4}});
    const auto none = now();
    check(none != taken, "A removal of all");
    undo();
    check(now() == none, "Undo of a removal of all: no index was had while it was empty");
    redo();
    const auto empty = now();
    check(empty != none, "Redo of a removal");
    run(AddInstances{id, placed_row(1)});
    check(now() == empty, "An addition to an empty set");
}
// A placement is refused where an entity in its place under the set is, whatever brings it there.
void instance_placements_do_not_overflow() {
    Scene scene;
    CommandBus bus(scene);
    const auto top = create(bus, "Top");
    const auto id = make_set(bus, placed_row(200));
    const auto far = create(bus, "Large", 0, placed(1e200));
    ok(bus.execute(owner, bus.revision(), SetParent{id, top}));
    const auto refused = [&](std::vector<Command> batch, std::string_view words) {
        const auto before = scene.snapshot();
        const auto result = bus.execute(owner, bus.revision(), batch);
        error(result, ErrorCode::InvalidArgument);
        check(result.error().message == words, result.error().message.c_str());
        check(scene.snapshot() == before, "A refused change left something");
    };
    // 1e300 alone is a number like any other, as it is for an entity.
    ok(bus.execute(owner, bus.revision(), SetInstanceTransforms{id, {150}, {placed(1e300)}}));
    const std::string words = "Instance 150: World transform overflow";
    refused({SetTransform{id, placed(1e200)}}, words);                                          // The set moves.
    refused({SetTransform{top, placed(1e200)}}, words);                                         // What is above it does.
    refused({RenameEntity{top, "T"}, SetTransform{top, placed(1e200)}}, words);                 // With another change.
    refused({SetParent{id, far}}, words);                                                       // It goes elsewhere.
    refused({SetParent{top, far}}, words);                                                      // What is above it goes.
    refused({DuplicateEntity{top, {}}, SetTransform{scene.next_id(), placed(1e200)}}, words);   // A copy of it.
    auto whole = scene.snapshot();
    whole.entities.front().transform = placed(1e200);
    refused({ReplaceScene{whole}}, words);
    // As the entity would be.
    refused({SetTransform{id, placed(1e200)}, CreateEntity{"Placed", placed(1e300), id, 0, {}}, RemoveInstances{id, {150}}}, "World transform overflow");
    ok(bus.execute(owner, bus.revision(), RemoveInstances{id, {150}}));
    ok(bus.execute(owner, bus.revision(), SetTransform{top, placed(1e200)}));
    refused({AddInstances{id, {placed(2), placed(1e300)}}}, "Instance 200: World transform overflow"); // The set stays, its placements change.
    // Large, and in range: each number is looked at, and none is refused.
    ok(bus.execute(owner, bus.revision(), AddInstances{id, {placed(1e107)}}));
    ok(bus.undo(owner, bus.revision()));
    ok(bus.undo(owner, bus.revision()));
    ok(bus.undo(owner, bus.revision()));
    check(scene.view(id)->get<InstancesComponent>()->placements[150].scale.x == 1e300, "Undone to where it was");
}
// An index kept with its revision never lands on another placement: along random edits, undo, redo, transactions, scenes
// put back and a second bus, whenever the revision is what it was, every placement there was still has its index.
void instance_revisions_keep_their_word() {
    std::mt19937_64 random(5);
    const auto roll = [&](std::size_t n) { return std::size_t(random() % n); };
    Scene scene;
    CommandBus bus(scene), other(scene);
    const auto id = make_set(bus, placed_row(3));
    double tag = 100;
    const auto tags = [&] {
        std::vector<double> all;
        if (const auto *set = scene.view(id)->get<InstancesComponent>())
            set->placements.for_each([&](std::size_t, const Transform &t) { all.push_back(t.scale.x); });
        return all;
    };
    std::map<std::uint64_t, std::vector<double>> meant; // By revision: the most placements it was seen with.
    std::vector<SceneSnapshot> old{scene.snapshot()};
    std::vector<InstanceList> lists;
    int kept = 0, forked = 0;
    for (int step = 0; step < 4000; ++step) {
        auto &one = roll(12) ? bus : other;
        const auto count = scene.view(id)->get<InstancesComponent>() ? scene.view(id)->get<InstancesComponent>()->placements.size() : 0;
        const auto before = scene.instance_revision(id);
        switch (roll(12)) {
        case 0: case 1: case 2: (void)one.execute(owner, one.revision(), AddInstances{id, placed_row(1 + roll(3), tag += 10)}); break;
        case 3: case 4:
            if (count) {
                const auto index = std::uint32_t(roll(count));
                auto moved = scene.view(id)->get<InstancesComponent>()->placements[index];
                moved.position.y = double(step);
                ok(one.execute(owner, one.revision(), SetInstanceTransforms{id, {index}, {moved}}));
                check(scene.instance_revision(id) == before, "Moving an instance moved an index");
            }
            break;
        case 5:
            if (count)
                ok(one.execute(owner, one.revision(), RemoveInstances{id, {std::uint32_t(roll(count))}}));
            break;
        case 6: case 7: (void)one.undo(owner, one.revision()); break;
        case 8: (void)one.redo(owner, one.revision()); break;
        case 9:
            if (!one.in_transaction())
                ok(one.begin_transaction("Several"));
            else if (roll(2))
                ok(one.end_transaction());
            else
                (void)one.abort_transaction(owner);
            break;
        case 10:
            // A list kept from before, or one grown from it elsewhere: its numbering is the set's own of long ago.
            if (const auto *set = scene.view(id)->get<InstancesComponent>())
                lists.push_back(set->placements);
            if (!lists.empty()) {
                auto list = lists[roll(lists.size())];
                if (roll(2))
                    list.append(placed_row(1, tag += 10));
                ok(one.execute(owner, one.revision(), SetInstances{id, InstancesComponent{{}, roll(2) != 0, list}}));
            }
            break;
        default:
            if (roll(4) == 0)
                ok(one.execute(owner, one.revision(), SetInstances{id, std::nullopt}));
            else if (roll(4) == 0)
                old.push_back(scene.snapshot());
            else if (roll(4) == 0)
                ok(one.execute(owner, one.revision(), ReplaceScene{old[roll(old.size())]}));
            else if (count && !one.in_transaction()) {
                // A scene whose list grew from the set's own another way, put back, and for the steps that follow to undo.
                ok(one.execute(owner, one.revision(), AddInstances{id, placed_row(1, tag += 10)}));
                old.push_back(scene.snapshot());
                ok(one.undo(owner, one.revision()));
                ok(one.execute(owner, one.revision(), AddInstances{id, placed_row(1 + roll(2), tag += 10)}));
                ok(one.execute(owner, one.revision(), ReplaceScene{old.back()}));
                ++forked;
            }
        }
        const auto revision = scene.instance_revision(id);
        const auto now = tags();
        check((revision == 0) == (scene.view(id)->get<InstancesComponent>() == nullptr), "A revision without a set, or none with one");
        if (!revision)
            continue;
        auto &was = meant[revision];
        check(now.size() >= was.size() && std::equal(was.begin(), was.end(), now.begin()), "An index means another placement under the same revision");
        kept += !was.empty();
        was = now;
    }
    check(kept > 1000 && meant.size() > 300 && forked > 50, "Too little to compare");
}
// What an edit of a big set costs is what it changes: the step holds the blocks it touched, twice, and shares the rest with
// the scene; nothing that follows transforms or the listener is told of anything but the set.
void instance_edits_share_the_rest() {
    Scene scene;
    CommandBus bus(scene);
    const auto id = make_set(bus, placed_row(max_instances_per_set));
    const auto child = create(bus, "Child", id);
    const auto worlds = scene.watch(TransformWatch::What::Worlds), locals = scene.watch(TransformWatch::What::Locals);
    std::vector<EntityId> told;
    std::size_t alone = 0; // Placements of `before` that `after` does not hold as well.
    bus.on_change([&](EntityId changed, const EntityRecord *before, const EntityRecord *after) {
        told.push_back(changed);
        const auto &was = before->components.instances->placements, &now = after->components.instances->placements;
        alone = std::max(was.size() - was.shared_with(now), now.size() - now.shared_with(was));
    });
    const auto edited = [&](Command command, std::size_t blocks, const char *what) {
        for (int pass = 0; pass < 3; ++pass) { // The edit, its undo and its redo.
            told.clear();
            ok(pass == 0 ? bus.execute(owner, bus.revision(), command) : pass == 1 ? bus.undo(owner, bus.revision()) : bus.redo(owner, bus.revision()));
            check(told == std::vector<EntityId>{id} && alone > 0 && alone <= blocks * InstanceList::block_size, what);
        }
    };
    edited(SetInstanceTransforms{id, {40000}, {placed(1, -1)}}, 1, "A changed placement costs its block");
    edited(SetInstanceTransforms{id, {0, 65535}, {placed(1, -1), placed(2, -1)}}, 2, "Two far apart cost two");
    edited(RemoveInstances{id, {0}}, 1, "Removing the first costs its block, though every index moves");
    edited(AddInstances{id, {placed(9)}}, 1, "An added placement costs the last block");
    // A drag: one step, whatever number of moves, holding what it was and what it became.
    ok(bus.begin_transaction("Drag"));
    for (int i = 0; i < 50; ++i)
        ok(bus.execute(owner, bus.revision(), SetInstanceTransforms{id, {500}, {placed(1, i)}}));
    ok(bus.end_transaction());
    ok(bus.undo(owner, bus.revision()));
    check(alone == InstanceList::block_size, "A drag costs one block");
    check(worlds->worlds.empty() && locals->locals.empty(), "A placement is no entity's transform");
    // The set itself moves as any entity: it and what is under it.
    ok(bus.execute(owner, bus.revision(), SetTransform{id, placed(1, 3)}));
    check(worlds->worlds == std::unordered_set<EntityId>{id, child} && locals->locals.size() == 1 && alone == 0, "A set that moves is told as an entity that moves");
}

#if defined(ENGINE_CORE_REPOSITORY)
// Milestone 12: a scene that uses nothing new is written byte for byte as before the milestone. The references are what
// the writer gave for every .scene in the repository then (docs/evidence/m12-baseline/reference_scenes), named by their
// path with "__" for "/". A scene changed on purpose needs its reference made again
// (m12-baseline/tools/write_scenes.cpp). A scene added since has no output from before: it is named in not_compared.txt
// there, "<path> <why>" a line, or the test fails.
void repo_scenes_round_trip_byte_for_byte() {
    namespace fs = std::filesystem;
    const fs::path root = ENGINE_CORE_REPOSITORY, folder = root / "docs/evidence/m12-baseline/reference_scenes";
    const auto read_file = [](const fs::path &file) {
        std::ifstream in(file, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    };
    const auto rewritten = [](const std::string &text, const std::string &name) {
        std::istringstream in(text);
        const auto scene = read_scene(in);
        if (!scene) throw std::runtime_error(name + " is not read: " + scene.error().message);
        std::ostringstream out;
        ok(write_scene(out, scene.value()));
        return out.str();
    };
    if (!fs::is_directory(folder)) throw std::runtime_error("The references of the repository's scenes are missing: " + folder.string());
    std::set<std::string> compared;
    for (const auto &entry : fs::directory_iterator(folder)) {
        std::string name = entry.path().filename().string();
        if (!name.ends_with(".scene.txt")) continue;
        const std::string reference = read_file(entry.path());
        if (rewritten(reference, name) != reference) throw std::runtime_error(name + ": read and written again, it is not the same bytes");
        name.resize(name.size() - 4);
        for (std::size_t at; (at = name.find("__")) != std::string::npos;) name.replace(at, 2, "/");
        const std::string authored = read_file(root / name);
        if (authored.empty()) throw std::runtime_error(name + " is not in the repository: remove its reference with it");
        if (rewritten(authored, name) != reference) throw std::runtime_error(name + " is written differently than before Milestone 12");
        compared.insert(name);
    }
    check(compared.size() >= 11, "The references of the repository's scenes are incomplete");
    std::istringstream excepted(read_file(folder / "not_compared.txt"));
    for (std::string line; std::getline(excepted, line);)
        if (!line.empty() && line[0] != '#') compared.insert(line.substr(0, line.find(' ')));
    // Every folder of the repository that holds content; the root itself has only what runs leave behind.
    for (const char *part : {"Engine", "Games", "Samples", "Templates", "Tests", "docs", "tools"})
        for (const auto &entry : fs::recursive_directory_iterator(root / part)) {
            if (entry.path().extension() != ".scene") continue;
            const auto name = entry.path().lexically_relative(root).generic_string();
            if (!compared.contains(name)) throw std::runtime_error(name + " has no reference in " + folder.string() + ": add one, or name it in not_compared.txt there");
        }
}
#endif

} // namespace
// Run by name only, each a CTest test of its own (Engine/Core/CMakeLists.txt): too slow for the acceptance run's minute.
const std::pair<const char *, std::function<void()>> slow_tests[] = {{"scene_file_size_limit", scene_file_size_limit}};
int main(int argc, char **argv) {
    if (argc == 2) {
        for (const auto &[name, test] : slow_tests)
            if (std::string_view(argv[1]) == name) {
                try {
                    test();
                    std::cout << "PASS " << name << '\n';
                    return 0;
                } catch (const std::exception &e) {
                    std::cerr << "FAIL " << name << ": " << e.what() << '\n';
                    return 1;
                }
            }
        std::cerr << "No slow test is called " << argv[1] << '\n';
        return 1;
    }
    const std::pair<const char *, std::function<void()>> tests[] = {
        {"creation_and_flecs", creation_and_flecs},
        {"format_v6", format_v6},
        {"format_v7", format_v7},
        {"format_v7_animation", format_v7_animation},
        {"format_v7_ragdoll", format_v7_ragdoll},
        {"format_v8_scripts", format_v8_scripts},
        {"format_v8_animgraph", format_v8_animgraph},
        {"format_v8_interact", format_v8_interact},
        {"keys_of_interactive_objects", keys_of_interactive_objects},
        {"many_keys_in_a_large_scene", many_keys_in_a_large_scene},
        {"permissions_and_revision", permissions_and_revision},
        {"atomic_batch", atomic_batch},
        {"hierarchy_and_cycles", hierarchy_and_cycles},
        {"rotation_composition", rotation_composition},
        {"delete_restore_and_ids", delete_restore_and_ids},
        {"transform_validation", transform_validation},
        {"in_place_matches_whole_scene", in_place_matches_whole_scene},
        {"structural_commits_match_whole_scenes", structural_commits_match_whole_scenes},
        {"replace_scene_in_a_batch", replace_scene_in_a_batch},
        {"bulk_create", bulk_create},
        {"serialization_roundtrip", serialization_roundtrip},
#if defined(ENGINE_CORE_REPOSITORY)
        {"repo_scenes_round_trip_byte_for_byte", repo_scenes_round_trip_byte_for_byte},
#endif
        {"components", components},
        {"duplication", duplication},
        {"physics_components", physics_components},
        {"mesh_and_hull_colliders", mesh_and_hull_colliders},
        {"asset_references", asset_references},
        {"malformed_serialization", malformed_serialization},
        {"numbers_are_written_as_an_ostream_writes_them", numbers_are_written_as_an_ostream_writes_them},
        {"numbers_are_read_as_from_chars_reads_them", numbers_are_read_as_from_chars_reads_them},
        {"reading_in_pieces", reading_in_pieces},
        {"refusals_keep_their_words", refusals_keep_their_words},
        {"count_limits_are_named", count_limits_are_named},
        {"instance_lists", instance_lists},
        {"format_v8_instances", format_v8_instances},
        {"instance_commands", instance_commands},
        {"instance_revisions_keep_their_word", instance_revisions_keep_their_word},
        {"instance_revision_stays_when_no_index_moves", instance_revision_stays_when_no_index_moves},
        {"instance_placements_do_not_overflow", instance_placements_do_not_overflow},
        {"instance_edits_share_the_rest", instance_edits_share_the_rest},
        {"history_bound_and_noop", history_bound_and_noop},
        {"clear_history", clear_history},
        {"thread_boundary", thread_boundary},
        {"deterministic_loop", deterministic_loop},
        {"catchup_and_invalid_time", catchup_and_invalid_time},
        {"callback_failure_and_stop", callback_failure_and_stop},
        {"replace_keeps_native_systems", replace_keeps_native_systems},
        {"reads_agree_with_snapshots", reads_agree_with_snapshots},
        {"change_listener", change_listener},
        {"transform_watch", transform_watch},
        {"bounded_parser_and_stream_flags", bounded_parser_and_stream_flags},
        {"startup_failure_and_reentry", startup_failure_and_reentry},
        {"transaction_limits_and_replace_rejection", transaction_limits_and_replace_rejection},
        {"timing_extremes", timing_extremes}};
    int failed = 0;
    for (const auto &[name, test] : tests) {
        try {
            test();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception &e) {
            ++failed;
            std::cerr << "FAIL " << name << ": " << e.what() << '\n';
        }
    }
    std::cout << std::size(tests) - failed << "/" << std::size(tests) << " tests passed\n";
    return failed ? 1 : 0;
}
