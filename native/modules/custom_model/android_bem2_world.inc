// Included from module.cpp after the shared skeleton and Unity array helpers.
void* FindOwnerReloadTemplate(const std::string& resource);

// Android World has the high-detail transforms but LOD1 can omit or reorder
// bone slots. Use native bindposes for matching slots. A transform absent from
// the LOD1 skin needs a bindpose from the inactive prefab, never an animated
// scene instance. On a rebind only the matrix comes from the pristine root.
bool PrepareAndroidWorldPalette(void* asset,const BemComponent& component,PreparedBinding& target,
    const std::vector<PreparedBinding>& bindings,void*& poses,bool unchecked,bool validate_skin) {
    const int count=static_cast<int>(component.bones.size());
    target.custom_bones=NewArrayLike(DonorBones(target),count,unchecked);
    void* source_poses=Invoke(Contract("mesh.get_bindposes"),DonorMesh(target),nullptr);
    poses=NewArrayLike(source_poses,count,unchecked);
    if (!target.custom_bones || !poses) return false;
    struct Slot {void* bone;int index;};
    struct Source {
        void* poses=nullptr;
        std::unordered_map<std::string,Slot> slots;
    };
    std::unordered_map<const PreparedBinding*,Source> sources;
    const auto read=[&](const PreparedBinding& binding)->Source& {
        auto [it,added]=sources.try_emplace(&binding);
        auto& source=it->second;
        if (!added || !SameMeshSpace(target.renderer,binding.renderer)) return source;
        source.poses=DonorMesh(binding)==DonorMesh(target)?source_poses:
            Invoke(Contract("mesh.get_bindposes"),DonorMesh(binding),nullptr);
        void* bones=DonorBones(binding);
        const auto limit=std::min(ArrayLength(bones),ArrayLength(source.poses));
        for (int index=0;index<limit;++index) {
            void* bone=ArrayValue(bones,index);
            if (!bone) continue;
            auto [pos,unique]=source.slots.emplace(ObjectName(bone),Slot{bone,index});
            if (!unique && pos->second.bone!=bone) pos->second.bone=nullptr;
        }
        return source;
    };
    std::unordered_map<std::string,void*> live,rest;
    bool template_required=false,rest_ready=false;
    Matrix4x4Raw renderer_world{};
    const auto from_hierarchy=[&](size_t i,void*& bone,void*& pose) {
        if (!rest_ready) {
            if (!live.empty()) return false;
            if (!ReadResourceTransforms(asset,live)) return false;
            const auto name=ObjectName(asset);
            template_required=g_instance_rebind_active || ResourceBaseName(name)!=name;
            if (template_required) {
                void* root=FindOwnerReloadTemplate(target.receiver_key.resource);
                if (!root || root==asset || !ReadResourceTransforms(root,rest)) return false;
            }
            auto& transforms=template_required?rest:live;
            const auto mesh=transforms.find(target.receiver_key.path);
            if (mesh==transforms.end() || !mesh->second ||
                !InvokeValue(Contract("transform.local_to_world"),mesh->second,nullptr,renderer_world)) return false;
            rest_ready=true;
        }
        const auto& name=component.bone_names[i];
        auto node=live.find(name);
        if (node==live.end() && name.find('/')==name.npos) {
            for (auto it=live.begin();it!=live.end();++it) {
                const auto& path=it->first;
                if (!component.BoneNameMatchesForResource(i,std::string_view(path).substr(path.rfind('/')+1),0)) continue;
                if (node!=live.end()) return false; // ambiguous leaf: require an authored path
                node=it;
            }
        }
        if (node==live.end() || !node->second) return false;
        bone=node->second;
        void* rest_bone=bone;
        if (template_required) {
            const auto original=rest.find(node->first);
            if (original==rest.end() || !original->second) return false;
            rest_bone=original->second;
        }
        Matrix4x4Raw inverse{};
        if (!InvokeValue(Contract("transform.world_to_local"),rest_bone,nullptr,inverse)) return false;
        std::array<float,16> bind{};
        for (int col=0;col<4;++col) for (int row=0;row<4;++row) for (int k=0;k<4;++k)
            bind[col*4+row]+=inverse.m[k*4+row]*renderer_world.m[col*4+k];
        pose=BoxMatrix4x4(bind,poses,static_cast<int>(i));
        return pose!=nullptr;
    };
    for (size_t i=0;i<component.bones.size();++i) {
        const auto& ref=component.bones[i];
        const auto* origin=FindPrepared(bindings,ref.component);
        void* bone=nullptr;
        void* pose=nullptr;
        const auto resolve=[&](const PreparedBinding& binding) {
            auto& source=read(binding);
            const auto match=[&](const std::string& name) {
                const auto slot=source.slots.find(name);
                if (slot==source.slots.end() || !slot->second.bone) return false;
                bone=slot->second.bone;
                pose=ArrayValue(source.poses,slot->second.index);
                return pose!=nullptr;
            };
            if (i<component.bone_names.size() && match(component.bone_names[i])) return true;
            if (i<component.bone_aliases_by_resource.size())
                for (const auto& name:component.bone_aliases_by_resource[i][0]) if (match(name)) return true;
            return false;
        };
        if ((!origin || !resolve(*origin)) && (origin==&target || !resolve(target))) {
            // A high-only bone may be in the prefab without being in any
            // lower-detail skin. Resolve it by path before trying a slot.
            if (i>=component.bone_names.size() || !from_hierarchy(i,bone,pose)) {
                if (!unchecked || !origin || ref.index>=uint32_t(ArrayLength(DonorBones(*origin))) ||
                    ref.index>=uint32_t(ArrayLength(read(*origin).poses))) {
                    Log("BEM 2 Android World bone unavailable receiver="+target.receiver_key.path+
                        " bone="+(i<component.bone_names.size()?component.bone_names[i]:std::to_string(i)));
                    return false;
                }
                bone=ArrayValue(DonorBones(*origin),ref.index);
                pose=ArrayValue(read(*origin).poses,ref.index);
            }
        }
        if (!bone || !pose || !SetArrayValue(target.custom_bones,static_cast<int>(i),bone) ||
            !SetArrayValue(poses,static_cast<int>(i),pose)) return false;
        target.bone_names.push_back(ObjectName(bone));
    }
    return !validate_skin || CheckSkinStream(component);
}

// A mobile World can merge material slots or prepend "lod_" to an asset's
// character name. Prefer the named slot, then an unambiguous native fallback.
int AndroidWorldMaterialSlot(void* materials,const std::string& expected,uint32_t authored) {
    const int count=ArrayLength(materials);
    const auto name=AndroidBem2::MobileName(expected);
    int candidate=-1;
    for (int i=0;i<count;++i) {
        void* material=ArrayValue(materials,i);
        if (!material) continue;
        const auto actual=ObjectName(material);
        if (actual==expected) return i;
        if (AndroidBem2::MobileName(actual)==name) {
            if (authored==static_cast<uint32_t>(i)) return i;
            candidate=candidate==-1?i:-2;
        }
    }
    if (candidate>=0) return candidate;
    if (count==1) return 0;
    return count>0 && authored<static_cast<uint32_t>(count)?static_cast<int>(authored):-1;
}
