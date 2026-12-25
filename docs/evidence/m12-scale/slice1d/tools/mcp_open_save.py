"""Milestone 12, slice 1d: round trips of scene_open and scene_save over MCP on a hidden editor. No window is shown.

    python -I mcp_open_save.py <folder of engine_editor.exe and engine_mcp.exe> <district folder> <log>

A call is answered between two frames, so a round trip is the call's own work and what is left of the frame it arrives in,
which an editor_status alone shows. The scene is saved to saved.scene in the district's folder, moved a little each time.
"""
import ctypes
import hashlib
import json
import pathlib
import statistics
import subprocess
import sys
import time

BIN, PROJECT, LOG = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve(), pathlib.Path(sys.argv[3]).resolve()
NO_WINDOW = 0x08000000
TIMES = 11
work = PROJECT.parent / (PROJECT.name + "_mcp_edits")
for folder in ("disc", "cfg"):
    (work / folder).mkdir(parents=True, exist_ok=True)
for old in (work / "disc").glob("*.json"):
    old.unlink()
lines = []


def say(text):
    lines.append(text)
    print(text, flush=True)


def cpu_use(seconds=3.0):
    def times():
        idle, kernel, user = (ctypes.c_ulonglong() for _ in range(3))
        ctypes.windll.kernel32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user))
        return idle.value, kernel.value + user.value
    idle, total = times()
    time.sleep(seconds)
    idle_after, total_after = times()
    return 100 * (1 - (idle_after - idle) / max(total_after - total, 1))


say(f"engine_editor.exe {hashlib.sha256((BIN / 'engine_editor.exe').read_bytes()).hexdigest()[:16]}, other programs' CPU use before {cpu_use():.0f} %")
program = subprocess.Popen([str(BIN / "engine_editor.exe"), "--hidden", "--mcp", "--mcp-dir", str(work / "disc"), "--config-dir", str(work / "cfg"), "--project", str(PROJECT),
                            "--scene", str(PROJECT / "district.scene")], cwd=BIN, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=NO_WINDOW)
try:
    began = time.perf_counter()
    while not list((work / "disc").glob("*.json")):
        if program.poll() is not None or time.perf_counter() - began > 120:
            raise SystemExit("the editor did not open its pipe")
        time.sleep(0.01)
    relay = subprocess.Popen([str(BIN / "engine_mcp.exe"), "--discovery-dir", str(work / "disc"), "--project", str(PROJECT), "--call-timeout", "120"], stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, creationflags=NO_WINDOW, text=True, encoding="utf-8")
    count = 0

    def rpc(method, params, notify=False):
        global count
        message = {"jsonrpc": "2.0", "method": method, "params": params}
        if not notify:
            count += 1
            message["id"] = count
        start = time.perf_counter()
        relay.stdin.write(json.dumps(message) + "\n")
        relay.stdin.flush()
        while not notify:
            line = relay.stdout.readline()
            if not line:
                raise SystemExit("the relay closed")
            reply = json.loads(line)
            if reply.get("id") == message["id"]:
                return reply, 1000 * (time.perf_counter() - start)

    def call(tool, arguments=None):
        reply, ms = rpc("tools/call", {"name": tool, "arguments": arguments or {}})
        result = reply.get("result", {})
        text = "".join(c.get("text", "") for c in result.get("content", []))
        if "error" in reply or result.get("isError"):
            raise SystemExit(f"{tool}: {reply}")
        return json.loads(text), ms

    def median(values):
        return f"{statistics.median(values):6.1f} ({min(values):.1f} to {max(values):.1f})"

    rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "m12-slice1d", "version": "1"}})
    rpc("notifications/initialized", {}, notify=True)
    call("editor_status")  # The first waits for the scene's first frames.
    time.sleep(2)
    status = call("editor_status")[0]
    piece = int(status["entities"])
    say(f"{piece} entities; round trips in ms, median (least to most) of {TIMES}")
    idle = [call("editor_status")[1] for _ in range(TIMES)]
    say(f"{'editor_status':34} {median(idle)}")
    opened, saved = [], []
    for i in range(TIMES):
        call("editor_status")
        opened.append(call("scene_open", {"scene": "district.scene", "confirm": True})[1])
        call("editor_status")
        call("entity_set", {"id": piece, "position": [float(i), 1.0, 0.0]})
        call("editor_status")
        saved.append(call("scene_save", {"scene": "saved.scene", "confirm": True})[1])
    say(f"{'scene_open':34} {median(opened)}")
    say(f"{'scene_save':34} {median(saved)}")
    size = (PROJECT / "saved.scene").stat().st_size
    say(f"district.scene {(PROJECT / 'district.scene').stat().st_size} bytes, as saved {size}")
    relay.stdin.close()
    relay.wait(timeout=30)
finally:
    program.kill()  # The editor this script started.
    program.wait()
say(f"other programs' CPU use after {cpu_use():.0f} %")
LOG.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
