#pragma once
// Touches on the phone's screen (Milestone 8, D7): Android's motion events to the fingers of gameplay::TouchFingers,
// which tracks them on every platform (Milestone 11: tested on Windows). The names here are kept for the hosts that use
// them (the engine's game host and Dead Signal's). See touch_fingers.h for the roles a finger can have.
#include <android/input.h>
#include <engine/gameplay/touch_fingers.h>

namespace engine::android_host {

using TouchRole = gameplay::TouchRole;
using Stick = gameplay::Stick;
using Point = gameplay::Point;

class TouchInput : public gameplay::TouchFingers {
public:
	// A motion event; true when it was a touch this handled.
	bool handle(const AInputEvent *event);
};

} // namespace engine::android_host
