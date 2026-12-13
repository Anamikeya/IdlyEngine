#pragma once
// The device side of the game's input, the same in the editor's Play and in the player (Milestone 7, D6): whether the
// game holds the mouse, and what the keys are doing.
#ifndef GLFW_INCLUDE_NONE
#define GLFW_INCLUDE_NONE
#endif
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <engine/gameplay/game.h>
#include <engine/gameplay/input.h>

namespace engine::player {
struct GameInput {
    gameplay::InputMap map = gameplay::InputMap::shooter_defaults();
    bool captured = false;
    double last_x = 0, last_y = 0;
    // The player's Settings: times the game's own sensitivity, and up and down swapped.
    double sensitivity = 1;
    bool invert_y = false;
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
    // Once per frame while the game holds the mouse: devices to actions, mouse to aim. The actions are for the game and
    // the scripts (runtime::PlaySession::set_input).
    gameplay::InputFrame feed(GLFWwindow *window, gameplay::Game &game) { return feed(window, &game); }
    // The same for a scene with no game to aim: the actions alone, for its scripts.
    gameplay::InputFrame feed(GLFWwindow *window, gameplay::Game *game) {
        using namespace gameplay::code;
        for (const int key : {w, a, s, d, e, q, r, space, left_shift}) map.set(key, glfwGetKey(window, key) == GLFW_PRESS);
        map.set(mouse_left, glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS);
        double x = 0, y = 0;
        glfwGetCursorPos(window, &x, &y);
        if (game) game->look((x - last_x) * sensitivity, (y - last_y) * (invert_y ? -sensitivity : sensitivity));
        last_x = x; last_y = y;
        return map.take();
    }
};
} // namespace engine::player
