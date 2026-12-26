#pragma once
// What a game's activity asks of the phone beyond its window and touches (Milestone 8): the bars hidden while it
// plays, how heavy a picture this phone is given, and the extras a PC passes when it starts the app to measure it.
#include <android_native_app_glue.h>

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

// How the scene is drawn on a phone. On a Redmi A4 (Adreno 611, 1640x720) a game is held back by the pixels the GPU
// fills, not the CPU: Dead Signal's waves ran at 18-19 fps at full size with 4x MSAA, 41-43 at 60% size, 48-51 without
// MSAA, and 55-57 with low shadows as well.
struct PhoneGraphics {
	float scale = 0.6f;          // Of the window's pixels the scene is drawn at; the UI stays sharp.
	unsigned msaa = 1;           // Samples.
	bool fxaa = true;
	int shadows = 1;             // The most a scene gets: engine::ShadowQuality as a number, 0 (off) to 3.
	double shadow_distance = 30; // The furthest shadows reach, in metres.
	bool autopilot = false;      // The game plays itself, where it can (for measuring); where it cannot, Play is pressed for it.
	int skinned = -1;            // Of a horde, the nearest agents drawn with a skeleton of their own; -1 leaves the engine's number.
	std::string scene;           // The scene the game opens with, by its name in Game.project; empty for the game's own.
};
// The defaults, changed by the intent's extras: -e scale 0.6 -e msaa 1 -e fxaa 0 -e shadows 0..3 -e autopilot 1, and since
// Milestone 12, for the engine's own game host only, -e scene district_2000.scene -e skinned 0..4096.
PhoneGraphics phone_graphics(android_app *activity);
std::string describe(const PhoneGraphics &);

} // namespace engine::android_host
