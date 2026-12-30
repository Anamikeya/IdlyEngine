#pragma once
// The standalone player's game (Milestone 7, D6) without its window: the packaged files, the screens a person moves
// between, and the run behind them. The player draws what this says and passes on what the person does; player_tests
// drive it the same way, with no window.
//
//   Start ── Play ──> Playing ── Esc, or the window lost ──> Paused ── Resume, Esc ──> Playing
//     │                  │                                     ├── Restart ──> Playing, a fresh run
//     │                  └── won or lost ──> Ended             ├── Start screen ──> Start
//     │                                        ├── Play again ─┘   (a fresh run waits behind it)
//     │                                        └── Start screen
//     └── Settings ──> Settings ── Back, Esc ──> where it came from
//   Quit, from Start, Paused or Ended, ends the program.
//
// Behind the start screen, a run waits at its first tick, so the scene shows and Play starts it exactly as a fresh one.
// A scene a script loads (engine.game.load_scene, Milestone 7 D7) is read from the game's files and goes on in place of
// the run after the tick that asked; Restart starts the scene being played again, and the start screen the start scene.
//
// What a scene needs is loaded at once, or a part at a time behind a loading screen (Loading, Milestone 14 slice 6c). The
// game is the same either way: no tick runs until all of it is there, and the time loading took is not played.
#include <engine/assets/content_source.h>
#include <engine/core/Result.hpp>
#include <engine/gameplay/input.h>
#include <engine/renderer/DesktopRenderer.hpp> // TextureFormats only: no Filament here.
#include <engine/renderer/RenderSnapshot.hpp>
#include <engine/runtime/frame_parts.h>
#include <engine/runtime/frame_timing.h>
#include <engine/runtime/content_loading.h>
#include <engine/runtime/game_content.h>
#include <engine/runtime/play_session.h>
#include <engine/runtime/project_settings.h>
#include <engine/runtime/scene_view.h>
#include <engine/scene/Scene.hpp>
#include <engine/scripting/script_runtime.h>
#include <engine/scripting/script_types.h>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::player {

// A packaged game's files: Game.project, its scenes and Assets/..., from its pack, or from a project folder while
// developing.
struct GameFiles {
    std::shared_ptr<const assets::ContentSource> root;   // Game.project and the scenes.
    std::shared_ptr<const assets::ContentSource> assets; // What the game's content opens: the root's Assets folder.
    runtime::ProjectSettings settings;
    std::string where; // The pack's file or the folder, for messages.
};
// The pack, with its Game.project. A missing or damaged pack is refused with what to do about it.
Result<GameFiles> open_game_pack(const std::filesystem::path &pack);
// A project folder, as the editor has it: <project>/Game.project, the scenes, and <project>/Assets.
Result<GameFiles> open_game_folder(const std::filesystem::path &project);
// A scene among the game's files, as Game.project names it.
Result<SceneSnapshot> read_game_scene(const assets::ContentSource &root, std::string_view path);

// Why this graphics chip cannot draw the textures the game was packed with, and what to do about it; empty when it can, or
// when none is compressed. A pack is for phones (ASTC) or for PCs (BC), so its smallest texture is looked at for all.
std::string textures_problem(const GameFiles &, const renderer::TextureFormats &);

class ProofKeys; // interaction_proof.h

enum class Screen { Start, Playing, Paused, Ended, Settings };
std::string_view to_string(Screen);
enum class Choice { Play, Settings, Quit, Resume, Restart, StartScreen, Back };
std::string_view to_string(Choice);

// What the scripts of a run cost, for the perf log (write_script_costs).
struct ScriptCostsOfRun {
    std::string scene;
    scripting::ScriptCosts costs;
    scripting::RuntimeLimits limits;
    std::size_t memory = 0;
};

// How a scene's assets are loaded. AtOnce: in the call that starts it, as headless runs and tests do. InSteps: update() loads
// for about load_step at a time, and the host draws between, a loading screen once loading_screen() says so.
enum class Loading { AtOnce, InSteps };
inline constexpr std::chrono::milliseconds load_step{30};
// A scene change shorter than this shows the last picture and no loading screen, which would only flash.
inline constexpr std::chrono::milliseconds loading_screen_after{250};

