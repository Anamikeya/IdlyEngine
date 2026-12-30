#include <engine/runtime/content_loading.h>
#include <algorithm>
#include <utility>

namespace engine::runtime {
namespace {
// The part of the bar that reading the lists takes.
constexpr double names_share = 0.05;
// What an asset costs whatever its size, in bytes of a file.
constexpr std::uint64_t least_weight = 4096;
}

ContentLoading::ContentLoading(const GameContent &content, const SceneSnapshot &scene) : content_(content) {
    using assets::AssetType;
    const auto model = [&](const AssetRef &ref) {
        add(models_, ref, AssetType::Mesh, "model", [this, ref] { (void)content_.resolve(ref, AssetType::Mesh); });
    };
    const auto material = [&](const AssetRef &ref) {
        add(names_, ref, AssetType::Material, "material", [this, ref] {
            const auto meta = content_.asset_meta(ref);
            const auto data = meta && meta->type == AssetType::Material ? content_.material(meta->id) : std::nullopt;
            if (data)
                for (const auto *map : {&data->base_color_map, &data->metallic_roughness_map, &data->normal_map, &data->occlusion_map, &data->emissive_map}) add_texture(*map);
            // Its maps are there by then, so this is only what it says of them.
            add(rest_, ref, AssetType::Material, "surface", [this, ref] { (void)content_.resolve(ref, AssetType::Material); });
        });
    };
    for (const auto &e : scene.entities) {
        const auto &c = e.components;
        if (const auto &m = c.mesh) {
            model(m->mesh_asset);
            if (!m->texture.empty()) add_texture({assets::AssetId{m->texture.id}, m->texture.path});
            material(m->material);
            for (const auto &slot : m->material_slots) material(slot.material);
        }
        for (const auto &collider : c.colliders) {
            if (collider.model.empty()) continue;
            model(collider.model);
            add(made_, collider.model, AssetType::Mesh, "collision shape of", [this, ref = collider.model] {
                std::string problem;
                (void)content_.collision_geometry(ref, problem);
            });
        }
        if (c.instances && c.mesh && (c.instances->collide == InstanceCollision::Hull || c.instances->collide == InstanceCollision::Mesh))
            add(made_, c.mesh->mesh_asset, AssetType::Mesh, "collision shape of", [this, ref = c.mesh->mesh_asset] {
                std::string problem;
                (void)content_.collision_geometry(ref, problem);
            });
        if (const auto &a = c.animator) {
            model(a->clips);
            add(rest_, a->graph, AssetType::AnimGraph, "animation graph", [this, ref = a->graph] {
                std::string problem;
                (void)content_.animgraph(ref, problem);
            });
            if (c.mesh) {
                // By model and by where the clips are from, as the content keeps them. Only what clips_for() reads.
                EntityRecord record;
                record.id = e.id;
                record.name = e.name;
                record.components.mesh = c.mesh;
                record.components.animator = c.animator;
                add(made_, a->clips.empty() ? c.mesh->mesh_asset : a->clips, AssetType::Mesh, ("clips for " + c.mesh->mesh_asset.path + " from").c_str(), [this, record] {
                    std::string problem;
                    (void)content_.clips_for(record, problem);
                });
            }
        }
        if (c.ragdoll && c.mesh)
            add(made_, c.mesh->mesh_asset, AssetType::Mesh, "ragdoll of", [this, ref = c.mesh->mesh_asset] {
                if (const auto data = content_.model(ref); data && !data->skin.empty()) (void)content_.flesh_for(data);
            });
        if (const auto &p = c.emitter)
            add(names_, p->effect, AssetType::Effect, "effect", [this, ref = p->effect] {
                std::string problem;
                if (const auto effect = content_.effect_source(ref, problem); effect && !effect->data->texture.empty()) add_texture(effect->data->texture);
            });
        if (const auto &i = c.interact)
            add(names_, i->object, AssetType::Object, "object", [this, ref = i->object] {
                std::string problem;
                (void)content_.object(ref, problem);
            });
        if (const auto &v = c.environment; v && v->source == EnvironmentSource::Image)
            add(rest_, v->image, AssetType::Environment, "environment", [this, ref = v->image] { (void)content_.resolve(ref, AssetType::Environment); });
    }
    if (names_.empty()) list();
}

void ContentLoading::add(std::vector<Item> &to, const AssetRef &ref, assets::AssetType type, const char *kind, std::function<void()> load) {
    if (ref.empty() || !known_.emplace(ref.id, ref.path, type, kind).second) return;
    const auto meta = content_.asset_meta(ref);
    to.push_back({std::string(kind) + " " + ref.path, least_weight + (meta && (&to == &models_ || &to == &textures_ || type == assets::AssetType::Environment) ? meta->source_bytes : 0),
                  std::move(load)});
}

void ContentLoading::add_texture(const assets::MaterialTexture &texture) {
    if (texture.empty()) return;
    const AssetRef ref{texture.id.value, texture.path};
    add(textures_, ref, assets::AssetType::Texture, "image", [this, ref] { (void)content_.resolve(ref, assets::AssetType::Texture); });
}

void ContentLoading::run(Item &item) {
    const auto from = std::chrono::steady_clock::now();
    item.load();
    item.load = nullptr;
    if (const auto took = std::chrono::steady_clock::now() - from; took > slowest_.took) slowest_ = {item.what, took};
}

void ContentLoading::list() {
    for (auto *found : {&models_, &made_, &textures_, &rest_}) {
        for (auto &item : *found) {
            weight_ += item.weight;
            items_.push_back(std::move(item));
        }
        found->clear();
    }
}

bool ContentLoading::step(std::chrono::nanoseconds budget) {
    const auto from = std::chrono::steady_clock::now();
    bool ran = false;
    const auto over = [&] { return ran && std::chrono::steady_clock::now() - from >= budget; };
    while (read_ < names_.size()) {
        run(names_[read_++]); // Adds to the other lists, never to this one.
        ran = true;
        if (read_ == names_.size()) list();
        else if (over()) return false;
    }
    while (loaded_ < items_.size() && !over()) {
        auto &item = items_[loaded_++];
        run(item);
        ran = true;
        weight_loaded_ += item.weight;
    }
    return done();
}

double ContentLoading::fraction() const {
    if (done()) return 1;
    const double share = names_.empty() ? 0 : names_share;
    return (names_.empty() ? 0 : share * double(read_) / double(names_.size())) + (weight_ ? (1 - share) * double(weight_loaded_) / double(weight_) : 0);
}

} // namespace engine::runtime
