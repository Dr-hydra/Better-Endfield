#include "module.cpp"
#include "../../shared/motion/pose_lease_registry.h"
#include <sstream>
#include <cstdlib>
using namespace BetterEndfieldNext::Actions;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
namespace {
struct Stub {bool alive=true;void* animator=nullptr;void* root=nullptr;BonePose pose;};
int calls=0,writes=0,frees=0,frame_id=1;
Stub bones[20];
BetterEndfieldNext::Motion::PoseLeaseRegistry registry;
uint64_t BE_CALL Acquire(const void* root,const char* owner){return registry.Acquire(root,owner);}
int BE_CALL Owns(const void* root,const char* owner,uint64_t id){return registry.Owns(root,owner,id);}
int BE_CALL ReleaseLease(const void* root,const char* owner,uint64_t id){return registry.Release(root,owner,id);}
const BE_PoseLeaseApiV1 api{1,Acquire,Owns,ReleaseLease};
uint32_t BE_CALL PinFake(void*,void*,int){static uint32_t next=10;return ++next;}
void* BE_CALL ManagedString(void*,const char* text){return const_cast<char*>(text);}
void* BE_CALL FieldFake(void*,const void*,void* instance){return instance;}
std::string SyntheticBank(){
    std::ostringstream stream;
    auto put=[&](const auto& value) {stream.write(reinterpret_cast<const char*>(&value),sizeof(value));};
    stream.write("BEPOSE12",8);put(1u);put(20u);put(2u);put(60.f);put(1u);put(0.f);put(.1f);
    for(unsigned i=0;i<20;++i){
        const auto name=std::to_string(i);
        put(static_cast<uint32_t>(name.size()));put(1u);stream<<name;
    }
    BonePose pose;pose.position={2,0,0};
    for(int i=0;i<2*2*20;++i)put(pose);
    return stream.str();
}
void* BE_CALL InvokeFake(void*,const void* method,void* instance,void** args,void** exc){
    ++calls;*exc=nullptr;auto id=static_cast<MethodId>(reinterpret_cast<uintptr_t>(method)-1);
    switch(id){
        case UnityAlive:return &static_cast<Stub*>(args[0])->alive;
        case GetAnimator:return static_cast<Stub*>(instance)->animator;
        case PoseComponentTransform:return static_cast<Stub*>(instance)->root;
        case PoseFind:{
            const auto index=std::stoul(static_cast<const char*>(args[0]));
            CHECK(index<std::size(bones));bones[index].root=instance;return &bones[index];
        }
        case PoseFrameCount:return &frame_id;
        case CurrentState:return instance;
        case InTransition:case StateLoop:{static bool no=false;return &no;}
        case StateHash:return &g_hashes[0];
        case StateTime:{static float time=.2f;return &time;}
        case StateLength:{static float length=3;return &length;}
        case PoseIsChild:{static bool result;result=static_cast<Stub*>(instance)->root==args[0];return &result;}
        case PoseGetLocal:{auto p=static_cast<Stub*>(instance)->pose;*static_cast<PoseVector*>(args[0])=p.position;*static_cast<PoseQuaternion*>(args[1])=p.rotation;return nullptr;}
        case PoseSetLocal:static_cast<Stub*>(instance)->pose={*static_cast<PoseQuaternion*>(args[1]),*static_cast<PoseVector*>(args[0])};++writes;return nullptr;
        default:CHECK(false);return nullptr;
    }
}
void* BE_CALL UnboxFake(void*,void* p){return p;}
void BE_CALL FreeFake(void*,uint32_t){++frees;}
void Own(Stub& component,Stub& animator,Stub& root,Stub& bone){
    component.animator=&animator;animator.root=&root;bone.root=&root;
    g_pose_owner={};g_pose_owner.component=&component;g_pose_owner.animator=&animator;g_pose_owner.root=&root;
    g_pose_owner.lease=registry.Acquire(&root,kId);CHECK(g_pose_owner.lease);
    g_pose_owner.component_pin=1;g_pose_owner.animator_pin=2;g_pose_owner.root_pin=3;
    PoseBinding binding;binding.transform=&bone;binding.pin=4;binding.wrote=true;binding.baseline.position={1,2,3};binding.last.position={4,5,6};bone.pose=binding.last;
    g_pose_owner.bindings.push_back(binding);calls=writes=frees=0;
}
}
int main(int argc,char** argv){
    // One argument per shipped character data file; every file must satisfy the
    // same loader contract, so adding a character cannot weaken these checks.
    CHECK(!Configuration{}.external_loop);
    PoseBank bank;std::string error,bytes;
    const bool banks_only=argc>1&&std::string_view(argv[1])=="--banks-only";
    if(banks_only&&argc==2)return 2;
    for(int arg=banks_only?2:1;arg<argc;arg++){
        std::ifstream file(argv[arg],std::ios::binary);bytes.assign((std::istreambuf_iterator<char>(file)),{});CHECK(!bytes.empty());
        std::istringstream valid(bytes);CHECK(bank.Load(valid,error));
        CHECK(bank.bones.size()>=20&&bank.bones.size()<=512&&bank.period+1==bank.frames&&bank.fps==60&&bank.phase<bank.period);
        CHECK(bank.samples[0].size()==bank.bones.size()*bank.frames&&bank.samples[1].size()==bank.samples[0].size());
        unsigned required=0;for(const auto& b:bank.bones)required+=b.required;CHECK(required>=10);
        for(auto bad:{bytes.substr(0,bytes.size()-1),bytes+"x"}){PoseBank rejected;std::istringstream input(bad);CHECK(!rejected.Load(input,error));}
        for(size_t at:{size_t(12),size_t(20)}){auto bad=bytes;uint32_t invalid=0x7F800000;std::memcpy(bad.data()+at,&invalid,4);PoseBank rejected;std::istringstream input(bad);CHECK(!rejected.Load(input,error));}
        auto bad=bytes;bad[44]='/';std::istringstream pathBad(bad);PoseBank rejected;CHECK(!rejected.Load(pathBad,error));
        const double period=double(bank.period)/bank.fps;
        for(int side=0;side<2;side++)for(size_t i=0;i<bank.bones.size();i++){
            auto a=bank.Sample(side,i,.31),b=bank.Sample(side,i,.31+period);CHECK(PoseSame(a.position,b.position)&&PoseSame(a.rotation,b.rotation));
        }
    }
    if(banks_only){
        std::printf("PASS: %d shipped pose banks.\n",argc-2);
        return 0;
    }
    // Clock behaviour is independent of any character file; use a fixed entry.
    const float entry=.15f;
    PoseClock clock;CHECK(!clock.Tick(1,.016f,true,0,.1f,208.f/60,entry));CHECK(clock.Tick(2,.016f,true,0,.2f,208.f/60,entry));
    double t=clock.seconds;CHECK(clock.Tick(2,.5f,true,0,.6f,208.f/60,entry)&&clock.seconds==t);
    CHECK(clock.Tick(3,.016f,true,0,.474f,208.f/60,entry)&&std::fabs(clock.seconds-t-.016)<1e-6);
    for(int i=4;i<14;i++)clock.Tick(i,.016f,true,0,.5f,208.f/60,entry);
    CHECK(clock.weight==1);clock.End();CHECK(clock.Tick(14,.06f,false,-1,.2f,1,entry));CHECK(!clock.Tick(15,.061f,false,-1,.2f,1,entry)&&clock.state==PoseClock::State::Done);
    auto q=PoseSlerp({0,0,0,1},{0,0,0,-1},.5f);CHECK(PoseSame(q,{0,0,0,1}));
    BonePose last,baseline;last.position={4,5,6};baseline.position={1,2,3};auto clean=PoseNativeBaseline(last,last,baseline,true);CHECK(PoseSame(clean.position,baseline.position));
    auto fresh=last;fresh.position.x=9;clean=PoseNativeBaseline(fresh,last,baseline,true);CHECK(clean.position.x==9);
    BE_HostApiV2 host{};host.runtime_invoke=InvokeFake;host.object_unbox=UnboxFake;host.gchandle_free=FreeFake;g_host=&host;
    host.gchandle_new=PinFake;host.field_get_value_object=FieldFake;host.string_new=ManagedString;
    g_game_thread=GetCurrentThreadId();g_pose_leases=&api;
    for(int i=0;i<MethodCount;i++)g_methods[i].resolved.method_info=reinterpret_cast<void*>(uintptr_t(i+1));
    Stub actor,animator,root,bone,foreign;
    Own(actor,animator,root,bone);ReleasePoseOverlay(true);CHECK(PoseSame(bone.pose.position,{1,2,3})&&writes==1&&frees==4);
    Own(actor,animator,root,bone);bone.pose.position={8,8,8};ReleasePoseOverlay(true);CHECK(PoseSame(bone.pose.position,{8,8,8})&&writes==0&&frees==4);
    Own(actor,animator,root,bone);bone.root=&foreign;ReleasePoseOverlay(true);CHECK(writes==0&&frees==4);
    Own(actor,animator,root,bone);animator.root=&foreign;ReleasePoseOverlay(true);CHECK(writes==0&&frees==4);
    Own(actor,animator,root,bone);ReleasePoseOverlay(false);CHECK(calls==0&&writes==0&&frees==4);
    // A missing or damaged bank must not poison the cache for the next dash.
    const auto* profile=&kCharacters[0];
    std::istringstream absent,broken("broken"),valid(SyntheticBank());
    absent.setstate(std::ios::failbit);
    CHECK(!ReadPoseBank(profile,absent)&&!g_pose_data_profile);
    CHECK(!ReadPoseBank(profile,broken)&&!g_pose_data_profile);
    CHECK(ReadPoseBank(profile,valid)&&LoadPoseBank(profile));
    CHECK(!ReadPoseBank(&kCharacters[1],broken)&&g_pose_data_profile==profile);
    g_hashes[0]=123;g_hashes[1]=456;
    g_session.component=&actor;g_session.profile=profile;g_session.policy.active=true;g_session.handle=&actor;
    CHECK(Configure("enabled=true\n")==BE_Result_Ok);g_session.config=g_config.load();
    CHECK(!BeginPoseOverlay(&actor,profile));
    CHECK(Configure("enabled=true\nexternal_loop=true\n")==BE_Result_Ok);
    g_session.config=g_config.load();CHECK(g_session.config->external_loop);
    auto writer=registry.Acquire(&root,"camera");CHECK(writer);
    CHECK(!BeginPoseOverlay(&actor,profile)&&g_session.component==&actor&&!g_pose_owner.root);
    CHECK(registry.Owns(&root,"camera",writer));CHECK(registry.Release(&root,"camera",writer));
    CHECK(BeginPoseOverlay(&actor,profile)&&g_pose_owner.bindings.size()==20);
    CHECK(!registry.Acquire(&root,"camera"));auto other=registry.Acquire(&foreign,"camera");CHECK(other);
    writes=0;ApplyPoseOverlay(&actor,.12f);CHECK(writes==20&&bones[0].pose.position.x==2);
    ReleasePoseOverlay(true);CHECK(writes==40&&bones[0].pose.position.x==0);
    CHECK(registry.Release(&foreign,"camera",other));
    writer=registry.Acquire(&root,"camera");CHECK(writer);CHECK(registry.Release(&root,"camera",writer));
    std::printf("PASS: pose configuration, cache retry, ownership, clock and restoration. Shipped banks verified: %d.\n",argc-1);
}
