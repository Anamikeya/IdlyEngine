#pragma once
// Where the time of building a frame to draw goes (Milestone 12, slice 0): the parts of EditorSession::frame and of the
// player's frame, added up over the frames built, for the perf log. Wall time on the thread that builds the frame.
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace engine::runtime {

enum class FramePart {
    Physics,   // The editor's edit-mode physics brought in line with the scene; nothing in the player.
    Snapshot,  // Scene::snapshot(), and the editor's selection tags before it.
    Animators, // Animators given to the animation system, which poses them.
    Parts,     // scene_parts and the horde: a mesh binding for each thing drawn.
    Particles, // Emitters and particle batches, and assets nothing uses released now and then.
    Extract,   // renderer::extract_frame: the bindings checked and copied into the frame.
    Cleanup,   // The rest: the snapshot, bindings and maps of this frame freed; the player's list of content problems too.
    Count
};
inline constexpr std::array<std::string_view, std::size_t(FramePart::Count)> frame_part_names{"physics", "snapshot", "animators", "parts", "particles", "extract", "cleanup"};

struct FrameTiming {
    std::uint64_t frames = 0;
    std::array<std::chrono::nanoseconds, std::size_t(FramePart::Count)> parts{};
};

// Laps through one frame: each to() gives the time since the last one to the part just done. Declared before everything
// else the function that builds the frame makes, so its destructor runs after theirs: it counts the frame, whichever way
// the function returns, with what is left as Cleanup.
class FrameTimer {
public:
    explicit FrameTimer(FrameTiming &timing) : timing_(timing) {}
    ~FrameTimer() { to(FramePart::Cleanup); ++timing_.frames; }
    FrameTimer(const FrameTimer &) = delete;
    FrameTimer &operator=(const FrameTimer &) = delete;
    void to(FramePart done) {
        const auto now = std::chrono::steady_clock::now();
        timing_.parts[std::size_t(done)] += std::chrono::duration_cast<std::chrono::nanoseconds>(now - at_);
        at_ = now;
    }

private:
    FrameTiming &timing_;
    std::chrono::steady_clock::time_point at_ = std::chrono::steady_clock::now();
};

} // namespace engine::runtime
