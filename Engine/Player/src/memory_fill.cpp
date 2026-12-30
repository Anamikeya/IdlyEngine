#include <engine/player/memory_fill.h>

#include <algorithm>
#include <utility>

namespace engine::player {
namespace {
constexpr std::size_t mib = 1024 * 1024, page_words = 4096 / sizeof(std::uint64_t);
} // namespace

MemoryFill::MemoryFill(MemorySystem system) : system_(std::move(system)) {}
MemoryFill::~MemoryFill() {
    for (const auto &block : blocks_) system_.give_back(block.words, block.bytes);
}

void MemoryFill::start(int total_mib, Clock::time_point now) {
    (void)end("started again");
    total_mib_ = total_mib;
    holding_ = false;
    running_ = true;
    next_ = now + std::chrono::seconds(10); // The game is on its feet by then.
}

long MemoryFill::taken_mib() const {
    std::size_t bytes = 0;
    for (const auto &block : blocks_) bytes += block.bytes;
    return long(bytes / mib);
}

std::string MemoryFill::counts() const {
    const long own = system_.own_mib();
    return "taken " + std::to_string(taken_mib()) + " MiB; the app holds " + std::to_string(own + gpu_mib_) + " MiB, " + std::to_string(gpu_mib_) +
           " of them on the GPU; the phone has " + std::to_string(system_.available_mib()) + " MiB available";
}

// A few pages a frame: over a gigabyte in about five seconds.
void MemoryFill::touch() {
    for (int i = 0; i < 1000 && !blocks_.empty(); ++i) {
        if (touched_block_ >= blocks_.size()) touched_block_ = 0;
        const auto &block = blocks_[touched_block_];
        block.words[touched_word_] += 1;
        touched_word_ += page_words;
        if (touched_word_ >= block.bytes / sizeof(std::uint64_t)) {
            touched_word_ = 0;
            ++touched_block_;
        }
    }
}

std::vector<std::string> MemoryFill::end(std::string_view why) {
    if (!running_) return {};
    running_ = false;
    std::vector<std::string> said{"memory test: over, " + std::string(why) + "; " + counts()};
    for (const auto &block : blocks_) system_.give_back(block.words, block.bytes);
    blocks_.clear();
    touched_block_ = touched_word_ = 0;
    said.push_back("memory test: given back; " + counts());
    return said;
}

std::vector<std::string> MemoryFill::step(std::size_t gpu_bytes, Clock::time_point now) {
    if (!running_) return {};
    gpu_mib_ = long(gpu_bytes / mib);
    touch();
    if (now < next_) return {};
    next_ = now + std::chrono::seconds(2);
    if (system_.available_mib() < least_available_mib) return end("the phone has little left");
    if (holding_) return now >= release_at_ ? end("held for a minute") : std::vector<std::string>{};
    const long missing = std::min(total_mib_ - system_.own_mib() - gpu_mib_, block_mib);
    if (missing <= 0) {
        holding_ = true;
        release_at_ = now + std::chrono::seconds(60);
        return {"memory test: full, " + std::to_string(total_mib_) + " MiB were asked for; " + counts() + "; held for a minute"};
    }
    const std::size_t bytes = std::size_t(missing) * mib;
    auto *words = static_cast<std::uint64_t *>(system_.take(bytes));
    if (!words) return end("the phone gave no more");
    for (std::size_t i = 0; i < bytes / sizeof(std::uint64_t); ++i) {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 7;
        state_ ^= state_ << 17;
        words[i] = state_;
    }
    blocks_.push_back({words, bytes});
    return {"memory test: " + counts()};
}

} // namespace engine::player
