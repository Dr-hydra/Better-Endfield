// Production coordinator. Public integration points (called on the pump unless
// stated otherwise): EnqueueResourceBuild, PumpModelJobs, RegisterModelClone.
// CPU tickets never own Unity data. Job destruction/Dispose runs on the pump.
struct SmallModelPlan {
    std::shared_ptr<const void> file_lease;
    BemPocData data;
    std::vector<uint64_t> mesh_bytes;
    uint64_t used=0;
};
std::unordered_map<std::string,std::shared_ptr<SmallModelPlan>> g_model_plans;
constexpr uint64_t kModelPlanIdleMs=10000; // metadata-only plans
std::unique_ptr<AsyncBemLoader> g_model_loader;
// Deferred texture entries are decoded one at a time on a background worker,
// shared by every role. Decoded-but-unconsumed bytes stay under 96 MiB; one
// larger texture is decoded only while nothing else is held.
std::unique_ptr<TexturePayloadStreamer> g_texture_streamer;
FrameBudget ModelFrameBudget(bool fast) {
    // The per-frame budget controls pacing. A larger valid stream is admitted
    // alone and repays the excess over subsequent frames, never resized.
    return FrameBudget{FrameBudget::Config{(fast?128:32)*kLoadingMiB,UINT64_MAX,8,fast?0u:2u,
        std::chrono::milliseconds(fast?4:2)}};
}
FrameBudget g_model_frame_budget=ModelFrameBudget(g_fast_loading);
uint64_t g_model_frame=UINT64_MAX,g_model_service_serial=0;
unsigned g_model_foreground_streak=0;
struct ModelFileLease {
    uint64_t epoch=0;
#if defined(_WIN32)
    HANDLE file=INVALID_HANDLE_VALUE;
    explicit ModelFileLease(const std::filesystem::path& path) {
        file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    }
    bool Valid() const {return file!=INVALID_HANDLE_VALUE;}
    ~ModelFileLease() {if (Valid()) CloseHandle(file);}
#else
    std::ifstream file;
    explicit ModelFileLease(const std::filesystem::path& path):file(path,std::ios::binary) {}
    bool Valid() const {return bool(file);}
#endif
};
std::unordered_map<std::string,std::weak_ptr<ModelFileLease>> g_model_file_leases;
uint64_t g_model_file_epoch=0;
std::shared_ptr<ModelFileLease> AcquireModelFileLease(const std::filesystem::path& path) {
    const auto key=path.lexically_normal().generic_string();
    if (auto found=g_model_file_leases.find(key);found!=g_model_file_leases.end()) if (auto lease=found->second.lock()) return lease;
    auto lease=std::make_shared<ModelFileLease>(path);if (!lease->Valid()) return {};
    lease->epoch=++g_model_file_epoch;g_model_file_leases[key]=lease;
    std::erase_if(g_model_file_leases,[](const auto& entry){return entry.second.expired();});return lease;
}
struct KnownModelTarget {
    WeakObject root;
    std::shared_ptr<OwnedCharacterAdapter> owner;
    const CharacterAdapter* adapter=nullptr;
    std::string desired;
    std::string failed_selection;
    std::vector<WeakObject> renderers;
    LoadPriority priority=LoadPriority::Visible;
    uint64_t next_visibility_ms=0;
    // A verified-complete receiver is re-verified at a bounded interval: the
    // full identity check walks every renderer and bone path per call.
    std::string verified_selection;
    uint64_t next_verify_ms=0;
};
std::vector<KnownModelTarget> g_model_targets;
struct PendingModelDelivery {
    std::unique_ptr<StrongReference> asset,source;
    // Set when the synchronous transaction already handled this delivery: the
    // pump only records the receiver (hot switch), and a refused selection is
    // not immediately retried by a second, identical asynchronous build.
    bool synchronous=false;
    std::string refused_selection;
    std::shared_ptr<const ModelCloneLineage> clone_lineage;
    int32_t clone_source_id=0;
};
std::mutex g_model_delivery_mutex;
std::vector<PendingModelDelivery> g_model_deliveries;
std::atomic<uint64_t> g_model_deliveries_registered{0},g_model_deliveries_dropped{0};
bool RegisterModelDelivery(void* asset,void* source=nullptr,bool synchronous=false,std::string refused_selection={},
    std::shared_ptr<const ModelCloneLineage> lineage={},int32_t source_id=0) {
    if (!IsGameObjectResource(asset) || (source && !IsGameObjectResource(source)) ||
        !g_host || !g_enabled.load() || g_stopping.load()) return false;
    PendingModelDelivery pending;pending.asset=std::make_unique<StrongReference>();
    if (!pending.asset->Set(asset)) return false;
    if (source) { pending.source=std::make_unique<StrongReference>();if (!pending.source->Set(source)) return false; }
    pending.synchronous=synchronous;pending.refused_selection=std::move(refused_selection);
    pending.clone_lineage=std::move(lineage);pending.clone_source_id=source_id;
    std::lock_guard lock(g_model_delivery_mutex);
    if (g_model_deliveries.size()>=256) {g_model_deliveries_dropped.fetch_add(1);return false;}
    g_model_deliveries.push_back(std::move(pending));g_model_deliveries_registered.fetch_add(1);
    return true;
}
[[maybe_unused]] void RegisterModelClone(void* source,void* clone) { RegisterModelDelivery(clone,source); }
// Clone coverage decides the template delivery mode (ModelAsyncDeliveryBlocker):
//   clone hooks installed  -> Finish delivers the original at once, the pump
//                             builds over several frames and commits to the
//                             template plus every instance cloned meanwhile;
//   not requested/refused  -> proven synchronous transaction inside Finish.
// UnityEngine.Object::Internal_CloneSingleWithParent is also hooked by
// betterendfieldnext.model (login actor capture). The Host create_hook chains
// detours per target (PC and Android, registration order; `original` is the
// next link), so both modules coexist. An exclusive Host refused the second
// owner on 2026-10-03 ("native hook target already owned"); with such a Host
// set this to false.
// Off: clone hooks run on every Instantiate in the game and instances cloned
// before a frame-sliced commit are not yet rebound reliably (device 2026-10-03).
constexpr bool kModelCloneHooksRequested=false;
bool g_model_clone_hooks_requested=kModelCloneHooksRequested; // tests may override
std::atomic_bool g_model_clone_coverage{false};
std::atomic_bool g_model_skeleton_clone_coverage{false};
using ModelCloneSingleFn=void*(__fastcall*)(void*,void*);
using ModelCloneWithParentFn=void*(__fastcall*)(void*,void*,bool,void*);
using ModelImmediateCloneFn=void*(__fastcall*)(void*,void*,bool);
struct ModelCloneVector3 { float x,y,z; };
struct ModelCloneQuaternion { float x,y,z,w; };
using ModelInstantiateFn=void*(__fastcall*)(void*,ModelCloneVector3,ModelCloneQuaternion,void*);
using ModelInstantiateWithParentFn=void*(__fastcall*)(void*,void*,ModelCloneVector3,ModelCloneQuaternion,void*);
ModelCloneSingleFn g_original_clone_single=nullptr;
ModelCloneWithParentFn g_original_clone_with_parent=nullptr;
ModelImmediateCloneFn g_original_immediate_clone=nullptr;
ModelInstantiateFn g_original_instantiate=nullptr;
ModelInstantiateWithParentFn g_original_instantiate_with_parent=nullptr;
using ModelPublicInstantiateWithParentFn=void*(__fastcall*)(void*,ModelCloneVector3,ModelCloneQuaternion,void*,void*);
ModelPublicInstantiateWithParentFn g_original_public_instantiate_with_parent=nullptr;
ModelInstantiateFn g_original_public_instantiate=nullptr;
// Managed addresses of registered templates/receivers (and their clones). The
// hot path checks an atomic count first; only watched sources take the lock.
std::mutex g_model_clone_watch_mutex;
std::unordered_set<void*> g_model_clone_watch;
struct ModelCloneWatchEntry { int32_t source_id=0;std::shared_ptr<const ModelCloneLineage> lineage; };
std::unordered_map<void*,ModelCloneWatchEntry> g_model_clone_lineages;
std::atomic<size_t> g_model_clone_watch_size{0};
std::atomic<uint64_t> g_model_clones_registered{0};
void WatchModelCloneSource(void* asset) {
    const bool general=g_model_clone_coverage.load();
    if (!asset || (!general && !g_model_skeleton_clone_coverage.load())) return;
    auto lineage=CaptureModelCloneLineage(asset,!g_clone_support_runtime.load());
    if ((!general || g_clone_support_runtime.load()) && !lineage &&
        (LivePrefab::plans.empty() || !LivePrefab::plans.contains(std::string(ResourceBaseName(ObjectName(asset)))))) return;
    const int32_t source_id=ModelInstanceId(asset);
    std::lock_guard lock(g_model_clone_watch_mutex);
    g_model_clone_watch.insert(asset);
    if (lineage) {
        // A wrapped NPC source and its receiver root can both be watched. Refresh
        // every alias after a synchronous rebind or an instance Job commits.
        for (auto& [source,observed]:g_model_clone_lineages)
            if (observed.lineage && observed.lineage->receiver_id==lineage->receiver_id) observed.lineage=lineage;
        g_model_clone_lineages[asset]={source_id,std::move(lineage)};
    }
    g_model_clone_watch_size.store(g_model_clone_watch.size());
}
void NoteModelClone(void* source,void* clone,const char* hook) {
    if (g_staging_prefab) return;
    if (g_owner_prefab_request) g_owner_prefab_request->Observe(source,clone);
    if (!source || !clone || !g_model_clone_watch_size.load(std::memory_order_relaxed) ||
        !g_enabled.load(std::memory_order_acquire) || g_stopping.load()) return;
    try {
        ModelCloneWatchEntry observed;
        {
            std::lock_guard lock(g_model_clone_watch_mutex);
            // An internal hook may already have observed this public overload's result.
            if (!g_model_clone_watch.contains(source) || g_model_clone_watch.contains(clone)) return;
            if (const auto found=g_model_clone_lineages.find(source);found!=g_model_clone_lineages.end()) observed=found->second;
            if (!g_model_clone_coverage.load() && !observed.lineage) return;
            if (!RegisterModelDelivery(clone,source,false,{},observed.lineage,observed.source_id)) return;
            g_model_clones_registered.fetch_add(1);
            // Pending delivery owns the clone before it becomes a source.
            g_model_clone_watch.insert(clone);
            if (observed.lineage) g_model_clone_lineages.try_emplace(clone,ModelCloneWatchEntry{0,observed.lineage});
            g_model_clone_watch_size.store(g_model_clone_watch.size());
        }
        if (ModelRuntimeDiagnosticsEnabled() && observed.lineage && observed.lineage->animated_skeleton)
            Log(std::string("BEM 1.6 clone captured hook=")+hook+" source="+ObjectName(source)+" clone="+ObjectName(clone));
        if (ModelRuntimeDiagnosticsEnabled() && observed.lineage && observed.lineage->private_prefab &&
            observed.lineage->adapter && observed.lineage->adapter->explicit_resource)
            Log(std::string("Prefab instance captured hook=")+hook+" resource="+observed.lineage->resource+
                " sourceId="+std::to_string(observed.source_id)+" instanceId="+std::to_string(ModelInstanceId(clone)));
    } catch (...) { /* Never disturb the game's Instantiate. */ }
}
void* __fastcall ModelCloneSingle(void* data,void* method) {
    data=CloneInput(data);
    void* clone=g_original_clone_single?g_original_clone_single(data,method):nullptr;
    NoteModelClone(data,clone,"clone.single");return clone;
}
void* __fastcall ModelCloneWithParent(void* data,void* parent,bool world_position_stays,void* method) {
    data=CloneInput(data);
    void* clone=g_original_clone_with_parent?g_original_clone_with_parent(data,parent,world_position_stays,method):nullptr;
    NoteModelClone(data,clone,"clone.with_parent");return clone;
}
// UtilsForLua.CreateObject (weapon details) and CharUIModelMono (equipment)
// both reach this engine call directly. Keep the native parent, transform
// policy and return value intact. Only a tracked template can change source.
void* __fastcall ModelImmediateClone(void* data,void* parent,bool world_position_stays) {
    if (!g_original_immediate_clone) return nullptr;
    if (!g_enabled.load(std::memory_order_acquire) || g_stopping.load() || g_staging_prefab ||
        g_pump_thread.load()!=GetCurrentThreadId() ||
        (!g_owner_prefab_request && !g_has_template_inputs.load(std::memory_order_relaxed) &&
            !g_model_clone_watch_size.load(std::memory_order_relaxed)))
        return g_original_immediate_clone(data,parent,world_position_stays);
    data=CloneInput(data);
    auto* clone=g_original_immediate_clone(data,parent,world_position_stays);
    NoteModelClone(data,clone,"clone.immediate");
    return clone;
}

