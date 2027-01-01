// Scene followers share the lead slot's solved pose. The game's NPC controller
// keeps animating and navigating. A temporary visual pose spans just rendering.
namespace SceneCast {
namespace CM = CharacterMotion;
using Pose = EiemBody::CrowdPose;
constexpr char kOwner[] = "betterendfieldnext.camera.crowd";
constexpr char kAnimation[] = "UnityEngine.AnimationModule.dll";
constexpr char kAvatar[] = "Beyond.NPC.Avatar";

struct Method {
    BE_ResolvedMethodV1 resolved{};
    bool Resolve(const BE_MethodDescriptorV1& spec) {
        if (!resolved.method_info && g_host && g_host->resolve_method) {
            BE_ResolvedMethodV1 next{};
            if (g_host->resolve_method(g_host->context,&spec,&next)==BE_Result_Ok) resolved=next;
        }
        return resolved.method_info!=nullptr;
    }
    void* Call(void* self,void** args=nullptr,bool* ok=nullptr) const {
        if (ok) *ok=false;
        if (!resolved.method_info || !g_host || !g_host->runtime_invoke) return nullptr;
        void* error=nullptr;
        auto* result=g_host->runtime_invoke(g_host->context,resolved.method_info,self,args,&error);
        if (ok) *ok=!error;
        return error?nullptr:result;
    }
    bool Flag(void* self,bool fallback=false) const {
        bool flag=false;
        return Unbox(Call(self),flag)?flag:fallback;
    }
};
struct PoseTransform { Vector3 position; Quaternion rotation; };
struct Api {
    Method find,findSorted,parent,active,getComponent,getParentComponent,humanBone,hasHierarchy;
    Method local,world,setLocal,setWorld,enabled,hidden,visible,bodyMesh,skinBones,bindposes;
    Method gpuObject,gpuLoaded,gpuVisible,rootBone;
    Method entity,npc,crowd,model,avatarGo,animatorAvatar,expandHierarchy;
    const void* crowdAvatar{};
    void *npcType{},*gpuType{},*entityType{},*skinType{},*rendererType{},*transformType{};
    const void* gpuInstance{};
    bool ready=false;

