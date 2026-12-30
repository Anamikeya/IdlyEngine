#include <engine/player/run_logs.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <string>

namespace engine::player {

void write_game_fields(std::ostream &out, const Scene &scene, const gameplay::Game &game) {
    const auto hud = game.hud();
    out << " phase=" << gameplay::to_string(hud.phase) << " score=" << hud.score << " targets=" << hud.targets_remaining << " time=" << hud.time_remaining
        << " ammo=" << hud.ammo << " reserve=" << hud.reserve << " reloading=" << (hud.reloading ? 1 : 0) << " grounded=" << (game.grounded() ? 1 : 0) << " shots=" << game.shots().size();
    if (const auto w = scene.world_transform(game.camera())) out << " eye=" << w->matrix[12] << ',' << w->matrix[13] << ',' << w->matrix[14];
    const auto counters = game.counters();
    out << " flinches=" << counters.flinches << " fallen=" << counters.ragdolls << " footsteps=" << counters.footsteps << " shards=" << counters.shards
        << " dust=" << counters.dust << " flashes=" << counters.muzzle_flashes;
    // Targets still standing, at the middle of their first collider: an enemy's chest, not its feet.
    for (const auto id : game.standing_targets()) {
        const auto record = scene.inspect(id);
        const auto w = scene.world_transform(id);
        if (!record || !w) continue;
        std::string name = record->name;
        std::ranges::replace(name, ' ', '_');
        const auto c = record->components.colliders.empty() ? Vec3{} : record->components.colliders.front().center;
        const auto &m = w->matrix;
        out << " t:" << name << '=' << m[0] * c.x + m[4] * c.y + m[8] * c.z + m[12] << ',' << m[1] * c.x + m[5] * c.y + m[9] * c.z + m[13] << ','
            << m[2] * c.x + m[6] * c.y + m[10] * c.z + m[14];
    }
    // The HUD's latest message, with underscores for spaces.
    std::string event = hud.last_event;
    std::ranges::replace(event, ' ', '_');
    out << " event=" << (event.empty() ? "-" : event) << " event_age=" << hud.last_event_age;
}

void write_script_fields(std::ostream &out, const Scene &scene, const std::vector<EntityId> &scripted, std::uint64_t errors) {
    out << " scripts=" << scripted.size() << " script_errors=" << errors;
    for (const auto id : scripted) {
        const auto record = scene.inspect(id);
        const auto w = scene.world_transform(id);
        if (!record || !w) continue;
        std::string name = record->name;
        std::ranges::replace(name, ' ', '_');
        out << " s:" << name << '=' << w->matrix[12] << ',' << w->matrix[13] << ',' << w->matrix[14];
    }
}

std::string script_error_line(const scripting::ScriptError &error) {
    std::string text = error.script.empty() ? std::string("-") : error.script;
    text += ':' + std::to_string(error.line > 0 ? error.line : 0) + ": " + error.message;
    for (char &c : text)
        if (c == '\n' || c == '\r') c = ' ';
    if (text.size() > max_script_error_text) {
        // Cut before a UTF-8 character that would not fit whole, never inside it.
        std::size_t end = max_script_error_text;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
        text.resize(end);
    }
    return "script_error=" + text;
}

void write_script_errors(std::ostream &out, std::span<const scripting::ScriptError> recent, std::uint64_t total, std::uint64_t &written) {
    if (total < written) written = 0;
    // The newest `count` of recent are errors first .. total - 1 of the total.
    const std::uint64_t count = std::min<std::uint64_t>(total, recent.size()), first = total - count;
    const std::size_t base = recent.size() - std::size_t(count);
    for (std::uint64_t i = std::max(first, written); i < total; ++i) out << script_error_line(recent[base + std::size_t(i - first)]) << '\n';
    written = total;
}

void write_bodies(std::ostream &out, const Scene &scene) {
    out << "bodies";
    for (const auto &e : scene.snapshot().entities)
        if (e.components.body && e.components.body->kind == BodyKind::Dynamic) {
            std::string name = e.name;
            std::ranges::replace(name, ' ', '_');
            const auto &p = e.transform.position;
            out << ' ' << name << '=' << p.x << ',' << p.y << ',' << p.z;
        }
    out << '\n';
}

namespace {
std::string mib(std::size_t bytes) {
    char text[32];
    std::snprintf(text, sizeof text, "%.1f", double(bytes) / (1024.0 * 1024.0));
    return text;
}
} // namespace

MemoryCount count_memory(const renderer::RendererStats &gpu, std::span<const renderer::AssetBytes> largest, const runtime::GameContent &content) {
    MemoryCount count{gpu, content.held_bytes(), {}};
    for (const auto &asset : largest) count.largest.emplace_back(content.asset_path(asset.id), asset.bytes);
    return count;
}

std::string memory_text(const MemoryCount &m) {
    return "GPU " + mib(m.gpu.gpu_bytes()) + " MiB: textures " + mib(m.gpu.texture_bytes) + ", meshes " + mib(m.gpu.mesh_bytes) + ", targets " + mib(m.gpu.target_bytes) + ", other " +
           mib(m.gpu.other_bytes) + "; decoded assets " + mib(m.assets.total()) + " MiB";
}

std::string largest_text(const MemoryCount &m) {
    std::string text;
    for (const auto &[path, bytes] : m.largest) text += (text.empty() ? "largest: " : ", ") + mib(bytes) + " MiB " + path;
    return text;
}

std::string interactions_text(const runtime::SimulationTiming &now, const runtime::SimulationTiming &before) {
    const auto took = now.since(before);
    if (!took.ticks || took.interactions.count() <= 0) return {};
    const auto ms = [](std::chrono::nanoseconds t) { return std::chrono::duration<double, std::milli>(t).count(); };
    char line[224];
    std::snprintf(line, sizeof line, "interactions: %.3f ms a tick, their clips and hands %.3f; %llu of %llu ticks over 1 ms; the longest since the start %.2f and %.2f ms",
                  ms(took.interactions) / double(took.ticks), ms(took.interaction_figures) / double(took.ticks), static_cast<unsigned long long>(took.interactions_over_phone),
                  static_cast<unsigned long long>(took.ticks), ms(now.interactions_max), ms(now.interaction_figures_max));
    return line;
}

void write_memory(std::ostream &out, const MemoryCount &m, const renderer::TextureFormats &formats) {
    out << "gpu_texture_bytes " << m.gpu.texture_bytes << "\ngpu_mesh_bytes " << m.gpu.mesh_bytes << "\ngpu_target_bytes " << m.gpu.target_bytes << "\ngpu_other_bytes " << m.gpu.other_bytes
        << "\ndecoded_asset_bytes " << m.assets.total() << "\ntexture_formats " << renderer::describe(formats) << '\n';
    for (const auto &[path, bytes] : m.largest) out << "largest_asset " << bytes << ' ' << path << '\n';
}

void LoadingLog::drawn(bool loading, std::chrono::steady_clock::time_point now) {
    const bool first = last_ == std::chrono::steady_clock::time_point{};
    if (first ? !loading : complete()) return; // Loaded at once, or all counted.
    if (first) first_ = ms(now);
    else stood_.push_back(std::chrono::duration<float, std::milli>(now - last_).count());
    if (!loading && ++after_ == 1) game_ = ms(now);
    last_ = now;
}
std::size_t LoadingLog::over(float limit) const { return std::size_t(std::ranges::count_if(stood_, [&](float ms) { return ms > limit; })); }
double LoadingLog::longest_ms() const { return stood_.empty() ? 0.0 : double(*std::ranges::max_element(stood_)); }
std::string LoadingLog::text() const {
    const auto whole = [](double ms) { return std::to_string(std::llround(ms)) + " ms"; };
    return "First picture after " + whole(first_) + "; the game's after " + whole(game_) + "; " + std::to_string(stood_.size() + 1 - after_) + " pictures while loading, the longest " +
           whole(longest_ms()) + ", " + std::to_string(over(100)) + " over 100 ms, " + std::to_string(over(500)) + " over 500 ms";
}
void LoadingLog::write(std::ostream &out) const {
    if (stood_.empty()) return;
    out << "loading_first_picture_ms " << first_ << "\nloading_game_picture_ms " << game_ << "\nloading_pictures " << stood_.size() + 1 - after_ << "\nloading_longest_ms " << longest_ms()
        << "\nloading_over_100ms " << over(100) << "\nloading_over_500ms " << over(500) << "\nloading_picture_ms";
    for (const float ms : stood_) out << ' ' << ms;
    out << '\n';
}

void PerformanceLog::rendered(bool drawn, std::chrono::nanoseconds took, std::chrono::nanoseconds update, std::chrono::nanoseconds scripts,
                              std::chrono::nanoseconds build, const renderer::RendererStats &stats, int body_count, std::size_t animators) {
    ++loops;
    update_ms_total += std::chrono::duration<double, std::milli>(update).count();
    build_ms_total += std::chrono::duration<double, std::milli>(build).count();
    pending_update += update; pending_build += build; pending_render += took; pending_scripts += scripts;
    if (!drawn) return;
    const auto now = std::chrono::steady_clock::now();
    ++frames;
    if (frames == 1) first_frame_ms = std::chrono::duration<double, std::milli>(now - began).count();
    if (frames == uncounted_frames) counted_from_ms = std::chrono::duration<double, std::milli>(now - began).count();
    if (frames > uncounted_frames) { // Skips start-up frames.
        const float frame = std::chrono::duration<float, std::milli>(now - last_drawn).count();
        frame_ms.push_back(frame);
        cpu_frame_ms.push_back(std::chrono::duration<float, std::milli>(pending_update + pending_build + pending_render).count());
        script_frame_ms.push_back(std::chrono::duration<float, std::milli>(pending_scripts).count());
        counted_update_ms += std::chrono::duration<double, std::milli>(pending_update).count();
        counted_build_ms += std::chrono::duration<double, std::milli>(pending_build).count();
        counted_render_ms += std::chrono::duration<double, std::milli>(pending_render).count();
        if (frame > 100 && ++slow_frames <= 16) slow_at_s.push_back(std::chrono::duration<double>(now - began).count());
        if (frame > slowest) {
            const auto ms = [](std::chrono::nanoseconds t) { return std::chrono::duration<double, std::milli>(t).count(); };
            slowest = frame; slowest_update_ms = ms(pending_update); slowest_build_ms = ms(pending_build); slowest_render_ms = ms(pending_render);
        }
    }
    pending_update = pending_build = pending_render = pending_scripts = std::chrono::nanoseconds{0};
    last_drawn = now;
    render_ms_total += std::chrono::duration<double, std::milli>(took).count();
    if (stats.gpu_frame_ms > 0) { gpu_ms_total += stats.gpu_frame_ms; ++gpu_samples; }
    particles_total += double(stats.particles);
    particles_peak = std::max(particles_peak, stats.particles);
    skinned_peak = std::max(skinned_peak, stats.skinned);
    posed_peak = std::max(posed_peak, stats.posed);
    animators_peak = std::max(animators_peak, animators);
    stream_flushes_peak = std::max(stream_flushes_peak, stats.stream_flushes);
    stream_flushes_total += stats.stream_flushes;
    renderables_peak = std::max(renderables_peak, stats.renderables);
    instance_renderables_peak = std::max(instance_renderables_peak, stats.instance_renderables);
    instances_drawn_total += double(stats.instances_drawn);
    instances_casting_total += double(stats.instances_casting);
    instance_draws_total += double(stats.instance_draws);
    object_triangles_total += double(stats.object_triangles);
    object_triangles_full_total += double(stats.object_triangles_full);
    instance_triangles_total += double(stats.instance_triangles);
    instance_triangles_full_total += double(stats.instance_triangles_full);
    instance_shadow_triangles_total += double(stats.instance_shadow_triangles);
    instance_shadow_triangles_full_total += double(stats.instance_shadow_triangles_full);
    last = stats; bodies = body_count;
}

void PerformanceLog::loading(std::chrono::nanoseconds took, std::chrono::nanoseconds update, std::chrono::nanoseconds build) {
    if (!frames && !play_start) began = std::chrono::steady_clock::now();
    else rendered(false, took, update, {}, build, {}, 0, 0);
}

bool PerformanceLog::write(const std::filesystem::path &path, const runtime::SimulationTiming &timing, std::size_t script_instances, const runtime::FrameTiming *built) {
    std::ofstream out(path);
    if (!out) return false;
    // Mean, p99 and max of a per-frame series, sorting it.
    const auto spread = [](std::vector<float> &v) {
        std::sort(v.begin(), v.end());
        double sum = 0;
        for (const float x : v) sum += double(x);
        const auto at = [&](double p) { return v.empty() ? 0.0 : double(v[std::min(std::size_t(p * double(v.size())), v.size() - 1)]); };
        return std::array<double, 3>{v.empty() ? 0.0 : sum / double(v.size()), at(0.99), at(1.0)};
    };
    const auto cpu = spread(cpu_frame_ms), script = spread(script_frame_ms);
    std::sort(frame_ms.begin(), frame_ms.end());
    const auto percentile = [&](double p) { return frame_ms.empty() ? 0.0 : double(frame_ms[std::min(std::size_t(p * double(frame_ms.size())), frame_ms.size() - 1)]); };
    const auto per_tick = [&](std::chrono::nanoseconds total) { return timing.ticks ? std::chrono::duration<double, std::milli>(total).count() / double(timing.ticks) : 0.0; };
    double total = 0;
    for (const float v : frame_ms) total += double(v);
    const double mean = frame_ms.empty() ? 0.0 : total / double(frame_ms.size());
    const auto ms = [](std::chrono::nanoseconds t) { return std::chrono::duration<double, std::milli>(t).count(); };
    out << "startup_ms " << ms(startup) << "\nframes_drawn " << frames << "\nloops " << loops
        << "\nframe_ms_mean " << mean << "\nframe_ms_p50 " << percentile(0.5) << "\nframe_ms_p95 " << percentile(0.95) << "\nframe_ms_p99 " << percentile(0.99) << "\nframe_ms_max " << percentile(1.0)
        << "\nfps_mean " << (mean > 0 ? 1000.0 / mean : 0.0) << "\nfps_p99 " << (percentile(0.99) > 0 ? 1000.0 / percentile(0.99) : 0.0)
        << "\nframes_over_100ms " << slow_frames << "\nframes_over_100ms_at_s ";
    for (std::size_t i = 0; i < slow_at_s.size(); ++i) out << (i ? "," : "") << slow_at_s[i];
    if (slow_at_s.empty()) out << "none";
    out << "\nslowest_frame_update_ms " << slowest_update_ms << "\nslowest_frame_ui_and_snapshot_ms " << slowest_build_ms
        << "\nslowest_frame_render_ms " << slowest_render_ms
        << "\nupdate_ms_mean " << (loops ? update_ms_total / double(loops) : 0.0) << "\nui_and_snapshot_ms_mean " << (loops ? build_ms_total / double(loops) : 0.0)
        << "\nrender_submit_ms_mean " << (frames ? render_ms_total / double(frames) : 0.0)
        << "\ncpu_frame_ms_mean " << cpu[0] << "\ncpu_frame_ms_p99 " << cpu[1] << "\ncpu_frame_ms_max " << cpu[2]
        << "\ngpu_frame_ms_mean " << (gpu_samples ? gpu_ms_total / double(gpu_samples) : 0.0)
        << "\nticks " << timing.ticks << "\nslow_motion_updates " << timing.slow_updates
        << "\nslow_motion_dropped_s " << std::chrono::duration<double>(timing.dropped).count() << "\nphysics_step_ms_mean " << per_tick(timing.physics) << "\nphysics_step_ms_max " << ms(timing.physics_max)
        << "\ngameplay_tick_ms_mean " << per_tick(timing.gameplay)
        << "\nscript_instances " << script_instances << "\nscript_tick_ms_mean " << per_tick(timing.scripts) << "\nscript_tick_ms_max " << ms(timing.scripts_max)
        << "\nscript_frame_ms_mean " << script[0] << "\nscript_frame_ms_p99 " << script[1] << "\nscript_frame_ms_max " << script[2]
        << "\nanimation_tick_ms_mean " << per_tick(timing.animation) << "\nanimation_tick_ms_max " << ms(timing.animation_max)
        << "\nhorde_step_ms_mean " << per_tick(timing.horde) << "\nhorde_step_ms_max " << ms(timing.horde_max)
        << "\ninteractions_ms_mean " << per_tick(timing.interactions) << "\ninteractions_ms_max " << ms(timing.interactions_max)
        << "\ninteraction_figures_ms_mean " << per_tick(timing.interaction_figures) << "\ninteraction_figures_ms_max " << ms(timing.interaction_figures_max)
        << "\ninteraction_ticks_over_200us " << timing.interactions_over_pc << "\ninteraction_ticks_over_1000us " << timing.interactions_over_phone
        << "\nhorde_navigation_ms_mean " << per_tick(timing.horde_navigation) << "\nhorde_navigation_ms_max " << ms(timing.horde_navigation_max)
        << "\nparticle_update_ms_mean " << (timing.effect_updates ? ms(timing.effects) / double(timing.effect_updates) : 0.0) << "\nparticle_update_ms_max " << ms(timing.effects_max)
        << "\nparticles_drawn_mean " << (frames ? particles_total / double(frames) : 0.0) << "\nparticles_drawn_peak " << particles_peak
        << "\nskinned_objects_peak " << skinned_peak << "\nposed_objects_peak " << posed_peak << "\nanimators_peak " << animators_peak
        << "\ncommand_stream_flushes_peak " << stream_flushes_peak << "\ncommand_stream_flushes_total " << stream_flushes_total
        << "\nbodies " << bodies << "\nobjects " << last.objects << "\nprimitives " << last.parts << "\nlights " << last.lights
        << "\ngpu_asset_meshes " << last.meshes << "\ngpu_asset_textures " << last.textures << "\nmaterial_instances " << last.material_instances << "\nibl_builds " << last.environment_builds << '\n';
    // Milestone 12, slice 0. The counted frames' CPU time by part, each a mean per drawn frame; then where building the
    // run's frames went, a mean per frame built (part of ui_and_snapshot); then the start of Play.
    const double counted = cpu_frame_ms.empty() ? 1.0 : double(cpu_frame_ms.size());
    out << "counted_frames " << cpu_frame_ms.size() << "\ncounted_update_ms_mean " << counted_update_ms / counted << "\ncounted_ui_and_snapshot_ms_mean "
        << counted_build_ms / counted << "\ncounted_render_submit_ms_mean " << counted_render_ms / counted << '\n';
    // Milestone 12, slice 2b: what Filament holds, and what instance sets drew, a mean per drawn frame.
    const double drawn = frames ? double(frames) : 1.0;
    out << "renderables_peak " << renderables_peak << "\ninstance_sets " << last.instance_sets << "\ninstances " << last.instances << "\ninstance_renderables_peak "
        << instance_renderables_peak << "\ninstances_drawn_mean " << instances_drawn_total / drawn << "\ninstances_casting_mean " << instances_casting_total / drawn
        << "\ninstance_draws_mean " << instance_draws_total / drawn << "\ninstance_uploads " << last.instance_uploads << '\n';
    // Slice 3: triangles in the levels of detail drawn, and what full detail would take; means in whole triangles.
    const auto whole = [&](double total) { return std::llround(total / drawn); };
    out << "object_triangles_mean " << whole(object_triangles_total) << "\nobject_triangles_full_mean " << whole(object_triangles_full_total) << "\ninstance_triangles_mean "
        << whole(instance_triangles_total) << "\ninstance_triangles_full_mean " << whole(instance_triangles_full_total) << "\ninstance_shadow_triangles_mean "
        << whole(instance_shadow_triangles_total) << "\ninstance_shadow_triangles_full_mean " << whole(instance_shadow_triangles_full_total) << "\nlevel_switches "
        << last.level_switches << '\n';
    if (built && built->frames) {
        double sum = 0;
        for (std::size_t i = 0; i < built->parts.size(); ++i) {
            const double mean_ms = ms(built->parts[i]) / double(built->frames);
            sum += mean_ms;
            out << "session_frame_" << runtime::frame_part_names[i] << "_ms_mean " << mean_ms << '\n';
        }
        out << "session_frame_ms_mean " << sum << '\n';
    }
    if (play_start) {
        out << "play_start_ms " << ms(*play_start) << "\nplay_first_frame_ms " << ms(*play_start) + first_frame_ms << '\n';
        if (!cpu_frame_ms.empty()) out << "play_counted_from_ms " << ms(*play_start) + counted_from_ms << '\n';
    }
    out.flush();
    return static_cast<bool>(out);
}

void write_script_costs(std::ostream &out, std::string_view scene, const scripting::ScriptCosts &costs, const scripting::RuntimeLimits &limits, std::size_t memory) {
    if (!costs.recording) return;
    const auto ms = [](std::chrono::nanoseconds t) { return std::chrono::duration<double, std::milli>(t).count(); };
    const auto each_tick = [&](std::chrono::nanoseconds t) { return costs.ticks ? ms(t) / double(costs.ticks) : 0.0; };
    std::chrono::nanoseconds loading{0}, loading_apart{0};
    for (const auto &script : costs.scripts) loading += script.loading.own.time, loading_apart += script.loading_apart.own.time;
    const auto part = [&](std::string_view name, std::chrono::nanoseconds t) { out << "script_costs_" << name << "_ms_a_tick " << each_tick(t) << '\n'; };
    out << "script_costs_scene " << (scene.empty() ? std::string_view("-") : scene) << "\nscript_costs_ticks " << costs.ticks << '\n';
    part("all", costs.tick.time);
    part("callbacks", costs.tick.time - costs.applying.time - loading - costs.rest.time);
    part("applying", costs.applying.time);
    part("loading", loading);
    part("rest", costs.rest.time);
    out << "script_costs_rest_percent " << (costs.tick.time.count() ? 100.0 * double(costs.rest.time.count()) / double(costs.tick.time.count()) : 0.0)
        << "\nscript_costs_outside_loading_ms " << ms(loading_apart) << "\nscript_costs_outside_on_stop_ms " << ms(costs.stopping.time)
        << "\nscript_costs_heaviest_tick " << costs.heaviest_tick << "\nscript_costs_heaviest_tick_budget_used " << costs.heaviest_budget_used
        << "\nscript_costs_tick_budget " << limits.instructions_per_tick << "\nscript_costs_longest_tick " << costs.longest_tick
        << "\nscript_costs_longest_tick_ms " << ms(costs.longest_time) << "\nscript_costs_memory_bytes " << memory << "\nscript_costs_memory_limit_bytes " << limits.memory_bytes << '\n';

    const auto numbers = [&](const scripting::CallCost &cost) {
        out << " own_ms=" << ms(cost.own.time) << " total_ms=" << ms(cost.total.time) << " longest_ms=" << ms(cost.longest) << " longest_tick=" << cost.longest_tick << " calls=" << cost.calls
            << " failures=" << cost.failures << " skipped=" << cost.skipped << " instructions=" << cost.own.instructions << " library_work=" << cost.own.library
            << " allocated=" << cost.own.allocated << " freed=" << cost.own.freed;
    };
    // A script's instructions may not be exact, and a hot reload starts its numbers again.
    const auto marks = [&](const scripting::ScriptProfile &script) {
        out << " about=" << (script.about ? 1 : 0);
        if (script.restarts) out << " reloads=" << script.restarts << " since_tick=" << script.restarted_tick;
    };
    struct Row {
        const scripting::ScriptProfile *script;
        const scripting::CallbackProfile *callback;
    };
    std::vector<Row> rows;
    for (const auto &script : costs.scripts)
        for (const auto &callback : script.callbacks) rows.push_back({&script, &callback});
    std::ranges::stable_sort(rows, std::greater{}, [](const Row &row) { return row.callback->cost.own.time; });
    for (const auto &row : std::span(rows).first(std::min(rows.size(), max_script_cost_lines))) {
        out << "script_cost callback=" << row.callback->callback;
        // on_stop is outside the ticks: it has no part of their time.
        if (row.callback->callback != "on_stop") out << " percent=" << 100.0 * row.script->share(row.callback->cost);
        numbers(row.callback->cost);
        marks(*row.script);
        out << " script=" << row.script->script << '\n';
    }
    std::vector<const scripting::InstanceProfile *> instances;
    for (const auto &instance : costs.instances) instances.push_back(&instance);
    std::ranges::stable_sort(instances, std::greater{}, [](const auto *instance) { return instance->cost.own.time; });
    for (const auto *instance : std::span(instances).first(std::min(instances.size(), max_script_cost_lines))) {
        out << "script_instance_cost entity=" << instance->entity;
        numbers(instance->cost); // Its on_stop apart, which is outside the ticks.
        if (instance->on_stop.calls) out << " on_stop_ms=" << ms(instance->on_stop.own.time);
        if (const auto script = std::ranges::find(costs.scripts, instance->script, &scripting::ScriptProfile::script); script != costs.scripts.end()) marks(*script);
        out << " script=" << instance->script << '\n';
    }
    const auto over = [](std::size_t held) { return held > max_script_cost_lines ? held - max_script_cost_lines : 0; };
    out << "script_costs_left_out " << over(rows.size()) << "\nscript_costs_instances_left_out " << over(instances.size()) + costs.other_instances << '\n';
}

void write_scene_field(std::ostream &out, std::string_view scene) {
    std::string word(scene.empty() ? std::string_view("-") : scene);
    std::ranges::replace(word, ' ', '_');
    out << " scene=" << word;
}

} // namespace engine::player
