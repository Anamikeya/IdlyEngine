// The interaction proof's driver (Milestone 14, slice 1c). It knows its one room by heart: the names, places and sizes that
// Samples/InteractionProof/tools/generate_project.py writes. Everything the game sees of it (who is held where, which state has
// changed, where a chair is) follows from the ticks and the input alone; poses, hands and feet are pictures on top of that, and
// in first person there are none.
#include <engine/player/interaction_proof.h>
#include <engine/animation/character_rig.h>
#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <limits>
#include <numbers>
#include <utility>

namespace engine::player {
namespace {

using animation::ActionSlot;
using animation::Hand;
using gameplay::CharacterControl;
constexpr double pi = std::numbers::pi;
constexpr double degrees = pi / 180;
const commands::Context proof_context{"interaction-proof", 3};

// ---- Small mathematics: metres, +Y up, quaternions (x, y, z, w) ----
struct V {
    double x = 0, y = 0, z = 0;
};
V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V operator*(V a, double s) { return {a.x * s, a.y * s, a.z * s}; }
V mix(V a, V b, double t) { return a + (b - a) * t; }
double flat(V a) { return std::hypot(a.x, a.z); }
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
template <typename Matrix> V place_of(const Matrix &m) { return {double(m[12]), double(m[13]), double(m[14])}; }
template <typename Matrix> Q turn_of(const Matrix &m) {
    // Of a rotation alone: the mannequin's joints and the camera are not scaled.
    const double x0 = double(m[0]), x1 = double(m[1]), x2 = double(m[2]), y0 = double(m[4]), y1 = double(m[5]), y2 = double(m[6]), z0 = double(m[8]), z1 = double(m[9]), z2 = double(m[10]);
    const double trace = x0 + y1 + z2;
    if (trace > 0) return unit({y2 - z1, z0 - x2, x1 - y0, 1 + trace});
    if (x0 > y1 && x0 > z2) return unit({1 + x0 - y1 - z2, y0 + x1, z0 + x2, y2 - z1});
    if (y1 > z2) return unit({y0 + x1, 1 + y1 - x0 - z2, z1 + y2, z0 - x2});
    return unit({z0 + x2, z1 + y2, 1 + z2 - x0 - y1, x1 - y0});
}
double ease(double s) {
    s = std::clamp(s, 0.0, 1.0);
    return s * s * (3 - 2 * s);
}
double shorter(double angle) { return std::remainder(angle, 2 * pi); }

// A person's own space: +X their left, +Z ahead.
V ahead(double facing) { return {std::sin(facing), 0, std::cos(facing)}; }
V at(const ProofPlace &p, V own) {
    const V left{std::cos(p.facing), 0, -std::sin(p.facing)};
    return V{p.x, p.y + own.y, p.z} + left * own.x + ahead(p.facing) * own.z;
}
V own_of(const ProofPlace &p, V world) {
    const V d = world - V{p.x, p.y, p.z};
    return {d.x * std::cos(p.facing) - d.z * std::sin(p.facing), d.y, d.x * std::sin(p.facing) + d.z * std::cos(p.facing)};
}
// Where to stand, facing so, for `point` to be this far to the left and ahead.
ProofPlace standing_for(V point, double facing, double left, double forward) {
    const V p = point - V{std::cos(facing), 0, -std::sin(facing)} * left - ahead(facing) * forward;
    return {p.x, 0, p.z, facing};
}

// Something on its way, eased at both ends, in ticks.
struct Way {
    double from = 0, to = 0;
    int ticks = 0, n = 0;
    double now() const { return in(0); }
    double in(int later) const { return ticks > 0 ? from + (to - from) * ease(double(n + later) / ticks) : to; }
    bool done() const { return n >= ticks; }
    void go(double where, int over) { *this = {now(), where, over, 0}; }
    void put(double where) { *this = {where, where, 0, 0}; }
    void tick() { n = std::min(n + 1, ticks); }
};

// ---- The room, as the generator writes it ----
constexpr double chair_out = 0.60;       // Metres along +Z that the chair is pulled out; pushed in it stands at 0.
constexpr V chair_rail{0, 0.86, 0.205};  // The middle of its back's top rail, from the chair.
constexpr double drawer_shut = -2.75, drawer_out = 0.30;
constexpr V drawer_at{drawer_shut, 0.97, -0.9};
constexpr V drawer_handle{0.045, 0.01, 0}; // From the drawer.
constexpr V folder_at{1.6, 0.81, -2.325};
constexpr V folder_edge{0, 0, 0.13};       // Where a hand takes it, from its middle: 2.5 cm in from the near edge.
constexpr double table_top = 0.75;
struct Box {
    double x0, z0, x1, z1;
};

// ---- The person ----
animation::CharacterSpec person() {
    // The mannequin, measured in slice 1b (Tests/Animation/mannequin.h). A character file will say it (plan 2.1).
    animation::CharacterSpec spec;
    spec.upper_body = "DEF-spine.001";
    spec.left.upper = "DEF-upper_arm.L";
    spec.left.fore = "DEF-forearm.L";
    spec.left.hand = "DEF-hand.L";
    spec.left.bend_axis = {-1, 0, 0};
    spec.left.palm = {0.032f, 0.092f, 0.005f};
    spec.left.fingers = {0, 1, 0};
    spec.left.palm_faces = {1, 0, 0};
    return spec;
}
constexpr const char *idle_clip = "Idle_Loop", *reach_clip = "PickUp_Table", *sit_clip = "Sitting_Enter", *seated_clip = "Sitting_Idle_Loop",
                     *rise_clip = "Sitting_Exit";
constexpr std::array<const char *, 2> thighs{"DEF-thigh.L", "DEF-thigh.R"}, shins{"DEF-shin.L", "DEF-shin.R"}, feet{"DEF-foot.L", "DEF-foot.R"}, toes{"DEF-toe.L", "DEF-toe.R"};
// PickUp_Table touches at 0.28 s: the hand sets out as the clip begins, which is the 0.25 s of slice 1b.
constexpr int touch_ticks = 16;
constexpr double reach_seconds = 0.25, back_seconds = 0.2;
constexpr int sit_ticks = 78, rise_ticks = 62; // 1.30 s and 1.03 s.
constexpr double seat_ahead = 0.235; // The middle of the chair is this far behind the point a sitter's feet are held at.
constexpr double seated_eye = 1.30, look_sensitivity = 0.0022; // The second is the player behavior's own.
constexpr double seated_z = -0.03; // The held point at the table: its edge is then just before the belly.
constexpr double table_seat = 0.285, table_edge = 0.10; // How high the held point goes, and how far in front of the edge it is.
constexpr double capsule = 0.30;
// The folder in the left hand: the palm beside the leg, the fingers down and a little ahead, the back of the hand outwards.
constexpr V carried_at{0.37, 0.80, 0.02};
const Q carried_turn = about_x(-12 * degrees) * Q{-0.5, -0.5, -0.5, 0.5};

enum class Posture { Standing, Chair, Table };

// What goes over to the other view, or into a fresh run of the same scene: nothing on its way.
struct Carried {
    bool chair_out = false, drawer_open = false, folder = false;
    Posture posture = Posture::Standing;
    int edge = 0; // Of the table, sat on.
    bool from_left = false;
    ProofPlace body;
    double view_yaw = 0, view_pitch = 0;
};
using Carry = std::shared_ptr<std::optional<Carried>>;

struct Edge {
    V middle, out; // Its middle, and which way is away from the table.
};
constexpr std::array<Edge, 3> table_edges{{{{0.7, 0, -0.4}, {1, 0, 0}}, {{-0.7, 0, -0.4}, {-1, 0, 0}}, {{0, 0, -0.8}, {0, 0, -1}}}};
ProofPlace on_edge(int edge, double before) {
    const auto &e = table_edges[std::size_t(edge)];
    const V p = e.middle + e.out * before;
    return {p.x, 0, p.z, std::atan2(e.out.x, e.out.z)};
}

class InteractionProof final : public runtime::RunDriver {
public:
    InteractionProof(Carry carry, std::optional<Carried> start) : carry_(std::move(carry)), start_(std::move(start)) {}

