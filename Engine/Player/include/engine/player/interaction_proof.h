#pragma once
// The interaction proof (Milestone 14, slices 1c and 2c): a room with a chair, a table, a drawer, a door and a lamp, played from
// object files by the engine's interactions (gameplay/interactions.h), with the engine's list of what can be done
// (gameplay/interaction_choice.h). engine_player --interaction-proof starts it, with the project of Samples/InteractionProof. Here
// is only what no game needs: the change between the two views.
#include <engine/gameplay/input.h>
#include <engine/runtime/play_session.h>
#include <engine/scene/Scene.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::player {

// The folder beside the program that the build puts the proof's project in.
inline constexpr std::string_view interaction_proof_folder = "interaction-proof";

// View goes to the other scene of the project. PlayerGame::open's `keys`.
class ProofKeys {
public:
    // In each tick, before the interactions': PlaySessionOptions::before_interactions.
    void tick(runtime::PlaySession &, const gameplay::InputFrame &);
    // The scene of the other view as this one was left: what is open or lit, where things lie, where the person is and how they look.
    void carry_into(SceneSnapshot &);
    // Before that scene's first frame: who sat there sits, not stands and then sits, and what was in a hand is in it.
    void take_seat(runtime::PlaySession &);
    // Nothing is left of the run before.
    void begin_afresh();

private:
    void other_view(runtime::PlaySession &);

    bool first_person_ = false;
    struct Seat {
        std::string object, action;
    };
    struct Hold {
        std::string thing; // By key, as below.
        std::size_t hand = 0;
        int quarter = 0;
    };
    struct Lies {
        std::string thing;
        EntityId parent = 0;
        Transform transform;
    };
    struct Carried {
        std::vector<std::pair<std::string, std::vector<assets::ObjectValue>>> states; // By key.
        gameplay::CharacterPlace place;
        double yaw = 0, pitch = 0;
        std::optional<Seat> seat;
        std::vector<Hold> holds;
        std::vector<Lies> lies;
    };
    std::optional<Carried> carried_;
    std::optional<Seat> seat_;
    std::vector<Hold> holds_;
};

} // namespace engine::player
