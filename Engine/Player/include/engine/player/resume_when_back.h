#pragma once
// The phone's extra `resume 1` (Milestone 14, slice 0): a game that was being played when the app lost the front goes on by itself
// once it is back. A pause that a person asked for stays.
#include <engine/player/player_game.h>

namespace engine::player {

class ResumeWhenBack {
public:
    // The app loses the front or its window, with the screen as it was before the game was told.
    void away(Screen before) { was_playing_ = was_playing_ || before == Screen::Playing; }
    // Whether to press Resume now. True once for each time away.
    bool wants(Screen now, bool focused) {
        if (!focused || !was_playing_) return false;
        was_playing_ = false;
        return now == Screen::Paused;
    }

private:
    bool was_playing_ = false;
};

} // namespace engine::player
