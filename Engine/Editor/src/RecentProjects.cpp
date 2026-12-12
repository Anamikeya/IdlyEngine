#include <engine/editor/RecentProjects.hpp>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#endif

namespace engine::editor {

namespace fs = std::filesystem;

namespace {

std::string utf8(const fs::path &path)
{
	const auto text = path.generic_u8string();
	return std::string(reinterpret_cast<const char *>(text.data()), text.size());
}

fs::path from_utf8(const std::string &text)
{
	return fs::path(std::u8string(text.begin(), text.end()));
}

// The next "..." in `line` from `at`; false when there is none.
bool next_quoted(const std::string &line, std::size_t &at, std::string &out)
{
	const auto open = line.find('"', at);
	if (open == std::string::npos) {
		return false;
	}
	const auto close = line.find('"', open + 1);
	if (close == std::string::npos) {
		return false;
	}
	out = line.substr(open + 1, close - open - 1);
	at = close + 1;
	return true;
}

bool same_folder(const fs::path &a, const fs::path &b)
{
	std::error_code ec;
	if (fs::exists(a, ec) && fs::exists(b, ec)) {
		return fs::equivalent(a, b, ec);
	}
	return a.lexically_normal() == b.lexically_normal();
}

} // namespace

RecentProjects::RecentProjects(fs::path file) : file_(std::move(file))
{
	if (file_.empty()) {
		return;
	}
	std::ifstream in(file_, std::ios::binary);
	std::string line;
	if (!in || !std::getline(in, line)) {
		return;
	}
	if (!line.empty() && line.back() == '\r') {
		line.pop_back();
	}
	if (line != "ENGINE_RECENT 1") {
		return;
	}
	while (std::getline(in, line) && list_.size() < limit) {
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		if (line.rfind("project ", 0) != 0) {
			continue;
		}
		RecentProject p;
		char *end = nullptr;
		p.opened = std::strtoll(line.c_str() + 8, &end, 10);
		std::size_t at = static_cast<std::size_t>(end - line.c_str());
		std::string folder;
		if (!next_quoted(line, at, p.name) || !next_quoted(line, at, folder) || folder.empty()) {
			continue;
		}
		p.folder = from_utf8(folder);
		list_.push_back(std::move(p));
	}
	std::ranges::stable_sort(list_, [](const RecentProject &a, const RecentProject &b) { return a.opened > b.opened; });
}

Result<void> RecentProjects::save() const
{
	if (file_.empty()) {
		return fail(ErrorCode::InvalidState, "The recent projects have no file");
	}
	std::error_code ec;
	fs::create_directories(file_.parent_path(), ec);
	std::string text = "ENGINE_RECENT 1\n";
	for (const auto &p : list_) {
		text += "project " + std::to_string(p.opened) + " \"" + p.name + "\" \"" + utf8(p.folder) + "\"\n";
	}
	const fs::path temporary = file_.string() + ".tmp";
	{
		std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
		out << text;
		if (!out) {
			return fail(ErrorCode::Internal, "Cannot write " + utf8(temporary));
		}
	}
	fs::rename(temporary, file_, ec);
	if (ec) {
		return fail(ErrorCode::Internal, "Cannot write " + utf8(file_) + ": " + ec.message());
	}
	return {};
}

void RecentProjects::opened(const fs::path &folder, const std::string &name, std::int64_t now)
{
	forget(folder);
	std::string clean = name;
	std::erase(clean, '"');
	list_.insert(list_.begin(), RecentProject{fs::absolute(folder).lexically_normal(), clean, now});
	if (list_.size() > limit) {
		list_.resize(limit);
	}
}

void RecentProjects::forget(const fs::path &folder)
{
	std::erase_if(list_, [&](const RecentProject &p) { return same_folder(p.folder, folder); });
}

fs::path default_projects_folder()
{
#ifdef _WIN32
	PWSTR documents = nullptr;
	if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents)) && documents) {
		fs::path folder = fs::path(documents) / "GameEngine Projects";
		CoTaskMemFree(documents);
		return folder;
	}
	CoTaskMemFree(documents);
	return fs::current_path() / "GameEngine Projects";
#else
	const char *home = std::getenv("HOME");
	return fs::path(home ? home : ".") / "GameEngine Projects";
#endif
}

std::int64_t now_seconds()
{
	return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string when_text(std::int64_t then, std::int64_t now)
{
	const std::int64_t ago = now - then;
	if (then <= 0) {
		return "never";
	}
	if (ago < 60) {
		return "just now";
	}
	if (ago < 3600) {
		const auto m = ago / 60;
		return std::to_string(m) + (m == 1 ? " minute ago" : " minutes ago");
	}
	if (ago < 86400) {
		const auto h = ago / 3600;
		return std::to_string(h) + (h == 1 ? " hour ago" : " hours ago");
	}
	if (ago < 2 * 86400) {
		return "yesterday";
	}
	if (ago < 14 * 86400) {
		return std::to_string(ago / 86400) + " days ago";
	}
	const std::time_t t = static_cast<std::time_t>(then);
	std::tm parts{};
#ifdef _WIN32
	localtime_s(&parts, &t);
#else
	localtime_r(&t, &parts);
#endif
	char text[32];
	std::strftime(text, sizeof text, "%d %b %Y", &parts);
	return text;
}

} // namespace engine::editor
