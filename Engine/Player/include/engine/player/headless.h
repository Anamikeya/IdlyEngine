#pragma once
// The player with no window (Milestone 10, slice 1): `engine_player --headless` plays a game for a set number of fixed
// ticks with input from a text file, and writes its state as JSON lines. No window, no GPU and no wall clock: the same
// game, input and tick count give the same bytes on every run. main.cpp adds the switches and, for --capture only, a
// window that is never shown; headless_tests run everything here in-process.
#include <engine/core/Result.hpp>
#include <engine/gameplay/input.h>
#include <engine/player/player_game.h>
#include <engine/remote/json.h>
#include <engine/renderer/RenderSnapshot.hpp>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <set>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

namespace engine::player {

// What one tick is given: the actions, and the mouse's look in device units (as Game::look takes them, before the
// player's sensitivity and invert Y, which a headless run does not apply).
struct TickInput {
    gameplay::InputFrame input;
    double look_x = 0, look_y = 0;
};

// An --input file: one statement per line, '#' to the end of a line a comment (docs/PLAYER.md).
//   tick 10-69: look 2.5 -0.4            the mouse's look on each of those ticks; looks on one tick add up
//   tick 30: hold MoveForward Sprint     held from tick 30 until released
//   tick 30-90: hold Fire                held on ticks 30 to 90, both included
//   tick 40: press Jump                  held on tick 40 only, and pressed on it
//   tick 95: release MoveForward         not held from tick 95
//   tick 120: hold move_y 1.0            an axis, until slice 6 brings real ones: move_y >= 0.5 is MoveForward and
//                                        <= -0.5 MoveBack, move_x >= 0.5 MoveRight and <= -0.5 MoveLeft
// Ticks count from 1, the first tick the game runs, as the state's "tick" does. Statements go in tick order (of their
// first tick). A UTF-8 byte order mark at the start is skipped.
class InputScript {
public:
    static constexpr std::uint64_t no_limit = std::numeric_limits<std::uint64_t>::max();
    // ParseError "line 7: ..." for the first line that cannot be used; a tick above `last_tick` is refused too.
    static Result<InputScript> parse(std::string_view text, std::uint64_t last_tick = no_limit);
    // What tick `tick` is given: pressed on a tick it is held and was not on the tick before, or that presses it.
    TickInput at(std::uint64_t tick) const;
    bool empty() const { return holds_.empty() && presses_.empty() && looks_.empty(); }

private:
    struct Span {
        gameplay::Action action{};
        std::uint64_t first = 0, last = 0; // Inclusive; last is no_limit while a hold is not released.
    };
    struct Look {
        std::uint64_t first = 0, last = 0;
        double x = 0, y = 0;
    };
    bool held(gameplay::Action, std::uint64_t tick) const;
    std::vector<Span> holds_;
    std::vector<std::pair<gameplay::Action, std::uint64_t>> presses_;
    std::vector<Look> looks_;
};

struct HeadlessOptions {
    std::uint64_t ticks = 600;
    // A state line every this many ticks, and after the last; 0 for one line after the last tick only.
    std::uint64_t state_every = 0;
    InputScript input;
    // The aspect of the frame drawn each tick: the frame is made each tick, as a window's loop does, because making it
    // also poses animators and places emitters.
    double aspect = 16.0 / 9.0;
    // After this tick (1 to ticks), the tick's frame goes to `capture`; main.cpp's draws it and saves a PNG.
    std::uint64_t capture_tick = 0;
    std::function<Result<void>(PlayerGame &, const renderer::Frame &)> capture;
    // What the game says as it goes (script output and errors, content problems), for stderr or a log.
    std::function<void(const std::string &)> message;
};

// Starts the game (Play on the start screen), then for each tick: the look and actions, one fixed step, the view, the
// frame; then a state line when one is due, then the capture. The same order as the player's window loop, so a
// headless run plays as a windowed one with the same input. State lines go to `state_lines`, one JSON object each.
Result<void> run_headless(PlayerGame &, const HeadlessOptions &, std::ostream &state_lines);

// The state after `tick` ticks as one JSON object, keys in a fixed order (docs/PLAYER.md): never a time, path or
// timing, so it repeats byte for byte.
void write_state(remote::JsonWriter &, std::uint64_t tick, const PlayerGame &);
std::string state_json(std::uint64_t tick, const PlayerGame &);

// The same state for a run that a PlayerGame does not own: the editor's Play, for the MCP bridge's game_state
// (Milestone 10, slice 2). The host says what the player's menus would: the scene's name, the screen, the script errors.
struct StateSource {
    std::uint64_t tick = 0;
    std::string_view scene;
    std::string_view screen;
    const runtime::PlaySession *run = nullptr; // Required.
    std::uint64_t script_error_count = 0;
    const std::vector<scripting::ScriptError> *recent_script_errors = nullptr; // Null: none.
    const std::set<std::string> *content_problems = nullptr;                  // Null: none.
};
void write_state(remote::JsonWriter &, const StateSource &);

} // namespace engine::player