void InstallImmediateCloneHook(ResolveIcallFn resolve) {
    g_immediate_clone_coverage.store(false);
    const auto* contract=Contract("clone.immediate");
    constexpr auto name="UnityEngine.Object::Internal_InstantiateAsyncImmediatelyWithParent("
        "UnityEngine.Object,UnityEngine.Transform,System.Boolean)";
    void* entry=nullptr;
    if (contract && contract->resolved && resolve && SafeResolveIcall(resolve,name,&entry) && entry &&
        g_host && g_host->create_hook &&
        g_host->create_hook(g_host->context,kModuleId,entry,reinterpret_cast<void*>(&ModelImmediateClone),
            reinterpret_cast<void**>(&g_original_immediate_clone))==BE_Result_Ok && g_original_immediate_clone) {
        g_immediate_clone_coverage.store(true);
        Log("Immediate prefab creation hook installed (weapon UI and attachments)");
    } else Log("Immediate prefab creation unavailable; uncached legacy weapons bind on the native template");
}
void* __fastcall ModelInstantiate(void* data,ModelCloneVector3 position,ModelCloneQuaternion rotation,void* method) {
    data=CloneInput(data);
    void* clone=g_original_instantiate?g_original_instantiate(data,position,rotation,method):nullptr;
    NoteModelClone(data,clone,"clone.instantiate");return clone;
}
void* __fastcall ModelInstantiateWithParent(void* data,void* parent,ModelCloneVector3 position,ModelCloneQuaternion rotation,void* method) {
    data=CloneInput(data);
    void* clone=g_original_instantiate_with_parent?g_original_instantiate_with_parent(data,parent,position,rotation,method):nullptr;
    NoteModelClone(data,clone,"clone.instantiate_with_parent");return clone;
}
void* __fastcall ModelPublicInstantiateWithParent(void* data,ModelCloneVector3 position,ModelCloneQuaternion rotation,void* parent,void* method) {
    data=CloneInput(data);
    void* clone=g_original_public_instantiate_with_parent?g_original_public_instantiate_with_parent(data,position,rotation,parent,method):nullptr;
    NoteModelClone(data,clone,"clone.public_instantiate_with_parent");return clone;
}
void* __fastcall ModelPublicInstantiate(void* data,ModelCloneVector3 position,ModelCloneQuaternion rotation,void* method) {
    data=CloneInput(data);
    void* clone=g_original_public_instantiate?g_original_public_instantiate(data,position,rotation,method):nullptr;
    NoteModelClone(data,clone,"clone.public_instantiate");return clone;
}
#if defined(__ANDROID__)
using ModelPublicParentFn=void*(*)(void*,void*,void*);
ModelCloneSingleFn g_original_public_single=nullptr;
ModelPublicParentFn g_original_public_parent=nullptr;
ModelCloneWithParentFn g_original_public_with_parent=nullptr;
void* ModelPublicSingle(void* data,void* method) {
    data=CloneInput(data);
    void* clone=g_original_public_single?g_original_public_single(data,method):nullptr;
    NoteModelClone(data,clone,"clone.public_single");return clone;
}
void* ModelPublicParent(void* data,void* parent,void* method) {
    data=CloneInput(data);
    void* clone=g_original_public_parent?g_original_public_parent(data,parent,method):nullptr;
    NoteModelClone(data,clone,"clone.public_parent");return clone;
}
void* ModelPublicWithParent(void* data,void* parent,bool world_position_stays,void* method) {
    data=CloneInput(data);
    void* clone=g_original_public_with_parent?g_original_public_with_parent(data,parent,world_position_stays,method):nullptr;
    NoteModelClone(data,clone,"clone.public_with_parent");return clone;
}
#endif
// Coverage: both Internal_CloneSingle* entries hooked, and every Instantiate
// (position/rotation) entry that exists in this build hooked as well.
bool InstallModelCloneHooks(bool skeletonOnly=false) {
    if (g_model_clone_coverage.load() || g_model_skeleton_clone_coverage.load()) {
        if (!skeletonOnly) g_model_clone_coverage.store(true);
        return true;
    }
    if (!skeletonOnly && !g_model_clone_hooks_requested) {
        Log("Model clone hooks not requested (requires Host hook chaining); template delivery=synchronous");
        return false;
    }
    std::string failed,installed;
    const auto install=[&](const char* key,bool required,void* detour,void** original) {
        auto* method=Contract(key);
        if (!required && (!method || !method->pointer)) return true; // stripped entry: never called
        const BE_Result result=!method || !method->pointer || !g_host || !g_host->create_hook?BE_Result_ContractMismatch:
            g_host->create_hook(g_host->context,kModuleId,method->pointer,detour,original);
        if (result==BE_Result_Ok && *original) {installed+=std::string(installed.empty()?"":",")+key;return true;}
        failed+=std::string(failed.empty()?"":",")+key+"="+std::to_string(int(result));
        return false;
    };
    bool complete=install("clone.single",true,reinterpret_cast<void*>(&ModelCloneSingle),reinterpret_cast<void**>(&g_original_clone_single));
    complete=install("clone.with_parent",true,reinterpret_cast<void*>(&ModelCloneWithParent),reinterpret_cast<void**>(&g_original_clone_with_parent)) && complete;
    complete=install("clone.instantiate",false,reinterpret_cast<void*>(&ModelInstantiate),reinterpret_cast<void**>(&g_original_instantiate)) && complete;
    complete=install("clone.instantiate_with_parent",false,reinterpret_cast<void*>(&ModelInstantiateWithParent),
        reinterpret_cast<void**>(&g_original_instantiate_with_parent)) && complete;
    complete=install("clone.public_instantiate_with_parent",false,reinterpret_cast<void*>(&ModelPublicInstantiateWithParent),
        reinterpret_cast<void**>(&g_original_public_instantiate_with_parent)) && complete;
    complete=install("clone.public_instantiate",false,reinterpret_cast<void*>(&ModelPublicInstantiate),
        reinterpret_cast<void**>(&g_original_public_instantiate)) && complete;
#if defined(__ANDROID__)
    complete=install("clone.public_single",false,reinterpret_cast<void*>(&ModelPublicSingle),
        reinterpret_cast<void**>(&g_original_public_single)) && complete;
    complete=install("clone.public_parent",false,reinterpret_cast<void*>(&ModelPublicParent),
        reinterpret_cast<void**>(&g_original_public_parent)) && complete;
    complete=install("clone.public_with_parent",false,reinterpret_cast<void*>(&ModelPublicWithParent),
        reinterpret_cast<void**>(&g_original_public_with_parent)) && complete;
#endif
    (skeletonOnly?g_model_skeleton_clone_coverage:g_model_clone_coverage).store(complete);
    if (complete)
        Log("Model clone hooks installed ("+installed+"); template delivery="+
            (skeletonOnly?"synchronous; BEM 1.6 skeleton observation":
                g_clone_support_runtime.load()?"synchronous; experimental observation":"frame-sliced"));
    else
        Log("Model clone hook unavailable ("+failed+"; installed="+installed+"); template delivery=synchronous fallback");
    return complete;
}
bool InstallSkeletonCloneHooks() { return InstallModelCloneHooks(true); }
// Pump maintenance (1 s): keep only live registered receivers and pending
// deliveries in the clone watch set; new templates/clones are added at once.
void PruneModelCloneWatch() {
    if (!g_model_clone_coverage.load() && !g_model_skeleton_clone_coverage.load()) return;
    std::unordered_set<void*> watch;
    for (const auto& record:g_completed) if (record.animated_skeleton || record.private_prefab)
        if (void* root=record.root.Get()) watch.insert(root);
    std::erase_if(LivePrefab::templates,[&](const auto& item){
        auto* root=item.Get();
        if (!root || !LivePrefab::plans.contains(std::string(ResourceBaseName(ObjectName(root))))) return true;
        watch.insert(root);return false;
    });
    for (const auto& target:g_model_targets) if (void* root=target.root.Get()) watch.insert(root);
    std::lock_guard lock(g_model_clone_watch_mutex);
    {std::lock_guard pending(g_model_delivery_mutex);
        for (const auto& delivery:g_model_deliveries) if (void* asset=delivery.asset->Get()) watch.insert(asset);}
    g_model_clone_watch.swap(watch);
    std::erase_if(g_model_clone_lineages,[&](const auto& entry){return !g_model_clone_watch.contains(entry.first);});
    g_model_clone_watch_size.store(g_model_clone_watch.size());
}
void DisableModelCloneHooks() {
    g_model_clone_coverage.store(false);
    g_model_skeleton_clone_coverage.store(false);
    g_immediate_clone_coverage.store(false);
    std::lock_guard lock(g_model_clone_watch_mutex);
    g_model_clone_watch.clear();g_model_clone_lineages.clear();g_model_clone_watch_size.store(0);
}
constexpr uint64_t kModelPumpStallMs=2000;
std::atomic<uint64_t> g_model_pump_ms{0};
uint64_t g_model_verify_interval_ms=500;
// Returns null only when an asynchronous registration is known to be complete:
// every clone variant is observed and the Unity frame pump has run recently.
const char* ModelAsyncDeliveryBlocker(uint64_t now) {
    if (g_clone_support_runtime.load()) return "experimental-clone-synchronous";
    if (!g_model_clone_coverage.load()) return "clone-coverage-unavailable";
    const auto pumped=g_model_pump_ms.load();
    if (!pumped) return "pump-not-started";
    if (now>pumped+kModelPumpStallMs) return "pump-stalled";
    return nullptr;
}
struct ModelTextureWork {
    size_t index=0;
    void* donor=nullptr;
    void* object=nullptr;
    std::string sampler,identity;
    unsigned phase=0;
    bool live=false,decode_requested=false;
    // Deferred payload: requested ahead, taken right before LoadRawTextureData
    // and released immediately after it.
    TexturePayloadStreamer::Ticket decode;
    struct Pin {void* material;std::vector<int32_t> slots;size_t binding;};
    std::vector<Pin> pins;
};
struct PendingModelAsset { std::string key;void* object=nullptr;std::vector<void*> donors;uint64_t bytes=0; };
struct ModelBuildJob {
    enum class Phase { Decode, Capture, Mesh, Materials, Texture, Commit, Done } phase=Phase::Decode;
    EnabledMod mod;
    std::shared_ptr<OwnedCharacterAdapter> owner;
    LoadPriority priority=LoadPriority::Visible;
    WeakObject target;
    void* asset=nullptr;
    void* ui_asset=nullptr;
    ConstructionScope scope{false};
    AsyncBemLoader::Ticket ticket;
    std::shared_ptr<const BemResult> decoded;
    std::shared_ptr<ModelFileLease> file_lease;
    std::shared_ptr<SmallModelPlan> plan;
    std::vector<PreparedBinding> bindings;
    std::vector<ModelTextureWork> textures;
    std::vector<PendingModelAsset> publish;
    // Live published textures of this role, indexed once per Job (borrowed).
    bool live_indexed=false;
    std::unordered_map<std::string,void*> live_textures;
    // Decoded bytes taken from the streamer whose upload permit was refused.
    TexturePayloadStreamer::Bytes pending_bytes;
    void* palette_poses=nullptr;
    size_t component=0,texture=0;
    uint64_t served=0,mesh_hits=0,texture_hits=0;
    bool invalid=false;
    bool decode_failed=false; // CPU decode refused: a synchronous retry would fail identically.
    std::string failure;      // First recorded reason; logged once when the Job is dropped.
#if defined(__ANDROID__)
    void* donor_handle=nullptr;uint32_t donor_handle_root=0;
    ~ModelBuildJob() { betterendfieldnext::AndroidReleaseUiDonor(donor_handle,donor_handle_root); }
#endif
};
std::vector<std::unique_ptr<ModelBuildJob>> g_model_jobs;
thread_local ModelBuildJob* g_binding_job=nullptr;
bool JobFail(ModelBuildJob& job,std::string reason) {
    if (job.failure.empty()) job.failure=std::move(reason);
    return false;
}
const char* ModelJobPhaseName(ModelBuildJob::Phase phase) {
    using Phase=ModelBuildJob::Phase;
    switch (phase) {
    case Phase::Decode: return "Decode";
    case Phase::Capture: return "Capture";
    case Phase::Mesh: return "Mesh";
    case Phase::Materials: return "Materials";
    case Phase::Texture: return "Texture";
    case Phase::Commit: return "Commit";
    case Phase::Done: return "Done";
    }
    return "?";
}
AsyncBemLoader::Ticket RequestModelCpu(const EnabledMod& mod,const std::shared_ptr<ModelFileLease>& lease,LoadPriority priority) {
    BemRequest request;request.key=mod.selection_key;request.revision=mod.selection_key;
    request.path=mod.package;request.generation=g_model_revision;
    request.appearance=mod.appearance;request.parameters=mod.parameters;request.resource_id=mod.resource_id;
    request.skip_validation=mod.skip_validation;request.loading_optimization=mod.loading_optimization;
    request.defer_texture_payloads=true; // geometry + metadata; textures stream per entry
    request.file_lease=lease;request.revision+="\nlease="+std::to_string(lease->epoch);
    request.priority=priority;
    return g_model_loader->Request(std::move(request));
}
std::shared_ptr<SmallModelPlan> MakeSmallModelPlan(const BemPocData& data) {
    auto plan=std::make_shared<SmallModelPlan>();auto& small=plan->data;
    small.header=data.header;small.skip_validation=data.skip_validation;small.loading_optimization=data.loading_optimization;
    small.major=data.major;small.minor=data.minor;small.prefab_plan_json=data.prefab_plan_json;
    small.skeletons=data.skeletons;small.prop_offsets=data.prop_offsets;small.root_offset=data.root_offset;
    for (const auto& component:data.components) {
        BemComponent c;c.info=component.info;c.skip_validation=component.skip_validation;c.layout_crc=component.layout_crc;
        c.static_mesh=component.static_mesh;
        c.runtime_omitted=component.runtime_omitted;c.omission_reason=component.omission_reason;
        c.skeleton_palettes=component.skeleton_palettes;
        c.bones=component.bones;c.draws=component.draws;c.keep_material_overrides=component.keep_material_overrides;
        c.draw_material_overrides=component.draw_material_overrides;
        c.attributes=component.attributes;c.bone_names=component.bone_names;c.material_names=component.material_names;
        c.keep_material_names=component.keep_material_names;c.bone_aliases=component.bone_aliases;
        c.bone_aliases_by_resource=component.bone_aliases_by_resource;
        uint64_t bytes=component.indices.size();for (const auto& stream:component.streams) bytes+=stream.size();
        plan->mesh_bytes.push_back(bytes);small.components.push_back(std::move(c));
    }
    for (const auto& texture:data.textures) {
        BemTexture t;t.info=texture.info;t.name=texture.name;t.original_name=texture.original_name;
        t.payload_id=texture.payload_id;t.payload_codec=texture.payload_codec;
        t.payload_offset=texture.payload_offset;t.payload_stored=texture.payload_stored;
        small.textures.push_back(std::move(t));
    }
    small.payload_source=data.payload_source;
    plan->used=GetTickCount64();return plan;
}
bool AwaitModelDecode(ModelBuildJob& job) {
    if (job.decoded) return true;
    if (!job.ticket) {job.ticket=RequestModelCpu(job.mod,job.file_lease,job.priority);return false;}
    const auto result=g_model_loader->Poll(job.ticket);
    if (result.status==AsyncLoadStatus::Pending) return false;
    if (result.status!=AsyncLoadStatus::Ready || !ValidatePayloadAdapter(*job.mod.adapter,result.result->data)) {
        Log("Model CPU load refused: "+result.error);job.invalid=true;job.decode_failed=true;
        JobFail(job,"CPU decode refused status="+std::to_string(int(result.status))+" "+result.error);return false;
    }
    job.decoded=result.result;
    if (!job.plan) {
        job.plan=MakeSmallModelPlan(job.decoded->data);
        job.plan->file_lease=job.file_lease;
        g_model_plans[job.mod.selection_key]=job.plan;
        while (g_model_plans.size()>32) {
            auto oldest=std::min_element(g_model_plans.begin(),g_model_plans.end(),[](const auto& a,const auto& b){return a.second->used<b.second->used;});
            g_model_plans.erase(oldest);
        }
    }
    return true;
}
// Material preparation stages each texture slot. One upload per selected entry
// and donor sampler state per Job (dedup), or a live published texture with
// the same immutable content (borrowed, nothing retained when idle).
bool StageModelTexture(void* copy,size_t index,void* donor,const std::vector<int32_t>& pins) {
    auto& job=*g_binding_job;const auto& tex=job.plan->data.textures.at(index);
    std::string sampler;
    if (!TextureSamplerIdentity(donor,sampler)) {
        sampler="source:";const auto source=reinterpret_cast<uintptr_t>(donor);
        sampler.append(reinterpret_cast<const char*>(&source),sizeof(source));
    }
    ++job.scope.texture_references;
    for (auto& work:job.textures) if (work.index==index && work.sampler==sampler) {
        if (!work.live) {++job.scope.texture_dedup_hits;job.scope.texture_dedup_bytes+=tex.info.data_size;}
        work.pins.push_back({copy,pins,job.component});return true;
    }
    ModelTextureWork work;work.index=index;work.donor=donor;work.sampler=std::move(sampler);
    work.identity=BemTextureContentIdentity(job.plan->data,index);
    if (!work.identity.empty() && !g_generated_texture_identity.empty()) {
        if (!job.live_indexed) {job.live_indexed=true;IndexLivePublishedTextures(*job.mod.adapter,job.live_textures);}
        const auto found=job.live_textures.find(work.identity);
        if (found!=job.live_textures.end() && LiveTextureMatches(found->second,tex.info,work.sampler))
            work.object=RootTemporary(found->second);
    }
    if (work.object) {
        work.phase=3;work.live=true;++job.texture_hits;
        ++job.scope.texture_live_reuse;job.scope.texture_live_reuse_bytes+=tex.info.data_size;
    }
    work.pins.push_back({copy,pins,job.component});job.textures.push_back(std::move(work));return true;
}
// Ask the shared streamer for one deferred texture entry (no-op otherwise).
void RequestModelTexturePayload(ModelBuildJob& job,ModelTextureWork& work) {
    if (work.decode_requested || work.phase>1 || !g_texture_streamer) return;
    const auto& tex=job.plan->data.textures[work.index];
    if (!tex.Deferred() || !job.plan->data.payload_source) return;
    auto source=job.plan->data.payload_source;BemTexture entry=tex;
    work.decode_requested=true;
    work.decode=g_texture_streamer->Request(tex.info.data_size,job.priority,
        [source=std::move(source),entry=std::move(entry)](std::vector<uint8_t>& bytes,std::string& error) {
            return DecodeBemTexturePayload(*source,entry,bytes,error);
        });
}
void BindModelTexture(ModelBuildJob& job,ModelTextureWork& work) {
    for (const auto& [copy,pins,binding]:work.pins) for (int32_t slot:pins) {
        auto& b=job.bindings[binding];
        if (b.omitted) break;
        void* args[]{&slot,work.object};void* read[]{&slot};
        if (!InvokeVoid(Contract("material.set_texture_by_id"),copy,args) ||
            Invoke(Contract("material.get_texture_by_id"),copy,read)!=work.object) {
            b.omitted=true;
            Log("Texture assignment failed for "+b.receiver_key.path+" slot="+std::to_string(slot));
            break;
        }
    }
}
// A job can be waiting for the CPU stream, holding the sole decoded entry,
// or owning native CPU storage that Apply will release. Keep that chain
// together across roles on low-memory machines.
bool HasPendingModelUpload(const ModelBuildJob& job) {
    if (job.phase!=ModelBuildJob::Phase::Texture || job.texture>=job.textures.size()) return false;
    const auto& work=job.textures[job.texture];
    return work.phase==1 || work.phase==2 || bool(job.pending_bytes) || bool(work.decode);
}
bool AdvanceModelTexture(ModelBuildJob& job,uint64_t frame) {
    auto& work=job.textures[job.texture];const auto& planned=job.plan->data.textures[work.index];const auto& info=planned.info;
    if (work.phase==3) {
        auto permit=g_model_frame_budget.TryBegin(frame,{0,1,false,false});if (!permit) return true;
        BindModelTexture(job,work);
        ++job.texture;return true;
    }
    if (!g_fast_loading && !work.phase && !HasPendingModelUpload(job) &&
        std::any_of(g_model_jobs.begin(),g_model_jobs.end(),[&](const auto& other) {
            return other.get()!=&job && !other->invalid && HasPendingModelUpload(*other);
        })) return true;
    const bool streamed=planned.Deferred() && job.plan->data.payload_source;
    if (streamed) RequestModelTexturePayload(job,work);
    else if (!AwaitModelDecode(job)) return !job.invalid;
    const auto& tex=streamed?planned:job.decoded->data.textures[work.index];
    const uint64_t payload_bytes=info.data_size;
    if (!payload_bytes || payload_bytes>INT32_MAX) return JobFail(job,"texture outside LoadRawTextureData range t="+tex.name);
    // Avoid allocating several readable Unity textures while waiting for the
    // worker. Fast mode can overlap decode and allocation. A denied permit
    // keeps the single decoded entry on the job and charged to the streamer.
    if (streamed && (work.phase==1 || (!work.phase && !g_fast_loading)) && !job.pending_bytes) {
        if (!work.decode) return JobFail(job,"texture decode request refused t="+tex.name);
        auto taken=g_texture_streamer->Take(work.decode);
        if (taken.status==AsyncLoadStatus::Pending) return true;
        if (taken.status!=AsyncLoadStatus::Ready) return JobFail(job,"texture payload decode failed t="+tex.name+" "+taken.error);
        job.pending_bytes=std::move(taken.bytes);work.decode.Reset();
        job.scope.HoldDecoded(job.pending_bytes->size());
    }
    // LoadRawTextureData fills Unity CPU storage. Apply is the actual
    // full-resolution submission. Count an indivisible texture once.
    auto permit=g_model_frame_budget.TryBegin(frame,{work.phase==2?payload_bytes:0,1,true,true});
    if (!permit) return true;
    job.scope.current_frame=frame;
    if (work.phase==0) {
#if defined(__ANDROID__)
        int32_t supported_format=info.create_format;uint8_t supported=0;void* supported_args[]{&supported_format};
        if (!InvokeValue(Contract("android.texture_supported"),nullptr,supported_args,supported) || !supported)
            return JobFail(job,"texture format unsupported t="+tex.name+" format="+std::to_string(supported_format));
#endif
        work.object=NewAsset(g_texture2d_class.class_info);
#if defined(__ANDROID__)
        ObserveAndroidTextureStreamingBeforeUpload();
#endif
        int32_t width=info.width,height=info.height,format=info.create_format,mips=info.mip_count;
        uint8_t linear=!info.create_srgb;void* args[]{&width,&height,&format,&mips,&linear};
        if (!work.object || !InvokeVoid(Contract("texture2d.ctor"),work.object,args)) return JobFail(job,"Texture2D ctor failed t="+tex.name);
        PreserveBemTextureResolution(work.object,mips);
        ++job.scope.texture_constructed;
    } else if (work.phase==1) {
        const std::vector<uint8_t>& data_bytes=streamed?*job.pending_bytes:tex.data;
        if (data_bytes.empty() || data_bytes.size()>INT32_MAX || data_bytes.size()!=info.data_size) return JobFail(job,"texture payload size mismatch t="+tex.name);
        void* data=const_cast<uint8_t*>(data_bytes.data());int32_t bytes=static_cast<int32_t>(data_bytes.size());void* args[]{&data,&bytes};
        const bool loaded=InvokeVoid(Contract("texture2d.load_raw_texture_data"),work.object,args);
        if (streamed) {job.scope.ReleaseDecoded(job.pending_bytes->size());job.pending_bytes.reset();} // Unity owns its copy now
        if (!loaded) return JobFail(job,"LoadRawTextureData failed t="+tex.name);
        // Prefetch the next texture only now: a Job holds at most one decoded
        // texture, and every held byte is released without waiting on the
        // streamer, so an exclusive (over-budget) entry cannot deadlock.
        if (g_fast_loading) for (size_t next=job.texture+1;next<job.textures.size();++next) {
            auto& candidate=job.textures[next];
            if (candidate.phase>=2 || std::none_of(candidate.pins.begin(),candidate.pins.end(),
                [&](const auto& pin){return !job.bindings[pin.binding].omitted;})) continue;
            RequestModelTexturePayload(job,candidate);break;
        }
    } else {
        // Count attempted submissions, including a failed Apply or later rollback.
        ++job.scope.texture_submitted;job.scope.texture_payload_bytes+=payload_bytes;
        job.scope.largest_texture_payload_bytes=std::max(job.scope.largest_texture_payload_bytes,payload_bytes);
        job.scope.RecordUpload(payload_bytes,true);
        uint8_t mips=0,unreadable=1;void* args[]{&mips,&unreadable};
        if (!InvokeVoid(Contract("texture2d.apply"),work.object,args)) return JobFail(job,"Texture2D.Apply failed t="+tex.name);
        PaceModelTextureUpload(work.object,payload_bytes);
        int32_t width=0,height=0,format=0,expected=0;
        if (!InvokeValue(Contract("texture.get_width"),work.object,nullptr,width) ||
            !InvokeValue(Contract("texture.get_height"),work.object,nullptr,height) ||
            !InvokeValue(Contract("texture.get_graphics_format"),work.object,nullptr,format) ||
            !SlotGraphicsFormat(info.create_format,info.create_srgb,expected) || width!=int32_t(info.width) ||
            height!=int32_t(info.height) || format!=expected || !CopySamplerState(work.donor,work.object))
            return JobFail(job,"built texture readback/sampler mismatch t="+tex.name+" size="+std::to_string(width)+"x"+
                std::to_string(height)+" format="+std::to_string(format)+" expected="+std::to_string(expected));
#if defined(__ANDROID__)
        if (ModelRuntimeDiagnosticsEnabled())
            betterendfieldnext::AndroidAuditTextureColorSpace(work.donor,work.object,tex.original_name);
        betterendfieldnext::AndroidAuditNormalTexture(work.donor,tex.original_name);
#endif
        RememberGeneratedTexture(work.object,work.identity);
    }
    ++work.phase;
    if (ModelRuntimeDiagnosticsEnabled()) Log("Model texture step frame="+std::to_string(frame)+" resource="+job.scope.resource_name+" t="+tex.name+
        " phase="+std::to_string(work.phase)+" bytes="+std::to_string(work.phase==1?0:payload_bytes)+
        " streamed="+(streamed?"true":"false")+" oversize="+std::to_string(g_model_frame_budget.Snapshot().oversize));
    return true;
}
std::string ModelMeshKey(ModelBuildJob& job,size_t index,void* poses,std::vector<void*>& donors) {
    const auto& c=job.plan->data.components[index];const auto& target=job.bindings[index];
    std::string key="mesh-v2";AssetKeyText(key,job.mod.selection_key);AssetKeyValue(key,c.info);
    AssetKeyValue(key,c.static_mesh);AssetKeyText(key,target.receiver_key.resource);AssetKeyText(key,target.receiver_key.path);
    AssetKeyValue(key,job.file_lease->epoch);
    for (const auto& a:c.attributes) AssetKeyValue(key,a);
    for (const auto& d:c.draws) AssetKeyValue(key,d);
    donors.push_back(DonorMesh(target));
    if(const auto* palette=FindSkeletonPalette(c,PackageResourceId(*job.mod.adapter,job.ui_asset))) {
        for(size_t i=0;i<palette->bone_paths.size();++i) {
            void* bone=ArrayValue(target.custom_bones,static_cast<int>(i));std::string path;
            if(!bone || !ResourceRelativePath(job.ui_asset,bone,path)) return {};
            AssetKeyText(key,path);donors.push_back(bone);
            Matrix4x4Raw matrix{};
            if(!Unbox(ArrayValue(poses,static_cast<int>(i)),matrix)) return {};
            AssetKeyValue(key,matrix);
        }
    } else for (size_t i=0;i<c.bones.size();++i) {
        AssetKeyValue(key,c.bones[i]);const auto* source=FindPrepared(job.bindings,c.bones[i].component);
        if (!source) return {};
        donors.push_back(DonorMesh(*source));
        std::string path;
        if (!ResourceRelativePath(job.ui_asset,ArrayValue(target.custom_bones,int(i)),path)) return {};
        AssetKeyText(key,path);
        Matrix4x4Raw matrix{};if (!Unbox(ArrayValue(poses,int(i)),matrix)) return {};
        AssetKeyValue(key,matrix);
    }
    for (void* donor:donors) {
        int32_t id=0;if (!InvokeValue(Contract("object.instance_id"),donor,nullptr,id)) return {};
        AssetKeyValue(key,id);
    }
    return key;
}
bool ModelBindingCurrent(const PreparedBinding& b,bool force) {
    if (!IsNativeObjectAlive(b.renderer) || !IsNativeObjectAlive(b.original_mesh) ||
        !IsNativeObjectAlive(b.custom_mesh)) return false;
    if (force) return true;
    bool enabled=false;
    if (GetRendererMesh(b.renderer)!=b.original_mesh ||
        !GetRendererEnabled(b.renderer,enabled) || enabled!=b.original_enabled) return false;
    void* materials=Invoke(Contract("renderer.get_shared_materials"),b.renderer,nullptr);
    const int slots=ArrayLength(materials);
    if (slots!=ArrayLength(b.original_materials)) return false;
    for (int i=0;i<slots;++i) if (ArrayValue(materials,i)!=ArrayValue(b.original_materials,i)) return false;
    void* bones=GetRendererBones(b.renderer);
    const int count=ArrayLength(bones);
    if (count!=ArrayLength(b.original_bones)) return false;
    for (int i=0;i<count;++i) if (ArrayValue(bones,i)!=ArrayValue(b.original_bones,i)) return false;
#if defined(__ANDROID__) || defined(_WIN32)
    if (b.change_shadow) {
        int32_t mode=-1;void* proxy=nullptr;
        if (!InvokeValue(Contract("android.shadow_get"),b.renderer,nullptr,mode) || mode!=b.original_shadow ||
            !ReadNullableObject(Contract("android.shadow_mesh_get"),b.renderer,proxy) || proxy!=b.original_shadow_mesh) return false;
    }
#endif
    return true;
}
bool CommitModelJob(ModelBuildJob& job,uint64_t frame) {
#if defined(__ANDROID__)
    // Legacy paired 1.6 skins have different bindposes on the two roots.
    // A hit in the UI mesh cache does not supply the World's vertex streams.
    if (job.asset!=job.ui_asset && !job.plan->data.skeletons.empty() &&
        !AwaitModelDecode(job)) return !job.invalid;
#endif
    auto permit=g_model_frame_budget.TryBegin(frame,{0,1,true,false});if (!permit) return true;
    if (ActiveSelectionKey(*job.mod.adapter)!=job.mod.selection_key) return JobFail(job,"selection changed before commit");
    if (!job.target.Get()) return JobFail(job,"target released before commit");
    const auto omitted=std::erase_if(job.bindings,[](const auto& b) {
        return b.omitted || !IsNativeObjectAlive(b.renderer) || !IsNativeObjectAlive(b.original_mesh);
    });
    if (job.bindings.empty()) return JobFail(job,"no independent binding available");
    if (!PrepareVisualRoot(job.ui_asset,job.plan->data,job.bindings))
        return JobFail(job,"visual root cannot be resolved");
    auto transaction=job.bindings;CompletedResource completed,ui_completed;
    completed.partial=ui_completed.partial=omitted!=0;
    void* paired_ui=nullptr;
#if defined(_WIN32)
    // Shadow handoff is optional; see PrepareResource for the same policy.
    // `transaction` is a copy of job.bindings and is only reassigned by
    // PrepareWindowsShadows on success, so a decline commits the replacement
    // without any shadow writes. Construction failure remains fatal.
    if (!PrepareWindowsShadows(*job.mod.adapter,job.plan->data,job.asset,transaction)) {
        if (g_construction->failed) return JobFail(job,"construction failed during Windows shadow preparation");
        Log("Windows shadow takeover skipped; model replacement continues with original projection");
    }
#endif
#if defined(__ANDROID__)
    if (!PrepareExplicitAndroidShadows(*job.mod.adapter,job.plan->data,job.asset,transaction))
        return JobFail(job,"explicit Android shadow ownership or transaction unavailable");
    if (job.asset!=job.ui_asset) {
        std::vector<PreparedBinding> world,ui;
        struct ReadyOverride {
            ReadyOverride(ModelBuildJob& j) {g_ready_resource=j.ui_asset;g_ready_bindings=&j.bindings;g_verified_mesh_space_roots={j.ui_asset,j.asset};}
            ~ReadyOverride() {g_ready_resource=nullptr;g_ready_bindings=nullptr;g_verified_mesh_space_roots={};}
        } ready(job);
        const auto& data=job.decoded?job.decoded->data:job.plan->data;
        if (!PrepareAndroidWorldResource(*job.mod.adapter,data,job.asset,world,&ui,&paired_ui,
            AndroidLodRelations(),AndroidLodAssetScope(),job.ui_asset))
            return JobFail(job,"Android world LOD1 preparation refused (see preceding adapter log)");
        // Adapter's geometry is shared, but each receiver has private materials.
        for (auto& b:world) {
            void* source=b.custom_materials;b.custom_materials=Invoke(Contract("array.clone"),source,nullptr);
            if (!b.custom_materials) return JobFail(job,"world material array clone failed");
            for (int i=0;i<ArrayLength(source);++i) {
                void* material=ArrayValue(source,i);void* copy=NewAsset(g_material_class.class_info);void* args[]{material};
                if (!copy || !InvokeVoid(Contract("material.copy"),copy,args) || !SetArrayValue(b.custom_materials,i,copy))
                    return JobFail(job,"world private material copy failed");
                if (!MaterialCopyCompatible(material,copy)) {
                    if (!job.mod.skip_validation) return JobFail(job,"world private material copy incompatible");
                    Log("Developer mode: world private material shader differs; continuing.");
                }
#if defined(__ANDROID__)
                if (!betterendfieldnext::AndroidAuditMaterialCopy(material,copy,ModelRuntimeDiagnosticsEnabled()) && !job.mod.skip_validation)
                    return JobFail(job,"world material copy audit failed");
#endif
            }
        }
        if (!RememberResource(*job.mod.adapter,job.asset,world,completed,job.mod.selection_key,true)) return JobFail(job,"world completion record failed");
        if (ui.empty()) ui=job.bindings;
        paired_ui=job.ui_asset;
        if (!RememberResource(*job.mod.adapter,paired_ui,ui,ui_completed,job.mod.selection_key,true)) return JobFail(job,"UI completion record failed");
        transaction=std::move(world);transaction.insert(transaction.end(),ui.begin(),ui.end());
    } else
#endif
    if (!RememberResource(*job.mod.adapter,job.asset,transaction,completed,job.mod.selection_key,true)) return JobFail(job,"completion record failed");
    if (job.scope.failed) return JobFail(job,"temporary object rooting failed");
    // Another role or a pacing-only edit can replace the registry while this
    // immutable Job remains valid. Carry the owner of these exact descriptors
    // into the published records even if the new registry uses a fresh copy.
    if (job.owner) {
        completed.adapter_owner=job.owner;
        if (paired_ui) ui_completed.adapter_owner=job.owner;
    }
    const bool force=g_force_apply_runtime.load();
    for (const auto& binding:transaction) if (!ModelBindingCurrent(binding,force)) {
        completed.rejected.push_back(binding.component_id);
        Log("Model receiver changed before commit, retaining C"+std::to_string(binding.component_id)+
            " on "+job.scope.resource_name);
    }
    if (job.scope.failed) return JobFail(job,"temporary object rooting failed before publish");
    g_completed.reserve(g_completed.size()+2);
    const auto result=PublishModelBindings(transaction,completed,paired_ui?&ui_completed:nullptr);
    if (result!=CommitResult::Committed) {
        if (result==CommitResult::RestoreFailed) {job.scope.published=true;Log("CRITICAL model async rollback failed; bound assets preserved");}
        return JobFail(job,result==CommitResult::RestoreFailed?"commit rollback failed":"renderer commit rejected and restored");
    }
    job.scope.published=true; // Set before any diagnostic/bookkeeping allocation.
#if defined(__ANDROID__)
    if (betterendfieldnext::AndroidMeshRollbackTest()) {
        bool restored=true;
        for (auto it=transaction.rbegin();it!=transaction.rend();++it) if (!RestorePreparedBinding(*it)) restored=false;
        job.scope.published=!restored;
        Log(std::string("Android renderer commit/restore ")+(restored?"PASS: ":"FAIL: ")+job.scope.resource_name);
        if (!restored) return JobFail(job,"rollback-test restore failed");
        for (auto& target:g_model_targets) if (target.root.Get()==job.asset) target.failed_selection=job.mod.selection_key;
        job.phase=ModelBuildJob::Phase::Done;return true;
    }
#endif
    PublishCompleted(std::move(completed),job.asset);
    if (paired_ui) PublishCompleted(std::move(ui_completed),paired_ui);
    for (auto& target:g_model_targets) {
        if (!target.root.Is(job.asset) && (!paired_ui || !target.root.Is(paired_ui))) continue;
        target.desired=job.mod.selection_key;
        target.verified_selection=job.mod.selection_key;
        target.next_verify_ms=GetTickCount64()+g_model_verify_interval_ms;
        target.failed_selection.clear();
    }
    for (auto& asset:job.publish) {
        if (std::none_of(transaction.begin(),transaction.end(),[&](const auto& b){return b.custom_mesh==asset.object;})) continue;
        try {PublishModelAsset(std::move(asset.key),asset.object,asset.donors,asset.bytes);} catch (...) { /* Cache is optional. */ }
    }
    Log("Model Ready committed frame="+std::to_string(frame)+" resource="+job.scope.resource_name+
        " meshHits="+std::to_string(job.mesh_hits)+" textureLiveHits="+std::to_string(job.texture_hits)+
        " uniqueTextures="+std::to_string(job.textures.size())+" textureRefs="+std::to_string(job.scope.texture_references));
    job.phase=ModelBuildJob::Phase::Done;return true;
}
// Keep a single-component failure visible to the existing synchronous retry.
// When another independent change is useful, omit this receiver only.
bool RetainModelComponent(ModelBuildJob& job,std::string reason) {
    if (!job.invalid && !job.scope.failed) for (size_t i=0;i<job.bindings.size();++i) {
        const auto& b=job.bindings[i];
        if (i==job.component || b.omitted) continue;
        const auto& c=job.plan->data.components[i];
        if ((c.info.flags&kComponentFlagNoGeometry) && !(c.info.flags&kComponentFlagHidden) &&
            c.keep_material_overrides.empty() && !b.saved_original) continue;
        auto& failed=job.bindings[job.component++];
        failed.omitted=true;
        job.palette_poses=nullptr;
        Log("Keeping previous renderer "+failed.receiver_key.path+": "+reason);
        return true;
    }
    return JobFail(job,std::move(reason));
}
bool AdvanceModelJob(ModelBuildJob& job,uint64_t frame) {
    ConstructionActivation activation(job.scope);
    using Phase=ModelBuildJob::Phase;
    if (job.phase==Phase::Decode) {
        if (!AwaitModelDecode(job)) return !job.invalid;
        job.phase=Phase::Capture;return true;
    }
    if (job.phase==Phase::Capture) {
        auto permit=g_model_frame_budget.TryBegin(frame,{0,1,true,false});if (!permit) return true;
        job.asset=job.target.Get();if (!job.asset) return JobFail(job,"target released before capture");
        job.scope.resource_name=ObjectName(job.asset);job.ui_asset=job.asset;
#if defined(__ANDROID__)
        if (!job.mod.adapter->explicit_resource && !job.mod.adapter->bem2 &&
            ResourceBaseName(job.scope.resource_name)==job.mod.adapter->world_resource) {
            // g_in_delivery supplies OriginalOnly for this synchronous donor acquisition.
            job.ui_asset=RootTemporary(betterendfieldnext::AndroidLoadUiDonor(job.mod.adapter->ui_resource,job.donor_handle,job.donor_handle_root));
            if (!job.ui_asset) return JobFail(job,"Android UI donor unavailable: "+std::string(job.mod.adapter->ui_resource));
        }
#endif
        if (!RootTemporary(job.asset)) return JobFail(job,"target rooting failed");
        if (!PrepareResource(*job.mod.adapter,job.plan->data,job.ui_asset,job.bindings,true))
            return JobFail(job,"generic receiver capture refused on "+ObjectName(job.ui_asset));
        job.phase=Phase::Mesh;return true;
    }
    if (job.phase==Phase::Mesh) {
        if (job.component==job.bindings.size()) {job.component=0;job.phase=Phase::Materials;return true;}
        const auto& c=job.plan->data.components[job.component];auto& b=job.bindings[job.component];
        if (b.omitted || (c.info.flags&kComponentFlagNoGeometry)) {++job.component;return true;}
        // The plan is metadata-only (vertex streams dropped). Palette bones and
        // bindposes need metadata only; the packed skin stream is validated from
        // the decoded payload immediately before an actual Mesh build below.
        // (Validating it from the plan rejected every geometry component.)
        if (!job.palette_poses && !PreparePalette(*job.mod.adapter,job.plan->data,job.ui_asset,c,b,job.bindings,
            job.palette_poses,job.mod.skip_validation,false))
            return RetainModelComponent(job,"palette preparation refused C"+std::to_string(c.info.component_id));
        void* poses=job.palette_poses;
        std::vector<void*> donors;const auto key=ModelMeshKey(job,job.component,poses,donors);
        if (key.empty()) return RetainModelComponent(job,"Mesh identity key unavailable C"+std::to_string(c.info.component_id));
        b.custom_mesh=BorrowModelAsset(key,donors);
        if (b.custom_mesh) {++job.mesh_hits;++job.component;job.palette_poses=nullptr;return true;}
        if (!AwaitModelDecode(job)) return !job.invalid;
        const auto& decoded=job.decoded->data.components[job.component];
        if (!decoded.static_mesh && !CheckSkinStream(decoded))
            return RetainModelComponent(job,"decoded skin stream invalid C"+std::to_string(c.info.component_id));
        const auto bytes=job.plan->mesh_bytes[job.component];
        auto permit=g_model_frame_budget.TryBegin(frame,{bytes,1,true,false});if (!permit) return true;
        job.scope.current_frame=frame;
        if (!g_model_build_mesh(decoded,DonorMesh(b),b.custom_mesh,poses))
            return RetainModelComponent(job,"Mesh build/readback refused C"+std::to_string(c.info.component_id));
        job.publish.push_back({key,b.custom_mesh,std::move(donors),bytes});++job.component;job.palette_poses=nullptr;return true;
    }
    if (job.phase==Phase::Materials) {
        if (job.component==job.bindings.size()) {job.phase=Phase::Texture;return true;}
        if (job.bindings[job.component].omitted) {++job.component;return true;}
        auto permit=g_model_frame_budget.TryBegin(frame,{0,1,true,false});if (!permit) return true;
        struct DeferredBinding {
            explicit DeferredBinding(ModelBuildJob& j) {g_binding_job=&j;g_deferred_texture=&StageModelTexture;}
            ~DeferredBinding() {g_binding_job=nullptr;g_deferred_texture=nullptr;}
        } deferred(job);
        const auto& c=job.plan->data.components[job.component];auto& b=job.bindings[job.component];
        if (!(c.info.flags&kComponentFlagNoGeometry)) {
            if (!PrepareDrawMaterials(c,b,job.bindings,job.plan->data))
                return RetainModelComponent(job,"draw material preparation refused C"+std::to_string(c.info.component_id));
        } else if (!PrepareKeepMaterials(c,b,job.plan->data))
            return RetainModelComponent(job,"keep material preparation refused C"+std::to_string(c.info.component_id));
        ++job.component;return true;
    }
    if (job.phase==Phase::Texture) {
        if (job.texture==job.textures.size()) {job.phase=Phase::Commit;return true;}
        auto& work=job.textures[job.texture];
        if (work.phase==0 && std::none_of(work.pins.begin(),work.pins.end(),
                [&](const auto& pin){return !job.bindings[pin.binding].omitted;})) {
            // Release a prefetched reservation before the next live upload.
            work.decode.Reset();++job.texture;return true;
        }
        if (AdvanceModelTexture(job,frame)) return true;
        if (job.invalid || job.scope.failed) return false;
        for (const auto& pin:work.pins) job.bindings[pin.binding].omitted=true;
        if (std::all_of(job.bindings.begin(),job.bindings.end(),[](const auto& b){return b.omitted;})) return false;
        if (job.pending_bytes) {job.scope.ReleaseDecoded(job.pending_bytes->size());job.pending_bytes.reset();}
        work.decode.Reset();
        Log("Keeping previous renderers for failed texture: "+job.failure);
        job.failure.clear();++job.texture;return true;
    }
    if (job.phase==Phase::Commit) return CommitModelJob(job,frame);
    return true;
}
const char* LoadPriorityName(LoadPriority priority) {
    return priority==LoadPriority::Foreground?"Foreground":priority==LoadPriority::Visible?"Visible":"Prewarm";
}
// Returns false when this target has no Job of its own yet (it waits behind
// its role's builder or a full queue) and must be offered again later.
bool ModelInstanceRebindPending(const CharacterAdapter& adapter);
bool EnqueueResourceBuild(void* asset,const EnabledMod& mod,LoadPriority priority=LoadPriority::Visible) {
    if (!IsGameObjectResource(asset)) return false;
    // A scene rebind can take several frames. Keep a later UI/world target
    // from recreating a Job while this role still has synchronous work queued.
    if (ModelInstanceRebindPending(*mod.adapter)) return false;
    for (const auto& job:g_model_jobs) if (job->target.Is(asset)) {
        job->priority=priority;if (job->ticket) g_model_loader->SetPriority(job->ticket,priority);
        if (g_texture_streamer) for (const auto& work:job->textures) if (work.decode) g_texture_streamer->SetPriority(work.decode,priority);
        return true;
    }
    // One builder per role: later template/clones attach using the published pool.
    for (const auto& job:g_model_jobs) if (SameAdapter(*job->mod.adapter,*mod.adapter)) {
        job->priority=std::max(job->priority,priority);
        if (job->ticket) g_model_loader->SetPriority(job->ticket,job->priority);return false;
    }
    if (g_model_jobs.size()>=5) {
        static unsigned logged=0;
        if (logged++<8) Log("Model Job deferred: queue full jobs="+std::to_string(g_model_jobs.size())+" resource="+ObjectName(asset));
        return false;
    }
    auto job=std::make_unique<ModelBuildJob>();job->mod=mod;job->owner=OwnAdapter(*mod.adapter);
    job->priority=priority;job->scope.delivery_mode="frame-sliced";
    job->file_lease=AcquireModelFileLease(mod.package);
    if (!job->file_lease) {Log("Model Job not queued: package unreadable "+mod.package.string());return true;}
    if (!job->target.Set(asset)) {Log("Model Job not queued: target weak reference failed");return true;}
    job->served=++g_model_service_serial;
    const bool cached=g_model_plans.contains(mod.selection_key);
    if (cached) {
        auto& plan=g_model_plans.at(mod.selection_key);
        job->plan=plan;job->plan->used=GetTickCount64();job->phase=ModelBuildJob::Phase::Capture;
    } else job->ticket=RequestModelCpu(mod,job->file_lease,priority);
    Log("Model Job queued resource="+ObjectName(asset)+" role="+std::string(mod.adapter->id)+
        " priority="+LoadPriorityName(priority)+" plan="+(cached?"cached":job->ticket?"decode-requested":"decode-pending")+
        " jobs="+std::to_string(g_model_jobs.size()+1));
    g_model_jobs.push_back(std::move(job));
    return true;
}
// The same prefab asset can be owned by adapters of different shapes across
// packages (a normal character adapter vs an explicit-resource adapter for the
// same uimodel/postmodel). Refresh the registered target's adapter when the
// active package changes so the pump does not treat the shared asset as an
// orphan of the disabled adapter and restore it to the original.
void RefreshModelTargetAdapter(void* asset,const EnabledMod& mod) {
    for (auto& target:g_model_targets) if (target.root.Get()==asset) {
        target.failed_selection.clear();
        if (!target.adapter || !SameAdapter(*target.adapter,*mod.adapter)) {
            target.owner=OwnAdapter(*mod.adapter);
            target.adapter=mod.adapter;
        }
    }
}
KnownModelTarget* RememberModelTarget(void* asset,const EnabledMod& mod) {
    if (!IsGameObjectResource(asset)) return nullptr;
    for (auto& target:g_model_targets) if (target.root.Get()==asset) {
        target.failed_selection.clear();
        if (!target.adapter || !SameAdapter(*target.adapter,*mod.adapter)) {
            target.owner=OwnAdapter(*mod.adapter);
            target.adapter=mod.adapter;
        }
        return &target;
    }
    if (g_model_targets.size()>=128) return nullptr;
    KnownModelTarget target;target.owner=OwnAdapter(*mod.adapter);target.adapter=mod.adapter;
    if (!target.root.Set(asset)) return nullptr;
    bool inactive=true;void* args[]{ModelRendererType(),&inactive};
    void* renderers=Invoke(Contract("game_object.renderers"),asset,args);
    const int count=ArrayLength(renderers);
    if (count<0 || count>4096) return nullptr;
    for (int i=0;i<count;++i) {
        WeakObject renderer;if (renderer.Set(ArrayValue(renderers,i))) target.renderers.push_back(std::move(renderer));
    }
    g_model_targets.push_back(std::move(target));
    return &g_model_targets.back();
}
void OnModelRegistryChanged(bool selections_changed,bool pacing_changed) {
    if (selections_changed || pacing_changed) g_upload_stats={};
    if (pacing_changed) {
        g_model_frame_budget=ModelFrameBudget(g_fast_loading);
        // A prefetch left by fast mode must not own the streamer's exclusive
        // allowance while the low-peak path waits for an earlier texture.
        if (!g_fast_loading) for (auto& job:g_model_jobs) {
            for (auto& work:job->textures) if (!work.phase && work.decode) {
                work.decode.Reset();work.decode_requested=false;
            }
        }
    }
    if (!selections_changed) return;
    const auto active=[](const std::string& key) {
        return std::any_of(g_registry.enabled.begin(),g_registry.enabled.end(),
            [&](const auto& mod){ return mod.selection_key==key; });
    };
    // Jobs have independent leases. An idle plan must not block uninstall.
    std::erase_if(g_model_plans,[&](const auto& entry){return !active(entry.first);});
    std::erase_if(g_payload_cache,[&](const auto& entry){return !active(entry.selection_key);});
    for (auto& target:g_model_targets) {
        if (!target.failed_selection.empty() && !active(target.failed_selection)) target.failed_selection.clear();
        if (!target.verified_selection.empty() && !active(target.verified_selection)) {
            target.verified_selection.clear();
            target.next_verify_ms=0;
        }
    }
}
void CancelModelJobs() {
    for (auto& job:g_model_jobs) if (job->ticket && g_model_loader) g_model_loader->Cancel(job->ticket);
    g_model_jobs.clear();
    std::lock_guard lock(g_model_delivery_mutex);g_model_deliveries.clear();
}
void InitializeModelJobs() {
    if (g_model_loader) return;
    AsyncBemLoader::Backend backend;
    backend.load=[](const BemRequest& request,uint64_t reservation,BemPocData& data,BemLoadStats& stats,std::string& error) {
        return LoadBem(request.path,data,error,request.appearance,&stats,request.skip_validation,
            request.loading_optimization,request.parameters,reservation,request.defer_texture_payloads,request.resource_id,BemLoadMode::Runtime);
    };
    g_model_loader=std::make_unique<AsyncBemLoader>(AsyncBemLoader::Config{},std::move(backend));
    if (!g_texture_streamer) g_texture_streamer=std::make_unique<TexturePayloadStreamer>();
}
// Last resort for a Job which failed after CPU decode succeeded: run the
// proven synchronous transaction once on this pump (same compatibility checks).
// A refused package is never retried in a loop; failed_selection gates it.
void RunSynchronousModelFallback(void* asset,const std::string& resource,const std::string& reason) {
    Log("Model fallback=synchronous resource="+resource+" reason="+reason);
    bool ok=false;
    try {ConstructionScope fallback;fallback.delivery_mode="synchronous-fallback";ok=ProcessResource(asset,fallback);}
    catch (const std::exception& error) {Log(std::string("Model synchronous fallback failed: ")+error.what());}
    catch (...) {Log("Model synchronous fallback failed with a native C++ exception.");}
    Log(std::string("Model fallback result=")+(ok?"committed":"refused")+" resource="+resource);
}
uint64_t g_model_next_status_ms=0;
bool ModelRootPosition(void* object,bool component,Float3& position) {
    if (!component && !IsGameObjectResource(object)) return false;
    void* transform=Invoke(Contract(component?"component.get_transform":"game_object.get_transform"),object,nullptr);
    Matrix4x4Raw matrix{};
    if (!transform || !InvokeValue(Contract("transform.local_to_world"),transform,nullptr,matrix)) return false;
    position={matrix.m[12],matrix.m[13],matrix.m[14]};
    return std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z);
}
// Upload order across the shared budget (refreshed every 100 ms): a visible
// receiver is Foreground; with a main camera, only the visible receiver nearest
// to it (normally the controlled character) stays Foreground and other visible
// team members become Visible. This is an ordering hint, not an identity claim.
void RefreshModelTargetPriorities(uint64_t now) {
    static uint64_t next_ms=0;
    if (now<next_ms && std::none_of(g_model_targets.begin(),g_model_targets.end(),[](const auto& t){return t.next_visibility_ms==0;})) return;
    next_ms=now+100;
    Float3 camera{};bool camera_known=false;
    if (auto* main=Contract("camera.get_main");main && main->resolved)
        if (void* cam=Invoke(main,nullptr,nullptr,false)) camera_known=ModelRootPosition(cam,true,camera);
    KnownModelTarget* nearest=nullptr;float nearest_distance=0;
    for (auto& target:g_model_targets) {
        target.next_visibility_ms=now+100;
        bool visible=false;
        for (const auto& weak:target.renderers) if (void* renderer=weak.Get()) {
            uint8_t value=0;
            if (InvokeValue(Contract("renderer.is_visible"),renderer,nullptr,value) && value) {visible=true;break;}
        }
        target.priority=visible?LoadPriority::Foreground:LoadPriority::Visible;
        Float3 position{};void* root=target.root.Get();
        if (visible && camera_known && root && ModelRootPosition(root,false,position)) {
            const float dx=position.x-camera.x,dy=position.y-camera.y,dz=position.z-camera.z,distance=dx*dx+dy*dy+dz*dz;
            if (!nearest || distance<nearest_distance) {nearest=&target;nearest_distance=distance;}
        }
    }
    if (nearest) for (auto& target:g_model_targets)
        if (&target!=nearest && target.priority==LoadPriority::Foreground) target.priority=LoadPriority::Visible;
}
// Hot switch only rebuilds registered receivers (delivered templates). Scene
// instances were cloned from a template before the switch and keep the
// previous generation's Mesh/material references; the game does not deliver
// them again. After the template Jobs of a new revision settle, one scan finds
// every renderer that still shows a Mesh this module generated for a role whose
// active selection differs. Previously restored instances also have verified
// root/adapter records: re-enable those directly even though their Mesh is now
// Original. Each root uses the synchronous transaction, one root per frame.
uint64_t g_instance_rebind_handled=0;
struct PendingInstanceRebind {
    StrongReference root;
    WeakObject refused_root;
    const CharacterAdapter* adapter=nullptr;
    std::shared_ptr<OwnedCharacterAdapter> adapter_owner;
    std::string selection_key;
    uint64_t revision=0,next_retry_ms=0;
    unsigned attempts=0;
    bool Set(void* object) {return root.Set(object);}
    void* Get() const {return root.handle?root.Get():refused_root.Get();}
    void ReleaseRetryRoot() {
        if (!root.handle) return;
        if (void* object=root.Get()) refused_root.Set(object);
        root.Set(nullptr);
    }
};
std::vector<std::unique_ptr<PendingInstanceRebind>> g_instance_rebind_queue,g_failed_instance_rebinds;
uint64_t g_instance_scan_retry_ms=0,g_instance_rebind_revision=0,g_failed_instance_prune_ms=0;
constexpr unsigned kInstanceRebindAttempts=3;
void ResetModelDiscovery();
void ResetInstanceRebinds() {
    ResetModelDiscovery();
    g_instance_rebind_queue.clear();g_failed_instance_rebinds.clear();
    g_instance_rebind_handled=0;g_instance_scan_retry_ms=0;g_instance_rebind_revision=0;g_failed_instance_prune_ms=0;
}
bool InstanceRebindOutstanding() {
    return !g_instance_rebind_queue.empty() || !g_failed_instance_rebinds.empty();
}
bool ModelInstanceRebindPending(const CharacterAdapter& adapter) {
    for (const auto& pending:g_instance_rebind_queue) if (void* root=pending->Get()) {
        const auto name=ObjectName(root);const auto base=ResourceBaseName(name);
        if (base==adapter.world_resource || base==adapter.ui_resource) return true;
    }
    return false;
}
int32_t ModelInstanceId(void* object) {
    int32_t id=0;
    return object && IsNativeObjectAlive(object) && InvokeValue(Contract("object.instance_id"),object,nullptr,id)?id:0;
}
bool InstanceRebindExhausted(void* asset) {
    if (g_failed_instance_rebinds.empty()) return false;
    const auto id=ModelInstanceId(asset);
    return id && std::any_of(g_failed_instance_rebinds.begin(),g_failed_instance_rebinds.end(),[&](const auto& failed) {
        return failed->adapter && failed->selection_key==ActiveSelectionKey(*failed->adapter) && ModelInstanceId(failed->Get())==id;
    });
}
enum class ModelDiscoveryPlatform { Windows, Android };
#if defined(__ANDROID__)
constexpr auto kModelDiscoveryPlatform=ModelDiscoveryPlatform::Android;
#else
constexpr auto kModelDiscoveryPlatform=ModelDiscoveryPlatform::Windows;
#endif
struct ModelAndroidDiscoveryRoute {
    void* (*load_ui)(const char*,void*&,uint32_t&)=nullptr;
    void (*release_ui)(void*&,uint32_t&)=nullptr;
    std::span<const GenericMatching::ExactLodRelation> relations;
    GenericMatching::AssetScope scope;
};
ModelAndroidDiscoveryRoute AndroidModelDiscoveryRoute() {
#if defined(__ANDROID__)
    return {[](const char* name,void*& handle,uint32_t& root) {
            return betterendfieldnext::AndroidLoadUiDonor(std::string(name),handle,root);
        },[](void*& handle,uint32_t& root) {
            betterendfieldnext::AndroidReleaseUiDonor(handle,root);handle=nullptr;root=0;
        },
        AndroidLodRelations(),AndroidLodAssetScope()};
#else
    return {};
#endif
}
bool BuildModelDiscoveryIndex(const CharacterAdapter& adapter,void* asset,
    std::vector<GenericRendererCandidate>& index,std::vector<GenericMatching::Candidate>& candidates,std::string& reason) {
    bool inactive=true;void* args[]{ModelRendererType(),&inactive};
    void* renderers=Invoke(Contract("game_object.renderers"),asset,args);
    if (!BuildGenericRendererIndex(adapter,asset,renderers,index,ModelRuntimeDiagnosticsEnabled()) || index.empty()) {reason="renderer-index-unavailable";return false;}
    for (const auto& entry:index) {
        GenericMatching::Candidate c;c.source_index=candidates.size();c.key=entry.key;c.renderer=entry.renderer;
        ReadGenericPristineMesh(adapter,asset,entry,c.pristine);candidates.push_back(std::move(c));
    }
    return true;
}
bool HasCompatibleAndroidLegacyWorld(const EnabledMod& mod,void* asset,std::string& reason,
    const ModelAndroidDiscoveryRoute& route) {
    const auto& adapter=*mod.adapter;
    if (!route.load_ui || !route.release_ui) {reason="Android-legacy-paired-donor-route-unavailable";return false;}
    void* handle=nullptr;uint32_t handle_root=0;
    struct ReleaseDonor {
        const ModelAndroidDiscoveryRoute& route;void*& handle;uint32_t& root;
        ~ReleaseDonor() {route.release_ui(handle,root);}
    } release{route,handle,handle_root};
    void* donor=RootTemporary(route.load_ui(adapter.ui_resource,handle,handle_root));
    if (!donor || !IsNativeObjectAlive(donor)) {reason="Android-legacy-UI-donor-unavailable";return false;}
    if (!IsGameObjectResource(donor) || ObjectName(donor)!=adapter.ui_resource) {
        reason="Android-legacy-UI-donor-identity-mismatch";return false;
    }
    std::vector<GenericRendererCandidate> ui_index,world_index;
    std::vector<GenericMatching::Candidate> ui_candidates,world_candidates;
    if (!BuildModelDiscoveryIndex(adapter,donor,ui_index,ui_candidates,reason) ||
        !BuildModelDiscoveryIndex(adapter,asset,world_index,world_candidates,reason)) return false;
    // Each legacy component must have a usable pair. A missing part on one
    // side cannot invalidate the other independently matched pairs.
    std::vector<std::pair<void*,void*>> pairs;
    std::unordered_map<void*,size_t> ui_uses,world_uses;
    for (size_t component=0;component<adapter.components.size();++component) {
        const auto& identity=adapter.components[component];
        const auto compatible=[&](void* root,const auto& index,const auto& candidate) {
            if (!mod.skip_validation && (!candidate.pristine.indices_known || !candidate.pristine.indices)) return false;
            const auto i=candidate.source_index;
            return i<index.size() && index[i].renderer==candidate.renderer && ArrayLength(index[i].bones)>0 &&
                !GenericCandidateContractError(root,index[i],false);
        };
        GenericMatching::Request ui_request{adapter.id,adapter.ui_resource,identity.name,
            GenericMatching::Region::Lod0,identity.indices,!mod.skip_validation,""};
        GenericMatching::RepairContext ui_context{adapter,donor,ui_candidates,uint32_t(component),ui_request,{}};
        const auto source=GenericMatching::SelectRepaired(ui_context,[&](const auto& c){return compatible(donor,ui_index,c);},
            [](const char* id,const char* note) {
                Log("Android legacy UI donor repaired: id="+std::string(id?id:"")+" note="+std::string(note?note:""));
            });
        if (source.status!=GenericMatching::MatchStatus::Matched) {
            if (reason.empty()) reason="Android-legacy-UI-donor="+std::string(identity.name)+
                DescribeGenericDonorFailure(donor,ui_index,ui_candidates,ui_request,source.status,false);
            continue;
        }
        const auto& source_candidate=ui_candidates[source.index];
        GenericMatching::LodCounterpart relation;
        const auto relation_status=GenericMatching::FindExactAndroidLod1Relation(route.relations,route.scope,
            adapter.id,adapter.ui_resource,adapter.world_resource,source_candidate.key.path,identity.name,relation);
        if (relation_status==GenericMatching::RelationStatus::Ambiguous) {reason="Android-legacy-ambiguous-LOD-relation";continue;}
        bool bounded=false;
        if (relation_status!=GenericMatching::RelationStatus::Matched && mod.skip_validation) {
            const auto match=GenericMatching::SelectBoundedAndroidLod1(world_candidates,
                {adapter.id,adapter.world_resource,source_candidate.key.path,identity.name},
                [&](const auto& c){return compatible(asset,world_index,c);});
            if (match.status==GenericMatching::MatchStatus::Ambiguous || match.status==GenericMatching::MatchStatus::InvalidIndex) {
                reason="Android-legacy-ambiguous-bounded-LOD-relation";continue;
            }
            if (match.status==GenericMatching::MatchStatus::Matched) {
                const auto& c=world_candidates[match.index];bounded=true;
                relation.target_path=c.key.path;relation.target_mesh=c.pristine.name;
                relation.target_indices=c.pristine.indices;relation.target_indices_known=c.pristine.indices_known;
            }
        }
        if (!bounded && relation_status!=GenericMatching::RelationStatus::Matched &&
            !GenericMatching::AndroidLod1Counterpart(source_candidate.key.path,relation)) {
            reason="Android-legacy-unsupported-UI-receiver-path";continue;
        }
        GenericMatching::Request world_request{adapter.id,adapter.world_resource,relation.target_mesh,
            GenericMatching::Region::Lod1,relation.target_indices,!mod.skip_validation && relation.target_indices_known,relation.target_path};
        GenericMatching::RepairContext world_context{adapter,asset,world_candidates,uint32_t(component),world_request,{}};
        const auto target=GenericMatching::SelectRepaired(world_context,[&](const auto& c){return compatible(asset,world_index,c);},
            [](const char* id,const char* note) {
                Log("Android legacy world receiver repaired: id="+std::string(id?id:"")+" note="+std::string(note?note:""));
            });
        if (target.status!=GenericMatching::MatchStatus::Matched) {
            if (reason.empty()) reason="Android-legacy-world-donor="+std::string(identity.name)+
                DescribeGenericDonorFailure(asset,world_index,world_candidates,world_request,target.status,false);
            continue;
        }
        auto* ui=source_candidate.renderer;
        auto* world=world_candidates[target.index].renderer;
        pairs.emplace_back(ui,world);
        ++ui_uses[ui];++world_uses[world];
    }
    for (const auto& [ui,world]:pairs) if (ui_uses.at(ui)==1 && world_uses.at(world)==1) {
        reason.clear();return true;
    }
    if (!pairs.empty()) reason="Android-legacy-duplicate-receivers";
    return false;
}
// Discovery has no decoded payload and does not construct a Mesh/material.
// Admit a root only for independently resolvable components. ProcessResource
// retains the complete per-receiver checks before publication.
bool HasCompatibleModelTarget(const EnabledMod& mod,void* asset,std::string& reason,
    ModelDiscoveryPlatform platform=kModelDiscoveryPlatform,
    const ModelAndroidDiscoveryRoute& android_route=AndroidModelDiscoveryRoute()) {
    reason.clear();
    if (!IsGameObjectResource(asset) || !IsNativeObjectAlive(asset)) {reason="not-live-GameObject";return false;}
    const auto& adapter=*mod.adapter;
    // Legacy Android world bindings use the paired UI LOD0 -> world LOD1
    // adapter. Their world mesh/count must never be compared to UI LOD0.
    if (platform==ModelDiscoveryPlatform::Android && !adapter.explicit_resource && !adapter.bem2 &&
        ResourceBaseName(ObjectName(asset))==adapter.world_resource)
        return HasCompatibleAndroidLegacyWorld(mod,asset,reason,android_route);
    if (platform==ModelDiscoveryPlatform::Windows && adapter.explicit_resource && adapter.receiver_lod!=0) {
        reason="unsupported-Windows-LOD";return false;
    }
    std::vector<GenericRendererCandidate> index;
    std::vector<GenericMatching::Candidate> candidates;
    if (!BuildModelDiscoveryIndex(adapter,asset,index,candidates,reason)) return false;
    std::unordered_map<void*,size_t> uses;
    for (size_t component=0;component<adapter.components.size();++component) {
        const auto& identity=adapter.components[component];
        if (adapter.explicit_resource && !GenericMatching::ReceiverLodAgrees(identity.receiver_path,adapter.receiver_lod)) {
            reason="receiver-resource-LOD-mismatch";continue;
        }
        GenericMatching::Request request{adapter.id,candidates.front().key.resource,identity.name,
            adapter.explicit_resource?GenericMatching::Region::Explicit:GenericMatching::Region::Lod0,
            identity.indices,!mod.skip_validation,adapter.explicit_resource?identity.receiver_path:""};
        bool legacy_aurora=false;
        const auto match=SelectCompatibleModelDonor(adapter,asset,index,candidates,uint32_t(component),identity.static_mesh,
            request,legacy_aurora);
        if (match.status!=GenericMatching::MatchStatus::Matched) {
            if (reason.empty()) reason="donor="+std::string(identity.name)+DescribeGenericDonorFailure(asset,index,candidates,request,match.status,identity.static_mesh);
            continue;
        }
        ++uses[index[match.index].renderer];
    }
    if (std::any_of(uses.begin(),uses.end(),[](const auto& entry){return entry.first && entry.second==1;})) {
        reason.clear();return true;
    }
    if (!uses.empty()) reason="duplicate-receivers";
    return false;
}
struct ModelDiscoveryScan {
    uint64_t revision=g_model_revision,started=GetTickCount64();
    StrongReference renderers;
    int32_t cursor=0,count=0;
    bool include_static=false;
    std::unordered_multimap<int32_t,const CharacterAdapter*> stale;
    std::unordered_map<const CharacterAdapter*,std::shared_ptr<OwnedCharacterAdapter>> owners;
    std::unordered_set<std::string> discover,retry_resources;
    std::unordered_set<int32_t> checked,queued;
    size_t found=0,restored=0,discovered=0,refused=0;
};
std::unique_ptr<ModelDiscoveryScan> g_model_discovery;
void ResetModelDiscovery() {g_model_discovery.reset();}
bool ModelDiscoveryInProgress() {return bool(g_model_discovery);}
bool ScanSceneInstancesForRebind(ModelDiscoveryPlatform platform=kModelDiscoveryPlatform,
    const ModelAndroidDiscoveryRoute& android_route=AndroidModelDiscoveryRoute()) {
    if (g_model_discovery && g_model_discovery->revision!=g_model_revision) ResetModelDiscovery();
    if (!g_model_discovery) g_model_discovery=std::make_unique<ModelDiscoveryScan>();
    auto& scan=*g_model_discovery;
    const auto queue_root=[&](void* object,const CharacterAdapter& previous,bool retired) {
        if (!IsGameObjectResource(object) || !IsNativeObjectAlive(object)) return;
        const auto name=ObjectName(object);const auto base=ResourceBaseName(name);
        if (base!=previous.world_resource && base!=previous.ui_resource) return;
        const int32_t id=ModelInstanceId(object);
        if (!id || scan.queued.contains(id)) return;
        const auto* active=g_registry.Match(base);
        const auto& role=active?*active->adapter:previous;
        if (active && active->adapter->bem2 && !retired && !active->PreparedFor(base) &&
                (active->attachment || active->adapter->components.empty())) {
            if (IsClonedModelInstanceRoot(object)) LivePrefab::Observe(object,base);
            else {LivePrefab::Track(object);WatchModelCloneSource(object);}
            scan.queued.insert(id);
            return;
        }
        auto reference=std::make_unique<PendingInstanceRebind>();
        if (!reference->Set(object)) return;
        reference->adapter=&role;reference->adapter_owner=OwnAdapter(role);reference->revision=g_model_revision;
        if (!reference->adapter_owner && scan.owners.contains(&role)) reference->adapter_owner=scan.owners.at(&role);
        reference->selection_key=ActiveSelectionKey(role);
        scan.queued.insert(id);
        // A later slice can find another clone after its prefab has already
        // started to build. Keep that current Job if both use the async path.
        // An owner about to be removed must not keep a builder of its own.
        const bool registered=std::any_of(g_model_targets.begin(),g_model_targets.end(),[&](const auto& target){return target.root.Is(object);});
        // Explicit world resources need not end in "_postmodel". The owner
        // lookup below also verifies that this is the entity's main root.
        const bool owner_reload=g_hot_switch_runtime.load() && base==role.world_resource &&
            base.find("_uimodel")==std::string_view::npos && (!active || !active->weapon) &&
            IsClonedModelInstanceRoot(object);
        const bool async=active && !ModelAsyncDeliveryBlocker(GetTickCount64());
        std::erase_if(g_model_jobs,[&](const auto& job) {
            if (!SameAdapter(*job->mod.adapter,role)) return false;
            if (async && job->mod.selection_key==active->selection_key &&
                (!owner_reload || !job->target.Is(object))) return false;
            if (job->ticket) g_model_loader->Cancel(job->ticket);
            // A template absent from FindAll is not necessarily in the rebind
            // queue. Its cancelled Job must not leave a false "already built"
            // desired key: admit it again once synchronous role work finishes.
            for (auto& target:g_model_targets) if (target.root.instance_id==job->target.instance_id) {
                target.desired.clear();target.verified_selection.clear();target.next_verify_ms=0;
            }
            Log("Hot switch template Job replaced by synchronous rebind resource="+name);
            return true;
        });
        // UI models are loaded asynchronously through UIModelLoader and keep the
        // proven in-place rebind path; owner reload covers Entity-owned world models.
        if (owner_reload) {
            std::string reason;
            if (QueueModelOwnerReload(object,std::string(base),reason)) {
                // The old clone is about to be removed by the game; never queue
                // an in-place rebuild for it.
                std::erase_if(g_model_targets,[&](const auto& target){return target.root.Is(object);});
                Log("Hot switch owner reload queued resource="+name+" revision="+std::to_string(g_model_revision)+
                    (reason=="already-queued"?" (already queued)":""));
                ++scan.found;
                return;
            }
            Log("Hot switch owner reload unavailable resource="+name+" reason="+reason+"; falling back to in-place rebind");
        }
        // A cached original may not get another _FinishWithAsset. Stage it
        // after enumeration so the next world/UI clone can select the new
        // private source. A private root is never itself a staging input.
        if ((active && active->PreparedFor(base) && name!=base) || std::any_of(g_completed.begin(),g_completed.end(),
            [&](const auto& record) {return record.private_prefab && record.root.Is(object);})) {
            std::erase_if(g_model_targets,[&](const auto& t){return t.root.Is(object);});
            return;
        }
        if (registered) g_instance_rebind_queue.push_back(std::move(reference));
        else g_instance_rebind_queue.insert(g_instance_rebind_queue.begin(),std::move(reference));
        ++scan.found;
    };
    const auto* game_object=Contract("component.get_game_object");
    if (!scan.renderers.handle) {
        for (const auto& pending:g_instance_rebind_queue) scan.queued.insert(ModelInstanceId(pending->Get()));
        for (const auto& pending:g_failed_instance_rebinds) scan.queued.insert(ModelInstanceId(pending->Get()));
        const auto include_role=[&](const CharacterAdapter& role) {
            scan.include_static|=std::any_of(role.components.begin(),role.components.end(),
                [](const auto& part){return part.static_mesh;});
        };
        for (const auto& record:g_completed) {
            if (!record.adapter || (!g_pending_model_resources.empty() &&
                !g_pending_model_resources.contains(record.adapter->world_resource) &&
                !g_pending_model_resources.contains(record.adapter->ui_resource))) continue;
            if (record.selection_key==ActiveSelectionKey(*record.adapter)) continue;
            // A verified root remains valid evidence even when the old
            // generation changed only materials and owns no generated Mesh.
            if (void* root=record.root.Get()) queue_root(root,*record.adapter,!record.selection_key.empty() || record.partial);
            if (record.selection_key.empty()) continue;
            for (const auto& binding:record.bindings) if (binding.generated_mesh && binding.mesh.instance_id) {
                scan.stale.emplace(binding.mesh.instance_id,record.adapter);
                scan.owners.try_emplace(record.adapter,record.adapter_owner);
            }
            include_role(*record.adapter);
        }
        scan.restored=scan.found;
        for (const auto& mod:g_registry.enabled) {
            for (const auto* name:{mod.adapter->world_resource,mod.adapter->ui_resource})
                if (g_pending_model_resources.contains(name)) {scan.discover.emplace(name);include_role(*mod.adapter);}
        }
        if (!scan.stale.empty() || !scan.discover.empty()) {
            // Don't enumerate static scenery for roles with skinned targets only.
            void* type=scan.include_static?ModelRendererType():g_skinned_renderer_class.type_object;
            void* args[]{type?type:ModelRendererType()};
            void* all=game_object && game_object->resolved && args[0]?
                Invoke(Contract("resources.find_all"),nullptr,args,false):nullptr;
            int32_t dimension=0;void* length_args[]{&dimension};
            if (!all || !InvokeValue(Contract("array.get_length"),all,length_args,scan.count) ||
                scan.count<0 || !scan.renderers.Set(all)) {
                Log("Hot switch instance discovery unavailable; queued known roots="+std::to_string(scan.found));
                ResetModelDiscovery();return false;
            }
        }
    }
    void* renderers=scan.renderers.Get();
    if (scan.count && !renderers) { ResetModelDiscovery();return false; }
    // One bounded slice per pump. Retain successful IDs across slices to
    // avoid re-queuing a root already committed earlier in the same scan.
    const auto until=std::chrono::steady_clock::now()+std::chrono::milliseconds(2);
    const int32_t first=scan.cursor;
    while (scan.cursor<scan.count) {
        const auto walked=scan.cursor-first;
        if (walked>=256 || (walked && std::chrono::steady_clock::now()>=until)) return false;
        ConstructionScope observation;
        void* renderer=ArrayValue(renderers,scan.cursor++);
        if (!IsModelRenderer(renderer) || !IsNativeObjectAlive(renderer)) continue;
        const auto old=scan.stale.empty()?scan.stale.end():scan.stale.find(ModelInstanceId(GetRendererMesh(renderer)));
        if (old==scan.stale.end() && scan.discover.empty()) continue;
        void* transform=Invoke(Contract("component.get_transform"),renderer,nullptr);
        for (int depth=0;transform && depth<64;++depth) {
            const auto name=ObjectName(transform);
            const std::string base(ResourceBaseName(name));
            const CharacterAdapter* previous=nullptr;
            if (old!=scan.stale.end()) {
                const auto [begin,end]=scan.stale.equal_range(old->first);
                for (auto it=begin;it!=end;++it)
                    if (base==it->second->world_resource || base==it->second->ui_resource) {previous=it->second;break;}
            }
            if (previous || scan.discover.contains(base)) {
                void* object=Invoke(game_object,transform,nullptr);
                if (!IsGameObjectResource(object)) break;
                const int32_t id=ModelInstanceId(object);
                if (!id || scan.queued.contains(id)) break;
                if (previous) {queue_root(object,*previous,true);break;}
                const auto* mod=g_registry.Match(base);
                if (!mod || !scan.checked.insert(id).second || IsCompletedResource(*mod->adapter,object,mod->selection_key)) break;
                // Completed private clones may have no in-place mesh records.
                // Do not replace a freshly loaded owner a second time.
                if (mod->UsesPrefab() && std::any_of(g_completed.begin(),g_completed.end(),[&](const auto& r) {
                    return r.private_prefab && r.selection_key==mod->selection_key && r.root.Is(object);
                })) break;
                std::string reason;
                if (mod->attachment || mod->PreparedFor(base) || HasCompatibleModelTarget(*mod,object,reason,platform,android_route)) {
                    const auto before=scan.found;queue_root(object,*mod->adapter,false);
                    if (scan.found!=before) ++scan.discovered;
                } else {
                    if (reason=="Android-legacy-UI-donor-unavailable") {
                        scan.retry_resources.emplace(mod->adapter->world_resource);
                        scan.retry_resources.emplace(mod->adapter->ui_resource);
                    }
                    if (scan.refused++<8) Log("Hot switch discovery refused resource="+name+" reason="+reason);
                }
                break;
            }
            transform=Invoke(Contract("transform.get_parent"),transform,nullptr);
        }
    }
    Log("Hot switch discovery resources="+std::to_string(scan.discover.size())+" rootsQueued="+std::to_string(scan.discovered)+
        " rootsRefused="+std::to_string(scan.refused));
    Log("Hot switch instance scan renderers="+std::to_string(scan.count)+" staleMeshes="+std::to_string(scan.stale.size())+
        " restoredRootsQueued="+std::to_string(scan.restored)+" instancesQueued="+std::to_string(scan.found)+
        " elapsedMs="+std::to_string(GetTickCount64()-scan.started));
    g_pending_model_resources=std::move(scan.retry_resources);
    ResetModelDiscovery();
    return g_pending_model_resources.empty();
}
void PumpInstanceRebind(uint64_t frame) {
    if (!g_hot_switch_runtime.load()) return;
    const auto now=GetTickCount64();
    if (g_instance_rebind_revision!=g_model_revision) {
        // A delayed donor retry must never postpone a newly accepted selection.
        g_instance_scan_retry_ms=0;
        // The same receiver may move from a paired legacy adapter to an
        // explicit resource (and back). Resolve its actual name again: looking
        // up the retired adapter would mistake both selections for "disabled".
        const auto refresh=[](PendingInstanceRebind& pending) {
            void* root=pending.Get();
            if (!root || !IsNativeObjectAlive(root) || !pending.adapter) return false;
            const auto name=ObjectName(root);
            const auto base=ResourceBaseName(name);
            if (base!=pending.adapter->world_resource && base!=pending.adapter->ui_resource) return false;
            const auto* mod=g_registry.Match(base);
            const auto selection=mod?mod->selection_key:std::string{};
            if (pending.selection_key==selection) return false;
            if (mod) {
                pending.adapter=mod->adapter;
                pending.adapter_owner=OwnAdapter(*mod->adapter);
            }
            pending.selection_key=selection;pending.revision=g_model_revision;
            pending.attempts=0;pending.next_retry_ms=0;
            return true;
        };
        for (auto& pending:g_instance_rebind_queue) refresh(*pending);
        // An unrelated role edit is not a new request for an exhausted root.
        for (auto failed=g_failed_instance_rebinds.begin();failed!=g_failed_instance_rebinds.end();) {
            if (refresh(**failed)) {
                g_instance_rebind_queue.push_back(std::move(*failed));failed=g_failed_instance_rebinds.erase(failed);
            } else ++failed;
        }
        g_instance_rebind_revision=g_model_revision;
    }
    // Exhausted requests retain their live roots as unresolved work, so a
    // failed disable cannot release the texture-pool lease prematurely. Native
    // destruction or a later normal successful delivery releases the record.
    if (now>=g_failed_instance_prune_ms) {
        std::erase_if(g_failed_instance_rebinds,[](const auto& failed) {
            void* asset=failed->Get();
            return !asset || !IsNativeObjectAlive(asset) ||
                (failed->adapter && IsCompletedResource(*failed->adapter,asset,ActiveSelectionKey(*failed->adapter)));
        });
        g_failed_instance_prune_ms=now+1000;
    }
    if (!g_instance_rebind_handled && g_pending_model_resources.empty()) {
        g_instance_rebind_handled=g_model_revision;return; // startup is not a switch
    }
    // The visible scene instance is rebound first. Registered templates are
    // rebuilt afterwards by their Jobs, which then reuse the instance's live
    // published textures instead of uploading them a second time.
    if (g_instance_rebind_handled!=g_model_revision && GetTickCount64()>=g_instance_scan_retry_ms) {
        bool scanned=false;
        try {scanned=ScanSceneInstancesForRebind();}
        catch (...) {ResetModelDiscovery();Log("Hot switch instance scan failed with a native exception");}
        if (scanned) {g_instance_rebind_handled=g_model_revision;g_instance_scan_retry_ms=0;}
        else g_instance_scan_retry_ms=ModelDiscoveryInProgress()?0:GetTickCount64()+1000;
    }
    if (g_instance_rebind_queue.empty()) return;
    const auto due=std::find_if(g_instance_rebind_queue.begin(),g_instance_rebind_queue.end(),[&](const auto& pending) {
        return pending->next_retry_ms<=now;
    });
    if (due==g_instance_rebind_queue.end()) return;
    // Registering a target does not consume the frame's only upload slot.
    auto async=g_model_loader && !(*due)->selection_key.empty() && !ModelAsyncDeliveryBlocker(now);
    auto permit=g_model_frame_budget.TryBegin(frame,{0,1,!async,false});
    if (!permit) return;
    auto reference=std::move(*due);
    g_instance_rebind_queue.erase(due);
    void* asset=reference->Get();
    if (!asset || !IsNativeObjectAlive(asset)) return;
    const auto name=ObjectName(asset);
    if (reference->adapter && ResourceBaseName(name)!=reference->adapter->world_resource &&
        ResourceBaseName(name)!=reference->adapter->ui_resource) return;
    if (const auto* mod=g_registry.Match(name);mod && mod->PreparedFor(ResourceBaseName(name))) {
        if (name!=ResourceBaseName(name) || PrivatePrefabRecord(asset)) return;
        if (StageCachedTemplate(asset,*mod,name)) {
            if (mod->PreparedFor(name))
                std::erase_if(g_model_targets,[&](const auto& target){return target.root.Is(asset);});
            return;
        }
        // A missing or stale local cache still permits the package's normal
        // geometry to bind on the original template, never on the live owner.
        if (mod->attachment || mod->adapter->components.empty()) return;
        async=false;
    }
    // With complete clone coverage, scene changes use the same worker and
    // per-frame upload permits as a fresh delivery. Keep the old renderer
    // visible until the new generation commits. Disabling needs no decode.
    if (async) {
        if (const auto* mod=g_registry.Match(name);mod && !mod->attachment && !mod->adapter->components.empty()) {
            if (auto* target=RememberModelTarget(asset,*mod)) {
                target->desired.clear();target->failed_selection.clear();
                target->verified_selection.clear();target->next_verify_ms=0;
                target->priority=LoadPriority::Foreground;
                return;
            }
        }
        permit.Finish();
        permit=g_model_frame_budget.TryBegin(frame,{0,1,true,false});
        if (!permit) {g_instance_rebind_queue.push_back(std::move(reference));return;}
    }
    bool ok=false;
    ++reference->attempts;
    struct RebindFlag {RebindFlag(){g_instance_rebind_active=true;}~RebindFlag(){g_instance_rebind_active=false;}} flag;
    try {ConstructionScope scope;scope.delivery_mode="hot-switch-instance";ok=ProcessResource(asset,scope);}
    catch (const std::exception& error) {Log(std::string("Hot switch instance rebind failed: ")+error.what());}
    catch (...) {Log("Hot switch instance rebind failed with a native C++ exception.");}
    if (ok) {
        const auto* active_mod=g_registry.Match(name);
        if (active_mod) RefreshModelTargetAdapter(asset,*active_mod);
        for (auto& target:g_model_targets) if (target.root.Is(asset)) {
            target.desired=active_mod?active_mod->selection_key:std::string{};
            target.verified_selection=target.desired;target.failed_selection.clear();
            target.next_verify_ms=GetTickCount64()+g_model_verify_interval_ms;
        }
    }
    const auto attempts=reference->attempts;
    const auto request_revision=reference->revision;
    if (!ok) {
        if (attempts<kInstanceRebindAttempts) {
            reference->next_retry_ms=GetTickCount64()+1000*attempts;
            g_instance_rebind_queue.push_back(std::move(reference));
        } else {
            reference->ReleaseRetryRoot();
            g_failed_instance_rebinds.push_back(std::move(reference));
        }
    }
    Log(std::string("Hot switch instance rebind ")+(ok?"committed":"refused")+" resource="+name+
        " attempt="+std::to_string(attempts)+" revision="+std::to_string(request_revision)+
        (ok?"":attempts<kInstanceRebindAttempts?" retry=pending":" retry=exhausted; previous bindings retained"));
}
#if defined(__ANDROID__)
bool BindAndroidUiSceneInstance(void* asset,const EnabledMod& mod,std::string& reason) {
    bool includeInactive=true;
    void* args[]{ModelRendererType(),&includeInactive};
    void* renderers=Invoke(Contract("game_object.renderers"),asset,args);
    const int count=ArrayLength(renderers);
    if (count<=0 || count>4096) {
        reason="UI renderer array unavailable";
        return false;
    }
    std::unordered_set<int32_t> meshIds;
    for (int i=0;i<count;++i) {
        const int32_t id=ModelInstanceId(GetRendererMesh(ArrayValue(renderers,i)));
        if (id) meshIds.insert(id);
    }
    const auto resourceId=PackageResourceId(*mod.adapter,asset);
    bool inheritedMesh=false;
    for (auto it=g_completed.rbegin();it!=g_completed.rend();++it) {
        const auto& source=*it;
        if (!SameAdapter(*source.adapter,*mod.adapter) || !source.animated_skeleton) continue;
        if (std::none_of(source.bindings.begin(),source.bindings.end(),[&](const auto& binding) {
            return binding.generated_mesh && meshIds.contains(binding.mesh.instance_id);
        })) continue;
        inheritedMesh=true;
        const auto& rig=*source.animated_skeleton;
        if (source.selection_key!=mod.selection_key ||
            (rig.description?rig.description->resource_id:rig.prop_resource_id)!=resourceId) continue;
        if (auto lineage=CaptureModelCloneLineage(source.root.Get(),true)) {
            if (AdoptObservedModelClone(asset,mod,*lineage,reason,true)) return true;
        }
    }
    if (inheritedMesh) {
        if (reason.empty()) reason="UI output mesh lineage unavailable";
        return false;
    }
    if (!HasCompatibleModelTarget(mod,asset,reason)) return false;
    ConstructionScope transaction;
    transaction.delivery_mode="android-ui-scene";
    if (ProcessResource(asset,transaction)) {
        if (std::any_of(g_completed.begin(),g_completed.end(),[&](const auto& record) {
            return record.animated_skeleton && record.selection_key==mod.selection_key && record.root.Is(asset);
        })) return true;
        reason="UI scene resource committed without an animated skeleton";
        return false;
    }
    reason="UI scene resource transaction refused";
    return false;
}

