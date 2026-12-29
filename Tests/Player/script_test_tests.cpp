// Script tests (Milestone 14, slice T1; docs/SCRIPT_TESTS.md): every kind of check met and not met, with what it says; every
// kind of mistake in a test, told apart from a failed check and named with its line; script errors, expected and not;
// scenes loaded and entities made and destroyed on the way; the same results twice; the tests that the Third Person
// template and the Physics Shooter ship; and that no pack holds a test. engine_player --test itself is run by
// script_test_command_line_test.cmake, tests_run by editor_remote_tests.
#include "engine/test/test.h"
#if defined(GAMEENGINE_PROOF_PROJECT)
#include "flow_project.h"
#endif

#include <engine/package/cook.h>
#include <engine/player/script_test.h>
#include <engine/runtime/project_settings.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::player;
namespace fs = std::filesystem;
using Kind = TestProblem::Kind;

namespace {

const fs::path root = fs::path(GAMEENGINE_SAMPLES_DIR).parent_path();
const fs::path shooter = root / "Samples" / "PhysicsShooter", third_person = root / "Templates" / "ThirdPerson" / "Project";

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

void write(const fs::path& file, const std::string& text)
{
	fs::create_directories(file.parent_path());
	std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

// One script that does something of each kind a check looks at, on its own ticks.
const std::string actor = R"lua(local Actor = { limit = 7, properties = { hp = 10, title = "one", spot = Vec3(1, 2, 3), friend = Entity(), quick = false } }
function Actor:start()
	self.count = 0
	self.late = false -- the door
	print("the actor starts")
end
function Actor:open() end
function Actor:tick(dt)
	self.count = self.count + 1
	self.entity.position = self.entity.position + Vec3(0.1, 0, 0)
	if self.count == 10 then
		self.quick = true
		self.opened = 5
		self.list = {}
		self.lost = 0 / 0
		self.most = math.huge
		self.sum = 0.1 + 0.2
		self.big = 1000000000
		self.late = 3
	elseif self.count == 20 then
		engine.find("Crate"):destroy()
	elseif self.count == 30 and engine.find("Switch") then
		engine.game.load_scene("other.scene")
	end
end
return Actor
)lua";
const std::string failing = "local Failing = {}\nfunction Failing:tick(dt)\n\tself.n = (self.n or 0) + 1\n\tif self.n == 5 then\n\t\terror(\"boom\")\n\tend\nend\n"
                            "function Failing:on_stop()\n\tif self.n == 3 then error(\"late boom\") end\nend\nreturn Failing\n";

// A project of its own in the temporary folder, gone when it ends.
struct Project {
	fs::path folder;
	explicit Project(const std::string& name)
	{
		folder = fs::temp_directory_path() / ("engine-script-tests-" + name);
		fs::remove_all(folder);
		write(folder / "Game.project", "ENGINE_PROJECT 1\nname \"Tests\"\nstart_scene \"main.scene\"\npackage_scene \"other.scene\"\ninput_action \"Go\" key:G\n");
		script("Actor", "00000000000000a1", actor);
		script("Failing", "00000000000000a2", failing);
		// Only its comment says "Elsewhere door"; it gives Actor a field from outside, and keeps one of its own.
		script("Other", "00000000000000a3", "-- the switch, the cube\nlocal Other = {}\nfunction Other:start()\n\tself.rolling = 'mark'\n\tself.friend = engine.find('Actor')\nend\n"
		                                    "function Other:late()\n\tself.friend.script.locked = true\nend\nreturn Other\n");
		write(folder / "main.scene", "ENGINE_SCENE 8 9 6\nENTITY 1 0 \"Actor\" 0 1 0 0 0 0 1 1 1 1\nENTITY 2 0 \"Crate\" 5 0 0 0 0 0 1 1 1 1\n"
		                             "ENTITY 3 0 \"Twin\" 0 0 0 0 0 0 1 1 1 1\nENTITY 4 0 \"Twin\" 1 0 0 0 0 0 1 1 1 1\nENTITY 5 0 \"Mark\" 1 1 0 0 0 0 1 1 1 1\n"
		                             "ENTITY 6 5 \"On Mark\" 0 2 0 0 0 0 1 1 1 1\nCOMPONENTS 1\nSCRIPT 1 00000000000000a1 \"Scripts/Actor.lua\" 1 friend e 5\n");
		write(folder / "switch.scene", "ENGINE_SCENE 8 4 3\nENTITY 1 0 \"Actor\" 0 1 0 0 0 0 1 1 1 1\nENTITY 2 0 \"Crate\" 5 0 0 0 0 0 1 1 1 1\nENTITY 3 0 \"Switch\" 0 0 0 0 0 0 1 1 1 1\n"
		                               "COMPONENTS 1\nSCRIPT 1 00000000000000a1 \"Scripts/Actor.lua\" 0\n");
		write(folder / "other.scene", "ENGINE_SCENE 8 2 1\nENTITY 1 0 \"Elsewhere\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 0\n");
		write(folder / "failing.scene", "ENGINE_SCENE 8 2 1\nENTITY 1 0 \"Bomb\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 1\nSCRIPT 1 00000000000000a2 \"Scripts/Failing.lua\" 0\n");
	}
	~Project()
	{
		std::error_code ignored;
		fs::remove_all(folder, ignored);
	}
	void script(const std::string& name, const std::string& id, const std::string& text) const
	{
		write(folder / "Assets" / "Scripts" / (name + ".lua"), text);
		write(folder / "Assets" / "Scripts" / (name + ".lua.meta"), "version = 1\nid = " + id + "\n");
	}
	TestResult run(const std::string& body) const
	{
		const auto tests = parse_script_tests("Tests/t.test", "test \"t\"\n" + body);
		ENGINE_REQUIRE(tests.size() == 1);
		return run_script_test(folder, tests[0]);
	}
	// The result as a person reads it, without its first line's name.
	std::string say(const std::string& body) const { return result_text(run(body)); }
};

void passes(const Project& project, const std::string& body)
{
	const auto result = project.run(body);
	if (result.outcome != TestOutcome::Passed) engine::test::report_failure(__FILE__, __LINE__, body + "\n" + result_text(result));
}
// Fails with one problem, that has this in its text.
void fails(const Project& project, const std::string& body, Kind kind, const std::string& says)
{
	const auto result = project.run(body);
	const auto text = result_text(result);
	const bool error = kind == Kind::Mistake || kind == Kind::NotRun;
	if (result.outcome != (error ? TestOutcome::Error : TestOutcome::Failed) || result.problems.size() != 1 || result.problems[0].kind != kind || !contains(text, says))
		engine::test::report_failure(__FILE__, __LINE__, body + "\n" + text + "\ninstead of: " + says);
}

void all_pass(const fs::path& project, std::size_t at_least)
{
	const auto tests = find_script_tests(project);
	ENGINE_REQUIRE(static_cast<bool>(tests));
	ENGINE_CHECK(tests.value().size() >= at_least);
	for (const auto& test : tests.value()) {
		const auto result = run_script_test(project, test);
		if (result.outcome != TestOutcome::Passed) engine::test::report_failure(__FILE__, __LINE__, result_text(result));
	}
}

} // namespace

