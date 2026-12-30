// EditorSession's part for interactive objects (Milestone 14, slice 5a; plan 2.9): object files as text with undo, taken in while the
// game runs, a point moved by hand, and objects put into the scene from their files.
#include <engine/editor/EditorPrefs.hpp>
#include <engine/editor/EditorSession.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>

namespace engine::editor {
namespace {
constexpr double degree = std::numbers::pi / 180;
glm::dmat4 matrix(const WorldTransform &w) { return glm::make_mat4(w.matrix.data()); }
WorldTransform world_of(const glm::dmat4 &m) {
    WorldTransform out;
    std::copy_n(glm::value_ptr(m), 16, out.matrix.begin());
    return out;
}
// Its place and turn, without its scale.
glm::dmat4 unscaled(glm::dmat4 m) {
    for (int axis = 0; axis < 3; ++axis)
        if (const double length = glm::length(glm::dvec3(m[axis])); length > 1e-12) m[axis] /= length;
    return m;
}
// As object files have them: Quat.from_euler().
glm::dmat4 turned(const assets::ObjectVector &degrees) { return glm::mat4_cast(glm::dquat(glm::dvec3(degrees[0], degrees[1], degrees[2]) * degree)); }
double around(double degrees) { return std::remainder(degrees, 360.0); }
// The angles of a turn: of the two ways to say it, the one nearer to `near_to`.
assets::ObjectVector angles_of(const glm::dmat4 &turn, const assets::ObjectVector &near_to) {
    const auto euler = glm::eulerAngles(glm::normalize(glm::quat_cast(glm::dmat3(turn)))) / degree;
    const auto far_from = [&](const assets::ObjectVector &a) {
        double sum = 0;
        for (std::size_t i = 0; i < 3; ++i) sum += std::abs(around(a[i] - near_to[i]));
        return sum;
    };
    const assets::ObjectVector one{around(euler.x), around(euler.y), around(euler.z)}, other{around(euler.x + 180), around(180 - euler.y), around(euler.z + 180)};
    return far_from(other) < far_from(one) ? other : one;
}
std::string stem_of(const std::string &path) {
    const auto from = path.rfind('/') == std::string::npos ? 0 : path.rfind('/') + 1;
    return path.substr(from, path.rfind('.') - from);
}
AssetRef reference(const assets::AssetMetadata &meta) { return {meta.id.value, meta.path}; }
std::filesystem::path utf8_file(const std::string &text) { return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(text.data()), text.size())); }
// A name as keys and files have them: "Kitchen Chair" is "kitchen_chair".
std::string plain_name(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out += c;
        else if (c >= 'A' && c <= 'Z') out += char(c - 'A' + 'a');
        else if (!out.empty() && out.back() != '_') out += '_';
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    if (out.empty()) out = "object";
    if (out.front() >= '0' && out.front() <= '9') out.insert(0, "object_");
    return out.substr(0, 40);
}
std::string free_key(const Scene &scene, const std::string &wanted) {
    const auto taken = [&](const std::string &key) { return scene.find_by_key(key) != 0; };
    return taken(wanted) ? next_free_key(wanted, taken) : wanted;
}
std::string metres(double value) {
    char buffer[32];
    const double rounded = std::round(value * 1000) / 1000 + 0.0;
    return std::string(buffer, std::to_chars(buffer, buffer + sizeof buffer, rounded).ptr);
}
std::string at(double x, double y, double z) { return " at " + metres(x) + ' ' + metres(y) + ' ' + metres(z); }
} // namespace

EntityId object_part(const Scene &scene, EntityId object, const assets::ObjectData &data, std::string_view part) {
    if (part == assets::object_self) return object;
    const auto *said = data.part(part);
    std::vector<EntityId> waiting{object};
    for (std::size_t i = 0; said && i < waiting.size(); ++i) {
        const auto view = scene.view(waiting[i]);
        if (!view) continue;
        if (i && view->name() == said->child) return waiting[i];
        if (i && view->get<InteractComponent>()) continue; // Its children are its own.
        if (const auto *children = scene.children_of(waiting[i])) waiting.insert(waiting.end(), children->begin(), children->end());
    }
    return 0;
}
EntityId interactive_above(const Scene &scene, EntityId id) {
    for (std::optional<EntityId> at = id; at && *at; at = scene.parent_of(*at)) {
        const auto view = scene.view(*at);
        if (!view) return 0;
        if (view->get<InteractComponent>()) return *at;
    }
    return 0;
}

