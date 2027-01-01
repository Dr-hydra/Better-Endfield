// Offline owned-object host fixture; never attaches to or loads a game.
#if defined(NDEBUG)
#error EIEM offline tests require enabled assertions
#endif
#include <cassert>
#include <deque>
#include <iostream>
#include <unordered_map>
#include "../../eiem_slot0.cpp"
using namespace eiem_slot_0;
namespace fixture {
struct Object;
struct Method { std::string name, result; std::vector<std::string> params; };
struct Class { std::string name; bool value = false; std::vector<Method*> methods; };
struct Object {
  Class* klass;
  std::array<unsigned char, 64> payload{};
  std::string text;
  std::vector<Object*> items;
  std::map<std::string,Object*> fields;
  Object* root = nullptr;
  Object* parent = nullptr;
  std::map<int,Object*> human;
  std::vector<Object*> children, components;
  VmdVec3 position{0,0,0};
  VmdQuaternion rotation{0,0,0,1};
  bool alive = true, enabled = true;
};
std::deque<Class> classes;
std::deque<Method> methodStore;
std::deque<Object> objects;
std::deque<std::string> fields;
std::unordered_map<void*,Object*> payloadOwners;
std::unordered_map<uint32_t,Object*> handles;
uint32_t nextHandle = 1;
int faceUpdates = 0, completedFaces = 0, poseWrites = 0, pinFailures = 0;
int originalBipedCalls = 0, hookCalls = 0;
void* bipedDetour = nullptr;
void* smcDetour = nullptr;
void OriginalBiped(void*,void*) { ++originalBipedCalls; }
void OriginalSmc(void* core,float,void*) {
  ++faceUpdates;
  static_cast<Object*>(core)->fields.at("test_mouth")->position.x=.83f;
}
BE_Result HookFn(void*,const char*,void* target,void* detour,void** original){
  ++hookCalls;
  if(target==reinterpret_cast<void*>(&OriginalBiped))bipedDetour=detour;
  else {assert(target==reinterpret_cast<void*>(&OriginalSmc));smcDetour=detour;}
  *original=target;return BE_Result_Ok;
}
std::string failMethod;
float floorBase=0,floorSlope=0;bool floorWalkable=true;int floorQueries=0;
Class* FindClass(const std::string& name, bool value = false) {
  for (auto& c:classes) if(c.name==name) return &c;
  classes.push_back({name,value,{}});return &classes.back();
}
Method* AddMethod(Class* c,const char* name,const char* result,std::vector<std::string> params={}) {
  methodStore.push_back({name,result,std::move(params)});auto* m=&methodStore.back();if(c)c->methods.push_back(m);return m;
}
Object* New(Class* c) {objects.push_back({});auto* o=&objects.back();o->klass=c;payloadOwners[o->payload.data()]=o;return o;}
Object* Text(const std::string& s){auto* o=New(FindClass("String"));o->text=s;return o;}
template<class T> Object* Box(T value){auto* o=New(FindClass("Box",true));memcpy(o->payload.data(),&value,sizeof(T));return o;}
template<class T> T Value(Object* o){T out{};memcpy(&out,o->payload.data(),sizeof(T));return out;}
Object* Obj(void* p){auto it=payloadOwners.find(p);return it!=payloadOwners.end()?it->second:static_cast<Object*>(p);}
void LogFn(void*,const char*, BE_LogLevel,const char* message){std::cerr<<message<<'\n';}
BE_Result Resolve(void*,const BE_MethodDescriptorV1* d,BE_ResolvedMethodV1* out){
  if(failMethod==d->method_name)return BE_Result_NotFound;
  std::vector<std::string> params;std::string text=d->parameter_types?d->parameter_types:"";
  while(!text.empty()){auto i=text.find('|');params.push_back(text.substr(0,i));if(i==std::string::npos)break;text.erase(0,i+1);}
  if(params.size()!=d->parameter_count)return BE_Result_ContractMismatch;
  out->method_info=AddMethod(nullptr,d->method_name,d->return_type,std::move(params));
  if(d->method_name==std::string("UpdateSolver"))out->method_pointer=reinterpret_cast<void*>(&OriginalBiped);
  if(d->class_name==std::string("SkeletalMorphCore")&&d->method_name==std::string("Update"))
    out->method_pointer=reinterpret_cast<void*>(&OriginalSmc);
  return BE_Result_Ok;
}
BE_Result ResolveFieldFn(void*,const BE_FieldDescriptorV1* d,BE_ResolvedFieldV1* out){fields.emplace_back(d->field_name);out->field_info=&fields.back();out->offset=-1;return BE_Result_Ok;}
void* FieldFn(void*,const void* field,void* instance){const auto& name=*static_cast<const std::string*>(field);auto* o=Obj(instance);return o&&o->fields.count(name)?o->fields.at(name):nullptr;}
BE_Result ResolveClassFn(void*,const char*,const char*,const char* name,BE_ResolvedClassV1* out){
  auto* c=FindClass(name,(std::string(name)=="MovementComponent.FindFloorResult"));out->class_info=c;out->type_object=Text(name);return BE_Result_Ok;
}
void* ObjectNew(void*,const void* c){return New(const_cast<Class*>(static_cast<const Class*>(c)));}
void* StringNew(void*,const char* text){return Text(text);}
void* Unbox(void*,void* object){return Obj(object)->payload.data();}
uint32_t PinFn(void*,void* object,int pinned){assert(pinned==1);if(pinFailures){--pinFailures;return 0;}uint32_t h=nextHandle++;handles[h]=Obj(object);return h;}
void FreeFn(void*,uint32_t h){assert(handles.erase(h)==1);}
int CopyString(void*,const void* object,char* out,size_t size){const auto& text=static_cast<const Object*>(object)->text;if(text.size()>=size)return 0;memcpy(out,text.c_str(),text.size()+1);return int(text.size());}
void* InvokeFn(void*,const void* info,void* instance,void** args,void** exception){
  const auto* m=static_cast<const Method*>(info);auto* o=Obj(instance);const auto& n=m->name;
  if(n==failMethod){*exception=Text("fixture failure");return nullptr;}
  if(n=="Clear"&&o->klass->name=="MovementComponent.FindFloorResult"){o->fields["isHit"]=Box(false);o->fields["walkableFloor"]=Box(false);return nullptr;}
  if(n=="ComputeFloorDist"||n=="FindFloor"){
    const auto position=*static_cast<VmdVec3*>(args[0]);auto* floor=Obj(args[n=="ComputeFloorDist"?2:1]);++floorQueries;
    const float height=floorBase+floorSlope*position.x;const float sweep=*static_cast<float*>(args[n=="ComputeFloorDist"?1:2]);
    floor->fields["isHit"]=Box(position.y>=height&&position.y-height<=sweep);floor->fields["walkableFloor"]=Box(floorWalkable);
    floor->fields["floorDist"]=Box(position.y-height);auto* hit=New(FindClass("RaycastHit",true));hit->fields["m_Point"]=Box(VmdVec3{position.x,height,position.z});floor->fields["floorHit"]=hit;floor->fields["normal"]=Box(VmdVec3{-floorSlope,1,0});return nullptr;
  }
  if(n=="IsWalkableFloor")return o->fields.at("walkableFloor");
  if(n=="get_floorNormal")return o->fields.at("normal");
  if(n=="op_Implicit")return Box(args[0]&&Obj(args[0])->alive);
  if(n=="GetBoneTransform"){auto i=*static_cast<int*>(args[0]);return o->human.count(i)?o->human[i]:nullptr;}
  if(n=="get_transform")return o->root;
  if(n=="get_avatar")return o->fields.at("avatar");
  if(n=="get_humanDescription")return o->fields.at("description");
  if(n=="get_lossyScale")return Box(VmdVec3{1,1,1});
  if(n=="get_enabled")return Box(o->enabled);
  if(n=="set_enabled"){o->enabled=*static_cast<bool*>(args[0]);return nullptr;}
  if(n=="get_position"||n=="get_localPosition")return Box(o->position);
  if(n=="get_rotation"||n=="get_localRotation")return Box(o->rotation);
  if(n=="set_rotation"||n=="set_localRotation"){o->rotation=*static_cast<VmdQuaternion*>(args[0]);++poseWrites;return nullptr;}
  if(n=="set_position"||n=="set_localPosition"){o->position=*static_cast<VmdVec3*>(args[0]);++poseWrites;return nullptr;}
  if(n=="get_childCount")return Box(int(o->children.size()));
  if(n=="GetChild")return o->children.at(*static_cast<int*>(args[0]));
  if(n=="get_parent")return o->parent;
  if(n=="get_name")return Text(o->text);
  if(n=="get_gameObject")return o;
  if(n=="GetComponents"){auto* array=New(FindClass("Array"));array->items=o->components;return array;}
  if(n=="get_Length"||n=="get_Count")return Box(int(o->items.size()));
  if(n=="GetValue"||n=="get_Item")return o->items.at(*static_cast<int*>(args[0]));
  if(n=="get_skMorphCom")return o->fields.at("skMorphCom");
  if(n=="get_IsInited")return Box(o->alive);
  if(n=="CompleteJob"){++completedFaces;return nullptr;}
  if(n=="_FromAvatarBoneIDToRuntimeIdx"){
    const int id=*static_cast<int*>(args[0]);return Box(id==307?1:id==118?0:id==901?2:-1);
  }
  if(n.rfind("get_",0)==0&&o->fields.count(n.substr(4)))return o->fields[n.substr(4)];
  if(n=="get_SerializeData")return o->fields["serialize"];
  if(n=="SetClothSimulateWeight"||n=="SetAnimationPoseRatio"){
    const char* name=n=="SetClothSimulateWeight"?"clothSimulateWeight":"animationPoseRatio";
    auto* box=Box(*static_cast<float*>(args[0]));o->fields["serialize"]->fields[name]=box;o->fields[std::string(name)+"Property"]=box;return nullptr;
  }
  std::cerr<<"Unhandled fake method "<<n<<'\n';assert(false);return nullptr;
}
void SetFieldFn(void* object,void* field,void* value){Obj(object)->fields[*static_cast<std::string*>(field)]=Box(*static_cast<float*>(value));}
void* ObjectClass(void* object){return Obj(object)->klass;}
void* ClassMethods(void* klass,void** iterator){auto* c=static_cast<Class*>(klass);auto i=reinterpret_cast<uintptr_t>(*iterator);if(i==c->methods.size())return nullptr;*iterator=reinterpret_cast<void*>(i+1);return c->methods[i];}
const char* MethodName(void* m){return static_cast<Method*>(m)->name.c_str();}
uint32_t ParamCount(void* m){return uint32_t(static_cast<Method*>(m)->params.size());}
void* ParamType(void* m,uint32_t i){return &static_cast<Method*>(m)->params.at(i);}
void* ReturnType(void* m){return &static_cast<Method*>(m)->result;}
const char* TypeName(void* type){return _strdup(static_cast<std::string*>(type)->c_str());}
bool ValueType(void* c){return static_cast<Class*>(c)->value;}
void FreeMemory(void* p){free(p);}
Object* Array(std::initializer_list<Object*> values) {
  auto* array=New(FindClass("Array"));array->items=values;return array;
}
Object* MorphBone(int id,float x,float angle=0) {
  auto* b=New(FindClass("SkeletalMorphBoneData"));
  b->fields["boneID"]=Box(id);b->fields["position"]=Box(VmdVec3{x,0,0});
  b->fields["rotation"]=Box(VmdVec3{0,0,angle});return b;
}
Object* Mapping(int id,Object* bone){
  auto* m=New(FindClass("SkeletalMorphMappingData"));
  m->fields["id"]=Box(id);m->fields["bones"]=Array({bone});return m;
}
Object* MakeSmc(Object* owner,float entry=.55f){
  auto* component=New(FindClass("MorphComponent"));auto* core=New(FindClass("SMC"));
  component->fields["m_core"]=core;owner->fields["skMorphCom"]=component;
  auto* mouth=New(FindClass("Transform"));auto* lid=New(FindClass("Transform"));
  auto* brow=New(FindClass("Transform"));mouth->position.x=entry;lid->position.x=-entry;
  brow->position.x=.72f;lid->rotation=DirectVmdQuaternionFromAxisAngle({0,0,1},1.1f);
  core->fields["test_mouth"]=mouth;core->fields["test_lid"]=lid;core->fields["test_brow"]=brow;
  mouth->text="Lip";lid->text="Eyelid";brow->text="Brow";
  core->fields["m_allBonesTransforms"]=Array({lid,mouth,brow});
  auto* avatar=New(FindClass("SkeletalMorphAvatarData"));
  avatar->fields["allBoneNames"]=Array({Text("Lip"),Text("Eyelid"),Text("Brow"),Text("Missing")});
  // Sparse bone IDs, a different transform order, an absent bone, and a
  // controller list whose order is unrelated to its name-table indices.
  avatar->fields["basePoseConfig"]=Array({MorphBone(307,1.f,-130),MorphBone(118,-2.f,90),MorphBone(901,3.f),MorphBone(888,.04f)});
  avatar->fields["morphMappingNames"]=Array({Text("eye_thinkcloseeyes_a_L_ctrl"),Text("mouth_a_normal_ctrl"),Text("I")});
  avatar->fields["morphMappingCfgs"]=Array({Mapping(1,MorphBone(307,.05f,20)),Mapping(2,MorphBone(307,-.01f)),Mapping(0,MorphBone(118,-.02f))});
  core->fields["morphData"]=avatar;
  auto* bufferClass=FindClass("NativeFaceDeltas",true);
  if(bufferClass->methods.empty()){
    AddMethod(bufferClass,"get_Length","System.Int32");
    AddMethod(bufferClass,"get_Item","Beyond.Gameplay.Core.FSkeletalMorphBoneData",{"System.Int32"});
  }
  auto* prepared=New(bufferClass);
  prepared->items={Box(face_playback::RuntimeDelta{1,307,{.05f,0,0},{0,0,20},{}}),
                   Box(face_playback::RuntimeDelta{2,307,{-.01f,0,0},{},{}}),
                   Box(face_playback::RuntimeDelta{3,118,{-.02f,0,0},{0,0,120},{}})};
  core->fields["m_morphNameHashToMorphDataBoneBigList"]=prepared;
  return core;
}
Object* MakeRig(Object* anim){
  auto* root=New(FindClass("Transform"));root->text="Root";anim->root=root;
  for(int human=0;human<55;++human){auto* b=New(FindClass("Transform"));b->position={float(human%2)*.2f,1.5f+float(human)*.01f,0};b->parent=root;b->text="Human"+std::to_string(human);root->children.push_back(b);anim->human[human]=b;}
  anim->human[0]->position={0,1,0};
  for(int side=0;side<2;++side){int h=1+side;float x=side?.15f:-.15f;anim->human[h]->position={x,.9f,0};anim->human[h+2]->position={x,.5f,.03f};anim->human[h+4]->position={x,.1f,0};anim->human[19+side]->position={x,.1f,.12f};}
  const char* names[4][2]={{"Bip001_LUpArmTwist","Bip001_LUpArmTwist1"},{"Bip001_L_ForeTwist","Bip001_L_ForeTwist1"},{"Bip001_RUpArmTwist","Bip001_RUpArmTwist1"},{"Bip001_R_ForeTwist","Bip001_R_ForeTwist1"}};
  for(auto& channel:names)for(auto* name:channel){auto* b=New(FindClass("Transform"));b->text=name;b->parent=root;root->children.push_back(b);}
  auto* cloth=New(FindClass("Cloth"));auto* data=New(FindClass("Serialize"));data->fields["clothSimulateWeight"]=Box(.3f);data->fields["animationPoseRatio"]=Box(.7f);cloth->fields["serialize"]=data;cloth->fields["clothSimulateWeightProperty"]=Box(.4f);cloth->fields["animationPoseRatioProperty"]=Box(.6f);root->components.push_back(cloth);
  auto* anchor=New(FindClass("Transform"));anchor->text="TailAnchor";anchor->position={0,1.25f,0};anchor->parent=root;root->children.push_back(anchor);root->fields["test_anchor"]=anchor;
  auto* rootsClass=FindClass("TransformList");if(rootsClass->methods.empty()){AddMethod(rootsClass,"get_Count","System.Int32");AddMethod(rootsClass,"get_Item","UnityEngine.Transform",{"System.Int32"});}
  auto* roots=New(rootsClass);roots->items.push_back(anchor);data->fields["rootBones"]=roots;
  // Unity stores the local rest pose as a quaternion in SkeletonBone.
  // The raw facial configuration below deliberately uses a different basis.
  for (const char* name:{"Lip","Eyelid","Brow"}) {
    auto* b=New(FindClass("Transform"));b->parent=root;b->text=name;
    b->position.x=b->text=="Lip"?.01f:b->text=="Eyelid"?.02f:.03f;
    if(b->text=="Lip")b->rotation=DirectVmdQuaternionFromAxisAngle({0,0,1},10.f*3.14159265f/180.f);
    root->children.push_back(b);
  }
  auto* avatar=New(FindClass("Avatar"));auto* description=New(FindClass("HumanDescription",true));auto* skeleton=New(FindClass("Array"));
  for(auto* node:root->children){auto* record=New(FindClass("SkeletonBone",true));record->fields["name"]=Text(node->text);record->fields["position"]=Box(node->position);record->fields["rotation"]=Box(node->rotation);record->fields["scale"]=Box(VmdVec3{1,1,1});skeleton->items.push_back(record);}
  description->fields["skeleton"]=skeleton;avatar->fields["description"]=description;anim->fields["avatar"]=avatar;anchor->position.y=2.5f;
  return root;
}
BE_HostApiV2 Host(){BE_HostApiV2 h{};h.abi_version=BETTER_ENDFIELD_NEXT_MODULE_ABI_V2;h.log=LogFn;h.create_hook=HookFn;h.resolve_method=Resolve;h.resolve_field=ResolveFieldFn;h.copy_managed_string=CopyString;h.resolve_class=ResolveClassFn;h.object_new=ObjectNew;h.string_new=StringNew;h.runtime_invoke=InvokeFn;h.object_unbox=Unbox;h.gchandle_new=PinFn;h.gchandle_free=FreeFn;h.field_get_value_object=FieldFn;return h;}
}
void* BeEiemOfflineMetadataExport(const char* name){
#define EXPORT(symbol,func) if(!strcmp(name,symbol))return reinterpret_cast<void*>(&fixture::func)
  EXPORT("il2cpp_object_get_class",ObjectClass);EXPORT("il2cpp_class_get_methods",ClassMethods);EXPORT("il2cpp_method_get_name",MethodName);EXPORT("il2cpp_method_get_param_count",ParamCount);EXPORT("il2cpp_method_get_param",ParamType);EXPORT("il2cpp_method_get_return_type",ReturnType);EXPORT("il2cpp_type_get_name",TypeName);EXPORT("il2cpp_class_is_valuetype",ValueType);EXPORT("il2cpp_free",FreeMemory);EXPORT("il2cpp_field_set_value",SetFieldFn);
#undef EXPORT
  return nullptr;
}

