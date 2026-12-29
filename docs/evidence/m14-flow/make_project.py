#!/usr/bin/env python3
"""Writes the game the flow's tests play (Tests/Player/flow_project.h) into a folder, to look at and to try:

    python -I docs/evidence/m14-flow/make_project.py <build>/bin/interaction-proof <new folder>

The interaction proof's room and mannequin, with object files in place of the proof's driver.
"""
import pathlib
import re
import shutil
import sys

proof, out = (pathlib.Path(a) for a in sys.argv[1:3])
repo = pathlib.Path(__file__).resolve().parents[3]
if out.exists():
    sys.exit(f"{out} is already there")
shutil.copytree(proof, out)
header = (repo / "Tests/Player/flow_project.h").read_text("utf-8")
files = {name: re.search(rf'flow_{name} = R"\((.*?)\)";', header, re.S).group(1) for name in ("chair", "drawer", "bell")}
files["mannequin"] = (repo / "docs/evidence/m14-objects/Objects/mannequin.object").read_text("utf-8")
folder = out / "Assets/Objects"
folder.mkdir()
refs = {}
for i, name in enumerate(sorted(files)):
    ident = f"{0xf10a000000000001 + i:016x}"
    refs[name] = f'{ident} "Objects/{name}.object"'
    (folder / f"{name}.object").write_bytes(files[name].encode())
    (folder / f"{name}.object.meta").write_bytes(f"version = 1\nid = {ident}\n".encode())

lines = (out / "Scenes/third_person.scene").read_text("utf-8").splitlines()
head = lines[0].split()
first = int(head[2])
start = next(i for i, l in enumerate(lines) if l.startswith("COMPONENTS"))
entities, parts = lines[1:start], lines[start + 1:]
ids = {re.search(r'"(.*?)"', l).group(1): l.split()[1] for l in entities}
chair, player, drawer = ids["Chair"], ids["Player"], ids["Drawer"]


def flipped(line):
    front, name, rest = re.match(r'(ENTITY \d+ \d+ )("[^"]*")(.*)', line).groups()
    if line.split()[1] == chair:
        return f"{front}{name} 0 0 0.65 0 1 0 0 1 1 1"
    if line.split()[2] == chair:
        n = rest.split()
        n[2] = str(-float(n[2]))
        return f"{front}{name} {' '.join(n)}"
    return line


entities = [flipped(l) for l in entities]
for i, l in enumerate(parts):
    n = l.split()
    if n[0] == "COLLIDER" and n[1] == chair:
        n[5] = str(-float(n[5]))
        parts[i] = " ".join(n)
ann, bell = first, first + 1
entities += [f'ENTITY {ann} 0 "Ann" -1.2 0 1.9 0 1 0 0 1 1 1', f'ENTITY {bell} 0 "Bell" 1.6 0.81 -2.325 0 0 0 1 1 1 1']
hers = [re.sub(rf"^(\w+) {player} ", rf"\1 {ann} ", l) for l in parts if l.split()[1] == player]
hers = [re.sub(r"character_mover (\d+)", lambda m: f"character_mover {int(m.group(1)) + 1} input 0", l) for l in hers]
parts += hers + [f'INTERACT {i} {refs[f]} "{key}" 0 0' for i, f, key in
                 ((chair, "chair", "chair"), (drawer, "drawer", "drawer"), (player, "mannequin", ""), (ann, "mannequin", ""), (bell, "bell", "bell"))]
scene = [f"ENGINE_SCENE 8 {first + 2} {len(entities)}", *entities, f"COMPONENTS {len(parts)}", *parts]
(out / "Scenes/flow.scene").write_bytes(("\n".join(scene) + "\n").encode())
(out / "Game.project").write_bytes(b'ENGINE_PROJECT 1\nname "Flow"\nstart_scene "Scenes/flow.scene"\n')
