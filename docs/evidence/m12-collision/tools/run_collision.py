"""Milestone 12, slice 4: 20,000 placed pieces that collide, on one build.

    python -I run_collision.py <build>/bin <scratch folder> [walk|start|tour|editor|dense]...

walk    headless: the player turns 45 degrees at its crossing and walks 10 s towards the houses, with the pieces as sets that
        collide by box, by hull, by mesh and not at all, and as entities, each twice: where it ends, and whether both runs'
        JSON is the same. The same for 200 agents of a horde. Into walk.txt
start   hidden 1920x1080 player runs of 5 s, three of each form: play_start_ms. Into player_1080p/
tour    hidden 1920x1080 player runs of the whole tour, 3,600 ticks, as the checkpoint's: sets that collide by box and the
        same without, without levels and with, in turn. Into player_1080p/. Nothing else may run meanwhile
editor  the hidden editor while a whole set is dragged, and while an instance is. Into editor/
dense   after the review: Play start with 200 models of about 5,000 triangles; the drags again with sets that collide by hull and
        by mesh, and of one of two pieces of a model of about 50,000 triangles, colliders hidden. Into dense/
"""
import json
import os
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parents[1]
ROOT = HERE.parents[2]
os.environ["M12_EVIDENCE"] = str(HERE)
parts = sys.argv[3:] or ["walk", "start", "tour", "editor", "dense"]
sys.argv = sys.argv[:3]
baseline = ROOT / "docs/evidence/m12-baseline/tools/run_baseline.py"
space = {"__file__": str(baseline), "__name__": "baseline"}
exec(compile(baseline.read_text(encoding="utf-8"), str(baseline), "exec"), space)
bin_folder, scratch = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()
scratch.mkdir(parents=True, exist_ok=True)


def district(name, *arguments, collide="box", triangles=None):
    """A generated project; sets collide as `collide` says (the generator writes box)."""
    project = scratch / f"{name}_{collide}"
    if not project.exists():
        subprocess.run([sys.executable, "-I", *([str(ROOT / "tools/district/generate_district.py")] if not triangles else [str(HERE / "tools/dense_district.py"), str(triangles)]), *map(str, arguments), "--out", str(project)], check=True, capture_output=True)
        if collide != "box":
            scene = project / "district.scene"
            lines = scene.read_text(encoding="utf-8").split("\n")
            for i, line in enumerate(lines):
                if line.startswith("INSTANCES "):
                    words = line.split(" ")
                    words[2] = collide
                    lines[i] = " ".join(words)
            scene.write_text("\n".join(lines), encoding="utf-8", newline="\n")
    return project


def headless(project, ticks, given, state):
    ran = subprocess.run([str(bin_folder / "engine_player.exe"), "--headless", str(project), "--ticks", str(ticks), "--state-every", "60", "--state", str(state),
                          *(["--input", str(given)] if given else [])], capture_output=True, text=True, creationflags=space["NO_WINDOW"])
    if ran.returncode:
        sys.exit(ran.stderr)
    return state.read_bytes()


models = ("--pieces", 20000, "--models", "Models")
if "walk" in parts:
    given = scratch / "walk.txt"
    given.write_text("tick 10: look 450 0\ntick 30-630: hold MoveForward\n", encoding="utf-8", newline="\n")
    lines = []
    cases = [("sets", kind, district("walk_sets", *models, "--mode", "instances", collide=kind)) for kind in ("box", "hull", "mesh", "none")]
    cases.append(("entities", "box", district("walk_entities", *models)))
    for form, kind, project in cases:
        one, two = (headless(project, 630, given, scratch / f"walk{n}.json") for n in (1, 2))
        end = json.loads(one.splitlines()[-1])
        player = next(e for e in end["entities"] if e["name"] == "Player")
        lines.append(f"{form}, {kind}: the player ends at {player['position']}; two runs {'identical' if one == two else 'DIFFERENT'}; content problems {end.get('content_problems')}")
        print(lines[-1], flush=True)
    for form in ("instances", "entities"):
        project = district(f"horde_{form}", "--pieces", 20000, "--horde", 200, "--mode", form)
        one, two = (headless(project, 1200, None, scratch / f"horde{n}.json") for n in (1, 2))
        end = json.loads(one.splitlines()[-1])
        lines.append(f"horde, {form}: {end['game']['horde_alive']} alive, {end['game']['counters']['horde_attacks']} attacks, issues {end['issues']}; two runs {'identical' if one == two else 'DIFFERENT'}")
        print(lines[-1], flush=True)
    (HERE / "walk.txt").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
