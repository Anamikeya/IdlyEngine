"""Breaks the code that runs script tests, one line at a time, and says which cases of script_test_tests notice (Milestone 14, T1).

    python -I docs/evidence/m14-script-tests/break_runner.py <build folder>

Each change is made in Engine/Player/src/script_test.cpp, built and tested (about half a minute), and taken back at the end,
also when the script is stopped. Do not work on the file meanwhile. Exit code 1 when a change went unnoticed."""
import os
import re
import subprocess
import sys

repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
build = os.path.abspath(sys.argv[1])
source = os.path.join(repo, 'Engine', 'Player', 'src', 'script_test.cpp')
changes = [
    ('a range need hold on its last tick only', 'else if (!verdict.met && (check.every || tick == check.last)) {', 'else if (!verdict.met && tick == check.last) {'),
    ('"within" looks at its first tick only', 'if (verdict.met && (!check.every || tick == check.last)) state.decided = true;', 'if (verdict.met && (tick == check.first || check.every)) state.decided = true;'),
    ('an unknown name passes "is gone"', '} else if (known(check.entity)) v.met = true;', '} else if (true) v.met = true;'),
    ('an unknown id passes "is gone"', 'v.met = known(check.id);', 'v.met = true;'),
    ('errors in scripts are not counted', 'if (++errors_ <= max_error_problems) result_', 'if (++errors_ > 1000) result_'),
    ('an expected error excuses all later ones', 'tick_ <= c.last && text.find(c.name)', 'text.find(c.name)'),
    ('mistakes are told in the order they are found', 'std::ranges::stable_sort(result.problems, {}, &TestProblem::line);', ''),
    ('a check decided too early is a mistake for good', 'if (check.every || tick == check.last) decide(state, {verdict.cut', 'if (true) decide(state, {verdict.cut'),
    ('a tick over the limit is added to', 'if (check.last > max_test_ticks) return too_long(); // Before', '// Before'),
    ('checks never decided are passed over', 'if (ended) run.undecided();', ''),
    ('a field no script has is none', "if (!names || names->contains(field) || set_from_outside(field)) return {};", 'return {};'),
    ('a table is none', 'else if (const std::string_view type = field.type; type != "nil") {', 'else if (const std::string_view type = field.type; type == "never") {'),
    ('whole numbers nearly alike are the same', '(a != std::trunc(a) || b != std::trunc(b)) && std::abs(a - b) <= 5e-6', 'std::abs(a - b) <= 1e-6 * std::abs(a)'),
    ('a cut log is trusted', 'if (log_cut_ && found == log_.end()) {', 'if (false) {'),
    ('a scene that is refused is only logged', 'for (auto &refused : game_.take_refused_scenes()) script_error(std::move(refused));', ''),
    ('a script that is not there is not told', "        scripts_that_cannot_load();\n    }\n", '    }\n'),
    ("the project's folder stays in the results", '    without_folder(project, result);\n', ''),
    ('Tests must be written so', 'std::ranges::equal(a, b, {}, lower, lower)', 'std::ranges::equal(a, b)'),
]
with open(source, encoding='utf-8', newline='') as f:
    text = f.read()


def run_tests():
    built = subprocess.run(f'cmd /c tools\\msvc.cmd cmake --build {build} --target script_test_tests', cwd=repo, capture_output=True, text=True, errors='replace')
    if built.returncode:
        return None, (built.stdout + built.stderr)[-1500:]
    done = subprocess.run([os.path.join(build, 'bin', 'script_test_tests.exe')], cwd=os.path.join(build, 'bin'), capture_output=True, text=True, errors='replace')
    return re.findall(r'\[FAIL\] (\w+)', done.stdout + done.stderr), ''


missed = 0
try:
    for what, old, new in changes:
        assert text.count(old) == 1, (what, text.count(old))
    for what, old, new in changes:
        with open(source, 'w', encoding='utf-8', newline='') as f:
            f.write(text.replace(old, new))
        failed, log = run_tests()
        said = 'DID NOT BUILD\n' + log if failed is None else ', '.join(failed) or 'NOT NOTICED'
        missed += not failed
        print(f'{what}: {said}', flush=True)
finally:
    with open(source, 'w', encoding='utf-8', newline='') as f:
        f.write(text)
failed, log = run_tests()
print('as it is: ' + ('every case passes' if failed == [] else f'{failed} {log}'))
print(f'{len(changes) - missed} of {len(changes)} noticed')
sys.exit(1 if missed or failed != [] else 0)
