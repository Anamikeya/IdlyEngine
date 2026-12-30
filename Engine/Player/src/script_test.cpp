// Script tests (Milestone 14, slice T1; docs/SCRIPT_TESTS.md): reading the files, playing a test, and saying what came of it.
#include "input_words.h"
#include "input_checks.h"
#include <engine/player/run_logs.h>
#include <engine/player/script_test.h>
#include <engine/player/user_settings.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace engine::player {

namespace {

using remote::Json;
using What = TestCheck::What;
using How = TestComparison::How;
using Kind = TestProblem::Kind;

constexpr std::uint64_t max_test_file_bytes = 1 << 20, max_script_text_bytes = 16 << 20;
constexpr std::size_t max_error_problems = 10; // Script errors told one by one; the rest are counted.

template <class Number> std::optional<Number> number_in(std::string_view s) {
    Number value{};
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (error != std::errc{} || end != s.data() + s.size()) return std::nullopt;
    if constexpr (std::is_floating_point_v<Number>)
        if (!std::isfinite(value)) return std::nullopt;
    return value;
}

} // namespace

namespace {
char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }
// How many letters apart two names are, capitals not counted.
std::size_t distance(std::string_view a, std::string_view b) {
    std::vector<std::size_t> row(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) row[j] = j;
    for (std::size_t i = 0; i < a.size(); ++i) {
        std::size_t corner = std::exchange(row[0], i + 1);
        for (std::size_t j = 0; j < b.size(); ++j) {
            const std::size_t changed = corner + (lower(a[i]) == lower(b[j]) ? 0 : 1);
            corner = row[j + 1];
            row[j + 1] = std::min({changed, row[j] + 1, corner + 1});
        }
    }
    return row.back();
}
} // namespace
std::string did_you_mean(std::string_view name, const std::vector<std::string> &names) {
    if (name.size() > 200) return {};
    const std::string *best = nullptr;
    std::size_t least = std::max<std::size_t>(1, name.size() / 3) + 1;
    for (const auto &candidate : names) {
        if (candidate.size() > 200) continue;
        if (const auto d = distance(name, candidate); d < least) {
            least = d;
            best = &candidate;
        }
    }
    return best ? "; did you mean \"" + *best + "\"?" : std::string();
}
namespace {
std::string joined(const std::vector<std::string> &names) {
    std::string text;
    for (const auto &name : names) text += (text.empty() ? "" : ", ") + name;
    return text;
}

// ---- What a script's text says ----

// A Lua text as words, numbers left out: enough to tell a field's name from a word in a comment. The player holds no parser
// (engine_script_check must not be linked into it).
struct LuaWord {
    enum class Kind : std::uint8_t { Name, Text, Sign };
    Kind kind = Kind::Sign;
    std::string_view text; // Of a text, what stands between its quotes.
    bool sign(std::string_view s) const { return kind == Kind::Sign && text == s; }
};
std::vector<LuaWord> lua_words(std::string_view s) {
    std::vector<LuaWord> out;
    const auto letter = [](char c) { return c == '_' || (lower(c) >= 'a' && lower(c) <= 'z'); };
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    // What is between [==[ and ]==] at `i`, which goes behind it; nothing when no such bracket is there.
    const auto long_text = [&](std::size_t &i) -> std::optional<std::string_view> {
        std::size_t open = i + 1;
        while (open < s.size() && s[open] == '=') ++open;
        if (i >= s.size() || s[i] != '[' || open >= s.size() || s[open] != '[') return std::nullopt;
        const std::string close = "]" + std::string(open - i - 1, '=') + "]";
        const auto begin = open + 1, end = std::min(s.find(close, begin), s.size());
        i = std::min(end + close.size(), s.size());
        return s.substr(begin, end - begin);
    };
    for (std::size_t i = 0; i < s.size();) {
        const char c = s[i];
        const std::size_t begin = i;
        if (s.substr(i, 2) == "--") {
            i += 2;
            if (!long_text(i)) i = std::min(s.find('\n', i), s.size());
        } else if (letter(c)) {
            while (i < s.size() && (letter(s[i]) || digit(s[i]))) ++i;
            out.push_back({LuaWord::Kind::Name, s.substr(begin, i - begin)});
        } else if (digit(c)) {
            while (i < s.size() && (letter(s[i]) || digit(s[i]) || s[i] == '.')) ++i;
        } else if (c == '"' || c == '\'') {
            for (++i; i < s.size() && s[i] != c && s[i] != '\n'; ++i)
                if (s[i] == '\\') ++i;
            i = std::min(i, s.size());
            out.push_back({LuaWord::Kind::Text, s.substr(begin + 1, i - begin - 1)});
            if (i < s.size()) ++i;
        } else if (const auto text = long_text(i)) out.push_back({LuaWord::Kind::Text, *text});
        else {
            ++i;
            if (c == '.') while (i < s.size() && s[i] == '.') ++i;
            else if ((c == '=' || c == '~' || c == '<' || c == '>') && i < s.size() && s[i] == '=') ++i;
            if (!space(c) && c != '\n') out.push_back({LuaWord::Kind::Sign, s.substr(begin, i - begin)});
        }
    }
    return out;
}

// ---- Reading ----

Result<Json> read_value(const std::vector<Word> &words, std::size_t &i) {
    const auto wrong = [](const std::string &what) { return fail(ErrorCode::ParseError, what); };
    if (i >= words.size()) return wrong("a value is missing at the end");
    const auto &word = words[i];
    if (word.quoted) { ++i; return Json(word.text); }
    if (word.text == "yes" || word.text == "true") { ++i; return Json(true); }
    if (word.text == "no" || word.text == "false") { ++i; return Json(false); }
    if (word.text == "none" || word.text == "nil") { ++i; return Json(); }
    const char c = word.text.front();
    if ((c < '0' || c > '9') && c != '-' && c != '+' && c != '.') { ++i; return Json(word.text); } // A word: phase is won.
    std::vector<Json> numbers;
    for (; i < words.size() && !words[i].quoted && numbers.size() < 3; ++i) {
        const auto value = number_in<double>(words[i].text);
        if (!value && !numbers.empty() && !(words[i].text.front() >= '0' && words[i].text.front() <= '9') && words[i].text.front() != '-') break;
        if (!value) return wrong("'" + words[i].text + "' is not a number");
        numbers.emplace_back(*value);
    }
    if (numbers.size() == 2) return wrong("a place or a direction is three numbers, x y z, not two");
    return numbers.size() == 1 ? numbers[0] : Json::array(std::move(numbers));
}

Result<double> read_distance(const std::vector<Word> &words, std::size_t &i) {
    if (i >= words.size() || !words[i].is("within")) return fail(ErrorCode::ParseError, "'near' needs how near: within 0.5 m");
    ++i;
    const auto value = i < words.size() ? number_in<double>(words[i].text) : std::nullopt;
    if (!value || *value < 0) return fail(ErrorCode::ParseError, i < words.size() ? "'" + words[i].text + "' is not a distance: write within 0.5 m" : "'within' needs a distance: within 0.5 m");
    ++i;
    if (i < words.size() && words[i].is("m")) ++i;
    return *value;
}

constexpr std::string_view comparisons = "is, is not, above, below, at least, at most, near <value> within <distance>, or has \"text\"";

Result<TestComparison> read_comparison(const std::vector<Word> &words, std::size_t &i) {
    const auto wrong = [](const std::string &what) { return fail(ErrorCode::ParseError, what); };
    TestComparison c;
    if (i >= words.size()) return wrong("expected a comparison at the end: " + std::string(comparisons));
    const bool is = words[i].is("is");
    if (is) ++i;
    const auto next = [&](std::string_view word) { return i < words.size() && words[i].is(word); };
    if (is && i + 1 == words.size()) {} // One word is the value, whatever it is: spot is near.
    else if (is && next("not")) { c.how = How::IsNot; ++i; }
    else if (next("above")) { c.how = How::Above; ++i; }
    else if (next("below")) { c.how = How::Below; ++i; }
    else if (next("near")) { c.how = How::Near; ++i; }
    else if (next("has")) { c.how = How::Has; ++i; }
    else if (next("at") && i + 1 < words.size() && (words[i + 1].is("least") || words[i + 1].is("most"))) {
        c.how = words[i + 1].is("least") ? How::AtLeast : How::AtMost;
        i += 2;
    } else if (!is) return wrong("'" + words[i].text + "' is not a comparison: " + std::string(comparisons));
    const std::string written = i < words.size() ? words[i].text : std::string();
    auto value = read_value(words, i);
    if (!value) return value.error();
    c.value = std::move(value.value());
    if ((c.how == How::Above || c.how == How::Below || c.how == How::AtLeast || c.how == How::AtMost) && !c.value.is_number())
        return wrong("'" + written + "' is not a number");
    if (c.how == How::Has && !c.value.is_string()) return wrong("'has' needs a text in quotes");
    if (c.how == How::Near) {
        if (!c.value.is_number() && !c.value.is_array()) return wrong("'" + written + "' is not a number");
        auto within = read_distance(words, i);
        if (!within) return within.error();
        c.distance = within.value();
    }
    return c;
}

// What follows `expect`, without the time it has.
Result<void> read_condition(const std::vector<Word> &words, TestCheck &check) {
    const auto wrong = [](const std::string &what) { return fail(ErrorCode::ParseError, what); };
    std::size_t i = 0;
    const auto next = [&](std::string_view word) { return i < words.size() && words[i].is(word); };
    const auto end = [&]() -> Result<void> {
        if (i == words.size()) return {};
        return wrong("'" + words[i].text + "' is left over at the end; a text with spaces goes in quotes");
    };
    const auto compared = [&]() -> Result<void> {
        auto comparison = read_comparison(words, i);
        if (!comparison) return comparison.error();
        check.compare = std::move(comparison.value());
        return end();
    };
    if (words.empty()) return wrong("nothing after 'expect'");
    if (next("game")) {
        ++i;
        if (i >= words.size()) return wrong("'game' needs one of its values, such as: game score at least 100");
        check.what = What::Game;
        check.name = words[i++].text;
        return compared();
    }
    if (next("log")) {
        ++i;
        check.what = What::Log;
        if (!next("has")) return wrong("write: log has \"text\", or: log has no \"text\"");
        ++i;
        if (next("no")) { check.what = What::NotInLog; ++i; }
        if (i >= words.size() || !words[i].quoted || words[i].text.empty()) return wrong("the text to look for in the log goes in quotes");
        check.name = words[i++].text;
        return end();
    }
    const bool no = next("no");
    if (no || next("error")) {
        i += no;
        if (!next("error")) return wrong("write: error \"text\", or: no error");
        ++i;
        check.what = no ? What::NoScriptError : What::ScriptError;
        if (!no && i < words.size() && words[i].quoted) check.name = words[i++].text;
        return end();
    }
    if (next("object") || next("actor")) {
        const bool object = next("object");
        check.what = object ? What::Object : What::Actor;
        ++i;
        if (i < words.size() && words[i].quoted) check.entity = words[i++].text;
        if (object && check.entity.empty()) return wrong("'object' needs the object's key in quotes: object \"desk_drawer\" drawer is open");
        if (i >= words.size()) return wrong(object ? "'object' needs one of the object's states: object \"desk_drawer\" drawer is open"
                                                   : "'actor' needs posture, action, object, step, refused, hands_action, hands_object, hands_step, page, target, marked, way_out or a state of the character: actor posture is sitting");
        check.name = words[i++].text;
        return compared();
    }
    if (next("entity")) {
        ++i;
        const auto id = i < words.size() ? number_in<std::uint64_t>(words[i].text) : std::nullopt;
        if (!id || *id == 0) return wrong("'entity' needs an entity's id, a whole number: entity 24. Its name goes in quotes instead: \"Door\"");
        check.id = *id;
        ++i;
    } else if (words[0].quoted) {
        if (words[0].text.empty()) return wrong("an entity's name cannot be empty");
        check.entity = words[i++].text;
    } else
        return wrong("'" + words[0].text + "' is not something to look at: an entity's name in quotes, entity <id>, object, actor, game, log, error or no error" +
                     did_you_mean(words[0].text, {"entity", "object", "actor", "game", "log", "error", "no"}));

    constexpr const char *of_entity = "exists, is gone, near <place or \"entity\"> within <distance>, not near ..., x, y or z <comparison>, "
                                      "script <field> <comparison>, or animation <state, clip or parameter> <comparison>";
    if (next("is")) ++i; // "is gone", "is near".
    if (i >= words.size()) return wrong(std::string("what of the entity? ") + of_entity);
    if (next("exists")) { check.what = What::Exists; ++i; return end(); }
    if (next("gone")) { check.what = What::Gone; ++i; return end(); }
    if (next("not") && i + 1 < words.size() && words[i + 1].is("near")) { check.negated = true; ++i; }
    if (next("near")) {
        ++i;
        if (i < words.size() && words[i].quoted) {
            check.what = What::NearEntity;
            check.other = words[i++].text;
        } else {
            check.what = What::NearPlace;
            auto place = read_value(words, i);
            if (!place) return place.error();
            if (!place.value().is_array()) return wrong("'near' needs a place, x y z, or an entity's name in quotes");
            check.compare.value = std::move(place.value());
        }
        auto within = read_distance(words, i);
        if (!within) return within.error();
        check.compare.distance = within.value();
        return end();
    }
    if (next("x") || next("y") || next("z")) { check.what = What::Coordinate; check.name = words[i++].text; return compared(); }
    if (next("script") || next("animation")) {
        check.what = next("script") ? What::ScriptField : What::Animation;
        ++i;
        if (i >= words.size()) return wrong(check.what == What::ScriptField ? "'script' needs a field of the script's self: script opened is yes" : "'animation' needs state, clip or a parameter: animation state is idle");
        check.name = words[i++].text;
        return compared();
    }
    return wrong("'" + words[i].text + "' is not something of an entity: " + of_entity +
                 did_you_mean(words[i].text, {"exists", "gone", "near", "script", "animation"}));
}

} // namespace

