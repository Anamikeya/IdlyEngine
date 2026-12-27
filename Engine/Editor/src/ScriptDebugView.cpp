#include <engine/editor/ScriptDebugView.hpp>
#include <engine/editor/EditorPrefs.hpp>
#include <engine/remote/json.h>
#include <algorithm>
#include <cstdio>
#include <iomanip>
#include <sstream>
#include <utility>

namespace engine::editor {
namespace {
using Owner = EditorSession::BreakpointOwner;
constexpr std::size_t row_text = 160; // Bytes of a value in its row; the rest is in the tip.

std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> lines;
    while (true) {
        const auto end = text.find('\n');
        auto line = text.substr(0, end);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        lines.push_back(line);
        if (end == std::string_view::npos) return lines;
        text.remove_prefix(end + 1);
    }
}
std::string bare(std::string_view script) { return remote::escape_bytes(script.substr(script.rfind('/') + 1), false); }
// Any bytes as one line of UTF-8.
std::string one_line(std::string_view text) {
    std::string out;
    for (const char c : remote::escape_bytes(text, false)) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c == '\r') out += "\\r";
        else if (u < 0x20 || u == 0x7F) out += "\\" + std::to_string(u);
        else out += c;
    }
    return out;
}
int shown_line(const EditorSession::PlacedBreakpoint &point) { return point.place.line ? point.place.line : point.wanted.line; }
} // namespace

std::vector<int> line_map(std::string_view before, std::string_view after) {
    const auto a = lines_of(before), b = lines_of(after);
    std::vector<int> map(a.size(), 0);
    // What is the same at both ends needs no search; an edit leaves little between.
    std::size_t from = 0, a_end = a.size(), b_end = b.size();
    while (from < a_end && from < b_end && a[from] == b[from]) map[from] = int(from) + 1, ++from;
    while (a_end > from && b_end > from && a[a_end - 1] == b[b_end - 1]) --a_end, --b_end, map[a_end] = int(b_end) + 1;
    const std::size_t rows = a_end - from, columns = b_end - from;
    // The longest run of lines both have in the same order. Too much of it would hold the frame: then lines keep their order alone.
    constexpr std::size_t most = 2'000'000;
    if (rows && columns && rows < 0xFFFF && columns < 0xFFFF && rows * columns <= most) {
        std::vector<std::uint16_t> best((rows + 1) * (columns + 1), 0);
        const auto at = [&](std::size_t row, std::size_t column) -> std::uint16_t & { return best[row * (columns + 1) + column]; };
        for (std::size_t row = rows; row-- > 0;)
            for (std::size_t column = columns; column-- > 0;)
                at(row, column) = a[from + row] == b[from + column] ? std::uint16_t(at(row + 1, column + 1) + 1) : std::max(at(row + 1, column), at(row, column + 1));
        for (std::size_t row = 0, column = 0; row < rows && column < columns;) {
            if (a[from + row] == b[from + column]) map[from + row] = int(from + column) + 1, ++row, ++column;
            else if (at(row + 1, column) >= at(row, column + 1)) ++row;
            else ++column;
        }
    }
    // Between two lines that stayed, the first changed line was the first there before, and so on.
    int last = int(from);
    for (std::size_t i = from; i < a_end;) {
        if (map[i]) { last = map[i++]; continue; }
        std::size_t end = i;
        while (end < a_end && !map[end]) ++end;
        const int next = end < a_end ? map[end] : int(b_end) + 1;
        for (; i < end; ++i)
            if (last + 1 < next) map[i] = ++last;
        last = next - 1;
    }
    return map;
}

int line_before(const std::vector<int> &map, int after) {
    if (after < 1) return 0;
    const auto found = std::ranges::find(map, after);
    return found == map.end() ? 0 : int(found - map.begin()) + 1;
}

std::string breakpoint_why(const EditorSession::PlacedBreakpoint &point, bool judged) {
    using Spot = scripting::ScriptLines::Spot;
    const auto line = std::to_string(point.wanted.line);
    std::string why;
    if (!judged) why = "The script cannot be read: see its problem";
    else if (point.place.spot == Spot::Moved) why = "Line " + line + " has no code a stop can be at: the next that has some is " + std::to_string(point.place.line);
    else if (point.place.spot == Spot::TopLevel) why = "Line " + line + " runs only while the script loads, where nothing stops";
    else if (point.place.spot == Spot::Nowhere) why = "From line " + line + " on there is no code a stop can be at";
    if (point.place.on_stop) why += (why.empty() ? "" : ". ") + std::string("Only on_stop has that line, and a script is not stopped in it when the engine calls it");
    return why;
}

