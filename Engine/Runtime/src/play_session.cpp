#include <engine/runtime/play_session.h>
#include "clip_names.h"
#include "interaction_figures.h"
#include "matrix_tools.h"
#include <engine/assets/importers.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>

namespace engine::runtime {
using detail::rigid;
using detail::widen;
namespace {
const commands::Context play_context{"play-session", 3};
const commands::Context physics_context{"physics", 3};
}

SimulationTiming SimulationTiming::since(const SimulationTiming &before) const {
    SimulationTiming out;
    out.ticks = ticks - before.ticks;
    out.effect_updates = effect_updates - before.effect_updates;
    out.physics = physics - before.physics;
    out.gameplay = gameplay - before.gameplay;
    out.animation = animation - before.animation;
    out.effects = effects - before.effects;
    out.scripts = scripts - before.scripts;
    out.horde = horde - before.horde;
    out.horde_navigation = horde_navigation - before.horde_navigation;
    out.interactions = interactions - before.interactions;
    out.interaction_figures = interaction_figures - before.interaction_figures;
    out.interactions_over_pc = interactions_over_pc - before.interactions_over_pc;
    out.interactions_over_phone = interactions_over_phone - before.interactions_over_phone;
    out.slow_updates = slow_updates - before.slow_updates;
    out.dropped = dropped - before.dropped;
    return out;
}

PlaySession::PlaySession(GameContent &content, Options options) : content_(content), options_(options) {}
PlaySession::~PlaySession() = default;

Result<std::unique_ptr<PlaySession>> PlaySession::start(const SceneSnapshot &snapshot, GameContent &content, Options options) {
    auto run = std::unique_ptr<PlaySession>(new PlaySession(content, options));
    commands::ReplaceScene scene{snapshot};
    auto copied = run->bus_.execute(play_context, 0, std::move(scene));
    if (!copied) return copied.error();
    physics::WorldConfig config;
    config.fixed_timestep = fixed_step;
    auto created = physics::ScenePhysics::create(config);
    if (!created) return fail(ErrorCode::Internal, "Physics world creation failed: " + created.error().message);
    run->physics_ = std::make_unique<physics::ScenePhysics>(std::move(created.value()));
    run->physics_->set_simulation_enabled(true);
    // Mesh and hull colliders take their triangles from the game's models (Milestone 10).
    run->physics_->set_geometry_source(content.geometry_source(), content.bounds_source());
    // The first sync builds the bodies, so the game's first tick can already query them.
    if (auto synced = run->physics_->sync(run->scene_); !synced) return synced.error();
    run->game_ = gameplay::Game::create(run->scene_, run->bus_, *run->physics_, fixed_step);
    // The animators are bound now, as a host's frame binds them, so every graph runs from the first tick whatever the
    // host's frames (the editor draws before its first tick, the player after): scripts read the same in both
    // (Milestone 11). What cannot bind is reported by the host's frame, which binds the same again.
    run->animation_.set_animators(run->view().animator_inputs(run->scene_.snapshot().entities, [](const EntityRecord &) { return true; },
                                                              [](const std::string &) {}));
    if (gameplay::Interactions::wanted(run->scene_)) run->start_interactions();
    // Scripts, after the game whose rules they can reach. The same seed every run, so a run repeats (Milestone 6, D2).
    scripting::ScriptWorld::Setup setup;
    setup.loader = content.script_loader();
    setup.names = content.script_names();
    setup.input = run->options_.input;
    setup.record = run->options_.record_scripts;
    setup.keep_texts = run->options_.keep_script_texts;
    setup.interactions = run->interactions_.get();
    setup.chooser = run->chooser_.get();
    if (run->interactions_) setup.removing = [raw = run.get()](EntityId id) { raw->interactions_->removing(id); };
    // What scripts read of the animation graphs (Milestone 11): the run's animation system as it stands.
    setup.graphs = [raw = run.get()](EntityId id) { return raw->graph_view(id); };
    run->scripts_ = scripting::ScriptWorld::create(run->scene_, run->bus_, *run->physics_, run->game_.get(), fixed_step, std::move(setup));
    return run;
}

std::array<bool, 2> PlaySession::feet_down(EntityId character) const { return figures_ ? figures_->feet_down(character) : std::array<bool, 2>{}; }
std::optional<BodyFit> PlaySession::body_fit(EntityId character) const { return figures_ ? figures_->body_fit(character) : std::nullopt; }
void PlaySession::start_interactions() {
    gameplay::InteractionSetup setup;
    setup.scene = options_.scene.ends_with(".scene") ? options_.scene.substr(0, options_.scene.size() - 6) : options_.scene;
    setup.object = [this](const AssetRef &file, std::string &problem) { return content_.object(file, problem); };
    // From the asset, never the animator, so a run is the same whether it is drawn or not.
    setup.clip_seconds = [this](EntityId actor, const std::string &name) -> std::optional<double> {
        const auto animator = animated_entity(scene_, actor);
        std::string problem;
        const auto record = animator ? scene_.inspect(animator) : std::nullopt;
        const auto clips = record ? content_.clips_for(*record, problem) : nullptr;
        if (!clips) return 0.0;
        const auto clip = clips->find(name);
        return clip ? std::optional(clips->duration(*clip)) : std::nullopt;
    };
    // The ragdoll is the entity's that has the model, which may be a child of the character.
    setup.fallen = [this](EntityId actor) { return !ragdolls_.empty() && (ragdolls_.contains(actor) || ragdolls_.contains(animated_entity(scene_, actor))); };
    setup.bounds = content_.bounds_source();
    interactions_ = std::make_unique<gameplay::Interactions>(scene_, bus_, *physics_, game_.get(), std::move(setup));
    figures_ = std::make_unique<InteractionFigures>(*this, content_);
    if (game_) {
        game_->on_removal([this](EntityId id) { interactions_->removing(id); });
        chooser_ = std::make_unique<gameplay::InteractionChooser>(*interactions_, scene_, *physics_, *game_, content_.bounds_source());
        if (options_.input)
            for (auto &problem : gameplay::interaction_input_problems(*options_.input)) issues_.push_back(std::move(problem));
    }
    note_interaction_findings(true);
}
void PlaySession::note_interaction_findings(bool grips) {
    const auto found = interactions_->take_findings();
    if (found.empty() && !grips) return;
    for (const auto &problem : found) {
        issues_.push_back(problem.text());
        if (!problem.lasts) interaction_events_.push_back(problem);
    }
    if (grips) {
        const auto before = std::exchange(grip_findings_, figures_->check());
        for (const auto &problem : grip_findings_)
            if (std::ranges::none_of(before, [&](const auto &told) { return told.text() == problem.text(); })) issues_.push_back(problem.text());
    }
    interaction_findings_ = interactions_->lasting_findings();
    interaction_findings_.insert(interaction_findings_.end(), grip_findings_.begin(), grip_findings_.end());
    interaction_findings_.insert(interaction_findings_.end(), interaction_events_.begin(), interaction_events_.end());
    ++interaction_findings_revision_;
}
void PlaySession::object_files_changed() {
    if (!interactions_) return;
    interactions_->files_changed();
    files_changed_ = true;
}

Result<std::unique_ptr<PlaySession>> PlaySession::load(const PlaySession &previous, const SceneSnapshot &next, std::string name) {
    auto options = previous.options_;
    options.scene = std::move(name);
    auto run = start(next, previous.content_, std::move(options));
    if (!run) return run;
    // A game that was going goes on in the new scene; one waiting for its start waits there too.
    if (const auto *before = previous.game(); before && before->phase() != gameplay::GamePhase::Ready)
        if (auto *after = run.value()->game()) after->start();
    if (previous.paused()) run.value()->pause();
    return run;
}

Result<void> PlaySession::load_scene(std::string scene) {
    const auto normalized = assets::normalize_asset_path(scene);
    if (!normalized || normalized.value() != scene || !scene.ends_with(".scene"))
        return fail(ErrorCode::InvalidArgument, "'" + scene + "' is not a scene of the project, '/'-separated, such as \"levels/two.scene\"");
    scene_request_ = std::move(scene);
    return {};
}

SceneView PlaySession::view() const {
    SceneView::Drawing drawing;
    if (figures_ && figures_->holding()) drawing.held = [this](EntityId id) { return figures_->held(id, 1); };
    return SceneView(scene_, content_, animation_, options_.host_poses, [this](EntityId id) { return ragdoll_pose(id); }, std::move(drawing));
}
SceneView PlaySession::frame_view() const {
    SceneView::Drawing drawing;
    drawing.animator_pose = [this, alpha = pose_alpha()](EntityId id) { return animation_.drawn_pose(id, alpha); };
    drawing.world = [this](EntityId id) { return drawn_world(id); };
    if (figures_ && figures_->holding()) drawing.held = [this, alpha = interpolation_alpha()](EntityId id) { return figures_->held(id, alpha); };
    return SceneView(scene_, content_, animation_, options_.host_poses, [this](EntityId id) { return drawn_ragdoll_pose(id); }, std::move(drawing));
}
renderer::Pose PlaySession::drawn_ragdoll_pose(EntityId id) const {
    const auto run = ragdolls_.find(id);
    if (run == ragdolls_.end()) return nullptr;
    const double alpha = pose_alpha();
    if (!(alpha < 1)) return run->second.pose;
    return run->second.drawn.at(run->second.previous, run->second.pose, alpha);
}
double PlaySession::interpolation_alpha() const {
    if (paused_ || tick_unfinished()) return 1;
    return std::clamp(double(accumulated_.count()) / double(fixed_step.count()), 0.0, 1.0);
}
std::optional<WorldTransform> PlaySession::drawn_world(EntityId id) const {
    return history_.drawn_world(scene_, id, interpolation_alpha());
}
std::vector<physics::DebrisState> PlaySession::drawn_debris() const {
    auto pieces = physics_->debris();
    const double alpha = interpolation_alpha();
    if (alpha >= 1 || debris_before_.empty()) return pieces;
    for (auto &piece : pieces) {
        const auto was = debris_before_.find(piece.id);
        if (was == debris_before_.end()) continue; // New this tick: drawn where it is.
        const auto &a = was->second;
        const auto &b = piece.pose;
        Transform from, to;
        from.position = {double(a.position.x), double(a.position.y), double(a.position.z)};
        from.rotation = {double(a.rotation.x), double(a.rotation.y), double(a.rotation.z), double(a.rotation.w)};
        to.position = {double(b.position.x), double(b.position.y), double(b.position.z)};
        to.rotation = {double(b.rotation.x), double(b.rotation.y), double(b.rotation.z), double(b.rotation.w)};
        const auto drawn = TransformHistory::blend(from, to, alpha);
        piece.pose.position = {float(drawn.position.x), float(drawn.position.y), float(drawn.position.z)};
        piece.pose.rotation = {float(drawn.rotation.x), float(drawn.rotation.y), float(drawn.rotation.z), float(drawn.rotation.w)};
    }
    return pieces;
}
renderer::Pose PlaySession::host_pose(EntityId id) const {
    if (!options_.host_poses) return nullptr;
    const auto found = options_.host_poses->find(id);
    return found == options_.host_poses->end() ? nullptr : found->second;
}

void PlaySession::pause() {
    if (tick_unfinished()) return;
    paused_ = true;
    if (game_) game_->pause();
}
void PlaySession::resume() {
    if (tick_unfinished()) return;
    paused_ = false;
    // Paused frames showed where the last tick left things; drawing between that tick's two states now would step back.
    forget_last_tick();
    if (game_) game_->resume();
}
void PlaySession::forget_last_tick() {
    history_.clear();
    debris_before_.clear();
    horde_drawing_.forget_tick();
    poses_between_ = false;
}
void PlaySession::set_input(const gameplay::InputFrame &input) {
    if (tick_unfinished()) return; // It would be seen by the rest of a tick that is half done.
    if (game_) game_->set_input(input);
    if (scripts_) scripts_->set_input(input);
    if (interactions_) tick_input_.merge_later(input);
}
void PlaySession::stop_scripts() {
    if (scripts_) scripts_->stop();
}

void PlaySession::update(std::chrono::nanoseconds elapsed) {
    if (paused_ || elapsed.count() <= 0 || tick_unfinished()) return;
    const auto before_effects = std::chrono::steady_clock::now();
    particles_.update(std::chrono::duration<double>(elapsed).count());
    const auto effects_took = std::chrono::steady_clock::now() - before_effects;
    if (auto *timing = options_.timing) {
        ++timing->effect_updates;
        timing->effects += effects_took;
        timing->effects_max = std::max<std::chrono::nanoseconds>(timing->effects_max, effects_took);
    }
    accumulated_ += elapsed;
    int ticks = 0;
    // A scene load asked for ends the run here: the next tick is the new scene's, which the host starts.
    while (accumulated_ >= fixed_step && ticks < max_ticks_per_update && !paused_ && !scene_request_) {
        accumulated_ -= fixed_step;
        if (!run_tick(Owed::Update)) return;
        ++ticks;
    }
    // A long stall (breakpoint, window drag) drops the backlog instead of catching up in a burst.
    if (ticks == max_ticks_per_update && accumulated_ > fixed_step) {
        const auto dropped = accumulated_ - fixed_step;
        accumulated_ = fixed_step;
        if (auto *timing = options_.timing) {
            ++timing->slow_updates;
            timing->dropped += dropped;
        }
        // Every update dropping time is a game slower than real time, in slow motion: said once a run (LIMITS issue 17),
        // after slow_updates_before_warning such updates in a row, or a few that took slow_seconds_before_warning.
        ++slow_updates_in_row_;
        slow_time_in_row_ += elapsed;
        const bool sustained = slow_updates_in_row_ >= slow_updates_before_warning ||
                               (slow_updates_in_row_ >= 3 && slow_time_in_row_ >= slow_seconds_before_warning);
        if (sustained && !std::exchange(slow_warned_, true))
            warn("The game is running in slow motion: its ticks take longer than real time allows, and at most " + std::to_string(max_ticks_per_update) +
                 " run per frame, so the time left over is dropped (a perf log counts it as slow_motion_updates and slow_motion_dropped_s)");
    } else if (ticks > 0) {
        slow_updates_in_row_ = 0;
        slow_time_in_row_ = {};
    }
}
void PlaySession::warn(std::string warning) {
    issues_.push_back(warning);
    warnings_.push_back(std::move(warning));
}
void PlaySession::check_limits() {
    if (!horde_full_warned_ && game_)
        if (const auto *horde = game_->horde(); horde && horde->stats().refused_full > 0) {
            horde_full_warned_ = true;
            warn("Horde: a horde holds at most " + std::to_string(horde->settings().max_agents) +
                 " agents, so spawns past that are refused (spawners wait for room; engine.horde.spawn returns how many it made)");
        }
    if (!events_dropped_warned_ && animation_.dropped_events() > 0) {
        events_dropped_warned_ = true;
        const auto dropped = animation_.dropped_events();
        warn("Animation: " + std::to_string(animation::max_queued_events + dropped) + " clip events in one tick, more than the " +
             std::to_string(animation::max_queued_events) + " kept: the oldest " + std::to_string(dropped) +
             " were dropped, and the game and scripts never heard them (said once a run)");
    }
}
Result<void> PlaySession::step() {
    if (tick_unfinished()) return fail(ErrorCode::InvalidState, "The last tick is unfinished");
    if (!paused_) return fail(ErrorCode::InvalidState, "Step requires a paused run");
    if (scene_request_) return {}; // The run ends here: the next tick is the new scene's.
    if (!run_tick(Owed::Step)) return {};
    return after_step();
}
bool PlaySession::run_tick(Owed asked) {
    if (!options_.tick_runner.run) {
        tick();
        return true;
    }
    if (options_.tick_runner.run([this] { tick(); })) return true;
    owed_ = asked;
    stopped_since_ = std::chrono::steady_clock::now();
    return false;
}
Result<void> PlaySession::continue_tick() {
    if (!tick_unfinished()) return fail(ErrorCode::InvalidState, "No tick is unfinished");
    stopped_for_ += std::chrono::steady_clock::now() - stopped_since_;
    const Owed asked = std::exchange(owed_, Owed::Nothing); // Nothing is, should the tick throw.
    if (!options_.tick_runner.go_on()) {
        owed_ = asked;
        stopped_since_ = std::chrono::steady_clock::now();
        return {};
    }
    if (asked == Owed::Step) return after_step();
    accumulated_ = {};
    slow_updates_in_row_ = 0;
    slow_time_in_row_ = {};
    forget_last_tick(); // The frames while it was stopped showed things where they are.
    return {};
}
Result<void> PlaySession::after_step() {
    particles_.update(std::chrono::duration<double>(fixed_step).count());
    if (!physics_error_.empty()) return fail(ErrorCode::InvalidState, physics_error_);
    return {};
}

// One fixed tick: the game and scripts before physics, then the characters, the step (which syncs, steps and publishes
// dynamic poses, C-3), animation and ragdolls, then the game's rules and the scripts' events and what both asked for.
void PlaySession::tick() {
    ++ticks_;
    const auto start = tick_clock();
    // Where everything was before the tick, for drawing between it and the next (Milestone 10). Only frames read it.
    history_.begin_tick(scene_);
    debris_before_.clear();
    for (const auto &piece : physics_->debris()) debris_before_.emplace(piece.id, piece.pose);
    horde_drawing_.begin_tick(game_ ? game_->horde() : nullptr);
    if (game_) game_->pre_physics();
    const auto before_choice = tick_clock();
    if (chooser_) {
        // What a press was for is decided once: scripts see neither it nor the key held, until it is pressed again.
        const auto taken = chooser_->tick(tick_input_);
        const auto keep = [&](std::string_view action, bool now, bool &out) {
            out = now || (out && tick_input_.down(action).value_or(false) && !tick_input_.went_down(action).value_or(false));
            if (out && scripts_) scripts_->take_out_input(action);
        };
        keep(gameplay::interact_action, taken.interact, interact_taken_);
        keep(gameplay::interact_next_action, taken.next, next_taken_);
        keep(gameplay::put_down_action, taken.put_down, put_down_taken_);
    }
    const auto before_scripts = tick_clock();
    if (scripts_) {
        scripts_->pre_physics();
        // A graph write made in tick() acts on this tick's pose (Milestone 11).
        apply_graph_requests(scripts_->take_graph_requests());
    }
    const auto after_scripts = tick_clock();
    if (interactions_ && options_.before_interactions) options_.before_interactions(*this, tick_input_);
    const auto before_interactions = tick_clock();
    if (interactions_) interactions_->tick(tick_input_);
    const auto after_interactions = tick_clock();
    if (interactions_) tick_input_.use_once();
    // Characters move once scripts have asked (Milestone 10), so a script's move acts in this tick.
    if (game_) game_->move_characters();
    const auto before_physics = tick_clock();
    auto scripts_took = after_scripts - before_scripts;
    if (auto report = physics_->fixed_update(fixed_step, scene_, bus_, physics_context); !report) {
        physics_error_ = "Physics stopped: " + report.error().message;
        paused_ = true;
    }
    const auto after_physics = tick_clock();
    // The characters, final for this tick, to the graphs that read them: no tick of lag (Milestone 11).
    feed_graphs();
    const auto before_figures = tick_clock();
    if (figures_) figures_->tick();
    const auto after_figures = tick_clock();
    // A hand that reaches does so from where its character is in this tick, not where the last frame drew it (Milestone 14).
    if (const auto solved = animation_.solved(); !solved.empty()) {
        const auto now = view();
        for (const auto entity : solved)
            if (const auto world = now.drawn_world(entity)) animation_.place(entity, world->matrix);
    }
    // Poses advance with the tick, so a run's animation is the same however the frames fall.
    animation_.update(std::chrono::duration<double>(fixed_step).count());
    auto animation_took = tick_clock() - after_physics;
    auto heard = animation_.take_events();
    // The game and scripts hear clip events where the entity's foot is: its lowest joint. A ragdoll's animator is not its pose.
    std::vector<gameplay::AnimationNotice> notices;
    if (game_ || scripts_) {
        const auto drawn = view();
        for (const auto &event : heard)
            if (!ragdolls_.contains(event.entity)) notices.push_back({event.entity, event.name, drawn.lowest_joint(event.entity)});
    }
    if (game_) game_->hear(notices);
    for (auto &event : heard) heard_.push_back(std::move(event));
    const auto before_ragdolls = tick_clock();
    pose_ragdolls();
    animation_took += tick_clock() - before_ragdolls;
    if (game_) {
        game_->post_physics();
        // What the game asked of the animations and ragdolls.
        for (const auto &request : game_->animation_requests()) play_cue(request.entity, request.cue);
        for (const auto &request : game_->ragdoll_requests()) {
            const auto push = request.pushed ? std::optional<std::pair<Vec3, Vec3>>(std::pair<Vec3, Vec3>{
                                                   {double(request.impulse.x), double(request.impulse.y), double(request.impulse.z)}, {double(request.point.x), double(request.point.y), double(request.point.z)}})
                                             : std::nullopt;
            if (auto fell = start_ragdoll(request.entity, push); !fell) issues_.push_back(fell.error().message);
        }
        for (const auto &event : game_->effect_events()) fire_effect(event);
    }
    if (scripts_) {
        const auto before_late_scripts = tick_clock();
        scripts_->post_physics(notices);
        // What scripts asked of the animations, ragdolls and effects, as for the game's.
        for (const auto &request : scripts_->clip_requests()) {
            if (ragdolls_.contains(request.entity)) continue;
            if (auto played = animation_.play(request.entity, request.clip, request.blend_seconds, request.loop); !played)
                issues_.push_back("Entity " + std::to_string(request.entity) + ": " + played.error().message);
        }
        for (const auto id : scripts_->ragdoll_requests())
            if (!ragdolls_.contains(id))
                if (auto fell = start_ragdoll(id, std::nullopt); !fell) issues_.push_back(fell.error().message);
        for (const auto &event : scripts_->effect_requests()) fire_effect(event);
        // A graph write made in late_tick() acts on the next tick's pose: a trigger is seen by that tick's graph once.
        apply_graph_requests(scripts_->take_graph_requests());
        for (auto &issue : scripts_->take_issues()) issues_.push_back(std::move(issue));
        // A scene a script asked to go on in, at the end of the tick (D7).
        if (auto asked = scripts_->take_scene_request()) scene_request_ = std::move(*asked);
        scripts_took += tick_clock() - before_late_scripts;
    }
    const auto before_late_interactions = tick_clock();
    if (interactions_) {
        interactions_->after_tick();
        note_interaction_findings(std::exchange(files_changed_, false));
    }
    const auto after_late_interactions = tick_clock();
    check_limits();
    history_.end_tick(scene_);
    // What a hand took or put is beside them or on its place from one tick to the next: that is no way it went.
    if (interactions_)
        for (const EntityId id : interactions_->take_handed()) history_.snap(id);
    poses_between_ = true;
    const auto end = tick_clock();
    if (auto *timing = options_.timing) {
        ++timing->ticks;
        timing->physics += after_physics - before_physics;
        timing->physics_max = std::max<std::chrono::nanoseconds>(timing->physics_max, after_physics - before_physics);
        timing->gameplay += (before_physics - start) + (end - after_physics) - animation_took - scripts_took;
        timing->scripts += scripts_took;
        timing->scripts_max = std::max<std::chrono::nanoseconds>(timing->scripts_max, scripts_took);
        timing->animation += animation_took;
        timing->animation_max = std::max<std::chrono::nanoseconds>(timing->animation_max, animation_took);
        if (interactions_) {
            const std::chrono::nanoseconds flow = (after_interactions - before_interactions) + (before_scripts - before_choice) + (after_late_interactions - before_late_interactions),
                                           figures = after_figures - before_figures;
            timing->interactions += flow;
            timing->interactions_max = std::max(timing->interactions_max, flow);
            timing->interaction_figures += figures;
            timing->interaction_figures_max = std::max(timing->interaction_figures_max, figures);
            timing->interactions_over_pc += flow + figures > SimulationTiming::interactions_on_pc;
            timing->interactions_over_phone += flow + figures > SimulationTiming::interactions_on_phone;
        }
        if (const auto *horde = game_ ? game_->horde() : nullptr) {
            const auto took = [](double ms) { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::duration<double, std::milli>(ms)); };
            const auto step = took(horde->stats().step_ms), navigation = took(horde->stats().navigation_ms);
            timing->horde += step;
            timing->horde_max = std::max(timing->horde_max, step);
            timing->horde_navigation += navigation;
            timing->horde_navigation_max = std::max(timing->horde_navigation_max, navigation);
        }
    }
}

