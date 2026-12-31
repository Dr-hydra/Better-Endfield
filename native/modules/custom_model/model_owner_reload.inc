// Experimental hot-switch owner reload.
//
// The cached template asset is refreshed in place with the same preparation as
// the first delivery. Live scene instances are NOT rebound in place: after the
// template refresh settles, the module asks the game's own model lifecycle to
// release and reload the owner's main model in two steps on the main update
// phase (not inside Unity's canvas render callback). The recreated instance
// then initializes EntityRenderHelper and its material cache from a clean
// state. Owners that cannot be traced to BaseModelComponent fall back to the
// existing in-place rebind.
std::atomic_bool g_owner_reload_runtime{false};
BE_ResolvedClassV1 g_base_model_component_class{};
BE_ResolvedClassV1 g_object_mono_class{};
BE_ResolvedFieldV1 g_object_mono_entity_field{};
BE_ResolvedFieldV1 g_game_instance_model_manager_field{};

bool ModelOwnerReloadContractsResolved() {
    return g_base_model_component_class.class_info && g_base_model_component_class.type_object &&
        g_object_mono_class.type_object && g_object_mono_entity_field.field_info &&
        Contract("component.get_component_in_parent") && Contract("component.get_component_in_parent")->resolved &&
        Contract("entity.get_model_com") && Contract("entity.get_model_com")->resolved &&
        Contract("model.remove_main_part") && Contract("model.remove_main_part")->resolved &&
        Contract("model.load_main_model_sync") && Contract("model.load_main_model_sync")->resolved;
}

void ResolveModelOwnerReloadClass() {
    g_base_model_component_class={};g_object_mono_class={};g_object_mono_entity_field={};
    if (!g_host || !g_host->resolve_class) return;
    BE_ResolvedClassV1 resolved{};
    if (g_host->resolve_class(g_host->context,"Gameplay.Beyond.dll","Beyond.Gameplay.View",
            "BaseModelComponent",&resolved)==BE_Result_Ok && resolved.class_info && resolved.type_object)
        g_base_model_component_class=resolved;
    else BE_LOG(Warn, "[OwnerReload] BaseModelComponent class unavailable; live instances keep in-place rebind");
    // BaseModelComponent is a plain C# object, not a UnityEngine.Component; it
    // is reached through the entity's ObjectMono component: ObjectMono.entity
    // -> Entity.get_modelCom().
    BE_ResolvedClassV1 mono{};
    if (g_host->resolve_class(g_host->context,"Gameplay.Beyond.dll","Beyond.Gameplay.Core",
            "ObjectMono",&mono)==BE_Result_Ok && mono.class_info && mono.type_object) {
        const BE_FieldDescriptorV1 entity_descriptor{"Gameplay.Beyond.dll","Beyond.Gameplay.Core",
            "ObjectMono","<entity>k__BackingField","Beyond.Gameplay.Core.Entity"};
        BE_ResolvedFieldV1 entity_field{};
        if (g_host->resolve_field && g_host->resolve_field(g_host->context,&entity_descriptor,&entity_field)==BE_Result_Ok &&
            entity_field.field_info) {
            g_object_mono_class=mono;g_object_mono_entity_field=entity_field;
        }
    }
    if (!g_object_mono_class.type_object || !g_object_mono_entity_field.field_info)
        BE_LOG(Warn, "[OwnerReload] ObjectMono/Entity binding unavailable; live instances keep in-place rebind");
    const BE_FieldDescriptorV1 manager_descriptor{"Gameplay.Beyond.dll","Beyond.Gameplay","GameInstance",
        "modelManager","Beyond.Gameplay.View.ModelManager"};
    BE_ResolvedFieldV1 manager_field{};
    if (g_host->resolve_field && g_host->resolve_field(g_host->context,&manager_descriptor,&manager_field)==BE_Result_Ok &&
        manager_field.field_info) g_game_instance_model_manager_field=manager_field;
}

