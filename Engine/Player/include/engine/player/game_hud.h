#pragma once
// The game's HUD, drawn with ImGui from plain data: the editor's Play and the standalone player draw the same one
// (Milestone 7, D6). Gameplay knows nothing of this; another host can draw the same HudState its own way.
#include <engine/gameplay/game.h>
#include <engine/gameplay/interaction_choice.h>
#include <engine/gameplay/touch_controls.h>
#include <imgui.h>
#include <cfloat>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace engine::player {
class PlayerGame;
enum class HudAction { None, Start, Resume, Restart, Stop };
struct HudBox {
    ImVec2 low{}, high{}; // Both 0: nothing was drawn.
};
struct HudOptions {
    // The Ready screen's title: the game's name as hud_title() writes it. A host that knows the game passes it.
    const char *title = "GAME";
    // The Ready screen's line of controls, as hud_keys() writes it; empty: hud_controls().
    const char *controls = "";
    // The overlays for Ready, Paused, Won and Lost, with their buttons. A host with menus of its own leaves them out.
    bool overlays = true;
    // Where draw_interactions() drew before this: the latest event goes under it rather than through it.
    HudBox list;
};
// Draws the game's state over the view. `captured`: the mouse is held by the game, so nothing here can be clicked.
HudAction draw_game_hud(const gameplay::HudState &, ImVec2 origin, ImVec2 size, bool captured, const HudOptions & = {});
// The Ready screen's title for a game: its name (Game.project's `name`) in capitals, so "Physics Shooter" is
// "PHYSICS SHOOTER" and "Third Person" is "THIRD PERSON"; "GAME" for a game without a name.
std::string hud_title(std::string_view game_name);
// Whether the HUD shows the score: a timed game always does; a game without a time limit only once something scored.
bool hud_shows_score(const gameplay::HudState &);

// How a game that ended says so: "YOU WIN" or "TIME'S UP", its color, and the score line.
struct HudEnding {
    const char *title = "";
    ImU32 color = 0;
    std::string detail;
};
HudEnding hud_ending(const gameplay::HudState &);
// The Ready screen's line about the game, and its line of controls; a game of characters alone has no time, targets
// or weapon to mention.
std::string hud_briefing(const gameplay::HudState &);
const char *hud_controls(const gameplay::HudState &);
// The same line from what the game binds, for one with input lines of its own (Milestone 14, slice 7): "W A S D move", "E use",
// "Tab next choice" and so on, or a gamepad's buttons. Empty for a game on the fixed actions. `pause`: with Esc, which every game has.
// `eject`: with F8 too, which is the editor's alone.
std::string hud_keys(const gameplay::InputBindings &, bool gamepad, bool pause = true, bool eject = false);
// And for a phone: the stick, the look, and in a scene with things to use how they are used.
std::string hud_touch_keys(const gameplay::TouchLayout &, bool things);

// HUD text, with a soft shadow that keeps it readable over a bright sky; `centered` shrinks a line wider than `width`.
void hud_text(ImDrawList *, ImVec2 at, float size, ImU32 color, const char *value);
void hud_centered(ImDrawList *, ImVec2 center, float size, ImU32 color, const char *value, float width = FLT_MAX);
// A phone's whole screen when there is no game to show: that it could not start, and why, in as many lines as it takes. `unit`: pixels in a dp.
void hud_problem(ImDrawList *, ImVec2 origin, ImVec2 size, float unit, const char *problem);
// The whole screen while a scene loads (Milestone 14, slice 6c): the game's name and a bar, `fraction` of it full. Opaque, so
// that nothing of a scene half there shows. `unit`: a pixel of the design, 1 on a PC screen 900 high, a dp on a phone.
void hud_loading(ImDrawList *, ImVec2 origin, ImVec2 size, float unit, const char *name, double fraction);

// How a player's screen names what an action is bound to: "E", or on a gamepad "Y" or "LB". Empty when it is on nothing there.
std::string hud_key(const gameplay::InputBindings &, std::string_view action, bool gamepad);
// What the person can do now (Milestone 14, slice 2d; gameplay/interaction_choice.h): a short list beside the thing, or at the
// middle of the lower edge when it is not in sight, all of it always on the screen. The marked line has the key in front.
struct InteractionHud {
    const gameplay::InputBindings *bindings = nullptr; // Null: no keys are named (a phone).
    bool gamepad = false;                              // Its buttons rather than the keys.
    std::optional<ImVec2> at;                          // Where the target's focus is on the screen, when it is before the camera.
};
HudBox draw_interactions(ImDrawList *, ImVec2 origin, ImVec2 size, const gameplay::InteractionOffer &, const InteractionHud &);

// The page somebody reads (Milestone 14, slice 3b), large: dark letters on paper, as large as the page has room for, with its number
// and, where keys are named, what they do. Text far longer than about 900 characters gets small on a phone.
struct HudPage {
    std::optional<HudBox> room; // Where it may be, clear of a phone's buttons; none: the middle of the picture.
    std::uint64_t picture = 0;  // For a page that is one: the renderer's token (page_picture.h), and its size in pixels.
    ImVec2 picture_size{};
};
HudBox draw_page(ImDrawList *, ImVec2 origin, ImVec2 size, const gameplay::InteractionOffer &, const InteractionHud &, const HudPage & = {});
// The room between the stick and the buttons that are there now, and the pause button.
HudBox page_room(const gameplay::TouchControls &, ImVec2 origin, ImVec2 size);

// Where the target of what can be done is on the screen; nothing without a target, or when it is behind the camera.
std::optional<ImVec2> target_on_screen(const PlayerGame &, ImVec2 origin, ImVec2 size);

// The phone's touch controls as `controls` placed them (Milestone 11; the Android host draws them over the game): the
// move stick where the thumb is, or its hint while none is, and the buttons, lit while held; in a scene with things to use a
// button for each line of what can be done, and for the way out (Milestone 14, slice 2e). `at`: where the target's focus is on the
// screen, for a small ring there: a phone draws no outline round what the buttons speak of.
void draw_touch_controls(ImDrawList *, const gameplay::TouchControls &controls, const gameplay::Stick &move, std::optional<ImVec2> at = {});
} // namespace engine::player
