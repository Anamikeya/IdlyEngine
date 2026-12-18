"""Times the generated projects (Milestone 12 limits, horde-scripting; copied from render-physics/tools). Two modes:

    python -I run.py headless <bin> <log> <ticks,ticks,...> <repeats> <project>... [--input <file>]
    python -I run.py editor <bin> <out folder> <seconds> <project>...

headless: engine_player.exe --headless <project> --ticks T for each T (always with 1 first), best of <repeats> wall
times; the per-tick cost is (wall(T) - wall(1)) / (T - 1), so loading and the state JSON cancel out. Prints one row per
project and writes them to <log>. The input file (headless input format) gets {ticks} replaced by T.

editor: engine_editor.exe --hidden --config-dir <scratch> --scene <project>/test.scene --perf-log ... --perf-run S. The
window is created hidden and never shown or focused. Writes <out>/editor_<project name>.txt (the perf log) and
.console.txt (distinct stdout/stderr lines with counts: Filament's arena warnings repeat every frame), and prints a
summary row.

Every run is killed past 10 minutes or 16 GiB working set (measure.py) and recorded so.
"""
import pathlib
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import measure  # noqa: E402

FIELDS = ["fps_mean", "frame_ms_mean", "frame_ms_p99", "cpu_frame_ms_mean", "gpu_frame_ms_mean", "render_submit_ms_mean",
          "ui_and_snapshot_ms_mean", "update_ms_mean", "physics_step_ms_mean", "physics_step_ms_max", "animation_tick_ms_mean",
          "animation_tick_ms_max", "particle_update_ms_mean", "particles_drawn_mean", "particles_drawn_peak",
          "skinned_objects_peak", "posed_objects_peak", "animators_peak", "gameplay_tick_ms_mean", "script_instances", "script_tick_ms_mean", "script_tick_ms_max", "script_frame_ms_mean", "bodies", "objects", "primitives", "lights", "frames_over_100ms",
          "startup_ms", "ticks"]


def headless(args):
    input_file = None
    if "--input" in args:
        at = args.index("--input")
        input_file = args[at + 1]
        del args[at:at + 2]
    bin_, log = pathlib.Path(args[0]), pathlib.Path(args[1])
    ticks = [1] + [int(t) for t in args[2].split(",")]
    repeats = int(args[3])
    head = ("project | " + " | ".join(f"wall@{t} ms" for t in ticks) + " | " + " | ".join(f"per tick 1..{t} ms" for t in ticks[1:])
            + " | peak working set | exit | stderr (first distinct lines)")
    lines = [head]
    print(head, flush=True)
    for project in map(pathlib.Path, args[4:]):
        walls, peak, exits, errs, killed = {}, 0, set(), [], None
        for t in ticks:
            best = None
            for r_i in range(repeats):
                cmd = [str(bin_ / "engine_player.exe"), "--headless", str(project), "--ticks", str(t),
                       "--state", str(project / f"state_{t}.json"), "--user-dir", str(project / f"user_{t}_{r_i}")]
                if input_file:
                    text = pathlib.Path(input_file).read_text(encoding="utf-8").replace("{ticks}", str(t))
                    f = project / f"input_{t}.txt"
                    f.write_text(text, encoding="utf-8", newline="\n")
                    cmd += ["--input", str(f)]
                r = measure.run(cmd, cwd=str(bin_), timeout=600)
                peak = max(peak, r["peak_ws"])
                exits.add(r["exit"])
                for l in r["stderr"].splitlines():
                    if l.strip() and l not in errs:
                        errs.append(l)
                if r["killed"]:
                    killed = r["killed"]
                    break
                best = r["wall_ms"] if best is None else min(best, r["wall_ms"])
            walls[t] = best
            if killed:
                break
        per = []
        for t in ticks[1:]:
            per.append(f"{(walls[t] - walls[1]) / (t - 1):.3f}" if walls.get(t) is not None and walls.get(1) is not None else "-")
        row = (f"{project.name} | " + " | ".join(f"{walls[t]:.0f}" if walls.get(t) is not None else "-" for t in ticks) + " | "
               + " | ".join(per) + f" | {measure.mib(peak)} | {','.join(map(str, sorted(exits)))}{' KILLED ' + killed if killed else ''}"
               + f" | {' / '.join(e[:160] for e in errs[:3])}")
        lines.append(row)
        print(row, flush=True)
    log.parent.mkdir(parents=True, exist_ok=True)
    with open(log, "a", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def editor(args):
    bin_, out, seconds = pathlib.Path(args[0]).resolve(), pathlib.Path(args[1]).resolve(), args[2]
    out.mkdir(parents=True, exist_ok=True)
    for project in map(pathlib.Path, args[3:]):
        cfg = project / "cfg_editor"
        cfg.mkdir(parents=True, exist_ok=True)
        log = out / f"editor_{project.name}.txt"
        if log.exists():
            log.unlink()
        r = measure.run([str(bin_ / "engine_editor.exe"), "--hidden", "--config-dir", str(cfg), "--scene", str(project / "test.scene"),
                         "--perf-log", str(log), "--perf-run", seconds], cwd=str(bin_), timeout=600)
        fields = {}
        if log.exists():
            for line in log.read_text(encoding="utf-8").splitlines():
                k, _, v = line.partition(" ")
                fields[k] = v
        summary = (f"{project.name}: exit {r['exit']}{' KILLED ' + r['killed'] if r['killed'] else ''}, wall {r['wall_ms']:.0f} ms, "
                   f"peak working set {measure.mib(r['peak_ws'])}, " + ", ".join(f"{k} {fields.get(k)}" for k in FIELDS))
        print(summary, flush=True)
        counts = {}
        for line in (r["stdout"] + r["stderr"]).splitlines():
            counts[line] = counts.get(line, 0) + 1
        console = [summary, "", "distinct stdout/stderr lines (count x line):"] + [f"{n} x {l}" for l, n in counts.items()]
        (out / f"editor_{project.name}.console.txt").write_text("\n".join(console) + "\n", encoding="utf-8", newline="\n")


if __name__ == "__main__":
    {"headless": headless, "editor": editor}[sys.argv[1]](sys.argv[2:])