ENGINE_TEST(each_kind_of_check_is_met)
{
	const Project p("met");
	passes(p, "tick 1: expect \"Actor\" exists\n");
	passes(p, "tick 1: expect entity 1 exists\n");
	passes(p, "tick 20: expect \"Crate\" is gone\n");
	passes(p, "tick 1: expect \"Crate\" gone within 30 ticks\n");
	passes(p, "tick 10: expect \"Actor\" near 1 1 0 within 0.001 m\n");
	passes(p, "tick 10: expect \"Actor\" is near \"Mark\" within 0.001\n");
	passes(p, "tick 1: expect \"Actor\" not near \"Mark\" within 0.5 m\n");
	passes(p, "tick 1: expect \"On Mark\" y is 3\n"); // Where it is in the world, not under its parent.
	passes(p, "tick 10: expect \"Actor\" x above 0.99\ntick 10: expect \"Actor\" x is below 1.01\ntick 10: expect \"Actor\" x is near 1 within 0.001\n");
	passes(p, "tick 10: expect \"Actor\" script count is 10\ntick 10: expect \"Actor\" script count at least 10\ntick 10: expect \"Actor\" script count is at most 10\n");
	passes(p, "tick 9: expect \"Actor\" script quick is no\ntick 10: expect \"Actor\" script quick is yes\ntick 10: expect \"Actor\" script quick is not no\n");
	passes(p, "tick 9: expect \"Actor\" script opened is none\ntick 10: expect \"Actor\" script opened is 5\n"); // No property: a field its functions keep.
	passes(p, "tick 1: expect \"Actor\" script title is one\ntick 1: expect \"Actor\" script title is \"one\"\ntick 1: expect \"Actor\" script title has \"ne\"\n");
	passes(p, "tick 1: expect \"Actor\" script spot is 1 2 3\ntick 1: expect \"Actor\" script spot near 1 2 3.1 within 0.11\n");
	passes(p, "tick 1: expect \"Actor\" script friend is \"Mark\"\n");
	passes(p, "tick 1: expect log has \"the actor starts\"\ntick 1: expect log has no \"boom\"\ntick 1: expect no error\n");
	passes(p, "tick 1-10: expect \"Crate\" exists\n");
	passes(p, "tick 1: expect \"Actor\" script limit is 7\n"); // A field of the class, as the script reads it.
	passes(p, "tick 10: expect \"Actor\" script lost is not none\ntick 10: expect \"Actor\" script most above 5\n");
	passes(p, "tick 10: expect \"Actor\" script sum is 0.3\ntick 10: expect \"Actor\" script big is 1000000000\n");
	passes(p, "tick 1: expect \"Actor\" script locked is none\n"); // Other.lua could set it, and has not.
	passes(p, "tick 1: expect \"Actor\" script late above 2 within 20 ticks\n"); // Not a number yet on tick 1.
	passes(p, "tick 1: expect \"Elsewhere\" is gone\ntick 20: expect entity 2 is gone\n");
	passes(p, "ticks 40\n"); // Nothing but no error for so long.
	// CRLF, a byte order mark, comments, and a '#' in a name's quotes.
	const auto tests = parse_script_tests("a.test", "\xEF\xBB\xBFtest \"one #1\" # the first\r\n\r\ntick 1: expect \"Actor\" exists # there\r\ntest \"a \\\"quoted\\\" one\"\r\nticks 5\r\n");
	ENGINE_REQUIRE(tests.size() == 2);
	ENGINE_CHECK_EQ(tests[0].name, std::string("one #1"));
	ENGINE_CHECK_EQ(tests[1].name, std::string("a \"quoted\" one"));
	ENGINE_CHECK_EQ(tests[1].line, 4);
	ENGINE_CHECK(tests[0].mistakes.empty() && tests[1].mistakes.empty());
	ENGINE_CHECK_EQ(run_script_test(p.folder, tests[0]).ticks, std::uint64_t(1)); // Played until its checks are decided...
	ENGINE_CHECK_EQ(run_script_test(p.folder, tests[1]).ticks, std::uint64_t(5)); // ...or as long as it says.
}

