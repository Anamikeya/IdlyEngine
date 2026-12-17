#!/usr/bin/env python3
"""Writes a placeholder district: a whole, minimal project of boxes on a street grid, for measuring large scenes.

    python -I generate_district.py --pieces 20000 --seed 1 --out <project folder>

The district is 300 m by 300 m, centred on the origin, Y up, metres (the engine's axes). Six by six city blocks of
38 m, with 12 m streets between them and around the edge. Every piece is an entity with a built-in cube mesh (scaled
to its size) and a static box collider: buildings and walls inside the blocks, clutter on the pavements, parked cars
and barriers by the kerbs. The middle 6 m of each street is kept clear, so a player or a horde can walk every street.

Each piece is one of `--kinds` kinds (200 by default, the brief's "about 200 meshes"): a kind fixes the piece's
category, its size range and its colour. With no art, the kinds differ only by size and colour; all of them draw the
same built-in cube.

Besides the pieces the scene has a ground slab, a sun, a procedural sky, game rules with a long time limit, and a
player (a kinematic capsule on a character mover, Milestone 11) with its camera, standing at a crossing and looking
along a street. Those are 7 entities more than --pieces.

The same pieces, seed and kinds give the same files, byte for byte. Nothing outside --out is written. The folder gets
Game.project, district.scene and an empty Assets folder; files already there with other names are left alone.
"""
import argparse
import math
import pathlib
import random

SIZE = 300.0           # The district, metres, square, centred on the origin.
BLOCKS = 6             # Blocks along each side.
STREET = 12.0          # Street width between blocks, and around the edge (half of it on each side of the edge blocks).
PITCH = SIZE / BLOCKS  # 50: one block and one street.
BLOCK = PITCH - STREET  # 38
LANE = 6.0             # The middle of each street, kept clear of pieces.
ALL_BITS = 18446744073709551615
SCENE_FILE = "district.scene"


def number(v):
    """A short, exact-enough decimal: centimetres for lengths, as the engine's reader takes any decimal."""
    v = round(float(v), 4)
    if v == 0:
        return "0"
    return str(int(v)) if v == int(v) else repr(v)


def quat(v):
    """A quaternion part in full: the reader wants unit length to within 1e-6."""
    return "0" if v == 0 else ("1" if v == 1 else repr(float(v)))


def euler(pitch=0.0, yaw=0.0):
    """Unit quaternion (x, y, z, w): pitch around X first, then yaw around Y, in degrees (as the shooter's generator)."""
    p, y = math.radians(pitch) / 2, math.radians(yaw) / 2
    return (math.sin(p) * math.cos(y), math.cos(p) * math.sin(y), -math.sin(p) * math.sin(y), math.cos(p) * math.cos(y))


def yaw_quaternion(degrees):
    h = math.radians(degrees) / 2
    return (0.0, math.sin(h), 0.0, math.cos(h))


def block_centres():
    first = -SIZE / 2 + PITCH / 2
    return [first + PITCH * i for i in range(BLOCKS)]


def make_kinds(count, rng):
    """`count` kinds: (category, min size, max size, colour). Roughly a fifth buildings, half clutter, the rest street pieces."""
    kinds = []
    for k in range(count):
        roll = k % 10
        if roll < 2:
            category = "building"
            low, high = (4.0, 6.0, 4.0), (16.0, 45.0, 16.0)
            base = (0.55, 0.52, 0.48)
        elif roll < 3:
            category = "wall"
            low, high = (6.0, 1.0, 0.3), (20.0, 3.5, 0.6)
            base = (0.6, 0.58, 0.55)
        elif roll < 8:
            category = "clutter"
            low, high = (0.3, 0.3, 0.3), (2.2, 2.6, 2.2)
            base = (0.45, 0.4, 0.35)
        else:
            category = "street"
            low, high = (1.6, 1.2, 3.6), (2.4, 2.8, 8.0)
            base = (0.3, 0.33, 0.4)
        a = rng.uniform(0.0, 1.0)
        b = rng.uniform(0.0, 1.0)
        size_low = tuple(lo + (hi - lo) * a * 0.5 for lo, hi in zip(low, high))
        size_high = tuple(lo + (hi - lo) * (0.5 + b * 0.5) for lo, hi in zip(low, high))
        colour = tuple(min(max(c + rng.uniform(-0.25, 0.25), 0.05), 0.95) for c in base)
        kinds.append((category, size_low, size_high, colour))
    return kinds


