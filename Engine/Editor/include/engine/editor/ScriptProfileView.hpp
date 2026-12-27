#pragma once
#include <engine/editor/EditorSession.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace engine::editor {
// What the Script Performance panel shows, without a window (Milestone 13, slice 1c): the rows of its table in order,
// their texts, and the lines above it, made from EditorSession::script_report(). The panel only draws them. They are
// made a few times a second, not every frame, so a frame costs the drawing alone.
enum class ScriptColumn : std::uint8_t { Name, Instances, Calls, Own, Total, Longest, Share, Instructions, Memory, Skipped, Errors };
inline constexpr std::size_t script_columns = 11;

struct ScriptCostRow {
    enum class Kind : std::uint8_t {
        Script,
        Callback, // Of an open script, as those below.
        Instance, // One of its heaviest; `entity`.
        More,     // Living instances that have no row.
        Removed,  // Its instances that are gone, together.
        Part,     // Time of the ticks that is no script's own: applying, loading, the rest.
    };
    Kind kind = Kind::Script;
    bool open = false;     // A script's: what is under it follows.
    bool outside = false;  // on_stop: no part of the ticks, so it has no numbers a tick.
    bool about = false;    // Its instructions are not exact (ScriptProfile::about).
    std::string script;    // The package name; empty for a Part.
    EntityId entity = 0;
    std::string entity_name; // As the report has it, for EditorSession::select_script_instance; empty when it has none.
    scripting::CallCost cost;
    std::uint64_t restarts = 0, restarted_tick = 0; // A script's hot reloads.
    // By ScriptColumn: what the table is sorted by, and what it shows; no text where a number would mean nothing.
    // Calls, own, total, instructions and memory are means a tick; longest is one call; skipped and errors are counts.
    std::array<double, script_columns> values{};
    std::array<std::string, script_columns> texts;
};

class ScriptProfileView {
    ScriptReport report_;
    bool asked_ = false, stale_ = true, recent_ = false, choice_made_ = false;
    double asked_at_ = 0;
    std::uint64_t refreshes_ = 0;
    ScriptColumn column_ = ScriptColumn::Own;
    bool descending_ = true;
    std::set<std::string, std::less<>> open_;
    std::string graph_script_; // The one opened last; empty: all scripts.
    std::vector<ScriptCostRow> rows_;
    std::vector<float> graph_;
    std::string graph_label_, message_, headline_, run_line_, ticks_line_, note_;
    void build(const EditorSession &session);
    // "/Game/Scripts/Gate" -> "Gate", or "Scripts/Gate" when another script of the run is a Gate too.
    std::string short_name(std::string_view script) const;
    void build_lines(const EditorSession &session, std::uint64_t ticks, std::chrono::nanoseconds all);
    void build_graph();
    void add_children(const EditorSession &session, const scripting::ScriptProfile &script);

public:
    static constexpr double refresh_seconds = 0.25;
    static constexpr std::size_t shown_instances = 5; // Of an open script: its heaviest.
    // Asks the session again when the run is another or changed its state, and while it goes on every refresh_seconds of
    // `now`; a run that is over does not change. True when it asked.
    bool update(const EditorSession &session, double now);

    // Why there is no table: nothing played, no scripts, not recorded. Empty when there is one.
    const std::string &message() const { return message_; }
    const std::string &headline() const { return headline_; } // The costliest script, its callback and its entity.
    const std::string &run_line() const { return run_line_; }
    const std::string &ticks_line() const { return ticks_line_; }
    const std::string &note() const { return note_; } // Often empty.
    // Scripts in the chosen order, each open one followed by its callbacks and heaviest instances, then the Parts.
    const std::vector<ScriptCostRow> &rows() const { return rows_; }
    // Milliseconds in each of the last ticks: of the script opened last, or of all scripts.
    const std::vector<float> &graph() const { return graph_; }
    const std::string &graph_label() const { return graph_label_; }

    // Only the last ticks (at most scripting::max_recorded_ticks) instead of the whole run. Callbacks and instances are not
    // kept tick by tick, so then no row opens.
    bool recent() const { return recent_; }
    void set_recent(bool on);
    void sort(ScriptColumn column, bool descending);
    // Opens or closes a script's row. Until the first choice, the costliest script opens by itself, once.
    void toggle(const std::string &script);
    std::uint64_t refreshes() const { return refreshes_; }
};
// What the pointer resting on a row or a column's title says.
std::string script_row_tip(const ScriptCostRow &row);
const char *script_column_title(ScriptColumn column);
const char *script_column_tip(ScriptColumn column);
} // namespace engine::editor
