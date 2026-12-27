// Included in bem_preview.cpp after the checked BEM loader. These fields describe
// resolved package data only. The local game reader supplies the final scene.skin.
#pragma once

J PreviewPose(const std::array<float,10>& trs) {
    // BEM stores T, Q, S. The preview animation stream stores Q, T, S.
    return J::array({trs[3],trs[4],trs[5],trs[6],trs[0],trs[1],trs[2],trs[7],trs[8],trs[9]});
}

J PreviewTarget(const J& manifest,const BemPackageInfo& info,const BemResourceInfo* active,
                const std::string& resource,const BemPocData& data) {
    const auto& target=manifest.at("target");
    const auto selected=resource.empty()?info.world_resource:resource;
    J result={{"schema",1},{"kind",info.target_kind},{"targetId",info.target_id},{"characterId",info.character_id},
        {"worldResource",info.world_resource},{"uiResource",info.ui_resource},{"resourceId",selected},
        {"resourceName",active?active->name:selected},{"assetPath",active?active->asset_path:std::string{}},
        {"platform",target.value("platform",std::string{})},
        {"platforms",active?J(active->platforms):J::array({"windows-x64","android-arm64"})},
        {"lod",active?J(active->lod):J(nullptr)},{"components",J::array()},{"skeletons",J::array()},
        {"propOffsets",J::array()},{"rootOffset",nullptr}};
    if (manifest.contains("game_baseline")) result["gameBaseline"]=manifest.at("game_baseline");
    if (!data.root_offset.empty())
        result["rootOffset"]={{"path",data.root_offset.path},{"translation",data.root_offset.translation}};
    for (const auto& [id,items]:data.prop_offsets)
        for (const auto& item:items)
            result["propOffsets"].push_back({{"resourceId",id},{"anchorPath",item.anchor_path},
                {"propName",item.prop_name},{"translation",item.translation},{"rotation",item.rotation}});
    for (const auto& skeleton:data.skeletons) {
        J nodes=J::array();
        for (const auto& n:skeleton.nodes) {
            nodes.push_back({{"path",n.path},{"parent",n.parent.empty()?J(nullptr):J(n.parent)},
                {"sourcePath",n.source_path.empty()?J(nullptr):J(n.source_path)},{"driver",n.driver},
                {"driverSourcePath",n.driver_source_path.empty()?J(nullptr):J(n.driver_source_path)},
                {"sourceRest",n.source_path.empty()?J(nullptr):PreviewPose(n.source_rest)},
                {"targetRest",PreviewPose(n.target_rest)}});
        }
        result["skeletons"].push_back({{"resourceId",skeleton.resource_id},
            {"rootPath",skeleton.root_path},{"nodes",std::move(nodes)}});
    }
    return result;
}

J PreviewTextureRefs(uint64_t mask,std::set<size_t>& used) {
    // The loader has already resolved texture slots and discarded null choices.
    J refs=J::array();
    for (size_t t=0;t<kMaxBemTextures;++t) if (mask&(uint64_t{1}<<t)) {
        refs.push_back(t);
        used.insert(t);
    }
    return refs;
}

