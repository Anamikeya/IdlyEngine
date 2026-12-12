#!/usr/bin/env python3
"""Writes Dead Signal's engine project: Game.project, arena.scene, materials and .meta files, and copies the CC0 assets it
uses from the Physics Shooter sample. Run from anywhere: python -I generate_project.py

Everything it writes is committed. Rerun it after changing the layout here; asset IDs come from the paths, so they stay
the same. The arena is read by name (src/sim/arena_from_scene.h): "Wall ..." and "Cover ..." are solid boxes,
"Survivor Start ..." and "Zombie Spawn ..." are markers, "Floor" sizes the arena, and "Survivor Look" and "Zombie Look"
are the models the characters are drawn with.
"""
import hashlib
import math
import pathlib
import shutil

ROOT = pathlib.Path(__file__).resolve().parent.parent / "project"
ASSETS = ROOT / "Assets"
SAMPLE = pathlib.Path(__file__).resolve().parents[3] / "Samples" / "PhysicsShooter"
ALL_BITS = 18446744073709551615


def asset_id(path):
    return hashlib.sha1(path.encode()).hexdigest()[:16]


def ref(path):
    return f'{asset_id(path)} "{path}"' if path else "-"


def write_meta(path, extra=()):
    lines = ["version = 1", f"id = {asset_id(path)}", *extra]
    (ASSETS / (path + ".meta")).write_text("\n".join(lines) + "\n", newline="\n")


def number(v):
    return repr(float(v)) if v != int(v) else str(int(v))


def copy_asset(path, keep_meta=False):
    """A file from the sample, unchanged; its .meta too when it carries more than the ID (the mannequin's events)."""
    target = ASSETS / path
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(SAMPLE / "Assets" / path, target)
    if keep_meta:
        shutil.copyfile(SAMPLE / "Assets" / (path + ".meta"), ASSETS / (path + ".meta"))
    else:
        write_meta(path)


def material(name, base=(1, 1, 1, 1), metallic=0, roughness=0.65, emissive=(0, 0, 0), strength=1, uv=(1, 1),
             base_map=None, mr_map=None, normal_map=None, occlusion_map=None):
    path = f"materials/{name}.material"
    lines = ["ENGINE_MATERIAL 1", "base_color " + " ".join(map(number, base)), f"metallic {number(metallic)}",
             f"roughness {number(roughness)}", "emissive " + " ".join(map(number, emissive)),
             f"emissive_strength {number(strength)}", "normal_scale 1", "occlusion_strength 1", "alpha_mode opaque",
             "alpha_cutoff 0.5", "double_sided 0", "uv_scale " + " ".join(map(number, uv)), f"base_color_map {ref(base_map)}",
             f"metallic_roughness_map {ref(mr_map)}", f"normal_map {ref(normal_map)}", f"occlusion_map {ref(occlusion_map)}",
             "emissive_map -"]
    target = ASSETS / path
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text("\n".join(lines) + "\n", newline="\n")
    write_meta(path)
    return path


def textured(name, prefix, **values):
    """A Poly Haven set: the ARM map's green is roughness, blue metalness, red occlusion."""
    values.setdefault("metallic", 1)
    return material(name, roughness=1, base_map=f"textures/{prefix}_base.jpg", mr_map=f"textures/{prefix}_arm.jpg",
                    normal_map=f"textures/{prefix}_normal.jpg", occlusion_map=f"textures/{prefix}_arm.jpg", **values)


