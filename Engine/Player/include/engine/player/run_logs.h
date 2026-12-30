#pragma once
// What acceptance runs read from a game as it plays, the same from the editor's Play and from the player (Milestone 7,
// D6): the game's state as text (--game-log) and its timings (--perf-log). Measured where it runs, never estimated.
#include <engine/assets/asset_types.h>
#include <engine/gameplay/game.h>
#include <engine/renderer/DesktopRenderer.hpp> // RendererStats only: no Filament here.
#include <engine/runtime/frame_timing.h>
#include <engine/runtime/game_content.h>
#include <engine/runtime/play_session.h>
#include <engine/scene/Scene.hpp>
#include <engine/scripting/script_runtime.h>
#include <engine/scripting/script_types.h>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::player {

// The game's part of a --game-log line: " phase=... score=..." to " event=... event_age=...", with the targets standing.
void write_game_fields(std::ostream &, const Scene &, const gameplay::Game &);
// " scripts=N script_errors=N" and where each scripted entity is.
void write_script_fields(std::ostream &, const Scene &, const std::vector<EntityId> &scripted, std::uint64_t errors);
// A script error as a --game-log line of its own, without the newline (Milestone 10): "script_error=<file>:<line>:
// <message>", "-" for a file not known and 0 for a line not known, the message's line breaks as spaces, and the text
// after "script_error=" at most max_script_error_text bytes. Readers that look for "state=" or "screen=" lines skip it.
inline constexpr std::size_t max_script_error_text = 300;
std::string script_error_line(const scripting::ScriptError &);
// The errors not written yet, each on its own line after the state line. `recent` holds the newest of `total` errors
// so far (all of them, or the last few a capped list keeps); `written` is how many of the total are written already,
// kept by the caller between calls, and becomes `total`. A total below `written` is a new run counting from 0 again.
void write_script_errors(std::ostream &, std::span<const scripting::ScriptError> recent, std::uint64_t total, std::uint64_t &written);
// A "bodies name=x,y,z ..." line: where each body physics moves is.
void write_bodies(std::ostream &, const Scene &);
// " scene=levels/two.scene": the scene being played (Milestone 7, D7), spaces as '_', "-" for one with no name.
void write_scene_field(std::ostream &, std::string_view scene);

// What each script cost (Milestone 13), the perf log's last lines when a run recorded it: "script_costs_<name> <value>" for
// the ticks as a whole, then "script_cost <field>=<value>... script=<name>" for the callbacks that took the longest, at
// most max_script_cost_lines, and "script_instance_cost ..." for the instances (docs/PLAYER.md). `scene` as the costs'
// run names it, `memory` in bytes. Nothing when they were not recorded.
inline constexpr std::size_t max_script_cost_lines = 20;
void write_script_costs(std::ostream &, std::string_view scene, const scripting::ScriptCosts &, const scripting::RuntimeLimits &, std::size_t memory);

// What a game's assets take (Milestone 14, slice 0): on the GPU as the renderer counts it, and decoded in main memory.
struct MemoryCount {
    renderer::RendererStats gpu;
    assets::HeldBytes assets;
    std::vector<std::pair<std::string, std::size_t>> largest; // The assets that take the most on the GPU, by path.
};
inline constexpr std::size_t max_largest_assets = 10;
// `largest`: DesktopRenderer::largest_assets.
MemoryCount count_memory(const renderer::RendererStats &, std::span<const renderer::AssetBytes> largest, const runtime::GameContent &);
// "GPU 120.5 MiB: textures 100.0, meshes 3.1, targets 9.0, other 8.4; decoded assets 77.2 MiB".
std::string memory_text(const MemoryCount &);
// "largest: 21.3 MiB textures/a.png, 5.0 MiB models/b.glb"; empty when there are none.
std::string largest_text(const MemoryCount &);
// What the interactions cost since `before`, for the phone's log (Milestone 14, slice 8a): "interactions: 0.041 ms a tick, their clips
// and hands 0.012; 3 of 600 ticks over 1 ms; the longest since the start 1.52 and 0.31 ms". Empty when no tick had interactive objects.
std::string interactions_text(const runtime::SimulationTiming &now, const runtime::SimulationTiming &before);
// The perf log's lines: gpu_texture_bytes, gpu_mesh_bytes, gpu_target_bytes, gpu_other_bytes, decoded_asset_bytes,
// texture_formats, and largest_asset <bytes> <path>, one a line.
void write_memory(std::ostream &, const MemoryCount &, const renderer::TextureFormats &);

