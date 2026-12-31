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
BE_ResolvedClassV1 g_bundle_asset_proxy_class{};
BE_ResolvedFieldV1 g_bundle_asset_field{};
using SetBundleAssetFn=void(*)(void*,const void*,void*);
SetBundleAssetFn g_set_bundle_asset=nullptr;

bool ModelOwnerReloadContractsResolved() {
    return g_base_model_component_class.class_info && g_base_model_component_class.type_object &&
        g_object_mono_class.type_object && g_object_mono_entity_field.field_info &&
        Contract("component.get_component_in_parent") && Contract("component.get_component_in_parent")->resolved &&
        Contract("entity.get_model_com") && Contract("entity.get_model_com")->resolved &&
        Contract("model.get_model_go") && Contract("model.get_model_go")->resolved &&
        Contract("model.remove_main_part") && Contract("model.remove_main_part")->resolved &&
        Contract("model.load_main_model_sync") && Contract("model.load_main_model_sync")->resolved;
}

void ResolveModelOwnerReloadClass() {
    g_base_model_component_class={};g_object_mono_class={};g_object_mono_entity_field={};
    g_game_instance_model_manager_field={};g_bundle_asset_proxy_class={};
    g_bundle_asset_field={};g_set_bundle_asset=nullptr;
    if (!g_host || !g_host->resolve_class) return;
    g_host->resolve_class(g_host->context,"Common.Beyond.dll","Beyond.Resource.Runtime",
        "BundleLoader.AssetProxy",&g_bundle_asset_proxy_class);
    const BE_FieldDescriptorV1 asset{"Common.Beyond.dll","Beyond.Resource.Runtime",
        "BundleLoader.AssetProxy","m_asset","UnityEngine.Object"};
    if (g_bundle_asset_proxy_class.class_info && g_host->resolve_field && g_host->field_get_value_object &&
        g_host->resolve_field(g_host->context,&asset,&g_bundle_asset_field)==BE_Result_Ok && g_bundle_asset_field.field_info)
        g_set_bundle_asset=reinterpret_cast<SetBundleAssetFn>(
            GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),"il2cpp_field_set_value_object"));
    BE_ResolvedClassV1 resolved{};
    if (g_host->resolve_class(g_host->context,"Gameplay.Beyond.dll","Beyond.Gameplay.View",
            "BaseModelComponent",&resolved)==BE_Result_Ok && resolved.class_info && resolved.type_object)
        g_base_model_component_class=resolved;
    else Log("[OwnerReload] BaseModelComponent class unavailable; live instances keep in-place rebind");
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
        Log("[OwnerReload] ObjectMono/Entity binding unavailable; live instances keep in-place rebind");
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
    Log(std::string("[OwnerReload] api modelPath=")+resolved("model.get_model_path")+
        " pathHash="+resolved("path_hash.from_string")+
        " pathHashCreate="+resolved("path_hash.create")+
        " instance="+resolved("game_instance.get_instance")+
        " discardPool="+resolved("model_manager.discard_pool")+
        " discardPoolUnload="+resolved("model_manager.discard_pool_unload")+
        " prefabProxyUnload="+resolved("prefab_proxy.try_unload")+
        " prefabProxyHook="+resolved("prefab_proxy.preload_hook")+
        " prefabSource="+(g_set_bundle_asset?"1":"0")+
        " prefabInstance="+resolved("prefab_proxy.instance")+
        " proxyPathHash="+resolved("asset_proxy.path_hash")+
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
    WeakManagedReference proxy;
    int64_t path_hash=0;
};
// A proxy is a pooled managed object. Its native identity is the game's
// instanceUid, not UnityEngine.Object.GetInstanceID.
std::unordered_map<uint32_t,PrefabProxyWatch> g_prefab_proxy_watch;
std::mutex g_prefab_watch_mutex;
using PrefabPreloadHookFn=void(__fastcall*)(void*,bool,void*);
PrefabPreloadHookFn g_prefab_proxy_preload_original=nullptr;

bool ReadPrefabProxy(void* proxy,uint32_t& uid,int64_t& hash) {
    if (!proxy || !g_object_class || !g_bundle_asset_proxy_class.class_info) return false;
    uint8_t disposed=1;
    if (!InvokeValue(Contract("prefab_proxy.disposed"),proxy,nullptr,disposed) || disposed ||
        !InvokeValue(Contract("prefab_proxy.uid"),proxy,nullptr,uid)) return false;
    void* asset=Invoke(Contract("prefab_proxy.asset_handles"),proxy,nullptr);
    return asset && g_object_class(asset)==g_bundle_asset_proxy_class.class_info &&
        InvokeValue(Contract("asset_proxy.path_hash"),asset,nullptr,hash);
}