ENGINE_TEST(a_failed_check_names_file_line_tick_what_was_expected_and_what_was_there)
{
	const Project p("failed");
	ENGINE_CHECK_EQ(p.say("# a comment\ntick 10: expect \"Actor\" script count is 11\n"),
		std::string("FAILED  Tests/t.test  \"t\"\n    Tests/t.test:3: tick 10: expected \"Actor\" script count is 11; it was 10"));
	fails(p, "tick 3: expect \"Crate\" gone\n", Kind::Check, "it was still there, at 5 0 0");
	fails(p, "tick 25: expect \"Crate\" exists\n", Kind::Check, "tick 25: expected \"Crate\" exists; there was no entity named \"Crate\" any more");
	fails(p, "tick 25: expect \"Crate\" x is 5\n", Kind::Check, "any more");
	// Not there, but a name that a scene of the project knows: the game's doing, not a slip in the test.
	fails(p, "tick 5: expect \"Elsewhere\" exists\n", Kind::Check, "there was no entity named \"Elsewhere\"");
	fails(p, "tick 1: expect \"Crate\" near \"Mark\" within 1 m\n", Kind::Check, "it was 4.1231 m away, at 5 0 0");
	// The nearest it came, when that was earlier.
	fails(p, "tick 5: expect \"Actor\" near 1 1.5 0 within 0.1 m within 10 ticks\n", Kind::Check, "at some tick from 5 to 15; it was 0.7071 m away, at 1.5 1 0; nearest 0.5 m, on tick 10");
	fails(p, "tick 5-15: expect \"Actor\" x below 1.05\n", Kind::Check, "tick 11: expected \"Actor\" x below 1.05 on every tick from 5 to 15; it was 1.1");
	fails(p, "tick 1: expect \"Actor\" script title is \"two\"\n", Kind::Check, "it was \"one\"");
	fails(p, "tick 1: expect \"Actor\" script opened above 3\n", Kind::Check, "it was none");
	fails(p, "tick 1: expect \"Actor\" script friend is \"Crate\"\n", Kind::Check, "it was \"Mark\"");
	fails(p, "tick 1: expect log has \"nothing such\"\n", Kind::Check, "the last of 2: ");
	fails(p, "tick 1: expect log has no \"actor starts\"\n", Kind::Check, "the log had: Script: ");
	fails(p, "tick 5: expect error \"boom\"\n", Kind::Check, "there was no error in a script");
	// Not a number is something, and no whole number is another one.
	fails(p, "tick 10: expect \"Actor\" script lost is none\n", Kind::Check, "it was not a number (nan)");
	fails(p, "tick 10: expect \"Actor\" script most below 5\n", Kind::Check, "it was infinity");
	fails(p, "tick 10: expect \"Actor\" script big is 1000000100\n", Kind::Check, "it was 1000000000");
	fails(p, "tick 10: expect \"Actor\" script big is 1000000001\n", Kind::Check, "it was 1000000000");
	fails(p, "tick 10: expect \"Actor\" script sum is 0.30001\n", Kind::Check, "it was 0.3");
	fails(p, "tick 1: expect entity 57 exists\n", Kind::Check, "there was no entity 57");
	// Rounded for reading, but not when that would hide the difference.
	fails(p, "tick 10: expect \"Actor\" x is 1.00001\n", Kind::Check, "it was 0.99999");
	// Every check that fails is told, not only the first.
	ENGINE_CHECK_EQ(p.run("tick 1: expect \"Actor\" x is 9\ntick 2: expect \"Actor\" y is 9\n").problems.size(), std::size_t(2));
}

