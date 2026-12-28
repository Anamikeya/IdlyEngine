"""Breaks what new projects are given, one change at a time, and says which cases of project_template_tests notice (Milestone 14, T2).

    python -I docs/evidence/m14-agent-start/break_guide.py <build folder>

Changes to Templates/Starter and the sample's README are read at run time; those to the C++ files are built first. Each is taken back, also
when the script is stopped. Do not work on these files meanwhile. Exit code 1 when a change went unnoticed."""
import os
import re
import subprocess
import sys

repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
build = os.path.abspath(sys.argv[1])
guide, code = 'Templates/Starter/AGENTS.md.in', 'Engine/Runtime/src/project_templates.cpp'
quoting = 'Engine/Core/include/engine/core/PowerShell.hpp'  # Out of project_templates.cpp since slice T3, which uses it too.
readme = 'Samples/PhysicsShooter/README.md'
changes = [
    (guide, 'a switch the player does not have', '--state-every', None),
    (guide, 'a switch that is misspelled', '--state Saved', '--sate Saved'),
    (guide, 'a tool that is not there', '`game_state`', '`game_status`'),
    (guide, 'a document that is not there', 'SCRIPT_TESTS.md', 'SCRIPT_TEST.md'),
    (guide, 'a folder that is not there', '`Tests/*.test`', '`Test/*.test`'),
    (guide, 'a function that is not there', '`engine.find`', '`engine.find_entity`'),
    (guide, 'an action that is not there', '`Interact`', '`Use`'),
    (guide, 'a key of the state that is not there', '`issues`', '`problems`'),
    (guide, 'a field misspelled in the script', 'local p = self.entity.position', 'local p = self.entity.postion'),
    (guide, 'an example test that does not read', 'expect no error', 'expect no errors'),
    (guide, 'an input file that does not read', 'tick 70: press Jump', 'tick 70: jump'),
    (guide, 'the order of --package turned round', '--package . Saved/Game', '--package Saved/Game .'),
    (guide, 'a word that is not filled in', '# @NAME@', '# @NAMES@'),
    (guide, 'a path of this machine', '@DOCS@/MCP.md', 'D:/AI/GameEngine-Integration/docs/MCP.md'),
    ('Templates/Starter/CLAUDE.md.in', 'CLAUDE.md does not take in the guide', '@AGENTS.md', 'AGENTS.md'),
    ('Templates/Starter/.luarc.json', "the Lua editor's settings name another folder", '"EngineApi"', '"Api"'),
    ('Templates/Starter/.mcp.json', 'the bridge without its project', '"args": ["--project", "."]', '"args": ["--projects", "."]'),
    (guide, 'the line for a scene file with a value too few', '"Scripts/Lift.lua" 0`', '"Scripts/Lift.lua"`'),
    (guide, 'the check promises an exit code', 'even with mistakes in the scripts', 'only without mistakes in the scripts'),
    (readme, "the sample's README leaves out the Horde template's level", '`horde_arena.scene`', '`horde.scene`'),
    (code, "a template's own files are replaced", 'if (fs::exists(t.project / relative, ec)) {', 'if (false) {'),
    (code, 'the list of functions is put among the assets', 'fs::path("EngineApi")', 'fs::path("Assets/EngineApi")'),
    (quoting, 'a quote in a path is not doubled', "if (curly || piece == \"'\") {", 'if (curly) {'),
    (quoting, 'a curly quote in a path is not doubled', "if (curly || piece == \"'\") {", 'if (piece == "\'") {'),
    (code, 'the project is begun before the starter files are read', '\tconst auto starter = read_starter_files(', '\tfs::create_directories(target / "Assets", ec);\n\tconst auto starter = read_starter_files('),
    (code, 'names are filled in too', 'at += word->first.size();', 'at += word->first.size(); if (word->first == "@NAME@") return fill_in(out + text.substr(at), words);'),
    (code, 'no Saved folder', 'fs::create_directories(target / "Saved", ec); ec', 'ec'),
]


def read(name):
    with open(os.path.join(repo, name), encoding='utf-8', newline='') as f:
        return f.read()


def write(name, text):
    with open(os.path.join(repo, name), 'w', encoding='utf-8', newline='') as f:
        f.write(text)


built_ones = (code, quoting)
assert [c[0] in built_ones for c in changes] == sorted(c[0] in built_ones for c in changes)  # Those that build come last: their program stays until the next build.
texts = {name: read(name) for name, *_ in changes}


def run_tests(built_too):
    if built_too:
        built = subprocess.run(f'cmd /c tools\\msvc.cmd cmake --build {build} --target project_template_tests', cwd=repo, capture_output=True, text=True, errors='replace')
        if built.returncode:
            return None, (built.stdout + built.stderr)[-1500:]
    done = subprocess.run(['ctest', '--test-dir', build, '-j', '8', '-R', 'project_template_tests'], cwd=repo, capture_output=True, text=True, errors='replace')
    return re.findall(r'- project_template_tests\.(\w+) \(', done.stdout), done.stdout[-500:]


missed = count = 0
try:
    for name, what, old, new in changes:
        if new is None:  # Added to the guide's text.
            broken = texts[name] + f'\nWrite the state often with `{old}-tick`.\n'
        else:
            assert old in texts[name], (what, old)
            broken = texts[name].replace(old, new, -1 if name == readme else 1)
        write(name, broken)
        failed, log = run_tests(name in built_ones)
        write(name, texts[name])
        said = 'DID NOT BUILD\n' + log if failed is None else ', '.join(failed) or 'NOT NOTICED'
        missed += not failed
        count += 1
        print(f'{what}: {said}', flush=True)
finally:
    for name, text in texts.items():
        write(name, text)
failed, log = run_tests(True)
print('as it is: ' + ('every case passes' if failed == [] else f'{failed} {log}'))
print(f'{count - missed} of {count} noticed')
sys.exit(1 if missed or failed != [] else 0)
