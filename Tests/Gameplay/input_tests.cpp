// Game-defined input (Milestone 10, slice 6): bindings in Game.project, read and written; devices to actions and axes
// through InputMap with synthetic keyboard, mouse and gamepad state (no real pad is assumed); the defaults against the
// fixed actions the shooter always had.

#include "engine/gameplay/input.h"
#include "engine/runtime/project_settings.h"
#include "engine/test/test.h"

#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

using namespace engine;
using namespace engine::gameplay;

namespace {

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

const std::string header = "ENGINE_PROJECT 1\nname \"Game\"\nstart_scene \"main.scene\"\n";

runtime::ProjectSettings parse_ok(const std::string& lines)
{
	auto parsed = runtime::parse_project_settings(header + lines);
	if (!parsed) std::fprintf(stderr, "%s\n", parsed.error().message.c_str());
	ENGINE_REQUIRE(static_cast<bool>(parsed));
	return std::move(parsed.value());
}

std::string parse_error(const std::string& lines)
{
	const auto parsed = runtime::parse_project_settings(header + lines);
	ENGINE_REQUIRE(!parsed);
	return parsed.error().message;
}

std::size_t action(const InputFrame& frame, std::string_view name)
{
	const auto index = frame.names->action_index(name);
	ENGINE_REQUIRE(index.has_value());
	return *index;
}

float axis_of(const InputFrame& frame, std::string_view name)
{
	const auto value = frame.axis(name);
	ENGINE_REQUIRE(value.has_value());
	return *value;
}

PadState pad()
{
	PadState p;
	p.connected = true;
	return p;
}

constexpr int pad_a = 0, pad_left_x = 0, pad_left_y = 1, pad_right_x = 2, pad_right_trigger = 5;

} // namespace

ENGINE_TEST(bindings_are_read_from_game_project_and_written_back)
{
	const auto s = parse_ok(
		"input_action \"Jump\" key:Space pad:A\n"
		"input_action \"Fire\" mouse:Left pad:RightTrigger\n"
		"input_action \"Roll\" key:LeftControl pad:B pad:LeftY+\n"
		"input_axis \"move_y\" keys:S,W pad:LeftY- dead_zone 0.2 invert 0\n"
		"input_axis \"look_x\" mouse:X pad:RightX scale 1.5\n"
		"input_axis \"zoom\" key:Up key:Down- invert 1\n");
	ENGINE_REQUIRE(s.input.actions.size() == 3 && s.input.axes.size() == 3);
	const auto& jump = s.input.actions[0];
	ENGINE_CHECK_EQ(jump.name, std::string("Jump"));
	ENGINE_CHECK((jump.bindings == std::vector<InputBinding>{{InputSource::Key, 32, 1}, {InputSource::PadButton, 0, 1}}));
	ENGINE_CHECK((s.input.actions[1].bindings == std::vector<InputBinding>{{InputSource::MouseButton, 0, 1}, {InputSource::PadAxis, 5, 1}}));
	const auto& move = s.input.axes[0];
	ENGINE_CHECK((move.bindings == std::vector<InputBinding>{{InputSource::Key, 'S', -1}, {InputSource::Key, 'W', 1}, {InputSource::PadAxis, 1, -1}}));
	ENGINE_CHECK_NEAR(move.dead_zone, 0.2, 1e-6);
	ENGINE_CHECK(!move.invert);
	ENGINE_CHECK_NEAR(s.input.axes[1].scale, 1.5, 0);
	ENGINE_CHECK(s.input.axes[2].invert);
	// Written and read again: the same bindings, and the same text.
	const auto text = runtime::write_project_settings(s);
	ENGINE_CHECK(contains(text, "input_action \"Jump\" key:Space pad:A\n"));
	ENGINE_CHECK(contains(text, "input_axis \"move_y\" keys:S,W pad:LeftY- dead_zone 0.2\n"));
	ENGINE_CHECK(contains(text, "input_axis \"zoom\" key:Up key:Down- invert 1\n"));
	auto again = runtime::parse_project_settings(text);
	ENGINE_REQUIRE(static_cast<bool>(again));
	ENGINE_CHECK((again.value() == s));
	ENGINE_CHECK_EQ(runtime::write_project_settings(again.value()), text);
	// Key and button names are read in any case and written as the documentation spells them.
	const auto loose = parse_ok("input_action \"Use\" key:leftshift pad:x\n");
	ENGINE_CHECK(contains(runtime::write_project_settings(loose), "input_action \"Use\" key:LeftShift pad:X\n"));
}

