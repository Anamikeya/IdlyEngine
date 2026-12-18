"""Drives a hidden editor (engine_editor --hidden --mcp) through the MCP relay to time edits and probe MCP limits.

    python -I mcp_limits.py <bin> <project> <scene file name> <log> [--depth] [--quick]

--depth adds the undo-depth test (130 edits, then undo until refused). --quick skips the repeated timings (used for
the save-and-reopen check). The editor runs with --hidden and a scratch --config-dir; the relay with --discovery-dir
in a scratch folder. Peak working sets are read from the editor's process. Everything goes to <log>.
"""
import json
import pathlib
import statistics
import subprocess
import sys
import time

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import measure  # noqa: E402

BIN, PROJECT, SCENE, LOG = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]), sys.argv[3], pathlib.Path(sys.argv[4]).resolve()
DEPTH, QUICK = "--depth" in sys.argv, "--quick" in sys.argv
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
    LOG.write_text("\n".join(log) + "\n", encoding="utf-8", newline="\n")


t0 = time.perf_counter()
editor = measure.start([str(BIN / "engine_editor.exe"), "--hidden", "--mcp", "--mcp-dir", str(work / "disc"), "--config-dir",
                        str(work / "cfg"), "--project", str(PROJECT), "--scene", str(PROJECT / SCENE)], cwd=str(BIN),
                       stdout=subprocess.DEVNULL, stderr=open(work / "editor.err", "w"))


def ws():
    return measure.mib(measure.memory(editor.mem_handle)[1])


while not list((work / "disc").glob("*.json")):
    if editor.poll() is not None:
        say("editor ended", editor.returncode)
        sys.exit(1)
    if time.perf_counter() - t0 > 600:
        say("no discovery file in 600 s")
        editor.kill()
        sys.exit(1)
    time.sleep(0.01)
say(f"editor start to MCP up: {1000 * (time.perf_counter() - t0):.0f} ms; working set {ws()}, peak {measure.mib(measure.peak(editor))}")


class Relay:
    def __init__(self, timeout_s):
        self.p = subprocess.Popen([str(BIN / "engine_mcp.exe"), "--discovery-dir", str(work / "disc"), "--project", str(PROJECT),
                                   "--call-timeout", str(timeout_s)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=open(work / f"relay_{timeout_s}.err", "w"), creationflags=measure.NO_WINDOW)
        self.next = 1
        self.rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "m12-limits", "version": "1"}})
        self.send({"jsonrpc": "2.0", "method": "notifications/initialized"})

    def send(self, msg):
        self.p.stdin.write((json.dumps(msg) + "\n").encode("utf-8"))
        self.p.stdin.flush()

    def read(self):
        line = self.p.stdout.readline()
        if not line:
            raise RuntimeError("relay closed")
        return json.loads(line)

    def rpc(self, method, params=None, raw=None):
        msg = {"jsonrpc": "2.0", "method": method, "id": self.next}
        self.next += 1
        if params is not None:
            msg["params"] = params
        start = time.perf_counter()
        if raw is not None:
            self.p.stdin.write(raw)
            self.p.stdin.flush()
        else:
            self.send(msg)
        while True:
            reply = self.read()
            if raw is not None or reply.get("id") == msg["id"]:
                return reply, 1000 * (time.perf_counter() - start)

    def call(self, tool, args):
        reply, ms = self.rpc("tools/call", {"name": tool, "arguments": args})
        result = reply.get("result", {})
        text = "".join(c.get("text", "") for c in result.get("content", []) if c.get("type") == "text")
        err = bool(result.get("isError")) or "error" in reply
        if "error" in reply:
            text = text or json.dumps(reply["error"])
        return text, ms, err

    def close(self):
        self.p.stdin.close()
        self.p.wait(timeout=60)


relay = Relay(600)


def series(name, tool, args_of, n):
    times, text, errs = [], "", 0
    for i in range(n):
        text, ms, err = relay.call(tool, args_of(i))
        times.append(ms)
        errs += err
    say(f"{name}: n={n} median {statistics.median(times):.1f} ms, min {min(times):.1f}, max {max(times):.1f}"
        f"{f', {errs} errors: ' + text[:200] if errs else ''}  all " + ",".join(f"{t:.0f}" for t in times))
    return text


def once(name, tool, args):
    text, ms, err = relay.call(tool, args)
    say(f"{name}: {ms:.1f} ms, {'ERROR' if err else 'ok'}: {text[:300]}")
    return text, ms, err


