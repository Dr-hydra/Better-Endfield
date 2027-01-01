#include "BetterEndfieldNext/ModuleApi.h"
#include "BetterEndfieldNext/Logging.h"
#define BE_LOG(level, ...) BE_MODULE_LOG(g_host, kModuleId, level, __VA_ARGS__)
#define BE_LOG_ENABLED(level) ::BetterEndfieldNext::Logging::Enabled(g_host, kModuleId, BE_Log_##level)
#include "camera_follow.h"
#include "BetterEndfieldNext/PoseLease.h"
#include "../../shared/motion/character_pose.h"
#include "../../shared/input/hotkey.h"
#include "camera_file_worker.h"
#include "BetterEndfieldNext/LocalMusic.h"
#include "mmd_library.h"
#include "mmd_overlay_protocol.h"
#include "eiem/eiem_body.h"

#include <Windows.h>
#if defined(__ANDROID__)
#include "android_frame.h"
#include "android_camera.h"
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <chrono>
#include <cstddef>
#include <fstream>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <deque>
#include <sstream>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>


namespace BetterEndfieldNext::CameraModule {
namespace {

constexpr char kModuleId[] = "betterendfieldnext.camera";
constexpr int kDefaultSceneCastLimit = 32;
constexpr float kDefaultSceneCastRadius = 60.0f;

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

struct CharacterOutlineStyle {
    bool enabled=true;
    float width=0.06f, intensity=8.3f, opacity=1.0f;
    std::string color="FFFFFF";
    bool operator==(const CharacterOutlineStyle&) const = default;
};
struct CameraConfiguration {
    int schema_version = 0;
    bool enabled = false;
    bool free_camera_enabled = false;
    bool disable_dither_enabled = false;
    bool pause_enabled = false;
    bool global_fov_enabled = false;
    float global_fov = 60.0f;
    bool free_camera_follow_character = false;
    float movement_speed = 5.0f;
    float field_of_view = 60.0f;
    int toggle_key = '9';
    int pause_key = '8';
    // Free camera look, motion presets, keyframes and VMD camera playback.
    bool mouse_look = true;
    bool mouse_invert_y = false;
    float mouse_sensitivity = 0.1f;
    float smoothing = 0.3f;
    int motion_preset = 0;
    float motion_speed = 1.0f;
    float orbit_speed = 20.0f;
    float motion_duration = 0.0f;
    float motion_target_height = 1.2f;
    float keyframe_segment_seconds = 3.0f;
    bool keyframe_loop = false;
    std::string keyframe_file;
    int keyframe_save_key = 0; // overlay only by default
    int keyframe_load_key = 0;
    std::string vmd_camera_file;
    std::string vmd_motion_file;
    bool vmd_body_enabled=false, vmd_face_enabled=false, vmd_motion_loop=false;
    bool vmd_terrain_enabled=false; // EIEM grounder terrain follow
    bool vmd_per_actor_anchor=false; // each dancer keeps its own spot instead of the leader's
    bool vmd_squad_follow=false;     // a single-dancer work also drives the squad
    bool vmd_allow_movement=false;   // game controls each actor's position and heading
    bool vmd_scene_cast=false;       // nearby NPCs follow the lead dance
    int vmd_scene_cast_limit=kDefaultSceneCastLimit;
    float vmd_scene_cast_radius=kDefaultSceneCastRadius;
    bool character_outline_enabled=false;
    int character_outline_key=0xDC; // 、 / backslash on a standard Chinese keyboard
    CharacterOutlineStyle character_outline_slots[4];
    int vmd_cloth_mode=1;           // EiemBody::ClothMode: 0 game, 1 stable, 2 freeze
    float vmd_motion_scale=1;       // EIEM displacement multiplier on top of leg-length scaling
    int vmd_motion_key=0, vmd_motion_pause_key=0, vmd_motion_stop_key=0;
    float vmd_camera_scale = 0.07f;
    float vmd_camera_fov_bias = 5.0f;
    bool vmd_camera_loop = false;
    // Layout 2 uses the keypad for MMD. Migrate conflicting bare keys only.
    int hotkey_layout = 1;
    int roll_left_key = VK_NUMPAD7;
    int roll_right_key = VK_NUMPAD9;
    int fov_wide_key = VK_NUMPAD1;
    int fov_narrow_key = VK_NUMPAD3;
    int view_reset_key = VK_NUMPAD8;
    int motion_key = VK_NUMPAD2;
    int keyframe_add_key = VK_NUMPAD0;
    int keyframe_play_key = VK_DECIMAL;
    int keyframe_clear_key = 0;
    int vmd_play_key = 0;
    // MMD playback: one clock for motion, VMD camera and music.
    bool mmd_enabled = true;
    bool mmd_overlay_enabled = true;
    bool mmd_overlay_visible = false;
    bool mmd_loop = false;
    bool mmd_music_enabled = true;
    float mmd_seek_seconds = 5.0f;
    float mmd_music_gain = 1.0f;
    float mmd_audio_offset = 0.0f;
    std::string mmd_work;
    std::string mmd_music_file;
    std::string mmd_face_file;
    int mmd_play_key = Input::kNumpadEnter | VK_RETURN; // numpad Enter
    int mmd_stop_key = VK_ADD;
    int mmd_seek_back_key = VK_NUMPAD4;
    int mmd_seek_forward_key = VK_NUMPAD6;
    int mmd_camera_mode_key = VK_NUMPAD5;
    int mmd_overlay_key = VK_SUBTRACT;
};

struct Vector3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Quaternion {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};

struct Color {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;
};

struct MethodContract {
    const char* key;
    BE_MethodDescriptorV1 descriptor;
    // Some managed signatures differ only in how IL2CPP reports a byref
    // parameter. The alternate text is only consulted when the primary
    // descriptor does not resolve.
    const char* alternate_parameter_types = nullptr;
    void* pointer = nullptr;
    const void* method_info = nullptr;
    bool resolved = false;
};

struct FieldContract {
    const char* key;
    BE_FieldDescriptorV1 descriptor;
    BE_ResolvedFieldV1 resolved{};
    bool ready = false;
};

const BE_HostApiV2* g_host = nullptr;
std::atomic<ModuleState> g_state{ModuleState::Created};
std::atomic_bool g_free_camera_enabled{false};
std::atomic_bool g_disable_dither_enabled{false};
std::atomic_bool g_pause_enabled{false};
std::atomic_bool g_global_fov_enabled{false};
std::atomic<float> g_global_fov{60.0f};
std::atomic_bool g_free_camera_follow_character{false};
std::atomic<float> g_movement_speed{5.0f};
std::atomic<float> g_field_of_view{60.0f};
#if defined(__ANDROID__)
std::atomic<float> g_android_fov_request{0.0f};
#endif
std::atomic_int g_toggle_key{'9'};
std::atomic_int g_pause_key{'8'};
std::atomic_bool g_mouse_look_enabled{true};
std::atomic_bool g_mouse_invert_y{false};
std::atomic<float> g_mouse_sensitivity{0.1f};
std::atomic<float> g_free_smoothing{0.3f};
std::atomic_int g_motion_preset{0};
std::atomic<float> g_motion_speed{1.0f};
std::atomic<float> g_orbit_speed{20.0f};
std::atomic<float> g_motion_duration{0.0f};
std::atomic<float> g_motion_target_height{1.2f};
std::atomic<float> g_keyframe_segment_seconds{3.0f};
std::atomic_bool g_keyframe_loop{false};
std::atomic<float> g_vmd_camera_scale{0.07f};
std::atomic<float> g_vmd_camera_fov_bias{5.0f};
std::atomic_bool g_vmd_camera_loop{false};
std::mutex g_vmd_path_mutex;
std::string g_vmd_camera_file;
std::string g_keyframe_file; // guarded by g_vmd_path_mutex
std::atomic_uint64_t g_keyframe_config_generation{0}, g_vmd_camera_config_generation{0};
std::atomic_int g_keyframe_save_key{0};
std::atomic_int g_keyframe_load_key{0};
std::atomic_bool g_keyframe_save_request{false};
std::atomic_bool g_keyframe_load_request{false};
std::atomic_int g_roll_left_key{VK_NUMPAD7};
std::atomic_int g_roll_right_key{VK_NUMPAD9};
std::atomic_int g_fov_wide_key{VK_NUMPAD1};
std::atomic_int g_fov_narrow_key{VK_NUMPAD3};
std::atomic_int g_view_reset_key{VK_NUMPAD8};
std::atomic_int g_motion_key{VK_NUMPAD2};
std::atomic_int g_keyframe_add_key{VK_NUMPAD0};
std::atomic_int g_keyframe_play_key{VK_DECIMAL};
std::atomic_int g_keyframe_clear_key{0};
std::atomic_int g_vmd_play_key{0};

// MMD playback settings and requests (see mmd_director_runtime.inc).
constexpr int kVkNumpadEnter = BetterEndfieldNext::Input::kNumpadEnter | VK_RETURN;
enum MmdRequest : uint32_t {
    MmdRequestPlayPause = 1u << 0,
    MmdRequestStop = 1u << 1,
    MmdRequestCameraMode = 1u << 2,
};
std::atomic_bool g_mmd_enabled{true};
std::atomic_bool g_mmd_overlay_enabled{true};
std::atomic_bool g_mmd_loop_default{false};
std::atomic_bool g_mmd_music_enabled{true};
std::atomic<float> g_mmd_seek_seconds{5.0f};
std::atomic<float> g_mmd_music_gain{1.0f};
std::atomic<float> g_mmd_audio_offset{0.0f};
std::string g_mmd_work;       // guarded by g_vmd_path_mutex
std::string g_mmd_music_file; // guarded by g_vmd_path_mutex
std::string g_mmd_face_file;  // guarded by g_vmd_path_mutex
std::string g_vmd_motion_file; // guarded by g_vmd_path_mutex
std::atomic_uint64_t g_mmd_work_generation{0}, g_mmd_loose_generation{0};
std::atomic_uint32_t g_mmd_requests{0};
std::atomic_int g_mmd_seek_steps{0};
std::atomic_bool g_mmd_overlay_toggle_request{false};
std::atomic_bool g_mmd_overlay_initial_visible{false};
std::atomic_int g_mmd_play_key{kVkNumpadEnter};
std::atomic_int g_mmd_stop_key{VK_ADD};
std::atomic_int g_mmd_seek_back_key{VK_NUMPAD4};
std::atomic_int g_mmd_seek_forward_key{VK_NUMPAD6};
std::atomic_int g_mmd_camera_mode_key{VK_NUMPAD5};
std::atomic_int g_mmd_overlay_key{VK_SUBTRACT};

using CameraTickFn = void(__fastcall*)(void* instance, void* method);
CameraTickFn g_original_camera_tick = nullptr;

using TailLateTickFn = void(__fastcall*)(void* instance, float deltaTime, void* method);
TailLateTickFn g_original_tail_late_tick = nullptr;

using TimeUnscaledDeltaFn = float(__fastcall*)(void* method);
TimeUnscaledDeltaFn g_original_time_unscaled_delta = nullptr;

// CinemachineBrain::PushStateToUnityCamera(Cinemachine.CameraState& state) is the
// last stage of the Cinemachine pipeline. Rewriting the state there is the only
// place where the pose cannot be overwritten later in the frame.
using PushStateFn = void(__fastcall*)(void* instance, void* state, void* method);
PushStateFn g_original_push_state = nullptr;
bool g_push_state_hook_ready = false;
std::atomic_uint64_t g_push_state_calls{0};

bool g_free_camera_contract_ready = false;
bool g_dither_contract_ready = false;
bool g_time_heartbeat_contract_ready = false;
bool g_pause_contract_ready = false;
bool g_global_fov_contract_ready = false;
bool g_actor_update_candidate = false;
#if defined(__ANDROID__)
std::atomic_bool g_android_global_fov_ready{false};
uint64_t g_android_pump_generation = 0; // Unity thread only
bool AndroidCameraReady() {
    const auto state = g_state.load(std::memory_order_acquire);
    return betterendfieldnext::OnAndroidFrameThread() &&
        (state == ModuleState::Ready || state == ModuleState::Active || state == ModuleState::Disabled);
}
void AndroidCameraFrame(bool suspend);
#endif

bool g_free_camera_active = false;
std::atomic_bool g_toggle_request{false};
std::atomic_bool g_pause_request{false};
std::atomic_bool g_force_exit_request{false};
std::atomic_bool g_motion_request{false};
std::atomic_bool g_keyframe_add_request{false};
std::atomic_bool g_keyframe_play_request{false};
std::atomic_bool g_keyframe_clear_request{false};
std::atomic_bool g_vmd_play_request{false};
// Mouse look input, observed from the game's existing Raw Input reads on Windows.
std::atomic_bool g_free_camera_running{false};
std::atomic_bool g_mouse_capture{false};
std::atomic_bool g_input_focused{false};
std::atomic_int g_mouse_dx{0};
std::atomic_int g_mouse_dy{0};
std::atomic_int g_mouse_wheel{0};


std::atomic_bool g_character_preview_enabled{false};
std::atomic_int g_character_play_key{0},g_character_pause_key{0},g_character_stop_key{0};
void RequestCharacterMotion(unsigned bits);
std::atomic_bool g_input_thread_stop{false};
std::thread g_input_thread;

void* g_active_camera = nullptr;
uint32_t g_active_camera_root = 0;
Vector3 g_original_position{};
float g_original_fov = 60.0f;
float g_original_time_scale = 1.0f;
bool g_changed_time_scale = false;

constexpr size_t kMaxFieldOffset = 0x400;

// Value type metadata offsets in IL2CPP are relative to the boxed layout, which
// carries an object header in front of the inline data. The header size is
// probed through UnityEngine.Vector3.x (the first field of a 12 byte struct)
// instead of being hardcoded, so the geometry below survives Unity upgrades.
int32_t g_value_type_header = -1; // unresolved, distinct from a verified offset of zero

struct CameraStateLayout {
    int32_t raw_position = -1;              // CameraState body relative
    int32_t raw_orientation = -1;
    int32_t position_correction = -1;
    int32_t orientation_correction = -1;
    int32_t lens = -1;                      // CameraState.Lens, body relative
    int32_t lens_field_of_view = -1;        // LensSettings body relative
    bool fov_ready = false;
    int32_t lens_dutch = -1;
    bool ready = false;
};
CameraStateLayout g_state_layout;

std::atomic<DWORD> g_camera_unity_thread_id{0};

MethodContract g_contracts[]{
    {"camera.process_dither",
        {"Gameplay.Beyond.dll", "Beyond.Gameplay.View", "CameraMono",
            "_ProcessDitherByPitch", nullptr, "System.Void", 0}},
    {"camera.force_clear_dither",
        {"Gameplay.Beyond.dll", "Beyond.Gameplay.View", "CameraMono",
            "ForceClearDither", nullptr, "System.Void", 0}},
    {"camera_manager.tail_late_tick",
        {"Gameplay.Beyond.dll", "Beyond.Gameplay.View", "CameraManager",
            "TailLateTick", nullptr, "System.Void", 1}},
    {"player_controller.get_main_character",
        {"Gameplay.Beyond.dll", "Beyond.Gameplay.Core", "PlayerController",
            "GetMainCharacter", nullptr, nullptr, 0}},
    {"entity.get_model_com",
        {"Gameplay.Beyond.dll", "Beyond.Gameplay.Core", "Entity",
            "get_modelCom", nullptr, nullptr, 0}},
    {"base_model_component.get_model_go",
        {"Gameplay.Beyond.dll", "Beyond.Gameplay.View", "BaseModelComponent",
            "GetModelGo", nullptr, "UnityEngine.GameObject", 0}},
    {"cinemachine.push_state",
        {"Cinemachine.dll", "Cinemachine", "CinemachineBrain",
            "PushStateToUnityCamera", "Cinemachine.CameraState&", "System.Void", 1},
        "Cinemachine.CameraState"},
    {"unity.camera.main",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Camera", "get_main",
            nullptr, "UnityEngine.Camera", 0}},
    {"unity.camera.orthographic.get",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Camera", "get_orthographic",
            nullptr, "System.Boolean", 0}},
    {"unity.camera.fov.get",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Camera", "get_fieldOfView",
            nullptr, "System.Single", 0}},
    {"unity.camera.fov.set",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Camera", "set_fieldOfView",
            "System.Single", "System.Void", 1}},
    {"unity.component.transform",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Component", "get_transform",
            nullptr, "UnityEngine.Transform", 0}},
    {"unity.component.game_object",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Component", "get_gameObject",
            nullptr, "UnityEngine.GameObject", 0}},
    {"unity.game_object.transform",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "GameObject", "get_transform",
            nullptr, "UnityEngine.Transform", 0}},
    {"unity.object.name.get",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Object", "get_name",
            nullptr, "System.String", 0}},
    {"unity.object.op_equality",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Object", "op_Equality",
            "UnityEngine.Object|UnityEngine.Object", "System.Boolean", 2}},
    {"unity.transform.position.get",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Transform", "get_position",
            nullptr, "UnityEngine.Vector3", 0}},
    {"unity.transform.position.set",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Transform", "set_position",
            "UnityEngine.Vector3", "System.Void", 1}},
    {"unity.transform.rotation.get",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Transform", "get_rotation",
            nullptr, "UnityEngine.Quaternion", 0}},
    {"unity.transform.rotation.set",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Transform", "set_rotation",
            "UnityEngine.Quaternion", "System.Void", 1}},
    {"unity.transform.forward",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Transform", "get_forward",
            nullptr, "UnityEngine.Vector3", 0}},
    {"unity.time.scale.get",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Time", "get_timeScale",
            nullptr, "System.Single", 0}},
    {"unity.time.scale.set",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Time", "set_timeScale",
            "System.Single", "System.Void", 1}},
    {"unity.time.unscaled_delta.get",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Time",
            "get_unscaledDeltaTime", nullptr, "System.Single", 0}},
};

