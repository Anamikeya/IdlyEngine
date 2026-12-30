#pragma once

// Input actions. Gameplay reads actions, never devices; a host feeds an InputMap whatever device codes it has.
//
// Milestone 10 (slice 6): a game names its own actions (buttons) and axes in Game.project (InputBindings), each bound
// to keys, mouse buttons, mouse movement, gamepad buttons, sticks and triggers. A project that names none plays with
// InputBindings::shooter_defaults(): the fixed actions below on the keys they always had, plus a gamepad. The fixed
// actions stay: wherever a named action has one of their names, it drives that action too, so the built-in rules
// (Game) read the same InputFrame as before.

#include <engine/core/Result.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::gameplay {

enum class Action : std::uint8_t {
	MoveForward,
	MoveBack,
	MoveLeft,
	MoveRight,
	Jump,
	Sprint,
	Fire,
	Reload,
	Interact, // E: for scripts' doors, buttons and switches (Milestone 6).
	Shoulder, // Q: a third-person camera changes shoulders (Milestone 10).
	Count,
};

inline constexpr std::size_t action_count = static_cast<std::size_t>(Action::Count);

// Each action's name, as Lua's engine.input and the headless runner's --input files spell it.
inline constexpr std::array<std::string_view, action_count> action_names{
	"MoveForward", "MoveBack", "MoveLeft", "MoveRight", "Jump", "Sprint", "Fire", "Reload", "Interact", "Shoulder"};
[[nodiscard]] constexpr std::string_view to_string(Action action) noexcept
{
	const auto index = static_cast<std::size_t>(action);
	return index < action_count ? action_names[index] : std::string_view("unknown");
}
[[nodiscard]] constexpr std::optional<Action> action_named(std::string_view name) noexcept
{
	for (std::size_t i = 0; i < action_count; ++i)
		if (action_names[i] == name) return static_cast<Action>(i);
	return std::nullopt;
}

// ---- Bindings (Milestone 10) ----

// Where a binding reads from. Keys use GLFW's key codes; mouse buttons 0 to 7 (0 left, 1 right, 2 middle); mouse axes
// 0 (X, right) and 1 (Y, down); gamepad buttons and axes GLFW's gamepad numbering (PadState).
enum class InputSource : std::uint8_t { Key, MouseButton, MouseAxis, PadButton, PadAxis };

struct InputBinding {
	InputSource source = InputSource::Key;
	int code = 0;
	// -1: counts the other way. On an axis, a key or button gives -1 instead of +1, a stick or the mouse is reversed;
	// on an action, a stick or trigger is down when pushed past half way that way.
	float sign = 1;
	bool operator==(const InputBinding&) const = default;
};

inline constexpr std::size_t max_input_actions = 64, max_input_axes = 64, max_bindings_per_input = 16;
inline constexpr std::size_t max_input_name = 32;

// A button the game names: down while any of its bindings is.
struct InputActionDef {
	std::string name;
	std::vector<InputBinding> bindings;
	bool operator==(const InputActionDef&) const = default;
};

// A value the game names, the sum of its bindings: keys and buttons give 1 (or -1), sticks and triggers -1 to 1 past
// their dead zone, together clamped to -1..1; mouse movement adds its movement since the last frame, in device units.
// Then times `scale`, and negated when `invert`.
struct InputAxisDef {
	std::string name;
	std::vector<InputBinding> bindings;
	float dead_zone = 0.15f; // Of sticks and triggers, 0 to 0.95: nearer the middle reads 0, the rest is rescaled to 0..1.
	float scale = 1;         // Not 0; at most 1000 either way.
	bool invert = false;
	bool operator==(const InputAxisDef&) const = default;
};

// What a game's input is made of, from Game.project's input_action and input_axis lines. Empty: the project names
// none, and plays with shooter_defaults().
struct InputBindings {
	std::vector<InputActionDef> actions;
	std::vector<InputAxisDef> axes;

