#!/usr/bin/env python3
"""Writes the Third Person template's project (Milestone 10): its .meta files, materials, the rock model, the
Mannequin's animation graph (Milestone 11) and the test level. Run from anywhere: python -I generate_project.py

Everything it writes is committed, in ../Project. Rerun it after changing the layout here; asset IDs come from the paths
(SHA-1, the first 16 hex digits), as the Physics Shooter's generator does, so references stay valid. Not touched: the
Mannequin (copied from Samples/PhysicsShooter, see ../Project/ASSET_LICENSES.md), the scripts, Game.project, README.md,
.mcp.json and the recorded input in Tests/, which are written by hand.

The level runs along -Z from the start, the way the camera first looks: steps of 0.2 and 0.35 m, a 30 degree slope to a
ledge and a 45 degree one to a higher ledge, a 30 degree slope down, a narrow corridor whose far half has a low ceiling,
a yard with crates to push and a rock on a mesh collider, and the goal. Beside the way are what stops the character: a
0.5 m step and a 55 degree slope. The character_mover climbs 0.4 m and 50 degrees here, so 0.35 m and 45 degrees are
well within it and 0.5 m and 55 degrees well beyond.
"""
import hashlib
import math
import pathlib

TEMPLATE = pathlib.Path(__file__).resolve().parent.parent
ROOT = TEMPLATE / "Project"
ASSETS = ROOT / "Assets"
ALL_BITS = 18446744073709551615


def asset_id(path):
    return hashlib.sha1(path.encode()).hexdigest()[:16]


def ref(path):
    return f'{asset_id(path)} "{path}"' if path else "-"


def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode("utf-8"))


def write_meta(path, extra=()):
    write(ASSETS / (path + ".meta"), "\n".join([f"version = 1", f"id = {asset_id(path)}", *extra]) + "\n")


def number(v):
    v = round(float(v), 6)
    return repr(v) if v != int(v) else str(int(v))


def exact(v):
    """Rotations keep every digit, so they stay unit quaternions."""
    v = 0.0 if abs(v) < 1e-12 else float(v)
    return repr(v) if v != int(v) else str(int(v))


def material(name, base, metallic=0, roughness=0.7, emissive=(0, 0, 0), strength=1):
    path = f"materials/{name}.material"
    lines = ["ENGINE_MATERIAL 1", "base_color " + " ".join(map(number, base)), f"metallic {number(metallic)}",
             f"roughness {number(roughness)}", "emissive " + " ".join(map(number, emissive)),
             f"emissive_strength {number(strength)}"]
    write(ASSETS / path, "\n".join(lines) + "\n")
    write_meta(path)
    return path


GROUND = material("ground", (0.46, 0.48, 0.5, 1), roughness=0.9)
WALL = material("wall", (0.72, 0.7, 0.66, 1), roughness=0.85)
CLIMB = material("climbable", (0.3, 0.62, 0.38, 1), roughness=0.6)   # Green: the character goes up it.
STOP = material("too_high", (0.78, 0.22, 0.16, 1), roughness=0.6)    # Red: it stops the character.
CEILING = material("ceiling", (0.36, 0.4, 0.5, 1), roughness=0.8)
CRATE = material("crate", (0.62, 0.44, 0.24, 1), roughness=0.75)
ROCK_MAT = material("rock", (0.5, 0.47, 0.43, 1), roughness=0.95)
GOAL = material("goal", (1, 0.82, 0.2, 1), roughness=0.4, emissive=(1, 0.75, 0.15), strength=3)
MANNEQUIN = "models/Mannequin.glb"
ROCK = "models/rock.obj"
ANIMATION = "Scripts/CharacterAnimation.lua"
GRAPH = "Animation/Character.animgraph"
GOAL_SCRIPT = "Scripts/Goal.lua"
for kept in (MANNEQUIN, ANIMATION, GOAL_SCRIPT):
    write_meta(kept)
assert asset_id(MANNEQUIN) == "3587bebaf186dc15"  # The same ID as the Physics Shooter's copy.


