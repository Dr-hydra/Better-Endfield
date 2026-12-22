#pragma once
#include "panel_layout.h"
#include <Windows.h>
#include <map>

namespace BetterEndfieldNext::CustomModel::ModelOverlay {
// Only map fixed, local resource types. Never use a URL supplied by the frame
// as an absolute filesystem path, or follow junctions inside the package.
inline const wchar_t* AuthorMime(const std::filesystem::path& path){
    static const std::map<std::wstring,const wchar_t*> types={
        {L".js",L"text/javascript"},{L".mjs",L"text/javascript"},{L".css",L"text/css"},
        {L".jpg",L"image/jpeg"},{L".jpeg",L"image/jpeg"},{L".png",L"image/png"},
        {L".svg",L"image/svg+xml"},{L".webp",L"image/webp"},{L".avif",L"image/avif"},
        {L".gif",L"image/gif"},{L".woff2",L"font/woff2"},{L".woff",L"font/woff"},
        {L".ttf",L"font/ttf"},{L".otf",L"font/otf"}
    };
    const auto it=types.find(path.extension().wstring());
    return it==types.end()?nullptr:it->second;
}
inline std::filesystem::path AuthorFile(const std::filesystem::path& package,std::wstring_view relative){
    if(package.empty()||relative.empty()||relative.front()=='/'||relative.back()=='/'||
       relative.find_first_of(L"\\:*?\"<>|")!=relative.npos||relative.find(L'\0')!=relative.npos)return {};
    const auto stem=package.stem();
    if(stem.empty()||stem==L"."||stem==L"..")return {};
    auto file=package.parent_path();
    const auto parts=std::filesystem::path("assets")/stem/"ui"/std::filesystem::path(relative);
    DWORD attributes=0;
    for(const auto& part:parts){
        const auto& name=part.native();
        if(name.empty()||name.back()==L'.'||name.back()==L' ')return {};
        file/=part;
        attributes=GetFileAttributesW(file.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))return {};
    }
    if(attributes&FILE_ATTRIBUTE_DIRECTORY)return {};
    return relative==L"index.html"||AuthorMime(file)?file:std::filesystem::path{};
}
}