// ---- Files ----
std::shared_ptr<const assets::ObjectData> EditorSession::object_data(const AssetRef &ref, std::string *problem) const {
    std::string why;
    auto data = content_.object(ref, why);
    if (problem) *problem = ref.empty() ? "It names no object file" : std::move(why);
    return data;
}
std::shared_ptr<const assets::ObjectData> EditorSession::object_data(EntityId id, std::string *problem) const {
    const auto entity = scene().view(id);
    const auto *interact = entity ? entity->get<InteractComponent>() : nullptr;
    return interact ? object_data(interact->object, problem) : nullptr;
}
void EditorSession::object_files_changed() {
    ++objects_revision_;
    if (play_) play_->object_files_changed();
}
void EditorSession::note_object_time(assets::AssetId id) {
    std::error_code ec;
    if (const auto file = script_file(id); !file.empty())
        if (const auto written = std::filesystem::last_write_time(file, ec); !ec) object_times_[id] = written;
}
void EditorSession::watch_object_files() {
    if (!content_.database() || spot_drag_) return;
    std::set<assets::AssetId> used;
    for (const auto id : scene().with<InteractComponent>()) {
        const auto meta = asset_meta(scene().view(id)->get<InteractComponent>()->object);
        // A file and all it is based on; one that does not read may be in a ring.
        for (auto at = meta ? meta->id : assets::AssetId{}; !at.is_null() && used.insert(at).second;) at = content_.database()->object_base(at);
    }
    bool changed = false;
    for (const auto id : used) {
        const auto file = script_file(id);
        std::error_code ec;
        const auto written = file.empty() ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(file, ec);
        if (file.empty() || ec) continue;
        const auto [known, fresh] = object_times_.try_emplace(id, written);
        if (fresh || known->second == written) continue;
        known->second = written;
        (void)content_.database()->reload(id); // What is wrong with it is told by who uses it.
        changed = true;
    }
    if (changed) object_files_changed();
}
Result<void> EditorSession::save_object_step(assets::AssetId id, std::string_view text, std::string name, std::optional<ObjectEdit::Moved> moved) {
    if (auto free = not_stopped(); !free) return free;
    const auto meta = content_.database() ? content_.database()->find(id) : std::nullopt;
    if (!meta || meta->type != assets::AssetType::Object) return fail(ErrorCode::NotFound, "The object file is not in the asset folder");
    const auto before = read_text_file(script_file(id));
    if (!before) return before.error();
    if (auto saved = content_.database()->save_object_text(id, text); !saved) return saved;
    object_drafts_.erase(id);
    note_object_time(id);
    object_files_changed();
    if (before.value() == text) return {};
    HistoryStep step;
    step.name = std::move(name);
    step.scene = false;
    step.object = ObjectEdit{id, before.value(), std::string(text), std::move(moved)};
    undo_steps_.push_back(std::move(step));
    redo_steps_.clear();
    bus_.discard_redo();
    cap_asset_steps("object file edits", [](const HistoryStep &s) { return s.object.has_value(); });
    return {};
}
Result<void> EditorSession::save_object(assets::AssetId id, std::string_view text) {
    const auto meta = content_.database() ? content_.database()->find(id) : std::nullopt;
    return save_object_step(id, text, "Edit Object " + (meta ? stem_of(meta->path) : std::string()), std::nullopt);
}
Result<std::shared_ptr<const assets::ObjectData>> EditorSession::check_object(assets::AssetId id, std::string_view text) {
    if (project_.empty()) return fail(ErrorCode::InvalidState, "No project is open");
    if (content_.database()) return content_.database()->check_object_text(id, text);
    auto parsed = assets::parse_object(text); // A project that has no assets yet.
    if (!parsed) return parsed.error();
    return std::make_shared<const assets::ObjectData>(std::move(parsed.value()));
}
std::string EditorSession::free_key_for(const std::string &path) const { return free_key(scene(), plain_name(stem_of(path))); }
Result<commands::Receipt> EditorSession::assign_object(EntityId id, assets::AssetId asset) {
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    const auto meta = content_.database() ? content_.database()->find(asset) : std::nullopt;
    if (!meta) return fail(ErrorCode::NotFound, "The object file is not in the asset folder");
    if (meta->type != assets::AssetType::Object) return fail(ErrorCode::InvalidArgument, meta->path + " is not an object file");
    std::string why;
    const auto data = object_data(reference(*meta), &why);
    if (!data) return fail(ErrorCode::ParseError, why);
    auto interact = record->components.interact.value_or(InteractComponent{});
    interact.object = reference(*meta);
    if (data->character) interact.key.clear();
    else if (interact.key.empty()) interact.key = free_key(scene(), plain_name(stem_of(meta->path)));
    // States the file does not have would be left over from another.
    std::erase_if(interact.states, [&](const ObjectStateValue &v) { const auto *s = data->state(v.state); return !s || !s->has(v.value); });
    std::erase_if(interact.links, [&](const ObjectLink &l) { return !data->state(l.state); });
    return execute(commands::SetInteract{id, std::move(interact)}, "Assign Object File");
}
Result<void> EditorSession::apply_object_edit(ObjectEdit &edit, bool forward) {
    const std::string &from = forward ? edit.before : edit.after, &to = forward ? edit.after : edit.before;
    const auto meta = content_.database() ? content_.database()->find(edit.id) : std::nullopt;
    const auto now = meta ? read_text_file(script_file(edit.id)) : Result<std::string>(fail(ErrorCode::NotFound, ""));
    if (!now) return fail(ErrorCode::Conflict, "The object file is gone, so this step is left out");
    std::string text = to;
    if (now.value() != from) {
        // Somebody else has written the file since. A spot that is still where this step left it goes back all the same. The file is
        // read again first: they may have written it a moment ago.
        (void)content_.database()->reload(edit.id);
        const auto data = content_.database()->load_object(edit.id);
        std::optional<assets::ObjectSpot> spot;
        if (data && edit.moved) {
            if (const auto *place = edit.moved->place ? data.value().data->place(edit.moved->name) : nullptr) spot = {place->at, place->rotation};
            if (const auto *point = edit.moved->place ? nullptr : data.value().data->point(edit.moved->name)) spot = {point->at, point->rotation};
        }
        if (!spot || assets::rounded(*spot) != assets::rounded(forward ? edit.moved->from : edit.moved->to))
            return fail(ErrorCode::Conflict, meta->path + " has been changed by something else since, so this step is left out");
        auto put = assets::set_object_spot(now.value(), *data.value().data, edit.moved->name, forward ? edit.moved->to : edit.moved->from, edit.moved->place);
        if (!put) return fail(ErrorCode::Conflict, meta->path + ": " + put.error().message + ", so this step is left out");
        text = std::move(put.value());
    }
    // As the file was, to the letter, also when it had a mistake then or names something that is gone: whoever uses it says what is
    // wrong. A step that could not be taken back would be in the way of all older ones.
    if (auto written = write_text_file(script_file(edit.id), text); !written) return written;
    (void)content_.database()->reload(edit.id);
    object_drafts_.erase(edit.id);
    (forward ? edit.before : edit.after) = now.value();
    (forward ? edit.after : edit.before) = text;
    note_object_time(edit.id);
    object_files_changed();
    return {};
}
Result<assets::AssetId> EditorSession::create_object(std::string_view path, std::string_view text) {
    if (auto free = not_stopped(); !free) return free.error();
    if (project_.empty()) return fail(ErrorCode::InvalidState, "No project is open");
    if (!content_.database()) {
        std::error_code ec;
        std::filesystem::create_directories(asset_folder(), ec);
        if (ec) return fail(ErrorCode::InvalidState, "Cannot create the asset folder: " + ec.message());
        auto database = assets::AssetDatabase::open(asset_folder());
        if (!database) return database.error();
        content_.database().emplace(std::move(database.value()));
    }
    auto id = content_.database()->create_object_text(path, text);
    if (id) {
        content_.forget_resolved();
        object_files_changed();
    }
    return id;
}

