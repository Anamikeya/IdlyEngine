"""Writes Tests/scripts.scene (Milestone 14, slice T1), the small scene the script tests in Tests/scripts.test play: the
shooter's rules, sky, sun, floor and player, and in front of the player a button (Button.lua) whose target is a gate
(Gate.lua), with an ammunition pickup (Pickup.lua) on the way. In the arena itself the vault opens only once targets have
been shot, so a test of the two scripts there would be a test of the shooting.

    python -I tools/make_test_scene.py      (from Samples/PhysicsShooter)
"""
import hashlib
import os

here = os.path.dirname(os.path.abspath(__file__))
project = os.path.dirname(here)
source = os.path.join(project, 'physics_shooter.scene')
target = os.path.join(project, 'Tests', 'scripts.scene')

# What is kept, by entity ID: the rules, sky and sun, the floor, the player with camera and gun.
keep = {1, 2, 3, 8, 13, 14, 15, 16}

lines = open(source, encoding='utf-8').read().splitlines()
version = lines[0].split()[1]
entities, components = [], []
kept = entities
for line in lines[1:]:
    if line.startswith('COMPONENTS'):
        kept = components
    elif line.strip() and int(line.split(' ')[1]) in keep:
        kept.append(line)


def ref(path):
    return f'{hashlib.sha1(path.encode()).hexdigest()[:16]} "{path}"'


def script_ref(name):
    with open(os.path.join(project, 'Assets', 'Scripts', name + '.lua.meta'), encoding='utf-8') as meta:
        found = next(line.split('=')[1].strip() for line in meta if line.startswith('id'))
    return f'{found} "Scripts/{name}.lua"'


solid = '18446744073709551615 18446744073709551615'
gate, button, ammo = 17, 18, 19
entities += [
    f'ENTITY {gate} 0 "Gate" 0 1.5 -4 0 0 0 1 4 3 0.3',
    f'ENTITY {button} 0 "Button" 1 1.3 1 0 0 0 1 0.35 0.35 0.2',
    f'ENTITY {ammo} 0 "Ammo" 0 0.9 8 0 0 0 1 0.5 0.5 0.5',
]
components += [
    f'MESH {gate} cube 1 1 1 0.65 0 - - {ref("materials/vault_gate.material")} 1 1',
    f'BODY {gate} kinematic 0 0 0 0 0 0 0 0 1 0 0 0',
    f'COLLIDER {gate} box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.7 0 0 0 {solid}',
    f'SCRIPT {gate} {script_ref("Gate")} 1 open_offset v 0 3 0',
    f'MESH {button} cube 1 1 1 0.65 0 - - {ref("materials/vault_button.material")} 1 1',
    f'SCRIPT {button} {script_ref("Button")} 3 message t "The gate opens" points n 300 target e {gate}',
    f'MESH {ammo} sphere 1 1 1 0.65 0 - - {ref("materials/pickup_ammo.material")} 1 1',
    f'COLLIDER {ammo} sphere 0 0 0 0 0 0 1 0.5 0.5 0.5 0.9 0.5 1000 0.7 0 1 1 {solid}',
    f'SCRIPT {ammo} {script_ref("Pickup")} 1 ammo n 45',
]

os.makedirs(os.path.dirname(target), exist_ok=True)
out = [f'ENGINE_SCENE {version} 20 {len(entities)}'] + entities + [f'COMPONENTS {len(components)}'] + components
with open(target, 'w', encoding='utf-8', newline='\n') as file:
    file.write('\n'.join(out) + '\n')
print(f'wrote {target}: {len(entities)} entities, {len(components)} components')
