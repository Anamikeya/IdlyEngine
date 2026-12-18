"""Writes the test projects of the Milestone 12 limits run, area horde-scripting.

    python -I gen.py <scratch folder> <kind> <count> [key=value...]

Prints the project folder it wrote: <scratch>/<kind>_<count>[_<tag>]/ with Game.project, test.scene and the assets it
uses (Mannequin.glb copied with its .meta from the shooter sample or the Third Person template; scripts and graphs
written here). Formats: CLAUDE.md "Content formats", Engine/Scene/src/Serialization.cpp.

Kinds (count = the thing that is stepped):
  horde N [level=60] [walls=0] [spawners=1] [far=0]
        A square floor `level` metres wide, `walls` random static box walls (1-4 m, 3 m tall) on it, a player in the
        middle (health 1e12, so the run never ends), `spawners` horde_spawner entities (Mannequin, Walk_Loop) with
        max_alive N/spawners, rate 1e6 (all of them on the first playing tick), spawning anywhere on the floor.
        far=D adds one stray 0.2 m static box at x = z = D metres (it widens the horde's level to reach it).
  hordewrap S        S spawners (Mannequin). Only spawner 0 (points 7) and spawner 256 (points 1000) are active; a script
                     kills every agent with engine.horde.damage on tick 30, so the score says whose points were used.
  hordecap N         one spawner, max_alive 0 (spawns nothing by itself); a script calls engine.horde.spawn(spawner, N)
                     on its first tick and keeps the answer in its `made` property.
  scripts N [mode=mover|empty|busy] [iters=0]
        N entities (cubes, no physics) each running one script: mover = the shooter's Mover (reads and sets position),
        empty = properties only, no tick; busy = a tick that runs a numeric loop of `iters` steps.
  sandbox 1 mode=<m> [arg=<n>] [victims=1] [copies=1]
        `copies` entities (1) run Scripts/Sandbox.lua in mode m (loop, loop_pcall, near, bigstr, leak, recurse, crecurse,
        pattern, spawn); `victims` other entities run Scripts/Victim.lua, which allocates a little every tick and counts
        the ticks it got through.
  api N op=<find|raycast|pos_read|pos_write|vec|spawn|horde_spawn> [scene=1000]
        One script makes N calls of `op` per tick, in a scene of `scene` plain entities (and a floor collider).
  graphs N [mode=graph|clip]
        N Mannequins (Third Person template model): mode graph = ANIMATOR + ANIMGRAPH Bench.animgraph (a 3-point
        blend1d with sync, parameter speed 3), mode clip = ANIMATOR Walk_Loop only. No physics.
  clipevents N [speed=1]
        N Mannequins (shooter sample model: footstep events at 0.02 and 0.667 s of Walk_Loop) playing Walk_Loop at
        `speed`, each running Scripts/Events.lua, which counts on_clip_event calls into one shared module; one
        reporter instance shows the total in its `events` property.
  badgraph 1 what=<states|transitions|params|points|conditions|bytes>
        One Mannequin with a graph just over the named limit (65 states, 257 transitions, 33 params, 9 points,
        9 conditions, 65 KiB).
"""
import math
import pathlib
import random
import shutil
import sys

REPO = pathlib.Path(__file__).resolve().parents[5]
SAMPLE = REPO / "Samples" / "PhysicsShooter" / "Assets"
TEMPLATE = REPO / "Templates" / "ThirdPerson" / "Project" / "Assets"
MANNEQUIN = '3587bebaf186dc15 "models/Mannequin.glb"'
ALL = "18446744073709551615"

IDS = {
    "Scripts/Mover.lua": "00000000000a0001",
    "Scripts/Empty.lua": "00000000000a0002",
    "Scripts/Busy.lua": "00000000000a0003",
    "Scripts/Sandbox.lua": "00000000000a0004",
    "Scripts/Victim.lua": "00000000000a0005",
    "Scripts/Api.lua": "00000000000a0006",
    "Scripts/Killer.lua": "00000000000a0007",
    "Scripts/Spawner.lua": "00000000000a0008",
    "Scripts/Events.lua": "00000000000a0009",
    "Scripts/counter.lua": "00000000000a000a",
    "Animation/Bench.animgraph": "00000000000a0100",
    "Animation/Bad.animgraph": "00000000000a0101",
}


