# Milestone 13, slice 1c: captures of the Script Performance panel. A hidden editor (no window, no settings) plays the
# scene of make_script_profile_scene.py under %TEMP% and captures its whole window: while it simulates, with the last 5
# seconds instead of the whole run, with the panel made narrow, and after Stop, asked for over MCP while the frames go on. Everything it made but the pictures is deleted again.
#   python -I panel_capture.py <folder of engine_editor.exe and engine_mcp.exe> <folder for the pictures>
import json, os, pathlib, shutil, struct, subprocess, sys, tempfile, time, zlib

bin, out = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
maker = pathlib.Path(__file__).resolve().parents[3] / "Tests" / "Performance" / "make_script_profile_scene.py"
scratch = tempfile.mkdtemp(prefix="m13-panel-")
project, mcp = os.path.join(scratch, "project"), os.path.join(scratch, "mcp")
os.makedirs(mcp)

def png(ppm, to):
    head, size, _, pixels = open(ppm, "rb").read().split(b"\n", 3)
    w, h = map(int, size.split())
    chunk = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    rows = b"".join(b"\0" + pixels[y * w * 3:(y + 1) * w * 3] for y in range(h))
    with open(to, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))
    print(to, w, h)

def editor(name, frame, *more):
    return subprocess.Popen([os.path.join(bin, "engine_editor.exe"), "--hidden", "--config-dir", os.path.join(scratch, "cfg"), "--scene", os.path.join(project, "main.scene"),
                             "--run", "Window.ScriptPerformance", "--run", "Play.Simulate", "--screenshot", os.path.join(scratch, name + ".ppm"), "--screenshot-frame", str(frame), *more],
                            cwd=bin, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=0x08000000)
running = relay = None
try:
    subprocess.run([sys.executable, "-I", str(maker), project], check=True, stdout=subprocess.DEVNULL)
    narrow = ["--panel", "Script Performance", "--panel-size", "780", "760"]
    for name, more in {"panel_playing": [], "panel_last_seconds": ["--run", "Window.ScriptPerformanceRecent"], "panel_narrow": narrow}.items():
        running = editor(name, 420, *more)
        assert running.wait(120) == 0
        png(os.path.join(scratch, name + ".ppm"), os.path.join(out, name + ".png"))

    running = editor("panel_stopped", 900, "--mcp", "--mcp-dir", mcp)
    until = time.time() + 60
    while not os.listdir(mcp) and running.poll() is None and time.time() < until: time.sleep(0.05)
    relay = subprocess.Popen([os.path.join(bin, "engine_mcp.exe"), "--discovery-dir", mcp, "--project", project], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                             stderr=subprocess.DEVNULL, text=True, encoding="utf-8", creationflags=0x08000000)
    number = 0
    def ask(method, params):
        global number
        number += 1
        relay.stdin.write(json.dumps({"jsonrpc": "2.0", "id": number, "method": method, "params": params}) + "\n")
        relay.stdin.flush()
        return json.loads(relay.stdout.readline())["result"]
    ask("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "panel_capture", "version": "1"}})
    ticks = 0
    while ticks < 360: # Playing by itself: the costs say how far it is.
        answer = json.loads(ask("tools/call", {"name": "script_profile", "arguments": {"limit": 1}})["content"][0]["text"])
        ticks = answer["tick"]["ticks"] if answer["recorded"] else 0
        time.sleep(0.1)
    assert not ask("tools/call", {"name": "stop", "arguments": {}})["isError"]
    answer = json.loads(ask("tools/call", {"name": "script_profile", "arguments": {"limit": 1}})["content"][0]["text"])
    row = answer["rows"][0]
    print("script_profile after stop:", answer["run"], row["script"], row["costliest_callback"]["callback"], row["costliest_instance"]["name"], row["measured"]["own_ms_a_tick"], "ms a tick")
    assert running.wait(120) == 0
    png(os.path.join(scratch, "panel_stopped.ppm"), os.path.join(out, "panel_stopped.png"))
finally:
    if relay: relay.kill()
    if running and running.poll() is None: running.kill(); running.wait()
    shutil.rmtree(scratch, ignore_errors=True)
