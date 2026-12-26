"""Writes the test projects of the Milestone 12 limits run, area render-physics.

    python -I gen.py <scratch folder> <kind> <count> [options...]

Prints the project folder it wrote. Every project is <scratch>/<kind>_<count>[_<tag>]/ with Game.project, one scene
(test.scene) and the assets it uses: the shooter sample's Mannequin.glb and WaterBottle.glb (copied with their .meta
ids), effects, scripts and images written here. Formats: CLAUDE.md "Content formats", Engine/Scene/src/Serialization.cpp.

Kinds (count = the thing that is stepped):
  cubes N [shadow=off|low|medium|high] [dist=60]   N built-in cubes on a ground, sun with shadows, camera over them
  point N [shadows=0|1] [cubes=400]               N point lights over 400 cubes
  spot N [shadows=0|1] [cubes=400]                N spot lights pointing down over 400 cubes
  skinned N                                       N Mannequins playing Walk_Loop (ANIMATOR), no physics
  particles N [max=20000] [rate=20000]            N emitters of one looping effect (lifetime 1 s)
  texture S                                       one cube textured with an S x S PNG
  boxes N [sleep=1] [shape=box|sphere]            N dynamic bodies dropped in jittered columns onto a static ground
  hulls N [model=bottle|cylinder]                 N dynamic Hull colliders dropped onto the ground: WaterBottle.glb x 4, or a
                                                  16-sided cylinder OBJ written here (34 points)
  ragdolls N                                      N Mannequins with RAGDOLL (on demand); a script calls ragdoll() on tick 10
  movers N                                        N character_mover capsules on a ground (input: hold MoveForward)
  rays N [statics=1000]                           one script casting N rays per tick over 1000 static boxes
"""
import math
import pathlib
import random
import shutil
import struct
import sys
import zlib

REPO = pathlib.Path(__file__).resolve().parents[5]
SAMPLE = REPO / "Samples" / "PhysicsShooter" / "Assets"
MANNEQUIN = '3587bebaf186dc15 "models/Mannequin.glb"'
BOTTLE = '6a2acfb8df4bd25e "models/WaterBottle.glb"'
ALL = "18446744073709551615"
CYLINDER = '0000000000000c01 "models/cylinder.obj"'


def cylinder_obj(assets, sides=16):
    """A closed cylinder, radius 0.5, height 1, centred: 2 * sides + 2 points."""
    path = assets / "models" / "cylinder.obj"
    if path.exists():
        return
    lines = []
    for y in (-0.5, 0.5):
        for i in range(sides):
            a = 2 * math.pi * i / sides
            lines.append(f"v {0.5 * math.cos(a):.6f} {y} {0.5 * math.sin(a):.6f}")
    lines += ["v 0 -0.5 0", "v 0 0.5 0"]
    bottom, top = 2 * sides + 1, 2 * sides + 2
    for i in range(sides):
        a, b = i + 1, (i + 1) % sides + 1
        lines.append(f"f {a} {b} {b + sides} {a + sides}")
        lines.append(f"f {bottom} {b} {a}")
        lines.append(f"f {top} {a + sides} {b + sides}")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    write_meta(path, "0000000000000c01")


def quat_x(deg):
    a = math.radians(deg) / 2
    return (math.sin(a), 0.0, 0.0, math.cos(a))


def quat_y(deg):
    a = math.radians(deg) / 2
    return (0.0, math.sin(a), 0.0, math.cos(a))


class Scene:
    def __init__(self):
        self.ents, self.comps, self.next = [], [], 1

    def entity(self, name, p, q=(0, 0, 0, 1), s=(1, 1, 1), parent=0):
        eid = self.next
        self.next += 1
        f = lambda v: " ".join(repr(x) for x in v)
        self.ents.append(f'ENTITY {eid} {parent} "{name}" {f(p)} {f(q)} {f(s)}')
        return eid

    def add(self, line):
        self.comps.append(line)

    def text(self):
        return (f"ENGINE_SCENE 8 {self.next} {len(self.ents)}\n" + "\n".join(self.ents) + f"\nCOMPONENTS {len(self.comps)}\n"
                + "\n".join(self.comps) + "\n")


def env(sc, quality="medium", dist=60):
    e = sc.entity("Environment", (0, 0, 0))
    sc.add(f"ENVIRONMENT {e} procedural - 0.32 0.5 0.82 0.78 0.84 0.92 0.3 0.27 0.24 25000 0 1 15 aces {quality} {dist} 1 1")