FieldContract g_fields[]{
    {"unity.vector3.x",
        {"UnityEngine.CoreModule.dll", "UnityEngine", "Vector3", "x",
            "System.Single"}},
    {"cinemachine.state.raw_position",
        {"Cinemachine.dll", "Cinemachine", "CameraState", "RawPosition",
            "UnityEngine.Vector3"}},
    {"cinemachine.state.raw_orientation",
        {"Cinemachine.dll", "Cinemachine", "CameraState", "RawOrientation",
            "UnityEngine.Quaternion"}},
    {"cinemachine.state.position_correction",
        {"Cinemachine.dll", "Cinemachine", "CameraState", "PositionCorrection",
            "UnityEngine.Vector3"}},
    {"cinemachine.state.orientation_correction",
        {"Cinemachine.dll", "Cinemachine", "CameraState", "OrientationCorrection",
            "UnityEngine.Quaternion"}},
    {"cinemachine.state.lens",
        {"Cinemachine.dll", "Cinemachine", "CameraState", "Lens",
            "Cinemachine.LensSettings"}},
    {"cinemachine.lens.field_of_view",
        {"Cinemachine.dll", "Cinemachine", "LensSettings", "FieldOfView",
            "System.Single"}},
    {"cinemachine.lens.dutch",
        {"Cinemachine.dll", "Cinemachine", "LensSettings", "Dutch",
            "System.Single"}},
};

MethodContract* Contract(std::string_view key) {
    for (auto& contract : g_contracts) {
        if (contract.key == key) {
            return &contract;
        }
    }
    return nullptr;
}

FieldContract* Field(std::string_view key) {
    for (auto& field : g_fields) {
        if (field.key == key) {
            return &field;
        }
    }
    return nullptr;
}


void* Invoke(const MethodContract* method, void* instance, void** parameters) {
    if (!method || !method->method_info || !g_host || !g_host->runtime_invoke) {
        return nullptr;
    }
    void* exception = nullptr;
    void* result = g_host->runtime_invoke(g_host->context, method->method_info,
        instance, parameters, &exception);
    return exception ? nullptr : result;
}

