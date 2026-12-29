#include <engine/package/cook.h>
#include <engine/assets/asset_database.h>
#include <engine/assets/importers.h>
#include <engine/assets/object_file.h>
#include <engine/assets/virtual_paths.h>
#include <engine/gameplay/object_use.h>
#include <algorithm>
#include <fstream>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>

namespace engine::package {
namespace {
namespace fs = std::filesystem;

fs::path from_utf8(std::string_view text) { return fs::path(std::u8string(reinterpret_cast<const char8_t *>(text.data()), text.size())); }
std::vector<std::uint8_t> bytes_of(const std::string &text) { return {text.begin(), text.end()}; }
Result<std::string> read_text(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return fail(ErrorCode::NotFound, "cannot be read");
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// Lua with its line comments taken out, so a require that is commented out is not followed.
std::string without_comments(const std::string &text) {
    std::string out;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (const auto dash = line.find("--"); dash != std::string::npos) line.resize(dash);
        out += line;
        out += '\n';
    }
    return out;
}

struct Cook {
    fs::path project;
    assets::AssetDatabase &db;
    assets::VirtualFileSystem names;
    CookPlan plan;
    std::set<std::string> packaged;
    std::vector<std::string> waiting;
    std::set<std::string> scenes_asked; // By scripts' load_scene, each once.
    scripting::check::ProjectNames known; // For the script checker.
    bool has_objects = false; // A packaged scene has things to use.

    // What a reference finds, as the runtime finds it: by ID, then by path, then through the package names, which follow
    // redirectors. Found the last way, a packaged copy points at the asset itself, since no redirector is shipped.
    struct Found {
        std::optional<assets::AssetMetadata> meta;
        bool redirected = false;
    };
    Found find(std::uint64_t id, const std::string &path) const {
        Found out;
        out.meta = db.find(assets::AssetId{id});
        if (!out.meta && !path.empty()) out.meta = db.find(std::string_view(path));
        if (!out.meta && !path.empty()) {
            const std::string name = path.starts_with('/') ? path : std::string("/Game/") + path;
            if (const auto resolved = names.resolve(name)) {
                out.meta = db.find(resolved.value().id);
                out.redirected = out.meta.has_value();
            }
        }
        return out;
    }
    void add(const assets::AssetMetadata &meta) {
        if (packaged.insert(meta.path).second) waiting.push_back(meta.path);
    }
    void problem(std::string file, std::string message, const EntityRecord *entity = nullptr, std::string component = {}) {
        CookProblem p;
        p.file = std::move(file);
        p.message = std::move(message);
        if (entity) { p.entity = entity->id; p.entity_name = entity->name; }
        p.component = std::move(component);
        plan.problems.push_back(std::move(p));
    }

