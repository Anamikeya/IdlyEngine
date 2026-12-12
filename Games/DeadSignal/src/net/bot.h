#pragma once
// A stand-in player for tests and for filling a game on one PC (Milestone 8, slice 4): it reads only what a player
// sees (a WorldView) and gives an input, as a person's thumbs would. It shoots the nearest zombie in range, backs away
// from one that is close, goes to a downed teammate, and otherwise drifts about the middle.
#include "session.h"

namespace dead_signal {

class Bot {
public:
	explicit Bot(std::uint32_t seed = 1) : seed_(seed ? seed : 1) {}
	engine::net::InputCommand think(const WorldView &, const Arena &);

private:
	std::uint32_t seed_;
	std::uint32_t ticks_ = 0;
};

} // namespace dead_signal
