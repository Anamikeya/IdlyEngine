"""What scripts for interactive things cost: 300 boxes, each with an object file and a script that hears of its states.

    python -I docs/evidence/m14-scripts/bench.py <bin folder>

Plays a project of its own (in %TEMP%, deleted at the end) with `engine_player.exe --headless` for TICKS and for 0 more ticks, ROUNDS times,
the ways taking turns, and prints the median time a tick of each beside the first one's. No window. Look at the PC's load first.
"""
import os, pathlib, shutil, statistics, subprocess, sys, tempfile, time

TICKS, ROUNDS, THINGS = 3000, 7, 300
WAYS = {  # What the driver's tick does.
    "nothing": "",
    "can, 30 a tick": "for i = 1, 30 do engine.interact.can(self.me, self.all[i], 'open') end",
    "object_state, 300 a tick": "for i = 1, #self.all do local s = self.all[i]:object_state('lid') end",
    "set_object_state, 1 a tick": "self.all[1]:set_object_state('lid', self.on and 'open' or 'shut', true)",
    "set_object_state, 300 a tick": "for i = 1, #self.all do self.all[i]:set_object_state('lid', self.on and 'open' or 'shut', true) end",
}

def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")

def project(folder, body):
    write(folder / "Game.project", 'ENGINE_PROJECT 1\nname "Bench"\nstart_scene "a.scene"\n')
    write(folder / "Assets/box.object", 'ENGINE_OBJECT 1\nname "Box"\nstate lid shut open\npoint front at 0 0 0.8 yaw 180\naction open "Open"\n  when lid shut\n  stand front\n  set lid open at 0.3\n')
    write(folder / "Assets/box.object.meta", "version = 1\nid = 00000000000000b0\n")
    write(folder / "Assets/Box.lua", "local Box = { properties = { told = 0 } }\nfunction Box:on_object_state(name, value, before) self.told = self.told + 1 end\nreturn Box\n")
    write(folder / "Assets/Box.lua.meta", "version = 1\nid = 00000000000000b1\n")
    write(folder / "Assets/Driver.lua", "local Driver = {}\nfunction Driver:start()\n  self.me = engine.game.controlled()\n  self.all = {}\n"
          f"  for i = 1, {THINGS} do self.all[i] = engine.interact.find('box_' .. i) end\nend\n"
          f"function Driver:tick()\n  self.on = not self.on\n  {body}\nend\nreturn Driver\n")
    write(folder / "Assets/Driver.lua.meta", "version = 1\nid = 00000000000000b2\n")
    solid = "0.5 0.5 1000 0.6 0 0 0 18446744073709551615 18446744073709551615"
    entities = ['1 0 "Floor" 0 -0.5 0 0 0 0 1 1 1 1', '2 0 "Player" 0 0 3 0 1 0 0 1 1 1']
    parts = [f"COLLIDER 1 box 0 0 0 0 0 0 1 60 0.5 60 {solid}", "BODY 2 kinematic 0 0 0 0 0 0 0 0 1 0 0 0", f"COLLIDER 2 capsule 0 0.9 0 0 0 0 1 0.5 0.5 0.5 0.3 0.6 1000 0.6 0 0 0 18446744073709551615 18446744073709551615",
             "BEHAVIOR 2 character_mover 0", 'SCRIPT 2 00000000000000b2 "Driver.lua" 0']
    entities.append('3 0 "Eye" 0 2 6 0 0 0 1 1 1 1')
    parts += ["CAMERA 3 60 0.05 300 1", "BEHAVIOR 3 third_person_camera 0"]
    for i in range(THINGS):
        id = i + 4
        entities.append(f'{id} 0 "Box {i}" {(i % 20) * 2 - 20} 0 {-(i // 20) * 2} 0 0 0 1 1 1 1')
        parts += [f'INTERACT {id} 00000000000000b0 "box.object" "box_{i + 1}" 0 0', f'SCRIPT {id} 00000000000000b1 "Box.lua" 0']
    write(folder / "a.scene", f"ENGINE_SCENE 8 {len(entities) + 1} {len(entities)}\n" + "".join(f"ENTITY {e}\n" for e in entities) + f"COMPONENTS {len(parts)}\n" + "".join(p + "\n" for p in parts))

player = pathlib.Path(sys.argv[1]).resolve() / "engine_player.exe"
scratch = pathlib.Path(tempfile.mkdtemp(prefix="m14s4-bench-"))
try:
    times = {way: [] for way in WAYS}
    for n, body in enumerate(WAYS.values()):
        project(scratch / str(n), body)
    def play(n, ticks):
        state = scratch / "state.json"
        begun = time.perf_counter()
        subprocess.run([str(player), "--headless", str(scratch / str(n)), "--ticks", str(ticks), "--state", str(state)], check=True, capture_output=True)
        taken = time.perf_counter() - begun
        text = state.read_text(encoding="utf-8")
        assert '"script_error_count":0' in text and '"issues":[]' in text, text[text.find('"script_error_count"'):][:1500]
        return taken
    for _ in range(ROUNDS):
        for n, way in enumerate(WAYS):
            times[way].append((play(n, TICKS) - play(n, 1)) * 1000 / (TICKS - 1))
    base = statistics.median(times["nothing"])
    print(f"{THINGS} things with a script each, {TICKS} ticks, median of {ROUNDS} rounds (least to most), ms a tick")
    for way, all in times.items():
        print(f"{way:30} {statistics.median(all):.4f} ({min(all):.4f} to {max(all):.4f})  over nothing: {statistics.median(all) - base:+.4f}")
finally:
    shutil.rmtree(scratch, ignore_errors=True)
