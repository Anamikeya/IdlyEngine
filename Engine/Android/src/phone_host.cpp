#include "phone_host.h"

#include <jni.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace engine::android_host {

std::string intent_extra(android_app *activity, const char *key)
{
	JNIEnv *env = nullptr;
	JavaVM *vm = activity->activity->vm;
	if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env) {
		return {};
	}
	std::string value;
	jobject intent = nullptr;
	if (jclass activity_class = env->GetObjectClass(activity->activity->clazz)) {
		if (jmethodID get_intent = env->GetMethodID(activity_class, "getIntent", "()Landroid/content/Intent;")) {
			intent = env->CallObjectMethod(activity->activity->clazz, get_intent);
		}
		env->DeleteLocalRef(activity_class);
	}
	if (intent) {
		jclass intent_class = env->GetObjectClass(intent);
		jmethodID get_extra = env->GetMethodID(intent_class, "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;");
		jstring name = env->NewStringUTF(key);
		if (auto text = get_extra ? static_cast<jstring>(env->CallObjectMethod(intent, get_extra, name)) : nullptr) {
			if (const char *chars = env->GetStringUTFChars(text, nullptr)) {
				value = chars;
				env->ReleaseStringUTFChars(text, chars);
			}
			env->DeleteLocalRef(text);
		}
		env->DeleteLocalRef(name);
		env->DeleteLocalRef(intent_class);
		env->DeleteLocalRef(intent);
	}
	if (env->ExceptionCheck()) {
		env->ExceptionClear();
	}
	vm->DetachCurrentThread();
	return value;
}

namespace {

std::atomic<bool> bars_hidden{false};
std::mutex problem_mutex;
std::string bars_problem = "the window has not had focus yet";
void (*focus_before)(ANativeActivity *, int) = nullptr;

// On Android's main thread, with its JNIEnv. Empty when the bars were hidden.
std::string hide_bars(JNIEnv *env, jobject activity)
{
	std::string problem;
	const auto failed = [&](const char *what) {
		if (env->ExceptionCheck()) {
			env->ExceptionClear();
			if (problem.empty()) {
				problem = std::string(what) + " threw";
			}
			return true;
		}
		return false;
	};
	jclass activity_class = env->GetObjectClass(activity);
	jmethodID get_window = env->GetMethodID(activity_class, "getWindow", "()Landroid/view/Window;");
	jobject window = get_window ? env->CallObjectMethod(activity, get_window) : nullptr;
	env->DeleteLocalRef(activity_class);
	if (failed("getWindow") || !window) {
		return problem.empty() ? "no window" : problem;
	}
	jclass window_class = env->GetObjectClass(window);
	// Absent before Android 11.
	jmethodID get_controller = env->GetMethodID(window_class, "getInsetsController", "()Landroid/view/WindowInsetsController;");
	jobject controller = !failed("getInsetsController (Android 11 is needed)") && get_controller ? env->CallObjectMethod(window, get_controller) : nullptr;
	env->DeleteLocalRef(window_class);
	env->DeleteLocalRef(window);
	if (failed("getInsetsController") || !controller) {
		return problem.empty() ? "no insets controller" : problem;
	}
	jclass types = env->FindClass("android/view/WindowInsets$Type");
	if (!failed("WindowInsets.Type") && types) {
		const jint bars = env->CallStaticIntMethod(types, env->GetStaticMethodID(types, "systemBars", "()I"));
		jclass controller_class = env->GetObjectClass(controller);
		constexpr jint show_by_swipe = 2; // WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
		env->CallVoidMethod(controller, env->GetMethodID(controller_class, "setSystemBarsBehavior", "(I)V"), show_by_swipe);
		if (!failed("setSystemBarsBehavior")) {
			env->CallVoidMethod(controller, env->GetMethodID(controller_class, "hide", "(I)V"), bars);
			failed("hide");
		}
		env->DeleteLocalRef(controller_class);
		env->DeleteLocalRef(types);
	}
	env->DeleteLocalRef(controller);
	return problem;
}

void on_focus(ANativeActivity *activity, int focused)
{
	if (focused) {
		std::string problem = hide_bars(activity->env, activity->clazz);
		bars_hidden = problem.empty();
		const std::lock_guard lock(problem_mutex);
		bars_problem = std::move(problem);
	}
	if (focus_before) {
		focus_before(activity, focused);
	}
}

} // namespace

void keep_system_bars_hidden(android_app *activity)
{
	ANativeActivityCallbacks *callbacks = activity->activity->callbacks;
	if (callbacks->onWindowFocusChanged != on_focus) {
		focus_before = callbacks->onWindowFocusChanged;
		callbacks->onWindowFocusChanged = on_focus;
	}
}

bool system_bars_hidden()
{
	return bars_hidden;
}

std::string system_bars_problem()
{
	const std::lock_guard lock(problem_mutex);
	return bars_problem;
}

PhoneGraphics phone_graphics(android_app *activity)
{
	PhoneGraphics g;
	const auto extra = [&](const char *key) { return intent_extra(activity, key); };
	if (const auto v = extra("scale"); !v.empty()) {
		// "nan" reads as NaN, which std::clamp passes through: it counts as 0, as text that is not a number does.
		const float scale = std::strtof(v.c_str(), nullptr);
		g.scale = std::clamp(std::isnan(scale) ? 0.0f : scale, 0.25f, 1.0f);
	}
	if (const auto v = extra("msaa"); !v.empty()) {
		g.msaa = static_cast<unsigned>(std::clamp(std::atoi(v.c_str()), 1, 4));
	}
	if (const auto v = extra("fxaa"); !v.empty()) {
		g.fxaa = v != "0";
	}
	if (const auto v = extra("shadows"); !v.empty()) {
		g.shadows = std::clamp(std::atoi(v.c_str()), 0, 3);
	}
	g.autopilot = extra("autopilot") == "1";
	if (const auto v = extra("skinned"); !v.empty()) {
		g.skinned = std::clamp(std::atoi(v.c_str()), 0, 4096);
	}
	g.scene = extra("scene");
	return g;
}

std::string describe(const PhoneGraphics &g)
{
	char line[160];
	std::snprintf(line, sizeof line, "Graphics: scale %.2f, msaa %u, fxaa %d, shadows up to %d within %.0f m%s", static_cast<double>(g.scale), g.msaa,
		g.fxaa ? 1 : 0, g.shadows, g.shadow_distance, g.autopilot ? ", autopilot" : "");
	std::string text = line;
	if (g.skinned >= 0) {
		text += ", at most " + std::to_string(g.skinned) + " agents skinned";
	}
	if (!g.scene.empty()) {
		text += ", scene " + g.scene;
	}
	return text;
}

} // namespace engine::android_host
