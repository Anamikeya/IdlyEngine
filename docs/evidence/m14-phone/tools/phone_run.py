#!/usr/bin/env python3
"""Everything of Milestone 14 that waits for the phone, in one go (slice 8a). ../README.md says what to do before and after.

    python -I phone_run.py                      every line not done yet, in order; start it again after a stop and it goes on where it was
    python -I phone_run.py --list               the lines, and which are done
    python -I phone_run.py --check              looks at the phone and says what is on it; starts and changes nothing
    python -I phone_run.py --only <line>...     these lines, also when they are done
    python -I phone_run.py --say <line> met|missed "<what the person said>"      for the lines only a person can judge

Results are kept in ../results.json and written into the table of ../README.md after each line; logs and pictures go to ../logs/.
An APK built again since it was installed is installed again, and what was measured with the one before is measured again.

The rules: it starts only on an awake, unlocked phone with the home screen or one of our games in front, and stops when another app comes
to the front. It installs and starts only com.gameengine.* apps, removes none, presses no key, changes no setting and unlocks nothing. A
picture is taken only while our own game is in front, before and after. The phone's name on adb, which can be its address, is taken out
of whatever is written. How things are read is m13-phone/measure.py and m14-baseline/tools/measure_phone.py, which have run on the phone.
"""
import argparse
import datetime
import hashlib
import importlib.util
import json
import os
import pathlib
import re
import subprocess
import sys
import time

HERE = pathlib.Path(__file__).resolve().parent
REPO = HERE.parents[3]
sys.dont_write_bytecode = True


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


baseline = load("baseline", REPO / "docs/evidence/m14-baseline/tools/measure_phone.py")
m13 = baseline.m13
pictures = load("compare_pictures", REPO / "docs/evidence/m14-textures/tools/compare_pictures.py")
OUT = HERE.parent  # The tests put another folder here.
APKS = REPO / "build-m8-android-arm64" / "apk"
OTHER = "com.gameengine.physicsshooter"  # Takes our window away as Home does; no key is pressed.
ROOM = "district"  # The full room is put over the District, which is on the phone already.
LOOK = [("scale", "0.6"), ("shadows", "0")]
HOT = 45  # C: no line is begun on a phone this warm.
DONE = ("met", "missed", "measured", "look")
DECODED = 20  # MiB that may stay decoded in main memory. The PC has 9 with the room's textures compressed and 1,089 with them kept twice.
JUDGED = ("loading", "pictures", "tour", "memory", "interactions")  # The lines of 2.11, three runs each.


class Stop(Exception):
    """The phone is not free, or somebody uses it: nothing more is tried."""


class NotNow(Exception):
    """This line cannot be done now; the others can."""


# ---- The phone

def adb(*arguments, timeout=60):
    return subprocess.run([m13.ADB, *arguments], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=timeout)


def names():
    """What adb calls the phones it lists as ready. Never printed and never written."""
    rows = [line.split() for line in adb("devices").stdout.replace("\r", "").splitlines()[1:] if line.strip()]
    return [row[0] for row in rows if row[1:2] == ["device"]]


def clean(text, called):
    for name in called:
        for part in {name, name.split(":")[0]}:
            text = text.replace(part, "<phone>")
    return text


def ours(front):
    """Which other app somebody has open is nobody's business."""
    return front if front.startswith("com.gameengine.") or front in ("com.miui.home", "none") else "another app"


def settled():
    """What is in front, once something is: between two apps no window may have the focus for a moment."""
    began = time.monotonic()
    while (front := m13.front()) == "none" and time.monotonic() - began < 5:
        time.sleep(0.3)
    return front


def ready():
    called = names()
    if len(called) != 1:
        raise Stop("no phone is connected" if not called else f"{len(called)} phones are connected: leave one")
    awake = "mWakefulness=Awake" in m13.sh("dumpsys power | grep mWakefulness=")
    locked = "isKeyguardShowing=true" in m13.sh("dumpsys window | grep isKeyguardShowing")
    front = settled()
    if not awake or locked or not (front.startswith("com.gameengine.") or front == "com.miui.home"):
        raise Stop(f"the phone is not free: awake {awake}, locked {locked}, in front {ours(front)}")
    if (warm := m13.sensors()[0]) >= HOT:
        raise Stop(f"the battery is at {warm:.0f} C: let it cool")
    return called


