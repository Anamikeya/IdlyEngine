#pragma once
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace engine::editor {
// How well `query` matches `text`: its letters in order, not necessarily together, ignoring case. Empty when it does not
// match at all. Higher is better; letters that run together or start a word count most, so "fs" finds "Focus Selected".
std::optional<int> fuzzy_score(std::string_view query, std::string_view text);
// The indices of the texts that match, best first; ties keep the shorter text, then the original order. `bonus`, when
// given, is added to each text's score, which is how recently used things come first.
std::vector<std::size_t> fuzzy_rank(std::string_view query, std::span<const std::string> texts, std::span<const int> bonus = {});
// A list of texts ranked for what is typed so far, for a list too long to rank again every frame (Milestone 12, slice 1a:
// Quick Open over 20,000 names). rank() gives what fuzzy_rank(query, texts()) would, kept until the query or the texts
// change; when more is typed, only the texts that matched before are looked at.
class FuzzyList {
    std::vector<std::string> texts_;
    std::vector<std::size_t> matched_; // Ascending: the texts query_ matches.
    std::vector<std::size_t> ranked_;
    std::string query_;
    bool current_ = false;

public:
    void assign(std::vector<std::string> texts);
    const std::vector<std::string> &texts() const { return texts_; }
    const std::vector<std::size_t> &rank(std::string_view query);
};
} // namespace engine::editor
