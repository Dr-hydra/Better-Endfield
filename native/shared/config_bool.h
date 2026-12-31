#pragma once
#include <optional>
#include <string_view>

namespace BetterEndfieldNext::Config {

template<class Char>
constexpr std::optional<bool> Boolean(std::basic_string_view<Char> text) {
    const auto space = [](Char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    while (!text.empty() && space(text.back())) text.remove_suffix(1);
    const auto equals = [text](std::string_view word) {
        if (word.size() != text.size()) return false;
        for (size_t i = 0; i < word.size(); ++i) {
            auto ch = text[i];
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<Char>(ch + ('a' - 'A'));
            if (ch != static_cast<Char>(word[i])) return false;
        }
        return true;
    };
    if (equals("1") || equals("true") || equals("yes") || equals("on")) return true;
    if (equals("0") || equals("false") || equals("no") || equals("off")) return false;
    return std::nullopt;
}

} // namespace BetterEndfieldNext::Config
