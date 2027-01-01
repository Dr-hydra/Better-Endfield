#define BE_EIEM_FIXTURE_LIBRARY
#include "android_slot_tests.cpp"
namespace Body=BetterEndfieldNext::EiemBody;
void WaitLoad(int slot){
  for(int n=0;n<400;++n){if(Body::LoadStatus(slot)==Body::LoadState::Ready)return;assert(Body::LoadStatus(slot)!=Body::LoadState::Failed);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
  assert(false);
}
int main(){
  using namespace fixture;
  auto h=Host();
  failMethod="UpdateSolver";assert(!Body::Initialize(&h));assert(hookCalls==0);
  failMethod.clear();assert(Body::Initialize(&h));assert(Body::Initialize(&h));
  assert(hookCalls==1);
  failMethod="GetBoneTransform";assert(!Body::EnsureActor(2));failMethod.clear();
  Body::Options options;options.face=true;options.cloth=Body::ClothMode::Stable;options.terrain=true;Body::SetOptions(options);
  std::array<Object*,4> owners{}, animators{}, roots{}, bipeds{};
  for(int i=0;i<4;++i){
    assert(Body::EnsureActor(i));owners[i]=New(FindClass("Entity"));animators[i]=New(FindClass("Animator"));roots[i]=MakeRig(animators[i]);MakeSmc(owners[i]);
    bipeds[i]=New(FindClass("BipedIK"));bipeds[i]->root=roots[i];
    Body::SetTarget(i,owners[i],animators[i],New(FindClass("MovementComponent")));Body::Load(i,"native/modules/camera/eiem/compat/tests/fixtures/slot"+std::to_string(i)+".vmd","");WaitLoad(i);assert(Body::DurationSeconds(i)==1);assert(Body::Start(i,"offline-four-actors"));assert(!animators[i]->enabled);
  }
  // Replacing an outstanding job publishes only the new generation. A bad
  // optional face keeps the validated motion, while a bad primary still fails.
  const std::string path="native/modules/camera/eiem/compat/tests/fixtures/slot0.vmd";
  const std::string corrupt="native/modules/camera/eiem/compat/tests/android_multislot_tests.cpp";
  Body::Stop(0,"face-fallback-test");Body::Load(0,corrupt,path);
  for(int n=0;n<400&&Body::LoadStatus(0)==Body::LoadState::Loading;++n)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  assert(Body::LoadStatus(0)==Body::LoadState::Failed&&!Body::Start(0,"bad-main"));
  Body::Load(0,corrupt,path);Body::Load(0,path,corrupt);WaitLoad(0);
  assert(Body::Start(0,"bad-optional-face")&&Body::FaceFallback(0));
  assert(Body::DurationSeconds(0)==1);
  std::array<float,4> initial{};
  for(int n=0;n<30;++n){Body::PublishClock(0,false);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
  for(int i=0;i<4;++i)initial[i]=animators[i]->human[0]->position.x;
  for(int n=0;n<30;++n){Body::PublishClock(.5,false);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
  for(int i=0;i<4;++i){const float moved=animators[i]->human[0]->position.x-initial[i];assert(std::fabs(moved)>.01f);if(i)assert(std::fabs(moved)>std::fabs(animators[i-1]->human[0]->position.x-initial[i-1])+.001f);}
  const float flatHeight=animators[0]->human[0]->position.y;
  floorBase=.3f;
  for(int tick=0;tick<90;++tick){Body::PublishClock(.5+tick/60.0,true);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
  assert(Body::TerrainAvailable(0));assert(Body::TerrainUnavailableReason(0).empty());
  assert(floorQueries>100&&animators[0]->human[0]->position.y>flatHeight+.10f);
  for(int n=0;n<20;++n){Body::PublishClock(2,false);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
  const auto paused=animators[0]->human[0]->position;
  for(int n=0;n<10;++n){Body::PublishClock(2,false);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
  assert(DirectVmdLength(DirectVmdSub(paused,animators[0]->human[0]->position))<1e-6f);
  // This is a callback on owned fixture objects, not a process/game hook.
  auto solve=reinterpret_cast<void(*)(void*,void*)>(bipedDetour);assert(solve);
  solve(bipeds[0],nullptr);assert(originalBipedCalls==0);
  auto* other=New(FindClass("BipedIK"));other->root=New(FindClass("Transform"));solve(other,nullptr);assert(originalBipedCalls==1);
  auto update=reinterpret_cast<void(*)(void*,float,void*)>(smcDetour);assert(update&&hookCalls==2);
  for(int i=0;i<4;++i){
    auto* core=owners[i]->fields.at("skMorphCom")->fields.at("m_core");
    auto* mouth=core->fields.at("test_mouth");
    assert(std::abs(mouth->position.x-.035f)<1e-5f);
    update(core,.016f,nullptr);assert(std::abs(mouth->position.x-.035f)<1e-5f);
  }
  auto* spectator=MakeSmc(New(FindClass("Entity")));
  update(spectator,.016f,nullptr);
  assert(faceUpdates==5&&completedFaces>=4&&std::abs(spectator->fields.at("test_mouth")->position.x-.83f)<1e-5f);
  for(int i=0;i<4;++i){Body::Stop(i,"offline-background");assert(animators[i]->enabled);assert(!Body::Active(i));assert(Body::Start(i,"offline-restart"));}
  for(int n=0;n<15;++n){Body::PublishClock(.1,false);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
  options.face=false;options.motion_scale=0;Body::SetOptions(options);
  for(auto* owner:owners)assert(std::abs(owner->fields.at("skMorphCom")->fields.at("m_core")->fields.at("test_mouth")->position.x-.55f)<1e-5f);
  Body::Load(0,path,corrupt);WaitLoad(0);assert(Body::Start(0,"stationary"));
  assert(!Body::FaceFallback(0));assert(Body::DurationSeconds(0)==1);
  for(int n=0;n<20;++n){Body::PublishClock(0,false);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
  const float stationary=animators[0]->human[0]->position.x;
  for(int n=0;n<20;++n){Body::PublishClock(.8,false);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
  assert(std::fabs(stationary-animators[0]->human[0]->position.x)<1e-5f);
  Body::CameraReference camera{};
  assert(Body::GetCameraReference(0,camera)&&camera.motion_scale==0&&camera.natural_height>0);
  for (const float multiplier : {.05f, 1.f}) {
    options.motion_scale=multiplier;Body::SetOptions(options);
    assert(Body::GetCameraReference(0,camera)&&camera.motion_scale>0);
  }
  // Walking owns the real root. A seek or pause must not freeze a dancer
  // in world space, or snap the pelvis back to the original stage on stop.
  for(int i=0;i<4;++i) Body::Stop(i,"switch-placement");
  options.allow_movement=true;options.terrain=false;options.motion_scale=1;
  Body::SetOptions(options);
  Body::SetSharedAnchor(false,nullptr,nullptr);
  for(int i=0;i<4;++i) {
    assert(Body::Start(i,"moving"));
    assert(animators[i]->enabled);
  }
  for(int n=0;n<20;++n){Body::PublishClock(.4,false);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
  Body::CrowdPose crowd{};
  assert(Body::ReadCrowdPose(crowd)&&crowd.joints[Body::CrowdPose::LeftArm].valid);
  const auto stance=crowd.joints[Body::CrowdPose::LeftArm];
  const float hop=crowd.lift;
  for(int i=0;i<4;++i) {
    roots[i]->position={float(30+i),float(i)*.25f,float(-7-i)};
    roots[i]->rotation={0,.70710678f,0,.70710678f};
  }
  Body::PublishClock(.4,false);
  assert(Body::ReadCrowdPose(crowd));
  const auto turned=crowd.joints[Body::CrowdPose::LeftArm];
  assert(turned.valid && std::abs(turned.x*stance.x+turned.y*stance.y+turned.z*stance.z+turned.w*stance.w)>.9999f);
  assert(std::abs(hop-crowd.lift)<1e-4f);
  for(int n=0;n<20;++n){Body::PublishClock(.9,false);std::this_thread::sleep_for(std::chrono::milliseconds(2));}
  for(int i=0;i<4;++i) {
    auto* hips=animators[i]->human[0];
    assert(animators[i]->enabled && roots[i]->position.x==float(30+i) && roots[i]->position.z==float(-7-i));
    assert(std::abs(hips->position.x-roots[i]->position.x)<1e-4f && std::abs(hips->position.z-roots[i]->position.z)<1e-4f);
    assert(Body::GetCameraReference(i,camera)&&std::abs(camera.rotation[1]-.70710678f)<1e-5f);
    Body::Stop(i,"offline-stop");
    assert(animators[i]->enabled && std::abs(hips->position.x-roots[i]->position.x)<1e-4f);
    Body::SetTarget(i,nullptr,nullptr,nullptr);
  }
  assert(!Body::ReadCrowdPose(crowd));
  Body::Shutdown();assert(handles.empty());
  std::cout<<"PASS: four independent slots + async real VMD loading/sampling + director seek/pause + owned FinalIK suppression/pass-through + SMC evaluation + actual managed body terrain height application + background Stop/Start + moving roots and shared crowd pose + shutdown GC cleanup\n";
}
