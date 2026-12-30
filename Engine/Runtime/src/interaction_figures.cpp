#include "interaction_figures.h"
#include "drawn_solid.h"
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
Frame mix(const Frame &a, const Frame &b, double t) { return {mix(a.at, b.at, t), slerp(a.turn, b.turn, t), a.scale}; }
Frame frame_of(const std::array<double, 3> &at, const std::array<double, 4> &turn) { return {{at[0], at[1], at[2]}, turn, 1}; }
// A thing in a hand that goes from one grip on it to another, maybe on its other side: round its edge, not through it.
Frame slid(const Frame &from, const Frame &to, double t) {
    Frame grip = mix(inverse(from), inverse(to), t);
    const double away = std::hypot(grip.at.x, grip.at.z);
    if (away > 1e-6) grip.at = grip.at + V{grip.at.x, 0, grip.at.z} * (0.09 * std::sin(pi * t) / away);
    return inverse(grip);
}
Frame frame_of(const gameplay::InteractionPicture::Place &p) { return frame_of(p.at, p.turn); }
Frame mirrored(Frame f) { return {{-f.at.x, f.at.y, f.at.z}, {f.turn[0], -f.turn[1], -f.turn[2], f.turn[3]}, f.scale}; }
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
    std::array<std::size_t, 2> knee_joints{};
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
        Frame at;      // Where it was last told to be, in the world.
        // With something in it (slice 3a): on its way from one place on the body to another, over two points between.
        EntityId thing = 0;
        std::uint64_t held = 0;
        std::size_t way_of = 0; // Which of the ways to carry it, below.
        int free_for = 0;       // Ticks one before that has had room again.
        bool putting = false, reads = false;
        Frame own, from, to;
        V goal;  // Where it is to be, in the scene.
        V dodge; // Round something in its way, in the body's own space.
        double up = 0, side = 0, flat_for = 0.35; // m the way goes up first, and out to the side.
        int n = 0, ticks = 0;
        double swing = 0;        // How much of the clip's own arm shows, 0 to 1.
        Frame lay;               // Where the thing was in the grip when it was gripped, or when it went to be read or back.
        Frame in;                // Where it is in the grip now.
        bool slides = false;     // From one of its grips to another.
        bool leads = false;      // The way is the thing's, and the hand goes along with it.
        V lean;                  // That way's end beside the seat, off the place it has there: where it is clear of what stands beside.
        int settled = 0, settles = 12; // Ticks, of so many until it is where it belongs there.
    };
    std::array<HandShown, 2> hands;
    std::array<std::optional<Frame>, 2> laps; // Seated: where a hand with nothing to do lay as the other set out, in the body's own space.
    std::array<bool, 2> acts{};               // An action has had the hands since a tick ago or longer.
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
    int free_for = 0; // Ticks since the character was let go, while `going`.
    bool held = false, hanging = false, going = false, fresh = true;
    Frame was; // Where the body stood a tick ago.
    std::string seat; // Whose stance this is.
    std::optional<Body::Stance> seated;
    [[nodiscard]] bool idle() const { return !clip && !upper && !hands[0].on && !hands[1].on && !hands[0].thing && !hands[1].thing && legs <= 0 && !going && !held; }
};

struct InteractionFigures::Shown {
    EntityId base = 0;
    std::string joint;
    Frame in, was;                    // In the joint or before the eyes, in this tick and the one before.
    double share = 1, share_was = 1;  // Of the way there from a place in the world.
    Frame from;
    int n = 0, ticks = 0;
    bool fresh = true, there = true;  // Not drawn yet; seen in this tick.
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
            body->knee_joints[i] = *shin;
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

std::vector<gameplay::InteractionProblem> InteractionFigures::check() {
    std::vector<gameplay::InteractionProblem> out;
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
                for (std::size_t each = 0; each < action.stand.size() * (action.hands[0].other.empty() ? 1 : 2); ++each) {
                    const std::size_t nth = each % action.stand.size();
                    const bool other = each >= action.stand.size(); // The hand that does it where the first is full.
                    const auto &names = other ? action.hands[0].other : action.hands[0].points;
                    const auto &name = names[names.size() > 1 ? nth : 0];
                    const auto grip = interactions.point_for(object, action, name); // A door's edge as it stands open, for who shuts it.
                    const auto place = interactions.stand_place(object, action, nth);
                    if (!grip || !place) continue;
                    const double height = double(grip->at.y) - double(place->feet.y);
                    const auto &reaches = body->file->character->reaches;
                    const auto reach = std::ranges::min_element(reaches, {}, [&](const auto &r) { return std::max({r.low - height, height - r.high, 0.0}); });
                    if (reach == reaches.end()) continue;
                    const auto clip = body->clips->find(reach->clip);
                    if (!clip) continue; // Told elsewhere.
                    const bool right = other ? action.hands[0].hand == assets::ObjectHand::Left : action.hands[0].hand == assets::ObjectHand::Right || (action.hands[0].hand == assets::ObjectHand::Any && reach->hand == assets::ObjectHand::Right);
                    const auto pose = animation::clip_pose(*body->clips, *clip, reach->touch, right != (reach->hand == assets::ObjectHand::Right) ? body->rig.get() : nullptr);
                    const auto reached = animation::check_reach(*body->rig, pose, matrix_of(frame_of(*place) * body->model), right ? Hand::Right : Hand::Left,
                                                               {{double(grip->at.x), double(grip->at.y), double(grip->at.z)}, grip->rotation});
                    if (reached.reaches) continue;
                    const auto record = run_.scene().inspect(object);
                    out.push_back({object, record->name, "the hand of '" + run_.scene().inspect(person)->name + "' does not get to the point '" + name + "' of its action '" + action.id +
                                  "' from '" + action.stand[nth] + "': it stays " + std::to_string(std::max(1L, std::lround(reached.miss * 100))) + " cm off"});
                }
        }
    }
    return out;
}