    // The scene as the last view left it.
    static void prepare(SceneSnapshot &scene, const Carried &c) {
        EntityId player = 0;
        for (const auto &e : scene.entities)
            if (e.name == "Player") player = e.id;
        const Q look = about_y(c.view_yaw) * about_x(c.view_pitch);
        for (auto &e : scene.entities) {
            auto &t = e.transform;
            if (e.name == "Chair") t.position.z = c.posture == Posture::Chair ? seated_z + seat_ahead : c.chair_out ? chair_out : 0;
            if (e.name == "Drawer") t.position.x = drawer_shut + (c.drawer_open ? drawer_out : 0);
            if (e.id == player) {
                t.position = {c.body.x, c.body.y, c.body.z};
                if (e.components.animator) {
                    const Q q = about_y(c.body.facing);
                    t.rotation = {q[0], q[1], q[2], q[3]};
                }
            }
            if (e.components.camera) t.rotation = {look[0], look[1], look[2], look[3]};
        }
    }

    void begin(runtime::PlaySession &run) override {
        run_ = &run;
        const auto scene = run.scene().snapshot();
        for (const auto &e : scene.entities) {
            if (e.name == "Player") player_ = e.id;
            if (e.name == "Chair") chair_id_ = e.id;
            if (e.name == "Drawer") drawer_id_ = e.id;
            if (e.name == "Folder") folder_id_ = e.id;
            if (e.name == "Eye") eye_id_ = e.id;
        }
        game_ = run.game();
        if (!game_ || !player_ || !chair_id_ || !drawer_id_ || !folder_id_ || !eye_id_) {
            run.report_issue("Interaction proof: this is not its room");
            game_ = nullptr;
            return;
        }
        first_person_ = game_->player() == player_;
        if (!first_person_) learn_body();
        if (start_) {
            chair_out_ = start_->chair_out;
            drawer_open_ = start_->drawer_open;
            posture_ = start_->posture;
            edge_ = start_->edge;
            from_left_ = start_->from_left;
            body_ = start_->body;
            if (start_->folder) take_folder(true);
        }
        chair_.put(posture_ == Posture::Chair ? seated_z + seat_ahead : chair_out_ ? chair_out : 0);
        drawer_.put(drawer_open_ ? drawer_out : 0);
        body_ = standing();
        if (posture_ == Posture::Standing) {
            if (folder_) carry_beside(0);
            return;
        }
        body_ = start_->body;
        hold_ = body_;
        said(game_->hold_character(player_));
        send_body(body_);
        look_seated();
        if (drawn_) {
            stance_ = seated_stance_;
            for (std::size_t i = 0; i < 2; ++i) foot_[i] = {at(body_, seated_stance_[i].at), foot_turn(i, body_.facing)};
            legs_ = 1;
            hanging_ = posture_ == Posture::Table;
            play(seated_clip, 0, true);
        }
        if (folder_) hold_folder_seated(0);
    }

    void before_characters(runtime::PlaySession &, const gameplay::InputFrame &input) override {
        if (!game_) return;
        ++ticks_;
        const double push = std::hypot(input.forward(), input.right());
        if (push < 0.2) let_go_since_ = true;
        pushing_ = push > 0.5;
        const bool new_push = pushing_ && let_go_since_;
        const auto went_down = [&](std::string_view name) { return input.went_down(name).value_or(false); };
        const bool use = went_down("Interact");
        if (use || went_down("Other")) let_go_since_ = push < 0.2; // Only a push begun after the press counts (plan 2.2).
        held_now_ = game_->character_status(player_).value_or(gameplay::CharacterStatus{}).control == CharacterControl::Held;
        if (!held_now_) body_ = standing();
        note_ticks_ = std::max(note_ticks_ - 1, 0);

        if (std::exchange(stopping_, false)) {
            stopping_ = !stop_here(); // There was room when it was asked; beside something that only just moved it takes a tick more.
            return;
        }
        if (steps_.empty() && posture_ == Posture::Standing) {
            choose();
            if (use && offer_.use) offer_.use();
            else if (went_down("Other") && offer_.other) offer_.other();
            else if (went_down("View")) other_view();
        } else if (steps_.empty()) {
            if (use || new_push || leave_asked_) get_up();
            else if (went_down("View")) other_view();
        } else if ((new_push || (use && ticks_ - began_ > 15)) && leave()) return; // Not a key that was pressed twice in haste.
        run_steps();
        move_things();
    }

    void before_animation(runtime::PlaySession &) override {
        if (!game_ || !drawn_) return;
        move_feet();
        move_hands();
    }

    std::vector<std::pair<std::string, std::string>> prompts() const override {
        std::vector<std::pair<std::string, std::string>> out;
        if (!game_) return out;
        if (note_ticks_ > 0) out.emplace_back("", note_);
        if (!steps_.empty()) {
            // What E or a step does now; an action that is nearly over only says what it is.
            const bool sitting = action_ == "sit down" || action_ == "sit on the table";
            if (sitting && leave_asked_) out.emplace_back("", posture_ == Posture::Standing ? "Stopping as soon as this is done" : "Getting up again as soon as you sit");
            else if (steps_.front().can_stop) out.emplace_back("Interact", "Stop (or move)");
            else if (sitting) out.emplace_back("Interact", posture_ == Posture::Standing ? "Stop once the chair is out (or move)" : "Get up again (or move)");
            else out.emplace_back("", doing_);
            return out;
        }
        if (posture_ != Posture::Standing) out.emplace_back("Interact", "Get up (or move)");
        else {
            if (offer_.use) out.emplace_back("Interact", offer_.use_text);
            if (offer_.other) out.emplace_back("Other", offer_.other_text);
        }
        out.emplace_back("View", first_person_ ? "See yourself from outside" : "See through your own eyes");
        return out;
    }
    std::vector<std::pair<std::string, std::variant<double, std::string>>> state() const override {
        const auto r = report();
        return {{"action", r.action}, {"step", r.step}, {"posture", r.posture}, {"chair", r.chair_out ? "out" : "in"}, {"drawer", r.drawer_open ? "open" : "closed"},
                {"folder", r.folder_held ? "held" : "put down"}, {"chair_out_m", r.chair}, {"drawer_out_m", r.drawer}, {"body_x", r.body.x}, {"body_y", r.body.y},
                {"body_z", r.body.z}, {"body_facing", r.body.facing}, {"view", first_person_ ? "first person" : "third person"},
                {"offers", steps_.empty() && posture_ == Posture::Standing ? offer_.use_text : ""}};
    }
    ProofReport report() const {
        ProofReport r;
        if (!steps_.empty()) {
            r.action = action_;
            r.step = steps_.front().name;
        }
        r.posture = posture_ == Posture::Chair ? "chair" : posture_ == Posture::Table ? "table" : "standing";
        r.body = body_;
        r.hold = hold_;
        r.chair = chair_.now();
        r.drawer = drawer_.now();
        r.chair_out = chair_out_;
        r.drawer_open = drawer_open_;
        r.folder_held = folder_;
        for (std::size_t i = 0; i < 2; ++i) {
            r.touching[i] = hand_[i].on && hand_[i].contact && hand_[i].since > int(reach_seconds * 60 + 0.5);
            if (hand_[i].on) r.grips[i] = target_of(hand_[i]);
            r.planted[i] = legs_ >= 1 && !hanging_ && foot_[i].ticks == 0 && std::abs(foot_[i].at.y - stance_[i].at.y) < 0.002;
        }
        return r;
    }

private:
    // ---- What an action is made of: steps, one after the other ----
    struct Step {
        std::string name;
        std::function<void()> begin;
        std::function<bool(int)> tick; // With the ticks since it began, 0 at first; true at its end.
        bool can_stop = false;         // A new push ends the action here, with nothing changed,
        std::optional<ProofPlace> back{}; // and after a step back to this place when there is no room where they are.
        bool begun = false;
        int n = 0;
    };
    void step(std::string name, std::function<void()> begin, std::function<bool(int)> tick, bool can_stop = false, std::optional<ProofPlace> back = std::nullopt) {
        steps_.push_back({std::move(name), std::move(begin), std::move(tick), can_stop, back});
    }
    void run_steps() {
        if (steps_.empty()) return;
        // A step may clear the queue, so it is looked at again after each call.
        if (!steps_.front().begun) {
            steps_.front().begun = true;
            if (const auto begin = steps_.front().begin) begin();
        }
        if (!steps_.empty()) {
            const auto tick = steps_.front().tick;
            const bool over = !tick || tick(steps_.front().n++);
            if (over && !steps_.empty()) steps_.pop_front();
        }
        if (steps_.empty()) {
            action_.clear();
            if (posture_ == Posture::Standing) {
                hold_.reset();
                leave_asked_ = false;
            }
        }
    }
    void start(std::string action, std::string doing) {
        steps_.clear();
        offer_ = {};
        action_ = std::move(action);
        doing_ = std::move(doing);
        began_ = ticks_;
        leave_asked_ = false;
    }
    void say(std::string note) {
        note_ = std::move(note);
        note_ticks_ = 150;
    }
    void said(const Result<void> &done) {
        if (!done) run_->report_issue("Interaction proof, " + action_ + ": " + done.error().message);
    }