void LogOwnerReloadApiState() {
    const auto resolved=[](const char* key) {
        const auto* contract=Contract(key);
        return contract && contract->resolved ? "1" : "0";
    };
    BE_LOG(Info, std::string("[OwnerReload] api modelPath=")+resolved("model.get_model_path")+
        " pathHash="+resolved("path_hash.from_string")+
        " pathHashCreate="+resolved("path_hash.create")+
        " instance="+resolved("game_instance.get_instance")+
        " discardPool="+resolved("model_manager.discard_pool")+
        " discardPoolUnload="+resolved("model_manager.discard_pool_unload")+
        " prefabProxyUnload="+resolved("prefab_proxy.try_unload")+
        " prefabProxyHook="+resolved("prefab_proxy.preload_hook")+
        " managerField="+(g_game_instance_model_manager_field.field_info?"1":"0"));
}

// Scene instances cloned from a prefab carry Unity's "(Clone)" suffix (or the
// module's "(Clone)#N" tag); delivered template assets do not.
bool IsClonedModelInstanceRoot(void* root) {
    if (!root) return false;
    return ObjectName(root).find("(Clone)")!=std::string::npos;
}

// Game prefab instances are cached by PrefabInstantiateProxy. A template that
// gained new BEM 1.6 skeleton nodes must not be re-instantiated from an older
// cached prefab instance, so observe proxies and ask the game to unload the
// matching ones before reloading the owner.
struct PrefabProxyWatch {
    WeakObject proxy;
    std::string path;
};
std::vector<PrefabProxyWatch> g_prefab_proxy_watch;
using PrefabPreloadHookFn=void(__fastcall*)(void*,bool,void*);
PrefabPreloadHookFn g_prefab_proxy_preload_original=nullptr;

void __fastcall PrefabProxyPreloadHook(void* self,bool asynchronous,void* method) {
    if (g_prefab_proxy_preload_original) g_prefab_proxy_preload_original(self,asynchronous,method);
    try {
        if (!self || g_prefab_proxy_watch.size()>=128) return;
        const auto* handles=Contract("prefab_proxy.asset_handles");
        if (!handles || !handles->resolved) return;
        void* asset_proxy=Invoke(handles,self,nullptr);
        if (!asset_proxy) return;
        std::string path;
        for (const char* key:{"asset_proxy.path_name","asset_proxy.path_name_impl"}) {
            const auto* get_path=Contract(key);
            if (get_path && get_path->resolved) {path=ManagedString(Invoke(get_path,asset_proxy,nullptr));if(!path.empty())break;}
        }
        if (path.empty()) return;
        if (path.find("postmodel")==std::string::npos && path.find("uimodel")==std::string::npos) return;
        for (auto& c:path) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (const auto& watch:g_prefab_proxy_watch)
            if (watch.path==path && watch.proxy.Get()==self) return;
        PrefabProxyWatch watch;
        if (watch.proxy.Set(self)) {watch.path=std::move(path);g_prefab_proxy_watch.push_back(std::move(watch));}
    } catch (...) {}
}

void InstallOwnerReloadProxyHooks() {
    if (!g_owner_reload_runtime.load()) return;
    const auto* preload=Contract("prefab_proxy.preload_hook");
    if (preload && preload->resolved && preload->pointer &&
        g_host->create_hook(g_host->context,kModuleId,preload->pointer,
            reinterpret_cast<void*>(&PrefabProxyPreloadHook),
            reinterpret_cast<void**>(&g_prefab_proxy_preload_original))==BE_Result_Ok && g_prefab_proxy_preload_original)
        BE_LOG(Warn, "[OwnerReload] prefab proxy preload hook installed");
    else BE_LOG(Warn, "[OwnerReload] prefab proxy preload hook unavailable");
}

void InvalidateOwnerPrefabProxies(const std::string& path) {
    std::string key=path;
    for (auto& c:key) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const auto* unload=Contract("prefab_proxy.try_unload");
    size_t matched=0,unloaded=0;
    for (auto it=g_prefab_proxy_watch.begin();it!=g_prefab_proxy_watch.end();) {
        if (it->path!=key) {++it;continue;}
        void* proxy=it->proxy.Get();
        if (!proxy) {it=g_prefab_proxy_watch.erase(it);continue;}
        ++matched;
        if (unload && unload->resolved) {
            void* args[]{proxy};uint8_t result=0;
            if (InvokeValue(unload,nullptr,args,result) && result) ++unloaded;
        }
        it=g_prefab_proxy_watch.erase(it);
    }
    BE_LOG(Warn, "Hot switch owner reload prefab proxy invalidate matched="+std::to_string(matched)+
        " unloaded="+std::to_string(unloaded)+" path="+path);
}