// `tick 70: expect ... within 60 ticks`.
Result<TestCheck> read_check(const TickLine &when, std::string_view text, std::uint64_t last_tick) {
    const auto wrong = [](const std::string &what) { return fail(ErrorCode::ParseError, what); };
    auto split = split_words(text);
    if (!split) return split.error();
    auto &words = split.value();
    TestCheck check;
    check.first = when.first;
    check.last = when.last;
    check.every = when.range;
    const auto too_long = [&] {
        return wrong(last_tick == max_test_ticks ? "a test lasts at most " + std::to_string(max_test_ticks) + " ticks, ten minutes of play"
                                                 : "this is decided on tick " + std::to_string(check.last) + ", after the last tick, " + std::to_string(last_tick) + " (--ticks)");
    };
    if (check.last > last_tick) return too_long(); // Before anything is added to it.
    if (const auto n = words.size(); n >= 1 && (words[n - 1].is("ticks") || words[n - 1].is("tick"))) {
        const auto ticks = n >= 2 ? number_in<std::uint64_t>(words[n - 2].text) : std::nullopt;
        if (n < 3 || !words[n - 3].is("within") || !ticks) return wrong("a time at the end is written: within 60 ticks");
        if (when.range) return wrong("a check over a range of ticks must hold on every one of them; for one that may come true later give a single tick: tick " + std::to_string(when.first) + ": expect ... within " +
                                     std::to_string(when.last - when.first) + " ticks");
        check.last = when.first + std::min(*ticks, InputScript::no_limit - when.first);
        words.resize(n - 3);
        const auto cut = text.rfind("within");
        text = trim(text.substr(0, cut));
    }
    check.text = std::string(text);
    if (auto read = read_condition(words, check); !read) return read.error();
    if (check.last > last_tick) return too_long();
    return check;
}

std::uint64_t ScriptTest::length() const {
    std::uint64_t end = ticks;
    for (const auto &check : checks) end = std::max(end, check.last);
    return end;
}

std::string_view to_string(TestOutcome outcome) {
    switch (outcome) {
    case TestOutcome::Passed: return "passed";
    case TestOutcome::Failed: return "failed";
    case TestOutcome::Error: return "error";
    }
    return "unknown";
}

