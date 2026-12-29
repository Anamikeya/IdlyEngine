#pragma once
// The picture of a page that is read (Milestone 14, slice 3b), for the hosts that have a renderer: the player's, the phone's and the
// editor's. Called once a frame before the page is drawn, also while nothing is read, so that the last one is given back.
#include <engine/gameplay/interaction_choice.h>
#include <engine/player/game_hud.h>
#include <engine/renderer/DesktopRenderer.hpp>
#include <engine/runtime/game_content.h>

namespace engine::player {

inline HudPage page_picture(renderer::DesktopRenderer &renderer, const runtime::GameContent &content, const gameplay::InteractionChooser *chooser) {
    HudPage out;
    renderer::TextureHandle handle;
    if (chooser && chooser->offer().page && !chooser->offer().page->image.empty()) {
        AssetRef file;
        file.path = chooser->offer().page->image;
        handle = content.resolve(file, assets::AssetType::Texture).texture;
    }
    const auto shown = renderer.ui_picture(handle, content.resources());
    out.picture = shown.texture;
    out.picture_size = {float(shown.width), float(shown.height)};
    return out;
}

} // namespace engine::player
