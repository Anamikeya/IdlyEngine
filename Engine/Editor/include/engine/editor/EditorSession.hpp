#pragma once
#include <engine/animation/animation.h>
#include <engine/assets/asset_database.h>
#include <engine/commands/CommandBus.hpp>
#include <engine/editor/CameraController.hpp>
#include <engine/editor/Selection.hpp>
#include <engine/editor/TickFiber.hpp>
#include <engine/effects/particles.h>
#include <engine/gameplay/game.h>
#include <engine/package/package.h>
#include <engine/physics/scene_physics.h>
#include <engine/renderer/InstanceTiles.hpp>
#include <engine/renderer/RenderSnapshot.hpp>
#include <engine/renderer/ResourceRegistry.hpp>
#include <engine/runtime/frame_parts.h>
#include <engine/runtime/frame_timing.h>
#include <engine/runtime/game_content.h>
#include <engine/runtime/play_session.h>
#include <engine/runtime/project_settings.h>
#include <engine/runtime/scene_view.h>
#include <engine/scripting/scene_values.h>
#include <engine/scripting/script_debugger.h>
#include <engine/scripting/script_loader.h>
#include <engine/scripting/script_runtime.h>
#include <array>
#include <chrono>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace engine::editor {
// What the open scene remembers for the editor only, in "<scene file>.editor" beside the scene. It is view state, not
// content: it joins no undo step, does not make the scene dirty, and Play mode ignores it.
struct CameraBookmark {
    Vec3 target;
    double yaw = 0, pitch = 0, distance = 8;
    bool orthographic = false;
    bool operator==(const CameraBookmark &) const = default;
};
// Folders in the hierarchy. They organize the editor's view and mean nothing to the scene or to gameplay.
struct SceneFolder {
    std::uint64_t id = 0, parent = 0; // Parent 0 is the root.
    std::string name;
    bool operator==(const SceneFolder &) const = default;
};
struct EditorFolders {
    std::vector<SceneFolder> folders;
    std::map<EntityId, std::uint64_t> members; // Root entities filed in a folder; children follow their parent.
    std::uint64_t next_id = 1;
    bool operator==(const EditorFolders &) const = default;
    const SceneFolder *find(std::uint64_t id) const {
        for (const auto &folder : folders) if (folder.id == id) return &folder;
        return nullptr;
    }
};
// Placements of instance sets, by the set's entity and index; no set with none.
using HiddenInstances = std::map<EntityId, std::set<std::uint32_t>>;
struct EditorViewState {
    std::set<EntityId> hidden, locked; // Locked: cannot be picked in the viewport.
    HiddenInstances hidden_instances;  // Kept right through every edit, undo and redo of a set (Milestone 12, slice 2c).
    std::array<std::optional<CameraBookmark>, 10> bookmarks;
    EditorFolders folders;
    bool operator==(const EditorViewState &) const = default;
    bool empty() const { return *this == EditorViewState{}; }
};
std::string write_view_state(const EditorViewState &);
Result<EditorViewState> read_view_state(std::string_view);
// What the viewport leaves out. These only take things away from what the scene says.
struct ViewFlags {
    bool grid = true, skybox = true, shadows = true, ambient_occlusion = true, bloom = true;
    bool effects = true; // Particle emitters play while editing. Only the preview: it never changes the scene.
    bool animations = true; // Animators whose preview is on play while editing; the same promise.
    bool bones = false;     // Skeletons are drawn over the view.
    bool ragdolls = false;  // Ragdolls' capsules are drawn over the view: where they would be, or are.
    bool outlines = true;   // Selected models are outlined. Off in the game's own view.
};

enum class PlayState { Editing, Playing, Paused };

// Time spent in fixed ticks, since the session began (see runtime::SimulationTiming).
using SimulationTiming = runtime::SimulationTiming;

// What the scripts of a run cost (Milestone 13, the speed view): the run going on, or the last one once it is over.
struct ScriptReport {
    std::uint64_t run = 0; // Which Play this is, from 1, Restart starting another; 0 when nothing has been played.
    // Scenes a script loaded in this Play. Each starts the numbers again, so they are the last one's.
    std::uint64_t scene_loads = 0;
    std::string scene;                   // play_scene(); empty for one not saved in the project.
    PlayState state = PlayState::Editing; // Editing: the run is over, and on_stop is in the numbers.
    bool scripts = false;                // The scene had an entity with a script to run.
    scripting::ScriptCosts costs;        // Empty unless costs.recording.
    std::map<EntityId, std::string> names; // Of costs.instances, those on_stop destroyed included.
    scripting::RuntimeLimits limits;
    std::size_t memory = 0; // Of all scripts together, in bytes: now, or as the run ended.
};

// What an import left in the asset folder.
struct ImportedAsset {
    assets::AssetId id;
    std::string path;
    assets::AssetType type = assets::AssetType::Unknown;
    std::vector<std::string> warnings; // Features of the source that were ignored.
};
// The outcome of a background import, delivered by poll_imports().
struct FinishedImport {
    std::filesystem::path source;
    Result<ImportedAsset> result;
    std::uint64_t id = 0;
    bool cancelled = false; // Its result was discarded, and nothing was added.
};
// The outcome of Package Project, delivered by poll_package().
struct FinishedPackage {
    std::filesystem::path folder;
    std::string game;
    Result<package::PackageReport> result = fail(ErrorCode::InvalidState, "Not packaged");
    std::vector<std::string> problems; // Every problem of the plan, when it had any; result names the first few.
    std::vector<package::ScriptFindings> script_findings; // The checker's advice on the packaged scripts; it stops nothing.
    std::vector<std::string> notes; // Advice on the project besides, as two actions on one key (Milestone 14).
    bool cancelled = false;            // Cancel stopped it, and the folder is as it was.
};

// ---- Interactive objects (Milestone 14, slice 5a) ----
// A point or a place of an object: `name` in its file.
struct SpotRef {
    EntityId object = 0; // The entity with the INTERACT record.
    std::string name;
    bool place = false;
    bool operator==(const SpotRef &) const = default;
};
// What a model is made into without a word typed (make_object). Its file is a start: its points are then dragged to fit.
enum class ObjectStarter { Seat, Carry, Switch };
// How a preview has an entity in place of how the scene has it.
struct StandIn {
    bool shown = true;
    WorldTransform world;
    renderer::Pose pose; // Null: it has none.
};
using StandIns = std::map<EntityId, StandIn>;
// The child of an object that a part of its file is, or itself for `self`; 0 for none.
EntityId object_part(const Scene &, EntityId object, const assets::ObjectData &, std::string_view part);
// The nearest entity at or above this one that is an interactive object or a character; 0 for none.
EntityId interactive_above(const Scene &, EntityId);

