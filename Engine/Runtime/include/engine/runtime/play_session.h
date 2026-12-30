#pragma once
// A game running (Milestone 7, D1): a copy of a scene with its own command bus, physics, game, scripts, particles,
// animation and ragdolls, advanced in fixed ticks. The editor's Play and Simulate run on one, and so does the player, so a
// game plays the same in both. Throwing it away throws away everything the run changed. Owner thread only.
#include <engine/animation/animation.h>
#include <engine/commands/CommandBus.hpp>
#include <engine/effects/particles.h>
#include <engine/gameplay/game.h>
#include <engine/gameplay/interaction_choice.h>
#include <engine/gameplay/interactions.h>
#include <engine/physics/scene_physics.h>
#include <engine/renderer/RenderSnapshot.hpp>
#include <engine/runtime/game_content.h>
#include <engine/runtime/horde_parts.h>
#include <engine/runtime/scene_view.h>
#include <engine/runtime/transform_history.h>
#include <engine/scripting/script_world.h>
#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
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
    // The horde's step, a part of gameplay, and what of it went into finding ways round the walls (Milestone 12, slice 6).
    std::chrono::nanoseconds horde{0}, horde_max{0}, horde_navigation{0}, horde_navigation_max{0};
    // What characters do with things, a part of gameplay, and which clips, palms and feet show it, a part of animation, without
    // the solving of the poses (Milestone 14, slice 2b).
    std::chrono::nanoseconds interactions{0}, interactions_max{0}, interaction_figures{0}, interaction_figures_max{0};
    // Ticks in which the two together took longer than what the plan allows one on a PC and on a phone (its 2.11; slice 8a).
    static constexpr std::chrono::microseconds interactions_on_pc{200}, interactions_on_phone{1000};
    std::uint64_t interactions_over_pc = 0, interactions_over_phone = 0;
    // Updates that ran PlaySession::max_ticks_per_update ticks and still had time left, and the game time they dropped
    // (Milestone 12, fix F5): the game ran in slow motion for that long. Real time only: a host that feeds fixed steps
    // (headless) never drops any.
    std::uint64_t slow_updates = 0;
    std::chrono::nanoseconds dropped{0};

    // What was added since `before`, an earlier copy of the same timing. The longest times (`_max`) are not kept apart by
    // when they came, so they are 0.
    [[nodiscard]] SimulationTiming since(const SimulationTiming &before) const;
};

// How the body of somebody with a character file fits what is around it, in numbers (PlaySession::body_fit). Metres in the world.
struct BodyFit {
    struct Hand {
        bool on_grip = false;     // An action has it on a point; it takes a quarter of a second to get there.
        std::uint64_t serial = 0; // Another one for each time it goes to one.
        double off = 0;           // From the palm to the point, while on_grip.
        double left_over = 0;     // How much further the arm gets: 0 is a straight one.
    };
    struct Rests {
        double above = 0;    // Over what is solid under it, from where it would just rest on it; less than 0: it has sunk into it.
        EntityId entity = 0; // What that is.
    };
    // Legs, trunk and arms, not the head and the hands, as capsules about their bones a little thinner than a person's. What a foot
    // stands on and what is sat on is not here for the foot and the thighs: that is in `feet` and `hips`. Only things with a collider
    // are looked at, and of those what is drawn, where something is.
    struct In {
        std::string limb; // "left shin", "trunk".
        EntityId entity = 0;
        double depth = 0;
        bool whole = false; // The middle of the limb is in it: it may be deeper.
    };
    std::array<Hand, 2> hands;                // Left, right.
    std::array<std::optional<Rests>, 2> feet; // Nothing: no floor within two metres.
    std::optional<Rests> hips;                // While in a posture, and on the way in and out of it.
    std::vector<In> in;                       // The deepest first.
};

class PlaySession;
class InteractionFigures;

