#!/usr/bin/env python3
"""Writes a placeholder district: a whole, minimal project of pieces on a street grid, for measuring large scenes.

    python -I generate_district.py --pieces 20000 --seed 1 --out <project folder>
        [--mode entities|instances] [--models <folder>] [--horde <agents> [--navigation]] [--tour] [--kinds 200]
        [--lod-count 3] [--lod-ratio 0.25] [--lod-error 0.05]

The district is 300 m by 300 m, centred on the origin, Y up, metres (the engine's axes). Six by six city blocks of
38 m, with 12 m streets between them and around the edge. Every piece is an entity with a built-in cube mesh (scaled
to its size) and a static box collider: buildings and walls inside the blocks, clutter on the pavements, parked cars
and barriers by the kerbs. The middle 6 m of each street is kept clear, so a player or a horde can walk every street.

Each piece is one of `--kinds` kinds (200 by default, the brief's "about 200 meshes"): a kind fixes the piece's
category, its size range and its colour. Without --models the kinds differ only by size and colour; all of them draw the
same built-in cube. The middle 6 m of every street is checked to be clear before anything is written.

--models <folder> writes one model a kind into Assets/<folder> (kind_000.glb and on, each with its .meta) and uses
them: buildings, walls and clutter are boxes with a gable roof, cars have a cabin and wheels. Each has two materials
(the kind's colour, and a roof or trim), its pivot on the ground at its middle, and more triangles than its shape needs,
so levels of detail have something to take away. A piece is its kind's model scaled to the piece's size; the pieces
stand where the cubes stand. Each .meta asks for levels of detail (Milestone 12, slice 3): --lod-count of them, the model
itself among them (3; 1 for none), each with --lod-ratio of the triangles of the one before and straying from the model by
at most --lod-error of its longest side. Only the .meta files differ by these three.

--mode entities (the default) writes one entity a piece. --mode instances writes one entity a kind with an INSTANCES
record (docs/MILESTONE_12_PLAN.md 2.1) holding the same pieces; an engine without that record (before Milestone 12's
slice 2) refuses the scene, naming it.

--horde N adds spawners in the streets that bring N walking Mannequins (the Physics Shooter's model, copied) within a
few seconds. The player has no health behavior, so it stands and is never killed. --navigation adds an entity with a
horde_navigation behavior (slice 6): the horde finds its way in tiles and its agents steer clear of each other.

--tour adds a camera that a script flies round the streets, 800 m in 3,600 ticks (60 s) and round again: at eye height,
and up to 30 m along the east street. It is the scene's first primary camera, so the game is seen through it.

Besides the pieces the scene has a ground slab, a sun, a procedural sky, game rules with a long time limit, and a
player (a kinematic capsule on a character mover, Milestone 11) with its camera, standing at a crossing and looking
along a street. Those are 7 entities more than --pieces.

The same arguments give the same files, byte for byte. Nothing outside --out is written. The folder gets Game.project,
district.scene, district.json (the district's rectangle, what was asked for and what to expect) and an Assets folder;
files already there with other names are left alone. The renderables to expect are printed: one a piece as entities, and
for instance sets two a tile, one the camera sees and one for shadows (Engine/Renderer's InstanceTiles.hpp).
"""
import argparse
import hashlib
import json
import math
import pathlib
import random
import shutil
import struct

SIZE = 300.0           # The district, metres, square, centred on the origin.
BLOCKS = 6             # Blocks along each side.
STREET = 12.0          # Street width between blocks, and around the edge (half of it on each side of the edge blocks).
PITCH = SIZE / BLOCKS  # 50: one block and one street.
BLOCK = PITCH - STREET  # 38
LANE = 6.0             # The middle of each street, kept clear of pieces.
ALL_BITS = 18446744073709551615
SCENE_FILE = "district.scene"
MIN_TILE, MAX_TILES = 64, 64  # A set is split only while each half keeps MIN_TILE and a MAX_TILES-th of the set.
MANNEQUIN = "models/Mannequin.glb"
AGENTS_PER_SPAWNER = 50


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
        # Parked by a kerb, in the street but outside its clear middle lane, lined up with the street. Its whole width
        # stays in the kerb band, and near a corner its whole length stays out of the crossing street's lane.
        kerb_band = (STREET - LANE) / 2  # 3 m between the kerb and the lane
        offset = half + rng.uniform(0.3, kerb_band - size[0] / 2)
        reach = min(half, half + kerb_band - size[2] / 2)
        along = rng.uniform(-reach, reach)
        side = rng.randrange(4)
        if side < 2:
            yaw = 90.0
            x, z = bx + along, bz + (offset if side else -offset)
        else:
            yaw = 0.0
            x, z = bx + (offset if side == 3 else -offset), bz + along
    return (x, size[1] / 2, z), size, yaw


