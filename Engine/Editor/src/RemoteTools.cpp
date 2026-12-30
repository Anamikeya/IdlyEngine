// The MCP bridge's tools on an EditorSession (Milestone 10: slice 2's read tools, slice 3's changes, play and view).
#include <engine/editor/RemoteTools.hpp>

#include <engine/assets/asset_database.h>
#include <engine/assets/importers.h>
#include <engine/editor/EditorPrefs.hpp>
#include <engine/editor/InteractionView.hpp>
#include <engine/editor/PropertyMeta.hpp>
#include <engine/editor/ScriptDebugView.hpp>
#include <engine/editor/TreeWalk.hpp>
#include <engine/gameplay/game.h>
#include <engine/player/headless.h>
#include <engine/player/script_test.h>
#include <engine/player/run_logs.h>
#include <engine/package/package.h>
#include <engine/remote/guide.h>
#include <engine/remote/jsonrpc.h>
#include <engine/remote/pipe.h>
#include <engine/remote/png.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <span>
#include <sstream>
#include <type_traits>
#include <variant>

namespace engine::editor {

namespace {

using remote::Json;
using remote::ToolResult;

std::string utf8(const std::filesystem::path &path) {
    const auto text = path.generic_u8string();
    return {reinterpret_cast<const char *>(text.data()), text.size()};
}

std::string lowered(std::string_view text) {
    std::string out(text);
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return out;
}

bool contains_any_case(std::string_view haystack, std::string_view needle) {
    return needle.empty() || lowered(haystack).find(lowered(needle)) != std::string::npos;
}

const char *play_state_name(PlayState state) {
    switch (state) {
    case PlayState::Editing: return "editing";
    case PlayState::Playing: return "playing";
    case PlayState::Paused: return "paused";
    }
    return "editing";
}

std::int64_t integer_argument(const Json &arguments, std::string_view name, std::int64_t fallback) {
    const Json *value = arguments.find(name);
    return value && value->as_integer() ? *value->as_integer() : fallback;
}

// An entity id: any whole number from 0 to 2^64 - 1 (as_integer stops at 2^63 - 1); 0, which names no entity, for
// anything else.
EntityId entity_id(const Json &value) { return EntityId(value.as_unsigned().value_or(0)); }
EntityId entity_id_argument(const Json &arguments, std::string_view name) {
    const Json *value = arguments.find(name);
    return value ? entity_id(*value) : 0;
}

std::string string_argument(const Json &arguments, std::string_view name) {
    const Json *value = arguments.find(name);
    return value ? value->as_string() : std::string();
}

// The line of a located script error, "<script>:<line>: <message>" (ScriptError::located): read only from the location
// before the first ": ", never from the message, which may quote the script's own text.
std::optional<int> error_line(std::string_view message) {
    const auto location = message.substr(0, message.find(": "));
    const auto colon = location.rfind(':');
    if (colon == std::string_view::npos) return std::nullopt;
    const auto digits = location.substr(colon + 1);
    if (digits.empty() || digits.size() > 9 || !std::ranges::all_of(digits, [](char c) { return c >= '0' && c <= '9'; })) return std::nullopt;
    int line = 0;
    std::from_chars(digits.data(), digits.data() + digits.size(), line);
    return line;
}

// The components by the names scene_entities filters on, in the order it lists them.
struct ComponentName {
    std::string_view name;
    bool (*on)(const EntityView &);
};
template <class Component> bool has_component(const EntityView &e) { return e.get<Component>() != nullptr; }
constexpr ComponentName component_table[] = {
    {"mesh", has_component<MeshComponent>},
    {"camera", has_component<CameraComponent>},
    {"light", has_component<LightComponent>},
    {"body", has_component<RigidBodyComponent>},
    {"collider", [](const EntityView &e) { return !e.colliders().empty(); }},
    {"environment", has_component<EnvironmentComponent>},
    {"behavior", [](const EntityView &e) { return !e.behaviors().empty(); }},
    {"emitter", has_component<ParticleEmitterComponent>},
    {"animator", has_component<AnimatorComponent>},
    {"attach", has_component<AttachToBoneComponent>},
    {"ragdoll", has_component<RagdollComponent>},
    {"script", has_component<ScriptComponent>},
    {"instances", has_component<InstancesComponent>},
    {"interact", has_component<InteractComponent>},
};

std::string ref_text(const AssetRef &ref) {
    if (ref.empty()) return "-";
    return assets::to_string(assets::AssetId{ref.id}) + ' ' + remote::json_quote(ref.path);
}

// A script property's value as the scene file writes it: n 1.5 | b 1 | t "text" | v x y z | c r g b a | e id | a ref.
std::string script_value_text(const ScriptValue &value) {
    return std::visit(
        [](const auto &v) -> std::string {
            using T = std::decay_t<decltype(v)>;
            using remote::json_number;
            if constexpr (std::is_same_v<T, double>) return "n " + json_number(v);
            else if constexpr (std::is_same_v<T, bool>) return v ? "b 1" : "b 0";
            else if constexpr (std::is_same_v<T, std::string>) return "t " + remote::json_quote(v);
            else if constexpr (std::is_same_v<T, Vec3>) return "v " + json_number(v.x) + ' ' + json_number(v.y) + ' ' + json_number(v.z);
            else if constexpr (std::is_same_v<T, ScriptColor>) return "c " + json_number(v.r) + ' ' + json_number(v.g) + ' ' + json_number(v.b) + ' ' + json_number(v.a);
            else if constexpr (std::is_same_v<T, EntityLink>) return "e " + std::to_string(v.id);
            else return "a " + ref_text(v);
        },
        value);
}

Json script_value_json(const scripting::Value &value) {
    return std::visit(
        [](const auto &v) -> Json {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, double>) return Json(v);
            else if constexpr (std::is_same_v<T, bool>) return Json(v);
            else if constexpr (std::is_same_v<T, std::string>) return Json(v);
            else if constexpr (std::is_same_v<T, scripting::Vector3>) return Json::array({v.x, v.y, v.z});
            else if constexpr (std::is_same_v<T, scripting::Color>) return Json::array({v.r, v.g, v.b, v.a});
            else if constexpr (std::is_same_v<T, scripting::EntityRef>) return Json::object({{"entity", std::uint64_t(v.id)}});
            else return Json::object({{"asset", v.name}});
        },
        value);
}

Json vec3(double x, double y, double z) { return Json::array({x, y, z}); }

Json component(std::string_view name, std::string text) { return Json::object({{"component", name}, {"text", std::move(text)}}); }

constexpr std::string_view interact_name = "Interactive Object";

// An interactive object's component as text (Milestone 14, slice 5b): what its INTERACT record in the scene file holds, a thing a line.
std::string interact_text(const InteractComponent &c) {
    std::string text = "COMPONENT " + std::string(interact_name) + "\nobject " + ref_text(c.object) + "\nkey " + remote::json_quote(c.key) + '\n';
    for (const auto &state : c.states) text += "state " + state.state + ' ' + state.value + '\n';
    for (const auto &link : c.links) text += "link " + link.state + ' ' + remote::json_quote(link.key) + ' ' + link.other + '\n';
    return text;
}

// Every component as the Inspector's text: a "COMPONENT <name>" line, then one "<property> <value>" a line.
Json components_as_text(const EntityRecord &r) {
    const auto &c = r.components;
    Json list = Json::array();
    list.push(component("transform", component_to_text(transform_properties(), r.transform)));
    if (c.mesh) {
        auto entry = component("mesh", component_to_text(mesh_properties(), *c.mesh));
        if (!c.mesh->material_slots.empty()) {
            Json slots = Json::array();
            for (const auto &slot : c.mesh->material_slots) slots.push(Json::object({{"slot", std::int64_t(slot.slot)}, {"material", ref_text(slot.material)}}));
            entry.set("material_slots", std::move(slots));
        }
        list.push(std::move(entry));
    }
    if (c.camera) list.push(component("camera", component_to_text(camera_properties(), *c.camera)));
    if (c.light) list.push(component("light", component_to_text(light_properties(), *c.light)));
    if (c.body) list.push(component("body", component_to_text(body_properties(), *c.body)));
    for (const auto &collider : c.colliders) list.push(component("collider", component_to_text(collider_properties(), collider)));
    if (c.environment) list.push(component("environment", component_to_text(environment_properties(), *c.environment)));
    for (const auto &behavior : c.behaviors) {
        std::string text = "BEHAVIOR " + behavior.type + "\n";
        for (const auto &[key, value] : behavior.values) text += key + ' ' + remote::json_number(value) + '\n';
        list.push(component("behavior", std::move(text)));
    }
    if (c.emitter) list.push(component("emitter", component_to_text(emitter_properties(), *c.emitter)));
    if (c.animator) list.push(component("animator", component_to_text(animator_properties(), *c.animator)));
    if (c.attach) list.push(component("attach", component_to_text(attach_properties(), *c.attach)));
    if (c.ragdoll) {
        std::string text = component_to_text(ragdoll_properties(), *c.ragdoll);
        for (const auto &bone : c.ragdoll->bones) text += component_to_text(ragdoll_bone_properties(), bone);
        list.push(component("ragdoll", std::move(text)));
    }
    if (c.script) {
        std::string text = "SCRIPT " + ref_text(c.script->script) + "\n";
        for (const auto &p : c.script->properties) text += p.name + ' ' + script_value_text(p.value) + '\n';
        list.push(component("script", std::move(text)));
    }
    if (c.interact) list.push(component("interact", interact_text(*c.interact)));
    if (c.instances) list.push(component("instances", component_to_text(instances_properties(), *c.instances))); // Tools::entity_get adds the rest.
    return list;
}

// Every asset reference an entity holds, to say which entities use an asset.
bool references(const EntityView &e, std::uint64_t id) {
    const auto is = [&](const AssetRef &ref) { return ref.id == id; };
    if (const auto *mesh = e.get<MeshComponent>();
        mesh && (is(mesh->mesh_asset) || is(mesh->texture) || is(mesh->material) || std::ranges::any_of(mesh->material_slots, [&](const MaterialSlot &s) { return is(s.material); })))
        return true;
    if (const auto *emitter = e.get<ParticleEmitterComponent>(); emitter && is(emitter->effect)) return true;
    if (const auto *animator = e.get<AnimatorComponent>(); animator && (is(animator->clips) || is(animator->graph))) return true;
    if (const auto *environment = e.get<EnvironmentComponent>(); environment && is(environment->image)) return true;
    if (const auto *script = e.get<ScriptComponent>(); script && is(script->script)) return true;
    if (std::ranges::any_of(e.colliders(), [&](const ColliderComponent &k) { return is(k.model); })) return true;
    if (const auto *interact = e.get<InteractComponent>(); interact && is(interact->object)) return true;
    return false;
}

// ---- Component text back into components (entity_set, entity_create): strict, every line must mean something ----

std::string_view trimmed(std::string_view line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
    return line;
}

// One block of component text: its header line ("COMPONENT Light", "BEHAVIOR player", "SCRIPT <ref>") and the lines
// under it, blank ones left out.
struct TextBlock {
    std::string_view kind; // COMPONENT, BEHAVIOR or SCRIPT
    std::string_view name; // The rest of the header line.
    std::vector<std::string_view> lines;
};

Result<std::vector<TextBlock>> split_blocks(std::string_view text) {
    std::vector<TextBlock> blocks;
    std::size_t number = 0;
    while (!text.empty()) {
        const auto end = text.find('\n');
        const auto line = trimmed(text.substr(0, end));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        ++number;
        if (line.empty()) continue;
        bool header = false;
        for (const std::string_view kind : {"COMPONENT", "BEHAVIOR", "SCRIPT"})
            if (line.starts_with(kind) && line.size() > kind.size() && line[kind.size()] == ' ') {
                blocks.push_back({kind, trimmed(line.substr(kind.size() + 1)), {}});
                header = true;
            }
        if (header) continue;
        if (blocks.empty())
            return fail(ErrorCode::InvalidArgument, "Line " + std::to_string(number) + " comes before any \"COMPONENT <name>\", \"BEHAVIOR <type>\" or \"SCRIPT <ref>\" line");
        blocks.back().lines.push_back(line);
    }
    if (blocks.empty()) return fail(ErrorCode::InvalidArgument, "The component text is empty");
    return blocks;
}

// What property_to_text writes for a value of this kind, to say what a property takes.
std::string value_kind(const PropertyValue &value) {
    const auto text = property_to_text(value);
    return text.substr(0, text.find(' '));
}

// Applies "<property> <value>" lines to `value`. Unknown properties, values of the wrong kind or out of range, and
// read-only properties are errors that name the line; nothing is applied then.
template<class T> Result<void> apply_lines(const PropertyTable<T> &table, const std::vector<std::string_view> &lines, T &value) {
    T result = value;
    for (const auto line : lines) {
        const auto space = line.find(' ');
        const auto id = line.substr(0, space);
        const auto *property = table.find(id);
        if (!property) {
            std::string names;
            for (const auto &p : table.properties) names += (names.empty() ? "" : ", ") + std::string(p.id);
            return fail(ErrorCode::InvalidArgument, std::string(table.name) + " has no property \"" + std::string(id) + "\"; it has " + names);
        }
        if (property->read_only) return fail(ErrorCode::InvalidArgument, std::string(table.name) + "'s " + std::string(id) + " cannot be set");
        const auto current = property->get(result);
        const auto parsed = space == std::string_view::npos ? std::nullopt : property_from_text(line.substr(space + 1));
        if (!parsed || parsed->index() != current.index())
            return fail(ErrorCode::InvalidArgument, std::string(table.name) + "'s " + std::string(id) + " takes a value like \"" + property_to_text(current) + "\", not \"" +
                                                        std::string(space == std::string_view::npos ? std::string_view() : line.substr(space + 1)) + "\"");
        if (property->min != property->max) {
            if (const auto *number = std::get_if<double>(&*parsed); number && (*number < property->min || *number > property->max))
                return fail(ErrorCode::InvalidArgument, std::string(table.name) + "'s " + std::string(id) + " must be from " + remote::json_number(property->min) + " to " + remote::json_number(property->max));
        }
        if (const auto *choice = std::get_if<int>(&*parsed); choice && !property->choices.empty() && (*choice < 0 || std::size_t(*choice) >= property->choices.size()))
            return fail(ErrorCode::InvalidArgument, std::string(table.name) + "'s " + std::string(id) + " is a " + value_kind(current) + " from 0 to " + std::to_string(property->choices.size() - 1));
        property->set(result, *parsed);
    }
    value = std::move(result);
    return {};
}

// "-" or "<16 hex digits> \"path\"", as entity_get writes an asset reference.
Result<AssetRef> parse_ref(std::string_view text) {
    text = trimmed(text);
    if (text == "-") return AssetRef{};
    const auto space = text.find(' ');
    const auto id = assets::parse_asset_id(text.substr(0, space));
    if (!id) return fail(ErrorCode::InvalidArgument, "An asset is \"-\" or its 16-digit hex id and quoted path, not \"" + std::string(text) + "\"");
    AssetRef ref{id->value, {}};
    if (space != std::string_view::npos) {
        auto path = remote::parse_json(trimmed(text.substr(space + 1)));
        if (!path || !path.value().is_string()) return fail(ErrorCode::InvalidArgument, "An asset's path is quoted: " + std::string(text));
        ref.path = path.value().as_string();
    }
    return ref;
}

// A script property's value in the scene file's syntax: n 1.5 | b 1 | t "text" | v x y z | c r g b a | e id | a ref.
Result<ScriptValue> parse_script_value(std::string_view text) {
    text = trimmed(text);
    const auto kind = text.substr(0, text.find(' '));
    const auto rest = text.size() > kind.size() ? trimmed(text.substr(kind.size() + 1)) : std::string_view();
    std::istringstream in{std::string(rest)};
    const auto whole = [&] { in >> std::ws; return in.eof(); };
    if (kind == "n") { double v = 0; if (in >> v && whole()) return ScriptValue(v); }
    else if (kind == "b") { int v = 0; if (in >> v && whole() && (v == 0 || v == 1)) return ScriptValue(v == 1); }
    else if (kind == "t") { auto v = remote::parse_json(rest); if (v && v.value().is_string()) return ScriptValue(v.value().as_string()); }
    else if (kind == "v") { Vec3 v; if (in >> v.x >> v.y >> v.z && whole()) return ScriptValue(v); }
    else if (kind == "c") { ScriptColor v; if (in >> v.r >> v.g >> v.b >> v.a && whole()) return ScriptValue(v); }
    else if (kind == "e") { std::uint64_t v = 0; if (in >> v && whole()) return ScriptValue(EntityLink{EntityId(v)}); }
    else if (kind == "a") { auto ref = parse_ref(rest); if (!ref) return ref.error(); return ScriptValue(ref.value()); }
    return fail(ErrorCode::InvalidArgument, "A script value is n 1.5, b 1, t \"text\", v x y z, c r g b a, e <entity id> or a <asset>, not \"" + std::string(text) + "\"");
}

// What a SCRIPT block asks of an entity: the session's own calls make it (assign_script, set_script_property).
struct ScriptEdit {
    std::optional<AssetRef> script; // From the header.
    std::vector<std::pair<std::string, ScriptValue>> values;
};

// What an Interactive Object block asks of an entity; the session's files say whether it fits (Tools::apply_interact). An empty
// value or key takes the state's or the link's line away.
struct InteractEdit {
    std::optional<AssetRef> object;
    std::optional<std::string> key;
    std::vector<ObjectStateValue> states;
    std::vector<ObjectLink> links;
};

Result<InteractEdit> read_interact(const std::vector<std::string_view> &lines) {
    InteractEdit edit;
    for (const auto line : lines) {
        const auto space = line.find(' ');
        const auto what = line.substr(0, space), rest = space == std::string_view::npos ? std::string_view() : trimmed(line.substr(space + 1));
        const auto wrong = [&](const char *takes) { return fail(ErrorCode::InvalidArgument, std::string(interact_name) + "'s line is \"" + takes + "\", not \"" + std::string(line) + "\""); };
        // A name or a quoted text, taken off the front of `from`.
        const auto word = [](std::string_view &from) -> std::optional<std::string> {
            from = trimmed(from);
            std::size_t end = 0;
            if (from.starts_with('"')) {
                end = from.find('"', 1); // Keys have no quotes in them.
                if (end == std::string_view::npos) return std::nullopt;
                std::string out(from.substr(1, end - 1));
                from.remove_prefix(end + 1);
                return out;
            }
            end = std::min(from.find(' '), from.size());
            if (end == 0) return std::nullopt;
            std::string out(from.substr(0, end));
            from.remove_prefix(end);
            return out;
        };
        auto left = rest;
        if (what == "object") {
            auto ref = parse_ref(rest);
            if (!ref) return ref.error();
            edit.object = ref.value();
        } else if (what == "key") {
            auto key = word(left);
            if (!key || !trimmed(left).empty()) return wrong("key \"<name>\"");
            edit.key = std::move(*key);
        } else if (what == "state") {
            const auto state = word(left), value = word(left);
            if (!state || !value || !trimmed(left).empty()) return wrong("state <name> <value>");
            edit.states.push_back({*state, *value == "-" ? std::string() : *value});
        } else if (what == "link") {
            const auto state = word(left), key = word(left), other = word(left);
            const bool gone = key && *key == "-" && !other;
            if (!state || !key || (!other && !gone) || !trimmed(left).empty()) return wrong("link <state> \"<key>\" <its state>");
            edit.links.push_back(gone ? ObjectLink{*state, {}, {}} : ObjectLink{*state, *key, *other});
        } else
            return fail(ErrorCode::InvalidArgument, std::string(interact_name) + " has no property \"" + std::string(what) + "\"; it has object, key, state, link");
    }
    return edit;
}

// What a text asks that only the session's assets can answer.
struct AssetEdits {
    std::optional<ScriptEdit> script;
    std::optional<InteractEdit> interact;
};

// The behavior type the game's rules know by this name, with its keys (gameplay::behavior_templates).
const BehaviorComponent *behavior_template(std::string_view type) {
    for (const auto &t : gameplay::behavior_templates())
        if (t.type == type) return &t;
    return nullptr;
}

// Every block applied to a copy of the entity's transform and components. A SCRIPT and an Interactive Object
// block are returned for the caller to check against their files. A Collider block goes to collider `index`, the next one to index + 1 and so on; with no
// index each adds a collider. A BEHAVIOR block goes to the entity's behavior of that type (an entity has each type once).
Result<AssetEdits> apply_component_text(std::string_view text, std::optional<std::size_t> index, Transform &transform, Components &c) {
    auto blocks = split_blocks(text);
    if (!blocks) return blocks.error();
    AssetEdits asks;
    std::size_t ragdoll_bone = 0;
    std::optional<std::size_t> collider = index;
    for (const auto &block : blocks.value()) {
        const auto apply = [&](const auto &table, auto &value) { return apply_lines(table, block.lines, value); };
        Result<void> applied;
        if (block.kind == "BEHAVIOR") {
            const std::string type(block.name);
            const auto *known = behavior_template(type);
            auto found = std::ranges::find(c.behaviors, type, &BehaviorComponent::type);
            if (found == c.behaviors.end()) {
                if (!known) {
                    std::string types;
                    for (const auto &t : gameplay::behavior_templates()) types += (types.empty() ? "" : ", ") + t.type;
                    return fail(ErrorCode::InvalidArgument, "No behavior is called \"" + type + "\"; the game's behaviors are " + types);
                }
                if (c.behaviors.size() >= max_behaviors_per_entity) return fail(ErrorCode::InvalidArgument, "An entity has at most " + std::to_string(max_behaviors_per_entity) + " behaviors");
                c.behaviors.push_back({type, {}});
                found = c.behaviors.end() - 1;
            }
            for (const auto line : block.lines) {
                const auto space = line.find(' ');
                double number = 0;
                std::istringstream in{std::string(space == std::string_view::npos ? std::string_view() : line.substr(space + 1))};
                if (space == std::string_view::npos || !(in >> number) || !(in >> std::ws).eof() || !std::isfinite(number))
                    return fail(ErrorCode::InvalidArgument, "A behavior's line is \"<key> <number>\", not \"" + std::string(line) + "\"");
                const std::string key(line.substr(0, space));
                auto value = std::ranges::find(found->values, key, &std::pair<std::string, double>::first);
                // A key the rules read, or one the entity already holds (so entity_get's text reads back unchanged).
                const bool declared = known && std::ranges::any_of(known->values, [&](const auto &v) { return v.first == key; });
                if (!declared && value == found->values.end()) {
                    std::string keys;
                    if (known)
                        for (const auto &v : known->values) keys += (keys.empty() ? "" : ", ") + v.first;
                    return fail(ErrorCode::InvalidArgument, "The " + type + " behavior has no key \"" + key + "\"" + (keys.empty() ? std::string("; it takes none") : "; it takes " + keys));
                }
                if (value != found->values.end()) value->second = number;
                else if (found->values.size() >= max_behavior_values) return fail(ErrorCode::InvalidArgument, "A behavior has at most " + std::to_string(max_behavior_values) + " values");
                else found->values.emplace_back(key, number);
            }
            continue;
        }
        if (block.kind == "SCRIPT") {
            auto ref = parse_ref(block.name);
            if (!ref) return ref.error();
            ScriptEdit edit;
            edit.script = ref.value();
            for (const auto line : block.lines) {
                const auto space = line.find(' ');
                if (space == std::string_view::npos) return fail(ErrorCode::InvalidArgument, "A script's line is \"<property> <value>\", not \"" + std::string(line) + "\"");
                auto value = parse_script_value(line.substr(space + 1));
                if (!value) return value.error();
                edit.values.emplace_back(std::string(line.substr(0, space)), std::move(value.value()));
            }
            asks.script = std::move(edit);
            continue;
        }
        const auto name = block.name;
        if (name == transform_properties().name) applied = apply(transform_properties(), transform);
        else if (name == mesh_properties().name) { if (!c.mesh) c.mesh.emplace(); applied = apply(mesh_properties(), *c.mesh); }
        else if (name == camera_properties().name) { if (!c.camera) c.camera.emplace(); applied = apply(camera_properties(), *c.camera); }
        else if (name == light_properties().name) { if (!c.light) c.light.emplace(); applied = apply(light_properties(), *c.light); }
        else if (name == body_properties().name) { if (!c.body) c.body.emplace(); applied = apply(body_properties(), *c.body); }
        else if (name == environment_properties().name) { if (!c.environment) c.environment.emplace(); applied = apply(environment_properties(), *c.environment); }
        else if (name == emitter_properties().name) { if (!c.emitter) c.emitter.emplace(); applied = apply(emitter_properties(), *c.emitter); }
        else if (name == animator_properties().name) { if (!c.animator) c.animator.emplace(); applied = apply(animator_properties(), *c.animator); }
        else if (name == attach_properties().name) { if (!c.attach) c.attach.emplace(); applied = apply(attach_properties(), *c.attach); }
        else if (name == instances_properties().name) { if (!c.instances) c.instances.emplace(); applied = apply(instances_properties(), *c.instances); }
        else if (name == ragdoll_properties().name) { if (!c.ragdoll) c.ragdoll.emplace(); applied = apply(ragdoll_properties(), *c.ragdoll); ragdoll_bone = 0; }
        else if (name == ragdoll_bone_properties().name) {
            // In the order entity_get gives them, after their Ragdoll.
            if (!c.ragdoll || ragdoll_bone >= c.ragdoll->bones.size())
                return fail(ErrorCode::InvalidArgument, "A Ragdoll Bone comes after its Ragdoll, one for each of its bones (it has " + std::to_string(c.ragdoll ? c.ragdoll->bones.size() : 0) + ")");
            applied = apply(ragdoll_bone_properties(), c.ragdoll->bones[ragdoll_bone++]);
        } else if (name == collider_properties().name) {
            const auto at = collider.value_or(c.colliders.size());
            if (at > c.colliders.size()) return fail(ErrorCode::InvalidArgument, "The entity has " + std::to_string(c.colliders.size()) + " colliders; index " + std::to_string(at) + " is past the end");
            if (at == c.colliders.size()) c.colliders.emplace_back();
            applied = apply(collider_properties(), c.colliders[at]);
            if (collider) collider = at + 1;
        } else if (name == interact_name) {
            auto edit = read_interact(block.lines);
            if (!edit) return edit.error();
            asks.interact = std::move(edit.value());
        } else
            return fail(ErrorCode::InvalidArgument, "No component is called \"" + std::string(name) + "\"; entity_get shows the names");
        if (!applied) return applied.error();
    }
    return asks;
}

// The commands that take an entity from `before` to `after`, one for each part that differs.
std::vector<commands::Command> commands_between(const EntityRecord &before, const EntityRecord &after) {
    std::vector<commands::Command> out;
    const auto id = before.id;
    const auto &b = before.components, &a = after.components;
    if (before.name != after.name) out.emplace_back(commands::RenameEntity{id, after.name});
    if (before.transform != after.transform) out.emplace_back(commands::SetTransform{id, after.transform});
    if (b.mesh != a.mesh) out.emplace_back(commands::SetMesh{id, a.mesh});
    if (b.camera != a.camera) out.emplace_back(commands::SetCamera{id, a.camera});
    if (b.light != a.light) out.emplace_back(commands::SetLight{id, a.light});
    if (b.body != a.body) out.emplace_back(commands::SetRigidBody{id, a.body});
    if (b.colliders != a.colliders) out.emplace_back(commands::SetColliders{id, a.colliders});
    if (b.environment != a.environment) out.emplace_back(commands::SetEnvironment{id, a.environment});
    if (b.behaviors != a.behaviors) out.emplace_back(commands::SetBehaviors{id, a.behaviors});
    if (b.emitter != a.emitter) out.emplace_back(commands::SetParticleEmitter{id, a.emitter});
    if (b.animator != a.animator) out.emplace_back(commands::SetAnimator{id, a.animator});
    if (b.attach != a.attach) out.emplace_back(commands::SetAttachToBone{id, a.attach});
    if (b.ragdoll != a.ragdoll) out.emplace_back(commands::SetRagdoll{id, a.ragdoll});
    if (b.script != a.script) out.emplace_back(commands::SetScript{id, a.script});
    if (b.instances != a.instances) out.emplace_back(commands::SetInstances{id, a.instances});
    if (b.interact != a.interact) out.emplace_back(commands::SetInteract{id, a.interact});
    return out;
}

// Whether command_run may run a command, and why not. Quitting, files and dialogs, the keymap and the layout, the
// clipboard, typing, the camera's held keys, and Play (the play tools do that without taking the user's mouse).
std::optional<std::string> refusal(const CommandInfo &info) {
    if (read_directly(info)) return "it is a key the camera reads while held";
    if (info.label.ends_with("...")) return "it opens a dialog";
    static constexpr std::string_view prefixes[] = {"File.", "Palette.", "Console.", "Help.", "Play.", "Debug."};
    for (const auto prefix : prefixes)
        if (info.id.starts_with(prefix)) {
            if (prefix == "File.") return "files are scene_open's and scene_save's; it may quit, ask about unsaved changes or open a dialog";
            if (prefix == "Debug.") return "it acts as the user; debug_breakpoints and debug_continue are yours";
            if (prefix == "Play.") return "use the play, stop, pause and step tools, which do not take the user's mouse";
            return "it opens something to type into";
        }
    static const std::map<std::string_view, std::string_view> refused{
        {"Edit.Undo", "use the undo tool"},
        {"Edit.Redo", "use the redo tool"},
        {"Edit.Rename", "it needs typing; entity_set renames"},
        {"Edit.Copy", "it uses the user's clipboard"},
        {"Edit.Paste", "it uses the user's clipboard"},
        {"Edit.AllowMcp", "MCP control is the user's to turn off"},
        {"Asset.Rename", "it needs typing"},
        {"Outliner.NewFolder", "it puts the keyboard in the new folder's name field, so the user's next keys would type there"},
        {"Assets.ToggleDrawer", "it moves the keyboard to the asset drawer"},
        {"Assets.EditAsset", "it moves the keyboard to the Material Editor; material_set changes a material"},
        {"Asset.Edit", "it opens an editor that takes the keyboard; material_set and script_write change assets"},
        {"Asset.ToggleFavorite", "favorites are the user's own settings"},
        {"Assets.FixUpRedirectors", "it rewrites and deletes files"},
        {"Script.Save", "use script_write"},
        {"Script.OpenExternal", "it starts another program"},
        {"Window.KeyboardShortcuts", "the keymap is the user's"},
        {"Window.SaveLayout", "the layout is the user's"},
        {"Window.ResetLayout", "the layout is the user's"},
    };
    if (const auto found = refused.find(info.id); found != refused.end()) return std::string(found->second);
    return std::nullopt;
}

// The commands that only look or select, which command_run runs while a script is stopped too; any other is refused then.
bool runs_while_stopped(std::string_view id) {
    static const std::set<std::string_view> allowed{
        "Edit.SelectAll", "Edit.Deselect", "Assets.CloseDrawer", "Assets.FindInBrowser", "Viewport.FocusSelected", "Viewport.ToggleColliders", "Viewport.ShowGrid",
        "Viewport.ShowMarkers", "Viewport.ShowSkybox", "Viewport.ShowShadows", "Viewport.ShowAmbientOcclusion", "Viewport.ShowBloom", "Viewport.ShowBones",
        "Viewport.ShowRagdolls", "Viewport.GameView", "Viewport.Maximize", "Viewport.Perspective", "Viewport.Front", "Viewport.Top", "Viewport.Side", "Viewport.Lit",
        "Gizmo.Move", "Gizmo.Rotate", "Gizmo.Scale", "Gizmo.Cycle", "Gizmo.ToggleSpace", "Snap.ToggleGrid", "Snap.ToggleRotation", "Snap.ToggleScale",
        "Snap.GridSmaller", "Snap.GridLarger", "Window.UndoHistory", "Window.Toolbar", "Window.Hierarchy", "Window.Inspector", "Window.Lighting",
        "Window.MaterialEditor", "Window.EffectEditor", "Window.ScriptEditor", "Window.Animation", "Window.AssetBrowser", "Window.Console", "Window.MessageLog",
        "Window.Horde", "Window.Interactions", "Window.ScriptPerformance", "Window.ScriptPerformanceRecent", "Window.ScriptDebugger",
    };
    return allowed.contains(id) || id.starts_with("Bookmark.Go");
}

// Texts of a stopped script can hold any byte and be of any length. One that is no UTF-8 has its bytes escaped (and every
// backslash doubled), and `escaped` then names the member; `cut` names those of which only the front is here.
void put_text(Json &to, const char *key, std::string_view text, bool cut = false) {
    cut = cut || text.size() > scripting::max_debug_text;
    text = remote::cut_text(text, scripting::max_debug_text);
    const bool plain = remote::is_utf8(text);
    to.set(key, plain ? std::string(text) : remote::escape_bytes(text, true));
    const auto note = [&](const char *list) {
        if (Json *known = to.find(list)) known->push(key);
        else to.set(list, Json::array({key}));
    };
    if (!plain) note("escaped");
    if (cut) note("cut");
}

// The pixels shrunk to at most `width` wide, each a box average; the height keeps the shape.
std::vector<std::uint8_t> shrink(const std::vector<std::uint8_t> &rgba, std::uint32_t w, std::uint32_t h, std::uint32_t width, std::uint32_t &out_h) {
    out_h = std::max<std::uint32_t>(1, std::uint32_t(std::uint64_t(h) * width / w));
    std::vector<std::uint8_t> out(std::size_t(width) * out_h * 4);
    for (std::uint32_t y = 0; y < out_h; ++y) {
        const std::uint32_t y0 = std::uint32_t(std::uint64_t(y) * h / out_h), y1 = std::max(y0 + 1, std::uint32_t(std::uint64_t(y + 1) * h / out_h));
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::uint32_t x0 = std::uint32_t(std::uint64_t(x) * w / width), x1 = std::max(x0 + 1, std::uint32_t(std::uint64_t(x + 1) * w / width));
            std::uint32_t sum[4] = {};
            for (std::uint32_t sy = y0; sy < y1; ++sy)
                for (std::uint32_t sx = x0; sx < x1; ++sx)
                    for (int k = 0; k < 4; ++k) sum[k] += rgba[(std::size_t(sy) * w + sx) * 4 + std::size_t(k)];
            const std::uint32_t n = (y1 - y0) * (x1 - x0);
            for (int k = 0; k < 4; ++k) out[(std::size_t(y) * width + x) * 4 + std::size_t(k)] = std::uint8_t(sum[k] / n);
        }
    }
    return out;
}

} // namespace

