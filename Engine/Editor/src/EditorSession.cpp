#include <engine/editor/EditorSession.hpp>
#include <engine/assets/importers.h>
#include <engine/assets/skeleton.h>
#include <engine/editor/EditorPrefs.hpp>
#include <engine/editor/TreeWalk.hpp>
#ifdef _WIN32
#include <engine/remote/json.h>
#include <engine/remote/pipe.h>
#endif
#include <engine/scripting/script_world.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <fstream>
#include <limits>
#include <numeric>
#include <ranges>
#include <set>
#include <sstream>
#include <tuple>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/matrix_decompose.hpp>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

namespace engine::editor {
namespace {
WorldTransform copy(const glm::dmat4 &m) {
    WorldTransform result;
    std::copy_n(glm::value_ptr(m), 16, result.matrix.begin());
    return result;
}
glm::dvec3 vector(Vec3 v) { return {v.x, v.y, v.z}; }
Result<Transform> transform_of(const glm::dmat4 &local); // Refuses shear, which a transform cannot hold.
glm::dmat4 matrix_of(const Transform &t) {
    const auto turned = glm::translate(glm::dmat4(1), vector(t.position)) * glm::mat4_cast(glm::dquat(t.rotation.w, t.rotation.x, t.rotation.y, t.rotation.z));
    return glm::scale(turned, vector(t.scale));
}
double linear(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
Vec3 linear(const Vec3 &srgb) { return {linear(srgb.x), linear(srgb.y), linear(srgb.z)}; }
renderer::MeshHandle mesh_handle(BuiltinMesh mesh) {
    switch (mesh) {
    case BuiltinMesh::Sphere: return renderer::builtin_sphere;
    case BuiltinMesh::Plane: return renderer::builtin_plane;
    default: return renderer::builtin_cube;
    }
}
// A posed skinned model's palette, empty for any other model or a pose that does not fit its skeleton.
std::vector<assets::Matrix4> posed_palette(const renderer::RenderObject &object, const assets::MeshData &data) {
    if (data.skin.empty() || !object.pose || object.pose->size() != data.skin.joints.size()) return {};
    return assets::skinning_palette(data.skin, *object.pose);
}
// A model's box in its own space: where its pose puts it, or as it rests.
assets::Bounds model_box(const renderer::RenderObject &object, const assets::MeshData &data) {
    const auto palette = posed_palette(object, data);
    return palette.empty() ? data.bounds : assets::skinned_bounds(data.skin, palette);
}
// Nearest t in [0, limit] where the local ray origin + t * ray enters the box, or a negative value for a miss.
double box_hit(const glm::dvec3 &low, const glm::dvec3 &high, const glm::dvec3 &origin, const glm::dvec3 &ray, double limit) {
    double near_t = 0, far_t = limit;
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(ray[axis]) < 1e-12) {
            if (origin[axis] < low[axis] || origin[axis] > high[axis]) return -1;
        } else {
            const double t0 = (low[axis] - origin[axis]) / ray[axis], t1 = (high[axis] - origin[axis]) / ray[axis];
            near_t = std::max(near_t, std::min(t0, t1)); far_t = std::min(far_t, std::max(t0, t1));
        }
    }
    return far_t >= near_t ? near_t : -1;
}
// The same for a built-in shape.
double hit(const renderer::MeshHandle &mesh, const glm::dvec3 &origin, const glm::dvec3 &ray, double limit) {
    if (mesh == renderer::builtin_sphere) {
        const double a = glm::dot(ray, ray), b = 2 * glm::dot(origin, ray), c = glm::dot(origin, origin) - 0.25;
        const double disc = b * b - 4 * a * c;
        if (a < 1e-24 || disc < 0) return -1;
        const double root = std::sqrt(disc), t0 = (-b - root) / (2 * a), t1 = (-b + root) / (2 * a);
        const double t = t0 >= 0 ? t0 : t1; // Inside the sphere, the exit point is the first hit ahead.
        return t >= 0 && t <= limit ? t : -1;
    }
    if (mesh == renderer::builtin_plane) {
        if (std::abs(ray.y) < 1e-12) return -1;
        const double t = -origin.y / ray.y;
        const auto p = origin + t * ray;
        return t >= 0 && t <= limit && std::abs(p.x) <= 0.5 && std::abs(p.z) <= 0.5 ? t : -1;
    }
    return box_hit(glm::dvec3(-0.5), glm::dvec3(0.5), origin, ray, limit);
}
glm::dvec3 vector(const std::array<float, 3> &v) { return {v[0], v[1], v[2]}; }
constexpr Vec3 placeholder_color{1, 0, 1}; // Marks an asset that cannot be drawn.
AssetRef reference(const assets::AssetMetadata &meta) { return {meta.id.value, meta.path}; }
// The script a Script component runs and the assets its values name; how many `fix` changed.
std::size_t fix_script_references(ScriptComponent &script, const std::function<bool(AssetRef &)> &fix) {
    std::size_t changed = fix(script.script);
    for (auto &property : script.properties)
        if (auto *asset = std::get_if<AssetRef>(&property.value)) changed += fix(*asset);
    return changed;
}
std::filesystem::path utf8_file(const std::string &text) { return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(text.data()), text.size())); }
// The text New Script starts from: one property, and every function the engine calls, so a script is easy to begin.
constexpr std::string_view script_template = R"lua(-- Runs on every entity whose Script component names this script, in Play and Simulate.
-- `properties` are what Details shows; each entity can give them its own values. `self` holds them,
-- and `self.entity` is the entity.
local Script = {
	properties = {
		speed = 1.0,
	},
}

-- Once, before the first tick.
function Script:start()
end

-- Every fixed step, 60 times a second, before physics. `dt` is the step in seconds.
function Script:tick(dt)
end

-- The engine also calls, when a script has them: late_tick(dt) after physics, on_hit(other, speed, point, normal),
-- on_trigger_enter(other), on_trigger_exit(other), on_damage(amount, cause, point), on_death(),
-- on_clip_event(name, point), on_interact(action, phase, actor), on_object_state(name, value, before) and on_stop().