// ---- Into the scene ----
Result<commands::Receipt> EditorSession::place_object_at(assets::AssetId asset, const Vec3 &point) {
    const auto meta = content_.database() ? content_.database()->find(asset) : std::nullopt;
    if (!meta || meta->type != assets::AssetType::Object) return fail(ErrorCode::NotFound, "The object file is not in the asset folder");
    std::string why;
    const auto data = object_data(reference(*meta), &why);
    if (!data) return fail(ErrorCode::ParseError, why);
    if (data->character)
        return fail(ErrorCode::InvalidArgument, meta->path + " says what a character is like; give it to the character in the Inspector: Add Component > Interactive Object");
    const EntityId first = scene().next_id();
    commands::CreateEntities all;
    commands::CreateEntity object;
    object.name = data->name;
    object.requested_id = first;
    object.transform.position = point;
    InteractComponent interact;
    interact.object = reference(*meta);
    interact.key = free_key(scene(), plain_name(stem_of(meta->path)));
    object.components.interact = std::move(interact);
    const auto moves = [&](std::string_view part) { return std::ranges::any_of(data->poses, [&](const assets::ObjectPose &p) { return p.part == part; }); };
    RigidBodyComponent kinematic;
    kinematic.kind = BodyKind::Kinematic;
    double lowest = 0;
    bool drawn = false;
    all.entities.push_back(object);
    for (const auto &part : data->parts) {
        commands::CreateEntity child;
        child.name = part.child;
        child.parent = first;
        if (!part.model.empty()) {
            const auto of = content_.database()->find(part.model);
            const AssetRef ref = of ? reference(*of) : AssetRef{0, part.model};
            const auto model_data = model(ref);
            if (!model_data) return fail(ErrorCode::NotFound, meta->path + ": the model \"" + part.model + "\" of its part '" + part.name + "' cannot be used");
            MeshComponent mesh;
            mesh.color = {1, 1, 1};
            mesh.mesh_asset = ref;
            child.components.mesh = mesh;
            lowest = drawn ? std::min(lowest, double(model_data->bounds.min[1])) : double(model_data->bounds.min[1]);
            drawn = true;
            if (part.collide == assets::ObjectCollide::Box) {
                if (const auto box = model_collider(ref)) child.components.colliders = {*box};
            } else if (part.collide == assets::ObjectCollide::Hull) {
                ColliderComponent hull;
                hull.shape = ColliderShape::Hull;
                hull.model = ref;
                child.components.colliders = {hull};
            }
            if (!child.components.colliders.empty() && (moves(part.name) || moves(assets::object_self))) child.components.body = kinematic;
        }
        all.entities.push_back(std::move(child));
    }
    // What is carried has its zero in its middle; anything else stands on the ground as its models do.
    if (drawn) all.entities.front().transform.position.y -= lowest;
    else if (data->size && data->carry(assets::ObjectCarry::Where::Hand)) all.entities.front().transform.position.y += (*data->size)[1] / 2;
    auto result = execute(std::move(all), "Place " + data->name);
    if (result) selection_.set(result.value().created.front());
    return result;
}