    // The person's own eye, or the camera behind them. In first person a look between two ticks is in the scene only once the host
    // has drawn a frame, so the way it looks is asked of the game: the same input has to give the same state at any frame rate.
    struct Eye {
        V at;
        Q turn{0, 0, 0, 1};
        double yaw = 0, pitch = 0;
    };
    std::optional<Eye> eye() const {
        const auto t = run_->scene().world_transform(eye_id_);
        if (!t) return std::nullopt;
        Eye e{place_of(t->matrix), turn_of(t->matrix), std::atan2(t->matrix[8], t->matrix[10]), std::asin(std::clamp(-t->matrix[9], -1.0, 1.0))};
        if (const auto view = game_->player_view()) {
            e.yaw = view->yaw;
            e.pitch = view->pitch;
            e.turn = about_y(e.yaw) * about_x(e.pitch);
        }
        return e;
    }

    ProofPlace standing() const {
        const auto s = game_->character_status(player_);
        if (!s) return body_;
        return {double(s->place.feet.x), double(s->place.feet.y), double(s->place.feet.z), s->place.facing};
    }
    static gameplay::CharacterPlace character_place(const ProofPlace &p) { return {{float(p.x), float(p.y), float(p.z)}, p.facing}; }

    // A new push or E in the middle of an action. True when this tick is over with it. What is on its way is finished first, and
    // then left: a posture is taken up and given up again, and the chair comes out without anybody sitting down on it.
    bool leave() {
        leave_asked_ = true;
        if (!steps_.front().can_stop) return false;
        if (!held_now_ || game_->character_fits(player_, character_place(body_))) return stop_here();
        if (const auto back = steps_.front().back) {
            steps_.clear();
            align("step back", *back, true, false);
            let_go();
        }
        return false;
    }
    // Ends the action where the person stands, if there is room. The knees that gave on a step are straight again first: with the
    // feet in the floor there is none.
    bool stop_here() {
        if (!held_now_) (void)game_->stop_walking(player_);
        else if (dip_ > 0) {
            dip_ = 0;
            glide_ = {body_, body_, 0, 0};
            send_body(body_);
            stopping_ = true;
            return true;
        } else if (!game_->release_character(player_)) return false;
        free_body();
        steps_.clear();
        action_.clear();
        hold_.reset();
        leave_asked_ = false;
        return true;
    }
    // The clips and feet have the body again.
    void free_body() {
        if (!drawn_) return;
        said(animation().release_action(player_, ActionSlot::Body, 0.2));
        let_hands_go();
        hanging_ = true; // Whatever is left of the feet's own places goes along with the body.
        for (std::size_t i = 0; i < 2; ++i) carried_[i] = own_of(body_, foot_[i].at);
        legs_going_ = true;
    }

    // ---- Choosing: what is near and looked at ----
    struct Offer {
        std::string use_text, other_text;
        std::function<void()> use, other;
    };
    void choose() {
        offer_ = {};
        const auto from = eye();
        if (!from) return;
        const V look{-std::sin(from->yaw), 0, -std::cos(from->yaw)};
        double best = 1e9;
        const auto consider = [&](V point, double most, Offer offer) {
            const V d = point - V{body_.x, 0, body_.z};
            const double away = std::max(flat(d), 1e-6), side = (d.x * look.x + d.z * look.z) / away;
            if (away > most || (side < 0.2 && away > 0.9)) return;
            if (const double score = away + 0.8 * (1 - side); score < best) {
                best = score;
                offer_ = std::move(offer);
            }
        };
        consider({0, 0, chair_.now()}, 1.7,
                 chair_out_ ? Offer{"Sit down", "Push the chair in", [this] { sit_on_chair(); }, [this] { move_chair(false); }}
                            : Offer{"Pull the chair out and sit down", "Pull the chair out", [this] { sit_on_chair(); }, [this] { move_chair(true); }});
        for (int i = 0; i < int(table_edges.size()); ++i)
            consider(table_edges[std::size_t(i)].middle, 1.4, {"Sit on the table", "", [this, i] { sit_on_table(i); }, {}});
        consider({drawer_at.x + drawer_.now(), 0, drawer_at.z}, 1.5, {drawer_open_ ? "Close the drawer" : "Open the drawer", "", [this] { move_drawer(); }, {}});
        consider({folder_at.x, 0, folder_at.z}, 1.5, {folder_ ? "Put the folder back" : "Take the folder", "", [this] { move_folder(); }, {}});
        // Pushing the chair in stays at hand where the table is nearer, as it is after getting up.
        if (!offer_.other && std::hypot(body_.x, body_.z - chair_.now()) < 1.2) {
            offer_.other_text = chair_out_ ? "Push the chair in" : "Pull the chair out";
            offer_.other = [this] { move_chair(!chair_out_); };
        }
    }

