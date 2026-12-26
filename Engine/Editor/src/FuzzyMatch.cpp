#include <engine/editor/FuzzyMatch.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <numeric>
#include <utility>

namespace engine::editor {
namespace {
constexpr int match_score = 1, run_bonus = 8, word_bonus = 10, first_letter_bonus = 6, skip_penalty = 1;
// Letters as the C locale has them, which is all the editor runs in; tables, since this is asked for every letter of
// every text of a list.
constexpr auto lowered = [] {
    std::array<char, 256> letters{};
    for (int i = 0; i < 256; ++i) letters[std::size_t(i)] = char(i >= 'A' && i <= 'Z' ? i - 'A' + 'a' : i);
    return letters;
}();
constexpr char lower(char c) { return lowered[static_cast<unsigned char>(c)]; }
constexpr bool is_lower(char c) { return c >= 'a' && c <= 'z'; }
constexpr bool is_upper(char c) { return c >= 'A' && c <= 'Z'; }
constexpr bool is_alnum(char c) { return is_lower(c) || is_upper(c) || (c >= '0' && c <= '9'); }
bool starts_word(std::string_view text, std::size_t at) {
    if (at == 0) return true;
    return !is_alnum(text[at - 1]) || (is_lower(text[at - 1]) && is_upper(text[at]));
}
}
namespace {
constexpr int none = -1000000;
// The score, worked out in memory of the caller's: `ended` and `next` of the text's length, the others of the query's.
// ended[j]: the best score of the query so far with its last letter at text[j].
// earliest, latest: where each letter of the query can be, with room for the letters before and after it.
std::optional<int> score_in(std::string_view query, std::string_view text, int *ended, int *next, std::size_t *earliest, std::size_t *latest) {
    // Most texts of a long list do not match: found out before anything is worked out.
    std::size_t matched = 0;
    for (std::size_t j = 0; j < text.size() && matched < query.size(); ++j)
        if (lower(text[j]) == lower(query[matched])) earliest[matched++] = j;
    if (matched < query.size()) return std::nullopt;
    for (std::size_t j = text.size(); j-- > 0 && matched > 0;)
        if (lower(text[j]) == lower(query[matched - 1])) latest[--matched] = j;
    std::fill_n(ended, text.size(), none);
    for (std::size_t i = 0; i < query.size(); ++i) {
        std::fill_n(next, text.size(), none);
        const char wanted = lower(query[i]);
        int best_before = none; // The best of ended[0..j-2], penalized for the letters skipped since.
        // Nothing has ended before the letter before could be, so there is nothing to carry from further back.
        for (std::size_t j = i == 0 ? earliest[0] : earliest[i - 1] + 1; j <= latest[i]; ++j) {
            if (j >= 2 && ended[j - 2] != none) best_before = std::max(best_before, ended[j - 2]);
            if (best_before != none) best_before -= skip_penalty;
            if (wanted != lower(text[j])) continue;
            int score = match_score + (starts_word(text, j) ? word_bonus : 0);
            if (i == 0) score += j == 0 ? first_letter_bonus : -int(std::min<std::size_t>(j, 3));
            else {
                const int after_gap = best_before;
                const int in_a_row = j >= 1 && ended[j - 1] != none ? ended[j - 1] + run_bonus : none;
                const int previous = std::max(after_gap, in_a_row);
                if (previous == none) continue;
                score += previous;
            }
            next[j] = score;
        }
        std::swap(ended, next);
    }
    const int best = *std::max_element(ended, ended + text.size());
    if (best == none) return std::nullopt;
    return best;
}
}
std::optional<int> fuzzy_score(std::string_view query, std::string_view text) {
    if (query.empty()) return 0;
    if (query.size() > text.size()) return std::nullopt;
    constexpr std::size_t usual = 64; // Names and paths; a longer text allocates.
    if (text.size() <= usual) {
        int ended[usual], next[usual];
        std::size_t earliest[usual], latest[usual];
        return score_in(query, text, ended, next, earliest, latest);
    }
    std::vector<int> scores(text.size() * 2);
    std::vector<std::size_t> places(query.size() * 2);
    return score_in(query, text, scores.data(), scores.data() + text.size(), places.data(), places.data() + query.size());
}
namespace {
struct Candidate {
    std::size_t index;
    std::uint64_t order; // Ascending: best score first, then the shorter text.
    Candidate(std::size_t at, int score, std::string_view query, std::string_view text)
        : index(at), order(std::uint64_t(std::uint32_t(std::int64_t(INT32_MAX) - score)) << 32) {
        // With nothing typed, the given order is the one that was asked for.
        if (!query.empty()) order |= std::uint32_t(std::min<std::size_t>(text.size(), UINT32_MAX));
    }
};
// Best first. `found` in the texts' order, which equals keep.
std::vector<std::size_t> best_first(std::vector<Candidate> found) {
    std::ranges::stable_sort(found, {}, &Candidate::order);
    std::vector<std::size_t> indices;
    indices.reserve(found.size());
    for (const auto &candidate : found) indices.push_back(candidate.index);
    return indices;
}
}
std::vector<std::size_t> fuzzy_rank(std::string_view query, std::span<const std::string> texts, std::span<const int> bonus) {
    std::vector<Candidate> found;
    for (std::size_t i = 0; i < texts.size(); ++i)
        if (const auto score = fuzzy_score(query, texts[i])) found.emplace_back(i, *score + (i < bonus.size() ? bonus[i] : 0), query, texts[i]);
    return best_first(std::move(found));
}
void FuzzyList::assign(std::vector<std::string> texts) {
    texts_ = std::move(texts);
    current_ = false;
}
const std::vector<std::size_t> &FuzzyList::rank(std::string_view query) {
    if (current_ && query == query_) return ranked_;
    // A text that matches a longer query matches what it began with: the letters are the same ones, in order.
    if (!current_ || !query.starts_with(query_)) {
        matched_.resize(texts_.size());
        std::iota(matched_.begin(), matched_.end(), std::size_t(0));
    }
    query_ = query;
    current_ = true;
    if (query_.empty()) { ranked_ = matched_; return ranked_; }
    std::vector<Candidate> found;
    for (const auto index : matched_)
        if (const auto score = fuzzy_score(query_, texts_[index])) found.emplace_back(index, *score, query_, texts_[index]);
    matched_.clear();
    for (const auto &candidate : found) matched_.push_back(candidate.index);
    ranked_ = best_first(std::move(found));
    return ranked_;
}
} // namespace engine::editor
