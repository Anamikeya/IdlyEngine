#!/usr/bin/env python3
"""Writes the Room template's project (Milestone 14, slice 7): its materials, object files, animation graph, .meta files and two scenes.
Run from anywhere: python -I generate_project.py

Everything it writes is committed, in ../Project. Rerun it after changing the layout here; the same script writes the same bytes, and
asset IDs come from the paths (SHA-1, the first 16 hex digits), so references stay valid. Not touched, as they are written by hand: the
script, Game.project, README.md, .mcp.json, ASSET_LICENSES.md and Tests/*.test. The Mannequin is a copy of the Physics Shooter's.

A house of one room, 5 x 4 m inside and 2.5 m high, in a garden with a hedge round it. All of it but the Mannequin is made of boxes.
Metres; Y is up, the floor and the garden are at 0. The room's middle is x = 0, z = 0:
  Table   1.4 x 0.8, its top 0.75 high; one sits at its near edge (z = 0.15) on the chair, and on its other three edges
  Books   on the table's left edge, so nobody sits there
  Folder  on the table before the chair, with two pages to read
  Chair   at the near edge, pushed in; it faces -Z, its seat 0.46 high
  Chest   at the left wall, facing +X, with one drawer whose handle is 0.98 high. It is locked until the folder has been read
  Door    in the right wall, 1.06 wide, for a walk's elbows need nearly a metre; it opens into the garden, where the player starts
  Switch  beside the door, 1.20 high, with the lamp on the ceiling
  Window  in the back wall, before the table: the sun comes in by it

The object files began as the interaction proof's (Samples/InteractionProof), whose measures were fitted to the Mannequin. The tests
(Tests/Editor/room_template_tests.cpp) play the room and measure hands, feet and limbs against what is drawn.
"""
import hashlib
import math
import pathlib

ROOT = pathlib.Path(__file__).resolve().parent.parent / "Project"
ASSETS = ROOT / "Assets"
ALL_BITS = 18446744073709551615
HALF, QUARTER, QUARTER_BACK = (0, 1, 0, 0), (0, math.sqrt(0.5), 0, math.sqrt(0.5)), (0, -math.sqrt(0.5), 0, math.sqrt(0.5))


def looking(x, y, z):
    """The rotation of something that looks along its own -Z, as cameras and suns do, so that it looks along x y z."""
    yaw, pitch = math.atan2(-x, -z), math.atan2(y, math.hypot(x, z))
    sy, cy, sx, cx = math.sin(yaw / 2), math.cos(yaw / 2), math.sin(pitch / 2), math.cos(pitch / 2)
    return tuple(round(v, 9) for v in (cy * sx, sy * cx, -sy * sx, cy * cx))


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


GRASS = material("grass", 0.3, 0.42, 0.17, 1)
HEDGE = material("hedge", 0.24, 0.4, 0.16, 1)
STONE = material("stone", 0.5, 0.48, 0.44, 0.9)
OUTSIDE = material("outside", 0.75, 0.7, 0.6, 0.9)
ROOF = material("roof", 0.36, 0.17, 0.12, 0.85)
FLOOR = material("floor", 0.62, 0.43, 0.26, 0.6)
WALL = material("wall", 0.88, 0.79, 0.62, 0.95)
TRIM = material("trim", 0.92, 0.89, 0.82, 0.6)
RUG = material("rug", 0.5, 0.16, 0.13, 1)
OAK = material("oak", 0.66, 0.43, 0.23, 0.5)
DARK = material("dark_wood", 0.38, 0.22, 0.12, 0.5)
PAINT = material("paint", 0.22, 0.45, 0.47, 0.55)
INSIDE = material("inside", 0.62, 0.5, 0.36, 0.8)
METAL = material("metal", 0.75, 0.73, 0.7, 0.35, 1)
FOLDER = material("folder", 0.72, 0.14, 0.1, 0.6)
PAPER = material("paper", 0.88, 0.86, 0.78, 0.9)
INK = material("ink", 0.12, 0.12, 0.15, 0.9)
BLUE = material("book_blue", 0.1, 0.18, 0.38, 0.7)
GREEN = material("book_green", 0.14, 0.3, 0.16, 0.7)
MUSTARD = material("book_mustard", 0.66, 0.46, 0.12, 0.7)
SHADE = material("shade", 0.62, 0.58, 0.5, 0.9)
SHADE_LIT = material("shade_lit", 1, 0.82, 0.5, 0.9, glow=3)
MANNEQUIN = "models/Mannequin.glb"
GRAPH = "Animation/Person.animgraph"
READ = "Scripts/Folder.lua"
for kept in (MANNEQUIN, READ):
    write_meta(kept)
