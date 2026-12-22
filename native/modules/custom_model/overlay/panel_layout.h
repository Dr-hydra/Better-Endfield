#pragma once
#include <algorithm>
#include <filesystem>

namespace BetterEndfieldNext::CustomModel::ModelOverlay {
inline constexpr float PanelWidth=510,PanelHeight=566;

// Work in device-independent units. Only the displayed size is clamped to
// the client area, so returning to a larger monitor restores the preference.
inline int FitZoom(float width,float height,int requested){
    const float fit=std::min(width/PanelWidth,height/PanelHeight);
    const int automatic=std::clamp(static_cast<int>(fit*6.5f)*10,50,100);
    return std::min(requested?requested:automatic,std::max(25,static_cast<int>(fit*100)));
}
inline std::filesystem::path AssetsFor(const std::filesystem::path& file){
    return file.parent_path()/"assets"/file.stem();
}
}
