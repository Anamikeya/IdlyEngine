#!/usr/bin/env python3
"""What the interactions cost on the PC with 300 interactive objects (Milestone 14, slice 8a), in the hidden player, one run at a time.

    python -I measure_pc.py <engine_player.exe> <scratch folder> [--runs 3] [--wait <minutes>] [--clocks]

Writes the room (tools/room/generate_full_room.py --objects 300 --interactive) into the scratch folder and plays interactive_300.scene for
3,600 ticks, 60 seconds, as often as asked. The perf logs go to ../logs/pc/, each with what the rest of the PC took just before. The plan's
2.11 allows 0.2 ms a tick: "interactions_ms" is choosing and doing, "interaction_figures" which clips, palms and feet show it.

--clocks is for a player built with clocks.patch (git apply it, build, measure, take it out again with git apply -R): each run is played
twice, with "is there room to put it down?" asked anew every tick as before slice 8a, and as it is now, and beside each perf log goes
what a tick of the chooser is made of (clocks_*_parts.txt).
"""
import argparse
import importlib.util
import os
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("baseline", HERE.parents[1] / "m14-baseline" / "tools" / "measure_pc.py")
baseline = importlib.util.module_from_spec(spec)
spec.loader.exec_module(baseline)
baseline.LOGS = HERE.parent / "logs" / "pc"
baseline.WANTED = ("ticks", "interaction", "script_tick_ms_mean", "gameplay_tick_ms_mean")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("player", type=pathlib.Path)
    parser.add_argument("scratch", type=pathlib.Path)
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--wait", type=float, default=0)
    parser.add_argument("--clocks", action="store_true", help="the player has clocks.patch in it")
    args = parser.parse_args()
    baseline.LOGS.mkdir(parents=True, exist_ok=True)
    room = args.scratch / "interactive_room"
    subprocess.run([sys.executable, "-I", str(baseline.REPO / "tools/room/generate_full_room.py"), "--out", str(room), "--objects", "300", "--interactive"], check=True)
    for i in range(1, args.runs + 1):
        for kind in ("before", "now") if args.clocks else ():
            name = f"clocks_{kind}_{i}"
            os.environ["M14_CLOCKS"] = str(baseline.LOGS / f"{name}_parts.txt")
            os.environ.pop("M14_ASK_EVERY_TICK", None)
            if kind == "before":
                os.environ["M14_ASK_EVERY_TICK"] = "1"
            baseline.run(args.player.resolve(), room.resolve(), "interactive_300.scene", name, ["--perf-run", "120", "--perf-ticks", "3600"], args.wait)
        if args.clocks:
            continue
        baseline.run(args.player.resolve(), room.resolve(), "interactive_300.scene", f"interactive_300_{i}", ["--perf-run", "120", "--perf-ticks", "3600"], args.wait)


if __name__ == "__main__":
    main()