struct OwnerReloadTask {
    StrongReference root,component,entity;
    std::string resource;
    uint64_t revision=0,ready_ms=0,wait_started_ms=0;
    int32_t old_root_id=0;
    bool waiting_logged=false;
    unsigned step=0; // 0 = remove old main part; 1 = load; 2 = wait for the new root
    void* Root() const {return root.Get();}
    void* Component() const {return component.Get();}
};
std::vector<std::unique_ptr<OwnerReloadTask>> g_owner_reload_tasks;

void ResetModelOwnerReload() { g_owner_reload_tasks.clear(); g_prefab_proxy_watch.clear(); }

// Called during the scene scan (render phase): only read-only lookups here.
bool QueueModelOwnerReload(void* root,const std::string& resource,std::string& reason) {
    if (!root || !IsNativeObjectAlive(root) || !IsGameObjectResource(root)) {reason="root-invalid";return false;}
    if (!ModelOwnerReloadContractsResolved()) {reason="contracts-unavailable";return false;}
    // GetComponentInParent is declared on Component: call it on the root's
    // Transform, never on the GameObject wrapper (wrong native layout).
    void* transform=Invoke(Contract("game_object.get_transform"),root,nullptr);
    if (!transform || !IsNativeObjectAlive(transform)) {reason="transform-unavailable";return false;}
    void* mono_args[]{g_object_mono_class.type_object};
    void* object_mono=Invoke(Contract("component.get_component_in_parent"),transform,mono_args);
    if (!object_mono || !IsNativeObjectAlive(object_mono)) {reason="entity-mono-not-found";return false;}
    void* entity=RootTemporary(g_host->field_get_value_object(g_host->context,g_object_mono_entity_field.field_info,object_mono));
    if (!entity || !IsNativeObjectAlive(entity)) {reason="entity-not-found";return false;}
    void* component=Invoke(Contract("entity.get_model_com"),entity,nullptr);
    if (!component || !IsNativeObjectAlive(component)) {reason="model-component-not-found";return false;}
    // The component's current model must be the scanned root; refuse otherwise.
    if (const auto* get_model=Contract("model.get_model_go"); get_model && get_model->resolved) {
        void* current=Invoke(get_model,component,nullptr);
        if (current && current!=root) {reason="owner-model-mismatch("+ObjectName(current)+")";return false;}
    }
    const auto* instance_id=Contract("object.instance_id");
    int32_t component_id=0;
    if (instance_id && instance_id->resolved &&
        InvokeValue(instance_id,component,nullptr,component_id) && component_id) {
        for (const auto& task:g_owner_reload_tasks) {
            int32_t id=0;
            if (void* existing=task->Component(); existing &&
                InvokeValue(instance_id,existing,nullptr,id) && id==component_id) {
                reason="already-queued";return true;
            }
        }
    }
    auto task=std::make_unique<OwnerReloadTask>();
    if (!task->root.Set(root) || !task->component.Set(component) || !task->entity.Set(entity)) {reason="reference-failed";return false;}
    if (instance_id && instance_id->resolved) InvokeValue(instance_id,root,nullptr,task->old_root_id);
    task->resource=resource;task->revision=g_model_revision;
    g_owner_reload_tasks.push_back(std::move(task));
    reason="queued";
    return true;
}

// The delivered template asset keeps the exact resource name (clones carry
// "(Clone)"). Capturing its lineage lets the delivery pump adopt the recreated
// clone so BEM 1.6 skeleton bindings attach per instance.
void* FindOwnerReloadTemplate(const std::string& resource) {
    for (const auto& record:g_completed) {
        void* root=record.root.Get();
        if (root && IsNativeObjectAlive(root) && ObjectName(root)==resource) return root;
    }
    return nullptr;
}

