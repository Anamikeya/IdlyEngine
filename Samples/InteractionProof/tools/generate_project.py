#!/usr/bin/env python3
"""Writes the interaction proof's room (Milestone 14, slice 1c): its materials, its .meta files and one scene twice, played
in third person and in first person. Run from anywhere: python -I generate_project.py

Everything it writes is committed. The mannequin is not here: the build copies the Physics Shooter's into the folder beside
engine_player.exe (Engine/Player/CMakeLists.txt). What moves is moved by Engine/Player/src/interaction_proof.cpp, which finds
the things by the names below and knows the same sizes: change both. All of it goes when slice 2c's interactions take over.

The room is 6.4 x 5.2 m and has no ceiling, so the sun gives real shadows. Metres; Y is up.
  Table      1.4 x 0.8, top at 0.75 high, in the middle; its near edge at z = 0
  Chair      at that edge, pushed in; it faces -Z, its seat 0.46 high, the top of its back 0.88
  Chest      at the left wall, facing +X, with one drawer whose handle is 0.98 high
  Sideboard  at the back wall, facing +Z, 0.80 high, with the folder on it
"""
import hashlib
import math
import pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
ASSETS = ROOT / "Assets"
ALL_BITS = 18446744073709551615
# The template's, so the picture looks as people know it.
SUN = (-0.4144880622958475, 0.29261871889070007, 0.14271968522738726, 0.8498264664139349)


def asset_id(path):
    return hashlib.sha1(path.encode()).hexdigest()[:16]


def ref(path):
    return f'{asset_id(path)} "{path}"' if path else "-"


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode("utf-8"))


def write_meta(path):
    write(ASSETS / (path + ".meta"), f"version = 1\nid = {asset_id(path)}\n")


def number(v):
    v = round(float(v), 6)
    return repr(v) if v != int(v) else str(int(v))


def material(name, r, g, b, roughness=0.7, metallic=0):
    path = f"materials/{name}.material"
    write(ASSETS / path, f"ENGINE_MATERIAL 1\nbase_color {number(r)} {number(g)} {number(b)} 1\nmetallic {number(metallic)}\n"
                         f"roughness {number(roughness)}\nemissive 0 0 0\nemissive_strength 1\n")
    write_meta(path)
    return path


FLOOR = material("floor", 0.5, 0.42, 0.33, 0.8)
WALL = material("wall", 0.74, 0.72, 0.67, 0.9)
OAK = material("oak", 0.55, 0.36, 0.2, 0.55)
DARK = material("dark_wood", 0.27, 0.16, 0.1, 0.5)
PAINT = material("paint", 0.33, 0.45, 0.47, 0.6)
INSIDE = material("inside", 0.7, 0.6, 0.45, 0.8)
METAL = material("metal", 0.75, 0.73, 0.7, 0.35, 1)
FOLDER = material("folder", 0.72, 0.14, 0.1, 0.6)
MANNEQUIN = "models/Mannequin.glb"
GRAPH = "Animation/Proof.animgraph"
write_meta(MANNEQUIN)
write_meta(GRAPH)
assert asset_id(MANNEQUIN) == "3587bebaf186dc15"  # As in the Physics Shooter, whose file it is.


class Scene:
    def __init__(self):
        self.entities, self.records, self.next = [], [], 1

    def add(self, name, at=(0, 0, 0), size=(1, 1, 1), turn=(0, 0, 0, 1), parent=0):
        id, self.next = self.next, self.next + 1
        numbers = " ".join([*map(number, at), *(repr(float(v)) if v != int(v) else str(int(v)) for v in turn), *map(number, size)])
        self.entities.append(f'ENTITY {id} {parent} "{name}" {numbers}')
        return id

    def record(self, id, order, text):
        self.records.append((id, order, text))

    def mesh(self, id, mat=None, model=None, uv=(1, 1)):
        self.record(id, 0, f"MESH {id} cube 1 1 1 0.65 0 {ref(model)} - {ref(mat)} {number(uv[0])} {number(uv[1])}")

    def body(self, id):
        self.record(id, 3, f"BODY {id} kinematic 0 0 0 0 0 0 0 0 1 0 0 0")

    def collider(self, id, center=(0, 0, 0), half=(0.5, 0.5, 0.5), shape="box", radius=0.5, half_height=0.5):
        self.record(id, 4, f"COLLIDER {id} {shape} {' '.join(map(number, center))} 0 0 0 1 {' '.join(map(number, half))} "
                           f"{number(radius)} {number(half_height)} 1000 0.8 0 0 0 {ALL_BITS} {ALL_BITS}")

    def behavior(self, id, kind, **values):
        self.record(id, 6, f"BEHAVIOR {id} {kind} {len(values)}" + "".join(f" {k} {number(v)}" for k, v in values.items()))

    def block(self, name, at, size, mat, parent=0, solid=True):
        id = self.add(name, at, size, parent=parent)
        self.mesh(id, mat)
        if solid and not parent:
            self.collider(id)
        return id

    def write(self, path):
        self.records.sort(key=lambda r: r[:2])
        write(path, "\n".join([f"ENGINE_SCENE 8 {self.next} {len(self.entities)}", *self.entities, f"COMPONENTS {len(self.records)}",
                               *(r[2] for r in self.records)]) + "\n")


