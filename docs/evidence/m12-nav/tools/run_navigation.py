"""Milestone 12, slice 6: the full target and the horde's steps on the generated district, on one build.

    python -I run_navigation.py <build>/bin <scratch folder> [tour|start|twice]...

tour    hidden 1920x1080 player runs of the whole tour, 3,600 ticks: 20,000 pieces of 200 models as sets with levels of
        detail, colliding by box, and 500 agents: with horde_navigation three times and without it twice, in turn. Then once
        each without levels, and with navigation and pieces colliding by hull and by mesh. Into player_1080p/. Nothing
        else may run meanwhile
start   the same district standing, 5 s: play_start_ms with navigation, by box, hull and mesh, three runs each
        Both wait for 10 s of quiet, look at the PC's CPU use once a second while the player runs, and run again when other
        programs disturbed it: when over 3 s were above 45 % (a tour alone takes 15 to 25 %)
twice   headless: the same districts for 3,600 ticks, twice each: whether the JSON is the same. Into twice.txt
"""
import hashlib
import json
import os
import pathlib
import subprocess
import sys
import threading
import time

HERE = pathlib.Path(__file__).resolve().parents[1]
ROOT = HERE.parents[2]
os.environ["M12_EVIDENCE"] = str(HERE)
parts = sys.argv[3:] or ["tour", "start", "twice"]
sys.argv = sys.argv[:3]
baseline = ROOT / "docs/evidence/m12-baseline/tools/run_baseline.py"
space = {"__file__": str(baseline), "__name__": "baseline"}
exec(compile(baseline.read_text(encoding="utf-8"), str(baseline), "exec"), space)
bin_folder, scratch = pathlib.Path(sys.argv[1]).resolve(), pathlib.Path(sys.argv[2]).resolve()
scratch.mkdir(parents=True, exist_ok=True)


def district(navigation, collide="box", *more):
    """The generated project; sets collide as `collide` says (the generator writes box)."""
    project = scratch / "_".join(["nav" if navigation else "whole", collide, *(str(m).strip("-") for m in more)])
    if not project.exists():
        subprocess.run([sys.executable, "-I", str(ROOT / "tools/district/generate_district.py"), "--pieces", "20000", "--models", "Models", "--mode", "instances", "--tour",
                        "--horde", "500", *(["--navigation"] if navigation else []), *map(str, more), "--out", str(project)], check=True, capture_output=True)
        scene = project / "district.scene"
        lines = scene.read_text(encoding="utf-8").split("\n")
        for i, line in enumerate(lines):
            if line.startswith("INSTANCES "):
                words = line.split(" ")
                words[2] = collide
                lines[i] = " ".join(words)
        scene.write_text("\n".join(lines), encoding="utf-8", newline="\n")
    return project


def undisturbed(arguments, name):
    for again in range(10):
        still = 0
        for _ in range(900):
            still = still + 1 if space["cpu_use"]() <= 13 else 0
            if still >= 10:
                break
        used, ended = [], threading.Event()

        def look():
            while not ended.is_set():
                used.append(space["cpu_use"]())

        looking = threading.Thread(target=look)
        looking.start()
        try:
            space["timed"]("engine_player.exe", arguments, name, "player_1080p")
        finally:
            ended.set()
            looking.join()
        busy = sum(u > 45 for u in used)
        with open(HERE / "player_1080p" / f"{name}.txt", "a", encoding="utf-8", newline="\n") as out:
            out.write(f"cpu_use_while_running_percent {sum(used) / len(used):.1f}\nseconds_over_45_percent {busy}\n")
        if busy <= 3:
            return
        print(f"   disturbed: {busy} of {len(used)} s over 45 % of the CPU; again", flush=True)
    sys.exit(f"{name}: never undisturbed")


def tour(name, project):
    undisturbed(["--project", project, "--hidden", "--perf-run", 300, "--perf-ticks", 3600], name)
    got = space["fields"](HERE / "player_1080p" / f"{name}.txt")
    print("   " + ", ".join(f"{k} {float(got[k]):.3f}" for k in ("frame_ms_max", "slowest_frame_update_ms", "gameplay_tick_ms_mean", "horde_step_ms_mean", "horde_step_ms_max", "horde_navigation_ms_mean", "horde_navigation_ms_max")), flush=True)


(HERE / "player_1080p").mkdir(exist_ok=True)
if "tour" in parts:
    for again in (1, 2, 3):
        tour(f"tour_navigation_run{again}", district(True))
        if again < 3:
            tour(f"tour_whole_field_run{again}", district(False))
    tour("tour_navigation_levels_off", district(True, "box", "--lod-count", 1))
    tour("tour_whole_field_levels_off", district(False, "box", "--lod-count", 1))
    for kind in ("hull", "mesh"):
        tour(f"tour_navigation_{kind}", district(True, kind))
if "start" in parts:
    for again in (1, 2, 3):
        for kind in ("box", "hull", "mesh"):
            undisturbed(["--project", district(True, kind), "--hidden", "--perf-run", 5], f"start_navigation_{kind}_run{again}")
if "twice" in parts:
    lines = []
    for navigation in (True, False):
        for kind in ("box", "hull", "mesh") if navigation else ("box",):
            project, both = district(navigation, kind), []
            for again in (1, 2):
                state = scratch / f"twice{again}.json"
                ran = subprocess.run([str(bin_folder / "engine_player.exe"), "--headless", str(project), "--ticks", "3600", "--state-every", "60", "--state", str(state)],
                                     capture_output=True, text=True, creationflags=space["NO_WINDOW"])
                if ran.returncode:
                    sys.exit(ran.stderr)
                both.append(state.read_bytes())
            end = json.loads(both[0].splitlines()[-1])
            lines.append(f"{'horde_navigation' if navigation else 'whole field'}, {kind}: 3,600 ticks twice, {'IDENTICAL' if both[0] == both[1] else 'DIFFERENT'}, "
                         f"{len(both[0])} bytes, sha256 {hashlib.sha256(both[0]).hexdigest()}; {end['game']['horde_alive']} alive, {end['game']['counters']['horde_attacks']} attacks, issues {end['issues']}")
            print(lines[-1], flush=True)
    (HERE / "twice.txt").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
