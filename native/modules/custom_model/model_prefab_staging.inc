// Assemble portable BEM plans from the actual game prefab, including when
// no disk cache exists. Prepare a copy under an inactive parent before the
// game creates its live model. The asset cache keeps the real prefab. Only
// the source passed to Instantiate changes, including Beyond's direct path.
struct TemplateInput {
    WeakObject original,prepared;
    StrongReference holder,child; // keep a staged wrapper while its game source lives
    std::string resource,selection;
    void Release() {
        void* root=holder.Get();
        if (root && IsNativeObjectAlive(root)) {
            // Destroy is deferred to the end of the frame. A fast toggle
            // back to the same selection must not reuse the doomed child.
            for (auto& record:g_completed) if (record.private_prefab &&
                    record.root.instance_id==prepared.instance_id) {
                NoteRetiredResource(record,GetTickCount64());
                record.root.Reset();
            }
            void* args[]{root};
            InvokeVoid(Contract("object.destroy"),nullptr,args);
        }
        holder.Set(nullptr);child.Set(nullptr);
    }
};
// Managed addresses are a fast negative filter for all other Instantiate
// calls. The weak Unity identity is still checked before a hit is used.
std::unordered_map<void*,TemplateInput> g_template_inputs;

bool CanStageRuntimePrefab(const EnabledMod& mod) {
    return (!mod.weapon || g_immediate_clone_coverage.load()) &&
        (g_model_clone_coverage.load() || g_model_skeleton_clone_coverage.load()) &&
        g_game_object_class.class_info && g_host && g_host->object_new &&
        Contract("game_object.ctor")->resolved && Contract("prefab.set_active")->resolved &&
        Contract("clone.with_parent")->resolved;
}

void* SelectTemplateInput(void* source) noexcept {
    if (!source || g_pump_thread.load()!=GetCurrentThreadId() || !g_enabled.load() || g_stopping.load())
        return source;
    try {
        std::unique_lock lock(g_state_mutex,std::try_to_lock);
        if (!lock.owns_lock()) return source;
        if (!g_template_inputs.contains(source)) PrefabSources::StageBorrowed(source);
        const auto it=g_template_inputs.find(source);
        if (it==g_template_inputs.end() || !IsGameObjectResource(source) || !it->second.original.Is(source))
            return source;
        if (auto* candidate=it->second.prepared.Get()) return candidate;
    } catch (...) {}
    return source;
}

void RefreshPrivateTemplates(bool stopping) {
    // _FinishWithAsset may have cached a serialized template. On a change
    // restore only the exact slot that still contains our published asset.
    // No second completion, and no writes to an unloaded or recycled proxy.
    for (auto& record:g_completed) {
        if (!record.published_proxy.handle || !g_set_bundle_asset) continue;
        if (!stopping && record.selection_key==ActiveSelectionKey(*record.adapter)) continue;
        void* proxy=record.published_proxy.Get();
        if (proxy && g_object_class(proxy)==g_bundle_asset_proxy_class.class_info) {
            auto read=[&] {return g_host->field_get_value_object(g_host->context,g_bundle_asset_field.field_info,proxy);};
            auto* saved=RootTemporary(read());
            if (IsGameObjectResource(saved) && record.root.Is(saved)) {
                auto* original=LiveTemplate(record.native_template);
                if (!original && !stopping) continue;
                if (original && ObjectName(original)==ObjectName(saved) && read()==saved) {
                    g_set_bundle_asset(proxy,g_bundle_asset_field.field_info,original);
                    if (read()==original)
                        Log("Hot switch released cached prefab resource="+ObjectName(original)+
                            " originalId="+std::to_string(ModelInstanceId(original)));
                    else if (!stopping) continue;
                }
            }
        }
        record.published_proxy.Reset();
    }
    std::erase_if(g_template_inputs,[&](auto& item) {
        auto& entry=item.second;
        const auto* mod=stopping?nullptr:g_registry.Match(entry.resource);
        if (mod && mod->selection_key==entry.selection && entry.original.Get() && entry.prepared.Get()) return false;
        entry.Release();
        return true;
    });
    PrefabSources::Prune(stopping);
    g_has_template_inputs.store(!g_template_inputs.empty() || PrefabSources::HasBorrowed());
}

// The keyed link is also useful for a hot-loaded archive. The loader may
// return the original asset again on the next pool miss, without a new finish.
bool LinkTemplateInput(void* original,void* candidate,const EnabledMod& mod,
        const std::string& name,void* holder=nullptr) {
    TemplateInput entry;
    if (!entry.original.Set(original) || !entry.prepared.Set(candidate)) return false;
    if (!entry.child.Set(candidate) || (holder && !entry.holder.Set(holder))) return false;
    entry.resource=name;entry.selection=mod.selection_key;
    auto [it,created]=g_template_inputs.try_emplace(original);
    if (!created) {
        if (it->second.prepared.Is(candidate)) return true;
        it->second.Release();
    }
    it->second=std::move(entry);
    g_has_template_inputs.store(true);
    return true;
}

enum class PrefabHandoff { Archive, AtInstantiation, BindOriginal };

