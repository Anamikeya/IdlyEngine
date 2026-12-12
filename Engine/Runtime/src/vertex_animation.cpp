#include <engine/runtime/vertex_animation.h>

#include <engine/assets/skeleton.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace engine::runtime {

std::uint16_t to_half(float value) noexcept
{
	std::uint32_t f;
	std::memcpy(&f, &value, 4);
	const std::uint32_t sign = (f >> 16) & 0x8000u;
	const std::int32_t exponent = std::int32_t((f >> 23) & 0xff) - 127 + 15;
	std::uint32_t mantissa = f & 0x7fffffu;
	if (((f >> 23) & 0xff) == 0xff) return std::uint16_t(sign | 0x7c00u | (mantissa ? 0x200u : 0u)); // Inf, NaN.
	if (exponent >= 31) return std::uint16_t(sign | 0x7c00u);                                          // Too big.
	if (exponent <= 0) {
		if (exponent < -10) return std::uint16_t(sign); // Too small: zero.
		mantissa |= 0x800000u;
		const std::uint32_t shift = std::uint32_t(14 - exponent);
		std::uint32_t half = mantissa >> shift;
		if ((mantissa >> (shift - 1)) & 1u) ++half; // Round.
		return std::uint16_t(sign | half);
	}
	std::uint32_t half = sign | (std::uint32_t(exponent) << 10) | (mantissa >> 13);
	if (mantissa & 0x1000u) ++half; // Round to nearest; a carry into the exponent is still right.
	return std::uint16_t(half);
}

float from_half(std::uint16_t h) noexcept
{
	const std::uint32_t sign = std::uint32_t(h & 0x8000u) << 16, exponent = (h >> 10) & 0x1fu, mantissa = h & 0x3ffu;
	std::uint32_t f;
	if (exponent == 0) {
		if (!mantissa) {
			f = sign;
		} else {
			std::uint32_t e = 127 - 15 + 1, m = mantissa;
			while (!(m & 0x400u)) {
				m <<= 1;
				--e;
			}
			f = sign | (e << 23) | ((m & 0x3ffu) << 13);
		}
	} else if (exponent == 31) {
		f = sign | 0x7f800000u | (mantissa << 13);
	} else {
		f = sign | ((exponent - 15 + 127) << 23) | (mantissa << 13);
	}
	float out;
	std::memcpy(&out, &f, 4);
	return out;
}

void BakedClip::frames_at(double seconds, float &a, float &b, float &blend) const
{
	if (count <= 1 || duration <= 0) {
		a = b = float(first);
		blend = 0;
		return;
	}
	double t = seconds;
	if (loop) {
		t = std::fmod(t, double(duration));
		if (t < 0) t += double(duration);
	} else {
		t = std::clamp(t, 0.0, double(duration));
	}
	const double position = t * double(fps);
	auto i = std::uint32_t(std::floor(position));
	i = std::min(i, count - 1);
	std::uint32_t next = i + 1;
	if (next >= count) next = loop ? 0 : count - 1;
	a = float(first + i);
	b = float(first + next);
	blend = float(std::clamp(position - double(i), 0.0, 1.0));
}

