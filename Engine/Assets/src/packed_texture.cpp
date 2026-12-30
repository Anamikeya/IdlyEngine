#include "engine/assets/packed_texture.h"

#include "engine/assets/importers.h"

namespace engine::assets {

Result<PackedTexture::Content> PackedTexture::read() const
{
	const ImportLimits limits;
	auto bytes = pack_->read(file_, limits.max_source_bytes);
	if (!bytes) {
		return bytes.error();
	}
	if (file_.ends_with(".btex")) {
		auto blocks = parse_block_texture(bytes.value());
		if (!blocks) {
			return blocks.error();
		}
		return Content(std::move(blocks.value()));
	}
	auto pixels = import_image_file(file_, bytes.value(), {}, limits);
	if (!pixels) {
		return pixels.error();
	}
	return Content(std::move(pixels.value()));
}

std::shared_ptr<const PackedTexture> packed_for(const TextureData& texture, TextureUse use) noexcept
{
	// A page is the picture itself and a colour has all four channels, so each serves for anything; a mask has no alpha. A
	// normal is held in two channels, which nothing else can read.
	for (const TextureUse choice : {use, TextureUse::Page, TextureUse::Color, TextureUse::Mask}) {
		if (const auto& found = texture.packed[static_cast<std::size_t>(choice)]) {
			return found;
		}
	}
	return nullptr;
}

} // namespace engine::assets
