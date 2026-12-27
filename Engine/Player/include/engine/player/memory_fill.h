#pragma once
// How much memory a phone lets the game hold (Milestone 14, slice 0): the fill_memory extra. While the game plays on, the
// app takes 100 MiB more every two seconds, filled with bytes that do not compress (Android keeps pages it moves out compressed), and
// goes over what it has so that it stays in use. The last block is what is missing to the total asked for; that is held for a minute and
// given back. At the first sign of trouble (the host calls end(), for Android's warning or when the app loses its window or
// the focus; or little is left to the phone; or it gives no more) everything is given back at once and the test is over.
// The system's side is the host's, so the rules are tested on the PC.
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace engine::player {

struct MemorySystem {
    std::function<long()> own_mib;       // What the app holds in main memory, moved out or not, its share of shared pages.
    std::function<long()> available_mib; // What the system could still give.
    std::function<void *(std::size_t bytes)> take; // Zeroed, a multiple of 8 bytes; null when there is no more.
    std::function<void(void *, std::size_t bytes)> give_back;
};

class MemoryFill {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr long block_mib = 100, least_available_mib = 150; // Below that the phone is already closing other apps.

    explicit MemoryFill(MemorySystem);
    ~MemoryFill();
    MemoryFill(const MemoryFill &) = delete;
    MemoryFill &operator=(const MemoryFill &) = delete;
    // `total_mib`: the most the app may hold in all, own_mib() and what the renderer counts on the GPU.
    void start(int total_mib, Clock::time_point now);
    // Once a frame; what there is to log.
    std::vector<std::string> step(std::size_t gpu_bytes, Clock::time_point now);
    // Gives everything back now, whether or not frames are drawn; what there is to log. Nothing when no test runs.
    std::vector<std::string> end(std::string_view why);
    bool running() const { return running_; }
    long taken_mib() const;

private:
    struct Block { std::uint64_t *words; std::size_t bytes; };
    std::string counts() const;
    void touch();
    MemorySystem system_;
    std::vector<Block> blocks_;
    Clock::time_point next_{}, release_at_{};
    std::uint64_t state_ = 0x9e3779b97f4a7c15u;
    std::size_t touched_block_ = 0, touched_word_ = 0;
    long total_mib_ = 0, gpu_mib_ = 0;
    bool holding_ = false, running_ = false;
};

} // namespace engine::player