// PlaySession::Options. Outside the class because a nested struct's member initializers cannot serve a default argument
// of the class's own functions (clang rejects it).
struct PlaySessionOptions {
    // How a tick runs, for a host that can stop one half way and go on with it later (the editor's script debugger,
    // Milestone 13); without one a tick is simply called. `run` runs the tick it is given, which must live until it has
    // ended, and `go_on` one that stopped. Both answer true once the tick has ended and false when it stopped. What the tick
    // throws comes out of them.
    struct TickRunner {
        std::function<bool(std::function<void()> tick)> run;
        std::function<bool()> go_on;
    };
    TickRunner tick_runner;
    // Keeps the scripts' texts as they run: scripts()->runtime().text_of().
    bool keep_script_texts = false;
    // Poses a host set, which win over the run's own (tests and previews); none when null. Must outlive the run.
    const std::map<EntityId, renderer::Pose> *host_poses = nullptr;
    // Where tick times add up; none when null. Must outlive the run.
    SimulationTiming *timing = nullptr;
    // The scene's name as Game.project names scenes, for scene_name(); empty for a scene that has none, such as one
    // the editor has not saved in its project.
    std::string scene;
    // The game's input names (Milestone 10, Game.project's input lines), for the scripts' engine.input; null for the
    // default ones. Hosts make their InputMap from the same bindings.
    std::shared_ptr<const gameplay::InputBindings> input;
    // Records what each script costs (Milestone 13): scripts()->runtime().costs(). It changes nothing in the game. A run
    // that goes on in another scene (load) records there from the start again.
    bool record_scripts = false;
    // Called in each tick of a scene that has interactive objects, after the scripts and before what was asked of the objects is
    // done, with the input the tick has: for a host that asks for something itself (the player's proof changes the view).
    std::function<void(PlaySession &, const gameplay::InputFrame &)> before_interactions;
};

