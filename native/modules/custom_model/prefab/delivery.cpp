#include "delivery.h"
#include "serialized_layout.h"
#include "../bem_package_reader.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <future>
#include <thread>
#endif

namespace BetterEndfieldNext::CustomModel::Prefab {
namespace {
namespace fs=std::filesystem;
using Json=nlohmann::json;
#if defined(_WIN32)
constexpr char Platform[]="windows-x64";
#else
constexpr char Platform[]="android-arm64";
#endif
constexpr char Core[]="UnityEngine.CoreModule.dll";
constexpr char Bundles[]="UnityEngine.AssetBundleModule.dll";
constexpr char Managed[]="mscorlib.dll";
const BE_HostApiV1* host{};
UploadHooks uploads;

void Log(const std::string& text) noexcept {
    if(host && host->log) host->log(host->context,"betterendfieldnext.custom_model",text.c_str());
}
void Require(bool ok,const std::string& reason) {
    if(!ok) throw std::runtime_error(reason);
}
std::string Utf8(const fs::path& path) {
    auto bytes=path.u8string();
    return {reinterpret_cast<const char*>(bytes.data()),bytes.size()};
}

struct Method {
    BE_MethodDescriptorV1 descriptor;
    BE_ResolvedMethodV1 found{};
    bool Resolve() {
        found={};
        if(host->resolve_method(host->context,&descriptor,&found)!=BE_Result_Ok) found={};
        return found.method_info!=nullptr;
    }
    template<class... T> void* Call(void* self,T... params) const {
        if(!found.method_info || sizeof...(T)!=descriptor.parameter_count) return nullptr;
        std::array<void*,sizeof...(T)> args{params...};
        void* exception{};
        void* result=host->runtime_invoke(host->context,found.method_info,self,args.data(),&exception);
        return exception ? nullptr : result;
    }
};
template<class... T> void* Invoke(const Method& m,void* self,T... params) {
    if(!m.found.method_info || sizeof...(T)!=m.descriptor.parameter_count)
        throw std::runtime_error(std::string("missing ")+m.descriptor.method_name);
    std::array<void*,sizeof...(T)> args{params...};
    void* exception{};
    void* result=host->runtime_invoke(host->context,m.found.method_info,self,args.data(),&exception);
    if(exception) throw std::runtime_error(std::string("call failed ")+m.descriptor.method_name);
    return result;
}
template<class T> bool Read(void* boxed,T& value) {
    const auto* ptr=boxed && host->object_unbox ?
        static_cast<const T*>(host->object_unbox(host->context,boxed)) : nullptr;
    if(ptr) value=*ptr;
    return ptr!=nullptr;
}
struct Held {
    void* value{};
    uint32_t handle{};
    Held()=default;
    Held(const Held&)=delete;
    Held& operator=(const Held&)=delete;
    Held(Held&& other) noexcept { std::swap(value,other.value); std::swap(handle,other.handle); }
    ~Held() { if(handle && host) host->gchandle_free(host->context,handle); }
    bool Pin(void* obj) {
        if(!obj || handle) return false;
        handle=host->gchandle_new(host->context,obj,0);
        if(handle) value=obj;
        return value!=nullptr;
    }
};

Method loadFile{{Bundles,"UnityEngine","AssetBundle","LoadFromFile","System.String","UnityEngine.AssetBundle",1}};
Method loadMemory{{Bundles,"UnityEngine","AssetBundle","LoadFromMemory","System.Byte[]","UnityEngine.AssetBundle",1}};
Method loadId{{Bundles,"UnityEngine","AssetBundle","LoadAsset","System.Int64|System.Type","UnityEngine.Object",2}};
Method loadPath{{Bundles,"UnityEngine","AssetBundle","LoadAsset","System.String|System.Type","UnityEngine.Object",2}};
Method unload{{Bundles,"UnityEngine","AssetBundle","Unload","System.Boolean","System.Void",1}};
Method arrayCreate{{Managed,"System","Array","CreateInstance","System.Type|System.Int32","System.Array",2}};
Method arrayCopy{{Managed,"System.Runtime.InteropServices","Marshal","Copy","System.IntPtr|System.Byte[]|System.Int32|System.Int32","System.Void",4}};
Method isAlive{{Core,"UnityEngine","Object","op_Implicit","UnityEngine.Object","System.Boolean",1}};
Method instanceId{{Core,"UnityEngine","Object","GetInstanceID",nullptr,"System.Int32",0}};
Method getRootName{{Core,"UnityEngine","Object","get_name",nullptr,"System.String",0}};
Method setRootName{{Core,"UnityEngine","Object","set_name","System.String","System.Void",1}};
Method objectType{{Managed,"System","Object","GetType",nullptr,"System.Type",0}};
BE_ResolvedClassV1 gameObject{}, byteType{};
bool ready{};
Layout::RenderHelper runtimeLayout=Layout::RenderHelper::Unknown;

Layout::RenderHelper ResolveRenderHelperLayout() {
    using Layout::RenderHelper;
    if (!host || !host->resolve_field) return RenderHelper::Unknown;
    const auto field=[](const char* name) {
        const BE_FieldDescriptorV1 desc{"Gameplay.Beyond.dll","Beyond.Gameplay.View","EntityRenderHelper",name,nullptr};
        BE_ResolvedFieldV1 out{};
        const auto result=host->resolve_field(host->context,&desc,&out);
        return result==BE_Result_Ok && !out.field_info ? BE_Result_NotReady : result;
    };
    if (field("vfxAssets")!=BE_Result_Ok || field("customRenderers")!=BE_Result_Ok ||
        field("childrenRenderHelperList")!=BE_Result_Ok) return RenderHelper::Unknown;
    const auto result=field("persistentAddictiveMaterials");
    if (result==BE_Result_Ok) return RenderHelper::PersistentMaterials;
    return result==BE_Result_NotFound ? RenderHelper::Original : RenderHelper::Unknown;
}

// Unity raises a fatal native signal on a mismatched array layout. Checking
// the result of LoadAsset or catching an IL2CPP exception would be too late.
void CheckLayout(Layout::RenderHelper stored,bool& mismatch) {
    if (stored==Layout::RenderHelper::Unknown || runtimeLayout==Layout::RenderHelper::Unknown ||
        stored==runtimeLayout) return;
    mismatch=true;
    throw std::runtime_error("EntityRenderHelper.persistentAddictiveMaterials layout differs; rebuild this prefab from current game files");
}

void CheckLayout(const fs::path& path,bool& mismatch) {
    if (runtimeLayout==Layout::RenderHelper::Unknown) return;
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    const auto size=file.tellg();
    if (size<=0) return;
    std::string buffer;
    CheckLayout(Layout::Inspect(static_cast<uint64_t>(size),[&](size_t start,size_t length)->std::string_view {
        buffer.resize(length);
        if (!file.seekg(static_cast<std::streamoff>(start)) ||
            !file.read(buffer.data(),static_cast<std::streamsize>(length))) return {};
        return buffer;
    }),mismatch);
}

bool Live(void* object) {
    if(!object) return false;
    bool valid{};
    return !Read(isAlive.Call(nullptr,object),valid) || valid;
}
int IdOf(void* object) {
    int id{};
    if(object) Read(instanceId.Call(object),id);
    return id;
}
bool SameObject(void* a,void* b) {
    if(!a || !b) return false;
    if(a==b) return true;
    const auto id=IdOf(a);
    return id && id==IdOf(b);
}
void* FromFile(const fs::path& path) {
    if(!loadFile.found.method_info) return nullptr;
    void* name=host->string_new(host->context,Utf8(path).c_str());
    return name ? loadFile.Call(nullptr,name) : nullptr;
}

// No user-supplied path becomes an installation destination. A compiled
// payload may be a ZIP member or a Zstd-compressed binary directory entry.
void* FromPayload(const EnabledMod& mod,uint32_t id,bool& mismatch) {
    const auto root=mod.package.parent_path()/".bem-cache"/mod.package.filename();
    const auto stamp=fs::last_write_time(mod.package);
    const auto size=fs::file_size(mod.package);
    const auto leaf=std::to_string(id)+"-"+std::to_string(size)+"-"+
                    std::to_string(static_cast<int64_t>(stamp.time_since_epoch().count()))+".ab";
    const auto path=root/leaf;
    std::error_code ec;
    const bool linked=fs::is_symlink(root.parent_path(),ec) || fs::is_symlink(root,ec);
    if(!linked && fs::is_regular_file(path,ec) && !fs::is_symlink(path,ec)) {
        CheckLayout(path,mismatch);
        if(void* cached=FromFile(path);Live(cached)) return cached;
    }
    BemPackageReader reader;
    std::vector<uint8_t> bytes;
    std::string error;
    // The registry has already accepted this package in runtime mode. Use
    // the same policy here. ReadAsset checks this payload's own extent, so
    // an unrelated invalid entry cannot suppress a working fallback.
    if(!reader.Open(mod.package,error,BemLoadMode::Runtime,mod.skip_validation) || !reader.ReadAsset(id,bytes,error))
        throw std::runtime_error(error);
    Require(fs::last_write_time(mod.package)==stamp && fs::file_size(mod.package)==size,
            "package changed during delivery");
    if (!bytes.empty() && runtimeLayout!=Layout::RenderHelper::Unknown)
        CheckLayout(Layout::Inspect(std::string_view(reinterpret_cast<const char*>(bytes.data()),bytes.size())),mismatch);
    if(loadMemory.found.method_info && byteType.type_object && arrayCreate.found.method_info && arrayCopy.found.method_info) {
        int n=static_cast<int>(bytes.size()),zero=0;
        Held array;
        if(array.Pin(arrayCreate.Call(nullptr,byteType.type_object,&n))) {
            void* src=bytes.data();
            try {
                Invoke(arrayCopy,nullptr,&src,array.value,&zero,&n);
                if(void* archive=loadMemory.Call(nullptr,array.value);Live(archive)) return archive;
            } catch(const std::exception&) { /* Stripped marshalling, fall through to file loading. */ }
        }
    }
    Require(loadFile.found.method_info,"no compatible AssetBundle loader");
    Require(!linked,"linked bundle cache directory");
    fs::create_directories(root);
    Require(!fs::is_symlink(root) && !fs::is_symlink(root.parent_path()),"linked bundle cache directory");
    const auto temp=root/(leaf+"."+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+".tmp");
    try {
        std::ofstream data(temp,std::ios::binary|std::ios::trunc);
        data.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
        data.close();
        Require(bool(data),"cannot write staged AssetBundle");
        fs::rename(temp,path,ec);
        if(ec) {
            Require(fs::is_regular_file(path) && !fs::is_symlink(path) && fs::file_size(path)==bytes.size(),
                    "cannot publish staged AssetBundle");
            fs::remove(temp,ec);
        }
    } catch(...) { fs::remove(temp,ec); throw; }
    std::vector<uint8_t>().swap(bytes);
    return FromFile(path);
}

bool MatchesPlatform(const Json& row) {
    if(auto p=row.find("platform");p!=row.end() && *p!=Platform) return false;
    auto platforms=row.find("platforms");
    return platforms==row.end() || (platforms->is_array() &&
        std::find(platforms->begin(),platforms->end(),Platform)!=platforms->end());
}
bool MatchesTarget(const Json& row,const EnabledMod& mod,std::string_view name) {
    const auto target=row.find("target");
    if(target==row.end() || !target->is_string() || !MatchesPlatform(row)) return false;
    const auto& value=target->get_ref<const std::string&>();
    const bool world=mod.adapter->world_resource && name==mod.adapter->world_resource;
    const bool ui=mod.adapter->ui_resource && name==mod.adapter->ui_resource;
    if(mod.adapter->explicit_resource)
        return (world || ui || name==mod.resource_id) && (value==name || value==mod.resource_id);
    return value==name || (value=="world" && world) || (value=="ui" && ui);
}
const Json* MatchingBundle(const Json& entry,const EnabledMod& mod,std::string_view name) {
    const auto bundle=entry.find("bundle");
    if(bundle==entry.end() || !bundle->is_object() || !MatchesTarget(entry,mod,name) ||
       !MatchesPlatform(*bundle)) return nullptr;
    const auto id=bundle->find("payload");
    if(id==bundle->end() || !id->is_number_unsigned() || id->get<uint64_t>()>UINT32_MAX) return nullptr;
    const auto path=bundle->find("asset_path");
    const auto assetId=bundle->find("asset_id");
    if((path==bundle->end() || !path->is_string() || path->get_ref<const std::string&>().empty()) &&
       (assetId==bundle->end() || !assetId->is_number_integer() || *assetId==0)) return nullptr;
    return &*bundle;
}

#if defined(_WIN32)
#include "delivery_light.inc"
#endif

bool Resolve() {
    if(ready) return true;
    if(!host || !host->resolve_method || !host->resolve_class || !host->string_new ||
       !host->runtime_invoke || !host->gchandle_new || !host->gchandle_free) return false;
    gameObject={}; byteType={};
    if(host->resolve_class(host->context,Core,"UnityEngine","GameObject",&gameObject)!=BE_Result_Ok ||
       !gameObject.type_object || !unload.Resolve()) return false;
    host->resolve_class(host->context,Managed,"System","Byte",&byteType);
    for(auto* m:{&isAlive,&instanceId,&getRootName,&setRootName,&objectType,&loadFile,&loadMemory,&loadId,&loadPath,&arrayCreate,&arrayCopy})
        m->Resolve();
    ready=(loadFile.found.method_info || loadMemory.found.method_info) &&
          (loadId.found.method_info || loadPath.found.method_info);
    if (ready) runtimeLayout=ResolveRenderHelperLayout();
    return ready;
}
} // namespace

struct Transfer::State {
    Held owner,asset;
    bool committed{},aliased{},bind_model{};
#if defined(_WIN32)
    light::Created textures;
    std::optional<BemPocData> bindings;
    std::vector<DriverTarget> targets;
#endif
    ~State() {
        if(owner.value && host) {
            bool discard=!committed && !aliased;
            unload.Call(owner.value,&discard);
        }
    }
    void Load(void* archive,void* original,const Json& row,std::string_view resource) {
        Require(Live(archive),"AssetBundle open failed");
        if(!owner.Pin(archive)) {
            bool discard=true;
            unload.Call(archive,&discard);
            throw std::runtime_error("AssetBundle root unavailable");
        }
        void* object=nullptr;
        auto id=row.value("asset_id",int64_t{});
        if(id && loadId.found.method_info) object=loadId.Call(archive,&id,gameObject.type_object);
        if(!object && loadPath.found.method_info) {
            const auto path=row.value("asset_path","");
            if(!path.empty() && path.find('\0')==path.npos)
                if(void* key=host->string_new(host->context,path.c_str()))
                    object=loadPath.Call(archive,key,gameObject.type_object);
        }
        aliased=SameObject(object,original);
        Require(!aliased && Live(object) && asset.Pin(object),"private GameObject unavailable");
        if(void* type=objectType.Call(object)) Require(type==gameObject.type_object,"unexpected asset class");
        // Instantiate appends "(Clone)" to the root name. Runtime geometry,
        // driver and owner lookups all expect the requested resource prefix,
        // even when the author's bundle uses an unrelated asset path.
        if (!getRootName.found.method_info || !host->copy_managed_string) return;
        std::string text(resource.size()+2,'\0'); // distinguish a truncated longer name
        const auto matches=[&] {
            auto* label=getRootName.Call(object);
            const int n=label?host->copy_managed_string(host->context,label,text.data(),text.size()):0;
            return n>0 && size_t(n)==resource.size() && text.compare(0,resource.size(),resource)==0;
        };
        if (matches()) return;
        // Never write through another managed wrapper for the game's object.
        const int candidateId=IdOf(object),originalId=IdOf(original);
        aliased=!candidateId || !originalId || candidateId==originalId;
        Require(!aliased,"unconfirmed private GameObject identity");
        auto* label=host->string_new(host->context,std::string(resource).c_str());
        Require(label,"private GameObject name unavailable");
        Invoke(setRootName,object,label);
        Require(matches(),"private GameObject name did not match requested resource");
    }
};

void Initialize(const BE_HostApiV1* api,UploadHooks hooks) {
    Shutdown();
    host=api;
    uploads=hooks;
}
void ForgetRoot(int32_t instanceId) noexcept {
#if defined(_WIN32)
    if(instanceId) std::erase_if(light::peers,[&](const auto& pair) { return pair.second.root==instanceId; });
#else
    (void)instanceId;
#endif
}
void Shutdown() {
#if defined(_WIN32)
    light::Reset();
#endif
    ready=false;
    runtimeLayout=Layout::RenderHelper::Unknown;
    uploads={};
    host=nullptr;
}
bool HasRoute(const EnabledMod& mod,std::string_view resource) noexcept {
    if (!mod.UsesPrefab() || resource.empty()) return false;
    try {
        const auto name=ResourceBaseName(resource);
        if (!mod.prefab_plan_json.empty()) {
            const auto plan=Json::parse(mod.prefab_plan_json,nullptr,false);
            if (auto entries=plan.find("entries");entries!=plan.end() && entries->is_array())
                for (const auto& entry:*entries) if(MatchingBundle(entry,mod,name)) return true;
        }
#if defined(_WIN32)
        if (!mod.prefab_cache.empty()) return light::FindEntry(mod,name).has_value();
#endif
    } catch (...) { /* Unavailable cache: normal model delivery remains active. */ }
    return false;
}

Transfer::Transfer() noexcept=default;
Transfer::~Transfer()=default;
bool Transfer::BindModel() const noexcept {return state_ && state_->bind_model;}
std::vector<DriverTarget> Transfer::TakeTargets() noexcept {
#if defined(_WIN32)
    if (state_) return std::move(state_->targets);
#endif
    return {};
}
const BemPocData* Transfer::Bindings() const noexcept {
#if defined(_WIN32)
    if(state_ && state_->bindings) return &*state_->bindings;
#endif
    return nullptr;
}
void Transfer::Commit() noexcept {
    if(!state_ || state_->committed) return;
    state_->committed=true;
#if defined(_WIN32)
    state_->textures.Commit();
#endif
}

void* Transfer::Prepare(void* original,const EnabledMod& mod,std::string_view resource,bool fastLoading,
        Pass pass,bool deferCache) noexcept {
    if(state_ || !original || !mod.UsesPrefab() || resource.empty()) return nullptr;
    try {
        if(!Resolve()) return nullptr;
        const auto name=ResourceBaseName(resource);
        auto plan=mod.prefab_plan_json.empty()?Json():Json::parse(mod.prefab_plan_json,nullptr,false);
        auto entries=plan.find("entries");
        auto prebuilt=[&](bool first) {
            if(entries==plan.end() || !entries->is_array()) return false;
            for(const auto& entry:*entries) {
                const auto* bundle=MatchingBundle(entry,mod,name);
                if(!bundle) continue;
                try {
                    const auto priority=bundle->find("priority");
                    const bool localFirst=priority!=bundle->end() && priority->is_number() && priority->get<double>()<0;
                    if(localFirst==first) continue;
                    auto tx=std::make_unique<State>();
                    tx->Load(FromPayload(mod,bundle->at("payload").get<uint32_t>(),layout_mismatch_),original,*bundle,name);
                    tx->bind_model=bundle->contains("bind_model") && bundle->at("bind_model")==true;
                    state_=std::move(tx);
                    return true;
                } catch(const std::exception& e) {
                    Log("BEM precompiled "+std::string(name)+": "+e.what());
                }
            }
            return false;
        };
        if(pass!=Pass::AfterLocal && prebuilt(true)) return state_->asset.value;
#if defined(_WIN32)
        if((pass==Pass::All || (pass==Pass::AfterLocal)==deferCache) && !mod.prefab_cache.empty()) try {
            auto selected=light::FindEntry(mod,name);
            if(selected) {
                CheckLayout(selected->path,layout_mismatch_);
                auto tx=std::make_unique<State>();
                tx->Load(FromFile(selected->path),original,selected->row,name);
                if(selected->row.contains("light"))
                    light::Bind(mod,name,selected->row.at("light"),tx->asset.value,original,
                                tx->textures,tx->bindings.emplace(),tx->targets,fastLoading);
                Require(light::CurrentGeneration(mod),"cache generation changed during delivery");
                state_=std::move(tx);
                return state_->asset.value;
            }
        } catch(const std::exception& e) {
            Log("BEM assembled "+std::string(name)+": "+e.what());
        }
#else
        (void)fastLoading;(void)deferCache;
#endif
        if(pass!=Pass::BeforeLocal && prebuilt(false)) return state_->asset.value;
    } catch(...) { /* The original delivery remains available. */ }
    return nullptr;
}
} // namespace BetterEndfieldNext::CustomModel::Prefab
