#include "BetterEndfieldNext/ModuleApi.h"
#include "BetterEndfieldNext/Logging.h"
#define BE_LOG(level, ...) BE_MODULE_LOG(g_host, kModuleId, level, __VA_ARGS__)
#define BE_LOG_ENABLED(level) ::BetterEndfieldNext::Logging::Enabled(g_host, kModuleId, BE_Log_##level)

#include "touch_input.h"
#if !defined(__ANDROID__)
#include "touch_pointer_policy.h"
#endif
#include "../../shared/input/discrete_hotkey.h"
#include "../../shared/config_bool.h"

#include <Windows.h>
#if defined(__ANDROID__)
#include "android_frame.h"
#include "android_pc_mouse.h"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace BetterEndfieldNext::UiModule {
namespace {

constexpr char kModuleId[] = "betterendfieldnext.ui";

enum class ModuleState : uint8_t {
    Created,
    Resolving,
    Ready,
    Active,
    Disabled,
    ContractMismatch,
    Failed,
    Stopped,
};

struct UiConfiguration {
    bool enabled = false;
    bool mobile_ui_enabled = false;
    bool mouse_to_touch_enabled = true;
    bool pc_ui_enabled = false;
    bool mouse_sampling = false;
    bool hide_uid_enabled = false;
    bool hide_hud_enabled = false;
    int hide_hud_hotkey = '0';
    // Reporting the client as Android/cloud is not needed for the touch layout
    // and is visible to account validation, so it is opt-in and separate.
    bool platform_spoof_enabled = false;
};

struct MethodContract {
    const char* key;
    BE_MethodDescriptorV1 descriptor;
    bool required;
    void* pointer = nullptr;
    const void* method_info = nullptr;
    bool resolved = false;
};

const BE_HostApiV2* g_host = nullptr;
std::atomic<ModuleState> g_state{ModuleState::Created};
UiConfiguration g_configuration;
std::mutex g_configuration_mutex;
std::atomic_bool g_mobile_ui_enabled{false};
std::atomic_bool g_mouse_sampling{false};
std::atomic_bool g_pc_ui_enabled{false};
#if defined(__ANDROID__)
std::atomic_bool g_android_pc_absolute_hook_ready{false};
#endif
int32_t g_keyboard_input_type = -1;
std::atomic_bool g_hide_uid_enabled{false};
std::atomic_bool g_hide_hud_enabled{false};
std::atomic_int g_hide_hud_hotkey{'0'};
std::atomic_bool g_platform_spoof_enabled{false};

// Touch styling only needs the input type; platform identity is a separate,
// account-visible claim.
inline bool PlatformSpoofActive() {
    return g_platform_spoof_enabled.load(std::memory_order_relaxed);
}

using GetBoolFn = bool(__fastcall*)(void* method);
using GetInt32Fn = int32_t(__fastcall*)(void* method);
using ChangeInputTypeFn = void(__fastcall*)(int32_t type, void* method);
using AwakeFn = void(__fastcall*)(void* instance, void* method);
using GetObjectFn = void*(__fastcall*)(void* instance, void* method);
using SetActiveFn = void(__fastcall*)(void* instance, bool active, void* method);

GetBoolFn g_original_get_is_mobile = nullptr;
GetBoolFn g_original_get_is_mobile_user = nullptr;
GetBoolFn g_original_get_is_android = nullptr;
GetBoolFn g_original_get_is_android_user = nullptr;
GetBoolFn g_original_get_supports_touch = nullptr;
GetBoolFn g_original_get_using_touch = nullptr;
GetBoolFn g_original_get_using_keyboard = nullptr;
GetBoolFn g_original_get_using_controller = nullptr;
GetInt32Fn g_original_get_input_type = nullptr;
GetBoolFn g_original_get_is_pc = nullptr;
GetBoolFn g_original_get_is_pc_user = nullptr;
GetBoolFn g_original_get_is_pc_or_console = nullptr;
GetBoolFn g_original_get_is_pc_or_console_user = nullptr;
GetBoolFn g_original_get_is_console = nullptr;
GetBoolFn g_original_get_is_console_user = nullptr;
GetInt32Fn g_original_get_platform = nullptr;
GetInt32Fn g_original_get_user_platform = nullptr;
ChangeInputTypeFn g_original_change_input_type = nullptr;

GetBoolFn g_original_app_get_is_mobile_platform = nullptr;
GetInt32Fn g_original_app_get_platform = nullptr;
GetBoolFn g_original_app_get_is_cloud_game = nullptr;

GetBoolFn g_original_cloud_util_is_cloud_game = nullptr;
GetBoolFn g_original_cloud_game_get_enabled = nullptr;
GetBoolFn g_original_cloud_game_get_is_mobile_platform = nullptr;
GetBoolFn g_original_cloud_game_get_is_pc_platform = nullptr;

AwakeFn g_original_ui_style_awake = nullptr;
AwakeFn g_original_ui_style_update = nullptr;
AwakeFn g_original_event_system_update = nullptr;
GetObjectFn g_object_get_name = nullptr;
SetActiveFn g_original_game_object_set_active = nullptr;

// MethodInfo for Beyond.DeviceInfo.ChangeInputType, used to push an input-type
// switch through runtime_invoke from the game's own thread.
const void* g_change_input_type_method = nullptr;
const void* g_object_get_name_method = nullptr;
const void* g_camera_utils_get_manager_method = nullptr;
const void* g_camera_manager_add_ui_mask_method = nullptr;
const void* g_camera_manager_remove_ui_mask_method = nullptr;
const void* g_game_object_find_method = nullptr;
const void* g_game_object_set_active_method = nullptr;
const void* g_game_object_get_components_method = nullptr;
const void* g_array_get_length_method = nullptr;
const void* g_array_get_value_method = nullptr;
const void* g_behaviour_get_enabled_method = nullptr;
const void* g_behaviour_set_enabled_method = nullptr;
BE_ResolvedClassV1 g_canvas_class{};
BE_ResolvedClassV1 g_graphic_class{};
// Static backing field behind DeviceInfo.inputType, read to recover the input
// type the game chose for itself before the module overrode it.
const void* g_input_type_field = nullptr;

// Bumped by every configuration push; the main-thread pump replays the switch
// whenever it falls behind, so a hot toggle reaches already-live UI.
std::atomic_uint32_t g_desired_generation{0};
std::atomic_uint32_t g_applied_generation{0};
std::atomic_int32_t g_restore_input_type{-1};
std::atomic_uint64_t g_next_input_type_check_tick{0};
std::atomic_uint32_t g_uid_desired_generation{0};
std::atomic_uint32_t g_uid_applied_generation{0};
std::atomic_uint64_t g_next_uid_scan_tick{0};
std::atomic_uint64_t g_next_hud_scan_tick{0};

struct HiddenHudCanvas {
    void* object = nullptr;
    uint32_t root_handle = 0;
};

std::mutex g_hidden_hud_mutex;
std::vector<HiddenHudCanvas> g_hidden_hud_canvases;
bool g_hud_hidden = false;
#if defined(__ANDROID__)
bool g_hud_hotkey_was_down = false;
#else
Input::HotkeyLatch g_hud_key;
#endif
bool g_hud_applied = false;
bool g_update_ready = false;
bool g_layout_ready = false;
bool g_uid_ready = false;
bool g_hud_ready = false;

constexpr char kHudCameraMaskOwner[] = "BetterEndfieldNext.HideHUD";

struct HiddenUidObject {
    void* object = nullptr;
    uint32_t root_handle = 0;
};

std::mutex g_hidden_uid_mutex;
std::vector<HiddenUidObject> g_hidden_uid_objects;
std::atomic_bool g_have_hidden_uid{false};

constexpr std::array<std::string_view, 4> kUidObjectNames{
    "uidpanelpanel",
    "watermarkgridpanel",
    "watermarkcell",
    "bottomnodewatermarkui",
};

constexpr std::array<const char*, 8> kUidFindNames{
    "UIDPanelPanel",
    "WaterMarkGridPanel",
    "WaterMarkCell",
    "BottomNodeWatermarkUI",
    "uidpanelpanel",
    "watermarkgridpanel",
    "watermarkcell",
    "bottomnodewatermarkui",
};

// UnityEngine.RuntimePlatform.Android = 11
constexpr int32_t kPlatformAndroid = 11;
// Beyond.DeviceInfo.InputType.Touch = 1
constexpr int32_t kInputTypeTouch = 1;

MethodContract g_contracts[]{
#if defined(__ANDROID__)
    // Android 1.5.3 metadata + ARM64 method bodies confirm these signatures.
    {"android_pc_mouse.cursor_toggle",
        {"Input.Beyond.dll", "Beyond.Input", "RealCursorManager", "_ToggleCursorInternal",
            "System.Boolean|System.Boolean", "System.Void", 2}, false},
    {"android_pc_mouse.cursor_calc_state",
        {"Input.Beyond.dll", "Beyond.Input", "RealCursorManager", "CalcState",
            "System.Boolean", "System.Void", 1}, false},
    {"android_pc_mouse.get_axis",
        {"Input.Beyond.dll", "Beyond.Input", "InputManager", "GetAxis",
            "System.String", "System.Single", 1}, false},
    {"android_pc_mouse.screen_width",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Screen", "get_width",
            nullptr, "System.Int32", 0}, false},
    {"android_pc_mouse.screen_height",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Screen", "get_height",
            nullptr, "System.Int32", 0}, false},
    {"android_pc_mouse.binding_enabled",
        {"Input.Beyond.dll", "Beyond.Input", "InputBindingInfo", "get_enabled",
            nullptr, "System.Boolean", 0}, false},
