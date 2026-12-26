// Observation only. The game owns release timing. The only durable managed
// handles are WeakReference wrappers for game proxies. No asset is pinned.
namespace watch {
constexpr char Managed[] = "mscorlib.dll";
constexpr char App[] = "Entry.Beyond.dll";
constexpr char Bone[] = "BeyondDynamicBone.dll";
Method update{{App, "Beyond", "GameApp", "Update", nullptr, "System.Void", 0}};
Method quit{{App, "Beyond", "GameApp", "OnApplicationQuit", nullptr, "System.Void", 0}};
Method clockSeconds{{Core, "UnityEngine", "Time", "get_realtimeSinceStartupAsDouble", nullptr, "System.Double", 0}};
Method instanceId{{Core, "UnityEngine", "Object", "GetInstanceID", nullptr, "System.Int32", 0}};
Method exists{{Core, "UnityEngine", "Object", "DoesObjectWithInstanceIDExist", "System.Int32", "System.Boolean", 1}};
Method fromId{{Core, "UnityEngine", "Object", "FindObjectFromInstanceID", "System.Int32", "UnityEngine.Object", 1}};
Method weakInit{{Managed, "System", "WeakReference", ".ctor", "System.Object", "System.Void", 1}};
Method weakTarget{{Managed, "System", "WeakReference", "get_Target", nullptr, "System.Object", 0}};
Method getMaterials{{Core, "UnityEngine", "Renderer", "get_sharedMaterials", nullptr, "UnityEngine.Material[]", 0}};
Method getTexture{{Core, "UnityEngine", "Material", "GetTexture", "System.String", "UnityEngine.Texture", 1}};
Method arrayGet{{Managed, "System", "Array", "GetValue", "System.Int32", "System.Object", 1}};
Method arrayLength{{Managed, "System", "Array", "GetLength", "System.Int32", "System.Int32", 1}};
Method refCount{{Common, Runtime, Proxy, "RefCount", nullptr, "System.Int32", 0}};
Method waiting{{Common, Runtime, Proxy, "get_isWaitAssetUnloading", nullptr, "System.Boolean", 0}};
BE_ResolvedClassV1 weakRef{};
using Callback = void (__fastcall*)(void*,void*);
Callback nextUpdate{}, nextQuit{};
bool enabled{}, closing{}, scheduling{}, tickSeen{};
double nextCheck{};
double lastUpdate{};
double settledSample{};
unsigned serial{};
std::atomic_bool hasWork{};

// These numbers describe the entire game process. Neither API attributes
// allocations to a specific renderer. Only sample at lifecycle transitions.
void Memory(const char* phase) noexcept {
    try {
        using Microsoft::WRL::ComPtr;
        std::string line = std::string("memory ") + phase;
        PROCESS_MEMORY_COUNTERS_EX counters{};
        counters.cb = sizeof(counters);
        if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                 sizeof(counters))) {
            line += " private-MiB=" + std::to_string(counters.PrivateUsage >> 20) +
                " working-set-MiB=" + std::to_string(counters.WorkingSetSize >> 20);
        }
        UINT64 localBytes = 0;
        bool sampled = false;
        ComPtr<IDXGIFactory1> factory;
        if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
            for (UINT i=0; ; ++i) {
                ComPtr<IDXGIAdapter1> device;
                if (FAILED(factory->EnumAdapters1(i, &device))) break;
                ComPtr<IDXGIAdapter3> adapter;
                DXGI_QUERY_VIDEO_MEMORY_INFO info{};
                if (SUCCEEDED(device.As(&adapter)) &&
                    SUCCEEDED(adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
                    localBytes += info.CurrentUsage;
                    sampled = true;
                }
            }
        }
        Log(line + " gpu-local-MiB=" + (sampled ? std::to_string(localBytes >> 20) : "unavailable"));
    } catch (...) { Log("memory counters unavailable"); }
}

template<class T> bool Read(void* boxed, T& value) {
    auto* ptr = boxed ? static_cast<const T*>(host->object_unbox(host->context, boxed)) : nullptr;
    if (!ptr) return false;
    value = *ptr;
    return true;
}

double Now() {
    double t{};
    return Read(clockSeconds.Call(nullptr), t) && std::isfinite(t) ? t : GetTickCount64() * .001;
}

int IdOf(void* obj) {
    int id = 0;
    if (obj) Read(instanceId.Call(obj), id);
    return id;
}

bool Exists(int id) {
    // A missing result is not evidence of destruction.
    bool aliveNow = true;
    if (id) Read(exists.Call(nullptr, &id), aliveNow);
    return id && aliveNow;
}

void* Lookup(int id) {
    return id ? fromId.Call(nullptr, &id) : nullptr;
}