// _PreloadPrefab obtains its input from IAssetProxy.Get<GameObject>(). The
// synchronous Beyond branch can clone straight through an internal call.
// Borrow this one slot only while the original preload runs. Never change
// proxy identity, ref counts, callback lists or the persistent asset cache.
struct PrefabProxyInput {
    void* proxy=nullptr;
    void* saved=nullptr;
    void* input=nullptr;
    bool changed=false;
    void* Read() const {
        return g_host->field_get_value_object(g_host->context,g_bundle_asset_field.field_info,proxy);
    }
    void Select(void* self,OwnerPrefabRequest* request) {
        if (request) ++request->proxy_calls;
        if (!g_object_class || !g_bundle_asset_field.field_info || !g_host->field_get_value_object) return;
        proxy=Invoke(Contract("prefab_proxy.asset_handles"),self,nullptr,false);
        if (!proxy || g_object_class(proxy)!=g_bundle_asset_proxy_class.class_info) return;
        saved=RootTemporary(Read());
        if (!IsGameObjectResource(saved)) return;
        if (!request && !g_has_template_inputs.load(std::memory_order_relaxed)) {
            input=saved;
            return;
        }
        if (!IsNativeObjectAlive(saved)) return;
        input=request?request->Select(saved):SelectTemplateInput(saved);
        if (!input || (request && input!=request->selected) || input==saved) return;
        if (!g_set_bundle_asset) {input=nullptr;return;}
        // Preparing a template can itself load donors. Recheck ownership.
        if (Read()!=saved) {input=nullptr;return;}
        changed=true;
        g_set_bundle_asset(proxy,g_bundle_asset_field.field_info,input);
        if (Read()!=input) {
            Log("Prefab proxy did not accept the selected template resource="+ObjectName(saved));
            input=nullptr;
        }
    }
    ~PrefabProxyInput() {
        if (!changed) return;
        // A nested unload or recycle owns the slot if its value changed.
        try {
            if (input && Read()==input) g_set_bundle_asset(proxy,g_bundle_asset_field.field_info,saved);
        } catch (...) {}
    }
};

void __fastcall PrefabProxyPreloadHook(void* self,bool asynchronous,void* method) {
    auto* request=g_owner_prefab_request;
    if (g_enabled.load() && !g_stopping.load() && ((request && g_in_delivery) ||
        (!g_in_delivery && (g_has_template_inputs.load(std::memory_order_relaxed) ||
            (g_has_prefab_routes.load() && g_model_clone_watch_size.load(std::memory_order_relaxed))) &&
            g_pump_thread.load()==GetCurrentThreadId()))) {
        ConstructionScope roots;
        PrefabProxyInput scope;
        try {scope.Select(self,request);} catch (...) {Log("Hot switch prefab proxy source unavailable");}
        if (g_prefab_proxy_preload_original) g_prefab_proxy_preload_original(self,asynchronous,method);
        bool observe=request && scope.input && scope.input==request->selected;
        if (!request && scope.input) {
            std::lock_guard lock(g_model_clone_watch_mutex);
            observe=g_model_clone_watch.contains(scope.input);
        }
        if (observe) {
            void* instance=Invoke(Contract("prefab_proxy.instance"),self,nullptr,false);
            if (request) request->Observe(scope.input,instance);
            else NoteModelClone(scope.input,instance,"prefab_proxy");
        }
    } else if (g_prefab_proxy_preload_original) g_prefab_proxy_preload_original(self,asynchronous,method);
    if (!g_enabled.load() || g_stopping.load() || !g_owner_reload_runtime.load() ||
        g_pump_thread.load()!=GetCurrentThreadId()) return;
    try {
        uint32_t uid=0;
        PrefabProxyWatch watch;
        if (!ReadPrefabProxy(self,uid,watch.path_hash) || !watch.proxy.Set(self)) return;
        std::lock_guard lock(g_prefab_watch_mutex);
        g_prefab_proxy_watch.insert_or_assign(uid,std::move(watch));
    } catch (...) {}
}

