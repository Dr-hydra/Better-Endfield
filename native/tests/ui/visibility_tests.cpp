// Use the actual UI module and an inert touch device. This test must never
// register a global shortcut or generate system input.
#include "../../modules/ui/module.cpp"
#include <stdexcept>

namespace BetterEndfieldNext::UiModule::TouchInput {
int starts = 0;
bool running = false;
bool Start(LogFn) { ++starts; return true; }
void SetEnabled(bool enabled) { running = enabled; }
void Stop() { running = false; }
}

void TestVisibility() {
    using namespace BetterEndfieldNext::UiModule;
    const auto check = [](bool value) {
        if (!value) throw std::runtime_error("visibility or input ownership regression");
    };
    static int pins = 0;
    static bool can_pin = true, can_read = true, active = true, on = true;
    static char set_active, read_canvas, set_canvas;
    BE_HostApiV2 host{};
    host.gchandle_new=[](void*,void*,int) -> uint32_t {return can_pin ? ++pins : 0;};
    host.gchandle_free=[](void*,uint32_t){--pins;};
    host.runtime_invoke=[](void*,const void* method,void*,void** args,void** exception)->void* {
        *exception=nullptr;
        if (method==&set_active) active=*static_cast<bool*>(args[0]);
        if (method==&set_canvas) on=*static_cast<bool*>(args[0]);
        if (method==&read_canvas && can_read) return &on;
        return nullptr;
    };
    host.object_unbox=[](void*,void* boxed){return boxed;};
    g_host=&host;
    g_game_object_set_active_method=&set_active;
    g_original_game_object_set_active=[](void*,bool value,void*){active=value;};
    g_behaviour_get_enabled_method=&read_canvas;
    g_behaviour_set_enabled_method=&set_canvas;
    g_uid_ready=g_layout_ready=true;
    g_hud_ready=false;

    ConfigurationChanged("enabled=true\nhide_uid_enabled=true\nhide_hud_enabled=true");
    check(!TouchInput::starts && g_hide_uid_enabled && !g_hide_hud_enabled);
    check(TrackHiddenUidObject(&active));
    DetourGameObjectSetActive(&active,false,nullptr);
    RestoreHiddenUidObjects();
    check(!active && pins==0);  // a later game request to hide wins
    check(TrackHiddenUidObject(&active));
    RestoreHiddenUidObjects();
    check(active && pins==0);
    can_pin=false;
    check(!TrackHiddenUidObject(&active) && !TrackAndDisableHudCanvas(&on) && on);
    can_pin=true;
    can_read=false;
    check(!TrackAndDisableHudCanvas(&on) && on && pins==0);
    can_read=true;
    check(TrackAndDisableHudCanvas(&on) && !on && pins==1);
    check(TrackAndDisableHudCanvas(&on) && pins==1);
    RestoreHudCanvases();
    check(on && pins==0);
    on=false;
    check(!TrackAndDisableHudCanvas(&on) && pins==0);
    RestoreHudCanvases();
    check(!on);

    ConfigurationChanged("enabled=true\nmobile_ui_enabled=true\nmouse_to_touch_enabled=false");
    check(TouchInput::starts==0 && !TouchInput::running);
    ConfigurationChanged("enabled=true\nmobile_ui_enabled=true\nmouse_to_touch_enabled=true");
    check(TouchInput::starts==1 && TouchInput::running);
    ConfigurationChanged("enabled=false");
    check(!TouchInput::running && !g_mobile_ui_enabled);
    Shutdown();
    std::puts("PASS visibility ownership, missing capabilities, input-on-demand");
}