void* Element(void* array, int index) {
    return array && index >= 0 ? arrayGet.Call(array, &index) : nullptr;
}

void* RendererAt(void* root, const std::string& path) {
    void* node = Find(root, path);
    return node && renderer.type_object ? component.Call(node, renderer.type_object) : nullptr;
}

struct Held {
    void* value{};
    uint32_t handle{};
    Held() = default;
    Held(const Held&) = delete;
    Held& operator=(const Held&) = delete;
    Held(Held&& other) noexcept { std::swap(value, other.value); std::swap(handle, other.handle); }
    Held& operator=(Held&& other) noexcept {
        std::swap(value, other.value);
        std::swap(handle, other.handle);
        return *this;
    }
    void Reset() {
        if (handle) host->gchandle_free(host->context, handle);
        handle = 0;
        value = nullptr;
    }
    bool Pin(void* obj) {
        Reset();
        if (obj) handle = host->gchandle_new(host->context, obj, 1);
        if (handle) value = obj;
        return value != nullptr;
    }
    ~Held() { if (handle && !closing) Reset(); }
};

struct Generation {
    const Entry* route{};
    int original{};
    int prefab{};
    unsigned number{};
    std::vector<Held> proxies;
    std::vector<int> meshes, materials, textures;
    bool detached{};
    bool peerTracked{};
    int64_t lastRefs{-2};
    int lastWaiting{-2};
    double lastSample{};

    std::string Label() const {
        return route->name + " gen=" + std::to_string(number);
    }

