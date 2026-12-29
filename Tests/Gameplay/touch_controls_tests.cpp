// Touch controls for a game's own actions and axes (Milestone 11, slice 10), on Windows: Game.project's touch lines,
// the layouts made from bindings, and fingers fed to gameplay::TouchFingers, read by TouchControls into an InputMap, as
// the Android host does. No device, no window.

#include "engine/gameplay/input.h"
#include "engine/gameplay/touch_controls.h"
#include "engine/gameplay/touch_fingers.h"
#include "engine/runtime/project_settings.h"
#include "engine/test/test.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::gameplay;
namespace fs = std::filesystem;

namespace {

bool contains(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

const std::string header = "ENGINE_PROJECT 1\nname \"Game\"\nstart_scene \"main.scene\"\n";

const std::string third_person_input =
	"input_action \"MoveForward\" key:W\ninput_action \"MoveBack\" key:S\ninput_action \"MoveLeft\" key:A\n"
	"input_action \"MoveRight\" key:D\ninput_action \"Jump\" key:Space pad:A\ninput_action \"Sprint\" key:LeftShift\n"
	"input_action \"Roll\" key:C\ninput_action \"Shoulder\" key:Q\n"
	"input_axis \"move_x\" keys:A,D pad:LeftX\ninput_axis \"move_y\" keys:S,W pad:LeftY-\n"
	"input_axis \"look_x\" mouse:X pad:RightX\ninput_axis \"look_y\" mouse:Y pad:RightY\n";

std::string parse_error(const std::string &lines)
{
	const auto parsed = runtime::parse_project_settings(header + lines);
	ENGINE_REQUIRE(!parsed);
	return parsed.error().message;
}

InputBindings bindings_of(const std::string &lines)
{
	auto parsed = runtime::parse_project_settings(header + lines);
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	return parsed.value().input;
}

// The host's buttons before Milestone 11, copied from Engine/Android/src/android_main.cpp (layout_controls, lines
// 150-153, at 0e6a1db) as data: label, the device code each held, its centre in dp from the bottom-right corner, its
// radius in dp. The stick's radius was 55 dp, its hint 95 dp in from the bottom left, the stick side the left 42%.
struct RecordedButton {
	const char *label;
	int code;
	float right, bottom, radius;
};
constexpr RecordedButton recorded_host_buttons[] = {
	{"FIRE", code::mouse_left, 78, 92, 42},
	{"JUMP", code::space, 168, 52, 28},
	{"RELOAD", code::r, 162, 138, 26},
	{"USE", code::e, 78, 182, 24},
};

// A phone-sized screen: 2 pixels a dp.
constexpr float screen_w = 1600, screen_h = 720, dp = 2;

struct Rig {
	TouchFingers fingers;
	TouchControls controls;
	InputMap map;
	Rig(TouchLayout layout, InputBindings bindings) : controls(std::move(layout)), map(std::move(bindings))
	{
		controls.arrange(screen_w, screen_h, dp);
		fingers.set_stick_radius(controls.stick_radius());
		fingers.set_classifier([this](float x, float y) { return controls.classify(x, y); });
	}
	InputFrame frame()
	{
		controls.feed(fingers, map);
		return map.take(1.0 / 60.0);
	}
	Point button(std::string_view action) const
	{
		for (const auto &b : controls.buttons())
			if (b.action == action) return {b.x, b.y};
		ENGINE_REQUIRE(false);
		return {};
	}
};

Rig third_person_rig()
{
	const auto input = bindings_of(third_person_input);
	return Rig(effective_touch_layout({}, input), input);
}

bool down(const InputFrame &f, std::string_view name)
{
	const auto v = f.down(name);
	return v && *v;
}
bool went_down(const InputFrame &f, std::string_view name)
{
	const auto v = f.went_down(name);
	return v && *v;
}
float axis(const InputFrame &f, std::string_view name)
{
	const auto v = f.axis(name);
	ENGINE_REQUIRE(v.has_value());
	return *v;
}

} // namespace

ENGINE_TEST(touch_lines_are_read_and_written_and_unknown_names_refused)
{
	// The plan's lines, as written, come back as they were.
	const std::string lines = "touch_stick left move_x move_y sprint \"Sprint\"\ntouch_look look_x look_y scale 1\n"
							  "touch_button \"Roll\" at 168 52 radius 28 label \"ROLL\"\n"
							  "touch_button \"Jump\" at 20 40.5 left top radius 30 label \"UP UP\"\n";
	auto parsed = runtime::parse_project_settings(header + third_person_input + lines);
	if (!parsed) std::fprintf(stderr, "%s\n", parsed.error().message.c_str());
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	const auto &touch = parsed.value().touch;
	ENGINE_REQUIRE(touch.stick.has_value() && touch.look.has_value());
	ENGINE_CHECK(!touch.stick->right && touch.stick->x_axis == "move_x" && touch.stick->y_axis == "move_y" && touch.stick->sprint == "Sprint");
	ENGINE_CHECK(touch.look->scale == 1.0f);
	ENGINE_REQUIRE(touch.buttons.size() == 2);
	ENGINE_CHECK((touch.buttons[1] == TouchButtonDef{"Jump", 20, 40.5f, true, true, 30, "UP UP"}));
	const auto text = runtime::write_project_settings(parsed.value());
	ENGINE_CHECK(contains(text, third_person_input + lines));
	const auto again = runtime::parse_project_settings(text);
	ENGINE_REQUIRE(static_cast<bool>(again));
	ENGINE_CHECK(again.value() == parsed.value());
	// The touch lines may come before the input lines they name; a right stick; a label and radius left out.
	auto before = runtime::parse_project_settings(header + "touch_stick right move_x move_y\ntouch_button \"Roll\" at 70 60\n" + third_person_input);
	ENGINE_REQUIRE(static_cast<bool>(before));
	ENGINE_CHECK(before.value().touch.stick->right && before.value().touch.stick->sprint.empty());
	ENGINE_CHECK((before.value().touch.buttons.front() == TouchButtonDef{"Roll", 70, 60, false, false, 28, "ROLL"}));
	ENGINE_CHECK(contains(runtime::write_project_settings(before.value()), "touch_button \"Roll\" at 70 60 radius 28 label \"ROLL\"\n"));
	// With no input lines the names are the shooter's.
	ENGINE_CHECK(static_cast<bool>(runtime::parse_project_settings(header + "touch_button \"Interact\" at 78 182 radius 24 label \"USE\"\n")));

	// Names the game does not have, each with its line.
	const auto e1 = parse_error(third_person_input + "\ntouch_button \"Fly\" at 1 1\n");
	ENGINE_CHECK(contains(e1, "line 17:") && contains(e1, "'Fly' is not one of the game's actions") && contains(e1, "Roll"));
	const auto e2 = parse_error("touch_stick left move_x yaw\n" + third_person_input);
	ENGINE_CHECK(contains(e2, "line 4:") && contains(e2, "'yaw' is not one of the game's axes"));
	const auto e3 = parse_error(third_person_input + "touch_look look_x Roll\n");
	ENGINE_CHECK(contains(e3, "line 16:") && contains(e3, "'Roll' is not one of the game's axes"));
	const auto e4 = parse_error(third_person_input + "touch_stick left move_x move_y sprint \"move_x\"\n");
	ENGINE_CHECK(contains(e4, "line 16:") && contains(e4, "'move_x' is not one of the game's actions"));
	// And lines that are not touch lines at all.
	for (const char *bad : {"touch_stick move_x move_y\n", "touch_stick left move_x\n", "touch_stick left move_x move_x\n",
		     "touch_look look_x look_y scale 0\n", "touch_look look_x look_y fast\n", "touch_button Roll at 1 1\n",
		     "touch_button \"Roll\"\n", "touch_button \"Roll\" at 1\n", "touch_button \"Roll\" at -1 2\n",
		     "touch_button \"Roll\" at 1 2 radius 4\n", "touch_button \"Roll\" at 1 2 label \"\"\n",
		     "touch_button \"Roll\" at 1 2 label \"ROLL\n", "touch_button \"Roll\" at 1 2 label \"MUCH TOO LONG A LABEL\"\n",
		     "touch_button \"Roll\" at 1 2\ntouch_button \"Roll\" at 3 4\n",
		     "touch_look look_x look_y\ntouch_look look_x look_y\n"}) {
		const auto refused = runtime::parse_project_settings(header + third_person_input + bad);
		if (refused) std::fprintf(stderr, "read, but should not be: %s", bad);
		ENGINE_CHECK(!refused);
	}
	// Code that makes settings is held to the same names.
	runtime::ProjectSettings made;
	made.name = "Game";
	made.start_scene = "main.scene";
	made.touch.buttons.push_back({"Roll", 10, 10, false, false, 28, "ROLL"});
	ENGINE_CHECK(!runtime::validate_project_settings(made)); // No Roll among the shooter's actions.
	made.touch.buttons.front().action = "Reload";
	ENGINE_CHECK(static_cast<bool>(runtime::validate_project_settings(made)));
}

ENGINE_TEST(with_no_input_lines_the_layout_is_the_recorded_host_layout)
{
	// The sample (and every game with no input lines) plays with the shooter's fixed actions.
	const auto sample = runtime::read_project_settings(fs::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter");
	ENGINE_REQUIRE(static_cast<bool>(sample));
	ENGINE_REQUIRE(sample.value().input.empty() && sample.value().touch.empty());
	const auto layout = effective_touch_layout(sample.value().touch, sample.value().input);
	ENGINE_CHECK(layout == shooter_touch_layout());
	ENGINE_REQUIRE(layout.buttons.size() == std::size(recorded_host_buttons));
	ENGINE_REQUIRE(layout.stick.has_value() && layout.look.has_value());
	ENGINE_CHECK(!layout.stick->right && layout.stick->x_axis == "move_x" && layout.stick->y_axis == "move_y" && layout.stick->sprint == "Sprint");
	ENGINE_CHECK(layout.look->x_axis == "look_x" && layout.look->y_axis == "look_y" && layout.look->scale == 1.0f);
	// Each button where it was, as big, saying the same, driving the action its device code drove.
	InputMap old_codes = InputMap::shooter_defaults();
	for (std::size_t i = 0; i < layout.buttons.size(); ++i) {
		const auto &now = layout.buttons[i];
		const auto &was = recorded_host_buttons[i];
		ENGINE_CHECK_EQ(now.label, std::string(was.label));
		ENGINE_CHECK(now.x == was.right && now.y == was.bottom && now.radius == was.radius && !now.left && !now.top);
		old_codes.release_all();
		(void)old_codes.take();
		old_codes.set(was.code, true);
		const auto frame = old_codes.take();
		ENGINE_CHECK(down(frame, now.action));
	}
	// No Shoulder button, though the defaults have the action.
	for (const auto &b : layout.buttons) ENGINE_CHECK(b.action != "Shoulder");
	// Placed in pixels as the host placed them, and fingers classified as it did.
	TouchControls controls(layout);
	controls.arrange(screen_w, screen_h, dp);
	ENGINE_CHECK_EQ(controls.stick_radius(), 55 * dp);
	ENGINE_CHECK(controls.stick_hint().x == 95 * dp && controls.stick_hint().y == screen_h - 95 * dp);
	for (std::size_t i = 0; i < controls.buttons().size(); ++i) {
		const auto &b = controls.buttons()[i];
		const auto &was = recorded_host_buttons[i];
		ENGINE_CHECK(b.x == screen_w - was.right * dp && b.y == screen_h - was.bottom * dp && b.radius == was.radius * dp);
		ENGINE_CHECK(controls.classify(b.x + b.radius * 1.15f, b.y) == TouchRole::Button);
	}
	ENGINE_CHECK(controls.classify(screen_w * 0.41f, 100) == TouchRole::MoveStick);
	ENGINE_CHECK(controls.classify(screen_w * 0.43f, 100) == TouchRole::Look);
}

ENGINE_TEST(third_person_gets_jump_roll_and_shoulder_from_its_bindings)
{
	const auto project = runtime::read_project_settings(fs::path(GAMEENGINE_TEST_TEMPLATES_DIR) / "ThirdPerson" / "Project");
	ENGINE_REQUIRE(static_cast<bool>(project));
	ENGINE_CHECK(project.value().touch.empty()); // No file change: the layout comes from the bindings.
	const auto layout = effective_touch_layout(project.value().touch, project.value().input);
	ENGINE_REQUIRE(layout.buttons.size() == 3);
	ENGINE_CHECK(layout.buttons[0].action == "Jump" && layout.buttons[0].label == "JUMP");
	ENGINE_CHECK(layout.buttons[1].action == "Roll" && layout.buttons[1].label == "ROLL");
	ENGINE_CHECK(layout.buttons[2].action == "Shoulder" && layout.buttons[2].label == "SHOULDER");
	ENGINE_REQUIRE(layout.stick.has_value() && layout.look.has_value());
	ENGINE_CHECK(layout.stick->x_axis == "move_x" && layout.stick->y_axis == "move_y" && layout.stick->sprint == "Sprint");
	ENGINE_CHECK(layout.look->x_axis == "look_x" && layout.look->y_axis == "look_y");
	ENGINE_CHECK(static_cast<bool>(validate_touch_layout(layout, project.value().input)));
	// At most six buttons, none for a Move action or Sprint; no stick or look without their axes.
	InputBindings many;
	for (const char *name : {"MoveUp", "Sprint", "A1", "A2", "A3", "A4", "A5", "A6", "A7"}) many.actions.push_back({name, {}});
	const auto made = effective_touch_layout({}, many);
	ENGINE_CHECK(made.buttons.size() == max_auto_touch_buttons && made.buttons.front().action == "A1" && made.buttons.back().action == "A6");
	ENGINE_CHECK(!made.stick && !made.look);
	// Its buttons do not overlap where a finger reaches them.
	TouchControls controls(effective_touch_layout({}, many));
	controls.arrange(screen_w, screen_h, dp);
	for (std::size_t i = 0; i < controls.buttons().size(); ++i)
		for (std::size_t j = i + 1; j < controls.buttons().size(); ++j) {
			const auto &a = controls.buttons()[i];
			const auto &b = controls.buttons()[j];
			ENGINE_CHECK(std::hypot(a.x - b.x, a.y - b.y) > (a.radius + b.radius) * 1.2f);
		}
	// A game's own lines win over the layout from its bindings.
	TouchLayout own;
	own.buttons.push_back({"Roll", 100, 100, false, false, 30, "R"});
	ENGINE_CHECK(effective_touch_layout(own, project.value().input) == own);
}

ENGINE_TEST(a_tap_inside_one_frame_counts)
{
	auto rig = third_person_rig();
	const auto roll = rig.button("Roll");
	rig.fingers.down(1, roll.x, roll.y);
	rig.fingers.up(1);
	const auto f = rig.frame();
	ENGINE_CHECK(went_down(f, "Roll") && !down(f, "Roll"));
	ENGINE_CHECK(!f.gamepad && rig.map.device() == InputMap::Device::Screen);
	// Once: the next frame has nothing.
	const auto next = rig.frame();
	ENGINE_CHECK(!went_down(next, "Roll") && !down(next, "Roll"));
	// A tap on Jump also presses the fixed Jump the built-in rules read.
	const auto jump = rig.button("Jump");
	rig.fingers.down(2, jump.x, jump.y);
	rig.fingers.up(2);
	const auto jumped = rig.frame();
	ENGINE_CHECK(jumped.was_pressed(Action::Jump) && !jumped.is_held(Action::Jump));
}

ENGINE_TEST(half_a_stick_is_half_an_axis)
{
	auto rig = third_person_rig();
	const float r = rig.controls.stick_radius();
	const float x = 300, y = 500; // The left of the screen: the stick.
	rig.fingers.down(1, x, y);
	auto f = rig.frame();
	ENGINE_CHECK_EQ(axis(f, "move_y"), 0.0f);
	// Half way up: half forward; the move actions are not held, the axis carries it.
	rig.fingers.moved(1, x, y - r * 0.5f);
	f = rig.frame();
	ENGINE_CHECK_NEAR(axis(f, "move_y"), 0.5, 1e-5);
	ENGINE_CHECK_NEAR(f.forward(), 0.5, 1e-5);
	ENGINE_CHECK_NEAR(axis(f, "move_x"), 0.0, 1e-6);
	ENGINE_CHECK(!down(f, "Sprint"));
	// A quarter right and a third back.
	rig.fingers.moved(1, x + r * 0.25f, y + r / 3);
	f = rig.frame();
	ENGINE_CHECK_NEAR(axis(f, "move_x"), 0.25, 1e-5);
	ENGINE_CHECK_NEAR(axis(f, "move_y"), -1.0 / 3.0, 1e-5);
	// Inside the axis's dead zone (0.15): nothing.
	rig.fingers.moved(1, x + r * 0.1f, y);
	f = rig.frame();
	ENGINE_CHECK_EQ(axis(f, "move_x"), 0.0f);
	// To the rim, forward: full and sprinting.
	rig.fingers.moved(1, x, y - r * 1.5f);
	f = rig.frame();
	ENGINE_CHECK_NEAR(axis(f, "move_y"), 1.0, 1e-5);
	ENGINE_CHECK(down(f, "Sprint") && went_down(f, "Sprint") && f.is_held(Action::Sprint));
	// Lifted: centred, sprint let go.
	rig.fingers.up(1);
	f = rig.frame();
	ENGINE_CHECK(axis(f, "move_y") == 0.0f && !down(f, "Sprint"));
	// An axis's scale and inversion apply to the stick as to a pad's.
	InputBindings scaled = bindings_of(third_person_input);
	scaled.axes[*scaled.axis_index("move_y")].scale = 2;
	scaled.axes[*scaled.axis_index("move_x")].invert = true;
	Rig other(effective_touch_layout({}, scaled), scaled);
	other.fingers.down(1, x, y);
	other.fingers.moved(1, x + r * 0.5f, y - r * 0.5f);
	f = other.frame();
	ENGINE_CHECK_NEAR(axis(f, "move_y"), 1.0, 1e-5);   // Scale 2, clamped to 1 as a move axis.
	ENGINE_CHECK_NEAR(axis(f, "move_x"), -0.5, 1e-5);
}

ENGINE_TEST(a_game_with_move_actions_and_no_move_axes_walks_by_a_stick_on_its_actions)
{
	// Move actions and no move axes: still a stick, holding the actions as the phone's stick held W, S, A and D.
	const std::string actions_only = "input_action \"MoveForward\" key:W\ninput_action \"MoveBack\" key:S\n"
									 "input_action \"MoveLeft\" key:A\ninput_action \"MoveRight\" key:D\n"
									 "input_action \"Sprint\" key:LeftShift\ninput_action \"Jump\" key:Space\n";
	const auto input = bindings_of(actions_only);
	const auto layout = effective_touch_layout({}, input);
	ENGINE_REQUIRE(layout.stick.has_value());
	ENGINE_CHECK(layout.stick->by_actions() && layout.stick->sprint == "Sprint");
	ENGINE_CHECK(!layout.look.has_value());
	ENGINE_REQUIRE(layout.buttons.size() == 1);
	ENGINE_CHECK(layout.buttons[0].action == "Jump");
	ENGINE_CHECK(static_cast<bool>(validate_touch_layout(layout, input)));
	Rig rig(layout, input);
	const float r = rig.controls.stick_radius();
	const float x = 300, y = 500;
	rig.fingers.down(1, x, y);
	auto f = rig.frame();
	ENGINE_CHECK(!down(f, "MoveForward") && f.forward() == 0.0);
	// Half way up and a little right: forward held, right not yet (past a third of the push).
	rig.fingers.moved(1, x + r * 0.2f, y - r * 0.5f);
	f = rig.frame();
	ENGINE_CHECK(down(f, "MoveForward") && went_down(f, "MoveForward") && !down(f, "MoveRight"));
	ENGINE_CHECK_EQ(f.forward(), 1.0);
	ENGINE_CHECK_EQ(f.right(), 0.0);
	// Back and left.
	rig.fingers.moved(1, x - r * 0.6f, y + r * 0.6f);
	f = rig.frame();
	ENGINE_CHECK(down(f, "MoveBack") && down(f, "MoveLeft") && !down(f, "MoveForward"));
	ENGINE_CHECK(f.forward() == -1.0 && f.right() == -1.0);
	// To the rim, forward: sprinting.
	rig.fingers.moved(1, x, y - r * 1.5f);
	f = rig.frame();
	ENGINE_CHECK(down(f, "MoveForward") && down(f, "Sprint"));
	rig.fingers.up(1);
	f = rig.frame();
	ENGINE_CHECK(!down(f, "MoveForward") && !down(f, "Sprint") && f.forward() == 0.0);
	// The line for it reads and writes back, and is refused for a game with no Move actions.
	const auto own = runtime::parse_project_settings(header + actions_only + "touch_stick right actions sprint \"Sprint\"\n");
	ENGINE_REQUIRE(static_cast<bool>(own));
	ENGINE_REQUIRE(own.value().touch.stick.has_value());
	ENGINE_CHECK(own.value().touch.stick->by_actions() && own.value().touch.stick->right);
	ENGINE_CHECK_EQ(write_touch_stick(*own.value().touch.stick), std::string("right actions sprint \"Sprint\""));
	const auto refused = parse_error("input_action \"Jump\" key:Space\ntouch_stick left actions\n");
	ENGINE_CHECK(contains(refused, "MoveForward"));
	// A stick with one axis named is refused when it is checked.
	ENGINE_CHECK(!check_touch_stick(TouchStickDef{false, "move_x", "", ""}, bindings_of(third_person_input)));
}

ENGINE_TEST(a_drag_is_look_motion_used_once)
{
	auto rig = third_person_rig();
	rig.fingers.down(1, 1000, 300); // Right of the stick, on no button: the look drag.
	ENGINE_CHECK(rig.fingers.looking());
	rig.fingers.moved(1, 1064, 290);
	auto f = rig.frame();
	// 2.5 mouse units a dp: 64 px at 2 px a dp is 80 units across, -12.5 down.
	ENGINE_CHECK_NEAR(f.look_x, 80.0, 1e-4);
	ENGINE_CHECK_NEAR(f.look_y, -12.5, 1e-4);
	ENGINE_CHECK_NEAR(axis(f, "look_x"), 80.0, 1e-3);
	ENGINE_REQUIRE(f.axis_motion.size() == f.names->axes.size());
	ENGINE_CHECK_NEAR(f.axis_motion[*f.names->axis_index("look_x")], 80.0, 1e-3);
	// The finger stays still: no more turning; the motion was used.
	f = rig.frame();
	ENGINE_CHECK(f.look_x == 0.0 && f.look_y == 0.0 && axis(f, "look_x") == 0.0f);
	// A finger sliding on a button turns the view too (aim and act with one thumb).
	const auto jump = rig.button("Jump");
	rig.fingers.down(2, jump.x, jump.y);
	(void)rig.frame();
	rig.fingers.moved(2, jump.x - 4, jump.y);
	f = rig.frame();
	ENGINE_CHECK_NEAR(f.look_x, -5.0, 1e-4);
	ENGINE_CHECK(down(f, "Jump"));
	// touch_look's scale.
	auto input = bindings_of(third_person_input);
	TouchLayout layout = effective_touch_layout({}, input);
	layout.look->scale = 0.5f;
	Rig slow(layout, input);
	slow.fingers.down(1, 1000, 300);
	slow.fingers.moved(1, 1064, 300);
	ENGINE_CHECK_NEAR(slow.frame().look_x, 40.0, 1e-4);
}

ENGINE_TEST(the_last_device_touched_drives_and_the_screen_is_never_the_gamepad)
{
	auto rig = third_person_rig();
	const float r = rig.controls.stick_radius();
	// W held on a keyboard: forward.
	rig.map.set(code::w, true);
	auto f = rig.frame();
	ENGINE_CHECK(rig.map.device() == InputMap::Device::KeyboardMouse && f.forward() == 1.0);
	// The stick is put down and pulled back: the screen drives, W is not counted, and it is not a gamepad.
	rig.fingers.down(1, 300, 500);
	rig.fingers.moved(1, 300, 500 + r * 0.6f);
	f = rig.frame();
	ENGINE_CHECK(rig.map.device() == InputMap::Device::Screen && !f.gamepad);
	ENGINE_CHECK(!f.is_held(Action::MoveForward));
	ENGINE_CHECK_NEAR(f.forward(), -0.6, 1e-5);
	// A key going down takes it back...
	rig.map.set(code::space, true);
	f = rig.frame();
	ENGINE_CHECK(rig.map.device() == InputMap::Device::KeyboardMouse && f.forward() == 1.0 && !f.gamepad);
	// ...until the screen is touched again: a button.
	const auto roll = rig.button("Roll");
	rig.fingers.down(2, roll.x, roll.y);
	f = rig.frame();
	ENGINE_CHECK(rig.map.device() == InputMap::Device::Screen && down(f, "Roll") && !f.gamepad);
	ENGINE_CHECK(!f.is_held(Action::Jump)); // Space is the keyboard's: not counted while the screen drives.
	// The pad takes it, and its frames say gamepad.
	PadState pad;
	pad.connected = true;
	pad.buttons[0] = true;
	rig.map.set_gamepad(pad);
	f = rig.frame();
	ENGINE_CHECK(rig.map.device() == InputMap::Device::Gamepad && f.gamepad);
	// A drag gives it back to the screen.
	rig.fingers.down(3, 1000, 300);
	rig.fingers.moved(3, 1010, 300);
	f = rig.frame();
	ENGINE_CHECK(rig.map.device() == InputMap::Device::Screen && !f.gamepad && f.look_x > 0);
}

ENGINE_TEST(two_buttons_at_once_and_lifting_off_a_button_releases_it)
{
	auto rig = third_person_rig();
	const auto roll = rig.button("Roll"), shoulder = rig.button("Shoulder");
	rig.fingers.down(1, roll.x, roll.y);
	rig.fingers.down(2, shoulder.x + 3, shoulder.y - 3);
	auto f = rig.frame();
	ENGINE_CHECK(down(f, "Roll") && down(f, "Shoulder") && went_down(f, "Roll") && went_down(f, "Shoulder"));
	ENGINE_CHECK(f.was_pressed(Action::Shoulder));
	ENGINE_CHECK(rig.controls.buttons()[1].held && rig.controls.buttons()[2].held && !rig.controls.buttons()[0].held);
	// Held on: still down, not pressed again.
	f = rig.frame();
	ENGINE_CHECK(down(f, "Roll") && down(f, "Shoulder") && !went_down(f, "Roll") && !went_down(f, "Shoulder"));
	// One lifts: only that one lets go.
	rig.fingers.up(1);
	f = rig.frame();
	ENGINE_CHECK(!down(f, "Roll") && down(f, "Shoulder"));
	ENGINE_CHECK(!rig.controls.buttons()[1].held && rig.controls.buttons()[2].held);
	// A finger sliding off its button lets it go as well.
	rig.fingers.moved(2, shoulder.x + 400, shoulder.y);
	f = rig.frame();
	ENGINE_CHECK(!down(f, "Shoulder"));
	rig.fingers.up(2);
	f = rig.frame();
	ENGINE_CHECK(!down(f, "Roll") && !down(f, "Shoulder") && rig.fingers.fingers() == 0);
	// Everything released (the game paused): nothing stays held.
	rig.fingers.down(4, roll.x, roll.y);
	(void)rig.frame();
	rig.fingers.reset();
	rig.map.release_all();
	f = rig.frame();
	ENGINE_CHECK(!down(f, "Roll"));
}

ENGINE_TEST(fingers_keep_their_roles_as_the_android_host_gave_them)
{
	// TouchFingers is the Android host's TouchInput without Android's events (Dead Signal uses it directly).
	TouchFingers fingers;
	fingers.set_stick_radius(100);
	fingers.set_classifier([](float x, float) { return x < 500 ? TouchRole::MoveStick : x < 1000 ? TouchRole::AimStick : TouchRole::Ui; });
	fingers.down(7, 100, 100);
	fingers.down(8, 200, 200); // A second finger on the move stick's side does nothing.
	fingers.down(9, 600, 100);
	fingers.moved(7, 100, 300); // Past the rim: the centre follows.
	fingers.moved(9, 660, 180);
	ENGINE_CHECK(fingers.move().held && fingers.move().dy == 1.0f && fingers.move().amount == 1.0f && fingers.move().centre_y == 200.0f);
	ENGINE_CHECK_NEAR(fingers.aim().dx, 0.6, 1e-6);
	ENGINE_CHECK_NEAR(fingers.aim().dy, 0.8, 1e-6);
	ENGINE_CHECK(fingers.fingers() == 3);
	fingers.down(10, 1200, 50);
	ENGINE_CHECK(fingers.ui_down() && fingers.ui_x() == 1200.0f);
	fingers.moved(10, 1210, 60);
	fingers.up(10);
	ENGINE_CHECK(!fingers.ui_down() && fingers.ui_x() == 1210.0f); // Stays where it lifted.
	fingers.up(7);
	ENGINE_CHECK(!fingers.move().held && fingers.move().amount == 0.0f);
	fingers.moved(42, 1, 1); // A finger that is not down: ignored.
	fingers.up(42);
	fingers.reset();
	ENGINE_CHECK(fingers.fingers() == 0 && !fingers.aim().held);
}

// ---- Milestone 14, slice 2e: a button for each line of what can be done, and taps ----

namespace {

constexpr float phone_w = 1640, phone_h = 720;
using std::chrono::milliseconds;

const std::string proof_input = third_person_input + "input_action \"Interact\" key:E\ninput_action \"InteractNext\" key:Tab\n";

InteractionOffer offer_of(std::size_t lines, const std::string &way_out = {})
{
	InteractionOffer offer;
	offer.target = lines ? 41 : 0;
	for (std::size_t i = 0; i < lines; ++i) offer.lines.push_back({"act" + std::to_string(i), "Do number " + std::to_string(i), "", i == 0, offer.target});
	offer.way_out = way_out;
	return offer;
}

bool held(const InputFrame &frame, std::string_view action) { return frame.named_held[*frame.names->action_index(action)] != 0; }

const TouchControls::PlacedButton *fixed(const TouchControls &controls, std::string_view action)
{
	for (const auto &b : controls.buttons())
		if (b.action == action) return &b;
	return nullptr;
}

// The open screen on the look's side, clear of every button.
constexpr float open_x = 900, open_y = 250;

// Two fingers on the open screen are a tap or a look, by how long and how far; what each gave.
struct Told {
	bool tap = false;
	double look = 0;
};
Told finger(float from_x, float dx, std::int64_t held_us, std::int64_t told_us, bool back = false)
{
	Rig rig(effective_touch_layout({}, bindings_of(proof_input)), bindings_of(proof_input));
	const InteractionOffer nothing;
	rig.controls.show_offer(&nothing, false);
	(void)rig.controls.read(rig.fingers);
	const auto start = std::chrono::seconds(5);
	rig.fingers.down(1, from_x, open_y, start);
	Told told;
	const auto read = [&](std::int64_t us) {
		rig.fingers.pass(start + std::chrono::microseconds(us));
		const auto touch = rig.controls.read(rig.fingers);
		told.tap = told.tap || touch.tap.has_value();
		for (const auto &[axis, by] : touch.motion)
			if (axis == "look_x") told.look += by;
	};
	read(1000);
	if (dx != 0) rig.fingers.moved(1, from_x + dx, open_y, start + milliseconds(20));
	if (back) rig.fingers.moved(1, from_x, open_y, start + milliseconds(40));
	read(told_us); // The last frame before the lift is told of.
	rig.fingers.up(1, start + std::chrono::microseconds(held_us));
	read(told_us + 1000);
	return told;
}

} // namespace

ENGINE_TEST(a_tap_and_a_look_are_told_apart_at_the_limits)
{
	const float reach = touch_tap_reach * dp;
	const auto at_the_limit = finger(open_x, reach, 200'000, 190'000);
	ENGINE_CHECK(at_the_limit.tap && at_the_limit.look == 0);
	const auto too_far = finger(open_x, reach + 0.5f, 60'000, 50'000);
	ENGINE_CHECK(!too_far.tap && too_far.look > 0);
	const auto too_long = finger(open_x, reach, 201'000, 190'000);
	ENGINE_CHECK(!too_long.tap && too_long.look > 0);
	// Out and back is a look that ends where it began.
	const auto and_back = finger(open_x, reach + 0.5f, 60'000, 50'000, true);
	ENGINE_CHECK(!and_back.tap);
	ENGINE_CHECK_NEAR(and_back.look, 0.0, 1e-4);
	// Told of late, but lifted in time: a tap still; and not when the frame came much later.
	const auto late = finger(open_x, 4, 195'000, 240'000);
	ENGINE_CHECK(late.tap && late.look == 0);
	const auto later = finger(open_x, 4, 195'000, 260'000);
	ENGINE_CHECK(!later.tap && later.look > 0);
	// The stick's side as well: there a tap is a tap, and no step.
	const auto on_the_stick = finger(300, 0, 100'000, 90'000);
	ENGINE_CHECK(on_the_stick.tap);

	// Never both and never neither, all over the limits.
	for (std::int64_t ms = 150; ms <= 330; ms += 6)
		for (float dx = 1; dx < 40; dx += 1.7f) {
			const auto told = finger(open_x, dx, ms * 1000, ms * 1000 - 500);
			if (told.tap == (told.look != 0)) std::fprintf(stderr, "%lld ms, %.1f px: %d and %f\n", static_cast<long long>(ms), double(dx), told.tap, told.look);
			ENGINE_REQUIRE(told.tap == (told.look == 0));
			ENGINE_REQUIRE(told.tap == (ms <= 200 && dx <= reach));
		}
}

ENGINE_TEST(what_a_look_was_kept_back_is_not_lost)
{
	// The same drag with and without taps watched: as much look in the end, and the stick where the thumb is.
	double looked[2]{};
	float pushed[2]{};
	for (const bool watched : {false, true}) {
		Rig rig(effective_touch_layout({}, bindings_of(proof_input)), bindings_of(proof_input));
		const InteractionOffer nothing;
		rig.controls.show_offer(watched ? &nothing : nullptr, false);
		(void)rig.controls.read(rig.fingers);
		rig.fingers.down(1, open_x, open_y, milliseconds(1000));
		rig.fingers.down(2, 300, 500, milliseconds(1000));
		for (int i = 1; i <= 12; ++i) {
			const auto at = milliseconds(1000 + 16 * i);
			rig.fingers.moved(1, open_x + 5 * float(i), open_y, at);
			rig.fingers.moved(2, 300, 500 - 6 * float(i), at);
			rig.fingers.pass(at);
			const auto touch = rig.controls.read(rig.fingers);
			ENGINE_CHECK(!touch.tap);
			for (const auto &[axis, by] : touch.motion)
				if (axis == "look_x") looked[watched] += by;
			for (const auto &[axis, value] : touch.axes)
				if (axis == "move_y") pushed[watched] = value;
		}
	}
	ENGINE_CHECK(looked[0] > 0 && pushed[0] > 0.5f);
	ENGINE_CHECK_NEAR(looked[0], looked[1], 1e-3);
	ENGINE_CHECK_NEAR(double(pushed[0]), double(pushed[1]), 1e-6);

	// A finger that rests is a look after a moment, without moving any more; a cancelled one is nothing.
	Rig rig(effective_touch_layout({}, bindings_of(proof_input)), bindings_of(proof_input));
	const InteractionOffer nothing;
	rig.controls.show_offer(&nothing, false);
	(void)rig.controls.read(rig.fingers);
	rig.fingers.down(1, open_x, open_y, milliseconds(1000));
	rig.fingers.moved(1, open_x + 8, open_y, milliseconds(1100));
	rig.fingers.pass(milliseconds(1249));
	ENGINE_CHECK_EQ(rig.fingers.take_look().x, 0.0f);
	rig.fingers.pass(milliseconds(1251));
	ENGINE_CHECK_EQ(rig.fingers.take_look().x, 8.0f);
	rig.fingers.reset();
	rig.fingers.down(1, open_x, open_y, milliseconds(2000));
	rig.fingers.reset(); // Android's cancel.
	rig.fingers.up(1, milliseconds(2050));
	const auto touch = rig.controls.read(rig.fingers);
	ENGINE_CHECK(!touch.tap && touch.motion.empty());
}

ENGINE_TEST(two_taps_and_a_thumb_on_the_stick_are_all_heard)
{
	Rig rig(effective_touch_layout({}, bindings_of(proof_input)), bindings_of(proof_input));
	rig.controls.arrange(phone_w, phone_h, dp);
	const InteractionOffer nothing;
	rig.controls.show_offer(&nothing, false);
	(void)rig.frame();
	rig.fingers.down(1, 300, 500, milliseconds(1000));
	rig.fingers.moved(1, 300, 400, milliseconds(1020));
	// One thumb walks and another finger looks round; a third taps: on the picture's middle, a quarter up.
	rig.fingers.down(2, open_x, open_y, milliseconds(1100));
	rig.fingers.moved(2, open_x + 60, open_y, milliseconds(1130));
	rig.fingers.down(3, phone_w / 2, phone_h / 2 - 90, milliseconds(1140));
	rig.fingers.moved(3, phone_w / 2 + 3, phone_h / 2 - 88, milliseconds(1160)); // It rolls as it lifts.
	rig.fingers.up(3, milliseconds(1200));
	const auto frame = rig.frame();
	ENGINE_REQUIRE(frame.tap.has_value());
	ENGINE_CHECK_NEAR(frame.tap->right, 0.0, 1e-6);
	ENGINE_CHECK_NEAR(frame.tap->up, 0.25, 1e-6);
	ENGINE_CHECK_NEAR(frame.tap->ago, 0.06, 1e-9); // From when it came down.
	ENGINE_CHECK(frame.move_y > 0.5f && frame.look_x > 0);
	ENGINE_CHECK(!rig.frame().tap); // Once.
	// On a button a tap presses it and goes no further.
	const Point roll = rig.button("Roll");
	rig.fingers.down(4, roll.x, roll.y, milliseconds(1300));
	rig.fingers.up(4, milliseconds(1350));
	const auto pressed = rig.frame();
	ENGINE_CHECK(!pressed.tap && pressed.went_down("Roll").value_or(false));
}

// In a scene with nothing to use everything is as before: no taps, no context buttons, and Interact's button its own.
ENGINE_TEST(a_scene_with_nothing_to_use_has_the_controls_it_had)
{
	Rig rig(shooter_touch_layout(), InputBindings::shooter_defaults());
	rig.controls.show_offer(nullptr, true);
	ENGINE_CHECK(fixed(rig.controls, "Interact")->shown);
	for (const auto &b : rig.controls.context_buttons()) ENGINE_CHECK(!b.shown);
	rig.fingers.down(1, open_x, open_y, milliseconds(1000));
	rig.fingers.moved(1, open_x + 3, open_y, milliseconds(1010));
	const auto first = rig.frame();
	ENGINE_CHECK(first.look_x > 0); // At once.
	rig.fingers.up(1, milliseconds(1020));
	ENGINE_CHECK(!rig.frame().tap);
}

ENGINE_TEST(context_buttons_cover_neither_each_other_nor_anything_else)
{
	struct Shape {
		std::string name;
		TouchLayout layout;
	};
	std::vector<Shape> shapes;
	shapes.push_back({"proof", effective_touch_layout({}, bindings_of(proof_input))});
	shapes.push_back({"shooter", shooter_touch_layout()});
	std::string many = proof_input;
	for (const char *name : {"One", "Two", "Three", "Four"}) many += "input_action \"" + std::string(name) + "\" key:F\n";
	shapes.push_back({"six buttons", effective_touch_layout({}, bindings_of(many))});
	ENGINE_CHECK(shapes.back().layout.buttons.size() == 6);
	auto right_handed = shapes[0].layout;
	right_handed.stick->right = true;
	for (auto &b : right_handed.buttons) b.left = !b.left;
	shapes.push_back({"stick on the right", right_handed});
	for (const auto &folder : {fs::path(GAMEENGINE_TEST_TEMPLATES_DIR) / "Blank" / "Project", fs::path(GAMEENGINE_TEST_TEMPLATES_DIR) / "ThirdPerson" / "Project",
			fs::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter", fs::path(GAMEENGINE_SAMPLES_DIR) / "InteractionProof"}) {
		const auto settings = runtime::read_project_settings(folder);
		ENGINE_REQUIRE(static_cast<bool>(settings));
		shapes.push_back({folder.parent_path().filename().string() + "/" + folder.filename().string(), effective_touch_layout(settings.value().touch, settings.value().input)});
	}
	struct Size {
		float w, h, density;
	};
	for (const auto &shape : shapes)
		for (const Size size : {Size{1640, 720, 2}, Size{1600, 720, 2}, Size{2400, 1080, 3}, Size{1920, 1080, 3}, Size{1280, 720, 2}}) {
			TouchControls controls(shape.layout);
			controls.arrange(size.w, size.h, size.density);
			const auto offer = offer_of(4, "Stand up");
			controls.show_offer(&offer, true);
			const float u = size.density;
			float narrowest = 1000;
			const auto &places = controls.context_buttons();
			const auto wrong = [&](const char *what, std::size_t i) {
				std::fprintf(stderr, "%s at %.0fx%.0f: button %zu %s\n", shape.name.c_str(), double(size.w), double(size.h), i, what);
				ENGINE_CHECK(false);
			};
			for (std::size_t i = 0; i < places.size(); ++i) {
				const auto &a = places[i];
				const float left = a.x - a.width / 2, right = a.x + a.width / 2, top = a.y - a.height / 2, bottom = a.y + a.height / 2;
				narrowest = std::min(narrowest, a.width / u);
				if (!a.shown) wrong("is not shown", i);
				if (left < 0 || top < 0 || right > size.w || bottom > size.h) wrong("leaves the screen", i);
				const bool mirrored = shape.layout.stick && shape.layout.stick->right;
				if (shape.layout.stick && (mirrored ? right > size.w * 0.58f : left < size.w * 0.42f)) wrong("is on the stick's side", i);
				if (right > size.w - 56 * u && top < 56 * u) wrong("covers the pause button", i);
				for (std::size_t j = i + 1; j < places.size(); ++j)
					if (std::abs(places[j].x - a.x) < (places[j].width + a.width) / 2 && std::abs(places[j].y - a.y) < (places[j].height + a.height) / 2) wrong("covers another", i);
				for (const auto &b : controls.buttons()) {
					if (!b.shown) continue;
					const float dx = b.x - std::clamp(b.x, left, right), dy = b.y - std::clamp(b.y, top, bottom);
					if (std::hypot(dx, dy) < b.radius * 1.2f) wrong(("covers " + b.action).c_str(), i);
				}
			}
			if (size.w == 1640) std::printf("%-26s 1640x720: buttons %.0f x %.0f dp\n", shape.name.c_str(), double(narrowest), double(places[0].height / u));
			ENGINE_CHECK(places[0].height / u >= 30); // Still for a finger; 44 where nothing is in the way.
			if (size.w == 1640) ENGINE_CHECK_NEAR(places[0].height / u, 44.0, 0.01);
		}
}

ENGINE_TEST(no_action_is_shown_twice)
{
	for (const auto &lines : {proof_input, std::string()}) {
		const auto bindings = lines.empty() ? InputBindings{} : bindings_of(lines);
		auto layout = effective_touch_layout({}, bindings);
		layout.buttons.push_back({"InteractNext", 330, 40, false, false, 24, "NEXT"}); // A game's own layout may name it.
		TouchControls controls(layout);
		controls.arrange(phone_w, phone_h, dp);
		ENGINE_REQUIRE(fixed(controls, "InteractNext") && (fixed(controls, "Interact") || !lines.empty()));
		for (std::size_t n = 0; n <= 4; ++n)
			for (const std::string way_out : {"", "Stand up"})
				for (const bool scripts : {false, true}) {
					const auto offer = offer_of(n, way_out);
					controls.show_offer(&offer, scripts);
					// Every line on one button, in order, and the way out on its own; nothing else.
					std::vector<std::string> shown;
					for (const auto &b : controls.context_buttons())
						if (b.shown) shown.push_back(b.way_out ? "out: " + b.text : b.line.action);
					std::vector<std::string> wanted;
					for (const auto &line : offer.lines) wanted.push_back(line.action);
					if (!way_out.empty()) wanted.push_back("out: Stand up");
					ENGINE_CHECK(shown == wanted);
					// Interact does the marked line, and InteractNext marks another: neither has a button beside the lines'.
					ENGINE_CHECK(!fixed(controls, "InteractNext")->shown);
					if (const auto *interact = fixed(controls, "Interact")) ENGINE_CHECK_EQ(interact->shown, scripts && offer.empty());
				}
		InteractionOffer rising;
		rising.doing = "Getting up";
		controls.show_offer(&rising, false);
		for (const auto &b : controls.context_buttons()) ENGINE_CHECK(!b.shown); // Only said.
		ENGINE_CHECK_EQ(controls.doing(), std::string("Getting up"));
	}
}

ENGINE_TEST(fingers_that_are_down_keep_what_they_do_while_the_buttons_change)
{
	Rig rig(effective_touch_layout({}, bindings_of(proof_input)), bindings_of(proof_input));
	rig.controls.arrange(phone_w, phone_h, dp);
	const auto two = offer_of(2), none = offer_of(0), seated = offer_of(3, "Stand up");
	rig.controls.show_offer(&none, true);
	(void)rig.frame();
	rig.fingers.down(1, 300, 500, milliseconds(1000));
	rig.fingers.moved(1, 300, 400, milliseconds(1020));
	const Point jump = rig.button("Jump");
	rig.fingers.down(2, jump.x, jump.y, milliseconds(1000));
	ENGINE_CHECK(held(rig.frame(), "Jump"));
	for (int n = 0; n < 60; ++n) {
		rig.controls.arrange(phone_w, phone_h, dp);
		rig.controls.show_offer(n % 3 == 0 ? &two : n % 3 == 1 ? &seated : &none, n % 2 == 0);
		rig.fingers.pass(milliseconds(1300 + 16 * n));
		const auto frame = rig.frame();
		ENGINE_REQUIRE(frame.move_y > 0.5f);
		ENGINE_REQUIRE(held(frame, "Jump"));
		ENGINE_REQUIRE(!frame.went_down("Jump").value_or(true));
		ENGINE_REQUIRE(!frame.line && !frame.tap);
	}
	ENGINE_CHECK_EQ(rig.fingers.fingers(), std::size_t{2});
}

ENGINE_TEST(a_finger_does_what_its_button_said_once_and_nothing_that_comes_under_it)
{
	Rig rig(effective_touch_layout({}, bindings_of(proof_input)), bindings_of(proof_input));
	rig.controls.arrange(phone_w, phone_h, dp);
	const auto &places = rig.controls.context_buttons();
	auto two = offer_of(2);
	rig.controls.show_offer(&two, false);
	(void)rig.frame();
	rig.fingers.down(1, places[1].x, places[1].y, milliseconds(1000));
	const auto first = rig.frame();
	ENGINE_REQUIRE(first.line.has_value());
	ENGINE_CHECK((*first.line == TouchedLine{41, "act1"}));
	ENGINE_CHECK(places[1].held);
	ENGINE_CHECK(!first.went_down("Interact").value_or(false));
	// Another thing comes under the finger, then the way out and nothing: it presses none of them, though it slides over them all.
	auto other = offer_of(4, "Stand up");
	other.target = 77;
	const InteractionOffer nothing;
	int at = 1;
	for (const InteractionOffer *offer : std::initializer_list<const InteractionOffer *>{&other, &nothing, &other, &two}) {
		rig.controls.show_offer(offer, true);
		for (const auto &place : places) rig.fingers.moved(1, place.x, place.y, milliseconds(1000 + 20 * ++at));
		for (const auto &b : rig.controls.buttons()) {
			rig.fingers.moved(1, b.x, b.y, milliseconds(1000 + 20 * ++at));
			const auto frame = rig.frame();
			ENGINE_CHECK(!frame.line && !frame.tap);
			ENGINE_CHECK(!frame.went_down(b.action).value_or(false));
		}
	}
	rig.fingers.up(1, milliseconds(3000));
	ENGINE_CHECK(!rig.frame().line);
	// The next touch presses again; two at once are one, and a grey line can be pressed too: the chooser says why not.
	two.lines[0].why = "Something is in the way";
	rig.controls.show_offer(&two, false);
	rig.fingers.down(2, places[0].x, places[0].y, milliseconds(4000));
	rig.fingers.up(2, milliseconds(4004)); // Shorter than a frame.
	const auto grey = rig.frame();
	ENGINE_REQUIRE(grey.line.has_value());
	ENGINE_CHECK_EQ(grey.line->action, std::string("act0"));
	// The way out names nothing.
	const auto seated = offer_of(0, "Stand up");
	rig.controls.show_offer(&seated, false);
	rig.fingers.down(3, places[4].x, places[4].y, milliseconds(5000));
	const auto out = rig.frame();
	ENGINE_REQUIRE(out.line.has_value());
	ENGINE_CHECK((*out.line == TouchedLine{}));
}

// The line of what is in the hand is a button like the others, for that thing; PutDown has none beside it (slice 3a).
ENGINE_TEST(a_held_things_line_has_a_button_for_that_thing)
{
	const std::string input = proof_input + "input_action \"PutDown\" key:G\n";
	Rig rig(effective_touch_layout({}, bindings_of(input)), bindings_of(input));
	rig.controls.arrange(phone_w, phone_h, dp);
	ENGINE_CHECK(fixed(rig.controls, "PutDown") == nullptr);
	auto offer = offer_of(2);
	offer.lines[1].object = 99;
	offer.lines[1].puts_down = true;
	rig.controls.show_offer(&offer, false);
	(void)rig.frame();
	const auto &places = rig.controls.context_buttons();
	rig.fingers.down(1, places[1].x, places[1].y, milliseconds(1000));
	const auto put = rig.frame();
	ENGINE_REQUIRE(put.line.has_value());
	ENGINE_CHECK((*put.line == TouchedLine{99, "act1"}));
}

// A double tap on the way out, and a line that goes just before the finger lands: neither is a tap on what is behind.
ENGINE_TEST(a_finger_on_a_button_that_has_just_gone_does_nothing)
{
	const InteractionOffer nothing;
	for (const auto &[ms, spent] : {std::pair{16, true}, {120, true}, {290, true}, {340, false}})
		for (const bool lifted_at_once : {true, false})
			for (const std::size_t place : {std::size_t{4}, std::size_t{0}}) {
				Rig rig(shooter_touch_layout(), InputBindings::shooter_defaults()); // Its Interact comes back as the offer goes.
				rig.controls.arrange(phone_w, phone_h, dp);
				const auto seated = offer_of(1, "Stand up");
				rig.controls.show_offer(&seated, true);
				rig.fingers.pass(milliseconds(1000));
				(void)rig.frame();
				const auto &b = rig.controls.context_buttons()[place];
				const Point at{b.x, b.y};
				rig.controls.show_offer(&nothing, true);
				rig.fingers.pass(milliseconds(1000 + ms));
				(void)rig.frame();
				// The way out lies over Interact's own button, which has come back: later a finger there is for that.
				const bool on_interact = place == 4;
				const auto role = rig.controls.classify(at.x, at.y);
				ENGINE_CHECK_EQ(role == TouchRole::Button, spent || on_interact);
				rig.fingers.down(1, at.x, at.y, milliseconds(1005 + ms));
				if (lifted_at_once) rig.fingers.up(1, milliseconds(1010 + ms));
				const auto frame = rig.frame();
				rig.fingers.up(1, milliseconds(1080 + ms));
				const auto after = rig.frame();
				ENGINE_CHECK_EQ(frame.tap.has_value() || after.tap.has_value(), !spent && !on_interact);
				ENGINE_CHECK(!frame.line && !after.line);
				for (const auto &round : rig.controls.buttons())
					ENGINE_CHECK_EQ(frame.went_down(round.action).value_or(false) || after.went_down(round.action).value_or(false), !spent && on_interact && round.action == "Interact");
			}
	// Interact's own button goes as lines come: a finger on its way there is no tap either.
	Rig rig(shooter_touch_layout(), InputBindings::shooter_defaults());
	rig.controls.arrange(phone_w, phone_h, dp);
	rig.controls.show_offer(&nothing, true);
	rig.fingers.pass(milliseconds(1000));
	(void)rig.frame();
	const auto *use = fixed(rig.controls, "Interact");
	ENGINE_REQUIRE(use->shown);
	const Point at{use->x - use->radius, use->y}; // Its rim, clear of the lines.
	const auto two = offer_of(2);
	rig.controls.show_offer(&two, true);
	const bool clear = std::none_of(rig.controls.context_buttons().begin(), rig.controls.context_buttons().end(), [&](const auto &b) { return b.shown && std::abs(at.x - b.x) <= b.width / 2 && std::abs(at.y - b.y) <= b.height / 2; });
	rig.fingers.down(1, at.x, at.y, milliseconds(1010));
	rig.fingers.up(1, milliseconds(1050));
	const auto frame = rig.frame();
	ENGINE_CHECK(!frame.tap && !frame.went_down("Interact").value_or(false));
	ENGINE_CHECK_EQ(frame.line.has_value(), !clear);
}

ENGINE_TEST(a_thumb_that_takes_hold_of_the_stick_is_no_tap)
{
	Rig rig(effective_touch_layout({}, bindings_of(proof_input)), bindings_of(proof_input));
	rig.controls.arrange(phone_w, phone_h, dp);
	const InteractionOffer nothing;
	rig.controls.show_offer(&nothing, false);
	(void)rig.frame();
	const Point hint = rig.controls.stick_hint();
	const float r = rig.controls.stick_radius();
	struct Place {
		float dx, dy;
		bool tap;
	};
	int id = 0;
	for (const Place p : {Place{0, 0, false}, {r * 0.95f, 0, false}, {0, -r * 0.95f, false}, {r * 1.05f, 0, true}, {0, -r * 1.05f, true}}) {
		const auto at = milliseconds(1000 * ++id);
		rig.fingers.down(id, hint.x + p.dx, hint.y + p.dy, at);
		rig.fingers.up(id, at + milliseconds(80));
		ENGINE_CHECK_EQ(rig.frame().tap.has_value(), p.tap);
	}
	// And it pushes at once, with nothing kept back.
	rig.fingers.down(20, hint.x, hint.y, milliseconds(20000));
	rig.fingers.moved(20, hint.x, hint.y - 15, milliseconds(20010));
	ENGINE_CHECK_NEAR(double(rig.fingers.move().amount), 15.0 / double(r), 1e-6);
}

ENGINE_TEST(a_line_and_a_tap_wait_for_the_next_tick)
{
	InputFrame waiting, quiet, later;
	waiting.line = TouchedLine{5, "open"};
	waiting.tap = ScreenPoint{0.5, 0.25};
	waiting.merge_later(quiet); // A frame without a tick.
	ENGINE_CHECK(waiting.line && waiting.tap);
	later.line = TouchedLine{6, "close"};
	waiting.merge_later(later);
	ENGINE_CHECK_EQ(waiting.line->action, std::string("close"));
	waiting.use_once();
	ENGINE_CHECK(!waiting.line && !waiting.tap);

	InputMap map(InputBindings::shooter_defaults());
	ScreenTouch touch;
	touch.line = TouchedLine{5, "open"};
	map.set_screen_touch(touch);
	map.release_all(); // Pause, or the focus gone.
	ENGINE_CHECK(!map.take(1.0 / 60).line);
}
