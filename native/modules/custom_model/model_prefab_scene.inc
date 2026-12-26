// Per-instance visual actions. All objects are reached from the delivered
// character root. No scene-wide name lookup and no calls into package code.
namespace LivePrefab {
using ScenePlan=Prefab::Scene::Plan;
using Action=Prefab::Events::Action;
using Paths=std::unordered_map<std::string,void*>;
std::unordered_map<std::string,std::shared_ptr<const ScenePlan>> plans;
BE_ResolvedClassV1 light_class{};
std::vector<WeakObject> templates;
void Track(void* asset) {
    if (!asset || plans.empty() || std::any_of(templates.begin(),templates.end(),
        [&](const WeakObject& ref){return ref.Is(asset);})) return;
    WeakObject ref;if (ref.Set(asset)) templates.emplace_back(std::move(ref));
}

void Compile(const ModRegistry& registry) {
    plans.clear();
    std::vector<std::string> warnings;
    for (const auto& mod:registry.enabled) if (mod.adapter && mod.adapter->bem2) {
        for (const auto* role:{mod.adapter->world_resource,mod.adapter->ui_resource}) {
            if (!role || !*role || plans.contains(role)) continue;
            try {
                auto program=Prefab::Scene::Compile(mod,role,warnings);
                if (program) plans.emplace(role,std::move(program));
            } catch (const std::exception& e) {Log("Optional prefab scene "+std::string(role)+" "+e.what());}
        }
    }
    for (const auto& warning:warnings) Log("Prefab rule skipped "+warning);
}

// On exit restore just the fields still carrying this layer's writes. A newer
// animation sample or another component's update takes precedence.
using Field=std::array<float,4>;
struct Change {
    WeakObject target;
    const char* getter{};
    const char* setter{};
    Field original{},last{};
    size_t width{};
    bool flag{};
    bool Read(void* object,Field& value) const {
        if (flag) {
            uint8_t v=0;
            if (!InvokeValue(Contract(getter),object,nullptr,v)) return false;
            value[0]=v?1.f:0.f;return true;
        }
        if (width==1) return InvokeValue(Contract(getter),object,nullptr,value[0]);
        if (width==3) {
            Float3 v{};
            if (!InvokeValue(Contract(getter),object,nullptr,v)) return false;
            value={v.x,v.y,v.z,0};return true;
        }
        Float4 v{};
        if (!InvokeValue(Contract(getter),object,nullptr,v)) return false;
        value={v.x,v.y,v.z,v.w};return true;
    }
    bool Write(void* object,const Field& value) const {
        auto v=value;
        bool b=v[0]!=0;
        void* args[]{flag?static_cast<void*>(&b):static_cast<void*>(v.data())};
        return InvokeVoid(Contract(setter),object,args);
    }
    void Restore() const {
        auto* object=target.Get();
        Field current{};
        if (object && Read(object,current) && current==last) Write(object,original);
    }
};

#include "model_prefab_motion.inc"

BE_ResolvedClassV1 particle_class{};
std::optional<int32_t> particle_stop_mode;
bool resolved_particle_mode=false;
bool StopParticle(void* object) {
    bool children=false;
    void* params[]{&children};
    if (InvokeVoid(Contract("prefab.particle_stop"),object,params)) return true;
    // Some builds retain only the overload used by the Actions module.
    // Read the literal through the game's enum metadata, never by offset.
    if (!resolved_particle_mode) {
        resolved_particle_mode=true;
        BE_ResolvedClassV1 type{};
        using FindField=void*(*)(const void*,const char*);
        auto find=reinterpret_cast<FindField>(GetProcAddress(GetModuleHandleW(L"GameAssembly.dll"),
                                                            "il2cpp_class_get_field_from_name"));
        if (find && g_host->resolve_class && g_host->field_get_value_object &&
            g_host->resolve_class(g_host->context,"UnityEngine.ParticleSystemModule.dll","UnityEngine",
                "ParticleSystemStopBehavior",&type)==BE_Result_Ok && type.class_info) {
            const auto* field=find(type.class_info,"StopEmitting");
            int32_t value=0;
            if (field && Unbox(g_host->field_get_value_object(g_host->context,field,nullptr),value))
                particle_stop_mode=value;
        }
    }
    if (!particle_stop_mode) return false;
    auto mode=*particle_stop_mode;
    void* args[]{&children,&mode};
    return InvokeVoid(Contract("prefab.particle_stop_mode"),object,args);
}

struct Layer {
    const Prefab::Scene::Entry* entry{};
    std::unique_ptr<MotionBinding> motion;
    Prefab::Events::Instance events;
    std::unordered_map<std::string,std::string> aliases;
    std::unordered_map<std::string,WeakObject> transforms;
    std::vector<Change> edits;
    std::unordered_set<std::string> missing;
    std::vector<WeakObject> created;
    std::vector<WeakObject> startedParticles;
    explicit Layer(const Prefab::Scene::Entry& spec):entry(&spec),events(spec.events) {}

