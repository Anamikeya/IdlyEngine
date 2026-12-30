#pragma once
// Compressed textures decoded again on the CPU, for tests and for tools/texture_cook_report: ASTC by the Android Open Source
// Project's decoder that Filament's basisu carries, not by the encoder's own; BC1, BC3 and BC5 written out here. And how far
// the result is from the original.
#include <engine/assets/asset_types.h>
#include <engine/assets/block_texture.h>

#include <android_astc_decomp.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace block_decode {

using engine::assets::BlockFormat;
using engine::assets::BlockTexture;
using engine::assets::TextureData;
using engine::assets::TextureUse;
using Texel = std::array<std::uint8_t, 4>;

inline void bc_colours(const std::uint8_t* b, bool always_four, std::array<Texel, 16>& out)
{
	const unsigned c0 = b[0] + 256u * b[1], c1 = b[2] + 256u * b[3];
	const auto wide = [](unsigned c) {
		const unsigned r = c >> 11, g = c >> 5 & 63, bl = c & 31;
		return std::array<unsigned, 3>{r << 3 | r >> 2, g << 2 | g >> 4, bl << 3 | bl >> 2};
	};
	const auto a = wide(c0), z = wide(c1);
	for (unsigned i = 0; i < 16; ++i) {
		const unsigned pick = b[4 + i / 4] >> (i % 4 * 2) & 3;
		for (unsigned c = 0; c < 3; ++c) {
			unsigned v = pick == 0 ? a[c] : z[c];
			if (pick >= 2) {
				v = always_four || c0 > c1 ? (pick == 2 ? 2 * a[c] + z[c] : a[c] + 2 * z[c]) / 3 : pick == 2 ? (a[c] + z[c]) / 2 : 0;
			}
			out[i][c] = static_cast<std::uint8_t>(v);
		}
	}
}

inline std::array<std::uint8_t, 16> bc_numbers(const std::uint8_t* b)
{
	std::array<unsigned, 8> v{b[0], b[1]};
	for (unsigned i = 2; i < 8; ++i) {
		v[i] = b[0] > b[1] ? ((8 - i) * b[0] + (i - 1) * b[1]) / 7 : i < 6 ? ((6 - i) * b[0] + (i - 1) * b[1]) / 5 : i == 6 ? 0u : 255u;
	}
	std::uint64_t bits = 0;
	for (unsigned i = 0; i < 6; ++i) {
		bits |= std::uint64_t{b[2 + i]} << (8 * i);
	}
	std::array<std::uint8_t, 16> out{};
	for (unsigned i = 0; i < 16; ++i) {
		out[i] = static_cast<std::uint8_t>(v[bits >> (3 * i) & 7]);
	}
	return out;
}

// A level's texels as a shader would read them, but that a normal is put back as x, y and z in red, green and blue.
inline TextureData decode(const BlockTexture& texture, std::size_t level_index = 0)
{
	const auto levels = texture.levels();
	const auto& level = levels.at(level_index);
	const std::uint32_t side = engine::assets::block_side(texture.format), wide = (level.width + side - 1) / side;
	TextureData out;
	out.width = level.width;
	out.height = level.height;
	out.pixels.resize(std::size_t{level.width} * level.height * 4);
	std::vector<std::uint8_t> block(std::size_t{side} * side * 4);
	for (std::uint32_t row = 0; row * side < level.height; ++row) {
		for (std::uint32_t column = 0; column < wide; ++column) {
			const auto* from = level.blocks.data() + (std::size_t{row} * wide + column) * engine::assets::block_bytes(texture.format);
			if (engine::assets::is_astc(texture.format)) {
				if (!basisu_astc::astc::decompress_ldr(block.data(), from, texture.use == TextureUse::Color, static_cast<int>(side), static_cast<int>(side))) {
					return {};
				}
			} else {
				std::array<Texel, 16> texels{};
				if (texture.format == BlockFormat::Bc5) {
					const auto x = bc_numbers(from), y = bc_numbers(from + 8);
					for (std::size_t i = 0; i < 16; ++i) {
						texels[i] = {x[i], x[i], x[i], y[i]};
					}
				} else {
					const bool alpha = texture.format == BlockFormat::Bc3;
					bc_colours(alpha ? from + 8 : from, alpha, texels);
					const auto a = alpha ? bc_numbers(from) : std::array<std::uint8_t, 16>{};
					for (std::size_t i = 0; i < 16; ++i) {
						texels[i][3] = alpha ? a[i] : std::uint8_t{255};
					}
				}
				for (std::size_t i = 0; i < 64; ++i) {
					block[i] = texels[i / 4][i % 4];
				}
			}
			for (std::uint32_t i = 0; i < side * side; ++i) {
				const std::uint32_t x = column * side + i % side, y = row * side + i / side;
				if (x < level.width && y < level.height) {
					std::copy_n(&block[i * 4], 4, &out.pixels[(std::size_t{y} * level.width + x) * 4]);
				}
			}
		}
	}
	if (texture.use == TextureUse::Normal) {
		for (std::size_t i = 0; i < out.pixels.size(); i += 4) {
			const float x = float(out.pixels[i]) / 127.5f - 1, y = float(out.pixels[i + 3]) / 127.5f - 1;
			const float z = std::sqrt(std::max(0.0f, 1 - x * x - y * y));
			out.pixels[i + 1] = out.pixels[i + 3];
			out.pixels[i + 2] = static_cast<std::uint8_t>(std::lround((z * 0.5f + 0.5f) * 255));
			out.pixels[i + 3] = 255;
		}
	}
	return out;
}

struct Difference {
	double error = 0;   // The mean over red, green and blue, in steps of 255.
	double psnr = 0;    // Decibels, over the same.
	double alpha = 0;   // The mean over alpha, in steps of 255.
	double degrees = 0; // Of a normal: the mean angle between what was and what is.
};
inline Difference compare(const TextureData& was, const TextureData& is, TextureUse use)
{
	Difference out;
	double squares = 0;
	const std::size_t texels = was.pixels.size() / 4;
	for (std::size_t i = 0; i < was.pixels.size(); i += 4) {
		std::array<double, 3> a{}, b{};
		for (std::size_t c = 0; c < 3; ++c) {
			const double d = double(was.pixels[i + c]) - is.pixels[i + c];
			out.error += std::abs(d);
			squares += d * d;
			a[c] = was.pixels[i + c] / 127.5 - 1;
			b[c] = is.pixels[i + c] / 127.5 - 1;
		}
		out.alpha += std::abs(double(was.pixels[i + 3]) - is.pixels[i + 3]);
		const double along = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
		const double lengths = std::sqrt((a[0] * a[0] + a[1] * a[1] + a[2] * a[2]) * (b[0] * b[0] + b[1] * b[1] + b[2] * b[2]));
		out.degrees += lengths > 0 ? std::acos(std::clamp(along / lengths, -1.0, 1.0)) * 57.29577951308232 : 90;
	}
	out.error /= double(texels * 3);
	out.alpha /= double(texels);
	out.degrees = use == TextureUse::Normal ? out.degrees / double(texels) : 0;
	out.psnr = squares > 0 ? 10 * std::log10(255.0 * 255.0 * double(texels * 3) / squares) : 99;
	return out;
}

} // namespace block_decode