std::vector<std::uint8_t> shrink_rgba(const std::vector<std::uint8_t> &rgba, std::uint32_t width, std::uint32_t height, std::uint32_t max_width, std::uint32_t &out_width, std::uint32_t &out_height) {
    if (width <= max_width || width == 0) {
        out_width = width;
        out_height = height;
        return rgba;
    }
    out_width = max_width;
    return shrink(rgba, width, height, max_width, out_height);
}

namespace {

// ---- The tools, each on the session and host ----

struct Tools {
    EditorSession &s;
    RemoteHost &host;

    std::optional<assets::AssetMetadata> find_asset(const std::string &text) const {
        auto wanted = text;
        std::ranges::replace(wanted, '\\', '/');
        if (wanted.starts_with("Assets/")) wanted.erase(0, 7);
        const auto id = assets::parse_asset_id(wanted);
        for (auto &meta : s.assets())
            if ((id && meta.id == *id) || meta.path == wanted) return meta;
        return std::nullopt;
    }

    ToolResult editor_status() const {
        const auto &scene = s.scene();
        Json selection = Json::array();
        for (const auto id : s.selected().items()) selection.push(std::uint64_t(id));
        const auto names = s.history_names();
        Json history = Json::array();
        const std::size_t shown = std::min<std::size_t>(names.size(), 20);
        for (std::size_t i = names.size() - shown; i < names.size(); ++i) history.push(names[i]);
        Json ready = Json::array();
        for (const auto &tool : remote::tool_table())
            if (tool.ready) ready.push(tool.name);
        Json status = Json::object({
            {"editor", "engine_editor"},
            {"project", remote::absolute_utf8(s.project())},
            {"scene", s.scene_name()},
            {"scene_file", remote::absolute_utf8(s.document())},
            {"dirty", s.dirty()},
            {"play_state", play_state_name(s.play_state())},
            {"runtime_ticks", std::uint64_t(s.runtime_ticks())},
            {"entities", std::uint64_t(scene.size())},
            {"selection", std::move(selection)},
            {"history", Json::object({{"applied", std::uint64_t(s.history_position())}, {"steps", std::uint64_t(names.size())}, {"latest", std::move(history)}})},
            {"busy", host.busy()},
            {"tools_ready", std::move(ready)},
        });
        if (s.script_stop()) status.set("stopped_at", s.script_stop_text());
        // What the assets take, in bytes: decoded in main memory, and on the GPU where the editor draws.
        Json memory = Json::object({{"decoded_assets", std::uint64_t(s.content().held_bytes().total())}});
        if (const auto drawn = host.drawn_memory()) {
            const auto count = player::count_memory(drawn->gpu, drawn->largest, s.content());
            memory.set("gpu", std::uint64_t(count.gpu.gpu_bytes()));
            memory.set("gpu_textures", std::uint64_t(count.gpu.texture_bytes));
            memory.set("gpu_meshes", std::uint64_t(count.gpu.mesh_bytes));
            memory.set("gpu_targets", std::uint64_t(count.gpu.target_bytes));
            memory.set("gpu_other", std::uint64_t(count.gpu.other_bytes));
            Json largest = Json::array();
            for (const auto &[path, bytes] : count.largest) largest.push(Json::object({{"asset", path}, {"bytes", std::uint64_t(bytes)}}));
            memory.set("largest", std::move(largest));
            memory.set("texture_formats", renderer::describe(drawn->formats));
        }
        status.set("memory", std::move(memory));
        // Instances selected by themselves: `selection` names their sets, which are then not selected as wholes.
        if (const auto &sets = s.selected().instances(); !sets.empty()) {
            Json some = Json::array();
            for (const auto &[id, indices] : sets) {
                Json first = Json::array();
                for (std::size_t i = 0; i < std::min<std::size_t>(indices.size(), 100); ++i) first.push(std::uint64_t(indices[i]));
                some.push(Json::object({{"id", std::uint64_t(id)}, {"count", std::uint64_t(indices.size())}, {"indices", std::move(first)}}));
            }
            status.set("selected_instances", std::move(some));
        }
        return ToolResult::json(status);
    }

    ToolResult log_read(const Json &arguments) const {
        const auto *log = host.messages();
        const auto cursor = std::uint64_t(integer_argument(arguments, "cursor", 0));
        const auto limit = std::size_t(integer_argument(arguments, "limit", 100));
        Json entries = Json::array();
        std::uint64_t next = cursor, dropped = 0;
        if (log) {
            const auto &all = log->entries();
            const auto oldest = log->sequence_of(0);
            if (cursor < oldest) dropped = oldest - cursor;
            next = std::max(cursor, oldest);
            for (std::size_t i = 0; i < all.size() && entries.size() < limit; ++i) {
                const auto sequence = log->sequence_of(i);
                if (sequence < cursor) continue;
                next = sequence + 1;
                const auto &e = all[i];
                if (e.from_console) continue; // The Console's own lines, which the Message Log leaves out too.
                Json entry = Json::object({{"seq", sequence}, {"severity", lowered(to_string(e.severity))}, {"text", e.text}});
                if (e.link) {
                    static constexpr const char *kinds[] = {"none", "entity", "asset", "script"};
                    Json link = Json::object({{"kind", kinds[std::size_t(e.link.kind)]}, {"id", e.link.id}, {"label", e.link.label}});
                    if (e.link.line > 0) link.set("line", e.link.line);
                    entry.set("link", std::move(link));
                }
                entries.push(std::move(entry));
            }
            if (entries.size() < limit) next = std::max(next, log->added());
        }
        Json errors = Json::array();
        if (s.play_state() != PlayState::Editing)
            for (const auto &e : s.recent_script_errors())
                errors.push(Json::object({{"script", e.script}, {"line", e.line}, {"message", e.message}, {"callback", e.callback}, {"entity", std::uint64_t(e.entity)}, {"text", e.located()}}));
        Json result = Json::object({{"cursor", next}, {"entries", std::move(entries)}});
        if (dropped) result.set("dropped", dropped);
        if (!log) result.set("note", "This editor has no Message Log");
        result.set("script_errors_since_play", std::uint64_t(s.script_errors_since_play()));
        result.set("script_errors", std::move(errors));
        return ToolResult::json(result);
    }

    ToolResult commands_list(const Json &arguments) const {
        const auto filter = string_argument(arguments, "filter");
        const auto *registry = host.registry();
        Json list = Json::array();
        const auto add = [&](const CommandInfo &info, bool enabled, bool checked, const std::vector<KeyChord> &chords) {
            if (!contains_any_case(info.id, filter) && !contains_any_case(info.label, filter) && !contains_any_case(info.category, filter)) return;
            if (read_directly(info)) return; // Keys the camera reads while held: nothing to run.
            Json entry = Json::object({{"id", info.id}, {"label", info.label}, {"category", info.category}, {"description", info.tooltip}});
            entry.set("shortcut", chords.empty() ? std::string() : to_string(chords.front()));
            entry.set("enabled", enabled);
            if (checked) entry.set("checked", true);
            if (const auto why = refusal(info)) entry.set("command_run", "refused: " + *why);
            else if (auto free = s.not_stopped(); !free && !runs_while_stopped(info.id)) entry.set("command_run", "refused: " + free.error().message);
            else entry.set("command_run", "allowed");
            list.push(std::move(entry));
        };
        if (registry)
            for (const auto &command : registry->commands()) add(command.info, registry->enabled(command.info.id), registry->checked(command.info.id), command.chords);
        else
            for (const auto &info : default_command_table()) add(info, false, false, info.default_chords);
        return ToolResult::json(Json::object({{"commands", std::move(list)}}));
    }

    ToolResult scene_entities(const Json &arguments) const {
        const auto filter = string_argument(arguments, "filter");
        const auto wanted = string_argument(arguments, "component");
        const auto cursor = std::size_t(integer_argument(arguments, "cursor", 0));
        const auto limit = std::size_t(integer_argument(arguments, "limit", 200));
        const auto *only = wanted.empty() ? nullptr : std::ranges::find(component_table, std::string_view(wanted), &ComponentName::name);
        Json page = Json::array();
        std::size_t matched = 0;
        // The cursor counts matches, so the ones before it are counted but not read.
        s.scene().for_each([&](const EntityView &e) {
            if (!contains_any_case(e.name(), filter)) return;
            if (only && (only == std::end(component_table) || !only->on(e))) return;
            if (matched++ < cursor || page.size() >= limit) return;
            Json components = Json::array();
            for (const auto &component : component_table)
                if (component.on(e)) components.push(component.name);
            page.push(Json::object({{"id", std::uint64_t(e.id())}, {"name", e.name()}, {"parent", std::uint64_t(e.parent())}, {"components", std::move(components)}}));
        });
        const auto end = cursor + page.size();
        return ToolResult::json(Json::object({{"scene", s.play_state() == PlayState::Editing ? "editor" : "running"},
                                              {"total", std::uint64_t(matched)},
                                              {"cursor", end < matched ? Json(std::uint64_t(end)) : Json()},
                                              {"entities", std::move(page)}}));
    }

    // The box around everything a set places, in the world: its mesh's at each placement. Null for an empty set.
    Json instance_bounds(EntityId id, const InstancesComponent &set) const {
        const auto world = s.scene().world_transform(id);
        const auto mesh = s.local_bounds(id);
        if (!world || !mesh || set.placements.empty()) return {};
        const auto to_world = glm::make_mat4(world->matrix.data());
        const glm::dvec3 low(mesh->first.x, mesh->first.y, mesh->first.z), high(mesh->second.x, mesh->second.y, mesh->second.z);
        const auto middle = (low + high) / 2.0, half = (high - low) / 2.0;
        glm::dvec3 lo(std::numeric_limits<double>::max()), hi(std::numeric_limits<double>::lowest());
        set.placements.for_each([&](std::size_t, const Transform &t) {
            const auto turned = to_world * glm::translate(glm::dmat4(1), glm::dvec3(t.position.x, t.position.y, t.position.z)) *
                                glm::mat4_cast(glm::dquat(t.rotation.w, t.rotation.x, t.rotation.y, t.rotation.z));
            const auto m = glm::scale(turned, glm::dvec3(t.scale.x, t.scale.y, t.scale.z));
            const glm::dvec3 at(m * glm::dvec4(middle, 1));
            const auto reach = glm::abs(glm::dvec3(m[0])) * half.x + glm::abs(glm::dvec3(m[1])) * half.y + glm::abs(glm::dvec3(m[2])) * half.z;
            lo = glm::min(lo, at - reach);
            hi = glm::max(hi, at + reach);
        });
        return Json::object({{"min", vec3(lo.x, lo.y, lo.z)}, {"max", vec3(hi.x, hi.y, hi.z)}});
    }

    ToolResult entity_get(const Json &arguments) const {
        const auto &scene = s.scene();
        EntityId id = entity_id_argument(arguments, "id");
        const auto name = string_argument(arguments, "name");
        if (id == 0 && name.empty()) return ToolResult::error("entity_get needs an id or a name");
        if (id == 0) {
            std::vector<EntityId> found;
            scene.for_each([&](const EntityView &e) {
                if (e.name() == name) found.push_back(e.id());
            });
            if (found.empty()) return ToolResult::error("No entity is called \"" + name + "\"");
            if (found.size() > 1) {
                std::string ids;
                for (const auto f : found) ids += (ids.empty() ? "" : ", ") + std::to_string(f);
                return ToolResult::error("Several entities are called \"" + name + "\" (ids " + ids + "); give the id");
            }
            id = found.front();
        }
        const auto record = scene.inspect(id);
        if (!record) return ToolResult::error("No entity has the id " + std::to_string(id));
        Json children = Json::array();
        if (const auto *under = scene.children_of(id))
            for (const auto child : *under) children.push(std::uint64_t(child));
        Json world;
        if (const auto w = scene.world_transform(id)) world = Json::object({{"position", vec3(w->matrix[12], w->matrix[13], w->matrix[14])}});
        Json components = components_as_text(*record);
        if (const auto &set = record->components.instances) {
            Json &entry = components[components.size() - 1]; // components_as_text lists it last.
            entry.set("count", std::uint64_t(set->placements.size()));
            entry.set("instance_revision", scene.instance_revision(id));
            entry.set("bounds", instance_bounds(id, *set));
        }
        return ToolResult::json(Json::object({{"id", std::uint64_t(id)},
                                              {"name", record->name},
                                              {"parent", std::uint64_t(record->parent)},
                                              {"children", std::move(children)},
                                              {"selected", s.selected().contains(id)},
                                              {"world", std::move(world)},
                                              {"components", std::move(components)}}));
    }

