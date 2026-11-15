#pragma once
// Touches on the phone's screen (Milestone 8, D7). Each finger gets a role where it lands, kept until it lifts:
//   Ui         ImGui's mouse, one finger at a time (menus, the pause button)
//   MoveStick  a floating thumb-stick whose centre is where the thumb came down
//   AimStick   a second one, for twin-stick games
//   Look       a drag that turns the view; its movement adds up until the host takes it
//   Button     a finger on one of the host's on-screen buttons; any number at once, and a button finger that slides
//              also turns the view (fire and aim with one thumb)
#include <android/input.h>
#include <functional>
#include <vector>

namespace engine::android_host {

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

class TouchInput {
public:
	// Radius of a stick's travel, in pixels.
	void set_stick_radius(float pixels) { stick_radius_ = pixels; }
	// Decides each new finger's role from where it lands.
	void set_classifier(std::function<TouchRole(float x, float y)> classify) { classify_ = std::move(classify); }
	// A motion event; true when it was a touch this handled.
	bool handle(const AInputEvent *event);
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
	};
	void down(int id, float x, float y);
	void moved(int id, float x, float y);
	void up(int id);
	void update_stick(Stick &stick, float x, float y) const;

	std::function<TouchRole(float, float)> classify_;
	std::vector<Finger> fingers_;
	Stick move_, aim_;
	int look_finger_ = -1;
	Point look_{};
	std::vector<Point> taps_;
	int ui_finger_ = -1;
	bool ui_down_ = false;
	float ui_x_ = 0, ui_y_ = 0;
	float stick_radius_ = 120;
};

} // namespace engine::android_host