    void scene(const std::string &file) {
        const auto text = read_text(project / from_utf8(file));
        if (!text) { problem(file, "the scene file cannot be read"); return; }
        std::istringstream in(text.value());
        auto read = read_scene(in);
        if (!read) { problem(file, "the scene cannot be read: " + read.error().message); return; }
        auto snapshot = std::move(read.value());
        bool changed = false;
        for (auto &e : snapshot.entities) {
            auto &c = e.components;
            const auto follow = [&](AssetRef &ref, const char *component, const std::string &what) {
                if (ref.empty()) return;
                const auto found = find(ref.id, ref.path);
                if (!found.meta) { problem(file, what + " '" + ref.path + "' is not in the asset folder", &e, component); return; }
                if (found.redirected) {
                    plan.fixed.push_back(file + ": " + ref.path + " -> " + found.meta->path);
                    ref = AssetRef{found.meta->id.value, found.meta->path};
                    changed = true;
                }
                add(*found.meta);
            };
            if (c.mesh) {
                follow(c.mesh->mesh_asset, "Mesh", "model");
                follow(c.mesh->texture, "Mesh", "texture");
                follow(c.mesh->material, "Mesh", "material");
                for (auto &slot : c.mesh->material_slots) follow(slot.material, "Mesh", "material");
            }
            // An image only lights a scene whose environment is set to it.
            if (c.environment && c.environment->source == EnvironmentSource::Image) follow(c.environment->image, "Environment", "image");
            if (c.emitter) follow(c.emitter->effect, "Particle Emitter", "effect");
            if (c.animator) {
                follow(c.animator->clips, "Animator", "clip source");
                // Its graph (Milestone 11), which must be one: a graph names its clips, so it brings nothing else.
                // Something else named as one is that problem alone, and is not packaged for it.
                bool not_a_graph = false;
                if (const auto &graph = c.animator->graph; !graph.empty())
                    if (const auto found = find(graph.id, graph.path); found.meta && found.meta->type != assets::AssetType::AnimGraph) {
                        problem(file, "animation graph '" + graph.path + "' is not an animation graph (.animgraph)", &e, "Animator");
                        not_a_graph = true;
                    }
                if (!not_a_graph) follow(c.animator->graph, "Animator", "animation graph");
            }
            for (auto &k : c.colliders) follow(k.model, "Collider", "model");
            if (c.script) {
                follow(c.script->script, "Script", "script");
                for (auto &property : c.script->properties)
                    if (auto *value = std::get_if<AssetRef>(&property.value)) follow(*value, "Script", "value '" + property.name + "'");
            }
            if (c.interact) { // Milestone 14. As for a graph: something else named as an object file is that problem alone.
                const auto &object = c.interact->object;
                if (const auto found = find(object.id, object.path); object.empty())
                    problem(file, "it names no object file", &e, "Interactive Object");
                else if (found.meta && found.meta->type != assets::AssetType::Object)
                    problem(file, "object file '" + object.path + "' is not an object file (.object)", &e, "Interactive Object");
                else
                    follow(c.interact->object, "Interactive Object", "object file");
            }
        }
        objects(file, snapshot);
        if (changed) {
            std::ostringstream out;
            if (auto written = write_scene(out, snapshot); !written) { problem(file, "the scene cannot be written: " + written.error().message); return; }
            plan.files.push_back({file, bytes_of(out.str())});
        } else {
            plan.files.push_back({file, bytes_of(text.value())});
        }
        plan.scenes.push_back(file);
    }
    // Whether each interactive object of a scene fits its file and what is around it (Milestone 14). One whose file is not
    // there or cannot be read is told of elsewhere.
    void objects(const std::string &file, const SceneSnapshot &scene) {
        struct Object {
            const EntityRecord *entity;
            std::shared_ptr<const assets::ObjectData> data;
        };
        std::vector<Object> all;
        std::map<std::string_view, std::size_t> keys;
        for (const auto &e : scene.entities) {
            if (!e.components.interact) continue;
            const auto &interact = *e.components.interact;
            Object object{&e, {}};
            if (const auto found = find(interact.object.id, interact.object.path); found.meta && found.meta->type == assets::AssetType::Object)
                if (const auto loaded = db.load_object(found.meta->id)) object.data = loaded.value().data;
            if (!interact.key.empty()) keys.emplace(interact.key, all.size());
            all.push_back(std::move(object));
        }
        if (all.empty()) return;
        has_objects = true;
        std::map<EntityId, std::vector<const EntityRecord *>> children;
        for (const auto &e : scene.entities) children[e.parent].push_back(&e);
        for (const auto &[entity, data] : all) {
            if (!data) continue;
            gameplay::ObjectSurroundings around;
            around.has_child = [&, top = entity](std::string_view name) {
                std::vector<const EntityRecord *> waiting{top};
                for (std::size_t i = 0; i < waiting.size(); ++i) {
                    if (i && waiting[i]->name == name) return true;
                    if (i && waiting[i]->components.interact) continue;
                    if (const auto under = children.find(waiting[i]->id); under != children.end())
                        waiting.insert(waiting.end(), under->second.begin(), under->second.end());
                }
                return false;
            };
            around.by_key = [&](std::string_view key) -> gameplay::ObjectSurroundings::Other {
                const auto found = keys.find(key);
                if (found == keys.end()) return {};
                return {&*all[found->second].entity->components.interact, all[found->second].data.get()};
            };
            for (auto &wrong : gameplay::check_object_use(*entity->components.interact, *data, around))
                problem(file, std::move(wrong), entity, "Interactive Object");
        }
    }
    // A scene a script loads by name: packaged with what it uses, once, like those Game.project lists.
    void loaded_scene(const std::string &script, const std::string &name) {
        if (!scenes_asked.insert(name).second) return;
        const auto normalized = assets::normalize_asset_path(name);
        if (!normalized || normalized.value() != name || !name.ends_with(".scene")) {
            problem(script, "it loads '" + name + "', which is not a scene of the project ('/'-separated, ending in .scene)");
            return;
        }
        if (std::find(plan.scenes.begin(), plan.scenes.end(), name) != plan.scenes.end()) return;
        std::error_code ec;
        if (!fs::is_regular_file(project / from_utf8(name), ec)) {
            problem(script, "it loads the scene '" + name + "', which is not in the project");
            return;
        }
        scene(name);
    }