class PlaySession {
public:
    static constexpr std::chrono::nanoseconds fixed_step{16'666'667}; // 60 Hz.
    static constexpr int max_ticks_per_update = 5;
    // Updates in a row that drop time before the run warns that it is in slow motion: half a second at 60 fps, so a
    // single stall (loading, a window drag) says nothing. Slow frames say it sooner: three or more in a row that took
    // this long together (2 fps: after 5 s).
    static constexpr int slow_updates_before_warning = 30;
    static constexpr std::chrono::nanoseconds slow_seconds_before_warning{5'000'000'000};
    using Options = PlaySessionOptions;
    // Copies the scene and starts it: its bodies built, its game and scripts set up. The content must outlive the run.
    static Result<std::unique_ptr<PlaySession>> start(const SceneSnapshot &, GameContent &, Options = {});
    // ---- Scene loads (Milestone 7, D7) ----
    // The run going on in `next`, named `name`, in place of `previous`: started fresh with its content and options, its
    // game started if the previous one's had been, and paused if the previous run was. `previous` is not changed, so it
    // can go on should this fail; once it has not, the host stops the previous run's scripts, as for Stop and Restart,
    // and throws it away.
    static Result<std::unique_ptr<PlaySession>> load(const PlaySession &previous, const SceneSnapshot &next, std::string name);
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
    // How the horde is drawn (Milestone 9): runtime::HordeDrawing::add() puts its agents into a frame's parts.
    HordeDrawing &horde_drawing() { return horde_drawing_; }
    const HordeDrawing &horde_drawing() const { return horde_drawing_; }
    // The scene's scripts; null when no entity runs one.
    scripting::ScriptWorld *scripts() const { return scripts_.get(); }
    effects::ParticleSystem &particles() { return particles_; }
    const effects::ParticleSystem &particles() const { return particles_; }
    animation::AnimationSystem &animation() { return animation_; }
    const animation::AnimationSystem &animation() const { return animation_; }
    // What characters do with the scene's interactive objects (Milestone 14); null in a scene that has none.
    gameplay::Interactions *interactions() const { return interactions_.get(); }
    // Which of them the played character's Interact is for, and what can be done with it (slice 2d); null without a game too.
    gameplay::InteractionChooser *chooser() const { return chooser_.get(); }
    // Left, right: the foot stands where an interaction set it down (for tests of how it looks).
    std::array<bool, 2> feet_down(EntityId character) const;
    // How a character's body fits what it does, as it is drawn after this tick (slice 5b): for whoever fits an object to it.
    // Nothing for one without a character file that says where its arms and legs are, and for a first person.
    std::optional<BodyFit> body_fit(EntityId character) const;
    // False for what an object's state hides (a `show` line): a host draws nothing of it, lights nothing with it and lets it throw no
    // particles. Its colliders stay.
    bool shown(EntityId id) const { return !interactions_ || interactions_->drawn(id); }
    // How the run's scene is as its last tick left it: what the tick side reads (clip events, ragdolls, attachments).
    SceneView view() const;

    // ---- Render interpolation (Milestone 10): what a frame draws between the last two ticks. Ticks never read it ----
    // How far the clock is into the next tick, 0 to 1: what update() has not yet spent on ticks over the fixed step. 1
    // while paused, so a paused or stepped run is drawn as its last tick left it, and while a tick is unfinished, so that
    // it is drawn as it stands.
    double interpolation_alpha() const;
    // Where the entity is drawn at interpolation_alpha(); empty when it is drawn at its scene transform (nothing on its
    // way up moved in the last tick, or a teleport).
    std::optional<WorldTransform> drawn_world(EntityId) const;
    // The debris as drawn at interpolation_alpha(): each piece between its pose before the last tick and now.
    std::vector<physics::DebrisState> drawn_debris() const;
    const TransformHistory &transform_history() const { return history_; }
    // A frame's view of the run (Milestone 11): view(), with each animator's and ragdoll's pose and each entity's place as
    // drawn at interpolation_alpha(), so models, what hangs from their joints and emitters follow one blend. Hosts draw
    // with it (scene_parts, the horde, emitters); a host that draws whole ticks uses view(). Ticks never read it, so a
    // run is the same however it is drawn.
    SceneView frame_view() const;
    // A ragdoll's pose as drawn at interpolation_alpha(): between its pose before the last tick and after it. Null for an
    // entity that is not one.
    renderer::Pose drawn_ragdoll_pose(EntityId) const;

    bool paused() const { return paused_; }
    void pause();
    // Also forgets the last tick's history (places, poses and the horde), so the frames after it never draw behind what
    // the paused frames showed.
    void resume();
    // Advances the particles, then the run in whole fixed ticks, at most max_ticks_per_update a call: a long stall drops
    // the backlog instead of catching up in a burst. Nothing while paused, and no tick once a scene load is asked for.
    void update(std::chrono::nanoseconds elapsed);
    // One fixed tick and its particles, while paused; none once a scene load is asked for.
    Result<void> step();
    std::uint64_t ticks() const { return ticks_; } // The unfinished one too.

    // ---- An unfinished tick (Milestone 13): one that Options::tick_runner stopped half way ----
    // update() and step() return at once when it does, with nothing done of what comes after a tick. The run is then as the
    // stopped script left it: it may be read, but not ended or replaced, and update(), step(), pause(), resume() and
    // set_input() do nothing (step() says so) until continue_tick() has run the tick to its end.
    bool tick_unfinished() const { return owed_ != Owed::Nothing; }
    // Goes on with it, to its end or its next stop. At its end does what the caller of the tick had still to do: after
    // step() the particles, and its answer; after update() the time that was left for more ticks is dropped, and counted
    // nowhere. Time stopped is not in the timing.
    Result<void> continue_tick();
    // Actions for the game and the scripts, kept until a tick has seen them.
    void set_input(const gameplay::InputFrame &);
    // on_stop for the scripts, before the run ends.
    void stop_scripts();

    // Asks for the run to go on in another scene, as Game.project names scenes: scripts ask with engine.game.load_scene,
    // which comes here at the end of the tick. Once asked, no more ticks run here: the host takes the request, reads the
    // scene and starts it with load(), so the new scene's first tick follows this one's last whatever the frames. The last
    // request wins. A name that is not a scene's is refused, and nothing is asked.
    Result<void> load_scene(std::string scene);
    std::optional<std::string> take_scene_request() { return std::exchange(scene_request_, std::nullopt); }
    bool scene_requested() const { return scene_request_.has_value(); }
    // The scene being played, as Game.project names it; empty when the host gave it no name.
    const std::string &scene_name() const { return options_.scene; }
    // What a host could not do for the run, such as load a scene a script asked for, among issues().
    void report_issue(std::string issue) { issues_.push_back(std::move(issue)); }
    // Scripts' graph writes waiting for their animator (Milestone 11): one per entity and parameter, the last written.
    std::size_t graph_writes_waiting() const { return waiting_graph_requests_.size(); }
    // How many ticks a graph write waits for its animator, one spawned since the last frame, before it is dropped with
    // an issue: far more than the ticks between two frames (max_ticks_per_update).
    static constexpr std::uint64_t graph_write_wait_ticks = 60;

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
    // Limits the run reached that change what it does without an error, each said once a run (Milestone 12, fix F5): the
    // horde full (spawns refused), clip events past animation::max_queued_events in a tick (the oldest dropped), and the
    // game in slow motion (updates in a row dropped time: see slow_updates_before_warning). Each is among issues() too, so
    // hosts that log issues log them; hosts that show only some issues (the editor) show these.
    const std::vector<std::string> &warnings() const { return warnings_; }
    // What is wrong with the scene's interactive objects now, then what went wrong with them, with whose it is (Milestone 14, slice 5a).
    // What a changed file mends is taken out; issues() has each as it was found and keeps it. Another revision: they were looked at again.
    const std::vector<gameplay::InteractionProblem> &interaction_findings() const { return interaction_findings_; }
    std::uint64_t interaction_findings_revision() const { return interaction_findings_revision_; }
    // Object files of the content may read differently now: the next tick takes them in (Interactions::files_changed).
    void object_files_changed();
    // Clip events crossed since the last take, oldest first.
    std::vector<animation::AnimationEvent> take_events() { return std::exchange(heard_, {}); }

private:
    PlaySession(GameContent &, Options);
    void tick();
    // Who asked for the tick that is unfinished, and so what is owed after it.
    enum class Owed { Nothing, Update, Step };
    // Runs a tick through the runner; false when it stopped.
    bool run_tick(Owed asked);
    Result<void> after_step();
    // What drawing between the last two ticks goes by: until the next tick ends everything is drawn where it is.
    void forget_last_tick();
    // A tick's clock: stands still while the tick is stopped.
    std::chrono::steady_clock::time_point tick_clock() const { return std::chrono::steady_clock::now() - stopped_for_; }
    Owed owed_ = Owed::Nothing;
    std::chrono::steady_clock::time_point stopped_since_{};
    std::chrono::steady_clock::duration stopped_for_{0};
    // Poses the ragdolls from their bodies; tick() calls it after physics.
    void pose_ragdolls();
    // Plays what the game asked for: Walk is the Animator's clip, Idle a clip named "idle", Flinch one named "hit",
    // layered on top. A name that starts with the word wins over one that only has it.
    void play_cue(EntityId, gameplay::AnimationCue);
    // Fires the effect of the source's emitter, for the game or a script. Visual only.
    void fire_effect(const gameplay::EffectEvent &);
    renderer::Pose host_pose(EntityId) const;
    // ---- Animation graphs (Milestone 11, plan 2.3) ----
    // The entity's graph animator as scripts read it; nullopt while it has no animator (spawned since the last frame),
    // `broken` when it has one whose graph could not be used.
    std::optional<scripting::GraphView> graph_view(EntityId) const;
    // Carries out scripts' graph writes in the order made, after any still waiting for their animator; one that fails
    // is an issue. A write for an animator not bound yet waits (the last per parameter) for graph_write_wait_ticks.
    void apply_graph_requests(std::vector<scripting::GraphRequest>);
    // The character that feeds the entity's `from character.*` parameters: its own, or its nearest ancestor's.
    const gameplay::CharacterState *feeding_character(EntityId) const;
    // Sets each graph's `from character.*` parameters from the character on its entity or nearest ancestor that has
    // one, as the tick's movement left it. Just before the animation update, so the graph sees this tick's movement.
    void feed_graphs();

    GameContent &content_;
    Options options_;
    HordeDrawing horde_drawing_;
    // Destroyed in reverse: what holds references to the scene, bus and physics goes first (contract C-3).
    Scene scene_;
    commands::CommandBus bus_{scene_, 0}; // A run's edits are thrown away with it, so they keep no history.
    std::unique_ptr<physics::ScenePhysics> physics_;
    std::unique_ptr<gameplay::Game> game_;
    std::unique_ptr<scripting::ScriptWorld> scripts_;
    gameplay::InputFrame tick_input_; // The interactions', kept until a tick has seen it, as the game keeps its own.
    effects::ParticleSystem particles_{1}; // The same seed each run, so a run's particles repeat.
    animation::AnimationSystem animation_; // Ticks with the game, so what gameplay plays is in step with it.
    // Entities lying as ragdolls: their bodies are in the physics; this turns them back into a pose each tick.
    struct RagdollRun {
        std::uint64_t id = 0;
        std::vector<int> parents;                     // Of the model's joints.
        std::vector<animation::JointMatrix> base;     // The pose it fell from; joints without a body keep its local transforms.
        std::vector<std::array<double, 3>> scales;    // Each joint's world scale when it fell, which bodies do not carry.
        renderer::Pose pose;
        renderer::Pose previous;                      // Before the last tick, for drawing between (Milestone 11).
        mutable animation::PoseBlend drawn;
    };
    std::map<EntityId, RagdollRun> ragdolls_;
    std::vector<std::string> issues_;
    std::unique_ptr<gameplay::Interactions> interactions_;
    std::unique_ptr<InteractionFigures> figures_; // Draws what they do.
    std::unique_ptr<gameplay::InteractionChooser> chooser_;
    bool interact_taken_ = false, next_taken_ = false, put_down_taken_ = false; // The key was the chooser's when it went down.
    void start_interactions();
    // Interactions' findings to issues(); `grips`: also the hands that do not get to what they grip.
    void note_interaction_findings(bool grips);
    std::vector<gameplay::InteractionProblem> interaction_findings_, grip_findings_, interaction_events_;
    std::uint64_t interaction_findings_revision_ = 0;
    bool files_changed_ = false;
    std::vector<std::string> warnings_;
    void warn(std::string warning);
    // Ticks' end: says once a run that the horde was full or clip events were dropped.
    void check_limits();
    bool horde_full_warned_ = false, events_dropped_warned_ = false, slow_warned_ = false;
    int slow_updates_in_row_ = 0;
    std::chrono::nanoseconds slow_time_in_row_{0};
    std::vector<animation::AnimationEvent> heard_;
    // Scripts' graph writes made before a frame bound their animator (Milestone 11), carried out once one has, with the
    // tick each began to wait; entities whose writes were dropped for waiting too long, reported once.
    struct WaitingGraphWrite {
        scripting::GraphRequest request;
        std::uint64_t since = 0;
    };
    std::vector<WaitingGraphWrite> waiting_graph_requests_;
    std::set<EntityId> unbound_graph_reported_;
    std::string physics_error_;
    std::optional<std::string> scene_request_;
    bool paused_ = false;
    std::uint64_t ticks_ = 0;
    std::chrono::nanoseconds accumulated_{0};
    // Render interpolation: entities' locals around the last tick, and the debris' poses before it. Poses are drawn
    // between ticks once a tick has ended since the run started or resumed (Milestone 11).
    TransformHistory history_;
    std::map<std::uint64_t, physics::Pose> debris_before_;
    bool poses_between_ = false;
    // The alpha poses are drawn at: interpolation_alpha(), or 1 before a tick has ended since the run started or resumed.
    double pose_alpha() const { return poses_between_ ? interpolation_alpha() : 1.0; }
};

} // namespace engine::runtime
