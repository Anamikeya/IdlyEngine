// Scratch: SelectionSet (header-only) and Scene lookups at district sizes.
#include <engine/commands/CommandBus.hpp>
#include <engine/editor/Selection.hpp>
#include <chrono>
#include <cstdio>
using namespace engine;
using clk = std::chrono::steady_clock;
static double ms(clk::time_point a) { return std::chrono::duration<double, std::milli>(clk::now() - a).count(); }
int main() {
    std::printf("N,select_all_set_ms,hier_contains_1sel_ms,hier_contains_allsel_ms,inspect_each_ms,local_transform_each_ms,world_transform_each_ms,parent_of_each_ms\n");
    for (int n : {1000, 5000, 10000, 20000}) {
        Scene scene; commands::CommandBus bus(scene); commands::Context ctx{"b", 3};
        std::vector<commands::Command> batch;
        for (int i = 0; i < n; ++i) {
            Components c; MeshComponent m; m.mesh_asset = AssetRef{0x1000 + std::uint64_t(i % 200), "Models/district/piece_" + std::to_string(i % 200) + ".glb"}; c.mesh = m;
            ColliderComponent k; c.colliders.push_back(k); RigidBodyComponent b; b.kind = BodyKind::Static; c.body = b;
            batch.emplace_back(commands::CreateEntity{"P" + std::to_string(i), Transform{}, 0, 0, c});
            if (batch.size() == 256 || i == n - 1) { (void)bus.execute(ctx, bus.revision(), std::span<const commands::Command>(batch)); batch.clear(); }
        }
        std::vector<EntityId> ids; for (const auto &e : scene.snapshot().entities) ids.push_back(e.id);
        editor::SelectionSet sel;
        auto t = clk::now(); sel.set(std::span<const EntityId>(ids)); const double set_all = ms(t);
        editor::SelectionSet one; one.set(ids[0]);
        std::size_t hits = 0;
        t = clk::now(); for (auto id : ids) hits += one.contains(id); const double c1 = ms(t);
        t = clk::now(); for (auto id : ids) hits += sel.contains(id); const double call = ms(t);
        t = clk::now(); for (auto id : ids) hits += scene.inspect(id)->name.size(); const double insp = ms(t);
        t = clk::now(); for (auto id : ids) hits += scene.local_transform(id).has_value(); const double lt = ms(t);
        t = clk::now(); for (auto id : ids) hits += scene.world_transform(id).has_value(); const double wt = ms(t);
        t = clk::now(); for (auto id : ids) hits += scene.parent_of(id).has_value(); const double po = ms(t);
        std::printf("%d,%.2f,%.3f,%.2f,%.3f,%.3f,%.3f,%.3f  (%zu)\n", n, set_all, c1, call, insp, lt, wt, po, hits);
    }
}
