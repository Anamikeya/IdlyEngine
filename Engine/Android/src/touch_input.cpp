#include "touch_input.h"

#include <chrono>
#include <cstddef>
#include <cstdint>

namespace engine::android_host {

bool TouchInput::handle(const AInputEvent *event)
{
	if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION) {
		return false;
	}
	const std::int32_t action = AMotionEvent_getAction(event);
	const std::int32_t masked = action & AMOTION_EVENT_ACTION_MASK;
	const std::size_t index =
		std::size_t((action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
	const auto time = [](std::int64_t event_time) { return std::chrono::nanoseconds(event_time); }; // CLOCK_MONOTONIC, as steady_clock.
	const auto now = time(AMotionEvent_getEventTime(event));
	const auto id_at = [&](std::size_t i) { return AMotionEvent_getPointerId(event, i); };
	switch (masked) {
	case AMOTION_EVENT_ACTION_DOWN:
	case AMOTION_EVENT_ACTION_POINTER_DOWN:
		down(id_at(index), AMotionEvent_getX(event, index), AMotionEvent_getY(event, index), now);
		break;
	case AMOTION_EVENT_ACTION_MOVE:
		// With the places since the last event: a finger that went out and came back within it was no tap.
		for (std::size_t h = 0; h < AMotionEvent_getHistorySize(event); ++h) {
			for (std::size_t i = 0; i < AMotionEvent_getPointerCount(event); ++i) {
				moved(id_at(i), AMotionEvent_getHistoricalX(event, i, h), AMotionEvent_getHistoricalY(event, i, h), time(AMotionEvent_getHistoricalEventTime(event, h)));
			}
		}
		for (std::size_t i = 0; i < AMotionEvent_getPointerCount(event); ++i) {
			moved(id_at(i), AMotionEvent_getX(event, i), AMotionEvent_getY(event, i), now);
		}
		break;
	case AMOTION_EVENT_ACTION_UP:
	case AMOTION_EVENT_ACTION_POINTER_UP:
		moved(id_at(index), AMotionEvent_getX(event, index), AMotionEvent_getY(event, index), now);
		up(id_at(index), now);
		break;
	case AMOTION_EVENT_ACTION_CANCEL:
		reset();
		break;
	default:
		return false;
	}
	return true;
}

} // namespace engine::android_host
