#pragma once
// The interaction proof (Milestone 14, slice 1c): a chair at a table, a drawer and a folder, driven by plain C++, so that somebody
// can see and say whether this way of doing it looks good enough. engine_player --interaction-proof is the only way to it, with
// the project of Samples/InteractionProof. It goes when the engine's own interactions (plan, slice 2c) take its place.
#include <engine/animation/animation.h>
#include <engine/player/player_game.h>
#include <array>
#include <optional>
#include <string>

namespace engine::player {

// The folder beside the program that the build puts the proof's project in.
inline constexpr std::string_view interaction_proof_folder = "interaction-proof";

// For every run of a PlayerGame: PlayerGame::open's `driver`.
PlayerGame::DriverMaker interaction_proof();

// Where a person stands: feet on the floor, facing as CharacterPlace has it.
struct ProofPlace {
    double x = 0, y = 0, z = 0, facing = 0;
};
// What the tests and the pictures read of a running proof.
struct ProofReport {
    std::string action, step;     // Both empty while the person walks about.
    std::string posture;          // "standing", "chair" or "table".
    ProofPlace body;              // Where the driver has the person in this tick.
    std::optional<ProofPlace> hold; // The point the action holds them at, while it does.
    double chair = 0, drawer = 0; // Metres pulled out.
    bool chair_out = false, drawer_open = false, folder_held = false; // The states, which change in one tick.
    std::array<bool, 2> touching{};                              // Left, right: the palm is on its grip.
    std::array<std::optional<animation::HandTarget>, 2> grips{}; // What each hand reaches for.
    std::array<bool, 2> planted{};                               // Left, right: the foot stands on the floor.
};
// Null for a run that has another driver or none.
std::optional<ProofReport> proof_report(const runtime::PlaySession &);

} // namespace engine::player
