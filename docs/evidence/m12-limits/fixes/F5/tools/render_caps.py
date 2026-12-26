"""Fix F5 (LIMITS.md issues 15 and 16): particles past 200,000 and lights past what Filament lights or shadows. Run with
python -I.

    python -I render_caps.py <bin> <scratch> <log>

Writes projects with render-physics/tools/gen.py, then runs engine_player.exe --headless on each: 120 ticks, the state
JSON's content_problems; for the light projects also --capture at tick 2 (a window created hidden, never shown or
focused), whose renderer warnings come on stderr as "Capture: ..." lines.
"""
import json
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
GEN = HERE.parents[2] / "render-physics" / "tools" / "gen.py"
BIN, SCRATCH, LOG = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3])
lines = []


def say(line):
    lines.append(line)
    print(line, flush=True)
    LOG.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def gen(*args):
    r = subprocess.run([sys.executable, "-I", str(GEN), str(SCRATCH), *args], capture_output=True, text=True, check=True)
    return pathlib.Path(r.stdout.strip().splitlines()[-1])


def headless(project, ticks, capture=None):
    state = project / "state.json"
    cmd = [str(BIN / "engine_player.exe"), "--headless", str(project), "--scene", "test.scene", "--ticks", str(ticks), "--state",
           str(state), "--user-dir", str(SCRATCH / "ud")]
    if capture:
        cmd += ["--capture", str(project / "capture.png"), "--capture-tick", str(capture)]
    r = subprocess.run(cmd, capture_output=True, text=True, cwd=BIN)
    d = json.loads(state.read_text(encoding="utf-8").splitlines()[-1]) if r.returncode == 0 else {}
    captured = sorted({l for l in r.stderr.splitlines() if l.startswith("Capture:")})
    return r.returncode, d.get("content_problems"), captured


for emitters in (10, 11):
    p = gen("particles", str(emitters), "max=20000", "rate=20000")
    code, problems, _ = headless(p, 120)
    say(f"particles {emitters} emitters x 20,000: exit {code}; content_problems {problems}")
for kind, count, opts in (("point", 200, ["shadows=0"]), ("point", 300, ["shadows=0"]), ("spot", 60, ["shadows=1"]),
                          ("spot", 70, ["shadows=1"]), ("point", 11, ["shadows=1"])):
    p = gen(kind, str(count), *opts, "cubes=0")
    code, problems, captured = headless(p, 2, capture=2)
    say(f"{kind} {count} {' '.join(opts)}: exit {code}; renderer warnings {captured}; content_problems {problems}")
