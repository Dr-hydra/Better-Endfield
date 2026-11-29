
struct AnimatedSkeleton {
    using Pose=std::array<float,10>;
    struct Source {
        WeakObject transform;
        std::string path;
        Pose rest{}, current{};
    };
    struct Driven {
        WeakObject transform;
        std::string path;
        Pose rest{}, output{}, input{};
        size_t source=0;
        bool native=false;
        bool applied=false;
        bool sampled=false;
    };
    std::shared_ptr<const BemSkeletonResource> description;
    std::vector<Source> sources;
    std::vector<WeakObject> node_transforms;
    std::vector<int32_t> node_sources;
    std::vector<Driven> driven;
    std::vector<WeakObject> added_roots;
    bool reported=false;
    bool reported_failure=false;
    bool initial_dumped=false;
    bool motion_reported=false;
};

bool ReadSkeletonPose(void* transform,AnimatedSkeleton::Pose& pose) {
    Float3 position{},scale{};
    Float4 rotation{};
    if (!InvokeValue(Contract("visual.get_local_position"),transform,nullptr,position) ||
        !InvokeValue(Contract("skeleton.get_local_rotation"),transform,nullptr,rotation) ||
        !InvokeValue(Contract("skeleton.get_local_scale"),transform,nullptr,scale)) return false;
    pose={position.x,position.y,position.z,rotation.x,rotation.y,rotation.z,rotation.w,
        scale.x,scale.y,scale.z};
    return std::all_of(pose.begin(),pose.end(),[](float value){return std::isfinite(value);});
}

float PoseRotationDot(const AnimatedSkeleton::Pose& left,const AnimatedSkeleton::Pose& right) {
    float dot=0;
    for (size_t i=3;i<7;++i) dot+=left[i]*right[i];
    return std::abs(dot);
}
bool SameSkeletonPose(const AnimatedSkeleton::Pose& left,const AnimatedSkeleton::Pose& right) {
    if (PoseRotationDot(left,right)<0.999999f) return false;
    for (size_t i:{0u,1u,2u,7u,8u,9u})
        if (std::abs(left[i]-right[i])>0.00001f) return false;
    return true;
}

bool ValidSkeletonRest(const AnimatedSkeleton::Pose& pose) {
    if (!std::all_of(pose.begin(),pose.end(),[](float value){return std::isfinite(value);}) ||
        std::abs(PoseRotationDot(pose,pose)-1.f)>0.001f) return false;
    // A uniform rest scale permits T * inverse(S) * C to remain TRS when
    // the Animator evaluates C with a nonuniform scale.
    return pose[7]>0.0001f && std::abs(pose[7]-pose[8])<0.0001f &&
        std::abs(pose[7]-pose[9])<0.0001f;
}

using SkeletonQuaternion=std::array<float,4>;
SkeletonQuaternion MultiplySkeletonRotation(const SkeletonQuaternion& a,const SkeletonQuaternion& b) {
    return {
        a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],
        a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
        a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],
        a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]
    };
}
bool MapSkeletonPose(const AnimatedSkeleton::Pose& source,const AnimatedSkeleton::Pose& target,
    const AnimatedSkeleton::Pose& current,AnimatedSkeleton::Pose& output) {
    const SkeletonQuaternion inverseSource{-source[3],-source[4],-source[5],source[6]};
    const SkeletonQuaternion targetRotation{target[3],target[4],target[5],target[6]};
    const SkeletonQuaternion currentRotation{current[3],current[4],current[5],current[6]};
    const auto basis=MultiplySkeletonRotation(targetRotation,inverseSource);
    const auto rotation=MultiplySkeletonRotation(basis,currentRotation);
    const float scale=target[7]/source[7];
    const SkeletonQuaternion delta{
        (current[0]-source[0])*scale,(current[1]-source[1])*scale,
        (current[2]-source[2])*scale,0
    };
    const SkeletonQuaternion conjugate{-basis[0],-basis[1],-basis[2],basis[3]};
    const auto translation=MultiplySkeletonRotation(MultiplySkeletonRotation(basis,delta),conjugate);
    float rotationSquared=0;
    for (float channel:rotation) rotationSquared+=channel*channel;
    const float norm=std::sqrt(rotationSquared);
    if (!(norm>0.0001f) || !std::isfinite(norm)) return false;
    output={target[0]+translation[0],target[1]+translation[1],target[2]+translation[2],
        rotation[0]/norm,rotation[1]/norm,rotation[2]/norm,rotation[3]/norm,
        current[7]*scale,current[8]*scale,current[9]*scale};
    return std::all_of(output.begin(),output.end(),[](float value){return std::isfinite(value);});
}

