"""Breaks a shipped script, in a scratch copy of its project, and shows what the project's own tests say (Milestone 14, T1).

    python -I docs/evidence/m14-script-tests/break_scripts.py <bin folder>

For each change the copy's tests must fail, and pass again with the script as shipped. Nothing in the repository is
changed; the copies are deleted at the end. Exit code 1 when a change went unnoticed."""
import os
import shutil
import subprocess
import sys
import tempfile

player = os.path.join(sys.argv[1], 'engine_player.exe')
repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
third, shooter = 'Templates/ThirdPerson/Project', 'Samples/PhysicsShooter'
changes = [
    ('the goal looks 12 cm round itself, not 1.2 m', third, 'Goal.lua', 'radius = 1.2,', 'radius = 0.12,'),
    ('a misspelled function in the goal', third, 'Goal.lua', 'engine.game.announce(self.message)', 'engine.game.anounce(self.message)'),
    ('the roll never ends', third, 'CharacterAnimation.lua', 'self.rolling = false\n      self.resting', 'self.resting'),
    ('the roll is not animated', third, 'CharacterAnimation.lua', 'character:trigger("roll")', '-- character:trigger("roll")'),
    ('the button does not call its target', shooter, 'Button.lua', 'if other and other.press then', 'if other and other.pres then'),
    ('the button works from anywhere', shooter, 'Button.lua', '<= self.reach', '>= 0'),
    ('the gate opens half way', shooter, 'Gate.lua', '* (self.moved / distance)', '* (self.moved / distance / 2)'),
    ('the pickup stays', shooter, 'Pickup.lua', 'self.entity:destroy()', ''),
    ('a syntax error', shooter, 'Gate.lua', 'function Gate:open()', 'function Gate:open('),
]


def run(project):
    done = subprocess.run([player, '--test', project], capture_output=True, text=True, encoding='utf-8')
    return done.returncode, done.stdout + done.stderr


missed = 0
with tempfile.TemporaryDirectory(prefix='script-tests-') as scratch:
    copies = {}
    for project in (third, shooter):
        copies[project] = os.path.join(scratch, project.split('/')[1])
        shutil.copytree(os.path.join(repo, project), copies[project])
        code, said = run(copies[project])
        print(f'== {project} as shipped: exit code {code}\n{said}')
        missed += code != 0
    for what, project, script, old, new in changes:
        file = os.path.join(copies[project], 'Assets', 'Scripts', script)
        with open(file, encoding='utf-8', newline='') as f:
            text = f.read()
        assert text.count(old) == 1, (what, old)
        with open(file, 'w', encoding='utf-8', newline='') as f:
            f.write(text.replace(old, new))
        code, said = run(copies[project])
        print(f'== {script}: {what}: exit code {code}\n{said}')
        missed += code != 1
        with open(file, 'w', encoding='utf-8', newline='') as f:
            f.write(text)
print('every change was noticed' if not missed else f'{missed} NOT AS EXPECTED')
sys.exit(1 if missed else 0)
