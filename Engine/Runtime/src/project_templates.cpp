#include <engine/runtime/project_templates.h>

#include <engine/runtime/project_settings.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string_view>
#include <utility>

namespace engine::runtime {

namespace fs = std::filesystem;

namespace {

std::string utf8(const fs::path &path)
{
	const auto text = path.u8string();
	return std::string(reinterpret_cast<const char *>(text.data()), text.size());
}

fs::path from_utf8(const std::string &text)
{
	return fs::path(std::u8string(text.begin(), text.end()));
}

// "text" -> text; nothing when it is not one quoted string.
bool unquote(const std::string &value, std::string &out)
{
	if (value.size() < 2 || value.front() != '"' || value.back() != '"') {
		return false;
	}
	out = value.substr(1, value.size() - 2);
	return out.find('"') == std::string::npos;
}

Result<ProjectTemplate> read_template(const fs::path &folder)
{
	const fs::path file = folder / "Template.txt";
	std::ifstream in(file, std::ios::binary);
	if (!in) {
		return fail(ErrorCode::NotFound, utf8(file) + " cannot be read");
	}
	std::string line;
	std::getline(in, line);
	if (!line.empty() && line.back() == '\r') {
		line.pop_back();
	}
	if (line != "TEMPLATE 1") {
		return fail(ErrorCode::ParseError, utf8(file) + ": a template starts with TEMPLATE 1");
	}
	ProjectTemplate t;
	t.id = utf8(folder.filename());
	std::string project;
	int number = 1;
	while (std::getline(in, line)) {
		++number;
		if (!line.empty() && line.back() == '\r') {
			line.pop_back();
		}
		if (line.empty()) {
			continue;
		}
		const auto space = line.find(' ');
		const std::string key = line.substr(0, space), value = space == std::string::npos ? std::string() : line.substr(space + 1);
		const std::string where = utf8(file) + ":" + std::to_string(number) + ": ";
		std::string text;
		if (key == "order") {
			try {
				t.order = std::stoi(value);
			} catch (...) {
				return fail(ErrorCode::ParseError, where + "'order' takes a whole number");
			}
		} else if (key == "name" || key == "description" || key == "project" || key == "picture" || key == "start_scene") {
			if (!unquote(value, text)) {
				return fail(ErrorCode::ParseError, where + "'" + key + "' takes text in quotes");
			}
			if (key == "name") t.name = text;
			else if (key == "description") t.description = text;
			else if (key == "project") project = text;
			else if (key == "start_scene") t.start_scene = text;
			else t.picture = (folder / from_utf8(text)).lexically_normal();
		} else {
			return fail(ErrorCode::ParseError, where + "unknown key '" + key + "'");
		}
	}
	if (t.name.empty()) {
		return fail(ErrorCode::ParseError, utf8(file) + ": a template needs a name");
	}
	t.project = (folder / from_utf8(project.empty() ? std::string("Project") : project)).lexically_normal();
	std::error_code ec;
	if (!fs::is_directory(t.project, ec)) {
		return fail(ErrorCode::NotFound, utf8(file) + ": its project folder " + utf8(t.project) + " is not there");
	}
	if (!t.picture.empty() && !fs::is_regular_file(t.picture, ec)) {
		t.picture.clear();
	}
	return t;
}

// What a copy leaves out: what belongs to one person or one build.
bool left_out(const fs::path &relative, bool directory)
{
	const std::string first = utf8(*relative.begin());
	if (directory) {
		const std::string name = utf8(relative.filename());
		return name == "Saved" || name == ".git" || name == ".vs" || name == "out" || name.rfind("build", 0) == 0;
	}
	(void)first;
	const std::string name = utf8(relative.filename());
	return name.size() > 13 && name.substr(name.size() - 13) == ".scene.editor";
}

Result<std::string> read_text(const fs::path &file)
{
	std::ifstream in(file, std::ios::binary);
	std::ostringstream read;
	read << in.rdbuf();
	if (!in) {
		return fail(ErrorCode::Internal, "Cannot read " + utf8(file));
	}
	return read.str();
}

Result<void> write_text(const fs::path &file, const std::string &text)
{
	std::ofstream out(file, std::ios::binary | std::ios::trunc);
	out << text;
	out.close();
	if (!out) {
		return fail(ErrorCode::Internal, "Cannot write " + utf8(file));
	}
	return {};
}

std::string generic(const fs::path &path)
{
	const auto text = path.generic_u8string();
	return std::string(reinterpret_cast<const char *>(text.data()), text.size());
}

// How PowerShell starts a program: & 'D:/a folder/it''s here/program.exe'. It ends a text in single quotes at a curly
// one too (U+2018 to U+201B, in UTF-8 E2 80 98 to 9B), so those are written twice like the straight one.
std::string powershell_command(const fs::path &program)
{
	const std::string path = generic(program);
	std::string command = "& '";
	for (std::size_t at = 0; at < path.size();) {
		const bool curly = path.compare(at, 2, "\xe2\x80") == 0 && at + 2 < path.size() && path[at + 2] >= '\x98' && path[at + 2] <= '\x9b';
		const std::string piece = path.substr(at, curly ? 3 : 1);
		command += piece;
		if (curly || piece == "'") {
			command += piece;
		}
		at += piece.size();
	}
	return command + "'";
}

using Words = std::array<std::pair<std::string_view, std::string>, 6>;

// `text` with each word replaced, in one pass, so that a project named "@DOCS@" stays that.
std::string fill_in(const std::string &text, const Words &words)
{
	std::string out;
	for (std::size_t at = 0; at < text.size();) {
		const auto word = std::ranges::find_if(words, [&](const auto &w) { return text.compare(at, w.first.size(), w.first) == 0; });
		if (word == words.end()) {
			out += text[at++];
		} else {
			out += word->second;
			at += word->first.size();
		}
	}
	return out;
}

struct StarterFile {
	fs::path path; // In the project.
	std::string text;
};

// What every new project gets beside its template's files (the header says what), without what the template has itself.
// Read before anything of the project is made, so that a file missing here leaves no half-made project behind.
Result<std::vector<StarterFile>> read_starter_files(const ProjectTemplate &t, const std::string &name, const fs::path &mcp_relay)
{
	std::vector<StarterFile> out;
	if (t.starter.empty()) {
		return out;
	}
	std::error_code ec;
	const fs::path docs = (fs::absolute(t.starter, ec) / ".." / ".." / "docs").lexically_normal(), programs = mcp_relay.parent_path();
	const Words words{{{"@NAME@", name}, {"@TEMPLATE@", t.name}, {"@ABOUT@", t.description}, {"@PLAYER@", powershell_command(programs / "engine_player.exe")},
		{"@EDITOR@", powershell_command(programs / "engine_editor.exe")}, {"@DOCS@", generic(docs)}}};
	std::vector<std::pair<fs::path, fs::path>> files; // From, and its path in the project.
	for (fs::directory_iterator it(t.starter, ec), end; !ec && it != end; it.increment(ec)) {
		if (it->is_regular_file(ec)) {
			files.emplace_back(it->path(), it->path().extension() == ".in" ? it->path().stem() : it->path().filename());
		}
	}
	if (ec) {
		return fail(ErrorCode::Internal, "Cannot read " + utf8(t.starter) + ": " + ec.message());
	}
	files.emplace_back(docs / "lua" / "engine.lua", fs::path("EngineApi") / "engine.lua");
	for (const auto &[from, relative] : files) {
		if (fs::exists(t.project / relative, ec)) {
			continue;
		}
		const auto text = read_text(from);
		if (!text) {
			return text.error();
		}
		out.push_back({relative, from.extension() == ".in" ? fill_in(text.value(), words) : text.value()});
	}
	return out;
}

} // namespace

std::vector<ProjectTemplate> find_project_templates(const fs::path &folder, std::vector<std::string> *problems)
{
	std::vector<ProjectTemplate> found;
	std::error_code ec;
	const fs::path starter = (folder / "Starter").lexically_normal();
	const bool has_starter = fs::is_directory(starter, ec);
	for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
		if (!it->is_directory(ec) || !fs::exists(it->path() / "Template.txt", ec)) {
			continue;
		}
		if (auto t = read_template(it->path())) {
			found.push_back(std::move(t.value()));
			if (has_starter) {
				found.back().starter = starter;
			}
		} else if (problems) {
			problems->push_back(t.error().message);
		}
	}
	if (ec && problems) {
		problems->push_back("The templates folder " + utf8(folder) + " cannot be read: " + ec.message());
	}
	std::ranges::sort(found, [](const ProjectTemplate &a, const ProjectTemplate &b) { return a.order != b.order ? a.order < b.order : a.name < b.name; });
	return found;
}