def installed():
    return sorted(re.findall(r"^package:(com\.gameengine\.\w+)$", m13.sh("pm list packages com.gameengine"), re.M))


def launch(app, extras=(), autopilot=True):
    # The last of two extras of one name counts, and m13's start() always gives the autopilot.
    settled()  # m13's start() refuses a phone with nothing in front.
    package, since = m13.start(app, list(extras) + ([] if autopilot else [("autopilot", "0")]))
    return package, since


def until(since, package, text, seconds, times=1):
    """The log, once `text` stands in it so often."""
    began = time.monotonic()
    while time.monotonic() - began < seconds:
        log = m13.log_of(since)
        if log.count(text) >= times:
            return log
        # While an app starts the home screen may still be named.
        if time.monotonic() - began > 10 and (front := m13.front()) not in (package, "none"):
            raise Stop(f"{ours(front)} came to the front")
        time.sleep(1)
    raise NotNow(f"not seen in {seconds} s: {text}")


def photograph(package, file):
    if m13.front() != package:
        raise Stop("another app is in front: no picture taken")
    picture = subprocess.run([m13.ADB, "exec-out", "screencap", "-p"], capture_output=True, timeout=60).stdout
    if m13.front() != package:
        raise Stop("another app came to the front: the picture is thrown away")
    if not picture.startswith(b"\x89PNG"):
        raise NotNow("the phone gave no picture")
    file.parent.mkdir(parents=True, exist_ok=True)
    file.write_bytes(picture)


def away_and_back(package):
    """As Home and back, with another of our games."""
    other = OTHER if package != OTHER else f"com.gameengine.{ROOM}"
    m13.sh(f"am start -n {other}/android.app.NativeActivity")
    time.sleep(6)
    front = m13.front()
    m13.sh(f"am force-stop {other}")
    if front != other:
        raise Stop("another app came to the front") if ours(front) == "another app" else NotNow(f"{other} did not come to the front: is it installed?")
    time.sleep(2)
    m13.sh(f"am start -n {package}/android.app.NativeActivity")


def keep(name, text):
    (OUT / "logs").mkdir(parents=True, exist_ok=True)
    (OUT / "logs" / f"{name}.txt").write_text(clean(text, names()), encoding="utf-8", newline="\n")


def measured(kind, name, app, amount, scene=None):
    """One run of m14-baseline's script, and its log."""
    baseline.LOGS = OUT / "logs"
    baseline.notes.clear()
    settled()
    before, sys.argv = sys.argv, ["measure_phone.py", kind, name, app, str(amount)] + ([f"scene={scene}"] if scene else []) + [f"{k}={v}" for k, v in (LOOK if app == ROOM else [])]
    try:
        baseline.main()
    except SystemExit as stopped:
        raise Stop(str(stopped)) from None
    except (ZeroDivisionError, ValueError):  # No fps line at all.
        raise NotNow("the game logged no frame rate after Play") from None
    finally:
        sys.argv = before
    text = (OUT / "logs" / f"{name}.txt").read_text(encoding="utf-8")
    text = re.sub(r"(?<=# stopped: )[\w.]+(?= is in front)|(?<=in front: )[\w.]+|(?<=in front at the end: )[\w.]+", lambda app: ours(app.group(0)), text)
    keep(name, text)
    if stopped := re.search(r"^# stopped: (.*)$", text, re.M):
        raise Stop(stopped.group(1))
    if missing := re.search(r"^# (not seen in .*)$", text, re.M):
        raise NotNow(missing.group(1))
    front = re.search(r"^# in front at the end: (.*)$", text, re.M)
    if front and front.group(1) != f"com.gameengine.{app}":
        raise Stop(f"{ours(front.group(1))} was in front at the end")
    return text


# ---- What a log says

def word(met):
    return "met" if met else "missed"


def read_loading(log):
    found = re.search(r"First picture after (\d+) ms; the game's after (\d+) ms; (\d+) pictures while loading, the longest (\d+) ms, (\d+) over 100 ms, (\d+) over 500 ms", log)
    if not found:
        raise NotNow("the log has no line of the first picture")
    first, game, count, longest, _, _ = map(int, found.groups())
    return word(game <= 10000 and longest <= 500), f"the bar after {first / 1000:.1f} s, the game after {game / 1000:.1f} s; the longest of {count} pictures {longest} ms"