bool InvokeVoid(const MethodContract* method, void* instance, void** parameters) {
    if (!method || !method->method_info || !g_host || !g_host->runtime_invoke) {
        return false;
    }
    void* exception = nullptr;
    g_host->runtime_invoke(g_host->context, method->method_info,
        instance, parameters, &exception);
    return exception == nullptr;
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

bool GetValue(const MethodContract* method, void* instance, Vector3& value) {
    return Unbox(Invoke(method, instance, nullptr), value);
}

bool GetValue(const MethodContract* method, void* instance, float& value) {
    return Unbox(Invoke(method, instance, nullptr), value);
}



bool GetValue(const MethodContract* method, void* instance, bool& value) {
    return Unbox(Invoke(method, instance, nullptr), value);
}





bool SetValue(const MethodContract* method, void* instance, Vector3 value) {
    void* parameters[1]{&value};
    return InvokeVoid(method, instance, parameters);
}

bool SetValue(const MethodContract* method, void* instance, float value) {
    void* parameters[1]{&value};
    return InvokeVoid(method, instance, parameters);
}

Vector3 Add(Vector3 left, Vector3 right) {
    return {left.x + right.x, left.y + right.y, left.z + right.z};
}

Vector3 Subtract(Vector3 left, Vector3 right) {
    return {left.x - right.x, left.y - right.y, left.z - right.z};
}

Vector3 Scale(Vector3 value, float scale) {
    return {value.x * scale, value.y * scale, value.z * scale};
}

Vector3 Normalize(Vector3 value) {
    const float length = std::sqrt(
        value.x * value.x + value.y * value.y + value.z * value.z);
    return length > 0.0001f ? Scale(value, 1.0f / length) : Vector3{};
}

float Magnitude(Vector3 value) {
    return std::sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
}

bool IsFinite(Vector3 value) {
    return std::isfinite(value.x) && std::isfinite(value.y) &&
        std::isfinite(value.z);
}

bool IsUnitQuaternion(Quaternion value) {
    if (!std::isfinite(value.x) || !std::isfinite(value.y) ||
        !std::isfinite(value.z) || !std::isfinite(value.w)) {
        return false;
    }
    const float length = value.x * value.x + value.y * value.y +
        value.z * value.z + value.w * value.w;
    return length > 0.5f && length < 1.5f;
}

// Rotates a vector by a unit quaternion without touching managed code.
Vector3 RotateVector(Quaternion rotation, Vector3 vector) {
    const Vector3 axis{rotation.x, rotation.y, rotation.z};
    const Vector3 doubled_cross{
        2.0f * (axis.y * vector.z - axis.z * vector.y),
        2.0f * (axis.z * vector.x - axis.x * vector.z),
        2.0f * (axis.x * vector.y - axis.y * vector.x)};
    return {
        vector.x + rotation.w * doubled_cross.x +
            (axis.y * doubled_cross.z - axis.z * doubled_cross.y),
        vector.y + rotation.w * doubled_cross.y +
            (axis.z * doubled_cross.x - axis.x * doubled_cross.z),
        vector.z + rotation.w * doubled_cross.z +
            (axis.x * doubled_cross.y - axis.y * doubled_cross.x)};
}

std::string ReadManagedString(void* managed_string) {
    if (!managed_string || !g_host || !g_host->copy_managed_string) return {};
    char buffer[256]{};
    g_host->copy_managed_string(g_host->context, managed_string, buffer, sizeof(buffer));
    return std::string(buffer);
}

std::string ObjectName(void* object) {
    if (!object) return "<null>";
    return ReadManagedString(Invoke(Contract("unity.object.name.get"), object, nullptr));
}

// UnityEngine.Object::op_Equality is the safe way to tell whether a scene
// object is still alive: it compares the cached native pointers instead of
// dereferencing them, so a destroyed object cannot crash the check.
bool IsObjectAlive(void* object) {
    if (!object) {
        return false;
    }
    void* parameters[2]{object, nullptr};
    bool destroyed = false;
    if (!Unbox(Invoke(Contract("unity.object.op_equality"), nullptr, parameters),
            destroyed)) {
        return false;
    }
    return !destroyed;
}

// Numpad keys are read by scan code from Raw Input and a keyboard hook, so they
// work with NumLock on or off and numpad Enter is distinct from the main Enter.
// The navigation cluster is tracked the same way: with NumLock off the numpad
// sends VK_UP etc. too, which must not move the free camera.
constexpr int kPadVirtualKeys[]{VK_NUMPAD0, VK_NUMPAD1, VK_NUMPAD2, VK_NUMPAD3,
    VK_NUMPAD4, VK_NUMPAD5, VK_NUMPAD6, VK_NUMPAD7, VK_NUMPAD8, VK_NUMPAD9,
    VK_DECIMAL, VK_ADD, VK_SUBTRACT, VK_MULTIPLY, VK_DIVIDE, kVkNumpadEnter};
constexpr int kNavVirtualKeys[]{VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_PRIOR, VK_NEXT};
std::atomic_uint32_t g_pad_down{0};
std::atomic_uint32_t g_nav_down{0};
std::atomic_bool g_outline_key_enabled{false};
std::atomic_bool g_keyboard_hook_active{false};
std::atomic_bool g_raw_keyboard_seen{false};

int IndexOf(const int* keys, size_t count, int key) {
    for (size_t index = 0; index < count; ++index) {
        if (keys[index] == key) return static_cast<int>(index);
    }
    return -1;
}

#if defined(_WIN32)
std::atomic_bool g_main_enter_down{false};
int PadIndexFromScan(DWORD scan, bool extended) {
    if (extended) return scan == 0x35 ? 14 : (scan == 0x1C ? 15 : -1);
    switch (scan) {
    case 0x52: return 0;
    case 0x4F: return 1;
    case 0x50: return 2;
    case 0x51: return 3;
    case 0x4B: return 4;
    case 0x4C: return 5;
    case 0x4D: return 6;
    case 0x47: return 7;
    case 0x48: return 8;
    case 0x49: return 9;
    case 0x53: return 10;
    case 0x4E: return 11;
    case 0x4A: return 12;
    case 0x37: return 13;
    default: return -1;
    }
}

int NavIndexFromScan(DWORD scan, bool extended) {
    if (!extended) return -1;
    switch (scan) {
    case 0x48: return 0;
    case 0x50: return 1;
    case 0x4B: return 2;
    case 0x4D: return 3;
    case 0x49: return 4;
    case 0x51: return 5;
    default: return -1;
    }
}

void ApplyKeyboardScan(DWORD scan, bool extended, bool down) {
    const auto apply = [down](std::atomic_uint32_t& bits, int index) {
        if (index < 0) return;
        const uint32_t mask = 1u << index;
        if (down) bits.fetch_or(mask, std::memory_order_acq_rel);
        else bits.fetch_and(~mask, std::memory_order_acq_rel);
    };
    if (scan == 0x1C && !extended) g_main_enter_down.store(down, std::memory_order_release);
    apply(g_pad_down, PadIndexFromScan(scan, extended));
    apply(g_nav_down, NavIndexFromScan(scan, extended));
}

HMODULE InputHookModule(HOOKPROC callback) {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(callback), &module);
    return module;
}

using RawInputDataFn = UINT (WINAPI*)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
using RawInputBufferFn = UINT (WINAPI*)(PRAWINPUT, PUINT, UINT);
RawInputDataFn g_original_raw_input_data = nullptr;
RawInputBufferFn g_original_raw_input_buffer = nullptr;

