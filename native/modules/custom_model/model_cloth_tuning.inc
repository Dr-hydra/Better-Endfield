// Included inside LocalCloth. Keep profile reads and local writes on the
// same field map as prefab_lab.physics and prefab_lab.profiles.
struct ScalarField {
    const char *name,*parent=nullptr;
};
constexpr ScalarField scalarFields[]{
    {"gravity"},{"gravityFalloff"},{"animationPoseRatio"},{"blendWeight"},{"rootRotation"},
    {"rotationalInterpolation"},{"clothSimulateWeight"},
    {"anchorInertia","inertiaConstraint"},{"worldInertia","inertiaConstraint"},
    {"localInertia","inertiaConstraint"},{"depthInertia","inertiaConstraint"},
    {"movementInertiaSmoothing","inertiaConstraint"},{"friction","colliderCollisionConstraint"}
};
struct CurveField {
    const char *name,*parent,*member,*enable=nullptr;
};
constexpr CurveField curveFields[]{
    {"damping",nullptr,"damping"},{"radius",nullptr,"radius"},
    {"stiffness","distanceConstraint","stiffness"},
    {"restoration","angleRestorationConstraint","stiffness","useAngleRestoration"},
    {"limit","angleLimitConstraint","limitAngle","useAngleLimit"}
};

struct Curve {
    struct Key {float time,value,inSlope=0,outSlope=0;};
    float scale=1;
    std::vector<Key> keys;
};

// The same depth may be keyed more than once. Use the last multiplier and
// linear tangents, including at a corner where left and right slopes differ.
std::optional<Curve> CompileCurve(const Json& setting) {
    Curve curve;
    auto finite=[](const Json& x,float& v){return x.is_number() && std::isfinite(v=x.get<float>());};
    if (!setting.is_object()) {
        if (!finite(setting,curve.scale)) return {};
        return curve;
    }
    if (setting.contains("value") && !finite(setting.at("value"),curve.scale)) return {};
    auto points=setting.find("curve");
    if (points==setting.end() || points->is_null()) return curve;
    if (!points->is_array()) return {};
    std::map<float,float> samples;
    for (const auto& pair:*points) {
        float time,value;
        if (!pair.is_array() || pair.size()!=2 || !finite(pair[0],time) || !finite(pair[1],value)) return {};
        samples[time]=value;
    }
    curve.keys.reserve(samples.size());
    for (const auto& [time,value]:samples) {
        Curve::Key point{time,value};
        if (!curve.keys.empty()) {
            auto& prior=curve.keys.back();
            point.inSlope=prior.outSlope=static_cast<float>((double(value)-prior.value)/(double(time)-prior.time));
            if (!std::isfinite(point.inSlope)) return {};
        }
        curve.keys.push_back(point);
    }
    return curve;
}

// Populate boxed Keyframes by their managed fields. Neither Unity's
// serialized key layout nor its managed struct size is an ABI assumption.
void* MakeCurve(const Access& api,const Curve& curve) {
    if (!g_il2cpp_array_new || !api.keyframe.class_info || !api.curve.class_info ||
        curve.keys.empty() || curve.keys.size()>INT32_MAX) return nullptr;
    auto* keys=RootTemporary(g_il2cpp_array_new(const_cast<void*>(api.keyframe.class_info),curve.keys.size()));
    const int count=static_cast<int>(curve.keys.size());
    if (ArrayLength(keys)!=count) return nullptr;
    for (int i=0;i<count;++i) {
        const auto& key=curve.keys[i];
        void* box=ArrayValue(keys,i);
        if (!box || !api.Set(box,"m_Time",key.time) || !api.Set(box,"m_Value",key.value) ||
            !api.Set(box,"m_InTangent",key.inSlope) || !api.Set(box,"m_OutTangent",key.outSlope) ||
            !SetArrayValue(keys,i,box)) return nullptr;
    }
    auto* native=RootTemporary(g_host->object_new(g_host->context,api.curve.class_info));
    void* args[]{keys};
    if (api.Call(native,".ctor",1,args)) return native;
    // Some players strip an unused overload. Keep construction local and
    // never use an uninitialized curve or call a constructor twice.
    auto* empty=RootTemporary(g_host->object_new(g_host->context,api.curve.class_info));
    return api.Call(empty,".ctor",0,nullptr) && api.Call(empty,"set_keys",1,args)?empty:nullptr;
}