ENGINE_TEST(a_mistake_in_a_test_is_told_apart_and_named_with_its_line)
{
	const Project p("mistakes");
	const auto mistake = [&](const std::string& body, const std::string& says) { fails(p, body, Kind::Mistake, "Tests/t.test:2: mistake in the test: " + says); };
	mistake("tick 1: expect \"Actr\" exists\n", "there is no entity named \"Actr\", and no scene of the project has one; did you mean \"Actor\"?");
	mistake("tick 1: expect \"Crte\" is gone\n", "there is no entity named \"Crte\"");
	mistake("tick 1: expect \"Act\" is gone\n", "there is no entity named \"Act\""); // Part of a name is not one.
	mistake("tick 1: expect \"actor\" is gone\n", "there is no entity named \"actor\", and no scene of the project has one; did you mean \"Actor\"?");
	mistake("tick 1: expect \"cube\" is gone\n", "there is no entity named \"cube\""); // A word of a comment in a script,
	mistake("tick 1: expect \"mark\" is gone\n", "there is no entity named \"mark\""); // of a text,
	mistake("tick 1: expect \"SCRIPT\" is gone\n", "there is no entity named \"SCRIPT\""); // and of a scene's format.
	mistake("tick 1: expect entity 999 is gone\n", "there was never an entity 999, and no scene of the project has one");
	mistake("tick 1: expect \"Actor\" near \"Marc\" within 2 m\n", "there is no entity named \"Marc\"");
	mistake("tick 1: expect \"Twin\" x is 0\n", "2 entities are named \"Twin\" (ids 3, 4): name one by its id, as entity 3");
	mistake("tick 1: expect \"Actor\" script cuont is 1\n", "/Game/Scripts/Actor has no 'cuont'. Its properties are hp, title, spot, friend, quick");
	mistake("tick 1: expect \"Actor\" script hpp is 1\n", "/Game/Scripts/Actor has no 'hpp'; did you mean \"hp\"?");
	mistake("tick 1: expect \"Actor\" script rolling is not yes\n", "/Game/Scripts/Actor has no 'rolling'"); // Another script's own.
	mistake("tick 1: expect \"Actor\" script door is none\n", "/Game/Scripts/Actor has no 'door'"); // Only in its comment.
	mistake("tick 10: expect \"Actor\" script list is none\n", "'list' of /Game/Scripts/Actor is a table that a test cannot compare");
	mistake("tick 1: expect \"Actor\" script open is none\n", "'open' of /Game/Scripts/Actor is a function that a test cannot compare");
	mistake("tick 1: expect \"Actor\" script late above 2 within 5 ticks\n", "it is no, which is not a number"); // Nor by the last tick.
	mistake("tick 1: expect \"Crate\" script hp is 1\n", "\"Crate\" has no script");
	mistake("tick 1: expect \"Crate\" animation state is idle\n", "\"Crate\" has no Animator");
	mistake("tick 1: expect \"Actor\" script title above 3\n", "it is \"one\", which is not a number");
	mistake("tick 1: expect game score is 1\n", "the scene has no built-in game");
	mistake("tick 1: expct \"Actor\" exists\n", "'expct' is neither expect nor input (hold, press, release, look, axis, touch, stick, tap, use or interact); did you mean \"expect\"?");
	mistake("tick 1: expect \"Actor\" exsts\n", "'exsts' is not something of an entity");
	mistake("tick 1: expect Actor exists\n", "'Actor' is not something to look at: an entity's name in quotes");
	mistake("tick 1: expect \"Actor\" x over 3\n", "'over' is not a comparison: is, is not, above");
	mistake("tick 1: expect \"Actor\" x above 3x\n", "'3x' is not a number");
	mistake("tick 1: expect \"Actor\" x above\n", "a value is missing at the end");
	mistake("tick 1: expect \"Actor\" near 1 2 within 1 m\n", "a place or a direction is three numbers, x y z, not two");
	mistake("tick 1: expect \"Actor\" near 1 2 3\n", "'near' needs how near: within 0.5 m");
	mistake("tick 1: expect \"Actor\" near 1 2 3 within half a metre\n", "'half' is not a distance");
	mistake("tick 1: expect \"Actor\" script title is one two\n", "'two' is left over at the end; a text with spaces goes in quotes");
	mistake("tick 1: expect \"Actor exists\n", "a quote is missing its closing \"");
	mistake("tick 1: expect no\n", "write: error \"text\", or: no error");
	mistake("tick 1: expect\n", "nothing after 'expect'");
	mistake("tick 1: expect \"Actor\" exists within ten ticks\n", "a time at the end is written: within 60 ticks");
	mistake("tick 1-9: expect \"Actor\" exists within 10 ticks\n", "a check over a range of ticks must hold on every one of them");
	mistake("tick 0: expect \"Actor\" exists\n", "ticks count from 1");
	mistake("tick ten: expect \"Actor\" exists\n", "'ten' is not a tick");
	mistake("tick 40000: expect \"Actor\" exists\n", "a test lasts at most 36000 ticks");
	mistake("tick 18446744073709551615: expect \"Actor\" y above 999 within 5 ticks\n", "a test lasts at most 36000 ticks");
	mistake("tick 5: expect \"Actor\" y above 999 within 18446744073709551615 ticks\n", "a test lasts at most 36000 ticks");
	mistake("tick 1 expect \"Actor\" exists\n", "expected 'tick <n>: ");
	mistake("scene main.scene\n", "a scene is named in quotes");
	mistake("scene \"missing.scene\"\nticks 5\n", "The scene missing.scene cannot be read");
	mistake("input \"Tests/none.txt\"\nticks 5\n", "the input file Tests/none.txt cannot be read");
	mistake("input \"../../secret.txt\"\nticks 5\n", "the input file ../../secret.txt cannot be read");
	mistake("ticks 0\n", "'ticks' takes a whole number from 1 to 36000");
	mistake("check \"Actor\"\n", "'check' is not how a line starts: test, scene, ticks, input or tick");
	mistake("tick 1: press Goo\nticks 5\n", "there is no action 'Goo': Go");
	mistake("tick 9: press Go\ntick 5: expect \"Actor\" exists\n", "this input comes after the test's end, tick 5");
	fails(p, "# nothing\n", Kind::Mistake, "Tests/t.test:1: mistake in the test: the test checks nothing");
	fails(p, "ticks 5\ntick 9: expect \"Actor\" exists\n", Kind::Mistake, "Tests/t.test:3: mistake in the test: 'ticks 5' ends the test before this check is decided, on tick 9");
	write(p.folder / "Tests" / "in.txt", "tick 1: press Go\ntick 2: press Fly\n");
	fails(p, "input \"Tests/in.txt\"\nticks 5\n", Kind::Mistake, "Tests/t.test:2: mistake in the test: Tests/in.txt: line 2: there is no action 'Fly'");
	write(p.folder / "Tests" / "in.txt", "tick 1: press Go\n");
	fails(p, "input \"Tests/in.txt\"\nticks 5\ntick 1: press Go\n", Kind::Mistake, "Tests/t.test:4: mistake in the test: a test has its input either here or in the file");
	// A check that is never decided is not passed over: here one that cannot come from a file.
	auto odd = parse_script_tests("Tests/t.test", "test \"t\"\ntick 5: expect \"Actor\" exists\n")[0];
	odd.checks[0].first = 9;
	const auto never = run_script_test(p.folder, odd);
	ENGINE_CHECK(never.outcome == TestOutcome::Error && contains(result_text(never), "Tests/t.test:2: tick 5: not run: the check was never decided: \"Actor\" exists"));
	// All of a test's mistakes at once, in the file's order, and nothing played.
	const auto several = p.run("scene main\ntick 1: expect Actor\ntick 1: press Go\ntick x: press Go\n");
	ENGINE_CHECK_EQ(several.problems.size(), std::size_t(3));
	ENGINE_CHECK(several.problems[0].line == 2 && several.problems[1].line == 3 && several.problems[2].line == 5);
	ENGINE_CHECK_EQ(several.ticks, std::uint64_t(0));
	// Also those found only when it is about to be played.
	const auto late = p.run("scene \"missing.scene\"\ninput \"Tests/none.txt\"\nticks 5\ntick 9: expect \"Actor\" exists\ntick 1: press Go\n");
	ENGINE_REQUIRE(late.problems.size() == 4);
	const int lines[] = {2, 3, 5, 6};
	for (std::size_t i = 0; i < 4; ++i) ENGINE_CHECK_EQ(late.problems[i].line, lines[i]);
	// A file with no test, and one that starts with something else, have a line too; the tests after it are read.
	const auto none = parse_script_tests("Tests/n.test", "# nothing\n");
	ENGINE_CHECK(none.size() == 1 && none[0].mistakes.size() == 1);
	const auto early = parse_script_tests("Tests/e.test", "\nticks 5\nticks 6\ntest \"later\"\nticks 5\n");
	ENGINE_REQUIRE(early.size() == 2);
	ENGINE_CHECK(early[0].line == 2 && early[0].mistakes.size() == 1);
	ENGINE_CHECK_EQ(early[1].name, std::string("later"));
	ENGINE_CHECK(early[1].mistakes.empty());
}