void InstallOwnerReloadProxyHooks() {
    if (!g_owner_reload_runtime.load() && !g_model_clone_hooks_requested) return;
    const auto* preload=Contract("prefab_proxy.preload_hook");
    if (preload && preload->resolved && preload->pointer &&
        g_host->create_hook(g_host->context,kModuleId,preload->pointer,
            reinterpret_cast<void*>(&PrefabProxyPreloadHook),
            reinterpret_cast<void**>(&g_prefab_proxy_preload_original))==BE_Result_Ok && g_prefab_proxy_preload_original)
        Log("[OwnerReload] prefab proxy preload hook installed");
    else Log("[OwnerReload] prefab proxy preload hook unavailable");
}

void PruneOwnerPrefabProxies() {
    std::lock_guard lock(g_prefab_watch_mutex);
    std::erase_if(g_prefab_proxy_watch,[](const auto& item) {
        const auto& weak=item.second.proxy;
        return !weak.handle || !g_weak_target || !g_weak_target(weak.handle);
    });
}

void InvalidateOwnerPrefabProxies(void* raw_path) {
    int64_t wanted=0;
    void* args[]{raw_path};
    if (!raw_path || !InvokeValue(Contract("path_hash.value"),nullptr,args,wanted)) return;
    std::vector<std::pair<uint32_t,PrefabProxyWatch>> candidates;
    {
        std::lock_guard lock(g_prefab_watch_mutex);
        for (auto it=g_prefab_proxy_watch.begin();it!=g_prefab_proxy_watch.end();) {
            if (it->second.path_hash!=wanted) {++it;continue;}
            candidates.emplace_back(it->first,std::move(it->second));
            it=g_prefab_proxy_watch.erase(it);
        }
    }
    // Do not hold an iterator or the watch lock while entering the game.
    for (auto& [uid,watch]:candidates) {
        void* proxy=watch.proxy.Get();
        uint32_t current=0;int64_t hash=0;
        if (!ReadPrefabProxy(proxy,current,hash) || current!=uid || hash!=wanted) continue;
        void* unload_args[]{proxy};uint8_t result=0;
        if (!InvokeValue(Contract("prefab_proxy.try_unload"),nullptr,unload_args,result) || !result) {
            std::lock_guard lock(g_prefab_watch_mutex);
            g_prefab_proxy_watch.try_emplace(uid,std::move(watch));
        }
    }
}

struct OwnerReloadTask {
    StrongReference root,component,entity,source;
    int32_t observed_instance=0;
    uint32_t entity_uid=0;
    std::string resource;
    std::string loaded_selection;
    uint64_t revision=0,ready_ms=0,wait_started_ms=0;
    int32_t old_root_id=0;
    bool waiting_logged=false;
    unsigned load_attempts=0;
    unsigned step=0; // 0 = remove old main part; 1 = load; 2 = wait for the new root
    void* Root() const {return root.Get();}
    void* Component() const {return component.Get();}
};
std::vector<std::unique_ptr<OwnerReloadTask>> g_owner_reload_tasks;

void ResetModelOwnerReload() {
    g_owner_reload_tasks.clear();
    std::lock_guard lock(g_prefab_watch_mutex);
    g_prefab_proxy_watch.clear();
}

bool OwnerEntityValid(void* entity,uint32_t& uid) {
    uint8_t valid=0;
    return entity && InvokeValue(Contract("entity.is_valid"),entity,nullptr,valid) && valid &&
        InvokeValue(Contract("entity.uid"),entity,nullptr,uid);
}

// Share the same read-only, instance-specific ownership proof between
// reloading and visual animation. Animation never needs the removal APIs.
bool FindModelOwner(void* root,void*& entity,void*& component,int32_t& root_id,uint32_t& uid,std::string& reason) {
    if (!g_object_mono_class.type_object || !g_object_mono_entity_field.field_info ||
        !g_host || !g_host->field_get_value_object) {reason="entity-contract-unavailable";return false;}
    // GetComponentInParent is declared on Component: call it on the root's
    // Transform, never on the GameObject wrapper (wrong native layout).
    void* transform=Invoke(Contract("game_object.get_transform"),root,nullptr);
    if (!transform || !IsNativeObjectAlive(transform)) {reason="transform-unavailable";return false;}
    void* mono_args[]{g_object_mono_class.type_object};
    void* object_mono=Invoke(Contract("component.get_component_in_parent"),transform,mono_args);
    if (!object_mono || !IsNativeObjectAlive(object_mono)) {reason="entity-mono-not-found";return false;}
    entity=RootTemporary(g_host->field_get_value_object(g_host->context,g_object_mono_entity_field.field_info,object_mono));
    // Entity and ModelComponent inherit System.Object. Unity's native-object
    // validity and instance-ID calls are only correct for the scene root.
    if (!OwnerEntityValid(entity,uid)) {reason="entity-not-found";return false;}
    component=Invoke(Contract("entity.get_model_com"),entity,nullptr);
    if (!component) {reason="model-component-not-found";return false;}
    void* current=Invoke(Contract("model.get_model_go"),component,nullptr);
    root_id=ModelInstanceId(root);
    if (!root_id || !current || !IsGameObjectResource(current) || ModelInstanceId(current)!=root_id) {
        reason="owner-model-mismatch";return false;
    }
    return true;
}

