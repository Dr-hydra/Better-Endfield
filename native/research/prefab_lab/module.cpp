// Opt-in BE test module. No model registry, GUI or installed game writes.
#include <BetterEndfieldNext/ModuleApi.h>
#include "catalog.h"
#include "bem.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <future>
#include <mutex>
#include <thread>
#include <dxgi1_4.h>
#include <psapi.h>
#include <wrl/client.h>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace {
using namespace prefab_lab;
constexpr char Id[] = "betterendfieldnext.prefab_lab";
constexpr char Core[] = "UnityEngine.CoreModule.dll";
constexpr char BundleApi[] = "UnityEngine.AssetBundleModule.dll";
constexpr char Common[] = "Common.Beyond.dll";
constexpr char Runtime[] = "Beyond.Resource.Runtime";
constexpr char Proxy[] = "BundleLoader.AssetProxy";
const BE_HostApiV1* host{};
Catalog catalog;
std::atomic_bool active{};
std::atomic_bool observed{};
std::atomic_bool sawObject{}, offThread{};
std::atomic_uint otherModels{};
std::mutex logMutex;
fs::path logfile;
thread_local bool entering{};

void Log(const std::string& message) noexcept {
    try {
        if (host && host->log) host->log(host->context, Id, message.c_str());
        std::lock_guard lock(logMutex);
        if (logfile.empty()) return;
        SYSTEMTIME t{};
        GetLocalTime(&t);
        char timestamp[64];
        std::snprintf(timestamp, sizeof(timestamp), "%04u-%02u-%02u %02u:%02u:%02u.%03u [%lu] ",
            t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, GetCurrentProcessId());
        std::ofstream(logfile, std::ios::binary | std::ios::app) << timestamp << message << "\r\n";
    } catch (...) {}
}

struct Method {
    BE_MethodDescriptorV1 descriptor;
    BE_ResolvedMethodV1 found{};
    bool Resolve() {
        found = {};
        return host->resolve_method(host->context, &descriptor, &found) == BE_Result_Ok &&
            found.method_info && found.method_pointer;
    }
    void* Call(void* self, void* arg=nullptr, void* second=nullptr, bool* failed=nullptr) const {
        if (!found.method_info) return nullptr;
        void* exception = nullptr;
        void* params[]{arg, second};
        void* result = host->runtime_invoke(host->context, found.method_info, self,
            descriptor.parameter_count ? params : nullptr, &exception);
        if (failed) *failed = exception != nullptr;
        return exception ? nullptr : result;
    }
};

Method loadFile{{BundleApi, "UnityEngine", "AssetBundle", "LoadFromFile", "System.String", "UnityEngine.AssetBundle", 1}};
Method loadById{{BundleApi, "UnityEngine", "AssetBundle", "LoadAsset", "System.Int64|System.Type", "UnityEngine.Object", 2}};
Method loadByPath{{BundleApi, "UnityEngine", "AssetBundle", "LoadAsset", "System.String|System.Type", "UnityEngine.Object", 2}};
Method unload{{BundleApi, "UnityEngine", "AssetBundle", "Unload", "System.Boolean", "System.Void", 1}};
Method mainThread{{Core, "UnityEngine", "Object", "CurrentThreadIsMainThread", nullptr, "System.Boolean", 0}};
Method alive{{Core, "UnityEngine", "Object", "op_Implicit", "UnityEngine.Object", "System.Boolean", 1}};
Method finish{{Common, Runtime, Proxy, "_FinishWithAsset", "UnityEngine.Object", "System.Void", 1}};
Method objectType{{"mscorlib.dll", "System", "Object", "GetType", nullptr, "System.Type", 0}};
Method objectName{{Core, "UnityEngine", "Object", "get_name", nullptr, "System.String", 0}};
Method rootTransform{{Core, "UnityEngine", "GameObject", "get_transform", nullptr, "UnityEngine.Transform", 0}};
Method findTransform{{Core, "UnityEngine", "Transform", "Find", "System.String", "UnityEngine.Transform", 1}};
Method component{{Core, "UnityEngine", "Component", "GetComponent", "System.Type", "UnityEngine.Component", 1}};
Method sharedMesh{{Core, "UnityEngine", "SkinnedMeshRenderer", "get_sharedMesh", nullptr, "UnityEngine.Mesh", 0}};
Method vertexCount{{Core, "UnityEngine", "Mesh", "get_vertexCount", nullptr, "System.Int32", 0}};
BE_ResolvedClassV1 gameObject{}, renderer{}, cloth{};
BE_ResolvedFieldV1 storedAsset{};
using ObjectClassFn = void* (BE_CALL*)(void*);
ObjectClassFn objectClass{};
using FinishFn = void (__fastcall*)(void*, void*, void*);
FinishFn nextFinish{};

