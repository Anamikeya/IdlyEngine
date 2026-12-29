// The headless runner's loop and its state JSON (Milestone 10, slice 1).
#include "input_checks.h"
#include <engine/player/headless.h>
#include <engine/player/run_logs.h>
#include <string>
#include <type_traits>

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

// Milestone 14: who is doing what with which thing, and how the things are.
void write_interactions(JsonWriter &w, const Scene &scene, const gameplay::Interactions &things, const gameplay::InteractionChooser *chooser) {
    const auto named = [&](EntityId id) {
        const auto record = scene.inspect(id);
        w.key("entity").unsigned_integer(id);
        w.key("name").string(record ? record->name : std::string());
    };
    const auto key_of = [&](EntityId id) {
        const auto view = scene.view(id);
        const auto *interact = view ? view->get<InteractComponent>() : nullptr;
        return interact ? interact->key : std::string();
    };
    const auto states = [&](EntityId id) {
        w.key("states").begin_object();
        if (const auto data = things.data(id))
            for (const auto &state : data->states) w.key(state.name).string(things.state(id, state.name).value_or(""));
        w.end_object();
    };
    const auto activity = [&](const gameplay::InteractionActivity &a, const std::optional<gameplay::InteractionPage> &page) {
        if (!a.object) {
            w.null();
            return;
        }
        w.begin_object();
        w.key("object").string(a.key);
        w.key("entity").unsigned_integer(a.object);
        w.key("action").string(a.action);
        w.key("step").string(gameplay::to_string(a.step));
        w.key("ticks").unsigned_integer(a.ticks);
        w.key("leaving").boolean(a.leaving);
        if (page && page->object == a.object) { // Slice 3b: only of what is being read.
            w.key("page").unsigned_integer(page->number);
            w.key("pages").unsigned_integer(page->count);
        }
        w.end_object();
    };
    std::set<EntityId> people;
    for (const auto &actor : things.actors())
        if (scene.contains(actor.entity)) people.insert(actor.entity);
    for (const EntityId id : scene.with<InteractComponent>())
        if (const auto data = things.data(id); data && data->character) people.insert(id);
    w.begin_object();
    w.key("actors").begin_array();
    for (const EntityId id : people) {
        const auto actor = things.actor(id);
        w.begin_object();
        named(id);
        w.key("posture").string(actor.posture);
        w.key("body");
        const auto page = things.reading(id);
        activity(actor.body, page);
        w.key("hands");
        activity(actor.hands, page);
        w.key("holding").begin_object(); // Slice 3a: what is in the hands, by its key.
        for (std::size_t h = 0; h < 2; ++h) {
            w.key(h == 0 ? "left" : "right");
            if (!actor.holding[h]) w.null();
            else w.string(key_of(actor.holding[h]));
        }
        w.end_object();
        states(id);
        w.key("refused");
        if (actor.last) w.null();
        else w.begin_object().key("why").string(gameplay::to_string(actor.last.refusal)).key("text").string(actor.last.text).end_object();
        w.end_object();
    }
    w.end_array();
    w.key("objects").begin_array();
    for (const EntityId id : things.objects()) {
        const auto view = scene.view(id);
        const auto *interact = view ? view->get<InteractComponent>() : nullptr;
        w.begin_object();
        named(id);
        w.key("key").string(interact ? interact->key : std::string());
        states(id);
        if (const auto data = things.data(id); data && data->carry(assets::ObjectCarry::Where::Hand)) {
            const auto by = things.held(id);
            w.key("held_by");
            if (by) w.unsigned_integer(by->actor);
            else w.null();
            const auto in = things.lies_in(id);
            w.key("lies_in");
            if (in && !in->place.empty()) w.begin_object().key("key").string(key_of(in->object)).key("place").string(in->place).end_object();
            else w.null();
        }
        w.key("reserved").begin_array();
        for (const auto &r : things.reservations()) {
            if (r.object != id) continue;
            using What = gameplay::InteractionReservation::What;
            w.begin_object();
            w.key("what").string(r.what == What::Point ? "point" : r.what == What::State ? "state" : "part");
            w.key("name").string(r.name);
            w.key("actor").unsigned_integer(r.actor);
            w.end_object();
        }
        w.end_array();
        w.end_object();
    }
    w.end_array();
    // What a keeper would keep of the scene now (slice 3b): Interactions::remember().
    w.key("remembered").begin_object();
    for (const auto &[name, value] : things.remember().values) w.key(name).string(value);
    w.end_object();
    // What the played character's Interact is for, and the lines a player reads (slice 2d).
    if (chooser) {
        const auto &offer = chooser->offer();
        w.key("target");
        if (offer.target) w.begin_object().key("entity").unsigned_integer(offer.target).key("key").string(offer.key).end_object();
        else w.null();
        w.key("offers").begin_array();
        for (const auto &line : offer.lines) {
            w.begin_object();
            w.key("entity").unsigned_integer(line.object);
            w.key("action").string(line.action);
            w.key("text").string(line.text);
            w.key("why_not");
            if (line.why.empty()) w.null();
            else w.string(line.why);
            w.key("marked").boolean(line.marked);
            w.end_object();
        }
        w.end_array();
        w.key("way_out");
        if (offer.way_out.empty()) w.null();
        else w.begin_object().key("text").string(offer.way_out).key("marked").boolean(offer.way_out_marked).end_object();
        w.key("suspended").boolean(chooser->suspended());
    }
    w.end_object();
}

} // namespace