bool IsMotionDiagnosticBone(std::string_view path) {
    const auto name=path.substr(path.find_last_of('/')==std::string_view::npos
        ? 0 : path.find_last_of('/')+1);
    constexpr std::array names{
        std::string_view{"Bip001_Pelvis"}, std::string_view{"Bip001_Spine"},
        std::string_view{"Bip001_Spine1"}, std::string_view{"Bip001_Spine2"},
        std::string_view{"Bip001_Neck"}, std::string_view{"Bip001_Head"},
        std::string_view{"Bip001_L_UpperArm"}, std::string_view{"Bip001_R_UpperArm"},
        std::string_view{"Bip001_L_Forearm"}, std::string_view{"Bip001_R_Forearm"},
        std::string_view{"Bip001_L_Hand"}, std::string_view{"Bip001_R_Hand"},
        std::string_view{"Bip001_L_Thigh"}, std::string_view{"Bip001_R_Thigh"},
        std::string_view{"Bip001_L_Calf"}, std::string_view{"Bip001_R_Calf"},
        std::string_view{"Bip001_L_Foot"}, std::string_view{"Bip001_R_Foot"}
    };
    return std::find(names.begin(),names.end(),name)!=names.end();
}

float PoseRotationDeltaDegrees(const AnimatedSkeleton::Pose& current,
    const AnimatedSkeleton::Pose& rest) {
    const float dot=std::clamp(PoseRotationDot(current,rest),0.f,1.f);
    return 2.f*std::acos(dot)*57.2957795131f;
}

std::string FormatMotionSample(const AnimatedSkeleton::Driven& bone,
    const AnimatedSkeleton::Source& source) {
    const float dx=source.current[0]-source.rest[0];
    const float dy=source.current[1]-source.rest[1];
    const float dz=source.current[2]-source.rest[2];
    const float rotation=PoseRotationDeltaDegrees(source.current,source.rest);
    const float sx=source.current[7]/source.rest[7];
    const float sy=source.current[8]/source.rest[8];
    const float sz=source.current[9]/source.rest[9];
    const float mappedDx=bone.output[0]-bone.rest[0];
    const float mappedDy=bone.output[1]-bone.rest[1];
    const float mappedDz=bone.output[2]-bone.rest[2];
    const float localScaleX=bone.output[7];
    const float localScaleY=bone.output[8];
    const float localScaleZ=bone.output[9];
    float restSegment=-1.f,currentSegment=-1.f,segmentRatio=-1.f;
    float worldX=0.f,worldY=0.f,worldZ=0.f;
    if (void* transform=bone.transform.Get()) {
        Matrix4x4Raw world{};
        if (InvokeValue(Contract("transform.local_to_world"),transform,nullptr,world)) {
            worldX=world.m[12];worldY=world.m[13];worldZ=world.m[14];
        }
        void* parent=Invoke(Contract("transform.get_parent"),transform,nullptr);
        Matrix4x4Raw parentWorld{};
        if (parent && InvokeValue(Contract("transform.local_to_world"),parent,nullptr,parentWorld)) {
            const auto worldLength=[&](float x,float y,float z) {
                const float wx=parentWorld.m[0]*x+parentWorld.m[4]*y+parentWorld.m[8]*z;
                const float wy=parentWorld.m[1]*x+parentWorld.m[5]*y+parentWorld.m[9]*z;
                const float wz=parentWorld.m[2]*x+parentWorld.m[6]*y+parentWorld.m[10]*z;
                return std::sqrt(wx*wx+wy*wy+wz*wz);
            };
            restSegment=worldLength(bone.rest[0],bone.rest[1],bone.rest[2]);
            currentSegment=worldLength(bone.output[0],bone.output[1],bone.output[2]);
            if (restSegment>0.0001f) segmentRatio=currentSegment/restSegment;
        }
    }
    return bone.path+" dp="+std::to_string(dx)+","+std::to_string(dy)+","+
        std::to_string(dz)+" dr="+std::to_string(rotation)+"deg scale="+
        std::to_string(sx)+","+std::to_string(sy)+","+std::to_string(sz)+
        " mappedDp="+std::to_string(mappedDx)+","+
        std::to_string(mappedDy)+","+std::to_string(mappedDz)+
        " localScale="+std::to_string(localScaleX)+","+
        std::to_string(localScaleY)+","+std::to_string(localScaleZ)+
        " segment="+std::to_string(restSegment)+","+
        std::to_string(currentSegment)+","+std::to_string(segmentRatio)+
        " worldPos="+std::to_string(worldX)+","+
        std::to_string(worldY)+","+std::to_string(worldZ);
}