ENGINE_TEST(bad_input_lines_are_refused_with_their_line)
{
	const auto check = [](const std::string& lines, const std::string& start, const std::string& part) {
		const auto message = parse_error(lines);
		if (!message.starts_with(start) || !contains(message, part)) std::fprintf(stderr, "unexpected: %s\n", message.c_str());
		ENGINE_CHECK(message.starts_with(start));
		ENGINE_CHECK(contains(message, part));
	};
	// The header is lines 1 to 3.
	check("input_action Jump key:Space\n", "line 4: ", "name in quotes");
	check("input_action \"Jump\" key:Spcae\n", "line 4: ", "'Spcae' is not a key name");
	check("\ninput_action \"Jump\" key:Space\ninput_axis \"Jump\" keys:A,D\n", "line 6: ", "named twice");
	check("input_action \"Jump\" keys:A,D\n", "line 4: ", "keys: is for an axis");
	check("input_action \"Aim\" mouse:X\n", "line 4: ", "drives an axis, not an action");
	check("input_axis \"move\" keys:A\n", "line 4: ", "two key names");
	check("input_axis \"move\" pad:Lefty2\n", "line 4: ", "not a gamepad button or axis");
	check("input_axis \"move\" joy:A\n", "line 4: ", "is not key:, keys:, mouse: or pad:");
	check("input_axis \"move\" keys:A,D dead_zone 0.99\n", "line 4: ", "dead_zone takes a number from 0 to 0.95");
	check("input_axis \"move\" keys:A,D scale 0\n", "line 4: ", "scale takes a number that is not 0");
	check("input_axis \"move\" keys:A,D invert yes\n", "line 4: ", "invert is 0 or 1");
	check("input_axis \"move\" keys:A,D invert 1 invert 0\n", "line 4: ", "given twice");
	check("input_action \"2fast\" key:A\n", "line 4: ", "starting with a letter");
	check("input_action \"Pause\" key:Escape\n", "line 4: ", "'Escape' is not a key name");
}

ENGINE_TEST(the_default_bindings_give_the_shooters_fixed_actions)
{
	// The shooter's Game.project names no input: it plays with the defaults, which are what it always had.
	const auto sample = runtime::read_project_settings(std::filesystem::path(GAMEENGINE_SAMPLES_DIR) / "PhysicsShooter");
	ENGINE_REQUIRE(static_cast<bool>(sample));
	ENGINE_CHECK(sample.value().input.empty());
	ENGINE_CHECK((*effective_bindings(sample.value().input) == InputBindings::shooter_defaults()));
	// Written out explicitly, the defaults read back as themselves.
	runtime::ProjectSettings explicit_settings = sample.value();
	explicit_settings.input = InputBindings::shooter_defaults();
	auto again = runtime::parse_project_settings(runtime::write_project_settings(explicit_settings));
	ENGINE_REQUIRE(static_cast<bool>(again));
	ENGINE_CHECK((again.value().input == InputBindings::shooter_defaults()));

	// Each fixed action on its old key or mouse button, and nothing else.
	const std::pair<int, Action> old[] = {{code::w, Action::MoveForward}, {code::s, Action::MoveBack}, {code::a, Action::MoveLeft},
		{code::d, Action::MoveRight}, {code::space, Action::Jump}, {code::left_shift, Action::Sprint}, {code::mouse_left, Action::Fire},
		{code::r, Action::Reload}, {code::e, Action::Interact}, {code::q, Action::Shoulder}};
	auto map = InputMap::shooter_defaults();
	ENGINE_CHECK((map.device_codes() == std::vector<int>{code::space, 'A', 'D', 'E', 'G', 'Q', 'R', 'S', 'W', 258, code::left_shift, code::mouse_left}));
	for (const auto& [device, expected] : old) {
		map.set(device, true);
		const auto down = map.take();
		for (std::size_t i = 0; i < action_count; ++i) {
			ENGINE_CHECK_EQ(down.held[i], i == std::size_t(expected));
			ENGINE_CHECK_EQ(down.pressed[i], i == std::size_t(expected));
		}
		const auto held = map.take();
		ENGINE_CHECK(held.is_held(expected) && !held.was_pressed(expected));
		map.set(device, false);
		const auto up = map.take();
		ENGINE_CHECK(!up.is_held(expected));
	}
	// A key nothing is bound to is ignored; a press shorter than a frame still counts.
	map.set('Z', true);
	map.set(code::space, true);
	map.set(code::space, false);
	const auto tap = map.take();
	ENGINE_CHECK(tap.was_pressed(Action::Jump) && !tap.is_held(Action::Jump));
	// W and D: the move axes say what the move actions do, so the game walks as before.
	map.set(code::w, true);
	map.set(code::d, true);
	const auto walk = map.take();
	ENGINE_CHECK(walk.move_y == 1.0f && walk.move_x == 1.0f);
	ENGINE_CHECK(walk.forward() == 1.0 && walk.right() == 1.0);
	// The mouse looks as it did: its movement in device units, untouched.
	map.move_mouse(12.5, -3);
	const auto look = map.take(1.0 / 60);
	ENGINE_CHECK(look.look_x == 12.5 && look.look_y == -3);
	ENGINE_CHECK(map.take().look_x == 0);
	// A frame with no bindings, as tests and hosts make with {}, still answers.
	const InputFrame none{};
	ENGINE_CHECK(none.down("Jump") == false && !none.down("Roll").has_value());
	ENGINE_CHECK(none.axis("move_y") == 0.0f && !none.axis("look_x").has_value());
	ENGINE_CHECK(none.forward() == 0.0);
}

