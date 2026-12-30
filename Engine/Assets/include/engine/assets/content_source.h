#pragma once
// Where an asset database's files come from (Milestone 7, D3): a folder, which can also be written, or a content pack
// (content_pack.h), which cannot. Paths are asset paths: relative and '/'-separated, as normalize_asset_path() makes them.
// A source answers from any thread.

#include <engine/core/Result.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace engine::assets {

class ContentSource {
public:
	struct File {
		std::string path; // As found: a folder may hold names normalize_asset_path() refuses, which scans report.
		std::uint64_t size = 0;
	};
	virtual ~ContentSource() = default;
	// Every file, ascending by path.
	virtual Result<std::vector<File>> list() const = 0;
	// A file's bytes: NotFound when it is not there, InvalidArgument when it is larger than `max_bytes`, and an error when
	// it cannot be trusted (a link out of a folder, a pack's damaged file).
	virtual Result<std::vector<std::uint8_t>> read(std::string_view path, std::uint64_t max_bytes) const = 0;
	// The folder a source writes to; empty for a pack, which cannot be changed.
	virtual const std::filesystem::path& folder() const = 0;
	[[nodiscard]] bool writable() const { return !folder().empty(); }
	// The folder or the pack's file, for messages.
	[[nodiscard]] virtual std::string where() const = 0;
	// For a folder of another source, that source: compressed textures lie in the pack beside its assets. Null for any other.
	[[nodiscard]] virtual std::shared_ptr<const ContentSource> whole() const { return nullptr; }
};

// The files in a folder and under it, which must exist. A read that a link leads out of the folder is refused.
Result<std::shared_ptr<const ContentSource>> folder_content(const std::filesystem::path& folder);
// The files under `folder` of another source, with paths relative to it: a package's "Assets" inside its pack. Read only.
std::shared_ptr<const ContentSource> sub_content(std::shared_ptr<const ContentSource> source, std::string folder);

} // namespace engine::assets