std::string no_object(const gameplay::Interactions &things, const Scene &scene, const std::string &key) {
    std::vector<std::string> keys;
    for (const EntityId id : things.objects())
        if (const auto view = scene.view(id))
            if (const auto *interact = view->get<InteractComponent>(); interact && !interact->key.empty()) keys.push_back(interact->key);
    const std::string text = "there is no object with the key \"" + key + "\"";
    if (keys.empty()) return text + ": the scene's objects have no keys";
    if (const std::string hint = did_you_mean(key, keys); !hint.empty()) return text + hint;
    std::string some;
    for (std::size_t i = 0; i < keys.size() && i < 12; ++i) some += (i ? ", \"" : "\"") + keys[i] + "\"";
    return text + ": there are " + some + (keys.size() > 12 ? " and others" : "");
}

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
    // Only a scene with objects has this, so other games' states stay as they were.
    if (const auto *things = run.interactions()) {
        w.key("interactions");
        write_interactions(w, run.scene(), *things, run.chooser());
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

Result<void> headless_use(PlayerGame &game, const TickInput &given, const std::function<void(const std::string &)> &refused) {
    for (const auto &use : given.uses) {
        const auto error = [&](const std::string &what) { return fail(ErrorCode::NotFound, "line " + std::to_string(use.line) + ": " + what); };
        auto *things = game.run().interactions();
        const auto &scene = game.run().scene();
        if (!things) return error("the scene has nothing that can be used: no entity has an Interact component");
        const EntityId object = things->find(use.object);
        if (!object) return error(no_object(*things, scene, use.object));
        const auto data = things->data(object);
        if (data && !data->action(use.action)) {
            std::vector<std::string> names;
            for (const auto &action : data->actions) names.push_back(action.id);
            std::string all;
            for (const auto &name : names) all += (all.empty() ? "" : ", ") + name;
            return error("the object \"" + use.object + "\" has no action '" + use.action + "': " + (all.empty() ? "it has none" : "it has " + all) + did_you_mean(use.action, names));
        }
        const auto *g = game.game();
        EntityId actor = 0;
        if (use.actor.empty()) {
            actor = g ? g->controlled() : 0;
            if (!actor) return error("nobody is played here: say who does it, as use \"" + use.object + "\" " + use.action + " as \"Ann\"");
        } else {
            std::vector<std::string> names;
            std::size_t found = 0;
            scene.for_each([&](const EntityView &e) {
                if (!g || !g->is_character(e.id())) return;
                names.push_back(e.name());
                if (e.name() != use.actor) return;
                actor = e.id();
                ++found;
            });
            if (!found) return error("there is no character named \"" + use.actor + "\"" + did_you_mean(use.actor, names));
            if (found > 1) return error(std::to_string(found) + " characters are named \"" + use.actor + "\"");
        }
        if (const auto answer = things->use(actor, object, use.action); !answer && refused)
            refused("line " + std::to_string(use.line) + ": " + scene.inspect(actor)->name + " did not begin '" + use.action + "' on \"" + use.object + "\": " + gameplay::to_string(answer.refusal) + ", " + answer.text);
    }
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
    std::optional<InputChecks> checks;
    if (!options.input.checks().empty()) checks.emplace(game, options.input.checks(), options.message);
    // What the game said, and the input's `expect` lines after that tick; an error ends the run.
    const auto look = [&](std::uint64_t tick) -> Result<void> {
        if (checks) {
            const auto wrong = checks->after(tick);
            if (wrong.empty()) return {};
            state_lines << state_json(tick, game) << '\n';
            state_lines.flush();
            return fail(ErrorCode::Conflict, wrong);
        }
        for (const auto &m : game.take_messages())
            if (options.message) options.message(m);
        return {};
    };
    if (const auto begun = begin_headless(game); !begun) return begun;
    if (const auto seen = look(0); !seen) return seen;
    for (std::uint64_t tick = 1; tick <= options.ticks; ++tick) {
        const auto given = options.input.at(tick);
        if (const auto used = headless_use(game, given, options.message); !used) return used;
        auto frame = headless_tick(game, given, options.aspect);
        if (const auto seen = look(tick); !seen) return seen;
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
    if (checks)
        if (const auto wrong = checks->undecided(); !wrong.empty()) return fail(ErrorCode::Conflict, wrong);
    return {};
}

} // namespace engine::player
