#include "engine/assets/asset_types.h"

namespace engine::assets {
namespace {
template <typename T>
std::size_t bytes_of(const std::vector<T>& values) noexcept
{
	return values.size() * sizeof(T);
}
} // namespace

std::size_t byte_size(const TextureData& texture) noexcept
{
	return bytes_of(texture.pixels);
}

std::size_t byte_size(const EnvironmentData& environment) noexcept
{
	return bytes_of(environment.pixels);
}

std::size_t byte_size(const MeshData& mesh) noexcept
{
	std::size_t bytes = bytes_of(mesh.vertices) + bytes_of(mesh.indices) + bytes_of(mesh.submeshes);
	for (const MeshLevel& level : mesh.levels) {
		bytes += bytes_of(level.indices) + bytes_of(level.parts);
	}
	bytes += bytes_of(mesh.skin.joints) + bytes_of(mesh.skin.bindings) + bytes_of(mesh.skin.influences);
	for (const AnimationClip& clip : mesh.clips) {
		for (const JointTrack& track : clip.tracks) {
			bytes += sizeof(JointTrack) + bytes_of(track.translation) + bytes_of(track.rotation) + bytes_of(track.scale);
		}
	}
	return bytes;
}

void HeldBytes::add(const std::shared_ptr<const TextureData>& texture)
{
	if (texture && seen_.insert(texture.get()).second) {
		textures += byte_size(*texture);
	}
}

void HeldBytes::add(const std::shared_ptr<const EnvironmentData>& environment)
{
	if (environment && seen_.insert(environment.get()).second) {
		environments += byte_size(*environment);
	}
}

void HeldBytes::add(const std::shared_ptr<const MeshData>& mesh)
{
	if (mesh && seen_.insert(mesh.get()).second) {
		meshes += byte_size(*mesh);
		for (const auto& image : mesh->images) {
			add(image);
		}
	}
}

} // namespace engine::assets