def sun(sc, shadows=1):
    e = sc.entity("Sun", (0, 50, 0), quat_x(-50))
    sc.add(f"LIGHT {e} directional 1 0.95 0.86 85000 10 25 35 {shadows}")


def camera(sc, p, pitch):
    e = sc.entity("Camera", p, quat_x(pitch))
    sc.add(f"CAMERA {e} 68 0.1 1000 1")


def ground(sc, half=60, collider=True):
    e = sc.entity("Ground", (0, -0.5, 0), s=(2 * half, 1, 2 * half))
    sc.add(f"MESH {e} cube 0.35 0.35 0.35 0.9 0 - - - 1 1")
    if collider:
        sc.add(f"COLLIDER {e} box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 {ALL} {ALL}")


def cube_field(sc, n, half, rng, collider=False):
    side = max(1, math.ceil(math.sqrt(n)))
    step = 2 * half / side
    for k in range(n):
        i, j = divmod(k, side)
        x, z = -half + (i + 0.5) * step, -half + (j + 0.5) * step
        h = rng.uniform(0.5, 3)
        e = sc.entity(f"Cube {k}", (x, h / 2, z), quat_y(rng.uniform(0, 90)), (0.8 * step / 1.5, h, 0.8 * step / 1.5))
        c = rng.uniform(0.3, 0.9)
        sc.add(f"MESH {e} cube {c:.3f} {c:.3f} {c:.3f} 0.8 0 - - - 1 1")
        if collider:
            sc.add(f"COLLIDER {e} box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 {ALL} {ALL}")


def write_meta(path, ident):
    path.with_name(path.name + ".meta").write_text(f"version = 1\nid = {ident}\n", encoding="utf-8", newline="\n")


