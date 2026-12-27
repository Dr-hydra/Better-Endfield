// Only the original AssetProxy delivery identifies the game's template
// unambiguously. The replacement deliberately has the same resource name.
const CompletedResource* PrivatePrefabRecord(void* root) {
    const auto id=ModelInstanceId(root);
    if (id) for (auto it=g_completed.rbegin();it!=g_completed.rend();++it)
        if (it->private_prefab && it->root.instance_id==id) return &*it;
    return nullptr;
}

void* LiveTemplate(const WeakObject& weak) {
    if (auto* object=weak.Get()) return object;
    if (!weak.instance_id) return nullptr;
    int32_t id=weak.instance_id;void* args[]{&id};
    auto* object=Invoke(Contract("owner.find_object"),nullptr,args,false);
    return IsGameObjectResource(object) && weak.Is(object)?object:nullptr;
}

void RememberNativeTemplate(void* candidate,void* original,void* proxy=nullptr) {
    // A second character can request this native source even without hot
    // switching. Remember its identity, never acquire proxy ownership here.
    if (PrivatePrefabRecord(original)) return;
    for (auto it=g_completed.rbegin();it!=g_completed.rend();++it) {
        if (!it->private_prefab || !it->root.Is(candidate)) continue;
        it->native_template.Set(original);
        if (g_hot_switch_runtime.load() && proxy && g_set_bundle_asset && g_object_class(proxy)==g_bundle_asset_proxy_class.class_info)
            it->published_proxy.Set(proxy);
        break;
    }
}

#include "model_prefab_sources.inc"
#include "model_prefab_staging.inc"

// Resolve a prepared template on the original request. The caller owns the
// transfer until _FinishWithAsset returns. All instance handles are weak.
void BindPrefabRig(CompletedResource& record,void* asset,const BemPocData& model,const SkeletonPaths& transforms) {
    const auto key=PackageResourceId(*record.adapter,asset);
    const auto* skeleton=FindSkeleton(model,key);
    if (skeleton && HasAnimatedSkeleton(*skeleton) && AnimatedSkeletonAvailable()) {
        record.animated_skeleton=BindSerializedPose(asset,std::make_shared<BemSkeletonResource>(*skeleton),transforms);
        // The archive owns these nodes. Only the pose binding retires with BE.
        if (record.animated_skeleton) record.animated_skeleton->added_roots.clear();
        else Log("Prefab animation binding unavailable for "+key+"; retaining native rig");
    }
    auto offsets=std::find_if(model.prop_offsets.begin(),model.prop_offsets.end(),
        [&](const auto& v){return v.first==key;});
    // Retargeted arms need the same automatic grip rules as an in-memory
    // assembly, even when the author did not add any explicit prop offsets.
    if (record.animated_skeleton || offsets!=model.prop_offsets.end()) {
        const BemPropOffsets empty;
        BindModelPropOffsets(asset,record.animated_skeleton,key,offsets==model.prop_offsets.end()?empty:offsets->second,transforms);
    }
    if (!model.root_offset.path.empty()) {
        auto at=transforms.find(model.root_offset.path);
        Float3 position{};
        if (at!=transforms.end() && at->second &&
            InvokeValue(Contract("visual.get_local_position"),at->second,nullptr,position)) {
            const auto& d=model.root_offset.translation;
            position.x+=d[0];position.y+=d[1];position.z+=d[2];
            void* args[]{&position};
            InvokeVoid(Contract("transform.set_local_position"),at->second,args);
        }
    }
}