    ToolResult instances_get(const Json &arguments) const {
        const auto id = entity_id_argument(arguments, "id");
        const auto entity = s.scene().view(id);
        if (!entity) return ToolResult::error("No entity has the id " + std::to_string(id));
        const auto *set = entity->get<InstancesComponent>();
        if (!set) return ToolResult::error(entity->name() + no_instance_set);
        const auto total = set->placements.size();
        const auto cursor = std::size_t(integer_argument(arguments, "cursor", 0));
        const auto end = cursor + std::min(std::size_t(integer_argument(arguments, "limit", 200)), total - std::min(cursor, total));
        Json page = Json::array();
        for (auto i = cursor; i < end; ++i) {
            const auto &t = set->placements[i];
            page.push(Json::object({{"index", std::uint64_t(i)},
                                    {"position", vec3(t.position.x, t.position.y, t.position.z)},
                                    {"rotation", Json::array({t.rotation.x, t.rotation.y, t.rotation.z, t.rotation.w})},
                                    {"scale", vec3(t.scale.x, t.scale.y, t.scale.z)}}));
        }
        return ToolResult::json(Json::object({{"id", std::uint64_t(id)},
                                              {"name", entity->name()},
                                              {"instance_revision", s.scene().instance_revision(id)},
                                              {"total", std::uint64_t(total)},
                                              {"cursor", end < total ? Json(std::uint64_t(end)) : Json()},
                                              {"instances", std::move(page)}}));
    }

    ToolResult assets_list(const Json &arguments) const {
        const auto type = string_argument(arguments, "type");
        const auto filter = string_argument(arguments, "filter");
        const auto cursor = std::size_t(integer_argument(arguments, "cursor", 0));
        const auto limit = std::size_t(integer_argument(arguments, "limit", 200));
        auto all = s.assets();
        std::ranges::sort(all, {}, &assets::AssetMetadata::path);
        Json page = Json::array();
        std::size_t matched = 0;
        for (const auto &meta : all) {
            const auto kind = lowered(assets::to_string(meta.type));
            if (!type.empty() && kind != type) continue;
            if (!contains_any_case(meta.path, filter)) continue;
            if (matched++ < cursor || page.size() >= limit) continue;
            page.push(Json::object({{"id", assets::to_string(meta.id)}, {"path", meta.path}, {"type", kind}}));
        }
        const auto end = cursor + page.size();
        Json result = Json::object({{"project", remote::absolute_utf8(s.project())},
                                    {"total", std::uint64_t(matched)},
                                    {"cursor", end < matched ? Json(std::uint64_t(end)) : Json()},
                                    {"assets", std::move(page)}});
        if (s.project().empty()) result.set("note", "No project is open");
        return ToolResult::json(result);
    }

    ToolResult asset_info(const Json &arguments) const {
        const auto text = string_argument(arguments, "asset");
        const auto meta = find_asset(text);
        if (!meta) return ToolResult::error("No asset " + text + " in the project; assets_list names them");
        Json used_by = Json::array();
        s.scene().for_each([&](const EntityView &e) {
            if (references(e, meta->id.value)) used_by.push(std::uint64_t(e.id()));
        });
        Json info = Json::object({{"id", assets::to_string(meta->id)},
                                  {"path", meta->path},
                                  {"type", lowered(assets::to_string(meta->type))},
                                  {"has_meta", meta->has_meta},
                                  {"bytes", meta->source_bytes},
                                  {"state", lowered(assets::to_string(s.asset_state(meta->id)))},
                                  {"used_by", std::move(used_by)}});
        if (!meta->events.empty()) info.set("clip_events", std::uint64_t(meta->events.size()));
        if (meta->type == assets::AssetType::Material)
            if (const auto material = s.material(meta->id)) info.set("material", assets::write_material(*material));
        if (meta->type == assets::AssetType::Script) {
            if (const auto script = s.script_info(meta->id)) {
                Json properties = Json::array();
                for (const auto &p : script.value().properties)
                    properties.push(Json::object({{"name", p.name}, {"type", scripting::to_string(scripting::type_of(p.default_value))}, {"default", script_value_json(p.default_value)}}));
                Json callbacks = Json::array();
                for (const auto &c : script.value().callbacks) callbacks.push(c);
                info.set("script", Json::object({{"name", script.value().name}, {"properties", std::move(properties)}, {"callbacks", std::move(callbacks)}}));
            } else
                info.set("script_error", script.error().message);
        }
        if (meta->type == assets::AssetType::AnimGraph) {
            const auto file = s.script_text(meta->id);
            const auto checked = file ? s.check_graph(file.value()) : Result<EditorSession::GraphCheck>(file.error());
            if (checked) info.set("graph", graph_json(checked.value()));
            else info.set("graph_error", checked.error().message);
        }
        if (meta->type == assets::AssetType::Object) {
            std::string why;
            if (const auto data = s.object_data(AssetRef{meta->id.value, meta->path}, &why)) info.set("object", object_json(*data));
            else info.set("object_error", why);
        }
        if (meta->type == assets::AssetType::Mesh)
            if (const auto model = s.model(AssetRef{meta->id.value, meta->path})) {
                const auto &box = model->bounds;
                Json clips = Json::array();
                for (const auto &clip : model->clips) clips.push(Json::object({{"name", clip.name}, {"seconds", rounded(clip.duration, 1000)}}));
                info.set("model", Json::object({{"min", vec3(rounded(box.min[0], 1000), rounded(box.min[1], 1000), rounded(box.min[2], 1000))},
                                                {"max", vec3(rounded(box.max[0], 1000), rounded(box.max[1], 1000), rounded(box.max[2], 1000))},
                                                {"clips", std::move(clips)}}));
            }
        return ToolResult::json(info);
    }

    // To a thousandth and so on, with no -0.
    static double rounded(double value, double steps) { return std::round(value * steps) / steps + 0.0; }

    // The file of a script test, "Tests/door.test" (folders under Tests/ too); empty for anything else.
    static std::string test_path(std::string wanted) {
        std::ranges::replace(wanted, '\\', '/');
        if (!wanted.starts_with(player::script_tests_folder) || !wanted.ends_with(player::script_test_extension)) return {};
        const std::string_view path(wanted.data(), wanted.size() - player::script_test_extension.size());
        for (std::size_t start = player::script_tests_folder.size();;) {
            const auto end = path.find('/', start);
            if (!plain_name(path.substr(start, end == std::string_view::npos ? end : end - start))) return {};
            if (end == std::string_view::npos) return wanted;
            start = end + 1;
        }
    }
    static Json test_json(const std::string &path, std::string_view text) {
        const auto tests = player::parse_script_tests(path, text);
        Json names = Json::array(), mistakes = Json::array();
        for (const auto &test : tests) {
            if (!test.name.empty()) names.push(test.name);
            for (const auto &m : test.mistakes) mistakes.push(Json::object({{"line", std::int64_t(m.line)}, {"message", m.message}}));
        }
        if (tests.empty()) mistakes.push(Json::object({{"line", std::int64_t(1)}, {"message", "It has no line \"test \\\"<name>\\\"\", so there is nothing to play"}}));
        return Json::object({{"ok", mistakes.size() == 0}, {"kind", "test"}, {"tests", std::move(names)}, {"mistakes", std::move(mistakes)}});
    }

    ToolResult script_read(const Json &arguments) const {
        const auto text = string_argument(arguments, "asset");
        if (const auto test = test_path(text); !test.empty()) {
            const auto file = project_path(test);
            if (!file) return ToolResult::error(file.error().message);
            const auto read = read_text_file(file.value());
            if (!read) return ToolResult::error("The project has no test file " + test);
            return ToolResult::json(Json::object({{"path", test}, {"text", read.value()}}));
        }
        const auto meta = find_asset(text);
        if (!meta) return ToolResult::error("No asset " + text + " in the project; assets_list names them");
        if (!text_asset(meta->type)) return ToolResult::error(meta->path + " is not a script, an animation graph or an object file");
        auto read = s.script_text(meta->id);
        if (!read) return ToolResult::error(read.error().message);
        return ToolResult::json(Json::object({{"id", assets::to_string(meta->id)}, {"path", meta->path}, {"text", read.value()}}));
    }

    ToolResult game_state() const {
        const auto *run = s.play_session();
        if (s.play_state() == PlayState::Editing || !run)
            return ToolResult::json(Json::object({{"play_state", "editing"}, {"note", "Nothing is playing: the state is the running game's, in Play"}}));
        remote::JsonWriter w;
        player::StateSource source;
        source.tick = s.runtime_ticks();
        const auto scene = s.play_scene();
        source.scene = scene;
        source.screen = s.play_state() == PlayState::Paused ? "paused" : "playing";
        source.run = run;
        source.script_error_count = s.script_errors_since_play();
        source.recent_script_errors = &s.recent_script_errors();
        // What the last frame could not use from the content (an animator's graph that names a clip its model lacks...),
        // sorted as the headless runner gives it.
        const std::set<std::string> problems(s.asset_problems().begin(), s.asset_problems().end());
        source.content_problems = &problems;
        source.field = [this](EntityId id, std::string_view name) { return s.script_field(id, name); };
        player::write_state(w, source);
        return ToolResult::text(w.text());
    }

    // ---- Changes: each one undo step named "MCP: <what>" and a Message Log line ----

    std::string name_of(EntityId id) const {
        const auto record = s.scene().inspect(id);
        return record ? record->name : "#" + std::to_string(id);
    }

    // Runs `body` as one transaction named "MCP: <what>": one undo step, or none when it fails or changes nothing.
    // Each tool's body changes the scene with one command or one batch, checked whole before anything is applied, so a
    // failure leaves nothing behind, in Play too (where the running game's bus keeps no history to roll back). Material
    // edits name their own step, so the step added is named again. In Play a scene change is the running game's, gone at
    // Stop, and the result says so; `play_note` says otherwise for a tool whose change may outlive Play.
    ToolResult change(const std::string &what, LogLink link, const std::function<Result<Json>()> &body, const char *play_note = nullptr) {
        const std::string label = "MCP: " + what;
        const auto position = s.history_position();
        Result<Json> done = Json::object();
        {
            ScopedTransaction transaction(s, label);
            done = body();
            if (!done) transaction.cancel();
        }
        if (!done) return ToolResult::error(done.error().message);
        Json result = done.value().is_object() ? done.value() : Json::object();
        const bool stepped = s.history_position() > position;
        if (stepped) {
            s.rename_latest_step(label);
            result.set("undo_step", label);
        }
        if (s.play_state() != PlayState::Editing)
            result.set("note", play_note ? play_note : "Changed in the running game only: Stop puts the scene back as it was");
        else if (!stepped)
            result.set("note", "That changed nothing, so no undo step was added");
        host.log(Severity::Info, label, std::move(link));
        return ToolResult::json(result);
    }

    Result<EntityId> existing(const Json &arguments, std::string_view key) const {
        const auto id = entity_id_argument(arguments, key);
        if (!s.scene().inspect(id)) return fail(ErrorCode::NotFound, "No entity has the id " + std::to_string(id));
        return id;
    }

    static constexpr const char *no_instance_set = " has no instance set; entity_set makes one with the component \"COMPONENT Instance Set\"";

    static Quaternion euler_argument(const Json &degrees) {
        const auto q = glm::dquat(glm::radians(glm::dvec3(degrees[0].as_number(), degrees[1].as_number(), degrees[2].as_number())));
        return {q.x, q.y, q.z, q.w};
    }

    // What an item of instances_set gives of a placement, over `t`.
    static void read_placement(const Json &item, Transform &t) {
        if (const Json *p = item.find("position")) t.position = vec3_argument(*p);
        if (const Json *r = item.find("rotation"))
            t.rotation = r->size() == 3 ? euler_argument(*r) : Quaternion{(*r)[0].as_number(), (*r)[1].as_number(), (*r)[2].as_number(), (*r)[3].as_number()};
        if (const Json *scale = item.find("scale")) t.scale = vec3_argument(*scale);
    }

    static Vec3 vec3_argument(const Json &value) { return {value[0].as_number(), value[1].as_number(), value[2].as_number()}; }

    // A SCRIPT block applied to `c` as the Inspector would (assign_script, set_script_property), but checked strictly:
    // the asset must be a script, and each property one it declares, of its kind. A value equal to the default is not
    // kept. A property the entity already holds with this very value passes, so entity_get's text reads back unchanged.
    Result<void> apply_script(Components &c, const Components *before, const ScriptEdit &edit) const {
        auto script = c.script.value_or(ScriptComponent{});
        if (edit.script->empty()) script.script = {};
        else {
            const auto meta = find_asset(assets::to_string(assets::AssetId{edit.script->id}));
            if (!meta) return fail(ErrorCode::NotFound, "No asset has the id " + assets::to_string(assets::AssetId{edit.script->id}) + "; assets_list names the scripts");
            if (meta->type != assets::AssetType::Script) return fail(ErrorCode::InvalidArgument, meta->path + " is not a script");
            script.script = AssetRef{meta->id.value, meta->path};
        }
        const auto info = script.script.empty() ? Result<scripting::ScriptInfo>(fail(ErrorCode::InvalidState, "the entity has no script"))
                                                : s.script_info(assets::AssetId{script.script.id});
        for (const auto &[name, value] : edit.values) {
            const auto *held = before && before->script ? before->script->find(name) : nullptr;
            const auto *declared = info ? info.value().property(name) : nullptr;
            if (!declared) {
                if (held && held->value == value) continue;
                if (!info) return fail(ErrorCode::InvalidState, "Script property " + name + ": the script's properties cannot be read (" + info.error().message + ")");
                std::string names;
                for (const auto &p : info.value().properties) names += (names.empty() ? "" : ", ") + p.name;
                return fail(ErrorCode::InvalidArgument, script.script.path + " declares no property \"" + name + "\"" + (names.empty() ? std::string("; it declares none") : "; it declares " + names));
            }
            if (declared->default_value.index() != value.index())
                return fail(ErrorCode::InvalidArgument, "Script property " + name + " is a " + scripting::to_string(scripting::type_of(declared->default_value)) + " (" +
                                                            script_value_text(s.scene_value(declared->default_value)) + " by default)");
            std::erase_if(script.properties, [&](const ScriptProperty &p) { return p.name == name; });
            if (s.scene_value(declared->default_value) != value) {
                // Kept in name order, as set_script_property keeps them.
                const auto at = std::ranges::find_if(script.properties, [&](const ScriptProperty &p) { return p.name > name; });
                script.properties.insert(at, ScriptProperty{name, value});
            }
        }
        c.script = std::move(script);
        return {};
    }

    static std::string joined(const std::vector<std::string> &names, const char *none = "none") {
        std::string out;
        for (const auto &name : names) out += (out.empty() ? "" : ", ") + name;
        return out.empty() ? none : out;
    }
    static std::vector<std::string> state_names(const assets::ObjectData &data) {
        std::vector<std::string> names;
        for (const auto &state : data.states) names.push_back(state.name);
        return names;
    }

    // The same for an Interactive Object block: its file must be one, and a state and its value of that file. What the entity
    // holds already passes. One that is new and says no key gets a free one, as in the Inspector.
    Result<void> apply_interact(Components &c, const Components *before, const InteractEdit &edit) const {
        const bool is_new = !c.interact;
        auto interact = c.interact.value_or(InteractComponent{});
        const auto *held = before && before->interact ? &*before->interact : nullptr;
        if (edit.object) {
            if (edit.object->empty()) interact.object = {};
            else {
                const auto id = assets::to_string(assets::AssetId{edit.object->id});
                const auto meta = find_asset(id);
                if (meta && meta->type != assets::AssetType::Object) return fail(ErrorCode::InvalidArgument, meta->path + " is not an object file");
                if (!meta && !(held && held->object == *edit.object)) return fail(ErrorCode::NotFound, "No asset has the id " + id + "; assets_list names the object files");
                interact.object = meta ? AssetRef{meta->id.value, meta->path} : *edit.object;
            }
        }
        std::string why;
        const auto data = s.object_data(interact.object, &why);
        const bool other_file = held && held->object.id != interact.object.id;
        if (other_file) held = nullptr; // What it holds was of the file before.
        if (other_file && data) { // As assign_object has it.
            std::erase_if(interact.states, [&](const ObjectStateValue &v) { const auto *state = data->state(v.state); return !state || !state->has(v.value); });
            std::erase_if(interact.links, [&](const ObjectLink &l) { return !data->state(l.state); });
            if (data->character) interact.key.clear();
        }
        if (edit.key) interact.key = *edit.key;
        else if ((is_new || other_file) && interact.key.empty() && data && !data->character) interact.key = s.free_key_for(interact.object.path);
        for (const auto &want : edit.states) {
            const bool same = held && std::ranges::find(held->states, want) != held->states.end();
            const auto *state = data ? data->state(want.state) : nullptr;
            if (!want.value.empty() && !same) {
                if (!data) return fail(ErrorCode::InvalidState, "State " + want.state + ": its object file cannot be read (" + why + ")");
                if (!state) return fail(ErrorCode::InvalidArgument, interact.object.path + " has no state \"" + want.state + "\"; it has " + joined(state_names(*data)));
                if (!state->has(want.value)) return fail(ErrorCode::InvalidArgument, "State " + want.state + " of " + interact.object.path + " is one of " + joined(state->values) + ", not \"" + want.value + "\"");
            }
            const auto found = std::ranges::find(interact.states, want.state, &ObjectStateValue::state);
            if (want.value.empty()) {
                if (found != interact.states.end()) interact.states.erase(found);
            } else if (found != interact.states.end()) found->value = want.value;
            else interact.states.push_back(want);
        }
        for (const auto &want : edit.links) {
            const bool same = held && std::ranges::find(held->links, want) != held->links.end();
            if (!want.key.empty() && !same) {
                if (!data) return fail(ErrorCode::InvalidState, "Link " + want.state + ": its object file cannot be read (" + why + ")");
                if (!data->state(want.state)) return fail(ErrorCode::InvalidArgument, interact.object.path + " has no state \"" + want.state + "\"; it has " + joined(state_names(*data)));
            }
            const auto found = std::ranges::find(interact.links, want.state, &ObjectLink::state);
            if (want.key.empty()) {
                if (found != interact.links.end()) interact.links.erase(found);
            } else if (found != interact.links.end()) *found = want;
            else interact.links.push_back(want);
        }
        c.interact = std::move(interact);
        return {};
    }

    // Component texts applied to a copy of an entity (`after`), each checked whole; nothing reaches the scene here. The
    // caller changes the scene with one command, so a text that is wrong anywhere changes nothing.
    Result<void> apply_texts(EntityRecord &after, const Components *before, std::span<const std::string> texts, std::optional<std::size_t> index) const {
        for (const auto &text : texts) {
            auto asks = apply_component_text(text, index, after.transform, after.components);
            if (!asks) return asks.error();
            if (asks.value().script)
                if (auto applied = apply_script(after.components, before, *asks.value().script); !applied) return applied.error();
            if (asks.value().interact)
                if (auto applied = apply_interact(after.components, before, *asks.value().interact); !applied) return applied.error();
        }
        return {};
    }

    ToolResult entity_create(const Json &arguments) {
        const auto name = string_argument(arguments, "name");
        if (name.empty()) return ToolResult::error("An entity needs a name");
        if (arguments.find("object")) return object_create(name, arguments);
        const auto parent = entity_id_argument(arguments, "parent");
        if (parent && !s.scene().inspect(parent)) return ToolResult::error("No entity has the id " + std::to_string(parent) + " to be the parent");
        return change("Create " + name, {}, [&]() -> Result<Json> {
            EntityRecord after;
            after.name = name;
            if (const Json *position = arguments.find("position")) after.transform.position = vec3_argument(*position);
            const auto mesh = arguments.find("mesh") ? string_argument(arguments, "mesh") : std::string("cube");
            if (mesh != "none") after.components.mesh = MeshComponent{mesh == "sphere" ? BuiltinMesh::Sphere : mesh == "plane" ? BuiltinMesh::Plane : BuiltinMesh::Cube};
            // Every text first, on the new entity's copy: each Collider block adds a collider, in order.
            std::vector<std::string> texts;
            if (const Json *given = arguments.find("components"))
                for (const auto &text : given->items()) texts.push_back(text.as_string());
            if (auto applied = apply_texts(after, nullptr, texts, std::nullopt); !applied) return applied.error();
            auto created = s.execute(commands::CreateEntity{name, after.transform, parent, 0, std::move(after.components)}, "Create " + name);
            if (!created) return created.error();
            const auto id = created.value().created.front();
            s.select(id);
            return Json::object({{"id", std::uint64_t(id)}, {"name", name}});
        });
    }

    // entity_create with an object file: what Place Object does, then what else was given.
    ToolResult object_create(const std::string &name, const Json &arguments) {
        const auto text = string_argument(arguments, "object");
        const auto meta = find_asset(text);
        if (!meta) return ToolResult::error("No asset " + text + " in the project; assets_list names them");
        if (meta->type != assets::AssetType::Object) return ToolResult::error(meta->path + " is not an object file");
        if (arguments.find("mesh")) return ToolResult::error("mesh does not go with object: what is seen of an object are its parts, the entity's children");
        const auto parent = entity_id_argument(arguments, "parent");
        if (parent && !s.scene().inspect(parent)) return ToolResult::error("No entity has the id " + std::to_string(parent) + " to be the parent");
        EntityId root = 0;
        auto result = change("Place " + name, {}, [&]() -> Result<Json> {
            Vec3 at;
            if (const Json *position = arguments.find("position")) at = vec3_argument(*position);
            auto placed = s.place_object_at(meta->id, at);
            if (!placed) return placed.error();
            root = placed.value().created.front();
            const auto rest = [&]() -> Result<void> {
                const auto record = *s.scene().inspect(root);
                auto after = record;
                after.name = name;
                std::vector<std::string> texts;
                if (const Json *given = arguments.find("components"))
                    for (const auto &each : given->items()) texts.push_back(each.as_string());
                if (auto applied = apply_texts(after, &record.components, texts, std::nullopt); !applied) return applied.error();
                if (const auto edits = commands_between(record, after); !edits.empty())
                    if (auto done = s.execute(edits, "Place " + name); !done) return done.error();
                if (parent)
                    if (auto done = s.reparent(root, parent); !done) return done.error();
                return {};
            }();
            if (!rest) {
                // In Play there is no history that takes the first half back.
                if (s.play_state() != PlayState::Editing) (void)s.execute(commands::Command(commands::DeleteEntity{root}), "Place " + name);
                return rest.error();
            }
            Json parts = Json::array();
            for (const auto child : placed.value().created)
                if (child != root) parts.push(Json::object({{"id", std::uint64_t(child)}, {"name", name_of(child)}}));
            const auto *interact = s.scene().view(root)->get<InteractComponent>();
            return Json::object({{"id", std::uint64_t(root)}, {"name", name}, {"key", interact ? interact->key : std::string()}, {"parts", std::move(parts)}});
        });
        if (!result.is_error && s.play_state() == PlayState::Editing) {
            auto answer = remote::parse_json(result.content.front().text);
            if (answer) {
                answer.value().set("problems", problems_json(interaction_findings(s), root));
                result = ToolResult::json(answer.value());
            }
        }
        return result;
    }

    // What is wrong with one object, or with 0 what belongs to none.
    static Json problems_json(const std::vector<gameplay::InteractionProblem> &all, EntityId of) {
        Json list = Json::array();
        for (const auto &problem : all)
            if (problem.entity == of) list.push(problem.what);
        return list;
    }