void ObserveRawCameraInput(const RAWINPUT& input, size_t bytes) {
    if (!g_input_focused.load(std::memory_order_acquire) ||
        bytes < sizeof(RAWINPUTHEADER) || input.header.dwSize > bytes) return;
    const size_t payload_bytes = input.header.dwSize >= offsetof(RAWINPUT, data)
        ? input.header.dwSize - offsetof(RAWINPUT, data) : 0;
    if (input.header.dwType == RIM_TYPEKEYBOARD && payload_bytes >= sizeof(RAWKEYBOARD)) {
        const RAWKEYBOARD& key = input.data.keyboard;
        // E1 sequences (Pause etc.) are not navigation or numpad keys.
        if (key.MakeCode && key.VKey != 0xFF && !(key.Flags & RI_KEY_E1)) {
            ApplyKeyboardScan(key.MakeCode, (key.Flags & RI_KEY_E0) != 0,
                (key.Flags & RI_KEY_BREAK) == 0);
            g_raw_keyboard_seen.store(true, std::memory_order_release);
        }
    } else if (input.header.dwType == RIM_TYPEMOUSE && payload_bytes >= sizeof(RAWMOUSE) &&
        g_mouse_capture.load(std::memory_order_relaxed)) {
        const RAWMOUSE& mouse = input.data.mouse;
        // Relative counts remain valid when Unity locks/recentres the cursor.
        // Absolute tablet coordinates must never be interpreted as deltas.
        if (!(mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) {
            g_mouse_dx.fetch_add(mouse.lLastX, std::memory_order_relaxed);
            g_mouse_dy.fetch_add(mouse.lLastY, std::memory_order_relaxed);
        }
        if (mouse.usButtonFlags & RI_MOUSE_WHEEL) {
            g_mouse_wheel.fetch_add(static_cast<short>(mouse.usButtonData),
                std::memory_order_relaxed);
        }
    }
}

UINT WINAPI DetourRawInputData(HRAWINPUT handle, UINT command, LPVOID data,
    PUINT size, UINT header_size) {
    const UINT result = g_original_raw_input_data(handle, command, data, size, header_size);
    if (command == RID_INPUT && data && result != UINT(-1) &&
        header_size == sizeof(RAWINPUTHEADER) && result >= sizeof(RAWINPUTHEADER)) {
        ObserveRawCameraInput(*static_cast<const RAWINPUT*>(data), result);
    }
    return result;
}

UINT WINAPI DetourRawInputBuffer(PRAWINPUT data, PUINT size, UINT header_size) {
    const UINT capacity = size ? *size : 0;
    const UINT count = g_original_raw_input_buffer(data, size, header_size);
    if (!data || count == UINT(-1) || header_size != sizeof(RAWINPUTHEADER)) return count;
    const auto* begin = reinterpret_cast<const BYTE*>(data);
    const auto* end = begin + capacity;
    for (UINT index = 0; index < count; ++index) {
        const auto* current = reinterpret_cast<const BYTE*>(data);
        if (current > end || static_cast<size_t>(end - current) < sizeof(RAWINPUTHEADER) ||
            data->header.dwSize < sizeof(RAWINPUTHEADER) ||
            data->header.dwSize > static_cast<size_t>(end - current)) break;
        ObserveRawCameraInput(*data, data->header.dwSize);
        if (index + 1 < count) {
            // The SDK's x64 NEXTRAWINPUTBLOCK macro relies on a QWORD typedef
            // that Windows.h alone does not provide. Use its pointer alignment.
            const uintptr_t next = (reinterpret_cast<uintptr_t>(data) +
                data->header.dwSize + sizeof(void*) - 1) & ~(uintptr_t(sizeof(void*) - 1));
            if (next > reinterpret_cast<uintptr_t>(end)) break;
            data = reinterpret_cast<PRAWINPUT>(next);
        }
    }
    return count;
}

void InstallRawCameraInputHooks() {
    // Observe successful reads without registering devices or consuming messages:
    // a DLL registering a mouse would replace Unity's own per-process target.
    const HMODULE user32 = GetModuleHandleW(L"user32.dll");
    const auto install = [user32](const char* name, void* detour, void** original) {
        void* target = user32 ? reinterpret_cast<void*>(GetProcAddress(user32, name)) : nullptr;
        const bool ready = target && g_host->create_hook(g_host->context, kModuleId,
            target, detour, original) == BE_Result_Ok;
        BE_LOG(Warn, std::string("Camera input: ") + name + (ready ? " hook ready." : " hook unavailable."));
    };
    install("GetRawInputData", reinterpret_cast<void*>(&DetourRawInputData),
        reinterpret_cast<void**>(&g_original_raw_input_data));
    install("GetRawInputBuffer", reinterpret_cast<void*>(&DetourRawInputBuffer),
        reinterpret_cast<void**>(&g_original_raw_input_buffer));
}

LRESULT CALLBACK KeyboardHook(int code, WPARAM message, LPARAM data) {
    if (code == HC_ACTION && data) {
        const auto* info = reinterpret_cast<const KBDLLHOOKSTRUCT*>(data);
        const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
        const bool up = message == WM_KEYUP || message == WM_SYSKEYUP;
        if (down || up) {
            const bool extended = (info->flags & LLKHF_EXTENDED) != 0;
            ApplyKeyboardScan(info->scanCode, extended, down);
        }
    }
    return CallNextHookEx(nullptr, code, message, data);
}

#endif

bool KeyDown(int key) {
    if (key <= 0) {
        return false;
    }
    if (!BetterEndfieldNext::Input::ModifiersDown(key)) return false;
    const int base_key = BetterEndfieldNext::Input::BaseKey(key);
    const bool hooked = g_keyboard_hook_active.load(std::memory_order_acquire) ||
        g_raw_keyboard_seen.load(std::memory_order_acquire);
    if (BetterEndfieldNext::Input::IsNumpadEnter(key)) {
#if defined(__ANDROID__)
        return (GetAsyncKeyState(VK_RETURN) & 0x8000) != 0;
#else
        return hooked && ((g_pad_down.load(std::memory_order_acquire) >> 15) & 1u) != 0;
#endif
    }
#if defined(_WIN32)
    if (base_key == VK_RETURN && hooked)
        return g_main_enter_down.load(std::memory_order_acquire);
#endif
    const int pad = IndexOf(kPadVirtualKeys, std::size(kPadVirtualKeys), base_key);
    if (pad >= 0) {
        if (hooked) return ((g_pad_down.load(std::memory_order_acquire) >> pad) & 1u) != 0;
        return (GetAsyncKeyState(base_key) & 0x8000) != 0;
    }
    const int nav = IndexOf(kNavVirtualKeys, std::size(kNavVirtualKeys), base_key);
    if (nav >= 0 && hooked) {
        return ((g_nav_down.load(std::memory_order_acquire) >> nav) & 1u) != 0;
    }
    return base_key < 0x100 && (GetAsyncKeyState(base_key) & 0x8000) != 0;
}

bool GameWindowHasFocus() {
    HWND foreground = GetForegroundWindow();
    if (!foreground) {
        return false;
    }
    DWORD process_id = 0;
    GetWindowThreadProcessId(foreground, &process_id);
    return process_id == GetCurrentProcessId();
}

void PumpMmdOverlayHost(bool mmd_enabled); // input thread, mmd_director_runtime.inc
bool MmdDirectorCameraActive();             // game thread, mmd_director_runtime.inc

// Edge detection follows the physical key, so releasing Ctrl before the
// base key cannot retrigger a bare shortcut. A key held through focus changes
// must be released first. Android sends one-shot pulses instead of key states.
struct Shortcut {
    int previous = 0;
    bool held = false;

    bool Update(int binding, bool enabled, bool down, bool modifiers) {
        const bool pressed = enabled && binding && previous == binding && !held && down && modifiers;
        previous = enabled ? binding : 0;
        held = down;
        return pressed;
    }
    bool Pressed(int binding, bool enabled) {
#if defined(__ANDROID__)
        return enabled && KeyDown(binding);
#else
        const int physical = Input::BaseKey(binding) | (binding & Input::kNumpadEnter);
        const bool down = enabled && KeyDown(physical);
        return Update(binding, enabled, down, down && Input::ExactModifiers(binding));
#endif
    }
};

struct HotkeyRequest {
    std::atomic_int* key;
    std::atomic_bool* request;
    Shortcut edge{};
};

void InputThreadMain() {
    HotkeyRequest playback_keys[]{
        {&g_motion_key, &g_motion_request},
        {&g_keyframe_add_key, &g_keyframe_add_request},
        {&g_keyframe_play_key, &g_keyframe_play_request},
        {&g_keyframe_clear_key, &g_keyframe_clear_request},
        {&g_keyframe_save_key, &g_keyframe_save_request},
        {&g_keyframe_load_key, &g_keyframe_load_request},
        {&g_vmd_play_key, &g_vmd_play_request},
    };
    HotkeyRequest mmd_keys[]{
        {&g_mmd_play_key, nullptr},
        {&g_mmd_stop_key, nullptr},
        {&g_mmd_camera_mode_key, nullptr},
        {&g_mmd_seek_back_key, nullptr},
        {&g_mmd_seek_forward_key, nullptr},
        {&g_mmd_overlay_key, nullptr},
    };
#if defined(_WIN32)
    HHOOK keyboard_hook = nullptr;
    DWORD keyboard_error = 0;
    uint64_t keyboard_retry_at = 0;
#endif
    Shortcut toggle, pause, character_keys[3];
    bool character_focused=false;
    while (!g_input_thread_stop.load(std::memory_order_acquire)) {
        const bool free_enabled = g_free_camera_enabled.load(std::memory_order_acquire) &&
            g_free_camera_contract_ready;
        const int toggle_key = g_toggle_key.load(std::memory_order_relaxed);
        const int pause_key = g_pause_key.load(std::memory_order_relaxed);
        const bool body_enabled=g_character_preview_enabled.load(std::memory_order_acquire);
        const bool mmd_enabled=g_mmd_enabled.load(std::memory_order_acquire);
        const bool pause_enabled = g_pause_enabled.load(std::memory_order_acquire);
        const bool focused = (free_enabled || body_enabled || mmd_enabled || pause_enabled || g_outline_key_enabled.load()) &&
            GameWindowHasFocus();
        g_input_focused.store(focused, std::memory_order_release);
        // The keyboard hook exists while the game is focused, so numpad and
        // navigation keys are read by scan code (see KeyDown).
#if defined(_WIN32)
        if (focused && !keyboard_hook && GetTickCount64() >= keyboard_retry_at) {
            const HMODULE module = InputHookModule(&KeyboardHook);
            keyboard_hook = module ? SetWindowsHookExW(WH_KEYBOARD_LL, &KeyboardHook, module, 0) : nullptr;
            g_keyboard_hook_active.store(keyboard_hook != nullptr, std::memory_order_release);
            if (!keyboard_hook) {
                const DWORD error = GetLastError();
                if (!keyboard_error || keyboard_error != error) {
                    BE_LOG(Error, "Camera keyboard hook failed: error=" + std::to_string(error));
                }
                keyboard_error = error;
                keyboard_retry_at = GetTickCount64() + 1000;
            } else {
                BE_LOG(Info, "Camera keyboard scan-code hook ready.");
                keyboard_error = 0;
                keyboard_retry_at = 0;
            }
        } else if (!focused && keyboard_hook) {
            UnhookWindowsHookEx(keyboard_hook);
            keyboard_hook = nullptr;
            g_keyboard_hook_active.store(false, std::memory_order_release);
            g_pad_down.store(0, std::memory_order_release);
            g_nav_down.store(0, std::memory_order_release);
            g_main_enter_down.store(false, std::memory_order_release);
        }
        if (!focused) {
            g_raw_keyboard_seen.store(false, std::memory_order_release);
            g_pad_down.store(0, std::memory_order_release);
            g_nav_down.store(0, std::memory_order_release);
            g_main_enter_down.store(false, std::memory_order_release);
        }
#endif
        const int body_keys[]{g_character_play_key.load(),g_character_pause_key.load(),g_character_stop_key.load()};
        // Losing focus no longer stops a session (the overlay and recording
        // tools take focus); disabling the feature still does.
        if(character_focused && !body_enabled)RequestCharacterMotion(4);
        character_focused=focused&&body_enabled;
        for(int i=0;i<3;++i) {
            if(character_keys[i].Pressed(body_keys[i],character_focused))RequestCharacterMotion(1u<<i);
        }
        const auto request = [](Shortcut& key, int binding, bool enabled, std::atomic_bool& pending) {
#if defined(__ANDROID__)
            if (pending.load(std::memory_order_acquire)) return; // do not consume another pulse yet
#endif
            if (key.Pressed(binding, enabled)) pending.store(true, std::memory_order_release);
        };
        request(toggle, toggle_key, focused && free_enabled, g_toggle_request);
        request(pause, pause_key, focused && pause_enabled, g_pause_request);
        for (HotkeyRequest& binding : playback_keys) {
            request(binding.edge, binding.key->load(std::memory_order_relaxed),
                focused && free_enabled, *binding.request);
        }
        for (size_t index = 0; index < std::size(mmd_keys); ++index) {
            HotkeyRequest& binding = mmd_keys[index];
            if (binding.edge.Pressed(binding.key->load(std::memory_order_relaxed), focused && mmd_enabled)) {
                switch (index) {
                case 0: g_mmd_requests.fetch_or(MmdRequestPlayPause, std::memory_order_acq_rel); break;
                case 1: g_mmd_requests.fetch_or(MmdRequestStop, std::memory_order_acq_rel); break;
                case 2: g_mmd_requests.fetch_or(MmdRequestCameraMode, std::memory_order_acq_rel); break;
                case 3: g_mmd_seek_steps.fetch_sub(1, std::memory_order_acq_rel); break;
                case 4: g_mmd_seek_steps.fetch_add(1, std::memory_order_acq_rel); break;
                default: g_mmd_overlay_toggle_request.store(true, std::memory_order_release); break;
                }
            }
        }
        PumpMmdOverlayHost(mmd_enabled);

        // Raw mouse reads only feed the camera while it owns the focused view.
        const bool capture = focused && free_enabled &&
            g_mouse_look_enabled.load(std::memory_order_relaxed) &&
            g_free_camera_running.load(std::memory_order_acquire);
        g_mouse_capture.store(capture, std::memory_order_relaxed);
#if defined(_WIN32)
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
#else
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
#endif
    }
    g_mouse_capture.store(false, std::memory_order_relaxed);
    g_input_focused.store(false, std::memory_order_release);
#if defined(_WIN32)
    if (keyboard_hook) {
        UnhookWindowsHookEx(keyboard_hook);
    }
    g_keyboard_hook_active.store(false, std::memory_order_release);
    g_raw_keyboard_seen.store(false, std::memory_order_release);
    g_pad_down.store(0, std::memory_order_release);
    g_nav_down.store(0, std::memory_order_release);
    g_main_enter_down.store(false, std::memory_order_release);
#endif
}

void ReleaseCameraRoot() {
    if (g_active_camera_root && g_host && g_host->gchandle_free) {
        g_host->gchandle_free(g_host->context, g_active_camera_root);
    }
    g_active_camera_root = 0;
    if (!g_free_camera_active) {
        g_active_camera = nullptr;
    }
}

void RestoreWorldPause(const char* reason) {
    if (!g_changed_time_scale) {
        return;
    }
    const bool restored = SetValue(Contract("unity.time.scale.set"), nullptr,
        g_original_time_scale);
    if (restored) g_changed_time_scale = false;
    BE_LOG(Info, std::string("World time restored: ") + reason +
        (restored ? " (ok)" : " (failed)"));
}


// Implemented in free_camera_runtime.inc.
void ExitFreeCamera(const char* reason);
bool EnterFreeCamera();
void ApplyFreeCamera();
void PumpFreeCameraRequests();

void PollCameraFileResults();
void ApplyAndroidCameraValues();

void PumpFreeCameraControl() {
#if defined(__ANDROID__)
    ++g_android_pump_generation;
#endif
    PollCameraFileResults();
    ApplyAndroidCameraValues();
    const bool pause_allowed = g_pause_enabled.load(std::memory_order_acquire);
    const bool pause_pressed = g_pause_request.exchange(false, std::memory_order_acq_rel);
    if (!pause_allowed) RestoreWorldPause("pause feature disabled");
    else if (pause_pressed) {
        if (g_changed_time_scale) RestoreWorldPause("toggle hotkey");
        else if (GetValue(Contract("unity.time.scale.get"), nullptr, g_original_time_scale) &&
                 SetValue(Contract("unity.time.scale.set"), nullptr, 0.0f)) {
            g_changed_time_scale = true;
            BE_LOG(Info, "World time paused independently of camera mode.");
        }
    }
    const bool allowed = g_free_camera_enabled.load(std::memory_order_acquire) &&
        g_free_camera_contract_ready;

    if (!allowed) {
        g_keyframe_save_request.store(false,std::memory_order_release);
        g_keyframe_load_request.store(false,std::memory_order_release);
        g_motion_request.store(false,std::memory_order_release);
        g_keyframe_add_request.store(false,std::memory_order_release);
        g_keyframe_play_request.store(false,std::memory_order_release);
        g_keyframe_clear_request.store(false,std::memory_order_release);
        g_vmd_play_request.store(false,std::memory_order_release);
        g_toggle_request.store(false, std::memory_order_release);
        g_pause_request.store(false, std::memory_order_release);
        // The MMD director runs its VMD camera on this machinery even while the
        // free camera feature (hotkeys, controls) is off.
        const bool forced = g_force_exit_request.exchange(false, std::memory_order_acq_rel);
        if (!MmdDirectorCameraActive() && (g_free_camera_active || forced)) {
            ExitFreeCamera("feature disabled");
        }
        return;
    }

    g_force_exit_request.store(false, std::memory_order_release);
    if (g_toggle_request.exchange(false, std::memory_order_acq_rel)) {
        if (g_free_camera_active) {
            ExitFreeCamera("toggle hotkey");
        } else {
            EnterFreeCamera();
        }
    }
    PumpFreeCameraRequests();
}

void PumpFreeCamera() {
    PumpFreeCameraControl();
    if (g_free_camera_active) {
        ApplyFreeCamera();
    }
}

bool ReadBytes(const void* base, int32_t offset, void* destination, size_t size) {
    if (!base || offset < 0 || size > kMaxFieldOffset || static_cast<size_t>(offset) > kMaxFieldOffset - size) {
        return false;
    }
    std::memcpy(destination, static_cast<const uint8_t*>(base) + offset, size);
    return true;
}

bool WriteBytes(void* base, int32_t offset, const void* source, size_t size) {
    if (!base || offset < 0 || size > kMaxFieldOffset || static_cast<size_t>(offset) > kMaxFieldOffset - size) {
        return false;
    }
    std::memcpy(static_cast<uint8_t*>(base) + offset, source, size);
    return true;
}

// Normalizes one metadata field offset into a struct body relative offset. The
// arithmetic is intentionally repeated per nesting level: every value type
// carries its own boxed header, so CameraState.Lens needs one subtraction and
// LensSettings.FieldOfView needs another.
bool StructFieldOffset(std::string_view key, int32_t& offset) {
    const FieldContract* field = Field(key);
    if (g_value_type_header < 0 || !field || !field->ready || field->resolved.offset < g_value_type_header) {
        return false;
    }
    const int32_t normalized = field->resolved.offset - g_value_type_header;
    if (normalized % alignof(float) || static_cast<size_t>(normalized) > kMaxFieldOffset - sizeof(float)) {
        return false;
    }
    offset = normalized;
    return true;
}

bool BuildCameraStateLayout() {
    CameraStateLayout layout;
    const auto* probe = Field("unity.vector3.x");
    g_value_type_header = probe && probe->ready && probe->resolved.offset >= 0 &&
        probe->resolved.offset <= 0x20 && probe->resolved.offset % alignof(float) == 0
        ? probe->resolved.offset : -1;
    layout.fov_ready = StructFieldOffset("cinemachine.state.lens", layout.lens) &&
        StructFieldOffset("cinemachine.lens.field_of_view", layout.lens_field_of_view) &&
        static_cast<size_t>(layout.lens + layout.lens_field_of_view) <= kMaxFieldOffset - sizeof(float);
    layout.ready = layout.fov_ready &&
        StructFieldOffset("cinemachine.state.raw_position", layout.raw_position) &&
        StructFieldOffset("cinemachine.state.raw_orientation", layout.raw_orientation) &&
        StructFieldOffset("cinemachine.state.position_correction", layout.position_correction) &&
        StructFieldOffset("cinemachine.state.orientation_correction", layout.orientation_correction) &&
        StructFieldOffset("cinemachine.lens.dutch", layout.lens_dutch) &&
        static_cast<size_t>(layout.lens + layout.lens_dutch) <= kMaxFieldOffset - sizeof(float) &&
        static_cast<size_t>(std::max(layout.raw_position, layout.position_correction)) <= kMaxFieldOffset - sizeof(Vector3) &&
        static_cast<size_t>(std::max(layout.raw_orientation, layout.orientation_correction)) <= kMaxFieldOffset - sizeof(Quaternion);
    g_state_layout = layout;
    if (!layout.ready) {
        BE_LOG(Info, layout.fov_ready ? "Camera: only the FOV layout is available."
            : "Camera: unverified CameraState layout; state writes are disabled.");
        return false;
    }
    char buffer[256];
    std::snprintf(buffer, sizeof(buffer),
        "Camera: CameraState layout resolved (header=0x%X rawPos=0x%X rawRot=0x%X "
        "lens=0x%X fov=0x%X dutch=0x%X)",
        g_value_type_header, layout.raw_position, layout.raw_orientation,
        layout.lens, layout.lens_field_of_view, layout.lens_dutch);
    BE_LOG(Info, buffer);
    return true;
}

bool CameraControlPumpAvailable() {
#if defined(__ANDROID__)
    if (betterendfieldnext::HasAndroidFrameBridge()) return true;
#endif
    return g_original_tail_late_tick || g_original_camera_tick;
}

bool OnCameraUnityThread(bool allow_capture) {
    const DWORD thread = GetCurrentThreadId();
    DWORD expected = 0;
    if (allow_capture) {
        g_camera_unity_thread_id.compare_exchange_strong(expected, thread,
            std::memory_order_acq_rel);
    }
    return g_camera_unity_thread_id.load(std::memory_order_acquire) == thread;
}

std::string LowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
    return value;
}