    // ---- Getting there ----
    std::vector<Box> in_the_way(double wider) const {
        std::vector<Box> all{{-0.7, -0.8, 0.7, 0}, {-0.22, chair_.now() - 0.22, 0.22, chair_.now() + 0.235}, {-3.2, -1.32, drawer_shut + drawer_.now() + 0.05, -0.48}, {1.0, -2.6, 2.2, -2.2}};
        for (auto &b : all) b = {b.x0 - wider, b.z0 - wider, b.x1 + wider, b.z1 + wider};
        return all;
    }
    // Whether a straight way misses every box.
    static bool clear(V a, V b, const std::vector<Box> &boxes) {
        for (const auto &box : boxes) {
            double from = 0, to = 1;
            const auto cut = [&](double start, double way, double low, double high) {
                if (std::abs(way) < 1e-9) {
                    if (start <= low || start >= high) to = -1;
                    return;
                }
                const double t0 = (low - start) / way, t1 = (high - start) / way;
                from = std::max(from, std::min(t0, t1));
                to = std::min(to, std::max(t0, t1));
            };
            cut(a.x, b.x - a.x, box.x0, box.x1);
            cut(a.z, b.z - a.z, box.z0, box.z1);
            if (from < to - 1e-9) return false;
        }
        return true;
    }
    // Where to walk to now, on the shortest way round the furniture's corners. The plan's straight line would end at the chair.
    V next_point(V from, V to) const {
        const auto boxes = in_the_way(capsule - 0.02);
        std::vector<V> points{from, to};
        for (const auto &b : in_the_way(capsule + 0.06))
            for (const V corner : {V{b.x0, 0, b.z0}, V{b.x0, 0, b.z1}, V{b.x1, 0, b.z0}, V{b.x1, 0, b.z1}})
                if (std::abs(corner.x) < 2.88 && std::abs(corner.z) < 2.28) points.push_back(corner);
        std::vector<double> left(points.size(), 1e9);
        std::vector<std::size_t> then(points.size(), 1);
        std::vector<bool> done(points.size());
        left[1] = 0;
        for (;;) {
            std::size_t nearest = points.size();
            for (std::size_t i = 0; i < points.size(); ++i)
                if (!done[i] && left[i] < 1e9 && (nearest == points.size() || left[i] < left[nearest])) nearest = i;
            if (nearest == points.size()) return to; // No way round: the walk says that it is blocked.
            if (nearest == 0) return points[then[0]];
            done[nearest] = true;
            for (std::size_t i = 0; i < points.size(); ++i)
                if (const double way = left[nearest] + flat(points[i] - points[nearest]); !done[i] && way < left[i] && clear(points[i], points[nearest], boxes)) {
                    left[i] = way;
                    then[i] = nearest;
                }
        }
    }
    // Walks to `stand` until the person is near enough to step on from where they are; then holds them.
    void go_to(ProofPlace stand, std::function<bool()> near_enough = {}) {
        if (!near_enough) near_enough = [this, stand] { return flat(V{stand.x - body_.x, 0, stand.z - body_.z}) < 0.40; };
        step(
            "walk", [this] { walking_to_.reset(); },
            [this, stand, near_enough](int) {
                const V to{stand.x, 0, stand.z}, from{body_.x, 0, body_.z};
                const auto status = game_->character_status(player_);
                if (near_enough() || (status && status->control == CharacterControl::Guided && status->arrived && flat(to - from) <= 0.06)) {
                    take_body();
                    return true;
                }
                if (walking_to_ && status && status->control == CharacterControl::Free) {
                    say("Something is in the way");
                    steps_.clear();
                    return true;
                }
                const V next = next_point(from, to);
                if (!walking_to_ || flat(next - *walking_to_) > 0.01) {
                    walking_to_ = next;
                    said(game_->walk_character_to(player_, {float(next.x), float(body_.y), float(next.z)}));
                }
                return false;
            },
            true);
    }
    void take_body() {
        said(game_->hold_character(player_));
        body_ = standing();
        glide_ = {body_, body_, 0, 0};
        if (!drawn_) return;
        play(idle_clip, 0.2, true);
        stance_ = idle_stance_;
        // The feet go on from where the walk has them.
        // Of the pose and this tick's own place: a run that draws no frames has not told the animation where the body is.
        if (const auto pose = animation().pose(player_))
            for (std::size_t i = 0; i < 2; ++i) {
                const auto &now = (*pose)[foot_joints_[i]];
                foot_[i] = {at(body_, place_of(now)), about_y(body_.facing) * turn_of(now)};
                // Whatever of its stride is left, it comes down flat where it is.
                auto &f = foot_[i];
                f.from = f.at;
                f.to = {f.at.x, stance_[i].at.y, f.at.z};
                f.from_turn = f.turn;
                f.to_turn = foot_turn(i, body_.facing);
                f.ticks = 8;
            }
        legs_ = 1;
        legs_going_ = hanging_ = false;
        settled_ticks_ = 0;
    }
    // Steps to a point, turning on the way, and stands there with the feet as asked.
    struct Stance {
        V at;
        Q turn{0, 0, 0, 1};
    };
    void align(std::string name, ProofPlace to, bool seated_feet, bool can_stop = true, std::optional<V> look = std::nullopt, std::optional<ProofPlace> back = std::nullopt) {
        step(
            std::move(name),
            [this, to, seated_feet, look] {
                hold_ = to;
                if (look) look_to(*look);
                if (drawn_) stance_ = seated_feet ? seated_stance_ : idle_stance_;
                glide_to(to);
            },
            [this](int) { return glide_.done() && settled(); }, can_stop, back);
    }
    void glide_to(const ProofPlace &to) {
        const double way = std::hypot(to.x - body_.x, to.y - body_.y, to.z - body_.z), turn = std::abs(shorter(to.facing - body_.facing));
        // Eased at both ends, the fastest is half as fast again as the mean: 0.9 m/s and 330 (first person 170) degrees a second.
        const double seconds = std::max({1.5 * way / 0.9, 1.5 * turn / ((first_person_ ? 170 : 330) * degrees), 0.1});
        glide_over(to, int(std::ceil(seconds * 60)));
    }
    void glide_over(const ProofPlace &to, int ticks) {
        glide_ = {body_, to, ticks, 0};
        feet_to_.reset();
    }

    // Lets the person go, and tries again next tick beside something that only just moved.
    void let_go() {
        step(
            "let go",
            [this] {
                rest();
                if (drawn_) stance_ = idle_stance_;
            },
            [this](int n) {
                if (!settled() && !pushing_) return false;
                if (game_->release_character(player_)) {
                    free_body();
                    return true;
                }
                if (n % 60 == 59) say("No room here");
                return false;
            });
    }

    // ---- The chair ----
    ProofPlace behind_chair(double chair) const {
        return standing_for(chair_rail + V{0, 0, chair}, pi, folder_ ? -0.08 : 0.08, 0.53);
    }
    void pull_or_push(bool out) {
        const ProofPlace from = behind_chair(chair_.now()), to = behind_chair(out ? chair_out : 0);
        go_to(from);
        align("step up", from, false, true, chair_rail + V{0, 0, chair_.now()});
        grab("take the chair", Frame::Chair, chair_rail, about_x(-25 * degrees), touch_ticks);
        step(
            out ? "pull" : "push",
            [this, out, to] {
                chair_out_ = out;
                chair_.go(out ? chair_out : 0, 58);
                hold_ = to;
                glide_over(to, 58);
            },
            [this](int) { return chair_.done(); });
    }
    void move_chair(bool out) {
        start(out ? "pull the chair out" : "push the chair in", out ? "Pulling the chair out" : "Pushing the chair in");
        pull_or_push(out);
        let_go();
    }
    void sit_on_chair() {
        start("sit down", "Sitting down");
        if (!chair_out_) {
            pull_or_push(true);
            let_go();
        }
        // Between the chair and the table from the side the person is on.
        step("look", [this] {
            if (leave_asked_) {
                steps_.clear(); // Left while the chair came out: it stays out, and nobody sits down.
                return;
            }
            from_left_ = body_.x < 0;
            const ProofPlace seat{0, 0, chair_out - seat_ahead, pi}, beside = beside_seat(from_left_);
            // The way in is past the seat's front corner, not over it: they walk on until a straight line goes clear of it.
            go_to(beside, [this, beside, seat] {
                const V from{body_.x, 0, body_.z};
                return flat(V{beside.x, 0, beside.z} - from) < 0.40 && clear(from, {seat.x, 0, seat.z}, {{-0.42, chair_out - 0.22, 0.42, chair_out + 0.5}});
            });
            // Turned first, if they come from the side: a foot set down on the way with its heel to the chair would be in its leg.
            step("turn", [this, beside] {
                if (std::abs(shorter(beside.facing - body_.facing)) < 20 * degrees) return;
                if (drawn_) stance_ = seated_stance_;
                glide_to({body_.x, 0, body_.z, beside.facing});
            }, [this](int) { return glide_.ticks == 0 || (glide_.done() && settled()); }, true);
            align("step in", seat, true, true, V{0, table_top, -1.2}, beside);
            step("sit",
                 [this] {
                     posture_ = Posture::Chair;
                     look_seated();
                     play(sit_clip, 0.25, false);
                     if (folder_ && !drawn_) hold_folder_seated(0.4);
                 },
                 [this](int n) {
                     if (n == 20 && folder_) hold_folder_seated(0.4);
                     if (n == sit_ticks) play(seated_clip, 0.3, true);
                     // Two shuffles forward with the chair, the first while the hips settle. Who wants to leave stays where they are.
                     const double left = seated_z - body_.z;
                     if (n == 62 && !leave_asked_) shuffle(left / 2);
                     if (n == 98 && !leave_asked_) shuffle(left);
                     return n >= (leave_asked_ ? sit_ticks : 99) && glide_.done() && chair_.done() && settled();
                 });
        }, nullptr);
    }
    static ProofPlace beside_seat(bool left) { return {left ? -0.62 : 0.62, 0, chair_out - seat_ahead, pi}; }
    // The chair and who sits on it, together. Going forward the feet go first, or the chair's legs would run into the shins.
    void shuffle(double by) {
        ProofPlace to = body_;
        to.z += by;
        hold_ = to;
        const int first = by < 0 && drawn_ ? shuffle_feet_first : 0;
        glide_over(to, 28);
        if (first) feet_to_ = to;
        chair_.go(chair_.now() + by, 28);
        glide_.n = chair_.n = -first;
    }
    static constexpr int shuffle_feet_first = 8;
    void look_seated() {
        gameplay::CharacterView view;
        view.height = seated_eye;
        if (first_person_) {
            // Where the head is: behind the feet.
            const V eye = at(body_, {0, seated_eye, -0.12});
            view.eye = physics::Vec3{float(eye.x), float(eye.y), float(eye.z)};
        }
        view.yaw_limit = 110;
        view.pitch_min = -75;
        view.pitch_max = 60;
        said(game_->set_character_view(player_, view));
        seated_view_ = true;
    }
    // First person: the view tips up or down to what is being done, while the person steps up to it. Then it is theirs again.
    void look_to(V point) {
        looks_at_ = point;
        look_ticks_ = first_person_ ? 45 : 0;
    }
    void tip_view() {
        if (look_ticks_ <= 0) return;
        --look_ticks_;
        const auto from = eye();
        if (!from) return;
        const V to = looks_at_ - from->at;
        const double wanted = std::atan2(to.y, std::max(flat(to), 0.3));
        game_->look(0, -std::clamp((wanted - from->pitch) * 0.12, -1.6 * degrees, 1.6 * degrees) / look_sensitivity);
    }