std::vector<ScriptTest> parse_script_tests(std::string file, std::string_view text) {
    std::vector<ScriptTest> tests;
    std::vector<std::pair<int, std::uint64_t>> inputs; // The current test's input statements: line and first tick.
    int number = 0;
    const auto start = [&](int line) -> ScriptTest & {
        auto &test = tests.emplace_back();
        test.file = file;
        test.line = line;
        inputs.clear();
        return test;
    };
    const auto finish = [&] {
        if (tests.empty() || tests.back().line == 0) return;
        auto &test = tests.back();
        const auto wrong = [&](int line, std::string what) { test.mistakes.push_back({Kind::Mistake, line, 0, {}, {}, std::move(what)}); };
        if (!test.input_file.empty() && !inputs.empty())
            wrong(inputs.front().first, "a test has its input either here or in the file its 'input' line names, not both");
        for (const auto &check : test.checks)
            if (test.ticks && check.last > test.ticks) wrong(check.line, "'ticks " + std::to_string(test.ticks) + "' ends the test before this check is decided, on tick " + std::to_string(check.last));
        if (test.length() == 0) {
            if (test.mistakes.empty()) wrong(test.line, "the test checks nothing: give it a line such as tick 60: expect \"Door\" exists, or ticks 600 to play so long without an error in a script");
        } else
            for (const auto &[line, first] : inputs)
                if (first > test.length() && test.mistakes.empty()) wrong(line, "this input comes after the test's end, tick " + std::to_string(test.length()) + ", so nothing would see it");
        std::ranges::stable_sort(test.mistakes, {}, &TestProblem::line);
    };
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3); // As in an input file.
    while (!text.empty()) {
        const auto end = std::min(text.find('\n'), text.size());
        const std::string_view whole = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        ++number;
        const auto line = trim(without_comment(whole));
        if (line.empty()) continue;
        const std::string_view first_word = line.substr(0, line.find_first_of(" \t:\""));
        auto split = split_words(line);
        const auto text_after = [&]() -> std::optional<std::string> {
            if (!split || split.value().size() != 2 || !split.value()[1].quoted || split.value()[1].text.empty()) return std::nullopt;
            return split.value()[1].text;
        };
        if (first_word == "test") {
            finish();
            auto &test = start(number);
            if (const auto name = text_after()) test.name = *name;
            else test.mistakes.push_back({Kind::Mistake, number, 0, {}, {}, split ? "a test's name goes in quotes: test \"The door opens\"" : split.error().message});
            continue;
        }
        if (tests.empty()) start(0);
        auto &test = tests.back();
        const auto wrong = [&](std::string what) { test.mistakes.push_back({Kind::Mistake, number, 0, {}, {}, std::move(what)}); };
        if (test.line == 0) { // Before the first `test` line: said once.
            if (test.mistakes.empty()) wrong("a file of tests starts with a line that names the first: test \"The door opens\"");
            continue;
        }
        if (first_word == "scene" || first_word == "input") {
            const bool scene = first_word == "scene";
            auto &named = scene ? test.scene : test.input_file;
            const auto name = text_after();
            if (!name) wrong(!split ? split.error().message : scene ? "a scene is named in quotes, from the project's folder: scene \"Scenes/level.scene\"" : "a file of input is named in quotes, from the project's folder: input \"Tests/walk.txt\"");
            else if (!named.empty()) wrong("the test has a second '" + std::string(first_word) + "' line");
            else {
                named = *name;
                (scene ? test.scene_line : test.input_line) = number;
            }
        } else if (first_word == "ticks") {
            const auto ticks = split && split.value().size() == 2 ? number_in<std::uint64_t>(split.value()[1].text) : std::nullopt;
            if (!ticks || *ticks == 0 || *ticks > max_test_ticks) wrong("'ticks' takes a whole number from 1 to " + std::to_string(max_test_ticks) + ": ticks 600");
            else test.ticks = *ticks;
        } else if (first_word == "tick") {
            const auto statement = parse_tick_line(line);
            if (!statement) { wrong(statement.error().message); continue; }
            const auto &when = statement.value();
            const auto verb = when.body.substr(0, when.body.find_first_of(" \t\""));
            if (verb == "expect") {
                auto check = read_check(when, trim(when.body.substr(verb.size())), max_test_ticks);
                if (!check) { wrong(check.error().message); continue; }
                check.value().line = number;
                test.checks.push_back(std::move(check.value()));
                continue;
            }
            const std::vector<std::string> verbs{"expect", "hold", "press", "release", "look", "axis", "touch", "stick", "tap", "use", "interact"};
            if (std::ranges::find(verbs, verb) == verbs.end()) {
                wrong("'" + std::string(verb) + "' is neither expect nor input (hold, press, release, look, axis, touch, stick, tap, use or interact)" + did_you_mean(verb, verbs));
                continue;
            }
            // On the line it has in the file, so that InputScript names that line.
            const auto have = std::ranges::count(test.input, '\n');
            test.input.append(std::size_t(number - 1 - have), '\n');
            test.input += whole;
            inputs.emplace_back(number, when.first);
        } else
            wrong("'" + std::string(first_word.empty() ? line : first_word) + "' is not how a line starts: test, scene, ticks, input or tick" + did_you_mean(first_word, {"test", "scene", "ticks", "input", "tick"}));
    }
    finish();
    if (tests.empty()) start(1).mistakes.push_back({Kind::Mistake, 1, 0, {}, {}, "there is no test in the file"});
    for (auto &test : tests)
        if (test.line == 0) test.line = test.mistakes.front().line;
    return tests;
}

Result<std::vector<ScriptTest>> find_script_tests(const std::filesystem::path &project, std::span<const std::string> only) {
    const auto root = assets::folder_content(project);
    if (!root) return fail(root.error().code, "The project " + path_text(project) + " cannot be opened: " + root.error().message);
    const auto files = root.value()->list();
    if (!files) return files.error();
    // Capitals do not matter in the folder's name and the extension, as they do not to Windows.
    const auto same = [](std::string_view a, std::string_view b) { return std::ranges::equal(a, b, {}, lower, lower); };
    std::vector<ScriptTest> all;
    for (const auto &file : files.value()) {
        const std::string_view path = file.path;
        if (path.size() <= script_tests_folder.size() + script_test_extension.size() || !same(path.substr(0, script_tests_folder.size()), script_tests_folder) ||
            !same(path.substr(path.size() - script_test_extension.size()), script_test_extension))
            continue;
        const auto bytes = root.value()->read(file.path, max_test_file_bytes);
        if (!bytes) {
            auto &test = all.emplace_back();
            test.file = file.path;
            test.line = 1;
            test.mistakes.push_back({Kind::NotRun, 1, 0, {}, {}, "the file cannot be read: " + bytes.error().message});
            continue;
        }
        for (auto &test : parse_script_tests(file.path, std::string_view(reinterpret_cast<const char *>(bytes.value().data()), bytes.value().size()))) all.push_back(std::move(test));
    }
    if (only.empty()) return all;
    std::vector<std::string> wanted(only.begin(), only.end());
    for (const auto &one : wanted) {
        std::string file = one;
        std::ranges::replace(file, '\\', '/');
        if (file.starts_with("./")) file.erase(0, 2);
        if (std::ranges::any_of(all, [&](const ScriptTest &test) { return test.file == file || test.name == one; })) continue;
        std::vector<std::string> names;
        for (const auto &test : all) {
            if (names.empty() || std::ranges::find(names, test.file) == names.end()) names.push_back(test.file);
            names.push_back(test.name);
        }
        return fail(ErrorCode::NotFound, "The project has no test file or test named \"" + one + "\"" +
                                             (all.empty() ? std::string(": it has no tests") : did_you_mean(one, names)));
    }
    std::erase_if(all, [&](const ScriptTest &test) {
        return std::ranges::none_of(wanted, [&](std::string one) {
            if (test.name == one) return true;
            std::ranges::replace(one, '\\', '/');
            return test.file == (one.starts_with("./") ? one.substr(2) : one);
        });
    });
    return all;
}

// ---- Playing ----

namespace {

std::string number_text(double value) {
    if (std::isnan(value)) return "not a number (nan)";
    if (std::isinf(value)) return value > 0 ? "infinity" : "minus infinity";
    if (value == std::trunc(value) && std::abs(value) < 1e15) return std::to_string(static_cast<long long>(value)); // Not 1e+09.
    const double rounded = std::round(value * 1e4) / 1e4;
    return remote::json_number(rounded == 0 ? 0.0 : rounded); // No "-0".
}
// Whole numbers are the same or they are not; others may differ by what adding up ticks or a 32 bit float rounds away.
bool same_number(double a, double b) { return a == b || ((a != std::trunc(a) || b != std::trunc(b)) && std::abs(a - b) <= 5e-6); }

// A script's value as checks compare it: an entity by its name, an asset by its package name.
Json to_json_value(const scripting::Value &value, const Scene &scene) {
    return std::visit(
        [&](const auto &x) -> Json {
            using T = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<T, scripting::Vector3>) return Json::array({x.x, x.y, x.z});
            else if constexpr (std::is_same_v<T, scripting::Color>) return Json::array({x.r, x.g, x.b, x.a});
            else if constexpr (std::is_same_v<T, scripting::EntityRef>) {
                const auto entity = scene.inspect(x.id);
                return entity ? Json(entity->name) : Json();
            } else if constexpr (std::is_same_v<T, scripting::AssetRef>) return x.name.empty() ? Json() : Json(x.name);
            else return Json(x);
        },
        value);
}

