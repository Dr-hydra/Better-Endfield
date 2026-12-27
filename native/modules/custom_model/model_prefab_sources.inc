// Read a character's game assets without creating a live actor. The two
// platforms use the same Beyond loader and their own installed resources.
namespace PrefabSources {
// Loading (and releasing) a dependency can enter _FinishWithAsset, or a
// synchronous Instantiate, while preparing another character. Complete those
// requests with the original asset. Never arm the outer owner for a donor.
struct NativeCall {
    bool delivery=std::exchange(g_in_delivery,true);
    bool staging=std::exchange(g_staging_prefab,true);
    OwnerPrefabRequest* request=std::exchange(g_owner_prefab_request,nullptr);
    ~NativeCall() {
        g_owner_prefab_request=request;
        g_staging_prefab=staging;
        g_in_delivery=delivery;
    }
};

// Both the owner-reload and cross-character paths receive a *boxed* handle.
// Dispose is required even when Get returned null or the wrong kind of asset.
void* Load(const std::string& path,void*& handle) {
    const auto* dispose=Contract("owner.asset_dispose");
    const auto* get=Contract("owner.asset_get");
    if (path.empty() || !dispose || !dispose->resolved || !get || !get->resolved ||
        !g_game_object_class.type_object || !g_host || !g_host->object_unbox || !g_host->string_new) return nullptr;
    NativeCall guard;
    uint8_t ready=0,busy=1;
    if (!InvokeValue(Contract("owner.resource_ready"),nullptr,nullptr,ready) || !ready ||
        !InvokeValue(Contract("owner.resource_busy"),nullptr,nullptr,busy) || busy) return nullptr;
    void* hashArgs[]{NewString(path.c_str())};
    const auto* create=Contract("path_hash.create");
    void* hash=hashArgs[0]?Invoke(create && create->resolved?create:Contract("path_hash.from_string"),nullptr,hashArgs):nullptr;
    void* raw=hash?g_host->object_unbox(g_host->context,hash):nullptr;
    if (!raw) return nullptr;
    uint8_t category=0;
    void* loadArgs[]{raw,g_game_object_class.type_object,&category};
    handle=Invoke(Contract("owner.load_asset"),nullptr,loadArgs);
    void* value=handle?g_host->object_unbox(g_host->context,handle):nullptr;
    return value?Invoke(get,value,nullptr):nullptr;
}

void Dispose(void* handle) noexcept {
    if (!handle || !g_host || !g_host->object_unbox || g_process_terminating.load()) return;
    try {
        NativeCall guard;
        if (void* raw=g_host->object_unbox(g_host->context,handle)) InvokeVoid(Contract("owner.asset_dispose"),raw,nullptr);
    } catch (...) {}
}

struct Lease {
    StrongReference box;
    ~Lease() {
        if (box.handle && g_host && g_weak_target && !g_process_terminating.load() &&
            g_pump_thread.load()==GetCurrentThreadId()) Dispose(g_weak_target(box.handle));
    }
};
struct Consumer {
    WeakObject root;
    std::vector<std::shared_ptr<Lease>> leases;
};
// The game owns its prefabs and clones. Hold the donor's asset handle, never
// a scene instance. A hidden pooled clone can outlive the original template.
std::unordered_map<int32_t,Consumer> consumers;
std::unordered_map<void*,WeakObject> borrowed;
bool HasRetained() {return !consumers.empty();}
bool HasBorrowed() {return !borrowed.empty();}

void ObserveClone(void* source,void* clone) noexcept {
    if (consumers.empty() || !source || !clone || source==clone) return;
    try {
        // Managed wrappers can be recreated while the GameObject survives.
        // Conversely a queued clone may still hold the wrapper of a source
        // that Unity destroyed during a same-frame hot switch.
        const auto id=ModelInstanceId(source);
        auto it=id?consumers.find(id):std::find_if(consumers.begin(),consumers.end(),[&](const auto& item) {
            return g_weak_target && g_weak_target(item.second.root.handle)==source;
        });
        if (it==consumers.end()) return;
        Consumer entry;
        if (!entry.root.Set(clone)) return;
        entry.leases=it->second.leases;
        const auto cloneId=entry.root.instance_id;
        consumers.insert_or_assign(cloneId,std::move(entry));
    } catch (...) {}
}

void Prune(bool stopping) {
    if (stopping) {borrowed.clear();consumers.clear();return;}
    std::erase_if(borrowed,[](const auto& item){return !item.second.Get();});
    if (consumers.empty()) return;
    std::unordered_set<void*> pending;
    if (g_weak_target) {
        // Registry refresh can precede this frame's clone notifications.
        // An unrelated delivery must not delay the release of a dead root.
        std::lock_guard lock(g_model_delivery_mutex);
        for (const auto& delivery:g_model_deliveries) if (delivery.source && delivery.source->handle)
            if (auto* source=g_weak_target(delivery.source->handle)) pending.insert(source);
    }
    std::erase_if(consumers,[&](const auto& item){
        const auto& root=item.second.root;
        return (pending.empty() || !pending.contains(g_weak_target(root.handle))) && !LiveTemplate(root);
    });
}

void Abandon() {
    // Shutdown may time out off the Unity thread. Never invoke game methods
    // there. Drop the managed pins after the normal pump-side Dispose pass.
    borrowed.clear();
    consumers.clear();
}

// A synchronous read may prime the game's cache. If this donor also has its
// own enabled package, its later appearance need not trigger another Finish.
// Wait for an actual game Instantiate before staging its separate selection.
void StageBorrowed(void* source) {
    if (borrowed.empty() || g_in_delivery || g_staging_prefab || g_probe.sweep) return;
    auto found=borrowed.find(source);
    if (found==borrowed.end() || !IsGameObjectResource(source) || !found->second.Is(source)) return;
    ConstructionScope scope;
    auto name=ObjectName(source);
    const auto* mod=g_registry.Match(name);
    if (!mod || !mod->adapter) return;
    NativeCall guard;
    if (mod->PreparedFor(name)) {
        StageCachedTemplate(source,*mod,name);
    } else if (!mod->attachment && !mod->adapter->components.empty() &&
        !IsCompletedResource(*mod->adapter,source,mod->selection_key) && ProcessResource(source,scope)) {
        WatchModelCloneSource(source);
    }
}

// Only a resource leaf can be selected. Paths always stay in the character
// directories; explicit roots cover variants such as chr_0037_minghe02.
std::string RootName(std::string_view character,std::string_view target,std::string_view receiver) {
    if (target.empty() || target=="auto")
        target=receiver=="ui" || receiver.ends_with("_uimodel")?"ui":"world";
    const auto valid=[](std::string_view value) {
        return !value.empty() && value.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_")==value.npos;
    };
    if (!valid(character)) return {};
    if (target=="world" || target=="ui")
        return std::string(character)+(target=="ui"?"_uimodel":"_postmodel");
    if (!valid(target) || (!target.ends_with("_uimodel") && !target.ends_with("_postmodel"))) return {};
    return std::string(target);
}

void* Original(void* object,const std::string& name) {
    if (!IsGameObjectResource(object) || !IsNativeObjectAlive(object)) return nullptr;
    if (const auto* cached=PrivatePrefabRecord(object)) object=LiveTemplate(cached->native_template);
    if (!object || ObjectName(object)!=name) return nullptr;
    // Compatibility mode may have written a legacy package *in place*.
    // Do not accidentally turn a native reference into a cross-package one.
    const auto id=ModelInstanceId(object);
    for (const auto& record:g_completed) if (id && record.root.instance_id==id &&
        (record.private_prefab || record.partial || !record.selection_key.empty())) return nullptr;
    return object;
}

struct Scope;
thread_local Scope* current=nullptr;
struct Scope {
    struct Source {
        StrongReference root;
        std::shared_ptr<Lease> lease;
        bool retained=false;
    };
    void* original;
    std::string_view receiver;
    std::unordered_map<std::string,Source> sources;
    ConstructionScope* assembly=g_construction;
    std::unordered_map<void*,LivePrefab::Paths> hierarchies;
    Scope* previous;
    Scope(void* root,std::string_view name):original(root),receiver(name),previous(std::exchange(current,this)) {}
    Scope(const Scope&)=delete;
    ~Scope() {current=previous;}

