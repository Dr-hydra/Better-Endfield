#include <BetterEndfieldNext/ModuleApi.h>

#include <Windows.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace {

constexpr char kId[] = "betterendfieldnext.face-probe";
constexpr char kUnity[] = "UnityEngine.CoreModule.dll";
constexpr char kGame[] = "Gameplay.Beyond.dll";
constexpr char kMorphNamespace[] = "Beyond.Gameplay.Core";
constexpr char kMorphClass[] = "SkeletalMorphCore";
constexpr char kFacePath[] =
    "Root/Bip001/Bip001_Pelvis/Bip001_Spine/Bip001_Spine1/Bip001_Spine2/Bip001_Neck/Bip001_Head/face_Head";
constexpr std::array kBonePaths{
    "faceMdJawDnJoint", "lipMupJoint", "lipMdnJoint", "eyeLidLf01Joint", "eyeLidRt01Joint",
    "eyeLfJoint/faceLfIrisJoint", "eyeRtJoint/faceRtIrisJoint",
};

struct Method {
    BE_MethodDescriptorV1 descriptor;
    BE_ResolvedMethodV1 resolved{};
};

Method g_update{{kGame, kMorphNamespace, kMorphClass, "Update", "System.Single", "System.Void", 1}};
Method g_lip{{kGame, kMorphNamespace, kMorphClass, "EvaluateMorphLipSync", "System.Single", "System.Void", 1}};
Method g_track{{kGame, "Beyond.Gameplay.View.LipSync", "LipSyncTrack", "Evaluate",
    "System.Single|Unity.Collections.NativeArray<System.Single>|System.Single&|Unity.Collections.NativeArray<System.Single>",
    "System.Boolean", 4}};
Method g_ui_tick{{kGame, "Beyond.Gameplay.View", "CharUIModelMono", "Tick", "System.Single", "System.Void", 1}};
Method g_set_weight{{kUnity, "UnityEngine", "SkinnedMeshRenderer", "SetBlendShapeWeight", "System.Int32|System.Single", "System.Void", 2}};
Method g_get_mesh{{kUnity, "UnityEngine", "SkinnedMeshRenderer", "get_sharedMesh", nullptr, "UnityEngine.Mesh", 0}};
Method g_shape_count{{kUnity, "UnityEngine", "Mesh", "get_blendShapeCount", nullptr, "System.Int32", 0}};
Method g_shape_name{{kUnity, "UnityEngine", "Mesh", "GetBlendShapeName", "System.Int32", "System.String", 1}};
Method g_component_transform{{kUnity, "UnityEngine", "Component", "get_transform", nullptr, "UnityEngine.Transform", 0}};
Method g_component_object{{kUnity, "UnityEngine", "Component", "get_gameObject", nullptr, "UnityEngine.GameObject", 0}};
Method g_is_active{{kUnity, "UnityEngine", "GameObject", "get_activeInHierarchy", nullptr, "System.Boolean", 0}};
Method g_parent{{kUnity, "UnityEngine", "Transform", "get_parent", nullptr, "UnityEngine.Transform", 0}};
Method g_find{{kUnity, "UnityEngine", "Transform", "Find", "System.String", "UnityEngine.Transform", 1}};
Method g_position{{kUnity, "UnityEngine", "Transform", "get_localPosition", nullptr, "UnityEngine.Vector3", 0}};
Method g_rotation{{kUnity, "UnityEngine", "Transform", "get_localRotation", nullptr, "UnityEngine.Quaternion", 0}};
Method g_name{{kUnity, "UnityEngine", "Object", "get_name", nullptr, "System.String", 0}};
Method g_id{{kUnity, "UnityEngine", "Object", "GetInstanceID", nullptr, "System.Int32", 0}};
BE_ResolvedFieldV1 g_base_animator{}, g_animator{};

const BE_HostApiV2* g_host = nullptr;
std::atomic_bool g_enabled{false};

using MorphFn = void(__fastcall*)(void*, float, const void*);
using SetWeightFn = void(__fastcall*)(void*, int32_t, float, const void*);
// On Windows x64, IL2CPP passes each 16-byte NativeArray<float> by address.
struct NativeFloatArray {
    const float* data;
    int32_t length;
    int32_t allocator;
};
static_assert(sizeof(NativeFloatArray) == 16);
using TrackFn = bool(__fastcall*)(void*, float, const NativeFloatArray*, float*, const NativeFloatArray*, const void*);
MorphFn g_next_update = nullptr, g_next_lip = nullptr;
MorphFn g_next_ui_tick = nullptr;
TrackFn g_next_track = nullptr;
SetWeightFn g_next_set_weight = nullptr;

