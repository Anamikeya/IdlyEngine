#!/usr/bin/env python3
"""Writes a project with a full room: many different objects, each with a model and three textures of its own (Milestone 14, slice 0).

    python -I generate_full_room.py --out <project folder> [--objects 100 200 300] [--start 300] [--divide 1] [--checks] [--interactive]
                                 [--compressed] [--seed 1]

One scene a size, room_<objects>.scene: a room 12 by 9 by 3 metres with walls, a ceiling and a window the sun shines through with
shadows, and the fixed 60 s camera tour between the furniture. Every fifth object is a large one on the floor (0.5 to 0.85 m) with
four small ones on it. No two objects share anything: 300 objects are 300 models of about 800 triangles, 300 materials and 900
textures. A large object's colour and normal maps are 1024 texels wide and a small one's 512; the mask (occlusion, roughness, metal) is
half that. --divide 4 makes them all four times narrower, for a phone that has to hold them uncompressed.

--checks adds scenes that check a tool or a phone, the first two of them with the tour:
  textures_0.scene, textures_4.scene   differ in four 2048 textures only, to check a tool that measures graphics memory
  still_room.scene                     the largest room from a camera that stands still, to photograph before and after something
  still_textures.scene                 a normal map alone, a colour with one, a mask, and all three together, close by, the sun low from the
                                       left: whether bumps stand out where they should and are lit from the right side
In the two still scenes nothing moves and the sun has no shadows, as a phone draws them without, so a PC's capture shows the same.

--interactive adds interactive_<objects>.scene, the largest room once more with every object interactive (Milestone 14, slice 8a;
interactive_room.py beside this has how): what the engine's interactions cost with so many is read there.

The pictures are streaks that compress well as PNG, so the files are small, but decoded and on the graphics card they take what
any picture of their size takes. --compressed asks for compressed textures when the project is packaged (slice 6b); for a phone
that takes minutes the first time. The same arguments give the same files, byte for byte. Nothing outside --out is written.
"""
import argparse
import importlib.util
import math
import pathlib
import random
import struct
import sys
import zlib

ROOM = (12.0, 9.0, 3.0)  # Inside, x, z and y.
WALL = 0.2
MOST_OBJECTS = 300
AISLE = (4.15, 2.5)  # The tour's path: half its width and depth.
BOARD_ROWS = 8  # Different rows of a picture: within what PNG's compression looks back on.


def import_beside(name, folder="room"):
    """A Python file of tools/<folder>, found also with python -I."""
    path = pathlib.Path(__file__).resolve().parents[1] / folder / f"{name}.py"
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.dont_write_bytecode = True
    spec.loader.exec_module(module)
    return module


district = import_beside("generate_district", "district")  # Part, Scene and glb, which the district's generator made first.
number, asset_id = district.number, district.asset_id

TOUR = """-- The full room's camera (tools/room/generate_full_room.py): once round the aisle in 60 seconds, the same way every run.
-- It moves by ticks, not by clock time, so a tick shows the same view on any machine, whatever the frame rate.
local Tour = {}

local x, z = %s, %s
local corners = { { -x, z }, { x, z }, { x, -z }, { -x, -z }, { -x, z } }
local ticks = 3600
local eye, down = 1.6, -10
local ahead = 1.5 -- Looks at the path this many metres on, so it turns into a corner rather than at it.

function Tour:start()
  self.tick_count = 0
  self.length = 4 * (x + z)
end

function Tour:point(along)
  along = math.fmod(along, self.length)
  for i = 2, #corners do
    local a, b = corners[i - 1], corners[i]
    local part = math.abs(b[1] - a[1]) + math.abs(b[2] - a[2])
    if along <= part then
      return a[1] + (b[1] - a[1]) * along / part, a[2] + (b[2] - a[2]) * along / part
    end
    along = along - part
  end
  return corners[1][1], corners[1][2]
end

function Tour:tick(dt)
  local along = self.length * self.tick_count / ticks
  self.tick_count = self.tick_count + 1
  local at_x, at_z = self:point(along)
  local to_x, to_z = self:point(along + ahead)
  local yaw = math.deg(math.atan(at_x - to_x, at_z - to_z))
  self.entity.position = Vec3(at_x, eye, at_z)
  self.entity.rotation = Quat.axis_angle(Vec3(0, 1, 0), yaw) * Quat.axis_angle(Vec3(1, 0, 0), down)
end

return Tour
""" % AISLE


def png_file(width, height, packed):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) + chunk(b"IDAT", packed) + chunk(b"IEND", b""))


