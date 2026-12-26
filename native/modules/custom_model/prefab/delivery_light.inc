// Windows-only local cache. The BEM remains the sole source of mesh and
// texture payloads. The cache supplies the private skeleton, materials and
// renderer bindings for the chosen game version.
namespace light {

struct StoredEntry { fs::path path; Json row; };
bool MatchesFile(const fs::path& path,const Json& expected) {
    WIN32_FILE_ATTRIBUTE_DATA file{};
    if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&file) ||
       (file.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)) return false;
    const uint64_t size=(uint64_t(file.nFileSizeHigh)<<32)|file.nFileSizeLow;
    const uint64_t time=(uint64_t(file.ftLastWriteTime.dwHighDateTime)<<32)|file.ftLastWriteTime.dwLowDateTime;
    return expected.value("size",size)==size && expected.value("time",time)==time;
}
bool CurrentGeneration(const EnabledMod& mod) {
    return mod.prefab_stamp==fs::file_time_type{} || fs::last_write_time(mod.prefab_cache)==mod.prefab_stamp;
}
std::optional<StoredEntry> FindEntry(const EnabledMod& mod,std::string_view resource) {
    if(!fs::is_regular_file(mod.prefab_cache) || !CurrentGeneration(mod)) return {};
    std::ifstream pointer(mod.prefab_cache,std::ios::binary);
    const auto gen=Json::parse(pointer).at("generation").get<std::string>();
    Require(gen.starts_with("gen-") && gen.size()==36 &&
            gen.find_first_not_of("0123456789abcdefABCDEF",4)==gen.npos,"invalid cache generation");
    const auto dir=mod.prefab_cache.parent_path()/gen;
    std::ifstream stream(dir/"index.json",std::ios::binary);
    if(!stream) return {};
    const auto index=Json::parse(stream);
    Require(index.at("schema")==1 && index.at("package_id")==mod.package_id && MatchesPlatform(index),
            "different cache target");
    if(index.contains("selection") && index.at("selection")!=mod.appearance) return {};
    if(!MatchesFile(mod.package,index)) return {};
    const auto layers=index.find("overlays");
    const auto count=static_cast<size_t>(std::count_if(mod.overlays.begin(),mod.overlays.end(),
        [](const auto& layer){return !layer.events_only;}));
    if(layers==index.end() ? count!=0 : (!layers->is_array() || layers->size()!=count)) return {};
    size_t position=0;
    for(const auto& layer:mod.overlays) {
        if (layer.events_only) continue;
        const auto& expected=(*layers)[position++];
        if(expected.at("package_id")!=layer.package_id || !expected.contains("time") ||
           !expected.contains("size") || !MatchesFile(layer.package,expected)) return {};
    }
    for(const auto& entry:index.at("entries")) {
        if(!entry.is_object() || !entry.contains("resource") || !entry.at("resource").is_string() ||
           entry.at("resource").get_ref<const std::string&>()!=resource ||
           !MatchesPlatform(entry)) continue;
        const auto rel=fs::u8path(entry.at("bundle").get<std::string>());
        Require(!rel.empty() && !rel.has_root_path() && rel.native().find_first_of(L":")==rel.native().npos,
                "invalid bundle filename");
        const auto path=fs::canonical(dir/rel);
        const auto child=path.lexically_relative(fs::canonical(dir));
        Require(!child.empty() && *child.begin()!=L".." && MatchesFile(path,entry),"bundle outside or changed in cache");
        return StoredEntry{path,entry};
    }
    return {};
}