std::string SkeletonPoseText(const AnimatedSkeleton::Pose& pose) {
    std::string text;
    for (size_t i=0;i<pose.size();++i) {
        if (i) text.push_back(',');
        text+=std::to_string(pose[i]);
    }
    return text;
}
std::string SkeletonMatrixText(const Matrix4x4Raw& matrix) {
    std::string text;
    for (size_t i=0;i<std::size(matrix.m);++i) {
        if (i) text.push_back(',');
        text+=std::to_string(matrix.m[i]);
    }
    return text;
}
void DumpSkeletonRuntime(const CompletedResource& record,std::string_view stage) {
    const auto& skeleton=*record.animated_skeleton;
    wchar_t localAppData[32768]{};
    const DWORD pathLength=GetEnvironmentVariableW(L"LOCALAPPDATA",localAppData,
        static_cast<DWORD>(std::size(localAppData)));
    if (!pathLength || pathLength>=std::size(localAppData)) {
        Log("BEM 1.6 runtime dump skipped: LOCALAPPDATA unavailable");
        return;
    }
    std::error_code error;
    const auto directory=std::filesystem::path(localAppData)/L"BetterEndfieldNext"/L"logs";
    std::filesystem::create_directories(directory,error);
    if (error) {
        Log("BEM 1.6 runtime dump directory failed: "+error.message());
        return;
    }
    const auto filename="BEM16_skeleton_"+skeleton.description->resource_id+"_"+
        std::string(stage)+"_"+std::to_string(GetCurrentProcessId())+"_"+
        std::to_string(record.root.instance_id)+".tsv";
    const auto path=directory/Utf8Path(filename);
    std::ofstream stream(path,std::ios::binary|std::ios::trunc);
    if (!stream) {
        Log("BEM 1.6 runtime dump open failed: "+PackagePathUtf8(path));
        return;
    }
    stream<<"type\tindex\tpath\tparent\tsource_path\tdriver\tdriver_source_path"
        "\tsource_rest\ttarget_rest\tsource_pose\tmapped_output\tcurrent_pose"
        "\tworld_matrix\tsegment_rest_world\tsegment_current_world\tsegment_ratio\n";
    for (size_t i=0;i<skeleton.description->nodes.size();++i) {
        const auto& node=skeleton.description->nodes[i];
        void* transform=i<skeleton.node_transforms.size()?skeleton.node_transforms[i].Get():nullptr;
        AnimatedSkeleton::Pose current{};
        const bool currentKnown=transform && ReadSkeletonPose(transform,current);
        const AnimatedSkeleton::Pose* sourcePose=nullptr;
        if (i<skeleton.node_sources.size() && skeleton.node_sources[i]>=0)
            sourcePose=&skeleton.sources[static_cast<size_t>(skeleton.node_sources[i])].current;
        const AnimatedSkeleton::Pose* mappedPose=nullptr;
        for (const auto& driven:skeleton.driven) if (driven.path==node.path) {
            mappedPose=&driven.output;
            break;
        }
        Matrix4x4Raw world{},parentWorld{};
        const bool worldKnown=transform && InvokeValue(Contract("transform.local_to_world"),
            transform,nullptr,world);
        float restSegment=-1.f,currentSegment=-1.f,segmentRatio=-1.f;
        if (transform) {
            void* parent=Invoke(Contract("transform.get_parent"),transform,nullptr);
            if (parent && InvokeValue(Contract("transform.local_to_world"),parent,nullptr,parentWorld)) {
                const auto worldLength=[&](const AnimatedSkeleton::Pose& pose) {
                    const float x=parentWorld.m[0]*pose[0]+parentWorld.m[4]*pose[1]+parentWorld.m[8]*pose[2];
                    const float y=parentWorld.m[1]*pose[0]+parentWorld.m[5]*pose[1]+parentWorld.m[9]*pose[2];
                    const float z=parentWorld.m[2]*pose[0]+parentWorld.m[6]*pose[1]+parentWorld.m[10]*pose[2];
                    return std::sqrt(x*x+y*y+z*z);
                };
                restSegment=worldLength(node.target_rest);
                if (currentKnown) currentSegment=worldLength(current);
                if (restSegment>0.0001f && currentSegment>=0.f)
                    segmentRatio=currentSegment/restSegment;
            }
        }
        stream<<"node\t"<<i<<'\t'<<node.path<<'\t'<<node.parent<<'\t'<<node.source_path<<'\t'
            <<node.driver<<'\t'<<node.driver_source_path<<'\t'<<SkeletonPoseText(node.source_rest)<<'\t'
            <<SkeletonPoseText(node.target_rest)<<'\t';
        if (sourcePose) stream<<SkeletonPoseText(*sourcePose);
        stream<<'\t';
        if (mappedPose) stream<<SkeletonPoseText(*mappedPose);
        stream<<'\t';
        if (currentKnown) stream<<SkeletonPoseText(current);
        stream<<'\t';
        if (worldKnown) stream<<SkeletonMatrixText(world);
        stream<<'\t'<<restSegment<<'\t'<<currentSegment<<'\t'<<segmentRatio<<'\n';
    }
    stream<<"type\tcomponent\tpalette_index\tpath\trenderer_matrix\troot_bone_matrix\tbindpose\tbone_matrix\n";
    for (const auto& binding:record.bindings) {
        void* renderer=binding.renderer.Get();
        void* mesh=binding.mesh.Get();
        Matrix4x4Raw rendererMatrix{},rootMatrix{};
        bool rendererKnown=false,rootKnown=false;
        if (renderer) {
            void* rendererTransform=Invoke(Contract("component.get_transform"),renderer,nullptr);
            rendererKnown=rendererTransform && InvokeValue(Contract("transform.local_to_world"),
                rendererTransform,nullptr,rendererMatrix);
            void* rootBone=nullptr;
            if (ReadNullableObject(Contract("skinned.get_root_bone"),renderer,rootBone) && rootBone)
                rootKnown=InvokeValue(Contract("transform.local_to_world"),rootBone,nullptr,rootMatrix);
        }
        std::vector<Matrix4x4Raw> bindposes;
        ReadAuditBindposes(mesh,bindposes);
        const size_t paletteCount=std::max({binding.bone_paths.size(),binding.bones.size(),bindposes.size()});
        for (size_t i=0;i<paletteCount;++i) {
            Matrix4x4Raw boneMatrix{};
            const auto bone=i<binding.bones.size()?binding.bones[i].Get():nullptr;
            const bool boneKnown=bone && InvokeValue(Contract("transform.local_to_world"),
                bone,nullptr,boneMatrix);
            stream<<"palette\t"<<binding.component_id<<'\t'<<i<<'\t'
                <<(i<binding.bone_paths.size()?binding.bone_paths[i]:std::string{})<<'\t';
            if (rendererKnown) stream<<SkeletonMatrixText(rendererMatrix);
            stream<<'\t';
            if (rootKnown) stream<<SkeletonMatrixText(rootMatrix);
            stream<<'\t';
            if (i<bindposes.size()) stream<<SkeletonMatrixText(bindposes[i]);
            stream<<'\t';
            if (boneKnown) stream<<SkeletonMatrixText(boneMatrix);
            stream<<'\n';
        }
    }
    stream.close();
    if (!stream) Log("BEM 1.6 runtime dump write failed: "+PackagePathUtf8(path));
    else Log("BEM 1.6 runtime dump written: "+PackagePathUtf8(path)+" nodes="+
        std::to_string(skeleton.description->nodes.size())+" renderers="+
        std::to_string(record.bindings.size()));
}

