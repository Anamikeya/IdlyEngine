#pragma once
// The game's HUD, drawn with ImGui from plain data: the editor's Play and the standalone player draw the same one
// (Milestone 7, D6). Gameplay knows nothing of this; another host can draw the same HudState its own way.
#include <engine/gameplay/game.h>
#include <engine/gameplay/touch_controls.h>
#include <imgui.h>
#include <cfloat>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::player {
enum class HudAction { None, Start, Resume, Restart, Stop };
struct HudOptions {
    // The Ready screen's title: the game's name as hud_title() writes it. A host that knows the game passes it.
    const char *title = "GAME";
    // The overlays for Ready, Paused, Won and Lost, with their buttons. A host with menus of its own leaves them out.
    bool overlays = true;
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

// HUD text, with a soft shadow that keeps it readable over a bright sky; `centered` shrinks a line wider than `width`.
void hud_text(ImDrawList *, ImVec2 at, float size, ImU32 color, const char *value);
void hud_centered(ImDrawList *, ImVec2 center, float size, ImU32 color, const char *value, float width = FLT_MAX);

// What a run's driver says the person can do now (runtime::RunDriver::prompts), above the lower edge: each with the key, or the
// gamepad's button, that the game's bindings give its action. A line with no action is only said.
void draw_prompts(ImDrawList *, ImVec2 origin, ImVec2 size, const std::vector<std::pair<std::string, std::string>> &prompts, const gameplay::InputBindings &, bool gamepad);

// The phone's touch controls as `controls` placed them (Milestone 11; the Android host draws them over the game): the
// move stick where the thumb is, or its hint while none is, and the buttons, lit while held.
void draw_touch_controls(ImDrawList *, const gameplay::TouchControls &controls, const gameplay::Stick &move);
} // namespace engine::player
