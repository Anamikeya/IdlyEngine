// Object files (.object, Milestone 14, plan 2.1): the plan's own examples, every mistake with its line, `based_on`, and
// that the writer's text is read as the same data. The database's side is in asset_tests.cpp.

#include "engine/assets/asset_database.h"
#include "engine/assets/importers.h"
#include "engine/assets/object_file.h"
#include "engine/test/test.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

using namespace engine::assets;
using engine::ErrorCode;
using engine::Result;
using engine::fail;
namespace fs = std::filesystem;

namespace {

const fs::path examples = fs::path(GAMEENGINE_TEST_ASSETS_DIR) / "../../docs/evidence/m14-objects/Objects";

std::string read_text(const fs::path& path)
{
	std::ifstream in(path, std::ios::binary);
	ENGINE_REQUIRE(static_cast<bool>(in));
	return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Object files by path, as a database would give them.
struct Files {
	std::map<std::string, std::string> texts;

	Result<ObjectData> parse(const std::string& text) const
	{
		return parse_object(text, [this](const std::string& path) -> Result<std::shared_ptr<const ObjectData>> {
			const auto found = texts.find(path);
			if (found == texts.end()) {
				return fail(ErrorCode::NotFound, "there is no file " + path);
			}
			auto parsed = parse(found->second);
			if (!parsed) {
				return parsed.error();
			}
			return std::make_shared<const ObjectData>(std::move(parsed.value()));
		});
	}
};

ObjectData parsed(const std::string& text, const Files& files = {})
{
	auto object = files.parse(text);
	if (!object) {
		std::fprintf(stderr, "%s\n", object.error().message.c_str());
	}
	ENGINE_REQUIRE(static_cast<bool>(object));
	return std::move(object.value());
}

// The text is refused, at this line, and the message has these words.
void refused(const std::string& text, int line, const std::string& words, const Files& files = {})
{
	const auto object = files.parse(text);
	const std::string message = object ? "accepted" : object.error().message;
	const std::string start = "Invalid object: line " + std::to_string(line) + ": ";
	if (message.rfind(start, 0) != 0 || message.find(words) == std::string::npos) {
		std::fprintf(stderr, "---\n%s---\ngave: %s\nand not: %s...%s\n", text.substr(0, 2000).c_str(), message.c_str(), start.c_str(), words.c_str());
		ENGINE_CHECK(false);
		return;
	}
	ENGINE_CHECK(object.error().code == ErrorCode::ParseError);
}

// Lines 1 to 8, enough for most actions; what a case adds begins on line 9.
const std::string base = "ENGINE_OBJECT 1\n"
						 "name \"Box\"\n"
						 "state lid shut open\n"
						 "state lock free set\n"
						 "part lid_part \"Lid\"\n"
						 "point front at 0 0 1 yaw 180\n"
						 "point side at 1 0 0\n"
						 "point grip on lid_part at 0 1 0\n";
const std::string head = "ENGINE_OBJECT 1\nname \"Box\"\n";
// An action that is right, on lines 9 to 13.
const std::string open_action = "action open \"Open\"\n  when lid shut\n  stand front\n  enter reach\n  hand any grip\n";
const std::string character = "ENGINE_OBJECT 1\ncharacter \"Hero\"\nupper_body \"spine\"\nmirror \".L\" \".R\"\n"
							  "arm left \"up.L\" \"fore.L\" \"hand.L\" bend 1 0 0 palm 0 0.1 0 fingers 0 1 0 faces 1 0 0\n";

} // namespace

ENGINE_TEST(the_plans_examples_are_read)
{
	const ObjectData drawer = parsed(read_text(examples / "drawer.object"));
	ENGINE_CHECK_EQ(drawer.name, std::string("Drawer"));
	ENGINE_CHECK(!drawer.character);
	ENGINE_REQUIRE(drawer.states.size() == 2);
	ENGINE_CHECK((drawer.states[0].values == std::vector<std::string>{"closed", "open"}));
	ENGINE_REQUIRE(drawer.part("tray") != nullptr);
	ENGINE_CHECK_EQ(drawer.part("tray")->child, std::string("Tray"));
	ENGINE_CHECK(drawer.part("self") == nullptr);
	ENGINE_REQUIRE(drawer.poses.size() == 2);
	ENGINE_CHECK((drawer.poses[1].at == ObjectVector{0, 0, 0.30}));
	ENGINE_CHECK_EQ(drawer.poses[1].time, 0.4);
	ENGINE_REQUIRE(drawer.point("front") != nullptr);
	ENGINE_CHECK((drawer.point("front")->rotation == std::optional<ObjectVector>(ObjectVector{0, 180, 0})));
	ENGINE_CHECK_EQ(drawer.point("front")->part, std::string("tray"));
	ENGINE_CHECK(!drawer.point("grip")->rotation);
	ENGINE_REQUIRE(drawer.place("inside") != nullptr);
	ENGINE_CHECK_EQ(drawer.place("inside")->when.size(), std::size_t{1});
	const ObjectAction* open = drawer.action("open");
	ENGINE_REQUIRE(open != nullptr);
	ENGINE_CHECK(open->kind == ObjectAction::Kind::Once && open->enter_reach && open->enter.empty() && !open->hands_only);
	ENGINE_CHECK((open->from == std::vector<std::string>{"standing"}));
	ENGINE_CHECK_EQ(open->when.size(), std::size_t{2});
	ENGINE_REQUIRE(open->sets.size() == 1);
	ENGINE_CHECK(open->sets[0].at.touch && open->sets[0].to == (ObjectValue{"drawer", "open"}));
	ENGINE_CHECK_EQ(drawer.action("try")->say, std::string("It is locked."));

	const ObjectData chair = parsed(read_text(examples / "chair.object"));
	const ObjectAction* sit = chair.action("sit");
	ENGINE_REQUIRE(sit != nullptr);
	ENGINE_CHECK(sit->kind == ObjectAction::Kind::Stay);
	ENGINE_CHECK_EQ(sit->first, std::string("pull"));
	ENGINE_CHECK((sit->stand == std::vector<std::string>{"front", "left", "right"}) && sit->exit == sit->stand);
	ENGINE_CHECK_EQ(sit->hold, std::string("seat"));
	ENGINE_CHECK_EQ(sit->posture, std::string("sitting"));
	ENGINE_CHECK(!sit->sets[0].at.touch && sit->sets[0].at.seconds == 0.9);
	ENGINE_CHECK((sit->after == std::vector<ObjectValue>{{"spot", "out"}}));

	const ObjectData table = parsed(read_text(examples / "table.object"));
	ENGINE_REQUIRE(table.action("sit") != nullptr && table.action("sit")->when.size() == 1);
	ENGINE_CHECK(table.action("sit")->when[0].kind == ObjectCondition::Kind::Clear);
	ENGINE_CHECK((table.action("sit")->when[0].size == ObjectVector{0.5, 0.28, 0.4}));

	const ObjectData folder = parsed(read_text(examples / "folder.object"));
	ENGINE_CHECK((folder.tags == std::vector<std::string>{"paper"}));
	ENGINE_CHECK_EQ(folder.shows.size(), std::size_t{2});
	ENGINE_CHECK_EQ(folder.pages.size(), std::size_t{2});
	ENGINE_CHECK_EQ(folder.carries.size(), std::size_t{3});
	ENGINE_CHECK((folder.size == std::optional<ObjectVector>(ObjectVector{0.24, 0.02, 0.32})));
	const ObjectAction* take = folder.action("take");
	ENGINE_REQUIRE(take != nullptr && take->take.has_value());
	ENGINE_CHECK(take->take->hand == ObjectHand::Any && take->take->at.touch && take->hands_only && take->reach == std::optional<double>(0.9));
	ENGINE_CHECK(folder.action("put")->put.has_value());
	ENGINE_CHECK(folder.action("read")->read && folder.action("read")->hold_at_chest);

	const ObjectData mannequin = parsed(read_text(examples / "mannequin.object"));
	ENGINE_REQUIRE(mannequin.character.has_value());
	const ObjectCharacter& c = *mannequin.character;
	ENGINE_CHECK_EQ(mannequin.name, std::string("Mannequin"));
	ENGINE_REQUIRE(c.left_arm.has_value());
	ENGINE_CHECK_EQ(c.left_arm->hand, std::string("DEF-hand.L"));
	ENGINE_CHECK((c.left_arm->palm == ObjectVector{0.032, 0.092, 0.005}));
	ENGINE_CHECK_EQ(c.reaches.size(), std::size_t{3});
	ENGINE_CHECK(c.reaches[1].clip == "PickUp_Table" && c.reaches[1].hand == ObjectHand::Left && c.reaches[1].touch == 0.28);
	ENGINE_REQUIRE(c.postures.size() == 2);
	ENGINE_CHECK_EQ(c.postures[0].camera, 1.15);

	// Each one written and read again is the same, and the text of a text of it does not change.
	const Files files{{{"chair.object", read_text(examples / "chair.object")}}};
	const ObjectData stool = parsed(read_text(examples / "stool.object"), files);
	for (const ObjectData* object : {&drawer, &chair, &table, &folder, &mannequin, &stool}) {
		const std::string text = write_object(*object);
		const ObjectData again = parsed(text);
		ENGINE_CHECK(again == *object);
		ENGINE_CHECK_EQ(write_object(again), text);
		ENGINE_CHECK(static_cast<bool>(validate_object(*object)));
	}
}

// Every line and option of the format in one file, which none of the examples has.
ENGINE_TEST(everything_the_format_has_is_written_and_read_again)
{
	const std::string text = "ENGINE_OBJECT 1\n"
							 "name \"A \\\"quoted\\\" \\\\ name\" # a comment with \"quotes\n"
							 "\n"
							 "state a x y z\r\n"
							 "part one \"Child One\" collide hull model \"models/./one.glb\"\n"
							 "part two \"Two\" collide box\n"
							 "pose one a y rot 0 90 0 at 1 2 3 time 2\n"
							 "show two a x\n"
							 "show two a z\n"
							 "point p at 0.1 -2 3e-2 rot 10 20 30 on one\n"
							 "point q at 0 0 0\n"
							 "place shelf size 1 1 1 at 0 1 0 yaw 45 on two when a x\n"
							 "carry hand at 0 0 0\n"
							 "size 1 2 3\n"
							 "tag cup\n"
							 "tag dish\n"
							 "page \"Line one\\nline two\"\n"
							 "page image \"pages/two.png\"\n"
							 "action wash \"Wash\"\n"
							 "  kind once\n"
							 "  when holding cup lid off and actor hands dirty and holding key\n"
							 "  from standing kneeling\n"
							 "  uses body\n"
							 "  stand p q\n"
							 "  hold q\n"
							 "  enter \"Wash\"\n"
							 "  hand left p q from 0.5 to 1.5\n"
							 "  hand right q\n"
							 "  set a y at 0.25\n"
							 "  set held lid on at 1\n"
							 "  set actor hands clean at 2\n"
							 "  say \"Clean.\"\n"
							 "action keep \"Keep\"\n"
							 "  kind stay\n"
							 "  uses hands\n"
							 "  read\n"
							 "  after a x\n";
	const ObjectData object = parsed(text);
	ENGINE_CHECK_EQ(object.name, std::string("A \"quoted\" \\ name"));
	ENGINE_CHECK_EQ(object.parts[0].model, std::string("models/one.glb"));
	ENGINE_CHECK(object.parts[0].collide == ObjectCollide::Hull);
	ENGINE_CHECK_EQ(object.pages[0].text, std::string("Line one\nline two"));
	ENGINE_CHECK_EQ(object.pages[1].image, std::string("pages/two.png"));
	ENGINE_CHECK((object.point("p")->rotation == std::optional<ObjectVector>(ObjectVector{10, 20, 30})));
	const ObjectAction& wash = *object.action("wash");
	ENGINE_CHECK_EQ(wash.when[0].tag, std::string("cup"));
	ENGINE_CHECK(wash.when[0].when == (ObjectValue{"lid", "off"}) && wash.when[2].when == ObjectValue{});
	ENGINE_CHECK(wash.sets[1].of == ObjectSet::Of::Held && wash.sets[2].of == ObjectSet::Of::Actor);
	ENGINE_REQUIRE(wash.hands.size() == 2 && wash.hands[0].times.has_value());
	ENGINE_CHECK_EQ((*wash.hands[0].times)[1], 1.5);
	const ObjectData again = parsed(write_object(object));
	ENGINE_CHECK(again == object);
}

// Slice 3b: one hand, or the other at its own points where that one is not free.
ENGINE_TEST(a_hand_line_names_the_other_hand_too)
{
	const std::string start = "ENGINE_OBJECT 1\nname \"Switch\"\npoint front at 0 0 1\npoint back at 0 0 -1\npoint p at 0 1 0\npoint q at 0 1 0\naction on \"On\"\n  stand front back\n";
	const ObjectData object = parsed(start + "  hand right p q or left q p from 0.5 to 1.5\n");
	const auto& hand = object.actions[0].hands[0];
	ENGINE_CHECK(hand.hand == ObjectHand::Right && (hand.points == std::vector<std::string>{"p", "q"}) && (hand.other == std::vector<std::string>{"q", "p"}) && hand.times.has_value());
	const ObjectData again = parsed(write_object(object));
	ENGINE_CHECK(again == object);
	refused(start + "  hand any p or left q\n", 9, "or is for one hand line of left or right");
	refused(start + "  hand left p or left q\n", 9, "after or comes the other hand");
	refused(start + "  hand left p or any q\n", 9, "after or comes the other hand");
	refused(start + "  hand left p or right\n", 9, "expected a point");
	refused(start + "  hand left p or right nowhere\n", 9, "nowhere");
	refused(start + "  hand left p q or right p\n", 9, "the other hand needs as many points as the first");
	refused(start + "  hand left p or right q\n  hand right q\n", 9, "or is for one hand line of left or right");
	refused("ENGINE_OBJECT 1\nname \"A\"\nstate at a b\n", 3, "a state cannot be called at");
	refused("ENGINE_OBJECT 1\nname \"A\"\npoint or at 0 0 0\n", 3, "or");
}

ENGINE_TEST(a_file_that_is_no_object_file_says_so)
{
	refused("", 1, "the file is empty");
	refused("# nothing\n\n", 1, "the file is empty");
	refused("ENGINE_MATERIAL 1\n", 1, "the first line must be ENGINE_OBJECT 1, found 'ENGINE_MATERIAL'");
	refused("\n# later\nname \"Box\"\n", 3, "the first line must be ENGINE_OBJECT 1, found 'name'");
	refused("ENGINE_OBJECT 2\n", 1, "found version '2'");
	refused("ENGINE_OBJECT 1\n", 1, "the file has no name");
	refused("ENGINE_OBJECT 1\nstate a b c\n", 2, "the file has no name");
	std::string big = head;
	while (big.size() < 70000) {
		big += "# " + std::string(97, 'x') + "\n";
	}
	refused(big, 658, "larger than 64 KiB");
}

ENGINE_TEST(a_line_that_is_written_wrong_says_how_it_goes)
{
	const std::pair<const char*, const char*> cases[] = {
		{"colour red\n", "unknown line 'colour'; the lines are based_on, name"},
		{"stand front\n", "unknown line 'stand': it belongs after an action line"},
		{"ENGINE_OBJECT 1\n", "unknown line 'ENGINE_OBJECT'"},
		{"name \"Two\"\n", "the name is already on line 2"},
		{"state\n", "expected a name, found the end of the line; the line goes: state <name> <value> <value>..."},
		{"state a\n", "expected a value, found the end of the line"},
		{"state \"a\" b c\n", "expected a name, found \"a\""},
		{"part p Tray\n", "expected the child's name in quotes, found 'Tray'; the line goes: part <name>"},
		{"part p \"\"\n", "found empty quotes"},
		{"part p \"Tray\n", "a \" is not closed"},
		{"part p \"Tray\\q\"\n", "\\ goes before"},
		{"part p \"Tray\" collide round\n", "expected box, hull or none, found 'round'"},
		{"part p \"Tray\" model \"../up.glb\"\n", "root"},
		{"part p \"Tray\" model \"a.glb\" model \"b.glb\"\n", "'model' is there twice"},
		{"pose self a b\n", "'at' is missing"},
		{"pose self a b at 1 2\n", "expected a number for at, found the end of the line"},
		{"pose self a b at 1 2 x\n", "expected a number for at, found 'x'"},
		{"pose self a b at 1 2 inf\n", "expected a number for at, found 'inf'"},
		{"pose self a b at 1 2 3 4\n", "expected at, rot and time, found '4'"},
		{"show self a\n", "expected a value of the state 'a', found the end of the line"},
		{"show self a b c\n", "expected the end of the line, found 'c'"},
		{"point p at 0 0 0 yaw 1 rot 1 2 3\n", "yaw d is rot 0 d 0: give one of the two"},
		{"point p at 0 0 0 size 1 1 1\n", "expected on, at, yaw and rot, found 'size'"},
		{"place p at 0 0 0\n", "'size' is missing"},
		{"place p at 0 0 0 size 1 1 1 when\n", "expected a state, found the end of the line"},
		{"carry foot at 0 0 0\n", "expected hand, chest or view, found 'foot'"},
		{"size 1 1\n", "expected a number for the size"},
		{"tag\n", "expected a word"},
		{"page Hello\n", "expected the page's text in quotes, found 'Hello'"},
		{"page image \"C:/x.png\"\n", ""},
		{"action open\n", "expected its text in quotes"},
		{"based_on \"a.object\"\n", "based_on must be the first line after ENGINE_OBJECT 1"},
		{"character \"Hero\"\n", "character must be the first line"},
		{"posture sitting camera 1 cone 1 pitch 1\n", "'posture' is for a character's file"},
	};
	for (const auto& [line, words] : cases) {
		if (std::string(line).starts_with("character")) {
			refused(head + line, 3, "already on line 2");
		} else {
			refused(head + line, 3, words);
		}
	}
	refused("ENGINE_OBJECT 1\nstate a b c\ncharacter \"Hero\"\n", 3, "character must be the first line");
}

ENGINE_TEST(what_an_object_says_of_itself_is_checked)
{
	const std::pair<const char*, const char*> cases[] = {
		// Names.
		{"state 2nd a b\n", "state '2nd': this cannot be a name"},
		{"state self a b\n", "state 'self': this cannot be a name"},
		{"state held a b\n", "cannot be a name"},
		{"state actor a b\n", "cannot be a name"},
		{"state holding a b\n", "cannot be a name"},
		{"state clear a b\n", "cannot be a name"},
		{"state var a b\n", "cannot be a name"},
		{"state s one self\n", "value 'self': this cannot be a name"},
		{"part self \"Tray\"\n", "part 'self': this cannot be a name"},
		{"tag a-b\n", "tag 'a-b': this cannot be a name"},
		// States and parts.
		{"state s one\n", "state 's': a state has 2 to 8 values; found 1"},
		{"state s a b c d e f g h i\n", "a state has 2 to 8 values; found 9"},
		{"state s a b a\n", "state 's': the value 'a' is there twice"},
		{"state lid a b\n", "this state is already on line 3"},
		{"part lid_part \"Other\"\n", "this part is already on line 5"},
		{"part other \"Lid\"\n", "part 'other': part 'lid_part' already is the child \"Lid\""},
		{"part other \"Other\" model \"a.png\"\n", "part 'other': \"a.png\" is not a model"},
		// Poses and shows.
		{"pose tray lid open at 0 0 0\n", "pose: unknown part 'tray'; the parts are self, lid_part"},
		{"pose lid_part door open at 0 0 0\n", "pose 'lid_part': unknown state 'door'; the states are lid and lock"},
		{"pose lid_part lid ajar at 0 0 0\n", "state 'lid' has no value 'ajar'; its values are shut and open"},
		{"pose lid_part lid open at 0 0 0 time -1\n", "time is -1; it must be from 0 to 60"},
		{"pose lid_part lid open at 0 2000 0\n", "at is 2000; it must be from -1000 to 1000"},
		{"pose lid_part lid open at 0 0 0 rot 0 361 0\n", "rot is 361"},
		{"show tray lid open\n", "show: unknown part 'tray'"},
		{"show lid_part lid ajar\n", "has no value 'ajar'"},
		// Points and places.
		{"point front at 0 0 0\n", "this point is already on line 6"},
		{"point p on tray at 0 0 0\n", "point 'p': unknown part 'tray'"},
		{"place shelf on tray at 0 0 0 size 1 1 1\n", "place 'shelf': unknown part 'tray'"},
		{"place shelf at 0 0 0 size 1 0 1\n", "place 'shelf': a size is three numbers above 0"},
		{"place shelf at 0 0 0 size 1 1 1 when lid ajar\n", "has no value 'ajar'"},
		{"place shelf at 0 0 0 size 1 1 1 when self free\n", "asks only for the object's own states"},
		{"place shelf at 0 0 0 size 1 1 1 when lid open and lid shut\n", "this can never be: 'lid' cannot be 'open' and 'shut' at once"},
		// Things that are held, and pages.
		{"size 1 -1 1\n", "size: a size is three numbers above 0, at most 1000 (metres); found -1"},
		{"page image \"a.txt\"\n", "page: \"a.txt\" is not a picture"},
	};
	for (const auto& [line, words] : cases) {
		refused(base + line, 9, words);
	}
	refused(base + "pose lid_part lid open at 0 0 0\npose lid_part lid open at 1 0 0\n", 10, "this pose is already on line 9");
	refused(base + "pose lid_part lid open at 0 0 0\npose lid_part lock set at 1 0 0\n", 10, "state 'lid' already moves this part");
	refused(base + "show self lid open\nshow self lid open\n", 10, "already on line 9");
	refused(base + "show self lid open\nshow self lock set\n", 10, "state 'lid' already shows this part");
	refused(base + "place a at 0 0 0 size 1 1 1\nplace a at 0 0 0 size 1 1 1\n", 10, "this place is already on line 9");
	refused(base + "carry hand at 0 0 0\ncarry hand at 0 0 0\n", 10, "this carry is already on line 9");
	refused(base + "size 1 1 1\nsize 1 1 1\n", 10, "the size is already on line 9");
	refused(base + "tag a\ntag a\n", 10, "this tag is already on line 9");
}

ENGINE_TEST(an_action_that_cannot_work_is_refused)
{
	// The lines of one action; its first line is line 9, and the mistake is on the given one.
	struct Case {
		const char* lines;
		int line;
		const char* words;
	};
	const Case cases[] = {
		// The lines themselves.
		{"action a \"A\"\n  jump 3\n", 10, "unknown line 'jump'; the lines of an action are kind, when"},
		{"action a \"A\"\n  state b c d\n", 10, "'state' is not a line of an action; the object's own lines come before its first action"},
		{"action a \"A\"\n  stand front\n  stand side\n", 11, "'stand' of this action is already on line 10"},
		{"action a \"A\"\n  kind twice\n", 10, "expected once, stay, take or put, found 'twice'"},
		{"action a \"A\"\n  uses feet\n", 10, "expected body or hands, found 'feet'"},
		{"action a \"A\"\n  when lid\n", 10, "expected a value of the state 'lid'"},
		{"action a \"A\"\n  when lid shut or lock set\n", 10, "expected 'and', found 'or'"},
		{"action a \"A\"\n  when self\n", 10, "expected self free or self held"},
		{"action a \"A\"\n  when var met_anna yes\n", 10, "needs Milestone 15"},
		{"action a \"A\"\n  when clear 0 0 0\n", 10, "expected 'size'"},
		{"action a \"A\"\n  enter Sit\n", 10, "expected a clip's name in quotes, found 'Sit'; the line goes: enter \"<clip>\" or enter reach"},
		{"action a \"A\"\n  hand both grip\n", 10, "expected left, right or any, found 'both'"},
		{"action a \"A\"\n  hand left grip from 1\n", 10, "expected 'to'"},
		{"action a \"A\"\n  set lid open\n", 10, "expected 'at'"},
		{"action a \"A\"\n  set lid open at once\n", 10, "expected a number for the seconds (or touch), found 'once'"},
		{"action a \"A\"\n  hold_at belly\n", 10, "expected 'chest', found 'belly'"},
		{"action a \"A\"\n  read all\n", 10, "expected the end of the line, found 'all'"},
		{"action self \"A\"\n  uses hands\n", 9, "action 'self': this cannot be a name"},
		{"action a \"A\"\n  uses hands\naction a \"B\"\n", 11, "the action 'a' is already on line 9"},
		// Names it does not have.
		{"action a \"A\"\n  stand front back\n", 10, "action 'a': unknown point 'back'; the points are front, side and grip"},
		{"action a \"A\"\n  stand front\n  hold seat\n", 11, "unknown point 'seat'"},
		{"action a \"A\"\n  kind stay\n  stand front\n  exit back\n", 12, "unknown point 'back'"},
		{"action a \"A\"\n  stand front\n  hand any knob\n", 11, "unknown point 'knob'"},
		{"action a \"A\"\n  stand front\n  when door open\n", 11, "unknown state 'door'; the states are lid and lock"},
		{"action a \"A\"\n  stand front\n  set door open at 0\n", 11, "unknown state 'door'"},
		{"action a \"A\"\n  stand front\n  set lid ajar at 0\n", 11, "has no value 'ajar'"},
		{"action a \"A\"\n  kind stay\n  uses hands\n  after lid ajar\n", 12, "has no value 'ajar'"},
		{"action a \"A\"\n  stand front\n  first b\n", 11, "first names the unknown action 'b'; the actions are a"},
		// What can never be offered.
		{"action a \"A\"\n  stand front\n  when lid open and lid shut\n", 11, "this can never be: 'lid' cannot be 'open' and 'shut' at once"},
		{"action a \"A\"\n  stand front\n  when self free and self held\n", 11, "this can never be: self cannot be free and held at once"},
		{"action a \"A\"\n  stand front\n  when actor hands dirty and actor hands clean\n", 11, "this can never be: 'hands'"},
		{"action a \"A\"\n  stand front\n  when lid open and lid open\n", 11, "a condition is there twice"},
		{"action a \"A\"\n  uses hands\n  when self held\n", 11, "needs a line: carry hand at"},
		{"action a \"A\"\n  enter \"Clip\"\n", 9, "it uses the body and says no point to stand on"},
		// The body.
		{"action a \"A\"\n  kind stay\n  stand front\n", 10, "a stay that uses the body needs a way out; add a line: exit <point>..."},
		{"action a \"A\"\n  uses hands\n  stand front\n", 11, "stand moves the body, and this action uses hands only"},
		{"action a \"A\"\n  kind stay\n  uses hands\n  exit front\n", 12, "exit moves the body"},
		{"action a \"A\"\n  uses hands\n  hold front\n", 11, "hold moves the body"},
		{"action a \"A\"\n  uses hands\n  posture sitting\n", 11, "posture moves the body"},
		{"action a \"A\"\n  stand front\n  reach 1\n", 11, "reach <metres> is for an action that uses hands"},
		{"action a \"A\"\n  uses hands\n  reach 0\n", 11, "reach is 0; it must be above 0"},
		{"action a \"A\"\n  stand front\n  from standing standing\n", 11, "the posture 'standing' is there twice"},
		{"action a \"A\"\n  stand front\n  exit side\n", 11, "exit is for an action of kind stay"},
		{"action a \"A\"\n  stand front\n  loop \"Clip\"\n", 11, "loop is for an action of kind stay"},
		{"action a \"A\"\n  stand front\n  leave \"Clip\"\n", 11, "leave is for an action of kind stay"},
		{"action a \"A\"\n  stand front\n  posture sitting\n", 11, "posture is for an action of kind stay"},
		{"action a \"A\"\n  stand front\n  after lid open\n", 11, "after is for an action of kind stay"},
		{"action a \"A\"\n  stand front\n  read\n", 11, "read is for an action of kind stay"},
		{"action a \"A\"\n  uses hands\n  kind stay\n  read\n", 12, "read has nothing to show; add a line: page"},
		// Before it.
		{"action a \"A\"\n  stand front\n  first a\n", 11, "an action cannot be done before itself"},
		{"action a \"A\"\n  stand front\n  first b\naction b \"B\"\n  stand front\n  first c\naction c \"C\"\n  stand front\n", 11, "'b' has a first itself"},
		{"action a \"A\"\n  stand front\n  first b\naction b \"B\"\n  kind stay\n  uses hands\n", 11, "'b' is of kind stay; only one of kind once can come before"},
		// Hands and clips.
		{"action a \"A\"\n  stand front\n  enter reach\n", 11, "enter reach needs to know for what; add a line: hand any <point>"},
		{"action a \"A\"\n  stand front side\n  hand any grip front side\n", 11, "hand names 3 points and stand 2"},
		{"action a \"A\"\n  stand front\n  hand left grip\n  hand left side\n", 12, "one for left and one for right"},
		{"action a \"A\"\n  stand front\n  hand any grip\n  hand left side\n", 12, "one for left and one for right"},
		{"action a \"A\"\n  stand front\n  hand left grip\n  hand right side\n  hand any side\n", 13, "at most two hand lines"},
		{"action a \"A\"\n  stand front\n  hand any grip from 2 to 1\n", 11, "from 2 to 1 is no span of time"},
		// What it changes.
		{"action a \"A\"\n  stand front\n  enter \"Clip\"\n  set lid open at touch\n", 12, "at touch needs the line: enter reach"},
		{"action a \"A\"\n  stand front\n  set lid open at -1\n", 11, "the time is -1"},
		{"action a \"A\"\n  stand front\n  set lid open at 1\n  set lid shut at 1\n", 12, "'lid' is set twice at one time"},
		{"action a \"A\"\n  stand front\n  set held lid open at 1\n", 11, "ask for it: when holding <tag>"},
		{"action a \"A\"\n  kind stay\n  uses hands\n  after lid open\n  after lid shut\n", 13, "'lid' has two after lines"},
		// Taking and putting down.
		{"action a \"A\"\n  uses hands\n  kind take\n", 11, "a thing that is taken needs a size line"},
		{"action a \"A\"\n  uses hands\n  kind put\n", 11, "needs a line: carry hand at"},
		{"action a \"A\"\n  uses hands\n  take any at 0\n", 11, "take is for an action of kind take"},
		{"action a \"A\"\n  uses hands\n  put at 0\n", 11, "put is for an action of kind put"},
		{"action a \"A\"\n  uses hands\n  kind stay\n  hold_at chest\n", 12, "hold_at chest needs a line: carry chest"},
	};
	for (const Case& c : cases) {
		refused(base + c.lines, c.line, c.words);
	}
	// With what a held thing needs: lines 9 to 11.
	const std::string held = base + "size 1 1 1\ncarry hand at 0 0 0\ncarry chest at 0 0 0\n";
	refused(held + "action a \"A\"\n  uses hands\n  kind take\n", 14, "needs a line: take <left, right or any> at");
	refused(held + "action a \"A\"\n  uses hands\n  kind put\n", 14, "needs a line: put at");
	refused(held + "action a \"A\"\n  uses hands\n  kind take\n  take any at 0\n  when self held\n", 16, "what is taken is not held yet");
	refused(held + "action a \"A\"\n  uses hands\n  kind put\n  put at 0\n  when self free\n", 16, "what is put down is held");
	refused(held + "action a \"A\"\n  uses hands\n  kind put\n  put at 0\n", 14, "only what is in the hand can be put down; ask for it: when self held");
	refused(held + "action a \"A\"\n  uses hands\n  kind put\n  put at 0\n  when lid open\n", 14, "ask for it: when self held");
	(void)parsed(held + "action a \"A\"\n  uses hands\n  kind put\n  put at 0\n  when self held\n");
	refused(held + "action a \"A\"\n  uses hands\n  kind take\n  take any at touch\n", 15, "at touch needs the line: enter reach");
	refused(held + "action a \"A\"\n  uses hands\n  hold_at chest\n", 14, "ask for it: when self held");
	std::string postures = base + "action a \"A\"\n  uses hands\n  from";
	for (int i = 0; i < 17; ++i) {
		postures += " p" + std::to_string(i);
	}
	refused(postures + "\n", 11, "from names 1 to 16 postures");
	(void)parsed(base + open_action);
}

ENGINE_TEST(the_limits_name_the_line_that_passes_them)
{
	const auto many = [](int count, const std::string& before, const std::string& after) {
		std::string text = head;
		for (int i = 0; i < count; ++i) {
			text += before + std::to_string(i) + after;
		}
		return text;
	};
	(void)parsed(many(16, "state s", " a b\n"));
	refused(many(17, "state s", " a b\n"), 19, "too many states: at most 16");
	const auto parts = [](int count) {
		std::string text = head;
		for (int i = 0; i < count; ++i) {
			text += "part p" + std::to_string(i) + " \"P" + std::to_string(i) + "\"\n";
		}
		return text;
	};
	(void)parsed(parts(32));
	refused(parts(33), 35, "too many parts: at most 32");
	(void)parsed(many(64, "point p", " at 0 0 0\n"));
	refused(many(65, "point p", " at 0 0 0\n"), 67, "too many points: at most 64");
	refused(many(33, "place p", " at 0 0 0 size 1 1 1\n"), 35, "too many places: at most 32");
	refused(many(17, "tag t", "\n"), 19, "too many tags: at most 16");
	(void)parsed(many(32, "page \"", "\"\n"));
	refused(many(33, "page \"", "\"\n"), 35, "too many pages: at most 32");
	(void)parsed(many(32, "action a", " \"A\"\n uses hands\n"));
	refused(many(33, "action a", " \"A\"\n uses hands\n"), 67, "too many actions: at most 32");
	refused(head + "state " + std::string(65, 'a') + " b c\n", 3, "at most 64 bytes");
	(void)parsed(head + "state " + std::string(64, 'a') + " b c\n");
	std::string sets = head + "state s a b\naction a \"A\"\n uses hands\n";
	for (int i = 0; i < 17; ++i) {
		sets += " set s a at " + std::to_string(i) + "\n";
	}
	refused(sets, 22, "at most 16 set lines");
	std::string conditions = head + "action a \"A\"\n uses hands\n when holding t0";
	for (int i = 1; i < 9; ++i) {
		conditions += " and holding t" + std::to_string(i);
	}
	refused(conditions + "\n", 5, "a when has at most 8 conditions");
	refused(head + "page \"" + std::string(8193, 'x') + "\"\n", 3, "1 to 8192 bytes");
	refused(head + "action a \"" + std::string(257, 'x') + "\"\n", 3, "1 to 256 bytes");
}

ENGINE_TEST(a_characters_file_is_checked)
{
	(void)parsed(character);
	const std::pair<const char*, const char*> cases[] = {
		{"point p at 0 0 0\n", "'point' is not for a character's file"},
		{"action a \"A\"\n", "'action' is not for a character's file"},
		{"upper_body \"chest\"\n", "upper_body is already on line 3"},
		{"mirror \"l\" \"r\"\n", "mirror is already on line 4"},
		{"arm right \"a\" \"b\" \"c\"\n", "only the left arm is written; the right one is made by mirroring it"},
		{"arm left \"a.L\" \"b.L\" \"c.L\"\n", "the arm is already on line 5"},
		{"reach low 0 to 0.7 \"Clip\" any touch 0.4\n", "expected left or right, found 'any'"},
		{"reach low 0.7 to 0.7 \"Clip\" left touch 0.4\n", "reach 'low': 0.7 to 0.7 is no range of heights"},
		{"reach low -1 to 0.7 \"Clip\" left touch 0.4\n", "the low end is -1"},
		{"reach low 0 to 1 \"Clip\" left touch 0\nreach mid 0.9 to 2 \"Clip\" left touch 0\n", "its heights overlap those of 'low'"},
		{"reach low 0 to 1 \"Clip\" left touch 0\nreach low 1 to 2 \"Clip\" left touch 0\n", "this reach is already on line 6"},
		{"posture sitting camera 1 cone 400 pitch 60\n", "posture 'sitting': cone is 400; it must be from 0 to 360"},
		{"posture sitting camera 1 cone 100\n", "'pitch' is missing"},
		{"posture self camera 1 cone 100 pitch 60\n", "posture 'self': this cannot be a name"},
		{"reach low 0 to 1001 \"Clip\" left touch 0\n", "the high end is 1001"},
		{"reach low 0 to 1 Clip left touch 0\n", "found 'Clip'"},
		{"name \"Box\"\n", "the name is already on line 2"},
		{"state hands clean\n", "a state has 2 to 8 values"},
	};
	for (const auto& [lines, words] : cases) {
		const bool second = std::string(lines).find("\nreach") != std::string::npos;
		refused(character + lines, second ? 7 : 6, words);
	}
	// The leg (slice 2b).
	const std::string leg = "leg left \"thigh.L\" \"shin.L\" \"foot.L\" \"toe.L\" bend -1 0 0 stand \"Idle\"\n";
	const ObjectData walker = parsed(character + leg);
	ENGINE_REQUIRE(walker.character->left_leg.has_value());
	ENGINE_CHECK(walker.character->left_leg->foot == "foot.L" && walker.character->left_leg->stand == "Idle" && (walker.character->left_leg->bend == ObjectVector{-1, 0, 0}));
	ENGINE_CHECK(parsed(write_object(walker)) == walker);
	refused(character + leg + leg, 7, "the leg is already on line 6");
	refused(character + "leg right \"thigh.R\" \"shin.R\" \"foot.R\" \"toe.R\" bend -1 0 0 stand \"Idle\"\n", 6, "only the left leg is written; the right one is made by mirroring it");
	refused(character + "leg left \"thigh.L\" \"shin.L\" \"foot.L\" \"toe.L\" stand \"Idle\"\n", 6, "'bend' is missing");
	refused(character + "leg left \"thigh.L\" \"shin.L\" \"foot.L\" \"toe.L\" bend -1 0 0\n", 6, "'stand' is missing");
	refused(character + "leg left \"thigh.L\" \"shin.L\" \"foot.L\" \"toe.L\" bend 0 0 0 stand \"Idle\"\n", 6, "bend is a direction and cannot be 0 0 0");
	refused(character + "leg left \"thigh\" \"shin.L\" \"foot.L\" \"toe.L\" bend -1 0 0 stand \"Idle\"\n", 6, "has no \".L\" in its name");
	refused(character + "leg left \"thigh.L\" \"shin.L\" \"shin.L\" \"toe.L\" bend -1 0 0 stand \"Idle\"\n", 6, "joints are");
	refused("ENGINE_OBJECT 1\ncharacter \"Hero\"\n" + leg, 3, "mirror");
	const std::string bare = "ENGINE_OBJECT 1\ncharacter \"Hero\"\n";
	const std::string arm = "arm left \"up.L\" \"fore.L\" \"hand.L\" bend 1 0 0 palm 0 0.1 0 fingers 0 1 0 faces 1 0 0\n";
	refused(bare + arm, 3, "an arm needs a line: upper_body");
	refused(bare + arm + "upper_body \"spine\"\n", 3, "the right arm is made by mirroring; add a line: mirror");
	refused(bare + "upper_body \"spine\"\nmirror \".l\" \".r\"\n" + arm, 5, "the joint \"up.L\" has no \".l\" in its name");
	refused(bare + "mirror \".L\" \".L\"\n", 3, "it needs two different texts");
	refused(bare + "reach low 0 to 1 \"Clip\" left touch 0\n", 3, "reaching needs an arm");
	refused(bare + "upper_body \"spine\"\nmirror \".L\" \".R\"\narm left \"a.L\" \"b.L\" \"c.L\"\n", 5, "'bend' is missing");
	refused(bare + "upper_body \"spine\"\nmirror \".L\" \".R\"\narm left \"a.L\" \"b.L\" \"c.L\" bend 0 0 0 palm 0 0 0 fingers 0 1 0 faces 1 0 0\n", 5,
		"bend is a direction and cannot be 0 0 0");
	refused(bare + "upper_body \"spine\"\nmirror \".L\" \".R\"\narm left \"a.L\" \"a.L\" \"c.L\" bend 1 0 0 palm 0 0 0 fingers 0 1 0 faces 1 0 0\n", 5,
		"its three joints are");
}

ENGINE_TEST(a_file_based_on_another_says_only_what_differs)
{
	const Files files{{{"chair.object", read_text(examples / "chair.object")}}};
	const ObjectData chair = parsed(files.texts.at("chair.object"));
	const ObjectData stool = parsed(read_text(examples / "stool.object"), files);
	ENGINE_CHECK_EQ(stool.name, std::string("Stool"));
	ENGINE_CHECK(stool.states == chair.states && stool.poses == chair.poses);
	ENGINE_CHECK_EQ(stool.points.size(), chair.points.size());
	ENGINE_CHECK((stool.point("rail")->at == ObjectVector{0, 0.44, -0.16}));
	ENGINE_CHECK_EQ(stool.points[1].name, std::string("rail")); // In the base's place.
	ENGINE_CHECK(*stool.action("sit") == *chair.action("sit"));
	ENGINE_CHECK_EQ(stool.actions.size(), std::size_t{3});
	ENGINE_CHECK_EQ(stool.actions[2].text, std::string("Push under"));

	// Only its first line: all of it. Then by kind of line.
	Files more;
	more.texts["a.object"] = "ENGINE_OBJECT 1\nname \"A\"\nstate s x y z\npart p \"P\"\nshow p s x\nshow p s y\npose self s x at 1 0 0\ntag one\n"
							 "size 1 1 1\ncarry hand at 0 0 0\npage \"First\"\npage \"Second\"\naction go \"Go\"\n uses hands\n say \"Gone\"\n";
	more.texts["b.object"] = "ENGINE_OBJECT 1\nbased_on \"a.object\"\n";
	const ObjectData a = parsed(more.texts.at("a.object"));
	ENGINE_CHECK(parsed(more.texts.at("b.object"), more) == a);
	const ObjectData c = parsed("ENGINE_OBJECT 1\nbased_on \"b.object\"\nshow p s z\npose self s x at 2 0 0\npose self s y at 3 0 0\ntag one\ntag two\n"
								"size 2 2 2\ncarry hand at 0 1 0\ncarry view at 0 0 1\npage \"Other\"\naction go \"Leave\"\n uses hands\n",
		more);
	ENGINE_CHECK_EQ(c.name, std::string("A"));
	ENGINE_REQUIRE(c.shows.size() == 1); // What shows a part is one thing.
	ENGINE_CHECK_EQ(c.shows[0].when.value, std::string("z"));
	ENGINE_REQUIRE(c.poses.size() == 2);
	ENGINE_CHECK_EQ(c.poses[0].at[0], 2.0);
	ENGINE_CHECK((c.tags == std::vector<std::string>{"one", "two"}));
	ENGINE_REQUIRE(c.pages.size() == 1); // Pages of its own: none of the base's.
	ENGINE_CHECK_EQ(c.pages[0].text, std::string("Other"));
	ENGINE_CHECK_EQ((*c.size)[0], 2.0);
	ENGINE_CHECK_EQ(c.carries.size(), std::size_t{2});
	ENGINE_CHECK(c.action("go")->text == "Leave" && c.action("go")->say.empty()); // As a whole.

	// What breaks through what the base says is told with based_on's line and the base's name.
	refused("ENGINE_OBJECT 1\nbased_on \"a.object\"\nstate s x z\n", 2, "with what \"a.object\" says, show 'p': state 's' has no value 'y'", more);
	refused("ENGINE_OBJECT 1\nbased_on \"a.object\"\nstate s x y z\nstate s x y z\n", 4, "this state is already on line 3", more);
	refused("ENGINE_OBJECT 1\nbased_on \"none.object\"\n", 2, "there is no file none.object", more);
	refused("ENGINE_OBJECT 1\nbased_on \"a.material\"\n", 2, "based_on names an .object file, not \"a.material\"", more);
	more.texts["bad.object"] = "ENGINE_OBJECT 1\nname \"Bad\"\nstate s x\n";
	refused("ENGINE_OBJECT 1\nbased_on \"bad.object\"\n", 2, "line 3: state 's': a state has 2 to 8 values", more);
	more.texts["hero.object"] = character;
	refused("ENGINE_OBJECT 1\nbased_on \"hero.object\"\nname \"Box\"\n", 3, "\"hero.object\" is a file of the other kind", more);
	refused("ENGINE_OBJECT 1\nbased_on \"a.object\"\ncharacter \"Hero\"\n", 3, "\"a.object\" is a file of the other kind", more);
	const ObjectData taller = parsed("ENGINE_OBJECT 1\nbased_on \"hero.object\"\ncharacter \"Tall\"\nposture sitting camera 1.3 cone 90 pitch 60\n", more);
	ENGINE_CHECK(taller.character->left_arm.has_value() && taller.character->postures.size() == 1);
	// Without a loader it cannot be read.
	const auto alone = parse_object("ENGINE_OBJECT 1\nbased_on \"a.object\"\n");
	ENGINE_REQUIRE(!alone);
	ENGINE_CHECK(alone.error().message.find("cannot be followed here") != std::string::npos);
}

// Any one word of the examples left out, said twice or changed: read or refused with a line of the file, never a crash,
// and what is read is written as text that is read as the same.
ENGINE_TEST(any_changed_word_is_read_or_refused_with_its_line)
{
	const Files files{{{"chair.object", read_text(examples / "chair.object")}}};
	int read = 0, turned_away = 0;
	for (const char* name : {"drawer", "chair", "table", "folder", "mannequin", "stool"}) {
		const std::string text = read_text(examples / (std::string(name) + ".object"));
		const int lines = int(std::count(text.begin(), text.end(), '\n')) + 1;
		for (std::size_t from = 0; from < text.size();) {
			if (text[from] == ' ' || text[from] == '\n') {
				++from;
				continue;
			}
			const std::size_t to = std::min(text.find_first_of(" \n", from), text.size());
			const std::string word = text.substr(from, to - from);
			for (const std::string& now : {std::string(), word + " " + word, std::string("x"), std::string("-7"), std::string("\""), std::string("self"),
					 std::string("1e999"), std::string("\n"), std::string("\x01\xff"), std::string(300, 'y')}) {
				const std::string changed = text.substr(0, from) + now + text.substr(to);
				const auto object = files.parse(changed);
				if (object) {
					++read;
					const auto again = parse_object(write_object(object.value()));
					ENGINE_REQUIRE(static_cast<bool>(again));
					ENGINE_CHECK(again.value() == object.value());
					continue;
				}
				++turned_away;
				const std::string message = object.error().message;
				int line = 0;
				ENGINE_REQUIRE(std::sscanf(message.c_str(), "Invalid object: line %d: ", &line) == 1);
				ENGINE_CHECK(line >= 1 && line <= lines + 1);
			}
			from = to;
		}
	}
	std::printf("%d changed files read, %d refused\n", read, turned_away);
	ENGINE_CHECK(read > 1000 && turned_away > 1000);
}

// Data made in code is held to the same rules; its errors name the item where a file's name the line.
ENGINE_TEST(data_made_in_code_is_checked_the_same)
{
	ObjectData object = parsed(read_text(examples / "drawer.object"));
	object.points[0].part = "door";
	auto refusal = validate_object(object);
	ENGINE_REQUIRE(!refusal);
	ENGINE_CHECK(refusal.error().code == ErrorCode::InvalidArgument);
	ENGINE_CHECK_EQ(refusal.error().message, std::string("Invalid object: point 'front': unknown part 'door'; the parts are self, tray"));
	object = parsed(read_text(examples / "drawer.object"));
	object.states.push_back(object.states[0]);
	refusal = validate_object(object);
	ENGINE_REQUIRE(!refusal);
	ENGINE_CHECK(refusal.error().message.find("state 'drawer': this name is there twice") != std::string::npos);
	object.states.pop_back();
	object.actions.push_back(object.actions[0]);
	refusal = validate_object(object);
	ENGINE_REQUIRE(!refusal);
	ENGINE_CHECK(refusal.error().message.find("action 'open': this name is there twice") != std::string::npos);
	ENGINE_CHECK(!validate_object(ObjectData{}));
	// What no line of a file could say.
	const auto wrong = [](const char* file, const std::string& words, auto change) {
		ObjectData changed = parsed(read_text(examples / file));
		change(changed);
		const auto told = validate_object(changed);
		ENGINE_REQUIRE(!told);
		if (told.error().message.find(words) == std::string::npos) {
			std::fprintf(stderr, "%s\nand not: %s\n", told.error().message.c_str(), words.c_str());
			ENGINE_CHECK(false);
		}
	};
	wrong("folder.object", "a page is a text or a picture, not both", [](ObjectData& o) { o.pages[0].image = "a.png"; });
	wrong("drawer.object", "enter is a clip or reach, not both", [](ObjectData& o) { o.actions[0].enter = "Clip"; });
	wrong("drawer.object", "hand needs a point", [](ObjectData& o) { o.actions[0].hands[0].points.clear(); });
	wrong("mannequin.object", "a character has only a name, states, joints, reaches and postures", [](ObjectData& o) { o.tags.push_back("paper"); });
	wrong("mannequin.object", "a joint's name", [](ObjectData& o) { o.character->upper_body = std::string(300, 'x'); });
}

ENGINE_TEST(only_the_paths_of_a_text_are_rewritten)
{
	const std::string text = "ENGINE_OBJECT 1 # \"old.object\"\r\n"
							 "  based_on   \"old.object\"   # the \"old.object\"\n"
							 "part p \"model\" collide box model \"old.glb\"\n"
							 "page \"old.png\"\n"
							 "page image \"dir/../old.png\"\n"
							 "page image \"broken\n"
							 "say nonsense";
	std::vector<std::pair<ObjectPathUse, std::string>> seen;
	const auto same = rewrite_object_paths(text, [&](ObjectPathUse use, const std::string& path) {
		seen.emplace_back(use, path);
		return path;
	});
	ENGINE_CHECK_EQ(same, text);
	ENGINE_CHECK((seen == std::vector<std::pair<ObjectPathUse, std::string>>{
		{ObjectPathUse::BasedOn, "old.object"}, {ObjectPathUse::PartModel, "old.glb"}, {ObjectPathUse::PageImage, "old.png"}}));
	const auto moved = rewrite_object_paths(text, [](ObjectPathUse, const std::string& path) { return "new/" + path; });
	ENGINE_CHECK_EQ(moved, std::string("ENGINE_OBJECT 1 # \"old.object\"\r\n"
									   "  based_on   \"new/old.object\"   # the \"old.object\"\n"
									   "part p \"model\" collide box model \"new/old.glb\"\n"
									   "page \"old.png\"\n"
									   "page image \"new/old.png\"\n"
									   "page image \"broken\n"
									   "say nonsense"));
}

// Hundreds of kinds of object: each is read once however many entities share it, and the ones based on it do not read it
// again. The figure is printed; the bound is far above it.
ENGINE_TEST(five_hundred_object_files_are_read_in_time)
{
	const fs::path root = fs::current_path() / "object_file_tests_tmp" / "many";
	fs::remove_all(root);
	fs::create_directories(root);
	const auto write = [&](const std::string& name, const std::string& text) { std::ofstream(root / name, std::ios::binary) << text; };
	const char* kinds[] = {"drawer", "chair", "table", "folder"};
	for (int i = 0; i < 400; ++i) {
		write(std::string(kinds[i % 4]) + std::to_string(i) + ".object", read_text(examples / (std::string(kinds[i % 4]) + ".object")));
	}
	for (int i = 0; i < 100; ++i) {
		write("stool" + std::to_string(i) + ".object", "ENGINE_OBJECT 1\nbased_on \"chair1.object\"\nname \"Stool\"\npoint rail at 0 0.4 0\n");
	}
	auto opened = AssetDatabase::open(root);
	ENGINE_REQUIRE(static_cast<bool>(opened) && static_cast<bool>(opened.value().scan()));
	AssetDatabase& db = opened.value();
	const auto all = db.assets();
	ENGINE_REQUIRE(all.size() == 500);
	const auto pass = [&](int times) {
		const auto start = std::chrono::steady_clock::now();
		for (int i = 0; i < times; ++i) {
			for (const AssetMetadata& meta : all) {
				const auto loaded = db.load_object(meta.id);
				ENGINE_REQUIRE(static_cast<bool>(loaded));
			}
		}
		return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	};
	const double first = pass(1), again = pass(100) / 100;
	std::string texts[4];
	std::size_t bytes = 0;
	for (int i = 0; i < 4; ++i) {
		texts[i] = read_text(examples / (std::string(kinds[i]) + ".object"));
		bytes += texts[i].size();
	}
	const auto start = std::chrono::steady_clock::now();
	for (int i = 0; i < 1000; ++i) {
		ENGINE_REQUIRE(static_cast<bool>(parse_object(texts[i % 4])));
	}
	const double each = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / 1000;
	std::printf("500 object files: %.1f ms to read from disk and check, %.3f ms to ask for again; the text alone %.1f us a file of %zu bytes\n", first, again,
		each, bytes / 4);
	ENGINE_CHECK(first < 1000.0);
	ENGINE_CHECK(again < 5.0);
	fs::remove_all(root);
}

namespace {

std::string put(const std::string& text, std::string_view name, const ObjectSpot& spot, bool place = false, const Files& files = {})
{
	auto now = set_object_spot(text, parsed(text, files), name, spot, place);
	ENGINE_REQUIRE(static_cast<bool>(now));
	const auto after = parsed(now.value(), files); // It still reads.
	const ObjectSpot want = rounded(spot);
	const auto check = [&](const auto* item) {
		ENGINE_REQUIRE(item != nullptr);
		for (std::size_t i = 0; i < 3; ++i) {
			ENGINE_CHECK_NEAR(rounded({item->at, {}}).at[i], want.at[i], 1e-12);
		}
		if (want.rotation) {
			ENGINE_REQUIRE(item->rotation.has_value());
			ENGINE_CHECK(*rounded({{}, item->rotation}).rotation == *want.rotation);
		}
	};
	if (place) {
		check(after.place(name));
	} else {
		check(after.point(name));
	}
	return now.value();
}

} // namespace

// The editor's drag of a point (Milestone 14, slice 5a): one line's numbers are others and nothing else is.
ENGINE_TEST(a_spot_is_put_elsewhere_and_all_else_stays)
{
	const std::string text = "ENGINE_OBJECT 1   # \"seat\"\r\n"
							 "name \"Chair\"\n"
							 "part leg \"Leg\"\n"
							 "# point seat at 9 9 9\n"
							 "  point   seat  at 0.10 0 0.330   yaw 0      # where one sits: at 1 2 3\n"
							 "point rail on leg rot -25 180 0 at 0 0.85 -0.22 # tight\n"
							 "point eye at 0 1 0\n"
							 "place top at 0 0.5 0 size 1 1 1\n"
							 "\n"
							 "# sitting\n"
							 "action sit \"Sit at 1 2 3\"\n"
							 "  stand seat\n";
	const auto line = [&](const std::string& from, const std::string& to) {
		std::string out = text;
		out.replace(out.find(from), from.size(), to);
		return out;
	};
	// Only what differs is written again, and the comment stays in its column.
	ENGINE_CHECK_EQ(put(text, "seat", {{0.1, 0, 0.45123}, {}}), line("at 0.10 0 0.330   yaw 0      #", "at 0.10 0 0.451   yaw 0      #"));
	ENGINE_CHECK_EQ(put(text, "seat", {{0.1, 0, 0.5}, ObjectVector{0, 12.34, 0}}), line("0.330   yaw 0      #", "0.5   yaw 12.3     #"));
	ENGINE_CHECK_EQ(put(text, "seat", {{0.1, 0, 0.33}, ObjectVector{5, 0, 0}}), line("yaw 0      #", "rot 5 0 0  #"));
	ENGINE_CHECK_EQ(put(text, "seat", {{0.1, 0, 0.33}, ObjectVector{0, 0, 0}}), text);
	ENGINE_CHECK_EQ(put(text, "seat", {{-0.00001, 0, 0.33}, {}}), line("0.10 0 0.330   yaw 0      #", "0 0 0.330   yaw 0         #"));
	// Where there is no room for the comment it moves on.
	ENGINE_CHECK_EQ(put(text, "rail", {{0.125, 0.85, -0.22}, ObjectVector{-25, 170.5, 0}}), line("-25 180 0 at 0 0.85 -0.22 #", "-25 170.5 0 at 0.125 0.85 -0.22 #"));
	// Without a direction: it gets one only when one is given.
	ENGINE_CHECK_EQ(put(text, "eye", {{0, 1.2, 0}, {}}), line("eye at 0 1 0", "eye at 0 1.2 0"));
	ENGINE_CHECK_EQ(put(text, "eye", {{0, 1, 0}, ObjectVector{0, -90, 0}}), line("eye at 0 1 0", "eye at 0 1 0 yaw -90"));
	ENGINE_CHECK_EQ(put(text, "top", {{0, 0.75, 0}, ObjectVector{0, 30, 0}}, true), line("top at 0 0.5 0 size", "top at 0 0.75 0 yaw 30 size"));
	// Numbers finer than what is written stay too, unless it is they that change.
	const std::string fine = "ENGINE_OBJECT 1\nname \"Shelf\"\npoint a at 0 0.33333 0.2 rot 10.04 20.123 0\naction use \"Use\"\n  stand a\n";
	ENGINE_CHECK_EQ(put(fine, "a", {{0.1, 0.33333, 0.2}, ObjectVector{10.04, 20.123, 5}}).substr(29), std::string("point a at 0.1 0.33333 0.2 rot 10.04 20.123 5\naction use \"Use\"\n  stand a\n"));
	const auto unknown = set_object_spot(text, parsed(text), "nowhere", {});
	ENGINE_CHECK(!unknown && unknown.error().code == ErrorCode::NotFound);
	ENGINE_CHECK(!set_object_spot(text, parsed(text), "seat", {}, true)); // It is a point.
}

// A point that only the base says gets a line of its own, before the actions, and the base is not touched.
ENGINE_TEST(a_spot_of_the_base_gets_a_line_in_the_file_itself)
{
	Files files;
	files.texts["chair.object"] = read_text(examples / "chair.object");
	files.texts["desk.object"] = read_text(examples / "drawer.object");
	const std::string stool = "ENGINE_OBJECT 1\nbased_on \"chair.object\"\nname \"Stool\"\n\n# its own\naction kick \"Kick\"\n  stand front\n";
	ENGINE_CHECK_EQ(put(stool, "seat", {{0, 0, 0.4}, {}}, false, files),
		std::string("ENGINE_OBJECT 1\nbased_on \"chair.object\"\nname \"Stool\"\npoint seat at 0 0 0.4 yaw 0\n\n# its own\naction kick \"Kick\"\n  stand front\n"));
	const std::string bare = "ENGINE_OBJECT 1\r\nbased_on \"desk.object\"";
	ENGINE_CHECK_EQ(put(bare, "inside", {{0, 0.05, -0.2}, {}}, true, files),
		std::string("ENGINE_OBJECT 1\r\nbased_on \"desk.object\"\r\nplace inside on tray at 0 0.05 -0.2 size 0.3 0.1 0.25 when drawer open\r\n"));
}

// Every point and place of the plan's files, each put elsewhere: one line changes, and the rest of what the file says is the same.
ENGINE_TEST(every_spot_of_the_examples_can_be_moved)
{
	std::size_t moved = 0;
	for (const auto& file : fs::directory_iterator(examples)) {
		if (file.path().extension() != ".object" || read_text(file.path()).find("based_on") != std::string::npos) {
			continue;
		}
		const std::string text = read_text(file.path());
		const ObjectData data = parsed(text);
		const auto one = [&](const std::string& name, bool place, const ObjectSpot& spot) {
			const std::string now = put(text, name, spot, place);
			ObjectData want = data;
			for (auto& p : want.points) if (!place && p.name == name) p.at = spot.at, p.rotation = spot.rotation;
			for (auto& p : want.places) if (place && p.name == name) p.at = spot.at, p.rotation = spot.rotation;
			ENGINE_CHECK(parsed(now) == want);
			ENGINE_CHECK_EQ(std::count(now.begin(), now.end(), '\n'), std::count(text.begin(), text.end(), '\n'));
			ENGINE_CHECK_EQ(std::count(now.begin(), now.end(), '#'), std::count(text.begin(), text.end(), '#'));
			++moved;
		};
		for (const auto& p : data.points) one(p.name, false, {{1.5, -2.25, 0.125}, p.rotation ? std::optional(ObjectVector{10, 20, 30}) : std::nullopt});
		for (const auto& p : data.places) one(p.name, true, {{1.5, -2.25, 0.125}, std::nullopt});
	}
	ENGINE_CHECK(moved > 10);
}
