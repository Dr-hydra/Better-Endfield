// BattleNormalEffect is a pooled managed object, not a Unity component.
// Only its effectObj is a GameObject. The hooks never edit an effect, its
// shared prefab or its gameplay data. Unity lookups run on the model pump.
namespace LivePrefab::Battle {
namespace {
using Lifecycle=void(__fastcall*)(void*,const void*);
Lifecycle startOriginal=nullptr,clearOriginal=nullptr;
BE_ResolvedClassV1 battleClass{};
BE_ResolvedFieldV1 templateId{};
using Assignable=bool(*)(const void*,const void*);
Assignable assignable=nullptr;
std::atomic_bool enabled{false},pending{false};

struct Watch {
    WeakManagedReference effect;
    uint64_t order{};
    int32_t root{};
    std::string resource;
    Identity identity;
};
struct Owner {
    WeakObject root;
    uint64_t order{};
    std::string resource;
    Identity identity;
};
std::mutex incomingMutex;
uint64_t sequence=0;
std::unordered_map<void*,Watch> incoming,active;
std::unordered_map<int32_t,Owner> owners;

// A later callback on this wrapper supersedes even an unconsumed start.
// Record before entering the original so a nested recycle wins in order.
void Note(void* effect,bool start) noexcept {
    if (!effect || !enabled.load(std::memory_order_acquire) || !g_enabled.load() || g_stopping.load()) return;
    try {
        std::lock_guard lock(incomingMutex);
        if (!enabled.load() || !g_enabled.load() || g_stopping.load() || g_process_terminating.load()) return;
        Watch item;
        if (start && !item.effect.Set(effect)) return;
        item.order=++sequence;
        incoming.insert_or_assign(effect,std::move(item));
        pending.store(true,std::memory_order_release);
    } catch (...) {} // observation must never interfere with native playback
}
void __fastcall Started(void* effect,const void* method) {
    Note(effect,true);
    startOriginal(effect,method);
}
void __fastcall Cleared(void* effect,const void* method) {
    Note(effect,false);
    clearOriginal(effect,method);
}

std::string Resource(std::string_view raw) {
    auto base=ResourceBaseName(raw);
    const auto slash=base.find_last_of("/\\");
    if (slash!=base.npos) base.remove_prefix(slash+1);
    if (base.ends_with(".prefab")) base.remove_suffix(7);
    if (base.empty()) return {};
    if (Matches(base)) return std::string(base);
    // Asset paths are lower case, but the art often keeps a leading P_.
    std::string lower(base);
    for (char& c:lower) if (c>='A' && c<='Z') c=static_cast<char>(c-'A'+'a');
    return lower!=base && Matches(lower)?lower:std::string{};
}
void Actor(void* entity,uint32_t& uid,std::string& name) {
    uint32_t next=0;
    if (!OwnerEntityValid(entity,next) || !next) {uid=0;name.clear();return;}
    if (uid==next && !name.empty()) return;
    uid=next;name.clear();
    // A display name is not proof of a template. Leave the selector empty
    // until the original data is readable, even if the entity UID is known.
    if (templateId.field_info && g_host->field_get_value_object && Contract("battle.template")->resolved) {
        auto* data=Invoke(Contract("battle.template"),entity,nullptr,false);
        if (data) name=ManagedString(RootTemporary(g_host->field_get_value_object(
            g_host->context,templateId.field_info,data)));
    }
}
void ReadActors(void* effect,Identity& id) {
    Actor(Invoke(Contract("battle.caster"),effect,nullptr,false),id.caster_uid,id.caster);
    auto* ability=Invoke(Contract("battle.target"),effect,nullptr,false);
    Actor(ability?Invoke(Contract("battle.entity"),ability,nullptr,false):nullptr,id.target_uid,id.target);
}
bool Ended(void* effect) {
    uint8_t value=0;
    for (const auto* key:{"battle.pooled","battle.recycled"})
        if (Unbox(Invoke(Contract(key),effect,nullptr,false),value) && value) return true;
    return Unbox(Invoke(Contract("battle.valid"),effect,nullptr,false),value) && !value;
}
struct Candidate {
    Watch* watch{};
    void* effect{};
    void* asset{};
};

// Owner identity is evaluated once per live root, after merging all callbacks
// in this frame. A late ClearData from the previous borrower must not stop a
// newer borrower of the same pooled GameObject.
template<class Send>
void Dispatch(Send&& send) {
    const bool drain=pending.load(std::memory_order_acquire);
    if (!drain && active.empty() && owners.empty()) return;
    const bool main=g_pump_thread.load()==GetCurrentThreadId() && !g_process_terminating.load();
    const bool run=enabled.load() && !g_stopping.load() && g_enabled.load();
    if (run && !main) return;
    if (drain) {
        std::unordered_map<void*,Watch> changes;
        {
            std::lock_guard lock(incomingMutex);
            changes.swap(incoming);
            pending.store(false,std::memory_order_release);
        }
        if (run) for (auto& [wrapper,change]:changes) {
            if (change.effect.handle) active.insert_or_assign(wrapper,std::move(change));
            else active.erase(wrapper);
        }
    }
    if (!run) {
        active.clear();
        if (main && g_enabled.load()) for (auto& [_,old]:owners)
            if (auto* root=old.root.Get()) send(root,old.resource,Identity{});
        owners.clear();
        return;
    }
    if (active.empty() && owners.empty()) return;
    std::unordered_map<int32_t,Candidate> selected;
    for (auto& [wrapper,watch]:active) {
        auto* effect=watch.effect.Get();
        // IL2CPP can share method bodies. Check the actual receiver before
        // using any BattleNormalEffect getter, even on a distinct entry.
        if (!effect || effect!=wrapper) {watch.order=0;continue;}
        const auto* type=g_object_class(effect);
        if (!type || (type!=battleClass.class_info && (!assignable || !assignable(battleClass.class_info,type)))) {
            watch.order=0;continue;
        }
        uint32_t uid=0;
        if (!Unbox(Invoke(Contract("battle.uid"),effect,nullptr,false),uid) || !uid ||
            (watch.identity.uid && watch.identity.uid!=uid) || Ended(effect)) {
            watch.order=0;continue;
        }
        watch.identity.uid=uid;
        auto* asset=Invoke(Contract("battle.object"),effect,nullptr,false);
        const auto root=IsGameObjectResource(asset)?ModelInstanceId(asset):0;
        if (!root) {
            // Some starts precede the asynchronous object callback. Only
            // follow a waiting instance if its native resource already matches.
            if (watch.root || Resource(ManagedString(Invoke(Contract("battle.name"),effect,nullptr,false))).empty())
                watch.order=0;
            continue;
        }
        auto& winner=selected[root];
        if (winner.watch && winner.watch->order>watch.order) {watch.order=0;continue;}
        if (winner.watch) winner.watch->order=0;
        winner={&watch,effect,asset};
        if (watch.root!=root) {
            watch.root=root;
            auto raw=ObjectName(asset);
            if (raw.empty()) raw=ManagedString(Invoke(Contract("battle.name"),effect,nullptr,false));
            watch.resource=Resource(raw);
        }
    }
    for (auto& [root,winner]:selected) {
        auto& watch=*winner.watch;
        if (watch.resource.empty() || !Matches(watch.resource)) {watch.order=0;continue;}
        ReadActors(winner.effect,watch.identity);
        auto& old=owners[root];
        if (watch.order==old.order && watch.identity==old.identity) continue;
        if (!old.root.handle || g_weak_target(old.root.handle)!=winner.asset) {
            WeakObject next;
            if (!next.Set(winner.asset)) {watch.order=0;continue;}
            old.root=std::move(next);
        }
        send(winner.asset,watch.resource,watch.identity);
        old.order=watch.order;old.resource=watch.resource;old.identity=watch.identity;
    }
    std::erase_if(owners,[&](const auto& pair){
        const auto it=selected.find(pair.first);
        if (it!=selected.end() && it->second.watch->order) return false;
        if (auto* root=pair.second.root.Get()) send(root,pair.second.resource,Identity{});
        return true;
    });
    std::erase_if(active,[](const auto& pair){return !pair.second.order;});
}

using MethodFlags=uint32_t(*)(const void*,uint32_t*);
bool SeparateEntry(const MethodContract* method,const MethodContract* other,MethodFlags flags) {
    if (!method || !method->resolved || !method->method_info || !method->pointer || !flags ||
        (other && method->pointer==other->pointer)) return false;
    for (const auto* key:{"battle.base_start","battle.base_clear"}) {
        const auto* base=Contract(key);
        if (base && base->resolved && method->pointer==base->pointer) return false;
    }
    uint32_t impl=0;
    return !(flags(method->method_info,&impl)&0x10u); // instance method
}
} // namespace

void Enable(bool value) {
    // A callback could be inside Note between its second gate and insertion.
    // On disable, synchronize with it once in Pump, even if the queue looked
    // empty. All subsequent idle pumps can skip both the lock and allocation.
    if (enabled.exchange(value,std::memory_order_acq_rel) && !value)
        pending.store(true,std::memory_order_release);
}
void Pump() {
    try {Dispatch(Publish);}
    catch (...) {Log("BEM battle event observation unavailable in this frame");}
}
void Install() {
    battleClass={};templateId={};assignable=nullptr;
    if (!g_host || !g_host->resolve_class || !g_host->create_hook || !g_object_class ||
        !g_weak_new || !g_weak_target || !g_host->gchandle_free) {
        Log("BEM battle events start=0 reason=host-or-weak-handles");return;
    }
    if (!Contract("battle.uid")->resolved || !Contract("battle.object")->resolved) {
        Log("BEM battle events start=0 uid="+std::to_string(Contract("battle.uid")->resolved)+
            " object="+std::to_string(Contract("battle.object")->resolved));return;
    }
    if (g_host->resolve_class(g_host->context,"Gameplay.Beyond.dll","Beyond.Gameplay",
        "BattleNormalEffect",&battleClass)!=BE_Result_Ok || !battleClass.class_info) {
        Log("BEM battle events start=0 reason=BattleNormalEffect-unavailable");return;
    }
    const BE_FieldDescriptorV1 id{"Gameplay.Beyond.dll","Beyond.Gameplay","GameDataWithId","id","System.String"};
    if (g_host->resolve_field && g_host->resolve_field(g_host->context,&id,&templateId)!=BE_Result_Ok) templateId={};
    const auto game=GetModuleHandleW(L"GameAssembly.dll");
    const auto flags=reinterpret_cast<MethodFlags>(GetProcAddress(game,"il2cpp_method_get_flags"));
    assignable=reinterpret_cast<Assignable>(GetProcAddress(game,"il2cpp_class_is_assignable_from"));
    const auto* start=Contract("battle.start");
    const auto* clear=Contract("battle.clear");
    const auto attach=[&](const MethodContract* method,const MethodContract* other,Lifecycle fn,Lifecycle& original) {
        return SeparateEntry(method,other,flags) &&
            g_host->create_hook(g_host->context,kModuleId,method->pointer,reinterpret_cast<void*>(fn),
                reinterpret_cast<void**>(&original))==BE_Result_Ok && original;
    };
    const bool started=attach(start,clear,&Started,startOriginal);
    const bool cleared=started && attach(clear,start,&Cleared,clearOriginal);
    const bool entity=Contract("entity.is_valid")->resolved && Contract("entity.uid")->resolved;
    Log("BEM battle events start="+std::to_string(started)+" clear="+std::to_string(cleared)+
        " caster="+std::to_string(entity && Contract("battle.caster")->resolved)+
        " target="+std::to_string(entity && Contract("battle.target")->resolved && Contract("battle.entity")->resolved)+
        " templateId="+std::to_string(Contract("battle.template")->resolved && templateId.field_info && g_host->field_get_value_object)+
        " pooled="+std::to_string(Contract("battle.pooled")->resolved)+
        " recycled="+std::to_string(Contract("battle.recycled")->resolved)+
        " valid="+std::to_string(Contract("battle.valid")->resolved)+
        (started?"":!flags?" reason=method-flags-unavailable":!start->resolved?" reason=OnEffectStart-unavailable":
            " reason=OnEffectStart-shared-or-hook-failed"));
}
} // namespace LivePrefab::Battle
