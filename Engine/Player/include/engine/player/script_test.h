#pragma once
// Script tests (Milestone 14, slice T1; docs/SCRIPT_TESTS.md): text files of the project, Tests/**/*.test, that start a scene,
// give it input and say what must then be true. They are played by the headless runner (headless.h) from the project's
// files as saved, each in a game of its own: the same files give the same results. `engine_player --test` runs them, and
// the editor's MCP tool tests_run. What a person writes:
//
//   test "E at the button opens the gate"
//   scene "Tests/gate.scene"                              the project's start scene when not given
//   tick 1-60: hold MoveForward                           input, as in an --input file
//   tick 70: press Interact
//   tick 70: expect "Gate" script opened is yes           after that tick
//   tick 70: expect "Gate" near 0 1.5 -2 within 0.1 m within 120 ticks
#include <engine/core/Result.hpp>
#include <engine/player/headless.h>
#include <engine/player/player_game.h>
#include <engine/remote/json.h>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace engine::player {

inline constexpr std::string_view script_tests_folder = "Tests/", script_test_extension = ".test";
// The longest test, ten minutes of play.
inline constexpr std::uint64_t max_test_ticks = 36'000;

// How a value is compared with what the test says.
struct TestComparison {
    enum class How : std::uint8_t { Is, IsNot, Above, Below, AtLeast, AtMost, Near, Has };
    How how = How::Is;
    remote::Json value;  // A number, a text, a bool, null for "none", or three numbers.
    double distance = 0; // Near: within this.
};

// One `expect` line.
struct TestCheck {
    enum class What : std::uint8_t { Exists, Gone, NearPlace, NearEntity, Coordinate, ScriptField, Animation, Game, Log, NotInLog, ScriptError, NoScriptError };
    What what = What::Exists;
    int line = 0;
    // First looked at after tick `first`. Every: it must hold after each tick to `last`. Otherwise it must have held
    // after one of them.
    std::uint64_t first = 0, last = 0;
    bool every = false;
    std::string entity;       // The entity's name, or...
    std::uint64_t id = 0;     // ...its id (`entity 24`).
    std::string other;        // NearEntity: the other's name.
    std::string name;         // The script's field, the animation's value, the game's value, the coordinate, or the text looked for.
    bool negated = false;     // `not near`.
    TestComparison compare;
    std::string text;         // What is expected, as the test says it.
};

// What went wrong in a test.
struct TestProblem {
    // Mistake: in the test itself, which then says nothing about the game. NotRun: the test could not be played to its end, or a
    // check not answered. ScriptError: also a script that is not there, and a scene a script loads that is not.
    enum class Kind : std::uint8_t { Mistake, NotRun, Check, ScriptError, Physics };
    Kind kind = Kind::Check;
    int line = 0;             // Of the test's file.
    std::uint64_t tick = 0;   // 0: before the first tick, or no tick's.
    std::string expected, actual; // Of a check.
    std::string message;          // Of anything else.
};

struct ScriptTest {
    std::string file;         // "Tests/goal.test".
    int line = 0;             // Its `test` line.
    std::string name;
    std::string scene;        // Empty: the project's start scene.
    int scene_line = 0;
    std::string input_file;   // From the project's folder; empty: the input is in `input`.
    int input_line = 0;
    std::string input;        // The test's own input statements on the lines they have in the file, for InputScript.
    std::uint64_t ticks = 0;  // Played at least so long; 0: until every check is decided.
    std::vector<TestCheck> checks;
    std::vector<TestProblem> mistakes; // Found while reading it: it is not played when there are any.
    std::uint64_t length() const;      // The last tick it can reach.
};

enum class TestOutcome : std::uint8_t { Passed, Failed, Error }; // Error: a mistake in the test, or it could not be run.
std::string_view to_string(TestOutcome);

struct TestResult {
    std::string file, name;
    int line = 0;
    TestOutcome outcome = TestOutcome::Passed;
    std::uint64_t ticks = 0; // Played.
    std::vector<TestProblem> problems;
};

// The tests in one file's text, in order. A mistake is kept with its test; one before the first `test` line makes a test
// without a name.
std::vector<ScriptTest> parse_script_tests(std::string file, std::string_view text);

// A project folder's tests, by file, then in the file's order. `only`: those of these files ("Tests/goal.test") and
// those of these names; one that names neither is refused, with the nearest. An empty list, without `only`, when it has none.
Result<std::vector<ScriptTest>> find_script_tests(const std::filesystem::path &project, std::span<const std::string> only = {});

// Plays one test. `give_up`, asked now and then, ends one that takes too long, which is then NotRun.
TestResult run_script_test(const std::filesystem::path &project, const ScriptTest &, const std::function<bool()> &give_up = {});

// "FAILED  Tests/goal.test  "The goal is reached"", then a line for each problem: file, line, tick, expected, found.
std::string result_text(const TestResult &);
std::string problem_text(const TestResult &, const TestProblem &);
struct TestCounts {
    std::size_t passed = 0, failed = 0, errors = 0;
    void add(const TestResult &);
    std::string text() const; // "5 tests: 3 passed, 1 failed, 1 with an error"
};
// {"passed":..,"failed":..,"errors":..,"tests":[...]}: no times, and files by their paths in the project (run_script_test
// takes the project's folder out of what it is told), so it repeats byte for byte.
remote::Json result_json(const TestResult &);
remote::Json results_json(std::span<const TestResult>);

} // namespace engine::player