    ToolResult entity_set(const Json &arguments) {
        auto id = existing(arguments, "id");
        if (!id) return ToolResult::error(id.error().message);
        const auto index = std::size_t(integer_argument(arguments, "index", 0));
        const auto name = name_of(id.value());
        const auto interact_now = [&] {
            const auto view = s.scene().view(id.value());
            const auto *interact = view ? view->get<InteractComponent>() : nullptr;
            return interact ? std::optional(*interact) : std::nullopt;
        };
        const auto before = interact_now();
        auto answer = change("Edit " + name, LogLink::entity(id.value(), name), [&]() -> Result<Json> {
            auto record = *s.scene().inspect(id.value());
            auto after = record;
            if (arguments.find("name")) {
                after.name = string_argument(arguments, "name");
                if (after.name.empty()) return fail(ErrorCode::InvalidArgument, "A name cannot be empty");
            }
            if (const Json *p = arguments.find("position")) after.transform.position = vec3_argument(*p);
            if (const Json *r = arguments.find("rotation")) after.transform.rotation = euler_argument(*r);
            if (const Json *scale = arguments.find("scale")) after.transform.scale = vec3_argument(*scale);
            if (arguments.find("remove")) {
                auto &c = after.components;
                const auto kind = string_argument(arguments, "remove");
                const auto missing = [&] { return fail(ErrorCode::NotFound, name + " has no " + kind + (kind == "collider" || kind == "behavior" ? " " + std::to_string(index) : "")); };
                if (kind == "mesh") { if (!c.mesh) return missing(); c.mesh.reset(); }
                else if (kind == "camera") { if (!c.camera) return missing(); c.camera.reset(); }
                else if (kind == "light") { if (!c.light) return missing(); c.light.reset(); }
                else if (kind == "body") { if (!c.body) return missing(); c.body.reset(); }
                else if (kind == "environment") { if (!c.environment) return missing(); c.environment.reset(); }
                else if (kind == "emitter") { if (!c.emitter) return missing(); c.emitter.reset(); }
                else if (kind == "animator") { if (!c.animator) return missing(); c.animator.reset(); }
                else if (kind == "attach") { if (!c.attach) return missing(); c.attach.reset(); }
                else if (kind == "ragdoll") { if (!c.ragdoll) return missing(); c.ragdoll.reset(); }
                else if (kind == "script") { if (!c.script) return missing(); c.script.reset(); }
                else if (kind == "interact") { if (!c.interact) return missing(); c.interact.reset(); }
                else if (kind == "instances") { if (!c.instances) return missing(); c.instances.reset(); }
                else if (kind == "collider") { if (index >= c.colliders.size()) return missing(); c.colliders.erase(c.colliders.begin() + std::ptrdiff_t(index)); }
                else if (kind == "behavior") { if (index >= c.behaviors.size()) return missing(); c.behaviors.erase(c.behaviors.begin() + std::ptrdiff_t(index)); }
            }
            if (arguments.find("component")) {
                const std::string texts[] = {string_argument(arguments, "component")};
                if (auto applied = apply_texts(after, &record.components, texts, index); !applied) return applied.error();
            }
            // Everything in one batch, checked whole: a wrong part changes nothing.
            if (const auto edits = commands_between(record, after); !edits.empty())
                if (auto done = s.execute(edits, "Edit " + name); !done) return done.error();
            return Json::object({{"id", std::uint64_t(id.value())}});
        });
        // Of an interactive object: what is wrong with it now, and with those that follow it by the key it had or has.
        const auto after = interact_now();
        if (answer.is_error || s.play_state() != PlayState::Editing || (before == after && string_argument(arguments, "component").find(interact_name) == std::string::npos)) return answer;
        auto read = remote::parse_json(answer.content.front().text);
        if (!read) return answer;
        const auto found = interaction_findings(s);
        read.value().set("problems", problems_json(found, id.value()));
        Json elsewhere = Json::array();
        for (const auto other : s.scene().with<InteractComponent>()) {
            const auto &links = s.scene().view(other)->get<InteractComponent>()->links;
            const auto named = [&](const std::optional<InteractComponent> &of) { return of && !of->key.empty() && std::ranges::find(links, of->key, &ObjectLink::key) != links.end(); };
            if (other == id.value() || (!named(before) && !named(after))) continue;
            for (const auto &problem : found)
                if (problem.entity == other) elsewhere.push(Json::object({{"entity", std::uint64_t(other)}, {"problem", problem.what}}));
        }
        if (elsewhere.size()) read.value().set("problems_elsewhere", std::move(elsewhere));
        return ToolResult::json(read.value());
    }

    ToolResult instances_set(const Json &arguments) {
        auto id = existing(arguments, "id");
        if (!id) return ToolResult::error(id.error().message);
        const auto entity = s.scene().view(id.value());
        const auto name = entity->name();
        const auto *set = entity->get<InstancesComponent>();
        if (!set) return ToolResult::error(name + no_instance_set);
        const Json *changes = arguments.find("set"), *removes = arguments.find("remove"), *adds = arguments.find("add"), *revision = arguments.find("instance_revision");
        if (!changes && !removes && !adds) return ToolResult::error("instances_set needs \"set\", \"remove\" or \"add\"");
        if ((changes || removes) && !revision) return ToolResult::error("instances_set needs the \"instance_revision\" the indices were read with");
        if (const auto now = s.scene().instance_revision(id.value()); revision && std::uint64_t(*revision->as_integer()) != now)
            return ToolResult::error("The instances of " + name + " were numbered anew since instance_revision " + std::to_string(*revision->as_integer()) + " (it is " + std::to_string(now) +
                                     " now), so an index may mean another placement. Nothing was changed; read them again with instances_get");
        // The indices are all those the caller read: changes first, then removals, and what is added goes after both.
        std::vector<commands::Command> edits;
        if (changes) {
            commands::SetInstanceTransforms edit{id.value(), {}, {}};
            for (const auto &item : changes->items()) {
                const auto index = std::uint32_t(integer_argument(item, "index", 0));
                Transform t = index < set->placements.size() ? set->placements[index] : Transform{}; // The command refuses one past the end.
                read_placement(item, t);
                edit.indices.push_back(index);
                edit.transforms.push_back(t);
            }
            edits.emplace_back(std::move(edit));
        }
        if (removes) {
            commands::RemoveInstances edit{id.value(), {}};
            for (const auto &item : removes->items()) edit.indices.push_back(std::uint32_t(item.as_integer().value_or(0)));
            edits.emplace_back(std::move(edit));
        }
        if (adds) {
            commands::AddInstances edit{id.value(), {}};
            for (const auto &item : adds->items()) read_placement(item, edit.transforms.emplace_back());
            edits.emplace_back(std::move(edit));
        }
        const auto what = "Edit Instances of " + name;
        return change(what, LogLink::entity(id.value(), name), [&]() -> Result<Json> {
            if (auto done = s.execute(edits, what); !done) return done.error();
            const auto count = s.scene().view(id.value())->get<InstancesComponent>()->placements.size();
            Json result = Json::object({{"id", std::uint64_t(id.value())}, {"count", std::uint64_t(count)}, {"instance_revision", s.scene().instance_revision(id.value())}});
            if (adds) result.set("first_added", std::uint64_t(count - adds->size()));
            return result;
        });
    }

    ToolResult entity_delete(const Json &arguments) {
        std::vector<commands::Command> deletes;
        std::set<EntityId> ids;
        for (const auto &item : arguments.find("ids")->items()) {
            const auto id = entity_id(item);
            if (!s.scene().inspect(id)) return ToolResult::error("No entity has the id " + std::to_string(id));
            ids.insert(id);
        }
        // Children of an entity deleted too go with it; deleting them first as well would fail. Found down from the ids,
        // not up from each (ids times depth: many ids in a deep chain hung the editor).
        for (const auto id : topmost(s.scene(), ids)) deletes.emplace_back(commands::DeleteEntity{id});
        const auto what = deletes.size() == 1 ? "Delete " + name_of(std::get<commands::DeleteEntity>(deletes.front()).id) : "Delete " + std::to_string(deletes.size()) + " Entities";
        return change(what, {}, [&]() -> Result<Json> {
            if (auto done = s.execute(deletes, what); !done) return done.error();
            Json deleted = Json::array();
            for (const auto &d : deletes) deleted.push(std::uint64_t(std::get<commands::DeleteEntity>(d).id));
            return Json::object({{"deleted", std::move(deleted)}});
        });
    }

    ToolResult entity_reparent(const Json &arguments) {
        auto id = existing(arguments, "id");
        if (!id) return ToolResult::error(id.error().message);
        const auto parent = entity_id_argument(arguments, "parent");
        if (parent && !s.scene().inspect(parent)) return ToolResult::error("No entity has the id " + std::to_string(parent) + " to be the parent");
        const auto name = name_of(id.value());
        return change(parent ? "Move " + name + " under " + name_of(parent) : "Move " + name + " to the Root", LogLink::entity(id.value(), name), [&]() -> Result<Json> {
            if (auto done = s.reparent(id.value(), parent); !done) return done.error();
            return Json::object({{"id", std::uint64_t(id.value())}, {"parent", std::uint64_t(parent)}});
        });
    }

    ToolResult select(const Json &arguments) {
        std::vector<EntityId> ids;
        for (const auto &item : arguments.find("ids")->items()) {
            const auto id = entity_id(item);
            if (!s.scene().inspect(id)) return ToolResult::error("No entity has the id " + std::to_string(id));
            ids.push_back(id);
        }
        // The first given is the primary one; the selection makes its last the primary.
        std::ranges::reverse(ids);
        s.selection_set().set(std::span<const EntityId>(ids));
        host.log(Severity::Info, ids.empty() ? "MCP: Cleared the selection" : "MCP: Selected " + std::to_string(ids.size()) + (ids.size() == 1 ? " entity" : " entities"));
        Json selection = Json::array();
        for (const auto id : s.selected().items()) selection.push(std::uint64_t(id));
        return ToolResult::json(Json::object({{"selection", std::move(selection)}, {"primary", std::uint64_t(s.selection())}}));
    }

    ToolResult undo_or_redo(bool undo) {
        const auto names = s.history_names();
        const auto position = s.history_position();
        if (undo ? position == 0 : position >= names.size()) return ToolResult::error(undo ? "There is nothing to undo" : "There is nothing to redo");
        const auto name = undo ? names[position - 1] : names[position];
        auto done = undo ? s.undo() : s.redo();
        if (!done) return ToolResult::error(done.error().message);
        host.log(Severity::Info, std::string(undo ? "MCP: Undo " : "MCP: Redo ") + name);
        return ToolResult::json(Json::object({{undo ? "undone" : "redone", name}, {"applied", std::uint64_t(s.history_position())}}));
    }

