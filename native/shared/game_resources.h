#pragma once
#include "third_party/nlohmann/json.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <vector>

namespace BetterEndfieldNext::Resources {
inline bool Version(const std::string& text,std::array<unsigned,4>& value) {
    size_t begin=0;
    for(size_t i=0;i<4;++i) {
        auto end=text.find('.',begin);if((i==3)!=(end==std::string::npos))return false;
        if(end==std::string::npos)end=text.size();
        const auto parsed=std::from_chars(text.data()+begin,text.data()+end,value[i]);
        if(parsed.ec!=std::errc{} || parsed.ptr!=text.data()+end)return false;begin=end+1;
    }return true;
}
namespace detail {
inline std::filesystem::path RelativePath(const std::string& relative) {
    if (relative.empty() || relative.front()=='/' || relative.find('\\')!=relative.npos ||
        relative.find(':')!=relative.npos || relative.find('\0')!=relative.npos ||
        relative.find("//")!=relative.npos) return {};
    auto rel=std::filesystem::path(std::u8string(relative.begin(),relative.end()));
    for(const auto& part:rel) if(part==".." || part=="." || part.empty()) return {};
    return rel;
}

inline std::filesystem::path CheckedFile(const std::filesystem::path& root,
    const std::filesystem::path& relative, const nlohmann::json& size) {
    if (relative.empty() || !size.is_number_unsigned()) return {};
    auto path = root;
    for (const auto& part : relative) {
        path /= part;
        if (std::filesystem::is_symlink(path)) return {};
    }
    path = std::filesystem::canonical(path);
    const auto mismatch = std::mismatch(root.begin(),root.end(),path.begin(),path.end());
    if (mismatch.first != root.end() || mismatch.second == path.end() ||
        !std::filesystem::is_regular_file(path) || std::filesystem::file_size(path)!=size.get<uint64_t>()) return {};
    return path;
}
}

inline std::filesystem::path CoreFile(const std::filesystem::path& moduleDirectory,
    const std::string& relative) {
    try {
        const auto rel=detail::RelativePath(relative);
        if (rel.empty()) return {};
        const auto resources=moduleDirectory.parent_path()/"resources";
        const auto directory=resources/"core/windows";
        if(!std::filesystem::is_directory(directory))return {};
        auto trim=[](std::string& s) {
            while(!s.empty() && (s.back()=='\r' || s.back()=='\n' || s.back()==' ' || s.back()=='\t'))s.pop_back();
        };
        bool hasBundled=false;std::string bundledVersion,bundledToken;
        if(std::filesystem::is_regular_file(directory/".bundled")) {
            std::ifstream marker(directory/".bundled");
            std::getline(marker,bundledVersion);
            trim(bundledVersion);
            std::array<unsigned,4> parsed{};
            hasBundled=Version(bundledVersion,parsed);
            if(std::getline(marker,bundledToken))trim(bundledToken);
        }
        std::string selected;
        if(std::filesystem::is_regular_file(resources/"state.json")) {
            try {
                std::ifstream input(resources/"state.json");const auto state=nlohmann::json::parse(input);
                if(hasBundled) {
                    const bool matched=bundledToken.empty()
                        ? state.value("bundled.core.windows",std::string{})==bundledVersion
                        : state.value("bundled.token.windows",std::string{})==bundledToken;
                    selected=matched?state.value("core.windows",bundledVersion):bundledVersion;
                } else {
                    selected=state.value("core.windows",std::string{});
                }
            } catch(const std::exception&) {
                if(hasBundled)selected=bundledVersion; else return {};
            }
        } else if(hasBundled) {
            selected=bundledVersion;
        }
        std::vector<std::pair<std::array<unsigned,4>,std::filesystem::path>> candidates;
        for(const auto& entry:std::filesystem::directory_iterator(directory)) {
            std::error_code ec;
            std::array<unsigned,4> version{};
            const auto utf8=entry.path().filename().u8string();
            const std::string name(utf8.begin(),utf8.end());
            if(entry.is_directory(ec) && !entry.is_symlink(ec) && !ec &&
                Version(name,version) && (selected.empty() || selected==name))
                candidates.emplace_back(version,entry.path());
        }
        std::sort(candidates.rbegin(),candidates.rend());
        const auto base=std::filesystem::canonical(directory);
        for(const auto& candidate:candidates) {
            try {
                const auto root=std::filesystem::canonical(candidate.second);
                if (root.parent_path()!=base || std::filesystem::is_symlink(root/"manifest.json")) continue;
                std::ifstream input(root/"manifest.json"); if(!input)continue;
                const auto m=nlohmann::json::parse(input);
                if(m.at("schemaVersion")!=1 || m.at("kind")!="betterendfield-resource-pack" ||
                    m.at("packageType")!="core" || m.at("platform")!="windows" ||
                    m.at("version")!=candidate.second.filename().string())continue;
                const auto& files=m.at("files");
                if (!files.is_object() || files.empty()) continue;
                if (selected.empty()) {
                    // Pick one complete, unpinned version, independent of which
                    // consumer asks first. Never assemble a pack from two trees.
                    bool complete=true;
                    for (const auto& [key,size] : files.items()) {
                        if (detail::CheckedFile(root,detail::RelativePath(key),size).empty()) {
                            complete=false;
                            break;
                        }
                    }
                    if (!complete) continue;
                }
                if (!files.contains(relative)) return {};
                return detail::CheckedFile(root,rel,files.at(relative));
            } catch(const std::exception&) {
                if (!selected.empty()) return {};
            }
        }
    } catch(const std::exception&) {}
    return {};
}
}