    std::string Counts() const {
        return " prefab=" + std::to_string(prefab != 0) + " meshes=" + std::to_string(meshes.size()) +
               " materials=" + std::to_string(materials.size()) + " textures=" + std::to_string(textures.size());
    }
    bool Empty() const {
        return !prefab && meshes.empty() && materials.empty() && textures.empty();
    }
    void Measure() {
        if (!Exists(prefab)) prefab = 0;
        for (auto* ids : {&meshes, &materials, &textures})
            std::erase_if(*ids, [](int id) { return !Exists(id); });
    }
    void CollectIds(void* obj) {
        const auto add = [](std::vector<int>& ids,void* asset) {
            const auto id = IdOf(asset);
            if (id && std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
        };
        void* root = rootTransform.Call(obj);
        for (const auto& target : route->assets) {
            void* smr = RendererAt(root, target.renderer);
            if (!smr) continue;
            if (target.mesh) add(meshes, sharedMesh.Call(smr));
            if (target.materials.empty()) continue;
            void* array = getMaterials.Call(smr);
            for (const auto& slot : target.materials) {
                void* material = Element(array, slot.slot);
                if (!material) continue;
                add(materials, material);
                for (const auto& prop : slot.textures) {
                    void* key = host->string_new(host->context, prop.c_str());
                    if (key) add(textures, getTexture.Call(material, key));
                }
            }
        }
    }
};
std::vector<Generation> generations;
// Do not call into a torn-down managed domain during process detach if the
// game did not give the host a chance to shut down normally.
struct Detach { ~Detach() { closing = true; } } detach;

// Never resurrect a detached object or retain a whole archive just in case.
// A second consumer may share the same live model while its original, file
// and at least one existing game-owned proxy still agree.
void* Shared(const Entry& route, void* original) noexcept try {
    if (!enabled || closing || !weakRef.class_info || generations.empty() ||
        !route.file.Current() || (route.light && !route.light->package.Current())) return nullptr;
    const int id = IdOf(original);
    if (!id) return nullptr;
    for (const auto& g : generations) {
        if (g.route != &route || g.detached || g.original != id) continue;
        for (const auto& owner : g.proxies) {
            void* proxy = weakTarget.Call(owner.value);
            if (!proxy) continue;
            void* obj = host->field_get_value_object(host->context,storedAsset.field_info,proxy);
            if (obj == original || !IsPrefab(obj) || !Live(obj) || IdOf(obj) != g.prefab) continue;
            char name[192];
            if (Name(obj, name) == route.name) return obj;
        }
    }
    return nullptr;
} catch (...) { return nullptr; }

void Remember(const Entry& route, void* proxy, void* original, void* asset, bool accepted) {
    if (!enabled || closing || !asset) return;
    const auto id = IdOf(asset);
    if (!id) return;
    const auto now = Now();
    Generation record;
    record.route = &route;
    record.original = IdOf(original);
    record.prefab = id;
    record.lastSample = now;
    auto found = std::find_if(generations.begin(),generations.end(),[&](const auto& g) {
        return g.route == &route && g.prefab == id && !g.detached;
    });
    if (found != generations.end()) {
        if (!accepted) return;
        for (const auto& weak : found->proxies)
            if (weakTarget.Call(weak.value) == proxy) return;
    }
    if (accepted && weakRef.class_info) {
        Held owner;
        bool failed = false;
        if (owner.Pin(host->object_new(host->context, weakRef.class_info))) {
            weakInit.Call(owner.value, proxy, nullptr, &failed);
            if (!failed) record.proxies.push_back(std::move(owner));
        }
    }
    if (found != generations.end()) {
        if (!record.proxies.empty()) found->proxies.push_back(std::move(record.proxies.front()));
        return;
    }
    record.number = ++serial;
    record.CollectIds(asset);
    settledSample = now + 1.;
    Log("tracked " + record.Label() + record.Counts() +
        (record.proxies.empty() ? " proxy=unobserved" : " proxy=weak"));
    generations.push_back(std::move(record));
    hasWork = true;
}

void UpdateOwners(double now) {
    for (auto& g : generations) {
        if (g.detached) continue;
        const bool watched = !g.proxies.empty();
        int64_t refs=0;
        int queued=0;
        bool knowRefs=true, knowQueue=true;
        std::erase_if(g.proxies, [&](const Held& holder) {
            bool failed = false;
            void* owner = weakTarget.Call(holder.value, nullptr, nullptr, &failed);
            if (failed) { knowRefs=knowQueue=false; return false; }
            if (!owner) return true;
            void* current = host->field_get_value_object(host->context, storedAsset.field_info, owner);
            if (!current) return true;
            const int currentId = IdOf(current);
            if (currentId && currentId != g.prefab) return true;
            int count{};
            bool pending{};
            if (Read(refCount.Call(owner),count)) refs+=count;
            else knowRefs=false;
            if (Read(waiting.Call(owner),pending)) queued+=int(pending);
            else knowQueue=false;
            return false;
        });
        if (!g.proxies.empty() && Exists(g.prefab)) {
            if (!knowRefs) refs=-1;
            if (!knowQueue) queued=-1;
            if (refs!=g.lastRefs || queued!=g.lastWaiting) {
                Log("game owner " + g.Label() + " refs=" + std::to_string(refs) +
                    " queued=" + std::to_string(queued));
                g.lastRefs=refs;
                g.lastWaiting=queued;
            }
            continue;
        }
        if (!watched && Exists(g.prefab)) continue;
        g.proxies.clear();
        g.detached = true;
        g.Measure();
        g.lastSample = now;
        Log("retired " + g.Label() + g.Counts());
        settledSample=now+1.;
    }
}

// A UI generation can disappear while its surfaces are still in use in
// World (or vice versa). Keep following those IDs through the active peer
// instead of accumulating one retired entry per UI visit.
size_t ActivePeerTextures(const Generation& retired) {
    if (!retired.route->light || !retired.detached || retired.textures.empty()) return 0;
    return std::count_if(retired.textures.begin(),retired.textures.end(),[](int id) {
        return std::any_of(generations.begin(),generations.end(),[&](const Generation& other) {
            return !other.detached && other.prefab && !other.proxies.empty() &&
                std::find(other.textures.begin(),other.textures.end(),id)!=other.textures.end();
        });
    });
}

void ObserveRelease(double now) {
    // An unloaded proxy is not proof that the game has dropped its pooled clones.
    for (auto& g : generations) if (g.detached && now-g.lastSample >= 2.) {
        const auto before = g.Counts();
        g.Measure();
        g.lastSample = now;
        if (before!=g.Counts()) {
            Log("game release observed " + g.Label() + g.Counts() +
                " shared-active=" + std::to_string(ActivePeerTextures(g)));
            settledSample=now+1.;
        }
    }
    for (auto& g : generations) if (g.detached && !g.prefab && g.meshes.empty() &&
            g.materials.empty() && !g.textures.empty() && ActivePeerTextures(g)==g.textures.size()) {
        g.peerTracked=true;
    }
    std::erase_if(generations, [](const Generation& g) {
        if (g.peerTracked) {
            Log("tracking transferred " + g.Label() + " shared-active=" + std::to_string(g.textures.size()));
            return true;
        }
        if (!g.detached || !g.Empty()) return false;
        Log("released " + g.Label() + " observed-assets=0");
        return true;
    });
}


BE_ResolvedClassV1 transformType{};
bool IsClass(void* obj, const BE_ResolvedClassV1& type) {
    if (!obj || !type.type_object) return false;
    return objectClass && type.class_info ? objectClass(obj) == type.class_info :
        objectType.Call(obj) == type.type_object;
}
bool IsCloth(void* obj) { return IsClass(obj,cloth); }

#include "cloth.inc"

void Published(const Entry& route, void* proxy, void* original, void* asset, bool accepted) {
    if (!enabled || closing) return;
    if (!route.cloths.empty() && cloth.type_object && findAll.found.method_info && fromId.found.method_info) {
        discoverAt = Now() + 1.2;
        remainingScans = 2;
        hasWork = true;
    }
    if (exists.found.method_info) Remember(route,proxy,original,asset,accepted);
}

void __fastcall Update(void* self, void* info) {
    nextUpdate(self,info);
    if (!active.load() || !hasWork.load() || !enabled || closing || entering || scheduling) return;
    scheduling = true;
    try {
        Guard guard;
        const double now = Now();
        lastUpdate = now;
        if (!gameThread.load()) gameThread = GetCurrentThreadId();
        UpdateCloths(now);
        if (!tickSeen) { Log("watch update active"); tickSeen = true; }
        if (settledSample && now >= settledSample) {
            settledSample = 0;
            Memory("settled");
        }
        if (now >= nextCheck) {
            nextCheck = now + .5;
            UpdateOwners(now);
            ObserveRelease(now);
        }
        hasWork = settledSample || remainingScans || !instances.empty() || !generations.empty();
    } catch (...) { Log("optional observation tick failed"); }
    scheduling = false;
}

void Stop() {
    if (closing) return;
    closing = true;
    hasWork = false;
    gameThread = 0;
    for (auto& instance : instances) instance.Flush(lastUpdate,true);
    for (auto& g : generations) {
        for (auto& holder : g.proxies) holder.Reset();
        Log("stop tracking " + g.Label() + g.Counts());
    }
    generations.clear();
    instances.clear();
    enabled = false;
}

void __fastcall Quit(void* self, void* info) {
    if (active.load()) Stop();
    nextQuit(self,info);
}

bool Hook(Method& method, Callback fn, Callback& next) {
    return method.Resolve() && host->create_hook(host->context, Id, method.found.method_pointer,
        reinterpret_cast<void*>(fn),reinterpret_cast<void**>(&next)) == BE_Result_Ok && next;
}

void Start() {
    closing = false;
    tickSeen = scheduling = false;
    gameThread = 0;
    sampled = seenPhases = 0;
    lastUpdate = 0;
    serial = remainingScans = 0;
    nextCheck = nextMotion = settledSample = 0;
    if (!instanceId.Resolve() || !Hook(update,Update,nextUpdate)) {
        Log("optional GameApp update unavailable, delivery only");
        return;
    }
    enabled = true;
    Hook(quit,Quit,nextQuit);
    for (auto* method : {&exists, &fromId, &getMaterials, &getTexture, &arrayGet, &arrayLength, &clockSeconds,
                         &processOf, &team, &running, &skipWrite, &lodCulled, &cameraCulled, &distanceCulled,
                         &activeBehaviour, &clothTransform, &parent, &rotation, &position, &palette, &findAll,
                         &frameCount, &worldPosition, &worldRotation, &relativePoint})
        method->Resolve();
    weakRef = {};
    if (host->object_new && storedAsset.field_info && weakInit.Resolve() && weakTarget.Resolve())
        host->resolve_class(host->context,Managed,"System","WeakReference",&weakRef);
    refCount.Resolve();
    waiting.Resolve();
    host->resolve_class(host->context,Core,"UnityEngine","Transform",&transformType);
    const bool capture = cloth.type_object && fromId.found.method_info && Hook(onEnable,EnableCloth,nextEnable);
    const bool scan = cloth.type_object && fromId.found.method_info && findAll.found.method_info;
    ResolveSolverFlags();
    if ((capture || scan) && frameCount.found.method_info) {
        const bool late = Hook(lateCloth,AfterLateCloth,nextLateCloth);
        const bool end = Hook(rendered,AfterRendering,nextRendered);
        const bool ui = canvas.Resolve() && host->create_hook(host->context,Id,canvas.found.method_pointer,
            reinterpret_cast<void*>(&AfterCanvas),reinterpret_cast<void**>(&nextCanvas)) == BE_Result_Ok && nextCanvas;
        Log(std::string("cloth phases update") + (late ? " late" : "") + (ui ? " canvas" : "") +
            (end ? " rendered" : "") + (worldPosition.found.method_info && relativePoint.found.method_info ?
            " chain-tip=enabled" : " chain-tip=unavailable"));
    }
    Log(std::string("watch ready cloth=") + (capture ? (scan ? "enable+scan" : "enable") : (scan ? "scan" : "unavailable")) +
        " proxy=" + (weakRef.class_info ? "weak" : "passive") + " reclaim=game-only");
}
} // namespace watch
