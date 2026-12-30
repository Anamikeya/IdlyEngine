#include <engine/package/texture_cook.h>
#include "texture_codec.h"
#include <engine/assets/importers.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <fstream>
#include <map>
#include <mutex>
#include <system_error>
#include <thread>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace engine::package {
namespace {
namespace fs = std::filesystem;
using assets::BlockFormat;
using assets::TextureCompress;
using assets::TextureData;
using assets::TextureUse;

constexpr std::size_t name_hash_digits = 16;
// A picture of more texels than this is made by all threads together, after the others, so that the last one does not
// leave fifteen of sixteen waiting.
constexpr std::uint64_t large_picture = 1024 * 1024;

// ---- Mips --------------------------------------------------------------------------------------------------------------
// As the lab made them (AI_Filament, src/textures/codec.cpp): each level from the one before it, each texel the mean of
// those it covers, one at the edge of an odd size by the part that is in it.

double light_of(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
struct LightTables {
    std::array<float, 256> light{};  // Of each sRGB byte.
    std::array<float, 256> from{};   // The least light that rounds to each byte.
    LightTables() {
        for (std::size_t i = 0; i < 256; ++i) {
            light[i] = float(light_of(double(i) / 255));
            from[i] = i ? float(light_of((double(i) - 0.5) / 255)) : -1.0f;
        }
    }
};
const LightTables &tables() {
    static const LightTables made;
    return made;
}
std::uint8_t byte_of(float value) { return std::uint8_t(std::lround(std::clamp(value, 0.0f, 1.0f) * 255)); }
std::uint8_t srgb_of(float light) {
    const auto &from = tables().from;
    return std::uint8_t(std::upper_bound(from.begin() + 1, from.end(), light) - from.begin() - 1);
}
using Arrow = std::array<float, 3>;
Arrow one_long(Arrow a) {
    const float length = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    return length > 1e-6f ? Arrow{a[0] / length, a[1] / length, a[2] / length} : Arrow{0, 0, 1};
}

TextureData resized(const TextureData &from, TextureUse use, std::uint32_t width, std::uint32_t height) {
    TextureData to;
    to.width = width;
    to.height = height;
    to.srgb = from.srgb;
    to.pixels.resize(std::size_t(width) * height * 4);
    const auto &light = tables().light;
    const double sx = double(from.width) / width, sy = double(from.height) / height;
    for (std::uint32_t y = 0; y < height; ++y) {
        const double y0 = y * sy, y1 = (y + 1) * sy;
        const auto last_row = std::min(std::uint32_t(std::ceil(y1 - 1e-9)), from.height);
        for (std::uint32_t x = 0; x < width; ++x) {
            const double x0 = x * sx, x1 = (x + 1) * sx;
            const auto last_column = std::min(std::uint32_t(std::ceil(x1 - 1e-9)), from.width);
            double sum[4]{}, weight = 0;
            for (auto j = std::uint32_t(y0); j < last_row; ++j) {
                const double tall = std::min(y1, j + 1.0) - std::max(y0, double(j));
                for (auto i = std::uint32_t(x0); i < last_column; ++i) {
                    const double part = (std::min(x1, i + 1.0) - std::max(x0, double(i))) * tall;
                    const auto *p = &from.pixels[(std::size_t(j) * from.width + i) * 4];
                    Arrow a;
                    if (use == TextureUse::Normal) a = one_long({float(p[0]) / 127.5f - 1, float(p[1]) / 127.5f - 1, float(p[2]) / 127.5f - 1});
                    else if (use == TextureUse::Color) a = {light[p[0]], light[p[1]], light[p[2]]};
                    else a = {float(p[0]) / 255, float(p[1]) / 255, float(p[2]) / 255};
                    for (std::size_t c = 0; c < 3; ++c) sum[c] += part * double(a[c]);
                    sum[3] += part * p[3] / 255;
                    weight += part;
                }
            }
            auto *q = &to.pixels[(std::size_t(y) * width + x) * 4];
            Arrow mean{float(sum[0] / weight), float(sum[1] / weight), float(sum[2] / weight)};
            if (use == TextureUse::Normal) mean = one_long(mean);
            for (std::size_t c = 0; c < 3; ++c)
                q[c] = use == TextureUse::Normal ? byte_of(mean[c] * 0.5f + 0.5f) : use == TextureUse::Color ? srgb_of(mean[c]) : byte_of(mean[c]);
            q[3] = byte_of(float(sum[3] / weight));
        }
    }
    return to;
}

// ---- Jobs --------------------------------------------------------------------------------------------------------------

bool starts_with(std::span<const std::uint8_t> bytes, std::initializer_list<std::uint8_t> mark) {
    return bytes.size() >= mark.size() && std::equal(mark.begin(), mark.end(), bytes.begin());
}
// By what it holds and not by its name, since one picture may have several.
Result<TextureData> decode(std::span<const std::uint8_t> bytes) {
    if (starts_with(bytes, {0x89, 'P', 'N', 'G'}) || starts_with(bytes, {0xFF, 0xD8})) return assets::import_image(bytes);
    if (starts_with(bytes, {'P', '6'})) return assets::import_ppm(bytes);
    return assets::import_tga(bytes);
}

Result<std::vector<std::uint8_t>> source_bytes(const TextureJob &job) {
    std::vector<std::uint8_t> bytes = job.bytes;
    if (!job.source.empty()) {
        std::ifstream in(job.source, std::ios::binary);
        bytes.resize(std::size_t(job.size));
        if (!in || !in.seekg(std::streamoff(job.offset)) || !in.read(reinterpret_cast<char *>(bytes.data()), std::streamsize(bytes.size())))
            return fail(ErrorCode::InvalidState, job.named + ": it cannot be read, or changed while the game was being packaged");
    }
    if (assets::sha256(bytes) != job.hash) return fail(ErrorCode::InvalidState, job.named + ": it changed while the game was being packaged");
    return bytes;
}

std::string name_hash(std::span<const std::uint8_t> bytes) { return assets::to_hex(assets::sha256(bytes)).substr(0, name_hash_digits); }

// <key>-<the first digits of its bytes' SHA-256>.btex
class Cache {
public:
    explicit Cache(const fs::path &folder) : folder_(folder) {
        if (folder_.empty()) return;
        std::error_code ec;
        fs::create_directories(folder_, ec);
        for (auto at = fs::directory_iterator(folder_, ec); !ec && at != fs::directory_iterator{}; at.increment(ec)) {
            const auto name = at->path().filename().string();
            if (const auto dash = name.find('-'); dash != std::string::npos && name.ends_with(".btex")) files_.emplace(name.substr(0, dash), at->path());
        }
    }
    // The finished picture's file, when it is there and whole; one that is not is taken away.
    std::optional<std::pair<fs::path, std::uint64_t>> find(const std::string &key) const {
        for (auto [at, end] = files_.equal_range(key); at != end; ++at) {
            std::vector<std::uint8_t> bytes;
            if (std::ifstream in(at->second, std::ios::binary | std::ios::ate); in) {
                bytes.resize(std::size_t(std::max<std::streamoff>(in.tellg(), 0)));
                in.seekg(0);
                if (!in.read(reinterpret_cast<char *>(bytes.data()), std::streamsize(bytes.size()))) bytes.clear();
            }
            if (at->second.filename().string() == key + "-" + name_hash(bytes) + ".btex" && assets::parse_block_texture(bytes)) return std::pair{at->second, std::uint64_t(bytes.size())};
            std::error_code ignored;
            fs::remove(at->second, ignored);
        }
        return std::nullopt;
    }
    // Empty when it cannot be written. Two packagings at once write files of their own and the same bytes in the end.
    fs::path keep(const std::string &key, std::span<const std::uint8_t> bytes) const {
        if (folder_.empty()) return {};
#ifdef _WIN32
        const auto process = _getpid();
#else
        const auto process = getpid();
#endif
        const auto target = folder_ / (key + "-" + name_hash(bytes) + ".btex");
        const auto partial = folder_ / (key + "." + std::to_string(process) + ".tmp");
        std::error_code ec;
        {
            std::ofstream out(partial, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
            out.close();
            if (!out) ec = std::make_error_code(std::errc::io_error);
        }
        if (!ec) fs::rename(partial, target, ec);
        if (!ec) return target;
        fs::remove(partial, ec);
        return {};
    }

private:
    fs::path folder_;
    std::multimap<std::string, fs::path> files_;
};

Result<assets::BlockTexture> encode_with(TextureEncoders &encoders, const TextureData &picture, TextureUse use, TextureTarget target, TextureCompress compress,
                                         std::uint32_t max_size, unsigned slot, unsigned threads, const std::atomic<bool> *stop) {
    if (picture.width == 0 || picture.height == 0 || picture.pixels.size() != std::size_t(picture.width) * picture.height * 4 || use == TextureUse::Page || target == TextureTarget::None)
        return fail(ErrorCode::InvalidArgument, "it is not a picture to compress");
    auto format = block_format(target, use, compress);
    const auto levels = texture_levels(picture, use, max_size);
    if (format == BlockFormat::Bc1 && use == TextureUse::Color)
        for (std::size_t i = 3; i < levels.front().pixels.size(); i += 4)
            if (levels.front().pixels[i] != 255) {
                format = BlockFormat::Bc3;
                break;
            }
    return encoders.encode(levels, use, format, slot, threads, stop);
}

} // namespace

const char *to_string(TextureTarget target) {
    switch (target) {
    case TextureTarget::Astc: return "astc";
    case TextureTarget::Bc: return "bc";
    case TextureTarget::None: break;
    }
    return "none";
}
std::optional<TextureTarget> texture_target(std::string_view word) {
    for (const auto target : {TextureTarget::None, TextureTarget::Astc, TextureTarget::Bc})
        if (word == to_string(target)) return target;
    return std::nullopt;
}

bool texture_encoders_available() { return !texture_encoder_name().empty() && processor_runs_encoders(); }

assets::BlockFormat block_format(TextureTarget target, assets::TextureUse use, assets::TextureCompress compress) {
    if (target == TextureTarget::Bc) return use == TextureUse::Normal ? BlockFormat::Bc5 : BlockFormat::Bc1;
    if (compress == TextureCompress::High) return BlockFormat::Astc4x4;
    if (compress == TextureCompress::Small) return BlockFormat::Astc8x8;
    return use == TextureUse::Normal ? BlockFormat::Astc5x5 : BlockFormat::Astc6x6;
}

std::vector<assets::TextureData> texture_levels(const assets::TextureData &picture, assets::TextureUse use, std::uint32_t max_size) {
    std::uint32_t width = picture.width, height = picture.height;
    if (const auto longest = std::max(width, height); max_size > 0 && longest > max_size) {
        const auto fitted = [&](std::uint32_t side) { return std::uint32_t(std::max(1ll, std::llround(double(side) * max_size / longest))); };
        width = fitted(width);
        height = fitted(height);
    }
    std::vector<TextureData> out;
    out.reserve(assets::full_level_count(width, height));
    out.push_back(width == picture.width && height == picture.height ? picture : resized(picture, use, width, height));
    while (width > 1 || height > 1) {
        width = std::max(width / 2, 1u);
        height = std::max(height / 2, 1u);
        auto next = resized(out.back(), use, width, height);
        out.push_back(std::move(next));
    }
    return out;
}

Result<assets::BlockTexture> encode_texture(const assets::TextureData &picture, assets::TextureUse use, TextureTarget target, assets::TextureCompress compress,
                                            std::uint32_t max_size, unsigned threads) {
    TextureEncoders encoders(1);
    return encode_with(encoders, picture, use, target, compress, max_size, 0, std::max(threads, 1u), nullptr);
}

std::string texture_key(const assets::Sha256 &picture, assets::TextureUse use, TextureTarget target, assets::TextureCompress compress, std::uint32_t max_size) {
    std::string text(texture_encoder_name());
    for (const std::string &part : {assets::to_hex(picture), std::string(assets::to_string(use)), std::string(assets::to_string(block_format(target, use, compress))), std::to_string(max_size)})
        text += '\n' + part;
    return assets::to_hex(assets::sha256({reinterpret_cast<const std::uint8_t *>(text.data()), text.size()})).substr(0, 32);
}

Result<std::vector<assets::PackFile>> make_textures(const std::vector<TextureJob> &jobs, const std::filesystem::path &cache_folder, const assets::PackProgress &progress,
                                                    TextureReport *report) {
    std::vector<assets::PackFile> files(jobs.size());
    if (report) *report = {};
    if (jobs.empty()) return files;
    const Cache cache(cache_folder);
    const unsigned threads = std::max(std::thread::hardware_concurrency(), 1u);
    TextureEncoders encoders(threads);

    std::mutex lock;
    std::condition_variable woken;
    std::atomic<std::size_t> next{0};
    std::atomic<std::uint64_t> done{0};
    std::atomic<bool> stop{false};
    std::vector<std::size_t> large; // Held by `lock`, as are the four below.
    std::optional<std::pair<std::size_t, Error>> failed; // The first job's that failed, by its place in the list.
    std::size_t from_cache = 0;
    std::uint64_t written = 0;
    bool finished = false;

    const auto wrong = [&](std::size_t index, Error error) {
        const std::scoped_lock held(lock);
        if (!failed || index < failed->first) failed.emplace(index, std::move(error));
        stop = true;
    };
    // One picture, from its bytes to its file. With one thread, a large one is only put on the list.
    const auto make = [&](std::size_t index, unsigned slot, unsigned with) {
        const auto &job = jobs[index];
        const auto finish = [&](std::uint64_t bytes, bool cached) {
            const std::scoped_lock held(lock);
            written += bytes;
            from_cache += cached;
            done += job.size;
        };
        files[index].path = job.file;
        if (auto found = with == 1 ? cache.find(job.key) : std::nullopt) {
            files[index].content = std::move(found->first);
            finish(found->second, true);
            return;
        }
        const auto bytes = source_bytes(job);
        if (!bytes) return wrong(index, bytes.error());
        const auto put_off = [&](std::uint64_t width, std::uint64_t height) {
            if (with > 1 || threads == 1 || width * height <= large_picture) return false;
            const std::scoped_lock held(lock);
            large.push_back(index);
            return true;
        };
        if (const auto size = assets::image_size(bytes.value()); size && put_off(size.value().width, size.value().height)) return;
        const auto picture = decode(bytes.value());
        if (!picture)
            return wrong(index, fail(ErrorCode::ParseError, job.named + ": it cannot be compressed: " + picture.error().message + ". Mend it, or write texture.compress = off in its .meta to pack it as it is"));
        if (put_off(picture.value().width, picture.value().height)) return;
        const auto made = encode_with(encoders, picture.value(), job.use, job.target, job.compress, job.max_size, slot, with, &stop);
        if (!made) {
            if (!stop) wrong(index, fail(made.error().code, job.named + ": it cannot be compressed: " + made.error().message));
            return;
        }
        auto packed = assets::write_block_texture(made.value());
        const auto size = packed.size();
        if (auto kept = cache.keep(job.key, packed); !kept.empty()) files[index].content = std::move(kept);
        else files[index].content = std::move(packed);
        finish(size, false);
    };
    const auto guarded = [&](std::size_t index, unsigned slot, unsigned with) {
        try {
            make(index, slot, with);
        } catch (const std::exception &e) {
            wrong(index, fail(ErrorCode::InvalidState, jobs[index].named + ": it cannot be compressed: " + e.what()));
        }
    };
    std::thread all([&] {
        std::vector<std::thread> workers;
        for (unsigned slot = 0; slot < std::min<std::size_t>(threads, jobs.size()); ++slot)
            workers.emplace_back([&, slot] {
                give_way();
                for (auto index = next++; index < jobs.size() && !stop; index = next++) guarded(index, slot, 1);
            });
        for (auto &worker : workers) worker.join();
        std::ranges::sort(large);
        for (const auto index : large)
            if (!stop) guarded(index, 0, threads);
        const std::scoped_lock held(lock);
        finished = true;
        woken.notify_all();
    });
    bool cancelled = false;
    for (bool over = false; !over;) {
        {
            std::unique_lock held(lock);
            over = woken.wait_for(held, std::chrono::milliseconds(50), [&] { return finished; });
        }
        if (progress && !cancelled && !progress(done)) cancelled = stop = true;
        if (stop && !over) encoders.cancel(); // Every time around, until the last has ended.
    }
    all.join();
    if (cancelled) return fail(ErrorCode::InvalidState, std::string(assets::pack_cancelled));
    if (failed) return failed->second;
    if (report) *report = {jobs.size(), from_cache, written};
    return files;
}

} // namespace engine::package
