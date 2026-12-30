#pragma once
// On-screen touch controls for a game's own actions and axes (Milestone 11, slice 10). Platform-free: the Android host
// feeds the fingers (touch_fingers.h) and draws the controls (player/game_hud.h); tests do the same on Windows.
//
// Game.project names them (repeatable lines, after the game's input lines; names are the game's own):
//   touch_stick left move_x move_y sprint "Sprint"      a floating stick on the left (or right) of the screen driving
//                                                       two axes (across, forward); pushed to the rim forward it holds
//                                                       the sprint action, if one is named
//   touch_stick left actions                            the same, holding MoveForward/Back/Left/Right instead (a game
//                                                       with Move actions and no move axes)
//   touch_look look_x look_y scale 1                    a drag on the rest of the screen moves two axes as the mouse
//   touch_button "Roll" at 168 52 radius 28 label "ROLL" a button for an action, its centre in dp from the bottom-right
//                                                       corner (`at 20 40 left top`: from another corner)
// With none of them the layout is made from the bindings (effective_touch_layout). With any of them that is the whole
// layout: no touch_stick line means no stick, no touch_look line no look drag.
//
// In a scene with things to use (Milestone 14, slice 2e) every line of what can be done has a button of its own, with its text, and
// so has the way out: context buttons, up to four and one. They have places for as long as the screen and the layout stay, beside
// the thumb and clear of everything else, and only what they say comes and goes (show_offer). So no layout is made anew, and
// a finger that is down keeps what it is doing. `Interact` and `InteractNext` have no button of their own while there is something
// to press for; with nothing in reach Interact's is there only for scripts. A tap on the open screen is a tap on what is there; the
// circle where the stick is drawn is not open screen, nor for a moment the place of a button that has just gone.
#include <engine/core/Result.hpp>
#include <engine/gameplay/input.h>
#include <engine/gameplay/interaction_choice.h>
#include <engine/gameplay/touch_fingers.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <set>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::gameplay {

struct TouchStickDef {
	bool right = false; // The side of the screen it sits on: left by default.
	// The two axes it drives (across, forward). Both empty: it drives the actions MoveForward, MoveBack, MoveLeft and
	// MoveRight instead, each held past a third of the push (`touch_stick left actions`), for a game with no move axes.
	std::string x_axis, y_axis;
	std::string sprint; // An action held while the stick is pushed to the rim forward; empty for none.
	[[nodiscard]] bool by_actions() const noexcept { return x_axis.empty() && y_axis.empty(); }
	bool operator==(const TouchStickDef &) const = default;
};

struct TouchLookDef {
	std::string x_axis, y_axis;
	float scale = 1; // Times the drag: 1 turns about 50 degrees across a 160 dp hand-width.
	bool operator==(const TouchLookDef &) const = default;
};

struct TouchButtonDef {
	std::string action;
	float x = 0, y = 0;           // The centre, in dp from the corner.
	bool left = false, top = false; // The corner: bottom right unless these say otherwise.
	float radius = 28;            // In dp.
	std::string label;            // What it says; the action's name in capitals when the line gives none.
	bool operator==(const TouchButtonDef &) const = default;
};

inline constexpr std::size_t max_touch_buttons = 16;
inline constexpr std::size_t max_touch_label = 16;
// Automatic layouts make at most this many buttons.
inline constexpr std::size_t max_auto_touch_buttons = 6;
// The host's pause button, square, so far from the top right corner. In dp.
inline constexpr float touch_pause_size = 44, touch_pause_margin = 12;
// A context button's size in dp; less only where a game's own layout leaves no room.
inline constexpr float context_button_width = 116, context_button_height = 44;
inline constexpr std::size_t max_context_buttons = choice_lines + 1;
// A tap moves at most so many dp (and lasts at most TouchFingers::tap_time).
inline constexpr float touch_tap_reach = 10;
// So long after a button has gone a finger that comes down in its place was meant for it: it presses nothing and is no tap.
inline constexpr TouchFingers::Time touch_gone_time = std::chrono::milliseconds(300);

struct TouchLayout {
	std::optional<TouchStickDef> stick;
	std::optional<TouchLookDef> look;
	std::vector<TouchButtonDef> buttons;
	[[nodiscard]] bool empty() const noexcept { return !stick && !look && buttons.empty(); }
	bool operator==(const TouchLayout &) const = default;
};

// One Game.project line's value after its key, and back. Every word is checked but the names, which only the game's
// bindings can check (check_touch_*).
Result<TouchStickDef> parse_touch_stick(std::string_view value);
Result<TouchLookDef> parse_touch_look(std::string_view value);
Result<TouchButtonDef> parse_touch_button(std::string_view value);
std::string write_touch_stick(const TouchStickDef &);
std::string write_touch_look(const TouchLookDef &);
std::string write_touch_button(const TouchButtonDef &);
// Each part's names against the bindings the game plays with (effective_bindings): axes are axes, actions actions.
Result<void> check_touch_stick(const TouchStickDef &, const InputBindings &);
Result<void> check_touch_look(const TouchLookDef &, const InputBindings &);
Result<void> check_touch_button(const TouchButtonDef &, const InputBindings &);
// All of them, the button count and no action on two buttons.
Result<void> validate_touch_layout(const TouchLayout &, const InputBindings &);

