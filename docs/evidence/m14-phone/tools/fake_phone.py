"""A phone that is not there, for test_phone_run.py: answers what our scripts ask of adb, in time of its own, and refuses all else.

Its answers have the form the real phone gave in slice 0 (../../m14-baseline/logs/phone_*) and the lines the host writes today.
"""
import pathlib
import re
import struct
import subprocess
import types
import zlib

HOME, SHOOTER, DISTRICT, ROOM = "com.miui.home", "com.gameengine.physicsshooter", "com.gameengine.district", "com.gameengine.room"
NAME = "192.0.2.7:41234"  # An address for documentation, nobody's.
APKS = {"FullRoom.apk": DISTRICT, "District.apk": DISTRICT, "PhysicsShooter.apk": SHOOTER, "Room.apk": ROOM}


def png(shade):
    row = b"\0" + bytes([shade]) * 48
    chunk = lambda kind, body: struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 16, 16, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(row * 16)) + chunk(b"IEND", b"")


class FakePhone:
    def __init__(self):
        self.now = 1000.0
        self.connected, self.awake, self.locked, self.front_app = True, True, False, HOME
        self.packages = {DISTRICT, SHOOTER}
        self.tap = True          # Whether the person taps when a new app asks.
        self.temperature = 330
        self.fps, self.ticks, self.whole, self.pss, self.textures, self.interactions = 59.9, 600, 12.1, 800, 194.0, 0.55
        self.pss_after, self.decoded = None, 9.1
        self.no_focus = 1.5      # Seconds in which no window has the focus after one of ours was stopped.
        self.focus_from = 0.0
        self.commands, self.installs, self.logs, self.apps = [], [], [], {}
        self.events = []         # (time, what to do): somebody opens another app, the cable goes.
        self.tests_say = "Total: 1700 passed, 0 failed; 0 of 40 programs failed"

    # Time

    def sleep(self, seconds):
        self.now += max(0, seconds)
        for event in [e for e in self.events if e[0] <= self.now]:
            self.events.remove(event)
            event[1]()

    def clock(self):
        return types.SimpleNamespace(sleep=self.sleep, monotonic=lambda: self.now)

    # What a program that is started answers

    def run(self, command, **_):
        self.sleep(0.1)
        program, words = pathlib.PurePath(command[0]).name, command[1:]
        if program == "aapt2.exe":
            return self.answer(APKS[pathlib.PurePath(words[2]).name] + "\n")
        if program == "powershell":
            assert "run_android_tests.ps1" in " ".join(words)
            pathlib.Path(words[words.index("-OutFile") + 1]).write_text(f"Device: Fake at {NAME}\n{self.tests_say}\n", encoding="utf-8")
            return self.answer("")
        assert program == "adb.exe", f"another program was started: {command}"
        self.commands.append(words)
        if words == ["devices"]:
            return self.answer("List of devices attached\n" + (f"{NAME}\tdevice\n" if self.connected else "") + "\n")
        if not self.connected:
            return self.answer("", "adb.exe: no devices/emulators found")
        if words[:2] == ["install", "-r"]:
            return self.install(pathlib.PurePath(words[2]).name)
        if words == ["exec-out", "screencap", "-p"]:
            assert self.front_app.startswith("com.gameengine."), "a picture of something that is not ours"
            return types.SimpleNamespace(stdout=png(90), stderr=b"", returncode=0)
        if words[:5] == ["logcat", "-d", "-s", "GameEngine", "-T"]:
            since = float(re.search(r"(\d+)\.000$", words[5]).group(1))
            return self.answer("--------- beginning of main\n" + "".join(f"12-27 11:00:00.000 1 2 I GameEngine: {line}\n" for at, line in self.logs if since <= at <= self.now))
        assert len(words) == 2 and words[0] == "shell", f"adb was asked for something else: {words}"
        return self.answer(self.shell(words[1]))

    @staticmethod
    def answer(out, err=""):
        return types.SimpleNamespace(stdout=out, stderr=err, returncode=0)

    def install(self, file):
        package = APKS[file]
        self.installs.append(file)
        if package not in self.packages and not self.tap:
            return self.answer("Performing Streamed Install\n", "adb: failed to install: Failure [INSTALL_FAILED_USER_RESTRICTED: Install canceled by user]")
        self.packages.add(package)
        return self.answer("Performing Streamed Install\nSuccess\n")

    def shell(self, command):
        if command.startswith("am start -n "):
            package, extras = re.fullmatch(r"am start -n ([\w.]+)/android\.app\.NativeActivity((?: --es \w+ [\w.,]+)*)", command).groups()
            assert package.startswith("com.gameengine.")
            if package in self.packages:
                self.start(package, dict(re.findall(r"--es (\w+) (\S+)", extras)))
            return "Starting: Intent\n"
        if stop := re.fullmatch(r"am force-stop (com\.gameengine\.\w+)", command):
            self.apps.pop(stop.group(1), None)
            self.logs = [(at, line) for at, line in self.logs if at <= self.now]
            if self.front_app == stop.group(1):
                self.front_app, self.focus_from = HOME, self.now + self.no_focus
            return ""
        if command.startswith("date "):
            return f"12-27 11:{int(self.now)}.000\n"
        if command.startswith("dumpsys battery"):
            return f"  AC powered: true\n  level: 100\n  temperature: {self.temperature}\nThermal Status: 0\n1804800\n2054400\n"
        if meminfo := re.fullmatch(r"dumpsys meminfo ([\w.]+)", command):
            app = self.apps.get(meminfo.group(1))
            pss = 0 if not app else self.pss_after if app["back"] and self.pss_after else self.pss
            return f"  Native Heap:   133120\n     Graphics:   307200\n        TOTAL PSS:   {pss * 1024}            TOTAL RSS:   {pss * 1200}\n" if app else "No process found\n"
        fixed = {"dumpsys power | grep mWakefulness=": f"  mWakefulness={'Awake' if self.awake else 'Asleep'}\n",
                 "dumpsys window | grep isKeyguardShowing": f"    isKeyguardShowing={'true' if self.locked else 'false'}\n",
                 "dumpsys window | grep mCurrentFocus": f"  mCurrentFocus=Window{{1a2b u0 {self.front_app}/{self.front_app}.Main}}\n" if self.now >= self.focus_from else "  mCurrentFocus=null\n",
                 "cat /proc/meminfo": "MemAvailable:    1284096 kB\n",
                 "pm list packages com.gameengine": "".join(f"package:{p}\n" for p in sorted(self.packages))}
        assert command in fixed, f"the phone was asked for something else: {command}"
        return fixed[command]

    # Our app

    def say(self, after, line):
        self.logs.append((self.now + after, line))

    def start(self, package, extras):
        self.front_app, self.focus_from = package, 0.0
        if app := self.apps.get(package):
            app["back"] = True
            self.say(2.0, "Loaded room_300.scene in 1800 ms: 1 assets in 1 step")
            if app["extras"].get("resume") == "1":
                self.say(2.1, "Resumed by itself, back in front")
            return
        self.apps[package] = {"extras": extras, "back": False}
        self.say(3.9, "Loaded room_300.scene in 3500 ms: 907 assets in 210 steps, the longest 120 ms (a texture)")
        self.say(4.0, "First picture after 410 ms; the game's after 3900 ms; 210 pictures while loading, the longest 120 ms, 3 over 100 ms, 0 over 500 ms")
        if extras.get("autopilot") != "1":
            return
        self.say(4.1, "The autopilot pressed Play")
        interactive = extras.get("scene", "").startswith("interactive")
        for n in range(1, 80):
            at, fps = 4.1 + 10 * n, 36.8 if n == 1 else self.fps
            self.say(at, f"{fps} fps; ms a frame: update 0.3, ui 0.5, build 6.0, render 5.9, slowest frame {220 if n == 1 else 35}; {419 if n == 1 else self.ticks} ticks in 10.0 s; 0 agents; "
                         "last frame: 310 renderables, 0 instances drawn, GPU 16.4 ms")
            if interactive:
                self.say(at, f"interactions: {9 if n == 1 else self.interactions:.3f} ms a tick, their clips and hands 0.120; 4 of 600 ticks over 1 ms; the longest since the start 2.50 and 0.31 ms")
            self.say(at, f"memory: GPU 230.4 MiB: textures {self.textures}, meshes 9.6, targets 7.0, other 12.7; decoded assets {self.decoded} MiB")
        if "time_pictures" in extras:
            for tick in extras["time_pictures"].split(","):
                self.say(90, f"picture tick {tick} scene 984x432: 9.0 ms (middle half 8.9 to 9.1), thread 2.5 ms (middle half 2.0 to 3.0), 15 rounds of 10 pictures")
                self.say(90, f"picture tick {tick} whole 1640x720: {self.whole} ms (middle half 11.9 to 12.3), thread 4.3 ms (middle half 3.7 to 4.9), 15 rounds of 10 pictures")
            self.say(90, "picture check: twice the pictures took 2.002 times as long (2 is right; middle half 1.983 to 2.027 of 45)")
            self.say(90, "The pictures are timed")
