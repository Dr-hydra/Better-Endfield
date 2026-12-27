// Short, opt-in measurements for a full scene probe. Reuse the native cloth
// getters from PrefabLab, with no changes to simulation or culling and no hooks.
namespace LocalCloth { nlohmann::json Configuration(void* component,bool detailed) noexcept; }
struct SceneClothProbe {
    using Json=nlohmann::json;
    struct Chain {
        WeakObject owner,anchor,tip;
        size_t report{};
        Float3 origin{},previous{};
        uint32_t samples{};
        double peak{},step{};
        void Sample() {
            auto* instance=owner.Get();
            uint8_t visible=1;
            if (!instance || (Unbox(Invoke(Contract("audit.active_hierarchy"),instance,nullptr,false),visible) && !visible))
                return;
            auto* parent=anchor.Get();auto* end=tip.Get();
            if (!parent || !end) return;
            Float3 world{},point{};
            void* args[]{&world};
            if (!Unbox(Invoke(Contract("scene.world_position"),end,nullptr,false),world) ||
                !Unbox(Invoke(Contract("scene.inverse_point"),parent,args,false),point) ||
                !std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) return;
            const auto mm=[&](const Float3& p) {
                return 1000.*std::hypot(double(p.x)-point.x,double(p.y)-point.y,double(p.z)-point.z);
            };
            if (!samples) origin=previous=point;
            peak=std::max(peak,mm(origin));step=std::max(step,mm(previous));
            previous=point;++samples;
        }
    };
    std::vector<Chain> chains;
    // Only development observations wait for the cloned solver's native
    // Start/AutoBuild. A requested scene snapshot still reads it immediately.
    std::unordered_map<std::string,WeakObject> pending_solvers;
    Json rows=Json::array();
    uint64_t start{},last{};
    bool started{};

    static Json Solver(void* component) {
        auto* process=component?Invoke(Contract("scene.cloth_process"),component,nullptr,false):nullptr;
        if (!process) return nullptr;
        Json data=Json::object();
        int32_t team=0;
        if (Unbox(Invoke(Contract("scene.cloth_team"),process,nullptr,false),team)) data["team"]=team;
        for (auto [key,field]:{std::pair{"scene.cloth_running","running"},{"scene.cloth_skip","skip_writing"},
                {"scene.cloth_lod","lod_culled"},{"scene.cloth_distance","distance_culled"},
                {"scene.cloth_camera","camera_culled"}}) {
            uint8_t value{};
            if (Unbox(Invoke(Contract(key),process,nullptr,false),value)) data[field]=value!=0;
        }
        return data;
    }
    static void Describe(Json& row,void* component,bool detailed) {
        row["solver"]=Solver(component);
        if (!component) return;
        auto configuration=LocalCloth::Configuration(component,detailed);
        if (configuration.is_object()) row["configuration"]=std::move(configuration);
        uint8_t enabled=0;
        if (Unbox(Invoke(Contract("prefab.light_enabled"),component,nullptr,false),enabled))
            row["enabled"]=enabled!=0;
    }