def in_lane(centre, size, yaw):
    """How far a piece reaches into the kept-clear middle of any street, metres; 0 for a piece outside them all."""
    c, s = abs(math.cos(math.radians(yaw))), abs(math.sin(math.radians(yaw)))
    half = (size[0] / 2 * c + size[2] / 2 * s, size[0] / 2 * s + size[2] / 2 * c)
    deepest = 0.0
    for at, reach in ((centre[0], half[0]), (centre[2], half[1])):
        for i in range(BLOCKS + 1):
            deepest = max(deepest, LANE / 2 + reach - abs(at - (-SIZE / 2 + PITCH * i)))
    return 0.0 if deepest < 1e-9 else deepest


def asset_id(path):
    """An asset's id from its path, as the repository's other generators make it."""
    return hashlib.sha1(path.encode()).hexdigest()[:16]


# ---- Models (--models) ----
class Part:
    """One material's triangles. A patch is a grid of quads with shared vertices and smooth normals of its own."""

    def __init__(self):
        self.positions, self.normals, self.uvs, self.indices = [], [], [], []

    def patch(self, origin, u, v, nu, nv, relief=0.0):
        """The parallelogram from `origin` along u and v (u x v points out), every other inner vertex pushed in by relief."""
        cross = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        length = math.sqrt(sum(c * c for c in cross))
        out = [c / length for c in cross]
        first = len(self.positions)
        grid = []
        for j in range(nv + 1):
            for i in range(nu + 1):
                push = relief if 0 < i < nu and 0 < j < nv and i % 2 and j % 2 else 0.0
                grid.append([origin[a] + u[a] * i / nu + v[a] * j / nv - out[a] * push for a in range(3)])
                self.uvs.append((i / nu, 1 - j / nv))
        triangles = []
        for j in range(nv):
            for i in range(nu):
                a = j * (nu + 1) + i
                b, c, d = a + 1, a + nu + 2, a + nu + 1
                triangles += [(a, b, c), (a, c, d)]
        self._add(grid, triangles, first)

    def triangle(self, a, b, c):
        first = len(self.positions)
        self.uvs += [(0, 1), (1, 1), (0.5, 0)]
        self._add([a, b, c], [(0, 1, 2)], first)

    def _add(self, points, triangles, first):
        sums = [[0.0, 0.0, 0.0] for _ in points]
        for a, b, c in triangles:
            e = [points[b][k] - points[a][k] for k in range(3)]
            f = [points[c][k] - points[a][k] for k in range(3)]
            n = (e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0])
            for at in (a, b, c):
                for k in range(3):
                    sums[at][k] += n[k]
            self.indices += [first + a, first + b, first + c]
        for n in sums:
            length = math.sqrt(sum(k * k for k in n))
            self.normals.append([k / length for k in n])
        self.positions += points


def steps(length, spacing, most):
    """An even number of cells of about `spacing` along `length`, from 2 to `most`."""
    return min(max(2, 2 * round(length / spacing / 2)), most)


def gabled_box(walls, roof, size, low, eave, top, spacing, relief):
    """A box `size` (x, z) wide from y = low to the eave, and a gable roof on it up to `top`, its ridge along the longer side."""
    w, d = size[0] / 2, size[1] / 2
    nx, nz, ny = steps(size[0], spacing, 24), steps(size[1], spacing, 24), steps(eave - low, spacing, 32)
    up = (0, eave - low, 0)
    walls.patch((-w, low, d), (2 * w, 0, 0), up, nx, ny, relief)
    walls.patch((w, low, -d), (-2 * w, 0, 0), up, nx, ny, relief)
    walls.patch((w, low, d), (0, 0, -2 * d), up, nz, ny, relief)
    walls.patch((-w, low, -d), (0, 0, 2 * d), up, nz, ny, relief)
    rise = top - eave
    if size[0] >= size[1]:
        across = steps(math.hypot(d, rise), spacing, 12)
        roof.patch((-w, eave, d), (2 * w, 0, 0), (0, rise, -d), nx, across, relief / 2)
        roof.patch((w, eave, -d), (-2 * w, 0, 0), (0, rise, d), nx, across, relief / 2)
        walls.triangle((w, eave, d), (w, eave, -d), (w, top, 0))
        walls.triangle((-w, eave, -d), (-w, eave, d), (-w, top, 0))
    else:
        across = steps(math.hypot(w, rise), spacing, 12)
        roof.patch((w, eave, d), (0, 0, -2 * d), (-w, rise, 0), nz, across, relief / 2)
        roof.patch((-w, eave, -d), (0, 0, 2 * d), (w, rise, 0), nz, across, relief / 2)
        walls.triangle((-w, eave, d), (w, eave, d), (0, top, 0))
        walls.triangle((w, eave, -d), (-w, eave, -d), (0, top, 0))


