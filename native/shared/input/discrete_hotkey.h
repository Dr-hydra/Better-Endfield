#pragma once
#include "hotkey.h"
#include <atomic>

namespace BetterEndfieldNext::Input {

inline DWORD ForegroundThread() {
    const auto window = GetForegroundWindow();
    DWORD process = 0;
    const auto thread = window ? GetWindowThreadProcessId(window, &process) : 0;
    return process == GetCurrentProcessId() ? thread : 0;
}

#if defined(_WIN32) && !defined(__ANDROID__)
// GetAsyncKeyState(VK_RETURN) combines two keys. Observe only Return messages
// on the game's foreground thread, only while a binding needs the distinction.
// The callback never consumes a message.
class EnterMonitor {
    inline static std::atomic_uint held{};
    DWORD thread_ = 0;
    HHOOK hook_ = nullptr;
    static LRESULT CALLBACK Observe(int code, WPARAM key, LPARAM flags) {
        if (code == HC_ACTION && key == VK_RETURN) {
            const auto mask = (flags & (1u << 24)) ? 2u : 1u;
            if (flags & (1u << 31)) held.fetch_and(~mask);
            else held.fetch_or(mask);
        }
        return CallNextHookEx(nullptr, code, key, flags);
    }
public:
    void Attach(DWORD thread) {
        if (thread == thread_) return;
        if (hook_) UnhookWindowsHookEx(hook_);
        held.store(0);
        thread_ = thread;
        hook_ = thread ? SetWindowsHookExW(WH_KEYBOARD, Observe, nullptr, thread) : nullptr;
    }
    bool Matches(int key) const {
        return hook_ && (held.load() & (IsNumpadEnter(key) ? 2u : 1u));
    }
    ~EnterMonitor() { Attach(0); }
};
inline EnterMonitor enter_monitor;
#endif

// Sample the base key even when an extra modifier is held. Releasing Ctrl
// while holding Ctrl+K must not turn into a second, bare K press.
struct HotkeyLatch {
    bool held = true;
    int previous_binding = 0;
    bool Update(bool focused, bool down, bool matches) {
        const bool fire = focused && down && matches && !held;
        held = !focused || down;
        return fire;
    }
    bool Pressed(int binding) {
        if (binding != previous_binding) {
            previous_binding = binding;
            held = true;
        }
        if (!binding) return false;
        const auto thread = ForegroundThread();
        const int key = BaseKey(binding);
#if defined(_WIN32) && !defined(__ANDROID__)
        if (key == VK_RETURN) {
            enter_monitor.Attach(thread);
            const bool down = thread && Down(key);
            return Update(thread != 0, down, down && enter_monitor.Matches(binding) && ExactModifiers(binding));
        }
#endif
        const bool down = thread && Down(key);
        return Update(thread != 0, down, down && ExactModifiers(binding));
    }
};

} // namespace BetterEndfieldNext::Input
