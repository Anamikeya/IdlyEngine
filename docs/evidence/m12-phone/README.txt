Milestone 12, slice 9: the district on the phone. NOT MEASURED, 2026-12-26

`adb devices -l` listed no device on 2026-12-26, and nothing was done to pair or connect one. So every number the plan wanted
from the phone is missing. The APK was built and never installed.

  Pieces    fps    slowest frame    ticks in 10 s    CPU ms a frame (mean)    GPU ms (one frame)    start of the run
   2,000    NOT MEASURED
   6,000    NOT MEASURED
  10,000    NOT MEASURED
  20,000    NOT MEASURED

Not measured either: the chip's name and its CPU cores, the Play frame rate of the older APKs (plan 1.9's reference), the device tests, the texture read in the vertex stage (audit proof, criterion 18), the level bias of 2,
the drawing of instance sets on the phone's GPU, the load time with levels, and what the phone's budget should be.
Until it is measured the provisional budget stays plan decision 6's option B (reasoned): 6,000 pieces, 150 agents, 30 fps
at 1640x720, with one shadow cascade and 16 skinned agents.

What was checked on the PC: the pack inside the built District.apk, played by the headless Windows player, 1,800 ticks of each of
its four scenes twice: the same JSON both times, no script error, no issue, 150 agents alive (pack_check.txt).


HOW TO MEASURE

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
     adb shell am start -n com.gameengine.district/android.app.NativeActivity --es autopilot 1 --es scene district_2000.scene
   Wait 90 s with the phone untouched, then:
     adb logcat -d -s GameEngine > district_2000.txt
   The log must say "The autopilot pressed Play" and name the scene in its "Opened" and "Graphics:" lines. The tour repeats
   nothing before 60 s, so the first six lines "... fps; ms a frame ..." after Play are one tour.
   A line with under 600 ticks in 10 s is slow motion: the game does not keep up, whatever the fps says.
   If the app lost the focus (a call, the screen locked), it paused and stays paused: start that size again.
4. Record for each size: the six lines, their mean fps, the slowest frame, the ticks, "its run started in N ms".
   CPU ms are means over the 10 s of each line. The GPU's is the time of one frame, the latest the driver reported, so compare the
   six lines; "GPU time not known" means that the driver does not say: write that, not 0.
5. The budget's own settings are one shadow cascade and 16 skinned agents. The app's defaults are shadows 1 and 48 skinned agents, so
   the runs of step 3 are not the budget's. Add to the command of step 3, at 6000:
     --es skinned 16                    the budget's run: this one is judged against 30 fps and 600 ticks in every line
     --es skinned 16 --es shadows 0     only to see what shadows cost
   Then, with --es skinned 16, the largest of the four sizes that holds 30 fps with 600 ticks in every line.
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