def read_loaded(log):
    return [int(ms) for ms in re.findall(r"Loaded \S+ in (\d+) ms", log)]


def read_pictures(log):
    whole = {int(tick): float(ms) for tick, ms in re.findall(r"picture tick (\d+) whole \S+ ([\d.]+) ms", log)}
    if len(whole) != 3:
        raise NotNow(f"{len(whole)} of 3 views timed")
    check = re.search(r"twice the pictures took ([\d.]+)", log)
    return word(max(whole.values()) <= 12.7), ", ".join(f"{ms:.1f}" for _, ms in sorted(whole.items())) + f" ms at ticks 300, 900, 1800; twice as many took {check.group(1) if check else '?'} times as long"


def rows_after_play(log, wanted):
    rows = m13.lines_of(log)[1:wanted + 1]
    if len(rows) < wanted:
        raise NotNow(f"{len(rows)} of {wanted} lines of ten seconds")
    return rows


def read_tour(log, wanted=12):
    rows = rows_after_play(log, wanted)
    fps, ticks = [r[0] for r in rows], [r[2] for r in rows]
    mean = sum(fps) / len(fps)
    return word(mean >= 59 and min(fps) >= 57 and min(ticks) >= 600), f"mean {mean:.1f} fps, lowest {min(fps):.1f}, ticks {min(ticks)} to {max(ticks)}, slowest frame {max(r[1] for r in rows)} ms"


def read_memory(log, worked_out=194.0):
    """`worked_out`: what the textures should take, in MiB; None where nobody worked it out."""
    total = [(what, int(pss)) for what, pss in re.findall(r"^# (playing|minute \d+|back in front, 24 s)[^\n]*?TOTAL PSS (\d+)", log, re.M)]
    ours = [(float(all_), float(textures)) for all_, textures in re.findall(r"memory: GPU ([\d.]+) MiB: textures ([\d.]+)", log)]
    decoded = [float(x) for x in re.findall(r"memory: GPU .*?; decoded assets ([\d.]+) MiB", log)]
    if len(total) < 3 or not ours or not decoded or total[-1][0] != "back in front, 24 s":
        raise NotNow("memory was not read before and after")
    before, after, textures = total[-2][1], total[-1][1], max(t for _, t in ours)
    graphics = re.findall(r"^# minute \d+[^\n]*?Graphics (\d+)", log, re.M)
    met = max(p for _, p in total) <= 900 and textures <= 250 and max(decoded) <= DECODED and abs(after - before) <= 0.05 * before
    near = "" if worked_out is None else f" ({'within' if abs(textures - worked_out) <= 0.05 * worked_out else 'NOT within'} 5 % of the {worked_out} worked out)"
    return word(met), (f"textures {textures:.1f} MiB{near}; decoded in main memory at most {max(decoded):.1f} MiB{'' if max(decoded) <= DECODED else ', KEPT TWICE?'}; all we count on the card {ours[-1][0]:.0f} MiB, Graphics in dumpsys "
                       f"{graphics[-1] if graphics else '?'}; TOTAL PSS at most {max(p for _, p in total)} MiB; {before} before and {after} MiB after another app, {100 * (after - before) / before:+.1f} %")


def read_interactions(log, wanted=12):
    rows_after_play(log, wanted)
    lines = [(float(a), float(b), int(over), int(ticks)) for a, b, over, ticks in
             re.findall(r"interactions: ([\d.]+) ms a tick, their clips and hands ([\d.]+); (\d+) of (\d+) ticks over 1 ms", log[log.find("The autopilot pressed Play"):])][1:wanted + 1]
    if len(lines) < wanted:
        raise NotNow("the log says nothing of interactions: is this the app of slice 8a?")
    both = [a + b for a, b, _, _ in lines]
    return word(max(both) <= 1), f"mean {sum(both) / len(both):.2f} ms a tick, the worst ten seconds {max(both):.2f}; {sum(r[2] for r in lines)} of {sum(r[3] for r in lines)} ticks over 1 ms"


# ---- The lines

def package_of(apk):
    tools = sorted(pathlib.Path(m13.ADB).parents[1].glob("build-tools/*/aapt2.exe"))
    if not tools:
        raise NotNow("no aapt2 in the SDK to look into the APK with")
    return subprocess.run([str(tools[-1]), "dump", "packagename", str(apk)], capture_output=True, text=True, timeout=60).stdout.strip()