void* PreparePrefabDelivery(Prefab::Transfer& tx,void* original,std::string_view ownerRequest={},
        void* proxy=nullptr,PrefabHandoff* handoff=nullptr) {
    if (g_probe.sweep) return nullptr;
    const auto pump=g_pump_thread.load();
    if (pump && pump!=GetCurrentThreadId()) return nullptr;
    bool main=false;
    if (!pump && InvokeValue(Contract("prefab.main_thread"),nullptr,nullptr,main)) {
        if (!main) return nullptr;
        DWORD unconfirmed=0;
        g_pump_thread.compare_exchange_strong(unconfirmed,GetCurrentThreadId());
    }
    std::unique_lock lock(g_state_mutex,std::defer_lock);
    if (ownerRequest.empty()) lock.lock(); // Owner pump already holds this lock.
    if (g_stopping.load() || !g_enabled.load()) return nullptr;
    if (ownerRequest.empty()) ReloadRegistryAtDelivery();
    ConstructionScope scope;
    const auto name=ObjectName(original);
    if (!ownerRequest.empty() && ownerRequest!=name) return nullptr;
    const auto* mod=g_registry.Match(name);
    if (!mod || !mod->UsesPrefab()) return nullptr;
    // A preview can be created immediately after completion. If this
    // platform cannot intercept that call, bind the game template before
    // returning it. Do not demote other packages or a working archive.
    if (handoff && mod->weapon && mod->migrate_legacy) *handoff=PrefabHandoff::BindOriginal;
    // Returning from compatibility mode can leave a modified template in
    // the game's pool. Both archive and runtime builds need original donors.
    if (mod->PreparedFor(name) && !ownerRequest.empty() &&
        std::any_of(g_completed.begin(),g_completed.end(),[&](const auto& record) {
            return !record.private_prefab && !record.selection_key.empty() &&
                record.selection_key!=mod->selection_key && record.root.Is(original);
        })) {
        ConstructionScope restore;
        if (!RestoreDisabledResource(original,name,restore)) return nullptr;
    }
    // An offline snapshot can lack a referenced character or a live visual
    // operation. Keep explicit author priority, including local-first bundles.
    const auto scene=LivePrefab::plans.find(name);
    const bool live=scene!=LivePrefab::plans.end() && scene->second->requires_live_sources;
    using Pass=Prefab::Transfer::Pass;
    void* candidate=mod->HasArchive(name)?tx.Prepare(original,*mod,name,g_fast_loading,Pass::BeforeLocal,live):nullptr;
    // Do not feed an incompatible serialized script to Unity. Rebind the
    // portable mesh and rig to a copy of this root from the running game.
    if (!candidate && mod->BuildsLocally(name) && CanStageRuntimePrefab(*mod) &&
        g_pump_thread.load()==GetCurrentThreadId()) {
        try {
            if (void* staged=StageRuntimePrefab(original,*mod,name,tx.LayoutMismatch())) {
                if (handoff) *handoff=PrefabHandoff::AtInstantiation;
                return staged;
            }
        } catch (...) {Log("Runtime prefab could not be staged resource="+name);}
    }
    if (!candidate && mod->HasArchive(name))
        candidate=tx.Prepare(original,*mod,name,g_fast_loading,Pass::AfterLocal,live);
    if (!candidate) {
        if (mod->PreparedFor(name) && (mod->BuildsLocally(name) || (!mod->attachment && !mod->adapter->components.empty()))) {
            // Only this root missed its private route. Let the ordinary job
            // and owner paths handle it until the next registry/cache refresh.
            for (auto& current:g_registry.enabled) if (&current==mod) {
                if (name==mod->adapter->world_resource) current.prepared_world=current.runtime_world=false;
                if (name==mod->adapter->ui_resource) current.prepared_ui=current.runtime_ui=false;
                break;
            }
            Log("Private prefab unavailable; binding the native template resource="+name);
            if (!ownerRequest.empty() && !PrivatePrefabRecord(original)) {
                ConstructionScope fallback;
                if (ProcessResource(original,fallback)) WatchModelCloneSource(original);
            }
        }
        if (LivePrefab::plans.contains(name)) {
            LivePrefab::Track(original);
            WatchModelCloneSource(original);
        }
        return nullptr;
    }
    if (handoff) *handoff=PrefabHandoff::Archive;
    // Once the archive has been prepared, auxiliary diagnostics or optional
    // animation methods cannot veto the geometry or the native cloth.
    try {
        if (g_probe.active) {
            try { CaptureNativeProbe(original); }
            catch (...) { Log("Native diagnostics unavailable for "+name); }
        }
        if (tx.BindModel() && !mod->adapter->components.empty()) {
            scope.prefab_structure=true;
            if (ProcessResource(candidate,scope)) {
                TrackArchiveSource(candidate,original,proxy,*mod,name,handoff);
                WatchModelCloneSource(candidate);
                Log("BEM 2.0 native structure with runtime geometry resource="+name+" package="+mod->package_id);
                return candidate;
            }
            Log("BEM 2.0 structure retained with original geometry resource="+name);
        }
        auto current=std::find_if(g_completed.begin(),g_completed.end(),[&](const auto& record) {
            return record.private_prefab && record.selection_key==mod->selection_key && record.root.Is(candidate);
        });
        if (current==g_completed.end()) {
            CompletedResource record;
            record.adapter=mod->adapter;record.adapter_owner=OwnAdapter(*mod->adapter);
            record.private_prefab=true;record.selection_key=mod->selection_key;
            if (record.root.Set(candidate)) {
                const auto* model=tx.Bindings();
                const bool pose=model && (!model->skeletons.empty() || !model->prop_offsets.empty() || !model->root_offset.path.empty());
                SkeletonPaths paths;
                try {
                    auto targets=tx.TakeTargets();
                    if ((pose || !targets.empty()) && !ReadResourceTransforms(candidate,paths)) paths.clear();
                    if (!targets.empty()) BindPrefabDriverTargets(record,candidate,
                        std::make_shared<const PrefabTargets>(std::move(targets)),false,&paths);
                } catch (...) {Log("Optional prefab driver bindings unavailable for "+name);}
                if (pose && !paths.empty()) {
                    try { BindPrefabRig(record,candidate,*model,paths); }
                    catch (...) {Log("Prefab pose metadata unavailable for "+name);}
                }
                PublishCompleted(std::move(record),candidate);
            }
        }
        TrackArchiveSource(candidate,original,proxy,*mod,name,handoff);
        Log("BEM 2.0 prefab delivered resource="+name+" package="+mod->package_id+
            " revision="+std::to_string(g_model_revision));
    } catch (...) {Log("Prefab delivery observation failed; retaining prepared template");}
    return candidate;
}