struct Verdict {
    bool met = false;
    std::string actual;  // What there was instead, as "it was 3".
    std::string mistake; // The check cannot be answered as things stand on this tick.
    bool cut = false;    // ...because the log was cut, which is no mistake in the test.
    std::string unknown; // The name of an entity that is not there.
    double metres = -1;  // How far away, of a `near`.
};

class Run {
public:
    Run(PlayerGame &game, const ScriptTest &test, TestResult &result, std::function<void(const std::string &)> message = {})
        : game_(game), test_(test), result_(result), states_(test.checks.size()), message_(std::move(message)) {}

    // After the game started, and after each tick.
    void after(std::uint64_t tick) {
        tick_ = tick;
        hear();
        names();
        game_state_.reset();
        for (std::size_t i = 0; i < test_.checks.size(); ++i) {
            const auto &check = test_.checks[i];
            auto &state = states_[i];
            if (state.decided || tick < check.first) continue;
            const auto verdict = look(check);
            if (!verdict.mistake.empty()) {
                // With ticks left it may still come right: a field that is `false` until it holds a number.
                if (check.every || tick == check.last) decide(state, {verdict.cut ? Kind::NotRun : Kind::Mistake, check.line, tick, {}, {}, verdict.mistake});
                continue;
            }
            if (verdict.metres >= 0 && (state.nearest < 0 || verdict.metres < state.nearest)) {
                state.nearest = verdict.metres;
                state.nearest_tick = tick;
            }
            if (verdict.met && (!check.every || tick == check.last)) state.decided = true;
            else if (!verdict.met && (check.every || tick == check.last)) {
                if (!verdict.unknown.empty() && !known(verdict.unknown)) {
                    decide(state, {Kind::Mistake, check.line, tick, {}, {},
                                   "there is no entity named \"" + verdict.unknown + "\", and no scene of the project has one" + did_you_mean(verdict.unknown, all_names())});
                    continue;
                }
                std::string actual = verdict.actual;
                if (check.last > check.first && !check.every && !check.negated && state.nearest >= 0 && verdict.metres - state.nearest > 1e-4)
                    actual += "; nearest " + number_text(state.nearest) + " m, on tick " + std::to_string(state.nearest_tick);
                std::string expected = check.text;
                if (check.last > check.first) expected += check.every ? " on every tick from " + std::to_string(check.first) + " to " + std::to_string(check.last)
                                                                      : " at some tick from " + std::to_string(check.first) + " to " + std::to_string(check.last);
                decide(state, {Kind::Check, check.line, tick, std::move(expected), std::move(actual), {}});
            }
        }
    }
    // The scripts' on_stop, as when a person quits.
    void stop(std::uint64_t tick) {
        tick_ = tick;
        game_.focus_lost();
        (void)game_.choose(Choice::Quit);
        hear();
        if (errors_ > max_error_problems)
            result_.problems.push_back({Kind::ScriptError, test_.line, tick_, {}, {}, std::to_string(errors_ - max_error_problems) + " more errors in scripts"});
    }
    // A check must not be passed over in silence, whatever the reason: it is said to be not run.
    void undecided() {
        for (std::size_t i = 0; i < states_.size(); ++i)
            if (!states_[i].decided) decide(states_[i], {Kind::NotRun, test_.checks[i].line, tick_, {}, {}, "the check was never decided: " + test_.checks[i].text});
    }
    bool decided() const {
        return std::ranges::all_of(states_, [](const State &s) { return s.decided; });
    }

private:
    struct State {
        bool decided = false;
        double nearest = -1;
        std::uint64_t nearest_tick = 0;
    };
    void decide(State &state, TestProblem problem) {
        state.decided = true;
        result_.problems.push_back(std::move(problem));
    }

    const runtime::PlaySession &run() const { return game_.run(); }
    const Scene &scene() const { return game_.run().scene(); }

    // What the game said since the last tick: its log, and the script errors no check expects.
    void hear() {
        for (auto &line : game_.take_messages()) {
            log_cut_ = log_cut_ || line == PlayerGame::output_cut;
            if (message_) message_(line);
            log_.push_back(std::move(line));
        }
        const auto &recent = game_.recent_script_errors();
        const auto fresh = std::min<std::uint64_t>(game_.script_errors() - heard_errors_, recent.size());
        heard_errors_ = game_.script_errors();
        for (std::size_t i = recent.size() - std::size_t(fresh); i < recent.size(); ++i) {
            const auto &error = recent[i];
            std::string text = script_error_line(error).substr(std::string_view("script_error=").size());
            if (!error.callback.empty()) text += " (in " + error.callback + (error.entity ? " of " + entity_text(error.entity) : std::string()) + ")";
            script_error(std::move(text));
        }
        // What the engine only logs, and a test must not pass over: the game goes on without the scene that was asked for.
        for (auto &refused : game_.take_refused_scenes()) script_error(std::move(refused));
        if (const auto &physics = run().physics_error(); !physics.empty() && !physics_said_) {
            physics_said_ = true;
            result_.problems.push_back({Kind::Physics, test_.line, tick_, {}, {}, "physics failed and the game stopped: " + physics});
        }
    }

    // One that an `expect error` waits for, up to its last tick, is no problem.
    void script_error(std::string text) {
        script_errors_.push_back(text);
        if (std::ranges::any_of(test_.checks, [&](const TestCheck &c) { return c.what == What::ScriptError && tick_ <= c.last && text.find(c.name) != std::string::npos; })) return;
        if (++errors_ <= max_error_problems) result_.problems.push_back({Kind::ScriptError, test_.line, tick_, {}, {}, std::move(text)});
    }

    // Which entities have which name, read again when the scene's entities changed.
    void names() {
        if (named_run_ == &run() && named_revision_ == scene().structure_revision()) return;
        if (named_run_ != &run()) told_.clear();
        named_run_ = &run();
        named_revision_ = scene().structure_revision();
        by_name_.clear();
        scene().for_each([&](const EntityView &e) {
            if (e.name().empty()) return;
            by_name_[e.name()].push_back(e.id());
            seen_.insert(e.name());
        });
        for (const auto &check : test_.checks)
            if (check.id && scene().contains(check.id)) seen_ids_.insert(check.id);
        scripts_that_cannot_load();
    }
    // An entity whose script is not there runs nothing, and the engine says nothing of it; one that does not compile is
    // among the script errors already.
    void scripts_that_cannot_load() {
        std::vector<std::pair<EntityId, AssetRef>> idle;
        const auto *scripts = run().scripts();
        scene().for_each([&](const EntityView &e) {
            const auto *script = e.get<ScriptComponent>();
            if (script && !script->script.empty() && !(scripts && scripts->runtime().has_instance(e.id())) && !told_.contains(e.id())) idle.emplace_back(e.id(), script->script);
        });
        if (idle.empty()) return;
        const auto loader = game_.content().script_loader();
        for (const auto &[id, script] : idle) {
            told_.insert(id);
            if (const auto source = loader(script_name(script)); !source) script_error(entity_text(id) + " cannot run its script, " + script.path + ": " + source.error().message);
        }
    }
    std::string script_name(const AssetRef &script) { return game_.content().script_names()(script); }
    std::vector<std::string> all_names() {
        std::set<std::string> all = project().names;
        all.insert(seen_.begin(), seen_.end());
        return {all.begin(), all.end()};
    }
    std::string entity_text(EntityId id) const {
        const auto record = scene().inspect(id);
        return record && !record->name.empty() ? "\"" + record->name + "\"" : "entity " + std::to_string(id);
    }

