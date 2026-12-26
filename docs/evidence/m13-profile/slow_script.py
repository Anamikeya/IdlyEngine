# Milestone 13, slice 1b: one script of a scene made slow, found with one script_profile call. Starts a hidden editor
# (no window, no settings) on a project of its own under %TEMP%, makes the scene over MCP, plays 300 ticks, and asks
# while it is paused and again after Stop. Prints the answers. Everything it made is deleted again.
#   python -I slow_script.py <folder of engine_editor.exe and engine_mcp.exe>
import json, os, shutil, subprocess, sys, tempfile, time

bin = os.path.abspath(sys.argv[1])
scratch = tempfile.mkdtemp(prefix="m13-slow-script-")
project, mcp = os.path.join(scratch, "project"), os.path.join(scratch, "mcp")
for folder in (os.path.join(project, "Assets"), mcp, os.path.join(scratch, "cfg")): os.makedirs(folder)
with open(os.path.join(project, "Game.project"), "w", newline="\n") as f:
    f.write('ENGINE_PROJECT 1\nname "Slow"\nstart_scene "main.scene"\n')

patrol = """local Patrol = {}
function Patrol:tick(dt)
  self.t = (self.t or 0) + dt
  self.entity.position = Vec3(math.sin(self.t), 0, 0)
end
return Patrol
"""
guard = """local Guard = { properties = { looks = 5 } }
function Guard:tick(dt) self.t = (self.t or 0) + dt end
function Guard:late_tick(dt)
  for i = 1, self.looks do self.seen = engine.find("Patrol 40") end
end
return Guard
"""
quiet = {"stdin": subprocess.DEVNULL, "stdout": open(os.path.join(scratch, "editor.log"), "w"), "stderr": subprocess.STDOUT, "creationflags": 0x08000000}
editor = subprocess.Popen([os.path.join(bin, "engine_editor.exe"), "--hidden", "--mcp", "--mcp-dir", mcp, "--config-dir", os.path.join(scratch, "cfg"), "--project", project], cwd=bin, **quiet)
relay = None
try:
    until = time.time() + 90
    while not os.listdir(mcp) and editor.poll() is None and time.time() < until: time.sleep(0.05)
    relay = subprocess.Popen([os.path.join(bin, "engine_mcp.exe"), "--discovery-dir", mcp, "--project", project], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                             stderr=subprocess.DEVNULL, text=True, encoding="utf-8", creationflags=0x08000000)
    number = 0
    def ask(method, params):
        global number
        number += 1
        relay.stdin.write(json.dumps({"jsonrpc": "2.0", "id": number, "method": method, "params": params}) + "\n")
        relay.stdin.flush()
        return json.loads(relay.stdout.readline())["result"]
    def call(tool, **arguments):
        result = ask("tools/call", {"name": tool, "arguments": arguments})
        assert not result["isError"], result
        return json.loads(result["content"][0]["text"])
    ask("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "slow_script", "version": "1"}})
    call("script_write", asset="Scripts/Patrol.lua", text=patrol)
    call("script_write", asset="Scripts/Guard.lua", text=guard)
    for i in range(1, 41):
        call("asset_assign", entity=call("entity_create", name=f"Patrol {i}")["id"], asset="Scripts/Patrol.lua")
    for i in range(1, 11):
        made = call("entity_create", name=f"Guard {i}")["id"]
        call("asset_assign", entity=made, asset="Scripts/Guard.lua")
        if i == 7: # The planted one.
            text = next(c["text"] for c in call("entity_get", id=made)["components"] if c["component"] == "script")
            call("entity_set", id=made, component=text + "looks n 2000\n")
            print(f"planted: Guard 7, entity {made}, looks 2000 times in late_tick; the other nine 5 times\n")
    call("play")
    call("step", ticks=300)
    started = time.perf_counter()
    paused = call("script_profile")
    took = (time.perf_counter() - started) * 1000
    print(f"script_profile, paused after 300 ticks ({took:.1f} ms through the relay, the wait for the editor's next frame in it):")
    print(json.dumps(paused, indent=1))
    call("stop")
    stopped = call("script_profile", by="instance", limit=2)
    print("\nscript_profile by instance, limit 2, after stop:")
    print(json.dumps(stopped, indent=1))
finally:
    if relay: relay.kill()
    editor.kill()
    editor.wait()
    quiet["stdout"].close()
    shutil.rmtree(scratch, ignore_errors=True)