InteractionFigures::Shown &InteractionFigures::shown(EntityId thing) {
    auto &s = shown_[thing];
    s.there = true;
    s.was = s.in;
    s.share_was = s.share;
    return s;
}

std::optional<SceneView::Held> InteractionFigures::held(EntityId thing, double alpha) const {
    const auto found = shown_.find(thing);
    if (found == shown_.end()) return std::nullopt;
    const auto &s = found->second;
    SceneView::Held out;
    out.base = s.base;
    out.joint = s.joint;
    out.in = matrix_of(alpha < 1 ? mix(s.was, s.in, alpha) : s.in);
    out.share = s.share_was + (s.share - s.share_was) * std::min(alpha, 1.0);
    out.from = matrix_of(s.from);
    out.over = 0.25;
    return out;
}

bool InteractionFigures::room_for(EntityId actor, EntityId thing, const std::array<double, 16> &world, double more) const {
    const auto data = run_.interactions()->data(thing);
    if (!data || !data->size) return true;
    const Frame at = frame_of(world);
    const auto size = run_.scene().world_transform(thing);
    std::array<float, 3> half{};
    for (std::size_t i = 0; i < 3; ++i)
        half[i] = float((*data->size)[i] / 2 * (size ? length({size->matrix[4 * i], size->matrix[4 * i + 1], size->matrix[4 * i + 2]}) : 1) + more);
    const std::array beside{actor};
    return run_.physics().box_free(run_.scene(), {{float(at.at.x), float(at.at.y), float(at.at.z)}, {float(at.turn[0]), float(at.turn[1]), float(at.turn[2]), float(at.turn[3])}},
                                   {half[0], half[1], half[2]}, beside);
}

// A first person has no arms to be seen: the thing goes to a place before the eyes, and nearer to them where a wall or a table's
// top would be in it.
void InteractionFigures::before_eyes(EntityId actor, Figure &f, const gameplay::InteractionPicture &picture) {
    const EntityId eye = run_.game()->camera();
    const auto camera = run_.scene().world_transform(eye);
    constexpr int take_ticks = 24;
    for (std::size_t i = 0; i < 2; ++i) {
        const auto &grip = picture.hands[i];
        auto &h = f.hands[i];
        if (!grip.thing || !camera) {
            const Frame before = h.at;
            h = {};
            if (grip.contact && grip.rotation) { h.on = true; h.at = frame_of({double(grip.point.x), double(grip.point.y), double(grip.point.z)}, *grip.rotation); }
            else h.at = before;
            continue;
        }
        const Frame in_grip = frame_of(grip.at, grip.turn);
        const bool known = h.thing == grip.thing && h.held == grip.held_serial;
        if (!known) shown_.erase(grip.thing);
        auto &s = shown(grip.thing);
        s.base = eye;
        if (!known) {
            s.share = s.share_was = h.on ? 0 : 1; // Gripped just now, or it was in the hand already.
            s.from = h.at * in_grip;
            s.ticks = take_ticks;
            s.n = h.on ? 0 : take_ticks;
            h.swing = 1;
        }
        h.thing = grip.thing;
        h.held = grip.held_serial;
        h.on = false;
        if (grip.arrives >= 0 && grip.rotation) {
            if (!h.putting) { s.ticks = std::max(grip.arrives, 1); s.n = int(std::lround(s.share * s.ticks)); }
            h.putting = true;
            s.from = frame_of({double(grip.point.x), double(grip.point.y), double(grip.point.z)}, *grip.rotation) * in_grip;
            s.n = std::min(std::max(s.n - 1, 0), grip.arrives);
        } else {
            if (h.putting) { s.n = int(std::lround(s.share * take_ticks)); s.ticks = take_ticks; }
            h.putting = false;
            s.n = std::min(s.n + 1, s.ticks);
        }
        s.share = ease(double(s.n) / s.ticks);
        const Frame look{{0, 0, 0}, about_y(pi), 1};
        const bool reads = picture.chest.thing == grip.thing;
        if (reads != h.reads) {
            h.reads = reads;
            h.lay = s.in;
            h.settled = known ? 0 : h.settles;
        }
        h.settled = std::min(h.settled + 1, h.settles);
        const auto drawn_in = [&](double nearer) {
            Frame at = reads ? frame_of(picture.chest.view) : frame_of(grip.view_at, grip.view_turn);
            at.at = at.at * nearer;
            at = look * at;
            return h.settled < h.settles ? mix(h.lay, at, ease(double(h.settled) / h.settles)) : at;
        };
        double most = 1;
        const Frame world = frame_of(camera->matrix);
        while (most > 0.35 && !room_for(actor, grip.thing, matrix_of(world * drawn_in(most)), 0.01)) most -= 0.05;
        h.swing = most < h.swing ? most : std::min(h.swing + 0.02, most); // At once out of the way, and slowly back.
        s.in = drawn_in(h.swing);
        if (s.fresh) s.was = s.in;
        s.fresh = false;
    }
}

