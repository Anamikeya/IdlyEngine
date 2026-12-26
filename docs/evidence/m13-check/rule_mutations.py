"""Breaks the checker's rules, its knowledge of the API and the stub file one part at a time and sees which test fails for
it (slice 2b; mutations.py did the same for the parser). Works on copies in a scratch folder: the repository is only read.
The working build must be up to date (it lends its test objects and libraries).

    tools\\msvc.cmd python -I docs\\evidence\\m13-check\\rule_mutations.py <scratch folder>
"""
import ctypes, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002)  # No dialog for a crash.

repo = Path(__file__).resolve().parents[3]
build = repo / "build-m8-windows-msvc-release"
CHECK, API, STUB = "Engine/Scripting/src/script_check.cpp", "Engine/Scripting/src/api_model.cpp", "docs/lua/engine.lua"
sources = {f: (repo / f).read_text(encoding="utf-8") for f in (CHECK, API, STUB)}

# file, name, text to replace (must occur once), replacement
parts = [
    # What makes a type or a name uncertain.
    (CHECK, "two types are neither", "if (a.kind != b.kind || a.index != b.index) return unknown;", "if (a.kind != b.kind || a.index != b.index) return a;"),
    (CHECK, "nil and a type", "a.falsy = true;", "return unknown;"),
    (CHECK, "a or b keeps both", "return join(kept, b);", "return kept;"),
    (CHECK, "writes to a variable are joined", "made = join(made, written_type(writes_[static_cast<std::size_t>(at)]));", "made = written_type(writes_[static_cast<std::size_t>(at)]);"),
    (CHECK, "a scope ends", "visible_[local.name].pop_back();", ""),
    (CHECK, "repeat's condition sees its block", "case StmtKind::Repeat: resolve_block(stmt.block, stmt.condition); break;", "case StmtKind::Repeat: resolve_block(stmt.block); resolve(stmt.condition); break;"),
    (CHECK, "a local function sees itself", "add_fixed(locals_[static_cast<std::size_t>(declare(tree_.all(stmt.names)[0]))].variable, basic(Callable));\n\t\t\tresolve_function(stmt.function);",
     "resolve_function(stmt.function);\n\t\t\tadd_fixed(locals_[static_cast<std::size_t>(declare(tree_.all(stmt.names)[0]))].variable, basic(Callable));"),
    (CHECK, "a local's value is outside it", "for (const Id<Expr> value : values) resolve(value);\n\t\t\tstd::size_t i = 0;", "std::size_t i = 0;"),
    (CHECK, "_ENV", 'if (name == "_ENV") environment_replaced_ = true;\n\t\treturn index;', "return index;"),
    (CHECK, "load", 'if (name == "load") globals_unknown_ = true;', ""),
    (CHECK, "_G given away", '(use == Use::Value || stored(use))) note(globals_unknown_);', "false) note(globals_unknown_);"),
    (CHECK, "_G[k] =", "if (is_globals_table(expr.left)) note(globals_unknown_);", ""),
    (CHECK, "_G.name =", "if (is_globals_table(expr.left)) set_globals_.insert(name);\n\t\telse ", ""),
    (CHECK, "getmetatable", 'if (name == "getmetatable") metatables_reached_ = true;', ""),
    (CHECK, "an engine table given away", "if (type.is(Kind::Global)) open_owner(type.index);", ""),
    (CHECK, "the script's table given away", "if (type.is(Kind::Self) || type.is(Kind::Class)) note(class_open_);", ""),
    (CHECK, "self[k] =", "escape(base);\n\t\t\tif (is_globals_table", "if (is_globals_table"),
    (CHECK, "the class makes instances", "if (type.is(Kind::Class)) note(class_given_away_);", ""),
    (CHECK, "Class.__index = Class makes none", '&& type(values[i]).is(Kind::Class)) note(class_open_);', "&& false) note(class_open_);"),
    (CHECK, "a method in another's field", "visit(values[i], Use::Value);\n\t\t\t}\n\t\t\tbreak;", "visit(values[i], Use::Harmless);\n\t\t\t}\n\t\t\tbreak;"),
    (CHECK, "a method in a variable", "\t\t\thand_on(value);\n", ""),
    (CHECK, "a method in a table", "escape(type(id));\n\t\t\thand_on(id);", "escape(type(id));"),
    (CHECK, "a method, or something else", "hand_on(expr.left);", ""),
    (CHECK, "a method called with another self", "if (const Type base = type(callee.left); base.is(Kind::Self) || base.is(Kind::Class)) strange_self(name);", "{}"),
    (CHECK, "a field may be nil still", "made.falsy = true; // Where", "{} // Where"),
    (CHECK, "a field that is only false", "if (!found->second.filled && !found->second.property) return unknown;", ""),
    (CHECK, "properties assigned", 'if (of_class && name == "properties") resolve_properties(value);', ""),
    (CHECK, "properties among a call's results", '} else if (expr.kind != ExprKind::Name && field_name(expr) == "properties" && is_class_local(expr.left)) {', "} else if (false) {"),
    (CHECK, "properties changed later", 'if (field_name(expr) == "properties" && is_class_local(expr.left)) class_open_ = true;', ""),
    (CHECK, "asked through another name", "changed_ |= asked != now;", ""),
    (CHECK, "asked through a variable assigned to", ".type, into->asked);", ".type, Use::Stored);"),
    (CHECK, "asked through a field", "field_asked(field_name(tree_[targets[i]])));", "Use::Stored);"),
    (CHECK, "nil asked through a variable", "asks_presence(use) || asked == Use::StoredPresence ? Use::StoredPresence : Use::StoredTruth", "Use::StoredTruth"),
    (CHECK, "slips only, for Lua's tables", ": slip_of(in, name);\n\t\t\tif (nearest.empty()) return;", ": nearest;\n\t\t\tif (nearest.empty()) return;"),
    (CHECK, "words that look like slips", "name.size() < 3 || std::ranges::find(likely_additions, full) != std::end(likely_additions)", "false"),
    (CHECK, "names of three letters", "slip(name, known) && (name.size() > 3 || name.size() >= known.size())", "slip(name, known)"),
    (CHECK, "a required script adds to Lua's tables", "if (requires_) return;", ""),
    (CHECK, "a required script adds near names", "} else if (requires_ && of.kind != Owner::Kind::Shape) {", "} else if (false) {"),
    (CHECK, "a name set on an engine table", "change_member(base.index, name);\n\t\t} else if (base.is(Kind::Value))", "} else if (base.is(Kind::Value))"),
    (CHECK, "a method set on a value", "(member && member->kind == Member::Kind::Function)", "false"),
    (CHECK, "a list that was changed", "if (type.is(Kind::Array)) note(arrays_open_);", ""),
    (CHECK, "a RaycastHit given away", "if (type.is(Kind::Value) && owner(type.index).kind == Owner::Kind::Shape) open_owner(type.index);", ""),
    (CHECK, "asked whether it is there: a global", "if (test) tested_globals_.insert(name);", ""),
    (CHECK, "asked whether it is there: a member", "tested_members_.emplace(in, std::string(name));", "{}"),
    (CHECK, "asked whether it is there: self", "if (!reporting_ && test) ask(tested_fields_.emplace(name, Use::Stored).first->second, use);", ""),
    (CHECK, "asked for its type", 'if (lua == "type" || lua == "math.type") doubt(arguments[i]);', ""),
    (CHECK, "a yes or no one letter off", "if (asks_presence(use) || (asks_truth(use) && !nearly_a_value(in, name))) return;", "if (asks(use)) return;"),
    (CHECK, "a callback the script calls itself", "if (mentioned_.contains(name) || !engine_runs()) return unknown;", "if (!engine_runs()) return unknown;"),
    (CHECK, "the class is replaced", "if (is_class_local(target)) class_replaced_ = true;", ""),
    (CHECK, "a key that is worked out", "if (field.kind == TableField::Kind::Keyed) class_open_ = true;", ""),
    (CHECK, "a callback of a script's own objects", "if (mentioned_.contains(name) || !engine_runs()) return unknown;", "if (mentioned_.contains(name)) return unknown;"),
    (CHECK, "the entity of a script's own objects", "if (entity ? !engine_runs() : class_open_) return unknown;", "if (!entity && class_open_) return unknown;"),
    (CHECK, "properties that are worked out", "if (tree_[table].kind != ExprKind::Table) {\n\t\t\tclass_open_ = true;", "if (tree_[table].kind != ExprKind::Table) {"),
    (CHECK, "a number property holds any number", "made.basic |= Number;\n\t\t\treturn made.is(Kind::Basic)", "made.basic |= 0;\n\t\t\treturn made.is(Kind::Basic)"),
    (CHECK, "another script's functions", "if (written.owners[0] == api_.script) return unknown;", ""),
    (CHECK, "how many arguments a call gives", "if (last.kind == ExprKind::Vararg) return -1;", "if (last.kind == ExprKind::Vararg) return count;"),
    (CHECK, "Lua's functions of many results", "function(called.index).result_count < 0) return -1;", "function(called.index).result_count < 0) return count;"),
    (CHECK, "nil or false for what may be left out", "if (optional && (expr.kind == ExprKind::False || given.is(Kind::Nil))) return;", ""),
    (CHECK, "a required script adds to types", 'if (name == "require") requires_ = true;', ""),
    (CHECK, "a module has no callbacks", "if (class_given_away_ || (!engine_runs() && !mentioned_.contains(\"entity\"))) return;", ""),
    (CHECK, "hints only where the engine calls", "if (!has_callback_) return;", ""),
    (CHECK, "a callback's near name used elsewhere", "|| mentioned_.contains(made.name)) continue;", ") continue;"),
    (CHECK, "both the callback and its near name", "if (std::ranges::none_of(definitions_, [&](const Definition& d) { return d.name == callback; }))", ""),
    (CHECK, "words near short callbacks", "if (callback.size() >= 8 && distance", "if (callback.size() >= 4 && distance"),
    (CHECK, "a function that does not use its self", "if (!self.indexed || self.asked != Use::Stored) return;", ""),
    (CHECK, "inside pcall(function() end)", "caught_ > 0 ||", ""),
    (CHECK, "entity.damage(entity, 5)", "given = given.subspan(1);", ""),
    # The rules.
    (CHECK, "rule: members", 'add(field_offset(expr), "undefined-field", message + did_you_mean(suggestion), suggestion);', ""),
    (CHECK, "rule: read-only", "if (member.read_only) {", "if (false) {"),
    (CHECK, "rule: a field set to another type", "if (nothing || !fits(member.type, given))", "if (nothing)"),
    (CHECK, "rule: a field set to nil", "if (nothing || !fits(member.type, given))", "if (!fits(member.type, given))"),
    (CHECK, "rule: too few arguments", "if (count >= 0 && count < static_cast<int>(required) && !constructor) {", "if (false) {"),
    (CHECK, "rule: too few for a constructor", "if (!fitting && count >= 0", "if (false && count >= 0"),
    (CHECK, "rule: too many arguments", "if (!signature.vararg && sure > params.size()) {", "if (false) {"),
    (CHECK, "rule: argument types", "if (expr.kind != ExprKind::Nil && fits(param.type, given)) return;", "return;"),
    (CHECK, "rule: nil for an argument", "if (expr.kind != ExprKind::Nil && fits(param.type, given)) return;", "if (fits(param.type, given)) return;"),
    (CHECK, "rule: : for .", "if (by_colon && !of.method) {", "if (false) {"),
    (CHECK, "rule: . for :", "if (wrong)\n", "if (false)\n"),
    (CHECK, "rule: . for : on its own function", "return report_own_call(callee, arguments, place);", "return;"),
    (CHECK, "rule: a field is called", "if (called.is(Kind::Basic) || called.is(Kind::Value))\n", "if (false)\n"),
    (CHECK, "rule: globals", "report_global(id, name);\n\t}", "}"),
    (CHECK, "rule: callbacks", "if (has_class()) report_callbacks();", ""),
    (CHECK, "rule: unset fields", "if (reporting_ && !test) report_unset(expr, name);", ""),
    (CHECK, "rule: project names", "return report_name(param.type.names, tree_.string(expr), expr.span.begin);", "return;"),
    (CHECK, "rule: number has no fields", "if (reporting_ && base.only(Boolean | Number)) report_no_fields(expr, base, name);", ""),
    # Around them.
    (CHECK, "the nearest name", "if (found < best_ ||", "if (found <= best_ ||"),
    (CHECK, "2 * Vec3", 'return made.is(Kind::Unknown) && a.only(Number) ? operated(b, "mul", a) : made;', "return made;"),
    (CHECK, "the order of findings", "std::ranges::stable_sort(found_, {}, [](const auto& f) { return f.first; });", ""),
    (CHECK, "silencing one code", "found->second.empty() || names(found->second, finding.code)", "true"),
    (CHECK, "silencing the line below", "tree_.place(comment.span.begin).line + 1;", "tree_.place(comment.span.begin).line;"),
    (CHECK, "far too slow", "bool moving = true;", "for (volatile int i = 0; i < 30'000'000; ++i) {}\n\t\tbool moving = true;"),
    # What is known of Lua's libraries and of the engine.
    (API, "Lua's table: a result's type", "abs=n", "abs=i"),
    (API, "Lua's table: how many results", "gsub=*s", "gsub=s"),
    (API, "Lua's table: a name too many", "acos=f", "acos=f acosh=f"),
    (API, "Lua's table: a name missing", " ult=b", ""),
    (API, "a parameter that can be left out", "param.optional = take(rest, '?');\n\t\t\t\tparam.type", "take(rest, '?');\n\t\t\t\tparam.type"),
    (API, "Read only", 'member.read_only = trimmed(rest).starts_with("Read only");', ""),
    (STUB, "stub: a type too narrow", "---@param seconds number\nfunction engine.game.add_time", "---@param seconds integer\nfunction engine.game.add_time"),
    (STUB, "stub: a type too wide", "---@param points integer\n", "---@param points number\n"),
    (STUB, "stub: a result's type", "---@return integer\nfunction engine.game.score", "---@return string\nfunction engine.game.score"),
    (STUB, "stub: a result that may be nil", "---@return Entity?\nfunction engine.find", "---@return Entity\nfunction engine.find"),
    (STUB, "stub: a result that is never nil", "---@return integer\nfunction engine.game.score", "---@return integer?\nfunction engine.game.score"),
    (STUB, "stub: needed, though it is optional", "---@param message? string", "---@param message string"),
    (STUB, "stub: optional, though it is needed", "---@param message string", "---@param message? string"),
    (STUB, "stub: a field that cannot be set", "---@field name string Read only.", "---@field name string"),
    (STUB, "stub: a field that can be set", "---@field scale Vec3 Relative", "---@field scale Vec3 Read only. Relative"),
    (STUB, "stub: an operator that is not there", "---@operator mul(Quat): Quat", "---@operator mul(Quat): Quat\n---@operator add(Quat): Quat"),
    (STUB, "stub: an operator missing", "---@operator unm: Vec3\n", ""),
]


