"""Times MCP calls on a hidden editor (--hidden --mcp): read latency, one edit step, save, open. Scratch tool for the M12 audit."""
import json, os, statistics, subprocess, sys, time, pathlib

BIN = pathlib.Path(sys.argv[1])
PROJECT = pathlib.Path(sys.argv[2])
OUT = pathlib.Path(sys.argv[3])
NO_WINDOW = 0x08000000
work = PROJECT.parent / (PROJECT.name + "_mcp")
(work / "disc").mkdir(parents=True, exist_ok=True)
(work / "cfg").mkdir(parents=True, exist_ok=True)
for f in (work / "disc").glob("*.json"):
    f.unlink()
log = []
def say(*a):
    line = " ".join(str(x) for x in a)
    log.append(line)
    print(line, flush=True)

t0 = time.perf_counter()
editor = subprocess.Popen([str(BIN / "engine_editor.exe"), "--hidden", "--mcp", "--mcp-dir", str(work / "disc"), "--config-dir", str(work / "cfg"),
                           "--project", str(PROJECT), "--scene", str(PROJECT / "district.scene")],
                          cwd=str(BIN), stdout=subprocess.DEVNULL, stderr=open(work / "editor.err", "w"), creationflags=NO_WINDOW)
while not list((work / "disc").glob("*.json")):
    if editor.poll() is not None:
        say("editor ended", editor.returncode); sys.exit(1)
    if time.perf_counter() - t0 > 300:
        say("no discovery file"); editor.kill(); sys.exit(1)
    time.sleep(0.01)
say(f"discovery file after {1000 * (time.perf_counter() - t0):.0f} ms (editor start + scene load + MCP on)")
relay = subprocess.Popen([str(BIN / "engine_mcp.exe"), "--discovery-dir", str(work / "disc"), "--project", str(PROJECT), "--call-timeout", "300"],
                         stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=open(work / "relay.err", "w"), creationflags=NO_WINDOW, text=True, encoding="utf-8")
next_id = [1]
def rpc(method, params=None, notify=False):
    msg = {"jsonrpc": "2.0", "method": method}
    if params is not None: msg["params"] = params
    if not notify:
        msg["id"] = next_id[0]; next_id[0] += 1
    start = time.perf_counter()
    relay.stdin.write(json.dumps(msg) + "\n"); relay.stdin.flush()
    if notify: return None, 0
    while True:
        line = relay.stdout.readline()
        if not line: raise RuntimeError("relay closed")
        reply = json.loads(line)
        if reply.get("id") == msg["id"]:
            return reply, 1000 * (time.perf_counter() - start)
def call(tool, args):
    reply, ms = rpc("tools/call", {"name": tool, "arguments": args})
    result = reply.get("result", {})
    text = "".join(c.get("text", "") for c in result.get("content", []) if c.get("type") == "text")
    if result.get("isError") or "error" in reply:
        say(f"  {tool} ERROR: {text[:300]} {reply.get('error')}")
    return text, ms
rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "m12-audit", "version": "1"}})
rpc("notifications/initialized", notify=True)
def series(name, tool, args_of, n):
    times = []
    text = ""
    for i in range(n):
        text, ms = call(tool, args_of(i))
        times.append(ms)
    say(f"{name}: n={n} median {statistics.median(times):.1f} ms, min {min(times):.1f}, max {max(times):.1f}  all " + ",".join(f"{t:.1f}" for t in times))
    return text
status = series("editor_status (read, waits for the next frame)", "editor_status", lambda i: {}, 15)
say("  status: " + status[:400])
series("scene_entities first page (200)", "scene_entities", lambda i: {}, 5)
series("scene_entities filter 'building_000' (scans all)", "scene_entities", lambda i: {"filter": "building_000"}, 5)
# A piece near the end of the scene: the last entity id.
last = int(json.loads(status).get("entities", 0)) if status.strip().startswith("{") else 0
target = last if last else 8
series(f"entity_set position of entity {target} (one undo step)", "entity_set", lambda i: {"id": target, "position": [float(i % 5), 1.0, 0.0]}, 15)
series("undo", "undo", lambda i: {}, 5)
series("scene_save to district_saved.scene", "scene_save", lambda i: {"scene": "district_saved.scene", "confirm": True}, 3)
series("scene_save to its own file", "scene_save", lambda i: {}, 3)
series("scene_open district_saved.scene", "scene_open", lambda i: {"scene": "district_saved.scene", "confirm": True}, 3)
status = series("editor_status after open", "editor_status", lambda i: {}, 10)
relay.stdin.close()
relay.wait(timeout=30)
editor.kill()
editor.wait()
say("saved file bytes", (PROJECT / "district_saved.scene").stat().st_size, "generated file bytes", (PROJECT / "district.scene").stat().st_size)
OUT.write_text("\n".join(log) + "\n", encoding="utf-8", newline="\n")
