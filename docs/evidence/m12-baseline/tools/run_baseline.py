"""Milestone 12, slice 0: the baseline of large scenes, on this PC, with nothing else running.

    python -I run_baseline.py <build>/bin <scratch folder> <what>...

What: generate (the districts, into the scratch folder), player (hidden 1920x1080 perf runs), editor (hidden Play and
editing runs), headless (wall time a tick), mcp (round trips on the hidden editor), live_drag (the test that prints a
drag step's cost, three times), arena (what Filament said of its arenas in the player and editor runs of this scratch
folder), picture (the tour at tick 1800). "all" is every one, in that order. Raw logs go beside this folder. No
window is shown: the editor runs with --hidden, the player with --hidden or --headless. Before each timed run the CPU's
use by everything else is read for a second and written down; over 15 % the script waits up to a minute for it to fall.
"""
import collections
import ctypes
import hashlib
import json
import os
import pathlib
import re
import statistics
import subprocess
import sys
import time

BIN, SCRATCH = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()
# Later slices measure the same things into their own folder: M12_EVIDENCE names it; the baseline's files then stay.
HERE = pathlib.Path(os.environ.get("M12_EVIDENCE", pathlib.Path(__file__).resolve().parents[1])).resolve()
GENERATOR = pathlib.Path(__file__).resolve().parents[4] / "tools" / "district" / "generate_district.py"
SIZES = (1000, 5000, 10000, 20000)
NO_WINDOW = 0x08000000
DISTRICTS = {f"cubes_{n}": ["--pieces", n] for n in SIZES}
DISTRICTS |= {f"cubes_{n}_tour": ["--pieces", n, "--tour"] for n in SIZES}
DISTRICTS |= {"models_20000": ["--pieces", 20000, "--models", "Models"],
              "models_20000_tour": ["--pieces", 20000, "--models", "Models", "--tour"],
              "models_20000_tour_horde": ["--pieces", 20000, "--models", "Models", "--tour", "--horde", 500]}


def cpu_use(seconds=1.0):
    def times():
        idle, kernel, user = (ctypes.c_ulonglong() for _ in range(3))
        ctypes.windll.kernel32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user))
        return idle.value, kernel.value + user.value
    idle, total = times()
    time.sleep(seconds)
    idle_after, total_after = times()
    return 100 * (1 - (idle_after - idle) / max(total_after - total, 1))


def quiet():
    use = cpu_use()
    for _ in range(30):
        if use <= 15:
            break
        time.sleep(2)
        use = cpu_use()
    return use


def run(arguments, log):
    """One program to its end: (exit code, wall ms). Its console output goes to `log`."""
    with open(log, "wb") as out:
        began = time.perf_counter()
        ended = subprocess.run([str(a) for a in arguments], cwd=BIN, stdin=subprocess.DEVNULL, stdout=out, stderr=out, creationflags=NO_WINDOW)
        return ended.returncode, 1000 * (time.perf_counter() - began)


def fields(log):
    return dict(line.split(" ", 1) for line in log.read_text(encoding="utf-8").splitlines() if " " in line)


def timed(program, arguments, name, folder):
    use = quiet()
    log = HERE / folder / f"{name}.txt"
    log.unlink(missing_ok=True)
    console = SCRATCH / f"{folder}_{name}.console.txt"
    code, wall = run([BIN / program, *arguments, "--perf-log", log], console)
    if code:
        raise SystemExit(f"{name}: exit {code}\n{console.read_text(errors='replace')}")
    with open(log, "a", encoding="utf-8", newline="\n") as out:
        out.write(f"command {program} {' '.join(str(a).replace(str(SCRATCH), '<scratch>') for a in arguments)}\n"
                  f"wall_ms {wall:.0f}\ncpu_use_before_percent {use:.1f}\n"
                  f"program_sha256 {hashlib.sha256((BIN / program).read_bytes()).hexdigest()}\n")
    # One kind of line ending: the engine's logs are text-mode streams.
    log.write_bytes(log.read_bytes().replace(b"\r\n", b"\n"))
    got = fields(log)
    keys = ("fps_mean", "frame_ms_mean", "frame_ms_p95", "frame_ms_p99", "cpu_frame_ms_mean", "gpu_frame_ms_mean", "ticks", "play_start_ms", "play_counted_from_ms",
            "drag_update_ms_mean", "pick_ms_mean", "title_ms_mean", "panel_picker_ms_mean", "panel_asset_browser_ms_mean")
    print(f"{name}: " + ", ".join(f"{k} {float(got[k]):.2f}" for k in keys if k in got), f"(other CPU use {use:.0f} %)", flush=True)