def commands(target):
    return subprocess.run(["ninja", "-C", str(build), "-t", "commands", target], capture_output=True, text=True, check=True).stdout.splitlines()


stub_commands = commands("script_stub_tests")
compile_lines = {}
for file in ("script_check.cpp", "api_model.cpp", "engine_stub.cpp"):
    line = next(c for c in stub_commands if file + ".obj" in c and " -c " in c)
    compile_lines[file] = re.search(r"\S*cl\.exe.*", line, re.I).group(0)
objects = {t: next(build.rglob(t + ".cpp.obj")) for t in ("script_check_tests", "script_stub_tests")}
# The libraries of the stub test hold those of the other.
link = next(c for c in stub_commands if "/out:bin\\script_stub_tests.exe" in c.lower())
libraries = [str(build / l) if (build / l).exists() else l for l in dict.fromkeys(re.findall(r"\S+\.lib", link))
             if "implib" not in l.lower()]


def embedded(text):
    numbers = ",".join(str(b) for b in text.encode())
    return ("#include <string_view>\nnamespace engine::scripting::check {\nstatic constexpr unsigned char bytes[] = {" + numbers +
            "};\nextern const std::string_view embedded_stub;\nconst std::string_view embedded_stub(reinterpret_cast<const char*>(bytes), sizeof(bytes));\n}\n")