if "start" in parts:
    (HERE / "player_1080p").mkdir(exist_ok=True)
    for again in (1, 2, 3):
        for name, project in (("cubes_box", district("cubes", "--pieces", 20000, "--mode", "instances")), ("models_box", district("walk_sets", *models, "--mode", "instances")),
                              ("models_hull", district("walk_sets", *models, "--mode", "instances", collide="hull")),
                              ("models_mesh", district("walk_sets", *models, "--mode", "instances", collide="mesh")),
                              ("models_none", district("walk_sets", *models, "--mode", "instances", collide="none")), ("models_entities", district("walk_entities", *models))):
            space["timed"]("engine_player.exe", ["--project", project, "--hidden", "--perf-run", 5], f"start_{name}_run{again}", "player_1080p")
if "tour" in parts:
    (HERE / "player_1080p").mkdir(exist_ok=True)
    for again in (1, 2):
        for levels in ("off", "on"):
            for collide in ("none", "box"):
                project = district(f"tour_levels_{levels}", *models, "--mode", "instances", "--tour", *([] if levels == "on" else ["--lod-count", 1]), collide=collide)
                space["timed"]("engine_player.exe", ["--project", project, "--hidden", "--perf-run", 300, "--perf-ticks", 3600], f"tour_levels_{levels}_{collide}_run{again}", "player_1080p")
if "editor" in parts:
    (HERE / "editor").mkdir(exist_ok=True)
    config = scratch / "cfg"
    config.mkdir(exist_ok=True)
    many = district("walk_sets", *models, "--mode", "instances")
    one_set = district("one_set", "--pieces", 20000, "--kinds", 1, "--mode", "instances")
    for name, project, *more in (("drag_set_of_100", many), ("drag_set_of_20000", one_set), ("drag_instance_of_100", many, "--perf-drag-instance", 50),
                                 ("drag_instance_of_20000", one_set, "--perf-drag-instance", 10000)):
        space["timed"]("engine_editor.exe", ["--hidden", "--config-dir", config, "--scene", project / "district.scene", "--perf-run", 10, "--perf-edit",
                                             "--perf-drag", "building_000", *more], name, "editor")
if "dense" in parts:
    (HERE / "dense").mkdir(exist_ok=True)
    config = scratch / "cfg"
    config.mkdir(exist_ok=True)

    def drag(name, project, *more):
        space["timed"]("engine_editor.exe", ["--hidden", "--config-dir", config, "--scene", project / "district.scene", "--perf-run", 5, "--perf-edit",
                                             "--perf-drag", "building_000", *more], name, "dense")
    for again in (1, 2, 3):
        for kind in ("box", "hull", "mesh"):
            space["timed"]("engine_player.exe", ["--project", district("dense", *models, "--mode", "instances", collide=kind, triangles=5000), "--hidden", "--perf-run", 5],
                           f"start_5000_triangles_{kind}_run{again}", "dense")
    for kind in ("hull", "mesh"):
        for name, project in (("454_triangles", district("walk_sets", *models, "--mode", "instances", collide=kind)),
                              ("5000_triangles", district("dense", *models, "--mode", "instances", collide=kind, triangles=5000))):
            drag(f"drag_set_of_100_{name}_{kind}", project)
            drag(f"drag_instance_of_100_{name}_{kind}", project, "--perf-drag-instance", 50)
        big = district("big", "--pieces", 2, "--kinds", 1, "--models", "Models", "--mode", "instances", collide=kind, triangles=50000)
        drag(f"drag_instance_of_2_{kind}", big, "--perf-drag-instance", 1, "--run", "Viewport.ToggleColliders")