def install(apk, package):
    def step(name):
        file = APKS / f"{apk}.apk"
        if not file.exists():
            raise NotNow(f"{file.name} is not built")
        if (inside := package_of(file)) != package:
            raise NotNow(f"{file.name} is {inside}, not {package}: see the README, \"Before\"")
        new = package not in installed()
        if new:
            print(f"    {package} is new on the phone: it will ask for a tap", flush=True)
        try:
            ran = adb("install", "-r", str(file), timeout=300)
        except subprocess.TimeoutExpired:
            raise NotNow("the install was not answered in 300 s: a tap on the phone is needed") from None
        if "Success" not in ran.stdout:
            why = re.search(r"INSTALL_\w+", ran.stdout + ran.stderr)
            raise NotNow(f"the install was refused ({why.group(0) if why else 'no reason given'}): a tap on the phone may be needed")
        return "measured", "installed, new" if new else "installed over the one before"
    return step


def loading(app, extras=(), budget=True):
    def step(name):
        package, since = launch(app, extras)
        try:
            log = until(since, package, "First picture after", 60)
            log = until(since, package, "The autopilot pressed Play", 20)
            time.sleep(3)
            away_and_back(package)
            log = until(since, package, "Loaded ", 40, times=2)
        finally:
            keep(name, m13.log_of(since))
            m13.sh(f"am force-stop {package}")
        state, text = read_loading(log)
        return state if budget else "measured", f"{text}; put back after another app in {read_loaded(log)[1] / 1000:.1f} s"
    return step


def loading_bar(name):
    package, since = launch(ROOM, LOOK)
    taken = []
    try:
        began = time.monotonic()
        while time.monotonic() - began < 30 and "First picture after" not in m13.log_of(since):
            if m13.front() == package:
                taken.append(OUT / "logs" / f"loading_bar_{len(taken) + 1}.png")
                photograph(package, taken[-1])
            time.sleep(0.5)
    finally:
        m13.sh(f"am force-stop {package}")
    if len(taken) < 2:
        raise NotNow(f"{len(taken)} pictures taken while it loaded")
    return "look", f"{len(taken)} pictures while it loaded, `logs/loading_bar_*.png`: has the bar moved?"


def still(scene):
    def step(name):
        package, since = launch(ROOM, [("scene", f"{scene}.scene"), ("resume", "1")] + LOOK)
        files = [OUT / "logs" / f"{scene}_{when}.png" for when in ("before", "after")]
        try:
            until(since, package, "The autopilot pressed Play", 60)
            time.sleep(8)
            photograph(package, files[0])
            away_and_back(package)
            until(since, package, "Resumed by itself", 60)
            time.sleep(8)
            photograph(package, files[1])
        finally:
            keep(name, m13.log_of(since))
            m13.sh(f"am force-stop {package}")
        return "look", f"before and after another app: {pictures.compare(*files)}. Look at `logs/{scene}_before.png` beside `../m14-textures/pictures/{scene}_pc.png`"
    return step


