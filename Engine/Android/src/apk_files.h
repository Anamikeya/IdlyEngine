#pragma once
// Files the APK carries, copied to the app's own storage where the engine reads files (Milestone 8): the game's pack and
// the renderer's materials. A copy is made only when the file there differs from the APK's.
#include <android/asset_manager.h>
#include <filesystem>
#include <string>
#include <vector>

namespace engine::android_host {

// Copies the APK's asset to `file` unless that already holds the same bytes, judged by the size and the first and last
// 64 KB (a pack's index, with every file's SHA-256, is at its start). Empty on success, else what went wrong.
std::string copy_asset(AAssetManager *assets, const std::string &asset, const std::filesystem::path &file);
// The names of the files in one of the APK's asset folders, not its subfolders.
std::vector<std::string> asset_folder(AAssetManager *assets, const std::string &folder);

} // namespace engine::android_host