ENGINE_TEST(a_script_error_fails_a_test_that_does_not_expect_it)
{
	const Project p("errors");
	const std::string scene = "scene \"failing.scene\"\n";
	fails(p, scene + "ticks 9\n", Kind::ScriptError, "Tests/t.test:1: tick 5: error in a script: /Game/Scripts/Failing:5: boom (in tick of \"Bomb\")");
	passes(p, scene + "tick 5: expect error \"boom\"\nticks 9\n");
	passes(p, scene + "tick 1: expect error within 10 ticks\n");
	fails(p, scene + "tick 4: expect error \"boom\"\n", Kind::Check, "there was no error in a script");
	// Another one than the one expected fails it, beside the check.
	ENGINE_CHECK_EQ(p.run(scene + "tick 8: expect error \"bang\"\n").problems.size(), std::size_t(2));
	// The scripts hear on_stop at the end, as when a person quits, and an error there counts too.
	fails(p, scene + "ticks 3\n", Kind::ScriptError, "late boom");
	// What the script had when it failed can still be looked at.
	const auto stopped = p.run(scene + "tick 8: expect \"Bomb\" script n is 8\n");
	ENGINE_CHECK(contains(result_text(stopped), "it was 5; the script had stopped after an error"));
	// An error after the last tick of the check that waits for one is not the one it meant.
	fails(p, scene + "tick 4: expect error within 1 ticks\ntick 9: expect \"Bomb\" script n is 5\ntick 9: expect \"Bomb\" x is 1\n", Kind::Check, "it was 0");
	const auto after = p.run(scene + "tick 3: expect error\nticks 9\n");
	ENGINE_CHECK(after.problems.size() == 2 && after.problems[1].kind == Kind::ScriptError);
	// A script that does not compile: before the first tick. One not running is still known by its text.
	p.script("Failing", "00000000000000a2", "local x = = 1\nself.n = 1\n");
	fails(p, scene + "ticks 3\n", Kind::ScriptError, "Tests/t.test:1: error in a script: ");
	const auto field = [&](const std::string& name) { return p.say(scene + "tick 3: expect \"Bomb\" script " + name + " is 1\n"); };
	ENGINE_CHECK(contains(field("n"), "expected \"Bomb\" script n is 1; its script was not running"));
	ENGINE_CHECK(contains(field("opend"), "mistake in the test: /Game/Scripts/Failing has no 'opend'"));
}

// What the engine only logs, and a renamed file causes: a run that lost its script or its next scene has not passed.
ENGINE_TEST(a_script_or_a_scene_that_is_not_there_fails_a_test)
{
	const Project p("missing");
	write(p.folder / "gone.scene", "ENGINE_SCENE 8 2 1\nENTITY 1 0 \"Lamp\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 1\nSCRIPT 1 00000000000000b9 \"Scripts/Lamp.lua\" 0\n");
	fails(p, "scene \"gone.scene\"\nticks 20\n", Kind::ScriptError, "error in a script: \"Lamp\" cannot run its script, Scripts/Lamp.lua: ");
	passes(p, "scene \"gone.scene\"\ntick 1: expect error \"Lamp.lua\"\nticks 20\n");
	fs::remove(p.folder / "other.scene");
	const std::string scene = "scene \"switch.scene\"\n";
	fails(p, scene + "ticks 40\n", Kind::ScriptError, "tick 30: error in a script: load_scene(\"other.scene\"): The scene other.scene cannot be read from the project's folder");
	passes(p, scene + "tick 30: expect error \"load_scene\"\nticks 40\n");
}

ENGINE_TEST(a_log_that_was_cut_answers_no_check_wrongly)
{
	const Project p("log");
	p.script("Failing", "00000000000000a2", "local F = {}\nfunction F:start()\n\tprint('first')\n\tfor i = 1, 2100 do print('line ' .. i) end\n\tprint('needle')\nend\nreturn F\n");
	const std::string scene = "scene \"failing.scene\"\n";
	passes(p, scene + "tick 2: expect log has \"first\"\n");
	fails(p, scene + "tick 2: expect log has no \"first\"\n", Kind::Check, "the log had: ");
	for (const char* check : {"log has \"needle\"", "log has no \"needle\""})
		fails(p, scene + "tick 2: expect " + check + "\n", Kind::NotRun, "it cannot be told whether the log had it: the scripts printed more than 2000 lines");
}

