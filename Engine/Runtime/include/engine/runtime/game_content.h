#pragma once
// A game's content as the runtime uses it (Milestone 7, D1): the asset folder's catalogue, the renderer's copies of what
// is drawn, package names, and what models give animation and ragdolls. The editor and the player each hold one, so
// both resolve a scene's references the same way. Owner thread only.
#include <engine/animation/animation.h>
#include <engine/assets/asset_database.h>
#include <engine/assets/virtual_paths.h>
#include <engine/physics/scene_physics.h>
#include <engine/renderer/ResourceRegistry.hpp>
#include <engine/scene/Scene.hpp>
#include <engine/scripting/script_types.h>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace engine::runtime {

class GameContent {
public:
    // The mount point of the asset folder.
    static constexpr std::string_view game_mount = "/Game";
    // What a reference resolved to: a handle of the kind asked for, or zero with the reason in `problem`.
    struct Resolved {
        renderer::MeshHandle mesh;
        renderer::TextureHandle texture;
        renderer::MaterialHandle material;
        renderer::EnvironmentHandle environment;
        std::string problem;
    };
    struct EffectSource { assets::AssetId id; std::uint32_t revision = 0; std::shared_ptr<const assets::EffectData> data; };
    // The flesh of each joint of a model, for sizing ragdolls: the box, in the joint's own space, of the vertices it moves
    // more than any other joint does.
    struct Flesh { std::vector<assets::Bounds> boxes; std::vector<char> any; };

    // A material or effect being edited, which wins over its file; the editor sets these, a game leaves them empty.
    std::function<const assets::MaterialData *(assets::AssetId)> material_draft;
    std::function<const assets::EffectData *(assets::AssetId)> effect_draft;
    std::function<std::shared_ptr<const assets::ObjectData>(assets::AssetId)> object_draft; // Null: none.

    // Forgets everything and mounts `folder` as /Game, cataloguing it when it exists. It may not exist yet.
    Result<void> open(const std::filesystem::path &folder);
    // Mounts `folder` as /Game and catalogues nothing, for a host with no project yet.
    Result<void> mount(const std::filesystem::path &folder);
    // The same as open() over content that is not a folder: a content pack (Milestone 7, D3), whose files cannot be
    // changed. folder() is then empty.
    Result<void> open(std::shared_ptr<const assets::ContentSource> content);
    const std::filesystem::path &folder() const { return folder_; }
    // The catalogue, empty when there is no asset folder. Looking something up loads it, which changes no document, so
    // these answer for a const content too.
    std::optional<assets::AssetDatabase> &database() const { return database_; }
    renderer::ResourceRegistry &resources() const { return resources_; }

    // ---- Package names (Milestone 5, slice 7) ----
    // Indexed again whenever the catalogue has been scanned since. Safe to resolve with from any thread.
    const assets::VirtualFileSystem &packages() const;
    Result<assets::PackageResolution> resolve_package(std::string_view name) const;
    // "/Game/Textures/Brick", or "" when the asset is not catalogued.
    std::string package_name_of(assets::AssetId) const;
    std::vector<std::string> package_conflicts() const;

    // ---- References ----
    // Resolves once and caches until forget_resolved(). An ID with nothing behind it falls back to the path, and a path
    // that moved to its redirector.
    const Resolved &resolve(const AssetRef &, assets::AssetType) const;
    void forget_resolved() { resolved_.clear(); failed_graphs_.clear(); ++resolved_revision_; }
    void forget_resolved(assets::AssetType);
    // Changes when what resolve() answered may be answered otherwise (forgotten, released, another folder), for a host
    // that keeps answers (SceneLooks). Never 0.
    std::uint64_t resolved_revision() const noexcept { return resolved_revision_; }
    std::optional<assets::AssetMetadata> asset_meta(const AssetRef &) const;
    // A draft while one is being edited, otherwise the saved file.
    std::optional<assets::MaterialData> material(assets::AssetId) const;
    std::optional<assets::EffectData> effect(assets::AssetId) const;
    // The effect a reference names, with a draft winning over the file; `problem` says why there is none.
    std::optional<EffectSource> effect_source(const AssetRef &, std::string &problem) const;
    // The model a reference names, loading it if needed; null when it cannot be resolved.
    std::shared_ptr<const assets::MeshData> model(const AssetRef &) const;
    // The animation graph a reference names (Milestone 11), loading it if needed: the same data while its file is
    // unchanged, new data for a new revision. Null with the reason in `problem`.
    std::shared_ptr<const assets::AnimGraphData> animgraph(const AssetRef &, std::string &problem) const;

