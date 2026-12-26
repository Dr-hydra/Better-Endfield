// Resolve a prepared template on the original request. The caller owns the
// transfer until _FinishWithAsset returns. All instance handles are weak.
void BindPrefabRig(CompletedResource& record,void* asset,const BemPocData& model) {
    const auto key=PackageResourceId(*record.adapter,asset);
    const auto* skeleton=FindSkeleton(model,key);
    if (skeleton && HasAnimatedSkeleton(*skeleton) && AnimatedSkeletonAvailable()) {
        AnimatedSkeleton seed;
        seed.description=std::make_shared<BemSkeletonResource>(*skeleton);
        record.animated_skeleton=BindClonedAnimatedSkeleton(asset,seed);
        // The archive owns these nodes. Only the pose binding retires with BE.
        if (record.animated_skeleton) record.animated_skeleton->added_roots.clear();
        else Log("Prefab animation binding unavailable for "+key+"; retaining native rig");
    }
    auto offsets=std::find_if(model.prop_offsets.begin(),model.prop_offsets.end(),
        [&](const auto& v){return v.first==key;});
    if (offsets==model.prop_offsets.end() && model.root_offset.path.empty()) return;
    std::unordered_map<std::string,void*> transforms;
    if (!ReadResourceTransforms(asset,transforms)) return;
    if (offsets!=model.prop_offsets.end())
        BindModelPropOffsets(asset,record.animated_skeleton,key,offsets->second,transforms);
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

void* PreparePrefabDelivery(Prefab::Transfer& tx,void* original,std::string_view ownerRequest={}) {
    if (g_probe.sweep) return nullptr;
    const auto pump=g_pump_thread.load();
    if (pump && pump!=GetCurrentThreadId()) return nullptr;
    bool main=true;
    if (!pump && InvokeValue(Contract("prefab.main_thread"),nullptr,nullptr,main) && !main)
        return nullptr;
    std::unique_lock lock(g_state_mutex,std::defer_lock);
    if (ownerRequest.empty()) lock.lock(); // Owner pump already holds this lock.
    if (g_stopping.load() || !g_enabled.load()) return nullptr;
    if (ownerRequest.empty()) ReloadRegistryAtDelivery();
    ConstructionScope scope;
    const auto name=ObjectName(original);
    if (!ownerRequest.empty() && ownerRequest!=name) return nullptr;
    const auto* mod=g_registry.Match(name);
    if (!mod || !mod->adapter->bem2) return nullptr;
    void* candidate=mod->PreparedFor(name)?tx.Prepare(original,*mod,name,g_fast_loading):nullptr;
    if (!candidate) {
        if (LivePrefab::plans.contains(name)) {
            LivePrefab::Track(original);
            WatchModelCloneSource(original);
        }
        return nullptr;
    }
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
                try {
                    auto targets=tx.TakeTargets();
                    if (!targets.empty()) BindPrefabDriverTargets(record,candidate,
                        std::make_shared<const PrefabTargets>(std::move(targets)),false);
                } catch (...) {Log("Optional prefab driver bindings unavailable for "+name);}
                if (const auto* model=tx.Bindings()) {
                    try { BindPrefabRig(record,candidate,*model); }
                    catch (...) {Log("Prefab pose metadata unavailable for "+name);}
                }
                PublishCompleted(std::move(record),candidate);
            }
        }
        Log("BEM 2.0 prefab delivered resource="+name+" package="+mod->package_id+
            " revision="+std::to_string(g_model_revision));
    } catch (...) {Log("Prefab delivery observation failed; retaining prepared template");}
    return candidate;
}