struct Guard {
    Guard() { entering = true; }
    ~Guard() { entering = false; }
};

bool True(void* boxed) {
    auto* value = boxed ? static_cast<const bool*>(host->object_unbox(host->context, boxed)) : nullptr;
    return value && *value;
}

bool IsPrefab(void* obj) {
    if (!obj) return false;
    return objectClass ? objectClass(obj) == gameObject.class_info : objectType.Call(obj) == gameObject.type_object;
}

bool Live(void* obj) {
    return obj && (!alive.found.method_info || True(alive.Call(nullptr, obj)));
}

std::string_view Name(void* asset, char (&buf)[192]) {
    void* text = objectName.Call(asset);
    const int length = text ? host->copy_managed_string(host->context, text, buf, sizeof(buf)) : 0;
    if (length <= 0 || size_t(length) >= sizeof(buf)) return {};
    std::string_view name{buf, size_t(length)};
    constexpr std::string_view clone = "(Clone)";
    while (name.ends_with(clone)) {
        name.remove_suffix(clone.size());
        while (name.ends_with(' ')) name.remove_suffix(1);
    }
    return name;
}

void* Find(void* root, const std::string& path) {
    if (!root || path.empty()) return nullptr;
    void* value = host->string_new(host->context, path.c_str());
    return value ? findTransform.Call(root, value) : nullptr;
}

int Vertices(void* root, const Entry& entry) {
    if (!renderer.type_object || !root || entry.probe.empty()) return -1;
    void* node = Find(root, entry.probe);
    void* smr = node ? component.Call(node, renderer.type_object) : nullptr;
    void* mesh = smr ? sharedMesh.Call(smr) : nullptr;
    void* boxed = mesh ? vertexCount.Call(mesh) : nullptr;
    const auto* count = boxed ? static_cast<const int*>(host->object_unbox(host->context, boxed)) : nullptr;
    return count ? *count : -1;
}

// No diagnostic, including a missing method or changed vertex count, decides
// whether the game gets the new object.
void Inspect(const Entry& entry, void* asset, bool candidate) noexcept {
    try {
        void* root = rootTransform.Call(asset);
        const int count = Vertices(root, entry);
        const int expected = candidate ? entry.vertices : entry.originalVertices;
        std::string text = (candidate ? "candidate " : "source ") + entry.name +
            " vertices=" + std::to_string(count) + " expected=" + std::to_string(expected);
        if (count < 0) text += " unavailable";
        else if (expected >= 0 && count != expected) text += " mismatch";
        if (candidate && !entry.physics.empty()) {
            void* holder = Find(root, entry.physics);
            text += !holder ? " cloth-host=missing" : !cloth.type_object ? " cloth-host=present" :
                component.Call(holder, cloth.type_object) ? " cloth-component=present" : " cloth-component=missing";
        }
        Log(text);
    } catch (...) { Log("optional mesh inspection unavailable"); }
}

// The original proxy and all its dependencies stay owned by the game. Only
// our newly opened archive and temporary managed references are ours to free.
struct Transfer {
    void* bundle{};
    void* candidate{};
    uint32_t bundleRoot{}, assetRoot{};
    const Entry* entry{};
    bool submitted{};
    bool aliased{};

    void Release() noexcept {
        if (bundle) {
            // Once submitted the asset may already have live instances.
            bool discard = !submitted && !aliased;
            bool failed = false;
            unload.Call(bundle, &discard, nullptr, &failed);
            if (failed) Log("private bundle unload failed");
        }
        if (assetRoot) host->gchandle_free(host->context, assetRoot);
        if (bundleRoot) host->gchandle_free(host->context, bundleRoot);
    }

    ~Transfer() {
        Guard guard;
        Release();
    }
};

const Entry* Match(void* asset) {
    if (!IsPrefab(asset)) return nullptr;
    if (mainThread.found.method_info && !True(mainThread.Call(nullptr))) {
        if (!offThread.exchange(true)) Log("skipping non-main-thread GameObject delivery");
        return nullptr;
    }
    char buf[192];
    const auto name = Name(asset, buf);
    if (!sawObject.load() && !sawObject.exchange(true))
        Log(name.empty() ? "GameObject delivery active, name unavailable" : "GameObject delivery active");
    for (const auto& entry : catalog.entries)
        if (name == entry.name) return &entry;
    if (name.starts_with("chr_") && (name.ends_with("_postmodel") || name.ends_with("_uimodel")) &&
        otherModels.load() < 6 && otherModels.fetch_add(1) < 6) Log("other model " + std::string(name));
    return nullptr;
}

