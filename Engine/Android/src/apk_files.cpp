#include "apk_files.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <memory>
#include <system_error>

namespace engine::android_host {
namespace {

constexpr std::size_t probe = 64 * 1024;

struct AssetCloser {
	void operator()(AAsset *a) const { AAsset_close(a); }
};
using AssetPtr = std::unique_ptr<AAsset, AssetCloser>;

bool same_bytes(AAsset *asset, const std::filesystem::path &file, std::int64_t size)
{
	std::error_code ec;
	if (!std::filesystem::is_regular_file(file, ec) || std::int64_t(std::filesystem::file_size(file, ec)) != size || ec) {
		return false;
	}
	std::ifstream in(file, std::ios::binary);
	std::vector<char> mine(probe), theirs(probe);
	const auto compare_at = [&](std::int64_t offset) {
		const auto count = std::size_t(std::min<std::int64_t>(std::int64_t(probe), size - offset));
		if (AAsset_seek64(asset, offset, SEEK_SET) < 0) {
			return false;
		}
		if (AAsset_read(asset, theirs.data(), count) != int(count)) {
			return false;
		}
		in.seekg(offset);
		in.read(mine.data(), std::streamsize(count));
		return in.gcount() == std::streamsize(count) && std::equal(mine.begin(), mine.begin() + std::ptrdiff_t(count), theirs.begin());
	};
	const bool same = compare_at(0) && compare_at(std::max<std::int64_t>(0, size - std::int64_t(probe)));
	AAsset_seek64(asset, 0, SEEK_SET);
	return same;
}

} // namespace

std::string copy_asset(AAssetManager *assets, const std::string &name, const std::filesystem::path &file)
{
	AssetPtr asset(AAssetManager_open(assets, name.c_str(), AASSET_MODE_STREAMING));
	if (!asset) {
		return "the APK has no " + name;
	}
	const std::int64_t size = AAsset_getLength64(asset.get());
	if (same_bytes(asset.get(), file, size)) {
		return {};
	}
	std::error_code ec;
	std::filesystem::create_directories(file.parent_path(), ec);
	const auto partial = std::filesystem::path(file.string() + ".partial");
	{
		std::ofstream out(partial, std::ios::binary | std::ios::trunc);
		if (!out) {
			return "cannot write " + partial.string();
		}
		std::array<char, 256 * 1024> buffer{};
		for (;;) {
			const int read = AAsset_read(asset.get(), buffer.data(), buffer.size());
			if (read < 0) {
				return "cannot read " + name + " from the APK";
			}
			if (read == 0) {
				break;
			}
			out.write(buffer.data(), read);
		}
		if (!out) {
			return "cannot write " + partial.string() + " (is the phone's storage full?)";
		}
	}
	std::filesystem::rename(partial, file, ec);
	return ec ? "cannot move " + partial.string() + " into place: " + ec.message() : std::string{};
}

std::vector<std::string> asset_folder(AAssetManager *assets, const std::string &folder)
{
	std::vector<std::string> names;
	if (AAssetDir *dir = AAssetManager_openDir(assets, folder.c_str())) {
		while (const char *name = AAssetDir_getNextFileName(dir)) {
			names.emplace_back(name);
		}
		AAssetDir_close(dir);
	}
	std::sort(names.begin(), names.end());
	return names;
}

} // namespace engine::android_host
