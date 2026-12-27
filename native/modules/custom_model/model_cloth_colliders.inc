// All lookups are relative to one inactive, private hierarchy. Collect
// sources before adding any components, so a newly created collider never
// changes the resolution of a later native template or name.
struct Rig {
    const std::string& resource;
    const Aliases& aliases;
    const LivePrefab::Paths& paths;
    struct Collider {void *object,*transform;std::string name;};
    std::vector<Collider> colliders;

    void* Find(std::string_view name) const {
        auto path=Prefab::Scene::Relative(name,resource);
        if (auto alias=aliases.find(path);alias!=aliases.end()) path=alias->second;
        const auto it=paths.find(path);
        return it==paths.end()?nullptr:it->second;
    }

    void Scan(const Access& api,void* model) {
        if (!api.collider.type_object) return;
        bool includeInactive=true;
        void* args[]{api.collider.type_object,&includeInactive};
        auto* list=Invoke(Contract("game_object.renderers"),model,args,false);
        for (int i=0,n=ArrayLength(list);i<n;++i) {
            auto* item=ArrayValue(list,i);
            if (!item || !IsNativeObjectAlive(item)) continue;
            auto* tr=Invoke(Contract("component.get_transform"),item,nullptr,false);
            if (tr) colliders.push_back({item,tr,ObjectName(item)});
        }
    }

    void* Named(const std::string& name) const {
        if (name.empty()) return nullptr;
        auto* target=Find(name);
        void* found=nullptr;
        for (const auto& c:colliders) if (c.transform==target || c.name==name) {
            if (found) return nullptr;
            found=c.object;
        }
        return found;
    }
};

bool Enable(void* component,bool enabled) {
    void* on[]{&enabled};
    return InvokeVoid(Contract("prefab.light_set_enabled"),component,on);
}

// Read the displayed clone, not the planned JSON or the staging copy. This
// runs only on an explicit full probe or with local diagnostics enabled.
Json Configuration(void* component,bool detailed) noexcept {
    if (!component || !g_host || !g_host->field_get_value_object) return nullptr;
    try {
        ConstructionScope temporary;
        const auto& api=Api();
        if (!api.cloth.type_object) return nullptr;
        auto* data=api.Get(component,"serializeData");
        if (!data) return nullptr;
        auto* roots=api.Get(data,"rootBones");
        auto* colliders=api.Get(api.Get(data,"colliderCollisionConstraint"),"colliderList");
        // Keep automatic logcat rows small. Large collider lists and the
        // complete depth curves belong in the on-demand probe's JSON file.
        Json out=Json::object();
        if (!detailed) {
            if (int n=api.Count(roots);n>=0) out["root_count"]=n;
            if (int n=api.Count(colliders);n>=0) out["collider_count"]=n;
            return out;
        }
        out["parameters"]=Parameters(api,data);
        if (int count=api.Count(roots);count>=0) {
            auto& list=out["roots"]=Json::array();
            for (int i=0;i<count;++i) list.push_back(ObjectName(api.Item(roots,i)));
        }
        if (int count=api.Count(colliders);count>=0) {
            auto& list=out["colliders"]=Json::array();
            for (int i=0;i<count;++i) {
                auto* item=api.Item(colliders,i);
                if (!item) {list.push_back(nullptr);continue;}
                Json entry{{"name",ObjectName(item)}};
                auto* type=g_object_class(item);
                if (type==api.capsule.class_info) entry["shape"]="capsule";
                if (type==api.sphere.class_info) entry["shape"]="sphere";
                for (const char* field:{"center","size"}) {
                    Float3 v{};
                    if (api.Read(item,field,v)) entry[field]={v.x,v.y,v.z};
                }
                int32_t axis=0;
                if (api.Read(item,"direction",axis)) entry["direction"]=axis;
                for (const char* field:{"reverseDirection","alignedOnCenter","radiusSeparation"}) {
                    bool value=false;
                    if (api.Read(item,field,value)) entry[field]=value;
                }
                list.push_back(std::move(entry));
            }
        }
        return out;
    } catch (...) {return nullptr;}
}

