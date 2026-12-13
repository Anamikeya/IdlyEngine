#pragma once
// PNG images for programs outside the engine (Milestone 10): the headless runner's --capture, and from slice 3 the
// MCP bridge's viewport_capture. Deterministic: the same pixels give the same bytes.
#include <engine/core/Result.hpp>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace engine::remote {

// RGBA8 pixels, rows top to bottom, as an 8-bit RGBA PNG. InvalidArgument for a size that does not match the pixels or
// is 0 or above 16384; Internal when this build has no PNG writer.
Result<std::vector<std::uint8_t>> encode_png(std::span<const std::uint8_t> rgba, std::uint32_t width, std::uint32_t height);

// What a PNG's header says, checked: the signature, and an IHDR chunk first whose CRC matches.
struct PngHeader {
    std::uint32_t width = 0, height = 0;
    std::uint8_t bit_depth = 0, color_type = 0;
};
std::optional<PngHeader> read_png_header(std::span<const std::uint8_t> png);
// CRC-32 as PNG chunks use it (ISO 3309), over `bytes`.
std::uint32_t png_crc(std::span<const std::uint8_t> bytes);

} // namespace engine::remote
