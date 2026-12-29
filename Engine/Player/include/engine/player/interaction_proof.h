#pragma once
// The interaction proof (Milestone 14, slices 1c and 2c): a room with a chair, a table, a drawer, a door and a lamp, played from
// object files by the engine's interactions (gameplay/interactions.h). engine_player --interaction-proof starts it, with the
// project of Samples/InteractionProof. Here is only what the engine does not do yet: which thing the keys use, the hints, and the
// change between the two views. Slice 2d's chooser takes the first two over.
#include <engine/gameplay/input.h>
#include <engine/runtime/play_session.h>
#include <engine/scene/Scene.hpp>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::player {

// The folder beside the program that the build puts the proof's project in.
inline constexpr std::string_view interaction_proof_folder = "interaction-proof";

// Interact and Other use what is near and looked at, View goes to the other scene of the project. PlayerGame::open's `keys`.
class ProofKeys {
public:
    // In each tick, before the interactions': PlaySessionOptions::before_interactions.
    void tick(runtime::PlaySession &, const gameplay::InputFrame &);
    // What the person can do now, a line each: the input action's name, and what it does. Without a name it is only said.
    [[nodiscard]] const std::vector<std::pair<std::string, std::string>> &prompts() const { return prompts_; }
    // The scene of the other view as this one was left: what is open or lit, where the person is and how they look.
    void carry_into(SceneSnapshot &);
    // Before that scene's first frame: who sat there sits, not stands and then sits.
    void take_seat(runtime::PlaySession &);
    // Nothing is left of the run before.
    void begin_afresh();

private:
    // Something that can be done: the object (0: nothing), its action and what that is called.
    struct Offer {
        EntityId object = 0;
        std::string action, name;
    };
    void choose(runtime::PlaySession &);
    void hint(const runtime::PlaySession &);
    void other_view(runtime::PlaySession &);

    std::array<Offer, 2> offers_; // For Interact, for Other.
    std::string refused_; // What Interact would be for, and why it cannot be done just now.
    std::string note_;
    int note_ticks_ = 0;
    std::uint64_t ticks_ = 0, began_ = 0;
    bool first_person_ = false;
    std::vector<std::pair<std::string, std::string>> prompts_;
    struct Seat {
        std::string object, action;
    };
    struct Carried {
        std::vector<std::pair<std::string, std::vector<assets::ObjectValue>>> states; // By key.
        gameplay::CharacterPlace place;
        double yaw = 0, pitch = 0;
        std::optional<Seat> seat;
    };
    std::optional<Carried> carried_;
    std::optional<Seat> seat_;
};

} // namespace engine::player