#if !defined(BE_EIEM_FIXTURE_LIBRARY)
void CheckPlaybackTracks(){
  VmdFile motion,face;
  motion.loaded=face.loaded=true;
  motion.boneTimelines[u8"センター"].keys.push_back({u8"センター",30});
  motion.boneTimelines["ignored"].keys.push_back({"ignored",3000});
  motion.morphTimelines[u8"あ"].keys.push_back({u8"あ",45,.25f});
  motion.lightKeys.push_back({9999});motion.totalFrames=9999;
  for(int n=0;n<550;++n)face.morphTimelines["ignored"+std::to_string(n)].keys.push_back({"ignored",900,1});
  auto source=eiem_source::Prepare(eiem_source::Config());
  auto binding=eiem_source::BindClip(source,motion);
  PlaybackTracks tracks;DirectVmdSampleFrame frame{};
  tracks.Bind(motion,source,binding,true,&face);
  assert(!tracks.usingOverride&&tracks.count==1&&tracks.durationFrames==45);
  face.morphTimelines[u8"あ"].keys={{u8"あ",0,0},{u8"あ",90,1}};
  face.morphTimelines[u8"ワ"].keys.push_back({u8"ワ",0,0});
  face.morphTimelines[u8"まばたき"].keys.push_back({u8"まばたき",0,.5f});
  tracks.Bind(motion,source,binding,true,&face);
  assert(tracks.usingOverride&&tracks.bodyFrames==30&&tracks.durationFrames==90);
  tracks.Sample(60,frame);assert(frame.morphCount==3&&!frame.morphDroppedCount);
  float weight=-1;
  assert(DirectVmdFindMorphWeight(frame,u8"あ",&weight)&&std::fabs(weight-2.f/3)<1e-5f);
  assert(DirectVmdFindMorphWeight(frame,u8"ワ",&weight)&&weight==0);
  assert(DirectVmdFindMorphWeight(frame,u8"まばたき",&weight)&&weight==.5f);
  tracks.Bind(motion,source,binding,false,&face);
  tracks.Sample(0,frame);assert(tracks.durationFrames==30&&frame.morphCount==0);
}
int main(){
  using namespace fixture;
  CheckPlaybackTracks();
  auto h=Host();host=&h;mainThread=std::this_thread::get_id();assert(metadata.Load());
  for(auto& m:methods)assert(Resolve(nullptr,&m.descriptor,&m.resolved)==BE_Result_Ok);
  auto* owner=New(FindClass("Entity"));auto* anim=New(FindClass("Animator"));auto* root=MakeRig(anim);auto* core=MakeSmc(owner);
  entity=Pin(owner);animator=Pin(anim);options.face=true;options.cloth=BetterEndfieldNext::EiemBody::ClothMode::Stable;
  anim->human[10]->position.y=.8f; // Animated entry head is below the Avatar bind head (1.6).
  anim->human[7]->rotation=DirectVmdQuaternionFromAxisAngle({1,0,0},.7f);assert(Capture());assert(std::fabs(bones[size_t(Id::UpperBody)].natural.rotation.w-1)<1e-6f);assert(face.ready);assert(cloth.size()==1);assert(twists[0][0].transform&&twists[0][1].transform);
  placementReady=true;active=true;
  BetterEndfieldNext::EiemBody::CameraReference cameraReference{};
  assert(CameraReference(&cameraReference));
  assert(std::fabs(cameraReference.natural_height-1.6f)<1e-6f);
  assert(std::fabs(cameraReference.natural_height-anim->human[0]->position.y)>.5f);
  assert(std::fabs(cameraReference.natural_height-anim->human[10]->position.y)>.5f);
  active=false;placementReady=false;
  DirectVmdSampleFrame frame{};frame.valid=1;frame.leftFootIkEnabled=1;frame.rightFootIkEnabled=1;
  for(auto& b:frame.bones)b.rotation={0,0,0,1};
  frame.bones[size_t(Id::LeftArmTwist)].rotation=DirectVmdQuaternionFromAxisAngle({.7941f,-.6076f,.012f},.6f);
  ApplyTwists(frame);assert(std::fabs(twists[0][0].transform.object?Obj(twists[0][0].transform.object)->rotation.w:1)<.999f);
  ApplyCloth();assert(root->fields["test_anchor"]->position.y==1.25f);auto* c=root->components[0];assert(Value<float>(c->fields["serialize"]->fields["clothSimulateWeight"])==1);assert(ClothRestore());assert(root->fields["test_anchor"]->position.y==2.5f);assert(Value<float>(c->fields["serialize"]->fields["clothSimulateWeight"])==.3f);assert(Value<float>(c->fields["clothSimulateWeightProperty"])==.4f);
  options.cloth=BetterEndfieldNext::EiemBody::ClothMode::Freeze;auto nodes=Tree();CaptureCloth(nodes);ApplyCloth();assert(!c->enabled);assert(ClothRestore());assert(c->enabled);
  frame.morphCount=2;strcpy(frame.morphs[0].name,u8"あ");frame.morphs[0].weight=.8f;strcpy(frame.morphs[1].name,u8"まばたき");frame.morphs[1].weight=.5f;
  auto* mouth=core->fields.at("test_mouth");auto* lid=core->fields.at("test_lid");
  auto* brow=core->fields.at("test_brow");auto entryRot=lid->rotation;
  auto near=[](float actual,float expected){return std::fabs(actual-expected)<1e-5f;};
  const float authored=std::sin(26.f*3.14159265f/360.f);
  assert(ApplyFace(frame)&&face.writing);
  assert(near(mouth->position.x,.05f)&&near(mouth->rotation.z,authored));
  assert(face.configVsBind>2.9f&&face.bones.size()==3);
  assert(near(lid->rotation.w,1.0f));
  assert(face.runtimeDeltas==3&&face.configDeltas==0);
  auto* rawBase=core->fields.at("morphData")->fields.at("basePoseConfig")->items.at(0);
  assert(near(Value<VmdVec3>(rawBase->fields.at("position")).x,1));
  auto* originalTable=core->fields.at("m_morphNameHashToMorphDataBoneBigList");
  assert(near(Value<face_playback::RuntimeDelta>(originalTable->items.at(0)).position.x,.05f));
  assert(near(lid->position.x,.01f)&&near(brow->position.x,.03f));
  const auto first=mouth->position.x;
  // A new game expression and repeated frames cannot accumulate offsets.
  lid->position.x=.9f;mouth->position.x=-.42f;
  assert(ApplyFace(frame)&&near(mouth->position.x,first)&&near(lid->position.x,.01f));
  assert(face.Restore()&&near(mouth->position.x,.55f)&&near(lid->position.x,-.55f)&&near(lid->rotation.z,entryRot.z));
  assert(near(brow->position.x,.72f));face.Stop();
  // Unmapped controller rows can precede a real mouth shape past the old
  // fixed 8192-entry capture. The prepared (Unity-space) delta must win.
  auto* configs=core->fields.at("morphData")->fields.at("morphMappingCfgs");
  auto* prefix=Mapping(3,nullptr);prefix->fields.at("bones")->items.resize(8200);
  configs->items.insert(configs->items.begin(),prefix);
  core->fields.at("morphData")->fields.at("morphMappingNames")->items.push_back(Text("unmapped"));
  originalTable->items.insert(originalTable->items.begin(),8200,nullptr);
  auto* mouthMapping=configs->items[1]->fields.at("bones");
  mouthMapping->items[0]->fields["position"]=Box(VmdVec3{5.f,0,0});
  // A mismatched native row cannot verify an off-model config entry.
  // Skip that one entry and still apply the valid lip in the same channel.
  mouthMapping->items.push_back(MorphBone(901,10.f));
  originalTable->items.insert(originalTable->items.begin()+8201,
      Box(face_playback::RuntimeDelta{4,999,{10.f,-10.f,0},{90.f,0,0},{}}));
  mouth->position.x=-.7f;lid->position.x=.9f;
  assert(ApplyFace(frame)&&near(mouth->position.x,first)&&near(lid->position.x,.01f));
  assert(face.runtimeDeltas==3&&face.configDeltas==0&&near(face.peakDelta,.05f));
  assert(face.rejectedDeltas==1&&near(brow->position.x,.03f)&&near(brow->rotation.w,1.f));
  assert(near(Value<face_playback::RuntimeDelta>(originalTable->items.at(8200)).position.x,.05f));
  // Duplicated wink/blink targets use max, and co-articulated vowels normalize.
  frame.morphCount=4;strcpy(frame.morphs[2].name,u8"ウィンク");frame.morphs[2].weight=.75f;
  strcpy(frame.morphs[3].name,u8"い");frame.morphs[3].weight=.8f;
  assert(ApplyFace(frame)&&near(mouth->position.x,.03f)&&near(lid->position.x,.005f));
  // A clock seek must replace the last post-update output immediately.
  face.AfterUpdate(core);
  for(int j=0;j<4;++j)frame.morphs[j].weight=0;
  assert(ApplyFace(frame)&&near(mouth->position.x,.01f)&&near(lid->position.x,.02f));
  frame.morphCount=0;
  assert(ApplyFace(frame)&&!face.writing&&near(mouth->position.x,-.7f)&&near(lid->position.x,.9f));
  frame.morphCount=1;strcpy(frame.morphs[0].name,u8"ワ");frame.morphs[0].weight=.8f;
  assert(ApplyFace(frame)&&near(mouth->position.x,first));
  // The same entity changed SMC. Never replay an old entry over the new avatar.
  auto* replacement=MakeSmc(owner,.33f);
  mouth->position.x=.94f;face.AfterUpdate(core);assert(near(mouth->position.x,.94f));
  assert(ApplyFace(frame)&&near(replacement->fields.at("test_mouth")->position.x,first));
  face.Stop();assert(near(replacement->fields.at("test_mouth")->position.x,.33f));
  auto* avatar=replacement->fields.at("morphData");
  auto* base=avatar->fields.at("basePoseConfig");avatar->fields.erase("basePoseConfig");
  assert(!ApplyFace(frame)&&!face.writing&&near(replacement->fields.at("test_mouth")->position.x,.33f));
  avatar->fields["basePoseConfig"]=base;
  assert(ApplyFace(frame)&&near(replacement->fields.at("test_mouth")->position.x,first));
  assert(face.Restore()&&near(replacement->fields.at("test_mouth")->position.x,.33f));
  face.Stop();
  // Some players strip the private ID helper. Resolve by unique bone name,
  // keep complete channels and leave a transform without a binding alone.
  face_playback::Player named;
  named.bindPose=face.bindPose;
  failMethod="_FromAvatarBoneIDToRuntimeIdx";assert(named.api.Resolve(&h));failMethod.clear();
  assert(!named.api.index);
  auto* detachedBrow=replacement->fields.at("test_brow");detachedBrow->text="Detached";
  auto* fallbackRows=avatar->fields.at("morphMappingCfgs")->items.at(0)->fields.at("bones");
  fallbackRows->items.push_back(MorphBone(307,-18.0957f));
  assert(named.Apply(owner,frame,nullptr,nullptr)&&named.bones.size()==2);
  assert(named.rejectedDeltas==1&&named.configDeltas>0);
  assert(near(replacement->fields.at("test_mouth")->position.x,first)&&near(detachedBrow->position.x,.72f));
  named.Stop();assert(near(replacement->fields.at("test_mouth")->position.x,.33f));
  fallbackRows->items.pop_back(); // Restore the fixture's config/runtime row correspondence.
  // The same SMC rebuilt its arrays. Do not restore a stale snapshot to it.
  assert(ApplyFace(frame));
  auto* rebuilt=New(FindClass("Transform"));rebuilt->text="Lip";rebuilt->position.x=.85f;
  replacement->fields["m_allBonesTransforms"]=Array({replacement->fields.at("test_lid"),rebuilt,detachedBrow});
  face.Stop();assert(near(rebuilt->position.x,.85f));
  assert(ApplyFace(frame)&&near(rebuilt->position.x,first));
  face.Stop();assert(near(rebuilt->position.x,.85f));
  // Independent leg solver conserves limb lengths and reaches a finite target.
  size_t thigh=size_t(Id::LeftLeg);poses[thigh]={{0,1,0},{0,0,0,1}};poses[thigh+1]={{0,.5f,.02f},{0,0,0,1}};poses[thigh+2]={{0,0,0},{0,0,0,1}};poses[size_t(Id::LeftFootIk)]={{.2f,.2f,.1f},{0,0,0,1}};
  frame.bones[size_t(Id::LeftFootIk)].hasTrack=1;frame.bones[size_t(Id::LeftToeIk)].hasTrack=1;poses[size_t(Id::LeftToeIk)]={{.2f,.2f,.25f},{0,0,0,1}};float before=DirectVmdLength(DirectVmdSub(poses[thigh+1].position,poses[thigh].position));SolveLeg(0,frame);assert(std::fabs(DirectVmdLength(DirectVmdSub(poses[thigh+1].position,poses[thigh].position))-before)<1e-5f);assert(DirectVmdLength(DirectVmdSub(poses[thigh+2].position,poses[size_t(Id::LeftFootIk)].position))<1e-5f);
  // Terrain owns a real fixture box and passes its unboxed payload as out-ref.
  movement=Pin(New(FindClass("MovementComponent")));options.terrain=true;
  assert(PrepareTerrain());assert(TerrainAvailable());
  DirectVmdTerrainProbeHit hit{};assert(FloorSample({0,.7f,0},1.5f,hit));assert(hit.hit&&hit.point.y==0&&hit.normal.y==1);
  floorWalkable=false;assert(!FloorSample({0,.7f,0},1.5f,hit));assert(terrain.available);floorWalkable=true;
  auto flatPoses=poses;flatPoses[size_t(Id::LeftFootIk)].position={.2f,.1f,0};flatPoses[size_t(Id::RightFootIk)].position={-.2f,.1f,0};
  frame.bones[size_t(Id::RightFootIk)].hasTrack=1;frame.playback=DirectVmdPlaybackState::Playing;frame.sourceFrame=0;frame.sequence=1;
  ResetTerrain();poses=flatPoses;DirectVmdWorldPosePod pelvis{{0,1,0},{0,0,0,1}};ApplyTerrain(frame,pelvis);
  floorBase=.3f;
  for(int tick=0;tick<90;++tick){poses=flatPoses;pelvis={{0,1,0},{0,0,0,1}};frame.sourceFrame+=.5;frame.sequence++;ApplyTerrain(frame,pelvis);}
  assert(terrain.rootOffset>.15f&&pelvis.position.y>1.15f&&poses[size_t(Id::LeftFootIk)].position.y>.2f);
  const float held=terrain.rootOffset;frame.playback=DirectVmdPlaybackState::Paused;floorBase=.6f;poses=flatPoses;pelvis={{0,1,0},{0,0,0,1}};ApplyTerrain(frame,pelvis);assert(std::fabs(terrain.rootOffset-held)<1e-6f);
  // Changing floors while walking must not become a second pelvis offset or
  // an authored leg lift. The fixed formation above still follows the floor.
  ResetTerrain();options.allow_movement=true;frame.playback=DirectVmdPlaybackState::Playing;
  entryRoot.position.y=2.364780f;
  for (int tick=0;tick<120;++tick) {
    floorBase=anchor.position.y=tick<30 || tick>=90?2.364780f:1.035651f;
    poses=flatPoses;pelvis={{0,anchor.position.y+1,0},{0,0,0,1}};
    frame.sourceFrame+=.5;frame.sequence++;
    ApplyTerrain(frame,pelvis);
    assert(std::fabs(pelvis.position.y-anchor.position.y-1)<1e-4f);
    for (int side=0;side<2;++side) {
      const auto foot=size_t(side?Id::RightFootIk:Id::LeftFootIk);
      assert(std::fabs(poses[foot].position.y-.1f)<1e-4f);
      assert(std::fabs(terrain.state.feet[side].verticalVelocity)<1e-4f);
    }
  }
  options.allow_movement=false;floorBase=anchor.position.y=entryRoot.position.y=0;
  ResetTerrain();
  failMethod="ComputeFloorDist";assert(!FloorSample({0,1,0},1.5f,hit));assert(!TerrainAvailable());assert(std::string(TerrainReason()).find("exception")!=std::string::npos);failMethod.clear();
  assert(!TerrainAvailable()); // no retry storm within the affected session
  auto retry=options;retry.terrain=false;eiem_slot_0::SetOptions(retry);retry.terrain=true;eiem_slot_0::SetOptions(retry);
  assert(TerrainAvailable()&&FloorSample({0,.7f,0},1.5f,hit));
  terrain.result.Reset();movement.Reset();options.terrain=false;
  // Managed exception fails the feature; it does not become an API success.
  failMethod="CompleteJob";assert(!ApplyFace(frame)&&!face.writing);failMethod.clear();
  assert(ApplyFace(frame)&&face.writing);
  Stop("offline-stop");assert(naturalHeight==0);entity.Reset();animator.Reset();ownerRoot.Reset();nodes.clear();assert(handles.empty());
  auto cp=BetterEndfieldNext::EiemAndroid::DecodeCp932("\x83\x5a\x83\x93\x83\x5e\x81\x5b",8);assert(cp==u8"センター");assert(BetterEndfieldNext::EiemAndroid::DecodeCp932("\x81",1).empty());
  const uint8_t utf16[]={0x3d,0xd8,0x00,0xde};assert(BetterEndfieldNext::EiemAndroid::DecodeUtf16LE(utf16,4)=="\xf0\x9f\x98\x80");
  std::cout<<"PASS: Avatar natural bind (animated entry rejected as bind), cloth root anchors, neutral face, aliases, replay, rebuilt SMC and restoration, twist, independent leg/toe IK, boxed terrain query+walkability+height response+pause+exception capability status, stable/freeze cloth restoration, exception gating, GC pins, CP932/UTF16\n";
}

#endif
