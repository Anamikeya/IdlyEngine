#include "interaction_figures.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace engine::runtime {
namespace {

using animation::ActionSlot;
using animation::Hand;
using gameplay::CharacterPlace;
constexpr double pi = std::numbers::pi, degrees = pi / 180;

struct V {
    double x = 0, y = 0, z = 0;
};
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, double s) { return {a.x * s, a.y * s, a.z * s}; }
V mix(V a, V b, double t) { return a + (b - a) * t; }
double flat(V a) { return std::hypot(a.x, a.z); }
double length(V a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
using Q = std::array<double, 4>;
Q operator*(const Q &a, const Q &b) {
    return {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
}
Q back(const Q &q) { return {-q[0], -q[1], -q[2], q[3]}; }
Q unit(const Q &q) {
    const double l = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    return {q[0] / l, q[1] / l, q[2] / l, q[3] / l};
}
Q about_x(double a) { return {std::sin(a / 2), 0, 0, std::cos(a / 2)}; }
Q about_y(double a) { return {0, std::sin(a / 2), 0, std::cos(a / 2)}; }
V turned(const Q &q, V v) {
    const V u{q[0], q[1], q[2]};
    const V t{2 * (u.y * v.z - u.z * v.y), 2 * (u.z * v.x - u.x * v.z), 2 * (u.x * v.y - u.y * v.x)};
    return v + t * q[3] + V{u.y * t.z - u.z * t.y, u.z * t.x - u.x * t.z, u.x * t.y - u.y * t.x};
}
Q slerp(const Q &a, Q b, double t) {
    double d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    if (d < 0) {
        d = -d;
        for (auto &v : b) v = -v;
    }
    double wa = 1 - t, wb = t;
    if (d < 0.9999) {
        const double angle = std::acos(std::min(d, 1.0)), s = std::sin(angle);
        wa = std::sin((1 - t) * angle) / s;
        wb = std::sin(t * angle) / s;
    }
    return unit({wa * a[0] + wb * b[0], wa * a[1] + wb * b[1], wa * a[2] + wb * b[2], wa * a[3] + wb * b[3]});
}
// A joint or an entity without its scale, which is the same on every axis.
struct Frame {
    V at;
    Q turn{0, 0, 0, 1};
    double scale = 1;
};
template <typename Matrix> Frame frame_of(const Matrix &m) {
    Frame f;
    f.at = {double(m[12]), double(m[13]), double(m[14])};
    const double s = f.scale = std::max(length({double(m[0]), double(m[1]), double(m[2])}), 1e-9);
    const double x0 = double(m[0]) / s, x1 = double(m[1]) / s, x2 = double(m[2]) / s, y0 = double(m[4]) / s, y1 = double(m[5]) / s, y2 = double(m[6]) / s,
                 z0 = double(m[8]) / s, z1 = double(m[9]) / s, z2 = double(m[10]) / s;
    if (const double trace = x0 + y1 + z2; trace > 0) f.turn = unit({y2 - z1, z0 - x2, x1 - y0, 1 + trace});
    else if (x0 > y1 && x0 > z2) f.turn = unit({1 + x0 - y1 - z2, y0 + x1, z0 + x2, y2 - z1});
    else if (y1 > z2) f.turn = unit({y0 + x1, 1 + y1 - x0 - z2, z1 + y2, z0 - x2});
    else f.turn = unit({z0 + x2, z1 + y2, 1 + z2 - x0 - y1, x1 - y0});
    return f;
}
Frame operator*(const Frame &a, const Frame &b) { return {a.at + turned(a.turn, b.at * a.scale), a.turn * b.turn, a.scale * b.scale}; }
Frame frame_of(const CharacterPlace &p) { return {{double(p.feet.x), double(p.feet.y), double(p.feet.z)}, about_y(p.facing), 1}; }
Frame inverse(const Frame &f) { return {turned(back(f.turn), f.at) * (-1 / f.scale), back(f.turn), 1 / f.scale}; }
animation::Matrix matrix_of(const Frame &f) {
    const V x = turned(f.turn, {f.scale, 0, 0}), y = turned(f.turn, {0, f.scale, 0}), z = turned(f.turn, {0, 0, f.scale});
    return {x.x, x.y, x.z, 0, y.x, y.y, y.z, 0, z.x, z.y, z.z, 0, f.at.x, f.at.y, f.at.z, 1};
}
double ease(double s) {
    s = std::clamp(s, 0.0, 1.0);
    return s * s * (3 - 2 * s);
}

} // namespace

EntityId animated_entity(const Scene &scene, EntityId character) {
    std::vector<EntityId> waiting{character};
    for (std::size_t i = 0; i < waiting.size(); ++i) {
        const auto view = scene.view(waiting[i]);
        if (!view) continue;
        if (view->get<AnimatorComponent>()) return waiting[i];
        if (const auto *children = scene.children_of(waiting[i])) waiting.insert(waiting.end(), children->begin(), children->end());
    }
    return 0;
}

// What a character's file and clips say of its body. Places are in the character's own space, from its feet.
struct InteractionFigures::Body {
    struct Stance {
        std::array<Frame, 2> feet;
    };
    std::shared_ptr<const assets::ObjectData> file;
    std::shared_ptr<const animation::ClipSet> clips;
    std::shared_ptr<const animation::CharacterRig> rig; // Null: no arms, or they do not fit.
    Frame model; // Where the model stands in the character.
    bool legs = false;
    std::array<std::string, 2> thighs, shins, feet;
    std::array<std::size_t, 2> hip_joints{}, foot_joints{};
    std::array<double, 2> long_legs{};
    std::array<V, 2> balls{}; // Where a foot rolls, from its ankle in its own frame.
    std::array<Frame, 2> hands{}; // At rest: the palm and its grip.
    Stance standing;

    std::optional<Stance> stance(const std::string &clip) const {
        const auto found = clips->find(clip);
        const auto pose = found ? animation::clip_pose(*clips, *found, 0) : nullptr;
        if (!pose) return std::nullopt;
        Stance out;
        for (std::size_t i = 0; i < 2; ++i) out.feet[i] = model * frame_of((*pose)[foot_joints[i]]);
        return out;
    }
};

struct InteractionFigures::Figure {
    EntityId animator = 0;
    std::shared_ptr<const Body> body;
    std::uint64_t clip = 0, upper = 0; // Their serials: which one plays.
    bool clip_stopped = false, upper_stopped = false;
    struct HandShown {
        bool on = false, contact = false;
        std::uint64_t serial = 0;
    };
    std::array<HandShown, 2> hands;
    // The feet. While the character is held each stands in its place, or is on a step to the next.
    struct Foot {
        V at, from, to;
        Q turn{0, 0, 0, 1}, from_turn{0, 0, 0, 1}, to_turn{0, 0, 0, 1};
        double lift = 0;
        int ticks = 0, n = 0; // 0 ticks: it stands.
    };
    std::array<Foot, 2> feet;
    std::array<V, 2> carried;
    double legs = 0;
    bool held = false, hanging = false, going = false;
    std::string seat; // Whose stance this is.
    std::optional<Body::Stance> seated;
    [[nodiscard]] bool idle() const { return !clip && !upper && !hands[0].on && !hands[1].on && legs <= 0 && !held; }
};

InteractionFigures::InteractionFigures(PlaySession &run, GameContent &content) : run_(run), content_(content) {}
InteractionFigures::~InteractionFigures() = default;

std::shared_ptr<const InteractionFigures::Body> InteractionFigures::body_of(EntityId character, EntityId animator) {
    const auto file = run_.interactions()->data(character);
    const auto record = run_.scene().inspect(animator);
    const auto status = run_.game() ? run_.game()->character_status(character) : std::nullopt;
    const auto world = run_.scene().world_transform(animator);
    std::string problem;
    const auto clips = record ? content_.clips_for(*record, problem) : nullptr;
    if (!clips || !status || !world) return nullptr;
    if (!bodies_.contains(character)) std::erase_if(bodies_, [&](const auto &entry) { return !run_.scene().contains(entry.first); });
    auto &kept = bodies_[character];
    if (kept && kept->file == file && kept->clips == clips) return kept;
    auto body = std::make_shared<Body>();
    body->file = file;
    body->clips = clips;
    body->model = inverse(frame_of(status->place)) * frame_of(world->matrix);
    const auto complain = [&](const std::string &why) {
        if (told_.emplace(file.get(), clips.get(), why).second)
            run_.report_issue("Interactions: the character file of '" + run_.scene().inspect(character)->name + "' does not fit its model: " + why);
    };
    const auto *spec = file && file->character ? &*file->character : nullptr;
    // A first-person player's body does not turn with its view, so nothing of it is placed.
    if (!spec || run_.game()->player() == character) return kept = std::move(body);
    if (const auto &arm = spec->left_arm) {
        animation::CharacterSpec c;
        const auto narrow = [](const assets::ObjectVector &v) { return std::array<float, 3>{float(v[0]), float(v[1]), float(v[2])}; };
        c.upper_body = spec->upper_body;
        c.left = {arm->upper, arm->fore, arm->hand, narrow(arm->bend), narrow(arm->palm), narrow(arm->fingers), narrow(arm->faces)};
        c.left_mark = spec->left_mark;
        c.right_mark = spec->right_mark;
        if (auto built = animation::CharacterRig::build(clips->rig(), c)) body->rig = std::move(built.value());
        else complain(built.error().message);
    }
    if (const auto &leg = spec->left_leg) {
        const auto stand = clips->find(leg->stand);
        const auto pose = stand ? animation::clip_pose(*clips, *stand, 0) : nullptr;
        bool good = pose != nullptr;
        if (!good) complain("it has no clip \"" + leg->stand + "\" to stand in");
        for (std::size_t i = 0; good && i < 2; ++i) {
            const auto name = [&](std::string joint) {
                if (i == 1) joint.replace(joint.find(spec->left_mark), spec->left_mark.size(), spec->right_mark);
                return joint;
            };
            body->thighs[i] = name(leg->thigh);
            body->shins[i] = name(leg->shin);
            body->feet[i] = name(leg->foot);
            const auto &rig = *clips->rig();
            const auto thigh = rig.find_joint(body->thighs[i]), shin = rig.find_joint(body->shins[i]), foot = rig.find_joint(body->feet[i]), toe = rig.find_joint(name(leg->toe));
            if (!thigh || !shin || !foot || !toe) {
                complain("it has no joint \"" + (!thigh ? body->thighs[i] : !shin ? body->shins[i] : !foot ? body->feet[i] : name(leg->toe)) + "\"");
                good = false;
                break;
            }
            body->hip_joints[i] = *thigh;
            body->foot_joints[i] = *foot;
            const auto at = [&](std::size_t joint) { return body->model * frame_of((*pose)[joint]); };
            const Frame hip = at(*thigh), knee = at(*shin), ankle = at(*foot), ball = at(*toe);
            body->long_legs[i] = length(knee.at - hip.at) + length(ankle.at - knee.at);
            body->balls[i] = turned(back(ankle.turn), ball.at - ankle.at);
            body->standing.feet[i] = ankle;
        }
        body->legs = good;
        if (body->rig && pose)
            for (std::size_t i = 0; i < 2; ++i) {
                const auto &arm = body->rig->arm(Hand(i));
                const Frame wrist = body->model * frame_of((*pose)[arm.hand]);
                body->hands[i] = {wrist.at + turned(wrist.turn, V{arm.palm[0], arm.palm[1], arm.palm[2]} * wrist.scale), wrist.turn * arm.grip, 1};
            }
    }
    return kept = std::move(body);
}

std::vector<std::string> InteractionFigures::check() {
    std::vector<std::string> out;
    const auto &interactions = *run_.interactions();
    std::vector<std::pair<EntityId, std::shared_ptr<const Body>>> people;
    for (const EntityId id : run_.scene().with<InteractComponent>()) {
        const auto data = interactions.data(id);
        const EntityId animator = data && data->character ? animated_entity(run_.scene(), id) : 0;
        if (!animator) continue;
        if (auto body = body_of(id, animator); body && body->rig) people.emplace_back(id, std::move(body));
    }
    for (const EntityId object : people.empty() ? std::vector<EntityId>{} : interactions.objects()) {
        const auto data = interactions.data(object);
        if (!data) continue;
        for (const auto &action : data->actions) {
            if (!action.enter_reach || action.hands.empty()) continue;
            for (const auto &[person, body] : people)
                for (std::size_t nth = 0; nth < action.stand.size(); ++nth) {
                    const auto &names = action.hands[0].points;
                    const auto &name = names[names.size() > 1 ? nth : 0];
                    const auto grip = interactions.point(object, name);
                    const auto place = interactions.stand_place(object, action, nth);
                    if (!grip || !place) continue;
                    const double height = double(grip->at.y) - double(place->feet.y);
                    const auto &reaches = body->file->character->reaches;
                    const auto reach = std::ranges::min_element(reaches, {}, [&](const auto &r) { return std::max({r.low - height, height - r.high, 0.0}); });
                    if (reach == reaches.end()) continue;
                    const auto clip = body->clips->find(reach->clip);
                    if (!clip) continue; // Told elsewhere.
                    const bool right = action.hands[0].hand == assets::ObjectHand::Right || (action.hands[0].hand == assets::ObjectHand::Any && reach->hand == assets::ObjectHand::Right);
                    const auto pose = animation::clip_pose(*body->clips, *clip, reach->touch, right != (reach->hand == assets::ObjectHand::Right) ? body->rig.get() : nullptr);
                    const auto reached = animation::check_reach(*body->rig, pose, matrix_of(frame_of(*place) * body->model), right ? Hand::Right : Hand::Left,
                                                               {{double(grip->at.x), double(grip->at.y), double(grip->at.z)}, grip->rotation});
                    if (reached.reaches) continue;
                    const auto record = run_.scene().inspect(object);
                    out.push_back("Interactions: '" + record->name + "': the hand of '" + run_.scene().inspect(person)->name + "' does not get to the point '" + name + "' of its action '" + action.id +
                                  "' from '" + action.stand[nth] + "': it stays " + std::to_string(std::max(1L, std::lround(reached.miss * 100))) + " cm off");
                }
        }
    }
    return out;
}

void InteractionFigures::tick() {
    for (const auto &actor : run_.interactions()->actors())
        if (actor.body.object || actor.hands.object) figures_.try_emplace(actor.entity);
    for (auto it = figures_.begin(); it != figures_.end();) {
        draw(it->first, it->second);
        it = it->second.idle() ? figures_.erase(it) : std::next(it);
    }
}

std::array<bool, 2> InteractionFigures::feet_down(EntityId character) const {
    const auto found = figures_.find(character);
    if (found == figures_.end() || !found->second.held || found->second.legs < 1 || found->second.hanging) return {};
    return {found->second.feet[0].ticks == 0, found->second.feet[1].ticks == 0};
}

void InteractionFigures::draw(EntityId actor, Figure &f) {
    auto &animation = run_.animation();
    if (!f.animator) {
        f.animator = animated_entity(run_.scene(), actor);
        if (!f.animator || !animation.contains(f.animator)) { f = {}; return; } // Spawned since the last frame, or nothing to see.
        f.body = body_of(actor, f.animator);
        if (f.body && f.body->rig) (void)animation.set_character(f.animator, f.body->rig);
    }
    if (!f.body || !animation.contains(f.animator) || run_.ragdolled(actor) || run_.ragdolled(f.animator)) {
        if (animation.contains(f.animator)) {
            (void)animation.release_action(f.animator, ActionSlot::Body, 0);
            (void)animation.release_action(f.animator, ActionSlot::UpperBody, 0);
            (void)animation.set_ik(f.animator, {});
            for (const Hand hand : {Hand::Left, Hand::Right}) (void)animation.release_hand(f.animator, hand, 0);
        }
        f = {};
        return;
    }
    const auto &body = *f.body;
    const auto status = run_.game()->character_status(actor);
    if (!status) { f = {}; return; }
    const auto picture = run_.interactions()->picture(actor);

    // ---- The clips ----
    const auto show = [&](ActionSlot slot, const gameplay::InteractionPicture::Clip &clip, std::uint64_t &shown, bool &stopped) {
        const std::uint64_t serial = clip.name.empty() ? 0 : clip.serial;
        if (serial != shown) {
            if (!serial) (void)animation.release_action(f.animator, slot, 0.2);
            else {
                animation::ActionClip a;
                a.clip = clip.name;
                a.blend = clip.blend;
                a.loop = clip.loop;
                a.hold = !clip.loop;
                a.mirrored = clip.mirrored && body.rig;
                a.start = clip.start;
                // One the model does not have was told of at the start; what it showed before goes on.
                (void)animation.play_action(f.animator, slot, a);
            }
            shown = serial;
            stopped = false;
        }
        if (serial && clip.stopped != stopped) {
            stopped = clip.stopped;
            (void)animation.stop_action(f.animator, slot, stopped);
        }
    };
    show(ActionSlot::Body, picture.body, f.clip, f.clip_stopped);
    if (body.rig) show(ActionSlot::UpperBody, picture.upper, f.upper, f.upper_stopped);

    // ---- The hands ----
    const Frame here = frame_of(status->place); // With the knees' give, as it is drawn.
    for (std::size_t i = 0; body.rig && i < 2; ++i) {
        const auto &grip = picture.hands[i];
        auto &h = f.hands[i];
        if (!grip.on || (!grip.contact && !body.legs)) {
            if (h.on) (void)animation.release_hand(f.animator, Hand(i), 0.25);
            h = {};
            continue;
        }
        animation::HandTarget target;
        if (grip.contact) target = {{double(grip.point.x), double(grip.point.y), double(grip.point.z)}, grip.rotation};
        else {
            const Frame rest = here * body.hands[i];
            target = {{rest.at.x, rest.at.y, rest.at.z}, rest.turn};
        }
        if (h.on && h.serial == grip.serial && h.contact == grip.contact) (void)animation.move_grip(f.animator, Hand(i), target);
        else (void)animation.reach(f.animator, Hand(i), target, 0.25);
        h = {true, grip.contact, grip.serial};
    }

    // ---- The feet ----
    if (!body.legs) { f.held = picture.held; return; }
    if (!picture.seat_clip.empty() && f.seat != picture.seat_clip) f.seated = body.stance(picture.seat_clip);
    f.seat = picture.seat_clip;
    const auto &stance = f.seat.empty() || !f.seated ? body.standing : *f.seated;
    const auto foot_turn = [&](std::size_t i, double facing) { return about_y(facing) * stance.feet[i].turn; };
    if (picture.held && !f.held) {
        // The feet go on from where the walk has them, and come down flat there.
        const auto pose = animation.pose(f.animator);
        for (std::size_t i = 0; i < 2; ++i) {
            auto &foot = f.feet[i];
            const Frame now = here * (pose ? body.model * frame_of((*pose)[body.foot_joints[i]]) : stance.feet[i]);
            foot = {};
            foot.at = foot.from = now.at;
            foot.turn = foot.from_turn = now.turn;
            foot.to = {now.at.x, double(picture.place.feet.y) + stance.feet[i].at.y, now.at.z};
            foot.to_turn = foot_turn(i, status->place.facing);
            foot.ticks = 8;
        }
        f.legs = 1;
        f.going = f.hanging = false;
    }
    if (!picture.held && f.held) { // Free: whatever is left of the feet's own places goes along with the body.
        for (std::size_t i = 0; i < 2; ++i) f.carried[i] = (inverse(here) * Frame{f.feet[i].at, {0, 0, 0, 1}, 1}).at;
        f.going = f.hanging = true;
    }
    f.held = picture.held;
    if (f.legs <= 0) return;
    if (f.going) {
        f.legs = std::max(f.legs - 1.0 / 9, 0.0);
        if (f.legs <= 0) {
            (void)animation.set_ik(f.animator, {});
            f.going = f.hanging = false;
            return;
        }
    }
    const Frame stands = picture.held ? frame_of(picture.place) : here;
    if (!f.going) {
        const bool up = picture.rise > 0.05 && picture.raised > 0;
        if (up && !f.hanging)
            for (std::size_t i = 0; i < 2; ++i) f.carried[i] = (inverse(stands) * Frame{{f.feet[i].at.x, f.feet[i].at.y + picture.rise * picture.raised, f.feet[i].at.z}, {0, 0, 0, 1}, 1}).at;
        f.hanging = up;
    }
    if (f.hanging) {
        for (std::size_t i = 0; i < 2; ++i) {
            auto &foot = f.feet[i];
            foot.at = (stands * Frame{f.carried[i], {0, 0, 0, 1}, 1}).at;
            if (!f.going) foot.turn = stands.turn * about_x(28 * degrees * picture.raised) * stance.feet[i].turn;
            foot.ticks = 0;
        }
    } else {
        constexpr int step_ticks = 13;
        bool stepping = false, free = true; // Free: the foot on its step is nearly down, so the other may go.
        for (auto &foot : f.feet) {
            if (!foot.ticks) continue;
            const double s = double(++foot.n) / foot.ticks;
            foot.at = mix(foot.from, foot.to, ease(s));
            foot.at.y += foot.lift * std::sin(pi * s) * std::sin(pi * s);
            foot.turn = slerp(foot.from_turn, foot.to_turn, ease(s));
            if (foot.n == foot.ticks) foot.ticks = 0;
            else {
                stepping = true;
                free = free && foot.n >= foot.ticks * 2 / 3;
            }
        }
        // How far behind a foot will be in a moment: from about 0.4 m the leg does not reach the floor any more.
        const Frame soon = frame_of(run_.interactions()->place_in(actor, 6));
        const auto behind = [&](std::size_t i) { return std::max(flat(f.feet[i].at - soon.at) - 0.28, 0.0); };
        const std::size_t other = f.feet[0].ticks ? 1 : 0;
        if (!stepping || (free && !f.feet[other].ticks && behind(other) > 0)) {
            // The next step goes to where the body will be half way through the one after it.
            const auto then = run_.interactions()->place_in(actor, step_ticks + step_ticks / 2);
            const Frame there = frame_of(then);
            const V moving = there.at - stands.at;
            std::size_t worst = 0;
            double most = 0;
            for (std::size_t i = 0; i < 2; ++i) {
                if (f.feet[i].ticks) continue;
                const V to = (there * stance.feet[i]).at;
                const Q turn = foot_turn(i, then.facing);
                const double off = flat(to - f.feet[i].at) + std::abs(f.feet[i].at.y - to.y);
                double cos = 0;
                for (std::size_t k = 0; k < 4; ++k) cos += turn[k] * f.feet[i].turn[k];
                const double angle = 2 * std::acos(std::min(std::abs(cos), 1.0));
                if (off < 0.006 && angle < 0.5 * degrees) continue;
                // One that the walk left in the air first, then one left behind; else the one on the side they go to, so that the legs do not cross.
                const V side = turned(there.turn, {i == 0 ? 1.0 : -1.0, 0, 0});
                const double score = off + 0.3 * angle + 0.12 * (moving.x * side.x + moving.z * side.z) + 10 * std::max(f.feet[i].at.y - to.y - 0.01, 0.0) + 4 * behind(i);
                if (most == 0 || score > most) {
                    most = std::max(score, 1e-6);
                    worst = i;
                }
            }
            if (most > 0) {
                auto &foot = f.feet[worst];
                foot.from = foot.at;
                foot.from_turn = foot.turn;
                foot.to = (there * stance.feet[worst]).at;
                foot.to_turn = foot_turn(worst, then.facing);
                foot.n = 0;
                const double way = flat(foot.to - foot.from);
                double cos = 0;
                for (std::size_t k = 0; k < 4; ++k) cos += foot.to_turn[k] * foot.from_turn[k];
                const double round = 0.12 * 2 * std::acos(std::min(std::abs(cos), 1.0)); // The toes' way about the ankle.
                foot.ticks = std::max(step_ticks, int(std::ceil(1.5 * (way + round) / 0.055))); // A long one takes longer: no foot goes faster than a walking one.
                foot.lift = std::min(0.02 + 0.2 * way, 0.07) * (picture.standing ? 1 : 0.5);
            }
        }
    }
    const auto pose = animation.pose(f.animator); // Of the last tick: near enough for how far away a hip is.
    const V pole = turned(here.turn, {0, 0, 1});
    const auto &bend = body.file->character->left_leg->bend;
    std::vector<animation::TwoBoneIK> chains;
    for (std::size_t i = 0; i < 2; ++i) {
        // Too far behind for the leg, the heel comes up and the foot rolls over its ball, which stays where it is.
        V ankle = f.feet[i].at;
        Q turn = f.feet[i].turn;
        if (pose && !f.hanging) {
            const V hip = (here * body.model * frame_of((*pose)[body.hip_joints[i]])).at;
            const V ball = ankle + turned(turn, body.balls[i]);
            V heading = ball - ankle;
            heading = V{heading.x, 0, heading.z} * (1 / std::max(flat(heading), 1e-6));
            for (double roll = 1; roll <= 45 && length(ankle - hip) > body.long_legs[i] * 0.99; ++roll) {
                const double half = roll * degrees / 2;
                const Q rolled{heading.z * std::sin(half), 0, -heading.x * std::sin(half), std::cos(half)};
                ankle = ball + turned(rolled, f.feet[i].at - ball);
                turn = rolled * f.feet[i].turn;
            }
        }
        animation::TwoBoneIK chain;
        chain.start = body.thighs[i];
        chain.middle = body.shins[i];
        chain.end = body.feet[i];
        chain.target = {ankle.x, ankle.y, ankle.z};
        chain.pole = {pole.x, pole.y, pole.z};
        chain.bend_axis = {float(bend[0]), float(bend[1]), float(bend[2])};
        chain.weight = f.legs;
        chain.end_rotation = turn;
        chains.push_back(std::move(chain));
    }
    (void)animation.set_ik(f.animator, std::move(chains));
}

} // namespace engine::runtime
