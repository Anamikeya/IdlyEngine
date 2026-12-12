#pragma once
// Filament's Windows OpenGL platform with one addition: the swap interval, which it leaves to the driver. The player
// turns vsync on and off with it (Milestone 7, D6); a host that never asks keeps the driver's own, as the editor does.
// Kept apart so that <windows.h> stays out of the renderer's other files.
#include <memory>

namespace filament::backend { class Platform; }

namespace engine::renderer::detail {
class WglPlatform {
    struct Impl;
    std::unique_ptr<Impl> impl_;
public:
    WglPlatform();
    ~WglPlatform();
    WglPlatform(const WglPlatform &) = delete;
    WglPlatform &operator=(const WglPlatform &) = delete;
    filament::backend::Platform *platform();
    // 1 waits for the display's refresh, 0 does not. Takes effect at the next frame shown, on Filament's render thread.
    void set_swap_interval(int interval);
};
} // namespace engine::renderer::detail