def png(path, size):
    """A size x size RGB PNG: a checker of 64 px squares, written row by row (no image library)."""
    row_a = bytearray()
    row_b = bytearray()
    for x in range(size):
        on = (x // 64) % 2
        row_a += bytes((200, 80, 40) if on else (40, 120, 200))
        row_b += bytes((40, 120, 200) if on else (200, 80, 40))
    comp = zlib.compressobj(6)
    chunks = []
    for y in range(size):
        chunks.append(comp.compress(b"\x00" + (row_a if (y // 64) % 2 == 0 else row_b)))
    chunks.append(comp.flush())
    data = b"".join(chunks)

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", data) + chunk(b"IEND", b""))


def main():
    root, kind, n = pathlib.Path(sys.argv[1]), sys.argv[2], int(sys.argv[3])
    opts = dict(a.split("=", 1) for a in sys.argv[4:])
    tag = "".join(f"_{k}{v}" for k, v in sorted(opts.items()))
    proj = root / f"{kind}_{n}{tag}"
    assets = proj / "Assets"
    if proj.exists():
        shutil.rmtree(proj)
    (assets / "models").mkdir(parents=True)
    for m in ("Mannequin.glb", "WaterBottle.glb"):
        shutil.copy(SAMPLE / "models" / m, assets / "models" / m)
        shutil.copy(SAMPLE / "models" / (m + ".meta"), assets / "models" / (m + ".meta"))
    rng = random.Random(1212)
    sc = Scene()

    if kind == "cubes":
        env(sc, opts.get("shadow", "medium"), opts.get("dist", "60"))
        sun(sc)
        half = max(20.0, math.sqrt(n) * 1.5)
        camera(sc, (0, half * 0.8, half * 1.3), -35)
        ground(sc, half, False)
        cube_field(sc, n, half, rng)
    elif kind in ("point", "spot"):
        shadows = int(opts.get("shadows", "0"))
        env(sc, "medium", 60)
        sun(sc)
        camera(sc, (0, 30, 48), -35)
        ground(sc, 40, False)
        cube_field(sc, int(opts.get("cubes", "400")), 38, rng)
        side = max(1, math.ceil(math.sqrt(n)))
        step = 76 / side
        for k in range(n):
            i, j = divmod(k, side)
            x, z = -38 + (i + 0.5) * step, -38 + (j + 0.5) * step
            if kind == "point":
                e = sc.entity(f"Point {k}", (x, 4, z))
                sc.add(f"LIGHT {e} point {rng.uniform(0.5, 1):.3f} {rng.uniform(0.5, 1):.3f} {rng.uniform(0.5, 1):.3f} 20000 {max(step * 1.5, 4):.3f} 25 35 {shadows}")
            else:
                e = sc.entity(f"Spot {k}", (x, 6, z), quat_x(-90))
                sc.add(f"LIGHT {e} spot {rng.uniform(0.5, 1):.3f} {rng.uniform(0.5, 1):.3f} {rng.uniform(0.5, 1):.3f} 40000 {max(step * 2, 8):.3f} 25 40 {shadows}")
    elif kind == "skinned":
        env(sc)
        sun(sc)
        side = max(1, math.ceil(math.sqrt(n)))
        half = side * 1.0
        camera(sc, (0, half * 0.9 + 3, half * 1.4 + 4), -35)
        ground(sc, half + 2, False)
        for k in range(n):
            i, j = divmod(k, side)
            e = sc.entity(f"Walker {k}", (-half + (i + 0.5) * 2, 0, -half + (j + 0.5) * 2), quat_y(rng.uniform(0, 360)))
            sc.add(f"MESH {e} cube 1 1 1 0.65 0 {MANNEQUIN} - - 1 1")
            sc.add(f'ANIMATOR {e} - "Walk_Loop" 1 1 {rng.uniform(0, 1):.3f} 1')
    elif kind == "particles":
        mx, rate = int(opts.get("max", "20000")), opts.get("rate", "20000")
        (assets / "effects").mkdir()
        fx = assets / "effects" / "load.effect"
        fx.write_text(f"ENGINE_EFFECT 1\nduration 1\nrate {rate}\nlifetime 1 1\nspeed 1 4\ncone 40\nsize 0 0.08 1 0.04\n"
                      f"color 0 1 0.6 0.2 1 1 1 0.3 0.1 0\nblend additive\nmax_particles {mx}\n", encoding="utf-8", newline="\n")
        write_meta(fx, "00000000000e0f01")
        env(sc)
        sun(sc)
        side = max(1, math.ceil(math.sqrt(n)))
        camera(sc, (0, side * 1.5 + 4, side * 3 + 6), -30)
        ground(sc, side * 2 + 2, False)
        for k in range(n):
            i, j = divmod(k, side)
            e = sc.entity(f"Emitter {k}", (-side * 2 + (i + 0.5) * 4, 0.1, -side * 2 + (j + 0.5) * 4))
            sc.add(f'EMITTER {e} 00000000000e0f01 "effects/load.effect" 1 1 1')
    elif kind == "texture":
        (assets / "textures").mkdir()
        img = assets / "textures" / f"checker_{n}.png"
        png(img, n)
        write_meta(img, "0000000000000e01")
        env(sc)
        sun(sc)
        camera(sc, (0, 2, 4), -20)
        e = sc.entity("Textured", (0, 1, 0), s=(2, 2, 2))
        sc.add(f'MESH {e} cube 1 1 1 0.8 0 - 0000000000000e01 "textures/checker_{n}.png" - 1 1')
    elif kind in ("boxes", "hulls"):
        sleep = int(opts.get("sleep", "1"))
        shape = opts.get("shape", "box")
        env(sc)
        sun(sc)
        side = max(1, math.ceil(math.sqrt(n / 10)))  # columns of about 10
        half = side * 0.75
        camera(sc, (0, half + 8, half * 1.6 + 10), -30)
        ground(sc, half + 10, True)
        for k in range(n):
            col, layer = k % (side * side), k // (side * side)
            i, j = divmod(col, side)
            x = -half + (i + 0.5) * 1.5 + rng.uniform(-0.3, 0.3)
            z = -half + (j + 0.5) * 1.5 + rng.uniform(-0.3, 0.3)
            y = 1 + layer * 1.2
            q = (rng.uniform(-0.2, 0.2), rng.uniform(-1, 1), rng.uniform(-0.2, 0.2), 1.0)
            ql = math.sqrt(sum(v * v for v in q))
            q = tuple(v / ql for v in q)
            if kind == "hulls":
                model, scale = BOTTLE, 4
                if opts.get("model") == "cylinder":
                    model, scale = CYLINDER, 0.8
                    cylinder_obj(assets)
                e = sc.entity(f"Bottle {k}", (x, y, z), q, (scale, scale, scale))
                sc.add(f"MESH {e} cube 1 1 1 0.65 0 {model} - - 1 1")
                sc.add(f"BODY {e} dynamic 0 0 0 0 0 0 0 0 1 {sleep} 0 0")
                sc.add(f"COLLIDER {e} hull 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 {ALL} {ALL} {model}")
            else:
                e = sc.entity(f"Body {k}", (x, y, z), q, (0.8, 0.8, 0.8))
                sc.add(f"MESH {e} {'sphere' if shape == 'sphere' else 'cube'} 0.8 0.6 0.3 0.8 0 - - - 1 1")
                sc.add(f"BODY {e} dynamic 0 0 0 0 0 0 0 0 1 {sleep} 0 0")
                sc.add(f"COLLIDER {e} {shape} 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 {ALL} {ALL}")
    elif kind == "ragdolls":
        (assets / "Scripts").mkdir()
        lua = assets / "Scripts" / "Fall.lua"
        lua.write_text("local Fall = { properties = {} }\n\nfunction Fall:tick(dt)\n  if engine.ticks() == 10 then\n"
                       "    self.entity:ragdoll()\n  end\nend\n\nreturn Fall\n", encoding="utf-8", newline="\n")
        write_meta(lua, "0000000000000f01")
        env(sc)
        sun(sc)
        side = max(1, math.ceil(math.sqrt(n)))
        half = side * 1.25
        camera(sc, (0, half + 4, half * 1.5 + 6), -30)
        ground(sc, half + 4, True)
        for k in range(n):
            i, j = divmod(k, side)
            e = sc.entity(f"Doll {k}", (-half + (i + 0.5) * 2.5, 0, -half + (j + 0.5) * 2.5), quat_y(rng.uniform(0, 360)))
            sc.add(f"MESH {e} cube 1 1 1 0.65 0 {MANNEQUIN} - - 1 1")
            sc.add(f'ANIMATOR {e} - "Walk_Loop" 1 1 0 1')
            sc.add(f"RAGDOLL {e} 1 1000 40 20 0.5")
            sc.add(f'SCRIPT {e} 0000000000000f01 "Scripts/Fall.lua" 0')
    elif kind == "movers":
        env(sc)
        sun(sc)
        side = max(1, math.ceil(math.sqrt(n)))
        half = side * 1.0
        camera(sc, (0, half + 6, half * 1.5 + 30), -30)
        ground(sc, half + 40, True)
        for k in range(n):
            i, j = divmod(k, side)
            e = sc.entity(f"Character {k}", (-half + (i + 0.5) * 2, 0.05, -half + (j + 0.5) * 2))
            sc.add(f"MESH {e} cube 0.4 0.7 0.9 0.8 0 - - - 1 1")
            sc.add(f"BODY {e} kinematic 0 0 0 0 0 0 0 0 1 0 0 0")
            sc.add(f"COLLIDER {e} capsule 0 0.9 0 0 0 0 1 0.5 0.5 0.5 0.3 0.6 1000 0 0 0 0 {ALL} {ALL}")
            sc.add(f"BEHAVIOR {e} character_mover 5 speed 4.5 sprint_speed 7 jump_height 1.2 step_height 0.4 max_slope 50")
    elif kind == "rays":
        statics = int(opts.get("statics", "1000"))
        (assets / "Scripts").mkdir()
        lua = assets / "Scripts" / "Rays.lua"
        lua.write_text("local Rays = { properties = { count = 1 } }\n\nfunction Rays:tick(dt)\n  local hits = 0\n"
                       "  local down = Vec3(0, -1, 0)\n  for i = 1, self.count do\n"
                       "    local x = (i * 7919) % 100 - 50\n    local z = (i * 104729) % 100 - 50\n"
                       "    if engine.raycast(Vec3(x, 30, z), down, 100) then hits = hits + 1 end\n  end\n"
                       "  self.hits = hits\nend\n\nreturn Rays\n", encoding="utf-8", newline="\n")
        write_meta(lua, "0000000000000f02")
        env(sc)
        sun(sc)
        camera(sc, (0, 60, 90), -35)
        ground(sc, 55, True)
        cube_field(sc, statics, 50, rng, collider=True)
        e = sc.entity("Caster", (0, 0, 0))
        sc.add(f'SCRIPT {e} 0000000000000f02 "Scripts/Rays.lua" 1 count n {n}')
    else:
        raise SystemExit(f"unknown kind {kind}")

    (proj / "test.scene").write_text(sc.text(), encoding="utf-8", newline="\n")
    (proj / "Game.project").write_text(f'ENGINE_PROJECT 1\nname "Limits {kind} {n}"\nstart_scene "test.scene"\n',
                                       encoding="utf-8", newline="\n")
    print(proj)


if __name__ == "__main__":
    main()
