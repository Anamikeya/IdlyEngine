"""Milestone 12, slice 1b: the runs of this folder, on the build before the slice and the one with it.

    python -I measure.py <bin before> <bin after> <scratch folder with the districts>

The districts, made with tools/district/generate_district.py --pieces 20000 --out <scratch>/<name>: cubes_20000;
models_20000_tour_horde (--models Models --tour --horde 500). No window is shown. Before each run the CPU's use by
everything else is read, and over 15 % it waits up to a minute.
"""
import ctypes
import hashlib
import pathlib
import subprocess
import sys
import time

BINS = {"before": pathlib.Path(sys.argv[1]).resolve(), "after": pathlib.Path(sys.argv[2]).resolve()}
SCRATCH = pathlib.Path(sys.argv[3]).resolve()
HERE = pathlib.Path(__file__).resolve().parents[1]


def cpu_use(seconds=1.0):
    def times():
        idle, kernel, user = (ctypes.c_ulonglong() for _ in range(3))
        ctypes.windll.kernel32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user))
        return idle.value, kernel.value + user.value
    idle, total = times()
    time.sleep(seconds)
    idle_after, total_after = times()
    return 100 * (1 - (idle_after - idle) / max(total_after - total, 1))


def timed(which, program, arguments, folder, name):
    for _ in range(30):
        use = cpu_use()
        if use <= 15:
            break
        time.sleep(1)
    log = HERE / folder / f"{name}_{which}.txt"
    log.unlink(missing_ok=True)
    ran = subprocess.run([str(a) for a in [BINS[which] / program, *arguments, "--perf-log", log]], cwd=BINS[which], capture_output=True, text=True, creationflags=0x08000000)
    if ran.returncode:
        sys.exit(f"{name}: exit {ran.returncode}\n{ran.stderr}")
    text = log.read_bytes().replace(b"\r\n", b"\n").decode("utf-8")
    text += (f"command {program} {' '.join(str(a).replace(str(SCRATCH), '<scratch>') for a in arguments)}\ncpu_use_before_percent {use:.1f}\n"
             f"program_sha256 {hashlib.sha256((BINS[which] / program).read_bytes()).hexdigest()}\n")
    log.write_bytes(text.encode("utf-8"))
    got = dict(line.split(" ", 1) for line in text.splitlines() if " " in line)
    keys = [k for k in got if k in ("fps_mean", "frame_ms_mean", "frame_ms_p95", "cpu_frame_ms_mean", "ticks", "play_start_ms") or "physics" in k or "other_tick" in k]
    print(f"{name} {which}: " + ", ".join(f"{k} {got[k]}" for k in keys), flush=True)


district = SCRATCH / "cubes_20000" / "district.scene"
pieces = [line for line in district.read_text(encoding="utf-8").splitlines() if line.startswith("ENTITY ")]
dragged = pieces[len(pieces) // 2].split('"')[1]
config = SCRATCH / "cfg"
config.mkdir(exist_ok=True)
editor = ["--hidden", "--config-dir", config, "--scene", district, "--perf-run"]
for which in BINS:
    timed(which, "engine_player.exe", ["--project", SCRATCH / "cubes_20000", "--hidden", "--perf-run", 20], "player_1080p", "cubes_20000_standing")
    timed(which, "engine_player.exe", ["--project", SCRATCH / "models_20000_tour_horde", "--hidden", "--perf-run", 300, "--perf-ticks", 3600], "player_1080p", "models_20000_tour_horde500")
    timed(which, "engine_editor.exe", [*editor, 10, "--perf-edit"], "editor", "edit_20000")
    timed(which, "engine_editor.exe", [*editor, 10, "--perf-edit", "--perf-drag", dragged], "editor", "edit_20000_drag")
    timed(which, "engine_editor.exe", [*editor, 20], "editor", "play_20000")
