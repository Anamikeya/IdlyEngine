#pragma once
// How a line of input or of a test is cut into words: "texts in quotes" are one word, and a '#' outside them starts a comment.
#include <engine/core/Result.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace engine::player {

struct Word {
    std::string text;
    bool quoted = false;
    bool is(std::string_view word) const { return !quoted && text == word; }
};

inline bool space(char c) { return c == ' ' || c == '\t' || c == '\r'; }
inline std::string_view trim(std::string_view s) {
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}
// The line without its comment: a '#' in quotes is text.
inline std::string_view without_comment(std::string_view line) {
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        if (quoted && line[i] == '\\') ++i;
        else if (line[i] == '"') quoted = !quoted;
        else if (line[i] == '#' && !quoted) return line.substr(0, i);
    }
    return line;
}
// Words and "texts in quotes", in which \" is a quote and \\ a backslash, as in a scene file.
inline Result<std::vector<Word>> split_words(std::string_view s) {
    std::vector<Word> out;
    for (std::size_t i = 0; i < s.size();) {
        if (space(s[i])) { ++i; continue; }
        Word word;
        if (s[i] == '"') {
            word.quoted = true;
            bool closed = false;
            for (++i; i < s.size() && !closed; ++i) {
                if (s[i] == '"') closed = true;
                else word.text += s[i] == '\\' && i + 1 < s.size() && (s[i + 1] == '"' || s[i + 1] == '\\') ? s[++i] : s[i];
            }
            if (!closed) return fail(ErrorCode::ParseError, "a quote is missing its closing \"");
        } else
            while (i < s.size() && !space(s[i]) && s[i] != '"') word.text += s[i++];
        out.push_back(std::move(word));
    }
    return out;
}

} // namespace engine::player