#endif
    {"device.is_mobile",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_isMobile",
            nullptr, "System.Boolean", 0},
        false},
    {"device.is_mobile_user",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_isMobileUser",
            nullptr, "System.Boolean", 0},
        false},
    {"device.is_android",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_isAndroid",
            nullptr, "System.Boolean", 0},
        false},
    {"device.is_android_user",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_isAndroidUser",
            nullptr, "System.Boolean", 0},
        false},
    {"device.supports_touch",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_supportsTouch",
            nullptr, "System.Boolean", 0},
        false},
    {"device.using_touch",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_usingTouch",
            nullptr, "System.Boolean", 0},
        false},
    {"device.using_keyboard",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_usingKeyboard",
            nullptr, "System.Boolean", 0},
        false},
    {"device.using_controller",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_usingController",
            nullptr, "System.Boolean", 0},
        false},
    {"device.input_type",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_inputType",
            nullptr, nullptr, 0},
        false},
    {"device.is_pc",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_isPC",
            nullptr, "System.Boolean", 0},
        false},
    {"device.is_pc_user",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_isPCUser",
            nullptr, "System.Boolean", 0},
        false},
    {"device.is_pc_or_console",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_isPCorConsole",
            nullptr, "System.Boolean", 0},
        false},
    {"device.is_pc_or_console_user",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_isPCorConsoleUser",
            nullptr, "System.Boolean", 0},
        false},
    {"device.is_console",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_isConsole",
            nullptr, "System.Boolean", 0},
        false},
    {"device.is_console_user",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_isConsoleUser",
            nullptr, "System.Boolean", 0},
        false},
    {"device.platform",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_platform",
            nullptr, nullptr, 0},
        false},
    {"device.user_platform",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "get_userPlatform",
            nullptr, nullptr, 0},
        false},
    {"device.change_input_type",
        {"Common.Beyond.dll", "Beyond", "DeviceInfo", "ChangeInputType",
            nullptr, "System.Void", 1},
        false},
    {"app.is_mobile_platform",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Application", "get_isMobilePlatform",
            nullptr, "System.Boolean", 0},
        false},
    {"app.platform",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Application", "get_platform",
            nullptr, nullptr, 0},
        false},
    {"app.is_cloud_game",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Application", "get_isCloudGame",
            nullptr, "System.Boolean", 0},
        false},
    {"cloud_util.is_cloud_game",
        {"Common.Beyond.dll", "Beyond", "CloudGameUtility", "IsCloudGame",
            nullptr, "System.Boolean", 0},
        false},
    {"cloud_game.enabled",
        {"Common.Beyond.dll", "Beyond", "CloudGame", "get_enabled",
            nullptr, "System.Boolean", 0},
        false},
    {"cloud_game.is_mobile_platform",
        {"Common.Beyond.dll", "Beyond", "CloudGame", "get_isMobilePlatform",
            nullptr, "System.Boolean", 0},
        false},
    {"cloud_game.is_pc_platform",
        {"Common.Beyond.dll", "Beyond", "CloudGame", "get_isPCPlatform",
            nullptr, "System.Boolean", 0},
        false},
    // Runs on the game's UI thread for every styled widget that comes alive,
    // which is where the module is allowed to invoke managed code.
    {"ui_style.awake",
        {"UI.Beyond.dll", "Beyond.UI", "UIStyleByState", "Awake",
            nullptr, "System.Void", 0},
        false},
    {"ui_style.update",
        {"UI.Beyond.dll", "Beyond.UI", "UIStyleByState", "UpdateStyle",
            nullptr, "System.Void", 0},
        false},
    {"event_system.update",
        {"UnityEngine.UI.dll", "UnityEngine.EventSystems", "EventSystem", "Update",
            nullptr, "System.Void", 0},
        false},
    {"camera_utils.manager",
        {"Gameplay.Beyond.dll", "Beyond.Gameplay.View", "CameraUtils",
            "get_cameraManager", nullptr, nullptr, 0},
        false},
    {"camera_manager.add_ui_culling_mask",
        {"Gameplay.Beyond.dll", "Beyond.Gameplay.View", "CameraManager",
            "AddUICamCullingMaskConfig", "System.String|System.Int32",
            "System.Boolean", 2},
        false},
    {"camera_manager.remove_ui_culling_mask",
        {"Gameplay.Beyond.dll", "Beyond.Gameplay.View", "CameraManager",
            "RemoveUICamCullingMaskConfig", "System.String",
            "System.Boolean", 1},
        false},
    {"object.get_name",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Object", "get_name",
            nullptr, "System.String", 0},
        false},
    {"object.alive",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Object", "op_Implicit",
            "UnityEngine.Object", "System.Boolean", 1},
        false},
    {"game_object.find",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "GameObject", "Find",
            "System.String", "UnityEngine.GameObject", 1},
        false},
    {"game_object.set_active",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "GameObject", "SetActive",
            "System.Boolean", "System.Void", 1},
        false},
    {"game_object.get_components",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "GameObject",
            "GetComponentsInChildren", "System.Type|System.Boolean",
            "UnityEngine.Component[]", 2},
        false},
    {"array.get_length",
        {"mscorlib.dll", "System", "Array", "GetLength",
            "System.Int32", "System.Int32", 1},
        false},
    {"array.get_value",
        {"mscorlib.dll", "System", "Array", "GetValue",
            "System.Int32", "System.Object", 1},
        false},
    {"behaviour.get_enabled",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Behaviour", "get_enabled",
            nullptr, "System.Boolean", 0},
        false},
    {"behaviour.set_enabled",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Behaviour", "set_enabled",
            "System.Boolean", "System.Void", 1},
        false},
};


MethodContract* Contract(std::string_view key) {
    for (auto& contract : g_contracts) {
        if (contract.key == key) {
            return &contract;
        }
    }
    return nullptr;
}

void* Invoke(const void* method_info, void* instance, void** parameters) {
    if (!method_info || !g_host || !g_host->runtime_invoke) {
        return nullptr;
    }
    void* exception = nullptr;
    void* result = g_host->runtime_invoke(
        g_host->context, method_info, instance, parameters, &exception);
    return exception ? nullptr : result;
}

template <typename T>
bool Unbox(void* boxed, T& value) {
    if (!boxed || !g_host || !g_host->object_unbox) {
        return false;
    }
    void* raw = g_host->object_unbox(g_host->context, boxed);
    if (!raw) {
        return false;
    }
    std::memcpy(&value, raw, sizeof(T));
    return true;
}

#if defined(__ANDROID__)
#include "android_pc_mouse_diagnostics.inc"
#include "android_pc_mouse_runtime.inc"
#endif

