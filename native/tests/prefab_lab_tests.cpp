// Run the actual test DLL in an isolated host. Unity requests and objects are stand-ins.
#include <BetterEndfieldNext/ModuleApi.h>
#include "../research/prefab_lab/catalog.h"
#include <deque>
#include <iostream>
#include <map>
#include <set>

namespace {
using namespace prefab_lab;
using FinishFn = void (__fastcall*)(void*, void*, void*);
FinishFn finish{};
std::deque<std::string> pool;
std::vector<std::string> messages;
struct Model { std::string name; int vertices; };
Model original, candidate;
struct Proxy { void* stored{}; int calls{}; };
const Entry* route{};
int gameType{}, rendererType{}, clothType{}, otherType{}, archive{}, sprite{}, marker{};
int opens{}, unloads{}, discarded{}, removed{}, byPath{}, nested{};
std::set<uint32_t> roots;
bool onMain = true, alive = true, fault{};
enum class Mode { Normal, OpenError, Missing, PathOnly, Reenter, Alias, NoRoot, Ignore, NoProbe };
Mode mode{};

// A second pass exercises the optional callbacks with an engine clock and
// synthetic native identities. The ordinary pass still checks a host without them.
using Tick = void (__fastcall*)(void*,void*);
Tick tick{}, onEnable{}, quit{}, late{}, rendered{};
using StaticTick = void (__fastcall*)(void*);
StaticTick canvas{};
const ClothProbe* group{};
struct SimJoint { int joint{}, tip{}; };
std::vector<SimJoint> joints;
int anchor{}, frame{}, lateCalls{}, canvasCalls{}, renderCalls{};
float torso{}, offset{}, targetTip{};
bool monitoring{}, no{}, freed{}, skipped{}, queuedByGame{};
int proxyRefs=1;
int weakType{}, transformType{}, fabric{}, mat{}, tex{}, array{}, materialArray{}, job{};
int solverTeam = 17, probes{}, sweeps{}, boneReads{}, nextHandle = 10;
double seconds{};
std::array<float,4> q{0.f,0.f,0.f,1.f};
std::array<float,3> pt{};
std::deque<void*> weakSlots;
void __fastcall Step(void*,void*) { ++probes; }
void __fastcall EndCloth(void*,void*) { ++lateCalls; offset=targetTip; }
void __fastcall EndCanvas(void*) { ++canvasCalls; }
void __fastcall EndRender(void*,void*) { ++renderCalls; }
namespace light_test {
int textureClass{};
bool enabled{};
void* NewTexture();
void* Simulate(std::string_view name, void* self, void** args, void** exception, bool& known);
}
void* BE_CALL Object(void*, const void* type) {
    if (light_test::enabled && type==&light_test::textureClass) return light_test::NewTexture();
    if (type!=&weakType) fault=true;
    return &weakSlots.emplace_back();
}

void* Simulate(const BE_MethodDescriptorV1& d, void* self, void** args, bool& known) {
    std::string_view name=d.method_name;
    known=true;
    if (name=="get_frameCount") return &frame;
    if (name=="get_realtimeSinceStartupAsDouble") return &seconds;
    if (name==".ctor") { *static_cast<void**>(self)=args[0]; return nullptr; }
    if (name=="get_Target") return *static_cast<void**>(self);
    if (name=="DoesObjectWithInstanceIDExist") {
        const int id = *static_cast<int*>(args[0]);
        return freed && (id!=6 || !skipped) ? &no : &alive;
    }
    if (name=="FindObjectFromInstanceID") {
        const int id=*static_cast<int*>(args[0]);
        if (freed) return nullptr;
        if (id==3) return &fabric;
        if (id==7) return &anchor;
        for (auto& j : joints) {
            if (id==j.joint) return &j.joint;
            if (id==j.tip) return &j.tip;
        }
        return nullptr;
    }
    if (name=="GetInstanceID") {
        static int id;
        id=self==&original ? 1 : self==&candidate ? 2 : self==&fabric ? 3 :
            self==&anchor ? 7 : self==&mat ? 5 : self==&tex ? 6 : 0;
        for (auto& j : joints) if (self==&j.joint || self==&j.tip) return self;
        return &id;
    }
    if (name=="GetType") {
        if (self==&fabric) return &clothType;
        if (self==&anchor) return &transformType;
        for (auto& j : joints) if (self==&j.joint || self==&j.tip) return &transformType;
    }
    if (name=="get_name" && self==&fabric) return const_cast<std::string*>(&group->host);
    if (name=="get_sharedMaterials") return &materialArray;
    if (name=="GetTexture") return &tex;
    if (name=="get_bones") return &array;
    if (name=="GetValue") {
        if (self!=&array) return &mat;
        for (size_t i=0;i<joints.size();++i)
            if (*static_cast<int*>(args[0])==group->probes[i].slot) return &joints[i].joint;
        fault=true;
        return nullptr;
    }
    if (name=="FindObjectsOfTypeAll") return nullptr;
    if (name=="get_transform" && self==&fabric) return &fabric;
    if (name=="get_parent" && self==&fabric) return &candidate;
    if (name=="Find" && self==&candidate) {
        const auto& path=*static_cast<std::string*>(args[0]);
        for (size_t i=0;i<joints.size();++i) {
            const auto& p=group->probes[i];
            if (path==p.bone) return &joints[i].joint;
            if (path==p.anchor) return &anchor;
            if (path==p.tip) return &joints[i].tip;
            if (path==p.renderer) return &candidate;
        }
    }
    if (name=="get_position") {
        static std::array<float,3> point;
        point={torso+(self==&joints.front().tip ? offset : 0.f),-.02f,0.f};
        return &point;
    }
    if (name=="get_rotation") return &q;
    if (name=="InverseTransformPoint") {
        if (self!=&anchor) fault=true;
        static std::array<float,3> point;
        point=*static_cast<std::array<float,3>*>(args[0]);
        point[0]-=torso;
        return &point;
    }
    if (name=="get_Process") return &fabric;
    if (name=="get_TeamId") return &solverTeam;
    if (name=="get_isActiveAndEnabled" || name=="IsRunning") return &alive;
    if (name=="IsSkipWriting") return &skipped;
    if (name=="IsLodCulled" || name=="IsDistanceCullingInvisible" || name=="IsCameraCullingInvisible") return &no;
    if (name=="get_localRotation") { ++boneReads; return &q; }
    if (name=="get_localPosition") return &pt;
    if (name=="UnloadUnusedAssets") { ++sweeps; return &job; }
    if (name=="RefCount") return &proxyRefs;
    if (name=="get_isWaitAssetUnloading") return &queuedByGame;
    known=false;
    return nullptr;
}

void __fastcall Delivered(void* self, void* value, void* info) {
    auto& receiver = *static_cast<Proxy*>(self);
    if (info != &marker || (value == &candidate && (!roots.contains(2) || (!monitoring && roots.size()!=2)))) fault = true;
    receiver.stored = mode == Mode::Ignore ? &original : value;
    ++receiver.calls;
}
void BE_CALL Log(void*, const char*, const char* line) { messages.emplace_back(line); }
bool Logged(std::string_view s) {
    return std::any_of(messages.begin(), messages.end(), [&](auto& row) { return row.find(s)!=row.npos; });
}
BE_Result BE_CALL Resolve(void*, const BE_MethodDescriptorV1* desc, BE_ResolvedMethodV1* out) {
    *out={desc, const_cast<BE_MethodDescriptorV1*>(desc)};
    return BE_Result_Ok;
}
BE_Result BE_CALL Class(void*, const char*, const char*, const char* label, BE_ResolvedClassV1* out) {
    std::string_view name = label;
    void* type = name == "WeakReference" ? &weakType : name == "Transform" ? &transformType : name == "GameObject" ? &gameType : name == "SkinnedMeshRenderer" ? &rendererType : &clothType;
    if (name=="Texture2D") type=&light_test::textureClass;
    *out={type, type, type};
    return BE_Result_Ok;
}
BE_Result BE_CALL Field(void*, const BE_FieldDescriptorV1* field, BE_ResolvedFieldV1* out) {
    if (std::string_view(field->class_name)=="MagicaManager") {
        if (std::string_view(field->field_name)=="UseAnimatorTransform") return BE_Result_NotFound;
        *out={std::string_view(field->field_name)=="EnableTick" ? &alive : &no,0};
        return BE_Result_Ok;
    }
    if (std::string_view(field->field_name)!="m_asset" || std::string_view(field->class_name)!="BundleLoader.AssetProxy")
        return BE_Result_NotFound;
    *out={&marker, 0};
    return BE_Result_Ok;
}
void* BE_CALL Read(void*, const void* field, void* self) {
    if (!self && (field==&alive || field==&no)) return const_cast<void*>(field);
    if (field!=&marker || (!monitoring && roots.size()!=2)) fault=true;
    return static_cast<Proxy*>(self)->stored;
}
BE_Result BE_CALL Install(void*, const char*, void* target, void* hook, void** next) {
    auto* desc = static_cast<BE_MethodDescriptorV1*>(target);
    const std::string_view name = desc->method_name;
    if (monitoring && name=="OnAfterLateUpdate") {
        late=reinterpret_cast<Tick>(hook);
        *next=reinterpret_cast<void*>(&EndCloth);
        return BE_Result_Ok;
    }
    if (monitoring && name=="AfterRenderring") {
        rendered=reinterpret_cast<Tick>(hook);
        *next=reinterpret_cast<void*>(&EndRender);
        return BE_Result_Ok;
    }
    if (monitoring && name=="SendWillRenderCanvases") {
        canvas=reinterpret_cast<StaticTick>(hook);
        *next=reinterpret_cast<void*>(&EndCanvas);
        return BE_Result_Ok;
    }
    if (monitoring && (name=="Update" || name=="OnEnable" || name=="OnApplicationQuit")) {
        (name=="Update" ? tick : name=="OnEnable" ? onEnable : quit)=reinterpret_cast<Tick>(hook);
        *next=reinterpret_cast<void*>(&Step);
        return BE_Result_Ok;
    }
    if (std::string_view(desc->method_name)!="_FinishWithAsset" ||
        std::string_view(desc->class_name)!="BundleLoader.AssetProxy" || finish) return BE_Result_InvalidArgument;
    finish = reinterpret_cast<FinishFn>(hook);
    *next = reinterpret_cast<void*>(&Delivered);
    return BE_Result_Ok;
}
uint32_t BE_CALL Hold(void*, void* obj, int pin) {
    if (mode==Mode::NoRoot && obj==&candidate) return 0;
    const auto id = pin ? uint32_t(nextHandle++) : obj==&archive ? 1u : 2u;
    if (!roots.emplace(id).second) fault=true;
    return id;
}
void BE_CALL Free(void*, uint32_t id) { if (!roots.erase(id)) fault=true; }
BE_Result BE_CALL Release(void*, const char*) { ++removed; return BE_Result_Ok; }
void* BE_CALL String(void*, const char* str) {
    pool.emplace_back(str);
    return &pool.back();
}
int BE_CALL Copy(void*, const void* ptr, char* dest, size_t capacity) {
    const auto& text = *static_cast<const std::string*>(ptr);
    if (text.size() >= capacity) return 0;
    memcpy(dest, text.c_str(), text.size()+1);
    return int(text.size());
}
void* BE_CALL Unbox(void*, void* value) { return value; }
void* BE_CALL Invoke(void*, const void* ptr, void* self, void** args, void** exception) {
    auto* desc=static_cast<const BE_MethodDescriptorV1*>(ptr);
    std::string_view name = desc->method_name;
    if (light_test::enabled) {
        bool known{};
        void* result=light_test::Simulate(name,self,args,exception,known);
        if (known) return result;
    }
    if (monitoring) {
        bool known = false;
        void* result = Simulate(*desc,self,args,known);
        if (known) return result;
    }
    if (name=="LoadFromFile") {
        ++opens;
        if (*static_cast<std::string*>(args[0])!=route->filename) fault=true;
        if (mode==Mode::OpenError) { *exception=&marker; return nullptr; }
        if (mode==Mode::Reenter) {
            Proxy inner;
            finish(&inner,&original,&marker);
            if (inner.calls!=1 || inner.stored!=&original) fault=true;
            ++nested;
        }
        return &archive;
    }
    if (name=="LoadAsset") {
        if (self!=&archive || !roots.contains(1) || args[1]!=&gameType) fault=true;
        if (std::string_view(desc->parameter_types)=="System.Int64|System.Type") {
            if (*static_cast<int64_t*>(args[0])!=route->assetId) fault=true;
            if (mode==Mode::PathOnly) return nullptr;
        } else {
            ++byPath;
            if (*static_cast<std::string*>(args[0])!=route->assetPath) fault=true;
        }
        if (mode==Mode::Missing) return nullptr;
        if (mode==Mode::Alias) return &original;
        return &candidate;
    }
    if (name=="Unload") {
        if (self!=&archive) fault=true;
        ++unloads;
        if (*static_cast<bool*>(args[0])) ++discarded;
        return nullptr;
    }
    if (name=="CurrentThreadIsMainThread") return &onMain;
    if (name=="op_Implicit") return &alive;
    if (name=="GetType") return self==&sprite ? &otherType : &gameType;
    if (self!=&original && self!=&candidate) { fault=true; return nullptr; }
    auto& model = *static_cast<Model*>(self);
    if (name=="get_name") return &model.name;
    if (name=="get_vertexCount") return &model.vertices;
    if (name=="Find") {
        if (mode==Mode::NoProbe) return nullptr;
        const auto& path = *static_cast<const std::string*>(args[0]);
        if (path!=route->probe && (route->physics.empty() || path!=route->physics)) return nullptr;
    }
    if (name=="GetComponent" && args[0]!=&rendererType && args[0]!=&clothType) return nullptr;
    return self;
}

void Check(void* incoming, void* expected, Mode scenario=Mode::Normal) {
    mode=scenario;
    Proxy receiver;
    finish(&receiver,incoming,&marker);
    Require(receiver.calls==1 && receiver.stored==expected, "Wrong delivery or completion count");
    Require(roots.empty() && !fault, "Temporary references or invocation arguments incorrect");
}

void TestRetirement(const BE_ModuleApiV1* api, BE_HostApiV1& host, const Catalog& catalog) {
    const auto it=std::max_element(catalog.entries.begin(),catalog.entries.end(),[](const Entry& a, const Entry& b){
        return a.cloths.size() < b.cloths.size();
    });
    if (it==catalog.entries.end() || it->cloths.empty()) return;
    group=&*std::max_element(it->cloths.begin(),it->cloths.end(),[](const auto& a,const auto& b){
        return a.probes.size() < b.probes.size();
    });
    Require(!it->assets.empty() && !group->probes.empty(), "Missing physical test data");
    for (int n=0;n<int(group->probes.size());++n) joints.push_back({100+n*2,101+n*2});
    route=&*it;
    original={route->name,route->originalVertices};
    candidate={route->name,route->vertices};
    finish=nullptr;
    monitoring=true;
    host.object_new=Object;
    Require(api->initialize(&host)==BE_Result_Ok && tick && onEnable && quit && finish && late && rendered && canvas,
            "Lifecycle hook failure");
    Proxy first, second;
    const auto previousOpens=opens;
    finish(&first,&original,&marker);
    finish(&second,&original,&marker);
    Require(first.stored==&candidate && second.stored==&candidate && opens==previousOpens+1 &&
            Logged("shared active prefab") && roots.size()==2, "Live proxy reuse failed");
    onEnable(&fabric,&marker);
    const auto update=[](double delta){
        seconds+=delta;
        ++frame;
        torso+=1.f;
        offset=0;
        tick(&marker,&marker);
        late(&marker,&marker);
        canvas(&marker);
        canvas(&marker); // multiple canvases in the same frame
        rendered(&marker,&marker);
    };
    update(.25);
    q[3]=-1;
    targetTip=.006f; // first chain only, after Update
    update(.25);
    Require(Logged("team=17 running=1") && Logged("cloth solver tick=1 cross-frame=0 animator-transform=-1") &&
            !Logged("cloth motion"),"Solver status or reporting interval incorrect");
    pt[0]=.012f;
    update(.25);
    Require(lateCalls==3 && renderCalls==3 && canvasCalls==6 && boneReads==int(joints.size())*12,
            "Lost original callbacks or over-sampled a phase");
    ++frame;
    const int beforeLate=boneReads;
    rendered(&marker,&marker);
    Require(boneReads==beforeLate && renderCalls==4,"Late duplicate did not pass through cleanly");
    update(4.25);
    for (size_t i=0;i<group->probes.size();++i) {
        const auto& p=group->probes[i];
        const auto tag="slot="+std::to_string(p.slot)+" bound=1";
        const auto line=std::find_if(messages.begin(),messages.end(),[&](const auto& s) {
            return s.find("cloth motion")!=s.npos && s.find(tag)!=s.npos;
        });
        Require(line!=messages.end() && line->find("update[moved=1/2 joint-deg=0.000 local-mm=12.000")!=line->npos,
                "Joint translation or quaternion sign incorrect");
        if (!p.tip.empty()) {
            Require(line->find("local-mm=12.000 tip=0/2")!=line->npos &&
                    line->find(i==0 ? "tip=1/2 tip-mm=6.000" : "tip=0/2 tip-mm=0.000")!=line->npos &&
                    line->find(i==0 ? "vs-update[deg=0.000 tip-mm=6.000 n=3]" :
                                       "vs-update[deg=0.000 tip-mm=0.000 n=3]")!=line->npos &&
                    line->find("rendered[moved=1/2")!=line->npos, "Missed late motion or mixed two chains");
        }
    }
    const int reads=boneReads;
    const auto previousReports=std::count_if(messages.begin(),messages.end(),[](const auto& line){
        return line.starts_with("cloth motion ");
    });
    skipped=true;
    first.stored=nullptr;
    update(3.);
    Require(reads==boneReads && sweeps==0 && roots.size()==1 && Logged("skip-write=1"),
            "Wrote through suspension or retired a shared model");
    Require(std::count_if(messages.begin(),messages.end(),[](const auto& line){
        return line.starts_with("cloth motion ");
    })==previousReports+int(joints.size()),"Partial motion window missing on suspension");
    proxyRefs=0;
    queuedByGame=true;
    update(1.);
    Require(Logged("refs=0 queued=1") && !Logged("retired ") && roots.size()==1,
            "An enqueued asset still belongs to the game");
    proxyRefs=1;
    queuedByGame=false;
    update(1.);
    Require(Logged("refs=1 queued=0") && !Logged("retired "),"Cancelled game unload was not respected");
    second.stored=&original;
    update(.75);
    Require(Logged("retired ") && roots.empty() && sweeps==0, "Proxy release not detected");
    update(3.);
    update(30.);
    Require(!sweeps && roots.empty() && !Logged("observed-assets=0") && Logged("reclaim=game-only"),
            "Module initiated a sweep or reported release while the game retained a pool");
    freed=true;
    update(3.);
    Require(Logged("game release observed") &&
            Logged("materials=0 textures=1") && Logged("cloth released") &&
            roots.empty() && !Logged("observed-assets=0"), "Pooled texture misreported");
    skipped=false;
    update(5.);
    Require(Logged("observed-assets=0") && sweeps==0, "Delayed natural release missed");
    freed=false;
    finish(&first,&original,&marker);
    Require(opens==previousOpens+2 && roots.size()==1, "Reused a retired prefab");
    quit(&marker,&marker);
    api->shutdown();
    Require(roots.empty() && !fault && removed==2 && probes>2, "Shutdown retained handles or invalid host call");
}

#include "prefab_lab_light.inc"

void Test(const fs::path& library) {
    BE_HostApiV1 host{};
    host.abi_version = BETTER_ENDFIELD_NEXT_MODULE_ABI_V1;
    host.log=Log; host.resolve_method=Resolve; host.resolve_class=Class;
    host.string_new=String; host.copy_managed_string=Copy; host.object_unbox=Unbox;
    host.runtime_invoke=Invoke; host.create_hook=Install; host.release_module_hooks=Release;
    host.gchandle_new=Hold; host.gchandle_free=Free; host.resolve_field=Field; host.field_get_value_object=Read;
    auto dll=LoadLibraryExW(library.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    Require(dll!=nullptr, "DLL failed to load");
    auto get=reinterpret_cast<BE_GetModuleApiV1Fn>(GetProcAddress(dll,"BetterEndfieldNext_GetModuleApiV1"));
    Require(get && get()->descriptor.module_id==std::string_view("betterendfieldnext.prefab_lab"), "Module API mismatch");
    auto api=get();
    Catalog catalog;
    catalog.Read(library.parent_path().parent_path() / L"PrefabLab");
    if (catalog.entries.front().light) {
        light_test::Run(api,host,catalog);
        FreeLibrary(dll);
        return;
    }
    Require(api->initialize(&host)==BE_Result_Ok && finish && Logged("memory-swap v5 ready"), "Initialization failed");
    Check(nullptr,nullptr);
    Check(&sprite,&sprite);
    for (const auto& entry : catalog.entries) {
        route=&entry;
        original={entry.name, entry.originalVertices};
        candidate={entry.name, entry.vertices};
        const int starts=opens, closed=unloads, rejected=discarded;
        // A direct delivery must work without observing any earlier bundle loads.
        Check(&original,&candidate);
        Require(Logged("source "+entry.name+" vertices="+std::to_string(entry.originalVertices)) &&
                Logged("candidate "+entry.name+" vertices="+std::to_string(entry.vertices)) &&
                Logged("handoff "+entry.name+" stored=replacement"), "Delivery witness missing");
        if (!entry.physics.empty()) Require(Logged("cloth-component=present"), "Physics witness missed");
        original.name=entry.name+"_other";
        Check(&original,&original);
        original.name=entry.name;
        onMain=false;
        Check(&original,&original);
        onMain=true;
        Require(opens==starts+1 && unloads==closed+1 && rejected==discarded, "Unexpected archive I/O");
        original.name=entry.name+"(Clone)";
        Check(&original,&candidate);
        original.name=entry.name;
        ++original.vertices;
        Check(&original,&candidate);
        --original.vertices;
        Check(&original,&candidate,Mode::NoProbe);
        Require(Logged("candidate "+entry.name+" vertices=-1"), "Missing probe not reported");
        Check(&original,&original,Mode::OpenError);
        Check(&original,&original,Mode::Missing);
        Check(&original,&original,Mode::NoRoot);
        ++candidate.vertices;
        Check(&original,&candidate);
        --candidate.vertices;
        candidate.name="wrong_model";
        Check(&original,&original);
        candidate.name=entry.name;
        Require(discarded==rejected+3, "Failed private objects were not released");
        Check(&original,&original,Mode::Alias);
        Check(&original,&candidate,Mode::PathOnly);
        Check(&original,&candidate,Mode::Reenter);
        Check(&original,&original,Mode::Ignore);
        Require(Logged("handoff "+entry.name+" stored=original"), "Game refusal was not detected");
        Require(opens-starts==unloads-closed+1 && discarded==rejected+3,
                "Unexpected unload of the original or retained replacement");
    }
    const int count=int(catalog.entries.size());
    Require(nested==count && byPath==count*2 && Logged("reason=LoadFromFile-exception") &&
            Logged(" mismatch") && Logged("reason=prefab-root"), "Fallback or soft diagnostics not exercised");
    api->shutdown();
    const int before=opens;
    Check(&original,&original);
    Require(removed==1 && before==opens, "Shutdown forwarding failed");
    TestRetirement(api,host,catalog);
    std::cout<<"PASS standalone host: "<<count<<" memory swaps, proxy readback, misses, local fallback, reentry, per-chain phased motion, game-owned release and shutdown\n";
    FreeLibrary(dll);
}
}

BE_EXPORT void* BE_CALL il2cpp_resolve_icall(const char* label) {
    using namespace light_test;
    std::string_view method(label);
    if (method=="UnityEngine.Mesh::SetVertexBufferParamsFromPtr") return reinterpret_cast<void*>(VertexParams);
    if (method=="UnityEngine.Mesh::InternalSetVertexBufferData") return reinterpret_cast<void*>(VertexData);
    if (method=="UnityEngine.Mesh::SetIndexBufferParams") return reinterpret_cast<void*>(IndexParams);
    if (method=="UnityEngine.Mesh::InternalSetIndexBufferData") return reinterpret_cast<void*>(IndexData);
    if (method=="UnityEngine.Mesh::SetSubMesh_Injected") return reinterpret_cast<void*>(Section);
    if (method=="UnityEngine.Mesh::UploadMeshDataImpl") return reinterpret_cast<void*>(Upload);
    if (method=="UnityEngine.Mesh::GetVertexBufferStride") return reinterpret_cast<void*>(Stride);
    return nullptr;
}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc!=2) throw std::invalid_argument("Expected path to staged PrefabLab.dll");
        Test(std::filesystem::absolute(argv[1]));
        return 0;
    } catch(const std::exception& e) {
        for (const auto& line:messages) std::cerr<<line<<'\n';
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
