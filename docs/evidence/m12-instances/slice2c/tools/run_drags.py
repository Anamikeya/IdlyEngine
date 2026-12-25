"""Milestone 12, slice 2c: what editing instance sets costs, in the hidden editor on 20,000 pieces.

    python -I run_drags.py <build>/bin <scratch folder>

Three districts of 20,000 pieces as instance sets: 200 kinds of cube, 200 models, and one kind, so one set of 20,000. On
each, 10 s of editing with nothing dragged, with one instance dragged a little every frame as the gizmo does, and with a
whole set dragged; the instance's three times. Logs go to editor/ beside this folder, their numbers to drags.txt. The method
(`timed`) is docs/evidence/m12-baseline/tools/run_baseline.py's. Nothing else may run meanwhile. No window is shown.
"""
import os
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parents[1]
ROOT = HERE.parents[3]
os.environ["M12_EVIDENCE"] = str(HERE)
baseline = ROOT / "docs/evidence/m12-baseline/tools/run_baseline.py"
space = {"__file__": str(baseline), "__name__": "baseline"}
exec(compile(baseline.read_text(encoding="utf-8"), str(baseline), "exec"), space)
scratch = pathlib.Path(sys.argv[2]).resolve()
config = scratch / "cfg"
config.mkdir(parents=True, exist_ok=True)
(HERE / "editor").mkdir(exist_ok=True)

DISTRICTS = {"cubes_200_sets": [], "models_200_sets": ["--models", "Models"], "cubes_1_set": ["--kinds", 1]}
KEYS = ("cpu_frame_ms_mean", "cpu_frame_ms_p99", "frame_ms_mean", "gpu_frame_ms_mean", "drag_update_ms_mean", "title_ms_mean", "drag_updates", "select_ms", "drag_begin_ms",
        "drag_release_ms", "pick_ms_mean")
table = ["scene and run | " + " | ".join(KEYS)]


def middle_set(scene):
    """The name and size of the largest set."""
    names, sizes = {}, {}
    for line in scene.read_text(encoding="utf-8").splitlines():
        words = line.split()
        if line.startswith("ENTITY "):
            names[words[1]] = line.split('"')[1]
        elif line.startswith("INSTANCES "):
            sizes[words[1]] = int(words[4])
    largest = max(sizes, key=sizes.get)
    return names[largest], sizes[largest]


for name, arguments in DISTRICTS.items():
    project = scratch / name
    subprocess.run([sys.executable, "-I", str(ROOT / "tools/district/generate_district.py"), "--pieces", "20000", "--mode", "instances", *map(str, arguments), "--out", str(project)],
                   check=True, capture_output=True)
    dragged, size = middle_set(project / "district.scene")
    table.append(f"{name}: dragged {dragged}, a set of {size}")
    one = ["--perf-drag", dragged, "--perf-drag-instance", size // 2]
    for run, more in (("idle", []), ("instance_1", one), ("instance_2", one), ("instance_3", one), ("whole_set", ["--perf-drag", dragged])):
        space["timed"]("engine_editor.exe", ["--hidden", "--config-dir", config, "--scene", project / "district.scene", "--perf-run", 10, "--perf-edit", *more], f"{name}_{run}", "editor")
        got = space["fields"](HERE / "editor" / f"{name}_{run}.txt")
        table.append(f"{name} {run} | " + " | ".join(f"{float(got[k]):.3f}" if k in got else "-" for k in KEYS))
(HERE / "drags.txt").write_text("\n".join(table) + "\n", encoding="utf-8", newline="\n")