	[[nodiscard]] bool empty() const noexcept { return actions.empty() && axes.empty(); }
	[[nodiscard]] std::optional<std::size_t> action_index(std::string_view name) const noexcept;
	[[nodiscard]] std::optional<std::size_t> axis_index(std::string_view name) const noexcept;
	// The fixed actions on the keys and mouse they always had, a gamepad besides (A jumps, the left stick moves, the
	// right stick looks, the right trigger fires), and the axes move_x, move_y, look_x and look_y.
	static InputBindings shooter_defaults();
	bool operator==(const InputBindings&) const = default;
};

// The bindings a game plays with: its own, or shooter_defaults() when it names none.
[[nodiscard]] std::shared_ptr<const InputBindings> effective_bindings(const InputBindings&);

// Names unique, 1 to max_input_name letters, digits or '_' starting with a letter; counts and settings in range.
Result<void> validate_input_bindings(const InputBindings&);
// One Game.project line's value after its key, and back:
//   input_action "Jump" key:Space pad:A
//   input_axis "move_y" keys:S,W pad:LeftY- dead_zone 0.2 scale 1 invert 0
// Binding words: key:<Space|A..Z|0..9|LeftShift|...>, keys:<negative>,<positive> (an axis only), mouse:<Left|Right|
// Middle|Button4..Button8|X|Y> (X and Y for an axis only), pad:<A|B|X|Y|LeftBumper|RightBumper|Back|Start|Guide|
// LeftThumb|RightThumb|DpadUp|DpadRight|DpadDown|DpadLeft|LeftX|LeftY|RightX|RightY|LeftTrigger|RightTrigger>; a
// trailing '-' reverses one (sign -1). docs/PLAYER.md lists every key name.
Result<InputActionDef> parse_input_action(std::string_view value);
Result<InputAxisDef> parse_input_axis(std::string_view value);
std::string write_input_action(const InputActionDef&);
std::string write_input_axis(const InputAxisDef&);
// One binding word as parse reads it ("key:Space", "pad:LeftY-"); empty for a binding no word can name.
std::string write_input_binding(const InputBinding&);
// What a game with things to use should be told of its input (Milestone 14, slice 2d), a sentence each: two actions on one key,
// button or trigger, which one press would do both of, and no action to use a thing with, or to mark another line of the list.
// An axis is looked at too, but only against the actions of that list: walking has a key as an action and as an axis.
[[nodiscard]] std::vector<std::string> interaction_input_problems(const InputBindings&);

// ---- One fixed tick's worth of input ----

// What only a screen says of things that can be used (Milestone 14, slice 2e); interaction_choice.h does it. A finger on the button
// of one line of what can be done, as the button said: the object, 0 for the one that is the target in that tick, and the action's
// id, empty for the way out.
struct TouchedLine {
	std::uint64_t object = 0;
	std::string action;
	bool operator==(const TouchedLine&) const = default;
};
// A tap on the open screen: a direction from the camera, by where it is in the picture, right and up of its middle in halves of
// its height. 0 1 is the upper edge whatever the screen's shape, and the side edges of a 1640x720 screen are at 2.28.
struct ScreenPoint {
	double right = 0, up = 0;
	double ago = 0; // Seconds since the finger came down: it was aimed at the picture of that moment.
	bool operator==(const ScreenPoint&) const = default;
};

struct InputFrame {
	std::array<bool, action_count> held{};
	std::array<bool, action_count> pressed{}; // Went down since the previous frame, even if already released.
	// The game's named actions and axes, in the order of `names` (null for a frame made without bindings, such as {}).
	std::shared_ptr<const InputBindings> names;
	std::vector<std::uint8_t> named_held, named_pressed;
	std::vector<float> axes;
	// The part of each axis (in `axes`, by the same index) that is mouse movement: movement, not a position, so a host
	// that gives several frames to one tick adds it up (merge_later), and the tick that reads it uses it up
	// (use_motion). Empty or shorter than `axes`: the rest is 0.
	std::vector<float> axis_motion;
	// The axes named move_x (right) and move_y (forward), -1 to 1, when the bindings have them; else 0.
	float move_x = 0, move_y = 0;
	// The look this frame in mouse units, for Game::look: look_x's and look_y's mouse movement, and their sticks at
	// InputMap::stick_look_speed units a second.
	double look_x = 0, look_y = 0;
	bool gamepad = false; // The gamepad drove this frame (it was touched last).
	// As presses: kept until a tick has seen them. Scripts are not told of them.
	std::optional<TouchedLine> line;
	std::optional<ScreenPoint> tap;