// How loading a scene in steps went, for the logs.
struct LoadReport {
    std::string scene;
    bool failed = false;    // It could not start: the game went on in the scene it had, or load_failure() says why it has none.
    std::size_t assets = 0; // What there was to load, what is made of it counted too.
    std::size_t steps = 0;  // Updates it took: 1, and nothing was drawn between.
    std::chrono::nanoseconds took{0}, start{0}, longest_step{0}; // `start`: starting the run, its physics, game and scripts.
    std::string longest_doing;                                     // What the longest step did: "reading, then starting the run", "to the GPU from 12 %".
    runtime::ContentLoading::Slowest slowest;                      // The one asset that took longest.
};
// "Loaded main.scene in 1520 ms: 1234 assets in 45 steps, the longest 48 ms (reading); longest asset 21 ms, model a.glb; the run started in 6 ms".
// One that failed: "Could not start two.scene, loaded in 40 ms: 12 assets in ...", without the last part. Why is said elsewhere.
std::string load_text(const LoadReport &);

class PlayerGame {
public:
    // Opens the game's content and its start scene, and shows the start screen with a run waiting behind it.
    // `record_scripts`: every run records what its scripts cost (Milestone 13), for the perf log.
    // `keys`: what a person's keys use, for every run (the interaction proof).
    // `how`: InSteps returns before anything is loaded; run() is then an empty scene's until loading() ends, and what stops the
    // start scene from starting is load_failure() rather than this call's error.
    static Result<std::unique_ptr<PlayerGame>> open(GameFiles, bool record_scripts = false, std::shared_ptr<ProofKeys> keys = {}, Loading how = Loading::AtOnce);
    ~PlayerGame();
    PlayerGame(const PlayerGame &) = delete;
    PlayerGame &operator=(const PlayerGame &) = delete;

    const GameFiles &files() const { return files_; }
    const runtime::ProjectSettings &settings() const { return files_.settings; }
    // The game's input (Milestone 10): Game.project's actions and axes, or the default ones when it names none. The
    // host's InputMap and the scripts' engine.input both use these.
    const std::shared_ptr<const gameplay::InputBindings> &input_bindings() const { return input_; }
    // The phone's touch controls (Milestone 11): Game.project's touch lines, or the layout made from the bindings.
    const std::shared_ptr<const gameplay::TouchLayout> &touch_layout() const { return touch_; }
    Screen screen() const { return screen_; }
    // Where Back goes from Settings.
    Screen settings_return() const { return settings_return_; }
    // The choices the current screen offers, in the order it shows them.
    std::vector<Choice> choices() const;
    // A choice on the current screen. InvalidState for one it does not offer; nothing changes then.
    Result<void> choose(Choice);
    // A timed run's Play (Milestone 12, slice 0): the start scene starts anew and plays at once. Play itself only resumes
    // the run behind the start screen, whose first frames are long drawn, so the start of Play could not be timed there.
    Result<void> play_afresh();
    // Esc: pauses a game being played, resumes a paused one, and goes back from Settings.
    void escape();
    // The window lost its focus: a game being played pauses.
    void focus_lost();
    // ---- Loading in steps ----
    // A scene is being loaded: update() does a part of it, no tick runs, and no choice is offered. What frame() gives is still
    // the scene before, if any; a host that draws a loading screen does not ask for it.
    bool loading() const { return load_ != nullptr; }
    // How far, 0 to 1; never less than it was during the same load.
    double loading_fraction() const;
    // Whether to draw the loading screen now: from the first moment when there is no picture yet, else after loading_screen_after.
    bool loading_screen() const;
    // What puts a frame's assets on the GPU, a part at a time: how far it is, 1 when done (DesktopRenderer::prepare). Loading then
    // goes on until the scene can be drawn at once. None: it ends with the assets in main memory.
    using Preparer = std::function<double(const renderer::Frame &, const renderer::ResourceRegistry &, std::chrono::nanoseconds budget)>;
    void set_preparer(Preparer preparer) { preparer_ = std::move(preparer); }
    // A new renderer has nothing on the GPU: the scene being played is put there again, in steps, with a loading screen at once.
    void prepare_again();
    // Why the start scene could not start, after loading it in steps; empty while it may. Nothing can be played then.
    const std::string &load_failure() const { return load_failure_; }
    // The loads that ended, failed ones too, since the last call.
    std::vector<LoadReport> take_load_reports() { return std::exchange(load_reports_, {}); }
    // The game holds the mouse while it is being played.
    bool wants_mouse() const { return screen_ == Screen::Playing; }
    bool quit() const { return quit_; }