std::array<double, 16> InteractionFigures::before_chest(const Figure &f, const gameplay::InteractionPicture &picture) const {
    const auto &body = *f.body;
    // Between the shoulders as the last tick had them: so it goes along with a breath, a step and a seat.
    V middle{0, body.hands[0].at.y + 0.55, 0};
    if (const auto pose = run_.animation().pose(f.animator))
        middle = ((body.model * frame_of((*pose)[body.rig->arm(Hand::Left).upper])).at + (body.model * frame_of((*pose)[body.rig->arm(Hand::Right).upper])).at) * 0.5;
    return matrix_of(Frame{{0, middle.y, middle.z}, {0, 0, 0, 1}, 1} * frame_of(picture.chest.place));
}

// The hand with something in it, and the thing in the hand.
void InteractionFigures::carry(EntityId actor, Figure &f, std::size_t i, const gameplay::InteractionPicture &picture) {
    auto &animation = run_.animation();
    const auto &body = *f.body;
    const auto &grip = picture.hands[i];
    auto &h = f.hands[i];
    const auto status = run_.game()->character_status(actor);
    // The body on the floor below it: a seat on a table it gets up to and down from, and what the hand holds does not.
    Frame here = frame_of(status->place);
    // To be read it is before the chest, and each hand at its own side of it.
    const bool reads = picture.chest.thing == grip.thing && picture.chest.grips[i].has_value();
    const Frame in_grip = reads ? inverse(frame_of(*picture.chest.grips[i])) : frame_of(grip.at, grip.turn);
    const double floor = here.at.y -= picture.rise * picture.raised;
    const bool known = h.thing == grip.thing && h.held == grip.held_serial;
    // Ways to carry it, in the body's own space for the left hand: fingers down beside the leg, flat to it; the same further back,
    // over a table's height and over a chest's, and before the chest where a wall is close beside; seated, beside the seat; flat on what is beside; flat on the lap.
    enum Way : std::size_t { Beside, Behind, Over, High, Front, Seat, On, Lap, Read };
    // A thing that the fingers hold at a slant hangs straight and lies flat all the same: the hand takes the slant.
    const V upward = reads ? V{0, 1, 0} : turned(in_grip.turn, {0, 1, 0});
    const Q slant = about_x(-std::clamp(std::atan2(upward.z, upward.y), -pi / 4, pi / 4));
    const Q down = about_x(-12 * degrees) * Q{-0.5, -0.5, -0.5, 0.5} * slant, flat_down = about_y(pi) * slant;
    const V rest = body.hands[0].at;
    const auto place = [&](std::size_t way, const Frame &stands) -> std::optional<Frame> {
        Frame out;
        switch (way) {
        case Read: return frame_of(before_chest(f, picture)) * inverse(in_grip); // Its own for each hand.
        case Beside: out = {{rest.x + 0.09, rest.y, rest.z + 0.03}, down, 1}; break;
        case Over: out = {{rest.x + 0.09, rest.y + 0.27, rest.z + 0.06}, down, 1}; break;
        case Behind: out = {{rest.x + 0.10, rest.y + 0.06, rest.z - 0.16}, down, 1}; break;
        case High: out = {{rest.x + 0.07, rest.y + 0.58, rest.z + 0.14}, down, 1}; break;
        case Front: out = {{0.10, rest.y + 0.45, 0.32}, about_y(-90 * degrees) * down, 1}; break;
        case Seat: out = {{0.36, 0.62, -0.17}, down, 1}; break;
        case Lap: out = {{0.12, 0.62, 0.14}, flat_down, 1}; break;
        default: {
            Frame above{{0.37, 0.95, -0.33}, flat_down, 1};
            const Frame from = stands * (i == 0 ? above : mirrored(above)) * in_grip;
            physics::RaycastFilter others;
            others.ignore = actor;
            const auto hit = run_.physics().raycast({float(from.at.x), float(from.at.y), float(from.at.z)}, {0, -1, 0}, 0.65f, others);
            const auto data = run_.interactions()->data(grip.thing);
            if (!hit || hit->normal.y < 0.99f || !data || !data->size) return std::nullopt;
            above.at.y += double(hit->point.y) + (*data->size)[1] / 2 + 0.001 - from.at.y;
            out = above;
        }
        }
        return i == 0 ? out : mirrored(out);
    };
    const auto actions = run_.interactions()->actor(actor);
    using Step = gameplay::InteractionStep;
    const bool seated = !picture.seat_clip.empty() && (actions.body.step == Step::Enter || actions.body.step == Step::Loop);
    // Where the body will be in a moment: as the action has it, or on the way it goes.
    std::vector<Frame> soon;
    if (seated) soon.push_back(frame_of(run_.interactions()->place_in(actor, 90)));
    else {
        soon.push_back(here);
        const bool walks = !picture.held && h.on && flat(here.at - f.was.at) < 0.1;
        Q turn = here.turn;
        for (int k = 1; k <= 28; ++k) {
            if (walks && k <= 14) turn = unit(here.turn * back(f.was.turn) * turn);
            if (k % 7) continue;
            if (walks) soon.push_back({here.at + (here.at - f.was.at) * double(k), turn, 1});
            else if (picture.held) {
                soon.push_back(frame_of(run_.interactions()->place_in(actor, k)));
                soon.back().at.y = floor;
            }
        }
    }
    const auto fits = [&](std::size_t way) {
        const double air = way == On ? -0.002 : 0.02;
        const auto free = [&](const Frame &stands) {
            const auto at = place(way, stands);
            return at && room_for(actor, grip.thing, matrix_of(stands * *at * in_grip), air);
        };
        return std::ranges::count_if(soon, free);
    };
    const std::size_t first = seated ? Seat : Beside, last = seated ? Lap : Front;
    std::size_t way = reads ? Read : first; // The first with room all the way, else the one with room for the most of it.
    std::ptrdiff_t most = -1;
    for (std::size_t w = first; !reads && w <= last && most < std::ssize(soon); ++w)
        if (const auto count = fits(w); count > most) { most = count; way = w; }
    if (known && h.way_of >= first && h.way_of <= last && way != h.way_of) {
        h.free_for = way < h.way_of ? h.free_for + 1 : 0;
        if (way < h.way_of && h.free_for < 20) way = h.way_of;
    } else h.free_for = 0;

    const bool putting = grip.arrives >= 0 && grip.rotation;
    const Frame before = h.on ? h.at : here * *place(Beside, here);
    // Up first and then across, and the other way round when it is put down: over whatever stands between.
    const auto along = [&](double t, const Frame &to, double up, double side, double flat_for) {
        if (h.leads) {
            // Seated, to be read or back: from beside the seat up to a chest's height and only then in before it, below the face all the way.
            const Frame begins = h.from * h.lay, there = to * in_grip, ends{there.at + h.lean, there.turn, 1};
            const bool in = reads;
            const V &low = in ? begins.at : ends.at, &high = in ? ends.at : begins.at;
            const V beside{low.x + side, high.y + up - 0.04, low.z + flat_for}, before_it{high.x + 0.35 * (low.x - high.x), high.y + up, high.z + 0.02};
            const V b = in ? beside : before_it, c = in ? before_it : beside;
            const V ab = mix(begins.at, b, t), bc = mix(b, c, t), cd = mix(c, ends.at, t);
            return Frame{mix(mix(ab, bc, t), mix(bc, cd, t), t), slerp(begins.turn, ends.turn, t), 1} * inverse(slid(h.lay, in_grip, t));
        }
        const bool lifting = h.from.at.z > to.at.z;
        const V high = lifting ? h.from.at : to.at, low = lifting ? to.at : h.from.at, a = h.from.at, d = to.at;
        V b = mix(a, d, 0.5) + V{side, 0, 0}, c = b;
        if (up > 0) {
            const V top = high + V{0, up, 0}, beside{(i == 0 ? std::max(high.x, low.x) : std::min(high.x, low.x)) + side, high.y + up + 0.06, low.z - 0.02};
            b = lifting ? top : beside;
            c = lifting ? beside : top;
        }
        const V ab = mix(a, b, t), bc = mix(b, c, t), cd = mix(c, d, t);
        // Flat while it is over the top: it hangs only once it is off it, and lies flat before it gets there.
        const double begins = up > 0 && lifting ? flat_for : 0, ends = up > 0 && !lifting ? 1 - flat_for : 1;
        return Frame{mix(mix(ab, bc, t), mix(bc, cd, t), t), slerp(h.from.turn, to.turn, std::clamp((t - begins) / (ends - begins), 0.0, 1.0)), 1};
    };
    const bool slides = known && reads != h.reads; // The hand slides along it meanwhile.
    if (slides) h.lay = h.in;
    // By how little it goes round what is in its way: `touches` counts where it would be in something with it so far off.
    const auto round_it = [&](const auto &touches) {
        V least;
        int fewest = touches(least);
        const double in = i == 0 ? -1 : 1;
        for (const double far_off : {0.04, 0.08, 0.12, 0.16, 0.22, 0.3})
            for (const V way_off : {V{0, 1, 0}, V{in, 0, 0}, V{-in, 0, 0}, V{0, 0, 1}, V{0, 0, -1}, V{0.7 * in, 0.7, 0}, V{0, 0.7, 0.7}, V{0, 0.7, -0.7}}) {
                if (fewest == 0) break;
                if (const int count = touches(way_off * far_off); count < fewest) {
                    fewest = count;
                    least = way_off * far_off;
                }
            }
        return least;
    };
    const auto set_out = [&](int ticks, double up, double side) {
        h.leads = slides && seated && !putting;
        h.from = inverse(here) * before;
        if (h.leads) {
            h.lean = reads ? V{} : round_it([&](V off) { return int(!room_for(actor, grip.thing, matrix_of(here * Frame{h.to.at + off, h.to.turn, 1} * in_grip), 0.008)); });
            h.dodge = {};
        }
        h.from.at = h.from.at - h.dodge;
        h.up = up;
        // No faster than an arm goes in the clips of walking, or of sitting down, unless the touch says when.
        const double pace = actions.posture == "standing" && !seated ? 0.028 : 0.015;
        // The way with the most room: as asked for, else higher, further out, or lying flat for longer.
        double least = 1e9;
        const double out = i == 0 ? 1 : -1;
        // The first number is how long it lies flat, or for a way of the thing's own how far it goes back or ahead as it goes up.
        const auto firsts = h.leads ? std::vector{0.0, -0.08, 0.08} : std::vector{0.35, 0.55};
        for (const double flat_for : firsts)
            for (const double higher : {0.0, 0.1, 0.2, -0.1})
                for (const double wider : {0.0, 0.1, -0.1}) {
                    if (h.leads && higher > 0.1) continue; // Up before the face.
                    if (least == 0 || up + higher < 0) continue;
                    double hits = 0;
                    for (int k = 2; k <= 18; ++k) hits += !room_for(actor, grip.thing, matrix_of(here * along(k / 20.0, h.to, up + higher, out * (side + wider), flat_for) * (slides ? slid(h.lay, in_grip, k / 20.0) : in_grip)), 0.008);
                    if (hits >= least) continue;
                    least = hits;
                    h.up = up + higher;
                    h.side = out * (side + wider);
                    h.flat_for = flat_for;
                }
        if (!putting) ticks = std::max(ticks, int((length(h.to.at - h.from.at) + 1.5 * h.up) / pace));
        h.n = 0;
        h.ticks = ticks;
    };
    const Frame stands = seated ? soon[0] : here;
    if (putting) {
        h.to = inverse(here) * frame_of({double(grip.point.x), double(grip.point.y), double(grip.point.z)}, *grip.rotation);
        if (!h.putting) set_out(std::max(grip.arrives, 1), seated ? 0.12 : 0.24, 0.10);
    } else {
        if (const auto at = place(way, stands)) h.to = inverse(here) * stands * *at;
        // Where it is to be on the seat is known only as the body sets off for it.
        const V goal = (here * h.to).at;
        const bool elsewhere = seated && way == h.way_of && length(goal - h.goal) > 0.05;
        h.goal = goal;
        if (!known && h.on && h.contact) set_out(44, seated ? 0.12 : 0.24, 0.10); // It has just gripped it.
        else if (known && (h.putting || way != h.way_of || elsewhere)) {
            const bool read = way == Read || h.way_of == Read, high = way == On || way == Lap || h.way_of == On || h.way_of == Lap;
            set_out(read && seated ? 44 : h.putting || read ? 36 : way == Beside ? 28 : 18, high && !(read && seated) ? 0.2 : 0, 0.03);
        } else if (!known) h.n = h.ticks = 0;
    }
    if (slides) {
        h.settled = 0;
        h.settles = std::max(h.ticks, 1);
        h.slides = true;
    }
    h.reads = reads;
    if (!known) {
        h.lay = in_grip;
        h.settled = h.settles = 12;
        h.slides = false;
        if (const auto pose = animation.pose(f.animator); pose && h.on && h.contact && body.legs) {
            // As the hand really had it: a palm is a millimetre or two off its grip.
            const auto &arm = body.rig->arm(Hand(i));
            const auto model = run_.scene().world_transform(f.animator);
            const Frame wrist = frame_of(model->matrix) * frame_of((*pose)[arm.hand]);
            const Frame palm{wrist.at + turned(wrist.turn, V{arm.palm[0], arm.palm[1], arm.palm[2]} * wrist.scale), wrist.turn * arm.grip, 1};
            h.lay = inverse(palm) * (h.at * in_grip);
            h.settled = 0;
        }
    }
    h.putting = putting;
    h.way_of = way;

    // The arm goes on swinging as its clip has it: held still, it looks like wood.
    const bool swings = !putting && !picture.held && way == Beside && !actions.body.object && !actions.hands.object && h.n >= h.ticks;
    h.swing = std::clamp(h.swing + (swings ? 1.0 : -1.0) / 15, 0.0, 1.0);
    Frame to = h.to;
    if (h.swing > 0) {
        if (const auto clip = animation.hand_in_clips(f.animator, Hand(i))) {
            const V palm = (body.model * Frame{{clip->point[0], clip->point[1], clip->point[2]}, {0, 0, 0, 1}, 1}).at, off = palm - body.hands[i].at;
            const double w = 0.75 * ease(h.swing), out = i == 0 ? std::max(off.x, 0.0) : std::min(off.x, 0.0);
            to.at = to.at + V{0.5 * w * out, w * off.y, w * off.z};
            to.turn = about_x(-0.8 * std::atan2(w * off.z, 0.55)) * to.turn;
        }
    }
    if (h.n < h.ticks) {
        ++h.n;
        h.own = along(ease(double(h.n) / h.ticks), to, h.up, h.side, h.flat_for);
    } else {
        h.own = to;
        if (std::exchange(h.leads, false)) h.dodge = h.dodge + h.lean;
    }
    // A quick turn or a chair's back in the way: it goes round by as little as clears it, a few ticks before it would touch.
    std::array<Frame, 9> next;
    const Q turn = here.turn * back(f.was.turn);
    const bool walks = !picture.held && h.on && flat(here.at - f.was.at) < 0.1;
    next[0] = here * h.own;
    Q facing = here.turn;
    for (int k = 1; k < int(next.size()); ++k) {
        facing = unit(turn * facing);
        Frame there = walks ? Frame{here.at + (here.at - f.was.at) * double(k), facing, 1} : here;
        if (picture.held && !seated) {
            there = frame_of(run_.interactions()->place_in(actor, k));
            there.at.y = floor;
        }
        next[std::size_t(k)] = there * (h.n < h.ticks ? along(ease(std::min(double(h.n + k) / h.ticks, 1.0)), to, h.up, h.side, h.flat_for) : h.own);
    }
    const auto slid_after = [&](int k) { return ease(std::min(double(h.settled + 1 + k) / h.settles, 1.0)); };
    const auto touches = [&](V off) {
        int count = 0;
        for (int k = 0; k < int(next.size()); ++k) {
            const Frame &there = next[std::size_t(k)];
            count += !room_for(actor, grip.thing, matrix_of(Frame{there.at + turned(here.turn, off), there.turn, 1} * (h.slides ? slid(h.lay, in_grip, slid_after(k)) : in_grip)), 0.008);
        }
        return count;
    };
    const int left = putting ? h.ticks - h.n : 1000; // The touch itself is where the flow has it.
    V aside;
    if (h.on && left > int(next.size())) aside = round_it(touches);
    const V missing = aside - h.dodge;
    const double fastest = length(aside) > length(h.dodge) ? 0.025 : 0.01;
    h.dodge = h.dodge + missing * std::min(1.0, fastest / std::max(length(missing), 1e-9));
    if (left < int(next.size())) h.dodge = h.dodge * (double(left) / next.size());
    const Frame at = here * Frame{h.own.at + h.dodge, h.own.turn, 1};
    const animation::HandTarget target{{at.at.x, at.at.y, at.at.z}, at.turn};
    if (h.on) (void)animation.move_grip(f.animator, Hand(i), target);
    else (void)animation.reach(f.animator, Hand(i), target, known || f.fresh ? 0 : 0.25);
    h.on = true;
    h.contact = putting;
    h.serial = grip.serial;
    h.thing = grip.thing;
    h.held = grip.held_serial;
    h.at = at;

    if (!known) shown_.erase(grip.thing);
    auto &s = shown(grip.thing);
    const auto &arm = body.rig->arm(Hand(i));
    const auto joint = (*body.rig->rig()->rest_pose())[arm.hand];
    s.base = f.animator;
    s.joint = body.rig->rig()->joint_name(arm.hand);
    const double slid_by = slid_after(0);
    h.settled = std::min(h.settled + 1, h.settles);
    h.in = h.slides ? slid(h.lay, in_grip, slid_by) : mix(h.lay, in_grip, slid_by);
    const double size = body.model.scale * frame_of(joint).scale;
    s.in = Frame{V{arm.palm[0], arm.palm[1], arm.palm[2]} * size, arm.grip, 1} * h.in;
    if (s.fresh) s.was = s.in;
    s.fresh = false;
}

