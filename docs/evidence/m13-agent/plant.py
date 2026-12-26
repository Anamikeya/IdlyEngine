# Milestone 13, criterion 13: a project with one planted bug and one planted slow script, for an agent that has only the
# MCP tools. A copy of the Physics Shooter whose 500 movers of script_stress.scene run ten scripts, Lift0 to Lift9, all
# the sample's Mover. A draw nobody sees picks where: one name in one script gets two of its letters exchanged, and one
# Lift gets needless work in its tick. What was planted is written beside the project, to be read afterwards.
# It then starts a hidden editor on it and stays until the file `stop` is there.
#   python -I plant.py <folder of engine_editor.exe> <scratch folder, made here>
import json, os, pathlib, random, re, shutil, subprocess, sys, time

bin, scratch = os.path.abspath(sys.argv[1]), pathlib.Path(sys.argv[2]).resolve()
sample = pathlib.Path(__file__).resolve().parents[3] / "Samples" / "PhysicsShooter"
project, scripts = scratch / "project", scratch / "project" / "Assets" / "Scripts"
scratch.mkdir(); (scratch / "mcp").mkdir()
shutil.copytree(sample / "Assets", project / "Assets")
for name in ("Game.project", "script_stress.scene"): shutil.copyfile(sample / name, project / name)
draw = random.SystemRandom()

mover = (scripts / "Mover.lua").read_text(encoding="utf-8")
def save(name, text): (scripts / name).write_bytes(text.encode("utf-8"))
for i in range(10):
    save(f"Lift{i}.lua", mover)
    save(f"Lift{i}.lua.meta", f"version = 1\nid = {0xa000 + i:016x}\n")
count = -1
def lift(found):
    global count
    count += 1
    return f'{found[1]} {0xa000 + count % 10:016x} "Scripts/Lift{count % 10}.lua"'
scene = (project / "script_stress.scene").read_text(encoding="utf-8")
(project / "script_stress.scene").write_bytes(re.sub(r'(SCRIPT \d+) [0-9a-f]+ "Scripts/Mover\.lua"', lift, scene).encode("utf-8"))

lifts = [f"Lift{i}.lua" for i in range(10)]
slow = draw.choice(lifts)
work = draw.choice(["\tfor i = 1, {n} do self.scratch = (self.scratch or 0) + i % 7 end\n",
                    "\tlocal seen = {{}}\n\tfor i = 1, {n} do seen[i] = self.entity.position end\n",
                    "\tlocal text = \"\"\n\tfor i = 1, {n} // 8 do text = text .. i end\n"]).format(n=draw.randrange(800, 3000))
text = (scripts / slow).read_text(encoding="utf-8")
at = re.search(r"function \w+:tick\(dt\)\n", text).end()
save(slow, text[:at] + work + text[at:])

bugged = draw.choice([name for name in ["Gate.lua", "Button.lua", *lifts] if name != slow])
text = (scripts / bugged).read_text(encoding="utf-8")
places = [(m.start(1) + i) for m in re.finditer(r"(?:engine\.|engine\.\w+\.|entity\.|entity:|math\.)(\w{4,})", text) for i in range(len(m[1]) - 1) if m[1][i] != m[1][i + 1]]
at = draw.choice(places)
save(bugged, text[:at] + text[at + 1] + text[at] + text[at + 2:])
(scratch / "planted.json").write_text(json.dumps({"slow": slow, "work": work, "bug": bugged, "line": text[:at].count("\n") + 1,
    "was": text.splitlines()[text[:at].count("\n")].strip(), "is": (text[:at] + text[at + 1] + text[at] + text[at + 2:]).splitlines()[text[:at].count("\n")].strip()}, indent=1))

editor = subprocess.Popen([os.path.join(bin, "engine_editor.exe"), "--hidden", "--config-dir", str(scratch / "cfg"), "--project", str(project), "--scene", str(project / "script_stress.scene"),
                           "--mcp", "--mcp-dir", str(scratch / "mcp")], cwd=bin, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=0x08000000)
until = time.time() + 3600
while editor.poll() is None and not (scratch / "stop").exists() and time.time() < until: time.sleep(0.2)
if editor.poll() is None: editor.kill()