// ---- Ragdolls (Milestone 5, D7) ----
Result<void> PlaySession::start_ragdoll(EntityId id, std::optional<std::pair<Vec3, Vec3>> impulse_at) {
    if (ragdolls_.contains(id)) return {};
    const auto drawn = view();
    std::string why;
    auto build = drawn.ragdoll_build(id, why);
    if (!build) return fail(ErrorCode::InvalidArgument, why);
    const auto &skin = build->model->skin;
    const std::size_t n = skin.joints.size();
    // The pose it is in, and the one a tick before: their difference is how it was moving.
    renderer::Pose now = drawn.shown_pose(id);
    if (!now || now->size() != n) {
        std::string unused;
        const auto skeleton = content_.rig_for(build->model, unused);
        if (!skeleton) return fail(ErrorCode::InvalidArgument, "Its model has no usable skeleton");
        now = skeleton->rest_pose();
    }
    renderer::Pose before = host_pose(id) ? nullptr : animation_.previous_pose(id);
    if (!before || before->size() != n) before = now;
    const glm::dmat4 world = glm::make_mat4(build->world.data());
    std::vector<physics::Pose> at_now(n), at_before(n);
    RagdollRun run;
    run.scales.resize(n);
    for (std::size_t j = 0; j < n; ++j) {
        const auto placed = rigid(world * widen((*now)[j]));
        at_now[j] = placed.pose;
        run.scales[j] = {placed.scale.x, placed.scale.y, placed.scale.z};
        at_before[j] = rigid(world * widen((*before)[j])).pose;
        run.parents.push_back(skin.joints[j].parent);
    }
    auto desc = physics::place_ragdoll(build->plan, at_now, at_before, float(std::chrono::duration<double>(fixed_step).count()));
    if (desc.parts.empty()) return fail(ErrorCode::InvalidArgument, "Its pose is not usable");
    // A character carried by its own body keeps that body's speed.
    if (const auto body = physics_->body_state(id); body && body->type != physics::BodyType::Static)
        for (auto &part : desc.parts) {
            part.linear_velocity.x += body->linear_velocity.x;
            part.linear_velocity.y += body->linear_velocity.y;
            part.linear_velocity.z += body->linear_velocity.z;
        }
    auto made = physics_->create_ragdoll(id, desc);
    if (!made) return made.error();
    if (impulse_at) {
        const auto &[impulse, point] = *impulse_at;
        physics_->apply_ragdoll_impulse(made.value(), {float(impulse.x), float(impulse.y), float(impulse.z)},
                                        {float(point.x), float(point.y), float(point.z)});
    }
    run.id = made.value();
    run.base = *now;
    run.pose = now;
    run.previous = now; // Drawn as it fell until its bodies have moved it.
    ragdolls_[id] = std::move(run);
    if (interactions_) {
        // Its character is itself, or the one above it that it is the model of.
        interactions_->lost(id);
        for (auto up = scene_.parent_of(id); up && *up; up = scene_.parent_of(*up))
            if (animated_entity(scene_, *up) == id) interactions_->lost(*up);
    }
    // A ragdolled animator's graph takes no transitions, as it takes no clip requests (Milestone 11).
    (void)animation_.hold_graph(id, true);
    return {};
}
Result<void> PlaySession::stop_ragdoll(EntityId id) {
    const auto run = ragdolls_.find(id);
    if (run == ragdolls_.end()) return fail(ErrorCode::NotFound, "It is not a ragdoll");
    physics_->destroy_ragdoll(run->second.id);
    ragdolls_.erase(run);
    (void)animation_.hold_graph(id, false);
    return {};
}
std::vector<EntityId> PlaySession::ragdolled_entities() const {
    std::vector<EntityId> ids;
    for (const auto &[id, run] : ragdolls_) { (void)run; ids.push_back(id); }
    return ids;
}
renderer::Pose PlaySession::ragdoll_pose(EntityId id) const {
    const auto run = ragdolls_.find(id);
    return run == ragdolls_.end() ? nullptr : run->second.pose;
}
void PlaySession::pose_ragdolls() {
    const auto drawn = view();
    for (auto it = ragdolls_.begin(); it != ragdolls_.end();) {
        auto &run = it->second;
        const auto state = physics_->ragdoll(run.id);
        const auto world = scene_.world_transform(it->first);
        // Its entity is gone, and physics took the bodies with it. A graph it held is let go, should the animator remain.
        if (!state || !world) {
            (void)animation_.hold_graph(it->first, false);
            it = ragdolls_.erase(it);
            continue;
        }
        // Each body puts its joint in the world; the model space is the entity's.
        const glm::dmat4 to_model = glm::inverse(glm::make_mat4(drawn.drawn_world(it->first).value_or(*world).matrix.data()));
        std::vector<std::optional<animation::JointMatrix>> placed(run.base.size());
        for (const auto &part : state->parts) {
            const auto j = std::size_t(part.bone);
            if (j >= placed.size()) continue;
            const auto &p = part.pose;
            const auto &s = run.scales[j];
            const glm::dmat4 at = glm::translate(glm::dmat4(1), glm::dvec3(p.position.x, p.position.y, p.position.z)) *
                                  glm::mat4_cast(glm::dquat(double(p.rotation.w), double(p.rotation.x), double(p.rotation.y), double(p.rotation.z))) * glm::scale(glm::dmat4(1), glm::dvec3(s[0], s[1], s[2]));
            const glm::mat4 model(to_model * at);
            animation::JointMatrix m{};
            std::copy_n(glm::value_ptr(model), 16, m.begin());
            placed[j] = m;
        }
        run.previous = run.pose;
        if (auto posed = animation::place_joints(run.parents, run.base, placed)) run.pose = std::move(posed);
        ++it;
    }
}

