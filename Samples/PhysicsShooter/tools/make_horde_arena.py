"""Writes horde_arena.scene (Milestone 9): the shooter's arena with its walls, pillars and player, and no targets, crates
or patrolling enemies. Four Horde Spawners stand round the north half instead, each drawn as the Mannequin that its
agents look like; the round lasts five minutes and is won by surviving it. Three effect templates below the floor give
the horde dust where a zombie rises, a spray where one is hit and a burst where one falls.

    python -I tools/make_horde_arena.py      (from Samples/PhysicsShooter)
"""
import hashlib
import os
import sys

here = os.path.dirname(os.path.abspath(__file__))
project = os.path.dirname(here)
source = os.path.join(project, 'physics_shooter.scene')
target = os.path.join(project, 'horde_arena.scene')

# What is kept, by entity ID: the rules, sky, sun and effect templates, the floor, walls, the player and their gun,
# the low walls and pillars, the platform and step, and the wall that closes the west side.
keep = set(range(1, 7)) | set(range(8, 25)) | {26, 27, 81}

lines = open(source, encoding='utf-8').read().splitlines()
header = lines[0].split()
entities, components = [], []
in_components = False
for line in lines[1:]:
    if line.startswith('COMPONENTS'):
        in_components = True
        continue
    if not line.strip():
        continue
    parts = line.split(' ')
    if not in_components:
        if int(parts[1]) in keep:
            entities.append(line)
    elif int(parts[1]) in keep:
        if parts[0] == 'BEHAVIOR' and parts[2] == 'game_mode':
            line = 'BEHAVIOR 1 game_mode 1 time_limit 300'
        components.append(line)

# The player can be hurt now.
for i, line in enumerate(components):
    if line.startswith('BEHAVIOR 13 player '):
        components.insert(i + 1, 'BEHAVIOR 13 health 1 max 100')
        break

next_id = 89
spawners = [
    ('Horde Spawner North West', -12.5, -13.5, 1.6, 0.10),
    ('Horde Spawner North East', 12.5, -13.5, 1.6, 0.10),
    ('Horde Spawner North', 0.0, -14.5, 1.2, 0.25),
    ('Horde Spawner West', -14.0, 2.0, 0.8, 0.15),
]
for name, x, z, rate, runners in spawners:
    sid = next_id
    next_id += 1
    entities.append(f'ENTITY {sid} 0 "{name}" {x} 0 {z} 0 0 0 1 1 1 1')
    components.append(f'MESH {sid} cube 1 1 1 0.65 0 3587bebaf186dc15 "models/Mannequin.glb" - - 1 1')
    components.append(f'ANIMATOR {sid} - "Walk_Loop" 1 1 0 1')
    values = [('rate', rate), ('max_alive', 30), ('total', 0), ('health', 50), ('speed_min', 1.0), ('speed_max', 1.5),
              ('runner_chance', runners), ('runner_speed', 3.4), ('attack_damage', 6), ('attack_interval', 1.1),
              ('scatter', 1.5), ('points', 10)]
    components.append(f'BEHAVIOR {sid} horde_spawner {len(values)} ' + ' '.join(f'{k} {v:g}' for k, v in values))

# The horde's effects: templates out of sight, as the shooter's own are.
def effect_ref(path):
    return f'{hashlib.sha1(path.encode()).hexdigest()[:16]} "{path}"'


effects = [
    ('Horde Spawn Dust Template', 'horde_spawn_effect 0', 'effects/crate_dust.effect'),
    ('Horde Hit Template', 'horde_hit_effect 1 height 1.2', 'effects/blood_spray.effect'),
    ('Horde Fall Template', 'horde_death_effect 1 height 0.4', 'effects/horde_fall.effect'),
]
for i, (name, behavior, path) in enumerate(effects):
    eid = next_id
    next_id += 1
    entities.append(f'ENTITY {eid} 0 "{name}" {6 + 2 * i} -40 0 0 0 0 1 1 1 1')
    components.append(f'BEHAVIOR {eid} {behavior}')
    components.append(f'EMITTER {eid} {effect_ref(path)} 0 0 1')

out = [f'ENGINE_SCENE {header[1]} {next_id} {len(entities)}'] + entities + [f'COMPONENTS {len(components)}'] + components
open(target, 'w', encoding='utf-8', newline='\n').write('\n'.join(out) + '\n')
print(f'wrote {target}: {len(entities)} entities, {len(components)} components')