def room(first_person):
    s = Scene()
    env = s.add("Environment")
    s.record(env, 5, f"ENVIRONMENT {env} procedural - 0.32 0.5 0.82 0.78 0.84 0.92 0.45 0.4 0.34 26000 0 1 14.6 aces high 14 1 1")
    sun = s.add("Sun", (0, 20, 0), turn=SUN)
    s.record(sun, 2, f"LIGHT {sun} directional 1 0.95 0.86 70000 10 25 35 1")
    s.block("Floor", (0, -0.1, 0), (6.8, 0.2, 5.6), FLOOR)
    s.block("Wall Back", (0, 1.25, -2.7), (6.8, 2.5, 0.2), WALL)
    s.block("Wall Front", (0, 1.25, 2.7), (6.8, 2.5, 0.2), WALL)
    s.block("Wall Left", (-3.3, 1.25, 0), (0.2, 2.5, 5.2), WALL)
    s.block("Wall Right", (3.3, 1.25, 0), (0.2, 2.5, 5.2), WALL)

    # The table: a top 4 cm thick, so 0.71 m free under it, and four legs. One box collides, as nobody walks under it.
    table = s.add("Table", (0, 0, -0.4))
    s.collider(table, (0, 0.375, 0), (0.7, 0.375, 0.4))
    s.block("Table Top", (0, 0.73, 0), (1.4, 0.04, 0.8), OAK, table)
    for x in (-0.65, 0.65):
        for z in (-0.35, 0.35):
            s.block("Table Leg", (x, 0.355, z), (0.05, 0.71, 0.05), OAK, table)

    # The chair, its own +Z its back: seat 0.44 x 0.44 with its top at 0.46, the back's face 0.19 behind the middle.
    chair = s.add("Chair", (0, 0, 0))
    s.body(chair)
    s.collider(chair, (0, 0.23, 0), (0.22, 0.23, 0.22))
    s.collider(chair, (0, 0.66, 0.205), (0.22, 0.22, 0.015))
    s.block("Chair Seat", (0, 0.44, 0), (0.44, 0.04, 0.44), DARK, chair)
    for x in (-0.2, 0.2):
        s.block("Chair Leg", (x, 0.21, -0.2), (0.035, 0.42, 0.035), DARK, chair)
        s.block("Chair Post", (x, 0.44, 0.205), (0.035, 0.88, 0.03), DARK, chair)
    s.block("Chair Rail", (0, 0.86, 0.205), (0.4, 0.04, 0.03), DARK, chair)
    s.block("Chair Slat", (0, 0.68, 0.205), (0.4, 0.07, 0.02), DARK, chair)

    # The chest, facing +X: solid below, open above, where the drawer runs.
    s.block("Chest", (-2.975, 0.425, -0.9), (0.45, 0.85, 0.8), PAINT)
    s.block("Chest Side", (-2.975, 0.97, -1.285), (0.45, 0.24, 0.03), PAINT)
    s.block("Chest Side", (-2.975, 0.97, -0.515), (0.45, 0.24, 0.03), PAINT)
    s.block("Chest Top", (-2.965, 1.105, -0.9), (0.49, 0.03, 0.84), OAK)
    drawer = s.add("Drawer", (-2.75, 0.97, -0.9))
    s.body(drawer)
    s.collider(drawer, (-0.2, 0, 0), (0.2, 0.11, 0.36))
    s.block("Drawer Front", (-0.01, 0, 0), (0.02, 0.22, 0.73), PAINT, drawer)
    s.block("Drawer Bottom", (-0.21, -0.095, 0), (0.38, 0.01, 0.7), INSIDE, drawer)
    s.block("Drawer Back", (-0.395, -0.01, 0), (0.01, 0.16, 0.7), INSIDE, drawer)
    for z in (-0.345, 0.345):
        s.block("Drawer Side", (-0.21, -0.01, z), (0.38, 0.16, 0.01), INSIDE, drawer)
        s.block("Handle Post", (0.02, 0.01, z * 0.26), (0.04, 0.012, 0.012), METAL, drawer)
    s.block("Handle", (0.045, 0.01, 0), (0.014, 0.018, 0.2), METAL, drawer)

    # The folder lies with its near edge 3 cm over the sideboard's, where a hand can take it.
    s.block("Sideboard", (1.6, 0.4, -2.4), (1.2, 0.8, 0.4), PAINT)
    s.block("Folder", (1.6, 0.81, -2.325), (0.23, 0.02, 0.31), FOLDER, solid=False)

    player = s.add("Player", (1.35, 0, 1.0), turn=(0, 1, 0, 0) if not first_person else (0, 0, 0, 1))
    s.body(player)
    s.collider(player, (0, 0.9, 0), shape="capsule", radius=0.3, half_height=0.6)
    if first_person:
        # Nothing of the body is drawn (plan 2.6). The time limit is the game mode's, which a scene with a player has.
        s.behavior(player, "player", walk_speed=1.5, sprint_speed=2.6, jump_speed=2.4, acceleration=18)
        s.behavior(env, "game_mode", time_limit=1000000)
        eye = s.add("Eye", (0, 1.62, 0), parent=player)
        s.record(eye, 1, f"CAMERA {eye} 65 0.03 60 1")
    else:
        s.mesh(player, model=MANNEQUIN)
        s.behavior(player, "character_mover", speed=1.5, sprint_speed=2.6, acceleration=12, turn_rate=9, jump_height=0.3)
        s.record(player, 8, f'ANIMATOR {player} - "Idle_Loop" 1 1 0 1')
        s.record(player, 9, f"ANIMGRAPH {player} {ref(GRAPH)}")
        eye = s.add("Eye", (1.35, 2.2, 3.2), turn=(-0.121869, 0, 0, 0.992546))  # 14 degrees down.
        s.record(eye, 1, f"CAMERA {eye} 55 0.05 60 1")
        s.behavior(eye, "third_person_camera", distance=2.6, height=1.45, shoulder=0.35)
    s.write(ROOT / "Scenes" / ("first_person.scene" if first_person else "third_person.scene"))
    return len(s.entities)


if __name__ == "__main__":
    print(f"wrote {ROOT}: {room(False)} and {room(True)} entities")