// Single owner thread. This owns the actual scene, never a competing authoring model.
//
// Play mode copies the editor scene into an isolated runtime scene with its own history-free command bus.
// While playing, scene(), execute(), set_world() and frame() act on the runtime copy; the editor scene, its
// revision and its undo history are untouched, and stop() discards the runtime copy.
//
// Physics: an edit-mode bridge mirrors the editor scene's bodies and colliders without stepping (outlines,
// issues). Each play session gets its own bridge that steps once per fixed tick and publishes dynamic
// poses into the runtime copy through its history-free bus (contracts C-1, C-3).
class EditorSession {
    Scene scene_;
    commands::CommandBus bus_{scene_};
    commands::Context context_{"local-editor", 3};
    // Stops the run's scripts, whose ticks then run on the fiber's stack (Milestone 13). Before the run, which uses both.
    TickFiber tick_fiber_;
    scripting::ScriptDebugger debugger_;
    std::unique_ptr<physics::ScenePhysics> edit_physics_;
    std::unique_ptr<runtime::PlaySession> play_; // The run of Play or Simulate; null while editing.
    // The scene the run started from and its name, which Restart starts again: the editor scene, or one a script loaded.
    SceneSnapshot play_start_;
    std::string play_start_name_;
    std::string play_game_name_; // game_name(), read when Play starts.
    std::shared_ptr<const gameplay::InputBindings> play_input_;
    std::optional<std::array<double, 3>> play_highlight_; // The project's, read when Play starts.
    std::string physics_error_; // Last runtime physics failure; Play is paused when one occurs.
    std::uint64_t play_sessions_ = 0;
    SimulationTiming timing_, timing_before_run_; // The second as the last Play began.
    bool record_scripts_ = true;
    std::uint64_t play_runs_ = 0, play_scene_loads_ = 0;
    // The run that ended last; script_report() asks a running one itself. What most askers leave out is kept apart, so that
    // it is not copied for them.
    struct LastRun {
        ScriptReport report;
        std::vector<std::vector<scripting::CallCost>> recent; // ScriptProfile::recent, by script.
        std::vector<scripting::InstanceProfile> instances;
        std::map<EntityId, std::string> names;
        bool of_open_scene = false;     // It ended in the scene that was open, which is still
        std::filesystem::path document; // open while this is its file.
    };
    std::optional<LastRun> last_run_;
    void move_document(const std::filesystem::path &); // The open scene goes to another file.
    runtime::FrameTiming frame_timing_;
    SelectionSet selection_;
    std::uint64_t frame_ = 0;
    // The entities that differ from how they were last saved, loaded or started fresh, as they were then (none: not
    // there yet); the document is dirty while there are any. Kept by note_change, told by the bus (Milestone 12).
    std::unordered_map<EntityId, std::optional<EntityRecord>> unsaved_;
    void note_change(EntityId id, const EntityRecord *before, const EntityRecord *after);
    // What reconcile() last looked at: the shown scene's structure and the selection.
    std::pair<std::uint64_t, std::uint64_t> reconciled_{};
    // Read from the shown scene once per structure revision, so a frame or a panel does not go through every entity
    // (Milestone 12, slice 1a).
    struct ShownLists {
        std::uint64_t structure = 0;
        std::vector<EntityId> markers, spawners, ragdolls; // Ascending. Markers: lights and cameras.
        EntityId environment = 0;                          // The first one.
    };
    mutable ShownLists shown_;
    const ShownLists &shown_lists() const;
    // The shown scene's records as of its structure revision. Their transforms may be old: read those from the scene.
    std::vector<EntityRecord> frame_records_;
    std::uint64_t frame_records_revision_ = 0;
    const std::vector<EntityRecord> &frame_records();
    runtime::SceneLooks looks_;
    // How each entity at or under a selected one is outlined, for a structure revision and a selection.
    std::unordered_map<EntityId, renderer::Outline> outlines_;
    std::pair<std::uint64_t, std::uint64_t> outlines_of_{};
    const std::unordered_map<EntityId, renderer::Outline> &outlines();
    EntityId view_camera_ = 0;
    std::string view_camera_issue_;
    // Project assets: <project>/Assets, as the runtime resolves them (Milestone 7): the catalogue, what is drawn, package
    // names, and what models give animation and ragdolls. Drafts of materials and effects win over their files.
    std::filesystem::path project_;
    runtime::GameContent content_;
    // The scene edits that make every asset reference `fix` changes the way `fix` leaves it.
    std::vector<commands::Command> reference_edits(const std::function<bool(AssetRef &)> &fix) const;
    std::vector<std::string> asset_problems_;
    std::map<EntityId, renderer::Pose> poses_;
    // Material edits in progress, not saved yet (a drag in the Material Editor); these win over the file.
    std::map<assets::AssetId, assets::MaterialData> material_drafts_;
    // The same for particle effects in the Effect Editor.
    std::map<assets::AssetId, assets::EffectData> effect_drafts_;
    // The same for the object file whose point is being dragged.
    std::map<assets::AssetId, std::shared_ptr<const assets::ObjectData>> object_drafts_;
    std::uint64_t objects_revision_ = 1;
    // When the object files the shown scene uses, and those they are based on, were last written.
    std::map<assets::AssetId, std::filesystem::file_time_type> object_times_;
    std::chrono::nanoseconds object_watch_{0};
    void watch_object_files();
    void object_files_changed(); // For who has read them.
    void note_object_time(assets::AssetId);
    struct SpotDrag {
        SpotRef spot;
        assets::AssetId file;
        std::shared_ptr<const assets::ObjectData> data; // As it is saved.
        assets::ObjectSpot from, now;
        WorldTransform part, start; // Where its part and it were in the world.
        bool upright = false;       // Only turned about the up axis: a place to stand.
    };
    std::optional<SpotDrag> spot_drag_;
    StandIns stand_ins_;
    // What each script declares, as read when its file was last written or moved (script_info).
    struct ScriptInfoEntry {
        std::filesystem::file_time_type written;
        std::string path;
        bool read = false;
        std::optional<scripting::ScriptInfo> info;
        std::optional<Error> error;
    };
    mutable std::map<std::uint64_t, ScriptInfoEntry> script_infos_;
    // Plays the editor scene's emitters while editing (view_flags.effects). Play mode has its own, in Runtime.
    effects::ParticleSystem edit_particles_{1};
    // Plays the editor scene's animators while editing (view_flags.animations). Play mode has its own, in Runtime.
    animation::AnimationSystem edit_animation_;
    // What binding animators' graphs found, kept while each bind stands: one beside each animation system, since each
    // says its issues once per bind (edit_animation_'s binds outlast a Play; a run's start with it and end at Stop).
    runtime::GraphIssues edit_graph_issues_;
    runtime::GraphIssues play_graph_issues_;
    std::deque<animation::AnimationEvent> recent_events_;
    // One ordered history of named steps. A scene step's data lives in the command bus; a material edit carries its own.
    struct MaterialEdit { assets::AssetId id; assets::MaterialData before, after; };
    struct EffectEdit { assets::AssetId id; assets::EffectData before, after; };
    struct EventsEdit { assets::AssetId id; std::vector<assets::ClipEvent> before, after; };
    struct FolderEdit { EditorFolders before, after; };
    // The text of an object file. A moved spot is put back also when the rest of the file was changed since.
    struct ObjectEdit {
        struct Moved { std::string name; bool place = false; assets::ObjectSpot from, to; };
        assets::AssetId id;
        std::string before, after;
        std::optional<Moved> moved;
    };
    Result<void> apply_object_edit(ObjectEdit &, bool forward);
    Result<void> save_object_step(assets::AssetId, std::string_view text, std::string name, std::optional<ObjectEdit::Moved>);
    // ---- Indices the editor keeps of instance sets' placements: the selection's and the hidden ones (Milestone 12, slice 2c) ----
    // What an edit did to the numbering of a set, so they can follow it, and its undo and redo. Taken from the commands
    // themselves: Scene::instance_revision() says that indices moved, not always, and never how. `hidden` keeps which of the
    // placements that are not there now were hidden: they are hidden again when they come back.
    struct InstanceEdit {
        enum class Kind { Removed, Added, Replaced, Scene } kind = Kind::Removed; // Scene: every set, by ReplaceScene.
        EntityId id = 0;
        std::vector<std::uint32_t> removed; // Removed: ascending.
        std::uint32_t first = 0;            // Added: the first new index; the rest follow it.
        HiddenInstances hidden;
    };
    std::vector<InstanceEdit> instance_edits(std::span<const commands::Command>) const;
    void follow_instances(InstanceEdit &, bool forward);
    // After a batch was executed: follows its edits, and files them with the undo step it made or the open transaction.
    void follow_batch(std::vector<InstanceEdit> edits, std::uint64_t recorded_before);
    std::vector<InstanceEdit> transaction_instances_; // Of the open transaction.
    // Calls visit(edit) for each edit kept with an undo or redo step, or with the open transaction, that was made in the open
    // scene: beyond a step that opened another one the hidden placements are that other scene's.
    template<class Session, class Visit> static void visit_own_instance_edits(Session &, Visit);
    // Sets whose placements the run numbered anew, and whether it is in another scene than the open one: what is selected of
    // those means nothing after it.
    std::set<EntityId> play_renumbered_;
    bool play_other_scene_ = false;
    bool run_numbers_as_scene(EntityId set) const { return !play_other_scene_ && !play_renumbered_.contains(set); }
    void leave_play_instances();
    std::uint64_t hides_revision_ = 1; // Changes with view_state_.hidden_instances.
    // Which placements are hidden in the scene file's view state. It goes by the scene as saved: while a set is numbered
    // otherwise than in the file, its hidden placements are not written, or they would be others if the scene is not saved.
    struct FiledInstances {
        HiddenInstances hidden;
        std::set<EntityId> renumbered; // Sets numbered anew since the file was written or read.
        bool all_renumbered = false;
    };
    FiledInstances filed_instances_;
    // What frames mark of single placements, for a structure, a selection, the hidden ones and whether outlines are shown.
    std::unordered_map<EntityId, std::shared_ptr<const renderer::InstanceMarks>> instance_marks_;
    std::tuple<std::uint64_t, std::uint64_t, std::uint64_t, bool> instance_marks_of_{};
    void update_instance_marks();
    // An instance set cut into tiles as the renderer cuts it, for rays and the cursor: kept while the set is drawn.
    struct PlacedTiles {
        renderer::MeshHandle mesh;
        InstanceList placements;
        std::array<double, 3> center{}, half{}; // The mesh's box.
        renderer::InstanceTiles tiles;
        std::size_t moved = 0; // Placements changed since it was cut.
    };
    mutable std::unordered_map<EntityId, PlacedTiles> placed_tiles_;
    const PlacedTiles &placed_tiles(const renderer::RenderObject &) const;
    // Loading a scene or starting a new one changes which file the scene is: undoing it must point back at the old one,
    // or a save after the undo would write the old scene over the file that was opened.
    struct DocumentEdit { std::filesystem::path before, after; FiledInstances filed; }; // `filed`: the other document's.
    // `scene`: the command bus holds a matching step. A transaction can change the scene and folders together.
    struct HistoryStep {
        std::string name;
        std::optional<MaterialEdit> material;
        std::optional<FolderEdit> folders;
        bool scene = true;
        std::optional<EffectEdit> effect;
        std::optional<EventsEdit> events;
        std::optional<DocumentEdit> document;
        std::vector<InstanceEdit> instances; // In the order they were made.
        std::optional<ObjectEdit> object;
    };
    std::vector<HistoryStep> undo_steps_, redo_steps_;
    // The document change of the scene step being made (load, new_scene), filed with that step when it is recorded:
    // at once, or when the transaction it is in ends.
    std::optional<DocumentEdit> pending_document_;
    std::uint64_t bus_recorded_ = 0;
    // take_warnings(): those not yet taken, the kinds of undo step (scene changes, material edits, effect edits, clip
    // event edits) whose drop was said since the history was reset, and how many of the run's warnings were taken (a new
    // run starts again at 0).
    std::vector<std::string> warnings_;
    std::set<std::string, std::less<>> undo_drop_warned_;
    // Undo History keeps the newest `limit` steps of each kind: the first time one of a kind drops, it is said once.
    void warn_undo_drop(std::string_view kind, std::size_t limit, const std::string &name);
    // Drops the oldest asset steps (those `has` picks) past 128, saying so once per kind.
    void cap_asset_steps(std::string_view kind, bool (*has)(const HistoryStep &));
    std::size_t play_warnings_seen_ = 0;
    int transaction_depth_ = 0;
    bool transaction_cancelled_ = false;
    std::string transaction_name_;
    std::optional<EditorFolders> transaction_folders_; // Folders as they were when the open transaction first changed them.
    Result<void> commit_folders(EditorFolders next, std::string name);
    void set_flag_on_subtree(std::set<EntityId> &flags, EntityId id, bool on);
    bool ejected_ = false, simulating_ = false;
    // A worker decoding an asset for its thumbnail.
    struct ThumbnailJob { assets::AssetId id; assets::AssetType type; std::future<std::shared_ptr<const assets::PreparedImport>> result; };
    std::vector<ThumbnailJob> thumbnail_jobs_;
    // A gizmo drag in progress: where each moved entity started, or the moved placements of a set, by index.
    struct DragStart {
        EntityId id = 0;
        std::vector<std::uint32_t> instances; // Empty: the entity itself, with one start.
        std::vector<WorldTransform> starts;
    };
    std::vector<DragStart> drag_start_;
    EditorViewState view_state_;
    std::uint64_t folders_revision_ = 1;
    void set_folders(EditorFolders);
    std::filesystem::path document_; // The scene file last saved or loaded; empty for a new scene.
    std::string view_state_problem_;
    void store_view_state();
    void load_view_state();
    std::set<EntityId> selection_subtrees() const;
    // Nearest hit along a world ray, skipping `exclude` and, with `skip_selected`, placements selected by themselves.
    // Entity 0 when nothing is hit.
    struct RayHit { EntityId entity = 0; std::optional<std::uint32_t> instance; double distance = 0; };
    RayHit cast_ray(const renderer::FrameSnapshot &, const Vec3 &origin, const Vec3 &direction, double limit, const std::set<EntityId> &exclude, bool skip_selected = false) const;
    // "Move Lamp", "Move Instance of Lamps", "Move 3 Instances of Lamps", "Move 5 Objects".
    std::string selection_step(std::string_view verb) const;
    void sync_history();
    // The run's warnings not yet taken, into warnings_.
    void collect_play_warnings();
    std::vector<std::shared_future<Result<assets::PreparedImport>>> imports_;
    std::vector<std::filesystem::path> import_sources_;
    std::vector<std::uint64_t> import_ids_;
    std::set<std::uint64_t> cancelled_imports_;
    std::uint64_t next_import_id_ = 1;
    package::PlayerKit player_kit_ = package::player_kit(package::program_folder());
    // A package being made. Destroyed, it asks the worker to stop, and its future then waits for it.
    struct PackageJob {
        std::shared_ptr<package::PackageProgress> progress = std::make_shared<package::PackageProgress>();
        std::future<FinishedPackage> result;
        ~PackageJob() { progress->cancel = true; }
    };
    std::optional<PackageJob> package_job_;
    std::uint64_t frames_since_trim_ = 0;
    std::uint64_t assets_released_ = 0;
    const runtime::GameContent::Resolved &resolve(const AssetRef &ref, assets::AssetType type) const { return content_.resolve(ref, type); }
    void forget_materials() { content_.forget_resolved(assets::AssetType::Material); }
    Result<ImportedAsset> finish_import(const assets::PreparedImport &);
    std::set<assets::AssetId> referenced_assets();
    void reconcile();
    Result<void> editing_only(const char *action) const;
    // Local TRS that places an entity drawn at `world` under `parent` (0 = root), on the parent's joint `bone` when it
    // is attached to one; rejects shear.
    Result<Transform> local_from_world(EntityId parent, const WorldTransform &world, const std::string *bone = nullptr) const;
public:
    static constexpr std::chrono::nanoseconds fixed_step{16'666'667}; // 60 Hz runtime ticks
    static constexpr int max_ticks_per_update = 5;
    OrbitCamera camera;
    ViewFlags view_flags;
    double grid_spacing = 1; // Meters between the grid's lines.
    EditorSession();
    ~EditorSession();
    EditorSession(const EditorSession &) = delete;
    EditorSession &operator=(const EditorSession &) = delete;
    // The scene being shown and edited: the runtime copy while playing, otherwise the editor scene.
    const Scene &scene() const;
    const Scene &editor_scene() const { return scene_; }
    // Identity of the shown scene (1 = editor scene, each play session its own) and that scene's revision.
    // Together they change whenever what scene() shows may have changed.
    std::uint64_t scene_identity() const;
    std::uint64_t scene_revision() const;
    const commands::CommandBus &commands() const { return bus_; }
    // The primary selected entity, or 0: what gizmos and the Inspector follow.
    EntityId selection() const { return selection_.primary(); }
    const SelectionSet &selected() const { return selection_; }
    // For subscribing to changes. Entities that do not exist are dropped when the scene next changes.
    SelectionSet &selection_set() { return selection_; }
    void select(EntityId id);
    void select_all();
    // The selected entities with no selected ancestor: moving, copying or deleting these covers the rest. Sets of which only
    // placements are selected are not among them.
    std::vector<EntityId> selection_roots() const;
    // ---- Placements of an instance set, selected by themselves (Milestone 12, slice 2c; SelectionSet) ----
    // What duplicates, moves, hides or deletes the selection does it to them too, each action one undo step. The entity is
    // the set's; indices follow every edit of the set, its undo and its redo.
    void select_instance(EntityId set, std::uint32_t index);
    // Those of sets with nothing selected above them, whose entities would take them along. In the order they were selected.
    std::vector<std::pair<EntityId, std::vector<std::uint32_t>>> selected_instances() const;
    // Those of these sets, each with its place in its set, in the order given: what the Inspector's Instance section edits.
    struct SelectedPlacement { EntityId set = 0; std::uint32_t index = 0; Transform placement; };
    std::vector<SelectedPlacement> selected_placements(std::span<const EntityId> sets) const;
    // Where the primary selected thing is drawn, entity or placement: where the gizmo stands. Empty with nothing selected.
    std::optional<WorldTransform> selection_world() const;
    std::optional<WorldTransform> instance_world(EntityId set, std::uint32_t index) const;
    // The hidden placements of a set, or null when none is hidden.
    const std::set<std::uint32_t> *hidden_instances(EntityId set) const;
    // Shows them again, also those an undo or redo brings back.
    void unhide_instances(EntityId set);
    // Whether Unhide All has something to show: hidden entities or placements, those an undo or redo brings back included.
    bool anything_hidden() const;
    // Turns the selected placements into entities beside their set, which look and stand the same, and selects them. One
    // undo step. Refused where the set's scale would shear one: an entity cannot stand so.
    Result<void> break_out_instances();
    // Puts the selected entities into one instance set: the selected set when there is one, else a new one, selected after.
    // They must have the same Mesh Renderer, no children, and nothing else but what the set keeps (its collision).
    Result<EntityId> gather_into_set();
    // `label` names the undo step; empty uses the command's own label. Ignored inside a transaction.
    Result<commands::Receipt> execute(commands::Command, std::string_view label = {});
    // All or nothing, at most commands::CommandBus::max_transaction commands.
    Result<commands::Receipt> execute(std::span<const commands::Command>, std::string_view label);
    // Everything until the matching end_transaction() is one undo step, drawn live as it happens. They nest, and the
    // outermost name wins. In Play mode the runtime scene keeps no history, so these do nothing there.
    Result<void> begin_transaction(std::string name);
    Result<void> end_transaction();
    // Marks the transaction to restore what it changed when the outermost one ends.
    void cancel_transaction() { transaction_cancelled_ = transaction_depth_ > 0; }
    bool in_transaction() const { return transaction_depth_ > 0; }
    // The history as a list, oldest first. The first history_position() entries are applied, the rest can be redone.
    std::vector<std::string> history_names() const;
    // ---- Whole-selection operations, each one undo step ----
    // The selection and its children as scene text, for the clipboard. Roots keep their place in the world.
    Result<std::string> copy_selection() const;
    // Adds what copy_selection() wrote, with new IDs, at the root, and selects it.
    Result<void> paste(std::string_view text);
    // A new empty entity at the middle of the selection, with the selection under it. Selected afterwards.
    Result<EntityId> group_selection();
    std::size_t history_position() const { return undo_steps_.size(); }
    // Names the latest applied step again, as the MCP bridge names its own ("MCP: <what>"): material and effect edits
    // name their steps themselves, whatever transaction they happen in.
    void rename_latest_step(std::string name) { if (!undo_steps_.empty()) undo_steps_.back().name = std::move(name); }
    // Undoes or redoes until exactly `position` entries are applied.
    Result<void> jump_history(std::size_t position);
    // Creates an entity 0.5 m above the parent's origin and selects it. The default is a built-in cube.
    Result<commands::Receipt> create(std::string name = "Cube", EntityId parent = 0,
                                     Components components = Components{MeshComponent{}, {}, {}});
    // Undoes the latest edit, a scene command or a material edit, whichever came last.
    Result<commands::Receipt> undo();
    Result<commands::Receipt> redo();
    bool can_undo() const { return !undo_steps_.empty(); }
    bool can_redo() const { return !redo_steps_.empty(); }
    // Replaces the editor scene with an empty one (undoable) and starts a clean document.
    Result<void> new_scene();
    Result<void> save(const std::filesystem::path &);
    Result<void> load(const std::filesystem::path &);
    // True when the editor scene's entities differ from the last save, load or new_scene().
    bool dirty() const;
    // Treats the current editor scene as saved, e.g. for a starter scene the user has not touched.
    void mark_clean();
    // Forgets the whole Undo History (Milestone 11): a scene opened at start-up starts with nothing to undo. The scene, the
    // document, the clean mark and the revision are kept. Refused in Play and while a transaction is open.
    Result<void> reset_history();
    // What the editor opens with (Milestone 11, both start-up paths: the command line and the Project Browser).
    struct StartupScene {
        std::filesystem::path scene;  // The scene file loaded; empty when none was.
        EntityId cube = 0;            // The starter cube, when it was made.
        // Why the scene asked for, or the start scene a Game.project names, was not opened (it cannot be read, is not
        // there, its project refused, or that Game.project does not read); the fallback was used. No Game.project: none.
        std::optional<Error> problem;
        std::filesystem::path project; // The scene's own project, when opening it switched to that project.
    };
    // `scene` (--scene) when given; otherwise, with `use_project_start` (--project, or the Project Browser) and a readable
    // Game.project in the open project whose start_scene file exists, that scene. Without `use_project_start` (no
    // --project), a `scene` saved in another project opens that project first; if it refuses, the scene is not loaded. A
    // scene loaded here empties the history (reset_history). Otherwise, with `starter_cube` and no document loaded before,
    // a starter cube, selected, its "Create Cube" step kept and the scene marked clean.
    StartupScene open_startup_scene(const std::filesystem::path &scene, bool use_project_start, bool starter_cube = true);
    // The scene open_startup_scene would load for `scene` and `use_project_start` in the open project; empty for the
    // fallback, with the reason in `why_not` when there is one worth saying (see StartupScene::problem).
    std::filesystem::path startup_scene_file(const std::filesystem::path &scene, bool use_project_start, std::optional<Error> *why_not = nullptr) const;
    // The editor runs as administrator. Read from the process when the session is made; tests set it. An elevated
    // editor's MCP pipe refuses relays that are not elevated, so its discovery file says so and turning MCP on warns.
    bool elevated = false;
    Result<void> set_world(EntityId, const WorldTransform &);
    // Moves the entity under `parent` (0 = root) keeping its world transform: one undo step. Rejects cycles
    // and parents whose transform would force shear.
    Result<commands::Receipt> reparent(EntityId id, EntityId parent);
    // Copies the entity and its subtree, components included, as "<name> (copy)": one undo step. Selects the copy.
    Result<commands::Receipt> duplicate(EntityId id);
    // The same for the whole selection, in one undo step. Selects the copies.
    Result<void> duplicate_selection();
    // Deletes the selection and its subtrees in one undo step.
    Result<void> delete_selection();
    // ---- A gizmo drag: one undo step named "<verb> <name>" or "<verb> 3 Entities", drawn live ----
    // With `duplicate`, the selection is copied first and the copies are what moves.
    Result<void> begin_drag(std::string_view verb, bool duplicate = false);
    // Places every moved entity at `delta` times where it started. All or nothing: a shear leaves the last good place.
    Result<void> update_drag(const WorldTransform &delta);
    Result<void> end_drag();
    // Puts everything back. No undo step.
    Result<void> cancel_drag();
    bool dragging() const { return !drag_start_.empty(); }
    void focus();
    // Where focus() would put the camera: the same angles, framing the whole selection. Empty with nothing selected.
    std::optional<OrbitCamera> focus_goal() const;
    // The middle of the selection's bounds, which Alt+LMB orbits around. Empty with nothing selected.
    std::optional<Vec3> selection_center() const;
    // Moves each selected root straight down so its bounds rest on the surface under its middle, or on the ground plane
    // when it is above that and nothing else is below. One undo step. Fails if nothing can move.
    Result<void> snap_selection_to_floor(const renderer::FrameSnapshot &);
    // Where a ray through the view point hits something, or the ground plane; empty when it does neither.
    std::optional<Vec3> ray_hit(const renderer::FrameSnapshot &, double ndc_x, double ndc_y) const;
    // The drawn vertex nearest the cursor within `radius` pixels, leaving out the selection and its children.
    std::optional<Vec3> nearest_vertex(const renderer::FrameSnapshot &, double x, double y, double width, double height, double radius) const;
    // ---- Editor-only view state ----
    const EditorViewState &view_state() const { return view_state_; }
    // Changes whenever the folders may have, for whoever keeps a list made from them.
    std::uint64_t folders_revision() const { return folders_revision_; }
    // Changes whenever assets() may name others: a scan, another project.
    std::pair<std::uint64_t, std::uint64_t> catalogue_revision() const {
        return {content_.resolved_revision(), content_.database() ? content_.database()->scans() : 0};
    }
    // The outlines of the shown scene's colliders, for the view (Milestone 12, slice 1a): all of them, or in a scene of
    // more than max_outlined_colliders those of the selection and those within outline_distance of `eye`. `all` false: only
    // the selection's mesh and hull colliders. The selection's are drawn edge by edge.
    static constexpr std::size_t max_outlined_colliders = 2000;
    static constexpr float outline_distance = 50;
    physics::DebugGeometry collider_lines(bool all, const Vec3 &eye) const;
    // The shown scene's lights and cameras, ascending: what the view draws a marker for.
    const std::vector<EntityId> &markers() const { return shown_lists().markers; }
    // Its entities with a Ragdoll component, ascending.
    const std::vector<EntityId> &ragdolls() const { return shown_lists().ragdolls; }
    bool hidden(EntityId id) const { return view_state_.hidden.contains(id); }
    // Hides the selection and its children in the editor, and deselects them. Saved with the view state.
    void hide_selection();
    void unhide_all();
    // The entity and its children.
    void set_hidden(EntityId id, bool hidden);
    bool locked(EntityId id) const { return view_state_.locked.contains(id); }
    void set_locked(EntityId id, bool locked);
    // ---- Folders in the hierarchy; undoable, and kept in the view state, never in the scene ----
    Result<std::uint64_t> create_folder(const std::string &name, std::uint64_t parent = 0);
    Result<void> rename_folder(std::uint64_t id, const std::string &name);
    // What the folder held moves up to its parent. No entity is deleted.
    Result<void> delete_folder(std::uint64_t id);
    Result<void> move_folder(std::uint64_t id, std::uint64_t parent);
    // Takes the entity out of any parent, keeping its place in the world, and files it. Folder 0 is the root.
    Result<void> file_entity(EntityId id, std::uint64_t folder);
    std::uint64_t folder_of(EntityId id) const;
    void set_bookmark(std::size_t slot);
    std::optional<OrbitCamera> bookmark(std::size_t slot) const;
    // A view state file that could not be read since the last call, for the host to report.
    std::string take_view_state_problem() { return std::exchange(view_state_problem_, {}); }
    // The box of the entity's mesh, in its local space; empty when it has none.
    std::optional<std::pair<Vec3, Vec3>> local_bounds(EntityId) const;
    // The box around all it draws, in the same space: an instance set's around its placements, else local_bounds().
    std::optional<std::pair<Vec3, Vec3>> drawn_bounds(EntityId) const;
    // Extracts the shown scene: mesh components become lit meshes, light components scene lights. An asset that
    // cannot be resolved draws as a magenta cube and is listed in asset_problems(); nothing else changes.
    // Edit mode views through the editor camera. Play mode views through the first primary camera component
    // (by entity ID) and falls back to the editor camera when there is none or it cannot be used.
    Result<renderer::Frame> frame(double aspect);
    // Where the time of the frames built since the last reset went (Milestone 12, slice 0), for the perf log.
    const runtime::FrameTiming &frame_timing() const { return frame_timing_; }
    void reset_frame_timing() { frame_timing_ = {}; }
    // Camera entity the last frame() looked through (0 = editor camera), and why a scene camera was skipped.
    EntityId view_camera() const { return view_camera_; }
    const std::string &view_camera_issue() const { return view_camera_issue_; }
    // Ray versus the rendered shapes (box, sphere, plane) in their local space; nearest hit, zero is empty space.
    EntityId pick(const renderer::FrameSnapshot &, double ndc_x, double ndc_y) const;
    // The same with the placement hit, when the entity is an instance set.
    struct Picked { EntityId entity = 0; std::optional<std::uint32_t> instance; };
    Picked pick_object(const renderer::FrameSnapshot &, double ndc_x, double ndc_y) const;
    // A click on what pick_object found: selects it alone, or with `toggle` (Ctrl) adds it or takes it away.
    void click(const Picked &, bool toggle);

