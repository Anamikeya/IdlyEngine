"""The full room with every object interactive (Milestone 14, slice 8a): generate_full_room.py --interactive writes it with this.

interactive_<objects>.scene has the same room and objects as room_<objects>.scene, each with an object file and a key of its own:
  large ones  furniture: a place on top for things, and a mark that is made and taken off by hand
  small ones  things to take, carry and put down, 4 on each large one
and in place of the camera's tour the Mannequin of Templates/Room with the third-person camera. Scripts/RoomUser.lua walks it round the
aisle for ever, by ticks, the same way every run: it takes something, carries it to the next stop, puts it down there, or marks a
piece of furniture, and looks about meanwhile. So the engine chooses among the things in reach, asks for room to put something
down, and walks, reaches and carries, all that costs time. How much is in a --perf-log ("interactions_ms_mean" and after it) and in the
phone's log every ten seconds. Tests/interactive.test checks that things were indeed taken, put down and marked.
"""
import pathlib
import shutil

REPO = pathlib.Path(__file__).resolve().parents[2]
TEMPLATE = REPO / "Templates" / "Room" / "Project" / "Assets"
MANNEQUIN, GRAPH, PERSON = "models/Mannequin.glb", "Animation/Person.animgraph", "objects/mannequin.object"
THING, FURNITURE, USER = "objects/thing.object", "objects/furniture.object", "Scripts/RoomUser.lua"
STOPS = [(-2.7, 2.5), (0, 2.5), (2.7, 2.5), (4.15, 0.9), (4.15, -0.9), (2.7, -2.5), (0, -2.5), (-2.7, -2.5), (-4.15, -0.9), (-4.15, 0.9)]
CORNERS = {2: (4.15, 2.5), 4: (4.15, -2.5), 7: (-4.15, -2.5), 9: (-4.15, 2.5)}  # On the way from this stop to the next.

THING_FILE = """ENGINE_OBJECT 1
name "Thing"                                 # its middle is its own zero; each thing has a file with its own size, based on this
size 0.15 0.15 0.15
carry hand at 0 0 -0.075
action take "Take it"
  kind take
  when self free
  uses hands
  reach 0.6
  enter reach
  take any at touch
action put "Put it down"
  kind put
  when self held
  uses hands
  reach 0.6
  enter reach
  put at touch
"""
FURNITURE_FILE = """ENGINE_OBJECT 1
name "Furniture"                             # each piece has a file with its own points and place, based on this
state mark off on
point front at 0 0 0.95 yaw 180
point edge at 0 0.8 0.4
place top at 0 0.85 0 size 0.8 0.5 0.8
action mark "Mark it"
  when mark off
  stand front
  enter reach
  hand any edge
  set mark on at touch
action unmark "Take the mark off"
  when mark on
  stand front
  enter reach
  hand any edge
  set mark off at touch
"""

USER_FILE = """-- Whoever uses the room of interactive objects (tools/room/interactive_room.py): round the aisle, and at each stop takes something,
-- puts it down, or marks a piece of furniture. By ticks and not by the clock, so that every run is the same.
local User = { properties = { taken = 0, put = 0, marked = 0, refused = 0, laps = 0 } }

local way = { %s }
local pace = 1.5

local function apart(a, b)
  local x, z = a.x - b.x, a.z - b.z
  return math.sqrt(x * x + z * z)
end

function User:start()
  self.things, self.furniture = {}, {}
  for i = 0, %d do
    local object = engine.interact.find(string.format("object_%%03d", i))
    local list = i %% 5 == 0 and self.furniture or self.things
    list[#list + 1] = object
  end
  self.at = 1       -- The point of the way it goes to.
  self.stops = 0
  self.waited = 0   -- Ticks at a stop, or on the way to it.
  self.busy = nil   -- What was begun.
  self.ticks = 0
end

-- The four of a list that are nearest, the nearest first.
function User:nearest(list)
  local here, near = self.entity.world_position, {}
  for _, object in ipairs(list) do
    local far = apart(object.world_position, here)
    local place = #near + 1
    while place > 1 and near[place - 1].far > far do place = place - 1 end
    if place <= 4 then
      table.insert(near, place, { object = object, far = far })
      near[5] = nil
    end
  end
  return near
end

function User:begin(list, action)
  for _, one in ipairs(self:nearest(list)) do
    local what = action
    if not what then what = one.object:object_state("mark") == "on" and "unmark" or "mark" end
    if engine.interact.use(self.entity, one.object, what) then
      self.busy = what
      return true
    end
  end
  self.refused = self.refused + 1
  return false
end

function User:go_on()
  self.at = self.at + 1
  if self.at > #way then self.at, self.laps = 1, self.laps + 1 end
  self.waited = 0
end

function User:tick(dt)
  self.ticks = self.ticks + 1
  local here, goal = self.entity.world_position, way[self.at]
  local x, z = goal[1] - here.x, goal[2] - here.z
  local far = math.sqrt(x * x + z * z)
  local stop = goal[3]
  self.waited = self.waited + 1
  local arrived = far < 0.15 or self.waited > 360

  -- Looks along the way and to both sides, and at a stop to the side it is about.
  local yaw = stop and arrived and stop or math.deg(math.atan(-x, -z))
  engine.camera.set_angles(yaw + 40 * math.sin(self.ticks / 60), -20)

  if engine.interact.current(self.entity) then return end
  if self.busy then
    local held = engine.interact.held(self.entity)
    if self.busy == "take" and held then self.taken = self.taken + 1
    elseif self.busy == "put" and not held then self.put = self.put + 1
    elseif self.busy == "mark" or self.busy == "unmark" then self.marked = self.marked + 1 end
    self.busy = nil
    self:go_on()
    return
  end
  if not arrived then
    engine.character.move(self.entity, pace * x / far, pace * z / far)
    return
  end
  if not stop then self:go_on() return end
  if self.waited %% 60 ~= 0 then return end -- A moment to look about.
  self.stops = self.stops + 1
  local held = engine.interact.held(self.entity)
  if held then
    if engine.interact.use(self.entity, held, "put") then
      self.busy = "put"
    else
      self.refused = self.refused + 1
      self:go_on()
    end
  elseif self.stops %% 3 == 0 then
    if not self:begin(self.furniture) then self:go_on() end
  elseif not self:begin(self.things, "take") then
    self:go_on()
  end
end

return User
"""

