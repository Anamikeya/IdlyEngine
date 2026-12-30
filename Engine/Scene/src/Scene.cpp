#include "Checks.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <engine/scene/Scene.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
namespace engine {
namespace {
bool unit(double v) { return std::isfinite(v) && v >= 0 && v <= 1; }
bool color(const Vec3 &c) { return unit(c.x) && unit(c.y) && unit(c.z); }
bool valid_ref(const AssetRef &ref) {
    if (ref.empty())
        return ref.path.empty();
    return !ref.path.empty() && ref.path.size() <= max_asset_path_bytes &&
           std::none_of(ref.path.begin(), ref.path.end(), [](char c) { return static_cast<unsigned char>(c) < 32; });
}
Result<void> validate_components(const Components &c) {
    if (const auto &m = c.mesh) {
        if (m->mesh != BuiltinMesh::Cube && m->mesh != BuiltinMesh::Sphere && m->mesh != BuiltinMesh::Plane)
            return fail(ErrorCode::InvalidArgument, "Unknown built-in mesh");
        if (!color(m->color) || !unit(m->roughness) || !unit(m->metallic))
            return fail(ErrorCode::InvalidArgument, "Mesh color, roughness and metallic must be within [0, 1]");
        if (!valid_ref(m->mesh_asset) || !valid_ref(m->texture) || !valid_ref(m->material))
            return fail(ErrorCode::InvalidArgument, "An asset reference needs both an ID and a short path, or neither");
        if (!std::isfinite(m->uv_scale_u) || !std::isfinite(m->uv_scale_v) || m->uv_scale_u <= 0 || m->uv_scale_v <= 0)
            return fail(ErrorCode::InvalidArgument, "Mesh UV scale must be positive");
        if (m->material_slots.size() > max_material_slots)
            return fail(ErrorCode::InvalidArgument, "Too many material slots on one mesh");
        std::uint32_t next_slot = 0;
        for (const auto &slot : m->material_slots) {
            if (slot.slot < next_slot || slot.material.empty() || !valid_ref(slot.material))
                return fail(ErrorCode::InvalidArgument, "Material slots need ascending indices and a material reference");
            next_slot = slot.slot + 1;
        }
    }
    if (const auto &cam = c.camera) {
        if (!std::isfinite(cam->vertical_fov_degrees) || cam->vertical_fov_degrees < 1 || cam->vertical_fov_degrees > 179 ||
            !std::isfinite(cam->near_plane) || !std::isfinite(cam->far_plane) || cam->near_plane <= 0 ||
            cam->far_plane <= cam->near_plane)
            return fail(ErrorCode::InvalidArgument, "Camera needs a 1..179 degree field of view and 0 < near < far");
    }
    if (const auto &l = c.light) {
        if (l->type != LightType::Directional && l->type != LightType::Point && l->type != LightType::Spot)
            return fail(ErrorCode::InvalidArgument, "Unknown light type");
        if (!std::isfinite(l->inner_cone_degrees) || !std::isfinite(l->outer_cone_degrees) || l->inner_cone_degrees < 0 ||
            l->inner_cone_degrees > l->outer_cone_degrees || l->outer_cone_degrees > 90)
            return fail(ErrorCode::InvalidArgument, "Spot cones need 0 <= inner <= outer <= 90 degrees");
        if (!color(l->color) || !std::isfinite(l->intensity) || l->intensity < 0 || !std::isfinite(l->range) ||
            l->range <= 0)
            return fail(ErrorCode::InvalidArgument, "Light color must be within [0, 1], intensity >= 0 and range > 0");
    }
    const auto finite = [](const Vec3 &v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
    const auto nonnegative = [](double v) { return std::isfinite(v) && v >= 0; };
    if (const auto &v = c.environment) {
        if (v->source != EnvironmentSource::None && v->source != EnvironmentSource::Procedural && v->source != EnvironmentSource::Image)
            return fail(ErrorCode::InvalidArgument, "Unknown environment source");
        if (!valid_ref(v->image) || (v->source == EnvironmentSource::Image && v->image.empty()))
            return fail(ErrorCode::InvalidArgument, "An image environment needs an image reference");
        if (!color(v->sky_color) || !color(v->horizon_color) || !color(v->ground_color) || !nonnegative(v->intensity) ||
            !std::isfinite(v->rotation_degrees) || !std::isfinite(v->ev100) || v->ev100 < -20 || v->ev100 > 30 ||
            !(v->shadow_distance > 0) || !std::isfinite(v->shadow_distance))
            return fail(ErrorCode::InvalidArgument, "Environment colors must be within [0, 1], intensity >= 0, EV100 within [-20, 30] and shadow distance > 0");
        if (v->tone_mapping < ToneMapping::Aces || v->tone_mapping > ToneMapping::Linear || v->shadow_quality > ShadowQuality::High)
            return fail(ErrorCode::InvalidArgument, "Unknown tone mapping or shadow quality");
    }
    const auto identifier = [](const std::string &text) {
        return !text.empty() && text.size() <= 32 && std::all_of(text.begin(), text.end(), [](char ch) {
            return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_';
        });
    };
    if (c.behaviors.size() > max_behaviors_per_entity)
        return fail(ErrorCode::InvalidArgument, "Too many behaviors on one entity");
    for (std::size_t i = 0; i < c.behaviors.size(); ++i) {
        const auto &b = c.behaviors[i];
        if (!identifier(b.type) || b.values.size() > max_behavior_values)
            return fail(ErrorCode::InvalidArgument, "A behavior needs a type of 1..32 of [a-z0-9_] and at most 32 values");
        for (std::size_t j = 0; j < i; ++j)
            if (c.behaviors[j].type == b.type)
                return fail(ErrorCode::InvalidArgument, "A behavior type appears twice on one entity");
        for (std::size_t j = 0; j < b.values.size(); ++j) {
            if (!identifier(b.values[j].first) || !std::isfinite(b.values[j].second))
                return fail(ErrorCode::InvalidArgument, "Behavior values need a key of 1..32 of [a-z0-9_] and a finite number");
            for (std::size_t k = 0; k < j; ++k)
                if (b.values[k].first == b.values[j].first)
                    return fail(ErrorCode::InvalidArgument, "A behavior key appears twice");
        }
    }
    if (const auto &p = c.emitter) {
        if (!valid_ref(p->effect))
            return fail(ErrorCode::InvalidArgument, "An asset reference needs both an ID and a short path, or neither");
        if (!std::isfinite(p->rate_scale) || p->rate_scale < 0 || p->rate_scale > 1000)
            return fail(ErrorCode::InvalidArgument, "Emitter rate scale must be within [0, 1000]");
    }
    // Clip and bone names: what a model file may call them, without control characters.
    const auto joint_name = [](const std::string &text, bool allow_empty) {
        return (allow_empty || !text.empty()) && text.size() <= max_clip_name_bytes &&
               std::none_of(text.begin(), text.end(), [](char ch) { return static_cast<unsigned char>(ch) < 32 || ch == 127; });
    };
    if (const auto &a = c.animator) {
        if (!valid_ref(a->clips) || !valid_ref(a->graph))
            return fail(ErrorCode::InvalidArgument, "An asset reference needs both an ID and a short path, or neither");
        if (!joint_name(a->clip, true))
            return fail(ErrorCode::InvalidArgument, "A clip name is at most 256 bytes, without control characters");
        if (!std::isfinite(a->speed) || std::abs(a->speed) > 10 || !std::isfinite(a->start_time) || a->start_time < 0 || a->start_time > 3600)
            return fail(ErrorCode::InvalidArgument, "Animator speed must be within [-10, 10] and start time within [0, 3600] s");
    }
    if (const auto &b = c.attach; b && !joint_name(b->bone, false))
        return fail(ErrorCode::InvalidArgument, "A bone name is 1 to 256 bytes, without control characters");
    if (const auto &r = c.ragdoll) {
        const auto within = [](double v, double lo, double hi) { return std::isfinite(v) && v >= lo && v <= hi; };
        if (r->trigger != RagdollTrigger::OnDeath && r->trigger != RagdollTrigger::OnDemand && r->trigger != RagdollTrigger::Never)
            return fail(ErrorCode::InvalidArgument, "Unknown ragdoll trigger");
        if (!within(r->density, 1, 100000) || !within(r->swing_degrees, 0, 180) || !within(r->twist_degrees, 0, 178) ||
            !within(r->joint_friction, 0, 10))
            return fail(ErrorCode::InvalidArgument,
                        "Ragdoll density must be within [1, 100000], swing [0, 180], twist [0, 178] and joint friction [0, 10]");
        if (r->bones.size() > max_ragdoll_bones)
            return fail(ErrorCode::InvalidArgument, "A ragdoll has settings for at most 256 bones");
        for (std::size_t i = 0; i < r->bones.size(); ++i) {
            const auto &b = r->bones[i];
            if (!joint_name(b.bone, false))
                return fail(ErrorCode::InvalidArgument, "A bone name is 1 to 256 bytes, without control characters");
            for (std::size_t k = 0; k < i; ++k)
                if (r->bones[k].bone == b.bone)
                    return fail(ErrorCode::InvalidArgument, "A ragdoll has settings for bone '" + b.bone + "' twice");
            if ((b.body != RagdollBody::Auto && b.body != RagdollBody::Own && b.body != RagdollBody::None) || !within(b.radius, 0, 100) ||
                !within(b.density, 0, 100000) || !(b.swing_degrees == -1 || within(b.swing_degrees, 0, 180)) ||
                !(b.twist_degrees == -1 || within(b.twist_degrees, 0, 178)))
                return fail(ErrorCode::InvalidArgument, "Ragdoll bone '" + b.bone +
                                                            "': radius within [0, 100], density [0, 100000], swing -1 or [0, 180], twist -1 or [0, 178]");
        }
    }
    if (const auto &s = c.script) {
        if (!valid_ref(s->script))
            return fail(ErrorCode::InvalidArgument, "An asset reference needs both an ID and a short path, or neither");
        if (s->properties.size() > max_script_properties)
            return fail(ErrorCode::InvalidArgument, "A script component holds at most 64 property values");
        for (std::size_t i = 0; i < s->properties.size(); ++i) {
            const auto &p = s->properties[i];
            if (!valid_interact_name(p.name)) // A Lua name is made the same way.
                return fail(ErrorCode::InvalidArgument, "A script property is named by 1 to 64 letters, digits or '_', not starting with a digit");
            for (std::size_t k = 0; k < i; ++k)
                if (s->properties[k].name == p.name)
                    return fail(ErrorCode::InvalidArgument, "Script property '" + p.name + "' appears twice");
            const bool valid = std::visit(
                [&](const auto &v) {
                    using T = std::decay_t<decltype(v)>;
                    if constexpr (std::is_same_v<T, double>)
                        return std::isfinite(v);
                    else if constexpr (std::is_same_v<T, std::string>)
                        return v.size() <= max_script_text_bytes &&
                               std::none_of(v.begin(), v.end(), [](char ch) { return static_cast<unsigned char>(ch) < 32; });
                    else if constexpr (std::is_same_v<T, Vec3>)
                        return finite(v);
                    else if constexpr (std::is_same_v<T, ScriptColor>)
                        return unit(v.r) && unit(v.g) && unit(v.b) && unit(v.a);
                    else if constexpr (std::is_same_v<T, AssetRef>)
                        return valid_ref(v);
                    else
                        return true;
                },
                p.value);
            if (!valid)
                return fail(ErrorCode::InvalidArgument, "Script property '" + p.name +
                                                            "': numbers and vectors must be finite, colors within [0, 1], text one line of at most 4096 bytes");
        }
    }
    if (const auto &b = c.body) {
        if (b->kind != BodyKind::Static && b->kind != BodyKind::Kinematic && b->kind != BodyKind::Dynamic)
            return fail(ErrorCode::InvalidArgument, "Unknown rigid body kind");
        if (!finite(b->linear_velocity) || !finite(b->angular_velocity) || !nonnegative(b->linear_damping) ||
            !nonnegative(b->angular_damping) || !std::isfinite(b->gravity_scale))
            return fail(ErrorCode::InvalidArgument, "Rigid body values must be finite and damping >= 0");
    }
    if (c.colliders.size() > max_colliders_per_entity)
        return fail(ErrorCode::InvalidArgument, "Too many colliders on one entity");
    for (const auto &k : c.colliders) {
        const auto &q = k.rotation;
        if (k.shape != ColliderShape::Sphere && k.shape != ColliderShape::Box && k.shape != ColliderShape::Capsule &&
            k.shape != ColliderShape::Mesh && k.shape != ColliderShape::Hull)
            return fail(ErrorCode::InvalidArgument, "Unknown collider shape");
        // Milestone 10: Box3D's triangle meshes touch nothing but from a static body.
        if (k.shape == ColliderShape::Mesh && c.body && c.body->kind != BodyKind::Static)
            return fail(ErrorCode::InvalidArgument, "A Mesh collider only works on a static body (or no body): make it a Hull to move, "
                                                    "or make the body static");
        // Other shapes ignore a model (one left from a Mesh or Hull it was), and the scene file keeps it only for these two.
        if (!valid_ref(k.model)) return fail(ErrorCode::InvalidArgument, "A collider's model reference needs both its id and its path");
        if (!finite(k.center) || !std::isfinite(q.x) || !std::isfinite(q.y) || !std::isfinite(q.z) || !std::isfinite(q.w) ||
            std::abs(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w - 1) > 1e-6)
            return fail(ErrorCode::InvalidArgument, "Collider placement must be finite with a unit-length rotation");
        if (!(k.half_extents.x > 0) || !(k.half_extents.y > 0) || !(k.half_extents.z > 0) || !finite(k.half_extents) ||
            !(k.radius > 0) || !std::isfinite(k.radius) || !nonnegative(k.half_height))
            return fail(ErrorCode::InvalidArgument, "Collider sizes must be positive (half height >= 0)");
        if (!nonnegative(k.density) || !nonnegative(k.friction) || !unit(k.restitution))
            return fail(ErrorCode::InvalidArgument, "Collider density and friction must be >= 0, restitution within [0, 1]");
    }
    if (const auto &s = c.instances) {
        if (s->collide > InstanceCollision::Mesh)
            return fail(ErrorCode::InvalidArgument, "Unknown instance collision");
        if (!c.mesh)
            return fail(ErrorCode::InvalidArgument, "An instance set needs a mesh on its entity: the one it places");
        if (s->placements.size() > max_instances_per_set)
            return fail(ErrorCode::InvalidArgument, "An instance set holds at most " + std::to_string(max_instances_per_set) + " instances, and this one would have " +
                                                        std::to_string(s->placements.size()));
        // Asked of each block once, when it was made, so this looks at no placement.
        if (const auto bad = s->placements.first_invalid())
            return fail(ErrorCode::InvalidArgument, "Instance " + std::to_string(*bad) + ": " + detail::check_transform(s->placements[*bad]).error().message);
        if (s->collide == InstanceCollision::Mesh)
            if (const auto mirrored = s->placements.first_mirrored())
                return fail(ErrorCode::InvalidArgument, "Instance " + std::to_string(*mirrored) + ": a set that collides as its mesh needs scales above 0");
    }
    if (const auto &i = c.interact) {
        constexpr const char *name = " is 1 to 64 letters, digits or '_', not starting with a digit";
        if (!valid_ref(i->object))
            return fail(ErrorCode::InvalidArgument, "An asset reference needs both an ID and a short path, or neither");
        if (!i->key.empty() && !valid_interact_name(i->key))
            return fail(ErrorCode::InvalidArgument, "Key '" + i->key + "': a key" + name + ", or empty");
        if (i->states.size() > max_interact_states || i->links.size() > max_interact_links)
            return fail(ErrorCode::InvalidArgument, "An interactive object has at most 16 states of its own and 16 links");
        for (std::size_t k = 0; k < i->states.size(); ++k) {
            const auto &s = i->states[k];
            if (!valid_interact_name(s.state) || !valid_interact_name(s.value))
                return fail(ErrorCode::InvalidArgument, "State '" + s.state + "' '" + s.value + "': a state and its value" + name);
            for (std::size_t j = 0; j < k; ++j)
                if (i->states[j].state == s.state)
                    return fail(ErrorCode::InvalidArgument, "State '" + s.state + "' appears twice");
        }
        for (std::size_t k = 0; k < i->links.size(); ++k) {
            const auto &l = i->links[k];
            if (!valid_interact_name(l.state) || !valid_interact_name(l.key) || !valid_interact_name(l.other))
                return fail(ErrorCode::InvalidArgument, "Link of '" + l.state + "' to '" + l.key + "' '" + l.other + "': a state or key" + name);
            for (std::size_t j = 0; j < k; ++j)
                if (i->links[j].state == l.state)
                    return fail(ErrorCode::InvalidArgument, "State '" + l.state + "' follows two others");
        }
    }
    return {};
}
// True when it changed the entity.
template <class T> bool mirror(flecs::entity e, const std::optional<T> &value) {
    if (!value) {
        if (!e.has<T>())
            return false;
        e.remove<T>();
        return true;
    }
    if (e.has<T>() && e.get<T>() == *value)
        return false;
    e.set<T>(*value);
    return true;
}
template <class T> std::optional<T> read(flecs::entity e) {
    if (!e.has<T>())
        return std::nullopt;
    return e.get<T>();
}
// Flecs component holding an entity's collider list; absent when the list is empty.
struct ColliderList {
    std::vector<ColliderComponent> items;
    bool operator==(const ColliderList &) const = default;
};
bool mirror(flecs::entity e, const std::vector<ColliderComponent> &colliders) {
    return mirror(e, colliders.empty() ? std::nullopt : std::optional<ColliderList>(ColliderList{colliders}));
}
std::vector<ColliderComponent> read_colliders(flecs::entity e) {
    return e.has<ColliderList>() ? e.get<ColliderList>().items : std::vector<ColliderComponent>{};
}
struct BehaviorList {
    std::vector<BehaviorComponent> items;
    bool operator==(const BehaviorList &) const = default;
};
bool mirror(flecs::entity e, const std::vector<BehaviorComponent> &behaviors) {
    return mirror(e, behaviors.empty() ? std::nullopt : std::optional<BehaviorList>(BehaviorList{behaviors}));
}
std::vector<BehaviorComponent> read_behaviors(flecs::entity e) {
    return e.has<BehaviorList>() ? e.get<BehaviorList>().items : std::vector<BehaviorComponent>{};
}
Result<void> check_instance_count(std::size_t count) {
    if (count > max_instances_per_scene)
        return fail(ErrorCode::InvalidArgument, "A scene holds at most " + std::to_string(max_instances_per_scene) + " instances in all its sets, and this one would have " +
                                                    std::to_string(count));
    return {};
}
Error same_key(const std::string &key, EntityId first, EntityId second) {
    return fail(ErrorCode::InvalidArgument, "Key '" + key + "' is that of entity " + std::to_string(first) + " and of entity " + std::to_string(second) +
                                                ": a key is unique in its scene");
}
// The first ring (by entity, then by the link's place) that is met from these entities up, whatever leads into it.
// `interact_of` gives an entity's component or null, `by_key` the entity with a key or 0.
template <class InteractOf, class ByKey> Result<void> check_rings(std::span<const EntityId> from, const InteractOf &interact_of, const ByKey &by_key) {
    using Node = std::pair<EntityId, std::size_t>; // An entity and the place of one of its links.
    const auto next = [&](const Node &node) -> std::optional<Node> {
        const auto &link = interact_of(node.first)->links[node.second];
        const EntityId other = by_key(link.key);
        const auto *there = other ? interact_of(other) : nullptr;
        if (!there)
            return std::nullopt;
        for (std::size_t i = 0; i < there->links.size(); ++i)
            if (there->links[i].state == link.other)
                return Node{other, i};
        return std::nullopt;
    };
    std::map<Node, std::size_t> walked; // By which walk.
    std::optional<Node> lowest;
    std::size_t walk = 0;
    for (const EntityId id : from) {
        const auto *interact = interact_of(id);
        for (std::size_t i = 0; interact && i < interact->links.size(); ++i) {
            ++walk;
            for (std::optional<Node> at = Node{id, i}; at; at = next(*at)) {
                const auto [known, added] = walked.try_emplace(*at, walk);
                if (added)
                    continue;
                if (known->second == walk) { // Met itself: once around for its lowest.
                    const Node start = *at;
                    do {
                        lowest = lowest ? std::min(*lowest, *at) : *at;
                        at = next(*at);
                    } while (*at != start);
                }
                break;
            }
        }
    }
    if (!lowest)
        return {};
    std::string ring;
    std::size_t told = 0;
    for (Node at = *lowest; told == 0 || at != *lowest; at = *next(at)) {
        const auto &link = interact_of(at.first)->links[at.second];
        if (++told > 4) {
            ring += ", and so on";
            break;
        }
        ring += std::string(told == 1 ? "" : ", ") + '\'' + link.state + "' of '" + interact_of(at.first)->key + "' follows '" + link.other + "' of '" + link.key + '\'';
    }
    return fail(ErrorCode::Cycle, "States follow each other in a ring: " + ring);
}
// The two rules above for a whole scene, in its order.
Result<void> check_interacts(const SceneSnapshot &s) {
    std::map<std::string_view, EntityId> keys;
    std::vector<EntityId> linked;
    for (const auto &e : s.entities)
        if (const auto &i = e.components.interact) {
            if (!i->key.empty())
                if (const auto [there, added] = keys.emplace(i->key, e.id); !added)
                    return same_key(i->key, there->second, e.id);
            if (!i->links.empty())
                linked.push_back(e.id);
        }
    return check_rings(linked,
                       [&](EntityId id) -> const InteractComponent * {
                           const auto &c = std::ranges::lower_bound(s.entities, id, {}, &EntityRecord::id)->components.interact;
                           return c ? &*c : nullptr;
                       },
                       [&](const std::string &key) {
                           const auto found = keys.find(key);
                           return found == keys.end() ? EntityId{0} : found->second;
                       });
}
// The revision of an instance set's numbering (Scene::instance_revision), beside the set.
struct InstanceRevision {
    std::uint64_t value = 0;
    bool operator==(const InstanceRevision &) const = default;
};
} // namespace
bool valid_interact_name(std::string_view name) noexcept {
    const auto letter = [](char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_'; };
    return !name.empty() && name.size() <= max_interact_key_bytes && letter(name[0]) &&
           std::all_of(name.begin(), name.end(), [&](char ch) { return letter(ch) || (ch >= '0' && ch <= '9'); });
}
std::string next_free_key(std::string_view key, const std::function<bool(const std::string &)> &taken) {
    // "chair_7" counts on from 7; "chair_007" and "room_12345678" are names, not counts.
    std::uint64_t number = 1;
    if (const auto line = key.rfind('_'); line != std::string_view::npos && line > 0) {
        const auto digits = key.substr(line + 1);
        if (!digits.empty() && digits.size() <= 7 && digits[0] != '0' && std::all_of(digits.begin(), digits.end(), [](char ch) { return ch >= '0' && ch <= '9'; })) {
            number = 0;
            for (const char ch : digits)
                number = number * 10 + std::uint64_t(ch - '0');
            key = key.substr(0, line);
        }
    }
    for (;;) {
        const std::string end = '_' + std::to_string(++number);
        std::string next = std::string(key.substr(0, max_interact_key_bytes - end.size())) + end;
        if (!taken(next))
            return next;
    }
}
Result<void> detail::check_transform(const Transform &t) {
    const double values[] = {t.position.x, t.position.y, t.position.z, t.rotation.x,
                             t.rotation.y, t.rotation.z, t.rotation.w, t.scale.x,
                             t.scale.y,    t.scale.z};
    for (double v : values)
        if (!std::isfinite(v))
            return fail(ErrorCode::InvalidArgument, "Transform contains a non-finite value");
    double norm = t.rotation.x * t.rotation.x + t.rotation.y * t.rotation.y +
                  t.rotation.z * t.rotation.z + t.rotation.w * t.rotation.w;
    if (std::abs(norm - 1) > 1e-6)
        return fail(ErrorCode::InvalidArgument, "Quaternion must have unit length");
    if (std::abs(t.scale.x) < 1e-8 || std::abs(t.scale.y) < 1e-8 || std::abs(t.scale.z) < 1e-8)
        return fail(ErrorCode::InvalidArgument, "Scale must be invertible");
    return {};
}
namespace {
using detail::check_transform;
// What a scene requires of each entity on its own, in the order it is checked.
Result<void> check_entity(const EntityRecord &e) {
    if (e.name.empty() || e.name.size() > 256 ||
        std::any_of(e.name.begin(), e.name.end(), [](unsigned char c) { return c < 32; }))
        return fail(ErrorCode::InvalidArgument, "Names must contain 1..256 non-control bytes");
    if (auto transform = check_transform(e.transform); !transform)
        return transform.error();
    return validate_components(e.components);
}
glm::dmat4 local_matrix(const Transform &t) {
    return glm::translate(glm::dmat4(1), glm::dvec3(t.position.x, t.position.y, t.position.z)) *
           glm::mat4_cast(glm::dquat(t.rotation.w, t.rotation.x, t.rotation.y, t.rotation.z)) *
           glm::scale(glm::dmat4(1), glm::dvec3(t.scale.x, t.scale.y, t.scale.z));
}
// The world matrix of an entity: its local matrix alone at the root, else its parent's world times it.
Result<WorldTransform> world_matrix(const WorldTransform *parent, const Transform &t) {
    const auto local = local_matrix(t);
    const auto world = parent ? glm::make_mat4(parent->matrix.data()) * local : local;
    WorldTransform value;
    std::copy_n(glm::value_ptr(world), 16, value.matrix.begin());
    for (double v : value.matrix)
        if (!std::isfinite(v))
            return fail(ErrorCode::InvalidArgument, "World transform overflow");
    return value;
}
// The first placement that would overflow as an entity in its place does.
std::optional<std::size_t> first_overflowing(const WorldTransform &world, const InstanceList &placements) {
    double largest = 0;
    for (const double v : world.matrix)
        largest = std::max(largest, std::abs(v));
    // Each number of a placement's world matrix is a sum of four products, of one of these and one no larger than its
    // reach, or 1, but for rounding: twice that is room enough. Only past it is each placement asked.
    if (std::isfinite(8 * std::max(1.0, largest) * std::max(1.0, placements.reach())))
        return std::nullopt;
    for (std::size_t i = 0; i < placements.size(); ++i)
        if (!world_matrix(&world, placements[i]))
            return i;
    return std::nullopt;
}
Error overflowing(std::size_t index) {
    return fail(ErrorCode::InvalidArgument, "Instance " + std::to_string(index) + ": World transform overflow");
}
// Each entity's world matrix, in the scene's order, once the whole scene is checked.
Result<std::vector<WorldTransform>> matrices(const SceneSnapshot &s) {
    if (s.entities.size() > Scene::max_entities)
        return fail(ErrorCode::InvalidArgument, "Scene entity limit exceeded");
    if (s.next_id == 0)
        return fail(ErrorCode::InvalidArgument, "next_id must be nonzero");
    EntityId previous = 0;
    std::size_t instances = 0;
    for (const auto &e : s.entities) {
        if (e.id <= previous || e.id >= s.next_id)
            return fail(ErrorCode::InvalidArgument,
                        "IDs must be sorted, unique, nonzero and below next_id");
        previous = e.id;
        if (auto checked = check_entity(e); !checked)
            return checked.error();
        if (e.components.instances)
            instances += e.components.instances->placements.size();
    }
    if (auto fits = check_instance_count(instances); !fits)
        return fits.error();
    if (auto fits = check_interacts(s); !fits)
        return fits.error();
    constexpr std::size_t root = static_cast<std::size_t>(-1);
    std::vector<std::size_t> parents(s.entities.size(), root); // Places in the scene, not IDs.
    for (std::size_t i = 0; i < s.entities.size(); ++i) {
        const EntityId parent = s.entities[i].parent;
        if (!parent)
            continue;
        const auto it = std::ranges::lower_bound(s.entities, parent, {}, &EntityRecord::id);
        if (it == s.entities.end() || it->id != parent)
            return fail(ErrorCode::NotFound, "Parent entity does not exist");
        parents[i] = static_cast<std::size_t>(it - s.entities.begin());
    }
    // Up from each entity to one whose world is known, or the root, then down again. A walk that meets itself is a cycle;
    // what hangs in one has no world, and an overflow anywhere else is told before it.
    enum class State : std::uint8_t { New, Walked, Done, Cyclic };
    std::vector<State> states(s.entities.size(), State::New);
    std::vector<WorldTransform> out(s.entities.size());
    std::vector<std::size_t> path;
    bool cycle = false;
    for (std::size_t i = 0; i < s.entities.size(); ++i) {
        path.clear();
        std::size_t at = i;
        for (; at != root && states[at] == State::New; at = parents[at]) {
            states[at] = State::Walked;
            path.push_back(at);
        }
        const bool rooted = at == root || states[at] == State::Done;
        cycle = cycle || !rooted;
        for (auto down = path.rbegin(); down != path.rend(); ++down) {
            states[*down] = rooted ? State::Done : State::Cyclic;
            if (!rooted)
                continue;
            const std::size_t parent = parents[*down];
            auto world = world_matrix(parent == root ? nullptr : &out[parent], s.entities[*down].transform);
            if (!world)
                return world.error();
            out[*down] = world.value();
        }
    }
    if (cycle)
        return fail(ErrorCode::Cycle, "Transform hierarchy contains a cycle");
    if (instances)
        for (std::size_t i = 0; i < s.entities.size(); ++i)
            if (const auto &set = s.entities[i].components.instances)
                if (const auto bad = first_overflowing(out[i], set->placements))
                    return overflowing(*bad);
    return out;
}
// No two scenes, and no two structures of one scene, share a structure revision.
std::uint64_t new_structure_revision() {
    static std::atomic<std::uint64_t> next{1};
    return next.fetch_add(1, std::memory_order_relaxed);
}
} // namespace
Scene::Scene() : structure_revision_(new_structure_revision()), revision_(new_structure_revision()), identity_(new_structure_revision()) {
    auto &w = world_.native();
    w.component<StableId>();
    w.component<Name>();
    w.component<Parent>();
    w.component<Transform>();
    w.component<WorldTransform>();
    w.component<MeshComponent>();
    w.component<CameraComponent>();
    w.component<LightComponent>();
    w.component<RigidBodyComponent>();
    w.component<ColliderList>();
    w.component<EnvironmentComponent>();
    w.component<BehaviorList>();
    w.component<ParticleEmitterComponent>();
    w.component<AnimatorComponent>();
    w.component<AttachToBoneComponent>();
    w.component<RagdollComponent>();
    w.component<ScriptComponent>();
    w.component<InstancesComponent>();
    w.component<InstanceRevision>();
    w.component<InteractComponent>();
}
const std::string &EntityView::name() const { return entity_.get<Name>().value; }
EntityId EntityView::parent() const { return entity_.get<Parent>().value; }
const Transform &EntityView::transform() const { return entity_.get<Transform>(); }
std::span<const ColliderComponent> EntityView::colliders() const {
    const auto *list = entity_.try_get<ColliderList>();
    return list ? std::span<const ColliderComponent>(list->items) : std::span<const ColliderComponent>{};
}
std::span<const BehaviorComponent> EntityView::behaviors() const {
    const auto *list = entity_.try_get<BehaviorList>();
    return list ? std::span<const BehaviorComponent>(list->items) : std::span<const BehaviorComponent>{};
}
void Scene::require_owner() const {
    if (!on_owner_thread())
        throw std::logic_error("Scene read from non-owner thread");
}
std::vector<EntityId> Scene::ids() const {
    require_owner();
    std::vector<EntityId> out;
    out.reserve(entities_.size());
    for (const auto &entry : entities_)
        out.push_back(entry.first);
    return out;
}
EntityId Scene::find_by_name(std::string_view name) const {
    EntityId found = 0;
    for_each([&](const EntityView &e) {
        if (e.name() != name)
            return true;
        found = e.id();
        return false;
    });
    return found;
}
EntityId Scene::find_by_key(std::string_view key) const {
    require_owner();
    const auto found = keys_.find(key);
    return found == keys_.end() ? 0 : found->second;
}
std::optional<EntityView> Scene::view(EntityId id) const {
    require_owner();
    const auto it = entities_.find(id);
    if (it == entities_.end())
        return std::nullopt;
    return EntityView(world_.native().entity(it->second), id);
}
std::optional<EntityRecord> Scene::inspect(EntityId id) const {
    if (!on_owner_thread())
        throw std::logic_error("Scene inspected from non-owner thread");
    auto it = entities_.find(id);
    if (it == entities_.end())
        return std::nullopt;
    const auto e = world_.native().entity(it->second);
    return EntityRecord{id, e.get<Name>().value, e.get<Parent>().value, e.get<Transform>(),
                        {read<MeshComponent>(e), read<CameraComponent>(e), read<LightComponent>(e),
                         read<RigidBodyComponent>(e), read_colliders(e), read<EnvironmentComponent>(e), read_behaviors(e),
                         read<ParticleEmitterComponent>(e), read<AnimatorComponent>(e), read<AttachToBoneComponent>(e),
                         read<RagdollComponent>(e), read<ScriptComponent>(e), read<InstancesComponent>(e), read<InteractComponent>(e)}};
}
SceneSnapshot Scene::snapshot() const {
    if (!on_owner_thread())
        throw std::logic_error("Scene snapshot from non-owner thread");
    SceneSnapshot s;
    s.next_id = next_id_;
    s.entities.reserve(entities_.size());
    for (const auto &[id, native] : entities_) {
        (void)native;
        s.entities.push_back(*inspect(id));
    }
    return s;
}
std::optional<WorldTransform> Scene::world_transform(EntityId id) const {
    if (!on_owner_thread())
        throw std::logic_error("World transform from non-owner thread");
    auto it = entities_.find(id);
    if (it == entities_.end())
        return std::nullopt;
    return world_.native().entity(it->second).get<WorldTransform>();
}
std::optional<Transform> Scene::local_transform(EntityId id) const {
    if (!on_owner_thread())
        throw std::logic_error("Scene inspected from non-owner thread");
    auto it = entities_.find(id);
    if (it == entities_.end())
        return std::nullopt;
    return world_.native().entity(it->second).get<Transform>();
}
std::optional<EntityId> Scene::parent_of(EntityId id) const {
    if (!on_owner_thread())
        throw std::logic_error("Scene inspected from non-owner thread");
    auto it = entities_.find(id);
    if (it == entities_.end())
        return std::nullopt;
    return world_.native().entity(it->second).get<Parent>().value;
}
std::uint64_t Scene::instance_revision(EntityId id) const {
    require_owner();
    const auto it = entities_.find(id);
    if (it == entities_.end())
        return 0;
    const auto *revision = world_.native().entity(it->second).try_get<InstanceRevision>();
    return revision ? revision->value : 0;
}
void Scene::count_instances(EntityId id, const EntityRecord *now, std::size_t &count) const {
    if (now && now->components.instances)
        count += now->components.instances->placements.size();
    if (const auto it = entities_.find(id); it != entities_.end())
        if (const auto *was = world_.native().entity(it->second).try_get<InstancesComponent>())
            count -= was->placements.size();
}
Result<void> Scene::check_interacts(std::span<const Change> changes) const {
    const auto &w = world_.native();
    const auto change_of = [&](EntityId id) -> const Change * {
        const auto at = std::ranges::lower_bound(changes, id, {}, &Change::id);
        return at != changes.end() && at->id == id ? &*at : nullptr;
    };
    std::map<std::string_view, std::vector<EntityId>> holders; // Of the changed entities' keys, ascending.
    std::vector<EntityId> linked;
    for (const auto &[id, now] : changes) {
        if (!now || !now->components.interact)
            continue;
        const auto &i = *now->components.interact;
        if (!i.key.empty())
            holders[i.key].push_back(id);
        if (!i.links.empty())
            linked.push_back(id);
    }
    if (holders.empty() && linked.empty())
        return {};
    // Of a key two would have, the second by ID is what the whole scene's check stops at.
    EntityId refused = 0, first = 0;
    std::string_view key;
    for (auto &[name, ids] : holders) {
        if (const auto known = keys_.find(name); known != keys_.end() && !change_of(known->second))
            ids.insert(std::ranges::lower_bound(ids, known->second), known->second);
        if (ids.size() > 1 && (!refused || ids[1] < refused)) {
            refused = ids[1];
            first = ids[0];
            key = name;
        }
    }
    if (refused)
        return same_key(std::string(key), first, refused);
    // A new ring goes through a link that changed or an entity whose key did, and that one has a link too.
    return check_rings(linked,
                       [&](EntityId id) -> const InteractComponent * {
                           if (const auto *change = change_of(id))
                               return change->now && change->now->components.interact ? &*change->now->components.interact : nullptr;
                           return w.entity(entities_.at(id)).try_get<InteractComponent>();
                       },
                       [&](const std::string &name) -> EntityId {
                           if (const auto changed = holders.find(name); changed != holders.end())
                               return changed->second.front();
                           const auto known = keys_.find(name);
                           return known != keys_.end() && !change_of(known->second) ? known->second : 0;
                       });
}
void Scene::forget_key(EntityId id, flecs::entity e) {
    if (const auto *was = e.try_get<InteractComponent>())
        if (const auto known = keys_.find(was->key); known != keys_.end() && known->second == id)
            keys_.erase(known); // Unless another entity has taken it in this commit.
}
std::shared_ptr<TransformWatch> Scene::watch(TransformWatch::What what) const {
    require_owner();
    auto watch = std::make_shared<TransformWatch>();
    watch->what = what;
    watch->scene_ = identity_;
    std::erase_if(watches_, [](const auto &old) { return old.expired(); });
    watches_.push_back(watch);
    return watch;
}
void Scene::note_world(EntityId id) const {
    for (const auto &entry : watches_)
        if (const auto watch = entry.lock(); watch && watch->what == TransformWatch::What::Worlds)
            watch->worlds.insert(id);
}
void Scene::note_local(EntityId id, const std::optional<Transform> &was) const {
    for (const auto &entry : watches_)
        if (const auto watch = entry.lock(); watch && watch->what == TransformWatch::What::Locals)
            watch->locals.try_emplace(id, was);
}
Result<std::vector<Scene::MovedWorld>> Scene::moved_worlds(const std::map<EntityId, Transform> &moved) const {
    const auto &w = world_.native();
    const auto local_of = [&](EntityId id) -> const Transform & {
        const auto found = moved.find(id);
        return found != moved.end() ? found->second : w.entity(entities_.at(id)).get<Transform>();
    };
    std::vector<MovedWorld> out;
    for (const auto &[root, transform] : moved) {
        (void)transform;
        // Under another entity that moves, its subtree covers this one.
        bool covered = false;
        for (EntityId up = w.entity(entities_.at(root)).get<Parent>().value; up && !covered; up = w.entity(entities_.at(up)).get<Parent>().value)
            covered = moved.contains(up);
        if (covered)
            continue;
        // Breadth first from the root, each world from its parent's, as commit() computes them; the root's parent
        // does not move, so its world stands.
        const EntityId parent = w.entity(entities_.at(root)).get<Parent>().value;
        const std::size_t first = out.size();
        auto world = world_matrix(parent ? &w.entity(entities_.at(parent)).get<WorldTransform>() : nullptr, local_of(root));
        if (!world)
            return world.error();
        out.push_back({root, entities_.at(root), world.value()});
        std::vector<std::pair<EntityId, std::size_t>> queue{{root, first}}; // An entity and where its world is in `out`.
        for (std::size_t i = 0; i < queue.size(); ++i) {
            const auto kids = children_.find(queue[i].first);
            if (kids == children_.end())
                continue;
            for (const EntityId child : kids->second) {
                auto below = world_matrix(&out[queue[i].second].world, local_of(child));
                if (!below)
                    return below.error();
                queue.emplace_back(child, out.size());
                out.push_back({child, entities_.at(child), below.value()});
            }
        }
    }
    return out;
}
Result<void> Scene::check_placed(std::span<const MovedWorld> worlds, std::span<const Change> changes) const {
    const auto &w = world_.native();
    EntityId refused = 0; // The lowest, as a check of the whole scene finds it.
    std::size_t index = 0;
    const auto look = [&](EntityId id, const WorldTransform &world, const InstancesComponent *set) {
        if (!set || (refused && refused < id))
            return;
        if (const auto bad = first_overflowing(world, set->placements)) {
            refused = id;
            index = *bad;
        }
    };
    const auto set_of = [](const Change &change) { return change.now && change.now->components.instances ? &*change.now->components.instances : nullptr; };
    for (const auto &[id, native, world] : worlds) {
        const auto named = std::ranges::lower_bound(changes, id, {}, &Change::id);
        const bool changed = named != changes.end() && named->id == id;
        look(id, world, changed ? set_of(*named) : w.entity(native).try_get<InstancesComponent>());
    }
    // The changed ones that stay where they are.
    if (std::ranges::any_of(changes, set_of)) {
        std::vector<EntityId> moved;
        moved.reserve(worlds.size());
        for (const auto &entry : worlds)
            moved.push_back(entry.id);
        std::ranges::sort(moved);
        for (const auto &change : changes)
            if (const auto *set = set_of(change); set && !std::ranges::binary_search(moved, change.id))
                look(change.id, w.entity(entities_.at(change.id)).get<WorldTransform>(), set);
    }
    if (refused)
        return overflowing(index);
    return {};
}
bool Scene::holds(const EntityRecord &record) const {
    const auto it = entities_.find(record.id);
    if (it == entities_.end())
        return false;
    const auto e = world_.native().entity(it->second);
    const auto same = [&]<class T>(const std::optional<T> &value) {
        const auto *mine = e.try_get<T>();
        return mine ? value && *mine == *value : !value;
    };
    const EntityView view(e, record.id);
    const auto &c = record.components;
    return view.name() == record.name && view.parent() == record.parent && view.transform() == record.transform && same(c.mesh) &&
           same(c.camera) && same(c.light) && same(c.body) && std::ranges::equal(view.colliders(), c.colliders) && same(c.environment) &&
           std::ranges::equal(view.behaviors(), c.behaviors) && same(c.emitter) && same(c.animator) && same(c.attach) &&
           same(c.ragdoll) && same(c.script) && same(c.instances) &&
           same(c.interact);
}
bool Scene::write(const EntityRecord &record) {
    auto &w = world_.native();
    bool structural = false;
    flecs::entity e;
    if (const auto it = entities_.find(record.id); it == entities_.end()) {
        e = w.entity();
        entities_.emplace(record.id, e.id());
        note_local(record.id, std::nullopt);
        e.set<StableId>({record.id})
            .set<Name>({record.name})
            .set<Parent>({record.parent})
            .set<Transform>(record.transform);
        structural = true;
    } else {
        e = w.entity(it->second);
        if (e.get<Name>().value != record.name) {
            e.set<Name>({record.name});
            structural = true;
        }
        if (e.get<Parent>().value != record.parent) {
            e.set<Parent>({record.parent});
            structural = true;
        }
        if (e.get<Transform>() != record.transform) {
            note_local(record.id, e.get<Transform>());
            e.set<Transform>(record.transform);
        }
    }
    const auto &c = record.components;
    // Before the set is written: whether every index it had still means the placement it did.
    bool numbered = false;
    if (const auto *was = e.try_get<InstancesComponent>(); was && c.instances) {
        const auto &before = was->placements, &now = c.instances->placements;
        numbered = before.empty() || (now.numbering() == before.numbering() && now.size() >= before.size()) || now == before;
    }
    forget_key(record.id, e);
    if (c.interact && !c.interact->key.empty())
        keys_.insert_or_assign(c.interact->key, record.id);
    // Each one, whatever the others did.
    const bool changes[] = {mirror(e, c.mesh), mirror(e, c.camera), mirror(e, c.light), mirror(e, c.body),
                            mirror(e, c.colliders), mirror(e, c.environment), mirror(e, c.behaviors), mirror(e, c.emitter),
                            mirror(e, c.animator), mirror(e, c.attach), mirror(e, c.ragdoll), mirror(e, c.script), mirror(e, c.instances),
                            mirror(e, c.interact)};
    if (!numbered)
        mirror(e, c.instances ? std::optional(InstanceRevision{new_structure_revision()}) : std::nullopt);
    return structural || std::find(std::begin(changes), std::end(changes), true) != std::end(changes);
}
Result<void> Scene::commit_transforms(const std::map<EntityId, Transform> &moved) {
    if (!on_owner_thread())
        return fail(ErrorCode::WrongThread, "Scene mutation requires the owner thread");
    for (const auto &[id, transform] : moved) {
        if (!entities_.contains(id))
            return fail(ErrorCode::NotFound, "Entity does not exist");
        if (auto checked = check_transform(transform); !checked)
            return checked.error();
    }
    auto worlds = moved_worlds(moved);
    if (!worlds)
        return worlds.error();
    if (instances_)
        if (auto placed = check_placed(worlds.value(), {}); !placed)
            return placed;
    auto &w = world_.native();
    for (const auto &[id, transform] : moved) {
        auto e = w.entity(entities_.at(id));
        if (e.get<Transform>() != transform) {
            note_local(id, e.get<Transform>());
            e.set<Transform>(transform);
        }
    }
    for (const auto &[id, native, world] : worlds.value()) {
        note_world(id);
        auto e = w.entity(native);
        if (!e.has<WorldTransform>() || e.get<WorldTransform>().matrix != world.matrix)
            e.set<WorldTransform>(world);
    }
    revision_ = new_structure_revision();
    return {};
}
Result<void> Scene::commit_in_place(const std::map<EntityId, EntityRecord> &changed) {
    if (!on_owner_thread())
        return fail(ErrorCode::WrongThread, "Scene mutation requires the owner thread");
    auto &w = world_.native();
    std::map<EntityId, Transform> moved;
    std::size_t instances = instances_;
    for (const auto &[id, record] : changed) {
        const auto it = entities_.find(id);
        if (it == entities_.end() || record.id != id)
            return fail(ErrorCode::NotFound, "Entity does not exist");
        if (w.entity(it->second).get<Parent>().value != record.parent)
            return fail(ErrorCode::InvalidState, "A change in place keeps the entity's parent");
        if (auto checked = check_entity(record); !checked)
            return checked.error();
        if (w.entity(it->second).get<Transform>() != record.transform)
            moved.emplace(id, record.transform);
        count_instances(id, &record, instances);
    }
    if (auto fits = check_instance_count(instances); !fits)
        return fits.error();
    std::vector<Change> changes;
    changes.reserve(changed.size());
    for (const auto &[id, record] : changed)
        changes.push_back({id, &record});
    if (auto fits = check_interacts(changes); !fits)
        return fits;
    auto worlds = moved_worlds(moved);
    if (!worlds)
        return worlds.error();
    if (instances) {
        if (auto placed = check_placed(worlds.value(), changes); !placed)
            return placed;
    }
    bool structural = false;
    for (const auto &[id, record] : changed) {
        (void)id;
        structural |= write(record);
    }
    instances_ = instances;
    for (const auto &[id, native, world] : worlds.value()) {
        note_world(id);
        auto e = w.entity(native);
        if (!e.has<WorldTransform>() || e.get<WorldTransform>().matrix != world.matrix)
            e.set<WorldTransform>(world);
    }
    if (structural)
        structure_revision_ = new_structure_revision();
    revision_ = new_structure_revision();
    return {};
}
Result<void> Scene::commit_structure(std::span<const Change> changes, EntityId next_id) {
    if (!on_owner_thread())
        return fail(ErrorCode::WrongThread, "Scene mutation requires the owner thread");
    auto &w = world_.native();
    const auto change_of = [&](EntityId id) -> const Change * {
        const auto at = std::ranges::lower_bound(changes, id, {}, &Change::id);
        return at != changes.end() && at->id == id ? &*at : nullptr;
    };
    const auto parent_now = [&](EntityId id) { return w.entity(entities_.at(id)).get<Parent>().value; };
    // ---- Checked as validate() checks a whole scene, in its order; what no change names was checked when it was made. ----
    std::size_t count = entities_.size();
    for (const auto &change : changes) {
        const bool there = entities_.contains(change.id);
        if (change.now && !there)
            ++count;
        else if (!change.now && there)
            --count;
    }
    if (count > max_entities)
        return fail(ErrorCode::InvalidArgument, "Scene entity limit exceeded");
    next_id = std::max(next_id_, next_id);
    EntityId previous = 0;
    std::size_t instances = instances_;
    for (const auto &change : changes) {
        if (change.id <= previous || change.id >= next_id || (change.now && change.now->id != change.id))
            return fail(ErrorCode::InvalidArgument, "IDs must be sorted, unique, nonzero and below next_id");
        previous = change.id;
        count_instances(change.id, change.now, instances);
        if (!change.now)
            continue;
        if (auto checked = check_entity(*change.now); !checked)
            return checked.error();
    }
    if (auto fits = check_instance_count(instances); !fits)
        return fits.error();
    if (auto fits = check_interacts(changes); !fits)
        return fits;
    // Which children each parent loses and gains, and what moves in the world: new, elsewhere, or under another parent.
    struct Kids {
        std::vector<EntityId> gone, came; // Ascending, as the changes are.
    };
    std::map<EntityId, Kids> kids;
    std::unordered_set<EntityId> moves;
    for (const auto &[id, now] : changes) {
        const bool there = entities_.contains(id);
        const EntityId was = there ? parent_now(id) : 0;
        const bool stays = there && now && now->parent == was;
        if (there && !stays)
            kids[was].gone.push_back(id);
        if (now && !stays)
            kids[now->parent].came.push_back(id);
        if (now && (!stays || w.entity(entities_.at(id)).get<Transform>() != now->transform))
            moves.insert(id);
    }
    const auto missing = [] { return fail(ErrorCode::NotFound, "Parent entity does not exist"); };
    for (const auto &[id, now] : changes) {
        if (now && now->parent) {
            const auto *above = change_of(now->parent);
            if (above ? !above->now : !entities_.contains(now->parent))
                return missing();
        }
        // Whatever is left under an entity that goes.
        if (!now)
            if (const auto *under = children_of(id); under)
                for (const EntityId child : *under)
                    if (!change_of(child))
                        return missing();
    }
    // Up from each entity that moves, through the parents as they are to be, each entity walked through once: whether it
    // hangs from the root at all, and whether anything from it up moves.
    struct Above {
        bool rooted = false, moves = false; // Not rooted while it is walked, so a walk that meets itself is a cycle.
    };
    std::unordered_map<EntityId, Above> above;
    std::vector<EntityId> tops; // What moves under nothing that does, ascending.
    bool cycle = false;
    for (const auto &change : changes) {
        if (!change.now || !moves.contains(change.id))
            continue;
        std::vector<EntityId> path;
        Above found{true, false};
        for (EntityId at = change.id; at;) {
            const auto [known, added] = above.try_emplace(at);
            if (!added) {
                found = known->second;
                break;
            }
            path.push_back(at);
            const auto *named = change_of(at);
            at = named ? named->now->parent : parent_now(at);
        }
        for (auto at = path.rbegin(); at != path.rend(); ++at) {
            found.moves = found.moves || moves.contains(*at);
            above[*at] = found;
        }
        cycle = cycle || !above.at(change.id).rooted;
        const EntityId parent = change.now->parent;
        if (above.at(change.id).rooted && !(parent && above.at(parent).moves))
            tops.push_back(change.id);
    }
    // Down from each of those, each world from its parent's, as commit() computes them. What hangs in a cycle is not
    // reached, and an overflow is found before a cycle is, as there.
    std::vector<MovedWorld> worlds; // Without the native ID of a new entity.
    const auto native_of = [&](EntityId id) { return entities_.contains(id) ? entities_.at(id) : flecs::entity_t{0}; };
    for (const EntityId top : tops) {
        const EntityId parent = change_of(top)->now->parent;
        auto world = world_matrix(parent ? &w.entity(entities_.at(parent)).get<WorldTransform>() : nullptr, change_of(top)->now->transform);
        if (!world)
            return world.error();
        std::size_t at = worlds.size();
        worlds.push_back({top, native_of(top), world.value()});
        for (; at < worlds.size(); ++at) {
            const EntityId id = worlds[at].id;
            const auto child = [&](EntityId kid, const Transform &local) -> Result<void> {
                auto below = world_matrix(&worlds[at].world, local);
                if (!below)
                    return below.error();
                worlds.push_back({kid, native_of(kid), below.value()});
                return {};
            };
            if (const auto *under = children_of(id); under)
                for (const EntityId kid : *under) {
                    const auto *named = change_of(kid);
                    if (named && (!named->now || named->now->parent != id))
                        continue; // It goes, or goes elsewhere.
                    if (auto done = child(kid, named ? named->now->transform : w.entity(entities_.at(kid)).get<Transform>()); !done)
                        return done;
                }
            if (const auto touched = kids.find(id); touched != kids.end())
                for (const EntityId kid : touched->second.came)
                    if (auto done = child(kid, change_of(kid)->now->transform); !done)
                        return done;
        }
    }
    if (cycle)
        return fail(ErrorCode::Cycle, "Transform hierarchy contains a cycle");
    if (instances)
        if (auto placed = check_placed(worlds, changes); !placed)
            return placed;
    // ---- Written: nothing below can be refused. ----
    bool structural = false;
    for (const auto &[id, now] : changes) {
        if (now)
            continue;
        const auto it = entities_.find(id);
        if (it == entities_.end())
            continue; // Made and removed since: a transaction taken back may name it.
        auto e = w.entity(it->second);
        note_local(id, e.get<Transform>());
        forget_key(id, e);
        e.destruct();
        entities_.erase(it);
        structural = true;
    }
    for (const auto &change : changes)
        if (change.now)
            structural |= write(*change.now);
    for (const auto &[id, native, world] : worlds) {
        (void)native; // A new entity's is known only now.
        note_world(id); // Also when it comes out where it was, as in place: a change of scale above may matter to a reader.
        auto e = w.entity(entities_.at(id));
        if (!e.has<WorldTransform>() || e.get<WorldTransform>().matrix != world.matrix)
            e.set<WorldTransform>(world);
    }
    for (const auto &[parent, touched] : kids) {
        auto &list = children_[parent];
        if (!touched.gone.empty()) {
            std::vector<EntityId> left;
            left.reserve(list.size());
            std::ranges::set_difference(list, touched.gone, std::back_inserter(left));
            list = std::move(left);
        }
        const auto middle = std::ptrdiff_t(list.size());
        list.insert(list.end(), touched.came.begin(), touched.came.end());
        if (middle && !touched.came.empty() && touched.came.front() < list[std::size_t(middle - 1)])
            std::inplace_merge(list.begin(), list.begin() + middle, list.end());
        if (list.empty())
            children_.erase(parent);
    }
    next_id_ = next_id;
    instances_ = instances;
    if (structural)
        structure_revision_ = new_structure_revision();
    revision_ = new_structure_revision();
    return {};
}
Result<void> Scene::validate(const SceneSnapshot &s) {
    auto m = matrices(s);
    if (!m)
        return m.error();
    return {};
}
Result<void> Scene::commit(const SceneSnapshot &s) {
    if (!on_owner_thread())
        return fail(ErrorCode::WrongThread, "Scene mutation requires the owner thread");
    auto transforms = matrices(s);
    if (!transforms)
        return transforms.error();
    auto &w = world_.native();
    // Only the owner thread can observe this commit. Native observers must not emit external
    // effects.
    for (auto it = entities_.begin(); it != entities_.end();) {
        if (!std::ranges::binary_search(s.entities, it->first, {}, &EntityRecord::id)) { // matrices() found them sorted.
            note_local(it->first, w.entity(it->second).get<Transform>());
            forget_key(it->first, w.entity(it->second));
            w.entity(it->second).destruct();
            it = entities_.erase(it);
        } else
            ++it;
    }
    instances_ = 0;
    for (std::size_t i = 0; i < s.entities.size(); ++i) {
        const auto &record = s.entities[i];
        write(record);
        if (record.components.instances)
            instances_ += record.components.instances->placements.size();
        auto e = w.entity(entities_.at(record.id));
        const auto &desired_transform = transforms.value()[i];
        if (!e.has<WorldTransform>() || e.get<WorldTransform>().matrix != desired_transform.matrix) {
            note_world(record.id);
            e.set<WorldTransform>(desired_transform);
        }
    }
    next_id_ = std::max(next_id_, s.next_id);
    children_.clear();
    for (const auto &record : s.entities)
        children_[record.parent].push_back(record.id);
    structure_revision_ = new_structure_revision();
    revision_ = new_structure_revision();
    return {};
}
} // namespace engine
