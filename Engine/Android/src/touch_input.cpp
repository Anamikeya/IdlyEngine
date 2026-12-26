#include "touch_input.h"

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
	const auto id_at = [&](std::size_t i) { return AMotionEvent_getPointerId(event, i); };
	switch (masked) {
	case AMOTION_EVENT_ACTION_DOWN:
	case AMOTION_EVENT_ACTION_POINTER_DOWN:
		down(id_at(index), AMotionEvent_getX(event, index), AMotionEvent_getY(event, index));
		break;
	case AMOTION_EVENT_ACTION_MOVE:
		for (std::size_t i = 0; i < AMotionEvent_getPointerCount(event); ++i) {
			moved(id_at(i), AMotionEvent_getX(event, i), AMotionEvent_getY(event, i));
		}
		break;
	case AMOTION_EVENT_ACTION_UP:
	case AMOTION_EVENT_ACTION_POINTER_UP:
		moved(id_at(index), AMotionEvent_getX(event, index), AMotionEvent_getY(event, index));
		up(id_at(index));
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
