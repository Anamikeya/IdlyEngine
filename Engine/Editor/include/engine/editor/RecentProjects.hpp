#pragma once
// The projects a person has opened, newest first (Milestone 9, slice 1), kept in their settings folder as
// projects.txt, one line each:
//
//   ENGINE_RECENT 1
//   project 1763900000 "My Shooter" "D:/Users/Ana/Documents/GameEngine Projects/My Shooter"
//
// The number is when it was last opened, in seconds since 1970. A project whose folder has gone stays listed (a drive
// can be unplugged) and says so; the person can forget it.
#include <engine/core/Result.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace engine::editor {

struct RecentProject {
	std::filesystem::path folder;
	std::string name;
	std::int64_t opened = 0; // Seconds since 1970.
	bool operator==(const RecentProject &) const = default;
};

class RecentProjects {
public:
	static constexpr std::size_t limit = 20;

	// Reads `file`; a missing file is an empty list, and a line that does not read is skipped.
	explicit RecentProjects(std::filesystem::path file = {});
	Result<void> save() const;

	// Newest first.
	const std::vector<RecentProject> &list() const { return list_; }
	// Opened now: to the front, named `name`; the oldest past the limit go.
	void opened(const std::filesystem::path &folder, const std::string &name, std::int64_t now_seconds);
	void forget(const std::filesystem::path &folder);
	const std::filesystem::path &file() const { return file_; }

private:
	std::filesystem::path file_;
	std::vector<RecentProject> list_;
};

// Where new projects go unless the person chooses elsewhere: Documents\GameEngine Projects on Windows, ~/GameEngine
// Projects elsewhere. Not made by this call.
std::filesystem::path default_projects_folder();
// Seconds since 1970, now.
std::int64_t now_seconds();
// "just now", "5 minutes ago", "yesterday", "3 days ago", or the date.
std::string when_text(std::int64_t then_seconds, std::int64_t now);

} // namespace engine::editor