return Script
)lua";
std::string trimmed_name(std::string name) {
    if (name.size() > 256) {
        name.resize(256);
        while (!name.empty() && (static_cast<unsigned char>(name.back()) & 0xC0) == 0x80) name.pop_back();
        if (!name.empty() && static_cast<unsigned char>(name.back()) >= 0xC0) name.pop_back();
    }
    return name;
}
}
std::string write_view_state(const EditorViewState &state) {
    std::ostringstream out;
    out.precision(17);
    out << "EDITORVIEW 1\n";
    for (const auto id : state.hidden) out << "HIDDEN " << id << '\n';
    for (const auto id : state.locked) out << "LOCKED " << id << '\n';
    for (const auto &[id, indices] : state.hidden_instances) {
        out << "HIDDENINSTANCES " << id << ' ' << indices.size();
        for (const auto index : indices) out << ' ' << index;
        out << '\n';
    }
    for (std::size_t slot = 0; slot < state.bookmarks.size(); ++slot)
        if (const auto &b = state.bookmarks[slot])
            out << "BOOKMARK " << slot << ' ' << b->target.x << ' ' << b->target.y << ' ' << b->target.z << ' ' << b->yaw << ' ' << b->pitch << ' ' << b->distance << ' ' << (b->orthographic ? 1 : 0) << '\n';
    if (!state.folders.folders.empty()) out << "NEXTFOLDER " << state.folders.next_id << '\n';
    for (const auto &folder : state.folders.folders) out << "FOLDER " << folder.id << ' ' << folder.parent << ' ' << folder.name << '\n';
    for (const auto &[entity, folder] : state.folders.members) out << "MEMBER " << entity << ' ' << folder << '\n';
    return out.str();
}
Result<EditorViewState> read_view_state(std::string_view text) {
    std::istringstream in{std::string(text)};
    std::string word;
    int version = 0;
    if (!(in >> word >> version) || word != "EDITORVIEW" || version != 1) return fail(ErrorCode::ParseError, "Not an editor view state file");
    EditorViewState state;
    while (in >> word) {
        if (word == "HIDDEN" || word == "LOCKED") {
            EntityId id = 0;
            if (!(in >> id) || !id) return fail(ErrorCode::ParseError, "Bad " + word + " record");
            (word == "HIDDEN" ? state.hidden : state.locked).insert(id);
        } else if (word == "HIDDENINSTANCES") {
            EntityId id = 0;
            std::size_t count = 0;
            if (!(in >> id >> count) || !id || !count || count > max_instances_per_set) return fail(ErrorCode::ParseError, "Bad HIDDENINSTANCES record");
            auto &indices = state.hidden_instances[id];
            for (std::size_t i = 0; i < count; ++i) {
                std::uint32_t index = 0;
                if (!(in >> index) || index >= max_instances_per_set) return fail(ErrorCode::ParseError, "Bad HIDDENINSTANCES record");
                indices.insert(index);
            }
        } else if (word == "BOOKMARK") {
            std::size_t slot = 0;
            CameraBookmark b;
            int flat = 0;
            if (!(in >> slot >> b.target.x >> b.target.y >> b.target.z >> b.yaw >> b.pitch >> b.distance >> flat) || slot >= state.bookmarks.size() || !(b.distance > 0))
                return fail(ErrorCode::ParseError, "Bad BOOKMARK record");
            b.orthographic = flat != 0;
            state.bookmarks[slot] = b;
        } else if (word == "NEXTFOLDER") {
            if (!(in >> state.folders.next_id)) return fail(ErrorCode::ParseError, "Bad NEXTFOLDER record");
        } else if (word == "FOLDER") {
            SceneFolder folder;
            if (!(in >> folder.id >> folder.parent) || !folder.id) return fail(ErrorCode::ParseError, "Bad FOLDER record");
            std::getline(in >> std::ws, folder.name); // The rest of the line: names have spaces.
            if (!folder.name.empty() && folder.name.back() == '\r') folder.name.pop_back();
            state.folders.folders.push_back(std::move(folder));
        } else if (word == "MEMBER") {
            EntityId entity = 0;
            std::uint64_t folder = 0;
            if (!(in >> entity >> folder) || !entity) return fail(ErrorCode::ParseError, "Bad MEMBER record");
            state.folders.members[entity] = folder;
        } else return fail(ErrorCode::ParseError, "Unknown record " + word);
    }
    return state;
}
namespace {
std::unique_ptr<physics::ScenePhysics> make_physics(bool simulate) {
    physics::WorldConfig config;
    config.fixed_timestep = EditorSession::fixed_step;
    auto created = physics::ScenePhysics::create(config);
    if (!created) throw std::runtime_error("Physics world creation failed: " + created.error().message);
    auto result = std::make_unique<physics::ScenePhysics>(std::move(created.value()));
    result->set_simulation_enabled(simulate);
    return result;
}
}
std::size_t apply_selection_tags(Scene &scene, const SelectionSet &selection) {
    auto &world = scene.ecs().native();
    // Found first and changed after: adding or removing a tag moves an entity to another table under a running query.
    std::vector<flecs::entity> unselected, unprimary;
    world.query_builder<const StableId>().with<SelectedTag>().build().each([&](flecs::entity e, const StableId &id) {
        if (!selection.contains(id.value)) unselected.push_back(e);
    });
    world.query_builder<const StableId>().with<PrimarySelectedTag>().build().each([&](flecs::entity e, const StableId &id) {
        if (id.value != selection.primary()) unprimary.push_back(e);
    });
    std::size_t changed = 0;
    for (auto e : unselected) { e.remove<SelectedTag>(); ++changed; }
    for (auto e : unprimary) { e.remove<PrimarySelectedTag>(); ++changed; }
    for (const auto id : selection.items()) {
        const auto native = scene.native(id);
        if (!native) continue;
        const flecs::entity e(world, native);
        if (!e.has<SelectedTag>()) { e.add<SelectedTag>(); ++changed; }
        if (id == selection.primary() && !e.has<PrimarySelectedTag>()) { e.add<PrimarySelectedTag>(); ++changed; }
    }
    return changed;
}
EditorSession::EditorSession() : debugger_([this](const scripting::DebugStop &) { if (tick_fiber_.inside()) tick_fiber_.stop(); }), edit_physics_(make_physics(false)) {
    bus_.on_change([this](EntityId id, const EntityRecord *before, const EntityRecord *after) { note_change(id, before, after); });
#ifdef _WIN32
    elevated = remote::process_elevated();
#endif
    (void)content_.mount(asset_folder());
    // The edit view's mesh and hull colliders, from the project's models (Milestone 10).
    edit_physics_->set_geometry_source(content_.geometry_source(), content_.bounds_source());
    content_.material_draft = [this](assets::AssetId id) -> const assets::MaterialData * {
        const auto found = material_drafts_.find(id);
        return found == material_drafts_.end() ? nullptr : &found->second;
    };
    content_.effect_draft = [this](assets::AssetId id) -> const assets::EffectData * {
        const auto found = effect_drafts_.find(id);
        return found == effect_drafts_.end() ? nullptr : &found->second;
    };
    content_.object_draft = [this](assets::AssetId id) -> std::shared_ptr<const assets::ObjectData> {
        const auto found = object_drafts_.find(id);
        return found == object_drafts_.end() ? nullptr : found->second;
    };
}
EditorSession::~EditorSession() {
    if (script_stop()) replace_run(nullptr); // Nothing may be lost on the stopped stack; on_stop runs as for Stop.
}
const Scene &EditorSession::scene() const { return play_ ? play_->scene() : scene_; }
void EditorSession::reconcile() {
    // Nothing to drop while no entity came or went and the selection is the one last looked at.
    const auto now = std::pair(scene().structure_revision(), selection_.changes());
    if (reconciled_ == now) return;
    selection_.retain([this](EntityId id) { return scene().contains(id); });
    // Their indices followed the edit already; this holds whatever else changed the scene.
    const auto sets = selection_.instances();
    for (const auto &[id, indices] : sets) {
        const auto entity = scene().view(id);
        const auto *set = entity ? entity->get<InstancesComponent>() : nullptr;
        const std::size_t size = set ? set->placements.size() : 0;
        selection_.renumber(id, [size](std::uint32_t index) { return index < size ? std::optional(index) : std::nullopt; });
    }
    reconciled_ = {now.first, selection_.changes()};
}
void EditorSession::select(EntityId id) { selection_.set(scene().contains(id) ? id : 0); }
void EditorSession::select_all() {
    const auto ids = scene().ids();
    selection_.set(std::span<const EntityId>(ids));
}
std::vector<EntityId> EditorSession::selection_roots() const {
    std::vector<EntityId> roots;
    // Whether an entity, or one above it, is selected: remembered for every entity a walk up passes, so each is walked
    // through once however many selected entities lie below it (select all on a deep chain).
    std::map<EntityId, bool> under_selection;
    for (const auto id : selection_.items()) {
        if (!selection_.wholly(id)) continue;
        const auto parent = scene().parent_of(id);
        if (!parent) continue;
        bool covered = false;
        std::vector<EntityId> passed;
        for (EntityId p = *parent; p; p = scene().parent_of(p).value_or(0)) {
            if (const auto known = under_selection.find(p); known != under_selection.end()) { covered = known->second; break; }
            if (selection_.wholly(p)) { covered = true; break; }
            passed.push_back(p);
        }
        for (const auto p : passed) under_selection[p] = covered;
        if (!covered) roots.push_back(id);
    }
    return roots;
}
// ---- Placements of instance sets: what is kept of their indices ----
std::vector<EditorSession::InstanceEdit> EditorSession::instance_edits(std::span<const commands::Command> batch) const {
    std::vector<InstanceEdit> edits;
    // Each set as the commands before this one leave it. One made by the batch itself has nothing selected or hidden yet.
    std::map<EntityId, InstanceList> now;
    const auto placements = [&](EntityId id) -> InstanceList & {
        const auto [found, fresh] = now.try_emplace(id);
        if (fresh)
            if (const auto entity = scene().view(id))
                if (const auto *set = entity->get<InstancesComponent>()) found->second = set->placements;
        return found->second;
    };
    for (const auto &command : batch) {
        if (const auto *added = std::get_if<commands::AddInstances>(&command)) {
            auto &list = placements(added->id);
            InstanceEdit edit;
            edit.kind = InstanceEdit::Kind::Added;
            edit.id = added->id;
            edit.first = std::uint32_t(list.size());
            edits.push_back(std::move(edit));
            // One more command may follow in the batch, and then it has to know the size.
            if (batch.size() > 1) list.append(added->transforms);
        } else if (const auto *removed = std::get_if<commands::RemoveInstances>(&command)) {
            InstanceEdit edit;
            edit.id = removed->id;
            edit.removed = removed->indices;
            std::ranges::sort(edit.removed);
            // The command refuses what is not in the set, and then nothing of the batch happens.
            auto &list = placements(removed->id);
            const bool good = !edit.removed.empty() && edit.removed.back() < list.size() && std::ranges::adjacent_find(edit.removed) == edit.removed.end();
            if (batch.size() > 1 && good) list.remove(edit.removed);
            edits.push_back(std::move(edit));
        } else if (const auto *set = std::get_if<commands::SetInstances>(&command)) {
            auto &list = placements(set->id);
            auto next = set->instances ? set->instances->placements : InstanceList{};
            if (list == next) continue; // Its own fields, or nothing: every index stays.
            InstanceEdit edit;
            edit.kind = InstanceEdit::Kind::Replaced;
            edit.id = set->id;
            edits.push_back(std::move(edit));
            list = std::move(next);
        } else if (std::holds_alternative<commands::ReplaceScene>(command)) {
            InstanceEdit edit;
            edit.kind = InstanceEdit::Kind::Scene;
            edits.push_back(std::move(edit));
        }
    }
    return edits;
}
void EditorSession::follow_instances(InstanceEdit &edit, bool forward) {
    using Kind = InstanceEdit::Kind;
    const auto none = [](std::uint32_t) { return std::optional<std::uint32_t>(); };
    if (edit.kind == Kind::Scene) {
        const auto sets = selection_.instances();
        for (const auto &entry : sets) selection_.renumber(entry.first, none);
        if (play_) return;
        std::swap(view_state_.hidden_instances, edit.hidden);
        filed_instances_.all_renumbered = true;
        ++hides_revision_;
        return;
    }
    // Where a placement that is there on both sides goes; none for one that is not there afterwards.
    const auto now = [&](std::uint32_t index) -> std::optional<std::uint32_t> {
        switch (edit.kind) {
        case Kind::Added: return !forward && index >= edit.first ? std::nullopt : std::optional(index);
        case Kind::Removed: {
            const auto &gone = edit.removed;
            if (forward) {
                const auto at = std::ranges::lower_bound(gone, index);
                if (at != gone.end() && *at == index) return std::nullopt;
                return index - std::uint32_t(at - gone.begin());
            }
            // Back up by the removed ones before it: the n-th of them (from 0) is, when `gone[n] - n` is not above it.
            std::size_t low = 0, high = gone.size();
            while (low < high) {
                const auto middle = (low + high) / 2;
                if (gone[middle] - middle <= index) low = middle + 1; else high = middle;
            }
            return index + std::uint32_t(low);
        }
        default: return std::nullopt;
        }
    };
    selection_.renumber(edit.id, now);
    if (play_) return; // Hiding is of the edited scene, which a run leaves alone.
    // Undoing an addition takes indices away too, which later placements get. That is another numbering than the file's only
    // when the file has some of them, so when they were saved.
    const auto saved_size = [&]() -> std::size_t {
        const auto found = unsaved_.find(edit.id); // One that is not here is as it was saved.
        if (found == unsaved_.end() || !found->second || !found->second->components.instances) return 0;
        return found->second->components.instances->placements.size();
    };
    if (edit.kind != Kind::Added || (!forward && edit.first < saved_size())) filed_instances_.renumbered.insert(edit.id);
    auto &all = view_state_.hidden_instances;
    std::set<std::uint32_t> next, gone;
    if (const auto found = all.find(edit.id); found != all.end())
        for (const auto index : found->second) {
            if (const auto at = now(index)) next.insert(*at);
            else gone.insert(index);
        }
    // Those that come back are hidden again if they were.
    if (const auto back = edit.hidden.find(edit.id); back != edit.hidden.end()) next.insert(back->second.begin(), back->second.end());
    edit.hidden.clear();
    if (!gone.empty()) edit.hidden[edit.id] = std::move(gone);
    const auto was = all.find(edit.id);
    if (was == all.end() ? next.empty() : was->second == next) return;
    if (next.empty()) all.erase(edit.id); else all[edit.id] = std::move(next);
    ++hides_revision_;
}
void EditorSession::follow_batch(std::vector<InstanceEdit> edits, std::uint64_t recorded_before) {
    if (edits.empty()) return;
    for (auto &edit : edits) follow_instances(edit, true);
    if (play_) {
        // An addition moves no index; what it added goes with the run.
        for (const auto &edit : edits) if (edit.kind != InstanceEdit::Kind::Added) play_renumbered_.insert(edit.id);
        return;
    }
    if (bus_.in_transaction()) std::ranges::move(edits, std::back_inserter(transaction_instances_));
    else if (bus_.recorded() != recorded_before) undo_steps_.back().instances = std::move(edits);
}
void EditorSession::leave_play_instances() {
    ++hides_revision_; // Another scene is shown.
    const auto sets = selection_.instances();
    for (const auto &entry : sets)
        if (!run_numbers_as_scene(entry.first)) selection_.renumber(entry.first, [](std::uint32_t) { return std::optional<std::uint32_t>(); });
    play_renumbered_.clear();
    reconciled_ = {~std::uint64_t{0}, ~std::uint64_t{0}}; // The next scene may have the same revision: look at it all the same.
}
template<class Session, class Visit> void EditorSession::visit_own_instance_edits(Session &session, Visit visit) {
    // Back from now, and forward from now, each until another scene was put in place of this one.
    const auto until_scene = [&](auto &&edits) {
        for (auto &edit : edits) {
            if (edit.kind == InstanceEdit::Kind::Scene) return false;
            visit(edit);
        }
        return true;
    };
    bool own = until_scene(std::views::reverse(session.transaction_instances_));
    for (auto step = session.undo_steps_.rbegin(); own && step != session.undo_steps_.rend(); ++step) own = until_scene(std::views::reverse(step->instances));
    own = true;
    for (auto step = session.redo_steps_.rbegin(); own && step != session.redo_steps_.rend(); ++step) own = until_scene(step->instances);
}
bool EditorSession::anything_hidden() const {
    bool some = !view_state_.hidden.empty() || !view_state_.hidden_instances.empty();
    if (!some) visit_own_instance_edits(*this, [&](const InstanceEdit &edit) { some |= !edit.hidden.empty(); });
    return some;
}
void EditorSession::update_instance_marks() {
    const std::tuple now(scene().structure_revision(), selection_.changes(), hides_revision_, view_flags.outlines);
    if (now == instance_marks_of_) return;
    instance_marks_of_ = now;
    if (instance_marks_.empty() && selection_.instances().empty() && view_state_.hidden_instances.empty()) return;
    std::unordered_map<EntityId, std::shared_ptr<const renderer::InstanceMarks>> next;
    const auto mark = [&](EntityId id) {
        if (next.contains(id)) return;
        const auto entity = scene().view(id);
        const auto *set = entity ? entity->get<InstancesComponent>() : nullptr;
        if (!set) return;
        const auto size = set->placements.size();
        renderer::InstanceMarks marks;
        if (const auto *hidden = play_ ? nullptr : hidden_instances(id)) marks.hidden.assign(hidden->begin(), hidden->lower_bound(std::uint32_t(size)));
        if (const auto *selected = view_flags.outlines ? selection_.instances(id) : nullptr) {
            marks.selected = *selected;
            std::ranges::sort(marks.selected);
            if (id == selection_.primary()) marks.primary = selected->back();
        }
        if (marks == renderer::InstanceMarks{}) return;
        const auto was = instance_marks_.find(id);
        next[id] = was != instance_marks_.end() && *was->second == marks ? was->second : std::make_shared<const renderer::InstanceMarks>(std::move(marks));
    };
    for (const auto &entry : selection_.instances()) mark(entry.first);
    for (const auto &entry : view_state_.hidden_instances) mark(entry.first);
    instance_marks_ = std::move(next);
}
const EditorSession::PlacedTiles &EditorSession::placed_tiles(const renderer::RenderObject &object) const {
    const auto &wanted = object.instances->placements;
    std::array<double, 3> center{}, half{0.5, 0.5, 0.5};
    if (const auto data = content_.resources().find(object.mesh)) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            center[axis] = (double(data->bounds.min[axis]) + data->bounds.max[axis]) / 2;
            half[axis] = (double(data->bounds.max[axis]) - data->bounds.min[axis]) / 2;
        }
    } else if (object.mesh == renderer::builtin_plane) half[1] = 0;
    // Those of sets that are gone go when a new one comes.
    if (!placed_tiles_.contains(object.entity)) std::erase_if(placed_tiles_, [this](const auto &entry) { return !scene().contains(entry.first); });
    auto &placed = placed_tiles_[object.entity];
    if (placed.mesh == object.mesh && placed.center == center && placed.half == half && !placed.tiles.tiles.empty()) {
        std::vector<std::uint32_t> changed;
        if (wanted.changes_since(placed.placements, changed)) {
            placed.moved += changed.size();
            if (placed.moved <= std::max<std::size_t>(wanted.size() / 4, 64)) {
                // The tiles stay, their boxes grow around what moved.
                for (const auto index : changed) {
                    const auto place = placed.tiles.place[index];
                    const auto box = renderer::placed_box(wanted[index], center, half);
                    placed.tiles.boxes[place] = box;
                    const auto tile = std::ranges::find_if(placed.tiles.tiles, [&](const renderer::InstanceTile &t) { return place >= t.first && place < t.first + t.count; });
                    tile->box = renderer::box_around(tile->box, box);
                }
                placed.placements = wanted;
                return placed;
            }
        }
    }
    placed = {object.mesh, wanted, center, half, renderer::tile_instances(wanted, center, half), 0};
    return placed;
}
void EditorSession::select_instance(EntityId id, std::uint32_t index) { click({id, index}, false); }
void EditorSession::click(const Picked &picked, bool toggle) {
    const auto entity = scene().view(picked.entity);
    if (!entity) {
        if (!toggle) selection_.clear(); // A Ctrl+click beside everything keeps what is selected.
        return;
    }
    const auto *set = entity->get<InstancesComponent>();
    if (picked.instance && set && *picked.instance < set->placements.size()) {
        const auto index = *picked.instance;
        if (toggle) selection_.toggle_instance(picked.entity, index);
        else selection_.set_instances(picked.entity, std::span(&index, 1));
    } else if (toggle) selection_.toggle(picked.entity);
    else selection_.set(picked.entity);
}
std::vector<std::pair<EntityId, std::vector<std::uint32_t>>> EditorSession::selected_instances() const {
    std::vector<std::pair<EntityId, std::vector<std::uint32_t>>> all;
    for (const auto id : selection_.items()) {
        const auto *indices = selection_.instances(id);
        if (!indices) continue;
        bool covered = false;
        for (EntityId p = scene().parent_of(id).value_or(0); p && !covered; p = scene().parent_of(p).value_or(0)) covered = selection_.wholly(p);
        if (!covered) all.emplace_back(id, *indices);
    }
    return all;
}
std::vector<EditorSession::SelectedPlacement> EditorSession::selected_placements(std::span<const EntityId> sets) const {
    std::vector<SelectedPlacement> all;
    for (const auto id : sets) {
        const auto *indices = selection_.instances(id);
        const auto entity = indices ? scene().view(id) : std::nullopt;
        const auto *set = entity ? entity->get<InstancesComponent>() : nullptr;
        if (!set) continue;
        for (const auto index : *indices) if (index < set->placements.size()) all.push_back({id, index, set->placements[index]});
    }
    return all;
}
std::vector<commands::Command> merge_instance_edits(std::vector<commands::Command> edits) {
    std::vector<commands::Command> merged;
    for (auto &edit : edits) {
        auto *next = std::get_if<commands::SetInstanceTransforms>(&edit);
        auto *last = merged.empty() ? nullptr : std::get_if<commands::SetInstanceTransforms>(&merged.back());
        if (!next || !last || last->id != next->id) { merged.push_back(std::move(edit)); continue; }
        last->indices.insert(last->indices.end(), next->indices.begin(), next->indices.end());
        last->transforms.insert(last->transforms.end(), next->transforms.begin(), next->transforms.end());
    }
    return merged;
}
std::optional<WorldTransform> EditorSession::instance_world(EntityId id, std::uint32_t index) const {
    const auto entity = scene().view(id);
    const auto *set = entity ? entity->get<InstancesComponent>() : nullptr;
    const auto world = drawn_world(id);
    if (!set || !world || index >= set->placements.size()) return std::nullopt;
    return copy(glm::make_mat4(world->matrix.data()) * matrix_of(set->placements[index]));
}
std::optional<WorldTransform> EditorSession::selection_world() const {
    const auto id = selection_.primary();
    if (!id) return std::nullopt;
    const auto index = selection_.primary_instance();
    return index ? instance_world(id, *index) : drawn_world(id);
}
const std::set<std::uint32_t> *EditorSession::hidden_instances(EntityId id) const {
    const auto found = view_state_.hidden_instances.find(id);
    return found == view_state_.hidden_instances.end() ? nullptr : &found->second;
}
void EditorSession::unhide_instances(EntityId id) {
    view_state_.hidden_instances.erase(id);
    filed_instances_.hidden.erase(id);
    visit_own_instance_edits(*this, [&](InstanceEdit &edit) { edit.hidden.erase(id); });
    ++hides_revision_;
    store_view_state();
}
void EditorSession::sync_history() {
    if (bus_.recorded() == bus_recorded_) return;
    bus_recorded_ = bus_.recorded();
    undo_steps_.push_back({std::string(bus_.latest_name()), std::nullopt, std::nullopt, true});
    undo_steps_.back().document = std::exchange(pending_document_, std::nullopt);
    redo_steps_.clear();
    // The bus forgets its oldest step past its limit, so its name has to go too.
    auto scene_steps = std::size_t(std::ranges::count_if(undo_steps_, [](const HistoryStep &step) { return step.scene; }));
    for (auto it = undo_steps_.begin(); it != undo_steps_.end() && scene_steps > bus_.undo_size();)
        if (it->scene) {
            warn_undo_drop("scene changes", bus_.history_limit(), it->name);
            it = undo_steps_.erase(it);
            --scene_steps;
        } else ++it;
}
void EditorSession::warn_undo_drop(std::string_view kind, std::size_t limit, const std::string &name) {
    // Said once per kind, so the user knows Undo no longer goes back that far (Milestone 12, fix F5); the rest go quietly.
    if (undo_drop_warned_.contains(kind)) return;
    undo_drop_warned_.emplace(kind);
    warnings_.push_back("Undo History keeps the newest " + std::to_string(limit) + " " + std::string(kind) + ": \"" + name +
                        "\" can no longer be undone, and each older change drops out the same way from now on");
}
void EditorSession::cap_asset_steps(std::string_view kind, bool (*has)(const HistoryStep &)) {
    constexpr std::size_t limit = 128;
    if (std::size_t(std::ranges::count_if(undo_steps_, has)) <= limit) return;
    const auto oldest = std::ranges::find_if(undo_steps_, has);
    warn_undo_drop(kind, limit, oldest->name);
    undo_steps_.erase(oldest);
}
void EditorSession::collect_play_warnings() {
    if (!play_) return;
    const auto &warnings = play_->warnings();
    for (; play_warnings_seen_ < warnings.size(); ++play_warnings_seen_) warnings_.push_back("Game: " + warnings[play_warnings_seen_]);
}
std::vector<std::string> EditorSession::take_warnings() {
    collect_play_warnings();
    return std::exchange(warnings_, {});
}
Result<void> EditorSession::begin_transaction(std::string name) {
    if (auto free = not_stopped(); !free) return free;
    if (transaction_depth_++ == 0 && !play_) {
        transaction_cancelled_ = false;
        transaction_name_ = name;
        transaction_folders_.reset();
        transaction_instances_.clear();
        if (auto begun = bus_.begin_transaction(std::move(name)); !begun) { --transaction_depth_; return begun; }
    }
    return {};
}
Result<void> EditorSession::end_transaction() {
    if (!transaction_depth_) return fail(ErrorCode::InvalidState, "No transaction is open");
    if (--transaction_depth_ || !bus_.in_transaction()) return {};
    const auto folders_before = std::exchange(transaction_folders_, std::nullopt);
    auto instances = std::exchange(transaction_instances_, {});
    if (std::exchange(transaction_cancelled_, false)) {
        auto restored = bus_.abort_transaction(context_);
        if (restored) for (auto it = instances.rbegin(); it != instances.rend(); ++it) follow_instances(*it, false);
        if (auto document = std::exchange(pending_document_, std::nullopt)) { document_ = document->before; filed_instances_ = std::move(document->filed); }
        if (folders_before) { set_folders(*folders_before); store_view_state(); }
        reconcile();
        if (!restored) return restored.error();
        return {};
    }
    const auto recorded = bus_.recorded();
    auto ended = bus_.end_transaction();
    sync_history();
    if (bus_.recorded() != recorded) undo_steps_.back().instances = std::move(instances);
    pending_document_.reset(); // Filed with the step just recorded, or there was none.
    reconcile();
    if (folders_before && *folders_before != view_state_.folders) {
        // Filed with the scene's step when there is one, so one undo restores both.
        if (bus_.recorded() != recorded) undo_steps_.back().folders = FolderEdit{*folders_before, view_state_.folders};
        else {
            undo_steps_.push_back({transaction_name_, std::nullopt, FolderEdit{*folders_before, view_state_.folders}, false});
            redo_steps_.clear();
            bus_.discard_redo();
        }
        store_view_state();
    }
    return ended;
}
std::vector<std::string> EditorSession::history_names() const {
    std::vector<std::string> names;
    for (const auto &step : undo_steps_) names.push_back(step.name);
    for (auto it = redo_steps_.rbegin(); it != redo_steps_.rend(); ++it) names.push_back(it->name);
    return names;
}
Result<void> EditorSession::jump_history(std::size_t position) {
    if (position > undo_steps_.size() + redo_steps_.size()) return fail(ErrorCode::InvalidArgument, "No such point in the history");
    while (undo_steps_.size() > position) if (auto r = undo(); !r) return r.error();
    while (undo_steps_.size() < position) if (auto r = redo(); !r) return r.error();
    return {};
}
Result<void> EditorSession::editing_only(const char *action) const {
    if (auto free = not_stopped(); !free) return free;
    if (play_) return fail(ErrorCode::InvalidState, std::string(action) + " is unavailable in Play mode; press Stop first");
    return {};
}
Result<commands::Receipt> EditorSession::execute(commands::Command cmd, std::string_view label) {
    if (auto free = not_stopped(); !free) return free.error();
    if (play_) {
        if (std::holds_alternative<commands::ReplaceScene>(cmd))
            return fail(ErrorCode::InvalidState, "Replacing the scene is unavailable in Play mode; press Stop first");
        auto edits = instance_edits({&cmd, 1});
        auto result = play_->bus().execute(context_, play_->bus().revision(), std::move(cmd));
        if (result) follow_batch(std::move(edits), 0);
        reconcile();
        return result;
    }
    auto edits = instance_edits({&cmd, 1});
    const auto recorded = bus_.recorded();
    auto result = bus_.execute(context_, bus_.revision(), std::move(cmd), label);
    sync_history();
    if (result) follow_batch(std::move(edits), recorded);
    reconcile();
    return result;
}
Result<commands::Receipt> EditorSession::execute(std::span<const commands::Command> batch, std::string_view label) {
    if (auto free = not_stopped(); !free) return free.error();
    if (play_) {
        if (std::ranges::any_of(batch, [](const commands::Command &c) { return std::holds_alternative<commands::ReplaceScene>(c); }))
            return fail(ErrorCode::InvalidState, "Replacing the scene is unavailable in Play mode; press Stop first");
        auto edits = instance_edits(batch);
        auto result = play_->bus().execute(context_, play_->bus().revision(), batch);
        if (result) follow_batch(std::move(edits), 0);
        reconcile();
        return result;
    }
    auto edits = instance_edits(batch);
    const auto recorded = bus_.recorded();
    auto result = bus_.execute(context_, bus_.revision(), batch, label);
    sync_history();
    if (result) follow_batch(std::move(edits), recorded);
    reconcile();
    return result;
}
Result<commands::Receipt> EditorSession::create(std::string name, EntityId parent, Components components) {
    Transform t; t.position.y = 0.5;
    const auto label = "Create " + name;
    auto r = execute(commands::CreateEntity{std::move(name), t, parent, 0, std::move(components)}, label);
    if (r) selection_.set(r.value().created.front());
    return r;
}
Result<commands::Receipt> EditorSession::undo() {
    if (auto allowed = editing_only("Undo"); !allowed) return allowed.error();
    if (in_transaction()) return fail(ErrorCode::InvalidState, "Finish the drag before undoing");
    if (undo_steps_.empty()) return fail(ErrorCode::InvalidState, "History is empty");
    auto &step = undo_steps_.back();
    commands::Receipt receipt{bus_.revision(), {}, 0};
    if (step.scene) {
        auto r = bus_.undo(context_, bus_.revision());
        if (r) for (auto it = step.instances.rbegin(); it != step.instances.rend(); ++it) follow_instances(*it, false);
        reconcile();
        if (!r) return r;
        receipt = r.value();
    }
    if (step.material) {
        if (auto saved = content_.database()->save_material(step.material->id, step.material->before); !saved) return saved.error();
        forget_materials();
    }
    if (step.effect) {
        if (auto saved = content_.database()->save_effect(step.effect->id, step.effect->before); !saved) return saved.error();
        effect_drafts_.erase(step.effect->id);
    }
    if (step.events)
        if (auto saved = content_.database()->set_clip_events(step.events->id, step.events->before); !saved) return saved.error();
    if (step.object)
        if (auto saved = apply_object_edit(*step.object, false); !saved) {
            // It would be in the way of every older step for good.
            if (saved.error().code == ErrorCode::Conflict) undo_steps_.pop_back();
            return saved.error();
        }
    if (step.folders) { set_folders(step.folders->before); store_view_state(); }
    if (step.document) { document_ = step.document->before; std::swap(filed_instances_, step.document->filed); }
    redo_steps_.push_back(std::move(step));
    undo_steps_.pop_back();
    return receipt;
}
Result<commands::Receipt> EditorSession::redo() {
    if (auto allowed = editing_only("Redo"); !allowed) return allowed.error();
    if (in_transaction()) return fail(ErrorCode::InvalidState, "Finish the drag before redoing");
    if (redo_steps_.empty()) return fail(ErrorCode::InvalidState, "History is empty");
    auto &step = redo_steps_.back();
    commands::Receipt receipt{bus_.revision(), {}, 0};
    if (step.scene) {
        auto r = bus_.redo(context_, bus_.revision());
        if (r) for (auto &edit : step.instances) follow_instances(edit, true);
        reconcile();
        if (!r) return r;
        receipt = r.value();
    }
    if (step.material) {
        if (auto saved = content_.database()->save_material(step.material->id, step.material->after); !saved) return saved.error();
        forget_materials();
    }
    if (step.effect) {
        if (auto saved = content_.database()->save_effect(step.effect->id, step.effect->after); !saved) return saved.error();
        effect_drafts_.erase(step.effect->id);
    }
    if (step.events)
        if (auto saved = content_.database()->set_clip_events(step.events->id, step.events->after); !saved) return saved.error();
    if (step.object)
        if (auto saved = apply_object_edit(*step.object, true); !saved) {
            if (saved.error().code == ErrorCode::Conflict) redo_steps_.pop_back();
            return saved.error();
        }
    if (step.folders) { set_folders(step.folders->after); store_view_state(); }
    if (step.document) { document_ = step.document->after; std::swap(filed_instances_, step.document->filed); }
    undo_steps_.push_back(std::move(step));
    redo_steps_.pop_back();
    return receipt;
}
Result<void> EditorSession::new_scene() {
    if (auto allowed = editing_only("New Scene"); !allowed) return allowed;
    // next_id is kept by ReplaceScene, so stable IDs are never recycled within a session.
    pending_document_ = DocumentEdit{document_, {}, filed_instances_};
    auto r = execute(commands::ReplaceScene{SceneSnapshot{}}, "New Scene");
    if (!in_transaction()) pending_document_.reset(); // Filed with the step, or nothing was recorded.
    if (!r) { pending_document_.reset(); return r.error(); }
    selection_.clear();
    poses_.clear();
    mark_clean();
    document_.clear();
    view_state_ = {};
    filed_instances_ = {};
    ++folders_revision_;
    ++hides_revision_;
    return {};
}
// Kept up by every change the bus commits, so dirty() compares nothing: `unsaved_` holds, for each entity that is not as
// it was saved, how it was saved. An entity put back as it was, by moving it or by undo, leaves it again.
void EditorSession::note_change(EntityId id, const EntityRecord *before, const EntityRecord *after) {
    auto it = unsaved_.find(id);
    // Its first change since the save: as it was before the change is as it was saved.
    if (it == unsaved_.end()) it = unsaved_.emplace(id, before ? std::optional<EntityRecord>(*before) : std::nullopt).first;
    const auto &saved = it->second;
    if (after ? saved && *saved == *after : !saved) unsaved_.erase(it);
}
void EditorSession::move_document(const std::filesystem::path &path) {
    if (last_run_ && last_run_->document == document_) last_run_->document = path;
    document_ = path;
}
bool EditorSession::dirty() const { return !unsaved_.empty(); }
void EditorSession::mark_clean() { unsaved_.clear(); }
void EditorSession::set_folders(EditorFolders folders) {
    view_state_.folders = std::move(folders);
    ++folders_revision_;
}
const EditorSession::ShownLists &EditorSession::shown_lists() const {
    const auto &shown = scene();
    if (shown_.structure == shown.structure_revision()) return shown_;
    shown_ = {};
    shown_.structure = shown.structure_revision();
    shown.for_each([&](const EntityView &e) {
        if (e.get<LightComponent>() || e.get<CameraComponent>()) shown_.markers.push_back(e.id());
        if (std::ranges::any_of(e.behaviors(), [](const BehaviorComponent &b) { return b.type == "horde_spawner"; })) shown_.spawners.push_back(e.id());
        if (e.get<RagdollComponent>()) shown_.ragdolls.push_back(e.id());
        if (!shown_.environment && e.get<EnvironmentComponent>()) shown_.environment = e.id();
    });
    return shown_;
}
physics::DebugGeometry EditorSession::collider_lines(bool all, const Vec3 &eye) const {
    const auto &selected = selection_.items();
    if (!all && selected.empty()) return {};
    physics::DebugGeometryOptions options;
    options.detailed = selected;
    options.all_up_to = max_outlined_colliders;
    options.eye = {float(eye.x), float(eye.y), float(eye.z)};
    options.near_distance = outline_distance;
    if (!all) {
        options.only = selected;
        options.model_shapes_only = true;
    }
    return physics_bridge().debug_geometry(options);
}
const std::vector<EntityRecord> &EditorSession::frame_records() {
    const auto revision = scene().structure_revision();
    if (frame_records_revision_ != revision) {
        frame_records_ = scene().snapshot().entities;
        frame_records_revision_ = revision;
    }
    return frame_records_;
}
Result<void> EditorSession::reset_history() {
    if (auto allowed = editing_only("Clearing the history"); !allowed) return allowed;
    if (in_transaction()) return fail(ErrorCode::InvalidState, "Finish the drag before clearing the history");
    if (auto cleared = bus_.clear_history(); !cleared) return cleared;
    undo_steps_.clear();
    redo_steps_.clear();
    pending_document_.reset();
    bus_recorded_ = bus_.recorded();
    undo_drop_warned_.clear();
    return {};
}
std::filesystem::path EditorSession::startup_scene_file(const std::filesystem::path &scene, bool use_project_start, std::optional<Error> *why_not) const {
    if (!scene.empty()) return scene;
    if (!use_project_start || project_.empty()) return {};
    const auto settings = runtime::read_project_settings(project_);
    if (!settings) {
        // No Game.project is the usual case for a scratch folder: the cube, and nothing to say.
        if (why_not && settings.error().code != ErrorCode::NotFound)
            *why_not = Error{settings.error().code, "The project's " + std::string(runtime::project_file_name) + " cannot be read, so its start scene was not opened: " + settings.error().message};
        return {};
    }
    if (settings.value().start_scene.empty()) return {};
    const auto start = project_scene_path(settings.value().start_scene);
    std::error_code ec;
    if (std::filesystem::is_regular_file(start, ec)) return start;
    if (why_not)
        *why_not = Error{ErrorCode::NotFound, "The start scene " + settings.value().start_scene + " that " + std::string(runtime::project_file_name) + " names is not there: " + start.generic_string()};
    return {};
}
EditorSession::StartupScene EditorSession::open_startup_scene(const std::filesystem::path &scene, bool use_project_start, bool starter_cube) {
    StartupScene opened;
    // A --scene without --project opens the project it was saved in first, as File > Open does. If that project refuses
    // (a newer engine's, say), the scene is not loaded under the wrong project: the cube instead, and why.
    bool load_it = true;
    if (!scene.empty() && !use_project_start) {
        const auto own = project_of(scene);
        std::error_code ec;
        if (!own.empty() && !std::filesystem::equivalent(own, project_, ec)) {
            if (auto switched = open_project(own); !switched) {
                opened.problem = Error{switched.error().code, "The project of " + scene.generic_string() + " cannot be opened, so the scene was not: " + switched.error().message};
                load_it = false;
            } else
                opened.project = own;
        }
    }
    if (const auto file = load_it ? startup_scene_file(scene, use_project_start, &opened.problem) : std::filesystem::path{}; !file.empty()) {
        if (auto loaded = load(file); !loaded) opened.problem = loaded.error();
        else {
            opened.scene = file;
            if (auto reset = reset_history(); !reset) opened.problem = reset.error();
            return opened;
        }
    }
    if (!starter_cube || !document_.empty()) return opened;
    if (auto created = create("Cube"); !created) {
        if (!opened.problem) opened.problem = created.error();
        return opened;
    }
    mark_clean(); // The starter cube is not a user change.
    opened.cube = selection();
    return opened;
}
Result<void> EditorSession::save(const std::filesystem::path &path) {
    if (auto allowed = editing_only("Save"); !allowed) return allowed;
    if (path.empty()) return fail(ErrorCode::InvalidArgument, "Choose a scene filename");
    auto temp = path; temp += ".tmp";
    std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
    if (!stream) return fail(ErrorCode::InvalidState, "Cannot open temporary scene file");
    auto written = write_scene(stream, scene_.snapshot());
    stream.flush();
    const bool good = static_cast<bool>(stream);
    stream.close();
    if (!written || !good) {
        std::error_code ignored;
        std::filesystem::remove(temp, ignored);
        // A scene too big to be opened again is refused by write_scene: say why, not only that it failed.
        if (!written) return fail(written.error().code, written.error().message + "; the scene file was not changed");
        return fail(ErrorCode::InvalidState, "Scene write failed; original preserved");
    }
#ifdef _WIN32
    if (!MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return fail(ErrorCode::InvalidState, "Cannot replace scene file; original preserved");
#else
    std::error_code ec; std::filesystem::rename(temp, path, ec);
    if (ec) return fail(ErrorCode::InvalidState, ec.message());
#endif
    // Only once the file is there: a save that failed leaves the scene named as it was (Milestone 12, fix F3).
    move_document(path);
    mark_clean();
    filed_instances_.renumbered.clear(); // The file numbers every set as it is now.
    filed_instances_.all_renumbered = false;
    store_view_state();
    return {};
}
namespace {
// A scene file read_scene would refuse for its size, refused from the size alone without reading it all first (that
// took 6 s for a 256 MiB file, with the editor waiting), in read_scene's words.
Result<SceneSnapshot> read_scene_file(std::istream &stream, const std::filesystem::path &path) {
    std::error_code ec;
    if (const auto size = std::filesystem::file_size(path, ec); !ec && size > max_scene_file_bytes)
        return fail(ErrorCode::ParseError, "The scene file is over " + std::to_string(max_scene_file_bytes >> 20) +
                                               " MiB, the most a scene file can have; it was not read");
    return read_scene(stream);
}
} // namespace
Result<void> EditorSession::load(const std::filesystem::path &path) {
    if (auto allowed = editing_only("Load"); !allowed) return allowed;
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return fail(ErrorCode::NotFound, "Cannot open scene file");
    auto snapshot = read_scene_file(stream, path);
    if (!snapshot) return snapshot.error();
    pending_document_ = DocumentEdit{document_, path, filed_instances_};
    auto r = execute(commands::ReplaceScene{std::move(snapshot.value())}, "Load Scene");
    if (!in_transaction()) pending_document_.reset(); // Filed with the step, or nothing was recorded.
    if (!r) { pending_document_.reset(); return r.error(); }
    selection_.clear();
    poses_.clear();
    mark_clean();
    document_ = path;
    load_view_state();
    return {};
}
Result<Transform> EditorSession::local_from_world(EntityId parent, const WorldTransform &world, const std::string *bone) const {
    auto local = glm::make_mat4(world.matrix.data());
    if (parent) {
        // The frame the entity's transform is relative to, as drawn: its parent's, then the joint it is attached to.
        auto frame = glm::make_mat4(drawn_world(parent)->matrix.data());
        if (bone)
            if (const auto joint = view().joint_model(parent, *bone)) frame *= glm::dmat4(glm::make_mat4(joint->data()));
        local = glm::inverse(frame) * local;
    }
    return transform_of(local);
}
namespace {
Result<Transform> transform_of(const glm::dmat4 &local) {
    glm::dvec3 scale, position, skew;
    glm::dvec4 perspective;
    glm::dquat rotation;
    if (!glm::decompose(local, scale, rotation, position, skew, perspective))
        return fail(ErrorCode::InvalidArgument, "Cannot decompose world transform");
    const auto recomposed = glm::translate(glm::dmat4(1), position) * glm::mat4_cast(rotation) * glm::scale(glm::dmat4(1), scale);
    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r)
        if (!std::isfinite(local[c][r]) || std::abs(local[c][r] - recomposed[c][r]) > 1e-5 * std::max(1.0, std::abs(local[c][r])))
            return fail(ErrorCode::InvalidArgument, "World edit introduces shear; use local inspector or uniform parent scale");
    return Transform{{position.x, position.y, position.z}, {rotation.x, rotation.y, rotation.z, rotation.w}, {scale.x, scale.y, scale.z}};
}
}
Result<void> EditorSession::set_world(EntityId id, const WorldTransform &world) {
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    auto t = local_from_world(record->parent, world, record->components.attach ? &record->components.attach->bone : nullptr);
    if (!t) return t.error();
    auto result = execute(commands::SetTransform{id, t.value()});
    if (!result) return result.error();
    return {};
}
Result<commands::Receipt> EditorSession::reparent(EntityId id, EntityId parent) {
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    if (parent && !scene().inspect(parent)) return fail(ErrorCode::NotFound, "New parent no longer exists");
    for (EntityId ancestor = parent; ancestor; ancestor = scene().inspect(ancestor)->parent)
        if (ancestor == id) return fail(ErrorCode::Cycle, "Cannot parent an entity under itself or one of its descendants");
    auto local = local_from_world(parent, *drawn_world(id), record->components.attach ? &record->components.attach->bone : nullptr);
    if (!local) return fail(ErrorCode::InvalidArgument, "Cannot keep the world transform under that parent: " + local.error().message);
    const commands::Command batch[] = {commands::SetParent{id, parent}, commands::SetTransform{id, local.value()}};
    return execute(std::span<const commands::Command>(batch), parent ? "Reparent " + record->name : "Move " + record->name + " to Root");
}
Result<commands::Receipt> EditorSession::duplicate(EntityId id) {
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    // "<name> (copy)", trimmed to the 256-byte name limit without splitting a UTF-8 sequence.
    constexpr std::string_view suffix = " (copy)";
    auto name = record->name;
    if (name.size() + suffix.size() > 256) {
        name.resize(256 - suffix.size());
        while (!name.empty() && (static_cast<unsigned char>(name.back()) & 0xC0) == 0x80) name.pop_back();
        if (!name.empty() && static_cast<unsigned char>(name.back()) >= 0xC0) name.pop_back();
    }
    auto result = execute(commands::DuplicateEntity{id, name + std::string(suffix)}, "Duplicate " + record->name);
    if (result) selection_.set(result.value().created.front());
    return result;
}
namespace {
std::string many(std::string_view verb, std::size_t count, const std::string &single) {
    return std::string(verb) + ' ' + (count == 1 ? single : std::to_string(count) + " Entities");
}
}
std::string EditorSession::selection_step(std::string_view verb) const {
    const auto roots = selection_roots();
    const auto placed = selected_instances();
    if (placed.empty()) return roots.empty() ? std::string(verb) : many(verb, roots.size(), scene().inspect(roots.front())->name);
    std::size_t count = 0;
    for (const auto &set : placed) count += set.second.size();
    if (!roots.empty()) return std::string(verb) + ' ' + std::to_string(count + roots.size()) + " Objects";
    const auto what = std::string(verb) + (count == 1 ? " Instance" : ' ' + std::to_string(count) + " Instances");
    return placed.size() == 1 ? what + " of " + scene().inspect(placed.front().first)->name : what;
}
Result<void> EditorSession::duplicate_selection() {
    const auto roots = selection_roots();
    const auto placed = selected_instances();
    if (roots.empty() && placed.empty()) return fail(ErrorCode::InvalidState, "Nothing is selected");
    ScopedTransaction transaction(*this, selection_step("Duplicate"));
    std::vector<EntityId> copies, made_under;
    for (const auto id : roots) {
        auto copied = duplicate(id);
        if (!copied) { transaction.cancel(); return copied.error(); }
        copies.push_back(copied.value().created.front());
        made_under.insert(made_under.end(), copied.value().created.begin(), copied.value().created.end());
    }
    // Each copy's links follow the copies made with it; those to an object copied under another root still name the original.
    if (roots.size() > 1) {
        std::vector<EntityId> originals; // In the order of the copies: DuplicateEntity goes breadth first too.
        for (const auto root : roots) {
            auto at = originals.size();
            originals.push_back(root);
            for (; at < originals.size(); ++at)
                if (const auto *children = scene().children_of(originals[at])) originals.insert(originals.end(), children->begin(), children->end());
        }
        const auto interact_of = [&](EntityId id) { return scene().view(id)->get<InteractComponent>(); };
        std::map<std::string, std::string, std::less<>> keys;
        for (std::size_t i = 0; i < originals.size(); ++i)
            if (const auto *interact = interact_of(originals[i]); interact && !interact->key.empty()) keys.emplace(interact->key, interact_of(made_under[i])->key);
        for (const auto id : made_under) {
            const auto *interact = interact_of(id);
            if (!interact) continue;
            auto linked = *interact;
            for (auto &link : linked.links)
                if (const auto copy = keys.find(link.key); copy != keys.end()) link.key = copy->second;
            if (linked == *interact) continue;
            if (auto set = execute(commands::SetInteract{id, std::move(linked)}); !set) { transaction.cancel(); return set.error(); }
        }
    }
    // Copies of placements go at the end of their set, where they stand.
    std::vector<std::pair<EntityId, std::vector<std::uint32_t>>> added;
    for (const auto &[id, indices] : placed) {
        const auto entity = scene().view(id);
        const auto &placements = entity->get<InstancesComponent>()->placements;
        std::vector<Transform> transforms;
        for (const auto index : indices) transforms.push_back(placements[index]);
        std::vector<std::uint32_t> made(indices.size());
        std::iota(made.begin(), made.end(), std::uint32_t(placements.size()));
        if (auto copied = execute(commands::AddInstances{id, std::move(transforms)}); !copied) { transaction.cancel(); return copied.error(); }
        added.emplace_back(id, std::move(made));
    }
    selection_.set(std::span<const EntityId>(copies));
    for (const auto &[id, indices] : added) selection_.set_instances(id, indices, true);
    return {};
}
Result<void> EditorSession::delete_selection() {
    const auto roots = selection_roots();
    const auto placed = selected_instances();
    if (roots.empty() && placed.empty()) return fail(ErrorCode::InvalidState, "Nothing is selected");
    ScopedTransaction transaction(*this, selection_step("Delete"));
    // Many to a commit: the selection drops what went after each, which looks at all that is selected.
    std::vector<commands::Command> deletes;
    for (const auto &[id, indices] : placed) deletes.emplace_back(commands::RemoveInstances{id, indices});
    for (const auto id : roots) deletes.emplace_back(commands::DeleteEntity{id});
    for (std::size_t at = 0; at < deletes.size(); at += commands::CommandBus::max_transaction) {
        const auto count = std::min(deletes.size() - at, commands::CommandBus::max_transaction);
        if (auto deleted = execute(std::span<const commands::Command>(deletes).subspan(at, count), "Delete Entity"); !deleted) { transaction.cancel(); return deleted.error(); }
    }
    return {};
}
// ---- Between an instance set and entities ----
namespace {
// What stands for a set's collision on an entity with the same mesh.
std::vector<ColliderComponent> colliders_of(InstanceCollision collide, const MeshComponent &mesh, const std::optional<ColliderComponent> &model_box) {
    const auto collider = physics::instance_collider(collide, mesh, model_box);
    return collider ? std::vector{*collider} : std::vector<ColliderComponent>{};
}
}
Result<void> EditorSession::break_out_instances() {
    const auto placed = selected_instances();
    if (placed.empty()) return fail(ErrorCode::InvalidState, "No instance is selected");
    std::vector<commands::Command> batch;
    commands::CreateEntities made;
    for (const auto &[id, indices] : placed) {
        const auto record = *scene().inspect(id);
        const auto &set = *record.components.instances;
        Components components;
        components.mesh = record.components.mesh;
        components.attach = record.components.attach;
        components.colliders = colliders_of(set.collide, *record.components.mesh, model_collider(record.components.mesh->mesh_asset));
        const auto place = matrix_of(record.transform);
        for (const auto index : indices) {
            const auto local = transform_of(place * matrix_of(set.placements[index]));
            if (!local) return fail(ErrorCode::InvalidArgument, "Instance " + std::to_string(index) + " of " + record.name + " cannot be an entity: the set's scale shears it");
            made.entities.push_back({record.name, local.value(), record.parent, 0, components});
        }
        batch.emplace_back(commands::RemoveInstances{id, indices});
    }
    if (batch.size() >= commands::CommandBus::max_transaction) return fail(ErrorCode::InvalidArgument, "Instances of too many sets are selected");
    batch.insert(batch.begin(), std::move(made));
    const auto done = execute(std::span<const commands::Command>(batch), selection_step("Break Out"));
    if (!done) return done.error();
    selection_.set(std::span<const EntityId>(done.value().created));
    return {};
}
Result<EntityId> EditorSession::gather_into_set() {
    if (auto allowed = editing_only("Gathering entities into an instance set"); !allowed) return allowed.error();
    if (!selection_.instances().empty()) return fail(ErrorCode::InvalidState, "Select whole entities, not instances of a set");
    std::optional<EntityRecord> target;
    std::vector<EntityRecord> parts;
    for (const auto id : selection_.items()) {
        auto record = *scene().inspect(id);
        if (!record.components.instances) { parts.push_back(std::move(record)); continue; }
        if (target) return fail(ErrorCode::InvalidArgument, "Select at most one instance set to gather into");
        target = std::move(record);
    }
    if (parts.empty()) return fail(ErrorCode::InvalidState, "Select the entities to gather into an instance set");
    const auto &mesh = target ? target->components.mesh : parts.front().components.mesh;
    if (!mesh) return fail(ErrorCode::InvalidArgument, parts.front().name + " has no Mesh Renderer to place");
    const auto model_box = model_collider(mesh->mesh_asset);
    InstancesComponent set;
    if (target) set.collide = target->components.instances->collide;
    else
        for (const auto collide : {InstanceCollision::Mesh, InstanceCollision::Hull, InstanceCollision::Box, InstanceCollision::None})
            if (parts.front().components.colliders == colliders_of(collide, *mesh, model_box)) set.collide = collide;
    const auto colliders = colliders_of(set.collide, *mesh, model_box);
    const bool together = !target && std::ranges::all_of(parts, [&](const EntityRecord &e) { return e.parent == parts.front().parent; });
    const auto into = target ? glm::inverse(glm::make_mat4(drawn_world(target->id)->matrix.data())) : glm::dmat4(1);
    std::vector<Transform> placements;
    for (const auto &e : parts) {
        Components wanted;
        wanted.mesh = mesh;
        wanted.colliders = colliders;
        if (e.components.mesh != mesh) return fail(ErrorCode::InvalidArgument, e.name + " has another Mesh Renderer: one set draws one mesh with one look");
        if (const auto *kids = scene().children_of(e.id); kids && !kids->empty()) return fail(ErrorCode::InvalidArgument, e.name + " has children, which an instance cannot have");
        if (e.components != wanted) return fail(ErrorCode::InvalidArgument, e.name + " has components or colliders an instance would lose");
        if (together) { placements.push_back(e.transform); continue; }
        const auto local = transform_of(into * glm::make_mat4(drawn_world(e.id)->matrix.data()));
        if (!local) return fail(ErrorCode::InvalidArgument, e.name + " cannot stand as it does in the set: " + local.error().message);
        placements.push_back(local.value());
    }
    ScopedTransaction transaction(*this, "Gather " + std::to_string(parts.size()) + (parts.size() == 1 ? " Entity" : " Entities") + " into Instance Set");
    EntityId id = target ? target->id : 0;
    if (target) {
        if (auto added = execute(commands::AddInstances{id, std::move(placements)}); !added) { transaction.cancel(); return added.error(); }
    } else {
        Components components;
        components.mesh = mesh;
        set.placements = InstanceList(placements);
        components.instances = std::move(set);
        auto made = execute(commands::CreateEntity{parts.front().name, {}, together ? parts.front().parent : 0, 0, std::move(components)});
        if (!made) { transaction.cancel(); return made.error(); }
        id = made.value().created.front();
    }
    std::vector<commands::Command> deletes;
    for (const auto &e : parts) deletes.emplace_back(commands::DeleteEntity{e.id});
    for (std::size_t at = 0; at < deletes.size(); at += commands::CommandBus::max_transaction) {
        const auto count = std::min(deletes.size() - at, commands::CommandBus::max_transaction);
        if (auto deleted = execute(std::span<const commands::Command>(deletes).subspan(at, count), {}); !deleted) { transaction.cancel(); return deleted.error(); }
    }
    selection_.set(id);
    return id;
}
Result<void> EditorSession::begin_drag(std::string_view verb, bool duplicate) {
    if (dragging()) return fail(ErrorCode::InvalidState, "A drag is already in progress");
    if (selection_roots().empty() && selected_instances().empty()) return fail(ErrorCode::InvalidState, "Nothing is selected");
    const auto name = selection_step(verb);
    if (auto begun = begin_transaction(duplicate ? "Duplicate and " + name : name); !begun) return begun;
    if (duplicate) {
        if (auto copied = duplicate_selection(); !copied) { cancel_transaction(); (void)end_transaction(); return copied; }
    }
    for (const auto id : selection_roots()) drag_start_.push_back({id, {}, {*drawn_world(id)}});
    for (auto &[id, indices] : selected_instances()) {
        const auto set = glm::make_mat4(drawn_world(id)->matrix.data());
        const auto entity = scene().view(id);
        const auto &placements = entity->get<InstancesComponent>()->placements;
        DragStart start{id, std::move(indices), {}};
        for (const auto index : start.instances) start.starts.push_back(copy(set * matrix_of(placements[index])));
        drag_start_.push_back(std::move(start));
    }
    return {};
}
Result<void> EditorSession::update_drag(const WorldTransform &delta) {
    if (!dragging()) return fail(ErrorCode::InvalidState, "No drag is in progress");
    const auto change = glm::make_mat4(delta.matrix.data());
    std::vector<commands::Command> moves;
    // Worked out before anything is applied, so one entity that cannot follow leaves them all where they were.
    for (const auto &[id, instances, starts] : drag_start_) {
        const auto entity = scene().view(id);
        if (!entity) continue;
        if (!instances.empty()) {
            const auto from_world = glm::inverse(glm::make_mat4(drawn_world(id)->matrix.data()));
            commands::SetInstanceTransforms edit{id, instances, {}};
            for (const auto &start : starts) {
                auto local = transform_of(from_world * change * glm::make_mat4(start.matrix.data()));
                if (!local) return local.error();
                edit.transforms.push_back(local.value());
            }
            moves.emplace_back(std::move(edit));
            continue;
        }
        const auto &start = starts.front();
        const auto *attach = entity->get<AttachToBoneComponent>();
        auto local = local_from_world(entity->parent(), copy(change * glm::make_mat4(start.matrix.data())), attach ? &attach->bone : nullptr);
        if (!local) return local.error();
        moves.emplace_back(commands::SetTransform{id, local.value()});
    }
    for (std::size_t at = 0; at < moves.size(); at += commands::CommandBus::max_transaction) {
        const auto count = std::min(moves.size() - at, commands::CommandBus::max_transaction);
        if (auto moved = execute(std::span<const commands::Command>(moves).subspan(at, count), {}); !moved) return moved.error();
    }
    return {};
}
Result<void> EditorSession::end_drag() {
    if (!dragging()) return fail(ErrorCode::InvalidState, "No drag is in progress");
    drag_start_.clear();
    return end_transaction();
}
Result<void> EditorSession::cancel_drag() {
    if (!dragging()) return fail(ErrorCode::InvalidState, "No drag is in progress");
    // A runtime scene keeps no record to restore from, so it is put back by hand.
    if (play_) {
        WorldTransform unchanged;
        std::copy_n(glm::value_ptr(glm::dmat4(1)), 16, unchanged.matrix.begin());
        if (auto restored = update_drag(unchanged); !restored) return restored;
    }
    drag_start_.clear();
    cancel_transaction();
    return end_transaction();
}
std::set<EntityId> EditorSession::selection_subtrees() const {
    std::set<EntityId> whole;
    for (const auto id : selection_.items()) if (selection_.wholly(id)) whole.insert(id);
    return with_descendants(scene(), std::move(whole));
}
namespace {
// World-space box around a local box.
std::pair<glm::dvec3, glm::dvec3> world_box(const glm::dmat4 &m, const Vec3 &low, const Vec3 &high) {
    glm::dvec3 lo(std::numeric_limits<double>::max()), hi(std::numeric_limits<double>::lowest());
    for (int i = 0; i < 8; ++i) {
        const glm::dvec3 corner(m * glm::dvec4(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z, 1));
        lo = glm::min(lo, corner); hi = glm::max(hi, corner);
    }
    return {lo, hi};
}
}
std::optional<OrbitCamera> EditorSession::focus_goal() const {
    if (selection_.empty()) return std::nullopt;
    glm::dvec3 lo(std::numeric_limits<double>::max()), hi(std::numeric_limits<double>::lowest());
    bool boxed = false;
    for (const auto id : selection_.items()) {
        const auto w = drawn_world(id);
        if (!w) continue;
        const auto m = glm::make_mat4(w->matrix.data());
        if (const auto *indices = selection_.instances(id)) {
            const auto bounds = local_bounds(id);
            const auto entity = scene().view(id);
            const auto *set = entity ? entity->get<InstancesComponent>() : nullptr;
            for (const auto index : *indices) {
                if (!bounds || !set || index >= set->placements.size()) continue;
                const auto [low, high] = world_box(m * matrix_of(set->placements[index]), bounds->first, bounds->second);
                lo = glm::min(lo, low); hi = glm::max(hi, high);
                boxed = true;
            }
            continue;
        }
        if (const auto bounds = drawn_bounds(id)) {
            const auto [low, high] = world_box(m, bounds->first, bounds->second);
            lo = glm::min(lo, low); hi = glm::max(hi, high);
            boxed = true;
        } else { lo = glm::min(lo, glm::dvec3(m[3])); hi = glm::max(hi, glm::dvec3(m[3])); }
    }
    auto goal = camera;
    const auto center = (lo + hi) / 2.0;
    goal.target = {center.x, center.y, center.z};
    const double size = glm::length(hi - lo);
    // A marker with no size is framed as a unit cube would be.
    goal.distance = std::clamp(boxed || size > 0 ? 1.75 * size : 3.0, 0.2, 500.0);
    return goal;
}
std::optional<Vec3> EditorSession::selection_center() const {
    const auto goal = focus_goal();
    if (!goal) return std::nullopt;
    return goal->target;
}
EditorSession::RayHit EditorSession::cast_ray(const renderer::FrameSnapshot &frame, const Vec3 &from, const Vec3 &direction, double limit, const std::set<EntityId> &exclude, bool skip_selected) const {
    const glm::dvec4 a(from.x, from.y, from.z, 1), d(direction.x, direction.y, direction.z, 0);
    double nearest = limit;
    RayHit found;
    for (const auto &object : frame.objects) {
        // Debris and the like cannot be picked, and do not hide what is behind them.
        if (exclude.contains(object.entity) || object.entity >= renderer::runtime_object_base) continue;
        const auto inverse = glm::inverse(glm::make_mat4(object.world.matrix.data()));
        // The local ray is not normalized, so t stays a world-space distance along the ray.
        const glm::dvec3 origin(inverse * a), ray(inverse * d);
        // Models are tested by their bounding box.
        const auto data = content_.resources().find(object.mesh);
        if (object.instances) {
            // In the set's space: its tiles' boxes, then those of the placements in a tile that is hit, then the placement.
            const auto &placed = placed_tiles(object);
            const auto *except = skip_selected ? selection_.instances(object.entity) : nullptr;
            const auto *marks = object.instances->marks.get();
            const auto enters = [&](const renderer::InstanceBox &box) {
                const glm::dvec3 middle = vector(box.center), half = vector(box.half);
                return box_hit(middle - half, middle + half, origin, ray, nearest) >= 0;
            };
            for (const auto &tile : placed.tiles.tiles) {
                if (!enters(tile.box)) continue;
                for (auto at = tile.first; at < tile.first + tile.count; ++at) {
                    if (!enters(placed.tiles.boxes[at])) continue;
                    const auto index = placed.tiles.order[at];
                    if (marks && std::ranges::binary_search(marks->hidden, index)) continue;
                    if (except && std::ranges::find(*except, index) != except->end()) continue;
                    const auto to_mesh = glm::inverse(matrix_of(placed.placements[index]));
                    const glm::dvec3 o(to_mesh * glm::dvec4(origin, 1)), r(to_mesh * glm::dvec4(ray, 0));
                    const double t = data ? box_hit(vector(data->bounds.min), vector(data->bounds.max), o, r, nearest) : hit(object.mesh, o, r, nearest);
                    if (t >= 0 && t < nearest) { nearest = t; found = {object.entity, index, t}; }
                }
            }
            continue;
        }
        const auto box = data ? model_box(object, *data) : assets::Bounds{};
        const double t = data ? box_hit(vector(box.min), vector(box.max), origin, ray, nearest) : hit(object.mesh, origin, ray, nearest);
        if (t >= 0 && t < nearest) { nearest = t; found = {object.entity, std::nullopt, t}; }
    }
    return found;
}
std::optional<Vec3> EditorSession::ray_hit(const renderer::FrameSnapshot &frame, double x, double y) const {
    const auto inv = glm::inverse(glm::make_mat4(frame.camera.projection.matrix.data()) * glm::make_mat4(frame.camera.view.matrix.data()));
    auto a = inv * glm::dvec4(x, y, -1, 1), b = inv * glm::dvec4(x, y, 1, 1);
    a /= a.w; b /= b.w;
    const auto segment = glm::dvec3(b - a);
    const double length = glm::length(segment);
    const auto direction = segment / length;
    const auto found = cast_ray(frame, {a.x, a.y, a.z}, {direction.x, direction.y, direction.z}, length, {});
    if (found.entity) { const auto p = glm::dvec3(a) + direction * found.distance; return Vec3{p.x, p.y, p.z}; }
    if (direction.y >= -1e-9 || a.y <= 0) return std::nullopt;
    const auto p = glm::dvec3(a) + direction * (-a.y / direction.y);
    return Vec3{p.x, 0, p.z};
}
Result<void> EditorSession::snap_selection_to_floor(const renderer::FrameSnapshot &frame) {
    const auto roots = selection_roots();
    const auto placed = selected_instances();
    if (roots.empty() && placed.empty()) return fail(ErrorCode::InvalidState, "Nothing is selected");
    const auto exclude = selection_subtrees();
    ScopedTransaction transaction(*this, selection_step("Snap") + " to Floor");
    bool moved = false;
    // How far something with this box goes up or down; 0 when it stays.
    const auto drop = [&](const glm::dvec3 &lo, const glm::dvec3 &hi) -> double {
        const auto middle = (lo + hi) / 2.0;
        const auto below = cast_ray(frame, {middle.x, middle.y, middle.z}, {0, -1, 0}, 100000, exclude, true);
        double surface = 0;
        if (below.entity) surface = middle.y - below.distance;
        else if (lo.y <= 0) return 0; // Nothing below, and already at or under the ground plane.
        return std::abs(surface - lo.y) < 1e-9 ? 0 : surface - lo.y;
    };
    for (const auto &[id, indices] : placed) {
        const auto set = glm::make_mat4(drawn_world(id)->matrix.data());
        const auto bounds = local_bounds(id);
        if (!bounds) continue;
        const auto entity = scene().view(id);
        const auto &placements = entity->get<InstancesComponent>()->placements;
        commands::SetInstanceTransforms edit{id, {}, {}};
        for (const auto index : indices) {
            auto world = set * matrix_of(placements[index]);
            const auto [lo, hi] = world_box(world, bounds->first, bounds->second);
            const double by = drop(lo, hi);
            if (by == 0) continue;
            world[3].y += by;
            auto local = transform_of(glm::inverse(set) * world);
            if (!local) { transaction.cancel(); return local.error(); }
            edit.indices.push_back(index);
            edit.transforms.push_back(local.value());
        }
        if (edit.indices.empty()) continue;
        if (auto done = execute(std::move(edit)); !done) { transaction.cancel(); return done.error(); }
        moved = true;
    }
    for (const auto id : roots) {
        const auto w = drawn_world(id);
        const auto m = glm::make_mat4(w->matrix.data());
        glm::dvec3 lo(m[3]), hi(m[3]);
        if (const auto bounds = drawn_bounds(id)) std::tie(lo, hi) = world_box(m, bounds->first, bounds->second);
        const double by = drop(lo, hi);
        if (by == 0) continue;
        auto stands = m;
        stands[3].y += by;
        const auto record = scene().inspect(id);
        auto local = local_from_world(record->parent, copy(stands), record->components.attach ? &record->components.attach->bone : nullptr);
        if (!local) { transaction.cancel(); return local.error(); }
        if (auto done = execute(commands::SetTransform{id, local.value()}); !done) { transaction.cancel(); return done.error(); }
        moved = true;
    }
    if (!moved) return fail(ErrorCode::NotFound, "Nothing to snap to below the selection");
    return {};
}
std::optional<Vec3> EditorSession::nearest_vertex(const renderer::FrameSnapshot &frame, double x, double y, double width, double height, double radius) const {
    const auto clip_from_world = glm::make_mat4(frame.camera.projection.matrix.data()) * glm::make_mat4(frame.camera.view.matrix.data());
    const auto exclude = selection_subtrees();
    std::optional<Vec3> best;
    double best_distance = radius * radius;
    const auto consider = [&](const glm::dmat4 &world, const glm::dvec3 &local) {
        const glm::dvec4 at = world * glm::dvec4(local, 1);
        const auto clip = clip_from_world * at;
        if (clip.w <= 1e-6) return;
        const double sx = (clip.x / clip.w + 1) / 2 * width - x, sy = (1 - clip.y / clip.w) / 2 * height - y;
        const double squared = sx * sx + sy * sy;
        if (squared < best_distance) { best_distance = squared; best = Vec3{at.x, at.y, at.z}; }
    };
    for (const auto &object : frame.objects) {
        if (exclude.contains(object.entity) || object.entity >= renderer::runtime_object_base) continue;
        const auto stands = glm::make_mat4(object.world.matrix.data());
        const auto data = content_.resources().find(object.mesh);
        // A skinned model's box and vertices are where its pose, or its rest pose, puts them. A set draws it as it rests.
        auto palette = data && !object.instances ? posed_palette(object, *data) : std::vector<assets::Matrix4>{};
        const assets::Bounds box = !data ? assets::Bounds{} : palette.empty() ? data->bounds : assets::skinned_bounds(data->skin, palette);
        if (data && palette.empty() && !data->skin.empty()) palette = assets::skinning_palette(data->skin, assets::rest_pose(data->skin));
        const auto near_cursor = [&](const glm::dmat4 &world, const glm::dvec3 &low, const glm::dvec3 &high) {
            double min_x = std::numeric_limits<double>::max(), max_x = std::numeric_limits<double>::lowest(), min_y = min_x, max_y = max_x;
            for (int i = 0; i < 8; ++i) {
                const auto clip = clip_from_world * world * glm::dvec4(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z, 1);
                if (clip.w <= 1e-6) return true; // Partly behind the eye: it may be anywhere.
                const double sx = (clip.x / clip.w + 1) / 2 * width, sy = (1 - clip.y / clip.w) / 2 * height;
                min_x = std::min(min_x, sx); max_x = std::max(max_x, sx); min_y = std::min(min_y, sy); max_y = std::max(max_y, sy);
            }
            return x >= min_x - radius && x <= max_x + radius && y >= min_y - radius && y <= max_y + radius;
        };
        const auto vertices_at = [&](const glm::dmat4 &world) {
          if (data) {
            // A model far from the cursor is passed over by its box, so one with many vertices costs nothing unless near.
            if (!near_cursor(world, vector(box.min), vector(box.max))) return;
            if (palette.empty()) {
                for (const auto &vertex : data->vertices) consider(world, vector(vertex.position));
            } else {
                for (std::size_t i = 0; i < data->vertices.size(); ++i) consider(world, vector(assets::skinned_position(data->skin, palette, data->vertices[i], i)));
            }
          } else if (object.mesh == renderer::builtin_plane) {
            for (const double sx : {-0.5, 0.5}) for (const double sz : {-0.5, 0.5}) consider(world, {sx, 0, sz});
          } else if (object.mesh == renderer::builtin_sphere) {
            for (const auto &p : {glm::dvec3(0.5, 0, 0), glm::dvec3(-0.5, 0, 0), glm::dvec3(0, 0.5, 0), glm::dvec3(0, -0.5, 0), glm::dvec3(0, 0, 0.5), glm::dvec3(0, 0, -0.5)}) consider(world, p);
          } else {
            for (int i = 0; i < 8; ++i) consider(world, {i & 1 ? 0.5 : -0.5, i & 2 ? 0.5 : -0.5, i & 4 ? 0.5 : -0.5});
          }
        };
        if (!object.instances) { vertices_at(stands); continue; }
        // Of a set, the placements whose box in a tile near the cursor is near it too.
        const auto &placed = placed_tiles(object);
        const auto *except = selection_.instances(object.entity);
        const auto *marks = object.instances->marks.get();
        const auto near_box = [&](const renderer::InstanceBox &b) { return near_cursor(stands, vector(b.center) - vector(b.half), vector(b.center) + vector(b.half)); };
        for (const auto &tile : placed.tiles.tiles) {
            if (!near_box(tile.box)) continue;
            for (auto at = tile.first; at < tile.first + tile.count; ++at) {
                if (!near_box(placed.tiles.boxes[at])) continue;
                const auto index = placed.tiles.order[at];
                if (marks && std::ranges::binary_search(marks->hidden, index)) continue;
                if (except && std::ranges::find(*except, index) != except->end()) continue;
                vertices_at(stands * matrix_of(placed.placements[index]));
            }
        }
    }
    return best;
}
void EditorSession::hide_selection() {
    const auto all = selection_subtrees();
    view_state_.hidden.insert(all.begin(), all.end());
    for (const auto &[id, indices] : selection_.instances()) {
        // Those of a run that numbered them anew, or added them, are not the scene's.
        const auto entity = !play_ || run_numbers_as_scene(id) ? scene_.view(id) : std::nullopt;
        const auto *set = entity ? entity->get<InstancesComponent>() : nullptr;
        for (const auto index : indices) if (set && index < set->placements.size()) view_state_.hidden_instances[id].insert(index);
    }
    ++hides_revision_;
    selection_.clear();
    store_view_state();
}
void EditorSession::unhide_all() {
    view_state_.hidden.clear();
    view_state_.hidden_instances.clear();
    filed_instances_.hidden.clear();
    // Those an undo or redo would bring back come back shown, as an entity does.
    visit_own_instance_edits(*this, [](InstanceEdit &edit) { edit.hidden.clear(); });
    ++hides_revision_;
    store_view_state();
}
void EditorSession::set_flag_on_subtree(std::set<EntityId> &flags, EntityId id, bool on) {
    const auto subtree = with_descendants(scene(), {id});
    for (const auto entity : subtree) { if (on) flags.insert(entity); else flags.erase(entity); }
    store_view_state();
}
void EditorSession::set_hidden(EntityId id, bool on) {
    set_flag_on_subtree(view_state_.hidden, id, on);
    if (on) for (const auto entity : view_state_.hidden) selection_.remove(entity);
}
void EditorSession::set_locked(EntityId id, bool on) { set_flag_on_subtree(view_state_.locked, id, on); }
Result<void> EditorSession::commit_folders(EditorFolders next, std::string name) {
    if (auto allowed = editing_only("Changing folders"); !allowed) return allowed;
    if (next == view_state_.folders) return {};
    if (in_transaction()) {
        if (!transaction_folders_) transaction_folders_ = view_state_.folders;
        set_folders(std::move(next));
        return {};
    }
    undo_steps_.push_back({std::move(name), std::nullopt, FolderEdit{view_state_.folders, next}, false});
    redo_steps_.clear();
    bus_.discard_redo();
    set_folders(std::move(next));
    store_view_state();
    return {};
}
Result<std::uint64_t> EditorSession::create_folder(const std::string &name, std::uint64_t parent) {
    if (name.empty()) return fail(ErrorCode::InvalidArgument, "A folder needs a name");
    auto next = view_state_.folders;
    if (parent && !next.find(parent)) return fail(ErrorCode::NotFound, "That folder no longer exists");
    const auto id = next.next_id++;
    next.folders.push_back({id, parent, name});
    if (auto done = commit_folders(std::move(next), "Create Folder " + name); !done) return done.error();
    return id;
}
Result<void> EditorSession::rename_folder(std::uint64_t id, const std::string &name) {
    if (name.empty()) return fail(ErrorCode::InvalidArgument, "A folder needs a name");
    auto next = view_state_.folders;
    const auto at = std::ranges::find(next.folders, id, &SceneFolder::id);
    if (at == next.folders.end()) return fail(ErrorCode::NotFound, "That folder no longer exists");
    at->name = name;
    return commit_folders(std::move(next), "Rename Folder");
}
Result<void> EditorSession::delete_folder(std::uint64_t id) {
    auto next = view_state_.folders;
    const auto at = std::ranges::find(next.folders, id, &SceneFolder::id);
    if (at == next.folders.end()) return fail(ErrorCode::NotFound, "That folder no longer exists");
    const auto parent = at->parent;
    const auto name = at->name;
    next.folders.erase(at);
    for (auto &folder : next.folders) if (folder.parent == id) folder.parent = parent;
    for (auto it = next.members.begin(); it != next.members.end();) {
        if (it->second != id) { ++it; continue; }
        if (parent) { it->second = parent; ++it; } else it = next.members.erase(it);
    }
    return commit_folders(std::move(next), "Delete Folder " + name);
}
Result<void> EditorSession::move_folder(std::uint64_t id, std::uint64_t parent) {
    auto next = view_state_.folders;
    const auto at = std::ranges::find(next.folders, id, &SceneFolder::id);
    if (at == next.folders.end()) return fail(ErrorCode::NotFound, "That folder no longer exists");
    for (auto p = parent; p; ) {
        if (p == id) return fail(ErrorCode::Cycle, "Cannot put a folder inside itself");
        const auto *up = next.find(p);
        if (!up) return fail(ErrorCode::NotFound, "That folder no longer exists");
        p = up->parent;
    }
    at->parent = parent;
    return commit_folders(std::move(next), "Move Folder");
}
Result<void> EditorSession::file_entity(EntityId id, std::uint64_t folder) {
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    auto next = view_state_.folders;
    if (folder && !next.find(folder)) return fail(ErrorCode::NotFound, "That folder no longer exists");
    if (folder) next.members[id] = folder; else next.members.erase(id);
    ScopedTransaction transaction(*this, "Move " + record->name + " to Folder");
    if (record->parent)
        if (auto moved = reparent(id, 0); !moved) { transaction.cancel(); return moved.error(); }
    if (auto filed = commit_folders(std::move(next), {}); !filed) { transaction.cancel(); return filed; }
    return {};
}
std::uint64_t EditorSession::folder_of(EntityId id) const {
    const auto found = view_state_.folders.members.find(id);
    return found == view_state_.folders.members.end() ? 0 : found->second;
}
Result<std::string> EditorSession::copy_selection() const {
    const auto roots = selection_roots();
    const auto placed = selected_instances();
    if (roots.empty() && placed.empty()) return fail(ErrorCode::InvalidState, "Nothing is selected");
    auto all = selection_subtrees();
    // Of a set with placements selected, a set of only those, without its children.
    for (const auto &set : placed) all.insert(set.first);
    SceneSnapshot copied;
    for (const auto id : all) { // Ascending, as a scene lists them.
        const auto record = scene().inspect(id);
        if (!record) continue;
        const auto &e = *record;
        auto entity = e;
        const auto part = std::ranges::find(placed, e.id, [](const auto &set) { return set.first; });
        if (part != placed.end()) {
            std::vector<Transform> kept;
            for (const auto index : part->second) kept.push_back(e.components.instances->placements[index]);
            entity.components.instances->placements = InstanceList(kept);
        }
        if (part != placed.end() || std::ranges::find(roots, e.id) != roots.end()) {
            // Without its parent, a root takes its place in the world as its own transform.
            entity.parent = 0;
            if (const auto local = local_from_world(0, *drawn_world(e.id))) entity.transform = local.value();
        } else if (!all.contains(e.parent)) entity.parent = 0;
        copied.entities.push_back(std::move(entity));
        copied.next_id = std::max(copied.next_id, e.id + 1);
    }
    std::ostringstream out;
    if (auto written = write_scene(out, copied); !written) return written.error();
    return out.str();
}
Result<void> EditorSession::paste(std::string_view text) {
    std::istringstream in{std::string(text)};
    const auto copied = read_scene(in);
    if (!copied || copied.value().entities.empty()) return fail(ErrorCode::ParseError, "The clipboard holds no entities");
    const auto &entities = copied.value().entities;
    ScopedTransaction transaction(*this, entities.size() == 1 ? "Paste " + entities.front().name : "Paste " + std::to_string(entities.size()) + " Entities");
    std::map<EntityId, EntityId> created;
    std::vector<EntityId> roots;
    // Parents first, however the IDs happen to be ordered.
    std::vector<const EntityRecord *> waiting;
    for (const auto &e : entities) waiting.push_back(&e);
    // Interactive objects get the next free keys, as Duplicate's copies do, but keep one that nothing here has.
    std::map<std::string, std::string> keys;
    for (const auto &e : entities)
        if (const auto &i = e.components.interact; i && !i->key.empty()) {
            const auto taken = [&](const std::string &key) {
                return scene().find_by_key(key) || std::ranges::any_of(keys, [&](const auto &given) { return given.second == key; }) ||
                       std::ranges::any_of(entities, [&](const EntityRecord &other) { return other.components.interact && other.components.interact->key == key; });
            };
            keys[i->key] = scene().find_by_key(i->key) ? next_free_key(i->key, taken) : i->key;
        }
    const auto with_keys = [&](Components components) {
        if (auto &i = components.interact) {
            if (!i->key.empty()) i->key = keys.at(i->key);
            for (auto &link : i->links)
                if (const auto given = keys.find(link.key); given != keys.end()) link.key = given->second;
        }
        return components;
    };
    while (!waiting.empty()) {
        const auto before = waiting.size();
        std::erase_if(waiting, [&](const EntityRecord *e) {
            if (e->parent && !created.contains(e->parent)) return false;
            const auto made = execute(commands::CreateEntity{e->name, e->transform, e->parent ? created.at(e->parent) : 0, 0, with_keys(e->components)});
            if (!made) return false;
            created[e->id] = made.value().created.front();
            if (!e->parent) roots.push_back(made.value().created.front());
            return true;
        });
        if (waiting.size() == before) { transaction.cancel(); return fail(ErrorCode::InvalidArgument, "The clipboard's entities could not be added"); }
    }
    // Script values naming a pasted entity name its new copy. Those naming an entity of this scene keep it; the
    // clipboard may come from another scene, so those naming no entity here are cleared rather than left to name
    // whatever later takes that ID.
    for (const auto &e : entities) {
        if (!e.components.script) continue;
        auto script = *e.components.script;
        for (auto &property : script.properties)
            if (auto *link = std::get_if<EntityLink>(&property.value); link && link->id) {
                if (const auto copy = created.find(link->id); copy != created.end()) link->id = copy->second;
                else if (!scene().inspect(link->id)) link->id = 0;
            }
        if (script == *e.components.script) continue;
        if (auto linked = execute(commands::SetScript{created.at(e.id), std::move(script)}); !linked) { transaction.cancel(); return linked.error(); }
    }
    selection_.set(std::span<const EntityId>(roots));
    return {};
}
Result<EntityId> EditorSession::group_selection() {
    const auto roots = selection_roots();
    if (!selection_.instances().empty()) return fail(ErrorCode::InvalidState, "Instances cannot be grouped: they belong to their set. Break them out to entities first");
    if (roots.empty()) return fail(ErrorCode::InvalidState, "Nothing is selected");
    const auto center = selection_center();
    Transform t;
    t.position = *center;
    ScopedTransaction transaction(*this, roots.size() == 1 ? "Group " + scene().inspect(roots.front())->name : "Group " + std::to_string(roots.size()) + " Entities");
    const auto group = execute(commands::CreateEntity{"Group", t, 0, 0, Components{}});
    if (!group) { transaction.cancel(); return group.error(); }
    const auto id = group.value().created.front();
    for (const auto root : roots) {
        const auto moved = reparent(root, id);
        if (!moved) { transaction.cancel(); return moved.error(); }
    }
    selection_.set(id);
    return id;
}
std::vector<commands::Command> EditorSession::reference_edits(const std::function<bool(AssetRef &)> &fix) const {
    std::vector<commands::Command> edits;
    // One record at a time: a reference is in any component.
    for (const auto id : scene_.ids()) {
        const auto e = *scene_.inspect(id);
        if (auto mesh = e.components.mesh) {
            bool changed = fix(mesh->mesh_asset);
            changed |= fix(mesh->texture);
            changed |= fix(mesh->material);
            for (auto &slot : mesh->material_slots) changed |= fix(slot.material);
            if (changed) edits.emplace_back(commands::SetMesh{e.id, std::move(mesh)});
        }
        if (auto environment = e.components.environment; environment && fix(environment->image)) edits.emplace_back(commands::SetEnvironment{e.id, std::move(environment)});
        if (auto emitter = e.components.emitter; emitter && fix(emitter->effect)) edits.emplace_back(commands::SetParticleEmitter{e.id, std::move(emitter)});
        if (auto animator = e.components.animator) {
            const bool clips = fix(animator->clips); // Both fixed, whatever the first gives.
            const bool graph = fix(animator->graph);
            if (clips || graph) edits.emplace_back(commands::SetAnimator{e.id, std::move(animator)});
        }
        if (auto script = e.components.script; script && fix_script_references(*script, fix)) edits.emplace_back(commands::SetScript{e.id, std::move(script)});
        // Mesh and hull colliders name their model (Milestone 10).
        auto colliders = e.components.colliders;
        bool collider_changed = false;
        for (auto &k : colliders) collider_changed |= fix(k.model);
        if (collider_changed) edits.emplace_back(commands::SetColliders{e.id, std::move(colliders)});
        if (auto interact = e.components.interact; interact && fix(interact->object)) edits.emplace_back(commands::SetInteract{e.id, std::move(interact)});
    }
    return edits;
}
Result<void> EditorSession::rename_asset(assets::AssetId id, const std::string &new_path) {
    if (auto allowed = editing_only("Renaming an asset"); !allowed) return allowed;
    if (!content_.database()) return fail(ErrorCode::NotFound, "No asset folder");
    const auto before = content_.database()->find(id);
    if (!before) return fail(ErrorCode::NotFound, "unknown asset id " + assets::to_string(id));
    // A package name: "/Game/Textures/Walls/Brick", in any case, keeping the file's extension when it gives none.
    std::string target = new_path;
    if (const std::string prefix = std::string(game_mount) + "/"; assets::fold_case(target).starts_with(assets::fold_case(prefix))) {
        target = target.substr(prefix.size());
        if (assets::asset_type_for(target) == assets::AssetType::Unknown) {
            const auto dot = before->path.rfind('.');
            if (dot != std::string::npos) target += before->path.substr(dot);
        }
    } else if (!target.empty() && (target.front() == '/' || target.front() == '\\')) {
        return fail(ErrorCode::InvalidArgument, "Package names start with " + std::string(game_mount) + "/: " + new_path);
    }
    if (auto moved = content_.database()->move(id, target, true); !moved) return moved;
    const auto meta = content_.database()->find(id);
    if (!meta) return fail(ErrorCode::NotFound, "The asset could not be found after moving it");
    content_.forget_resolved();
    const auto fix = [&](AssetRef &ref) {
        if (ref.id != id.value || ref.path == meta->path) return false;
        ref.path = meta->path;
        return true;
    };
    const auto edits = reference_edits(fix);
    ScopedTransaction transaction(*this, "Update References to " + meta->path);
    for (std::size_t at = 0; at < edits.size(); at += commands::CommandBus::max_transaction) {
        const auto count = std::min(edits.size() - at, commands::CommandBus::max_transaction);
        if (auto done = execute(std::span<const commands::Command>(edits).subspan(at, count), {}); !done) return done.error();
    }
    // Materials name their maps too. These are not scene edits, so they are saved straight away.
    for (const auto &other : content_.database()->assets()) {
        if (other.type != assets::AssetType::Material) continue;
        auto data = material(other.id);
        if (!data) continue;
        bool changed = false;
        for (auto *map : {&data->base_color_map, &data->metallic_roughness_map, &data->normal_map, &data->occlusion_map, &data->emissive_map})
            if (map->id == id && map->path != meta->path) { map->path = meta->path; changed = true; }
        if (changed) if (auto saved = content_.database()->save_material(other.id, *data); !saved) return saved;
    }
    for (const auto &other : content_.database()->assets()) {
        if (other.type != assets::AssetType::Effect) continue;
        auto data = effect(other.id);
        if (!data || data->texture.id != id || data->texture.path == meta->path) continue;
        data->texture.path = meta->path;
        if (auto saved = content_.database()->save_effect(other.id, *data); !saved) return saved;
        effect_drafts_.erase(other.id);
    }
    // Object files name by path alone what they are based on, their pictures and their parts' models (Milestone 14).
    if (auto fixed = content_.database()->fix_object_paths([&](const std::string &path) { return path == before->path ? meta->path : path; }); !fixed) return fixed.error();
    forget_materials();
    return {};
}
const assets::VirtualFileSystem &EditorSession::packages() const { return content_.packages(); }
Result<assets::PackageResolution> EditorSession::resolve_package(std::string_view name) const { return content_.resolve_package(name); }
std::string EditorSession::package_name_of(assets::AssetId id) const { return content_.package_name_of(id); }
std::vector<assets::Redirector> EditorSession::redirectors() const {
    if (!content_.database()) return {};
    const auto found = content_.database()->redirectors();
    return {found.begin(), found.end()};
}
std::vector<std::string> EditorSession::package_conflicts() const { return content_.package_conflicts(); }
Result<EditorSession::FixUpReport> EditorSession::fix_up_redirectors() {
    if (auto allowed = editing_only("Fixing up redirectors"); !allowed) return allowed.error();
    if (!content_.database()) return fail(ErrorCode::NotFound, "No asset folder");
    FixUpReport report;
    // Where each redirector leads now. Its own name may be taken by another asset since, so it is followed from its target.
    struct Move { std::string old_path; assets::AssetId id; assets::AssetMetadata now; };
    std::vector<Move> moves;
    std::vector<std::string> resolved_paths;
    for (const auto &r : redirectors()) {
        const auto found = resolve_package(std::string(game_mount) + "/" + r.target);
        if (!found) { report.kept.push_back(r.path + ": " + found.error().message); continue; }
        const auto now = content_.database()->find(found.value().id);
        if (!now) { report.kept.push_back(r.path + ": its asset is not catalogued"); continue; }
        moves.push_back({r.path, r.id, *now});
        resolved_paths.push_back(r.path);
    }
    if (moves.empty()) return report;
    // A reference is stale when it names an old path, or when its ID is the moved asset's and its path is not where it is.
    const auto fix = [&](AssetRef &ref) {
        if (ref.empty()) return false;
        for (const auto &m : moves) {
            const bool by_path = assets::fold_case(ref.path) == assets::fold_case(m.old_path);
            const bool by_id = !m.id.is_null() && ref.id == m.id.value;
            if (!by_path && !by_id) continue;
            if (ref.path == m.now.path && ref.id == m.now.id.value) return false;
            // An ID with no asset behind it any more (a deleted .meta) takes the asset's ID too.
            if (!content_.database()->find(assets::AssetId{ref.id})) ref.id = m.now.id.value;
            if (ref.id != m.now.id.value) continue; // Another asset, which only shares the old name.
            ref.path = m.now.path;
            return true;
        }
        return false;
    };
    // Scene files on disk, apart from the open one: rewritten in place, through a temporary file.
    std::error_code ec;
    std::vector<std::filesystem::path> files;
    const auto utf8 = [](const std::filesystem::path &p) { const auto u = p.u8string(); return std::string(reinterpret_cast<const char *>(u.data()), u.size()); };
    for (std::filesystem::recursive_directory_iterator it(project_, std::filesystem::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code probe;
        if (it->is_directory(probe) && (it.depth() >= 8 || utf8(it->path().filename()).starts_with("."))) { it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(probe) || assets::fold_case(utf8(it->path().extension())) != ".scene") continue;
        if (!document_.empty() && std::filesystem::equivalent(it->path(), document_, probe)) continue;
        files.push_back(it->path());
    }
    for (const auto &file : files) {
        std::ifstream in(file, std::ios::binary);
        auto snapshot = read_scene_file(in, file);
        in.close();
        if (!snapshot) { report.kept.push_back(file.generic_string() + " could not be read: " + snapshot.error().message); continue; }
        std::size_t changed = 0;
        for (auto &e : snapshot.value().entities) {
            auto &c = e.components;
            if (c.mesh) {
                changed += fix(c.mesh->mesh_asset) + fix(c.mesh->texture) + fix(c.mesh->material);
                for (auto &slot : c.mesh->material_slots) changed += fix(slot.material);
            }
            if (c.environment) changed += fix(c.environment->image);
            if (c.emitter) changed += fix(c.emitter->effect);
            if (c.animator) changed += fix(c.animator->clips) + fix(c.animator->graph);
            if (c.script) changed += fix_script_references(*c.script, fix);
            for (auto &k : c.colliders) changed += fix(k.model);
            if (c.interact) changed += fix(c.interact->object);
        }
        if (!changed) continue;
        auto temporary = file; temporary += ".tmp";
        {
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            if (!out || !write_scene(out, snapshot.value()) || !out.flush()) {
                std::filesystem::remove(temporary, ec);
                return fail(ErrorCode::InvalidState, "Cannot write " + file.generic_string() + "; no redirector was removed");
            }
        }
        std::filesystem::rename(temporary, file, ec);
        if (ec) { std::filesystem::remove(temporary, ec); return fail(ErrorCode::InvalidState, "Cannot replace " + file.generic_string() + "; no redirector was removed"); }
        report.scenes.push_back(file);
        report.references += changed;
    }
    // The open scene: one undo step, left for its owner to save.
    std::size_t in_scene = 0;
    const auto counted = [&](AssetRef &ref) { const bool done = fix(ref); in_scene += done; return done; };
    const auto edits = reference_edits(counted);
    if (!edits.empty()) {
        ScopedTransaction transaction(*this, "Fix Up Redirectors");
        for (std::size_t at = 0; at < edits.size(); at += commands::CommandBus::max_transaction) {
            const auto count = std::min(edits.size() - at, commands::CommandBus::max_transaction);
            if (auto done = execute(std::span<const commands::Command>(edits).subspan(at, count), {}); !done) return done.error();
        }
        report.open_scene = true;
        report.references += in_scene;
    }
    // Materials name their maps, and effects their images. These are saved at once, as a rename saves them.
    const auto fix_map = [&](assets::MaterialTexture &map) {
        if (map.id.is_null()) return false;
        AssetRef ref{map.id.value, map.path};
        if (!fix(ref)) return false;
        map.id = assets::AssetId{ref.id}; map.path = ref.path;
        return true;
    };
    for (const auto &other : content_.database()->assets()) {
        if (other.type == assets::AssetType::Material) {
            auto data = material(other.id);
            if (!data) continue;
            bool changed = false;
            for (auto *map : {&data->base_color_map, &data->metallic_roughness_map, &data->normal_map, &data->occlusion_map, &data->emissive_map}) changed |= fix_map(*map);
            if (!changed) continue;
            if (auto saved = content_.database()->save_material(other.id, *data); !saved) return saved.error();
            ++report.assets;
        } else if (other.type == assets::AssetType::Effect) {
            auto data = effect(other.id);
            if (!data || !fix_map(data->texture)) continue;
            if (auto saved = content_.database()->save_effect(other.id, *data); !saved) return saved.error();
            effect_drafts_.erase(other.id);
            ++report.assets;
        }
    }
    const auto objects = content_.database()->fix_object_paths([&](const std::string &path) {
        // Another asset may have taken the old name since: then that is the one meant.
        if (content_.database()->find(std::string_view(path))) return path;
        for (const auto &m : moves)
            if (assets::fold_case(path) == assets::fold_case(m.old_path)) return m.now.path;
        return path;
    });
    if (!objects) return objects.error();
    report.assets += objects.value();
    forget_materials();
    auto removed = content_.database()->remove_redirectors(resolved_paths);
    content_.forget_resolved();
    if (!removed) return removed.error();
    report.redirectors = removed.value();
    return report;
}
void EditorSession::request_thumbnail_data(assets::AssetId id) {
    const auto meta = content_.database() ? content_.database()->find(id) : std::nullopt;
    if (!meta || (meta->type != assets::AssetType::Mesh && meta->type != assets::AssetType::Texture)) return;
    auto source = asset_folder() / std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(meta->path.data()), meta->path.size()));
    // The worker touches only its own copy of the path, like an import.
    thumbnail_jobs_.push_back({id, meta->type, std::async(std::launch::async, [source = std::move(source)]() -> std::shared_ptr<const assets::PreparedImport> {
        auto prepared = assets::prepare_import(source);
        return prepared ? std::make_shared<const assets::PreparedImport>(std::move(prepared.value())) : nullptr;
    })});
}
std::vector<EditorSession::ThumbnailData> EditorSession::poll_thumbnail_data() {
    std::vector<ThumbnailData> done;
    for (std::size_t i = 0; i < thumbnail_jobs_.size();) {
        auto &job = thumbnail_jobs_[i];
        if (job.result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) { ++i; continue; }
        ThumbnailData data;
        data.id = job.id; data.type = job.type;
        const auto prepared = job.result.get();
        thumbnail_jobs_.erase(thumbnail_jobs_.begin() + std::ptrdiff_t(i));
        if (prepared && prepared->mesh && content_.database() && content_.database()->find(data.id)) {
            data.mesh = content_.resources().mesh(data.id, content_.database()->revision(data.id), prepared->mesh);
            data.vertices = prepared->mesh->vertices.size();
            data.triangles = prepared->mesh->indices.size() / 3;
            data.joints = prepared->mesh->skin.joints.size();
            for (const auto &clip : prepared->mesh->clips) data.clips.push_back(clip.name);
        } else if (prepared && prepared->texture && prepared->texture->width && prepared->texture->height) {
            const auto &image = *prepared->texture;
            data.source_width = image.width; data.source_height = image.height;
            const auto longest = std::max(image.width, image.height);
            const double step = std::max(double(longest) / thumbnail_size, 1.0);
            data.width = std::max(std::uint32_t(image.width / step), 1u);
            data.height = std::max(std::uint32_t(image.height / step), 1u);
            data.pixels.resize(std::size_t(data.width) * data.height * 4);
            const auto stride = image.pixels.size() / (std::size_t(image.width) * image.height);
            for (std::uint32_t y = 0; y < data.height; ++y)
                for (std::uint32_t x = 0; x < data.width; ++x) {
                    const auto source_x = std::min(std::uint32_t(x * step), image.width - 1), source_y = std::min(std::uint32_t(y * step), image.height - 1);
                    const auto *from = image.pixels.data() + (std::size_t(source_y) * image.width + source_x) * stride;
                    auto *to = data.pixels.data() + (std::size_t(y) * data.width + x) * 4;
                    to[0] = from[0]; to[1] = stride > 1 ? from[1] : from[0]; to[2] = stride > 2 ? from[2] : from[0]; to[3] = stride > 3 ? from[3] : 255;
                }
        } else data.failed = true;
        done.push_back(std::move(data));
    }
    return done;
}
void EditorSession::set_bookmark(std::size_t slot) {
    if (slot >= view_state_.bookmarks.size()) return;
    view_state_.bookmarks[slot] = CameraBookmark{camera.target, camera.yaw, camera.pitch, camera.distance, camera.orthographic};
    store_view_state();
}
std::optional<OrbitCamera> EditorSession::bookmark(std::size_t slot) const {
    if (slot >= view_state_.bookmarks.size() || !view_state_.bookmarks[slot]) return std::nullopt;
    const auto &b = *view_state_.bookmarks[slot];
    auto goal = camera;
    goal.target = b.target; goal.yaw = b.yaw; goal.pitch = b.pitch; goal.distance = b.distance; goal.orthographic = b.orthographic;
    return goal;
}
void EditorSession::store_view_state() {
    if (document_.empty()) return;
    auto file = document_;
    file += ".editor";
    std::error_code error;
    // Hidden placements as the file on disk numbers them (FiledInstances).
    HiddenInstances filed;
    const auto as_filed = [this](EntityId id) { return unsaved_.contains(id) && (filed_instances_.all_renumbered || filed_instances_.renumbered.contains(id)); };
    for (const auto &entry : view_state_.hidden_instances) if (!as_filed(entry.first)) filed.insert(entry);
    for (const auto &entry : filed_instances_.hidden) if (as_filed(entry.first)) filed.insert(entry);
    filed_instances_.hidden = filed;
    auto state = view_state_;
    state.hidden_instances = std::move(filed);
    if (state.empty()) { std::filesystem::remove(file, error); return; }
    if (auto written = write_text_file(file, write_view_state(state)); !written) view_state_problem_ = written.error().message;
}
void EditorSession::load_view_state() {
    view_state_ = {};
    filed_instances_ = {};
    ++folders_revision_;
    ++hides_revision_;
    auto file = document_;
    file += ".editor";
    std::error_code error;
    if (!std::filesystem::exists(file, error)) return;
    const auto text = read_text_file(file);
    auto state = text ? read_view_state(text.value()) : Result<EditorViewState>(text.error());
    if (state) {
        view_state_ = std::move(state.value());
        // The scene may have been written by something else since: what its sets do not have cannot be hidden.
        std::erase_if(view_state_.hidden_instances, [this](auto &entry) {
            const auto entity = scene_.view(entry.first);
            const auto *set = entity ? entity->template get<InstancesComponent>() : nullptr;
            const std::size_t size = set ? set->placements.size() : 0;
            entry.second.erase(entry.second.lower_bound(std::uint32_t(size)), entry.second.end());
            return entry.second.empty();
        });
        filed_instances_.hidden = view_state_.hidden_instances;
    } else view_state_problem_ = file.generic_string() + " was ignored: " + state.error().message;
}
std::optional<std::pair<Vec3, Vec3>> EditorSession::local_bounds(EntityId id) const {
    const auto record = scene().inspect(id);
    if (!record || !record->components.mesh) return std::nullopt;
    const auto &mesh = *record->components.mesh;
    if (const auto data = model(mesh.mesh_asset)) {
        auto box = data->bounds;
        // A posed model outlines where its pose puts it.
        const renderer::Pose posed = shown_pose(id);
        if (posed && !data->skin.empty() && posed->size() == data->skin.joints.size())
            box = assets::skinned_bounds(data->skin, assets::skinning_palette(data->skin, *posed));
        const auto low = vector(box.min), high = vector(box.max);
        return std::pair<Vec3, Vec3>{{low.x, low.y, low.z}, {high.x, high.y, high.z}};
    }
    if (mesh.mesh == BuiltinMesh::Plane) return std::pair<Vec3, Vec3>{{-0.5, 0, -0.5}, {0.5, 0, 0.5}};
    return std::pair<Vec3, Vec3>{{-0.5, -0.5, -0.5}, {0.5, 0.5, 0.5}};
}
std::optional<std::pair<Vec3, Vec3>> EditorSession::drawn_bounds(EntityId id) const {
    const auto mesh = local_bounds(id);
    const auto entity = scene().view(id);
    const auto *set = entity ? entity->get<InstancesComponent>() : nullptr;
    if (!mesh || !set) return mesh;
    if (set->placements.empty()) return std::nullopt;
    glm::dvec3 lo(std::numeric_limits<double>::max()), hi(std::numeric_limits<double>::lowest());
    set->placements.for_each([&](std::size_t, const Transform &t) {
        const auto [low, high] = world_box(matrix_of(t), mesh->first, mesh->second);
        lo = glm::min(lo, low); hi = glm::max(hi, high);
    });
    return std::pair<Vec3, Vec3>{{lo.x, lo.y, lo.z}, {hi.x, hi.y, hi.z}};
}
void EditorSession::focus() {
    if (const auto goal = focus_goal()) { camera.target = goal->target; camera.distance = goal->distance; }
}
const std::unordered_map<EntityId, renderer::Outline> &EditorSession::outlines() {
    const auto &shown = scene();
    const auto now = std::pair(shown.structure_revision(), selection_.changes());
    if (outlines_of_ == now) return outlines_;
    outlines_of_ = now;
    outlines_.clear();
    // Down from each selected entity, stopping where another selected one takes over.
    std::vector<std::pair<EntityId, int>> pending;
    for (const auto id : selection_.items()) {
        if (!shown.contains(id) || !selection_.wholly(id)) continue; // Placements are outlined one by one (instance_marks_).
        const auto outline = id == selection_.primary() ? renderer::Outline::Primary : renderer::Outline::Selected;
        pending.assign(1, {id, 0});
        while (!pending.empty()) {
            const auto [at, depth] = pending.back();
            pending.pop_back();
            outlines_[at] = outline;
            const auto *kids = depth < 255 ? shown.children_of(at) : nullptr;
            if (kids)
                for (const auto kid : *kids)
                    if (!selection_.wholly(kid)) pending.emplace_back(kid, depth + 1);
        }
    }
    return outlines_;
}
Result<renderer::Frame> EditorSession::frame(double aspect) {
    using runtime::FramePart;
    runtime::FrameTimer timer(frame_timing_);
    sync_physics();
    timer.to(FramePart::Physics);
    const auto &shown = scene();
    // The selection as Flecs tags on what is shown, for systems and queries; the outlines below come from outlines(),
    // which reads the selection itself.
    Scene &tagged = play_ ? play_->scene() : scene_;
    // A script stopped half way through a tick (Milestone 13) finds the run as it left it: such a frame reads it and
    // changes nothing in it, so what a frame gives the run waits.
    const bool stopped = script_stop() != nullptr;
    if (!stopped) apply_selection_tags(tagged, selection_);
    // Components only: where things are comes from the scene itself, so a move does not copy the scene again.
    const auto &entities = frame_records();
    timer.to(FramePart::Snapshot);
    asset_problems_.clear();
    const auto problem = [this](const std::string &text) {
        if (std::find(asset_problems_.begin(), asset_problems_.end(), text) == asset_problems_.end()) asset_problems_.push_back(text);
    };
    // Animators first, so the meshes below draw this frame's poses.
    if (!stopped) {
        auto &animated = play_ ? play_->animation() : edit_animation_;
        const auto animators = animator_inputs(entities, problem);
        animated.set_animators(animators);
        (play_ ? play_graph_issues_ : edit_graph_issues_).update(animated, animators, entities, problem);
    }
    timer.to(FramePart::Animators);
    // The nearest selected entity at or above a model decides its outline, so a selected group outlines its members.
    const auto &outlined = outlines();
    const auto *chooser = play_ && !ejected_ && play_highlight_ ? play_->chooser() : nullptr;
    const auto outline_of = [&](EntityId id) {
        if (chooser) return chooser->highlighted(id) ? renderer::Outline::Primary : renderer::Outline::None;
        if (!view_flags.outlines || outlined.empty()) return renderer::Outline::None;
        const auto found = outlined.find(id);
        return found == outlined.end() ? renderer::Outline::None : found->second;
    };
    // A sky has no meaning in a parallel view, where every pixel would look the same way.
    const bool editor_view = !play_ || ejected_;
    runtime::ScenePartsOptions options;
    options.shown = [this](EntityId id) { return play_ ? play_->shown(id) : !hidden(id); };
    options.outline = outline_of;
    update_instance_marks();
    if (!instance_marks_.empty())
        options.instance_marks = [this](EntityId id) {
            const auto found = instance_marks_.find(id);
            return found == instance_marks_.end() ? nullptr : found->second;
        };
    options.looks = &looks_;
    options.skybox = view_flags.skybox && !(camera.orthographic && editor_view);
    options.shadows = view_flags.shadows;
    options.ambient_occlusion = view_flags.ambient_occlusion;
    options.bloom = view_flags.bloom;
    // A run is drawn between its last two ticks (Milestone 10).
    if (play_) {
        options.debris = play_->drawn_debris();
        options.world = [this](EntityId id) { return play_->drawn_world(id); };
    }
    // Poses, ragdolls, the horde and emitters between the ticks too (Milestone 11), as the player draws them.
    const auto drawn = frame_view();
    auto parts = runtime::scene_parts(drawn, entities, options, problem);
    if (!play_ && !stand_ins_.empty()) {
        for (auto &binding : parts.meshes)
            if (const auto as = stand_ins_.find(binding.entity); as != stand_ins_.end()) {
                binding.visible = binding.visible && as->second.shown;
                binding.world = as->second.world;
                binding.pose = as->second.pose;
            }
        std::erase_if(parts.lights, [&](const auto &light) {
            const auto as = stand_ins_.find(light.entity);
            return as != stand_ins_.end() && !as->second.shown;
        });
    }
    if (play_ && play_->game()) {
        play_->horde_drawing().options = horde_draw_options;
        play_->horde_drawing().add(parts, drawn, *play_->game(), problem, play_->interpolation_alpha());
    }
    timer.to(FramePart::Parts);
    if (!stopped && ++frames_since_trim_ >= 240) { frames_since_trim_ = 0; release_unused_assets(); }
    // Particles: the shown scene's emitters, then what its particle system holds, ready to draw.
    auto &particles = shown_particles();
    if (!stopped) particles.set_emitters(play_ || view_flags.effects ? emitter_inputs(entities, problem) : std::vector<effects::EmitterInput>{});
    auto particle_batches = runtime::particle_parts(particles, content_, problem);
    timer.to(FramePart::Particles);

    // Each play session is a distinct scene identity, so the renderer never reuses editor objects for it.
    const renderer::FrameStamp stamp{scene_identity(), scene_revision(), ++frame_};
    view_camera_ = 0; view_camera_issue_.clear();
    if (play_ && !ejected_) {
        if (const auto *primary = runtime::primary_camera(entities)) {
            const auto &c = *primary->components.camera;
            const renderer::PerspectiveCamera lens{primary->id, glm::radians(c.vertical_fov_degrees), aspect, c.near_plane, c.far_plane};
            const auto eye = play_->drawn_world(primary->id);
            auto through_camera = eye ? renderer::extract_frame(shown, stamp, lens, *eye, parts.meshes, parts.lights, parts.environment, false, grid_spacing, particle_batches)
                                      : renderer::extract_frame(shown, stamp, lens, parts.meshes, parts.lights, parts.environment, false, grid_spacing, particle_batches);
            timer.to(FramePart::Extract);
            if (through_camera) { view_camera_ = primary->id; return through_camera; }
            view_camera_issue_ = "Camera '" + primary->name + "' cannot be used: " + through_camera.error().message;
        }
    }
    renderer::PerspectiveCamera lens; lens.aspect_ratio = aspect;
    lens.vertical_fov_radians = glm::radians(camera.fov_degrees);
    auto eye = camera;
    if (camera.orthographic) {
        // Distance does not change what an orthographic view shows, so the eye stands far back and nothing is behind it.
        constexpr double stand_back = 1000;
        lens.orthographic_half_height = camera.half_height();
        eye.distance += stand_back;
        lens.far_plane = eye.distance + 2 * stand_back;
    }
    auto drawn_frame = renderer::extract_frame(shown, stamp, lens, eye.world(), parts.meshes, parts.lights, parts.environment, editor_view && view_flags.grid,
                                               grid_spacing, std::move(particle_batches));
    timer.to(FramePart::Extract);
    return drawn_frame;
}
effects::ParticleSystem &EditorSession::shown_particles() { return play_ ? play_->particles() : edit_particles_; }
const effects::ParticleSystem &EditorSession::shown_particles() const { return play_ ? play_->particles() : edit_particles_; }
std::vector<effects::EmitterInput> EditorSession::emitter_inputs(const std::vector<EntityRecord> &entities,
                                                                  const std::function<void(const std::string &)> &problem) const {
    return frame_view().emitter_inputs(entities, [this](EntityId id) { return play_ ? play_->shown(id) : !hidden(id); }, problem);
}
void EditorSession::advance_effects(std::chrono::nanoseconds elapsed) {
    if (play_ || !view_flags.effects || elapsed.count() <= 0) return;
    edit_particles_.update(std::chrono::duration<double>(elapsed).count());
}
void EditorSession::restart_effects() {
    if (!script_stop()) shown_particles().restart();
}
effects::Stats EditorSession::effect_stats() const { return shown_particles().stats(); }
std::uint64_t EditorSession::scene_identity() const { return play_ ? 1 + play_sessions_ : 1; }
std::uint64_t EditorSession::scene_revision() const { return play_ ? play_->bus().revision() : bus_.revision(); }
PlayState EditorSession::play_state() const {
    if (!play_) return PlayState::Editing;
    return play_->paused() ? PlayState::Paused : PlayState::Playing;
}
bool EditorSession::scripts_take_input() const {
    return play_ && !script_stop() && !play_->paused() && play_->scripts() && !play_->game() && !simulating_ && !ejected_;
}
Result<void> EditorSession::play() {
    if (auto free = not_stopped(); !free) return free;
    if (in_transaction()) return fail(ErrorCode::InvalidState, "Finish the drag before Play");
    if (play_) {
        play_->resume();
        return {};
    }
    play_renumbered_.clear();
    play_other_scene_ = false;
    if (auto started = start_play(scene_.snapshot(), scene_name()); !started) return started;
    note_script_findings();
    return {};
}
void EditorSession::note_script_findings() {
    if (!play_->scripts()) return;
    const auto files = scripting::package_loader(packages());
    const auto names = script_names();
    std::size_t warnings = 0, scripts = 0;
    scripting::ScriptOutput note{{}, 0, {}, true};
    for (const auto &name : play_->scripts()->runtime().loaded()) {
        const auto source = files(name);
        if (!source) continue;
        const auto checked = scripting::check::check_script(source.value().text, names);
        const auto is_warning = [](const scripting::check::Finding &f) { return f.severity == scripting::check::Severity::Warning; };
        const auto first = std::ranges::find_if(checked.findings, is_warning);
        if (first == checked.findings.end()) continue;
        if (!warnings) {
            note.script = name;
            note.line = first->line;
            note.text = scripting::check::located(name, *first);
        }
        warnings += std::size_t(std::ranges::count_if(checked.findings, is_warning));
        ++scripts;
    }
    if (!warnings) return;
    note.text = "The script checker has " + (warnings == 1 ? std::string("a warning") : std::to_string(warnings) + " warnings") + " about " +
                (scripts == 1 ? std::string("one") : std::to_string(scripts)) + " of the scripts this Play started with" + (warnings == 1 ? ": " : ", the first: ") + note.text;
    script_output_.push_back(std::move(note));
}
Result<void> EditorSession::start_play(const SceneSnapshot &snapshot, const std::string &name) {
    runtime::PlaySession::Options options;
    options.host_poses = &poses_;
    options.timing = &timing_;
    options.scene = name;
    options.record_scripts = record_scripts_;
    // Ticks run on a stack of their own while the debugger could stop them, and as ever while it could not.
    options.keep_script_texts = true;
    options.tick_runner.run = [this](std::function<void()> tick) {
        if (debugger_.armed() && tick_fiber_.prepare()) return tick_fiber_.run(std::move(tick));
        tick();
        return true;
    };
    options.tick_runner.go_on = [this] { return tick_fiber_.go_on(); };
    const auto settings = project_settings();
    play_input_ = gameplay::effective_bindings(settings.input);
    play_highlight_ = settings.highlight;
    options.input = play_input_;
    std::string game_name = "Game";
    if (!project_.empty()) game_name = settings.name;
    else if (!document_.empty()) {
        const auto stem = document_.stem().u8string();
        game_name.assign(reinterpret_cast<const char *>(stem.data()), stem.size());
    }
    auto started = runtime::PlaySession::start(snapshot, content_, options);
    if (!started) return started.error();
    collect_play_warnings();
    play_ = std::move(started.value());
    attach_debugger();
    timing_before_run_ = timing_;
    ++play_runs_;
    play_scene_loads_ = 0;
    last_run_.reset();
    play_warnings_seen_ = 0;
    play_graph_issues_.clear(); // A new run's animation system binds afresh.
    play_start_ = snapshot;
    play_start_name_ = name;
    play_game_name_ = std::move(game_name);
    script_times_.clear();
    script_watch_ = {};
    script_errors_seen_ = 0;
    recent_script_errors_.clear();
    reload_changed_scripts(); // Notes the files' times, so a later change is seen.
    collect_script_messages();
    physics_error_.clear();
    ++play_sessions_;
    ++hides_revision_; // Another scene is shown.
    reconcile();
    return {};
}
Result<void> EditorSession::simulate() {
    if (auto free = not_stopped(); !free) return free;
    if (play_) return fail(ErrorCode::InvalidState, "Stop first");
    if (auto started = play(); !started) return started;
    ejected_ = simulating_ = true;
    return {};
}
Result<void> EditorSession::set_ejected(bool ejected) {
    if (auto free = not_stopped(); !free) return free;
    if (!play_) return fail(ErrorCode::InvalidState, "Nothing is running");
    ejected_ = ejected;
    if (!ejected) simulating_ = false; // Possessing turns a simulation into a run.
    return {};
}
Result<void> EditorSession::pause() {
    if (auto free = not_stopped(); !free) return free;
    if (!play_) return fail(ErrorCode::InvalidState, "Pause requires Play mode");
    play_->pause();
    return {};
}
Result<void> EditorSession::step() {
    if (auto free = not_stopped(); !free) return free;
    if (!play_ || !play_->paused()) return fail(ErrorCode::InvalidState, "Step requires paused Play mode");
    auto stepped = play_->step();
    if (play_->tick_unfinished()) note_stop();
    else {
        debugger_.forget_step(); // One that no script's line came for.
        after_ticks();
    }
    return stepped;
}
Result<void> EditorSession::stop() {
    if (!play_) return fail(ErrorCode::InvalidState, "Not in Play mode");
    replace_run(nullptr);
    play_graph_issues_.clear();
    play_start_ = {};
    play_start_name_.clear();
    play_game_name_.clear();
    script_times_.clear();
    physics_error_.clear();
    transaction_depth_ = 0; drag_start_.clear(); // A runtime transaction has nothing to finish.
    ejected_ = simulating_ = false;
    leave_play_instances();
    reconcile();
    return {};
}
Result<void> EditorSession::restart() {
    if (!play_) return fail(ErrorCode::InvalidState, "Not in Play mode");
    replace_run(nullptr);
    physics_error_.clear();
    transaction_depth_ = 0; drag_start_.clear();
    ejected_ = simulating_ = false;
    leave_play_instances();
    // The scene the run started from: a level a script loaded starts again, not the first one.
    const auto snapshot = std::move(play_start_);
    const auto name = std::move(play_start_name_);
    return start_play(snapshot, name);
}
gameplay::Game *EditorSession::game() const { return play_ && !script_stop() ? play_->game() : nullptr; }
const gameplay::Game *EditorSession::shown_game() const { return play_ ? play_->game() : nullptr; }
const gameplay::InteractionChooser *EditorSession::chooser() const { return play_ ? play_->chooser() : nullptr; }
void EditorSession::update(std::chrono::nanoseconds elapsed) {
    advance_effects(elapsed);
    advance_animations(elapsed);
    // Scripts changed on disk, by the Script Editor or another one, run again: paused or not (D8).
    if (play_ && play_->scripts() && elapsed.count() > 0 && (script_watch_ += elapsed) >= std::chrono::milliseconds(500)) {
        script_watch_ = {};
        reload_changed_scripts();
    }
    if (elapsed.count() > 0 && !script_stop() && (object_watch_ += elapsed) >= std::chrono::milliseconds(500)) {
        object_watch_ = {};
        watch_object_files();
    }
    if (!play_ || script_stop() || play_->paused() || elapsed.count() <= 0) return;
    const auto before = play_->ticks();
    play_->update(elapsed);
    if (play_->tick_unfinished()) return note_stop();
    if (play_->ticks() != before || play_->scene_requested()) after_ticks();
}
std::uint64_t EditorSession::runtime_ticks() const { return play_ ? play_->ticks() : 0; }
std::string EditorSession::play_scene() const { return play_ ? play_->scene_name() : std::string{}; }
std::string EditorSession::scene_name() const {
    if (document_.empty() || project_.empty()) return {};
    std::error_code ec;
    const auto inside = std::filesystem::relative(std::filesystem::absolute(document_, ec), std::filesystem::absolute(project_, ec), ec);
    if (ec || inside.empty()) return {};
    const auto text = inside.generic_u8string();
    std::string name(reinterpret_cast<const char *>(text.data()), text.size());
    const auto normalized = assets::normalize_asset_path(name);
    return normalized && normalized.value() == name && name.ends_with(".scene") ? name : std::string{};
}
void EditorSession::after_ticks() {
    keep_events(play_->take_events());
    collect_script_messages();
    physics_error_ = play_->physics_error();
    reconcile();
    place_breakpoints_if_changed(); // A script or module loaded meanwhile.
    if (auto asked = play_->take_scene_request()) load_play_scene(*asked);
}
void EditorSession::load_play_scene(const std::string &name) {
    // The open scene as it is in the editor, as Play would start it; any other as saved in the project.
    Result<SceneSnapshot> snapshot = fail(ErrorCode::NotFound, "");
    if (!name.empty() && name == scene_name()) snapshot = scene_.snapshot();
    else {
        std::ifstream stream(project_ / utf8_file(name), std::ios::binary);
        if (!stream) snapshot = fail(ErrorCode::NotFound, "it is not in the project " + project_.generic_string());
        else snapshot = read_scene_file(stream, project_ / utf8_file(name));
    }
    // A scene that cannot be had is the script's error to see, as the player logs it; the game goes on where it is.
    const auto refuse = [&](const std::string &why) {
        scripting::ScriptError error;
        error.message = "load_scene(\"" + name + "\"): " + why + "; the game goes on in this one";
        play_->report_issue(error.message);
        note_recent_script_error(error);
        script_errors_.push_back(std::move(error));
        ++script_errors_seen_;
    };
    if (!snapshot) {
        refuse("the scene cannot be read: " + snapshot.error().message);
        return;
    }
    // The new run first: should it not start, the old one goes on untouched. Then on_stop for the old one's scripts.
    auto next = runtime::PlaySession::load(*play_, snapshot.value(), name);
    if (!next) {
        refuse("the scene cannot start: " + next.error().message);
        return;
    }
    replace_run(std::move(next.value()));
    ++play_scene_loads_;
    play_warnings_seen_ = 0;
    play_graph_issues_.clear();
    play_start_ = std::move(snapshot.value());
    play_start_name_ = name;
    play_other_scene_ = true;
    leave_play_instances();
    play_other_scene_ = name != scene_name(); // For Stop, and for Restart, which starts this one again.
    // A new scene: new scripts to watch, and a new identity, so the renderer keeps nothing of the last one.
    script_times_.clear();
    script_watch_ = {};
    reload_changed_scripts();
    collect_script_messages();
    physics_error_.clear();
    ++play_sessions_;
    reconcile();
}
void EditorSession::sync_physics() {
    if (!play_) (void)edit_physics_->sync(scene_); // Only fails off the owner thread.
}
const physics::ScenePhysics &EditorSession::physics_bridge() const { return play_ ? play_->physics() : *edit_physics_; }
EntityId EditorSession::pick(const renderer::FrameSnapshot &frame, double x, double y) const { return pick_object(frame, x, y).entity; }
EditorSession::Picked EditorSession::pick_object(const renderer::FrameSnapshot &frame, double x, double y) const {
    const auto inv = glm::inverse(glm::make_mat4(frame.camera.projection.matrix.data()) * glm::make_mat4(frame.camera.view.matrix.data()));
    auto a = inv * glm::dvec4(x, y, -1, 1), b = inv * glm::dvec4(x, y, 1, 1);
    a /= a.w; b /= b.w;
    const auto segment = glm::dvec3(b - a);
    const double length = glm::length(segment);
    const auto direction = segment / length;
    // A locked entity cannot be picked, and what is behind it can.
    const auto found = cast_ray(frame, {a.x, a.y, a.z}, {direction.x, direction.y, direction.z}, length, play_ ? std::set<EntityId>{} : view_state_.locked);
    return {found.entity, found.instance};
}
Result<ImportedAsset> EditorSession::finish_import(const assets::PreparedImport &prepared) {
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
    auto id = content_.database()->commit_import(prepared);
    if (!id) return id.error();
    content_.forget_resolved(); // A reference that was missing may exist now.
    const auto meta = content_.database()->find(id.value());
    ImportedAsset imported{id.value(), meta->path, meta->type, {}};
    if (prepared.mesh) imported.warnings = prepared.mesh->warnings;
    return imported;
}
std::uint64_t EditorSession::begin_import(const std::filesystem::path &file) {
    // std::async: the worker touches only its own copy of the path; the catalogue is left to poll_imports().
    imports_.push_back(std::async(std::launch::async, [file] { return assets::prepare_import(file); }).share());
    import_sources_.push_back(file);
    import_ids_.push_back(next_import_id_);
    return next_import_id_++;
}
bool EditorSession::cancel_import(std::uint64_t id) {
    if (std::ranges::find(import_ids_, id) == import_ids_.end()) return false;
    cancelled_imports_.insert(id);
    return true;
}
std::vector<FinishedImport> EditorSession::poll_imports() {
    std::vector<FinishedImport> finished;
    if (script_stop()) return finished; // They change the project's assets: once the script goes on.
    for (std::size_t i = 0; i < imports_.size();) {
        if (imports_[i].wait_for(std::chrono::seconds(0)) != std::future_status::ready) { ++i; continue; }
        const auto &decoded = imports_[i].get();
        const auto id = import_ids_[i];
        if (cancelled_imports_.erase(id)) finished.push_back({import_sources_[i], fail(ErrorCode::InvalidState, "Cancelled"), id, true});
        else if (decoded) finished.push_back({import_sources_[i], finish_import(decoded.value()), id});
        else finished.push_back({import_sources_[i], decoded.error(), id});
        imports_.erase(imports_.begin() + std::ptrdiff_t(i));
        import_sources_.erase(import_sources_.begin() + std::ptrdiff_t(i));
        import_ids_.erase(import_ids_.begin() + std::ptrdiff_t(i));
    }
    return finished;
}
std::vector<FinishedImport> EditorSession::wait_for_imports() {
    for (const auto &import : imports_) import.wait();
    return poll_imports();
}
package::PackageFolder EditorSession::inspect_package_folder(const std::filesystem::path &folder) const {
    return package::inspect_package_folder(folder, project_);
}
Result<void> EditorSession::begin_package(const std::filesystem::path &folder) {
    if (auto free = not_stopped(); !free) return free;
    if (project_.empty()) return fail(ErrorCode::InvalidState, "No project is open");
    if (package_job_) return fail(ErrorCode::InvalidState, "A package is being made already");
    if (folder.empty()) return fail(ErrorCode::InvalidArgument, "Choose a folder to package into");
    auto &job = package_job_.emplace();
    // The worker has its own copies of everything: it reads the project's files as saved, and nothing of the session.
    job.result = std::async(std::launch::async, [project = project_, settings = project_settings(), kit = player_kit_, folder, progress = job.progress] {
        FinishedPackage finished{folder, settings.name};
        const auto plan = package::plan_package(project, settings, kit);
        finished.problems = plan.problems;
        finished.script_findings = plan.cook.script_findings;
        finished.notes = plan.cook.notes;
        if (progress->cancel) {
            finished.cancelled = true;
            finished.result = fail(ErrorCode::InvalidState, std::string(package::package_cancelled));
            return finished;
        }
        finished.result = package::write_package(plan, folder, progress.get());
        // Cancelled only when Cancel stopped it: another failure after it was pressed is that failure.
        finished.cancelled = !finished.result && finished.result.error().message == package::package_cancelled;
        return finished;
    });
    return {};
}
double EditorSession::package_progress() const {
    if (!package_job_) return -1;
    const auto total = package_job_->progress->total.load();
    return total ? std::min(1.0, double(package_job_->progress->done.load()) / double(total)) : -1;
}
void EditorSession::cancel_package() {
    if (package_job_) package_job_->progress->cancel = true;
}
std::optional<FinishedPackage> EditorSession::poll_package() {
    if (!package_job_ || package_job_->result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return std::nullopt;
    auto finished = package_job_->result.get();
    package_job_.reset();
    return finished;
}
std::optional<FinishedPackage> EditorSession::wait_for_package() {
    if (!package_job_) return std::nullopt;
    package_job_->result.wait();
    return poll_package();
}
std::set<assets::AssetId> EditorSession::referenced_assets() {
    std::set<assets::AssetId> used;
    content_.add_references(scene_, used);
    if (play_) content_.add_references(play_->scene(), used);
    for (const auto &[id, draft] : material_drafts_) { (void)draft; used.insert(id); }
    for (const auto &[id, draft] : effect_drafts_) { (void)draft; used.insert(id); }
    return used;
}
std::size_t EditorSession::release_unused_assets() {
    if (!content_.database()) return 0;
    const auto freed = content_.release_unused(referenced_assets());
    assets_released_ += freed;
    return freed;
}
Result<assets::AssetId> EditorSession::create_material(const std::string &name, const assets::MaterialData &data) {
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
    auto id = content_.database()->create_material("materials/" + name + ".material", data);
    if (id) content_.forget_resolved();
    return id;
}
Result<assets::AssetId> EditorSession::duplicate_material(assets::AssetId id) {
    const auto data = material(id);
    const auto meta = content_.database() ? content_.database()->find(id) : std::nullopt;
    if (!data || !meta) return fail(ErrorCode::NotFound, "Material is not in the asset folder");
    const auto stem = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(meta->path.data()), meta->path.size())).stem().u8string();
    return create_material(std::string(reinterpret_cast<const char *>(stem.data()), stem.size()) + " copy", *data);
}
std::optional<assets::MaterialData> EditorSession::material(assets::AssetId id) const { return content_.material(id); }
Result<void> EditorSession::preview_material(assets::AssetId id, const assets::MaterialData &data) {
    if (auto free = not_stopped(); !free) return free;
    if (auto valid = assets::validate_material(data); !valid) return valid;
    if (!content_.database() || !content_.database()->find(id)) return fail(ErrorCode::NotFound, "Material is not in the asset folder");
    material_drafts_[id] = data;
    forget_materials();
    return {};
}
Result<void> EditorSession::save_material(assets::AssetId id, const assets::MaterialData &data) {
    if (auto free = not_stopped(); !free) return free;
    if (!content_.database()) return fail(ErrorCode::NotFound, "Material is not in the asset folder");
    auto saved_value = content_.database()->load_material(id);
    if (!saved_value) return saved_value.error();
    const assets::MaterialData before = *saved_value.value().data;
    if (auto saved = content_.database()->save_material(id, data); !saved) return saved;
    material_drafts_.erase(id);
    forget_materials();
    if (before != data) {
        const auto meta = content_.database()->find(id);
        const auto stem = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(meta->path.data()), meta->path.size())).stem().u8string();
        undo_steps_.push_back({"Edit Material " + std::string(reinterpret_cast<const char *>(stem.data()), stem.size()), MaterialEdit{id, before, data}, std::nullopt, false});
        redo_steps_.clear();
        bus_.discard_redo();
        cap_asset_steps("material edits", [](const HistoryStep &step) { return step.material.has_value(); });
    }
    return {};
}
Result<assets::AssetId> EditorSession::create_effect(const std::string &name, const assets::EffectData &data) {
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
    auto id = content_.database()->create_effect("effects/" + name + ".effect", data);
    if (id) content_.forget_resolved();
    return id;
}
std::optional<assets::EffectData> EditorSession::effect(assets::AssetId id) const { return content_.effect(id); }
Result<void> EditorSession::preview_effect(assets::AssetId id, const assets::EffectData &data) {
    if (auto free = not_stopped(); !free) return free;
    if (auto valid = assets::validate_effect(data); !valid) return valid;
    const auto meta = content_.database() ? content_.database()->find(id) : std::nullopt;
    if (!meta || meta->type != assets::AssetType::Effect) return fail(ErrorCode::NotFound, "Effect is not in the asset folder");
    effect_drafts_[id] = data;
    return {};
}
Result<void> EditorSession::save_effect(assets::AssetId id, const assets::EffectData &data) {
    if (auto free = not_stopped(); !free) return free;
    if (!content_.database()) return fail(ErrorCode::NotFound, "Effect is not in the asset folder");
    auto saved_value = content_.database()->load_effect(id);
    if (!saved_value) return saved_value.error();
    const assets::EffectData before = *saved_value.value().data;
    if (auto saved = content_.database()->save_effect(id, data); !saved) return saved;
    effect_drafts_.erase(id);
    if (before != data) {
        const auto meta = content_.database()->find(id);
        const auto stem = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(meta->path.data()), meta->path.size())).stem().u8string();
        HistoryStep step{"Edit Effect " + std::string(reinterpret_cast<const char *>(stem.data()), stem.size()), std::nullopt, std::nullopt, false, EffectEdit{id, before, data}};
        undo_steps_.push_back(std::move(step));
        redo_steps_.clear();
        bus_.discard_redo();
        cap_asset_steps("effect edits", [](const HistoryStep &s) { return s.effect.has_value(); });
    }
    return {};
}
void EditorSession::discard_effect_draft(assets::AssetId id) {
    if (!script_stop()) effect_drafts_.erase(id);
}
Result<commands::Receipt> EditorSession::assign_effect(EntityId id, assets::AssetId asset) {
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    const auto meta = content_.database() ? content_.database()->find(asset) : std::nullopt;
    if (!meta) return fail(ErrorCode::NotFound, "Effect is not in the asset folder");
    if (meta->type != assets::AssetType::Effect) return fail(ErrorCode::InvalidArgument, meta->path + " is not a particle effect");
    auto emitter = record->components.emitter.value_or(ParticleEmitterComponent{});
    emitter.effect = reference(*meta);
    return execute(commands::SetParticleEmitter{id, emitter}, "Assign Effect");
}
Result<assets::AssetId> EditorSession::create_script(const std::string &name) {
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
    auto id = content_.database()->create_script("Scripts/" + name + ".lua", script_template);
    if (id) content_.forget_resolved();
    return id;
}
Result<scripting::ScriptInfo> EditorSession::script_info(assets::AssetId id) const {
    const auto meta = content_.database() ? content_.database()->find(id) : std::nullopt;
    if (!meta) return fail(ErrorCode::NotFound, "The script is not in the asset folder");
    if (meta->type != assets::AssetType::Script) return fail(ErrorCode::InvalidArgument, meta->path + " is not a script");
    std::error_code ec;
    const auto written = std::filesystem::last_write_time(asset_folder() / utf8_file(meta->path), ec);
    if (ec) return fail(ErrorCode::NotFound, meta->path + " cannot be read: " + ec.message());
    auto &entry = script_infos_[id.value];
    // A move keeps the file's time, but changes the name the script is known by.
    if (!entry.read || entry.written != written || entry.path != meta->path) {
        entry = {written, meta->path, true, std::nullopt, std::nullopt};
        // By package name, as Play will load it; the path when the name is not known yet.
        const std::string name = package_name_of(id);
        auto read = scripting::inspect_script(name.empty() ? std::string(game_mount) + "/" + meta->path : name, scripting::package_loader(packages()));
        if (read) entry.info = std::move(read.value());
        else entry.error = read.error();
    }
    if (entry.error) return *entry.error;
    return *entry.info;
}
ScriptValue EditorSession::scene_value(const scripting::Value &value) const {
    return scripting::to_scene_value(value, [this](const scripting::AssetRef &asset) -> AssetRef {
        if (!content_.database()) return {};
        if (asset.id)
            if (const auto meta = content_.database()->find(assets::AssetId{asset.id})) return reference(*meta);
        if (!asset.name.empty())
            if (const auto found = resolve_package(asset.name))
                if (const auto meta = content_.database()->find(found.value().id)) return reference(*meta);
        return {};
    });
}
scripting::Value EditorSession::script_value(const ScriptValue &value) const {
    return scripting::to_script_value(value, [this](const AssetRef &ref) {
        const auto name = package_name_of(assets::AssetId{ref.id});
        return name.empty() ? ref.path : name;
    });
}
Result<commands::Receipt> EditorSession::assign_script(EntityId id, assets::AssetId asset) {
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    auto script = record->components.script.value_or(ScriptComponent{});
    if (asset.is_null()) {
        script.script = {};
    } else {
        const auto meta = content_.database() ? content_.database()->find(asset) : std::nullopt;
        if (!meta) return fail(ErrorCode::NotFound, "The script is not in the asset folder");
        if (meta->type != assets::AssetType::Script) return fail(ErrorCode::InvalidArgument, meta->path + " is not a script");
        script.script = reference(*meta);
    }
    return execute(commands::SetScript{id, std::move(script)}, "Assign Script");
}
Result<commands::Receipt> EditorSession::set_script_property(EntityId id, const std::string &name, const ScriptValue &value) {
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    if (!record->components.script) return fail(ErrorCode::InvalidState, record->name + " has no Script component");
    auto script = *record->components.script;
    // The default, when the script can be read: a value equal to it is not kept, so the entity follows the default.
    std::optional<ScriptValue> standard;
    if (!script.script.empty())
        if (const auto info = script_info(assets::AssetId{script.script.id}))
            if (const auto *declared = info.value().property(name)) {
                if (declared->default_value.index() != value.index())
                    return fail(ErrorCode::InvalidArgument, "'" + name + "' is a " + scripting::to_string(scripting::type_of(declared->default_value)) + " property");
                standard = scene_value(declared->default_value);
            }
    std::erase_if(script.properties, [&](const ScriptProperty &p) { return p.name == name; });
    if (!standard || *standard != value) {
        // Kept in name order, so a scene file changes only where a value did.
        const auto at = std::ranges::find_if(script.properties, [&](const ScriptProperty &p) { return p.name > name; });
        script.properties.insert(at, ScriptProperty{name, value});
    }
    if (script == *record->components.script) return commands::Receipt{scene_revision(), {}, 0};
    return execute(commands::SetScript{id, std::move(script)}, "Change " + name);
}
Result<commands::Receipt> EditorSession::reset_script_property(EntityId id, const std::string &name) {
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    if (!record->components.script || !record->components.script->find(name))
        return fail(ErrorCode::NotFound, record->name + " has no value of its own for '" + name + "'");
    auto script = *record->components.script;
    std::erase_if(script.properties, [&](const ScriptProperty &p) { return p.name == name; });
    return execute(commands::SetScript{id, std::move(script)}, "Reset " + name);
}
void EditorSession::discard_material_draft(assets::AssetId id) {
    if (script_stop()) return;
    if (material_drafts_.erase(id)) forget_materials();
}
Result<commands::Receipt> EditorSession::assign_material(EntityId id, assets::AssetId asset, std::optional<std::uint32_t> slot) {
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    AssetRef ref;
    if (!asset.is_null()) {
        const auto meta = content_.database() ? content_.database()->find(asset) : std::nullopt;
        if (!meta) return fail(ErrorCode::NotFound, "Material is not in the asset folder");
        if (meta->type != assets::AssetType::Material) return fail(ErrorCode::InvalidArgument, meta->path + " is not a material");
        ref = reference(*meta);
    }
    auto mesh = record->components.mesh.value_or(MeshComponent{});
    if (!slot) {
        mesh.material = ref;
        mesh.color = {1, 1, 1};
    } else {
        auto &slots = mesh.material_slots;
        const auto at = std::lower_bound(slots.begin(), slots.end(), *slot, [](const MaterialSlot &item, std::uint32_t value) { return item.slot < value; });
        const bool exists = at != slots.end() && at->slot == *slot;
        if (ref.empty()) { if (exists) slots.erase(at); }
        else if (exists) at->material = ref;
        else slots.insert(at, MaterialSlot{*slot, ref});
    }
    return execute(commands::SetMesh{id, mesh}, "Assign Material");
}
renderer::MaterialHandle EditorSession::material_handle(assets::AssetId id) {
    const auto meta = content_.database() ? content_.database()->find(id) : std::nullopt;
    if (!meta || meta->type != assets::AssetType::Material) return {};
    return resolve(reference(*meta), assets::AssetType::Material).material;
}
std::size_t EditorSession::mesh_part_count(const MeshComponent &mesh) {
    const auto data = model(mesh.mesh_asset);
    return data && !data->submeshes.empty() ? data->submeshes.size() : 1;
}
EnvironmentComponent EditorSession::environment() const {
    if (const auto id = environment_entity()) return *scene().view(id)->get<EnvironmentComponent>();
    return {};
}
EntityId EditorSession::environment_entity() const {
    return shown_lists().environment;
}
Result<commands::Receipt> EditorSession::set_environment(const EnvironmentComponent &environment) {
    if (const auto id = environment_entity()) return execute(commands::SetEnvironment{id, environment});
    Components components;
    components.environment = environment;
    return execute(commands::CreateEntity{"Environment", Transform{}, 0, 0, std::move(components)}, "Add Environment");
}
EnvironmentComponent EditorSession::outdoor_environment() { return {}; }
EnvironmentComponent EditorSession::indoor_environment() {
    EnvironmentComponent e;
    e.sky_color = {0.55, 0.53, 0.5};
    e.horizon_color = {0.45, 0.43, 0.4};
    e.ground_color = {0.2, 0.18, 0.16};
    e.intensity = 90;
    e.show_skybox = false;
    e.ev100 = 6;
    e.shadow_distance = 30;
    return e;
}
double EditorSession::point_light_lumens(double ev100) { return 3000 * std::pow(2.0, ev100 - 6); }
Result<commands::Receipt> EditorSession::create_preset_lights(bool outdoor) {
    Components components;
    LightComponent light;
    Transform t;
    if (outdoor) {
        light.type = LightType::Directional;
        light.intensity = 90000;
        light.color = {1, 0.96, 0.88};
        light.cast_shadows = true;
        const glm::dquat q(glm::radians(glm::dvec3(-52, 35, 0)));
        t.rotation = {q.x, q.y, q.z, q.w};
        t.position = {0, 8, 0};
    } else {
        light.type = LightType::Spot;
        light.intensity = point_light_lumens(6);
        light.range = 15;
        light.cast_shadows = true;
        const glm::dquat q(glm::radians(glm::dvec3(-90, 0, 0)));
        t.rotation = {q.x, q.y, q.z, q.w};
        t.position = {0, 4, 0};
    }
    components.light = light;
    return execute(commands::CreateEntity{outdoor ? "Sun" : "Key Light", t, 0, 0, std::move(components)}, outdoor ? "Add Sun" : "Add Key Light");
}
Result<void> EditorSession::open_project(const std::filesystem::path &root) {
    if (auto free = not_stopped(); !free) return free;
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec)) return fail(ErrorCode::NotFound, "Project folder not found: " + root.generic_string());
    if (const auto settings = runtime::read_project_settings(root); settings && settings.value().engine_release > runtime::current_engine_release)
        return fail(ErrorCode::InvalidState, "'" + settings.value().name + "' was saved by a newer engine (release " + std::to_string(settings.value().engine_release) +
                                                 "); this editor is release " + std::to_string(runtime::current_engine_release) + " and would lose what it does not know");
    if (project_ != root) {
        clear_script_breakpoints(); // They name the old project's scripts.
        forget_debugging(BreakpointOwner::Agent); // Its switch too: the client may be gone, and the person has no way to turn it off.
    }
    project_ = root;
    poses_.clear(); // Joint orders belong to the old project's models.
    // Material and effect edits belong to the old project's files.
    material_drafts_.clear();
    effect_drafts_.clear();
    object_drafts_.clear();
    object_times_.clear();
    spot_drag_.reset();
    stand_ins_.clear();
    ++objects_revision_;
    const auto of_an_asset = [](const HistoryStep &step) { return step.material.has_value() || step.effect.has_value() || step.events.has_value() || step.object.has_value(); };
    std::erase_if(undo_steps_, of_an_asset);
    std::erase_if(redo_steps_, of_an_asset);
    edit_particles_ = effects::ParticleSystem(1);
    edit_animation_ = animation::AnimationSystem();
    edit_graph_issues_.clear();
    recent_events_.clear();
    // Its catalogue, package names, and the skeletons and clips of the old project's models, start afresh.
    return content_.open(asset_folder());
}
runtime::ProjectSettings EditorSession::project_settings() const {
    if (auto read = runtime::read_project_settings(project_)) return read.value();
    return runtime::default_project_settings(project_, document_);
}
bool EditorSession::has_project_settings() const { return !project_.empty() && runtime::read_project_settings(project_); }
std::string EditorSession::project_settings_problem() const {
    if (project_.empty()) return "No project is open";
    const auto read = runtime::read_project_settings(project_);
    return read || read.error().code == ErrorCode::NotFound ? std::string{} : read.error().message;
}
Result<void> EditorSession::save_project_settings(const runtime::ProjectSettings &settings) {
    if (auto free = not_stopped(); !free) return free;
    if (project_.empty()) return fail(ErrorCode::InvalidState, "No project is open");
    auto stamped = settings;
    stamped.engine_release = std::max(stamped.engine_release, runtime::current_engine_release);
    return runtime::save_project_settings(project_, stamped);
}
std::vector<std::string> EditorSession::project_scenes() const { return project_.empty() ? std::vector<std::string>{} : runtime::project_scene_files(project_); }
namespace {
std::filesystem::path from_utf8(const std::string &text) { return std::filesystem::path(std::u8string(text.begin(), text.end())); }
std::string to_utf8(const std::filesystem::path &path) {
    const auto text = path.generic_u8string();
    return std::string(reinterpret_cast<const char *>(text.data()), text.size());
}
} // namespace
runtime::HordeDrawStats EditorSession::horde_drawn() const { return play_ ? play_->horde_drawing().stats() : runtime::HordeDrawStats{}; }
std::vector<EditorSession::HordeGuide> EditorSession::horde_guides() const {
    std::vector<HordeGuide> guides;
    for (const auto spawner : shown_lists().spawners) {
        const auto behaviors = scene().view(spawner)->behaviors();
        const auto behavior = std::ranges::find_if(behaviors, [](const BehaviorComponent &b) { return b.type == "horde_spawner"; });
        const auto value = [&](std::string_view key, double fallback) {
            for (const auto &[k, v] : behavior->values)
                if (k == key) return v;
            return fallback;
        };
        const auto world = drawn_world(spawner);
        if (!world) continue;
        const auto at = [](const WorldTransform &w) { return physics::Vec3{float(w.matrix[12]), float(w.matrix[13]) + 0.05f, float(w.matrix[14])}; };
        HordeGuide guide;
        guide.spawner = spawner;
        const auto centre = at(*world);
        const auto circle = [&](physics::Vec3 c, float radius) {
            constexpr int segments = 24;
            for (int i = 0; i < segments; ++i) {
                const double a0 = 2 * std::numbers::pi * i / segments, a1 = 2 * std::numbers::pi * (i + 1) / segments;
                guide.lines.push_back({{c.x + radius * float(std::cos(a0)), c.y, c.z + radius * float(std::sin(a0))},
                                       {c.x + radius * float(std::cos(a1)), c.y, c.z + radius * float(std::sin(a1))}});
            }
        };
        const float scatter = std::max(float(value("scatter", 1.5)), 0.25f); // Drawn at least this big, to be seen.
        std::vector<physics::Vec3> points;
        if (const auto *children = scene().children_of(spawner))
            for (const auto child : *children)
                if (const auto w = drawn_world(child)) points.push_back(at(*w));
        const float ax = float(std::max(value("area_x", 0), 0.0)), az = float(std::max(value("area_z", 0), 0.0));
        std::string where;
        if (!points.empty()) {
            for (const auto &p : points) {
                guide.lines.push_back({centre, p});
                circle(p, scatter);
            }
            where = std::to_string(points.size()) + (points.size() == 1 ? " point" : " points");
        } else if (ax > 0 || az > 0) {
            const physics::Vec3 c[4]{{centre.x - ax, centre.y, centre.z - az}, {centre.x + ax, centre.y, centre.z - az},
                                     {centre.x + ax, centre.y, centre.z + az}, {centre.x - ax, centre.y, centre.z + az}};
            for (int i = 0; i < 4; ++i) guide.lines.push_back({c[i], c[(i + 1) % 4]});
            where = "an area";
        } else {
            circle(centre, scatter);
            where = "itself";
        }
        guide.label_at = {centre.x, centre.y + 2.1f, centre.z};
        char rate[32];
        // As the game reads them (game.cpp, parse_horde): a rate of at least 0, at most 4096 alive.
        std::snprintf(rate, sizeof rate, "%g", std::max(value("rate", 2), 0.0));
        guide.label = std::string(rate) + "/s, " + std::to_string(int(std::clamp(value("max_alive", 60), 0.0, 4096.0))) + " at most, at " + where +
                      (value("active", 1) != 0 ? "" : " (off)");
        guides.push_back(std::move(guide));
    }
    return guides;
}
EditorSession::HordeStats EditorSession::horde_stats() const {
    HordeStats stats;
    const auto *g = shown_game();
    const auto *h = g ? g->horde() : nullptr;
    if (!h) return stats;
    stats.playing = true;
    stats.alive = h->alive();
    stats.agents = h->size();
    const auto counters = g->counters();
    stats.hits = counters.horde_hits;
    stats.kills = counters.horde_kills;
    stats.attacks = counters.horde_attacks;
    stats.step_ms = h->stats().step_ms;
    stats.flow_ms = h->stats().flow_ms;
    const auto &entities = g->horde_spawners();
    for (std::uint32_t i = 0; i < h->spawner_count() && i < entities.size(); ++i) {
        HordeSpawnerStats s;
        s.spawner = entities[i];
        const auto record = scene().inspect(entities[i]);
        s.name = record ? record->name : std::to_string(entities[i]);
        s.active = h->spawner(i).active;
        s.alive = h->alive_from(i);
        s.spawned = h->spawned_from(i);
        s.max_alive = h->spawner(i).max_alive;
        s.total = h->spawner(i).total;
        stats.spawners.push_back(std::move(s));
    }
    stats.drawn = horde_drawn();
    return stats;
}
std::string EditorSession::horde_clip(EntityId spawner, horde::Clip kind) const { return play_ ? play_->horde_drawing().clip_for(spawner, kind) : std::string(); }
std::filesystem::path EditorSession::project_scene_path(const std::string &scene) const { return project_ / from_utf8(scene); }
Result<void> EditorSession::set_start_scene(const std::string &scene) {
    if (project_.empty()) return fail(ErrorCode::InvalidState, "No project is open");
    const auto scenes = project_scenes();
    if (std::ranges::find(scenes, scene) == scenes.end()) return fail(ErrorCode::NotFound, "'" + scene + "' is not a scene in this project");
    auto settings = project_settings();
    settings.start_scene = scene;
    std::erase(settings.package_scenes, scene); // The start scene is always packaged.
    return save_project_settings(settings);
}
Result<std::string> EditorSession::duplicate_scene(const std::string &scene) {
    if (auto free = not_stopped(); !free) return free.error();
    if (project_.empty()) return fail(ErrorCode::InvalidState, "No project is open");
    const auto from = project_scene_path(scene);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(from, ec)) return fail(ErrorCode::NotFound, "'" + scene + "' is not there");
    const auto stem = from.stem().u8string();
    for (int n = 1; n < 1000; ++n) {
        std::u8string name = stem + u8" copy";
        if (n > 1) { const auto number = std::to_string(n); name += u8" " + std::u8string(number.begin(), number.end()); }
        const auto to = from.parent_path() / std::filesystem::path(name + u8".scene");
        if (std::filesystem::exists(to, ec)) continue;
        if (!std::filesystem::copy_file(from, to, ec) || ec) return fail(ErrorCode::Internal, "Cannot copy '" + scene + "': " + ec.message());
        return to_utf8(std::filesystem::relative(to, project_, ec));
    }
    return fail(ErrorCode::InvalidState, "Too many copies of '" + scene + "'");
}
Result<std::string> EditorSession::rename_scene(const std::string &scene, const std::string &new_name) {
    if (auto free = not_stopped(); !free) return free.error();
    if (project_.empty()) return fail(ErrorCode::InvalidState, "No project is open");
    std::string name = new_name;
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.pop_back();
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.front()))) name.erase(name.begin());
    if (name.empty()) return fail(ErrorCode::InvalidArgument, "A scene needs a name");
    if (name.find_first_of("/\\:*?\"<>|") != std::string::npos) return fail(ErrorCode::InvalidArgument, "A scene's name cannot hold / \\ : * ? \" < > or |");
    if (name.size() < 6 || name.substr(name.size() - 6) != ".scene") name += ".scene";
    const auto from = project_scene_path(scene);
    const auto to = from.parent_path() / from_utf8(name);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(from, ec)) return fail(ErrorCode::NotFound, "'" + scene + "' is not there");
    if (std::filesystem::exists(to, ec) && !std::filesystem::equivalent(from, to, ec)) return fail(ErrorCode::Conflict, "There is already a scene called '" + name + "' there");
    std::filesystem::rename(from, to, ec);
    if (ec) return fail(ErrorCode::Internal, "Cannot rename '" + scene + "': " + ec.message());
    const std::string renamed = to_utf8(std::filesystem::relative(to, project_, ec));
    if (!document_.empty() && std::filesystem::absolute(document_, ec).lexically_normal() == std::filesystem::absolute(from, ec).lexically_normal()) move_document(to);
    if (has_project_settings()) {
        auto settings = project_settings();
        bool changed = false;
        if (settings.start_scene == scene) { settings.start_scene = renamed; changed = true; }
        for (auto &packaged : settings.package_scenes) if (packaged == scene) { packaged = renamed; changed = true; }
        if (changed) if (auto saved = save_project_settings(settings); !saved) return saved.error();
    }
    return renamed;
}
Result<void> EditorSession::delete_scene(const std::string &scene, bool recycle) {
    if (auto free = not_stopped(); !free) return free;
    if (project_.empty()) return fail(ErrorCode::InvalidState, "No project is open");
    if (scene == scene_name()) return fail(ErrorCode::InvalidState, "'" + scene + "' is open; open another scene first");
    if (has_project_settings() && project_settings().start_scene == scene)
        return fail(ErrorCode::InvalidState, "'" + scene + "' is the scene the game starts with; choose another start scene first");
    const auto path = project_scene_path(scene);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return fail(ErrorCode::NotFound, "'" + scene + "' is not there");
#ifdef _WIN32
    if (!recycle) {
        if (!std::filesystem::remove(path, ec) || ec) return fail(ErrorCode::Internal, "Cannot delete '" + scene + "': " + ec.message());
    } else {
    // The Recycle Bin, so a mistake can be undone from Explorer. The list ends with two nulls.
    std::wstring from = std::filesystem::absolute(path, ec).wstring();
    from.push_back(L'\0');
    from.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT;
    if (SHFileOperationW(&op) != 0 || op.fAnyOperationsAborted) return fail(ErrorCode::Internal, "Cannot move '" + scene + "' to the Recycle Bin");
    }
#else
    (void)recycle;
    if (!std::filesystem::remove(path, ec) || ec) return fail(ErrorCode::Internal, "Cannot delete '" + scene + "': " + ec.message());
#endif
    if (has_project_settings()) {
        auto settings = project_settings();
        if (std::erase(settings.package_scenes, scene) > 0) if (auto saved = save_project_settings(settings); !saved) return saved.error();
    }
    return {};
}
std::filesystem::path EditorSession::project_of(const std::filesystem::path &scene_file) {
    std::error_code ec;
    auto folder = std::filesystem::absolute(scene_file, ec).lexically_normal().parent_path();
    if (ec) return {};
    while (!folder.empty()) {
        if (std::filesystem::is_directory(folder / "Assets", ec)) return folder;
        auto up = folder.parent_path();
        if (up == folder) break; // The root.
        folder = std::move(up);
    }
    return {};
}
Result<ImportedAsset> EditorSession::import_asset(const std::filesystem::path &file) {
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
    auto id = content_.database()->import_file(file);
    if (!id) return id.error();
    content_.forget_resolved(); // A reference that was missing may exist now.
    const auto meta = content_.database()->find(id.value());
    ImportedAsset imported{id.value(), meta->path, meta->type, {}};
    if (meta->type == assets::AssetType::Mesh) {
        if (auto mesh = content_.database()->load_mesh(id.value())) imported.warnings = mesh.value().data->warnings;
    }
    return imported;
}
Result<void> EditorSession::rescan_assets() {
    if (auto free = not_stopped(); !free) return free;
    if (project_.empty()) return fail(ErrorCode::InvalidState, "No project is open");
    if (!content_.database()) return open_project(project_);
    if (auto scanned = content_.database()->scan(); !scanned) return scanned.error();
    content_.forget_resolved();
    object_files_changed();
    return {};
}
Result<void> EditorSession::reload_asset(assets::AssetId id) {
    if (auto free = not_stopped(); !free) return free;
    if (!content_.database()) return fail(ErrorCode::NotFound, "No asset folder");
    auto reloaded = content_.database()->reload(id);
    content_.forget_resolved();
    object_files_changed(); // A model or an image may be what one names.
    return reloaded;
}
std::vector<assets::AssetMetadata> EditorSession::assets() const { return content_.database() ? content_.database()->assets() : std::vector<assets::AssetMetadata>{}; }
std::vector<assets::AssetIssue> EditorSession::asset_issues() const {
    if (!content_.database()) return {};
    const auto issues = content_.database()->issues();
    return {issues.begin(), issues.end()};
}
assets::AssetState EditorSession::asset_state(assets::AssetId id) const { return content_.database() ? content_.database()->state(id) : assets::AssetState::Unknown; }
Result<commands::Receipt> EditorSession::assign_asset(EntityId id, assets::AssetId asset) {
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    const auto meta = content_.database() ? content_.database()->find(asset) : std::nullopt;
    if (!meta) return fail(ErrorCode::NotFound, "Asset is not in the asset folder");
    if (meta->type == assets::AssetType::Object) return fail(ErrorCode::InvalidArgument, meta->path + " is an object file, not a model or an image");
    auto mesh = record->components.mesh.value_or(MeshComponent{});
    mesh.color = {1, 1, 1};
    (meta->type == assets::AssetType::Mesh ? mesh.mesh_asset : mesh.texture) = reference(*meta);
    return execute(commands::SetMesh{id, mesh}, "Assign " + std::string(assets::to_string(meta->type)));
}
Result<commands::Receipt> EditorSession::place_asset(assets::AssetId asset) { return place_asset_at(asset, {}); }
Result<commands::Receipt> EditorSession::place_asset_at(assets::AssetId asset, const Vec3 &point) {
    const auto meta = content_.database() ? content_.database()->find(asset) : std::nullopt;
    if (!meta) return fail(ErrorCode::NotFound, "Asset is not in the asset folder");
    const auto stem_of = [&] {
        const auto stem = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(meta->path.data()), meta->path.size())).stem().u8string();
        return trimmed_name(std::string(reinterpret_cast<const char *>(stem.data()), stem.size()));
    };
    if (meta->type == assets::AssetType::Effect) {
        // An emitter a little above the point, so a fountain is not born inside the floor.
        Components components;
        components.emitter = ParticleEmitterComponent{reference(*meta)};
        Transform t; t.position = {point.x, point.y + 0.05, point.z};
        auto name = stem_of();
        const auto label = "Place " + name;
        auto result = execute(commands::CreateEntity{std::move(name), t, 0, 0, std::move(components)}, label);
        if (result) selection_.set(result.value().created.front());
        return result;
    }
    if (meta->type == assets::AssetType::Object) return place_object_at(asset, point);
    if (meta->type != assets::AssetType::Mesh) return fail(ErrorCode::InvalidArgument, meta->path + " is not a model or an effect; assign it to an entity instead");
    const AssetRef ref = reference(*meta);
    const auto data = model(ref);
    if (!data) return fail(ErrorCode::ParseError, resolve(ref, assets::AssetType::Mesh).problem);
    MeshComponent mesh;
    mesh.color = {1, 1, 1};
    mesh.mesh_asset = ref;
    Transform t; t.position = {point.x, point.y - double(data->bounds.min[1]), point.z};
    const auto stem = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(meta->path.data()), meta->path.size())).stem().u8string();
    auto name = trimmed_name(std::string(reinterpret_cast<const char *>(stem.data()), stem.size()));
    const auto label = "Place " + name;
    Components components{mesh, {}, {}};
    // A model with animations plays its first one, as it would be expected to.
    if (!data->skin.empty() && !data->clips.empty()) components.animator = AnimatorComponent{{}, data->clips.front().name};
    auto result = execute(commands::CreateEntity{std::move(name), t, 0, 0, std::move(components)}, label);
    if (result) selection_.set(result.value().created.front());
    return result;
}
void EditorSession::set_pose(EntityId id, renderer::Pose pose) {
    if (script_stop()) return;
    if (pose) poses_[id] = std::move(pose);
    else poses_.erase(id);
}
renderer::Pose EditorSession::pose(EntityId id) const {
    const auto found = poses_.find(id);
    return found == poses_.end() ? nullptr : found->second;
}
std::shared_ptr<const assets::MeshData> EditorSession::model(const AssetRef &ref) const { return content_.model(ref); }
std::optional<ColliderComponent> EditorSession::model_collider(const AssetRef &ref) {
    const auto data = model(ref);
    if (!data) return std::nullopt;
    const auto &low = data->bounds.min, &high = data->bounds.max;
    return physics::bounds_collider({{low[0], low[1], low[2]}, {high[0], high[1], high[2]}});
}
// ---- Animation ----
animation::AnimationSystem *EditorSession::animation_controls() { return script_stop() ? nullptr : play_ ? &play_->animation() : &edit_animation_; }
const animation::AnimationSystem &EditorSession::animation() const { return play_ ? play_->animation() : edit_animation_; }
std::vector<animation::AnimatorInput> EditorSession::animator_inputs(const std::vector<EntityRecord> &entities,
                                                                     const std::function<void(const std::string &)> &problem) const {
    // Edit mode plays only the preview the author asked for; Play plays everything.
    return view().animator_inputs(entities, [this](const EntityRecord &e) { return play_ || (view_flags.animations && e.components.animator->preview); }, problem);
}
std::shared_ptr<const animation::ClipSet> EditorSession::clip_set(EntityId id, std::string *problem) const { return view().clip_set(id, problem); }
std::shared_ptr<const animation::Rig> EditorSession::rig(EntityId id) const {
    const auto record = scene().inspect(id);
    if (!record || !record->components.mesh) return nullptr;
    std::string why;
    return rig_for(model(record->components.mesh->mesh_asset), why);
}
assets::AssetId EditorSession::clip_source(EntityId id) const {
    const auto record = scene().inspect(id);
    if (!record || !record->components.animator) return {};
    const auto &a = *record->components.animator;
    std::optional<assets::AssetMetadata> meta;
    if (!a.clips.empty()) meta = asset_meta(a.clips);
    else if (record->components.mesh) meta = asset_meta(record->components.mesh->mesh_asset);
    return meta && meta->type == assets::AssetType::Mesh ? meta->id : assets::AssetId{};
}
void EditorSession::keep_events(std::vector<animation::AnimationEvent> events) {
    for (auto &event : events) recent_events_.push_back(std::move(event));
    while (recent_events_.size() > 64) recent_events_.pop_front();
}
void EditorSession::advance_animations(std::chrono::nanoseconds elapsed) {
    if (play_ || elapsed.count() <= 0) return;
    edit_animation_.update(std::chrono::duration<double>(elapsed).count());
    keep_events(edit_animation_.take_events());
}
void EditorSession::restart_animations() {
    if (script_stop()) return;
    animation_controls()->restart();
    recent_events_.clear();
}
std::array<double, 16> EditorSession::attachment_correction(EntityId id, const std::function<std::optional<EntityRecord>(EntityId)> &records) const {
    return view().attachment_correction(id, records);
}
std::optional<WorldTransform> EditorSession::drawn_world(EntityId id) const { return view().drawn_world(id); }
std::optional<WorldTransform> EditorSession::joint_world(EntityId id, std::string_view joint) const { return view().joint_world(id, joint); }
std::vector<EditorSession::BoneLine> EditorSession::bone_lines(EntityId only) const {
    std::vector<BoneLine> lines;
    for (const auto id : only ? std::vector<EntityId>{only} : scene().with<MeshComponent>()) {
        const auto e = scene().view(id);
        const auto *mesh = e ? e->get<MeshComponent>() : nullptr;
        if (!mesh || (!play_ && hidden(id))) continue;
        const auto data = model(mesh->mesh_asset);
        if (!data || data->skin.empty()) continue;
        renderer::Pose joints = shown_pose(id);
        if (!joints || joints->size() != data->skin.joints.size()) {
            std::string why;
            const auto skeleton = rig_for(data, why);
            if (!skeleton) continue;
            joints = skeleton->rest_pose();
        }
        const auto world = drawn_world(id);
        if (!world) continue;
        const auto m = glm::make_mat4(world->matrix.data());
        const auto at = [&](std::size_t j) {
            const auto &p = (*joints)[j];
            const auto v = m * glm::dvec4(p[12], p[13], p[14], 1);
            return Vec3{v.x, v.y, v.z};
        };
        for (std::size_t j = 0; j < data->skin.joints.size(); ++j)
            if (const int parent = data->skin.joints[j].parent; parent >= 0) lines.push_back({id, at(static_cast<std::size_t>(parent)), at(j)});
    }
    return lines;
}
std::vector<assets::ClipEvent> EditorSession::clip_events(assets::AssetId id) const {
    const auto meta = content_.database() ? content_.database()->find(id) : std::nullopt;
    return meta ? meta->events : std::vector<assets::ClipEvent>{};
}
Result<void> EditorSession::set_clip_events(assets::AssetId id, std::vector<assets::ClipEvent> events) {
    if (auto allowed = editing_only("Editing clip events"); !allowed) return allowed;
    const auto meta = content_.database() ? content_.database()->find(id) : std::nullopt;
    if (!meta) return fail(ErrorCode::NotFound, "Model is not in the asset folder");
    if (meta->type != assets::AssetType::Mesh) return fail(ErrorCode::InvalidArgument, meta->path + " is not a model");
    auto normalized = assets::normalize_clip_events(std::move(events));
    if (!normalized) return normalized.error();
    if (normalized.value() == meta->events) return {};
    if (auto saved = content_.database()->set_clip_events(id, normalized.value()); !saved) return saved;
    const auto stem = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(meta->path.data()), meta->path.size())).stem().u8string();
    HistoryStep step{"Edit Clip Events of " + std::string(reinterpret_cast<const char *>(stem.data()), stem.size()), std::nullopt, std::nullopt, false,
                     std::nullopt, EventsEdit{id, meta->events, normalized.value()}};
    undo_steps_.push_back(std::move(step));
    redo_steps_.clear();
    bus_.discard_redo();
    cap_asset_steps("clip event edits", [](const HistoryStep &s) { return s.events.has_value(); });
    return {};
}
Result<commands::Receipt> EditorSession::assign_clip(EntityId id, const std::string &clip) {
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    auto animator = record->components.animator.value_or(AnimatorComponent{});
    animator.clip = clip;
    return execute(commands::SetAnimator{id, animator}, clip.empty() ? "Clear Clip" : "Play " + clip);
}
renderer::Pose EditorSession::shown_pose(EntityId id) const { return view().shown_pose(id); }
runtime::SceneView EditorSession::view() const {
    if (play_) return play_->view();
    return runtime::SceneView(scene_, content_, edit_animation_, &poses_);
}
runtime::SceneView EditorSession::frame_view() const {
    if (play_) return play_->frame_view();
    return view();
}
// ---- Ragdolls and debris (D7, D11) ----
namespace {
// A matrix as a rigid pose and the length of each axis.
struct Rigid {
    physics::Pose pose;
    glm::dvec3 scale{1};
};
Rigid rigid(const glm::dmat4 &m) {
    Rigid out;
    out.scale = {glm::length(glm::dvec3(m[0])), glm::length(glm::dvec3(m[1])), glm::length(glm::dvec3(m[2]))};
    const glm::dmat3 r(glm::dvec3(m[0]) / out.scale.x, glm::dvec3(m[1]) / out.scale.y, glm::dvec3(m[2]) / out.scale.z);
    const glm::dquat q = glm::normalize(glm::quat_cast(r));
    out.pose.position = {float(m[3].x), float(m[3].y), float(m[3].z)};
    out.pose.rotation = {float(q.x), float(q.y), float(q.z), float(q.w)};
    return out;
}
glm::dmat4 widen(const animation::JointMatrix &m) { return glm::dmat4(glm::make_mat4(m.data())); }
}
std::optional<runtime::SceneView::RagdollBuild> EditorSession::ragdoll_build(EntityId id, std::string &problem) const { return view().ragdoll_build(id, problem); }
std::optional<physics::RagdollPlan> EditorSession::ragdoll_plan(EntityId id, std::string *problem) const {
    std::string why;
    auto build = ragdoll_build(id, why);
    if (problem) *problem = why;
    if (!build) return std::nullopt;
    return std::move(build->plan);
}
Result<void> EditorSession::start_ragdoll(EntityId id, std::optional<std::pair<Vec3, Vec3>> impulse_at) {
    if (auto free = not_stopped(); !free) return free;
    if (!play_) return fail(ErrorCode::InvalidState, "Ragdolls fall only while the scene runs");
    return play_->start_ragdoll(id, impulse_at);
}
Result<void> EditorSession::stop_ragdoll(EntityId id) {
    if (auto free = not_stopped(); !free) return free;
    if (!play_) return fail(ErrorCode::InvalidState, "Ragdolls fall only while the scene runs");
    return play_->stop_ragdoll(id);
}
bool EditorSession::ragdolled(EntityId id) const { return play_ && play_->ragdolled(id); }
std::vector<EntityId> EditorSession::ragdolled_entities() const { return play_ ? play_->ragdolled_entities() : std::vector<EntityId>{}; }
std::vector<physics::DebugLine> EditorSession::ragdoll_lines(EntityId only) const {
    std::vector<physics::DebugLine> lines;
    for (const auto id : shown_lists().ragdolls) {
        if ((only && id != only) || (!play_ && hidden(id))) continue;
        std::string why;
        const auto build = ragdoll_build(id, why);
        if (!build) continue;
        const std::size_t n = build->model->skin.joints.size();
        renderer::Pose joints = shown_pose(id);
        if (!joints || joints->size() != n) {
            const auto skeleton = rig_for(build->model, why);
            if (!skeleton) continue;
            joints = skeleton->rest_pose();
        }
        const glm::dmat4 world = glm::make_mat4(build->world.data());
        for (const auto &body : build->plan.bodies) {
            const auto at = rigid(world * widen((*joints)[std::size_t(body.joint)])).pose;
            physics::append_shape_lines(lines, body.capsule, at, id, physics::DebugCategory::Ragdoll, 12);
            for (const auto &more : body.more) physics::append_shape_lines(lines, more, at, id, physics::DebugCategory::Ragdoll, 12);
        }
    }
    return lines;
}
Result<std::uint64_t> EditorSession::spawn_debris(EntityId look, const Vec3 &position, const Quaternion &rotation, const Vec3 &velocity,
                                                  const Vec3 &spin, double lifetime) {
    if (auto free = not_stopped(); !free) return free.error();
    if (!play_) return fail(ErrorCode::InvalidState, "Debris falls only while the scene runs");
    const auto record = scene().inspect(look);
    if (!record || !record->components.mesh) return fail(ErrorCode::InvalidArgument, "Debris looks like an entity with a mesh renderer");
    const auto world = scene().world_transform(look);
    const auto bounds = local_bounds(look);
    if (!world || !bounds) return fail(ErrorCode::InvalidArgument, "That entity cannot be drawn as debris");
    // A box around how it looks, at its scale.
    const glm::dvec3 scale = rigid(glm::make_mat4(world->matrix.data())).scale;
    const glm::dvec3 lo(bounds->first.x, bounds->first.y, bounds->first.z), hi(bounds->second.x, bounds->second.y, bounds->second.z);
    const glm::dvec3 half = glm::max((hi - lo) * 0.5 * scale, glm::dvec3(0.005)), center = (hi + lo) * 0.5 * scale;
    physics::Debris piece;
    piece.look = look;
    piece.pose.position = {float(position.x), float(position.y), float(position.z)};
    piece.pose.rotation = {float(rotation.x), float(rotation.y), float(rotation.z), float(rotation.w)};
    piece.linear_velocity = {float(velocity.x), float(velocity.y), float(velocity.z)};
    piece.angular_velocity = {float(spin.x), float(spin.y), float(spin.z)};
    piece.collider.shape = physics::BoxShape{{float(half.x), float(half.y), float(half.z)}, {{float(center.x), float(center.y), float(center.z)}, {}}};
    piece.collider.density = record->components.colliders.empty() ? 1000.0f : float(record->components.colliders.front().density);
    piece.collider.restitution = 0.1f;
    piece.lifetime = lifetime;
    return play_->physics().spawn_debris(piece);
}
std::vector<physics::DebrisState> EditorSession::debris() const {
    return play_ ? play_->physics().debris() : std::vector<physics::DebrisState>{};
}
const scripting::DebugStop *EditorSession::script_stop() const { return debugger_.stopped(); }
std::string EditorSession::script_stop_text() const {
    const auto *stop = script_stop();
    if (!stop) return {};
    const auto name = stop->script.empty() ? std::string("a script") : stop->script.substr(stop->script.rfind('/') + 1);
    return remote::escape_bytes(stop->line > 0 ? name + ":" + std::to_string(stop->line) : name, false);
}
std::string EditorSession::script_stop_line() const {
    const auto *stop = script_stop();
    if (!stop) return {};
    const auto by = stopped_by();
    std::string line = script_stop_text() + " (" + scripting::to_string(stop->reason);
    if (by.size() == 1 && by.front() == BreakpointOwner::Agent)
        line += stop->reason == scripting::StopReason::Error ? ", break set over MCP" : stop->reason == scripting::StopReason::Break ? " asked for over MCP" : " set over MCP";
    line += ")";
    if (!stop->message.empty()) line += ": " + remote::escape_bytes(remote::cut_text(stop->message, scripting::max_debug_text), false);
    return line;
}
std::vector<EditorSession::BreakpointOwner> EditorSession::stopped_by() const { return script_stop() ? stopped_by_ : std::vector<BreakpointOwner>{}; }
Result<void> EditorSession::not_stopped() const {
    if (script_stop()) return fail(ErrorCode::InvalidState, "stopped at " + script_stop_text() + "; continue or stop first");
    return {};
}
void EditorSession::attach_debugger() {
    debugger_.attach(play_ && play_->scripts() ? &play_->scripts()->runtime() : nullptr);
    pause_after_ = reload_waits_ = input_dropped_ = false;
    break_asked_ = {}; // attach() forgot it.
    place_breakpoints();
}
void EditorSession::replace_run(std::unique_ptr<runtime::PlaySession> next) {
    // A stopped tick runs to its end first, its scripts skipped, as its stack has C++ objects on it. on_stop follows
    // in stop_scripts(), and a scene the tick asked for goes with the run.
    while (play_ && play_->tick_unfinished()) {
        debugger_.resume(scripting::Resume::Abort);
        try {
            (void)play_->continue_tick();
        } catch (const std::exception &e) { // The tick is over all the same, and so is the run.
            warnings_.push_back(std::string("The stopped tick did not end well: ") + e.what());
        }
    }
    stop_scripts();
    collect_play_warnings();
    play_ = std::move(next);
    attach_debugger();
}
void EditorSession::note_stop() {
    ++script_stops_;
    stopped_by_.clear();
    std::array<bool, breakpoint_owners> by{};
    if (const auto *stop = script_stop(); stop && stop->reason == scripting::StopReason::Breakpoint) {
        for (const auto &[wanted, place, use, owner] : script_breakpoints(stop->script).points) {
            if (place.line != stop->line || by[std::size_t(owner)]) continue;
            const auto condition = scripting::DebugCondition::parse(wanted.condition); // Fails for none.
            by[std::size_t(owner)] = wanted.condition.empty() || (condition && debugger_.holds(condition.value()));
        }
    } else if (stop && stop->reason == scripting::StopReason::Error) by = break_on_error_;
    else if (stop && stop->reason == scripting::StopReason::Break) by = break_asked_;
    for (std::size_t owner = 0; owner < breakpoint_owners; ++owner)
        if (by[owner]) stopped_by_.push_back(BreakpointOwner(owner));
    break_asked_ = {}; // Any stop is the end of a break asked for.
    transaction_depth_ = 0; drag_start_.clear(); // A drag in the run ends where it is.
    collect_script_messages(); // What was printed on the way here.
    reconcile(); // Entities may have gone earlier in the tick.
}
Result<EditorSession::ScriptWent> EditorSession::continue_script(scripting::Resume how) {
    if (how == scripting::Resume::Abort) return fail(ErrorCode::InvalidArgument, "Stop or Restart ends the run of a stopped script");
    if (!script_stop()) {
        if (how == scripting::Resume::Continue) return fail(ErrorCode::InvalidState, "No script is stopped");
        if (auto can = can_debug(); !can) return can.error();
        if (!play_->paused()) return fail(ErrorCode::InvalidState, "The game is running; pause it, or break into a script, before stepping");
        debugger_.step_next();
        break_asked_ = {}; // The step takes its place.
        if (auto stepped = step(); !stepped) return stepped.error();
        return script_stop() ? ScriptWent::Stopped : ScriptWent::TickFinished;
    }
    debugger_.resume(how);
    const auto went = play_->continue_tick();
    if (play_->tick_unfinished()) {
        note_stop();
        return ScriptWent::Stopped;
    }
    // The tick's end: what its caller would have done, in one place whoever that was.
    const bool pause = debugger_.stepping() || std::exchange(pause_after_, false);
    debugger_.forget_step();
    const bool release = std::exchange(input_dropped_, false), reload = std::exchange(reload_waits_, false);
    after_ticks();
    if (release) play_->set_input({}); // What was let go of while it was stopped.
    if (auto *running = play_->game()) running->update_view();
    if (pause && !play_->paused()) play_->pause();
    if (reload) reload_changed_scripts();
    if (!went) return went.error();
    return play_->paused() ? ScriptWent::TickFinished : ScriptWent::GoesOn;
}
Result<void> EditorSession::can_debug() {
    if (!play_) return fail(ErrorCode::InvalidState, "Nothing is running");
    if (!play_->scripts()) return fail(ErrorCode::InvalidState, "No script runs in this scene");
    return tick_fiber_.prepare();
}
Result<void> EditorSession::break_script(BreakpointOwner owner) {
    if (auto free = not_stopped(); !free) return free;
    if (auto can = can_debug(); !can) return can;
    debugger_.break_next();
    break_asked_[std::size_t(owner)] = true;
    return {};
}
void EditorSession::pause_when_finished() {
    if (script_stop()) pause_after_ = true;
}
void EditorSession::set_break_on_script_error(bool on, BreakpointOwner owner) {
    ++breakpoints_revision_;
    break_on_error_[std::size_t(owner)] = on;
    debugger_.set_break_on_error(std::ranges::find(break_on_error_, true) != break_on_error_.end());
}
Result<EditorSession::BreakpointReport> EditorSession::set_script_breakpoints(std::string_view script, std::vector<ScriptBreakpoint> wanted, BreakpointOwner owner) {
    auto source = scripting::package_loader(packages())(script);
    std::string name = source ? source.value().name : std::string(script);
    if (wanted.empty()) { // Also of a script that is gone, by the name it had.
        if (const auto known = breakpoints_.find(name); known != breakpoints_.end()) {
            known->second[std::size_t(owner)].clear();
            if (std::ranges::all_of(known->second, [](const auto &list) { return list.empty(); })) breakpoints_.erase(known);
            place_breakpoints(name);
        }
        return script_breakpoints(name);
    }
    if (auto ready = tick_fiber_.prepare(); !ready) return ready.error();
    if (!source && !(play_ && play_->scripts() && play_->scripts()->runtime().text_of(name).text)) return source.error();
    for (const auto &point : wanted) {
        if (point.line < 1) return fail(ErrorCode::InvalidArgument, "A breakpoint's line starts at 1");
        if (point.condition.empty()) continue;
        if (auto parsed = scripting::DebugCondition::parse(point.condition); !parsed) return parsed.error();
    }
    breakpoints_[name][std::size_t(owner)] = std::move(wanted);
    place_breakpoints(name);
    return script_breakpoints(name);
}
void EditorSession::clear_script_breakpoints() {
    ++breakpoints_revision_;
    breakpoints_.clear();
    debugger_.clear_breakpoints();
}
void EditorSession::clear_script_breakpoints(BreakpointOwner owner) {
    for (const auto &name : scripts_with_breakpoints()) (void)set_script_breakpoints(name, {}, owner); // Taking away never fails.
}
void EditorSession::forget_debugging(BreakpointOwner owner) {
    clear_script_breakpoints(owner);
    set_break_on_script_error(false, owner);
    break_asked_[std::size_t(owner)] = false;
    if (std::ranges::find(break_asked_, true) == break_asked_.end()) debugger_.forget_break();
}
std::vector<std::string> EditorSession::scripts_with_breakpoints() const {
    std::vector<std::string> names;
    for (const auto &[name, points] : breakpoints_) names.push_back(name);
    return names;
}
std::vector<EditorSession::ScriptBreakpoint> EditorSession::wanted_breakpoints(std::string_view script, BreakpointOwner owner) const {
    const auto known = breakpoints_.find(script);
    return known == breakpoints_.end() ? std::vector<ScriptBreakpoint>{} : known->second[std::size_t(owner)];
}
EditorSession::ScriptTexts EditorSession::script_texts(std::string_view script) const {
    ScriptTexts texts;
    if (play_ && play_->scripts())
        if (const auto running = play_->scripts()->runtime().text_of(script); running.text) texts.running = *running.text;
    if (auto saved = scripting::package_loader(packages())(script)) texts.saved = std::move(saved.value().text);
    return texts;
}
std::uint64_t EditorSession::script_texts_revision() const { return play_ && play_->scripts() ? play_->scripts()->runtime().texts_revision() + 1 : 0; }
EditorSession::BreakpointReport EditorSession::script_breakpoints(std::string_view script) const {
    BreakpointReport report;
    report.script = script;
    const auto known = breakpoints_.find(script);
    const auto saved = scripting::package_loader(packages())(script);
    scripting::ScriptRuntime::RunningText running;
    if (play_ && play_->scripts()) running = play_->scripts()->runtime().text_of(script);
    report.running_text_older = running.text && (!saved || *running.text != saved.value().text);
    if (known == breakpoints_.end()) return report;
    const std::string text = running.text ? *running.text : saved ? saved.value().text : std::string();
    Result<scripting::ScriptLines> lines = fail(ErrorCode::NotFound, "");
    if (running.text || saved) lines = scripting::ScriptLines::of({report.script, text});
    else lines = saved.error();
    if (!lines) report.problem = lines.error().message;
    // Of a text that does not run yet: one that declares no callback is a module, whose top level can be stopped in.
    bool module = running.module;
    if (lines && !running.text) {
        const auto info = check_script_named(report.script, text);
        module = !info || info.value().callbacks.empty();
    }
    const auto uses = debugger_.uses(script);
    for (std::size_t owner = 0; owner < breakpoint_owners; ++owner)
        for (const auto &point : known->second[owner]) {
            auto &placed = report.points.emplace_back(PlacedBreakpoint{point, {}, {}, BreakpointOwner(owner)});
            if (!lines) continue;
            placed.place = lines.value().place(point.line, module);
            const auto use = std::ranges::find(uses, placed.place.line, &scripting::BreakpointUse::line);
            if (placed.place.line && use != uses.end()) placed.use = *use;
        }
    return report;
}
void EditorSession::place_breakpoints(std::string_view script) {
    ++breakpoints_revision_;
    std::vector<int> lines;
    std::multimap<int, scripting::DebugCondition> conditions;
    std::set<int> always;
    const auto report = script_breakpoints(script);
    for (const auto &[wanted, place, use, owner] : report.points) {
        if (!place.line) continue;
        lines.push_back(place.line);
        if (wanted.condition.empty()) always.insert(place.line);
        else if (auto condition = scripting::DebugCondition::parse(wanted.condition)) conditions.emplace(place.line, std::move(condition.value()));
    }
    for (const int line : always) conditions.erase(line); // Of two on one line, whoever's, one that always stops is enough.
    debugger_.set_breakpoints(script, std::move(lines), std::move(conditions));
}
void EditorSession::place_breakpoints() {
    if (on_script_texts_changed) on_script_texts_changed();
    texts_placed_ = play_ && play_->scripts() ? play_->scripts()->runtime().texts_revision() : 0;
    for (const auto &[name, points] : breakpoints_) place_breakpoints(name);
}
void EditorSession::place_breakpoints_if_changed() {
    if (play_ && play_->scripts() && play_->scripts()->runtime().texts_revision() != texts_placed_) place_breakpoints();
}
void EditorSession::stop_scripts() {
    if (!play_) return;
    std::map<EntityId, std::string> names; // As the run ends: on_stop may destroy an entity.
    if (play_->scripts()) {
        names = script_report().names;
        play_->stop_scripts();
        collect_script_messages();
    }
    LastRun last;
    last.report = script_report(scripting::max_recorded_ticks);
    last.report.state = PlayState::Editing;
    for (auto &script : last.report.costs.scripts) last.recent.push_back(std::exchange(script.recent, {}));
    last.instances = std::exchange(last.report.costs.instances, {});
    last.names = std::exchange(last.report.names, {});
    last.names.merge(names);
    last.of_open_scene = !play_other_scene_;
    last.document = document_;
    last_run_ = std::move(last);
}
ScriptReport EditorSession::script_report(const scripting::CostsScope &asked) const {
    ScriptReport report;
    if (!play_) {
        if (!last_run_) return report;
        report = last_run_->report;
        auto &recent = report.costs.recent; // Each script's are as long.
        const auto over = std::ptrdiff_t(recent.size() - std::min(recent.size(), asked.ticks));
        recent.erase(recent.begin(), recent.begin() + over);
        for (std::size_t i = 0; i < report.costs.scripts.size(); ++i) {
            auto &script = report.costs.scripts[i];
            const auto &ticks = last_run_->recent[i];
            if (asked.every_script || script.script == asked.script) script.recent.assign(ticks.begin() + over, ticks.end());
            if (asked.sums) std::for_each(ticks.begin() + over, ticks.end(), [&](const auto &tick) { script.recent_sum += tick; });
        }
        if (asked.instances) report.costs.instances = last_run_->instances, report.names = last_run_->names;
        return report;
    }
    report.run = play_runs_;
    report.scene_loads = play_scene_loads_;
    report.scene = play_->scene_name();
    report.state = play_state();
    if (const auto *scripts = play_->scripts()) {
        const auto &runtime = scripts->runtime();
        report.scripts = true;
        report.costs = runtime.costs(asked);
        report.limits = runtime.limits();
        report.memory = runtime.memory_used();
        for (const auto &instance : report.costs.instances)
            if (const auto entity = play_->scene().view(instance.entity)) report.names.emplace_hint(report.names.end(), instance.entity, std::string(entity->name()));
    }
    return report;
}
std::vector<scripting::InstanceProfile> EditorSession::heaviest_script_instances(std::string_view script, std::size_t count, scripting::CostWeight weight) const {
    std::vector<scripting::InstanceProfile> found;
    if (play_) {
        if (const auto *scripts = play_->scripts()) found = scripts->runtime().heaviest_instances(script, count, weight);
    } else if (last_run_) {
        std::ranges::copy_if(last_run_->instances, std::back_inserter(found), [&](const auto &instance) { return instance.script == script; });
        std::ranges::stable_sort(found, std::ranges::greater{}, [&](const auto &instance) { return weight(instance.cost); }); // By entity already.
        if (found.size() > count) found.erase(found.begin() + std::ptrdiff_t(count), found.end());
    }
    return found;
}
std::string EditorSession::script_instance_name(EntityId id) const {
    if (play_) {
        const auto entity = play_->scene().view(id);
        return entity ? std::string(entity->name()) : std::string{};
    }
    if (!last_run_) return {};
    const auto name = last_run_->names.find(id);
    return name == last_run_->names.end() ? std::string{} : name->second;
}
Result<void> EditorSession::select_script_instance(EntityId id, std::string_view name, std::string_view script) {
    const std::string who = name.empty() ? "Entity " + std::to_string(id) : std::string(name);
    if (!play_ && !(last_run_ && last_run_->of_open_scene && last_run_->document == document_)) {
        const std::string scene = last_run_ ? last_run_->report.scene : std::string{};
        return fail(ErrorCode::NotFound, who + " is not in the open scene: the run ended in " + (scene.empty() ? "another one" : scene));
    }
    const auto entity = scene().view(id);
    const auto *component = entity ? entity->get<ScriptComponent>() : nullptr;
    const auto runs = component ? resolve_package(script) : Result<assets::PackageResolution>(fail(ErrorCode::NotFound, ""));
    // In the edited scene the id can have gone to an entity made since; in the run a name may have been changed by a script.
    if (!runs || runs.value().id.value != component->script.id || (!play_ && entity->name() != name))
        return fail(ErrorCode::NotFound, who + (play_ ? " is gone" : " is not in the open scene: it was spawned while playing, or the scene has changed since"));
    select(id);
    return {};
}
void EditorSession::collect_script_messages() {
    if (!play_ || !play_->scripts()) return;
    auto &scripts = play_->scripts()->runtime();
    // Kept for whoever shows them; a session nobody reads keeps only the newest.
    constexpr std::size_t keep = 512;
    for (auto &error : scripts.take_errors()) {
        note_recent_script_error(error);
        script_errors_.push_back(std::move(error));
        ++script_errors_seen_;
    }
    for (auto &line : scripts.take_output()) script_output_.push_back(std::move(line));
    if (script_errors_.size() > keep) script_errors_.erase(script_errors_.begin(), script_errors_.end() - keep);
    if (script_output_.size() > keep) script_output_.erase(script_output_.begin(), script_output_.end() - keep);
}
void EditorSession::set_game_input(const gameplay::InputFrame &input) {
    if (script_stop()) input_dropped_ = true;
    else if (play_) play_->set_input(input);
}
std::shared_ptr<const gameplay::InputBindings> EditorSession::game_input_bindings() const {
    if (play_ && play_input_) return play_input_;
    return gameplay::effective_bindings(project_settings().input);
}
void EditorSession::note_recent_script_error(const scripting::ScriptError &error) {
    recent_script_errors_.push_back(error);
    if (recent_script_errors_.size() > 64) recent_script_errors_.erase(recent_script_errors_.begin());
}
std::vector<scripting::ScriptError> EditorSession::take_script_errors() { return std::exchange(script_errors_, {}); }
std::filesystem::path EditorSession::script_file(assets::AssetId id) const {
    const auto meta = content_.database() ? content_.database()->find(id) : std::nullopt;
    if (!meta || (meta->type != assets::AssetType::Script && meta->type != assets::AssetType::AnimGraph && meta->type != assets::AssetType::Object)) return {};
    return asset_folder() / utf8_file(meta->path);
}
Result<std::string> EditorSession::script_text(assets::AssetId id) const {
    const auto file = script_file(id);
    if (file.empty()) return fail(ErrorCode::NotFound, "The script is not in the asset folder");
    return read_text_file(file);
}
Result<void> EditorSession::save_script(assets::AssetId id, std::string_view text) {
    const auto file = script_file(id);
    if (file.empty()) return fail(ErrorCode::NotFound, "The script is not in the asset folder");
    const auto meta = content_.database()->find(id);
    if (meta && meta->type == assets::AssetType::AnimGraph) {
        if (auto free = not_stopped(); !free) return free; // An asset the run reads, unlike a script's file.
        // Checked, written and cached at once: the next frame binds the new revision, in the preview and in Play.
        auto saved = content_.database()->save_animgraph_text(id, text);
        content_.forget_resolved();
        return saved;
    }
    if (meta && meta->type == assets::AssetType::Object) return save_object(id, text);
    if (text.size() > scripting::max_script_bytes) return fail(ErrorCode::InvalidArgument, "A script is at most 1 MB");
    if (auto written = write_text_file(file, std::string(text)); !written) return written;
    if (play_ && play_->scripts()) reload_changed_scripts();
    return {};
}
Result<EditorSession::GraphCheck> EditorSession::check_graph(std::string_view text, assets::AssetId model) const {
    auto parsed = assets::parse_animgraph(text);
    if (!parsed) return parsed.error();
    GraphCheck check;
    check.graph = std::move(parsed.value());
    // Every state that plays each clip (two states may share one), in the order named.
    std::vector<std::pair<std::string, std::string>> uses;
    const auto use = [&](const std::string &state, const std::string &clip) {
        if (clip.empty()) return;
        if (std::ranges::find(check.clips, clip) == check.clips.end()) check.clips.push_back(clip);
        const std::pair<std::string, std::string> pair{state, clip};
        if (std::ranges::find(uses, pair) == uses.end()) uses.push_back(pair);
    };
    for (const auto &state : check.graph.states) {
        if (state.kind == assets::AnimStateKind::Clip) use(state.name, state.clip);
        else
            for (const auto &point : state.points) use(state.name, point.clip);
    }
    if (model.is_null()) return check;
    const auto meta = content_.database() ? content_.database()->find(model) : std::nullopt;
    if (!meta) return fail(ErrorCode::NotFound, "The model is not in the asset folder");
    if (meta->type != assets::AssetType::Mesh) return fail(ErrorCode::InvalidArgument, meta->path + " is not a model");
    const auto loaded = content_.database()->load_mesh(model);
    if (!loaded) return loaded.error();
    check.model = meta->path;
    const auto &clips = loaded.value().data->clips;
    for (const auto &[state, clip] : uses)
        if (std::ranges::none_of(clips, [&](const auto &c) { return c.name == clip; }))
            check.missing.push_back("state '" + state + "' plays '" + clip + "'");
    return check;
}
Result<assets::AssetId> EditorSession::create_graph(std::string_view path, std::string_view text) {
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
    auto id = content_.database()->create_animgraph_text(path, text);
    if (id) content_.forget_resolved();
    return id;
}
std::optional<EditorSession::GraphOverview> EditorSession::graph_overview(EntityId id) const {
    const auto &system = animation();
    auto graph = system.graph(id);
    const auto status = graph ? system.status(id) : std::nullopt;
    if (!status || !status->graph) return std::nullopt;
    GraphOverview view;
    view.graph = std::move(graph);
    view.state = status->state;
    view.held = status->graph_held;
    view.params = status->params;
    // Layers come oldest state first, each state's points together: one entry a state. A clip `play` started has no
    // state and one layer, so each is an entry of its own, even beside another.
    for (std::size_t i = 0; i < status->layers.size(); ++i) {
        const auto &layer = status->layers[i];
        const bool same = i > 0 && !layer.state.empty() && status->layers[i - 1].state == layer.state && !view.stack.empty();
        if (same) view.stack.back().weight += layer.weight;
        else view.stack.push_back({layer.state, layer.state.empty() ? layer.clip : std::string{}, layer.weight});
    }
    const auto value = [&](const std::string &name) {
        const auto found = std::ranges::find(view.params, name, &animation::GraphParam::name);
        return found == view.params.end() ? 0.0 : found->value;
    };
    for (const auto &t : view.graph->transitions) {
        GraphOverview::Transition entry;
        entry.text = assets::write_animgraph_transition(t);
        entry.from_here = t.from_any() ? t.to != view.state : t.from == view.state;
        entry.holds = std::ranges::all_of(t.conditions, [&](const assets::AnimCondition &c) {
            const double v = value(c.param);
            switch (c.compare) {
            case assets::AnimCompare::Set: return v != 0;
            case assets::AnimCompare::Less: return v < c.value;
            case assets::AnimCompare::LessEqual: return v <= c.value;
            case assets::AnimCompare::Greater: return v > c.value;
            case assets::AnimCompare::GreaterEqual: return v >= c.value;
            case assets::AnimCompare::Equal: return v == c.value;
            case assets::AnimCompare::NotEqual: return v != c.value;
            }
            return false;
        });
        view.transitions.push_back(std::move(entry));
    }
    return view;
}
Result<commands::Receipt> EditorSession::assign_graph(EntityId id, assets::AssetId asset) {
    const auto record = scene().inspect(id);
    if (!record) return fail(ErrorCode::NotFound, "Entity no longer exists");
    if (!record->components.animator) return fail(ErrorCode::InvalidState, record->name + " has no Animator to run a graph");
    auto animator = *record->components.animator;
    if (asset.is_null()) {
        animator.graph = {};
    } else {
        const auto meta = content_.database() ? content_.database()->find(asset) : std::nullopt;
        if (!meta) return fail(ErrorCode::NotFound, "The animation graph is not in the asset folder");
        if (meta->type != assets::AssetType::AnimGraph) return fail(ErrorCode::InvalidArgument, meta->path + " is not an animation graph");
        animator.graph = reference(*meta);
    }
    return execute(commands::SetAnimator{id, animator}, "Assign Graph");
}
namespace {
std::filesystem::file_time_type project_file_time(const std::filesystem::path &project) {
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(project / runtime::project_file_name, ec);
    return ec ? std::filesystem::file_time_type{} : time;
}
} // namespace
Result<scripting::ScriptInfo> EditorSession::check_script(assets::AssetId id, std::string_view text) const {
    const auto meta = content_.database() ? content_.database()->find(id) : std::nullopt;
    if (!meta || meta->type != assets::AssetType::Script) return fail(ErrorCode::NotFound, "The script is not in the asset folder");
    std::string name = package_name_of(id);
    if (name.empty()) name = std::string(game_mount) + "/" + meta->path;
    return check_script_named(name, text);
}
Result<scripting::ScriptInfo> EditorSession::check_new_script(std::string_view path, std::string_view text) const {
    if (path.empty() || path.find("..") != std::string_view::npos || path.front() == '/' || path.find('\\') != std::string_view::npos)
        return fail(ErrorCode::InvalidArgument, "A script's path is under the asset folder, with forward slashes");
    return check_script_named(std::string(game_mount) + "/" + std::string(path), text);
}
Result<scripting::ScriptInfo> EditorSession::check_script_named(const std::string &name, std::string_view text) const {
    const auto files = scripting::package_loader(packages());
    const std::string typed(text);
    // This script as typed, under its own name; what it requires as saved.
    const scripting::ScriptLoader loader = [&](std::string_view wanted) -> Result<scripting::ScriptSource> {
        auto found = files(wanted);
        if ((found && found.value().name == name) || wanted == name) return scripting::ScriptSource{name, typed};
        return found;
    };
    return scripting::inspect_script(name, loader);
}
scripting::check::Checked EditorSession::script_findings(std::string_view text, FindingsAsked *asked) const {
    if (!asked) return scripting::check::check_script(text, script_names());
    // Noted before the look: a change made meanwhile is then seen as one.
    *asked = {project_, content_.database() ? content_.database()->scans() : 0, project_file_time(project_), {}};
    auto names = script_names();
    const auto note = [](scripting::check::NameList &list, std::vector<std::pair<std::string, bool>> &answers) {
        if (list.has)
            list.has = [has = list.has, &answers](std::string_view name) {
                const bool there = has(name);
                answers.emplace_back(name, there);
                return there;
            };
    };
    note(names.scenes, asked->scenes);
    note(names.object_keys, asked->object_keys);
    note(names.object_actions, asked->object_actions);
    note(names.object_states, asked->object_states);
    note(names.object_values, asked->object_values);
    return scripting::check::check_script(text, names);
}
bool EditorSession::script_findings_stale(const FindingsAsked &asked) const {
    if (asked.project != project_ || asked.scans != (content_.database() ? content_.database()->scans() : 0) || asked.settings != project_file_time(project_)) return true;
    if (asked.scenes.empty() && asked.object_keys.empty() && asked.object_actions.empty() && asked.object_states.empty() && asked.object_values.empty()) return false;
    const auto names = script_names();
    const auto differs = [](const scripting::check::NameList &list, const std::vector<std::pair<std::string, bool>> &answers) {
        return list.has && std::ranges::any_of(answers, [&](const auto &one) { return list.has(one.first) != one.second; });
    };
    return differs(names.scenes, asked.scenes) || differs(names.object_keys, asked.object_keys) || differs(names.object_actions, asked.object_actions) ||
           differs(names.object_states, asked.object_states) || differs(names.object_values, asked.object_values);
}
scripting::check::ProjectNames EditorSession::script_names() const {
    // As Play reads them: a project without readable settings plays with the default actions and axes.
    const auto settings = runtime::read_project_settings(project_);
    auto names = package::script_names(project_, content_.database() ? &*content_.database() : nullptr, packages(), settings ? settings.value().input : gameplay::InputBindings{}, object_names_);
    // A key given in the open scene counts before the scene is saved.
    if (names.object_keys.has)
        names.object_keys.has = [this, has = names.object_keys.has](std::string_view key) { return (!key.empty() && scene_.find_by_key(key) != 0) || has(key); };
    return names;
}
std::vector<EditorSession::CheckedScript> EditorSession::check_project_scripts() const {
    std::vector<CheckedScript> scripts;
    if (!content_.database()) return scripts;
    const auto names = script_names();
    for (const auto &meta : content_.database()->assets()) {
        if (meta.type != assets::AssetType::Script) continue;
        CheckedScript script{meta.id, meta.path, {}, {}};
        if (const auto text = script_text(meta.id)) {
            if (const auto runs = check_script(meta.id, text.value()); !runs) script.error = runs.error().message;
            script.checked = scripting::check::check_script(text.value(), names);
        } else
            script.error = text.error().message;
        scripts.push_back(std::move(script));
    }
    std::ranges::sort(scripts, {}, &CheckedScript::path);
    return scripts;
}
Result<assets::AssetId> EditorSession::script_named(const std::string &name) const {
    const auto found = resolve_package(name);
    if (!found) return fail(found.error().code, "The script " + name + " cannot be opened: " + found.error().message);
    if (found.value().type != assets::AssetType::Script) return fail(ErrorCode::NotFound, "The script " + name + " cannot be opened: there is another asset of that name now");
    return found.value().id;
}
void EditorSession::reload_changed_scripts() {
    if (!play_ || !play_->scripts()) return;
    if (script_stop()) {
        reload_waits_ = true;
        return;
    }
    auto &scripts = play_->scripts()->runtime();
    for (const auto &name : scripts.loaded()) {
        const auto found = packages().resolve(name);
        if (!found) continue;
        std::error_code ec;
        const auto written = std::filesystem::last_write_time(found.value().file, ec);
        if (ec) continue;
        const auto [known, fresh] = script_times_.try_emplace(name, written);
        if (fresh || known->second == written) continue;
        known->second = written;
        // A failure keeps the old code running; the runtime reports it with its line.
        if (scripts.reload(name)) script_output_.push_back({name, 0, "Reloaded: the running scripts use it from now on", false});
    }
    place_breakpoints_if_changed();
    collect_script_messages();
}
std::string EditorSession::external_command(std::string_view pattern, const std::filesystem::path &file, int line) {
    std::string command(pattern.empty() ? default_external_editor : pattern);
    const auto put = [&](std::string_view key, const std::string &value) {
        for (auto at = command.find(key); at != std::string::npos; at = command.find(key, at + value.size())) command.replace(at, key.size(), value);
    };
    const auto text = file.u8string();
    put("{file}", std::string(reinterpret_cast<const char *>(text.data()), text.size()));
    put("{line}", std::to_string(std::max(line, 1)));
    return command;
}
std::vector<scripting::ScriptOutput> EditorSession::take_script_output() { return std::exchange(script_output_, {}); }
std::vector<EntityId> EditorSession::script_instances() const {
    return play_ && play_->scripts() ? play_->scripts()->runtime().instances() : std::vector<EntityId>{};
}
std::optional<scripting::Value> EditorSession::script_field(EntityId id, std::string_view name) const {
    if (!play_ || !play_->scripts()) return std::nullopt;
    if (script_stop()) return debugger_.field(id, name);
    return play_->scripts()->runtime().field(id, name);
}
const std::vector<std::string> &EditorSession::game_issues() const {
    static const std::vector<std::string> none;
    return play_ ? play_->issues() : none;
}
} // namespace engine::editor