ENGINE_TEST(axes_have_dead_zones_scale_and_inversion)
{
	InputBindings b;
	b.actions = {{"Jump", {{InputSource::Key, code::space, 1}}}};
	b.axes = {{"steer", {{InputSource::PadAxis, pad_left_x, 1}}, 0.2f, 1, false},
		{"climb", {{InputSource::PadAxis, pad_left_y, -1}}, 0.2f, 1, true},
		{"throttle", {{InputSource::PadAxis, pad_right_trigger, 1}, {InputSource::Key, 'T', 1}}, 0.1f, 2, false},
		{"turn", {{InputSource::Key, 'A', -1}, {InputSource::Key, 'D', 1}}}};
	InputMap map(b);
	auto p = pad();
	p.axes[pad_left_x] = 0.15f; // Inside its dead zone: nothing.
	p.axes[pad_left_y] = -0.6f;
	map.set_gamepad(p);
	auto frame = map.take();
	ENGINE_CHECK_EQ(axis_of(frame, "steer"), 0.0f);
	// -0.6 up, counted the other way (sign -1), past 0.2 rescaled to (0.6 - 0.2) / 0.8, then inverted.
	ENGINE_CHECK_NEAR(axis_of(frame, "climb"), -0.5, 1e-6);
	p.axes[pad_left_x] = -0.6f;
	map.set_gamepad(p);
	ENGINE_CHECK_NEAR(axis_of(map.take(), "steer"), -0.5, 1e-6);
	p.axes[pad_left_x] = 1;
	map.set_gamepad(p);
	ENGINE_CHECK_NEAR(axis_of(map.take(), "steer"), 1.0, 1e-6);
	// Scale doubles the clamped sum: a trigger all the way is 1, so 2.
	p.axes[pad_right_trigger] = 1;
	map.set_gamepad(p);
	ENGINE_CHECK_NEAR(axis_of(map.take(), "throttle"), 2.0, 1e-6);
	// Keys against each other cancel.
	map.set('A', true);
	map.set('D', true);
	ENGINE_CHECK_EQ(axis_of(map.take(), "turn"), 0.0f);
	map.set('D', false);
	ENGINE_CHECK_EQ(axis_of(map.take(), "turn"), -1.0f);
	// An axis nobody named is not there.
	ENGINE_CHECK(!map.take().axis("nope").has_value());
}

