"""Breaks what shows the checker's findings one part at a time and sees which test fails for it (slice 2c; mutations.py and
rule_mutations.py did the same for the parser and the rules). Works on copies in a scratch folder: the repository is only
read. The working build must be up to date: each broken file is compiled alone and linked before the libraries it came from.

    tools\\msvc.cmd python -I docs\\evidence\\m13-check\\shown_mutations.py <scratch folder>
"""
import ctypes, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002)  # No dialog for a crash.
repo = Path(__file__).resolve().parents[3]
build = repo / "build-m8-windows-msvc-release"
SESSION, VIEW, REMOTE = "Engine/Editor/src/EditorSession.cpp", "Engine/Editor/src/ScriptCheckView.cpp", "Engine/Editor/src/RemoteTools.cpp"
NAMES, COOK = "Engine/Package/src/script_names.cpp", "Engine/Package/src/cook.cpp"
SCRIPT, TOOLS, PACK, PANEL = "editor_script_tests", "editor_remote_tests", "package_tests", "editor_package_tests"
cases = {TOOLS: ["the_script_tools_give_the_checkers_findings"], PACK: ["the_checkers_findings_are_listed_and_stop_no_package"], PANEL: ["package_project_lists_the_script_checkers_findings"]}

# file, the test programs asked, name, text to replace (must occur once), replacement
parts = [
    (SESSION, [SCRIPT], "no line when Play starts", "    note_script_findings();\n    return {};", "    return {};"),
    (SESSION, [SCRIPT], "the line counts hints", "const auto is_warning = [](const scripting::check::Finding &f) { return f.severity == scripting::check::Severity::Warning; };", "const auto is_warning = [](const scripting::check::Finding &) { return true; };"),
    (SESSION, [SCRIPT], "the line names the last script", "        if (!warnings) {\n            note.script", "        {\n            note.script"),
    (SESSION, [SCRIPT], "the line has no line number", "            note.line = first->line;\n", ""),
    (SESSION, [SCRIPT], "the project's names not given", "return scripting::check::check_script(text, script_names());", "return scripting::check::check_script(text);"),
    (SESSION, [SCRIPT], "the project's input not read", "settings ? settings.value().input : gameplay::InputBindings{}", "gameplay::InputBindings{}"),
    (SESSION, [SCRIPT], "a project's broken script passed over", "if (const auto runs = check_script(meta.id, text.value()); !runs) script.error = runs.error().message;", ""),
    (SESSION, [SCRIPT], "a project's findings left out", "            script.checked = scripting::check::check_script(text.value(), names);\n", ""),
    (SESSION, [SCRIPT], "another asset opened as the script", 'if (found.value().type != assets::AssetType::Script) return fail(ErrorCode::NotFound, "The script "', 'if (false) return fail(ErrorCode::NotFound, "The script "'),
    (SESSION, [PANEL], "a package's findings lost in the editor", "        finished.script_findings = plan.cook.script_findings;\n", ""),
    (VIEW, [SCRIPT], "a finding makes the line red", "add(finding.line, false,", "add(finding.line, true,"),
    (VIEW, [SCRIPT], "a finding takes an error's red away", "mark.error |= error;", "mark.error = error;"),
    (VIEW, [SCRIPT], "one text a line", 'mark.text += (mark.text.empty() ? "" : "\\n") + text;', "mark.text = text;"),
    (VIEW, [SCRIPT], "a mark on line 0", "if (line <= 0) return;", ""),
    (VIEW, [SCRIPT], "a click counts bytes", "return (static_cast<unsigned char>(c) & 0xC0) != 0x80;", "return c != 0;"),
    (VIEW, [SCRIPT], "not analysed not said", 'if (!checked.not_analysed.empty()) return "Script checker: " + checked.not_analysed;', ""),
    (NAMES, [SCRIPT], "any asset taken for a script", "return found && found.value().type == assets::AssetType::Script;", "return static_cast<bool>(found);"),
    (NAMES, [SCRIPT], "any file taken for a scene", ' || !name.ends_with(".scene")', ""),
    (NAMES, [SCRIPT], "a scene's name as Windows reads it", "!normalized || normalized.value() != name", "!normalized"),
    (NAMES, [SCRIPT], "the fixed actions unknown", " || gameplay::action_named(name)", " != std::nullopt"),
    (NAMES, [SCRIPT], "the move axes unknown", ' || name == "move_x" || name == "move_y"', " != std::nullopt"),
    (NAMES, [SCRIPT], "the project's actions never suggested", "for (const auto &action : bindings->actions) all.push_back(action.name);", ""),
    (NAMES, [PACK], "the log's lines not limited", "if (lines.size() < most) lines.push_back(std::move(line));", "if (true) lines.push_back(std::move(line));"),
    (NAMES, [PACK], "a script not analysed passed over", "if (!script.checked.not_analysed.empty()) add(", "if (false) add("),
    (COOK, [PACK], "a package's scripts not checked", "!checked.findings.empty() || !checked.not_analysed.empty()", "false"),
    (COOK, [PACK], "a package checks without the project's names", "    cook.known = script_names(project, &db, cook.names, settings.input);\n", ""),
    (COOK, [PACK], "a finding stops the package", "plan.script_findings.push_back({path, std::move(checked)});", '{ plan.script_findings.push_back({path, std::move(checked)}); problem(packed, "a finding"); }'),
    (COOK, [PACK], "a package's findings unsorted", "    std::ranges::sort(plan.script_findings, {}, &ScriptFindings::path);\n", "    std::ranges::sort(plan.script_findings, std::greater{}, &ScriptFindings::path);\n"),
    (REMOTE, [TOOLS], "ok goes by findings", "        add_findings(result, s.script_findings(text));\n", '        add_findings(result, s.script_findings(text));\n        if (result.find("findings")->size()) result.set("ok", false);\n'),
    (REMOTE, [TOOLS], "a script that does not exist yet has none", ': script_json(s.check_new_script(path, string_argument(arguments, "text")), string_argument(arguments, "text"));', ': check_json(s.check_new_script(path, string_argument(arguments, "text")));'),
    (REMOTE, [TOOLS], "a written script's findings left out", "        Json result = script_json(checked, text);\n", "        Json result = check_json(checked);\n"),
    (REMOTE, [TOOLS], "findings not limited", "            if (findings.size() == most) break;\n", ""),
    (REMOTE, [TOOLS], "how many are left out not said", '        if (checked.findings.size() > most) result.set("findings_left_out"', '        if (false) result.set("findings_left_out"'),
    (REMOTE, [TOOLS], "errors not first", "        std::ranges::stable_partition(scripts, [](const auto &script) { return !script.error.empty(); });\n", ""),
    (REMOTE, [TOOLS], "the counts stop at the limit", "        for (const auto &script : scripts) {\n            const auto of_script", "        for (const auto &script : scripts) {\n            if (listed >= limit) { ++left_out; continue; }\n            const auto of_script"),
    (REMOTE, [TOOLS], "findings not listed take places", "std::min(script.checked.findings.size(), most));", "std::min(script.checked.findings.size(), limit - listed));"),
    (SESSION, [SCRIPT], "a changed catalogue not seen", "asked.scans != (content_.database() ? content_.database()->scans() : 0) || ", ""),
    (SESSION, [SCRIPT], "a changed Game.project not seen", " || asked.settings != project_file_time(project_)) return true;", ") return true;"),
    (SESSION, [SCRIPT], "a scene made or deleted not seen", "names.scenes.has(scene.first) != scene.second", "scene.first.empty()"),
    (SESSION, [SCRIPT], "a scene that is there taken for a change", "asked->scenes.emplace_back(name, there);", "asked->scenes.emplace_back(name, false);"),
]
ninja = lambda target: subprocess.run(["ninja", "-C", str(build), "-t", "commands", target], capture_output=True, text=True).stdout.splitlines()
commands = {test: ninja("bin/" + test + ".exe") for test in (SCRIPT, TOOLS, PACK, PANEL)}