def euler(pitch=0.0, yaw=0.0):
    """Unit quaternion (x, y, z, w): pitch around X first, then yaw around Y, in degrees."""
    p, y = math.radians(pitch) / 2, math.radians(yaw) / 2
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
                             f'{q[0]!r} {q[1]!r} {q[2]!r} {q[3]!r} {number(s[0])} {number(s[1])} {number(s[2])}')
        return id

    def mesh(self, id, shape="cube", color=(1, 1, 1), mat=None, uv=(1, 1), model=None):
        self.components.append(f"MESH {id} {shape} {number(color[0])} {number(color[1])} {number(color[2])} 0.65 0 "
                               f"{ref(model)} - {ref(mat)} {number(uv[0])} {number(uv[1])}")

    def camera(self, id, fov, near, far):
        self.components.append(f"CAMERA {id} {number(fov)} {number(near)} {number(far)} 1")

    def light(self, id, kind, color, intensity, reach=10, inner=25, outer=35, shadows=0):
        self.components.append(f"LIGHT {id} {kind} {number(color[0])} {number(color[1])} {number(color[2])} {number(intensity)} "
                               f"{number(reach)} {number(inner)} {number(outer)} {shadows}")

    def collider(self, id):
        self.components.append(f"COLLIDER {id} box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.8 0 0 0 {ALL_BITS} {ALL_BITS}")

    def animator(self, id, clip):
        self.components.append(f'ANIMATOR {id} - "{clip}" 1 1 0 1')

    def environment(self, id, image, sky, horizon, ground, intensity, ev100, quality="medium", distance=40):
        colors = " ".join(number(c) for color in (sky, horizon, ground) for c in color)
        self.components.append(f"ENVIRONMENT {id} image {ref(image)} {colors} {number(intensity)} 0 1 {number(ev100)} aces {quality} {number(distance)} 0 0")

    def write(self, path):
        order = {"MESH": 0, "CAMERA": 1, "LIGHT": 2, "COLLIDER": 4, "ENVIRONMENT": 5, "ANIMATOR": 8}
        records = sorted(self.components, key=lambda r: (int(r.split()[1]), order[r.split()[0]]))
        text = [f"ENGINE_SCENE 8 {self.next} {len(self.entities)}"] + self.entities + [f"COMPONENTS {len(records)}"] + records
        path.write_text("\n".join(text) + "\n", newline="\n")


TEXTURES = [f"textures/{p}_{r}.jpg" for p in ("floor", "wall", "metal", "wood") for r in ("base", "normal", "arm")]
SKY = "environments/sky_1k.hdr"
MANNEQUIN = "models/Mannequin.glb"


def arena():
    floor = textured("concrete_floor", "floor", uv=(1, 1))
    wall = textured("plaster_wall", "wall")
    metal = textured("metal_plate", "metal", metallic=0.3)
    wood = textured("wood_crate", "wood")
    hazard = material("hazard_paint", base=(0.85, 0.62, 0.08, 1), roughness=0.55)

    s = Scene()
    # Dusk: a dimmer sky, the sun low in the west, warm lamps at two corners. Ambient occlusion and bloom are off, for
    # the phone.
    env = s.add("Environment")
    s.environment(env, SKY, (0.22, 0.3, 0.5), (0.6, 0.5, 0.45), (0.12, 0.1, 0.08), 14000, 13.6, quality="medium", distance=40)
    sun = s.add("Sun", (0, 20, 0), rotation=euler(-38, -115))
    s.light(sun, "directional", (1, 0.82, 0.62), 60000, shadows=1)
    for name, at in (("Lamp North West", (-15, 4, -15)), ("Lamp South East", (15, 4, 15))):
        lamp = s.add(name, at)
        s.light(lamp, "point", (1, 0.6, 0.3), 90000, reach=18)
    cam = s.add("Camera", (0, 24, 15), rotation=euler(-58, 0))
    s.camera(cam, 50, 0.3, 200)

    half = 20
    f = s.add("Floor", (0, -0.5, 0), (2 * half, 1, 2 * half))
    s.mesh(f, mat=floor, uv=(10, 10))
    s.collider(f)
    for name, at, size in (("Wall North", (0, 1.5, -half - 0.5), (2 * half + 2, 3, 1)),
                           ("Wall South", (0, 1.5, half + 0.5), (2 * half + 2, 3, 1)),
                           ("Wall West", (-half - 0.5, 1.5, 0), (1, 3, 2 * half)),
                           ("Wall East", (half + 0.5, 1.5, 0), (1, 3, 2 * half))):
        w = s.add(name, at, size)
        s.mesh(w, mat=wall, uv=(size[0] / 4 + size[2] / 4, 0.75))
        s.collider(w)
    # Cover: metal containers, concrete barriers, crate stacks. Nothing near the middle, where everyone starts.
    cover = [("Cover Container West", (-9, 1.2, 6), (2.4, 2.4, 6), metal),
             ("Cover Container East", (9, 1.2, -6), (6, 2.4, 2.4), metal),
             ("Cover Barrier North", (0, 0.5, -9), (6, 1, 0.8), wall),
             ("Cover Barrier South", (0, 0.5, 9), (6, 1, 0.8), wall),
             ("Cover Barrier West", (-12, 0.5, -5), (0.8, 1, 5), wall),
             ("Cover Barrier East", (12, 0.5, 5), (0.8, 1, 5), wall),
             ("Cover Crates North East", (8, 0.75, 9), (1.5, 1.5, 1.5), wood),
             ("Cover Crates South West", (-8, 0.75, -9), (1.5, 1.5, 1.5), wood),
             ("Cover Pillar North West", (-14, 2, -14), (1.4, 4, 1.4), hazard),
             ("Cover Pillar South East", (14, 2, 14), (1.4, 4, 1.4), hazard)]
    for name, at, size, mat in cover:
        c = s.add(name, at, size)
        s.mesh(c, mat=mat, uv=(max(size[0], size[2]) / 2, size[1] / 2))
        s.collider(c)
    for i, at in enumerate(((-1.5, 0, 1.5), (1.5, 0, 1.5), (-1.5, 0, -1.5), (1.5, 0, -1.5)), 1):
        s.add(f"Survivor Start {i}", at)
    spawns = [(0, -18), (0, 18), (-18, 0), (18, 0), (-17, -17), (17, -17), (-17, 17), (17, 17)]
    for i, (x, z) in enumerate(spawns, 1):
        s.add(f"Zombie Spawn {i}", (x, 0, z))
    # The characters' looks, under the floor: the game draws copies of them. One per player's color, the zombies', a
    # runner's, and the flash of being hit.
    looks = [("Survivor Look 1", (0.18, 0.42, 0.95), "Pistol_Idle_Loop"), ("Survivor Look 2", (0.95, 0.45, 0.1), "Pistol_Idle_Loop"),
             ("Survivor Look 3", (0.2, 0.75, 0.25), "Pistol_Idle_Loop"), ("Survivor Look 4", (0.65, 0.25, 0.9), "Pistol_Idle_Loop"),
             ("Zombie Look", (0.36, 0.42, 0.3), "Walk_Loop"), ("Zombie Runner Look", (0.5, 0.26, 0.22), "Jog_Fwd_Loop"),
             ("Hurt Look", (0.9, 0.08, 0.05), "Walk_Loop")]
    for i, (name, color, clip) in enumerate(looks):
        mat = material(name.lower().replace(" look", "").replace(" ", "_") + "_skin", base=(*color, 1), roughness=0.55,
                       emissive=(1, 0.1, 0.05) if name == "Hurt Look" else (0, 0, 0), strength=0.6)
        look = s.add(name, (i * 2, -50, 0))
        s.mesh(look, model=MANNEQUIN, mat=mat)
        s.animator(look, clip)
    s.write(ROOT / "arena.scene")


