#include "display_module.h"

#include "android_frame.h"
#include "core/log.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>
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
std::atomic<int> configured_internal_height{0};
std::atomic<int> g_frames{0};
bool g_applied = false;
Il2CppRuntime* g_runtime = nullptr;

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

// ---------------------------------------------------------------------------
// Internal render resolution
//
// Screen.SetResolution only changes the final display surface. The game sizes
// its scene targets through HGRenderPipelineSettingHub's RenderTargetSettings:
// BackBufferResolutionHeight and TAAUResolveResolutionHeight follow the output
// resolution configured on the display page, and RenderingScale is pinned to
// 1.0 so the scene renders at the full target height instead of the game's
// reduced default. Width is derived from the target aspect by the engine; the
// parameter table exposes no width entry. Overrides are registered by parameter
// name on the game's own hub, refreshed, read back, rolled back on mismatch and
// re-applied whenever the game drops them (port of BetterMacField's managed
// coordination).
// ---------------------------------------------------------------------------
constexpr const char* kRenderAssembly = "HG.RenderPipelines.Runtime.dll";
constexpr const char* kRenderNamespace = "HG.Rendering.Runtime";
constexpr const char* kRenderHubClass = "HGRenderPipelineSettingHub";
constexpr const char* kRenderFeature = "RenderTargetSettings";

enum class SettingKind { Unknown, Int, Float, Bool };

struct SettingValue {
    SettingKind kind = SettingKind::Unknown;
    int32_t integer = 0;
    float number = 0.f;
    bool boolean = false;
};

struct Invocation {
    void* value = nullptr;
    bool ok = false;
};

struct ParamEntry {
    std::string name;
    void* object = nullptr;
    SettingKind kind = SettingKind::Unknown;
};

struct OwnedSetting {
    SettingValue original;
    bool original_overridden = false;
    SettingValue applied;
};

struct RenderTargetCoordinator {
    std::map<std::string, OwnedSetting> owned;
    std::string last_status;
    bool table_logged = false;
    bool diag_logged = false;
};

RenderTargetCoordinator g_render_coordinator;

bool SameSetting(const SettingValue& a, const SettingValue& b) {
    if (a.kind != b.kind) return false;
    switch (a.kind) {
        case SettingKind::Int: return a.integer == b.integer;
        case SettingKind::Float:
            return std::fabs(a.number - b.number) <=
                1e-4f * std::fmax(1.f, std::fmax(std::fabs(a.number), std::fabs(b.number)));
        case SettingKind::Bool: return a.boolean == b.boolean;
        default: return false;
    }
}

std::string FormatSetting(const SettingValue& value) {
    char buffer[64]{};
    switch (value.kind) {
        case SettingKind::Int:
            std::snprintf(buffer, sizeof buffer, "%d", value.integer);
            break;
        case SettingKind::Float:
            std::snprintf(buffer, sizeof buffer, "%.6g", static_cast<double>(value.number));
            break;
        case SettingKind::Bool:
            std::snprintf(buffer, sizeof buffer, "%s", value.boolean ? "1" : "0");
            break;
        default:
            return {};
    }
    return buffer;
}

SettingKind KindOfSetting(const std::string& name) {
    if (name == "BackBufferResolutionHeight" || name == "TAAUResolveResolutionHeight") {
        return SettingKind::Int;
    }
    if (name == "RenderingScale") return SettingKind::Float;
    if (name == "TransientGBuffer") return SettingKind::Bool;
    return SettingKind::Unknown;
}

Invocation CallMethod(Il2CppRuntime& runtime, void* object, const char* method,
        const char* parameters, const char* result, int count, void** arguments) {
    if (object == nullptr) return {};
    const ResolvedMethod resolved = runtime.ResolveMethodOnObject(
        object, method, parameters, result, count);
    if (resolved.info == nullptr) return {};
    void* exception = nullptr;
    void* value = runtime.Invoke(resolved.info, object, arguments, &exception);
    return {value, exception == nullptr};
}

