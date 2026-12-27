// A copied foreign subtree can still point outside its own hierarchy.
// Unity has already remapped its internal references. The caller supplies
// exactly the same source-to-receiver path map as for the renderer's skin.
enum class Reference { Bone, Component, Object };

template<class Resolve>
void Rebind(void* copy,const Resolve& resolve,const std::string& resource,
            const LivePrefab::Paths& receiver={}) noexcept {
    if (!copy || !g_host || !g_host->field_get_value_object) return;
    try {
        ConstructionScope temporary;
        const auto& api=Api();
        if (!api.cloth.type_object) return;
        const auto sources=Sources(api,copy);
        if (sources.empty()) return;
        // The copy is still parked outside the receiver at this point.
        // Internal bones already belong to the copy. External ones may
        // resolve to a root currently driven by the receiver's own solver.
        Bones used;
        if (auto it=receiver.find("");it!=receiver.end() && it->second) {
            auto* model=Invoke(Contract("component.get_game_object"),it->second,nullptr,false);
            if (model && model!=copy) used=NativeBones(api,Sources(api,model));
        }
        for (const auto& src:sources) try {
            size_t mapped=0,missing=0;
            Bones remapped;
            const auto transfer=[&](void* prior,Reference kind)->void* {
                if (!prior) return nullptr;
                void* bone=prior;
                if (kind!=Reference::Bone) bone=Invoke(Contract(kind==Reference::Component?
                    "component.get_transform":"game_object.get_transform"),prior,nullptr,false);
                auto* target=bone?resolve(bone):nullptr;
                if (!target) return nullptr;
                if (bone==target) return prior;
                if (kind==Reference::Bone) return target;
                auto* go=Invoke(Contract("component.get_game_object"),target,nullptr,false);
                if (!go || kind==Reference::Object) return go;
                // A named transform may carry several colliders. Reuse only
                // an unambiguous component of the same native type on it.
                void* type=nullptr;
                if (!api.Call(prior,"GetType",0,nullptr,&type) || !type) return nullptr;
                bool inactive=true;void* args[]{type,&inactive};
                void* items=Invoke(Contract("game_object.renderers"),go,args,false);
                void* match=nullptr;
                for (int i=0,n=ArrayLength(items);i<n;++i) {
                    auto* item=ArrayValue(items,i);
                    if (!item || Invoke(Contract("component.get_transform"),item,nullptr,false)!=target) continue;
                    if (match) return nullptr;
                    match=item;
                }
                return match;
            };
            const auto list=[&](void* owner,const char* name,Reference kind,bool requireRoot=false) {
                auto* values=api.Get(owner,name);
                if (!values) return !requireRoot;
                const auto count=api.Count(values);
                if (count<0) return false;
                std::vector<void*> result;
                bool changed=false;
                for (int i=0;i<count;++i) {
                    auto* prior=api.Item(values,i);
                    auto* value=transfer(prior,kind);
                    if (requireRoot && value) {
                        if (used.contains(value)) value=nullptr;
                        else if (value!=prior) {
                            int32_t children=0;
                            if (Unbox(Invoke(Contract("transform.child_count"),value,nullptr,false),children) && !children)
                                value=nullptr;
                            else remapped.insert(value);
                        }
                    }
                    if (value && std::find(result.begin(),result.end(),value)==result.end()) result.push_back(value);
                    else {changed=true;++missing;continue;}
                    if (value!=prior) {changed=true;++mapped;}
                }
                // These are serialized lists on the private Unity clone.
                if (changed && !api.Replace(values,nullptr,result)) return false;
                return !requireRoot || !result.empty();
            };
            const auto field=[&](void* owner,const char* name,Reference kind) {
                auto* prior=api.Get(owner,name);
                if (!prior) return true;
                auto* value=transfer(prior,kind);
                if (value==prior) return true;
                if (value) ++mapped; else ++missing;
                if (!api.setObject) return false;
                api.setObject(owner,api.Find(owner,name),value);
                return api.Get(owner,name)==value;
            };
            auto* collision=api.Get(src.data,"colliderCollisionConstraint");
            auto* culling=api.Get(src.data,"cullingSettings");
            bool ok=list(src.data,"rootBones",Reference::Bone,true);
            ok&=list(src.data,"ignoreFromRootBones",Reference::Bone);
            ok&=list(collision,"collisionBones",Reference::Bone);
            ok&=list(collision,"colliderList",Reference::Component);
            ok&=list(api.Get(src.data,"customSkinningSetting"),"skinningBones",Reference::Bone);
            ok&=list(src.data,"sourceRenderers",Reference::Component);
            ok&=list(culling,"cameraCullingRenderers",Reference::Component);
            ok&=field(culling,"distanceCullingReferenceObject",Reference::Object);
            ok&=field(api.Get(src.data,"inertiaConstraint"),"anchor",Reference::Bone);
            ok&=field(api.Get(src.data,"normalAlignmentSetting"),"adjustmentTransform",Reference::Bone);
            ok&=field(api.Get(src.data,"selfCollisionConstraint"),"syncPartner",Reference::Component);
            // Even an entirely internal root chain may have a cached link to
            // a parent outside the subtree. Both platforms carry those
            // transforms separately in the prebuilt proxy mesh.
            bool rebuild=mapped || missing;
            if (!rebuild) {
                void* cache=src.component;
                for (auto* key:{"serializeData2","preBuildData","uniquePreBuildData",
                                "proxyMesh","transformData","transformArray"}) cache=api.Get(cache,key);
                for (int i=0,n=ArrayLength(cache);i<n && !rebuild;++i) {
                    void* prior=ArrayValue(cache,i);
                    if (prior && resolve(prior)!=prior) rebuild=true;
                }
            }
            if (rebuild) ok&=FreshBuildState(api,src.component);
            if (!ok) Enable(src.component,false);
            else if (!remapped.empty()) {
                uint8_t enabled=0;
                if (Unbox(Invoke(Contract("prefab.light_enabled"),src.component,nullptr,false),enabled) && enabled)
                    used.merge(remapped);
            }
            if (rebuild || !ok) Log("BEM native cloth remap source="+resource+
                " host="+src.name+" mapped="+std::to_string(mapped)+" omitted="+std::to_string(missing)+
                " ready="+std::to_string(ok));
        } catch (...) {
            Enable(src.component,false);
            Log("BEM native cloth remap skipped host="+src.name+" source="+resource);
        }
    } catch (...) {Log("BEM native cloth remap unavailable source="+resource);}
}
