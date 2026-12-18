"""Times the headless player on projects: wall time, exit, peak working set, first stderr line.

    python -I run_headless.py <bin> <log> <ticks,ticks,...> <repeats> <project> [<project>...] [--input <file>]

Each run writes its state JSON beside the project (state_<ticks>.json) and reports its size.
"""
import pathlib
import statistics
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import measure  # noqa: E402

args = sys.argv[1:]
input_file = None
if "--input" in args:
    at = args.index("--input")
    input_file = args[at + 1]
    del args[at:at + 2]
BIN, LOG = pathlib.Path(args[0]), pathlib.Path(args[1])
TICKS = [int(t) for t in args[2].split(",")]
REPEATS = int(args[3])
lines = ["project | ticks | runs | wall ms median (all) | exit | peak working set max | state bytes | stderr first line"]
print(lines[0], flush=True)
for project in map(pathlib.Path, args[4:]):
    for ticks in TICKS:
        walls, peaks, exits, err, size = [], [], set(), "", 0
        for _ in range(REPEATS):
            state = project / f"state_{ticks}.json"
            cmd = [str(BIN / "engine_player.exe"), "--headless", str(project), "--ticks", str(ticks), "--state", str(state),
                   "--user-dir", str(project / "user")]
            if input_file and ticks > 1:
                cmd += ["--input", input_file.replace("{ticks}", str(ticks))]
            r = measure.run(cmd, cwd=str(BIN), timeout=600)
            walls.append(r["wall_ms"])
            peaks.append(r["peak_ws"])
            exits.add(r["exit"] if not r["killed"] else "KILLED " + r["killed"])
            err = err or (r["stderr"].strip().splitlines() or [""])[0][:200]
            size = state.stat().st_size if state.exists() else 0
            if r["killed"]:
                break
        line = (f"{project.name} | {ticks} | {len(walls)} | {statistics.median(walls):.0f} ({', '.join(f'{w:.0f}' for w in walls)}) | "
                f"{','.join(map(str, exits))} | {measure.mib(max(peaks))} | {size} | {err}")
        lines.append(line)
        print(line, flush=True)
LOG.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