// ---- Texts, and the breakpoints that follow them ----

void ScriptDebugView::look_at_texts(EditorSession &session) {
    const auto scripts = session.scripts_with_breakpoints();
    std::erase_if(texts_, [&](const auto &known) { return std::ranges::find(scripts, known.first) == scripts.end(); });
    for (const auto &script : scripts) {
        auto now = session.script_texts(script);
        const auto known = texts_.find(script);
        if (known == texts_.end()) { texts_.emplace(script, std::move(now)); continue; }
        if (known->second == now) continue;
        const auto before = std::exchange(known->second, std::move(now));
        const auto &after = known->second;
        breakpoints_seen_ = ~std::uint64_t(0); // "The running text is older" may have changed too.
        // One that is gone keeps its breakpoints for when it is back, by the text it had.
        if (!after.judged()) { known->second = before; continue; }
        if (!before.judged() || *before.judged() == *after.judged()) continue;
        const auto had = session.wanted_breakpoints(script, Owner::Person);
        if (had.empty()) continue;
        const auto map = line_map(*before.judged(), *after.judged());
        std::vector<EditorSession::ScriptBreakpoint> moved;
        for (auto point : had) {
            if (std::size_t(point.line) <= map.size()) {
                const int line = map[std::size_t(point.line) - 1];
                if (!line) {
                    notes_.push_back("The breakpoint at " + bare(script) + ":" + std::to_string(point.line) + " went with its line");
                    continue;
                }
                point.line = line;
            }
            if (std::ranges::find(moved, point) == moved.end()) moved.push_back(std::move(point));
        }
        if (moved != had) (void)session.set_script_breakpoints(script, std::move(moved)); // The script is there, and the conditions were read before.
    }
}

void ScriptDebugView::follow(EditorSession &session) {
    if (session.project() != project_) return; // update() starts afresh.
    look_at_texts(session);
    file_at_ = 0; // The next update reads what else it says.
}

bool ScriptDebugView::update(EditorSession &session, double now) {
    const auto before = builds_;
    if (session.project() != project_) {
        project_ = session.project();
        texts_.clear(); // Another project's scripts can have the same names.
        shown_.clear();
        open_ = {"self"};
        breakpoints_seen_ = stop_seen_ = ~std::uint64_t(0);
    }
    // A running text that is replaced places its breakpoints again.
    if (session.breakpoints_revision() != breakpoints_seen_ || now >= file_at_ || now < file_at_ - file_seconds) {
        file_at_ = now + file_seconds;
        look_at_texts(session);
        if (session.script_stop()) {
            const auto texts = session.script_texts(session.script_stop()->script);
            older_ = texts.running && texts.running != texts.saved;
        }
    }
    const std::uint64_t stop = session.script_stop() ? session.script_stops() : 0;
    if (session.breakpoints_revision() != breakpoints_seen_) {
        build_breakpoints(session);
        breakpoints_seen_ = session.breakpoints_revision();
        use_at_ = now + use_seconds;
    } else if (session.play_session() && !reports_.empty() && (now >= use_at_ || stop != stop_seen_ || now < use_at_ - use_seconds)) {
        use_at_ = now + use_seconds;
        bool changed = false;
        for (auto &report : reports_) {
            const auto uses = session.script_debugger().uses(report.script);
            for (auto &point : report.points) {
                const auto use = std::ranges::find(uses, point.place.line, &scripting::BreakpointUse::line);
                if (!point.place.line || use == uses.end() || point.use == *use) continue;
                point.use = *use;
                changed = true;
            }
        }
        if (changed) build_rows();
    }
    if (stop != stop_seen_ || session.play_state() != state_seen_) {
        stop_seen_ = stop;
        state_seen_ = session.play_state();
        build_stop(session);
    }
    return builds_ != before;
}

