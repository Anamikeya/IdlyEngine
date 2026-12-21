"""The review's cases for fix F2: one tick of a sandbox project whose pattern mode does work Lua's count hook never saw.

    python -I review_cases.py <bin> <scratch>

Makes each project with horde-scripting/tools/gen.py (sandbox, mode=pattern), replaces the pattern mode's body, plays
it headless for one tick and prints the wall time of the whole process (loading included), the script errors and the
body. Before the review's changes each of these ran for seconds in one call with no error (see runs.txt).
"""
import json
import pathlib
import subprocess
import sys
import time

sys.dont_write_bytecode = True
TOOLS = pathlib.Path(__file__).resolve().parents[3] / "horde-scripting" / "tools"
OLD = '''    local s = string.rep("a", n)
    self.note = tostring(string.find(s, ".-.-b"))'''
CASES = {
    # '-' over a class of 100,000 bytes, each repetition reads the class again.
    "minexp100": '''    local c = string.rep("b", 100000) .. "a"
    local s = string.rep("a", 100000)
    self.note = tostring(string.find(s, "[" .. c .. "]-$"))''',
    # Copies of a 16 MiB string in a loop.
    "upper": '''    local s = string.rep("x", 1 << 24)
    for i = 1, 200 do local u = s:upper() end
    self.note = "done"''',
    # '<' on two equal 8 MiB strings.
    "cmp": '''    local a = string.rep("x", 1 << 23)
    local b = string.rep("x", 1 << 23)
    local k = 0
    for i = 1, 300 do if a < b then k = k + 1 end end
    self.note = "done" .. k''',
    # load() of a 16 MiB chunk ten times.
    "load": '''    local s = "a=1 "
    for i = 1, 22 do s = s .. s end
    for i = 1, 10 do local f = load(s) end
    self.note = "done"''',
}

bin_, scratch = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
for name, body in CASES.items():
    project = pathlib.Path(subprocess.run([sys.executable, "-I", str(TOOLS / "gen.py"), str(scratch / name), "sandbox", "1",
                                           "mode=pattern"], capture_output=True, text=True, check=True).stdout.strip())
    script = project / "Assets" / "Scripts" / "Sandbox.lua"
    text = script.read_text(encoding="utf-8")
    assert OLD in text
    script.write_text(text.replace(OLD, body), encoding="utf-8", newline="\n")
    state = project / "state_1.json"
    start = time.perf_counter()
    run = subprocess.run([str(bin_ / "engine_player.exe"), "--headless", str(project), "--ticks", "1", "--state", str(state)],
                         cwd=str(bin_), capture_output=True, text=True, timeout=600)
    ms = (time.perf_counter() - start) * 1000
    data = json.loads(state.read_text(encoding="utf-8"))
    print(f"== {name}, 1 tick: {ms:.0f} ms wall (process, loading included), exit {run.returncode}")
    print("\n".join("   " + line.strip() for line in body.splitlines()))
    print(f"   script_error_count {data.get('script_error_count')}")
    for error in data.get("script_errors", [])[:2]:
        print(f"   error: {error.get('script')}:{error.get('line')}: {error.get('text', error.get('message'))}"[:200])