void* FindModelObjectForCharacter(void* character) {
    void* model_component = character
        ? Invoke(Contract("entity.get_model_com"), character, nullptr) : nullptr;
    return model_component
        ? Invoke(Contract("base_model_component.get_model_go"), model_component,
            nullptr)
        : nullptr;
}

void* FindModelObject() {
    return FindModelObjectForCharacter(Invoke(
        Contract("player_controller.get_main_character"), nullptr, nullptr));
}

void* FindModelTransform() {
    void* model_object = FindModelObject();
    return model_object
        ? Invoke(Contract("unity.game_object.transform"), model_object, nullptr)
        : nullptr;
}

// NDK libc++ still uses the free shared_ptr atomic operations. On platforms
// with C++20 atomic<shared_ptr>, the same load/store calls use its specialization.
#if defined(__cpp_lib_atomic_shared_ptr)
template<class T> using PublishedSettings = std::atomic<std::shared_ptr<const T>>;
#else
template<class T> using PublishedSettings = std::shared_ptr<const T>;
#endif

#include "free_camera_runtime.inc"
#include "character_motion_runtime.inc"
#include "scene_cast_runtime.inc"
#include "character_outline_runtime.inc"
#include "mmd_director_runtime.inc"

// Time.unscaledDeltaTime keeps being read while Time.timeScale is 0, so it is
// the heartbeat for the hotkeys and for the free camera while the world is
// frozen. The guard stops managed calls made from here from re-entering.
thread_local bool t_in_heartbeat = false;

float __fastcall DetourTimeUnscaledDelta(void* method) {
    const float result = g_original_time_unscaled_delta
        ? g_original_time_unscaled_delta(method)
        : 0.0f;
#if defined(__ANDROID__)
    if (!AndroidCameraReady()) return result;
#endif
    if (g_time_heartbeat_contract_ready && !t_in_heartbeat && OnCameraUnityThread(false)) {
        t_in_heartbeat = true;
        PumpMmdDirector(false);
        PumpCharacterMotion(false); // only the thread previously observed by a game update
        CharacterOutline::Pump(false);
        PumpFreeCameraControl();
        if (g_free_camera_active) {
            ApplyFreeCameraHeartbeat();
        }
        t_in_heartbeat = false;
    }
    return result;
}

void __fastcall DetourPushState(void* instance, void* state, void* method) {
#if defined(__ANDROID__)
    if (!AndroidCameraReady()) {
        if (g_original_push_state) g_original_push_state(instance, state, method);
        return;
    }
#endif
    if (!OnCameraUnityThread(true)) {
        if (g_original_push_state) g_original_push_state(instance, state, method);
        return;
    }
    g_push_state_calls.fetch_add(1, std::memory_order_relaxed);
    ScopedGlobalFovState global_fov_scope(instance,state);
    if (state && g_free_camera_active && g_state_layout.ready &&
        BrainDrivesActiveCamera(instance)) {
        ApplyFreeCameraState(state);
    }
    if (g_original_push_state) {
        g_original_push_state(instance, state, method);
    }
}

void __fastcall DetourTailLateTick(void* instance, float deltaTime, void* method) {
    if (g_original_tail_late_tick) {
        g_original_tail_late_tick(instance, deltaTime, method);
    }
#if defined(__ANDROID__)
    if (!AndroidCameraReady()) return;
#endif
    if (!OnCameraUnityThread(true)) return;
    PumpMmdDirector();
    PumpCharacterMotion();
    SceneCast::Frame();
    CharacterOutline::Pump();
    PumpFreeCameraControl();
    if (g_free_camera_active) {
        ApplyFreeCamera();
    }
}

void __fastcall DetourCameraTick(void* instance, void* method) {
    if (g_original_camera_tick) {
        g_original_camera_tick(instance, method);
    }
#if defined(__ANDROID__)
    if (!AndroidCameraReady()) return;
#endif
    if (!OnCameraUnityThread(true)) return;
    if (g_disable_dither_enabled.load(std::memory_order_acquire) &&
        g_dither_contract_ready) {
        InvokeVoid(Contract("camera.force_clear_dither"), instance, nullptr);
    }
    // If TailLateTick is not hooked, fall back to the camera tick for the pumps.
    if (!g_original_tail_late_tick) {
        PumpMmdDirector();
        PumpCharacterMotion();
        SceneCast::Frame();
        CharacterOutline::Pump();
        PumpFreeCamera();
    }
}

#if defined(__ANDROID__)
void AndroidCameraFrame(bool suspend) {
    if (!AndroidCameraReady() || !OnCameraUnityThread(true)) return;
    static uint64_t previous_generation = 0;
    if (suspend) {
        g_toggle_request.store(false);
        g_pause_request.store(false);
        g_motion_request.store(false);
        g_keyframe_add_request.store(false);
        g_keyframe_play_request.store(false);
        g_keyframe_clear_request.store(false);
        g_vmd_play_request.store(false);
        Mmd::Stop("Android Activity paused");
        RequestCharacterMotion(4u);
        PumpCharacterMotion();
        ExitFreeCamera("Android Activity lost focus");
        RestoreWorldPause("Android Activity lost focus");
    } else {
      if (previous_generation == g_android_pump_generation) {
        // No game-side pump ran since the last rendered frame. This remains on
        // Unity's thread even when gameplay ticks stop at timeScale == 0.
        PumpMmdDirector();
        PumpCharacterMotion();
        SceneCast::Frame();
        CharacterOutline::Pump();
        PumpFreeCameraControl();
        if (g_free_camera_active) ApplyFreeCameraHeartbeat();
      }
    }
    previous_generation = g_android_pump_generation;
    const unsigned capabilities = (g_free_camera_contract_ready && g_free_camera_enabled.load() ? 1u : 0u) |
        (g_pause_enabled.load() ? 8u : 0u) |
        (g_dither_contract_ready && g_disable_dither_enabled.load() ? 4u : 0u);
    const unsigned active = (g_free_camera_active ? 1u : 0u) |
        (g_changed_time_scale ? 8u : 0u);
    betterendfieldnext::PublishAndroidCameraState(capabilities, active);
}
#endif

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
    std::string text = Trim(value);
    std::transform(text.begin(), text.end(), text.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (text == "1" || text == "true" || text == "yes" || text == "on") {
        return true;
    }
    if (text == "0" || text == "false" || text == "no" || text == "off") {
        return false;
    }
    return default_value;
}

float ParseFloat(std::string_view value, float default_value) {
    std::string text = Trim(value);
    if (text.empty()) {
        return default_value;
    }
    char* end = nullptr;
    const float parsed = std::strtof(text.c_str(), &end);
    return end && end != text.c_str() && std::isfinite(parsed)
        ? parsed
        : default_value;
}

int ParseVirtualKey(std::string_view value, int fallback) {
    return BetterEndfieldNext::Input::ParseKey(value, fallback);
}

int ParseMotionPreset(std::string_view value, int fallback) {
    std::string text = Trim(value);
    std::transform(text.begin(), text.end(), text.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (text == "orbit") return 0;
    if (text == "dolly_zoom" || text == "dolly") return 1;
    if (text == "crane") return 2;
    if (text == "truck" || text == "pan") return 3;
    return fallback;
}

std::string Unquote(std::string_view value) {
    std::string text = Trim(value);
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
        text = text.substr(1, text.size() - 2);
    }
    return text;
}

