# Mirrors engine::runtime::create_project_from_template(ThirdPerson, parent, "project", relay).
import hashlib, os, shutil, sys
src, parent, relay = sys.argv[1], sys.argv[2], sys.argv[3]
target = os.path.join(parent, "project")
assert not os.path.exists(target) or not os.listdir(target)
for root, dirs, files in os.walk(src):
    dirs[:] = [d for d in dirs if d not in ("Saved", ".git", ".vs", "out") and not d.startswith("build")]
    rel = os.path.relpath(root, src)
    os.makedirs(os.path.join(target, rel), exist_ok=True)
    for f in files:
        if f.endswith(".scene.editor"): continue
        shutil.copyfile(os.path.join(root, f), os.path.join(target, rel, f))
gp = os.path.join(target, "Game.project")
lines = open(gp, "rb").read().decode().split("\n")
out = []
for l in lines:
    if l.startswith("name "): l = 'name "project"'
    out.append(l)
    if l.startswith("engine "): out.append('template "ThirdPerson"')
open(gp, "wb").write("\n".join(out).encode())
mc = os.path.join(target, ".mcp.json")
t = open(mc, "rb").read().decode()
t2 = t.replace('"command": "engine_mcp.exe"', '"command": "' + relay.replace("\\", "/") + '"')
assert t2 != t
open(mc, "wb").write(t2.encode())
h = hashlib.sha256(open(os.path.join(target, "Scenes", "level.scene"), "rb").read()).hexdigest()
print(target); print("level.scene sha256", h)
