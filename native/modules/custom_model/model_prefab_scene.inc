// Per-instance visual actions. All objects are reached from the delivered
// character root. No scene-wide name lookup and no calls into package code.
namespace LivePrefab {
using ScenePlan=Prefab::Scene::Plan;
using Action=Prefab::Events::Action;
using Paths=std::unordered_map<std::string,void*>;
std::unordered_map<std::string,std::shared_ptr<const ScenePlan>> plans;
#include "model_prefab_context.inc"
BE_ResolvedClassV1 light_class{};
std::vector<WeakObject> templates;
// Only call this for a GameObject explicitly created by this layer. The
// current construction scope may belong to a later tick, so its list of
// brand-new assets cannot be used to release a prior instance's nodes.
void DiscardNode(void* node) {
    if (!IsGameObjectResource(node) || !IsNativeObjectAlive(node)) return;
    bool off=false;void* inactive[]{&off};void* destroy[]{node};
    InvokeVoid(Contract("prefab.set_active"),node,inactive);
    InvokeVoid(Contract("object.destroy"),nullptr,destroy);
}
void Track(void* asset) {
    if (!asset || plans.empty() || std::any_of(templates.begin(),templates.end(),
        [&](const WeakObject& ref){return ref.Is(asset);})) return;
    WeakObject ref;if (ref.Set(asset)) templates.emplace_back(std::move(ref));
}

void Compile(const ModRegistry& registry) {
    plans.clear();
    event_observations.clear();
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
    Battle::Enable(std::any_of(plans.begin(),plans.end(),[](const auto& item){return item.second->has_battle;}));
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
#include "model_prefab_effects.inc"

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
    std::optional<EventOwner> owner;
    std::unique_ptr<MotionBinding> motion;
    Prefab::Events::Instance events;
    Prefab::Scene::Aliases aliases;
    std::string resource;
    std::unordered_map<std::string,WeakObject> transforms;
    std::vector<Change> edits;
    std::vector<SlotBlock> materialBlocks;
    std::unordered_map<std::string,uint64_t> missing;
    std::vector<WeakObject> created;
    std::vector<WeakObject> startedParticles;
    explicit Layer(const Prefab::Scene::Entry& spec,std::string name={}):
        entry(&spec),events(spec.events),resource(std::move(name)) {}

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
        auto path=Prefab::Scene::Relative(name,resource);
        if (auto it=aliases.find(path);it!=aliases.end()) return it->second;
        if (auto slash=path.find('/');slash!=path.npos) {
            if (auto it=aliases.find(path.substr(0,slash));it!=aliases.end()) return it->second+path.substr(slash);
        }
        return path;
    }
    static void* UniqueHost(const Paths& paths,const std::string& name) {
        const auto suffix="/"+name;
        void* match=nullptr;
        for (const auto& [key,node]:paths) if (key==name || key.ends_with(suffix)) {
            if (!node || match) return nullptr;
            match=node;
        }
        return match;
    }
    void BindVisuals(const Paths& paths) {
        // All entries on this clone already share a hierarchy index. Keep
        // only the transforms touched by compiled actions. Late attachments
        // can still resolve on the first event after they appear.
        const auto* targets=events.Targets();
        if (!targets) return;
        for (const auto& target:targets->paths) {
            auto path=Path(target);
            if (auto at=paths.find(path);at!=paths.end() && at->second) transforms[path].Set(at->second);
        }
        for (const auto& group:targets->cloth_groups)
            if (auto* tr=UniqueHost(paths,group)) transforms[group].Set(tr);
    }
    bool Act(void* root,const Action& action,const Paths* index=nullptr) {
        const auto path=action.cloth_group.empty()?Path(action.path):"BE_Cloth_"+action.cloth_group;
        if (auto at=missing.find(path);at!=missing.end()) {
            if (!index && GetTickCount64()<at->second) return false;
            missing.erase(at);
        }
        auto& target=transforms[path];
        void* tr=target.Get();
        if (!tr) {
            Paths current;
            if (!index) {
                if (!ReadResourceTransforms(root,current)) return false;
                index=&current;
            }
            if (action.cloth_group.empty()) {
                auto found=index->find(path);
                if (found!=index->end()) tr=found->second;
            } else {
                tr=UniqueHost(*index,path);
            }
            if (!tr) {missing[path]=GetTickCount64()+500;return false;}
            target.Set(tr);
        }
        bool changed=false;
        if (action.kind==Action::Kind::Material) return ApplyProperty(materialBlocks,tr,action);
        if (action.kind==Action::Kind::Cloth || action.kind==Action::Kind::Trail) {
            const bool cloth=action.kind==Action::Kind::Cloth;
            void* args[]{cloth?ClassType(cloth_class,"BeyondBoneCloth",true):ClassType(trail_class,"TrailRenderer")};
            void* item=args[0]?Invoke(Contract("component.get_component"),tr,args,false):nullptr;
            if (!item || !IsNativeObjectAlive(item)) return false;
            if (cloth) return action.enabled && Put(item,"prefab.light_enabled","prefab.light_set_enabled",
                {*action.enabled?1.f:0.f},1,true);
            if (action.enabled) changed|=Put(item,"renderer.get_enabled","renderer.set_enabled",
                {*action.enabled?1.f:0.f},1,true);
            if (action.trail_time) changed|=Put(item,"prefab.get_trail_time","prefab.trail_time",{*action.trail_time},1);
            if (action.start_width) changed|=Put(item,"prefab.get_start_width","prefab.start_width",{*action.start_width},1);
            if (action.end_width) changed|=Put(item,"prefab.get_end_width","prefab.end_width",{*action.end_width},1);
            return changed;
        }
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
    bool AddNode(const Prefab::Scene::Node& node,Paths& paths,bool assembled) {
        const auto parent=Path(node.parent);
        const auto found=paths.find(parent);
        if (found==paths.end() || !found->second) return false;
        const auto path=parent.empty()?node.name:parent+"/"+node.name;
        if (!assembled && !paths.contains(path)) Create(node,found->second,path,paths);
        if (auto at=paths.find(path);at!=paths.end() && at->second) {
            if (!node.id.empty()) aliases.try_emplace(node.id,path);
            transforms[path].Set(at->second);
            return true;
        }
        return false;
    }
    void Bind(void* root,Paths& paths,bool assembled,bool nodesOnly=false) {
        std::vector<const Prefab::Scene::Node*> pending;
        for (const auto& n:entry->nodes) pending.push_back(&n);
        while (!pending.empty()) {
            const auto before=pending.size();
            std::erase_if(pending,[&](const auto* node) {
                return AddNode(*node,paths,assembled);
            });
            if (before==pending.size()) break;
        }
        if (nodesOnly) return;
        for (const auto& op:entry->operations) {
            if (op.kind=="create" || (assembled && op.kind=="copy")) {
                using Prefab::Scene::Text;
                auto name=Text(op.data,"name");
                if (!name.empty() && name.find('/')==name.npos)
                    AddNode({Text(op.data,"id",name),name,Text(op.data,"parent"),Prefab::Scene::Pose(op.data)},paths,assembled);
            }
            if (assembled || !op.action) continue;
            const auto& action=*op.action;
            const auto path=Path(action.path);
            if (auto found=paths.find(path);found!=paths.end()) transforms[path].Set(found->second);
            Act(root,action,&paths);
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
        auto sample=motion->Sample(asset,Path(source->animator),source->layer,now,!source->loop.has_value());
        events.Animate(sample,now,[&](const Action& a){return Act(asset,a);},
            [&](const Action& a){return motion->Apply(asset,Path(a.path),a);});
    }
    void Restore(size_t keep=0) {
        while (edits.size()>keep) {edits.back().Restore();edits.pop_back();}
    }
    void Clear(bool keepAliases=false) {
        if (motion) {motion->Restore();motion.reset();}
        owner.reset();
        for (auto it=materialBlocks.rbegin();it!=materialBlocks.rend();++it) it->Restore();
        materialBlocks.clear();
        for (const auto& p:startedParticles) if (auto* particle=p.Get()) {
            uint8_t playing=0;
            if (Unbox(Invoke(Contract("prefab.particle_playing"),particle,nullptr,false),playing) && playing)
                StopParticle(particle);
        }
        startedParticles.clear();
        Restore();
        for (auto it=created.rbegin();it!=created.rend();++it)
            if (void* live=it->Get()) DiscardNode(live);
        created.clear();transforms.clear();missing.clear();
        if (!keepAliases) aliases.clear();
    }
};

struct Instance {
    WeakObject root;
    std::string resource;
    Battle::Identity battle;
    std::shared_ptr<const ScenePlan> plan;
    std::vector<Layer> layers;
    bool awake{},running{},animated{};
    uint64_t next_visibility=0;
    void Enter(Layer& layer,void* asset,const Paths& paths,uint64_t now) {
        layer.BindVisuals(paths);
        layer.BindMotion(asset,paths);
        layer.events.Enter(now,[&](const Action& a){return layer.Act(asset,a,&paths);},plan->choices);
        if (layer.owner && layer.events.Active()) {
            auto& sample=event_observations[resource];
            sample.last_activation=now;
            sample.entry=layer.entry->id;
            ++sample.activations;
        }
        animated|=bool(layer.motion);
        running|=layer.events.HasTimers();
    }
    void Rebind(void* asset,uint64_t now,const Paths* paths=nullptr) {
        Paths fresh;
        // Release obsolete scopes before any new entry writes the same
        // property. A pool handoff must not fire exit actions on a new owner.
        for (auto it=layers.rbegin();it!=layers.rend();++it) {
            if (!it->entry->scope || !it->owner) continue;
            if (it->owner==MatchEventOwner(*it->entry->scope,asset,battle)) continue;
            it->events.Exit(now,[](const Action&){return false;});
            it->Clear(true);
        }
        animated=running=false;
        for (auto& layer:layers) {
            if (layer.entry->scope && !layer.owner) {
                auto owner=MatchEventOwner(*layer.entry->scope,asset,battle);
                if (!owner) continue;
                if (!paths) {
                    if (!ReadResourceTransforms(asset,fresh)) continue;
                    paths=&fresh;
                }
                layer.owner=owner;
                Enter(layer,asset,*paths,now);
            }
            animated|=bool(layer.motion);
            running|=layer.events.HasTimers();
        }
    }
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
            if (it->events.Active()) it->events.Exit(now,[&](const Action& a){
                return (!it->entry->scope || it->owner==MatchEventOwner(*it->entry->scope,asset,battle)) &&
                       it->Act(asset,a);
            });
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
                const auto prepared=std::find_if(g_completed.begin(),g_completed.end(),[&](const auto& record) {
                    return record.private_prefab && record.selection_key==plan->selection && record.root.Is(asset);
                });
                const bool assembled=prepared!=g_completed.end() &&
                    (!prepared->runtime_template || prepared->prefab_aliases);
                Prefab::Scene::Aliases aliases;
                if (assembled && prepared->prefab_aliases) aliases=*prepared->prefab_aliases;
                for (const auto& entry:plan->entries) {
                    if (assembled && prepared->prefab_aliases && !entry.events) continue;
                    auto& layer=layers.emplace_back(entry,resource);
                    layer.aliases=aliases;
                    if (!assembled || !prepared->prefab_aliases) {
                        layer.Bind(asset,paths,assembled);
                        aliases=layer.aliases;
                    }
                    if (!entry.scope) Enter(layer,asset,paths,now);
                }
                if (plan->has_scopes) Rebind(asset,now,&paths);
                awake=true;
            } else if (plan->has_scopes) Rebind(asset,now);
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
void Observe(void* asset,std::string_view resource,bool battle=false) {
    if (!asset || plans.empty()) return;
    const auto found=plans.find(std::string(resource));
    if (found==plans.end()) return;
    // Battle-only programs start through the effect owner's callback. Do
    // not scan or poll every unclaimed copy held by the visual object pool.
    if (!battle && found->second->OnlyBattleEvents()) return;
    // An assembled static hierarchy belongs to Unity. Do not re-index it or
    // start a visibility poll just to repeat edits on its clones. A real
    // native fallback can still use the instance-only pose/visibility edits.
    if (!found->second->has_events && (found->second->entries.empty() ||
        std::any_of(g_completed.rbegin(),g_completed.rend(),[&](const auto& record) {
            return record.private_prefab && (!record.runtime_template || record.prefab_aliases) &&
                record.selection_key==found->second->selection && record.root.Is(asset);
        }))) return;
    auto at=std::find_if(instances.begin(),instances.end(),[&](const Instance& entry){return entry.root.Is(asset);});
    if (at!=instances.end()) return;
    Instance item;
    if (!item.root.Set(asset)) return;
    item.resource=resource;item.plan=found->second;
    instances.emplace_back(std::move(item));
}
void Battle::Publish(void* asset,const std::string& nativeName,const Identity& identity) {
    if (!asset) return;
    const auto name=ResourceBaseName(nativeName);
    auto find=[&] {return std::find_if(instances.begin(),instances.end(),[&](const Instance& row) {
        return row.root.Is(asset);
    });};
    auto it=find();
    if (identity.uid && Matches(name)) {
        auto& sample=event_observations[std::string(name)];
        sample.last_change=GetTickCount64();
        sample.caster=identity.caster;
        sample.target=identity.target;
        ++sample.changes;
        if (it!=instances.end() && it->resource!=name) {
            it->battle={};
            it->End(asset,GetTickCount64());
            instances.erase(it);
            it=instances.end();
        }
        if (it==instances.end()) {Observe(asset,name,true);it=find();}
    }
    if (it==instances.end() || it->resource!=name || it->battle==identity) return;
    it->battle=identity;
    if (!identity.uid && it->plan->OnlyBattleEvents()) {
        it->End(asset,GetTickCount64());
        instances.erase(it);
        return;
    }
    it->next_visibility=0;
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