struct MeshSlot {
    std::string renderer;
    uint32_t target{}, bones{};
};
struct SurfaceSlot {
    struct Binding {
        std::string renderer,property;
        int slot{};
        std::string donorRenderer;
        int donorSlot{};
    };
    std::string name;
    uint32_t payload{},width{},height{},mips{};
    int format{},instance{};
    bool srgb{};
    Json sampler;
    std::vector<Binding> bindings;
    bool Matches(const SurfaceSlot& other) const {
        return payload==other.payload && name==other.name && format==other.format && srgb==other.srgb &&
            width==other.width && height==other.height && mips==other.mips && sampler==other.sampler;
    }
};
struct Plan {
    std::vector<MeshSlot> meshes;
    std::vector<SurfaceSlot> textures;
    explicit Plan(const Json& value) {
        Require(value.is_object(),"invalid light bindings");
        if(auto rows=value.find("meshes");rows!=value.end())
            for(const auto& row:*rows)
                meshes.push_back({row.at("renderer"),row.at("target"),row.value("bones",0u)});
        if(auto rows=value.find("textures");rows!=value.end()) for(const auto& row:*rows) {
            SurfaceSlot slot;
            if(auto bindings=row.find("bindings");bindings!=row.end()) for(const auto& b:*bindings) try {
                const auto path=b.at("renderer").get<std::string>();
                const int index=b.at("slot");
                if(index<0 || !b.at("property").is_string() || b.at("property").get_ref<const std::string&>().empty()) continue;
                slot.bindings.push_back({path,b.at("property"),index,b.value("donor_renderer",path),
                                         b.value("donor_slot",index)});
            } catch(const Json::exception&) { /* A malformed sibling is not a consumer. */ }
            if(slot.bindings.empty()) continue;
            try {
                slot.name=row.value("name","");
                slot.payload=row.at("payload");
                slot.width=row.at("width");
                slot.height=row.at("height");
                slot.mips=row.at("mips");
                slot.format=row.at("format");
                slot.srgb=row.at("srgb");
                slot.sampler=row.value("sampler",Json::object());
            } catch(const Json::exception&) {
                // Retain the recipient list so the native surface can replace
                // the shortened marker even if its BEM descriptor is invalid.
                slot.payload=UINT32_MAX;
            }
            textures.push_back(std::move(slot));
        }
    }
};

Method rootTransform{{Core,"UnityEngine","GameObject","get_transform",nullptr,"UnityEngine.Transform",0}};
Method findTransform{{Core,"UnityEngine","Transform","Find","System.String","UnityEngine.Transform",1}};
Method component{{Core,"UnityEngine","Component","GetComponent","System.Type","UnityEngine.Component",1}};
Method sharedMesh{{Core,"UnityEngine","SkinnedMeshRenderer","get_sharedMesh",nullptr,"UnityEngine.Mesh",0}};
Method getMaterials{{Core,"UnityEngine","Renderer","get_sharedMaterials",nullptr,"UnityEngine.Material[]",0}};
Method setMaterials{{Core,"UnityEngine","Renderer","set_sharedMaterials","UnityEngine.Material[]","System.Void",1}};
Method getTexture{{Core,"UnityEngine","Material","GetTexture","System.String","UnityEngine.Texture",1}};
Method arrayGet{{Managed,"System","Array","GetValue","System.Int32","System.Object",1}};
Method arraySet{{Managed,"System","Array","SetValue","System.Object|System.Int32","System.Void",2}};
Method arrayLength{{Managed,"System","Array","GetLength","System.Int32","System.Int32",1}};
Method fromId{{Core,"UnityEngine","Object","FindObjectFromInstanceID","System.Int32","UnityEngine.Object",1}};
BE_ResolvedClassV1 rendererType{},staticRendererType{};

void* RendererAt(void* root,const std::string& path,bool material=false) {
    if(!root) return nullptr;
    void* name=host->string_new(host->context,path.c_str());
    void* node=path.empty()?root:(name?findTransform.Call(root,name):nullptr);
    if(!node) return nullptr;
    if(rendererType.type_object)
        if(void* skinned=component.Call(node,rendererType.type_object)) return skinned;
    return material && staticRendererType.type_object?component.Call(node,staticRendererType.type_object):nullptr;
}
void* MaterialAt(void* root,const std::string& path,int i) {
    void* renderer=RendererAt(root,path,true);
    void* array=renderer?getMaterials.Call(renderer):nullptr;
    return array && i>=0 ? arrayGet.Call(array,&i) : nullptr;
}
void* MaterialAt(void* root,const SurfaceSlot::Binding& target) {
    return MaterialAt(root,target.renderer,target.slot);
}

BE_ResolvedClassV1 textureType{};
Method sections{{Core,"UnityEngine","Mesh","set_subMeshCount","System.Int32","System.Void",1}};
Method getPoses{{Core,"UnityEngine","Mesh","get_bindposes",nullptr,"UnityEngine.Matrix4x4[]",0}};
Method setPoses{{Core,"UnityEngine","Mesh","set_bindposes","UnityEngine.Matrix4x4[]","System.Void",1}};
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
        return vertexParams && vertexData && indexParams && indexData && section && upload;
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