// Only serialized geometry is inherited. Creating the component on the
// requested bone avoids introducing extra child bones into a simulated chain.
void* MakeCollider(const Access& api,const Rig& rig,const Json& spec) {
    const auto parent=spec.find("parent");
    if (parent==spec.end() || !parent->is_string()) return nullptr;
    auto* transform=rig.Find(parent->get_ref<const std::string&>());
    auto* go=transform?Invoke(Contract("component.get_game_object"),transform,nullptr,false):nullptr;
    if (!go) return nullptr;
    const auto name=Prefab::Scene::Text(spec,"template");
    void* source=nullptr;
    const BE_ResolvedClassV1* type=nullptr;
    if (!name.empty()) {
        source=rig.Named(name);
        if (!source) return nullptr;
        auto* klass=g_object_class(source);
        if (klass==api.capsule.class_info) type=&api.capsule;
        else if (klass==api.sphere.class_info) type=&api.sphere;
    } else {
        auto shape=Prefab::Scene::Text(spec,"shape","capsule");
        if (shape=="capsule") type=&api.capsule;
        else if (shape=="sphere") type=&api.sphere;
        if (type) for (const auto& item:rig.colliders) if (g_object_class(item.object)==type->class_info) {
            source=item.object;break;
        }
    }
    if (!type || !type->type_object) return nullptr;
    // If the shape is absent from this role, use the game's native defaults
    // for its unspecified fields. An explicit missing template stays local.
    void* args[]{type->type_object};
    auto* item=Invoke(Contract("prefab.add_component"),go,args,false);
    if (!item || item==source || !IsNativeObjectAlive(item)) return nullptr;
    for (const char* key:{"center","size"}) {
        Float3 value{};
        if (auto v=Prefab::Scene::Vector<3>(spec,key))
            value={(*v)[0],(*v)[1],(*v)[2]};
        else if (!api.Read(source,key,value)) continue;
        api.Set(item,key,value);
    }
    if (type==&api.capsule) {
        int32_t direction=0;
        const auto axis=spec.find("direction");
        if (axis!=spec.end() && axis->is_number_integer() && *axis>=0 && *axis<=2)
            api.Set(item,"direction",axis->get<int32_t>());
        else if (api.Read(source,"direction",direction))
            api.Set(item,"direction",direction);
        for (const char* key:{"reverseDirection","alignedOnCenter","radiusSeparation"}) {
            bool value=false;
            auto flag=spec.find(key);
            if (flag!=spec.end() && flag->is_boolean()) value=flag->get<bool>();
            else if (flag!=spec.end() && flag->is_number_integer()) value=*flag!=0;
            else if (!api.Read(source,key,value)) continue;
            api.Set(item,key,value);
        }
    }
    Enable(item,true);
    return item;
}

struct Changes {
    size_t parameters=0,created=0,skipped=0;
    bool collision=false;
    std::string Detail(const Group& group) const {
        return " parameters="+std::to_string(parameters)+"/"+std::to_string(group.parameters.size())+
            " createdColliders="+std::to_string(created)+" skippedColliders="+std::to_string(skipped);
    }
};

void Colliders(const Access& api,const Rig& rig,void* data,void* original,const Json& choice,Changes& changes) {
    if (choice==true) return;
    auto* contact=api.Get(data,"colliderCollisionConstraint");
    auto* prior=api.Get(original,"colliderCollisionConstraint");
    auto* list=api.Get(contact,"colliderList");
    auto* borrowed=api.Get(prior,"colliderList");
    if (!list || contact==prior || list==borrowed) {
        changes.skipped=choice.is_array()?choice.size():1;
        return;
    }
    // Shared foreign lists are never cleared. Keep a copy of the local
    // references so that even a managed Add failure can restore this list.
    const int count=api.Count(list);
    if (count<0) return;
    std::vector<void*> before,keep,created;
    for (int i=0;i<count;++i) before.push_back(api.Item(list,i));
    if (choice.is_array()) for (const auto& spec:choice) {
        void* item=nullptr;
        if (spec.is_string()) item=rig.Named(spec.get_ref<const std::string&>());
        else if (spec.is_object()) {
            item=MakeCollider(api,rig,spec);
            if (item) created.push_back(item);
        }
        if (!item) ++changes.skipped;
        else if (std::find(keep.begin(),keep.end(),item)==keep.end()) keep.push_back(item);
    }
    if (choice.is_array() && !choice.empty() && keep.empty()) return;
    if (keep==before || api.Replace(list,borrowed,keep)) {
        changes.collision=true;
        changes.created=created.size();
    } else {
        api.Replace(list,borrowed,before);
        for (auto* item:created) {
            Enable(item,false);
            void* discard[]{item};
            InvokeVoid(Contract("object.destroy"),nullptr,discard);
        }
        changes.skipped+=keep.size();
    }
}
