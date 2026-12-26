#pragma once
#include <engine/scene/Scene.hpp>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <unordered_set>
#include <vector>

namespace engine::editor {
// The selected entities. Panels read and write this and never talk to each other, and listeners hear of every real
// change. Selecting is not an edit: it joins no undo step and does not make the scene dirty.
//
// Of an instance set, some placements can be selected by themselves, by index (Milestone 12, slice 2c). The set's entity is
// then among the selected ones too, so panels show it, but not wholly(): what moves, copies, hides or deletes entities asks
// for that, and does the same to the placements of the others. EditorSession keeps the indices right through every edit.
class SelectionSet {
    std::vector<EntityId> items_; // In the order they were selected.
    std::unordered_set<EntityId> members_; // The same ones, for contains(): asked for every row and object drawn (Milestone 12).
    std::map<EntityId, std::vector<std::uint32_t>> instances_; // Of sets not selected wholly: never empty, in the order they were selected.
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
    void make_primary(EntityId id) {
        if (!members_.insert(id).second) items_.erase(std::ranges::find(items_, id));
        items_.push_back(id);
        primary_ = id;
    }
public:
    EntityId primary() const noexcept { return primary_; }
    const std::vector<EntityId> &items() const noexcept { return items_; }
    std::size_t size() const noexcept { return items_.size(); }
    bool empty() const noexcept { return items_.empty(); }
    bool contains(EntityId id) const noexcept { return members_.contains(id); }
    // Selected itself, not by some of its placements.
    bool wholly(EntityId id) const noexcept { return contains(id) && !instances_.contains(id); }
    // The placements selected of a set, by index in the order they were selected; null when none is by itself.
    const std::vector<std::uint32_t> *instances(EntityId id) const {
        const auto found = instances_.find(id);
        return found == instances_.end() ? nullptr : &found->second;
    }
    const std::map<EntityId, std::vector<std::uint32_t>> &instances() const noexcept { return instances_; }
    // The placement gizmos and the Inspector follow: the last one selected, when the primary entity's are selected by themselves.
    std::optional<std::uint32_t> primary_instance() const {
        const auto *some = instances(primary_);
        return some ? std::optional(some->back()) : std::nullopt;
    }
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
        if (unique == items_ && primary == primary_ && instances_.empty()) return;
        instances_.clear();
        items_ = std::move(unique); members_ = std::move(members); primary_ = primary;
        changed();
    }
    void clear() { set(std::span<const EntityId>{}); }
    // Adds it as the new primary one, or takes it away if it was selected: a Ctrl+click. A set with some placements selected
    // is selected wholly instead.
    void toggle(EntityId id) {
        if (!id) return;
        if (instances_.erase(id)) { make_primary(id); changed(); return; }
        if (contains(id)) { remove(id); return; }
        items_.push_back(id); members_.insert(id); primary_ = id;
        changed();
    }
    // Selects these placements of a set, in place of what was selected of it, and makes it the primary one; `add` keeps the
    // other selected entities. The last is the primary placement; repeats are dropped. With none, the set is not selected.
    void set_instances(EntityId id, std::span<const std::uint32_t> indices, bool add = false) {
        if (!id) return;
        std::vector<std::uint32_t> unique;
        std::unordered_set<std::uint32_t> seen;
        for (const auto index : indices) if (seen.insert(index).second) unique.push_back(index);
        if (unique.empty()) { if (add) remove(id); else clear(); return; }
        if (primary_ == id && (add || items_.size() == 1))
            if (const auto *now = instances(id); now && *now == unique) return;
        if (!add) { items_.clear(); members_.clear(); instances_.clear(); }
        instances_[id] = std::move(unique);
        make_primary(id);
        changed();
    }
    // Adds a placement as the new primary one, or takes it away if it was selected by itself: a Ctrl+click on it. Of a set
    // selected wholly it takes the set away, as toggle() does: what was clicked is selected, so it goes, and nothing is left
    // selected by halves.
    void toggle_instance(EntityId id, std::uint32_t index) {
        if (wholly(id)) { remove(id); return; }
        std::vector<std::uint32_t> next;
        if (const auto *now = instances(id)) next = *now;
        if (const auto at = std::ranges::find(next, index); at != next.end()) next.erase(at);
        else next.push_back(index);
        // Taking one away leaves the primary entity as it is, unless it was the last of its set.
        const auto primary = primary_;
        const bool taken = instances(id) && next.size() < instances(id)->size();
        if (taken && !next.empty() && primary != id) { instances_[id] = std::move(next); changed(); return; }
        set_instances(id, next, true);
    }
    // Selects just what `other` has selected; the listeners stay these.
    void restore(const SelectionSet &other) {
        items_ = other.items_;
        members_ = other.members_;
        instances_ = other.instances_;
        primary_ = other.primary_;
        changed();
    }
    // The set's placements were numbered anew: `now` gives an index's new one, or none for a placement that is gone. A set
    // with none left is no longer selected; it never becomes selected wholly by that.
    template<class Now> void renumber(EntityId id, Now now) {
        const auto found = instances_.find(id);
        if (found == instances_.end()) return;
        std::vector<std::uint32_t> kept;
        for (const auto index : found->second) if (const std::optional<std::uint32_t> at = now(index)) kept.push_back(*at);
        if (kept == found->second) return;
        if (kept.empty()) { remove(id); return; }
        found->second = std::move(kept);
        changed();
    }
    void remove(EntityId id) {
        if (!members_.erase(id)) return;
        instances_.erase(id);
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
        std::erase_if(instances_, [this](const auto &entry) { return !contains(entry.first); });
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
// scene components, so nothing saves, copies or undoes them. A set with only some placements selected has them too.
struct SelectedTag {};
struct PrimarySelectedTag {}; // On the primary entity as well as SelectedTag.
// Adds and removes the tags so that exactly the selected entities of `scene` carry them. Returns how many changed.
std::size_t apply_selection_tags(Scene &scene, const SelectionSet &selection);
} // namespace engine::editor