bool resolved{};
void Resolve() {
    if(resolved) return;
    rendererType={};
    host->resolve_class(host->context,Core,"UnityEngine","SkinnedMeshRenderer",&rendererType);
    staticRendererType={};
    host->resolve_class(host->context,Core,"UnityEngine","MeshRenderer",&staticRendererType);
    textureType = {};
    host->resolve_class(host->context, Core, "UnityEngine", "Texture2D", &textureType);
    meshApi={};
    buffersReady=meshApi.Resolve();
    for (auto* m : {&rootTransform,&component,&findTransform,&sharedMesh,&fromId,
                    &sections,&getPoses,&setPoses,&bounds,&markModified,
                    &create,&loadRaw,&apply,&width,&height,&levels,&format,
                    &ignoreLimit,&nativePtr,&filter,&wrapU,&wrapV,&wrapW,&aniso,&bias,&rename,&destroy,&setTexture,
                    &propertyId,&setById,&getMaterials,&setMaterials,&arrayGet,&arraySet,&getTexture,&arrayLength})
        m->Resolve();
    resolved=true;
}

// Same layout as UnityEngine.Rendering.SubMeshDescriptor in the existing
// Windows model uploader. Bounds are recomputed after the last draw.
struct Section {
    float box[6]{};
    int topology{}, start{}, count{}, base{}, first{}, vertices{};
};
static_assert(sizeof(Section)==48);

void FillMesh(void* root,void* original,const MeshSlot& slot,const BemComponent& c) {
    const auto& info=c.info;
    Require(buffersReady,"mesh engine unavailable");
    Require(!c.runtime_omitted && !c.draws.empty() && !c.attributes.empty() &&
            !c.static_mesh && (info.index_element_size==2 || info.index_element_size==4),
            "missing selected geometry "+slot.renderer);
    void* node=RendererAt(root,slot.renderer);
    void* donor=RendererAt(original,slot.renderer);
    void* mesh=node ? sharedMesh.Call(node) : nullptr;
    Require(mesh && (!donor || !SameObject(mesh,sharedMesh.Call(donor))),"mesh is not private "+slot.renderer);
    Held poses;
    int zero=0;
    int palette=static_cast<int>(slot.bones);
    if(poses.Pin(getPoses.Call(mesh))) Read(arrayLength.Call(poses.value,&zero),palette);
    Require(palette<=0 || info.max_bone<static_cast<uint32_t>(palette),"skin index outside palette");
    int vertices=int(info.vertex_count), attrs=int(c.attributes.size());
    int indices=int(info.index_count), indexFormat=info.index_element_size==4;
    Require(Write(meshApi.vertexParams,mesh,vertices,c.attributes.data(),attrs),"vertex declaration failed");
    const uint32_t strides[]{info.stride0,info.stride1,info.stride2};
    for (int i=0;i<3;++i) {
        const auto& bytes=c.streams[i];
        if (!strides[i] && bytes.empty()) continue;
        Require(bytes.size()==uint64_t(vertices)*strides[i] && bytes.size()<=INT_MAX &&
                (!meshApi.stride || meshApi.Stride(mesh,i)==int(strides[i])), "vertex stream mismatch " + slot.renderer);
        Require(Write(meshApi.vertexData,mesh,i,bytes.data(),0,0,int(bytes.size()),1,0),"vertex upload failed");
    }
    Require(c.indices.size()==uint64_t(indices)*info.index_element_size && c.indices.size()<=INT_MAX, "invalid indices");
    Require(Write(meshApi.indexParams,mesh,indices,indexFormat) &&
            Write(meshApi.indexData,mesh,c.indices.data(),0,0,int(c.indices.size()),1,0),"index upload failed");
    int draws=int(c.draws.size());
    Invoke(sections,mesh,&draws);
    for (int i=0;i<draws;++i) {
        const auto& draw=c.draws[i];
        Section part{};
        part.vertices=vertices;
        part.start=int(draw.start);
        part.count=int(draw.count);
        Require(Write(meshApi.section,mesh,i,&part,0),"submesh update failed");
    }
    if(poses.value && setPoses.found.method_info) Invoke(setPoses,mesh,poses.value);
    Invoke(bounds,mesh);
    if (markModified.found.method_info) markModified.Call(mesh);
    Require(Write(meshApi.upload,mesh,false),"mesh submission failed");
    if (uploads.geometry) uploads.geometry(mesh,c);
    if (uploads.submitted) {
        uint64_t bytes=c.indices.size();
        for (const auto& stream:c.streams) bytes+=stream.size();
        uploads.submitted(nullptr,bytes);
    }
}