void* LivePrefab::OwnerAnimator(void* root) {
    void* entity=nullptr;void* component=nullptr;int32_t id=0;uint32_t uid=0;std::string reason;
    if (!FindModelOwner(root,entity,component,id,uid,reason)) return nullptr;
    auto* controller=Invoke(Contract("entity.get_animator_com"),entity,nullptr,false);
    auto* animator=controller?Invoke(Contract("prefab.owner_animator"),controller,nullptr,false):nullptr;
    return animator && IsNativeObjectAlive(animator)?animator:nullptr;
}

// Called during the scene scan (render phase): only read-only lookups here.
bool QueueModelOwnerReload(void* root,const std::string& resource,std::string& reason) {
    if (!root || !IsNativeObjectAlive(root) || !IsGameObjectResource(root)) {reason="root-invalid";return false;}
    if (!ModelOwnerReloadContractsResolved()) {reason="contracts-unavailable";return false;}
    if (!g_skeleton_valid_order || !g_original_skeleton_early) {reason="player-loop-unavailable";return false;}
    void* entity=nullptr;void* component=nullptr;int32_t root_id=0;uint32_t uid=0;
    if (!FindModelOwner(root,entity,component,root_id,uid,reason)) return false;
    for (const auto& task:g_owner_reload_tasks) {
        if (task->Component()==component && task->entity.Get()==entity && task->entity_uid==uid) {
            task->revision=g_model_revision;
            if (task->step==0 && task->old_root_id!=root_id) {
                if (!task->root.Set(root)) {reason="reference-failed";return false;}
                task->old_root_id=root_id;
            }
            task->resource=resource;
            reason="already-queued";return true;
        }
    }
    auto task=std::make_unique<OwnerReloadTask>();
    if (!task->root.Set(root) || !task->component.Set(component) || !task->entity.Set(entity)) {reason="reference-failed";return false;}
    task->old_root_id=root_id;task->entity_uid=uid;
    task->resource=resource;task->revision=g_model_revision;
    g_owner_reload_tasks.push_back(std::move(task));
    reason="queued";
    return true;
}

// The delivered template asset keeps the exact resource name (clones carry
// "(Clone)"). Capturing its lineage lets the delivery pump adopt the recreated
// clone so BEM 1.6 skeleton bindings attach per instance.
void* FindOwnerReloadTemplate(const std::string& resource) {
    const auto* active=g_registry.Match(resource);
    for (auto it=g_completed.rbegin();it!=g_completed.rend();++it) {
        if (it->prefab_instance) continue; // A pooled clone may have lost the "(Clone)" suffix.
        if (it->private_prefab && (!active || active->selection_key!=it->selection_key)) continue;
        void* root=it->root.Get();
        if (root && IsNativeObjectAlive(root) && ObjectName(root)==resource) return root;
    }
    return nullptr;
}