void Log(const std::string& message) {
    g_host->log(g_host->context, kId, BE_Log_Info, message.c_str());
}

bool Resolve(Method& method) {
    return g_host->resolve_method(g_host->context, &method.descriptor, &method.resolved) == BE_Result_Ok &&
        method.resolved.method_info;
}

void* Invoke(const Method& method, void* self, void** args = nullptr) {
    if (!self || !method.resolved.method_info) return nullptr;
    void* exception = nullptr;
    void* result = g_host->runtime_invoke(g_host->context, method.resolved.method_info, self, args, &exception);
    return exception ? nullptr : result;
}

template<class T> bool Value(const Method& method, void* self, T& value, void** args = nullptr) {
    void* boxed = Invoke(method, self, args);
    void* data = boxed ? g_host->object_unbox(g_host->context, boxed) : nullptr;
    if (!data) return false;
    std::memcpy(&value, data, sizeof(T));
    return true;
}

std::string ReadString(void* str) {
    if (!str) return {};
    std::array<char, 768> bytes{};
    const int count = g_host->copy_managed_string(g_host->context, str, bytes.data(), bytes.size());
    return count > 0 && static_cast<size_t>(count) < bytes.size() ? std::string(bytes.data(), count) : std::string{};
}

std::string ObjectName(void* object) { return ReadString(Invoke(g_name, object)); }

void* Animator(void* core, const BE_ResolvedFieldV1& field) {
    return field.field_info ? g_host->field_get_value_object(g_host->context, field.field_info, core) : nullptr;
}

std::string_view Scene(std::string_view name) {
    const auto matches = [&](std::string_view resource) {
        return name == resource || (name.starts_with(resource) && name.substr(resource.size()).starts_with("(Clone)"));
    };
    if (matches("chr_0040_sweetpie_postmodel")) return "World";
    if (matches("chr_0040_sweetpie_uimodel")) return "UI";
    return {};
}

struct Receiver {
    void* root = nullptr;
    std::string_view scene;
    int32_t id = 0;
};

Receiver FindReceiver(void* animator) {
    void* transform = Invoke(g_component_transform, animator);
    for (int depth = 0; transform && depth < 24; ++depth) {
        const auto scene = Scene(ObjectName(transform));
        if (!scene.empty()) {
            int32_t id = 0;
            if (Value(g_id, transform, id) && id) return {transform, scene, id};
            return {};
        }
        transform = Invoke(g_parent, transform);
    }
    return {};
}

struct BonePose {
    std::array<float, 3> position{};
    std::array<float, 4> rotation{};
    bool known = false;
};

struct Shape {
    std::string name;
    float last_weight = 0.f;
    uint64_t log_at = 0;
};

struct FaceState {
    uint64_t next_sample = 0, next_summary = 0, next_vowels = 0;
    unsigned updates = 0, writes = 0, nonzero = 0, lip_evaluations = 0;
    unsigned ui_ticks = 0, track_evaluations = 0;
    bool vowels_active = false;
    unsigned bone_nodes = 0;
    std::array<BonePose, kBonePaths.size()> poses{};
    std::unordered_map<uint64_t, std::unordered_map<int32_t, Shape>> renderer_meshes;
};

thread_local std::unordered_map<int32_t, FaceState> g_faces;
thread_local std::unordered_map<int32_t, uint64_t> g_unmatched;
struct Observation {
    Receiver receiver;
    FaceState* face = nullptr;
};
thread_local Observation* g_observation = nullptr;
thread_local Observation* g_lip_observation = nullptr;

std::string Prefix(const Receiver& receiver) {
    return "scene=" + std::string(receiver.scene) + " actor=" + std::to_string(receiver.id);
}

void* Find(void* parent, const char* path) {
    if (!parent) return nullptr;
    void* name = g_host->string_new(g_host->context, path);
    if (!name) return nullptr;
    void* args[]{name};
    return Invoke(g_find, parent, args);
}

