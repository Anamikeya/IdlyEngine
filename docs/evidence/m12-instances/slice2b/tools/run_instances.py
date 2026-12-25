"""Milestone 12, slice 2b: the baseline's player runs with the pieces as instance sets, and as entities, on one build.

    python -I run_instances.py <build>/bin <scratch folder> [instances|entities|editor]...

The same districts, tour and method as docs/evidence/m12-baseline/tools/run_baseline.py (whose `timed` this uses): hidden
1920x1080 player runs, 20 s standing, and the whole tour of 3,600 ticks. Logs go to player_1080p/ beside this folder, what
Filament said of its arenas to arena_messages.txt. "editor" is the hidden editor on the 20,000 models as sets, 20 s of Play and
10 s of editing, into editor/; Filament's words are among those of the player's runs. Nothing else may run meanwhile.
"""
import os
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parents[1]
ROOT = HERE.parents[3]
os.environ["M12_EVIDENCE"] = str(HERE)
forms = sys.argv[3:] or ["instances", "entities", "editor"]
sys.argv = sys.argv[:3]
baseline = ROOT / "docs/evidence/m12-baseline/tools/run_baseline.py"
space = {"__file__": str(baseline), "__name__": "baseline"}
exec(compile(baseline.read_text(encoding="utf-8"), str(baseline), "exec"), space)
scratch = pathlib.Path(sys.argv[2]).resolve()
scratch.mkdir(parents=True, exist_ok=True)
(HERE / "player_1080p").mkdir(exist_ok=True)

SIZES = (1000, 5000, 10000, 20000)
WHAT = {f"cubes_{n}_standing": ["--pieces", n] for n in SIZES}
WHAT |= {f"cubes_{n}_tour": ["--pieces", n, "--tour"] for n in SIZES}
WHAT |= {"models_20000_tour": ["--pieces", 20000, "--models", "Models", "--tour"],
         "models_20000_tour_horde500": ["--pieces", 20000, "--models", "Models", "--tour", "--horde", 500]}
said = []
for form in forms:
    if form == "editor":
        continue
    for name, arguments in WHAT.items():
        project = scratch / f"{form}_{name}"
        made = subprocess.run([sys.executable, "-I", str(ROOT / "tools/district/generate_district.py"), *map(str, arguments), "--mode", form, "--out", str(project)],
                              check=True, capture_output=True, text=True)
        said.append(f"{form}_{name}:\n{made.stdout.replace(str(scratch), '<scratch>')}")
        run = ["--perf-run", 20] if name.endswith("standing") else ["--perf-run", 300, "--perf-ticks", 3600]
        space["timed"]("engine_player.exe", ["--project", project, "--hidden", *run], f"{form}_{name}", "player_1080p")
    (HERE / f"districts_{form}.txt").write_text("\n".join(said), encoding="utf-8", newline="\n")
    said.clear()
if "editor" in forms:
    (HERE / "editor").mkdir(exist_ok=True)
    project, config = scratch / "editor_models_20000", scratch / "cfg"
    config.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-I", str(ROOT / "tools/district/generate_district.py"), "--pieces", "20000", "--models", "Models", "--mode", "instances", "--out", str(project)],
                   check=True, capture_output=True)
    for name, more in (("play", [20]), ("edit", [10, "--perf-edit"])):
        space["timed"]("engine_editor.exe", ["--hidden", "--config-dir", config, "--scene", project / "district.scene", "--perf-run", *more], f"instances_models_20000_{name}", "editor")
space["arena"]()