def place(kind, rng):
    """Where one piece of this kind goes: centre (x, y, z), size (x, y, z), yaw in degrees."""
    category, low, high = kind[0], kind[1], kind[2]
    size = [rng.uniform(lo, hi) for lo, hi in zip(low, high)]
    centres = block_centres()
    bx, bz = rng.choice(centres), rng.choice(centres)
    half = BLOCK / 2
    if category == "building":
        yaw = rng.choice((0.0, 90.0)) + rng.uniform(-4.0, 4.0)
        reach = max(half - max(size[0], size[2]) / 2 - 3.0, 0.0)  # 3 m of pavement kept outside the buildings
        x, z = bx + rng.uniform(-reach, reach), bz + rng.uniform(-reach, reach)
    elif category == "wall":
        yaw = rng.choice((0.0, 90.0))
        reach = max(half - size[0] / 2 - 1.0, 0.0)
        x, z = bx + rng.uniform(-reach, reach), bz + rng.uniform(-reach, reach)
    elif category == "clutter":
        # On the pavement: within 3 m inside a block's edge, any side.
        yaw = rng.uniform(0.0, 360.0)
        along = rng.uniform(-half + 1.0, half - 1.0)
        inset = rng.uniform(0.5, 3.0)
        side = rng.randrange(4)
        x, z = ((bx + along, bz - half + inset), (bx + along, bz + half - inset),
                (bx - half + inset, bz + along), (bx + half - inset, bz + along))[side]
    else:
        # Parked by a kerb, in the street but outside its clear middle lane, lined up with the street.
        kerb_band = (STREET - LANE) / 2  # 3 m between the kerb and the lane
        offset = half + rng.uniform(0.3, kerb_band - 0.3)
        along = rng.uniform(-half, half)
        side = rng.randrange(4)
        if side < 2:
            yaw = 90.0
            x, z = bx + along, bz + (offset if side else -offset)
            size[0] = min(size[0], (kerb_band - 0.2) * 2)
        else:
            yaw = 0.0
            x, z = bx + (offset if side == 3 else -offset), bz + along
            size[0] = min(size[0], (kerb_band - 0.2) * 2)
    return (x, size[1] / 2, z), size, yaw


class Scene:
    def __init__(self):
        self.entities = []
        self.components = []
        self.next = 1

    def add(self, name, position=(0, 0, 0), scale=(1, 1, 1), rotation=(0, 0, 0, 1), parent=0):
        id = self.next
        self.next += 1
        p, s, q = position, scale, rotation
        self.entities.append(f'ENTITY {id} {parent} "{name}" {number(p[0])} {number(p[1])} {number(p[2])} '
                             f'{quat(q[0])} {quat(q[1])} {quat(q[2])} {quat(q[3])} '
                             f'{number(s[0])} {number(s[1])} {number(s[2])}')
        return id

    def mesh(self, id, color):
        self.components.append(f"MESH {id} cube {number(color[0])} {number(color[1])} {number(color[2])} 0.8 0 - - - 1 1")

    def camera(self, id, fov, near, far):
        self.components.append(f"CAMERA {id} {number(fov)} {number(near)} {number(far)} 1")

    def light(self, id, kind, color, intensity, shadows):
        self.components.append(f"LIGHT {id} {kind} {number(color[0])} {number(color[1])} {number(color[2])} {number(intensity)} "
                               f"10 25 35 {shadows}")

    def body(self, id, kind, sleep=1, lock=0):
        self.components.append(f"BODY {id} {kind} 0 0 0 0 0 0 0 0 1 {sleep} 0 {lock}")

    def box_collider(self, id, friction=0.8):
        # Half extents 0.5 in the entity's space: the entity's scale makes it the piece's size.
        self.components.append(f"COLLIDER {id} box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 {number(friction)} 0 0 0 "
                               f"{ALL_BITS} {ALL_BITS}")

    def capsule_collider(self, id, radius, half_height):
        self.components.append(f"COLLIDER {id} capsule 0 0 0 0 0 0 1 0.5 0.5 0.5 {number(radius)} {number(half_height)} "
                               f"130 0 0 0 1 {ALL_BITS} {ALL_BITS}")

    def environment(self, id):
        # Procedural sky (no image asset), as the reader takes it: source, image ref, sky/horizon/ground colours,
        # intensity, rotation, skybox, ev100, tone mapping, shadow quality and distance, AO, bloom.
        self.components.append("ENVIRONMENT " + str(id) + " procedural - 0.32 0.5 0.82 0.78 0.84 0.92 0.3 0.27 0.24 "
                               "22000 0 1 14.6 aces medium 50 1 1")

    def behavior(self, id, kind, **values):
        fields = " ".join(f"{k} {number(v)}" for k, v in values.items())
        self.components.append(f"BEHAVIOR {id} {kind} {len(values)}" + (f" {fields}" if fields else ""))

    def text(self):
        order = {"MESH": 0, "CAMERA": 1, "LIGHT": 2, "BODY": 3, "COLLIDER": 4, "ENVIRONMENT": 5, "BEHAVIOR": 6}
        records = sorted(self.components, key=lambda r: (int(r.split()[1]), order[r.split()[0]]))
        lines = [f"ENGINE_SCENE 8 {self.next} {len(self.entities)}"] + self.entities + [f"COMPONENTS {len(records)}"] + records
        return "\n".join(lines) + "\n"


