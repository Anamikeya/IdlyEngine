"""Milestone 12, slice 1c: round trips of structural edits, undo and redo over MCP on a hidden editor. No window is shown.

    python -I mcp_edits.py <folder of engine_editor.exe and engine_mcp.exe> <district folder> <log>

A call is answered between two frames, so a round trip is what is left of the frame it arrives in plus the call's own
work. What the call before it left for the next frame to do is therefore in the round trip after it. So each edit is timed
twice: `edit` is its own round trip, `after` that of an editor_status sent at once behind it, which pays for the frame the
edit made. An editor_status before each edit lets the frame be an ordinary one.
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

    def timed(name, *steps):
        """Each step is (label, call); a round of them is repeated, so what one makes the next may take back."""
        took = {label: ([], []) for label, _ in steps}
        for i in range(TIMES):
            for label, edit in steps:
                call("editor_status")
                took[label][0].append(edit(i))
                took[label][1].append(call("editor_status")[1])
        for label, (own, after) in took.items():
            say(f"{name + label:34} edit {median(own):26} after {median(after)}")

    rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "m12-slice1c", "version": "1"}})
    rpc("notifications/initialized", {}, notify=True)
    call("editor_status")  # The first waits for the scene's first frames.
    time.sleep(2)
    status = call("editor_status")[0]
    piece = int(status["entities"])
    say(f"{piece} entities; round trips in ms, median (least to most) of {TIMES}")
    idle = [call("editor_status")[1] for _ in range(TIMES)]
    say(f"{'editor_status':34} edit {median(idle)}")
    made = [0]

    def create(i):
        answer, ms = call("entity_create", {"name": f"Made {i}"})
        made[0] = int(answer["id"])
        return ms
    timed("a move: ", ("entity_set", lambda i: call("entity_set", {"id": piece, "position": [float(i), 1.0, 0.0]})[1]),
          ("undo", lambda i: call("undo")[1]), ("redo", lambda i: call("redo")[1]))
    timed("a rename: ", ("entity_set", lambda i: call("entity_set", {"id": piece, "name": f"Renamed {i}"})[1]),
          ("undo", lambda i: call("undo")[1]), ("redo", lambda i: call("redo")[1]))
    timed("one entity: ", ("entity_create", create), ("entity_reparent", lambda i: call("entity_reparent", {"id": made[0], "parent": piece})[1]),
          ("entity_delete", lambda i: call("entity_delete", {"ids": [made[0]]})[1]), ("undo of the delete", lambda i: call("undo")[1]),
          ("redo of the delete", lambda i: call("redo")[1]))
    # As slice 1a's row was taken: undo after undo with nothing between them.
    took = []
    for _ in range(3):
        for i in range(5):
            call("entity_set", {"id": piece, "position": [float(i), 2.0, 0.0]})
        took += [call("undo")[1] for _ in range(5)]
    say(f"{'5 moves undone back to back, 3 times':36} edit {median(took)}")
    relay.stdin.close()
    relay.wait(timeout=30)
finally:
    program.kill()  # The editor this script started.
    program.wait()
say(f"other programs' CPU use after {cpu_use():.0f} %")
LOG.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
