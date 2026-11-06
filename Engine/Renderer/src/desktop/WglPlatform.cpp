#include "WglPlatform.hpp"
#include <backend/platforms/PlatformWGL.h>
#include <atomic>

namespace engine::renderer::detail {
namespace {
using SwapIntervalProc = BOOL(WINAPI *)(int);
constexpr int keep_driver_default = -1;
class SwapIntervalPlatform final : public filament::backend::PlatformWGL {
public:
    std::atomic<int> wanted{keep_driver_default};
protected:
    // Runs on the render thread with the window's context current, which is where wglSwapIntervalEXT applies.
    void commit(SwapChain *swap_chain) noexcept override {
        if (const int interval = wanted.load(std::memory_order_relaxed); interval != applied_ && interval != keep_driver_default) {
            if (!looked_up_) {
                looked_up_ = true;
                swap_interval_ = reinterpret_cast<SwapIntervalProc>(reinterpret_cast<void *>(wglGetProcAddress("wglSwapIntervalEXT")));
            }
            if (swap_interval_) swap_interval_(interval);
            applied_ = interval;
        }
        PlatformWGL::commit(swap_chain);
    }
private:
    int applied_ = keep_driver_default;
    bool looked_up_ = false;
    SwapIntervalProc swap_interval_ = nullptr;
};
} // namespace
struct WglPlatform::Impl { SwapIntervalPlatform platform; };
WglPlatform::WglPlatform() : impl_(std::make_unique<Impl>()) {}
WglPlatform::~WglPlatform() = default;
filament::backend::Platform *WglPlatform::platform() { return &impl_->platform; }
void WglPlatform::set_swap_interval(int interval) { impl_->platform.wanted.store(interval < 0 ? keep_driver_default : interval, std::memory_order_relaxed); }
} // namespace engine::renderer::detail