Result<BakedAnimation> bake_vertex_animation(const assets::MeshData &mesh, const std::shared_ptr<const animation::ClipSet> &clips,
	const std::vector<ClipToBake> &wanted, std::uint64_t id, float fps, float max_seconds)
{
	const auto &skin = mesh.skin;
	if (skin.joints.empty() || skin.influences.size() != mesh.vertices.size()) return fail(ErrorCode::InvalidArgument, "The model has no skin to bake");
	if (!clips) return fail(ErrorCode::InvalidArgument, "The model has no clips to bake");
	const auto vertices = std::uint32_t(mesh.vertices.size());
	const std::uint32_t width = std::min<std::uint32_t>(vertices, 2048);
	const std::uint32_t rows = (vertices + width - 1) / width;

	BakedAnimation out;
	std::uint32_t frames = 0;
	for (const auto &w : wanted) {
		BakedClip c;
		c.loop = w.loop;
		c.fps = fps;
		const auto index = w.name.empty() ? std::nullopt : clips->find(w.name);
		c.duration = index ? float(std::min(clips->duration(*index), double(max_seconds))) : 0.0f;
		c.first = frames;
		c.count = c.duration > 0 ? std::max<std::uint32_t>(2, std::uint32_t(std::ceil(c.duration * fps)) + (c.loop ? 0 : 1)) : 1;
		frames += c.count;
		out.clips.push_back(c);
	}
	if (std::uint64_t(rows) * frames > 8192) return fail(ErrorCode::InvalidArgument, "The animation would need more than 8192 rows");

	auto vat = std::make_shared<renderer::VertexAnimation>();
	vat->id = id;
	vat->vertex_count = vertices;
	vat->width = width;
	vat->rows_per_frame = rows;
	vat->frames = frames;
	vat->positions.assign(std::size_t(width) * rows * frames * 4, 0);
	vat->normals.assign(vat->positions.size(), 0);

	animation::AnimationSystem system;
	constexpr std::uint64_t key = 1;
	for (std::size_t c = 0; c < wanted.size(); ++c) {
		const BakedClip &clip = out.clips[c];
		animation::AnimatorInput in;
		in.entity = key;
		in.clips = clips;
		in.clip = wanted[c].name;
		in.loop = clip.loop;
		system.set_animators(std::span<const animation::AnimatorInput>(&in, 1));
		for (std::uint32_t f = 0; f < clip.count; ++f) {
			const double t = clip.count > 1 ? std::min(double(f) / double(fps), double(clip.duration)) : 0.0;
			(void)system.set_time(key, t);
			const auto pose = system.pose(key);
			std::vector<assets::Matrix4> palette;
			if (pose && pose->size() == skin.joints.size()) {
				std::vector<assets::Matrix4> joints(pose->begin(), pose->end());
				palette = assets::skinning_palette(skin, joints);
			} else {
				palette = assets::skinning_palette(skin, assets::rest_pose(skin));
			}
			const std::size_t frame_offset = std::size_t(clip.first + f) * rows * width * 4;
			for (std::uint32_t v = 0; v < vertices; ++v) {
				const auto &vertex = mesh.vertices[v];
				const auto &influence = skin.influences[v];
				float p[3]{0, 0, 0}, n[3]{0, 0, 0};
				for (int k = 0; k < 4; ++k) {
					const float w = influence.weight[std::size_t(k)];
					if (w <= 0 || influence.binding[std::size_t(k)] >= palette.size()) continue;
					const auto &m = palette[influence.binding[std::size_t(k)]];
					for (int r = 0; r < 3; ++r) {
						p[r] += w * (m[std::size_t(r)] * vertex.position[0] + m[std::size_t(4 + r)] * vertex.position[1] + m[std::size_t(8 + r)] * vertex.position[2] + m[std::size_t(12 + r)]);
						n[r] += w * (m[std::size_t(r)] * vertex.normal[0] + m[std::size_t(4 + r)] * vertex.normal[1] + m[std::size_t(8 + r)] * vertex.normal[2]);
					}
				}
				const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
				const std::size_t at = frame_offset + std::size_t(v) * 4; // Row-major: v % width, v / width.
				for (int r = 0; r < 3; ++r) {
					vat->positions[at + std::size_t(r)] = to_half(p[r]);
					const float unit = length > 1e-6f ? n[r] / length : (r == 1 ? 1.0f : 0.0f);
					vat->normals[at + std::size_t(r)] = std::uint8_t(std::lround(std::clamp(unit * 0.5f + 0.5f, 0.0f, 1.0f) * 255));
				}
				vat->positions[at + 3] = to_half(1);
				vat->normals[at + 3] = 255;
			}
		}
	}
	out.animation = std::move(vat);
	return out;
}

} // namespace engine::runtime