    bool Resolve() {
        if (ready) return true;
        if (!g_host || !g_host->resolve_method || !g_host->resolve_class) return false;
        auto type=[](const char* assembly,const char* ns,const char* name) -> void* {
            BE_ResolvedClassV1 v{};
            return g_host->resolve_class(g_host->context,assembly,ns,name,&v)==BE_Result_Ok?v.type_object:nullptr;
        };
        auto core=[](Method& dst,const char* cls,const char* method,const char* args,const char* result,uint32_t count) {
            return dst.Resolve({CM::kCore,"UnityEngine",cls,method,args,result,count});
        };
        npcType=type(CM::kGame,"Beyond.Gameplay.View.Animation","NPCAnimatorMono");
        gpuType=type(CM::kGame,"Beyond.Gameplay.Core","NpcGpuInstanceRef");
        entityType=type(CM::kGame,"Beyond.Gameplay.Core","ObjectMono");
        skinType=type(CM::kCore,"UnityEngine","SkinnedMeshRenderer");
        rendererType=type(CM::kCore,"UnityEngine","Renderer");
        transformType=type(CM::kCore,"UnityEngine","Transform");
        core(rootBone,"SkinnedMeshRenderer","get_rootBone",nullptr,"UnityEngine.Transform",0);
        if (gpuType && g_host->resolve_field && g_host->field_get_value_object) {
            const BE_FieldDescriptorV1 spec{CM::kGame,"Beyond.Gameplay.Core","NpcGpuInstanceRef","instance",
                                           "Beyond.Gameplay.Core.NpcGpuInstanceWithMat"};
            BE_ResolvedFieldV1 field{};
            if (g_host->resolve_field(g_host->context,&spec,&field)==BE_Result_Ok) gpuInstance=field.field_info;
            gpuObject.Resolve({CM::kGame,"Beyond.Gameplay.Core","NpcGpuInstanceWithMat","get_instance",nullptr,"UnityEngine.GameObject",0});
            gpuLoaded.Resolve({CM::kGame,"Beyond.Gameplay.Core","NpcGpuInstanceWithMat","get_isLoaded",nullptr,"System.Boolean",0});
            gpuVisible.Resolve({CM::kGame,"Beyond.Gameplay.Core","NpcGpuInstanceWithMat","get_isVisible",nullptr,"System.Boolean",0});
        }
        if (entityType) {
            constexpr auto gameplay="Beyond.Gameplay.Core";
            entity.Resolve({CM::kGame,gameplay,"ObjectMono","get_entity",nullptr,"Beyond.Gameplay.Core.Entity",0});
            npc.Resolve({CM::kGame,gameplay,"Entity","get_npc",nullptr,"Beyond.Gameplay.Core.NpcRootComponent",0});
            model.Resolve({CM::kGame,gameplay,"RootComponent","get_model",nullptr,"UnityEngine.Transform",0});
            if (g_host->resolve_field && g_host->field_get_value_object) {
                const BE_FieldDescriptorV1 spec{CM::kGame,"Beyond.NPC","NPCCrowdEntityComponent",
                                               "avatar","Beyond.NPC.Avatar.NPCAvatar"};
                BE_ResolvedFieldV1 field{};
                if (g_host->resolve_field(g_host->context,&spec,&field)==BE_Result_Ok) crowdAvatar=field.field_info;
                crowd.Resolve({CM::kGame,gameplay,"Entity","get_npcCrowd",nullptr,"Beyond.NPC.NPCCrowdEntityComponent",0});
                avatarGo.Resolve({CM::kGame,kAvatar,"NPCAvatar","GetModelGo",nullptr,"UnityEngine.GameObject",0});
            }
        }
        if (!core(find,"Object","FindObjectsByType","System.Type|UnityEngine.FindObjectsSortMode","UnityEngine.Object[]",2))
            core(findSorted,"Object","FindObjectsOfType","System.Type","UnityEngine.Object[]",1);
        core(getComponent,"Component","GetComponent","System.Type","UnityEngine.Component",1);
        core(getParentComponent,"Component","GetComponentInParent","System.Type|System.Boolean","UnityEngine.Component",2);
        core(enabled,"Renderer","get_enabled",nullptr,"System.Boolean",0);
        core(hidden,"Renderer","get_forceRenderingOff",nullptr,"System.Boolean",0);
        core(visible,"Renderer","get_isVisible",nullptr,"System.Boolean",0);
        core(bodyMesh,"SkinnedMeshRenderer","get_sharedMesh",nullptr,"UnityEngine.Mesh",0);
        core(skinBones,"SkinnedMeshRenderer","get_bones",nullptr,"UnityEngine.Transform[]",0);
        core(bindposes,"Mesh","get_bindposes",nullptr,"UnityEngine.Matrix4x4[]",0);
        humanBone.Resolve({kAnimation,"UnityEngine","Animator","GetBoneTransform","UnityEngine.HumanBodyBones","UnityEngine.Transform",1});
        animatorAvatar.Resolve({kAnimation,"UnityEngine","Animator","get_avatar",nullptr,"UnityEngine.Avatar",0});
        expandHierarchy.Resolve({kAnimation,"UnityEngine","AnimatorUtility","DeoptimizeTransformHierarchy","UnityEngine.GameObject","System.Void",1});
        const char* out="UnityEngine.Vector3&|UnityEngine.Quaternion&";
        const char* in="UnityEngine.Vector3|UnityEngine.Quaternion";
        ready=(find.resolved.method_info||findSorted.resolved.method_info) && rendererType &&
            core(active,"GameObject","get_activeInHierarchy",nullptr,"System.Boolean",0) &&
            core(parent,"Transform","get_parent",nullptr,"UnityEngine.Transform",0) &&
            core(local,"Transform","GetLocalPositionAndRotation",out,"System.Void",2) &&
            core(world,"Transform","GetPositionAndRotation",out,"System.Void",2) &&
            core(setLocal,"Transform","SetLocalPositionAndRotation",in,"System.Void",2) &&
            core(setWorld,"Transform","SetPositionAndRotation",in,"System.Void",2);
        return ready;
    }
} api;

bool ReadPose(const Method& method,void* transform,PoseTransform& pose) {
    if (!transform) return false;
    bool ok=false;
    void* args[]{&pose.position,&pose.rotation};
    method.Call(transform,args,&ok);
    return ok && IsFinite(pose.position) && IsUnitQuaternion(pose.rotation);
}
bool WritePose(const Method& method,void* transform,PoseTransform pose) {
    if (!transform || !IsFinite(pose.position) || !IsUnitQuaternion(pose.rotation)) return false;
    bool ok=false;
    void* args[]{&pose.position,&pose.rotation};
    method.Call(transform,args,&ok);
    return ok;
}
void* GameObject(void* component) {
    return component?Invoke(Contract("unity.component.game_object"),component,nullptr):nullptr;
}
void* TransformOf(void* component) {return component?CM::Call(CM::Transform,component):nullptr;}
bool Inside(void* node,void* root) {
    if (!node || !root) return false;
    if (node==root) return true;
    bool inside=false;
    void* args[]{root};
    return CM::Value(CM::IsChild,node,inside,args) && inside;
}
void* ParentComponent(void* node,void* type) {
    if (!node || !type) return nullptr;
    bool inactive=true;
    void* args[]{type,&inactive};
    return api.getParentComponent.Call(node,args);
}
void* Children(void* root,void* type) {
    if (!type) return nullptr;
    void* go=GameObject(root);
    bool inactive=false;
    void* args[]{type,&inactive};
    return go?CM::Call(CM::Children,go,args):nullptr;
}
int Length(void* array) {
    int dimension=0,length=0;
    void* args[]{&dimension};
    return array&&CM::Value(CM::ArrayLength,array,length,args)?length:0;
}
void* At(void* array,int index) {
    void* args[]{&index};
    return CM::Call(CM::ArrayValue,array,args);
}

// A target, or a scan being spread over frames, owns exactly its live handles.
struct Pins {
    std::vector<uint32_t> values;
    Pins()=default;
    Pins(const Pins&)=delete;
    Pins& operator=(const Pins&)=delete;
    ~Pins(){Clear();}
    bool Add(void* object) {
        if (!object || !g_host || !g_host->gchandle_new || !g_host->gchandle_free) return false;
        const auto id=g_host->gchandle_new(g_host->context,object,1);
        if (!id) return false;
        try {values.push_back(id);} catch (...) {g_host->gchandle_free(g_host->context,id);throw;}
        return true;
    }
    void Clear() {
        if (g_host && g_host->gchandle_free)
            for (auto id:values) g_host->gchandle_free(g_host->context,id);
        values.clear();
    }
};

void AfterRender();
void BeforeRender();
#include "scene_cast_skeleton.inc"

#include "scene_cast_targets.inc"

enum class Source : unsigned { Npc, Entity, Gpu, Animator, Skin, Count };
struct Candidate { void* root; void* animator; float distance; };
using Targets=std::vector<std::unique_ptr<Target>>;
bool NpcName(void* object) {
    if (!object) return false;
    const std::string name=LowerAscii(ObjectName(object));
    return name.starts_with("npc_") || name.starts_with("sk_npc_") || name.starts_with("s_npc_") ||
           name.starts_with("pedestrian") || name.starts_with("pedestrain");
}
bool Overlaps(void* a,void* b) {return Inside(a,b)||Inside(b,a);}
bool IsDancer(void* root) {
    for (const auto& actor:CM::runtime.actors)
        if (actor.Bound() && Overlaps(root,actor.root)) return true;
    return false;
}

// Visible articulated models get priority over the fallback. Distance only
// breaks ties so a nearby billboard cannot evict a dancer with usable limbs.
bool Preferred(const std::unique_ptr<Target>& a,const std::unique_ptr<Target>& b) {
    if (a->visible!=b->visible) return a->visible;
    if (a->full!=b->full) return a->full;
    return a->distance<b->distance;
}

struct Scan {
    Pins pins;
    std::unordered_map<void*,size_t> seen;
    std::vector<Candidate> candidates;
    Source source=Source::Npc;
    void* objects{};
    int count=0,cursor=0;
    size_t next=0;
    double startAfter=0;
    int lastFull=-1,lastSimple=-1,lastControllers=-1;