# The Mannequin's animation graph (Milestone 11; the format is in the engine's docs/architecture/006-scene-format.md,
# "Animation graph files"). The character_mover feeds speed, vertical_speed, grounded and air_time every tick, after it
# moved, so the graph follows this tick's movement; CharacterAnimation.lua fires `roll`. Its rules are those the script
# followed in Milestone 10: idle below 0.3 m/s, a jump start on leaving the ground going up, a fall after 0.15 s off it,
# a landing held 0.35 s unless running on, and a roll of 1.1 s.
CHARACTER_GRAPH = """ENGINE_ANIMGRAPH 1
# The Mannequin's animation, written by tools/generate_project.py. Edit it in the editor (double-click it in the Asset
# Browser) or with any text editor; README.md says how.

# Fed by the character_mover every tick, after it moved.
param speed float 0 from character.speed                  # m/s across the ground
param vertical_speed float 0 from character.vertical_speed # m/s, up positive
param grounded bool 1 from character.grounded
param air_time float 0 from character.air_time            # s since it left the ground
# Fired by Scripts/CharacterAnimation.lua on the Roll action.
param roll trigger

blend 0.2   # s each crossfade takes, unless a transition says otherwise
start idle

state idle clip "Idle_Loop"
# Walk, jog and sprint blended by speed, their steps kept in time (sync): the character_mover walks at 4.5 m/s and
# sprints at 7, so those speeds show the jog and the sprint alone.
state move blend1d speed sync 1
point move 1.5 "Walk_Loop"
point move 4.5 "Jog_Fwd_Loop"
point move 7 "Sprint_Loop"
state jump_start clip "Jump_Start" loop 0
state jump_loop clip "Jump_Loop"
state land clip "Jump_Land" loop 0
state roll clip "Roll" loop 0

# From anywhere, as soon as the script fires it.
transition any roll blend 0.1 when roll

# On the ground.
transition idle move when speed > 0.3
transition move idle when speed <= 0.3

# Off the ground: going up on the first tick is a jump; 0.15 s off it without one is a fall.
transition idle jump_start when grounded == 0 and vertical_speed > 0.5 and air_time < 0.025
transition move jump_start when grounded == 0 and vertical_speed > 0.5 and air_time < 0.025
transition land jump_start when grounded == 0 and vertical_speed > 0.5 and air_time < 0.025
transition idle jump_loop when grounded == 0 and air_time >= 0.15
transition move jump_loop when grounded == 0 and air_time >= 0.15
transition land jump_loop when grounded == 0 and air_time >= 0.15
transition jump_start land when grounded
transition jump_start jump_loop exit 0.3
transition jump_start jump_loop when vertical_speed <= 0
transition jump_loop land when grounded

# Back on the ground: the landing shows for 0.35 s, cut short when running on.
transition land move when speed > 2.6
transition land move exit 0.35 when speed > 0.3
transition land idle exit 0.35

# A roll lasts 1.1 s, as long as the script carries the character.
transition roll move exit 1.1 when grounded and speed > 0.3
transition roll idle exit 1.1 when grounded
transition roll jump_loop exit 1.1 when grounded == 0
"""


def animation_graph():
    write(ASSETS / GRAPH, CHARACTER_GRAPH)
    write_meta(GRAPH)