void* SafeGetObjectName(void* instance) {
#if defined(_WIN32)
    __try {
        return g_object_get_name(
            instance, const_cast<void*>(g_object_get_name_method));
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
#else
    // Structured exception handling is Windows-only. Android calls the resolved
    // getter directly, as the rest of the Android port does; the caller has
    // already checked that the binding and the instance are present.
    return g_object_get_name(
        instance, const_cast<void*>(g_object_get_name_method));
#endif
}

std::string NormalizedObjectName(void* instance) {
    if (!instance || !g_object_get_name || !g_host ||
        !g_host->copy_managed_string) {
        return {};
    }

    void* managed_name = SafeGetObjectName(instance);
    char buffer[256]{};
    if (!managed_name || g_host->copy_managed_string(
            g_host->context, managed_name, buffer, sizeof(buffer)) <= 0) {
        return {};
    }

    std::string name(buffer);
    std::transform(name.begin(), name.end(), name.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    constexpr std::string_view clone_suffix = "(clone)";
    if (name.ends_with(clone_suffix)) {
        name.resize(name.size() - clone_suffix.size());
    }
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) {
        name.pop_back();
    }
    return name;
}

bool IsUidObject(void* instance) {
    const std::string name = NormalizedObjectName(instance);
    return std::find(kUidObjectNames.begin(), kUidObjectNames.end(), name) !=
        kUidObjectNames.end();
}

bool StillAlive(void* object) {
    const auto* contract = Contract("object.alive");
    if (!contract || !contract->resolved) return true;
    bool alive = false;
    void* args[]{object};
    return Unbox(Invoke(contract->method_info,nullptr,args),alive) && alive;
}

bool TrackHiddenUidObject(void* object) {
    if (!object || !g_host || !g_host->gchandle_new || !g_host->gchandle_free) return false;
    std::lock_guard lock(g_hidden_uid_mutex);
    if (std::any_of(g_hidden_uid_objects.begin(), g_hidden_uid_objects.end(),
            [object](const HiddenUidObject& item) { return item.object == object; })) return true;
    const uint32_t handle = g_host->gchandle_new(g_host->context, object, 0);
    if (!handle) return false;
    g_hidden_uid_objects.push_back({object, handle});
    g_have_hidden_uid.store(true);
    return true;
}

// A later game-side SetActive(false) relinquishes our right to turn it back on.
void ForgetUidObject(void* object) {
    if (!g_have_hidden_uid.load()) return;
    std::lock_guard lock(g_hidden_uid_mutex);
    const auto it = std::find_if(g_hidden_uid_objects.begin(),g_hidden_uid_objects.end(),
        [object](const HiddenUidObject& item){return item.object == object;});
    if (it == g_hidden_uid_objects.end()) return;
    g_host->gchandle_free(g_host->context, it->root_handle);
    g_hidden_uid_objects.erase(it);
    g_have_hidden_uid.store(!g_hidden_uid_objects.empty());
}

void ReleaseHiddenUidRoots() {
    std::lock_guard lock(g_hidden_uid_mutex);
    if (g_host && g_host->gchandle_free) {
        for (const auto& item : g_hidden_uid_objects) {
            if (item.root_handle) {
                g_host->gchandle_free(g_host->context, item.root_handle);
            }
        }
    }
    g_hidden_uid_objects.clear();
    g_have_hidden_uid.store(false);
}

void RestoreHiddenUidObjects() {
    std::vector<HiddenUidObject> objects;
    {
        std::lock_guard lock(g_hidden_uid_mutex);
        objects.swap(g_hidden_uid_objects);
        g_have_hidden_uid.store(false);
    }

    for (const auto& item : objects) {
        bool active = true;
        void* parameters[1]{&active};
        void* exception = nullptr;
        if (g_host && g_host->runtime_invoke && g_game_object_set_active_method &&
            StillAlive(item.object)) {
            g_host->runtime_invoke(g_host->context,
                g_game_object_set_active_method, item.object, parameters, &exception);
            if (exception) BE_LOG(Warn, "UID restore rejected by the game");
        }
        if (item.root_handle && g_host && g_host->gchandle_free) {
            g_host->gchandle_free(g_host->context, item.root_handle);
        }
    }
}

void FindAndHideUidObjects() {
    if (!g_host || !g_host->runtime_invoke || !g_host->string_new ||
        !g_game_object_find_method || !g_original_game_object_set_active) {
        return;
    }

    for (const char* name : kUidFindNames) {
        // Several WaterMarkCell instances may share one name. Deactivate each
        // active match, then ask Unity again until none remain.
        for (int match = 0; match < 64; ++match) {
            void* managed_name = g_host->string_new(g_host->context, name);
            void* parameters[1]{managed_name};
            void* exception = nullptr;
            void* object = g_host->runtime_invoke(g_host->context,
                g_game_object_find_method, nullptr, parameters, &exception);
            if (exception || !object) {
                break;
            }
            if (!TrackHiddenUidObject(object)) break;
            g_original_game_object_set_active(object, false,
                const_cast<void*>(g_game_object_set_active_method));
        }
    }
}

void PumpUidVisibility() {
    static thread_local bool in_progress = false;
    if (in_progress) {
        return;
    }
    in_progress = true;
    struct Guard {
        bool& flag;
        ~Guard() { flag = false; }
    } guard{in_progress};

    const bool hidden = g_hide_uid_enabled.load(std::memory_order_acquire);
    const uint32_t desired = g_uid_desired_generation.load(std::memory_order_acquire);
    const uint32_t applied = g_uid_applied_generation.load(std::memory_order_relaxed);
    const uint64_t now = GetTickCount64();

    if (!hidden) {
        if (applied != desired) {
            RestoreHiddenUidObjects();
            g_uid_applied_generation.store(desired, std::memory_order_release);
        }
        return;
    }

    if (applied != desired || now >= g_next_uid_scan_tick.load()) {
        FindAndHideUidObjects();
        g_uid_applied_generation.store(desired, std::memory_order_release);
        g_next_uid_scan_tick.store(now + 2000, std::memory_order_release);
    }
}

void* FindGameObject(const char* name) {
    if (!name || !g_host || !g_host->string_new || !g_game_object_find_method) {
        return nullptr;
    }
    void* managed_name = g_host->string_new(g_host->context, name);
    void* parameters[1]{managed_name};
    return Invoke(g_game_object_find_method, nullptr, parameters);
}

int ManagedArrayLength(void* array) {
    int dimension = 0;
    int length = 0;
    void* parameters[1]{&dimension};
    return array && Unbox(Invoke(g_array_get_length_method,
        array, parameters), length) ? length : 0;
}

void* ManagedArrayValue(void* array, int index) {
    void* parameters[1]{&index};
    return array ? Invoke(g_array_get_value_method, array, parameters) : nullptr;
}

bool CanvasEnabled(void* canvas, bool& enabled) {
    return canvas && Unbox(Invoke(g_behaviour_get_enabled_method,
        canvas, nullptr), enabled);
}

bool SetCanvasEnabled(void* canvas, bool enabled) {
    if (!g_host || !g_host->runtime_invoke || !g_behaviour_set_enabled_method) return false;
    void* parameters[1]{&enabled};
    void* exception = nullptr;
    g_host->runtime_invoke(g_host->context, g_behaviour_set_enabled_method, canvas, parameters, &exception);
    return !exception;
}

bool TrackAndDisableHudCanvas(void* canvas) {
    bool enabled = false;
    if (!canvas || !g_host || !g_host->gchandle_new || !g_host->gchandle_free ||
        !CanvasEnabled(canvas, enabled)) return false;
    bool tracked;
    {
        std::lock_guard lock(g_hidden_hud_mutex);
        tracked = std::any_of(g_hidden_hud_canvases.begin(),g_hidden_hud_canvases.end(),
            [canvas](const HiddenHudCanvas& item){return item.object == canvas;});
    }
    if (!enabled) return tracked;
    const auto handle = tracked ? 0 : g_host->gchandle_new(g_host->context,canvas,0);
    if (!tracked && !handle) return false;
    if (!SetCanvasEnabled(canvas,false)) {
        if (handle) g_host->gchandle_free(g_host->context,handle);
        return false;
    }
    if (handle) {
        std::lock_guard lock(g_hidden_hud_mutex);
        g_hidden_hud_canvases.push_back({canvas,handle});
    }
    return CanvasEnabled(canvas,enabled) && !enabled;
}

int FindAndHideHudCanvases() {
    if ((!g_canvas_class.type_object && !g_graphic_class.type_object) ||
        !g_game_object_get_components_method) {
        return -2;
    }
    void* root = FindGameObject("MainHudRoot");
    if (!root) {
        root = FindGameObject("MainHudRoot(Clone)");
    }
    if (!root) {
        root = FindGameObject("mainhudroot");
    }
    if (!root) {
        return -1;
    }

    const auto disable_components = [root](void* component_type) {
        if (!component_type) {
            return 0;
        }
        bool include_inactive = true;
        void* parameters[2]{component_type, &include_inactive};
        void* components = Invoke(
            g_game_object_get_components_method, root, parameters);
        const int total = ManagedArrayLength(components);
        const int length = std::min(total, 2048);
        int applied = 0;
        for (int index = 0; index < length; ++index)
            if (TrackAndDisableHudCanvas(ManagedArrayValue(components, index))) ++applied;
        if (total > length && BE_LOG_ENABLED(Debug))
            BE_LOG(Warn, "HUD component scan truncated: total=" + std::to_string(total) +
                " checked=" + std::to_string(length) + " hidden=" + std::to_string(applied));
        return applied;
    };

    // A disabled parent Canvas suppresses every child Graphic at once. The
    // Graphic path is a fallback for HUD prefab variants without a local Canvas.
    const int canvas_count = disable_components(g_canvas_class.type_object);
    if (canvas_count > 0) {
        return canvas_count;
    }
    return disable_components(g_graphic_class.type_object);
}

void RestoreHudCanvases() {
    std::vector<HiddenHudCanvas> canvases;
    {
        std::lock_guard lock(g_hidden_hud_mutex);
        canvases.swap(g_hidden_hud_canvases);
    }
    for (const auto& item : canvases) {
        bool enabled = false;
        if (StillAlive(item.object) && CanvasEnabled(item.object, enabled) && !enabled &&
            !SetCanvasEnabled(item.object, true)) BE_LOG(Warn, "HUD restore rejected by the game");
        if (item.root_handle && g_host && g_host->gchandle_free) {
            g_host->gchandle_free(g_host->context, item.root_handle);
        }
    }
}

void ReleaseHudCanvasRoots() {
    std::lock_guard lock(g_hidden_hud_mutex);
    if (g_host && g_host->gchandle_free) {
        for (const auto& item : g_hidden_hud_canvases) {
            if (item.root_handle) {
                g_host->gchandle_free(g_host->context, item.root_handle);
            }
        }
    }
    g_hidden_hud_canvases.clear();
}

struct HudVisibilityResult {
    bool camera_mask = false;
};

bool ApplyHudCameraMask(bool hide_hud) {
    if (!g_camera_utils_get_manager_method ||
        !g_camera_manager_add_ui_mask_method ||
        !g_camera_manager_remove_ui_mask_method || !g_host ||
        !g_host->runtime_invoke || !g_host->string_new) {
        return false;
    }
    void* camera_manager = Invoke(
        g_camera_utils_get_manager_method, nullptr, nullptr);
    void* owner = g_host->string_new(g_host->context, kHudCameraMaskOwner);
    if (!camera_manager || !owner) {
        return false;
    }

    // This is the visibility half of UIManager.OnToggleUiAction.  Calling the
    // CameraManager directly deliberately avoids UIManager._ToggleUIInputBinding,
    // which is the independent branch that freezes player/camera input.
    int32_t nothing_mask = 0;
    void* add_parameters[2]{owner, &nothing_mask};
    void* remove_parameters[1]{owner};
    void* exception = nullptr;
    void* result = g_host->runtime_invoke(g_host->context,
        hide_hud ? g_camera_manager_add_ui_mask_method
                 : g_camera_manager_remove_ui_mask_method,
        camera_manager, hide_hud ? add_parameters : remove_parameters,
        &exception);
    if (exception) {
        return false;
    }
    // The Boolean reports whether the keyed collection changed.  False also
    // means the requested state was already present (duplicate add or absent
    // remove), so successful unboxing is enough to accept the final state.
    bool collection_changed = false;
    return Unbox(result, collection_changed);
}

HudVisibilityResult ApplyGameHudVisibility(bool show_hud) {
    HudVisibilityResult result{};
    result.camera_mask = ApplyHudCameraMask(!show_hud);
    return result;
}

std::string HudVisibilityStatus(const HudVisibilityResult& result) {
    return std::string("camera_mask=") +
        (result.camera_mask ? "applied" : "unavailable");
}

void PumpHudVisibility() {
    const bool allowed = g_hide_hud_enabled.load(std::memory_order_acquire);
#if defined(__ANDROID__)
    const bool hotkey_down = allowed && BetterEndfieldNext::Input::IsDown(
        g_hide_hud_hotkey.load(std::memory_order_relaxed));
    const bool hotkey_pressed = hotkey_down && !g_hud_hotkey_was_down;
    g_hud_hotkey_was_down = hotkey_down;
#else
    const int binding = allowed ? g_hide_hud_hotkey.load() : 0;
    if (Input::BaseKey(binding) != VK_RETURN) Input::enter_monitor.Attach(0);
    const bool hotkey_pressed = g_hud_key.Pressed(binding);
#endif

    if (!allowed) {
        if (g_hud_hidden) {
            const HudVisibilityResult action = ApplyGameHudVisibility(true);
            RestoreHudCanvases();
            g_hud_hidden = false;
            g_hud_applied = false;
            BE_LOG(Info, std::string("All-HUD hiding disabled; restored HUD: ") +
                HudVisibilityStatus(action));
        }
        return;
    }

    if (hotkey_pressed) {
        g_hud_hidden = !g_hud_hidden;
        if (g_hud_hidden) {
            const HudVisibilityResult action = ApplyGameHudVisibility(false);
            const int fallback_count = action.camera_mask
                ? 0
                : FindAndHideHudCanvases();
            g_hud_applied = action.camera_mask || fallback_count > 0;
            g_next_hud_scan_tick.store(GetTickCount64() + 2000,
                std::memory_order_release);
            BE_LOG(Info, std::string("All HUD hide requested by hotkey: ") +
                HudVisibilityStatus(action) + ", camera_manager_contract=" +
                (g_camera_manager_add_ui_mask_method ? "ready" : "unavailable") +
                ", fallback_components=" + std::to_string(fallback_count));
        } else {
            const HudVisibilityResult action = ApplyGameHudVisibility(true);
            RestoreHudCanvases();
            g_hud_applied = false;
            BE_LOG(Info, std::string("All HUD restored by hotkey: ") +
                HudVisibilityStatus(action));
        }
    }

    const uint64_t now = GetTickCount64();
    if (g_hud_hidden && now >= g_next_hud_scan_tick.load()) {
        const HudVisibilityResult action = ApplyGameHudVisibility(false);
        g_hud_applied = action.camera_mask || FindAndHideHudCanvases() > 0;
        if (action.camera_mask) RestoreHudCanvases();
        g_next_hud_scan_tick.store(now + 2000, std::memory_order_release);
    }
}

bool __fastcall DetourGetIsMobile(void* method) {
    if (PlatformSpoofActive()) {
        return true;
    }
    return g_original_get_is_mobile ? g_original_get_is_mobile(method) : false;
}

bool __fastcall DetourGetIsMobileUser(void* method) {
    if (PlatformSpoofActive()) {
        return true;
    }
    return g_original_get_is_mobile_user ? g_original_get_is_mobile_user(method) : false;
}

bool __fastcall DetourGetIsAndroid(void* method) {
    if (PlatformSpoofActive()) {
        return true;
    }
    return g_original_get_is_android ? g_original_get_is_android(method) : false;
}

bool __fastcall DetourGetIsAndroidUser(void* method) {
    if (PlatformSpoofActive()) {
        return true;
    }
    return g_original_get_is_android_user ? g_original_get_is_android_user(method) : false;
}

bool __fastcall DetourGetSupportsTouch(void* method) {
    if (g_mobile_ui_enabled.load(std::memory_order_relaxed)) {
        return true;
    }
    return g_original_get_supports_touch ? g_original_get_supports_touch(method) : false;
}

bool __fastcall DetourGetUsingTouch(void* method) {
    if (g_mobile_ui_enabled.load(std::memory_order_relaxed)) {
        return true;
    }
    return g_original_get_using_touch ? g_original_get_using_touch(method) : false;
}

bool __fastcall DetourGetUsingKeyboard(void* method) {
    if (g_mobile_ui_enabled.load(std::memory_order_relaxed)) {
        return false;
    }
    return g_original_get_using_keyboard ? g_original_get_using_keyboard(method) : true;
}

bool __fastcall DetourGetUsingController(void* method) {
    if (g_mobile_ui_enabled.load(std::memory_order_relaxed)) {
        return false;
    }
    return g_original_get_using_controller ? g_original_get_using_controller(method) : false;
}

int32_t __fastcall DetourGetInputType(void* method) {
    if (g_mobile_ui_enabled.load(std::memory_order_relaxed)) {
        return kInputTypeTouch;
    }
    return g_original_get_input_type ? g_original_get_input_type(method) : 0;
}

bool __fastcall DetourGetIsPC(void* method) {
    if (PlatformSpoofActive()) {
        return false;
    }
    return g_original_get_is_pc ? g_original_get_is_pc(method) : true;
}

bool __fastcall DetourGetIsPCUser(void* method) {
    if (PlatformSpoofActive()) {
        return false;
    }
    return g_original_get_is_pc_user ? g_original_get_is_pc_user(method) : true;
}

bool __fastcall DetourGetIsPCorConsole(void* method) {
    if (PlatformSpoofActive()) {
        return false;
    }
    return g_original_get_is_pc_or_console ? g_original_get_is_pc_or_console(method) : true;
}

bool __fastcall DetourGetIsPCorConsoleUser(void* method) {
    if (PlatformSpoofActive()) {
        return false;
    }
    return g_original_get_is_pc_or_console_user ? g_original_get_is_pc_or_console_user(method) : true;
}

bool __fastcall DetourGetIsConsole(void* method) {
    if (PlatformSpoofActive()) {
        return false;
    }
    return g_original_get_is_console ? g_original_get_is_console(method) : false;
}

bool __fastcall DetourGetIsConsoleUser(void* method) {
    if (PlatformSpoofActive()) {
        return false;
    }
    return g_original_get_is_console_user ? g_original_get_is_console_user(method) : false;
}

int32_t __fastcall DetourGetPlatform(void* method) {
    if (PlatformSpoofActive()) {
        return kPlatformAndroid;
    }
    return g_original_get_platform ? g_original_get_platform(method) : 2;
}

int32_t __fastcall DetourGetUserPlatform(void* method) {
    if (PlatformSpoofActive()) {
        return kPlatformAndroid;
    }
    return g_original_get_user_platform ? g_original_get_user_platform(method) : 2;
}

void __fastcall DetourChangeInputType(int32_t type, void* method) {
    if (g_pc_ui_enabled.load(std::memory_order_relaxed) && g_keyboard_input_type >= 0) type = g_keyboard_input_type;
    if (g_mobile_ui_enabled.load(std::memory_order_relaxed)) {
        type = kInputTypeTouch;
    }
    if (g_original_change_input_type) {
        g_original_change_input_type(type, method);
    }
}

bool __fastcall DetourAppGetIsMobilePlatform(void* method) {
    if (PlatformSpoofActive()) {
        return true;
    }
    return g_original_app_get_is_mobile_platform ? g_original_app_get_is_mobile_platform(method) : false;
}

int32_t __fastcall DetourAppGetPlatform(void* method) {
    if (PlatformSpoofActive()) {
        return kPlatformAndroid;
    }
    return g_original_app_get_platform ? g_original_app_get_platform(method) : 2;
}

bool __fastcall DetourAppGetIsCloudGame(void* method) {
    if (PlatformSpoofActive()) {
        return true;
    }
    return g_original_app_get_is_cloud_game ? g_original_app_get_is_cloud_game(method) : false;
}

bool __fastcall DetourCloudUtilIsCloudGame(void* method) {
    if (PlatformSpoofActive()) {
        return true;
    }
    return g_original_cloud_util_is_cloud_game ? g_original_cloud_util_is_cloud_game(method) : false;
}

bool __fastcall DetourCloudGameGetEnabled(void* method) {
    if (PlatformSpoofActive()) {
        return true;
    }
    return g_original_cloud_game_get_enabled ? g_original_cloud_game_get_enabled(method) : false;
}

bool __fastcall DetourCloudGameGetIsMobilePlatform(void* method) {
    if (PlatformSpoofActive()) {
        return true;
    }
    return g_original_cloud_game_get_is_mobile_platform ? g_original_cloud_game_get_is_mobile_platform(method) : false;
}

bool __fastcall DetourCloudGameGetIsPCPlatform(void* method) {
    if (PlatformSpoofActive()) {
        return false;
    }
    return g_original_cloud_game_get_is_pc_platform ? g_original_cloud_game_get_is_pc_platform(method) : true;
}

// Reads the DeviceInfo.inputType backing field through the host's boxing
// helpers.  Hooking the getter is not enough: IL2CPP emitted two identical
// copies of get_inputType and the one published in the metadata is the copy
// almost nothing calls, so the field itself is the only reliable source.
bool TryReadInputType(int32_t& value) {
    if (!g_host || !g_input_type_field || !g_host->field_get_value_object ||
        !g_host->object_unbox) {
        return false;
    }
    void* boxed = g_host->field_get_value_object(
        g_host->context, g_input_type_field, nullptr);
    if (!boxed) {
        return false;
    }
    void* raw = g_host->object_unbox(g_host->context, boxed);
    if (!raw) {
        return false;
    }
    value = *static_cast<int32_t*>(raw);
    return true;
}

// Drives the game's own ChangeInputType so it writes the backing field and
// raises onInputTypeChanged.  Every UIStyleByState subscribes to that event in
// Awake, so this is what makes already-instantiated panels re-apply their
// touch or desktop layout; overriding the getters cannot reach them.
void PumpInputType() {
    const uint32_t desired = g_desired_generation.load(std::memory_order_acquire);
    const bool mobile = g_mobile_ui_enabled.load(std::memory_order_acquire);
    const bool pc = g_pc_ui_enabled.load(std::memory_order_acquire);
    const bool active = mobile || pc;
    const bool pending = g_applied_generation.load(std::memory_order_relaxed) != desired;
    if (!pending && !active) {
        return;
    }
    // The switch re-enters through every UIStyleByState it refreshes; let the
    // outermost call own the update.
    static thread_local bool in_progress = false;
    if (in_progress) {
        return;
    }
    in_progress = true;
    struct Guard {
        bool& flag;
        ~Guard() { flag = false; }
    } guard{in_progress};
    // Initialization and direct field writes can change the real input state
    // without a new settings generation. Recheck an enabled override, while
    // bounding boxing and rejected requests to four per second.
    const uint64_t now = GetTickCount64();
    if (now < g_next_input_type_check_tick.load(std::memory_order_acquire)) return;
    g_next_input_type_check_tick.store(now + 250, std::memory_order_release);
    auto report_status = [&](const char* reason) {
        static thread_local uint32_t reported_generation = 0;
        static thread_local const char* reported_reason = nullptr;
        if (!BE_LOG_ENABLED(Debug) ||
            (reported_generation == desired && reported_reason == reason)) return;
        reported_generation = desired;
        reported_reason = reason;
        BE_LOG(Info, std::string("UI layout request generation=") + std::to_string(desired) +
            ", mode=" + (pc ? "Keyboard" : mobile ? "Touch" : "restore") + ": " + reason);
    };
    if (!g_host || !g_host->runtime_invoke || !g_change_input_type_method) {
        if (active) report_status("ChangeInputType invocation unavailable");
        g_applied_generation.store(desired, std::memory_order_release);
        return;
    }

    // Default must preserve the game's own input choice. A module which only
    // hides HUD/UID must never implicitly select keyboard mode on a phone.
    const int32_t restore = g_restore_input_type.load(std::memory_order_acquire);
    if (!active && restore < 0) {
        g_applied_generation.store(desired, std::memory_order_release);
        return;
    }
    int32_t current = 0;
    const bool have_current = TryReadInputType(current);
    if (active && !have_current && restore < 0) {
        report_status("waiting for readable inputType backing field");
        return; // restoration cannot be guaranteed
    }
    int32_t target = active ? (pc ? g_keyboard_input_type : kInputTypeTouch) : restore;
    if (target < 0) return;

    if (have_current && current == target) {
        if (pending && active) report_status("backing field already matches; monitoring subsequent changes");
        if (!active) g_restore_input_type.store(-1, std::memory_order_release);
        g_applied_generation.store(desired, std::memory_order_release);
        return;
    }
    // An initial default already equal to the target is not a state we changed.
    // Capture restoration only when we actually override the game's choice.
    if (active && have_current && restore < 0)
        g_restore_input_type.store(current, std::memory_order_release);

    void* parameters[1] = {&target};
    void* exception = nullptr;
    g_host->runtime_invoke(g_host->context, g_change_input_type_method,
        nullptr, parameters, &exception);

    int32_t verified = -1;
    if (!exception && TryReadInputType(verified) && verified == target) {
        g_applied_generation.store(desired, std::memory_order_release);
        if (!active) g_restore_input_type.store(-1, std::memory_order_release);
    }

    if (BE_LOG_ENABLED(Debug)) {
        // Read back: the game can refuse a switch, so "sent" is not "applied".
        int32_t observed = -1;
        TryReadInputType(observed);
        static thread_local uint32_t logged_generation = 0;
        static thread_local int32_t logged_target = -1, logged_observed = -1;
        static thread_local bool logged_exception = false, have_logged = false;
        const bool managed_exception = exception != nullptr;
        if (have_logged && logged_generation == desired && logged_target == target &&
            logged_observed == observed && logged_exception == managed_exception) return;
        have_logged = true;
        logged_generation = desired;
        logged_target = target;
        logged_observed = observed;
        logged_exception = managed_exception;
        char buffer[200];
        std::snprintf(buffer, sizeof(buffer),
            "Input type pushed to %d (was %d, now %d, active=%s)%s%s",
            target, have_current ? current : -1, observed,
            active ? "true" : "false",
            observed == target ? "" : " [REJECTED]",
            exception ? " [managed exception]" : "");
        BE_LOG(Info, buffer);
    }
}

void __fastcall DetourUIStyleByStateAwake(void* instance, void* method) {
    if (g_original_ui_style_awake) {
        g_original_ui_style_awake(instance, method);
    }
    // Awake has already registered this widget with onInputTypeChanged, so a
    // switch raised now reaches it along with every earlier one.
    PumpInputType();
    PumpUidVisibility();
    PumpHudVisibility();
}

void __fastcall DetourUIStyleByStateUpdateStyle(void* instance, void* method) {
    // Catches a toggle made while no new widget is being created; the pump is
    // a no-op once the pending switch has been applied.
    PumpInputType();
    PumpUidVisibility();
    PumpHudVisibility();
    if (g_original_ui_style_update) {
        g_original_ui_style_update(instance, method);
    }
}

void __fastcall DetourEventSystemUpdate(void* instance, void* method) {
    if (g_original_event_system_update) {
        g_original_event_system_update(instance, method);
    }
    PumpInputType();
    PumpUidVisibility();
    PumpHudVisibility();
}

void __fastcall DetourGameObjectSetActive(
    void* instance, bool active, void* method) {
    if (!active) {
        ForgetUidObject(instance);
    } else if (g_hide_uid_enabled.load(std::memory_order_acquire) &&
        IsUidObject(instance) && TrackHiddenUidObject(instance)) {
        active = false;
    }
    if (g_original_game_object_set_active) {
        g_original_game_object_set_active(instance, active, method);
    }
}

std::string Trim(std::string_view value) {
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) {
        value.remove_prefix(1);
    }
    while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) {
        value.remove_suffix(1);
    }
    return std::string(value);
}

