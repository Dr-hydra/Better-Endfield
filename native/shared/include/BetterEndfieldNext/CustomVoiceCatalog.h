#pragma once

#include "VoiceCatalog.h"
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#include <Windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace BetterEndfieldNext::Voice {

// A catalog is published by atomic rename. Keep reading the original file even
// when another pack is installed. Large voice packs are paged in by the OS.
class VoiceMapping {
public:
    VoiceMapping() = default;
    VoiceMapping(const VoiceMapping&) = delete;
    VoiceMapping& operator=(const VoiceMapping&) = delete;

    ~VoiceMapping() {
        if (!data_) return;
#ifdef _WIN32
        UnmapViewOfFile(data_);
#else
        munmap(data_, size_);
#endif
    }

    bool Open(const std::filesystem::path& path) {
#ifdef _WIN32
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER length{};
        HANDLE mapping = nullptr;
        if (GetFileSizeEx(file, &length) && length.QuadPart > 0) {
            size_ = static_cast<size_t>(length.QuadPart);
            mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        }
        CloseHandle(file);
        if (!mapping) return false;
        data_ = static_cast<uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
        CloseHandle(mapping);
#else
        int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return false;
        struct stat info{};
        if (fstat(fd, &info) == 0 && info.st_size > 0 && S_ISREG(info.st_mode)) {
            size_ = static_cast<size_t>(info.st_size);
            void* view = mmap(nullptr, size_, PROT_READ, MAP_PRIVATE, fd, 0);
            if (view != MAP_FAILED) data_ = static_cast<uint8_t*>(view);
        }
        close(fd);
#endif
        return data_ != nullptr;
    }

    std::span<const uint8_t> Bytes() const { return {data_, size_}; }

private:
    uint8_t* data_ = nullptr;
    size_t size_ = 0;
};

struct ExternalVoice {
    const uint8_t* data = nullptr;
    uint32_t size = 0;
    uint32_t codec = 0;
    float seconds = 0;
    uint32_t external_event = 0;
};

// The v3 media table remains intact. v4 appends [count, {path, dialog key,
// codec, external event, payload offset, payload length}...] after the common duration table.
class CustomVoiceCatalog {
    struct Cursor {
        std::span<const uint8_t> bytes;
        template<class T> bool Take(T& value) {
            if (bytes.size() < sizeof(T)) return false;
            std::memcpy(&value, bytes.data(), sizeof(T));
            bytes = bytes.subspan(sizeof(T));
            return true;
        }
        bool Text(std::string& text) {
            uint32_t size;
            if (!Take(size) || !size || size > 4096 || size > bytes.size()) return false;
            text.assign(reinterpret_cast<const char*>(bytes.data()), size);
            bytes = bytes.subspan(size);
            for (char& c : text) {
                if (c == '\0') return false;
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 'a' - 'A');
                if (c == '\\') c = '/';
            }
            return true;
        }
    };