    // ---- The table ----
    void sit_on_table(int edge) {
        start("sit on the table", "Sitting down");
        const ProofPlace stand = on_edge(edge, capsule + 0.05), hold = on_edge(edge, table_edge);
        go_to(stand);
        step("lift", [this] {
            if (folder_) lift_folder_over();
        }, [this](int n) { return !folder_ || !drawn_ || n >= 10; }, true);
        align("turn round", hold, true, true, at(hold, {0, 1.1, 2}), stand);
        step("sit",
             [this, edge] {
                 edge_ = edge;
                 posture_ = Posture::Table;
                 look_seated();
                 play(sit_clip, 0.25, false);
                 if (folder_ && !drawn_) hold_folder_seated(0.4);
             },
             [this](int n) {
                 // The clip lowers the hips by 0.34 m; the body rises as they come down, so they slide back at the table's height.
                 raise(ease((n + 1 - 0.37 * 60) / (0.56 * 60)));
                 if (n == 20 && folder_) hold_folder_seated(0.4);
                 if (n == sit_ticks) play(seated_clip, 0.3, true);
                 return n > sit_ticks + 6;
             });
    }
    void raise(double share) {
        body_.y = table_seat * share;
        glide_ = {body_, body_, 0, 0};
        hold_ = body_;
        if (share > 0 && !hanging_) {
            for (std::size_t i = 0; i < 2; ++i) carried_[i] = own_of(body_, {foot_[i].at.x, foot_[i].at.y + body_.y, foot_[i].at.z});
            hanging_ = true;
        } else if (share <= 0 && hanging_) hanging_ = false;
    }

    void get_up() {
        const bool table = posture_ == Posture::Table;
        // Asked before anything moves: the first side that has room, the one they came from first.
        std::optional<ProofPlace> way_out;
        if (table) {
            if (const auto p = on_edge(edge_, capsule + 0.05); game_->character_fits(player_, character_place(p))) way_out = p;
        } else
            for (const bool left : {from_left_, !from_left_})
                if (const ProofPlace p = beside_seat(left); !way_out && game_->character_fits(player_, character_place(p))) way_out = p;
        leave_asked_ = false;
        if (!way_out) {
            say("No room to get up");
            return;
        }
        start("get up", "Getting up");
        // Still where they sat down, who got up at once.
        if (const double whole = chair_out - seat_ahead - body_.z; !table && whole > 0.001)
            step("push back",
                 [this] {
                     if (folder_) hold_folder_seated(0.2);
                 },
                 [this, whole](int n) {
                     if (n == 0) shuffle(whole / 2);
                     if (n == 30) shuffle(whole - whole / 2);
                     return n >= 52;
                 });
        step("rise",
             [this] {
                 said(game_->set_character_view(player_, std::nullopt));
                 seated_view_ = false;
                 play(rise_clip, 0.15, false);
                 if (folder_ && !drawn_) pick_up_before_eye(folder_to_, 36);
             },
             [this, table](int n) {
                 if (table) raise(1 - ease((n + 1 - 0.20 * 60) / (0.52 * 60)));
                 if (n == 24) let_hands_go(0.35);
                 return n >= rise_ticks - 1;
             });
        step("stand", [this] { posture_ = Posture::Standing; }, nullptr);
        align("step out", *way_out, true, false); // Side by side until clear: a foot set back would go through the seat.
        let_go();
    }

    // ---- The drawer ----
    void move_drawer() {
        const bool open = !drawer_open_;
        start(open ? "open the drawer" : "close the drawer", open ? "Opening the drawer" : "Closing the drawer");
        const double left = folder_ ? -0.08 : 0.08;
        const V shut = drawer_at + drawer_handle, out = shut + V{drawer_out, 0, 0};
        const ProofPlace at_shut = standing_for(shut, -pi / 2, left, 0.66), at_open = standing_for(out, -pi / 2, left, 0.48);
        const ProofPlace from = open ? at_shut : at_open, to = open ? at_open : at_shut;
        go_to(from);
        align("step up", from, false, true, (open ? shut : out) + V{0, 0.05, 0});
        // Shut, the lean of the whole clip goes with the arm; open, the handle is nearer, and the lean comes with the push.
        grab("take the handle", Frame::Drawer, drawer_handle, about_y(pi / 2), open ? touch_ticks : 8);
        step(open ? "pull" : "push",
             [this, open, to] {
                 drawer_open_ = open;
                 drawer_.go(open ? drawer_out : 0, 34);
                 hold_ = to;
                 glide_over(to, 34);
             },
             [this, open](int n) {
                 if (n == (open ? 8 : 4)) stop_clip(false);
                 if (!open && n == 12) stop_clip(true);
                 if (!open && n == 28) stop_clip(false);
                 return drawer_.done();
             });
        let_go();
    }

