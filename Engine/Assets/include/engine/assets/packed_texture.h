#pragma once
// A picture of a pack that stays in the pack (Milestone 14, slice 6b): what TextureData::packed holds in place of pixels. A
// renderer reads it when it uploads it and lets it go again, so a compressed texture is on the graphics card alone, and after
// Android's Home, when that memory is gone, it is read from the pack once more.
#include <engine/assets/asset_types.h>
#include <engine/assets/block_texture.h>
#include <engine/assets/content_source.h>
#include <engine/core/Result.hpp>

#include <memory>
#include <string>
#include <utility>
#include <variant>

namespace engine::assets {

class PackedTexture {
public:
	// `file`: a path in the pack, "Textures/...".
	PackedTexture(std::shared_ptr<const ContentSource> pack, std::string file) : pack_(std::move(pack)), file_(std::move(file)) {}

	// The compressed texture, or the decoded pixels of a picture that was packed as it is, for a use that needs it so. Reads
	// the file, which a pack checks against its hash, anew each time.
	using Content = std::variant<BlockTexture, TextureData>;
	[[nodiscard]] Result<Content> read() const;

	[[nodiscard]] const std::string& file() const noexcept { return file_; }
	[[nodiscard]] const ContentSource* pack() const noexcept { return pack_.get(); }

private:
	std::shared_ptr<const ContentSource> pack_;
	std::string file_;
};

// The picture to draw for a use: the one made for it, or else the nearest that is there (a game may use an image as packing
// could not foresee). Null when `texture` holds pixels, or nothing that would do.
[[nodiscard]] std::shared_ptr<const PackedTexture> packed_for(const TextureData& texture, TextureUse use) noexcept;

} // namespace engine::assets
