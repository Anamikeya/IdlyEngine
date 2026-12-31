#include "texture_codec.h"
#include <algorithm>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>

#ifdef _WIN32
#include <windows.h>
#endif
#if defined(_MSC_VER) && defined(_M_X64)
#include <intrin.h>
#endif

#ifdef ENGINE_PACKAGE_HAVE_ENCODERS
#include <astcenc.h>
#define STB_DXT_IMPLEMENTATION
#define STB_DXT_STATIC
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4505) // stb_dxt's functions that are not used here.
// `minp` and `maxp` in stb__OptimizeColorsBlock: its loop always sets them, which cl does not see when it inlines less
// (/Ob1, RelWithDebInfo: the windows-msvc-ci preset). Code generation gives these, so SYSTEM does not silence them.
#pragma warning(disable : 4701 4703)
#elif defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized" // The same two.
#endif
#include <stb_dxt.h>
#ifdef _MSC_VER
#pragma warning(pop)
#elif defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
#endif

namespace engine::package {

bool processor_runs_encoders() {
#if defined(_MSC_VER) && defined(_M_X64)
    int registers[4]{}; // Asked of the processor itself: IsProcessorFeaturePresent does not know these on every Windows 10.
    __cpuid(registers, 1);
    return encoders_run_with(std::uint32_t(registers[2]));
#else
    return true;
#endif
}

void give_way() {
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
}

#ifndef ENGINE_PACKAGE_HAVE_ENCODERS

std::string_view texture_encoder_name() { return {}; }
struct TextureEncoders::State {};
TextureEncoders::TextureEncoders(unsigned) {}
TextureEncoders::~TextureEncoders() = default;
void TextureEncoders::cancel() {}
Result<assets::BlockTexture> TextureEncoders::encode(const std::vector<assets::TextureData> &, assets::TextureUse, assets::BlockFormat, unsigned, unsigned,
                                                     const std::atomic<bool> *) {
    return fail(ErrorCode::InvalidState, "this build has no texture encoders");
}

#else

namespace {
using assets::BlockFormat;
using assets::TextureUse;

Error encoder_error(astcenc_error error, const char *at) {
    return fail(ErrorCode::InvalidState, std::string("the ASTC encoder failed at ") + at + ": " + astcenc_get_error_string(error));
}
struct FreeContext {
    void operator()(astcenc_context *context) const { astcenc_context_free(context); }
};
using Context = std::unique_ptr<astcenc_context, FreeContext>;

void encode_bc_rows(const assets::TextureData &level, BlockFormat format, std::uint8_t *out, std::atomic<std::uint32_t> &next,
                    const std::atomic<bool> *stop) {
    const std::uint32_t wide = (level.width + 3) / 4, rows = (level.height + 3) / 4;
    const auto bytes = assets::block_bytes(format);
    for (auto row = next++; row < rows && !(stop && stop->load()); row = next++)
        for (std::uint32_t column = 0; column < wide; ++column) {
            std::uint8_t rgba[64], rg[32];
            for (std::uint32_t i = 0; i < 16; ++i) { // Past the edge, the edge again.
                const auto x = std::min(column * 4 + i % 4, level.width - 1), y = std::min(row * 4 + i / 4, level.height - 1);
                const auto *texel = &level.pixels[(std::size_t(y) * level.width + x) * 4];
                std::memcpy(rgba + i * 4, texel, 4);
                rg[i * 2] = texel[0];
                rg[i * 2 + 1] = texel[1];
            }
            auto *block = out + (std::size_t(row) * wide + column) * bytes;
            if (format == BlockFormat::Bc5) stb_compress_bc5_block(block, rg);
            else stb_compress_dxt_block(block, rgba, format == BlockFormat::Bc3 ? 1 : 0, STB_DXT_HIGHQUAL);
        }
}
} // namespace

std::string_view texture_encoder_name() { return "astcenc 2026 medium, stb_dxt 1.08b highqual, mips 1"; }

struct TextureEncoders::State {
    using Kind = std::tuple<BlockFormat, TextureUse>;
    std::mutex lock;
    std::map<Kind, Context> tables; // Before `working`, which hangs on them and must go first.
    std::deque<std::map<Kind, Context>> working;
    std::vector<astcenc_context *> running; // Held by `lock`: those that cancel() reaches.