bool ParseBoolean(std::string_view value, bool default_value = false) {
    return Config::Boolean(value).value_or(default_value);
}

int ParseVirtualKey(std::string_view value, int fallback) {
    return BetterEndfieldNext::Input::ParseKey(value, fallback);
}

UiConfiguration ParseConfigurationText(const char* raw_configuration) {
    UiConfiguration config;
    if (!raw_configuration) {
        return config;
    }

    std::string_view text(raw_configuration);
    // The host hands each module its own section body, without the header line.
    // Start inside the section so those bare keys are read, while still
    // honouring a header if a whole file is ever passed in.
    bool in_section = true;
    size_t line_start = 0;

    while (line_start < text.size()) {
        size_t line_end = text.find_first_of("\r\n", line_start);
        if (line_end == std::string_view::npos) {
            line_end = text.size();
        }
        std::string line = Trim(text.substr(line_start, line_end - line_start));
        line_start = text.find_first_not_of("\r\n", line_end);

        if (line.empty() || line.front() == ';') {
            continue;
        }

        if (line.front() == '[' && line.back() == ']') {
            in_section = (line == "[betterendfieldnext.ui]");
            continue;
        }

        if (!in_section) {
            continue;
        }

        const size_t equals = line.find('=');
        if (equals == std::string_view::npos) {
            continue;
        }

        const std::string key = Trim(line.substr(0, equals));
        const std::string value = Trim(line.substr(equals + 1));

        if (key == "enabled") {
            config.enabled = ParseBoolean(value, config.enabled);
        } else if (key == "mobile_ui_enabled") {
            config.mobile_ui_enabled = ParseBoolean(value, config.mobile_ui_enabled);
        } else if (key == "mouse_to_touch_enabled") {
            config.mouse_to_touch_enabled =
                ParseBoolean(value, config.mouse_to_touch_enabled);
        } else if (key == "pc_ui_enabled") {
            config.pc_ui_enabled = ParseBoolean(value, config.pc_ui_enabled);
        } else if (key == "hide_uid_enabled") {
            config.hide_uid_enabled = ParseBoolean(value, config.hide_uid_enabled);
        } else if (key == "hide_hud_enabled") {
            config.hide_hud_enabled = ParseBoolean(value, config.hide_hud_enabled);
        } else if (key == "pc_mouse_diagnostics") {
            config.mouse_sampling = ParseBoolean(value, false);
        } else if (key == "hide_hud_hotkey") {
            config.hide_hud_hotkey = ParseVirtualKey(value, config.hide_hud_hotkey);
        } else if (key == "platform_spoof_enabled") {
            config.platform_spoof_enabled =
                ParseBoolean(value, config.platform_spoof_enabled);
        }
    }

    return config;
}