    bool Put(void* object,const char* getter,const char* setter,Field value,size_t width,bool flag=false) {
        const auto* contract=Contract(setter);
        if (!object || !contract || !contract->resolved) return false;
        auto at=std::find_if(edits.begin(),edits.end(),[&](const Change& edit) {
            return edit.setter==std::string_view(setter) && edit.target.Is(object);
        });
        if (at==edits.end()) {
            Change sample;
            sample.getter=getter;sample.setter=setter;sample.width=width;sample.flag=flag;
            if (sample.Read(object,sample.original) && sample.target.Set(object)) {
                edits.push_back(std::move(sample));at=std::prev(edits.end());
            } else {
                // Getter stripping is not evidence of a failed write.
                return sample.Write(object,value);
            }
        }
        if (!at->Write(object,value)) return false;
        at->last=value;
        return true;
    }
    std::string Path(const std::string& name) const {
        if (name==".") return {};
        const auto it=aliases.find(name);
        return it==aliases.end()?name:it->second;
    }
    bool Act(void* root,const Action& action) {
        const auto path=Path(action.path);
        if (missing.contains(path)) return false;
        auto& target=transforms[path];
        void* tr=target.Get();
        if (!tr) {
            Paths current;
            if (!ReadResourceTransforms(root,current)) return false;
            auto found=current.find(path);
            if (found==current.end() || !found->second) {missing.insert(path);return false;}
            tr=found->second;target.Set(tr);
        }
        bool changed=false;
        if (action.kind==Action::Kind::Active && action.active) {
            void* object=Invoke(Contract("component.get_game_object"),tr,nullptr,false);
            // Do not let a visual action deactivate the entire native entity.
            if (path.empty()) return false;
            return Put(object,"audit.active_self","prefab.set_active",{*action.active?1.f:0.f},1,true);
        }
        if (action.kind==Action::Kind::Trs) {
            if (action.position) {const auto& v=*action.position;
                changed|=Put(tr,"visual.get_local_position","transform.set_local_position",{v[0],v[1],v[2]},3);}
            if (action.rotation) changed|=Put(tr,"skeleton.get_local_rotation","transform.set_local_rotation",*action.rotation,4);
            if (action.scale) {const auto& v=*action.scale;
                changed|=Put(tr,"skeleton.get_local_scale","transform.set_local_scale",{v[0],v[1],v[2]},3);}
        } else if (action.kind==Action::Kind::Particle && action.playing) {
            if (!particle_class.type_object && g_host->resolve_class)
                g_host->resolve_class(g_host->context,"UnityEngine.ParticleSystemModule.dll","UnityEngine",
                    "ParticleSystem",&particle_class);
            if (!particle_class.type_object) return false;
            void* args[]{particle_class.type_object};
            auto* particle=Invoke(Contract("component.get_component"),tr,args,false);
            if (!particle || !IsNativeObjectAlive(particle)) return false;
            if (!*action.playing) {
                if (!StopParticle(particle)) return false;
                std::erase_if(startedParticles,[&](const WeakObject& p){return p.Is(particle);});
                return true;
            }
            uint8_t playing=0;
            const bool known=Unbox(Invoke(Contract("prefab.particle_playing"),particle,nullptr,false),playing);
            if (known && playing) return true;
            bool children=false;
            void* playArgs[]{&children};
            if (!InvokeVoid(Contract("prefab.particle_play"),particle,playArgs)) return false;
            // Do not claim an already running game effect or a sibling emitter.
            if (known && std::none_of(startedParticles.begin(),startedParticles.end(),
                    [&](const WeakObject& p){return p.Is(particle);})) {
                WeakObject lease;
                if (lease.Set(particle)) startedParticles.push_back(std::move(lease));
            }
            return true;
        } else if (action.kind==Action::Kind::Light) {
            if (!light_class.type_object && g_host->resolve_class)
                g_host->resolve_class(g_host->context,"UnityEngine.CoreModule.dll","UnityEngine","Light",&light_class);
            if (!light_class.type_object) return false;
            void* args[]{light_class.type_object};
            void* light=Invoke(Contract("component.get_component"),tr,args,false);
            if (!light || !IsNativeObjectAlive(light)) return false;
            if (action.enabled) changed|=Put(light,"prefab.light_enabled","prefab.light_set_enabled",
                {*action.enabled?1.f:0.f},1,true);
            if (action.intensity) changed|=Put(light,"prefab.intensity","prefab.set_intensity",{*action.intensity},1);
            if (action.range) changed|=Put(light,"prefab.range","prefab.set_range",{*action.range},1);
            if (action.color) changed|=Put(light,"prefab.color","prefab.set_color",*action.color,4);
        }
        return changed;
    }
    void Create(const Prefab::Scene::Node& node,void* parent,const std::string& path,Paths& paths) {
        const auto* ctor=Contract("game_object.ctor");
        if (!ctor || !ctor->resolved || !g_game_object_class.class_info) return;
        ConstructionScope own;
        auto* obj=NewAsset(g_game_object_class.class_info);
        if (!obj || !InvokeVoid(ctor,obj,nullptr)) return;
        auto* title=NewString(node.name.c_str());
        void* titleArgs[]{title};
        if (!title || !InvokeVoid(Contract("object.set_name"),obj,titleArgs)) return;
        auto* tr=Invoke(Contract("game_object.get_transform"),obj,nullptr);
        bool stay=false;void* args[]{parent,&stay};
        if (!tr || !InvokeVoid(Contract("transform.set_parent"),tr,args)) return;
        const auto p=node.rest.position.value_or(std::array<float,3>{});
        const auto q=node.rest.rotation.value_or(std::array<float,4>{0,0,0,1});
        const auto s=node.rest.scale.value_or(std::array<float,3>{1,1,1});
        SetTransformRest(tr,{p[0],p[1],p[2],q[0],q[1],q[2],q[3],s[0],s[1],s[2]});
        if (node.rest.active && !*node.rest.active) {
            bool active=false;void* enable[]{&active};InvokeVoid(Contract("prefab.set_active"),obj,enable);
        }
        WeakObject lease;
        if (!lease.Set(obj)) return;
        created.emplace_back(std::move(lease));
        paths[path]=tr;
        own.published=true;
    }
    void Bind(void* root,Paths& paths,bool assembled) {
        std::vector<const Prefab::Scene::Node*> pending;
        for (const auto& n:entry->nodes) pending.push_back(&n);
        while (!pending.empty()) {
            const auto before=pending.size();
            std::erase_if(pending,[&](const auto* node) {
                const auto parent=Path(node->parent);
                const auto found=paths.find(parent);
                if (found==paths.end() || !found->second) return false;
                const auto path=parent.empty()?node->name:parent+"/"+node->name;
                if (!assembled && !paths.contains(path)) Create(*node,found->second,path,paths);
                if (paths.contains(path) && paths.at(path)) {
                    aliases.try_emplace(node->id,path);
                    transforms[path].Set(paths.at(path));
                }
                return true;
            });
            if (before==pending.size()) break;
        }
        if (!assembled) for (const auto& action:entry->operations) {
            const auto path=Path(action.path);
            if (auto found=paths.find(path);found!=paths.end()) transforms[path].Set(found->second);
            Act(root,action);
        }
    }
    void BindMotion(void* asset,const Paths& paths) {
        auto* source=events.Motion();
        if (!source) return;
        motion=std::make_unique<MotionBinding>();
        for (const auto& name:source->paths) motion->targets.try_emplace(Path(name));
        motion->Resolve(paths);
        auto path=Path(source->animator);
        auto at=paths.find(path);
        if (path.empty()) motion->animator.Set(FindAnimator(asset));
        else if (at!=paths.end() && at->second) motion->animator.Set(FindAnimator(asset,at->second));
        motion->retry=motion->nextRebind=GetTickCount64()+500;
    }
    void Animate(void* asset,uint64_t now) {
        auto* source=events.Motion();
        if (!source || !motion) return;
        auto sample=motion->Sample(asset,Path(source->animator),source->layer,now);
        events.Animate(sample,now,[&](const Action& a){return Act(asset,a);},
            [&](const Action& a){return motion->Apply(asset,Path(a.path),a);});
    }
    void Restore(size_t keep=0) {
        while (edits.size()>keep) {edits.back().Restore();edits.pop_back();}
    }
    void Clear() {
        for (const auto& p:startedParticles) if (auto* particle=p.Get()) {
            uint8_t playing=0;
            if (Unbox(Invoke(Contract("prefab.particle_playing"),particle,nullptr,false),playing) && playing)
                StopParticle(particle);
        }
        startedParticles.clear();
        Restore();
        for (auto it=created.rbegin();it!=created.rend();++it)
            if (void* live=it->Get()) DestroyUnityObject(live);
        created.clear();transforms.clear();aliases.clear();
    }
};

struct Instance {
    WeakObject root;
    std::string resource;
    std::shared_ptr<const ScenePlan> plan;
    std::vector<Layer> layers;
    bool awake{},running{},animated{};
    uint64_t next_visibility=0;
    void RestoreMotion() {
        if (animated) for (auto it=layers.rbegin();it!=layers.rend();++it)
            if (it->motion) it->motion->Restore();
    }
    void Animate(void* asset,uint64_t now) {
        if (!awake || !animated) return;
        uint8_t visible=1;
        if (InvokeValue(Contract("audit.active_hierarchy"),asset,nullptr,visible) && !visible) {
            End(asset,now);
            return;
        }
        for (auto& layer:layers) if (layer.motion) {
            layer.Animate(asset,now);
            running|=layer.events.HasTimers();
        }
    }
    void End(void* asset,uint64_t now) {
        RestoreMotion();
        for (auto it=layers.rbegin();it!=layers.rend();++it) {
            if (it->events.Active()) it->events.Exit(now,[&](const Action& a){return it->Act(asset,a);});
            it->Clear();
        }
        layers.clear();running=false;awake=false;animated=false;
    }
    void Update(void* asset,uint64_t now) {
        if (now>=next_visibility) {
            next_visibility=now+100;
            uint8_t visible=1;
            if (InvokeValue(Contract("audit.active_hierarchy"),asset,nullptr,visible) && !visible) {
                if (awake) End(asset,now);
                return;
            }
            if (!awake) {
                Paths paths;
                if (!ReadResourceTransforms(asset,paths)) return;
                // A matching route is only an offer. If a bundle failed to
                // open, a native clone can still use its local scene edits.
                const bool assembled=std::any_of(g_completed.begin(),g_completed.end(),[&](const auto& record) {
                    return record.private_prefab && record.selection_key==plan->selection && record.root.Is(asset);
                });
                for (const auto& entry:plan->entries) {
                    auto& layer=layers.emplace_back(entry);
                    layer.Bind(asset,paths,assembled);
                    layer.BindMotion(asset,paths);
                    animated|=bool(layer.motion);
                    layer.events.Enter(now,[&](const Action& a){return layer.Act(asset,a);},plan->choices);
                    running|=layer.events.HasTimers();
                }
                awake=true;
            }
        }
        if (awake && running) {
            running=false;
            for (auto& layer:layers) if (layer.events.HasTimers()) {
                layer.events.Tick(now,[&](const Action& a){return layer.Act(asset,a);});
                running|=layer.events.HasTimers();
            }
        }
    }
};

std::vector<Instance> instances;
void Observe(void* asset,std::string_view resource) {
    if (!asset || plans.empty()) return;
    const auto found=plans.find(std::string(resource));
    if (found==plans.end()) return;
    auto at=std::find_if(instances.begin(),instances.end(),[&](const Instance& entry){return entry.root.Is(asset);});
    if (at!=instances.end()) return;
    Instance item;
    if (!item.root.Set(asset)) return;
    item.resource=resource;item.plan=found->second;
    instances.emplace_back(std::move(item));
}
// On both platforms the native PlayerLoop runs the old pose cleanup
// before animation, and the new pose after retargeting, before skinning.
void MotionPhase(bool restore) {
    if (instances.empty()) return;
    auto now=GetTickCount64();
    for (auto& item:instances) if (item.animated) {
        if (restore) item.RestoreMotion();
        else if (auto* root=item.root.Get()) item.Animate(root,now);
    }
}
void Tick(bool stop,bool pumpMotion=false) {
    if (instances.empty()) return;
    const auto now=GetTickCount64();
    std::erase_if(instances,[&](Instance& item) {
        const auto current=plans.find(item.resource);
        const bool stale=stop || current==plans.end() || item.plan->selection!=current->second->selection;
        if (!stale && !item.running && !(pumpMotion && item.animated) && now<item.next_visibility) return false;
        ConstructionScope temporary;
        auto* root=item.root.Get();
        if (!root) return true;
        if (stale) {
            item.End(root,now);
            if (stop || current==plans.end()) return true;
            // An older private model can remain visible during reload or
            // until UI closes. Never run the next model's rules on it.
            if (std::any_of(g_completed.begin(),g_completed.end(),[&](const auto& record) {
                    return record.private_prefab && record.selection_key!=current->second->selection && record.root.Is(root);
                })) return true;
            item.plan=current->second;item.next_visibility=0;
        }
        if (pumpMotion) item.RestoreMotion();
        item.Update(root,now);
        if (pumpMotion) item.Animate(root,now);
        return false;
    });
}
} // namespace LivePrefab