CameraConfiguration ParseConfiguration(const char* raw_configuration) {
    CameraConfiguration config;
    if (!raw_configuration) {
        return config;
    }
    std::string_view text(raw_configuration);
    bool in_section = true;
    size_t line_start = 0;
    while (line_start < text.size()) {
        size_t line_end = text.find_first_of("\r\n", line_start);
        if (line_end == std::string_view::npos) line_end = text.size();
        const std::string line = Trim(text.substr(line_start, line_end - line_start));
        line_start = text.find_first_not_of("\r\n", line_end);
        if (line.empty() || line.front() == ';' || line.front() == '#') continue;
        if (line.front() == '[' && line.back() == ']') {
            in_section = line == "[betterendfieldnext.camera]";
            continue;
        }
        if (!in_section) continue;
        const size_t equals = line.find('=');
        if (equals == std::string::npos) continue;
        const std::string key = Trim(line.substr(0, equals));
        const std::string value = Trim(line.substr(equals + 1));
        if (key == "schema_version") config.schema_version = std::atoi(value.c_str());
        else if (key == "enabled") config.enabled = ParseBoolean(value, config.enabled);
        else if (key == "free_camera_enabled") config.free_camera_enabled = ParseBoolean(value, config.free_camera_enabled);
        else if (key == "disable_dither_enabled") config.disable_dither_enabled = ParseBoolean(value, config.disable_dither_enabled);
        else if (key == "pause_enabled") config.pause_enabled = ParseBoolean(value, config.pause_enabled);
        else if (key == "global_fov_enabled") config.global_fov_enabled = ParseBoolean(value, config.global_fov_enabled);
        else if (key == "global_fov") config.global_fov = ParseFloat(value, config.global_fov);
        else if (key == "free_camera_follow_character") config.free_camera_follow_character = ParseBoolean(value, config.free_camera_follow_character);
        else if (key == "movement_speed") config.movement_speed = ParseFloat(value, config.movement_speed);
        else if (key == "field_of_view") config.field_of_view = ParseFloat(value, config.field_of_view);
        else if (key == "toggle_hotkey") config.toggle_key = ParseVirtualKey(value, config.toggle_key);
        else if (key == "pause_hotkey") config.pause_key = ParseVirtualKey(value, config.pause_key);
        else if (key == "free_camera_mouse_look") config.mouse_look = ParseBoolean(value, config.mouse_look);
        else if (key == "mouse_invert_y") config.mouse_invert_y = ParseBoolean(value, config.mouse_invert_y);
        else if (key == "mouse_sensitivity") config.mouse_sensitivity = ParseFloat(value, config.mouse_sensitivity);
        else if (key == "free_camera_smoothing") config.smoothing = ParseFloat(value, config.smoothing);
        else if (key == "motion_preset") config.motion_preset = ParseMotionPreset(value, config.motion_preset);
        else if (key == "motion_speed") config.motion_speed = ParseFloat(value, config.motion_speed);
        else if (key == "orbit_speed") config.orbit_speed = ParseFloat(value, config.orbit_speed);
        else if (key == "motion_duration") config.motion_duration = ParseFloat(value, config.motion_duration);
        else if (key == "motion_target_height") config.motion_target_height = ParseFloat(value, config.motion_target_height);
        else if (key == "keyframe_segment_seconds") config.keyframe_segment_seconds = ParseFloat(value, config.keyframe_segment_seconds);
        else if (key == "keyframe_loop") config.keyframe_loop = ParseBoolean(value, config.keyframe_loop);
        else if (key == "keyframe_file") config.keyframe_file = Unquote(value);
        else if (key == "keyframe_save_hotkey") config.keyframe_save_key = ParseVirtualKey(value, config.keyframe_save_key);
        else if (key == "keyframe_load_hotkey") config.keyframe_load_key = ParseVirtualKey(value, config.keyframe_load_key);
        else if (key == "vmd_motion_file") config.vmd_motion_file = Unquote(value);
        else if (key == "vmd_body_enabled") config.vmd_body_enabled = ParseBoolean(value);
        else if (key == "vmd_face_enabled") config.vmd_face_enabled = ParseBoolean(value);
        else if (key == "vmd_motion_loop") config.vmd_motion_loop = ParseBoolean(value);
        else if (key == "vmd_terrain_enabled") config.vmd_terrain_enabled = ParseBoolean(value);
        else if (key == "vmd_per_actor_anchor") config.vmd_per_actor_anchor = ParseBoolean(value);
        else if (key == "vmd_squad_follow") config.vmd_squad_follow = ParseBoolean(value);
        else if (key == "vmd_allow_movement") config.vmd_allow_movement = ParseBoolean(value);
        else if (key == "vmd_scene_cast") config.vmd_scene_cast = ParseBoolean(value);
        else if (key == "vmd_scene_cast_limit") {
            const float limit = ParseFloat(value,kDefaultSceneCastLimit);
            if (std::isfinite(limit) && limit >= 0 && limit < float(INT_MAX)) config.vmd_scene_cast_limit = static_cast<int>(limit);
        }
        else if (key == "vmd_scene_cast_radius") {
            const float radius = ParseFloat(value,kDefaultSceneCastRadius);
            if (std::isfinite(radius) && radius >= 0) config.vmd_scene_cast_radius = radius;
        }
        else if (key == "character_outline_enabled") config.character_outline_enabled = ParseBoolean(value);
        else if (key == "character_outline_hotkey") config.character_outline_key = ParseVirtualKey(value,0xDC);
        else if (key.starts_with("character_outline_slot") && key.size()>24 && key[22]>='1' && key[22]<='4' && key[23]=='_') {
            auto& slot=config.character_outline_slots[key[22]-'1'];
            const auto field=key.substr(24);
            if(field=="enabled")slot.enabled=ParseBoolean(value);
            else if(field=="color") {
                auto hex=value;
                if(!hex.empty()&&hex[0]=='#')hex.erase(0,1);
                if(hex.size()==6&&hex.find_first_not_of("0123456789abcdefABCDEF")==std::string::npos)slot.color=hex;
            }
            else if(field=="width")slot.width=ParseFloat(value,0.06f);
            else if(field=="intensity")slot.intensity=ParseFloat(value,8.3f);
            else if(field=="opacity")slot.opacity=ParseFloat(value,1.0f);
        }
        else if (key == "vmd_cloth_mode") {
            const std::string mode = LowerAscii(Unquote(value));
            config.vmd_cloth_mode = mode == "game" ? 0 : mode == "freeze" ? 2 : 1;
        }
        else if (key == "vmd_motion_scale") config.vmd_motion_scale = ParseFloat(value,1);
        else if (key == "vmd_motion_hotkey") config.vmd_motion_key = ParseVirtualKey(value,config.vmd_motion_key);
        else if (key == "vmd_motion_pause_hotkey") config.vmd_motion_pause_key = ParseVirtualKey(value,config.vmd_motion_pause_key);
        else if (key == "vmd_motion_stop_hotkey") config.vmd_motion_stop_key = ParseVirtualKey(value,config.vmd_motion_stop_key);
        else if (key == "vmd_camera_file") config.vmd_camera_file = Unquote(value);
        else if (key == "vmd_camera_scale") config.vmd_camera_scale = ParseFloat(value, config.vmd_camera_scale);
        else if (key == "vmd_camera_fov_bias") config.vmd_camera_fov_bias = ParseFloat(value, config.vmd_camera_fov_bias);
        else if (key == "vmd_camera_loop") config.vmd_camera_loop = ParseBoolean(value, config.vmd_camera_loop);
        else if (key == "roll_left_hotkey") config.roll_left_key = ParseVirtualKey(value, config.roll_left_key);
        else if (key == "roll_right_hotkey") config.roll_right_key = ParseVirtualKey(value, config.roll_right_key);
        else if (key == "fov_wide_hotkey") config.fov_wide_key = ParseVirtualKey(value, config.fov_wide_key);
        else if (key == "fov_narrow_hotkey") config.fov_narrow_key = ParseVirtualKey(value, config.fov_narrow_key);
        else if (key == "view_reset_hotkey") config.view_reset_key = ParseVirtualKey(value, config.view_reset_key);
        else if (key == "motion_hotkey") config.motion_key = ParseVirtualKey(value, config.motion_key);
        else if (key == "keyframe_add_hotkey") config.keyframe_add_key = ParseVirtualKey(value, config.keyframe_add_key);
        else if (key == "keyframe_play_hotkey") config.keyframe_play_key = ParseVirtualKey(value, config.keyframe_play_key);
        else if (key == "keyframe_clear_hotkey") config.keyframe_clear_key = ParseVirtualKey(value, config.keyframe_clear_key);
        else if (key == "vmd_play_hotkey") config.vmd_play_key = ParseVirtualKey(value, config.vmd_play_key);
        else if (key == "hotkey_layout") config.hotkey_layout = std::atoi(value.c_str());
        else if (key == "mmd_enabled") config.mmd_enabled = ParseBoolean(value, config.mmd_enabled);
        else if (key == "mmd_overlay_enabled") config.mmd_overlay_enabled = ParseBoolean(value, config.mmd_overlay_enabled);
        else if (key == "mmd_overlay_visible") config.mmd_overlay_visible = ParseBoolean(value, config.mmd_overlay_visible);
        else if (key == "mmd_loop") config.mmd_loop = ParseBoolean(value, config.mmd_loop);
        else if (key == "mmd_music_enabled") config.mmd_music_enabled = ParseBoolean(value, config.mmd_music_enabled);
        else if (key == "mmd_seek_seconds") config.mmd_seek_seconds = ParseFloat(value, config.mmd_seek_seconds);
        else if (key == "mmd_music_gain") config.mmd_music_gain = ParseFloat(value, config.mmd_music_gain);
        else if (key == "mmd_audio_offset") config.mmd_audio_offset = ParseFloat(value, config.mmd_audio_offset);
        else if (key == "mmd_work") config.mmd_work = Unquote(value);
        else if (key == "mmd_music_file") config.mmd_music_file = Unquote(value);
        else if (key == "mmd_face_file") config.mmd_face_file = Unquote(value);
        else if (key == "mmd_play_hotkey") config.mmd_play_key = ParseVirtualKey(value, config.mmd_play_key);
        else if (key == "mmd_stop_hotkey") config.mmd_stop_key = ParseVirtualKey(value, config.mmd_stop_key);
        else if (key == "mmd_seek_back_hotkey") config.mmd_seek_back_key = ParseVirtualKey(value, config.mmd_seek_back_key);
        else if (key == "mmd_seek_forward_hotkey") config.mmd_seek_forward_key = ParseVirtualKey(value, config.mmd_seek_forward_key);
        else if (key == "mmd_camera_mode_hotkey") config.mmd_camera_mode_key = ParseVirtualKey(value, config.mmd_camera_mode_key);
        else if (key == "mmd_overlay_hotkey") config.mmd_overlay_key = ParseVirtualKey(value, config.mmd_overlay_key);
    }
    if (config.hotkey_layout < 2) {
        // Preserve explicit NONE, function keys and modified combinations.
        // The mmd_* entries already belong to the new set of actions.
        const CameraConfiguration defaults;
        using C = CameraConfiguration;
        for (const auto member : {&C::roll_left_key, &C::roll_right_key,
             &C::fov_wide_key, &C::fov_narrow_key, &C::view_reset_key, &C::motion_key,
             &C::keyframe_add_key, &C::keyframe_play_key, &C::keyframe_clear_key,
             &C::keyframe_save_key, &C::keyframe_load_key, &C::vmd_play_key,
             &C::vmd_motion_key, &C::vmd_motion_pause_key, &C::vmd_motion_stop_key}) {
            int& binding = config.*member;
            if (binding >= VK_NUMPAD0 && binding <= VK_DIVIDE)
                binding = defaults.*member;
        }
    }
    config.mmd_seek_seconds = std::clamp(config.mmd_seek_seconds, 0.5f, 60.0f);
    config.mmd_music_gain = std::clamp(config.mmd_music_gain, 0.0f, 2.0f);
    config.mmd_audio_offset = std::clamp(config.mmd_audio_offset, -600.0f, 600.0f);
    config.vmd_motion_scale = std::isfinite(config.vmd_motion_scale) ? std::clamp(config.vmd_motion_scale,0.0f,5.0f) : 1.0f;
    for(auto& slot:config.character_outline_slots) {
        slot.width=std::isfinite(slot.width)?std::clamp(slot.width,0.0f,1.0f):0.06f;
        slot.intensity=std::isfinite(slot.intensity)?std::clamp(slot.intensity,1.0f,100.0f):8.3f;
        slot.opacity=std::isfinite(slot.opacity)?std::clamp(slot.opacity,0.0f,1.0f):1.0f;
    }
#if defined(__ANDROID__)
    config.movement_speed = std::clamp(config.movement_speed, 0.2f, 60.0f);
#else
    config.movement_speed = std::clamp(config.movement_speed, 0.5f, 100.0f);
#endif
    config.field_of_view = std::clamp(config.field_of_view, 20.0f, 120.0f);
    config.global_fov = std::isfinite(config.global_fov) ?
        std::clamp(config.global_fov,5.0f,150.0f) : 60.0f;
    config.mouse_sensitivity = std::clamp(config.mouse_sensitivity, 0.01f, 2.0f);
    config.smoothing = std::clamp(config.smoothing, 0.0f, 0.95f);
    config.motion_speed = std::clamp(config.motion_speed, -20.0f, 20.0f);
    config.orbit_speed = std::clamp(config.orbit_speed, -180.0f, 180.0f);
    config.motion_duration = std::clamp(config.motion_duration, 0.0f, 600.0f);
    config.motion_target_height = std::clamp(config.motion_target_height, -5.0f, 5.0f);
    config.keyframe_segment_seconds = std::clamp(config.keyframe_segment_seconds, 0.2f, 60.0f);
    config.vmd_camera_scale = std::clamp(config.vmd_camera_scale, 0.001f, 10.0f);
    config.vmd_camera_fov_bias = std::clamp(config.vmd_camera_fov_bias, -60.0f, 60.0f);
    return config;
}