bool Dimensions(void* texture, const SurfaceSlot& slot) {
    int w=0,h=0,f=0,n=0;
    return Live(texture) && Read(width.Call(texture),w) && w==int(slot.width) &&
        Read(height.Call(texture),h) && h==int(slot.height) &&
        (!format.found.method_info || (Read(format.Call(texture),f) && f==slot.format)) &&
        (!levels.found.method_info || (Read(levels.Call(texture),n) && n==int(slot.mips)));
}

// Record only object IDs and descriptors. No strong reference to a Unity
// asset survives the transfer. Revisit only this package's active roles.
struct Peer {
    std::shared_ptr<const BemPayloadSource> source;
    std::string selection;
    int root{};
    std::vector<SurfaceSlot> surfaces;
};
using PeerKey=std::pair<std::string,std::string>;
std::map<PeerKey,Peer> peers;
void Reset() {
    peers.clear();
    resolved=buffersReady=false;
    meshApi={};
}

struct Created {
    std::vector<Held> assets;
    Peer next;
    PeerKey key;
    bool committed{};

    void Commit() noexcept {
        committed=true;
        if(next.root && next.source && !next.surfaces.empty()) try {
            peers.insert_or_assign(key,std::move(next));
        } catch(...) { /* Reference sharing is optional. */ }
    }
    void DiscardFrom(size_t mark) {
        while(assets.size()>mark) {
            if(host && Live(assets.back().value)) destroy.Call(nullptr,assets.back().value);
            assets.pop_back();
        }
    }
    ~Created() {if(!committed) DiscardFrom(0);}
};

void* Borrow(const Created& tx,const SurfaceSlot& slot) {
    if(!fromId.found.method_info || !tx.next.source || !objectType.found.method_info) return nullptr;
    const auto& current=*tx.next.source;
    for(auto it=peers.lower_bound({tx.key.first,{}});it!=peers.end() && it->first.first==tx.key.first;) {
        auto& peer=it->second;
        void* owner=fromId.Call(nullptr,&peer.root);
        if(!Live(owner) || objectType.Call(owner)!=gameObject.type_object ||
           !peer.source || peer.source->file_size!=current.file_size ||
           peer.source->write_time!=current.write_time || peer.source->path!=current.path) {
            it=peers.erase(it);
            continue;
        }
        ++it;
        if(peer.selection!=tx.next.selection) continue;
        for(const auto& prior:peer.surfaces) if(prior.instance && slot.Matches(prior)) {
            // A game-side material switch can displace only the first slot.
            // An untouched sibling still proves that this surface is in use.
            void* root=rootTransform.Call(owner);
            for(const auto& binding:prior.bindings) {
                void* mat=MaterialAt(root,binding);
                void* name=host->string_new(host->context,binding.property.c_str());
                void* texture=mat && name ? getTexture.Call(mat,name) : nullptr;
                if(IdOf(texture)==prior.instance && Dimensions(texture,slot)) return texture;
            }
        }
    }
    return nullptr;
}


void* Upload(Created& tx, const SurfaceSlot& slot, std::vector<uint8_t>& pixels) {
    Require(host->object_new && textureType.class_info, "Texture2D unavailable");
    auto& handle=tx.assets.emplace_back();
    Require(handle.Pin(host->object_new(host->context,textureType.class_info)), "Texture2D root");
    void* tex=handle.value;
    int w=int(slot.width),h=int(slot.height),fmt=slot.format,mips=int(slot.mips);
    bool linear=!slot.srgb, yes=true, no=false;
    Invoke(create,tex,&w,&h,&fmt,&mips,&linear);
    if (uploads.preserve_mips) uploads.preserve_mips(tex,mips);
    else if (ignoreLimit.found.method_info && mips>1) ignoreLimit.Call(tex,&yes);
    if (rename.found.method_info) rename.Call(tex,host->string_new(host->context,slot.name.c_str()));
    const auto setting=[&](Method& method,const char* key) {
        if(!slot.sampler.contains(key)) return;
        int value=slot.sampler.at(key);
        method.Call(tex,&value);
    };
    setting(wrapU,"m_WrapU");
    setting(wrapV,"m_WrapV");
    setting(wrapW,"m_WrapW");
    setting(filter,"m_FilterMode");
    setting(aniso,"m_Aniso");
    float mipBias=slot.sampler.value("m_MipBias",0.f);
    bias.Call(tex,&mipBias);
    void* ptr=pixels.data();
    int size=int(pixels.size());
    Invoke(loadRaw,tex,&ptr,&size);
    std::vector<uint8_t>().swap(pixels);
    Invoke(apply,tex,&no,&yes); // preserve every provided mip, release Unity's CPU copy
    return tex;
}

