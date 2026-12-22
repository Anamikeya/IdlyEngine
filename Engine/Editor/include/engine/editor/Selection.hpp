#pragma once
#include <engine/scene/Scene.hpp>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <unordered_set>
#include <vector>

namespace engine::editor {
// The selected entities. Panels read and write this and never talk to each other, and listeners hear of every real
// change. Selecting is not an edit: it joins no undo step and does not make the scene dirty.
class SelectionSet {
    std::vector<EntityId> items_; // In the order they were selected.
    std::unordered_set<EntityId> members_; // The same ones, for contains(): asked for every row and object drawn (Milestone 12).
    EntityId primary_ = 0;        // The last one selected; 0 when empty. Gizmos and the Inspector follow it.
    std::map<std::uint64_t, std::function<void()>> listeners_;
    std::uint64_t next_listener_ = 1;
    std::uint64_t changes_ = 0;
    void changed() {
        ++changes_;
        // A copy, so a listener may unsubscribe while being told.
        const auto listeners = listeners_;
        for (const auto &[token, listener] : listeners) listener();
    }
public:
    EntityId primary() const noexcept { return primary_; }
    const std::vector<EntityId> &items() const noexcept { return items_; }
    std::size_t size() const noexcept { return items_.size(); }
    bool empty() const noexcept { return items_.empty(); }
    bool contains(EntityId id) const noexcept { return members_.contains(id); }
    // Counts real changes, for whoever polls instead of listening.
    std::uint64_t changes() const noexcept { return changes_; }
    // Replaces the selection with one entity; zero clears it.
    void set(EntityId id) {
        if (id) set(std::span<const EntityId>(&id, 1)); else clear();
    }
    // Replaces the selection. The last entity becomes the primary one; zeros and repeats are dropped.
    void set(std::span<const EntityId> ids) {
        std::vector<EntityId> unique;
        std::unordered_set<EntityId> members;
        for (const auto id : ids) if (id && members.insert(id).second) unique.push_back(id);
        const EntityId primary = unique.empty() ? 0 : unique.back();
        if (unique == items_ && primary == primary_) return;
        items_ = std::move(unique); members_ = std::move(members); primary_ = primary;
        changed();
    }
    void clear() { set(std::span<const EntityId>{}); }
    // Adds it as the new primary one, or takes it away if it was selected: a Ctrl+click.
    void toggle(EntityId id) {
        if (!id) return;
        if (contains(id)) { remove(id); return; }
        items_.push_back(id); members_.insert(id); primary_ = id;
        changed();
    }
    void remove(EntityId id) {
        if (!members_.erase(id)) return;
        items_.erase(std::ranges::find(items_, id));
        if (primary_ == id) primary_ = items_.empty() ? 0 : items_.back();
        changed();
    }
    // Drops what `keep` refuses, such as entities that no longer exist.
    template<class Keep> void retain(Keep keep) {
        std::vector<EntityId> kept;
        for (const auto id : items_) if (keep(id)) kept.push_back(id);
        if (kept.size() == items_.size()) return;
        items_ = std::move(kept);
        members_ = std::unordered_set<EntityId>(items_.begin(), items_.end());
        if (!contains(primary_)) primary_ = items_.empty() ? 0 : items_.back();
        changed();
    }
    // Calls `listener` after each change. Returns the token for unsubscribe().
    std::uint64_t subscribe(std::function<void()> listener) {
        listeners_.emplace(next_listener_, std::move(listener));
        return next_listener_++;
    }
    void unsubscribe(std::uint64_t token) { listeners_.erase(token); }
};
// The selection as Flecs tags on the entities of the scene being shown (Milestone 5, slice 7), for systems and queries
// that work on the ECS. The SelectionSet stays the source of truth, since it keeps the order and the primary entity. The
// session makes the tags match it before each frame, and the frame outlines the same entities. They are not
// scene components, so nothing saves, copies or undoes them.
struct SelectedTag {};
struct PrimarySelectedTag {}; // On the primary entity as well as SelectedTag.
// Adds and removes the tags so that exactly the selected entities of `scene` carry them. Returns how many changed.
std::size_t apply_selection_tags(Scene &scene, const SelectionSet &selection);
} // namespace engine::editor