void InteractionFigures::tick() {
    for (const auto &actor : run_.interactions()->actors())
        if (actor.body.object || actor.hands.object || actor.holding[0] || actor.holding[1]) figures_.try_emplace(actor.entity);
    for (auto &[thing, s] : shown_) s.there = false;
    for (auto it = figures_.begin(); it != figures_.end();) {
        draw(it->first, it->second);
        it = it->second.idle() ? figures_.erase(it) : std::next(it);
    }
    std::erase_if(shown_, [](const auto &entry) { return !entry.second.there; });
}

std::array<bool, 2> InteractionFigures::feet_down(EntityId character) const {
    const auto found = figures_.find(character);
    if (found == figures_.end() || !found->second.held || found->second.legs < 1 || found->second.hanging) return {};
    return {found->second.feet[0].ticks == 0, found->second.feet[1].ticks == 0};
}

// How thick a person of the mannequin's size is about their joints: what legs_go_through_neither_chair_nor_table goes by, and for the
// rest a little less than the mannequin, so that what is told is really in something. A smaller one's limbs are thinner.
std::optional<BodyFit> InteractionFigures::body_fit(EntityId character) {
    if (!run_.game() || run_.game()->player() == character) return std::nullopt;
    const EntityId animator = animated_entity(run_.scene(), character);
    const auto body = animator ? body_of(character, animator) : nullptr;
    const auto pose = body ? run_.animation().pose(animator) : nullptr;
    const auto world = run_.scene().world_transform(animator);
    if (!pose || !world || !body->rig || !body->legs) return std::nullopt;
    const Frame model = frame_of(world->matrix);
    const auto joint = [&](std::size_t index) { return model * frame_of((*pose)[index]); };
    const double size = body->long_legs[0] / 0.86;
    const auto &physics = run_.physics();
    const auto narrow = [](V v) { return physics::Vec3{float(v.x), float(v.y), float(v.z)}; };
    physics::RaycastFilter others;
    others.ignore = character;
    others.mask = ~(physics::ragdoll_category | physics::debris_category);
    const auto picture = run_.interactions()->picture(character);
    std::array<V, 2> hips, shoulders;
    for (std::size_t i = 0; i < 2; ++i) hips[i] = joint(body->hip_joints[i]).at;
    const V middle = mix(hips[0], hips[1], 0.5);
    // What is drawn of whatever has a collider there: a table is a box to walk round, and has room for the knees.
    const auto point = [](V v) { return DrawnSolid::Point{v.x, v.y, v.z}; };
    std::map<EntityId, DrawnSolid> drawn;
    const auto look = [&](EntityId id) -> const DrawnSolid & {
        const auto found = drawn.find(id);
        return found != drawn.end() ? found->second : drawn.emplace(id, DrawnSolid(run_.scene(), content_, id, point(middle), 2 * size, [&](EntityId e) { return run_.shown(e); })).first->second;
    };
    // The first thing under a point, and how far down.
    const auto below = [&](V from, double most) {
        std::optional<std::pair<EntityId, double>> first;
        std::vector<EntityId> seen;
        auto rest = others;
        while (seen.size() < 8) {
            rest.beside = seen;
            const auto hit = physics.raycast(narrow(from), {0, -1, 0}, float(most), rest);
            if (!hit || !hit->entity || (first && double(hit->distance) >= first->second)) break;
            const auto &solid = look(hit->entity);
            const double down = solid.known() ? solid.below(point(from), most) : double(hit->distance);
            if (down < most && (!first || down < first->second)) first = {hit->entity, down};
            seen.push_back(hit->entity);
        }
        return first;
    };
    BodyFit out;
    const auto in = [&](const char *limb, std::size_t side, V a, V b, double thick, EntityId rests_on) {
        for (const auto &solid : physics.capsule_in(run_.scene(), narrow(a), narrow(b), float(thick * size), others)) {
            if (solid.entity == rests_on) continue;
            const auto &seen = look(solid.entity);
            const double deep = seen.known() ? seen.depth(point(a), point(b), thick * size) : double(solid.depth);
            if (deep < 0.001) continue;
            out.in.push_back({(side < 2 ? std::string(side == 0 ? "left " : "right ") : std::string()) + limb, solid.entity, deep, deep >= thick * size - 1e-6});
        }
    };
    EntityId seat = 0;
    if (!picture.seat_clip.empty())
        if (const auto hit = below(middle + V{0, 0.2 * size, 0}, 0.9 * size)) {
            seat = hit->first;
            out.hips = BodyFit::Rests{hit->second - (0.2 + 0.1) * size, seat};
        }
    for (std::size_t i = 0; i < 2; ++i) {
        // A foot: the ball of it, against where it is when the character stands.
        const Frame ankle = joint(body->foot_joints[i]);
        const V ball = ankle.at + turned(ankle.turn, body->balls[i]);
        const Frame &rest = body->standing.feet[i];
        const double flat_height = (rest.at + turned(rest.turn, body->balls[i])).y;
        EntityId on = 0;
        if (const auto hit = below(ball + V{0, 0.3 * size, 0}, 2 * size)) {
            on = hit->first;
            out.feet[i] = BodyFit::Rests{hit->second - 0.3 * size - flat_height, on};
        }
        const V knee = joint(body->knee_joints[i]).at, half_way = mix(knee, ankle.at, 0.5);
        in("thigh", i, hips[i], knee, 0.065, seat);
        in("shin", i, knee, half_way, 0.05, 0);
        in("shin", i, half_way, ankle.at, 0.033, 0);
        in("foot", i, ankle.at, ball, 0.03, on);
        // The arm and its palm.
        const auto &arm = body->rig->arm(Hand(i));
        const Frame shoulder = joint(arm.upper), elbow = joint(arm.fore), wrist = joint(arm.hand);
        shoulders[i] = shoulder.at;
        in("upper arm", i, shoulder.at, elbow.at, 0.035, 0);
        in("forearm", i, elbow.at, wrist.at, 0.03, 0);
        auto &hand = out.hands[i];
        const auto &grip = picture.hands[i];
        hand.on_grip = grip.on && grip.contact;
        hand.serial = grip.serial;
        const V palm = wrist.at + turned(wrist.turn, V{arm.palm[0], arm.palm[1], arm.palm[2]} * wrist.scale);
        if (hand.on_grip) hand.off = length(palm - V{double(grip.point.x), double(grip.point.y), double(grip.point.z)});
        hand.left_over = arm.length * model.scale - length(wrist.at - shoulder.at);
    }
    const V chest = mix(shoulders[0], shoulders[1], 0.5);
    in("trunk", 2, mix(middle, chest, 0.35), chest, 0.09, 0);
    // A limb of two pieces is told of once.
    std::vector<BodyFit::In> once;
    for (auto &each : out.in) {
        const auto known = std::ranges::find_if(once, [&](const auto &o) { return o.limb == each.limb && o.entity == each.entity; });
        if (known == once.end()) once.push_back(std::move(each));
        else if (each.depth > known->depth) *known = std::move(each);
    }
    std::ranges::stable_sort(once, std::ranges::greater{}, &BodyFit::In::depth);
    out.in = std::move(once);
    return out;
}