bool StageCachedTemplate(void* original,const EnabledMod& mod,const std::string& name) {
    if (!original || g_stopping.load() || !g_in_delivery) return false;
    if (const auto prior=g_template_inputs.find(original);prior!=g_template_inputs.end() &&
        prior->second.selection==mod.selection_key && prior->second.original.Is(original) &&
        prior->second.prepared.Get()) return true;
    try {
        Prefab::Transfer transfer;
        PrefabHandoff handoff=PrefabHandoff::Archive;
        auto* candidate=PreparePrefabDelivery(transfer,original,name,nullptr,&handoff);
        if (!candidate) return !mod.PreparedFor(name) && IsCompletedResource(*mod.adapter,original,mod.selection_key);
        if (handoff==PrefabHandoff::Archive && !LinkTemplateInput(original,candidate,mod,name)) return false;
        transfer.Commit();
        return true;
    } catch (...) {
        Log("Cached prefab staging unavailable resource="+name);
        return false;
    }
}

// Same synchronous load as the title model. The handle is a boxed value
// type; its Get and Dispose methods take the unboxed instance. Hold it only
// through LoadMainModelSync, including any nested Instantiate calls.
void* LoadNativeOwnerTemplate(void* component,std::string_view resource,void*& handle) {
    if (!component) return nullptr;
    void* object=PrefabSources::Load(OwnerModelPath(component),handle);
    if (!IsGameObjectResource(object) || !IsNativeObjectAlive(object) || ObjectName(object)!=resource) return nullptr;
    // A fresh handle can still point at the retired private prefab.
    return PrivatePrefabRecord(object)?nullptr:object;
}

OwnerPrefabRequest::OwnerPrefabRequest(std::string_view name,void* component):resource(name) {
    // The pump owns g_state_mutex and a ConstructionScope for this call.
    // Resolve the original before arming the nested resource/clone hooks.
    bool hadPrivate=false;
    for (auto it=g_completed.rbegin();it!=g_completed.rend();++it) {
        if (!it->private_prefab || !it->adapter ||
            (resource!=it->adapter->world_resource && resource!=it->adapter->ui_resource)) continue;
        hadPrivate=true;
        void* original=LiveTemplate(it->native_template);
        if (original && ObjectName(original)==resource && !PrivatePrefabRecord(original)) {
            native=original;
            break;
        }
    }
    const auto* active=g_registry.Match(resource);
    const bool wantsPrivate=active && active->PreparedFor(resource);
    if ((hadPrivate || wantsPrivate) && !native && component) {
        native=LoadNativeOwnerTemplate(component,resource,handle);
        Log("Hot switch native prefab lookup resource="+std::string(resource)+
            " nativeId="+std::to_string(ModelInstanceId(native)));
    }
    g_owner_prefab_request=this;
    if (wantsPrivate && native && component) Select(native);
}