def ref(path):
    return f'{IDS[path]} "{path}"'


SCRIPTS = {
    "Scripts/Mover.lua": (SAMPLE / "Scripts" / "Mover.lua").read_text(encoding="utf-8"),
    "Scripts/Empty.lua": """local Empty = { properties = { speed = 1 } }
return Empty
""",
    "Scripts/Busy.lua": """local Busy = { properties = { iters = 0, sum = 0 } }
function Busy:tick(dt)
  local s = 0
  for i = 1, self.iters do s = s + i end
  self.sum = s
end
return Busy
""",
    # Each mode is one way of pushing at the sandbox. `ticks` counts the ticks whose call returned.
    "Scripts/Sandbox.lua": """local Sandbox = { properties = { mode = "loop", arg = 0, ticks = 0, note = "", template = Entity() } }
local hoard = {}
function Sandbox:tick(dt)
  local m, n = self.mode, self.arg
  if m == "loop" then
    while true do end
  elseif m == "loop_pcall" then
    while true do pcall(function() while true do end end) end
  elseif m == "near" then
    local s = 0
    for i = 1, n do s = s + i end
    self.note = tostring(s)
  elseif m == "bigstr" then
    local s = string.rep("x", n)
    self.note = tostring(#s)
  elseif m == "leak" then
    hoard[#hoard + 1] = string.rep(tostring(#hoard), n)
    self.note = tostring(#hoard)
  elseif m == "recurse" then
    local function f(k) return f(k + 1) + 1 end
    f(1)
  elseif m == "crecurse" then
    local t = setmetatable({}, {})
    getmetatable(t).__index = function(tt, k) return tt[k .. "x"] end
    local _ = t.a
  elseif m == "pattern" then
    local s = string.rep("a", n)
    self.note = tostring(string.find(s, ".-.-b"))
  elseif m == "spawn" then
    for i = 1, n do engine.spawn(self.template, Vec3(0, -50, 0)) end
    self.note = tostring(engine.ticks())
  end
  self.ticks = self.ticks + 1
end
return Sandbox
""",
    "Scripts/Victim.lua": """local Victim = { properties = { ticks = 0, kept = 0 } }
function Victim:tick(dt)
  local t = {}
  for i = 1, 100 do t[i] = Vec3(i, 0, 0) end
  self.kept = #t
  self.ticks = self.ticks + 1
end
return Victim
""",
    "Scripts/Api.lua": """local Api = { properties = { op = "find", count = 0, calls = 0, target = Entity(), spawner = Entity() } }
function Api:tick(dt)
  local op, n, e = self.op, self.count, self.entity
  local hits = 0
  if op == "find" then
    for i = 1, n do if engine.find("Plain 999999") then hits = hits + 1 end end
  elseif op == "find_first" then
    for i = 1, n do if engine.find("Floor") then hits = hits + 1 end end
  elseif op == "raycast" then
    local o, d = Vec3(0, 5, 0), Vec3(0, -1, 0)
    for i = 1, n do if engine.raycast(o, d, 20) then hits = hits + 1 end end
  elseif op == "pos_read" then
    local p
    for i = 1, n do p = e.position end
    hits = n
  elseif op == "pos_write" then
    for i = 1, n do e.position = Vec3(i % 7, 0, 0) end
    hits = n
  elseif op == "vec" then
    local v = Vec3(1, 2, 3)
    for i = 1, n do v = v + Vec3(0, 0, 1) end
    hits = n
  elseif op == "spawn" then
    for i = 1, n do if engine.spawn(self.target, Vec3(0, -50, 0)) then hits = hits + 1 end end
  elseif op == "horde_spawn" then
    for i = 1, n do hits = hits + engine.horde.spawn(self.spawner, 1) end
  end
  self.calls = self.calls + hits
end
return Api
""",
    "Scripts/Killer.lua": """local Killer = { properties = { when = 30, killed = 0, alive_before = 0 } }
function Killer:tick(dt)
  if engine.ticks() == self.when then
    self.alive_before = engine.horde.count()
    self.killed = engine.horde.damage(Vec3(0, 0, 0), 100000, 1e9)
  end
end
return Killer
""",
    "Scripts/Spawner.lua": """local Spawner = { properties = { spawner = Entity(), count = 0, made = -1, alive = 0 } }
function Spawner:tick(dt)
  if self.made < 0 then self.made = engine.horde.spawn(self.spawner, self.count) end
  self.alive = engine.horde.count()
end
return Spawner
""",
    "Scripts/counter.lua": """return { events = 0 }
""",
    "Scripts/Events.lua": """local counter = require "/Game/Scripts/counter"
local Events = { properties = { reporter = false, events = 0 } }
function Events:on_clip_event(name, point)
  counter.events = counter.events + 1
end
function Events:late_tick(dt)
  if self.reporter then self.events = counter.events end
end
return Events
""",
}

