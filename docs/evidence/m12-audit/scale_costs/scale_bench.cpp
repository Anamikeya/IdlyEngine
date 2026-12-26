// Scratch benchmark for the M12 scale-cost audit. Links engine_core.lib as built (Release). Not part of the repo build.
#include <engine/commands/CommandBus.hpp>
#include <chrono>
#include <cstdio>
#include <sstream>
#include <vector>
#include <cstdlib>
using namespace engine;
using namespace engine::commands;
using clk = std::chrono::steady_clock;
static double ms(clk::time_point a) { return std::chrono::duration<double, std::milli>(clk::now() - a).count(); }

static Components piece(int i) {
    Components c;
    MeshComponent m;
    m.mesh_asset = AssetRef{0x1000 + std::uint64_t(i % 200), "Models/district/piece_" + std::to_string(i % 200) + ".glb"};
    m.material = AssetRef{0x9000 + std::uint64_t(i % 20), "Materials/district_" + std::to_string(i % 20) + ".material"};
    c.mesh = m;
    RigidBodyComponent b; b.kind = BodyKind::Static; c.body = b;
    ColliderComponent k; k.half_extents = {double(2 + i % 7), double(3 + i % 11), double(2 + i % 5)};
    c.colliders.push_back(k);
    return c;
}

int main(int argc, char **argv) {
    std::printf("sizeof(EntityRecord)=%zu sizeof(Components)=%zu sizeof(MeshComponent)=%zu sizeof(EnvironmentComponent)=%zu\n",
                sizeof(EntityRecord), sizeof(Components), sizeof(MeshComponent), sizeof(EnvironmentComponent));
    std::vector<int> sizes{1000, 5000, 10000, 20000};
    if (argc > 1) { sizes.clear(); for (int i = 1; i < argc; ++i) sizes.push_back(std::atoi(argv[i])); }
    std::printf("N,fill_ms,fill_batches,snapshot_ms,dirty_ms,move_hist_ms,move_tx_ms,setmesh_ms,create1_ms,delete1_ms,undo_move_ms,write_ms,bytes,read_ms,replace_ms,abort_tx_ms\n");
    for (int n : sizes) {
        Scene scene;
        CommandBus bus(scene);
        Context ctx{"bench", 3};
        // A grid of pieces, as an import would make them: batches of 256 creates.
        auto t = clk::now();
        std::vector<Command> batch; int batches = 0;
        for (int i = 0; i < n; ++i) {
            Transform tr; tr.position = {double(i % 141) * 2.1, 0, double(i / 141) * 2.1};
            batch.emplace_back(CreateEntity{"Piece_" + std::to_string(i), tr, 0, 0, piece(i)});
            if (batch.size() == CommandBus::max_transaction || i == n - 1) {
                if (!bus.execute(ctx, bus.revision(), std::span<const Command>(batch), "Fill")) { std::puts("fill failed"); return 1; }
                batch.clear(); ++batches;
            }
        }
        const double fill = ms(t);
        double fill_tx = -1;
        if (std::getenv("BENCH_TX")) {
            // The same fill as one transaction (one undo step, as an import must be).
            Scene s2; CommandBus b2(s2); std::vector<Command> b; (void)b2.begin_transaction("Import");
            auto t2 = clk::now();
            for (int i = 0; i < n; ++i) {
                Transform tr; tr.position = {double(i % 141) * 2.1, 0, double(i / 141) * 2.1};
                b.emplace_back(CreateEntity{"Piece_" + std::to_string(i), tr, 0, 0, piece(i)});
                if (b.size() == CommandBus::max_transaction || i == n - 1) { (void)b2.execute(ctx, b2.revision(), std::span<const Command>(b), "Fill"); b.clear(); }
            }
            (void)b2.end_transaction();
            fill_tx = ms(t2);
            std::printf("N=%d fill inside one transaction: %.2f ms, undo steps %zu\n", n, fill_tx, b2.undo_size());
        }
        // Whole snapshot, as frame(), dirty(), save and many editor helpers take it.
        t = clk::now(); auto clean = scene.snapshot().entities; const double snap = ms(t);
        // dirty(): a fresh snapshot compared with the clean copy.
        t = clk::now(); volatile bool dirty = scene.snapshot().entities != clean; (void)dirty; const double dirt = ms(t);
        const EntityId first = clean.front().id, mid = clean[clean.size() / 2].id;
        // One move with history (a nudge, outside a transaction).
        Transform moved = clean.front().transform; moved.position.y += 1;
        t = clk::now(); (void)bus.execute(ctx, bus.revision(), SetTransform{first, moved}); const double move = ms(t);
        // Twenty moves inside one transaction (a live drag), average.
        (void)bus.begin_transaction("Move");
        t = clk::now();
        for (int i = 0; i < 20; ++i) { moved.position.x += 0.1; (void)bus.execute(ctx, bus.revision(), SetTransform{first, moved}); }
        const double move_tx = ms(t) / 20;
        (void)bus.end_transaction();
        auto mesh = clean[1].components.mesh; mesh->roughness = 0.3;
        t = clk::now(); (void)bus.execute(ctx, bus.revision(), SetMesh{clean[1].id, mesh}); const double setmesh = ms(t);
        t = clk::now(); auto created = bus.execute(ctx, bus.revision(), CreateEntity{"One", Transform{}, 0, 0, piece(1)}); const double create1 = ms(t);
        t = clk::now(); (void)bus.execute(ctx, bus.revision(), DeleteEntity{mid}); const double delete1 = ms(t);
        (void)bus.execute(ctx, bus.revision(), SetTransform{first, clean.front().transform});
        t = clk::now(); auto undone = bus.undo(ctx, bus.revision()); const double undo_move = ms(t);
        if (!undone) std::puts("undo failed");
        // Save and load through the text format.
        auto snapshot = scene.snapshot();
        std::ostringstream out;
        t = clk::now(); (void)write_scene(out, snapshot); const double write = ms(t);
        const std::string text = out.str();
        std::istringstream in(text);
        t = clk::now(); auto read = read_scene(in); const double readt = ms(t);
        if (!read) { std::printf("read failed: %s\n", read.error().message.c_str()); return 1; }
        // Load into a session: ReplaceScene through the bus.
        t = clk::now(); auto replaced = bus.execute(ctx, bus.revision(), ReplaceScene{std::move(read.value())}, "Load Scene"); const double replace = ms(t);
        if (!replaced) std::puts("replace failed");
        // A drag cancelled with Esc: abort_transaction restores through a whole commit.
        (void)bus.begin_transaction("Move");
        moved.position.z += 3; (void)bus.execute(ctx, bus.revision(), SetTransform{first, moved});
        t = clk::now(); (void)bus.abort_transaction(ctx); const double abort_tx = ms(t);
        std::printf("%d,%.2f,%d,%.3f,%.3f,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f,%.2f,%zu,%.2f,%.2f,%.3f\n", n, fill, batches, snap, dirt, move, move_tx, setmesh,
                    create1, delete1, undo_move, write, text.size(), readt, replace, abort_tx);
        std::fflush(stdout);
    }
    return 0;
}
