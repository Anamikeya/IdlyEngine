"""Breaks the MCP guide one change at a time and says which test cases notice (Milestone 14, slice T3).

    python -I docs/evidence/m14-agent-guide/break_guide.py <build folder> [<words of the changes to make; all without>]

Every change is built in first, so it takes some minutes. Each is taken back, also when the script is stopped. Do not work on these files
meanwhile. Exit code 1 when a change went unnoticed."""
import os
import re
import subprocess
import sys

repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
build = os.path.abspath(sys.argv[1])
topics, lines, calls = 'docs/guide/topics.md', 'docs/guide/functions.txt', 'docs/guide/calls.txt'
code, relay, tools = 'Engine/Remote/src/guide.cpp', 'Engine/Remote/src/mcp_main.cpp', 'Engine/Remote/src/tools.cpp'
changes = [
    (topics, 'a tool that is not there', '`game_state` shows the score', '`game_status` shows the score'),
    (topics, 'a function that is not there', '`engine.camera.turn`', '`engine.camera.rotate`'),
    (topics, 'a function misspelled outside quote marks', 'Crowds that find their way are `engine.horde`.', 'Crowds: engine.hordes.'),
    (topics, 'a switch that is not there', '`--state-every`', '`--state-each`'),
    (topics, 'a component that is not there', '`Attach To Bone`', '`Bone`'),
    (topics, 'a behavior key that is not there', '`step_height`', '`stair_height`'),
    (topics, 'a topic that is not there', '(topic `instances`)', '(topic `copies`)'),
    (topics, 'a word of a file that is not there', '`touch_button` places it', '`touch_key` places it'),
    (topics, 'an example names an entity that is not the one it means', '{"id": 37, "add"', '{"id": 36, "add"'),
    (topics, 'an example call with an argument the tool does not have', '"ticks": 120}', '"frames": 120}'),
    (topics, 'a component property that is not there', 'COMPONENT Collider\\nevents bool 1', 'COMPONENT Collider\\nevent bool 1'),
    (topics, 'a script with a misspelled field', 'way.x, 0, way.z', 'way.x, 0, way.zz'),
    (topics, 'a script that runs and does not do what it says', 'if way:length() > self.distance', 'if way:length() < self.distance'),
    (topics, 'an example scene with a wrong count', 'COMPONENTS 7', 'COMPONENTS 6'),
    (topics, 'an example graph with a clip the model does not have', 'clip "Walk_Loop"', 'clip "Walking"'),
    (topics, 'an example effect that does not read', 'blend alpha', 'blend alfa'),
    (topics, 'an example test that fails', 'y above 3 within 90', 'y above 9 within 90'),
    (topics, 'a command with its folders turned round', '--package . Saved/Game', '--package Saved/Game .'),
    (topics, 'a word that stands for two topics', 'words: performance, slow', 'words: performance, body, slow'),
    (topics, 'a switch of the other program', '`engine_editor.exe --package` makes', '`engine_player.exe --package` makes'),
    (topics, 'a behavior that no topic names', '`dust_effect`, ', ''),
    (topics, 'a character that faces the other way, in words', 'not turned, it looks along +Z', 'not turned, it looks along -Z'),
    (topics, 'a lift that goes somewhere else', 'by 3.2\\nspeed 1', 'by 1.2\\nspeed 1'),
    (topics, 'words of a house that lead nowhere', 'drawer, cupboard, wardrobe, fridge, lid, hinge, ', ''),
    (lines, 'a character that faces the other way, in Lua', 'Entity.world_rotation           local ahead = self.entity.world_rotation:rotate(Vec3(0, 0, 1))', 'Entity.world_rotation           local ahead = self.entity.world_rotation:rotate(Vec3(0, 0, -1))'),
    (lines, 'a function without an example', 'engine.game.win                 engine.game.win()\n', ''),
    (lines, 'an example that fails when it runs', 'Entity:set_param                engine.find("Actor")', 'Entity:set_param                engine.find("Goal")'),
    (lines, 'an example of something else', 'engine.camera.yaw               local yaw = engine.camera.yaw()', 'engine.camera.yaw               local yaw = engine.camera.pitch()'),
    (calls, 'a tool without a call', 'redo {}\n', ''),
    (calls, 'a call with a wrong value', '{"how": "over"}', '{"how": "past"}'),
    (code, 'optional parameters are not marked', "const auto name = take_word(text);\n\t\t\tconst auto kind", "auto name = take_word(text);\n\t\t\tif (name.ends_with('?')) name.remove_suffix(1);\n\t\t\tconst auto kind"),
    (code, 'an unknown word gives nothing', 'out + "The nearest topics:\\n" + topic_lines(std::span(by_spelling).first(3))', 'out'),
    (code, 'three topics at random for a word like none of them', 'if (by_spelling[0].score > misspelled)', 'if (false)'),
    (code, 'a tool does not say whose ids it shows', '"\\n```\\n" + whose_ids(example)', '"\\n```\\n"'),
    (code, 'an invented function is taken for a near one', 'if (invented) return', 'if (false) return'),
    (relay, 'the relay asks the editor', 'if (tool->name == "guide") {', 'if (tool->name == "guides") {'),
    (relay, 'the instructions say again that every change can be undone', 'Each change to the scene or to a material\'s values is "\n                              "one undo step', 'Every change is "\n                              "one undo step'),
    (tools, 'the guide counts as a change', 'false, true},\n    // ---- Editor ----', 'true, true},\n    // ---- Editor ----'),
]
targets = 'agent_guide_tests remote_tests script_stub_tests'
if len(sys.argv) > 2:
    changes = [c for c in changes if sys.argv[2] in c[1]]
files = sorted({c[0] for c in changes})


def read(name):
    with open(os.path.join(repo, name), encoding='utf-8', newline='') as f:
        return f.read()


def write(name, text):
    with open(os.path.join(repo, name), 'w', encoding='utf-8', newline='') as f:
        f.write(text)


def run_tests():
    built = subprocess.run(f'cmd /c tools\\msvc.cmd cmake --build {build} --target {targets}', cwd=repo, capture_output=True, text=True, errors='replace')
    if built.returncode:
        return None, (built.stdout + built.stderr)[-1500:]
    done = subprocess.run(['ctest', '--test-dir', build, '-j', '8', '-R', '^(' + targets.replace(' ', '|') + ')[.]'], cwd=repo, capture_output=True, text=True, errors='replace')
    if 'tests passed' not in done.stdout:
        return None, done.stdout[-500:]
    return re.findall(r'- (\w+\.\w+) \(', done.stdout), done.stdout[-500:]


texts = {name: read(name) for name in files}
for name, what, old, new in changes:
    assert old in texts[name], (what, old)
missed = 0
try:
    for name, what, old, new in changes:
        write(name, texts[name].replace(old, new, 1))
        failed, log = run_tests()
        write(name, texts[name])
        missed += not failed
        print(f'{what}: ' + ('DID NOT BUILD\n' + log if failed is None else ', '.join(failed) or 'NOT NOTICED'), flush=True)
finally:
    for name, text in texts.items():
        write(name, text)
failed, log = run_tests()
print('as it is: ' + ('every case passes' if failed == [] else f'{failed} {log}'))
print(f'{len(changes) - missed} of {len(changes)} noticed')
sys.exit(1 if missed or failed != [] else 0)
