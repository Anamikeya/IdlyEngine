// The headless runner's loop and its state JSON (Milestone 10, slice 1).
#include <engine/player/headless.h>
#include <engine/player/run_logs.h>
#include <string>
#include <type_traits>
#include <variant>

namespace engine::player {

namespace {

using remote::JsonWriter;

constexpr std::size_t max_listed = 64; // Issues listed with their text, as the game keeps of script errors.

void vec3(JsonWriter &w, double x, double y, double z) { w.begin_array().number(x).number(y).number(z).end_array(); }
void vec3(JsonWriter &w, const physics::Vec3 &v) { w.begin_array().number(v.x).number(v.y).number(v.z).end_array(); }
// Where a world transform puts its origin.
void origin(JsonWriter &w, const WorldTransform &t) { vec3(w, t.matrix[12], t.matrix[13], t.matrix[14]); }

void value(JsonWriter &w, const scripting::Value &v) {
    std::visit(
        [&](const auto &x) {
            using T = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<T, double>) w.number(x);
            else if constexpr (std::is_same_v<T, bool>) w.boolean(x);
            else if constexpr (std::is_same_v<T, std::string>) w.string(x);
            else if constexpr (std::is_same_v<T, scripting::Vector3>) vec3(w, x.x, x.y, x.z);
            else if constexpr (std::is_same_v<T, scripting::Color>) w.begin_array().number(x.r).number(x.g).number(x.b).number(x.a).end_array();
            else if constexpr (std::is_same_v<T, scripting::EntityRef>) w.begin_object().key("entity").unsigned_integer(x.id).end_object();
            else w.begin_object().key("asset").string(x.name).end_object();
        },
        v);
}

void write_game(JsonWriter &w, const runtime::PlaySession &run, const gameplay::Game &g) {
    const auto hud = g.hud();
    w.begin_object();
    w.key("phase").string(gameplay::to_string(hud.phase));
    w.key("score").integer(hud.score);
    w.key("targets_remaining").integer(hud.targets_remaining);
    w.key("targets_total").integer(hud.targets_total);
    w.key("time_remaining").number(hud.time_remaining);
    w.key("time_limit").number(hud.time_limit);
    w.key("ammo").integer(hud.ammo);
    w.key("magazine").integer(hud.magazine);
    w.key("reserve").integer(hud.reserve);
    w.key("reloading").boolean(hud.reloading);
    w.key("reload_progress").number(hud.reload_progress);
    w.key("hit_marker").number(hud.hit_marker);
    w.key("last_event").string(hud.last_event);
    w.key("last_event_age").number(hud.last_event_age);
    w.key("fall_notice").string(hud.fall_notice);
    w.key("horde").boolean(hud.horde);
    w.key("horde_alive").integer(hud.horde_alive);
    w.key("horde_kills").integer(hud.horde_kills);
    w.key("health").number(hud.health);
    w.key("health_max").number(hud.health_max);
    w.key("grounded").boolean(g.grounded());
    w.key("game_ticks").unsigned_integer(g.ticks());
    w.key("shots").unsigned_integer(g.shots().size());
    const auto c = g.counters();
    w.key("counters").begin_object();
    w.key("flinches").unsigned_integer(c.flinches).key("ragdolls").unsigned_integer(c.ragdolls).key("footsteps").unsigned_integer(c.footsteps);
    w.key("shards").unsigned_integer(c.shards).key("dust").unsigned_integer(c.dust).key("muzzle_flashes").unsigned_integer(c.muzzle_flashes);
    w.key("horde_hits").unsigned_integer(c.horde_hits).key("horde_kills").unsigned_integer(c.horde_kills).key("horde_attacks").unsigned_integer(c.horde_attacks);
    w.end_object();
    w.key("player");
    if (g.player() == 0) w.null();
    else {
        w.begin_object();
        w.key("entity").unsigned_integer(g.player());
        w.key("position");
        if (const auto t = run.scene().world_transform(g.player())) origin(w, *t);
        else w.null();
        w.key("velocity");
        // A kinematic player's from its mover (Milestone 11): its body's is how the last sync moved it.
        if (const auto velocity = g.player_velocity()) vec3(w, *velocity);
        else w.null();
        w.key("eye");
        if (const auto t = run.scene().world_transform(g.camera())) origin(w, *t);
        else w.null();
        w.key("look");
        if (const auto t = run.scene().world_transform(g.camera())) vec3(w, -t->matrix[8], -t->matrix[9], -t->matrix[10]);
        else w.null();
        w.end_object();
    }
    w.key("standing_targets").begin_array();
    for (const auto id : g.standing_targets()) w.unsigned_integer(id);
    w.end_array();
    w.end_object();
}

} // namespace