	[[nodiscard]] bool is_held(Action action) const noexcept { return held[static_cast<std::size_t>(action)]; }
	[[nodiscard]] bool was_pressed(Action action) const noexcept { return pressed[static_cast<std::size_t>(action)]; }
	// Forward and right, -1 to 1: the move axes when they are off center, else the move actions.
	[[nodiscard]] double forward() const noexcept;
	[[nodiscard]] double right() const noexcept;
	// By name: a named action of `names`, else a fixed action. Empty for a name neither knows.
	[[nodiscard]] std::optional<bool> down(std::string_view name) const noexcept;
	[[nodiscard]] std::optional<bool> went_down(std::string_view name) const noexcept;
	// A named axis of `names`; move_x and move_y also from the move actions. Empty for a name it does not know.
	[[nodiscard]] std::optional<float> axis(std::string_view name) const noexcept;
	// Adds `later`'s presses to this frame's, for a host that gives several frames to one tick: held states and axes
	// are `later`'s, presses are kept from both, and so is the mouse movement in the axes (axis_motion). Named presses
	// and movement are kept only while the names stay the same.
	void merge_later(const InputFrame& later);
	// Takes the mouse movement out of the axes once a tick has read it, so the next tick sees only newer movement.
	void use_motion();
	// The same for all that is read once: presses, the line and the tap of a screen, and the movement.
	void use_once();
	// Neither held nor pressed, by its name, the fixed action of that name with it: somebody else had the press (Milestone 14).
	void take_out(std::string_view name) noexcept;
	// Fills the fixed actions from named actions of the same names, and move_x/move_y from the axes of those names.
	void fill_fixed();
};

// Device codes for InputMap::set(). They equal GLFW's key codes for the keyboard; mouse buttons follow from 1000.
namespace code {
inline constexpr int space = 32;
inline constexpr int a = 'A', d = 'D', e = 'E', q = 'Q', r = 'R', s = 'S', w = 'W';
inline constexpr int left_shift = 340;
inline constexpr int mouse_left = 1000;
inline constexpr int mouse_button = 1000; // mouse_button + n for button n.
} // namespace code

// A gamepad's state, as GLFW's gamepad API gives it but with no GLFW in gameplay: buttons in GLFW_GAMEPAD_BUTTON order,
// sticks -1 to 1 (Y down is positive), triggers 0 (released) to 1.
struct PadState {
	static constexpr std::size_t button_count = 15, axis_count = 6;
	bool connected = false;
	std::array<bool, button_count> buttons{};
	std::array<float, axis_count> axes{};
};

// What on-screen touch controls give a frame (Milestone 11, touch_controls.h makes it from the fingers), by the game's
// own names. Names the bindings do not have are ignored.
struct ScreenTouch {
	std::vector<std::string> held;   // Actions a finger is on now.
	std::vector<std::string> tapped; // Actions a finger came down on since the last one, so a tap within a frame counts.
	// A stick's position on an axis, -1 to 1, before the axis's dead zone and scale.
	std::vector<std::pair<std::string, float>> axes;
	// Movement on an axis (a drag), in mouse units, as mouse:X and mouse:Y give it.
	std::vector<std::pair<std::string, double>> motion;
	// Of things that can be used: a line's button a finger came down on, and a tap on the open screen, since the last one.
	std::optional<TouchedLine> line;
	std::optional<ScreenPoint> tap;
};

