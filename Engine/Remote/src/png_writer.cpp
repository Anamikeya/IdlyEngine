// PNG encoding through stb_image_write, compiled into this one file from the read-only dependency tree, as the asset
// importers compile stb_image. Nothing is written to disk here: the caller decides where the bytes go.
#include <engine/remote/png.h>
#include <array>
#include <cstring>

#ifdef ENGINE_REMOTE_HAVE_STB_WRITE
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#endif

namespace engine::remote {

namespace {
std::uint32_t big_endian(const std::uint8_t *p) { return std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | std::uint32_t(p[3]); }
constexpr std::array<std::uint8_t, 8> signature{137, 80, 78, 71, 13, 10, 26, 10};
} // namespace

Result<std::vector<std::uint8_t>> encode_png(std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height) {
    if (width == 0 || height == 0 || width > 16384 || height > 16384) return fail(ErrorCode::InvalidArgument, "A PNG is 1 to 16384 pixels each way");
    if (rgba.size() != std::size_t(width) * height * 4)
        return fail(ErrorCode::InvalidArgument, "The pixels are not " + std::to_string(width) + "x" + std::to_string(height) + " RGBA8");
#ifdef ENGINE_REMOTE_HAVE_STB_WRITE
    std::vector<std::uint8_t> out;
    const auto append = [](void *context, void *data, int size) {
        auto &bytes = *static_cast<std::vector<std::uint8_t> *>(context);
        const auto *first = static_cast<const std::uint8_t *>(data);
        bytes.insert(bytes.end(), first, first + size);
    };
    if (!stbi_write_png_to_func(append, &out, int(width), int(height), 4, rgba.data(), int(width * 4)) || out.empty())
        return fail(ErrorCode::Internal, "The PNG could not be encoded");
    return out;
#else
    return fail(ErrorCode::Internal, "This build has no PNG writer (stb_image_write was not found)");
#endif
}

std::uint32_t png_crc(std::span<const std::uint8_t> bytes) {
    static const auto table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t n = 0; n < 256; ++n) {
            std::uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[n] = c;
        }
        return t;
    }();
    std::uint32_t c = 0xFFFFFFFFu;
    for (const auto b : bytes) c = table[(c ^ b) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

std::optional<PngHeader> read_png_header(std::span<const std::uint8_t> png) {
    // Signature, then IHDR: length 13, type, 13 bytes of data, CRC over type and data.
    if (png.size() < 8 + 4 + 4 + 13 + 4 || std::memcmp(png.data(), signature.data(), signature.size()) != 0) return std::nullopt;
    const auto *chunk = png.data() + 8;
    if (big_endian(chunk) != 13 || std::memcmp(chunk + 4, "IHDR", 4) != 0) return std::nullopt;
    if (png_crc(png.subspan(12, 4 + 13)) != big_endian(chunk + 8 + 13)) return std::nullopt;
    PngHeader header;
    header.width = big_endian(chunk + 8);
    header.height = big_endian(chunk + 12);
    header.bit_depth = chunk[16];
    header.color_type = chunk[17];
    if (header.width == 0 || header.height == 0) return std::nullopt;
    return header;
}

} // namespace engine::remote
