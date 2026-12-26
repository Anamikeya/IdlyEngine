# The project the Script Performance panel is timed on (Milestone 13, slice 1c): 50 scripts, 10 instances of each, all
# running every tick and none alike. Some do what the panel has marks for: Worker 10 uses a coroutine, Worker 20 spawns
# and destroys, Worker 30 has an on_stop, Worker 40 looks things up. Worker 25 is the costliest, and of its instances
# "Worker 25 g". One entity has a "##" in its name, where ImGui would end a label. The same arguments write the same bytes.
#
#   python -I Tests/Performance/make_script_profile_scene.py <new or empty folder> [--scripts 50] [--instances 10]
#   engine_editor.exe --hidden --config-dir <scratch> --scene <folder>/main.scene --perf-run 20 --perf-scripts
#       --run Window.ScriptPerformance --perf-log <file>
#
# The perf log's panel_script_performance_* lines are the panel's (docs/testing/README.md).
import argparse, hashlib, pathlib

arguments = argparse.ArgumentParser()
arguments.add_argument("folder", type=pathlib.Path)
arguments.add_argument("--scripts", type=int, default=50)
arguments.add_argument("--instances", type=int, default=10)
options = arguments.parse_args()
if options.folder.exists() and any(options.folder.iterdir()): raise SystemExit(f"{options.folder} is not empty")

def write(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")

def body(n):
    if n == 10:
        return """function Worker:tick(dt)
	local steps = coroutine.wrap(function() for i = 1, 5 do coroutine.yield(i) end end)
	for i = 1, 5 do self.sum = (self.sum or 0) + steps() end
end
"""
    if n == 20:
        return """function Worker:tick(dt)
	if self.made and self.made.valid then self.made:destroy() end
	if engine.ticks() % 30 == 0 and #self.entity.name < 14 then self.made = engine.spawn(self.entity) end
end
"""
    if n == 40:
        return """function Worker:tick(dt)
	for i = 1, 3 do self.seen = engine.find("Worker 01 a") end
end
"""
    return f"""function Worker:tick(dt)
	self.t = (self.t or 0) + dt
	for i = 1, self.work do self.sum = (self.sum or 0) + i % 7 end
	self.entity.position = self.entity.position + Vec3(0, math.sin(self.t) * 0.001, 0)
end
""" + ("function Worker:late_tick(dt) self.late = (self.late or 0) + 1 end\n" if n % 5 == 0 else "") \
    + ("function Worker:on_stop() self.done = true end\n" if n == 30 else "")

entities, records = [], []
def entity(name, x=0.0, y=0.0, z=0.0):
    entities.append(f'ENTITY {len(entities) + 1} 0 "{name}" {x:g} {y:g} {z:g} 0 0 0 1 1 1 1')
    return len(entities)

eye = entity("Camera", 0, 12, 40)
records.append(f"CAMERA {eye} 60 0.1 500 1")
sun = entity("Sun", 0, 20, 0)
records.append(f"LIGHT {sun} directional 1 1 1 80000 10 25 35 0")
for n in range(1, options.scripts + 1):
    path = f"Scripts/Worker{n:02}.lua"
    guid = hashlib.sha1(path.encode()).hexdigest()[:16]
    work = 1200 if n == 25 else 5 + n * 7 % 40
    write(options.folder / "Assets" / path, f"local Worker = {{ properties = {{ work = {work} }} }}\n{body(n)}return Worker\n")
    write(options.folder / "Assets" / (path + ".meta"), f"version = 1\nid = {guid}\n")
    for i in range(options.instances):
        made = entity(f"Worker {n:02} {chr(97 + i % 26) * (1 + i // 26)}" + (" ##2" if n == 25 and i == 1 else ""), (n - options.scripts / 2) * 1.2, 0, -i * 1.2)
        records.append(f"MESH {made} cube {0.2 + n % 5 * 0.15:g} 0.5 {0.8 - n % 7 * 0.1:g} 0.8 0 - - - 1 1")
        extra = " 1 work n 6000" if n == 25 and i == 6 else " 0"
        records.append(f'SCRIPT {made} {guid} "{path}"{extra}')
write(options.folder / "Game.project", 'ENGINE_PROJECT 1\nname "Script Profile"\nstart_scene "main.scene"\n')
write(options.folder / "main.scene", "\n".join([f"ENGINE_SCENE 8 {len(entities) + 1} {len(entities)}"] + entities + [f"COMPONENTS {len(records)}"] + records) + "\n")
print(f"{options.folder}: {options.scripts} scripts, {options.scripts * options.instances} instances")