// ---- Breakpoints ----

void ScriptDebugView::build_breakpoints(const EditorSession &session) {
    reports_.clear();
    for (const auto &script : session.scripts_with_breakpoints()) reports_.push_back(session.script_breakpoints(script));
    build_rows();
}

void ScriptDebugView::build_rows() {
    ++builds_;
    breakpoints_.clear();
    for (const auto &report : reports_) {
        const auto first = breakpoints_.size();
        for (const auto &point : report.points) {
            BreakpointRow row;
            row.owner = point.owner;
            row.script = report.script;
            row.line = shown_line(point);
            row.stops = point.place.line != 0;
            row.condition = remote::escape_bytes(point.wanted.condition, false);
            row.text = bare(report.script) + ":" + std::to_string(row.line) + (row.condition.empty() ? "" : "  if " + row.condition);
            if (point.use.reached) row.use = "reached " + std::to_string(point.use.reached) + ", stopped " + std::to_string(point.use.stopped);
            row.why = report.problem.empty() ? breakpoint_why(point, true) : remote::escape_bytes(report.problem, false);
            if (point.use.failed)
                row.why += (row.why.empty() ? "" : ". ") + std::string("The condition could not be compared ") + std::to_string(point.use.failed) + (point.use.failed == 1 ? " time: " : " times: ") +
                           one_line(point.use.problem);
            breakpoints_.push_back(std::move(row));
        }
        std::ranges::stable_sort(breakpoints_.begin() + std::ptrdiff_t(first), breakpoints_.end(), {}, [](const BreakpointRow &row) { return std::pair(row.owner, row.line); });
    }
}

std::vector<BreakpointMark> ScriptDebugView::marks(std::string_view script) const {
    std::map<int, BreakpointMark> by_line;
    for (const auto &row : breakpoints_) {
        if (row.script != script) continue;
        auto &mark = by_line[row.line];
        const bool first = !mark.line;
        mark.line = row.line;
        (row.owner == Owner::Person ? mark.person : mark.agent) = true;
        mark.stops |= row.stops;
        mark.conditional = (first || mark.conditional) && !row.condition.empty(); // One that always stops is enough.
        mark.tip += (mark.tip.empty() ? "" : "\n") + std::string(row.owner == Owner::Person ? "Breakpoint" : "Breakpoint set over MCP") + (row.condition.empty() ? "" : " if " + row.condition) +
                    (row.use.empty() ? "" : ": " + row.use) + (row.why.empty() ? "" : "\n" + row.why);
    }
    std::vector<BreakpointMark> list;
    for (auto &[line, mark] : by_line) list.push_back(std::move(mark));
    return list;
}

Result<ScriptDebugView::Toggled> ScriptDebugView::toggle_breakpoint(EditorSession &session, std::string_view script, int line) {
    for (const auto &point : session.script_breakpoints(script).points)
        if (point.owner == Owner::Person && shown_line(point) == line) {
            remove(session, script, line, Owner::Person);
            return Toggled{false, line};
        }
    return set_condition(session, script, line, {});
}

Result<ScriptDebugView::Toggled> ScriptDebugView::set_condition(EditorSession &session, std::string_view script, int line, std::string condition) {
    if (!texts_.contains(script)) texts_.emplace(script, session.script_texts(script)); // Theirs from here on.
    const auto had = session.wanted_breakpoints(script, Owner::Person);
    auto wanted = had;
    // Those at the line become this one.
    std::set<int> at_line;
    for (const auto &point : session.script_breakpoints(script).points)
        if (point.owner == Owner::Person && shown_line(point) == line) at_line.insert(point.wanted.line);
    std::erase_if(wanted, [&](const auto &point) { return at_line.contains(point.line); });
    wanted.push_back({line, condition});
    auto set = session.set_script_breakpoints(script, wanted);
    if (!set) return set.error();
    if (!set.value().problem.empty()) return Toggled{true, line}; // It finds its place once the text can be read.
    const auto mine = std::ranges::find_if(set.value().points, [&](const auto &point) { return point.owner == Owner::Person && point.wanted == wanted.back(); });
    if (mine == set.value().points.end() || !mine->place.line) {
        const std::string why = mine == set.value().points.end() ? std::string("No breakpoint can be there") : breakpoint_why(*mine, true);
        (void)session.set_script_breakpoints(script, had);
        return fail(ErrorCode::InvalidArgument, why);
    }
    const int goes = mine->place.line;
    if (goes == line) return Toggled{true, line};
    // Kept at the line it stops at, so that it follows that one; one already there stays as it is.
    wanted.pop_back();
    const bool taken = std::ranges::any_of(set.value().points, [&](const auto &point) { return &point != &*mine && point.owner == Owner::Person && point.place.line == goes; });
    if (taken && !condition.empty()) // Asked for here: it takes the place of what is there.
        std::erase_if(wanted, [&](const auto &other) {
            return std::ranges::any_of(set.value().points, [&](const auto &point) { return point.owner == Owner::Person && point.wanted == other && point.place.line == goes; });
        });
    if (!taken || !condition.empty()) wanted.push_back({goes, std::move(condition)});
    (void)session.set_script_breakpoints(script, std::move(wanted));
    return Toggled{true, goes};
}

