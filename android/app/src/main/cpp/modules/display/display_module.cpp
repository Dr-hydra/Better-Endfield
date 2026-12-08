#include "display_module.h"

#include "android_frame.h"
#include "core/log.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/mman.h>
#include <unistd.h>

namespace betterendfieldnext {
namespace {

// Resolved through il2cpp_resolve_icall, i.e. the engine's own entry points
// rather than the managed wrappers. The managed Screen.SetResolution validates
// the requested size and silently keeps the old one, which is why the wrapper is
// not usable here; the icall below is the implementation the wrapper calls.
using SetResolutionFn = void (*)(int width, int height, int full_screen_mode,
    int* preferred_refresh_rate);
using GetSystemExtFn = void (*)(void* self, int* width, int* height);
using SetFrameRateFn = void (*)(int frame_rate);
using SetOrientationFn = void (*)(int orientation);

SetResolutionFn set_resolution = nullptr;
GetSystemExtFn get_system_ext = nullptr;
SetFrameRateFn set_frame_rate = nullptr;
SetOrientationFn set_orientation = nullptr;

std::atomic<int> configured_width{0};
std::atomic<int> configured_height{0};
std::atomic<double> configured_scale{0};
std::atomic<int> configured_frame_rate{-1};
std::atomic<int> configured_orientation{-1};
std::atomic<int> g_frames{0};
bool g_applied = false;

void Report(const std::string& text) {
    LogInfo("betterendfieldnext.display", text.c_str());
}

std::string ConfigurationLine(const char* key) {
    const char* configuration = std::getenv("BETTER_ENDFIELD_NEXT_DISPLAY_CONFIG");
    if (configuration == nullptr) return {};
    const size_t key_length = std::strlen(key);
    const char* cursor = configuration;
    while (*cursor != '\0') {
        const char* line_end = std::strchr(cursor, '\n');
        const size_t line_length = line_end ? static_cast<size_t>(line_end - cursor)
                                            : std::strlen(cursor);
        if (line_length > key_length && std::strncmp(cursor, key, key_length) == 0 &&
            cursor[key_length] == '=') {
            return std::string(cursor + key_length + 1, line_length - key_length - 1);
        }
        if (line_end == nullptr) break;
        cursor = line_end + 1;
    }
    return {};
}

int ConfigurationInt(const char* key, int fallback) {
    const std::string value = ConfigurationLine(key);
    if (value.empty()) return fallback;
    return static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
}

double ConfigurationDouble(const char* key, double fallback) {
    const std::string value = ConfigurationLine(key);
    if (value.empty()) return fallback;
    return std::strtod(value.c_str(), nullptr);
}

int ConfigurationOrientation() {
    const std::string value = ConfigurationLine("orientation");
    if (value == "portrait") return 1;
    if (value == "landscape") return 3;
    if (value == "reverse") return 4;
    if (value == "auto") return 5;
    return -1;
}

// Replaces the entry with a bare `ret`, so whatever the game writes afterwards
// never reaches the engine. This is the same trick the published unlocker uses
// to stop a game from locking the value back: the value is spent once, then the
// setter stops existing.
void ReplaceEntryWithReturn(void* entry) {
    if (entry == nullptr) return;
    auto address = reinterpret_cast<uintptr_t>(entry);
    auto* words = reinterpret_cast<uint32_t*>(address);
    // A thin wrapper is often a single `b` to the real body; follow it once.
    if ((words[0] & 0xFC000000u) == 0x14000000u) {
        const int32_t offset = static_cast<int32_t>(words[0] << 8) >> 6;
        address += static_cast<uintptr_t>(static_cast<intptr_t>(offset));
    }
    const long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) return;
    void* page_start = reinterpret_cast<void*>(address & ~(static_cast<uintptr_t>(page) - 1));
    if (mprotect(page_start, static_cast<size_t>(page), PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        Report("cannot unprotect the setter page; value will not be pinned");
        return;
    }
    *reinterpret_cast<uint32_t*>(address) = 0xD65F03C0u;  // ret
    __builtin___clear_cache(reinterpret_cast<char*>(page_start),
        reinterpret_cast<char*>(page_start) + page);
}

void ApplyConfigured() {
    const int orientation = configured_orientation.load(std::memory_order_relaxed);
    if (orientation >= 0 && set_orientation != nullptr) {
        set_orientation(orientation);
        char buffer[128];
        std::snprintf(buffer, sizeof(buffer), "orientation %d applied", orientation);
        Report(buffer);
    }

    if (get_system_ext != nullptr) {
        int system_width = 0;
        int system_height = 0;
        get_system_ext(nullptr, &system_width, &system_height);
        int width = configured_width.load(std::memory_order_relaxed);
        int height = configured_height.load(std::memory_order_relaxed);
        const double scale = configured_scale.load(std::memory_order_relaxed);
        if (width <= 0 && scale > 0 && system_width > 0) {
            width = static_cast<int>(system_width * scale);
            height = static_cast<int>(system_height * scale);
        }
        char buffer[192];
        std::snprintf(buffer, sizeof(buffer), "system %dx%d -> target %dx%d", system_width,
            system_height, width, height);
        Report(buffer);
        if (width > 0 && height > 0 && set_resolution != nullptr) {
            int preferred_refresh_rate = 0;
            set_resolution(width, height, 1, &preferred_refresh_rate);
            Report("resolution applied; setter pinned");
            ReplaceEntryWithReturn(reinterpret_cast<void*>(set_resolution));
        }
    } else {
        Report("Display::GetSystemExtImpl unavailable; resolution untouched");
    }

    const int frame_rate = configured_frame_rate.load(std::memory_order_relaxed);
    if (frame_rate >= 0 && set_frame_rate != nullptr) {
        set_frame_rate(frame_rate);
        char buffer[128];
        std::snprintf(buffer, sizeof(buffer), "frame rate %d applied; setter pinned", frame_rate);
        Report(buffer);
        ReplaceEntryWithReturn(reinterpret_cast<void*>(set_frame_rate));
    }
}

void OnAndroidDisplayFrame(bool suspend) {
    if (suspend) return;
    const int frame = g_frames.fetch_add(1, std::memory_order_relaxed) + 1;
    // Late enough that the engine has a surface, early enough that the game has
    // not sized itself against the untouched screen yet.
    if (!g_applied && frame >= 3) {
        g_applied = true;
        ApplyConfigured();
    }
}

}  // namespace

ModuleResult DisplayModule::Start(Il2CppRuntime& runtime) {
    configured_width.store(ConfigurationInt("resolution_width", 0), std::memory_order_relaxed);
    configured_height.store(ConfigurationInt("resolution_height", 0), std::memory_order_relaxed);
    configured_scale.store(ConfigurationDouble("resolution_scale", 0), std::memory_order_relaxed);
    configured_frame_rate.store(ConfigurationInt("frame_rate", -1), std::memory_order_relaxed);
    configured_orientation.store(ConfigurationOrientation(), std::memory_order_relaxed);

    set_resolution = reinterpret_cast<SetResolutionFn>(
        runtime.ResolveIcall("UnityEngine.Screen::SetResolution"));
    if (set_resolution == nullptr) {
        set_resolution = reinterpret_cast<SetResolutionFn>(
            runtime.ResolveIcall("UnityEngine.Screen::SetResolution_Injected"));
    }
    get_system_ext = reinterpret_cast<GetSystemExtFn>(
        runtime.ResolveIcall("UnityEngine.Display::GetSystemExtImpl"));
    set_frame_rate = reinterpret_cast<SetFrameRateFn>(
        runtime.ResolveIcall("UnityEngine.Application::set_targetFrameRate"));
    for (const char* name : {"UnityEngine.Screen::set_orientation",
             "UnityEngine.Screen::RequestOrientation",
             "UnityEngine.Screen::SetRequestedOrientation",
             "UnityEngine.Screen::set_requestedOrientation"}) {
        set_orientation = reinterpret_cast<SetOrientationFn>(runtime.ResolveIcall(name));
        if (set_orientation != nullptr) {
            LogInfo("betterendfieldnext.display", name);
            break;
        }
    }

    char summary[256];
    std::snprintf(summary, sizeof(summary),
        "icalls: setResolution=%d systemExt=%d setFrameRate=%d setOrientation=%d; "
        "configured %dx%d scale=%0.3f fps=%d orientation=%d",
        set_resolution != nullptr ? 1 : 0, get_system_ext != nullptr ? 1 : 0,
        set_frame_rate != nullptr ? 1 : 0, set_orientation != nullptr ? 1 : 0,
        configured_width.load(std::memory_order_relaxed),
        configured_height.load(std::memory_order_relaxed),
        configured_scale.load(std::memory_order_relaxed),
        configured_frame_rate.load(std::memory_order_relaxed),
        configured_orientation.load(std::memory_order_relaxed));
    Report(summary);

    if (set_resolution == nullptr && set_frame_rate == nullptr && set_orientation == nullptr) {
        return {false, "no engine display icall resolved"};
    }
    SetAndroidFrameClient(FrameClient::Display, &OnAndroidDisplayFrame);
    return {true, summary};
}

}  // namespace betterendfieldnext