def run(job):
    number, (file, name, old, new) = job
    source = sources[file]
    if file != STUB and source.count(old) != 1:
        return name, f"THE TEXT TO REPLACE OCCURS {source.count(old)} TIMES"
    text = source.replace(old, new, 1)
    if text == source:
        return name, "NOTHING REPLACED"
    folder = Path(sys.argv[1]) / f"r{number}"
    folder.mkdir(parents=True, exist_ok=True)
    cpp = "engine_stub.cpp" if file == STUB else Path(file).name
    (folder / cpp).write_text(embedded(text) if file == STUB else text, encoding="utf-8")
    line = re.sub(r"/Fo\S+", "/Fochanged.obj", compile_lines[cpp])
    line = re.sub(r"/Fd\S+", "/Fdx.pdb", line)
    line = re.sub(r"\S+" + re.escape(cpp) + "$", cpp, line.strip())
    made = subprocess.run(line, cwd=folder, capture_output=True, text=True)
    if made.returncode:
        return name, "DOES NOT COMPILE: " + made.stdout[-300:]
    test = "script_check_tests" if file == CHECK else "script_stub_tests"
    made = subprocess.run(["link", "/nologo", "/OUT:t.exe", "changed.obj", str(objects[test]), *libraries], cwd=folder, capture_output=True, text=True)
    if made.returncode:
        return name, "DOES NOT LINK: " + made.stdout[-300:]
    try:
        out = subprocess.run([str(folder / "t.exe")], cwd=folder, capture_output=True, text=True, errors="replace", timeout=120)
    except subprocess.TimeoutExpired:
        return name, "hangs (killed after 120 s)"
    failed = re.findall(r"\[FAIL\] (\w+)", out.stdout + out.stderr)
    if file == STUB:  # That the library holds the file as it is: always broken here.
        failed = [f for f in failed if f != "the_checker_holds_the_stub_file_and_reads_all_of_it"]
    if failed:
        return name, "fails: " + ", ".join(failed)
    return name, "ends with an error" if out.returncode and file != STUB else "NOT NOTICED"


jobs = list(enumerate(parts))
with ThreadPoolExecutor(8) as pool:
    results = list(pool.map(run, jobs))
for name, result in results:
    print(f"{name:42} {result}")
print(f"{sum(r.startswith(('fails', 'hangs', 'ends')) for _, r in results)} of {len(results)} noticed")
