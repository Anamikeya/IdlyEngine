#include <engine/editor/TickFiber.hpp>
#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <xmmintrin.h>

namespace engine::editor {
namespace {
// What the linker reserved for the main thread's stack.
std::size_t main_stack_reserve() {
    const auto *base = reinterpret_cast<const char *>(GetModuleHandleW(nullptr));
    const auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
    return std::size_t(reinterpret_cast<const IMAGE_NT_HEADERS *>(base + dos->e_lfanew)->OptionalHeader.SizeOfStackReserve);
}
}

TickFiber::~TickFiber() {
    if (stopped_) std::abort(); // A bug of the host's: see the header.
    if (fiber_) DeleteFiber(fiber_);
}

Result<void> TickFiber::prepare() {
    if (fiber_) return {};
    const auto failed = [](const char *what) {
        return fail(ErrorCode::Internal, std::string("Scripts cannot be stopped: ") + what + " failed, error " + std::to_string(GetLastError()));
    };
    if (!IsThreadAFiber() && !ConvertThreadToFiberEx(nullptr, FIBER_FLAG_FLOAT_SWITCH)) return failed("ConvertThreadToFiberEx");
    fiber_ = CreateFiberEx(0, std::max(main_stack_reserve(), std::size_t{1} << 20), FIBER_FLAG_FLOAT_SWITCH, &TickFiber::entry, this);
    if (!fiber_) return failed("CreateFiberEx");
    return {};
}

bool TickFiber::run(std::function<void()> work) {
    work_ = std::move(work);
    mode_ = _mm_getcsr(); // All of it: x64 code calculates with SSE only.
    return enter();
}
bool TickFiber::go_on() { return enter(); }
bool TickFiber::enter() {
    caller_ = GetCurrentFiber();
    inside_ = true;
    stopped_ = false;
    SwitchToFiber(fiber_);
    inside_ = false;
    if (failure_) std::rethrow_exception(std::exchange(failure_, nullptr));
    return !stopped_;
}
void TickFiber::stop() {
    stopped_ = true;
    SwitchToFiber(caller_);
}

// One piece of work after another; returning from here would end the thread.
void __stdcall TickFiber::entry(void *data) {
    auto &self = *static_cast<TickFiber *>(data);
    for (;;) {
        _mm_setcsr(self.mode_);
        try {
            self.work_();
        } catch (...) {
            self.failure_ = std::current_exception();
        }
        self.work_ = nullptr;
        SwitchToFiber(self.caller_);
    }
}

} // namespace engine::editor