namespace {
struct Extent {
    glm::dvec3 low{1e30}, high{-1e30};
    [[nodiscard]] bool any() const { return low.x <= high.x; }
};
} // namespace

Result<assets::AssetId> EditorSession::make_object(EntityId id, ObjectStarter kind) {
    if (auto allowed = editing_only("Make Interactive"); !allowed) return allowed.error();
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    if (record->components.interact && !record->components.interact->object.empty()) return fail(ErrorCode::InvalidState, record->name + " is an interactive object already");
    // How large it is, as drawn with all under it, along its own axes, in metres. The file counts in the entity's scale.
    Extent box;
    const auto own = scene().world_transform(id);
    glm::dvec3 scale(1);
    for (int axis = 0; own && axis < 3; ++axis) scale[axis] = glm::length(glm::dvec3(matrix(*own)[axis]));
    const double least = std::min({scale.x, scale.y, scale.z}), most = std::max({scale.x, scale.y, scale.z});
    // Uneven: it shears what is under it, which Interactions finds fault with. Far from 1: a file's millimetres are too coarse, its 1000 m too few.
    if (most - least > 1e-3 * most || least < 0.002 || most > 10)
        return fail(ErrorCode::InvalidArgument, record->name + " has a scale that its points cannot follow (" + metres(scale.x) + ", " + metres(scale.y) + ", " + metres(scale.z) +
                                                    "): put it into a group (Ctrl+G) and make the group interactive; the group's front is its +Z");
    std::vector<EntityId> all{id};
    for (std::size_t i = 0; own && i < all.size(); ++i) {
        const auto view = scene().view(all[i]);
        if (i && view && view->get<InteractComponent>()) continue;
        if (const auto *children = scene().children_of(all[i])) all.insert(all.end(), children->begin(), children->end());
        const auto bounds = local_bounds(all[i]);
        const auto world = scene().world_transform(all[i]);
        if (!bounds || !world) continue;
        const auto to_own = glm::inverse(matrix(*own)) * matrix(*world);
        for (int corner = 0; corner < 8; ++corner) {
            const glm::dvec3 p = scale * glm::dvec3(to_own * glm::dvec4(corner & 1 ? bounds->second.x : bounds->first.x, corner & 2 ? bounds->second.y : bounds->first.y, corner & 4 ? bounds->second.z : bounds->first.z, 1));
            box.low = glm::min(box.low, p);
            box.high = glm::max(box.high, p);
        }
    }
    if (!box.any()) return fail(ErrorCode::InvalidState, record->name + " has no model, so nothing says how large it is: select what is drawn, or the entity above it");
    const auto middle = (box.low + box.high) / 2.0, half = (box.high - box.low) / 2.0;
    const double ground = box.low.y;
    std::string name = record->name;
    std::erase_if(name, [](char c) { return static_cast<unsigned char>(c) < 32 || c == '"' || c == '\\'; });
    if (name.empty()) name = "Object";
    std::string text = "ENGINE_OBJECT 1\nname \"" + name + "\"\n";
    const auto spot = [&](double x, double y, double z) { return at(x / scale.x, y / scale.y, z / scale.z); };
    if (kind == ObjectStarter::Seat) {
        const double hips = half.z < 0.35 ? 0.235 : half.z; // On a chair the feet are so far before its middle; on a deep seat at its edge.
        const double beside = half.x + 0.40, front = std::max(box.high.z + 0.40, middle.z + hips + 0.2);
        text += "point front" + spot(middle.x, ground, front) + " yaw 0      # where one stands before it and after it\n";
        text += "point left" + spot(middle.x + beside, ground, middle.z + hips) + " yaw 0\n";
        text += "point right" + spot(middle.x - beside, ground, middle.z + hips) + " yaw 0\n";
        text += "point seat" + spot(middle.x, ground, middle.z + hips) + " yaw 0       # where the feet are of who sits on it\n";
        text += "point eye" + spot(middle.x, ground + 1.30, middle.z + hips - 0.12) + "           # the eyes of a first person who sits\n";
        text += "\naction sit \"Sit down\"\n  kind stay\n  stand front left right         # the first that is free and can be walked to\n  hold seat\n  posture sitting\n"
                "  enter \"Sitting_Enter\"\n  loop \"Sitting_Idle_Loop\"\n  leave \"Sitting_Exit\"\n  exit front left right\n";
    } else if (kind == ObjectStarter::Carry) {
        if (glm::length(middle) > 0.02)
            return fail(ErrorCode::InvalidArgument, record->name + " has its zero " + metres(glm::length(middle)) + " m from its middle; what is carried needs it there: put the model into a child of an empty entity, moved so that its middle is at the empty's place");
        text += "size " + metres(std::max(2 * half.x / scale.x, 0.001)) + ' ' + metres(std::max(2 * half.y / scale.y, 0.001)) + ' ' + metres(std::max(2 * half.z / scale.z, 0.001)) + "\n";
        // Metres in the hand, whatever the thing's scale.
        text += "carry hand" + at(0, 0, -std::max(half.z - 0.03, 0.0)) + "       # where it is in the left palm: +X the back of the hand, -Z the fingers\n";
        text += "\naction take \"Take it\"\n  kind take\n  when self free\n  from standing sitting\n  uses hands\n  reach 0.8\n  enter reach\n  take any at touch\n";
        text += "\naction put \"Put it down\"\n  kind put\n  when self held\n  from standing sitting\n  uses hands\n  reach 0.8\n  enter reach\n  put at touch\n";
    } else {
        text += "state power off on\n";
        text += "point front" + spot(middle.x, ground, box.high.z + 0.45) + " yaw 180   # where one stands, facing it\n";
        text += "point button" + spot(middle.x, middle.y, box.high.z + 0.01) + "           # what the hand goes to\n";
        text += "\naction on \"Switch on\"\n  when power off\n  stand front\n  enter reach\n  hand any button\n  set power on at touch\n";
        text += "\naction off \"Switch off\"\n  when power on\n  stand front\n  enter reach\n  hand any button\n  set power off at touch\n";
    }
    // Beside the project's others.
    std::string folder = "Objects/";
    for (const auto &meta : assets())
        if (meta.type == assets::AssetType::Object) {
            folder = meta.path.substr(0, meta.path.rfind('/') + 1); // Empty at the top.
            break;
        }
    auto made = create_object(folder + plain_name(name) + ".object", text);
    if (!made) return made;
    InteractComponent interact = record->components.interact.value_or(InteractComponent{});
    interact.object = reference(*content_.database()->find(made.value()));
    if (interact.key.empty()) interact.key = free_key(scene(), plain_name(name));
    if (auto given = execute(commands::SetInteract{id, std::move(interact)}, "Make Interactive"); !given) return given.error();
    selection_.set(id);
    return made;
}

