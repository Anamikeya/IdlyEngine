#!/usr/bin/env python3
"""The full room with compressed textures on the attached phone, line by line of the budget in the plan's 2.11 (Milestone 14, slice 6b).

    python -I measure_phone.py <package's last word> [pictures] [tour] [memory] [home] [--runs 3]     none named: all four, about 40 minutes

The reading and the rules (only from the home screen of an unlocked phone, stops when another app is in front, changes no setting,
presses no key, writes no serial number) are those of ../../m14-baseline/tools/measure_phone.py. It never ran against a phone: since slice 8a
../../m14-phone/tools/phone_run.py measures all of this and more, and ../../m14-phone/README.md says what to install first.
300 objects at scale 0.6 without shadows, as decision 8 has them.

pictures  one picture, three views of the tour                          budget: whole at most 12.7 ms
tour      two laps' 10-second lines and the stops between frames        budget: mean 59 fps, no line under 57, 600 ticks a line
          before the last run the tour goes on for ten minutes (room_300_warm), so all of that run is of a warm phone (criterion 13)
memory    dumpsys meminfo for five minutes, behind another of our games, and back    budget: textures 250 MiB, TOTAL PSS 900 MiB, back within 5 %
home      still_room.scene and still_textures.scene, in which nothing moves, photographed before another of our games takes the window away and
          after: <scene>_before.png and _after.png; how far they are apart is said. Beside them ../pictures/<scene>_pc.png, the PC's captures

Logs and pictures go to ../logs/phone/. Read "memory:" for the textures counted, "slowest frame" for stops, and the times beside
"The autopilot pressed Play" and "First frame after" for the wait.
"""
import argparse
import importlib.util
import pathlib
import subprocess
import sys
import time

HERE = pathlib.Path(__file__).resolve().parent
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("baseline", HERE.parents[1] / "m14-baseline" / "tools" / "measure_phone.py")
baseline = importlib.util.module_from_spec(spec)
spec.loader.exec_module(baseline)
m13 = baseline.m13
baseline.LOGS = HERE.parent / "logs" / "phone"
OTHER = "com.gameengine.physicsshooter"  # Takes our window away as Home does; no key is pressed.
LOOK = ["scale=0.6", "shadows=0"]
STILL = ("still_room", "still_textures")


def run(kind, name, app, amount, scene="room_300.scene"):
    baseline.notes.clear()
    sys.argv = ["measure_phone.py", kind, name, app, str(amount), f"scene={scene}"] + LOOK
    baseline.main()


def photograph(package, file):
    if m13.front() != package:
        raise SystemExit("another app is in front: no picture taken")
    picture = subprocess.run([m13.ADB, "exec-out", "screencap", "-p"], capture_output=True, timeout=40).stdout
    if m13.front() != package:
        raise SystemExit("another app came to the front: the picture is thrown away")
    file.write_bytes(picture)


def home(app, scene):
    """The scene stands still, so both pictures should be the same."""
    files = [baseline.LOGS / f"{scene}_{when}.png" for when in ("before", "after")]
    package, since = m13.start(app, [("scene", f"{scene}.scene"), ("resume", "1")] + [tuple(x.split("=")) for x in LOOK])
    try:
        time.sleep(15)
        photograph(package, files[0])
        m13.sh(f"am start -n {OTHER}/android.app.NativeActivity")
        time.sleep(6)
        m13.sh(f"am force-stop {OTHER}")
        time.sleep(2)
        m13.sh(f"am start -n {package}/android.app.NativeActivity")
        time.sleep(12)
        photograph(package, files[1])
        (baseline.LOGS / f"{scene}.txt").write_text(m13.log_of(since), encoding="utf-8", newline="\n")
    finally:
        m13.sh(f"am force-stop {package}")
    subprocess.run([sys.executable, "-I", str(HERE / "compare_pictures.py")] + [str(file) for file in files], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("app", help="fullroom, or district when built over it")
    parser.add_argument("parts", nargs="*", choices=("pictures", "tour", "memory", "home"), default=[])
    parser.add_argument("--runs", type=int, default=3)
    args = parser.parse_args()
    baseline.LOGS.mkdir(parents=True, exist_ok=True)
    parts = args.parts or ["pictures", "tour", "memory", "home"]
    for i in range(1, args.runs + 1):
        if "tour" in parts and i == args.runs and i > 1:
            run("tour", "room_300_warm", args.app, 600)
        if "pictures" in parts:
            run("pictures", f"room_300_pictures_{i}", args.app, "300,900,1800")
        if "tour" in parts:
            run("tour", f"room_300_tour_{i}", args.app, 120)
        if "memory" in parts:
            run("memory", f"room_300_memory_{i}", args.app, 5 if i == 1 else 1)
    if "home" in parts:
        for scene in STILL:
            home(args.app, scene)


if __name__ == "__main__":
    main()
