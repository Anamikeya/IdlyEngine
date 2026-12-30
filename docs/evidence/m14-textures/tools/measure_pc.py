#!/usr/bin/env python3
"""The full room on the PC with compressed textures and without (Milestone 14, slice 6b), in the hidden player, one program at a time.

    python -I measure_pc.py <engine_player.exe> <uncompressed .pak> <compressed .pak> [--runs 3] [--wait <minutes>]

Both packs are of tools/room/generate_full_room.py --objects 300 --compressed, packaged with --textures none and --textures bc. Each run
is timed as in ../../m14-baseline/tools/measure_pc.py: single pictures at the ticks 300, 900 and 1800, then the 3,600 tick tour. The
kinds take turns. Logs go to ../logs/pc/, with what the rest of the PC took just before and the most main memory the player used.
"""
import argparse
import ctypes
import importlib.util
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("baseline", HERE.parents[1] / "m14-baseline" / "tools" / "measure_pc.py")
baseline = importlib.util.module_from_spec(spec)
spec.loader.exec_module(baseline)
LOGS = HERE.parent / "logs" / "pc"


def run(player, pack, name, extras, wait):
    log = LOGS / f"{name}.txt"
    before = baseline.quiet(wait)
    ran = subprocess.Popen([str(player), "--pack", str(pack), "--hidden", "--no-dialogs", "--perf-log", str(log)] + extras, creationflags=0x08000000,
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    handle = baseline.kernel.OpenProcess(0x0410, False, ran.pid)
    error = ran.communicate(timeout=600)[1]
    c = baseline.Counters(cb=ctypes.sizeof(baseline.Counters))
    baseline.psapi.GetProcessMemoryInfo(ctypes.c_void_p(handle), ctypes.byref(c), c.cb)
    baseline.kernel.CloseHandle(ctypes.c_void_p(handle))
    if ran.returncode:
        sys.exit(f"{name}: exit {ran.returncode}\n{error}")
    text = log.read_text(encoding="utf-8", errors="replace").replace("\r", "")
    head = (f"# {name}: the rest of the PC took {before:.0f} % of the processor just before; most main memory used {c.peak_working_set / 2 ** 20:.0f} MiB, "
            f"most private memory {c.peak_private / 2 ** 20:.0f} MiB\n")
    log.write_text(head + text, encoding="utf-8", newline="\n")
    print(head, end="")
    for line in text.splitlines():
        if line.startswith(("picture ", "startup") + baseline.WANTED):
            print("   ", line)
    sys.stdout.flush()


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("player", type=pathlib.Path)
    parser.add_argument("uncompressed", type=pathlib.Path)
    parser.add_argument("compressed", type=pathlib.Path)
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--wait", type=float, default=0)
    args = parser.parse_args()
    LOGS.mkdir(parents=True, exist_ok=True)
    for i in range(1, args.runs + 1):
        for kind, pack in (("rgba8", args.uncompressed), ("bc", args.compressed)):
            run(args.player.resolve(), pack.resolve(), f"room_300_{kind}_pictures_{i}", ["--perf-run", "120", "--time-pictures", "300,900,1800"], args.wait)
            run(args.player.resolve(), pack.resolve(), f"room_300_{kind}_tour_{i}", ["--perf-run", "120", "--perf-ticks", "3600"], args.wait)


if __name__ == "__main__":
    main()
