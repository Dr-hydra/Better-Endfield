// The active game supplies both the hierarchy and the serialized classes.
// Build in the inactive template, before Unity clones it into a live owner.
// No process, team, or precomputed simulation data is borrowed from a donor.
namespace LocalCloth {
using Group=Prefab::Scene::ClothGroup;
using Json=Prefab::Scene::Json;
using Aliases=Prefab::Scene::Aliases;

struct Access {
    using Field=const void*(*)(void*,const char*);
    Field field=nullptr;
    RendererMaterialCacheApi::ClassMethod method=nullptr;
    RendererMaterialCacheApi::FieldSet set=nullptr,setObject=nullptr;
    BE_ResolvedClassV1 cloth{},single{},boolean{},gravityVector{},capsule{},sphere{},axis{},collider{},keyframe{},curve{};

    bool Init() {
        if (!g_host || !g_host->resolve_class || !g_host->field_get_value_object || !g_object_class) return false;
        auto game=GetModuleHandleW(L"GameAssembly.dll");
        if (!game) return false;
        field=reinterpret_cast<Field>(GetProcAddress(game,"il2cpp_class_get_field_from_name"));
        method=reinterpret_cast<decltype(method)>(GetProcAddress(game,"il2cpp_class_get_method_from_name"));
        set=reinterpret_cast<decltype(set)>(GetProcAddress(game,"il2cpp_field_set_value"));
        setObject=reinterpret_cast<decltype(setObject)>(GetProcAddress(game,"il2cpp_field_set_value_object"));
        g_host->resolve_class(g_host->context,"mscorlib.dll","System","Single",&single);
        g_host->resolve_class(g_host->context,"mscorlib.dll","System","Boolean",&boolean);
        // These are optional. For example gravityDirection is a Mathematics
        // float3 but a collider's center/size use UnityEngine.Vector3.
        g_host->resolve_class(g_host->context,"Unity.Mathematics.dll","Unity.Mathematics","float3",&gravityVector);
        g_host->resolve_class(g_host->context,"UnityEngine.CoreModule.dll","UnityEngine","Keyframe",&keyframe);
        g_host->resolve_class(g_host->context,"UnityEngine.CoreModule.dll","UnityEngine","AnimationCurve",&curve);
        const auto bone=[&](const char* name,BE_ResolvedClassV1& type) {
            g_host->resolve_class(g_host->context,"BeyondDynamicBone.dll","BeyondDynamicBone",name,&type);
        };
        bone("ColliderComponent",collider);
        bone("BeyondBoneCapsuleCollider",capsule);
        bone("BeyondBoneCapsuleCollider/Direction",axis);
        bone("BeyondBoneSphereCollider",sphere);
        return field && method && g_host->resolve_class(g_host->context,"BeyondDynamicBone.dll",
            "BeyondDynamicBone","BeyondBoneCloth",&cloth)==BE_Result_Ok && cloth.type_object;
    }
    const void* Find(void* owner,const char* key) const {
        return owner?field(g_object_class(owner),key):nullptr;
    }
    void* Get(void* owner,const char* key) const {
        auto* slot=Find(owner,key);
        return slot?RootTemporary(g_host->field_get_value_object(g_host->context,slot,owner)):nullptr;
    }
    template<class T>
    bool Matches(void* box) const {
        if (!box) return false;
        auto* type=g_object_class(box);
        if (!type) return false;
        if constexpr (std::is_same_v<T,float>) return type==single.class_info;
        else if constexpr (std::is_same_v<T,bool>) return type==boolean.class_info;
        else if constexpr (std::is_same_v<T,int32_t>) return type==axis.class_info;
        else if constexpr (std::is_same_v<T,Float3>) return type==gravityVector.class_info || type==g_vector3_class.class_info;
        else return false;
    }
    template<class T>
    bool Read(void* owner,const char* key,T& value) const {
        auto* box=Get(owner,key);
        return Matches<T>(box) && Unbox(box,value);
    }
    template<class T>
    bool Set(void* owner,const char* key,T value) const {
        if (!set || !Matches<T>(Get(owner,key))) return false;
        set(owner,Find(owner,key),&value);
        return true;
    }
    bool Call(void* owner,const char* name,int count,void** args,void** output=nullptr) const {
        auto* fn=owner?method(g_object_class(owner),name,count):nullptr;
        if (!fn) return false;
        void* error=nullptr;
        auto* result=g_host->runtime_invoke(g_host->context,fn,owner,args,&error);
        if (error) return false;
        if (output) *output=RootTemporary(result);
        return true;
    }
    int Count(void* list) const {
        int32_t value=-1;void* box=nullptr;
        return Call(list,"get_Count",0,nullptr,&box) && Unbox(box,value)?value:-1;
    }
    void* Item(void* list,int index) const {
        void* value=nullptr;void* args[]{&index};
        return Call(list,"get_Item",1,args,&value)?value:nullptr;
    }
    bool Replace(void* list,void* original,const std::vector<void*>& items) const {
        if (!list || list==original || !Call(list,"Clear",0,nullptr)) return false;
        for (void* value:items) {
            void* args[]{value};
            if (!Call(list,"Add",1,args)) return false;
        }
        if (Count(list)!=static_cast<int>(items.size())) return false;
        for (size_t i=0;i<items.size();++i) if (Item(list,static_cast<int>(i))!=items[i]) return false;
        return true;
    }
};

const Access& Api() {
    static const auto api=[] {Access result;if (!result.Init()) return Access{};return result;}();
    return api;
}

struct Donor {
    void* component{};
    void* data{};
    std::string name;
    bool chain{};
};

std::vector<Donor> Sources(const Access& api,void* model) {
    bool inactive=true;void* args[]{api.cloth.type_object,&inactive};
    void* list=Invoke(Contract("game_object.renderers"),model,args,false);
    std::vector<Donor> out;
    for (int i=0,n=ArrayLength(list);i<n;++i) {
        void* component=ArrayValue(list,i);
        if (!component || !IsNativeObjectAlive(component)) continue;
        void* data=api.Get(component,"serializeData");
        // Both enum fields are Int32 in the native cloth schema.
        int32_t kind=0,mode=0;
        if (!Unbox(api.Get(data,"clothType"),kind) || kind!=1) continue;
        const bool chain=Unbox(api.Get(data,"connectionMode"),mode) && mode==0;
        auto name=ObjectName(component);
        if (!name.starts_with("BE_Cloth_")) out.push_back({component,data,std::move(name),chain});
    }
    return out;
}
const Donor* Select(const std::vector<Donor>& sources,const Group& group) {
    const Donor* best=nullptr;
    int order=0;
    for (const auto& src:sources) {
        if (!group.edit && !src.chain) continue;
        if (!group.source.empty() && group.source!=src.name) continue;
        if (best && !group.source.empty()) return nullptr; // ambiguous explicit host
        const auto rank=Prefab::Scene::ClothPreference(group.preset,src.name);
        if (!best || rank<order) {best=&src;order=rank;}
    }
    return best;
}

#include "model_cloth_tuning.inc"
#include "model_cloth_colliders.inc"

// Structural changes invalidate native prebuild data, team attributes and
// transform indices. Keep the serialized configuration, regenerate the rest.
bool FreshBuildState(const Access& api,void* solver) {
    if (!api.setObject) return false;
    auto* old=api.Get(solver,"serializeData2");
    if (!old) return false;
    auto* fresh=RootTemporary(g_host->object_new(g_host->context,g_object_class(old)));
    if (!fresh || !api.Call(fresh,".ctor",0,nullptr)) return false;
    api.setObject(solver,api.Find(solver,"serializeData2"),fresh);
    return api.Get(solver,"serializeData2")==fresh;
}

using Bones=std::unordered_set<void*>;

// Existing native groups can intentionally overlap (e.g. Pelica's coat and
// ribbon). Never rewrite them or assume that every descendant of a named
// root is controlled. Reserve explicit roots and actual prebuilt bones only.
Bones NativeBones(const Access& api,const std::vector<Donor>& sources) {
    Bones used;
    for (const auto& src:sources) {
        uint8_t enabled=0;
        if (!Unbox(Invoke(Contract("prefab.light_enabled"),src.component,nullptr,false),enabled) || !enabled) continue;
        auto* host=Invoke(Contract("component.get_game_object"),src.component,nullptr,false);
        if (host && Unbox(Invoke(Contract("audit.active_self"),host,nullptr,false),enabled) && !enabled) continue;
        Bones excluded;
        auto* ignored=api.Get(src.data,"ignoreFromRootBones");
        for (int i=0,n=api.Count(ignored);i<n;++i) excluded.insert(api.Item(ignored,i));
        auto* roots=api.Get(src.data,"rootBones");
        for (int i=0,n=api.Count(roots);i<n;++i)
            if (void* bone=api.Item(roots,i);bone && !excluded.contains(bone)) used.insert(bone);
        auto* cache=api.Get(api.Get(src.component,"serializeData2"),"preBuildData");
        bool built=false;
        if (!api.Read(cache,"enabled",built) || !built) continue;
        auto* own=Invoke(Contract("component.get_transform"),src.component,nullptr,false);
        for (auto* key:{"uniquePreBuildData","proxyMesh","transformData","transformArray"}) cache=api.Get(cache,key);
        for (int i=0,n=ArrayLength(cache);i<n;++i)
            if (void* bone=ArrayValue(cache,i);bone && bone!=own && !excluded.contains(bone)) used.insert(bone);
    }
    return used;
}

// Import clears ignoreFromRootBones on new groups. AutoBuild sees the
// complete branch, so the second claim can overlap a parent or a child.
// Keep claims tentative until Attach publishes that particular solver.
const char* Claim(void* root,const Bones& used,Bones& pending) {
    if (!root) return "missing";
    std::vector<void*> branch{root};
    for (size_t i=0;i<branch.size();++i) {
        auto* bone=branch[i];
        if (used.contains(bone) || pending.contains(bone)) return "overlap";
        int32_t count=0;
        if (!Unbox(Invoke(Contract("transform.child_count"),bone,nullptr,false),count)) continue;
        if (!i && !count) return "no-child";
        for (int32_t index=0;index<count;++index) {
            void* args[]{&index};
            if (void* child=Invoke(Contract("transform.get_child"),bone,args,false)) branch.push_back(child);
        }
    }
    pending.insert(branch.begin(),branch.end());
    return nullptr;
}

#include "model_cloth_rebind.inc"

// Some players strip Import. Only a leaf host with no other scripts can be
// copied safely. Replace its serialized build state before any activation.
void* CopyHost(const Access& api,const Donor& src,void* holder,void*& child) {
    if (!api.setObject) return nullptr;
    void* source=Invoke(Contract("component.get_game_object"),src.component,nullptr,false);
    BE_ResolvedClassV1 component{};
    if (!source || g_host->resolve_class(g_host->context,"UnityEngine.CoreModule.dll","UnityEngine",
            "Component",&component)!=BE_Result_Ok || !component.type_object) return nullptr;
    bool inactive=true;void* counts[]{component.type_object,&inactive};
    if (ArrayLength(Invoke(Contract("game_object.renderers"),source,counts,false))!=2) return nullptr;
    bool stay=false;void* params[]{source,holder,&stay};
    auto* copy=Invoke(Contract("clone.with_parent"),nullptr,params,false);
    if (!copy || copy==source || !IsGameObjectResource(copy)) return nullptr;
    g_construction->assets.push_back(copy);
    child=Invoke(Contract("game_object.get_transform"),copy,nullptr);
    void* args[]{api.cloth.type_object};
    void* solver=Invoke(Contract("component.get_component"),child,args,false);
    if (!solver || solver==src.component) return nullptr;
    return FreshBuildState(api,solver)?solver:nullptr;
}

bool Attach(const Access& api,const Donor& src,const Group& group,void* holder,
        const std::vector<void*>& roots,const Rig& rig) {
    // Keep the candidate off the character tree until the whole group is
    // ready. A deferred Destroy on a failed attempt cannot leak into a clone.
    ConstructionScope scope;
    void* donorTransform=Invoke(Contract("component.get_transform"),src.component,nullptr);
    void* parent=donorTransform?Invoke(Contract("transform.get_parent"),donorTransform,nullptr):nullptr;
    AnimatedSkeleton::Pose pose{};
    if (!parent || parent==holder || !ReadSkeletonPose(donorTransform,pose)) return false;
    bool stay=false;
    void *child=nullptr,*solver=nullptr;
    const bool import=Contract("prefab.add_component")->resolved && Contract("prefab.cloth_import")->resolved;
    if (import) {
        void* go=NewAsset(g_game_object_class.class_info);
        if (!go || !InvokeVoid(Contract("game_object.ctor"),go,nullptr)) return false;
        child=Invoke(Contract("game_object.get_transform"),go,nullptr);
        void* park[]{holder,&stay};
        if (!child || !InvokeVoid(Contract("transform.set_parent"),child,park)) return false;
        void* args[]{api.cloth.type_object};
        solver=Invoke(Contract("prefab.add_component"),go,args,false);
    } else {
        solver=CopyHost(api,src,holder,child);
    }
    if (!solver || !child || !IsNativeObjectAlive(solver)) return false;
    auto* data=api.Get(solver,"serializeData");
    auto* state=api.Get(solver,"serializeData2");
    if (!data || data==src.data || !state || state==api.Get(src.component,"serializeData2")) return false;
    if (import) {
        bool deep=true;void* args[]{src.data,&deep};
        if (!InvokeVoid(Contract("prefab.cloth_import"),data,args)) return false;
    }
    // The fresh ClothSerializeData2 has no donor prebuild. Native AutoBuild
    // derives selection positions from this instance and fixes each root.
    if (!api.Replace(api.Get(data,"rootBones"),api.Get(src.data,"rootBones"),roots)) return false;
    auto* ignored=api.Get(data,"ignoreFromRootBones");
    if (ignored && !api.Replace(ignored,api.Get(src.data,"ignoreFromRootBones"),{})) return false;
    api.Set(data,"clothSimulateWeight",1.f);
    Changes changes;
    changes.parameters=Tune(api,data,src.data,group.parameters);
    auto* go=Invoke(Contract("component.get_game_object"),solver,nullptr);
    void* label[]{NewString(("BE_Cloth_"+group.id).c_str())};
    if (!go || !label[0] || !InvokeVoid(Contract("object.set_name"),go,label) || !SetTransformRest(child,pose))
        return false;
    bool active=true;void* on[]{&active};
    Enable(solver,true);
    if (!InvokeVoid(Contract("prefab.set_active"),go,on)) return false;
    void* move[]{parent,&stay};
    if (!InvokeVoid(Contract("transform.set_parent"),child,move)) return false;
    scope.published=true;
    // Add components to the character only after the solver was accepted.
    Colliders(api,rig,data,src.data,group.colliders,changes);
    auto* colliders=api.Get(api.Get(data,"colliderCollisionConstraint"),"colliderList");
    Log("BEM local cloth attached resource="+rig.resource+" group="+group.id+" source="+src.name+
        " roots="+std::to_string(roots.size())+" colliders="+std::to_string(api.Count(colliders))+
        " setup="+(import?"import":"clone")+changes.Detail(group));
    return true;
}

bool Edit(const Access& api,const Donor& src,const Group& group,const Rig& rig,bool toggled) {
    // This is the inactive private clone, never the game's asset or a live team.
    Changes changes;
    changes.parameters=Tune(api,src.data,nullptr,group.parameters);
    Colliders(api,rig,src.data,nullptr,group.colliders,changes);
    if (!changes.parameters && !changes.collision && !toggled) return false;
    Log("BEM local cloth edited resource="+rig.resource+" source="+src.name+changes.Detail(group)+
        (toggled?" enabled="+std::to_string(*group.enabled):""));
    return true;
}

size_t Build(void* model,void* holder,const Prefab::Scene::Plan& plan,const std::string& resource,
             const Aliases& aliases,LivePrefab::Paths& paths) {
    ConstructionScope optional;
    const auto& api=Api();
    if (!api.cloth.type_object) {Log("BEM local cloth unavailable: native component not found");return 0;}
    const auto sources=Sources(api,model);
    Rig rig{resource,aliases,paths,{}};
    const bool custom=std::any_of(plan.cloth.begin(),plan.cloth.end(),[](const Group& g) {
        return g.colliders.is_array() && !g.colliders.empty();
    });
    const bool adding=std::any_of(plan.cloth.begin(),plan.cloth.end(),[](const Group& g){return !g.edit;});
    if (paths.empty() && (custom || adding)) ReadResourceTransforms(model,paths);
    if (custom) rig.Scan(api,model);
    // An explicit set_cloth disable can release the named solver's roots.
    // Only its enabled flag changes here; donor parameters stay untouched.
    std::unordered_set<const Group*> toggled;
    for (const auto& edit:plan.cloth) if (edit.edit && edit.enabled)
        if (auto* src=Select(sources,edit);src && Enable(src->component,*edit.enabled)) toggled.insert(&edit);
    size_t groups=0;
    Bones used=adding?NativeBones(api,sources):Bones{};
    // Just like offline assembly, new groups inherit the original template,
    // not prior set_cloth overrides. Apply edits in their own declared order.
    for (bool edit:{false,true}) for (const auto& group:plan.cloth) try {
        if (edit!=group.edit) continue;
        const auto* source=Select(sources,group);
        if (edit) {
            if (source && Edit(api,*source,group,rig,toggled.contains(&group))) ++groups;
            else Log("BEM local cloth edit skipped resource="+resource+" source="+group.source);
            continue;
        }
        std::vector<void*> roots;
        Bones pending;
        if (source) for (const auto& path:group.roots) {
            auto* root=rig.Find(path);
            if (auto* reason=Claim(root,used,pending))
                Log("BEM local cloth root skipped resource="+resource+" group="+group.id+" root="+path+" reason="+reason);
            else roots.push_back(root);
        }
        if (source && !roots.empty() && Attach(api,*source,group,holder,roots,rig)) {
            used.merge(pending);
            ++groups;
        } else Log("BEM local cloth skipped resource="+resource+" group="+group.id+
            " sources="+std::to_string(sources.size())+" roots="+std::to_string(roots.size())+
            " donor="+(source?source->name:"none"));
    } catch (...) {Log("BEM local cloth error resource="+resource+" group="+group.id);}
    return groups;
}
} // namespace LocalCloth