std::shared_ptr<AnimatedSkeleton> BindAnimatedSkeleton(void* asset,
    std::shared_ptr<const BemSkeletonResource> skeleton,
    const std::unordered_map<std::string,void*>& targetTransforms,
    const std::unordered_map<std::string,void*>& sourceTransforms) {
    auto result=std::make_shared<AnimatedSkeleton>();
    result->description=std::move(skeleton);
    const auto assetName=ObjectName(asset);
    std::unordered_map<std::string,AnimatedSkeleton::Pose> sourceRests;
    for (const auto& node:result->description->nodes)
        if (!node.source_path.empty()) sourceRests.emplace(node.source_path,node.source_rest);
    std::unordered_map<std::string,size_t> sourceIndices;
    std::unordered_set<std::string_view> nativePaths;
    result->node_transforms.reserve(result->description->nodes.size());
    result->node_sources.assign(result->description->nodes.size(),-1);
    for (size_t nodeIndex=0;nodeIndex<result->description->nodes.size();++nodeIndex) {
        const auto& node=result->description->nodes[nodeIndex];
        const auto transform=targetTransforms.find(node.path);
        if (transform==targetTransforms.end() || !transform->second) return {};
        const bool native=!node.source_path.empty() && node.path==node.source_path;
        if (native) nativePaths.insert(node.path);
        WeakObject nodeTransform;
        if (!nodeTransform.Set(transform->second)) return {};
        result->node_transforms.push_back(std::move(nodeTransform));
        if (!native && (node.parent.empty() || nativePaths.contains(node.parent))) {
            WeakObject gameObject;
            if (!gameObject.Set(Invoke(Contract("component.get_game_object"),transform->second,nullptr))) return {};
            result->added_roots.push_back(std::move(gameObject));
        }
        if (node.driver=="identity") continue;
        const bool retarget=node.driver=="retarget_source";
        const auto& sourcePath=retarget?node.source_path:node.driver_source_path;
        const auto source=sourceTransforms.find(sourcePath);
        const auto sourceRest=sourceRests.find(sourcePath);
        const char* reason=nullptr;
        if (source==sourceTransforms.end() || !source->second) reason="missing or ambiguous source transform";
        else if (sourceRest==sourceRests.end()) reason="missing source_rest";
        else if (!ValidSkeletonRest(sourceRest->second)) reason="invalid source_rest";
        else if (!ValidSkeletonRest(node.target_rest)) reason="invalid target_rest";
        else if (!retarget && PoseRotationDot(sourceRest->second,node.target_rest)<0.9999f)
            reason="follow_source rest rotation mismatch";
        if (reason) {
            Log("BEM 1.6 cannot bind animated pose resource="+assetName+" node="+node.path+
                " source_path="+sourcePath+" reason="+reason);
            return {};
        }
        auto [index,inserted]=sourceIndices.emplace(sourcePath,result->sources.size());
        if (inserted) {
            AnimatedSkeleton::Source input;
            if (!input.transform.Set(source->second)) return {};
            input.path=sourcePath;
            input.rest=sourceRest->second;
            result->sources.push_back(std::move(input));
        }
        result->node_sources[nodeIndex]=static_cast<int32_t>(index->second);
        AnimatedSkeleton::Driven output;
        if (!output.transform.Set(transform->second)) return {};
        output.path=node.path;
        output.source=index->second;
        output.native=native;
        output.rest=node.target_rest;
        result->driven.push_back(std::move(output));
    }
    Log("BEM 1.6 animated skeleton bound resource="+assetName+
        " driven="+std::to_string(result->driven.size())+
        " native="+std::to_string(std::count_if(result->driven.begin(),result->driven.end(),
            [](const auto& bone){return bone.native;})));
    return result;
}

