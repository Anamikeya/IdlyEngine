// Scratch: where a headless district tick goes. Links the built Release libraries; not part of the repo build.
#include <engine/runtime/play_session.h>
#include <engine/runtime/frame_parts.h>
#include <engine/runtime/game_content.h>
#include <engine/renderer/RenderSnapshot.hpp>
#include <chrono>
#include <cstdio>
#include <fstream>
using namespace engine;
using clk = std::chrono::steady_clock;
static double ms(clk::time_point a) { return std::chrono::duration<double, std::milli>(clk::now() - a).count(); }
int main(int argc, char **argv) {
    std::printf("pieces,read_ms,start_ms,tick_ms,physics_sync_ms,snapshot_ms,scene_parts_ms,extract_ms,objects\n");
    for (int a = 1; a < argc; ++a) {
        const std::string project = argv[a];
        runtime::GameContent content;
        (void)content.open(project + "/Assets");
        auto t = clk::now();
        std::ifstream in(project + "/district.scene", std::ios::binary);
        auto snapshot = read_scene(in);
        const double read = ms(t);
        if (!snapshot) { std::printf("read failed %s\n", snapshot.error().message.c_str()); return 1; }
        t = clk::now();
        auto run = runtime::PlaySession::start(snapshot.value(), content);
        const double start = ms(t);
        if (!run) { std::printf("start failed %s\n", run.error().message.c_str()); return 1; }
        auto &r = *run.value();
        constexpr int ticks = 120;
        double tick = 0, sync = 0, snap = 0, parts_ms = 0, extract = 0; std::size_t objects = 0;
        for (int i = 0; i < ticks; ++i) {
            t = clk::now(); r.update(runtime::PlaySession::fixed_step); tick += ms(t);
            t = clk::now(); (void)r.physics().sync(r.scene()); sync += ms(t);
            t = clk::now(); const auto entities = r.scene().snapshot().entities; snap += ms(t);
            runtime::ScenePartsOptions options;
            options.world = [&r](EntityId id) { return r.drawn_world(id); };
            t = clk::now(); auto parts = runtime::scene_parts(r.frame_view(), entities, options, [](const std::string &) {}); parts_ms += ms(t);
            renderer::PerspectiveCamera lens; lens.aspect_ratio = 16.0 / 9;
            t = clk::now();
            auto frame = renderer::extract_frame(r.scene(), {1, r.bus().revision(), std::uint64_t(i + 1)}, lens, *r.scene().world_transform(2), parts.meshes, parts.lights, parts.environment, false, 1);
            extract += ms(t);
            if (!frame) { std::printf("extract failed %s\n", frame.error().message.c_str()); return 1; }
            objects = frame.value()->objects.size();
        }
        std::printf("%s,%.1f,%.1f,%.3f,%.3f,%.3f,%.3f,%.3f,%zu\n", project.c_str() + project.rfind('_') + 1, read, start, tick / ticks, sync / ticks, snap / ticks, parts_ms / ticks, extract / ticks, objects);
        std::fflush(stdout);
    }
}
