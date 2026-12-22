"""Times Play and Stop of a hidden editor over the MCP relay (fix F4, LIMITS.md issue 5). Run with python -I.

    python -I mcp_play.py <bin> <project> <scene file name> <log>

The same calls as scene-editor/mcp_play_*.txt: editor_status, play, two editor_status (the first waits for the first
Play frame), two game_state, editor_status, stop, two editor_status (the first waits for the first editing frame).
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
work = PROJECT.parent / (PROJECT.name + "_f4mcp")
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
say(f"{SCENE} ({PROJECT.name}): editor start to MCP up {1000 * (time.perf_counter() - t0):.0f} ms")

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
    start = time.perf_counter()
    relay.stdin.write((json.dumps(msg) + "\n").encode("utf-8"))
    relay.stdin.flush()
    while True:
        line = relay.stdout.readline()
        if not line:
            raise RuntimeError("relay closed")
        reply = json.loads(line)
        if reply.get("id") == msg["id"]:
            return reply, 1000 * (time.perf_counter() - start)


rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "m12-f4", "version": "1"}})
relay.stdin.write((json.dumps({"jsonrpc": "2.0", "method": "notifications/initialized"}) + "\n").encode("utf-8"))
relay.stdin.flush()


def call(tool):
    reply, ms = rpc("tools/call", {"name": tool, "arguments": {}})
    result = reply.get("result", {})
    text = "".join(c.get("text", "") for c in result.get("content", []) if c.get("type") == "text") or json.dumps(reply.get("error"))
    say(f"  {ms:9.1f} ms {tool} -> {text[:140]}")


for tool in ["editor_status", "play", "editor_status", "editor_status", "game_state", "game_state", "editor_status", "stop",
             "editor_status", "editor_status"]:
    call(tool)
relay.stdin.close()
relay.wait(timeout=60)
editor.terminate()
editor.wait(timeout=60)
say(f"peak working set {measure.mib(measure.peak(editor))}")