ENGINE_TEST(a_synthetic_gamepad_plays)
{
	InputMap map = InputMap::shooter_defaults();
	ENGINE_CHECK(map.reads_gamepad());
	auto p = pad();
	p.buttons[pad_a] = true;                 // Jump.
	p.axes[pad_right_trigger] = 0.8f;        // Fire, past half way.
	p.axes[pad_left_y] = -1;                 // Stick forward: move_y +1.
	p.axes[pad_left_x] = 0.5f;               // And a little right.
	map.set_gamepad(p);
	auto frame = map.take();
	ENGINE_CHECK(frame.gamepad);
	ENGINE_CHECK(frame.was_pressed(Action::Jump) && frame.is_held(Action::Jump));
	ENGINE_CHECK(frame.was_pressed(Action::Fire) && frame.is_held(Action::Fire));
	ENGINE_CHECK_NEAR(frame.move_y, 1.0, 1e-6);
	ENGINE_CHECK_NEAR(frame.move_x, (0.5 - 0.15) / 0.85, 1e-6);
	ENGINE_CHECK_NEAR(frame.forward(), 1.0, 1e-6);
	// Named and fixed agree.
	ENGINE_CHECK(frame.named_held[action(frame, "Jump")] && frame.down("Jump") == true && frame.went_down("Fire") == true);
	// Held on: no new press. Released: up.
	map.set_gamepad(p);
	frame = map.take();
	ENGINE_CHECK(frame.is_held(Action::Jump) && !frame.was_pressed(Action::Jump));
	p.buttons[pad_a] = false;
	p.axes[pad_right_trigger] = 0.2f;
	map.set_gamepad(p);
	frame = map.take();
	ENGINE_CHECK(!frame.is_held(Action::Jump) && !frame.is_held(Action::Fire));
	// The right stick turns the look at stick_look_speed a second, as long as the frame was.
	p.axes[pad_right_x] = 1;
	map.set_gamepad(p);
	frame = map.take(0.5);
	ENGINE_CHECK_NEAR(frame.look_x, (1 - 0.15) / 0.85 * InputMap::stick_look_speed * 0.5, 1e-6);
	// Unplugged: everything lets go.
	map.set_gamepad(PadState{});
	frame = map.take(0.5);
	ENGINE_CHECK(frame.move_y == 0 && frame.look_x == 0 && !frame.is_held(Action::MoveForward));
}

ENGINE_TEST(whichever_device_was_touched_last_drives)
{
	InputMap map = InputMap::shooter_defaults();
	ENGINE_CHECK(map.device() == InputMap::Device::KeyboardMouse);
	map.set(code::w, true); // W held: forward.
	ENGINE_CHECK_EQ(map.take().forward(), 1.0);
	// The stick is pushed back: the pad drives now, and W is not counted while it does.
	auto p = pad();
	p.axes[pad_left_y] = 0.8f;
	map.set_gamepad(p);
	auto frame = map.take();
	ENGINE_CHECK(map.device() == InputMap::Device::Gamepad && frame.gamepad);
	ENGINE_CHECK(!frame.is_held(Action::MoveForward));
	ENGINE_CHECK(frame.forward() < -0.7);
	// A stick resting a little off centre does not take the pad back once the keyboard is touched...
	map.set(code::space, true);
	frame = map.take();
	ENGINE_CHECK(map.device() == InputMap::Device::KeyboardMouse && !frame.gamepad);
	ENGINE_CHECK(frame.is_held(Action::MoveForward) && frame.forward() == 1.0);
	// ...until it is pushed past half way again.
	p.axes[pad_left_y] = 0.3f;
	map.set_gamepad(p);
	ENGINE_CHECK(map.device() == InputMap::Device::KeyboardMouse);
	p.axes[pad_left_y] = 0.9f;
	map.set_gamepad(p);
	ENGINE_CHECK(map.device() == InputMap::Device::Gamepad);
	// Moving the mouse takes it back; a twitch of under mouse_touch does not.
	map.move_mouse(0.5, 0.5);
	ENGINE_CHECK(map.device() == InputMap::Device::Gamepad);
	map.move_mouse(4, 0);
	ENGINE_CHECK(map.device() == InputMap::Device::KeyboardMouse);
	// A press counts from either device, whichever drives.
	map.set(code::space, false);
	(void)map.take();
	p.buttons[pad_a] = true;
	map.set_gamepad(p);
	map.set(code::space, true);
	frame = map.take();
	ENGINE_CHECK(frame.was_pressed(Action::Jump));
	// Releasing everything (the mouse let go) forgets what was held and pressed.
	map.release_all();
	frame = map.take();
	ENGINE_CHECK(!frame.is_held(Action::Jump) && !frame.was_pressed(Action::Jump) && frame.forward() == 0.0);
}