bool ResolveContracts() {
    if (!g_host || !g_host->resolve_method) {
        return false;
    }
    for (auto& contract : g_contracts) {
        contract.resolved = false;
        contract.method_info = nullptr;
        contract.pointer = nullptr;
        BE_ResolvedMethodV1 resolved{};
        BE_Result status = g_host->resolve_method(g_host->context,
            &contract.descriptor, &resolved);
        if ((status != BE_Result_Ok || !resolved.method_pointer ||
                !resolved.method_info) &&
            contract.alternate_parameter_types) {
            BE_MethodDescriptorV1 alternate = contract.descriptor;
            alternate.parameter_types = contract.alternate_parameter_types;
            status = g_host->resolve_method(g_host->context, &alternate, &resolved);
        }
        if (status == BE_Result_Ok && resolved.method_pointer &&
            resolved.method_info) {
            contract.pointer = resolved.method_pointer;
            contract.method_info = resolved.method_info;
            contract.resolved = true;
            BE_LOG(Debug, std::string("Resolved method contract: ") + contract.key);
        } else {
            BE_LOG(Warn, std::string("Method contract not found: ") + contract.key);
        }
    }

    for (auto& field : g_fields) field.ready = false;
    if (g_host->resolve_field) {
        for (auto& field : g_fields) {
            BE_ResolvedFieldV1 resolved{};
            if (g_host->resolve_field(g_host->context, &field.descriptor, &resolved) ==
                    BE_Result_Ok && resolved.field_info && resolved.offset >= 0) {
                field.resolved = resolved;
                field.ready = true;
                BE_LOG(Info, std::string("Resolved field contract: ") + field.key +
                    " (offset=0x" + [] (int32_t offset) {
                        char text[16];
                        std::snprintf(text, sizeof(text), "%X", offset);
                        return std::string(text);
                    }(resolved.offset) + ")");
            } else {
                BE_LOG(Warn, std::string("Field contract not found: ") + field.key);
            }
        }
    }

    BuildCameraStateLayout();

    const auto ready = [](std::string_view key) {
        const MethodContract* method = Contract(key);
        return method && method->resolved;
    };
    g_dither_contract_ready = ready("camera.process_dither") &&
        ready("camera.force_clear_dither");
    g_free_camera_contract_ready =
        ready("unity.camera.main") && ready("unity.camera.fov.get") &&
        ready("unity.camera.fov.set") && ready("unity.component.transform") &&
        ready("unity.transform.position.get") &&
        ready("unity.transform.position.set") &&
        ready("unity.transform.rotation.get") && ready("unity.transform.rotation.set");
    g_global_fov_contract_ready = g_state_layout.fov_ready && ready("unity.camera.main") &&
        ready("unity.camera.orthographic.get") && ready("unity.component.game_object") &&
        ready("unity.object.op_equality");
    // Outlines and EIEM resolve their own optional contracts on the game thread.
    g_actor_update_candidate = ready("entity.get_model_com") && g_host->resolve_class &&
        g_host->gchandle_new && g_host->gchandle_free;
    g_time_heartbeat_contract_ready = ready("unity.time.unscaled_delta.get");
    g_pause_contract_ready = ready("unity.time.scale.get") && ready("unity.time.scale.set");
    BE_LOG(Info, std::string("Camera feature contracts: free_camera=") +
        (g_free_camera_contract_ready ? "ready" : "unavailable") +
        ", anti_dither=" + (g_dither_contract_ready ? "ready" : "unavailable") +
        ", time_heartbeat=" +
        (g_time_heartbeat_contract_ready ? "ready" : "unavailable"));
    return g_free_camera_contract_ready || g_dither_contract_ready || g_pause_contract_ready ||
        g_global_fov_contract_ready || g_actor_update_candidate;
}

bool InstallHook() {
    if (!g_host || !g_host->create_hook) return false;
    auto install = [](const char* key, void* detour, void** original) {
        auto* contract = Contract(key);
        *original = nullptr;
        if (!contract || !contract->resolved) return false;
        const bool installed = g_host->create_hook(g_host->context, kModuleId,
            contract->pointer, detour, original) == BE_Result_Ok && *original;
        if (!installed) *original = nullptr;
        BE_LOG(Warn, std::string(installed ? "Installed camera hook: " : "Camera hook unavailable: ") + key);
        return installed;
    };
    install("camera_manager.tail_late_tick",
        reinterpret_cast<void*>(&DetourTailLateTick), reinterpret_cast<void**>(&g_original_tail_late_tick));
    const bool push = install("cinemachine.push_state",
        reinterpret_cast<void*>(&DetourPushState), reinterpret_cast<void**>(&g_original_push_state));
    const bool heartbeat = install("unity.time.unscaled_delta.get",
        reinterpret_cast<void*>(&DetourTimeUnscaledDelta), reinterpret_cast<void**>(&g_original_time_unscaled_delta));
    const bool dither = install("camera.process_dither",
        reinterpret_cast<void*>(&DetourCameraTick), reinterpret_cast<void**>(&g_original_camera_tick));
    const bool control_pump = CameraControlPumpAvailable();
    g_push_state_hook_ready = push;
    g_global_fov_contract_ready = g_global_fov_contract_ready && push;
    g_dither_contract_ready = g_dither_contract_ready && dither;
    g_time_heartbeat_contract_ready = g_time_heartbeat_contract_ready && heartbeat;
    // Heartbeats can run on foreign threads. Only a verified game callback
    // (or the Android render bridge) can establish ownership and restore state.
    g_free_camera_contract_ready = g_free_camera_contract_ready && control_pump;
#if defined(__ANDROID__)
    g_free_camera_contract_ready = g_free_camera_contract_ready && push && g_state_layout.ready;
#endif
    g_pause_contract_ready = g_pause_contract_ready && control_pump;
    return g_free_camera_contract_ready || g_dither_contract_ready || g_pause_contract_ready ||
        g_global_fov_contract_ready || (control_pump && g_actor_update_candidate);
}

BE_Result BE_CALL Initialize(const BE_HostApiV2* host) {
    if (!host || host->abi_version != BETTER_ENDFIELD_NEXT_MODULE_ABI_V2 ||
        !host->resolve_method || !host->create_hook || !host->runtime_invoke ||
        !host->object_unbox || !host->log) {
        return BE_Result_InvalidArgument;
    }
    g_host = host;
    g_camera_unity_thread_id.store(0);
    g_state.store(ModuleState::Resolving, std::memory_order_release);
    if (!ResolveContracts()) {
        g_state.store(ModuleState::ContractMismatch, std::memory_order_release);
        return BE_Result_ContractMismatch;
    }
    if (!InstallHook()) {
        if (g_host->release_module_hooks) g_host->release_module_hooks(g_host->context,kModuleId);
        g_state.store(ModuleState::Failed, std::memory_order_release);
        BE_LOG(Error, "Failed to install camera update hook.");
        return BE_Result_Failed;
    }
#if defined(_WIN32)
    InstallRawCameraInputHooks();
#endif
    try {
        g_camera_files.Start();
    } catch (const std::exception& e) {
        // Free/manual camera remains usable when optional file I/O is unavailable.
        BE_LOG(Warn, std::string("Camera file worker unavailable: ") + e.what());
    }
    StartCharacterMotion();
    StartMmd();
    g_input_thread_stop.store(false, std::memory_order_release);
    try {
        g_input_thread = std::thread(InputThreadMain);
    } catch (const std::exception& error) {
        g_camera_files.Stop();
        g_state.store(ModuleState::Failed,std::memory_order_release);
        if (g_host->release_module_hooks) g_host->release_module_hooks(g_host->context,kModuleId);
        BE_LOG(Error, std::string("Camera input thread failed to start: ") + error.what());
        return BE_Result_Failed;
    }
    g_state.store(ModuleState::Ready, std::memory_order_release);
#if defined(__ANDROID__)
    // Publish only contracts backed by installed hooks; Java never installs hooks dynamically.
    g_android_global_fov_ready.store(g_global_fov_contract_ready, std::memory_order_release);
    betterendfieldnext::SetAndroidFrameClient(betterendfieldnext::FrameClient::Camera, &AndroidCameraFrame);
#endif
    BE_LOG(Info, "BetterEndfieldNext.Camera module initialized successfully.");
    return BE_Result_Ok;
}

