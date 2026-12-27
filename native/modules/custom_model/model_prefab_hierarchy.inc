// Included in LocalScene. A foreign renderer may reference bones outside
// the copied subtree. Never bind a live character to a donor's transforms.
std::string Join(const std::string& parent,const std::string& child) {
    return parent.empty()?child:child.empty()?parent:parent+"/"+child;
}
bool Contains(const std::string& parent,const std::string& child) {
    return child==parent || (child.size()>parent.size() && child.starts_with(parent) && child[parent.size()]=='/');
}

bool Reparent(const std::string& from,Paths& paths,LivePrefab::Layer& layer,const Json& op) {
    const auto next=layer.Path(Text(op,"parent"));
    auto* parent=Lookup(paths,next);
    if (!parent || from.empty() || Contains(from,next)) return false;
    const auto to=Join(next,from.substr(from.find_last_of('/')+1));
    if (from==to) return true;
    if (paths.contains(to)) return false;
    void* tr=Lookup(paths,from);
    bool stay=false;void* args[]{parent,&stay};
    if (!tr || !InvokeVoid(Contract("transform.set_parent"),tr,args)) return false;
    std::vector<std::pair<std::string,void*>> moved;
    std::erase_if(paths,[&](const auto& pair) {
        if (!Contains(from,pair.first)) return false;
        moved.emplace_back(to+pair.first.substr(from.size()),pair.second);
        return true;
    });
    for (auto& pair:moved) paths.emplace(std::move(pair));
    for (auto& [_,path]:layer.aliases) if (Contains(from,path)) path=to+path.substr(from.size());
    layer.transforms.clear();
    layer.missing.clear();
    return true;
}

bool RebindSkin(void* copy,const Paths& inside,const Paths& source,const Paths& target,
        const LivePrefab::Layer& layer,const Json& mapping,const std::string& resource) {
    if (!g_skinned_renderer_class.type_object) return false;
    bool inactive=true;
    void* args[]{ModelRendererType(),&inactive};
    auto* renderers=Invoke(Contract("game_object.renderers"),copy,args);
    if (!renderers) return false;
    const int count=ArrayLength(renderers);
    std::unordered_map<void*,std::string> names;
    std::unordered_set<void*> local;
    for (const auto& [path,tr]:inside) if (tr) local.insert(tr);
    for (const auto& [path,tr]:source) if (tr) names.emplace(tr,path);
    const auto resolve=[&](void* bone)->void* {
        if (local.contains(bone)) return bone;
        auto at=names.find(bone);
        if (at==names.end()) return nullptr;
        const auto& path=at->second;
        if (mapping.is_object()) {
            auto ref=mapping.find(path);
            if (ref==mapping.end()) ref=mapping.find(Join(resource,path));
            if (ref!=mapping.end() && ref->is_string()) return Lookup(target,layer.Path(ref->get<std::string>()));
        }
        return Lookup(target,path);
    };
    for (int i=0;i<count;++i) {
        void* renderer=ArrayValue(renderers,i);
        if (!renderer) return false;
        // m_ProbeAnchor is typically outside the mesh subtree, even for
        // one-bone decorations. An absent counterpart means automatic probes.
        if (auto* anchor=Invoke(Contract("prefab.get_probe_anchor"),renderer,nullptr,false)) {
            auto* replacement=resolve(anchor);
            if (replacement!=anchor) Write(renderer,"prefab.probe_anchor",replacement);
        }
        if (g_renderer_class.type_object && (!g_object_class ||
            g_object_class(renderer)!=g_skinned_renderer_class.class_info)) continue;
        auto* bones=Invoke(Contract("skinned.get_bones"),renderer,nullptr);
        // get_bones returns a detached array. Unity already redirected the
        // internal references and left the external ones on the donor.
        bool changed=false;
        for (int j=0,n=ArrayLength(bones);j<n;++j) {
            void* before=ArrayValue(bones,j);
            if (!before) continue;
            void* bone=resolve(before);
            if (!bone) {
                Log("BEM native node unresolved skin bone="+ObjectName(before)+" source="+resource);
                return false;
            }
            if (bone==before) continue;
            void* slot[]{bone,&j};
            if (!InvokeVoid(Contract("array.set_value"),bones,slot)) return false;
            changed=true;
        }
        if (changed && !Write(renderer,"skinned.set_bones",bones)) return false;
        if (auto* before=Invoke(Contract("skinned.get_root_bone"),renderer,nullptr,false)) {
            auto* bone=resolve(before);
            if (!bone || (bone!=before && !Write(renderer,"prefab.root_bone",bone))) return false;
        }
    }
    LocalCloth::Rebind(copy,resolve,resource,target);
    return true;
}