#include "lifecycle.inc"
#include "light.inc"

bool Prepare(Transfer& tx, void* original) {
    const auto& entry = *tx.entry;
    const auto fallback = [&](const std::string& reason) {
        Log("original fallback " + entry.name + " reason=" + reason);
        return false;
    };
    Inspect(entry, original, false);
    if (void* resident = watch::Shared(entry, original)) {
        tx.assetRoot = host->gchandle_new(host->context, resident, 0);
        if (tx.assetRoot) {
            tx.candidate = resident;
            Log("shared active prefab " + entry.name);
            Inspect(entry, resident, true);
            return true;
        }
    }
    if (entry.file.written && !entry.file.Current()) Log("private archive stamp changed " + entry.name);
    void* path = host->string_new(host->context, entry.filename.c_str());
    if (!path) return fallback("path");
    const auto start = GetTickCount64();
    Log("private open " + entry.name + " " + entry.bundle);
    bool failed = false;
    void* archive = loadFile.Call(nullptr, path, nullptr, &failed);
    if (!Live(archive)) return fallback(failed ? "LoadFromFile-exception" : "LoadFromFile-empty");
    tx.bundle = archive;
    tx.bundleRoot = host->gchandle_new(host->context, archive, 0);
    if (!tx.bundleRoot) return fallback("bundle-root");

    int64_t id = entry.assetId;
    bool byPath = false;
    if (id && loadById.found.method_info)
        tx.candidate = loadById.Call(archive, &id, gameObject.type_object, &failed);
    if (!tx.candidate && !entry.assetPath.empty() && loadByPath.found.method_info) {
        byPath = true;
        void* key = host->string_new(host->context, entry.assetPath.c_str());
        if (key) tx.candidate = loadByPath.Call(archive, key, gameObject.type_object, &failed);
    }
    if (!tx.candidate) return fallback(failed ? "LoadAsset-exception" : "LoadAsset-empty");
    tx.aliased = tx.candidate == original;
    if (tx.aliased || !IsPrefab(tx.candidate) || !Live(tx.candidate))
        return fallback("unexpected-object");
    tx.assetRoot = host->gchandle_new(host->context, tx.candidate, 0);
    if (!tx.assetRoot) return fallback("prefab-root");
    char name[192];
    if (Name(tx.candidate, name) != entry.name) return fallback("unexpected-prefab-name");
    if (entry.light) {
        try { light::Bind(entry, tx.candidate); }
        catch (const std::exception& ex) { return fallback(std::string("light: ") + ex.what()); }
    }
    Log("loaded " + entry.name + (byPath ? " lookup=path" : " lookup=id") +
        " load-ms=" + std::to_string(GetTickCount64() - start));
    Inspect(entry, tx.candidate, true);
    return true;
}

// Inspect the incoming GameObject before the manager stores it or invokes any
// completion callbacks. Never write to a proxy field or replay a completion.
void __fastcall Finish(void* self, void* asset, void* info) {
    const Entry* entry = nullptr;
    if (active.load() && self && asset && !entering) {
        Guard guard;
        try {
            if (!observed.load() && !observed.exchange(true)) Log("asset delivery active");
            entry = Match(asset);
        } catch (...) { Log("asset lookup failed, original fallback"); }
    }
    if (!entry) {
        nextFinish(self, asset, info);
        return;
    }
    Transfer tx;
    tx.entry = entry;
    {
        Guard guard;
        try { tx.submitted = Prepare(tx, asset); }
        catch (...) { Log("private load failed, original fallback"); }
    }

    // Allow the game's own completion callbacks to deliver other prefabs.
    nextFinish(self, tx.submitted ? tx.candidate : asset, info);
    if (!tx.submitted) return;
    try {
        const char* state = "unavailable";
        bool accepted = false;
        if (storedAsset.field_info) {
            void* stored = host->field_get_value_object(host->context, storedAsset.field_info, self);
            accepted = stored == tx.candidate;
            state = stored == tx.candidate ? "replacement" : stored == asset ? "original" : stored ? "other" : "empty";
        }
        Log("handoff " + entry->name + " stored=" + state);
        watch::Published(*entry, self, asset, tx.candidate, accepted);
    } catch (...) { Log("handoff readback unavailable"); }
}