// Rebind the game animation component to the recreated model root, then hand
// the new root to the normal delivery pipeline.
void FinishOwnerReload(OwnerReloadTask& task,void* component) {
    void* new_root=nullptr;
    if (const auto* get_model=Contract("model.get_model_go"); get_model && get_model->resolved)
        new_root=Invoke(get_model,component,nullptr);
    BE_LOG(Info, "Hot switch owner reload new root resource="+task.resource+
        " root="+(new_root?ObjectName(new_root):std::string("<none>")));
    if (const auto* get_animator=Contract("entity.get_animator_com");
        get_animator && get_animator->resolved && task.entity.Get()) {
        void* animator=Invoke(get_animator,task.entity.Get(),nullptr);
        const auto* get_data=Contract("animator.get_data");
        const auto* change=Contract("animator.change_animation_config");
        if (animator && get_data && get_data->resolved && change && change->resolved) {
            void* data=Invoke(get_data,animator,nullptr);
            if (data) {
                unsigned char resume=1;void* args[]{data,&resume};uint8_t result=0;
                const bool called=InvokeValue(change,animator,args,result);
                BE_LOG(Error, std::string("Hot switch owner reload animation rebind ")+(called&&result?"committed":"failed")+
                    " resource="+task.resource);
            } else BE_LOG(Warn, "Hot switch owner reload animation data unavailable resource="+task.resource);
        } else BE_LOG(Warn, "Hot switch owner reload animation contracts unavailable resource="+task.resource);
    }
    if (!g_registry.Match(task.resource)) {
        BE_LOG(Info, "Hot switch owner reload restored original resource="+task.resource);
        return;
    }
    if (new_root && IsNativeObjectAlive(new_root)) {
        const int32_t new_id=ModelInstanceId(new_root);
        bool registered=false;
        void* template_root=FindOwnerReloadTemplate(task.resource);
        if (template_root) {
            auto lineage=CaptureModelCloneLineage(template_root);
            if (lineage) {
                registered=RegisterModelDelivery(new_root,template_root,false,{},lineage,ModelInstanceId(template_root));
                WatchModelCloneSource(template_root);
            } else {
                BE_LOG(Warn, "Hot switch owner reload clone lineage unavailable resource="+task.resource);
                registered=RegisterModelDelivery(new_root,template_root,false);
            }
        } else {
            BE_LOG(Warn, "Hot switch owner reload template not found resource="+task.resource);
            registered=RegisterModelDelivery(new_root,nullptr,false);
        }
        BE_LOG(Info, "Hot switch owner reload delivery registered="+std::to_string(registered?1:0)+
            " newRootId="+std::to_string(new_id)+" resource="+task.resource);
    }
}

// Drop the game's pooled instances for this model path before reloading, the
// same way the game's own model switch does; otherwise the reload can hand
// back a recycled instance from an earlier generation.
void DiscardOwnerModelPool(void* component,const std::string& resource) {
    const auto* get_path=Contract("model.get_model_path");
    const auto* to_hash=Contract("path_hash.from_string");
    const auto* create_hash=Contract("path_hash.create");
    const auto* get_instance=Contract("game_instance.get_instance");
    const auto* discard=Contract("model_manager.discard_pool");
    const auto* discard_unload=Contract("model_manager.discard_pool_unload");
    const bool has_discard=discard && discard->resolved;
    const bool has_discard_unload=discard_unload && discard_unload->resolved;
    std::string path;
    if (get_path && get_path->resolved) path=ManagedString(Invoke(get_path,component,nullptr));
    if (path.empty()) path=resource;
    InvalidateOwnerPrefabProxies(path);
    if ((!to_hash || !to_hash->resolved) && (!create_hash || !create_hash->resolved)) {
        BE_LOG(Warn, "Hot switch owner reload pool discard skipped: path hash contracts unavailable resource="+resource);
        return;
    }
    if ((!has_discard && !has_discard_unload) || !g_game_instance_model_manager_field.field_info) {
        BE_LOG(Warn, std::string("Hot switch owner reload pool discard skipped: discard=")+(has_discard?"1":"0")+
            " discardUnload="+(has_discard_unload?"1":"0")+
            " managerField="+(g_game_instance_model_manager_field.field_info?"1":"0")+" resource="+resource);
        return;
    }
    void* text=NewString(path.c_str());
    void* hash_args[]{text};
    const MethodContract* converter=(to_hash && to_hash->resolved)?to_hash:create_hash;
    void* boxed=Invoke(converter,nullptr,hash_args);
    void* raw=boxed && g_host && g_host->object_unbox?g_host->object_unbox(g_host->context,boxed):nullptr;
    if (!raw) {BE_LOG(Error, "Hot switch owner reload pool discard skipped: path hash failed resource="+resource+" path="+path);return;}
    void* manager=nullptr;
    if (get_instance && get_instance->resolved) {
        void* instance=Invoke(get_instance,nullptr,nullptr);
        if (instance) manager=RootTemporary(g_host->field_get_value_object(g_host->context,
            g_game_instance_model_manager_field.field_info,instance));
    }
    if (!manager) manager=RootTemporary(g_host->field_get_value_object(g_host->context,
        g_game_instance_model_manager_field.field_info,nullptr));
    if (!manager || !IsNativeObjectAlive(manager)) {
        BE_LOG(Warn, "Hot switch owner reload pool discard skipped: ModelManager unavailable resource="+resource);
        return;
    }
    bool ok=false;
    const char* signature="1arg";
    if (has_discard) {
        void* args[]{raw};
        ok=InvokeVoid(discard,manager,args);
    } else {
        unsigned char unload_immediately=0;
        void* args[]{raw,&unload_immediately};
        ok=InvokeVoid(discard_unload,manager,args);
        signature="2arg";
    }
    BE_LOG(Error, std::string("Hot switch owner reload pool discard ")+(ok?"ok":"failed")+" signature="+signature+
        " resource="+resource+" path="+path);
}

