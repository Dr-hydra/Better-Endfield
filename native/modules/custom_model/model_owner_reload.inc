// Experimental hot-switch owner reload.
//
// The cached template asset is refreshed in place with the same preparation as
// the first delivery. Live scene instances are NOT rebound in place: the
// game's own model lifecycle recreates the main model from the refreshed
// template, so EntityRenderHelper and its private material cache initialize
// from a clean state. Only model instances that can be traced to their owner
// BaseModelComponent take this path; anything else falls back to the existing
// in-place rebind so the experiment degrades cleanly.
std::atomic_bool g_owner_reload_runtime{false};
BE_ResolvedClassV1 g_base_model_component_class{};

bool ModelOwnerReloadContractsResolved() {
    return g_base_model_component_class.class_info && g_base_model_component_class.type_object &&
        Contract("component.get_component_in_parent") && Contract("component.get_component_in_parent")->resolved &&
        Contract("model.remove_main_part") && Contract("model.remove_main_part")->resolved &&
        Contract("model.load_main_model_sync") && Contract("model.load_main_model_sync")->resolved;
}

void ResolveModelOwnerReloadClass() {
    g_base_model_component_class={};
    if (!g_host || !g_host->resolve_class) return;
    BE_ResolvedClassV1 resolved{};
    if (g_host->resolve_class(g_host->context,"Gameplay.Beyond.dll","Beyond.Gameplay.View",
            "BaseModelComponent",&resolved)==BE_Result_Ok && resolved.class_info && resolved.type_object) {
        g_base_model_component_class=resolved;
        return;
    }
    Log("[OwnerReload] BaseModelComponent class unavailable; live instances keep in-place rebind");
}

// Scene instances cloned from a prefab carry Unity's "(Clone)" suffix (or the
// module's "(Clone)#N" tag); delivered template assets do not.
bool IsClonedModelInstanceRoot(void* root) {
    if (!root) return false;
    return ObjectName(root).find("(Clone)")!=std::string::npos;
}

// Asks the game to release and reload the owner's main model. The old root is
// destroyed by the game and a new clone is created from the current template.
bool ReloadModelOwner(void* root,std::string& outcome) {
    if (!root || !IsNativeObjectAlive(root) || !IsGameObjectResource(root)) {outcome="root-invalid";return false;}
    if (!ModelOwnerReloadContractsResolved()) {outcome="contracts-unavailable";return false;}
    void* type_args[]{g_base_model_component_class.type_object};
    void* component=Invoke(Contract("component.get_component_in_parent"),root,type_args);
    if (!component || !IsNativeObjectAlive(component)) {outcome="model-component-not-found";return false;}
    // The component's current model must be the scanned root; refuse otherwise.
    if (const auto* get_model=Contract("model.get_model_go"); get_model && get_model->resolved) {
        void* current=Invoke(get_model,component,nullptr);
        if (current && current!=root) {outcome="owner-model-mismatch";return false;}
    }
    if (!InvokeVoid(Contract("model.remove_main_part"),component,nullptr)) {outcome="remove-main-part-failed";return false;}
    if (!InvokeVoid(Contract("model.load_main_model_sync"),component,nullptr)) {outcome="load-main-model-failed";return false;}
    outcome="reloaded";
    return true;
}
