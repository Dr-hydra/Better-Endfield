// The test DLL reads real BEMs. Only the Unity objects and calls are simulated.
namespace light_test {
struct Node {
    int id{}, width=4, height=4, format{}, levels=1, vertices=3, bones{};
    std::string name;
    std::map<std::string,Node*> fields;
    std::vector<int> counts;
    std::array<int,3> strides{};
    int indexBytes{};
    bool loaded{}, submitted{}, linear{}, destroyed{};
};
std::deque<Node> objects;
std::set<void*> managed;
Node* model{};
int allocations{}, destroys{}, uploads{}, meshes{}, writes{};
bool failBinding{};
std::set<int> unloaded;
void UnloadPrivateNodes(Node* node) {
    // Only the departing role disappears. Uploaded surfaces still belong
    // to the active peer, whose graph remains visible to the observer.
    if (!node || node->loaded || !unloaded.insert(node->id).second) return;
    for (const auto& [_,child] : node->fields) UnloadPrivateNodes(child);
}
Node* New(std::string name={}) {
    auto& obj=objects.emplace_back();
    obj.id=1000+int(objects.size());
    obj.name=std::move(name);
    managed.insert(&obj);
    return &obj;
}
void* NewTexture() { ++allocations;return New(); }
Node* Child(Node* holder,const std::string& path) {
    auto& entry=holder->fields[path];
    if (!entry) entry=New(path);
    return entry;
}
Node* Asset(const Entry& entry) {
    auto* root=New(entry.name);
    for (const auto& a : entry.assets) for (const auto& m : a.materials)
        Child(Child(root,a.renderer),std::to_string(m.slot));
    for (const auto& m : entry.light->meshes) {
        auto* mesh=New(m.name);
        mesh->bones=int(m.bones);
        Child(root,m.renderer)->fields["mesh"]=mesh;
    }
    for (const auto& t : entry.light->textures) {
        auto* stub=New(t.name);
        for (const auto& b : t.bindings)
            Child(Child(root,b.renderer),std::to_string(b.slot))->fields[b.property]=stub;
    }
    for (const auto& c : entry.cloths) Child(root,c.host);
    return root;
}

void* Simulate(std::string_view name,void* self,void** args,void** exception,bool& known) {
    known=true;
    if (name=="DoesObjectWithInstanceIDExist") {
        const auto id=*static_cast<int*>(args[0]);
        if (id>1000) return !freed && !unloaded.contains(id) ? &alive : &no;
    }
    if (name=="LoadAsset") return model;
    if (name=="Destroy") {
        auto* surface=static_cast<Node*>(args[0]);
        if (surface->destroyed) fault=true;
        surface->destroyed=true;
        ++destroys;
        return nullptr;
    }
    if (!managed.contains(self)) {known=false;return nullptr;}
    auto& obj=*static_cast<Node*>(self);
    const auto integer=[&](int i){return *static_cast<int*>(args[i]);};
    const auto text=[&]()->const std::string& {return *static_cast<std::string*>(args[0]);};
    if (name=="GetType") return &gameType;
    if (name=="GetInstanceID") return &obj.id;
    if (name=="op_Implicit") return &alive;
    if (name=="get_name") return &obj.name;
    if (name=="get_width") return &obj.width;
    if (name=="get_height") return &obj.height;
    if (name=="get_format") return &obj.format;
    if (name=="GetNativeTexturePtr") return &obj;
    if (name=="get_mipmapCount") return &obj.levels;
    if (name=="get_transform" || name=="GetComponent" || name=="get_sharedMaterials" ||
        name=="get_bindposes") return self;
    if (name=="Find" || name=="GetTexture") return obj.fields[text()];
    if (name=="GetValue") return obj.fields[std::to_string(integer(0))];
    if (name=="get_sharedMesh") return obj.fields["mesh"];
    if (name=="GetLength") return &obj.bones;
    if (name=="get_vertexCount") return &obj.vertices;
    if (name=="HasBoneWeights") return &alive;
    if (name=="GetIndexCount") return &obj.counts.at(integer(0));
    if (name=="set_subMeshCount") obj.counts.resize(integer(0));
    else if (name=="set_bindposes") Require(self==args[0],"Lost private bind poses");
    else if (name==".ctor") {
        obj.width=integer(0); obj.height=integer(1); obj.format=integer(2);obj.levels=integer(3);
        obj.linear=*static_cast<bool*>(args[4]);
    } else if (name=="set_name") obj.name=text();
    else if (name=="LoadRawTextureData") {
        Require(*static_cast<void**>(args[0]) && integer(1)>0,"Empty texture");
        obj.loaded=true;
    } else if (name=="Apply") {
        Require(obj.loaded && !*static_cast<bool*>(args[0]) && *static_cast<bool*>(args[1]),"Mip/CPU release policy");
        obj.submitted=true;
        ++uploads;
    } else if (name=="SetTexture") {
        if (failBinding) {*exception=&marker;return nullptr;}
        obj.fields[text()]=static_cast<Node*>(args[1]);
        ++writes;
    } else if (!name.starts_with("set_") && name!="RecalculateBounds" && name!="MarkModified") {
        fault=true;
        *exception=&marker;
    }
    return nullptr;
}

void VertexParams(void* self,int vertices,const void* ptr,int count) {
    auto& obj=*static_cast<Node*>(self);
    obj.vertices=vertices;
    const auto* attrs=static_cast<const std::array<int32_t,4>*>(ptr);
    const int bytes[]={4,2,1,1,2,2,1,1,2,2,4,4};
    for (int i=0;i<count;++i) {
        const auto& a=attrs[i];
        Require(a[1]>=0 && a[1]<int(std::size(bytes)), "Unexpected vertex attribute");
        obj.strides.at(a[3])+=bytes[a[1]]*a[2];
    }
}
int Stride(void* self,int i) {return static_cast<Node*>(self)->strides.at(i);}
void VertexData(void* self,int i,const void* data,int start,int dst,int count,int unit,int flags) {
    auto& obj=*static_cast<Node*>(self);
    Require(data && count==obj.vertices*obj.strides.at(i) && !start && !dst && unit==1 && !flags,
            "Wrong stream upload length");
}
void IndexParams(void* self,int n,int fmt) {static_cast<Node*>(self)->indexBytes=n*(fmt?4:2);}
void IndexData(void* self,const void* data,int start,int dst,int count,int unit,int flags) {
    Require(data && count==static_cast<Node*>(self)->indexBytes && !start && !dst && unit==1 && !flags,
            "Wrong index upload length");
}
void Section(void* self,int i,const void* data,int flags) {
    int count{};
    std::memcpy(&count,static_cast<const char*>(data)+32,sizeof(count));
    static_cast<Node*>(self)->counts.at(i)=count;
    if (flags) fault=true;
}
void Upload(void* self,bool) {static_cast<Node*>(self)->submitted=true; ++meshes;}

void Run(const BE_ModuleApiV1* api,BE_HostApiV1& host,const Catalog& catalog) {
    monitoring=enabled=true;
    host.object_new=Object;
    Require(api->initialize(&host)==BE_Result_Ok && finish && tick && Logged("memory-swap v5 ready"),
            "Light host initialization failed");
    std::deque<Proxy> owners;
    std::vector<const Light*> live;
    Proxy* sharedOwner=nullptr;
    std::string sharedName;
    for (const auto& e : catalog.entries) {
        route=&e;
        Require(e.light && e.light->package.Current() && e.file.Current(),"Staging stamps changed");
        original={e.name,e.originalVertices};
        const auto& plan=*e.light;
        if (owners.empty() && !plan.textures.empty()) {
            // Deliberately fail a write after an upload. A marker must never escape.
            model=Asset(e);
            failBinding=true;
            Check(&original,&original);
            failBinding=false;
            Require(allocations>0 && destroys==allocations && discarded==1 && Logged("call failed SetTexture"),
                    "Failed upload was retained or went live");
        }
        model=Asset(e);
        auto& owner=owners.emplace_back();
        int expected=0, count=0;
        for (const auto& surface : plan.textures) {
            count+=int(surface.bindings.size());
            const bool shared=std::any_of(live.begin(),live.end(),[&](const Light* other) {
                return plan.package.path==other->package.path && plan.selection==other->selection &&
                    std::any_of(other->textures.begin(),other->textures.end(),[&](const auto& tex){return tex.Matches(surface);});
            });
            if (!shared) ++expected;
        }
        int before=uploads, draws=meshes, prior=writes;
        finish(&owner,&original,&marker);
        Require(owner.calls==1 && owner.stored==model && !fault,"Light model delivery failed");
        Require(uploads-before==expected && writes-prior==count && meshes-draws==int(plan.meshes.size()),
                "Duplicate or missing light uploads");
        if (!expected && count) {
            sharedOwner=&owner;
            sharedName=e.name;
        }
        for (const auto& m : plan.meshes) {
            const auto* mesh=Child(model,m.renderer)->fields.at("mesh");
            Require(mesh->submitted && mesh->vertices==int(m.vertices) &&
                    std::equal(m.draws.begin(),m.draws.end(),mesh->counts.begin(),mesh->counts.end(),
                        [](uint32_t a,int b){return a==uint32_t(b);}),
                    "Private mesh not restored");
        }
        for (const auto& s : plan.textures) for (const auto& b : s.bindings) {
            const auto* surface=Child(Child(model,b.renderer),std::to_string(b.slot))->fields.at(b.property);
            Require(surface->submitted && !surface->destroyed && surface->levels==int(s.mips) && surface->linear!=s.srgb &&
                    surface->width==int(s.width) && surface->height==int(s.height) && surface->format==s.format,
                    "Unbound or downgraded surface");
        }
        live.push_back(&plan);
    }
    if (sharedOwner) {
        const auto advance=[](double step) {seconds+=step; ++frame; tick(&marker,&marker);};
        auto* retiring=static_cast<Node*>(sharedOwner->stored);
        sharedOwner->stored=nullptr;
        advance(1);
        advance(3);
        Require(!sweeps,"Unexpected module sweep");
        UnloadPrivateNodes(retiring);
        advance(3);
        Require(Logged("tracking transferred "+sharedName) && !Logged("released "+sharedName),
                "Shared surfaces attributed to a dead generation");
        freed=true;
        for (auto& owner : owners) owner.stored=nullptr;
        advance(1);
        Require(Logged("observed-assets=0"),"Last peer never retired");
    }
    api->shutdown();
    Require(roots.empty() && !fault && !sweeps,"Leaked host handles or module-initiated cleanup");
    for (const auto& line : messages) if (line.starts_with("light bound")) std::cout<<line<<'\n';
    std::cout<<"PASS light host: real BEM selection, geometry, mip chains, sharing, game-only release, failed material rollback and shutdown\n";
}
} // namespace light_test