std::string project_name_problem(const std::string &name)
{
	if (name.empty()) {
		return "A project needs a name";
	}
	if (name.size() > 64) {
		return "A project's name is at most 64 bytes";
	}
	if (name.find_first_of("/\\:*?\"<>|") != std::string::npos) {
		return "A project's name cannot hold / \\ : * ? \" < > or |";
	}
	if (std::any_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) < 32; })) {
		return "A project's name cannot hold control characters";
	}
	if (name.front() == ' ' || name.back() == ' ' || name.back() == '.') {
		return "A project's name cannot start with a space, or end with a space or a dot";
	}
	std::string upper;
	for (const char c : name.substr(0, name.find('.'))) {
		upper += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
	}
	for (const char *reserved : {"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "LPT1", "LPT2", "LPT3"}) {
		if (upper == reserved) {
			return "'" + name + "' is a name Windows keeps for itself";
		}
	}
	return {};
}

std::string point_mcp_config_at(std::string config, const fs::path &relay)
{
	static constexpr std::string_view placeholder = "\"command\": \"engine_mcp.exe\"";
	const auto at = config.find(placeholder);
	if (relay.empty() || at == std::string::npos) {
		return config;
	}
	std::string json = "\"command\": \"";
	const auto generic = relay.generic_u8string();
	for (const char c : std::string(reinterpret_cast<const char *>(generic.data()), generic.size())) {
		if (c == '"' || c == '\\') {
			json += '\\';
		}
		json += c;
	}
	json += '"';
	return config.replace(at, placeholder.size(), json);
}

