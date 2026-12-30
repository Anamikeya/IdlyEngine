#include "engine/assets/asset_database.h"

#include "engine/assets/content_source.h"
#include "engine/assets/importers.h"
#include "engine/assets/packed_texture.h"
#include "engine/assets/virtual_paths.h"

#include <algorithm>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>

namespace engine::assets {
namespace fs = std::filesystem;

namespace {

std::string utf8(const fs::path& path)
{
	const auto u8 = path.generic_u8string();
	return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

fs::path from_utf8(const std::string& text)
{
	return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

std::string lowercase(std::string text)
{
	std::transform(text.begin(), text.end(), text.begin(),
		[](char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; });
	return text;
}

bool ends_with_meta(const std::string& path)
{
	return path.size() > 5 && lowercase(path.substr(path.size() - 5)) == ".meta";
}

bool ends_with_redirect(const std::string& path)
{
	const std::size_t n = redirector_extension.size();
	return path.size() > n && lowercase(path.substr(path.size() - n)) == redirector_extension;
}

bool inside(const fs::path& root, const fs::path& candidate)
{
	const fs::path relative = candidate.lexically_relative(root);
	return !relative.empty() && *relative.begin() != ".." && !relative.is_absolute();
}

bool has_extension(const std::string& path, std::string_view extension)
{
	return path.size() >= extension.size() && lowercase(path.substr(path.size() - extension.size())) == extension;
}

} // namespace

const char* to_string(AssetState state) noexcept
{
	switch (state) {
	case AssetState::Unknown:
		return "unknown";
	case AssetState::Unloaded:
		return "unloaded";
	case AssetState::Loaded:
		return "loaded";
	case AssetState::Failed:
		return "failed";
	case AssetState::Missing:
		return "missing";
	}
	return "unknown";
}

struct AssetDatabase::Impl {
	struct Entry {
		AssetMetadata meta;
		AssetState state = AssetState::Unloaded;
		std::uint32_t revision = 1;
		std::shared_ptr<const MeshData> mesh;
		std::shared_ptr<const TextureData> texture;
		std::shared_ptr<const MaterialData> material;
		std::shared_ptr<const EnvironmentData> environment;
		std::shared_ptr<const EffectData> effect;
		std::shared_ptr<const AnimGraphData> animgraph;
		std::shared_ptr<const ObjectData> object;
		// What an object file was based on when it was last read, also when that failed: the path in it, empty for none, and
		// the asset found there, null for none.
		std::string base_path;
		AssetId base;

		[[nodiscard]] bool cached() const noexcept { return mesh || texture || material || environment || effect || animgraph || object; }
		void drop() noexcept
		{
			mesh.reset();
			texture.reset();
			material.reset();
			environment.reset();
			effect.reset();
			animgraph.reset();
			object.reset();
		}
	};

	fs::path root; // Where writes go; empty for a content pack, which cannot be changed.
	std::shared_ptr<const ContentSource> source;
	ImportLimits limits;
	std::map<AssetId, Entry> by_id;
	std::map<std::string, AssetId> by_path;
	std::vector<AssetIssue> issues;
	std::vector<Redirector> redirectors; // Ascending by path.
	std::uint64_t scans = 0;
	std::vector<AssetId> reading; // The object files being read, each based on the next.

	fs::path source_of(const AssetMetadata& meta) const { return root / from_utf8(meta.path); }
	fs::path redirector_file(const std::string& path) const { return root / from_utf8(path + std::string(redirector_extension)); }

	// All reads go through the content source, which keeps them inside the asset root.
	Result<std::vector<std::uint8_t>> read(const std::string& path, std::uint64_t max_bytes) const { return source->read(path, max_bytes); }
	bool writable() const { return !root.empty(); }
	Error read_only() const
	{
		return fail(ErrorCode::InvalidState, "the assets are in a content pack, which cannot be changed: " + source->where());
	}

	Result<std::shared_ptr<const MeshData>> import_mesh(const AssetMetadata& meta) const
	{
		auto bytes = read(meta.path, limits.max_source_bytes);
		if (!bytes) {
			return bytes.error();
		}
		const auto& b = bytes.value();
		auto mesh = has_extension(meta.path, ".glb")
			? import_glb(b, meta.settings, limits, [&](std::string_view file) -> Result<std::shared_ptr<const TextureData>> {
				  auto found = packed(std::string(file));
				  if (!found) {
					  return found.error();
				  }
				  TextureData texture;
				  texture.packed.fill(found.value());
				  return std::make_shared<const TextureData>(std::move(texture));
			  })
			: import_obj(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()), meta.settings, limits);
		if (!mesh) {
			return mesh.error();
		}
		// Not made as const: release_clip_keys() frees part of it later.
		return std::shared_ptr<const MeshData>(std::make_shared<MeshData>(std::move(mesh.value())));
	}

	// A picture that packing took out of an asset, by its file in the pack. Read when it is drawn, not here.
	Result<std::shared_ptr<const PackedTexture>> packed(std::string file) const
	{
		auto pack = source->whole();
		if (!pack) {
			return fail(ErrorCode::InvalidState, "its pictures were compressed when the game was packed, and can only be read from that pack");
		}
		return std::make_shared<const PackedTexture>(std::move(pack), std::move(file));
	}

	Result<std::shared_ptr<const TextureData>> import_texture_set(std::span<const std::uint8_t> bytes) const
	{
		const auto set = parse_texture_set(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
		if (!set) {
			return set.error();
		}
		TextureData texture;
		for (std::size_t use = 0; use < texture_uses; ++use) {
			if (set.value().files[use].empty()) {
				continue;
			}
			auto found = packed(set.value().files[use]);
			if (!found) {
				return found.error();
			}
			texture.packed[use] = std::move(found.value());
		}
		return std::make_shared<const TextureData>(std::move(texture));
	}

	Result<std::shared_ptr<const TextureData>> import_texture(const AssetMetadata& meta) const
	{
		auto bytes = read(meta.path, limits.max_source_bytes);
		if (!bytes) {
			return bytes.error();
		}
		if (is_texture_set(bytes.value())) {
			return import_texture_set(bytes.value());
		}
		auto texture = import_image_file(meta.path, bytes.value(), meta.settings, limits);
		if (!texture) {
			return texture.error();
		}
		return std::make_shared<const TextureData>(std::move(texture.value()));
	}

	Result<std::shared_ptr<const MaterialData>> import_material(const AssetMetadata& meta) const
	{
		auto bytes = read(meta.path, 1024 * 1024);
		if (!bytes) {
			return bytes.error();
		}
		const auto& b = bytes.value();
		auto material = parse_material(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
		if (!material) {
			return material.error();
		}
		return std::make_shared<const MaterialData>(std::move(material.value()));
	}

	Result<std::shared_ptr<const EffectData>> import_effect(const AssetMetadata& meta) const
	{
		auto bytes = read(meta.path, 1024 * 1024);
		if (!bytes) {
			return bytes.error();
		}
		const auto& b = bytes.value();
		auto effect = parse_effect(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
		if (!effect) {
			return effect.error();
		}
		return std::make_shared<const EffectData>(std::move(effect.value()));
	}

	Result<std::shared_ptr<const AnimGraphData>> import_animgraph(const AssetMetadata& meta) const
	{
		auto bytes = read(meta.path, 1024 * 1024);
		if (!bytes) {
			return bytes.error();
		}
		const auto& b = bytes.value();
		auto graph = parse_animgraph(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
		if (!graph) {
			return graph.error();
		}
		return std::make_shared<const AnimGraphData>(std::move(graph.value()));
	}

	// The asset at a path, or where the redirectors there lead. Null: none.
	AssetId follow(const std::string& path) const
	{
		std::string now = path;
		for (std::size_t step = 0; step <= VirtualFileSystem::max_redirects; ++step) {
			if (const auto it = by_path.find(now); it != by_path.end()) {
				return it->second;
			}
			const auto moved = std::lower_bound(redirectors.begin(), redirectors.end(), now, [](const Redirector& r, const std::string& p) { return r.path < p; });
			if (moved == redirectors.end() || moved->path != now) {
				break;
			}
			if (by_id.contains(moved->id)) {
				return moved->id;
			}
			now = moved->target;
		}
		return {};
	}

	// The file an object file is based on, for parse_object().
	Result<std::shared_ptr<const ObjectData>> load_base(AssetId of, const std::string& path)
	{
		const AssetId base = follow(path);
		Entry& entry = by_id.at(of);
		entry.base_path = path;
		entry.base = base;
		if (base.is_null()) {
			return fail(ErrorCode::NotFound, "there is no file \"" + path + "\" in the asset folder");
		}
		// A ring closes at a file being read, also when the way there leads over files read before.
		std::string ring;
		std::set<AssetId> seen;
		for (AssetId at = base; !at.is_null() && seen.insert(at).second;) {
			const auto it = by_id.find(at);
			if (it == by_id.end()) {
				break;
			}
			ring += " is based on " + it->second.meta.path;
			if (auto start = std::find(reading.begin(), reading.end(), at); start != reading.end()) {
				// Told from there: the files being read since, the last of them `of`, and then the way walked here.
				std::string told = it->second.meta.path;
				while (++start != reading.end()) {
					told += " is based on " + by_id.at(*start).meta.path + ", which";
				}
				return fail(ErrorCode::ParseError, "a ring: " + told + ring);
			}
			ring += ", which";
			at = it->second.base;
		}
		auto loaded = load_object(base);
		if (!loaded) {
			return loaded.error();
		}
		return loaded.value().data;
	}

	Result<std::shared_ptr<const ObjectData>> parse_object_of(AssetId id, std::string_view text)
	{
		Entry& entry = by_id.at(id);
		entry.base_path.clear();
		entry.base = {};
		reading.push_back(id);
		auto object = parse_object(text, [&](const std::string& path) { return load_base(id, path); });
		reading.pop_back();
		if (!object) {
			return object.error();
		}
		return std::make_shared<const ObjectData>(std::move(object.value()));
	}

	Result<std::shared_ptr<const ObjectData>> import_object(const AssetMetadata& meta)
	{
		auto bytes = read(meta.path, 1024 * 1024);
		if (!bytes) {
			return bytes.error();
		}
		const auto& b = bytes.value();
		return parse_object_of(meta.id, std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
	}

	Result<ObjectAsset> load_object(AssetId id)
	{
		return load<ObjectData>(id, AssetType::Object, &Entry::object, [this](const AssetMetadata& meta) { return import_object(meta); });
	}

	// The object files based on these, over any number of files, are read again when next asked for.
	void outdate_based_on(std::set<AssetId> changed)
	{
		for (bool grew = !changed.empty(); grew;) {
			grew = false;
			for (auto& [id, entry] : by_id) {
				if (!entry.base.is_null() && changed.contains(entry.base) && changed.insert(id).second) {
					entry.drop();
					entry.state = AssetState::Unloaded;
					++entry.revision;
					grew = true;
				}
			}
		}
	}

	// Writes a new text asset of `type` under a free name based on `path`, with a .meta holding a new random id.
	Result<AssetId> create_text(AssetDatabase& db, std::string_view path, AssetType type, const char* noun,
		const char* extension, const std::string& content)
	{
		if (!writable()) {
			return read_only();
		}
		auto normalized = normalize_asset_path(path);
		if (!normalized) {
			return fail(ErrorCode::InvalidArgument, std::string("the ") + noun + " name cannot be used: " + normalized.error().message);
		}
		if (asset_type_for(normalized.value()) != type) {
			return fail(ErrorCode::InvalidArgument, std::string(*noun == 'o' ? "an " : "a ") + noun + "'s file name must end in " + extension);
		}
		const fs::path target = free_name(root / from_utf8(normalized.value()));
		std::error_code ec;
		fs::create_directories(target.parent_path(), ec);
		if (ec) {
			return fail(ErrorCode::InvalidState, "cannot create the folder for " + normalized.value());
		}
		fs::path meta_path = target;
		meta_path += ".meta";
		const AssetId id = new_id();
		const auto undo = [&] {
			std::error_code ignored;
			fs::remove(target, ignored);
			fs::remove(meta_path, ignored);
			(void)db.scan();
		};
		if (auto written = write_atomic(target, content); !written) {
			return written.error();
		}
		if (auto written = write_atomic(meta_path, write_meta(MetaFile{id, {}})); !written) {
			undo();
			return written.error();
		}
		if (auto scanned = db.scan(); !scanned) {
			undo();
			return scanned.error();
		}
		if (!db.find(id)) {
			undo();
			return fail(ErrorCode::InvalidArgument, normalized.value() + " could not be catalogued");
		}
		return id;
	}

	Result<std::shared_ptr<const EnvironmentData>> import_environment(const AssetMetadata& meta) const
	{
		auto bytes = read(meta.path, limits.max_source_bytes);
		if (!bytes) {
			return bytes.error();
		}
		auto environment = import_hdr(bytes.value(), limits);
		if (!environment) {
			return environment.error();
		}
		return std::make_shared<const EnvironmentData>(std::move(environment.value()));
	}

	// Writes bytes beside the target and moves them over it, so a failure leaves the old file.
	Result<void> write_atomic(const fs::path& target, std::string_view text) const
	{
		fs::path temporary = target;
		temporary += ".tmp";
		{
			std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
			out.write(text.data(), static_cast<std::streamsize>(text.size()));
			if (!out) {
				return fail(ErrorCode::InvalidState, "cannot write " + utf8(temporary));
			}
		}
		std::error_code ec;
		fs::rename(temporary, target, ec);
		if (ec) {
			fs::remove(temporary, ec);
			return fail(ErrorCode::InvalidState, "cannot replace " + utf8(target));
		}
		return {};
	}

	AssetId new_id() const
	{
		std::random_device random;
		AssetId id;
		do {
			id.value = (static_cast<std::uint64_t>(random()) << 32) | random();
		} while (id.is_null() || by_id.contains(id));
		return id;
	}

	// A free name beside `wanted`: "model.glb", then "model_1.glb", ...
	fs::path free_name(const fs::path& wanted) const
	{
		std::error_code ec;
		const fs::path stem = wanted.stem(), extension = wanted.extension(), folder = wanted.parent_path();
		fs::path target = wanted;
		for (int i = 1; fs::exists(target, ec) || fs::exists(fs::path(target) += ".meta", ec); ++i) {
			target = folder / (fs::path(stem) += "_" + std::to_string(i));
			target += extension;
		}
		return target;
	}

	template <typename T, typename Import>
	Result<LoadedAsset<T>> load(AssetId id, AssetType type, std::shared_ptr<const T> Entry::*slot, Import import)
	{
		const auto it = by_id.find(id);
		if (it == by_id.end()) {
			return fail(ErrorCode::NotFound, "unknown asset id " + to_string(id));
		}
		Entry& e = it->second;
		if (e.meta.type != type) {
			return fail(ErrorCode::InvalidArgument,
				"asset " + e.meta.path + " is a " + assets::to_string(e.meta.type) + ", not a " + assets::to_string(type));
		}
		if (e.*slot) {
			return LoadedAsset<T>{id, e.revision, e.*slot};
		}
		auto data = import(e.meta);
		if (!data) {
			e.state = data.error().code == ErrorCode::NotFound ? AssetState::Missing : AssetState::Failed;
			Error error = data.error();
			error.message = e.meta.path + ": " + error.message;
			return error;
		}
		e.*slot = std::move(data.value());
		e.state = AssetState::Loaded;
		return LoadedAsset<T>{id, e.revision, e.*slot};
	}
};

AssetDatabase::AssetDatabase(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
AssetDatabase::~AssetDatabase() = default;
AssetDatabase::AssetDatabase(AssetDatabase&& other) noexcept = default;
AssetDatabase& AssetDatabase::operator=(AssetDatabase&& other) noexcept = default;

Result<AssetDatabase> AssetDatabase::open(const fs::path& root, const ImportLimits& limits)
{
	auto source = folder_content(root);
	if (!source) {
		return source.error();
	}
	return open(std::move(source.value()), limits);
}

Result<AssetDatabase> AssetDatabase::open(std::shared_ptr<const ContentSource> source, const ImportLimits& limits)
{
	if (!source) {
		return fail(ErrorCode::InvalidArgument, "an asset database needs a content source");
	}
	auto impl = std::make_unique<Impl>();
	impl->root = source->folder();
	impl->source = std::move(source);
	impl->limits = limits;
	return AssetDatabase(std::move(impl));
}

Result<std::size_t> AssetDatabase::scan()
{
	Impl& db = *impl_;
	std::vector<AssetIssue> issues;
	std::set<std::string> metas;      // Relative paths of sidecars, without ".meta".
	std::vector<AssetMetadata> found; // Supported assets with a valid path.
	std::vector<Redirector> redirectors;

	auto listed = db.source->list();
	if (!listed) {
		return listed.error();
	}
	for (const ContentSource::File& file : listed.value()) {
		const std::string& relative = file.path;
		if (ends_with_meta(relative)) {
			metas.insert(relative.substr(0, relative.size() - 5));
			continue;
		}
		if (ends_with_redirect(relative)) {
			auto text = db.read(relative, 64 * 1024);
			if (!text) {
				issues.push_back({relative, text.error().message});
				continue;
			}
			const auto& b = text.value();
			auto parsed = parse_redirector(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()),
				relative.substr(0, relative.size() - redirector_extension.size()));
			if (!parsed) {
				issues.push_back({relative, parsed.error().message});
				continue;
			}
			redirectors.push_back(std::move(parsed.value()));
			continue;
		}
		auto path = normalize_asset_path(relative);
		if (!path) {
			issues.push_back({relative, path.error().message});
			continue;
		}
		AssetMetadata meta;
		meta.path = std::move(path.value());
		meta.type = asset_type_for(meta.path);
		if (meta.type == AssetType::Unknown) {
			issues.push_back({meta.path, "unsupported format (supported: .glb, .obj, .png, .jpg, .jpeg, .tga, .ppm, .material, .effect, .lua, .animgraph, .hdr, .object)"});
			continue;
		}
		meta.source_bytes = file.size;
		found.push_back(std::move(meta));
	}

	std::set<std::string> asset_paths;
	std::vector<AssetMetadata> valid;
	for (AssetMetadata& meta : found) {
		asset_paths.insert(meta.path);
		meta.id = asset_id_from_path(meta.path);
		if (metas.contains(meta.path)) {
			auto text = db.read(meta.path + ".meta", 64 * 1024);
			if (!text) {
				issues.push_back({meta.path + ".meta", text.error().message});
				continue;
			}
			const auto& b = text.value();
			auto parsed = parse_meta(std::string_view(reinterpret_cast<const char*>(b.data()), b.size()));
			if (!parsed) {
				issues.push_back({meta.path + ".meta", parsed.error().message});
				continue;
			}
			meta.has_meta = true;
			meta.settings = parsed.value().settings;
			meta.events = parsed.value().events;
			if (parsed.value().id) {
				meta.id = *parsed.value().id;
			}
		}
		valid.push_back(std::move(meta));
	}
	for (const std::string& meta : metas) {
		if (!asset_paths.contains(meta)) {
			issues.push_back({meta + ".meta", "sidecar has no matching asset"});
		}
	}

	// Paths differing only by case collide on case-insensitive filesystems; ids must be unique.
	std::map<std::string, std::size_t> by_case;
	std::map<AssetId, std::size_t> by_id;
	for (const AssetMetadata& meta : valid) {
		++by_case[lowercase(meta.path)];
		++by_id[meta.id];
	}

	std::map<AssetId, Impl::Entry> entries;
	std::map<std::string, AssetId> paths;
	for (AssetMetadata& meta : valid) {
		if (by_case[lowercase(meta.path)] > 1) {
			issues.push_back({meta.path, "path differs from another asset only by case"});
			continue;
		}
		if (by_id[meta.id] > 1) {
			issues.push_back({meta.path, "asset id " + to_string(meta.id) + " is used by more than one asset"});
			continue;
		}
		Impl::Entry entry;
		const auto previous = db.by_id.find(meta.id);
		if (previous != db.by_id.end() && previous->second.meta.path == meta.path &&
			previous->second.meta.settings == meta.settings) {
			entry = std::move(previous->second);
			if (entry.state == AssetState::Missing) {
				entry.state = entry.cached() ? AssetState::Loaded : AssetState::Unloaded;
			}
		} else if (previous != db.by_id.end() && previous->second.meta.settings != meta.settings) {
			// Imported another way from now on: a renderer that has the asset must take it again.
			entry.revision = previous->second.revision + 1;
		}
		if (previous != db.by_id.end() && entry.base_path.empty()) {
			// Read again when next asked for, but what is based on this file still follows what this one is based on.
			entry.base_path = previous->second.base_path;
			entry.base = previous->second.base;
		}
		entry.meta = meta;
		paths.emplace(meta.path, meta.id);
		entries.emplace(meta.id, std::move(entry));
	}

	std::sort(issues.begin(), issues.end(), [](const AssetIssue& a, const AssetIssue& b) { return a.path < b.path; });
	std::sort(redirectors.begin(), redirectors.end(), [](const Redirector& a, const Redirector& b) { return a.path < b.path; });
	db.by_id = std::move(entries);
	db.by_path = std::move(paths);
	db.issues = std::move(issues);
	db.redirectors = std::move(redirectors);
	// Object files whose base is another asset now: it came, went, or left its path.
	std::set<AssetId> outdated;
	for (auto& [id, entry] : db.by_id) {
		if (!entry.base_path.empty() && db.follow(entry.base_path) != entry.base) {
			entry.drop();
			entry.state = AssetState::Unloaded;
			entry.base_path.clear(); // Known again once it is read.
			entry.base = {};
			++entry.revision;
			outdated.insert(id);
		}
	}
	db.outdate_based_on(std::move(outdated));
	++db.scans;
	return db.by_id.size();
}

std::span<const AssetIssue> AssetDatabase::issues() const noexcept
{
	return impl_->issues;
}

std::vector<AssetMetadata> AssetDatabase::assets() const
{
	std::vector<AssetMetadata> out;
	out.reserve(impl_->by_path.size());
	for (const auto& [path, id] : impl_->by_path) {
		(void)path;
		out.push_back(impl_->by_id.at(id).meta);
	}
	return out;
}

std::optional<AssetMetadata> AssetDatabase::find(AssetId id) const
{
	const auto it = impl_->by_id.find(id);
	return it == impl_->by_id.end() ? std::nullopt : std::optional<AssetMetadata>(it->second.meta);
}

std::optional<AssetMetadata> AssetDatabase::find(std::string_view path) const
{
	auto normalized = normalize_asset_path(path);
	if (!normalized) {
		return std::nullopt;
	}
	const auto it = impl_->by_path.find(normalized.value());
	return it == impl_->by_path.end() ? std::nullopt : find(it->second);
}

std::optional<AssetMetadata> AssetDatabase::find_moved(std::string_view path) const
{
	auto normalized = normalize_asset_path(path);
	return normalized ? find(impl_->follow(normalized.value())) : std::nullopt;
}

Result<MeshAsset> AssetDatabase::load_mesh(AssetId id)
{
	return impl_->load<MeshData>(id, AssetType::Mesh, &Impl::Entry::mesh,
		[this](const AssetMetadata& meta) { return impl_->import_mesh(meta); });
}

Result<TextureAsset> AssetDatabase::load_texture(AssetId id)
{
	return impl_->load<TextureData>(id, AssetType::Texture, &Impl::Entry::texture,
		[this](const AssetMetadata& meta) { return impl_->import_texture(meta); });
}

Result<MaterialAsset> AssetDatabase::load_material(AssetId id)
{
	return impl_->load<MaterialData>(id, AssetType::Material, &Impl::Entry::material,
		[this](const AssetMetadata& meta) { return impl_->import_material(meta); });
}

Result<EffectAsset> AssetDatabase::load_effect(AssetId id)
{
	return impl_->load<EffectData>(id, AssetType::Effect, &Impl::Entry::effect,
		[this](const AssetMetadata& meta) { return impl_->import_effect(meta); });
}

Result<AnimGraphAsset> AssetDatabase::load_animgraph(AssetId id)
{
	return impl_->load<AnimGraphData>(id, AssetType::AnimGraph, &Impl::Entry::animgraph,
		[this](const AssetMetadata& meta) { return impl_->import_animgraph(meta); });
}

AssetId AssetDatabase::object_base(AssetId id) const
{
	const auto it = impl_->by_id.find(id);
	return it == impl_->by_id.end() ? AssetId{} : it->second.base;
}

Result<ObjectAsset> AssetDatabase::load_object(AssetId id)
{
	return impl_->load_object(id);
}

Result<EnvironmentAsset> AssetDatabase::load_environment(AssetId id)
{
	return impl_->load<EnvironmentData>(id, AssetType::Environment, &Impl::Entry::environment,
		[this](const AssetMetadata& meta) { return impl_->import_environment(meta); });
}

std::uint32_t AssetDatabase::revision(AssetId id) const
{
	const auto it = impl_->by_id.find(id);
	return it == impl_->by_id.end() ? 0 : it->second.revision;
}

Result<void> AssetDatabase::move(AssetId id, std::string_view new_path, bool leave_redirector)
{
	if (!impl_->writable()) {
		return impl_->read_only();
	}
	const auto it = impl_->by_id.find(id);
	if (it == impl_->by_id.end()) {
		return fail(ErrorCode::NotFound, "unknown asset id " + to_string(id));
	}
	const auto meta = it->second.meta;
	auto normalized = normalize_asset_path(new_path);
	if (!normalized) {
		return fail(ErrorCode::InvalidArgument, "that name cannot be used: " + normalized.error().message);
	}
	if (normalized.value() == meta.path) {
		return {};
	}
	if (asset_type_for(normalized.value()) != meta.type) {
		return fail(ErrorCode::InvalidArgument, "the new name must keep the file type of " + meta.path);
	}
	const fs::path source = impl_->source_of(meta), target = impl_->root / from_utf8(normalized.value());
	fs::path source_meta = source, target_meta = target;
	source_meta += ".meta";
	target_meta += ".meta";
	std::error_code ec;
	if (fs::exists(target, ec) || fs::exists(target_meta, ec)) {
		return fail(ErrorCode::InvalidArgument, normalized.value() + " already exists");
	}
	fs::create_directories(target.parent_path(), ec);
	if (ec) {
		return fail(ErrorCode::InvalidState, "cannot create the folder for " + normalized.value());
	}
	// The id goes with the file: a new .meta first, even for an asset whose id came from its old path.
	if (auto written = impl_->write_atomic(target_meta, write_meta(MetaFile{id, meta.settings, meta.events})); !written) {
		return written.error();
	}
	fs::rename(source, target, ec);
	if (ec) {
		std::error_code ignored;
		fs::remove(target_meta, ignored);
		return fail(ErrorCode::InvalidState, "cannot move " + meta.path + ": " + ec.message());
	}
	fs::remove(source_meta, ec);
	// The asset takes its new name back from any redirector standing there, which would only be hidden by it.
	fs::remove(impl_->redirector_file(normalized.value()), ec);
	std::string unwritten;
	if (leave_redirector) {
		const Redirector left{meta.path, normalized.value(), id};
		if (auto written = impl_->write_atomic(impl_->redirector_file(meta.path), write_redirector(left)); !written) {
			unwritten = written.error().message;
		}
	}
	if (auto scanned = scan(); !scanned) {
		return scanned.error();
	}
	if (!unwritten.empty()) {
		return fail(ErrorCode::InvalidState, meta.path + " moved, but no redirector could be left there: " + unwritten);
	}
	return {};
}

std::span<const Redirector> AssetDatabase::redirectors() const noexcept
{
	return impl_->redirectors;
}

std::uint64_t AssetDatabase::scans() const noexcept
{
	return impl_->scans;
}

Result<std::size_t> AssetDatabase::remove_redirectors(std::span<const std::string> paths)
{
	if (!impl_->writable()) {
		return impl_->read_only();
	}
	std::size_t removed = 0;
	std::string failed;
	for (const std::string& path : paths) {
		const auto known = std::find_if(impl_->redirectors.begin(), impl_->redirectors.end(), [&](const Redirector& r) { return r.path == path; });
		if (known == impl_->redirectors.end()) {
			continue;
		}
		std::error_code ec;
		if (fs::remove(impl_->redirector_file(path), ec)) {
			++removed;
		} else if (ec) {
			failed += (failed.empty() ? "" : ", ") + path;
		}
	}
	if (auto scanned = scan(); !scanned) {
		return scanned.error();
	}
	if (!failed.empty()) {
		return fail(ErrorCode::InvalidState, "cannot remove the redirectors " + failed);
	}
	return removed;
}

Result<AssetId> AssetDatabase::create_material(std::string_view path, const MaterialData& material)
{
	if (auto valid = validate_material(material); !valid) {
		return valid.error();
	}
	return impl_->create_text(*this, path, AssetType::Material, "material", ".material", write_material(material));
}

Result<void> AssetDatabase::save_material(AssetId id, const MaterialData& material)
{
	if (!impl_->writable()) {
		return impl_->read_only();
	}
	const auto it = impl_->by_id.find(id);
	if (it == impl_->by_id.end()) {
		return fail(ErrorCode::NotFound, "unknown asset id " + to_string(id));
	}
	if (it->second.meta.type != AssetType::Material) {
		return fail(ErrorCode::InvalidArgument, it->second.meta.path + " is not a material");
	}
	if (auto valid = validate_material(material); !valid) {
		return valid.error();
	}
	if (auto written = impl_->write_atomic(impl_->source_of(it->second.meta), write_material(material)); !written) {
		return written.error();
	}
	it->second.material = std::make_shared<const MaterialData>(material);
	it->second.state = AssetState::Loaded;
	++it->second.revision;
	return {};
}

Result<AssetId> AssetDatabase::create_effect(std::string_view path, const EffectData& effect)
{
	if (auto valid = validate_effect(effect); !valid) {
		return valid.error();
	}
	return impl_->create_text(*this, path, AssetType::Effect, "effect", ".effect", write_effect(effect));
}

Result<AssetId> AssetDatabase::create_script(std::string_view path, std::string_view text)
{
	return impl_->create_text(*this, path, AssetType::Script, "script", ".lua", std::string(text));
}

Result<void> AssetDatabase::save_effect(AssetId id, const EffectData& effect)
{
	if (!impl_->writable()) {
		return impl_->read_only();
	}
	const auto it = impl_->by_id.find(id);
	if (it == impl_->by_id.end()) {
		return fail(ErrorCode::NotFound, "unknown asset id " + to_string(id));
	}
	if (it->second.meta.type != AssetType::Effect) {
		return fail(ErrorCode::InvalidArgument, it->second.meta.path + " is not an effect");
	}
	if (auto valid = validate_effect(effect); !valid) {
		return valid.error();
	}
	if (auto written = impl_->write_atomic(impl_->source_of(it->second.meta), write_effect(effect)); !written) {
		return written.error();
	}
	it->second.effect = std::make_shared<const EffectData>(effect);
	it->second.state = AssetState::Loaded;
	++it->second.revision;
	return {};
}

Result<AssetId> AssetDatabase::create_animgraph(std::string_view path, const AnimGraphData& graph)
{
	if (auto valid = validate_animgraph(graph); !valid) {
		return valid.error();
	}
	return impl_->create_text(*this, path, AssetType::AnimGraph, "animation graph", ".animgraph", write_animgraph(graph));
}

Result<void> AssetDatabase::save_animgraph(AssetId id, const AnimGraphData& graph)
{
	if (!impl_->writable()) {
		return impl_->read_only();
	}
	const auto it = impl_->by_id.find(id);
	if (it == impl_->by_id.end()) {
		return fail(ErrorCode::NotFound, "unknown asset id " + to_string(id));
	}
	if (it->second.meta.type != AssetType::AnimGraph) {
		return fail(ErrorCode::InvalidArgument, it->second.meta.path + " is not an animation graph");
	}
	if (auto valid = validate_animgraph(graph); !valid) {
		return valid.error();
	}
	if (auto written = impl_->write_atomic(impl_->source_of(it->second.meta), write_animgraph(graph)); !written) {
		return written.error();
	}
	it->second.animgraph = std::make_shared<const AnimGraphData>(graph);
	it->second.state = AssetState::Loaded;
	++it->second.revision;
	return {};
}

Result<AssetId> AssetDatabase::create_animgraph_text(std::string_view path, std::string_view text)
{
	if (auto parsed = parse_animgraph(text); !parsed) {
		return parsed.error();
	}
	return impl_->create_text(*this, path, AssetType::AnimGraph, "animation graph", ".animgraph", std::string(text));
}

Result<void> AssetDatabase::save_animgraph_text(AssetId id, std::string_view text)
{
	if (!impl_->writable()) {
		return impl_->read_only();
	}
	const auto it = impl_->by_id.find(id);
	if (it == impl_->by_id.end()) {
		return fail(ErrorCode::NotFound, "unknown asset id " + to_string(id));
	}
	if (it->second.meta.type != AssetType::AnimGraph) {
		return fail(ErrorCode::InvalidArgument, it->second.meta.path + " is not an animation graph");
	}
	auto parsed = parse_animgraph(text);
	if (!parsed) {
		return parsed.error();
	}
	if (auto written = impl_->write_atomic(impl_->source_of(it->second.meta), text); !written) {
		return written.error();
	}
	it->second.animgraph = std::make_shared<const AnimGraphData>(std::move(parsed.value()));
	it->second.state = AssetState::Loaded;
	++it->second.revision;
	return {};
}

Result<ObjectData> AssetDatabase::read_new_object(std::string_view text)
{
	const auto base = [this](const std::string& name) -> Result<std::shared_ptr<const ObjectData>> {
		const AssetId id = impl_->follow(name);
		if (id.is_null()) {
			return fail(ErrorCode::NotFound, "there is no file \"" + name + "\" in the asset folder");
		}
		auto loaded = load_object(id);
		if (!loaded) {
			return loaded.error();
		}
		return loaded.value().data;
	};
	return parse_object(text, base);
}

Result<AssetId> AssetDatabase::create_object_text(std::string_view path, std::string_view text)
{
	if (auto parsed = read_new_object(text); !parsed) {
		return parsed.error();
	}
	return impl_->create_text(*this, path, AssetType::Object, "object", ".object", std::string(text));
}

Result<std::shared_ptr<const ObjectData>> AssetDatabase::check_object_text(AssetId id, std::string_view text)
{
	if (id.is_null()) {
		auto parsed = read_new_object(text);
		if (!parsed) {
			return parsed.error();
		}
		return std::make_shared<const ObjectData>(std::move(parsed.value()));
	}
	const auto it = impl_->by_id.find(id);
	if (it == impl_->by_id.end() || it->second.meta.type != AssetType::Object) {
		return fail(ErrorCode::NotFound, "no object file has the asset id " + to_string(id));
	}
	const auto before = std::pair{it->second.base_path, it->second.base};
	auto parsed = impl_->parse_object_of(id, text);
	std::tie(it->second.base_path, it->second.base) = before;
	return parsed;
}

Result<void> AssetDatabase::save_object_text(AssetId id, std::string_view text)
{
	if (!impl_->writable()) {
		return impl_->read_only();
	}
	const auto it = impl_->by_id.find(id);
	if (it == impl_->by_id.end()) {
		return fail(ErrorCode::NotFound, "unknown asset id " + to_string(id));
	}
	if (it->second.meta.type != AssetType::Object) {
		return fail(ErrorCode::InvalidArgument, it->second.meta.path + " is not an object file");
	}
	const auto before = std::pair{it->second.base_path, it->second.base};
	const auto unchanged = [&](const Error& error) {
		std::tie(it->second.base_path, it->second.base) = before;
		return error;
	};
	auto parsed = impl_->parse_object_of(id, text);
	if (!parsed) {
		return unchanged(parsed.error());
	}
	if (auto written = impl_->write_atomic(impl_->source_of(it->second.meta), text); !written) {
		return unchanged(written.error());
	}
	it->second.object = std::move(parsed.value());
	it->second.state = AssetState::Loaded;
	++it->second.revision;
	impl_->outdate_based_on({id});
	return {};
}

Result<std::size_t> AssetDatabase::fix_object_paths(const std::function<std::string(const std::string& path)>& path)
{
	std::size_t written = 0;
	for (const auto& [id, entry] : impl_->by_id) {
		if (entry.meta.type != AssetType::Object) {
			continue;
		}
		const auto bytes = impl_->read(entry.meta.path, 1024 * 1024);
		if (!bytes) {
			continue; // Told of when it is loaded.
		}
		const std::string text(bytes.value().begin(), bytes.value().end());
		const std::string now = assets::rewrite_object_paths(text, [&](ObjectPathUse, const std::string& named) { return path(named); });
		if (now == text) {
			continue;
		}
		if (!impl_->writable()) {
			return impl_->read_only();
		}
		if (auto done = impl_->write_atomic(impl_->source_of(entry.meta), now); !done) {
			return done.error();
		}
		(void)reload(id); // At once: a later file may not be writable.
		++written;
	}
	return written;
}

Result<void> AssetDatabase::set_clip_events(AssetId id, std::vector<ClipEvent> events)
{
	if (!impl_->writable()) {
		return impl_->read_only();
	}
	const auto it = impl_->by_id.find(id);
	if (it == impl_->by_id.end()) {
		return fail(ErrorCode::NotFound, "unknown asset id " + to_string(id));
	}
	auto& meta = it->second.meta;
	if (meta.type != AssetType::Mesh) {
		return fail(ErrorCode::InvalidArgument, meta.path + " is not a model");
	}
	auto normalized = normalize_clip_events(std::move(events));
	if (!normalized) {
		return normalized.error();
	}
	fs::path meta_path = impl_->source_of(meta);
	meta_path += ".meta";
	// The id is written too, so an asset whose id came from its path keeps it.
	if (auto written = impl_->write_atomic(meta_path, write_meta(MetaFile{id, meta.settings, normalized.value()})); !written) {
		return written.error();
	}
	meta.has_meta = true;
	meta.events = std::move(normalized.value());
	return {};
}

Result<AssetId> AssetDatabase::import_file(const fs::path& source)
{
	return import_source(source, nullptr);
}

Result<AssetId> AssetDatabase::commit_import(const PreparedImport& prepared)
{
	return import_source(prepared.source, &prepared);
}

Result<AssetId> AssetDatabase::import_source(const fs::path& source, const PreparedImport* prepared)
{
	if (!impl_->writable()) {
		return impl_->read_only();
	}
	std::error_code ec;
	if (!fs::is_regular_file(source, ec)) {
		return fail(ErrorCode::NotFound, "file not found: " + utf8(source));
	}
	const std::string name = utf8(source.filename());
	const AssetType type = asset_type_for(name);
	if (type == AssetType::Unknown) {
		const std::string extension = utf8(source.extension());
		return fail(ErrorCode::InvalidArgument, "unsupported file type '" + extension + "'" +
			(lowercase(extension) == ".gltf" ? " (re-export the model as a self-contained .glb)" : "") +
			"; supported: .glb, .obj, .png, .jpg, .jpeg, .tga, .ppm, .material, .effect, .lua, .animgraph, .hdr, .object");
	}
	const auto load = [&](AssetId id) -> Result<void> {
		if (prepared && prepared->type == type && type != AssetType::Object) {
			// Decoded already; the settings are the defaults a fresh import uses.
			auto& entry = impl_->by_id.at(id);
			if (entry.meta.settings == ImportSettings{}) {
				entry.mesh = prepared->mesh;
				entry.texture = prepared->texture;
				entry.material = prepared->material;
				entry.environment = prepared->environment;
				entry.effect = prepared->effect;
				entry.animgraph = prepared->animgraph;
				entry.state = AssetState::Loaded;
				return {};
			}
		}
		const auto done = [](const auto& loaded) { return loaded ? Result<void>{} : Result<void>(loaded.error()); };
		switch (type) {
		case AssetType::Mesh:
			return done(load_mesh(id));
		case AssetType::Material:
			return done(load_material(id));
		case AssetType::Effect:
			return done(load_effect(id));
		case AssetType::AnimGraph:
			return done(load_animgraph(id));
		case AssetType::Object:
			return done(load_object(id));
		case AssetType::Environment:
			return done(load_environment(id));
		case AssetType::Script:
			return Result<void>{}; // Text the scripting runtime reads itself.
		default:
			return done(load_texture(id));
		}
	};
	// Already in the asset folder: nothing to copy.
	const fs::path canonical = fs::weakly_canonical(source, ec);
	if (!ec && inside(impl_->root, canonical)) {
		if (auto scanned = scan(); !scanned) {
			return scanned.error();
		}
		const auto existing = find(utf8(canonical.lexically_relative(impl_->root)));
		if (!existing) {
			return fail(ErrorCode::InvalidArgument, name + " is in the asset folder but could not be catalogued");
		}
		if (auto loaded = load(existing->id); !loaded) {
			return loaded.error();
		}
		return existing->id;
	}
	const std::uintmax_t size = fs::file_size(source, ec);
	if (ec) {
		return fail(ErrorCode::NotFound, "file cannot be read: " + utf8(source));
	}
	if (size > impl_->limits.max_source_bytes) {
		return fail(ErrorCode::InvalidArgument, name + " exceeds the size limit");
	}
	auto normalized = normalize_asset_path(name);
	if (!normalized) {
		return fail(ErrorCode::InvalidArgument, "the file name cannot be used for an asset: " + normalized.error().message);
	}
	const fs::path target = impl_->free_name(impl_->root / from_utf8(normalized.value()));
	fs::path meta_path = target;
	meta_path += ".meta";
	const auto undo = [&] {
		std::error_code ignored;
		fs::remove(target, ignored);
		fs::remove(meta_path, ignored);
		(void)scan();
	};
	if (!fs::copy_file(source, target, ec) || ec) {
		return fail(ErrorCode::InvalidState, "the file could not be copied into the asset folder: " + ec.message());
	}
	const AssetId id = impl_->new_id();
	{
		std::ofstream out(meta_path, std::ios::binary);
		out << write_meta(MetaFile{id, {}});
		if (!out) {
			undo();
			return fail(ErrorCode::InvalidState, "the asset's .meta file could not be written");
		}
	}
	if (auto scanned = scan(); !scanned) {
		undo();
		return scanned.error();
	}
	if (!find(id)) {
		const std::string relative = utf8(target.lexically_relative(impl_->root));
		std::string reason = "it could not be catalogued";
		for (const AssetIssue& issue : impl_->issues) {
			if (issue.path == relative) {
				reason = issue.message;
			}
		}
		undo();
		return fail(ErrorCode::InvalidArgument, name + ": " + reason);
	}
	if (auto loaded = load(id); !loaded) {
		const Error error = loaded.error();
		undo();
		return error;
	}
	return id;
}

std::vector<AssetIssue> AssetDatabase::validate_all()
{
	std::vector<AssetIssue> failures;
	for (const auto& [path, id] : impl_->by_path) {
		const AssetMetadata& meta = impl_->by_id.at(id).meta;
		std::optional<Error> error;
		const auto check = [&](const auto& r) {
			if (!r) {
				error = r.error();
			}
		};
		switch (meta.type) {
		case AssetType::Mesh:
			check(impl_->import_mesh(meta));
			break;
		case AssetType::Material:
			check(impl_->import_material(meta));
			break;
		case AssetType::Effect:
			check(impl_->import_effect(meta));
			break;
		case AssetType::AnimGraph:
			check(impl_->import_animgraph(meta));
			break;
		case AssetType::Object:
			check(impl_->import_object(meta));
			break;
		case AssetType::Environment:
			check(impl_->import_environment(meta));
			break;
		case AssetType::Script:
			break; // Compiled by the scripting runtime, which reports its errors.
		default:
			check(impl_->import_texture(meta));
			break;
		}
		if (error) {
			failures.push_back({path, error->message});
		}
	}
	return failures;
}

AssetState AssetDatabase::state(AssetId id) const
{
	const auto it = impl_->by_id.find(id);
	return it == impl_->by_id.end() ? AssetState::Unknown : it->second.state;
}

std::vector<AssetId> AssetDatabase::find_missing()
{
	std::vector<AssetId> missing;
	for (auto& [id, e] : impl_->by_id) {
		std::error_code ec;
		// A pack's files are there for as long as the pack is.
		if (impl_->writable() && !fs::is_regular_file(impl_->source_of(e.meta), ec)) {
			e.state = AssetState::Missing;
			missing.push_back(id);
		} else if (e.state == AssetState::Missing) {
			e.state = e.cached() ? AssetState::Loaded : AssetState::Unloaded;
		}
	}
	return missing;
}

Result<void> AssetDatabase::reload(AssetId id)
{
	const auto it = impl_->by_id.find(id);
	if (it == impl_->by_id.end()) {
		return fail(ErrorCode::NotFound, "unknown asset id " + to_string(id));
	}
	it->second.drop();
	++it->second.revision;
	it->second.state = AssetState::Unloaded;
	impl_->outdate_based_on({id});
	return {};
}

std::size_t AssetDatabase::unload_unused()
{
	std::size_t freed = 0;
	for (auto& [id, e] : impl_->by_id) {
		(void)id;
		const bool mesh_unused = e.mesh && e.mesh.use_count() == 1;
		const bool texture_unused = e.texture && e.texture.use_count() == 1;
		const bool material_unused = e.material && e.material.use_count() == 1;
		const bool environment_unused = e.environment && e.environment.use_count() == 1;
		const bool effect_unused = e.effect && e.effect.use_count() == 1;
		const bool animgraph_unused = e.animgraph && e.animgraph.use_count() == 1;
		const bool object_unused = e.object && e.object.use_count() == 1;
		if (mesh_unused || texture_unused || material_unused || environment_unused || effect_unused || animgraph_unused || object_unused) {
			e.drop();
			if (e.state == AssetState::Loaded) {
				e.state = AssetState::Unloaded;
			}
			++freed;
		}
	}
	return freed;
}

std::size_t AssetDatabase::release_clip_keys(AssetId id)
{
	const auto it = impl_->by_id.find(id);
	if (it == impl_->by_id.end() || !it->second.mesh) {
		return 0;
	}
	const std::size_t before = byte_size(*it->second.mesh);
	// import_mesh() made it, and not as const; what is read of a model elsewhere is not changed here.
	for (auto& clip : const_cast<MeshData&>(*it->second.mesh).clips) {
		clip.keys_released = true;
		std::vector<JointTrack>().swap(clip.tracks);
	}
	return before - byte_size(*it->second.mesh);
}

Result<std::shared_ptr<const MeshData>> AssetDatabase::read_mesh_again(AssetId id) const
{
	const auto it = impl_->by_id.find(id);
	if (it == impl_->by_id.end() || it->second.meta.type != AssetType::Mesh) {
		return fail(ErrorCode::NotFound, "no model has the id " + to_string(id));
	}
	return impl_->import_mesh(it->second.meta);
}

std::size_t AssetDatabase::cached_count() const noexcept
{
	return static_cast<std::size_t>(
		std::count_if(impl_->by_id.begin(), impl_->by_id.end(), [](const auto& entry) { return entry.second.cached(); }));
}

void AssetDatabase::count_held(HeldBytes& bytes) const
{
	for (const auto& [id, entry] : impl_->by_id) {
		bytes.add(entry.mesh);
		bytes.add(entry.texture);
		bytes.add(entry.environment);
	}
}

const fs::path& AssetDatabase::root() const noexcept
{
	return impl_->root;
}

const std::shared_ptr<const ContentSource>& AssetDatabase::source() const noexcept
{
	return impl_->source;
}

Result<PreparedImport> prepare_import(const fs::path& source, const ImportLimits& limits)
{
	std::error_code ec;
	if (!fs::is_regular_file(source, ec)) {
		return fail(ErrorCode::NotFound, "file not found: " + utf8(source));
	}
	const std::string name = utf8(source.filename());
	PreparedImport prepared{source, asset_type_for(name), {}, {}, {}, {}, {}, {}};
	if (prepared.type == AssetType::Unknown) {
		return fail(ErrorCode::InvalidArgument, "unsupported file type '" + utf8(source.extension()) + "'");
	}
	const std::uintmax_t size = fs::file_size(source, ec);
	if (ec) {
		return fail(ErrorCode::NotFound, "file cannot be read: " + utf8(source));
	}
	if (size > limits.max_source_bytes) {
		return fail(ErrorCode::InvalidArgument, name + " exceeds the size limit");
	}
	std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
	std::ifstream in(source, std::ios::binary);
	if (!in || !in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
		return fail(ErrorCode::NotFound, "file cannot be read: " + utf8(source));
	}
	const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
	const auto failed = [&](const Error& error) {
		Error named = error;
		named.message = name + ": " + error.message;
		return named;
	};
	switch (prepared.type) {
	case AssetType::Mesh: {
		auto mesh = has_extension(name, ".glb") ? import_glb(bytes, {}, limits) : import_obj(text, {}, limits);
		if (!mesh) {
			return failed(mesh.error());
		}
		prepared.mesh = std::shared_ptr<const MeshData>(std::make_shared<MeshData>(std::move(mesh.value()))); // As import_mesh().
		break;
	}
	case AssetType::Material: {
		auto material = parse_material(text);
		if (!material) {
			return failed(material.error());
		}
		prepared.material = std::make_shared<const MaterialData>(std::move(material.value()));
		break;
	}
	case AssetType::Effect: {
		auto effect = parse_effect(text);
		if (!effect) {
			return failed(effect.error());
		}
		prepared.effect = std::make_shared<const EffectData>(std::move(effect.value()));
		break;
	}
	case AssetType::AnimGraph: {
		auto graph = parse_animgraph(text);
		if (!graph) {
			return failed(graph.error());
		}
		prepared.animgraph = std::make_shared<const AnimGraphData>(std::move(graph.value()));
		break;
	}
	case AssetType::Environment: {
		auto environment = import_hdr(bytes, limits);
		if (!environment) {
			return failed(environment.error());
		}
		prepared.environment = std::make_shared<const EnvironmentData>(std::move(environment.value()));
		break;
	}
	case AssetType::Script:
		break; // Copied as it is: nothing to decode.
	case AssetType::Object:
		break; // Read once it is in the asset folder, where what it is based on is.
	default: {
		auto texture = import_image_file(name, bytes, {}, limits);
		if (!texture) {
			return failed(texture.error());
		}
		prepared.texture = std::make_shared<const TextureData>(std::move(texture.value()));
		break;
	}
	}
	return prepared;
}

} // namespace engine::assets