def rock_obj():
    """A boulder: an icosahedron split once and pushed in and out by a fixed pattern, flattened, with flat normals. About
    3.2 m across and 1.3 m high, its base a little under the ground."""
    t = (1 + 5 ** 0.5) / 2
    points = [(-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t), (0, -1, -t), (0, 1, -t),
              (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1)]
    faces = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6),
             (7, 1, 8), (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7),
             (9, 8, 1)]
    points = [tuple(c / math.sqrt(sum(x * x for x in p)) for c in p) for p in points]
    middle = {}

    def half(a, b):
        key = (min(a, b), max(a, b))
        if key not in middle:
            m = [(points[a][i] + points[b][i]) / 2 for i in range(3)]
            n = math.sqrt(sum(x * x for x in m))
            points.append(tuple(x / n for x in m))
            middle[key] = len(points) - 1
        return middle[key]

    split = []
    for a, b, c in faces:
        ab, bc, ca = half(a, b), half(b, c), half(c, a)
        split += [(a, ab, ca), (b, bc, ab), (c, ca, bc), (ab, bc, ca)]
    shaped = []
    for i, (x, y, z) in enumerate(points):
        r = 1 + 0.16 * math.sin(i * 12.9898) + 0.08 * math.cos(i * 4.1414)
        shaped.append((x * r * 1.6, y * r * 0.6 + 0.6, z * r * 1.3))
    lines = ["# A boulder for the Third Person template, written by tools/generate_project.py."]
    lines += [f"v {number(x)} {number(y)} {number(z)}" for x, y, z in shaped]
    for k, (a, b, c) in enumerate(split):
        p, q, r = shaped[a], shaped[b], shaped[c]
        u = [q[i] - p[i] for i in range(3)]
        v = [r[i] - p[i] for i in range(3)]
        n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        length = math.sqrt(sum(x * x for x in n)) or 1
        lines.append("vn " + " ".join(number(x / length) for x in n))
    for k, (a, b, c) in enumerate(split):
        lines.append(f"f {a + 1}//{k + 1} {b + 1}//{k + 1} {c + 1}//{k + 1}")
    write(ASSETS / ROCK, "\n".join(lines) + "\n")
    write_meta(ROCK)


def yaw(degrees):
    h = math.radians(degrees) / 2
    return (0.0, math.sin(h), 0.0, math.cos(h))


def euler(pitch=0.0, yaw_degrees=0.0):
    """Unit quaternion (x, y, z, w): pitch around X first, then yaw around Y, in degrees."""
    p, y = math.radians(pitch) / 2, math.radians(yaw_degrees) / 2
    return (math.sin(p) * math.cos(y), math.cos(p) * math.sin(y), -math.sin(p) * math.sin(y), math.cos(p) * math.cos(y))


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
                             f'{exact(q[0])} {exact(q[1])} {exact(q[2])} {exact(q[3])} {number(s[0])} {number(s[1])} {number(s[2])}')
        return id

    def mesh(self, id, mat=None, model=None, shape="cube", uv=(1, 1)):
        self.components.append(f"MESH {id} {shape} 1 1 1 0.65 0 {ref(model)} - {ref(mat)} {number(uv[0])} {number(uv[1])}")

    def camera(self, id, fov, near, far):
        self.components.append(f"CAMERA {id} {number(fov)} {number(near)} {number(far)} 1")

    def light(self, id, intensity):
        self.components.append(f"LIGHT {id} directional 1 0.95 0.86 {number(intensity)} 10 25 35 1")

    def body(self, id, kind, sleep=1):
        self.components.append(f"BODY {id} {kind} 0 0 0 0 0 0 0 0 1 {sleep} 0 0")

    def collider(self, id, shape="box", half=(0.5, 0.5, 0.5), radius=0.5, half_height=0.5, center=(0, 0, 0), density=1000,
                 friction=0.8, model=None):
        line = (f"COLLIDER {id} {shape} {number(center[0])} {number(center[1])} {number(center[2])} 0 0 0 1 "
                f"{number(half[0])} {number(half[1])} {number(half[2])} {number(radius)} {number(half_height)} "
                f"{number(density)} {number(friction)} 0 0 0 {ALL_BITS} {ALL_BITS}")
        self.components.append(line + (f" {ref(model)}" if shape in ("mesh", "hull") else ""))

    def behavior(self, id, kind, **values):
        fields = " ".join(f"{k} {number(v)}" for k, v in values.items())
        self.components.append(f"BEHAVIOR {id} {kind} {len(values)}" + (f" {fields}" if fields else ""))

    def script(self, id, path, **values):
        fields = []
        for key, value in sorted(values.items()):
            if isinstance(value, str):
                fields.append(f'{key} t "{value}"')
            else:
                fields.append(f"{key} n {number(value)}")
        self.components.append(f"SCRIPT {id} {ref(path)} {len(fields)}" + (" " + " ".join(fields) if fields else ""))

    def animator(self, id, clip, graph=None):
        self.components.append(f'ANIMATOR {id} - "{clip}" 1 1 0 1')
        if graph:
            self.components.append(f"ANIMGRAPH {id} {ref(graph)}")

    def environment(self, id):
        self.components.append("ENVIRONMENT 1 procedural - 0.32 0.5 0.82 0.78 0.84 0.92 0.3 0.27 0.24 22000 0 1 14.6 aces medium 50 1 1"
                               .replace("ENVIRONMENT 1 ", f"ENVIRONMENT {id} "))

    def write(self, path):
        order = {"MESH": 0, "CAMERA": 1, "LIGHT": 2, "BODY": 3, "COLLIDER": 4, "ENVIRONMENT": 5, "BEHAVIOR": 6, "ANIMATOR": 8,
                 "ANIMGRAPH": 9, "SCRIPT": 10}
        records = sorted(self.components, key=lambda r: (int(r.split()[1]), order[r.split()[0]]))
        text = [f"ENGINE_SCENE 8 {self.next} {len(self.entities)}"] + self.entities + [f"COMPONENTS {len(records)}"] + records
        write(path, "\n".join(text) + "\n")