    // ---- Play mode ----
    PlayState play_state() const;
    // Editing: copies the editor scene into a new runtime scene. Paused: resumes.
    Result<void> play();
    // Runs the scene without possessing the player: the world simulates, a game stays waiting to start, and the view
    // is the editor's, so anything can be selected and inspected while it runs.
    Result<void> simulate();
    bool simulating() const { return simulating_; }
    // Detached from the running game's view: the editor camera is used, and the game carries on. Only while running.
    Result<void> set_ejected(bool);
    bool ejected() const { return ejected_; }
    // Play (running, not simulating or ejected) of a scene with scripts but no built-in game (Milestone 10): the view
    // hands the scripts the mouse and keys on a double-click, so a single click still selects.
    bool scripts_take_input() const;
    Result<void> pause();
    // One fixed tick while paused.
    Result<void> step();
    // Discards the runtime scene and returns to the editor scene.
    Result<void> stop();
    // Throws away the running copy and starts again from the scene it started from, staying in Play mode: the editor
    // scene, or the scene a script loaded (Milestone 7, D7).
    Result<void> restart();
    // Advances runtime time while playing: whole fixed_step ticks, at most max_ticks_per_update per call.
    // Each tick steps the runtime physics. A scene a script asks for is started after the tick that asked, in place of
    // the running one: the open scene as it is in the editor, any other as saved in the project. Stop still returns to
    // the editor scene.
    void update(std::chrono::nanoseconds elapsed);
    std::uint64_t runtime_ticks() const;
    // The run of Play or Simulate; null while editing. For reading only (the MCP bridge's game_state), a stopped one too.
    const runtime::PlaySession *play_session() const { return play_.get(); }
    // The scene being played, as Game.project names scenes; empty while editing, or for an editor scene not saved in the
    // project.
    std::string play_scene() const;
    // The open scene's name as Game.project names scenes; empty when it is not a file in the project.
    std::string scene_name() const;
    // The name of the game Play runs, for its start screen: the project's (Game.project's `name`, or its folder's without
    // one); with no project open, the scene file's name, else "Game". Read when Play starts; empty while editing.
    const std::string &play_game_name() const { return play_game_name_; }
    // The open scene's file: the one last saved or loaded; empty for a new scene.
    const std::filesystem::path &document() const { return document_; }
    const SimulationTiming &timing() const { return timing_; }
    // The same since the last Play or Restart, scenes its scripts loaded included, and after Stop until the next one
    // (Milestone 13). Its longest times are 0: see SimulationTiming::since.
    SimulationTiming run_timing() const { return timing_.since(timing_before_run_); }
    // The game the running scene's behaviors set up; null in edit mode and for scenes without one.
    // Null too while a script is stopped: it is for changing the game. shown_game() is for reading, always.
    gameplay::Game *game() const;
    const gameplay::Game *shown_game() const;
    // What the played character can use now (Milestone 14, slice 2d), for reading; null without interactive objects.
    const gameplay::InteractionChooser *chooser() const;
    // The colour round it in the running game; empty for none.
    const std::optional<std::array<double, 3>> &play_highlight() const { return play_highlight_; }

