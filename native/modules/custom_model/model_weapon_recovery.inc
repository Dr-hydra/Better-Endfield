// Included by model_owner_reload.inc. Native replacement restores weapon
// slots synchronously, but the old hierarchy may take their objects with it
// at end of frame. Check once after the new skeleton has settled.
namespace WeaponRecovery {
constexpr uint64_t kDelayMs=100;
using RestoreFn=void(__fastcall*)(void*,void*);
RestoreFn original_restore=nullptr;
BE_ResolvedFieldV1 owner_field{},static_field{};

struct Pass {
    WeakManagedReference entity,weapon;
    uint32_t uid=0;
    int32_t root_id=0;
    uint64_t due=0;
    std::string resource;
    std::unordered_set<std::string> renderers;
    std::vector<WeakManagedReference> bundles;
};
std::vector<Pass> pending;
thread_local Pass* capturing=nullptr;

struct Capture {
    Pass* previous;
    explicit Capture(Pass* pass):previous(std::exchange(capturing,pass)) {}
    ~Capture() {capturing=previous;}
};

void __fastcall ObserveRestore(void* bundle,void* method) {
    // No global slot enumeration or fixed equipment indices. Only the
    // synchronous call on the owner reload thread contributes candidates.
    if (auto* pass=capturing; pass && bundle && g_enabled.load() && !g_stopping.load()) {
        try {
            if (std::none_of(pass->bundles.begin(),pass->bundles.end(),
                    [&](const auto& ref){return ref.Get()==bundle;})) {
                WeakManagedReference ref;
                if (ref.Set(bundle)) pass->bundles.emplace_back(std::move(ref));
            }
        } catch (...) { /* Observation must never suppress the original call. */ }
    }
    original_restore(bundle,method);
}

void InstallObserver() {
    owner_field={};static_field={};
    const auto* restore=Contract("weapon.restore_visuals");
    const BE_FieldDescriptorV1 owner{"Gameplay.Beyond.dll","Beyond.Gameplay.View",
        "WeaponComponent.WeaponBundle","m_comp","Beyond.Gameplay.View.WeaponComponent"};
    const BE_FieldDescriptorV1 fixed{"Gameplay.Beyond.dll","Beyond.Gameplay.View",
        "WeaponComponent.WeaponBundle","isStaticWeapon","System.Boolean"};
    if (!restore || !restore->resolved || !restore->pointer || !g_host->resolve_field ||
        !g_host->field_get_value_object ||
        g_host->resolve_field(g_host->context,&owner,&owner_field)!=BE_Result_Ok || !owner_field.field_info) {
        Log("Weapon slot observer unavailable, using renderer comparison");
        return;
    }
    g_host->resolve_field(g_host->context,&fixed,&static_field);
    if (g_host->create_hook(g_host->context,kModuleId,restore->pointer,reinterpret_cast<void*>(&ObserveRestore),
            reinterpret_cast<void**>(&original_restore))!=BE_Result_Ok || !original_restore)
        Log("Weapon slot hook unavailable, using renderer comparison");
}

// Include inactive renderers: an equipped weapon can be hidden until the
// next attack. Visibility or the count of active children alone is unreliable.
bool ReadRenderers(void* root,std::unordered_set<std::string>& names) {
    bool inactive=true;void* args[]{ModelRendererType(),&inactive};
    void* renderers=Invoke(Contract("game_object.renderers"),root,args,false);
    if (!renderers) return false;
    const int count=ArrayLength(renderers);
    for (int i=0;i<count;++i) {
        void* renderer=ArrayValue(renderers,i);
        if (!renderer || !IsNativeObjectAlive(renderer)) continue;
        auto name=ObjectName(renderer);
        if (name.find("wpn_")!=std::string::npos) names.emplace(std::move(name));
    }
    return true;
}

bool Begin(Pass& pass,void* entity,void* root) {
    void* weapon=Invoke(Contract("entity.weapon_component"),entity,nullptr,false);
    if (!weapon || !pass.entity.Set(entity) || !pass.weapon.Set(weapon)) return false;
    ReadRenderers(root,pass.renderers);
    return true;
}

void Schedule(Pass&& pass,uint32_t uid,int32_t root_id,const std::string& resource) {
    pass.uid=uid;pass.root_id=root_id;pass.resource=resource;
    pass.due=GetTickCount64()+kDelayMs;
    std::erase_if(pending,[&](const auto& old){return old.uid==uid;});
    pending.emplace_back(std::move(pass));
}

bool MissingDynamicSlot(void* bundle,void* view) {
    uint8_t fixed=0;
    if (!static_field.field_info || !Unbox(RootTemporary(g_host->field_get_value_object(
            g_host->context,static_field.field_info,bundle)),fixed) || fixed) return false;
    // A destroyed Unity wrapper is distinct from an intentionally empty slot.
    if (view && IsGameObjectResource(view) && !IsNativeObjectAlive(view)) return true;
    int32_t state=0;
    if (!InvokeValue(Contract("weapon.inner_state"),bundle,nullptr,state)) return false;
    // WeaponInnerState: ShowInFight, ShowInIdle, ForceShowInIdle.
    return state==1 || state==5 || state==8;
}

void Refresh(Pass& pass) {
    void* entity=pass.entity.Get();
    void* weapon=pass.weapon.Get();
    uint32_t uid=0;
    if (!weapon || !OwnerEntityValid(entity,uid) || uid!=pass.uid ||
        Invoke(Contract("entity.weapon_component"),entity,nullptr)!=weapon) return;
    void* component=Invoke(Contract("entity.get_model_com"),entity,nullptr);
    void* root=component?Invoke(Contract("model.get_model_go"),component,nullptr):nullptr;
    uint8_t valid=0,overridden=1;
    if (!IsGameObjectResource(root) || ModelInstanceId(root)!=pass.root_id ||
        ResourceBaseName(ObjectName(root))!=pass.resource ||
        !InvokeValue(Contract("model.visual_override"),component,nullptr,overridden) || overridden ||
        !InvokeValue(Contract("weapon.valid"),weapon,nullptr,valid) || !valid) return;

    bool missing=false;
    std::vector<void*> live;
    for (auto& ref:pass.bundles) {
        void* bundle=ref.Get();
        if (!bundle || !owner_field.field_info ||
            g_host->field_get_value_object(g_host->context,owner_field.field_info,bundle)!=weapon) continue;
        // An unavailable getter is not evidence that a dynamic slot is empty.
        void* part=nullptr;void* view=nullptr;
        if (!ReadNullableObject(Contract("weapon.part"),bundle,part) ||
            (part && !ReadNullableObject(Contract("weapon.view"),part,view))) continue;
        if (IsGameObjectResource(view) && IsNativeObjectAlive(view)) live.push_back(bundle);
        else if (MissingDynamicSlot(bundle,view)) missing=true;
    }
    std::unordered_set<std::string> current;
    const bool lost=!missing && !pass.renderers.empty() && ReadRenderers(root,current) &&
        std::any_of(pass.renderers.begin(),pass.renderers.end(),
            [&](const auto& name){return !current.contains(name);});
    if (!missing && !lost && live.empty()) return;

    // Loading consults the cached idle node before it resolves all mount
    // points. Refresh the skeleton first, then let the game choose visibility.
    if (void* base=Invoke(Contract("weapon.root_component"),entity,nullptr))
        InvokeVoid(Contract("weapon.invalidate_mounts"),base,nullptr);
    if (!InvokeVoid(Contract("weapon.update_mounts"),weapon,nullptr)) return;
    if (const auto* reload=Contract("weapon.reload"); (lost || missing) && reload && reload->resolved) {
        uint8_t reload_static=0,success=0;
        void* args[]{&reload_static};
        const bool called=InvokeValue(reload,weapon,args,success);
        if (called && success) InvokeVoid(Contract("weapon.reapply_alpha"),weapon,nullptr);
        if (!called || !success || ModelRuntimeDiagnosticsEnabled())
            Log("Hot switch weapon reload resource="+pass.resource+" reason="+
                (missing?"missing-slot":"lost-renderer")+" result="+(!called?"exception":success?"success":"refused"));
        // Reload may have disposed any of the old slots even if it threw.
        return;
    }
    bool restored=false;
    for (void* bundle:live) {
        if (InvokeVoid(Contract("weapon.restore_visuals"),bundle,nullptr)) restored=true;
    }
    if (restored) InvokeVoid(Contract("weapon.reapply_alpha"),weapon,nullptr);
}

void Pump(uint64_t now) {
    std::erase_if(pending,[&](auto& pass) {
        if (now<pass.due) return false;
        try {Refresh(pass);}
        catch (...) {Log("Hot switch weapon refresh failed resource="+pass.resource);}
        return true;
    });
}
} // namespace WeaponRecovery
