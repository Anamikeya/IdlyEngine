#include <engine/player/game_hud.h>
#include <engine/player/player_game.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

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
void hud_problem(ImDrawList *draw, ImVec2 origin, ImVec2 size, float unit, const char *problem) {
    const float x = origin.x + size.x / 2, y = origin.y + size.y / 2, letters = 16 * unit, wide = size.x * 0.8f;
    draw->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, IM_COL32(12, 14, 20, 255));
    hud_centered(draw, {x, y - 50 * unit}, 28 * unit, IM_COL32(240, 244, 250, 255), "The game could not start", wide);
    const auto extent = ImGui::GetFont()->CalcTextSizeA(letters, FLT_MAX, wide, problem);
    draw->AddText(ImGui::GetFont(), letters, {x - extent.x / 2, y - 20 * unit}, IM_COL32(190, 200, 214, 255), problem, nullptr, wide);
}
void hud_loading(ImDrawList *draw, ImVec2 origin, ImVec2 size, float unit, const char *name, double fraction) {
    const float x = origin.x + size.x / 2, y = origin.y + size.y / 2;
    draw->AddRectFilled(origin, {origin.x + size.x, origin.y + size.y}, IM_COL32(12, 14, 20, 255));
    hud_centered(draw, {x, y - 34 * unit}, 40 * unit, IM_COL32(240, 244, 250, 255), name, size.x * 0.9f);
    const float wide = std::min(420 * unit, size.x * 0.6f), high = 8 * unit, round = high / 2;
    const ImVec2 low{x - wide / 2, y + 22 * unit};
    draw->AddRectFilled(low, {low.x + wide, low.y + high}, IM_COL32(44, 52, 66, 255), round);
    // From the first moment as wide as it is high, so that it reads as a bar that has begun.
    const float full = std::max(high, wide * float(std::clamp(fraction, 0.0, 1.0)));
    draw->AddRectFilled(low, {low.x + full, low.y + high}, IM_COL32(255, 205, 90, 255), round);
    hud_centered(draw, {x, low.y + high + 22 * unit}, 16 * unit, IM_COL32(190, 200, 214, 255), "Loading");
}
std::string hud_key(const gameplay::InputBindings &bindings, std::string_view action, bool gamepad) {
    const auto index = bindings.action_index(action);
    if (!index) return {};
    for (const auto &binding : bindings.actions[*index].bindings) {
        const bool pad = binding.source == gameplay::InputSource::PadButton || binding.source == gameplay::InputSource::PadAxis;
        if (pad != gamepad) continue;
        const std::string whole = gameplay::write_input_binding(binding), key = whole.substr(whole.find(':') + 1);
        // As they are printed on a gamepad.
        for (const auto &[name, printed] : {std::pair{"LeftBumper", "LB"}, std::pair{"RightBumper", "RB"}, std::pair{"LeftTrigger", "LT"}, std::pair{"RightTrigger", "RT"}, std::pair{"LeftTrigger+", "LT"}, std::pair{"RightTrigger+", "RT"}})
            if (key == name) return printed;
        return key;
    }
    return {};
}
HudBox draw_interactions(ImDrawList *draw, ImVec2 origin, ImVec2 size, const gameplay::InteractionOffer &offer, const InteractionHud &with) {
    constexpr ImU32 white = IM_COL32(240, 244, 250, 255), plain = IM_COL32(205, 213, 224, 255), dim = IM_COL32(150, 158, 170, 255), warm = IM_COL32(255, 205, 90, 255);
    struct Row {
        std::string text;
        ImU32 color;
        bool marked = false, last = false; // last: the way out, below a line.
        bool puts = false;                 // PutDown's key does it.
    };
    std::vector<Row> rows;
    std::size_t choices = 0;
    for (const auto &line : offer.lines) {
        const bool can = line.why.empty();
        rows.push_back({can ? line.text : line.text + ": " + line.why, can ? line.marked ? white : plain : dim, line.marked && can, false, line.puts_down && can});
        choices += can;
    }
    if (!offer.way_out.empty()) {
        rows.push_back({offer.way_out, offer.way_out_marked ? white : plain, offer.way_out_marked, true});
        ++choices;
    }
    if (!offer.doing.empty()) rows.push_back({offer.doing, plain, false, true});
    if (rows.empty()) return {};
    const std::string use = with.bindings ? hud_key(*with.bindings, gameplay::interact_action, with.gamepad) : std::string();
    const std::string put = with.bindings ? hud_key(*with.bindings, gameplay::put_down_action, with.gamepad) : std::string();
    const std::string next = with.bindings && choices > 1 ? hud_key(*with.bindings, gameplay::interact_next_action, with.gamepad) : std::string();
    // A plate, so that it reads as well over a white wall as over a body; all of it smaller when it would not fit.
    float unit = ImGui::GetFontSize() / 13;
    float width = 0, height = 0, key_width = 0;
    const auto lay = [&] {
        const float words = 22 * unit, small_words = 18 * unit;
        float widest = measure(words * 0.85f, use.c_str()).x;
        if (std::ranges::any_of(rows, &Row::puts)) widest = std::max(widest, measure(words * 0.85f, put.c_str()).x);
        key_width = use.empty() ? 0 : std::max(widest + 12 * unit, 26 * unit) + 10 * unit;
        width = 0;
        for (const auto &row : rows) width = std::max(width, measure(words, row.text.c_str()).x);
        width += key_width + 24 * unit;
        if (!next.empty()) width = std::max(width, measure(small_words, (next + "  next").c_str()).x + key_width + 24 * unit);
        height = 30 * unit * float(rows.size()) + 14 * unit + (rows.size() > 1 && rows.back().last ? 9 * unit : 0) + (next.empty() ? 0 : 25 * unit);
    };
    lay();
    const float margin = 12 * unit;
    for (int tries = 0; tries < 4; ++tries) { // Letters do not shrink evenly when they are small.
        const float fits = std::min((size.x - 2 * margin) / width, (size.y - 2 * margin) / height);
        if (fits >= 1) break;
        unit *= std::max(fits * 0.98f, 0.05f);
        lay();
    }
    // Beside the thing, a little to the right; with nothing in sight to be beside, in the middle above the lower edge.
    const bool beside = with.at && with.at->x >= origin.x && with.at->x <= origin.x + size.x && with.at->y >= origin.y && with.at->y <= origin.y + size.y;
    ImVec2 low{origin.x + (size.x - width) / 2, origin.y + size.y - height - 34 * unit};
    if (beside) low = {with.at->x + 36 * unit, with.at->y - height / 2};
    low.x = std::floor(std::clamp(low.x, origin.x + margin, std::max(origin.x + margin, origin.x + size.x - margin - width)));
    low.y = std::floor(std::clamp(low.y, origin.y + margin, std::max(origin.y + margin, origin.y + size.y - margin - height)));
    const HudBox box{low, {low.x + width, low.y + height}};
    draw->AddRectFilled(box.low, box.high, IM_COL32(12, 16, 22, 185), 6 * unit);
    const float words = 22 * unit, line = 30 * unit;
    float y = low.y + 7 * unit;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto &row = rows[i];
        if (i && row.last) {
            draw->AddLine({low.x + 12 * unit, y + 4 * unit}, {box.high.x - 12 * unit, y + 4 * unit}, IM_COL32(200, 210, 225, 70), std::max(1.0f, unit));
            y += 9 * unit;
        }
        if (row.marked) {
            draw->AddRectFilled({low.x + 5 * unit, y}, {box.high.x - 5 * unit, y + line}, IM_COL32(255, 205, 90, 38), 4 * unit);
            if (!use.empty()) {
                const auto extent = measure(words * 0.85f, use.c_str());
                const float right = low.x + 12 * unit + key_width - 10 * unit;
                draw->AddRect({low.x + 12 * unit, y + 3 * unit}, {right, y + line - 3 * unit}, warm, 4 * unit, std::max(1.0f, 1.5f * unit));
                hud_text(draw, {(low.x + 12 * unit + right - extent.x) / 2, y + (line - extent.y) / 2}, words * 0.85f, warm, use.c_str());
            }
        }
        if (row.puts && !row.marked && !use.empty() && !put.empty()) {
            const auto extent = measure(words * 0.85f, put.c_str());
            const float right = low.x + 12 * unit + key_width - 10 * unit;
            draw->AddRect({low.x + 12 * unit, y + 3 * unit}, {right, y + line - 3 * unit}, dim, 4 * unit, std::max(1.0f, unit));
            hud_text(draw, {(low.x + 12 * unit + right - extent.x) / 2, y + (line - extent.y) / 2}, words * 0.85f, plain, put.c_str());
        }
        hud_text(draw, {low.x + 12 * unit + key_width, y + (line - words) / 2}, words, row.color, row.text.c_str());
        y += line;
    }
    if (!next.empty()) hud_text(draw, {low.x + 12 * unit + key_width, y + 3 * unit}, 18 * unit, IM_COL32(190, 200, 215, 255), (next + "  next").c_str());
    return box;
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
std::string hud_keys(const gameplay::InputBindings &bindings, bool gamepad, bool pause, bool eject) {
    if (bindings.actions.empty() || bindings == gameplay::InputBindings::shooter_defaults()) return {};
    std::string line;
    const auto add = [&](std::string key, std::string_view what) {
        for (const auto &[name, printed] : {std::pair{"LeftShift", "Shift"}, std::pair{"LeftControl", "Ctrl"}, std::pair{"LeftThumb", "Left stick pressed"}, std::pair{"RightThumb", "Right stick pressed"}})
            if (key == name) key = printed;
        if (!key.empty()) line += (line.empty() ? "" : "   |   ") + key + " " + std::string(what);
    };
    const auto axis_on = [&](std::string_view name, gameplay::InputSource source) {
        const auto index = bindings.axis_index(name);
        return index && std::ranges::any_of(bindings.axes[*index].bindings, [&](const auto &b) { return b.source == source; });
    };
    if (gamepad) {
        if (axis_on("move_y", gameplay::InputSource::PadAxis)) add("Left stick", "move");
        if (axis_on("look_x", gameplay::InputSource::PadAxis)) add("Right stick", "look");
    } else {
        std::string keys;
        for (const char *way : {"MoveForward", "MoveLeft", "MoveBack", "MoveRight"})
            if (const auto key = hud_key(bindings, way, false); !key.empty()) keys += (keys.empty() ? "" : " ") + key;
        add(keys, "move");
        if (axis_on("look_x", gameplay::InputSource::MouseAxis)) add("Mouse", "look");
    }
    const auto words = [](std::string_view name) { // "PutDown" is "put down".
        for (const auto &[action, said] : {std::pair{gameplay::interact_action, std::string_view("use")}, std::pair{gameplay::interact_next_action, std::string_view("next choice")}, std::pair{std::string_view("Sprint"), std::string_view("faster")}, std::pair{std::string_view("Shoulder"), std::string_view("other shoulder")}})
            if (name == action) return std::string(said);
        std::string out;
        for (const char c : name) {
            const bool capital = c >= 'A' && c <= 'Z';
            if (capital && !out.empty()) out += ' ';
            out += c == '_' ? ' ' : capital ? char(c - 'A' + 'a') : c;
        }
        return out;
    };
    // What one does with things first.
    for (const std::string_view name : {gameplay::interact_action, gameplay::interact_next_action}) add(hud_key(bindings, name, gamepad), words(name));
    for (const auto &action : bindings.actions)
        if (!action.name.starts_with("Move") && action.name != gameplay::interact_action && action.name != gameplay::interact_next_action) add(hud_key(bindings, action.name, gamepad), words(action.name));
    if (pause && !gamepad) add("Esc", "pause");
    if (eject) add("F8", "look around");
    return line;
}
std::string hud_touch_keys(const gameplay::TouchLayout &layout, bool things) {
    std::string line;
    const auto add = [&](const char *what) { line += (line.empty() ? "" : "   |   ") + std::string(what); };
    if (layout.stick) add("Left thumb: move");
    if (layout.look) add("Right thumb: look round");
    if (things) add("To use a thing, tap it or its button");
    return line;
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
    {
        ImVec2 at{center.x, center.y + 60 * unit};
        const auto extent = measure(line * 1.1f, hud.last_event.c_str());
        const auto &list = options.list;
        const float half = std::min(extent.x, size.x * 0.94f) / 2, tall = extent.y / 2 + 4 * unit;
        if (list.high.y > list.low.y && at.x + half > list.low.x && at.x - half < list.high.x && at.y + tall > list.low.y && at.y - tall < list.high.y)
            at.y = list.high.y + 2 * tall < far_corner.y ? list.high.y + tall : list.low.y - tall;
        centered(draw, at, line * 1.1f, warm, hud.last_event.c_str(), size.x * 0.94f);
    }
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
        centered(draw, {center.x, y}, line, dim, *options.controls ? options.controls : hud_controls(hud), size.x * 0.94f);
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

namespace {
constexpr float page_widest = 1.9f; // Times its height.
} // namespace
HudBox page_room(const gameplay::TouchControls &controls, ImVec2 origin, ImVec2 size) {
    const float u = controls.density(), gap = 10 * u;
    std::vector<HudBox> taken;
    const auto keep_off = [&](float x, float y, float w, float h) { taken.push_back({{x - w - gap, y - h - gap}, {x + w + gap, y + h + gap}}); };
    if (controls.layout().stick) keep_off(controls.stick_hint().x, controls.stick_hint().y, controls.stick_radius(), controls.stick_radius());
    for (const auto &b : controls.buttons())
        if (b.shown) keep_off(b.x, b.y, b.radius, b.radius);
    for (const auto &b : controls.context_buttons())
        if (b.shown) keep_off(b.x, b.y, b.width / 2, b.height / 2);
    const float pause = (gameplay::touch_pause_size + gameplay::touch_pause_margin) * u;
    keep_off(size.x - pause / 2, pause / 2, pause / 2, pause / 2);
    // From the top down to the line that says what happened, or only to where the buttons begin: whichever gives the larger sheet.
    const float top = gap, bottom = size.y - 34 * u;
    HudBox best{{size.x * 0.2f, top}, {size.x * 0.8f, bottom}};
    float most = 0;
    std::vector<float> ends{bottom};
    for (const auto &box : taken)
        if (box.low.y < bottom) ends.push_back(box.low.y);
    std::vector<ImVec2> across;
    for (const float end : ends) {
        if (end - top < size.y * 0.25f) continue;
        across.clear();
        for (const auto &box : taken)
            if (box.low.y < end && box.high.y > top) across.push_back({box.low.x, box.high.x});
        across.push_back({size.x - gap, size.x});
        std::sort(across.begin(), across.end(), [](ImVec2 a, ImVec2 b) { return a.x < b.x; });
        float free = gap;
        for (const ImVec2 span : across) {
            const float area = std::min(span.x - free, (end - top) * page_widest) * (end - top);
            if (area > most) {
                most = area;
                best = {{free, top}, {span.x, end}};
            }
            free = std::max(free, span.y);
        }
    }
    return {{origin.x + best.low.x, origin.y + best.low.y}, {origin.x + best.high.x, origin.y + best.high.y}};
}

HudBox draw_page(ImDrawList *draw, ImVec2 origin, ImVec2 size, const gameplay::InteractionOffer &offer, const InteractionHud &with, const HudPage &how) {
    if (!offer.page) return {};
    const auto &page = *offer.page;
    constexpr ImU32 paper = IM_COL32(243, 238, 224, 250), ink = IM_COL32(28, 28, 34, 255), faint = IM_COL32(105, 100, 92, 255), ghost = IM_COL32(170, 164, 150, 255);
    HudBox room = how.room.value_or(HudBox{{origin.x + size.x * 0.17f, origin.y + size.y * 0.09f}, {origin.x + size.x * 0.83f, origin.y + size.y * 0.89f}});
    // No wider than lines are read well.
    if (const float widest = (room.high.y - room.low.y) * page_widest, wide = room.high.x - room.low.x; wide > widest) {
        room.low.x += (wide - widest) / 2;
        room.high.x -= (wide - widest) / 2;
    }
    room.low = {std::floor(room.low.x), std::floor(room.low.y)};
    room.high = {std::floor(room.high.x), std::floor(room.high.y)};
    const float tall = room.high.y - room.low.y, unit = std::clamp(ImGui::GetFontSize() / 13, tall / 420, tall / 160), margin = 16 * unit, small = 14 * unit;
    draw->AddRectFilled({room.low.x + 3 * unit, room.low.y + 4 * unit}, {room.high.x + 3 * unit, room.high.y + 4 * unit}, IM_COL32(0, 0, 0, 110), 4 * unit);
    draw->AddRectFilled(room.low, room.high, paper, 4 * unit);
    const auto plain = [&](ImVec2 at, float letters, ImU32 color, const std::string &value, float wrap = 0) {
        draw->AddText(ImGui::GetFont(), letters, {std::floor(at.x), std::floor(at.y)}, color, value.c_str(), nullptr, wrap);
    };
    const std::string number = page.count > 1 ? "Page " + std::to_string(page.number) + " of " + std::to_string(page.count) : std::string();
    const float number_wide = measure(small, number.c_str()).x;
    draw->PushClipRect(room.low, {room.high.x - margin - number_wide - margin, room.high.y}, true);
    plain({room.low.x + margin, room.low.y + 9 * unit}, small, faint, page.name);
    draw->PopClipRect();
    plain({room.high.x - margin - number_wide, room.low.y + 9 * unit}, small, faint, number);
    const float head = room.low.y + 9 * unit + small + 6 * unit;
    draw->AddLine({room.low.x + margin, head}, {room.high.x - margin, head}, ghost, std::max(1.0f, unit));

    // The keys, below another line. A phone has buttons for them.
    float foot = room.high.y - margin * 0.6f;
    if (with.bindings) {
        struct Hint {
            std::string key, text;
            bool on = true;
        };
        const auto key = [&](std::string_view action) { return hud_key(*with.bindings, action, with.gamepad); };
        const bool last = page.number == page.count;
        std::vector<Hint> hints{{key(gameplay::interact_action), last ? "Stop reading" : "Next page"}};
        if (page.count > 1) hints.push_back({key(gameplay::interact_next_action), "Page back", page.number > 1});
        if (!last) hints.push_back({key(gameplay::put_down_action), "Stop reading"});
        std::erase_if(hints, [](const Hint &h) { return h.key.empty(); });
        float letters = 15 * unit, total = 0;
        const auto lay = [&] {
            total = -22 * unit;
            for (const auto &h : hints) total += measure(letters, h.key.c_str()).x + measure(letters, h.text.c_str()).x + 42 * unit;
        };
        lay();
        for (int tries = 0; tries < 4 && total > room.high.x - room.low.x - 2 * margin; ++tries) {
            letters *= std::max(0.3f, (room.high.x - room.low.x - 2 * margin) / total * 0.95f);
            lay();
        }
        foot = room.high.y - letters - 18 * unit;
        draw->AddLine({room.low.x + margin, foot}, {room.high.x - margin, foot}, ghost, std::max(1.0f, unit));
        float x = room.low.x + margin;
        const float y = foot + 9 * unit;
        for (const auto &h : hints) {
            const float wide = measure(letters, h.key.c_str()).x + 12 * unit;
            draw->AddRect({x, y - 3 * unit}, {x + wide, y + letters + 3 * unit}, h.on ? ink : ghost, 4 * unit, std::max(1.0f, 1.2f * unit));
            plain({x + 6 * unit, y}, letters, h.on ? ink : ghost, h.key);
            plain({x + wide + 8 * unit, y}, letters, h.on ? ink : ghost, h.text);
            x += wide + 30 * unit + measure(letters, h.text.c_str()).x;
        }
        foot -= 6 * unit;
    }

    const ImVec2 low{room.low.x + margin, head + 10 * unit}, high{room.high.x - margin, foot};
    if (!page.image.empty()) {
        if (how.picture && how.picture_size.x > 0 && how.picture_size.y > 0) {
            const float fits = std::min((high.x - low.x) / how.picture_size.x, (high.y - low.y) / how.picture_size.y);
            const ImVec2 half{how.picture_size.x * fits / 2, how.picture_size.y * fits / 2}, middle{(low.x + high.x) / 2, (low.y + high.y) / 2};
            draw->AddImage(ImTextureRef(ImTextureID(how.picture)), {middle.x - half.x, middle.y - half.y}, {middle.x + half.x, middle.y + half.y});
        } else plain(low, 18 * unit, faint, "This picture cannot be shown: " + page.image, high.x - low.x);
        return room;
    }
    // As large as it fits, up to letters that are read from a sofa.
    float letters = 24 * unit;
    const float wrap = high.x - low.x;
    for (int tries = 0; tries < 60; ++tries) {
        const auto extent = ImGui::GetFont()->CalcTextSizeA(letters, FLT_MAX, wrap, page.text.c_str());
        if (extent.y <= high.y - low.y && extent.x <= wrap + 1) break;
        letters *= 0.95f;
    }
    plain(low, letters, ink, page.text, wrap);
    return room;
}

std::optional<ImVec2> target_on_screen(const PlayerGame &game, ImVec2 origin, ImVec2 size) {
    const auto *chooser = game.run().chooser();
    if (!chooser || !chooser->offer().target) return std::nullopt;
    const auto at = game.on_screen(chooser->offer().focus, double(size.x) / double(size.y));
    if (!at) return std::nullopt;
    return ImVec2{origin.x + float((*at)[0]) * size.x, origin.y + float((*at)[1]) * size.y};
}

namespace {
// Words in a box, on at most `lines` lines and smaller where they would not fit. Gives how high they came.
float words_in(ImDrawList *draw, ImVec2 low, float width, float size, std::size_t lines, ImU32 color, const std::string &value) {
    std::vector<std::string> rows;
    for (float smaller = 1; smaller > 0.3f; smaller *= 0.93f) {
        rows.assign(1, "");
        for (std::size_t at = 0; at < value.size();) {
            const auto end = std::min(value.find(' ', at), value.size());
            const std::string word = value.substr(at, end - at), longer = rows.back().empty() ? word : rows.back() + ' ' + word;
            if (rows.back().empty() || measure(size * smaller, longer.c_str()).x <= width) rows.back() = longer;
            else rows.push_back(word);
            at = end + 1;
        }
        if (rows.size() <= lines && std::all_of(rows.begin(), rows.end(), [&](const std::string &row) { return measure(size * smaller, row.c_str()).x <= width; })) {
            size *= smaller;
            break;
        }
    }
    if (draw)
        for (std::size_t i = 0; i < rows.size(); ++i) hud_text(draw, {low.x + (width - measure(size, rows[i].c_str()).x) / 2, low.y + size * float(i)}, size, color, rows[i].c_str());
    return size * float(rows.size());
}
} // namespace

void draw_touch_controls(ImDrawList *draw, const gameplay::TouchControls &controls, const gameplay::Stick &move, std::optional<ImVec2> at) {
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
    if (at) {
        draw->AddCircle(*at, 7 * u, IM_COL32(0, 0, 0, 150), 24, 3.5f * u);
        draw->AddCircle(*at, 7 * u, IM_COL32(255, 205, 90, 235), 24, 2 * u);
    }
    for (const auto &b : controls.context_buttons()) {
        const float width = b.width - 12 * u;
        const ImVec2 low{b.x - b.width / 2, b.y - b.height / 2}, high{b.x + b.width / 2, b.y + b.height / 2};
        const auto write = [&](const std::string &text, const std::string &why, ImU32 color) {
            const float size = 13 * u * std::min(b.height / (gameplay::context_button_height * u), 1.0f), small = size * 0.77f;
            const std::size_t lines = why.empty() ? 2 : 1;
            const float tall = words_in(nullptr, {}, width, size, lines, 0, text) + (why.empty() ? 0 : words_in(nullptr, {}, width, small, 2, 0, why) + 2 * u);
            const float top = b.y - tall / 2, below = words_in(draw, {low.x + 6 * u, top}, width, size, lines, color, text);
            if (!why.empty()) (void)words_in(draw, {low.x + 6 * u, top + below + 2 * u}, width, small, 2, color, why);
        };
        if (b.shown) {
            const bool can = b.why.empty();
            draw->AddRectFilled(low, high, b.held ? IM_COL32(70, 110, 160, 215) : IM_COL32(20, 26, 36, can ? 190 : 150), 12 * u);
            draw->AddRect(low, high, b.way_out ? IM_COL32(255, 205, 90, b.held ? 255 : 190) : IM_COL32(230, 236, 245, !can ? 60 : b.held ? 230 : 140), 12 * u, 2 * u);
            write(b.text, b.why, can ? white : IM_COL32(175, 183, 195, 255));
        } else if (b.way_out && !controls.doing().empty()) {
            draw->AddRectFilled(low, high, IM_COL32(20, 26, 36, 110), 12 * u); // Only said: no edge, and nothing to press.
            write(controls.doing(), {}, IM_COL32(205, 213, 224, 255));
        }
    }
    for (const auto &b : controls.buttons()) {
        if (!b.shown) continue;
        const ImVec2 c{b.x, b.y};
        draw->AddCircleFilled(c, b.radius, b.held ? IM_COL32(70, 110, 160, 190) : IM_COL32(20, 26, 36, 120), 40);
        draw->AddCircle(c, b.radius, IM_COL32(230, 236, 245, b.held ? 230 : 140), 40, 2 * u);
        hud_centered(draw, c, (b.radius > 35 * u ? 15.0f : 11.0f) * u, white, b.label.c_str(), b.radius * 1.9f);
    }
}
} // namespace engine::player
