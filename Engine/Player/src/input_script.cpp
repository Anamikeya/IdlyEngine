// The headless runner's --input files (Milestone 10, slice 1): text an assistant writes, read line by line, each
// mistake named with its line.
#include "input_checks.h"
#include "input_words.h"
#include <engine/player/headless.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>

namespace engine::player {

namespace {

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
std::string known_actions(const gameplay::InputBindings &bindings) {
    std::string text;
    std::vector<std::string_view> said;
    const auto add = [&](std::string_view name) {
        if (std::ranges::find(said, name) != said.end()) return;
        said.push_back(name);
        text += std::string(text.empty() ? "" : ", ") + std::string(name);
    };
    for (const auto &action : bindings.actions) add(action.name);
    for (const auto name : gameplay::action_names) add(name);
    return text + ", or the axes move_x and move_y with a value";
}
std::string known_axes(const gameplay::InputBindings &bindings) {
    std::string text;
    for (const auto &axis : bindings.axes) text += std::string(text.empty() ? "" : ", ") + axis.name;
    return text.empty() ? std::string("none: the game names no axes") : text;
}

} // namespace

Result<TickLine> parse_tick_line(std::string_view line) {
    const auto error = [](const std::string &what) { return fail(ErrorCode::ParseError, what); };
    const auto colon = line.find(':');
    const auto head = words(line.substr(0, std::min(colon, line.size())));
    if (colon == std::string_view::npos || head.size() != 2 || head[0] != "tick")
        return error("expected 'tick <n>: <hold|press|release|look|axis|touch|stick|tap|use|interact|expect> ...' or 'tick <first>-<last>: ...'");
    const auto dash = head[1].find('-');
    const auto first = whole_number(head[1].substr(0, dash));
    const auto last = dash == std::string_view::npos ? first : whole_number(head[1].substr(dash + 1));
    if (!first || !last) return error("'" + std::string(head[1]) + "' is not a tick or a range of ticks such as 30 or 30-90");
    if (*first == 0) return error("ticks count from 1, the first tick the game runs");
    if (*last < *first) return error("the range " + std::string(head[1]) + " ends before it starts");
    return TickLine{*first, *last, dash != std::string_view::npos, head[1], trim(line.substr(colon + 1))};
}

Result<InputScript> InputScript::parse(std::string_view text, std::uint64_t last_tick, std::shared_ptr<const gameplay::InputBindings> bindings,
                                       std::shared_ptr<const gameplay::TouchLayout> touch) {
    InputScript script;
    script.bindings_ = bindings ? std::move(bindings) : gameplay::effective_bindings({});
    const auto &names = *script.bindings_;
    if (!touch) {
        // The defaults are what a game with no input lines plays with, so it gets that game's layout.
        const bool defaults = names == gameplay::InputBindings::shooter_defaults();
        touch = std::make_shared<const gameplay::TouchLayout>(gameplay::effective_touch_layout({}, defaults ? gameplay::InputBindings{} : names));
    }
    script.touch_ = std::move(touch);
    const auto &layout = *script.touch_;
    std::uint64_t line_number = 0, previous = 0;
    // Notepad and PowerShell 5.1's -Encoding utf8 start a file with a byte order mark; it is not part of line 1.
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    while (!text.empty()) {
        const auto end = std::min(text.find('\n'), text.size());
        std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        ++line_number;
        const auto error = [&](const std::string &what) { return fail(ErrorCode::ParseError, "line " + std::to_string(line_number) + ": " + what); };
        line = trim(without_comment(line));
        if (line.empty()) continue;

        // tick <first>[-<last>]: <verb> <arguments>
        const auto statement = parse_tick_line(line);
        if (!statement) return error(statement.error().message);
        const std::uint64_t first = statement.value().first, last = statement.value().last;
        const bool range = statement.value().range;
        if (last > last_tick) return error("tick " + std::to_string(last) + " is after the last tick, " + std::to_string(last_tick) + " (--ticks)");
        if (first < previous) return error("tick " + std::to_string(first) + " comes after tick " + std::to_string(previous) + ": statements go in tick order");
        previous = first;

        auto body = words(statement.value().body);
        if (body.empty()) return error("nothing after 'tick " + std::string(statement.value().ticks) + ":'");
        if (body[0] == "interact") { // The press for the marked line of what can be done, or for the next line.
            const auto said = split_words(statement.value().body);
            if (!said) return error(said.error().message);
            const auto &w = said.value();
            const bool leave = body.size() == 2 && body[1] == "leave", line_of = !leave && w.size() == 2 && body[1].starts_with('"') && !w[1].text.empty();
            if (!leave && !line_of && (body.size() > 2 || (body.size() == 2 && body[1] != "next")))
                return error("interact stands alone, or with next, leave or an action in quotes: 'interact' does the marked line, 'interact next' marks another, 'interact \"sit\"' is a finger on that line's button and 'interact leave' one on the way out's");
            if (range) return error("interact takes one tick, not a range");
            if (leave || line_of) {
                script.lines_.emplace_back(first, gameplay::TouchedLine{0, leave ? std::string() : w[1].text});
                continue;
            }
            body = {"press", body.size() == 2 ? gameplay::interact_next_action : gameplay::interact_action};
        }
        const std::string_view verb = body[0];
        if (verb == "expect") {
            auto check = read_check(statement.value(), trim(statement.value().body.substr(verb.size())), last_tick);
            if (!check) return error(check.error().message);
            check.value().line = int(line_number);
            script.checks_.push_back(std::move(check.value()));
            continue;
        }
        if (verb == "use") {
            // use "<key>" <action> [as "<name>"]
            const auto said = split_words(statement.value().body);
            if (!said) return error(said.error().message);
            const auto &w = said.value();
            if ((w.size() != 3 && w.size() != 5) || w[1].text.empty() || w[2].text.empty() || (w.size() == 5 && (!w[3].is("as") || w[4].text.empty())))
                return error("use takes an object's key and one of its actions, and who does it if it is not the character that is played: 'use \"desk_drawer\" open' or 'use \"chair\" sit as \"Ann\"'");
            if (range) return error("use takes one tick, not a range");
            script.uses_.emplace_back(first, TickInput::Use{w[1].text, w[2].text, w.size() == 5 ? w[4].text : std::string(), int(line_number)});
            continue;
        }
        if (verb == "look") {
            const auto x = body.size() == 3 ? real_number(body[1]) : std::nullopt;
            const auto y = body.size() == 3 ? real_number(body[2]) : std::nullopt;
            if (!x || !y) return error("look takes two numbers, the mouse's movement across and down: 'look 2.5 0'");
            script.looks_.push_back({first, last, *x, *y});
            continue;
        }
        if (verb == "axis") {
            // axis <name> <value> [<name> <value>...]: the game's axes, as the game would read them.
            if (body.size() < 3 || body.size() % 2 == 0) return error("axis takes an axis and its value, any number of times: 'axis move_y 0.6'");
            for (std::size_t i = 1; i + 1 < body.size(); i += 2) {
                const auto index = names.axis_index(body[i]);
                if (!index) return error("there is no axis '" + std::string(body[i]) + "': " + known_axes(names));
                const auto value = real_number(body[i + 1]);
                if (!value || std::abs(*value) > 1000) return error("an axis's value is a number from -1000 to 1000 (sticks give -1 to 1): 'axis " + std::string(body[i]) + " 0.6'");
                // Without a range it lasts until the axis's next statement.
                for (auto &span : script.axes_)
                    if (span.axis == *index && span.last == no_limit && span.first < first) span.last = first - 1;
                std::erase_if(script.axes_, [&](const AxisSpan &span) { return span.axis == *index && span.first == first; });
                script.axes_.push_back({*index, first, range ? last : no_limit, *value});
            }
            continue;
        }
        if (verb == "touch") {
            // touch "<action>"...: the touch buttons of those actions, tapped on one tick or held over a range.
            if (body.size() < 2) return error("touch needs the action of a touch button: 'touch \"Jump\"'");
            for (std::size_t i = 1; i < body.size(); ++i) {
                std::string_view name = body[i];
                if (name.size() >= 2 && name.front() == '"' && name.back() == '"') name = name.substr(1, name.size() - 2);
                if (std::ranges::none_of(layout.buttons, [&](const gameplay::TouchButtonDef &b) { return b.action == name; })) {
                    std::string buttons;
                    for (const auto &b : layout.buttons) buttons += (buttons.empty() ? "" : ", ") + b.action;
                    return error("there is no touch button for '" + std::string(name) + "': the game's are " + (buttons.empty() ? std::string("none") : buttons));
                }
                script.touches_.push_back({std::string(name), first, last, !range});
            }
            continue;
        }
        if (verb == "tap") {
            // tap <right> <up>: a finger's tap on the open screen.
            const auto x = body.size() == 3 ? real_number(body[1]) : std::nullopt;
            const auto y = body.size() == 3 ? real_number(body[2]) : std::nullopt;
            if (!x || !y || std::abs(*x) > 10 || std::abs(*y) > 1)
                return error("tap takes a place in the picture, right and up of its middle in halves of its height: 'tap 0.1 -0.2'; up is -1 to 1");
            if (range) return error("tap takes one tick, not a range");
            script.taps_.emplace_back(first, gameplay::ScreenPoint{*x, *y});
            continue;
        }
        if (verb == "stick") {
            // stick move <x> <y>: the touch stick, until its next statement or over the range.
            if (!layout.stick) return error("the game's touch controls have no stick");
            const auto x = body.size() == 4 ? real_number(body[2]) : std::nullopt;
            const auto y = body.size() == 4 ? real_number(body[3]) : std::nullopt;
            if (body.size() != 4 || body[1] != "move" || !x || !y || std::abs(*x) > 1 || std::abs(*y) > 1)
                return error("stick takes the stick's name and where the thumb is, across (right) and forward, each -1 to 1: 'stick move 0 0.5'");
            for (auto &span : script.sticks_)
                if (span.last == no_limit && span.first < first) span.last = first - 1;
            std::erase_if(script.sticks_, [&](const StickSpan &span) { return span.first == first; });
            script.sticks_.push_back({first, range ? last : no_limit, float(*x), float(*y)});
            continue;
        }
        if (verb != "hold" && verb != "press" && verb != "release") return error("'" + std::string(verb) + "' is not hold, press, release or look, nor axis for the game's axes, nor touch, stick or tap for its touch controls, nor use, interact or expect");
        if (range && verb != "hold") return error(std::string(verb) + " takes one tick, not a range; hold takes a range");
        if (body.size() < 2) return error(std::string(verb) + " needs an action: " + known_actions(names));

        // The actions named, an axis giving the one its value points to. Each name is a group: releasing an axis
        // releases whichever of its two directions is held.
        std::vector<std::vector<std::string>> groups;
        for (std::size_t i = 1; i < body.size(); ++i) {
            const std::string_view name = body[i];
            if (name == "move_x" || name == "move_y") {
                const bool across = name == "move_x";
                const std::string plus(across ? "MoveRight" : "MoveForward"), minus(across ? "MoveLeft" : "MoveBack");
                if (verb == "release") {
                    groups.push_back({plus, minus});
                    continue;
                }
                const auto value = i + 1 < body.size() ? real_number(body[i + 1]) : std::nullopt;
                if (!value || *value < -1 || *value > 1) return error(std::string(name) + " needs a value from -1 to 1: '" + std::string(verb) + " " + std::string(name) + " 1.0'");
                ++i;
                if (*value >= 0.5) groups.push_back({plus});
                else if (*value <= -0.5) groups.push_back({minus});
                continue; // Nearer 0 than 0.5: nothing, as a stick in its dead zone.
            }
            if (!names.action_index(name) && !gameplay::action_named(name)) return error("there is no action '" + std::string(name) + "': " + known_actions(names));
            groups.push_back({std::string(name)});
        }

        for (std::size_t g = 0; g < groups.size(); ++g) {
            bool released = false;
            for (const auto &action : groups[g]) {
                if (verb == "press") {
                    script.presses_.push_back({action, first});
                    script.holds_.push_back({action, first, first});
                } else if (verb == "hold") {
                    script.holds_.push_back({action, first, range ? last : no_limit});
                } else { // release: ends the holds still going; one already over is left as it was.
                    for (auto &span : script.holds_)
                        if (span.action == action && span.first < first && span.last >= first) {
                            span.last = first - 1;
                            released = true;
                        }
                    // A hold that starts on this very tick is over before it began.
                    std::erase_if(script.holds_, [&](const Span &span) {
                        const bool now = span.action == action && span.first == first && span.last >= first;
                        released = released || now;
                        return now;
                    });
                }
            }
            if (verb == "release" && !released) {
                std::string name = groups[g].front();
                if (groups[g].size() > 1) name = groups[g].front() == "MoveRight" ? "move_x" : "move_y";
                return error(name + " is not held on tick " + std::to_string(first) + ", so it cannot be released");
            }
        }
    }
    return script;
}

std::optional<gameplay::ScreenTouch> InputScript::screen(std::uint64_t tick) const {
    if (!touch_) return std::nullopt;
    std::optional<gameplay::Point> stick;
    for (const auto &span : sticks_)
        if (span.first <= tick && tick <= span.last) stick = gameplay::Point{span.x, span.y};
    if (stick && stick->x == 0 && stick->y == 0) stick.reset(); // The thumb lifted.
    std::vector<std::string> on, taps;
    for (const auto &span : touches_)
        if (span.first <= tick && tick <= span.last) (span.tap ? taps : on).push_back(span.action);
    if (!stick && on.empty() && taps.empty()) return std::nullopt;
    return gameplay::screen_touch_for(*touch_, stick, on, taps);
}

bool InputScript::held(std::string_view action, std::uint64_t tick) const {
    return std::ranges::any_of(holds_, [&](const Span &s) { return s.action == action && s.first <= tick && tick <= s.last; });
}

TickInput InputScript::at(std::uint64_t tick) const {
    TickInput t;
    auto &in = t.input;
    for (const auto &[on, use] : uses_)
        if (on == tick) t.uses.push_back(use);
    for (const auto &[on, line] : lines_)
        if (on == tick) in.line = line;
    for (const auto &[on, tap] : taps_)
        if (on == tick) in.tap = tap;
    const auto pressed = [&](std::string_view action) {
        if (held(action, tick) && (tick <= 1 || !held(action, tick - 1))) return true;
        return std::ranges::any_of(presses_, [&](const auto &p) { return p.first == action && p.second == tick; });
    };
    for (std::size_t i = 0; i < gameplay::action_count; ++i) {
        const auto name = gameplay::action_names[i];
        in.held[i] = held(name, tick);
        in.pressed[i] = pressed(name);
    }
    if (!bindings_) return t; // Made empty, not parsed: nothing happens.
    const auto &names = *bindings_;
    in.names = bindings_;
    in.named_held.assign(names.actions.size(), 0);
    in.named_pressed.assign(names.actions.size(), 0);
    for (std::size_t i = 0; i < names.actions.size(); ++i) {
        in.named_held[i] = held(names.actions[i].name, tick) ? 1 : 0;
        in.named_pressed[i] = pressed(names.actions[i].name) ? 1 : 0;
    }
    in.axes.assign(names.axes.size(), 0.0f);
    for (const auto &span : axes_) // In order: a later statement wins.
        if (span.first <= tick && tick <= span.last && span.axis < in.axes.size()) in.axes[span.axis] = float(span.value);
    // The touch controls go through an InputMap as the phone's do: the tick before, then this one, so a button held on
    // is pressed only on its first tick. The stick's axes are the stick's while the thumb is on it.
    constexpr double tick_seconds = 1.0 / 60.0;
    if (const auto now = screen(tick)) {
        gameplay::InputMap map(names);
        if (tick > 1)
            if (const auto before = screen(tick - 1)) {
                map.set_screen_touch(*before);
                (void)map.take(tick_seconds);
            }
        map.set_screen_touch(*now);
        const auto touched = map.take(tick_seconds);
        for (std::size_t i = 0; i < names.actions.size() && i < touched.named_held.size(); ++i) {
            in.named_held[i] = std::uint8_t(in.named_held[i] | touched.named_held[i]);
            in.named_pressed[i] = std::uint8_t(in.named_pressed[i] | touched.named_pressed[i]);
        }
        for (const auto &[axis, value] : now->axes)
            if (const auto i = names.axis_index(axis); i && *i < touched.axes.size()) in.axes[*i] = touched.axes[*i];
    }
    in.fill_fixed();
    for (const auto &look : looks_)
        if (look.first <= tick && tick <= look.last) {
            t.look_x += look.x;
            t.look_y += look.y;
        }
    // A look axis turns as a stick held there would, over one fixed tick.
    if (const auto i = names.axis_index("look_x")) t.look_x += double(in.axes[*i]) * gameplay::InputMap::stick_look_speed * tick_seconds;
    if (const auto i = names.axis_index("look_y")) t.look_y += double(in.axes[*i]) * gameplay::InputMap::stick_look_speed * tick_seconds;
    in.look_x = t.look_x;
    in.look_y = t.look_y;
    return t;
}

} // namespace engine::player
