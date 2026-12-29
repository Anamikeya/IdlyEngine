#pragma once
// The device side of the game's input, the same in the editor's Play and in the player (Milestone 7, D6): whether the
// game holds the mouse, and what the keys, the mouse and the first gamepad are doing. Milestone 10: the bindings are
// the game's own (Game.project's input lines, gameplay/input.h); reading the devices (here, GLFW) is kept apart from
// mapping them (gameplay::InputMap), so tests give the map synthetic state.
#ifndef GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_NONE
#endif
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <engine/gameplay/game.h>
#include <engine/gameplay/input.h>
#include <chrono>
#include <memory>

namespace engine::player {

// The first joystick GLFW knows as a gamepad (its mapping database covers XInput and most pads), as gameplay reads
// pads: triggers 0 to 1. Not connected when there is none.
inline gameplay::PadState poll_gamepad() {
    gameplay::PadState pad;
    for (int jid = GLFW_JOYSTICK_1; jid <= GLFW_JOYSTICK_LAST; ++jid) {
        if (!glfwJoystickIsGamepad(jid)) continue;
        GLFWgamepadstate state{};
        if (!glfwGetGamepadState(jid, &state)) continue;
        pad.connected = true;
        for (std::size_t b = 0; b < gameplay::PadState::button_count; ++b) pad.buttons[b] = state.buttons[b] == GLFW_PRESS;
        for (std::size_t a = 0; a < 4; ++a) pad.axes[a] = state.axes[a];
        pad.axes[4] = (state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] + 1) * 0.5f;
        pad.axes[5] = (state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] + 1) * 0.5f;
        break;
    }
    return pad;
}

struct GameInput {
    gameplay::InputMap map = gameplay::InputMap::shooter_defaults();
    bool captured = false;
    bool gamepad = false; // The gamepad was used last, so what is on the screen names its buttons.
    double last_x = 0, last_y = 0;
    // The player's Settings: times the game's own sensitivity, and up and down swapped.
    double sensitivity = 1;
    bool invert_y = false;
    // The bindings `map` was made from; null for the defaults it starts with.
    std::shared_ptr<const gameplay::InputBindings> source;

    // Plays with these bindings from now on (another game, or the project's changed); the same ones change nothing.
    void use(const std::shared_ptr<const gameplay::InputBindings> &bindings) {
        if (!bindings || bindings == source) return;
        source = bindings;
        if (*bindings == map.bindings()) return;
        map = gameplay::InputMap(*bindings);
    }
    void capture(GLFWwindow *window) {
        if (captured) return;
        captured = true;
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
        if (glfwRawMouseMotionSupported()) glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
        glfwGetCursorPos(window, &last_x, &last_y);
        auto &io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NoMouse;
        io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
    }
    void release(GLFWwindow *window) {
        if (!captured) return;
        captured = false;
        glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, GLFW_FALSE);
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        map.release_all();
        auto &io = ImGui::GetIO();
        io.ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    }
    // Once per frame while the game holds the mouse: devices to actions and axes, and the look to the game's aim. The
    // frame is for the game and the scripts (runtime::PlaySession::set_input). `elapsed` is the frame's time, for a
    // stick that turns the look.
    gameplay::InputFrame feed(GLFWwindow *window, gameplay::Game &game, std::chrono::nanoseconds elapsed = {}) { return feed(window, &game, elapsed); }
    // The same for a scene with no game to aim: the actions alone, for its scripts.
    gameplay::InputFrame feed(GLFWwindow *window, gameplay::Game *game, std::chrono::nanoseconds elapsed = {}) {
        for (const int code : map.device_codes()) {
            const bool down = code >= gameplay::code::mouse_button ? glfwGetMouseButton(window, code - gameplay::code::mouse_button) == GLFW_PRESS
                                                                   : glfwGetKey(window, code) == GLFW_PRESS;
            map.set(code, down);
        }
        double x = 0, y = 0;
        glfwGetCursorPos(window, &x, &y);
        map.move_mouse(x - last_x, y - last_y);
        last_x = x; last_y = y;
        if (map.reads_gamepad()) map.set_gamepad(poll_gamepad());
        const auto taken = map.take(std::chrono::duration<double>(elapsed).count());
        gamepad = taken.gamepad;
        return apply(taken, game);
    }
    // The look of a frame to the game, at the player's sensitivity and invert Y.
    gameplay::InputFrame apply(gameplay::InputFrame frame, gameplay::Game *game) const {
        if (game) game->look(frame.look_x * sensitivity, frame.look_y * (invert_y ? -sensitivity : sensitivity));
        return frame;
    }
};
} // namespace engine::player
