#pragma once
// --ui-steps <file>, for tests, with --hidden only: works the hidden editor's own interface from a file, by events given to ImGui
// alone. The person's mouse and keyboard are not touched, and nothing of the system's input is read, so this does not replace a
// real-input run: it shows what the panels do with a click or a key, not that Windows delivers one. One step a line:
//
//   click Script.Break.5         by the control's name in the UI map; right_click and double_click too
//   key Shift+F11
//   type self.hp < 10
//   expect debug_stop=S:5        a field of the --game-log line; waits for it up to ten seconds
//
// The editor closes after the last step. A step that cannot be done ends it with exit code 1 and what was there instead.
#include "ui/EditorUI.hpp"

#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace engine::editor {
class UiSteps {
    std::vector<std::string> steps_;
    std::size_t at_ = 0;
    int phase_ = 0, wait_ = 0;
    std::chrono::steady_clock::time_point since_ = std::chrono::steady_clock::now();
    static constexpr int settle = 4; // Frames between two events, for panels that answer a frame later.

    [[noreturn]] void fail_step(const std::string &why) const { throw std::runtime_error("--ui-steps, step " + std::to_string(at_ + 1) + " \"" + steps_[at_] + "\": " + why); }
    static std::string field(const std::string &fields, const std::string &name) {
        const auto found = fields.find(" " + name + "=");
        if (found == std::string::npos) return "(no such field)";
        const auto from = found + name.size() + 2;
        return fields.substr(from, fields.find(' ', from) - from);
    }

public:
    void read(const std::filesystem::path &file) {
        std::ifstream in(file, std::ios::binary);
        if (!in) throw std::runtime_error("--ui-steps: the file cannot be read");
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty() && line.front() != '#') steps_.push_back(std::move(line));
        }
    }
    bool any() const { return !steps_.empty(); }
    // Before each frame. True once every step was done.
    bool frame(const EditorUI &ui) {
        if (wait_ > 0) { --wait_; return false; }
        if (at_ == steps_.size()) return true;
        auto &io = ImGui::GetIO();
        const auto &step = steps_[at_];
        const auto space = step.find(' ');
        const auto verb = step.substr(0, space), what = space == std::string::npos ? std::string() : step.substr(space + 1);
        const bool late = std::chrono::steady_clock::now() - since_ > std::chrono::seconds(10);
        const auto next = [&] { ++at_; phase_ = 0; since_ = std::chrono::steady_clock::now(); };
        wait_ = settle;
        if (verb == "expect") {
            const auto equals = what.find('=');
            const auto now = field(ui.log_fields(), what.substr(0, equals));
            if (now == what.substr(equals + 1)) next();
            else if (late) fail_step("it is " + now);
            else wait_ = 0;
        } else if (verb == "key") {
            const auto chord = parse_chord(what);
            const auto key = chord ? EditorUI::imgui_key(chord->key) : std::nullopt;
            if (!key) fail_step("no such key");
            const bool down = phase_ == 0;
            if (chord->modifiers & modifier::ctrl) io.AddKeyEvent(ImGuiMod_Ctrl, down);
            if (chord->modifiers & modifier::shift) io.AddKeyEvent(ImGuiMod_Shift, down);
            if (chord->modifiers & modifier::alt) io.AddKeyEvent(ImGuiMod_Alt, down);
            io.AddKeyEvent(*key, down);
            if (down) phase_ = 1;
            else next();
        } else if (verb == "type") {
            io.AddInputCharactersUTF8(what.c_str());
            next();
        } else if (verb == "click" || verb == "right_click" || verb == "double_click") {
            const int button = verb == "right_click" ? 1 : 0, clicks = verb == "double_click" ? 2 : 1;
            if (phase_ == 0) {
                const auto place = ui.ui_map.find(what);
                if (!place) {
                    if (late) fail_step("no control of that name is on screen");
                    wait_ = 0;
                    return false;
                }
                io.AddMousePosEvent(((*place)[0] + (*place)[2]) / 2, ((*place)[1] + (*place)[3]) / 2);
                phase_ = 1;
            } else {
                io.AddMouseButtonEvent(button, phase_ % 2 == 1);
                wait_ = clicks == 2 ? 1 : settle;
                if (++phase_ > clicks * 2) next();
            }
        } else fail_step("a step is click, right_click, double_click, key, type or expect");
        return false;
    }
};
} // namespace engine::editor