J PreviewComponent(const J& contract,const BemPackageInfo& info,const J& target,
                   const BemComponent& c,uint32_t global,std::set<size_t>& used) {
    const auto& path=info.component_paths.empty()?std::string{}:info.component_paths.at(global);
    const auto flags=c.info.flags;
    J result={{"id",global},{"resourceId",target.at("resourceId")},{"assetPath",target.at("assetPath")},
        {"platforms",target.at("platforms")},{"lod",target.at("lod")},{"name",info.component_names.at(global)},
        {"rendererPath",path},{"rendererKind",c.static_mesh?"static":"skinned"},
        {"originalIndexCount",c.info.original_index_count},{"materials",contract.at("materials")},
        {"boneNames",contract.at("bone_names")},{"boneNameAliases",contract.value("bone_name_aliases",J::array())},
        {"operation",flags&kComponentFlagHidden?"hide":flags&kComponentFlagNoGeometry?"keep":"replace"},
        {"keepOverrides",J::array()}};
    // Optional author metadata is descriptive only, never a file-system lookup.
    if (contract.contains("slot")) result["slot"]=contract.at("slot");
    if (contract.contains("renderer_name")) result["rendererName"]=contract.at("renderer_name");
    if (contract.contains("renderer_path_aliases")) result["rendererPathAliases"]=contract.at("renderer_path_aliases");
    if (contract.contains("mesh_name_aliases")) result["meshNameAliases"]=contract.at("mesh_name_aliases");
    for (size_t i=0;i<c.keep_material_overrides.size();++i) {
        const auto& item=c.keep_material_overrides[i];
        result["keepOverrides"].push_back({{"materialSlot",item.material_slot},
            {"materialName",c.keep_material_names.at(i)},{"textureRefs",PreviewTextureRefs(item.textures,used)}});
    }
    return result;
}

J PreviewMaterial(const BemMaterialOverrides& material) {
    auto properties=[](const auto& values) {
        J object=J::object();
        for (const auto& [name,value]:values) object[name]=value;
        return object;
    };
    J result=J::object();
    if (!material.floats.empty()) result["floats"]=properties(material.floats);
    if (!material.colors.empty()) result["colors"]=properties(material.colors);
    if (!material.vectors.empty()) result["vectors"]=properties(material.vectors);
    if (!material.enable_keywords.empty()) result["enableKeywords"]=material.enable_keywords;
    if (!material.disable_keywords.empty()) result["disableKeywords"]=material.disable_keywords;
    if (material.render_queue) result["renderQueue"]=*material.render_queue;
    if (!material.shader_passes.empty()) result["shaderPasses"]=properties(material.shader_passes);
    return result;
}

template<class GlobalId,class Blob>
bool AddPreviewSkin(J& mesh,const BemComponent& component,const GlobalId& globalId,const Blob& blob,
                    const std::function<void()>& checkpoint,uint64_t remaining) {
    if (component.static_mesh || component.bones.empty()) return true;
    const auto count=component.info.vertex_count;
    if (uint64_t(count)*4*(sizeof(uint16_t)+sizeof(float))>remaining) return false;
    std::vector<uint16_t> joints;
    std::vector<float> weights;
    const bool decoded=VisitBemSkin(component,
        [&](uint32_t vertices) {
            joints.resize(size_t(vertices)*4);
            weights.resize(size_t(vertices)*4);
        },
        [&](uint32_t v,const auto& influences,uint8_t n) {
            if ((v&0x3fff)==0) checkpoint();
            for (uint8_t i=0;i<n;++i) {
                joints[size_t(v)*4+i]=static_cast<uint16_t>(influences[i].bone_index);
                weights[size_t(v)*4+i]=influences[i].weight;
            }
        },
        [](uint32_t,float) {});
    if (!decoded) return false;
    J bones=J::array(),palettes=J::array();
    for (size_t i=0;i<component.bones.size();++i) {
        const auto& b=component.bones[i];
        const auto& alias=component.bone_aliases_by_resource.at(i);
        bones.push_back({{"component",globalId(b.component)},{"index",b.index},
            {"name",component.bone_names.at(i)},{"worldAliases",alias[0]},{"uiAliases",alias[1]}});
    }
    for (const auto& p:component.skeleton_palettes)
        palettes.push_back({{"resourceId",p.resource_id},{"bonePaths",p.bone_paths},{"bindposes",p.bindposes}});
    mesh["bemSkin"]={{"jointsBlob",blob(joints.data(),joints.size()*sizeof(uint16_t))},
        {"weightsBlob",blob(weights.data(),weights.size()*sizeof(float))},
        {"bones",std::move(bones)},{"palettes",std::move(palettes)}};
    return true;
}