void ObserveAndroidUiSceneInstances(uint64_t frame,uint64_t now) {
    // Inspect only live UI model components, including reused scene objects
    // that never pass through the watched Instantiate methods.
    static uint64_t nextScan=0,revision=0;
    static std::unordered_map<int32_t,unsigned> attempts;
    if (now<nextScan || g_probe.sweep) return;
    nextScan=now+500;
    if (revision!=g_model_revision) {
        attempts.clear();
        revision=g_model_revision;
    }
    std::unordered_set<std::string> preparedUiResources;
    std::unordered_set<int32_t> bound;
    for (const auto& record:g_completed) {
        if (!record.animated_skeleton ||
            (!record.animated_skeleton->description && !record.animated_skeleton->prop_offsets)) continue;
        void* root=record.root.Get();
        if (!root) continue;
        const auto* mod=g_registry.Match(record.adapter->ui_resource);
        if (!mod || mod->selection_key!=record.selection_key ||
            !SameAdapter(*mod->adapter,*record.adapter)) continue;
        const auto name=ObjectName(root);
        if (ResourceBaseName(name)!=record.adapter->ui_resource) continue;
        preparedUiResources.emplace(record.adapter->ui_resource);
        bound.insert(record.root.instance_id);
    }
    if (preparedUiResources.empty()) {
        attempts.clear();
        return;
    }
    const auto* find=Contract("android.find_active_objects");
    const auto* gameObject=Contract("component.get_game_object");
    static BE_ResolvedClassV1 uiModel{};
    if (!uiModel.type_object && g_host && g_host->resolve_class)
        g_host->resolve_class(g_host->context,"Gameplay.Beyond.dll","Beyond.Gameplay.View","CharUIModelMono",&uiModel);
    if (!find || !find->resolved || !gameObject || !gameObject->resolved || !uiModel.type_object) {
        static bool reported=false;
        if (!reported) Log("BEM 1.6 Android UI scene query unavailable");
        reported=true;
        return;
    }
    void* args[]{uiModel.type_object};
    void* models=Invoke(find,nullptr,args);
    const int count=ArrayLength(models);
    if (!models || count<0 || count>512) return;

    const bool diagnostics=ModelRuntimeDiagnosticsEnabled();
    std::unordered_set<int32_t> active;
    bool processed=false;
    for (int i=0;i<count;++i) {
        void* component=ArrayValue(models,i);
        if (!component || !IsNativeObjectAlive(component)) continue;
        void* transform=Invoke(Contract("component.get_transform"),component,nullptr);
        for (int depth=0;transform && depth<32;++depth) {
            const auto name=ObjectName(transform);
            const auto base=ResourceBaseName(name);
            if (!preparedUiResources.contains(std::string(base))) {
                transform=Invoke(Contract("transform.get_parent"),transform,nullptr);
                continue;
            }
            const auto* mod=g_registry.Match(base);
            if (!mod) break;
            void* asset=Invoke(gameObject,transform,nullptr);
            const int32_t id=ModelInstanceId(asset);
            if (!id || !active.insert(id).second) break;
            auto [entry,first]=attempts.try_emplace(id,0);
            const bool alreadyBound=bound.contains(id);
            if (diagnostics && first) Log("BEM 1.6 Android UI scene observed resource="+name+
                " instance_id="+std::to_string(id)+" bound="+(alreadyBound?"1":"0"));
            if (alreadyBound || processed || entry->second>=3) break;
            auto permit=g_model_frame_budget.TryBegin(frame,{0,1,true,false});
            if (!permit) break;
            processed=true;
            ++entry->second;
            std::string reason;
            if (BindAndroidUiSceneInstance(asset,*mod,reason)) {
                WatchModelCloneSource(asset);
                if (mod->adapter->bem2) LivePrefab::Observe(asset,base);
                // Adopted legacy prefabs already own their inherited assets.
                // Do not register them for a second in-place update.
                if (mod->UsesPrefab() && PrivatePrefabRecord(asset)) break;
                if (auto* target=RememberModelTarget(asset,*mod)) {
                    target->desired=mod->selection_key;
                    target->verified_selection=mod->selection_key;
                    target->next_verify_ms=now+g_model_verify_interval_ms;
                }
                if (diagnostics) Log("BEM 1.6 Android UI scene bound resource="+name+" instance_id="+std::to_string(id));
            } else if (diagnostics || entry->second==1) {
                Log("BEM 1.6 Android UI scene refused resource="+name+" instance_id="+std::to_string(id)+" reason="+reason);
            }
            break;
        }
    }
    std::erase_if(attempts,[&](const auto& entry) {return !active.contains(entry.first);});
}
#endif

