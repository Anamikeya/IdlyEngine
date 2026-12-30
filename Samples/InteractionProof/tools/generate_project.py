#!/usr/bin/env python3
"""Writes the interaction proof's room (Milestone 14, slices 1c, 2c, 3a and 3b): its materials, its object files, its .meta files and
one scene twice, played in third person and in first person. Run from anywhere: python -I generate_project.py

Everything it writes is committed. The mannequin is not here: the build copies the Physics Shooter's into the folder beside
engine_player.exe (Engine/Player/CMakeLists.txt). What can be done is said by the object files below and played by the engine
(docs/architecture/006-scene-format.md, "Object files"); engine_player --interaction-proof adds the change of view. The tests
(Tests/Player/interaction_proof_tests.cpp) know the same sizes: change both.

The room is 6.4 x 5.2 m and has no ceiling, so the sun gives real shadows. Metres; Y is up.
  Table      1.4 x 0.8, top at 0.75 high, in the middle; its near edge at z = 0; one can sit on its other three edges
  Cup        on the table before the left edge, so nobody sits there
  Chair      at the near edge, pushed in; it faces -Z, its seat 0.46 high, the top of its back 0.88
  Chest      at the left wall, facing +X, with one drawer whose handle is 0.98 high and which holds the folder
  Sideboard  at the back wall, facing +Z, 0.80 high, with the folder on it, to take and to put on it, the table or into the drawer
  Door       in the right wall, a metre wide, opening into a small hall
  Switch     beside the door, 1.20 high; the lamp in the corner and the one in the hall follow it
"""
import hashlib
import math
import pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
ASSETS = ROOT / "Assets"
ALL_BITS = 18446744073709551615
# The template's, so the picture looks as people know it.
HALF, QUARTER, QUARTER_BACK = (0, 1, 0, 0), (0, math.sqrt(0.5), 0, math.sqrt(0.5)), (0, -math.sqrt(0.5), 0, math.sqrt(0.5))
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


def material(name, r, g, b, roughness=0.7, metallic=0, glow=0):
    path = f"materials/{name}.material"
    write(ASSETS / path, f"ENGINE_MATERIAL 1\nbase_color {number(r)} {number(g)} {number(b)} 1\nmetallic {number(metallic)}\n"
                         f"roughness {number(roughness)}\nemissive {f'{number(r)} {number(g)} {number(b)}' if glow else '0 0 0'}\nemissive_strength {number(glow or 1)}\n")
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
PAPER = material("paper", 0.88, 0.86, 0.78, 0.9)
INK = material("ink", 0.12, 0.12, 0.15, 0.9)
SHADE = material("shade", 0.62, 0.58, 0.5, 0.9)
SHADE_LIT = material("shade_lit", 1, 0.82, 0.5, 0.9, glow=3)
CUP = material("cup", 0.86, 0.87, 0.9, 0.3)
MANNEQUIN = "models/Mannequin.glb"
GRAPH = "Animation/Proof.animgraph"
write_meta(MANNEQUIN)
write_meta(GRAPH)



def object_file(name, text):
    path = f"objects/{name}.object"
    write(ASSETS / path, "ENGINE_OBJECT 1\n" + text)
    write_meta(path)
    return path