assert asset_id(MANNEQUIN) == "3587bebaf186dc15"  # As in the Physics Shooter, whose file it is.
write(ASSETS / GRAPH, """ENGINE_ANIMGRAPH 1
# How the person walks about. Walk_Loop's own pace is 1.1 m/s: up to there it is alone. At the person's 1.5 m/s a tenth of
# the jog is mixed in, at the 2.6 with Shift a third. What is done with things is played over this (Assets/objects).
param speed float 0 from character.speed
blend 0.2
start idle
state idle clip "Idle_Loop"
state move blend1d speed sync 1
point move 1.1 "Walk_Loop"
point move 5.5 "Jog_Fwd_Loop"
transition idle move when speed > 0.15
transition move idle when speed <= 0.15
""")
write_meta(GRAPH)


def object_file(name, text):
    path = f"objects/{name}.object"
    write(ASSETS / path, "ENGINE_OBJECT 1\n" + text)
    write_meta(path)
    return path


# Where to stand for the arm to look right, and how long a thing takes: fitted to the Mannequin (docs/evidence/m14-proof, m14-room).
CHAIR = object_file("chair", """name "Chair"                                # the scene has it pushed in, its front to the table
state spot tucked out near                   # near: drawn up to the table with somebody on it
pose self spot tucked at 0 0 0
pose self spot out at 0 0 -0.60 time 0.97
pose self spot near at 0 0 -0.38 time 0.7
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
state lock unlocked locked                  # Folder.lua unlocks it
part tray "Drawer"
pose tray drawer closed at 0 0 0
pose tray drawer open at 0 0 0.39 time 0.72
point front on tray at 0.08 -0.97 0.705 yaw 180   # on the tray: who opens it steps back with it
point grip on tray at 0 0.01 0.045 rot 0 0 0
point focus on tray at 0 0.01 0.02
place inside on tray at 0 0.075 -0.225 size 0.68 0.13 0.32 when drawer open

action open "Open the drawer"
  when drawer closed and lock unlocked
  stand front
  enter reach
  hand any grip
  set drawer open at touch
action try "Open the drawer"
  when drawer closed and lock locked
  stand front
  enter reach
  hand any grip
  say "It is locked. Is there nothing to read here?"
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
part step "Step"                             # nothing to see: where who pulls the door open stands, which goes back as the leaf comes
pose leaf door closed at 0 0 0 time 1.8
pose leaf door open at 0 0 0 rot 0 -90 0 time 2.6
pose step door closed at 0 0 0
pose step door open at 0.34 0 0.20 time 1.0
point pull on step at 1.35 0 0.56 yaw 215            # outside, clear of its swing: who pulls it open has the doorway before them
point shut at -0.23 0 1.50 yaw 180           # outside, past its end when it is open: gives it a push, with either hand
point inside on leaf at 0.56 0 -0.50 yaw 20  # on the leaf: who opens it from here walks out with it, and shuts it walking back in
point handle_out on leaf at 0.97 1.0 0.07 rot 0 0 0
point handle_in on leaf at 0.89 1.0 -0.07 rot 0 180 0
point edge on leaf at 0.98 1.08 0.05 rot 90 0 90
point focus on leaf at 0.80 1.1 0

action open "Open the door"
  when door closed
  stand pull inside
  enter reach
  hand any handle_out handle_in from 0 to 0.7  # and lets go: it swings on by itself
  set door open at touch
action close "Close the door"
  when door open
  stand shut inside
  enter reach
  hand any edge handle_in from 0 to 0.8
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
page "Welcome\\n\\nThe house is small, but everything in it can be used: the chair, the table, the lamp, the door, and this folder.\\n\\nThe drawer of the chest was locked. It opens for whoever has read this."
page "Before you go\\n\\nPut the folder into the drawer and shut it. Turn off the lamp.\\n\\nAnd yes, you may sit on the table."

action take "Take the folder"
  kind take
  when self free
  from standing sitting
  uses hands
  reach 0.6                                  # further from the feet than this the arm does not get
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
  reach 0.6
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

    def interact(self, id, file, key="", starts=(), links=()):
        self.record(id, 12, f'INTERACT {id} {ref(file)} "{key}" {len(starts)}' + "".join(f" {state} {value}" for state, value in starts) +
                    f" {len(links)}" + "".join(f' {own} "{other}" {state}' for own, other, state in links))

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


SUN = looking(-0.5, -0.5, 1)  # Low, from the garden's far corner: through the window onto the table, and onto the wall with the door.
TOP, WALLS = 2.5, 0.15        # How high the room is, and how thick its walls are.


def house(s):
    """What does not move and is not used."""
    for name, at, size in (("Garden", (22.65, -0.1, 0), (40, 0.2, 80)), ("Garden", (-22.65, -0.1, 0), (40, 0.2, 80)),
                           ("Garden", (0, -0.1, 21.15), (5.3, 0.2, 38)), ("Garden", (0, -0.1, -21.15), (5.3, 0.2, 38))):
        s.block(name, at, size, GRASS)
    for name, at, size in (("Hedge", (8.3, 0.65, 0), (0.6, 1.3, 11.6)), ("Hedge", (-5.8, 0.65, 0), (0.6, 1.3, 11.6)),
                           ("Hedge", (1.25, 0.65, 5.5), (13.5, 1.3, 0.6)), ("Hedge", (1.25, 0.65, -5.5), (13.5, 1.3, 0.6))):
        s.block(name, at, size, HEDGE)
    for i in range(6):
        s.mesh(s.add("Path", (3.15 + 0.86 * i, 0.001, 1.17), (0.78, 0.006, 1.1)), STONE)

    # The walls: painted boxes inside, and a skin of another colour outside, 1 cm thick. The openings are the window's and the door's.
    s.block("Floor", (0, -0.1, 0), (5.3, 0.2, 4.3), FLOOR)
    inner, outer = 2.5 + WALLS, 2 + WALLS

    def wall(name, low, high, out):
        """A box from corner to corner, with its skin on the side `out` points to."""
        middle, size = [(a + b) / 2 for a, b in zip(low, high)], [b - a for a, b in zip(low, high)]
        s.block(name, middle, size, WALL)
        axis = 0 if out[0] else 2
        middle[axis] += out[axis] * (size[axis] / 2 + 0.005)
        size[axis] = 0.01
        s.mesh(s.add(name + " Outside", middle, size), OUTSIDE)

    wall("Wall Front", (-inner, 0, 2), (inner, TOP, outer), (0, 0, 1))
    wall("Wall Left", (-inner, 0, -2), (-2.5, TOP, 2), (-1, 0, 0))
    left, right, sill, head = WINDOW
    wall("Wall Back", (-inner, 0, -outer), (left, TOP, -2), (0, 0, -1))
    wall("Wall Back", (right, 0, -outer), (inner, TOP, -2), (0, 0, -1))
    wall("Wall Back", (left, 0, -outer), (right, sill, -2), (0, 0, -1))
    wall("Wall Back", (left, head, -outer), (right, TOP, -2), (0, 0, -1))
    wall("Wall Right", (2.5, 0, -2), (inner, TOP, HINGE - 1.1), (1, 0, 0))
    wall("Wall Right", (2.5, 0, HINGE + 0.025), (inner, TOP, 2), (1, 0, 0))
    wall("Wall Right", (2.5, 2.06, HINGE - 1.1), (inner, TOP, HINGE + 0.025), (1, 0, 0))
    s.block("Ceiling", (0, TOP + 0.05, 0), (5.3, 0.1, 4.3), TRIM)
    s.mesh(s.add("Roof", (0, TOP + 0.19, 0), (6.3, 0.18, 5.3)), ROOF)

    # The window: a frame, a sill, and nothing in it to see; a collider keeps the camera and the person in.
    middle, wide = (left + right) / 2, right - left
    pane = s.add("Window", (middle, (sill + head) / 2, -2 - WALLS / 2))
    s.collider(pane, half=(wide / 2, (head - sill) / 2, WALLS / 2))
    for name, at, size in (("Window Sill", (0, sill - (sill + head) / 2 - 0.0, 0.06), (wide + 0.12, 0.03, 0.24)), ("Window Bar", (0, 0, 0), (0.04, head - sill, 0.05)),
                           ("Window Bar", (0, 0.12, 0), (wide, 0.04, 0.05)), ("Window Frame", (0.02 - wide / 2, 0, 0), (0.04, head - sill, 0.07)),
                           ("Window Frame", (wide / 2 - 0.02, 0, 0), (0.04, head - sill, 0.07)), ("Window Frame", (0, (head - sill) / 2 - 0.02, 0), (wide, 0.04, 0.07))):
        s.block(name, at, size, TRIM, pane)
    s.mesh(s.add("Rug", (0.35, 0.002, 0.25), (2.3, 0.004, 1.9)), RUG)


WINDOW = (0.2, 1.8, 0.98, 2.0)  # Left, right, sill, head.
HINGE = 1.7                     # The door's, along the right wall.
TABLE_AT = (0.35, 0, -0.25)


def room(somebody_at_the_door=False):
    s = Scene()
    env = s.add("Environment")
    s.record(env, 5, f"ENVIRONMENT {env} procedural - 0.32 0.5 0.82 0.84 0.85 0.86 0.5 0.42 0.33 34000 0 1 14.6 aces high 16 1 1")
    sun = s.add("Sun", (0, 20, 0), turn=SUN)
    s.record(sun, 2, f"LIGHT {sun} directional 1 0.9 0.76 70000 10 25 35 1")
    house(s)
    tx, _, tz = TABLE_AT

    # The table: a top 4 cm thick, so 0.71 m free under it, and four legs. One box collides, as nobody walks under it.
    # The three edges one sits on are things of their own, each with its board, so the outline shows where one would sit.
    table = s.add("Table", TABLE_AT)
    s.interact(table, TABLE, "table")
    s.collider(table, (0, 0.375, 0), (0.7, 0.375, 0.4))
    s.block("Table Top", (0, 0.73, 0.04), (1.24, 0.04, 0.72), OAK, table)
    for x in (-0.63, 0.63):
        for z in (-0.33, 0.33):
            s.block("Table Leg", (x, 0.355, z), (0.05, 0.71, 0.05), DARK, table)
    for name, at, turn, wide in (("right", (0.7, 0, 0), QUARTER, 0.8), ("back", (0, 0, -0.4), HALF, 1.24), ("left", (-0.7, 0, 0), QUARTER_BACK, 0.8)):
        edge = s.add(f"Table Edge {name.capitalize()}", (tx + at[0], 0, tz + at[2]), turn=turn)
        s.interact(edge, EDGE, f"edge_{name}")
        s.block("Table Board", (0, 0.73, -0.04), (wide, 0.04, 0.08), DARK, edge)
    books = s.add("Books", (tx - 0.54, 0.75, tz - 0.05))
    s.collider(books, (0, 0.06, 0), (0.09, 0.06, 0.13))
    for at, size, mat in (((0, 0.02, 0), (0.18, 0.04, 0.26), BLUE), ((0.005, 0.0575, 0.01), (0.16, 0.035, 0.23), GREEN), ((-0.008, 0.0975, -0.005), (0.15, 0.045, 0.21), MUSTARD)):
        s.block("Book", at, size, mat, books)

    # The chair, its own +Z its front: seat 0.44 x 0.44 with its top at 0.46, the back's face 0.19 behind the middle.
    chair = s.add("Chair", (tx, 0, tz + 0.4), turn=HALF)
    s.interact(chair, CHAIR, "chair")
    s.body(chair)
    s.collider(chair, (0, 0.23, 0), (0.22, 0.23, 0.22))
    s.collider(chair, (0, 0.66, -0.205), (0.22, 0.22, 0.015))
    s.block("Chair Seat", (0, 0.44, 0), (0.44, 0.04, 0.44), DARK, chair)
    for x in (-0.2, 0.2):
        s.block("Chair Leg", (x, 0.21, 0.2), (0.035, 0.42, 0.035), DARK, chair)
        s.block("Chair Leg", (x, 0.21, -0.2), (0.035, 0.42, 0.035), DARK, chair)
        s.block("Chair Post", (x * 0.62, 0.66, -0.205), (0.035, 0.44, 0.03), DARK, chair)  # Narrow, so that an arm goes by it.
    s.block("Chair Rail", (0, 0.86, -0.205), (0.283, 0.04, 0.03), DARK, chair)
    s.block("Chair Slat", (0, 0.68, -0.205), (0.25, 0.07, 0.02), DARK, chair)

    # The chest, its front at its own z = 0, facing +X: solid below, open above, where the drawer runs.
    chest = s.add("Chest", (-2.05, 0, -0.9), turn=QUARTER)
    s.interact(chest, DRAWER, "drawer", starts=[("lock", "locked")])
    for name, at, size, mat in (("Chest Body", (0, 0.425, -0.225), (0.8, 0.85, 0.45), PAINT), ("Chest Side", (0.385, 0.97, -0.225), (0.03, 0.24, 0.45), PAINT),
                                ("Chest Side", (-0.385, 0.97, -0.225), (0.03, 0.24, 0.45), PAINT), ("Chest Top", (0, 1.105, -0.2275), (0.84, 0.03, 0.465), OAK)):
        s.block(name, at, size, mat, chest)
        s.collider(chest, at, [v / 2 for v in size])
    drawer = s.add("Drawer", (0, 0.97, 0), parent=chest)
    s.body(drawer)
    # A box open above: its bottom is so high that a hand gets to it over the front.
    for at, half in (((0, 0, -0.01), (0.365, 0.11, 0.01)), ((0, -0.0175, -0.205), (0.35, 0.0925, 0.185)), ((0, -0.01, -0.395), (0.35, 0.08, 0.005)),
                     ((-0.345, -0.01, -0.21), (0.005, 0.08, 0.19)), ((0.345, -0.01, -0.21), (0.005, 0.08, 0.19))):
        s.collider(drawer, at, half)
    s.block("Drawer Front", (0, 0, -0.01), (0.73, 0.22, 0.02), PAINT, drawer)
    s.block("Drawer Bottom", (0, 0.07, -0.21), (0.7, 0.01, 0.38), INSIDE, drawer)
    s.block("Drawer Back", (0, -0.01, -0.395), (0.7, 0.16, 0.01), INSIDE, drawer)
    for x in (-0.345, 0.345):
        s.block("Drawer Side", (x, -0.01, -0.21), (0.01, 0.16, 0.38), INSIDE, drawer)
        s.block("Handle Post", (x * 0.26, 0.01, 0.02), (0.012, 0.012, 0.04), METAL, drawer)
    s.block("Handle", (0, 0.01, 0.045), (0.2, 0.018, 0.014), METAL, drawer)

    # The door: +Z of its frame is into the garden, its leaf hangs at the hinge and goes along the wall towards the switch.
    door = s.add("Door", (2.5 + WALLS / 2, 0, HINGE), turn=QUARTER)
    s.interact(door, DOOR, "door")
    leaf = s.add("Leaf", parent=door)
    s.add("Step", parent=door)
    s.body(leaf)
    s.collider(leaf, (0.54, 1.025, 0), (0.53, 1.015, 0.02))
    s.block("Leaf Panel", (0.54, 1.025, 0), (1.06, 2.03, 0.04), PAINT, leaf)
    for z in (-1, 1):
        s.block("Leaf Rose", (1.0, 1.0, 0.024 * z), (0.045, 0.16, 0.008), METAL, leaf)
        s.block("Leaf Handle Neck", (1.0, 1.0, 0.045 * z), (0.016, 0.016, 0.05), METAL, leaf)
        s.block("Leaf Handle", (0.92, 1.0, 0.07 * z), (0.18, 0.018, 0.016), METAL, leaf)

    # The switch, facing into the room, and the lamp on the ceiling that follows it. It is on at first.
    switch = s.add("Switch", (2.5, 0, HINGE - 1.35), turn=QUARTER_BACK)
    s.interact(switch, SWITCH, "switch", starts=[("light", "on")])
    s.block("Switch Plate", (0, 1.20, 0.004), (0.085, 0.085, 0.008), TRIM, switch)
    rocker = s.add("Rocker", (0, 1.20, 0.01), turn=(-0.06104854, 0, 0, 0.9981348), parent=switch)  # 7 degrees one way; on, 7 the other.
    s.block("Rocker Face", (0, 0, 0), (0.045, 0.06, 0.012), WALL, rocker)
    lamp = s.add("Lamp", (tx, 0, tz))
    s.interact(lamp, LAMP, "lamp", links=[("light", "switch", "light")])
    s.block("Lamp Rose", (0, TOP - 0.015, 0), (0.12, 0.03, 0.12), METAL, lamp)
    s.block("Lamp Rod", (0, TOP - 0.13, 0), (0.02, 0.2, 0.02), METAL, lamp)
    s.block("Unlit", (0, TOP - 0.3, 0), (0.36, 0.18, 0.36), SHADE, lamp)
    lit = s.add("Lit", (0, TOP - 0.3, 0), parent=lamp)
    s.block("Lit Shade", (0, 0, 0), (0.36, 0.18, 0.36), SHADE_LIT, lit)
    bulb = s.add("Bulb", (0, -0.16, 0), parent=lit)
    s.record(bulb, 2, f"LIGHT {bulb} point 1 0.8 0.5 150000 5 25 35 0")

    # The folder, where who sits on the chair has it before them.
    # Beside the chair, not before it: who stands gets to it past the pushed-in chair, who sits from their place.
    folder = s.add("Folder", (tx - 0.23, 0.76, tz + 0.19))
    s.interact(folder, FOLDER_FILE, "folder")
    s.record(folder, 11, f"SCRIPT {folder} {ref(READ)} 1 chest e {chest}")
    s.body(folder)
    s.collider(folder, half=(0.115, 0.01, 0.155))
    s.block("Folder Cover", (0, 0, 0), (0.23, 0.02, 0.31), FOLDER, folder)
    # As it is while it is read.
    inside = s.add("Folder Open", parent=folder)
    s.block("Folder Back", (0, -0.006, 0), (0.23, 0.008, 0.31), FOLDER, inside)
    s.block("Paper", (0, 0.0, 0.0), (0.205, 0.004, 0.285), PAPER, inside)
    for line, wide in enumerate((0.07, 0, 0.16, 0.15, 0.16, 0.05, 0, 0.16, 0.14, 0.16, 0.09)):
        if wide:
            s.block("Writing", ((wide - 0.17) / 2, 0.0022, -0.115 + 0.021 * line), (wide, 0.0008, 0.004), INK, inside)

    def person(name, at, turn, **mover):
        id = s.add(name, at, turn=turn)
        s.body(id)
        s.interact(id, PERSON)
        s.collider(id, (0, 0.9, 0), shape="capsule", radius=0.3, half_height=0.6)
        s.mesh(id, model=MANNEQUIN)
        s.behavior(id, "character_mover", speed=1.5, sprint_speed=2.6, acceleration=12, turn_rate=9, jump_height=0.3, **mover)
        s.record(id, 8, f'ANIMATOR {id} - "Idle_Loop" 1 1 0 1')
        s.record(id, 9, f"ANIMGRAPH {id} {ref(GRAPH)}")

    # In the garden before the door, near enough that the first thing on the screen says how to open it.
    person("Player", (4.15, 0, 1.2), QUARTER_BACK)
    eye = s.add("Eye", (6.6, 2.1, 1.0), turn=looking(-1, -0.2, 0))
    s.record(eye, 1, f"CAMERA {eye} 55 0.05 100 1")
    s.behavior(eye, "third_person_camera", distance=2.6, height=1.45, shoulder=0.35)
    if somebody_at_the_door:
        person("Ann", (3.3, 0, 0.9), QUARTER_BACK, input=0)
    s.write(ROOT / ("Tests/somebody_at_the_door.scene" if somebody_at_the_door else "Scenes/room.scene"))
    return len(s.entities)


if __name__ == "__main__":
    print(f"wrote {ROOT}: {room()} entities, {room(True)} with somebody at the door")