def generate():
    lines = []
    for name, arguments in DISTRICTS.items():
        said = subprocess.run([sys.executable, "-I", str(GENERATOR), *map(str, arguments), "--out", str(SCRATCH / name)], check=True, capture_output=True, text=True)
        lines.append(f"{name}: generate_district.py {' '.join(map(str, arguments))}\n{said.stdout.replace(str(SCRATCH), '<scratch>')}")
    (HERE / "districts.txt").write_text("\n".join(lines), encoding="utf-8", newline="\n")


def player():
    def one(district, seconds, name, *more):
        timed("engine_player.exe", ["--project", SCRATCH / district, "--hidden", "--perf-run", seconds, *more], name, "player_1080p")
    # A tour run is the whole tour, 3,600 ticks, however long it takes: every run then draws the same way.
    tour = (300, "--perf-ticks", 3600)
    for n in SIZES:
        one(f"cubes_{n}", 20, f"cubes_{n}_standing")
    for n in SIZES:
        one(f"cubes_{n}_tour", tour[0], f"cubes_{n}_tour", *tour[1:])
    one("models_20000_tour", tour[0], "models_20000_tour", *tour[1:])
    one("models_20000_tour_horde", tour[0], "models_20000_tour_horde500", *tour[1:])
    for again in (2, 3):
        one("cubes_20000", 20, f"cubes_20000_standing_run{again}")


def piece_of(district):
    """The name of a piece half way through the scene."""
    lines = [line for line in (SCRATCH / district / "district.scene").read_text(encoding="utf-8").splitlines() if line.startswith("ENTITY ")]
    return lines[len(lines) // 2].split('"')[1]


def editor(only=""):
    def one(district, seconds, name, *more):
        if not name.startswith(only):
            return
        config = SCRATCH / "cfg"
        config.mkdir(exist_ok=True)
        timed("engine_editor.exe", ["--hidden", "--config-dir", config, "--scene", SCRATCH / district / "district.scene", "--perf-run", seconds, *more], name, "editor")
    for n in SIZES:
        one(f"cubes_{n}", 20, f"play_{n}")
    for n in SIZES:
        one(f"cubes_{n}", 10, f"edit_{n}", "--perf-edit")
        one(f"cubes_{n}", 10, f"edit_{n}_drag", "--perf-edit", "--perf-drag", piece_of(f"cubes_{n}"))
    one("cubes_20000", 10, "edit_20000_quick_open", "--perf-edit", "--run", "Palette.QuickOpen")
    one("models_20000", 10, "edit_20000_models", "--perf-edit")
    one("models_20000", 10, "edit_20000_models_quick_open", "--perf-edit", "--run", "Palette.QuickOpen")
    # The Asset Browser is docked and shows every asset, all 200 models, in each run; the drawer is the same, larger.
    one("models_20000", 10, "edit_20000_models_asset_drawer", "--perf-edit", "--run", "Assets.ToggleDrawer")


def headless():
    lines = []
    for n in SIZES:
        walls = {}
        for ticks in (1, 600):
            quiet()
            walls[ticks] = [run([BIN / "engine_player.exe", "--headless", SCRATCH / f"cubes_{n}", "--ticks", ticks, "--state", SCRATCH / "state.json"],
                                SCRATCH / "headless.console.txt")[1] for _ in range(3)]
        tick = (statistics.median(walls[600]) - statistics.median(walls[1])) / 599
        lines.append(f"{n} pieces: {tick:.2f} ms a tick (600 ticks {', '.join(f'{w:.0f}' for w in walls[600])} ms; 1 tick {', '.join(f'{w:.0f}' for w in walls[1])} ms)")
        print(lines[-1], flush=True)
    (HERE / "headless" / "per_tick.txt").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def mcp():
    for district in [f"cubes_{n}" for n in SIZES] + ["models_20000"]:
        mcp_one(district)


def mcp_one(district):
    project, work, lines = SCRATCH / district, SCRATCH / f"mcp_{district}", []

    def say(text):
        lines.append(text)
        print(f"{district}: {text}", flush=True)
    for folder in ("disc", "cfg"):
        (work / folder).mkdir(parents=True, exist_ok=True)
    for old in (work / "disc").glob("*.json"):
        old.unlink()
    use = quiet()
    began = time.perf_counter()
    program = subprocess.Popen([str(BIN / "engine_editor.exe"), "--hidden", "--mcp", "--mcp-dir", str(work / "disc"), "--config-dir", str(work / "cfg"), "--project", str(project),
                                "--scene", str(project / "district.scene")], cwd=BIN, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=NO_WINDOW)
    try:
        while not list((work / "disc").glob("*.json")):
            if program.poll() is not None or time.perf_counter() - began > 120:
                raise SystemExit("the editor did not open its pipe")
            time.sleep(0.01)
        say(f"editor start, scene load and MCP on {1000 * (time.perf_counter() - began):.0f} ms (other CPU use {use:.0f} %)")
        relay = subprocess.Popen([str(BIN / "engine_mcp.exe"), "--discovery-dir", str(work / "disc"), "--project", str(project), "--call-timeout", "300"], stdin=subprocess.PIPE,
                                 stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, creationflags=NO_WINDOW, text=True, encoding="utf-8")
        count = [0]

        def rpc(method, params, notify=False):
            message = {"jsonrpc": "2.0", "method": method, "params": params}
            if not notify:
                count[0] += 1
                message["id"] = count[0]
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

        def series(name, tool, arguments, times):
            took, text = [], ""
            for i in range(times):
                reply, ms = rpc("tools/call", {"name": tool, "arguments": arguments(i) if callable(arguments) else arguments})
                result = reply.get("result", {})
                text = "".join(c.get("text", "") for c in result.get("content", []))
                if "error" in reply or result.get("isError"):
                    raise SystemExit(f"{tool}: {reply}")
                took.append(ms)
            say(f"{name}: median {statistics.median(took):.1f} ms, min {min(took):.1f}, max {max(took):.1f} (n={times})")
            return text
        rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "m12-baseline", "version": "1"}})
        rpc("notifications/initialized", {}, notify=True)
        rpc("tools/call", {"name": "editor_status", "arguments": {}})  # The first waits for the scene's first frames.
        time.sleep(2)
        status = json.loads(series("editor_status, one editing frame", "editor_status", {}, 15))
        last = int(status["entities"])
        series("scene_entities, first 200", "scene_entities", {}, 5)
        series("scene_entities, last 200", "scene_entities", {"cursor": last - 200}, 5)
        series("scene_entities, filter building_000", "scene_entities", {"filter": "building_000"}, 5)
        series("assets_list", "assets_list", {}, 5)
        series("entity_set, one undo step", "entity_set", lambda i: {"id": last, "position": [float(i % 5), 1.0, 0.0]}, 15)
        series("undo", "undo", {}, 5)
        series("scene_save", "scene_save", lambda i: {"scene": "saved.scene", "confirm": True}, 3)
        series("scene_open", "scene_open", lambda i: {"scene": "saved.scene", "confirm": True}, 3)
        relay.stdin.close()
        relay.wait(timeout=30)
    finally:
        program.kill()  # The editor this script started.
        program.wait()
        (project / "saved.scene").unlink(missing_ok=True)
        (project / "saved.scene.editor").unlink(missing_ok=True)
    (HERE / "mcp" / f"{district}.txt").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def live_drag():
    said = []
    for _ in range(3):
        quiet()
        for case in ("live_drag_cost_on_ten_thousand_entities", "live_drag_cost_on_twenty_thousand_pieces"):
            ran = subprocess.run([str(BIN / "editor_ux_tests.exe"), "--run", case], cwd=BIN, capture_output=True, text=True, check=True, creationflags=NO_WINDOW)
            said += [line for line in ran.stdout.splitlines() if "one live drag step" in line]
    print("\n".join(said), flush=True)
    (HERE / "editor" / "live_drag.txt").write_text("\n".join(said) + "\n", encoding="utf-8", newline="\n")


