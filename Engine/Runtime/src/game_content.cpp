#include <engine/runtime/game_content.h>
#include "clip_names.h"
#include <engine/assets/skeleton.h>
#include <engine/scripting/script_loader.h>
#include <algorithm>
#include <cmath>

namespace engine::runtime {
namespace {
double linear(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
Vec3 linear(const Vec3 &srgb) { return {linear(srgb.x), linear(srgb.y), linear(srgb.z)}; }
}

Result<void> GameContent::open(const std::filesystem::path &folder) {
    folder_ = folder;
    database_.reset();
    resolved_.clear(); ++resolved_revision_;
    failed_graphs_.clear();
    rigs_.clear(); clip_sets_.clear(); flesh_.clear();
    // Mounting replaces the old folder's index; the next packages() indexes this one's catalogue.
    if (auto mounted = packages_.mount(game_mount, folder_); !mounted) return mounted;
    packages_scans_.reset();
    std::error_code ec;
    if (!std::filesystem::is_directory(folder_, ec)) return {};
    auto database = assets::AssetDatabase::open(folder_);
    if (!database) return database.error();
    if (auto scanned = database.value().scan(); !scanned) return scanned.error();
    database_.emplace(std::move(database.value()));
    return {};
}

Result<void> GameContent::open(std::shared_ptr<const assets::ContentSource> content) {
    if (!content) return fail(ErrorCode::InvalidArgument, "There is no content to open");
    folder_ = content->folder();
    database_.reset();
    resolved_.clear(); ++resolved_revision_;
    failed_graphs_.clear();
    rigs_.clear(); clip_sets_.clear(); flesh_.clear();
    if (auto mounted = packages_.mount(game_mount, folder_); !mounted) return mounted;
    packages_scans_.reset();
    auto database = assets::AssetDatabase::open(std::move(content));
    if (!database) return database.error();
    if (auto scanned = database.value().scan(); !scanned) return scanned.error();
    database_.emplace(std::move(database.value()));
    return {};
}
Result<void> GameContent::mount(const std::filesystem::path &folder) {
    folder_ = folder;
    packages_scans_.reset();
    return packages_.mount(game_mount, folder_);
}

const assets::VirtualFileSystem &GameContent::packages() const {
    const std::uint64_t scans = database_ ? database_->scans() : 0;
    if (packages_scans_ != scans) {
        const auto catalogue = database_ ? database_->assets() : std::vector<assets::AssetMetadata>{};
        const std::vector<assets::Redirector> none;
        const auto indexed = packages_.index(game_mount, catalogue, database_ ? database_->redirectors() : std::span<const assets::Redirector>(none));
        package_conflicts_ = indexed ? indexed.value() : std::vector<std::string>{indexed.error().message};
        packages_scans_ = scans;
    }
    return packages_;
}
assets::HeldBytes GameContent::held_bytes() const {
    assets::HeldBytes bytes;
    if (database_) database_->count_held(bytes);
    resources_.count_held(bytes);
    return bytes;
}
std::string GameContent::asset_path(assets::AssetId id) const {
    const auto meta = database_ ? database_->find(id) : std::nullopt;
    return meta ? meta->path : assets::to_string(id);
}
Result<assets::PackageResolution> GameContent::resolve_package(std::string_view name) const { return packages().resolve(name); }
std::string GameContent::package_name_of(assets::AssetId id) const { return packages().name_of(id).value_or(std::string{}); }
std::vector<std::string> GameContent::package_conflicts() const { packages(); return package_conflicts_; }

const GameContent::Resolved &GameContent::resolve(const AssetRef &ref, assets::AssetType type) const {
    const auto key = std::make_tuple(ref.id, ref.path, type);
    if (const auto found = resolved_.find(key); found != resolved_.end()) return found->second;
    Resolved result;
    const auto reason = [&]() -> std::string {
        if (!database_) return "there is no asset folder at " + folder_.generic_string();
        auto meta = database_->find(assets::AssetId{ref.id});
        if (!meta) meta = database_->find(std::string_view(ref.path));
        // An ID with nothing behind it and a path that has moved: the redirector left there knows where it went. A path
        // written as a package name ("/Game/...") is resolved the same way.
        if (!meta) {
            const std::string name = ref.path.starts_with('/') ? ref.path : std::string(game_mount) + "/" + ref.path;
            if (const auto found = resolve_package(name)) meta = database_->find(found.value().id);
        }
        if (!meta) return "it is not in the asset folder";
        if (type == assets::AssetType::Mesh) {
            auto loaded = database_->load_mesh(meta->id);
            if (!loaded) return loaded.error().message;
            result.mesh = resources_.mesh(meta->id, loaded.value().revision, loaded.value().data);
        } else if (type == assets::AssetType::Environment) {
            auto loaded = database_->load_environment(meta->id);
            if (!loaded) return loaded.error().message;
            result.environment = resources_.environment(meta->id, loaded.value().revision, loaded.value().data);
        } else if (type == assets::AssetType::Material) {
            const auto data = material(meta->id);
            if (!data) {
                auto loaded = database_->load_material(meta->id);
                return loaded ? std::string("it could not be read") : loaded.error().message;
            }
            renderer::MaterialDesc desc;
            desc.base_color = linear(Vec3{data->base_color[0], data->base_color[1], data->base_color[2]});
            desc.alpha = data->base_color[3]; desc.roughness = data->roughness; desc.metallic = data->metallic;
            const Vec3 emissive = linear(Vec3{data->emissive[0], data->emissive[1], data->emissive[2]});
            desc.emissive = {emissive.x * data->emissive_strength, emissive.y * data->emissive_strength, emissive.z * data->emissive_strength};
            desc.normal_scale = data->normal_scale; desc.occlusion_strength = data->occlusion_strength;
            desc.alpha_cutoff = data->alpha_cutoff; desc.double_sided = data->double_sided;
            desc.alpha_mode = data->alpha_mode == assets::AlphaMode::Mask ? renderer::AlphaMode::Mask : data->alpha_mode == assets::AlphaMode::Blend ? renderer::AlphaMode::Blend : renderer::AlphaMode::Opaque;
            desc.uv_scale_u = data->uv_scale[0]; desc.uv_scale_v = data->uv_scale[1];
            // A missing map is reported and the material still draws, with that slot's factor alone.
            std::string missing;
            const auto map = [&](const assets::MaterialTexture &texture, renderer::TextureHandle &out) {
                if (texture.empty()) return;
                const auto &found = resolve(AssetRef{texture.id.value, texture.path}, assets::AssetType::Texture);
                out = found.texture;
                if (!found.texture.index) missing += (missing.empty() ? "" : "; ") + found.problem;
            };
            map(data->base_color_map, desc.base_color_map);
            map(data->metallic_roughness_map, desc.metallic_roughness_map);
            map(data->normal_map, desc.normal_map);
            map(data->occlusion_map, desc.occlusion_map);
            map(data->emissive_map, desc.emissive_map);
            result.material = resources_.material(meta->id, desc);
            return missing;
        } else {
            auto loaded = database_->load_texture(meta->id);
            if (!loaded) return loaded.error().message;
            result.texture = resources_.texture(meta->id, loaded.value().revision, loaded.value().data);
        }
        return {};
    }();
    const char *kind = type == assets::AssetType::Mesh ? "Model '" : type == assets::AssetType::Material ? "Material '" : type == assets::AssetType::Environment ? "Environment '" : "Texture '";
    if (!reason.empty()) result.problem = kind + ref.path + "' cannot be used: " + reason;
    return resolved_.emplace(key, std::move(result)).first->second;
}
void GameContent::forget_resolved(assets::AssetType type) {
    ++resolved_revision_;
    for (auto it = resolved_.begin(); it != resolved_.end();)
        if (std::get<2>(it->first) == type) it = resolved_.erase(it); else ++it;
    if (type == assets::AssetType::AnimGraph) failed_graphs_.clear();
}
std::optional<assets::AssetMetadata> GameContent::asset_meta(const AssetRef &ref) const {
    if (!database_ || ref.empty()) return std::nullopt;
    auto meta = database_->find(assets::AssetId{ref.id});
    if (!meta) meta = database_->find(std::string_view(ref.path));
    return meta;
}
std::optional<assets::MaterialData> GameContent::material(assets::AssetId id) const {
    if (material_draft)
        if (const auto *draft = material_draft(id)) return *draft;
    if (!database_) return std::nullopt;
    auto loaded = database_->load_material(id);
    if (!loaded) return std::nullopt;
    return *loaded.value().data;
}
std::optional<assets::EffectData> GameContent::effect(assets::AssetId id) const {
    if (effect_draft)
        if (const auto *draft = effect_draft(id)) return *draft;
    if (!database_) return std::nullopt;
    auto loaded = database_->load_effect(id);
    if (!loaded) return std::nullopt;
    return *loaded.value().data;
}
std::optional<GameContent::EffectSource> GameContent::effect_source(const AssetRef &ref, std::string &problem) const {
    const auto reason = [&](const std::string &why) {
        problem = "Effect '" + ref.path + "' cannot be used: " + why;
        return std::nullopt;
    };
    if (!database_) return reason("there is no asset folder at " + folder_.generic_string());
    auto meta = database_->find(assets::AssetId{ref.id});
    if (!meta) meta = database_->find(std::string_view(ref.path));
    if (!meta) return reason("it is not in the asset folder");
    if (meta->type != assets::AssetType::Effect) return reason("it is not a particle effect");
    auto loaded = database_->load_effect(meta->id);
    if (!loaded) return reason(loaded.error().message);
    EffectSource source{meta->id, loaded.value().revision, loaded.value().data};
    // A draft keeps the saved revision, so emitters take its values without starting again.
    if (effect_draft)
        if (const auto *draft = effect_draft(meta->id)) source.data = std::make_shared<const assets::EffectData>(*draft);
    return source;
}
std::shared_ptr<const assets::MeshData> GameContent::model(const AssetRef &ref) const {
    return ref.empty() ? nullptr : resources_.find(resolve(ref, assets::AssetType::Mesh).mesh);
}
std::shared_ptr<const assets::AnimGraphData> GameContent::animgraph(const AssetRef &ref, std::string &problem) const {
    problem.clear();
    const auto reason = [&](const std::string &why) -> std::shared_ptr<const assets::AnimGraphData> {
        problem = "Animation graph '" + ref.path + "' cannot be used: " + why;
        return nullptr;
    };
    if (ref.empty()) return nullptr;
    if (!database_) return reason("there is no asset folder at " + folder_.generic_string());
    const auto meta = asset_meta(ref);
    if (!meta) return reason("it is not in the asset folder");
    if (meta->type != assets::AssetType::AnimGraph) return reason("it is not an animation graph (.animgraph)");
    // One that did not read is not read again for this revision (the database caches only what imports).
    const auto revision = database_->revision(meta->id);
    if (const auto failed = failed_graphs_.find(meta->id.value); failed != failed_graphs_.end() && failed->second.first == revision)
        return reason(failed->second.second);
    auto loaded = database_->load_animgraph(meta->id);
    if (!loaded) {
        failed_graphs_[meta->id.value] = {revision, loaded.error().message};
        return reason(loaded.error().message);
    }
    failed_graphs_.erase(meta->id.value);
    return loaded.value().data;
}

std::shared_ptr<const assets::ObjectData> GameContent::object(const AssetRef &ref, std::string &problem) const {
    problem.clear();
    const auto reason = [&](const std::string &why) -> std::shared_ptr<const assets::ObjectData> {
        problem = "Object file '" + ref.path + "' cannot be used: " + why;
        return nullptr;
    };
    if (ref.empty()) return nullptr;
    if (!database_) return reason("there is no asset folder at " + folder_.generic_string());
    const auto meta = asset_meta(ref);
    if (!meta) return reason("it is not in the asset folder");
    if (meta->type != assets::AssetType::Object) return reason("it is not an object file (.object)");
    if (object_draft)
        if (auto draft = object_draft(meta->id)) return draft;
    auto loaded = database_->load_object(meta->id);
    if (!loaded) return reason(loaded.error().message);
    return loaded.value().data;
}

std::shared_ptr<const animation::Rig> GameContent::rig_for(const std::shared_ptr<const assets::MeshData> &data, std::string &problem) const {
    problem.clear();
    if (!data || data->skin.empty()) { problem = "has no skeleton"; return nullptr; }
    auto found = rigs_.find(data.get());
    // Freed data's address can come back for other data.
    if (found != rigs_.end() && found->second.model.lock() != data) { rigs_.erase(found); found = rigs_.end(); }
    if (found == rigs_.end()) {
        RigEntry entry{data, nullptr, {}};
        if (auto built = animation::Rig::build(data->skin)) entry.rig = built.value();
        else entry.problem = built.error().message;
        found = rigs_.emplace(data.get(), std::move(entry)).first;
    }
    problem = found->second.problem;
    return found->second.rig;
}
std::shared_ptr<const animation::ClipSet> GameContent::clips_for(const EntityRecord &e, std::string &problem) const {
    problem.clear();
    const auto &a = e.components.animator;
    const auto &m = e.components.mesh;
    if (!a) return nullptr;
    const auto say = [&](const std::string &why) -> std::shared_ptr<const animation::ClipSet> {
        problem = "Animator on '" + e.name + "' cannot play: " + why;
        return nullptr;
    };
    if (!m || m->mesh_asset.empty()) return say("its entity draws no model");
    const auto data = model(m->mesh_asset);
    if (!data) return nullptr; // The mesh reports its own problem.
    std::string why;
    const auto skeleton = rig_for(data, why);
    if (!skeleton) return say("model '" + m->mesh_asset.path + "' " + why);
    auto source = data;
    if (!a->clips.empty()) {
        source = model(a->clips);
        if (!source) return say("its clips come from '" + a->clips.path + "', which cannot be loaded");
    }
    const auto key = std::make_pair(data.get(), source.get());
    auto found = clip_sets_.find(key);
    if (found != clip_sets_.end() && (found->second.model.lock() != data || found->second.source.lock() != source)) { clip_sets_.erase(found); found = clip_sets_.end(); }
    if (found == clip_sets_.end()) {
        ClipEntry entry{data, source, nullptr, {}};
        auto keys = source;
        if (database_ && std::ranges::any_of(source->clips, &assets::AnimationClip::keys_released))
            if (const auto meta = asset_meta(a->clips.empty() ? m->mesh_asset : a->clips))
                if (auto again = database_->read_mesh_again(meta->id)) keys = again.value();
        if (auto built = animation::ClipSet::build(skeleton, keys->skin, keys->clips, [](std::string_view name) { return names(name, flinch_word); })) entry.clips = built.value();
        else entry.problem = built.error().message;
        found = clip_sets_.emplace(key, std::move(entry)).first;
    }
    if (!found->second.clips) return say(found->second.problem);
    // An unknown clip rests, and gameplay can still play the others.
    if (!a->clip.empty() && !found->second.clips->find(a->clip)) (void)say("there is no clip '" + a->clip + "'");
    return found->second.clips;
}
const GameContent::Flesh &GameContent::flesh_for(const std::shared_ptr<const assets::MeshData> &data) const {
    auto found = flesh_.find(data.get());
    // Freed data's address can come back for other data.
    if (found != flesh_.end() && found->second.model.lock() != data) { flesh_.erase(found); found = flesh_.end(); }
    if (found != flesh_.end()) return found->second.flesh;
    FleshEntry entry{data, {std::vector<assets::Bounds>(data->skin.joints.size()), std::vector<char>(data->skin.joints.size(), 0)}};
    const auto &skin = data->skin;
    for (std::size_t v = 0; v < data->vertices.size() && v < skin.influences.size(); ++v) {
        // The strongest influence comes first.
        const auto b = skin.influences[v].binding[0];
        if (b >= skin.bindings.size() || skin.bindings[b].joint < 0) continue;
        const auto j = std::size_t(skin.bindings[b].joint);
        if (j >= entry.flesh.boxes.size()) continue;
        const auto p = assets::transform_point(skin.bindings[b].inverse_bind, data->vertices[v].position);
        auto &box = entry.flesh.boxes[j];
        if (!entry.flesh.any[j]) { box.min = box.max = p; entry.flesh.any[j] = 1; continue; }
        for (int k = 0; k < 3; ++k) { box.min[std::size_t(k)] = std::min(box.min[std::size_t(k)], p[std::size_t(k)]); box.max[std::size_t(k)] = std::max(box.max[std::size_t(k)], p[std::size_t(k)]); }
    }
    return flesh_.emplace(data.get(), std::move(entry)).first->second.flesh;
}

void GameContent::add_references(const Scene &scene, std::set<assets::AssetId> &used) const {
    const auto add = [&](const AssetRef &ref) {
        if (ref.empty()) return;
        if (!database_) return;
        auto meta = database_->find(assets::AssetId{ref.id});
        if (!meta) meta = database_->find(std::string_view(ref.path));
        if (!meta) return;
        used.insert(meta->id);
        if (meta->type == assets::AssetType::Effect) {
            if (const auto data = effect(meta->id); data && !data->texture.empty()) {
                auto image = database_->find(data->texture.id);
                if (!image) image = database_->find(std::string_view(data->texture.path));
                if (image) used.insert(image->id);
            }
            return;
        }
        if (meta->type != assets::AssetType::Material) return;
        if (const auto data = material(meta->id))
            for (const auto *texture : {&data->base_color_map, &data->metallic_roughness_map, &data->normal_map, &data->occlusion_map, &data->emissive_map})
                if (!texture->empty()) {
                    auto map = database_->find(texture->id);
                    if (!map) map = database_->find(std::string_view(texture->path));
                    if (map) used.insert(map->id);
                }
    };
    scene.for_each([&](const EntityView &e) {
        if (const auto *m = e.get<MeshComponent>()) {
            add(m->mesh_asset); add(m->texture); add(m->material);
            for (const auto &slot : m->material_slots) add(slot.material);
        }
        if (const auto *v = e.get<EnvironmentComponent>()) add(v->image);
        if (const auto *p = e.get<ParticleEmitterComponent>()) add(p->effect);
        if (const auto *a = e.get<AnimatorComponent>()) { add(a->clips); add(a->graph); }
        for (const auto &k : e.colliders()) add(k.model);
        if (const auto *i = e.get<InteractComponent>()) add(i->object);
    });
}
std::shared_ptr<const physics::TriangleSoup> GameContent::collision_geometry(const AssetRef &ref, std::string &problem) const {
    problem.clear();
    const auto data = model(ref);
    if (!data) { problem = "the model cannot be found or loaded"; return nullptr; }
    if (!data->skin.empty()) { problem = "the model is skinned: its triangles follow its skeleton, so they cannot collide"; return nullptr; }
    if (data->indices.size() < 3) { problem = "the model has no triangles"; return nullptr; }
    auto found = soups_.find(data.get());
    // Freed data's address can come back for other data.
    if (found != soups_.end() && found->second.model.lock() != data) { soups_.erase(found); found = soups_.end(); }
    if (found == soups_.end()) {
        std::vector<physics::Vec3> points(data->vertices.size());
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto &p = data->vertices[i].position;
            points[i] = {p[0], p[1], p[2]};
        }
        found = soups_.emplace(data.get(), SoupEntry{data, physics::make_triangle_soup(std::move(points), data->indices)}).first;
    }
    return found->second.soup;
}
physics::GeometrySource GameContent::geometry_source() const {
    return [this](const AssetRef &ref, std::string &problem) { return collision_geometry(ref, problem); };
}
physics::BoundsSource GameContent::bounds_source() const {
    return [this](const AssetRef &ref, std::string &problem) -> std::optional<physics::ModelBounds> {
        const auto data = model(ref);
        if (!data) { problem = "the model cannot be found or loaded"; return std::nullopt; }
        const auto &low = data->bounds.min, &high = data->bounds.max;
        return physics::ModelBounds{{double(low[0]), double(low[1]), double(low[2])}, {double(high[0]), double(high[1]), double(high[2])}};
    };
}

std::size_t GameContent::release_unused(const std::set<assets::AssetId> &used) {
    if (!database_) return 0;
    resources_.release_except(used);
    // Cached references to released assets would otherwise keep answering with handles that find nothing.
    for (auto it = resolved_.begin(); it != resolved_.end();) {
        const auto type = std::get<2>(it->first);
        auto meta = database_->find(assets::AssetId{std::get<0>(it->first)});
        if (!meta) meta = database_->find(std::string_view(std::get<1>(it->first)));
        const bool keep = type == assets::AssetType::Material || (meta && used.contains(meta->id));
        if (!keep) ++resolved_revision_;
        it = keep ? std::next(it) : resolved_.erase(it);
    }
    const auto freed = database_->unload_unused();
    // Skeletons and clips of models whose data is now gone.
    std::erase_if(clip_sets_, [](const auto &entry) { return entry.second.model.expired() || entry.second.source.expired(); });
    std::erase_if(rigs_, [](const auto &entry) { return entry.second.model.expired(); });
    std::erase_if(flesh_, [](const auto &entry) { return entry.second.model.expired(); });
    std::erase_if(soups_, [](const auto &entry) { return entry.second.model.expired(); });
    return freed;
}

std::size_t GameContent::release_clip_keys() {
    if (!database_) return 0;
    std::size_t freed = 0;
    for (const auto &[key, entry] : clip_sets_) {
        (void)key;
        const auto source = entry.source.lock();
        if (!source || !entry.clips || std::ranges::all_of(source->clips, &assets::AnimationClip::keys_released)) continue;
        for (const auto &[ref, resolved] : resolved_)
            if (std::get<2>(ref) == assets::AssetType::Mesh && resolved.mesh.index && resources_.find(resolved.mesh) == source) {
                freed += database_->release_clip_keys(resources_.mesh_asset(resolved.mesh.index));
                break;
            }
    }
    return freed;
}

scripting::ScriptLoader GameContent::script_loader() const {
    // Through the catalogue's own content, a folder or a pack; with no catalogue, nothing resolves anyway.
    if (database_) return scripting::package_loader(packages(), database_->source());
    return scripting::package_loader(packages());
}
std::function<std::string(const AssetRef &)> GameContent::script_names() const {
    return [this](const AssetRef &ref) {
        const auto name = package_name_of(assets::AssetId{ref.id});
        return name.empty() ? std::string(game_mount) + "/" + ref.path : name;
    };
}

} // namespace engine::runtime