    // The entities in the project's scenes and its scripts' texts, read only when a name has to be looked up in them.
    struct Project {
        std::set<std::string> names;
        std::set<std::uint64_t> ids;
        std::map<std::string, std::string, std::less<>> scripts; // By package name: "/Game/Scripts/Gate".
    };
    const Project &project() {
        if (project_) return *project_;
        project_.emplace();
        const auto &root = *game_.files().root;
        const std::string assets = std::string(runtime::project_assets_folder) + "/";
        if (const auto files = root.list())
            for (const auto &file : files.value()) {
                if (file.path.ends_with(".scene")) {
                    if (const auto read = read_game_scene(root, file.path))
                        for (const auto &entity : read.value().entities) {
                            project_->names.insert(entity.name);
                            project_->ids.insert(entity.id);
                        }
                } else if (file.path.starts_with(assets) && file.path.ends_with(".lua")) {
                    const auto name = std::string(runtime::GameContent::game_mount) + "/" + file.path.substr(assets.size(), file.path.size() - assets.size() - 4);
                    if (const auto bytes = root.read(file.path, max_script_text_bytes)) project_->scripts.emplace(name, std::string(bytes.value().begin(), bytes.value().end()));
                }
            }
        return *project_;
    }
    // Whether an entity could have this name: one had it in this run, or has it in a scene. Scripts cannot give names: what they
    // spawn is a copy, with the name of what it was made from. The game's rules make one, the mark a shot leaves.
    bool known(const std::string &name) { return seen_.contains(name) || name == "Impact" || project().names.contains(name); }
    bool known(std::uint64_t id) { return seen_ids_.contains(id) || project().ids.contains(id); }

    // The names that a script and the modules it names give to fields: `.name`, `name =` in a table, and "name" for
    // self["name"]. Nothing when they cannot all be told: the script is not there, or works a field's name out.
    std::optional<std::set<std::string>> field_names(const std::string &script) {
        std::set<std::string> names;
        std::vector<std::string> open{script};
        std::set<std::string> done;
        while (!open.empty()) {
            const auto one = std::move(open.back());
            open.pop_back();
            if (!done.insert(one).second) continue;
            const auto text = project().scripts.find(one);
            if (text == project().scripts.end()) return std::nullopt;
            const auto words = lua_words(text->second);
            const auto sign = [&](std::size_t i, std::string_view s) { return i < words.size() && words[i].sign(s); };
            for (std::size_t i = 0; i < words.size(); ++i) {
                const std::string word(words[i].text);
                if (words[i].kind == LuaWord::Kind::Text) {
                    names.insert(word);
                    if (project().scripts.contains(word)) open.push_back(word);
                } else if (words[i].kind == LuaWord::Kind::Name) {
                    if (i && (sign(i - 1, ".") || (sign(i + 1, "=") && (sign(i - 1, "{") || sign(i - 1, ",") || sign(i - 1, ";"))))) names.insert(word);
                    if (word == "self" && sign(i + 1, "[") && !(i + 2 < words.size() && words[i + 2].kind == LuaWord::Kind::Text && sign(i + 3, "]"))) return std::nullopt;
                }
            }
        }
        return names;
    }
    // Whether another script gives something that is not its own `self` a field of this name: door.script.locked = true.
    bool set_from_outside(const std::string &field) {
        for (const auto &[name, text] : project().scripts) {
            if (text.find(field) == std::string::npos) continue;
            const auto words = lua_words(text);
            for (std::size_t i = 2; i + 1 < words.size(); ++i)
                if (words[i].kind == LuaWord::Kind::Name && words[i].text == field && words[i - 1].sign(".") && words[i + 1].sign("=") && words[i - 2].text != "self") return true;
        }
        return false;
    }
    // Why the script has no such field, now or later; empty when it could have.
    std::string no_field(EntityId id, const std::string &script, const std::string &field) {
        const auto names = field_names(script);
        if (!names || names->contains(field) || set_from_outside(field)) return {};
        std::vector<std::string> properties;
        if (const auto *scripts = run().scripts())
            for (const auto &property : scripts->runtime().properties(id)) properties.push_back(property.name);
        const auto hint = did_you_mean(field, {names->begin(), names->end()});
        std::string text = script + " has no '" + field + "'" + hint;
        if (!properties.empty()) text += std::string(hint.empty() ? "." : "") + " Its properties are " + joined(properties) + "; what else its functions keep in self can be read too";
        return text;
    }

    // A value as a person reads it; `exactly` when rounding would hide why it is not the one expected.
    std::string value_text(const Json &value, bool exactly = false) const {
        if (value.is_null()) return "none";
        if (value.is_bool()) return value.as_bool() ? "yes" : "no";
        if (value.is_string()) return "\"" + value.as_string() + "\"";
        if (value.is_number()) return exactly && std::isfinite(value.as_number()) ? remote::json_number(value.as_number()) : number_text(value.as_number());
        if (value.is_array()) {
            std::string text;
            for (const auto &item : value.items()) text += (text.empty() ? "" : " ") + value_text(item, exactly);
            return text;
        }
        return remote::to_json(value);
    }
    Verdict compare(const TestComparison &c, const Json &now) const {
        Verdict v;
        const auto wrong_kind = [&](const char *what) { v.mistake = "it is " + value_text(now) + ", which is not " + what; };
        const auto equal = [&] {
            if (c.value.is_number() && now.is_number()) return same_number(c.value.as_number(), now.as_number());
            if (c.value.is_array() && now.is_array()) return c.value.size() == now.size() && std::ranges::equal(c.value.items(), now.items(), [](const Json &a, const Json &b) { return a.is_number() && b.is_number() && same_number(a.as_number(), b.as_number()); });
            return c.value == now;
        };
        const double wanted = c.value.as_number(), is = now.as_number();
        switch (c.how) {
        case How::Is: v.met = equal(); break;
        case How::IsNot: v.met = !equal(); break;
        case How::Above:
        case How::Below:
        case How::AtLeast:
        case How::AtMost:
            if (now.is_null()) break;
            if (!now.is_number()) { wrong_kind("a number"); return v; }
            v.met = c.how == How::Above ? is > wanted : c.how == How::Below ? is < wanted : c.how == How::AtLeast ? is >= wanted : is <= wanted;
            break;
        case How::Near: {
            if (now.is_null()) break;
            if (c.value.is_number() ? !now.is_number() : !(now.is_array() && now.size() == c.value.size())) { wrong_kind(c.value.is_number() ? "a number" : "three numbers"); return v; }
            double square = 0;
            if (c.value.is_number()) square = (is - wanted) * (is - wanted);
            else
                for (std::size_t i = 0; i < now.size(); ++i) square += std::pow(now[i].as_number() - c.value[i].as_number(), 2);
            v.met = std::sqrt(square) <= c.distance;
            break;
        }
        case How::Has:
            if (now.is_null()) break;
            if (!now.is_string()) { wrong_kind("a text"); return v; }
            v.met = now.as_string().find(c.value.as_string()) != std::string::npos;
            break;
        }
        const auto text = value_text(now);
        v.actual = "it was " + (text == value_text(c.value) && c.how != How::IsNot ? value_text(now, true) : text);
        return v;
    }

    // The one entity a check is about; nothing with the verdict filled in when there is none, or more than one.
    std::optional<EntityId> one(const std::string &name, std::uint64_t id, Verdict &v) const {
        if (name.empty()) {
            if (scene().contains(id)) return id;
            v.actual = "there was no entity " + std::to_string(id);
            return std::nullopt;
        }
        const auto found = by_name_.find(name);
        if (found == by_name_.end()) {
            v.unknown = name;
            v.actual = "there was no entity named \"" + name + "\"" + (seen_.contains(name) ? " any more" : "");
            return std::nullopt;
        }
        if (found->second.size() > 1) {
            v.mistake = std::to_string(found->second.size()) + " entities are named \"" + name + "\" (ids ";
            for (std::size_t i = 0; i < std::min<std::size_t>(found->second.size(), 5); ++i) v.mistake += (i ? ", " : "") + std::to_string(found->second[i]);
            v.mistake += found->second.size() > 5 ? "...): name one by its id, as entity " : "): name one by its id, as entity ";
            v.mistake += std::to_string(found->second.front());
            return std::nullopt;
        }
        return found->second.front();
    }
    Json place(EntityId id) const {
        const auto world = scene().world_transform(id);
        return world ? Json::array({world->matrix[12], world->matrix[13], world->matrix[14]}) : Json();
    }

