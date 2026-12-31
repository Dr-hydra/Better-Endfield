// Production capture/commit, Instantiate observation, pump registration and
// Original restoration. The game/GPU are replaced by the existing typed fake.
bool CloneSupportTests() {
    unsigned failures = 0;
    const auto expect = [&](bool value, const std::string& message) {
        if (!value) {
            ++failures;
            std::cerr << "FAIL clone support: " << message << '\n';
        }
    };
    BE_HostApiV2 host{};host.runtime_invoke=InvokeFake;host.object_unbox=UnboxFake;host.copy_managed_string=StringFake;
    host.object_new=NewFake;host.gchandle_new=TrackedRoot;host.gchandle_free=TrackedFree;
    host.log=[](void*,const char*, BE_LogLevel,const char* text){captured_logs.emplace_back(text?text:"");};g_host=&host;
    ConfigureFakeObjectClasses();g_weak_new=TrackedWeak;
    g_weak_target=[](uint32_t h)->void* {auto it=tracked_handles.find(h);return it==tracked_handles.end()?nullptr:it->second;};
    g_array_new_specific=[](void*,uintptr_t count)->void* {auto* a=Make();a->array.resize(count);return a;};
    for (auto& method:g_methods) {method.method_info=&method;method.resolved=true;}
    g_renderer_class.type_object=Make("Renderer");g_static_renderer_class.class_info=Make("MeshRenderer");
    g_mesh_filter_class.type_object=Make("MeshFilter");g_material_class.class_info=Make("Material");
    g_skinned_renderer_class.class_info=Make("SkinnedRenderer");
    fake_transform_type=Make("TransformType");
    host.resolve_class=[](void*,const char*,const char*,const char*,BE_ResolvedClassV1* result)->BE_Result {
        result->class_info=fake_transform_type;result->type_object=fake_transform_type;return BE_Result_Ok;
    };
    g_enabled=true;g_stopping=false;g_probe={};g_hot_switch_runtime=false;g_clone_support_runtime=true;
    g_model_clone_coverage=true;g_model_pump_ms=GetTickCount64();
    Check(std::string_view(ModelAsyncDeliveryBlocker(GetTickCount64()))=="experimental-clone-synchronous",
        "clone support unexpectedly enabled async template delivery");
    InitializeModelJobs();
    ModRegistry parsed;std::string error;
    Check(ParseModRegistry("[CustomModel]\nclone_support=true\n",{},parsed,error) && parsed.clone_support && !parsed.hot_switch,
        "clone support is not independently parsed");
    Check(ParseModRegistry("[CustomModel]\n",{},parsed,error) && !parsed.clone_support,"clone support does not default off");
    Check(!ParseModRegistry("[CustomModel]\nclone_support=invalid\n",{},parsed,error),"invalid clone switch accepted");
    g_registry={};
    auto owner=std::make_shared<OwnedCharacterAdapter>();owner->id="wpn_clone";owner->world=owner->ui="wpn_clone_postmodel";
    owner->names={"blade_mesh"};owner->components={{owner->names[0].c_str(),6,"Meshes/blade",true}};
    owner->adapter={owner->id.c_str(),owner->world.c_str(),owner->ui.c_str(),"",false,owner->components,"weapon","assets/wpn_clone.prefab",0,true};
    g_registry.owned_adapters.push_back(owner);g_registry.enabled.push_back({&owner->adapter,{},"",false,true,"A"});
    struct Receiver {Fake* root;Fake* renderer;Fake* filter;Fake* bone;};
    const auto receiver=[&](std::string name,void* mesh,bool skinned=false) {
        auto* root=GameObject(std::move(name));auto* group=Make("Meshes");group->parent=root;
        auto* renderer=Make("blade");renderer->parent=group;root->array={renderer};
        renderer->materials=Array({Make("private-material-1"),Make("private-material-2")});
        auto* filter=Make("filter");renderer->filter=filter;filter->mesh=mesh;renderer->mesh=mesh;
        renderer->runtime_class=const_cast<void*>((skinned?g_skinned_renderer_class:g_static_renderer_class).class_info);
        auto* bone=Make("bone");bone->parent=root;renderer->bones=Array({bone});root->transforms=Array({bone});
        return Receiver{root,renderer,filter,bone};
    };
    auto* original=Make("blade_mesh");auto* output=Make("BEM-output-A");auto source=receiver(owner->world,original);
    BemPocData bem;BemComponent component;component.static_mesh=true;component.info.component_id=0;component.info.original_index_count=6;
    bem.components.push_back(component);
    std::shared_ptr<const ModelCloneLineage> snapshot;
    {
        ConstructionScope scope;std::vector<PreparedBinding> bindings;
        Check(CaptureGenericResourceBindings(owner->adapter,bem,source.root,bindings),"source capture failed");
        bindings[0].custom_mesh=output;bindings[0].custom_materials=Array({Make("output-1"),Make("output-2")});
        CompletedResource record;Check(RememberResource(owner->adapter,source.root,bindings,record,"A"),"source completion failed");
        Check(record.bindings[0].original!=nullptr,"clone support without hot switch lost Original");
        Check(CommitResource<PreparedBinding>(bindings,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Committed,"source commit failed");
        g_completed.push_back(std::move(record));WatchModelCloneSource(source.root);
        snapshot=CaptureModelCloneLineage(source.root);Check(bool(snapshot),"source lineage not captured");
    }
    auto clone=receiver(owner->world+"(Clone)#1",output),nested=receiver(owner->world+"(Clone)#2",output);
    void* private_materials=clone.renderer->materials;
    static Fake* clone_result=nullptr;
    static Fake* nested_result=nullptr;
    static int parent_token=0,method_token=0;
    clone_result=clone.root;nested_result=nested.root;
    g_original_public_instantiate_with_parent=[](void*,ModelCloneVector3 position,ModelCloneQuaternion rotation,void* parent,void* method)->void* {
        Check(parent==&parent_token && method==&method_token && position.z==3 && rotation.w==4,
            "public Instantiate with parent changed the forwarded arguments");
        return clone_result;
    };
    g_original_instantiate=[](void*,ModelCloneVector3 position,ModelCloneQuaternion rotation,void* method)->void* {
        Check(method==&method_token && position.z==3 && rotation.w==4,"public Instantiate changed the forwarded arguments");
        return nested_result;
    };
    g_original_public_instantiate=&ModelInstantiate;
    Check(ModelPublicInstantiateWithParent(source.root,{1,2,3},{0,0,0,4},&parent_token,&method_token)==clone.root &&
        g_model_deliveries.size()==1,"public Instantiate with parent did not observe the direct clone result");
    Check(ModelPublicInstantiate(clone.root,{1,2,3},{0,0,0,4},&method_token)==nested.root,"public Instantiate changed the clone result");
    nested.root->name+="_preview";
    g_original_public_instantiate_with_parent=nullptr;g_original_public_instantiate=nullptr;g_original_instantiate=nullptr;
    Check(g_model_deliveries.size()==2 && g_model_deliveries[0].clone_lineage && g_model_deliveries[1].clone_lineage,
        "nested public/internal Instantiate queued a duplicate or lost clone lineage");
    {
        ConstructionScope scope;PumpModelJobs(1);
        if (!IsCompletedResource(owner->adapter,clone.root,"A") || !IsCompletedResource(owner->adapter,nested.root,"A"))
            for (const auto& line:captured_logs) std::cerr<<line<<"\n";
        Check(IsCompletedResource(owner->adapter,clone.root,"A") && IsCompletedResource(owner->adapter,nested.root,"A"),
            "observed clone/private material copies were not adopted by pump");
        Check(clone.renderer->materials==private_materials && clone.filter->mesh==output,"inheritance rewrote instance material state");
        Check(g_model_jobs.empty(),"already inherited clone was rebuilt");
        clone.renderer->enabled=false;PumpModelJobs(2);
        Check(g_model_jobs.empty() && !clone.renderer->enabled,"game visibility change caused a synchronous-mode clone rebuild");
        clone.renderer->enabled=true;
        std::vector<PreparedBinding> restore;
        Check(PrepareDisabledResource(clone.root,&owner->adapter,restore),"clone Original preparation failed");
        Check(CommitResource<PreparedBinding>(restore,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Committed && clone.filter->mesh==original,
            "clone disable did not restore recorded Original");
        std::vector<PreparedBinding> again;
        Check(CaptureGenericResourceBindings(owner->adapter,bem,clone.root,again),"restored clone was refused on redelivery");
    }
    {
        ConstructionScope scope;std::string why;
        const auto refusesWithoutWrites = [&](const char* suffix, Fake* mesh, const char* context) {
            auto unknown=receiver(owner->world+suffix,mesh);
            const auto countBefore=g_completed.size();
            const auto writesBefore=fake_binding_write_calls;
            const auto displayed=unknown.filter->mesh;
            const auto materials=unknown.renderer->materials;
            const auto enabled=unknown.renderer->enabled;
            why.clear();
            const bool adopted=AdoptObservedModelClone(unknown.root,g_registry.enabled[0],*snapshot,why);
            const bool completed=IsCompletedResource(owner->adapter,unknown.root,"A");
            const bool unchanged=unknown.filter->mesh==displayed &&
                unknown.renderer->materials==materials && unknown.renderer->enabled==enabled;
            const auto writes=fake_binding_write_calls-writesBefore;
            expect(!adopted && !why.empty() && !completed && g_completed.size()==countBefore &&
                unchanged && writes==0, std::string(context)+": adopted="+
                std::to_string(adopted)+" completed="+std::to_string(completed)+
                " writes="+std::to_string(writes)+" receiverUnchanged="+std::to_string(unchanged));
        };
        {
            // The captured source identity can outlive the completed template.
            // Its saved Original is still valid, but no current output can be inherited.
            decltype(g_completed) retained;
            retained.swap(g_completed);
            refusesWithoutWrites("(Clone)#3",Make("blade_mesh"),"unknown Mesh without live template");
            auto reset=receiver(owner->world+"(Clone)#4",original);
            const auto writesBefore=fake_binding_write_calls;
            expect(AdoptObservedModelClone(reset.root,g_registry.enabled[0],*snapshot,why) &&
                !IsCompletedResource(owner->adapter,reset.root,"A") && reset.filter->mesh==original &&
                writesBefore==fake_binding_write_calls,"orphaned Original was marked as completed output");
            std::vector<PreparedBinding> bindings;
            expect(CaptureGenericResourceBindings(owner->adapter,bem,reset.root,bindings),
                "reset clone could not re-prepare");
            g_completed.swap(retained);
        }
        {
            // A live, matching template can supply generated outputs to a
            // clone which still holds the exact Original object.
            auto reset=receiver(owner->world+"(Clone)#40",original);
            expect(AdoptObservedModelClone(reset.root,g_registry.enabled[0],*snapshot,why) &&
                IsCompletedResource(owner->adapter,reset.root,"A") && reset.filter->mesh==output &&
                SameMaterialSet(reset.renderer->materials,source.renderer->materials),
                "live template did not transfer the recorded output to its Original");
            std::vector<PreparedBinding> restore;
            expect(PrepareDisabledResource(reset.root,&owner->adapter,restore) &&
                CommitResource<PreparedBinding>(restore,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Committed &&
                reset.filter->mesh==original,"inherited output did not restore its Original");
        }
        // Matching names and counts do not establish ownership of a new Mesh.
        refusesWithoutWrites("(Clone)#41",Make("blade_mesh"),"same-name unknown Mesh with live template");
        auto* foreign=Make("other_mesh");foreign->index_count=12;
        refusesWithoutWrites("(Clone)#42",foreign,"foreign Mesh with live template");
        original->index_count=7;
        refusesWithoutWrites("(Clone)#5",output,"changed Original behind inherited output");
        refusesWithoutWrites("(Clone)#43",original,"changed Original before template transfer");
        original->index_count=6;
        auto wrong_root=receiver("other_resource(Clone)",output);
        Check(!AdoptObservedModelClone(wrong_root.root,g_registry.enabled[0],*snapshot,why),"clone source bypassed resource identity");
        g_clone_support_runtime=false;
        refusesWithoutWrites("(Clone)#44",output,"disabled clone support");
        g_clone_support_runtime=true;
        // A queued clone remains tied to A even when its source now shows B.
        auto old_clone=receiver(owner->world+"(Clone)#6",output);
        NoteModelClone(source.root,old_clone.root,"clone.single");
        Check(g_model_deliveries.size()==1 && g_model_deliveries[0].clone_lineage->selection_key=="A","queued generation changed");
        // Rebuilding the same selection can replace its published Mesh. Never
        // transfer a newer output while processing an older observation.
        auto reset=receiver(owner->world+"(Clone)#45",original);
        source.filter->mesh=Make("BEM-output-A-rebuilt");
        Check(g_completed.front().root.Is(source.root) &&
            g_completed.front().bindings[0].mesh.Set(source.filter->mesh),"source rebuild fixture failed");
        const auto writes_before=fake_binding_write_calls;
        expect(AdoptObservedModelClone(reset.root,g_registry.enabled[0],*snapshot,why) &&
            !IsCompletedResource(owner->adapter,reset.root,"A") && reset.filter->mesh==original &&
            fake_binding_write_calls==writes_before,"older clone inherited a different template output");
        source.filter->mesh=Make("BEM-output-B");g_registry.enabled[0].selection_key="B";
        Check(AdoptObservedModelClone(old_clone.root,g_registry.enabled[0],*g_model_deliveries[0].clone_lineage,why) &&
            IsCompletedResource(owner->adapter,old_clone.root,"A") && !IsCompletedResource(owner->adapter,old_clone.root,"B"),
            "old clone was mislabeled as the current package generation");
        g_model_deliveries.clear();
    }
    // A formation clone still uses its own bone palette, including on restoration.
    {
        ConstructionScope scope;auto skin_owner=std::make_shared<OwnedCharacterAdapter>();
        skin_owner->id="chr_clone";skin_owner->world="chr_clone_postmodel";skin_owner->ui="chr_clone_uimodel";
        skin_owner->names={"blade_mesh"};skin_owner->components={{skin_owner->names[0].c_str(),6,"Meshes/blade",false}};
        skin_owner->adapter={skin_owner->id.c_str(),skin_owner->world.c_str(),skin_owner->ui.c_str(),"",false,skin_owner->components,"normal","assets/chr_clone.prefab",0,true};
        g_registry.owned_adapters.push_back(skin_owner);g_registry.enabled.push_back({&skin_owner->adapter,{},"",false,true,"skin"});
        auto skin_source=receiver(skin_owner->ui,original,true),skin_clone=receiver(skin_owner->ui+"(Clone)",output,true);
        auto skin_bem=bem;skin_bem.components[0].static_mesh=false;
        std::vector<PreparedBinding> bindings;
        Check(CaptureGenericResourceBindings(skin_owner->adapter,skin_bem,skin_source.root,bindings),"skinned source capture failed");
        bindings[0].custom_mesh=output;bindings[0].custom_materials=skin_source.renderer->materials;bindings[0].custom_bones=skin_source.renderer->bones;
        auto* proxy_mesh=Make("blade_mesh_lod1");proxy_mesh->index_count=3;
        const auto add_proxy=[&](const Receiver& receiver) {
            auto* group=Make("Shadow_Proxy");group->parent=receiver.root;
            auto* desktop=Make("SP_Desktop");desktop->parent=group;
            auto* proxy=Make("blade_shadowProxyDesktop");proxy->parent=desktop;
            proxy->runtime_class=receiver.renderer->runtime_class;
            proxy->mesh=proxy_mesh;proxy->bones=receiver.renderer->bones;proxy->materials=receiver.renderer->materials;
            receiver.root->array.push_back(proxy);
            return proxy;
        };
        auto* source_proxy=add_proxy(skin_source);
        auto* clone_proxy=add_proxy(skin_clone);clone_proxy->enabled=false;
        PreparedBinding proxy;
        proxy.component_id=bindings[0].component_id;proxy.renderer=source_proxy;
        proxy.original_mesh=proxy.custom_mesh=proxy_mesh;
        proxy.original_bones=proxy.custom_bones=source_proxy->bones;
        proxy.original_materials=proxy.custom_materials=source_proxy->materials;
        proxy.original_enabled=true;proxy.custom_enabled=false;
        bindings.push_back(std::move(proxy));
        CompletedResource record;Check(RememberResource(skin_owner->adapter,skin_source.root,bindings,record,"skin"),"skinned Original capture failed");
        Check(CommitResource<PreparedBinding>(bindings,ApplyPreparedBinding,RestorePreparedBinding)==CommitResult::Committed,"skinned commit failed");
        g_completed.push_back(std::move(record));auto skin_snapshot=CaptureModelCloneLineage(skin_source.root);
        Check(bool(skin_snapshot),"skinned provenance capture failed");std::string why;
        skin_clone.root->name+="_slot2";
        const auto* formationMod=g_registry.Match(skin_clone.root->name);
        Check(formationMod && AdoptObservedModelClone(skin_clone.root,*formationMod,*skin_snapshot,why),
            "renamed formation clone adoption failed");
        const auto& adopted_binding=g_completed.back().bindings[0];
        Check(adopted_binding.renderer.Is(skin_clone.renderer) && !adopted_binding.renderer.Is(skin_source.renderer),
            "skinned clone must capture its own Renderer for instance-local output");
        const auto& saved=adopted_binding.original;
        Check(ArrayValue(saved->bones.Get(),0)==skin_clone.bone && ArrayValue(saved->bones.Get(),0)!=skin_source.bone,
            "skinned clone borrowed template Transform");
        const auto& saved_proxy=g_completed.back().bindings[1];
        Check(!saved_proxy.enabled && saved_proxy.original->enabled && saved_proxy.original->mesh.Is(proxy_mesh),
            "desktop shadow proxy lost its own Original Mesh or enabled state");
        // A setter can fail after the palette and Mesh have been changed.
        // The pump needs the actual restored binding, never a completed output.
        auto retry=receiver(skin_owner->ui+"(Clone)#10",original,true);
        add_proxy(retry)->enabled=false;
        const auto previous_bones=retry.renderer->bones,previous_materials=retry.renderer->materials;
        reject_material_renderer=retry.renderer;rejected=false;
        const bool adopted=AdoptObservedModelClone(retry.root,*formationMod,*skin_snapshot,why);
        reject_material_renderer=nullptr;
        expect(rejected && adopted && retry.renderer->mesh==original &&
            retry.renderer->bones==previous_bones && retry.renderer->materials==previous_materials &&
            g_completed.back().root.Is(retry.root) && g_completed.back().selection_key.empty() &&
            !IsCompletedResource(skin_owner->adapter,retry.root,"skin"),
            "failed template transfer did not restore the clone for re-prepare");
        rejected=false;
        // The first renderer can inherit. A later refusal must leave it untouched.
        auto partial=receiver(skin_owner->ui+"(Clone)#9",original,true);
        auto* foreign_proxy=Make("blade_mesh_lod1");foreign_proxy->index_count=3;
        add_proxy(partial)->mesh=foreign_proxy;
        const auto count_before=g_completed.size();
        const auto writes_before=fake_binding_write_calls;
        why.clear();
        expect(!AdoptObservedModelClone(partial.root,*formationMod,*skin_snapshot,why) &&
            !why.empty() && g_completed.size()==count_before && fake_binding_write_calls==writes_before &&
            partial.renderer->mesh==original,"unknown shadow proxy allowed a partial clone transfer");
        auto missing=receiver(skin_owner->ui+"(Clone)#7",output,true);add_proxy(missing);missing.root->transforms=Array({});
        Check(!AdoptObservedModelClone(missing.root,*formationMod,*skin_snapshot,why),"missing Original bone path accepted");
        auto ambiguous=receiver(skin_owner->ui+"(Clone)#8",original,true);add_proxy(ambiguous);
        auto* duplicate=Make("bone");duplicate->parent=ambiguous.root;
        static_cast<Fake*>(ambiguous.root->transforms)->array.push_back(duplicate);
        const auto before_ambiguous=fake_binding_write_calls;
        expect(!AdoptObservedModelClone(ambiguous.root,*formationMod,*skin_snapshot,why) &&
            fake_binding_write_calls==before_ambiguous,"ambiguous Original bone path accepted or wrote bindings");
    }
    {
        ConstructionScope scope;
        auto* asset=GameObject("BEM16(Clone)");
        auto* anchor=Make("ActorRoot");anchor->parent=asset;
        auto* sourceRoot=Make("Bip001");sourceRoot->parent=anchor;
        auto* sourceBone=Make("Bip001_Pelvis");sourceBone->parent=sourceRoot;
        auto* rig=Make("ModRig");rig->parent=anchor;rig->game_object=GameObject("ModRig");
        auto* targetBone=Make("Hips");targetBone->parent=rig;
        const AnimatedSkeleton::Pose rest{0,0,0,0,0,0,1,1,1,1};
        const auto bind=[&](const std::string& rootPath) {
            auto description=std::make_shared<BemSkeletonResource>();
            description->resource_id="world";
            description->root_path=rootPath;
            description->nodes={
                {rootPath,{},"ActorRoot/Bip001","identity",{},rest,rest},
                {rootPath+"/Hips",rootPath,"ActorRoot/Bip001/Bip001_Pelvis","retarget_source",{},rest,rest},
            };
            AnimatedSkeleton source;
            source.description=std::move(description);
            return BindClonedAnimatedSkeleton(asset,source);
        };
        for (const auto* rootPath:{"ModRig","ActorRoot/ModRig"}) {
            auto bound=bind(rootPath);
            Check(bound && bound->node_transforms.size()==2 && bound->driven.size()==1 && bound->sources.size()==1,
                "BEM 1.6 clone failed to bind an anchored rig");
            Check(bound->node_transforms[0].Get()==rig && bound->driven[0].transform.Get()==targetBone &&
                bound->sources[0].transform.Get()==sourceBone &&
                bound->sources[0].path=="ActorRoot/Bip001/Bip001_Pelvis" && !bound->driven[0].native,
                "BEM 1.6 clone did not isolate its target transforms from its animation sources");
        }
        targetBone->name="MissingHips";
        Check(!bind("ModRig") && captured_logs.back().find(
            "resource=BEM16(Clone) fullPath=ActorRoot/ModRig/Hips node.path=ModRig/Hips")!=std::string::npos,
            "BEM 1.6 clone missing-target diagnostic lost the expected paths");

        auto* added=Make("Skirt");added->parent=sourceBone;added->game_object=GameObject("Skirt");
        auto* unchanged=Make("Unchanged");unchanged->parent=sourceRoot;
        auto* followed=Make("Followed");followed->parent=sourceRoot;
        auto changed=rest;changed[1]=0.1f;
        auto description=std::make_shared<BemSkeletonResource>();
        description->resource_id="world";
        description->root_path="ActorRoot/Bip001";
        description->nodes={
            {"ActorRoot/Bip001",{},"ActorRoot/Bip001","identity",{},rest,rest},
            {"ActorRoot/Bip001/Bip001_Pelvis","ActorRoot/Bip001","ActorRoot/Bip001/Bip001_Pelvis","retarget_source",{},rest,changed},
            {"ActorRoot/Bip001/Bip001_Pelvis/Skirt","ActorRoot/Bip001/Bip001_Pelvis",{},"follow_source",
                "ActorRoot/Bip001/Followed",rest,rest},
            {"ActorRoot/Bip001/Unchanged","ActorRoot/Bip001","ActorRoot/Bip001/Unchanged","retarget_source",{},rest,rest},
            {"ActorRoot/Bip001/Followed","ActorRoot/Bip001","ActorRoot/Bip001/Followed","retarget_source",{},rest,rest},
        };
        AnimatedSkeleton native_source;
        native_source.description=std::move(description);
        auto native_clone=BindClonedAnimatedSkeleton(asset,native_source);
        Check(native_clone && native_clone->driven.size()==2 && native_clone->driven[0].native &&
            native_clone->sources.size()==2 && native_clone->driven[0].transform.Get()==sourceBone &&
            native_clone->sources[0].transform.Get()==sourceBone,
            "legacy BEM 1.6 clone did not use its own native Transform for writeback");
        Check(!native_clone->driven[1].native && native_clone->driven[1].transform.Get()==added &&
            native_clone->sources[native_clone->driven[1].source].transform.Get()==followed &&
            native_clone->node_sources[3]==-1 && native_clone->node_sources[4]>=0,
            "unchanged native transforms were not pruned independently of follow_source sampling");
        Check(native_clone->added_roots.size()==1 && native_clone->added_roots[0].Get()==added->game_object,
            "legacy BEM 1.6 retirement did not isolate the added subtree from native bones");
    }
    snapshot.reset();DisableModelCloneHooks();g_model_targets.clear();g_model_jobs.clear();g_model_deliveries.clear();
    g_completed.clear();g_original_mesh_pins.clear();g_model_loader.reset();g_texture_streamer.reset();
    g_registry={};g_enabled=false;g_clone_support_runtime=false;g_hot_switch_runtime=false;g_model_pump_ms=0;
    Check(roots==0 && tracked_handles.empty(),"clone support leaked GC handles");
    g_renderer_class={};g_static_renderer_class={};g_mesh_filter_class={};g_skinned_renderer_class={};
    fake_transform_type=nullptr;g_weak_new=nullptr;g_weak_target=nullptr;g_host=nullptr;
    if (failures) {
        std::cerr << failures << " clone contract failure(s) after cleanup\n";
        return false;
    }
    std::cout<<"PASS experimental clones: synchronous delivery, private materials, nested observation, pump adoption, Original restoration, generations, bone isolation, refusal before writes and rollback\n";
    return true;
}
