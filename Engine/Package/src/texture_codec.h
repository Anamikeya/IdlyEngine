#pragma once
// The encoders behind texture_cook.h, one picture's levels at a time.
#include <engine/assets/asset_types.h>
#include <engine/assets/block_texture.h>
#include <engine/core/Result.hpp>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace engine::package {

// Part of every key, so that another encoder or another way of making mips never takes an old file for its own.
std::string_view texture_encoder_name(); // Empty in a build without them.
// Whether a processor whose CPUID leaf 1 gives this in ECX runs what the encoders are built for: SSE4.1 and POPCNT, no more.
constexpr bool encoders_run_with(std::uint32_t cpuid_1_ecx) {
    constexpr std::uint32_t sse41 = 1u << 19, popcnt = 1u << 23;
    return (cpuid_1_ecx & sse41) && (cpuid_1_ecx & popcnt);
}
bool processor_runs_encoders();

// The calling thread works at less than normal priority from here on, so that a PC that packs can still be used.
void give_way();

// Keeps the ASTC encoder's tables and working memory between pictures. Tables are shared; `slot` is the calling worker's
// own working memory, below the number given here.
class TextureEncoders {
public:
    explicit TextureEncoders(unsigned slots);
    ~TextureEncoders();
    TextureEncoders(const TextureEncoders &) = delete;
    TextureEncoders &operator=(const TextureEncoders &) = delete;
    // `threads` above 1: that many work on this picture, for one that is large. Once `stop` is true it gives up between two
    // levels, and with cancel() within one.
    Result<assets::BlockTexture> encode(const std::vector<assets::TextureData> &levels, assets::TextureUse use, assets::BlockFormat format,
                                        unsigned slot, unsigned threads, const std::atomic<bool> *stop);
    // From another thread, with `stop` already true: every encode that runs ends in milliseconds. To be called again until
    // they have ended, since one that is just beginning a level can miss it.
    void cancel();

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace engine::package
