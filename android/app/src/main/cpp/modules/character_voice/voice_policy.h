#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace betterendfieldnext::voice {

struct Rule {
    std::string speaker;
    int language = -1; // Explicitly keep the game language.
};

struct Match {
    int language = -1;
    int rank = 0;
    bool Explicit() const { return rank > 1; }
};

inline bool Token(std::string_view value, std::string_view word) {
    if (word.empty()) return false;
    const auto letter = [](char c) { return ('a' <= c && c <= 'z') || ('0' <= c && c <= '9'); };
    size_t pos = 0;
    while ((pos = value.find(word, pos)) != value.npos) {
        const size_t end = pos + word.size();
        if ((!pos || !letter(value[pos - 1])) && (end == value.size() || !letter(value[end]))) return true;
        pos = end;
    }
    return false;
}

// Prefer an exact actor in either source over token evidence or a wildcard.
// Equally strong conflicting evidence is deliberately left to the game.
inline Match Select(const std::vector<Rule>& rules, std::string_view source, bool tokens,
        std::string_view event = {}) {
    Match best;
    for (const auto& rule : rules) {
        const std::string_view full(rule.speaker);
        const auto split = full.find('_', 4);
        const auto code = split == full.npos ? full : full.substr(split + 1);
        auto score = [&](std::string_view value) {
            if (full == "*") return 1;
            if (value.empty()) return 0;
            if (value == full) return 5;
            if (value == code) return 4;
            if (tokens && Token(value, full)) return 3;
            // An embedded full actor ID is stronger evidence than a shared
            // suffix or codename from a different actor.
            if (tokens && value.find("chr_") == value.npos && Token(value, code)) return 2;
            return 0;
        };
        const int a = score(source), b = score(event);
        const int rank = a > b ? a : b;
        if (rank > best.rank) best = {rule.language, rank};
        else if (rank == best.rank && rule.language != best.language) best.language = -1;
    }
    return best;
}

inline bool Prepared(std::string_view names, std::string_view filename) {
    if (filename.empty() || filename.find_first_of("/\\;") != filename.npos) return false;
    while (!names.empty()) {
        const auto end = names.find(';');
        if (names.substr(0, end) == filename) return true;
        if (end == names.npos) break;
        names.remove_prefix(end + 1);
    }
    return false;
}

#pragma pack(push, 1)
struct CatalogHeader {
    char magic[8];
    uint16_t version;
    uint16_t language;
    uint32_t entry_count;
    uint32_t reserved;
    uint64_t entry_offset;
    uint64_t data_offset;
};
struct CatalogEntry {
    uint32_t source_media_id;
    uint32_t target_media_id;
    uint64_t data_offset;
    uint32_t data_size;
    uint32_t reserved;
};
#pragma pack(pop)
static_assert(sizeof(CatalogHeader) == 36);
static_assert(sizeof(CatalogEntry) == 24);

inline bool ValidCatalog(const std::vector<std::byte>& blob, int language) {
    if (blob.size() < sizeof(CatalogHeader)) return false;
    const auto& header = *reinterpret_cast<const CatalogHeader*>(blob.data());
    if (std::memcmp(header.magic, "BEVCAT01", 8) != 0 || header.version != 3 ||
            header.language != language || header.entry_count == 0 || header.entry_offset < sizeof(CatalogHeader) ||
            header.entry_offset > header.data_offset || header.data_offset > header.reserved || header.reserved > blob.size() ||
            header.entry_count > (header.data_offset - header.entry_offset) / sizeof(CatalogEntry)) return false;
    const auto* entries = reinterpret_cast<const CatalogEntry*>(blob.data() + header.entry_offset);
    for (uint32_t i = 0; i < header.entry_count; ++i) {
        const auto& entry = entries[i];
        if (entry.source_media_id == 0 || entry.target_media_id == 0 || entry.data_size == 0 ||
            entry.data_offset < header.data_offset || entry.data_offset > header.reserved ||
            entry.data_size > header.reserved - entry.data_offset ||
            (entry.reserved != 0xffffffffu && entry.reserved > 3)) return false;
    }
    return true;
}

// Indices refer to immutable media buffers. Keep ownership of failed removals
// so subsequent requests only register genuinely missing entries.
class Registration {
public:
    void Reset(size_t count) { active_.assign(count, 0); pending_ = count; }
    size_t Pending() const { return pending_; }
    bool Active(size_t index) const { return active_[index] != 0; }

    template<class Add, class Remove> bool Apply(Add add, Remove remove) {
        if (!pending_) return true;
        std::vector<size_t> added;
        added.reserve(pending_);
        for (size_t i = 0; i < active_.size(); ++i) {
            if (active_[i]) continue;
            if (!add(i)) {
                for (auto it = added.rbegin(); it != added.rend(); ++it)
                    if (remove(*it)) Missing(*it);
                return false;
            }
            active_[i] = 1;
            --pending_;
            added.push_back(i);
        }
        return true;
    }
    void Missing(size_t index) {
        if (active_[index]) {
            active_[index] = 0;
            ++pending_;
        }
    }
private:
    std::vector<uint8_t> active_;
    size_t pending_ = 0;
};

} // namespace betterendfieldnext::voice