    Verdict look(const TestCheck &check) {
        Verdict v;
        switch (check.what) {
        case What::Exists:
        case What::Gone: {
            const auto found = by_name_.find(check.entity);
            const bool there = check.entity.empty() ? scene().contains(check.id) : found != by_name_.end();
            if (check.what == What::Exists) {
                if (there) v.met = true;
                else (void)one(check.entity, check.id, v);
            } else if (there) {
                const auto id = check.entity.empty() ? EntityId(check.id) : found->second.front();
                v.actual = "it was still there, at " + value_text(place(id));
            } else if (check.entity.empty()) {
                v.met = known(check.id);
                if (!v.met) v.mistake = "there was never an entity " + std::to_string(check.id) + ", and no scene of the project has one";
            } else if (known(check.entity)) v.met = true;
            else v.unknown = check.entity;
            return v;
        }
        case What::NearPlace:
        case What::NearEntity: {
            const auto id = one(check.entity, check.id, v);
            if (!id) return v;
            Json to = check.compare.value;
            if (check.what == What::NearEntity) {
                const auto other = one(check.other, 0, v);
                if (!other) return v;
                to = place(*other);
            }
            const Json at = place(*id);
            if (!at.is_array() || !to.is_array()) return v;
            double square = 0;
            for (std::size_t i = 0; i < 3; ++i) square += std::pow(at[i].as_number() - to[i].as_number(), 2);
            v.metres = std::sqrt(square);
            v.met = (v.metres <= check.compare.distance) != check.negated;
            v.actual = "it was " + number_text(v.metres) + " m away, at " + value_text(at);
            return v;
        }
        case What::Coordinate: {
            const auto id = one(check.entity, check.id, v);
            if (!id) return v;
            const Json at = place(*id);
            return at.is_array() ? compare(check.compare, at[check.name == "x" ? 0 : check.name == "y" ? 1 : 2]) : v;
        }
        case What::Object: return object_state(check);
        case What::Actor: return actor_state(check);
        case What::ScriptField: return script_field(check);
        case What::Animation: return animation(check);
        case What::Game: return game_value(check);
        case What::Log:
        case What::NotInLog: {
            const auto found = std::ranges::find_if(log_, [&](const std::string &line) { return line.find(check.name) != std::string::npos; });
            v.met = (found != log_.end()) == (check.what == What::Log);
            if (log_cut_ && found == log_.end()) {
                v.mistake = "it cannot be told whether the log had it: the scripts printed more than " + std::to_string(PlayerGame::max_output_lines) + " lines, and the rest is not kept";
                v.cut = true;
                return v;
            }
            if (check.what == What::NotInLog) {
                if (!v.met) v.actual = "the log had: " + *found;
            } else if (log_.empty()) v.actual = "the log was empty";
            else {
                v.actual = "no line of the log had it; the last of " + std::to_string(log_.size()) + ": ";
                for (std::size_t i = log_.size() > 3 ? log_.size() - 3 : 0; i < log_.size(); ++i) v.actual += (v.actual.ends_with(": ") ? "" : " | ") + log_[i];
            }
            return v;
        }
        case What::ScriptError:
            v.met = std::ranges::any_of(script_errors_, [&](const std::string &text) { return text.find(check.name) != std::string::npos; });
            v.actual = script_errors_.empty() ? "there was no error in a script" : "the last one was " + script_errors_.back();
            return v;
        case What::NoScriptError:
            v.met = script_errors_.empty();
            if (!v.met) v.actual = "there was " + script_errors_.front();
            return v;
        }
        return v;
    }

    Verdict script_field(const TestCheck &check) {
        Verdict v;
        const auto id = one(check.entity, check.id, v);
        if (!id) return v;
        const auto record = scene().inspect(*id);
        const auto *scripts = run().scripts();
        const auto script = scripts ? scripts->runtime().script_of(*id) : std::string();
        if (script.empty()) {
            if (!record || !record->components.script || record->components.script->script.empty()) v.mistake = entity_text(*id) + " has no script";
            else {
                v.mistake = no_field(*id, script_name(record->components.script->script), check.name);
                v.actual = "its script was not running";
            }
            return v;
        }
        const auto &runtime = scripts->runtime();
        const auto field = runtime.field_now(*id, check.name);
        Json now;
        if (field.value) now = to_json_value(*field.value, scene());
        else if (const std::string_view type = field.type; type != "nil") {
            v.mistake = "'" + check.name + "' of " + script + " is " + (type == "table" || type == "function" ? "a " + std::string(type) : "a value of a kind") +
                        " that a test cannot compare: keep a number, a text or true or false in a field for it";
            return v;
        } else if (v.mistake = no_field(*id, script, check.name); !v.mistake.empty()) return v;
        v = compare(check.compare, now);
        if (!v.met && !runtime.enabled(*id)) v.actual += "; the script had stopped after an error";
        return v;
    }

    // ---- Things and who uses them (Milestone 14) ----

    // A state's value is a word, which a test may read as yes, none or a number.
    static Json word_value(const std::string &word) {
        std::size_t i = 0;
        const auto value = read_value({{word, false}}, i);
        return value ? value.value() : Json(word);
    }
    Verdict compare_word(const TestCheck &check, const Json &now) const {
        auto wanted = check.compare;
        if (wanted.value.is_string() && wanted.how != How::Has) wanted.value = word_value(wanted.value.as_string());
        auto v = compare(wanted, now);
        return v;
    }
    // A state of an object or a character, with what is wrong with asking for it.
    Verdict state_value(const TestCheck &check, EntityId id, const std::string &whose, std::vector<std::string> names = {}) const {
        Verdict v;
        const auto &things = *run().interactions();
        const auto data = things.data(id);
        const auto *state = data ? data->state(check.name) : nullptr;
        if (!state) {
            if (data)
                for (const auto &one : data->states) names.push_back(one.name);
            v.mistake = whose + " has no '" + check.name + "'" + (names.empty() ? ": it has no states" : ": it has " + joined(names) + did_you_mean(check.name, names));
            return v;
        }
        const bool equality = check.compare.how == How::Is || check.compare.how == How::IsNot;
        const Json wanted = check.compare.value.is_string() ? word_value(check.compare.value.as_string()) : check.compare.value;
        if (equality && std::ranges::none_of(state->values, [&](const std::string &one) { return word_value(one) == wanted; })) {
            v.mistake = "'" + check.name + "' of " + whose + " is never " + value_text(check.compare.value) + ": its values are " + joined(state->values) +
                        (check.compare.value.is_string() ? did_you_mean(check.compare.value.as_string(), state->values) : std::string());
            return v;
        }
        return compare_word(check, word_value(things.state(id, check.name).value_or("")));
    }
    // Why the last thing somebody was to do did not happen, which is often why a check fails.
    std::string refused_text(EntityId actor) const {
        const auto last = run().interactions()->actor(actor).last;
        return last ? std::string() : std::string("; the last thing it was to do did not happen: ") + gameplay::to_string(last.refusal) + ", \"" + last.text + "\"";
    }
    bool things_to_use(Verdict &v) const {
        if (!run().interactions()) v.mistake = "the scene has nothing that can be used: no entity has an Interact component";
        return run().interactions() != nullptr;
    }
    Verdict object_state(const TestCheck &check) {
        Verdict v;
        if (!things_to_use(v)) return v;
        const auto &things = *run().interactions();
        const EntityId id = things.find(check.entity);
        if (!id) {
            v.mistake = no_object(*run().interactions(), scene(), check.entity);
            return v;
        }
        const auto key_of = [&](EntityId other) {
            const auto view = scene().view(other);
            const auto *interact = view ? view->get<InteractComponent>() : nullptr;
            return interact ? interact->key : std::string();
        };
        const auto data = things.data(id);
        const bool can_be_held = data && data->carry(assets::ObjectCarry::Where::Hand);
        const std::string whose = "the object \"" + check.entity + "\"";
        if (can_be_held && check.name == "held") v = compare_word(check, Json(things.held(id).has_value()));
        else if (can_be_held && check.name == "place") { // Of the object it lies on or in: "drawer inside".
            const auto in = things.lies_in(id);
            v = compare_word(check, in && !in->place.empty() ? Json(key_of(in->object) + " " + in->place) : Json());
        } else v = state_value(check, id, whose, can_be_held ? std::vector<std::string>{"held", "place"} : std::vector<std::string>{});
        if (v.mistake.empty() && !v.met && run().game()) v.actual += refused_text(run().game()->controlled());
        return v;
    }
    Verdict actor_state(const TestCheck &check) {
        Verdict v;
        if (!things_to_use(v)) return v;
        std::optional<EntityId> id;
        if (!check.entity.empty()) id = one(check.entity, 0, v);
        else if (const auto *g = run().game(); g && g->controlled()) id = g->controlled();
        else v.mistake = "nobody is played here: name the character, as actor \"Ann\" posture is sitting";
        if (!id) return v;
        const auto now = run().interactions()->actor(*id);
        const auto text = [](const std::string &s) { return s.empty() ? Json() : Json(s); };
        const auto in_hand = [&](EntityId thing) {
            const auto view = thing ? scene().view(thing) : std::nullopt;
            const auto *interact = view ? view->get<InteractComponent>() : nullptr;
            return !thing ? Json() : Json(interact && !interact->key.empty() ? interact->key : scene().inspect(thing)->name);
        };
        const auto step = [](const gameplay::InteractionActivity &a) { return a.object ? Json(gameplay::to_string(a.step)) : Json(); };
        // What the list on the screen has: the played character's alone.
        if (check.name == "target" || check.name == "marked" || check.name == "way_out") {
            const auto *chooser = run().chooser();
            if (!chooser || run().game()->controlled() != *id) {
                v.mistake = "only the character that is played has a " + check.name + ", and " + entity_text(*id) + " is not";
                return v;
            }
            const auto &offer = chooser->offer();
            const auto line = std::ranges::find(offer.lines, true, &gameplay::InteractionLine::marked);
            return compare_word(check, check.name == "target" ? text(offer.target && offer.key.empty() ? scene().inspect(offer.target)->name : offer.key)
                                       : check.name == "marked" ? (line != offer.lines.end() ? text(line->action) : Json()) : text(offer.way_out));
        }
        const auto page = run().interactions()->reading(*id);
        const std::map<std::string, Json> fields{{"page", page ? Json(std::int64_t(page->number)) : Json()}, {"posture", now.posture}, {"action", text(now.body.action)}, {"object", text(now.body.key)}, {"step", step(now.body)},
                                                 {"hands_action", text(now.hands.action)}, {"hands_object", text(now.hands.key)}, {"hands_step", step(now.hands)},
                                                 {"left_hand", in_hand(now.holding[0])}, {"right_hand", in_hand(now.holding[1])},
                                                 {"refused", now.last ? Json() : Json(gameplay::to_string(now.last.refusal))}};
        if (const auto field = fields.find(check.name); field != fields.end()) v = compare_word(check, field->second);
        else {
            std::vector<std::string> names{"target", "marked", "way_out"};
            for (const auto &[name, value] : fields) names.push_back(name);
            v = state_value(check, *id, entity_text(*id), std::move(names));
        }
        if (v.mistake.empty() && !v.met && check.name != "refused") v.actual += refused_text(*id);
        return v;
    }