    // Resolve the whole lever arm, starting at the unmodified parent. A
    // character moving a metre while its bell stays still must measure zero.
    bool AddChain(void* root,void* bone,Json description) {
        auto* anchor=Invoke(Contract("transform.get_parent"),bone,nullptr,false);
        void* tip=bone;
        while (tip) {
            int32_t count=0,index=0;void* args[]{&index};
            if (!Unbox(Invoke(Contract("transform.child_count"),tip,nullptr,false),count)) return false;
            if (count!=1) break;
            tip=Invoke(Contract("transform.get_child"),tip,args,false);
        }
        Chain item;
        if (!anchor || !tip || tip==bone || !item.owner.Set(root) || !item.anchor.Set(anchor) || !item.tip.Set(tip)) return false;
        item.report=rows.size();
        description["tip"]=ObjectName(tip);
        rows.push_back(std::move(description));
        chains.push_back(std::move(item));
        return true;
    }
    void Inspect(void* root,int32_t id,std::string_view resource,const EnabledMod& mod,bool local=false) {
        // A package's named cloth groups are diagnostic hints. Inspect only
        // solver hosts that actually belong to this instance.
        BE_ResolvedClassV1 cloth{};
        if (!g_host || !g_host->resolve_class || g_host->resolve_class(g_host->context,"BeyondDynamicBone.dll",
                "BeyondDynamicBone","BeyondBoneCloth",&cloth)!=BE_Result_Ok || !cloth.type_object) return;
        bool includeInactive=true;
        void* args[]{cloth.type_object,&includeInactive};
        auto* components=Invoke(Contract("game_object.renderers"),root,args,false);
        std::unordered_map<std::string,void*> found,native;
        const bool edits=mod.prefab_plan_json.find("set_cloth")!=std::string::npos;
        for (int i=0,n=ArrayLength(components);i<n;++i) {
            auto* c=ArrayValue(components,i);
            if (!c || !IsNativeObjectAlive(c)) continue;
            const auto name=ObjectName(c);
            if (name.starts_with("BE_Cloth_")) found[name]=c;
            else if (edits) {
                auto [it,unique]=native.emplace(name,c);
                if (!unique) it->second=nullptr;
            }
        }
        if (found.empty() && native.empty()) return;
        const auto capture=[&](Json& row,void* component) {
            if (!local) return Describe(row,component,true);
            pending_solvers[row.at("group").get_ref<const std::string&>()].Set(component);
            row["solver"]=nullptr;
        };
        // A just-adopted clone already has a path-to-bone binding. Avoid a
        // second full walk of the model for ordinary authored chains.
        const auto* ownerRecord=local && !g_completed.empty() && g_completed.back().root.Is(root)?
            &g_completed.back():PrivatePrefabRecord(root);
        const auto* rig=ownerRecord?ownerRecord->animated_skeleton.get():nullptr;
        LivePrefab::Paths paths;
        bool scanned=false;
        const auto boneFor=[&](std::string& path)->void* {
            path=Prefab::Scene::Relative(path,resource);
            if (ownerRecord && ownerRecord->prefab_aliases) {
                const auto& aliases=*ownerRecord->prefab_aliases;
                if (auto it=aliases.find(path);it!=aliases.end()) path=it->second;
            }
            if (rig && rig->description) {
                const auto& nodes=rig->description->nodes;
                for (size_t i=0;i<nodes.size() && i<rig->node_transforms.size();++i) {
                    if (nodes[i].path!=path) continue;
                    if (auto* bone=rig->node_transforms[i].Get()) return bone;
                }
            }
            if (!scanned) {
                scanned=true;
                if (!ReadResourceTransforms(root,paths)) paths.clear();
            }
            auto tr=paths.find(path);
            if (tr==paths.end()) {
                path=std::string(resource)+"/"+path;
                tr=paths.find(path);
            }
            return tr==paths.end()?nullptr:tr->second;
        };
        const auto read=[&] {
            const auto manifest=Json::parse(mod.prefab_plan_json,nullptr,false);
            auto entries=manifest.find("entries");
            if (entries==manifest.end() || !entries->is_array()) return;
            for (const auto& e:*entries) {
                if (!Prefab::Scene::Targets(e,mod,resource)) continue;
                // set_cloth keeps the native host name, including when the
                // author only disabled a solver and no new chain was added.
                if (const auto ops=e.find("operations");!native.empty() && ops!=e.end() && ops->is_array())
                    for (const auto& op:*ops) {
                        if (!Prefab::Scene::Applicable(op) || Prefab::Scene::Text(op,"op")!="set_cloth") continue;
                        const auto name=Prefab::Scene::Text(op,"template");
                        auto match=native.find(name);
                        if (match==native.end() || !match->second) continue;
                        const auto key="set_cloth/"+name;
                        Json item{{"instance_id",id},{"resource",std::string(resource)},{"group",key},
                                  {"template",name},{"samples",0}};
                        capture(item,match->second);
                        rows.push_back(std::move(item));
                        native.erase(match);
                    }
                const auto groups=e.find("cloth");
                if (groups==e.end() || !groups->is_array()) continue;
                for (const auto& group:*groups) {
                    if (!Prefab::Scene::Applicable(group) || !group.contains("id") || !group["id"].is_string()) continue;
                    const auto label=group["id"].get<std::string>();
                    auto match=found.find("BE_Cloth_"+label);
                    if (match==found.end()) continue;
                    Json record{{"instance_id",id},{"resource",std::string(resource)},{"group",label},{"samples",0}};
                    capture(record,match->second);
                    bool any=false;
                    auto roots=group.find("roots");
                    if (roots!=group.end() && roots->is_array()) for (const auto& node:*roots) {
                        if (!node.is_string()) continue;
                        auto path=node.get<std::string>();
                        auto* bone=boneFor(path);
                        if (!bone) continue;
                        record["bone"]=std::move(path);
                        if (AddChain(root,bone,record)) {
                            any=true;
                            if (!group.contains("observe_all") || group["observe_all"]!=true) break;
                        }
                    }
                    if (!any) rows.push_back(std::move(record));
                    found.erase(match);
                }
            }
        };
        read();
        for (const auto& [host,component]:found) {
            Json row{{"instance_id",id},{"resource",std::string(resource)},{"group",host.substr(9)},{"samples",0}};
            capture(row,component);
            rows.push_back(std::move(row));
        }
    }
    bool Finished(uint64_t now) {
        if (chains.empty() && pending_solvers.empty()) return true;
        if (!started) {start=now;started=true;}
        else if (now-last<50 && now-start<1500) return false;
        last=now;
        for (auto& chain:chains) chain.Sample();
        return now-start>=1500;
    }
    Json Measurements() const {
        auto output=rows;
        if (!pending_solvers.empty()) for (auto& row:output) {
            auto it=pending_solvers.find(row.at("group").get_ref<const std::string&>());
            if (it!=pending_solvers.end()) Describe(row,it->second.Get(),false);
        }
        for (const auto& chain:chains) {
            auto& row=output.at(chain.report);
            row["samples"]=chain.samples;
            if (chain.samples>=2) {
                row["tip_from_first_mm"]=chain.peak;
                row["tip_step_mm"]=chain.step;
            }
        }
        return output;
    }
    std::string Report() const {
        return ",\"cloth_window_ms\":"+std::to_string(started?last-start:0)+
               ",\"cloth\":"+Measurements().dump(-1,' ',false,Json::error_handler_t::replace);
    }
};

