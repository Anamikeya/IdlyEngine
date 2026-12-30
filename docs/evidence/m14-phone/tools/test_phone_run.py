#!/usr/bin/env python3
"""phone_run.py against a phone that is not there (fake_phone.py), and its reading against what the real phone logged in slice 0.

    python -I test_phone_run.py
"""
import importlib.util
import json
import pathlib
import shutil
import sys
import tempfile
import unittest
from unittest import mock

HERE = pathlib.Path(__file__).resolve().parent
sys.dont_write_bytecode = True


def load(name):
    spec = importlib.util.spec_from_file_location(name, HERE / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


fake, tool = load("fake_phone"), load("phone_run")
REAL = tool.REPO / "docs/evidence/m14-baseline/logs"
PERSON = {"person_room", "person_buttons", "person_looks"}


class WithPhone(unittest.TestCase):
    def setUp(self):
        self.out = pathlib.Path(tempfile.mkdtemp(prefix="m14_phone_"))
        self.addCleanup(shutil.rmtree, self.out)
        shutil.copyfile(HERE.parent / "README.md", self.out / "README.md")
        for apk in fake.APKS:
            (self.out / apk).write_bytes(b"")
        self.phone = fake.FakePhone()
        self.said = []
        for thing, name, value in ((tool, "OUT", self.out), (tool, "APKS", self.out), (tool.subprocess, "run", self.phone.run), (tool, "time", self.phone.clock()),
                                   (tool.baseline, "time", self.phone.clock()), (tool.m13, "time", self.phone.clock()), (tool, "package_of", lambda apk: fake.APKS[apk.name]),
                                   (tool, "print", lambda *a, **_: self.said.append(" ".join(map(str, a)))), (tool.baseline, "print", lambda *a, **_: self.said.append(" ".join(map(str, a))))):
            patch = mock.patch.object(thing, name, value, create=True)
            patch.start()
            self.addCleanup(patch.stop)

    def states(self):
        return {name: line["state"] for name, line in tool.results().items()}

    def started(self):
        return [words[1] for words in self.phone.commands if words[0] == "shell" and words[1].startswith("am start")]


class Runs(WithPhone):
    def test_everything_in_one_go(self):
        self.assertEqual(tool.run(), 1)  # What a person says is left.
        states = self.states()
        self.assertEqual({line[0] for line in tool.LINES} - set(states), PERSON)
        self.assertNotIn("missed", states.values())
        self.assertEqual(self.phone.installs, ["FullRoom.apk", "PhysicsShooter.apk", "Room.apk", "District.apk"])
        self.assertFalse(self.phone.apps, "an app was left running")
        readme = (self.out / "README.md").read_text(encoding="utf-8")
        self.assertIn("mean 59.9 fps, lowest 59.9, ticks 600 to 600", readme)
        self.assertIn("mean 0.67 ms a tick, the worst ten seconds 0.67", readme)
        self.assertEqual(readme.count("| pending |"), 3)
        # The autopilot's warm run is ten minutes in the same line.
        self.assertTrue((self.out / "logs/tour_3_ten_minutes.txt").exists())
        # No game takes its own window away.
        starts = [words.split("/")[0].split()[-1] for words in self.started()]
        self.assertGreater(starts.count("com.gameengine.district"), 20)
        self.assertIn("loading_shooter", states)
        shooter = [i for i, words in enumerate(self.started()) if fake.SHOOTER in words and "autopilot 1" in words]
        self.assertEqual([starts[i + 1] for i in shooter], ["com.gameengine.district"])
        # A second start has nothing to do.
        self.phone.commands.clear()
        self.assertEqual(tool.run(), 1)
        self.assertEqual(self.phone.commands, [["devices"]] * len(self.phone.commands))

    def test_nothing_written_or_said_names_the_phone(self):
        tool.run()
        for file in [f for f in self.out.rglob("*") if f.is_file()]:
            for part in (fake.NAME, fake.NAME.split(":")[0]):
                self.assertNotIn(part.encode(), file.read_bytes(), file)
                self.assertNotIn(part, "\n".join(self.said))
        self.assertIn("<phone>", (self.out / "logs/device_tests.txt").read_text(encoding="utf-8"))

    def test_it_goes_on_where_it_was_stopped(self):
        def somebody_opens_the_camera():
            self.phone.front_app = "com.android.camera"
        self.phone.events.append((self.phone.now + 400, somebody_opens_the_camera))
        self.assertEqual(tool.run(), 2)
        done = self.states()
        self.assertTrue(0 < len(done) < 20, done)
        before = len(self.phone.commands)
        self.assertEqual(tool.run(), 2)  # The camera is still open: nothing is started.
        self.assertFalse([c for c in self.phone.commands[before:] if "am start" in c[-1] or c[0] == "install"])
        self.assertEqual(self.states(), done)
        self.phone.front_app = fake.HOME
        self.assertEqual(tool.run(), 1)
        self.assertEqual(self.phone.installs.count("FullRoom.apk"), 1)
        self.assertEqual({line[0] for line in tool.LINES} - set(self.states()), PERSON)

    def test_wherever_somebody_opens_another_app_it_stops_and_takes_no_picture(self):
        # The fake refuses a picture of anything not ours; here at 60 places of the whole run.
        for place in range(60):
            shutil.rmtree(self.out / "logs", ignore_errors=True)
            (self.out / "results.json").unlink(missing_ok=True)
            self.phone.front_app, self.phone.events, self.phone.apps = fake.HOME, [], {}
            self.phone.events.append((self.phone.now + 7 + 61.7 * place, lambda: setattr(self.phone, "front_app", "com.android.camera")))
            self.assertIn(tool.run(), (1, 2))
            self.assertFalse(self.phone.apps, place)

    def test_a_phone_that_goes_away(self):
        self.phone.events.append((self.phone.now + 200, lambda: setattr(self.phone, "connected", False)))
        self.assertEqual(tool.run(), 2)
        done = self.states()
        self.phone.connected = True
        self.phone.apps, self.phone.front_app = {}, fake.HOME
        self.assertEqual(tool.run(), 1)
        self.assertLess(set(done), set(self.states()))

    def test_it_begins_nothing_on_a_phone_that_is_not_free(self):
        for change in ({"connected": False}, {"awake": False}, {"locked": True}, {"front_app": "com.whatever.chat"}, {"temperature": 450}):
            with mock.patch.multiple(self.phone, **change):
                self.assertEqual(tool.run(), 2, change)
        self.assertFalse(self.phone.installs or self.started() or self.states())
        self.assertNotIn("whatever", "\n".join(self.said))

    def test_an_app_nobody_taps_for_is_asked_for_twice_and_the_rest_is_done(self):
        self.phone.tap = False
        self.assertEqual(tool.run(), 1)
        self.assertEqual(self.phone.installs.count("Room.apk"), 2)
        self.assertEqual({line[0] for line in tool.LINES} - set(self.states()), PERSON | {"install_room", "room_plays"})
        self.phone.tap = True
        self.assertEqual(tool.run(), 1)
        self.assertIn("room_plays", self.states())

    def test_an_app_under_another_name_is_not_installed(self):
        with mock.patch.dict(fake.APKS, {"FullRoom.apk": "com.gameengine.fullroom"}):
            tool.run()
        self.assertNotIn("FullRoom.apk", self.phone.installs)
        self.assertNotIn("tour_1", self.states())
        self.assertNotIn("restore_district", self.states())

    def test_a_miss_is_said_and_the_largest_room_that_holds_is_looked_for(self):
        self.phone.whole = 13.6
        tool.run()
        self.assertEqual(self.states()["pictures_2"], "missed")
        self.assertEqual(self.states()["tour_2"], "met")
        self.assertIn("100 objects miss", tool.results()["largest_room"]["measured"])

    def test_the_largest_room_is_judged_by_every_line_of_the_budget(self):
        self.phone.pss, self.phone.interactions = 950, 1.5
        tool.run()
        states, said = self.states(), tool.results()["largest_room"]["measured"]
        self.assertEqual([states[x] for x in ("memory_1", "interactions_1", "tour_1")], ["missed", "missed", "met"])
        self.assertIn("missed with 300 objects: memory, interactions", said)
        self.assertIn("100 objects miss in memory", said)
        self.assertIn("for interactions none was tried", said)
        self.assertNotIn("within the budget", said)
        self.assertFalse((self.out / "logs/room_100_pictures.txt").exists())  # They held with 300.

    def test_interactions_alone_that_miss_are_no_room_that_holds(self):
        self.phone.interactions = 1.5
        tool.run()
        self.assertEqual(tool.results()["largest_room"]["measured"], "missed with 300 objects: interactions; no smaller room of things to use is in the app, so for interactions none was tried")

    def test_a_line_taken_again_takes_the_largest_room_with_it(self):
        tool.run()
        self.assertIn("every run of loading, pictures, tour, memory, interactions is within", tool.results()["largest_room"]["measured"])
        tool.run(["install_full_room", "loading_2"])
        self.assertNotIn("largest_room", self.states())
        slow = "First picture after 400 ms; the game's after 12000 ms; 210 pictures while loading, the longest 120 ms, 3 over 100 ms, 0 over 500 ms"
        with mock.patch.object(tool, "read_loading", lambda log, read=tool.read_loading: read(slow)):
            tool.run(["loading_2"])
            tool.run(["largest_room"])
        self.assertIn("100 objects miss in loading", tool.results()["largest_room"]["measured"])

    def test_an_app_built_again_is_installed_and_measured_again(self):
        tool.run()
        (self.out / "Room.apk").write_bytes(b"mended")
        self.phone.fps = 50.0
        self.assertEqual(tool.run(), 1)
        self.assertEqual([self.phone.installs.count(x) for x in ("Room.apk", "FullRoom.apk")], [2, 1])
        self.assertEqual(self.states()["tour_1"], "met")  # Not of that app.
        (self.out / "FullRoom.apk").write_bytes(b"mended")
        self.assertEqual(tool.run(["tour_1"]), 1)  # Not with the one that is on the phone.
        self.assertNotIn("tour_1", self.states())
        self.assertEqual(self.phone.installs.count("FullRoom.apk"), 1)
        kept = [json.loads(file.read_text(encoding="utf-8")) for file in (self.out / "logs").glob("results_before_*.json")]
        self.assertTrue(any(k.get("tour_1", {}).get("state") == "met" for k in kept), "what was measured before is lost")
        self.assertEqual(tool.run(), 1)
        self.assertEqual(self.phone.installs[-2:], ["FullRoom.apk", "District.apk"])
        self.assertEqual(self.states()["tour_1"], "missed")

    def test_a_moment_without_a_window_in_front_is_waited_for_but_not_for_ever(self):
        self.phone.no_focus = 4.0
        self.assertEqual(tool.run(), 1)
        self.assertEqual({line[0] for line in tool.LINES} - set(self.states()), PERSON)
        self.phone.focus_from = self.phone.now + 1000
        self.assertEqual(tool.run(["install_full_room"]), 2)

    def test_a_line_can_be_taken_again_and_needs_the_full_room_back(self):
        tool.run()
        self.assertEqual(tool.run(["tour_1"]), 1)  # The District is in its place.
        self.phone.fps = 50.0
        self.assertEqual(tool.run(["install_full_room", "tour_1"]), 0)
        self.assertEqual(self.states()["tour_1"], "missed")
        self.assertEqual(tool.run(), 1)
        self.assertEqual(self.phone.installs[-1], "District.apk")

    def test_what_a_person_says(self):
        for words, state in ((["person_room", "met", "all of it works | really"], "met"), (["person_looks", "missed", "the elbow"], "missed")):
            with mock.patch.object(sys, "argv", ["phone_run.py", "--say", *words]):
                self.assertEqual(tool.main(), 0)
            self.assertEqual(self.states()[words[0]], state)
        with mock.patch.object(sys, "argv", ["phone_run.py", "--say", "tour_1", "met", "looks fine"]), mock.patch("sys.stderr"), self.assertRaises(SystemExit):
            tool.main()
        self.assertNotIn("tour_1", self.states())

    def test_check_starts_nothing(self):
        with mock.patch.object(sys, "argv", ["phone_run.py", "--check"]):
            self.assertEqual(tool.main(), 0)
        self.assertIn("com.gameengine.district", self.said[-1])
        self.assertFalse(self.started() or self.phone.installs)


class Reading(unittest.TestCase):
    """The real phone's logs of slice 0, when the room was uncompressed, a quarter as wide and had shadows."""

    def test_pictures(self):
        state, text = tool.read_pictures((REAL / "phone_room_300_pictures_1.txt").read_text(encoding="utf-8"))
        self.assertEqual((state, text), ("missed", "16.5, 12.6, 17.9 ms at ticks 300, 900, 1800; twice as many took 2.002 times as long"))

    def test_tour(self):
        rows = tool.m13.lines_of((REAL / "phone_room_300_tour_1.txt").read_text(encoding="utf-8"))
        state, text = tool.read_tour((REAL / "phone_room_300_tour_1.txt").read_text(encoding="utf-8"), len(rows) - 1)
        self.assertIn(f"lowest {min(r[0] for r in rows[1:]):.1f}", text)

    def test_memory(self):
        state, text = tool.read_memory((REAL / "phone_room_300_memory.txt").read_text(encoding="utf-8"))
        self.assertEqual(state, "missed")  # Its textures were not compressed, and so kept twice: slice 6b ended that.
        self.assertIn("textures 90.0 MiB (NOT within 5 %", text)
        self.assertIn("decoded in main memory at most 76.6 MiB, KEPT TWICE?", text)
        self.assertIn("TOTAL PSS at most 402 MiB; 399 before and 400 MiB after another app, +0.3 %", text)

    def test_textures_kept_twice_are_a_miss_though_all_memory_holds(self):
        log = (REAL / "phone_room_300_memory.txt").read_text(encoding="utf-8")
        for mib, state in ((9.1, "met"), (20.0, "met"), (20.1, "missed"), (203.0, "missed")):
            self.assertEqual(tool.read_memory(log.replace("decoded assets 76.6 MiB", f"decoded assets {mib} MiB"))[0], state, mib)
        with self.assertRaises(tool.NotNow):
            tool.read_memory(log.replace("decoded assets", "something else"))

    def test_limits(self):
        loading = "First picture after 400 ms; the game's after {} ms; 210 pictures while loading, the longest {} ms, 3 over 100 ms, 0 over 500 ms"
        self.assertEqual([tool.read_loading(loading.format(*x))[0] for x in ((10000, 500), (10001, 500), (10000, 501))], ["met", "missed", "missed"])
        line = "59.0 fps; ms a frame: a, slowest frame 35; {} ticks in 10.0 s; 0 agents; last frame: GPU 16.4 ms\n"
        self.assertEqual([tool.read_tour("The autopilot pressed Play\n" + line.format(600) * 12 + line.format(n))[0] for n in (600, 599)], ["met", "missed"])
        with self.assertRaises(tool.NotNow):
            tool.read_tour("The autopilot pressed Play\n" + line.format(600) * 12)

    def test_the_lines_read_are_the_ones_the_engine_writes(self):
        logs = (tool.REPO / "Engine/Player/src/run_logs.cpp").read_text(encoding="utf-8")
        for piece in ('"First picture after "', "\"; the game's after \"", '" pictures while loading, the longest "', '" over 100 ms, "', '" over 500 ms"',
                      "interactions: %.3f ms a tick, their clips and hands %.3f; %llu of %llu ticks over 1 ms;", '"GPU "', '" MiB: textures "', '"; decoded assets "'):
            self.assertIn(piece, logs)
        host = (tool.REPO / "Engine/Android/src/android_main.cpp").read_text(encoding="utf-8")
        for piece in ("The autopilot pressed Play", "Resumed by itself, back in front", '"memory: "', "The pictures are timed"):
            self.assertIn(piece, host)


if __name__ == "__main__":
    unittest.main()
