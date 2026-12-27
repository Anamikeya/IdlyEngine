#pragma once
#include <engine/editor/EditorSession.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace engine::editor {
// What the Script Debugger panel and the breakpoint column of the Script Editor show, without a window (Milestone 13, slice 3e):
// the stopped script's text and line, its stack, its values as a tree that opens, everyone's breakpoints, and a mark for each
// line that has one. The panels only draw it, and hand clicks back. It is made again when something changed, not every frame.
//
// A person's breakpoints also follow their lines here when a script's text changes: two lines typed above one move it down
// by two, and one whose line is gone goes with it. An agent's stay at the lines it gave.

// Where each line of `before` is in `after`, both counted from 1: [0] is the first line's, 0 one that is gone. A line changed in its
// place is the same line.
std::vector<int> line_map(std::string_view before, std::string_view after);
// The line of `before` that is at `after`; 0 for a new one.
int line_before(const std::vector<int> &map, int after);

// Why a breakpoint stops at another line than the one asked for, or not at all; empty when it stops there. `judged`: its
// script's text could be read (BreakpointReport::problem is empty).
std::string breakpoint_why(const EditorSession::PlacedBreakpoint &point, bool judged);

struct DebugFrameRow {
    std::string text;      // "tick  Gate:12"
    std::string script;    // By package name; empty for Lua's own and the engine's functions, which cannot be looked into.
    int line = 0;
};
struct DebugValueRow {
    enum class Kind : std::uint8_t { Value, More, Problem };
    Kind kind = Kind::Value;
    int depth = 0;
    std::string name, text, type; // One line each, UTF-8. A More row's text says how many are shown.
    std::string whole;            // Of a text cut for its row: up to scripting::max_debug_text bytes; else empty.
    std::string path;             // For toggle() and show_more().
    bool opens = false, open = false;
};
struct BreakpointRow {
    EditorSession::BreakpointOwner owner = EditorSession::BreakpointOwner::Person;
    std::string script;
    int line = 0;          // Where it stops; where it was asked for when it does not.
    bool stops = false;    // It has a line to stop at.
    std::string text;      // "Gate:12  if self.hp < 10"
    std::string condition;
    std::string use;       // "reached 3, stopped 1"; empty before it was reached.
    std::string why;       // breakpoint_why, and why a condition could not be compared.
};
// A line's mark in the column. By line of the text the breakpoints are judged by (EditorSession::ScriptTexts::judged).
struct BreakpointMark {
    int line = 0;
    bool person = false, agent = false; // Whose. Both can be.
    bool stops = false, conditional = false;
    std::string tip;
};

class ScriptDebugView {
public:
    using Owner = EditorSession::BreakpointOwner;
    static constexpr double use_seconds = 0.25, file_seconds = 1; // How often counts and saved texts are looked at again.
    static constexpr std::size_t page = 100, most_rows = 5000;

    // Call it each frame something of it is shown, and after a script was saved. `now` in seconds. True when anything was made again.
    bool update(EditorSession &session, double now);
    // Lets the person's breakpoints follow the texts that changed since the last look, and looks at every text now. For
    // EditorSession::on_script_texts_changed too, so that no tick runs a new text with breakpoints at the old one's lines.
    void follow(EditorSession &session);
    // What following took away, for the Message Log.
    std::vector<std::string> take_notes() { return std::exchange(notes_, {}); }

    // ---- The stop ----
    bool stopped() const { return stopped_; }
    // Why there is nothing to show and what to do; empty while a script is stopped.
    const std::string &message() const { return message_; }
    const std::string &headline() const { return headline_; } // "Stopped at Gate:12 (breakpoint)"; for an error its message follows.
    const std::string &where() const { return where_; }       // "In tick of Door (entity 5)".
    bool running_text_older() const { return older_; }        // The stopped script's file holds another text than the one that runs.
    // The chosen function's script as it runs, and its line. `source_revision` grows when either is another.
    const std::string &source_script() const { return source_script_; }
    const std::string &source() const { return source_; }
    int source_line() const { return source_line_; }
    std::uint64_t source_revision() const { return source_revision_; }

    const std::vector<DebugFrameRow> &frames() const { return frames_; }
    bool more_frames() const { return more_frames_; }
    int frame() const { return frame_; }
    void choose_frame(const EditorSession &session, int frame);