    // A material's maps or an effect's image: followed like a scene's references, and fixed up in the packaged copy.
    // True when one was fixed, so the copy must be written anew.
    bool follow_maps(const std::string &path, std::initializer_list<assets::MaterialTexture *> maps) {
        bool changed = false;
        for (auto *map : maps) {
            if (map->empty()) continue;
            const auto found = find(map->id.value, map->path);
            if (!found.meta) { problem(std::string(packed_assets_folder) + "/" + path, "its image '" + map->path + "' is not in the asset folder"); continue; }
            if (found.redirected) {
                plan.fixed.push_back(std::string(packed_assets_folder) + "/" + path + ": " + map->path + " -> " + found.meta->path);
                *map = assets::MaterialTexture{found.meta->id, found.meta->path};
                changed = true;
            }
            add(*found.meta);
        }
        return changed;
    }
    void asset(const std::string &path) {
        const auto meta = db.find(std::string_view(path));
        if (!meta) return;
        const std::string packed = std::string(packed_assets_folder) + "/" + path;
        const fs::path file = db.root() / from_utf8(path);
        std::optional<std::vector<std::uint8_t>> rewritten;
        if (meta->type == assets::AssetType::Material) {
            const auto loaded = db.load_material(meta->id);
            if (!loaded) { problem(packed, "it cannot be read: " + loaded.error().message); return; }
            auto data = *loaded.value().data;
            if (follow_maps(path, {&data.base_color_map, &data.metallic_roughness_map, &data.normal_map, &data.occlusion_map, &data.emissive_map}))
                rewritten = bytes_of(assets::write_material(data));
        } else if (meta->type == assets::AssetType::Effect) {
            const auto loaded = db.load_effect(meta->id);
            if (!loaded) { problem(packed, "it cannot be read: " + loaded.error().message); return; }
            auto data = *loaded.value().data;
            if (follow_maps(path, {&data.texture})) rewritten = bytes_of(assets::write_effect(data));
        } else if (meta->type == assets::AssetType::AnimGraph) {
            // Copied as it is, once it reads: a broken graph is not shipped.
            if (const auto loaded = db.load_animgraph(meta->id); !loaded) { problem(packed, "it cannot be read: " + loaded.error().message); return; }
        } else if (meta->type == assets::AssetType::Object) {
            // As it is, with the files it is based on and its pages' pictures. A part's model is only for placing one in the
            // editor: the scene names what it draws.
            if (const auto loaded = db.load_object(meta->id); !loaded) { problem(packed, "it cannot be read: " + loaded.error().message); return; }
            const auto text = read_text(file);
            if (!text) { problem(packed, "it cannot be read"); return; }
            auto now = assets::rewrite_object_paths(text.value(), [&](assets::ObjectPathUse use, const std::string &named) {
                if (use == assets::ObjectPathUse::PartModel) return named;
                const auto found = db.find_moved(named);
                if (!found) { problem(packed, "its picture '" + named + "' is not in the asset folder"); return named; }
                add(*found);
                if (found->path != named) plan.fixed.push_back(packed + ": " + named + " -> " + found->path);
                return found->path;
            });
            if (now != text.value()) rewritten = bytes_of(now);
        } else if (meta->type == assets::AssetType::Script) {
            const auto text = read_text(file);
            if (!text) { problem(packed, "it cannot be read"); return; }
            if (auto checked = scripting::check::check_script(text.value(), known); !checked.findings.empty() || !checked.not_analysed.empty())
                plan.script_findings.push_back({path, std::move(checked)});
            // What it requires, the assets it names and the scenes it loads, when written as text: require "...",
            // Asset("...") and load_scene("...") (D7).
            static const std::regex named(R"rx(\b(require|Asset|load_scene)\s*\(?\s*(["'])([^"'\n]+)\2)rx");
            const auto code = without_comments(text.value());
            for (auto it = std::sregex_iterator(code.begin(), code.end(), named); it != std::sregex_iterator(); ++it) {
                const std::string name = (*it)[3];
                if ((*it)[1] == "load_scene") {
                    loaded_scene(packed, name);
                    continue;
                }
                const auto resolved = names.resolve(name);
                const auto found = resolved ? db.find(resolved.value().id) : std::nullopt;
                if (!found) {
                    problem(packed, std::string((*it)[1] == "require" ? "it requires '" : "it names the asset '") + name + "', which is not in the asset folder");
                    continue;
                }
                add(*found);
            }
        }
        if (rewritten) plan.files.push_back({packed, std::move(*rewritten)});
        else plan.files.push_back({packed, file});
        // Its .meta keeps its ID, import settings and clip events.
        if (meta->has_meta) plan.files.push_back({packed + ".meta", fs::path(file) += ".meta"});
    }
};

} // namespace