// An offline draw may reorder slots or borrow another renderer's material.
// Keep the two roots separate. Only write into a new, private material and
// prefer the exact original donor if one surface cannot be uploaded.
struct Materials {
    using Ref=SurfaceSlot::Binding;
    using Key=std::pair<std::string,int>;
    struct Target {
        Held material;
        void* source{};
        bool restored{};
    };
    std::map<Key,Held> originals;
    std::map<Key,Target> targets;
    std::set<int> nativeIds;
    std::set<void*> nativeObjects;
    void* root{};
    size_t restored{},unbound{};

    Materials(void* current,void* source,const std::vector<SurfaceSlot>& slots):root(current) {
        const auto original=[&](const std::string& path,int slot) {
            auto [it,fresh]=originals.try_emplace(Key{path,slot});
            if(fresh) if(void* object=MaterialAt(source,path,slot)) {
                Require(it->second.Pin(object),"native material handle unavailable");
                nativeObjects.insert(it->second.value);
                if(int id=IdOf(it->second.value)) nativeIds.insert(id);
            }
            return it->second.value;
        };
        for(const auto& slot:slots) for(const auto& ref:slot.bindings) {
            auto [it,fresh]=targets.try_emplace(Key{ref.renderer,ref.slot});
            if(!fresh) continue;
            auto& target=it->second;
            if(void* mat=MaterialAt(root,ref))
                Require(target.material.Pin(mat),"private material handle unavailable");
            original(ref.renderer,ref.slot);
            target.source=original(ref.donorRenderer,ref.donorSlot);
        }
        // A different managed wrapper can still name the same native material.
        for(auto& [_,target]:targets) {
            void* mat=target.material.value;
            target.restored=!mat || nativeObjects.contains(mat) || nativeIds.contains(IdOf(mat));
        }
    }
    Target& At(const Ref& ref) { return targets.at({ref.renderer,ref.slot}); }
    bool NeedsTexture(const SurfaceSlot& slot) {
        return std::any_of(slot.bindings.begin(),slot.bindings.end(),[&](const auto& ref){
            return !At(ref).restored;
        });
    }
    static bool WriteTexture(void* material,void* key,void* texture) {
        if(!key) return false;
        try {
            if(setTexture.found.method_info) Invoke(setTexture,material,key,texture);
            else {
                int id{};
                if(!Read(propertyId.Call(nullptr,key),id)) return false;
                Invoke(setById,material,&id,texture);
            }
            return true;
        } catch(const std::exception&) {return false;}
    }
    bool Restore(const Ref& ref,Target& target,void* key) {
        if(!target.source) return false;
        // The source texture can legitimately be null. An exception reading
        // the property, however, must not be mistaken for an empty slot.
        if(key && getTexture.found.method_info) try {
            void* original=Invoke(getTexture,target.source,key);
            if(WriteTexture(target.material.value,key,original)) return true;
        } catch(const std::exception&) {}
        // A stripped/broken texture setter need not invalidate every renderer.
        // get_sharedMaterials returns a copy. Publish it on the private renderer.
        void* renderer=RendererAt(root,ref.renderer,true);
        Held array;
        if(!renderer || !array.Pin(getMaterials.Call(renderer))) return false;
        int index=ref.slot;
        Invoke(arraySet,array.value,target.source,&index);
        Invoke(setMaterials,renderer,array.value);
        target.restored=true;
        return true;
    }
    bool Bind(SurfaceSlot& slot,void* texture) {
        std::erase_if(slot.bindings,[&](const auto& ref) {
            auto& target=At(ref);
            if(target.restored) {++unbound;return true;}
            void* key=host->string_new(host->context,ref.property.c_str());
            if(texture && WriteTexture(target.material.value,key,texture)) return false;
            // A compact CAB contains only a 4x4 marker here. If neither
            // surface nor source material is available, do not expose it.
            Require(Restore(ref,target,key),"no usable material for "+ref.renderer+" "+ref.property);
            ++restored;
            return true;
        });
        if(slot.bindings.empty()) return false;
        slot.instance=IdOf(texture);
        return true;
    }
};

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
        SurfaceSlot* slot;
        const BemTexture* data;
        std::future<Bytes> future;
    };
    std::vector<Job> jobs;
    static constexpr uint64_t MiB=1024*1024;
    const BemPayloadSource* source{};
    size_t head{}, next{};
    uint64_t reserved{}, peak{}, budget=72*MiB, syncBytes=128*MiB;
    unsigned lanes=std::clamp(std::thread::hardware_concurrency()/3,1u,4u);

    explicit Decodes(bool fastLoading) {
        if(!fastLoading) {syncBytes=4*MiB;lanes=1;}
        MEMORYSTATUSEX available{sizeof(available)};
        if (GlobalMemoryStatusEx(&available)) {
            budget=std::clamp<uint64_t>(available.ullAvailPhys/96,8*MiB,budget);
            if (available.ullAvailPhys<4ull*1024*MiB) lanes=1;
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
            // With a single lane, defer allocation until the preceding mesh
            // buffers or texture have been submitted and their bytes freed.
            const auto policy=lanes==1 ? std::launch::deferred : std::launch::async|std::launch::deferred;
            job.future=std::async(policy,decode);
            ++next;
            reserved+=size;
            peak=std::max(peak,reserved);
        }
    }
};

