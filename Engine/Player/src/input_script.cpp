// The headless runner's --input files (Milestone 10, slice 1): text an assistant writes, read line by line, each
// mistake named with its line.
#include <engine/player/headless.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>

namespace engine::player {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}
std::vector<std::string_view> words(std::string_view s) {
    std::vector<std::string_view> out;
    while (!(s = trim(s)).empty()) {
        const auto end = std::min(s.find_first_of(" \t"), s.size());
        out.push_back(s.substr(0, end));
        s.remove_prefix(end);
    }
    return out;
}
std::optional<std::uint64_t> whole_number(std::string_view s) {
    std::uint64_t value = 0;
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (error != std::errc{} || end != s.data() + s.size()) return std::nullopt;
    return value;
}
std::optional<double> real_number(std::string_view s) {
    double value = 0;
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (error != std::errc{} || end != s.data() + s.size() || !std::isfinite(value)) return std::nullopt;
    return value;
}
std::string known_actions() {
    std::string text;
    for (const auto name : gameplay::action_names) text += std::string(text.empty() ? "" : ", ") + std::string(name);
    return text + ", or the axes move_x and move_y with a value";
}

} // namespace

Result<InputScript> InputScript::parse(std::string_view text, std::uint64_t last_tick) {
    InputScript script;
    std::uint64_t line_number = 0, previous = 0;
    // Notepad and PowerShell 5.1's -Encoding utf8 start a file with a byte order mark; it is not part of line 1.
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    while (!text.empty()) {
        const auto end = std::min(text.find('\n'), text.size());
        std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        ++line_number;
        const auto error = [&](const std::string &what) { return fail(ErrorCode::ParseError, "line " + std::to_string(line_number) + ": " + what); };
        if (const auto hash = line.find('#'); hash != std::string_view::npos) line = line.substr(0, hash);
        line = trim(line);
        if (line.empty()) continue;

        // tick <first>[-<last>]: <verb> <arguments>
        const auto colon = line.find(':');
        const auto head = words(line.substr(0, std::min(colon, line.size())));
        if (colon == std::string_view::npos || head.size() != 2 || head[0] != "tick")
            return error("expected 'tick <n>: <hold|press|release|look> ...' or 'tick <first>-<last>: ...'");
        const auto dash = head[1].find('-');
        const auto first = whole_number(head[1].substr(0, dash));
        const auto last = dash == std::string_view::npos ? first : whole_number(head[1].substr(dash + 1));
        if (!first || !last) return error("'" + std::string(head[1]) + "' is not a tick or a range of ticks such as 30 or 30-90");
        if (*first == 0) return error("ticks count from 1, the first tick the game runs");
        if (*last < *first) return error("the range " + std::string(head[1]) + " ends before it starts");
        if (*last > last_tick) return error("tick " + std::to_string(*last) + " is after the last tick, " + std::to_string(last_tick) + " (--ticks)");
        if (*first < previous) return error("tick " + std::to_string(*first) + " comes after tick " + std::to_string(previous) + ": statements go in tick order");
        previous = *first;
        const bool range = dash != std::string_view::npos;

        const auto body = words(line.substr(colon + 1));
        if (body.empty()) return error("nothing after 'tick " + std::string(head[1]) + ":'");
        const std::string_view verb = body[0];
        if (verb == "look") {
            const auto x = body.size() == 3 ? real_number(body[1]) : std::nullopt;
            const auto y = body.size() == 3 ? real_number(body[2]) : std::nullopt;
            if (!x || !y) return error("look takes two numbers, the mouse's movement across and down: 'look 2.5 0'");
            script.looks_.push_back({*first, *last, *x, *y});
            continue;
        }
        if (verb != "hold" && verb != "press" && verb != "release") return error("'" + std::string(verb) + "' is not hold, press, release or look");
        if (range && verb != "hold") return error(std::string(verb) + " takes one tick, not a range; hold takes a range");
        if (body.size() < 2) return error(std::string(verb) + " needs an action: " + known_actions());

        // The actions named, an axis giving the one its value points to. Each name is a group: releasing an axis
        // releases whichever of its two directions is held.
        std::vector<std::vector<gameplay::Action>> groups;
        for (std::size_t i = 1; i < body.size(); ++i) {
            const std::string_view name = body[i];
            if (name == "move_x" || name == "move_y") {
                const bool across = name == "move_x";
                if (verb == "release") {
                    groups.push_back({across ? gameplay::Action::MoveRight : gameplay::Action::MoveForward, across ? gameplay::Action::MoveLeft : gameplay::Action::MoveBack});
                    continue;
                }
                const auto value = i + 1 < body.size() ? real_number(body[i + 1]) : std::nullopt;
                if (!value || *value < -1 || *value > 1) return error(std::string(name) + " needs a value from -1 to 1: '" + std::string(verb) + " " + std::string(name) + " 1.0'");
                ++i;
                if (*value >= 0.5) groups.push_back({across ? gameplay::Action::MoveRight : gameplay::Action::MoveForward});
                else if (*value <= -0.5) groups.push_back({across ? gameplay::Action::MoveLeft : gameplay::Action::MoveBack});
                continue; // Nearer 0 than 0.5: nothing, as a stick in its dead zone.
            }
            const auto action = gameplay::action_named(name);
            if (!action) return error("there is no action '" + std::string(name) + "': " + known_actions());
            groups.push_back({*action});
        }

        for (std::size_t g = 0; g < groups.size(); ++g) {
            bool released = false;
            for (const auto action : groups[g]) {
                if (verb == "press") {
                    script.presses_.push_back({action, *first});
                    script.holds_.push_back({action, *first, *first});
                } else if (verb == "hold") {
                    script.holds_.push_back({action, *first, range ? *last : no_limit});
                } else { // release: ends the holds still going; one already over is left as it was.
                    for (auto &span : script.holds_)
                        if (span.action == action && span.first < *first && span.last >= *first) {
                            span.last = *first - 1;
                            released = true;
                        }
                    // A hold that starts on this very tick is over before it began.
                    std::erase_if(script.holds_, [&](const Span &span) {
                        const bool now = span.action == action && span.first == *first && span.last >= *first;
                        released = released || now;
                        return now;
                    });
                }
            }
            if (verb == "release" && !released) {
                std::string name(gameplay::to_string(groups[g].front()));
                if (groups[g].size() > 1) name = groups[g].front() == gameplay::Action::MoveRight ? "move_x" : "move_y";
                return error(name + " is not held on tick " + std::to_string(*first) + ", so it cannot be released");
            }
        }
    }
    return script;
}

bool InputScript::held(gameplay::Action action, std::uint64_t tick) const {
    return std::ranges::any_of(holds_, [&](const Span &s) { return s.action == action && s.first <= tick && tick <= s.last; });
}

TickInput InputScript::at(std::uint64_t tick) const {
    TickInput t;
    for (std::size_t i = 0; i < gameplay::action_count; ++i) {
        const auto action = static_cast<gameplay::Action>(i);
        t.input.held[i] = held(action, tick);
        t.input.pressed[i] = t.input.held[i] && (tick <= 1 || !held(action, tick - 1));
    }
    for (const auto &[action, when] : presses_)
        if (when == tick) t.input.pressed[std::size_t(action)] = true;
    for (const auto &look : looks_)
        if (look.first <= tick && tick <= look.last) {
            t.look_x += look.x;
            t.look_y += look.y;
        }
    return t;
}

} // namespace engine::player