    Verdict animation(const TestCheck &check) {
        Verdict v;
        const auto id = one(check.entity, check.id, v);
        if (!id) return v;
        const auto status = run().animation().status(*id);
        if (!status) {
            const auto record = scene().inspect(*id);
            if (!record || !record->components.animator) v.mistake = entity_text(*id) + " has no Animator";
            else v.actual = "its Animator showed no clip";
            return v;
        }
        if (check.name == "clip") return compare(check.compare, status->clip);
        if (check.name == "state") {
            if (status->graph) return compare(check.compare, status->state);
            v.mistake = entity_text(*id) + " has no animation graph, so no state: check its animation clip";
            return v;
        }
        std::vector<std::string> names{"state", "clip"};
        for (const auto &p : status->params) {
            if (p.name == check.name) return compare(check.compare, p.type == assets::AnimParamType::Float ? Json(double(p.value)) : Json(p.value != 0));
            names.push_back(p.name);
        }
        v.mistake = "the animation of " + entity_text(*id) + " has no '" + check.name + "': " + joined(names) + did_you_mean(check.name, names);
        return v;
    }

    // Any value of the state JSON's "game", with a dot into its objects: counters.footsteps.
    Verdict game_value(const TestCheck &check) {
        Verdict v;
        if (!game_state_) {
            remote::JsonWriter w;
            write_game_state(w, run());
            auto read = remote::parse_json(w.text());
            game_state_ = read ? std::move(read.value()) : Json();
        }
        if (game_state_->is_null()) {
            v.mistake = "the scene has no built-in game (no player, character or game rules), so 'game' has no values";
            return v;
        }
        const Json *now = &*game_state_;
        for (std::string_view rest = check.name; !rest.empty() && !now->is_null();) {
            const auto dot = std::min(rest.find('.'), rest.size());
            const Json *inner = now->find(rest.substr(0, dot));
            if (!inner) {
                std::vector<std::string> names;
                for (std::size_t i = 0; i < game_state_->size(); ++i) {
                    names.push_back(game_state_->key(i));
                    for (const auto &key : (*game_state_)[i].keys()) names.push_back(game_state_->key(i) + "." + key);
                }
                v.mistake = "'game' has no '" + check.name + "'" + did_you_mean(check.name, names) + "; it has " + joined(names);
                return v;
            }
            now = inner;
            rest.remove_prefix(std::min(dot + 1, rest.size()));
        }
        return compare(check.compare, *now);
    }

    PlayerGame &game_;
    const ScriptTest &test_;
    TestResult &result_;
    std::vector<State> states_;
    std::function<void(const std::string &)> message_;
    std::uint64_t tick_ = 0, heard_errors_ = 0;
    std::size_t errors_ = 0; // Not expected.
    bool physics_said_ = false, log_cut_ = false;
    std::vector<std::string> log_, script_errors_;
    const runtime::PlaySession *named_run_ = nullptr;
    std::uint64_t named_revision_ = 0;
    std::map<std::string, std::vector<EntityId>> by_name_;
    std::set<std::string> seen_;
    std::optional<Json> game_state_;
    std::set<std::uint64_t> seen_ids_;
    std::set<EntityId> told_; // Their script cannot load, or is only waiting to.
    std::optional<Project> project_;
};

void play_test(const std::filesystem::path &project, const ScriptTest &test, TestResult &result, const std::function<bool()> &give_up) {
    const auto problem = [&](Kind kind, int line, std::string message) { result.problems.push_back({kind, line, 0, {}, {}, std::move(message)}); };
    result.problems = test.mistakes;
    auto files = open_game_folder(project);
    if (!files) return problem(Kind::NotRun, test.line, files.error().message);
    auto &settings = files.value().settings;
    if (!test.scene.empty()) {
        settings.start_scene = test.scene;
        if (const auto scene = read_game_scene(*files.value().root, test.scene); !scene)
            problem(scene.error().code == ErrorCode::NotFound ? Kind::Mistake : Kind::NotRun, test.scene_line,
                    scene.error().code == ErrorCode::NotFound ? "The scene " + test.scene + " cannot be read: there is no such file in the project" : scene.error().message);
    }
    std::string text = test.input;
    if (!test.input_file.empty()) {
        const auto bytes = files.value().root->read(test.input_file, max_test_file_bytes);
        if (bytes) text.assign(bytes.value().begin(), bytes.value().end());
        else problem(Kind::Mistake, test.input_line, "the input file " + test.input_file + " cannot be read: " + (bytes.error().code == ErrorCode::NotFound ? std::string("there is no such file in the project") : bytes.error().message));
    }
    auto input = InputScript::parse(text, InputScript::no_limit, gameplay::effective_bindings(settings.input),
                                    std::make_shared<const gameplay::TouchLayout>(gameplay::effective_touch_layout(settings.touch, settings.input)));
    if (input && !input.value().checks().empty())
        problem(Kind::Mistake, test.input_line, test.input_file + ": line " + std::to_string(input.value().checks().front().line) + ": a test has its expect lines itself, not in the input file it names");
    if (!input) {
        // "line 7: ...": of this file, or of the input file.
        std::string_view said = input.error().message;
        int line = test.input_line;
        if (line) problem(Kind::Mistake, line, test.input_file + ": " + std::string(said));
        else {
            const auto colon = said.find(": ");
            line = number_in<int>(said.substr(5, colon - 5)).value_or(test.line);
            problem(Kind::Mistake, line, std::string(said.substr(colon + 2)));
        }
    }
    if (!result.problems.empty()) {
        std::ranges::stable_sort(result.problems, {}, &TestProblem::line);
        return;
    }

    auto opened = PlayerGame::open(std::move(files.value()));
    if (!opened) return problem(Kind::NotRun, test.line, opened.error().message);
    auto &game = *opened.value();
    if (const auto begun = begin_headless(game); !begun) return problem(Kind::NotRun, test.line, begun.error().message);
    Run run(game, test, result);
    run.after(0);
    const auto length = test.length();
    bool ended = true;
    for (std::uint64_t tick = 1; tick <= length && (tick <= test.ticks || !run.decided()); ++tick) {
        if (give_up && tick % 30 == 0 && give_up()) {
            result.problems.push_back({Kind::NotRun, test.line, tick, {}, {}, "it was given up after " + std::to_string(tick - 1) + " of its " + std::to_string(length) + " ticks, as it took too long here"});
            ended = false;
            break;
        }
        const auto given = input.value().at(tick);
        if (const auto used = headless_use(game, given); !used) {
            // "line 7: ...", as from InputScript.
            const auto colon = used.error().message.find(": ");
            const int line = number_in<int>(std::string_view(used.error().message).substr(5, colon - 5)).value_or(test.line);
            if (test.input_line) result.problems.push_back({Kind::Mistake, test.input_line, tick, {}, {}, test.input_file + ": " + used.error().message});
            else result.problems.push_back({Kind::Mistake, line, tick, {}, {}, used.error().message.substr(colon + 2)});
            ended = false;
            break;
        }
        (void)headless_tick(game, given);
        result.ticks = tick;
        run.after(tick);
        if (!game.run().physics_error().empty()) { // The run stands still from here, and the test has failed.
            ended = false;
            break;
        }
    }
    if (ended) run.undecided();
    run.stop(result.ticks);
}