// ---- Animation graphs (Milestone 11) ----
std::optional<scripting::GraphView> PlaySession::graph_view(EntityId id) const {
    if (!animation_.contains(id)) return std::nullopt;
    scripting::GraphView view;
    const auto graph = animation_.graph(id);
    const auto status = graph ? animation_.status(id) : std::nullopt;
    if (!graph || !status || !status->graph) {
        view.broken = true;
        return view;
    }
    const bool fed = feeding_character(id) != nullptr;
    view.state = status->state;
    for (const auto &p : status->params) {
        const auto kind = p.type == assets::AnimParamType::Float  ? scripting::GraphParamKind::Number
                          : p.type == assets::AnimParamType::Bool ? scripting::GraphParamKind::Bool
                                                                  : scripting::GraphParamKind::Trigger;
        const auto declared = std::ranges::find(graph->params, p.name, &assets::AnimGraphParam::name);
        const bool sourced = declared != graph->params.end() && declared->source != assets::AnimParamSource::None;
        view.params.push_back({p.name, kind, p.value, fed && sourced});
    }
    return view;
}
void PlaySession::apply_graph_requests(std::vector<scripting::GraphRequest> requests) {
    // Writes made before a frame bound their animator (one spawned since) wait for it, ahead of the new ones.
    std::vector<WaitingGraphWrite> writes = std::exchange(waiting_graph_requests_, {});
    for (auto &r : requests) writes.push_back({std::move(r), ticks_});
    for (auto &w : writes) {
        auto &r = w.request;
        if (!animation_.contains(r.entity)) {
            const auto record = scene_.inspect(r.entity);
            // The entity or its graph is gone: the write goes with it.
            if (!record || !record->components.animator || record->components.animator->graph.empty()) continue;
            if (unbound_graph_reported_.contains(r.entity)) continue;
            if (ticks_ - w.since >= graph_write_wait_ticks) {
                // Never bound (its model or clips cannot be used): said once, and its later writes are dropped too.
                unbound_graph_reported_.insert(r.entity);
                issues_.push_back("Entity " + std::to_string(r.entity) + ": its Animator never ran its graph, so graph writes to it are dropped");
                continue;
            }
            // One waiting write per parameter: the last value written, or the trigger set once.
            const auto same = std::ranges::find_if(waiting_graph_requests_, [&](const WaitingGraphWrite &x) {
                return x.request.entity == r.entity && x.request.name == r.name && x.request.kind == r.kind;
            });
            if (same != waiting_graph_requests_.end()) same->request.value = r.value;
            else waiting_graph_requests_.push_back(std::move(w));
            continue;
        }
        unbound_graph_reported_.erase(r.entity);
        // A write that waited is checked now: a parameter a character sets every tick cannot be written.
        if (const auto graph = animation_.graph(r.entity)) {
            const auto declared = std::ranges::find(graph->params, r.name, &assets::AnimGraphParam::name);
            if (declared != graph->params.end() && declared->source != assets::AnimParamSource::None && feeding_character(r.entity)) {
                issues_.push_back("Entity " + std::to_string(r.entity) + ": parameter '" + r.name + "' is set by its character every tick; the write is dropped");
                continue;
            }
        }
        Result<void> done = r.kind == scripting::GraphParamKind::Number ? animation_.set_param(r.entity, r.name, r.value)
                            : r.kind == scripting::GraphParamKind::Bool ? animation_.set_param(r.entity, r.name, r.value != 0)
                                                                        : animation_.trigger(r.entity, r.name);
        if (!done) issues_.push_back("Entity " + std::to_string(r.entity) + ": " + done.error().message);
    }
}
const gameplay::CharacterState *PlaySession::feeding_character(EntityId entity) const {
    if (!game_) return nullptr;
    // The character on the animator's entity, or on its nearest ancestor that has one.
    EntityId at = entity;
    for (int depth = 0; at != 0 && depth < 256; ++depth) {
        if (const auto *character = game_->character(at)) return character;
        const auto record = scene_.inspect(at);
        at = record ? record->parent : 0;
    }
    return nullptr;
}
void PlaySession::feed_graphs() {
    if (!game_) return;
    for (const auto &[entity, graph] : animation_.graphs()) {
        if (std::ranges::none_of(graph->params, [](const auto &p) { return p.source != assets::AnimParamSource::None; })) continue;
        const auto *character = feeding_character(entity);
        if (!character) continue;
        const auto &v = character->velocity;
        for (const auto &p : graph->params) {
            switch (p.source) {
            case assets::AnimParamSource::None: break;
            case assets::AnimParamSource::CharacterSpeed: (void)animation_.set_param(entity, p.name, std::hypot(double(v.x), double(v.z))); break;
            case assets::AnimParamSource::CharacterVerticalSpeed: (void)animation_.set_param(entity, p.name, double(v.y)); break;
            case assets::AnimParamSource::CharacterGrounded: (void)animation_.set_param(entity, p.name, character->grounded); break;
            case assets::AnimParamSource::CharacterAirTime: (void)animation_.set_param(entity, p.name, character->air_time); break;
            }
        }
    }
}

