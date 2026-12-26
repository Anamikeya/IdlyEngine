# Writes <out>/proj_<n>/ with Game.project and Scenes/main.scene: n static box colliders (no body record, no mesh)
# on the 300 m street grid of box3d_bench.cpp, a floor and a camera. Usage: python -I gen_static_scene.py <out> <n> [mesh]
import math, os, sys
out, n = sys.argv[1], int(sys.argv[2])
with_mesh = len(sys.argv) > 3 and sys.argv[3] == "mesh"
no_coll = len(sys.argv) > 3 and sys.argv[3] == "nocoll"
rng = [777]
def rnd():
    r = rng[0]
    r ^= (r << 13) & 0xffffffff; r ^= r >> 17; r ^= (r << 5) & 0xffffffff
    rng[0] = r
    return (r >> 8) / float(1 << 24)
root = os.path.join(out, "proj_%d%s" % (n, "_mesh" if with_mesh else ("_nocoll" if no_coll else "")))
os.makedirs(os.path.join(root, "Scenes"), exist_ok=True)
with open(os.path.join(root, "Game.project"), "w", newline="\n") as f:
    f.write('ENGINE_PROJECT 1\nname "Bench"\nstart_scene "Scenes/main.scene"\n')
ents, comps = [], []
M = "18446744073709551615"
ents.append('ENTITY 1 0 "Floor" 0 -0.5 0 0 0 0 1 320 1 320')
comps.append("COLLIDER 1 box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.8 0 0 0 %s %s" % (M, M))
ents.append('ENTITY 2 0 "Camera" 0 3 10 0 0 0 1 1 1 1')
comps.append("CAMERA 2 60 0.05 300 1")
for i in range(n):
    block = i % 36
    bx = -150.0 + 5.0 + (block % 6) * 50.0; bz = -150.0 + 5.0 + (block // 6) * 50.0
    hx = 0.5 + rnd() * 3.5; hz = 0.5 + rnd() * 3.5; hy = 1.5 + rnd() * 12.0
    x = bx + hx + rnd() * (40.0 - 2 * hx); z = bz + hz + rnd() * (40.0 - 2 * hz)
    yaw = rnd() * 3.14159 if rnd() < 0.3 else 0.0
    eid = 3 + i
    ents.append('ENTITY %d 0 "Piece%d" %r %r %r 0 %r 0 %r %r %r %r' % (eid, i, x, hy, z, math.sin(yaw / 2), math.cos(yaw / 2), 2 * hx, 2 * hy, 2 * hz))
    if with_mesh:
        comps.append("MESH %d cube 0.6 0.6 0.6 0.8 0 - - - 1 1" % eid)
    if not no_coll: comps.append("COLLIDER %d box 0 0 0 0 0 0 1 0.5 0.5 0.5 0.5 0.5 1000 0.8 0 0 0 %s %s" % (eid, M, M))
with open(os.path.join(root, "Scenes", "main.scene"), "w", newline="\n") as f:
    f.write("ENGINE_SCENE 8 %d %d\n" % (3 + n, len(ents)))
    f.write("\n".join(ents) + "\n")
    f.write("COMPONENTS %d\n" % len(comps))
    f.write("\n".join(comps) + "\n")
print(root)