    void Clear() {
        candidates.clear();
        seen.clear();
        objects=nullptr;
        pins.Clear();
        source=Source::Npc;
        count=cursor=0;
        next=0;
    }
    void BeginSource() {
        void* types[]{api.npcType,api.entity.resolved.method_info?api.entityType:nullptr,
                      api.gpuType,CM::runtime.animator_class.type_object,api.skinType};
        void* type=types[static_cast<unsigned>(source)];
        if (!type) return;
        int unsorted=0;
        void* args[]{type,&unsorted};
        auto* result=api.find.resolved.method_info?api.find.Call(nullptr,args):api.findSorted.Call(nullptr,args);
        if (!pins.Add(result)) return;
        objects=result;
        count=Length(result);
    }
    void Collect(void* obj,Vector3 center,float radius) {
        if (!CM::AliveObject(obj)) return;
        void* animator=nullptr;
        void* root=TransformOf(obj);
        if (!root) return;
        if (source==Source::Entity) {
            // The NPC controller and its rendered model need not share a root.
            // Resolve only NPC entities, never the surrounding scene hierarchy.
            void* entity=api.entity.Call(obj);
            if (!entity) return;
            root=nullptr;
            if (api.crowdAvatar) {
                void* crowd=api.crowd.Call(entity);
                void* avatar=crowd?g_host->field_get_value_object(g_host->context,api.crowdAvatar,crowd):nullptr;
                void* go=avatar?api.avatarGo.Call(avatar):nullptr;
                if (go) root=Invoke(Contract("unity.game_object.transform"),go,nullptr);
            }
            if (!root) {
                void* npc=api.npc.Call(entity);
                if (npc) root=api.model.Call(npc);
            }
            if (!root) return;
        } else if (source==Source::Gpu) {
            if (api.gpuInstance) {
                auto* instance=g_host->field_get_value_object(g_host->context,api.gpuInstance,obj);
                if (instance) {
                    if (!api.gpuLoaded.Flag(instance,true) || !api.gpuVisible.Flag(instance,true)) return;
                    auto* go=api.gpuObject.Call(instance);
                    if (go) root=Invoke(Contract("unity.game_object.transform"),go,nullptr);
                }
            }
        } else if (source==Source::Animator) {
            if (!NpcName(obj)) return;
            animator=obj;
        } else if (source==Source::Skin) {
            // A named body can be wrapped in an anonymously named model.
            if (!NpcName(obj) && !NpcName(api.bodyMesh.Call(obj))) return;
            animator=ParentComponent(root,CM::runtime.animator_class.type_object);
            if (!animator) return;
            root=TransformOf(animator);
        }
        if (!root) return;
        if (!animator && source!=Source::Gpu) {
            void* args[]{CM::runtime.animator_class.type_object};
            animator=api.getComponent.Call(root,args);
        }
        if (auto found=seen.find(root);found!=seen.end()) {
            auto& prior=candidates[found->second];
            if (animator && !prior.animator && pins.Add(animator)) prior.animator=animator;
            return;
        }
        Vector3 position;
        if (!GetValue(Contract("unity.transform.position.get"),root,position) || !IsFinite(position)) return;
        const float distance=Magnitude(Subtract(position,center));
        if (!std::isfinite(distance) || (radius>0 && distance>radius) || IsDancer(root)) return;
        if (pins.Add(root) && (!animator || pins.Add(animator))) {
            seen.emplace(root,candidates.size());
            candidates.push_back({root,animator,distance});
        }
    }
    void TryBind(const Candidate& item,Targets& targets,int limit,double now) {
        if (!CM::AliveObject(item.root) || (item.animator && !CM::AliveObject(item.animator)) ||
            IsDancer(item.root)) return;
        void* attempted=nullptr;
        auto replace=targets.end();
        for (auto it=targets.begin();it!=targets.end();++it) {
            const auto& current=**it;
            if (!Overlaps(current.root,item.root)) continue;
            if (current.full && current.visible) return;
            if (current.root!=item.root) {
                // A wrapper may have been found before its animated child.
                if (current.visible && (!item.animator || current.animator==item.animator)) return;
                replace=it;
                break;
            }
            const bool newController=item.animator && item.animator!=current.animator;
            if (current.visible && !newController && now<current.checkAfter) return;
            if (current.triedExpand) attempted=current.animator;
            targets.erase(it); // release this exact root before reacquiring its lease
            replace=targets.end();
            break;
        }
        if (replace==targets.end() && limit>0 && targets.size()>=static_cast<size_t>(limit)) {
            replace=std::max_element(targets.begin(),targets.end(),Preferred);
            const auto& worst=**replace;
            if (worst.visible && worst.full && worst.distance<=item.distance+0.25f) return;
        }
        auto target=std::make_unique<Target>();
        if (!target->Bind(item.root,item.animator,CM::runtime.leases,attempted)) return;
        target->distance=item.distance;
        // Retry even previously animator-less placeholders. Avatar assembly
        // and LOD changes can expose the full character on the same object.
        target->checkAfter=now+1.25;
        if (replace==targets.end()) {
            targets.push_back(std::move(target));
            return;
        }
        const auto& prior=**replace;
        if (prior.visible && (prior.full!=target->full ? prior.full : prior.distance<=item.distance+0.25f)) return;
        *replace=std::move(target);
    }
    void Advance(Vector3 center,const CM::Config& config,Targets& targets) {
        const double now=NowSeconds();
        if (now<startAfter) return;
        // One Unity search per frame. A dense square or a late avatar expands
        // over several frames rather than monopolising the playback tick.
        constexpr double budget=0.0015;
        if (source!=Source::Count) {
            if (!objects) BeginSource();
            while (cursor<count) {
                Collect(At(objects,cursor++),center,config.scene_cast_radius);
                if (NowSeconds()-now>=budget) return;
            }
            objects=nullptr;
            count=cursor=0;
            source=static_cast<Source>(static_cast<unsigned>(source)+1);
            if (source==Source::Count)
                std::stable_sort(candidates.begin(),candidates.end(),
                    [](const Candidate& a,const Candidate& b){return a.distance<b.distance;});
            return;
        }
        while (next<candidates.size()) {
            TryBind(candidates[next++],targets,config.scene_cast_limit,now);
            if (NowSeconds()-now>=budget) return;
        }
        const int full=static_cast<int>(std::count_if(targets.begin(),targets.end(),
            [](const auto& t){return t->full;}));
        const int simple=static_cast<int>(targets.size())-full;
        const int controllers=static_cast<int>(std::count_if(targets.begin(),targets.end(),
            [](const auto& t){return t->animator!=nullptr;}));
        if (full!=lastFull || simple!=lastSimple || controllers!=lastControllers) {
            int mostPartial=0;
            for (const auto& t:targets) if (!t->full) mostPartial=std::max(mostPartial,t->jointsFound);
            BE_LOG(Info,"MMD crowd: candidates="+std::to_string(candidates.size())+
                ", full="+std::to_string(full)+", sway="+std::to_string(simple)+
                ", controllers="+std::to_string(controllers)+", max sway joints="+std::to_string(mostPartial)+
                ", reopened="+std::to_string(SkeletonMode::reopened)+
                ", expanded="+std::to_string(SkeletonMode::expanded.load(std::memory_order_relaxed)));
            lastControllers=controllers;
            lastFull=full;
            lastSimple=simple;
        }
        Clear();
        startAfter=now+1.25;
    }
};

struct Session {
    Targets targets;
    Scan scan;
    bool pending=false;
    bool drawing=false;
    bool reportedBody=false;
    bool warned=false;
    double nextResolve=0;

