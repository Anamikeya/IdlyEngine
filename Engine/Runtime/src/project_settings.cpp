#include <engine/runtime/project_settings.h>
#include <engine/assets/importers.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>

namespace engine::runtime {
namespace {
bool control(unsigned char c) { return c < 32 || c == 127; }
std::string upper(std::string_view text) {
    std::string out(text);
    for (auto &c : out) c = char(std::toupper(static_cast<unsigned char>(c)));
    return out;
}
Result<void> check_name(const std::string &name) {
    if (name.empty() || name.size() > 64) return fail(ErrorCode::InvalidArgument, "A game's name is 1 to 64 bytes");
    for (const char c : name)
        if (control(static_cast<unsigned char>(c)) || std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos)
            return fail(ErrorCode::InvalidArgument, "A game's name names its files, so it cannot hold \\ / : * ? \" < > | or control characters");
    if (name.front() == ' ' || name.back() == ' ' || name.back() == '.')
        return fail(ErrorCode::InvalidArgument, "A game's name cannot start with a space or end with a space or a dot");
    static constexpr std::array<std::string_view, 22> reserved{"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7",
                                                               "COM8", "COM9", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    const auto stem = upper(std::string_view(name).substr(0, name.find('.')));
    if (std::ranges::find(reserved, stem) != reserved.end()) return fail(ErrorCode::InvalidArgument, "'" + name + "' is a name Windows keeps for a device");
    return {};
}
Result<void> check_scene(const std::string &path, const char *what) {
    const auto normalized = assets::normalize_asset_path(path);
    if (!normalized || normalized.value() != path)
        return fail(ErrorCode::InvalidArgument, std::string(what) + " '" + path + "' must be a path inside the project, '/'-separated");
    if (!path.ends_with(".scene")) return fail(ErrorCode::InvalidArgument, std::string(what) + " '" + path + "' is not a .scene file");
    return {};
}
// The text between the quotes of a value written as "...": no quotes, backslashes or control characters inside.
std::optional<std::string> quoted(std::string_view text) {
    if (text.size() < 2 || text.front() != '"' || text.back() != '"') return std::nullopt;
    const auto inside = text.substr(1, text.size() - 2);
    if (std::ranges::any_of(inside, [](char c) { return c == '"' || c == '\\' || control(static_cast<unsigned char>(c)); })) return std::nullopt;
    return std::string(inside);
}
// A scene file as start_scene names it: relative to the project and '/'-separated; empty when it is not one in it.
std::string scene_in(const std::filesystem::path &project, const std::filesystem::path &file) {
    std::error_code ec;
    const auto inside = std::filesystem::relative(file, project, ec);
    if (ec || inside.empty()) return {};
    const auto text = inside.generic_u8string();
    std::string out(reinterpret_cast<const char *>(text.data()), text.size());
    return check_scene(out, "") ? out : std::string{};
}
std::optional<int> integer(std::string_view text) {
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return value;
}
}

Result<void> validate_project_settings(const ProjectSettings &s) {
    if (auto named = check_name(s.name); !named) return named;
    if (s.version.empty() || s.version.size() > 32 ||
        !std::ranges::all_of(s.version, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_' || c == '+'; }))
        return fail(ErrorCode::InvalidArgument, "A version is 1 to 32 letters, digits, '.', '-', '_' or '+'");
    if (auto start = check_scene(s.start_scene, "The start scene"); !start) return start;
    if (s.package_scenes.size() > max_package_scenes) return fail(ErrorCode::InvalidArgument, "A package holds at most 256 scenes besides the start scene");
    std::set<std::string> seen{s.start_scene};
    for (const auto &scene : s.package_scenes) {
        if (auto checked = check_scene(scene, "A packaged scene"); !checked) return checked;
        if (!seen.insert(scene).second) return fail(ErrorCode::InvalidArgument, "The scene '" + scene + "' is listed twice");
    }
    if (!s.credits.empty()) {
        const auto normalized = assets::normalize_asset_path(s.credits);
        if (!normalized || normalized.value() != s.credits)
            return fail(ErrorCode::InvalidArgument, "The credits file '" + s.credits + "' must be a path inside the project, '/'-separated");
    }
    if (s.window_width < 640 || s.window_width > 16384 || s.window_height < 360 || s.window_height > 16384)
        return fail(ErrorCode::InvalidArgument, "A window is 640x360 to 16384x16384");
    if (s.engine_release < 0 || s.engine_release > 100000) return fail(ErrorCode::InvalidArgument, "An engine release is 0 to 100000");
    if (s.template_name.size() > 64 || s.template_name.find('"') != std::string::npos)
        return fail(ErrorCode::InvalidArgument, "A template's name is at most 64 bytes, with no quotes");
    if (auto input = gameplay::validate_input_bindings(s.input); !input) return input;
    if (auto touch = gameplay::validate_touch_layout(s.touch, *gameplay::effective_bindings(s.input)); !touch) return touch;
    if (auto phone = validate_phone_graphics(s.phone); !phone) return phone;
    if (s.highlight && !std::ranges::all_of(*s.highlight, [](double v) { return v >= 0 && v <= 1; }))
        return fail(ErrorCode::InvalidArgument, "The highlight's red, green and blue are 0 to 1");
    return {};
}

Result<ProjectSettings> parse_project_settings(std::string_view text) {
    std::istringstream in{std::string(text)};
    std::string line;
    if (!std::getline(in, line)) return fail(ErrorCode::ParseError, "An empty file is not project settings");
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line != "ENGINE_PROJECT 1") return fail(ErrorCode::ParseError, "Project settings start with ENGINE_PROJECT 1");
    ProjectSettings s;
    std::set<std::string> keys, input_names;
    // The touch lines' numbers, for their names, which are checked once every input line is read.
    int stick_line = 0, look_line = 0;
    std::vector<int> button_lines;
    int number = 1;
    while (std::getline(in, line)) {
        ++number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        const auto where = "line " + std::to_string(number) + ": ";
        const auto space = line.find(' ');
        const std::string key = line.substr(0, space);
        const std::string_view value = space == std::string::npos ? std::string_view{} : std::string_view(line).substr(space + 1);
        if (key != "package_scene" && key != "input_action" && key != "input_axis" && key != "touch_button" && !keys.insert(key).second)
            return fail(ErrorCode::ParseError, where + "'" + key + "' is given twice");
        if (key == "touch_stick" || key == "touch_look" || key == "touch_button") {
            // Milestone 11: the phone's controls (gameplay/touch_controls.h).
            if (key == "touch_stick") {
                auto stick = gameplay::parse_touch_stick(value);
                if (!stick) return fail(ErrorCode::ParseError, where + stick.error().message);
                s.touch.stick = std::move(stick.value());
                stick_line = number;
            } else if (key == "touch_look") {
                auto look = gameplay::parse_touch_look(value);
                if (!look) return fail(ErrorCode::ParseError, where + look.error().message);
                s.touch.look = std::move(look.value());
                look_line = number;
            } else {
                auto button = gameplay::parse_touch_button(value);
                if (!button) return fail(ErrorCode::ParseError, where + button.error().message);
                if (s.touch.buttons.size() == gameplay::max_touch_buttons)
                    return fail(ErrorCode::ParseError, where + "a game has at most " + std::to_string(gameplay::max_touch_buttons) + " touch buttons");
                for (const auto &other : s.touch.buttons)
                    if (other.action == button.value().action) return fail(ErrorCode::ParseError, where + "'" + other.action + "' has a touch button already");
                s.touch.buttons.push_back(std::move(button.value()));
                button_lines.push_back(number);
            }
            continue;
        }
        if (key == "input_action" || key == "input_axis") {
            // Milestone 10: the game's own input, one action or axis a line (gameplay/input.h).
            std::string name;
            if (key == "input_action") {
                auto action = gameplay::parse_input_action(value);
                if (!action) return fail(ErrorCode::ParseError, where + action.error().message);
                name = action.value().name;
                s.input.actions.push_back(std::move(action.value()));
            } else {
                auto axis = gameplay::parse_input_axis(value);
                if (!axis) return fail(ErrorCode::ParseError, where + axis.error().message);
                name = axis.value().name;
                s.input.axes.push_back(std::move(axis.value()));
            }
            if (!input_names.insert(name).second) return fail(ErrorCode::ParseError, where + "the input '" + name + "' is named twice (actions and axes share names)");
            if (s.input.actions.size() > gameplay::max_input_actions || s.input.axes.size() > gameplay::max_input_axes)
                return fail(ErrorCode::ParseError, where + "a game has at most " + std::to_string(gameplay::max_input_actions) + " input actions and " +
                                                       std::to_string(gameplay::max_input_axes) + " axes");
            continue;
        }
        if (key == "name" || key == "version" || key == "start_scene" || key == "package_scene" || key == "credits" || key == "template") {
            const auto text_value = quoted(value);
            if (!text_value) return fail(ErrorCode::ParseError, where + "'" + key + "' takes text in quotes");
            if (key == "name") s.name = *text_value;
            else if (key == "version") s.version = *text_value;
            else if (key == "start_scene") s.start_scene = *text_value;
            else if (key == "credits") s.credits = *text_value;
            else if (key == "template") s.template_name = *text_value;
            else s.package_scenes.push_back(*text_value);
        } else if (key == "engine") {
            const auto release = integer(value);
            if (!release) return fail(ErrorCode::ParseError, where + "'engine' takes a whole number");
            s.engine_release = *release;
        } else if (key == "window") {
            const auto gap = value.find(' ');
            const auto width = gap == std::string_view::npos ? std::nullopt : integer(value.substr(0, gap));
            const auto height = gap == std::string_view::npos ? std::nullopt : integer(value.substr(gap + 1));
            if (!width || !height) return fail(ErrorCode::ParseError, where + "'window' takes a width and a height");
            s.window_width = *width;
            s.window_height = *height;
        } else if (key == "fullscreen" || key == "vsync") {
            if (value != "0" && value != "1") return fail(ErrorCode::ParseError, where + "'" + key + "' is 0 or 1");
            (key == "fullscreen" ? s.fullscreen : s.vsync) = value == "1";
        } else if (key == "phone_graphics") {
            auto phone = parse_phone_graphics(value);
            if (!phone) return fail(ErrorCode::ParseError, where + phone.error().message);
            s.phone = phone.value();
        } else if (key == "textures") {
            if (value != "compressed") return fail(ErrorCode::ParseError, where + "'textures' is followed by compressed; without the line a package holds them as they are");
            s.compress_textures = true;
        } else if (key == "highlight") {
            if (value == "none") s.highlight.reset();
            else {
                std::array<double, 3> color{};
                const char *at = value.data(), *const end = value.data() + value.size();
                bool good = true;
                for (std::size_t i = 0; i < 3 && good; ++i) {
                    if (i) good = at != end && *at++ == ' ';
                    if (!good) break;
                    const auto [next, error] = std::from_chars(at, end, color[i]);
                    good = error == std::errc{};
                    at = next;
                }
                if (!good || at != end) return fail(ErrorCode::ParseError, where + "'highlight' takes red, green and blue, each 0 to 1, or none");
                s.highlight = color;
            }
        } else {
            return fail(ErrorCode::ParseError, where + "unknown key '" + key + "'");
        }
    }
    if (!keys.contains("name")) return fail(ErrorCode::ParseError, "Project settings need a name");
    if (!keys.contains("start_scene")) return fail(ErrorCode::ParseError, "Project settings need a start_scene");
    // The touch lines name the game's actions and axes, wherever its input lines are.
    if (!s.touch.empty()) {
        const auto names = gameplay::effective_bindings(s.input);
        const auto at = [](int at_line) { return "line " + std::to_string(at_line) + ": "; };
        if (s.touch.stick)
            if (auto ok = gameplay::check_touch_stick(*s.touch.stick, *names); !ok) return fail(ErrorCode::ParseError, at(stick_line) + ok.error().message);
        if (s.touch.look)
            if (auto ok = gameplay::check_touch_look(*s.touch.look, *names); !ok) return fail(ErrorCode::ParseError, at(look_line) + ok.error().message);
        for (std::size_t i = 0; i < s.touch.buttons.size(); ++i)
            if (auto ok = gameplay::check_touch_button(s.touch.buttons[i], *names); !ok) return fail(ErrorCode::ParseError, at(button_lines[i]) + ok.error().message);
    }
    if (auto valid = validate_project_settings(s); !valid) return valid.error();
    return s;
}

std::string write_project_settings(const ProjectSettings &s) {
    std::string out = "ENGINE_PROJECT 1\n";
    out += "name \"" + s.name + "\"\n";
    out += "version \"" + s.version + "\"\n";
    out += "start_scene \"" + s.start_scene + "\"\n";
    for (const auto &scene : s.package_scenes) out += "package_scene \"" + scene + "\"\n";
    if (!s.credits.empty()) out += "credits \"" + s.credits + "\"\n";
    out += "window " + std::to_string(s.window_width) + ' ' + std::to_string(s.window_height) + '\n';
    out += std::string("fullscreen ") + (s.fullscreen ? "1" : "0") + '\n';
    out += std::string("vsync ") + (s.vsync ? "1" : "0") + '\n';
    if (s.engine_release > 0) out += "engine " + std::to_string(s.engine_release) + '\n';
    if (!s.template_name.empty()) out += "template \"" + s.template_name + "\"\n";
    for (const auto &action : s.input.actions) out += "input_action " + gameplay::write_input_action(action) + '\n';
    for (const auto &axis : s.input.axes) out += "input_axis " + gameplay::write_input_axis(axis) + '\n';
    if (s.touch.stick) out += "touch_stick " + gameplay::write_touch_stick(*s.touch.stick) + '\n';
    if (s.touch.look) out += "touch_look " + gameplay::write_touch_look(*s.touch.look) + '\n';
    for (const auto &button : s.touch.buttons) out += "touch_button " + gameplay::write_touch_button(button) + '\n';
    if (s.highlight != default_highlight) {
        out += "highlight";
        if (!s.highlight) out += " none";
        else
            for (const double v : *s.highlight) {
                char digits[32];
                out += ' ';
                out.append(digits, std::to_chars(digits, digits + sizeof digits, v).ptr);
            }
        out += '\n';
    }
    if (!s.phone.empty()) out += "phone_graphics " + write_phone_graphics(s.phone) + '\n';
    if (s.compress_textures) out += "textures compressed\n";
    return out;
}

Result<ProjectSettings> read_project_settings(const std::filesystem::path &project) {
    const auto file = project / project_file_name;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) return fail(ErrorCode::NotFound, "The project has no " + std::string(project_file_name));
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    if (!in && !in.eof()) return fail(ErrorCode::InvalidState, std::string(project_file_name) + " cannot be read");
    auto parsed = parse_project_settings(text.str());
    if (!parsed) {
        auto error = parsed.error();
        error.message = std::string(project_file_name) + ": " + error.message;
        return error;
    }
    return parsed;
}

Result<void> save_project_settings(const std::filesystem::path &project, const ProjectSettings &s) {
    if (auto valid = validate_project_settings(s); !valid) return valid;
    const auto file = project / project_file_name;
    auto temporary = file;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << write_project_settings(s);
        if (!out) return fail(ErrorCode::InvalidState, std::string(project_file_name) + " cannot be written");
    }
    std::error_code ec;
    std::filesystem::rename(temporary, file, ec);
    if (ec) {
        std::filesystem::remove(temporary, ec);
        return fail(ErrorCode::InvalidState, std::string(project_file_name) + " cannot be written");
    }
    return {};
}

ProjectSettings default_project_settings(const std::filesystem::path &project, const std::filesystem::path &scene) {
    ProjectSettings s;
    // The folder's name, keeping what a file name can hold.
    const auto folder = project.filename().u8string();
    for (const char8_t c : folder) {
        const char ch = char(c);
        if (!control(static_cast<unsigned char>(ch)) && std::string_view("\\/:*?\"<>|").find(ch) == std::string_view::npos) s.name += ch;
    }
    while (!s.name.empty() && (s.name.back() == ' ' || s.name.back() == '.')) s.name.pop_back();
    while (!s.name.empty() && s.name.front() == ' ') s.name.erase(s.name.begin());
    if (s.name.size() > 64) s.name.resize(64);
    if (!check_name(s.name)) s.name = "Game";
    if (!scene.empty()) s.start_scene = scene_in(project, scene);
    if (s.start_scene.empty())
        if (const auto found = project_scene_files(project); !found.empty()) s.start_scene = found.front();
    return s;
}

std::vector<std::string> project_scene_files(const std::filesystem::path &project) {
    std::vector<std::string> found;
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(project, std::filesystem::directory_options::skip_permission_denied, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        if (it.depth() >= 8) it.disable_recursion_pending();
        if (it->is_regular_file(ec) && it->path().extension() == ".scene")
            if (auto path = scene_in(project, it->path()); !path.empty()) found.push_back(std::move(path));
    }
    std::ranges::sort(found);
    return found;
}

} // namespace engine::runtime
