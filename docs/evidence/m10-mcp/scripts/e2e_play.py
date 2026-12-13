# Stage B: play to the goal with game_input, steering by game_state; capture; stop; save.
import base64, json, sys
base = sys.argv[1]; run = base + "/m10e2e/run"; sys.path.insert(0, base)
from mcpc import Client
log = open(run + "/transcript_play.jsonl", "a", encoding="utf-8")
c = Client(run + "/project", run + "/disc")
def call(name, args=None, keep=True):
    ok, out, raw = c.call(name, args)
    rec = {"call": name, "arguments": args or {}, "ok": ok}
    if name == "viewport_capture":
        imgs = [x for x in raw["content"] if x.get("type") == "image"]
        rec["result"] = [x.get("text") for x in raw["content"] if x.get("type") == "text"] + ["<image %s, %d bytes base64>" % (imgs[0]["mimeType"], len(imgs[0]["data"]))] if imgs else out
        if imgs: open(run + "/capture.png", "wb").write(base64.b64decode(imgs[0]["data"]))
    else:
        rec["result"] = out
    log.write(json.dumps(rec) + "\n"); log.flush()
    shown = rec["result"]
    if name == "game_state" and isinstance(out, dict) and "entities" in out:
        ents = {e["name"]: e["world"] for e in out["entities"] if e["name"] in ("Player", "Door")}
        shown = {"tick": out["tick"], "phase": out["game"]["phase"], "last_event": out["game"]["last_event"], "grounded": out["game"]["grounded"], **ents}
    print(name, json.dumps(args or {})[:120], ok, json.dumps(shown)[:700])
    if not ok: raise SystemExit("FAILED " + name)
    return out
mode = sys.argv[2]
if mode == "probe":
    call("play"); call("pause"); call("game_state")
elif mode == "go":
    def summary():
        st = call("game_state")
        return st
    plan = [({"hold": ["MoveForward"], "ticks": 29}),
            ({"hold": ["MoveForward"], "press": ["Jump"], "ticks": 1}),
            ({"hold": ["MoveForward"], "ticks": 120}),
            ({"hold": ["MoveForward"], "ticks": 120}),
            ({"hold": ["MoveForward"], "ticks": 109}),
            ({"hold": ["MoveForward", "Sprint"], "ticks": 51}),
            ({"hold": ["MoveForward"], "ticks": 84}),
            ({"hold": ["MoveForward"], "ticks": 85}),
            ({"hold": ["MoveForward"], "press": ["Roll"], "ticks": 1}),
            ({"hold": ["MoveForward"], "ticks": 29}),
            ({"axes": {"move_y": 0.4}, "ticks": 31}),
            ({"hold": ["MoveForward"], "ticks": 140})]
    for args in plan:
        call("game_input", args)
        summary()
elif mode == "finish":
    for k in range(int(sys.argv[3]) if len(sys.argv) > 3 else 1):
        call("game_input", {"ticks": 60}); call("game_state")
elif mode == "input":
    call("game_input", json.loads(sys.argv[3])); call("game_state")
elif mode == "capture":
    call("viewport_capture", {"width": 960})
elif mode == "editor_capture":
    call("stop"); call("camera_focus", {"ids": [31, 32, 33]}); call("viewport_capture", {"width": 960})
elif mode == "save":
    call("scene_save"); call("editor_status")
elif mode == "close":
    call("stop"); call("scene_save"); call("editor_status")
c.close()