void ScriptDebugView::remove(EditorSession &session, std::string_view script, int line, Owner owner) {
    std::set<int> at_line;
    for (const auto &point : session.script_breakpoints(script).points)
        if (point.owner == owner && shown_line(point) == line) at_line.insert(point.wanted.line);
    auto wanted = session.wanted_breakpoints(script, owner);
    std::erase_if(wanted, [&](const auto &point) { return at_line.contains(point.line); });
    (void)session.set_script_breakpoints(script, std::move(wanted), owner); // Taking away never fails.
}

// ---- The stop ----

void ScriptDebugView::build_stop(const EditorSession &session) {
    ++builds_;
    message_.clear();
    frames_.clear();
    values_.clear();
    frame_ = 0;
    stopped_ = session.script_stop() != nullptr;
    // A place in a table's own order is another value after the script went on.
    std::erase_if(open_, [](const std::string &path) { return path.find("[#") != std::string::npos; });
    std::erase_if(shown_, [](const auto &entry) { return entry.first.find("[#") != std::string::npos; });
    if (!stopped_) {
        headline_.clear();
        where_.clear();
        older_ = more_frames_ = false;
        message_ = session.play_state() == PlayState::Editing ? "No script is stopped. Click beside a line's number in the Script Editor, or press F9 there, to set a breakpoint; then Play."
                   : session.play_state() == PlayState::Paused ? "The game is paused, and no script is stopped. Into runs the next tick up to its first script line."
                                                               : "No script is stopped. Break stops at the next line a script runs.";
        return;
    }
    const auto &stop = *session.script_stop();
    headline_ = "Stopped at " + session.script_stop_line();
    where_.clear();
    if (!stop.callback.empty()) where_ = "In " + one_line(stop.callback);
    if (stop.entity) {
        const auto view = session.scene().view(stop.entity);
        where_ += (where_.empty() ? "In a script of " : " of ") + std::string(view ? one_line(view->name()) : "an entity that is gone") + " (entity " + std::to_string(stop.entity) + ")";
    }
    const auto texts = session.script_texts(stop.script);
    older_ = texts.running && texts.running != texts.saved;
    const auto stack = session.script_debugger().stack(0, page);
    more_frames_ = stack && stack.value().more;
    if (stack)
        for (const auto &frame : stack.value().frames) {
            const std::string name = frame.function.empty() ? std::string("a function") : one_line(frame.function);
            DebugFrameRow row{name, frame.script, frame.line};
            row.text += frame.script.empty() ? "  (the engine's or Lua's own)" : "  " + bare(frame.script) + (frame.line ? ":" + std::to_string(frame.line) : "");
            if (frame.tail) row.text += "  (tail call)";
            frames_.push_back(std::move(row));
        }
    show_frame(session);
}

void ScriptDebugView::show_frame(const EditorSession &session) {
    std::string script, text;
    int line = 0;
    if (std::size_t(frame_) < frames_.size()) {
        script = frames_[std::size_t(frame_)].script;
        line = frames_[std::size_t(frame_)].line;
    }
    if (!script.empty()) {
        auto texts = session.script_texts(script);
        if (texts.running) text = std::move(*texts.running);
    }
    if (script != source_script_ || line != source_line_ || text != source_) ++source_revision_;
    source_script_ = std::move(script);
    source_ = std::move(text);
    source_line_ = line;
    build_values(session);
}