def district(pieces, seed, kinds_count):
    rng = random.Random(seed)
    kinds = make_kinds(kinds_count, rng)
    s = Scene()
    rules = s.add("Game Rules")
    s.behavior(rules, "game_mode", time_limit=3600)
    env = s.add("Environment")
    s.environment(env)
    sun = s.add("Sun", (0, 60, 0), rotation=euler(-52, 38))
    s.light(sun, "directional", (1, 0.95, 0.86), 85000, 1)
    ground = s.add("Ground", (0, -0.5, 0), (SIZE + 20, 1, SIZE + 20))
    s.mesh(ground, (0.36, 0.36, 0.37))
    s.box_collider(ground)
    # The player stands at the crossing nearest the centre and looks down the street towards -Z (the engine's forward).
    crossing = -SIZE / 2 + PITCH * (BLOCKS // 2)  # 0 for six blocks
    player = s.add("Player", (crossing, 1.0, crossing + PITCH))
    s.body(player, "kinematic", sleep=0, lock=1)
    s.capsule_collider(player, 0.35, 0.55)
    s.behavior(player, "player", walk_speed=5, sprint_speed=8.5, jump_speed=5.2, acceleration=60, air_acceleration=12,
               look_sensitivity=0.0022, spawn_floor=-15)
    view = s.add("Camera", (0, 0.68, 0), parent=player)
    s.camera(view, 68, 0.1, 600)
    group = s.add("District")  # An empty marker; pieces stay at the root, as a flat placement list would put them.
    del group
    for i in range(pieces):
        k = rng.randrange(kinds_count)
        position, size, yaw = place(kinds[k], rng)
        id = s.add(f"{kinds[k][0]}_{k:03d}_{i + 1}", position, size, yaw_quaternion(yaw))
        s.mesh(id, kinds[k][3])
        s.box_collider(id)
    return s


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--pieces", type=int, required=True, help="placed pieces (boxes), 0 to 99,000")
    parser.add_argument("--seed", type=int, default=1, help="random seed; the same seed gives the same files")
    parser.add_argument("--kinds", type=int, default=200, help="kinds of piece (size range and colour), default 200")
    parser.add_argument("--out", type=pathlib.Path, required=True, help="the project folder to write")
    args = parser.parse_args()
    if not 0 <= args.pieces <= 99000:
        parser.error("--pieces must be 0 to 99,000 (the scene holds at most 100,000 entities)")
    if args.kinds < 1:
        parser.error("--kinds must be at least 1")
    out = args.out
    (out / "Assets").mkdir(parents=True, exist_ok=True)
    project = ["ENGINE_PROJECT 1", f'name "District {args.pieces}"', 'version "1.0"', f'start_scene "{SCENE_FILE}"',
               "window 1920 1080", "fullscreen 0", "vsync 0"]
    (out / "Game.project").write_text("\n".join(project) + "\n", encoding="utf-8", newline="\n")
    scene = district(args.pieces, args.seed, args.kinds)
    (out / SCENE_FILE).write_text(scene.text(), encoding="utf-8", newline="\n")
    print(f"{out / SCENE_FILE}: {len(scene.entities)} entities, {len(scene.components)} component records")


if __name__ == "__main__":
    main()