    // Each frame: the actions to pass on while playing, then the run advances. Moves to Ended when the game is won or
    // lost.
    void set_input(const gameplay::InputFrame &);
    void update(std::chrono::nanoseconds elapsed);
    // The frame to draw: through the scene's primary camera, or from above its origin when it has none.
    Result<renderer::Frame> frame(double aspect);
    // Where the time of the frames built since the last reset went (Milestone 12, slice 0), for the perf log.
    const runtime::FrameTiming &frame_timing() const { return frame_timing_; }
    void reset_frame_timing() { frame_timing_ = {}; }
    // How long the latest run took to start: its scene copied, physics built, game, scripts and animators set up.
    std::chrono::nanoseconds run_start_time() const { return run_start_time_; }
    // What the device affords over what each scene asks for: a phone draws no ambient occlusion or bloom, and simpler
    // shadows. Only the view's switches and limits are used; `shown`, `outline` and `debris` are the game's own.
    void set_view_limits(const runtime::ScenePartsOptions &limits) { limits_ = limits; }
    // Whether what the player can use is outlined (Milestone 14, slice 2d), in the colour of the project's `highlight`, which the
    // host gives its renderer. Off for a phone.
    void set_highlight(bool on) { highlight_ = on; }
    // Where a point of the world is in the picture frame(aspect) would draw now: 0 to 1 across and down. Empty behind the camera.
    std::optional<std::array<double, 2>> on_screen(physics::Vec3 point, double aspect) const;
    // Render interpolation (Milestone 10): frames draw between the last two ticks (on by default). The headless runner
    // turns it off, so a frame shows the tick it follows.
    void set_interpolation(bool on) { interpolate_ = on; }
    bool interpolation() const { return interpolate_; }