BENCH_GRAPH = """ENGINE_ANIMGRAPH 1
param speed float 3
blend 0.2
start move
state move blend1d speed sync 1
point move 1.5 "Walk_Loop"
point move 4.5 "Jog_Fwd_Loop"
point move 7 "Sprint_Loop"
state idle clip "Idle_Loop"
transition move idle when speed <= 0.3
transition idle move when speed > 0.3
"""


def bad_graph(what):
    head = "ENGINE_ANIMGRAPH 1\nparam speed float 3\nblend 0.2\nstart s0\n"
    if what == "states":
        return head + "".join(f'state s{i} clip "Walk_Loop"\n' for i in range(65))
    if what == "transitions":
        return head + 'state s0 clip "Walk_Loop"\nstate s1 clip "Idle_Loop"\n' + "".join(
            f"transition s0 s1 when speed > {i}.5\n" for i in range(257))
    if what == "params":
        return ("ENGINE_ANIMGRAPH 1\n" + "".join(f"param p{i} float 0\n" for i in range(33)) + 'start s0\nstate s0 clip "Walk_Loop"\n')
    if what == "points":
        return head.replace("start s0", "start s0") + "state s0 blend1d speed\n" + "".join(
            f'point s0 {i} "Walk_Loop"\n' for i in range(9))
    if what == "conditions":
        return head + 'state s0 clip "Walk_Loop"\nstate s1 clip "Idle_Loop"\ntransition s0 s1 when ' + " and ".join(
            f"speed > {i}" for i in range(9)) + "\n"
    if what == "bytes":
        return head + 'state s0 clip "Walk_Loop"\n' + ("# " + "x" * 98 + "\n") * 670
    raise SystemExit("unknown badgraph " + what)


def quat_x(deg):
    a = math.radians(deg) / 2
    return (math.sin(a), 0.0, 0.0, math.cos(a))


class Scene:
    def __init__(self):
        self.ents, self.comps, self.next = [], [], 1

    def entity(self, name, p, q=(0, 0, 0, 1), s=(1, 1, 1), parent=0):
        eid = self.next
        self.next += 1
        f = lambda v: " ".join(repr(float(x)) for x in v)
        self.ents.append(f'ENTITY {eid} {parent} "{name}" {f(p)} {f(q)} {f(s)}')
        return eid

    def add(self, line):
        self.comps.append(line)

    def text(self):
        return (f"ENGINE_SCENE 8 {self.next} {len(self.ents)}\n" + "\n".join(self.ents) + f"\nCOMPONENTS {len(self.comps)}\n"
                + "\n".join(self.comps) + "\n")


def write_meta(path, hex_id, extra=""):
    pathlib.Path(str(path) + ".meta").write_text(f"version = 1\nid = {hex_id}\n{extra}", encoding="utf-8", newline="\n")


