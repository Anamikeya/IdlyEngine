#include "bot.h"

#include <cmath>

namespace dead_signal {

engine::net::InputCommand Bot::think(const WorldView &view, const Arena &arena)
{
	++ticks_;
	engine::net::InputCommand in;
	if (!view.me_at) {
		return in;
	}
	const Vec2 me = *view.me_at;
	const engine::net::EntityState *nearest = nullptr;
	float nearest_d = 1e9f;
	const engine::net::EntityState *downed = nullptr;
	float downed_d = 1e9f;
	for (const auto &e : view.world.entities) {
		const Vec2 at{e.x, e.z};
		if (e.kind == static_cast<std::uint8_t>(Kind::Zombie) && !(e.flags & flag_dying)) {
			if (const float d = distance(at, me); d < nearest_d) {
				nearest_d = d;
				nearest = &e;
			}
		} else if (e.kind == static_cast<std::uint8_t>(Kind::Survivor) && e.owner != view.me && (e.flags & flag_down)) {
			if (const float d = distance(at, me); d < downed_d) {
				downed_d = d;
				downed = &e;
			}
		}
	}
	Vec2 move{};
	if (nearest && nearest_d < 3.5f) {
		move = (me - Vec2{nearest->x, nearest->z}) * (1 / std::max(nearest_d, 0.01f)); // Back off.
	} else if (downed) {
		const Vec2 to = Vec2{downed->x, downed->z} - me;
		move = downed_d > 0.8f ? to * (1 / downed_d) : Vec2{};
	} else {
		// Drift on a slow circle near the middle, each bot on its own.
		const float t = static_cast<float>(ticks_) * 0.02f + static_cast<float>(seed_);
		const Vec2 goal{std::cos(t) * 5, std::sin(t * 0.8f) * 5};
		const Vec2 to = goal - me;
		const float l = length(to);
		move = l > 0.5f ? to * (0.6f / l) : Vec2{};
	}
	// Corner out of a wall it is pressed against: slide does the rest.
	(void)arena;
	in.move_x = move.x;
	in.move_y = move.z;
	if (nearest && nearest_d < 18) {
		const Vec2 to = Vec2{nearest->x, nearest->z} - me;
		const float l = std::max(length(to), 0.01f);
		in.aim_x = to.x / l;
		in.aim_y = to.z / l;
		in.buttons = button_fire;
	}
	return in;
}

} // namespace dead_signal
