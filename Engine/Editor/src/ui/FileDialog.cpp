#define GLFW_EXPOSE_NATIVE_WIN32
#define GLFW_INCLUDE_NONE
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <shobjidl.h>
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#include "FileDialog.hpp"
#include <array>

namespace engine::editor {
namespace {
OPENFILENAMEW dialog_settings(GLFWwindow *owner, const wchar_t *title, const wchar_t *filter, std::array<wchar_t, 4096> &file) {
    OPENFILENAMEW settings{};
    settings.lStructSize = sizeof settings;
    settings.hwndOwner = owner ? glfwGetWin32Window(owner) : nullptr;
    settings.lpstrFilter = filter;
    settings.lpstrFile = file.data();
    settings.nMaxFile = DWORD(file.size());
    settings.lpstrTitle = title;
    return settings;
}
}
std::optional<std::filesystem::path> open_file_dialog(GLFWwindow *owner, const wchar_t *title, const wchar_t *filter) {
    std::array<wchar_t, 4096> file{};
    auto settings = dialog_settings(owner, title, filter, file);
    settings.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&settings)) return std::nullopt;
    return std::filesystem::path(file.data());
}
std::optional<std::filesystem::path> save_file_dialog(GLFWwindow *owner, const wchar_t *title, const wchar_t *filter, const wchar_t *extension) {
    std::array<wchar_t, 4096> file{};
    auto settings = dialog_settings(owner, title, filter, file);
    settings.lpstrDefExt = extension;
    settings.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&settings)) return std::nullopt;
    return std::filesystem::path(file.data());
}
std::optional<std::filesystem::path> choose_folder_dialog(GLFWwindow *owner, const wchar_t *title, const std::filesystem::path &start) {
    // The common item dialog, as Explorer's own folder pickers are. COM may be on already on this thread, in this mode.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    std::optional<std::filesystem::path> chosen;
    IFileOpenDialog *dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        DWORD options = 0;
        if (SUCCEEDED(dialog->GetOptions(&options))) dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        dialog->SetTitle(title);
        std::error_code ec;
        if (!start.empty() && std::filesystem::is_directory(start, ec)) {
            IShellItem *folder = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
                dialog->SetFolder(folder);
                folder->Release();
            }
        }
        if (SUCCEEDED(dialog->Show(owner ? glfwGetWin32Window(owner) : nullptr))) {
            IShellItem *item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    chosen = std::filesystem::path(path);
                    CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dialog->Release();
    }
    if (SUCCEEDED(com)) CoUninitialize();
    return chosen;
}
} // namespace engine::editor