    // ---- The folder ----
    ProofPlace at_folder() const { return standing_for(folder_at + folder_edge, pi, 0.08, 0.54); }
    void move_folder() {
        const bool take = !folder_;
        start(take ? "take the folder" : "put the folder back", take ? "Taking the folder" : "Putting the folder back");
        const ProofPlace hold = at_folder();
        go_to(hold);
        align("step up", hold, false, true, folder_at);
        const V grip = folder_at + folder_edge;
        if (take) {
            grab("take", Frame::World, grip, {0, 0, 0, 1}, touch_ticks);
            step("lift",
                 [this] {
                     take_folder(false);
                     play(idle_clip, 0.45, true);
                     swing(hand_[0], carried_at, carried_turn, 44);
                 },
                 [](int n) { return n >= 44; });
        } else {
            step("put down",
                 [this] {
                     carry_beside(0.15);
                 },
                 [this, grip](int n) {
                     if (n == 4) swing(hand_[0], own_of(body_, grip), about_y(-body_.facing), 44);
                     if (n == 4 && !drawn_) lay_folder(folder_at, {0, 0, 0, 1}, 40);
                     if (n == 32) play(reach_clip, 0.2, false);
                     if (n == 48) stop_clip(true);
                     return n >= 48;
                 });
            step("leave it", [this] { put_folder(); }, [](int n) { return n >= 4; });
        }
        let_go();
    }
    // How the folder hangs in the left hand's joint, taken by its near edge: as it lay when the palm was on it.
    std::pair<V, Q> folder_in_hand() const {
        if (!drawn_) return {};
        const auto &arm = character_->arm(Hand::Left);
        const Q joint = back(arm.grip); // The grip was not turned: its fingers point to -Z.
        const V wrist = folder_at + folder_edge - turned(joint, {arm.palm[0], arm.palm[1], arm.palm[2]});
        return {turned(back(joint), folder_at - wrist), back(joint)};
    }
    void take_folder(bool at_once) {
        folder_ = true;
        Transform t = run_->scene().local_transform(folder_id_).value_or(Transform{});
        std::vector<commands::Command> all;
        if (drawn_) {
            const auto [p, q] = folder_in_hand();
            t.position = {p.x, p.y, p.z};
            t.rotation = {q[0], q[1], q[2], q[3]};
            all = {commands::SetParent{folder_id_, player_}, commands::SetAttachToBone{folder_id_, AttachToBoneComponent{character_joint(Hand::Left)}}, commands::SetTransform{folder_id_, t}};
        } else {
            pick_up_before_eye({folder_at, {0, 0, 0, 1}}, at_once ? 0 : 24);
            return;
        }
        execute(all);
        run_->draw_at_once(folder_id_);
    }
    // First person: carried before the eye (plan 2.6), and drawn there from where it lay.
    void pick_up_before_eye(const std::pair<V, Q> &lay, int ticks) {
        const Eye from = eye().value_or(Eye{});
        folder_from_ = {turned(back(from.turn), lay.first - from.at), back(from.turn) * lay.second};
        folder_to_ = {{-0.36, -0.36, -0.52}, about_y(25 * degrees) * about_x(35 * degrees)};
        folder_lies_ = false;
        move_folder_to(eye_id_, ticks);
    }
    // First person: laid down on something, for as long as the person sits or for good.
    void lay_folder(V where, const Q &turn, int ticks) {
        if (folder_lies_) return;
        const Eye from = eye().value_or(Eye{});
        const auto [p, q] = folder_now();
        folder_from_ = {from.at + turned(from.turn, p), from.turn * q};
        folder_to_ = {where, turn};
        folder_lies_ = true;
        move_folder_to(0, ticks);
    }
    void move_folder_to(EntityId parent, int ticks) {
        folder_way_.put(ticks > 0 ? 0 : 1);
        folder_way_.go(1, ticks);
        execute({commands::SetParent{folder_id_, parent}, commands::SetTransform{folder_id_, folder_transform()}});
        run_->draw_at_once(folder_id_);
    }
    // In its parent's space: the eye's, or the room's.
    std::pair<V, Q> folder_now() const { return {mix(folder_from_.first, folder_to_.first, folder_way_.now()), slerp(folder_from_.second, folder_to_.second, folder_way_.now())}; }
    Transform folder_transform() const {
        Transform t = run_->scene().local_transform(folder_id_).value_or(Transform{});
        const auto [p, q] = folder_now();
        t.position = {p.x, p.y, p.z};
        t.rotation = {q[0], q[1], q[2], q[3]};
        return t;
    }
    void put_folder() {
        folder_ = folder_lies_ = false;
        Transform t = run_->scene().local_transform(folder_id_).value_or(Transform{});
        t.position = {folder_at.x, folder_at.y, folder_at.z};
        t.rotation = {};
        std::vector<commands::Command> all{commands::SetParent{folder_id_, 0}, commands::SetTransform{folder_id_, t}};
        if (drawn_) all.push_back(commands::SetAttachToBone{folder_id_, std::nullopt});
        execute(all);
        run_->draw_at_once(folder_id_);
    }
    // Beside the seat, hanging; on a table flat under the hand, and over its edge on the way.
    // Through one's own eyes it lies on the table meanwhile: held before the eye it would be in the table's top.
    void hold_folder_seated(double blend) {
        if (!drawn_) {
            const int ticks = blend > 0 ? 40 : 0;
            if (posture_ == Posture::Table) {
                const ProofPlace on = on_edge(edge_, table_edge);
                lay_folder(at(on, {0.37, table_top + 0.011, -0.33}), about_y(on.facing + pi), ticks);
            } else lay_folder({-0.42, table_top + 0.011, -0.24}, about_y(-8 * degrees), ticks);
            return;
        }
        if (posture_ == Posture::Table) hold_folder(blend, {0.37, table_top + 0.011 - table_seat, -0.33}, about_y(pi), 0.2, 40);
        else hold_folder(blend, {0.36, 0.62, -0.10}, carried_turn, 0, 24);
    }
    // Standing and walking it stays beside the leg, flat to it: the clips swing and turn that hand, and the folder would go
    // through the thigh.
    void carry_beside(double blend) { hold_folder(blend, carried_at, carried_turn, hand_[0].on && hand_[0].to.z < -0.2 ? 0.2 : 0, 24); }
    // Over the table's edge while they turn round before it.
    void lift_folder_over() { hold_folder(0.2, {0.37, 1.07, 0.05}, carried_turn, 0, 20); }
    void hold_folder(double blend, V where, const Q &turn, double over, int ticks) {
        if (!drawn_) return;
        auto &h = hand_[0];
        const bool again = h.on && h.asked;
        const auto now = again ? target_of(h) : animation::HandTarget{};
        h = {};
        h.on = true;
        h.from = h.by = h.to = where;
        h.from_turn = h.to_turn = turn;
        if (!again) {
            h.blend = blend;
            return;
        }
        // From where it is held now.
        h.asked = true;
        h.from = own_of(drawn_body(), {now.point[0], now.point[1], now.point[2]});
        h.by = mix(h.from, h.to, 0.5);
        if (over > 0) h.by = {h.by.x + 0.03, std::max(h.from.y, h.to.y) + over, std::max(h.from.z, h.to.z) + 0.05};
        h.from_turn = about_y(-body_.facing) * now.rotation.value_or(turn);
        h.way.put(0);
        h.way.go(1, ticks);
    }

    // ---- The hands: pictures ----
    enum class Frame { Body, World, Chair, Drawer };
    struct HandGoal {
        bool on = false, asked = false, contact = false;
        Frame frame = Frame::Body;
        double blend = reach_seconds;
        int since = 0;
        // Its way in the frame, over a point in between.
        V from, by, to;
        Q from_turn{0, 0, 0, 1}, to_turn{0, 0, 0, 1};
        Way way{1, 1, 0, 0};
        double turn_from = 0, turn_to = 1; // Between which shares of the way it turns.
    };
    animation::HandTarget target_of(const HandGoal &h) const {
        const double t = h.way.now();
        V p = mix(mix(h.from, h.by, t), mix(h.by, h.to, t), t);
        Q q = slerp(h.from_turn, h.to_turn, std::clamp((t - h.turn_from) / (h.turn_to - h.turn_from), 0.0, 1.0));
        if (h.frame == Frame::Body) {
            p = at(drawn_body(), p);
            q = about_y(body_.facing) * q;
        } else if (h.frame == Frame::Chair) p = p + V{0, 0, chair_.now()};
        else if (h.frame == Frame::Drawer) p = p + drawer_at + V{drawer_.now(), 0, 0};
        return {{p.x, p.y, p.z}, q};
    }
    Hand free_hand() const { return folder_ ? Hand::Right : Hand::Left; }
    // The reaching clip with its hand on a grip: done when the palm is there. The clip waits after `stop_at` ticks.
    void grab(std::string name, Frame frame, V local, Q turn, int stop_at) {
        step(
            std::move(name),
            [this, frame, local, turn] {
                if (!drawn_) return;
                const auto hand = free_hand();
                play(reach_clip, 0.2, false, hand == Hand::Right);
                auto &h = hand_[std::size_t(hand)];
                h = {};
                h.on = h.contact = true;
                h.frame = frame;
                h.from = h.by = h.to = local;
                h.from_turn = h.to_turn = turn;
                // The other hand stays at the person's side. The clip swings it behind the back, a folder and all.
                auto &other = hand_[1 - std::size_t(hand)];
                const auto &rest = rest_[1 - std::size_t(hand)];
                other = {};
                other.on = true;
                other.from = other.by = other.to = rest.at;
                other.from_turn = other.to_turn = rest.turn;
                if (folder_) carry_beside(0);
            },
            [this, stop_at](int n) {
                if (n == stop_at) stop_clip(true);
                return n >= touch_ticks;
            },
            true);
    }
    // From where it is to a place on the body, out to the side on the way.
    void swing(HandGoal &h, V to, Q to_turn, int ticks) {
        if (!drawn_) return;
        const auto now = target_of(h);
        h.from = own_of(drawn_body(), {now.point[0], now.point[1], now.point[2]});
        h.from_turn = about_y(-body_.facing) * now.rotation.value_or(Q{0, 0, 0, 1});
        h.frame = Frame::Body;
        h.contact = false;
        h.to = to;
        h.to_turn = to_turn;
        const bool lifting = h.from.z > to.z;
        const V far_one = lifting ? h.from : to;
        // Flat while it is over the top: it hangs only once it is off it, and lies flat before it gets there.
        h.turn_from = lifting ? 0.35 : 0;
        h.turn_to = lifting ? 1 : 0.65;
        // Off the top and back over the edge before it hangs, and the same way round when it is put down.
        h.by = {std::max(h.from.x, to.x) + 0.10, far_one.y + 0.24, far_one.z * 0.55};
        h.way.put(0);
        h.way.go(1, ticks);
    }
    void rest() {
        if (!drawn_) return;
        play(idle_clip, 0.3, true);
        let_hands_go(0.25);
    }
    void let_hands_go(double seconds = back_seconds) {
        if (!drawn_) return;
        for (std::size_t i = 0; i < 2; ++i) {
            if (i == 0 && folder_) {
                carry_beside(seconds);
                continue;
            }
            if (hand_[i].on && hand_[i].asked) said(animation().release_hand(player_, Hand(i), seconds));
            hand_[i] = {};
        }
    }
    void move_hands() {
        // Walking about, the body is where this tick's walk has put it.
        const auto status = game_->character_status(player_);
        if (!status || status->control != CharacterControl::Held) body_ = standing();
        for (std::size_t i = 0; i < 2; ++i) {
            auto &h = hand_[i];
            if (!h.on) continue;
            h.way.tick();
            const auto target = target_of(h);
            said(h.asked ? animation().move_grip(player_, Hand(i), target) : animation().reach(player_, Hand(i), target, h.blend));
            h.asked = true;
            ++h.since;
        }
    }