    // ---- Stopping in a script (Milestone 13, slice 3c; docs/EDITOR_GUIDE.md, "Stopping in a script") ----
    // A script of the run can be stopped between two of its lines, half way through a tick. play_state() stays what it was.
    // Meanwhile the run is shown and read as the script left it, scripts can be saved and checked, and stop(), restart() and
    // the session's end work as ever (the rest of the tick runs without scripts, then on_stop). Everything that would change
    // the run, the scene, the project or its assets is refused with "stopped at Gate:12; continue or stop first": commands,
    // play(), pause(), step(), assets, packaging, ragdolls. Those without an answer do nothing: imports wait, game() and
    // animation_controls() are null, input is dropped, and running scripts are reloaded once the tick has ended.
    const scripting::DebugStop *script_stop() const; // Null while none is stopped.
    // The two texts of a stop are empty while none is, and UTF-8 whatever the script's name and error hold (remote::escape_bytes).
    std::string script_stop_text() const; // "Gate:12".
    // For the Message Log: "Gate:12 (breakpoint)", "Gate:12 (script error): the message". A stop that only an agent asked for says
    // so: "breakpoint set over MCP", "break asked for over MCP", "script error, break set over MCP".
    std::string script_stop_line() const;
    std::uint64_t script_stops() const { return script_stops_; } // How many there were: another number is another stop, at the same line too.
    // The refusal above.
    Result<void> not_stopped() const;
    enum class ScriptWent : std::uint8_t {
        Stopped,      // At script_stop(), again.
        TickFinished, // The tick ended and the game is paused: a step reached its end, or the game was being stepped.
        GoesOn,       // The tick ended and the game plays.
    };
    // Goes on with a stopped script. A step (Into, Over, Out) also starts the next tick of a paused game that is not
    // stopped, up to its first script line. Not Abort: that is stop() and restart().
    Result<ScriptWent> continue_script(scripting::Resume how);
    // While stopped: the game pauses once the tick has ended, for a host that asked for ticks and then a pause.
    void pause_when_finished();
    // Whose a breakpoint is, or a break asked for: the person's at the editor, or an agent's (over MCP). Each has a list and a switch of their own
    // and stops the same run; either may go on from the other's stop.
    enum class BreakpointOwner : std::uint8_t { Person, Agent };
    // Stops at the next line any script of the run runs: this tick, or the next one that has any.
    Result<void> break_script(BreakpointOwner owner = BreakpointOwner::Person);
    // Errors of scripts that nothing catches stop them, where they happened, while either asks for it. Off at first.
    void set_break_on_script_error(bool on, BreakpointOwner owner = BreakpointOwner::Person);
    bool break_on_script_error(BreakpointOwner owner) const { return break_on_error_[std::size_t(owner)]; }
    // For reading a stopped script: its stack and values.
    const scripting::ScriptDebugger &script_debugger() const { return debugger_; }

