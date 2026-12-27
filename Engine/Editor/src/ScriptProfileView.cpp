#include <engine/editor/ScriptProfileView.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <system_error>

namespace engine::editor {
namespace {
using scripting::CallCost;
using scripting::ScriptProfile;
using std::chrono::nanoseconds;

constexpr std::size_t at(ScriptColumn column) { return std::size_t(column); }
double ms(nanoseconds time) { return double(time.count()) / 1e6; }
std::string number(double value, int decimals) {
    char text[64];
    const auto done = std::to_chars(text, text + sizeof text, value, std::chars_format::fixed, decimals);
    return done.ec == std::errc{} ? std::string(text, done.ptr) : std::string("-");
}
// 1234567 -> "1,234,567".
std::string grouped(std::uint64_t value) {
    std::string text = std::to_string(value);
    for (int i = int(text.size()) - 3; i > 0; i -= 3) text.insert(std::size_t(i), ",");
    return text;
}
std::string counted(std::uint64_t value, const char *one, const char *many) { return grouped(value) + ' ' + (value == 1 ? one : many); }
// A mean count: whole from 100 on, and whenever its decimals would only say zero.
std::string mean(double value) {
    const double whole = std::round(value);
    return value >= 100 || std::abs(value - whole) < (value < 1 ? 0.005 : 0.05) ? grouped(std::uint64_t(whole)) : number(value, value < 1 ? 2 : 1);
}

void set(ScriptCostRow &row, ScriptColumn column, double value, std::string text) {
    row.values[at(column)] = value;
    row.texts[at(column)] = std::move(text);
}
void set_name(ScriptCostRow &row, std::string name) { row.texts[at(ScriptColumn::Name)] = std::move(name); }
// The numbers of a cost inside `ticks` ticks, in which all scripts together took `all`.
void set_cost(ScriptCostRow &row, const CallCost &cost, std::uint64_t ticks, nanoseconds all) {
    row.cost = cost;
    const double each = ticks ? 1.0 / double(ticks) : 0;
    const double calls = double(cost.calls) * each, own = ms(cost.own.time) * each, total = ms(cost.total.time) * each, longest = ms(cost.longest);
    const double share = all.count() > 0 ? 100.0 * double(cost.own.time.count()) / double(all.count()) : 0;
    const double instructions = double(cost.own.instructions) * each, kilobytes = double(cost.own.allocated) / 1024 * each;
    set(row, ScriptColumn::Calls, calls, mean(calls));
    set(row, ScriptColumn::Own, own, number(own, 3));
    set(row, ScriptColumn::Total, total, number(total, 3));
    set(row, ScriptColumn::Longest, longest, number(longest, 3) + (cost.longest_freed ? "*" : ""));
    set(row, ScriptColumn::Share, share, number(share, 1));
    set(row, ScriptColumn::Instructions, instructions, (row.about ? "~" : "") + mean(instructions));
    set(row, ScriptColumn::Memory, kilobytes, number(kilobytes, 1));
    set(row, ScriptColumn::Skipped, double(cost.skipped), grouped(cost.skipped));
    set(row, ScriptColumn::Errors, double(cost.failures), grouped(cost.failures));
}
// What decides which instances are the heaviest: the column sorted by when it is a cost, else own time.
scripting::CostWeight weight(ScriptColumn column) {
    switch (column) {
    case ScriptColumn::Calls: return [](const CallCost &c) { return double(c.calls); };
    case ScriptColumn::Total: return [](const CallCost &c) { return double(c.total.time.count()); };
    case ScriptColumn::Longest: return [](const CallCost &c) { return double(c.longest.count()); };
    case ScriptColumn::Instructions: return [](const CallCost &c) { return double(c.own.instructions); };
    case ScriptColumn::Memory: return [](const CallCost &c) { return double(c.own.allocated); };
    case ScriptColumn::Skipped: return [](const CallCost &c) { return double(c.skipped); };
    case ScriptColumn::Errors: return [](const CallCost &c) { return double(c.failures); };
    default: return [](const CallCost &c) { return double(c.own.time.count()); };
    }
}
void order(std::vector<ScriptCostRow>::iterator first, std::vector<ScriptCostRow>::iterator last, ScriptColumn column, bool descending) {
    std::stable_sort(first, last, [&](const ScriptCostRow &a, const ScriptCostRow &b) {
        if (a.outside != b.outside) return b.outside; // on_stop is none of the ticks', so it comes last either way.
        const auto &one = descending ? b : a, &other = descending ? a : b;
        return column == ScriptColumn::Name ? one.texts[at(column)] < other.texts[at(column)] : one.values[at(column)] < other.values[at(column)];
    });
}
std::string instance_name(const std::string &name, EntityId entity) {
    return name.empty() ? "Entity " + std::to_string(entity) : name + " (" + std::to_string(entity) + ")";
}
// A script's cost in the report's last ticks, which of them count (a hot reload's earlier ones do not), and their time.
struct Window {
    CallCost cost;
    std::uint64_t ticks = 0;
    nanoseconds all{0};
};
Window window_of(const scripting::ScriptCosts &costs, const ScriptProfile &script) {
    Window window{script.recent_sum};
    for (std::size_t i = 0; i < costs.recent.size(); ++i) {
        if (script.restarts && costs.recent[i].tick <= script.restarted_tick) continue;
        ++window.ticks;
        window.all += costs.recent[i].time;
    }
    return window;
}
} // namespace

std::string ScriptProfileView::short_name(std::string_view script) const {
    constexpr std::string_view game = "/Game/";
    const auto last = [](std::string_view name) { return name.substr(name.rfind('/') + 1); }; // npos + 1 is 0.
    if (std::ranges::count_if(report_.costs.scripts, [&](const ScriptProfile &other) { return last(other.script) == last(script); }) < 2) return std::string(last(script));
    return std::string(script.starts_with(game) ? script.substr(game.size()) : script);
}

bool ScriptProfileView::update(const EditorSession &session, double now) {
    const auto state = session.play_state();
    const bool another = !asked_ || session.script_run() != report_.run || state != report_.state;
    // What is stale is made from new numbers while there are any: a script's entities are asked for as its row is made.
    const bool due = state != PlayState::Editing && (stale_ || now - asked_at_ >= refresh_seconds || now < asked_at_);
    if (another || due) {
        report_ = session.script_report(scripting::CostsScope{scripting::max_recorded_ticks, false, graph_script_, recent_, false});
        asked_ = stale_ = true;
        asked_at_ = now;
        ++refreshes_;
    }
    if (stale_) build(session);
    stale_ = false;
    return another || due;
}
void ScriptProfileView::set_recent(bool on) {
    if (recent_ != on) recent_ = on, stale_ = true, asked_ = false;
}
void ScriptProfileView::sort(ScriptColumn column, bool descending) {
    if (column_ == column && descending_ == descending) return;
    column_ = column;
    descending_ = descending;
    stale_ = true;
}
void ScriptProfileView::toggle(const std::string &script) {
    choice_made_ = stale_ = true;
    asked_ = false; // The graph's ticks are another script's.
    if (open_.erase(script)) {
        if (graph_script_ == script) graph_script_.clear();
    } else {
        open_.insert(script);
        graph_script_ = script;
    }
}

void ScriptProfileView::build(const EditorSession &session) {
    rows_.clear();
    graph_.clear();
    for (auto *text : {&graph_label_, &message_, &headline_, &run_line_, &ticks_line_, &note_}) text->clear();
    const auto &costs = report_.costs;
    if (!report_.run) message_ = "Nothing has been played yet. Press Play or Simulate: what each script costs is recorded from the start, and stays here after Stop.";
    else if (!report_.scripts) message_ = "No entity of the scene that was played has a script.";
    else if (!costs.recording) message_ = "This run is not recorded: the editor was started for a timed run (--perf-run) without --perf-scripts.";
    if (!message_.empty()) return;

    // The time of the ticks and its parts, over the run or its last ticks.
    std::uint64_t ticks = costs.ticks;
    nanoseconds all = costs.tick.time, applying = costs.applying.time, loading{0}, rest = costs.rest.time;
    for (const auto &script : costs.scripts) loading += script.loading.own.time;
    if (recent_) {
        ticks = costs.recent.size();
        all = applying = loading = rest = {};
        for (const auto &tick : costs.recent) all += tick.time, applying += tick.applying, loading += tick.loading, rest += tick.rest;
    }
    // A second of ticks tells enough to choose from; a run that is over has no more to come.
    if (!choice_made_ && !recent_ && (costs.ticks >= 60 || (costs.ticks && report_.state == PlayState::Editing))) {
        const auto costliest = std::ranges::max_element(costs.scripts, {}, [](const ScriptProfile &s) { return s.in_ticks().own.time; });
        if (costliest != costs.scripts.end()) toggle(costliest->script);
    }

    std::vector<ScriptCostRow> scripts;
    scripts.reserve(costs.scripts.size());
    for (const auto &script : costs.scripts) {
        ScriptCostRow &row = scripts.emplace_back();
        row.script = script.script;
        row.about = script.about;
        row.restarts = script.restarts;
        row.restarted_tick = script.restarted_tick;
        row.open = !recent_ && open_.contains(script.script);
        set_name(row, short_name(script.script) + (script.restarts ? " (reloaded)" : ""));
        set(row, ScriptColumn::Instances, double(script.instances), grouped(script.instances));
        if (recent_) {
            const auto window = window_of(costs, script);
            set_cost(row, window.cost, window.ticks, window.all);
        } else
            set_cost(row, script.in_ticks(), script.ticks, script.tick_time);
    }
    order(scripts.begin(), scripts.end(), column_, descending_);
    rows_.reserve(scripts.size() + 16);
    for (auto &row : scripts) {
        const bool open = row.open;
        const auto name = row.script;
        rows_.push_back(std::move(row));
        if (open) add_children(session, *std::ranges::find(costs.scripts, name, &ScriptProfile::script));
    }
    const auto part = [&](const char *name, nanoseconds time) {
        ScriptCostRow &row = rows_.emplace_back();
        row.kind = ScriptCostRow::Kind::Part;
        set_name(row, name);
        const double own = ticks ? ms(time) / double(ticks) : 0, share = all.count() > 0 ? 100.0 * double(time.count()) / double(all.count()) : 0;
        set(row, ScriptColumn::Own, own, number(own, 3));
        set(row, ScriptColumn::Share, share, number(share, 1));
    };
    part("Applying changes", applying);
    part("Loading for spawns", loading);
    part("Unexplained rest", rest);
    build_lines(session, ticks, all);
    build_graph();
}

void ScriptProfileView::add_children(const EditorSession &session, const ScriptProfile &script) {
    const auto child = [&](ScriptCostRow::Kind kind, std::string name) -> ScriptCostRow & {
        ScriptCostRow &row = rows_.emplace_back();
        row.kind = kind;
        row.script = script.script;
        row.about = script.about;
        set_name(row, std::move(name));
        return row;
    };
    const auto sorted_from = [&](std::size_t first) { order(rows_.begin() + std::ptrdiff_t(first), rows_.end(), column_, descending_); };

    std::size_t first = rows_.size();
    for (const auto &callback : script.callbacks) {
        ScriptCostRow &row = child(ScriptCostRow::Kind::Callback, callback.callback);
        row.outside = callback.callback == "on_stop";
        set_cost(row, callback.cost, script.ticks, script.tick_time);
        if (row.outside) // Means a tick and a share of the ticks would say something that is not so.
            for (const auto column : {ScriptColumn::Calls, ScriptColumn::Own, ScriptColumn::Total, ScriptColumn::Share, ScriptColumn::Instructions, ScriptColumn::Memory}) set(row, column, 0, {});
    }
    sorted_from(first);

    const auto instances = session.heaviest_script_instances(script.script, shown_instances, weight(column_));
    const auto shown = instances.size();
    first = rows_.size();
    for (const auto &instance : instances) {
        auto name = session.script_instance_name(instance.entity);
        ScriptCostRow &row = child(ScriptCostRow::Kind::Instance, instance_name(name, instance.entity));
        row.entity = instance.entity;
        row.entity_name = std::move(name);
        set_cost(row, instance.cost, script.ticks, script.tick_time);
    }
    sorted_from(first);
    if (script.instances > shown) child(ScriptCostRow::Kind::More, "and " + grouped(script.instances - shown) + " more");
    if (script.removed_instances) set_cost(child(ScriptCostRow::Kind::Removed, grouped(script.removed_instances) + " removed"), script.removed, script.ticks, script.tick_time);
}

void ScriptProfileView::build_lines(const EditorSession &session, std::uint64_t ticks, nanoseconds all) {
    const auto &costs = report_.costs;
    const std::string scene = report_.scene.empty() ? "an unsaved scene" : report_.scene;
    run_line_ = "Run " + std::to_string(report_.run) + (report_.state == PlayState::Playing ? ", playing " : report_.state == PlayState::Paused ? ", paused in " : ", over: ") + scene + ", " +
                counted(costs.ticks, "tick", "ticks");
    if (report_.scene_loads) run_line_ += ", the last of " + std::to_string(report_.scene_loads + 1) + " scenes";

    std::uint64_t longest = costs.longest_tick, heaviest = costs.heaviest_tick, used = costs.heaviest_budget_used;
    nanoseconds longest_time = costs.longest_time, loading{0};
    if (recent_) {
        longest = heaviest = used = 0;
        longest_time = {};
        for (const auto &tick : costs.recent) {
            if (tick.time > longest_time) longest_time = tick.time, longest = tick.tick;
            if (tick.budget_used > used) used = tick.budget_used, heaviest = tick.tick;
        }
    }
    for (const auto &script : costs.scripts) loading += script.loading_apart.own.time;
    ticks_line_ = "All scripts " + number(ticks ? ms(all) / double(ticks) : 0, 3) + " ms a tick; longest " + number(ms(longest_time), 3) + " ms (tick " + std::to_string(longest) + ").";
    if (report_.limits.instructions_per_tick)
        ticks_line_ += " Heaviest tick: " + number(100.0 * double(used) / double(report_.limits.instructions_per_tick), 1) + " % of its budget (tick " + std::to_string(heaviest) + ").";
    ticks_line_ += " Memory " + number(double(report_.memory) / 1048576, 1) + " of " + number(double(report_.limits.memory_bytes) / 1048576, 0) + " MB.";
    ticks_line_ += " Outside the ticks: loading " + number(ms(loading), 1) + " ms, on_stop " + number(ms(costs.stopping.time), 1) + " ms.";

    // By own time, whatever the table is sorted by.
    const ScriptProfile *costliest = nullptr;
    Window cost;
    for (const auto &script : costs.scripts) {
        const Window one = recent_ ? window_of(costs, script) : Window{script.in_ticks(), script.ticks, script.tick_time};
        if (one.cost.own.time.count() > 0 && (!costliest || one.cost.own.time > cost.cost.own.time)) costliest = &script, cost = one;
    }
    if (costliest) {
        headline_ = "Costliest: " + short_name(costliest->script) + ", " + number(cost.all.count() ? 100.0 * double(cost.cost.own.time.count()) / double(cost.all.count()) : 0, 1) + " % of the scripts' time";
        if (!recent_) {
            const scripting::CallbackProfile *callback = nullptr;
            for (const auto &c : costliest->callbacks)
                if (c.callback != "on_stop" && (!callback || c.cost.own.time > callback->cost.own.time)) callback = &c;
            if (callback) headline_ += ", most in " + callback->callback;
            for (const auto &instance : session.heaviest_script_instances(costliest->script, 1, weight(ScriptColumn::Own)))
                headline_ += ", most for " + instance_name(session.script_instance_name(instance.entity), instance.entity);
        }
    }
    if (costs.other_instances || costs.others.calls)
        note_ = "Past " + grouped(scripting::max_recorded_instances) + " living instances, new ones are in their scripts' rows only (" + grouped(costs.other_instances) + " now).";
}

void ScriptProfileView::build_graph() {
    const auto &costs = report_.costs;
    const auto script = std::ranges::find(costs.scripts, graph_script_, &ScriptProfile::script);
    const bool one = !graph_script_.empty() && script != costs.scripts.end() && script->recent.size() == costs.recent.size();
    float top = 0;
    graph_.reserve(costs.recent.size());
    for (std::size_t i = 0; i < costs.recent.size(); ++i) {
        graph_.push_back(float(ms(one ? script->recent[i].own.time : costs.recent[i].time)));
        top = std::max(top, graph_.back());
    }
    graph_label_ = (one ? short_name(graph_script_) : std::string("All scripts")) + ", last " + counted(costs.recent.size(), "tick", "ticks") + ": at most " + number(top, 3) + " ms";
}

std::string script_row_tip(const ScriptCostRow &row) {
    using Kind = ScriptCostRow::Kind;
    if (row.kind == Kind::Part) {
        const auto &name = row.texts[at(ScriptColumn::Name)];
        if (name.starts_with("Applying")) return "Putting what scripts changed into the scene.";
        if (name.starts_with("Loading")) return "Running a script's top level for an entity spawned during a tick.";
        return "Time of the ticks that belongs to no row: the engine's work around the calls.";
    }
    if (row.kind == Kind::More) return "Only the heaviest have a row. The MCP tool script_profile lists all of them.";
    std::string tip = row.kind == Kind::Instance ? row.texts[at(ScriptColumn::Name)] + "\nClick to select this entity." : row.kind == Kind::Removed ? "Instances that are gone, together." : row.script + "\nClick to open the script.";
    if (row.outside) tip += "\nOutside the ticks: " + counted(row.cost.calls, "call", "calls") + ", " + number(ms(row.cost.own.time), 3) + " ms.";
    else tip += '\n' + counted(row.cost.calls, "call", "calls") + ", " + number(ms(row.cost.own.time), 1) + " ms of its own in all.";
    if (row.cost.calls) tip += "\nThe longest call was in tick " + std::to_string(row.cost.longest_tick) + '.';
    if (row.cost.longest_freed) tip += "\n* Memory was cleared in it: its time may include that.";
    if (row.cost.freeing) tip += "\nMemory was cleared in " + counted(row.cost.freeing, "call", "calls") + " in all.";
    if (row.about) tip += "\n~ It uses coroutines, whose instructions are counted in steps of 1,000.";
    if (row.restarts) tip += "\nSaved while it ran: the numbers begin after tick " + std::to_string(row.restarted_tick) + '.';
    return tip;
}
const char *script_column_title(ScriptColumn column) {
    constexpr const char *titles[script_columns] = {"Script", "Count", "Calls", "Own ms", "Total ms", "Longest", "Share %", "Instr.", "KB", "Skipped", "Errors"};
    return titles[at(column)];
}
const char *script_column_tip(ScriptColumn column) {
    constexpr const char *tips[script_columns] = {
        "Click a script to open it, its arrow to see its callbacks and heaviest instances, and an instance to select it.",
        "Living instances.",
        "Calls a tick.",
        "Milliseconds a tick, without the loading and applying done inside its calls, which have rows of their own.",
        "Milliseconds a tick, with the loading and applying done inside its calls.",
        "The longest single call, in milliseconds. * Memory was cleared in that call: its time may include that.",
        "Own time, of the time all scripts took in the ticks.",
        "Lua instructions a tick. They repeat exactly when the run does, but they are not time: a raycast or a spawn takes time and hardly any.\n~ Not exact: it uses coroutines.",
        "Kilobytes allocated a tick.",
        "Calls not made, because the tick's budget was spent.",
        "Calls that ended in an error.",
    };
    return tips[at(column)];
}
} // namespace engine::editor