def block(s, name, center, size, mat, rotation=(0, 0, 0, 1)):
    """A static box: its centre and full size."""
    id = s.add(name, center, size, rotation)
    s.mesh(id, mat=mat, uv=(max(size[0], size[2]) / 2, max(size[1], 1) / 2))
    s.collider(id)
    return id


def ramp(s, name, x, foot_z, base, rise, degrees, width, mat, toward=-1):
    """A slope of `degrees`, `width` wide, from the ground at `base` at z = foot_z rising `rise` toward -Z (toward = -1) or
    +Z (toward = 1): a tilted slab whose top is the slope. Its low end runs on under the ground it starts from."""
    a = math.radians(degrees)
    thick, under = 0.4, 0.6
    run = rise / math.tan(a)
    # Along the slope, in (z, y): from under the foot to the top edge.
    start = (foot_z - toward * under * math.cos(a), base - under * math.sin(a))
    end = (foot_z + toward * run, base + rise)
    middle = ((start[0] + end[0]) / 2, (start[1] + end[1]) / 2)
    normal = (-toward * math.sin(a), math.cos(a))  # (z, y) of the slope's top.
    center = (x, middle[1] - thick / 2 * normal[1], middle[0] - thick / 2 * normal[0])
    length = math.dist(start, end)
    turn = -toward * a / 2  # About X: +a lifts the -Z end.
    return block(s, name, center, (width, thick, length), mat, (math.sin(turn), 0, 0, math.cos(turn)))