    // Breakpoints stay from run to run, until another project is opened. Where each goes is judged by the text its script
    // runs in Play and by the saved one otherwise, and judged again when Play starts and scripts are loaded again.
    struct ScriptBreakpoint {
        int line = 0;
        std::string condition; // scripting::DebugCondition::parse: "self.hp < 10". Empty: always.
        bool operator==(const ScriptBreakpoint &) const = default;
    };
    struct PlacedBreakpoint {
        ScriptBreakpoint wanted;
        scripting::ScriptLines::Place place; // Where it stops, or why it cannot; Nowhere for a text that has a problem.
        scripting::BreakpointUse use;        // Of that line, whoever's breakpoints it has.
        BreakpointOwner owner = BreakpointOwner::Person;
    };
    struct BreakpointReport {
        std::string script; // By package name.
        std::vector<PlacedBreakpoint> points; // As they were given, the person's first.
        // The script runs another text than its file has now (one that did not load, or waits for the tick's end): "the
        // running text is older". The places are the running text's.
        bool running_text_older = false;
        std::string problem; // Why no line can be judged: the script is gone, or its text is no Lua.
    };
    // The owner's of one script or module, in place of those of theirs it had; none takes them away, also from a script whose
    // file is gone (by the name scripts_with_breakpoints() gives). Otherwise its name in any form a script can be named by.
    Result<BreakpointReport> set_script_breakpoints(std::string_view script, std::vector<ScriptBreakpoint>, BreakpointOwner owner = BreakpointOwner::Person);
    BreakpointReport script_breakpoints(std::string_view script) const; // Everyone's; by package name.
    std::vector<std::string> scripts_with_breakpoints() const; // Anyone's.
    // One owner's of a script as they were given, by package name: no text is read, unlike script_breakpoints().
    std::vector<ScriptBreakpoint> wanted_breakpoints(std::string_view script, BreakpointOwner owner) const;
    // Grows whenever breakpoints, where they are placed, or a switch for errors may have changed.
    std::uint64_t breakpoints_revision() const { return breakpoints_revision_; }
    // Of a script or module by package name: what the run has loaded, and what its file holds. Neither for one that is gone.
    struct ScriptTexts {
        std::optional<std::string> running, saved;
        // The one breakpoints are judged by.
        const std::optional<std::string> &judged() const { return running ? running : saved; }
        bool operator==(const ScriptTexts &) const = default;
    };
    ScriptTexts script_texts(std::string_view script) const;
    // Grows whenever a running text may have changed; 0 while nothing with scripts runs.
    std::uint64_t script_texts_revision() const;
    // Called when the texts breakpoints are judged by may be others, before breakpoints are placed by them and a tick runs them: the
    // person's can be moved to their lines here (ScriptDebugView::follow). May call set_script_breakpoints(). Unset it before what it uses goes.
    std::function<void()> on_script_texts_changed;
    void clear_script_breakpoints(); // Everyone's.
    void clear_script_breakpoints(BreakpointOwner owner);
    // All the owner asked for that could still stop a run: the breakpoints, the switch for errors and a break not come to yet.
    void forget_debugging(BreakpointOwner owner);
    // Who asked for the stop there is: whose breakpoint has no condition or one that holds, who breaks on errors, or who asked
    // for the break. None for a step.
    std::vector<BreakpointOwner> stopped_by() const;
    // What the last frame drew of the horde (Milestone 9); nothing outside Play.
    runtime::HordeDrawStats horde_drawn() const;
    std::string horde_clip(EntityId spawner, horde::Clip kind) const;
    // How Play draws hordes: how many agents are skinned, and whether the rest are crowds. Kept across runs.
    runtime::HordeDrawOptions horde_draw_options;
    // A Horde Spawner as the view draws it while editing: where its agents appear, on the ground, and what it says.
    struct HordeGuide {
        EntityId spawner = 0;
        std::vector<std::pair<physics::Vec3, physics::Vec3>> lines; // World space.
        physics::Vec3 label_at;
        std::string label;
    };
    // One per entity with a horde_spawner behavior: its area as a box, or a circle of its scatter round each of its
    // points (its children, joined to it) or round itself.
    std::vector<HordeGuide> horde_guides() const;
    // The horde now, for the Horde panel: nothing playing outside Play or in a scene without spawners.
    struct HordeSpawnerStats {
        EntityId spawner = 0;
        std::string name;
        bool active = false;
        std::uint32_t alive = 0, spawned = 0, max_alive = 0, total = 0;
    };
    struct HordeStats {
        bool playing = false;
        std::size_t alive = 0, agents = 0; // Agents counts the dying too.
        std::uint64_t hits = 0, kills = 0, attacks = 0;
        double step_ms = 0, flow_ms = 0;
        std::vector<HordeSpawnerStats> spawners;
        runtime::HordeDrawStats drawn;
    };
    HordeStats horde_stats() const;

    // ---- Physics of the shown scene (edit-mode bridge, or the play session's) ----
    // Brings the edit-mode bridge in line with the editor scene; frame() calls it. Never writes the scene.
    void sync_physics();
    const physics::ScenePhysics &physics_bridge() const;
    // A runtime physics failure that paused Play mode; empty otherwise.
    const std::string &physics_error() const { return physics_error_; }

    // ---- Project assets ----
    // Uses <root>/Assets as the asset folder, cataloguing it if it exists; the first import creates it.
    Result<void> open_project(const std::filesystem::path &root);
    const std::filesystem::path &project() const { return project_; }
    std::filesystem::path asset_folder() const { return project_ / "Assets"; }
    // The project a scene file belongs to: the nearest folder holding it, or above that, with an `Assets` folder. Empty when
    // there is none.
    static std::filesystem::path project_of(const std::filesystem::path &scene_file);
    // ---- Project settings (Milestone 7, D2): <project>/Game.project ----
    // Its file's, or the defaults for a project without one: named after its folder, starting with the open scene.
    runtime::ProjectSettings project_settings() const;
    // Whether the project has a Game.project that reads; when it has one that does not, project_settings_problem() says why.
    bool has_project_settings() const;
    std::string project_settings_problem() const;
    // Checks the settings and writes them to the project's Game.project. Not an undo step, like a preference.
    Result<void> save_project_settings(const runtime::ProjectSettings &);
    // The project's scene files, as Game.project names them, in path order.
    std::vector<std::string> project_scenes() const;
    // ---- Scene files (Milestone 9, slice 0): `scene` is a name as project_scenes() gives it ----
    // Where the file is.
    std::filesystem::path project_scene_path(const std::string &scene) const;
    // Makes it the scene the game starts with, writing Game.project (made with the defaults if there is none).
    Result<void> set_start_scene(const std::string &scene);
    // A copy beside it, "<name> copy.scene" or "<name> copy 2.scene" and so on; returns the copy's name.
    Result<std::string> duplicate_scene(const std::string &scene);
    // A new file name in the same folder (".scene" is added when missing; no folders). Game.project's start and packaged
    // scenes follow, and so does the open scene's file if it is this one. Returns the new name.
    Result<std::string> rename_scene(const std::string &scene, const std::string &new_name);
    // To the Recycle Bin on Windows (or removed outright when `recycle` is false, and on other systems). The open scene
    // and the start scene are refused; packaged scenes are taken off Game.project's list.
    Result<void> delete_scene(const std::string &scene, bool recycle = true);
    // Copies a file into the asset folder; see assets::AssetDatabase::import_file. References are not touched.
    Result<ImportedAsset> import_asset(const std::filesystem::path &file);
    Result<void> rescan_assets();
    // Re-imports from disk; everything drawing the asset picks up the new revision on the next frame.
    Result<void> reload_asset(assets::AssetId);
    // Moves or renames the file, keeping its ID, and updates the paths stored in the scene (one undo step) and in
    // materials (saved at once). References find assets by ID first, so a stale path would still resolve. A redirector
    // is left at the old path for everything else that names it (assets/virtual_paths.h). `new_path` is a path in the
    // asset folder or a package name, "/Game/Textures/Walls/Brick"; without an extension it keeps the old one.
    Result<void> rename_asset(assets::AssetId, const std::string &new_path);

