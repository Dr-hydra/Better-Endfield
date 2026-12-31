#pragma once
#include "../../shared/input/discrete_hotkey.h"
namespace BetterEndfieldNext::MediaScreen {
inline thread_local unsigned real_control_key_reads=0;
struct RealControlKeys { RealControlKeys(){++real_control_key_reads;} ~RealControlKeys(){--real_control_key_reads;} };
inline bool RealKeyDown(int key){RealControlKeys allow;return Input::Down(key);}
inline bool ExactModifiers(int binding) {
    RealControlKeys allow;
    return Input::ExactModifiers(binding);
}
inline bool ExactKeyDown(int binding) {
    RealControlKeys allow;
    if (!binding || !ExactModifiers(binding)) return false;
#ifdef _WIN32
    if (Input::BaseKey(binding) == VK_RETURN) {
        Input::enter_monitor.Attach(Input::ForegroundThread());
        if (!Input::enter_monitor.Matches(binding)) return false;
    }
#endif
    return Input::Down(Input::BaseKey(binding));
}
}