void SampleBones(const Observation& observation, uint64_t now) {
    auto& face = *observation.face;
    if (now < face.next_sample) return;
    face.next_sample = now + 40;
    void* head = Find(observation.receiver.root, kFacePath);
    if (!head) return;
    face.bone_nodes = 0;
    for (size_t i = 0; i < kBonePaths.size(); ++i) {
        void* transform = Find(head, kBonePaths[i]);
        BonePose pose;
        if (!Value(g_position, transform, pose.position) || !Value(g_rotation, transform, pose.rotation)) continue;
        ++face.bone_nodes;
        auto& last = face.poses[i];
        float distance = 0, dot = 0;
        for (size_t j = 0; j < pose.position.size(); ++j) {
            const float delta = pose.position[j] - last.position[j];
            distance += delta * delta;
        }
        for (size_t j = 0; j < pose.rotation.size(); ++j) dot += pose.rotation[j] * last.rotation[j];
        const bool first = !last.known;
        if (!first && distance < 2.5e-9f && std::abs(dot) > 0.9999985f) continue;
        pose.known = true;
        last = pose;
        Log("bone " + Prefix(observation.receiver) + " tick=" + std::to_string(now) +
            " name=" + kBonePaths[i] + " motion=" + (first ? "baseline" : "changed") +
            " pos=" + std::to_string(pose.position[0]) + "," + std::to_string(pose.position[1]) + "," +
            std::to_string(pose.position[2]) + " rot=" + std::to_string(pose.rotation[0]) + "," +
            std::to_string(pose.rotation[1]) + "," + std::to_string(pose.rotation[2]) + "," +
            std::to_string(pose.rotation[3]));
    }
}

void ObserveWeight(void* renderer, int32_t index, float weight) {
    auto& observation = *g_observation;
    auto& face = *observation.face;
    ++face.writes;
    if (!std::isfinite(weight)) return;
    if (std::abs(weight) > 0.01f) ++face.nonzero;

    void* mesh = Invoke(g_get_mesh, renderer);
    int32_t mesh_id = 0, renderer_id = 0;
    if (!Value(g_id, mesh, mesh_id) || !mesh_id || !Value(g_id, renderer, renderer_id) || !renderer_id) return;
    if (face.renderer_meshes.size() > 32) face.renderer_meshes.clear();
    const auto pair_id = (static_cast<uint64_t>(static_cast<uint32_t>(renderer_id)) << 32) |
        static_cast<uint32_t>(mesh_id);
    auto& shapes = face.renderer_meshes[pair_id];
    auto found = shapes.find(index);
    const bool first = found == shapes.end();
    if (first) {
        int32_t count = 0;
        if (index < 0 || !Value(g_shape_count, mesh, count) || index >= count) {
            shapes.emplace(index, Shape{});
            Log("blendshape unresolved " + Prefix(observation.receiver) + " mesh=" + ObjectName(mesh) +
                " mesh_id=" + std::to_string(mesh_id) + " index=" + std::to_string(index) +
                " count=" + std::to_string(count));
            return;
        }
        void* args[]{&index};
        found = shapes.emplace(index, Shape{ReadString(Invoke(g_shape_name, mesh, args))}).first;
    }
    auto& shape = found->second;
    if (shape.name.empty()) return;
    const auto now = GetTickCount64();
    const bool crossed_zero = (std::abs(weight) > 0.01f) != (std::abs(shape.last_weight) > 0.01f);
    if (!first && !crossed_zero && (now < shape.log_at || std::abs(weight - shape.last_weight) < 0.1f)) return;
    shape.last_weight = weight;
    shape.log_at = now + 40;
    Log("blendshape " + Prefix(observation.receiver) + " tick=" + std::to_string(now) +
        " renderer=" + ObjectName(renderer) + " renderer_id=" + std::to_string(renderer_id) +
        " mesh=" + ObjectName(mesh) + " mesh_id=" + std::to_string(mesh_id) +
        " index=" + std::to_string(index) + " name=" + shape.name + " weight=" + std::to_string(weight));
}

void __fastcall SetWeight(void* renderer, int32_t index, float weight, const void* method) {
    if (g_observation && g_enabled.load(std::memory_order_relaxed)) {
        try { ObserveWeight(renderer, index, weight); } catch (...) {}
    }
    g_next_set_weight(renderer, index, weight, method);
}

