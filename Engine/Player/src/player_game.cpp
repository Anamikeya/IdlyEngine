#include <engine/player/interaction_proof.h>
#include <engine/player/player_game.h>
#include <engine/player/user_settings.h>
#include <engine/assets/block_texture.h>
#include <engine/assets/content_pack.h>
#include <engine/runtime/frame_parts.h>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <sstream>
#include <utility>

namespace engine::player {
namespace fs = std::filesystem;
namespace {
// A scene as long as read_scene takes, and no longer.
constexpr std::uint64_t max_settings_bytes = 1 << 20, max_scene_bytes = max_scene_file_bytes;
// Entities without a body named one by one in the content problems; the rest are counted.
constexpr std::size_t max_physics_problems = 32;

Result<runtime::ProjectSettings> settings_in(const assets::ContentSource &root) {
    const auto bytes = root.read(runtime::project_file_name, max_settings_bytes);
    if (!bytes) {
        if (bytes.error().code == ErrorCode::NotFound)
            return fail(ErrorCode::NotFound, root.where() + " has no " + std::string(runtime::project_file_name) + ", so the game does not know how to start. Package the game again.");
        return fail(bytes.error().code, std::string(runtime::project_file_name) + " in " + root.where() + " cannot be read: " + bytes.error().message);
    }
    auto settings = runtime::parse_project_settings(std::string(bytes.value().begin(), bytes.value().end()));
    if (!settings) return fail(settings.error().code, std::string(runtime::project_file_name) + " in " + root.where() + " is not valid: " + settings.error().message);
    return settings.value();
}
std::string error_text(const scripting::ScriptError &e) {
    std::string text = e.script.empty() ? std::string("a script") : e.script;
    if (e.line > 0) text += ":" + std::to_string(e.line);
    text += ": " + e.message;
    if (!e.callback.empty()) text += " (in " + e.callback + (e.entity ? ", entity " + std::to_string(e.entity) : std::string()) + ")";
    return text;
}
} // namespace

Result<GameFiles> open_game_pack(const fs::path &pack) {
    const auto name = path_text(pack.filename());
    std::error_code ec;
    if (!fs::is_regular_file(pack, ec))
        return fail(ErrorCode::NotFound, "The game's content, " + name + ", is not in the game's folder (" + path_text(pack.parent_path()) +
                                             "). Keep it beside the game's .exe: copy the whole folder the game came in.");
    auto opened = assets::ContentPack::open(pack);
    if (!opened)
        return fail(ErrorCode::InvalidState, "The game's content, " + name + ", is damaged and cannot be used (" + opened.error().message +
                                                 "). Copy the game's folder again, or package the game again.");
    GameFiles files;
    files.root = opened.value();
    files.where = path_text(pack);
    auto settings = settings_in(*files.root);
    if (!settings) return settings.error();
    files.settings = std::move(settings.value());
    files.assets = assets::sub_content(files.root, std::string(runtime::project_assets_folder));
    return files;
}

std::string textures_problem(const GameFiles &files, const renderer::TextureFormats &takes) {
    if (files.root->writable()) return {}; // A project folder: nothing is compressed before it is packed.
    const auto all = files.root->list();
    if (!all) return {};
    const assets::ContentSource::File *smallest = nullptr;
    for (const auto &file : all.value())
        if (file.path.starts_with("Textures/") && file.path.ends_with(".btex") && (!smallest || file.size < smallest->size)) smallest = &file;
    if (!smallest) return {};
    const auto bytes = files.root->read(smallest->path, smallest->size);
    const auto texture = bytes ? assets::parse_block_texture(bytes.value()) : Result<assets::BlockTexture>(bytes.error());
    if (!texture) return {}; // One damaged file: the renderer says so when it comes to it.
    const bool phone = assets::is_astc(texture.value().format);
    if (phone ? takes.astc : takes.bc1_bc3 && takes.bc5) return {};
    return std::string("This game was packaged for ") + (phone ? "phones" : "PCs") + ": its textures are compressed as " + (phone ? "ASTC" : "BC") +
           ", which this graphics chip cannot draw. Package it again with --textures " + (phone ? "bc for a PC" : "astc for a phone") + ", or with --textures none.";
}

Result<GameFiles> open_game_folder(const fs::path &project) {
    auto root = assets::folder_content(project);
    if (!root) return fail(root.error().code, "The project " + path_text(project) + " cannot be opened: " + root.error().message);
    GameFiles files;
    files.root = root.value();
    files.where = path_text(project);
    auto settings = settings_in(*files.root);
    if (!settings) return settings.error();
    files.settings = std::move(settings.value());
    std::error_code ec;
    const auto asset_folder = project / std::string(runtime::project_assets_folder);
    if (fs::is_directory(asset_folder, ec)) {
        auto assets = assets::folder_content(asset_folder);
        if (!assets) return fail(assets.error().code, "The project's assets cannot be opened: " + assets.error().message);
        files.assets = assets.value();
    }
    return files;
}

Result<SceneSnapshot> read_game_scene(const assets::ContentSource &root, std::string_view path) {
    const auto bytes = root.read(path, max_scene_bytes);
    // A folder's and a pack's reads refuse only a file over the limit as an invalid argument: said as read_scene says it.
    if (!bytes && bytes.error().code == ErrorCode::InvalidArgument)
        return fail(ErrorCode::InvalidArgument, "The scene " + std::string(path) + " is over " + std::to_string(max_scene_file_bytes >> 20) +
                                                    " MiB, the most a scene file can have; it was not read");
    if (!bytes) return fail(bytes.error().code, "The scene " + std::string(path) + " cannot be read from " + root.where() + ": " + bytes.error().message);
    std::istringstream text(std::string(bytes.value().begin(), bytes.value().end()));
    auto scene = read_scene(text);
    if (!scene) return fail(scene.error().code, "The scene " + std::string(path) + " is not valid: " + scene.error().message);
    return scene;
}

std::string_view to_string(Screen screen) {
    switch (screen) {
    case Screen::Start: return "start";
    case Screen::Playing: return "playing";
    case Screen::Paused: return "paused";
    case Screen::Ended: return "ended";
    case Screen::Settings: return "settings";
    }
    return "unknown";
}
std::string_view to_string(Choice choice) {
    switch (choice) {
    case Choice::Play: return "Play";
    case Choice::Settings: return "Settings";
    case Choice::Quit: return "Quit";
    case Choice::Resume: return "Resume";
    case Choice::Restart: return "Restart";
    case Choice::StartScreen: return "Start screen";
    case Choice::Back: return "Back";
    }
    return "unknown";
}

PlayerGame::PlayerGame(GameFiles files)
    : files_(std::move(files)), input_(gameplay::effective_bindings(files_.settings.input)),
      touch_(std::make_shared<const gameplay::TouchLayout>(gameplay::effective_touch_layout(files_.settings.touch, files_.settings.input))) {}
PlayerGame::~PlayerGame() = default;

std::string load_text(const LoadReport &r) {
    const auto ms = [](std::chrono::nanoseconds t) { return std::to_string(std::llround(std::chrono::duration<double, std::milli>(t).count())) + " ms"; };
    std::string text = (r.failed ? "Could not start " + r.scene + ", loaded in " : "Loaded " + r.scene + " in ") + ms(r.took) + ": " + std::to_string(r.assets) + " assets in " + std::to_string(r.steps) + (r.steps == 1 ? " step" : " steps, the longest ") +
                       (r.steps == 1 ? std::string() : ms(r.longest_step) + " (" + r.longest_doing + ")");
    if (!r.slowest.what.empty()) text += "; longest asset " + ms(r.slowest.took) + ", " + r.slowest.what;
    if (r.start.count() && !r.failed) text += "; the run started in " + ms(r.start);
    return text;
}

Result<std::unique_ptr<PlayerGame>> PlayerGame::open(GameFiles files, bool record_scripts, std::shared_ptr<ProofKeys> keys, Loading how) {
    std::unique_ptr<PlayerGame> game(new PlayerGame(std::move(files)));
    game->how_ = how;
    game->record_scripts_ = record_scripts;
    game->keys_ = std::move(keys);
    if (game->files_.assets)
        if (auto opened = game->content_.open(game->files_.assets); !opened)
            return fail(opened.error().code, "The game's assets in " + game->files_.where + " cannot be opened: " + opened.error().message);
    auto scene = read_game_scene(*game->files_.root, game->files_.settings.start_scene);
    if (!scene) return scene.error();
    game->start_ = std::move(scene.value());
    if (how == Loading::InSteps) {
        auto empty = runtime::PlaySession::start(SceneSnapshot{}, game->content_, {});
        if (!empty) return empty.error();
        game->run_ = std::move(empty.value());
        game->run_->pause();
        game->nothing_yet_ = true;
        game->playing_name_ = game->files_.settings.start_scene;
        game->begin_load(Then::Wait, game->files_.settings.start_scene, game->start_);
        return game;
    }
    if (auto started = game->new_run(true, true); !started) return started.error();
    return game;
}

std::optional<ScriptCostsOfRun> PlayerGame::script_costs() const {
    if (!run_->ticks() && script_costs_kept_) return kept_script_costs_;
    const auto *scripts = run_->scripts();
    if (!scripts) return std::nullopt;
    const auto &runtime = scripts->runtime();
    return ScriptCostsOfRun{run_->scene_name(), runtime.costs(), runtime.limits(), runtime.memory_used()};
}

void PlayerGame::keep_script_costs() {
    if (!record_scripts_) return;
    kept_script_costs_ = script_costs(); // One that has not run keeps those kept before it.
    script_costs_kept_ = true;
}

Result<void> PlayerGame::new_run(bool waiting, bool from_start) {
    const auto began = std::chrono::steady_clock::now();
    // Copies, as the run that started from them is about to go.
    const SceneSnapshot scene = from_start ? start_ : playing_;
    const std::string name = from_start ? files_.settings.start_scene : playing_name_;
    runtime::PlaySession::Options options;
    options.timing = &timing_;
    options.scene = name;
    options.input = input_;
    options.record_scripts = record_scripts_;
    if (keys_) {
        keys_->begin_afresh();
        options.before_interactions = [keys = keys_](runtime::PlaySession &run, const gameplay::InputFrame &input) { keys->tick(run, input); };
    }
    auto started = runtime::PlaySession::start(scene, content_, options);
    if (!started) return fail(started.error().code, "The scene " + name + " cannot start: " + started.error().message);
    content_.release_clip_keys();
    if (run_ && !std::exchange(nothing_yet_, false)) {
        run_->stop_scripts();
        collect();
        keep_script_costs();
    }
    // The old run goes when this returns, so freeing it is not counted as starting the new one.
    const auto before = std::exchange(run_, std::move(started.value()));
    physics_issues_revision_.reset();
    graph_issues_.clear(); // A new run's animation system binds afresh.
    playing_ = scene;
    playing_name_ = name;
    ++runs_;
    ++sessions_;
    issues_seen_ = 0;
    physics_error_.clear();
    if (auto *g = run_->game())
        for (const auto &issue : g->setup_issues()) messages_.push_back("Game: " + issue);
    if (waiting) run_->pause();
    else if (auto *g = run_->game()) g->start();
    collect();
    run_start_time_ = std::chrono::steady_clock::now() - began;
    return {};
}

Result<void> PlayerGame::play_afresh() {
    if (auto started = new_run(false, true); !started) return started;
    screen_ = Screen::Playing;
    return {};
}

void PlayerGame::refuse_scene(std::string why) {
    refused_scenes_.push_back(why);
    run_->report_issue(std::move(why));
}

void PlayerGame::load_scene(const std::string &name) {
    auto scene = read_game_scene(*files_.root, name);
    if (!scene) {
        refuse_scene("load_scene(\"" + name + "\"): " + scene.error().message +
               ". A scene a script names only by a variable must be in Game.project's package_scene list. The game goes on in this one");
        return;
    }
    if (how_ == Loading::AtOnce) {
        go_on_in(name, std::move(scene.value()));
        return;
    }
    // What is loaded already, or is little, is there within this update, and nobody sees a difference.
    begin_load(Then::GoOn, name, std::move(scene.value()));
    (void)step_load();
}

void PlayerGame::go_on_in(const std::string &name, SceneSnapshot scene) {
    // The new run first: should it not start, the old one goes on untouched. Then on_stop for the old one's scripts.
    SceneSnapshot begins = scene;
    if (keys_) keys_->carry_into(begins); // As the other view left it. Restart begins with the scene itself.
    auto next = runtime::PlaySession::load(*run_, begins, name);
    if (!next) {
        refuse_scene("load_scene(\"" + name + "\"): the scene cannot start: " + next.error().message + "; the game goes on in this one");
        return;
    }
    content_.release_clip_keys();
    run_->stop_scripts();
    collect();
    keep_script_costs();
    run_ = std::move(next.value());
    physics_issues_revision_.reset();
    graph_issues_.clear();
    playing_ = std::move(scene);
    playing_name_ = name;
    ++sessions_;
    issues_seen_ = 0;
    physics_error_.clear();
    messages_.push_back("Scene: " + name + " loaded");
    if (keys_) keys_->take_seat(*run_);
    if (auto *g = run_->game())
        for (const auto &issue : g->setup_issues()) messages_.push_back("Game: " + issue);
}

void PlayerGame::begin_load(Then then, std::string name, SceneSnapshot scene) {
    load_ = std::make_unique<Load>();
    load_->then = then;
    load_->report.scene = name;
    load_->name = std::move(name);
    load_->scene = std::move(scene);
    load_->content = std::make_unique<runtime::ContentLoading>(content_, load_->scene);
    load_->blank = nothing_yet_;
    load_->began = std::chrono::steady_clock::now();
}

void PlayerGame::prepare_again() {
    if (load_) { // Whatever was on the GPU is gone with the renderer that had it.
        load_->picture.reset();
        load_->prepared = 0;
        load_->blank = true;
        return;
    }
    if (how_ == Loading::AtOnce || !preparer_) return;
    begin_load(Then::Draw, playing_name_, {});
    load_->started = load_->blank = true;
}

double PlayerGame::loading_fraction() const { return load_ ? load_->shown : 1; }
bool PlayerGame::loading_screen() const { return load_ && (load_->blank || std::chrono::steady_clock::now() - load_->began >= loading_screen_after); }

Result<void> PlayerGame::step_load() {
    using clock = std::chrono::steady_clock;
    // The bar's share of reading the assets; the rest is putting them on the GPU, when there is one.
    const double read_share = load_->then == Then::Draw ? 0 : preparer_ ? 0.6 : 1;
    const auto from = clock::now();
    auto &load = *load_;
    ++load.report.steps;
    // With nothing on the screen the loading screen comes first: one large asset would otherwise be read before anything shows.
    if (load.blank && load.report.steps == 1) return {};
    Result<void> result;
    bool ended = false;
    std::string doing;
    const auto does = [&doing](const std::string &what) { if (!doing.ends_with(what)) doing += (doing.empty() ? "" : ", then ") + what; };
    for (bool first = true; first || clock::now() - from < load_step; first = false) {
        const auto left = std::max(std::chrono::nanoseconds(0), std::chrono::nanoseconds(load_step) - (clock::now() - from));
        if (!load.content->done()) {
            does("reading");
            load.content->step(left);
            continue;
        }
        if (!load.started) {
            does("starting the run");
            const auto starting = clock::now();
            const auto sessions = sessions_;
            if (load.then == Then::GoOn) go_on_in(load.name, std::move(load.scene));
            else if (auto started = new_run(load.then == Then::Wait, load.then == Then::Wait); !started) {
                result = started.error();
                if (nothing_yet_) load_failure_ = started.error().message;
            } else screen_ = load.then == Then::Wait ? Screen::Start : Screen::Playing;
            load.report.start = clock::now() - starting;
            load.started = true;
            if (load.pause) focus_lost(); // Going on in another scene, the old run was paused, and the new one took that over.
            if (sessions == sessions_) { // It could not start: the game goes on in the scene it has, whose assets are all there.
                ended = load.report.failed = true;
                break;
            }
            continue;
        }
        if (preparer_ && load.prepared < 1) {
            if (!load.picture) {
                does("the first frame");
                auto picture = frame(16.0 / 9); // For what it draws with; from where it is seen does not matter.
                if (!picture) load.prepared = 1; // The host's own frame says why.
                else load.picture = std::move(picture.value());
                continue;
            }
            does("to the GPU from " + std::to_string(int(load.prepared * 100)) + " %");
            const auto called = clock::now();
            load.prepared = std::clamp(preparer_(*load.picture, content_.resources(), left), 0.0, 1.0);
            // Shaders compile beside the frames: nothing to do here but to draw meanwhile.
            if (load.prepared < 1 && clock::now() - called < left / 2) break;
            continue;
        }
        ended = true;
        break;
    }
    const double fraction = read_share * load.content->fraction() + (1 - read_share) * load.prepared;
    load.shown = std::max(load.shown, ended ? 1 : fraction);
    if (const std::chrono::nanoseconds took = clock::now() - from; took > load.report.longest_step) {
        load.report.longest_step = took;
        load.report.longest_doing = std::move(doing);
    }
    if (!ended) return result;
    load.report.took = clock::now() - load.began;
    load.report.assets = load.content->size();
    load.report.slowest = load.content->slowest();
    load_reports_.push_back(std::move(load.report));
    just_loaded_ = load_reports_.back().steps > 1;
    load_.reset();
    return result;
}

std::vector<Choice> PlayerGame::choices() const {
    if (load_ || !load_failure_.empty()) return {};
    switch (screen_) {
    case Screen::Start: return {Choice::Play, Choice::Settings, Choice::Quit};
    case Screen::Playing: return {};
    case Screen::Paused: return {Choice::Resume, Choice::Restart, Choice::Settings, Choice::StartScreen, Choice::Quit};
    case Screen::Ended: return {Choice::Restart, Choice::StartScreen, Choice::Quit};
    case Screen::Settings: return {Choice::Back};
    }
    return {};
}

Result<void> PlayerGame::choose(Choice choice) {
    if (load_ && choice == Choice::Quit) load_.reset(); // The window was closed: nobody waits for the rest.
    else if (const auto offered = choices(); std::ranges::find(offered, choice) == offered.end())
        return fail(ErrorCode::InvalidState, std::string(to_string(choice)) + " is not on the " + std::string(to_string(screen_)) + " screen");
    switch (choice) {
    case Choice::Play:
        run_->resume();
        if (auto *g = run_->game()) g->start();
        screen_ = Screen::Playing;
        break;
    case Choice::Settings:
        settings_return_ = screen_;
        screen_ = Screen::Settings;
        break;
    case Choice::Quit:
        run_->stop_scripts();
        collect();
        quit_ = true;
        break;
    case Choice::Resume:
        run_->resume();
        screen_ = Screen::Playing;
        break;
    case Choice::Restart:
        if (how_ == Loading::InSteps) { // Mostly all there still, and then done with within this call.
            begin_load(Then::Play, playing_name_, playing_);
            return step_load();
        }
        if (auto started = new_run(false, false); !started) return started;
        screen_ = Screen::Playing;
        break;
    case Choice::StartScreen:
        if (how_ == Loading::InSteps) {
            begin_load(Then::Wait, files_.settings.start_scene, start_);
            return step_load();
        }
        if (auto started = new_run(true, true); !started) return started;
        screen_ = Screen::Start;
        break;
    case Choice::Back:
        screen_ = settings_return_;
        break;
    }
    return {};
}

void PlayerGame::escape() {
    if (load_) return;
    if (screen_ == Screen::Playing) focus_lost();
    else if (screen_ == Screen::Paused) (void)choose(Choice::Resume);
    else if (screen_ == Screen::Settings) (void)choose(Choice::Back);
}

void PlayerGame::focus_lost() {
    if (load_ && !load_->started) load_->pause = true;
    if (screen_ != Screen::Playing) return;
    run_->set_input({}); // What was held would stay held, and the player walk on by itself.
    run_->pause();
    screen_ = Screen::Paused;
}

void PlayerGame::set_input(const gameplay::InputFrame &input) {
    if (screen_ == Screen::Playing && !load_) run_->set_input(input);
}

void PlayerGame::update(std::chrono::nanoseconds elapsed) {
    if (load_) {
        if (const auto stepped = step_load(); !stepped) messages_.push_back("Game: " + stepped.error().message);
        collect();
        return;
    }
    if (std::exchange(just_loaded_, false)) elapsed = {};
    run_->update(elapsed);
    if (auto asked = run_->take_scene_request()) load_scene(*asked);
    collect();
    if (screen_ == Screen::Playing)
        if (const auto *g = run_->game(); g && (g->phase() == gameplay::GamePhase::Won || g->phase() == gameplay::GamePhase::Lost)) {
            run_->set_input({});
            screen_ = Screen::Ended;
        }
}

std::optional<std::array<double, 2>> PlayerGame::on_screen(physics::Vec3 point, double aspect) const {
    const auto &scene = run_->scene();
    EntityId camera = 0; // The one frame() looks through.
    double fov = 0;
    for (const EntityId id : scene.with<CameraComponent>())
        if (const auto *c = scene.view(id)->get<CameraComponent>(); c->primary && (!camera || id < camera)) {
            camera = id;
            fov = c->vertical_fov_degrees;
        }
    if (!camera) return std::nullopt;
    const auto drawn = interpolate_ ? run_->drawn_world(camera) : std::nullopt;
    const auto eye = drawn ? drawn : scene.world_transform(camera);
    if (!eye) return std::nullopt;
    const auto &m = eye->matrix;
    const double x = double(point.x) - m[12], y = double(point.y) - m[13], z = double(point.z) - m[14];
    const double before = -(x * m[8] + y * m[9] + z * m[10]);
    if (before < 0.01) return std::nullopt;
    const double scale = before * std::tan(fov * std::numbers::pi / 360);
    return std::array{0.5 + (x * m[0] + y * m[1] + z * m[2]) / (2 * scale * aspect), 0.5 - (x * m[4] + y * m[5] + z * m[6]) / (2 * scale)};
}

Result<renderer::Frame> PlayerGame::frame(double aspect) {
    using runtime::FramePart;
    runtime::FrameTimer timer(frame_timing_);
    const auto entities = run_->scene().snapshot().entities;
    timer.to(FramePart::Snapshot);
    current_.clear();
    const auto problem = [this](const std::string &text) { current_.insert(text); };
    const auto view = run_->view();
    // Animators first, so the models below draw this frame's poses.
    const auto animators = view.animator_inputs(entities, [](const EntityRecord &) { return true; }, problem);
    run_->animation().set_animators(animators);
    graph_issues_.update(run_->animation(), animators, entities, problem);
    timer.to(FramePart::Animators);
    runtime::ScenePartsOptions options = limits_;
    options.shown = [this](EntityId id) { return run_->shown(id); };
    options.outline = nullptr;
    if (const auto *chooser = run_->chooser(); chooser && highlight_ && files_.settings.highlight && screen_ == Screen::Playing)
        options.outline = [chooser](EntityId id) { return chooser->highlighted(id) ? renderer::Outline::Primary : renderer::Outline::None; };
    // Drawn between the last two ticks (Milestone 10), unless the host wants the tick itself.
    options.debris = interpolate_ ? run_->drawn_debris() : run_->physics().debris();
    if (interpolate_) options.world = [this](EntityId id) { return run_->drawn_world(id); };
    // Poses, ragdolls, the horde and emitters too (Milestone 11): the frame's view draws them between the ticks.
    const auto shown = interpolate_ ? run_->frame_view() : view;
    auto parts = runtime::scene_parts(shown, entities, options, problem);
    if (const auto *g = run_->game()) run_->horde_drawing().add(parts, shown, *g, problem, interpolate_ ? run_->interpolation_alpha() : 1.0);
    timer.to(FramePart::Parts);
    run_->particles().set_emitters(shown.emitter_inputs(entities, [this](EntityId id) { return run_->shown(id); }, problem));
    auto particles = runtime::particle_parts(run_->particles(), content_, problem);
    // A model the scene no longer uses gives its memory back now and then.
    if (++frames_ % 240 == 0 && content_.database()) {
        std::set<assets::AssetId> used;
        content_.add_references(run_->scene(), used);
        content_.release_unused(used);
        content_.release_clip_keys(); // Of what scripts brought in since.
    }
    timer.to(FramePart::Particles);
    // Each run and each scene loaded is a scene of its own to the renderer, which keeps nothing of the last.
    const renderer::FrameStamp stamp{sessions_, run_->bus().revision(), frames_};
    Result<renderer::Frame> drawn = fail(ErrorCode::NotFound, "no camera");
    if (const auto *primary = runtime::primary_camera(entities)) {
        const auto &c = *primary->components.camera;
        const renderer::PerspectiveCamera lens{primary->id, c.vertical_fov_degrees * std::numbers::pi / 180, aspect, c.near_plane, c.far_plane};
        // The camera interpolated like the rest; the same checks as through the entity.
        const auto eye = interpolate_ ? run_->drawn_world(primary->id) : std::nullopt;
        drawn = eye ? renderer::extract_frame(run_->scene(), stamp, lens, *eye, parts.meshes, parts.lights, parts.environment, false, 1, particles)
                    : renderer::extract_frame(run_->scene(), stamp, lens, parts.meshes, parts.lights, parts.environment, false, 1, particles);
        if (!drawn) problem("Camera '" + primary->name + "' cannot be used: " + drawn.error().message + "; looking from above the origin instead");
    } else problem("The scene has no primary camera; looking from above the origin instead");
    if (!drawn) {
        // Ten metres back and four up, looking down at the origin.
        renderer::PerspectiveCamera lens;
        lens.aspect_ratio = aspect;
        const double angle = -std::atan2(4.0, 10.0), c = std::cos(angle), s = std::sin(angle);
        WorldTransform eye;
        eye.matrix = {1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, 4, 10, 1};
        drawn = renderer::extract_frame(run_->scene(), stamp, lens, eye, parts.meshes, parts.lights, parts.environment, false, 1, std::move(particles));
    }
    timer.to(FramePart::Extract);
    // Entities physics could not give a body (a hull Box3D refuses, a mesh collider on a moving body...), as the editor
    // lists them: otherwise such an object just hangs in the air with nothing said.
    // The list is rebuilt only when physics says it changed, and at most max_physics_problems are named: a district
    // with thousands of failing bodies must not cost a search of every entity for each of them every frame.
    const auto &physics = run_->physics();
    if (!physics_issues_revision_ || *physics_issues_revision_ != physics.issues_revision()) {
        physics_issues_revision_ = physics.issues_revision();
        physics_issues_ = physics.issues();
        physics_issues_total_ = physics_issues_.size();
        if (physics_issues_.size() > max_physics_problems) physics_issues_.resize(max_physics_problems);
    }
    for (const auto &issue : physics_issues_) {
        // A snapshot lists its entities in ascending id order.
        const auto found = std::ranges::lower_bound(entities, issue.entity, {}, &EntityRecord::id);
        const bool named = found != entities.end() && found->id == issue.entity;
        problem("Physics: " + (named ? found->name : "entity " + std::to_string(issue.entity)) + ": " + issue.message);
    }
    if (physics_issues_total_ > physics_issues_.size())
        problem("Physics: " + std::to_string(physics_issues_total_ - physics_issues_.size()) + " more entities have no body");
    for (const auto &text : current_)
        if (reported_.insert(text).second) messages_.push_back("Content: " + text);
    std::erase_if(reported_, [this](const std::string &text) { return !current_.contains(text); });
    return drawn;
}

void PlayerGame::collect() {
    if (!run_) return;
    if (auto *scripts = run_->scripts()) {
        for (const auto &error : scripts->runtime().take_errors()) {
            ++script_errors_;
            messages_.push_back("Script error: " + error_text(error));
            recent_script_errors_.push_back(error);
            if (recent_script_errors_.size() > 64) recent_script_errors_.erase(recent_script_errors_.begin());
        }
        for (const auto &line : scripts->runtime().take_output()) {
            if (output_lines_ == max_output_lines) messages_.emplace_back(output_cut);
            if (output_lines_++ >= max_output_lines) continue;
            messages_.push_back(std::string(line.warning ? "Script warning: " : "Script: ") + line.script + (line.line > 0 ? ":" + std::to_string(line.line) : std::string()) +
                                ": " + line.text);
        }
    }
    const auto &issues = run_->issues();
    for (; issues_seen_ < issues.size(); ++issues_seen_) messages_.push_back("Game: " + issues[issues_seen_]);
    if (run_->physics_error() != physics_error_) {
        physics_error_ = run_->physics_error();
        if (!physics_error_.empty()) messages_.push_back("Physics: " + physics_error_);
    }
}

std::vector<std::string> PlayerGame::take_messages() { return std::exchange(messages_, {}); }

} // namespace engine::player
