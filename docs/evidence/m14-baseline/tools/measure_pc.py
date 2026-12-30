#!/usr/bin/env python3
"""The full room on the PC (Milestone 14, slice 0): memory, load time and picture times, in the hidden player.

    python -I measure_pc.py <engine_player.exe> <scratch folder> [--runs 3] [--wait <minutes>] [--name <prefix>]

Generates the room with the sizes of the plan's 2.10 into the scratch folder, then runs 100, 200 and 300 objects and Third Person,
each `--runs` times, one program at a time: first with --time-pictures, then the whole 3,600 tick tour with --perf-ticks. The perf
logs go to logs/ beside this script's folder. Before each run it waits, up to --wait minutes, until the other programs take under a
fifth of the processor, and writes down what they took. It stops nothing and shows no window.
"""
import argparse
import ctypes
import pathlib
import subprocess
import sys
import time

REPO = pathlib.Path(__file__).resolve().parents[4]
LOGS = pathlib.Path(__file__).resolve().parents[1] / "logs"
kernel, psapi = ctypes.windll.kernel32, ctypes.windll.psapi
kernel.OpenProcess.restype = ctypes.c_void_p
WANTED = ("play_start_ms", "play_first_frame_ms", "gpu_texture_bytes", "gpu_mesh_bytes", "gpu_target_bytes", "gpu_other_bytes", "decoded_asset_bytes", "frame_ms_mean",
          "frame_ms_p95", "frame_ms_p99", "frame_ms_max", "cpu_frame_ms_mean", "gpu_frame_ms_mean", "texture_formats")


class Counters(ctypes.Structure):
    _fields_ = [("cb", ctypes.c_ulong), ("faults", ctypes.c_ulong)] + [(n, ctypes.c_size_t) for n in (
        "peak_working_set", "working_set", "a", "b", "c", "d", "private", "peak_private")]


def times():
    idle, system, user = (ctypes.c_ulonglong() for _ in range(3))
    kernel.GetSystemTimes(ctypes.byref(idle), ctypes.byref(system), ctypes.byref(user))
    return idle.value, system.value + user.value


def load(seconds=3):
    a = times()
    time.sleep(seconds)
    b = times()
    return 100 * (1 - (b[0] - a[0]) / max(b[1] - a[1], 1))


def quiet(minutes):
    until = time.monotonic() + 60 * minutes
    while (now := load()) > 20 and time.monotonic() < until:
        time.sleep(5)
    return now


def run(player, project, scene, name, extras, wait):
    settings = project / "Game.project"
    if scene:
        others = "".join(f'package_scene "{x.name}"\n' for x in sorted(project.glob("*.scene")) if x.name != scene)
        settings.write_text(f'ENGINE_PROJECT 1\nname "Full Room"\nstart_scene "{scene}"\n{others}', encoding="utf-8", newline="\n")
    log = LOGS / f"{name}.txt"
    before = quiet(wait)
    began = time.monotonic()
    ran = subprocess.Popen([str(player), "--project", str(project), "--hidden", "--no-dialogs", "--perf-log", str(log)] + extras, creationflags=0x08000000,
                           stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    handle = kernel.OpenProcess(0x0410, False, ran.pid)
    error = ran.communicate(timeout=600)[1]
    c = Counters(cb=ctypes.sizeof(Counters))
    psapi.GetProcessMemoryInfo(ctypes.c_void_p(handle), ctypes.byref(c), c.cb)
    kernel.CloseHandle(ctypes.c_void_p(handle))
    if ran.returncode:
        sys.exit(f"{name}: exit {ran.returncode}\n{error}")
    text = log.read_text(encoding="utf-8", errors="replace")
    head = (f"# {name}: the rest of the PC took {before:.0f} % of the processor just before; {time.monotonic() - began:.1f} s in all; most main memory used "
            f"{c.peak_working_set / 2 ** 20:.0f} MiB, most private memory {c.peak_private / 2 ** 20:.0f} MiB\n")
    log.write_text(head + text.replace("\r", ""), encoding="utf-8", newline="\n")
    print(head, end="")
    for line in text.splitlines():
        if line.startswith(("picture ",) + WANTED):
            print("   ", line)
    sys.stdout.flush()


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("player", type=pathlib.Path)
    parser.add_argument("scratch", type=pathlib.Path)
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--wait", type=float, default=0)
    parser.add_argument("--name", default="pc")
    args = parser.parse_args()
    LOGS.mkdir(exist_ok=True)
    room = args.scratch / "full_room"
    subprocess.run([sys.executable, "-I", str(REPO / "tools/room/generate_full_room.py"), "--out", str(room)], check=True)
    third = REPO / "Templates/ThirdPerson/Project"
    for i in range(1, args.runs + 1):
        for project, scene, short in ((room, "room_100.scene", "room_100"), (room, "room_200.scene", "room_200"), (room, "room_300.scene", "room_300"), (third, None, "third_person")):
            ticks = "300,900,1800" if project == room else "300"
            run(args.player.resolve(), project, scene, f"{args.name}_{short}_pictures_{i}", ["--perf-run", "120", "--time-pictures", ticks], args.wait)
        run(args.player.resolve(), room, "room_300.scene", f"{args.name}_room_300_tour_{i}", ["--perf-run", "120", "--perf-ticks", "3600"], args.wait)


if __name__ == "__main__":
    main()