def project_settings():
    lines = ["ENGINE_PROJECT 1", 'name "Dead Signal"', 'version "0.1"', 'start_scene "arena.scene"',
             'credits "ASSET_LICENSES.md"', "window 1600 900", "fullscreen 0", "vsync 1"]
    (ROOT / "Game.project").write_text("\n".join(lines) + "\n", newline="\n")


def licenses():
    text = """# Asset licenses

Dead Signal uses CC0 1.0 (public domain) files only, copied unchanged from the Physics Shooter sample, which records
where each came from and the evidence for its license (`Samples/PhysicsShooter/ASSET_LICENSES.md`). No attribution,
notice or share-alike applies. Authors are named as a courtesy.

| Files in `Assets/` | Asset | Author | Source |
|---|---|---|---|
| `textures/floor_*.jpg` | Concrete Floor Worn 001 | Dimitrios Savva, Rico Cilliers (Poly Haven) | https://polyhaven.com/a/concrete_floor_worn_001 |
| `textures/wall_*.jpg` | Painted Plaster Wall | Amal Kumar (Poly Haven) | https://polyhaven.com/a/painted_plaster_wall |
| `textures/metal_*.jpg` | Metal Plate | Rob Tuytel (Poly Haven) | https://polyhaven.com/a/metal_plate |
| `textures/wood_*.jpg` | Brown Planks 03 | Rob Tuytel (Poly Haven) | https://polyhaven.com/a/brown_planks_03 |
| `environments/sky_1k.hdr` | Kloofendal 48d Partly Cloudy (Pure Sky) | Greg Zaal, Jarod Guest (Poly Haven) | https://polyhaven.com/a/kloofendal_48d_partly_cloudy_puresky |
| `models/Mannequin.glb` | Universal Animation Library, Standard: the mannequin with 45 animations | Quaternius | https://quaternius.com/packs/universalanimationlibrary.html |

Everything else (the `.material`, `.meta`, `.scene` and `Game.project` files, and the arena built from boxes) was
written for Dead Signal by `../tools/generate_project.py`.
"""
    (ROOT / "ASSET_LICENSES.md").write_text(text, newline="\n")


ASSETS.mkdir(parents=True, exist_ok=True)
for file in TEXTURES + [SKY]:
    copy_asset(file)
copy_asset(MANNEQUIN, keep_meta=True)
arena()
project_settings()
licenses()
print("Wrote Dead Signal's project in", ROOT)
