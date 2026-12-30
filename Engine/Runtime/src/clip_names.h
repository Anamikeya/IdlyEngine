#pragma once
// How the runtime finds a clip by a word in its name. Not part of the library's interface.
#include <algorithm>
#include <cctype>
#include <string_view>

namespace engine::runtime {
// Whether the word is anywhere in the clip's name, in capitals or not.
inline bool names(std::string_view clip, std::string_view word) {
    return !std::ranges::search(clip, word, [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); }).empty();
}
// The flinch of someone hit, the one clip a game lays over others by itself: PlaySession::play_cue looks for this word, and
// GameContent::clips_for builds what such a clip adds beforehand (Milestone 14, slice 6c).
inline constexpr std::string_view flinch_word = "hit";
} // namespace engine::runtime