    // ---- Package names and redirectors (Milestone 5, slice 7; assets/virtual_paths.h) ----
    // The mount point of the project's asset folder.
    static constexpr std::string_view game_mount = runtime::GameContent::game_mount;
    // Mounted on open_project and indexed again whenever the catalogue has been scanned since. Safe to resolve with from
    // any thread; the index is rebuilt here, on the session's.
    const assets::VirtualFileSystem &packages() const;
    // "/Game/Textures/Brick", in any case, followed through redirectors to the catalogued asset.
    Result<assets::PackageResolution> resolve_package(std::string_view name) const;
    // What people see for an asset: its package name ("/Game/Textures/Brick"), or "" when it is not catalogued.
    std::string package_name_of(assets::AssetId) const;
    // The redirectors in the asset folder, and what indexing them found wrong (assets/virtual_paths.h).
    std::vector<assets::Redirector> redirectors() const;
    std::vector<std::string> package_conflicts() const;
    struct FixUpReport {
        std::size_t redirectors = 0;                // Removed.
        std::size_t references = 0;                 // Rewritten, in scene files and the open scene.
        std::vector<std::filesystem::path> scenes;  // Scene files rewritten on disk.
        bool open_scene = false;                    // The open scene changed, as one undo step; it is not saved.
        std::size_t assets = 0;                     // Materials and effects saved.
        std::vector<std::string> kept;              // Redirectors left in place, and why.
    };
    // Rewrites every reference that still names a redirector's path, or names the asset it stood for by ID, to where the
    // asset is now. That covers the project's scene files (written in place), the open scene (one undo step, left
    // unsaved), and materials and effects (saved). Then the redirectors it resolved are deleted. One that leads nowhere,
    // or round in a loop, is kept and listed. Edit mode only.
    Result<FixUpReport> fix_up_redirectors();
    // What a thumbnail needs, from a worker. A mesh is ready to draw; a texture comes reduced to at most `thumbnail_size`.
    static constexpr std::uint32_t thumbnail_size = 128;
    struct ThumbnailData {
        assets::AssetId id;
        assets::AssetType type = assets::AssetType::Unknown;
        renderer::MeshHandle mesh;
        std::vector<std::uint8_t> pixels;
        std::uint32_t width = 0, height = 0;                // Of `pixels`.
        std::uint32_t source_width = 0, source_height = 0;  // Of the image.
        std::size_t vertices = 0, triangles = 0;
        std::size_t joints = 0;            // Of a model's skeleton.
        std::vector<std::string> clips;    // A model's animations, by name.
        bool failed = false;
    };
    // Decodes a model or texture on a worker, without touching the catalogue.
    void request_thumbnail_data(assets::AssetId);
    std::size_t thumbnail_jobs() const { return thumbnail_jobs_.size(); }
    std::vector<ThumbnailData> poll_thumbnail_data();
    std::vector<assets::AssetMetadata> assets() const;
    std::vector<assets::AssetIssue> asset_issues() const;
    assets::AssetState asset_state(assets::AssetId) const;
    // Sets the entity's model or texture according to the asset's type, adding a mesh renderer if it has none, and
    // makes the color white so the asset shows as authored. One undo step.
    Result<commands::Receipt> assign_asset(EntityId, assets::AssetId);
    // Creates an entity drawing the model, named after the file and resting on the floor (y = 0), and selects it. For a
    // particle effect, an entity with an emitter playing it.
    Result<commands::Receipt> place_asset(assets::AssetId);
    // The same with its base at `point`.
    Result<commands::Receipt> place_asset_at(assets::AssetId, const Vec3 &point);
    // The model a reference names, loading it if needed; null when it cannot be resolved.
    std::shared_ptr<const assets::MeshData> model(const AssetRef &) const;
    // A box collider around that model, in its local space; empty when it cannot be resolved.
    std::optional<ColliderComponent> model_collider(const AssetRef &);
    // Problems with the references in the last frame().
    const std::vector<std::string> &asset_problems() const { return asset_problems_; }
    const renderer::ResourceRegistry &resources() const { return content_.resources(); }
    const runtime::GameContent &content() const { return content_; }
    // ---- Poses of skinned models: visual only, never in the scene, its file or its history (Milestone 5, D1) ----
    // Model-space joint transforms frames draw an entity's model with, in its skeleton's order. Null: its rest pose.
    void set_pose(EntityId, renderer::Pose);
    renderer::Pose pose(EntityId) const;
    void clear_poses() { if (!script_stop()) poses_.clear(); }

    // ---- Background import: decoding happens on a worker; the catalogue and the GPU stay on this thread ----
    std::uint64_t begin_import(const std::filesystem::path &file);
    std::size_t imports_pending() const { return imports_.size(); }
    // Finishes the imports whose decoding is done.
    std::vector<FinishedImport> poll_imports();
    // A decode cannot be interrupted, so this discards its result when it arrives: nothing reaches the project.
    // False when no such import is running.
    bool cancel_import(std::uint64_t id);
    // Waits for all of them. Tests and shutdown.
    std::vector<FinishedImport> wait_for_imports();

    // ---- Package Project (Milestone 7, D5): the game in a folder of its own, made on a worker from the files as saved ----
    // The player and what goes beside it: by default from the folder of the running program, where the build puts them.
    void set_player_kit(package::PlayerKit kit) { player_kit_ = std::move(kit); }
    const package::PlayerKit &player_kit() const { return player_kit_; }
    // What packaging into `folder` would find there, without the plan: for the Package Project dialog.
    package::PackageFolder inspect_package_folder(const std::filesystem::path &folder) const;
    // Packages the project with its settings into `folder` on a worker. Fails when no project is open or one is running.
    Result<void> begin_package(const std::filesystem::path &folder);
    bool packaging() const { return package_job_.has_value(); }
    // How far it has got, 0 to 1; negative while it does not know how much there is.
    double package_progress() const;
    // Asks it to stop. It stops before anything in the folder changes, and the folder is left as it was.
    void cancel_package();
    // The package once it is done; empty while it runs, and when none was started.
    std::optional<FinishedPackage> poll_package();
    // Waits for it. Tests and the command line.
    std::optional<FinishedPackage> wait_for_package();

    // ---- Resource lifetime ----
    // Releases the CPU data of assets no scene references; a later reference re-imports from disk. frame() calls this
    // every few seconds. Returns how many cached assets were freed.
    std::size_t release_unused_assets();
    std::uint64_t assets_released() const { return assets_released_; }

    // ---- Material assets: .material files in the asset folder ----
    // Creates "materials/<name>.material" under a free name.
    Result<assets::AssetId> create_material(const std::string &name, const assets::MaterialData & = {});
    Result<assets::AssetId> duplicate_material(assets::AssetId);
    // The current value: a draft while one is being dragged, otherwise the saved one.
    std::optional<assets::MaterialData> material(assets::AssetId) const;
    // A live change: every object using the material shows it at once, nothing is saved and no undo step is added.
    Result<void> preview_material(assets::AssetId, const assets::MaterialData &);
    // Saves the material to its file: one undo step. A draft is replaced.
    Result<void> save_material(assets::AssetId, const assets::MaterialData &);
    // Drops a draft without saving.
    void discard_material_draft(assets::AssetId);
    // Sets the entity's material, or one part's when `slot` is given, adding a mesh renderer if it has none. An empty
    // id clears it. One undo step.
    Result<commands::Receipt> assign_material(EntityId, assets::AssetId, std::optional<std::uint32_t> slot = std::nullopt);
    // The handle a renderer can preview; zero when the material cannot be resolved.
    renderer::MaterialHandle material_handle(assets::AssetId);
    // Number of parts the entity's mesh has, each of which can take a material.
    std::size_t mesh_part_count(const MeshComponent &);

    // ---- Particle effects: .effect files in the asset folder ----
    // Creates "effects/<name>.effect" under a free name.
    Result<assets::AssetId> create_effect(const std::string &name, const assets::EffectData & = {});
    // The current value: a draft while one is being edited, otherwise the saved one.
    std::optional<assets::EffectData> effect(assets::AssetId) const;
    // A live change: every emitter using it shows it at once, without restarting. Nothing is saved, no undo step.
    Result<void> preview_effect(assets::AssetId, const assets::EffectData &);
    // Saves the effect to its file: one undo step. A draft is replaced, and emitters using it start again.
    Result<void> save_effect(assets::AssetId, const assets::EffectData &);
    void discard_effect_draft(assets::AssetId);
    // Gives the entity a particle emitter playing this effect, or changes its effect. One undo step.
    Result<commands::Receipt> assign_effect(EntityId, assets::AssetId);
    // Starts every emitter of the shown scene again from its beginning, and drops one-shot effects.
    void restart_effects();

    // ---- Interactive objects: .object files in the asset folder (Milestone 14, slice 5a) ----
    // What a file says after `based_on`, a point being dragged where the drag has it; null with the reason in `problem`.
    std::shared_ptr<const assets::ObjectData> object_data(const AssetRef &, std::string *problem = nullptr) const;
    std::shared_ptr<const assets::ObjectData> object_data(EntityId, std::string *problem = nullptr) const; // Of its Interactive Object.
    // Another number whenever any object file may read differently, also during a drag.
    std::uint64_t objects_revision() const { return objects_revision_; }
    // Writes an object file's text, checked first: a text with a mistake is refused with its line, and nothing changes. One undo
    // step. In Play the running game takes it in at its next tick, as it does a file another program has saved
    // (gameplay::Interactions::files_changed).
    Result<void> save_object(assets::AssetId, std::string_view text);
    Result<std::shared_ptr<const assets::ObjectData>> check_object(assets::AssetId, std::string_view text); // Writes nothing. No id: a new file's text.
    // The key an entity gets for this file: "chair", or the next free one, "chair_2".
    std::string free_key_for(const std::string &path) const;
    // Gives an entity the component with this file, or another file to its own; a character's gets no key, anything else a free one.
    Result<commands::Receipt> assign_object(EntityId, assets::AssetId);
    // A new object file from its text, under a free name ("Objects/chair.object").
    Result<assets::AssetId> create_object(std::string_view path, std::string_view text);
    // Puts an object from its file into the scene, on the ground at `point`, and selects it: an entity with the component and the
    // next free key, and a child for each `part`, with the model and the collider its line names. One undo step.
    Result<commands::Receipt> place_object_at(assets::AssetId, const Vec3 &point);
    // Makes an entity's model something to sit on, to carry or to switch: writes a file for it that goes by the size of what is
    // drawn, and gives it the component and a free key. The component is one undo step; the file stays, as any new asset.
    Result<assets::AssetId> make_object(EntityId, ObjectStarter);
    // ---- A point or a place moved by hand: the numbers of one line of its file ----
    // Where it stands and which way it is turned, without a scale: its `yaw` or `rot`, else as its part.
    std::optional<WorldTransform> spot_world(const SpotRef &) const;
    // It follows update_spot_drag at once, for every object of the file; end_spot_drag writes the file, one undo step "Move Point
    // seat of chair". Only its own line changes, and comments stay. A point to stand on or to be held at only turns about the up
    // axis, unless its line already tilts it.
    Result<void> begin_spot_drag(const SpotRef &);
    Result<void> update_spot_drag(const WorldTransform &now);
    Result<void> end_spot_drag();
    void cancel_spot_drag();
    bool dragging_spot() const { return spot_drag_.has_value(); }
    // ---- A preview: what is drawn in place of these entities while editing (InteractionView) ----
    void set_stand_ins(StandIns places) { stand_ins_ = std::move(places); }
    const StandIns &stand_ins() const { return stand_ins_; }
    // Where an entity is shown: its stand-in's place, else drawn_world().
    std::optional<WorldTransform> shown_world(EntityId) const;
    // A run of a scene beside the session's own, with the project's content and no scripts, for a look at what would happen.
    Result<std::unique_ptr<runtime::PlaySession>> try_out(const SceneSnapshot &);