def tour(scene="room_300.scene", seconds=120, warm=False):
    def step(name):
        if warm:  # In the same line, so that a run taken up again is of a warm phone too.
            measured("tour", f"{name}_ten_minutes", ROOM, 600, scene)
        state, text = read_tour(measured("tour", name, ROOM, seconds, scene), seconds // 10)
        return state, text + ("; after ten minutes of play" if warm else "")
    return step


SMALLER = {  # One run of a smaller room, by what missed with 300 objects. The app has no smaller room of things to use.
    "loading": lambda name, scene: loading(ROOM, [("scene", scene)] + LOOK)(name),
    "pictures": lambda name, scene: read_pictures(measured("pictures", name, ROOM, "300,900,1800", scene)),
    "tour": lambda name, scene: read_tour(measured("tour", name, ROOM, 120, scene)),
    "memory": lambda name, scene: read_memory(measured("memory", name, ROOM, 1, scene), None),
}


def largest_room(name):
    judged = {kind: [results().get(f"{kind}_{i}", {}).get("state") for i in (1, 2, 3)] for kind in JUDGED}
    if any(state not in ("met", "missed") for states in judged.values() for state in states):
        raise NotNow("the full room's own lines come first")
    missed = [kind for kind in JUDGED if "missed" in judged[kind]]
    if not missed:
        return "measured", f"300 objects: every run of {', '.join(JUDGED)} is within the budget"
    said, tried = [f"missed with 300 objects: {', '.join(missed)}"], [kind for kind in missed if kind in SMALLER]
    for count in (275, 250, 225, 200, 100) if tried else ():
        found = [(kind, *SMALLER[kind](f"room_{count}_{kind}", f"room_{count}.scene")) for kind in tried]
        holds = all(state == "met" for _, state, _ in found)
        said.append(f"{count} objects {'hold' if holds else 'miss'} in {', '.join(tried)}, one run each ({'; '.join(f'{kind} {state}: {text}' for kind, state, text in found)})")
        if holds:
            break
    if "interactions" in missed:
        said.append("no smaller room of things to use is in the app, so for interactions none was tried")
    return "measured", "; ".join(said)


def room_plays(name):
    package, since = launch("room", autopilot=False)
    try:
        until(since, package, "First picture after", 60)
        time.sleep(2)
        photograph(package, OUT / "logs" / "room_start_screen.png")
    finally:
        keep("room_start_screen", m13.log_of(since))
        m13.sh(f"am force-stop {package}")
    package, since = launch("room", [("resume", "1")])
    try:
        until(since, package, "The autopilot pressed Play", 60)
        time.sleep(5)
        photograph(package, OUT / "logs" / "room_playing.png")
        time.sleep(70)
        if (front := m13.front()) != package:
            raise Stop(f"{ours(front)} came to the front")
        rows = rows_after_play(m13.log_of(since), 6)
        away_and_back(package)
        until(since, package, "Resumed by itself", 60)
        time.sleep(5)
        photograph(package, OUT / "logs" / "room_after_another_app.png")
    finally:
        log = m13.log_of(since)
        keep(name, log)
        m13.sh(f"am force-stop {package}")
    problems = re.findall(r" [EW] GameEngine: (.*)", log)
    return "look", f"starts and goes on after another app; standing still {m13.summary(rows)}; {len(problems)} warnings and errors in the log. Look at `logs/room_*.png`"


def device_tests(name):
    file = OUT / "logs" / "device_tests.txt"
    file.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(REPO / "cmake/scripts/run_android_tests.ps1"), "-BuildDir", str(APKS.parent), "-OutFile", str(file)],
                   capture_output=True, timeout=5400)
    if not file.exists():
        raise NotNow("the device tests gave no result")
    text = file.read_text(encoding="utf-8-sig")
    keep("device_tests", text)
    total = re.search(r"^Total: (\d+) passed, (\d+) failed; (\d+) of (\d+) programs failed", text, re.M)
    if not total or total.group(1) == "0":
        raise NotNow("the device tests did not run")
    return word(total.group(2) == total.group(3) == "0"), total.group(0)[len("Total: "):]


def three(kind, what, limit, source, make, needs):
    return [(f"{kind}_{i}", f"{what}, run {i}", limit, source, make(i), needs) for i in (1, 2, 3)]