def setup(project, model_from=SAMPLE):
    assets = project / "Assets"
    (assets / "models").mkdir(parents=True, exist_ok=True)
    (assets / "Scripts").mkdir(parents=True, exist_ok=True)
    (assets / "Animation").mkdir(parents=True, exist_ok=True)
    shutil.copyfile(model_from / "models" / "Mannequin.glb", assets / "models" / "Mannequin.glb")
    shutil.copyfile(model_from / "models" / "Mannequin.glb.meta", assets / "models" / "Mannequin.glb.meta")
    for path, text in SCRIPTS.items():
        (assets / path).write_text(text, encoding="utf-8", newline="\n")
        write_meta(assets / path, IDS[path])
    (assets / "Animation" / "Bench.animgraph").write_text(BENCH_GRAPH, encoding="utf-8", newline="\n")
    write_meta(assets / "Animation" / "Bench.animgraph", IDS["Animation/Bench.animgraph"])
    (project / "Game.project").write_text('ENGINE_PROJECT 1\nname "Limits"\nstart_scene "test.scene"\n', encoding="utf-8", newline="\n")
    return assets


def env_sun_camera(sc, cam=(0, 30, 40), pitch=-35, camera=True):
    e = sc.entity("Environment", (0, 0, 0))
    sc.add(f"ENVIRONMENT {e} procedural - 0.32 0.5 0.82 0.78 0.84 0.92 0.3 0.27 0.24 25000 0 1 15 aces medium 60 1 1")
    e = sc.entity("Sun", (0, 50, 0), quat_x(-50))
    sc.add(f"LIGHT {e} directional 1 0.95 0.86 85000 10 25 35 1")
    if camera:
        e = sc.entity("Camera", cam, quat_x(pitch))
        sc.add(f"CAMERA {e} 68 0.1 2000 1")


def floor(sc, half, name="Floor"):
    e = sc.entity(name, (0, -0.5, 0), s=(2 * half, 1, 2 * half))
    sc.add(f"MESH {e} cube 0.35 0.35 0.35 0.9 0 - - - 1 1")
    sc.add(f"COLLIDER {e} box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 {ALL} {ALL}")
    return e


def player(sc, at=(0, 1, 0)):
    """The horde arena's player and camera, with health that never runs out, and a game that lasts."""
    rules = sc.entity("Game Rules", (0, 0, 0))
    sc.add(f"BEHAVIOR {rules} game_mode 1 time_limit 100000")
    p = sc.entity("Player", at)
    sc.add(f"BODY {p} kinematic 0 0 0 0 0 0 0 0 1 0 0 1")
    sc.add(f"COLLIDER {p} capsule 0 0 0 0 0 0 1 0.5 0.5 0.5 0.35 0.55 130 0 0 0 1 {ALL} {ALL}")
    sc.add(f"BEHAVIOR {p} player 7 walk_speed 5 sprint_speed 8.5 jump_speed 5.2 acceleration 60 air_acceleration 12 look_sensitivity 0.0022 spawn_floor -15")
    sc.add(f"BEHAVIOR {p} health 1 max 1000000000000")
    sc.add(f"BEHAVIOR {p} weapon 7 damage 25 fire_interval 0.12 magazine 15 reserve 150 reload_time 1.3 range 120 impulse 95")
    c = sc.entity("Camera", (0, 0.68, 0), parent=p)
    sc.add(f"CAMERA {c} 68 0.05 2000 1")
    return p


def spawner(sc, name, at, max_alive, area, rate=1e6, points=10, active=1):
    e = sc.entity(name, at)
    sc.add(f"MESH {e} cube 1 1 1 0.65 0 {MANNEQUIN} - - 1 1")
    sc.add(f'ANIMATOR {e} - "Walk_Loop" 1 1 0 1')
    sc.add(f"BEHAVIOR {e} horde_spawner 7 rate {rate:g} max_alive {max_alive} total 0 area_x {area:g} area_z {area:g} "
           f"points {points} active {active}")
    return e