// Pump-thread only. No scene search, capture request, files or strong handles
// crossing frames. Duplicate creation notifications share the same window.
std::unordered_map<int32_t,SceneClothProbe> g_local_cloth_checks;
void ObserveLocalClothInstance(void* instance,const std::string& resource) noexcept {
    if (!instance || !ModelRuntimeDiagnosticsEnabled() || g_stopping.load()) return;
    try {
        ConstructionScope observation;
        const auto* mod=g_registry.Match(resource);
        const auto id=ModelInstanceId(instance);
        if (!mod || !id || g_local_cloth_checks.contains(id)) return;
        SceneClothProbe probe;
        probe.Inspect(instance,id,resource,*mod,true);
        if (probe.rows.empty()) {
            Log("BEM local cloth host not found resource="+resource+" instanceId="+std::to_string(id));
            return;
        }
        g_local_cloth_checks.try_emplace(id,std::move(probe));
    } catch (...) {Log("BEM local cloth observation unavailable");}
}
void TickLocalClothChecks(bool stopping) noexcept {
    if (g_local_cloth_checks.empty()) return;
    if (stopping || !ModelRuntimeDiagnosticsEnabled()) {g_local_cloth_checks.clear();return;}
    const auto now=GetTickCount64();
    for (auto item=g_local_cloth_checks.begin();item!=g_local_cloth_checks.end();) {
        auto& probe=item->second;
        try {
            if (!probe.Finished(now)) {++item;continue;}
            for (auto& row:probe.Measurements()) {
                row["cloth_window_ms"]=probe.last-probe.start;
                Log("BEM local cloth instance "+row.dump(-1,' ',false,SceneClothProbe::Json::error_handler_t::replace));
            }
        } catch (...) {Log("BEM local cloth sample unavailable");}
        item=g_local_cloth_checks.erase(item);
    }
}
