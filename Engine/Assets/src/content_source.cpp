#include "engine/assets/content_source.h"

#include <algorithm>
#include <fstream>

namespace engine::assets {

namespace {

namespace fs = std::filesystem;

std::string utf8(const fs::path& path)
{
	const auto text = path.generic_u8string();
	return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

fs::path from_utf8(std::string_view text)
{
	return fs::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

bool inside(const fs::path& root, const fs::path& candidate)
{
	const fs::path relative = candidate.lexically_relative(root);
	return !relative.empty() && *relative.begin() != ".." && !relative.is_absolute();
}

class FolderContent final : public ContentSource {
public:
	explicit FolderContent(fs::path root) : root_(std::move(root)) {}

	Result<std::vector<File>> list() const override
	{
		std::vector<File> files;
		std::error_code ec;
		fs::recursive_directory_iterator it(root_, fs::directory_options::skip_permission_denied, ec);
		if (ec) {
			return fail(ErrorCode::NotFound, "asset root cannot be listed: " + ec.message());
		}
		for (const fs::recursive_directory_iterator end; it != end; it.increment(ec)) {
			if (ec) {
				return fail(ErrorCode::Internal, "asset scan failed: " + ec.message());
			}
			if (!it->is_regular_file(ec)) {
				continue;
			}
			files.push_back({utf8(it->path().lexically_relative(root_)), it->file_size(ec)});
		}
		std::sort(files.begin(), files.end(), [](const File& a, const File& b) { return a.path < b.path; });
		return files;
	}

	// The canonical target must stay under the canonical root: no link leads a read out of it.
	Result<std::vector<std::uint8_t>> read(std::string_view relative, std::uint64_t max_bytes) const override
	{
		const fs::path path = root_ / from_utf8(relative);
		std::error_code ec;
		if (!fs::is_regular_file(path, ec)) {
			return fail(ErrorCode::NotFound, "source file is missing: " + utf8(path));
		}
		const fs::path canonical = fs::weakly_canonical(path, ec);
		if (ec) {
			return fail(ErrorCode::NotFound, "source file cannot be resolved: " + utf8(path));
		}
		if (!inside(root_, canonical)) {
			return fail(ErrorCode::PermissionDenied, "source file resolves outside the asset root");
		}
		const std::uintmax_t size = fs::file_size(canonical, ec);
		if (ec) {
			return fail(ErrorCode::NotFound, "source file cannot be read: " + utf8(path));
		}
		if (size > max_bytes) {
			return fail(ErrorCode::InvalidArgument, "source file exceeds the size limit");
		}
		std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
		std::ifstream in(canonical, std::ios::binary);
		if (!in || !in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
			return fail(ErrorCode::NotFound, "source file cannot be read: " + utf8(path));
		}
		return bytes;
	}

	const fs::path& folder() const override { return root_; }
	std::string where() const override { return utf8(root_); }

private:
	fs::path root_;
};

class SubContent final : public ContentSource {
public:
	SubContent(std::shared_ptr<const ContentSource> source, std::string folder) : source_(std::move(source)), prefix_(std::move(folder) + "/") {}

	Result<std::vector<File>> list() const override
	{
		auto all = source_->list();
		if (!all) {
			return all.error();
		}
		std::vector<File> files;
		for (auto& f : all.value())
			if (f.path.size() > prefix_.size() && f.path.compare(0, prefix_.size(), prefix_) == 0) files.push_back({f.path.substr(prefix_.size()), f.size});
		return files;
	}
	Result<std::vector<std::uint8_t>> read(std::string_view path, std::uint64_t max_bytes) const override
	{
		return source_->read(prefix_ + std::string(path), max_bytes);
	}
	const fs::path& folder() const override { return no_folder_; }
	std::string where() const override { return source_->where() + " (" + prefix_.substr(0, prefix_.size() - 1) + ")"; }
	std::shared_ptr<const ContentSource> whole() const override { return source_; }

private:
	std::shared_ptr<const ContentSource> source_;
	std::string prefix_;
	fs::path no_folder_;
};

} // namespace

std::shared_ptr<const ContentSource> sub_content(std::shared_ptr<const ContentSource> source, std::string folder)
{
	return std::make_shared<SubContent>(std::move(source), std::move(folder));
}

Result<std::shared_ptr<const ContentSource>> folder_content(const std::filesystem::path& folder)
{
	std::error_code ec;
	if (!fs::is_directory(folder, ec)) {
		return fail(ErrorCode::NotFound, "asset root is not a directory: " + utf8(folder));
	}
	auto root = fs::canonical(folder, ec);
	if (ec) {
		return fail(ErrorCode::NotFound, "asset root cannot be resolved: " + utf8(folder));
	}
	return std::shared_ptr<const ContentSource>(std::make_shared<FolderContent>(std::move(root)));
}

} // namespace engine::assets