bool ResolveContracts() {
    if (!g_host || !g_host->resolve_method) {
        return false;
    }

#if defined(__ANDROID__)
    g_android_pc_cursor_calc_state_method = nullptr;
    g_android_pc_real_cursor_field = nullptr;
    g_android_pc_binding_action_field = nullptr;
    g_android_pc_screen_width = g_android_pc_screen_height = nullptr;
    g_android_pc_screen_width_method = g_android_pc_screen_height_method = nullptr;
    g_android_pc_absolute_hook_ready = false;
    ResolveAndroidPcMouseDiagnostics();
#endif

    int resolved_count = 0;
    for (auto& contract : g_contracts) {
        BE_ResolvedMethodV1 resolved{};
        const BE_Result result = g_host->resolve_method(
            g_host->context, &contract.descriptor, &resolved);
        if (result == BE_Result_Ok && resolved.method_pointer != nullptr) {
            contract.pointer = resolved.method_pointer;
            contract.method_info = resolved.method_info;
            contract.resolved = true;
            resolved_count++;
            if (std::string_view(contract.key) == "device.change_input_type") {
                g_change_input_type_method = resolved.method_info;
#if defined(__ANDROID__)
            } else if (std::string_view(contract.key) == "android_pc_mouse.cursor_calc_state") {
                g_android_pc_cursor_calc_state_method = resolved.method_info;
            } else if (std::string_view(contract.key) == "android_pc_mouse.screen_width") {
                g_android_pc_screen_width = reinterpret_cast<GetInt32Fn>(resolved.method_pointer);
                g_android_pc_screen_width_method = resolved.method_info;
            } else if (std::string_view(contract.key) == "android_pc_mouse.screen_height") {
                g_android_pc_screen_height = reinterpret_cast<GetInt32Fn>(resolved.method_pointer);
                g_android_pc_screen_height_method = resolved.method_info;
#endif
            } else if (std::string_view(contract.key) ==
                "camera_utils.manager") {
                g_camera_utils_get_manager_method = resolved.method_info;
            } else if (std::string_view(contract.key) ==
                "camera_manager.add_ui_culling_mask") {
                g_camera_manager_add_ui_mask_method = resolved.method_info;
            } else if (std::string_view(contract.key) ==
                "camera_manager.remove_ui_culling_mask") {
                g_camera_manager_remove_ui_mask_method = resolved.method_info;
            } else if (std::string_view(contract.key) == "object.get_name") {
                g_object_get_name = reinterpret_cast<GetObjectFn>(resolved.method_pointer);
                g_object_get_name_method = resolved.method_info;
            } else if (std::string_view(contract.key) == "game_object.find") {
                g_game_object_find_method = resolved.method_info;
            } else if (std::string_view(contract.key) == "game_object.set_active") {
                g_game_object_set_active_method = resolved.method_info;
            } else if (std::string_view(contract.key) == "game_object.get_components") {
                g_game_object_get_components_method = resolved.method_info;
            } else if (std::string_view(contract.key) == "array.get_length") {
                g_array_get_length_method = resolved.method_info;
            } else if (std::string_view(contract.key) == "array.get_value") {
                g_array_get_value_method = resolved.method_info;
            } else if (std::string_view(contract.key) == "behaviour.get_enabled") {
                g_behaviour_get_enabled_method = resolved.method_info;
            } else if (std::string_view(contract.key) == "behaviour.set_enabled") {
                g_behaviour_set_enabled_method = resolved.method_info;
            }
            BE_LOG(Debug, std::string("Resolved method contract: ") + contract.key);
        } else {
            contract.resolved = false;
            BE_LOG(Warn, std::string("Optional method not found: ") + contract.key);
        }
    }

    if (g_host->resolve_field) {
#if defined(__ANDROID__)
        const BE_FieldDescriptorV1 cursor_field{"Input.Beyond.dll", "Beyond.Input", "InputManager",
            "m_realCursorManager", "Beyond.Input.RealCursorManager"};
        BE_ResolvedFieldV1 cursor_resolved{};
        if (g_host->resolve_field(g_host->context, &cursor_field, &cursor_resolved) == BE_Result_Ok)
            g_android_pc_real_cursor_field = cursor_resolved.field_info;
        const BE_FieldDescriptorV1 action_field{"Input.Beyond.dll", "Beyond.Input", "InputBindingInfo",
            "playerActionId", "System.String"};
        BE_ResolvedFieldV1 action_resolved{};
        if (g_host->resolve_field(g_host->context, &action_field, &action_resolved) == BE_Result_Ok) {
            g_android_pc_binding_action_field = action_resolved.field_info;
            BE_LOG(Info, "Resolved field contract: android_pc_mouse.binding_action");
        }
        const BE_FieldDescriptorV1 keyboard{"Common.Beyond.dll", "Beyond", "DeviceInfo/InputType", "Keyboard", nullptr};
        BE_ResolvedFieldV1 enum_field{};
        if (g_host->resolve_field(g_host->context, &keyboard, &enum_field) == BE_Result_Ok &&
            g_host->field_get_value_object &&
            Unbox(g_host->field_get_value_object(g_host->context, enum_field.field_info, nullptr), g_keyboard_input_type)) {
            BE_LOG(Info, "Android PC layout: resolved InputType.Keyboard by metadata.");
        } else {
            g_keyboard_input_type = -1;
            BE_LOG(Warn, "Android PC layout: Keyboard enum unavailable; leaving game layout unchanged.");
        }
#endif
        const BE_FieldDescriptorV1 descriptor{
            "Common.Beyond.dll", "Beyond", "DeviceInfo",
            "<inputType>k__BackingField", nullptr};
        BE_ResolvedFieldV1 field{};
        if (g_host->resolve_field(g_host->context, &descriptor, &field) ==
                BE_Result_Ok &&
            field.field_info != nullptr) {
            g_input_type_field = field.field_info;
            BE_LOG(Info, "Resolved field contract: device.input_type_backing");
        } else {
            BE_LOG(Warn, "Optional field not found: device.input_type_backing");
        }

    }

    if (g_host->resolve_class &&
        g_host->resolve_class(g_host->context, "UnityEngine.UIModule.dll",
            "UnityEngine", "Canvas", &g_canvas_class) == BE_Result_Ok &&
        g_canvas_class.type_object) {
        BE_LOG(Info, "Resolved class contract: unity.canvas");
    } else {
        g_canvas_class = {};
        BE_LOG(Warn, "Optional class not found: unity.canvas");
    }
    if (g_host->resolve_class &&
        g_host->resolve_class(g_host->context, "UnityEngine.UI.dll",
            "UnityEngine.UI", "Graphic", &g_graphic_class) == BE_Result_Ok &&
        g_graphic_class.type_object) {
        BE_LOG(Info, "Resolved class contract: unity.ui.graphic");
    } else {
        g_graphic_class = {};
        BE_LOG(Warn, "Optional class not found: unity.ui.graphic");
    }

    return resolved_count > 0;
}