    // A path the project holds: relative to its folder, or absolute inside it. Anything that leads out of it (.., another
    // drive, a link to elsewhere) is refused.
    Result<std::filesystem::path> project_path(const std::string &text) const {
        if (s.project().empty()) return fail(ErrorCode::InvalidState, "No project is open");
        if (text.empty()) return fail(ErrorCode::InvalidArgument, "The path is empty");
        auto path = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(text.data()), text.size()));
        if (!path.is_absolute()) path = s.project() / path;
        std::error_code ec;
        const auto root = std::filesystem::weakly_canonical(s.project(), ec);
        const auto full = std::filesystem::weakly_canonical(path, ec);
        if (ec) return fail(ErrorCode::InvalidArgument, text + " cannot be read as a path: " + ec.message());
        const auto relative = full.lexically_relative(root);
        if (relative.empty() || *relative.begin() == std::filesystem::path("..") || relative.is_absolute())
            return fail(ErrorCode::PermissionDenied, text + " is outside the project; MCP tools only reach the project's own folder");
        return full;
    }

    std::string scene_name_of(const std::filesystem::path &file) const {
        std::error_code ec;
        return utf8(file.lexically_relative(std::filesystem::weakly_canonical(s.project(), ec)));
    }

    ToolResult scene_open(const Json &arguments) {
        auto file = project_path(string_argument(arguments, "scene"));
        if (!file) return ToolResult::error(file.error().message);
        if (file.value().extension() != ".scene") return ToolResult::error("A scene file ends in .scene");
        std::error_code ec;
        if (!std::filesystem::is_regular_file(file.value(), ec)) return ToolResult::error("The project has no scene " + string_argument(arguments, "scene") + "; editor_status and assets_list say what there is");
        if (s.play_state() != PlayState::Editing) return ToolResult::error("A scene cannot be opened in Play; call stop first");
        const Json *confirm = arguments.find("confirm");
        if (s.dirty() && !(confirm && confirm->as_bool()))
            return ToolResult::error("The open scene has unsaved changes. Save it with scene_save, or call scene_open again with confirm: true to discard them (the open is one undo step)");
        const auto name = scene_name_of(file.value());
        auto result = change("Open " + name, {}, [&]() -> Result<Json> {
            if (auto loaded = s.load(file.value()); !loaded) return loaded.error();
            return Json::object({{"scene", name}, {"entities", std::uint64_t(s.scene().size())}});
        });
        if (!result.is_error) host.document_changed(file.value());
        return result;
    }

    ToolResult scene_save(const Json &arguments) {
        if (s.play_state() != PlayState::Editing) return ToolResult::error("A scene cannot be saved in Play; call stop first");
        std::filesystem::path file;
        if (arguments.find("scene")) {
            auto chosen = project_path(string_argument(arguments, "scene"));
            if (!chosen) return ToolResult::error(chosen.error().message);
            file = chosen.value();
            if (file.extension() != ".scene") return ToolResult::error("A scene file ends in .scene");
        } else if (s.document().empty())
            return ToolResult::error("The open scene has no file yet: give \"scene\", such as \"Scenes/level.scene\"");
        else {
            auto open = project_path(utf8(std::filesystem::absolute(s.document())));
            if (!open) return ToolResult::error("The open scene's file is outside the project; give \"scene\" to save it in the project");
            file = open.value();
        }
        std::error_code ec;
        const bool own = !s.document().empty() && std::filesystem::equivalent(file, s.document(), ec);
        const Json *confirm = arguments.find("confirm");
        if (!own && std::filesystem::exists(file, ec) && !(confirm && confirm->as_bool()))
            return ToolResult::error(scene_name_of(file) + " exists and is not the open scene's file: call scene_save again with confirm: true to overwrite it");
        std::filesystem::create_directories(file.parent_path(), ec);
        if (auto saved = s.save(file); !saved) return ToolResult::error(saved.error().message);
        const auto name = scene_name_of(file);
        host.log(Severity::Info, "MCP: Saved " + name);
        host.document_changed(file);
        return ToolResult::json(Json::object({{"scene", name}, {"file", remote::absolute_utf8(file)}, {"note", "Saving writes the file; it is not an undo step"}}));
    }

    ToolResult asset_assign(const Json &arguments) {
        auto id = existing(arguments, "entity");
        if (!id) return ToolResult::error(id.error().message);
        const auto text = string_argument(arguments, "asset");
        const auto meta = find_asset(text);
        if (!meta) return ToolResult::error("No asset " + text + " in the project; assets_list names them");
        const auto name = name_of(id.value());
        const auto file = meta->path.substr(meta->path.rfind('/') + 1); // Asset paths use '/', and are UTF-8.
        return change("Assign " + file + " to " + name, LogLink::entity(id.value(), name), [&]() -> Result<Json> {
            Result<commands::Receipt> done = fail(ErrorCode::InvalidArgument, meta->path + " is not something an entity takes (a model, texture, material, effect, script, animation graph or object file)");
            switch (meta->type) {
            case assets::AssetType::Mesh:
            case assets::AssetType::Texture: done = s.assign_asset(id.value(), meta->id); break;
            case assets::AssetType::Material: {
                std::optional<std::uint32_t> slot;
                if (arguments.find("slot")) slot = std::uint32_t(integer_argument(arguments, "slot", 0));
                done = s.assign_material(id.value(), meta->id, slot);
                break;
            }
            case assets::AssetType::Effect: done = s.assign_effect(id.value(), meta->id); break;
            case assets::AssetType::Script: done = s.assign_script(id.value(), meta->id); break;
            case assets::AssetType::AnimGraph: done = s.assign_graph(id.value(), meta->id); break;
            case assets::AssetType::Object: done = s.assign_object(id.value(), meta->id); break;
            default: break;
            }
            if (!done) return done.error();
            return Json::object({{"entity", std::uint64_t(id.value())}, {"asset", assets::to_string(meta->id)}, {"type", lowered(assets::to_string(meta->type))}});
        });
    }

    // "key value" lines over a material's own: those named replace its, the rest stay.
    static Result<assets::MaterialData> material_with(const assets::MaterialData &base, const std::string &text) {
        std::vector<std::pair<std::string, std::string>> lines;
        const auto add = [&](std::string_view all, bool given) -> Result<void> {
            std::size_t number = 0;
            while (!all.empty()) {
                const auto end = all.find('\n');
                const auto line = trimmed(all.substr(0, end));
                all.remove_prefix(end == std::string_view::npos ? all.size() : end + 1);
                ++number;
                if (line.empty() || line.starts_with("ENGINE_MATERIAL")) continue;
                const std::string key(line.substr(0, line.find(' ')));
                if (given && line.find(' ') == std::string_view::npos) return fail(ErrorCode::InvalidArgument, "Line " + std::to_string(number) + " is not \"<key> <value>\": " + std::string(line));
                auto found = std::ranges::find(lines, key, &std::pair<std::string, std::string>::first);
                if (found != lines.end()) found->second = std::string(line);
                else lines.emplace_back(key, std::string(line));
            }
            return {};
        };
        (void)add(assets::write_material(base), false);
        if (auto added = add(text, true); !added) return added.error();
        std::string merged = "ENGINE_MATERIAL 1\n";
        for (const auto &[key, line] : lines) merged += line + "\n";
        return assets::parse_material(merged);
    }

    ToolResult material_create(const Json &arguments) {
        const auto name = string_argument(arguments, "name");
        if (name.empty() || name.size() > 64 || name.find_first_of("/\\:*?\"<>|") != std::string::npos || name.starts_with('.') || name.find("..") != std::string::npos)
            return ToolResult::error("A material's name is a file name of at most 64 characters, without folders, \"..\" or any of / \\ : * ? \" < > |");
        if (s.project().empty()) return ToolResult::error("No project is open");
        assets::MaterialData data;
        if (arguments.find("text")) {
            auto parsed = material_with(data, string_argument(arguments, "text"));
            if (!parsed) return ToolResult::error(parsed.error().message);
            data = parsed.value();
        }
        auto created = s.create_material(name, data);
        if (!created) return ToolResult::error(created.error().message);
        const auto meta = find_asset(assets::to_string(created.value()));
        const auto path = meta ? meta->path : std::string();
        host.log(Severity::Info, "MCP: Created the material " + path, LogLink::asset(created.value().value, path));
        return ToolResult::json(Json::object({{"id", assets::to_string(created.value())}, {"path", path}, {"note", "A new file; deleting it is not an MCP tool's to do"}}));
    }

    ToolResult material_set(const Json &arguments) {
        const auto text = string_argument(arguments, "asset");
        const auto meta = find_asset(text);
        if (!meta) return ToolResult::error("No asset " + text + " in the project; assets_list names them");
        if (meta->type != assets::AssetType::Material) return ToolResult::error(meta->path + " is not a material");
        // A material is a file: a change would outlive Stop, unlike the running game's other changes.
        if (s.play_state() != PlayState::Editing) return ToolResult::error("A material cannot be changed in Play (it is a file, which Stop would not put back); call stop first");
        const auto current = s.material(meta->id);
        if (!current) return ToolResult::error(meta->path + " cannot be read");
        auto next = material_with(*current, string_argument(arguments, "text"));
        if (!next) return ToolResult::error(next.error().message);
        auto stem = meta->path.substr(meta->path.rfind('/') + 1);
        stem = stem.substr(0, stem.rfind('.'));
        return change("Edit Material " + stem, LogLink::asset(meta->id.value, meta->path), [&]() -> Result<Json> {
            if (auto saved = s.save_material(meta->id, next.value()); !saved) return saved.error();
            return Json::object({{"id", assets::to_string(meta->id)}, {"path", meta->path}, {"material", assets::write_material(next.value())}});
        });
    }

    static Json check_json(const Result<scripting::ScriptInfo> &checked) {
        if (!checked) {
            Json result = Json::object({{"ok", false}, {"error", checked.error().message}});
            if (const auto line = error_line(checked.error().message)) result.set("line", std::int64_t(*line));
            return result;
        }
        Json properties = Json::array();
        for (const auto &p : checked.value().properties)
            properties.push(Json::object({{"name", p.name}, {"type", scripting::to_string(scripting::type_of(p.default_value))}, {"default", script_value_json(p.default_value)}}));
        Json callbacks = Json::array();
        for (const auto &c : checked.value().callbacks) callbacks.push(c);
        return Json::object({{"ok", true}, {"properties", std::move(properties)}, {"callbacks", std::move(callbacks)}});
    }

    // What the script checker said, added to a result (Milestone 13): advice, so `ok` does not go by it. At most
    // max_findings, with how many more there are.
    static constexpr std::size_t max_findings = 100;
    static void add_findings(Json &result, const scripting::check::Checked &checked, std::size_t most = max_findings) {
        Json findings = Json::array();
        for (const auto &f : checked.findings) {
            if (findings.size() == most) break;
            findings.push(Json::object({{"line", std::int64_t(f.line)}, {"column", std::int64_t(f.column)}, {"code", f.code},
                                        {"severity", f.severity == scripting::check::Severity::Hint ? "hint" : "warning"}, {"message", f.message}, {"suggestion", f.suggestion}}));
        }
        if (checked.findings.size() > most) result.set("findings_left_out", std::uint64_t(checked.findings.size() - most));
        result.set("findings", std::move(findings));
        if (!checked.not_analysed.empty()) result.set("not_analysed", checked.not_analysed);
    }
    Json script_json(const Result<scripting::ScriptInfo> &checked, const std::string &text) const {
        Json result = check_json(checked);
        add_findings(result, s.script_findings(text));
        return result;
    }

    // Every script of the project as saved: those with an error or a finding, the errors first, then by path.
    ToolResult scripts_check(const Json &arguments) const {
        const auto limit = std::size_t(integer_argument(arguments, "limit", 200));
        auto scripts = s.check_project_scripts();
        std::ranges::stable_partition(scripts, [](const auto &script) { return !script.error.empty(); });
        std::size_t errors = 0, warnings = 0, hints = 0, clean = 0, listed = 0, left_out = 0;
        Json rows = Json::array();
        for (const auto &script : scripts) {
            const auto of_script = std::size_t(std::ranges::count(script.checked.findings, scripting::check::Severity::Warning, &scripting::check::Finding::severity));
            errors += !script.error.empty();
            warnings += of_script;
            hints += script.checked.findings.size() - of_script;
            if (script.error.empty() && script.checked.findings.empty() && script.checked.not_analysed.empty()) { ++clean; continue; }
            if (listed >= limit) { ++left_out; continue; }
            Json row = Json::object({{"path", script.path}, {"id", assets::to_string(script.id)}, {"ok", script.error.empty()}});
            if (!script.error.empty()) {
                row.set("error", script.error);
                if (const auto line = error_line(script.error)) row.set("line", std::int64_t(*line));
            }
            const auto most = std::min(max_findings, limit - listed);
            add_findings(row, script.checked, most);
            listed += std::max<std::size_t>(1, std::min(script.checked.findings.size(), most)); // A script with none takes a place too.
            rows.push(std::move(row));
        }
        Json result = Json::object({{"checked", std::uint64_t(scripts.size())}, {"clean", std::uint64_t(clean)}, {"errors", std::uint64_t(errors)},
                                    {"warnings", std::uint64_t(warnings)}, {"hints", std::uint64_t(hints)}, {"scripts", std::move(rows)}});
        if (left_out) result.set("scripts_left_out", std::uint64_t(left_out));
        return ToolResult::json(result);
    }

    static bool text_asset(assets::AssetType type) { return type == assets::AssetType::Script || type == assets::AssetType::AnimGraph || type == assets::AssetType::Object; }

    static bool plain_name(std::string_view name) { return !name.empty() && name.find_first_of("/\\:*?\"<>|.") == std::string_view::npos && name.size() <= 64; }

    // The path under Assets/ that script_write gives a new asset named `asset`, or empty: a script "Scripts/<name>.lua",
    // an animation graph "<folders>/<name>.animgraph" (Milestone 11) or an object file "<folders>/<name>.object", made by its extension.
    static std::string new_script_path(std::string wanted) {
        std::ranges::replace(wanted, '\\', '/');
        if (wanted.starts_with("Assets/")) wanted.erase(0, 7);
        if (wanted.ends_with(".animgraph") || wanted.ends_with(".object")) {
            const std::string_view path(wanted.data(), wanted.rfind('.'));
            std::size_t start = 0, parts = 0;
            while (true) {
                const auto end = path.find('/', start);
                if (!plain_name(path.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start)) || ++parts > 8) return {};
                if (end == std::string_view::npos) break;
                start = end + 1;
            }
            return wanted;
        }
        const auto name = wanted.starts_with("Scripts/") && wanted.ends_with(".lua") ? wanted.substr(8, wanted.size() - 12) : std::string();
        if (!plain_name(name)) return {};
        return "Scripts/" + name + ".lua";
    }
    static constexpr const char *new_asset_rule = "A new script is \"Scripts/<name>.lua\", a new animation graph \"<folder>/<name>.animgraph\" (\"Animation/Hero.animgraph\"), "
                                                  "a new object file \"<folder>/<name>.object\" (\"objects/chair.object\"), a new script test \"Tests/<name>.test\"";

    // What a graph's text gives: its start state, states with their clips, parameters, transitions, and with a model the
    // clips that model lacks.
    static Json graph_json(const EditorSession::GraphCheck &checked) {
        const auto &g = checked.graph;
        Json states = Json::array();
        for (const auto &state : g.states) {
            Json clips = Json::array();
            if (state.kind == assets::AnimStateKind::Clip) clips.push(state.clip);
            else
                for (const auto &point : state.points) clips.push(point.clip);
            Json entry = Json::object({{"name", state.name}, {"kind", state.kind == assets::AnimStateKind::Clip ? "clip" : "blend1d"}, {"clips", std::move(clips)}, {"loop", state.loop}});
            if (state.kind == assets::AnimStateKind::Blend1D) entry.set("parameter", state.param);
            states.push(std::move(entry));
        }
        Json parameters = Json::array();
        for (const auto &p : g.params) {
            Json entry = Json::object({{"name", p.name}, {"type", assets::to_string(p.type)}});
            if (p.source != assets::AnimParamSource::None) entry.set("from", assets::to_string(p.source));
            parameters.push(std::move(entry));
        }
        Json transitions = Json::array();
        for (const auto &transition : g.transitions) transitions.push(assets::write_animgraph_transition(transition));
        Json clips = Json::array();
        for (const auto &clip : checked.clips) clips.push(clip);
        Json result = Json::object({{"ok", true}, {"kind", "animgraph"}, {"start", g.start}, {"states", std::move(states)}, {"parameters", std::move(parameters)},
                                    {"transitions", std::move(transitions)}, {"clips", std::move(clips)}});
        if (!checked.model.empty()) {
            Json missing = Json::array();
            for (const auto &m : checked.missing) missing.push(m);
            result.set("model", checked.model);
            result.set("missing_clips", std::move(missing));
            if (!checked.missing.empty()) result.set("note", "The model has no clip of those names: such a state holds the rest pose when the graph is bound");
        }
        return result;
    }

    // An animation graph's text read as it would be saved: its error with the line, or what it holds.
    static Json graph_check_json(const Result<EditorSession::GraphCheck> &checked) {
        return checked ? graph_json(checked.value()) : text_error_json("animgraph", checked.error().message);
    }

    static Json text_error_json(const char *kind, const std::string &message) {
        Json result = Json::object({{"ok", false}, {"kind", kind}, {"error", message}});
        // "Invalid animation graph: line 7: ..."
        if (const auto at = message.find("line "); at != std::string::npos) {
            std::size_t end = at + 5;
            while (end < message.size() && end < at + 14 && message[end] >= '0' && message[end] <= '9') ++end;
            if (end > at + 5 && end < message.size() && message[end] == ':') {
                int line = 0;
                std::from_chars(message.data() + at + 5, message.data() + end, line);
                result.set("line", std::int64_t(line));
            }
        }
        return result;
    }

    // What an object file's text gives, for script_check, script_write and asset_info: with a model also the clips it lacks.
    static Json object_json(const assets::ObjectData &data) {
        const auto names = [](const auto &list) {
            Json out = Json::array();
            for (const auto &each : list) out.push(each.name);
            return out;
        };
        const auto texts = [](const std::vector<std::string> &list) {
            Json out = Json::array();
            for (const auto &each : list) out.push(each);
            return out;
        };
        Json states = Json::object({});
        for (const auto &state : data.states) states.set(state.name, texts(state.values));
        Json result = Json::object({{"ok", true}, {"kind", "object"}, {"name", data.name}, {"states", std::move(states)}});
        if (data.character) {
            Json postures = Json::array();
            for (const auto &posture : data.character->postures) postures.push(posture.name);
            result.set("character", Json::object({{"postures", std::move(postures)}}));
            return result;
        }
        Json parts = Json::array();
        for (const auto &part : data.parts) {
            Json entry = Json::object({{"name", part.name}, {"child", part.child}});
            if (!part.model.empty()) entry.set("model", part.model);
            parts.push(std::move(entry));
        }
        Json actions = Json::array();
        for (const auto &action : data.actions)
            actions.push(Json::object({{"id", action.id}, {"text", action.text}, {"does", action_sentence(data, action)}}));
        result.set("parts", std::move(parts));
        result.set("points", names(data.points));
        if (!data.places.empty()) result.set("places", names(data.places));
        if (!data.tags.empty()) result.set("tags", texts(data.tags));
        result.set("actions", std::move(actions));
        return result;
    }
    Json object_check_json(const Result<std::shared_ptr<const assets::ObjectData>> &checked, assets::AssetId model) const {
        if (!checked) return text_error_json("object", checked.error().message);
        const auto &data = *checked.value();
        Json result = object_json(data);
        const auto meta = model.is_null() ? std::nullopt : find_asset(assets::to_string(model));
        const auto has = meta ? s.model(AssetRef{meta->id.value, meta->path}) : nullptr;
        if (!has) return result;
        Json missing = Json::array();
        const auto needs = [&](const std::string &who, const std::string &clip) {
            if (!clip.empty() && std::ranges::find(has->clips, clip, &assets::AnimationClip::name) == has->clips.end()) missing.push(who + " plays '" + clip + "'");
        };
        for (const auto &action : data.actions)
            for (const auto *clip : {&action.enter, &action.loop, &action.leave}) needs("action '" + action.id + "'", *clip);
        if (data.character)
            for (const auto &reach : data.character->reaches) needs("reach '" + reach.name + "'", reach.clip);
        result.set("model", meta->path);
        result.set("missing_clips", std::move(missing));
        return result;
    }

    // The optional `model` of script_check: a model's path or hex id; null when not given.
    Result<assets::AssetId> model_argument(const Json &arguments) const {
        const Json *model = arguments.find("model");
        if (!model) return assets::AssetId{};
        const auto meta = find_asset(model->as_string());
        if (!meta) return fail(ErrorCode::NotFound, "No asset " + model->as_string() + " in the project; assets_list names the models");
        if (meta->type != assets::AssetType::Mesh) return fail(ErrorCode::InvalidArgument, meta->path + " is not a model");
        return meta->id;
    }

    ToolResult script_check(const Json &arguments) const {
        const auto text = string_argument(arguments, "asset");
        if (const auto test = test_path(text); !test.empty()) return ToolResult::json(test_json(test, string_argument(arguments, "text")));
        const auto meta = find_asset(text);
        const auto model = model_argument(arguments);
        if (!model) return ToolResult::error(model.error().message);
        if (!meta) {
            // A script or graph script_write would make: checked under the name it will have, so it can be checked first.
            const auto path = new_script_path(text);
            if (path.empty()) return ToolResult::error("No asset " + text + " in the project; assets_list names them. " + new_asset_rule);
            const bool graph = path.ends_with(".animgraph"), object = path.ends_with(".object");
            if (!graph && !object && !model.value().is_null()) return ToolResult::error("model is for animation graphs and object files: a script names no clips");
            Json result = graph ? graph_check_json(s.check_graph(string_argument(arguments, "text"), model.value()))
                          : object ? object_check_json(s.check_object({}, string_argument(arguments, "text")), model.value())
                                : script_json(s.check_new_script(path, string_argument(arguments, "text")), string_argument(arguments, "text"));
            result.set("new", true);
            // A graph's note on missing clips is kept: both are said.
            std::string note = path + " is not made yet: script_write creates it";
            if (const Json *before = result.find("note")) note = before->as_string() + ". " + note;
            result.set("note", note);
            return ToolResult::json(result);
        }
        if (meta->type == assets::AssetType::AnimGraph) return ToolResult::json(graph_check_json(s.check_graph(string_argument(arguments, "text"), model.value())));
        if (meta->type == assets::AssetType::Object) return ToolResult::json(object_check_json(s.check_object(meta->id, string_argument(arguments, "text")), model.value()));
        if (meta->type != assets::AssetType::Script) return ToolResult::error(meta->path + " is not a script, an animation graph or an object file");
        if (!model.value().is_null()) return ToolResult::error("model is for animation graphs and object files: a script names no clips");
        return ToolResult::json(script_json(s.check_script(meta->id, string_argument(arguments, "text")), string_argument(arguments, "text")));
    }

    // A script test: a file of the project, not an asset.
    ToolResult test_write(const std::string &test, const Json &arguments) {
        const auto text = string_argument(arguments, "text");
        const auto file = project_path(test);
        if (!file) return ToolResult::error(file.error().message);
        std::error_code ec;
        const bool there = std::filesystem::exists(file.value(), ec);
        std::string previous;
        if (there) {
            const Json *confirm = arguments.find("confirm");
            if (!(confirm && confirm->as_bool())) return ToolResult::error(test + " exists: call script_write again with confirm: true to overwrite it (its old text comes back in the result)");
            auto old = read_text_file(file.value());
            if (!old) return ToolResult::error(old.error().message);
            previous = std::move(old.value());
        }
        Json result = test_json(test, text);
        if (*result.find("ok") != Json(true)) {
            auto refused = ToolResult::json(result);
            refused.is_error = true;
            return refused;
        }
        std::filesystem::create_directories(file.value().parent_path(), ec);
        if (auto saved = write_text_file(file.value(), text); !saved) return ToolResult::error(saved.error().message);
        host.log(Severity::Info, "MCP: Saved the script test " + test);
        result.set("path", test);
        if (there) result.set("previous_text", previous);
        else result.set("created", true);
        result.set("note", "tests_run plays it, from the files as saved: scene_save first");
        return ToolResult::json(result);
    }

    // An object file: checked, then written as it is.
    ToolResult object_write(const std::optional<assets::AssetMetadata> &there, std::string path, const std::string &text, const std::string &previous) {
        const auto checked = s.check_object(there ? there->id : assets::AssetId{}, text);
        Json result = object_check_json(checked, {});
        if (!checked) {
            auto refused = ToolResult::json(result);
            refused.is_error = true;
            return refused;
        }
        if (auto free = s.not_stopped(); !free) return ToolResult::error(free.error().message);
        auto id = there ? there->id : assets::AssetId{};
        const auto position = s.history_position();
        if (there) {
            if (auto saved = s.save_object(id, text); !saved) return ToolResult::error(saved.error().message);
        } else {
            auto made = s.create_object(path, text);
            if (!made) return ToolResult::error(made.error().message);
            id = made.value();
            if (const auto meta = find_asset(assets::to_string(id))) path = meta->path; // Under a free name, which may be another.
        }
        host.log(Severity::Info, "MCP: Saved the object file " + path, LogLink::script(id.value, path, 0));
        result.set("id", assets::to_string(id));
        result.set("path", path);
        const std::string in_play = s.play_state() != PlayState::Editing ? ". The running game goes by it from its next tick" : "";
        if (!there) {
            result.set("created", true);
            result.set("note", "entity_create with \"object\" places it, asset_assign gives it to an entity that is there" + in_play);
        } else {
            result.set("previous_text", previous);
            if (s.history_position() > position) {
                const auto label = "MCP: Edit Object " + path.substr(path.rfind('/') + 1);
                s.rename_latest_step(label);
                result.set("undo_step", label);
            }
            if (!in_play.empty()) result.set("note", in_play.substr(2));
        }
        if (s.play_state() == PlayState::Editing) {
            Json problems = Json::array(); // Of those in the open scene that use it.
            const auto found = interaction_findings(s);
            for (const auto entity : s.scene().with<InteractComponent>())
                if (s.scene().view(entity)->get<InteractComponent>()->object.id == id.value)
                    for (const auto &problem : found)
                        if (problem.entity == entity) problems.push(Json::object({{"entity", std::uint64_t(entity)}, {"problem", problem.what}}));
            result.set("problems", std::move(problems));
        }
        return ToolResult::json(result);
    }

    ToolResult script_write(const Json &arguments) {
        const auto asset = string_argument(arguments, "asset");
        const auto text = string_argument(arguments, "text");
        if (const auto test = test_path(asset); !test.empty()) return test_write(test, arguments);
        auto meta = find_asset(asset);
        std::string previous;
        bool created = false;
        if (!meta && new_script_path(asset).ends_with(".object")) {
            const auto path = new_script_path(asset);
            const std::u8string file(reinterpret_cast<const char8_t *>(path.data()), path.size());
            if (auto inside = project_path(utf8(s.asset_folder() / std::filesystem::path(file))); !inside) return ToolResult::error(inside.error().message);
            return object_write(std::nullopt, path, text, {});
        }
        if (!meta && new_script_path(asset).ends_with(".animgraph")) {
            // A new graph: checked, then written as it is.
            const auto path = new_script_path(asset);
            const std::u8string file(reinterpret_cast<const char8_t *>(path.data()), path.size());
            if (auto inside = project_path(utf8(s.asset_folder() / std::filesystem::path(file))); !inside) return ToolResult::error(inside.error().message);
            const auto checked = s.check_graph(text);
            if (!checked) {
                auto result = ToolResult::json(graph_check_json(checked));
                result.is_error = true;
                return result;
            }
            auto made = s.create_graph(path, text);
            if (!made) return ToolResult::error(made.error().message);
            meta = find_asset(assets::to_string(made.value()));
            if (!meta) return ToolResult::error("The new animation graph could not be found in the asset catalogue");
            host.log(Severity::Info, "MCP: Saved the animation graph " + meta->path, LogLink::script(meta->id.value, meta->path, 0));
            Json result = graph_json(checked.value());
            result.set("id", assets::to_string(meta->id));
            result.set("path", meta->path);
            result.set("created", true);
            result.set("note", "Give it to an Animator with asset_assign, or entity_set's \"graph\" line");
            return ToolResult::json(result);
        }
        if (!meta) {
            // A new script: Scripts/<name>.lua, made from the template first, then written over.
            const auto path = new_script_path(asset);
            if (path.empty())
                return ToolResult::error("No script " + asset + " in the project. " + std::string(new_asset_rule) + ", the name without dots");
            const auto name = path.substr(8, path.size() - 12);
            if (auto inside = project_path(utf8(s.asset_folder() / "Scripts" / (name + ".lua"))); !inside) return ToolResult::error(inside.error().message);
            auto made = s.create_script(name);
            if (!made) return ToolResult::error(made.error().message);
            created = true;
            meta = find_asset(assets::to_string(made.value()));
            if (!meta) return ToolResult::error("The new script could not be found in the asset catalogue");
        } else {
            if (!text_asset(meta->type)) return ToolResult::error(meta->path + " is not a script, an animation graph or an object file");
            const Json *confirm = arguments.find("confirm");
            if (!(confirm && confirm->as_bool())) return ToolResult::error(meta->path + " exists: call script_write again with confirm: true to overwrite it (its old text comes back in the result)");
            auto old = s.script_text(meta->id);
            if (!old) return ToolResult::error(old.error().message);
            previous = std::move(old.value());
        }
        if (meta->type == assets::AssetType::Object) return object_write(meta, meta->path, text, previous);
        if (meta->type == assets::AssetType::AnimGraph) {
            // Checked before it is written: a graph that does not read is not saved.
            const auto checked = s.check_graph(text);
            if (!checked) {
                auto result = ToolResult::json(graph_check_json(checked));
                result.is_error = true;
                return result;
            }
            if (auto saved = s.save_script(meta->id, text); !saved) return ToolResult::error(saved.error().message);
            host.log(Severity::Info, "MCP: Saved the animation graph " + meta->path, LogLink::script(meta->id.value, meta->path, 0));
            Json result = graph_json(checked.value());
            result.set("id", assets::to_string(meta->id));
            result.set("path", meta->path);
            result.set("previous_text", previous);
            result.set("note", s.play_state() != PlayState::Editing ? "Saved; the animators using it start it again from the next frame, in Play too"
                                                                      : "Saving writes the file; it is not an undo step. previous_text is what it held");
            return ToolResult::json(result);
        }
        // Checked before it is written: a script that does not compile is not saved.
        const auto checked = s.check_script(meta->id, text);
        if (!checked) {
            auto result = ToolResult::json(script_json(checked, text));
            result.is_error = true;
            if (created) result.content.front().text += "\nThe new script " + meta->path + " was made from the template and kept; fix the text and call script_write with confirm: true.";
            return result;
        }
        if (auto saved = s.save_script(meta->id, text); !saved) return ToolResult::error(saved.error().message);
        host.log(Severity::Info, "MCP: Saved the script " + meta->path, LogLink::script(meta->id.value, meta->path, 0));
        Json result = script_json(checked, text);
        result.set("id", assets::to_string(meta->id));
        result.set("path", meta->path);
        if (created) result.set("created", true);
        else result.set("previous_text", previous);
        if (s.play_state() != PlayState::Editing) result.set("note", s.script_stop() ? "Saved; the running scripts reload it once the stopped tick has ended" : "Saved; the running scripts reload it");
        else result.set("note", "Saving writes the file; it is not an undo step. previous_text is what it held");
        return ToolResult::json(result);
    }

    ToolResult command_run(const Json &arguments) {
        const auto id = string_argument(arguments, "id");
        const auto *registry = host.registry();
        const CommandInfo *info = nullptr;
        if (registry) {
            if (const auto *command = registry->find(id)) info = &command->info;
        }
        static const auto table = default_command_table();
        CommandInfo fallback;
        if (!info)
            for (const auto &entry : table)
                if (entry.id == id) { fallback = entry; info = &fallback; }
        if (!info) return ToolResult::error("No command " + id + "; commands_list names them");
        if (const auto why = refusal(*info)) return ToolResult::error("command_run does not run " + id + ": " + *why);
        if (auto free = s.not_stopped(); !free && !runs_while_stopped(id)) return ToolResult::error(free.error().message);
        if (!registry) return ToolResult::error("This editor has no commands to run");
        if (!registry->enabled(id)) return ToolResult::error(id + " cannot run now (commands_list says which can)");
        return change(info->label, {}, [&]() -> Result<Json> {
            if (!registry->run(id)) return fail(ErrorCode::InvalidState, id + " did not run");
            return Json::object({{"ran", id}});
        }, "Ran in Play: what it changed in the scene is the running game's and gone at Stop; what it changed in files or "
           "assets stays (undo_step, when given, is the editor's step for it)");
    }

    // ---- Play ----

    std::string phase_text() const {
        const auto *game = s.shown_game();
        return game ? gameplay::to_string(game->phase()) : "none";
    }

    Json play_json() const {
        auto result = Json::object({{"play_state", play_state_name(s.play_state())}, {"runtime_ticks", std::uint64_t(s.runtime_ticks())}, {"game_phase", phase_text()}});
        if (s.script_stop()) { // The last of the ticks is then unfinished.
            result.set("stopped_at", s.script_stop_text());
            result.set("stopped", stop_json());
        }
        return result;
    }

    // What a stop adds to a line of the Message Log about what led to it, so that it is there however soon the script goes on.
    std::string stop_note() {
        if (!s.script_stop()) return {};
        host.stop_logged();
        return ", stopped at " + s.script_stop_line();
    }

    ToolResult play() {
        const bool was_editing = s.play_state() == PlayState::Editing;
        if (s.play_state() == PlayState::Playing) return ToolResult::json(play_json());
        if (auto played = s.play(); !played) return ToolResult::error(played.error().message);
        // As the viewport's Play button: the game starts with Play.
        if (auto *game = s.game(); game && game->phase() == gameplay::GamePhase::Ready) game->start();
        host.log(Severity::Info, was_editing ? "MCP: Play" : "MCP: Resume");
        return ToolResult::json(play_json());
    }

    ToolResult stop() {
        if (auto stopped = s.stop(); !stopped) return ToolResult::error(stopped.error().message);
        host.log(Severity::Info, "MCP: Stop");
        return ToolResult::json(play_json());
    }

    ToolResult pause() {
        if (auto paused = s.pause(); !paused) return ToolResult::error(paused.error().message);
        host.log(Severity::Info, "MCP: Pause");
        return ToolResult::json(play_json());
    }

    // `ticks` fixed ticks of the game running, all at once, each after `before_tick(tick)`: one fixed step of update()
    // each, as the editor's loop runs Play, then the camera follows the player as that loop has it do. A paused game is
    // resumed for them (a paused game takes no input and its rules wait) and paused again after; `stay_paused` pauses a
    // playing one after too.
    // `enough`, asked after each tick, ends them early.
    Result<int> run_ticks(int ticks, bool stay_paused, const std::function<void(int)> &before_tick, const std::function<bool()> &enough = {}) {
        if (s.play_state() == PlayState::Editing) return fail(ErrorCode::InvalidState, "Nothing is playing: call play first");
        const bool was_paused = s.play_state() == PlayState::Paused;
        if (was_paused)
            if (auto resumed = s.play(); !resumed) return resumed.error();
        int done = 0;
        for (; done < ticks && s.play_state() == PlayState::Playing; ++done) {
            if (before_tick) before_tick(done);
            const auto before = s.runtime_ticks();
            s.update(EditorSession::fixed_step);
            if (s.script_stop()) { // In a script, half way: the rest is up to whoever continues it.
                if (was_paused || stay_paused) s.pause_when_finished();
                return done;
            }
            if (auto *game = s.game()) game->update_view();
            if (s.runtime_ticks() == before && !s.physics_error().empty()) break; // A physics failure paused the run.
            if (enough && enough()) { ++done; break; }
        }
        if ((was_paused || stay_paused) && s.play_state() == PlayState::Playing)
            if (auto paused = s.pause(); !paused) return paused.error();
        if (!s.physics_error().empty()) return fail(ErrorCode::InvalidState, "The run stopped: " + s.physics_error());
        return done;
    }

    // ---- Interactive objects (Milestone 14, slice 5b) ----

    // The entity a text names: an object's key, an id, or a name no other has.
    Result<EntityId> interactive(const std::string &text) const {
        const auto &scene = s.scene();
        if (text.empty()) return fail(ErrorCode::InvalidArgument, "It needs a key, a name or an id; interactions_list has them");
        if (const auto id = scene.find_by_key(text)) return id;
        std::uint64_t number = 0;
        const auto read = std::from_chars(text.data(), text.data() + text.size(), number);
        if (read.ec == std::errc() && read.ptr == text.data() + text.size() && scene.contains(EntityId(number))) return EntityId(number);
        std::vector<EntityId> named;
        for (const auto id : scene.with<InteractComponent>())
            if (scene.view(id)->name() == text) named.push_back(id);
        if (named.size() == 1) return named.front();
        if (!named.empty()) return fail(ErrorCode::InvalidArgument, std::to_string(named.size()) + " interactive objects are called \"" + text + "\": give the key or the id");
        std::string keys;
        std::size_t count = 0;
        for (const auto id : scene.with<InteractComponent>())
            if (const auto &key = scene.view(id)->get<InteractComponent>()->key; !key.empty() && ++count <= 20) keys += (keys.empty() ? "" : ", ") + key;
        if (count > 20) keys += " and " + std::to_string(count - 20) + " more";
        return fail(ErrorCode::NotFound, "No interactive object is \"" + text + "\"" + (keys.empty() ? std::string("; the scene has none with a key") : "; the keys are " + keys));
    }
    // The character asked about: the one named, else the played one, else the first.
    Result<EntityId> actor_of(const Json &arguments, gameplay::Game *game) const {
        const auto people = game ? game->characters() : std::vector<EntityId>{};
        const auto text = string_argument(arguments, "actor");
        if (text.empty()) {
            if (game && game->controlled()) return game->controlled();
            if (!people.empty()) return people.front();
            return fail(ErrorCode::NotFound, "The scene has nobody to do it: it needs a character, an entity with a character_mover behavior and a capsule");
        }
        std::vector<EntityId> named;
        std::string names;
        for (const auto id : people) {
            const auto name = name_of(id);
            names += (names.empty() ? "" : ", ") + name;
            const auto view = s.scene().view(id);
            const auto *interact = view ? view->get<InteractComponent>() : nullptr;
            if (std::to_string(id) == text) return id;
            if (name == text || (interact && !interact->key.empty() && interact->key == text)) named.push_back(id);
        }
        if (named.size() == 1) return named.front();
        return fail(ErrorCode::NotFound, (named.empty() ? "No character is \"" : "Several characters are \"") + text + "\"; the characters are " + (names.empty() ? std::string("none") : names));
    }
    // The action's text as a list of the file's, for a name that is none.
    static std::string action_names(const assets::ObjectData &data) {
        std::vector<std::string> names;
        for (const auto &action : data.actions) names.push_back(action.id);
        return joined(names);
    }
    static Json activity_json(const gameplay::InteractionActivity &a) {
        if (!a.object) return Json();
        Json out = Json::object({{"object", a.key.empty() ? std::to_string(a.object) : a.key}, {"action", a.action}, {"step", gameplay::to_string(a.step)}, {"ticks", a.ticks}});
        if (!a.then.empty()) out.set("then", a.then);
        if (a.leaving) out.set("leaving", true);
        return out;
    }
    Json actor_json(const gameplay::Interactions &things, EntityId id) const {
        const auto actor = things.actor(id);
        Json out = Json::object({{"id", std::uint64_t(id)}, {"name", name_of(id)}, {"posture", actor.posture}, {"body", activity_json(actor.body)}, {"hands", activity_json(actor.hands)}});
        const auto held = [&](EntityId thing) {
            if (!thing) return Json();
            const auto view = s.scene().view(thing);
            const auto *interact = view ? view->get<InteractComponent>() : nullptr;
            return Json(interact && !interact->key.empty() ? interact->key : std::to_string(thing));
        };
        out.set("left_hand", held(actor.holding[0]));
        out.set("right_hand", held(actor.holding[1]));
        return out;
    }
    static Json place_json(const WorldTransform &w, bool turned) {
        const auto &m = w.matrix;
        Json out = Json::object({{"at", vec3(rounded(m[12], 1000), rounded(m[13], 1000), rounded(m[14], 1000))}});
        if (turned) out.set("yaw", rounded(std::atan2(m[8], m[10]) * 180 / std::numbers::pi, 10));
        return out;
    }

    ToolResult interactions_list(const Json &arguments) {
        const bool playing = s.play_state() != PlayState::Editing;
        std::vector<EntityId> objects;
        for (const auto id : s.scene().with<InteractComponent>()) {
            const auto data = s.object_data(id);
            if (!data || !data->character) objects.push_back(id); // One whose file does not read is listed, to say so.
        }
        if (arguments.find("object")) {
            const auto one = interactive(string_argument(arguments, "object"));
            if (!one) return ToolResult::error(one.error().message);
            if (std::ranges::find(objects, one.value()) == objects.end()) return ToolResult::error(name_of(one.value()) + " is no object that can be used" + (s.scene().view(one.value())->get<InteractComponent>() ? ": its file says what a character is like" : ": it has no Interactive Object component"));
            objects = {one.value()};
        }
        const auto where = [&](EntityId id) {
            const auto w = s.scene().world_transform(id);
            return w ? glm::dvec3(w->matrix[12], w->matrix[13], w->matrix[14]) : glm::dvec3(0);
        };
        const Json *near_to = arguments.find("near");
        glm::dvec3 centre(0);
        if (near_to) {
            const auto v = vec3_argument(*near_to);
            centre = {v.x, v.y, v.z};
            if (const Json *radius = arguments.find("radius")) std::erase_if(objects, [&](EntityId id) { return glm::length(where(id) - centre) > radius->as_number(); });
            std::ranges::stable_sort(objects, {}, [&](EntityId id) { return glm::length(where(id) - centre); });
        } else if (arguments.find("radius"))
            return ToolResult::error("radius needs near: the point it is measured from");
        // While editing, a game started now is asked; in Play the one that runs.
        std::unique_ptr<runtime::PlaySession> tried;
        Json result = Json::object({{"play_state", play_state_name(s.play_state())}, {"total", std::uint64_t(objects.size())}});
        if (!playing && gameplay::Interactions::wanted(s.scene())) {
            auto started = try_scene(s);
            if (started) tried = std::move(started.value());
            else result.set("scene_problem", started.error().message);
        }
        const auto *run = playing ? s.play_session() : tried.get();
        auto *things = run ? run->interactions() : nullptr;
        auto *game = playing ? const_cast<gameplay::Game *>(s.shown_game()) : tried ? tried->game() : nullptr;
        EntityId actor = 0;
        if (things) {
            const auto asked = actor_of(arguments, game);
            if (!asked && arguments.find("actor")) return ToolResult::error(asked.error().message);
            if (asked) actor = asked.value();
            else result.set("nobody", asked.error().message);
        }
        const auto problems = run ? run->interaction_findings() : std::vector<gameplay::InteractionProblem>{};
        const auto cursor = std::size_t(integer_argument(arguments, "cursor", 0));
        const auto end = std::min(objects.size(), cursor + std::size_t(integer_argument(arguments, "limit", 20)));
        // A paused game would say no to everything: it is asked as if it went on.
        const bool resumed = playing && game && game->phase() == gameplay::GamePhase::Paused;
        if (resumed) game->resume();
        Json page = Json::array();
        for (auto i = std::min(cursor, end); i < end; ++i) {
            const auto id = objects[i];
            const auto view = s.scene().view(id);
            const auto &interact = *view->get<InteractComponent>();
            std::string why;
            const auto data = things && things->data(id) ? things->data(id) : s.object_data(id, &why);
            const auto at = where(id);
            Json entry = Json::object({{"id", std::uint64_t(id)}, {"name", view->name()}, {"key", interact.key}, {"object", interact.object.path}, {"at", vec3(rounded(at.x, 1000), rounded(at.y, 1000), rounded(at.z, 1000))}});
            if (near_to) entry.set("distance", rounded(glm::length(at - centre), 1000));
            if (!data) {
                entry.set("object_error", why);
                page.push(std::move(entry));
                continue;
            }
            Json states = Json::object({});
            for (const auto &state : data->states) {
                auto value = things ? things->state(id, state.name) : std::nullopt;
                if (!value) {
                    const auto own = std::ranges::find(interact.states, state.name, &ObjectStateValue::state);
                    value = own != interact.states.end() ? own->value : state.values.front();
                }
                states.set(state.name, *value);
            }
            entry.set("states", std::move(states));
            if (things) {
                if (const auto held = things->held(id)) entry.set("held_by", Json::object({{"actor", name_of(held->actor)}, {"hand", held->hand == 0 ? "left" : "right"}}));
                else if (const auto lies = things->lies_in(id)) entry.set("lies_in", Json::object({{"object", name_of(lies->object)}, {"place", lies->place}}));
            }
            const auto spots = [&](const auto &list, bool places) {
                Json out = Json::object({});
                for (const auto &spot : list)
                    if (const auto world = s.spot_world({id, spot.name, places})) out.set(spot.name, place_json(*world, spot.rotation.has_value()));
                return out;
            };
            if (!data->points.empty()) entry.set("points", spots(data->points, false));
            if (!data->places.empty()) entry.set("places", spots(data->places, true));
            Json actions = Json::array();
            for (const auto &action : data->actions) {
                Json row = Json::object({{"id", action.id}, {"text", action.text}});
                if (things && actor) {
                    const auto answer = things->can(actor, id, action.id);
                    row.set("can", bool(answer));
                    if (!answer) {
                        row.set("reason", gameplay::to_string(answer.refusal));
                        row.set("why", why_not(*things, actor, id, action.id, answer));
                    }
                }
                actions.push(std::move(row));
            }
            entry.set("actions", std::move(actions));
            entry.set("problems", problems_json(problems, id));
            page.push(std::move(entry));
        }
        if (resumed) game->pause();
        result.set("cursor", end < objects.size() ? Json(std::uint64_t(end)) : Json());
        if (actor) result.set("asked_for", name_of(actor));
        if (things) {
            Json people = Json::array();
            for (const auto id : game ? game->characters() : std::vector<EntityId>{}) people.push(actor_json(*things, id));
            result.set("actors", std::move(people));
        }
        result.set("objects", std::move(page));
        // Of the characters and of the scene as a whole.
        Json others = Json::array();
        for (const auto &problem : problems) {
            const auto data = problem.entity ? s.object_data(problem.entity) : nullptr;
            if (!problem.entity || (data && data->character)) others.push(problem.text());
        }
        result.set("problems", std::move(others));
        if (things && !playing) result.set("note", "Asked of a game started now, without its scripts");
        return ToolResult::json(result);
    }

    // Why an action is refused, in the tools' words: the engine's sentence names a script's way to break one off.
    template <typename Answer> static std::string why_not(gameplay::Interactions &things, EntityId actor, EntityId object, const std::string &action, const Answer &answer) {
        auto why = things.explain(actor, object, action, answer);
        if (why.empty()) why = answer.text;
        constexpr std::string_view of_scripts = "engine.interact.cancel(actor)";
        if (const auto at = why.find(of_scripts); at != std::string::npos) why.replace(at, of_scripts.size(), "break it off: interaction_use with leave: true");
        return why;
    }

    using ObjectStates = std::map<std::pair<EntityId, std::string>, std::string>;
    ObjectStates states_now(const gameplay::Interactions &things) const {
        ObjectStates out;
        for (const auto id : s.scene().with<InteractComponent>())
            if (const auto data = things.data(id))
                for (const auto &state : data->states)
                    if (const auto value = things.state(id, state.name)) out[{id, state.name}] = *value;
        return out;
    }
    Json changed_states(const ObjectStates &before, const ObjectStates &after) const {
        Json list = Json::array();
        for (const auto &[which, value] : after) {
            const auto was = before.find(which);
            if (was != before.end() && was->second == value) continue;
            const auto view = s.scene().view(which.first);
            const auto *interact = view ? view->get<InteractComponent>() : nullptr;
            list.push(Json::object({{"object", interact && !interact->key.empty() ? interact->key : name_of(which.first)}, {"state", which.second},
                                    {"from", was == before.end() ? Json() : Json(was->second)}, {"to", value}}));
        }
        return list;
    }

    // The running game's interactions, or why there are none.
    Result<gameplay::Interactions *> running_things() const {
        const auto *run = s.play_session();
        if (s.play_state() == PlayState::Editing || !run) return fail(ErrorCode::InvalidState, "Nothing is playing: call play first; interaction_preview shows an action while editing");
        if (!run->interactions()) return fail(ErrorCode::InvalidState, "The running scene has no interactive objects");
        return run->interactions();
    }

    ToolResult interaction_use(const Json &arguments) {
        using Step = gameplay::InteractionStep;
        const auto running = running_things();
        if (!running) return ToolResult::error(running.error().message);
        auto &things = *running.value();
        const auto asked = actor_of(arguments, s.game());
        if (!asked) return ToolResult::error(asked.error().message);
        const auto actor = asked.value();
        const Json *leave_argument = arguments.find("leave");
        const bool leaving = leave_argument && leave_argument->as_bool();
        const auto action = string_argument(arguments, "action");
        if (leaving == (arguments.find("object") || arguments.find("action"))) return ToolResult::error(leaving ? "leave goes without object and action: the character gets out of what it is in" : "interaction_use needs an object and an action, or leave");
        const auto before = states_now(things);
        // A paused game goes on for it, as for step.
        const bool was_paused = s.play_state() == PlayState::Paused;
        if (was_paused)
            if (auto resumed = s.play(); !resumed) return ToolResult::error(resumed.error().message);
        const auto refused = [&](std::string why) {
            if (was_paused) (void)s.pause();
            return ToolResult::error(std::move(why));
        };
        EntityId object = 0;
        std::string done_to;
        if (leaving) {
            const auto now = things.actor(actor);
            const auto &latest = now.hands.object && (!now.body.object || now.hands.request > now.body.request) ? now.hands : now.body;
            object = latest.object;
            if (!object || !things.leave(actor)) return refused(name_of(actor) + " is in nothing that can be left");
            done_to = "Leave " + name_of(object);
        } else {
            const auto found = interactive(string_argument(arguments, "object"));
            if (!found) return refused(found.error().message);
            object = found.value();
            const auto data = things.data(object);
            if (!data) return refused(name_of(object) + " is no interactive object with a file that can be read");
            if (!data->action(action)) return refused("\"" + action + "\" is no action of " + name_of(object) + "; its actions are " + action_names(*data));
            if (const auto begun = things.use(actor, object, action); !begun)
                return refused("Not begun (" + std::string(gameplay::to_string(begun.refusal)) + "): " + why_not(things, actor, object, action, begun));
            done_to = "Use " + name_of(object) + ": " + action;
        }
        Json steps = Json::array();
        std::string step_name, step_action;
        std::int64_t step_ticks = 0;
        const auto close_step = [&] {
            if (step_ticks) steps.push(Json::object({{"step", step_name}, {"action", step_action}, {"ticks", step_ticks}}));
            step_ticks = 0;
        };
        const char *outcome = "running";
        const auto was = things.actor(actor).last;
        const auto look = [&] {
            // Whoever walks to a thing for the hands does so with the body.
            const auto *run = s.play_session();
            const auto *now_things = run ? run->interactions() : nullptr;
            if (now_things != &things) { // A script loaded another scene.
                outcome = "gone";
                return true;
            }
            const auto now = things.actor(actor);
            const auto &at = now.hands.object == object ? now.hands : now.body;
            if (at.object != object || at.step == Step::None) {
                // `last` is of what was asked before while nothing new was refused or broken off.
                outcome = now.last || (leaving && now.last.refusal == was.refusal && now.last.text == was.text) ? "done" : "failed";
                return true;
            }
            if (leaving && at.step == Step::Loop && !at.leaving) { // There was no room to get up, so it stays.
                outcome = "failed";
                return true;
            }
            if (const std::string name = gameplay::to_string(at.step); name != step_name || at.action != step_action) {
                close_step();
                step_name = name;
                step_action = at.action;
            }
            ++step_ticks;
            if (!leaving && at.step == Step::Loop && at.action == action && !at.leaving) {
                outcome = "stays";
                return true;
            }
            return false;
        };
        const auto ran = run_ticks(int(integer_argument(arguments, "ticks", 1500)), was_paused, [&](int) { s.set_game_input({}); }, look);
        close_step();
        if (!ran) return ToolResult::error(ran.error().message);
        const bool gone = std::string_view(outcome) == "gone";
        if (s.script_stop()) outcome = "stopped";
        host.log(Severity::Info, "MCP: " + done_to + ", " + outcome + " after " + std::to_string(ran.value()) + " ticks" + stop_note());
        Json result = Json::object({{"object", gone ? Json() : Json(name_of(object))}, {"action", leaving ? "leave" : action}, {"outcome", outcome}, {"ticks", std::int64_t(ran.value())}, {"steps", std::move(steps)}});
        if (gone) result.set("note", "Another scene was loaded meanwhile");
        else {
            if (std::string_view(outcome) == "failed") {
                const auto last = things.actor(actor).last;
                result.set("reason", gameplay::to_string(last.refusal));
                result.set("why", last.text);
            }
            result.set("changed", changed_states(before, states_now(things)));
            result.set("actor", actor_json(things, actor));
        }
        if (std::string_view(outcome) == "stopped") result.set("note", "stopped at " + s.script_stop_text() + ". The action is not over: debug_continue, then step; interactions_list says how far it is");
        else if (std::string_view(outcome) == "stays") result.set("note", "leave: true gets the character out of it");
        else if (std::string_view(outcome) == "running") result.set("note", "Not over yet: step goes on with it, interactions_list says how far it is");
        const Json play = play_json();
        for (std::size_t i = 0; i < play.size(); ++i) result.set(play.key(i), play[i]);
        return ToolResult::json(result);
    }

    ToolResult interaction_set(const Json &arguments) {
        const auto running = running_things();
        if (!running) return ToolResult::error(running.error().message);
        auto &things = *running.value();
        const auto found = interactive(string_argument(arguments, "object"));
        if (!found) return ToolResult::error(found.error().message);
        const auto object = found.value();
        const auto data = things.data(object);
        if (!data) return ToolResult::error(name_of(object) + " is no interactive object with a file that can be read");
        const auto name = string_argument(arguments, "state"), value = string_argument(arguments, "value");
        const auto *state = data->state(name);
        if (!state) return ToolResult::error("\"" + name + "\" is no state of " + name_of(object) + "; its states are " + joined(state_names(*data)));
        if (!state->has(value)) return ToolResult::error("\"" + value + "\" is no value of " + name + "; its values are " + joined(state->values));
        const Json *at_once = arguments.find("at_once");
        const bool now = at_once && at_once->as_bool();
        const auto before = states_now(things);
        if (!things.set_state(object, name, value, now)) return ToolResult::error(name + " of " + name_of(object) + " cannot be set now");
        host.log(Severity::Info, "MCP: Set " + name + " of " + name_of(object) + " to " + value, LogLink::entity(object, name_of(object)));
        Json result = Json::object({{"object", name_of(object)}, {"state", name}, {"value", value}, {"changed", changed_states(before, states_now(things))}});
        if (!now) result.set("note", "Its parts move in the ticks that follow: step runs them in a paused game");
        return ToolResult::json(result);
    }

    static double cm(double metres) { return rounded(metres * 100, 10); }
    Json solid_json(EntityId id) const { return Json::object({{"id", std::uint64_t(id)}, {"name", name_of(id)}}); }

    // What is measured of one moment.
    Json fit_json(const InteractionPreview::Measure &m) const {
        if (!m.fit) return Json();
        static constexpr const char *sides[] = {"left", "right"};
        Json hands = Json::object({}), feet = Json::object({}), in = Json::array();
        for (std::size_t i = 0; i < 2; ++i) {
            const auto &hand = m.fit->hands[i];
            if (!m.grips[i].empty()) hands.set(sides[i], Json::object({{"on", m.grips[i]}, {"palm_to_grip_cm", cm(hand.off)}, {"reach_left_cm", cm(hand.left_over)}}));
            if (const auto &foot = m.fit->feet[i]) feet.set(sides[i], Json::object({{"above_cm", cm(foot->above)}, {"over", solid_json(foot->entity)}}));
        }
        for (const auto &each : m.fit->in) in.push(Json::object({{"limb", each.limb}, {"into", solid_json(each.entity)}, {each.whole ? "at_least_cm" : "cm", cm(each.depth)}}));
        Json out = Json::object({{"hands_on_grips", std::move(hands)}, {"feet", std::move(feet)}});
        if (const auto &hips = m.fit->hips) out.set("hips", Json::object({{"above_cm", cm(hips->above)}, {"over", solid_json(hips->entity)}}));
        out.set("body_goes_into", std::move(in));
        return out;
    }

    ToolResult interaction_preview(const Json &arguments) {
        if (auto free = s.not_stopped(); !free) return ToolResult::error(free.error().message);
        if (s.play_state() != PlayState::Editing) return ToolResult::error("A preview is made while editing: call stop first, or interaction_use to do it in the running game");
        const auto found = interactive(string_argument(arguments, "object"));
        if (!found) return ToolResult::error(found.error().message);
        const auto object = found.value();
        const auto action = string_argument(arguments, "action");
        std::string why;
        const auto data = s.object_data(object, &why);
        if (!data) return ToolResult::error(name_of(object) + (s.scene().view(object)->get<InteractComponent>() ? ": " + why : " is no interactive object"));
        if (!data->action(action)) return ToolResult::error("\"" + action + "\" is no action of " + name_of(object) + "; its actions are " + action_names(*data));
        const auto preview = rehearse(s, object, action, true);
        if (!preview.problem.empty() || preview.frames.empty()) return ToolResult::error(preview.problem.empty() ? "Nothing of it could be played" : preview.problem);
        const auto last = preview.frames.size() - 1;
        const auto wanted = std::size_t(integer_argument(arguments, "tick", std::int64_t(preview.start)));
        if (wanted > last) return ToolResult::error("The action is over at tick " + std::to_string(last));
        Json phases = Json::array();
        std::string phase;
        for (std::size_t i = 0; i < preview.phases.size(); ++i) {
            const auto to = i + 1 < preview.phases.size() ? preview.phases[i + 1].from - 1 : last;
            phases.push(Json::object({{"what", preview.phases[i].name}, {"from", std::uint64_t(preview.phases[i].from)}, {"to", std::uint64_t(to)}}));
            if (preview.phases[i].from <= wanted) phase = preview.phases[i].name;
        }
        Json result = Json::object({{"object", name_of(object)}, {"action", action}, {"tick", std::uint64_t(wanted)}, {"phase", phase}, {"phases", std::move(phases)}});
        if (!preview.note.empty()) result.set("note", preview.note);
        const auto &now = preview.measures[wanted];
        result.set("now", fit_json(now));

        // Over the whole action, each with its tick; and what a person would see is wrong.
        struct Worst {
            double value = 0;
            std::size_t tick = 0;
            std::string of;
            bool known = false, whole = false;
            void more(double v, std::size_t t, std::string what = {}) {
                if (!known || v > value) *this = {v, t, std::move(what), true, false};
            }
        };
        static constexpr const char *sides[] = {"left", "right"};
        std::array<Worst, 2> palm, stretch, sunk, up;
        Worst hips_up, hips_in;
        std::map<std::pair<std::string, EntityId>, Worst> into;
        for (std::size_t t = 0; t < preview.measures.size(); ++t) {
            const auto &m = preview.measures[t];
            if (!m.fit) continue;
            for (std::size_t i = 0; i < 2; ++i) {
                if (!m.grips[i].empty()) {
                    palm[i].more(m.fit->hands[i].off, t, m.grips[i]);
                    stretch[i].more(-m.fit->hands[i].left_over, t, m.grips[i]);
                }
                if (const auto &foot = m.fit->feet[i]) {
                    sunk[i].more(-foot->above, t);
                    if (m.planted[i]) up[i].more(foot->above, t);
                }
            }
            if (m.stays && m.fit->hips) {
                hips_up.more(m.fit->hips->above, t);
                hips_in.more(-m.fit->hips->above, t);
            }
            for (const auto &each : m.fit->in) {
                auto &worst = into[{each.limb, each.entity}];
                worst.more(each.depth, t);
                worst.whole = worst.whole || each.whole;
            }
        }
        Json worst = Json::object({}), mend = Json::array();
        if (!preview.broken_off.empty()) mend.push("It is broken off and undone: " + preview.broken_off + ". A part that moves must not meet the body: stand out of its way");
        // What the hand is said to move at its touch goes by itself where no palm is on a grip then.
        const auto &done = *data->action(action);
        const auto &at_touch = preview.measures[preview.start];
        if (at_touch.fit && preview.changes && !done.hands.empty() && !done.sets.empty() && std::ranges::all_of(done.sets, [](const auto &set) { return set.at.touch; }) && at_touch.grips[0].empty() && at_touch.grips[1].empty()) {
            std::size_t begins = 0;
            for (const auto &each : preview.phases)
                if (each.from <= preview.start) begins = each.from;
            mend.push("No palm is on a grip at the touch (tick " + std::to_string(preview.start) + "), so it moves by itself: the hand has let go already or is not there yet. The `hand` line needs a `from` at least 0.25 s before the touch and a `to` after it; the touch is " +
                      remote::json_number(rounded(double(preview.start - begins) / 60, 100)) + " s into the action");
        }
        const auto put = [&](const char *name, const Worst &w, double sign = 1) {
            if (!w.known) return;
            Json entry = Json::object({{"cm", cm(sign * w.value)}, {"tick", std::uint64_t(w.tick)}});
            if (!w.of.empty()) entry.set("on", w.of);
            worst.set(name, std::move(entry));
        };
        const auto at = [](const Worst &w) { return " (tick " + std::to_string(w.tick) + ")"; };
        const auto text_cm = [](double metres) { return remote::json_number(cm(metres)) + " cm"; };
        for (std::size_t i = 0; i < 2; ++i) {
            const std::string side = sides[i];
            put((side + "_palm_to_grip").c_str(), palm[i]);
            put((side + "_reach_left").c_str(), stretch[i], -1);
            put((side + "_foot_lowest").c_str(), sunk[i], -1);
            put((side + "_foot_highest_while_it_stands").c_str(), up[i]);
            if (palm[i].known && palm[i].value > 0.02) mend.push("The " + side + " palm stays " + text_cm(palm[i].value) + " off '" + palm[i].of + "'" + at(palm[i]) + ": bring the point it stands at nearer to the grip, or the grip nearer to the body");
            else if (stretch[i].known && -stretch[i].value < 0.01) mend.push("The " + side + " arm is quite straight at '" + stretch[i].of + "'" + at(stretch[i]) + ": bring the point it stands at a few centimetres nearer");
            if (sunk[i].known && sunk[i].value > 0.03) mend.push("The " + side + " foot is " + text_cm(sunk[i].value) + " in what it stands on" + at(sunk[i]));
            if (up[i].known && up[i].value > 0.03) mend.push("The " + side + " foot stands " + text_cm(up[i].value) + " over what is under it" + at(up[i]));
        }
        if (hips_up.known) {
            put("hips_highest_while_it_stays", hips_up);
            put("hips_lowest_while_it_stays", hips_in, -1);
            if (hips_up.value > 0.04) mend.push("It sits " + text_cm(hips_up.value) + " over what is under it" + at(hips_up) + ": the seat is too low for the clip, or the `hold` point too far forward");
            if (hips_in.value > 0.06) mend.push("It sits " + text_cm(hips_in.value) + " deep in what is under it" + at(hips_in) + ": the seat is too high for the clip");
        }
        std::vector<std::pair<std::pair<std::string, EntityId>, Worst>> deep(into.begin(), into.end());
        std::ranges::stable_sort(deep, std::ranges::greater{}, [](const auto &e) { return e.second.value; });
        Json body = Json::array();
        for (const auto &[what, w] : deep) {
            if (w.value < 0.005 || body.size() == 12) break;
            body.push(Json::object({{"limb", what.first}, {"into", solid_json(what.second)}, {w.whole ? "at_least_cm" : "cm", cm(w.value)}, {"tick", std::uint64_t(w.tick)}}));
            if (w.value > 0.01) mend.push("The " + what.first + " goes " + (w.whole ? "at least " : "") + text_cm(w.value) + " into " + name_of(what.second) + at(w));
        }
        worst.set("body_goes_into", std::move(body));
        result.set("worst", now.fit ? std::move(worst) : Json());
        result.set("to_mend", std::move(mend));
        if (!now.fit) result.set("no_numbers", "The character cannot be measured: it needs a model with an Animator, and an Interactive Object that names a character file (guide: reaching)");
        ToolResult answer;
        if (const Json *picture = arguments.find("picture"); !picture || picture->as_bool()) {
            const auto [camera, from] = preview_camera(now, arguments.find("view") ? string_argument(arguments, "view") : std::string("side"));
            const auto kept_places = s.stand_ins();
            const auto kept_camera = s.camera;
            s.set_stand_ins(preview.frames[wanted]);
            s.camera = camera;
            auto png = host.capture_scene(std::uint32_t(integer_argument(arguments, "width", 640)));
            s.camera = kept_camera;
            s.set_stand_ins(kept_places);
            if (png) {
                answer.content.push_back({remote::ToolContent::Kind::Image, {}, remote::base64(png.value()), "image/png"});
                result.set("picture_from", from);
            } else
                result.set("no_picture", png.error().message);
        }
        answer.content.push_back({remote::ToolContent::Kind::Text, remote::to_json(result), {}, {}});
        return answer;
    }

    // Where the picture is taken from, and how to say it: of the ways round, the free one nearest to what is asked for.
    std::pair<OrbitCamera, std::string> preview_camera(const InteractionPreview::Measure &m, const std::string &view) const {
        if (view == "editor") return {s.camera, "the editor's camera"};
        constexpr double pi = std::numbers::pi;
        OrbitCamera camera;
        camera.target = m.middle;
        camera.fov_degrees = 45;
        camera.distance = InteractionPreview::camera_most;
        if (view == "above") {
            camera.pitch = InteractionPreview::above_pitch;
            camera.yaw = m.facing + pi;
            if (double(m.free_above) >= InteractionPreview::camera_most) return {camera, "above"};
            // Under a ceiling: from below it, as wide as it would have been seen from higher up.
            camera.distance = std::max(double(m.free_above) - 0.05, 0.6);
            camera.fov_degrees = std::min(2 * std::atan(std::tan(camera.fov_degrees * pi / 360) * InteractionPreview::camera_most / camera.distance) * 180 / pi, 100.0);
            return {camera, "above, " + remote::json_number(rounded(camera.distance, 10)) + " m away: under what is over it" + (camera.distance < 1.0 ? ", which is so close that little is seen" : "")};
        }
        camera.pitch = InteractionPreview::camera_pitch;
        // The eye is at `yaw` from the character: ahead of it is the way it faces.
        const double wanted = m.facing + (view == "front" ? 0 : view == "back" ? pi : view == "other_side" ? -pi / 2 : pi / 2);
        double best = -1e9;
        for (std::size_t k = 0; k < m.free.size(); ++k) {
            const double yaw = double(k) / double(m.free.size()) * 2 * pi, off = std::abs(std::remainder(yaw - wanted, 2 * pi));
            const double score = std::min(double(m.free[k]), 2.4) * 2 - off;
            if (score <= best) continue;
            best = score;
            camera.yaw = yaw;
            camera.distance = std::max(double(m.free[k]) - 0.05, 0.6);
        }
        const double turned = std::remainder(camera.yaw - m.facing, 2 * pi) * 180 / pi;
        std::string from = remote::json_number(std::round(std::abs(turned))) + " degrees to its " + (turned >= 0 ? "left" : "right") + " from ahead, " + remote::json_number(rounded(camera.distance, 10)) + " m away";
        if (camera.distance < 1.5) from += ": something is close all round it, so little is seen; try above";
        return {camera, from};
    }

    ToolResult step(const Json &arguments) {
        const int ticks = int(integer_argument(arguments, "ticks", 1));
        auto ran = run_ticks(ticks, true, {});
        if (!ran) return ToolResult::error(ran.error().message);
        host.log(Severity::Info, "MCP: Step " + std::to_string(ran.value()) + (ran.value() == 1 ? " tick" : " ticks") + stop_note());
        auto result = play_json();
        result.set("ticks", std::int64_t(ran.value()));
        return ToolResult::json(result);
    }

    ToolResult game_input(const Json &arguments) {
        if (s.play_state() == PlayState::Editing) return ToolResult::error("Nothing is playing: call play first");
        const auto *run = s.play_session();
        if (!s.game() && !(run && run->scripts()))
            return ToolResult::error("The running scene takes no input: it has no game (player or character behaviors) and no scripts");
        // The game's own names (Milestone 10), as the window's input gives them.
        const auto names = s.game_input_bindings();
        gameplay::InputFrame held, first;
        held.names = names;
        held.named_held.assign(names->actions.size(), 0);
        held.named_pressed.assign(names->actions.size(), 0);
        held.axes.assign(names->axes.size(), 0.0f);
        const auto actions = [&](std::string_view key, gameplay::InputFrame &into, bool pressed) -> Result<void> {
            if (const Json *list = arguments.find(key))
                for (const auto &item : list->items()) {
                    const auto &name = item.as_string();
                    const auto index = names->action_index(name);
                    const auto action = gameplay::action_named(name);
                    if (!index && !action) {
                        std::vector<std::string> known;
                        for (const auto &a : names->actions) known.push_back(a.name);
                        for (const auto n : gameplay::action_names)
                            if (std::ranges::find(known, n) == known.end()) known.emplace_back(n);
                        std::string listed;
                        for (const auto &n : known) listed += (listed.empty() ? "" : ", ") + n;
                        return fail(ErrorCode::InvalidArgument, "No action \"" + name + "\"; the actions are " + listed);
                    }
                    if (index) (pressed ? into.named_pressed : into.named_held)[*index] = 1;
                    if (action) (pressed ? into.pressed : into.held)[std::size_t(*action)] = true;
                }
            return {};
        };
        if (auto read = actions("hold", held, false); !read) return ToolResult::error(read.error().message);
        if (const Json *axes = arguments.find("axes"))
            for (std::size_t i = 0; i < axes->size(); ++i) {
                const auto &name = axes->key(i);
                const auto index = names->axis_index(name);
                if (!index) {
                    std::string listed;
                    for (const auto &a : names->axes) listed += (listed.empty() ? "" : ", ") + a.name;
                    return ToolResult::error("No axis \"" + name + "\"; the axes are " + (listed.empty() ? std::string("none") : listed));
                }
                const Json &value = (*axes)[i];
                if (!value.is_number() || !std::isfinite(value.as_number()) || std::abs(value.as_number()) > 1000)
                    return ToolResult::error("The axis \"" + name + "\" takes a number from -1000 to 1000 (sticks give -1 to 1)");
                held.axes[*index] = float(value.as_number());
            }
        held.fill_fixed();
        first = held;
        if (auto read = actions("press", first, true); !read) return ToolResult::error(read.error().message);
        for (std::size_t i = 0; i < gameplay::action_count; ++i) first.held[i] = first.held[i] || first.pressed[i];
        for (std::size_t i = 0; i < first.named_held.size(); ++i) first.named_held[i] = std::uint8_t(first.named_held[i] | first.named_pressed[i]);
        first.fill_fixed();
        // A look axis turns as a stick held there would, each tick.
        double turn_x = 0, turn_y = 0;
        if (const auto i = names->axis_index("look_x")) turn_x = double(held.axes[*i]) * gameplay::InputMap::stick_look_speed * std::chrono::duration<double>(runtime::PlaySession::fixed_step).count();
        if (const auto i = names->axis_index("look_y")) turn_y = double(held.axes[*i]) * gameplay::InputMap::stick_look_speed * std::chrono::duration<double>(runtime::PlaySession::fixed_step).count();
        double look_x = 0, look_y = 0;
        if (const Json *look = arguments.find("look")) { look_x = (*look)[0].as_number(); look_y = (*look)[1].as_number(); }
        const int ticks = int(integer_argument(arguments, "ticks", 1));
        auto ran = run_ticks(ticks, false, [&](int tick) {
            const double x = turn_x + (tick == 0 ? look_x : 0.0), y = turn_y + (tick == 0 ? look_y : 0.0);
            if (x != 0 || y != 0)
                if (auto *game = s.game()) { game->look(x, y); game->update_view(); }
            s.set_game_input(tick == 0 ? first : held);
        });
        s.set_game_input({}); // Let go.
        if (!ran) return ToolResult::error(ran.error().message);
        if (s.script_stop()) host.log(Severity::Info, "MCP: Game input for " + std::to_string(ran.value()) + (ran.value() == 1 ? " tick" : " ticks") + stop_note());
        auto result = play_json();
        result.set("ticks", std::int64_t(ran.value()));
        if (const auto *game = s.shown_game()) {
            const auto &hud = game->hud();
            result.set("score", std::int64_t(hud.score));
            result.set("targets_remaining", std::int64_t(hud.targets_remaining));
            result.set("health", hud.health);
            result.set("ammo", std::int64_t(hud.ammo));
        }
        result.set("note", "game_state has the whole state");
        return ToolResult::json(result);
    }

    // The project's script tests (Milestone 14, slice T1), each played from the saved files in a game of its own: nothing of
    // the session is touched, so it works in Play and while a script is stopped too. The editor waits meanwhile, so a call
    // begins no further test after `tests_time`, and gives up one that takes longer than `test_time`.
    ToolResult tests_run(const Json &arguments, std::chrono::milliseconds tests_time, std::chrono::milliseconds test_time) {
        if (s.project().empty()) return ToolResult::error("No project is open");
        std::vector<std::string> only;
        if (const Json *names = arguments.find("only"))
            for (const auto &name : names->items()) only.push_back(name.as_string());
        const auto tests = player::find_script_tests(s.project(), only);
        if (!tests) return ToolResult::error(tests.error().message);
        const auto &all = tests.value();
        const auto cursor = std::size_t(integer_argument(arguments, "cursor", 0));
        if (cursor && cursor >= all.size()) return ToolResult::error("There is no test at cursor " + std::to_string(cursor) + ": there are " + std::to_string(all.size()));
        std::vector<player::TestResult> results;
        player::TestCounts counts;
        const auto began = std::chrono::steady_clock::now();
        std::size_t next = cursor;
        while (next < all.size() && (results.empty() || std::chrono::steady_clock::now() - began < tests_time)) {
            const auto test_began = std::chrono::steady_clock::now();
            results.push_back(player::run_script_test(s.project(), all[next++], [&] { return std::chrono::steady_clock::now() - test_began > test_time; }));
            counts.add(results.back());
        }
        Json result = player::results_json(results);
        result.set("of", std::uint64_t(all.size()));
        if (next < all.size()) result.set("next_cursor", std::uint64_t(next));
        if (all.empty()) result.set("note", "The project has no tests: they are its Tests/*.test files");
        Json unsaved = Json::array();
        if (s.dirty()) unsaved.push("the open scene: scene_save writes it");
        if (const auto script = host.unsaved_script(); !script.empty()) unsaved.push(script + ", in the user's Script Editor");
        if (unsaved.size()) {
            result.set("unsaved", std::move(unsaved));
            result.set("unsaved_note", "The tests played the files as saved, without these changes");
        }
        if (!results.empty()) host.log(counts.passed == results.size() ? Severity::Info : Severity::Warning, "MCP: Ran " + counts.text());
        return ToolResult::json(result);
    }

    // ---- The script debugger (Milestone 13, docs/MCP.md "Debugging a script") ----

    using Owner = EditorSession::BreakpointOwner;

    // The stop there is now.
    Json stop_json() const {
        const auto &stop = *s.script_stop();
        Json result = Json::object({{"reason", scripting::to_string(stop.reason)}});
        if (stop.reason != scripting::StopReason::Step) { // A step is the answer's own, or the user's a moment ago.
            Json owners = Json::array();
            for (const auto owner : s.stopped_by()) owners.push(owner == Owner::Agent ? "you" : "the user");
            result.set(stop.reason == scripting::StopReason::Breakpoint ? "breakpoint_of" : "asked_by", std::move(owners));
        }
        put_text(result, "script", stop.script);
        result.set("line", std::int64_t(stop.line));
        result.set("entity", std::uint64_t(stop.entity));
        const auto record = s.scene().inspect(stop.entity); // It may be gone since earlier in the tick.
        result.set("name", record ? Json(record->name) : Json());
        put_text(result, "callback", stop.callback);
        if (stop.reason == scripting::StopReason::Error) put_text(result, "message", stop.message);
        return result;
    }

    static Json value_json(const scripting::DebugValue &value) {
        // Names and paths are Lua as a script writes it, so a byte in them is an escape of Lua's: the path can be asked for.
        Json result = Json::object({{"name", remote::escape_bytes(value.name, false)}, {"path", remote::escape_bytes(value.path, false)}, {"type", value.type}});
        put_text(result, "text", value.text, value.cut);
        using Kind = scripting::DebugValue::Kind;
        if (value.kind != Kind::Entry) result.set("kind", value.kind == Kind::Local ? "local" : value.kind == Kind::Upvalue ? "upvalue" : "global");
        if (value.opens) result.set("opens", true);
        if (value.unknown) {
            result.set("unknown", true);
            result.set("note", "No variable this function uses and no global has that name: it is misspelt, or a local of the script this function does not use");
        }
        return result;
    }
    static Json values_json(const scripting::DebugPage &page) {
        Json list = Json::array();
        for (const auto &value : page.values) list.push(value_json(value));
        return list;
    }

    // Where the run is: what play_json says, and at a stop the stack from `cursor`, with the values of the function that stopped.
    Json debug_json(std::size_t cursor) const {
        Json result = play_json();
        if (!s.script_stop()) return result;
        const auto &debugger = s.script_debugger();
        if (s.script_breakpoints(s.script_stop()->script).running_text_older) result.set("running_text_older", true);
        const auto stack = debugger.stack(cursor, 100);
        if (!stack) result.set("stack_problem", stack.error().message);
        else {
            Json frames = Json::array();
            for (std::size_t i = 0; i < stack.value().frames.size(); ++i) {
                const auto &frame = stack.value().frames[i];
                Json entry = Json::object({{"frame", std::uint64_t(cursor + i)}});
                put_text(entry, "function", frame.function);
                if (frame.script.empty()) entry.set("note", "The engine's or Lua's own: it has no values to read");
                else {
                    put_text(entry, "script", frame.script);
                    entry.set("line", std::int64_t(frame.line));
                    if (frame.begins) entry.set("begins", std::int64_t(frame.begins));
                }
                if (frame.tail) entry.set("tail_call", true);
                frames.push(std::move(entry));
            }
            const auto end = cursor + frames.size();
            result.set("stack", std::move(frames));
            result.set("cursor", stack.value().more ? Json(std::uint64_t(end)) : Json());
        }
        if (cursor) return result;
        const auto values = debugger.children(0, {}, 0, 100);
        if (!values) result.set("values_problem", values.error().message);
        else {
            result.set("values", values_json(values.value()));
            if (values.value().more) result.set("more_values", true);
        }
        return result;
    }

    ToolResult debug_state(const Json &arguments) const { return ToolResult::json(debug_json(std::size_t(integer_argument(arguments, "cursor", 0)))); }

    ToolResult debug_variables(const Json &arguments) const {
        if (!s.script_stop()) return ToolResult::error("No script is stopped: values can be read only then. debug_state says what the game does");
        const auto path = string_argument(arguments, "path");
        const auto frame = int(integer_argument(arguments, "frame", 0));
        const auto cursor = std::size_t(integer_argument(arguments, "cursor", 0));
        const auto limit = std::size_t(integer_argument(arguments, "limit", 100));
        const auto &debugger = s.script_debugger();
        Json result = Json::object({{"stopped_at", s.script_stop_text()}, {"frame", std::int64_t(frame)}});
        if (!path.empty()) {
            const auto value = debugger.value(frame, path);
            if (!value) return ToolResult::error(remote::escape_bytes(value.error().message, false));
            result.set("value", value_json(value.value()));
        }
        const auto page = debugger.children(frame, path, cursor, limit);
        if (!page) return ToolResult::error(remote::escape_bytes(page.error().message, false));
        result.set("values", values_json(page.value()));
        result.set("cursor", page.value().more ? Json(std::uint64_t(cursor + page.value().values.size())) : Json());
        return ToolResult::json(result);
    }

    ToolResult debug_continue(const Json &arguments) {
        using scripting::Resume;
        const auto how = string_argument(arguments, "how");
        const auto from = s.script_stop() ? " from " + s.script_stop_text() : std::string();
        if (how == "break") {
            if (auto asked = s.break_script(Owner::Agent); !asked) return ToolResult::error(asked.error().message);
            host.log(Severity::Info, "MCP: Break at the next script line");
            Json result = play_json();
            result.set("went", "asked");
            result.set("note", s.play_state() == PlayState::Paused ? "The game is paused: it stops once ticks run again (step, play)" : "It stops at the next line of a script; ask debug_state");
            return ToolResult::json(result);
        }
        const bool step = how != "continue";
        const auto went = s.continue_script(how == "into" ? Resume::Into : how == "over" ? Resume::Over : how == "out" ? Resume::Out : Resume::Continue);
        const char *const end = !went ? "" : went.value() == EditorSession::ScriptWent::Stopped ? "stopped" : went.value() == EditorSession::ScriptWent::TickFinished ? "tick finished" : "goes on";
        // It went on, whatever came of it, but for a refusal: then nothing did.
        if (went || !from.empty())
            host.log(Severity::Info, (step ? "MCP: Step " + how : std::string("MCP: Continue")) + from + (went && went.value() == EditorSession::ScriptWent::TickFinished ? ", tick finished" : "") + stop_note());
        if (!went) return ToolResult::error(went.error().message);
        Json result = Json::object({{"went", end}});
        const Json state = debug_json(0);
        for (std::size_t i = 0; i < state.size(); ++i) result.set(state.key(i), state[i]);
        if (went.value() == EditorSession::ScriptWent::TickFinished) result.set("note", "The game is paused at the tick's end: into, over or out run the next tick to its first script line; play goes on");
        return ToolResult::json(result);
    }

    static Json breakpoint_json(const EditorSession::PlacedBreakpoint &point, bool judged) {
        Json result = Json::object({{"line", std::int64_t(point.wanted.line)}});
        if (!point.wanted.condition.empty()) result.set("condition", remote::escape_bytes(point.wanted.condition, false));
        result.set("stops_at", point.place.line ? Json(std::int64_t(point.place.line)) : Json());
        if (point.place.on_stop) result.set("on_stop", true);
        if (const auto why = breakpoint_why(point, judged); !why.empty()) result.set("why", why);
        if (!point.place.line) return result;
        // Of the line, whoever's breakpoints it has.
        result.set("reached", point.use.reached);
        result.set("stopped", point.use.stopped);
        if (point.use.failed) result.set("failed", point.use.failed);
        if (!point.use.problem.empty()) put_text(result, "problem", point.use.problem);
        return result;
    }

    ToolResult debug_breakpoints(const Json &arguments) {
        const Json *list = arguments.find("breakpoints");
        const Json *on_error = arguments.find("break_on_error");
        const auto wanted = string_argument(arguments, "script");
        std::string script;
        if (arguments.find("script")) {
            const auto meta = find_asset(wanted);
            if (meta && meta->type != assets::AssetType::Script) return ToolResult::error(meta->path + " is not a script");
            script = meta ? s.package_name_of(meta->id) : wanted;
            // A script that is gone is known by the breakpoints it still has.
            if (const auto with = s.scripts_with_breakpoints(); !meta && std::ranges::find(with, script) == with.end()) {
                const auto named = s.script_named(script);
                if (!named) return ToolResult::error("No script " + wanted + " in the project; assets_list names them");
                script = s.package_name_of(named.value());
            }
        } else if (list && list->size()) return ToolResult::error("\"breakpoints\" needs the \"script\" they are in");
        if (list && script.empty()) {
            s.clear_script_breakpoints(Owner::Agent);
            host.log(Severity::Info, "MCP: No breakpoints");
        } else if (list) {
            std::vector<EditorSession::ScriptBreakpoint> points;
            std::string said;
            for (const auto &item : list->items()) {
                points.push_back({int(integer_argument(item, "line", 0)), string_argument(item, "condition")});
                said += (said.empty() ? " at " : ", ") + std::to_string(points.back().line) + (points.back().condition.empty() ? "" : " if " + points.back().condition);
            }
            if (auto set = s.set_script_breakpoints(script, std::move(points), Owner::Agent); !set) return ToolResult::error(set.error().message);
            host.log(Severity::Info, "MCP: " + std::string(said.empty() ? "No breakpoints" : "Breakpoints") + " in " + script.substr(script.rfind('/') + 1) + said);
        }
        if (on_error && on_error->as_bool() != s.break_on_script_error(Owner::Agent)) {
            s.set_break_on_script_error(on_error->as_bool(), Owner::Agent);
            host.log(Severity::Info, on_error->as_bool() ? "MCP: Break on script errors" : "MCP: No break on script errors");
        }
        Json result = Json::object({{"break_on_error", s.break_on_script_error(Owner::Agent)}});
        if (s.break_on_script_error(Owner::Person)) result.set("users_break_on_error", true);
        Json scripts = Json::array();
        for (const auto &name : script.empty() ? s.scripts_with_breakpoints() : std::vector<std::string>{script}) {
            const auto report = s.script_breakpoints(name);
            Json yours = Json::array(), users = Json::array();
            for (const auto &point : report.points) (point.owner == Owner::Agent ? yours : users).push(breakpoint_json(point, report.problem.empty()));
            Json entry = Json::object({{"script", name}, {"breakpoints", std::move(yours)}});
            if (users.size()) entry.set("users_breakpoints", std::move(users));
            if (report.running_text_older) entry.set("running_text_older", true);
            if (!report.problem.empty()) put_text(entry, "problem", report.problem);
            scripts.push(std::move(entry));
        }
        result.set("scripts", std::move(scripts));
        result.set("note", "Scripts are stopped in their callbacks in a tick: not in a coroutine (an error in one is shown at the line that resumed it), not while a script loads, and not in on_stop");
        return ToolResult::json(result);
    }

    // ---- What scripts cost (Milestone 13, docs/MCP.md "What scripts cost") ----

    static double profile_ms(std::chrono::nanoseconds time) { return double(time.count()) / 1e6; }
    static double rounded(double value) { return std::round(value * 1e6) / 1e6; } // To a nanosecond, for quotients.
    static double percent(double part, double whole) { return whole > 0 ? std::round(part / whole * 1e4) / 100 : 0; }

    // A cost, what repeats from run to run apart from what is measured. The instructions of a script marked `about` do not
    // repeat exactly, so they are with the measured.
    static Json cost_json(const scripting::CallCost &cost, bool about) {
        Json repeats = Json::object({{"calls", cost.calls}, {"failures", cost.failures}, {"skipped", cost.skipped}});
        Json measured = Json::object({{"own_ms", profile_ms(cost.own.time)}, {"total_ms", profile_ms(cost.total.time)}});
        Json &instructions = about ? measured : repeats;
        instructions.set("own_instructions", cost.own.instructions);
        instructions.set("total_instructions", cost.total.instructions);
        repeats.set("own_library_work", cost.own.library);
        repeats.set("total_library_work", cost.total.library);
        measured.set("longest_ms", profile_ms(cost.longest));
        measured.set("longest_tick", cost.longest_tick);
        measured.set("own_allocated_bytes", cost.own.allocated);
        measured.set("own_freed_bytes", cost.own.freed);
        measured.set("calls_that_freed_memory", cost.freeing);
        return Json::object({{"repeats", std::move(repeats)}, {"measured", std::move(measured)}});
    }
    // The same for a cost inside the ticks, over `ticks` of them in which all scripts together took `all`.
    static Json tick_cost_json(const scripting::CallCost &cost, bool about, std::uint64_t ticks, std::chrono::nanoseconds all) {
        Json row = cost_json(cost, about);
        Json &measured = *row.find("measured");
        measured.set("own_ms_a_tick", ticks ? rounded(profile_ms(cost.own.time) / double(ticks)) : 0.0);
        measured.set("share_percent", percent(double(cost.own.time.count()), double(all.count())));
        return row;
    }

    ToolResult script_profile(const Json &arguments) const {
        using scripting::CallCost;
        const auto by = arguments.find("by") ? string_argument(arguments, "by") : std::string("script");
        const auto sort = arguments.find("sort") ? string_argument(arguments, "sort") : std::string("time");
        const auto limit = std::size_t(integer_argument(arguments, "limit", 20));
        const auto window = std::size_t(integer_argument(arguments, "ticks", 0)); // 0: the whole run.
        if (window && by != "script") return ToolResult::error("\"ticks\" goes with by: \"script\" only: callbacks and entities are added up over the whole run, not tick by tick");
        const auto report = s.script_report(window);
        if (!report.run) return ToolResult::json(Json::object({{"recorded", false}, {"note", "Nothing has been played yet: call play first"}}));
        const auto &costs = report.costs;
        Json run = Json::object({{"number", report.run}, {"scene", report.scene}, {"state", report.state == PlayState::Editing ? "stopped" : play_state_name(report.state)}});
        if (report.scene_loads) run.set("scenes_before", report.scene_loads);
        if (!costs.recording)
            return ToolResult::json(Json::object({{"recorded", false}, {"run", std::move(run)},
                                                  {"note", report.scripts ? "This editor was started to play without recording what scripts cost (--perf-run without --perf-scripts)"
                                                                          : "No entity of the scene has a script"}}));
        const auto key = [&](const CallCost &cost) {
            return sort == "time" ? std::uint64_t(std::max<std::int64_t>(cost.own.time.count(), 0)) : sort == "instructions" ? cost.own.instructions : cost.own.allocated;
        };

        // The script asked for, as the runtime names it.
        std::string only;
        if (arguments.find("script")) {
            const auto wanted = string_argument(arguments, "script");
            const auto meta = find_asset(wanted);
            const auto named = meta ? s.package_name_of(meta->id) : wanted;
            std::vector<std::string> ending;
            for (const auto &script : costs.scripts) {
                if (script.script == named) only = script.script;
                if (!named.empty() && script.script.ends_with("/" + named)) ending.push_back(script.script);
            }
            if (only.empty() && ending.size() == 1) only = ending.front();
            if (only.empty()) {
                std::string names;
                for (const auto &script : costs.scripts) names += (names.empty() ? "" : ", ") + script.script;
                return ToolResult::error((ending.empty() ? "No script of the run is " : "More than one script of the run is ") + wanted + "; it has " + names);
            }
        }
        const auto wanted = [&](const std::string &script) { return only.empty() || script == only; };

        // What the ticks' time went into, over the run or the window. What the scripts' own callbacks took is what the
        // others leave: after a hot reload the rows hold only the new code's.
        std::uint64_t ticks = costs.ticks, heaviest = costs.heaviest_tick, heaviest_used = costs.heaviest_budget_used, longest = costs.longest_tick;
        std::chrono::nanoseconds all = costs.tick.time, applying = costs.applying.time, loading{0}, rest = costs.rest.time, longest_time = costs.longest_time, loading_apart{0};
        for (const auto &script : costs.scripts) loading += script.loading.own.time, loading_apart += script.loading_apart.own.time;
        if (window) {
            ticks = costs.recent.size();
            heaviest = heaviest_used = longest = 0;
            all = applying = loading = rest = longest_time = {};
            for (const auto &tick : costs.recent) {
                all += tick.time;
                applying += tick.applying;
                loading += tick.loading;
                rest += tick.rest;
                if (tick.budget_used > heaviest_used) heaviest = tick.tick, heaviest_used = tick.budget_used;
                if (tick.time > longest_time) longest = tick.tick, longest_time = tick.time;
            }
        }
        const auto part = [&](std::chrono::nanoseconds time) {
            return Json::object({{"ms", profile_ms(time)}, {"ms_a_tick", ticks ? rounded(profile_ms(time) / double(ticks)) : 0.0}, {"share_percent", percent(double(time.count()), double(all.count()))}});
        };
        const auto entity_json = [&](const scripting::InstanceProfile &instance) {
            Json entity = Json::object({{"entity", std::uint64_t(instance.entity)}});
            const auto name = report.names.find(instance.entity);
            entity.set("name", name == report.names.end() ? Json() : Json(name->second));
            return entity;
        };
        const auto add = [](Json &to, const Json &from) {
            for (std::size_t i = 0; i < from.size(); ++i) to.set(from.key(i), from[i]);
        };
        // What the notes below are about, on every row they are true of.
        const auto mark = [](Json &row, const scripting::ScriptProfile &script) {
            if (script.about) row.set("about", true);
            if (script.restarts) row.set("hot_reloads", script.restarts), row.set("since_tick", script.restarted_tick);
        };

        struct Row {
            bool outside = false; // on_stop, which is outside the ticks: after all the others.
            std::uint64_t key = 0;
            Json json;
        };
        std::vector<Row> rows;
        bool any_about = false, any_restarted = false;
        std::uint64_t removed = 0;
        std::map<std::string_view, const scripting::InstanceProfile *> costliest_of; // By script; on_stop has no part in it.
        for (const auto &instance : costs.instances) {
            auto &costliest = costliest_of[instance.script];
            if (!costliest || key(instance.cost) > key(costliest->cost)) costliest = &instance;
        }
        for (const auto &script : costs.scripts) {
            if (!wanted(script.script)) continue;
            any_about = any_about || script.about;
            any_restarted = any_restarted || script.restarts;
            removed += script.removed_instances;
            if (by == "callback") {
                for (const auto &callback : script.callbacks) {
                    Row row{callback.callback == "on_stop", key(callback.cost), Json::object({{"script", script.script}, {"callback", callback.callback}})};
                    mark(row.json, script);
                    if (row.outside) row.json.set("outside_the_ticks", true);
                    add(row.json, row.outside ? cost_json(callback.cost, script.about) : tick_cost_json(callback.cost, script.about, script.ticks, script.tick_time));
                    rows.push_back(std::move(row));
                }
            } else if (by == "script") {
                CallCost cost = script.in_ticks();
                std::uint64_t script_ticks = script.ticks;
                auto script_time = script.tick_time;
                if (window) {
                    cost = {};
                    script_ticks = 0;
                    script_time = {};
                    for (std::size_t i = 0; i < costs.recent.size(); ++i) {
                        if (script.restarts && costs.recent[i].tick <= script.restarted_tick) continue; // Before its totals began again.
                        cost += script.recent[i];
                        ++script_ticks;
                        script_time += costs.recent[i].time;
                    }
                }
                Row row{false, key(cost), Json::object({{"script", script.script}, {"instances", std::uint64_t(script.instances)}, {"ticks", script_ticks}})};
                mark(row.json, script);
                add(row.json, tick_cost_json(cost, script.about, script_ticks, script_time));
                if (!window) { // Callbacks and instances are not kept tick by tick.
                    const scripting::CallbackProfile *callback = nullptr;
                    for (const auto &c : script.callbacks)
                        if (c.callback != "on_stop" && (!callback || key(c.cost) > key(callback->cost))) callback = &c;
                    if (callback) {
                        Json costliest = Json::object({{"callback", callback->callback}});
                        add(costliest, tick_cost_json(callback->cost, script.about, script.ticks, script.tick_time));
                        row.json.set("costliest_callback", std::move(costliest));
                    }
                    if (const auto instance = costliest_of.find(script.script); instance != costliest_of.end()) {
                        Json costliest = entity_json(*instance->second);
                        add(costliest, cost_json(instance->second->cost, script.about));
                        row.json.set("costliest_instance", std::move(costliest));
                    }
                    if (script.removed_instances) {
                        Json gone = Json::object({{"instances", script.removed_instances}});
                        add(gone, cost_json(script.removed, script.about));
                        row.json.set("removed_instances", std::move(gone));
                    }
                    if (script.loading.calls) row.json.set("loading_in_ticks", cost_json(script.loading, script.about));
                }
                rows.push_back(std::move(row));
            }
        }
        if (by == "instance")
            for (const auto &instance : costs.instances) {
                if (!wanted(instance.script)) continue;
                const auto script = std::ranges::find(costs.scripts, instance.script, &scripting::ScriptProfile::script);
                const bool about = script != costs.scripts.end() && script->about;
                Row row{false, key(instance.cost), entity_json(instance)};
                row.json.set("script", instance.script);
                if (script != costs.scripts.end()) mark(row.json, *script);
                add(row.json, cost_json(instance.cost, about));
                if (instance.on_stop.calls) row.json.find("measured")->set("on_stop_ms", profile_ms(instance.on_stop.own.time)); // Beside its cost, not in it.
                rows.push_back(std::move(row));
            }
        std::ranges::stable_sort(rows, [](const Row &a, const Row &b) { return a.outside != b.outside ? b.outside : a.key > b.key; });

        Json left_out = Json::object({{"rows", std::uint64_t(rows.size() > limit ? rows.size() - limit : 0)}});
        if (by == "instance") {
            left_out.set("removed_instances", removed);
            if (costs.other_instances || costs.others.calls) { // Past max_recorded_instances living at once, of any script.
                Json others = Json::object({{"living", std::uint64_t(costs.other_instances)}});
                add(others, cost_json(costs.others, any_about));
                left_out.set("instances_past_10000", std::move(others));
            }
        }
        if (rows.size() > limit) rows.resize(limit);
        Json list = Json::array();
        for (auto &row : rows) list.push(std::move(row.json));

        Json result = Json::object({{"recorded", true}, {"run", std::move(run)}, {"by", by}, {"sort", sort}});
        Json tick = Json::object({{"ticks", ticks}});
        if (window) tick.set("first", costs.recent.empty() ? std::uint64_t(0) : costs.recent.front().tick), tick.set("last", costs.recent.empty() ? std::uint64_t(0) : costs.recent.back().tick);
        tick.set("all", part(all));
        tick.set("callbacks", part(all - applying - loading - rest));
        tick.set("applying", part(applying));
        tick.set("loading", part(loading));
        tick.set("unexplained_rest", part(rest));
        tick.set("longest", Json::object({{"tick", longest}, {"ms", profile_ms(longest_time)}}));
        const auto budget = report.limits.instructions_per_tick;
        Json heavy = Json::object({{"tick", heaviest}, {"budget_used", heaviest_used}, {"budget", budget}});
        if (budget) heavy.set("used_percent", percent(double(heaviest_used), double(budget)));
        tick.set("heaviest", std::move(heavy));
        result.set("tick", std::move(tick));
        result.set("rows", std::move(list));
        result.set("left_out", std::move(left_out));
        result.set("outside_the_ticks", Json::object({{"loading_ms", profile_ms(loading_apart)}, {"on_stop_ms", profile_ms(costs.stopping.time)}}));
        result.set("memory", Json::object({{"bytes", std::uint64_t(report.memory)}, {"limit_bytes", std::uint64_t(report.limits.memory_bytes)},
                                           {"used_percent", percent(double(report.memory), double(report.limits.memory_bytes))}}));
        Json notes = Json::array();
        if (report.scene_loads) notes.push("A script loaded another scene: the numbers are this scene's; the Play's earlier scenes are left out");
        if (window) notes.push("Only the last ticks: by script without \"ticks\" names the callback and the entity too");
        if (any_restarted) notes.push("A script saved while it ran starts its row again: since_tick says after which tick");
        if (any_about) notes.push("\"about\": the script uses coroutines, whose instructions are counted in steps of 1,000, so they are under measured");
        if (notes.size()) result.set("notes", std::move(notes));
        return ToolResult::json(result);
    }

    // ---- View ----

    ToolResult viewport_capture(const Json &arguments) {
        const auto width = std::uint32_t(integer_argument(arguments, "width", 1024));
        const Json *ui = arguments.find("ui");
        auto png = host.capture_viewport(std::min<std::uint32_t>(width, 1024), ui && ui->as_bool());
        if (!png) return ToolResult::error(png.error().message);
        const auto header = remote::read_png_header(png.value());
        ToolResult result;
        result.content.push_back({remote::ToolContent::Kind::Image, {}, remote::base64(png.value()), "image/png"});
        result.content.push_back({remote::ToolContent::Kind::Text,
                                  remote::to_json(Json::object({{"width", std::uint64_t(header ? header->width : 0)}, {"height", std::uint64_t(header ? header->height : 0)}, {"play_state", play_state_name(s.play_state())}})),
                                  {}, {}});
        return result;
    }

    ToolResult camera_focus(const Json &arguments) {
        std::vector<EntityId> ids;
        for (const auto &item : arguments.find("ids")->items()) {
            const auto id = entity_id(item);
            if (!s.scene().inspect(id)) return ToolResult::error("No entity has the id " + std::to_string(id));
            ids.push_back(id);
        }
        // focus() frames the selection: the entities are selected for it, and the selection put back after.
        const auto kept = s.selected();
        // The schema asks for at least one id, so there is always something to frame (an entity with no bounds by its
        // position).
        s.selection_set().set(std::span<const EntityId>(ids));
        s.focus();
        s.selection_set().restore(kept);
        host.log(Severity::Info, "MCP: Framed " + std::to_string(ids.size()) + (ids.size() == 1 ? " entity" : " entities") + " in the view");
        return ToolResult::json(Json::object({{"target", vec3(s.camera.target.x, s.camera.target.y, s.camera.target.z)}, {"distance", s.camera.distance}}));
    }
};

} // namespace

