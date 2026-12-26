// Simulate native reachability collection. Published objects can be observed
// by arbitrary clones and are never destroyed by this module's timer.
bool cleanup_test_fail_inspection=false,cleanup_test_done=false;
size_t cleanup_test_submissions=0;
void* BE_CALL InvokeCleanupTest(void* context,const void* method,void* object,void** args,void** exception) {
    const auto key=std::string_view(static_cast<const MethodContract*>(method)->key);
    if (key=="resources.unload_unused") {++cleanup_test_submissions;return Make("async-operation");}
    if (key=="async_operation.is_done") return Scalar(cleanup_test_done);
    if (cleanup_test_fail_inspection && key=="object.get_hide_flags") {
        *exception=Make("cleanup inspection failed");return nullptr;
    }
    return InvokeFake(context,method,object,args,exception);
}
void RetiredResourceCleanupTests() {
    Check(roots==0 && tracked_handles.empty(),"cleanup fixture requires clean roots");
    ModRegistry parsed;std::string error;
    Check(ParseModRegistry("[CustomModel]\n",{},parsed,error) && !parsed.release_retired_resources,"cleanup must default off");
    Check(ParseModRegistry("[CustomModel]\nrelease_retired_resources=true\n",{},parsed,error) && parsed.release_retired_resources,"cleanup flag missing");
    Check(!ParseModRegistry("[CustomModel]\nrelease_retired_resources=invalid\n",{},parsed,error),"invalid cleanup flag accepted");
    BE_HostApiV1 host{};host.runtime_invoke=InvokeCleanupTest;host.object_unbox=UnboxFake;
    host.copy_managed_string=StringFake;host.gchandle_new=TrackedRoot;host.gchandle_free=TrackedFree;g_host=&host;
    for (auto& method:g_methods) {method.method_info=&method;method.resolved=true;}
    g_weak_new=TrackedWeak;
    g_weak_target=[](uint32_t handle)->void* {auto it=tracked_handles.find(handle);return it==tracked_handles.end()?nullptr:it->second;};
    ConfigureFakeObjectClasses();g_material_cache_api={};g_clone_support_runtime=false;
    g_completed.clear();g_retirement={};g_release_retired_resources_runtime=false;g_enabled=true;
    const CharacterAdapter adapter{"cleanup-test","cleanup-root","cleanup-ui","",false,{}};
    auto* root=GameObject("cleanup-root");auto* renderer=Make("cleanup-renderer");
    auto* original=Make("game-original");auto* source_material=Make("source-material");
    auto* preprotected=Make("game-protected-material");
    preprotected->props["hideFlags"]=kHideFlagDontUnloadUnusedAsset|8;
    source_material->props["hideFlags"]=4;
    auto* old_mesh=Make("old-custom-mesh");auto* old_material=Make("old-custom-material");
    auto* shared_texture=Make("shared-custom-texture");
    auto* live_clone=Make("unobserved-pooled-clone");live_clone->mesh=old_mesh;live_clone->materials=Array({old_material});
    auto record=[&](const char* selection,Fake* mesh) {
        CompletedResource r;r.adapter=&adapter;r.selection_key=selection;Check(r.root.Set(root),"record root failed");
        CompletedBinding b;Check(b.renderer.Set(renderer) && b.mesh.Set(mesh),"record renderer failed");
        b.generated_mesh=true;b.generated_materials=true;
        b.original=std::make_shared<SavedOriginalBinding>();
        Check(b.original->mesh.Set(original) && b.original->SetMaterials(Array({source_material,preprotected,nullptr})),"Original capture failed");
        b.original->EnsurePinned();
        r.bindings.push_back(std::move(b));return r;
    };
    RequestModelRetirement(1);
    Check(!g_retirement.due,"disabled cleanup tracked resources");
    g_release_retired_resources_runtime=true;
    {ConstructionScope scope;scope.published=true;scope.assets={old_mesh,old_material,shared_texture};
        PublishCompleted(record("A",old_mesh),root);}
    Check(!g_retirement.due,"initial publication queued game originals");
    auto* new_mesh=Make("new-custom-mesh");auto* new_material=Make("new-custom-material");
    new_material->textures[7]=shared_texture;renderer->mesh=new_mesh;renderer->materials=Array({new_material});
    {ConstructionScope scope;scope.published=true;scope.assets={new_mesh,new_material};PublishCompleted(record("B",new_mesh),root);}
    const uint64_t due=g_retirement.due;
    Check(due && g_retirement.requests==1,"replacement did not request one sweep");
    TickExperimentalRetiredResources(due-1,false);
    TickExperimentalRetiredResources(due,true);
    Check(!cleanup_test_submissions,"cleanup ignored delay or ran during a build");
    cleanup_test_fail_inspection=true;TickExperimentalRetiredResources(due,false);cleanup_test_fail_inspection=false;
    Check(!cleanup_test_submissions && g_retirement.due>due,"failed protection did not defer sweep");
    const uint64_t start=g_retirement.due;
    TickExperimentalRetiredResources(start,false);
    Check(cleanup_test_submissions==1 && g_retirement.operation.handle,"engine sweep not started");
    Check(source_material->props["hideFlags"]==(4|kHideFlagDontUnloadUnusedAsset),"original material not protected");
    Check(original->props["hideFlags"]&kHideFlagDontUnloadUnusedAsset,"Original mesh lost while displayed");
    RequestModelRetirement(start+1);RequestModelRetirement(start+2);
    TickExperimentalRetiredResources(start+3000,false);
    Check(cleanup_test_submissions==1,"overlapping sweeps");
    auto* failed=Make("failed-new-generation");
    {ConstructionScope rollback;rollback.assets={failed};}
    Check(failed->destroy_calls==1,"unpublished construction asset leaked");
    auto* gone=Make("expired-identity");RememberGeneratedTexture(gone,"gone");
    auto* replacement=Make("recycled-address");
    tracked_handles[g_generated_texture_identity.begin()->second.object.handle]=replacement;
    DynamicMeshRecord morph;Check(morph.mesh.Set(old_mesh),"morph handle missing");
    auto source=std::make_shared<BemMorphSet>();morph.morph=source;
    const int32_t old_id=morph.mesh.instance_id;g_dynamic_meshes.emplace(old_id,std::move(morph));
    PruneGeneratedMetadata();
    Check(g_dynamic_meshes.contains(old_id) && g_generated_texture_identity.empty() &&
        g_generated_texture_order.empty() && !replacement->destroy_calls,"stale identity or retained morph mishandled");
    old_mesh->alive=false;
    cleanup_test_done=true;TickExperimentalRetiredResources(start+3001,true);
    Check(!g_retirement.operation.handle && g_retirement.completed==1 && source.use_count()==1 &&
        !g_dynamic_meshes.contains(old_id),"sweep completion leaked native handle or CPU samples");
    Check(source_material->props["hideFlags"]==4 && preprotected->props["hideFlags"]==(8|kHideFlagDontUnloadUnusedAsset),
        "sweep changed game-owned flags");
    Check(!old_mesh->destroy_calls && !old_material->destroy_calls && !shared_texture->destroy_calls &&
        !new_mesh->destroy_calls && !original->destroy_calls,"published object destroyed instead of deferring to engine");
    TickExperimentalRetiredResources(g_retirement.due-1,false);
    Check(cleanup_test_submissions==1,"sweep bypassed cooldown");
    TickExperimentalRetiredResources(g_retirement.due,false);
    Check(cleanup_test_submissions==2,"subsequent retirements lost or not coalesced");
    auto& retired=g_completed.front();
    Check(retired.bindings.front().original->mesh_pin!=nullptr,"missing retained original");
    RetireOriginalLineage(retired);
    Check(!retired.bindings.front().original->mesh_pin && g_completed.back().bindings.front().original->mesh_pin,
        "trimming retired metadata lost active restore pin");
    ReleaseModelRetirementPins();
    Check(original->props["hideFlags"]==0 && source_material->props["hideFlags"]==4,"shutdown left protection flags");
    g_release_retired_resources_runtime=false;g_completed.clear();g_enabled=false;
    Check(roots==0 && tracked_handles.empty(),"cleanup bookkeeping retained GC roots");
    g_weak_new=nullptr;g_weak_target=nullptr;g_host=nullptr;
    std::cout<<"PASS retired resources: deferred native sweep, restore pins, pooled clone, ID reuse, CPU release and rollback\n";
}