public:
    std::shared_ptr<VoiceMapping> file = std::make_shared<VoiceMapping>();
    std::vector<VoiceCatalogEntryV1> media;
    std::unordered_map<std::string, float> durations;
    std::unordered_map<std::string, ExternalVoice> profiles;
    std::unordered_map<uint32_t, ExternalVoice> events;
    bool HasExternal() const { return !profiles.empty() || !events.empty(); }
    std::unordered_map<std::string, int32_t> external_keys;
    std::unordered_map<int32_t, float> external_durations;

    bool Load(const std::filesystem::path& path) {
        return file->Bytes().empty() && file->Open(path) && Parse(file->Bytes());
    }

    // Callers pass normalized strings. Drop only the language segment, never
    // match story lines using the character name, a substring or an event ID.
    const ExternalVoice* FindSource(std::string_view path) const {
        if (profiles.empty()) return nullptr;
        if (path.starts_with("voice/")) {
            auto end = path.find('/', 6);
            if (end == std::string_view::npos || end == 6) return nullptr;
            path.remove_prefix(end + 1);
        }
        auto found = profiles.find(std::string(path));
        return found == profiles.end() ? nullptr : &found->second;
    }

    bool Parse(std::span<const uint8_t> bytes) {
        Cursor cursor{bytes};
        VoiceCatalogHeaderV1 header;
        if (!cursor.Take(header) || std::memcmp(header.magic, "BEVCAT01", 8) != 0 ||
            (header.version != 3 && header.version != 4) || header.language != 0xffff ||
            header.entry_offset != sizeof(header) || header.data_offset != sizeof(header) +
                uint64_t(header.entry_count) * sizeof(VoiceCatalogEntryV1) ||
            header.data_offset > header.reserved || header.reserved > bytes.size()) return false;
        auto valid = [&](uint64_t offset, uint32_t size) {
            return size && offset >= header.data_offset && offset < header.reserved &&
                size <= header.reserved - offset;
        };
        for (uint32_t i = 0; i < header.entry_count; ++i) {
            VoiceCatalogEntryV1 entry;
            if (!cursor.Take(entry) || entry.reserved > 3 || !entry.source_media_id ||
                !entry.target_media_id || !valid(entry.data_offset, entry.data_size)) return false;
            media.push_back(entry);
        }
        cursor.bytes = bytes.subspan(header.reserved);
        uint32_t count;
        if (!cursor.Take(count)) return false;
        for (uint32_t i = 0; i < count; ++i) {
            std::string id;
            float seconds;
            if (!cursor.Text(id) || !cursor.Take(seconds) || !std::isfinite(seconds) ||
                seconds <= 0 || seconds > 3600 || !durations.emplace(id, seconds).second)
                return false;
        }
        if (header.version == 4) {
            if (!cursor.Take(count) || !count || count > durations.size()) return false;
            for (uint32_t i = 0; i < count; ++i) {
                std::string path;
                int32_t key;
                uint32_t codec, external_event, size;
                uint64_t offset;
                if (!cursor.Text(path) || !cursor.Take(key) || !cursor.Take(codec) ||
                    !cursor.Take(external_event) || !cursor.Take(offset) || !cursor.Take(size) ||
                    !codec || !valid(offset, size) || offset % 16) return false;
                if (external_event) {
                    // A shared short-event source is addressed by its own event,
                    // never the Media ID owned by both events.
                    auto duration = durations.find(path);
                    if (!path.starts_with("chr_") || path.find('/') != std::string::npos ||
                        path.find("_sv") == std::string::npos || duration == durations.end() ||
                        !external_keys.emplace(path, key).second ||
                        !external_durations.emplace(key, duration->second).second ||
                        !events.emplace(static_cast<uint32_t>(key), ExternalVoice{
                            bytes.data() + offset, size, codec, duration->second, external_event}).second)
                        return false;
                    continue;
                }
                if (!path.ends_with(".wem")) return false;
                const auto folder = path.find('/');
                if (folder == std::string::npos || !path.starts_with('v') ||
                    path.compare(folder, 12, "/characters/") != 0) return false;
                auto name = path.find('/', folder + 12);
                if (name == std::string::npos || name != path.rfind('/') || name + 5 >= path.size())
                    return false;
                auto id = path.substr(name + 1, path.size() - name - 5);
                auto character = path.substr(folder + 12, name - folder - 12);
                auto duration = durations.find(id);
                if (duration == durations.end() || !character.starts_with("chr_") ||
                    !id.starts_with(character + "_") ||
                    !external_keys.emplace(id, key).second ||
                    !external_durations.emplace(key, duration->second).second ||
                    !profiles.emplace(path, ExternalVoice{bytes.data() + offset, size,
                        codec, duration->second}).second) return false;
            }
        }
        return cursor.bytes.empty() && (!media.empty() || HasExternal());
    }
};

} // namespace BetterEndfieldNext::Voice