FULL, SHOOTER, HOUSE = "install_full_room", "install_physics_shooter", "install_room"
# Name, what it is, the limit, where the plan asks for it, how, and what must be on the phone. No function: a person says it.
LINES = [
    (FULL, "The full room, over the District's app", "-", "3.5", install("FullRoom", "com.gameengine.district"), ()),
    (SHOOTER, "Physics Shooter", "-", "3.5", install("PhysicsShooter", OTHER), ()),
    (HOUSE, "Room, new: needs the person's tap", "-", "slice 7", install("Room", "com.gameengine.room"), ()),
    *three("loading", "From the start to the full room, and back after another app", "game in 10 s, no picture over 500 ms", "2.11, 6c", lambda i: loading(ROOM, LOOK), (FULL, SHOOTER)),
    ("loading_bar", "The bar while it loads", "it moves", "2.11, 6c", loading_bar, (FULL,)),
    ("loading_shooter", "The Physics Shooter's loading, uncompressed", "none set", "6c", loading("physicsshooter", budget=False), (FULL, SHOOTER)),
    *three("pictures", "One whole picture, 300 objects", "12.7 ms", "2.11, criterion 13", lambda i: lambda n: read_pictures(measured("pictures", n, ROOM, "300,900,1800", "room_300.scene")), (FULL,)),
    *three("tour", "Frame rate, two laps", "mean 59 fps, none under 57, 600 ticks each", "2.11, criterion 13", lambda i: tour(warm=i == 3), (FULL,)),
    *three("memory", "Memory, and after another app", f"textures 250 MiB, all 900 MiB, back within 5 %, decoded {DECODED} MiB", "2.11, criteria 12, 14",
           lambda i: lambda n: read_memory(measured("memory", n, ROOM, 5 if i == 1 else 1, "room_300.scene")), (FULL, SHOOTER)),
    ("still_room", "The full room as before after another app", "looks the same", "criterion 14, 6b", still("still_room"), (FULL, SHOOTER)),
    ("still_textures", "Colours, masks and normal maps in ASTC", "as on the PC, and the same after another app", "criterion 14, 6b", still("still_textures"), (FULL, SHOOTER)),
    *three("interactions", "Interactions with 300 objects", "1 ms a tick", "2.11, criterion 13", lambda i: lambda n: read_interactions(measured("tour", n, ROOM, 120, "interactive_300.scene")), (FULL,)),
    ("largest_room", "The largest room that holds, if 300 miss", "-", "criterion 13", largest_room, (FULL, SHOOTER)),
    ("room_plays", "Room starts, runs and comes back", "-", "criterion 1, 14, slice 7", room_plays, (HOUSE, SHOOTER)),
    ("device_tests", "The test programs on the phone", "none fails", "row 8", device_tests, ()),
    ("person_room", "A person does all of 3.4's table in Room", "every line works", "criterion 1", None, (HOUSE,)),
    ("person_buttons", "Choosing with the buttons and by tapping; a tap or a look", "as meant", "criterion 6, 2e", None, (HOUSE,)),
    ("person_looks", "Sitting, the drawer and the folder look right", "the person's word", "criterion 2", None, (HOUSE,)),
    ("restore_district", "The District back in its place", "-", "-", install("District", "com.gameengine.district"), ()),
]
BY_NAME = {line[0]: line for line in LINES}
MEASURED = {FULL: "FullRoom", SHOOTER: "PhysicsShooter", HOUSE: "Room"}  # The apps something is measured with, and their APKs.


# ---- Keeping and showing

def results():
    file = OUT / "results.json"
    return json.loads(file.read_text(encoding="utf-8")) if file.exists() else {}


def digest(name):
    """The SHA-256 of the APK a line installs; None for the other lines and while it is not built."""
    file = APKS / f"{MEASURED.get(name)}.apk"
    return hashlib.sha256(file.read_bytes()).hexdigest() if name in MEASURED and file.exists() else None


def write(known):
    # Whole or not at all, should the PC stop in the middle.
    fresh = OUT / "results.json.new"
    fresh.write_text(json.dumps({line[0]: known[line[0]] for line in LINES if line[0] in known}, indent=1) + "\n", encoding="utf-8", newline="\n")
    os.replace(fresh, OUT / "results.json")
    show()


def reopen():
    """What was measured with an APK that has been built again since is no longer done."""
    known = results()
    changed = [name for name in MEASURED if name in known and digest(name) not in (None, known[name].get("apk"))]
    again = [line[0] for line in LINES if line[0] in known and changed and (line[0] in changed or set(changed) & set(line[5]) or line[0] == "device_tests" or line[0] == "restore_district" and FULL in changed)]
    if not again:
        return
    before = OUT / "logs" / f"results_before_{digest(changed[0])[:8]}.json"
    before.parent.mkdir(parents=True, exist_ok=True)
    before.write_text((OUT / "results.json").read_text(encoding="utf-8"), encoding="utf-8", newline="\n")
    print(f"{' and '.join(MEASURED[name] + '.apk' for name in changed)} built again since the install. Open again: {', '.join(again)}. The results until now are in logs/{before.name}", flush=True)
    write({name: line for name, line in known.items() if name not in again})


def record(name, state, text, apk=None):
    known = results()
    if name == FULL:
        known.pop("restore_district", None)
    if name in [f"{kind}_{i}" for kind in JUDGED for i in (1, 2, 3)]:
        known.pop("largest_room", None)  # It was looked for by the results before.
    known[name] = {"state": state, "measured": text, "date": datetime.date.today().isoformat()} | ({"apk": apk} if apk else {})
    write(known)


