#pragma once

// Synthetic raw-payload BEM files shared by native reader tests.
#include "../shared/third_party/nlohmann/json.hpp"
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace BemFixture {
#pragma pack(push,1)
struct Header {
    char magic[8];
    uint16_t major, minor;
    uint32_t size;
    uint64_t file, manifest;
    uint32_t count, flags;
};
struct Entry { uint32_t codec, reserved; uint64_t offset, stored, decoded; };
#pragma pack(pop)
static_assert(sizeof(Header)==40 && sizeof(Entry)==32);

inline std::vector<uint8_t> Pack(const nlohmann::json& manifest, uint16_t minor,
    const std::vector<std::vector<uint8_t>>& payloads = {}) {
    const auto json = manifest.dump();
    Header header{};
    std::memcpy(header.magic, "BEM\0PKG\0", 8);
    header.major = 1;
    header.minor = minor;
    header.size = sizeof(Header);
    header.manifest = json.size();
    header.count = static_cast<uint32_t>(payloads.size());
    header.file = sizeof(Header) + json.size() + payloads.size() * sizeof(Entry);
    std::vector<Entry> entries;
    for (const auto& bytes : payloads) {
        entries.push_back({0, 0, header.file, bytes.size(), bytes.size()});
        header.file += bytes.size();
    }
    std::vector<uint8_t> data(static_cast<size_t>(header.file));
    std::memcpy(data.data(), &header, sizeof(header));
    std::memcpy(data.data()+sizeof(header), json.data(), json.size());
    if (!entries.empty()) {
        std::memcpy(data.data()+sizeof(header)+json.size(), entries.data(), entries.size()*sizeof(Entry));
    }
    for (size_t i=0; i<payloads.size(); ++i) {
        if (!payloads[i].empty())
            std::memcpy(data.data()+entries[i].offset, payloads[i].data(), payloads[i].size());
    }
    return data;
}

struct File {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("bem-reader-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".bem");
    ~File() { std::error_code ignored; std::filesystem::remove(path, ignored); }
    void Write(const std::vector<uint8_t>& bytes) const {
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        if (!out) throw std::runtime_error("Fixture write failed");
    }
};
} // namespace BemFixture