void InteractionFigures::draw(EntityId actor, Figure &f) {
    auto &animation = run_.animation();
    if (run_.game()->player() == actor) {
        before_eyes(actor, f, run_.interactions()->picture(actor));
        return;
    }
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
        if (grip.thing && body.legs) {
            carry(actor, f, i, picture);
            continue;
        }
        const auto &chest = picture.chest;
        const std::size_t holder = 1 - i;
        if (chest.thing && chest.grips[i] && body.legs && picture.hands[holder].thing == chest.thing) { // The other hand comes to it.
            const auto &with = f.hands[holder];
            Frame at = frame_of(before_chest(f, picture)) * frame_of(*chest.grips[i]);
            at.at = at.at + with.dodge;
            at = here * at;
            const animation::HandTarget target{{at.at.x, at.at.y, at.at.z}, at.turn};
            if (h.on && h.reads) (void)animation.move_grip(f.animator, Hand(i), target);
            else (void)animation.reach(f.animator, Hand(i), target, 0.45);
            h = {};
            h.on = h.contact = h.reads = true;
            h.at = at;
            continue;
        }
        // The clips reach as one who stands does, and swing the other arm back: into the chair, seated. It stays where it lies.
        const bool seated = !picture.seat_clip.empty() && body.legs && run_.interactions()->actor(actor).posture != "standing";
        if (!seated || (!f.upper && !grip.on) || grip.contact || h.thing) {
            f.laps[i].reset();
            f.acts[i] = f.upper || grip.on;
        } else {
            const auto model = run_.scene().world_transform(f.animator);
            if (const auto pose = std::exchange(f.acts[i], true) ? nullptr : animation.pose(f.animator); pose && model) {
                const auto &arm = body.rig->arm(Hand(i));
                const Frame wrist = frame_of(model->matrix) * frame_of((*pose)[arm.hand]);
                f.laps[i] = inverse(here) * Frame{wrist.at + turned(wrist.turn, V{arm.palm[0], arm.palm[1], arm.palm[2]} * wrist.scale), wrist.turn * arm.grip, 1};
            }
            if (f.laps[i]) {
                const Frame at = here * *f.laps[i];
                const animation::HandTarget target{{at.at.x, at.at.y, at.at.z}, at.turn};
                if (h.on) (void)animation.move_grip(f.animator, Hand(i), target);
                else (void)animation.reach(f.animator, Hand(i), target, 0.1);
                h = {};
                h.on = true;
                h.at = at;
                continue;
            }
        }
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
        const bool goes_on = h.on && h.serial == grip.serial && h.contact == grip.contact;
        // To take a thing the hand comes from below a table's top or a drawer's front, seated by the most: up first, and down
        // onto the grip just before its touch.
        constexpr int over_ticks = 16;
        const int n = goes_on ? std::min(h.n + 1, over_ticks) : 0;
        double over = goes_on ? h.up : 0;
        if (!goes_on && grip.contact) {
            const auto doing = run_.interactions()->actor(actor);
            const auto &by = doing.hands.object ? doing.hands : doing.body;
            const auto data = run_.interactions()->data(by.object);
            const auto *action = data ? data->action(by.action) : nullptr;
            const auto model = run_.scene().world_transform(f.animator);
            if (const auto pose = animation.pose(f.animator); pose && model && action && action->kind == assets::ObjectAction::Kind::Take)
                over = std::clamp(1.3 * (target.point[1] - (frame_of(model->matrix) * frame_of((*pose)[body.rig->arm(Hand(i)).hand])).at.y) + 0.15, 0.0, 0.45);
        }
        if (over > 0) {
            const V off = turned(here.turn, {0, over, -0.6 * over}) * (1 - ease(double(n) / over_ticks)); // Nearer to the body too.
            target.point = {target.point[0] + off.x, target.point[1] + off.y, target.point[2] + off.z};
        }
        if (goes_on) (void)animation.move_grip(f.animator, Hand(i), target);
        else (void)animation.reach(f.animator, Hand(i), target, 0.25);
        h = {};
        h.n = n;
        h.up = over;
        h.on = true;
        h.contact = grip.contact;
        h.serial = grip.serial;
        h.at = {{target.point[0], target.point[1], target.point[2]}, target.rotation.value_or(Q{0, 0, 0, 1}), 1};
    }
    f.fresh = false;
    f.was = here;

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
        f.free_for = 0;
    }
    f.held = picture.held;
    if (f.legs <= 0 && !f.going) return;
    // The action's clip fades for 12 ticks more, and half way up from a crouch both feet would be in the floor; then the floor gives
    // way over ten ticks, for a walk's clip has its toes a little in it.
    constexpr int clip_ticks = 12, give_ticks = 10;
    if (f.going) {
        f.legs = std::max(f.legs - 1.0 / 9, 0.0);
        if (++f.free_for > clip_ticks + give_ticks) {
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
        const Frame soon = frame_of(run_.interactions()->place_in(actor, 8));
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
        if (f.going) {
            const Frame &rest = body.standing.feet[i];
            const double floor = here.at.y - 0.04 * std::max(double(f.free_for - clip_ticks) / give_ticks, 0.0);
            chain.floor = {floor + rest.at.y, floor + (rest.at + turned(rest.turn, body.balls[i])).y, {body.balls[i].x, body.balls[i].y, body.balls[i].z}};
        }
        chains.push_back(std::move(chain));
    }
    (void)animation.set_ik(f.animator, std::move(chains));
}

} // namespace engine::runtime
