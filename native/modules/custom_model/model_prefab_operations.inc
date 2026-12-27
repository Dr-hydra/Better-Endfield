// Static plan edits run only on an unpublished, inactive copy. The original
// (including a borrowed character's template) is always a read-only donor.
namespace LocalScene {
using namespace Prefab::Scene;
using Paths=LivePrefab::Paths;

struct Result {
    size_t applied=0,skipped=0,profiles=0,cloth=0;
    std::shared_ptr<Aliases> aliases;
};
void* Lookup(const Paths& paths,const std::string& path) {
    const auto it=paths.find(path);
    return it!=paths.end()?it->second:nullptr;
}
void* Object(void* tr) {
    return tr?Invoke(Contract("component.get_game_object"),tr,nullptr,false):nullptr;
}
void* Component(void* tr,void* type) {
    if (!tr || !type) return nullptr;
    void* args[]{type};
    return Invoke(Contract("component.get_component"),tr,args,false);
}
void* RendererType(std::string_view kind) {
    if (kind=="SkinnedMeshRenderer") return g_skinned_renderer_class.type_object;
    if (kind=="MeshRenderer") return g_static_renderer_class.type_object;
    if (kind=="Renderer") return ModelRendererType();
    return nullptr;
}
void* VisualType(std::string_view kind) {
    if (auto* type=RendererType(kind)) return type;
    if (kind!="Light" && kind!="ParticleSystem" && kind!="TrailRenderer" && kind!="ParticleSystemRenderer")
        return nullptr;
    if (!g_host || !g_host->resolve_class) return nullptr;
    BE_ResolvedClassV1 result{};
    const char* module=kind.starts_with("Particle")?"UnityEngine.ParticleSystemModule.dll":"UnityEngine.CoreModule.dll";
    if (g_host->resolve_class(g_host->context,module,"UnityEngine",std::string(kind).c_str(),&result)!=BE_Result_Ok)
        return nullptr;
    return result.type_object;
}
bool Write(void* obj,const char* key,void* value) {
    void* args[]{value};
    return obj && InvokeVoid(Contract(key),obj,args);
}
bool Scalar(void* obj,const char* key,const Json& data,const char* field) {
    auto it=data.find(field);
    if (it==data.end() || !it->is_number()) return false;
    auto v=it->get<float>();
    return std::isfinite(v) && Write(obj,key,&v);
}
bool Flag(void* obj,const char* key,const Json& data,const char* field) {
    auto it=data.find(field);
    if (it==data.end() || !it->is_boolean()) return false;
    auto v=it->get<bool>();
    return Write(obj,key,&v);
}
bool Color(void* obj,const char* key,const Json& data,const char* field) {
    auto v=Vector<4>(data,field);
    return v && Write(obj,key,v->data());
}
bool Visual(void* tr,const std::string& op,const Json& data) {
    const bool light=op=="set_light",trail=op=="set_trail";
    auto* type=VisualType(light?"Light":trail?"TrailRenderer":"ParticleSystem");
    if (!type) return false;
    auto* obj=Component(tr,type);
    bool changed=false;
    // New lights are local to the inactive hierarchy. Particle systems and
    // trails use authored native renderers/materials, including copied FX.
    if (!obj && light && data.value("create",true)) {
        void* go=Object(tr);
        void* args[]{type};
        if (go) obj=Invoke(Contract("prefab.add_component"),go,args);
        changed=obj!=nullptr;
    }
    if (!obj) return false;
    if (light) {
        const auto kind=Text(data,"type");
        if (kind=="spot" || kind=="point") {
            int32_t n=kind=="spot"?0:2;
            changed|=Write(obj,"prefab.light_type",&n);
        }
        changed|=Color(obj,"prefab.set_color",data,"color");
        changed|=Scalar(obj,"prefab.set_intensity",data,"intensity");
        changed|=Scalar(obj,"prefab.set_range",data,"range");
        changed|=Scalar(obj,"prefab.spot_angle",data,"spot_angle");
        changed|=Flag(obj,"prefab.light_set_enabled",data,"enabled");
    } else if (trail) {
        changed|=Flag(obj,"renderer.set_enabled",data,"enabled");
        changed|=Scalar(obj,"prefab.trail_time",data,"time");
        changed|=Scalar(obj,"prefab.start_width",data,"start_width");
        changed|=Scalar(obj,"prefab.end_width",data,"end_width");
    } else {
        changed|=Flag(obj,"prefab.play_on_awake",data,"play_on_awake");
        changed|=Color(obj,"prefab.start_color",data,"start_color");
        changed|=Scalar(obj,"prefab.start_size",data,"start_size");
    }
    return changed;
}

// Mirror the common serialized properties through typed Unity setters.
// Never treat a field string supplied by a package as a method to invoke.
bool Property(void* tr,const Json& op,bool root) {
    const auto kind=Text(op,"component","Transform"),key=Text(op,"field");
    const auto& value=op.at("value");
    const auto flag=[&](void* target,const char* method) {
        if (value.is_boolean()) return Flag(target,method,op,"value");
        if (value!=0 && value!=1) return false;
        bool enabled=value==1;
        return Write(target,method,&enabled);
    };
    if (kind=="GameObject" && key=="m_IsActive" && !root) return flag(Object(tr),"prefab.set_active");
    if (kind=="GameObject" && key=="m_Layer" && value.is_number_integer() && value>=0 && value<32) {
        auto index=value.get<int32_t>();
        return Write(Object(tr),"prefab.layer",&index);
    }
    if (kind=="Transform") {
        const auto dot=key.find('.');
        if (dot==key.npos || dot+2!=key.size()) return false;
        const auto field=key.substr(0,dot);
        const bool position=field=="m_LocalPosition";
        if (!position && field!="m_LocalScale") return false;
        const auto i=std::string_view("xyz").find(key.back());
        if (i>=3 || !value.is_number()) return false;
        Float3 v{};
        if (!InvokeValue(Contract(position?"visual.get_local_position":"skeleton.get_local_scale"),tr,nullptr,v)) return false;
        auto f=value.get<float>();if (!std::isfinite(f)) return false;
        (i==0?v.x:i==1?v.y:v.z)=f;
        return Write(tr,position?"transform.set_local_position":"transform.set_local_scale",&v);
    }
    auto* obj=Component(tr,VisualType(kind));
    if (!obj) return false;
    if (kind=="Light") {
        if (key=="m_Enabled") return flag(obj,"prefab.light_set_enabled");
        if (key=="m_Intensity") return Scalar(obj,"prefab.set_intensity",op,"value");
        if (key=="m_Range") return Scalar(obj,"prefab.set_range",op,"value");
        if (key=="m_SpotAngle") return Scalar(obj,"prefab.spot_angle",op,"value");
    } else if (kind=="ParticleSystem") {
        if (key=="playOnAwake") return flag(obj,"prefab.play_on_awake");
    } else {
        if (key=="m_Enabled") return flag(obj,"renderer.set_enabled");
        if (key=="m_ReceiveShadows") return flag(obj,"prefab.receive_shadows");
        if (key=="m_UpdateWhenOffscreen" && kind=="SkinnedMeshRenderer") return flag(obj,"prefab.update_offscreen");
        if (key=="m_SortingOrder" && value.is_number_integer() && value>=INT32_MIN && value<=INT32_MAX) {
            auto n=value.get<int32_t>();
            return Write(obj,"prefab.sorting_order",&n);
        }
    }
    return false;
}
bool Reference(void* tr,const Json& op,const Paths& paths,const LivePrefab::Layer& layer) {
    const auto kind=Text(op,"component"),field=Text(op,"field");
    if (Text(op,"reference_component","Transform")!="Transform" || !op.contains("reference")) return false;
    void* value=nullptr;
    if (!op["reference"].is_null()) {
        if (!op["reference"].is_string()) return false;
        value=Lookup(paths,layer.Path(Text(op,"reference")));
        if (!value) return false;
    }
    if (kind=="SkinnedMeshRenderer" && field=="m_RootBone")
        return Write(Component(tr,RendererType(kind)),"prefab.root_bone",value);
    if (field=="m_ProbeAnchor") return Write(Component(tr,RendererType(kind)),"prefab.probe_anchor",value);
    return false;
}
#include "model_prefab_hierarchy.inc"
#include "model_prefab_materials.inc"

bool Apply(const Plan& plan,void* model,void* holder,Paths& paths,LivePrefab::Layer& layer,
           const Operation& op,Result& result) {
    const auto& data=op.data;
    if (op.kind=="create") {
        auto name=Text(data,"name");
        if (name.empty() || name.find('/')!=name.npos) return false;
        return layer.AddNode({Text(data,"id",name),name,Text(data,"parent"),Pose(data)},paths,false);
    }
    if (op.kind=="copy") return Copy(plan,holder,paths,layer,data);
    auto path=layer.Path(data.at("path").get<std::string>());
    void* tr=Lookup(paths,path);if (!tr) return false;
    if (op.action) {
        layer.transforms[path].Set(tr);
        return layer.Act(model,*op.action,&paths);
    }
    if (op.kind=="reparent") return Reparent(path,paths,layer,data);
    if (op.kind=="set_material") return Material(plan,model,tr,data,result);
    if (op.kind=="set_property") return Property(tr,data,path.empty());
    if (op.kind=="set_reference") return Reference(tr,data,paths,layer);
    if (op.kind=="set_light" || op.kind=="set_trail" || op.kind=="set_particle")
        return Visual(tr,op.kind,data);
    return false;
}

void Build(void* model,void* holder,const Plan& plan,const std::string& resource,Result& result) {
    Paths paths;
    if (!plan.entries.empty() && !ReadResourceTransforms(model,paths)) return;
    auto aliases=std::make_shared<Aliases>();
    for (const auto& entry:plan.entries) {
        if (entry.nodes.empty() && entry.operations.empty()) continue;
        LivePrefab::Layer layer(entry,resource);
        layer.aliases.swap(*aliases);
        layer.Bind(model,paths,false,true);
        result.applied+=layer.created.size();
        for (const auto& node:entry.nodes) if (!layer.aliases.contains(node.id)) {
            ++result.skipped;
            Log("BEM local node skipped resource="+resource+" node="+node.id);
        }
        for (const auto& op:entry.operations) {
            try {
                if (Apply(plan,model,holder,paths,layer,op,result)) {++result.applied;continue;}
            } catch (const std::exception&) {}
            ++result.skipped;
            Log("BEM local operation skipped resource="+resource+" entry="+entry.id+
                " op="+op.kind+" path="+Text(op.data,"path")+" source="+Text(op.data,"source",Text(op.data,"profile")));
        }
        layer.aliases.swap(*aliases);
    }
    result.aliases=aliases;
    if (plan.cloth.empty()) return;
    const Plan* current=&plan;
    Plan resolved;
    if (std::any_of(plan.cloth.begin(),plan.cloth.end(),[](const auto& group){return !group.profile.empty();})) {
        resolved.cloth=plan.cloth;
        std::unordered_map<std::string,Json> cache;
        for (auto& group:resolved.cloth) if (!group.profile.empty()) {
            auto [it,first]=cache.try_emplace(group.profile);
            if (first) try {
                const auto* spec=plan.Source(group.profile,"native-cloth");
                auto* src=spec?PrefabSources::Get(Text(*spec,"source"),Text(*spec,"resource","world")):nullptr;
                if (src && !Text(*spec,"name").empty()) it->second=LocalCloth::ReadProfile(src,Text(*spec,"name"));
            } catch (const std::exception&) {}
            if (it->second.is_object() && !it->second.empty()) {
                for (const auto& [name,value]:it->second.items()) if (!group.parameters.contains(name))
                    group.parameters[name]=value;
                ++result.profiles;
            } else {
                ++result.skipped;
                Log("BEM native cloth profile unavailable resource="+resource+" profile="+group.profile);
            }
        }
        current=&resolved;
    }
    result.cloth=LocalCloth::Build(model,holder,*current,resource,*aliases,paths);
    result.skipped+=plan.cloth.size()-std::min(plan.cloth.size(),result.cloth);
}
} // namespace LocalScene