bool ReadSetting(Il2CppRuntime& runtime, void* parameter, SettingKind kind, SettingValue& out) {
    const Invocation value = CallMethod(runtime, parameter, "get_paramValue", "", "", 0, nullptr);
    if (!value.ok || value.value == nullptr) return false;
    void* data = runtime.Unbox(value.value);
    if (data == nullptr) return false;
    out = {};
    out.kind = kind;
    switch (kind) {
        case SettingKind::Int: std::memcpy(&out.integer, data, sizeof out.integer); return true;
        case SettingKind::Float: std::memcpy(&out.number, data, sizeof out.number); return true;
        case SettingKind::Bool: out.boolean = *static_cast<bool*>(data); return true;
        default: return false;
    }
}

bool ReadOverridden(Il2CppRuntime& runtime, void* parameter, bool& out) {
    const Invocation value = CallMethod(runtime, parameter, "get_overrided", "", "System.Boolean", 0, nullptr);
    if (!value.ok || value.value == nullptr) return false;
    void* data = runtime.Unbox(value.value);
    if (data == nullptr) return false;
    out = *static_cast<bool*>(data);
    return true;
}

bool WriteOverride(Il2CppRuntime& runtime, void* parameter, const SettingValue& value) {
    const std::string text = FormatSetting(value);
    if (text.empty()) return false;
    void* string = runtime.NewString(text.c_str());
    if (string == nullptr) return false;
    void* arguments[] = {string};
    return CallMethod(runtime, parameter, "OverrideWithString", "System.String", "", 1, arguments).ok;
}

bool CancelOverride(Il2CppRuntime& runtime, void* parameter) {
    if (CallMethod(runtime, parameter, "CancelOverride", "", "", 0, nullptr).ok) return true;
    return CallMethod(runtime, parameter, "Reset", "", "", 0, nullptr).ok;
}

bool MarkDirty(Il2CppRuntime& runtime, void* parameter) {
    return CallMethod(runtime, parameter, "MarkFeatureDirty", "", "", 0, nullptr).ok;
}

bool RefreshDirty(Il2CppRuntime& runtime, void* hub) {
    return CallMethod(runtime, hub, "RefreshDirtySettings", "", "", 0, nullptr).ok;
}

void ReportRenderStatus(const std::string& status) {
    if (status == g_render_coordinator.last_status) return;
    g_render_coordinator.last_status = status;
    LogInfo("betterendfieldnext.display", status.c_str());
}