status = json.loads(series("editor_status", "editor_status", lambda i: {}, 3 if QUICK else 10))
count = int(status.get("entities", 0))
say(f"  entities {count}; history {json.dumps(status.get('history'))[:200]}; working set {ws()}")
last_id = count  # the generated scenes number entities 1..count
if not QUICK:
    series("scene_entities first page (200)", "scene_entities", lambda i: {}, 3)
    series(f"scene_entities last page (cursor {max(count - 200, 0)})", "scene_entities", lambda i: {"cursor": max(count - 200, 0)}, 3)
    series("scene_entities filter with no match (scans all)", "scene_entities", lambda i: {"filter": "zz_no_match"}, 3)
    series("scene_entities component camera (scans all)", "scene_entities", lambda i: {"component": "camera"}, 3)
    once("scene_entities limit 201 (schema maximum is 200)", "scene_entities", {"limit": 201})
    series(f"entity_set position of entity {last_id}", "entity_set", lambda i: {"id": last_id, "position": [float(i % 5), 1.0, 0.0]}, 10)
    series("undo", "undo", lambda i: {}, 5)
    series("redo", "redo", lambda i: {}, 3)
    series("select all entities (one call)", "select", lambda i: {"ids": list(range(1, count + 1))}, 2)
    once("select none", "select", {"ids": []})
    # Transaction size: 256 deletes in one step are taken, 257 refused (CommandBus::max_transaction).
    ids256 = list(range(count - 255, count + 1))
    once("entity_delete 257 root entities in one call", "entity_delete", {"ids": list(range(count - 256, count + 1))})
    once("entity_delete 256 root entities in one call", "entity_delete", {"ids": ids256})
    once("undo the 256 deletes", "undo", {})
    text, _, err = once("entity_create one entity", "entity_create", {"name": "probe", "position": [0, 1, 0]})
    if not err:
        once("undo the create", "undo", {})
    say(f"  working set {ws()}, peak {measure.mib(measure.peak(editor))}")
    # Message size: the relay refuses a line over 16 MiB; a 15 MiB name reaches the editor, which refuses the name.
    big = {"jsonrpc": "2.0", "id": 999001, "method": "tools/call", "params": {"name": "entity_set", "arguments": {"id": 1, "name": "x" * (17 << 20)}}}
    reply, ms = relay.rpc("tools/call", raw=(json.dumps(big) + "\n").encode())
    say(f"17 MiB message: {ms:.0f} ms, reply {json.dumps(reply)[:300]}")
    big["params"]["arguments"]["name"] = "x" * (15 << 20)
    big["id"] = relay.next
    relay.next += 1
    reply, ms = relay.rpc("tools/call", raw=(json.dumps(big) + "\n").encode())
    say(f"15 MiB message: {ms:.0f} ms, reply {json.dumps(reply)[:300]}")
    once("editor_status after the big messages", "editor_status", {})
    say(f"  working set {ws()}, peak {measure.mib(measure.peak(editor))}")
if DEPTH:
    for i in range(130):
        relay.call("entity_set", {"id": last_id, "position": [float(i), 2.0, 0.0]})
    st = json.loads(relay.call("editor_status", {})[0])
    say(f"after 130 entity_set calls: history {json.dumps(st.get('history'))[:160]}; working set {ws()}")
    undone = 0
    while undone < 140:
        text, ms, err = relay.call("undo", {})
        if err:
            say(f"undo #{undone + 1} refused: {text[:120]}")
            break
        undone += 1
    say(f"undo steps available after 130 edits: {undone}")
saved = "limits_saved.scene"
series(f"scene_save to {saved}", "scene_save", lambda i: {"scene": saved, "confirm": True}, 1 if QUICK else 2)
say(f"  saved bytes {(PROJECT / saved).stat().st_size if (PROJECT / saved).exists() else 'none'}; source bytes {(PROJECT / SCENE).stat().st_size}")
series(f"scene_open {saved}", "scene_open", lambda i: {"scene": saved, "confirm": True}, 1 if QUICK else 2)
st = json.loads(relay.call("editor_status", {})[0])
say(f"  after open: entities {st.get('entities')}, scene {st.get('scene')}; working set {ws()}, peak {measure.mib(measure.peak(editor))}")
relay.close()
if not QUICK:
    # The call timeout: a relay that waits 1 s; a save takes longer on a big scene.
    r1 = Relay(1)
    relay = r1
    once("scene_save through a relay with --call-timeout 1", "scene_save", {"scene": saved, "confirm": True})
    text, ms, err = relay.call("editor_status", {})
    ok = text.strip().startswith("{")
    say(f"editor_status after the timeout: {ms:.0f} ms, {'ERROR' if err else 'ok'}, the answer is a status: {ok}: {text[:160]}")
    r1.close()
say(f"editor peak working set {measure.mib(measure.peak(editor))}")
editor.kill()
editor.wait()
