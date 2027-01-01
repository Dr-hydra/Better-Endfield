#include "../../modules/camera/module.cpp"
#include "../../shared/motion/pose_lease_registry.h"
#include "eiem_body_fake.h"
#include "test_support.h"
using namespace BetterEndfieldNext;
using namespace BetterEndfieldNext::CameraModule;
namespace CM=BetterEndfieldNext::CameraModule::CharacterMotion;
namespace Crowd=BetterEndfieldNext::CameraModule::SceneCast;
using LoadState=BetterEndfieldNext::EiemBody::LoadState;
struct Object {
    bool alive=true;
    Object* transform=nullptr;
    Object* model_com=nullptr;
    Object* model_go=nullptr;
    Object* movement=nullptr;
    std::vector<Object*> animators;
    std::vector<Object*> skinned, meshes;
    bool outline=false;
    Vector3 position{};
    bool human=true,enabled=true;
    Quaternion rotation{};
    Object* parent=nullptr;
    Object* controller=nullptr;
    bool gameplay=false,optimized=false;
    std::string name;
    std::vector<Object*> transforms;
};
struct Rig {
    Object entity,component,model,animator,root,movement;
    void Setup(float x) {
        entity.model_com=&component;component.model_go=&model;model.transform=&root;root.transform=&root;
        animator.transform=&root;model.animators={&animator};entity.movement=&movement;root.position={x,0,0};
    }
};
struct PlayerFake {char header[16]{};void* manager=nullptr;};
Rig leader,member1,member2;
Object leader_skin_a,leader_skin_b,leader_mesh,member1_skin,member2_skin;
Object manager;
PlayerFake player;
std::vector<Object*> squad,crowdMarkers;
enum CrowdMethod : uintptr_t {
    ListCrowd=1020, Parent, LocalPose, WritePose, GoOf, GetName, GetActive, ComponentByType,
    WorldPose, WriteWorld, SkinBones, BodyMesh, BindPoses, HasTree, Avatar, ExpandTree
};
std::vector<Crowd::BindMatrix> bindMatrices;
Crowd::PoseTransform World(const Object* o) {
    Crowd::PoseTransform pose{o->position,o->rotation};
    for(auto* p=o->parent;p;p=p->parent) {
        pose.position=Add(p->position,RotateVector(p->rotation,pose.position));
        pose.rotation=Multiply(p->rotation,pose.rotation);
    }
    return pose;
}
int BE_CALL TextFake(void*,const void* pointer,char* buffer,size_t length) {
    return std::snprintf(buffer,length,"%s",static_cast<const Object*>(pointer)->name.c_str());
}
std::map<uint32_t,void*> pins;
uint32_t next_pin=1;
Motion::PoseLeaseRegistry registry;
uint64_t BE_CALL Acquire(const void* root,const char* owner){return registry.Acquire(root,owner);}
int BE_CALL Owns(const void* root,const char* owner,uint64_t id){return registry.Owns(root,owner,id);}
int BE_CALL Release(const void* root,const char* owner,uint64_t id){return registry.Release(root,owner,id);}
const BE_PoseLeaseApiV1 leases{1,Acquire,Owns,Release};
template<class T> void* Box(T value){static thread_local T box;box=value;return &box;}
void* BE_CALL InvokeFake(void*,const void* method,void* instance,void** a,void** exception) {
    *exception=nullptr;
    auto object=static_cast<Object*>(instance);
    const auto id=reinterpret_cast<uintptr_t>(method);
    if(id==1001)return &leader.entity;
    if(id==1002)return object->model_com;
    if(id==1003)return object->model_go;
    if(id==1004)return object->transform;
    if(id==1005)return Box(object->position);
    if(id==1006)return Box(object->rotation);
    if(id==ListCrowd)return a[0]==reinterpret_cast<void*>(208)?&crowdMarkers:nullptr;
    if(id==Parent)return object->parent;
    if(id==GoOf||id==GetName)return instance;
    if(id==GetActive)return Box(object->enabled);
    if(id==ComponentByType)return a[0]==reinterpret_cast<void*>(201)?object->controller:object->gameplay?object:nullptr;
    if(id==SkinBones)return &object->transforms;
    if(id==BodyMesh)return object;
    if(id==HasTree)return Box(!object->optimized);
    if(id==Avatar)return object->model_go;
    if(id==ExpandTree){
        auto* animator=static_cast<Object*>(a[0]);
        animator->optimized=false;
        animator->transform->transforms=animator->transforms;
        animator->model_go->transforms=animator->transforms;
        return nullptr;
    }
    if(id==BindPoses)return &bindMatrices;
    if(instance==&bindMatrices) {
        if(id==1+CM::ArrayLength)return Box(int(bindMatrices.size()));
        if(id==1+CM::ArrayValue)return &bindMatrices.at(*static_cast<int*>(a[0]));
    }
    if(id==LocalPose || id==WritePose || id==WorldPose || id==WriteWorld){
        auto& position=*static_cast<Vector3*>(a[0]);
        auto& rotation=*static_cast<Quaternion*>(a[1]);
        if(id==WriteWorld && object->parent) {
            const auto parent=World(object->parent);
            object->position=RotateVector(Conjugate(parent.rotation),Subtract(position,parent.position));
            object->rotation=Multiply(Conjugate(parent.rotation),rotation);
        } else if(id==WritePose || id==WriteWorld){object->position=position;object->rotation=rotation;}
        else if(id==WorldPose){const auto p=World(object);position=p.position;rotation=p.rotation;}
        else{position=object->position;rotation=object->rotation;}
        return nullptr;
    }
    switch(CM::Id(id-1)) {
        case CM::Alive:return Box(a[0]&&static_cast<Object*>(a[0])->alive);
        case CM::Transform:return object->transform;
        case CM::Children:
            if(a[0]==reinterpret_cast<void*>(201))return static_cast<void*>(&object->animators);
            if(a[0]==reinterpret_cast<void*>(202))return static_cast<void*>(&object->skinned);
            if(a[0]==reinterpret_cast<void*>(203))return static_cast<void*>(&object->meshes);
            if(a[0]==reinterpret_cast<void*>(204))return static_cast<void*>(&object->transforms);
            return nullptr;
        case CM::ArrayLength:return Box(int(static_cast<std::vector<Object*>*>(instance)->size()));
        case CM::ArrayValue:return static_cast<std::vector<Object*>*>(instance)->at(*static_cast<int*>(a[0]));
        case CM::IsChild:
            for(auto* p=object;p&&p->alive;p=p->parent)if(a[0]==p||a[0]==p->transform)return Box(true);
            return Box(false);
        case CM::Movement:return object->movement;
        case CM::Player:return &player;
        case CM::SquadLoading:return Box(false);
        case CM::SquadCount:return Box(int(squad.size()));
        case CM::SquadMember:return squad.at(*static_cast<int*>(a[0]));
        case CM::IsHuman:return Box(object->human);
        case CM::ActiveEnabled:return Box(object->enabled);
    }
    *exception=reinterpret_cast<void*>(1);return nullptr;
}
void* BE_CALL UnboxFake(void*,void* v){return v;}
uint32_t BE_CALL PinFake(void*,void* p,int){auto id=next_pin++;pins[id]=p;return id;}
void BE_CALL UnpinFake(void*,uint32_t p){pins.erase(p);}
void BE_CALL LogFake(void*,const char*, BE_LogLevel,const char*){}
void __fastcall TailFake(void*,float,void*){}
static BE_HostApiV2 host{};
static auto Config() {
    auto config=std::make_shared<CM::Config>();
    config->enabled=config->face=true;config->terrain=true;config->motion_scale=1.5f;config->cloth=EiemBody::ClothMode::Freeze;config->file="C:/dance.vmd";
    return config;
}
static bool Owned(const Rig& rig,int actor) {
    const auto lease=CM::runtime.actors[actor].lease;
    return lease&&registry.Owns(&rig.root,CM::kOwner,lease);
}
static int Dancing() {int n=0;for(auto& a:CM::runtime.actors)if(a.active)++n;return n;}
static void Ready() {EiemFake::SetAllLoadStates(LoadState::Ready);PumpCharacterMotion();}
static std::vector<CM::Part> Cast(int count) {
    std::vector<CM::Part> parts{{"C:/w/motion.vmd","C:/w/face.vmd"},{"C:/w/motion2.vmd","C:/w/face2.vmd"},
        {"C:/w/motion3.vmd",""},{"C:/w/motion4.vmd",""}};
    parts.resize(size_t(count));return parts;
}
bool gpuEnabled=true;
void ReadGpu(const void*,void* value){*static_cast<bool*>(value)=gpuEnabled;}
void WriteGpu(const void*,void* value){gpuEnabled=*static_cast<bool*>(value);}
bool __fastcall AllowBody(void*,const void*){return true;}
bool expandedBody=false;
void* __fastcall MakeBody(void* model,void*,void*,void*,bool expanded,bool,void*,void*,const void*) {
    expandedBody=expanded;return model;
}
void __fastcall RenderFake(void*,void*,void*,const void*) {}
static void CheckCrowd() {
    using P=EiemBody::CrowdPose;
    namespace Sk=Crowd::SkeletonMode;
    CHECK(Crowd::Identify("Bip001_L_UpperArm")==P::LeftArm);
    CHECK(Crowd::Identify("Bip001 R Forearm")==P::RightElbow);
    CHECK(Crowd::Identify("npc:Bip001_L_Thigh")==P::LeftLeg);
    CHECK(Crowd::Identify("Bip001_L_ThighTwist")==-1);
    Quaternion rest;
    CHECK(Crowd::BindRotation({{0,-1,0,0,1,0,0,0,0,0,1,0,0,0,0,1}},rest));
    CHECK(nearly(RotateVector(rest,{1,0,0}).y,1));
    CHECK(!Crowd::BindRotation({},rest));

    host.copy_managed_string=TextFake;
    Contract("unity.component.game_object")->method_info=reinterpret_cast<void*>(GoOf);
    Contract("unity.object.name.get")->method_info=reinterpret_cast<void*>(GetName);
    auto& api=Crowd::api;
    api.ready=true;
    api.find.resolved.method_info=reinterpret_cast<void*>(ListCrowd);
    api.parent.resolved.method_info=reinterpret_cast<void*>(Parent);
    api.getComponent.resolved.method_info=reinterpret_cast<void*>(ComponentByType);
    api.local.resolved.method_info=reinterpret_cast<void*>(LocalPose);
    api.world.resolved.method_info=reinterpret_cast<void*>(WorldPose);
    api.setLocal.resolved.method_info=reinterpret_cast<void*>(WritePose);
    api.setWorld.resolved.method_info=reinterpret_cast<void*>(WriteWorld);
    api.skinType=reinterpret_cast<void*>(202);
    api.skinBones.resolved.method_info=reinterpret_cast<void*>(SkinBones);
    api.bodyMesh.resolved.method_info=reinterpret_cast<void*>(BodyMesh);
    api.bindposes.resolved.method_info=reinterpret_cast<void*>(BindPoses);
    api.active.resolved.method_info=reinterpret_cast<void*>(GetActive);
    api.hasHierarchy.resolved.method_info=reinterpret_cast<void*>(HasTree);
    api.animatorAvatar.resolved.method_info=reinterpret_cast<void*>(Avatar);
    api.expandHierarchy.resolved.method_info=reinterpret_cast<void*>(ExpandTree);
    api.npcType=reinterpret_cast<void*>(208);
    api.entityType=reinterpret_cast<void*>(205);
    api.rendererType=reinterpret_cast<void*>(203);
    api.transformType=reinterpret_cast<void*>(204);
    Sk::readStatic=&ReadGpu;Sk::writeStatic=&WriteGpu;Sk::gpuFlag=&gpuEnabled;
    Sk::originalOptimize=AllowBody;
    Sk::originalBuild=MakeBody;
    Sk::originalRender=RenderFake;
    CHECK(Sk::AllowOptimization(nullptr,nullptr));
    CHECK(Sk::BuildAnimator(&leader,nullptr,nullptr,nullptr,false,false,nullptr,nullptr,nullptr)==&leader && !expandedBody);

    // NPC with an empty HumanBodyBones table, a six-point GPU pedestrian,
    // a duplicate, our leader, and a model outside the radius.
    Object npc,mesh,pedestrian,visual,distant,controller,body[P::Count];
    npc.transform=&npc;npc.position={5,0,0};npc.controller=&controller;controller.transform=&npc;controller.human=false;
    mesh.transform=&mesh;mesh.parent=&npc;npc.meshes={&mesh};
    for(int i=0;i<P::Count;++i) {
        body[i].name="Bip001_"+std::string(Crowd::kNames[i].name);
        body[i].transform=&body[i];
        body[i].parent=i?&body[0]:&npc;
        npc.transforms.push_back(&body[i]);
    }
    // The palette is Z-up. In the pelvis frame +X runs up the spine and
    // -Y runs from the left thigh to the right. The renderer has no tilt.
    npc.skinned={&mesh};
    // An existing optimized avatar only exposes the rig when requested.
    controller.optimized=true;controller.model_go=&mesh;controller.transforms=npc.transforms;
    npc.transforms.clear();
    body[P::Hips].position={0,1,0};
    body[P::Hips].rotation=FromEuler(0,0,90);
    body[P::Spine].position={.2f,0,0};
    body[P::Neck].parent=&body[P::Spine];body[P::Neck].position={.4f,0,0};
    body[P::Head].parent=&body[P::Neck];body[P::Head].position={.2f,0,0};
    body[P::LeftLeg].position={0,.1f,0};body[P::RightLeg].position={0,-.1f,0};
    body[P::LeftArm].position={.5f,.2f,0};body[P::RightArm].position={.5f,-.2f,0};
    body[P::LeftAnkle].parent=&body[P::LeftLeg];body[P::LeftAnkle].position={-.9f,0,0};
    bindMatrices.assign(P::Count,Crowd::BindMatrix{{0,-1,0,0,0,0,-1,0,1,0,0,0,0,0,0,1}});
    pedestrian.transform=&pedestrian;pedestrian.position={7,0,0};pedestrian.gameplay=true;
    visual.transform=&visual;visual.parent=&pedestrian;pedestrian.meshes={&visual};
    Object sockets[6];
    int n=0;
    for(int i:{P::Hips,P::Head,P::Chest,P::Neck,P::LeftAnkle,P::RightAnkle}) {
        auto& node=sockets[n++];node.name=body[i].name;node.transform=&node;node.parent=&visual;
        pedestrian.transforms.push_back(&node);
    }
    distant.transform=&distant;distant.position={500,0,0};distant.meshes={&distant};
    crowdMarkers={&leader.animator,&pedestrian,&npc,&npc,&distant};
    auto& pose=EiemFake::crowd_pose;
    for(auto& joint:pose.joints)joint.valid=true;
    pose.lift=.1f;
    pose.joints[P::LeftArm]={0,0,.70710678f,.70710678f,true};
    auto config=Config();config->allow_movement=true;config->squad_follow=true;config->scene_cast=true;
    std::atomic_store(&CM::config,std::shared_ptr<const CM::Config>(config));
    PumpCharacterMotion();Crowd::Frame();
    CHECK(Sk::prepared.load() && !Sk::active.load() && !Sk::AllowOptimization(nullptr,nullptr));
    CHECK(gpuEnabled && Crowd::session.targets.empty() && controller.optimized);
    CHECK(Sk::BuildAnimator(&npc,nullptr,nullptr,nullptr,false,false,nullptr,nullptr,nullptr)==&npc && expandedBody);
    RequestCharacterDirectorLoad(Cast(1));PumpCharacterMotion();Ready();
    CHECK(Dancing()==3 && EiemFake::options.allow_movement && !EiemFake::anchor_valid);
    CHECK(!EiemFake::actor_anchor_valid[0] && !EiemFake::actor_anchor_valid[1]);
    const auto loads=EiemFake::actors[0].loads;
    auto& targets=Crowd::session.targets;
    for(int i=0;i<16 && targets.size()<2;++i){Crowd::AfterRender();Crowd::Frame();}
    CHECK(!gpuEnabled && !Sk::AllowOptimization(nullptr,nullptr));
    CHECK(!controller.optimized && Sk::reopened==1 && Sk::expanded.load()==1);
    CHECK(targets.size()==2 && targets[0]->full && !targets[1]->full);
    CHECK(nearly(World(&body[0]).position.y,1.18f) && nearly(body[P::LeftArm].rotation.z,.70710678f));
    CHECK(nearly(World(&body[P::Head]).position.y-World(&body[P::LeftAnkle]).position.y,1.7f));
    CHECK(nearly(World(&body[P::Head]).position.z,0));
    CHECK(nearly(pedestrian.position.y,0) && visual.position.y>.1f && nearly(sockets[1].rotation.w,1));
    CHECK(nearly(npc.position.x,5) && nearly(distant.position.y,0));
    Crowd::AfterRender();
    CHECK(nearly(body[P::LeftArm].rotation.w,1) && nearly(body[0].position.y,1) && nearly(visual.position.y,0));

    // The moving NPC's new origin is authoritative, even while paused.
    npc.position.x=8;
    npc.rotation=FromEuler(0,90,25);
    visual.position.x=2;
    Crowd::Frame();
    CHECK(nearly(World(&body[0]).position.x,8) && nearly(World(&visual).position.x,9));
    CHECK(nearly(World(&body[P::Head]).position.y-World(&body[P::LeftAnkle]).position.y,1.7f));
    CHECK(nearly(World(&body[P::LeftLeg]).position.z-World(&body[P::RightLeg]).position.z,.2f));
    Crowd::AfterRender();
    CHECK(nearly(World(&visual).position.x,9) && nearly(visual.position.y,0));
    CHECK(nearly(body[P::Hips].position.y,1) && nearly(body[P::Hips].rotation.z,.70710678f));
    // If a pooled branch is reassigned, never put its old pose on its new owner.
    visual.parent=&distant;visual.position={10,2,0};
    Crowd::Frame();Crowd::AfterRender();
    CHECK(nearly(visual.position.y,2));
    Crowd::Frame();
    CHECK(targets.size()==1);
    // Disable during a drawn frame. The primary dance, teammates and clock survive.
    auto off=std::make_shared<CM::Config>(*config);off->scene_cast=false;
    std::atomic_store(&CM::config,std::shared_ptr<const CM::Config>(off));
    PumpCharacterMotion();Crowd::Frame();
    CHECK(gpuEnabled && targets.empty() && Sk::AllowOptimization(nullptr,nullptr));
    CHECK(nearly(body[P::LeftArm].rotation.w,1) && Dancing()==3 && EiemFake::actors[0].loads==loads);
    CM::requests.store(16);PumpCharacterMotion();CHECK(pins.empty());

    // A nearer impostor cannot displace an articulated NPC. Resolve an
    // unlabelled NPC model from the gameplay entity instead of a mesh name.
    {
        Crowd::Scan scan;
        Crowd::Targets picks;
        visual.parent=&pedestrian;
        Object marker,entity,component;
        marker.transform=&marker;marker.model_com=&entity;entity.model_go=&component;component.transform=&npc;
        api.entity.resolved.method_info=reinterpret_cast<void*>(1002);
        api.npc.resolved.method_info=reinterpret_cast<void*>(1003);
        api.model.resolved.method_info=reinterpret_cast<void*>(1004);
        scan.source=Crowd::Source::Entity;
        scan.Collect(&marker,{},config->scene_cast_radius);
        CHECK(scan.candidates.size()==1 && scan.candidates.front().root==&npc);
        scan.TryBind({&pedestrian,nullptr,1},picks,1,0);
        CHECK(picks.size()==1 && !picks[0]->full);
        scan.TryBind(scan.candidates.front(),picks,1,0);
        scan.TryBind({&pedestrian,nullptr,1},picks,1,2);
        CHECK(picks.size()==1 && picks[0]->root==&npc && picks[0]->full);
        picks.clear();
        // A placeholder with no controller may acquire one on its own root
        // or receive an animated child after the first scan.
        npc.controller=nullptr;npc.transforms.clear();mesh.transforms.clear();
        scan.TryBind({&npc,nullptr,1},picks,1,0);
        CHECK(picks.size()==1 && !picks[0]->full);
        npc.controller=&controller;npc.transforms=mesh.transforms=controller.transforms;
        scan.TryBind({&npc,&controller,1},picks,1,.25);
        CHECK(picks.size()==1 && picks[0]->full);
        picks.clear();
        Object shell;shell.transform=&shell;shell.meshes={&mesh};npc.parent=&shell;
        scan.TryBind({&shell,nullptr,1},picks,1,0);
        CHECK(picks.size()==1 && !picks[0]->full);
        scan.TryBind({&npc,&controller,1},picks,1,.25);
        CHECK(picks.size()==1 && picks[0]->root==&npc && picks[0]->full);
        picks.clear();npc.parent=nullptr;
        // The default radius includes its boundary. The 33rd in-range NPC
        // cannot displace a closer one or occupy a squad slot.
        scan.Clear();
        Object bystanders[34];
        for(int i=0;i<34;++i) {
            auto& person=bystanders[i];
            person.transform=&person;person.meshes={&person};
            person.position={float(28+i),0,0};
            scan.Collect(&person,{},config->scene_cast_radius);
        }
        CHECK(scan.candidates.size()==33 && nearly(scan.candidates.back().distance,60));
        for(const auto& item:scan.candidates)scan.TryBind(item,picks,config->scene_cast_limit,0);
        CHECK(picks.size()==32 && picks.back()->root==&bystanders[31]);
        picks.clear();scan.Clear();
    }
    CHECK(pins.empty());

    // Moving mode also overrides fixed formation for a genuine two-part work.
    RequestCharacterDirectorLoad(Cast(2));PumpCharacterMotion();Ready();
    CHECK(Dancing()==2 && !EiemFake::anchor_valid && EiemFake::actors[1].motion=="C:/w/motion2.vmd");
    CM::requests.store(16);PumpCharacterMotion();CHECK(pins.empty());
    crowdMarkers.clear();bindMatrices.clear();
    Crowd::Reset();
}