    Result<astcenc_context *> context(BlockFormat format, TextureUse use, unsigned slot) {
        const Kind kind{format, use};
        if (const auto found = working[slot].find(kind); found != working[slot].end()) return found->second.get();
        const auto parent = table(kind);
        if (!parent) return parent.error();
        astcenc_context *raw = nullptr;
        if (const auto error = astcenc_context_alloc(nullptr, 1, &raw, parent.value()); error != ASTCENC_SUCCESS) return encoder_error(error, "its start");
        return working[slot].emplace(kind, Context(raw)).first->second.get();
    }
    Result<astcenc_context *> table(const Kind &kind) {
        const std::scoped_lock held(lock);
        if (const auto found = tables.find(kind); found != tables.end()) return found->second.get();
        const auto [format, use] = kind;
        const auto side = assets::block_side(format);
        astcenc_config config{};
        if (const auto error = astcenc_config_init(use == TextureUse::Color ? ASTCENC_PRF_LDR_SRGB : ASTCENC_PRF_LDR, side, side, 1, ASTCENC_PRE_MEDIUM,
                                                   use == TextureUse::Normal ? unsigned(ASTCENC_FLG_MAP_NORMAL) : 0u, &config);
            error != ASTCENC_SUCCESS)
            return encoder_error(error, "its settings");
        astcenc_context *raw = nullptr;
        if (const auto error = astcenc_context_alloc(&config, 1, &raw, nullptr); error != ASTCENC_SUCCESS) return encoder_error(error, "its start");
        return tables.emplace(kind, Context(raw)).first->second.get();
    }
};

TextureEncoders::TextureEncoders(unsigned slots) : state_(std::make_unique<State>()) {
    state_->working.resize(std::max(slots, 1u));
    // stb_dxt makes its tables at the first colour block it is given, with no lock.
    static std::once_flag once;
    std::call_once(once, [] {
        const std::uint8_t black[64]{};
        std::uint8_t block[16];
        stb_compress_dxt_block(block, black, 0, STB_DXT_HIGHQUAL);
    });
}
TextureEncoders::~TextureEncoders() {
    if (state_) state_->working.clear();
}
void TextureEncoders::cancel() {
    const std::scoped_lock held(state_->lock);
    for (auto *context : state_->running) (void)astcenc_compress_cancel(context);
}

Result<assets::BlockTexture> TextureEncoders::encode(const std::vector<assets::TextureData> &levels, TextureUse use, BlockFormat format, unsigned slot,
                                                     unsigned threads, const std::atomic<bool> *stop) {
    assets::BlockTexture out;
    out.use = use;
    out.format = format;
    out.width = levels.front().width;
    out.height = levels.front().height;
    std::size_t total = 0;
    for (const auto &level : levels) total += assets::level_bytes(format, level.width, level.height);
    out.blocks.resize(total);
    astcenc_context *context = nullptr;
    Context many; // Its own for a picture that several threads share.
    if (assets::is_astc(format)) {
        if (threads > 1) {
            const auto tables = state_->table({format, use});
            if (!tables) return tables.error();
            if (const auto error = astcenc_context_alloc(nullptr, threads, &context, tables.value()); error != ASTCENC_SUCCESS) return encoder_error(error, "its start");
            many.reset(context);
        } else {
            const auto own = state_->context(format, use, slot);
            if (!own) return own.error();
            context = own.value();
        }
    }
    // On the list while it runs; off it before `many` is let go of.
    struct Running {
        State &state;
        astcenc_context *context;
        Running(State &s, astcenc_context *c) : state(s), context(c) {
            const std::scoped_lock held(state.lock);
            if (context) state.running.push_back(context);
        }
        ~Running() {
            const std::scoped_lock held(state.lock);
            std::erase(state.running, context);
        }
        Running(const Running &) = delete;
        Running &operator=(const Running &) = delete;
    } const running(*state_, context);
    const auto stopped = [&] { return stop && stop->load(); };
    // A normal's x in red, green and blue and its y in alpha, as two numbers apart are held best; a mask has no alpha.
    const auto swizzle = use == TextureUse::Normal ? astcenc_swizzle{ASTCENC_SWZ_R, ASTCENC_SWZ_R, ASTCENC_SWZ_R, ASTCENC_SWZ_G}
                                                   : astcenc_swizzle{ASTCENC_SWZ_R, ASTCENC_SWZ_G, ASTCENC_SWZ_B, use == TextureUse::Mask ? ASTCENC_SWZ_1 : ASTCENC_SWZ_A};
    std::size_t at = 0;
    for (const auto &level : levels) {
        if (stopped()) return fail(ErrorCode::InvalidState, "stopped");
        auto *blocks = out.blocks.data() + at;
        const auto size = assets::level_bytes(format, level.width, level.height);
        std::atomic<int> failed{ASTCENC_SUCCESS};
        std::atomic<std::uint32_t> next{0};
        void *slice = const_cast<std::uint8_t *>(level.pixels.data()); // The encoder only reads it.
        astcenc_image image{level.width, level.height, 1, ASTCENC_TYPE_U8, &slice};
        const auto work = [&](unsigned index) {
            if (!context) {
                encode_bc_rows(level, format, blocks, next, stop);
                return;
            }
            if (const auto error = astcenc_compress_image(context, &image, &swizzle, blocks, size, index); error != ASTCENC_SUCCESS) failed = error;
        };
        std::vector<std::thread> others;
        if (std::size_t(level.width) * level.height >= 128 * 128) // A smaller one is done before they have started.
            for (unsigned i = 1; i < threads; ++i)
                others.emplace_back([&work, i] {
                    give_way();
                    work(i);
                });
        work(0);
        for (auto &thread : others) thread.join();
        if (failed != ASTCENC_SUCCESS) return encoder_error(astcenc_error(failed.load()), "a picture");
        if (stopped()) return fail(ErrorCode::InvalidState, "stopped"); // The level may be half done.
        if (context) (void)astcenc_compress_reset(context);
        at += size;
    }
    return out;
}

#endif

} // namespace engine::package
