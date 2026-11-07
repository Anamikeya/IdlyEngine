#pragma once
#include <filesystem>
#include <optional>

struct GLFWwindow;
namespace engine::editor {
// The system's file dialogs. They block until closed. Empty when cancelled. `filter` is Win32's "Name\0*.ext\0\0".
std::optional<std::filesystem::path> open_file_dialog(GLFWwindow *owner, const wchar_t *title, const wchar_t *filter);
std::optional<std::filesystem::path> save_file_dialog(GLFWwindow *owner, const wchar_t *title, const wchar_t *filter, const wchar_t *extension);
// A folder, starting in `start` when it is one.
std::optional<std::filesystem::path> choose_folder_dialog(GLFWwindow *owner, const wchar_t *title, const std::filesystem::path &start = {});
} // namespace engine::editor