int main() {
    host.abi_version=BETTER_ENDFIELD_NEXT_MODULE_ABI_V2;host.runtime_invoke=InvokeFake;host.object_unbox=UnboxFake;host.gchandle_new=PinFake;host.gchandle_free=UnpinFake;
    host.log=LogFake;g_host=&host;
    for(size_t i=0;i<std::size(CM::methods);++i)CM::methods[i].value.method_info=reinterpret_cast<void*>(i+1);
    Contract("player_controller.get_main_character")->method_info=reinterpret_cast<void*>(1001);
    Contract("entity.get_model_com")->method_info=reinterpret_cast<void*>(1002);
    Contract("base_model_component.get_model_go")->method_info=reinterpret_cast<void*>(1003);
    Contract("unity.game_object.transform")->method_info=reinterpret_cast<void*>(1004);
    Contract("unity.transform.position.get")->method_info=reinterpret_cast<void*>(1005);
    Contract("unity.transform.rotation.get")->method_info=reinterpret_cast<void*>(1006);
    leader.Setup(3);member1.Setup(10);member2.Setup(20);
    leader.model.skinned={&leader_skin_a,&leader_skin_b};leader.model.meshes={&leader_mesh};
    member1.model.skinned={&member1_skin};member2.model.skinned={&member2_skin};
    player.manager=&manager;squad={&member1.entity,&leader.entity,&member2.entity};
    auto& r=CM::runtime;r.resolved=true;r.leases=&leases;r.applied=Config();std::atomic_store(&CM::config,r.applied);
    r.squad_manager_offset=int(offsetof(PlayerFake,manager));
    r.animator_class.type_object=reinterpret_cast<void*>(201);r.thread_id=GetCurrentThreadId();

    // Another writer owns the rig: nothing is loaded, nothing stays pinned.
    auto foreign=registry.Acquire(&leader.root,"actions");
    CM::requests.store(1);PumpCharacterMotion();
    CHECK(EiemFake::initialize_calls==1);CHECK(EiemFake::actors[0].loads==0);CHECK(!r.Loading()&&!r.Playing());CHECK(pins.empty());
    CHECK(registry.Owns(&leader.root,"actions",foreign));CHECK(registry.Release(&leader.root,"actions",foreign));

    // Standalone play: target, options and file reach EIEM; Start waits for the load.
    CM::requests.store(1);PumpCharacterMotion();
    auto& a0=EiemFake::actors[0];
    CHECK(a0.loads==1);CHECK(a0.motion=="C:/dance.vmd");CHECK(a0.face.empty());
    CHECK(a0.entity==&leader.entity&&a0.animator==&leader.animator&&a0.movement==&leader.movement);
    CHECK(EiemFake::options.face&&EiemFake::options.terrain&&nearly(EiemFake::options.motion_scale,1.5));
    CHECK(EiemFake::options.cloth==EiemBody::ClothMode::Freeze);
    CHECK(!EiemFake::anchor_valid);
    CHECK(r.Loading()&&!r.Playing()&&Owned(leader,0));CHECK(a0.starts==0);
    PumpCharacterMotion();CHECK(a0.starts==0);
    Ready();
    CHECK(Dancing()==1&&!r.Loading());CHECK(a0.starts==1);CHECK(EiemFake::clock_playing);CHECK(EiemFake::clock_seconds>=0);
    // Pause toggles the published clock only in standalone mode.
    CM::requests.store(2);PumpCharacterMotion();CHECK(!EiemFake::clock_playing);
    CM::requests.store(2);PumpCharacterMotion();CHECK(EiemFake::clock_playing);

    // Publishing from the Host worker must neither read the mutable runtime
    // nor replace the current session for an equal actor configuration.
    g_original_tail_late_tick=TailFake;
    const std::string settings="enabled=true\nvmd_body_enabled=true\nvmd_face_enabled=true\n"
        "vmd_terrain_enabled=true\nvmd_motion_scale=1.5\nvmd_cloth_mode=freeze\nvmd_motion_file=C:/dance.vmd\n";
    const auto prior_lease=r.actors[0].lease;
    std::thread save([&]{
        ConfigurationChanged(settings.c_str());
        ConfigurationChanged((settings+"diagnostics=true\nvmd_outline=true\nvmd_outline_width=12\n").c_str());
    });
    save.join();PumpCharacterMotion();
    CHECK(Dancing()==1 && a0.starts==1 && r.actors[0].lease==prior_lease);
    CHECK(std::atomic_load(&CM::config)==r.applied);
    // A switched model stops EIEM and releases lease and pins; no rebind.
    const int stops=a0.stops;
    Object new_model;leader.component.model_go=&new_model;PumpCharacterMotion();
    CHECK(!r.Playing());CHECK(a0.stops==stops+1);CHECK(pins.empty());
    leader.component.model_go=&leader.model;

    // Play key toggles; stop key stops.
    CM::requests.store(1);PumpCharacterMotion();Ready();CHECK(Dancing()==1);
    CM::requests.store(1);PumpCharacterMotion();CHECK(!r.Playing());CHECK(pins.empty());
    CM::requests.store(1);PumpCharacterMotion();Ready();CHECK(Dancing()==1);
    CM::requests.store(4);PumpCharacterMotion();CHECK(!r.Playing());CHECK(pins.empty());

    // A real standalone source change still cancels an in-flight motion.
    CM::requests.store(1);PumpCharacterMotion();CHECK(r.Loading());
    ConfigurationChanged((settings+"vmd_motion_file=C:/other.vmd\n").c_str());
    Ready();CHECK(!r.Playing()&&!r.Loading()&&pins.empty());
    ConfigurationChanged(settings.c_str());

    // Load failure releases everything.
    CM::requests.store(1);PumpCharacterMotion();EiemFake::SetAllLoadStates(LoadState::Failed);PumpCharacterMotion();
    CHECK(!r.Playing()&&!r.Loading());CHECK(pins.empty());

    // Several Animators: the only active humanoid one is the body; ambiguity refuses.
    Object prop,sub_rig,inactive_body;prop.human=false;prop.transform=&leader.root;
    leader.model.animators={&prop,&leader.animator};
    CM::requests.store(1);PumpCharacterMotion();
    CHECK(a0.animator==&leader.animator);CHECK(r.Loading()&&Owned(leader,0));
    CM::requests.store(4);PumpCharacterMotion();CHECK(!r.Playing()&&!r.Loading());CHECK(pins.empty());
    inactive_body.enabled=false;inactive_body.transform=&leader.root;
    leader.model.animators={&inactive_body,&leader.animator};
    CM::requests.store(1);PumpCharacterMotion();CHECK(a0.animator==&leader.animator);
    CM::requests.store(4);PumpCharacterMotion();CHECK(pins.empty());
    const int before_loads=a0.loads;
    sub_rig.transform=&leader.root;leader.model.animators={&sub_rig,&leader.animator};
    CM::requests.store(1);PumpCharacterMotion();
    CHECK(a0.loads==before_loads);CHECK(!r.Loading()&&!r.Playing());CHECK(pins.empty());
    leader.model.animators={};
    CM::requests.store(1);PumpCharacterMotion();CHECK(a0.loads==before_loads);CHECK(pins.empty());
    leader.model.animators={&leader.animator};

    // Candidates after the former 16-entry cutoff may be the only body
    // Animator, or may make an apparently safe choice ambiguous.
    leader.model.animators.assign(17,&prop);leader.model.animators.push_back(&leader.animator);
    CM::requests.store(1);PumpCharacterMotion();CHECK(r.Loading() && a0.animator==&leader.animator);
    CM::requests.store(4);PumpCharacterMotion();CHECK(pins.empty());
    leader.model.animators[0]=&sub_rig;
    CM::requests.store(1);PumpCharacterMotion();CHECK(!r.Loading() && pins.empty());
    leader.model.animators={&leader.animator};

    // Director, one dancer: phases, duration, and the director's clock.
    RequestCharacterDirectorLoad({{"C:/w/motion.vmd","C:/w/face.vmd"}});
    CHECK(CM::director_phase.load()==CM::DirectorLoading);
    PumpCharacterMotion();CHECK(a0.motion=="C:/w/motion.vmd"&&a0.face=="C:/w/face.vmd");
    CHECK(CM::director_phase.load()==CM::DirectorLoading);
    EiemFake::clock_seconds=-1;Ready();
    CHECK(CM::director_phase.load()==CM::DirectorBound);CHECK(nearly(CM::director_duration.load(),12.5));
    CHECK(CM::director_dancers.load()==1);
    CHECK(nearly(EiemFake::clock_seconds,MmdDirectorSeconds()));CHECK(EiemFake::clock_playing==MmdDirectorPlaying());
    const int directed_starts=a0.starts;
    ConfigurationChanged((settings+"vmd_motion_file=C:/standalone.vmd\nvmd_motion_loop=true\n").c_str());
    PumpCharacterMotion();CHECK(Dancing()==1 && a0.starts==directed_starts);
    ConfigurationChanged(settings.c_str());PumpCharacterMotion();
    // The director's VMD camera follows EIEM's stage anchor and the dancer's size.
    {
        Mmd::g.state=Mmd::State::Playing;Mmd::g.body_ok=true;Mmd::g.sources.camera_from_motion=true;
        EiemFake::camera_ok=true;
        auto& ref=EiemFake::camera;
        ref.position[0]=1;ref.position[1]=2;ref.position[2]=3;ref.motion_scale=0.08f;ref.natural_height=1.5f;ref.offset[1]=0.2f;
        g_vmd_camera_scale=0.07f;
        Vector3 anchor{},offset{};Quaternion rotation{};float scale=0.07f;
        CHECK(MmdCameraReference(anchor,rotation,scale,offset));
        CHECK(nearly(anchor.x,1)&&nearly(anchor.z,3)&&nearly(offset.y,0.2)&&nearly(scale,0.08));
        Mmd::g.sources.camera_from_motion=false;
        CHECK(MmdCameraReference(anchor,rotation,scale,offset));CHECK(nearly(scale,0.07*1.5/1.245));
        g_vmd_camera_scale=0.14f;
        CHECK(MmdCameraReference(anchor,rotation,scale,offset));CHECK(nearly(scale,2*0.07*1.5/1.245));
        ref.motion_scale=0;Mmd::g.sources.camera_from_motion=true;
        CHECK(MmdCameraReference(anchor,rotation,scale,offset));
        CHECK(nearly(scale,2*0.07*1.5/1.245) && nearly(offset.y,0.2)); // in-place motion
        Mmd::g.sources.camera_from_motion=false;
        CHECK(MmdCameraReference(anchor,rotation,scale,offset) && scale>0);
        ref.motion_scale=std::numeric_limits<float>::quiet_NaN();
        CHECK(!MmdCameraReference(anchor,rotation,scale,offset));
        EiemFake::camera_ok=false;Mmd::g.state=Mmd::State::Idle;
        CHECK(!MmdCameraReference(anchor,rotation,scale,offset));
        Mmd::g.body_ok=false;g_vmd_camera_scale=0.07f;
    }
    CM::requests.store(16);PumpCharacterMotion();CHECK(!r.Playing());CHECK(CM::director_phase.load()==CM::DirectorIdle);CHECK(pins.empty());

    // Squad: parts go to the other members in slot order; one shared stage origin.
    EiemFake::actors[1].duration=20;
    RequestCharacterDirectorLoad(Cast(3));PumpCharacterMotion();
    CHECK(r.Loading());CHECK(EiemFake::anchor_valid);CHECK(nearly(EiemFake::anchor_position[0],3));
    CHECK(EiemFake::actors[1].entity==&member1.entity&&EiemFake::actors[1].motion=="C:/w/motion2.vmd"&&EiemFake::actors[1].face=="C:/w/face2.vmd");
    CHECK(EiemFake::actors[2].entity==&member2.entity&&EiemFake::actors[2].motion=="C:/w/motion3.vmd");
    CHECK(Owned(leader,0)&&Owned(member1,1)&&Owned(member2,2));
    // Start waits for every dancer.
    EiemFake::actors[0].load_state=LoadState::Ready;PumpCharacterMotion();CHECK(Dancing()==0);
    Ready();CHECK(Dancing()==3);CHECK(CM::director_dancers.load()==3);CHECK(nearly(CM::director_duration.load(),20));
    // A member leaving the field stops only that member.
    member1.model.alive=false;PumpCharacterMotion();
    CHECK(Dancing()==2);CHECK(!r.actors[1].Bound());CHECK(r.actors[2].active&&r.actors[0].active);member1.model.alive=true;
    // The leader switching stops everyone and clears the shared origin.
    leader.component.model_go=&new_model;PumpCharacterMotion();
    CHECK(Dancing()==0);CHECK(pins.empty());CHECK(!EiemFake::anchor_valid);CHECK(CM::director_phase.load()==CM::DirectorFailed);
    leader.component.model_go=&leader.model;

    // More parts than members in the field: the rest is skipped.
    RequestCharacterDirectorLoad(Cast(4));PumpCharacterMotion();Ready();CHECK(Dancing()==3);
    CM::requests.store(16);PumpCharacterMotion();
    // A member's rig owned by another writer: the next member takes that part.
    auto member_lease=registry.Acquire(&member1.root,"actions");
    RequestCharacterDirectorLoad(Cast(2));PumpCharacterMotion();
    CHECK(r.actors[1].entity==&member2.entity);Ready();CHECK(Dancing()==2);
    CHECK(registry.Owns(&member1.root,"actions",member_lease));CHECK(registry.Release(&member1.root,"actions",member_lease));
    CM::requests.store(16);PumpCharacterMotion();CHECK(pins.empty());
    // A member's file failing leaves the others dancing; the leader's failing fails the load.
    RequestCharacterDirectorLoad(Cast(3));PumpCharacterMotion();
    EiemFake::actors[2].load_state=LoadState::Failed;Ready();CHECK(Dancing()==2);CHECK(!r.actors[2].Bound());
    CM::requests.store(16);PumpCharacterMotion();
    RequestCharacterDirectorLoad(Cast(3));PumpCharacterMotion();
    EiemFake::actors[0].load_state=LoadState::Failed;PumpCharacterMotion();
    CHECK(Dancing()==0);CHECK(pins.empty());CHECK(CM::director_phase.load()==CM::DirectorFailed);
    // A slow secondary file cannot prevent a ready leader from starting.
    RequestCharacterDirectorLoad(Cast(3));PumpCharacterMotion();
    EiemFake::actors[0].load_state=LoadState::Ready;
    EiemFake::actors[2].load_state=LoadState::Ready;
    CompleteCharacterDirectorLoad();CHECK(Dancing()==2 && !r.actors[1].Bound());
    EiemFake::actors[1].load_state=LoadState::Ready;PumpCharacterMotion();CHECK(Dancing()==2);
    CM::requests.store(16);PumpCharacterMotion();CHECK(pins.empty());

    EiemFake::actors[1].face_fallback=true;
    RequestCharacterDirectorLoad(Cast(2));PumpCharacterMotion();Ready();
    CHECK(Dancing()==2 && CM::director_face_fallback.load());
    EiemFake::actors[1].face_fallback=false;
    CM::requests.store(16);PumpCharacterMotion();CHECK(pins.empty());

    // A long part which could not start must not extend the live clock.
    EiemFake::actors[1].can_start=false;
    RequestCharacterDirectorLoad(Cast(3));PumpCharacterMotion();Ready();
    CHECK(Dancing()==2 && !r.actors[1].Bound() && nearly(CM::director_duration.load(),12.5));
    EiemFake::actors[1].can_start=true;
    CM::requests.store(16);PumpCharacterMotion();CHECK(pins.empty());

    // Squad contracts missing: only the controlled character dances.
    CM::methods[CM::SquadMember].value.method_info=nullptr;
    RequestCharacterDirectorLoad(Cast(3));PumpCharacterMotion();Ready();CHECK(Dancing()==1);CHECK(!EiemFake::anchor_valid);
    CM::requests.store(16);PumpCharacterMotion();
    CM::methods[CM::SquadMember].value.method_info=reinterpret_cast<void*>(size_t(CM::SquadMember)+1);
    // Face disabled: no face VMD is passed on.
    {auto config=Config();config->face=false;r.applied=config;std::atomic_store(&CM::config,r.applied);}
    RequestCharacterDirectorLoad(Cast(2));PumpCharacterMotion();
    CHECK(EiemFake::actors[0].face.empty()&&EiemFake::actors[1].face.empty());
    CM::requests.store(16);PumpCharacterMotion();

    // Squad follow: one motion for everyone, each dancer keeps its own origin.
    {auto config=Config();config->squad_follow=true;r.applied=config;std::atomic_store(&CM::config,r.applied);}
    RequestCharacterDirectorLoad(Cast(1));PumpCharacterMotion();
    CHECK(r.Loading()&&Dancing()==0);
    CHECK(EiemFake::actors[1].entity==&member1.entity&&EiemFake::actors[1].motion=="C:/w/motion.vmd");
    CHECK(EiemFake::actors[2].entity==&member2.entity&&EiemFake::actors[2].motion=="C:/w/motion.vmd");
    CHECK(EiemFake::actor_anchor_valid[0]&&nearly(EiemFake::actor_anchor_position[0][0],3));
    CHECK(EiemFake::actor_anchor_valid[1]&&nearly(EiemFake::actor_anchor_position[1][0],10));
    CHECK(EiemFake::actor_anchor_valid[2]&&nearly(EiemFake::actor_anchor_position[2][0],20));
    CHECK(!EiemFake::anchor_valid);
    Ready();CHECK(Dancing()==3);
    CM::requests.store(16);PumpCharacterMotion();CHECK(pins.empty());
    // A multi-part work keeps its authored formation with squad follow on.
    RequestCharacterDirectorLoad(Cast(2));PumpCharacterMotion();CHECK(EiemFake::anchor_valid);
    Ready();CHECK(Dancing()==2);
    CM::requests.store(16);PumpCharacterMotion();CHECK(pins.empty());

    CheckCrowd();

    // Per-actor anchor alone re-spots a real multi-dancer work but copies no part.
    {auto config=Config();config->per_actor_anchor=true;r.applied=config;std::atomic_store(&CM::config,r.applied);}
    RequestCharacterDirectorLoad(Cast(2));PumpCharacterMotion();
    CHECK(Dancing()==0&&!EiemFake::anchor_valid);
    CHECK(EiemFake::actors[1].motion=="C:/w/motion2.vmd");
    CHECK(EiemFake::actor_anchor_valid[0]&&nearly(EiemFake::actor_anchor_position[0][0],3));
    CHECK(EiemFake::actor_anchor_valid[1]&&nearly(EiemFake::actor_anchor_position[1][0],10));
    Ready();CHECK(Dancing()==2);
    CM::requests.store(16);PumpCharacterMotion();CHECK(pins.empty());

    // A missing member origin is local. The leader must still be trustworthy.
    member1.root.position.x=std::numeric_limits<float>::quiet_NaN();
    RequestCharacterDirectorLoad(Cast(3));PumpCharacterMotion();Ready();
    CHECK(Dancing()==2 && Owned(leader,0) && !Owned(member1,1) && Owned(member2,2));
    CM::requests.store(16);PumpCharacterMotion();CHECK(pins.empty());member1.root.position.x=10;
    leader.root.position.x=std::numeric_limits<float>::quiet_NaN();
    RequestCharacterDirectorLoad(Cast(3));PumpCharacterMotion();Ready();
    CHECK(!r.Playing() && CM::director_phase.load()==CM::DirectorFailed && pins.empty());
    leader.root.position.x=3;

    // Configuration invalidation dominates a running session.
    r.applied=Config();std::atomic_store(&CM::config,r.applied);
    CM::requests.store(1);PumpCharacterMotion();Ready();CHECK(Dancing()==1);
    std::atomic_store(&CM::config,std::make_shared<const CM::Config>());PumpCharacterMotion();CHECK(!r.Playing());CHECK(pins.empty());
    // Disabled: a director load is refused immediately.
    RequestCharacterDirectorLoad({{"C:/w/motion.vmd",""}});PumpCharacterMotion();CHECK(CM::director_phase.load()==CM::DirectorFailed);
    r.applied=Config();std::atomic_store(&CM::config,r.applied);

    // Two Animators under the model: refuse rather than animate a sub-rig.
    leader.model.animators.push_back(&leader.animator);
    CM::requests.store(1);PumpCharacterMotion();CHECK(!r.Loading());CHECK(pins.empty());leader.model.animators.pop_back();

    // Losing ownership stops without touching the next writer.
    CM::requests.store(1);PumpCharacterMotion();Ready();CHECK(Dancing()==1);
    CHECK(registry.Release(&leader.root,CM::kOwner,r.actors[0].lease));
    auto next_writer=registry.Acquire(&leader.root,"next writer");CHECK(next_writer);
    PumpCharacterMotion();CHECK(!r.Playing());CHECK(pins.empty());CHECK(registry.Owns(&leader.root,"next writer",next_writer));
    CHECK(registry.Release(&leader.root,"next writer",next_writer));

    // A foreign thread never drives EIEM.
    CM::requests.store(1);
    const int loads=EiemFake::actors[0].loads;
    std::thread foreign_thread([]{PumpCharacterMotion(false);});foreign_thread.join();
    CHECK(EiemFake::actors[0].loads==loads);CHECK(CM::requests.load()==1);CM::requests.store(0);

    // EIEM unavailable on this client: play fails cleanly.
    EiemFake::available=false;CM::requests.store(1);PumpCharacterMotion();CHECK(!r.Loading());CHECK(pins.empty());EiemFake::available=true;

    // Opt-in flags are parsed by production CameraConfiguration.
    auto c=ParseConfiguration("enabled=true\nvmd_body_enabled=true\nvmd_terrain_enabled=true\nvmd_motion_scale=9\nvmd_motion_file=C:/dance.vmd\nvmd_motion_hotkey=F11\nhotkey_layout=2\n");
    CHECK(c.vmd_body_enabled&&c.vmd_terrain_enabled&&!c.vmd_face_enabled);CHECK(nearly(c.vmd_motion_scale,5));CHECK(c.vmd_motion_key==VK_F1+10);CHECK(c.vmd_motion_file=="C:/dance.vmd");
    CHECK(nearly(ParseConfiguration("vmd_motion_scale=0\n").vmd_motion_scale,0));
    CHECK(nearly(ParseConfiguration("").vmd_motion_scale,1));
    auto scene=ParseConfiguration("vmd_allow_movement=true\nvmd_scene_cast=true\nvmd_scene_cast_limit=12\nvmd_scene_cast_radius=24.5\n");
    CHECK(scene.vmd_allow_movement && scene.vmd_scene_cast && scene.vmd_scene_cast_limit==12 && nearly(scene.vmd_scene_cast_radius,24.5));
    const auto defaults=ParseConfiguration("");
    CHECK(!defaults.vmd_allow_movement && !defaults.vmd_scene_cast);
    CHECK(defaults.vmd_scene_cast_limit==32 && nearly(defaults.vmd_scene_cast_radius,60));
    const auto invalid=ParseConfiguration("vmd_scene_cast_limit=bad\nvmd_scene_cast_radius=bad\n");
    CHECK(invalid.vmd_scene_cast_limit==32 && nearly(invalid.vmd_scene_cast_radius,60));
    // Squad follow and the per-actor origin are separate opt-ins.
    CHECK(!ParseConfiguration("").vmd_squad_follow&&!ParseConfiguration("").vmd_per_actor_anchor);
    auto follow=ParseConfiguration("vmd_squad_follow=true\nvmd_per_actor_anchor=true\n");
    CHECK(follow.vmd_squad_follow&&follow.vmd_per_actor_anchor);
    // Cloth mode: EIEM's playback service by default; unknown values keep it.
    CHECK(ParseConfiguration("").vmd_cloth_mode==1);
    CHECK(ParseConfiguration("vmd_cloth_mode=game\n").vmd_cloth_mode==0);
    CHECK(ParseConfiguration("vmd_cloth_mode=Freeze\n").vmd_cloth_mode==2);
    CHECK(ParseConfiguration("vmd_cloth_mode=stable\n").vmd_cloth_mode==1);
    CHECK(ParseConfiguration("vmd_cloth_mode=whatever\n").vmd_cloth_mode==1);
    auto legacy = ParseConfiguration("vmd_motion_hotkey=F11\nkeyframe_clear_hotkey=NUMPAD4\n"
        "roll_left_hotkey=NONE\nroll_right_hotkey=CTRL+K\nfov_wide_hotkey=CTRL+NUMPAD1\n"
        "keyframe_add_hotkey=SUBTRACT\nmmd_play_hotkey=NUMPAD3\n");
    CHECK(legacy.vmd_motion_key==VK_F1+10 && legacy.keyframe_clear_key==0);
    CHECK(legacy.roll_left_key==0 && legacy.roll_right_key==ParseVirtualKey("CTRL+K",0));
    CHECK(legacy.fov_wide_key==ParseVirtualKey("CTRL+NUMPAD1",0));
    CHECK(legacy.keyframe_add_key==VK_NUMPAD0 && legacy.mmd_play_key==VK_NUMPAD3);
    CHECK(ParseConfiguration("hotkey_layout=2\nkeyframe_clear_hotkey=NUMPAD4\n").keyframe_clear_key==VK_NUMPAD4);
    CHECK(ParseConfiguration("").mmd_play_key==kVkNumpadEnter);
    CHECK(ParseConfiguration("mmd_play_hotkey=NUMPAD_ENTER\nhotkey_layout=2\n").mmd_play_key==kVkNumpadEnter);
    // Shutdown from Host's thread: no Unity calls, EIEM workers stopped.
    StopCharacterMotion();CHECK(EiemFake::shutdowns==1);
    g_host=nullptr;
    std::cout<<"PASS production character adapter/lifecycle/squad: "<<checks<<" checks\n";
}