// The phone's layout before Milestone 11, for the shooter's fixed actions: a left stick on move_x/move_y that sprints,
// a look drag, and FIRE, JUMP, RELOAD and USE (Interact) where they always were.
TouchLayout shooter_touch_layout();
// The layout a game plays with: its own touch lines; else, for a game with no input lines, shooter_touch_layout();
// else one made from its bindings: a stick on move_x/move_y (sprinting with Sprint; without those axes, on the Move
// actions if it has any), a look drag on look_x/look_y, and
// a button for every other action but the Move* ones, at most six, in an arc at the bottom right.
TouchLayout effective_touch_layout(const TouchLayout &own, const InputBindings &project_input);

// The screen touch of a stick at (x right, y forward, within the unit circle; none for no finger on it) with buttons
// held and tapped, as TouchControls::read gives it for the same fingers.
ScreenTouch screen_touch_for(const TouchLayout &, std::optional<Point> stick, const std::vector<std::string> &held,
	const std::vector<std::string> &tapped);

// A layout placed on a screen: where a finger lands, and what the fingers mean for the game's input.
class TouchControls {
public:
	struct PlacedButton {
		std::string action, label;
		float x = 0, y = 0, radius = 0; // In pixels.
		bool held = false;              // A finger is on it (as of the last read).
		bool shown = true;              // False while its action has the context buttons instead.
		std::optional<TouchFingers::Time> gone{}; // When it was last taken away.
	};
	struct ContextButton {
		float x = 0, y = 0, width = 0, height = 0; // The middle and the size, in pixels.
		bool shown = false;
		bool way_out = false;   // The last of them, always the same.
		TouchedLine line;       // What a finger on it asks for.
		std::string text, why;  // `why`: it cannot be done just now; a finger on it has that said.
		bool held = false;
		std::optional<TouchFingers::Time> gone{}; // As above.
	};

	TouchControls() = default;
	explicit TouchControls(TouchLayout layout) : layout_(std::move(layout)) {}
	[[nodiscard]] const TouchLayout &layout() const noexcept { return layout_; }

	// Places the controls on a width x height pixel screen at `pixels_per_dp` (Android's density, 1 at 160 dpi).
	void arrange(float width, float height, float pixels_per_dp);
	[[nodiscard]] const std::vector<PlacedButton> &buttons() const noexcept { return buttons_; }
	// Once a frame, after the game's ticks and before drawing: what can be done now, as the chooser has it (null in a scene with
	// nothing to use), and whether the scene has scripts, which may want Interact when no thing does.
	void show_offer(const InteractionOffer *offer, bool scripts);
	// The lines' in their order and then the way out's; those not shown keep their place.
	[[nodiscard]] const std::array<ContextButton, max_context_buttons> &context_buttons() const noexcept { return context_; }
	// What only goes on by itself, to be said where the way out would be: "Getting up".
	[[nodiscard]] const std::string &doing() const noexcept { return doing_; }
	[[nodiscard]] float stick_radius() const noexcept { return stick_radius_; }
	// Where the stick's hint is drawn while no thumb is on it.
	[[nodiscard]] Point stick_hint() const noexcept { return stick_hint_; }
	[[nodiscard]] float density() const noexcept { return density_; }

	// A new finger's role: a context button that is shown or has just gone; else a button within 1.2 of its radius; else the stick's side of the screen (its 42%); else the
	// look drag; else nothing. The host keeps its own areas (a pause button) before asking.
	[[nodiscard]] TouchRole classify(float x, float y) const;
	// The index of the button at a point, as classify sees it. Context buttons are not among them.
	[[nodiscard]] std::optional<std::size_t> button_at(Point p) const;

	// Once a frame, before the game's ticks: the fingers (their taps and drag taken) to the game's input. It goes by what the
	// buttons said when it was called last, which is what the person saw. In a scene with things to use the fingers' taps are watched.
	ScreenTouch read(TouchFingers &fingers);
	void feed(TouchFingers &fingers, InputMap &map) { map.set_screen_touch(read(fingers)); }

private:
	TouchLayout layout_;
	std::vector<PlacedButton> buttons_;
	float width_ = 0, height_ = 0, density_ = 1, stick_radius_ = 55;
	Point stick_hint_{};

	void place_context();
	void show_buttons();
	[[nodiscard]] std::optional<std::size_t> context_at(Point p) const;
	[[nodiscard]] bool just_gone(Point p) const; // On the place of a button that was there a moment ago.
	std::array<ContextButton, max_context_buttons> context_;
	bool things_ = false, offers_ = false, scripts_ = false;
	std::string doing_;
	TouchFingers::Time now_{}; // The fingers' at the last read.
	// Touches that came down on something else than what is under them now: they press nothing until they are lifted.
	std::set<std::uint64_t> spent_;
};

} // namespace engine::gameplay