BE_Result BE_CALL ConfigurationChanged(const char* raw_configuration) {
    const CameraConfiguration config = ParseConfiguration(raw_configuration);
    PublishCharacterConfiguration(config);
    CharacterOutline::Publish(config);
    g_outline_key_enabled.store(config.enabled && config.character_outline_enabled && config.character_outline_key);
    g_character_play_key=config.vmd_motion_key;
    g_character_pause_key=config.vmd_motion_pause_key;
    g_character_stop_key=config.vmd_motion_stop_key;
    const bool free_camera = config.enabled && config.free_camera_enabled && g_free_camera_contract_ready;
    const bool anti_dither = config.enabled && config.disable_dither_enabled && g_dither_contract_ready;
    const bool was_free = g_free_camera_enabled.load(std::memory_order_acquire);

    g_free_camera_enabled.store(free_camera, std::memory_order_release);
    g_disable_dither_enabled.store(anti_dither, std::memory_order_release);
    g_pause_enabled.store(config.enabled && config.pause_enabled && g_pause_contract_ready, std::memory_order_release);
    g_global_fov_enabled.store(config.enabled&&config.global_fov_enabled&&g_global_fov_contract_ready,
        std::memory_order_release);
    g_global_fov.store(config.global_fov,std::memory_order_release);
    g_free_camera_follow_character.store(config.free_camera_follow_character,
        std::memory_order_release);
    g_movement_speed.store(config.movement_speed, std::memory_order_release);
    g_field_of_view.store(config.field_of_view, std::memory_order_release);
    g_toggle_key.store(config.toggle_key, std::memory_order_release);
    g_pause_key.store(config.pause_key, std::memory_order_release);
    g_mouse_look_enabled.store(config.mouse_look, std::memory_order_release);
    g_mouse_invert_y.store(config.mouse_invert_y, std::memory_order_release);
    g_mouse_sensitivity.store(config.mouse_sensitivity, std::memory_order_release);
    g_free_smoothing.store(config.smoothing, std::memory_order_release);
    g_motion_preset.store(config.motion_preset, std::memory_order_release);
    g_motion_speed.store(config.motion_speed, std::memory_order_release);
    g_orbit_speed.store(config.orbit_speed, std::memory_order_release);
    g_motion_duration.store(config.motion_duration, std::memory_order_release);
    g_motion_target_height.store(config.motion_target_height, std::memory_order_release);
    g_keyframe_segment_seconds.store(config.keyframe_segment_seconds,
        std::memory_order_release);
    g_keyframe_loop.store(config.keyframe_loop, std::memory_order_release);
    g_keyframe_save_key.store(config.keyframe_save_key, std::memory_order_release);
    g_keyframe_load_key.store(config.keyframe_load_key, std::memory_order_release);
    g_vmd_camera_scale.store(config.vmd_camera_scale, std::memory_order_release);
    g_vmd_camera_fov_bias.store(config.vmd_camera_fov_bias, std::memory_order_release);
    g_vmd_camera_loop.store(config.vmd_camera_loop, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lock(g_vmd_path_mutex);
        std::string keyframe_file = config.keyframe_file;
#if defined(__ANDROID__)
        if (keyframe_file.empty()) {
            const char* root = std::getenv("BETTER_ENDFIELD_NEXT_MMD_ROOT");
            if (root && *root) keyframe_file = MmdLibrary::ToUtf8(MmdLibrary::FromUtf8(root).parent_path() / "camera-path.becam");
        }
#endif
        const bool disabled = was_free && !free_camera;
        const bool camera_changed = g_vmd_camera_file != config.vmd_camera_file;
        if (disabled || camera_changed) ++g_vmd_camera_config_generation;
        if (disabled || g_keyframe_file != keyframe_file) ++g_keyframe_config_generation;
        if (camera_changed || g_vmd_motion_file != config.vmd_motion_file ||
            g_mmd_face_file != config.mmd_face_file || g_mmd_music_file != config.mmd_music_file)
            ++g_mmd_loose_generation;
        g_vmd_camera_file = config.vmd_camera_file;
        g_keyframe_file = std::move(keyframe_file);
        g_vmd_motion_file = config.vmd_motion_file;
        g_mmd_music_file = config.mmd_music_file;
        g_mmd_face_file = config.mmd_face_file;
        if (g_mmd_work != config.mmd_work) {
            g_mmd_work = config.mmd_work;
            g_mmd_work_generation.fetch_add(1, std::memory_order_acq_rel);
        }
    }
    g_mmd_enabled.store(config.enabled && config.mmd_enabled, std::memory_order_release);
    g_mmd_overlay_enabled.store(config.mmd_overlay_enabled, std::memory_order_release);
    g_mmd_overlay_initial_visible.store(config.mmd_overlay_visible, std::memory_order_release);
    g_mmd_loop_default.store(config.mmd_loop, std::memory_order_release);
    g_mmd_music_enabled.store(config.mmd_music_enabled, std::memory_order_release);
    g_mmd_seek_seconds.store(config.mmd_seek_seconds, std::memory_order_release);
    g_mmd_music_gain.store(config.mmd_music_gain, std::memory_order_release);
    g_mmd_audio_offset.store(config.mmd_audio_offset, std::memory_order_release);
    g_mmd_play_key.store(config.mmd_play_key, std::memory_order_release);
    g_mmd_stop_key.store(config.mmd_stop_key, std::memory_order_release);
    g_mmd_seek_back_key.store(config.mmd_seek_back_key, std::memory_order_release);
    g_mmd_seek_forward_key.store(config.mmd_seek_forward_key, std::memory_order_release);
    g_mmd_camera_mode_key.store(config.mmd_camera_mode_key, std::memory_order_release);
    g_mmd_overlay_key.store(config.mmd_overlay_key, std::memory_order_release);
    g_roll_left_key.store(config.roll_left_key, std::memory_order_release);
    g_roll_right_key.store(config.roll_right_key, std::memory_order_release);
    g_fov_wide_key.store(config.fov_wide_key, std::memory_order_release);
    g_fov_narrow_key.store(config.fov_narrow_key, std::memory_order_release);
    g_view_reset_key.store(config.view_reset_key, std::memory_order_release);
    g_motion_key.store(config.motion_key, std::memory_order_release);
    g_keyframe_add_key.store(config.keyframe_add_key, std::memory_order_release);
    g_keyframe_play_key.store(config.keyframe_play_key, std::memory_order_release);
    g_keyframe_clear_key.store(config.keyframe_clear_key, std::memory_order_release);
    g_vmd_play_key.store(config.vmd_play_key, std::memory_order_release);

    if (was_free && !free_camera) {
        g_force_exit_request.store(true, std::memory_order_release);
    }
    g_state.store(free_camera || anti_dither || g_pause_enabled.load() || g_global_fov_enabled.load() || g_character_preview_enabled.load() ||
            g_mmd_enabled.load() || (config.enabled && config.character_outline_enabled)
        ? ModuleState::Active
        : ModuleState::Disabled, std::memory_order_release);

    char buffer[384];
    std::snprintf(buffer, sizeof(buffer),
        "Camera configuration applied: enabled=%s, free_camera=%s, anti_dither=%s, pause_enabled=%s",
        config.enabled ? "true" : "false", free_camera ? "true" : "false",
        anti_dither ? "true" : "false", config.pause_enabled ? "true" : "false");
    BE_LOG(Info, buffer);
    std::snprintf(buffer, sizeof(buffer),
        "Free camera extras: mouse_look=%s, sensitivity=%.2f, smoothing=%.2f, "
        "motion_preset=%d, motion_speed=%.2f, orbit_speed=%.1f, keyframe_segment=%.1f, "
        "vmd_file=%s, vmd_scale=%.3f",
        config.mouse_look ? "true" : "false", config.mouse_sensitivity,
        config.smoothing, config.motion_preset, config.motion_speed,
        config.orbit_speed, config.keyframe_segment_seconds,
        config.vmd_camera_file.empty() ? "<none>" : "set", config.vmd_camera_scale);
    BE_LOG(Info, buffer);
    return BE_Result_Ok;
}

void BE_CALL Shutdown() {
#if defined(__ANDROID__)
    betterendfieldnext::SetAndroidFrameClient(betterendfieldnext::FrameClient::Camera, nullptr);
    betterendfieldnext::PublishAndroidCameraState(0, 0);
    g_android_global_fov_ready.store(false, std::memory_order_release);
#endif
    g_character_preview_enabled=false;
    StopCharacterMotion();
    CharacterOutline::Shutdown();
    g_free_camera_enabled.store(false, std::memory_order_release);
    g_disable_dither_enabled.store(false, std::memory_order_release);
    g_global_fov_enabled.store(false,std::memory_order_release);
    g_free_camera_follow_character.store(false,std::memory_order_release);
    g_mmd_enabled.store(false, std::memory_order_release);
    g_input_thread_stop.store(true, std::memory_order_release);
    if (g_input_thread.joinable()) {
        g_input_thread.join();
    }
    StopMmd();
    g_camera_files.Stop();
    ExitFreeCamera("shutdown");
    ReleaseCameraRoot();
    if (g_host && g_host->release_module_hooks) {
        g_host->release_module_hooks(g_host->context, kModuleId);
    }
    g_push_state_hook_ready = false;
    g_original_push_state = nullptr;
    g_original_tail_late_tick = nullptr;
    g_original_camera_tick = nullptr;
    g_original_time_unscaled_delta = nullptr;
    SceneCast::Reset();
#if defined(_WIN32)
    g_original_raw_input_data = nullptr;
    g_original_raw_input_buffer = nullptr;
#endif
    g_free_camera_active = false;
    g_state.store(ModuleState::Stopped, std::memory_order_release);
    g_host = nullptr;
}

const BE_ModuleApiV2 kApi{
    {kModuleId, "Camera Enhancements", "1.9.0-preview", BETTER_ENDFIELD_NEXT_MODULE_ABI_V2},
    &Initialize,
    &ConfigurationChanged,
    &Shutdown};

} // namespace
} // namespace BetterEndfieldNext::CameraModule

BE_EXPORT const BE_ModuleApiV2* BE_CALL BetterEndfieldNext_GetModuleApiV2() {
    return &BetterEndfieldNext::CameraModule::kApi;
}

#if defined(__ANDROID__)
namespace betterendfieldnext {
bool AndroidGlobalFov(bool enabled, float fov) {
    using namespace BetterEndfieldNext::CameraModule;
    if (!g_android_global_fov_ready.load(std::memory_order_acquire) || !std::isfinite(fov) || fov < 5.0f || fov > 150.0f)
        return false;
    // The Cinemachine hook consumes atomics on Unity's thread; JNI does not touch Unity state.
    g_global_fov.store(fov, std::memory_order_release);
    g_global_fov_enabled.store(enabled, std::memory_order_release);
    return true;
}
void AndroidCameraValues(float speed, float fov) {
    using namespace BetterEndfieldNext;
    using namespace BetterEndfieldNext::CameraModule;
    if (std::isfinite(speed)) g_movement_speed.store(std::clamp(speed, 0.2f, 60.0f));
    if (std::isfinite(fov)) {
        fov = std::clamp(fov, 20.0f, 120.0f);
        g_field_of_view.store(fov);
        g_android_fov_request.store(fov);
    }
}
bool AndroidMmdCommand(unsigned type, int argument, double value, const std::string& text) {
    using namespace BetterEndfieldNext;
    using namespace BetterEndfieldNext::CameraModule;
    const bool camera_tool = type >= 8 && type <= 14;
    if ((!g_mmd_enabled.load() && !(camera_tool && g_free_camera_enabled.load())) ||
        type == 0 || type > 15 || !std::isfinite(value) ||
        text.size() >= MmdOverlayProtocol::kTextCapacity ||
        (type == 6 && !text.empty() && !MmdLibrary::PlainFolderName(text))) return false;
    MmdOverlayProtocol::Command command;
    command.type = type; command.argument = argument; command.value = value;
    std::memcpy(command.text, text.c_str(), text.size() + 1);
    std::lock_guard lock(Mmd::android_mutex);
    if (Mmd::android_commands.size() >= MmdOverlayProtocol::kCommandCapacity) return false;
    Mmd::android_commands.push_back(command);
    return true;
}
std::string AndroidMmdStatus() {
    using namespace BetterEndfieldNext;
    using namespace BetterEndfieldNext::CameraModule;
    std::lock_guard lock(Mmd::android_mutex);
    return Mmd::android_status;
}
std::string AndroidCameraValuesStatus() {
    using namespace BetterEndfieldNext::CameraModule;
    return "camera.speed=" + std::to_string(g_movement_speed.load()) + "\n" +
        "camera.fov=" + std::to_string(g_field_of_view.load()) + "\n" +
        "camera.global_fov_ready=" + (g_android_global_fov_ready.load(std::memory_order_acquire) ? "1\n" : "0\n") +
        "camera.global_fov_enabled=" + (g_global_fov_enabled.load() ? "1\n" : "0\n") +
        "camera.global_fov=" + std::to_string(g_global_fov.load()) + "\n";
}
}
#endif

#undef BE_LOG_ENABLED
#undef BE_LOG
