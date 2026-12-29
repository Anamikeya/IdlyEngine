#include <engine/player/interaction_proof.h>
#include <engine/gameplay/character_mover.h>
#include <engine/gameplay/third_person_camera.h>
#include <algorithm>
#include <cmath>

namespace engine::player {
namespace {

using gameplay::InteractionRefusal;
using gameplay::InteractionStep;

constexpr double reach = 1.9;     // m from the person to what they use, across the floor.
constexpr int note_time = 150;    // Ticks a note stays.
constexpr int twice_in_haste = 15; // Ticks in which a second press means the first.

double flat(physics::Vec3 a, physics::Vec3 b) { return std::hypot(double(a.x) - double(b.x), double(a.z) - double(b.z)); }

// How the person looks. In first person a look between two ticks is in the scene only once the host has drawn a frame, so it is
// asked of the game: the same input has to give the same state at any frame rate.
struct Look {
    double yaw = 0, pitch = 0;
};
std::optional<Look> look_of(const runtime::PlaySession &run) {
    const auto &game = *run.game();
    if (const auto view = game.player_view()) return Look{view->yaw, view->pitch};
    const auto t = run.scene().world_transform(game.third_person_camera_entity());
    if (!t) return std::nullopt;
    return Look{std::atan2(t->matrix[8], t->matrix[10]), std::asin(std::clamp(-t->matrix[9], -1.0, 1.0))};
}

// What a person goes by to say how near an action is: where the hand goes, or the body.
std::optional<physics::Vec3> place_of(const gameplay::Interactions &things, EntityId object, const assets::ObjectAction &action) {
    const auto at = [&](const std::string &name) {
        const auto p = things.point(object, name);
        return p ? std::optional(p->at) : std::nullopt;
    };
    if (!action.hands.empty()) return at(action.hands[0].points[0]);
    return action.hold.empty() ? std::nullopt : at(action.hold);
}

} // namespace

void ProofKeys::begin_afresh() { *this = {}; }

void ProofKeys::tick(runtime::PlaySession &run, const gameplay::InputFrame &input) {
    auto *things = run.interactions();
    const auto *game = run.game();
    if (!things || !game) return;
    const EntityId person = game->controlled();
    first_person_ = game->player() == person;
    ++ticks_;
    const auto went_down = [&](std::string_view name) { return input.went_down(name).value_or(false); };
    const bool use = went_down("Interact"), other = went_down("Other");
    const auto doing = things->actor(person);
    const bool settled = !doing.body.object || doing.body.step == InteractionStep::Loop;
    choose(run);
    if (went_down("View") && settled) other_view(run);
    else if (doing.body.object) {
        if (use && (settled || ticks_ - began_ > twice_in_haste)) (void)things->leave(person);
    } else if (const std::size_t which = use ? 0 : 1; use || other) {
        if (offers_[which].object) {
            (void)things->use(person, offers_[which].object, offers_[which].action);
            began_ = ticks_;
        } else if (use && !refused_.empty()) {
            note_ = refused_;
            note_ticks_ = note_time;
        }
    }
    note_ticks_ = std::max(note_ticks_ - 1, 0);
    // What the engine itself has to say, as "Somebody is in the way".
    if (const auto hud = game->hud(); hud.last_event_age < 1.0 / 30 && !hud.last_event.empty()) {
        note_ = hud.last_event;
        note_ticks_ = note_time;
    }
    hint(run);
}

void ProofKeys::take_seat(runtime::PlaySession &run) {
    const auto seat = std::exchange(seat_, std::nullopt);
    auto *things = run.interactions();
    if (!seat || !things) return;
    if (!things->resume(run.game()->controlled(), things->find(seat->object), seat->action)) run.report_issue("Interaction proof: the seat could not be taken again in the other view");
    run.pause();
    for (int i = 0; i < 2; ++i) (void)run.step(); // Frames are drawn between the last two.
    run.resume();
}

// The nearest thing that is not behind the person and has something to do; what it has, in the order of its file.
void ProofKeys::choose(runtime::PlaySession &run) {
    offers_ = {};
    refused_.clear();
    auto &things = *run.interactions();
    const EntityId person = run.game()->controlled();
    const auto status = run.game()->character_status(person);
    const auto look = look_of(run);
    if (!status || !look || things.actor(person).body.object) return;
    struct Candidate {
        double score = 0;
        EntityId object = 0;
    };
    std::vector<Candidate> found;
    for (const EntityId id : things.objects()) {
        const auto data = things.data(id);
        double best = 1e9;
        for (std::size_t i = 0; data && i < data->actions.size(); ++i) {
            const auto at = place_of(things, id, data->actions[i]);
            if (!at) continue;
            const double away = std::max(flat(*at, status->place.feet), 1e-6);
            const double ahead = -((double(at->x) - double(status->place.feet.x)) * std::sin(look->yaw) + (double(at->z) - double(status->place.feet.z)) * std::cos(look->yaw)) / away;
            if (away <= reach && (ahead >= 0.2 || away <= 0.9)) best = std::min(best, away + 0.8 * (1 - ahead));
        }
        if (best < 1e9) found.push_back({best, id});
    }
    std::ranges::stable_sort(found, {}, &Candidate::score);
    EntityId nearest = 0;
    for (const auto &candidate : found) {
        for (const auto &action : things.data(candidate.object)->actions) {
            const auto answer = things.can(person, candidate.object, action.id);
            if (answer) {
                if (auto &offer = offers_[offers_[0].object ? 1 : 0]; !offer.object) offer = {candidate.object, action.id, action.text};
            } else if (refused_.empty() && answer.refusal != InteractionRefusal::Unavailable) refused_ = action.text + ": " + answer.text;
        }
        if (offers_[0].object || !refused_.empty()) {
            nearest = candidate.object;
            break;
        }
    }
    if (offers_[0].object) refused_.clear();
    // With nothing more to do there, the other key is for the next thing: the chair beside the table's edge, the switch by the door.
    for (const auto &candidate : found) {
        if (offers_[1].object) break;
        if (candidate.object == nearest) continue;
        for (const auto &action : things.data(candidate.object)->actions)
            if (!offers_[1].object && action.kind == assets::ObjectAction::Kind::Once && things.can(person, candidate.object, action.id)) offers_[1] = {candidate.object, action.id, action.text};
    }
}

void ProofKeys::hint(const runtime::PlaySession &run) {
    prompts_.clear();
    const auto &things = *run.interactions();
    const auto doing = things.actor(run.game()->controlled()).body;
    if (note_ticks_ > 0) prompts_.emplace_back("", note_);
    if (doing.object && doing.step != InteractionStep::Loop) {
        const auto data = things.data(doing.object);
        const auto *action = data ? data->action(doing.action) : nullptr;
        const bool stay = action && action->kind == assets::ObjectAction::Kind::Stay;
        if (doing.step == InteractionStep::Approach || doing.step == InteractionStep::Align) prompts_.emplace_back("Interact", "Stop (or move)");
        else if (stay && doing.step == InteractionStep::Leave) prompts_.emplace_back("", "Getting up");
        else if (stay) {
            if (doing.leaving) prompts_.emplace_back("", "Getting up again as soon as you sit");
            else prompts_.emplace_back("Interact", "Get up again (or move)");
        } else if (doing.leaving) prompts_.emplace_back("", "Stopping as soon as this is done");
        else if (!doing.then.empty()) prompts_.emplace_back("Interact", "Stop once this is done (or move)");
        else prompts_.emplace_back("", action ? action->text : "");
        return;
    }
    if (doing.object) prompts_.emplace_back("Interact", "Get up (or move)");
    else {
        if (!refused_.empty() && note_ticks_ == 0) prompts_.emplace_back("", refused_);
        for (std::size_t i = 0; i < 2; ++i)
            if (offers_[i].object) prompts_.emplace_back(i ? "Other" : "Interact", offers_[i].name);
    }
    prompts_.emplace_back("View", first_person_ ? "See yourself from outside" : "See through your own eyes");
}

void ProofKeys::other_view(runtime::PlaySession &run) {
    const auto &things = *run.interactions();
    const EntityId person = run.game()->controlled();
    const auto status = run.game()->character_status(person);
    const auto look = look_of(run);
    if (!status || !look) return;
    Carried c;
    for (const EntityId id : things.objects()) {
        const auto data = things.data(id);
        const auto *interact = run.scene().view(id)->get<InteractComponent>();
        if (!data || interact->key.empty()) continue;
        std::vector<assets::ObjectValue> values;
        for (const auto &state : data->states) // One that follows another's starts as that one does.
            if (std::ranges::find(interact->links, state.name, &ObjectLink::state) == interact->links.end()) values.push_back({state.name, things.state(id, state.name).value_or("")});
        c.states.emplace_back(interact->key, std::move(values));
    }
    c.place = status->place;
    const auto doing = things.actor(person).body;
    if (doing.object) c.seat = Seat{doing.key, doing.action};
    // They go on looking the way they looked; seated, the way they face.
    c.yaw = c.seat ? gameplay::view_of_facing(c.place.facing) : look->yaw;
    c.pitch = first_person_ ? -0.24 : -0.2;
    if (!c.seat && !first_person_) c.place.facing = gameplay::facing_of_view(c.yaw);
    if (const auto asked = run.load_scene(first_person_ ? "Scenes/third_person.scene" : "Scenes/first_person.scene"); !asked) run.report_issue("Interaction proof: " + asked.error().message);
    else carried_ = std::move(c);
}

void ProofKeys::carry_into(SceneSnapshot &scene) {
    const auto c = std::exchange(carried_, std::nullopt);
    if (!c) return;
    for (auto &e : scene.entities) {
        auto &t = e.transform;
        if (e.components.interact)
            for (const auto &[key, values] : c->states)
                if (e.components.interact->key == key) {
                    e.components.interact->states.clear();
                    for (const auto &v : values) e.components.interact->states.push_back({v.state, v.value});
                }
        if (e.name == "Player") {
            t.position = {double(c->place.feet.x), double(c->place.feet.y), double(c->place.feet.z)};
            if (e.components.animator) t.rotation = {0, std::sin(c->place.facing / 2), 0, std::cos(c->place.facing / 2)};
        }
        if (e.components.camera) {
            const double sy = std::sin(c->yaw / 2), cy = std::cos(c->yaw / 2), sx = std::sin(c->pitch / 2), cx = std::cos(c->pitch / 2);
            t.rotation = {cy * sx, sy * cx, -sy * sx, cy * cx};
        }
    }
    seat_ = c->seat;
}

} // namespace engine::player
