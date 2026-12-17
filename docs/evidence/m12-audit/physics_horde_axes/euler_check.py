# Checks that glm::qua(vec3 euler) (type_quat.inl:207-216) equals qz*qy*qx (Hamilton, column vectors):
# rotate about X first, then Y, then Z (fixed axes), i.e. R = Rz*Ry*Rx -- Houdini's default "Rx Ry Rz" rotate order.
import math
def mul(a, b):  # (x, y, z, w)
    ax, ay, az, aw = a; bx, by, bz, bw = b
    return (aw*bx + ax*bw + ay*bz - az*by, aw*by - ax*bz + ay*bw + az*bx, aw*bz + ax*by - ay*bx + az*bw, aw*bw - ax*bx - ay*by - az*bz)
def axis(ax, ang):
    s, c = math.sin(ang/2), math.cos(ang/2)
    return tuple([s if i == ax else 0.0 for i in range(3)] + [c])
def glm_euler(e):
    c = [math.cos(v/2) for v in e]; s = [math.sin(v/2) for v in e]
    w = c[0]*c[1]*c[2] + s[0]*s[1]*s[2]
    x = s[0]*c[1]*c[2] - c[0]*s[1]*s[2]
    y = c[0]*s[1]*c[2] + s[0]*c[1]*s[2]
    z = c[0]*c[1]*s[2] - s[0]*s[1]*c[2]
    return (x, y, z, w)
e = (math.radians(30), math.radians(-50), math.radians(70))
g = glm_euler(e)
zyx = mul(mul(axis(2, e[2]), axis(1, e[1])), axis(0, e[0]))
xyz = mul(mul(axis(0, e[0]), axis(1, e[1])), axis(2, e[2]))
print("glm      ", [round(v, 6) for v in g])
print("qz*qy*qx ", [round(v, 6) for v in zyx], "match" if all(abs(a-b) < 1e-9 for a, b in zip(g, zyx)) else "NO")
print("qx*qy*qz ", [round(v, 6) for v in xyz], "match" if all(abs(a-b) < 1e-9 for a, b in zip(g, xyz)) else "NO")