ENGINE_TEST(presses_wait_for_a_tick_and_names_resolve_in_merged_frames)
{
	InputBindings b;
	b.actions = {{"Roll", {{InputSource::Key, 'C', 1}}}, {"Jump", {{InputSource::Key, code::space, 1}}}};
	InputMap map(b);
	map.set('C', true);
	map.set('C', false);
	InputFrame tick = map.take();
	// A second frame before the tick: the press is kept, the hold is the later frame's.
	tick.merge_later(map.take());
	ENGINE_CHECK(tick.went_down("Roll") == true && tick.down("Roll") == false);
	// A fixed action named by the game drives the fixed one too; one it does not name is still known.
	map.set(code::space, true);
	tick.merge_later(map.take());
	ENGINE_CHECK(tick.is_held(Action::Jump) && tick.was_pressed(Action::Jump));
	ENGINE_CHECK(tick.down("Fire") == false);
	ENGINE_CHECK(!tick.down("Dance").has_value());
	// bind() adds a key to a fixed action, making the action when the bindings lack it.
	map.bind(code::mouse_left, Action::Fire);
	map.set(code::mouse_left, true);
	ENGINE_CHECK(map.take().is_held(Action::Fire));
}

// Review fix: slow aiming while the pad drives comes as steps under mouse_touch; they add up, and none is lost.
ENGINE_TEST(slow_mouse_movement_adds_up_while_the_pad_drives)
{
	InputMap map = InputMap::shooter_defaults();
	auto p = pad();
	p.buttons[pad_a] = true;
	map.set_gamepad(p);
	ENGINE_CHECK(map.device() == InputMap::Device::Gamepad);
	// A frame of 1 unit: the pad still drives and the look is the stick's (still), but the movement is kept.
	map.move_mouse(1, 0);
	auto frame = map.take(1.0 / 144);
	ENGINE_CHECK(map.device() == InputMap::Device::Gamepad);
	ENGINE_CHECK_EQ(frame.look_x, 0.0);
	// A second 1-unit frame comes to mouse_touch: the mouse drives, with both steps.
	map.move_mouse(1, 0);
	ENGINE_CHECK(map.device() == InputMap::Device::KeyboardMouse);
	frame = map.take(1.0 / 144);
	ENGINE_CHECK_NEAR(frame.look_x, 2.0, 1e-9);
	ENGINE_CHECK_NEAR(axis_of(frame, "look_x"), 2.0, 1e-6);
	// From then on every step counts, however small.
	map.move_mouse(0.5, 0);
	frame = map.take(1.0 / 144);
	ENGINE_CHECK_NEAR(frame.look_x, 0.5, 1e-9);
	ENGINE_CHECK_EQ(map.take().look_x, 0.0); // And once.
	// Movement from before the pad took over is not saved up for later.
	map.move_mouse(1, 0);
	p.buttons[pad_a] = false;
	map.set_gamepad(p);
	p.buttons[pad_a] = true;
	map.set_gamepad(p);
	ENGINE_CHECK(map.device() == InputMap::Device::Gamepad);
	map.move_mouse(1.5, 0);
	map.move_mouse(0.5, 0);
	ENGINE_CHECK(map.device() == InputMap::Device::KeyboardMouse);
	ENGINE_CHECK_NEAR(map.take().look_x, 2.0, 1e-9);
}

// Review fix: a mouse axis is movement. Frames that ran no tick add theirs up; a tick uses it, the next sees none.
ENGINE_TEST(mouse_movement_in_merged_frames_adds_up_and_is_used_once)
{
	InputBindings b;
	b.axes = {{"turn", {{InputSource::MouseAxis, 0, 1}, {InputSource::Key, 'D', 1}}, 0.15f, 0.5f, false}};
	InputMap map(b);
	map.set('D', true);
	map.move_mouse(10, 0);
	InputFrame tick = map.take();
	ENGINE_CHECK_NEAR(axis_of(tick, "turn"), (1 + 10) * 0.5, 1e-6);
	// Two more frames before the tick: their movement adds up, the key's part is the latest frame's.
	map.move_mouse(4, 0);
	tick.merge_later(map.take());
	map.set('D', false);
	map.move_mouse(6, 0);
	tick.merge_later(map.take());
	ENGINE_CHECK_NEAR(axis_of(tick, "turn"), (0 + 10 + 4 + 6) * 0.5, 1e-6);
	// The tick has read it: the next tick, with no new frame, sees no movement, only the key.
	tick.use_motion();
	ENGINE_CHECK_EQ(axis_of(tick, "turn"), 0.0f);
	map.set('D', true);
	tick.merge_later(map.take());
	ENGINE_CHECK_NEAR(axis_of(tick, "turn"), 0.5, 1e-6);
	// A frame made without names (as {} is) carries no movement to add to.
	InputFrame empty;
	empty.merge_later(map.take());
	ENGINE_CHECK_NEAR(axis_of(empty, "turn"), 0.5, 1e-6);
}

