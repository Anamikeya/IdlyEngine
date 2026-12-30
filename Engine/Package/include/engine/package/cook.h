#pragma once
// Cooking (Milestone 7, D4): what a game's scenes use, and only that, gathered into one content pack. From the scenes the
// project packages, the cook follows every reference: models and their .meta, materials and their maps, environments,
// effects and their images, scripts and what they require, and the assets that script values and Asset("...") in a
// script name. A scene a script loads with load_scene("...") written as text is packaged too, with what it uses (D7); one
// it names otherwise must be in Game.project's package_scene list. Redirectors are followed and not shipped: a reference
// that only a redirector finds is written into the packaged copy pointing at the asset itself. A reference to nothing is
// a problem, named with where it is; the plan cannot be written while it has any. The same project gives the same pack,
// byte for byte.
//
// The pack mirrors the project: Game.project and the scenes at its root, the asset folder under "Assets/".
#include <engine/assets/content_pack.h>
#include <engine/package/script_names.h>
#include <engine/package/texture_cook.h>
#include <engine/runtime/project_settings.h>
#include <engine/scene/Scene.hpp>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace engine::package {

inline constexpr std::string_view packed_assets_folder = runtime::project_assets_folder;

// A reference to nothing: the scene or asset it is in, the entity and component when it is in a scene, and what it names.
struct CookProblem {
    std::string file;      // A scene file, or an asset path under Assets.
    EntityId entity = 0;
    std::string entity_name, component;
    std::string message;
    [[nodiscard]] std::string text() const;
};

// For whom, beyond what Game.project says.
struct CookOptions {
    // Whose graphics chip the textures are compressed for, in a project with the line `textures compressed`; None packs
    // them as they are. A project without the line is packed as it is, whatever this says.
    TextureTarget textures = TextureTarget::Bc;
    // Compress them though no player draws them yet: for tests, and to measure. See player_draws_compressed_textures.
    bool undrawn = false;
};
// Until the renderer reads compressed textures (Milestone 14, slice 6b) a project with the line is packed as one without
// it, and the plan's notes say so: every pack that is made can be played.
inline constexpr bool player_draws_compressed_textures = false;

struct CookPlan {
    std::vector<assets::PackFile> files;  // What the pack holds, by its path there.
    std::vector<std::string> scenes;      // Scene files packaged, as Game.project names them.
    std::vector<std::string> assets;      // Asset paths packaged, ascending; their .meta goes with them.
    std::vector<std::string> unused;      // Catalogued assets left out, ascending.
    std::vector<std::string> fixed;       // References written to point past a redirector: "<where>: <old> -> <new>".
    std::vector<CookProblem> problems;    // References to nothing.
    // What the checker says about the packaged scripts (Milestone 13), by path: advice, which stops nothing. A script with
    // nothing to say is not in it.
    std::vector<ScriptFindings> script_findings;
    // More advice that stops nothing (Milestone 14): two actions on one key in a game with things to use.
    std::vector<std::string> notes;
    // Pictures to compress as the pack is written, into files of the pack's folder Textures; not among `files`.
    std::vector<TextureJob> textures;
    std::filesystem::path texture_cache;
    std::uint64_t texture_bytes = 0;      // Of the pictures as they are now: their share of `bytes`, for the progress.
    std::uint64_t bytes = 0;              // Of the files' contents, and of the pictures to compress.
    [[nodiscard]] bool ok() const { return problems.empty(); }
};

// What `project` would package with `settings`. Reads the project; writes nothing.
CookPlan plan_cook(const std::filesystem::path &project, const runtime::ProjectSettings &settings, const CookOptions &options = {});
// Writes the plan's pack, and first its compressed textures into the project's cache. A plan with problems is refused,
// naming the first few. `progress` as for assets::write_pack, from 0 to the plan's `bytes`.
Result<std::vector<assets::PackEntry>> write_cooked_pack(const CookPlan &, const std::filesystem::path &pack, const assets::PackProgress &progress = {},
                                                         TextureReport *textures = nullptr);

} // namespace engine::package