    void Restore(bool check) {
        if (!pending) return;
        pending=false;
        for (auto& target:targets) target->Restore(check);
    }
    void Clear(bool mainThread) {
        SkeletonMode::Stop();
        if (mainThread) Restore(!SkeletonMode::originalRender);
        pending=false;
        reportedBody=false;
        targets.clear();
        scan.Clear();
        scan.lastFull=scan.lastSimple=scan.lastControllers=-1;
        scan.startAfter=nextResolve=0;
    }
    void Pump(bool renderOnly) {
        const auto& character=CM::runtime;
        const auto& config=character.applied;
        if (CM::stopping.load() || !config || !config->enabled || !config->scene_cast) {
            SkeletonMode::prepared.store(false,std::memory_order_release);
            if (SkeletonMode::active.load()) Clear(true);
            return;
        }
        SkeletonMode::Prepare();
        if (!character.actors[0].active) {
            if (SkeletonMode::active.load()) Clear(true);
            return;
        }
        if (renderOnly && pending) return;
        if (NowSeconds()<nextResolve) return;
        if (!api.Resolve()) {
            if (!warned) BE_LOG(Warn,"MMD crowd: scene contracts unavailable; keeping the main dance.");
            warned=true;
            nextResolve=NowSeconds()+2;
            return;
        }
        SkeletonMode::Start();
        Restore(!SkeletonMode::originalRender);
        Vector3 center;
        if (!GetValue(Contract("unity.transform.position.get"),character.actors[0].root,center)||!IsFinite(center)) return;
        const int limit=config->scene_cast_limit;
        if (limit>0 && targets.size()>static_cast<size_t>(limit)) {
            std::sort(targets.begin(),targets.end(),Preferred);
            targets.resize(static_cast<size_t>(limit));
        }
        std::erase_if(targets,[](const auto& t){return t->expired;});
        if (!renderOnly) scan.Advance(center,*config,targets);
        Pose pose{};
        if (targets.empty() || !EiemBody::ReadCrowdPose(pose)) return;
        const Rhythm step=FollowStep(pose,character.current_seconds);
        pending=true;
        for (auto& target:targets) {
            if (!target->Draw(pose,step,center,config->scene_cast_radius)) {
                target->Restore();
                target->expired=true;
            } else if (!reportedBody && target->full && target->visible &&
                       pose.joints[Pose::LeftArm].valid && pose.joints[Pose::RightArm].valid &&
                       pose.joints[Pose::LeftLeg].valid && pose.joints[Pose::RightLeg].valid) {
                reportedBody=true;
                BE_LOG(Info,"MMD crowd: first visible arm and leg pose written, joints="+
                    std::to_string(target->jointsFound)+", transforms="+std::to_string(target->saved.size()));
            }
        }
    }
};
Session session;
void Stop(bool mainThread) {
    if (CM::stopping.load()) SkeletonMode::prepared.store(false,std::memory_order_release);
    session.Clear(mainThread);
    session.warned=false;
}

void Frame(bool renderOnly=false) {
    if (CM::stopping.load() || CM::in_callback) return;
    std::lock_guard lock(CM::gate);
    if (CM::stopping.load() || session.drawing || CM::runtime.thread_id!=GetCurrentThreadId()) return;
    const auto& config=CM::runtime.applied;
    if ((!config || !config->enabled || !config->scene_cast) &&
        !SkeletonMode::prepared.load() && !SkeletonMode::active.load()) return;
    struct Guard {
        Guard(){session.drawing=true;CM::in_callback=true;}
        ~Guard(){CM::in_callback=false;session.drawing=false;}
    } guard;
    try { session.Pump(renderOnly); }
    catch (...) {
        session.Clear(true);
        if (!session.warned) BE_LOG(Warn,"MMD crowd interrupted; the lead dance continues.");
        session.warned=true;
        session.nextResolve=NowSeconds()+2;
    }
}
void BeforeRender() { Frame(true); }
void AfterRender() {
    std::lock_guard lock(CM::gate);
    if (!session.drawing && !CM::stopping.load()) session.Restore(false);
}
void Reset() {
    SkeletonMode::ResetHooks();
    api={};
}
} // namespace SceneCast