bool InstallHooks() {
    if (!g_host || !g_host->create_hook) {
        return false;
    }

    for (auto& contract : g_contracts) {
        if (!contract.resolved || !contract.pointer) {
            continue;
        }

        void* detour = nullptr;
        void** original = nullptr;

        std::string_view key(contract.key);
#if defined(__ANDROID__)
        // No device/platform spoofing is needed to hide native Android HUDs.
        if ((key.starts_with("device.") && key != "device.change_input_type") || key.starts_with("app.") ||
            key.starts_with("cloud_")) continue;
#endif
        if (key == "device.is_mobile") {
            detour = reinterpret_cast<void*>(&DetourGetIsMobile);
            original = reinterpret_cast<void**>(&g_original_get_is_mobile);
        } else if (key == "device.is_mobile_user") {
            detour = reinterpret_cast<void*>(&DetourGetIsMobileUser);
            original = reinterpret_cast<void**>(&g_original_get_is_mobile_user);
        } else if (key == "device.is_android") {
            detour = reinterpret_cast<void*>(&DetourGetIsAndroid);
            original = reinterpret_cast<void**>(&g_original_get_is_android);
        } else if (key == "device.is_android_user") {
            detour = reinterpret_cast<void*>(&DetourGetIsAndroidUser);
            original = reinterpret_cast<void**>(&g_original_get_is_android_user);
        } else if (key == "device.supports_touch") {
            detour = reinterpret_cast<void*>(&DetourGetSupportsTouch);
            original = reinterpret_cast<void**>(&g_original_get_supports_touch);
        } else if (key == "device.using_touch") {
            detour = reinterpret_cast<void*>(&DetourGetUsingTouch);
            original = reinterpret_cast<void**>(&g_original_get_using_touch);
        } else if (key == "device.using_keyboard") {
            detour = reinterpret_cast<void*>(&DetourGetUsingKeyboard);
            original = reinterpret_cast<void**>(&g_original_get_using_keyboard);
        } else if (key == "device.using_controller") {
            detour = reinterpret_cast<void*>(&DetourGetUsingController);
            original = reinterpret_cast<void**>(&g_original_get_using_controller);
        } else if (key == "device.input_type") {
            detour = reinterpret_cast<void*>(&DetourGetInputType);
            original = reinterpret_cast<void**>(&g_original_get_input_type);
        } else if (key == "device.is_pc") {
            detour = reinterpret_cast<void*>(&DetourGetIsPC);
            original = reinterpret_cast<void**>(&g_original_get_is_pc);
        } else if (key == "device.is_pc_user") {
            detour = reinterpret_cast<void*>(&DetourGetIsPCUser);
            original = reinterpret_cast<void**>(&g_original_get_is_pc_user);
        } else if (key == "device.is_pc_or_console") {
            detour = reinterpret_cast<void*>(&DetourGetIsPCorConsole);
            original = reinterpret_cast<void**>(&g_original_get_is_pc_or_console);
        } else if (key == "device.is_pc_or_console_user") {
            detour = reinterpret_cast<void*>(&DetourGetIsPCorConsoleUser);
            original = reinterpret_cast<void**>(&g_original_get_is_pc_or_console_user);
        } else if (key == "device.is_console") {
            detour = reinterpret_cast<void*>(&DetourGetIsConsole);
            original = reinterpret_cast<void**>(&g_original_get_is_console);
        } else if (key == "device.is_console_user") {
            detour = reinterpret_cast<void*>(&DetourGetIsConsoleUser);
            original = reinterpret_cast<void**>(&g_original_get_is_console_user);
        } else if (key == "device.platform") {
            detour = reinterpret_cast<void*>(&DetourGetPlatform);
            original = reinterpret_cast<void**>(&g_original_get_platform);
        } else if (key == "device.user_platform") {
            detour = reinterpret_cast<void*>(&DetourGetUserPlatform);
            original = reinterpret_cast<void**>(&g_original_get_user_platform);
        } else if (key == "device.change_input_type") {
            detour = reinterpret_cast<void*>(&DetourChangeInputType);
            original = reinterpret_cast<void**>(&g_original_change_input_type);
        } else if (key == "app.is_mobile_platform") {
            detour = reinterpret_cast<void*>(&DetourAppGetIsMobilePlatform);
            original = reinterpret_cast<void**>(&g_original_app_get_is_mobile_platform);
        } else if (key == "app.platform") {
            detour = reinterpret_cast<void*>(&DetourAppGetPlatform);
            original = reinterpret_cast<void**>(&g_original_app_get_platform);
        } else if (key == "app.is_cloud_game") {
            detour = reinterpret_cast<void*>(&DetourAppGetIsCloudGame);
            original = reinterpret_cast<void**>(&g_original_app_get_is_cloud_game);
        } else if (key == "cloud_util.is_cloud_game") {
            detour = reinterpret_cast<void*>(&DetourCloudUtilIsCloudGame);
            original = reinterpret_cast<void**>(&g_original_cloud_util_is_cloud_game);
        } else if (key == "cloud_game.enabled") {
            detour = reinterpret_cast<void*>(&DetourCloudGameGetEnabled);
            original = reinterpret_cast<void**>(&g_original_cloud_game_get_enabled);
        } else if (key == "cloud_game.is_mobile_platform") {
            detour = reinterpret_cast<void*>(&DetourCloudGameGetIsMobilePlatform);
            original = reinterpret_cast<void**>(&g_original_cloud_game_get_is_mobile_platform);
        } else if (key == "cloud_game.is_pc_platform") {
            detour = reinterpret_cast<void*>(&DetourCloudGameGetIsPCPlatform);
            original = reinterpret_cast<void**>(&g_original_cloud_game_get_is_pc_platform);
        } else if (key == "ui_style.awake") {
            detour = reinterpret_cast<void*>(&DetourUIStyleByStateAwake);
            original = reinterpret_cast<void**>(&g_original_ui_style_awake);
        } else if (key == "ui_style.update") {
            detour = reinterpret_cast<void*>(&DetourUIStyleByStateUpdateStyle);
            original = reinterpret_cast<void**>(&g_original_ui_style_update);
        } else if (key == "event_system.update") {
            detour = reinterpret_cast<void*>(&DetourEventSystemUpdate);
            original = reinterpret_cast<void**>(&g_original_event_system_update);
        } else if (key == "game_object.set_active") {
            detour = reinterpret_cast<void*>(&DetourGameObjectSetActive);
            original = reinterpret_cast<void**>(&g_original_game_object_set_active);
#if defined(__ANDROID__)
        } else if (key == "android_pc_mouse.cursor_toggle") {
            detour = reinterpret_cast<void*>(&DetourAndroidPcCursorToggle);
            original = reinterpret_cast<void**>(&g_original_android_pc_cursor_toggle);
        } else if (key == "android_pc_mouse.get_axis") {
            detour = reinterpret_cast<void*>(&DetourAndroidPcGetAxis);
            original = reinterpret_cast<void**>(&g_original_android_pc_get_axis);
        } else if (key == "android_pc_mouse.binding_enabled") {
            if (!g_android_pc_binding_action_field) continue;
            detour = reinterpret_cast<void*>(&DetourAndroidPcBindingEnabled);
            original = reinterpret_cast<void**>(&g_original_android_pc_binding_enabled);
#endif
        }

        if (detour && original) {
            const BE_Result res = g_host->create_hook(
                g_host->context, kModuleId, contract.pointer, detour, original);
            if (res != BE_Result_Ok) {
                BE_LOG(Error, std::string("Failed to install hook for: ") + contract.key);
            } else {
#if defined(__ANDROID__)
                if (key == "android_pc_mouse.cursor_toggle")
                    g_android_pc_cursor_hook_ready = g_original_android_pc_cursor_toggle != nullptr;
                if (key == "android_pc_mouse.get_axis")
                    g_android_pc_axis_hook_ready = g_original_android_pc_get_axis != nullptr;
#endif
                BE_LOG(Info, std::string("Successfully hooked: ") + contract.key);
            }
        }
    }

#if defined(__ANDROID__)
    InstallAndroidPcMousePositionHook();
    g_update_ready = true; // AndroidUiFrame is registered after this check
#else
    g_update_ready = g_original_ui_style_awake || g_original_ui_style_update ||
        g_original_event_system_update;
#endif
    const bool roots = g_host->gchandle_new && g_host->gchandle_free;
    const bool update = g_update_ready && g_host->runtime_invoke;
    g_layout_ready = update && g_change_input_type_method && g_input_type_field &&
        g_host->field_get_value_object && g_host->object_unbox;
    g_uid_ready = update && roots && g_original_game_object_set_active && g_game_object_set_active_method &&
        ((g_game_object_find_method && g_host->string_new) || (g_object_get_name && g_host->copy_managed_string));
    const bool mask = g_camera_utils_get_manager_method && g_camera_manager_add_ui_mask_method &&
        g_camera_manager_remove_ui_mask_method;
    const bool canvas = roots && (g_canvas_class.type_object || g_graphic_class.type_object) &&
        g_game_object_find_method && g_game_object_get_components_method && g_array_get_length_method &&
        g_array_get_value_method && g_behaviour_get_enabled_method && g_behaviour_set_enabled_method;
    g_hud_ready = update && g_host->object_unbox && g_host->string_new && (mask || canvas);
    BE_LOG(Warn, std::string("UI capabilities layout=") + (g_layout_ready ? "ready" : "unavailable") +
        " UID=" + (g_uid_ready ? "ready" : "unavailable") +
        " HUD=" + (g_hud_ready ? "ready" : "unavailable"));
    return g_layout_ready || g_uid_ready || g_hud_ready;
}

