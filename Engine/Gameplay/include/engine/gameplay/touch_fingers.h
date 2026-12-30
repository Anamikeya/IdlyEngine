#pragma once
// Fingers on a touch screen (Milestone 8, D7; Milestone 11 moved it out of the Android host so it builds and is tested
// on every platform). A host passes each finger's down, move and up; the platform's own event types stay in the host
// (engine::android_host::TouchInput reads Android's). Each finger gets a role where it lands, kept until it lifts:
//   Ui         ImGui's mouse, one finger at a time (menus, the pause button)
//   MoveStick  a floating thumb-stick whose centre is where the thumb came down
//   AimStick   a second one, for twin-stick games
//   Look       a drag that turns the view; its movement adds up until the host takes it
//   Button     a finger on one of the host's on-screen buttons; any number at once, and a button finger that slides
//              also turns the view (fire and aim with one thumb)
// A host that wants taps on the open screen asks for them (watch_taps, Milestone 14): a finger that is neither on a button nor
// on the UI, moves at most so far and lifts within tap_time is a tap and nothing else. Until that is decided its movement is
// kept back; once it is no tap all of it counts, so a look loses nothing. A circle can be kept out of it: where the stick is drawn.
// No dependencies: Dead Signal's Android host uses it alone.
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace engine::gameplay {

enum class TouchRole { Ui, MoveStick, AimStick, Look, Button, Ignored };

struct Stick {
	bool held = false;
	float centre_x = 0, centre_y = 0, x = 0, y = 0;
	// Where the thumb is from the centre, -1 to 1 on each axis (y down the screen), clamped to the unit circle.
	float dx = 0, dy = 0;
	// How far it is pushed, 0 to 1.
	float amount = 0;
};

struct Point {
	float x = 0, y = 0;
};

class TouchFingers {
public:
	// When something happened, by any clock that is the same for every call. A host without taps need not say.
	using Time = std::chrono::nanoseconds;
	// A finger down for longer than this is no tap.
	static constexpr Time tap_time = std::chrono::milliseconds(200);
	// How late the platform may tell of a lift: only so long after tap_time does pass() call a resting finger no tap.
	static constexpr Time late = std::chrono::milliseconds(50);

	// Radius of a stick's travel, in pixels.
	void set_stick_radius(float pixels) { stick_radius_ = pixels; }
	// Decides each new finger's role from where it lands.
	void set_classifier(std::function<TouchRole(float x, float y)> classify) { classify_ = std::move(classify); }
	// One finger, by the platform's id for it: it came down, it moved, it lifted. A move or lift of a finger that is not
	// down is ignored.
	void down(int id, float x, float y, Time at = {});
	void moved(int id, float x, float y, Time at = {});
	void up(int id, Time at = {});
	// Taps from now on: fingers that moved at most `pixels` from where they came down. 0 (as at first): none, and every finger's
	// movement counts at once. A finger that comes down within `radius` of `not_here` is no tap: its movement counts at once.
	void watch_taps(float pixels, Point not_here = {}, float radius = 0);
	// Once a frame while taps are watched: fingers that have been down too long for a tap turn the view, or push the stick, from here on.
	void pass(Time now);
	// The latest time any call has given.
	Time now() const { return now_; }
	// Where and when the taps since the last call came down; cleared by it.
	struct Tap {
		Point at;
		Time down_at{};
	};
	std::vector<Tap> take_taps();
	// Every finger lifted: the window went away, or the screen changed.
	void reset();

	const Stick &move() const { return move_; }
	const Stick &aim() const { return aim_; }
	// Whether a finger is turning the view now.
	bool looking() const { return look_finger_ >= 0; }
	// The view's turn since the last call, in pixels; cleared by the call.
	Point take_look();
	// Where the button fingers are now.
	std::vector<Point> buttons_held() const;
	// Where button fingers came down since the last call, so a tap shorter than a frame still counts; cleared by it.
	std::vector<Point> take_button_taps();
	// The same with a number for each touch, another one each time a finger comes down: what a finger was put on can be told from
	// what is under it now.
	struct ButtonFinger {
		Point at;
		std::uint64_t touch = 0;
	};
	std::vector<ButtonFinger> button_fingers() const;
	std::vector<ButtonFinger> take_button_downs();
	// The UI finger: where it is and whether it is down. It stays where it lifted, so a tap's release lands on its button.
	bool ui_down() const { return ui_down_; }
	float ui_x() const { return ui_x_; }
	float ui_y() const { return ui_y_; }
	// Fingers on the screen now.
	std::size_t fingers() const { return fingers_.size(); }

private:
	struct Finger {
		int id = -1;
		TouchRole role = TouchRole::Ignored;
		float x = 0, y = 0;
		std::uint64_t touch = 0;
		bool open = false; // It may still be a tap.
		float down_x = 0, down_y = 0;
		Time down_at{};
	};
	void update_stick(Stick &stick, float x, float y) const;
	// It is no tap: what it did so far counts.
	void no_tap(Finger &finger);

	std::function<TouchRole(float, float)> classify_;
	std::vector<Finger> fingers_;
	Stick move_, aim_;
	int look_finger_ = -1;
	Point look_{};
	std::vector<ButtonFinger> downs_;
	std::vector<Tap> taps_;
	std::uint64_t touches_ = 0;
	float tap_reach_ = 0, no_tap_radius_ = 0;
	Point no_tap_at_{};
	Time now_{};
	int ui_finger_ = -1;
	bool ui_down_ = false;
	float ui_x_ = 0, ui_y_ = 0;
	float stick_radius_ = 120;
};

} // namespace engine::gameplay