Observation ObserveCore(void* core, uint64_t now) {
    for (const auto* field : {&g_base_animator, &g_animator}) {
        void* animator = Animator(core, *field);
        int32_t animator_id = 0;
        if (!Value(g_id, animator, animator_id) || !animator_id) continue;
        const auto unmatched = g_unmatched.find(animator_id);
        if (unmatched != g_unmatched.end() && now < unmatched->second) continue;
        const auto receiver = FindReceiver(animator);
        if (!receiver.root) {
            if (g_unmatched.size() > 1024) g_unmatched.clear();
            g_unmatched[animator_id] = now + 3000;
            continue;
        }
        bool active = false;
        if (!Value(g_is_active, Invoke(g_component_object, receiver.root), active) || !active) continue;
        if (g_faces.size() > 32 && !g_observation && !g_lip_observation) g_faces.clear();
        return {receiver, &g_faces[receiver.id]};
    }
    return {};
}

void __fastcall EvaluateLip(void* core, float delta, const void* method) {
    if (!g_enabled.load(std::memory_order_acquire)) {
        g_next_lip(core, delta, method);
        return;
    }
    Observation observation;
    try { observation = ObserveCore(core, GetTickCount64()); } catch (...) {}
    if (observation.face) ++observation.face->lip_evaluations;
    auto* previous = std::exchange(g_lip_observation, observation.face ? &observation : nullptr);
    g_next_lip(core, delta, method);
    g_lip_observation = previous;
}

bool __fastcall EvaluateTrack(void* track, float time, const NativeFloatArray* weights, float* total,
    const NativeFloatArray* expressions, const void* method) {
    const bool evaluated = g_next_track(track, time, weights, total, expressions, method);
    if (!g_lip_observation || !g_enabled.load(std::memory_order_relaxed)) return evaluated;
    auto& observation = *g_lip_observation;
    auto& face = *observation.face;
    ++face.track_evaluations;
    if (!evaluated || !weights || !weights->data || weights->length < 5) return evaluated;
    const float* w = weights->data;
    bool active = false;
    for (size_t i = 0; i < 5; ++i) {
        if (!std::isfinite(w[i])) return evaluated;
        active |= std::abs(w[i]) > 0.001f;
    }
    const auto now = GetTickCount64();
    if (active == face.vowels_active && now < face.next_vowels) return evaluated;
    face.vowels_active = active;
    face.next_vowels = now + 40;
    try {
        Log("vowels " + Prefix(observation.receiver) + " tick=" + std::to_string(now) +
            " time=" + std::to_string(time) + " A=" + std::to_string(w[0]) +
            " I=" + std::to_string(w[1]) + " U=" + std::to_string(w[2]) +
            " E=" + std::to_string(w[3]) + " O=" + std::to_string(w[4]) +
            " total=" + std::to_string(total ? *total : 0.f));
    } catch (...) {}
    return evaluated;
}

void ReportActivity(const Observation& observation, uint64_t now) {
    auto& face = *observation.face;
    SampleBones(observation, now);
    if (now < face.next_summary) return;
    face.next_summary = now + 5000;
    Log("activity " + Prefix(observation.receiver) + " tick=" + std::to_string(now) +
        " updates=" + std::to_string(std::exchange(face.updates, 0)) +
        " ui_ticks=" + std::to_string(std::exchange(face.ui_ticks, 0)) +
        " lip_evaluations=" + std::to_string(std::exchange(face.lip_evaluations, 0)) +
        " track_evaluations=" + std::to_string(std::exchange(face.track_evaluations, 0)) +
        " blendshape_writes=" + std::to_string(std::exchange(face.writes, 0)) +
        " nonzero_writes=" + std::to_string(std::exchange(face.nonzero, 0)) +
        " sampled_bones=" + std::to_string(face.bone_nodes));
}

void __fastcall TickUI(void* model, float delta, const void* method) {
    g_next_ui_tick(model, delta, method);
    if (!g_enabled.load(std::memory_order_acquire)) return;
    try {
        const auto receiver = FindReceiver(model);
        if (receiver.scene != "UI") return;
        auto& face = g_faces[receiver.id];
        ++face.ui_ticks;
        ReportActivity({receiver, &face}, GetTickCount64());
    } catch (...) {}
}

void __fastcall Update(void* core, float delta, const void* method) {
    if (!g_enabled.load(std::memory_order_acquire)) {
        g_next_update(core, delta, method);
        return;
    }
    const auto now = GetTickCount64();
    Observation observation;
    try { observation = ObserveCore(core, now); } catch (...) {}
    auto* previous = std::exchange(g_observation, observation.face ? &observation : nullptr);
    g_next_update(core, delta, method);
    g_observation = previous;

    if (!observation.face) return;
    try {
        ++observation.face->updates;
        ReportActivity(observation, now);
    } catch (...) {}
}