void StopHooks() {
    if (g_host && g_host->release_module_hooks) {
        g_host->release_module_hooks(g_host->context, kModuleId);
    }
}

#if defined(__ANDROID__)
void AndroidUiFrame(bool suspend) {
    if (!betterendfieldnext::OnAndroidFrameThread()) return;
    const auto state = g_state.load(std::memory_order_acquire);
    if (state != ModuleState::Ready && state != ModuleState::Active && state != ModuleState::Disabled) return;
    if (!suspend) {
        PumpInputType();
        PumpAndroidPcMouseDiagnostics();
        PumpUidVisibility();
        PumpHudVisibility();
    }
    betterendfieldnext::PublishAndroidHudState(g_hud_hidden && g_hud_applied);
}
#endif
BE_Result BE_CALL Initialize(const BE_HostApiV2* host) {
    if (!host || host->abi_version != BETTER_ENDFIELD_NEXT_MODULE_ABI_V2) {
        return BE_Result_InvalidArgument;
    }
    g_host = host;
    g_state.store(ModuleState::Resolving);

    if (!ResolveContracts()) {
        g_state.store(ModuleState::ContractMismatch);
        BE_LOG(Error, "Module contract resolution failed for UI enhancements.");
        return BE_Result_ContractMismatch;
    }

    if (!InstallHooks()) {
        StopHooks();
        g_state.store(ModuleState::Failed);
        BE_LOG(Error, "Failed to install UI module hooks.");
        return BE_Result_Failed;
    }

    g_state.store(ModuleState::Ready);
#if defined(__ANDROID__)
    betterendfieldnext::SetAndroidFrameClient(betterendfieldnext::FrameClient::Ui, &AndroidUiFrame);
#endif
    BE_LOG(Info, "BetterEndfieldNext.UI module initialized successfully.");
    return BE_Result_Ok;
}

