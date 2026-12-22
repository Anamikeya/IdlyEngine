#pragma once
#include <engine/scene/Scene.hpp>
#include <cstddef>
#include <set>
#include <utility>
#include <vector>

namespace engine::editor {
// Walks a tree depth first, each node before the nodes under it (the order a recursive walk gives), with its own stack
// on the heap: a hierarchy of any depth walks in the same small amount of call stack. The Scene Hierarchy draws
// through it, so a parent chain thousands deep cannot overflow the stack (Milestone 12 limits, issue 2).
//
// `enter(node, inside)` handles one node. It returns true when the walk goes into the node, after filling `inside`
// with the nodes under it, in order (it may leave it empty). `leave(node)` is called once for each node entered, after
// the last node under it was handled; nodes not entered are never left.
template <class Node, class Enter, class Leave>
void walk_tree(std::vector<Node> top, Enter &&enter, Leave &&leave) {
    struct Level {
        std::vector<Node> nodes;
        std::size_t next = 0;
        bool entered = false; // False only for the top: no node owns it.
        Node owner{};
    };
    std::vector<Level> stack;
    stack.push_back({std::move(top), 0, false, Node{}});
    while (!stack.empty()) {
        if (stack.back().next == stack.back().nodes.size()) {
            const bool entered = stack.back().entered;
            const Node owner = stack.back().owner;
            stack.pop_back();
            if (entered) leave(owner);
            continue;
        }
        const Node node = stack.back().nodes[stack.back().next++];
        std::vector<Node> inside;
        if (enter(node, inside)) stack.push_back({std::move(inside), 0, true, node});
    }
}

// Adds `id` and every ancestor of it to `into`: `up(id)` gives the parent, 0 at the root or for one not in the tree.
// Each walk up stops at the first entity already in, whose ancestors are in too, so adding every entity of a chain
// passes each link once. (The Scene Hierarchy's search keeps the rows that lead to a match this way.)
// `into` is a std::set or a std::unordered_set.
template <class Set, class Up>
void add_with_ancestors(Set &into, EntityId id, Up &&up) {
    if (!into.insert(id).second) return;
    for (EntityId p = up(id); p && into.insert(p).second; p = up(p)) {}
}

// `from` and every entity under them, found down through each entity's children: each entity once, whatever the depth
// of the hierarchy. (Walking up from every entity instead takes entities times depth: on a chain 100,000 deep, about
// five billion steps.)
inline std::set<EntityId> with_descendants(const Scene &scene, std::set<EntityId> from) {
    std::vector<EntityId> pending(from.begin(), from.end());
    while (!pending.empty()) {
        const auto at = pending.back();
        pending.pop_back();
        if (const auto *kids = scene.children_of(at))
            for (const auto kid : *kids)
                if (from.insert(kid).second) pending.push_back(kid);
    }
    return from;
}

// Of `ids`, those with none of the others above them, ascending: what to delete or move so the rest go with them.
// Found down from each, each entity under them once, so many ids in a deep chain cost the chain, not ids times depth.
inline std::vector<EntityId> topmost(const Scene &scene, const std::set<EntityId> &ids) {
    std::set<EntityId> below; // Strictly under one of `ids`.
    std::set<EntityId> walked;
    std::vector<EntityId> pending;
    for (const auto id : ids) {
        if (!walked.insert(id).second) continue;
        pending.push_back(id);
        while (!pending.empty()) {
            const auto at = pending.back();
            pending.pop_back();
            if (const auto *kids = scene.children_of(at))
                for (const auto kid : *kids) {
                    below.insert(kid);
                    if (walked.insert(kid).second) pending.push_back(kid);
                }
        }
    }
    std::vector<EntityId> out;
    for (const auto id : ids)
        if (!below.contains(id)) out.push_back(id);
    return out;
}
} // namespace engine::editor
