// Milestone 12, slice 2a. instance_costs <scene>...: each scene read, written and compared with its own bytes, then what an
// edit of a full set costs: time, and what the undo history holds afterwards. Built by check_instances.py.
#include <engine/commands/CommandBus.hpp>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <windows.h>
#include <psapi.h>
using namespace engine;
using namespace engine::commands;
const Context owner{"check", 3};
template <class F> double ms(F &&f) {
    const auto start = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}
double median(std::vector<double> v) {
    std::ranges::sort(v);
    return v[v.size() / 2];
}
double private_mb() {
    PROCESS_MEMORY_COUNTERS_EX m{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&m), sizeof m);
    return double(m.PrivateUsage) / 1048576;
}
void need(bool ok, const char *what) {
    if (!ok) {
        std::printf("FAILED: %s\n", what);
        std::exit(1);
    }
}
int main(int count, char **arguments) {
    for (int i = 1; i < count; ++i) {
        std::ifstream file(arguments[i], std::ios::binary);
        std::stringstream text;
        text << file.rdbuf();
        std::vector<double> reads, writes, commits;
        std::size_t entities = 0, instances = 0;
        for (int pass = 0; pass < 5; ++pass) {
            std::istringstream in(text.str());
            Result<SceneSnapshot> read = fail(ErrorCode::ParseError, "");
            reads.push_back(ms([&] { read = read_scene(in); }));
            need(bool(read), read ? "" : read.error().message.c_str());
            std::ostringstream first, second;
            writes.push_back(ms([&] { need(bool(write_scene(first, read.value())), "write"); }));
            std::istringstream again(first.str());
            const auto back = read_scene(again);
            need(back && back.value() == read.value(), "what is read back is the scene");
            need(bool(write_scene(second, back.value())) && first.str() == second.str(), "written twice, the same bytes");
            Scene scene;
            CommandBus bus(scene);
            commits.push_back(ms([&] { need(bool(bus.execute(owner, 0, ReplaceScene{read.value()})), "commit"); }));
            need(scene.snapshot() == read.value(), "the scene holds what the file does");
            entities = scene.size();
            instances = scene.instance_count();
        }
        std::printf("%zu entities, %zu instances, %.1f MB: round trip exact; read %.1f ms, check and commit %.1f, write %.1f (medians of 5)\n", entities, instances,
                    double(text.str().size()) / 1048576, median(reads), median(commits), median(writes));
    }
    Scene scene;
    CommandBus bus(scene, 2000);
    std::vector<Transform> row(max_instances_per_set);
    for (std::size_t i = 0; i < row.size(); ++i)
        row[i].position.x = double(i);
    Components c;
    c.mesh = MeshComponent{};
    c.instances = InstancesComponent{InstanceCollision::None, true, InstanceList(row)};
    need(bool(bus.execute(owner, bus.revision(), CreateEntity{"Set", {}, 0, 0, c})), "create");
    c = {};
    std::printf("one set of %zu instances (%.1f MB as a list of transforms); medians and most of 200 single steps, each its own undo step:\n", row.size(), double(row.size() * sizeof(Transform)) / 1048576);
    const auto run = [&](const char *what, auto &&make) {
        const auto start = scene.snapshot();
        const double before = private_mb();
        std::vector<double> edit, undo, redo;
        for (int i = 0; i < 200; ++i) {
            const Command command = make(std::uint32_t(i));
            edit.push_back(ms([&] { need(bool(bus.execute(owner, bus.revision(), command)), what); }));
        }
        const double held = private_mb() - before;
        const auto end = scene.snapshot();
        for (int i = 0; i < 200; ++i)
            undo.push_back(ms([&] { need(bool(bus.undo(owner, bus.revision())), "undo"); }));
        need(scene.snapshot() == start, "undo gives the scene before");
        for (int i = 0; i < 200; ++i)
            redo.push_back(ms([&] { need(bool(bus.redo(owner, bus.revision())), "redo"); }));
        need(scene.snapshot() == end, "redo gives the scene after");
        std::printf("  %-10s edit %.3f ms (most %.3f), undo %.3f, redo %.3f; the process holds %.1f MB more after the 200 (%zu steps kept)\n", what, median(edit), std::ranges::max(edit),
                    median(undo), median(redo), held, bus.undo_size());
    };
    run("change", [&](std::uint32_t i) -> Command { return SetInstanceTransforms{1, {i * 300 % 60000}, {Transform{{-1, double(i), 0}, {}, {1, 1, 1}}}}; });
    run("remove", [&](std::uint32_t i) -> Command { return RemoveInstances{1, {i * 300 % 60000}}; });
    run("add", [&](std::uint32_t i) -> Command { return AddInstances{1, {Transform{{double(i), 0, 0}, {}, {1, 1, 1}}}}; });
    run("move set", [&](std::uint32_t i) -> Command { return SetTransform{1, Transform{{double(i + 1), 0, 0}, {}, {1, 1, 1}}}; });
    std::vector<std::uint32_t> every(scene.instance_count());
    for (std::size_t i = 0; i < every.size(); ++i)
        every[i] = std::uint32_t(i);
    row.resize(every.size());
    const double all = ms([&] { need(bool(bus.execute(owner, bus.revision(), SetInstanceTransforms{1, every, row})), "all"); });
    std::printf("  all %zu changed at once: %.1f ms, undo %.3f ms\n", every.size(), all, ms([&] { need(bool(bus.undo(owner, bus.revision())), "undo all"); }));
    // What a tick publishes: 2,000 entities moved by a bus without history, in a scene without a set and beside this one.
    const auto tick = [&](Scene &of) {
        CommandBus making(of), ticks(of, 0);
        CreateEntities many;
        for (int i = 0; i < 2000; ++i)
            many.entities.push_back(CreateEntity{"Mover"});
        const auto made = making.execute(owner, making.revision(), many);
        need(bool(made), "movers");
        std::vector<double> times;
        for (int i = 1; i <= 300; ++i) {
            std::vector<Command> moves;
            for (const auto id : made.value().created)
                moves.push_back(SetTransform{id, Transform{{double(i), 0, 0}, {}, {1, 1, 1}}});
            times.push_back(ms([&] {
                for (std::size_t at = 0; at < moves.size(); at += CommandBus::max_transaction)
                    need(bool(ticks.execute(owner, ticks.revision(), std::span(moves).subspan(at, std::min(CommandBus::max_transaction, moves.size() - at)))), "tick");
            }));
        }
        return median(times);
    };
    Scene plain;
    const double without = tick(plain), beside = tick(scene), again = tick(plain);
    std::printf("2000 entities moved in one tick, medians of 300: %.3f and %.3f ms in a scene without a set, %.3f beside the set of 65536\n", without, again, beside);
}