void UpdateRenderTargets() {
    Il2CppRuntime* runtime = g_runtime;
    if (runtime == nullptr) return;
    const int target_height = configured_internal_height.load(std::memory_order_relaxed);
    const bool wants_height = target_height > 0;
    if (!wants_height && g_render_coordinator.owned.empty()) {
        ReportRenderStatus("internal render targets: not requested");
        return;
    }
    if (!runtime->HasAssembly(kRenderAssembly)) {
        ReportRenderStatus(std::string("internal render targets: waiting for ") + kRenderAssembly);
        return;
    }
    const ResolvedClass hub_class =
        runtime->ResolveClass(kRenderAssembly, kRenderNamespace, kRenderHubClass);
    if (hub_class.info == nullptr) {
        if (!g_render_coordinator.diag_logged) {
            g_render_coordinator.diag_logged = true;
            const std::string detail =
                runtime->DescribeMethod(kRenderAssembly, kRenderNamespace, kRenderHubClass, "get_instance");
            LogError("betterendfieldnext.display", detail.c_str());
        }
        ReportRenderStatus(std::string("internal render targets: ") + kRenderHubClass + " unavailable");
        return;
    }
    const ResolvedMethod get_instance = runtime->ResolveMethodExact(
        kRenderAssembly, kRenderNamespace, kRenderHubClass, "get_instance", "", "", 0);
    if (get_instance.info == nullptr) {
        if (!g_render_coordinator.diag_logged) {
            g_render_coordinator.diag_logged = true;
            const std::string detail =
                runtime->DescribeMethod(kRenderAssembly, kRenderNamespace, kRenderHubClass, "get_instance");
            LogError("betterendfieldnext.display", detail.c_str());
        }
        ReportRenderStatus("internal render targets: hub get_instance unavailable");
        return;
    }
    void* exception = nullptr;
    void* hub = runtime->Invoke(get_instance.info, nullptr, nullptr, &exception);
    if (exception != nullptr || hub == nullptr) {
        ReportRenderStatus("internal render targets: hub instance unavailable");
        return;
    }
    const Invocation impl = CallMethod(*runtime, hub, "get_settingImpl", "", "", 0, nullptr);
    if (!impl.ok || impl.value == nullptr) {
        ReportRenderStatus("internal render targets: settingImpl unavailable");
        return;
    }
    const Invocation table = CallMethod(*runtime, impl.value, "get_registeredParameters", "", "", 0, nullptr);
    if (!table.ok || table.value == nullptr) {
        ReportRenderStatus("internal render targets: registeredParameters unavailable");
        return;
    }
    void* feature_text = runtime->NewString(kRenderFeature);
    if (feature_text == nullptr) return;
    void* feature_args[] = {feature_text};
    const Invocation list_result = CallMethod(
        *runtime, table.value, "get_Item", "System.String", "", 1, feature_args);
    if (!list_result.ok || list_result.value == nullptr) {
        ReportRenderStatus(std::string("internal render targets: waiting for ") + kRenderFeature + " parameters");
        return;
    }
    void* list = list_result.value;
    int32_t count = 0;
    const Invocation count_result = CallMethod(*runtime, list, "get_Count", "", "System.Int32", 0, nullptr);
    if (count_result.ok && count_result.value != nullptr) {
        if (void* data = runtime->Unbox(count_result.value)) std::memcpy(&count, data, sizeof count);
    }
    if (count <= 0 || count > 128) {
        ReportRenderStatus("internal render targets: waiting for RenderTargetSettings parameters");
        return;
    }
    std::vector<ParamEntry> entries;
    entries.reserve(static_cast<size_t>(count));
    std::string entry_problem;
    for (int32_t index = 0; index < count; ++index) {
        void* index_args[] = {&index};
        const Invocation item = CallMethod(*runtime, list, "get_Item", "System.Int32", "", 1, index_args);
        if (!item.ok || item.value == nullptr) {
            entry_problem = "get_Item(Int32) on " + runtime->ClassNameOfObject(list);
            break;
        }
        const Invocation name_result = CallMethod(
            *runtime, item.value, "get_paramName", "", "System.String", 0, nullptr);
        if (!name_result.ok || name_result.value == nullptr) {
            entry_problem = "get_paramName on " + runtime->ClassNameOfObject(item.value);
            continue;
        }
        ParamEntry entry;
        entry.name = runtime->CopyString(name_result.value);
        if (entry.name.empty()) continue;
        entry.object = item.value;
        entry.kind = KindOfSetting(entry.name);
        entries.push_back(entry);
    }
    if (entries.empty()) {
        ReportRenderStatus("internal render targets: parameter enumeration failed (count=" +
            std::to_string(count) + (entry_problem.empty() ? std::string() : ", " + entry_problem) + ")");
        return;
    }
    if (!g_render_coordinator.table_logged) {
        g_render_coordinator.table_logged = true;
        std::string message = "RenderTargetSettings registered:";
        for (const auto& entry : entries) {
            if (entry.kind == SettingKind::Unknown) {
                message += " " + entry.name + "=<unsupported>";
                continue;
            }
            SettingValue value;
            bool overridden = false;
            if (ReadSetting(*runtime, entry.object, entry.kind, value) &&
                ReadOverridden(*runtime, entry.object, overridden)) {
                message += " " + entry.name + "=" + FormatSetting(value) + (overridden ? "(ov)" : "");
            } else {
                message += " " + entry.name + "=?";
            }
        }
        LogInfo("betterendfieldnext.display", message.c_str());
    }
    std::map<std::string, SettingValue> desired;
    if (wants_height) {
        SettingValue height;
        height.kind = SettingKind::Int;
        height.integer = target_height;
        desired["BackBufferResolutionHeight"] = height;
        desired["TAAUResolveResolutionHeight"] = height;
        SettingValue scale;
        scale.kind = SettingKind::Float;
        scale.number = 1.0f;
        desired["RenderingScale"] = scale;
    }
    struct Change {
        ParamEntry* entry = nullptr;
        bool cancel = false;
        SettingValue before;
        bool before_overridden = false;
        SettingValue target;
        OwnedSetting acquired;
    };
    std::vector<Change> changes;
    for (auto& entry : entries) {
        if (entry.kind == SettingKind::Unknown) continue;
        const auto desired_it = desired.find(entry.name);
        auto owned_it = g_render_coordinator.owned.find(entry.name);
        const bool is_desired = desired_it != desired.end();
        bool have_owned = owned_it != g_render_coordinator.owned.end();
        if (!is_desired && !have_owned) continue;
        SettingValue current;
        bool overridden = false;
        if (!ReadSetting(*runtime, entry.object, entry.kind, current) ||
            !ReadOverridden(*runtime, entry.object, overridden)) {
            ReportRenderStatus("internal render targets: waiting for readable " + entry.name);
            continue;
        }
        OwnedSetting record;
        if (have_owned) record = owned_it->second;
        if (have_owned && (!SameSetting(record.applied, current) || !overridden)) {
            // The parameter was re-registered or replaced by the game. Forget
            // the stale record and acquire the new current value if still wanted.
            g_render_coordinator.owned.erase(owned_it);
            have_owned = false;
        }
        if (is_desired) {
            const SettingValue want = desired_it->second;
            if (overridden && SameSetting(current, want)) continue;
            Change change;
            change.entry = &entry;
            change.before = current;
            change.before_overridden = overridden;
            change.target = want;
            if (have_owned) {
                change.acquired = record;
            } else {
                change.acquired.original = current;
                change.acquired.original_overridden = overridden;
            }
            change.acquired.applied = want;
            changes.push_back(change);
        } else {
            if (!have_owned) continue;
            Change change;
            change.entry = &entry;
            change.before = current;
            change.before_overridden = overridden;
            change.target = record.original;
            change.cancel = !record.original_overridden;
            change.acquired = record;
            changes.push_back(change);
        }
    }
    if (changes.empty()) {
        if (!g_render_coordinator.owned.empty()) {
            std::string summary = "internal render targets active:";
            for (const auto& [name, record] : g_render_coordinator.owned) {
                summary += " " + name + "=" + FormatSetting(record.applied);
            }
            ReportRenderStatus(summary);
        } else if (wants_height) {
            ReportRenderStatus("internal render targets: waiting for parameters");
        } else {
            ReportRenderStatus("internal render targets: not requested");
        }
        return;
    }
    size_t applied = 0;
    bool failed = false;
    for (auto& change : changes) {
        bool written = change.cancel
            ? CancelOverride(*runtime, change.entry->object)
            : WriteOverride(*runtime, change.entry->object, change.target);
        if (written) written = MarkDirty(*runtime, change.entry->object);
        if (!written) {
            failed = true;
            break;
        }
        ++applied;
    }
    if (!failed) {
        if (!RefreshDirty(*runtime, hub)) failed = true;
    }
    std::string mismatch;
    if (!failed) {
        for (size_t i = 0; i < applied; ++i) {
            const Change& change = changes[i];
            SettingValue after;
            bool overridden = false;
            if (!ReadSetting(*runtime, change.entry->object, change.entry->kind, after) ||
                !ReadOverridden(*runtime, change.entry->object, overridden)) {
                mismatch = change.entry->name + " unreadable";
                break;
            }
            if (change.cancel) {
                if (overridden) {
                    mismatch = change.entry->name + " still overridden";
                    break;
                }
            } else if (!overridden || !SameSetting(after, change.target)) {
                mismatch = change.entry->name + " readback=" + FormatSetting(after) +
                    (overridden ? "(ov)" : "") + " wanted=" + FormatSetting(change.target);
                break;
            }
        }
    }
    if (failed || !mismatch.empty()) {
        for (size_t i = 0; i < applied; ++i) {
            const Change& change = changes[i];
            const bool restored = change.before_overridden
                ? WriteOverride(*runtime, change.entry->object, change.before)
                : CancelOverride(*runtime, change.entry->object);
            if (restored) MarkDirty(*runtime, change.entry->object);
        }
        if (applied > 0) RefreshDirty(*runtime, hub);
        ReportRenderStatus("internal render targets: apply failed" +
            (mismatch.empty() ? std::string() : " (" + mismatch + ")"));
        return;
    }
    for (size_t i = 0; i < applied; ++i) {
        const Change& change = changes[i];
        if (change.cancel) g_render_coordinator.owned.erase(change.entry->name);
        else g_render_coordinator.owned[change.entry->name] = change.acquired;
    }
    std::string applied_summary = "internal render targets applied:";
    for (size_t i = 0; i < applied; ++i) {
        const Change& change = changes[i];
        applied_summary += " " + change.entry->name +
            (change.cancel ? "=released" : "=" + FormatSetting(change.target));
    }
    LogInfo("betterendfieldnext.display", applied_summary.c_str());
    std::string summary = g_render_coordinator.owned.empty()
        ? "internal render targets: restored"
        : "internal render targets active:";
    for (const auto& [name, record] : g_render_coordinator.owned) {
        summary += " " + name + "=" + FormatSetting(record.applied);
    }
    ReportRenderStatus(summary);
}