ENGINE_TEST(a_test_follows_the_game_into_another_scene)
{
	const Project p("scenes");
	passes(p, "scene \"switch.scene\"\ntick 25: expect \"Switch\" exists\ntick 31: expect \"Elsewhere\" exists\ntick 31: expect \"Switch\" is gone\ntick 31: expect log has \"other.scene loaded\"\n");
	fails(p, "tick 40: expect \"Switch\" exists\n", Kind::Check, "there was no entity named \"Switch\"");
}

ENGINE_TEST(the_same_tests_give_the_same_results_twice_and_change_no_file)
{
	const Project p("twice");
	write(p.folder / "Tests" / "b.test", "test \"passes\"\ntick 5: expect \"Actor\" x is 0.5\ntest \"fails\"\ntick 7: expect \"Actor\" near \"Crate\" within 1 m within 9 ticks\n");
	write(p.folder / "Tests" / "a" / "deep.test", "test \"wrong\"\ntick 5: expect nothing\n");
	write(p.folder / "Tests" / "notes.txt", "not a test\n");
	write(p.folder / "Assets" / "no.test", "not one either\n");
	const auto files = [&] {
		std::map<std::string, std::string> all;
		for (const auto& entry : fs::recursive_directory_iterator(p.folder))
			if (entry.is_regular_file()) {
				std::ifstream in(entry.path(), std::ios::binary);
				all[entry.path().generic_string()] = std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			}
		return all;
	};
	const auto run_all = [&](std::vector<std::string> only = {}) {
		const auto tests = find_script_tests(p.folder, only);
		ENGINE_REQUIRE(static_cast<bool>(tests));
		std::vector<TestResult> results;
		for (const auto& test : tests.value()) results.push_back(run_script_test(p.folder, test));
		return remote::to_json(results_json(results));
	};
	const auto before = files();
	const auto first = run_all();
	ENGINE_CHECK_EQ(first, run_all());
	ENGINE_CHECK(files() == before);
	ENGINE_CHECK(first.starts_with("{\"passed\":1,\"failed\":1,\"errors\":1,\"tests\":[{\"file\":\"Tests/a/deep.test\",\"line\":1,\"name\":\"wrong\",\"outcome\":\"error\",\"ticks\":0,"
	                               "\"problems\":[{\"kind\":\"mistake\",\"line\":2,\"tick\":0,\"message\":\""));
	ENGINE_CHECK(contains(first, "{\"file\":\"Tests/b.test\",\"line\":1,\"name\":\"passes\",\"outcome\":\"passed\",\"ticks\":5}"));
	ENGINE_CHECK(contains(first, "\"kind\":\"check\",\"line\":4,\"tick\":16,\"expected\":\"\\\"Actor\\\" near \\\"Crate\\\" within 1 m at some tick from 7 to 16\",\"actual\":\"it was "));
	// The same in another folder: none of them names the one it is in.
	const auto elsewhere = p.folder.parent_path() / "engine-script-tests-twice-moved";
	fs::remove_all(elsewhere);
	write(p.folder / "Tests" / "c.test", "test \"no scene\"\nscene \"none.scene\"\ninput \"none.txt\"\nticks 5\ntest \"no script\"\nscene \"bad.scene\"\nticks 5\n");
	write(p.folder / "bad.scene", "ENGINE_SCENE 8 2 1\nENTITY 1 0 \"Lamp\" 0 0 0 0 0 0 1 1 1 1\nCOMPONENTS 1\nSCRIPT 1 00000000000000b9 \"Scripts/Lamp.lua\" 0\n");
	fs::copy(p.folder, elsewhere, fs::copy_options::recursive);
	const auto results_in = [](const fs::path& folder) {
		std::vector<TestResult> results;
		const auto found = find_script_tests(folder);
		ENGINE_REQUIRE(static_cast<bool>(found));
		for (const auto& test : found.value()) results.push_back(run_script_test(folder, test));
		// The start scene gone too: what the game itself says when it cannot start.
		fs::rename(folder / "main.scene", folder / "main.gone");
		results.push_back(run_script_test(folder, found.value()[0]));
		results.push_back(run_script_test(folder, parse_script_tests("Tests/t.test", "test \"t\"\nticks 5\n")[0]));
		fs::rename(folder / "main.gone", folder / "main.scene");
		return remote::to_json(results_json(results));
	};
	const auto here = results_in(p.folder);
	ENGINE_CHECK_EQ(here, results_in(elsewhere));
	ENGINE_CHECK(contains(here, "The scene none.scene cannot be read: there is no such file in the project"));
	ENGINE_CHECK(contains(here, "The scene main.scene cannot be read from the project's folder: source file is missing: main.scene"));
	ENGINE_CHECK(!contains(here, "engine-script-tests"));
	fs::remove_all(elsewhere);
	fs::remove(p.folder / "Tests" / "c.test");
	// Some of them: by file, with either slash, and by name.
	ENGINE_CHECK(run_all({"Tests\\b.test"}).starts_with("{\"passed\":1,\"failed\":1,\"errors\":0"));
	ENGINE_CHECK(run_all({"./Tests/b.test"}).starts_with("{\"passed\":1,\"failed\":1,\"errors\":0"));
	ENGINE_CHECK(run_all({"passes", "wrong"}).starts_with("{\"passed\":1,\"failed\":0,\"errors\":1"));
	const std::vector<std::string> slip{"Tests/c.test"};
	const auto unknown = find_script_tests(p.folder, slip);
	ENGINE_REQUIRE(!unknown);
	ENGINE_CHECK_EQ(unknown.error().message, std::string("The project has no test file or test named \"Tests/c.test\"; did you mean \"Tests/b.test\"?"));
	// The folder and the extension in other capitals, as Windows takes them.
	fs::rename(p.folder / "Tests", p.folder / "tests_");
	fs::rename(p.folder / "tests_", p.folder / "tests");
	fs::rename(p.folder / "tests" / "b.test", p.folder / "tests" / "B.TEST");
	const auto capitals = find_script_tests(p.folder);
	ENGINE_REQUIRE(static_cast<bool>(capitals));
	ENGINE_CHECK_EQ(capitals.value().size(), std::size_t(3));
	// One that takes too long is given up, and says so instead of failing a check.
	const auto tests = parse_script_tests("Tests/t.test", "test \"long\"\nticks 600\n");
	const auto given_up = run_script_test(p.folder, tests[0], [] { return true; });
	ENGINE_CHECK(given_up.outcome == TestOutcome::Error && given_up.problems.size() == 1 && given_up.problems[0].kind == Kind::NotRun);
}

