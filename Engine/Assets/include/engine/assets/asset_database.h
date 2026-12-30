#pragma once

// Catalogue and cache of the assets under one root directory.
// Trusted-host service (C-5): it reads files, so it is never exposed to agents or remote commands.
// Not thread safe; use from one thread.

#include "engine/assets/asset_types.h"
#include "engine/assets/content_source.h"
#include "engine/assets/object_file.h"
#include "engine/assets/virtual_paths.h"

#include <engine/core/Result.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace engine::assets {

// A problem found by scan() or validate_all(). The asset (if any) is excluded or failed to import.
struct AssetIssue {
	std::string path;
	std::string message;
};

enum class AssetState : std::uint8_t {
	Unknown, // id not in the catalogue
	Unloaded,
	Loaded,
	Failed,  // last import failed; load() retries
	Missing, // catalogued, but the source file is gone
};

[[nodiscard]] const char* to_string(AssetState state) noexcept;

// A cached asset. `revision` starts at 1 and increments on every reload(); renderers re-upload when it changes.
template <typename T>
struct LoadedAsset {
	AssetId id;
	std::uint32_t revision = 0;
	std::shared_ptr<const T> data;
};

using MeshAsset = LoadedAsset<MeshData>;
using TextureAsset = LoadedAsset<TextureData>;
using MaterialAsset = LoadedAsset<MaterialData>;
using EnvironmentAsset = LoadedAsset<EnvironmentData>;
using EffectAsset = LoadedAsset<EffectData>;
using AnimGraphAsset = LoadedAsset<AnimGraphData>;
using ObjectAsset = LoadedAsset<ObjectData>;

// A file decoded away from the database, ready for AssetDatabase::commit_import. Holds no database state. An object file is
// not decoded here: it may be based on another file of the database.
struct PreparedImport {
	std::filesystem::path source;
	AssetType type = AssetType::Unknown;
	std::shared_ptr<const MeshData> mesh;
	std::shared_ptr<const TextureData> texture;
	std::shared_ptr<const MaterialData> material;
	std::shared_ptr<const EnvironmentData> environment;
	std::shared_ptr<const EffectData> effect;
	std::shared_ptr<const AnimGraphData> animgraph;
};

// Reads and decodes a file with default settings. Touches nothing shared, so any thread may call it.
Result<PreparedImport> prepare_import(const std::filesystem::path& source, const ImportLimits& limits = {});

class AssetDatabase {
public:
	// root must be an existing directory. Nothing is read until scan().
	static Result<AssetDatabase> open(const std::filesystem::path& root, const ImportLimits& limits = {});
	// The same over any content: a folder, or a content pack (Milestone 7), which can be read but not changed. Every write
	// to a pack's database fails with InvalidState and changes nothing.
	static Result<AssetDatabase> open(std::shared_ptr<const ContentSource> source, const ImportLimits& limits = {});

	~AssetDatabase();
	AssetDatabase(AssetDatabase&& other) noexcept;
	AssetDatabase& operator=(AssetDatabase&& other) noexcept;
	AssetDatabase(const AssetDatabase&) = delete;
	AssetDatabase& operator=(const AssetDatabase&) = delete;

	// Rebuilds the catalogue from disk and returns the number of catalogued assets. Path, sidecar,
	// id-collision and case-collision problems become issues() and exclude the affected assets.
	// Cache entries survive when their asset keeps its id, path and settings.
	Result<std::size_t> scan();
	[[nodiscard]] std::span<const AssetIssue> issues() const noexcept;

	// Ascending by path.
	[[nodiscard]] std::vector<AssetMetadata> assets() const;
	[[nodiscard]] std::optional<AssetMetadata> find(AssetId id) const;
	// The path is normalized first.
	[[nodiscard]] std::optional<AssetMetadata> find(std::string_view path) const;
	// The same, and from a path an asset has moved away from, the redirectors there are followed.
	[[nodiscard]] std::optional<AssetMetadata> find_moved(std::string_view path) const;

	// Imports on first use, then returns the cached data. NotFound for unknown ids and missing files,
	// InvalidArgument for a type mismatch, ParseError for invalid content.
	Result<MeshAsset> load_mesh(AssetId id);
	Result<TextureAsset> load_texture(AssetId id);
	Result<MaterialAsset> load_material(AssetId id);
	Result<EnvironmentAsset> load_environment(AssetId id);
	Result<EffectAsset> load_effect(AssetId id);
	Result<AnimGraphAsset> load_animgraph(AssetId id);
	// An object file as it is after `based_on`: the files it is based on are loaded with it, and the revision of each file
	// based on one that changes (reload, save, or another asset at its path) increases too.
	Result<ObjectAsset> load_object(AssetId id);
	// The object file this one was based on when it was last read; null for none.
	[[nodiscard]] AssetId object_base(AssetId id) const;
	// What save_object_text() would say of a text, and what it reads as; with no id, what create_object_text() would. Writes nothing.
	Result<std::shared_ptr<const ObjectData>> check_object_text(AssetId id, std::string_view text);