ENGINE_TEST(the_screen_is_a_device_of_its_own)
{
	// Milestone 11: on-screen touch controls feed the map by the game's names (touch_controls_tests feeds real fingers).
	InputMap map = InputMap::shooter_defaults();
	ScreenTouch screen;
	screen.held = {"Fire", "NoSuchAction"}; // Names the game does not have are ignored.
	screen.axes = {{"move_y", 0.5f}, {"no_such_axis", 1.0f}};
	screen.motion = {{"look_x", 12.0}};
	map.set_screen_touch(screen);
	ENGINE_CHECK(map.device() == InputMap::Device::Screen);
	auto frame = map.take(0.5);
	ENGINE_CHECK(!frame.gamepad);
	ENGINE_CHECK(frame.is_held(Action::Fire) && frame.was_pressed(Action::Fire));
	ENGINE_CHECK_NEAR(frame.forward(), 0.5, 1e-6); // Half the stick, half the axis: no rescaling past the dead zone.
	ENGINE_CHECK_NEAR(frame.look_x, 12.0, 1e-9);   // The drag, as mouse movement.
	ENGINE_CHECK(!frame.is_held(Action::MoveForward));
	// The same state again: held, not pressed; the drag is spent.
	screen.motion.clear();
	map.set_screen_touch(screen);
	frame = map.take();
	ENGINE_CHECK(frame.is_held(Action::Fire) && !frame.was_pressed(Action::Fire) && frame.look_x == 0.0);
	// A tap: pressed, not held. Within the dead zone, a stick reads 0.
	screen = {};
	screen.tapped = {"Jump"};
	screen.axes = {{"move_x", 0.1f}};
	map.set_screen_touch(screen);
	frame = map.take();
	ENGINE_CHECK(frame.was_pressed(Action::Jump) && !frame.is_held(Action::Jump) && !frame.is_held(Action::Fire));
	ENGINE_CHECK_EQ(frame.right(), 0.0);
	// Keys and the screen: whichever went down last.
	map.set(code::d, true);
	frame = map.take();
	ENGINE_CHECK(map.device() == InputMap::Device::KeyboardMouse && frame.right() == 1.0);
	screen = {};
	screen.held = {"Reload"};
	map.set_screen_touch(screen);
	frame = map.take();
	ENGINE_CHECK(map.device() == InputMap::Device::Screen && frame.is_held(Action::Reload) && frame.right() == 0.0);
	// Released: nothing from the screen stays.
	map.release_all();
	frame = map.take();
	ENGINE_CHECK(!frame.is_held(Action::Reload));
}