bool Copy(const Plan& plan,void* holder,Paths& paths,LivePrefab::Layer& layer,const Json& op) {
    const auto id=Text(op,"id"),name=Text(op,"name"),parent=layer.Path(Text(op,"parent"));
    auto* destination=Lookup(paths,parent);
    const auto path=Join(parent,name);
    if (!destination || name.empty() || name.find('/')!=name.npos || paths.contains(path) ||
        (!id.empty() && layer.aliases.contains(id))) return false;
    const Paths* donor=nullptr;
    void* sourceModel=nullptr;
    void* source=nullptr;
    const Json* spec=nullptr;
    std::string resource;
    if (op.contains("source")) {
        spec=plan.Source(Text(op,"source"),"native-node");
        if (!spec) return false;
        sourceModel=PrefabSources::Get(Text(*spec,"source"),Text(*spec,"resource","auto"));
        donor=PrefabSources::Index(sourceModel);
        if (!donor) return false;
        resource=ObjectName(sourceModel);
        auto from=Relative(Text(op,"path",Text(*spec,"path")),resource);
        if (!from.empty()) source=Lookup(*donor,from);
    } else {
        const auto from=layer.Path(Text(op,"path"));
        if (!from.empty()) source=Lookup(paths,from);
    }
    void* gameObject=Object(source);
    if (!gameObject) return false;
    // Park the copy outside the output tree. A bad bone map or rename can
    // only discard this copy, even though Object.Destroy is deferred.
    bool stay=false;
    void* args[]{gameObject,holder,&stay};
    auto* copy=Invoke(Contract("clone.with_parent"),nullptr,args);
    if (!IsGameObjectResource(copy) || copy==gameObject) return false;
    if (auto instanceId=ModelInstanceId(copy);instanceId && instanceId==ModelInstanceId(gameObject)) return false;
    struct Pending {
        void* value;
        ~Pending(){if (value) LivePrefab::DiscardNode(value);}
    } pending{copy};
    void* label=NewString(name.c_str());
    if (!label || !Write(copy,"object.set_name",label)) return false;
    Paths subtree;
    if (!ReadResourceTransforms(copy,subtree)) return false;
    if (sourceModel) {
        const auto& map=op.contains("bones")?op.at("bones"):
            spec->contains("bones")?spec->at("bones"):Json(nullptr);
        if (!RebindSkin(copy,subtree,*donor,paths,layer,map,resource)) return false;
    } else {
        // A local copy can also contain a solver whose roots were outside
        // the copied branch. Those transforms still belong to the original.
        LocalCloth::Rebind(copy,[](void* tr){return tr;},layer.resource,paths);
    }
    auto* tr=Lookup(subtree,"");
    auto rest=Pose(op);
    if (rest.position) Write(tr,"transform.set_local_position",rest.position->data());
    if (rest.rotation) Write(tr,"transform.set_local_rotation",rest.rotation->data());
    if (rest.scale) Write(tr,"transform.set_local_scale",rest.scale->data());
    if (rest.active) Write(copy,"prefab.set_active",&*rest.active);
    void* parentArgs[]{destination,&stay};
    if (!tr || !InvokeVoid(Contract("transform.set_parent"),tr,parentArgs)) return false;
    if (sourceModel) PrefabSources::Retain(sourceModel);
    pending.value=nullptr;
    for (const auto& [suffix,node]:subtree) paths.emplace(Join(path,suffix),node);
    if (!id.empty()) layer.aliases.emplace(id,path);
    layer.missing.clear();
    return true;
}