// Owner reload removes its old clone from the target list before the game
// has actually replaced it. A failed native transition must give that root
// back to the regular pump, without asking the same owner to reload again.
bool QueueOwnerInPlace(void* root,const std::string& resource) {
    if (!IsGameObjectResource(root) || !IsNativeObjectAlive(root) ||
        ResourceBaseName(ObjectName(root))!=resource) return false;
    const auto id=ModelInstanceId(root);
    if (!id || InstanceRebindExhausted(root)) return false;
    for (const auto& request:g_instance_rebind_queue) if (ModelInstanceId(request->Get())==id) return true;
    auto pending=std::make_unique<PendingInstanceRebind>();
    if (const auto* mod=g_registry.Match(resource)) {
        if (mod->PreparedFor(resource)) return false;
        pending->adapter=mod->adapter;
        pending->adapter_owner=OwnAdapter(*mod->adapter);
        pending->selection_key=mod->selection_key;
    } else {
        // A different instance ID does not prove a pooled clone is pristine.
        // Require a matching published root, generated Mesh or complete set
        // of inherited bindings. A fresh original needs no retry ticket.
        std::unordered_set<int32_t> meshes;
        std::unordered_set<std::string_view> checked;
        bool inspected=false;
        for (auto it=g_completed.rbegin();it!=g_completed.rend();++it) {
            if (!it->adapter || (it->adapter->world_resource!=resource && it->adapter->ui_resource!=resource)) continue;
            if (it->selection_key.empty() && !it->partial) {
                if (it->root.Is(root) && IsCompletedResource(*it->adapter,root,"")) return false;
                continue;
            }
            if (!it->root.Is(root)) {
                if (!inspected) {
                    bool inactive=true;void* args[]{ModelRendererType(),&inactive};
                    void* renderers=Invoke(Contract("game_object.renderers"),root,args);
                    const int count=ArrayLength(renderers);
                    for (int i=0;i<count;++i) {
                        void* renderer=ArrayValue(renderers,i);
                        if (IsModelRenderer(renderer) && IsNativeObjectAlive(renderer))
                            if (auto mesh=ModelInstanceId(GetRendererMesh(renderer))) meshes.insert(mesh);
                    }
                    inspected=true;
                }
                if (std::none_of(it->bindings.begin(),it->bindings.end(),[&](const auto& binding) {
                        return binding.generated_mesh && meshes.contains(binding.mesh.instance_id);
                    }) && (!checked.emplace(it->selection_key).second ||
                        !IsCompletedResource(*it->adapter,root,it->selection_key))) continue;
            }
            pending->adapter=it->adapter;pending->adapter_owner=it->adapter_owner;
            break;
        }
        if (!pending->adapter) return false;
    }
    if (!pending->Set(root)) return false;
    pending->revision=g_model_revision;
    g_instance_rebind_queue.insert(g_instance_rebind_queue.begin(),std::move(pending));
    if (g_model_discovery && g_model_discovery->revision==g_model_revision) g_model_discovery->queued.insert(id);
    Log("Hot switch owner queued in-place verification resource="+resource);
    return true;
}

// Rebind the game animation component to the recreated model root, then hand
// the new root to the normal delivery pipeline.
void FinishOwnerReload(OwnerReloadTask& task,void* component) {
    void* new_root=nullptr;
    if (const auto* get_model=Contract("model.get_model_go"); get_model && get_model->resolved)
        new_root=Invoke(get_model,component,nullptr);
    if (!new_root || !IsGameObjectResource(new_root) || !IsNativeObjectAlive(new_root)) return;
    const auto current_name=ObjectName(new_root);
    if (ResourceBaseName(current_name)!=task.resource) {
        // The player may have changed roles while the old owner was in the
        // pool. A different root must never inherit that template's donors.
        if (g_registry.Match(current_name)) RegisterModelDelivery(new_root);
        return;
    }
    const auto* active=g_registry.Match(task.resource);
    if (task.step==2 && task.loaded_selection!=(active?active->selection_key:std::string{})) {
        // A different selection became active between the native load and
        // GetModelGo. Finish the latest choice on the now-confirmed owner.
        std::string reason;
        if (QueueModelOwnerReload(new_root,task.resource,reason)) {
            Log("Hot switch owner selection changed during load; requeued resource="+task.resource);
            return;
        }
    }
    Log("Hot switch owner reload new root resource="+task.resource+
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
                Log(std::string("Hot switch owner reload animation rebind ")+(called&&result?"committed":"failed")+
                    " resource="+task.resource);
            } else Log("Hot switch owner reload animation data unavailable resource="+task.resource);
        } else Log("Hot switch owner reload animation contracts unavailable resource="+task.resource);
    }
    if (active && active->attachment && !active->PreparedFor(task.resource)) {
        LivePrefab::Observe(new_root,task.resource);
        WatchModelCloneSource(new_root);
        return;
    }
    const int32_t new_id=ModelInstanceId(new_root);
    void* observed=task.observed_instance==new_id?task.source.Get():nullptr;
    if (observed && !IsNativeObjectAlive(observed)) observed=nullptr;
    if (!active) {
        if (QueueOwnerInPlace(new_root,task.resource)) return;
        if (observed && !PrivatePrefabRecord(observed)) {
            Log("Hot switch owner native instance confirmed resource="+task.resource+
                " newRootId="+std::to_string(new_id));
            return;
        }
        Log("Hot switch owner native source unobserved resource="+task.resource);
        return;
    }
    if (new_root && IsNativeObjectAlive(new_root)) {
        bool registered=false;
        // A new root ID alone cannot prove which prefab was cloned. Never
        // attribute a retired same-name template to a private generation.
        if (active->PreparedFor(task.resource)) {
            const auto* actual=PrivatePrefabRecord(observed);
            if (!actual || actual->selection_key!=active->selection_key) {
                const auto* delivered=PrivatePrefabRecord(new_root);
                if (!delivered || delivered->selection_key!=active->selection_key)
                    Log("Hot switch owner prefab source unconfirmed resource="+task.resource+
                        " newRootId="+std::to_string(new_id)+" observedId="+std::to_string(task.observed_instance));
                return;
            }
            if (PrivatePrefabRecord(new_root)) return;
        }
        void* template_root=observed?observed:FindOwnerReloadTemplate(task.resource);
        if (template_root) {
            auto lineage=CaptureModelCloneLineage(template_root);
            if (lineage) {
                registered=RegisterModelDelivery(new_root,template_root,false,{},lineage,ModelInstanceId(template_root));
                WatchModelCloneSource(template_root);
            } else {
                Log("Hot switch owner reload clone lineage unavailable resource="+task.resource);
                registered=RegisterModelDelivery(new_root,template_root,false);
            }
        } else {
            Log("Hot switch owner reload template not found resource="+task.resource);
            registered=RegisterModelDelivery(new_root,nullptr,false);
        }
        if (!registered) registered=QueueOwnerInPlace(new_root,task.resource);
        Log("Hot switch owner reload delivery registered="+std::to_string(registered?1:0)+
            " newRootId="+std::to_string(new_id)+" resource="+task.resource);
    }
}

