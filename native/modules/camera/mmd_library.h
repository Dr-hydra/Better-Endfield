#pragma once
// MMD work library: <install>\mmd\<work folder>\set.ini plus the files it names.
// The manager copies imported files there; the camera module and the overlay
// only read it. set.ini is UTF-8:
//   [set]
//   name=Display name
//   motion=motion.vmd      ; body/face motion VMD (required unless camera is supplied)
//   camera=camera.vmd      ; optional, falls back to the motion's camera keys
//   face=face.vmd          ; optional, replaces the motion's morph keys
//   motion2..motion4       ; optional, squad playback: 2nd..4th dancer
//   face2..face4           ; optional, their face VMDs
//   music=music.mp3        ; optional WAV/MP3/M4A/AAC/FLAC/WMA/OGG
//   audio_offset=0         ; seconds; music position = motion time + offset
// File entries must be plain names inside the work folder.
#include "utf8.h"
#include <algorithm>
#include <cctype>
#include <limits>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace BetterEndfieldNext::MmdLibrary {

inline constexpr size_t kMaxAndroidWorks = 512; // bounded status JSON, not a desktop list limit
inline constexpr size_t kMaxTitle = 120, kMaxFileName = 200; // Unicode code points
inline constexpr uintmax_t kMaxSetFileBytes = 16u * 1024u;
inline constexpr size_t kExtraDancers = 3; // motion2..motion4

struct Work {
    std::filesystem::path folder;
    std::string folder_name; // UTF-8 folder name, the stable identifier
    std::string name;        // UTF-8 display name
    std::filesystem::path motion, camera, face, music;
    std::filesystem::path extra_motion[kExtraDancers], extra_face[kExtraDancers];
    double audio_offset = 0.0;
};

inline std::string Trim(std::string_view text) {
    size_t begin = 0, end = text.size();
    while (begin < end && static_cast<unsigned char>(text[begin]) <= ' ') ++begin;
    while (end > begin && static_cast<unsigned char>(text[end - 1]) <= ' ') --end;
    return std::string(text.substr(begin, end - begin));
}

inline std::filesystem::path FromUtf8(std::string_view text) {
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

inline std::string ToUtf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

// Only a bare file name is accepted: no separators, drive letters or "..".
inline bool PlainFileName(std::string_view name) {
    if (name.empty() || name == "." || name == ".." ||
        CameraText::Prefix(name, kMaxFileName).size() != name.size()) return false;
    for (char character : name) {
        if (character == '/' || character == '\\' || character == ':' ||
            static_cast<unsigned char>(character) < ' ') {
            return false;
        }
    }
    return true;
}

inline bool PlainFolderName(std::string_view name) { return PlainFileName(name); }

inline bool LoadWork(const std::filesystem::path& folder, Work& work, std::string& error) {
    std::error_code status;
    const std::filesystem::path file = folder / L"set.ini";
    const uintmax_t size = std::filesystem::file_size(file, status);
    if (status || size == 0 || size > kMaxSetFileBytes) {
        error = "set.ini missing or too large";
        return false;
    }
    std::ifstream input(file, std::ios::binary);
    std::string text(static_cast<size_t>(size), '\0');
    if (!input.read(text.data(), static_cast<std::streamsize>(text.size())) ||
        input.peek() != std::char_traits<char>::eof() || input.bad()) {
        error = "set.ini changed or could not be read completely";
        return false;
    }
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }
    Work next;
    next.folder = folder;
    next.folder_name = ToUtf8(folder.filename());
    next.name = CameraText::Prefix(next.folder_name, kMaxTitle);
    size_t position = 0;
    while (position <= text.size()) {
        size_t end = text.find('\n', position);
        if (end == std::string::npos) end = text.size();
        const std::string line = Trim(std::string_view(text).substr(position, end - position));
        position = end + 1;
        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') continue;
        const size_t equals = line.find('=');
        if (equals == std::string::npos) continue;
        std::string key = Trim(std::string_view(line).substr(0, equals));
        std::transform(key.begin(), key.end(), key.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const std::string value = Trim(std::string_view(line).substr(equals + 1));
        const auto file_entry = [&](std::filesystem::path& target) {
            if (value.empty()) return true;
            if (!PlainFileName(value)) {
                error = key + " must be a file name inside the work folder";
                return false;
            }
            target = folder / FromUtf8(value);
            return true;
        };
        if (key == "name" && !value.empty()) {
            const auto title = CameraText::Prefix(value, kMaxTitle);
            if (!title.empty()) next.name = title;
        }
        else if (key == "motion") { if (!file_entry(next.motion)) return false; }
        else if (key == "camera") { if (!file_entry(next.camera)) return false; }
        else if (key == "face") { if (!file_entry(next.face)) return false; }
        else if (key == "music") { if (!file_entry(next.music)) return false; }
        else if (key.size() == 7 && key.compare(0, 6, "motion") == 0 && key[6] >= '2' && key[6] <= '4') {
            if (!file_entry(next.extra_motion[key[6] - '2'])) return false;
        } else if (key.size() == 5 && key.compare(0, 4, "face") == 0 && key[4] >= '2' && key[4] <= '4') {
            if (!file_entry(next.extra_face[key[4] - '2'])) return false;
        }
        else if (key == "audio_offset") {
            const double offset = std::strtod(value.c_str(), nullptr);
            next.audio_offset = std::isfinite(offset) ? std::clamp(offset, -600.0, 600.0) : 0.0;
        }
    }
    if (next.motion.empty() && next.camera.empty()) {
        error = "set.ini names neither a motion nor a camera VMD";
        return false;
    }
    work = std::move(next);
    return true;
}

// Listing a work does not require retaining its full set of filesystem paths.
struct Entry {
    std::string folder_name, name;
    bool camera, face, music;
};

struct Catalogue {
    std::vector<Entry> items;
    size_t omitted = 0;
};

inline Catalogue Scan(const std::filesystem::path& root, size_t id_capacity,
        size_t limit = std::numeric_limits<size_t>::max()) {
    Catalogue catalogue;
    auto& items = catalogue.items;
    std::error_code status;
    if (!std::filesystem::is_directory(root, status)) return catalogue;
    const auto less = [](const Entry& a, const Entry& b) {
        return a.name == b.name ? a.folder_name < b.folder_name : a.name < b.name;
    };
    for (std::filesystem::directory_iterator it(root, status), end; !status && it != end;
         it.increment(status)) {
        std::error_code item_status;
        if (!it->is_directory(item_status)) continue;
        Work work;
        std::string error;
        if (!LoadWork(it->path(), work, error)) continue;
        if (work.folder_name.size() >= id_capacity || !PlainFolderName(work.folder_name)) {
            ++catalogue.omitted;
            continue;
        }
        items.push_back({std::move(work.folder_name), std::move(work.name),
            !work.camera.empty(), !work.face.empty(), !work.music.empty()});
        if (limit != std::numeric_limits<size_t>::max()) {
            // Keep the lexicographically first N independent of directory traversal order.
            std::push_heap(items.begin(), items.end(), less);
            if (items.size() > limit) {
                std::pop_heap(items.begin(), items.end(), less);
                items.pop_back();
                ++catalogue.omitted;
            }
        }
    }
    std::sort(items.begin(), items.end(), less);
    return catalogue;
}

} // namespace BetterEndfieldNext::MmdLibrary
