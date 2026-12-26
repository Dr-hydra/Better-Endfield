#pragma once

#include <Windows.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include "../../shared/third_party/nlohmann/json.hpp"

namespace prefab_lab {
namespace fs = std::filesystem;
using Json = nlohmann::json;

inline std::string Utf8(const fs::path& path) {
    const auto bytes = path.u8string();
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

inline fs::path FromUtf8(const std::string& text) {
    return fs::path(std::u8string(text.begin(), text.end()));
}

struct Input {
    fs::path path;
    uint64_t bytes{};
    uint64_t written{};

    bool Current() const {
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return false;
        const auto size = (uint64_t(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
        const auto time = (uint64_t(info.ftLastWriteTime.dwHighDateTime) << 32) | info.ftLastWriteTime.dwLowDateTime;
        return size == bytes && written == time;
    }
};

struct ChainProbe {
    std::string renderer, bone, anchor, tip;
    int slot{-1}, weightedVertices{}, chain{-1};
};

struct ClothProbe {
    std::string host;
    int chains{}, points{};
    std::vector<ChainProbe> probes;
};

struct MaterialProbe {
    int slot{};
    std::vector<std::string> textures;
};

struct AssetProbe {
    std::string renderer;
    bool mesh{};
    std::vector<MaterialProbe> materials;
};

struct MeshSlot {
    std::string renderer, name;
    uint32_t target{}, vertices{}, width{}, bones{};
    std::vector<uint32_t> draws;
};

struct SurfaceSlot {
    struct Binding { std::string renderer, property; int slot{}; };
    std::string name;
    uint32_t payload{}, width{}, height{}, mips{};
    int format{};
    bool srgb{};
    Json sampler;
    std::vector<Binding> bindings;

    bool Matches(const SurfaceSlot& other) const {
        return payload==other.payload && name==other.name && format==other.format && srgb==other.srgb &&
            width==other.width && height==other.height && mips==other.mips && sampler==other.sampler;
    }
};

struct Light {
    Input package;
    std::string selection;
    std::vector<MeshSlot> meshes;
    std::vector<SurfaceSlot> textures;

    Light(const fs::path& root, const Json& plan) {
        const auto file = FromUtf8(plan.at("package"));
        if (file.has_root_path() || file.filename() != file || file.native().find(L':') != std::wstring::npos ||
            _wcsicmp(file.extension().c_str(), L".bem")) throw std::runtime_error("invalid package name");
        package = {root / L"packages" / file, plan.at("size"), plan.at("time")};
        selection = plan.value("selection", "");
        for (const auto& row : plan.at("meshes")) {
            meshes.push_back({row.at("renderer"), row.at("name"), row.at("target"), row.at("vertices"),
                              row.at("width"), row.at("bones"), row.at("draws").get<std::vector<uint32_t>>()});
        }
        for (const auto& row : plan.at("textures")) {
            SurfaceSlot slot{row.at("name"), row.at("payload"), row.at("width"), row.at("height"),
                             row.at("mips"), row.at("format"), row.at("srgb"), row.at("sampler"), {}};
            for (const auto& ref : row.at("bindings"))
                slot.bindings.push_back({ref.at("renderer"), ref.at("property"), ref.at("slot")});
            if (slot.bindings.empty()) throw std::runtime_error("unbound private surface");
            textures.emplace_back(std::move(slot));
        }
    }
};

struct Entry {
    std::string bundle;
    std::string name;
    std::string assetPath;
    int64_t assetId{};
    std::string probe;
    std::string physics;
    std::vector<ClothProbe> cloths;
    std::vector<AssetProbe> assets;
    std::optional<Light> light;
    int originalVertices{};
    int vertices{};
    Input file;
    std::string filename;
};

inline void Require(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}

struct Catalog {
    std::vector<Entry> entries;
    std::vector<std::string> notes;

    void Read(const fs::path& root) {
        std::ifstream input(root / L"index.json", std::ios::binary);
        const auto doc = Json::parse(input);
        const int schema = doc.at("schema");
        Require(schema == 2 || schema == 3, "expected a private prefab catalog");
        // Stamps help explain mismatches. Updating a file must not disable any route.
        const auto game = FromUtf8(doc.value("game", ""));
        if (game.is_absolute() && doc.contains("sources")) {
            for (const auto& item : doc["sources"]) {
                const auto rel = FromUtf8(item.value("path", ""));
                if (rel.empty() || rel.has_root_path() || rel.lexically_normal() != rel || *rel.begin() == L"..") continue;
                Input src{game / rel, item.value("size", 0ULL), item.value("time", 0ULL)};
                if (!src.Current()) notes.push_back("source stamp changed " + Utf8(rel));
            }
        }
        std::set<std::string> resources;
        for (const auto& item : doc.at("entries")) {
            try {
                Entry entry;
                entry.bundle = item.at("bundle");
                entry.name = item.at("resource");
                entry.assetPath = item.value("asset_path", "");
                entry.assetId = item.value("asset_id", int64_t{});
                entry.probe = item.value("renderer", "");
                entry.originalVertices = item.value("original_vertices", -1);
                entry.vertices = item.value("vertices", -1);
                entry.physics = item.value("physics", "");
                if (schema == 3) entry.light.emplace(root, item.at("light"));
                // These observations must never gate a replacement.
                try {
                    if (item.contains("cloths")) for (const auto& c : item["cloths"]) {
                        ClothProbe group{c.at("host"), c.value("chains", 0), c.value("points", 0), {}};
                        const auto append = [&](const Json& p) {
                            if (p.value("bone", "").empty()) return;
                            group.probes.push_back({p.value("renderer", ""), p.at("bone"), p.value("anchor", ""),
                                p.value("tip", ""), p.value("slot", -1), p.value("weighted_vertices", 0),
                                p.value("chain", -1)});
                        };
                        if (c.contains("probes")) {
                            for (const auto& p : c["probes"]) append(p);
                        } else append(c); // v3 single-bone catalogs
                        entry.cloths.emplace_back(std::move(group));
                    }
                    if (item.contains("assets")) for (const auto& a : item["assets"]) {
                        AssetProbe probe{a.at("renderer"), a.value("mesh", false), {}};
                        for (const auto& s : a.at("slots"))
                            probe.materials.push_back({s.at("index"),s.at("textures").get<std::vector<std::string>>()});
                        entry.assets.emplace_back(std::move(probe));
                    }
                } catch (const std::exception&) {
                    notes.push_back("incomplete observations " + entry.name);
                }
                const auto file = FromUtf8(entry.bundle).filename();
                Require(file.extension() == L".ab" && !file.has_root_path() &&
                        file.native().find_first_of(L":") == std::wstring::npos, "invalid private filename");
                Require(!entry.name.empty() && (entry.assetId || !entry.assetPath.empty()), "missing prefab identity");
                entry.file = {root / L"bundles" / file, item.value("size", 0ULL), item.value("time", 0ULL)};
                entry.filename = Utf8(entry.file.path);
                Require(resources.insert(entry.name).second, "duplicate resource " + entry.name);
                entries.emplace_back(std::move(entry));
            } catch (const std::exception& error) {
                notes.push_back(std::string("skipped entry ") + error.what());
            }
        }
        Require(!entries.empty(), "empty catalog");
    }
};
} // namespace prefab_lab
