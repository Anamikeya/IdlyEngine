#pragma once
// What an `expect` line says (docs/SCRIPT_TESTS.md): in a project's script tests, and in the input of a headless run
// (Milestone 14, slice 2b).
#include <engine/remote/json.h>
#include <cstdint>
#include <string>

namespace engine::player {

// How a value is compared with what the test says.
struct TestComparison {
    enum class How : std::uint8_t { Is, IsNot, Above, Below, AtLeast, AtMost, Near, Has };
    How how = How::Is;
    remote::Json value;  // A number, a text, a bool, null for "none", or three numbers.
    double distance = 0; // Near: within this.
};

// One `expect` line.
struct TestCheck {
    enum class What : std::uint8_t { Exists, Gone, NearPlace, NearEntity, Coordinate, ScriptField, Animation, Game, Log, NotInLog, ScriptError, NoScriptError, Object, Actor };
    What what = What::Exists;
    int line = 0;
    // First looked at after tick `first`. Every: it must hold after each tick to `last`. Otherwise it must have held
    // after one of them.
    std::uint64_t first = 0, last = 0;
    bool every = false;
    std::string entity;       // The entity's name (an object's key; an actor's name, empty for the character that is played), or...
    std::uint64_t id = 0;     // ...its id (`entity 24`).
    std::string other;        // NearEntity: the other's name.
    std::string name;         // The script's field, the animation's value, the game's value, the coordinate, the text looked for,
                              // or an object's or actor's state.
    bool negated = false;     // `not near`.
    TestComparison compare;
    std::string text;         // What is expected, as the test says it.
};

} // namespace engine::player
