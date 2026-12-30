#include <engine/editor/InteractionView.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>

namespace engine::editor {
namespace {
using assets::ObjectAction;
using assets::ObjectCondition;
using assets::ObjectData;
using Step = gameplay::InteractionStep;
glm::dmat4 matrix(const WorldTransform &w) { return glm::make_mat4(w.matrix.data()); }
glm::dmat4 unscaled(glm::dmat4 m) {
    for (int axis = 0; axis < 3; ++axis)
        if (const double length = glm::length(glm::dvec3(m[axis])); length > 1e-12) m[axis] /= length;
    return m;
}
Vec3 vec(const glm::dvec3 &p) { return {p.x, p.y, p.z}; }
bool has(const std::vector<std::string> &list, const std::string &name) { return std::ranges::find(list, name) != list.end(); }
std::string list_of(const std::vector<std::string> &words, const char *last) {
    std::string out;
    for (std::size_t i = 0; i < words.size(); ++i) out += (i == 0 ? "" : i + 1 == words.size() ? last : ", ") + words[i];
    return out;
}
const std::string &title(const ObjectAction &a) { return a.text.empty() ? a.id : a.text; }
std::string quoted(const std::string &text) { return "'" + text + "'"; } // ImGui breaks a line behind a " that opens.
void add_words(std::vector<std::string> &to, const std::string &words) {
    if (!has(to, words)) to.push_back(words);
}
std::vector<EntityId> family(const Scene &scene, EntityId id) {
    std::vector<EntityId> all{id};
    for (std::size_t i = 0; i < all.size(); ++i)
        if (const auto *children = scene.children_of(all[i])) all.insert(all.end(), children->begin(), children->end());
    return all;
}
EntityId animated(const Scene &scene, EntityId character) {
    for (const auto id : family(scene, character))
        if (const auto view = scene.view(id); view && view->get<AnimatorComponent>()) return id;
    return 0;
}

// What a point is for, from every action that names it.
struct Use {
    std::vector<std::string> stand, exit, hold, hand;
    const ObjectAction *kept = nullptr; // The first that holds a body there.
};
Use use_of(const ObjectData &data, const std::string &point) {
    Use use;
    for (const auto &a : data.actions) {
        if (has(a.stand, point)) add_words(use.stand, quoted(title(a)));
        if (has(a.exit, point)) add_words(use.exit, quoted(title(a)));
        if (a.hold == point) {
            add_words(use.hold, quoted(title(a)));
            if (!use.kept) use.kept = &a;
        }
        for (const auto &h : a.hands)
            if (has(h.points, point) || has(h.other, point)) add_words(use.hand, quoted(title(a)));
    }
    return use;
}
std::string posture_word(const ObjectAction &a) { return a.posture == "sitting" ? "sits here" : a.posture == "lying" ? "lies here" : a.posture == "standing" || a.posture.empty() ? "is kept here" : a.posture + " here"; }

using Lines = std::vector<std::pair<Vec3, Vec3>>;
void arrow(Lines &lines, const glm::dmat4 &world, double length, double from) {
    const auto at = [&](double x, double z) { return vec(world * glm::dvec4(x, 0.01, z, 1)); };
    lines.emplace_back(at(0, from), at(0, length));
    lines.emplace_back(at(0, length), at(-0.07, length - 0.1));
    lines.emplace_back(at(0, length), at(0.07, length - 0.1));
}
void feet(Lines &lines, const glm::dmat4 &world) {
    constexpr int sides = 24;
    const auto at = [&](int i) {
        const double a = 2 * std::numbers::pi * i / sides;
        return vec(world * glm::dvec4(0.2 * std::sin(a), 0.01, 0.2 * std::cos(a), 1));
    };
    for (int i = 0; i < sides; ++i) lines.emplace_back(at(i), at(i + 1));
    arrow(lines, world, 0.42, 0);
}
void box(Lines &lines, const glm::dmat4 &world, const assets::ObjectVector &size) {
    const auto at = [&](int c) { return vec(world * glm::dvec4((c & 1 ? 0.5 : -0.5) * size[0], c & 2 ? size[1] : 0.0, (c & 4 ? 0.5 : -0.5) * size[2], 1)); };
    for (int c = 0; c < 8; ++c)
        for (const int axis : {1, 2, 4})
            if (!(c & axis)) lines.emplace_back(at(c), at(c | axis));
}
void dot(Lines &lines, const glm::dmat4 &world, bool directed) {
    const auto at = [&](double x, double y, double z) { return vec(world * glm::dvec4(x, y, z, 1)); };
    if (!directed) return;
    lines.emplace_back(at(0, 0, 0), at(0, 0, -0.10)); // The fingers.
    lines.emplace_back(at(0, 0, 0), at(0, 0.05, 0));  // The back of the hand.
}
// Somebody without a skeleton: a drawing of one in that posture, from the feet.
void figure(Lines &lines, const glm::dmat4 &world, const std::string &posture) {
    const auto at = [&](double x, double y, double z) { return vec(world * glm::dvec4(x, y, z, 1)); };
    const auto line = [&](Vec3 a, Vec3 b) { lines.emplace_back(a, b); };
    if (posture == "lying") {
        line(at(0, 0.1, 0), at(0, 0.1, 0.55));
        for (const double s : {-1.0, 1.0}) {
            line(at(0.1 * s, 0.1, 0.55), at(0.12 * s, 0.1, 1.4));
            line(at(0.18 * s, 0.1, 0.1), at(0.28 * s, 0.1, 0.65));
        }
        line(at(-0.18, 0.1, 0.1), at(0.18, 0.1, 0.1));
        line(at(0, 0.1, 0), at(0, 0.12, -0.2));
        return;
    }
    const bool sits = posture == "sitting";
    const double hips = sits ? 0.47 : 0.92, back = sits ? -0.3 : 0.0, shoulders = hips + 0.5;
    for (const double s : {-1.0, 1.0}) {
        line(at(0.1 * s, 0, 0), at(0.1 * s, 0.46, sits ? 0.08 : 0.02));
        line(at(0.1 * s, 0.46, sits ? 0.08 : 0.02), at(0.1 * s, hips, back));
        line(at(0.18 * s, shoulders, back), at(0.22 * s, shoulders - 0.28, back - 0.02));
        line(at(0.22 * s, shoulders - 0.28, back - 0.02), at(0.18 * s, shoulders - 0.45, back + 0.2));
    }
    line(at(-0.1, hips, back), at(0.1, hips, back));
    line(at(0, hips, back), at(0, shoulders + 0.08, back));
    line(at(-0.18, shoulders, back), at(0.18, shoulders, back));
    line(at(0, shoulders + 0.08, back), at(0, shoulders + 0.3, back + 0.02));
}
// The scene's character, as its skeleton has it in a clip.
struct Skeleton {
    EntityId model = 0;
    glm::dmat4 in_character{1};
    std::shared_ptr<const animation::ClipSet> clips;
    std::vector<int> parents;
};
std::optional<Skeleton> skeleton_of_character(const EditorSession &s) {
    const auto &scene = s.scene();
    for (const auto id : scene.with<InteractComponent>()) {
        const auto data = s.object_data(id);
        const EntityId model = data && data->character ? animated(scene, id) : 0;
        const auto *mesh = model ? scene.view(model)->get<MeshComponent>() : nullptr;
        const auto clips = mesh ? s.clip_set(model) : nullptr;
        const auto shape = mesh ? s.model(mesh->mesh_asset) : nullptr;
        const auto own = scene.world_transform(id), of_model = scene.world_transform(model);
        if (!clips || !shape || !own || !of_model) continue;
        Skeleton out{model, glm::inverse(unscaled(matrix(*own))) * matrix(*of_model), clips, {}};
        for (const auto &joint : shape->skin.joints) out.parents.push_back(joint.parent);
        return out;
    }
    return std::nullopt;
}
bool body_in_clip(Lines &lines, const glm::dmat4 &world, const std::optional<Skeleton> &skeleton, const ObjectAction &a) {
    const auto &name = !a.loop.empty() ? a.loop : a.enter;
    const auto clip = skeleton && !name.empty() ? skeleton->clips->find(name) : std::nullopt;
    if (!clip) return false;
    const auto pose = animation::clip_pose(*skeleton->clips, *clip, a.loop.empty() ? std::numeric_limits<double>::max() : 0);
    if (!pose || pose->size() != skeleton->parents.size()) return false;
    const auto m = world * skeleton->in_character;
    const auto at = [&](std::size_t j) { return vec(m * glm::dvec4((*pose)[j][12], (*pose)[j][13], (*pose)[j][14], 1)); };
    for (std::size_t j = 0; j < pose->size(); ++j)
        if (const int parent = skeleton->parents[j]; parent >= 0) lines.emplace_back(at(std::size_t(parent)), at(j));
    return true;
}
} // namespace

const char *to_string(SpotMarker::Kind kind) noexcept {
    switch (kind) {
    case SpotMarker::Kind::Stand: return "feet";
    case SpotMarker::Kind::Body: return "body";
    case SpotMarker::Kind::Hand: return "hand";
    case SpotMarker::Kind::Look: return "eyes";
    case SpotMarker::Kind::Place: return "place";
    default: return "unused";
    }
}

std::vector<SpotMarker> spot_markers(const EditorSession &s, EntityId object) {
    std::vector<SpotMarker> out;
    const auto data = s.object_data(object);
    if (!data || data->character) return out;
    std::optional<std::optional<Skeleton>> skeleton; // Looked for once, if at all.
    for (const auto &point : data->points) {
        SpotMarker m;
        m.spot = {object, point.name, false};
        const auto world = s.spot_world(m.spot);
        if (!world) continue; // Its part is not in the scene: the findings say so.
        m.world = *world;
        const auto w = matrix(*world);
        const auto use = use_of(*data, point.name);
        std::vector<std::string> sentences;
        if (!use.hold.empty()) sentences.push_back("The body is kept here, feet at the point, during " + list_of(use.hold, " and "));
        if (!use.stand.empty()) sentences.push_back("One stands here to begin " + list_of(use.stand, " or "));
        if (!use.exit.empty()) sentences.push_back("One stands here again after " + list_of(use.exit, " or "));
        if (!use.hand.empty()) sentences.push_back("The hand goes here during " + list_of(use.hand, " and "));
        if (!use.hold.empty()) {
            m.kind = SpotMarker::Kind::Body;
            m.label = posture_word(*use.kept);
            if (!skeleton) skeleton = skeleton_of_character(s);
            if (!body_in_clip(m.lines, w, *skeleton, *use.kept)) figure(m.lines, w, use.kept->posture);
            arrow(m.lines, w, 0.42, 0);
        } else if (!use.stand.empty() || !use.exit.empty()) {
            m.kind = SpotMarker::Kind::Stand;
            m.label = use.stand.empty() ? "stands here after" : "stands here";
            feet(m.lines, w);
        } else if (!use.hand.empty()) {
            m.kind = SpotMarker::Kind::Hand;
            m.label = "hand";
            dot(m.lines, w, point.rotation.has_value());
        } else if (point.name == "eye" || point.name == "focus") {
            m.kind = SpotMarker::Kind::Look;
            m.label = point.name == "eye" ? "eyes, in first person" : "looked at";
        } else {
            m.label = point.name;
            sentences.push_back("No action names it");
        }
        if (point.name == "eye") sentences.push_back("The eyes of a first person are here while the body is kept");
        if (point.name == "focus") sentences.push_back("What one looks at to choose this object; the list of its actions appears here");
        m.text = list_of(sentences, ". ") + '.';
        out.push_back(std::move(m));
    }
    for (const auto &place : data->places) {
        SpotMarker m;
        m.spot = {object, place.name, true};
        const auto world = s.spot_world(m.spot);
        if (!world) continue;
        m.world = *world;
        m.kind = SpotMarker::Kind::Place;
        m.label = "things go here";
        m.text = "Things are put down in this box";
        for (const auto &c : place.when) m.text += (&c == &place.when.front() ? ", only while " : " and ") + c.when.state + " is " + c.when.value;
        m.text += '.';
        box(m.lines, matrix(*world), place.size);
        out.push_back(std::move(m));
    }
    return out;
}

std::string action_sentence(const ObjectData &data, const ObjectAction &a) {
    std::vector<std::string> needs, does;
    for (const auto &c : a.when) switch (c.kind) {
        case ObjectCondition::Kind::State: needs.push_back(c.when.state + " is " + c.when.value); break;
        case ObjectCondition::Kind::SelfFree: needs.push_back("nobody holds it"); break;
        case ObjectCondition::Kind::SelfHeld: needs.push_back("one holds it"); break;
        case ObjectCondition::Kind::Holding: needs.push_back("one holds a thing tagged " + c.tag + (c.when.state.empty() ? "" : " whose " + c.when.state + " is " + c.when.value)); break;
        case ObjectCondition::Kind::Actor: needs.push_back("the character's " + c.when.state + " is " + c.when.value); break;
        case ObjectCondition::Kind::Clear: needs.push_back("nothing stands in its way"); break;
    }
    if (a.from != std::vector<std::string>{"standing"}) needs.push_back("one is " + list_of(a.from, " or "));
    if (const auto *first = a.first.empty() ? nullptr : data.action(a.first)) does.push_back("first does " + quoted(title(*first)) + " if that can be done");
    if (!a.stand.empty()) does.push_back("walks to " + list_of(a.stand, " or "));
    else if (a.hands_only) does.push_back("uses the hands only, from where one is");
    if (!a.hold.empty()) does.push_back("moves to " + a.hold);
    if (!a.enter.empty()) does.push_back("plays " + quoted(a.enter));
    std::vector<std::string> hands;
    for (const auto &h : a.hands)
        for (const auto &p : h.points) add_words(hands, p);
    if (!hands.empty()) does.push_back((a.enter_reach ? "reaches with the hand to " : "puts the hand on ") + list_of(hands, " or "));
    else if (a.enter_reach) does.push_back("reaches with the hand");
    if (a.take) does.push_back("takes it into the hand");
    if (a.put) does.push_back("puts it on a free place near by, or the floor");
    for (const auto &set : a.sets)
        does.push_back(std::string(set.of == assets::ObjectSet::Of::Self ? "" : set.of == assets::ObjectSet::Of::Held ? "the held thing's " : "the character's ") + set.to.state + " becomes " + set.to.value);
    if (a.read) does.push_back("reads it");
    if (a.kind == ObjectAction::Kind::Stay) does.push_back("stays until one moves away" + (a.exit.empty() ? std::string() : ", then stands at " + list_of(a.exit, " or ")));
    for (const auto &after : a.after) does.push_back("then " + after.state + " is " + after.value);
    if (!a.say.empty()) does.push_back("says " + quoted(a.say));
    std::string out = does.empty() ? "Does nothing yet" : list_of(does, ", ");
    out.front() = char(std::toupper(static_cast<unsigned char>(out.front())));
    if (!needs.empty()) out += ". Only while " + list_of(needs, " and ");
    return out + '.';
}

// ---- A run of it ----
namespace {
SceneSnapshot people_and_things(const EditorSession &session) {
    auto scene = session.scene().snapshot();
    for (auto &e : scene.entities) {
        e.components.script.reset();
        std::erase_if(e.components.behaviors, [](const BehaviorComponent &b) { return b.type != "character_mover" && b.type != "player" && b.type != "third_person_camera"; });
    }
    return scene;
}

class Rehearsal {
    EditorSession &session_;
    InteractionPreview out_;
    std::unique_ptr<runtime::PlaySession> run_;
    gameplay::Game *game_ = nullptr;
    gameplay::Interactions *things_ = nullptr;
    EntityId who_ = 0;
    std::set<EntityId> watched_;
    std::vector<EntityId> animators_;
    bool measure_ = false;
    std::array<std::uint64_t, 2> serial_{};
    std::array<int, 2> on_for_{};

