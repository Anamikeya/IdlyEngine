#include <engine/player/game_hud.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>

namespace engine::player {
using gameplay::GamePhase;
void hud_text(ImDrawList *draw, ImVec2 at, float size, ImU32 color, const char *value) {
    // A soft shadow keeps text readable over a bright sky.
    draw->AddText(ImGui::GetFont(), size, {at.x + 1, at.y + 1}, IM_COL32(0, 0, 0, 200), value);
    draw->AddText(ImGui::GetFont(), size, at, color, value);
}
namespace {
ImVec2 measure(float size, const char *value) { return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, value); }
void text(ImDrawList *draw, ImVec2 at, float size, ImU32 color, const char *value) { hud_text(draw, at, size, color, value); }
void centered(ImDrawList *draw, ImVec2 center, float size, ImU32 color, const char *value, float width = FLT_MAX) { hud_centered(draw, center, size, color, value, width); }
constexpr ImU32 danger = IM_COL32(255, 95, 80, 255);
}
// Shrinks a line that would not fit, so a narrow viewport still shows all of it.
void hud_centered(ImDrawList *draw, ImVec2 center, float size, ImU32 color, const char *value, float width) {
    auto extent = measure(size, value);
    if (extent.x > width) { size *= width / extent.x; extent = measure(size, value); }
    hud_text(draw, {center.x - extent.x / 2, center.y - extent.y / 2}, size, color, value);
}
void draw_prompts(ImDrawList *draw, ImVec2 origin, ImVec2 size, const std::vector<std::pair<std::string, std::string>> &prompts, const gameplay::InputBindings &bindings, bool gamepad) {
    const float unit = ImGui::GetFontSize() / 13, big = 24 * unit, line = 32 * unit;
    // Keys in one column, words in the next, on a plate: over a body or a white wall they must be read just as well.
    std::vector<std::pair<std::string, const char *>> rows;
    float keys = 0, words = 0;
    const auto wide = [&](const char *text) { return ImGui::GetFont()->CalcTextSizeA(big, FLT_MAX, 0, text).x; };
    for (const auto &[action, what] : prompts) {
        std::string key;
        if (const auto index = bindings.action_index(action))
            for (const auto &binding : bindings.actions[*index].bindings)
                if ((binding.source == gameplay::InputSource::PadButton) == gamepad && key.empty()) {
                    key = gameplay::write_input_binding(binding);
                    key = "[ " + key.substr(key.find(':') + 1) + " ]";
                }
        keys = std::max(keys, wide(key.c_str()));
        words = std::max(words, wide(what.c_str()));
        rows.emplace_back(std::move(key), what.c_str());
    }
    if (rows.empty()) return;
    const float gap = keys > 0 ? 16 * unit : 0, pad = 12 * unit;
    const float left = origin.x + (size.x - keys - gap - words) / 2;
    float y = origin.y + size.y - 34 * unit - line * float(rows.size());
    draw->AddRectFilled({left - pad, y - pad}, {left + keys + gap + words + pad, y + line * float(rows.size()) + pad / 2}, IM_COL32(12, 16, 22, 165), 6 * unit);
    for (const auto &[key, what] : rows) {
        hud_text(draw, {left, y}, big, IM_COL32(255, 205, 90, 255), key.c_str());
        hud_text(draw, {left + keys + gap, y}, big, key.empty() ? IM_COL32(255, 205, 90, 255) : IM_COL32(240, 244, 250, 255), what);
        y += line;
    }
}
std::string hud_title(std::string_view game_name) {
    std::string title;
    for (const char c : game_name) title += c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c; // ASCII only: UTF-8 stays whole.
    if (title.find_first_not_of(' ') == std::string::npos) return "GAME";
    return title;
}
bool hud_shows_score(const gameplay::HudState &hud) { return hud.timed || hud.score != 0; }
HudEnding hud_ending(const gameplay::HudState &hud) {
    HudEnding ending;
    char buffer[128];
    const int seconds = static_cast<int>(std::ceil(hud.time_remaining));
    if (hud.horde) {
        // Against a horde, the time is how long to hold out.
        ending.title = hud.phase == GamePhase::Won ? "YOU SURVIVED" : "OVERRUN";
        ending.color = hud.phase == GamePhase::Won ? IM_COL32(120, 235, 140, 255) : danger;
        std::snprintf(buffer, sizeof buffer, "Final score %d. %d zombies down.", hud.score, hud.horde_kills);
    } else if (!hud.timed) {
        // A game of characters alone ends only when a script says so: no time, no targets to count.
        ending.title = hud.phase == GamePhase::Won ? "YOU WIN" : "GAME OVER";
        ending.color = hud.phase == GamePhase::Won ? IM_COL32(120, 235, 140, 255) : danger;
        // A score only when the game kept one: a walk to a goal has none to report.
        if (hud_shows_score(hud)) std::snprintf(buffer, sizeof buffer, "Final score %d.", hud.score);
        else std::snprintf(buffer, sizeof buffer, "%s", hud.phase == GamePhase::Won ? "Well done." : "Try again.");
    } else if (hud.phase == GamePhase::Won) {
        ending.title = "YOU WIN";
        ending.color = IM_COL32(120, 235, 140, 255);
        std::snprintf(buffer, sizeof buffer, "Final score %d, with %d seconds left.", hud.score, seconds);
    } else {
        ending.title = "TIME'S UP";
        ending.color = danger;
        std::snprintf(buffer, sizeof buffer, "Final score %d. %d of %d targets destroyed.", hud.score, hud.targets_total - hud.targets_remaining, hud.targets_total);
    }
    ending.detail = buffer;
    return ending;
}
std::string hud_briefing(const gameplay::HudState &hud) {
    char buffer[160];
    if (hud.horde)
        std::snprintf(buffer, sizeof buffer, "Hold out for %d:%02d against the horde. They come round walls; keep moving.", static_cast<int>(hud.time_limit) / 60, static_cast<int>(hud.time_limit) % 60);
    else if (!hud.timed)
        return "Walk, run and jump: no clock, no targets.";
    else
        std::snprintf(buffer, sizeof buffer, "Destroy all %d targets in %d seconds. Shots push what they hit: try the crates.", hud.targets_total, static_cast<int>(hud.time_limit));
    return buffer;
}
const char *hud_controls(const gameplay::HudState &hud) {
    return hud.timed ? "W A S D move   |   Mouse look   |   Left mouse fire   |   Space jump   |   Shift sprint   |   R reload   |   Esc pause   |   F8 look around"
                     : "W A S D move   |   Mouse look   |   Space jump   |   Shift sprint   |   Esc pause   |   F8 look around";
}
HudAction draw_game_hud(const gameplay::HudState &hud, ImVec2 origin, ImVec2 size, bool captured, const HudOptions &options) {
    auto *draw = ImGui::GetWindowDrawList();
    const float unit = ImGui::GetFontSize() / 13, line = 20 * unit, big = 30 * unit, huge = 54 * unit;
    const ImVec2 center{origin.x + size.x / 2, origin.y + size.y / 2};
    const ImVec2 far_corner{origin.x + size.x, origin.y + size.y};
    const float margin = 18 * unit;
    constexpr ImU32 white = IM_COL32(240, 244, 250, 255), dim = IM_COL32(190, 200, 215, 255), warm = IM_COL32(255, 205, 90, 255);
    char buffer[128];

    // Crosshair, with a hit marker that fades. A game of characters alone has nothing to aim.
    if (hud.phase == GamePhase::Playing && hud.timed) {
        const float gap = 5 * unit, arm = 9 * unit, thick = 1.6f * unit;
        const ImU32 cross = IM_COL32(255, 255, 255, 220);
        for (const ImVec2 d : {ImVec2{1, 0}, ImVec2{-1, 0}, ImVec2{0, 1}, ImVec2{0, -1}})
            draw->AddLine({center.x + d.x * gap, center.y + d.y * gap}, {center.x + d.x * (gap + arm), center.y + d.y * (gap + arm)}, cross, thick);
        if (hud.hit_marker > 0) {
            const auto alpha = static_cast<int>(255 * hud.hit_marker);
            const float a = 7 * unit, b = 14 * unit;
            for (const ImVec2 d : {ImVec2{1, 1}, ImVec2{-1, 1}, ImVec2{1, -1}, ImVec2{-1, -1}})
                draw->AddLine({center.x + d.x * a, center.y + d.y * a}, {center.x + d.x * b, center.y + d.y * b}, IM_COL32(255, 80, 60, alpha), 2.4f * unit);
        }
    }
    // Score and targets, top left. Timer, top center. Without a time limit there are neither targets nor a timer, and
    // the score shows once something scored.
    if (hud_shows_score(hud)) {
        std::snprintf(buffer, sizeof buffer, "SCORE  %d", hud.score);
        text(draw, {origin.x + margin, origin.y + margin}, big, white, buffer);
    }
    if (hud.timed) {
        if (hud.horde) std::snprintf(buffer, sizeof buffer, "ZOMBIES  %d     KILLS  %d", hud.horde_alive, hud.horde_kills);
        else std::snprintf(buffer, sizeof buffer, "TARGETS  %d / %d", hud.targets_total - hud.targets_remaining, hud.targets_total);
        text(draw, {origin.x + margin, origin.y + margin + 1.3f * big}, line, dim, buffer);
    }
    // The player's health, bottom left, when they have it.
    if (hud.health >= 0 && hud.health_max > 0) {
        const float w = 220 * unit, h = 10 * unit;
        const ImVec2 at{origin.x + margin, origin.y + size.y - margin - h};
        const float fraction = float(std::clamp(hud.health / hud.health_max, 0.0, 1.0));
        draw->AddRectFilled(at, {at.x + w, at.y + h}, IM_COL32(0, 0, 0, 150), h * 0.3f);
        draw->AddRectFilled(at, {at.x + w * fraction, at.y + h}, fraction > 0.3f ? IM_COL32(90, 210, 120, 230) : danger, h * 0.3f);
        std::snprintf(buffer, sizeof buffer, "HEALTH  %d", static_cast<int>(std::ceil(hud.health)));
        text(draw, {at.x, at.y - line - 2 * unit}, line, dim, buffer);
    }
    if (hud.timed) {
        const int seconds = static_cast<int>(std::ceil(hud.time_remaining));
        std::snprintf(buffer, sizeof buffer, "%d:%02d", seconds / 60, seconds % 60);
        centered(draw, {center.x, origin.y + margin + big / 2}, big * 1.2f, hud.time_remaining <= 10 && hud.phase == GamePhase::Playing ? danger : white, buffer);
    }
    // Ammo, bottom right.
    if (hud.magazine > 0) {
        if (hud.reserve < 0) std::snprintf(buffer, sizeof buffer, "%d", hud.ammo);
        else std::snprintf(buffer, sizeof buffer, "%d / %d", hud.ammo, hud.reserve);
        const auto extent = measure(big * 1.2f, buffer);
        text(draw, {far_corner.x - margin - extent.x, far_corner.y - margin - extent.y}, big * 1.2f, hud.ammo == 0 ? danger : white, buffer);
        if (hud.reloading) {
            const float width = 160 * unit, height = 6 * unit, top = far_corner.y - margin - extent.y - 2 * height;
            draw->AddRectFilled({far_corner.x - margin - width, top}, {far_corner.x - margin, top + height}, IM_COL32(0, 0, 0, 140));
            draw->AddRectFilled({far_corner.x - margin - width, top}, {far_corner.x - margin - width + width * float(hud.reload_progress), top + height}, warm);
            const auto label = measure(line, "RELOADING");
            text(draw, {far_corner.x - margin - label.x, top - label.y - 2 * unit}, line, warm, "RELOADING");
        } else if (hud.ammo == 0 && hud.phase == GamePhase::Playing) {
            const auto label = measure(line, "R TO RELOAD");
            text(draw, {far_corner.x - margin - label.x, far_corner.y - margin - extent.y - label.y - 4 * unit}, line, danger, "R TO RELOAD");
        }
    }
    // The latest scoring event.
    if (hud.phase == GamePhase::Playing && !hud.last_event.empty() && hud.last_event_age < 1.6)
        centered(draw, {center.x, center.y + 60 * unit}, line * 1.1f, warm, hud.last_event.c_str());
    if (!hud.fall_notice.empty()) centered(draw, {center.x, center.y + 90 * unit}, line, danger, hud.fall_notice.c_str());
    if (hud.phase == GamePhase::Playing || !options.overlays) return HudAction::None;

    // Overlays with choices, once the mouse is free.
    draw->AddRectFilled(origin, far_corner, IM_COL32(6, 9, 14, 150));
    const char *title = options.title;
    ImU32 color = white;
    std::string detail;
    if (hud.phase == GamePhase::Ready) {
        detail = hud_briefing(hud);
    } else if (hud.phase == GamePhase::Paused) {
        title = "PAUSED";
        detail = "Click the view to resume. Esc again stops.";
    } else {
        const auto ending = hud_ending(hud);
        title = ending.title;
        color = ending.color;
        detail = ending.detail;
    }
    const float top = center.y - 90 * unit;
    centered(draw, {center.x, top}, huge, color, title);
    centered(draw, {center.x, top + 50 * unit}, line, white, detail.c_str(), size.x * 0.94f);
    if (captured) return HudAction::None;
    float y = top + 84 * unit;
    if (hud.phase == GamePhase::Ready) {
        centered(draw, {center.x, y}, line, dim, hud_controls(hud), size.x * 0.94f);
        y += 34 * unit;
    }
    HudAction action = HudAction::None;
    const auto button = [&](const char *label, float x, HudAction chosen) {
        ImGui::SetCursorScreenPos({x, y});
        if (ImGui::Button(label, {120 * unit, 32 * unit})) action = chosen;
    };
    if (hud.phase == GamePhase::Ready) {
        button("Start", center.x - 60 * unit, HudAction::Start);
    } else {
        if (hud.phase == GamePhase::Paused) button("Resume", center.x - 195 * unit, HudAction::Resume);
        button("Restart", hud.phase == GamePhase::Paused ? center.x - 60 * unit : center.x - 125 * unit, HudAction::Restart);
        button("Stop", hud.phase == GamePhase::Paused ? center.x + 75 * unit : center.x + 5 * unit, HudAction::Stop);
    }
    return action;
}

