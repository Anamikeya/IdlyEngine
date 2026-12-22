"""Fix F5 (LIMITS.md issues 13 and 14), headless. Run with python -I.

    python -I headless_caps.py <bin> <scratch> <log> <docs/evidence/m12-limits folder>

horde-scripting/tools/gen.py writes hordecap 4000 and 10000 (a script calls engine.horde.spawn(spawner, N) once) and
clipevents 1000 and 1100 (Mannequins walking in step, each footstep counted by a script); engine_player.exe --headless
runs each and the last state line gives the script properties, the issues and the content problems.
"""
import json
import pathlib
import subprocess
import sys

bin_, scratch, out = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3])
GEN = pathlib.Path(sys.argv[4]) / "horde-scripting" / "tools" / "gen.py"
lines = []


def gen(*args):
    r = subprocess.run([sys.executable, "-I", str(GEN), str(scratch), *args], capture_output=True, text=True, check=True)
    return pathlib.Path(r.stdout.strip().splitlines()[-1])


def headless(project, ticks):
    state = project / "state.json"
    r = subprocess.run([str(bin_ / "engine_player.exe"), "--headless", str(project), "--scene", "test.scene", "--ticks", str(ticks),
                        "--state", str(state), "--user-dir", str(scratch / "ud")], capture_output=True, text=True, cwd=bin_)
    d = json.loads(state.read_text(encoding="utf-8").splitlines()[-1]) if r.returncode == 0 else None
    return r, d


for count in (4000, 10000):
    p = gen("hordecap", str(count))
    r, d = headless(p, 30)
    props = [s["properties"] for s in d["scripts"]]
    lines.append(f"hordecap {count}: exit {r.returncode}; script properties {props}; issues {d['issue_count']} {d['issues']}; content_problems {d['content_problems']}")
for count in (1000, 1100):
    p = gen("clipevents", str(count))
    r, d = headless(p, 70)
    rep = [s["properties"] for s in d["scripts"] if s["properties"].get("reporter")]
    lines.append(f"clipevents {count}: exit {r.returncode}; reporter {rep}; issues {d['issue_count']} {d['issues']}; content_problems {d['content_problems']}")
out.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
print("\n".join(lines))