    const Scene &scene() const { return run_->scene(); }
    void note(const std::string &text) { out_.note += (out_.note.empty() ? "" : " ") + text; }
    void watch(EntityId id) {
        for (const auto each : family(scene(), id))
            if (watched_.insert(each).second && scene().view(each)->get<AnimatorComponent>()) animators_.push_back(each);
    }
    void pose_animators() {
        std::vector<EntityRecord> records;
        for (const auto id : animators_)
            if (auto record = scene().inspect(id)) records.push_back(std::move(*record));
        run_->animation().set_animators(run_->view().animator_inputs(records, [](const EntityRecord &) { return true; }, [](const std::string &) {}));
    }
    bool step() {
        pose_animators();
        return bool(run_->step());
    }
    void record() {
        StandIns now;
        const auto drawn = run_->frame_view();
        for (const auto id : watched_)
            if (const auto world = drawn.drawn_world(id)) now[id] = {run_->shown(id), *world, drawn.shown_pose(id)};
        out_.frames.push_back(std::move(now));
        if (measure_) out_.measures.push_back(measure());
    }
    InteractionPreview::Measure measure() {
        InteractionPreview::Measure out;
        out.fit = run_->body_fit(who_);
        const auto picture = things_->picture(who_);
        const auto status = game_->character_status(who_);
        if (!status) return out;
        glm::dvec3 middle(status->place.feet.x, status->place.feet.y + (picture.seat_clip.empty() ? 1.0 : 0.75), status->place.feet.z);
        const glm::dvec3 ahead(std::sin(status->place.facing), 0, std::cos(status->place.facing));
        middle += 0.25 * ahead;
        for (std::size_t i = 0; i < 2; ++i) {
            const auto &hand = picture.hands[i];
            const bool on = hand.on && hand.contact;
            // The arm is there a quarter of a second after it has set out; one that puts something down, at the touch.
            on_for_[i] = !on ? 0 : hand.serial == serial_[i] ? on_for_[i] + 1 : 1;
            serial_[i] = hand.serial;
            if (!on || on_for_[i] < 16 || hand.arrives > 0) continue;
            out.grips[i] = "the grip";
            const auto at = doing_now();
            const auto data = things_->data(at.object);
            for (const auto &point : data ? data->points : std::vector<assets::ObjectPoint>{})
                if (const auto p = things_->point(at.object, point.name); p && p->at.x == hand.point.x && p->at.y == hand.point.y && p->at.z == hand.point.z) {
                    out.grips[i] = point.name;
                    break;
                }
        }
        out.planted = run_->feet_down(who_);
        out.stays = doing_now().step == Step::Loop;
        out.middle = vec(middle);
        out.facing = status->place.facing;
        physics::RaycastFilter others;
        others.ignore = who_;
        const physics::Vec3 from{float(middle.x), float(middle.y), float(middle.z)};
        // What it is in already does not hide it: the box of the table it sits at.
        std::vector<EntityId> around;
        for (int i = 0; i < 4; ++i) {
            others.beside = around;
            const auto hit = run_->physics().cast_sphere(from, 0.1f, {0, 0.001f, 0}, others);
            if (!hit || !hit->entity) break;
            around.push_back(hit->entity);
        }
        others.beside = around;
        const auto room = [&](double yaw, double pitch) {
            OrbitCamera camera;
            camera.target = out.middle;
            camera.yaw = yaw;
            camera.pitch = pitch;
            camera.distance = InteractionPreview::camera_most;
            const auto eye = camera.eye();
            const physics::Vec3 way{float(eye.x) - from.x, float(eye.y) - from.y, float(eye.z) - from.z};
            const auto hit = run_->physics().cast_sphere(from, 0.1f, way, others);
            return hit ? hit->distance : float(camera.distance);
        };
        for (std::size_t k = 0; k < out.free.size(); ++k) out.free[k] = room(double(k) / double(out.free.size()) * 2 * std::numbers::pi, InteractionPreview::camera_pitch);
        out.free_above = room(out.facing + std::numbers::pi, InteractionPreview::above_pitch);
        return out;
    }
    gameplay::InteractionActivity doing_now() const {
        const auto actor = things_->actor(who_);
        return actor.hands.object ? actor.hands : actor.body;
    }
    // Who stands walks to a thing for the hands too, and that is the body's.
    gameplay::InteractionActivity doing(EntityId object) const {
        const auto actor = things_->actor(who_);
        return actor.hands.object == object ? actor.hands : actor.body;
    }
    // At once, if there is room.
    bool put(const gameplay::CharacterPlace &place) {
        constexpr double at_once = std::numeric_limits<double>::infinity();
        if (!game_->character_fits(who_, place) || !game_->hold_character(who_)) return false;
        const bool sent = bool(game_->step_character(who_, place, at_once, at_once));
        step();
        return bool(game_->release_character(who_)) && sent;
    }
    EntityId thing_with(const std::string &tag) const {
        for (const auto id : things_->objects())
            if (const auto data = things_->data(id); data && has(data->tags, tag) && data->carry(assets::ObjectCarry::Where::Hand)) return id;
        return 0;
    }
    bool prepare(EntityId object, const ObjectData &data, const ObjectAction &a) {
        for (const auto &c : a.when) switch (c.kind) {
            case ObjectCondition::Kind::State:
                if (things_->state(object, c.when.state) == c.when.value) break;
                things_->set_state(object, c.when.state, c.when.value);
                note("Shown with " + c.when.state + " " + c.when.value + ", which it needs.");
                break;
            case ObjectCondition::Kind::Actor: things_->set_state(who_, c.when.state, c.when.value); break;
            case ObjectCondition::Kind::Holding: {
                const EntityId thing = thing_with(c.tag);
                if (!thing || !things_->hold(who_, thing, 0)) {
                    out_.problem = "It needs a thing tagged " + c.tag + " in the hand, and the scene has none that can be carried.";
                    return false;
                }
                if (!c.when.state.empty()) things_->set_state(thing, c.when.state, c.when.value);
                watch(thing);
                note("Shown with '" + scene().view(thing)->name() + "' in the hand, which it needs.");
                break;
            }
            case ObjectCondition::Kind::SelfHeld:
                if (!things_->hold(who_, object, 0)) {
                    out_.problem = "It has to be in the hand for this, and its file has no `carry hand` line.";
                    return false;
                }
                break;
            default: break;
        }
        // What lies in a closed drawer cannot be got at.
        if (const auto lies = things_->lies_in(object))
            if (const auto in = things_->data(lies->object))
                if (const auto *place = in->place(lies->place))
                    for (const auto &c : place->when)
                        if (things_->state(lies->object, c.when.state) != c.when.value) {
                            things_->set_state(lies->object, c.when.state, c.when.value);
                            watch(lies->object);
                            note("'" + scene().view(lies->object)->name() + "' is " + c.when.value + " for this.");
                        }
        if (has(a.from, "standing") || a.from.empty()) return true;
        const auto stays = [&](const ObjectData &of, EntityId id) {
            for (const auto &each : of.actions)
                if (each.kind == ObjectAction::Kind::Stay && has(a.from, each.posture) && things_->resume(who_, id, each.id)) {
                    watch(id);
                    note("Begins " + each.posture + ".");
                    return true;
                }
            return false;
        };
        if (stays(data, object)) return true;
        for (const auto id : things_->objects())
            if (const auto of = things_->data(id); of && stays(*of, id)) return true;
        out_.problem = "It begins " + list_of(a.from, " or ") + ", and nothing in the scene lets one do that.";
        return false;
    }
    // Where to begin from: its points to stand on, else around it.
    std::vector<gameplay::CharacterPlace> places(EntityId object, const ObjectData &data, const ObjectAction &a, const glm::dvec3 &was) const {
        std::vector<gameplay::CharacterPlace> out;
        const auto points = [&](const ObjectAction &of) {
            for (std::size_t i = 0; i < of.stand.size(); ++i)
                if (const auto place = things_->stand_place(object, of, i)) out.push_back(*place);
        };
        if (const auto *first = a.first.empty() ? nullptr : data.action(a.first); first && things_->may(who_, object, a.first)) points(*first);
        points(a);
        const auto status = game_->character_status(who_);
        if (!out.empty() || !status) return out;
        // From its front on, nearer first; then what may have places for it.
        std::vector<glm::dvec3> middles{was};
        if (a.put)
            for (const auto id : things_->objects())
                if (const auto of = things_->data(id); id != object && of && !of->places.empty()) middles.emplace_back(matrix(*scene().world_transform(id))[3]);
        const auto world = scene().world_transform(object);
        const auto ahead = matrix(*world)[2];
        const double front = std::atan2(ahead.x, ahead.z);
        for (const auto &middle : middles)
            for (const double away : {0.45, 0.6, 0.8, 1.05})
                for (int i = 0; i < 8; ++i) {
                    const double angle = front + (i % 2 ? 1 : -1) * ((i + 1) / 2) * std::numbers::pi / 4;
                    gameplay::CharacterPlace place;
                    place.feet = {float(middle.x + away * std::sin(angle)), status->place.feet.y, float(middle.z + away * std::cos(angle))};
                    place.facing = angle + std::numbers::pi;
                    out.push_back(place);
                }
        return out;
    }
    bool begin(EntityId object, const ObjectData &data, const ObjectAction &a, const glm::dvec3 &was) {
        auto answer = things_->can(who_, object, a.id);
        if (things_->actor(who_).body.step == Step::Loop) { // From a posture there is nowhere to go first.
            if (answer) return bool(things_->use(who_, object, a.id));
        } else {
            for (const auto &place : places(object, data, a, was)) {
                if (!put(place)) continue;
                answer = things_->can(who_, object, a.id);
                if (answer) return bool(things_->use(who_, object, a.id));
            }
        }
        out_.problem = answer ? "The character has no room at any of the places it begins from." : things_->explain(who_, object, a.id, answer);
        if (out_.problem.empty()) out_.problem = answer.text;
        if (answer.refusal == gameplay::InteractionRefusal::NotClear) out_.problem += ": its `when clear` line asks for an empty box there";
        if (!out_.problem.ends_with('.')) out_.problem += '.';
        return false;
    }

public:
    Rehearsal(EditorSession &session, bool measure) : session_(session), measure_(measure) {}
    InteractionPreview run(EntityId object, const std::string &id) {
        const auto began = std::chrono::steady_clock::now();
        play(object, id);
        if (!out_.problem.empty()) {
            out_.frames.clear();
            out_.phases.clear();
            out_.measures.clear();
        }
        out_.took_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
        return std::move(out_);
    }

private:
    void play(EntityId object, const std::string &id) {
        out_.object = object;
        out_.action = id;
        std::string why;
        const auto data = session_.object_data(object, &why);
        const auto *action = data ? data->action(id) : nullptr;
        if (!action) {
            out_.problem = data ? "Its file has no action " + quoted(id) + "." : why;
            return;
        }
        auto started = session_.try_out(people_and_things(session_));
        if (!started) {
            out_.problem = started.error().message;
            return;
        }
        run_ = std::move(started.value());
        game_ = run_->game();
        things_ = run_->interactions();
        if (game_) {
            game_->start();
            // Whoever can be seen, the played one first.
            std::vector<EntityId> people = game_->characters();
            std::ranges::stable_partition(people, [&](EntityId p) { return p == game_->controlled(); });
            const auto seen = std::ranges::find_if(people, [&](EntityId p) {
                const auto of = things_ ? things_->data(p) : nullptr;
                return of && of->character && animated(scene(), p);
            });
            who_ = seen != people.end() ? *seen : game_->controlled();
            if (who_ && seen == people.end()) note("Nobody is seen: the scene has no character with a model, an animator and a character file, so only the object moves.");
        }
        if (!who_ || !things_) {
            out_.problem = "The scene has nobody to do it: it needs a character, an entity with a character_mover behavior and, to be seen, a model and an Interactive Object that names a character file.";
            return;
        }
        watch(who_);
        watch(object);
        const std::string key = scene().view(object)->get<InteractComponent>()->key;
        for (const auto other : things_->objects())
            for (const auto &link : scene().view(other)->get<InteractComponent>()->links)
                if (!key.empty() && link.key == key) watch(other);
        const glm::dvec3 was(matrix(*scene().world_transform(object))[3]);
        step(); // The files' problems, the ground under the feet.
        if (!prepare(object, *data, *action) || !begin(object, *data, *action, was)) return;

        constexpr int stay = 120, most = 1500, tail = 12;
        int stayed = 0;
        std::string phase;
        const auto title_of = [&](const std::string &name) {
            const auto *a = data->action(name);
            return a ? title(*a) : name;
        };
        bool chosen = false;
        for (int tick = 0; tick < most; ++tick) {
            if (!step()) {
                out_.problem = run_->physics_error();
                return;
            }
            record();
            const auto now = doing(object);
            if (now.object != object || now.step == Step::None) break;
            const bool itself = now.action == action->id;
            std::string name = now.step == Step::Approach ? "walks there" : now.step == Step::Align ? "steps into place" : now.step == Step::Enter ? title_of(now.action) : now.step == Step::Loop ? "stays" : "lets go";
            if (const auto *does = data->action(now.action); now.step == Step::Leave && does && !does->posture.empty() && does->posture != "standing") name = "gets up";
            if (name != phase) out_.phases.push_back({phase = name, out_.frames.size() - 1});
            if (!chosen && itself && (now.step == Step::Loop || (action->kind != ObjectAction::Kind::Stay && now.changed))) {
                chosen = true;
                out_.start = out_.frames.size() - 1;
                out_.changes = now.step != Step::Loop;
            }
            if (now.step == Step::Loop && ++stayed == stay) things_->leave(who_);
        }
        if (const auto last = things_->actor(who_).last; !last) {
            out_.broken_off = last.text;
            note("It was broken off: " + last.text + '.');
        }
        for (int tick = 0; tick < tail && step(); ++tick) record();
    }
};
} // namespace

InteractionPreview rehearse(EditorSession &session, EntityId object, const std::string &action, bool measure) { return Rehearsal(session, measure).run(object, action); }

Result<std::unique_ptr<runtime::PlaySession>> try_scene(EditorSession &session) {
    auto run = session.try_out(people_and_things(session));
    if (!run) return run;
    if (auto *game = run.value()->game()) game->start();
    if (!run.value()->step()) return fail(ErrorCode::InvalidState, run.value()->physics_error()); // The ground under the feet.
    return run;
}

std::vector<gameplay::InteractionProblem> interaction_findings(EditorSession &session) {
    if (const auto *run = session.play_session()) return run->interaction_findings();
    if (!gameplay::Interactions::wanted(session.scene())) return {};
    auto scene = session.scene().snapshot();
    for (auto &e : scene.entities) e.components.script.reset();
    const auto run = session.try_out(scene);
    if (!run) return {{0, {}, "the scene does not start: " + run.error().message}};
    return run.value()->interaction_findings();
}

// ---- The view ----
namespace {
// As far into the same phase, when one before it has become longer or shorter.
std::size_t same_moment(const std::vector<InteractionPreview::Phase> &before, const InteractionPreview &now, std::size_t time) {
    std::size_t at = before.size();
    while (at > 0 && before[at - 1].from > time) --at;
    if (at == 0) return time;
    const auto &was = before[at - 1];
    const auto nth = std::count_if(before.begin(), before.begin() + std::ptrdiff_t(at), [&](const auto &p) { return p.name == was.name; });
    std::ptrdiff_t left = nth;
    for (std::size_t i = 0; i < now.phases.size(); ++i)
        if (now.phases[i].name == was.name && --left == 0) {
            const std::size_t end = i + 1 < now.phases.size() ? now.phases[i + 1].from : now.frames.size();
            return std::min(now.phases[i].from + (time - was.from), end - 1);
        }
    return time;
}
} // namespace
void InteractionView::select_spot(std::optional<SpotRef> spot) { spot_ = std::move(spot); }
void InteractionView::set_time(std::size_t tick) {
    running_ = false;
    time_ = preview_ && !preview_->frames.empty() ? std::min(tick, preview_->frames.size() - 1) : 0;
}
void InteractionView::run(bool on) {
    running_ = on && preview_ && !preview_->frames.empty();
    if (running_ && time_ + 1 >= preview_->frames.size()) time_ = 0;
    ran_at_ = last_;
}
std::string InteractionView::phase() const {
    std::string name;
    for (const auto &p : preview_ ? preview_->phases : std::vector<InteractionPreview::Phase>{})
        if (p.from <= time_) name = p.name;
    return name;
}
void InteractionView::preview(EditorSession &session, const std::string &action) {
    if ((session.play_session() != nullptr) || !object_) return;
    preview_ = rehearse(session, object_, action);
    previewed_ = {session.scene().revision(), session.objects_revision()};
    previewed_at_ = last_;
    running_ = false;
    time_ = preview_->start;
    show(session);
}
void InteractionView::stop_preview(EditorSession &session) {
    preview_.reset();
    running_ = false;
    time_ = 0;
    session.set_stand_ins({});
}
void InteractionView::show(EditorSession &session) {
    if (preview_ && time_ < preview_->frames.size()) session.set_stand_ins(preview_->frames[time_]);
    else session.set_stand_ins({});
}
std::vector<std::string> InteractionView::problems_of(const SpotMarker &marker) const {
    std::vector<std::string> out;
    const std::string named = (marker.spot.place ? "place '" : "point '") + marker.spot.name + "'";
    for (const auto &f : findings_)
        if (f.entity == object_ && f.what.find(named) != std::string::npos) out.push_back(f.what);
    return out;
}
void InteractionView::look_for_problems(EditorSession &session, double now) {
    if ((session.play_session() != nullptr)) {
        const auto *run = session.play_session();
        if (run && (!known_ || run->interaction_findings_revision() != play_findings_)) {
            findings_ = run->interaction_findings();
            play_findings_ = run->interaction_findings_revision();
            known_ = true;
            ++findings_serial_;
        }
        looked_ = {};
        return;
    }
    const Stamp stamp{session.scene().revision(), session.objects_revision()};
    if (stamp != seen_) {
        seen_ = stamp;
        changed_at_ = now;
    }
    if (looked_ == stamp) return;
    known_ = false;
    // A run of the scene is made to ask it, so not while something is being dragged, and in a large scene not at every stop.
    if (session.dragging() || session.dragging_spot() || now - changed_at_ < std::clamp(findings_ms_ / 100, 0.3, 3.0)) return;
    const auto began = std::chrono::steady_clock::now();
    looked_ = stamp;
    known_ = true;
    ++findings_serial_;
    findings_ = interaction_findings(session);
    findings_ms_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
}
void InteractionView::build(EditorSession &session) {
    const Built now{{session.scene().revision(), session.objects_revision()}, object_, time_, preview_.has_value(), (session.play_session() != nullptr), findings_serial_};
    if (built_ == now) return;
    built_ = now;
    markers_ = object_ ? spot_markers(session, object_) : std::vector<SpotMarker>{};
    actions_.clear();
    problems_.clear();
    file_problem_.clear();
    const auto data = object_ ? session.object_data(object_, &file_problem_) : nullptr;
    if (data) file_problem_.clear();
    std::set<std::string> told;
    for (const auto &a : data ? data->actions : std::vector<ObjectAction>{}) {
        Row row{a.id, title(a), action_sentence(*data, a), {}};
        for (const auto &f : findings_)
            if (f.entity == object_ && (f.what.find("action '" + a.id + "'") != std::string::npos || f.what.find("which '" + a.id + "' plays") != std::string::npos)) {
                row.problems.push_back(f.what);
                told.insert(f.what);
            }
        actions_.push_back(std::move(row));
    }
    for (const auto &m : markers_)
        for (const auto &p : problems_of(m)) told.insert(p);
    for (const auto &f : findings_)
        if (f.entity == object_ && object_ && !told.contains(f.what)) problems_.push_back(f.what);
}
void InteractionView::update(EditorSession &session, double now, bool ask) {
    const double before = std::exchange(last_, now);
    const EntityId object = interactive_above(session.scene(), session.selection());
    if (object != object_ || (session.play_session() != nullptr)) {
        if (preview_) stop_preview(session);
        if (object != object_) spot_.reset();
        object_ = object;
    }
    if (preview_) {
        const Stamp stamp{session.scene().revision(), session.objects_revision()};
        // Made again as things change, also while a point or an entity is under the hand: no more than a fifth of the time goes into it.
        if (stamp != previewed_ && now - previewed_at_ > preview_->took_ms / 200) {
            const auto time = time_;
            const bool running = running_;
            const bool had = !preview_->frames.empty();
            const auto before_phases = preview_->phases;
            session.set_stand_ins({});
            preview_ = rehearse(session, object_, preview_->action);
            previewed_ = stamp;
            previewed_at_ = now;
            time_ = preview_->frames.empty() ? 0 : had ? std::min(same_moment(before_phases, *preview_, time), preview_->frames.size() - 1) : preview_->start;
            running_ = running && !preview_->frames.empty();
        }
        if (running_ && now > before) {
            const auto ticks = std::size_t(std::max(0.0, (now - ran_at_) * 60));
            ran_at_ += double(ticks) / 60;
            time_ += ticks;
            if (time_ + 1 >= preview_->frames.size()) {
                time_ = preview_->frames.size() - 1;
                running_ = false;
            }
        }
        show(session);
    }
    if (ask || object_) look_for_problems(session, now);
    build(session);
    if (spot_ && std::ranges::none_of(markers_, [&](const SpotMarker &m) { return m.spot == *spot_; })) spot_.reset();
}
} // namespace engine::editor
