# Milestone 13, slice 3e: the Script Debugger panel and the breakpoint column. A hidden editor (no window, no settings) plays a
# project made under %TEMP%, stops in its script at breakpoints given on the command line, and captures its whole window: at the
# default dock sizes, with an error, with the saved text newer than the one that runs (and breakpoints of an MCP client), and
# with nothing stopped; and the Script Editor with its list of findings.
# Everything it made but the pictures is deleted again.
#   python -I panel_capture.py <folder of engine_editor.exe> <folder for the pictures> [name ...]
import json, os, shutil, struct, subprocess, sys, tempfile, time, zlib

bin, out, only = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2]), sys.argv[3:]
scratch = tempfile.mkdtemp(prefix="m13-debug-")
project = os.path.join(scratch, "project")
os.makedirs(os.path.join(project, "Assets", "Scripts"))

def write(name, text):
    with open(os.path.join(project, name), "w", encoding="utf-8", newline="\n") as f: f.write(text)

write("Game.project", 'ENGINE_PROJECT 1\nname "Stops"\nstart_scene "main.scene"\ninput_action "Open" key:E\n')
write("main.scene", """ENGINE_SCENE 8 4 3
ENTITY 1 0 "Harbour gate" 0 1 0 0 0 0 1 2 2 0.2
ENTITY 2 0 "Floor" 0 0 0 0 0 0 1 10 1 10
ENTITY 3 0 "Sun" 0 5 0 -0.5 0 0 0.8660254 1 1 1
COMPONENTS 4
MESH 1 cube 0.8 0.3 0.2 0.6 0 - - - 1 1
SCRIPT 1 00000000000000aa "Scripts/Gate.lua" 0
MESH 2 plane 0.5 0.5 0.5 0.9 0 - - - 1 1
LIGHT 3 directional 1 1 1 60000 10 20 30 0
""")
write("Assets/Scripts/Gate.lua.meta", "version = 1\nid = 00000000000000aa\n")
GATE = """-- Opens while its key is held.
local Gate = { properties = { height = 3.0, speed = 2.0, sound = "gate/creak", locked = false, owner = "Harbour master", tries = 3 } }

local function clamp(value, low, high)
	if value < low then return low end
	return math.min(value, high)
end

function Gate:start()
	self.closed = self.entity.position
	self.guards = { { name = "Ana ##1", hp = 100 }, { name = "Bo", hp = 40 } }
	self.motto = "What comes by night stays outside; what comes by day pays the toll, whatever it says and whoever it knows.\\nBy order."
	self.shift = {}
	for i = 1, 250 do self.shift[i] = i * i end
end

function Gate:move(amount)
	local open = clamp((self.open or 0) + amount, 0, 1)
	self.open = open
	return open
end

function Gate:tick(dt)
	local speed, name = self.speed, "höher"
	local open = self:move(speed * dt)
	if self.fail then error("the gate is stuck: " .. name) end
	self.entity.position = self.closed + Vec3(0, open * self.height, 0)
end

return Gate
"""
SLIPS = GATE.replace("self.entity.position = self.closed", "engine.gmae.win()\n\tself.entity.position = self.closed").replace("local open = self", 'engine.input.held("Opne")\n\tlocal open = self') \
            .replace("function Gate:tick", 'function Gate:on_triger_enter(other)\n\tprint(heigth)\nend\n\nfunction Gate:tick')

def png(ppm, to):
    head, size, _, pixels = open(ppm, "rb").read().split(b"\n", 3)
    w, h = map(int, size.split())
    chunk = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
    rows = b"".join(b"\0" + pixels[y * w * 3:(y + 1) * w * 3] for y in range(h))
    with open(to, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))
    print(to, w, h)

def stop(*lines): return [word for line in lines for word in ("--break-at", "/Game/Scripts/Gate:" + line)]
play, script = ["--run", "Play.Simulate"], ["--open-script", "Scripts/Gate.lua:17"]
def agent(folder):
    """An MCP client at the stop: a breakpoint on the person's line, two of its own, and a script saved with two lines more in front."""
    relay = subprocess.Popen([os.path.join(bin, "engine_mcp.exe"), "--project", project, "--discovery-dir", folder], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding="utf-8", creationflags=0x08000000)
    def ask(id, method, params):
        relay.stdin.write(json.dumps({"jsonrpc": "2.0", "id": id, "method": method, "params": params}) + "\n")
        relay.stdin.flush()
        return json.loads(relay.stdout.readline())
    ask(1, "initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "capture", "version": "1"}})
    call = lambda id, name, arguments: ask(id, "tools/call", {"name": name, "arguments": arguments})["result"]
    for _ in range(200):
        state = call(2, "debug_state", {})
        if "stopped" in state["content"][0]["text"] and not state.get("isError"): break
        time.sleep(0.05)
    for id, name, arguments in [(3, "debug_breakpoints", {"script": "Scripts/Gate.lua", "breakpoints": [{"line": 18}, {"line": 19}, {"line": 25, "condition": "self.open >= 0.5"}]}),
                                (4, "script_write", {"asset": "Scripts/Gate.lua", "text": "--\n--\n" + GATE, "confirm": True})]:
        answer = call(id, name, arguments)
        assert not answer.get("isError"), answer
    relay.stdin.close()
    relay.wait(10)
runs = {
    # Everything as it starts: the panel opens itself beside the Inspector. A condition, a line of the top level, a moved one.
    "debugger_stopped": (GATE, [*stop("18", "25 if self.open >= 0.5", "2", "999"), *play, *script]),
    "debugger_not_stopped": (GATE, [*stop("18", "25 if self.open >= 0.5"), *script, "--run", "Window.ScriptDebugger", "--panel", "Script Debugger"]),
    "debugger_error": (GATE.replace("self.fail", "true"), ["--run", "Debug.BreakOnErrors", *play, *script]),
    "debugger_older": (GATE, [*stop("18"), *play, *script]),
    "findings_room": (SLIPS, [*stop("18"), *script]),
}
try:
    for name, (text, more) in runs.items():
        if only and name not in only: continue
        write("Assets/Scripts/Gate.lua", text)
        ppm = os.path.join(scratch, name + ".ppm")
        mcp = os.path.join(scratch, "mcp")
        if name == "debugger_older": more = [*more, "--mcp", "--mcp-dir", mcp]
        made = subprocess.Popen([os.path.join(bin, "engine_editor.exe"), "--hidden", "--config-dir", os.path.join(scratch, "cfg_" + name), "--scene", os.path.join(project, "main.scene"), *more,
                               "--screenshot", ppm, "--screenshot-frame", "1500"], cwd=bin, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, encoding="utf-8", creationflags=0x08000000)
        if name == "debugger_older": agent(mcp)
        said = made.communicate(timeout=120)[1]
        assert made.returncode == 0, said
        if said: print(said)
        png(ppm, os.path.join(out, name + ".png"))
finally:
    shutil.rmtree(scratch, ignore_errors=True)
