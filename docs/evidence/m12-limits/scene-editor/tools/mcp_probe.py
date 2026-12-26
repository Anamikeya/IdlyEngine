"""Opens a scene in a hidden editor with MCP on and makes the given tool calls, printing each answer.

    python -I mcp_probe.py <bin> <project> <scene file name> <log> '<json list of [tool, arguments]>'
"""
import json
import pathlib
import shutil
import subprocess
import sys
import time

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import measure  # noqa: E402

BIN, PROJECT, SCENE, LOG = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]), sys.argv[3], pathlib.Path(sys.argv[4]).resolve()
CALLS = json.loads(sys.argv[5])
work = PROJECT.parent / (PROJECT.name + "_probe")
shutil.rmtree(work, ignore_errors=True)
(work / "disc").mkdir(parents=True)
(work / "cfg").mkdir(parents=True)
editor = measure.start([str(BIN / "engine_editor.exe"), "--hidden", "--mcp", "--mcp-dir", str(work / "disc"), "--config-dir", str(work / "cfg"),
                        "--project", str(PROJECT), "--scene", str(PROJECT / SCENE)], cwd=str(BIN), stdout=subprocess.DEVNULL,
                       stderr=open(work / "editor.err", "w"))
t0 = time.perf_counter()
while not list((work / "disc").glob("*.json")):
    if editor.poll() is not None or time.perf_counter() - t0 > 300:
        print("editor ended or no discovery file", editor.poll())
        sys.exit(1)
    time.sleep(0.01)
relay = subprocess.Popen([str(BIN / "engine_mcp.exe"), "--discovery-dir", str(work / "disc"), "--project", str(PROJECT), "--call-timeout", "120"],
                         stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, creationflags=measure.NO_WINDOW)
lines = [f"{SCENE}:"]
for n, (tool, args) in enumerate([[None, {}]] + CALLS):
    msg = {"jsonrpc": "2.0", "id": n + 1, "method": "tools/call" if tool else "initialize",
           "params": {"name": tool, "arguments": args} if tool else {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "m12", "version": "1"}}}
    start = time.perf_counter()
    relay.stdin.write((json.dumps(msg) + "\n").encode())
    relay.stdin.flush()
    while True:
        reply = json.loads(relay.stdout.readline())
        if reply.get("id") == msg["id"]:
            break
    ms = 1000 * (time.perf_counter() - start)
    if tool:
        res = reply.get("result", {})
        text = "".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text") or json.dumps(reply.get("error"))
        shown = {k: (v if len(str(v)) < 80 else str(v)[:60] + f"...({len(str(v))} chars)") for k, v in args.items()}
        lines.append(f"  {ms:.1f} ms {tool} {json.dumps(shown)} -> {'ERROR ' if res.get('isError') or 'error' in reply else ''}{text[:240]}")
        print(lines[-1], flush=True)
relay.stdin.close()
relay.wait(timeout=60)
editor.kill()
editor.wait()
with LOG.open("a", encoding="utf-8", newline="\n") as f:
    f.write("\n".join(lines) + "\n")
