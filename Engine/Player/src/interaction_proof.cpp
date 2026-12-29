#include <engine/player/interaction_proof.h>
#include <engine/gameplay/character_mover.h>
#include <engine/gameplay/third_person_camera.h>
#include <algorithm>
#include <cmath>

namespace engine::player {
namespace {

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

} // namespace

void ProofKeys::begin_afresh() { *this = {}; }

void ProofKeys::tick(runtime::PlaySession &run, const gameplay::InputFrame &input) {
    auto *things = run.interactions();
    const auto *game = run.game();
    if (!things || !game) return;
    const EntityId person = game->controlled();
    first_person_ = game->player() == person;
    const auto doing = things->actor(person).body;
    if (input.went_down("View").value_or(false) && (!doing.object || doing.step == gameplay::InteractionStep::Loop)) other_view(run);
}

void ProofKeys::take_seat(runtime::PlaySession &run) {
    const auto seat = std::exchange(seat_, std::nullopt);
    const auto holds = std::exchange(holds_, {});
    auto *things = run.interactions();
    if (!things) return;
    for (const auto &h : holds)
        if (!things->hold(run.game()->controlled(), things->find(h.thing), h.hand, h.quarter)) run.report_issue("Interaction proof: \"" + h.thing + "\" could not be held again in the other view");
    if (!seat) return;
    if (!things->resume(run.game()->controlled(), things->find(seat->object), seat->action)) run.report_issue("Interaction proof: the seat could not be taken again in the other view");
    run.pause();
    for (int i = 0; i < 2; ++i) (void)run.step(); // Frames are drawn between the last two.
    run.resume();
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
        if (!data->carry(assets::ObjectCarry::Where::Hand)) continue;
        if (const auto by = things.held(id)) {
            if (by->actor == person) c.holds.push_back({interact->key, by->hand, by->quarter});
        } else c.lies.push_back({interact->key, run.scene().parent_of(id).value_or(0), run.scene().local_transform(id).value_or(Transform{})});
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
        if (e.components.interact)
            for (const auto &l : c->lies) // What it lies in has the same number in both scenes: one script writes them.
                if (e.components.interact->key == l.thing) {
                    e.parent = l.parent;
                    e.transform = l.transform;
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
    holds_ = c->holds;
}

} // namespace engine::player
