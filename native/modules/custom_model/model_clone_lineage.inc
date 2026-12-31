// Clone provenance is captured on the frame pump/synchronous delivery, before
// the game clones a watched source. Hook callbacks only enqueue that immutable
// generation; a later template hot switch must not change its Original donor.
struct ModelCloneLineageBinding {
    GenericMatching::ReceiverKey key;
    int32_t output_mesh_id=0;
    uint32_t component_id=0;
    std::string original_name;
    uint64_t original_indices=0;
    bool static_mesh=false;
    bool check_shadow=false;
    int32_t shadow=0;
    std::shared_ptr<SavedOriginalBinding> original;
};
struct ModelCloneLineage {
    const CharacterAdapter* adapter=nullptr;
    std::shared_ptr<OwnedCharacterAdapter> owner;
    std::string resource,selection_key;
    int32_t receiver_id=0;
    std::vector<ModelCloneLineageBinding> bindings;
    std::shared_ptr<AnimatedSkeleton> animated_skeleton;
};
int32_t ModelInstanceId(void* object);
std::shared_ptr<const ModelCloneLineage> CaptureModelCloneLineage(void* delivered,bool animatedOnly=false) {
    void* asset=ResolveLegacyModelReceiverRoot(delivered);
    if (!asset || !IsNativeObjectAlive(asset)) return {};
    const auto* mod=g_registry.Match(ObjectName(asset));
    if (!mod) return {};
    const CompletedResource* completed=nullptr;
    for (auto it=g_completed.rbegin();it!=g_completed.rend();++it)
        if (SameAdapter(*it->adapter,*mod->adapter) && it->root.Is(asset)) {completed=&*it;break;}
    if (!completed || completed->bindings.empty() || (animatedOnly && !completed->animated_skeleton)) return {};
    std::vector<GenericRendererCandidate> index;
    bool inactive=true;void* args[]{ModelRendererType(),&inactive};
    auto refuse=[&](const char* reason,const std::string& path={}) -> std::shared_ptr<const ModelCloneLineage> {
        if (completed->animated_skeleton)
            BE_LOG(Warn, "BEM 1.6 clone source refused resource="+ObjectName(asset)+" reason="+reason+" path="+path);
        return {};
    };
    if (!BuildGenericRendererIndex(*mod->adapter,asset,Invoke(Contract("game_object.renderers"),asset,args),index,BE_LOG_ENABLED(Debug)))
        return refuse("renderer index unavailable");
    auto lineage=std::make_shared<ModelCloneLineage>();
    lineage->adapter=completed->adapter;lineage->owner=completed->adapter_owner;lineage->receiver_id=ModelInstanceId(asset);
    lineage->animated_skeleton=completed->animated_skeleton;
    lineage->selection_key=completed->selection_key;lineage->resource=ResourceBaseName(ObjectName(asset));
    for (const auto& old:completed->bindings) {
        const auto found=std::find_if(index.begin(),index.end(),[&](const auto& c){return c.key==old.receiver_key;});
        if (found==index.end() || !old.mesh.Is(found->mesh) || !old.mesh.instance_id)
            return refuse("published mesh identity unavailable",old.receiver_key.path);
        GenericMatching::MeshIdentity identity;
        if (!old.original ||
            !ReadGenericMeshIdentity(old.original->ResolveMesh(found->mesh),GenericMatching::DonorOrigin::SavedOriginal,identity))
            return refuse("Original mesh identity unavailable",old.receiver_key.path);
        lineage->bindings.push_back({old.receiver_key,old.mesh.instance_id,old.component_id,identity.name,identity.indices,IsStaticRenderer(found->renderer),
#if defined(__ANDROID__) || defined(_WIN32)
            old.check_shadow,old.shadow,
#else
            false,0,
#endif
            old.original});
    }
    return lineage;
}
// The template record a clone lineage was captured from. Owner reloads create
// clones from the game prefab, which may still carry the Original renderers
// instead of the BEM-refreshed template outputs.
const CompletedResource* FindCloneTemplateRecord(const EnabledMod& mod,const ModelCloneLineage& lineage,void* asset) {
    for (const auto& record:g_completed) {
        if (!SameAdapter(*record.adapter,*mod.adapter) || record.selection_key!=lineage.selection_key ||
            record.bindings.empty()) continue;
        void* root=record.root.Get();
        if (!root || root==asset || !IsNativeObjectAlive(root)) continue;
        if (ModelInstanceId(root)!=lineage.receiver_id) continue;
        return &record;
    }
    return nullptr;
}
struct ModelClonePlan {
    CompletedResource record;
    std::vector<PreparedBinding> transfers;
    bool all_output=true;
};
bool PrepareModelClone(void* asset,const EnabledMod& mod,const ModelCloneLineage& lineage,
    ModelClonePlan& plan,bool inherit,std::string& why) {
    const auto refuse=[&](const char* text){why=text;return false;};
    auto& record=plan.record;
    std::vector<GenericRendererCandidate> index;
    bool inactive=true;void* args[]{ModelRendererType(),&inactive};
    if (!BuildGenericRendererIndex(*mod.adapter,asset,Invoke(Contract("game_object.renderers"),asset,args),index,BE_LOG_ENABLED(Debug)))
        return refuse("receiver paths unavailable/ambiguous");
    record.adapter=lineage.adapter;record.adapter_owner=lineage.owner;
    record.selection_key=lineage.selection_key;
    if (!record.root.Set(asset)) return refuse("clone identity unavailable");
    record.bindings.reserve(lineage.bindings.size());
    // Resolve each path once for both the displayed and Original palettes.
    // Null marks a duplicate path, which cannot identify a unique bone.
    std::unordered_map<std::string,void*> clone_transforms;
    bool clone_transforms_loaded=false;
    const auto ensure_clone_transforms=[&]() -> bool {
        if (clone_transforms_loaded) return true;
        BE_ResolvedClassV1 transform{};
        if (!g_host || !g_host->resolve_class || g_host->resolve_class(g_host->context,
            "UnityEngine.CoreModule.dll","UnityEngine","Transform",&transform)!=BE_Result_Ok || !transform.type_object)
            return false;
        void* parameters[]{transform.type_object,&inactive};
        void* transforms=Invoke(Contract("game_object.renderers"),asset,parameters);
        const int count=ArrayLength(transforms);
        if (!transforms || count<0 || count>8192) return false;
        for (int i=0;i<count;++i) {
            void* node=ArrayValue(transforms,i);std::string path;
            if (!node || !IsNativeObjectAlive(node) || !ResourceRelativePath(asset,node,path)) continue;
            auto [entry,inserted]=clone_transforms.emplace(std::move(path),node);
            if (!inserted) entry->second=nullptr;
        }
        clone_transforms_loaded=true;
        return true;
    };
    const CompletedResource* template_record=nullptr;
    const auto prepare_transfer=[&](const ModelCloneLineageBinding& source,const GenericRendererCandidate& current,
        PreparedBinding& transfer) -> bool {
        if (!template_record) template_record=FindCloneTemplateRecord(mod,lineage,asset);
        if (!template_record) return false;
        const auto& bindings=template_record->bindings;
        const auto donor=std::find_if(bindings.begin(),bindings.end(),[&](const auto& binding){
            return binding.receiver_key==source.key && binding.component_id==source.component_id &&
                binding.mesh.instance_id==source.output_mesh_id;
        });
        if (donor==bindings.end()) return false;
        transfer.renderer=current.renderer;
        transfer.original_mesh=current.mesh;transfer.original_materials=current.materials;
        transfer.original_bones=current.bones;transfer.original_enabled=current.enabled;
        transfer.custom_mesh=donor->mesh.Get();transfer.custom_enabled=donor->enabled;
        const int count=static_cast<int>(donor->materials.size());
        if (!transfer.custom_mesh || count!=ArrayLength(current.materials)) return false;
        transfer.custom_materials=NewArrayLike(current.materials,count,true);
        if (!transfer.custom_materials) return false;
        for (int i=0;i<count;++i)
            if (!SetArrayValue(transfer.custom_materials,i,donor->materials[static_cast<size_t>(i)].Get())) return false;
        if (!source.static_mesh) {
            if (donor->bone_paths.empty() || !ensure_clone_transforms()) return false;
            transfer.custom_bones=NewArrayLike(current.bones,static_cast<int>(donor->bone_paths.size()),true);
            if (!transfer.custom_bones) return false;
            for (size_t i=0;i<donor->bone_paths.size();++i) {
                const auto bone=clone_transforms.find(donor->bone_paths[i]);
                if (bone==clone_transforms.end() || !SetArrayValue(transfer.custom_bones,static_cast<int>(i),bone->second)) return false;
            }
        }
#if defined(__ANDROID__) || defined(_WIN32)
        transfer.change_shadow=donor->check_shadow;
        if (transfer.change_shadow) {
            if (!InvokeValue(Contract("android.shadow_get"),current.renderer,nullptr,transfer.original_shadow) ||
                !ReadNullableObject(Contract("android.shadow_mesh_get"),current.renderer,transfer.original_shadow_mesh)) return false;
            transfer.custom_shadow=donor->shadow;transfer.custom_shadow_mesh=donor->shadow_mesh.Get();
            if (donor->shadow_mesh.instance_id && !transfer.custom_shadow_mesh) return false;
        }
#endif
        return true;
    };
    for (const auto& source:lineage.bindings) {
        const auto found=std::find_if(index.begin(),index.end(),[&](const auto& c){return c.key==source.key;});
        if (found==index.end() || !source.original) return refuse("source component/Original unavailable");
        auto candidate=*found;
        if (const char* error=GenericCandidateContractError(asset,candidate,source.static_mesh)) return refuse(error);
        const bool output=source.output_mesh_id && ModelInstanceId(candidate.mesh)==source.output_mesh_id;
        if (!output && !source.original->mesh.Is(candidate.mesh))
            return refuse("clone Mesh is neither source output nor saved Original");
        void* original_mesh=source.original->ResolveMesh(candidate.mesh);
        if (!original_mesh || !IsNativeObjectAlive(original_mesh)) return refuse("saved Original Mesh released");
        CompletedBinding binding;binding.receiver_key=candidate.key;binding.renderer_name=ObjectName(candidate.renderer);
        if (source.component_id>=mod.adapter->components.size() || source.component_id>=lineage.adapter->components.size())
            return refuse("Original component identity differs");
        const auto& component=mod.adapter->components[source.component_id];
        const auto& declared=lineage.adapter->components[source.component_id];
        if (std::string_view(component.name)!=declared.name || component.indices!=declared.indices ||
            component.static_mesh!=declared.static_mesh || std::string_view(component.receiver_path)!=declared.receiver_path)
            return refuse("source component declaration changed");
        GenericMatching::MeshIdentity identity;
        if (!ReadGenericMeshIdentity(original_mesh,GenericMatching::DonorOrigin::SavedOriginal,identity) ||
            identity.name!=source.original_name || identity.indices!=source.original_indices)
            return refuse("saved Original Mesh identity changed");
#if defined(__ANDROID__)
        // Legacy world LOD1 was validated through the UI LOD0 -> world adapter
        // when the source committed. Its exact saved Original is a world donor,
        // so applying the UI component's LOD0 name/count would reject every clone.
        const bool paired_world=!mod.adapter->explicit_resource && lineage.resource==mod.adapter->world_resource;
#else
        const bool paired_world=false;
#endif
        bool derived_desktop_proxy=false;
#if defined(_WIN32)
        // PrepareWindowsShadows borrows the visible component ID for a proxy
        // whose own Mesh is retained. Its saved Original was verified above.
        derived_desktop_proxy=GenericMatching::ClassifyReceiver(source.key.path)==GenericMatching::Region::DesktopProxy &&
            source.key.path!=component.receiver_path && output && source.original->mesh.Is(candidate.mesh);
#endif
        if (!paired_world && !derived_desktop_proxy &&
            (identity.name!=component.name || (!mod.skip_validation && identity.indices!=component.indices))) {
            why="Original Mesh name/index count differs path="+source.key.path+
                " actual="+identity.name+"/"+std::to_string(identity.indices)+
                " expected="+component.name+"/"+std::to_string(component.indices);
            return false;
        }
        // A prefab reload may still display the exact saved Original. Stage
        // the template output locally, keeping the live receiver for rollback.
        const PreparedBinding* transfer=nullptr;
        if (!output && inherit && plan.all_output) {
            PreparedBinding pending;
            if (prepare_transfer(source,candidate,pending)) {
                transfer=&plan.transfers.emplace_back(std::move(pending));
                candidate.mesh=transfer->custom_mesh;candidate.materials=transfer->custom_materials;
                candidate.enabled=transfer->custom_enabled;
                if (transfer->custom_bones) candidate.bones=transfer->custom_bones;
            }
        }
        if (!output && !transfer) plan.all_output=false;
        binding.component_id=source.component_id;
        binding.enabled=candidate.enabled;binding.generated_mesh=!source.original->mesh.Is(candidate.mesh);
        if (!binding.renderer.Set(candidate.renderer)) return refuse("clone Renderer identity unavailable");
        if (!binding.mesh.Set(candidate.mesh)) return refuse("clone Mesh identity unavailable");
        for (int i=0;i<ArrayLength(candidate.materials);++i) {
            WeakObject material;
            if (!material.Set(ArrayValue(candidate.materials,i))) return refuse("clone material identity unavailable");
            binding.materials.push_back(std::move(material));
        }
        binding.generated_materials=binding.materials.size()!=source.original->materials.size();
        for (size_t i=0;!binding.generated_materials && i<binding.materials.size();++i)
            binding.generated_materials=!source.original->materials[i].Is(ArrayValue(candidate.materials,static_cast<int>(i)));
        binding.original=std::make_shared<SavedOriginalBinding>();binding.original->CopyIdentity(*source.original);
        if (!source.static_mesh) {
            // Every displayed bone and every Original palette entry belongs to
            // this clone. Template Transform objects are never borrowed.
            for (int i=0;i<ArrayLength(candidate.bones);++i) {
                void* bone=ArrayValue(candidate.bones,i);std::string path;WeakObject weak;
                if (!ResourceRelativePath(asset,bone,path) || !weak.Set(bone)) return refuse("clone bone identity unavailable");
                binding.bone_names.push_back(ObjectName(bone));binding.bone_paths.push_back(std::move(path));
                binding.bones.push_back(std::move(weak));
            }
            void* original_bones=found->bones;
            if (!source.original->bone_paths.empty()) {
                if (!ensure_clone_transforms()) return refuse("clone Transforms unavailable");
                original_bones=NewArrayLike(candidate.bones,static_cast<int>(source.original->bone_paths.size()));
                if (!original_bones) return refuse("clone Original palette allocation failed");
                for (size_t i=0;i<source.original->bone_paths.size();++i) {
                    const auto path_found=clone_transforms.find(source.original->bone_paths[i]);
                    if (path_found!=clone_transforms.end() && !path_found->second) return refuse("Original bone path ambiguous");
                    if (path_found==clone_transforms.end() || !SetArrayValue(original_bones,static_cast<int>(i),path_found->second))
                        return refuse("Original bone path unavailable");
                }
            }
            if (!binding.original->bones.Set(original_bones)) return refuse("clone Original palette capture failed");
        }
#if defined(__ANDROID__) || defined(_WIN32)
        binding.check_shadow=source.check_shadow;binding.shadow=source.shadow;
        if (source.check_shadow) {
            int32_t mode=-1;void* shadow_mesh=nullptr;
            if (transfer && transfer->change_shadow) {
                mode=transfer->custom_shadow;shadow_mesh=transfer->custom_shadow_mesh;
            } else if (!InvokeValue(Contract("android.shadow_get"),candidate.renderer,nullptr,mode) ||
                !ReadNullableObject(Contract("android.shadow_mesh_get"),candidate.renderer,shadow_mesh))
                return refuse("clone shadow state unavailable");
            if (mode!=source.shadow) return refuse("clone shadow mode differs");
            // A hidden appearance deliberately clears the shadow proxy, so an
            // empty proxy is the recorded state rather than a lost identity.
            // Only a proxy the clone actually kept has to be captured.
            if (shadow_mesh && !binding.shadow_mesh.Set(shadow_mesh)) return refuse("clone shadow mesh unavailable");
        }
        if (!binding.original->shadow_mesh.Set(source.original->shadow_mesh.Get())) return refuse("Original shadow unavailable");
#endif
        record.bindings.push_back(std::move(binding));
    }
    if (record.bindings.empty()) return refuse("source has no model bindings");
    if (!plan.all_output) record.selection_key.clear();
    else if (lineage.animated_skeleton) {
        record.animated_skeleton=BindClonedAnimatedSkeleton(asset,*lineage.animated_skeleton);
        if (!record.animated_skeleton) return refuse("clone animated skeleton unavailable");
    }
    return true;
}
bool AdoptObservedModelClone(void* asset,const EnabledMod& mod,const ModelCloneLineage& lineage,std::string& why,
    bool requireAnimatedOutput=false) {
    const auto refuse=[&](const char* text){why=text;return false;};
    if (!g_clone_support_runtime.load() && !lineage.animated_skeleton) return refuse("clone support disabled");
    if (!lineage.adapter || !SameAdapter(*lineage.adapter,*mod.adapter) ||
        ResourceBaseName(ObjectName(asset))!=lineage.resource) return refuse("source resource/adapter differs");
    // A receiver's own record always wins. Never overwrite its Original with a
    // foreign template or turn an externally changed binding into pristine.
    for (const auto& old:g_completed) if (SameAdapter(*old.adapter,*mod.adapter) && old.root.Is(asset)) {
        if (requireAnimatedOutput && (!old.animated_skeleton || old.selection_key!=mod.selection_key))
            return refuse("clone already has a different completed binding");
        return true;
    }
    if (g_completed.size()>=4096) return refuse("completed instance limit");
    // Prepare every receiver, including its Original palette, before the first
    // setter. A later unknown Mesh must leave the whole clone untouched.
    ModelClonePlan plan;
    if (!PrepareModelClone(asset,mod,lineage,plan,true,why)) return false;
    if (requireAnimatedOutput && !plan.record.animated_skeleton)
        return refuse("clone no longer inherits all animated output meshes");
    if (plan.all_output && !plan.transfers.empty()) {
        // A failed setter cannot establish inheritance, even in force-apply mode.
        const auto apply=[](PreparedBinding& binding){return ApplyPreparedBindingSteps(binding,false);};
        const auto result=CommitResource<PreparedBinding>(plan.transfers,apply,RestorePreparedBinding);
        if (result==CommitResult::RestoreFailed) return refuse("clone template transfer rollback failed");
        plan.all_output=result==CommitResult::Committed;
    }
    if (!plan.all_output && !plan.transfers.empty()) {
        if (requireAnimatedOutput) return refuse("clone animated output transfer failed");
        // The transfer was incomplete or rolled back. Record the actual clone
        // instead of the staged outputs so the pump can rebuild it normally.
        plan={};
        if (!PrepareModelClone(asset,mod,lineage,plan,false,why)) return false;
    }
    g_completed.push_back(std::move(plan.record));
    if (BE_LOG_ENABLED(Debug)) BE_LOG(Debug, "Experimental clone lineage accepted: "+ObjectName(asset)+" generation="+lineage.selection_key+
        " components="+std::to_string(lineage.bindings.size())+(plan.all_output?" inherited":" re-prepare")+
        (plan.transfers.empty()?"":" template-outputs="+std::to_string(plan.transfers.size())));
    return true;
}
