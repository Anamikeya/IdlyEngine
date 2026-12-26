#include <engine/gameplay/touch_fingers.h>

#include <algorithm>
#include <cmath>

namespace engine::gameplay {

void TouchFingers::reset()
{
	fingers_.clear();
	move_ = {};
	aim_ = {};
	look_finger_ = -1;
	look_ = {};
	taps_.clear();
	ui_finger_ = -1;
	ui_down_ = false;
}

Point TouchFingers::take_look()
{
	const Point turned = look_;
	look_ = {};
	return turned;
}

std::vector<Point> TouchFingers::buttons_held() const
{
	std::vector<Point> held;
	for (const auto &f : fingers_) {
		if (f.role == TouchRole::Button) {
			held.push_back({f.x, f.y});
		}
	}
	return held;
}

std::vector<Point> TouchFingers::take_button_taps()
{
	std::vector<Point> taps;
	taps.swap(taps_);
	return taps;
}

void TouchFingers::down(int id, float x, float y)
{
	TouchRole role = classify_ ? classify_(x, y) : TouchRole::Ui;
	// One finger per stick, per look and on the UI: a second one there does nothing. Buttons take any number.
	if ((role == TouchRole::MoveStick && move_.held) || (role == TouchRole::AimStick && aim_.held) ||
		(role == TouchRole::Look && look_finger_ >= 0) ||
		(role == TouchRole::Ui && ui_finger_ >= 0)) {
		role = TouchRole::Ignored;
	}
	fingers_.push_back({id, role, x, y});
	switch (role) {
	case TouchRole::MoveStick:
	case TouchRole::AimStick: {
		Stick &stick = role == TouchRole::MoveStick ? move_ : aim_;
		stick = {};
		stick.held = true;
		stick.centre_x = x;
		stick.centre_y = y;
		update_stick(stick, x, y);
		break;
	}
	case TouchRole::Look:
		look_finger_ = id;
		break;
	case TouchRole::Button:
		taps_.push_back({x, y});
		break;
	case TouchRole::Ui:
		ui_finger_ = id;
		ui_down_ = true;
		ui_x_ = x;
		ui_y_ = y;
		break;
	case TouchRole::Ignored:
		break;
	}
}

void TouchFingers::moved(int id, float x, float y)
{
	const auto it = std::find_if(fingers_.begin(), fingers_.end(), [&](const Finger &f) { return f.id == id; });
	if (it == fingers_.end()) {
		return;
	}
	const float dx = x - it->x, dy = y - it->y;
	it->x = x;
	it->y = y;
	switch (it->role) {
	case TouchRole::MoveStick:
		update_stick(move_, x, y);
		break;
	case TouchRole::AimStick:
		update_stick(aim_, x, y);
		break;
	case TouchRole::Look:
	case TouchRole::Button:
		look_.x += dx;
		look_.y += dy;
		break;
	case TouchRole::Ui:
		ui_x_ = x;
		ui_y_ = y;
		break;
	case TouchRole::Ignored:
		break;
	}
}

void TouchFingers::up(int id)
{
	const auto it = std::find_if(fingers_.begin(), fingers_.end(), [&](const Finger &f) { return f.id == id; });
	if (it == fingers_.end()) {
		return;
	}
	switch (it->role) {
	case TouchRole::MoveStick:
		move_ = {};
		break;
	case TouchRole::AimStick:
		aim_ = {};
		break;
	case TouchRole::Look:
		look_finger_ = -1;
		break;
	case TouchRole::Ui:
		ui_finger_ = -1;
		ui_down_ = false;
		break;
	case TouchRole::Button:
	case TouchRole::Ignored:
		break;
	}
	fingers_.erase(it);
}

void TouchFingers::update_stick(Stick &stick, float x, float y) const
{
	float dx = (x - stick.centre_x) / stick_radius_, dy = (y - stick.centre_y) / stick_radius_;
	const float length = std::sqrt(dx * dx + dy * dy);
	if (length > 1) {
		// Past the rim the centre follows the thumb, so turning back answers at once.
		stick.centre_x += (dx / length) * (length - 1) * stick_radius_;
		stick.centre_y += (dy / length) * (length - 1) * stick_radius_;
		dx /= length;
		dy /= length;
	}
	stick.x = x;
	stick.y = y;
	stick.dx = dx;
	stick.dy = dy;
	stick.amount = std::min(length, 1.0f);
}

} // namespace engine::gameplay
