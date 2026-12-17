"""Scratch: placeholder district projects (boxes on a street grid) for the scale-cost audit. Not the M12 generator."""
import os, sys, random
out = sys.argv[1]
for n in [int(a) for a in sys.argv[2:]]:
    proj = os.path.join(out, f"district_{n}")
    os.makedirs(proj, exist_ok=True)
    rng = random.Random(12)
    ents, comps = [], []
    nid = 1
    def ent(name, p, s=(1, 1, 1)):
        global nid
        ents.append(f'ENTITY {nid} 0 "{name}" {p[0]} {p[1]} {p[2]} 0 0 0 1 {s[0]} {s[1]} {s[2]}')
        nid += 1
        return nid - 1
    i = ent("Ground", (0, -0.5, 0), (300, 1, 300))
    comps += [f"MESH {i} cube 0.5 0.5 0.5 0.8 0 - - - 1 1", f"BODY {i} static 0 0 0 0 0 0 0 0 1 1 0 0",
              f"COLLIDER {i} box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 18446744073709551615 18446744073709551615"]
    i = ent("Camera", (0, 40, 160)); comps.append(f"CAMERA {i} 60 0.1 1000 1")
    i = ent("Sun", (0, 50, 0)); comps.append(f"LIGHT {i} directional 1 1 1 3 10 0 45 1")
    side = max(1, int((n ** 0.5) + 0.999))
    pitch = 300.0 / side
    for k in range(n):
        gx, gz = k % side, k // side
        w, d, h = rng.uniform(0.3, 0.8) * pitch, rng.uniform(0.3, 0.8) * pitch, rng.uniform(1, 30)
        i = ent(f"Piece_{k}", (round(-150 + (gx + 0.5) * pitch, 3), round(h / 2, 3), round(-150 + (gz + 0.5) * pitch, 3)), (round(w, 3), round(h, 3), round(d, 3)))
        comps += [f"MESH {i} cube 0.6 0.6 0.62 0.8 0 - - - 1 1", f"BODY {i} static 0 0 0 0 0 0 0 0 1 1 0 0",
                  f"COLLIDER {i} box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.6 0 0 0 18446744073709551615 18446744073709551615"]
    with open(os.path.join(proj, "district.scene"), "w", newline="\n") as f:
        f.write(f"ENGINE_SCENE 8 {nid} {len(ents)}\n" + "\n".join(ents) + f"\nCOMPONENTS {len(comps)}\n" + "\n".join(comps) + "\n")
    with open(os.path.join(proj, "Game.project"), "w", newline="\n") as f:
        f.write('ENGINE_PROJECT 1\nname "District"\nstart_scene "district.scene"\n')
    os.makedirs(os.path.join(proj, "Assets"), exist_ok=True)
