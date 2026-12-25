#pragma once
#include <engine/editor/EditorSession.hpp>
#include <engine/scene/Scene.hpp>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace engine::editor {
// The Scene Hierarchy's rows, one after another in tree order, without a window (Milestone 12, slice 1a). The panel draws
// only the rows in sight, so it needs to know the others without drawing them. The list is kept until something it is
// made from changes: the scene's structure, the folders, the filter, or which rows are closed.
struct HierarchyRow {
    std::uint64_t id = 0; // The entity's, or the folder's when `folder`.
    bool folder = false;
    bool leaf = false;    // An entity with nothing under it.
    bool open = false;    // What is under it follows; never for a leaf.
    int depth = 0;
    int place = -1;       // An entity row's place among the entity rows (RowAt.<n>); -1 for a folder.
    bool operator==(const HierarchyRow &) const = default;
};
// What a row says: the entity's name, and of an instance set how many it places: "Building_07: 412 instances".
std::string row_label(const EntityRecord &);
struct HierarchyFilter {
    std::string text; // In the name, in any case.
    bool mesh = false, light = false, camera = false, physics = false; // Any of the kinds that are on; none: every kind.
    bool on() const { return !text.empty() || mesh || light || camera || physics; }
    bool operator==(const HierarchyFilter &) const = default;
};
class HierarchyRows {
    std::vector<HierarchyRow> rows_;
    std::unordered_map<EntityId, std::size_t> row_of_;
    std::unordered_map<std::uint64_t, std::vector<EntityId>> contents_;
    std::unordered_set<std::uint64_t> closed_entities_, closed_folders_; // Every row is open until it is closed.
    std::unordered_set<EntityId> passes_; // Filtering: the matches and what leads to them.
    HierarchyFilter filter_;
    std::uint64_t structure_ = 0, folders_ = 0, passes_structure_ = 0, builds_ = 0;
    bool stale_ = true;
    void find_passes(const Scene &);
    void build(const Scene &, const EditorFolders &);

public:
    // The rows of `scene` with `folders` (which change with `folders_revision`). While filtering, the rows that lead to a
    // match are open, and stay open afterwards.
    const std::vector<HierarchyRow> &update(const Scene &scene, const EditorFolders &folders, std::uint64_t folders_revision, const HierarchyFilter &filter);
    // As of the last update().
    const std::vector<HierarchyRow> &rows() const { return rows_; }
    // The row of an entity, or rows().size() when it has none (closed above it, or filtered out).
    std::size_t row_of(EntityId id) const;
    // The root entities filed in a folder, ascending; while filtering, those that pass.
    const std::vector<EntityId> &contents(std::uint64_t folder) const;
    // The entities of the rows from one to the other, in tree order; empty when either has no row.
    std::vector<EntityId> between(EntityId one, EntityId other) const;
    // Closes or opens a row from the next update on. Nothing happens while filtering: the filter keeps the rows open.
    void set_open(const HierarchyRow &row, bool open);
    // Opens every entity above `id` and the folders they are filed in, so its row is there from the next update on (unless
    // the filter leaves it out).
    void reveal(const Scene &scene, const EditorFolders &folders, EntityId id);
    std::uint64_t builds() const { return builds_; } // How often the list was made, for tests.
};
} // namespace engine::editor