// Driven from the PlayerLoop update phase, outside Unity's render callback.
void PumpOwnerReload() {
    if (g_owner_reload_tasks.empty()) return;
    // Template assets are refreshed by the synchronous rebind queue first.
    if (!g_instance_rebind_queue.empty()) return;
    const auto now=GetTickCount64();
    const auto due=std::find_if(g_owner_reload_tasks.begin(),g_owner_reload_tasks.end(),[&](const auto& task) {
        return task->ready_ms<=now;
    });
    if (due==g_owner_reload_tasks.end()) return;
    auto task=std::move(*due);g_owner_reload_tasks.erase(due);
    void* component=task->Component();
    if (!component || !IsNativeObjectAlive(component)) {
        BE_LOG(Warn, "Hot switch owner reload dropped resource="+task->resource+" reason=component-destroyed");return;
    }
    if (task->step==0) {
        BE_LOG(Info, "Hot switch owner reload step=remove resource="+task->resource+" root="+ObjectName(task->Root())+
            " rootId="+std::to_string(task->old_root_id));
        if (!InvokeVoid(Contract("model.remove_main_part"),component,nullptr)) {
            BE_LOG(Error, "Hot switch owner reload failed step=remove resource="+task->resource);return;
        }
        task->step=1;task->ready_ms=GetTickCount64()+80;
        g_owner_reload_tasks.push_back(std::move(task));
        return;
    }
    if (task->step==1) {
        BE_LOG(Info, "Hot switch owner reload step=load resource="+task->resource);
        DiscardOwnerModelPool(component,task->resource);
        if (!InvokeVoid(Contract("model.load_main_model_sync"),component,nullptr)) {
            BE_LOG(Error, "Hot switch owner reload failed step=load resource="+task->resource);return;
        }
        task->step=2;task->ready_ms=GetTickCount64()+16;task->wait_started_ms=GetTickCount64();
        g_owner_reload_tasks.push_back(std::move(task));
        return;
    }
    // Step 2: the game replaces the model root asynchronously; wait for
    // GetModelGo() to report a different live instance before rebinding.
    void* new_root=nullptr;
    if (const auto* get_model=Contract("model.get_model_go"); get_model && get_model->resolved)
        new_root=Invoke(get_model,component,nullptr);
    const int32_t new_id=new_root && IsNativeObjectAlive(new_root)?ModelInstanceId(new_root):0;
    if (!new_root || !IsNativeObjectAlive(new_root) || new_id==task->old_root_id) {
        if (!task->waiting_logged) {
            task->waiting_logged=true;
            BE_LOG(Info, "Hot switch owner reload waiting for new root resource="+task->resource+
                " oldRootId="+std::to_string(task->old_root_id)+" currentId="+std::to_string(new_id));
        }
        if (GetTickCount64()-task->wait_started_ms>5000) {
            BE_LOG(Error, "Hot switch owner reload failed step=wait resource="+task->resource+" timeoutMs=5000");
            return;
        }
        task->ready_ms=GetTickCount64()+16;
        g_owner_reload_tasks.push_back(std::move(task));
        return;
    }
    FinishOwnerReload(*task,component);
    BE_LOG(Info, "Hot switch owner reload committed resource="+task->resource+" revision="+std::to_string(task->revision)+
        " oldRootId="+std::to_string(task->old_root_id)+" newRootId="+std::to_string(new_id));
}
