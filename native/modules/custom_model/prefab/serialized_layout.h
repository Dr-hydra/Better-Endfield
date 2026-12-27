#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace BetterEndfieldNext::CustomModel::Prefab::Layout {
// An asset can keep its path, ID and Unity version while a serialized
// MonoBehaviour changes. Never infer this from the author's game_baseline.
enum class RenderHelper { Unknown, Original, PersistentMaterials };

inline uint32_t Little(const char* p) {
    uint32_t value;
    std::memcpy(&value,p,sizeof(value)); // Windows x64 and Android arm64
    return value;
}
inline uint64_t Big(const char* p,size_t count) {
    uint64_t value=0;
    while (count--) value=(value<<8)|static_cast<unsigned char>(*p++);
    return value;
}

// Unity SerializedFile v22. Inspect only top-level names in an individual
// script's TypeTree. Mesh bytes, nested fields and asset names cannot match.
inline RenderHelper InspectTypes(std::string_view meta) {
    const auto version=meta.find('\0');
    if (version==meta.npos || meta.size()-version<10 || meta[version+5]!=1)
        return RenderHelper::Unknown;
    const auto count=Little(meta.data()+version+6);
    meta.remove_prefix(version+10);
    for (uint32_t i=0;i<count;++i) {
        if (meta.size()<31) break;
        const bool behaviour=Little(meta.data())==114;
        const size_t header=behaviour?39:23; // class, flags, script index, optional script ID, type ID
        if (meta.size()<header+8) break;
        const uint64_t nodes=Little(meta.data()+header);
        const auto bytes=Little(meta.data()+header+4);
        meta.remove_prefix(header+8);
        if (nodes*32+bytes+4>meta.size()) break;
        if (behaviour) {
            const auto strings=meta.substr(nodes*32,bytes);
            bool vfx=false,children=false,custom=false,materials=false;
            for (uint64_t j=0;j<nodes;++j) {
                const auto* node=meta.data()+j*32;
                if (node[2]!=1) continue;
                const auto name=Little(node+8);
                if (name>=strings.size()) continue; // common Unity string
                const auto end=strings.find('\0',name);
                if (end==strings.npos) return RenderHelper::Unknown;
                const auto field=strings.substr(name,end-name);
                vfx|=field=="vfxAssets";
                children|=field=="childrenRenderHelperList";
                custom|=field=="customRenderers";
                materials|=field=="persistentAddictiveMaterials";
            }
            if (vfx && children && custom)
                return materials?RenderHelper::PersistentMaterials:RenderHelper::Original;
        }
        meta.remove_prefix(nodes*32+bytes);
        const uint64_t deps=Little(meta.data());
        if (deps*4+4>meta.size()) break;
        meta.remove_prefix(deps*4+4);
    }
    return RenderHelper::Unknown;
}

// BE local archives contain one aligned, uncompressed CAB. Read only the
// header and type metadata. Other formats remain on their usual route.
template<class Read>
RenderHelper Inspect(uint64_t length,Read read) {
    const auto prefix=read(0,std::min<uint64_t>(length,4096));
    for (size_t start=0;start+48<=prefix.size();start+=16) {
        const char* h=prefix.data()+start;
        if (Big(h+8,4)!=22 || h[16]!=0 || Big(h+24,8)!=length-start) continue;
        const auto size=Big(h+20,4);
        const auto data=Big(h+32,8);
        if (!size || size+48>data || data>length-start) continue;
        // A bounded prefix suffices for the script tables even in a large CAB.
        return InspectTypes(read(start+48,std::min<uint64_t>(size,1024*1024)));
    }
    return RenderHelper::Unknown;
}
inline RenderHelper Inspect(std::string_view bytes) {
    return Inspect(bytes.size(),[&](size_t offset,size_t length){return bytes.substr(offset,length);});
}
} // namespace BetterEndfieldNext::CustomModel::Prefab::Layout
