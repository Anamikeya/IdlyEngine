"""Milestone 12, slice 2b: what ambient occlusion costs instance sets: the tour of 20,000 pieces of 200 models, with and without.

    python -I run_ambient_occlusion.py <build>/bin <scratch folder> <tag>

Hidden 1920x1080 player runs of the whole tour, as run_instances.py makes them, on and off in turn, twice each. Logs go to
ambient_occlusion/<tag>_<on|off>_<n>.txt beside this folder. Nothing else may run meanwhile.
"""
import os
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parents[1]
ROOT = HERE.parents[3]
os.environ["M12_EVIDENCE"] = str(HERE)
tag = sys.argv[3]
sys.argv = sys.argv[:3]
baseline = ROOT / "docs/evidence/m12-baseline/tools/run_baseline.py"
space = {"__file__": str(baseline), "__name__": "baseline"}
exec(compile(baseline.read_text(encoding="utf-8"), str(baseline), "exec"), space)
scratch = pathlib.Path(sys.argv[2]).resolve()
scratch.mkdir(parents=True, exist_ok=True)
(HERE / "ambient_occlusion").mkdir(exist_ok=True)

for state in ("on", "off"):
    project = scratch / f"occlusion_{state}"
    subprocess.run([sys.executable, "-I", str(ROOT / "tools/district/generate_district.py"), "--pieces", "20000", "--models", "Models", "--tour", "--mode", "instances",
                    "--out", str(project)], check=True, capture_output=True)
    if state == "off":
        scene = project / "district.scene"
        lines = scene.read_text(encoding="utf-8").split("\n")
        at = [i for i, line in enumerate(lines) if line.startswith("ENVIRONMENT ")]
        assert len(at) == 1 and lines[at[0]].split()[-2] == "1"  # ENVIRONMENT ends in <occlusion> <bloom>.
        words = lines[at[0]].split(" ")
        words[-2] = "0"
        lines[at[0]] = " ".join(words)
        scene.write_text("\n".join(lines), encoding="utf-8", newline="\n")
for n in (1, 2):
    for state in ("on", "off"):
        space["timed"]("engine_player.exe", ["--project", scratch / f"occlusion_{state}", "--hidden", "--perf-run", 300, "--perf-ticks", 3600], f"{tag}_{state}_{n}", "ambient_occlusion")