// Turns device state into actions and axes. A press shorter than a frame still reaches the next take(). Whichever
// device was touched last drives (a key or mouse button going down, the mouse moved; a pad button going down, a stick
// or trigger pushed past half way; on the screen an action going down or tapped, a stick leaving the centre, crossing
// its dead zone outward or moving screen_retake from where it was when the screen last drove, a drag):
// only its holds and axes count. Presses count from all.
class InputMap {
public:
	enum class Device : std::uint8_t { KeyboardMouse, Gamepad, Screen };
	// A stick held all the way turns the look this many mouse units a second.
	static constexpr double stick_look_speed = 1000;
	// Mouse movement adding up to at least this many units, across and down together, touches the mouse. While the
	// gamepad drives, the movement is kept, and counts in full once the mouse takes over.
	static constexpr double mouse_touch = 2;
	// While another device drives, a touch stick moved this far on an axis (of its -1 to 1) takes the screen back.
	static constexpr float screen_retake = 0.25f;

	InputMap();
	explicit InputMap(InputBindings bindings);
	// shooter_defaults(): WASD, mouse button fires, Space jumps, Shift sprints, R reloads, E interacts, Q changes
	// shoulders, and a gamepad.
	static InputMap shooter_defaults();

	[[nodiscard]] const InputBindings& bindings() const noexcept { return *bindings_; }
	[[nodiscard]] const std::shared_ptr<const InputBindings>& shared_bindings() const noexcept { return bindings_; }
	// Adds a key or mouse button (code::mouse_button + n) to the action of that name, making it if need be.
	void bind(int device_code, Action action);
	// Keys and mouse buttons (code::mouse_button + n) the bindings read, ascending: what a host polls.
	[[nodiscard]] const std::vector<int>& device_codes() const noexcept { return codes_; }
	[[nodiscard]] bool reads_gamepad() const noexcept { return reads_pad_; }

	// Current state of a device code. Codes nothing is bound to are ignored.
	void set(int device_code, bool down);
	// Mouse movement since the last call, in device units (right and down are positive).
	void move_mouse(double dx, double dy);
	// The first gamepad's state now; a pad that is not connected reads as released.
	void set_gamepad(const PadState& pad);
	// The screen's touch controls now (Milestone 11). A stick goes into its axes through each axis's dead zone (inside it
	// 0, outside it the push itself, so half a push is half the axis) and scale; a drag goes in as look movement, used
	// by the next take() as the mouse's is. The screen is a device of its own: InputFrame::gamepad stays false for it.
	void set_screen_touch(const ScreenTouch& screen);
	// Releases everything, for when the host stops delivering input (the cursor was released).
	void release_all();
	[[nodiscard]] Device device() const noexcept { return device_; }
	// The frame since the last take; `seconds` is how long that was, for sticks that turn the look.
	[[nodiscard]] InputFrame take(double seconds = 0);

private:
	void rebuild();
	void touch(Device device);
	[[nodiscard]] bool binding_down(const InputBinding& binding) const;
	[[nodiscard]] static bool kind_of(const InputBinding& binding, Device device) noexcept;

	std::shared_ptr<const InputBindings> bindings_;
	std::vector<int> codes_;
	bool reads_pad_ = false;
	std::map<int, bool> down_;
	PadState pad_;
	double mouse_dx_ = 0, mouse_dy_ = 0;
	double mouse_travel_ = 0; // Mouse movement, across and down together, since the gamepad took over.
	std::vector<std::uint8_t> pressed_;
	// The screen's state: actions held, stick positions and drag movement by action and axis index.
	std::vector<std::uint8_t> screen_held_;
	std::vector<float> screen_axes_;
	// Where each stick axis was when the screen last drove: while another device drives, a push this far from it
	// (screen_retake) takes the screen back, so a thumb resting on the stick is not ignored for good.
	std::vector<float> screen_anchor_;
	std::vector<double> screen_motion_;
	std::optional<TouchedLine> screen_line_;
	std::optional<ScreenPoint> screen_tap_;
	Device device_ = Device::KeyboardMouse;
};

} // namespace engine::gameplay
