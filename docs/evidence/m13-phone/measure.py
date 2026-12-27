#!/usr/bin/env python3
"""Runs our apps on the attached phone and reads what they log (Milestone 13, slice 4).

    python -I measure.py run <name> <app> [seconds of play lines, default 60: one tour] [key=value extras...]
    python -I measure.py heat <name> <app> <minutes>          one line a minute; stops at 45 C
    python -I measure.py memory <name> <app> <seconds>        dumpsys meminfo as often as it answers

<app> is district, thirdperson or physicsshooter. Every run starts with autopilot 1, as the phone refuses touches sent by adb.
The log goes to logs/<name>.txt beside this file. It starts only from the home screen of an unlocked phone, stops when another
app comes to the front, and always stops our app at its end. It changes no setting, and clears no log.
"""
import datetime
import os
import pathlib
import re
import subprocess
import sys
import time

ADB = os.path.join(os.environ["LOCALAPPDATA"], "Android", "Sdk", "platform-tools", "adb.exe")
LOGS = pathlib.Path(__file__).resolve().parent / "logs"
FPS = re.compile(r"([\d.]+) fps; .*slowest frame (\d+); (\d+) ticks in ([\d.]+) s; (\d+) agents;.*?(?:GPU ([\d.]+) ms|not known)")
SENSORS = ("dumpsys battery | grep -E 'level:|temperature:|powered: true' | grep -v Capacity; dumpsys thermalservice | grep -m1 'Thermal Status'; "
           "for c in 0 6; do cat /sys/devices/system/cpu/cpu$c/cpufreq/scaling_cur_freq; done")


def sh(command, timeout=40):
    return subprocess.run([ADB, "shell", command], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=timeout).stdout.replace("\r", "")


def front():
    found = re.search(r"mCurrentFocus=.*?u0 ([\w.]+)", sh("dumpsys window | grep mCurrentFocus"))
    return found.group(1) if found else "none"


def sensors():
    """Battery's temperature in C, and a line for the log."""
    text = sh(SENSORS)
    temperature = int(re.search(r"temperature: (\d+)", text).group(1)) / 10
    level = re.search(r"level: (\d+)", text).group(1)
    status = re.search(r"Thermal Status: (\d+)", text)
    clocks = [int(x) // 1000 for x in re.findall(r"^(\d{5,8})$", text, re.M)]
    power = "plugged in" if "powered: true" in text else "on battery"
    return temperature, f"battery {temperature:.1f} C, {level} %, {power}, thermal status {status.group(1) if status else '?'}, cpu0 and cpu6 at {clocks} MHz"


def start(app, extras):
    package = f"com.gameengine.{app}"
    awake = "mWakefulness=Awake" in sh("dumpsys power | grep mWakefulness=")
    locked = "isKeyguardShowing=true" in sh("dumpsys window | grep isKeyguardShowing")
    before = front()
    if not awake or locked or not (before.startswith("com.gameengine.") or before in ("com.miui.home",)):
        raise SystemExit(f"The phone is not free: awake {awake}, locked {locked}, in front {before}")
    sh(f"am force-stop {package}")
    since = sh("date '+%m-%d %H:%M:%S.000'").strip()
    words = "".join(f" --es {k} {v}" for k, v in extras)
    sh(f"am start -n {package}/android.app.NativeActivity --es autopilot 1{words}")
    return package, since


def log_of(since):
    return subprocess.run([ADB, "logcat", "-d", "-s", "GameEngine", "-T", since], capture_output=True, text=True, encoding="utf-8", errors="replace").stdout.replace("\r", "")


def lines_of(text):
    """The fps lines after Play: (fps, slowest ms, ticks, agents, GPU ms or None)."""
    at = text.find("The autopilot pressed Play")
    return [] if at < 0 else [(float(a), int(b), int(c), int(e), float(f) if f else None) for a, b, c, d, e, f in FPS.findall(text[at:])]


def summary(rows):
    fps = [r[0] for r in rows]
    gpu = [r[4] for r in rows if r[4] is not None]
    return (f"{len(rows)} lines: mean {sum(fps) / len(fps):.1f} fps, lowest {min(fps):.1f}, slowest frame {max(r[1] for r in rows)} ms, ticks {min(r[2] for r in rows)} to "
            f"{max(r[2] for r in rows)}, GPU {min(gpu):.0f} to {max(gpu):.0f} ms, agents {min(r[3] for r in rows)} to {max(r[3] for r in rows)}" if gpu else f"{len(rows)} lines: mean {sum(fps) / len(fps):.1f} fps")


def main():
    kind, name, app = sys.argv[1:4]
    rest = sys.argv[4:]
    extras = [tuple(x.split("=", 1)) for x in rest if "=" in x]
    amount = float(next((x for x in rest if "=" not in x), 60))
    LOGS.mkdir(exist_ok=True)
    notes = []

    def note(text):
        notes.append(text)
        print(text, flush=True)

    note(f"# {name}: {app}, autopilot 1{''.join(f', {k} {v}' for k, v in extras)}; {datetime.date.today()}")
    note("# before: " + sensors()[1])
    package, since = start(app, extras)
    try:
        began = time.monotonic()
        if kind == "run":
            wanted = 1 + int(amount // 10)
            while time.monotonic() - began < amount + 60:
                time.sleep(5)
                if len(lines_of(log_of(since))) >= wanted:
                    break
            note(f"# in front at the end: {front()}")
            rows = lines_of(log_of(since))[1:wanted]
            note("# after: " + sensors()[1])
            note("# the first line after Play left out: " + summary(rows))
        elif kind == "heat":
            for minute in range(1, int(amount) + 1):
                while time.monotonic() - began < 60 * minute + 5:
                    time.sleep(5)
                rows = lines_of(log_of(since))
                now = rows[1:6] if minute == 1 else rows[-6:]
                temperature, text = sensors()
                note(f"# minute {minute}: {summary(now)}; {text}")
                if front() != package:
                    note("# stopped: another app is in front")
                    break
                if temperature >= 45:
                    note("# stopped: 45 C")
                    break
        elif kind == "memory":
            most, samples = {}, 0
            while time.monotonic() - began < amount:
                text = sh(f"dumpsys meminfo {package}")
                now = {k: int(v) for k, v in re.findall(r"(TOTAL PSS|TOTAL RSS|TOTAL SWAP PSS|Graphics|Native Heap):\s+(\d+)", text)}
                if "TOTAL PSS" in now:
                    most = {k: max(v, most.get(k, 0)) for k, v in now.items()}
                    samples += 1
                    if samples % 10 == 1:
                        note(f"# {time.monotonic() - began:5.1f} s {now}")
            note(f"# most seen in {samples} samples, in KB: {most}")
            note(f"# in front at the end: {front()}")
    finally:
        text = log_of(since)
        sh(f"am force-stop {package}")
        (LOGS / f"{name}.txt").write_text("\n".join(notes) + "\n" + text, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
