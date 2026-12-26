#include <engine/editor/HierarchyRows.hpp>
#include <engine/editor/TreeWalk.hpp>
#include <algorithm>
#include <cctype>
#include <string_view>

namespace engine::editor {
std::string row_label(const EntityRecord &e) {
    if (!e.components.instances) return e.name;
    const auto count = e.components.instances->placements.size();
    return e.name + ": " + std::to_string(count) + (count == 1 ? " instance" : " instances");
}
namespace {
bool has_text(std::string_view text, std::string_view wanted) {
    if (wanted.empty()) return true;
    return !std::ranges::search(text, wanted, [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); }).empty();
}
bool matches(const HierarchyFilter &filter, const EntityView &e) {
    const bool any_kind = filter.mesh || filter.light || filter.camera || filter.physics;
    const bool kind_fits = !any_kind || (filter.mesh && e.get<MeshComponent>()) || (filter.light && e.get<LightComponent>()) ||
                           (filter.camera && e.get<CameraComponent>()) || (filter.physics && (e.get<RigidBodyComponent>() || !e.colliders().empty()));
    return kind_fits && has_text(e.name(), filter.text);
}
}
void HierarchyRows::find_passes(const Scene &scene) {
    passes_.clear();
    if (!filter_.on()) return;
    scene.for_each([&](const EntityView &e) {
        if (!matches(filter_, e)) return;
        add_with_ancestors(passes_, e.id(), [&](EntityId at) { return scene.parent_of(at).value_or(0); });
    });
}
void HierarchyRows::build(const Scene &scene, const EditorFolders &folders) {
    ++builds_;
    rows_.clear(); row_of_.clear(); contents_.clear();
    const bool filtering = filter_.on();
    if (filtering && passes_.empty()) return;
    const auto passes = [&](EntityId id) { return !filtering || passes_.contains(id); };
    // The first folder of an id counts, and is drawn once: a view state file that names a folder twice, or its own
    // parent, cannot make the walk endless.
    std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> inner;
    std::unordered_set<std::uint64_t> known, drawn;
    for (const auto &folder : folders.folders) {
        known.insert(folder.id);
        inner[folder.parent].push_back(folder.id);
    }
    for (const auto &[entity, folder] : folders.members)
        if (known.contains(folder) && scene.parent_of(entity) == EntityId(0) && passes(entity)) contents_[folder].push_back(entity);
    struct Node { std::uint64_t id = 0; bool folder = false; };
    std::vector<Node> top;
    for (const auto id : inner[0]) top.push_back({id, true});
    if (const auto *roots = scene.children_of(0))
        for (const auto id : *roots) {
            // Filed in a folder that still exists: drawn there.
            if (const auto filed = folders.members.find(id); filed != folders.members.end() && known.contains(filed->second)) continue;
            top.push_back({id, false});
        }
    int depth = 0, place = 0;
    walk_tree(std::move(top), [&](const Node &node, std::vector<Node> &inside) {
        HierarchyRow row{node.id, node.folder, false, false, depth, -1};
        if (node.folder) {
            if (!drawn.insert(node.id).second) return false;
            const auto &filed = contents(node.id);
            const auto &folders_in = inner[node.id];
            if (filtering && filed.empty() && folders_in.empty()) return false;
            if (filtering) closed_folders_.erase(node.id);
            row.open = !closed_folders_.contains(node.id);
            if (row.open) {
                for (const auto id : folders_in) inside.push_back({id, true});
                for (const auto id : filed) inside.push_back({id, false});
            }
        } else {
            if (!passes(node.id)) return false;
            const auto *kids = scene.children_of(node.id);
            row.leaf = !kids;
            row.place = place++;
            if (filtering) closed_entities_.erase(node.id);
            row.open = kids && !closed_entities_.contains(node.id);
            if (row.open)
                for (const auto id : *kids) inside.push_back({id, false});
            row_of_.emplace(node.id, rows_.size());
        }
        rows_.push_back(row);
        if (row.open) ++depth;
        return row.open;
    }, [&](const Node &) { --depth; });
}
const std::vector<HierarchyRow> &HierarchyRows::update(const Scene &scene, const EditorFolders &folders, std::uint64_t folders_revision, const HierarchyFilter &filter) {
    const bool refiltered = !(filter == filter_);
    if (!stale_ && !refiltered && structure_ == scene.structure_revision() && folders_ == folders_revision) return rows_;
    if (refiltered) filter_ = filter;
    if (refiltered || passes_structure_ != scene.structure_revision()) {
        find_passes(scene);
        passes_structure_ = scene.structure_revision();
    }
    structure_ = scene.structure_revision();
    folders_ = folders_revision;
    stale_ = false;
    build(scene, folders);
    return rows_;
}
std::size_t HierarchyRows::row_of(EntityId id) const {
    const auto found = row_of_.find(id);
    return found == row_of_.end() ? rows_.size() : found->second;
}
const std::vector<EntityId> &HierarchyRows::contents(std::uint64_t folder) const {
    static const std::vector<EntityId> none;
    const auto found = contents_.find(folder);
    return found == contents_.end() ? none : found->second;
}
std::vector<EntityId> HierarchyRows::between(EntityId one, EntityId other) const {
    auto from = row_of(one), to = row_of(other);
    std::vector<EntityId> range;
    if (from == rows_.size() || to == rows_.size()) return range;
    if (from > to) std::swap(from, to);
    for (; from <= to; ++from)
        if (!rows_[from].folder) range.push_back(rows_[from].id);
    return range;
}
void HierarchyRows::set_open(const HierarchyRow &row, bool open) {
    if (filter_.on()) return;
    auto &closed = row.folder ? closed_folders_ : closed_entities_;
    if (open ? closed.erase(row.id) > 0 : closed.insert(row.id).second) stale_ = true;
}
void HierarchyRows::reveal(const Scene &scene, const EditorFolders &folders, EntityId id) {
    if (!scene.contains(id)) return;
    EntityId root = id;
    for (EntityId up = scene.parent_of(id).value_or(0); up; up = scene.parent_of(up).value_or(0)) {
        if (closed_entities_.erase(up)) stale_ = true;
        root = up;
    }
    const auto filed = folders.members.find(root);
    if (filed == folders.members.end()) return;
    // A view state file can name a folder its own parent: each is looked at once.
    std::unordered_set<std::uint64_t> seen;
    for (const auto *folder = folders.find(filed->second); folder && seen.insert(folder->id).second; folder = folders.find(folder->parent))
        if (closed_folders_.erase(folder->id)) stale_ = true;
}
} // namespace engine::editor
