"""Fix F5 (LIMITS.md issues 12 and 17) over the MCP relay of a hidden editor. Run with python -I.

    python -I mcp_warnings.py <bin> <project> <scene file name> <log> undo
    python -I mcp_warnings.py <bin> <project> <scene file name> <log> play <seconds>

undo: 130 entity_create calls (130 undo steps), then log_read: the Message Log's warning lines.
play: play, editor_status every second for <seconds> (the game runs as fast as the editor draws), game_state's issues,
then log_read's warning lines, then stop.
The editor runs with --hidden --mcp and scratch --mcp-dir and --config-dir beside the project; nothing is shown.
"""
import json
import pathlib
import subprocess
import sys
import time

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[3] / "scene-editor" / "tools"))
import measure  # noqa: E402

BIN, PROJECT, SCENE, LOG = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]), sys.argv[3], pathlib.Path(sys.argv[4]).resolve()
MODE = sys.argv[5]
work = PROJECT.parent / (PROJECT.name + "_f5mcp")
(work / "disc").mkdir(parents=True, exist_ok=True)
(work / "cfg").mkdir(parents=True, exist_ok=True)
for f in (work / "disc").glob("*.json"):
    f.unlink()
log = []


def say(*a):
    line = " ".join(str(x) for x in a)
    log.append(line)
    print(line, flush=True)
    LOG.write_text("\n".join(log) + "\n", encoding="utf-8", newline="\n")


t0 = time.perf_counter()
editor = measure.start([str(BIN / "engine_editor.exe"), "--hidden", "--mcp", "--mcp-dir", str(work / "disc"), "--config-dir",
                        str(work / "cfg"), "--project", str(PROJECT), "--scene", str(PROJECT / SCENE)], cwd=str(BIN),
                       stdout=subprocess.DEVNULL, stderr=open(work / "editor.err", "w"))
while not list((work / "disc").glob("*.json")):
    if editor.poll() is not None:
        say("editor ended", editor.returncode)
        sys.exit(1)
    if time.perf_counter() - t0 > 600:
        say("no discovery file in 600 s")
        editor.kill()
        sys.exit(1)
    time.sleep(0.01)
say(f"{SCENE} ({PROJECT.name}), mode {MODE}: editor start to MCP up {1000 * (time.perf_counter() - t0):.0f} ms")
relay = subprocess.Popen([str(BIN / "engine_mcp.exe"), "--discovery-dir", str(work / "disc"), "--project", str(PROJECT),
                          "--call-timeout", "600"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=open(work / "relay.err", "w"), creationflags=measure.NO_WINDOW)
next_id = 1


def rpc(method, params=None):
    global next_id
    msg = {"jsonrpc": "2.0", "method": method, "id": next_id}
    next_id += 1
    if params is not None:
        msg["params"] = params
    relay.stdin.write((json.dumps(msg) + "\n").encode("utf-8"))
    relay.stdin.flush()
    while True:
        line = relay.stdout.readline()
        if not line:
            raise RuntimeError("relay closed")
        reply = json.loads(line)
        if reply.get("id") == msg["id"]:
            return reply


rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "m12-f5", "version": "1"}})
relay.stdin.write((json.dumps({"jsonrpc": "2.0", "method": "notifications/initialized"}) + "\n").encode("utf-8"))
relay.stdin.flush()


def call(tool, arguments=None):
    reply = rpc("tools/call", {"name": tool, "arguments": arguments or {}})
    result = reply.get("result", {})
    text = "".join(c.get("text", "") for c in result.get("content", []) if c.get("type") == "text")
    if not text:
        return {"error": reply.get("error")}
    try:
        return json.loads(text)
    except ValueError:
        return {"text": text}


def warnings():
    cursor, entries, dropped = 0, [], 0
    while True:
        got = call("log_read", {"cursor": cursor, "limit": 500})
        if "entries" not in got:
            say(f"  log_read: {got}")
            return
        dropped += got.get("dropped", 0)
        entries += got["entries"]
        if not got["entries"]:
            break
        cursor = got["cursor"]
    lines = [e["text"] for e in entries if e.get("severity") == "warning"]
    say(f"  log_read: {len(entries)} lines ({dropped} dropped out of the log), {len(lines)} warnings")
    for line in lines:
        say(f"    warning: {line}")


if MODE == "undo":
    for i in range(130):
        r = call("entity_create", {"name": f"Box {i}"})
        if "error" in r or "text" in r:
            say(f"  entity_create {i}: {r}")
    status = call("editor_status")
    say(f"  history after 130 entity_create: applied {status.get('history', {}).get('applied')}")
    warnings()
else:
    seconds = float(sys.argv[6])
    say("  play:", json.dumps(call("play"))[:160])
    start = time.perf_counter()
    while time.perf_counter() - start < seconds:
        status = call("editor_status")
        time.sleep(1)
    status = call("editor_status")
    say(f"  after {time.perf_counter() - start:.1f} s of Play: runtime_ticks {status.get('runtime_ticks')} "
        f"({status.get('runtime_ticks', 0) / 60:.1f} s of game time)")
    state = call("game_state")
    say(f"  game_state issues: {state.get('issues')}")
    warnings()
    say("  stop:", json.dumps(call("stop"))[:160])
relay.stdin.close()
relay.wait(timeout=60)
editor.terminate()
editor.wait(timeout=60)
say(f"peak working set {measure.mib(measure.peak(editor))}")
