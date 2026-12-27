#pragma once
// Runs a tick on a stack of its own, a Windows fiber of the same thread, so that it can stop half way, between two lines of
// a script, and the editor's loop go on (Milestone 13, slice 3c; docs/MILESTONE_13_PLAN.md, 2.3). Tried before in
// Tests/Scripting/fiber_trial_tests.cpp. The player has none of it: runtime::PlaySessionOptions::TickRunner is the seam.
#include <engine/core/Result.hpp>
#include <cstddef>
#include <exception>
#include <functional>

namespace engine::editor {

// Of one thread, the one that calls it. One piece of work at a time.
class TickFiber {
public:
    TickFiber() = default;
    // Not while it is stopped: the C++ objects on its stack would be lost. Run it to its end first.
    ~TickFiber();
    TickFiber(const TickFiber &) = delete;
    TickFiber &operator=(const TickFiber &) = delete;

    // Makes the stack, once: at least as large as the one the linker gave the program's main thread, which is where ticks
    // run otherwise. The thread becomes a fiber itself and stays one.
    Result<void> prepare();
    // Starts the work, which then has the caller's floating-point mode (rounding, tiny numbers), and goes on with it. True
    // once it has ended, false when it stopped. An exception that leaves the work comes out here, on the caller's stack.
    // run() needs prepare() to have succeeded, and nothing stopped.
    bool run(std::function<void()> work);
    bool go_on();
    // From inside the work: back to where run() or go_on() was called, until go_on().
    void stop();
    bool inside() const { return inside_; }
    bool stopped() const { return stopped_; }

private:
    static void __stdcall entry(void *self);
    bool enter();
    std::function<void()> work_;
    std::exception_ptr failure_;
    void *caller_ = nullptr;
    void *fiber_ = nullptr;
    unsigned mode_ = 0; // The caller's, as the work begins.
    bool inside_ = false, stopped_ = false;
};

} // namespace engine::editor