bool ResolveDelivery() {
    if (host->resolve_class(host->context, Core, "UnityEngine", "GameObject", &gameObject) != BE_Result_Ok ||
        !gameObject.type_object) return false;
    for (Method* method : {&finish, &loadFile, &unload, &objectName}) {
        if (!method->Resolve()) {
            Log(std::string("missing contract ") + method->descriptor.method_name);
            return false;
        }
    }
    loadById.Resolve();
    loadByPath.Resolve();
    if (!loadById.found.method_info && !loadByPath.found.method_info) return false;
    auto game = GetModuleHandleW(L"GameAssembly.dll");
    objectClass = game && gameObject.class_info ?
        reinterpret_cast<ObjectClassFn>(GetProcAddress(game, "il2cpp_object_get_class")) : nullptr;
    if (!objectClass && !objectType.Resolve()) return false;
    renderer = {};
    host->resolve_class(host->context, Core, "UnityEngine", "SkinnedMeshRenderer", &renderer);
    for (Method* method : {&rootTransform, &findTransform, &component, &sharedMesh, &vertexCount})
        method->Resolve();
    mainThread.Resolve();
    alive.Resolve();
    cloth = {};
    host->resolve_class(host->context, "BeyondDynamicBone.dll", "BeyondDynamicBone", "BeyondBoneCloth", &cloth);
    storedAsset = {};
    if (host->resolve_field && host->field_get_value_object) {
        const BE_FieldDescriptorV1 field{Common, Runtime, Proxy, "m_asset", "UnityEngine.Object"};
        if (host->resolve_field(host->context, &field, &storedAsset) != BE_Result_Ok) storedAsset = {};
    }
    return true;
}

BE_Result BE_CALL Init(const BE_HostApiV1* api) {
    if (!api || api->abi_version != BETTER_ENDFIELD_NEXT_MODULE_ABI_V1 ||
        !api->resolve_method || !api->create_hook || !api->release_module_hooks ||
        !api->copy_managed_string || !api->string_new || !api->runtime_invoke ||
        !api->resolve_class || !api->object_unbox || !api->gchandle_new || !api->gchandle_free) return BE_Result_InvalidArgument;
    if (active.load()) return BE_Result_Conflict;
    host = api;
    try {
        std::array<wchar_t, 32768> path{};
        const auto size = GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), path.data(), DWORD(path.size()));
        if (!size || size >= path.size()) return BE_Result_NotFound;
        const auto root = fs::path(path.data()).parent_path().parent_path();
        logfile = root / L"logs" / L"PrefabLab.log";
        catalog = {};
        catalog.Read(root / L"PrefabLab");
        for (const auto& note : catalog.notes) Log(note);
        observed = false;
        sawObject = false;
        offThread = false;
        otherModels = 0;
        if (!ResolveDelivery()) {
            Log("memory-swap disabled, incomplete delivery API");
            return BE_Result_ContractMismatch;
        }
        if (host->create_hook(host->context, Id, finish.found.method_pointer, reinterpret_cast<void*>(&Finish),
                              reinterpret_cast<void**>(&nextFinish)) != BE_Result_Ok || !nextFinish) {
            host->release_module_hooks(host->context, Id);
            Log("asset delivery entry unavailable, passing through");
            return BE_Result_Failed;
        }
        watch::Start();
        const auto lightCount = std::count_if(catalog.entries.begin(), catalog.entries.end(),
            [](const auto& e) { return e.light.has_value(); });
        if (lightCount) light::Resolve();
        Log("memory-swap v5 ready routes=" + std::to_string(catalog.entries.size()) +
            " light=" + std::to_string(lightCount) +
            (storedAsset.field_info ? " readback=enabled" : " readback=unavailable") +
            (mainThread.found.method_info ? " thread-check=enabled" : " thread-check=unavailable"));
        active = true;
        return BE_Result_Ok;
    } catch (const std::exception& e) {
        Log(std::string("disabled: ") + e.what());
        host->release_module_hooks(host->context, Id);
        return BE_Result_Failed;
    }
}

void BE_CALL Shutdown() {
    if (active.exchange(false) && host) {
        host->release_module_hooks(host->context, Id);
        watch::Stop();
    }
}
const BE_ModuleApiV1 module{{Id, "Prefab Lab", "0.5.0", BETTER_ENDFIELD_NEXT_MODULE_ABI_V1},
                            Init, nullptr, Shutdown};
}

BE_EXPORT const BE_ModuleApiV1* BE_CALL BetterEndfieldNext_GetModuleApiV1() { return &module; }