TEST = """test "Things are taken, put down and marked all the way round"
scene "%s"
tick 60: expect log has no "Interactions:"
tick 3600: expect "Player" script taken is at least 4
tick 3600: expect "Player" script put is at least 3
tick 3600: expect "Player" script marked is at least 2
"""


def write(full, room, scenes, count, sizes):
    """`full` is generate_full_room.py, `room` its files, `scenes` its scenes by name; `sizes` the objects' own."""
    d = full.district
    ref = lambda path: f'{d.asset_id(path)} "{path}"'
    for path in (MANNEQUIN, GRAPH, PERSON):
        target = room.out / "Assets" / path
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(TEMPLATE / path, target)
        shutil.copyfile(TEMPLATE / (path + ".meta"), target.with_name(target.name + ".meta"))
        room.files += 1
    room.write(THING, THING_FILE)
    room.write(FURNITURE, FURNITURE_FILE)
    points = []
    for i, (x, z) in enumerate(STOPS):
        # The camera's yaw: to the island and to the wall by turns. 0 looks along -Z, 90 along -X.
        inward = (0 if z > 0 else 180) if abs(z) > 2 else (90 if x > 0 else -90)
        points.append(f"{{ {x}, {z}, {inward + 180 * (i % 2)} }}")
        if i in CORNERS:
            points.append("{ %s, %s }" % CORNERS[i])
    room.write(USER, USER_FILE % (", ".join(points), count - 1))

    def visitor(s):
        person = s.add("Player", (0, 0, full.AISLE[1]))
        s.body(person, "kinematic", sleep=0, lock=1)
        s.components.append(f"COLLIDER {person} capsule 0 0.9 0 0 0 0 1 0.5 0.5 0.5 0.3 0.6 1000 0.8 0 0 0 {d.ALL_BITS} {d.ALL_BITS}")
        s.components.append(f"MESH {person} cube 1 1 1 0.65 0 {ref(MANNEQUIN)} - - 1 1")
        s.behavior(person, "character_mover", speed=1.5, sprint_speed=2.6, acceleration=12, turn_rate=9, jump_height=0.3)
        s.animator(person, "Idle_Loop")
        s.components.append(f"ANIMGRAPH {person} {ref(GRAPH)}")
        s.script(person, USER)
        s.components.append(f'INTERACT {person} {ref(PERSON)} "" 0 0')
        eye = s.add("Eye", (0, 1.6, full.AISLE[1] + 1))
        s.camera(eye, 55, 0.05, 100)
        s.behavior(eye, "third_person_camera", distance=2.0, height=1.45, shoulder=0.35)

    s = full.base_scene(visitor=visitor)
    n = d.number
    for i, (x, y, z), turn in full.placed(count, sizes, room.seed):
        w, h, deep = sizes[i]
        name, model = f"object_{i:03d}", f"Room/object_{i:03d}"
        file = model + ".object"
        rotation = d.yaw_quaternion(turn)
        if i % 5 == 0:  # The model stands on the entity's zero. Before a low one one stands nearer for the arm to get there.
            id = s.add(name, (x, y, z), rotation=rotation)
            full.mesh(s, id, (1, 1, 1), model + ".glb", model + ".material")
            s.box_collider(id, size=sizes[i])
            text = (f'based_on "{FURNITURE}"\nname "Furniture {i}"\npoint front at 0 0 {n(deep / 2 + (0.55 if h >= 0.78 else 0.42))} yaw 180\npoint edge at 0 {n(h)} {n(deep / 2 - 0.02)}\n'
                    f"place top at 0 {n(h + 0.002)} 0 size {n(w)} 0.5 {n(deep)}\n")
        else:  # A thing to carry has its zero in its middle, and the model is a child that hangs half its height lower.
            id = s.add(name, (x, y + h / 2 + 0.002, z), rotation=rotation)
            s.body(id, "kinematic")
            half = " ".join(n(v / 2) for v in (w, h, deep))
            s.components.append(f"COLLIDER {id} box 0 0 0 0 0 0 1 {half} 0.5 0.5 1000 0.8 0 0 0 {d.ALL_BITS} {d.ALL_BITS}")
            full.mesh(s, s.add(name + "_model", (0, -h / 2, 0), parent=id), (1, 1, 1), model + ".glb", model + ".material")
            text = f'based_on "{THING}"\nname "Thing {i}"\nsize {n(w)} {n(h)} {n(deep)}\ncarry hand at 0 0 {n(-deep / 2)}\n'
        room.write(file, "ENGINE_OBJECT 1\n" + text)
        s.components.append(f'INTERACT {id} {ref(file)} "{name}" 0 0')
    scene = f"interactive_{count}.scene"
    scenes[scene] = s
    d.write_text(room.out / "Tests" / "interactive.test", TEST % scene)