void RestoreAnimatedPose(AnimatedSkeleton& skeleton) {
    for (auto& bone:skeleton.driven) {
        if (!bone.applied || !bone.native) continue;
        bone.applied=false;
        AnimatedSkeleton::Pose live{};
        void* transform=bone.transform.Get();
        // Respect any native writer that ran after the skinning boundary.
        if (transform && ReadSkeletonPose(transform,live) && SameSkeletonPose(live,bone.output))
            SetTransformRest(transform,bone.input);
    }
}

void RetireAnimatedSkeleton(const std::shared_ptr<AnimatedSkeleton>& prior,
    const std::shared_ptr<AnimatedSkeleton>& next) {
    if (!prior || prior==next) return;
    RestoreAnimatedPose(*prior);
    for (const auto& object:prior->added_roots) {
        if (next && std::any_of(next->added_roots.begin(),next->added_roots.end(),
            [&](const auto& retained){return retained.instance_id==object.instance_id;})) continue;
        if (void* live=object.Get()) DestroyUnityObject(live);
    }
}

std::shared_ptr<AnimatedSkeleton> BindClonedAnimatedSkeleton(void* asset,const AnimatedSkeleton& source) {
    std::unordered_map<std::string,void*> transforms;
    if (!ReadResourceTransforms(asset,transforms)) {
        Log("BEM 1.6 clone transform scan failed resource="+ObjectName(asset));
        return {};
    }
    const auto& nodes=source.description->nodes;
    const auto root=std::find_if(nodes.begin(),nodes.end(),[](const auto& node){return node.parent.empty();});
    auto prefix=root!=nodes.end()?SkeletonAnchorPath(*root,transforms):std::string{};
    // Some packages already include the anchor in their rig paths.
    if (!prefix.empty() && root->path.starts_with(prefix+"/")) prefix.clear();
    std::unordered_map<std::string,void*> targetTransforms;
    targetTransforms.reserve(nodes.size());
    for (const auto& node:nodes) {
        const auto fullPath=node.path==node.source_path || prefix.empty()?node.path:prefix+"/"+node.path;
        const auto found=transforms.find(fullPath);
        if (found==transforms.end() || !found->second) {
            Log("BEM 1.6 clone target transform missing or ambiguous resource="+ObjectName(asset)+
                " fullPath="+fullPath+" node.path="+node.path);
            return {};
        }
        targetTransforms.emplace(node.path,found->second);
    }
    auto clone=BindAnimatedSkeleton(asset,source.description,targetTransforms,transforms);
    if (clone) {
        for (size_t i=0;i<source.driven.size();++i) {
            const auto& old=source.driven[i];
            if (!old.native || !old.sampled) continue;
            auto& copied=clone->driven[i];
            copied.output=old.output;
            copied.applied=true;
            copied.input=old.input;
        }
        RestoreAnimatedPose(*clone);
    }
    return clone;
}

