#include <engine/player/ui_map.h>
#include <engine/player/user_settings.h>

namespace engine::player {
void UiMap::flush() {
    if (!enabled()) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - last_write_ < std::chrono::milliseconds(50)) return;
    std::string text;
    for (const auto &[name, r] : items_)
        text += name + '\t' + std::to_string(r[0]) + '\t' + std::to_string(r[1]) + '\t' + std::to_string(r[2]) + '\t' + std::to_string(r[3]) + '\n';
    if (text == written_) return;
    last_write_ = now;
    if (write_file_atomically(file_, text)) written_ = std::move(text);
}
} // namespace engine::player