	// Writes a new .material under a free name based on `path`, with a .meta holding a new random id, and rescans.
	Result<AssetId> create_material(std::string_view path, const MaterialData& material);
	// Replaces the file atomically; the cache holds the new value and the revision increases.
	Result<void> save_material(AssetId id, const MaterialData& material);
	// The same for particle effects (.effect).
	Result<AssetId> create_effect(std::string_view path, const EffectData& effect);
	Result<void> save_effect(AssetId id, const EffectData& effect);
	// The same for scripts (.lua), with the text as it is: the scripting runtime reads and checks it.
	Result<AssetId> create_script(std::string_view path, std::string_view text);
	// The same for animation graphs (.animgraph), written canonically (write_animgraph); comments are not kept.
	Result<AssetId> create_animgraph(std::string_view path, const AnimGraphData& graph);
	Result<void> save_animgraph(AssetId id, const AnimGraphData& graph);
	// The same from text as a person or a tool typed it (Milestone 11): checked with parse_animgraph first (nothing is
	// written when it does not read, and the error names its line), then written as it is, comments and all.
	Result<AssetId> create_animgraph_text(std::string_view path, std::string_view text);
	Result<void> save_animgraph_text(AssetId id, std::string_view text);
	// The same for object files (.object), with the text as it is.
	Result<AssetId> create_object_text(std::string_view path, std::string_view text);
	Result<void> save_object_text(AssetId id, std::string_view text);
	// Gives every path in every object file (rewrite_object_paths) to `path` and writes the files where its answer differs;
	// one that does not read is changed too. Returns how many were written.
	Result<std::size_t> fix_object_paths(const std::function<std::string(const std::string& path)>& path);
	// Replaces a model's clip events in its .meta (see normalize_clip_events). The model is not re-imported and its
	// revision stays; find() returns the new events at once.
	Result<void> set_clip_events(AssetId id, std::vector<ClipEvent> events);

	// Copies an outside file into the root under a free name, writes a .meta with a new random id, rescans and
	// loads it once. Nothing stays behind on failure. A file already under the root is just loaded.
	// InvalidArgument for unsupported file types, with the supported ones in the message.
	Result<AssetId> import_file(const std::filesystem::path& source);
	// The same for a file already decoded by prepare_import: the decoded data goes into the cache.
	Result<AssetId> commit_import(const PreparedImport& prepared);

	// Imports every catalogued asset without caching it; returns the failures.
	std::vector<AssetIssue> validate_all();

	[[nodiscard]] AssetState state(AssetId id) const;
	// What renderers compare to see a reload; 0 for an unknown id.
	[[nodiscard]] std::uint32_t revision(AssetId id) const;
	// Moves or renames the file and its .meta inside the root, keeping the id, so references by id keep working.
	// Fails without touching anything when the target exists or would be another asset type. With
	// `leave_redirector`, a redirector (virtual_paths.h) is left at the old path, naming the new one, as the editor
	// does; a redirector already at the new path is removed either way, since the asset takes that name.
	Result<void> move(AssetId id, std::string_view new_path, bool leave_redirector = false);
	// The redirectors found by the last scan, ascending by path. Files that are not valid redirectors are issues().
	[[nodiscard]] std::span<const Redirector> redirectors() const noexcept;
	// Deletes the redirector files at these paths (Redirector::path), then rescans. Returns how many went; paths that
	// are not redirectors are skipped.
	Result<std::size_t> remove_redirectors(std::span<const std::string> paths);
	// Counts scans, so a caller that keeps something built from the catalogue knows when to rebuild it.
	[[nodiscard]] std::uint64_t scans() const noexcept;
	// Checks every catalogued source file still exists; marks and returns the missing ones.
	std::vector<AssetId> find_missing();
	// Drops the cached data and bumps the revision; the next load re-imports.
	Result<void> reload(AssetId id);
	// Drops cached data nobody outside the database references. Returns how many entries were freed.
	std::size_t unload_unused();
	// Frees the keys of a cached model's clips, which take several times what is built from them (Milestone 14, slice 6c).
	// The model stays the same data, for whoever holds it: its clips keep their names and durations, with no tracks and
	// AnimationClip::keys_released set. For a host that built what it plays from them, on the owner thread, with nothing
	// reading the tracks. Returns the bytes freed: 0 for a model not in the cache or with no keys.
	std::size_t release_clip_keys(AssetId id);
	// The model read from its file again, beside the cached one, which stays as it is: for keys that were released.
	Result<std::shared_ptr<const MeshData>> read_mesh_again(AssetId id) const;
	[[nodiscard]] std::size_t cached_count() const noexcept;
	// Adds the models, textures and environments in the cache to a count (Milestone 14, slice 0).
	void count_held(HeldBytes& bytes) const;
	// The folder the database writes to; empty for a content pack.
	[[nodiscard]] const std::filesystem::path& root() const noexcept;
	// Where its files come from.
	[[nodiscard]] const std::shared_ptr<const ContentSource>& source() const noexcept;

private:
	struct Impl;
	Result<ObjectData> read_new_object(std::string_view text);
	Result<AssetId> import_source(const std::filesystem::path& source, const PreparedImport* prepared);
	explicit AssetDatabase(std::unique_ptr<Impl> impl) noexcept;
	std::unique_ptr<Impl> impl_;
};

} // namespace engine::assets
