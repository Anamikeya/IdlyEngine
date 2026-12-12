#pragma once
// Baking a skinned model's clips into a vertex animation (Milestone 9, slice 4): every vertex's position and normal at
// every frame, sampled at a fixed rate on the CPU once, so a crowd draws posed copies with no skeleton each.
#include <engine/animation/animation.h>
#include <engine/assets/asset_types.h>
#include <engine/core/Result.hpp>
#include <engine/renderer/RenderSnapshot.hpp>

#include <memory>
#include <string>
#include <vector>

namespace engine::runtime {

// Where a clip's frames are in the animation.
struct BakedClip {
	std::uint32_t first = 0, count = 0; // Frames.
	float fps = 20, duration = 0;
	bool loop = true;
	// The two frames a time is between and how far, for CrowdInstance: looping clips wrap, others hold their last.
	void frames_at(double seconds, float &a, float &b, float &blend) const;
};

struct BakedAnimation {
	std::shared_ptr<const renderer::VertexAnimation> animation;
	std::vector<BakedClip> clips; // In the order asked for.
};

struct ClipToBake {
	std::string name; // Empty: the rest pose, one frame.
	bool loop = true;
};

// Bakes `wanted` clips of `clips` on `mesh` (which must be skinned) at `fps`, each clip at most `max_seconds` long.
// `id` names the result for the renderer's texture cache. Fails for a mesh with no skin or no clips, or past 8192 rows of 2048 texels.
Result<BakedAnimation> bake_vertex_animation(const assets::MeshData &mesh, const std::shared_ptr<const animation::ClipSet> &clips,
	const std::vector<ClipToBake> &wanted, std::uint64_t id, float fps = 20, float max_seconds = 4);

// A float as an IEEE half, rounded to nearest.
std::uint16_t to_half(float value) noexcept;
float from_half(std::uint16_t half) noexcept;

} // namespace engine::runtime