void ScriptDebugView::choose_frame(const EditorSession &session, int frame) {
    if (!stopped_ || frame < 0 || std::size_t(frame) >= frames_.size() || frames_[std::size_t(frame)].script.empty() || frame == frame_) return;
    frame_ = frame;
    show_frame(session);
}

void ScriptDebugView::toggle(const EditorSession &session, const std::string &path) {
    if (!open_.erase(path)) open_.insert(path);
    if (stopped_) build_values(session);
}

void ScriptDebugView::show_more(const EditorSession &session, const std::string &path) {
    auto &shown = shown_.try_emplace(path, page).first->second;
    shown += page;
    if (stopped_) build_values(session);
}

void ScriptDebugView::build_values(const EditorSession &session) {
    ++builds_;
    values_.clear();
    if (session.script_stop() && std::size_t(frame_) < frames_.size() && !frames_[std::size_t(frame_)].script.empty()) add_values(session, {}, 0);
}

void ScriptDebugView::add_values(const EditorSession &session, const std::string &path, int depth) {
    const auto known = shown_.find(path);
    const std::size_t wanted = known == shown_.end() ? page : known->second;
    std::size_t first = 0;
    bool more = true;
    while (more && first < wanted && values_.size() < most_rows) {
        auto part = session.script_debugger().children(frame_, path, first, std::min(wanted - first, scripting::max_debug_page));
        if (!part) {
            DebugValueRow row;
            row.kind = DebugValueRow::Kind::Problem;
            row.depth = depth;
            row.text = one_line(part.error().message);
            values_.push_back(std::move(row));
            return;
        }
        more = part.value().more;
        if (part.value().values.empty()) break;
        first += part.value().values.size();
        // `self` is open and long: the function's other locals are in front of it.
        auto &found = part.value().values;
        if (path.empty()) {
            const auto locals = std::ranges::find_if(found, [](const auto &value) { return value.kind != scripting::DebugValue::Kind::Local; });
            std::stable_partition(found.begin(), locals, [](const auto &value) { return value.name != "self"; });
        }
        for (const auto &value : found) {
            if (values_.size() >= most_rows) break;
            DebugValueRow row;
            row.depth = depth;
            row.name = value.kind == scripting::DebugValue::Kind::Globals ? "globals" : one_line(value.name);
            row.type = value.type;
            row.path = value.path;
            row.opens = value.opens;
            row.open = value.opens && open_.contains(value.path);
            std::string text = one_line(value.text);
            if (value.type == "string") text = "\"" + text + (value.cut ? "" : "\"");
            if (text.size() > row_text || value.cut) {
                row.whole = text + (value.cut ? "..." : "");
                text = std::string(remote::cut_text(text, row_text)) + "...";
            }
            row.text = std::move(text);
            const bool open = row.open;
            values_.push_back(std::move(row));
            if (open) add_values(session, value.path, depth + 1);
        }
    }
    if (!more && first <= wanted) return;
    DebugValueRow row;
    row.kind = DebugValueRow::Kind::More;
    row.depth = depth;
    row.path = path;
    row.text = values_.size() >= most_rows ? "More than can be shown at once: close something first" : "Show more: these are the first " + std::to_string(first);
    values_.push_back(std::move(row));
}

// ---- Between sessions ----

namespace {
std::string folder_text(const std::filesystem::path &folder) {
    std::error_code ec;
    auto whole = std::filesystem::weakly_canonical(folder, ec);
    if (ec) whole = folder.lexically_normal();
    const auto text = whole.generic_u8string();
    return {reinterpret_cast<const char *>(text.data()), text.size()};
}
std::vector<RememberedBreakpoints::At> persons(const EditorSession &session) {
    std::vector<RememberedBreakpoints::At> all;
    for (const auto &script : session.scripts_with_breakpoints())
        for (auto &point : session.wanted_breakpoints(script, Owner::Person)) all.push_back({script, std::move(point)});
    return all;
}
} // namespace

