# Stage C: check the undo labels, undo every MCP step, compare with the start.
import json, sys
base = sys.argv[1]; run = base + "/m10e2e/run"; sys.path.insert(0, base)
from mcpc import Client
log = open(run + "/transcript_verify.jsonl", "a", encoding="utf-8")
c = Client(run + "/project", run + "/disc")
def call(name, args=None, quiet=False):
    ok, out, raw = c.call(name, args)
    log.write(json.dumps({"call": name, "arguments": args or {}, "ok": ok, "result": out if not quiet else "(entity text)"}) + "\n"); log.flush()
    if not quiet: print(name, json.dumps(args or {}), ok, json.dumps(out)[:600])
    if not ok: raise SystemExit("FAILED " + name)
    return out
st = call("editor_status")
latest = st["history"]["latest"]
applied = st["history"]["applied"]
mcp = [l for l in latest[:applied] if l.startswith("MCP: ")]
print("MCP steps:", mcp, "applied", st["history"]["applied"])
if mcp: open(run + "/undo_labels.txt", "w").write("\n".join(latest) + "\n")
undone = []
for _ in mcp:
    u = call("undo")
    undone.append(u["undone"])
assert undone == list(reversed(mcp)), undone
st2 = call("editor_status")
assert st2["history"]["applied"] == 2 and st2["history"]["latest"][:2] == ["Create Cube", "Load Scene"], st2["history"]
if not mcp: undone = ["(done in the first pass: MCP: Assign Door.lua to Door, MCP: Create Door, MCP: Create Ramp 27, MCP: Create Platform 1 m)"]
ents = call("scene_entities")
dump = [call("entity_get", {"id": e["id"]}, quiet=True) for e in ents["entities"]]
start = json.load(open(run + "/baseline_entities.json"))
strip = lambda d: [{k: v for k, v in e.items() if k != "selected"} for e in d]
same = strip(dump) == strip(start)
print("entities after undo-all equal the start:", same, len(dump), len(start))
call("scene_save", {"scene": "Scenes/after_undo.scene"})
call("editor_status")
json.dump({"mcp_steps": mcp, "undone_in_order": undone, "entities_equal_start": same, "count": len(dump)}, open(run + "/undo_result.json", "w"), indent=1)
c.close()
