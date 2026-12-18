"""Runs the hidden editor's --perf-run on scenes and records the perf log, wall time, exit and peak working set.

    python -I run_editor_perf.py <bin> <out folder> <seconds> <tag>=<scene file> [<tag>=<scene file>...]

The editor runs with --hidden (window never shown or focused) and a scratch --config-dir. A run over 10 minutes or
16 GiB working set is killed and recorded as the limit. Writes <out>/editor_perf_<tag>.txt (the editor's log) and
<out>/editor_perf_<tag>.console.txt (stdout/stderr and the measurement).
"""
import pathlib
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import measure  # noqa: E402

BIN, OUT, SECONDS = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve(), sys.argv[3]
for spec in sys.argv[4:]:
    tag, scene = spec.split("=", 1)
    scene = pathlib.Path(scene)
    cfg = scene.parent / f"cfg_perf_{tag}"
    cfg.mkdir(parents=True, exist_ok=True)
    log = OUT / f"editor_perf_{tag}.txt"
    if log.exists():
        log.unlink()
    r = measure.run([str(BIN / "engine_editor.exe"), "--hidden", "--config-dir", str(cfg), "--scene", str(scene),
                     "--perf-log", str(log), "--perf-run", SECONDS], cwd=str(BIN), timeout=600)
    fields = {}
    if log.exists():
        for line in log.read_text(encoding="utf-8").splitlines():
            k, _, v = line.partition(" ")
            fields[k] = v
    summary = (f"{tag}: exit {r['exit']}{' KILLED ' + r['killed'] if r['killed'] else ''}, wall {r['wall_ms']:.0f} ms, "
               f"peak working set {measure.mib(r['peak_ws'])}, fps_mean {fields.get('fps_mean')}, frame_ms_mean "
               f"{fields.get('frame_ms_mean')}, frame_ms_p99 {fields.get('frame_ms_p99')}, gpu_frame_ms_mean "
               f"{fields.get('gpu_frame_ms_mean')}, startup_ms {fields.get('startup_ms')}, ticks {fields.get('ticks')}, "
               f"physics_step_ms_mean {fields.get('physics_step_ms_mean')}, objects {fields.get('objects')}")
    print(summary, flush=True)
    # Filament repeats its arena warnings every frame: keep the distinct lines and how often each came.
    counts = {}
    for line in (r["stdout"] + r["stderr"]).splitlines():
        counts[line] = counts.get(line, 0) + 1
    console = [summary, "", "distinct stdout/stderr lines (count x line):"] + [f"{n} x {l}" for l, n in counts.items()]
    (OUT / f"editor_perf_{tag}.console.txt").write_text("\n".join(console) + "\n", encoding="utf-8", newline="\n")