void ApplyConfigured() {
    const int orientation = configured_orientation.load(std::memory_order_relaxed);
    if (orientation >= 0 && set_orientation != nullptr) {
        set_orientation(orientation);
        char buffer[128];
        std::snprintf(buffer, sizeof(buffer), "orientation %d applied", orientation);
        Report(buffer);
    }

    const int explicit_width = configured_width.load(std::memory_order_relaxed);
    const int explicit_height = configured_height.load(std::memory_order_relaxed);
    if (explicit_width > 0 && explicit_height > 0) {
        configured_internal_height.store(explicit_height, std::memory_order_relaxed);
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
        if (width > 0 && height > 0) {
            configured_internal_height.store(height, std::memory_order_relaxed);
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
    if (g_applied && g_runtime != nullptr) {
        static auto next = std::chrono::steady_clock::time_point{};
        const auto now = std::chrono::steady_clock::now();
        if (next.time_since_epoch().count() == 0 || now >= next) {
            next = now + std::chrono::milliseconds(250);
            UpdateRenderTargets();
        }
    }
}

}  // namespace

ModuleResult DisplayModule::Start(Il2CppRuntime& runtime) {
    configured_width.store(ConfigurationInt("resolution_width", 0), std::memory_order_relaxed);
    configured_height.store(ConfigurationInt("resolution_height", 0), std::memory_order_relaxed);
    configured_scale.store(ConfigurationDouble("resolution_scale", 0), std::memory_order_relaxed);
    configured_frame_rate.store(ConfigurationInt("frame_rate", -1), std::memory_order_relaxed);
    configured_orientation.store(ConfigurationOrientation(), std::memory_order_relaxed);
    g_runtime = &runtime;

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
