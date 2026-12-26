// Fill the new, private asset before AssetProxy can publish it. The existing
// game prefab is never edited. Use the production BEM selection and decoder.
namespace light {
using namespace BetterEndfieldNext::CustomModel;
BE_ResolvedClassV1 textureType{};
Method sections{{Core,"UnityEngine","Mesh","set_subMeshCount","System.Int32","System.Void",1}};
Method indexCount{{Core,"UnityEngine","Mesh","GetIndexCount","System.Int32","System.UInt32",1}};
Method getPoses{{Core,"UnityEngine","Mesh","get_bindposes",nullptr,"UnityEngine.Matrix4x4[]",0}};
Method setPoses{{Core,"UnityEngine","Mesh","set_bindposes","UnityEngine.Matrix4x4[]","System.Void",1}};
Method skin{{Core,"UnityEngine","Mesh","HasBoneWeights",nullptr,"System.Boolean",0}};
Method bounds{{Core,"UnityEngine","Mesh","RecalculateBounds",nullptr,"System.Void",0}};
Method markModified{{Core,"UnityEngine","Mesh","MarkModified",nullptr,"System.Void",0}};
Method create{{Core,"UnityEngine","Texture2D",".ctor",
    "System.Int32|System.Int32|UnityEngine.TextureFormat|System.Int32|System.Boolean","System.Void",5}};
Method loadRaw{{Core,"UnityEngine","Texture2D","LoadRawTextureData","System.IntPtr|System.Int32","System.Void",2}};
Method apply{{Core,"UnityEngine","Texture2D","Apply","System.Boolean|System.Boolean","System.Void",2}};
Method width{{Core,"UnityEngine","Texture","get_width",nullptr,"System.Int32",0}};
Method height{{Core,"UnityEngine","Texture","get_height",nullptr,"System.Int32",0}};
Method levels{{Core,"UnityEngine","Texture","get_mipmapCount",nullptr,"System.Int32",0}};
Method format{{Core,"UnityEngine","Texture2D","get_format",nullptr,"UnityEngine.TextureFormat",0}};
Method ignoreLimit{{Core,"UnityEngine","Texture2D","set_ignoreMipmapLimit","System.Boolean","System.Void",1}};
Method nativePtr{{Core,"UnityEngine","Texture","GetNativeTexturePtr",nullptr,"System.IntPtr",0}};
Method filter{{Core,"UnityEngine","Texture","set_filterMode",nullptr,"System.Void",1}};
Method wrapU{{Core,"UnityEngine","Texture","set_wrapModeU",nullptr,"System.Void",1}};
Method wrapV{{Core,"UnityEngine","Texture","set_wrapModeV",nullptr,"System.Void",1}};
Method wrapW{{Core,"UnityEngine","Texture","set_wrapModeW",nullptr,"System.Void",1}};
Method aniso{{Core,"UnityEngine","Texture","set_anisoLevel","System.Int32","System.Void",1}};
Method bias{{Core,"UnityEngine","Texture","set_mipMapBias","System.Single","System.Void",1}};
Method rename{{Core,"UnityEngine","Object","set_name","System.String","System.Void",1}};
Method destroy{{Core,"UnityEngine","Object","Destroy","UnityEngine.Object","System.Void",1}};
Method setTexture{{Core,"UnityEngine","Material","SetTexture","System.String|UnityEngine.Texture","System.Void",2}};
Method propertyId{{Core,"UnityEngine","Shader","PropertyToID","System.String","System.Int32",1}};
Method setById{{Core,"UnityEngine","Material","SetTexture","System.Int32|UnityEngine.Texture","System.Void",2}};

// The managed Mesh buffer setters can be stripped. Use the same named,
// typed Unity engine calls as the desktop custom-model uploader.
struct MeshApi {
    void (*vertexParams)(void*,int,const void*,int){};
    void (*vertexData)(void*,int,const void*,int,int,int,int,int){};
    void (*indexParams)(void*,int,int){};
    void (*indexData)(void*,const void*,int,int,int,int,int){};
    void (*section)(void*,int,const void*,int){};
    void (*upload)(void*,bool){};
    int (*stride)(void*,int){};