    runtime::PlaySession &run() { return *run_; }
    const runtime::PlaySession &run() const { return *run_; }
    gameplay::Game *game() const { return run_->game(); }
    // Null but in the interaction proof.
    const ProofKeys *keys() const { return keys_.get(); }
    runtime::GameContent &content() { return content_; }
    renderer::ResourceRegistry &resources() const { return content_.resources(); }
    const runtime::SimulationTiming &timing() const { return timing_; }
    // Runs started, the waiting one included; a scene load goes on in the same run.
    std::uint64_t runs() const { return runs_; }
    // The scene being played, as Game.project names it.
    const std::string &scene_name() const { return playing_name_; }
    // Script errors since the program started.
    std::uint64_t script_errors() const { return script_errors_; }
    // What scripts cost in the run and scene that ran last (Milestone 13): this one, or while it has not run yet, as behind
    // the start screen, the one before. Nothing when that had no script; not recorded unless open() was asked to.
    std::optional<ScriptCostsOfRun> script_costs() const;
    // The newest script errors (at most 64), for the game log's script_error= lines.
    const std::vector<scripting::ScriptError> &recent_script_errors() const { return recent_script_errors_; }
    // What went wrong since the last call, for the log: script errors and output, the game's and the content's problems,
    // and physics failures. Each problem of the content or the game is said once while it lasts.
    std::vector<std::string> take_messages();
    // The scenes scripts asked for since the last call that could not be read or started, each with why: the game went on in
    // the one it had. Among take_messages() too.
    std::vector<std::string> take_refused_scenes() { return std::exchange(refused_scenes_, {}); }
    // What the scripts print is in take_messages() up to so many lines, then this message once and no more of it.
    static constexpr std::size_t max_output_lines = 2000;
    static constexpr std::string_view output_cut = "Script output: more lines are not logged";
    // What the last frame() could not use from the content, sorted; take_messages says each only when it first comes.
    const std::set<std::string> &content_problems() const { return current_; }

private:
    explicit PlayerGame(GameFiles);
    // A fresh run of the start scene, or of the scene being played.
    Result<void> new_run(bool waiting, bool from_start);
    // The scene a script asked for, read and started in place of the run; the run goes on where it is if it cannot be.
    void load_scene(const std::string &name);
    // The second half of it, once the scene is read (and in steps, its assets loaded).
    void go_on_in(const std::string &name, SceneSnapshot scene);
    void refuse_scene(std::string why);
    // Loading in steps. What follows once a scene's assets are there: a run waiting at the start screen, one that plays, the
    // run going on in it, or nothing but putting it on the GPU.
    enum class Then { Wait, Play, GoOn, Draw };
    struct Load {
        Then then = Then::Wait;
        std::string name;
        SceneSnapshot scene;
        std::unique_ptr<runtime::ContentLoading> content;
        bool started = false;            // The run is the new scene's.
        bool pause = false;              // The window was lost meanwhile.
        bool blank = false;              // There is no picture to leave on the screen.
        std::optional<renderer::Frame> picture; // What the preparer is given.
        double prepared = 0, shown = 0;
        std::chrono::steady_clock::time_point began;
        LoadReport report;
    };
    void begin_load(Then, std::string name, SceneSnapshot);
    // About load_step of it. The error is that of a run that could not start, which ended the loading.
    Result<void> step_load();
    // Keeps what the run's scripts cost, before another run or scene takes its place.
    void keep_script_costs();
    void collect();

    GameFiles files_;
    std::shared_ptr<const gameplay::InputBindings> input_;
    std::shared_ptr<const gameplay::TouchLayout> touch_;
    runtime::GameContent content_;
    SceneSnapshot start_, playing_;
    std::string playing_name_;
    runtime::SimulationTiming timing_;
    runtime::FrameTiming frame_timing_;
    std::chrono::nanoseconds run_start_time_{0};
    std::unique_ptr<runtime::PlaySession> run_;
    Screen screen_ = Screen::Start, settings_return_ = Screen::Start;
    bool quit_ = false;
    bool interpolate_ = true, highlight_ = true;
    bool record_scripts_ = false;
    std::shared_ptr<ProofKeys> keys_;
    bool script_costs_kept_ = false; // A run was played before this one: with no script, it had none.
    std::optional<ScriptCostsOfRun> kept_script_costs_;
    std::uint64_t runs_ = 0, sessions_ = 0, frames_ = 0, script_errors_ = 0;
    runtime::ScenePartsOptions limits_;
    std::vector<std::string> messages_, refused_scenes_;
    Loading how_ = Loading::AtOnce;
    std::unique_ptr<Load> load_;
    bool nothing_yet_ = false;  // The run is the empty one that stands in until the first scene is loaded.
    bool just_loaded_ = false;  // The next update's time was spent loading.
    Preparer preparer_;
    std::string load_failure_;
    std::vector<LoadReport> load_reports_;
    std::vector<scripting::ScriptError> recent_script_errors_;
    std::set<std::string> reported_; // Problems already said, said again only after they have gone.
    std::set<std::string> current_;
    // What binding animators' graphs found, kept while each bind stands.
    runtime::GraphIssues graph_issues_;
    std::string physics_error_;
    std::size_t issues_seen_ = 0, output_lines_ = 0;
    // The run's physics issues as last read (at most max_physics_problems of them), the revision they were read at
    // (none: read them again) and how many there were.
    std::vector<physics::EntityIssue> physics_issues_;
    std::optional<std::uint64_t> physics_issues_revision_;
    std::size_t physics_issues_total_ = 0;
};

} // namespace engine::player