    // ---- Scripts: .lua files in the asset folder (Milestone 6) ----
    // Creates "Scripts/<name>.lua" under a free name, from a template with one property and every function the engine calls.
    Result<assets::AssetId> create_script(const std::string &name);
    // What a script declares, read without running a game: its top level runs in a throwaway sandbox. Read again when its
    // file changes. The error says why it cannot be read, with the line when there is one.
    Result<scripting::ScriptInfo> script_info(assets::AssetId) const;
    // Gives the entity a Script component running the script, or changes its script, keeping the values it holds. An empty
    // id leaves the component with no script. One undo step.
    Result<commands::Receipt> assign_script(EntityId, assets::AssetId);
    // Sets a property's value on the entity, one undo step. A value equal to the script's default removes the entity's own,
    // so it follows the default again; a value of the wrong type is refused.
    Result<commands::Receipt> set_script_property(EntityId, const std::string &name, const ScriptValue &);
    // Removes the entity's own value, so the script's default applies. Also how a value the script no longer declares goes.
    Result<commands::Receipt> reset_script_property(EntityId, const std::string &name);
    // A script's value as a scene holds it: an asset named by package name resolves through the project.
    ScriptValue scene_value(const scripting::Value &) const;
    // A scene's value as the script sees it.
    scripting::Value script_value(const ScriptValue &) const;
    // ---- The Script Editor and hot reload (Milestone 6, D8, D9) ----
    // A script's file on disk, and its text as the file holds it. Animation graphs (.animgraph) are text the same way
    // (Milestone 11): the Script Editor and MCP's script tools open them too. So are object files (Milestone 14), and
    // save_script goes to save_object for them.
    std::filesystem::path script_file(assets::AssetId) const;
    Result<std::string> script_text(assets::AssetId) const;
    // Writes a script's text to its file in one step. In Play the running scripts take it at once (hot reload). A graph's
    // text is checked first (check_graph) and not written when it does not read; the next frame binds the new graph,
    // in Play too.
    Result<void> save_script(assets::AssetId, std::string_view text);
    // ---- Animation graphs as text (Milestone 11, plan 2.4) ----
    struct GraphCheck {
        assets::AnimGraphData graph;
        std::vector<std::string> clips;   // Every clip the graph names, in the order first named.
        std::string model;                // The model the clips were looked up in, its path; empty when none was given.
        std::vector<std::string> missing; // With a model: "state 'x' plays 'Clip'" for each clip it lacks.
    };
    // Reads a graph's text as it would be saved: the parse error with its line, or the graph. With a model (a Mesh asset),
    // also the clips it names that the model does not have, which would rest in the pose when bound.
    Result<GraphCheck> check_graph(std::string_view text, assets::AssetId model = {}) const;
    // Makes a new graph file from its text, checked first, at a path under the asset folder ("Animation/Hero.animgraph").
    Result<assets::AssetId> create_graph(std::string_view path, std::string_view text);
    // Gives the entity's Animator the graph, or takes it away with an empty id. One undo step "Assign Graph".
    Result<commands::Receipt> assign_graph(EntityId, assets::AssetId);
    // What the Animation panel's Graph block shows of an animator running a graph, in the preview or in Play: the graph,
    // its target state, the fade stack, the parameters' values now, and each transition with whether it leaves the target
    // state (or any) and whether its `when` conditions hold now (exits are not counted). None without a running graph.
    struct GraphOverview {
        std::shared_ptr<const assets::AnimGraphData> graph;
        std::string state; // The target; empty while a clip `play` started holds the animator.
        bool held = false; // A ragdoll holds it.
        struct Fading {
            std::string state; // Empty for a played clip.
            std::string clip;  // The played clip's name; empty for a state.
            double weight = 0;
        };
        std::vector<Fading> stack; // Oldest first, one entry a state or played clip; the weights sum to 1.
        std::vector<animation::GraphParam> params;
        struct Transition {
            std::string text;      // As the file writes it.
            bool from_here = false; // From the target state, or from any state but into another.
            bool holds = false;     // Every `when` condition holds now; one with no conditions holds.
        };
        std::vector<Transition> transitions;
    };
    std::optional<GraphOverview> graph_overview(EntityId) const;
    // What a script's text would declare if it were saved, for marking errors as it is typed. Like script_info, its top
    // level runs in a throwaway sandbox; scripts it requires come from their files.
    Result<scripting::ScriptInfo> check_script(assets::AssetId, std::string_view text) const;
    // The same for a script not made yet, by the path it will have under the asset folder ("Scripts/Door.lua").
    Result<scripting::ScriptInfo> check_new_script(std::string_view path, std::string_view text) const;
    // What the script checker says about a script's text (Milestone 13, scripting/script_check.h): misspelled names, wrong
    // arguments and names the project does not have. Runs nothing. Advice only: nothing here refuses a text for it.
    // With `asked`, it also notes what of the project the answer goes by, for script_findings_stale.
    struct FindingsAsked {
        std::filesystem::path project;
        std::uint64_t scans = 0;                            // Of the asset catalogue: scripts and assets.
        std::filesystem::file_time_type settings{};         // Game.project's, for its actions and axes.
        std::vector<std::pair<std::string, bool>> scenes;   // Each scene the text names, and whether it was there.
        std::vector<std::pair<std::string, bool>> object_keys, object_actions, object_states, object_values; // The same of interactive objects.
    };
    scripting::check::Checked script_findings(std::string_view text, FindingsAsked *asked = nullptr) const;
    // True when the project has changed so that the same text may now have other findings. Reads the time of Game.project
    // and looks for the scenes named, and at the object files when one of their names is: for once in a while, not for every frame.
    bool script_findings_stale(const FindingsAsked &asked) const;
    // The project's scripts as saved, by path, each checked both ways.
    struct CheckedScript {
        assets::AssetId id;
        std::string path; // Under the asset folder: "Scripts/Gate.lua".
        std::string error; // Why it would not run (check_script); else empty.
        scripting::check::Checked checked;
    };
    std::vector<CheckedScript> check_project_scripts() const;
    // The script a package name means now, for opening it from a report that names it ("/Game/Scripts/Gate"): followed to
    // where it was moved, and an error that says so when it is gone.
    Result<assets::AssetId> script_named(const std::string &package_name) const;
    // In Play: loads again every script and module whose file changed since it was loaded, whoever changed it.
    // update() calls it twice a second; each reload is reported as a printed line or a script error.
    void reload_changed_scripts();
    // The command that opens a file at a line in another editor: `pattern` with {file} and {line} put in.
    static constexpr std::string_view default_external_editor = "code -g \"{file}:{line}\"";
    static std::string external_command(std::string_view pattern, const std::filesystem::path &file, int line);
    // What the shown scene's particle system holds now.
    effects::Stats effect_stats() const;
    // Advances the edit-mode preview; update() calls it, and so can a host that is not playing.
    void advance_effects(std::chrono::nanoseconds elapsed);

    // ---- Animation: poses are visual only, never in the scene, its file or its history (Milestone 5, D1, D2) ----
    // The shown scene's animation system: the edit-mode preview, or the play session's.
    const animation::AnimationSystem &animation() const;
    // The same for its run-time controls (play, play_layered, set_time, set_paused, set_ik), which change nothing in the
    // scene. Null while a script is stopped.
    animation::AnimationSystem *animation_controls();
    // The clips an entity's animator plays, bound to its model's skeleton: from its clip source, or its own model.
    // Null when there are none, with the reason in `problem`.
    std::shared_ptr<const animation::ClipSet> clip_set(EntityId, std::string *problem = nullptr) const;
    // The skeleton of the entity's model; null when it has none.
    std::shared_ptr<const animation::Rig> rig(EntityId) const;
    // The model asset whose clips an entity's animator plays; the null id when there is none.
    assets::AssetId clip_source(EntityId) const;
    // Advances the edit-mode preview; update() calls it.
    void advance_animations(std::chrono::nanoseconds elapsed);
    // Starts every animator of the shown scene again from its authored clip.
    void restart_animations();
    // A joint of the entity's model as drawn now (its pose, or its rest pose), in world space.
    std::optional<WorldTransform> joint_world(EntityId, std::string_view joint) const;
    // Where the entity is drawn: its scene transform, moved by the joint it or an ancestor is attached to (D2). Gizmos,
    // outlines and picking use it; set_world() and drags take positions in the same space.
    std::optional<WorldTransform> drawn_world(EntityId) const;
    // Clip events the shown scene crossed, oldest first; at most 64 are kept.
    const std::deque<animation::AnimationEvent> &animation_events() const { return recent_events_; }
    struct BoneLine { EntityId entity = 0; Vec3 from, to; }; // From a joint's parent to the joint, in world space.
    // The skeletons of the shown scene's skinned and animated models as drawn now; `only` keeps one entity's.
    std::vector<BoneLine> bone_lines(EntityId only = 0) const;
    // The events of a model's clips, kept in its .meta (D5).
    std::vector<assets::ClipEvent> clip_events(assets::AssetId model) const;
    // Replaces them: one undo step. The model is not imported again.
    Result<void> set_clip_events(assets::AssetId model, std::vector<assets::ClipEvent> events);
    // Gives the entity an animator playing `clip` of its own model, or changes its clip. One undo step.
    Result<commands::Receipt> assign_clip(EntityId, const std::string &clip);
    // The pose the entity is drawn with now: the host's, else its ragdoll's, else its animator's. Null: its rest pose.
    renderer::Pose shown_pose(EntityId) const;