ENGINE_TEST(the_third_person_templates_tests_pass)
{
	all_pass(third_person, 5);
	// The game's values and an animation graph's are read, and a slip in one is a mistake.
	const auto one = [&](const std::string& body) { return result_text(run_script_test(third_person, parse_script_tests("Tests/t.test", "test \"t\"\n" + body)[0])); };
	const auto parameters = one("tick 1-60: hold MoveForward\ntick 50: expect \"Player\" animation speed near 4.5 within 0.1\ntick 50: expect \"Player\" animation grounded is yes\ntick 50: expect \"Player\" animation clip is \"Jog_Fwd_Loop\"\n"
	                            "tick 50: expect game counters.footsteps is 0\ntick 50: expect game player is none\n");
	ENGINE_CHECK(parameters.starts_with("passed"));
	if (!parameters.starts_with("passed")) std::fprintf(stderr, "%s\n", parameters.c_str());
	ENGINE_CHECK(contains(one("tick 5: expect \"Player\" animation sped is 0\n"), "the animation of \"Player\" has no 'sped': state, clip, speed, vertical_speed, grounded, air_time, roll; did you mean \"speed\"?"));
	ENGINE_CHECK(contains(one("tick 5: expect game scor is 0\n"), "mistake in the test: 'game' has no 'scor'; did you mean \"score\"?"));
}

ENGINE_TEST(the_physics_shooters_script_tests_pass) { all_pass(shooter, 4); }

#if defined(GAMEENGINE_PROOF_PROJECT)
// The interaction proof's room: a door, a switch with two lamps, a chair, a cup in the way and a drawer, from object files alone.
ENGINE_TEST(the_interaction_proofs_script_tests_pass) { all_pass(GAMEENGINE_PROOF_PROJECT, 10); }
#endif