void Bind(const EnabledMod& mod,std::string_view name,const Json& data,void* asset,void* original,
          Created& tx,BemPocData& bindingsData,std::vector<DriverTarget>& targets,bool fastLoading) {
    Resolve();
    const auto start=Clock::now();
    Plan plan(data);
    void* root=rootTransform.Call(asset);
    void* sourceRoot=rootTransform.Call(original);
    Require(root && !SameObject(root,sourceRoot),"private root unavailable");
    BemPocData model;
    std::string error;
    if(!LoadBem(mod.package,model,error,mod.appearance,nullptr,mod.skip_validation,mod.loading_optimization,
                mod.parameters,UINT64_MAX,true,mod.resource_id,BemLoadMode::Runtime))
        throw std::runtime_error("BEM "+error);
    tx.key={mod.package_id,std::string(name)};
    tx.next.root=IdOf(asset);
    tx.next.source=model.payload_source;
    tx.next.selection=mod.appearance;
    const auto decoded=Clock::now();
    Decodes work(fastLoading);
    work.source=model.payload_source.get();
    Materials materials(root,sourceRoot,plan.textures);
    size_t borrowed=0,bindings=0;
    uint64_t bytes=0,unsynced=0;
    Clock::duration waiting{};
    for (auto& slot : plan.textures) {
        bindings+=slot.bindings.size();
        if(!materials.NeedsTexture(slot)) {materials.unbound+=slot.bindings.size();continue;}
        const auto it=std::find_if(model.textures.begin(),model.textures.end(),[&](const auto& t){
            const auto& info=t.info;
            return t.payload_id==slot.payload && info.width==slot.width && info.height==slot.height &&
                info.mip_count==slot.mips && info.create_format==slot.format && bool(info.create_srgb)==slot.srgb;
        });
        if(it==model.textures.end() || !model.payload_source) {
            materials.Bind(slot,nullptr);
            continue;
        }
        if(slot.name.empty()) slot.name=it->original_name;
        Held borrowedTexture;
        if(borrowedTexture.Pin(Borrow(tx,slot))) {
            if(materials.Bind(slot,borrowedTexture.value)) ++borrowed;
        } else work.jobs.push_back({&slot,&*it,{}});
    }
    work.Schedule();
    const auto geometry=Clock::now();
    for (const auto& slot : plan.meshes) {
        const auto it=std::find_if(model.components.begin(),model.components.end(),
            [&](const auto& c){return c.manifest_component_id==slot.target;});
        Require(it!=model.components.end(),"missing BEM component " + slot.renderer);
        FillMesh(root,sourceRoot,slot,*it);
    }
    // Release upload bytes before waiting for the remaining surfaces. Keep
    // just the slider/driver descriptions until private slots are confirmed.
    for (auto& c:model.components) {
        c.streams={};std::vector<uint8_t>().swap(c.indices);
    }
    const auto ready=Clock::now();
    while (work.head<work.jobs.size()) {
        auto& job=work.jobs[work.head];
        const auto mark=tx.assets.size();
        const auto n=job.data->info.data_size;
        void* texture=nullptr;
        try {
            auto before=Clock::now();
            auto pixels=job.future.get();
            waiting+=Clock::now()-before;
            texture=Upload(tx,*job.slot,pixels);
        } catch(const std::exception& failure) {
            tx.DiscardFrom(mark);
            Log("BEM surface "+job.slot->name+" using native donor: "+failure.what());
        }
        work.reserved-=n;
        ++work.head;
        work.Schedule();
        if(texture) {
            bytes+=n;
            unsynced+=n;
            if (uploads.submitted) uploads.submitted(texture,n);
            else if (unsynced>=work.syncBytes && nativePtr.found.method_info) {
                nativePtr.Call(texture);
                unsynced=0;
            }
        }
        if(!materials.Bind(*job.slot,texture)) tx.DiscardFrom(mark);
    }
    Log("BEM light bound " + std::string(name) + " meshes=" + std::to_string(plan.meshes.size()) +
        " uploaded=" + std::to_string(tx.assets.size()) + " shared=" + std::to_string(borrowed) +
        " bindings=" + std::to_string(bindings) + " native=" + std::to_string(materials.restored) +
        " unbound=" + std::to_string(materials.unbound) + " texture-KiB=" + std::to_string(bytes>>10) +
        " peak-reserved-KiB=" + std::to_string(work.peak>>10) + " bem-ms=" + std::to_string(Ms(decoded-start)) +
        " mesh-ms=" + std::to_string(Ms(ready-geometry)) + " wait-ms=" + std::to_string(Ms(waiting)) +
        " total-ms=" + std::to_string(Ms(Clock::now()-start)));
    if (auto rows=data.find("receivers");rows!=data.end() && rows->is_array()) for (const auto& row:*rows) try {
        const auto id=row.at("target").get<uint32_t>();
        const auto it=std::find_if(model.components.begin(),model.components.end(),
            [&](const auto& c){return c.manifest_component_id==id;});
        if (it==model.components.end() || it->runtime_omitted) continue;
        DriverTarget target;
        target.path=row.at("renderer").get<std::string>();
        target.component=it->info.component_id;
        if (it->morph && !it->static_mesh) {
            void* renderer=RendererAt(root,target.path);
            void* mesh=renderer?sharedMesh.Call(renderer):nullptr;
            void* donor=RendererAt(sourceRoot,target.path);
            if (mesh && (!donor || !SameObject(mesh,sharedMesh.Call(donor)))) {
                target.mesh_id=IdOf(mesh);target.morph=it->morph;
            }
        }
        for (const auto& s:row.at("slots")) {
            const int slot=s.get<int>();
            if (slot<0) continue;
            const auto owner=materials.targets.find({target.path,slot});
            if (owner!=materials.targets.end() && owner->second.restored) continue;
            void* current=MaterialAt(root,target.path,slot);
            if (!current || SameObject(current,MaterialAt(sourceRoot,target.path,slot))) continue;
            const int identity=IdOf(current);
            if (identity && !materials.nativeIds.contains(identity)) target.materials.emplace_back(slot,identity);
        }
        if (target.materials.empty() && !target.morph) continue;
        target.overrides=std::move(it->draw_material_overrides);
        targets.emplace_back(std::move(target));
    } catch (const std::exception& e) {
        Log("Optional prefab driver slot skipped: "+std::string(e.what()));
    }
    std::erase_if(plan.textures,[](const auto& slot){return !slot.instance || slot.bindings.empty();});
    tx.next.surfaces=std::move(plan.textures);
    bindingsData.major=model.major;
    bindingsData.minor=model.minor;
    bindingsData.header.version=model.header.version;
    bindingsData.skeletons=std::move(model.skeletons);
    bindingsData.prop_offsets=std::move(model.prop_offsets);
    bindingsData.root_offset=std::move(model.root_offset);
}
} // namespace light