def link_line(test, folder, changed):
    line = next(l for l in reversed(commands[test]) if "/out:bin\\" + test + ".exe" in l)
    own = re.search(r"(\S+\.obj(?:\s+\S+\.obj)*)\s+/out:", line)
    start = line.index(own[1])
    rest = line[start:].split("&&")[0].strip()
    rest = rest.replace(own[1], f'"{changed}" ' + own[1], 1)
    rest = re.sub(r"/out:\S+", lambda _: f'/out:"{folder / (test + ".exe")}"', rest)
    rest = re.sub(r"/implib:\S+", lambda _: f'/implib:"{folder / "x.lib"}"', rest)
    return "link /nologo " + re.sub(r"/pdb:\S+", lambda _: f'/pdb:"{folder / "x.pdb"}"', rest)


def run(job):
    number, (file, tests, name, old, new) = job
    source = (repo / file).read_text(encoding="utf-8")
    if source.count(old) != 1:
        return name, f"THE TEXT TO REPLACE OCCURS {source.count(old)} TIMES"
    folder = Path(sys.argv[1]).resolve() / f"s{number}"
    folder.mkdir(parents=True, exist_ok=True)
    cpp = folder / Path(file).name
    cpp.write_text(source.replace(old, new, 1), encoding="utf-8")
    line = next(l for l in commands[tests[0]] if l.rstrip().endswith(file.replace("/", "\\")))
    line = re.sub(r"/Fo\S+", lambda _: f'/Fo"{folder / "changed.obj"}"', line)
    line = re.sub(r"/Fd\S+", lambda _: f'/Fd"{folder / "x.pdb"}"', line)
    line = re.sub(r"\S+$", lambda _: f'"{cpp}"', line.strip())
    line += f' /I"{(repo / file).parent}"'
    made = subprocess.run(line, cwd=build, capture_output=True, text=True, errors="replace")
    if made.returncode:
        return name, "DOES NOT COMPILE: " + made.stdout[-400:]
    failed = []
    for test in tests:
        made = subprocess.run(link_line(test, folder, folder / "changed.obj"), cwd=build, capture_output=True, text=True, errors="replace")
        if made.returncode:
            return name, "DOES NOT LINK: " + made.stdout[-400:]
        for case in cases.get(test) or [c for c in subprocess.run([str(folder / (test + ".exe")), "--list"], capture_output=True, text=True).stdout.split() if case_of_this_slice(c)]:
            out = subprocess.run([str(folder / (test + ".exe")), "--run", case], cwd=folder, env={**os.environ, "TEMP": str(folder), "TMP": str(folder)}, capture_output=True, text=True, errors="replace", timeout=120)
            if out.returncode: failed.append(case)
    return name, "fails: " + ", ".join(failed) if failed else "NOT NOTICED"


def case_of_this_slice(case):
    return case in ("a_misspelled_name_is_found_before_play_and_nothing_is_refused_for_it", "names_a_script_gives_are_looked_up_in_the_open_project", "what_the_checker_says_of_a_projects_names_is_what_play_says",
                    "play_starts_with_one_line_about_what_the_checker_warns_of", "the_projects_scripts_are_checked_together", "the_script_editor_marks_errors_red_and_findings_amber", "a_script_row_of_the_performance_panel_opens_its_script", "findings_are_stale_once_the_project_they_go_by_has_changed")


with ThreadPoolExecutor(6) as pool:
    results = list(pool.map(run, enumerate(parts)))
for name, result in results: print(f"{name:46} {result}")
print(f"{sum(r.startswith('fails') for _, r in results)} of {len(results)} noticed")