Result<fs::path> create_project_from_template(const ProjectTemplate &t, const fs::path &parent, const std::string &name, const fs::path &mcp_relay)
{
	if (const auto problem = project_name_problem(name); !problem.empty()) {
		return fail(ErrorCode::InvalidArgument, problem);
	}
	const fs::path target = parent / from_utf8(name);
	std::error_code ec;
	if (fs::exists(target, ec) && !(fs::is_directory(target, ec) && fs::is_empty(target, ec))) {
		return fail(ErrorCode::Conflict, utf8(target) + " is already there and holds files: choose another name or folder");
	}
	// A template inside the folder it would be copied into would copy itself without end.
	const auto source = fs::weakly_canonical(t.project, ec), into = fs::weakly_canonical(target, ec);
	if (utf8(into).rfind(utf8(source), 0) == 0) {
		return fail(ErrorCode::InvalidArgument, "A project cannot be made inside its own template's folder");
	}
	const auto starter = read_starter_files(t, name, mcp_relay);
	if (!starter) {
		return starter.error();
	}
	fs::create_directories(target, ec);
	if (ec) {
		return fail(ErrorCode::Internal, "Cannot make " + utf8(target) + ": " + ec.message());
	}
	for (auto it = fs::recursive_directory_iterator(t.project, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
		const fs::path relative = fs::relative(it->path(), t.project, ec);
		const bool directory = it->is_directory(ec);
		if (left_out(relative, directory)) {
			if (directory) {
				it.disable_recursion_pending();
			}
			continue;
		}
		const fs::path to = target / relative;
		if (directory) {
			fs::create_directories(to, ec);
		} else {
			fs::copy_file(it->path(), to, fs::copy_options::overwrite_existing, ec);
		}
		if (ec) {
			return fail(ErrorCode::Internal, "Cannot copy " + utf8(relative) + ": " + ec.message());
		}
	}
	if (ec) {
		return fail(ErrorCode::Internal, "Cannot copy the template: " + ec.message());
	}
	fs::create_directories(target / "Assets", ec);
	ProjectSettings settings = read_project_settings(target) ? read_project_settings(target).value() : default_project_settings(target);
	settings.name = name;
	if (!t.start_scene.empty()) {
		std::erase(settings.package_scenes, t.start_scene);
		settings.start_scene = t.start_scene;
	}
	settings.engine_release = current_engine_release;
	settings.template_name = t.id;
	if (auto saved = save_project_settings(target, settings); !saved) {
		return saved.error();
	}
	if (!t.starter.empty()) {
		for (const auto &file : starter.value()) {
			fs::create_directories((target / file.path).parent_path(), ec);
			if (auto written = write_text(target / file.path, file.text); !written) {
				return written.error();
			}
		}
		// Where AGENTS.md's commands write: neither content nor copied into another project.
		if (fs::create_directories(target / "Saved", ec); ec) {
			return fail(ErrorCode::Internal, "Cannot make " + utf8(target / "Saved") + ": " + ec.message());
		}
	}
	// Claude Code's .mcp.json, pointed at this engine's MCP relay.
	if (const fs::path config = target / ".mcp.json"; !mcp_relay.empty() && fs::is_regular_file(config, ec)) {
		const auto text = read_text(config);
		if (!text) {
			return text.error();
		}
		if (const std::string pointed = point_mcp_config_at(text.value(), mcp_relay); pointed != text.value()) {
			if (auto written = write_text(config, pointed); !written) {
				return written.error();
			}
		}
	}
	return target;
}

} // namespace engine::runtime