def level():
    s = Scene()
    env = s.add("Environment")
    s.environment(env)
    sun = s.add("Sun", (0, 20, 0), rotation=(-0.4144880622958475, 0.29261871889070007, 0.14271968522738726, 0.8498264664139349))
    s.light(sun, 85000)

    # The ground, with a low wall round it.
    block(s, "Ground", (0, -0.5, -24), (40, 1, 70), GROUND)
    for name, center, size in (("Wall North", (0, 0.6, -59.25), (41, 1.2, 0.5)), ("Wall South", (0, 0.6, 11.25), (41, 1.2, 0.5)),
                               ("Wall West", (-20.25, 0.6, -24), (0.5, 1.2, 70)), ("Wall East", (20.25, 0.6, -24), (0.5, 1.2, 70))):
        block(s, name, center, size, WALL)

    # The character: the Mannequin on a kinematic capsule, walked by the character_mover, animated by its graph (which
    # the mover feeds), and rolled by a script.
    player = s.add("Player", (0, 0, 0), rotation=yaw(180))
    s.mesh(player, model=MANNEQUIN)
    s.body(player, "kinematic", sleep=0)
    s.collider(player, "capsule", radius=0.3, half_height=0.6, center=(0, 0.9, 0), friction=0)
    s.behavior(player, "character_mover", speed=4.5, sprint_speed=7, jump_height=1.2, step_height=0.4, max_slope=50)
    animation_graph()
    s.animator(player, "Idle_Loop", graph=GRAPH)
    s.script(player, ANIMATION)

    camera = s.add("Camera", (0, 2.6, 4.2), rotation=euler(pitch=-12))
    s.camera(camera, 60, 0.05, 300)
    s.behavior(camera, "third_person_camera", distance=4, height=1.6, shoulder=0.5)

    # Steps: 0.2 and 0.35 m on the way, 0.5 m beside it.
    block(s, "Step 0.2 m", (0, 0.1, -6.5), (3, 0.2, 3), CLIMB)
    block(s, "Step 0.35 m", (0, 0.175, -11.5), (3, 0.35, 3), CLIMB)
    block(s, "Step 0.5 m (too high)", (-4.5, 0.25, -6.5), (3, 0.5, 3), STOP)

    # Slopes: up 30 degrees to a ledge 1 m high, up 45 degrees to one 2 m high, then down 30 degrees; 55 degrees beside.
    ramp(s, "Slope 30", 0, -16, 0, 1, 30, 3, CLIMB)
    top = -16 - 1 / math.tan(math.radians(30))
    block(s, "Ledge 1 m", (0, 0.5, (top - 20.5) / 2), (3, 1, top + 20.5), CLIMB)
    ramp(s, "Slope 45", 0, -20.5, 1, 1, 45, 3, CLIMB)
    block(s, "Ledge 2 m", (0, 1, -22.5), (3, 2, 2), CLIMB)
    ramp(s, "Slope 30 down", 0, -23.5 - 2 / math.tan(math.radians(30)), 0, 2, 30, 3, CLIMB, toward=1)
    ramp(s, "Slope 55 (too steep)", 4.5, -16, 0, 1.5, 55, 3, STOP)
    steep_top = -16 - 1.5 / math.tan(math.radians(55))
    block(s, "Steep ledge", (4.5, 0.75, (steep_top - 19) / 2), (3, 1.5, steep_top + 19), STOP)

    # A corridor 1.8 m wide and 12 long, a ceiling 2.2 m up over its far half: the camera's arm is pulled in.
    block(s, "Corridor Left", (-1.15, 1.5, -36), (0.5, 3, 12), WALL)
    block(s, "Corridor Right", (1.15, 1.5, -36), (0.5, 3, 12), WALL)
    block(s, "Low Ceiling", (0, 2.4, -39), (2.8, 0.4, 6), CEILING)

    # The yard: crates to push (one alone, three stacked, one by the rock), and a rock on a mesh collider.
    for i, (x, y, z) in enumerate(((3, 0.4, -45.5), (4.5, 0.4, -49), (5.4, 0.4, -49), (4.95, 1.2, -49), (-3, 0.4, -51))):
        crate = s.add(f"Crate {i + 1}", (x, y, z), (0.8, 0.8, 0.8))
        s.mesh(crate, mat=CRATE)
        s.body(crate, "dynamic")
        s.collider(crate, density=70, friction=0.6)
    rock_obj()
    rock = s.add("Rock", (-4.5, 0, -46.5), rotation=yaw(25))
    s.mesh(rock, mat=ROCK_MAT, model=ROCK)
    s.collider(rock, "mesh", model=ROCK)

    # The goal: a pad and a beacon over it. Goal.lua announces it on the HUD when the character gets there, then wins.
    goal = s.add("Goal", (0, 0.03, -54), (2, 0.06, 2))
    s.mesh(goal, mat=GOAL)
    s.script(goal, GOAL_SCRIPT)
    beacon = s.add("Goal Beacon", (0, 1.5, -54), (0.15, 3, 0.15))
    s.mesh(beacon, mat=GOAL)

    s.write(ROOT / "Scenes" / "level.scene")
    return s


if __name__ == "__main__":
    scene = level()
    print(f"wrote {ROOT}: {len(scene.entities)} entities, {len(scene.components)} components")
