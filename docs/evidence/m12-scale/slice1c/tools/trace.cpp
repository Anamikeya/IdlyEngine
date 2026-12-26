// Prints what a long run of random batches, undo, redo and transactions does to a scene. Built twice, with the engine's
// Scene and CommandBus before slice 1c and with it; the two texts must be equal. compare_trace.py does it. It uses only what
// both have: every command but CreateEntities, ReplaceScene among them, alone and between others in a batch.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <engine/commands/CommandBus.hpp>
#include <sstream>
using namespace engine;
using namespace engine::commands;
int main() {
    const Context owner{"trace", 3};
    for (std::uint64_t seed = 1; seed <= 12; ++seed) {
        std::uint64_t state = seed * 7919;
        const auto roll = [&](std::uint64_t n) { state = state * 6364136223846793005ull + 1442695040888963407ull; return (state >> 33) % n; };
        Scene scene;
        CommandBus bus(scene, seed % 4 ? 128 : 0), other(scene, 0);
        const auto locals = scene.watch(TransformWatch::What::Locals);
        std::uint64_t told = 0;
        bus.on_change([&](EntityId id, const EntityRecord *a, const EntityRecord *b) { told = told * 31 + id * 4 + (a != nullptr) * 2 + (b != nullptr); });
        const auto number = [&] { return double(roll(2001)) / 100 - 10; };
        const auto place = [&] {
            Transform t;
            if (roll(5) == 0) return t;
            t.position = {number(), number(), number()};
            const double x = number(), y = number(), z = number(), w = 11 + number(), l = std::sqrt(x * x + y * y + z * z + w * w);
            t.rotation = {x / l, y / l, z / l, w / l};
            t.scale = {1 + roll(3) * 0.5, 1, 1 + roll(3) * 0.25};
            if (roll(60) == 0) t.scale = {1e160, 1e160, 1e160};
            if (roll(60) == 0) t.scale.y = 0;
            return t;
        };
        std::vector<EntityId> ids;
        EntityId next = 1;
        const auto any = [&]() -> EntityId { return !ids.empty() && roll(12) ? ids[roll(ids.size())] : next + roll(4) - (next > 2 ? 2 : 0); };
        const auto parent = [&]() -> EntityId { return roll(3) ? any() : 0; };
        const auto name = [&] { return roll(40) ? "N" + std::to_string(roll(5)) : std::string(); };
        const auto command = [&]() -> Command {
            switch (roll(12)) {
            case 0: case 1: {
                Components c;
                if (roll(2)) c.mesh = MeshComponent{};
                if (roll(4) == 0) c.script = ScriptComponent{AssetRef{5, "a.lua"}, {{"target", EntityLink{any()}}}};
                const auto n = name(); const auto t = place(); const auto p = parent(); const EntityId wanted = roll(8) ? 0 : next + roll(6) - 1;
                return CreateEntity{n, t, p, wanted, c};
            }
            case 2: return DeleteEntity{any()};
            case 3: case 4: case 5: { const auto id = any(); return SetParent{id, parent()}; }
            case 6: { const auto id = any(); return DuplicateEntity{id, roll(2) ? name() : std::string()}; }
            case 7: { const auto id = any(); return RenameEntity{id, name()}; }
            case 8: { const auto id = any(); return SetColliders{id, std::vector<ColliderComponent>(roll(3))}; }
            default: { const auto id = any(); return SetTransform{id, place()}; }
            }
        };
        // A scene to replace it with: some of what is there, changed, and some new; now and then one that is refused.
        const auto other_scene = [&] {
            auto s = scene.snapshot();
            std::erase_if(s.entities, [&](const EntityRecord &e) { return e.parent == 0 && roll(3) == 0; });
            if (roll(8)) // Else what stood under those has no parent now, and the scene is refused.
                for (std::size_t gone = 1; gone;)
                    gone = std::erase_if(s.entities, [&](const EntityRecord &e) { return e.parent && std::ranges::none_of(s.entities, [&](const EntityRecord &p) { return p.id == e.parent; }); });
            for (auto &e : s.entities)
                if (roll(4) == 0) e.transform = place();
            if (roll(3) == 0) s.entities.clear();
            for (auto n = roll(3); n; --n) { const EntityId p = s.entities.empty() ? 0 : s.entities.back().id; const auto t = place(); s.entities.push_back({s.next_id + 1, "Replaced", p, t}); s.next_id += 2; }
            if (s.entities.empty() && roll(2)) s.next_id = 1; // The scene's own must not go back.
            return s;
        };
        const auto say = [&](const char *what, const Result<Receipt> &r) {
            std::printf("%s ", what);
            if (r) { std::printf("ok %llu %zu:", (unsigned long long)r.value().revision, r.value().changed_entities); for (auto id : r.value().created) std::printf(" %llu", (unsigned long long)id); }
            else std::printf("%d %s @%zu", int(r.error().code), r.error().message.c_str(), r.error().operation);
            const auto s = scene.snapshot();
            std::ostringstream text;
            (void)write_scene(text, s);
            std::string all = text.str();
            for (const auto &e : s.entities) { const auto w = *scene.world_transform(e.id); all.append(reinterpret_cast<const char *>(w.matrix.data()), sizeof w.matrix); }
            for (EntityId id = 0; id < s.next_id; ++id) if (const auto *k = scene.children_of(id)) { all += '/'; for (auto c : *k) all += std::to_string(c) + ' '; }
            for (const auto &[id, was] : locals->locals) all += std::to_string(id) + (was ? std::to_string(was->position.x) : "-");
            locals->locals.clear();
            std::uint64_t h = 1469598103934665603ull;
            for (unsigned char c : all) h = (h ^ c) * 1099511628211ull;
            std::printf(" | %zu next %llu undo %zu redo %zu told %llx scene %llx\n", s.entities.size(), (unsigned long long)s.next_id, bus.undo_size(), bus.redo_size(), (unsigned long long)told, (unsigned long long)h);
            ids.clear();
            for (const auto &e : s.entities) ids.push_back(e.id);
            next = s.next_id;
        };
        const auto batch = [&](std::uint64_t most) {
            std::vector<Command> c;
            for (auto n = 1 + roll(most); n; --n) c.push_back(command());
            say("batch", bus.execute(owner, bus.revision(), c));
        };
        for (int step = 0; step < 4000; ++step)
            switch (roll(10)) {
            case 0: case 1: say("undo", bus.undo(owner, bus.revision())); break;
            case 2: say("redo", bus.redo(owner, bus.revision())); break;
            case 3: case 4:
                (void)bus.begin_transaction("Several");
                for (auto n = roll(5); n; --n) batch(3);
                if (roll(2)) say("abort", bus.abort_transaction(owner));
                if (bus.in_transaction()) (void)bus.end_transaction();
                break;
            case 5:
                if (roll(8) == 0) say("other", other.execute(owner, other.revision(), command()));
                else if (roll(3) == 0) {
                    std::vector<Command> c;
                    for (auto n = roll(3); n; --n) c.push_back(command());
                    c.push_back(ReplaceScene{other_scene()});
                    for (auto n = roll(4); n; --n) c.push_back(command());
                    const bool several = roll(3) == 0;
                    if (several) { (void)bus.begin_transaction("Replaced"); batch(2); }
                    say("replace", bus.execute(owner, bus.revision(), c));
                    if (several && roll(2)) say("abort", bus.abort_transaction(owner));
                    if (bus.in_transaction()) (void)bus.end_transaction();
                }
                break;
            default:
                if (ids.size() > 60) say("delete", bus.execute(owner, bus.revision(), DeleteEntity{ids[roll(8)]}));
                else batch(roll(2) ? 1 : 6);
            }
    }
}