void PlaySession::play_cue(EntityId id, gameplay::AnimationCue cue) {
    if (ragdolls_.contains(id)) return;
    const auto record = scene_.inspect(id);
    const auto clips = view().clip_set(id);
    if (!record || !record->components.animator || !clips) return;
    // Walk is what the Animator plays; the others are found by name.
    std::string clip = cue == gameplay::AnimationCue::Walk ? record->components.animator->clip : std::string{};
    const std::string_view part = cue == gameplay::AnimationCue::Idle ? std::string_view("idle") : flinch_word;
    // A clip whose name starts with the word first ("Idle_Loop" over "Crouch_Idle_Loop"), then any that has it.
    for (std::size_t i = 0; i < clips->size() && clip.empty(); ++i)
        if (names(std::string_view(clips->name(i)).substr(0, part.size()), part)) clip = clips->name(i);
    for (std::size_t i = 0; i < clips->size() && clip.empty(); ++i)
        if (names(clips->name(i), part)) clip = clips->name(i);
    if (clip.empty()) return;
    if (cue == gameplay::AnimationCue::Flinch) (void)animation_.play_layered(id, clip, 1.0, 0.08);
    else (void)animation_.play(id, clip, 0.25, true);
}
void PlaySession::fire_effect(const gameplay::EffectEvent &event) {
    const auto source = scene_.inspect(event.source);
    if (!source || !source->components.emitter) return;
    std::string why;
    if (const auto effect = content_.effect_source(source->components.emitter->effect, why))
        particles_.fire(event.source, effect->data, {double(event.point.x), double(event.point.y), double(event.point.z)}, {double(event.direction.x), double(event.direction.y), double(event.direction.z)},
                        event.strength * source->components.emitter->rate_scale);
}

} // namespace engine::runtime