void write_game_state(JsonWriter &w, const runtime::PlaySession &run) {
    if (const auto *g = run.game()) write_game(w, run, *g);
    else w.null();
}

void write_state(JsonWriter &w, std::uint64_t tick, const PlayerGame &game) {
    StateSource source;
    source.tick = tick;
    source.scene = game.scene_name();
    source.screen = to_string(game.screen());
    source.run = &game.run();
    source.script_error_count = game.script_errors();
    source.recent_script_errors = &game.recent_script_errors();
    source.content_problems = &game.content_problems();
    write_state(w, source);
}

void write_state(JsonWriter &w, const StateSource &source) {
    const auto &run = *source.run;
    w.begin_object();
    w.key("tick").unsigned_integer(source.tick);
    w.key("run_ticks").unsigned_integer(run.ticks());
    w.key("scene").string(source.scene);
    w.key("screen").string(source.screen);
    w.key("paused").boolean(run.paused());
    w.key("game");
    write_game_state(w, run);

    // Every named entity, in the scene's order: its own transform (relative to its parent) and where it is in the world.
    const auto snapshot = run.scene().snapshot();
    w.key("entities").begin_array();
    for (const auto &e : snapshot.entities) {
        if (e.name.empty()) continue;
        const auto &t = e.transform;
        w.begin_object();
        w.key("id").unsigned_integer(e.id);
        w.key("name").string(e.name);
        w.key("parent").unsigned_integer(e.parent);
        w.key("position");
        vec3(w, t.position.x, t.position.y, t.position.z);
        w.key("rotation").begin_array().number(t.rotation.x).number(t.rotation.y).number(t.rotation.z).number(t.rotation.w).end_array();
        w.key("scale");
        vec3(w, t.scale.x, t.scale.y, t.scale.z);
        w.key("world");
        if (const auto world = run.scene().world_transform(e.id)) origin(w, *world);
        else w.null();
        w.end_object();
    }
    w.end_array();

    // Each script instance with what its declared properties hold now.
    w.key("scripts").begin_array();
    if (auto *scripts = run.scripts()) {
        const auto &runtime = scripts->runtime();
        for (const auto id : runtime.instances()) {
            const auto record = run.scene().inspect(id);
            w.begin_object();
            w.key("entity").unsigned_integer(id);
            w.key("name").string(record ? record->name : std::string());
            w.key("script").string(runtime.script_of(id));
            w.key("enabled").boolean(runtime.enabled(id));
            w.key("properties").begin_object();
            for (const auto &p : runtime.properties(id)) {
                w.key(p.name);
                if (const auto now = source.field ? source.field(id, p.name) : runtime.field(id, p.name)) value(w, *now);
                else w.null();
            }
            w.end_object();
            w.end_object();
        }
    }
    w.end_array();

    // Every animator posed now, in the scene's order (Milestone 11): its graph's state (null without a graph; "" while a
    // clip a script or the game played holds it), the clip it reports, the one fading out, and the graph's parameters.
    w.key("animators").begin_array();
    for (const auto &e : snapshot.entities) {
        if (!e.components.animator) continue;
        const auto status = run.animation().status(e.id);
        if (!status) continue;
        w.begin_object();
        w.key("entity").unsigned_integer(e.id);
        w.key("name").string(e.name);
        w.key("state");
        if (status->graph) w.string(status->state);
        else w.null();
        w.key("clip").string(status->clip);
        w.key("time").number(status->time);
        w.key("fading_from").string(status->fading_from);
        w.key("fade").number(status->fade);
        w.key("parameters").begin_object();
        for (const auto &p : status->params) {
            w.key(p.name);
            if (p.type == assets::AnimParamType::Float) w.number(p.value);
            else w.boolean(p.value != 0);
        }
        w.end_object();
        w.end_object();
    }
    w.end_array();

    // Script errors: how many since the program started, and the newest (at most the 64 the game keeps) with their text.
    w.key("script_error_count").unsigned_integer(source.script_error_count);
    w.key("script_errors").begin_array();
    static const std::vector<scripting::ScriptError> no_errors;
    for (const auto &e : source.recent_script_errors ? *source.recent_script_errors : no_errors) {
        w.begin_object();
        w.key("script").string(e.script);
        w.key("line").integer(e.line);
        w.key("message").string(e.message);
        w.key("callback").string(e.callback);
        w.key("entity").unsigned_integer(e.entity);
        w.key("text").string(script_error_line(e).substr(std::string_view("script_error=").size()));
        w.end_object();
    }
    w.end_array();
    // The scene's issues never shrink while it plays: the newest 64 only, as for script errors, so a run that fails the
    // same way each tick does not write ever longer lines.
    const auto &issues = run.issues();
    w.key("issue_count").unsigned_integer(issues.size());
    w.key("issues").begin_array();
    for (std::size_t i = issues.size() > max_listed ? issues.size() - max_listed : 0; i < issues.size(); ++i) w.string(issues[i]);
    w.end_array();
    w.key("content_problems").begin_array();
    if (source.content_problems)
        for (const auto &problem : *source.content_problems) w.string(problem);
    w.end_array();
    w.key("physics_error").string(run.physics_error());
    // Only a run with a driver has this (the interaction proof), so other games' states stay as they were.
    if (const auto *driver = run.driver()) {
        w.key("driver").begin_object();
        for (const auto &[name, now] : driver->state()) {
            w.key(name);
            if (const auto *number = std::get_if<double>(&now)) w.number(*number);
            else w.string(std::get<std::string>(now));
        }
        w.end_object();
    }
    w.end_object();
}

