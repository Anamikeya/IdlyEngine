# Renderer audit scratch generator: N built-in cubes of varied sizes on a 300 m street grid, a sun and a camera.
import math, random, sys, os
out_dir, n = sys.argv[1], int(sys.argv[2])
rng = random.Random(12)
os.makedirs(os.path.join(out_dir, "Assets"), exist_ok=True)
with open(os.path.join(out_dir, "Game.project"), "w", newline="\n") as f:
    f.write('ENGINE_PROJECT 1\nname "RendererAudit"\nstart_scene "district.scene"\n')
ents, comps = [], []
def ent(eid, name, p, q=(0, 0, 0, 1), s=(1, 1, 1)):
    ents.append(f'ENTITY {eid} 0 "{name}" {p[0]} {p[1]} {p[2]} {q[0]} {q[1]} {q[2]} {q[3]} {s[0]} {s[1]} {s[2]}')
# sun, pitched down
a = math.radians(-50) / 2
ent(1, "Sun", (0, 50, 0), (math.sin(a), 0, 0, math.cos(a)))
comps.append("LIGHT 1 directional 1 0.95 0.86 85000 10 25 35 1")
a = math.radians(-18) / 2
ent(2, "Camera", (0, 45, 175), (math.sin(a), 0, 0, math.cos(a)))
comps.append("CAMERA 2 68 0.1 1000 1")
ent(3, "Ground", (0, -0.05, 0), s=(300, 0.1, 300))
comps.append("MESH 3 cube 0.35 0.35 0.35 0.9 0 - - - 1 1")
# blocks of 20 m with 10 m streets: 10 x 10 blocks over 300 m; pieces scattered inside blocks
blocks = [(-150 + 30 * i + 5, -150 + 30 * j + 5) for i in range(10) for j in range(10)]
eid = 4
for k in range(n):
    bx, bz = blocks[k % len(blocks)]
    sx, sy, sz = rng.uniform(0.5, 6), rng.uniform(0.5, 20), rng.uniform(0.5, 6)
    x, z = bx + rng.uniform(sx / 2, 20 - sx / 2), bz + rng.uniform(sz / 2, 20 - sz / 2)
    yaw = rng.uniform(0, math.pi) / 2
    ent(eid, f"Piece {k}", (round(x, 3), round(sy / 2, 3), round(z, 3)), (0, repr(math.sin(yaw)), 0, repr(math.cos(yaw))), (round(sx, 3), round(sy, 3), round(sz, 3)))
    c = rng.uniform(0.3, 0.9)
    comps.append(f"MESH {eid} cube {c:.3f} {c:.3f} {c:.3f} 0.8 0 - - - 1 1")
    eid += 1
with open(os.path.join(out_dir, "district.scene"), "w", newline="\n") as f:
    f.write(f"ENGINE_SCENE 8 {eid} {len(ents)}\n" + "\n".join(ents) + f"\nCOMPONENTS {len(comps)}\n" + "\n".join(comps) + "\n")
print(out_dir, len(ents), "entities")