def wheel(part, x, y, z, radius, width, sides=12):
    """A wheel on an axle along x."""
    ring = [(math.cos(2 * math.pi * i / sides) * radius, math.sin(2 * math.pi * i / sides) * radius) for i in range(sides)]
    for i in range(sides):
        (y0, z0), (y1, z1) = ring[i], ring[(i + 1) % sides]
        a, b = (x + width / 2, y + y0, z + z0), (x + width / 2, y + y1, z + z1)
        c, d = (x - width / 2, y + y0, z + z0), (x - width / 2, y + y1, z + z1)
        part.triangle(a, c, d)
        part.triangle(a, d, b)
        part.triangle((x + width / 2, y, z), a, b)
        part.triangle((x - width / 2, y, z), d, c)


def model_parts(category, size):
    """The two parts of a kind's model: x and z centred, y from 0 to size[1], filling `size` exactly."""
    body, trim = Part(), Part()
    w, h, d = size
    if category == "building":
        gabled_box(body, trim, (w, d), 0, h * 0.88, h, 1.5, 0.15)
    elif category == "wall":
        gabled_box(body, trim, (w, d), 0, h * 0.92, h, 0.75, 0.02)
    elif category == "clutter":
        gabled_box(body, trim, (w, d), 0, h * 0.8, h, max(w, h, d) / 6, min(w, h, d) * 0.04)
    else:
        radius = min(h * 0.22, 0.45)
        # Between bumpers: a low body the full size, and a cabin with a shallow gable on it.
        half = (w / 2, d / 2)
        low, belt = radius * 0.8, h * 0.6
        gabled_box(body, body, (w, d), low, belt - 0.02, belt, 0.6, 0.02)
        cabin = Part()
        gabled_box(cabin, cabin, (w * 0.86, d * 0.5), belt - 0.02, h * 0.94, h, 0.5, 0.02)
        first = len(trim.positions)
        trim.positions += cabin.positions
        trim.normals += cabin.normals
        trim.uvs += cabin.uvs
        trim.indices += [first + i for i in cabin.indices]
        for x in (-half[0] + 0.15, half[0] - 0.15):
            for z in (-d * 0.32, d * 0.32):
                wheel(trim, x, radius, z, radius, 0.22)
    return body, trim


def glb(name, parts):
    """A self-contained .glb of (part, linear colour, roughness, metallic) each with its own material."""
    blob, views, accessors, primitives, materials = bytearray(), [], [], [], []

    def store(data, target, component, count, kind, bounds=None):
        while len(blob) % 4:
            blob.append(0)
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data), "target": target})
        blob.extend(data)
        accessors.append({"bufferView": len(views) - 1, "componentType": component, "count": count, "type": kind, **(bounds or {})})
        return len(accessors) - 1

    for part, colour, roughness, metallic in parts:
        flat = lambda rows: struct.pack(f"<{sum(map(len, rows))}f", *(v for row in rows for v in row))
        stored = [struct.unpack("<3f", struct.pack("<3f", *p)) for p in part.positions]
        bounds = {"min": [min(p[k] for p in stored) for k in range(3)], "max": [max(p[k] for p in stored) for k in range(3)]}
        count = len(part.positions)
        attributes = {"POSITION": store(flat(part.positions), 34962, 5126, count, "VEC3", bounds),
                      "NORMAL": store(flat(part.normals), 34962, 5126, count, "VEC3"),
                      "TEXCOORD_0": store(flat(part.uvs), 34962, 5126, count, "VEC2")}
        indices = store(struct.pack(f"<{len(part.indices)}I", *part.indices), 34963, 5125, len(part.indices), "SCALAR")
        primitives.append({"attributes": attributes, "indices": indices, "material": len(materials)})
        materials.append({"pbrMetallicRoughness": {"baseColorFactor": [round(c, 4) for c in colour] + [1],
                                                   "roughnessFactor": roughness, "metallicFactor": metallic}})
    while len(blob) % 4:
        blob.append(0)
    document = {"asset": {"version": "2.0", "generator": "generate_district.py"}, "scene": 0, "scenes": [{"nodes": [0]}],
                "nodes": [{"mesh": 0, "name": name}], "meshes": [{"name": name, "primitives": primitives}],
                "materials": materials, "accessors": accessors, "bufferViews": views, "buffers": [{"byteLength": len(blob)}]}
    text = json.dumps(document, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    return (struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(text) + 8 + len(blob)) + struct.pack("<I4s", len(text), b"JSON") + text +
            struct.pack("<I4s", len(blob), b"BIN\0") + bytes(blob))