RemoteTools::RemoteTools(EditorSession &session, RemoteHost &host) : session_(session), host_(host) {}

ToolResult RemoteTools::call(std::string_view name, const Json &arguments) {
    const auto *spec = remote::find_tool(name);
    if (!spec) return ToolResult::error("No tool " + std::string(name));
    const Json args = arguments.is_null() ? Json::object() : arguments;
    if (auto checked = remote::check_arguments(*spec, args); !checked) return ToolResult::error(checked.error().message);
    // The user wins: nothing changes under a drag, a field being typed in or an open dialog.
    if ((spec->changes || spec->waits) && host_.busy())
        return ToolResult::error("The editor is busy: the user is dragging, typing in a field, answering a dialog or playing with the mouse held. "
                                 "Nothing was changed; try again in a moment.");
    // While a script is stopped nothing changes the run, the scene or the assets (Milestone 13), so a tool that changes
    // something is refused unless it is named here. command_run has a list of its own (runs_while_stopped).
    static constexpr std::string_view while_stopped[] = {"stop", "script_write", "select", "camera_focus", "command_run", "debug_breakpoints", "debug_continue"};
    if (spec->changes && std::ranges::find(while_stopped, name) == std::end(while_stopped))
        if (auto free = session_.not_stopped(); !free) return ToolResult::error(free.error().message);
    // A tool that throws (out of memory, a bug) answers with an error: it never takes the editor, and the user's unsaved
    // work, down with it. The transactions it opened close as the exception leaves them.
    try {
        return dispatch(name, args);
    } catch (const std::exception &error) {
        return ToolResult::error(std::string(name) + " failed inside the editor: " + error.what());
    }
}

