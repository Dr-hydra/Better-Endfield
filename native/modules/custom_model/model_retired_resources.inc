// A pooled instance, a clone not yet observed by the pump or a game material
// can still reference a *published* object. Elapsed time can never authorize
// Object.Destroy. Only uncommitted construction assets use that rollback path.
// CPU data and obsolete owners are trimmed regardless of the experimental
// option. An optional, coalesced engine sweep runs in the early PlayerLoop.
constexpr uint64_t kRetiredResourceDelayMs=1200;
constexpr uint64_t kRetirementCooldownMs=6000;
struct ModelRetirement {
    uint64_t due=0,earliest=0,started=0;
    uint64_t requests=0,completed=0;
    StrongReference operation;
    std::vector<std::shared_ptr<RestorationPin>> restore_pins;
    bool unavailable=false;
};
ModelRetirement g_retirement;

void PruneGeneratedMetadata() {
    PruneCpuGeometry();
    std::unordered_set<void*> live_morphs;
    std::erase_if(g_dynamic_meshes,[&](const auto& entry) {
        if (!entry.second.mesh.handle) return false;
        void* mesh=entry.second.mesh.Get();
        if (mesh && !g_driver_dirty_meshes.empty()) live_morphs.insert(mesh);
        return !mesh;
    });
    std::erase_if(g_driver_dirty_meshes,[&](void* mesh){return !live_morphs.contains(mesh);});
    std::erase_if(g_generated_texture_identity,[](const auto& entry){return !entry.second.object.Get();});
    std::erase_if(g_generated_texture_order,[](int32_t id){return !g_generated_texture_identity.contains(id);});
}
void RequestModelRetirement(uint64_t now) {
    if (!g_release_retired_resources_runtime.load() || g_retirement.unavailable) return;
    g_retirement.due=std::max(now+kRetiredResourceDelayMs,g_retirement.earliest);
    ++g_retirement.requests;
}
void NoteRetiredResource(CompletedResource& resource,uint64_t now) {
    if (resource.retirement_noted) return;
    if (resource.private_prefab) Prefab::ForgetRoot(resource.root.instance_id);
    resource.retirement_noted=true;
    resource.last_seen_ms=now;
    if (!resource.selection_key.empty() || resource.partial) RequestModelRetirement(now);
}
// Preserve only weak Original identities for a retired generation. A queued
// clone and a live receiver can share its current snapshot: detach from that
// snapshot before dropping the material-cache array and the native flag leases.
void RetireOriginalLineage(CompletedResource& record) {
    if (record.lineage_only) return;
    record.animated_skeleton.reset();
    for (auto& binding:record.bindings) {
        if (auto& original=binding.original) {
            auto identity=std::make_shared<SavedOriginalBinding>();
            identity->CopyIdentity(*original);
            identity->mesh_pin.reset();
            identity->bones.Set(original->bones.Get());
#if defined(__ANDROID__) || defined(_WIN32)
            identity->shadow_mesh_pin.reset();
            identity->shadow_mesh.Clone(original->shadow_mesh);
#endif
            original=std::move(identity);
        }
        // The old generation is used only to identify a mesh and its donors.
        decltype(binding.material_overrides){}.swap(binding.material_overrides);
        decltype(binding.blend_shapes){}.swap(binding.blend_shapes);
    }
    record.lineage_only=true;
}
bool ProtectModelRestoration(std::vector<std::shared_ptr<RestorationPin>>& pins) {
    std::unordered_set<int32_t> seen;
    const auto protect=[&](void* object) {
        if (!object) return false;
        auto pin=AcquireRestorationPin(object);
        if (!pin) return false;
        if (!seen.insert(pin->instance_id).second) return true;
        if (!pin->EnsureProtected()) return false;
        pins.push_back(std::move(pin));
        return true;
    };
    for (const auto& record:g_completed) {
        if (record.private_prefab || record.lineage_only || !record.root.Get()) continue;
        for (const auto& binding:record.bindings) {
            const auto& original=binding.original;
            if (!original || !binding.renderer.Get()) continue;
            if (binding.generated_mesh && !protect(original->ResolveMesh())) return false;
#if defined(__ANDROID__) || defined(_WIN32)
            if (original->change_shadow && original->shadow_mesh.instance_id &&
                !protect(original->shadow_mesh.Get())) return false;
#endif
            if (binding.generated_materials || original->material_cache_materials.handle) {
                if (original->material_present.size()!=original->materials.size()) return false;
                for (size_t i=0;i<original->materials.size();++i)
                    if (original->material_present[i] && !protect(original->materials[i].Get())) return false;
            }
        }
    }
    return true;
}
void ReleaseModelRetirementPins() {
    // This is called on the Unity thread before the hook is disabled.
    g_retirement={};
    for (const auto& [id,weak]:g_original_mesh_pins)
        if (auto lease=weak.lock()) lease->ReleaseAddedFlag();
}
void TickExperimentalRetiredResources(uint64_t now,bool busy) {
    auto& state=g_retirement;
    if (state.operation.handle) {
        uint8_t done=0;
        void* operation=state.operation.Get();
        if (!operation || !InvokeValue(Contract("async_operation.is_done"),operation,nullptr,done) || !done) return;
        state.operation.Set(nullptr);
        state.restore_pins.clear();
        ++state.completed;
        state.earliest=now+kRetirementCooldownMs;
        if (state.due) state.due=std::max(state.due,state.earliest);
        PruneGeneratedMetadata();
        Log("[RetiredResourceCleanup] unused-asset sweep complete elapsedMs="+std::to_string(now-state.started));
        return;
    }
    if (!state.due || state.unavailable || busy || now<state.due) return;
    if (!g_release_retired_resources_runtime.load()) {state.due=0;return;}
    const auto* unload=Contract("resources.unload_unused");
    const auto* done=Contract("async_operation.is_done");
    if (!unload || !unload->resolved || !done || !done->resolved || !g_weak_target) {
        state.unavailable=true;state.due=0;
        Log("[RetiredResourceCleanup] native sweep unavailable, keeping passive retirement");
        return;
    }
    std::vector<std::shared_ptr<RestorationPin>> pins;
    if (!ProtectModelRestoration(pins)) {
        state.due=now+kRetirementCooldownMs;
        Log("[RetiredResourceCleanup] deferred: cannot protect live Original assets");
        return;
    }
    state.due=0;
    void* operation=Invoke(unload,nullptr,nullptr);
    if (!operation) {
        state.unavailable=true;
        Log("[RetiredResourceCleanup] native sweep could not start, keeping passive retirement");
        return;
    }
    state.restore_pins=std::move(pins);
    state.started=now;
    if (!state.operation.Set(operation)) {
        // Unity has started a sweep. Retain restoration leases and never
        // launch another one if we cannot observe this operation's end.
        state.unavailable=true;
        Log("[RetiredResourceCleanup] cannot track operation, retaining protection until shutdown");
    }
}
