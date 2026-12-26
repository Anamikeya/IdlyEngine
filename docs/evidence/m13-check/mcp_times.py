# Milestone 13, slice 2c: how long the checks take where the editor makes them, asked of a hidden editor over MCP from
# outside (so with the relay, the pipe and the wait for the editor's next frame): script_check of one script, scripts_check of
# a project of 200, and Play of a scene that runs all 200. The scripts are the sample's Gate and the template's
# CharacterAnimation by turns, under names of their own.
#   python -I mcp_times.py <folder of engine_editor.exe and engine_mcp.exe>
import json, os, pathlib, shutil, statistics, subprocess, sys, tempfile, time

bin = os.path.abspath(sys.argv[1])
repo = pathlib.Path(__file__).resolve().parents[3]
texts = [(repo / p).read_text(encoding="utf-8") for p in ("Samples/PhysicsShooter/Assets/Scripts/Gate.lua", "Templates/ThirdPerson/Project/Assets/Scripts/CharacterAnimation.lua")]
scratch = tempfile.mkdtemp(prefix="m13-times-")
project, mcp = os.path.join(scratch, "project"), os.path.join(scratch, "mcp")
os.makedirs(os.path.join(project, "Assets", "Scripts")); os.makedirs(mcp)
def write(name, text):
    with open(os.path.join(project, name), "w", encoding="utf-8", newline="\n") as f: f.write(text)
entities = scripts = ""
for i in range(1, 201):
    write(f"Assets/Scripts/S{i}.lua", texts[i % 2])
    write(f"Assets/Scripts/S{i}.lua.meta", f"version = 1\nid = {i:016x}\n")
    entities += f'ENTITY {i} 0 "E{i}" {i} 0 0 0 0 0 1 1 1 1\n'
    scripts += f'SCRIPT {i} {i:016x} "Scripts/S{i}.lua" 0\n'
write("main.scene", f"ENGINE_SCENE 8 201 200\n{entities}COMPONENTS 200\n{scripts}")
quiet = dict(stderr=subprocess.DEVNULL, creationflags=0x08000000)
editor = relay = None
try:
    editor = subprocess.Popen([os.path.join(bin, "engine_editor.exe"), "--hidden", "--config-dir", os.path.join(scratch, "cfg"), "--scene", os.path.join(project, "main.scene"),
                               "--mcp", "--mcp-dir", mcp], cwd=bin, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, **quiet)
    until = time.time() + 60
    while not os.listdir(mcp) and editor.poll() is None and time.time() < until: time.sleep(0.05)
    relay = subprocess.Popen([os.path.join(bin, "engine_mcp.exe"), "--discovery-dir", mcp, "--project", project], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding="utf-8", **quiet)
    number = 0
    def ask(method, params):
        global number
        number += 1
        relay.stdin.write(json.dumps({"jsonrpc": "2.0", "id": number, "method": method, "params": params}) + "\n"); relay.stdin.flush()
        return json.loads(relay.stdout.readline())["result"]
    def tool(name, **arguments):
        start = time.perf_counter()
        answer = ask("tools/call", {"name": name, "arguments": arguments})
        took = (time.perf_counter() - start) * 1000
        assert not answer["isError"], answer
        return json.loads(answer["content"][0]["text"]), took
    ask("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "mcp_times", "version": "1"}})
    time.sleep(2)
    def series(what, rounds, run):
        times = sorted(run() for _ in range(rounds))
        print(f"{what}: median {statistics.median(times):.1f} ms, most {times[-1]:.1f} ms of {rounds}")
    series("editor_status, which does next to nothing", 21, lambda: tool("editor_status")[1])
    series(f"script_check of {texts[1].count(chr(10))} lines", 21, lambda: tool("script_check", asset="Scripts/S1.lua", text=texts[1])[1])
    answer = tool("scripts_check")[0]
    print({k: v for k, v in answer.items() if k != "scripts"})
    series("scripts_check of 200 scripts", 11, lambda: tool("scripts_check")[1])
    def play():
        took = tool("play")[1]
        tool("stop")
        return took
    series("play with 200 scripts", 11, play)
finally:
    if relay: relay.kill()
    if editor and editor.poll() is None: editor.kill(); editor.wait()
    shutil.rmtree(scratch, ignore_errors=True)