using SkeletonLoopFn=void(__fastcall*)();
SkeletonLoopFn g_original_skeleton_early=nullptr;
SkeletonLoopFn g_original_skeleton_skinning=nullptr;
bool g_skeleton_loop_attempted=false;
bool g_skeleton_early_pending=false;
bool g_skeleton_valid_order=false;
bool g_skeleton_clone_hooks=false;
bool InstallSkeletonCloneHooks();

void TickAnimatedSkeletons(bool beforeAnimation) {
    if ((!g_enabled.load() && !g_stopping.load()) || g_pump_thread.load()!=GetCurrentThreadId()) return;
    std::unique_lock lock(g_state_mutex,std::try_to_lock);
    if (!lock.owns_lock() || !g_enabled.load()) return;
    if (beforeAnimation) {
        g_skeleton_early_pending=true;
    } else {
        if (!g_skeleton_early_pending) return;
        g_skeleton_early_pending=false;
        if (!g_skeleton_valid_order) {
            g_skeleton_valid_order=true;
            Log("BEM 1.6 PlayerLoop callbacks observed: ScriptRunBehaviourUpdate -> UpdateAllSkinnedMeshes");
        }
    }
    ConstructionScope scope;
    for (auto& record:g_completed) {
        auto& skeleton=record.animated_skeleton;
        if (!skeleton || !record.root.Get()) continue;
        if (beforeAnimation || g_stopping.load()) {
            RestoreAnimatedPose(*skeleton);
            continue;
        }
        // Read the whole source set before writing any target. A shared source
        // may itself be retargeted and must still drive from its original pose.
        const bool sampled=std::all_of(skeleton->sources.begin(),skeleton->sources.end(),[](auto& source) {
            void* transform=source.transform.Get();
            return transform && ReadSkeletonPose(transform,source.current);
        });
        bool applied=sampled;
        if (sampled) for (auto& bone:skeleton->driven) {
            void* transform=bone.transform.Get();
            bool wrote=false;
            if (transform && MapSkeletonPose(skeleton->sources[bone.source].rest,bone.rest,
                skeleton->sources[bone.source].current,bone.output)) {
                // Track a native write even if one of the TRS setters fails.
                bone.input=skeleton->sources[bone.source].current;
                bone.applied=bone.native;
                wrote=SetTransformRest(transform,bone.output);
                bone.sampled=wrote;
                if (!wrote && bone.native) {
                    SetTransformRest(transform,skeleton->sources[bone.source].current);
                    bone.applied=false;
                }
            }
            applied=applied && wrote;
        }
        if (applied && !skeleton->reported) {
            skeleton->reported=true;
            Log("BEM 1.6 animated pose applied resource="+skeleton->description->resource_id+
                " instance="+ObjectName(record.root.Get())+
                " driven="+std::to_string(skeleton->driven.size()));
        } else if (!applied && !skeleton->reported_failure) {
            skeleton->reported_failure=true;
            Log("BEM 1.6 animated pose update incomplete resource="+skeleton->description->resource_id);
        }
        if (applied && !skeleton->initial_dumped) {
            skeleton->initial_dumped=true;
            DumpSkeletonRuntime(record,"initial");
        }
        if (applied && !skeleton->motion_reported) {
            const auto isMotionBone=[&](const auto& bone) {
                return IsMotionDiagnosticBone(bone.path) || IsMotionDiagnosticBone(skeleton->sources[bone.source].path);
            };
            bool moving=false;
            for (const auto& bone:skeleton->driven) {
                if (!isMotionBone(bone)) continue;
                const auto& source=skeleton->sources[bone.source];
                const float dx=source.current[0]-source.rest[0];
                const float dy=source.current[1]-source.rest[1];
                const float dz=source.current[2]-source.rest[2];
                moving=moving || std::sqrt(dx*dx+dy*dy+dz*dz)>0.002f ||
                    PoseRotationDeltaDegrees(source.current,source.rest)>1.f;
            }
            if (moving) {
                skeleton->motion_reported=true;
                DumpSkeletonRuntime(record,"motion");
                std::string sample;
                for (const auto& bone:skeleton->driven) {
                    if (!isMotionBone(bone)) continue;
                    if (!sample.empty()) sample+="; ";
                    sample+=FormatMotionSample(bone,skeleton->sources[bone.source]);
                }
                Log("BEM 1.6 motion sample resource="+skeleton->description->resource_id+
                    " instance="+ObjectName(record.root.Get())+" bones="+sample);
            }
        }
    }
    if (beforeAnimation && g_stopping.load()) {
        g_shutdown_skeleton_pending.store(false);
        if (g_shutdown_other_ready.load()) g_shutdown_ack.store(true);
        g_shutdown_cv.notify_all();
    }
}