// What a person saw while a game loaded (Milestone 14, slice 6c): the pictures of the loading screen and the first few of the
// game after it, and how long each stood until the next.
class LoadingLog {
public:
    // The program's start: the first picture is counted from it.
    explicit LoadingLog(std::chrono::steady_clock::time_point started) : started_(started) {}
    // Every picture shown. `loading`: PlayerGame::loading() as it was drawn. Loading that begins again counts on.
    void drawn(bool loading, std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    // The first load's pictures are all counted: the game has drawn `after` of its own.
    bool complete() const { return after_ >= after; }
    // Of the first load, for a phone's log: "First picture after 310 ms; the game's after 2900 ms; 80 pictures while loading, the
    // longest 61 ms, 0 over 100 ms, 0 over 500 ms".
    std::string text() const;
    // The perf log's lines: loading_first_picture_ms, loading_game_picture_ms, loading_pictures, loading_longest_ms,
    // loading_over_100ms, loading_over_500ms, and loading_picture_ms with every time, in order. Nothing when nothing loaded in steps.
    void write(std::ostream &) const;
    static constexpr std::size_t after = 10; // The game's own first pictures, which are the last to stall.
    double longest_ms() const;

private:
    double ms(std::chrono::steady_clock::time_point at) const { return std::chrono::duration<double, std::milli>(at - started_).count(); }
    std::size_t over(float limit) const;
    std::chrono::steady_clock::time_point started_, last_{};
    double first_ = 0, game_ = 0;
    std::vector<float> stood_; // How long each picture stood until the next.
    std::size_t after_ = 0;
};

// Frame, physics and render timings over a run.
struct PerformanceLog {
    std::chrono::nanoseconds startup{0};
    std::vector<float> frame_ms;
    double render_ms_total = 0, gpu_ms_total = 0, update_ms_total = 0, build_ms_total = 0;
    std::uint64_t frames = 0, loops = 0, gpu_samples = 0;
    std::chrono::steady_clock::time_point last_drawn{};
    renderer::RendererStats last;
    int bodies = 0;
    // What the drawn frames held: particles drawn, skinned objects and animators running.
    double particles_total = 0;
    std::size_t particles_peak = 0, skinned_peak = 0, posed_peak = 0, animators_peak = 0;
    // Early hand-overs to Filament's command stream (RendererStats::stream_flushes): the most in one frame, and in all.
    std::size_t stream_flushes_peak = 0, stream_flushes_total = 0;
    // Milestone 12, slice 2b: the most renderables in the scene, and over the drawn frames, the placements of instance
    // sets drawn for the camera and into shadow maps, and the draws they took before Filament's own culling.
    std::size_t renderables_peak = 0, instance_renderables_peak = 0;
    double instances_drawn_total = 0, instances_casting_total = 0, instance_draws_total = 0;
    // Milestone 12, slice 3: triangles over the drawn frames, as RendererStats counts them, and in full detail.
    double object_triangles_total = 0, instance_triangles_total = 0, instance_shadow_triangles_total = 0;
    double object_triangles_full_total = 0, instance_triangles_full_total = 0, instance_shadow_triangles_full_total = 0;
    // Frames over 100 ms, a hitch anyone would see, and when the first 16 of them ended, in seconds since the log began.
    std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();
    std::size_t slow_frames = 0;
    std::vector<double> slow_at_s;
    // Where the slowest frame's time went: the loops since the frame before it, which may be several when Filament skips.
    std::chrono::nanoseconds pending_update{0}, pending_build{0}, pending_render{0}, pending_scripts{0};
    float slowest = 0;
    double slowest_update_ms = 0, slowest_build_ms = 0, slowest_render_ms = 0;
    // Each drawn frame's CPU time, every loop since the frame before it (update, UI and snapshot, render call), and the
    // part of it scripts took.
    std::vector<float> cpu_frame_ms, script_frame_ms;
    // The same counted frames' CPU time by part (Milestone 12, slice 0): unlike the totals above, these leave out the
    // start of Play, so they add up to the CPU frame.
    double counted_update_ms = 0, counted_build_ms = 0, counted_render_ms = 0;
    // A timed run's start of Play (Milestone 12, slice 0): how long starting the run took, set by the host with a fresh
    // log; then, from the moment the log began, the first frame drawn and the one the frame times count from.
    static constexpr std::uint64_t uncounted_frames = 11;
    std::optional<std::chrono::nanoseconds> play_start;
    double first_frame_ms = 0, counted_from_ms = 0;
    // Filament may skip a frame when the GPU is behind, so only frames it drew count. `update` is the update this loop
    // (ticks, particles, animation), `scripts` the part of it running scripts, `build` the UI and the frame snapshot,
    // `took` the render call.
    void rendered(bool drawn, std::chrono::nanoseconds took, std::chrono::nanoseconds update, std::chrono::nanoseconds scripts,
                  std::chrono::nanoseconds build, const renderer::RendererStats &stats, int body_count, std::size_t animators);
    // A turn of the loop with the loading screen, or before it, drawn or not (Milestone 14, slice 6c). It is no frame of the game:
    // LoadingLog has those. Of the first load nothing is counted, and the log begins after it; a scene loaded later is part of
    // the one long frame it takes, as when it was loaded in one go.
    void loading(std::chrono::nanoseconds took, std::chrono::nanoseconds update, std::chrono::nanoseconds build);
    // False when the file could not be written (its folder does not exist, say).
    // `built` is where building the run's frames went, left out when null.
    bool write(const std::filesystem::path &path, const runtime::SimulationTiming &timing, std::size_t script_instances, const runtime::FrameTiming *built = nullptr);
};

} // namespace engine::player