ToolResult RemoteTools::dispatch(std::string_view name, const Json &args) {
    Tools tools{session_, host_};
    if (name == "guide") { // For a client of the pipe itself: the relay answers without asking the editor.
        const Json *about = args.find("about");
        return ToolResult::text(remote::guide::answer(about ? about->as_string() : std::string(), package::program_folder()));
    }
    if (name == "editor_status") return tools.editor_status();
    if (name == "log_read") return tools.log_read(args);
    if (name == "commands_list") return tools.commands_list(args);
    if (name == "command_run") return tools.command_run(args);
    if (name == "scene_entities") return tools.scene_entities(args);
    if (name == "entity_get") return tools.entity_get(args);
    if (name == "entity_create") return tools.entity_create(args);
    if (name == "entity_set") return tools.entity_set(args);
    if (name == "instances_get") return tools.instances_get(args);
    if (name == "instances_set") return tools.instances_set(args);
    if (name == "entity_delete") return tools.entity_delete(args);
    if (name == "entity_reparent") return tools.entity_reparent(args);
    if (name == "select") return tools.select(args);
    if (name == "undo") return tools.undo_or_redo(true);
    if (name == "redo") return tools.undo_or_redo(false);
    if (name == "scene_open") return tools.scene_open(args);
    if (name == "scene_save") return tools.scene_save(args);
    if (name == "assets_list") return tools.assets_list(args);
    if (name == "asset_info") return tools.asset_info(args);
    if (name == "asset_assign") return tools.asset_assign(args);
    if (name == "material_create") return tools.material_create(args);
    if (name == "material_set") return tools.material_set(args);
    if (name == "script_read") return tools.script_read(args);
    if (name == "script_check") return tools.script_check(args);
    if (name == "scripts_check") return tools.scripts_check(args);
    if (name == "script_write") return tools.script_write(args);
    if (name == "play") return tools.play();
    if (name == "stop") return tools.stop();
    if (name == "pause") return tools.pause();
    if (name == "step") return tools.step(args);
    if (name == "game_input") return tools.game_input(args);
    if (name == "game_state") return tools.game_state();
    if (name == "tests_run") return tools.tests_run(args, tests_time, test_time);
    if (name == "interactions_list") return tools.interactions_list(args);
    if (name == "interaction_use") return tools.interaction_use(args);
    if (name == "interaction_set") return tools.interaction_set(args);
    if (name == "interaction_preview") return tools.interaction_preview(args);
    if (name == "script_profile") return tools.script_profile(args);
    if (name == "debug_breakpoints") return tools.debug_breakpoints(args);
    if (name == "debug_state") return tools.debug_state(args);
    if (name == "debug_variables") return tools.debug_variables(args);
    if (name == "debug_continue") return tools.debug_continue(args);
    if (name == "viewport_capture") return tools.viewport_capture(args);
    if (name == "camera_focus") return tools.camera_focus(args);
    return ToolResult::error(std::string(name) + " is not available in this build of the editor");
}

