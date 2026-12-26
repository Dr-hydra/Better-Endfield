// Short, opt-in measurements for a full scene probe. Reuse the native cloth
// getters from PrefabLab, with no changes to simulation or culling and no hooks.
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
    void Inspect(void* root,int32_t id,std::string_view resource,const EnabledMod& mod) {
        // A package's named cloth groups are diagnostic hints. Inspect only
        // solver hosts that actually belong to this instance.
        BE_ResolvedClassV1 cloth{};
        if (!g_host || !g_host->resolve_class || g_host->resolve_class(g_host->context,"BeyondDynamicBone.dll",
                "BeyondDynamicBone","BeyondBoneCloth",&cloth)!=BE_Result_Ok || !cloth.type_object) return;
        bool includeInactive=true;
        void* args[]{cloth.type_object,&includeInactive};
        auto* components=Invoke(Contract("game_object.renderers"),root,args,false);
        std::unordered_map<std::string,void*> found;
        for (int i=0,n=ArrayLength(components);i<n;++i) {
            auto* c=ArrayValue(components,i);
            if (!c || !IsNativeObjectAlive(c)) continue;
            const auto name=ObjectName(c);
            if (name.starts_with("BE_Cloth_")) found[name]=c;
        }
        if (found.empty()) return;
        LivePrefab::Paths paths;
        const bool mapped=ReadResourceTransforms(root,paths);
        const auto read=[&](const std::string& text,const std::string& prefix) {
            const auto manifest=Json::parse(text,nullptr,false);
            auto entries=manifest.find("entries");
            if (entries==manifest.end() || !entries->is_array()) return;
            for (const auto& e:*entries) {
                if (!Prefab::Scene::Targets(e,mod,resource)) continue;
                const auto groups=e.find("cloth");
                if (groups==e.end() || !groups->is_array()) continue;
                for (const auto& group:*groups) {
                    if (!Prefab::Scene::Applicable(group) || !group.contains("id") || !group["id"].is_string()) continue;
                    const auto label=prefix+group["id"].get<std::string>();
                    auto match=found.find("BE_Cloth_"+label);
                    if (match==found.end()) continue;
                    Json record{{"instance_id",id},{"resource",std::string(resource)},{"group",label},
                                {"solver",Solver(match->second)},{"samples",0}};
                    bool any=false;
                    auto roots=group.find("roots");
                    if (mapped && roots!=group.end() && roots->is_array()) for (const auto& node:*roots) {
                        if (!node.is_string()) continue;
                        std::string path=node.get<std::string>();
                        auto tr=paths.find(path);
                        if (tr==paths.end()) tr=paths.find(std::string(resource)+"/"+path);
                        if (tr==paths.end() || !tr->second) continue;
                        record["bone"]=tr->first;
                        if (AddChain(root,tr->second,record)) {
                            any=true;
                            if (!group.contains("observe_all") || group["observe_all"]!=true) break;
                        }
                    }
                    if (!any) rows.push_back(std::move(record));
                    found.erase(match);
                }
            }
        };
        read(mod.prefab_plan_json,"");
        for (const auto& layer:mod.overlays) read(layer.plan,layer.package_id+".");
        for (const auto& [host,component]:found)
            rows.push_back(Json{{"instance_id",id},{"resource",std::string(resource)},
                                {"group",host.substr(9)},{"solver",Solver(component)},{"samples",0}});
    }
    bool Finished(uint64_t now) {
        if (chains.empty()) return true;
        if (!started) {start=now;started=true;}
        else if (now-last<50 && now-start<1500) return false;
        last=now;
        for (auto& chain:chains) chain.Sample();
        return now-start>=1500;
    }
    std::string Report() const {
        auto output=rows;
        for (const auto& chain:chains) {
            auto& row=output.at(chain.report);
            row["samples"]=chain.samples;
            if (chain.samples>=2) {
                row["tip_from_first_mm"]=chain.peak;
                row["tip_step_mm"]=chain.step;
            }
        }
        return ",\"cloth_window_ms\":"+std::to_string(started?last-start:0)+
               ",\"cloth\":"+output.dump(-1,' ',false,Json::error_handler_t::replace);
    }
};
