#pragma once
// What the Interactions panel, the markers in the viewport and the Inspector show of interactive objects, without a window
// (Milestone 14, slice 5a; plan 2.9): each point in plain words, what is wrong with it, and an action played on a copy of the
// scene to be looked at a time at a time. The panels only draw it.
#include <engine/editor/EditorSession.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace engine::editor {

// A point or a place as the viewport draws it. All in the world.
struct SpotMarker {
    enum class Kind : std::uint8_t {
        Stand,  // Where feet stand: a circle and an arrow the way they face.
        Body,   // Where a body is kept: its outline in the action's clip.
        Hand,   // What a hand goes to: a dot.
        Look,   // `eye` and `focus`.
        Place,  // A box things are put in.
        Unused, // No action names it.
    };
    SpotRef spot;
    Kind kind = Kind::Unused;
    std::string label; // A word or two beside it: "stand", "sits here".
    std::string text;  // The whole of it: "Stands here to: Sit down. Then lets go here."
    WorldTransform world;
    std::vector<std::pair<Vec3, Vec3>> lines;
};
// In the file's order, points and then places. Empty for an entity that is no object with a file that reads.
std::vector<SpotMarker> spot_markers(const EditorSession &, EntityId object);

// What an action does, as a sentence for a person who has never seen an object file.
std::string action_sentence(const assets::ObjectData &, const assets::ObjectAction &);
// "Stand" for the panel's second column and so on.
const char *to_string(SpotMarker::Kind) noexcept;

// An action played from its beginning to its end on a copy of the scene, a picture of all it moves for each tick.
struct InteractionPreview {
    struct Phase {
        std::string name; // "Sit down", "stays".
        std::size_t from = 0;
    };
    EntityId object = 0;
    std::string action;
    std::string problem; // Why there is none, a sentence.
    std::string note;    // What it was given to be possible: "The drawer is open for this".
    std::string broken_off; // Why it did not go through to its end, a sentence.
    std::vector<StandIns> frames;
    std::vector<Phase> phases;
    bool changes = false;  // `start` is where the first thing that it sets has been set.
    std::size_t start = 0; // The tick to look at first: where a `stay` stays, else where the hand touches.
    // Asked for with `measure`, one for each frame (slice 5b): for who cannot turn the scene round to look.
    struct Measure {
        std::optional<runtime::BodyFit> fit;      // Nothing for a character that cannot be measured.
        std::array<std::string, 2> grips;         // Left, right: the point the palm is on by now; empty while it is on its way or free.
        std::array<bool, 2> planted{};            // The foot stands where it was set down, on no step and off no floor.
        bool stays = false;                       // It is where it stays: sits, reads.
        Vec3 middle;                              // Between the body and what the hands are at: where a camera looks.
        double facing = 0;                        // Of the character, as CharacterPlace::facing.
        static constexpr std::size_t ways = 16;
        std::array<float, ways> free{};           // How far a camera can go back from there, metres, by its yaw in sixteenths of a turn.
        float free_above = 0;                     // The same straight up, or nearly.
    };
    std::vector<Measure> measures;
    static constexpr double camera_pitch = 0.3;   // Of those cameras, radians down.
    static constexpr double above_pitch = 1.45;
    static constexpr double camera_most = 3.2;    // The furthest of `free`.
    double took_ms = 0;
};
// The scene's own character does it, from the first place that allows it. States the action asks for are set, a thing it needs in
// the hand is put there, and a posture it begins from is taken first. Scripts do not run. Changes nothing in the session.
InteractionPreview rehearse(EditorSession &, EntityId object, const std::string &action, bool measure = false);
// What is wrong with the scene's interactive objects: in Play what the run has found, else what a run would find at its start.
std::vector<gameplay::InteractionProblem> interaction_findings(EditorSession &);
// A game of the scene as it is now, one tick old, with nothing in it but its characters and objects: to be asked what can be done.
Result<std::unique_ptr<runtime::PlaySession>> try_scene(EditorSession &);

class InteractionView {
public:
    struct Row {
        std::string id, title, text;
        std::vector<std::string> problems;
    };
    // Once a frame, before the panels and the viewport ask. `now` in seconds, of any clock that only goes on.
    // ask: the scene is also run to ask it what is wrong. That is only done for somebody who looks at the answer.
    void update(EditorSession &, double now, bool ask = true);

    EntityId object() const { return object_; } // The one shown: the selection's, or the one above it. 0: none.
    const std::string &file_problem() const { return file_problem_; } // Why its file cannot be read.
    const std::vector<Row> &actions() const { return actions_; }
    const std::vector<SpotMarker> &markers() const { return markers_; }
    std::vector<std::string> problems_of(const SpotMarker &) const;
    const std::vector<std::string> &problems() const { return problems_; } // Of the object, and of no row.
    // The scene's: in Play what the run has found, else what a run would find at its start, a moment after the last change.
    const std::vector<gameplay::InteractionProblem> &findings() const { return findings_; }
    bool findings_known() const { return known_; } // False while they are of an older scene.
    double findings_ms() const { return findings_ms_; }

    // ---- The point the gizmo has ----
    const std::optional<SpotRef> &selected_spot() const { return spot_; }
    void select_spot(std::optional<SpotRef>);

    // ---- The preview ----
    void preview(EditorSession &, const std::string &action);
    void stop_preview(EditorSession &);
    const InteractionPreview *shown_preview() const { return preview_ ? &*preview_ : nullptr; }
    std::size_t time() const { return time_; } // A tick of it.
    void set_time(std::size_t tick);           // Stops it running.
    bool running() const { return running_; }
    void run(bool on);
    std::string phase() const; // The name of where it is.

private:
    void build(EditorSession &);
    void look_for_problems(EditorSession &, double now);
    void show(EditorSession &);
    EntityId object_ = 0;
    std::string file_problem_;
    std::vector<Row> actions_;
    std::vector<SpotMarker> markers_;
    std::vector<std::string> problems_;
    std::vector<gameplay::InteractionProblem> findings_;
    bool known_ = false;
    double findings_ms_ = 0;
    std::optional<SpotRef> spot_;
    std::optional<InteractionPreview> preview_;
    std::size_t time_ = 0;
    bool running_ = false;
    double ran_at_ = 0, changed_at_ = 0, last_ = 0, previewed_at_ = 0;
    using Stamp = std::pair<std::uint64_t, std::uint64_t>;
    Stamp seen_{}, previewed_{}, looked_{};
    std::uint64_t play_findings_ = 0;
    struct Built {
        Stamp stamp;
        EntityId object = 0;
        std::size_t time = 0;
        bool preview = false, playing = false;
        std::uint64_t findings = 0;
        bool operator==(const Built &) const = default;
    };
    std::optional<Built> built_;
    std::uint64_t findings_serial_ = 0;
};
} // namespace engine::editor
