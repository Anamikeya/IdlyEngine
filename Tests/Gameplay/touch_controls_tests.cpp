// Touch controls for a game's own actions and axes (Milestone 11, slice 10), on Windows: Game.project's touch lines,
// the layouts made from bindings, and fingers fed to gameplay::TouchFingers, read by TouchControls into an InputMap, as
// the Android host does. No device, no window.

#include "engine/gameplay/input.h"
#include "engine/gameplay/touch_controls.h"
#include "engine/gameplay/touch_fingers.h"
#include "engine/runtime/project_settings.h"
#include "engine/test/test.h"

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
