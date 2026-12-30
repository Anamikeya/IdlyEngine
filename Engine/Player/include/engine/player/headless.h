#pragma once
// The player with no window (Milestone 10, slice 1): `engine_player --headless` plays a game for a set number of fixed
// ticks with input from a text file, and writes its state as JSON lines. No window, no GPU and no wall clock: the same
// game, input and tick count give the same bytes on every run. main.cpp adds the switches and, for --capture only, a
// window that is never shown; headless_tests run everything here in-process.
#include <engine/core/Result.hpp>
#include <engine/gameplay/input.h>
#include <engine/gameplay/touch_controls.h>
#include <engine/player/player_game.h>
#include <engine/player/test_check.h>
#include <engine/remote/json.h>
#include <engine/renderer/RenderSnapshot.hpp>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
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
    // Actions a character is to begin on this tick (Milestone 14), by name: headless_use().
    struct Use {
        std::string object, action, actor; // The object's key; the actor's name, or empty for the character that is played.
        int line = 0;
    };
    std::vector<Use> uses;
};

// An --input file: one statement per line, '#' to the end of a line a comment (docs/PLAYER.md).
//   tick 10-69: look 2.5 -0.4            the mouse's look on each of those ticks; looks on one tick add up
//   tick 30: hold MoveForward Sprint     held from tick 30 until released
//   tick 30-90: hold Fire                held on ticks 30 to 90, both included
//   tick 40: press Jump                  held on tick 40 only, and pressed on it
//   tick 95: release MoveForward         not held from tick 95
//   tick 120: hold move_y 1.0            the move actions by an axis's value: move_y >= 0.5 is MoveForward and
//                                        <= -0.5 MoveBack, move_x >= 0.5 MoveRight and <= -0.5 MoveLeft
//   tick 130-200: axis move_y 0.6        Milestone 10: one of the game's axes at a value, as a stick would give it;
//   tick 210: axis look_x -0.5           from that tick until the axis's next statement without a range
//   tick 300: touch "Roll"               Milestone 11, the phone's touch controls (touch_controls.h): a tap on the
//   tick 310-340: touch "Fire" "Jump"    action's button within the tick; over a range, fingers on the buttons
//   tick 350: stick move 0 0.5           the touch stick at x (right) and y (forward), each -1 to 1, until the next
//                                        stick statement (or over its range); 'stick move 0 0' lifts the thumb
//   tick 60: use "desk_drawer" open      Milestone 14: the character that is played does this with the object of that key,
//   tick 60: use "chair" sit as "Ann"    or somebody else does. One that is refused is told of, and the run goes on
//   tick 60: interact                 the press for the marked line of what can be done, as press Interact; 'interact
//                                        next' marks another line, as press InteractNext
//   tick 60: interact "sit"           a finger on the button of that action of the target, whatever is marked;
//   tick 200: interact leave             'interact leave' one on the way out's button
//   tick 60: tap 0.1 -0.2                a tap on the screen there, right and up of its middle in halves of its height
//   tick 90: expect object "desk_drawer" drawer is open    as in a script test (docs/SCRIPT_TESTS.md): one that does not
//                                        come true ends the run
// Actions are the game's own (Game.project's input_action lines) and the fixed ones; axes the game's input_axis lines,
// or the default move_x, move_y, look_x and look_y. Ticks count from 1, the first tick the game runs, as the state's
// "tick" does. Statements go in tick order (of their first tick). A UTF-8 byte order mark at the start is skipped.
class InputScript {
public:
    static constexpr std::uint64_t no_limit = std::numeric_limits<std::uint64_t>::max();
    // ParseError "line 7: ..." for the first line that cannot be used; a tick above `last_tick` is refused too. The
    // names are those of `bindings`, the default ones when null; the touch statements use `touch`, the layout the game
    // plays with (PlayerGame::touch_layout), or when null the one made from `bindings`.
    static Result<InputScript> parse(std::string_view text, std::uint64_t last_tick = no_limit,
                                     std::shared_ptr<const gameplay::InputBindings> bindings = nullptr,
                                     std::shared_ptr<const gameplay::TouchLayout> touch = nullptr);
    // What tick `tick` is given: pressed on a tick it is held and was not on the tick before, or that presses it.
    TickInput at(std::uint64_t tick) const;
    // Its `expect` lines, in order.
    const std::vector<TestCheck> &checks() const { return checks_; }
    bool empty() const { return uses_.empty() && checks_.empty() && holds_.empty() && presses_.empty() && looks_.empty() && axes_.empty() && touches_.empty() && sticks_.empty() && lines_.empty() && taps_.empty(); }

private:
    struct Span {
        std::string action;
        std::uint64_t first = 0, last = 0; // Inclusive; last is no_limit while a hold is not released.
    };
    struct Look {
        std::uint64_t first = 0, last = 0;
        double x = 0, y = 0;
    };
    struct AxisSpan {
        std::size_t axis = 0;
        std::uint64_t first = 0, last = 0;
        double value = 0;
    };
    struct TouchSpan {
        std::string action;
        std::uint64_t first = 0, last = 0;
        bool tap = false; // One tick, down and up within it.
    };
    struct StickSpan {
        std::uint64_t first = 0, last = 0;
        float x = 0, y = 0;
    };
    bool held(std::string_view action, std::uint64_t tick) const;
    // The touch controls on a tick, none when no statement touches the screen then.
    std::optional<gameplay::ScreenTouch> screen(std::uint64_t tick) const;
    std::shared_ptr<const gameplay::InputBindings> bindings_;
    std::shared_ptr<const gameplay::TouchLayout> touch_;
    std::vector<Span> holds_;
    std::vector<std::pair<std::string, std::uint64_t>> presses_;
    std::vector<Look> looks_;
    std::vector<AxisSpan> axes_;
    std::vector<TouchSpan> touches_;
    std::vector<StickSpan> sticks_;
    std::vector<std::pair<std::uint64_t, TickInput::Use>> uses_;
    std::vector<std::pair<std::uint64_t, gameplay::TouchedLine>> lines_;
    std::vector<std::pair<std::uint64_t, gameplay::ScreenPoint>> taps_;
    std::vector<TestCheck> checks_;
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
// headless run plays as a windowed one with the same input. State lines go to `state_lines`, one JSON object each. An `expect`
// of the input that does not come true ends the run with the state of its tick, and with "line 12: tick 60: expected ..." as
// the error; so does a `use` of something the scene does not have.
Result<void> run_headless(PlayerGame &, const HeadlessOptions &, std::ostream &state_lines);

// The two steps run_headless is made of, for a host that looks at the game between ticks (script_test.h): Play on the start
// screen, and one tick with its input, its frame made as each tick's is.
Result<void> begin_headless(PlayerGame &);
// Before headless_tick(): what the tick's `use` lines ask. An error names what the scene does not have; a refusal is none, and
// goes to `refused` as a sentence.
Result<void> headless_use(PlayerGame &, const TickInput &, const std::function<void(const std::string &)> &refused = {});
Result<renderer::Frame> headless_tick(PlayerGame &, const TickInput &, double aspect = 16.0 / 9.0);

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
    // What a script's field holds, for a run stopped in a script, whose runtime does not say; null: asks the runtime.
    std::function<std::optional<scripting::Value>(EntityId, std::string_view)> field;
};
void write_state(remote::JsonWriter &, const StateSource &);
// Its "game" by itself: null for a scene without the built-in game.
void write_game_state(remote::JsonWriter &, const runtime::PlaySession &);

// The front of an input statement, "tick 30: ..." or "tick 30-90: ...", which script tests' checks have too.
struct TickLine {
    std::uint64_t first = 0, last = 0;
    bool range = false;
    std::string_view ticks, body; // "30-90", and what follows the colon.
};
Result<TickLine> parse_tick_line(std::string_view line);

} // namespace engine::player
