#pragma once
// What a game's activity asks of the phone beyond its window and touches (Milestone 8): the bars hidden while it
// plays, how heavy a picture this phone is given, and the extras a PC passes when it starts the app to measure it.
#include <android_native_app_glue.h>
#include <engine/runtime/phone_graphics.h>

#include <string>

namespace engine::android_host {

// A string extra of the intent that started the activity (adb shell am start ... -e key value), or empty.
std::string intent_extra(android_app *activity, const char *key);

// Hides the status and navigation bars each time the window gains focus; a swipe from the edge shows them for a
// moment (Android 11 and later). Call once, at the start of android_main. Android lets only its main thread do this,
// so it is done from the activity's focus callback, which runs there.
void keep_system_bars_hidden(android_app *activity);
// Whether the last attempt hid them; false until the window has had focus. Why not, for the log, when it failed.
bool system_bars_hidden();
std::string system_bars_problem();

// How the scene is drawn (engine/runtime/phone_graphics.h): the engine's defaults, then the game's phone_graphics line
// (Milestone 13), then the intent's extras: -e scale 0.6 -e msaa 1 -e fxaa 0 -e shadows 0..3 -e autopilot 1, and since
// Milestone 12, for the engine's own game host only, -e scene district_2000.scene -e skinned 0..4096, and since Milestone 14 -e time_pictures 300,1500,2700
// -e resume 1 -e fill_memory 1200 (docs/PLAYER.md).
runtime::PhoneGraphics phone_graphics(android_app *activity, const runtime::ProjectPhoneGraphics &project);

} // namespace engine::android_host