def make_model(k, kind):
    """A kind's model at the middle of its size range: (size, .glb bytes, triangles)."""
    size = tuple((lo + hi) / 2 for lo, hi in zip(kind[1], kind[2]))
    body, trim = model_parts(kind[0], size)
    linear = [c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4 for c in kind[3]]
    car = kind[0] == "street"
    dark = [c * 0.35 for c in linear] if not car else [0.02, 0.02, 0.025]
    data = glb(f"kind_{k:03d}", [(body, linear, 0.45 if car else 0.85, 0), (trim, dark, 0.6, 0)])
    return size, data, (len(body.indices) + len(trim.indices)) // 3


def tiles_of(points, least=0):
    """The tiles a set of (x, z) is split into: halved at the middle of its longer side while both halves keep enough."""
    least = least or max(MIN_TILE, math.ceil(len(points) / MAX_TILES))
    if len(points) < 2 * least:
        return 1
    spread = [max(p[a] for p in points) - min(p[a] for p in points) for a in (0, 1)]
    axis = 0 if spread[0] >= spread[1] else 1
    points = sorted(points, key=lambda p: (p[axis], p[1 - axis]))
    middle = len(points) // 2
    return tiles_of(points[:middle], least) + tiles_of(points[middle:], least)


TOUR = """-- The district's fixed camera tour, written by tools/district/generate_district.py: once round these corners of the
-- streets every 3,600 ticks (60 s), looking where it goes; up to 30 m and looking down along the east street. It counts
-- ticks, so every run sees the same.
local Tour = {}

local corners = {
  { 0, 50 }, { 0, -100 }, { 100, -100 }, { 100, 100 }, { -50, 100 }, { -50, 0 }, { 0, 0 }, { 0, 50 },
}
local ticks = 3600
local eye, high = 1.7, 30
local ahead = 8 -- Looks at the path this many metres on, so it turns into a corner rather than at it.

function Tour:start()
  self.tick_count = 0
  self.starts = { 0 }
  for i = 2, #corners do
    local a, b = corners[i - 1], corners[i]
    self.starts[i] = self.starts[i - 1] + math.sqrt((b[1] - a[1]) ^ 2 + (b[2] - a[2]) ^ 2)
  end
  self.length = self.starts[#corners]
end

function Tour:point(along)
  along = math.fmod(along, self.length)
  local i = 1
  while along > self.starts[i + 1] do
    i = i + 1
  end
  local part = (along - self.starts[i]) / (self.starts[i + 1] - self.starts[i])
  local a, b = corners[i], corners[i + 1]
  local lift = i == 3 and math.sin(part * math.pi) or 0
  return a[1] + (b[1] - a[1]) * part, a[2] + (b[2] - a[2]) * part, lift
end

function Tour:tick(dt)
  local along = self.length * self.tick_count / ticks
  self.tick_count = self.tick_count + 1
  local x, z, lift = self:point(along)
  local to_x, to_z = self:point(along + ahead)
  local yaw = math.deg(math.atan(x - to_x, z - to_z))
  self.entity.position = Vec3(x, eye + (high - eye) * lift, z)
  self.entity.rotation = Quat.axis_angle(Vec3(0, 1, 0), yaw) * Quat.axis_angle(Vec3(1, 0, 0), -25 * lift)
end

return Tour
"""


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

    def mesh(self, id, color, model=None):
        ref = f'{asset_id(model)} "{model}"' if model else "-"
        self.components.append(f"MESH {id} cube {number(color[0])} {number(color[1])} {number(color[2])} 0.8 0 {ref} - - 1 1")

    def instances(self, id, placements):
        """The plan's 2.1: relative to the entity, which stands at the origin. One record, its I lines a part of it."""
        lines = [f"INSTANCES {id} box 1 {len(placements)}"]
        for p, s, q in placements:
            lines.append("I " + " ".join([number(v) for v in p] + [quat(v) for v in q] + [number(v) for v in s]))
        self.components.append("\n".join(lines))

    def camera(self, id, fov, near, far):
        self.components.append(f"CAMERA {id} {number(fov)} {number(near)} {number(far)} 1")

    def light(self, id, kind, color, intensity, shadows):
        self.components.append(f"LIGHT {id} {kind} {number(color[0])} {number(color[1])} {number(color[2])} {number(intensity)} "
                               f"10 25 35 {shadows}")

    def body(self, id, kind, sleep=1, lock=0):
        self.components.append(f"BODY {id} {kind} 0 0 0 0 0 0 0 0 1 {sleep} 0 {lock}")

    def box_collider(self, id, friction=0.8, size=None):
        # In the entity's space, whose scale makes it the piece's size: half extents 0.5 round a cube's middle, or a
        # model's own, standing on its pivot.
        centre = f"0 {number(size[1] / 2)} 0" if size else "0 0 0"
        extents = " ".join(number(v / 2) for v in size) if size else "0.5 0.5 0.5"
        self.components.append(f"COLLIDER {id} box {centre} 0 0 0 1 {extents} 0.5 0.5 1000 {number(friction)} 0 0 0 "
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

    def script(self, id, path):
        self.components.append(f'SCRIPT {id} {asset_id(path)} "{path}" 0')

    def animator(self, id, clip):
        self.components.append(f'ANIMATOR {id} - "{clip}" 1 1 0 1')

    def text(self):
        order = {"MESH": 0, "INSTANCES": 1, "CAMERA": 2, "LIGHT": 3, "BODY": 4, "COLLIDER": 5, "ENVIRONMENT": 6, "BEHAVIOR": 7,
                 "ANIMATOR": 8, "ANIMGRAPH": 9, "SCRIPT": 10, "INTERACT": 11}
        records = sorted(self.components, key=lambda r: (int(r.split()[1]), order[r.split()[0]]))
        lines = [f"ENGINE_SCENE 8 {self.next} {len(self.entities)}"] + self.entities + [f"COMPONENTS {len(records)}"] + records
        return "\n".join(lines) + "\n"


def add_horde(s, agents, mannequin_id):
    """Spawners in the inner streets between the crossings, AGENTS_PER_SPAWNER each: rows along Z first, then along X."""
    inner = [-SIZE / 2 + PITCH * i for i in range(1, BLOCKS)]
    streets = [(x, z, False) for z in block_centres() for x in inner] + [(x, z, True) for z in inner for x in block_centres()]
    wanted = min(-(-agents // AGENTS_PER_SPAWNER), len(streets))
    chosen = [streets[i * len(streets) // wanted] for i in range(wanted)]
    for i, (x, z, along_x) in enumerate(chosen):
        share = agents // wanted + (1 if i < agents % wanted else 0)
        id = s.add(f"Spawner {i + 1}", (x, 0, z))
        s.components.append(f'MESH {id} cube 1 1 1 0.65 0 {mannequin_id} "{MANNEQUIN}" - - 1 1')
        s.animator(id, "Walk_Loop")
        s.behavior(id, "horde_spawner", rate=share / 2, max_alive=share, total=share, speed_min=1.1, speed_max=1.6,
                   runner_chance=0.1, area_x=15 if along_x else 2.5, area_z=2.5 if along_x else 15)


def district(args, model_folder):
    """The scene, its kinds, their models as (path, size, bytes, triangles) or none, and each piece's kind and (x, z)."""
    rng = random.Random(args.seed)
    kinds = make_kinds(args.kinds, rng)
    models = None
    if model_folder:
        models = []
        for k, kind in enumerate(kinds):
            size, data, triangles = make_model(k, kind)
            models.append((f"{model_folder}/kind_{k:03d}.glb", size, data, triangles))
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
    if args.tour:
        tour = s.add("Tour Camera", (0, 1.7, 50))  # Before the player's camera: a scene is seen through its first.
        s.camera(tour, 68, 0.1, 600)
        s.script(tour, "Scripts/DistrictTour.lua")
    # The player stands at the crossing nearest the centre and looks down the street towards -Z (the engine's forward).
    crossing = -SIZE / 2 + PITCH * (BLOCKS // 2)  # 0 for six blocks
    player = s.add("Player", (crossing, 1.0, crossing + PITCH))
    s.body(player, "kinematic", sleep=0, lock=1)
    s.capsule_collider(player, 0.35, 0.55)
    s.behavior(player, "player", walk_speed=5, sprint_speed=8.5, jump_speed=5.2, acceleration=60, air_acceleration=12,
               look_sensitivity=0.0022, spawn_floor=-15)
    view = s.add("Camera", (0, 0.68, 0), parent=player)
    s.camera(view, 68, 0.1, 600)
    s.add("District")  # An empty marker; pieces stay at the root, as a flat placement list would put them.
    if args.horde:
        if args.navigation:
            s.behavior(s.add("Horde Navigation"), "horde_navigation", tile=16, cell=0.5, avoidance=1)
        add_horde(s, args.horde, "3587bebaf186dc15")  # The id in the sample's Mannequin.glb.meta, copied beside it.
    placed = []
    sets = {}
    for i in range(args.pieces):
        k = rng.randrange(args.kinds)
        position, size, yaw = place(kinds[k], rng)
        deep = in_lane(position, size, yaw)
        if deep > 0:
            raise SystemExit(f"piece {i + 1} ({kinds[k][0]}) reaches {deep:.3f} m into a street's clear lane: a bug in place()")
        placed.append((k, (position[0], position[2])))
        scale = size
        if models:
            scale = [a / b for a, b in zip(size, models[k][1])]
            position = (position[0], 0, position[2])
        if args.mode == "instances":
            sets.setdefault(k, []).append((position, scale, yaw_quaternion(yaw)))
            continue
        id = s.add(f"{kinds[k][0]}_{k:03d}_{i + 1}", position, scale, yaw_quaternion(yaw))
        s.mesh(id, (1, 1, 1) if models else kinds[k][3], models[k][0] if models else None)
        s.box_collider(id, size=models[k][1] if models else None)
    for k in sorted(sets):
        id = s.add(f"{kinds[k][0]}_{k:03d}")
        s.mesh(id, (1, 1, 1) if models else kinds[k][3], models[k][0] if models else None)
        s.instances(id, sets[k])
    return s, kinds, models, placed


def expectations(placed, models):
    """What the renderer will be asked for: renderables as entities, and as tiled instance sets."""
    by_kind = {}
    for k, at in placed:
        by_kind.setdefault(k, []).append(at)
    fixed = lambda metres: sum(len({(math.floor(x / metres), math.floor(z / metres)) for x, z in points}) for points in by_kind.values())
    found = {"kinds_used": len(by_kind), "entity_renderables": len(placed) + 1,
             "instance_renderables": 2 * sum(tiles_of(points) for points in by_kind.values()) + 1,
             "fixed_32m_tiles": fixed(32), "fixed_64m_tiles": fixed(64)}
    if models:
        found["model_triangles"] = sum(m[3] for m in models)
        found["placed_triangles"] = sum(models[k][3] for k, _ in placed)
    return found


def write_text(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--pieces", type=int, required=True, help="placed pieces, 0 to 99,000 (200,000 as instances)")
    parser.add_argument("--seed", type=int, default=1, help="random seed; the same seed gives the same files")
    parser.add_argument("--kinds", type=int, default=200, help="kinds of piece (size range and colour), default 200")
    parser.add_argument("--mode", choices=("entities", "instances"), default="entities", help="an entity a piece, or an instance set a kind")
    parser.add_argument("--models", metavar="FOLDER", help="write a model a kind into this folder of Assets and place those, not cubes")
    parser.add_argument("--lod-count", type=int, default=3, metavar="N", help="levels of detail of each model, itself among them, 1 to 4")
    parser.add_argument("--lod-ratio", type=float, default=0.25, metavar="R", help="the share of triangles each level keeps of the one before")
    parser.add_argument("--lod-error", type=float, default=0.05, metavar="E", help="how far a level may stray, a share of the model's longest side")
    parser.add_argument("--horde", type=int, default=0, metavar="N", help="walking agents spawned in the streets, 0 to 4,096")
    parser.add_argument("--navigation", action="store_true", help="the horde finds its way in tiles (horde_navigation); needs --horde")
    parser.add_argument("--tour", action="store_true", help="add the fixed 60 s camera tour")
    parser.add_argument("--out", type=pathlib.Path, required=True, help="the project folder to write")
    args = parser.parse_args()
    most = 99000 if args.mode == "entities" else 200000
    if not 0 <= args.pieces <= most:
        parser.error(f"--pieces must be 0 to {most:,} with --mode {args.mode} (a scene's limit)")
    if not 1 <= args.kinds <= 1000:
        parser.error("--kinds must be 1 to 1,000")
    if not 0 <= args.horde <= 4096:
        parser.error("--horde must be 0 to 4,096 (what a horde holds)")
    if args.navigation and not args.horde:
        parser.error("--navigation needs --horde")
    if not 1 <= args.lod_count <= 4 or not 0 < args.lod_ratio < 1 or not 0 < args.lod_error <= 1:
        parser.error("--lod-count is 1 to 4, --lod-ratio above 0 and below 1, --lod-error above 0 and at most 1")
    folder = args.models
    if folder is not None:
        folder = folder.replace("\\", "/").strip("/")
        if not all(part and part[0] != "." and all(c.isalnum() or c in "_-" for c in part) for part in folder.split("/")):
            parser.error("--models takes a folder inside Assets, of letters, digits, _ and -, such as Models")
    out = args.out
    (out / "Assets").mkdir(parents=True, exist_ok=True)
    scene, kinds, models, placed = district(args, folder)
    project = ["ENGINE_PROJECT 1", f'name "District {args.pieces}"', 'version "1.0"', f'start_scene "{SCENE_FILE}"',
               "window 1920 1080", "fullscreen 0", "vsync 0"]
    write_text(out / "Game.project", "\n".join(project) + "\n")
    levels = f"lod.count = {args.lod_count}\nlod.ratio = {args.lod_ratio:g}\nlod.error = {args.lod_error:g}\n" if args.lod_count > 1 else ""
    for path, _, data, _ in models or ():
        file = out / "Assets" / path
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(data)
        write_text(file.with_name(file.name + ".meta"), f"version = 1\nid = {asset_id(path)}\n{levels}")
    if args.tour:
        path = "Scripts/DistrictTour.lua"
        write_text(out / "Assets" / path, TOUR)
        write_text(out / "Assets" / (path + ".meta"), f"version = 1\nid = {asset_id(path)}\n")
    if args.horde:
        source = pathlib.Path(__file__).resolve().parents[2] / "Samples" / "PhysicsShooter" / "Assets"
        (out / "Assets" / MANNEQUIN).parent.mkdir(parents=True, exist_ok=True)
        for file in (MANNEQUIN, MANNEQUIN + ".meta"):
            shutil.copyfile(source / file, out / "Assets" / file)
    write_text(out / SCENE_FILE, scene.text())
    expected = expectations(placed, models)
    about = {"rectangle": {"min_x": -SIZE / 2, "min_z": -SIZE / 2, "max_x": SIZE / 2, "max_z": SIZE / 2}, "blocks": BLOCKS, "street": STREET,
             "clear_lane": LANE, "pieces": args.pieces, "seed": args.seed, "kinds": args.kinds, "mode": args.mode, "models": folder,
             "lod_count": args.lod_count if folder else 1, "horde": args.horde, "tour_ticks": 3600 if args.tour else 0, "expected": expected}
    if args.navigation:
        about["navigation"] = True
    write_text(out / "district.json", json.dumps(about, indent=2) + "\n")
    print(f"{out / SCENE_FILE}: {len(scene.entities)} entities, {len(scene.components)} component records")
    if models:
        print(f"{len(models)} models, {expected['model_triangles']:,} triangles; {expected['placed_triangles']:,} placed")
    print(f"renderables expected: {expected['entity_renderables']:,} as entities (one a piece, and the ground); as instance sets "
          f"{expected['instance_renderables']:,} (two a tile of at least {MIN_TILE} pieces, and the ground), times the levels of detail in use")
    print(f"  for comparison, fixed tiles: {expected['fixed_32m_tiles']:,} at 32 m, {expected['fixed_64m_tiles']:,} at 64 m")


if __name__ == "__main__":
    main()