std::string OwnerModelPath(void* component) {
    std::string path;
    if (const auto* active=Contract("model.active_visual_path"); active && active->resolved)
        path=ManagedString(Invoke(active,component,nullptr));
    const auto* get_path=Contract("model.get_model_path");
    if (path.empty() && get_path && get_path->resolved) path=ManagedString(Invoke(get_path,component,nullptr));
    return path;
}

// Drop the game's pooled instances for this model path before reloading, the
// same way the game's own model switch does; otherwise the reload can hand
// back a recycled instance from an earlier generation.
void DiscardOwnerModelPool(void* component,const std::string& resource) {
    const auto* to_hash=Contract("path_hash.from_string");
    const auto* create_hash=Contract("path_hash.create");
    const auto* get_instance=Contract("game_instance.get_instance");
    const auto* discard=Contract("model_manager.discard_pool");
    const auto* discard_unload=Contract("model_manager.discard_pool_unload");
    const bool has_discard=discard && discard->resolved;
    const bool has_discard_unload=discard_unload && discard_unload->resolved;
    std::string path=OwnerModelPath(component);
    if (path.empty()) path=resource;
    if ((!to_hash || !to_hash->resolved) && (!create_hash || !create_hash->resolved)) {
        Log("Hot switch owner reload pool discard skipped: path hash contracts unavailable resource="+resource);
        return;
    }
    if ((!has_discard && !has_discard_unload) || !g_game_instance_model_manager_field.field_info) {
        Log(std::string("Hot switch owner reload pool discard skipped: discard=")+(has_discard?"1":"0")+
            " discardUnload="+(has_discard_unload?"1":"0")+
            " managerField="+(g_game_instance_model_manager_field.field_info?"1":"0")+" resource="+resource);
        return;
    }
    void* text=NewString(path.c_str());
    void* hash_args[]{text};
    const MethodContract* converter=(to_hash && to_hash->resolved)?to_hash:create_hash;
    void* boxed=Invoke(converter,nullptr,hash_args);
    void* raw=boxed && g_host && g_host->object_unbox?g_host->object_unbox(g_host->context,boxed):nullptr;
    if (!raw) {Log("Hot switch owner reload pool discard skipped: path hash failed resource="+resource+" path="+path);return;}
    InvalidateOwnerPrefabProxies(raw);
    void* manager=nullptr;
    if (get_instance && get_instance->resolved) {
        void* instance=Invoke(get_instance,nullptr,nullptr);
        if (instance) manager=RootTemporary(g_host->field_get_value_object(g_host->context,
            g_game_instance_model_manager_field.field_info,instance));
    }
    if (!manager) {
        Log("Hot switch owner reload pool discard skipped: ModelManager unavailable resource="+resource);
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
    Log(std::string("Hot switch owner reload pool discard ")+(ok?"ok":"failed")+" signature="+signature+
        " resource="+resource+" path="+path);
}

// Driven from the PlayerLoop update phase, outside Unity's render callback.
void PumpOwnerReload() {
    if (!g_enabled.load() || g_stopping.load() || g_pump_thread.load()!=GetCurrentThreadId() || g_in_delivery) return;
    std::unique_lock lock(g_state_mutex,std::try_to_lock);
    if (!lock.owns_lock() || !g_enabled.load()) return;
    if (g_owner_reload_tasks.empty() && !g_retirement.operation.handle && !g_retirement.due) return;
    ConstructionScope temporary;
    // Native load can deliver a prefab synchronously inside this call. The
    // resulting root is observed again in FinishOwnerReload.
    struct ReentryGuard { ReentryGuard(){g_in_delivery=true;} ~ReentryGuard(){g_in_delivery=false;} } guard;
    const auto now=GetTickCount64();
    if (g_retirement.operation.handle || (g_retirement.due && now>=g_retirement.due)) {
        bool busy=!g_model_jobs.empty() || !g_owner_reload_tasks.empty() || !g_instance_rebind_queue.empty() ||
            ModelDiscoveryInProgress() || g_scene_capture || g_probe.sweep;
        if (!busy) {
            std::lock_guard pending(g_model_delivery_mutex);
            busy=!g_model_deliveries.empty();
        }
        TickExperimentalRetiredResources(now,busy);
    }
    if (g_owner_reload_tasks.empty()) return;
    // An owner with its main part already removed takes precedence. A
    // different character's failed template must never stall its reload.
    auto due=std::find_if(g_owner_reload_tasks.begin(),g_owner_reload_tasks.end(),[&](const auto& task) {
        return task->step!=0 && task->ready_ms<=now;
    });
    if (due==g_owner_reload_tasks.end()) {
        due=std::find_if(g_owner_reload_tasks.begin(),g_owner_reload_tasks.end(),[&](const auto& task) {
            if (task->step!=0 || task->ready_ms>now) return false;
            if (ModelDiscoveryInProgress() && g_pending_model_resources.contains(task->resource)) return false;
            const auto same=[&](const CharacterAdapter* a) {
                return a && (task->resource==a->world_resource || task->resource==a->ui_resource);
            };
            if (const auto* mod=g_registry.Match(task->resource);mod && !mod->attachment &&
                    !mod->PreparedFor(task->resource) && !mod->adapter->components.empty()) {
                for (const auto& target:g_model_targets) {
                    if (!same(target.adapter) || target.failed_selection==mod->selection_key ||
                        target.verified_selection==mod->selection_key) continue;
                    // Synchronous delivery does not periodically re-verify a
                    // committed target. A different role may have invalidated
                    // its verification timestamp since this task was queued.
                    if (!g_model_clone_coverage.load() && target.desired==mod->selection_key) continue;
                    if (void* root=target.root.Get();root && ObjectName(root)==task->resource) return false;
                }
            }
            if (std::any_of(g_instance_rebind_queue.begin(),g_instance_rebind_queue.end(),
                [&](const auto& p){return same(p->adapter);})) return false;
            return std::none_of(g_model_jobs.begin(),g_model_jobs.end(),
                [&](const auto& j){return same(j->mod.adapter);});
        });
    }
    if (due==g_owner_reload_tasks.end()) return;
    auto task=std::move(*due);g_owner_reload_tasks.erase(due);
    void* component=task->Component();
    void* entity=task->entity.Get();uint32_t uid=0;
    if (!component || !OwnerEntityValid(entity,uid) || uid!=task->entity_uid ||
        Invoke(Contract("entity.get_model_com"),entity,nullptr)!=component) {
        Log("Hot switch owner reload dropped resource="+task->resource+" reason=owner-recycled");return;
    }
    if (task->step==0) {
        void* active=Invoke(Contract("model.get_model_go"),component,nullptr);
        if (!active || !IsGameObjectResource(active) || ModelInstanceId(active)!=task->old_root_id) {
            if (IsGameObjectResource(active) && IsNativeObjectAlive(active)) QueueOwnerInPlace(active,task->resource);
            Log("Hot switch owner reload skipped: root already changed resource="+task->resource);return;
        }
        const auto* mod=g_registry.Match(task->resource);
        if (ResourceBaseName(ObjectName(active))!=task->resource) {
            RegisterModelDelivery(active);return;
        }
        // Do not tear down a working model when a replacement could not be
        // prepared or the prefab is no longer present. In-place construction
        // leaves the previous bindings untouched on failure.
        void* prefab=FindOwnerReloadTemplate(task->resource);
        // A prepared archive is loaded by the next native request. It need
        // not already exist as a modified in-place template.
        const bool privateChange=(mod && mod->PreparedFor(task->resource)) ||
            std::any_of(g_completed.begin(),g_completed.end(),[&](const auto& record){
                return record.private_prefab && record.root.Is(active);
            });
        if (mod && !mod->attachment && !privateChange) {
            const auto ready=std::any_of(g_completed.begin(),g_completed.end(),[&](const auto& record){
                return prefab && record.root.Is(prefab) && record.selection_key==mod->selection_key;
            });
            if (!ready || task->revision!=g_model_revision) {
                QueueOwnerInPlace(active,task->resource);
                return;
            }
        } else if (!privateChange && prefab && std::any_of(g_completed.begin(),g_completed.end(),[&](const auto& record) {
                return record.root.Is(prefab) && !record.selection_key.empty();
            })) {
            // Re-instantiating a failed-to-restore prefab would propagate
            // its retired output to a new owner.
            QueueOwnerInPlace(active,task->resource);
            return;
        }
        Log("Hot switch owner reload step=remove resource="+task->resource+" root="+ObjectName(task->Root())+
            " rootId="+std::to_string(task->old_root_id));
        if (!InvokeVoid(Contract("model.remove_main_part"),component,nullptr)) {
            // A method can throw before or after unlinking the old root.
            // Only retry in place if the game still owns a live model.
            void* current=Invoke(Contract("model.get_model_go"),component,nullptr);
            if (IsGameObjectResource(current) && IsNativeObjectAlive(current)) {
                if (ModelInstanceId(current)==task->old_root_id) QueueOwnerInPlace(current,task->resource);
                else FinishOwnerReload(*task,component);
                return;
            }
            Log("Hot switch owner reload remove failed after unlink; continuing load resource="+task->resource);
        }
        task->root.Set(nullptr);
        task->step=1;task->ready_ms=0;
        g_owner_reload_tasks.push_back(std::move(task));
        return;
    }
    if (task->step==1) {
        void* active=Invoke(Contract("model.get_model_go"),component,nullptr);
        if (active && IsGameObjectResource(active) && IsNativeObjectAlive(active) && ModelInstanceId(active)!=task->old_root_id) {
            FinishOwnerReload(*task,component);return;
        }
        Log("Hot switch owner reload step=load resource="+task->resource);
        if (!task->load_attempts) DiscardOwnerModelPool(component,task->resource);
        ++task->load_attempts;
        const auto* active_mod=g_registry.Match(task->resource);
        task->loaded_selection=active_mod?active_mod->selection_key:std::string{};
        OwnerPrefabRequest request(task->resource,component);
        const bool loaded=InvokeVoid(Contract("model.load_main_model_sync"),component,nullptr);
        task->observed_instance=request.instance_id;
        task->source.Set(request.instance_id?request.selected:nullptr);
        if (ModelRuntimeDiagnosticsEnabled() || !request.instance_id)
            Log("Hot switch owner load source resource="+task->resource+
                " proxyCalls="+std::to_string(request.proxy_calls)+
                " selectedId="+std::to_string(ModelInstanceId(request.selected))+
                " instanceId="+std::to_string(request.instance_id));
        if (!loaded) {
            Log("Hot switch native load refused, checking owner state resource="+task->resource);
            task->ready_ms=now+250;
            if (task->load_attempts<3) {g_owner_reload_tasks.push_back(std::move(task));return;}
        }
        task->step=2;task->ready_ms=0;task->wait_started_ms=GetTickCount64();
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
            Log("Hot switch owner reload waiting for new root resource="+task->resource+
                " oldRootId="+std::to_string(task->old_root_id)+" currentId="+std::to_string(new_id));
        }
        if (GetTickCount64()-task->wait_started_ms>5000) {
            if (new_id && new_root && IsGameObjectResource(new_root)) {
                // A pool can hand back the same object. Recheck its actual
                // bindings rather than leaking an unresolved reload ticket.
                QueueOwnerInPlace(new_root,task->resource);
            } else if (task->load_attempts<3) {
                task->step=1;task->ready_ms=now;
                g_owner_reload_tasks.push_back(std::move(task));
            } else Log("Hot switch owner reload: game did not supply a live root resource="+task->resource);
            return;
        }
        task->ready_ms=GetTickCount64()+16;
        g_owner_reload_tasks.push_back(std::move(task));
        return;
    }
    FinishOwnerReload(*task,component);
    Log("Hot switch owner root changed resource="+task->resource+" revision="+std::to_string(task->revision)+
        " oldRootId="+std::to_string(task->old_root_id)+" newRootId="+std::to_string(new_id));
}