def png(width, height, rng, channels):
    """An RGB picture of streaks: each channel's values lie between the two given."""
    rows = []
    for _ in range(BOARD_ROWS):
        row = bytearray(width * 3)
        for c, (low, high) in enumerate(channels):
            table = bytes(low + (high - low) * v // 255 for v in range(256))
            row[c::3] = rng.randbytes(width).translate(table)
        rows.append(b"\0" + bytes(row))
    data = b"".join(rows[rng.randrange(BOARD_ROWS)] for _ in range(height))
    return png_file(width, height, zlib.compress(data, 1))


def picture_of(size, texel):
    """An RGB picture whose texel(x, y) gives three numbers of 0 to 1, x and y too, from the top left."""
    rows = bytearray()
    for y in range(size):
        rows.append(0)
        for x in range(size):
            rows += bytes(round(255 * min(max(v, 0), 1)) for v in texel((x + 0.5) / size, (y + 0.5) / size))
    return png_file(size, size, zlib.compress(bytes(rows), 6))


def studs(x, y):
    """A normal map: 4 by 4 round studs, in every other place a dent as deep. Green points up the picture, as glTF has it."""
    column, row = int(x * 4), int(y * 4)
    across, down = (x * 4 - column) * 2 - 1, (y * 4 - row) * 2 - 1
    far = math.hypot(across, down) / 0.8
    if far >= 1:
        return 0.5, 0.5, 1
    way = (1 if (column + row) % 2 == 0 else -1) * 0.8 * math.sin(math.pi * far) / max(far, 1e-6) / 0.8
    nx, ny = across * way, -down * way
    return nx / 2 + 0.5, ny / 2 + 0.5, math.sqrt(max(1 - nx * nx - ny * ny, 0)) / 2 + 0.5


def planks(x, y):
    """A colour: six boards with their own brown and a grain."""
    board = int(x * 6)
    dark = 0.75 + 0.1 * math.sin(board * 2.4) + 0.1 * math.sin(40 * x + 3 * math.sin(9 * y + board)) - (0.4 if x * 6 - board < 0.04 else 0)
    return 0.72 * dark, 0.47 * dark, 0.27 * dark


def worn(x, y):
    """A mask: occlusion darker to the edges, rough and smooth in stripes, the right half metal."""
    return 1 - 0.6 * max(abs(2 * x - 1), abs(2 * y - 1)) ** 4, 0.55 + 0.35 * math.sin(y * 8 * math.pi), 1 if x > 0.5 else 0


def box(size, relief):
    """A box of about 800 triangles standing on y = 0, every other inner point of its sides pushed in."""
    part = district.Part()
    w, h, d = size
    x, z, n = w / 2, d / 2, 8
    part.patch((-x, 0, z), (w, 0, 0), (0, h, 0), n, n, relief)
    part.patch((x, 0, -z), (-w, 0, 0), (0, h, 0), n, n, relief)
    part.patch((x, 0, z), (0, 0, -d), (0, h, 0), n, n, relief)
    part.patch((-x, 0, -z), (0, 0, d), (0, h, 0), n, n, relief)
    part.patch((-x, h, z), (w, 0, 0), (0, 0, -d), n, n, relief / 4)
    part.patch((-x, 0, -z), (w, 0, 0), (0, 0, d), n, n)
    return part


def turned(size, rng):
    """A turned thing, such as a vase, of about 800 triangles: a curve of its own round a standing axis."""
    part = district.Part()
    w, h, d = size
    around, up = 20, 20
    a, b, c = rng.uniform(0.15, 0.3), rng.uniform(1, 3), rng.uniform(0, math.tau)
    curve = [1 - a + a * math.sin(c + b * math.pi * j / up) for j in range(up + 1)]
    widest = max(curve)
    curve[0] = curve[-1] = 0.02
    points, triangles = [], []
    for j, r in enumerate(curve):
        for i in range(around + 1):
            angle = math.tau * i / around
            points.append([math.cos(angle) * r / widest * w / 2, h * max(j - 1, 0) / (up - 1) if j < up else h, -math.sin(angle) * r / widest * d / 2])
            part.uvs.append((i / around, 1 - j / up))
    for j in range(up):
        for i in range(around):
            p = j * (around + 1) + i
            q = p + around + 1
            triangles += [(p, p + 1, q + 1), (p, q + 1, q)]
    part._add(points, triangles, 0)
    return part


def spots():
    """Where the large ones stand: along the walls, then on an island in the middle, with the way they face."""
    x, z = ROOM[0] / 2 - 0.47, ROOM[1] / 2 - 0.47
    found = []
    across, along = 13, 8
    for i in range(across):
        at = -x + 2 * x * i / (across - 1)
        found += [(at, -z, 0), (at, z, 180)]
    for i in range(1, along + 1):
        at = -z + 2 * z * i / (along + 1)
        found += [(-x, at, 90), (x, at, 270)]
    for row in (-0.9, 0, 0.9):
        found += [(-2.7 + 0.9 * i, row, 0) for i in range(7)]
    return found


class Room:
    def __init__(self, out, divide, seed):
        self.out, self.divide, self.seed = out, divide, seed
        self.files = 0

    def write(self, path, data, settings=""):
        file = self.out / "Assets" / path
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(data if isinstance(data, bytes) else data.encode())
        district.write_text(file.with_name(file.name + ".meta"), f"version = 1\nid = {asset_id(path)}\n{settings}")
        self.files += 1

    def picture(self, path, size, rng, channels, srgb):
        self.write(path, png(size, size, rng, channels), "" if srgb else "texture.srgb = false\n")

    def material(self, path, colour=None, normal=None, mask=None, metallic=1, roughness=1):
        ref = lambda p: f'{asset_id(p)} "{p}"' if p else "-"
        self.write(path, f"ENGINE_MATERIAL 1\nbase_color 1 1 1 1\nmetallic {metallic}\nroughness {roughness}\n"
                         "emissive 0 0 0\nemissive_strength 1\nnormal_scale 1\n"
                         "occlusion_strength 1\nalpha_mode opaque\nalpha_cutoff 0.5\ndouble_sided 0\nuv_scale 1 1\n"
                         f"base_color_map {ref(colour)}\nmetallic_roughness_map {ref(mask)}\nnormal_map {ref(normal)}\nocclusion_map {ref(mask)}\nemissive_map -\n")

    def object(self, i):
        """The i-th object's files, the same whatever the scenes hold; its size."""
        rng = random.Random(self.seed * 1000 + i)
        large = i % 5 == 0
        name = f"Room/object_{i:03d}"
        if large:
            size = (rng.uniform(0.6, 0.84), rng.uniform(0.45, 0.9), rng.uniform(0.6, 0.84))
            part = box(size, rng.uniform(0.005, 0.03))
        else:
            size = (rng.uniform(0.1, 0.22), rng.uniform(0.08, 0.35), rng.uniform(0.1, 0.22))
            part = turned(size, rng) if i % 2 else box(size, rng.uniform(0.002, 0.01))
        self.write(name + ".glb", district.glb(name.split("/")[1], [(part, (1, 1, 1), 1, 1)]))
        wide = (1024 if large else 512) // self.divide
        base = [rng.randrange(40, 200) for _ in range(3)]
        self.picture(name + "_colour.png", wide, rng, [(c, min(255, c + 50)) for c in base], True)
        self.picture(name + "_normal.png", wide, rng, [(116, 140), (116, 140), (245, 255)], False)
        rough = rng.randrange(60, 180)
        self.picture(name + "_mask.png", wide // 2, rng, [(200, 255), (rough, rough + 60), (0, 0) if rng.random() < 0.8 else (200, 255)], False)
        self.material(name + ".material", name + "_colour.png", name + "_normal.png", name + "_mask.png")
        return size


def mesh(s, id, colour, model=None, material=None):
    ref = lambda p: f'{asset_id(p)} "{p}"' if p else "-"
    s.components.append(f"MESH {id} cube {number(colour[0])} {number(colour[1])} {number(colour[2])} 0.8 0 {ref(model)} - {ref(material)} 1 1")


def still_textures():
    """Four panels before a wall. The room's own walls would keep the sun out only where shadows are drawn, so there are none."""
    s = district.Scene()
    s.behavior(s.add("Game Rules"), "game_mode", time_limit=3600)
    s.environment(s.add("Environment"))
    s.light(s.add("Sun", (0, 20, 0), rotation=district.euler(-30, -60)), "directional", (1, 0.95, 0.86), 85000, 0)
    ground = s.add("Ground", (0, -0.1, 0), (30, 0.2, 30))
    mesh(s, ground, (0.45, 0.45, 0.45))
    s.box_collider(ground)
    s.camera(s.add("Still Camera", (0, 1.15, 3.1)), 50, 0.05, 100)  # Before the player's camera: a scene is seen through its first.
    for i, name in enumerate(("normal", "colour_normal", "mask", "all")):
        mesh(s, s.add(f"panel_{name}", (-2.1 + 1.4 * i, 1.15, 0), (1.3, 1.3, 0.2)), (1, 1, 1), None, f"Check/still_{name}.material")
    player = s.add("Player", (0, 1.0, 12))  # Behind the camera.
    s.body(player, "kinematic", sleep=0, lock=1)
    s.capsule_collider(player, 0.35, 0.55)
    s.behavior(player, "player", walk_speed=5, sprint_speed=8.5, jump_speed=5.2, acceleration=60, air_acceleration=12, look_sensitivity=0.0022,
               spawn_floor=-15)
    s.camera(s.add("Camera", (0, 0.68, 0), parent=player), 60, 0.05, 100)
    return s


def base_scene(ceiling=True, still=False, visitor=None):
    """The rules, the sky, the sun, the walls, the camera's tour and the player. `still`: the camera stays where the tour starts and looks
    across the room, and the sun has no shadows. `visitor(scene)` puts somebody else and their camera there, in place of tour and player."""
    s = district.Scene()
    if not visitor:
        s.behavior(s.add("Game Rules"), "game_mode", time_limit=3600)
    s.environment(s.add("Environment"))
    sun = s.add("Sun", (0, 20, 0), rotation=district.euler(-35, 20))
    s.light(sun, "directional", (1, 0.95, 0.86), 85000, 0 if still else 1)
    x, z, high = ROOM
    # The window, 5 by 1.7 m, is in the wall on the sun's side, +Z.
    window_x, low, top = 2.5, 0.9, 2.6
    side = (x / 2 - window_x) / 2 + window_x
    pieces = [("Floor", (0, -WALL / 2, 0), (x, WALL, z), (0.45, 0.36, 0.27)),
              ("Wall West", (-x / 2 - WALL / 2, high / 2, 0), (WALL, high, z), (0.75, 0.73, 0.68)),
              ("Wall East", (x / 2 + WALL / 2, high / 2, 0), (WALL, high, z), (0.75, 0.73, 0.68)),
              ("Wall North", (0, high / 2, -z / 2 - WALL / 2), (x, high, WALL), (0.68, 0.72, 0.75)),
              ("Wall South Left", (-side, high / 2, z / 2 + WALL / 2), (x / 2 - window_x, high, WALL), (0.68, 0.72, 0.75)),
              ("Wall South Right", (side, high / 2, z / 2 + WALL / 2), (x / 2 - window_x, high, WALL), (0.68, 0.72, 0.75)),
              ("Wall South Below", (0, low / 2, z / 2 + WALL / 2), (2 * window_x, low, WALL), (0.68, 0.72, 0.75)),
              ("Wall South Above", (0, (top + high) / 2, z / 2 + WALL / 2), (2 * window_x, high - top, WALL), (0.68, 0.72, 0.75))]
    if ceiling:
        pieces.append(("Ceiling", (0, high + WALL / 2, 0), (x, WALL, z), (0.85, 0.85, 0.83)))
    for name, position, size, colour in pieces:
        id = s.add(name, position, size)
        mesh(s, id, colour)
        s.box_collider(id)
    if visitor:
        visitor(s)
        return s
    # Before the player's camera: a scene is seen through its first.
    tour = s.add("Still Camera", (-AISLE[0], 1.6, AISLE[1]), rotation=district.euler(-18, -58)) if still else s.add("Tour Camera", (-AISLE[0], 1.6, AISLE[1]))
    s.camera(tour, 60, 0.05, 100)
    if not still:
        s.script(tour, "Scripts/RoomTour.lua")
    player = s.add("Player", (0, 1.0, AISLE[1]))
    s.body(player, "kinematic", sleep=0, lock=1)
    s.capsule_collider(player, 0.35, 0.55)
    s.behavior(player, "player", walk_speed=5, sprint_speed=8.5, jump_speed=5.2, acceleration=60, air_acceleration=12, look_sensitivity=0.0022,
               spawn_floor=-15)
    s.camera(s.add("Camera", (0, 0.68, 0), parent=player), 60, 0.05, 100)
    return s


def placed(count, sizes, seed):
    """Where each object stands, on its foot: position and turn in degrees."""
    places = spots()
    random.Random(seed).shuffle(places)
    for i in range(count):
        x, z, facing = places[i // 5]
        height, turn = 0.0, facing
        if i % 5:
            rng = random.Random(seed * 2000 + i)
            corner = i % 5 - 1
            x += 0.17 if corner % 2 else -0.17
            z += 0.17 if corner // 2 else -0.17
            height, turn = sizes[i - i % 5][1], rng.uniform(0, 360)
        yield i, (x, height, z), turn


def room_scene(count, sizes, seed, still=False):
    s = base_scene(still=still)
    for i, position, turn in placed(count, sizes, seed):
        id = s.add(f"object_{i:03d}", position, rotation=district.yaw_quaternion(turn))
        mesh(s, id, (1, 1, 1), f"Room/object_{i:03d}.glb", f"Room/object_{i:03d}.material")
        s.box_collider(id, size=sizes[i])
    return s


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--out", type=pathlib.Path, required=True, help="the project folder to write")
    parser.add_argument("--objects", type=int, nargs="+", default=[100, 200, 300], help="objects, a scene each, 5 to 300")
    parser.add_argument("--start", type=int, help="the size the game opens with, the largest by default")
    parser.add_argument("--divide", type=int, choices=(1, 2, 4, 8), default=1, help="textures this many times narrower")
    parser.add_argument("--checks", action="store_true", help="add the scenes that check a tool or a phone")
    parser.add_argument("--interactive", action="store_true", help="add the largest room with every object interactive")
    parser.add_argument("--compressed", action="store_true", help="write the line 'textures compressed' into Game.project")
    parser.add_argument("--name", default="Full Room", help="the game's name")
    parser.add_argument("--seed", type=int, default=1)
    args = parser.parse_args()
    sizes = sorted(set(args.objects))
    if not 5 <= sizes[0] or not sizes[-1] <= MOST_OBJECTS:
        parser.error(f"--objects are 5 to {MOST_OBJECTS}")
    start = sizes[-1] if args.start is None else args.start
    if start not in sizes:
        parser.error("--start must be one of --objects")
    room = Room(args.out, args.divide, args.seed)
    room.write("Scripts/RoomTour.lua", TOUR)
    objects = [room.object(i) for i in range(sizes[-1])]
    scenes = {f"room_{count}.scene": room_scene(count, objects, args.seed) for count in sizes}
    if args.checks:
        rng = random.Random(args.seed)
        for i in range(4):
            room.picture(f"Check/check_{i}.png", 2048, rng, [(30 * i, 30 * i + 80)] * 3, True)
            room.material(f"Check/check_{i}.material", f"Check/check_{i}.png")
        for count in (0, 4):
            s = base_scene()
            for i in range(4):
                id = s.add(f"check_{i}", (-3 + 2 * i, 0.5, 0))
                mesh(s, id, (1, 1, 1), None, f"Check/check_{i}.material" if count else None)
            scenes[f"textures_{count}.scene"] = s
        for name, texel, srgb in (("normal", studs, False), ("colour", planks, True), ("mask", worn, False)):
            room.write(f"Check/still_{name}.png", picture_of(512, texel), "" if srgb else "texture.srgb = false\n")
        maps = {"colour": "Check/still_colour.png", "normal": "Check/still_normal.png", "mask": "Check/still_mask.png"}
        # Without a mask a panel is as rough as the material says, and no metal.
        for name, uses in (("normal", ["normal"]), ("colour_normal", ["colour", "normal"]), ("mask", ["mask"]), ("all", ["colour", "normal", "mask"])):
            room.material(f"Check/still_{name}.material", **{use: maps[use] for use in uses}, metallic=1 if "mask" in uses else 0, roughness=1 if "mask" in uses else 0.6)
        scenes["still_textures.scene"] = still_textures()
        scenes["still_room.scene"] = room_scene(sizes[-1], objects, args.seed, still=True)
    if args.interactive:
        import_beside("interactive_room").write(sys.modules[__name__], room, scenes, sizes[-1], objects)
    first = f"room_{start}.scene"
    for name, scene in scenes.items():
        district.write_text(args.out / name, scene.text())
    lines = ["ENGINE_PROJECT 1", f'name "{args.name}"', 'version "1.0"', f'start_scene "{first}"'] + [f'package_scene "{name}"' for name in scenes if name != first]
    if args.compressed:
        lines.append("textures compressed")
    district.write_text(args.out / "Game.project", "\n".join(lines) + "\n")
    texels = sum(2 * w * w + (w // 2) ** 2 for w in ((1024 if i % 5 == 0 else 512) // args.divide for i in range(sizes[-1])))
    print(f"{args.out}: {', '.join(scenes)}; {room.files} assets; the {sizes[-1]} objects' textures are {texels * 4 / 2 ** 20:,.0f} MiB decoded and "
          f"{texels * 16 / 3 / 2 ** 20:,.0f} MiB with their mips, uncompressed")


if __name__ == "__main__":
    main()