void PumpModelJobs(uint64_t frame) {
    if (g_model_frame==frame || !g_model_loader) return;
    g_model_frame=frame;
    const auto now=GetTickCount64();
    if (!g_model_pump_ms.exchange(now))
        Log("Model pump first run frame="+std::to_string(frame)+" thread="+std::to_string(GetCurrentThreadId())+
            " cloneCoverage="+(g_model_clone_coverage.load()?"complete":"none")+
            " deliveryMode="+(ModelAsyncDeliveryBlocker(now)?"synchronous":"async"));
    std::erase_if(g_model_plans,[&](const auto& entry){return entry.second.use_count()==1 && entry.second->used+kModelPlanIdleMs<=now;});
    struct DeliveryGuard {DeliveryGuard(){g_in_delivery=true;}~DeliveryGuard(){g_in_delivery=false;}} guard;
    std::vector<PendingModelDelivery> deliveries;
    {std::lock_guard lock(g_model_delivery_mutex);deliveries.swap(g_model_deliveries);}
    for (auto& delivery:deliveries) {
        void* asset=delivery.asset->Get();if (!asset || !IsNativeObjectAlive(asset)) continue;
        if (delivery.source) PrefabSources::ObserveClone(delivery.source->Get(),asset);
        if (!delivery.synchronous) {
            try {CaptureNativeProbe(asset);} catch (...) {Log("Native probe delivery failed");}
        }
        if (g_probe.sweep) continue;
        asset=ResolveLegacyModelReceiverRoot(asset);
        if (!asset || !IsNativeObjectAlive(asset)) continue;
        const auto name=ObjectName(asset);
        const EnabledMod* mod=g_registry.Match(name);
        std::string source_name;
        if (!mod && delivery.source) {source_name=ObjectName(delivery.source->Get());mod=g_registry.Match(source_name);}
        // An in-flight clone may arrive after its source was disabled.
        // Keep just a weak retirement record so the owner route can remove
        // its private hierarchy even without a registered mesh or mod.
        if (const auto& old=delivery.clone_lineage;old && old->private_prefab && old->adapter &&
            (!mod || old->selection_key!=mod->selection_key)) {
            if (g_hot_switch_runtime.load() && old->resource==ResourceBaseName(name) &&
                std::none_of(g_completed.begin(),g_completed.end(),[&](const auto& r){return r.root.Is(asset);})) {
                CompletedResource record;
                record.adapter=old->adapter;record.adapter_owner=old->owner;
                record.private_prefab=true;record.prefab_instance=true;record.selection_key=old->selection_key;
                if (record.root.Set(asset)) {
                    g_completed.emplace_back(std::move(record));
                    g_pending_model_resources.emplace(old->resource);
                    g_instance_rebind_handled=0;
                    ResetModelDiscovery();
                }
            }
            continue;
        }
        if (!mod) continue;
        if (delivery.clone_lineage && (delivery.clone_lineage->private_prefab || g_clone_support_runtime.load() || delivery.clone_lineage->animated_skeleton)) {
            std::string why;
            if ((delivery.clone_source_id && delivery.clone_source_id!=ModelInstanceId(delivery.source->Get())) ||
                !AdoptObservedModelClone(asset,*mod,*delivery.clone_lineage,why)) {
                Log("Experimental clone refused; current bindings retained: "+name+" reason="+(why.empty()?"source identity changed":why));
                continue;
            }
            WatchModelCloneSource(delivery.asset->Get());
        }
        if (mod->adapter->bem2 && (delivery.source || IsClonedModelInstanceRoot(asset))) {
            const auto role=ResourceBaseName(name);
            LivePrefab::Observe(asset,role==mod->adapter->world_resource || role==mod->adapter->ui_resource ?
                role : ResourceBaseName(source_name));
        }
        if (mod->attachment || (mod->adapter->bem2 && mod->adapter->components.empty()) ||
            (mod->PreparedFor(ResourceBaseName(name)) && IsClonedModelInstanceRoot(asset)) ||
            (delivery.clone_lineage && delivery.clone_lineage->private_prefab) ||
            std::any_of(g_completed.begin(),g_completed.end(),[&](const auto& record) {
                return record.private_prefab && record.root.Is(asset);
            })) continue;
        auto* target=RememberModelTarget(asset,*mod);
        if (target && delivery.clone_lineage && delivery.clone_lineage->animated_skeleton &&
            std::any_of(g_completed.begin(),g_completed.end(),[&](const auto& record) {
                return record.animated_skeleton && record.root.Is(asset) && record.selection_key==mod->selection_key;
            })) target->desired=mod->selection_key;
        if (target && delivery.synchronous) {
            // The synchronous transaction already handled this selection.
            target->desired=mod->selection_key;target->verified_selection.clear();
            if (!delivery.refused_selection.empty()) target->failed_selection=delivery.refused_selection;
        }
        if (ModelRuntimeDiagnosticsEnabled() || !target || !delivery.refused_selection.empty())
            Log("Model delivery registered resource="+name+(source_name.empty()?"":" source="+source_name)+
                " role="+std::string(mod->adapter->id)+" mode="+(delivery.synchronous?"after-synchronous":"async")+
                (delivery.refused_selection.empty()?"":" refused=true")+" targets="+std::to_string(g_model_targets.size())+
                (target?"":" (target table full)"));
    }
    std::erase_if(g_model_jobs,[&](const auto& job) {
        if (job->target.Get() && ActiveSelectionKey(*job->mod.adapter)==job->mod.selection_key) return false;
        if (job->ticket) g_model_loader->Cancel(job->ticket);
        Log("Model stale Job cancelled afterSubmittedBytes="+std::to_string(job->scope.texture_payload_bytes));return true;
    });
    std::erase_if(g_model_targets,[](const auto& target){return !target.root.Get();});
    RefreshModelTargetPriorities(now);
    // Only registered receivers are queried; no scene-wide discovery/scan.
    for (auto& target:g_model_targets) {
        void* asset=target.root.Get();const EnabledMod* mod=nullptr;
        if (InstanceRebindExhausted(asset)) continue;
        for (const auto& candidate:g_registry.enabled) if (SameAdapter(*candidate.adapter,*target.adapter)) {mod=&candidate;break;}
        // Switching from an in-place selection to a prepared prefab is a
        // template handoff. Do not launch a renderer job on the outgoing
        // instance in the frame before owner discovery gets to it.
        if (mod && (mod->prepared_world || mod->prepared_ui || mod->runtime_world || mod->runtime_ui) &&
            mod->PreparedFor(ResourceBaseName(ObjectName(asset)))) continue;
        if (!mod || mod->attachment || (mod->adapter->bem2 && mod->adapter->components.empty())) {
            target.verified_selection.clear();
            const bool animated=std::any_of(g_completed.begin(),g_completed.end(),[&](const auto& record) {
                return record.animated_skeleton && record.root.Is(asset);
            });
            if ((g_hot_switch_runtime.load() || animated) && !target.desired.empty()) {
                auto permit=g_model_frame_budget.TryBegin(frame,{0,1,true,false});
                if (permit && RestoreDisabledResource(asset,ObjectName(asset),*g_construction)) target.desired.clear();
            }
            continue;
        }
        if (target.verified_selection==mod->selection_key && now<target.next_verify_ms) continue;
        // Synchronous template mode: rebuild only for a new selection (hot
        // switch). Game/camera renderer toggles on a committed receiver must
        // not trigger another decode, so its bindings are not re-verified.
        if ((!g_model_clone_coverage.load() || g_clone_support_runtime.load()) && target.desired==mod->selection_key) continue;
        bool owns_record=false;
        for (const auto& record:g_completed) if (record.root.Is(asset) && record.selection_key==mod->selection_key) {owns_record=true;break;}
        // With synchronous template delivery a natural clone shares the
        // committed template's verified assets; it needs no private rebuild.
        const bool natural_clone_complete=!g_model_clone_coverage.load();
        if ((owns_record || natural_clone_complete) && IsCompletedResource(*mod->adapter,asset,mod->selection_key)) {
            target.desired=mod->selection_key;target.verified_selection=mod->selection_key;
            target.next_verify_ms=now+g_model_verify_interval_ms;continue;
        }
        target.verified_selection.clear();
        if (target.failed_selection==mod->selection_key) continue;
        // In synchronous template mode `desired` gates every later rebuild, so
        // it is recorded only once this target owns a Job (world and UI of one
        // role are built one after the other, never silently skipped).
        if (EnqueueResourceBuild(asset,*mod,target.priority)) target.desired=mod->selection_key;
    }
    PumpInstanceRebind(frame);
#if defined(__ANDROID__)
    ObserveAndroidUiSceneInstances(frame,now);
#endif
    // Round robin is shared by every observed role (four team roles plus UI).
    const bool fair=g_model_foreground_streak>=3 && std::any_of(g_model_jobs.begin(),g_model_jobs.end(),[](const auto& job){return job->priority!=LoadPriority::Foreground;});
    std::sort(g_model_jobs.begin(),g_model_jobs.end(),[&](const auto& a,const auto& b){
        if (!g_fast_loading && HasPendingModelUpload(*a)!=HasPendingModelUpload(*b))
            return HasPendingModelUpload(*a);
        if (a->priority!=b->priority) return fair?a->priority<b->priority:a->priority>b->priority;
        return a->served<b->served;
    });
    for (auto& job:g_model_jobs) {
        const auto before=g_model_frame_budget.Snapshot();
        const auto phase=job->phase;
        try {if (!AdvanceModelJob(*job,frame)) job->invalid=true;}
        catch (const std::exception& e) {job->invalid=true;JobFail(*job,std::string("exception: ")+e.what());}
        catch (...) {job->invalid=true;JobFail(*job,"native C++ exception");}
        if (job->phase!=phase && !job->invalid)
            Log("Model Job phase resource="+job->scope.resource_name+" "+ModelJobPhaseName(phase)+"->"+
                ModelJobPhaseName(job->phase)+" frame="+std::to_string(frame));
        job->served=++g_model_service_serial;
        const auto budget=g_model_frame_budget.Snapshot();
        if (budget.frame_id==frame && budget.steps>(before.frame_id==frame?before.steps:0))
            g_model_foreground_streak=job->priority==LoadPriority::Foreground?std::min(g_model_foreground_streak+1,3u):0;
        if (budget.frame_id==frame && (budget.heavy || budget.oversize)) break;
    }
    struct FailedModelJob { std::unique_ptr<StrongReference> asset; std::string resource,reason; };
    std::vector<FailedModelJob> fallbacks;
    std::erase_if(g_model_jobs,[&](auto& job){
        if (job->invalid) {
            void* target_asset=job->target.Get();
            for (auto& target:g_model_targets) if (target.root.Get()==target_asset) target.failed_selection=job->mod.selection_key;
            const auto resource=job->scope.resource_name.empty()&&target_asset?ObjectName(target_asset):job->scope.resource_name;
            Log("Model Job failed resource="+resource+" phase="+ModelJobPhaseName(job->phase)+
                " component="+std::to_string(job->component)+" texture="+std::to_string(job->texture)+
                " reason="+(job->failure.empty()?std::string("unspecified"):job->failure));
            if (job->decode_failed) Log("Model fallback skipped resource="+resource+" reason=package decode refused");
            else if (target_asset && ActiveSelectionKey(*job->mod.adapter)==job->mod.selection_key) {
                FailedModelJob failed{std::make_unique<StrongReference>(),resource,job->failure};
                if (failed.asset->Set(target_asset)) fallbacks.push_back(std::move(failed));
            }
        }
        return job->invalid || job->phase==ModelBuildJob::Phase::Done;
    });
    // Jobs (and their unpublished assets) are destroyed above before fallback.
    for (auto& failed:fallbacks) if (void* asset=failed.asset->Get())
        RunSynchronousModelFallback(asset,failed.resource,"async Job failed: "+failed.reason);
    if ((!g_model_jobs.empty() || !fallbacks.empty()) && now>=g_model_next_status_ms) {
        g_model_next_status_ms=now+5000;
        const auto cpu=g_model_loader->Snapshot();
        size_t pending=0;{std::lock_guard lock(g_model_delivery_mutex);pending=g_model_deliveries.size();}
        std::string phases;
        for (const auto& job:g_model_jobs) phases+=" "+(job->scope.resource_name.empty()?std::string(job->mod.adapter->id):job->scope.resource_name)+
            ":"+ModelJobPhaseName(job->phase);
        Log("Model queue frame="+std::to_string(frame)+" jobs="+std::to_string(g_model_jobs.size())+
            " targets="+std::to_string(g_model_targets.size())+" pendingDeliveries="+std::to_string(pending)+
            " droppedDeliveries="+std::to_string(g_model_deliveries_dropped.load())+
            " cpuPending="+std::to_string(cpu.pending)+" cpuActive="+std::to_string(cpu.active_workers)+
            " decodedLiveBytes="+std::to_string(cpu.live_decoded)+
            " textureDecodeLiveBytes="+std::to_string(g_texture_streamer?g_texture_streamer->Snapshot().live:0)+
            " textureDecodePeakBytes="+std::to_string(g_texture_streamer?g_texture_streamer->Snapshot().peak:0)+
            " clonesRegistered="+std::to_string(g_model_clones_registered.load())+
            " maxFrameUploadBytes="+std::to_string(std::exchange(ConstructionScope::global_max_frame_bytes,0))+phases);
    }
}
