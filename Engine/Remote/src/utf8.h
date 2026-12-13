#pragma once
// UTF-8 checks shared by the JSON writer and reader (Engine/Remote's own; not installed).
#include <cstddef>
#include <string_view>

namespace engine::remote::detail {

// The length of the well-formed UTF-8 sequence of 2 to 4 bytes at the start of `text`, or 0: no overlong forms, no
// surrogates, nothing above U+10FFFF (RFC 3629).
inline std::size_t utf8_sequence(std::string_view text) {
    if (text.empty()) return 0;
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    const auto lead = byte(0);
    std::size_t length = 0;
    unsigned char low = 0x80, high = 0xbf; // The allowed range of the second byte.
    if (lead >= 0xc2 && lead <= 0xdf) length = 2;
    else if (lead >= 0xe0 && lead <= 0xef) {
        length = 3;
        if (lead == 0xe0) low = 0xa0;
        if (lead == 0xed) high = 0x9f;
    } else if (lead >= 0xf0 && lead <= 0xf4) {
        length = 4;
        if (lead == 0xf0) low = 0x90;
        if (lead == 0xf4) high = 0x8f;
    } else return 0;
    if (text.size() < length || byte(1) < low || byte(1) > high) return 0;
    for (std::size_t i = 2; i < length; ++i)
        if (byte(i) < 0x80 || byte(i) > 0xbf) return 0;
    return length;
}

} // namespace engine::remote::detail