bool SetCurve(const Access& api,void* field,const Json& setting) {
    auto curve=CompileCurve(setting);
    if (!field || !curve) return false;
    // Never modify the donor's AnimationCurve, even when Import retained
    // that reference. SetValue receives a newly constructed, private curve.
    if (!curve->keys.empty()) {
        auto* native=MakeCurve(api,*curve);
        if (!native) return false;
        void* args[]{&curve->scale,native};
        if (api.Call(field,"SetValue",2,args)) return true;
        auto* prior=api.Get(field,"curve");
        if (!api.setObject || !prior || g_object_class(prior)!=api.curve.class_info) return false;
        api.setObject(field,api.Find(field,"curve"),native);
        return api.Set(field,"value",curve->scale) && api.Set(field,"useCurve",true);
    }
    return api.Set(field,"value",curve->scale) && api.Set(field,"useCurve",false);
}

Json ReadCurve(const Access& api,void* field) {
    float scale=0;
    bool enabled=false;
    if (!api.Read(field,"value",scale) || !std::isfinite(scale) || !api.Read(field,"useCurve",enabled)) return nullptr;
    if (!enabled) return scale;
    void* keys=nullptr;
    auto* curve=api.Get(field,"curve");
    if (!api.Call(curve,"get_keys",0,nullptr,&keys)) api.Call(curve,"GetKeys",0,nullptr,&keys);
    if (!keys) return nullptr;
    Json samples=Json::array();
    for (int i=0,n=ArrayLength(keys);i<n;++i) {
        auto* box=ArrayValue(keys,i);
        float time=0,value=0;
        if (!api.Read(box,"m_Time",time) || !api.Read(box,"m_Value",value) ||
            !std::isfinite(time) || !std::isfinite(value)) return nullptr;
        samples.push_back({time,value});
    }
    if (samples.empty()) return scale;
    return Json{{"value",scale},{"curve",std::move(samples)}};
}

Json Parameters(const Access& api,void* data) {
    Json values=Json::object();
    const auto parent=[&](const char* key){return key?api.Get(data,key):data;};
    for (const auto& field:scalarFields) {
        float value=0;
        if (api.Read(parent(field.parent),field.name,value) && std::isfinite(value)) values[field.name]=value;
    }
    Float3 direction{};
    if (api.Read(data,"gravityDirection",direction) &&
        std::isfinite(direction.x) && std::isfinite(direction.y) && std::isfinite(direction.z))
        values["gravityDirection"]={direction.x,direction.y,direction.z};
    for (const auto& field:curveFields) {
        auto* owner=parent(field.parent);
        bool enabled=false;
        if (field.enable && (!api.Read(owner,field.enable,enabled) || !enabled)) continue;
        auto value=ReadCurve(api,api.Get(owner,field.member));
        if (!value.is_null()) values[field.name]=std::move(value);
    }
    return values;
}

// A cross-character profile carries only plain values. Never hand out
// foreign object pointers, solver references, bone paths or cached teams.
Json ReadProfile(void* model,std::string_view name) {
    if (!model || name.empty()) return nullptr;
    ConstructionScope temporary;
    const auto& api=Api();
    if (!api.cloth.type_object) return nullptr;
    Json result;
    for (const auto& src:Sources(api,model)) if (src.name==name) {
        auto values=Parameters(api,src.data);
        if (values.empty() || (!result.is_null() && result!=values)) return nullptr;
        result=std::move(values);
    }
    return result;
}

// Each override is independent. When editing an existing private component
// there is no second configuration that needs protection from Import.
size_t Tune(const Access& api,void* data,void* original,const Json& settings) {
    size_t applied=0;
    const auto owned=[&](const char* parent)->void* {
        if (!parent) return data;
        auto* value=api.Get(data,parent);
        return original && value==api.Get(original,parent)?nullptr:value;
    };
    for (const auto& field:scalarFields) {
        auto it=settings.find(field.name);
        if (it==settings.end() || !it->is_number()) continue;
        const auto value=it->get<float>();
        if (std::isfinite(value) && api.Set(owned(field.parent),field.name,value)) ++applied;
    }
    if (auto direction=Prefab::Scene::Vector<3>(settings,"gravityDirection")) {
        const auto& v=*direction;
        if (api.Set(data,"gravityDirection",Float3{v[0],v[1],v[2]})) ++applied;
    }
    for (const auto& field:curveFields) {
        auto it=settings.find(field.name);
        if (it==settings.end()) continue;
        auto* target=owned(field.parent);
        auto* value=api.Get(target,field.member);
        if (!value || (original && value==api.Get(field.parent?api.Get(original,field.parent):original,field.member)))
            continue;
        if (SetCurve(api,value,*it) && (!field.enable || api.Set(target,field.enable,true))) ++applied;
    }
    return applied;
}
