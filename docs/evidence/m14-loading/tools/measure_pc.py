#!/usr/bin/env python3
"""How long each picture stands while a game loads (Milestone 14, slice 6c), in the hidden player at 1080p, one program at a time.

    python -I measure_pc.py <engine_player.exe> <name>=<.pak or project folder>... [--runs 20] [--wait <minutes>]

Each run starts the game, loads it, plays 60 ticks and ends. The games take turns. What the player wrote (its loading_ lines, which hold
every picture's time, and its log's "Loaded ..." line) goes to ../logs/pc_<name>.txt, a run after the other, with what the rest of the PC
took just before. The table at the end is what README.md has.
"""
import argparse
import importlib.util
import pathlib
import shutil
import statistics
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("baseline", HERE.parents[1] / "m14-baseline" / "tools" / "measure_pc.py")
baseline = importlib.util.module_from_spec(spec)
spec.loader.exec_module(baseline)


def run(player, game, scratch, wait):
    before = baseline.quiet(wait)
    shutil.rmtree(scratch, ignore_errors=True)
    scratch.mkdir(parents=True)
    perf = scratch / "perf.txt"
    ran = subprocess.run([str(player), "--pack" if game.is_file() else "--project", str(game), "--user-dir", str(scratch / "user"), "--hidden", "--no-dialogs",
                          "--perf-run", "60", "--perf-ticks", "60", "--perf-log", str(perf)], creationflags=0x08000000, capture_output=True, text=True, timeout=120)
    if ran.returncode:
        sys.exit(f"{game}: exit {ran.returncode}\n{ran.stderr}")
    lines = [line for line in perf.read_text(encoding="utf-8").splitlines() if line.startswith(("startup_ms", "loading_"))]
    said = [line for log in (scratch / "user").rglob("*.log") for line in log.read_text(encoding="utf-8").splitlines() if " Loaded " in line]
    return before, lines, said


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("player", type=pathlib.Path)
    parser.add_argument("games", nargs="+")
    parser.add_argument("--runs", type=int, default=20)
    parser.add_argument("--wait", type=float, default=0)
    args = parser.parse_args()
    games = [(name, pathlib.Path(where).resolve()) for name, where in (game.split("=", 1) for game in args.games)]
    found = {name: [] for name, _ in games}
    (HERE.parent / "logs").mkdir(exist_ok=True)
    logs = {name: open(HERE.parent / "logs" / f"pc_{name}.txt", "w", encoding="utf-8", newline="\n") for name, _ in games}
    with tempfile.TemporaryDirectory(prefix="m14-loading-") as folder:
        for i in range(1, args.runs + 1):
            for name, where in games:
                before, lines, said = run(args.player.resolve(), where, pathlib.Path(folder) / "run", args.wait)
                logs[name].write(f"# run {i}: the rest of the PC took {before:.0f} % of the processor just before\n" + "\n".join(lines + said) + "\n")
                logs[name].flush()
                found[name].append((before, dict(line.split(" ", 1) for line in lines)))
    print("| Game | Runs | First picture, ms | The game's first, ms | Longest picture, ms: median, most | Runs over 100 ms | Rest of the PC, % |\n|---|---|---|---|---|---|---|")
    for name, runs in found.items():
        of = lambda key: [float(fields[key]) for _, fields in runs]
        longest = of("loading_longest_ms")
        print(f"| {name} | {len(runs)} | {statistics.median(of('loading_first_picture_ms')):.0f} | {statistics.median(of('loading_game_picture_ms')):.0f} | "
              f"{statistics.median(longest):.0f}, {max(longest):.0f} | {sum(value > 100 for value in longest)} | {min(b for b, _ in runs):.0f} to {max(b for b, _ in runs):.0f} |")


if __name__ == "__main__":
    main()