BE_Result BE_CALL ConfigurationChanged(const char* raw_configuration) {
    const UiConfiguration config = ParseConfigurationText(raw_configuration);
    {
        std::lock_guard<std::mutex> lock(g_configuration_mutex);
        g_configuration = config;
    }

    const bool mobile_active = config.enabled && config.mobile_ui_enabled && g_layout_ready;
    const bool uid_active = config.enabled && config.hide_uid_enabled && g_uid_ready;
    const bool hud_active = config.enabled && config.hide_hud_enabled && g_hud_ready;
#if defined(__ANDROID__)
    const bool pc_active = config.enabled && config.pc_ui_enabled && g_layout_ready && g_keyboard_input_type >= 0;
#else
    const bool pc_active = false;
#endif
    const bool active = mobile_active || pc_active || uid_active || hud_active;
    g_mouse_sampling.store(config.mouse_sampling, std::memory_order_relaxed);
    g_pc_ui_enabled.store(pc_active, std::memory_order_release);
#if defined(__ANDROID__)
    betterendfieldnext::PublishAndroidPcMouse(pc_active,
        g_android_pc_cursor_hook_ready && g_android_pc_axis_hook_ready);
    g_next_android_pc_cursor_refresh_tick.store(0, std::memory_order_release);
#endif
    g_mobile_ui_enabled.store(mobile_active, std::memory_order_release);
    g_hide_uid_enabled.store(uid_active, std::memory_order_release);
    g_hide_hud_enabled.store(hud_active, std::memory_order_release);
    g_hide_hud_hotkey.store(config.hide_hud_hotkey, std::memory_order_release);
    g_platform_spoof_enabled.store(mobile_active && config.platform_spoof_enabled,
        std::memory_order_release);
#if defined(__ANDROID__)
    g_android_pc_mouse_diagnostics_reset.store(true, std::memory_order_release);
#endif
#if !defined(__ANDROID__)
    if (mobile_active) TouchPointerPolicy::Start(g_host, [](const char* message) { BE_LOG(Info, message); });
    TouchPointerPolicy::SetEnabled(mobile_active);
    if (mobile_active && config.mouse_to_touch_enabled) {
        TouchInput::SetEnabled(TouchInput::Start([](const char* message) { BE_LOG(Info, message); }));
    } else {
        TouchInput::Stop();
    }
#endif

    BE_LOG(Info, std::string("UI Configuration applied: enabled=") + (config.enabled ? "true" : "false") +
        ", mobile_ui_enabled=" + (config.mobile_ui_enabled ? "true" : "false") +
        ", mouse_to_touch_enabled=" + (config.mouse_to_touch_enabled ? "true" : "false") +
        ", pc_ui_enabled=" + (config.pc_ui_enabled ? "true" : "false") +
        ", pc_ui_effective=" + (pc_active ? "true" : "false") +
        ", keyboard_input_type=" + std::to_string(g_keyboard_input_type) +
        ", hide_uid_enabled=" + (config.hide_uid_enabled ? "true" : "false") +
        ", hide_hud_enabled=" + (config.hide_hud_enabled ? "true" : "false") +
        ", hide_hud_hotkey_vk=" + std::to_string(config.hide_hud_hotkey) +
        ", platform_spoof=" + (config.platform_spoof_enabled ? "true" : "false") +
        " (effective=" + (active ? "ACTIVE" : "INACTIVE") + ")");

    // Configuration arrives on the host's polling thread, which must not call
    // into managed code.  Record the request and let the UI-thread pump raise
    // the actual input-type switch.
    g_desired_generation.fetch_add(1, std::memory_order_acq_rel);
    g_next_input_type_check_tick.store(0, std::memory_order_release);
    g_uid_desired_generation.fetch_add(1, std::memory_order_acq_rel);
    g_next_uid_scan_tick.store(0, std::memory_order_release);
    g_next_hud_scan_tick.store(0, std::memory_order_release);

    g_state.store(active ? ModuleState::Active : ModuleState::Disabled);
    return BE_Result_Ok;
}

void BE_CALL Shutdown() {
#if defined(__ANDROID__)
    betterendfieldnext::ResetAndroidPcMouse();
    g_android_pc_cursor_intent_known.store(false, std::memory_order_release);
    g_android_pc_cursor_hook_ready = g_android_pc_axis_hook_ready = false;
    g_android_pc_binding_action_field = nullptr;
    g_android_pc_screen_width = g_android_pc_screen_height = nullptr;
    g_android_pc_screen_width_method = g_android_pc_screen_height_method = nullptr;
    g_android_pc_absolute_hook_ready = false;
    betterendfieldnext::SetAndroidFrameClient(betterendfieldnext::FrameClient::Ui, nullptr);
    betterendfieldnext::PublishAndroidHudState(false);
#endif
    TouchInput::SetEnabled(false);
    TouchInput::Stop();
#if !defined(__ANDROID__)
    TouchPointerPolicy::Stop();
    Input::enter_monitor.Attach(0);
#endif
    g_hide_uid_enabled.store(false, std::memory_order_release);
    g_hide_hud_enabled.store(false, std::memory_order_release);
    ReleaseHiddenUidRoots();
    ReleaseHudCanvasRoots();
    StopHooks();
#if defined(__ANDROID__)
    g_original_android_pc_mouse_position = nullptr;
    g_original_android_pc_binding_enabled = nullptr;
#endif
    g_state.store(ModuleState::Stopped);
    g_mobile_ui_enabled.store(false, std::memory_order_release);
    g_pc_ui_enabled.store(false, std::memory_order_release);
    g_host = nullptr;
}

const BE_ModuleApiV2 kApi{
    {kModuleId, "UI Enhancements", "3.2.0", BETTER_ENDFIELD_NEXT_MODULE_ABI_V2},
    &Initialize,
    &ConfigurationChanged,
    &Shutdown};

} // namespace
} // namespace BetterEndfieldNext::UiModule

BE_EXPORT const BE_ModuleApiV2* BE_CALL BetterEndfieldNext_GetModuleApiV2() {
    return &BetterEndfieldNext::UiModule::kApi;
}

#undef BE_LOG_ENABLED
#undef BE_LOG