def arena():
    """Each run's lines about an arena, numbers of the watermark at their highest, with how often each came."""
    out = []
    for console in sorted(SCRATCH.glob("player_1080p_*.console.txt")) + sorted(SCRATCH.glob("editor_*.console.txt")):
        lines = [line.strip() for line in console.read_text(encoding="utf-8", errors="replace").splitlines() if "arena" in line.lower()]
        marks = [(int(m[1]), line) for line in lines if (m := re.search(r"watermark (\d+)", line))]
        counts = collections.Counter(line for line in lines if "watermark" not in line)
        out.append(f"{console.name.removesuffix('.console.txt')}: " + ("nothing" if not lines else ""))
        out += [f"  {times} x {line}" for line, times in counts.items()]
        if marks:
            out.append(f"  {len(marks)} x, the highest: {max(marks)[1]}")
    (HERE / "arena_messages.txt").write_text("\n".join(line.rstrip() for line in out) + "\n", encoding="utf-8", newline="\n")
    print("\n".join(out), flush=True)


def picture():
    code, _ = run([BIN / "engine_player.exe", "--headless", SCRATCH / "models_20000_tour", "--ticks", 1800, "--state", SCRATCH / "state.json",
                   "--capture", HERE / "district_models_tour_tick1800.png", "--capture-tick", 1800], SCRATCH / "picture.console.txt")
    if code:
        raise SystemExit(f"picture: exit {code}")


STEPS = {"generate": generate, "player": player, "editor": editor, "headless": headless, "mcp": mcp, "live_drag": live_drag, "arena": arena, "picture": picture}
for what in STEPS if sys.argv[3:] == ["all"] else sys.argv[3:]:
    # "editor:edit_20000" runs only the editor runs whose name starts so.
    STEPS[what.split(":")[0]](*what.split(":")[1:])
