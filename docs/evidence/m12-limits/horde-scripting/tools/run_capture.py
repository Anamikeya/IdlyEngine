"""(Copied from render-physics/tools for horde-scripting.) Draws one tick of each project with the headless player's --capture (a window created hidden, never shown or
focused) and records wall time, exit, peak working set and stderr.

    python -I run_capture.py <bin> <log> <ticks> <project>...
"""
import pathlib
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import measure  # noqa: E402

bin_, log, ticks = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]), sys.argv[3]
lines = []
for project in map(pathlib.Path, sys.argv[4:]):
    r = measure.run([str(bin_ / "engine_player.exe"), "--headless", str(project), "--ticks", ticks, "--state",
                     str(project / "capture_state.json"), "--capture", str(project / "capture.png"), "--user-dir",
                     str(project / "user_capture")], cwd=str(bin_), timeout=600)
    errs = []
    for l in (r["stderr"] + r["stdout"]).splitlines():
        if l.strip() and l not in errs:
            errs.append(l)
    shot = project / "capture.png"
    row = (f"{project.name} | wall {r['wall_ms']:.0f} ms | exit {r['exit']}{' KILLED ' + r['killed'] if r['killed'] else ''} | "
           f"peak working set {measure.mib(r['peak_ws'])} | capture {shot.stat().st_size if shot.exists() else 0} bytes | "
           + " / ".join(e[:200] for e in errs if not e.startswith(("FEngine", "[NVIDIA", "Feature level", "Active work", "allow_read", "Backend feature", "FEngine feature"))))
    lines.append(row)
    print(row, flush=True)
with open(log, "a", encoding="utf-8", newline="\n") as f:
    f.write("\n".join(lines) + "\n")
