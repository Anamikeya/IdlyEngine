#include "engine/assets/content_pack.h"

#include "engine/assets/importers.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <fstream>
#include <set>

namespace engine::assets {

namespace {

namespace fs = std::filesystem;

constexpr char magic[8] = {'I', 'D', 'L', 'Y', 'P', 'A', 'K', '1'};
constexpr std::uint64_t header_size = 8 + 4 + 4 + 8 + 8 + 32;
constexpr std::uint64_t max_index_bytes = 512ull << 20;

std::string utf8(const fs::path& path)
{
	const auto text = path.generic_u8string();
	return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

// ---- SHA-256 (FIPS 180-4) ----
constexpr std::uint32_t round_constants[64] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
	0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
	0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
	0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

} // namespace

void Sha256Stream::add(const std::uint8_t* data, std::size_t size)
{
	length_ += size;
	while (size > 0) {
		const std::size_t take = std::min(size, std::size_t{64} - used_);
		std::memcpy(block_ + used_, data, take);
		used_ += take;
		data += take;
		size -= take;
		if (used_ == 64) {
			compress();
			used_ = 0;
		}
	}
}
Sha256 Sha256Stream::finish()
{
	const std::uint64_t bits = length_ * 8;
	const std::uint8_t one = 0x80, zero = 0;
	add(&one, 1);
	while (used_ != 56) add(&zero, 1);
	std::uint8_t tail[8];
	for (int i = 0; i < 8; ++i) tail[i] = static_cast<std::uint8_t>(bits >> (56 - 8 * i));
	add(tail, 8);
	Sha256 out{};
	for (int i = 0; i < 8; ++i)
		for (int j = 0; j < 4; ++j) out[std::size_t(4 * i + j)] = static_cast<std::uint8_t>(state_[i] >> (24 - 8 * j));
	return out;
}

void Sha256Stream::compress()
{
	std::uint32_t w[64];
	for (int i = 0; i < 16; ++i)
		w[i] = (std::uint32_t(block_[4 * i]) << 24) | (std::uint32_t(block_[4 * i + 1]) << 16) | (std::uint32_t(block_[4 * i + 2]) << 8) | block_[4 * i + 3];
	for (int i = 16; i < 64; ++i) {
		const std::uint32_t s0 = std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
		const std::uint32_t s1 = std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}
	std::uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3], e = state_[4], f = state_[5], g = state_[6], h = state_[7];
	for (int i = 0; i < 64; ++i) {
		const std::uint32_t s1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
		const std::uint32_t choose = (e & f) ^ (~e & g);
		const std::uint32_t t1 = h + s1 + choose + round_constants[i] + w[i];
		const std::uint32_t s0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
		const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
		const std::uint32_t t2 = s0 + majority;
		h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
	}
	state_[0] += a; state_[1] += b; state_[2] += c; state_[3] += d; state_[4] += e; state_[5] += f; state_[6] += g; state_[7] += h;
}

namespace {

using Hasher = Sha256Stream;

// ---- Little-endian numbers ----
void put(std::vector<std::uint8_t>& out, std::uint64_t value, int bytes)
{
	for (int i = 0; i < bytes; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}
std::uint64_t get(const std::uint8_t* at, int bytes)
{
	std::uint64_t value = 0;
	for (int i = 0; i < bytes; ++i) value |= std::uint64_t(at[i]) << (8 * i);
	return value;
}

Error damaged(const fs::path& file, const std::string& why)
{
	return fail(ErrorCode::ParseError, "content pack " + utf8(file) + " is damaged: " + why);
}

} // namespace

Sha256 sha256(std::span<const std::uint8_t> bytes)
{
	Hasher hasher;
	hasher.add(bytes.data(), bytes.size());
	return hasher.finish();
}

std::string to_hex(const Sha256& hash)
{
	static constexpr char digits[] = "0123456789abcdef";
	std::string out;
	out.reserve(64);
	for (const std::uint8_t b : hash) {
		out += digits[b >> 4];
		out += digits[b & 15];
	}
	return out;
}

Result<std::vector<PackEntry>> write_pack(const std::filesystem::path& file, std::vector<PackFile> files, const PackProgress& progress)
{
	if (files.size() > max_pack_files) {
		return fail(ErrorCode::InvalidArgument, "a content pack holds at most 1,000,000 files");
	}
	std::sort(files.begin(), files.end(), [](const PackFile& a, const PackFile& b) { return a.path < b.path; });
	for (std::size_t i = 0; i < files.size(); ++i) {
		const auto normalized = normalize_asset_path(files[i].path);
		if (!normalized || normalized.value() != files[i].path) {
			return fail(ErrorCode::InvalidArgument, "'" + files[i].path + "' is not an asset path a pack can hold");
		}
		if (i > 0 && files[i - 1].path == files[i].path) {
			return fail(ErrorCode::InvalidArgument, "'" + files[i].path + "' is given twice");
		}
	}
	auto temporary = file;
	temporary += ".tmp";
	std::vector<PackEntry> entries;
	{
		std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
		if (!out) {
			return fail(ErrorCode::InvalidState, "cannot write " + utf8(temporary));
		}
		const std::vector<char> blank(static_cast<std::size_t>(header_size), 0);
		out.write(blank.data(), static_cast<std::streamsize>(blank.size())); // Filled in last.
		std::uint64_t offset = header_size;
		std::vector<char> chunk(1 << 20);
		const auto give_up = [&](const std::string& why) -> Error {
			out.close();
			std::error_code ignored;
			fs::remove(temporary, ignored);
			return fail(ErrorCode::InvalidState, why);
		};
		std::uint64_t written = 0;
		const auto told = [&](std::uint64_t bytes) { return !progress || progress(written += bytes); };
		for (const auto& f : files) {
			PackEntry entry{f.path, offset, 0, {}};
			Hasher hasher;
			if (const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&f.content)) {
				out.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
				hasher.add(bytes->data(), bytes->size());
				entry.size = bytes->size();
				if (!told(entry.size)) return give_up(std::string(pack_cancelled));
			} else {
				const auto& source = std::get<fs::path>(f.content);
				std::ifstream in(source, std::ios::binary);
				if (!in) {
					return give_up("cannot read " + utf8(source) + " for " + f.path);
				}
				while (in) {
					in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
					const auto got = static_cast<std::size_t>(in.gcount());
					if (got == 0) break;
					out.write(chunk.data(), static_cast<std::streamsize>(got));
					hasher.add(reinterpret_cast<const std::uint8_t*>(chunk.data()), got);
					entry.size += got;
					if (!told(got)) return give_up(std::string(pack_cancelled));
				}
				if (in.bad()) {
					return give_up("cannot read " + utf8(source) + " for " + f.path);
				}
			}
			entry.hash = hasher.finish();
			offset += entry.size;
			entries.push_back(std::move(entry));
		}
		std::vector<std::uint8_t> index;
		for (const auto& entry : entries) {
			put(index, entry.path.size(), 2);
			index.insert(index.end(), entry.path.begin(), entry.path.end());
			put(index, entry.offset, 8);
			put(index, entry.size, 8);
			index.insert(index.end(), entry.hash.begin(), entry.hash.end());
		}
		out.write(reinterpret_cast<const char*>(index.data()), static_cast<std::streamsize>(index.size()));
		std::vector<std::uint8_t> header(magic, magic + 8);
		put(header, pack_version, 4);
		put(header, entries.size(), 4);
		put(header, offset, 8);
		put(header, index.size(), 8);
		const auto index_hash = sha256(index);
		header.insert(header.end(), index_hash.begin(), index_hash.end());
		out.seekp(0);
		out.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
		out.flush();
		if (!out) {
			return give_up("cannot write " + utf8(temporary));
		}
	}
	std::error_code ec;
	fs::rename(temporary, file, ec);
	if (ec) {
		fs::remove(temporary, ec);
		return fail(ErrorCode::InvalidState, "cannot write " + utf8(file));
	}
	return entries;
}

Result<std::shared_ptr<const ContentPack>> ContentPack::open(const std::filesystem::path& file)
{
	std::ifstream in(file, std::ios::binary);
	if (!in) {
		return fail(ErrorCode::NotFound, "content pack " + utf8(file) + " cannot be opened");
	}
	std::error_code ec;
	const std::uint64_t file_size = fs::file_size(file, ec);
	if (ec) {
		return fail(ErrorCode::NotFound, "content pack " + utf8(file) + " cannot be read");
	}
	std::uint8_t header[header_size];
	if (file_size < header_size || !in.read(reinterpret_cast<char*>(header), std::streamsize(header_size))) {
		return damaged(file, "it is shorter than its header");
	}
	if (std::memcmp(header, magic, 8) != 0) {
		return fail(ErrorCode::ParseError, utf8(file) + " is not a content pack");
	}
	const auto version = get(header + 8, 4), count = get(header + 12, 4), index_offset = get(header + 16, 8), index_size = get(header + 24, 8);
	if (version != pack_version) {
		return fail(ErrorCode::ParseError, "content pack " + utf8(file) + " is version " + std::to_string(version) + "; this engine reads version 1");
	}
	if (count > max_pack_files || index_offset < header_size || index_size > max_index_bytes || index_offset > file_size || index_size != file_size - index_offset) {
		return damaged(file, "its header does not fit the file");
	}
	std::vector<std::uint8_t> index(static_cast<std::size_t>(index_size));
	in.seekg(std::streamoff(index_offset));
	if (!in.read(reinterpret_cast<char*>(index.data()), std::streamsize(index.size()))) {
		return damaged(file, "its index cannot be read");
	}
	Sha256 stored{};
	std::memcpy(stored.data(), header + 32, 32);
	if (sha256(index) != stored) {
		return damaged(file, "its index does not match its hash");
	}
	auto pack = std::shared_ptr<ContentPack>(new ContentPack());
	pack->file_ = file;
	pack->entries_.reserve(static_cast<std::size_t>(count));
	std::size_t at = 0;
	for (std::uint64_t i = 0; i < count; ++i) {
		if (index.size() - at < 2) return damaged(file, "its index ends early");
		const auto length = static_cast<std::size_t>(get(index.data() + at, 2));
		at += 2;
		if (index.size() - at < length + 8 + 8 + 32) return damaged(file, "its index ends early");
		PackEntry entry;
		entry.path.assign(reinterpret_cast<const char*>(index.data() + at), length);
		at += length;
		entry.offset = get(index.data() + at, 8);
		entry.size = get(index.data() + at + 8, 8);
		std::memcpy(entry.hash.data(), index.data() + at + 16, 32);
		at += 48;
		const auto normalized = normalize_asset_path(entry.path);
		if (!normalized || normalized.value() != entry.path) return damaged(file, "it names a file outside its root: '" + entry.path + "'");
		if (!pack->entries_.empty() && !(pack->entries_.back().path < entry.path)) return damaged(file, "its index is not in path order");
		if (entry.offset < header_size || entry.offset > index_offset || entry.size > index_offset - entry.offset)
			return damaged(file, "'" + entry.path + "' lies outside its data");
		pack->entries_.push_back(std::move(entry));
	}
	if (at != index.size()) {
		return damaged(file, "its index has bytes past its last file");
	}
	return std::shared_ptr<const ContentPack>(std::move(pack));
}

Result<std::vector<ContentSource::File>> ContentPack::list() const
{
	std::vector<File> files;
	files.reserve(entries_.size());
	for (const auto& entry : entries_) files.push_back({entry.path, entry.size});
	return files;
}

Result<std::vector<std::uint8_t>> ContentPack::read(std::string_view path, std::uint64_t max_bytes) const
{
	const auto found = std::lower_bound(entries_.begin(), entries_.end(), path, [](const PackEntry& e, std::string_view p) { return e.path < p; });
	if (found == entries_.end() || found->path != path) {
		return fail(ErrorCode::NotFound, "source file is missing: " + std::string(path) + " in " + utf8(file_));
	}
	if (found->size > max_bytes) {
		return fail(ErrorCode::InvalidArgument, "source file exceeds the size limit");
	}
	// A stream of its own, so reads from any thread need nothing shared.
	std::ifstream in(file_, std::ios::binary);
	std::vector<std::uint8_t> bytes(static_cast<std::size_t>(found->size));
	in.seekg(std::streamoff(found->offset));
	if (!in || !in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()))) {
		return damaged(file_, "'" + found->path + "' cannot be read");
	}
	if (sha256(bytes) != found->hash) {
		return damaged(file_, "'" + found->path + "' does not match its hash");
	}
	return bytes;
}

std::string ContentPack::where() const { return utf8(file_); }

} // namespace engine::assets
