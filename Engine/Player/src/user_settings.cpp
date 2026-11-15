#include <engine/player/user_settings.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <sstream>

namespace engine::player {
namespace {
std::string_view trim(std::string_view v) {
    while (!v.empty() && (v.front() == ' ' || v.front() == '\t' || v.front() == '\r')) v.remove_prefix(1);
    while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '\r')) v.remove_suffix(1);
    return v;
}
std::optional<int> integer(std::string_view text) {
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return value;
}
std::optional<double> number(std::string_view text) {
    double value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || !(value == value)) return std::nullopt;
    return value;
}
std::optional<bool> flag(std::string_view text) {
    if (text == "1" || text == "true") return true;
    if (text == "0" || text == "false") return false;
    return std::nullopt;
}
std::string shortest(double value) {
    std::array<char, 32> buffer{};
    const auto [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value);
    return error == std::errc{} ? std::string(buffer.data(), end) : std::string("1");
}
} // namespace

UserSettings default_user_settings(const runtime::ProjectSettings &project) {
    UserSettings s;
    s.width = project.window_width;
    s.height = project.window_height;
    s.fullscreen = project.fullscreen;
    s.vsync = project.vsync;
    return s;
}

UserSettings parse_user_settings(std::string_view text, const UserSettings &defaults, std::vector<std::string> *problems) {
    UserSettings s = defaults;
    const auto report = [&](std::string message) { if (problems) problems->push_back(std::move(message)); };
    std::string section;
    std::set<std::string> seen;
    int line_number = 0;
    while (!text.empty()) {
        const auto end = text.find('\n');
        const auto line = trim(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        ++line_number;
        if (line.empty() || line.front() == '#' || line.front() == ';') continue;
        if (line.front() == '[') {
            if (line.back() != ']') { report("Line " + std::to_string(line_number) + " is not a [section]"); section.clear(); continue; }
            section = std::string(trim(line.substr(1, line.size() - 2)));
            if (section != "display" && section != "controls") report("Unknown section [" + section + "]");
            continue;
        }
        const auto equals = line.find('=');
        if (equals == std::string_view::npos) { report("Line " + std::to_string(line_number) + " has no '='"); continue; }
        const std::string key(trim(line.substr(0, equals)));
        const auto value = trim(line.substr(equals + 1));
        const std::string name = section + "." + key;
        if (!seen.insert(name).second) { report("'" + key + "' is set twice; the first is kept"); continue; }
        const auto bad = [&] { report("'" + key + "' cannot be '" + std::string(value) + "'; keeping " + (key == "mouse_sensitivity" ? shortest(s.mouse_sensitivity) : "the default")); };
        if (name == "display.width") {
            if (const auto v = integer(value); v && *v >= min_width && *v <= max_size) s.width = *v; else bad();
        } else if (name == "display.height") {
            if (const auto v = integer(value); v && *v >= min_height && *v <= max_size) s.height = *v; else bad();
        } else if (name == "display.fullscreen") {
            if (const auto v = flag(value)) s.fullscreen = *v; else bad();
        } else if (name == "display.vsync") {
            if (const auto v = flag(value)) s.vsync = *v; else bad();
        } else if (name == "controls.mouse_sensitivity") {
            if (const auto v = number(value); v && *v >= min_sensitivity && *v <= max_sensitivity) s.mouse_sensitivity = *v; else bad();
        } else if (name == "controls.invert_y") {
            if (const auto v = flag(value)) s.invert_y = *v; else bad();
        } else report("Unknown setting '" + key + "'" + (section.empty() ? std::string() : " in [" + section + "]"));
    }
    return s;
}

std::string write_user_settings(const UserSettings &s) {
    std::ostringstream out;
    out << "# Written by the game when its settings change.\n"
        << "[display]\nwidth = " << s.width << "\nheight = " << s.height << "\nfullscreen = " << (s.fullscreen ? 1 : 0) << "\nvsync = " << (s.vsync ? 1 : 0)
        << "\n\n[controls]\nmouse_sensitivity = " << shortest(s.mouse_sensitivity) << "\ninvert_y = " << (s.invert_y ? 1 : 0) << '\n';
    return out.str();
}

UserSettings load_user_settings(const std::filesystem::path &folder, const UserSettings &defaults, std::vector<std::string> *problems) {
    std::ifstream file(folder / user_settings_file, std::ios::binary);
    if (!file) return defaults;
    std::string text;
    std::array<char, 4096> chunk{};
    while (file.read(chunk.data(), chunk.size()) || file.gcount() > 0) {
        text.append(chunk.data(), std::size_t(file.gcount()));
        if (text.size() > 64 * 1024) {
            if (problems) problems->push_back("settings.ini is larger than 64 KB; using the defaults");
            return defaults;
        }
    }
    return parse_user_settings(text, defaults, problems);
}

Result<void> save_user_settings(const std::filesystem::path &folder, const UserSettings &s) {
    return write_file_atomically(folder / user_settings_file, write_user_settings(s));
}

Result<std::filesystem::path> default_user_folder(std::string_view game_name) {
    if (game_name.empty()) return fail(ErrorCode::InvalidArgument, "The game has no name");
#ifdef _WIN32
    const wchar_t *local = _wgetenv(L"LOCALAPPDATA");
    if (!local || !*local) return fail(ErrorCode::NotFound, "LOCALAPPDATA is not set, so the game has nowhere to keep its settings");
    return std::filesystem::path(local) / utf8_path(game_name);
#else
    // Elsewhere the host says where its files go (Android: the app's own storage); XDG's place otherwise.
    const char *home = std::getenv("XDG_DATA_HOME");
    if (!home || !*home) return fail(ErrorCode::NotFound, "XDG_DATA_HOME is not set, so the game has nowhere to keep its settings");
    return std::filesystem::path(home) / utf8_path(game_name);
#endif
}

std::vector<std::pair<int, int>> offered_resolutions(int screen_width, int screen_height, std::pair<int, int> current) {
    static constexpr std::array<std::pair<int, int>, 12> common{{{1280, 720}, {1280, 800}, {1366, 768}, {1440, 900}, {1600, 900}, {1680, 1050},
                                                                 {1920, 1080}, {1920, 1200}, {2560, 1080}, {2560, 1440}, {2560, 1600}, {3840, 2160}}};
    std::vector<std::pair<int, int>> sizes;
    for (const auto &size : common)
        if (size.first <= screen_width && size.second <= screen_height) sizes.push_back(size);
    if (std::ranges::find(sizes, current) == sizes.end()) sizes.push_back(current);
    std::ranges::sort(sizes, [](const auto &a, const auto &b) {
        const auto area = [](const auto &s) { return std::int64_t(s.first) * s.second; };
        return area(a) != area(b) ? area(a) < area(b) : a.first < b.first;
    });
    return sizes;
}

Result<void> write_file_atomically(const std::filesystem::path &path, std::string_view text) {
    std::error_code error;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), error);
    if (error) return fail(ErrorCode::InvalidState, "Cannot make " + path_text(path.parent_path()) + ": " + error.message());
    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(text.data(), std::streamsize(text.size()));
        out.flush();
        if (!out) return fail(ErrorCode::InvalidState, "Cannot write " + path_text(temporary));
    }
    std::filesystem::rename(temporary, path, error);
    if (error) {
        std::filesystem::remove(temporary, error);
        return fail(ErrorCode::InvalidState, "Cannot replace " + path_text(path));
    }
    return {};
}

std::filesystem::path utf8_path(std::string_view text) { return std::u8string(reinterpret_cast<const char8_t *>(text.data()), text.size()); }
std::string path_text(const std::filesystem::path &path) {
    const auto text = path.u8string();
    return std::string(reinterpret_cast<const char *>(text.data()), text.size());
}

} // namespace engine::player
