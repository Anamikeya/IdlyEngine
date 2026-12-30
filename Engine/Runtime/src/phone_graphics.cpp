#include <engine/runtime/phone_graphics.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace engine::runtime {
namespace {
template <class T> std::optional<T> number(std::string_view text) {
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return value;
}
std::string text_of(float value) {
    char buffer[32];
    const auto [end, error] = std::to_chars(buffer, buffer + sizeof buffer, value);
    return error == std::errc{} ? std::string(buffer, end) : std::string("0");
}
Result<void> in_range(const std::optional<int> &value, int least, int most, const char *what) {
    if (!value || (*value >= least && *value <= most)) return {};
    return fail(ErrorCode::InvalidArgument, std::string("phone_graphics: ") + what + " is " + std::to_string(least) + " to " + std::to_string(most));
}
}

Result<void> validate_phone_graphics(const ProjectPhoneGraphics &p) {
    if (p.scale && !(*p.scale >= min_phone_scale && *p.scale <= max_phone_scale)) // NaN too.
        return fail(ErrorCode::InvalidArgument, "phone_graphics: scale is 0.25 to 1");
    if (auto ok = in_range(p.msaa, 1, max_phone_msaa, "msaa"); !ok) return ok;
    if (auto ok = in_range(p.shadows, 0, max_phone_shadows, "shadows"); !ok) return ok;
    return in_range(p.skinned, 0, max_phone_skinned, "skinned");
}

Result<ProjectPhoneGraphics> parse_phone_graphics(std::string_view value) {
    std::vector<std::string_view> words;
    while (true) {
        const auto start = value.find_first_not_of(" \t");
        if (start == std::string_view::npos) break;
        value.remove_prefix(start);
        const auto end = std::min(value.find_first_of(" \t"), value.size());
        words.push_back(value.substr(0, end));
        value.remove_prefix(end);
    }
    if (words.empty() || words.size() % 2 != 0)
        return fail(ErrorCode::ParseError, "phone_graphics takes names, each with its value, such as: phone_graphics scale 0.5 shadows 0 skinned 16");
    ProjectPhoneGraphics p;
    for (std::size_t i = 0; i < words.size(); i += 2) {
        const auto name = words[i], text = words[i + 1];
        const auto twice = [&] { return fail(ErrorCode::ParseError, "phone_graphics: '" + std::string(name) + "' is given twice"); };
        const auto wrong = [&](const char *takes) { return fail(ErrorCode::ParseError, "phone_graphics: '" + std::string(name) + "' takes " + takes); };
        if (name == "scale") {
            if (p.scale) return twice();
            if (!(p.scale = number<float>(text))) return wrong("a number");
        } else if (name == "fxaa") {
            if (p.fxaa) return twice();
            if (text != "0" && text != "1") return wrong("0 or 1");
            p.fxaa = text == "1";
        } else if (name == "msaa" || name == "shadows" || name == "skinned") {
            auto &whole = name == "msaa" ? p.msaa : name == "shadows" ? p.shadows : p.skinned;
            if (whole) return twice();
            if (!(whole = number<int>(text))) return wrong("a whole number");
        } else {
            return fail(ErrorCode::ParseError, "phone_graphics has no '" + std::string(name) + "' (scale, msaa, fxaa, shadows, skinned)");
        }
    }
    if (auto valid = validate_phone_graphics(p); !valid) return valid.error();
    return p;
}

std::string write_phone_graphics(const ProjectPhoneGraphics &p) {
    std::string out;
    const auto add = [&](const char *name, const std::string &text) {
        if (!out.empty()) out += ' ';
        out += std::string(name) + ' ' + text;
    };
    if (p.scale) add("scale", text_of(*p.scale));
    if (p.msaa) add("msaa", std::to_string(*p.msaa));
    if (p.fxaa) add("fxaa", *p.fxaa ? "1" : "0");
    if (p.shadows) add("shadows", std::to_string(*p.shadows));
    if (p.skinned) add("skinned", std::to_string(*p.skinned));
    return out;
}