// docs/INTERACTIONS.md is a whole project in pieces, a file under the bold path above it: written out, it must play as it says.
ENGINE_TEST(the_examples_in_interactions_md_are_played)
{
	std::ifstream in(root / "docs" / "INTERACTIONS.md", std::ios::binary);
	const std::string doc((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	const fs::path folder = fs::temp_directory_path() / "engine-script-tests-interactions-md";
	fs::remove_all(folder);
	std::string path, body, looks; // `looks`: the records of "Making it look right".
	bool inside = false, mine = false, records = false;
	std::size_t files = 0, objects = 0, scripts = 0;
	std::istringstream lines(doc);
	for (std::string line; std::getline(lines, line);) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		if (line.starts_with("```")) {
			if (inside && mine) {
				ENGINE_CHECK(!fs::exists(folder / path)); // Each file once, and whole.
				write(folder / path, body);
				++files;
				objects += path.ends_with(".object");
				scripts += path.ends_with(".lua");
			}
			if (inside && records) looks += body;
			inside = !inside;
			mine = inside && !path.empty();
			records = inside && line == "```scene";
			if (inside && path.empty()) ENGINE_CHECK(records || line == "```powershell"); // What is no file is a command, or records.
			if (!inside) path.clear();
			body.clear();
		} else if (inside) {
			body += line + "\n";
		} else if (line.starts_with("**`") && line.find("`**", 3) != std::string::npos) {
			path = line.substr(3, line.find("`**", 3) - 3);
		}
	}
	ENGINE_CHECK(!inside);
	ENGINE_CHECK(files >= 15 && objects >= 4 && scripts >= 3);
	all_pass(folder, 3);
	// Its scene and objects fit together, and the checker has nothing against its scripts.
	const auto settings = runtime::read_project_settings(folder);
	ENGINE_REQUIRE(static_cast<bool>(settings));
	const auto plan = package::plan_cook(folder, settings.value());
	ENGINE_CHECK(plan.ok());
	for (const auto& script : plan.script_findings)
		for (const auto& finding : script.checked.findings) engine::test::report_failure(__FILE__, __LINE__, script.path + ": " + finding.message);

	// The same with people for the boxes, by the steps of "Making it look right": the document's own lines and counts.
	const auto assets = root / "Samples" / "InteractionProof" / "Assets";
	for (const char* file : {"objects/mannequin.object", "Animation/Proof.animgraph"})
		for (const char* end : {"", ".meta"}) {
			fs::create_directories((folder / "Assets" / file).parent_path());
			fs::copy_file(assets / (std::string(file) + end), folder / "Assets" / (std::string(file) + end));
		}
	fs::create_directories(folder / "Assets" / "models");
	for (const char* file : {"Mannequin.glb", "Mannequin.glb.meta"}) fs::copy_file(shooter / "Assets" / "models" / file, folder / "Assets" / "models" / file);
	std::ifstream old(folder / "Scenes" / "room.scene", std::ios::binary);
	std::string scene;
	const auto told = [&](const std::string& start) { // "`ENGINE_SCENE 8 19 16`" of the steps.
		const auto at = doc.find("`" + start, doc.find("## Making it look right"));
		ENGINE_REQUIRE(at != std::string::npos);
		return doc.substr(at + 1, doc.find('`', at + 1) - at - 1);
	};
	for (std::string line; std::getline(old, line);) {
		if (line.starts_with("ENGINE_SCENE ")) line = told("ENGINE_SCENE ");
		if (line.starts_with("COMPONENTS ")) line = told("COMPONENTS ");
		bool out = false;
		for (const char* gone : {"ENTITY 15", "MESH 15", "ENTITY 17", "MESH 17"}) {
			ENGINE_CHECK_EQ(told(gone), std::string(gone));
			out = out || line.starts_with(std::string(gone) + " ");
		}
		if (!out) scene += line + "\n";
	}
	old.close();
	ENGINE_CHECK_EQ(std::ranges::count(looks, '\n'), std::ptrdiff_t(8));
	write(folder / "Scenes" / "room.scene", scene + looks);
	all_pass(folder, 3);
	fs::remove_all(folder);
}

ENGINE_TEST(no_pack_holds_a_test)
{
	for (const auto& project : {third_person, shooter}) {
		ENGINE_REQUIRE(!find_script_tests(project).value().empty());
		const auto settings = runtime::read_project_settings(project);
		ENGINE_REQUIRE(static_cast<bool>(settings));
		const auto plan = package::plan_cook(project, settings.value());
		ENGINE_CHECK(plan.ok() && !plan.files.empty());
		for (const auto& file : plan.files) {
			if (contains(file.path, "Tests/") || file.path.ends_with(".test")) engine::test::report_failure(__FILE__, __LINE__, file.path + " is in the pack");
		}
	}
}

// Every line of docs/SCRIPT_TESTS.md's first example and of its list of checks can be read.
ENGINE_TEST(the_examples_in_script_tests_md_are_read)
{
	std::ifstream in(root / "docs" / "SCRIPT_TESTS.md", std::ios::binary);
	const std::string doc((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
	std::size_t blocks = 0, checks = 0;
	for (auto at = doc.find("```test\n"); at != std::string::npos; at = doc.find("```test\n", at + 8)) {
		const auto end = doc.find("```", at + 8);
		ENGINE_REQUIRE(end != std::string::npos);
		for (const auto& test : parse_script_tests("docs/SCRIPT_TESTS.md", doc.substr(at + 8, end - at - 8))) {
			for (const auto& wrong : test.mistakes) engine::test::report_failure(__FILE__, __LINE__, "\"" + test.name + "\": line " + std::to_string(wrong.line) + ": " + wrong.message);
			checks += test.checks.size();
		}
		++blocks;
	}
	ENGINE_CHECK(blocks >= 2);
	ENGINE_CHECK(checks >= 20);
}

#if defined(GAMEENGINE_PROOF_PROJECT)
// Milestone 14, slice 2b: things used in a script test, by the lines an input file has.
ENGINE_TEST(a_script_test_uses_things)
{
	const engine::test::FlowProject flow("engine-script-tests-flow", GAMEENGINE_PROOF_PROJECT, GAMEENGINE_MANNEQUIN_FILE);
	const auto run = [&](const std::string& body) {
		const auto tests = parse_script_tests("Tests/t.test", "test \"t\"\n" + body);
		ENGINE_REQUIRE(tests.size() == 1);
		return run_script_test(flow.folder, tests[0]);
	};
	const auto good = run("tick 5: use \"chair\" sit\ntick 5: use \"bell\" ring as \"Ann\"\ntick 5: expect actor \"Ann\" refused is too_far\n"
	                      "tick 5: expect actor posture is sitting within 300 ticks\ntick 5: expect object \"chair\" spot is not out within 400 ticks\ntick 300: expect object \"bell\" rung is no\n");
	if (good.outcome != TestOutcome::Passed) std::fprintf(stderr, "%s\n", result_text(good).c_str());
	ENGINE_CHECK(good.outcome == TestOutcome::Passed);
	const auto failed = run("tick 5: use \"chair\" sit as \"Ann\"\ntick 6: use \"chair\" sit\ntick 9: expect actor posture is sitting\n");
	ENGINE_CHECK(failed.outcome == TestOutcome::Failed);
	ENGINE_CHECK(contains(result_text(failed), "Tests/t.test:4: tick 9: expected actor posture is sitting; it was \"standing\"; the last thing it was to do did not happen: in_use"));
	const auto mistake = run("tick 5: use \"chair\" stand\ntick 9: expect actor posture is sitting\n");
	ENGINE_CHECK(mistake.outcome == TestOutcome::Error);
	ENGINE_CHECK(contains(result_text(mistake), "Tests/t.test:2: mistake in the test: the object \"chair\" has no action 'stand': it has sit"));
	// An input file's own expect lines would not be the test's.
	write(flow.folder / "Tests/walk.txt", "tick 5: press MoveForward\ntick 6: expect actor posture is standing\n");
	const auto both = run("input \"Tests/walk.txt\"\ntick 9: expect actor posture is standing\n");
	ENGINE_CHECK(contains(result_text(both), "Tests/t.test:2: mistake in the test: Tests/walk.txt: line 2: a test has its expect lines itself"));
}
#endif