    // ---- The feet: pictures. While the person is held each stands on its place, or is on a step to the next ----
    struct Foot {
        V at;
        Q turn{0, 0, 0, 1};
        V from{}, to{};
        Q from_turn{0, 0, 0, 1}, to_turn{0, 0, 0, 1};
        double lift = 0;
        int ticks = 0, n = 0; // 0 ticks: it stands.
    };
    static constexpr int step_ticks = 13;
    Q foot_turn(std::size_t i, double facing) const { return about_y(facing) * stance_[i].turn; }
    ProofPlace body_in(int ticks) const {
        if (glide_.ticks == 0) return body_;
        const double s = ease(double(glide_.n + ticks) / glide_.ticks);
        ProofPlace p = glide_.to;
        p.x = glide_.from.x + (glide_.to.x - glide_.from.x) * s;
        p.y = glide_.from.y + (glide_.to.y - glide_.from.y) * s;
        p.z = glide_.from.z + (glide_.to.z - glide_.from.z) * s;
        p.facing = glide_.from.facing + shorter(glide_.to.facing - glide_.from.facing) * s;
        return p;
    }
    bool settled() const {
        if (!drawn_) return true;
        return settled_ticks_ >= 2;
    }
    void move_feet() {
        if (legs_ <= 0) return;
        if (legs_going_) {
            legs_ = std::max(legs_ - 1.0 / 9, 0.0);
            if (legs_ <= 0) {
                said(animation().set_ik(player_, {}));
                legs_going_ = hanging_ = false;
                return;
            }
        }
        if (hanging_) {
            const double share = posture_ == Posture::Table || body_.y > 0 ? body_.y / table_seat : 0;
            for (std::size_t i = 0; i < 2; ++i) {
                foot_[i].at = at(body_, carried_[i]);
                if (!legs_going_) foot_[i].turn = about_y(body_.facing) * about_x(28 * degrees * share) * stance_[i].turn;
                foot_[i].ticks = 0;
            }
            settled_ticks_ = 0;
        } else {
            bool stepping = false, free = true; // Free: the foot on its step is nearly down, so the other may go.
            for (auto &f : foot_) {
                if (!f.ticks) continue;
                const double s = double(++f.n) / f.ticks;
                f.at = mix(f.from, f.to, ease(s));
                f.at.y += f.lift * std::sin(pi * s) * std::sin(pi * s);
                f.turn = slerp(f.from_turn, f.to_turn, ease(s));
                if (f.n == f.ticks) f.ticks = 0;
                else {
                    stepping = true;
                    free = free && f.n >= f.ticks * 2 / 3;
                }
            }
            // How far behind a foot will be in a moment: from about 0.4 m the leg does not reach the floor any more.
            const ProofPlace soon = body_in(6);
            const auto behind = [&](std::size_t i) { return std::max(flat(foot_[i].at - V{soon.x, 0, soon.z}) - 0.28, 0.0); };
            const std::size_t other = foot_[0].ticks ? 1 : 0;
            if (!stepping || (free && !foot_[other].ticks && behind(other) > 0)) {
                // The next step goes to where the body will be half way through the one after it.
                const ProofPlace there = feet_to_.value_or(body_in(step_ticks + step_ticks / 2));
                const V moving = V{there.x - body_.x, 0, there.z - body_.z};
                std::size_t worst = 0;
                double most = 0;
                for (std::size_t i = 0; i < 2; ++i) {
                    if (foot_[i].ticks) continue;
                    const V to = at(there, stance_[i].at);
                    const Q turn = foot_turn(i, there.facing);
                    const double off = flat(to - foot_[i].at) + std::abs(foot_[i].at.y - to.y);
                    double cos = 0;
                    for (std::size_t k = 0; k < 4; ++k) cos += turn[k] * foot_[i].turn[k];
                    const double angle = 2 * std::acos(std::min(std::abs(cos), 1.0));
                    if (off < 0.006 && angle < 0.5 * degrees) continue;
                    // One that the walk left in the air first, then one left behind; else the one on the side they go to, so that the legs do not cross.
                    const V side = at(there, {i == 0 ? 1.0 : -1.0, 0, 0}) - V{there.x, there.y, there.z};
                    const double score = off + 0.3 * angle + 0.12 * (moving.x * side.x + moving.z * side.z) +
                                         10 * std::max(foot_[i].at.y - to.y - 0.01, 0.0) + 4 * behind(i);
                    if (most == 0 || score > most) {
                        most = std::max(score, 1e-6);
                        worst = i;
                    }
                }
                if (most > 0) {
                    auto &f = foot_[worst];
                    const V to = at(there, stance_[worst].at);
                    f = {f.at, f.turn, f.at, {to.x, stance_[worst].at.y, to.z}, f.turn, foot_turn(worst, there.facing), 0, step_ticks, 0};
                    f.ticks = std::max(step_ticks, int(std::ceil(1.5 * flat(f.to - f.from) / 0.055))); // A long one takes longer: no foot goes faster than a walking one.
                    f.lift = std::min(0.02 + 0.2 * flat(f.to - f.from), 0.07) * (posture_ == Posture::Chair ? 0.5 : 1);
                    stepping = true;
                }
            }
            settled_ticks_ = stepping ? 0 : settled_ticks_ + 1;
        }
        const auto pose = animation().pose(player_); // Of the last tick: near enough for how far away a hip is.
        std::vector<animation::TwoBoneIK> chains;
        const V pole = ahead(body_.facing);
        for (std::size_t i = 0; i < 2; ++i) {
            animation::TwoBoneIK chain;
            chain.start = thighs[i];
            chain.middle = shins[i];
            chain.end = feet[i];
            // Too far behind for the leg, the heel comes up and the foot rolls over its ball, which stays where it is.
            V ankle = foot_[i].at;
            Q turn = foot_[i].turn;
            if (pose && !hanging_) {
                const V hip = at(drawn_body(), place_of((*pose)[hip_joints_[i]]));
                const V ball = ankle + turned(turn, balls_[i]);
                V heading = ball - ankle;
                heading = V{heading.x, 0, heading.z} * (1 / std::max(flat(heading), 1e-6));
                for (double roll = 1; roll <= 45; ++roll) {
                    const V d = ankle - hip;
                    if (std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z) <= legs_long_[i] * 0.99) break;
                    const double half = roll * degrees / 2;
                    const Q rolled{heading.z * std::sin(half), 0, -heading.x * std::sin(half), std::cos(half)};
                    ankle = ball + turned(rolled, foot_[i].at - ball);
                    turn = rolled * foot_[i].turn;
                }
            }
            chain.target = {ankle.x, ankle.y, ankle.z};
            chain.pole = {pole.x, pole.y, pole.z};
            chain.bend_axis = {-1, 0, 0};
            chain.weight = legs_;
            chain.end_rotation = turn;
            chains.push_back(chain);
        }
        said(animation().set_ik(player_, std::move(chains)));
    }