# The proof's measures: where to stand for the arm to look right, and how long a thing takes (docs/evidence/m14-proof).
CHAIR = object_file("chair", """name "Chair"                                # authored pushed in, its front to the table
state spot tucked out near                   # near: drawn up to the table with somebody on it
pose self spot tucked at 0 0 0
pose self spot out at 0 0 -0.60 time 0.97
pose self spot near at 0 0 -0.205 time 0.7
point back at 0.08 0 -0.735 yaw 0            # behind it, to pull or push
point rail at 0 0.86 -0.205 rot -25 180 0
point left at 0.62 0 0.235 yaw 0             # beside the seat's front, to step in between chair and table
point right at -0.62 0 0.235 yaw 0
point seat at 0 0 0.235 yaw 0                # to be held: the clip's hips are so far behind the feet
point eye at 0 1.30 0.115                    # first person, while seated
point focus at 0 0.80 -0.205                 # what is looked at, and where the list is: its back

action sit "Sit down"
  kind stay
  first pull
  stand left right
  hold seat
  posture sitting
  enter "Sitting_Enter"
  set spot near at 1.0
  loop "Sitting_Idle_Loop"
  after spot out
  leave "Sitting_Exit"
  exit left right
action pull "Pull the chair out"
  when spot tucked
  stand back
  enter reach
  hand any rail
  set spot out at touch
action push "Push the chair in"
  when spot out
  stand back
  enter reach
  hand any rail
  set spot tucked at touch
""")
EDGE = object_file("table_edge", """name "Table edge"                           # one side of a table, its top 0.75 high; +Z is away from it
point stand at 0 0 0.35 yaw 0
point on_top at 0 0.285 0.10 yaw 0           # the clips for a chair, so much higher
point eye at 0 1.585 -0.02
point focus at 0 0.76 0.04                   # there is nothing of its own to look at

action sit "Sit on the table"
  kind stay
  when clear 0 0.90 -0.20 size 0.5 0.28 0.4  # nothing stands where one would sit
  stand stand
  hold on_top
  posture sitting
  enter "Sitting_Enter"
  loop "Sitting_Idle_Loop"
  leave "Sitting_Exit"
  exit stand
""")
DRAWER = object_file("drawer", """name "Chest with a drawer"
state drawer closed open
part tray "Drawer"
pose tray drawer closed at 0 0 0
pose tray drawer open at 0 0 0.39 time 0.72
point front on tray at 0.08 -0.97 0.705 yaw 180   # on the tray: who opens it steps back with it
point grip on tray at 0 0.01 0.045 rot 0 0 0
point focus on tray at 0 0.01 0.02
place inside on tray at 0 0.055 -0.225 size 0.68 0.15 0.32 when drawer open

action open "Open the drawer"
  when drawer closed
  stand front
  enter reach
  hand any grip
  set drawer open at touch
action close "Close the drawer"
  when drawer open
  stand front
  enter reach
  hand any grip
  set drawer closed at touch
""")
DOOR = object_file("door", """name "Door"                                 # its leaf goes from the hinge along +X, and opens towards +Z
state door closed open
part leaf "Leaf"
pose leaf door closed at 0 0 0
pose leaf door open at 0 0 0 rot 0 -90 0 time 2
point near on leaf at 0.46 0 0.48 yaw 160    # on the leaf: who opens it goes with it
point far on leaf at 0.46 0 -0.48 yaw 20
point handle_near on leaf at 0.88 1.0 0.07 rot 0 0 0
point handle_far on leaf at 0.88 1.0 -0.07 rot 0 180 0
point focus on leaf at 0.70 1.1 0

action open "Open the door"
  when door closed
  stand near far
  enter reach
  hand any handle_near handle_far
  set door open at touch
action close "Close the door"
  when door open
  stand near far
  enter reach
  hand any handle_near handle_far
  set door closed at touch
""")
SWITCH = object_file("switch", """name "Light switch"
state light off on
part rocker "Rocker"
pose rocker light off at 0 0 0
pose rocker light on at 0 0 0 rot 14 0 0 time 0.05
point front at 0 0 0.58 yaw 180
point button at -0.07 1.15 0.11             # the left palm: the clip points a finger, and its tip is on the switch
point button_right at 0.07 1.15 0.11        # the right one, for who has something in the left

action on "Turn the light on"
  when light off
  stand front
  enter reach
  hand left button or right button_right
  set light on at touch
action off "Turn the light off"
  when light on
  stand front
  enter reach
  hand left button or right button_right
  set light off at touch
""")
TABLE = object_file("table", """name "Table"                                # nothing to do with it but to put things there
place top at 0 0.75 0 size 1.4 0.4 0.8
""")
SIDEBOARD = object_file("sideboard", """name "Sideboard"
place top at 0 0.80 0.015 size 1.2 0.4 0.43  # 3 cm over its front, where a hand gets under a thing's edge
""")
FOLDER_FILE = object_file("folder", """name "Folder"                               # its middle is its own zero; +Z is the side to take it by
tag paper
state pages shut open
part cover "Folder Cover"
part inside "Folder Open"                    # its cover is folded back under it, so it is no wider
show cover pages shut
show inside pages open
size 0.23 0.02 0.31
carry hand at 0 0.0746 -0.1065 rot 35 0 0   # the palm 2.5 cm in from its near edge, the fingers 35 degrees down: over a drawer's front
carry view at 0.36 -0.36 0.52 rot 35 205 0   # first person: +X to the left, +Z ahead
carry chest at 0 -0.10 0.33 rot 45 180 0     # to read: from between the shoulders, +X to the left, +Z ahead; its near edge down and to the reader
point left_grip at -0.095 -0.022 0.03 rot 0 35 180   # under it, the palms up; its own +X is to the reader's right
point right_grip at 0.095 -0.022 0.03 rot 0 -35 180
page "Kitchen, 3 May\\n\\nThe tap drips again. I have put the blue cup under it.\\n\\nThe key is not where it was."
page "5 May\\n\\nNobody has asked about the key. The lamp in the hall was on this morning, and I had turned it off. I am sure of that."
page "6 May\\n\\nWhoever reads this: shut the drawer behind you."

action take "Take the folder"
  kind take
  when self free
  from standing sitting
  uses hands
  reach 0.9
  enter reach
  take any at touch
action read "Read the folder"
  kind stay
  when self held
  from standing sitting
  uses hands
  hold_at chest
  hand left left_grip
  hand right right_grip
  set pages open at 0.6                      # when it is there
  read                                       # its pages, large, on the screen
  after pages shut
action put "Put the folder down"
  kind put
  when self held
  from standing sitting
  uses hands
  reach 0.9
  enter reach
  put at touch                               # on the place they look at
""")
LAMP = object_file("lamp", """name "Lamp"                                 # nothing to do with it: a switch works it, through a link
state light off on
part lit "Lit"
part unlit "Unlit"
show lit light on
show unlit light off
""")
PERSON = object_file("mannequin", """character "Mannequin"
upper_body "DEF-spine.001"
arm left "DEF-upper_arm.L" "DEF-forearm.L" "DEF-hand.L" bend -1 0 0 palm 0.032 0.092 0.005 fingers 0 1 0 faces 1 0 0
leg left "DEF-thigh.L" "DEF-shin.L" "DEF-foot.L" "DEF-toe.L" bend -1 0 0 stand "Idle_Loop"
mirror ".L" ".R"
reach low 0.00 to 0.70 "Crouch_Idle_Loop" left touch 0.40
reach mid 0.70 to 1.10 "PickUp_Table" left touch 0.28
reach high 1.10 to 1.60 "Interact" left touch 0.83
posture sitting camera 1.30 cone 110 pitch 70
""")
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

    def interact(self, id, file, key="", links=()):
        self.record(id, 12, f'INTERACT {id} {ref(file)} "{key}" 0 {len(links)}' + "".join(f' {own} "{other}" {state}' for own, other, state in links))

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
    # The right wall has the door's opening, from z = 0.9 to 1.925, and a small hall with a ceiling behind it.
    s.block("Wall Right", (3.3, 1.25, -0.85), (0.2, 2.5, 3.5), WALL)
    s.block("Wall Right", (3.3, 1.25, 2.5125), (0.2, 2.5, 1.175), WALL)
    s.block("Wall Right", (3.3, 2.28, 1.4125), (0.2, 0.44, 1.025), WALL)
    s.block("Hall Floor", (4.6, -0.1, 1.6), (2.4, 0.2, 3.0), FLOOR)
    s.block("Hall Wall", (4.6, 1.25, 0.2), (2.4, 2.5, 0.2), WALL)
    s.block("Hall Wall", (4.6, 1.25, 3.0), (2.4, 2.5, 0.2), WALL)
    s.block("Hall Wall", (5.7, 1.25, 1.6), (0.2, 2.5, 2.6), WALL)
    s.block("Hall Ceiling", (4.5, 2.55, 1.6), (2.6, 0.1, 3.0), WALL)

    # The table: a top 4 cm thick, so 0.71 m free under it, and four legs. One box collides, as nobody walks under it.
    table = s.add("Table", (0, 0, -0.4))
    s.interact(table, TABLE, "table")
    s.collider(table, (0, 0.375, 0), (0.7, 0.375, 0.4))
    s.block("Table Top", (0, 0.73, 0), (1.4, 0.04, 0.8), OAK, table)
    for x in (-0.65, 0.65):
        for z in (-0.35, 0.35):
            s.block("Table Leg", (x, 0.355, z), (0.05, 0.71, 0.05), OAK, table)

    for name, at, turn in (("right", (0.7, 0, -0.4), QUARTER), ("back", (0, 0, -0.8), HALF), ("left", (-0.7, 0, -0.4), QUARTER_BACK)):
        s.interact(s.add(f"Table Edge {name.capitalize()}", at, turn=turn), EDGE, f"edge_{name}")
    cup = s.add("Cup", (-0.5, 0.80, -0.4))
    s.collider(cup, half=(0.04, 0.05, 0.04))
    s.block("Cup Side", (0, 0, 0), (0.07, 0.1, 0.07), CUP, cup)
    s.block("Cup Handle", (0.05, 0, 0), (0.04, 0.05, 0.012), CUP, cup)

    # The chair, its own +Z its front: seat 0.44 x 0.44 with its top at 0.46, the back's face 0.19 behind the middle.
    chair = s.add("Chair", (0, 0, 0), turn=HALF)
    s.interact(chair, CHAIR, "chair")
    s.body(chair)
    s.collider(chair, (0, 0.23, 0), (0.22, 0.23, 0.22))
    s.collider(chair, (0, 0.66, -0.205), (0.22, 0.22, 0.015))
    s.block("Chair Seat", (0, 0.44, 0), (0.44, 0.04, 0.44), DARK, chair)
    for x in (-0.2, 0.2):
        s.block("Chair Leg", (x, 0.21, 0.2), (0.035, 0.42, 0.035), DARK, chair)
        s.block("Chair Post", (x, 0.44, -0.205), (0.035, 0.88, 0.03), DARK, chair)
    s.block("Chair Rail", (0, 0.86, -0.205), (0.4, 0.04, 0.03), DARK, chair)
    s.block("Chair Slat", (0, 0.68, -0.205), (0.4, 0.07, 0.02), DARK, chair)

    # The chest, its front at its own z = 0, facing +X: solid below, open above, where the drawer runs.
    chest = s.add("Chest", (-2.75, 0, -0.9), turn=QUARTER)
    s.interact(chest, DRAWER, "drawer")
    for name, at, size, mat in (("Chest Body", (0, 0.425, -0.225), (0.8, 0.85, 0.45), PAINT), ("Chest Side", (0.385, 0.97, -0.225), (0.03, 0.24, 0.45), PAINT),
                                ("Chest Side", (-0.385, 0.97, -0.225), (0.03, 0.24, 0.45), PAINT), ("Chest Top", (0, 1.105, -0.2275), (0.84, 0.03, 0.465), OAK)):
        s.block(name, at, size, mat, chest)
        s.collider(chest, at, [v / 2 for v in size])
    drawer = s.add("Drawer", (0, 0.97, 0), parent=chest)
    s.body(drawer)
    # A box open above: its bottom is so high that a hand gets to it over the front.
    for at, half in (((0, 0, -0.01), (0.365, 0.11, 0.01)), ((0, -0.0275, -0.205), (0.35, 0.0825, 0.185)), ((0, -0.01, -0.395), (0.35, 0.08, 0.005)),
                     ((-0.345, -0.01, -0.21), (0.005, 0.08, 0.19)), ((0.345, -0.01, -0.21), (0.005, 0.08, 0.19))):
        s.collider(drawer, at, half)
    s.block("Drawer Front", (0, 0, -0.01), (0.73, 0.22, 0.02), PAINT, drawer)
    s.block("Drawer Bottom", (0, 0.05, -0.21), (0.7, 0.01, 0.38), INSIDE, drawer)
    s.block("Drawer Back", (0, -0.01, -0.395), (0.7, 0.16, 0.01), INSIDE, drawer)
    for x in (-0.345, 0.345):
        s.block("Drawer Side", (x, -0.01, -0.21), (0.01, 0.16, 0.38), INSIDE, drawer)
        s.block("Handle Post", (x * 0.26, 0.01, 0.02), (0.012, 0.012, 0.04), METAL, drawer)
    s.block("Handle", (0, 0.01, 0.045), (0.2, 0.018, 0.014), METAL, drawer)

    # The door: +Z of its frame is into the hall, its leaf hangs at z = 1.9 and goes to z = 0.9.
    door = s.add("Door", (3.3, 0, 1.9), turn=QUARTER)
    s.interact(door, DOOR, "door")
    leaf = s.add("Leaf", parent=door)
    s.body(leaf)
    s.collider(leaf, (0.49, 1.025, 0), (0.48, 1.015, 0.02))
    s.block("Leaf Panel", (0.49, 1.025, 0), (0.96, 2.03, 0.04), OAK, leaf)
    for z in (-1, 1):
        s.block("Leaf Rose", (0.90, 1.0, 0.024 * z), (0.045, 0.16, 0.008), METAL, leaf)
        s.block("Leaf Handle Neck", (0.92, 1.0, 0.045 * z), (0.016, 0.016, 0.05), METAL, leaf)
        s.block("Leaf Handle", (0.865, 1.0, 0.07 * z), (0.126, 0.018, 0.016), METAL, leaf)

    # The switch, facing into the room, and the two lamps that follow it. No sun gets into the hall but through the door.
    switch = s.add("Switch", (3.2, 0, 0.55), turn=QUARTER_BACK)
    s.interact(switch, SWITCH, "switch")
    s.block("Switch Plate", (0, 1.20, 0.004), (0.085, 0.085, 0.008), CUP, switch)
    rocker = s.add("Rocker", (0, 1.20, 0.01), turn=(-0.06104854, 0, 0, 0.9981348), parent=switch)  # 7 degrees one way; on, 7 the other.
    s.block("Rocker Face", (0, 0, 0), (0.045, 0.06, 0.012), WALL, rocker)
    for name, at, shade, pole in (("Lamp", (2.85, 0, -2.25), 1.55, (0.775, 1.55)), ("Hall Lamp", (4.6, 0, 1.6), 2.05, (2.275, 0.45))):
        lamp = s.add(name, at)
        s.interact(lamp, LAMP, name.lower().replace(" ", "_"), [("light", "switch", "light")])
        s.block("Lamp Pole", (0, pole[0], 0), (0.025, pole[1], 0.025), METAL, lamp)
        if name == "Lamp":
            s.block("Lamp Foot", (0, 0.015, 0), (0.28, 0.03, 0.28), METAL, lamp)
            s.collider(lamp, (0, 0.75, 0), (0.1, 0.75, 0.1))
        s.block("Unlit", (0, shade, 0), (0.3, 0.26, 0.3), SHADE, lamp)
        lit = s.add("Lit", (0, shade, 0), parent=lamp)
        s.block("Lit Shade", (0, 0, 0), (0.3, 0.26, 0.3), SHADE_LIT, lit)
        bulb = s.add("Bulb", (0, -0.2, 0), parent=lit)
        s.record(bulb, 2, f"LIGHT {bulb} point 1 0.8 0.5 {150000 if name == 'Lamp' else 400000} 5 25 35 0")

    # The folder lies with its near edge 3 cm over the sideboard's, where a hand can take it.
    sideboard = s.add("Sideboard", (1.6, 0, -2.4))
    s.interact(sideboard, SIDEBOARD, "sideboard")
    s.collider(sideboard, (0, 0.4, 0), (0.6, 0.4, 0.2))
    s.block("Sideboard Body", (0, 0.4, 0), (1.2, 0.8, 0.4), PAINT, sideboard)
    folder = s.add("Folder", (0, 0.81, 0.075), parent=sideboard)
    s.interact(folder, FOLDER_FILE, "folder")
    s.body(folder)
    s.collider(folder, half=(0.115, 0.01, 0.155))
    s.block("Folder Cover", (0, 0, 0), (0.23, 0.02, 0.31), FOLDER, folder)

    player = s.add("Player", (1.35, 0, 1.0), turn=(0, 1, 0, 0) if not first_person else (0, 0, 0, 1))
    s.body(player)
    s.interact(player, PERSON)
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
    # The folder as it is while it is read; last, so that nothing else gets another number.
    inside = s.add("Folder Open", parent=folder)
    s.block("Folder Back", (0, -0.006, 0), (0.23, 0.008, 0.31), FOLDER, inside)
    s.block("Paper", (0, 0.0, 0.0), (0.205, 0.004, 0.285), PAPER, inside)
    for line, wide in enumerate((0.07, 0, 0.16, 0.15, 0.16, 0.05, 0, 0.16, 0.14, 0.16, 0.09)):
        if wide:
            s.block("Writing", ((wide - 0.17) / 2, 0.0022, -0.115 + 0.021 * line), (wide, 0.0008, 0.004), INK, inside)
    s.write(ROOT / "Scenes" / ("first_person.scene" if first_person else "third_person.scene"))
    return len(s.entities)


if __name__ == "__main__":
    print(f"wrote {ROOT}: {room(False)} and {room(True)} entities")