    // ---- Ragdolls (Milestone 5, D7): the run's physics holds the bodies; the scene keeps only the Ragdoll settings ----
    // What the entity's Ragdoll would build from its model's skeleton and skin, sized as the entity stands. Empty, with
    // the reason in `problem`, when it cannot be built.
    std::optional<physics::RagdollPlan> ragdoll_plan(EntityId, std::string *problem = nullptr) const;
    // Only while running: turns the entity into a ragdoll from the pose it is in, moving as that pose and its body were.
    // An impulse at a world point (a shot) lands on the part nearest it. The entity's own body sits out meanwhile.
    Result<void> start_ragdoll(EntityId, std::optional<std::pair<Vec3, Vec3>> impulse_at = std::nullopt);
    // Removes its bodies: the animator poses it again, and its own body comes back.
    Result<void> stop_ragdoll(EntityId);
    bool ragdolled(EntityId) const;
    // Entities lying as ragdolls now, ascending.
    std::vector<EntityId> ragdolled_entities() const;
    // Outlines of ragdolls, as Show Ragdolls draws them: the capsules at the entity's pose, which is where its bodies
    // are once it falls. `only` keeps one entity's.
    std::vector<physics::DebugLine> ragdoll_lines(EntityId only = 0) const;

    // ---- Debris (D11): loose pieces in the run's physics, at most physics::max_debris, gone once they settle ----
    // Only while running: a piece that looks like `look` (its model and material, at its scale) with a box around it,
    // starting at a point, turned and moving as given.
    Result<std::uint64_t> spawn_debris(EntityId look, const Vec3 &position, const Quaternion &rotation, const Vec3 &velocity,
                                       const Vec3 &spin = {}, double lifetime = 10);
    std::vector<physics::DebrisState> debris() const;
    // What the run's game asked for that could not be done, such as a ragdoll for a model without a skeleton.
    const std::vector<std::string> &game_issues() const;
    // Limits reached that change what the user sees without an error (Milestone 12, fix F5), each said once, since the
    // last call: the oldest undo step dropped (once until the history is reset), and a run's warnings (the horde full,
    // clip events dropped, the game in slow motion: runtime::PlaySession::warnings()). The Message Log shows them.
    std::vector<std::string> take_warnings();

    // ---- Scripts in Play and Simulate (Milestone 6, scripting/script_world.h) ----
    // Actions for the game and the scripts, while the game holds the mouse.
    void set_game_input(const gameplay::InputFrame &);
    // The run's input names and bindings (Milestone 10): the project's Game.project actions and axes as Play started,
    // or the default ones. The window's InputMap, MCP's game_input and the scripts all go by these.
    std::shared_ptr<const gameplay::InputBindings> game_input_bindings() const;
    // What scripts got wrong and printed since the last take, oldest first; each kept at most 512 deep.
    std::vector<scripting::ScriptError> take_script_errors();
    std::vector<scripting::ScriptOutput> take_script_output();
    // Script errors since Play began, taken or not: for logs and acceptance runs.
    std::size_t script_errors_since_play() const { return script_errors_seen_; }
    // The newest script errors since Play began (at most 64), kept after the UI takes them, for the game log.
    const std::vector<scripting::ScriptError> &recent_script_errors() const { return recent_script_errors_; }
    // The entities whose scripts run, ascending; empty outside Play.
    std::vector<EntityId> script_instances() const;
    // What each script costs (Milestone 13): the run's, and after Stop the last run's until the next Play, with the last
    // `recent_ticks` ticks one by one (at most scripting::max_recorded_ticks).
    ScriptReport script_report(std::size_t recent_ticks = 0) const { return script_report(scripting::CostsScope{recent_ticks}); }
    // The same with less in it. `names` come with the instances.
    ScriptReport script_report(const scripting::CostsScope &) const;
    // One script's heaviest living instances, or living as the run ended, and an instance's name; empty when it has none.
    std::vector<scripting::InstanceProfile> heaviest_script_instances(std::string_view script, std::size_t count, scripting::CostWeight) const;
    std::string script_instance_name(EntityId) const;
    std::uint64_t script_run() const { return play_runs_; } // script_report().run, without the rest.
    // Selects an entity script_report() names, which runs `script`. After Stop its id may be gone or another entity's, and
    // the run may have ended in another scene than the open one: then nothing is selected, and the error says so.
    Result<void> select_script_instance(EntityId, std::string_view name, std::string_view script);
    // Whether runs record it, from the next Play on: they do unless told otherwise (--perf-run, whose times are compared
    // with those of older versions).
    void set_script_recording(bool on) { record_scripts_ = on; }
    // A field of a running script's `self`, when it holds a plain value.
    std::optional<scripting::Value> script_field(EntityId, std::string_view name) const;

    // ---- Lighting ----
    // The environment in force for the shown scene: the first by entity ID, or the defaults.
    EnvironmentComponent environment() const;
    // The entity holding it, 0 when the defaults apply.
    EntityId environment_entity() const;
    // Sets the environment on its entity, creating one named "Environment" if needed. One undo step.
    Result<commands::Receipt> set_environment(const EnvironmentComponent &);
    static EnvironmentComponent outdoor_environment();
    static EnvironmentComponent indoor_environment();
    // A point light that reads as bright a few meters away at this exposure: 3000 lm at EV100 6, doubling per stop.
    static double point_light_lumens(double ev100);
    // The sun for the outdoor preset, or the key light for the indoor one.
    Result<commands::Receipt> create_preset_lights(bool outdoor);
private:
    Result<scripting::ScriptInfo> check_script_named(const std::string &package_name, std::string_view text) const;
    // What a run's ticks leave for the editor: clip events, script messages and errors, and a selection of what is gone;
    // then the scene a script asked for, started in place of the run.
    void after_ticks();
    // A run of `snapshot`, named `name`, as Play and Restart start it.
    Result<void> start_play(const SceneSnapshot &snapshot, const std::string &name);
    // The scene a script asked for, read and started in place of the run; the run goes on where it is if it cannot be.
    void load_play_scene(const std::string &name);
    // The effect a reference names, with a draft winning over the file; `problem` says why there is none.
    std::optional<runtime::GameContent::EffectSource> effect_source(const AssetRef &ref, std::string &problem) const { return content_.effect_source(ref, problem); }
    effects::ParticleSystem &shown_particles();
    const effects::ParticleSystem &shown_particles() const;
    // Emitters of the shown scene as a frame draws them, for its particle system.
    std::vector<effects::EmitterInput> emitter_inputs(const std::vector<EntityRecord> &entities, const std::function<void(const std::string &)> &problem) const;
    // Animators of the shown scene, for its animation system.
    std::vector<animation::AnimatorInput> animator_inputs(const std::vector<EntityRecord> &entities, const std::function<void(const std::string &)> &problem) const;
    std::shared_ptr<const animation::Rig> rig_for(const std::shared_ptr<const assets::MeshData> &data, std::string &problem) const { return content_.rig_for(data, problem); }
    std::shared_ptr<const animation::ClipSet> clips_for(const EntityRecord &e, std::string &problem) const { return content_.clips_for(e, problem); }
    std::optional<assets::AssetMetadata> asset_meta(const AssetRef &ref) const { return content_.asset_meta(ref); }
    // How the shown scene is drawn now: its poses, attachments and ragdolls (Milestone 7).
    runtime::SceneView view() const;
    // What a frame draws: in Play, the run between its last two ticks (PlaySession::frame_view, Milestone 11); else view().
    runtime::SceneView frame_view() const;
    // What an attachment on the way up from `id` does to its scene transform: drawn = correction * scene. Identity when
    // nothing is attached. `records` finds entities, so a frame can use its snapshot.
    std::array<double, 16> attachment_correction(EntityId id, const std::function<std::optional<EntityRecord>(EntityId)> &records) const;
    void keep_events(std::vector<animation::AnimationEvent> events);
    std::optional<runtime::SceneView::RagdollBuild> ragdoll_build(EntityId, std::string &problem) const;
    // Ends the run, stopped or not, and puts another in its place, or none: nothing else resets or replaces play_.
    void replace_run(std::unique_ptr<runtime::PlaySession> next);
    void attach_debugger(); // To the scripts of play_, whenever that is another run.
    void note_stop();       // After a tick that came back unfinished.
    Result<void> can_debug();
    void place_breakpoints();
    void place_breakpoints(std::string_view script);
    void place_breakpoints_if_changed();
    static constexpr std::size_t breakpoint_owners = 2;
    std::map<std::string, std::array<std::vector<ScriptBreakpoint>, breakpoint_owners>, std::less<>> breakpoints_; // By script, then owner; never all empty.
    std::array<bool, breakpoint_owners> break_on_error_{}, break_asked_{}; // The latter until the next stop.
    std::uint64_t script_stops_ = 0, breakpoints_revision_ = 0;
    std::vector<BreakpointOwner> stopped_by_; // Of the latest stop.
    std::uint64_t texts_placed_ = 0; // The runtime's texts_revision() they were placed by.
    // For the end of the stopped tick: a pause asked for, a reload that waits, input that was dropped.
    bool pause_after_ = false, reload_waits_ = false, input_dropped_ = false;
    // on_stop for the run's scripts, before the run ends, and what they cost kept for script_report().
    void stop_scripts();
    // One line for the Message Log about the warnings the checker has on the scripts a Play starts with; none without any.
    void note_script_findings();
    scripting::check::ProjectNames script_names() const; // What the project has, for the checker.
    std::shared_ptr<package::ObjectNames> object_names_ = std::make_shared<package::ObjectNames>(); // What it has read for that.
    void collect_script_messages();
    std::vector<scripting::ScriptError> script_errors_;
    std::vector<scripting::ScriptError> recent_script_errors_;
    void note_recent_script_error(const scripting::ScriptError &error);
    std::vector<scripting::ScriptOutput> script_output_;
    // The files of the run's loaded scripts as they were when loaded, and the time since they were last looked at.
    std::map<std::string, std::filesystem::file_time_type> script_times_;
    std::chrono::nanoseconds script_watch_{0};
    std::size_t script_errors_seen_ = 0;
};
// Consecutive SetInstanceTransforms of one set as one command; the rest as it is, in order.
std::vector<commands::Command> merge_instance_edits(std::vector<commands::Command> edits);
// Keeps a transaction open for a scope. Nested guards join the outer one.
class ScopedTransaction {
    EditorSession &session_;
    bool open_;
public:
    ScopedTransaction(EditorSession &session, std::string name) : session_(session), open_(static_cast<bool>(session.begin_transaction(std::move(name)))) {}
    ~ScopedTransaction() { if (open_) (void)session_.end_transaction(); }
    ScopedTransaction(const ScopedTransaction &) = delete;
    ScopedTransaction &operator=(const ScopedTransaction &) = delete;
    void cancel() { session_.cancel_transaction(); }
};
} // namespace engine::editor