void __fastcall SkeletonBeforeAnimation() {
    try { TickAnimatedSkeletons(true); } catch (...) { /* Keep the native PlayerLoop running. */ }
    g_original_skeleton_early();
}
void __fastcall SkeletonBeforeSkinning() {
    try { TickAnimatedSkeletons(false); } catch (...) { /* Keep the native PlayerLoop running. */ }
    g_original_skeleton_skinning();
}

void* NativeSkeletonLoopEntry(void* pointer,HMODULE player) {
    MEMORY_BASIC_INFORMATION page{};
    if (!pointer || !VirtualQuery(pointer,&page,sizeof(page)) ||
        page.State!=MEM_COMMIT || page.AllocationBase!=player ||
        (page.Protect&(PAGE_GUARD|PAGE_NOACCESS))) return nullptr;
    const auto executable=[](DWORD protection) {
        return (protection&(PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY))!=0;
    };
    if (executable(page.Protect)) return pointer;
    // Unity can export the native update slot as a pointer to the callback.
    const auto address=reinterpret_cast<uintptr_t>(pointer);
    const auto end=reinterpret_cast<uintptr_t>(page.BaseAddress)+page.RegionSize;
    if (end-address<sizeof(void*)) return nullptr;
    void* indirect=nullptr;
    std::memcpy(&indirect,pointer,sizeof(indirect));
    if (!indirect || !VirtualQuery(indirect,&page,sizeof(page)) || page.State!=MEM_COMMIT ||
        page.AllocationBase!=player || (page.Protect&(PAGE_GUARD|PAGE_NOACCESS)) ||
        !executable(page.Protect)) return nullptr;
    return indirect;
}

