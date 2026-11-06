#pragma once
// A game running (Milestone 7, D1): a copy of a scene with its own command bus, physics, game, scripts, particles,
// animation and ragdolls, advanced in fixed ticks. The editor's Play and Simulate run on one, and so does the player, so a
// game plays the same in both. Throwing it away throws away everything the run changed. Owner thread only.
#include <engine/animation/animation.h>
#include <engine/commands/CommandBus.hpp>
#include <engine/effects/particles.h>
#include <engine/gameplay/game.h>
#include <engine/physics/scene_physics.h>
#include <engine/renderer/RenderSnapshot.hpp>
#include <engine/runtime/game_content.h>
#include <engine/runtime/scene_view.h>
#include <engine/scripting/script_world.h>
#include <array>
#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace engine::runtime {

// Time spent in fixed ticks. `animation` is posing animators and ragdolls in a tick, and `scripts` running scripts (both
// of a tick's calls, applying what they changed and carrying out what they asked), each apart from `gameplay`, which is
// the C++ game. `effects` is advancing the particles, once an update, over `effect_updates` updates.
struct SimulationTiming {
    std::uint64_t ticks = 0, effect_updates = 0;
    std::chrono::nanoseconds physics{0}, physics_max{0}, gameplay{0}, animation{0}, animation_max{0}, effects{0}, effects_max{0};
    std::chrono::nanoseconds scripts{0}, scripts_max{0};
};

class PlaySession {
public:
    static constexpr std::chrono::nanoseconds fixed_step{16'666'667}; // 60 Hz.
    static constexpr int max_ticks_per_update = 5;
    struct Options {
        // Poses a host set, which win over the run's own (tests and previews); none when null. Must outlive the run.
        const std::map<EntityId, renderer::Pose> *host_poses = nullptr;
        // Where tick times add up; none when null. Must outlive the run.
        SimulationTiming *timing = nullptr;
    };
    // Copies the scene and starts it: its bodies built, its game and scripts set up. The content must outlive the run.
    static Result<std::unique_ptr<PlaySession>> start(const SceneSnapshot &, GameContent &, Options = {});
    ~PlaySession();
    PlaySession(const PlaySession &) = delete;
    PlaySession &operator=(const PlaySession &) = delete;

    Scene &scene() { return scene_; }
    const Scene &scene() const { return scene_; }
    commands::CommandBus &bus() { return bus_; }
    const commands::CommandBus &bus() const { return bus_; }
    physics::ScenePhysics &physics() { return *physics_; }
    const physics::ScenePhysics &physics() const { return *physics_; }
    // The game the scene's behaviors set up; null for a scene without one.
    gameplay::Game *game() const { return game_.get(); }
    // The scene's scripts; null when no entity runs one.
    scripting::ScriptWorld *scripts() const { return scripts_.get(); }
    effects::ParticleSystem &particles() { return particles_; }
    const effects::ParticleSystem &particles() const { return particles_; }
    animation::AnimationSystem &animation() { return animation_; }
    const animation::AnimationSystem &animation() const { return animation_; }
    // How the run's scene is drawn now.
    SceneView view() const;

    bool paused() const { return paused_; }
    void pause();
    void resume();
    // Advances the particles, then the run in whole fixed ticks, at most max_ticks_per_update a call: a long stall drops
    // the backlog instead of catching up in a burst. Nothing while paused.
    void update(std::chrono::nanoseconds elapsed);
    // One fixed tick and its particles, while paused.
    Result<void> step();
    std::uint64_t ticks() const { return ticks_; }
    // Actions for the game and the scripts, kept until a tick has seen them.
    void set_input(const gameplay::InputFrame &);
    // on_stop for the scripts, before the run ends.
    void stop_scripts();

    // ---- Ragdolls (Milestone 5, D7): the run's physics holds the bodies ----
    // Turns the entity into a ragdoll from the pose it is in, moving as that pose and its body were. An impulse at a world
    // point (a shot) lands on the part nearest it.
    Result<void> start_ragdoll(EntityId, std::optional<std::pair<Vec3, Vec3>> impulse_at = std::nullopt);
    Result<void> stop_ragdoll(EntityId);
    bool ragdolled(EntityId id) const { return ragdolls_.contains(id); }
    std::vector<EntityId> ragdolled_entities() const;
    // The pose a ragdoll's bodies put the entity in; null for an entity that is not one.
    renderer::Pose ragdoll_pose(EntityId) const;

    // ---- What happened ----
    // A physics failure, which paused the run; empty otherwise.
    const std::string &physics_error() const { return physics_error_; }
    // What the game or scripts asked for that could not be done, newest last.
    const std::vector<std::string> &issues() const { return issues_; }
    // Clip events crossed since the last take, oldest first.
    std::vector<animation::AnimationEvent> take_events() { return std::exchange(heard_, {}); }

private:
    PlaySession(GameContent &, Options);
    void tick();
    // Poses the ragdolls from their bodies; tick() calls it after physics.
    void pose_ragdolls();
    // Plays what the game asked for: Walk is the Animator's clip, Idle a clip named "idle", Flinch one named "hit",
    // layered on top. A name that starts with the word wins over one that only has it.
    void play_cue(EntityId, gameplay::AnimationCue);
    // Fires the effect of the source's emitter, for the game or a script. Visual only.
    void fire_effect(const gameplay::EffectEvent &);
    renderer::Pose host_pose(EntityId) const;

    GameContent &content_;
    Options options_;
    // Destroyed in reverse: what holds references to the scene, bus and physics goes first (contract C-3).
    Scene scene_;
    commands::CommandBus bus_{scene_, 0}; // A run's edits are thrown away with it, so they keep no history.
    std::unique_ptr<physics::ScenePhysics> physics_;
    std::unique_ptr<gameplay::Game> game_;
    std::unique_ptr<scripting::ScriptWorld> scripts_;
    effects::ParticleSystem particles_{1}; // The same seed each run, so a run's particles repeat.
    animation::AnimationSystem animation_; // Ticks with the game, so what gameplay plays is in step with it.
    // Entities lying as ragdolls: their bodies are in the physics; this turns them back into a pose each tick.
    struct RagdollRun {
        std::uint64_t id = 0;
        std::vector<int> parents;                     // Of the model's joints.
        std::vector<animation::JointMatrix> base;     // The pose it fell from; joints without a body keep its local transforms.
        std::vector<std::array<double, 3>> scales;    // Each joint's world scale when it fell, which bodies do not carry.
        renderer::Pose pose;
    };
    std::map<EntityId, RagdollRun> ragdolls_;
    std::vector<std::string> issues_;
    std::vector<animation::AnimationEvent> heard_;
    std::string physics_error_;
    bool paused_ = false;
    std::uint64_t ticks_ = 0;
    std::chrono::nanoseconds accumulated_{0};
};

} // namespace engine::runtime