def kind_horde(sc, n, o, rng):
    level, walls, spawners, far = float(o.get("level", 60)), int(o.get("walls", 0)), int(o.get("spawners", 1)), float(o.get("far", 0))
    half = level / 2
    env_sun_camera(sc, camera=False)
    floor(sc, half)
    for k in range(walls):
        w, d = rng.uniform(1, 4), rng.uniform(1, 4)
        x, z = rng.uniform(-half + 3, half - 3), rng.uniform(-half + 3, half - 3)
        if abs(x) < 4 and abs(z) < 4:
            x += 8
        e = sc.entity(f"Wall {k}", (x, 1.5, z), s=(w, 3, d))
        sc.add(f"MESH {e} cube 0.6 0.55 0.5 0.8 0 - - - 1 1")
        sc.add(f"COLLIDER {e} box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 {ALL} {ALL}")
    if far:
        e = sc.entity("Stray pebble", (far, 0.5, far), s=(0.2, 1, 0.2))
        sc.add(f"COLLIDER {e} box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 {ALL} {ALL}")
    player(sc)
    per = max(1, n // max(spawners, 1))  # spawners=0: the same level with no horde, a control
    for s in range(spawners):
        spawner(sc, f"Spawner {s}", (0, 0, 0), per, half - 2)


def kind_hordewrap(sc, n, o, rng):
    env_sun_camera(sc, camera=False)
    floor(sc, 30)
    player(sc, (0, 1, 25))
    for s in range(n):
        active = 1 if s in (0, 256) else 0
        points = 7 if s == 0 else (1000 if s == 256 else 0)
        spawner(sc, f"Spawner {s}", (0, 0, -20), 5, 5, rate=1e6, points=points, active=active)
    e = sc.entity("Killer", (0, -40, 0))
    sc.add(f"SCRIPT {e} {ref('Scripts/Killer.lua')} 1 when n 30")


def kind_hordecap(sc, n, o, rng):
    env_sun_camera(sc, camera=False)
    floor(sc, 60)
    player(sc)
    sp = spawner(sc, "Spawner", (0, 0, 0), 0, 55)
    e = sc.entity("Spawn caller", (0, -40, 0))
    sc.add(f"SCRIPT {e} {ref('Scripts/Spawner.lua')} 2 count n {n} spawner e {sp}")


def kind_scripts(sc, n, o, rng):
    mode = o.get("mode", "mover")
    env_sun_camera(sc, cam=(0, 60, 120))
    side = max(1, math.ceil(math.sqrt(n)))
    for k in range(n):
        i, j = divmod(k, side)
        x, z = (i - side / 2) * 1.5, (j - side / 2) * 1.5
        e = sc.entity(f"Scripted {k}", (x, 0.5, z), s=(0.5, 0.5, 0.5))
        sc.add(f"MESH {e} cube 0.7 0.5 0.3 0.8 0 - - - 1 1")
        if mode == "mover":
            sc.add(f"SCRIPT {e} {ref('Scripts/Mover.lua')} 3 a v {x:g} 0.5 {z:g} b v {x:g} 2.5 {z:g} speed n 1")
        elif mode == "empty":
            sc.add(f"SCRIPT {e} {ref('Scripts/Empty.lua')} 0")
        elif mode == "busy":
            sc.add(f"SCRIPT {e} {ref('Scripts/Busy.lua')} 1 iters n {int(o.get('iters', 0))}")


def kind_sandbox(sc, n, o, rng):
    env_sun_camera(sc)
    t = sc.entity("Template", (0, -60, 0), s=(0.2, 0.2, 0.2))
    sc.add(f"MESH {t} cube 0.7 0.5 0.3 0.8 0 - - - 1 1")
    for k in range(int(o.get("copies", 1))):
        e = sc.entity(f"Sandbox {k}", (k, 0, 0))
        sc.add(f"SCRIPT {e} {ref('Scripts/Sandbox.lua')} 3 mode t \"{o['mode']}\" arg n {float(o.get('arg', 0)):.17g} template e {t}")
    for k in range(int(o.get("victims", 1))):
        v = sc.entity(f"Victim {k}", (k, 0, 2))
        sc.add(f"SCRIPT {v} {ref('Scripts/Victim.lua')} 0")


def kind_api(sc, n, o, rng):
    env_sun_camera(sc)
    floor(sc, 30)
    plain = int(o.get("scene", 1000))
    for k in range(plain):
        sc.entity(f"Plain {k}", (k % 100, 0, k // 100))
    t = sc.entity("Template", (0, -60, 0))
    sp = 0
    if o["op"] == "horde_spawn":
        player(sc)
        sp = spawner(sc, "Spawner", (0, 0, 0), 0, 25)
    e = sc.entity("Caller", (0, 1, 0))
    sc.add(f"SCRIPT {e} {ref('Scripts/Api.lua')} 4 op t \"{o['op']}\" count n {n} target e {t} spawner e {sp}")


def kind_graphs(sc, n, o, rng):
    mode = o.get("mode", "graph")
    side = max(1, math.ceil(math.sqrt(n)))
    env_sun_camera(sc, cam=(0, 0.6 * side + 4, 1.0 * side + 6), pitch=-35)
    for k in range(n):
        i, j = divmod(k, side)
        e = sc.entity(f"Man {k}", ((i - side / 2) * 1.2, 0, (j - side / 2) * 1.2))
        sc.add(f"MESH {e} cube 1 1 1 0.65 0 {MANNEQUIN} - - 1 1")
        if mode == "graph":
            sc.add(f'ANIMATOR {e} - "Idle_Loop" 1 1 0 1')
            sc.add(f"ANIMGRAPH {e} {ref('Animation/Bench.animgraph')}")
        else:
            sc.add(f'ANIMATOR {e} - "Walk_Loop" 1 1 0 1')


def kind_clipevents(sc, n, o, rng):
    speed = float(o.get("speed", 1))
    side = max(1, math.ceil(math.sqrt(n)))
    env_sun_camera(sc, cam=(0, 0.6 * side + 4, 1.0 * side + 6))
    for k in range(n):
        i, j = divmod(k, side)
        e = sc.entity(f"Man {k}", ((i - side / 2) * 1.2, 0, (j - side / 2) * 1.2))
        sc.add(f"MESH {e} cube 1 1 1 0.65 0 {MANNEQUIN} - - 1 1")
        sc.add(f'ANIMATOR {e} - "Walk_Loop" {speed:g} 1 0 1')
        sc.add(f"SCRIPT {e} {ref('Scripts/Events.lua')} 1 reporter b {1 if k == 0 else 0}")


def kind_badgraph(sc, n, o, rng, assets):
    (assets / "Animation" / "Bad.animgraph").write_text(bad_graph(o["what"]), encoding="utf-8", newline="\n")
    write_meta(assets / "Animation" / "Bad.animgraph", IDS["Animation/Bad.animgraph"])
    env_sun_camera(sc)
    e = sc.entity("Man", (0, 0, 0))
    sc.add(f"MESH {e} cube 1 1 1 0.65 0 {MANNEQUIN} - - 1 1")
    sc.add(f'ANIMATOR {e} - "Walk_Loop" 1 1 0 1')
    sc.add(f"ANIMGRAPH {e} {ref('Animation/Bad.animgraph')}")


def main():
    scratch, kind, count = pathlib.Path(sys.argv[1]), sys.argv[2], int(sys.argv[3])
    opts = dict(a.split("=", 1) for a in sys.argv[4:])
    tag = "_".join(f"{k}{v}" for k, v in opts.items())
    project = scratch / (f"{kind}_{count}" + (f"_{tag}" if tag else ""))
    if project.exists():
        shutil.rmtree(project)
    model_from = TEMPLATE if kind in ("graphs", "badgraph") else SAMPLE
    assets = setup(project, model_from)
    rng = random.Random(12)
    sc = Scene()
    if kind == "badgraph":
        kind_badgraph(sc, count, opts, rng, assets)
    else:
        globals()["kind_" + kind](sc, count, opts, rng)
    (project / "test.scene").write_text(sc.text(), encoding="utf-8", newline="\n")
    print(project)


if __name__ == "__main__":
    main()