bool Install(Method& method, void* detour, void** next) {
    return method.resolved.method_pointer &&
        g_host->create_hook(g_host->context, kId, method.resolved.method_pointer, detour, next) == BE_Result_Ok && *next;
}

BE_Result BE_CALL Initialize(const BE_HostApiV2* host) {
    if (!host || host->abi_version != BETTER_ENDFIELD_NEXT_MODULE_ABI_V2 ||
        !host->log || !host->resolve_method || !host->resolve_field || !host->runtime_invoke ||
        !host->object_unbox || !host->field_get_value_object || !host->copy_managed_string ||
        !host->string_new || !host->create_hook || !host->release_module_hooks) return BE_Result_InvalidArgument;
    g_host = host;
    for (auto* method : {&g_update, &g_set_weight, &g_get_mesh, &g_shape_count, &g_shape_name,
        &g_component_transform, &g_component_object, &g_is_active, &g_parent, &g_find, &g_position,
        &g_rotation, &g_name, &g_id}) {
        if (Resolve(*method)) continue;
        Log(std::string("contract unavailable ") + method->descriptor.method_name);
        return BE_Result_ContractMismatch;
    }
    const BE_FieldDescriptorV1 base{kGame, kMorphNamespace, kMorphClass, "m_baseAnimator", "UnityEngine.Animator"};
    const BE_FieldDescriptorV1 face{kGame, kMorphNamespace, kMorphClass, "m_animator", "UnityEngine.Animator"};
    host->resolve_field(host->context, &base, &g_base_animator);
    host->resolve_field(host->context, &face, &g_animator);
    if (!g_base_animator.field_info && !g_animator.field_info) {
        Log("SkeletalMorphCore animator fields unavailable");
        return BE_Result_ContractMismatch;
    }
    if (!Install(g_set_weight, reinterpret_cast<void*>(&SetWeight), reinterpret_cast<void**>(&g_next_set_weight)) ||
        !Install(g_update, reinterpret_cast<void*>(&Update), reinterpret_cast<void**>(&g_next_update))) {
        host->release_module_hooks(host->context, kId);
        Log("required hook installation failed");
        return BE_Result_Failed;
    }
    const bool lip = Resolve(g_lip) &&
        Install(g_lip, reinterpret_cast<void*>(&EvaluateLip), reinterpret_cast<void**>(&g_next_lip));
    bool track_resolved = lip && Resolve(g_track);
    if (lip && !track_resolved) {
        g_track.descriptor.parameter_types =
            "System.Single|Unity.Collections.NativeArray`1<System.Single>|System.Single&|Unity.Collections.NativeArray`1<System.Single>";
        track_resolved = Resolve(g_track);
    }
    const bool track = track_resolved &&
        Install(g_track, reinterpret_cast<void*>(&EvaluateTrack), reinterpret_cast<void**>(&g_next_track));
    const bool ui_tick = Resolve(g_ui_tick) &&
        Install(g_ui_tick, reinterpret_cast<void*>(&TickUI), reinterpret_cast<void**>(&g_next_ui_tick));
    g_enabled.store(true, std::memory_order_release);
    Log(std::string("ready character=chr_0040_sweetpie Update=1 SetBlendShapeWeight=1 EvaluateMorphLipSync=") +
        (lip ? "1" : "0") + " LipSyncTrack.Evaluate=" + (track ? "1" : "0") +
        " CharUIModelMono.Tick=" + (ui_tick ? "1" : "0"));
    return BE_Result_Ok;
}

BE_Result BE_CALL Configure(const char*) { return BE_Result_Ok; }

void BE_CALL Shutdown() {
    g_enabled.store(false, std::memory_order_release);
    g_host->release_module_hooks(g_host->context, kId);
}

const BE_ModuleApiV2 kApi{
    {kId, "Better Endfield Next Face Probe", "0.2.0", BETTER_ENDFIELD_NEXT_MODULE_ABI_V2},
    &Initialize, &Configure, &Shutdown,
};

}  // namespace

BE_EXPORT const BE_ModuleApiV2* BE_CALL BetterEndfieldNext_GetModuleApiV2() {
    return &kApi;
}