    // ---- What moves in a tick ----
    struct Glide {
        ProofPlace from, to;
        int ticks = 0, n = 0;
        bool done() const { return n >= ticks; }
    };
    // On the way the knees give a little, so that legs on their steps are not at full stretch.
    ProofPlace drawn_body() const {
        ProofPlace p = body_;
        p.y -= dip_;
        return p;
    }
    void send_body(const ProofPlace &p) {
        const double at_once = std::numeric_limits<double>::infinity();
        said(game_->step_character(player_, character_place(p), at_once, at_once));
    }
    void move_things() {
        const auto status = game_->character_status(player_);
        if (status && status->control == CharacterControl::Held) {
            if (!glide_.done()) {
                ++glide_.n;
                body_ = body_in(0);
            }
            const double wanted = drawn_ && posture_ == Posture::Standing && glide_.ticks - glide_.n > 10 ? 0.02 : 0;
            dip_ += std::clamp(wanted - dip_, -0.0025, 0.0025);
            if (!drawn_) dip_ = 0;
            send_body(drawn_body());
            if (seated_view_ && first_person_) look_seated();
            tip_view();
        } else dip_ = 0;
        std::vector<commands::Command> all;
        if (!chair_.done()) {
            chair_.tick();
            auto t = run_->scene().local_transform(chair_id_).value_or(Transform{});
            t.position.z = chair_.now();
            all.push_back(commands::SetTransform{chair_id_, t});
        }
        if (!drawer_.done()) {
            drawer_.tick();
            auto t = run_->scene().local_transform(drawer_id_).value_or(Transform{});
            t.position.x = drawer_shut + drawer_.now();
            all.push_back(commands::SetTransform{drawer_id_, t});
        }
        if (folder_ && !drawn_ && !folder_way_.done()) {
            folder_way_.tick();
            all.push_back(commands::SetTransform{folder_id_, folder_transform()});
        }
        if (!all.empty()) execute(all);
    }
    void execute(const std::vector<commands::Command> &all) {
        auto &bus = run_->bus();
        if (const auto done = bus.execute(proof_context, bus.revision(), all); !done) run_->report_issue("Interaction proof: " + done.error().message);
    }

    // The same room through the other camera.
    void other_view() {
        Carried c;
        c.chair_out = chair_out_;
        c.drawer_open = drawer_open_;
        c.folder = folder_;
        c.posture = posture_;
        c.edge = edge_;
        c.from_left = from_left_;
        c.body = body_;
        // It goes on looking the way it looked; seated, the way the person faces.
        const auto from = eye();
        c.view_yaw = from && posture_ == Posture::Standing ? from->yaw : gameplay::view_of_facing(body_.facing);
        c.view_pitch = first_person_ ? -0.24 : -0.2;
        if (posture_ == Posture::Standing && !first_person_) c.body.facing = gameplay::facing_of_view(c.view_yaw);
        *carry_ = c;
        said(run_->load_scene(first_person_ ? "Scenes/third_person.scene" : "Scenes/first_person.scene"));
    }

    animation::AnimationSystem &animation() const { return run_->animation(); }
    std::string character_joint(Hand hand) const { return character_->rig()->joint_name(character_->arm(hand).hand); }
    void play(const char *clip, double blend, bool loop, bool mirrored = false) {
        if (!drawn_) return;
        animation::ActionClip a;
        a.clip = clip;
        a.blend = blend;
        a.loop = loop;
        a.hold = !loop;
        a.mirrored = mirrored;
        said(animation().play_action(player_, ActionSlot::Body, a));
    }
    void stop_clip(bool stopped) {
        if (drawn_) said(animation().stop_action(player_, ActionSlot::Body, stopped));
    }
    // The mannequin's own measures: where its feet and hands are in its idle and seated clips.
    void learn_body() {
        const auto clips = run_->view().clip_set(player_);
        const auto idle = clips ? clips->find(idle_clip) : std::nullopt, seated = clips ? clips->find(seated_clip) : std::nullopt;
        if (!idle || !seated || !clips->find(reach_clip) || !clips->find(sit_clip) || !clips->find(rise_clip)) {
            run_->report_issue("Interaction proof: the mannequin or one of its clips is missing, so its person is not animated");
            return;
        }
        auto built = animation::CharacterRig::build(clips->rig(), person());
        if (!built) {
            run_->report_issue("Interaction proof: " + built.error().message);
            return;
        }
        character_ = built.value();
        said(animation().set_character(player_, character_));
        const auto standing_pose = animation::clip_pose(*clips, *idle, 0), seated_pose = animation::clip_pose(*clips, *seated, 0);
        for (std::size_t i = 0; i < 2; ++i) {
            const auto foot = clips->rig()->find_joint(feet[i]);
            if (!foot) return;
            foot_joints_[i] = *foot;
            const auto thigh = clips->rig()->find_joint(thighs[i]), shin = clips->rig()->find_joint(shins[i]), toe = clips->rig()->find_joint(toes[i]);
            if (!thigh || !shin || !toe) return;
            hip_joints_[i] = *thigh;
            const auto length = [](V v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); };
            const V hip = place_of((*standing_pose)[*thigh]), knee = place_of((*standing_pose)[*shin]), ankle = place_of((*standing_pose)[*foot]);
            legs_long_[i] = length(knee - hip) + length(ankle - knee);
            balls_[i] = turned(back(turn_of((*standing_pose)[*foot])), place_of((*standing_pose)[*toe]) - ankle);
            idle_stance_[i] = {place_of((*standing_pose)[*foot]), turn_of((*standing_pose)[*foot])};
            seated_stance_[i] = {place_of((*seated_pose)[*foot]), turn_of((*seated_pose)[*foot])};
            const auto &arm = character_->arm(Hand(i));
            const auto &m = (*standing_pose)[arm.hand];
            const Q q = turn_of(m);
            rest_[i] = {place_of(m) + turned(q, {arm.palm[0], arm.palm[1], arm.palm[2]}), q * arm.grip};
        }
        stance_ = idle_stance_;
        drawn_ = true;
    }

    Carry carry_;
    std::optional<Carried> start_;
    runtime::PlaySession *run_ = nullptr;
    gameplay::Game *game_ = nullptr;
    EntityId player_ = 0, chair_id_ = 0, drawer_id_ = 0, folder_id_ = 0, eye_id_ = 0;
    bool first_person_ = false, drawn_ = false; // Drawn: a body with clips, hands and feet.
    std::shared_ptr<const animation::CharacterRig> character_;
    std::array<Stance, 2> idle_stance_{}, seated_stance_{}, stance_{}, rest_{};

    // The game's side.
    std::uint64_t ticks_ = 0, began_ = 0;
    std::deque<Step> steps_;
    std::string action_, doing_, note_; // Doing: the action as the hints say it.
    int note_ticks_ = 0;
    Offer offer_;
    Posture posture_ = Posture::Standing;
    int edge_ = 0;
    bool from_left_ = false, chair_out_ = false, drawer_open_ = false, folder_ = false;
    V looks_at_;
    int look_ticks_ = 0;
    bool seated_view_ = false;
    bool stopping_ = false;
    bool let_go_since_ = false, pushing_ = false, leave_asked_ = false, held_now_ = false;
    std::optional<V> walking_to_;
    ProofPlace body_;
    std::optional<ProofPlace> hold_;
    Glide glide_;
    std::optional<ProofPlace> feet_to_; // Where the feet go in place of where the glide takes them.
    Way chair_, drawer_, folder_way_{1, 1, 0, 0};
    std::pair<V, Q> folder_from_{{}, {0, 0, 0, 1}}, folder_to_{{}, {0, 0, 0, 1}}; // First person: its way before the eye, or to where it lies.
    bool folder_lies_ = false;

    // The pictures' side.
    double dip_ = 0, legs_ = 0;
    bool legs_going_ = false, hanging_ = false;
    int settled_ticks_ = 0;
    std::array<Foot, 2> foot_{};
    std::array<std::size_t, 2> foot_joints_{}, hip_joints_{};
    std::array<double, 2> legs_long_{};
    std::array<V, 2> balls_{}; // Where a foot rolls, from its ankle in its own frame.
    std::array<V, 2> carried_{};
    std::array<HandGoal, 2> hand_{};
};

} // namespace

PlayerGame::DriverMaker interaction_proof() {
    return [carry = std::make_shared<std::optional<Carried>>()](SceneSnapshot &scene) -> std::unique_ptr<runtime::RunDriver> {
        const auto start = std::exchange(*carry, std::nullopt); // Restart, which nobody left anything for, begins afresh.
        if (start) InteractionProof::prepare(scene, *start);
        return std::make_unique<InteractionProof>(carry, start);
    };
}

std::optional<ProofReport> proof_report(const runtime::PlaySession &run) {
    const auto *proof = dynamic_cast<const InteractionProof *>(run.driver());
    return proof ? std::optional(proof->report()) : std::nullopt;
}

} // namespace engine::player