def table():
    known, rows = results(), ["| Line | What | Limit | For | Result | Measured |", "|---|---|---|---|---|---|"]
    for name, what, limit, source, _, _ in LINES:
        now = known.get(name, {"state": "pending", "measured": "", "date": ""})
        said = now["measured"].replace("|", "/").replace("\n", " ") + (f" ({now['date']})" if now["date"] else "")
        rows.append(f"| `{name}` | {what} | {limit} | {source} | {'to look at' if now['state'] == 'look' else now['state']} | {said} |")
    return "\n".join(rows)


def show():
    file = OUT / "README.md"
    text = file.read_text(encoding="utf-8")
    begin, end = "<!-- results: written by tools/phone_run.py -->\n", "\n<!-- end of results -->"
    if begin not in text or end not in text:
        raise SystemExit(f"{file} has lost the marks its table goes between")
    head, rest = text.split(begin, 1)
    file.write_text(head + begin + table() + end + rest.split(end, 1)[1], encoding="utf-8", newline="\n")


def wanted_lines(only):
    if only:
        return [BY_NAME[name] for name in only]
    known = results()
    return [line for line in LINES if known.get(line[0], {}).get("state") not in DONE]


def there(app):
    known = results()
    # The District back in its place has taken the full room's.
    return known.get(app, {}).get("state") in DONE and not (app == FULL and "restore_district" in known)


def run(only=()):
    """0: everything asked for is done; 1: something is left; 2: stopped."""
    left, again = [], []
    reopen()
    # The room's app stays until every line that needs it is done.
    open_ = lambda: [line[0] for line in LINES if FULL in line[5] and results().get(line[0], {}).get("state") not in DONE]
    waiting = list(wanted_lines(only))
    while waiting:
        name, what, _, _, step, needs = waiting.pop(0)
        if step is None:
            left.append((name, "a person says this, with --say"))
            continue
        # What is on the phone counts as this script put it there, from the APK as it is now: an older app would measure something else.
        missing = [n for n in needs if not there(n)]
        if missing:
            left.append((name, "needs " + ", ".join(missing)))
            continue
        if name == "restore_district" and not only and open_():
            left.append((name, "the full room is still needed"))
            continue
        try:
            called = ready()
            print(f"{name}: {what}", flush=True)
            apk = digest(name)
            state, text = step(name)
        except (Stop, SystemExit, subprocess.TimeoutExpired) as stopped:
            why = "the phone no longer answers" if isinstance(stopped, subprocess.TimeoutExpired) else stopped
            print(f"Stopped at {name}: {why}. Start the script again to go on from here.", flush=True)
            return 2
        except AttributeError:  # m13's reading of an answer that did not come.
            if names():
                raise
            print(f"Stopped at {name}: the phone is no longer connected. Start the script again to go on from here.", flush=True)
            return 2
        except NotNow as why:
            print(f"    not done: {clean(str(why), names())}", flush=True)
            if name.startswith("install_") and name not in again:  # Once more, after the lines that do not need it.
                again.append(name)
                follow = [line for line in waiting if name in line[5]]
                waiting = [line for line in waiting if name not in line[5]] + [BY_NAME[name]] + follow
            else:
                left.append((name, str(why)))
            continue
        record(name, state, clean(text, called), apk)
        print(f"    {state}: {text}", flush=True)
    for name, why in left:
        print(f"Left: {name} ({clean(why, names())})", flush=True)
    return 1 if left else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--list", action="store_true")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--only", nargs="+", choices=list(BY_NAME), default=[], metavar="LINE")
    parser.add_argument("--say", nargs=3, metavar=("LINE", "met|missed", "WORDS"))
    args = parser.parse_args()
    if args.list:
        print(table())
    elif args.say:
        name, state, words = args.say
        if name not in BY_NAME or state not in ("met", "missed"):
            parser.error("--say <line> met|missed \"<words>\"")
        if BY_NAME[name][4] and results().get(name, {}).get("state") != "look":
            parser.error(f"{name} is measured, not said, or has no pictures to look at yet")
        before = results().get(name, {}).get("measured", "")
        record(name, state, (before + ". " if before else "") + "Said: " + words)
    elif args.check:
        try:
            ready()
        except Stop as stopped:
            print(f"Not now: {stopped}")
            return 2
        print(f"Ready. {m13.sensors()[1]}; MemAvailable {baseline.available()} MiB; ours on it: {', '.join(installed()) or 'none'}")
    else:
        return run(args.only)
    return 0


if __name__ == "__main__":
    sys.exit(main())
