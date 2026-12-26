#pragma once
#include <algorithm>
#include <filesystem>

namespace BetterEndfieldNext::CustomModel::ModelOverlay {
inline constexpr float PanelWidth=510,PanelHeight=566;

// Navigation alone does not mean there is anything to show. The first
// catalogue must be sent and acknowledged before the HWND can be revealed.
class PanelStartup {
    enum class Phase { Idle, Starting, AwaitingRender, Ready, Closed };
    Phase phase_=Phase::Idle;
public:
    bool Begin(){
        if(phase_!=Phase::Idle)return false;
        phase_=Phase::Starting;
        return true;
    }
    void Sent(){if(phase_==Phase::Starting)phase_=Phase::AwaitingRender;}
    void Rendered(){if(phase_==Phase::AwaitingRender)phase_=Phase::Ready;}
    void Close(){phase_=Phase::Closed;}
    bool Ready()const{return phase_==Phase::Ready;}
    bool Closed()const{return phase_==Phase::Closed;}
};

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
