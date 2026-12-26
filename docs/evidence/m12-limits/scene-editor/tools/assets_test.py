"""Asset counts and packaging: the headless player's load, Package Project (engine_editor --package, no window) and
the hidden editor's asset tools over MCP, on projects from gen.py assets (and any other project).

    python -I assets_test.py <bin> <log> <project> [<project>...] [--no-mcp]
"""
import json
import pathlib
import shutil
import statistics
import subprocess
import sys
import time

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import measure  # noqa: E402

args = sys.argv[1:]
NO_MCP = "--no-mcp" in args
args = [a for a in args if a != "--no-mcp"]
BIN, LOG = pathlib.Path(args[0]), pathlib.Path(args[1]).resolve()
log = []


def say(*a):
    line = " ".join(str(x) for x in a)
    log.append(line)
    print(line, flush=True)
    LOG.write_text("\n".join(log) + "\n", encoding="utf-8", newline="\n")


def mcp(project):
    work = project.parent / (project.name + "_assets_mcp")
    shutil.rmtree(work, ignore_errors=True)
    (work / "disc").mkdir(parents=True)
    (work / "cfg").mkdir(parents=True)
    t0 = time.perf_counter()
    editor = measure.start([str(BIN / "engine_editor.exe"), "--hidden", "--mcp", "--mcp-dir", str(work / "disc"), "--config-dir",
                            str(work / "cfg"), "--project", str(project)], cwd=str(BIN), stdout=subprocess.DEVNULL,
                           stderr=open(work / "editor.err", "w"))
    while not list((work / "disc").glob("*.json")):
        if editor.poll() is not None or time.perf_counter() - t0 > 600:
            say("  editor ended or no discovery file", editor.poll())
            editor.kill()
            return
        time.sleep(0.01)
    relay = subprocess.Popen([str(BIN / "engine_mcp.exe"), "--discovery-dir", str(work / "disc"), "--project", str(project),
                              "--call-timeout", "600"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                             stderr=subprocess.DEVNULL, creationflags=measure.NO_WINDOW)
    n = [0]

    def call(tool, a):
        n[0] += 1
        msg = {"jsonrpc": "2.0", "id": n[0], "method": "tools/call" if tool else "initialize",
               "params": {"name": tool, "arguments": a} if tool else {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "m12", "version": "1"}}}
        start = time.perf_counter()
        relay.stdin.write((json.dumps(msg) + "\n").encode())
        relay.stdin.flush()
        while True:
            reply = json.loads(relay.stdout.readline())
            if reply.get("id") == msg["id"]:
                break
        res = reply.get("result", {})
        return "".join(c.get("text", "") for c in res.get("content", []) if c.get("type") == "text"), 1000 * (time.perf_counter() - start)

    call(None, {})
    text, ms = call("editor_status", {})
    say(f"  editor: start to MCP up {0:.0f}+ ms; first editor_status after {1000 * (time.perf_counter() - t0):.0f} ms from start")
    times = [call("editor_status", {})[1] for _ in range(5)]
    say(f"  editor_status median {statistics.median(times):.0f} ms")
    first, ms1 = call("assets_list", {"limit": 500})
    total = json.loads(first).get("total", json.loads(first).get("matched", "?")) if first.startswith("{") else "?"
    say(f"  assets_list first page (500): {ms1:.0f} ms; reply {len(first)} bytes; keys {list(json.loads(first).keys()) if first.startswith('{') else first[:100]}; total {total}")
    count = sum(1 for _ in (project / "Assets").rglob("*.material"))
    last, ms2 = call("assets_list", {"cursor": max(count - 500, 0), "limit": 500})
    say(f"  assets_list page at cursor {max(count - 500, 0)}: {ms2:.0f} ms; reply {len(last)} bytes")
    none, ms3 = call("assets_list", {"filter": "zz_no_match"})
    say(f"  assets_list filter with no match: {ms3:.0f} ms")
    over, ms4 = call("assets_list", {"limit": 501})
    say(f"  assets_list limit 501: {over[:100]}")
    say(f"  editor working set {measure.mib(measure.memory(editor.mem_handle)[1])}, peak {measure.mib(measure.peak(editor))}")
    relay.stdin.close()
    relay.wait(timeout=60)
    editor.kill()
    editor.wait()


for project in map(pathlib.Path, args[2:]):
    files = sum(1 for p in (project / "Assets").rglob("*") if p.is_file())
    say(f"== {project.name}: {files} files under Assets, scene {(project / 'district.scene').stat().st_size} bytes")
    r = measure.run([str(BIN / "engine_player.exe"), "--headless", str(project), "--ticks", "1", "--state", str(project / "s1.json"),
                     "--user-dir", str(project / "user")], cwd=str(BIN))
    say(f"  headless 1 tick: {r['wall_ms']:.0f} ms, exit {r['exit']}, peak {measure.mib(r['peak_ws'])}; {r['stderr'].strip()[:200]}")
    pkg = project.parent / (project.name + "_pkg")
    shutil.rmtree(pkg, ignore_errors=True)
    r = measure.run([str(BIN / "engine_editor.exe"), "--package", str(project), str(pkg), "--config-dir", str(project.parent / "cfg_pkg")],
                    cwd=str(BIN))
    out = r["stdout"].strip().splitlines()
    pak = list(pkg.glob("*.pak"))
    say(f"  package: {r['wall_ms']:.0f} ms, exit {r['exit']}{' KILLED ' + r['killed'] if r['killed'] else ''}, peak {measure.mib(r['peak_ws'])}; "
        f"pak {pak[0].stat().st_size if pak else 'none'} bytes; {out[0][:220] if out else ''} | {out[-1][:160] if out else ''} | {r['stderr'].strip()[:300]}")
    if pak:
        r = measure.run([str(BIN / "engine_player.exe"), "--headless", str(pak[0]), "--ticks", "1", "--state", str(project / "s_pak.json"),
                         "--user-dir", str(project / "user")], cwd=str(BIN))
        say(f"  headless 1 tick from the .pak: {r['wall_ms']:.0f} ms, exit {r['exit']}, peak {measure.mib(r['peak_ws'])}; {r['stderr'].strip()[:200]}")
    if not NO_MCP:
        mcp(project)