ENGINE_TEST(a_thumb_resting_on_the_stick_takes_the_screen_back_when_it_pushes)
{
	// A thumb that stays on the stick while a key or the pad takes over: pushing it on takes the screen back.
	InputMap map = InputMap::shooter_defaults();
	ScreenTouch screen;
	screen.axes = {{"move_y", 0.05f}}; // Resting inside the dead zone.
	map.set_screen_touch(screen);
	ENGINE_CHECK(map.device() == InputMap::Device::Screen);
	(void)map.take();
	map.set(code::d, true);
	(void)map.take();
	ENGINE_CHECK(map.device() == InputMap::Device::KeyboardMouse);
	// Still resting, or a small wobble: the keys keep driving.
	screen.axes = {{"move_y", 0.1f}};
	map.set_screen_touch(screen);
	auto frame = map.take();
	ENGINE_CHECK(map.device() == InputMap::Device::KeyboardMouse && frame.right() == 1.0);
	// Pushed out past the dead zone: the screen drives again, D no longer counts.
	screen.axes = {{"move_y", 0.6f}};
	map.set_screen_touch(screen);
	frame = map.take();
	ENGINE_CHECK(map.device() == InputMap::Device::Screen);
	ENGINE_CHECK_NEAR(frame.forward(), 0.6, 1e-6);
	ENGINE_CHECK_EQ(frame.right(), 0.0);
	// Held outside the dead zone while the pad takes over, then pushed a quarter further: the screen again.
	PadState pad;
	pad.connected = true;
	pad.buttons[0] = true;
	map.set_gamepad(pad);
	(void)map.take();
	ENGINE_CHECK(map.device() == InputMap::Device::Gamepad);
	screen.axes = {{"move_y", 0.7f}};
	map.set_screen_touch(screen);
	(void)map.take();
	ENGINE_CHECK(map.device() == InputMap::Device::Gamepad); // A tenth: not yet.
	screen.axes = {{"move_y", 0.9f}};
	map.set_screen_touch(screen);
	frame = map.take();
	ENGINE_CHECK(map.device() == InputMap::Device::Screen && !frame.gamepad);
	ENGINE_CHECK_NEAR(frame.forward(), 0.9, 1e-6);
}

// Milestone 14, slice 2d: the keys for things to use, a press that somebody else had, and two actions on one key.
ENGINE_TEST(things_are_used_with_e_and_tab_or_y_and_the_left_bumper)
{
	auto map = InputMap::shooter_defaults();
	map.set(69, true);
	map.set(258, true);
	auto frame = map.take();
	ENGINE_CHECK(frame.went_down("Interact").value_or(false) && frame.went_down("InteractNext").value_or(false));
	ENGINE_CHECK(frame.pressed[std::size_t(Action::Interact)]);
	frame.take_out("Interact");
	ENGINE_CHECK(!frame.went_down("Interact").value_or(true) && !frame.down("Interact").value_or(true));
	ENGINE_CHECK(!frame.pressed[std::size_t(Action::Interact)] && !frame.held[std::size_t(Action::Interact)]);
	ENGINE_CHECK(frame.went_down("InteractNext").value_or(false)); // Only the one named.
	frame.take_out("Nothing of the kind");
	auto with_pad = InputMap::shooter_defaults();
	auto p = pad();
	p.buttons[3] = p.buttons[4] = true;
	with_pad.set_gamepad(p);
	frame = with_pad.take();
	ENGINE_CHECK(frame.went_down("Interact").value_or(false) && frame.went_down("InteractNext").value_or(false));
	ENGINE_CHECK(interaction_input_problems(InputBindings::shooter_defaults()).empty());
}

ENGINE_TEST(two_actions_on_one_key_are_reported_for_a_game_with_things_to_use)
{
	const std::string good = "input_action \"Interact\" key:E pad:Y\ninput_action \"InteractNext\" key:Tab pad:LeftBumper\n";
	const auto problems = [&](const std::string& lines) { return interaction_input_problems(parse_ok(lines).input); };
	ENGINE_CHECK(problems(good + "input_action \"Jump\" key:Space pad:A\ninput_axis \"move_y\" keys:S,W pad:LeftY-\n").empty());
	const auto both = problems(good + "input_action \"Reload\" key:R pad:Y\n");
	ENGINE_REQUIRE(both.size() == 1);
	ENGINE_CHECK_EQ(both[0], std::string("Input: \"Interact\" and \"Reload\" are both on pad:Y, so one press does both"));
	ENGINE_CHECK_EQ(problems(good + "input_action \"A\" key:Q\ninput_action \"B\" key:Q pad:Y\n").size(), std::size_t{2});
	// Walking on a key of the list counts; walking that is an action too does not.
	ENGINE_CHECK_EQ(problems(good + "input_axis \"lean\" keys:Q,E\n").size(), std::size_t{1});
	ENGINE_CHECK(problems(good + "input_action \"MoveForward\" key:W\ninput_axis \"move_y\" keys:S,W\n").empty());
	const auto none = problems("input_action \"Jump\" key:Space\n");
	ENGINE_REQUIRE(none.size() == 2);
	ENGINE_CHECK(contains(none[0], "input_action \"Interact\" key:E pad:Y") && contains(none[1], "\"InteractNext\" key:Tab pad:LeftBumper"));
}