// For a hot-switchable character the game's durable cache must keep the
// native asset, including across a scene change or an unused-assets sweep.
// An author bundle with no owner/clone route still uses normal delivery.
void TrackArchiveSource(void* candidate,void* original,void* proxy,const EnabledMod& mod,
        const std::string& name,PrefabHandoff* handoff) {
    if (handoff && proxy && g_hot_switch_runtime.load() && g_model_clone_coverage.load() &&
        g_pump_thread.load()==GetCurrentThreadId() && g_prefab_proxy_preload_original && g_set_bundle_asset &&
        g_object_class(proxy)==g_bundle_asset_proxy_class.class_info &&
        (!mod.adapter->explicit_resource || name.ends_with("_postmodel") || name.ends_with("_uimodel")) &&
        LinkTemplateInput(original,candidate,mod,name)) {
        *handoff=PrefabHandoff::AtInstantiation;
        proxy=nullptr;
    }
    RememberNativeTemplate(candidate,original,proxy);
}

#include "model_local_cloth.inc"
#include "model_prefab_operations.inc"

void* StageRuntimePrefab(void* original,const EnabledMod& mod,const std::string& name,bool layoutMismatch) {
    if (IsClonedModelInstanceRoot(original) || PrivatePrefabRecord(original)) return nullptr;
    auto prior=g_template_inputs.find(original);
    if (prior!=g_template_inputs.end() && prior->second.selection==mod.selection_key &&
        prior->second.original.Is(original)) {
        if (auto* cached=prior->second.prepared.Get()) return cached;
    }
    struct Stage {
        bool prior=std::exchange(g_staging_prefab,true);
        ~Stage(){g_staging_prefab=prior;}
    } staging;
    const auto start=GetTickCount64();
    ConstructionScope shell;
    auto* holder=NewAsset(g_game_object_class.class_info);
    bool active=false;void* inactive[]{&active};
    if (!holder || !InvokeVoid(Contract("game_object.ctor"),holder,nullptr) ||
        !InvokeVoid(Contract("prefab.set_active"),holder,inactive)) return nullptr;
    void* label[]{NewString("BE_ModelTemplate")};
    if (label[0]) InvokeVoid(Contract("object.set_name"),holder,label);
    void* parent=Invoke(Contract("game_object.get_transform"),holder,nullptr);
    if (!parent) return nullptr;
    void* args[]{original,parent,&active};
    void* copy=Invoke(Contract("clone.with_parent"),nullptr,args);
    if (!IsGameObjectResource(copy) || !IsNativeObjectAlive(copy) || ModelInstanceId(copy)==ModelInstanceId(original))
        return nullptr;
    void* rename[]{NewString(name.c_str())};
    if (!rename[0] || !InvokeVoid(Contract("object.set_name"),copy,rename) || ObjectName(copy)!=name) return nullptr;
    const auto cloned=GetTickCount64();
    ConstructionScope binding;
    binding.prefab_structure=true;
    binding.runtime_template=true;
    binding.delivery_mode="runtime-prefab";
    const bool model=!mod.attachment && !mod.adapter->components.empty();
    if (model && (!ProcessResource(copy,binding) || !PrivatePrefabRecord(copy))) return nullptr;
    const auto bound=GetTickCount64();
    PrefabSources::Scope sources(original,name);
    LocalScene::Result scene;
    if (auto plan=LivePrefab::plans.find(name);plan!=LivePrefab::plans.end() && plan->second->HasAssembly()) {
        // All edits target the inactive private tree. Unity remaps local
        // references on each Instantiate; only events run on a live clone.
        try {LocalScene::Build(copy,parent,*plan->second,name,scene);}
        catch (...) {Log("BEM local scene partially unavailable resource="+name);}
    }
    const auto edited=GetTickCount64();
    if (!model) {
        if (!scene.applied && !scene.cloth) return nullptr;
        CompletedResource record;
        record.adapter=mod.adapter;record.adapter_owner=OwnAdapter(*mod.adapter);
        record.private_prefab=true;record.runtime_template=true;record.selection_key=mod.selection_key;
        if (!record.root.Set(copy)) return nullptr;
        PublishCompleted(std::move(record),copy);
    }
    if (scene.aliases) for (auto it=g_completed.rbegin();it!=g_completed.rend();++it) {
        if (!it->private_prefab || !it->root.Is(copy)) continue;
        it->prefab_aliases=std::move(scene.aliases);
        break;
    }
    if (!LinkTemplateInput(original,copy,mod,name,holder)) return nullptr;
    shell.published=true;
    sources.Publish(copy);
    void* keep[]{holder};
    InvokeVoid(Contract("prefab.keep_root"),nullptr,keep);
    RememberNativeTemplate(copy,original);
    WatchModelCloneSource(copy);
    Log(std::string(mod.migrate_legacy?"BEM legacy":"BEM 2.0 local")+" runtime prefab prepared resource="+name+
        " package="+mod.package_id+" revision="+std::to_string(g_model_revision)+
        " nativeCloth="+std::to_string(scene.cloth)+" layoutRepair="+std::to_string(layoutMismatch)+
        " edits="+std::to_string(scene.applied)+" skipped="+std::to_string(scene.skipped)+
        " profiles="+std::to_string(scene.profiles)+" cloneMs="+std::to_string(cloned-start)+
        " bindMs="+std::to_string(bound-cloned)+" sceneMs="+std::to_string(edited-bound)+
        " totalMs="+std::to_string(GetTickCount64()-start));
    return copy;
}