bool ResolveSkeletonLoop(void*& early,void*& skinning) {
    constexpr char module[]="UnityEngine.CoreModule.dll";
    const auto player=GetModuleHandleW(L"UnityPlayer.dll");
    if (!player || !g_host->resolve_class || !g_host->resolve_field || !g_host->field_get_value_object ||
        !Contract("skeleton.current_player_loop")->resolved) return false;
    BE_ResolvedFieldV1 typeField{},functionField{};
    const BE_FieldDescriptorV1 typeDescriptor{module,"UnityEngine.LowLevel","PlayerLoopSystemInternal","type","System.Type"};
    const BE_FieldDescriptorV1 functionDescriptor{module,"UnityEngine.LowLevel","PlayerLoopSystemInternal","updateFunction","System.IntPtr"};
    if (g_host->resolve_field(g_host->context,&typeDescriptor,&typeField)!=BE_Result_Ok ||
        g_host->resolve_field(g_host->context,&functionDescriptor,&functionField)!=BE_Result_Ok) return false;
    const std::array markers{
        "Update+ScriptRunBehaviourUpdate", "PreLateUpdate+DirectorUpdateAnimationEnd",
        "PreLateUpdate+ScriptRunBehaviourLateUpdate", "PostLateUpdate+UpdateAllSkinnedMeshes"
    };
    std::array<BE_ResolvedClassV1,markers.size()> classes{};
    for (size_t i=0;i<classes.size();++i)
        if (g_host->resolve_class(g_host->context,module,"UnityEngine.PlayerLoop",markers[i],&classes[i])!=BE_Result_Ok ||
            !classes[i].type_object) return false;

    void* loop=Invoke(Contract("skeleton.current_player_loop"),nullptr,nullptr);
    // Unity flattens the PlayerLoop tree into a depth-first array of these
    // internal value types. Array position is the execution order.
    const int count=ArrayLength(loop);
    if (count<1 || count>2048) return false;
    std::array<int,markers.size()> indices{-1,-1,-1,-1};
    for (int i=0;i<count;++i) {
        void* element=ArrayValue(loop,i);
        if (!element) return false;
        void* type=g_host->field_get_value_object(g_host->context,typeField.field_info,element);
        for (size_t j=0;j<classes.size();++j) {
            if (type!=classes[j].type_object) continue;
            if (indices[j]!=-1) return false;
            indices[j]=i;
            if (j==0 || j==3) {
                void* pointer=nullptr;
                void* boxed=g_host->field_get_value_object(g_host->context,functionField.field_info,element);
                if (!Unbox(boxed,pointer)) return false;
                (j==0?early:skinning)=NativeSkeletonLoopEntry(pointer,player);
            }
        }
    }
    return early && skinning && early!=skinning && indices[0]>=0 && indices[0]<indices[1] &&
        indices[1]<indices[2] && indices[2]<indices[3];
}

void InstallSkeletonPlayerLoop() {
    if (g_skeleton_loop_attempted) return;
    g_skeleton_loop_attempted=true;
    void* early=nullptr;
    void* skinning=nullptr;
    if (!ResolveSkeletonLoop(early,skinning)) {
        Log("BEM 1.6 PlayerLoop order or native stage entry unavailable");
        return;
    }
    const bool before=g_host->create_hook(g_host->context,kModuleId,early,
        reinterpret_cast<void*>(&SkeletonBeforeAnimation),reinterpret_cast<void**>(&g_original_skeleton_early))==BE_Result_Ok;
    const bool after=g_host->create_hook(g_host->context,kModuleId,skinning,
        reinterpret_cast<void*>(&SkeletonBeforeSkinning),reinterpret_cast<void**>(&g_original_skeleton_skinning))==BE_Result_Ok;
    if (before && after)
        Log("BEM 1.6 PlayerLoop hooks installed: ScriptRunBehaviourUpdate / UpdateAllSkinnedMeshes");
    else
        Log("BEM 1.6 PlayerLoop hook installation refused before="+std::to_string(before)+" skinning="+std::to_string(after));
}

bool AnimatedSkeletonAvailable() {
    if (!g_skeleton_valid_order || !g_original_skeleton_early || !g_original_skeleton_skinning) {
        Log("BEM 1.6 animated resource awaits PlayerLoop phase confirmation");
        return false;
    }
    if (!g_skeleton_clone_hooks) g_skeleton_clone_hooks=InstallSkeletonCloneHooks();
    return g_skeleton_clone_hooks;
}

void ResetSkeletonPlayerLoop() {
    g_skeleton_loop_attempted=false;
    g_skeleton_early_pending=false;
    g_skeleton_valid_order=false;
    g_skeleton_clone_hooks=false;
    // The Host retires detours separately. A fresh installation updates the
    // original pointers before the new callbacks run.
}