    // What the chosen function sees. `self` is open at first; what was opened stays so while steps go on.
    const std::vector<DebugValueRow> &values() const { return values_; }
    void toggle(const EditorSession &session, const std::string &path);
    void show_more(const EditorSession &session, const std::string &path);

    // ---- Breakpoints ----
    const std::vector<BreakpointRow> &breakpoints() const { return breakpoints_; } // By script, the person's first, by line.
    std::vector<BreakpointMark> marks(std::string_view script) const; // By line.
    // Sets the person's breakpoint at a line, or takes theirs there away. One asked for where no code is goes to the next line that
    // has some, as `line` says; a line nothing can be stopped at is refused with the reason.
    struct Toggled {
        bool set = false;
        int line = 0;
    };
    Result<Toggled> toggle_breakpoint(EditorSession &session, std::string_view script, int line);
    // Of the person's at that line, made when there is none; empty: it always stops.
    Result<Toggled> set_condition(EditorSession &session, std::string_view script, int line, std::string condition);
    void remove(EditorSession &session, std::string_view script, int line, Owner owner);

    std::uint64_t builds() const { return builds_; } // How often anything was read again: for the tests.

private:
    void look_at_texts(EditorSession &session);
    void build_breakpoints(const EditorSession &session);
    void build_rows();
    void build_stop(const EditorSession &session);
    void build_values(const EditorSession &session);
    void add_values(const EditorSession &session, const std::string &path, int depth);
    void show_frame(const EditorSession &session);

    std::map<std::string, EditorSession::ScriptTexts, std::less<>> texts_; // Of scripts with breakpoints, as last looked at.
    std::vector<EditorSession::BreakpointReport> reports_;
    std::vector<BreakpointRow> breakpoints_;
    std::vector<std::string> notes_;
    std::filesystem::path project_;
    std::uint64_t breakpoints_seen_ = ~std::uint64_t(0), stop_seen_ = ~std::uint64_t(0);
    PlayState state_seen_ = PlayState::Editing;
    double use_at_ = 0, file_at_ = 0;
    std::uint64_t builds_ = 0;

    bool stopped_ = false, older_ = false, more_frames_ = false;
    std::string message_, headline_, where_, source_script_, source_;
    int source_line_ = 0, frame_ = 0;
    std::uint64_t source_revision_ = 0;
    std::vector<DebugFrameRow> frames_;
    std::vector<DebugValueRow> values_;
    std::set<std::string, std::less<>> open_{"self"};
    std::map<std::string, std::size_t, std::less<>> shown_; // How many of a table with more than a page.
};

// The person's breakpoints between sessions, in breakpoints.txt of their settings folder (decision 7): theirs alone, never an
// agent's, and not the switch for errors. One block a project, the latest first:
//
//   ENGINE_BREAKPOINTS 1
//   project "D:/Games/Gate"
//   at "/Game/Scripts/Gate" 12 "self.hp < 10"
class RememberedBreakpoints {
public:
    static constexpr std::size_t limit = 20; // Projects.
    struct At {
        std::string script;
        EditorSession::ScriptBreakpoint point;
        bool operator==(const At &) const = default;
    };
    // A missing file is an empty one, and a line that does not read is skipped.
    explicit RememberedBreakpoints(std::filesystem::path file) : file_(std::move(file)) {}
    // Call it each frame: gives a project that was opened its breakpoints back, beside those it has, and writes the file when
    // the person's have changed. What is worth saying is returned: one whose script is gone, a file that cannot be written.
    std::vector<std::string> sync(EditorSession &session);
    std::vector<At> of(const std::filesystem::path &project) const; // As the file has them.
    // Those of scripts that are not there. They stay in the file, and are set once the project has the script again.
    bool missing() const { return !missing_.empty(); }
    void forget_missing(); // The next sync() writes the file without them.

private:
    struct Project {
        std::string folder;
        std::vector<At> points;
    };
    std::vector<Project> read() const;
    std::map<std::string, std::string> set_missing(EditorSession &session); // Why not, by script, for those that still are.
    std::filesystem::path file_;
    std::optional<std::filesystem::path> project_;
    std::uint64_t seen_ = 0;
    std::pair<std::uint64_t, std::uint64_t> catalogue_{}; // EditorSession::catalogue_revision() when the missing ones were last tried.
    bool write_ = false; // Though the session's have not changed.
    std::vector<At> kept_, missing_; // The session's, and those whose script is not there.
};
} // namespace engine::editor
