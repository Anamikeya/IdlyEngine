Milestone 12: the district on the phone. MEASURED 2026-12-26, after the report was first written

Phone: Xiaomi 24116RNC1I, Android 16, SM4635 (6 cores 0xd05 at 1.80 GHz, 2 cores 0xd41 at 2.05 GHz), 3.5 GB, 1640x720, on mains power,
37.0 to 38.0 C by the battery's sensor. Raw logs in logs/. Drawn at scale 0.60, FXAA, no MSAA, levels of detail on, 150 agents.
The APKs are the ones built at 17:03 that day, while Milestone 13's first slice (scripts cannot set a __gc) was being worked on: the engine of
Milestone 12's last commit but for that scripting change. The district has no scripts.

One tour each. The first line after Play is left out: it holds the first load (300 to 940 ms frames, 406 to 479 ticks of 600). Of the next
six lines of 10 s: the mean fps, the lowest line, the slowest frame, the span of the GPU times (one frame's time a line).

  Pieces    settings                                 fps    lowest   slowest frame   GPU ms       ticks in 10 s
   2,000    shadows 1, 48 skinned (defaults)        18.4    16.5      93 ms          48 to 78     600
   6,000    defaults                                17.5    15.5      92 ms          48 to 83     600
  10,000    defaults                                16.6    14.6      97 ms          49 to 90     600
  20,000    defaults                                14.7    12.8     107 ms          53 to 96     600
   6,000    shadows 1, 16 skinned (the provisional budget)
                                                    18.2    17.6      78 ms          49 to 65     600
   6,000    shadows 0, 16 skinned                   30.4    27.9      52 ms          27 to 39     600
  20,000    shadows 0, 16 skinned                   25.0    23.2      73 ms          31 to 48     600
   6,000    shadows 0, 16 skinned, scale 0.5        32.6    30.5      46 ms          27 to 36     600
  Third Person, defaults                            59.9    59.8      28 ms          14 to 18     600
  Physics Shooter, defaults                         59.9    59.8      27 ms          15 to 21     600

What it says:
- The provisional budget (6,000 pieces, 150 agents, one shadow cascade, 16 skinned, 30 fps) is MISSED: 18.2 fps.
- Shadows cost most: without them the same run goes from 18.2 to 30.4 fps, with less CPU and less GPU time.
- Ten times the pieces cost 3.7 fps with shadows (18.4 to 14.7).
- Only 6,000 without shadows at scale 0.5 held 30 fps in every line. Proposed budget: that. The largest size that does so was not looked for
  between 6,000 and 20,000.
- The game kept its 600 ticks (598 to 601) in every line after the first: no slow motion.
- "its run started in": 702 to 1,154 ms by the log.
- Criterion 18 on the phone: PASS. With --es skinned 0 every agent is drawn as the crowd, whose poses come from a texture read in the
  vertex stage. They walk and stand in their poses, near and far (crowd_only.png).
- By eye, in stills: instance sets, levels of detail, shadows and the HUD are drawn right (district_20000.png). No one watched it move.

crowd.txt is a run in which pictures were taken (its fps are too low for that reason) and allcrowd.txt one with no agent skinned.

DONE LATER, 2026-12-27, but for the level bias: docs/evidence/m13-phone/README.txt. The settings of the last district row are the APK's
defaults since then; to get the older ones: --es shadows 1 --es skinned 48 --es scale 0.6.

NOT DONE THEN: three runs of the best size, a run after ten minutes for heat, the level bias of 2, and the device tests
(the build folder held Milestone 13's unfinished work).

What was checked on the PC: the pack inside the built District.apk, played by the headless Windows player, 1,800 ticks of each of
its four scenes twice: the same JSON both times, no script error, no issue, 150 agents alive (pack_check.txt).


HOW TO MEASURE (as written before the runs; corrected 2026-12-27 where the District's defaults changed. docs/evidence/m13-phone/measure.py does
steps 3, 4, 6 and 8 by itself)

The APK: build-m8-android-arm64\apk\District.apk (tools\android.cmd cmake --build build-m8-android-arm64 --target district_apk).
It holds four scenes with the same 200 models, instance sets, levels of detail, collision by box, 150 agents with
horde_navigation and a camera tour of 60 s: district_2000, district_6000, district_10000 and district_20000.scene.

1. The user pairs the phone. Charge it, close other apps, let it cool between runs.
2. In a Windows command prompt at the repository's root, with adb on the PATH (%LOCALAPPDATA%\Android\Sdk\platform-tools):
     adb devices -l
     adb shell getprop ro.soc.model
     adb shell cat /proc/cpuinfo
     adb shell "cat /sys/devices/system/cpu/cpu*/cpufreq/cpuinfo_max_freq"
     adb install -r build-m8-android-arm64\apk\District.apk
   The user taps to allow the install. Write the chip's name beside every number, and its cores once (how many, their parts and
   highest clocks in kHz).
3. For each size, here 2000 (then 6000, 10000, 20000):
     adb shell am force-stop com.gameengine.district
     adb logcat -c
     adb shell am start -n com.gameengine.district/android.app.NativeActivity --es autopilot 1 --es scene district_2000.scene --es scale 0.6 --es shadows 1 --es skinned 48
   The last three are the engine's defaults, which the first four rows of the table above were measured with. Since 2026-12-27 the District starts with
   scale 0.5, shadows 0 and 16 skinned instead, so without them the numbers do not compare with those rows.
   Wait 90 s with the phone untouched, then:
     adb logcat -d -s GameEngine > district_2000.txt
   The log must say "The autopilot pressed Play" and name the scene in its "Opened" and "Graphics:" lines. The tour repeats
   nothing before 60 s, so the first six lines "... fps; ms a frame ..." after Play are one tour.
   A line with under 600 ticks in 10 s is slow motion: the game does not keep up, whatever the fps says.
   If the app lost the focus (a call, the screen locked), it paused and stays paused: start that size again.
4. Record for each size: the six lines, their mean fps, the slowest frame, the ticks, "its run started in N ms".
   CPU ms are means over the 10 s of each line. The GPU's is the time of one frame, the latest the driver reported, so compare the
   six lines; "GPU time not known" means that the driver does not say: write that, not 0.
5. The first budget's settings were one shadow cascade and 16 skinned agents. In place of the last three extras of step 3, at 6000:
     --es scale 0.6 --es shadows 1 --es skinned 16     the first budget's run, judged against 30 fps and 600 ticks in every line
     --es scale 0.6 --es shadows 0 --es skinned 16     only to see what shadows cost
   The budget accepted on 2026-12-26 (scale 0.5, shadows 0, 16 skinned) is the run with none of the three.
   Then, with the first of these two, the largest of the four sizes that holds 30 fps with 600 ticks in every line.
6. Repeat the best size three times, and once after ten minutes of play, for heat.
7. For criterion 18, watch the agents: those beyond the nearest are the crowd, which reads its poses from a texture in the
   vertex stage. A crowd that stands in its bind pose or is missing is a failure; take a picture:
     adb exec-out screencap -p > district_crowd.png
   (in a command prompt; Windows PowerShell's > spoils the picture)
8. The reference plan 1.9 asks for, the older games' frame rate in Play, with the APKs of the same build (the user taps for each):
     adb install -r build-m8-android-arm64\apk\ThirdPerson.apk
     adb install -r build-m8-android-arm64\apk\PhysicsShooter.apk
   and for each, as in step 3 but with no scene:
     adb shell am start -n com.gameengine.thirdperson/android.app.NativeActivity --es autopilot 1
     adb shell am start -n com.gameengine.physicsshooter/android.app.NativeActivity --es autopilot 1
   Nobody plays, so only lines with their 600 ticks, or drawn before the shooter's run is lost, say anything about Play.
9. The device tests, with the phone cool and nothing else open (in the same command prompt):
     powershell -File cmake/scripts/run_android_tests.ps1 -BuildDir build-m8-android-arm64 -OutFile docs/evidence/m12-phone/device_tests.txt
   Milestone 11's run had 598 passed and 2 failed, both known differences of numbers on arm64.
10. Put the logs beside this file and the budget to the user.