std::optional<std::string> RemoteTools::handle_when_free(std::string_view line, Clock::time_point arrived) {
    // A call that changes something waits while the user is busy, up to busy_wait; anything else is answered now.
    if (host_.busy() && clock() - arrived < busy_wait) {
        auto read = remote::rpc::read_message(line);
        if (const auto *message = std::get_if<remote::rpc::Message>(&read); message && message->is_request() && message->method == "tools/call")
            if (const Json *name = message->params.find("name"); name && name->is_string())
                if (const auto *spec = remote::find_tool(name->as_string()); spec && (spec->changes || spec->waits)) return std::nullopt;
    }
    return handle(line);
}

std::string RemoteTools::handle(std::string_view line) {
    namespace rpc = remote::rpc;
    auto read = rpc::read_message(line);
    if (auto *fault = std::get_if<rpc::Fault>(&read)) return rpc::error_response(fault->id, fault->code, fault->message);
    const auto &message = std::get<rpc::Message>(read);
    if (!message.is_request()) return {};
    std::string tool; // The tool called, if it is a tools/call.
    auto answer = [&]() -> std::string {
        if (message.method == "ping") return rpc::response(message.id, Json::object());
        if (message.method == "tools/list") return rpc::response(message.id, remote::tool_list());
        if (message.method != "tools/call") return rpc::error_response(message.id, rpc::method_not_found, "No method " + message.method);
        const Json *name = message.params.find("name");
        if (!name || !name->is_string()) return rpc::error_response(message.id, rpc::invalid_params, "tools/call needs the tool's \"name\"");
        if (!remote::find_tool(name->as_string())) return rpc::error_response(message.id, rpc::invalid_params, "No tool " + name->as_string());
        tool = name->as_string();
        const Json *arguments = message.params.find("arguments");
        return rpc::response(message.id, call(tool, arguments ? *arguments : Json()).to_json());
    }();
    // Every answer goes through here. A line over the pipe's 16 MiB is dropped by the reader, so the client would wait
    // for an answer that never comes (game_state of 100,000 entities): it is told instead.
    if (const std::size_t limit = remote::JsonLimits{}.max_bytes; answer.size() > limit) {
        const auto mib = [](std::size_t bytes) { return std::to_string((bytes + (1u << 20) - 1) >> 20); };
        const std::string why = "The answer of " + (tool.empty() ? message.method : tool) + " is about " + mib(answer.size()) +
                                " MiB, over the " + mib(limit) + " MiB a message may be, so it is not sent.";
        answer = tool.empty() ? rpc::error_response(message.id, rpc::internal_error, why)
                              : rpc::response(message.id, ToolResult::error(why).to_json());
    }
    return answer;
}

} // namespace engine::editor