// Without the project's folder on this PC: a file goes by its path in the project, so results are the same in another folder.
void without_folder(const std::filesystem::path &project, TestResult &result) {
    std::error_code ec;
    std::set<std::string, std::greater<>> folders; // The longer first of two that begin alike.
    for (const auto &path : {std::filesystem::weakly_canonical(project, ec), std::filesystem::absolute(project, ec)}) {
        std::string text = path_text(path);
        while (text.ends_with('/') || text.ends_with('\\')) text.pop_back();
        if (text.size() < 3) continue; // A whole drive.
        for (const char slash : {'/', '\\'}) {
            std::ranges::replace_if(text, [](char c) { return c == '/' || c == '\\'; }, slash);
            folders.insert(text);
        }
    }
    const auto cut = [&](std::string &text) {
        for (const auto &folder : folders)
            for (auto at = text.find(folder); at != std::string::npos; at = text.find(folder, at)) {
                const auto end = at + folder.size();
                const bool inside = end < text.size() && (text[end] == '/' || text[end] == '\\');
                if (end < text.size() && (text[end] == '-' || text[end] == '_' || (text[end] >= '0' && text[end] <= '9') || (lower(text[end]) >= 'a' && lower(text[end]) <= 'z'))) {
                    ++at; // Another folder, whose name only begins like this one's.
                    continue;
                }
                text.replace(at, folder.size() + inside, inside ? "" : "the project's folder");
                at += inside ? 0 : 1;
            }
    };
    for (auto &problem : result.problems)
        for (auto *text : {&problem.actual, &problem.message}) cut(*text);
}

} // namespace

TestResult run_script_test(const std::filesystem::path &project, const ScriptTest &test, const std::function<bool()> &give_up) {
    TestResult result;
    result.file = test.file;
    result.line = test.line;
    result.name = test.name;
    try {
        play_test(project, test, result, give_up);
    } catch (const std::exception &error) {
        result.problems.push_back({Kind::NotRun, test.line, result.ticks, {}, {}, std::string("the engine failed: ") + error.what()});
    }
    without_folder(project, result);
    const auto spoils = [](const TestProblem &p) { return p.kind == Kind::Mistake || p.kind == Kind::NotRun; };
    result.outcome = result.problems.empty() ? TestOutcome::Passed : std::ranges::any_of(result.problems, spoils) ? TestOutcome::Error : TestOutcome::Failed;
    return result;
}

// ---- The checks of a headless run's input ----

struct InputChecks::Impl {
    ScriptTest test;
    TestResult result;
    std::size_t told = 0;
    std::optional<Run> run;

    // The game's own errors end no headless run: they are among what it says. A check does.
    std::string failed() {
        for (; told < result.problems.size(); ++told) {
            const auto &p = result.problems[told];
            if (p.kind != Kind::Check && p.kind != Kind::Mistake && p.kind != Kind::NotRun) continue;
            return "line " + std::to_string(p.line) + ": " + (p.tick ? "tick " + std::to_string(p.tick) + ": " : std::string()) +
                   (p.kind == Kind::Check ? "expected " + p.expected + "; " + p.actual : p.message);
        }
        return {};
    }
};

InputChecks::InputChecks(PlayerGame &game, const std::vector<TestCheck> &checks, std::function<void(const std::string &)> message) : impl_(std::make_unique<Impl>()) {
    impl_->test.checks = checks;
    impl_->run.emplace(game, impl_->test, impl_->result, std::move(message));
}
InputChecks::~InputChecks() = default;
std::string InputChecks::after(std::uint64_t tick) {
    impl_->run->after(tick);
    return impl_->failed();
}
std::string InputChecks::undecided() {
    impl_->run->undecided();
    return impl_->failed();
}

// ---- Saying it ----

std::string problem_text(const TestResult &result, const TestProblem &problem) {
    std::string text = result.file + ":" + std::to_string(problem.line) + ": ";
    if (problem.tick && problem.kind != Kind::Mistake) text += "tick " + std::to_string(problem.tick) + ": ";
    switch (problem.kind) {
    case Kind::Mistake: return text + "mistake in the test: " + problem.message;
    case Kind::NotRun: return text + "not run: " + problem.message;
    case Kind::Check: return text + "expected " + problem.expected + "; " + problem.actual;
    case Kind::ScriptError: return text + "error in a script: " + problem.message;
    case Kind::Physics: return text + problem.message;
    }
    return text;
}

std::string result_text(const TestResult &result) {
    std::string text = result.outcome == TestOutcome::Passed ? "passed  " : result.outcome == TestOutcome::Failed ? "FAILED  " : "ERROR   ";
    text += result.file;
    if (!result.name.empty()) text += "  \"" + result.name + "\"";
    if (result.outcome == TestOutcome::Passed) text += "  (" + std::to_string(result.ticks) + (result.ticks == 1 ? " tick)" : " ticks)");
    for (const auto &problem : result.problems) text += "\n    " + problem_text(result, problem);
    return text;
}

void TestCounts::add(const TestResult &result) { ++(result.outcome == TestOutcome::Passed ? passed : result.outcome == TestOutcome::Failed ? failed : errors); }

std::string TestCounts::text() const {
    const auto all = passed + failed + errors;
    std::string text = std::to_string(all) + (all == 1 ? " test: " : " tests: ") + std::to_string(passed) + " passed, " + std::to_string(failed) + " failed";
    if (errors) text += ", " + std::to_string(errors) + " with an error (a mistake in the test, or it could not be run)";
    return text;
}

Json result_json(const TestResult &result) {
    Json out = Json::object({{"file", result.file}, {"line", result.line}, {"name", result.name}, {"outcome", to_string(result.outcome)}, {"ticks", result.ticks}});
    if (result.problems.empty()) return out;
    Json problems = Json::array();
    for (const auto &p : result.problems) {
        constexpr const char *kinds[] = {"mistake", "not_run", "check", "script_error", "physics"};
        Json one = Json::object({{"kind", kinds[std::size_t(p.kind)]}, {"line", p.line}, {"tick", p.tick}});
        if (p.kind == Kind::Check) one.set("expected", p.expected).set("actual", p.actual);
        else one.set("message", p.message);
        problems.push(std::move(one));
    }
    out.set("problems", std::move(problems));
    return out;
}

Json results_json(std::span<const TestResult> results) {
    TestCounts counts;
    Json tests = Json::array();
    for (const auto &result : results) {
        counts.add(result);
        tests.push(result_json(result));
    }
    return Json::object({{"passed", std::uint64_t(counts.passed)}, {"failed", std::uint64_t(counts.failed)}, {"errors", std::uint64_t(counts.errors)}, {"tests", std::move(tests)}});
}

} // namespace engine::player