    bool Resolve() {
        using Resolver=void* (*)(const char*);
        auto module=GetModuleHandleW(L"GameAssembly.dll");
        // The isolated host supplies its Unity stand-ins in the main image.
        auto resolve=reinterpret_cast<Resolver>(GetProcAddress(module ? module : GetModuleHandleW(nullptr),
                                                               "il2cpp_resolve_icall"));
        if (!resolve) return false;
        __try {
            vertexParams=reinterpret_cast<decltype(vertexParams)>(resolve("UnityEngine.Mesh::SetVertexBufferParamsFromPtr"));
            vertexData=reinterpret_cast<decltype(vertexData)>(resolve("UnityEngine.Mesh::InternalSetVertexBufferData"));
            indexParams=reinterpret_cast<decltype(indexParams)>(resolve("UnityEngine.Mesh::SetIndexBufferParams"));
            indexData=reinterpret_cast<decltype(indexData)>(resolve("UnityEngine.Mesh::InternalSetIndexBufferData"));
            section=reinterpret_cast<decltype(section)>(resolve("UnityEngine.Mesh::SetSubMesh_Injected"));
            upload=reinterpret_cast<decltype(upload)>(resolve("UnityEngine.Mesh::UploadMeshDataImpl"));
            stride=reinterpret_cast<decltype(stride)>(resolve("UnityEngine.Mesh::GetVertexBufferStride"));
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
        return vertexParams && vertexData && indexParams && indexData && section && upload && stride;
    }

    int Stride(void* obj,int stream) const {
        __try { return stride(obj,stream); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
    }
};
MeshApi meshApi;
bool buffersReady{};

template<class Fn, class... Args> bool Write(Fn fn, Args... args) {
    __try { fn(args...); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void Resolve() {
    textureType = {};
    host->resolve_class(host->context, Core, "UnityEngine", "Texture2D", &textureType);
    meshApi={};
    buffersReady=meshApi.Resolve();
    Log(buffersReady ? "light mesh engine ready" : "light mesh entry unavailable");
    for (auto* m : {&sections,&indexCount,&getPoses,&setPoses,&skin,&bounds,&markModified,
                    &create,&loadRaw,&apply,&width,&height,&levels,&format,
                    &ignoreLimit,&nativePtr,&filter,&wrapU,&wrapV,&wrapW,&aniso,&bias,&rename,&destroy,&setTexture,
                    &propertyId,&setById,&watch::getMaterials,&watch::arrayGet,&watch::getTexture,&watch::arrayLength})
        if (!m->Resolve()) Log(std::string("light method unavailable ") + m->descriptor.method_name);
}

template<class... T> void* Invoke(const Method& m, void* obj, T... params) {
    if (!m.found.method_info || m.descriptor.parameter_count != sizeof...(T))
        throw std::runtime_error(std::string("missing ") + m.descriptor.method_name);
    std::array<void*, sizeof...(T)> args{params...};
    void* exception{};
    void* result = host->runtime_invoke(host->context,m.found.method_info,obj,args.data(),&exception);
    if (exception) throw std::runtime_error(std::string("call failed ") + m.descriptor.method_name);
    return result;
}

int Value(void* boxed) {
    int value{};
    Require(watch::Read(boxed,value), "missing integer readback");
    return value;
}

// Same layout as UnityEngine.Rendering.SubMeshDescriptor in the existing
// Windows model uploader. Bounds are recomputed after the last draw.
struct Section {
    float box[6]{};
    int topology{}, start{}, count{}, base{}, first{}, vertices{};
};
static_assert(sizeof(Section)==48);

void FillMesh(void* root, const MeshSlot& slot, const BemComponent& c) {
    const auto& info=c.info;
    Require(buffersReady,"mesh engine unavailable");
    Require(info.vertex_count==slot.vertices && info.index_element_size==slot.width &&
            c.draws.size()==slot.draws.size() && !c.draws.empty() && !c.attributes.empty() &&
            !c.static_mesh && info.max_bone<slot.bones, "mesh selection changed " + slot.name);
    void* rendererObject = watch::RendererAt(root,slot.renderer);
    void* mesh = rendererObject ? sharedMesh.Call(rendererObject) : nullptr;
    char name[192];
    Require(mesh && Name(mesh,name)==slot.name && Value(vertexCount.Call(mesh))==3,
            "private mesh marker missing " + slot.name);
    watch::Held poses;
    int zero=0;
    Require(poses.Pin(Invoke(getPoses,mesh)) &&
            Value(Invoke(watch::arrayLength,poses.value,&zero))==int(slot.bones), "bind pose table changed");
    int vertices=int(info.vertex_count), attrs=int(c.attributes.size());
    int indices=int(info.index_count), indexFormat=info.index_element_size==4;
    Require(Write(meshApi.vertexParams,mesh,vertices,c.attributes.data(),attrs),"vertex declaration failed");
    const uint32_t strides[]{info.stride0,info.stride1,info.stride2};
    for (int i=0;i<3;++i) {
        const auto& bytes=c.streams[i];
        if (!strides[i] && bytes.empty()) continue;
        Require(bytes.size()==uint64_t(vertices)*strides[i] && bytes.size()<=INT_MAX &&
                meshApi.Stride(mesh,i)==int(strides[i]), "vertex stream mismatch " + slot.name);
        Require(Write(meshApi.vertexData,mesh,i,bytes.data(),0,0,int(bytes.size()),1,0),"vertex upload failed");
    }
    Require(c.indices.size()==uint64_t(indices)*slot.width && c.indices.size()<=INT_MAX, "invalid indices");
    Require(Write(meshApi.indexParams,mesh,indices,indexFormat) &&
            Write(meshApi.indexData,mesh,c.indices.data(),0,0,int(c.indices.size()),1,0),"index upload failed");
    int draws=int(c.draws.size());
    Invoke(sections,mesh,&draws);
    for (int i=0;i<draws;++i) {
        const auto& draw=c.draws[i];
        Require(slot.draws[i]==draw.count, "draw range changed");
        Section part{};
        part.vertices=vertices;
        part.start=int(draw.start);
        part.count=int(draw.count);
        Require(Write(meshApi.section,mesh,i,&part,0),"submesh update failed");
        Require(Value(Invoke(indexCount,mesh,&i))==part.count, "submesh readback failed");
    }
    Invoke(setPoses,mesh,poses.value);
    Invoke(bounds,mesh);
    Require(Value(vertexCount.Call(mesh))==vertices && True(Invoke(skin,mesh)), "skin readback failed");
    if (markModified.found.method_info) markModified.Call(mesh);
    Require(Write(meshApi.upload,mesh,false),"mesh submission failed");
}

void* MaterialAt(void* root, const SurfaceSlot::Binding& target) {
    void* smr=watch::RendererAt(root,target.renderer);
    return smr ? watch::Element(watch::getMaterials.Call(smr),target.slot) : nullptr;
}

bool Dimensions(void* texture, const SurfaceSlot& slot) {
    int w=0,h=0,f=0,n=0;
    return Live(texture) && watch::Read(width.Call(texture),w) && w==int(slot.width) &&
        watch::Read(height.Call(texture),h) && h==int(slot.height) &&
        (!format.found.method_info || (watch::Read(format.Call(texture),f) && f==slot.format)) &&
        (!levels.found.method_info || (watch::Read(levels.Call(texture),n) && n==int(slot.mips)));
}

// Borrow only a still-bound texture of a live peer. Neither an instance ID
// alone nor a filename is sufficient proof of ownership. Keep no global pin.
void* Borrow(const Light& plan,const SurfaceSlot& surface) {
    if (!watch::enabled || !storedAsset.field_info) return nullptr;
    for (const auto& g : watch::generations) {
        if (g.detached || !g.route->light || !g.prefab) continue;
        const auto& peer=*g.route->light;
        if (peer.package.path!=plan.package.path || peer.package.written!=plan.package.written ||
            peer.package.bytes!=plan.package.bytes || peer.selection!=plan.selection) continue;
        auto found=std::find_if(peer.textures.begin(),peer.textures.end(),
                                [&](const auto& t){return surface.Matches(t);});
        if (found==peer.textures.end()) continue;
        for (const auto& owner : g.proxies) {
            void* proxy=watch::weakTarget.Call(owner.value);
            if (!proxy) continue;
            void* obj=host->field_get_value_object(host->context,storedAsset.field_info,proxy);
            if (!IsPrefab(obj) || !Live(obj) || watch::IdOf(obj)!=g.prefab) continue;
            const auto& binding=found->bindings.front();
            void* mat=MaterialAt(rootTransform.Call(obj),binding);
            void* prop=host->string_new(host->context,binding.property.c_str());
            void* texture=mat && prop ? watch::getTexture.Call(mat,prop) : nullptr;
            int id=watch::IdOf(texture);
            if (id && std::find(g.textures.begin(),g.textures.end(),id)!=g.textures.end() &&
                Dimensions(texture,surface)) return texture;
        }
    }
    return nullptr;
}

struct Created {
    std::vector<watch::Held> assets;
    bool committed{};
    ~Created() {
        if (!committed) for (auto& handle : assets)
            if (handle.value) destroy.Call(nullptr,handle.value);
    }
};

void* Upload(Created& tx, const SurfaceSlot& slot, std::vector<uint8_t>& pixels) {
    Require(host->object_new && textureType.class_info, "Texture2D unavailable");
    auto& handle=tx.assets.emplace_back();
    Require(handle.Pin(host->object_new(host->context,textureType.class_info)), "Texture2D root");
    void* tex=handle.value;
    int w=int(slot.width),h=int(slot.height),fmt=slot.format,mips=int(slot.mips);
    bool linear=!slot.srgb, yes=true, no=false;
    Invoke(create,tex,&w,&h,&fmt,&mips,&linear);
    if (ignoreLimit.found.method_info && mips>1) Invoke(ignoreLimit,tex,&yes);
    if (rename.found.method_info) Invoke(rename,tex,host->string_new(host->context,slot.name.c_str()));
    const auto setting=[&](Method& method,const char* key) {
        int value=slot.sampler.at(key);
        if (method.found.method_info) Invoke(method,tex,&value);
    };
    setting(wrapU,"m_WrapU");
    setting(wrapV,"m_WrapV");
    setting(wrapW,"m_WrapW");
    setting(filter,"m_FilterMode");
    setting(aniso,"m_Aniso");
    float mipBias=slot.sampler.at("m_MipBias");
    if (bias.found.method_info) Invoke(bias,tex,&mipBias);
    void* ptr=pixels.data();
    int size=int(pixels.size());
    Invoke(loadRaw,tex,&ptr,&size);
    std::vector<uint8_t>().swap(pixels);
    Invoke(apply,tex,&no,&yes); // preserve every provided mip, release Unity's CPU copy
    Require(Dimensions(tex,slot), "texture readback failed " + slot.name);
    return tex;
}

void BindSurface(void* root,const SurfaceSlot& slot,void* texture) {
    for (const auto& ref : slot.bindings) {
        void* mat=MaterialAt(root,ref);
        void* key=host->string_new(host->context,ref.property.c_str());
        Require(mat && key,"missing material " + ref.renderer);
        void* marker=watch::getTexture.Call(mat,key);
        char name[192];
        Require(marker && Name(marker,name)==slot.name && Value(width.Call(marker))==4 &&
                Value(height.Call(marker))==4,"private texture marker missing " + slot.name);
        if (setTexture.found.method_info) Invoke(setTexture,mat,key,texture);
        else {
            int id=Value(Invoke(propertyId,nullptr,key));
            Invoke(setById,mat,&id,texture);
        }
        Require(watch::getTexture.Call(mat,key)==texture,"texture binding readback failed " + ref.property);
    }
}

using Clock=std::chrono::steady_clock;
int64_t Ms(Clock::duration d) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(d).count();
}

// Only pure BEM reads run in parallel. Limit the sum of pending decoded
// payloads, admitting a surface larger than the window exclusively. Futures
// finish before the selection goes out of scope, including on a failed upload.
struct Decodes {
    using Bytes=std::vector<uint8_t>;
    struct Job {
        const SurfaceSlot* slot;
        const BemTexture* data;
        std::future<Bytes> future;
    };
    std::vector<Job> jobs;
    static constexpr uint64_t MiB=1024*1024;
    const BemPayloadSource* source{};
    size_t head{}, next{};
    uint64_t reserved{}, peak{}, budget=72*MiB, syncBytes=128*MiB;
    unsigned lanes=std::clamp(std::thread::hardware_concurrency()/3,1u,4u);

    Decodes() {
        MEMORYSTATUSEX available{sizeof(available)};
        if (GlobalMemoryStatusEx(&available)) {
            budget=std::clamp<uint64_t>(available.ullAvailPhys/96,8*MiB,budget);
            if (available.ullAvailPhys<4ull*1024*MiB) {
                syncBytes=4*MiB;
                lanes=1;
            }
        }
    }
    void Schedule() {
        while (next<jobs.size() && next-head<lanes) {
            auto& job=jobs[next];
            const auto size=job.data->info.data_size;
            if (reserved && reserved+size>budget) break;
            auto decode=[src=source,t=job.data] {
                Bytes pixels;
                std::string error;
                if (!DecodeBemTexturePayload(*src,*t,pixels,error))
                    throw std::runtime_error("decode " + t->name + ": " + error);
                Require(pixels.size()==t->info.data_size && pixels.size()<=INT_MAX,"texture size changed");
                return pixels;
            };
            job.future=std::async(std::launch::async|std::launch::deferred,decode);
            ++next;
            reserved+=size;
            peak=std::max(peak,reserved);
        }
    }
};

void Bind(const Entry& entry,void* asset) {
    const auto& plan=*entry.light;
    const auto start=Clock::now();
    void* root=rootTransform.Call(asset);
    Require(root!=nullptr,"private root unavailable");
    const bool current=plan.package.Current();
    if (!current) Log("light package stamp changed " + entry.name + ", disabling reuse");
    BemPocData model;
    std::string error;
    if (!LoadBem(plan.package.path,model,error,plan.selection,nullptr,false,true,{},UINT64_MAX,true))
        throw std::runtime_error("BEM " + error);
    const auto decoded=Clock::now();
    Created tx;
    Decodes work;
    work.source=model.payload_source.get();
    size_t borrowed=0,bindings=0;
    uint64_t bytes=0,unsynced=0;
    Clock::duration waiting{};
    for (const auto& slot : plan.textures) {
        const auto it=std::find_if(model.textures.begin(),model.textures.end(),[&](const auto& t){
            const auto& info=t.info;
            return t.payload_id==slot.payload && t.original_name==slot.name && info.width==slot.width &&
                info.height==slot.height && info.mip_count==slot.mips && info.create_format==slot.format &&
                bool(info.create_srgb)==slot.srgb;
        });
        Require(it!=model.textures.end() && model.payload_source,"BEM texture selection changed " + slot.name);
        void* texture=current ? Borrow(plan,slot) : nullptr;
        if (texture) {
            BindSurface(root,slot,texture);
            ++borrowed;
        } else work.jobs.push_back({&slot,&*it,{}});
        bindings+=slot.bindings.size();
    }
    work.Schedule();
    const auto geometry=Clock::now();
    for (const auto& slot : plan.meshes) {
        const auto it=std::find_if(model.components.begin(),model.components.end(),
            [&](const auto& c){return c.info.component_id==slot.target;});
        Require(it!=model.components.end(),"missing BEM component " + slot.name);
        FillMesh(root,slot,*it);
    }
    model.components.clear();
    const auto ready=Clock::now();
    while (work.head<work.jobs.size()) {
        auto& job=work.jobs[work.head];
        auto before=Clock::now();
        auto pixels=job.future.get();
        waiting+=Clock::now()-before;
        const auto n=pixels.size();
        void* texture=Upload(tx,*job.slot,pixels);
        work.reserved-=n;
        ++work.head;
        work.Schedule();
        bytes+=n;
        unsynced+=n;
        if (unsynced>=work.syncBytes && nativePtr.found.method_info) {
            nativePtr.Call(texture);
            unsynced=0;
        }
        BindSurface(root,*job.slot,texture);
    }
    Log("light bound " + entry.name + " meshes=" + std::to_string(plan.meshes.size()) +
        " uploaded=" + std::to_string(tx.assets.size()) + " shared=" + std::to_string(borrowed) +
        " bindings=" + std::to_string(bindings) + " texture-KiB=" + std::to_string(bytes>>10) +
        " peak-reserved-KiB=" + std::to_string(work.peak>>10) + " bem-ms=" + std::to_string(Ms(decoded-start)) +
        " mesh-ms=" + std::to_string(Ms(ready-geometry)) + " wait-ms=" + std::to_string(Ms(waiting)) +
        " total-ms=" + std::to_string(Ms(Clock::now()-start)));
    tx.committed=true;
}
} // namespace light