void draw_touch_controls(ImDrawList *draw, const gameplay::TouchControls &controls, const gameplay::Stick &move) {
    const float u = controls.density(), r = controls.stick_radius();
    constexpr ImU32 white = IM_COL32(240, 244, 250, 255);
    if (controls.layout().stick) {
        if (move.held) {
            const ImVec2 c{move.centre_x, move.centre_y};
            draw->AddCircleFilled(c, r, IM_COL32(20, 26, 36, 90), 48);
            draw->AddCircle(c, r, IM_COL32(230, 236, 245, 120), 48, 2 * u);
            draw->AddCircleFilled({c.x + move.dx * r, c.y + move.dy * r}, 24 * u, IM_COL32(230, 236, 245, 170), 32);
        } else {
            const auto hint = controls.stick_hint();
            const ImVec2 h{hint.x, hint.y};
            draw->AddCircle(h, r, IM_COL32(230, 236, 245, 60), 48, 2 * u);
            draw->AddCircleFilled(h, 20 * u, IM_COL32(230, 236, 245, 50), 32);
            hud_centered(draw, {h.x, h.y + r + 10 * u}, 11 * u, IM_COL32(230, 236, 245, 110), "MOVE");
        }
    }
    for (const auto &b : controls.buttons()) {
        const ImVec2 c{b.x, b.y};
        draw->AddCircleFilled(c, b.radius, b.held ? IM_COL32(70, 110, 160, 190) : IM_COL32(20, 26, 36, 120), 40);
        draw->AddCircle(c, b.radius, IM_COL32(230, 236, 245, b.held ? 230 : 140), 40, 2 * u);
        hud_centered(draw, c, (b.radius > 35 * u ? 15.0f : 11.0f) * u, white, b.label.c_str(), b.radius * 1.9f);
    }
}
} // namespace engine::player