Result<std::vector<std::uint64_t>> parse_timed_ticks(std::string_view text) {
    std::vector<std::uint64_t> ticks;
    const char *at = text.data(), *const end = at + text.size();
    for (;;) {
        std::uint64_t tick = 0;
        const auto read = std::from_chars(at, end, tick);
        if (read.ec != std::errc{} || tick == 0 || tick > 10'000'000 || (!ticks.empty() && tick <= ticks.back()) || ticks.size() == max_timed_pictures ||
            (read.ptr != end && *read.ptr != ','))
            return fail(ErrorCode::InvalidArgument, "the ticks of the frames to time are whole numbers with commas between them, each above the one before, at most " +
                                                        std::to_string(max_timed_pictures) + ", such as 300,1500,2700");
        ticks.push_back(tick);
        if (read.ptr == end) return ticks;
        at = read.ptr + 1;
    }
}

PhoneGraphics phone_graphics(const ProjectPhoneGraphics &project, const std::function<std::string(const char *name)> &extra) {
    PhoneGraphics g;
    g.scale = project.scale.value_or(g.scale);
    g.msaa = static_cast<unsigned>(project.msaa.value_or(static_cast<int>(g.msaa)));
    g.fxaa = project.fxaa.value_or(g.fxaa);
    g.shadows = project.shadows.value_or(g.shadows);
    g.skinned = project.skinned.value_or(g.skinned);
    if (const auto v = extra("scale"); !v.empty()) {
        // "nan" reads as NaN, which std::clamp passes through: it counts as 0, as text that is not a number does.
        const float scale = std::strtof(v.c_str(), nullptr);
        g.scale = std::clamp(std::isnan(scale) ? 0.0f : scale, min_phone_scale, max_phone_scale);
    }
    if (const auto v = extra("msaa"); !v.empty()) g.msaa = static_cast<unsigned>(std::clamp(std::atoi(v.c_str()), 1, max_phone_msaa));
    if (const auto v = extra("fxaa"); !v.empty()) g.fxaa = v != "0";
    if (const auto v = extra("shadows"); !v.empty()) g.shadows = std::clamp(std::atoi(v.c_str()), 0, max_phone_shadows);
    if (const auto v = extra("skinned"); !v.empty()) g.skinned = std::clamp(std::atoi(v.c_str()), 0, max_phone_skinned);
    g.autopilot = extra("autopilot") == "1";
    g.scene = extra("scene");
    if (auto ticks = parse_timed_ticks(extra("time_pictures"))) g.time_pictures = std::move(ticks.value()); // Text that is none: nothing is timed.
    g.resume = extra("resume") == "1";
    g.fill_memory = std::clamp(std::atoi(extra("fill_memory").c_str()), 0, max_fill_memory);
    return g;
}

std::string describe(const PhoneGraphics &g) {
    char line[160];
    std::snprintf(line, sizeof line, "Graphics: scale %.2f, msaa %u, fxaa %d, shadows up to %d within %.0f m%s", static_cast<double>(g.scale), g.msaa,
                  g.fxaa ? 1 : 0, g.shadows, g.shadow_distance, g.autopilot ? ", autopilot" : "");
    std::string text = line;
    if (g.skinned >= 0) text += ", at most " + std::to_string(g.skinned) + " agents skinned";
    if (!g.scene.empty()) text += ", scene " + g.scene;
    for (std::size_t i = 0; i < g.time_pictures.size(); ++i) text += (i ? "," : ", pictures timed at ticks ") + std::to_string(g.time_pictures[i]);
    if (g.resume) text += ", resumes by itself";
    if (g.fill_memory) text += ", fills memory up to " + std::to_string(g.fill_memory) + " MiB";
    return text;
}

} // namespace engine::runtime