std::vector<RememberedBreakpoints::Project> RememberedBreakpoints::read() const {
    std::vector<Project> projects;
    std::error_code ec;
    if (!std::filesystem::exists(file_, ec)) return projects;
    const auto text = read_text_file(file_);
    if (!text) return projects;
    const auto lines = lines_of(text.value());
    if (lines.front() != "ENGINE_BREAKPOINTS 1") return projects;
    for (std::size_t i = 1; i < lines.size(); ++i) {
        std::istringstream line{std::string(lines[i])};
        std::string word;
        line >> word;
        if (word == "project") {
            Project project;
            if (line >> std::quoted(project.folder) && !project.folder.empty()) projects.push_back(std::move(project));
            else projects.push_back({}); // What follows belongs to no project.
        } else if (word == "at" && !projects.empty()) {
            At at;
            if (line >> std::quoted(at.script) >> at.point.line >> std::quoted(at.point.condition) && at.point.line > 0) projects.back().points.push_back(std::move(at));
        }
    }
    std::erase_if(projects, [](const Project &project) { return project.folder.empty(); });
    return projects;
}

std::vector<RememberedBreakpoints::At> RememberedBreakpoints::of(const std::filesystem::path &project) const {
    const auto folder = folder_text(project);
    for (auto &known : read())
        if (known.folder == folder) return known.points;
    return {};
}

std::map<std::string, std::string> RememberedBreakpoints::set_missing(EditorSession &session) {
    std::map<std::string, std::string> why;
    catalogue_ = session.catalogue_revision();
    std::map<std::string, std::vector<EditorSession::ScriptBreakpoint>> back;
    for (auto &at : std::exchange(missing_, {})) back[at.script].push_back(std::move(at.point));
    for (auto &[script, points] : back) {
        auto all = session.wanted_breakpoints(script, Owner::Person); // One given on the command line, for example.
        for (const auto &point : points)
            if (std::ranges::find(all, point) == all.end()) all.push_back(point);
        const auto set = session.set_script_breakpoints(script, std::move(all));
        if (set) continue;
        why[script] = set.error().message;
        for (auto &point : points) missing_.push_back({script, std::move(point)});
    }
    return why;
}

void RememberedBreakpoints::forget_missing() {
    write_ |= !missing_.empty();
    missing_.clear();
}

std::vector<std::string> RememberedBreakpoints::sync(EditorSession &session) {
    std::vector<std::string> said;
    if (file_.empty() || session.project().empty()) return said;
    if (project_ != session.project()) {
        project_ = session.project();
        missing_ = of(*project_);
        write_ = false;
        for (const auto &[script, why] : set_missing(session))
            said.push_back("The breakpoints in " + bare(script) + " are not set again: " + why + ". They are once the script is back; Remove All Breakpoints forgets them");
        kept_ = persons(session);
        seen_ = session.breakpoints_revision();
        return said;
    }
    if (!missing_.empty() && catalogue_ != session.catalogue_revision()) (void)set_missing(session); // A script may be back.
    if (seen_ == session.breakpoints_revision() && !write_) return said;
    seen_ = session.breakpoints_revision();
    auto now = persons(session);
    if (now == kept_ && !write_) return said;
    write_ = false;
    kept_ = std::move(now);
    // Read again first: another editor may have written its own project's meanwhile.
    auto projects = read();
    const auto folder = folder_text(*project_);
    std::erase_if(projects, [&](const Project &project) { return project.folder == folder; });
    Project mine{folder, kept_};
    mine.points.insert(mine.points.end(), missing_.begin(), missing_.end());
    if (!mine.points.empty()) projects.insert(projects.begin(), std::move(mine));
    if (projects.size() > limit) projects.resize(limit);
    std::ostringstream out;
    out << "ENGINE_BREAKPOINTS 1\n";
    for (const auto &project : projects) {
        out << "project " << std::quoted(project.folder) << '\n';
        for (const auto &[script, point] : project.points)
            if (point.condition.find('\n') == std::string::npos) out << "at " << std::quoted(script) << ' ' << point.line << ' ' << std::quoted(point.condition) << '\n';
    }
    if (const auto written = write_text_file(file_, out.str()); !written) said.push_back("Your breakpoints could not be remembered: " + written.error().message);
    return said;
}
} // namespace engine::editor