std::string state_json(std::uint64_t tick, const PlayerGame &game) {
    JsonWriter w;
    write_state(w, tick, game);
    return w.text();
}

Result<void> begin_headless(PlayerGame &game) {
    // Each frame follows a whole tick: drawn as that tick left it, not between it and the one before.
    game.set_interpolation(false);
    if (game.screen() == Screen::Start)
        if (const auto played = game.choose(Choice::Play); !played) return played.error();
    return {};
}

Result<renderer::Frame> headless_tick(PlayerGame &game, const TickInput &given, double aspect) {
    // As the window's loop: the mouse's look and the keys, the update, then the view and the frame.
    if (auto *g = game.game(); g && game.screen() == Screen::Playing && (given.look_x != 0 || given.look_y != 0)) g->look(given.look_x, given.look_y);
    game.set_input(given.input);
    game.update(runtime::PlaySession::fixed_step);
    if (auto *g = game.game()) g->update_view();
    return game.frame(aspect);
}

Result<void> run_headless(PlayerGame &game, const HeadlessOptions &options, std::ostream &state_lines) {
    if (options.ticks == 0) return fail(ErrorCode::InvalidArgument, "A headless run needs at least one tick");
    if (options.capture && (options.capture_tick == 0 || options.capture_tick > options.ticks))
        return fail(ErrorCode::InvalidArgument, "The capture tick must be from 1 to " + std::to_string(options.ticks));
    const auto said = [&] {
        for (const auto &m : game.take_messages())
            if (options.message) options.message(m);
    };
    if (const auto begun = begin_headless(game); !begun) return begun;
    said();
    for (std::uint64_t tick = 1; tick <= options.ticks; ++tick) {
        auto frame = headless_tick(game, options.input.at(tick), options.aspect);
        said();
        if ((options.state_every > 0 && tick % options.state_every == 0) || tick == options.ticks) {
            state_lines << state_json(tick, game) << '\n';
            if (!state_lines) return fail(ErrorCode::Internal, "The state could not be written");
        }
        if (options.capture && tick == options.capture_tick) {
            if (!frame) return fail(frame.error().code, "Tick " + std::to_string(tick) + " has no frame to capture: " + frame.error().message);
            if (auto captured = options.capture(game, frame.value()); !captured) return captured;
        }
    }
    state_lines.flush();
    return {};
}

} // namespace engine::player