OwnerPrefabRequest::~OwnerPrefabRequest() {
    g_owner_prefab_request=nullptr;
    PrefabSources::Dispose(handle);
}

void OwnerPrefabRequest::Observe(void* source,void* instance) noexcept {
    if (!source || source!=selected || !IsGameObjectResource(instance) || source==instance) return;
    try {
        if (ResourceBaseName(ObjectName(instance))==resource) {
            PrefabSources::ObserveClone(source,instance);
            instance_id=ModelInstanceId(instance);
        }
    } catch (...) {}
}

// A switch from a private generation can uncover an original that was
// absent from the renderer scan. Bind or restore that template before the
// game creates its render helper. Never run this transaction on a live clone.
void PrepareOwnerOriginal(void* original,const EnabledMod* mod) {
    if (!original || IsClonedModelInstanceRoot(original) || PrivatePrefabRecord(original)) return;
    const auto current=std::find_if(g_completed.rbegin(),g_completed.rend(),[&](const auto& entry) {
        return !entry.private_prefab && entry.root.Is(original);
    });
    if (mod) {
        if (mod->attachment || mod->adapter->components.empty() ||
            (current!=g_completed.rend() && current->selection_key==mod->selection_key)) return;
        ConstructionScope binding;
        if (ProcessResource(original,binding)) WatchModelCloneSource(original);
    } else if (current!=g_completed.rend() && (!current->selection_key.empty() || current->partial)) {
        ConstructionScope restore;
        RestoreDisabledResource(original,ObjectName(original),restore);
    }
}

// A cached asset can bypass _FinishWithAsset. Select the template *before*
// the owner instantiates it. Never redirect unrelated or nested donor loads.
void* OwnerPrefabRequest::Select(void* source) noexcept {
    if (!source || source==selected || !g_in_delivery || g_stopping.load() || !IsGameObjectResource(source))
        return source;
    struct Pause {
        OwnerPrefabRequest* saved=std::exchange(g_owner_prefab_request,nullptr);
        ~Pause() {g_owner_prefab_request=saved;}
    } pause;
    try {
        if (ObjectName(source)!=resource) return source;
        const auto* mod=g_registry.Match(resource);
        const bool prepared=mod && mod->PreparedFor(resource);
        const auto* cached=PrivatePrefabRecord(source);
        void* original=cached?native:source;
        if (!prepared) PrepareOwnerOriginal(original,mod);
        if ((!cached && !prepared) || (cached && prepared && cached->selection_key==mod->selection_key)) {
            selected=source;
            if (ModelRuntimeDiagnosticsEnabled())
                Log("Hot switch prefab source resource="+std::string(resource)+
                    " selectedId="+std::to_string(ModelInstanceId(source))+
                    " target="+(cached?"private":"game"));
            return source;
        }
        if (!selected && prepared) {
            for (auto it=g_completed.rbegin();it!=g_completed.rend();++it) {
                if (!it->private_prefab || it->prefab_instance || it->retirement_noted || it->selection_key!=mod->selection_key) continue;
                if (original && it->native_template.instance_id && !it->native_template.Is(original)) continue;
                void* root=it->root.Get();
                if (root && ObjectName(root)==resource) { selected=root;break; }
            }
            if (!selected && original) {
                selected=PreparePrefabDelivery(transfer,original,resource);
                if (selected) {
                    transfer.Commit();
                    if (mod->HasArchive(resource)) LinkTemplateInput(original,selected,*mod,std::string(resource));
                }
            }
        }
        if (!selected) selected=original;
        Log("Hot switch prefab source resource="+std::string(resource)+
            " cachedId="+std::to_string(ModelInstanceId(source))+
            " selectedId="+std::to_string(ModelInstanceId(selected))+
            " target="+(!selected?"unresolved":PrivatePrefabRecord(selected)?"private":"native"));
        return selected?selected:source;
    } catch (...) { return source; }
}
