#pragma once
// Where named controls are on screen, written to a file for real-input runs (--ui-map), so they find a control by name
// and not by a position that changes with the layout. The editor and the player both write one. Costs nothing unless a
// file is set.
#include <imgui.h>
#include <array>
#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace engine::player {
class UiMap {
    std::filesystem::path file_;
    std::map<std::string, std::array<float, 4>> items_;
    std::string written_;
    std::chrono::steady_clock::time_point last_write_{};
public:
    void set_file(std::filesystem::path file) { file_ = std::move(file); }
    bool enabled() const { return !file_.empty(); }
    void begin_frame() { items_.clear(); }
    void mark(std::string_view name, ImVec2 min, ImVec2 max) { items_[std::string(name)] = {min.x, min.y, max.x, max.y}; }
    // Where a control was marked this frame, or in the last one before begin_frame().
    std::optional<std::array<float, 4>> find(std::string_view name) const {
        const auto found = items_.find(std::string(name));
        return found == items_.end() ? std::nullopt : std::optional(found->second);
    }
    // Writes the marks, at most 20 times a second and only when they changed.
    void flush();
};
} // namespace engine::player
