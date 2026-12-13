# Stage A: read, extend (platform, ramp, door + script) through the relay. Logs every call to a transcript.
import base64, json, math, sys
base = sys.argv[1]; sys.path.insert(0, base)
from mcpc import Client
log = open(base + "/m10e2e/run/transcript_build.jsonl", "a", encoding="utf-8")
c = Client(base + "/m10e2e/run/project", base + "/m10e2e/run/disc")
def call(name, args=None, quiet=False):
    ok, out, raw = c.call(name, args)
    shown = out
    log.write(json.dumps({"call": name, "arguments": args or {}, "ok": ok, "result": shown if not quiet else "(%d chars)" % len(json.dumps(shown))}) + "\n"); log.flush()
    print(name, ok, json.dumps(out)[:400])
    if not ok: raise SystemExit("FAILED " + name)
    return out
tl = c.rpc("tools/list", {})["result"]["tools"]
log.write(json.dumps({"call": "tools/list", "result": [t["name"] for t in tl]}) + "\n")
print("tools", len(tl))
call("editor_status")
call("scene_entities", quiet=True)
for n in ("Player", "Slope 30 down", "Corridor Left", "Goal", "Ledge 2 m"):
    call("entity_get", {"name": n}, quiet=True)
call("script_read", {"asset": "Scripts/Goal.lua"}, quiet=True)

def box(scale, material, rot=(0, 0, 0, 1), body=None):
    t = "COMPONENT Transform\nrotation rotation %g %g %g %g\nscale vector %g %g %g\n" % (*rot, *scale)
    m = "COMPONENT Mesh Renderer\nmaterial asset %s\n" % material
    col = "COMPONENT Collider\nshape choice 1\nfriction number 0.8\n"
    out = [t, m]
    if body: out.append("COMPONENT Rigid Body\nkind choice %d\n" % body)
    return out + [col]
plat = call("entity_create", {"name": "Platform 1 m", "position": [-6, 0.5, -53], "mesh": "cube",
                              "components": box((3, 1, 3), "291630200446265652 materials/climbable.material")})
a = math.radians(27)
q = (math.sin(a / 2), 0, 0, math.cos(a / 2))
ramp = call("entity_create", {"name": "Ramp 27", "position": [-6, 0.322, -50.61], "mesh": "cube",
                              "components": box((3, 0.4, 2.4), "291630200446265652 materials/climbable.material", q)})
door_text = open(base + "/Door.lua", encoding="utf-8").read()
call("script_check", {"asset": "Scripts/Door.lua", "text": door_text})
call("script_write", {"asset": "Scripts/Door.lua", "text": door_text})
call("asset_info", {"asset": "Scripts/Door.lua"})
door = call("entity_create", {"name": "Door", "position": [0, 1.3, -29.75], "mesh": "cube",
                              "components": box((1.8, 2.6, 0.2), "6275397663790526230 materials/wall.material", body=1)})
door_id = door["id"] if isinstance(door, dict) and "id" in door else None
call("asset_assign", {"entity": door_id, "asset": "Scripts/Door.lua"})
call("entity_get", {"id": door_id})
call("editor_status")
