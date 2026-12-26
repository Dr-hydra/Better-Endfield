// Explicit resources own their renderers. A shadow handoff is optional and
// never changes the prepared geometry, materials or another component's group.
bool PrepareExplicitAndroidShadows(const CharacterAdapter& adapter,const BemPocData& bem,
    void* asset,std::vector<PreparedBinding>& bindings) {
    const auto resource=std::string(ResourceBaseName(ObjectName(asset)));
    const bool independent_world=AndroidBem2::IsWorld(adapter,resource);
    if (!adapter.explicit_resource && !independent_world) return true;
    if (bindings.empty() || (g_construction && g_construction->failed)) return false;
    const auto keep_native=[](const std::string& why) {
        Log("Explicit Android shadow projection retained: "+why);
        return !g_construction || !g_construction->failed;
    };
    if (!AndroidShadowContractsAvailable()) return keep_native("shadow getter/setter contract unavailable");
    auto prepared=bindings;
    const size_t visible=bindings.size();
    std::unordered_set<uint32_t> retained;
    std::unordered_set<void*> declared;
    std::vector<bool> changed(visible),restoring(visible),shadow_known(visible);
    bool any=false;
    for (size_t i=0;i<visible;++i) {
        auto& b=prepared[i];
        declared.insert(b.renderer);
        const auto component=std::find_if(bem.components.begin(),bem.components.end(),[&](const auto& c){
            return c.info.component_id==b.component_id;
        });
        if (component==bem.components.end() || !IsNativeObjectAlive(b.renderer)) {
            retained.insert(b.component_id);continue;
        }
        changed[i]=!(component->info.flags&kComponentFlagNoGeometry) || (component->info.flags&kComponentFlagHidden);
        restoring[i]=!changed[i] && RestoreSavedShadowState(b);
        any|=changed[i] || restoring[i];
    }
    if (!any) return !g_construction || !g_construction->failed;
    for (size_t i=0;i<visible;++i) {
        auto& b=prepared[i];
        if (retained.contains(b.component_id)) continue;
        shadow_known[i]=ReadNullableObject(Contract("android.shadow_mesh_get"),b.renderer,b.original_shadow_mesh) &&
            (!b.original_shadow_mesh || IsNativeObjectAlive(b.original_shadow_mesh));
        if (!shadow_known[i] || !InvokeValue(Contract("android.shadow_get"),b.renderer,nullptr,b.original_shadow) ||
            b.original_shadow<0 || b.original_shadow>3) {
            retained.insert(b.component_id);
            keep_native("unreadable receiver state: "+b.receiver_key.path);
            continue;
        }
        if (!changed[i]) continue;
        b.change_shadow=b.original_shadow_mesh!=nullptr;
        b.custom_shadow=b.original_shadow;b.custom_shadow_mesh=nullptr;
    }
    bool inactive=true;void* args[]{ModelRendererType(),&inactive};
    void* renderers=Invoke(Contract("game_object.renderers"),asset,args);
    const int count=ArrayLength(renderers);
    if (!renderers || count<=0) return keep_native("renderer enumeration unavailable");
    // Enumerate paths once. An undeclared receiver can disprove uniqueness,
    // but never becomes a target. Duplicate proxy paths cannot be restored
    // unambiguously from a later generation's receiver key.
    struct OtherReceiver {
        void* renderer;std::string path;
        bool inspected=false,known=false;
        void* mesh=nullptr;void* shadow=nullptr;
    };
    std::vector<OtherReceiver> others;
    std::vector<std::pair<void*,std::string>> proxies;
    std::unordered_map<std::string,size_t> proxy_paths;
    for (int n=0;n<count;++n) {
        void* renderer=ArrayValue(renderers,n);std::string path;
        if (!IsModelRenderer(renderer) || !IsNativeObjectAlive(renderer) || declared.contains(renderer)) continue;
        if (!ResourceRelativePath(asset,renderer,path)) {others.push_back({renderer,{}});continue;}
        const auto region=GenericMatching::ClassifyReceiver(path);
        if (region==GenericMatching::Region::MobileProxy) {
            ++proxy_paths[path];proxies.push_back({renderer,std::move(path)});
        } else if (region!=GenericMatching::Region::DesktopProxy) others.push_back({renderer,std::move(path)});
    }
    // A missing palette neither proves ownership nor rules out a competitor.
    enum class Palette { Different, Unknown, Same };
    const auto palette=[](void* proxy,void* bones,void* renderer,void* donor) {
        if (IsStaticRenderer(proxy)!=IsStaticRenderer(renderer)) return Palette::Different;
        if (IsStaticRenderer(proxy)) return Palette::Same;
        const int n=ArrayLength(bones),m=ArrayLength(donor);
        if (n<=0 || m<=0) return Palette::Unknown;
        if (n!=m) return Palette::Different;
        for (int i=0;i<n;++i) {
            void* bone=ArrayValue(bones,i);void* other=ArrayValue(donor,i);
            if (!IsNativeObjectAlive(bone) || !IsNativeObjectAlive(other)) return Palette::Unknown;
            if (bone!=other) return Palette::Different;
        }
        return Palette::Same;
    };
    // A native SP_Mobile caster can be the exact same mesh, skin and material
    // table as the matching visible LOD3. The reduced skin can contain parent
    // bones absent from the LOD1 skin, including an entirely different head
    // slot. Establish that relationship from actual Unity object identities.
    const auto matches_table=[](void* a,void* b) {
        const int count=ArrayLength(a);
        if (count<=0 || count!=ArrayLength(b)) return false;
        for (int i=0;i<count;++i) {
            void* material=ArrayValue(a,i);
            if (!IsNativeObjectAlive(material) || ArrayValue(b,i)!=material) return false;
        }
        return true;
    };
    for (const auto& [renderer,path]:proxies) {
        GenericRendererCandidate candidate;
        candidate.key={adapter.id,resource,path,
            adapter.explicit_resource?GenericMatching::Region::Explicit:GenericMatching::Region::MobileProxy};
        candidate.renderer=renderer;candidate.mesh=GetRendererMesh(renderer);candidate.bones=GetRendererBones(renderer);
        candidate.materials=Invoke(Contract("renderer.get_shared_materials"),renderer,nullptr);
        GenericMatching::MeshIdentity identity;
        const bool known=ReadGenericPristineMesh(adapter,asset,candidate,identity) && identity.mesh && IsNativeObjectAlive(identity.mesh);
        // A live mesh without provenance can rule out a safe handoff but
        // cannot prove ownership or authorize a write.
        void* mesh=known?identity.mesh:candidate.mesh;
        std::vector<size_t> linked,owners;
        void* paired_lod3=nullptr;
        bool uncertain=false;
        for (size_t i=0;i<visible;++i) {
            const auto& b=prepared[i];
            if (!mesh || !IsNativeObjectAlive(b.renderer)) continue;
            const auto part=AndroidBem2::MeshPart(b.receiver_key.path);
            const bool dedicated=independent_world &&
                GenericMatching::ClassifyReceiver(b.receiver_key.path)==GenericMatching::Region::Lod1 &&
                path=="Shadow_Proxy/SP_Mobile/"+std::string(part)+"_shadowProxyMobile";
            const bool link=dedicated || mesh==DonorMesh(b) || mesh==PristineShadowMesh(b);
            if (link) linked.push_back(i);
            if (!link && shadow_known[i]) continue;
            auto match=palette(renderer,candidate.bones,b.renderer,DonorBones(b));
            if (dedicated && known && !IsStaticRenderer(renderer) && !IsStaticRenderer(b.renderer)) {
                const std::string reduced="Mesh_all/lod3/"+std::string(part)+"_lod3";
                void* sibling=nullptr;
                for (const auto& other:others) if (other.path==reduced) {
                    if (sibling) {uncertain=true;break;}
                    sibling=other.renderer;
                }
                if (sibling && GetRendererMesh(sibling)==identity.mesh && SameMeshSpace(renderer,sibling) &&
                    palette(renderer,candidate.bones,sibling,GetRendererBones(sibling))==Palette::Same &&
                    matches_table(candidate.materials,Invoke(Contract("renderer.get_shared_materials"),sibling,nullptr))) {
                    paired_lod3=sibling;
                    match=Palette::Same;
                }
            }
            if (dedicated && match==Palette::Different && !IsStaticRenderer(renderer) && !IsStaticRenderer(b.renderer)) {
                std::unordered_set<void*> visible_bones;
                void* bones=DonorBones(b);
                const int count=ArrayLength(bones);
                for (int n=0;n<count;++n) visible_bones.insert(ArrayValue(bones,n));
                const int reduced=ArrayLength(candidate.bones);
                bool subset=reduced>0;
                for (int n=0;n<reduced && subset;++n) {
                    void* bone=ArrayValue(candidate.bones,n);
                    subset=IsNativeObjectAlive(bone) && visible_bones.contains(bone);
                }
                if (subset) match=Palette::Same;
            }
            if (match==Palette::Different || !SameMeshSpace(renderer,b.renderer)) continue;
            if (match!=Palette::Same || !shadow_known[i]) {uncertain=true;continue;}
            owners.push_back(i);
        }
        if (linked.empty()) continue;
        const auto retain=[&](const char* why) {
            for (auto i:owners.empty()?linked:owners) retained.insert(prepared[i].component_id);
            keep_native(std::string(why)+": "+path);
        };
        if (!known || uncertain || owners.size()!=1 || proxy_paths.at(path)!=1) {
            retain("proxy has no unique Mesh/bones/space owner");continue;
        }
        const size_t owner=owners.front();
        auto& b=prepared[owner];
        if (retained.contains(b.component_id) || (!changed[owner] && !restoring[owner])) continue;
        bool competitor=false;
        for (auto& entry:others) {
            auto* other=entry.renderer;
            if (other==paired_lod3) continue;
            if (IsStaticRenderer(other)!=IsStaticRenderer(renderer)) continue;
            if (!entry.inspected) {
                GenericRendererCandidate visible_candidate;
                visible_candidate.key={adapter.id,resource,entry.path,
                    adapter.explicit_resource?GenericMatching::Region::Explicit:GenericMatching::ClassifyReceiver(entry.path)};
                visible_candidate.renderer=other;visible_candidate.mesh=GetRendererMesh(other);
                GenericMatching::MeshIdentity original;
                entry.known=!entry.path.empty() && ReadGenericPristineMesh(adapter,asset,visible_candidate,original) &&
                    original.mesh && ReadNullableObject(Contract("android.shadow_mesh_get"),other,entry.shadow);
                entry.mesh=original.mesh;entry.inspected=true;
            }
            if (entry.known && identity.mesh!=entry.mesh && identity.mesh!=entry.shadow) continue;
            if (palette(renderer,candidate.bones,other,GetRendererBones(other))!=Palette::Different && SameMeshSpace(other,renderer)) {
                competitor=true;break;
            }
        }
        if (competitor || !GetRendererEnabled(renderer,candidate.enabled)) {
            retain("proxy ownership or enabled state unavailable");continue;
        }
        PreparedBinding proxy;
        proxy.receiver_key=candidate.key;proxy.component_id=b.component_id;proxy.renderer=renderer;
        proxy.original_mesh=proxy.custom_mesh=candidate.mesh;proxy.original_materials=proxy.custom_materials=candidate.materials;
        proxy.original_bones=candidate.bones;proxy.original_enabled=candidate.enabled;proxy.custom_enabled=false;
        if (!IsNativeObjectAlive(proxy.original_mesh) || !proxy.original_materials ||
            !UseSavedOriginal(asset,proxy,false) || DonorMesh(proxy)!=identity.mesh) {
            retain("proxy Original binding unavailable");continue;
        }
        if (restoring[owner]) {
            if (!proxy.saved_original) {retain("proxy restoration state unavailable");continue;}
            proxy.custom_enabled=proxy.donor_enabled;
        } else {
            // Preserve the receiver's original mode even when it is Off.
            // The exact owner can later re-enable a previously hidden proxy.
            b.change_shadow=true;
            if ((proxy.saved_original?proxy.donor_enabled:candidate.enabled) && b.custom_enabled && b.custom_shadow==0)
                b.custom_shadow=1;
        }
        prepared.push_back(std::move(proxy));
    }
    if (g_construction && g_construction->failed) return false;
    // A late ambiguity invalidates only the projection of its own component,
    // including any proxies staged earlier for that same publication group.
    for (size_t i=0;i<visible;++i) if (retained.contains(prepared[i].component_id)) prepared[i]=bindings[i];
    prepared.erase(std::remove_if(prepared.begin()+visible,prepared.end(),
        [&](const auto& b){return retained.contains(b.component_id);}),prepared.end());
    bindings=std::move(prepared);
    return true;
}
