#include "display_module.h"
#include "display_policy.h"

#include "android_frame.h"
#include "core/log.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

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

using Getter = int (*)();
Getter get_width = nullptr, get_height = nullptr, get_frame_rate = nullptr, get_orientation = nullptr;
display::Request request;
display::Setting<display::Resolution> output;
display::Setting<int> rate, rotation;
int internal_height = 0;
int startup_frames = 0;
int scale_retries = 0;
bool verify_output = false;
auto next_check = std::chrono::steady_clock::time_point{};
Il2CppRuntime* g_runtime = nullptr;

void Report(const std::string& text) {
    BE_ANDROID_LOG(Info, "betterendfieldnext.display", text.c_str());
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
    void* object = nullptr;
    SettingValue original;
    bool original_overridden = false;
    SettingValue applied;
};

struct RenderTargetCoordinator {
    std::map<std::string, OwnedSetting> owned;
    std::string last_status;
    bool table_logged = false;
    bool diag_logged = false;
    bool unsupported_table = false;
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
    BE_ANDROID_LOG(Info, "betterendfieldnext.display", status.c_str());
}

void UpdateRenderTargets() {
    Il2CppRuntime* runtime = g_runtime;
    if (runtime == nullptr) return;
    const int target_height = internal_height;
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
            BE_ANDROID_LOG(Error, "betterendfieldnext.display", detail.c_str());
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
            BE_ANDROID_LOG(Error, "betterendfieldnext.display", detail.c_str());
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
    g_render_coordinator.unsupported_table = count > 128;
    if (count > 128) {
        ReportRenderStatus("internal render targets: unsupported parameter count " + std::to_string(count));
        return;
    }
    if (count <= 0) {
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
    if (entries.empty() || !entry_problem.empty()) {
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
        BE_ANDROID_LOG(Info, "betterendfieldnext.display", message.c_str());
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
        bool release = false;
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
            return;
        }
        OwnedSetting record;
        if (have_owned) record = owned_it->second;
        if (have_owned && (record.object != entry.object || !SameSetting(record.applied, current) || !overridden)) {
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
                change.acquired.object = entry.object;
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
            change.release = true;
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
    const auto matches = [&](size_t index, bool original) {
        const auto& change = changes[index];
        SettingValue actual;
        bool overridden = false;
        return ReadSetting(*runtime, change.entry->object, change.entry->kind, actual) &&
            ReadOverridden(*runtime, change.entry->object, overridden) &&
            overridden == (original ? change.before_overridden : !change.cancel) &&
            SameSetting(actual, original ? change.before : change.target);
    };
    const auto result = display::ApplyBatch(changes.size(), [&](size_t i) {
        const auto& change = changes[i];
        return change.cancel ? CancelOverride(*runtime, change.entry->object)
                             : WriteOverride(*runtime, change.entry->object, change.target);
    }, [&](size_t i) { return MarkDirty(*runtime, changes[i].entry->object); },
    [&] { return RefreshDirty(*runtime, hub); }, matches, [&](size_t i) {
        const auto& change = changes[i];
        // Value and override flag can become visible on separate frames.
        // A different value or an unrequested flag change belongs to the game.
        SettingValue actual;
        bool overridden = false;
        if (!ReadSetting(*runtime, change.entry->object, change.entry->kind, actual) ||
                !ReadOverridden(*runtime, change.entry->object, overridden) ||
                (!SameSetting(actual, change.before) && !SameSetting(actual, change.target)) ||
                (change.before_overridden == !change.cancel && overridden != change.before_overridden)) return false;
        return change.before_overridden ? WriteOverride(*runtime, change.entry->object, change.before)
                                        : CancelOverride(*runtime, change.entry->object);
    });
    if (result.failure) {
        if (!result.restored) {
            for (size_t i = 0; i < changes.size(); ++i) {
                if (!changes[i].release && matches(i, false))
                    g_render_coordinator.owned[changes[i].entry->name] = changes[i].acquired;
            }
        }
        ReportRenderStatus(std::string("internal render targets: failed at ") + result.failure +
            (result.restored ? "; rollback verified" : "; rollback incomplete"));
        return;
    }
    const size_t applied = changes.size();
    for (size_t i = 0; i < applied; ++i) {
        const Change& change = changes[i];
        if (change.release) g_render_coordinator.owned.erase(change.entry->name);
        else g_render_coordinator.owned[change.entry->name] = change.acquired;
    }
    std::string applied_summary = "internal render targets applied:";
    for (size_t i = 0; i < applied; ++i) {
        const Change& change = changes[i];
        applied_summary += " " + change.entry->name +
            (change.release ? "=released" : "=" + FormatSetting(change.target));
    }
    BE_ANDROID_LOG(Info, "betterendfieldnext.display", applied_summary.c_str());
    std::string summary = g_render_coordinator.owned.empty()
        ? "internal render targets: restored"
        : "internal render targets active:";
    for (const auto& [name, record] : g_render_coordinator.owned) {
        summary += " " + name + "=" + FormatSetting(record.applied);
    }
    ReportRenderStatus(summary);
}

display::Resolution ReadOutput() {
    return get_width && get_height ? display::Resolution{get_width(), get_height()} : display::Resolution{};
}

void SetOutput(display::Resolution size) {
    int preferred_refresh_rate = 0;
    set_resolution(size.width, size.height, 1, &preferred_refresh_rate);
}

void ApplyResolution() {
    auto target = request.Resolve([] {
        display::Resolution value;
        if (get_system_ext) get_system_ext(nullptr, &value.width, &value.height);
        return value;
    });
    if (!target.Valid()) {
        if (scale_retries > 0 && --scale_retries == 0)
            Report("resolution scale unavailable: no usable system dimensions");
        return;
    }
    scale_retries = 0;
    internal_height = target.height;
    if (!set_resolution) {
        Report("output resolution unavailable; requested internal height only");
        return;
    }
    const auto current = ReadOutput();
    output.Apply(current, target, current.Valid(), SetOutput);
    output.requested = target;
    verify_output = true;
}

void ApplyConfigured() {
    if (request.orientation >= 0 && set_orientation) {
        const int current = get_orientation ? get_orientation() : -1;
        rotation.Apply(current, request.orientation, current > 0, set_orientation);
        Report(!get_orientation ? "orientation requested" :
            get_orientation() == request.orientation ? "orientation verified" : "orientation pending");
    }
    if (request.frame_rate >= 0 && set_frame_rate) {
        rate.Apply(get_frame_rate ? get_frame_rate() : -1, request.frame_rate, get_frame_rate != nullptr, set_frame_rate);
        Report(!get_frame_rate ? "frame rate requested" :
            get_frame_rate() == request.frame_rate ? "frame rate verified" : "frame rate pending");
    }
    if (request.pixels.Valid() || request.Scaled()) {
        scale_retries = request.Scaled() && get_system_ext ? 120 : 0;
        ApplyResolution();
    }
}

void OnAndroidDisplayFrame(bool suspend) {
    if (suspend) {
        if (startup_frames >= 3) {
            internal_height = 0;
            if (!g_render_coordinator.owned.empty()) UpdateRenderTargets();
            if (output.owns) output.Restore(ReadOutput(), SetOutput);
            if (rate.owns) rate.Restore(get_frame_rate(), set_frame_rate);
            if (rotation.owns) rotation.Restore(get_orientation(), set_orientation);
        }
        startup_frames = 0;
        verify_output = false;
        scale_retries = 0;
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (startup_frames < 3) {
        if (++startup_frames < 3) return;
        ApplyConfigured();
        next_check = now + std::chrono::milliseconds(250);
        if (internal_height > 0) UpdateRenderTargets();
        return;
    }
    if (now < next_check) return;
    if (verify_output) {
        const auto actual = ReadOutput();
        Report(!actual.Valid() ? "output resolution requested" :
            actual == output.requested ? "output resolution verified" : "output resolution differs from request");
        verify_output = false;
    }
    if (scale_retries > 0) ApplyResolution();
    if (internal_height > 0 || !g_render_coordinator.owned.empty()) UpdateRenderTargets();
    next_check = now + std::chrono::milliseconds(g_render_coordinator.unsupported_table ? 5000 : 250);
}

}  // namespace

ModuleResult DisplayModule::Start(Il2CppRuntime& runtime) {
    request.pixels = {ConfigurationInt("resolution_width", 0), ConfigurationInt("resolution_height", 0)};
    request.scale = ConfigurationDouble("resolution_scale", 0);
    request.frame_rate = ConfigurationInt("frame_rate", -1);
    request.orientation = ConfigurationOrientation();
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
            BE_ANDROID_LOG(Debug, "betterendfieldnext.display", name);
            break;
        }
    }

    get_width = reinterpret_cast<Getter>(runtime.ResolveIcall("UnityEngine.Screen::get_width"));
    get_height = reinterpret_cast<Getter>(runtime.ResolveIcall("UnityEngine.Screen::get_height"));
    get_frame_rate = reinterpret_cast<Getter>(runtime.ResolveIcall("UnityEngine.Application::get_targetFrameRate"));
    get_orientation = reinterpret_cast<Getter>(runtime.ResolveIcall("UnityEngine.Screen::get_orientation"));

    const bool dimensions = request.pixels.Valid() || (request.Scaled() && get_system_ext);
    const bool fps = request.frame_rate >= 0 && set_frame_rate;
    const bool orientation = request.orientation >= 0 && set_orientation;
    const bool probe = ConfigurationInt("probe", 0) == 1;
    if (request.Scaled() && !get_system_ext) Report("resolution scale requires system dimensions");
    if (request.frame_rate >= 0 && !fps) Report("frame rate API unavailable");
    if (request.orientation >= 0 && !orientation) Report("orientation API unavailable");
    if (!dimensions && !fps && !orientation && !probe)
        return {false, "none of the requested display controls are available"};

    char summary[256];
    std::snprintf(summary, sizeof(summary), "available: output=%d internal-height=%d fps=%d orientation=%d; "
        "configured %dx%d scale=%0.3f fps=%d orientation=%d",
        dimensions && set_resolution, dimensions, fps, orientation,
        request.pixels.width, request.pixels.height, request.scale, request.frame_rate, request.orientation);
    SetAndroidFrameClient(FrameClient::Display, &OnAndroidDisplayFrame);
    return {true, summary};
}

}  // namespace betterendfieldnext