// ---- A point moved by hand ----
std::optional<WorldTransform> EditorSession::shown_world(EntityId id) const {
    if (!play_)
        if (const auto as = stand_ins_.find(id); as != stand_ins_.end()) return as->second.world;
    return drawn_world(id);
}
namespace {
std::optional<std::pair<std::string, assets::ObjectSpot>> spot_of(const assets::ObjectData &data, const SpotRef &spot) {
    if (const auto *place = spot.place ? data.place(spot.name) : nullptr) return {{place->part, {place->at, place->rotation}}};
    if (const auto *point = spot.place ? nullptr : data.point(spot.name)) return {{point->part, {point->at, point->rotation}}};
    return std::nullopt;
}
} // namespace
std::optional<WorldTransform> EditorSession::spot_world(const SpotRef &spot) const {
    const auto data = object_data(spot.object);
    const auto said = data ? spot_of(*data, spot) : std::nullopt;
    const EntityId part = said ? object_part(scene(), spot.object, *data, said->first) : 0;
    const auto world = part ? shown_world(part) : std::nullopt;
    if (!world) return std::nullopt;
    const auto &p = said->second.at;
    auto m = unscaled(matrix(*world));
    m[3] = matrix(*world) * glm::dvec4(p[0], p[1], p[2], 1);
    return world_of(said->second.rotation ? m * turned(*said->second.rotation) : m);
}
Result<void> EditorSession::begin_spot_drag(const SpotRef &spot) {
    if (auto free = not_stopped(); !free) return free;
    if (spot_drag_) return fail(ErrorCode::InvalidState, "A point is being moved already");
    std::string why;
    const auto data = object_data(spot.object, &why);
    if (!data) return fail(ErrorCode::NotFound, why.empty() ? "It is no interactive object" : why);
    const auto said = spot_of(*data, spot);
    const auto start = spot_world(spot);
    const auto meta = asset_meta(scene().view(spot.object)->get<InteractComponent>()->object);
    if (!said || !start || !meta) return fail(ErrorCode::NotFound, "The object has no " + std::string(spot.place ? "place '" : "point '") + spot.name + "'");
    SpotDrag drag;
    drag.spot = spot;
    drag.file = meta->id;
    drag.data = data;
    drag.from = drag.now = said->second;
    drag.part = *shown_world(object_part(scene(), spot.object, *data, said->first));
    drag.start = *start;
    const auto &turn = said->second.rotation;
    drag.upright = !spot.place && (!turn || ((*turn)[0] == 0 && (*turn)[2] == 0)) && std::ranges::any_of(data->actions, [&](const assets::ObjectAction &a) {
        return a.hold == spot.name || std::ranges::find(a.stand, spot.name) != a.stand.end() || std::ranges::find(a.exit, spot.name) != a.exit.end();
    });
    spot_drag_ = std::move(drag);
    return {};
}
Result<void> EditorSession::update_spot_drag(const WorldTransform &now) {
    if (!spot_drag_) return fail(ErrorCode::InvalidState, "No point is being moved");
    auto &drag = *spot_drag_;
    const auto part = matrix(drag.part), wanted = matrix(now), start = matrix(drag.start);
    const auto local = glm::inverse(part) * wanted[3];
    assets::ObjectSpot spot = drag.from;
    spot.at = {local.x, local.y, local.z};
    // Only what was turned is written: a point without a direction keeps none while it is only moved.
    const auto turn = glm::normalize(glm::quat_cast(glm::dmat3(unscaled(wanted)))), was = glm::normalize(glm::quat_cast(glm::dmat3(unscaled(start))));
    if (std::abs(glm::dot(turn, was)) < std::cos(0.05 * degree / 2)) {
        const auto in_part = glm::inverse(unscaled(part)) * unscaled(wanted);
        if (drag.upright) spot.rotation = assets::ObjectVector{0, std::atan2(in_part[2].x, in_part[2].z) / degree, 0};
        else spot.rotation = angles_of(in_part, drag.from.rotation.value_or(assets::ObjectVector{}));
    }
    spot = assets::rounded(spot);
    for (const double x : spot.at)
        if (!(std::abs(x) <= 1000)) return fail(ErrorCode::InvalidArgument, "A point is at most 1000 m from its object");
    if (spot == drag.now) return {};
    drag.now = spot;
    auto data = std::make_shared<assets::ObjectData>(*drag.data);
    if (drag.spot.place) {
        const auto place = std::ranges::find(data->places, drag.spot.name, &assets::ObjectPlace::name);
        place->at = spot.at;
        place->rotation = spot.rotation;
    } else {
        const auto point = std::ranges::find(data->points, drag.spot.name, &assets::ObjectPoint::name);
        point->at = spot.at;
        point->rotation = spot.rotation;
    }
    object_drafts_[drag.file] = std::move(data);
    ++objects_revision_;
    return {};
}
Result<void> EditorSession::end_spot_drag() {
    if (!spot_drag_) return fail(ErrorCode::InvalidState, "No point is being moved");
    const auto drag = std::move(*spot_drag_);
    cancel_spot_drag();
    if (assets::rounded(drag.now) == assets::rounded(drag.from)) return {};
    const auto text = read_text_file(script_file(drag.file));
    if (!text) return text.error();
    // As the file is now: another program may have saved it meanwhile.
    (void)content_.database()->reload(drag.file);
    const auto data = content_.database()->load_object(drag.file);
    if (!data) {
        object_files_changed();
        return data.error();
    }
    auto put = assets::set_object_spot(text.value(), *data.value().data, drag.spot.name, drag.now, drag.spot.place);
    if (!put) return put.error();
    const auto meta = content_.database()->find(drag.file);
    return save_object_step(drag.file, put.value(), std::string(drag.spot.place ? "Move Place " : "Move Point ") + drag.spot.name + " of " + stem_of(meta->path),
                            ObjectEdit::Moved{drag.spot.name, drag.spot.place, drag.from, drag.now});
}
void EditorSession::cancel_spot_drag() {
    if (!spot_drag_) return;
    object_drafts_.erase(spot_drag_->file);
    spot_drag_.reset();
    ++objects_revision_;
}

Result<std::unique_ptr<runtime::PlaySession>> EditorSession::try_out(const SceneSnapshot &snapshot) {
    runtime::PlaySession::Options options;
    options.scene = scene_name();
    auto run = runtime::PlaySession::start(snapshot, content_, std::move(options));
    if (run) run.value()->pause(); // It is stepped by hand.
    return run;
}
} // namespace engine::editor