    // The object or character file a reference names (Milestone 14), loading it if needed. Null with the reason in `problem`.
    std::shared_ptr<const assets::ObjectData> object(const AssetRef &, std::string &problem) const;

    // ---- What models give animation and ragdolls, kept until their model data is freed ----
    std::shared_ptr<const animation::Rig> rig_for(const std::shared_ptr<const assets::MeshData> &, std::string &problem) const;
    // The clips an entity's animator plays, bound to its model's skeleton; null with the reason in `problem`.
    std::shared_ptr<const animation::ClipSet> clips_for(const EntityRecord &, std::string &problem) const;
    const Flesh &flesh_for(const std::shared_ptr<const assets::MeshData> &) const;
    // A model's triangles for a Mesh or Hull collider (Milestone 10), made once per model data; null with the reason in
    // `problem` for a model that cannot be found or is skinned (its triangles follow a skeleton).
    std::shared_ptr<const physics::TriangleSoup> collision_geometry(const AssetRef &, std::string &problem) const;
    // collision_geometry as ScenePhysics takes it.
    physics::GeometrySource geometry_source() const;
    // The box around a model, for instance sets that collide by it; a skinned model has one too (Milestone 12).
    physics::BoundsSource bounds_source() const;

    // ---- Resource lifetime ----
    // The assets a scene's references name, with materials' maps and effects' images, added to `used`.
    void add_references(const Scene &, std::set<assets::AssetId> &used) const;
    // Frees the CPU data of every asset not in `used`; a later reference loads it again. Returns how many were freed.
    std::size_t release_unused(const std::set<assets::AssetId> &used);

    // Frees the keys the clips built so far were made from (Milestone 14, slice 6c): what plays them needs the built ones
    // alone. A host that shows or plays models' clips itself, as the editor does, does not call this. Clips asked for later on
    // another skeleton read the model's file again. Returns the bytes freed.
    std::size_t release_clip_keys();

    // The main memory the decoded models, textures and environments take, of the catalogue's cache and the renderer's
    // copies, which mostly are the same data and count once (Milestone 14, slice 0).
    assets::HeldBytes held_bytes() const;
    // An asset's path in the asset folder, or its id when it is not catalogued.
    std::string asset_path(assets::AssetId) const;

    // ---- Scripts ----
    // Scripts by package name, through /Game, and the name a scene's script reference loads by.
    scripting::ScriptLoader script_loader() const;
    std::function<std::string(const AssetRef &)> script_names() const;

private:
    std::filesystem::path folder_;
    mutable std::optional<assets::AssetDatabase> database_;
    mutable renderer::ResourceRegistry resources_;
    mutable std::map<std::tuple<std::uint64_t, std::string, assets::AssetType>, Resolved> resolved_;
    std::uint64_t resolved_revision_ = 1;
    // Animation graphs that did not read, by id: the revision tried and why. Not read again every frame until the asset
    // is reloaded (its revision changes) or the references are forgotten (a rescan).
    mutable std::map<std::uint64_t, std::pair<std::uint32_t, std::string>> failed_graphs_;
    mutable assets::VirtualFileSystem packages_;
    mutable std::optional<std::uint64_t> packages_scans_;
    mutable std::vector<std::string> package_conflicts_;
    // Skeletons and clips built from models, by the model data they came from. A model reloaded from disk is new data, so
    // it gets a new rig. An entry whose model data has been freed is stale: it is rebuilt if asked for, and dropped when
    // unused assets are released.
    struct RigEntry { std::weak_ptr<const assets::MeshData> model; std::shared_ptr<const animation::Rig> rig; std::string problem; };
    struct ClipEntry { std::weak_ptr<const assets::MeshData> model, source; std::shared_ptr<const animation::ClipSet> clips; std::string problem; };
    struct FleshEntry { std::weak_ptr<const assets::MeshData> model; Flesh flesh; };
    mutable std::map<const assets::MeshData *, RigEntry> rigs_;
    mutable std::map<std::pair<const assets::MeshData *, const assets::MeshData *>, ClipEntry> clip_sets_;
    mutable std::map<const assets::MeshData *, FleshEntry> flesh_;
    struct SoupEntry { std::weak_ptr<const assets::MeshData> model; std::shared_ptr<const physics::TriangleSoup> soup; };
    mutable std::map<const assets::MeshData *, SoupEntry> soups_;
};

} // namespace engine::runtime
