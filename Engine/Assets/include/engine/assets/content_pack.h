#pragma once
// A content pack (Milestone 7, D3): a game's files in one file, with an index of their paths, offsets, sizes and SHA-256,
// read as an asset database's ContentSource. The files keep their own formats, so what is in a pack imports exactly as it
// does from a folder. Nothing is compressed.
//
//   header  "IDLYPAK1", then u32 version (1), u32 file count, u64 index offset, u64 index size, the index's SHA-256
//   data    the files' bytes, one after another, in path order
//   index   per file, ascending by path: u16 path length, the path's bytes, u64 offset, u64 size, its SHA-256
//
// Numbers are little-endian. The same files give the same pack, byte for byte. Opening one refuses a header, an index or
// a path that is wrong (a path must be an asset path, at most once), and reading a file whose bytes do not match its
// hash is an error.

#include <engine/assets/content_source.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace engine::assets {

using Sha256 = std::array<std::uint8_t, 32>;
[[nodiscard]] Sha256 sha256(std::span<const std::uint8_t> bytes);
[[nodiscard]] std::string to_hex(const Sha256&);

// SHA-256 of bytes given a piece at a time, as a file is copied.
class Sha256Stream {
public:
	void add(const std::uint8_t* data, std::size_t size);
	void add(std::span<const std::uint8_t> bytes) { add(bytes.data(), bytes.size()); }
	[[nodiscard]] Sha256 finish();

private:
	void compress();
	std::uint32_t state_[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
	std::uint8_t block_[64]{};
	std::size_t used_ = 0;
	std::uint64_t length_ = 0;
};

inline constexpr std::uint32_t pack_version = 1;
inline constexpr std::size_t max_pack_files = 1'000'000;

// A file going into a pack: its path there, and its bytes or the file to copy them from.
struct PackFile {
	std::string path;
	std::variant<std::filesystem::path, std::vector<std::uint8_t>> content;
};
struct PackEntry {
	std::string path;
	std::uint64_t offset = 0, size = 0;
	Sha256 hash{};
};

// Told the bytes of files written so far, a megabyte at a time; returning false stops the pack, and leaves nothing.
using PackProgress = std::function<bool(std::uint64_t written)>;
inline constexpr std::string_view pack_cancelled = "Cancelled";

// Writes the files, sorted by path, through a temporary file renamed into place, so a pack is never half written. Paths
// must be asset paths, each once. Stopped by `progress`, it fails with InvalidState and the message pack_cancelled.
Result<std::vector<PackEntry>> write_pack(const std::filesystem::path& file, std::vector<PackFile> files, const PackProgress& progress = {});

class ContentPack final : public ContentSource {
public:
	static Result<std::shared_ptr<const ContentPack>> open(const std::filesystem::path& file);
	Result<std::vector<File>> list() const override;
	Result<std::vector<std::uint8_t>> read(std::string_view path, std::uint64_t max_bytes) const override;
	const std::filesystem::path& folder() const override { return no_folder_; }
	[[nodiscard]] std::string where() const override;
	[[nodiscard]] const std::vector<PackEntry>& entries() const noexcept { return entries_; }
	[[nodiscard]] const std::filesystem::path& file() const noexcept { return file_; }

private:
	ContentPack() = default;
	std::filesystem::path file_, no_folder_;
	std::vector<PackEntry> entries_; // Ascending by path.
};

} // namespace engine::assets
