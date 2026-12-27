#!/usr/bin/env python3
"""Measures our apps on the attached phone (Milestone 14, slice 0), with the reading done by m13-phone/measure.py.

    python -I measure_phone.py pictures <name> <package's last word> <ticks> [key=value extras...]   single pictures, timed one way
    python -I measure_phone.py tour <name> <word> <seconds> [extras...]                              the 10-second lines of whole laps
    python -I measure_phone.py memory <name> <word> <minutes> [extras...]    dumpsys meminfo at the title, after Play, each minute, in the background and back
    python -I measure_phone.py fill <name> <word> <MiB> [extras...]          the memory test, watched; stops the app at the first sign of trouble

The log goes to logs/<name>.txt beside this script's folder. It starts only from the home screen (or one of our own apps) of an
unlocked phone, stops when another app comes to the front, and always stops our app at its end. It changes no setting, clears no log and
writes no serial number.
"""
import importlib.util
import pathlib
import re
import sys
import time

HERE = pathlib.Path(__file__).resolve().parent
sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location("measure", HERE.parents[1] / "m13-phone" / "measure.py")
m13 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m13)
LOGS = HERE.parent / "logs"
PARTS = r"(TOTAL PSS|TOTAL RSS|TOTAL SWAP PSS|Graphics|Native Heap|GL mtrack|EGL mtrack|Gfx dev|Private Other|Code|System):?\s+(\d+)"
notes = []


def note(text):
    notes.append(text)
    print(text, flush=True)


def meminfo(package):
    """KB by kind. "Graphics" is the App Summary's line, GL and EGL mtrack and Gfx dev its parts."""
    return {k: int(v) for k, v in re.findall(PARTS, m13.sh(f"dumpsys meminfo {package}"))}


def available():
    return int(re.search(r"MemAvailable:\s+(\d+)", m13.sh("cat /proc/meminfo")).group(1)) // 1024


def in_mib(memory):
    return ", ".join(f"{k} {v / 1024:.0f}" for k, v in memory.items() if k in ("TOTAL PSS", "TOTAL RSS", "TOTAL SWAP PSS", "Graphics", "Native Heap", "GL mtrack", "EGL mtrack"))


def wait_for(text, since, seconds, package):
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        if text in m13.log_of(since):
            return True
        front = m13.front()
        if front not in (package, "none") and time.monotonic() > until - seconds + 10:  # The home screen may still be named while it starts.
            note(f"# stopped: {front} is in front")
            return False
        time.sleep(2)
    note(f"# not seen in {seconds} s: {text}")
    return False


def fill(package, since, wanted):
    """Watches the app fill memory: it gives all back itself at the first warning or without its window; here also when little is left."""
    began, most = time.monotonic(), 0
    while time.monotonic() - began < 240:
        if time.monotonic() - began > 10:  # While the app starts it may not run yet, and the home screen still be named.
            if not m13.sh(f"pidof {package}").strip():
                note("# our app is gone: Android closed it")
                return
            if (front := m13.front()) not in (package, "none"):
                note(f"# stopped: {front} is in front")
                return
        log = m13.log_of(since)
        memory, left = meminfo(package), available()
        most = max(most, memory.get("TOTAL PSS", 0))
        note(f"# {time.monotonic() - began:5.1f} s: {in_mib(memory)}; MemAvailable {left} MiB")
        if left < 120:
            note("# stopped from here: under 120 MiB available")
            return
        if "memory test: given back" in log:
            break
        time.sleep(2)
    else:
        note("# stopped: not over in 240 s")
    note(f"# most TOTAL PSS seen: {most / 1024:.0f} MiB of {wanted} wanted")


def main():
    kind, name, app = sys.argv[1:4]
    amount = sys.argv[4]
    extras = [tuple(x.split("=", 1)) for x in sys.argv[5:]]
    if kind == "pictures":
        extras.append(("time_pictures", amount))
    if kind == "memory":
        extras.append(("resume", "1"))
    if kind == "fill":
        extras.append(("fill_memory", amount))
    LOGS.mkdir(exist_ok=True)
    note(f"# {name}: {kind}, {app}, autopilot 1{''.join(f', {k} {v}' for k, v in extras)}")
    note(f"# before: {m13.sensors()[1]}; MemAvailable {available()} MiB")
    package, since = m13.start(app, extras)
    try:
        began = time.monotonic()
        if kind == "pictures":
            wait_for("The pictures are timed", since, 420, package)
        elif kind == "tour":
            rows, wanted = [], 1 + int(float(amount) // 10)
            while len(rows) < wanted and time.monotonic() - began < float(amount) + 90:
                time.sleep(5)
                rows = m13.lines_of(m13.log_of(since))
            note(f"# in front at the end: {m13.front()}")
            note("# the first line after Play left out: " + m13.summary(rows[1:wanted]))
        elif kind == "memory":
            seen = False
            while not seen and time.monotonic() - began < 30:
                memory = meminfo(package)
                seen = "TOTAL PSS" in memory and "The autopilot pressed Play" in m13.log_of(since)
                note(f"# {time.monotonic() - began:5.1f} s, {'after Play' if seen else 'starting'}: {in_mib(memory)}")
            time.sleep(15)
            note(f"# playing, {time.monotonic() - began:.0f} s: {in_mib(meminfo(package))}")
            for minute in range(1, int(float(amount)) + 1):
                time.sleep(max(0, began + 60 * minute - time.monotonic()))
                note(f"# minute {minute}: {in_mib(meminfo(package))}; {m13.sensors()[1]}")
                if m13.front() != package:
                    note("# stopped: another app is in front")
                    return
            # As after Home: another of our games over it, which takes our window away the same way; no key is pressed.
            other = "com.gameengine.physicsshooter"
            m13.sh(f"am start -n {other}/android.app.NativeActivity")
            time.sleep(6)
            note(f"# in the background, 6 s: {in_mib(meminfo(package))}; in front: {m13.front()}")
            m13.sh(f"am force-stop {other}")
            time.sleep(2)
            m13.sh(f"am start -n {package}/android.app.NativeActivity")
            time.sleep(12)
            note(f"# back in front, 12 s: {in_mib(meminfo(package))}; in front: {m13.front()}")
            time.sleep(12)
            note(f"# back in front, 24 s: {in_mib(meminfo(package))}")
        elif kind == "fill":
            fill(package, since, amount)
        note(f"# after: {m13.sensors()[1]}; MemAvailable {available()} MiB")
    finally:
        text = m13.log_of(since)
        m13.sh(f"am force-stop {package}")
        for line in text.splitlines():
            if any(x in line for x in ("picture ", "outline adds", "memory", "Compressed", "fps;", "low on", "esumed")):
                print("   ", re.sub(r"^.*GameEngine: ", "", line)[:260])
        (LOGS / f"{name}.txt").write_text("\n".join(notes) + "\n" + text, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