    void* Resolve(const std::string& name) {
        auto [it,first]=sources.try_emplace(name);
        auto& source=it->second;
        if (!first) return source.root.Get();
        if (name==receiver) {
            if (auto* object=Original(original,name);object && source.root.Set(object)) return object;
            return nullptr; // never synchronously request our own pending root
        }
        const std::string path=std::string("assets/beyond/dynamicassets/gameplay/")+
            (name.ends_with("_uimodel")?"prefabs/uimodels/":"actors/postmodels/characters/")+name+".prefab";
        auto lease=std::make_shared<Lease>();
        void* box=nullptr;
        void* loaded=Load(path,box);
        if (!box || !lease->box.Set(box)) {Dispose(box);return nullptr;}
        auto* object=Original(loaded,name);
        if (!object || !source.root.Set(object)) return nullptr;
        source.lease=std::move(lease);
        if (loaded==object) {
            WeakObject asset;
            if (asset.Set(object)) {
                borrowed.insert_or_assign(object,std::move(asset));
                g_has_template_inputs.store(true);
            }
        }
        if (ModelRuntimeDiagnosticsEnabled()) Log("BEM native source loaded resource="+name+" receiver="+std::string(receiver));
        return object;
    }

    void Publish(void* copy) {
        Consumer entry;
        for (auto& [name,source]:sources)
            if (source.retained && source.lease) entry.leases.push_back(source.lease);
        if (entry.leases.empty() || !entry.root.Set(copy)) return;
        const auto id=entry.root.instance_id;
        consumers.insert_or_assign(id,std::move(entry));
    }
};

void* Get(std::string_view character,std::string_view target) noexcept {
    if (!current || !g_weak_target || g_pump_thread.load()!=GetCurrentThreadId() || g_stopping.load()) return nullptr;
    try {
        const auto name=RootName(character,target,current->receiver);
        if (!name.empty()) return current->Resolve(name);
    } catch (...) {}
    return nullptr;
}
// Borrowed originals are read-only. Their indices can serve all copy and
// material operations in this build. Keep wrappers in the outer assembly
// scope even if the first request came from a temporary material scope.
const LivePrefab::Paths* Index(void* donorRoot) {
    if (!current || !current->assembly || !donorRoot) return nullptr;
    auto [it,first]=current->hierarchies.try_emplace(donorRoot);
    if (first) {
        ConstructionActivation scope(*current->assembly);
        if (!ReadResourceTransforms(donorRoot,it->second)) it->second.clear();
    }
    return it->second.empty()?nullptr:&it->second;
}
// Numeric material/cloth profiles release their handles on scope exit. Only
// successful imports which still point at game assets need this extra hold.
void Retain(void* donorRoot) {
    if (!current || !donorRoot) return;
    for (auto& [name,source]:current->sources)
        if (source.lease && source.root.Get()==donorRoot) source.retained=true;
}
} // namespace PrefabSources