std::string CookProblem::text() const {
    std::string out = file;
    if (entity) out += ": entity " + std::to_string(entity) + " '" + entity_name + "'";
    if (!component.empty()) out += ", " + component;
    return out + ": " + message;
}

CookPlan plan_cook(const std::filesystem::path &project, const runtime::ProjectSettings &settings) {
    CookPlan empty;
    const auto refuse = [&](std::string message) {
        empty.problems.push_back({std::string(runtime::project_file_name), 0, {}, {}, std::move(message)});
        return empty;
    };
    if (auto valid = runtime::validate_project_settings(settings); !valid) return refuse(valid.error().message);
    auto opened = assets::AssetDatabase::open(project / std::string(packed_assets_folder));
    if (!opened) return refuse("the project has no asset folder: " + opened.error().message);
    auto &db = opened.value();
    if (auto scanned = db.scan(); !scanned) return refuse("its asset folder cannot be read: " + scanned.error().message);
    Cook cook{project, db, {}, {}, {}, {}, {}, {}};
    (void)cook.names.mount("/Game", db.root());
    const auto catalogue = db.assets();
    (void)cook.names.index("/Game", catalogue, db.redirectors());
    cook.known = script_names(project, &db, cook.names, settings.input);
    cook.plan.files.push_back({std::string(runtime::project_file_name), bytes_of(runtime::write_project_settings(settings))});
    std::vector<std::string> scenes{settings.start_scene};
    scenes.insert(scenes.end(), settings.package_scenes.begin(), settings.package_scenes.end());
    for (const auto &scene : scenes) cook.scene(scene);
    while (!cook.waiting.empty()) {
        const auto next = std::move(cook.waiting.back());
        cook.waiting.pop_back();
        cook.asset(next);
    }
    auto &plan = cook.plan;
    if (cook.has_objects) plan.notes = gameplay::interaction_input_problems(*gameplay::effective_bindings(settings.input));
    plan.assets.assign(cook.packaged.begin(), cook.packaged.end());
    for (const auto &meta : catalogue)
        if (!cook.packaged.contains(meta.path)) plan.unused.push_back(meta.path);
    std::sort(plan.fixed.begin(), plan.fixed.end());
    std::ranges::sort(plan.script_findings, {}, &ScriptFindings::path);
    std::sort(plan.files.begin(), plan.files.end(), [](const assets::PackFile &a, const assets::PackFile &b) { return a.path < b.path; });
    for (const auto &f : plan.files) {
        if (const auto *bytes = std::get_if<std::vector<std::uint8_t>>(&f.content)) plan.bytes += bytes->size();
        else {
            std::error_code ec;
            plan.bytes += fs::file_size(std::get<fs::path>(f.content), ec);
        }
    }
    return plan;
}

Result<std::vector<assets::PackEntry>> write_cooked_pack(const CookPlan &plan, const std::filesystem::path &pack, const assets::PackProgress &progress) {
    if (!plan.ok()) {
        std::string message = "the game cannot be packaged: ";
        for (std::size_t i = 0; i < plan.problems.size() && i < 3; ++i) message += (i ? "; " : "") + plan.problems[i].text();
        if (plan.problems.size() > 3) message += "; and " + std::to_string(plan.problems.size() - 3) + " more";
        return fail(ErrorCode::InvalidArgument, message);
    }
    return assets::write_pack(pack, plan.files, progress);
}

} // namespace engine::package
