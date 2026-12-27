
using SkeletonQuaternion=std::array<float,4>;
enum class SkeletonTranslation { Delta, LockRest, ScaleRatio };

struct AnimatedSkeleton {
    using Pose=std::array<float,10>;
    struct Source {
        WeakObject transform;
        std::string path;
        Pose rest{}, current{};
        bool sampled=false;
    };
    struct Driven {
        WeakObject transform;
        std::string path;
        Pose rest{}, output{}, input{};
        size_t source=0;
        SkeletonTranslation translation=SkeletonTranslation::Delta;
        float translation_ratio=1.f;
        bool uniform_attachment_scale=false;
        bool native=false;
        bool applied=false;
    };
    struct Offhand {
        struct RotationWrite {
            SkeletonQuaternion prior{}, output{};
            bool applied=false;
        };
        std::array<WeakObject,3> bones;
        std::array<RotationWrite,3> writes;
        std::array<size_t,3> driven_indices{SIZE_MAX,SIZE_MAX,SIZE_MAX};
        WeakObject weapon_anchor;
        WeakObject own_weapon_anchor;
        WeakObject ik_target;
        float upper_rest_length=0.f, lower_rest_length=0.f;
    };
    struct PropWrite {
        WeakObject anchor;
        StrongReference target;
        Pose input{}, output{};
        bool applied_position=false, applied_rotation=false;
        bool reported=false;
        Matrix4x4Raw mapped_anchor{};
        bool weapon=false,mapped_valid=false;
    };
    std::optional<Offhand> offhand, right_grip;
    std::shared_ptr<const BemSkeletonResource> description;
    std::shared_ptr<const BemPropOffsets> prop_offsets;
    std::string prop_resource_id;
    size_t declared_prop_count=0;
    bool has_weapon_offsets=false;
    std::vector<PropWrite> prop_writes;
    std::vector<Source> sources;
    std::unordered_set<std::string> optional_native_paths;
    std::vector<WeakObject> node_transforms;
    std::vector<int32_t> node_sources;
    std::vector<Driven> driven;
    std::vector<WeakObject> added_roots;
    bool reported=false;
    bool reported_failure=false;
    bool initial_dumped=false;
    bool motion_reported=false;
    uint64_t next_attachment_sample_ms=0;
    bool attachment_dump_started=false;
    bool attachment_scan_failed=false;
    size_t last_active_weapon_count=SIZE_MAX;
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

SkeletonQuaternion MultiplySkeletonRotation(const SkeletonQuaternion& a,const SkeletonQuaternion& b) {
    return {
        a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],
        a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
        a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],
        a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]
    };
}
#include "model_skeleton_ik_math.inc"
#include "model_prop_offsets.inc"

bool MapSkeletonPose(const AnimatedSkeleton::Pose& source,const AnimatedSkeleton::Driven& bone,
    const AnimatedSkeleton::Pose& current,AnimatedSkeleton::Pose& output) {
    const auto& target=bone.rest;
    const SkeletonQuaternion inverseSource{-source[3],-source[4],-source[5],source[6]};
    const SkeletonQuaternion targetRotation{target[3],target[4],target[5],target[6]};
    const SkeletonQuaternion currentRotation{current[3],current[4],current[5],current[6]};
    const auto basis=MultiplySkeletonRotation(targetRotation,inverseSource);
    auto rotation=MultiplySkeletonRotation(basis,currentRotation);
    if (!NormalizeSkeletonRotation(rotation)) return false;
    output=target;
    std::copy(rotation.begin(),rotation.end(),output.begin()+3);

    if (bone.translation==SkeletonTranslation::ScaleRatio) {
        for (size_t i=0;i<3;++i) output[i]+=(current[i]-source[i])*bone.translation_ratio;
    } else if (bone.translation==SkeletonTranslation::Delta) {
        const float scale=target[7]/source[7];
        const auto delta=RotateSkeletonVector(basis,{
            (current[0]-source[0])*scale,(current[1]-source[1])*scale,(current[2]-source[2])*scale
        });
        output[0]+=delta.x;
        output[1]+=delta.y;
        output[2]+=delta.z;
        if (bone.uniform_attachment_scale && current[7]>0.f &&
            std::abs(current[7]-current[8])<1e-5f && std::abs(current[7]-current[9])<1e-5f)
            std::fill(output.begin()+7,output.end(),current[7]*scale);
    }
    return std::all_of(output.begin(),output.end(),[](float value){return std::isfinite(value);});
}

std::string_view SkeletonNodeName(std::string_view path) {
    const auto slash=path.find_last_of('/');
    return slash==std::string_view::npos?path:path.substr(slash+1);
}

SkeletonTranslation SkeletonTranslationFor(std::string_view path) {
    auto name=SkeletonNodeName(path);
    if (name=="Bip001_Pelvis") return SkeletonTranslation::ScaleRatio;
    if (!name.starts_with("Bip001_")) return SkeletonTranslation::Delta;
    name.remove_prefix(7);
    if (name.starts_with("L_") || name.starts_with("R_")) name.remove_prefix(2);
    constexpr std::string_view locked[]{"Spine","Neck","Head","Clavicle","UpperArm",
        "Forearm","Hand","Finger","Thigh","Calf","Foot","Toe"};
    for (auto segment:locked) {
        if (name==segment || (name.starts_with(segment) &&
            (name[segment.size()]=='_' || (name[segment.size()]>='0' && name[segment.size()]<='9'))))
            return SkeletonTranslation::LockRest;
    }
    return SkeletonTranslation::Delta;
}

float SkeletonPelvisTravelRatio(const BemSkeletonNode& pelvis,
    const std::vector<BemSkeletonNode>& nodes) {
    const float sourceHeight=pelvis.source_rest[1];
    if (std::abs(sourceHeight)>1e-5f) {
        const float ratio=pelvis.target_rest[1]/sourceHeight;
        if (std::isfinite(ratio) && ratio>0.f) return ratio;
    }

    // Bip001 can carry the height above the pelvis, with the pelvis local Y at zero.
    float sourceLength=0.f,targetLength=0.f;
    for (const auto& node:nodes) {
        if (node.source_path.empty() || !node.path.starts_with(pelvis.path) ||
            node.path.size()<=pelvis.path.size() || node.path[pelvis.path.size()]!='/') continue;
        const auto name=SkeletonNodeName(node.source_path);
        if (name!="Bip001_L_Calf" && name!="Bip001_L_Foot" &&
            name!="Bip001_R_Calf" && name!="Bip001_R_Foot") continue;
        const auto& source=node.source_rest;
        const auto& target=node.target_rest;
        sourceLength+=SkeletonIkVector{source[0],source[1],source[2]}.Length();
        targetLength+=SkeletonIkVector{target[0],target[1],target[2]}.Length();
    }
    if (sourceLength>1e-5f && targetLength>1e-5f && std::isfinite(targetLength/sourceLength))
        return targetLength/sourceLength;
    return 1.f;
}

#include "model_skeleton_offhand.inc"

bool IsMotionDiagnosticBone(std::string_view path) {
    const auto name=SkeletonNodeName(path);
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

struct AttachmentSample {
    struct Node {
        void* transform;
        std::string path;
        std::string parent;
        std::string_view kind;
        std::string_view active;
        std::string before;
        std::string after;
    };
    std::vector<Node> nodes;
    std::array<void*,2> hands{};
    uint64_t time_ms=0;
    size_t active_weapons=0;
};

std::string AttachmentPoseText(void* transform,const std::array<Matrix4x4Raw,2>& hands,
    const std::array<bool,2>& handAvailable) {
    Matrix4x4Raw world{},inverse{};
    AnimatedSkeleton::Pose local{};
    std::string result;
    if (ReadSkeletonPose(transform,local)) result=SkeletonPoseText(local);
    result.push_back('\t');
    if (InvokeValue(Contract("transform.local_to_world"),transform,nullptr,world))
        result+=SkeletonMatrixText(world);
    const bool inverseAvailable=InvokeValue(Contract("transform.world_to_local"),transform,nullptr,inverse);
    for (size_t side=0;side<hands.size();++side) {
        result.push_back('\t');
        if (!inverseAvailable || !handAvailable[side]) continue;
        Matrix4x4Raw relative{};
        for (int column=0;column<4;++column)
            for (int row=0;row<4;++row)
                for (int k=0;k<4;++k)
                    relative.m[column*4+row]+=inverse.m[k*4+row]*hands[side].m[column*4+k];
        result+=SkeletonMatrixText(relative);
    }
    return result;
}

void ReadAttachmentSample(AttachmentSample& sample,bool before) {
    std::array<Matrix4x4Raw,2> hands{};
    std::array<bool,2> handAvailable{};
    for (size_t side=0;side<hands.size();++side)
        handAvailable[side]=sample.hands[side] && InvokeValue(Contract("transform.local_to_world"),
            sample.hands[side],nullptr,hands[side]);
    for (auto& node:sample.nodes) {
        auto& pose=before?node.before:node.after;
        pose=AttachmentPoseText(node.transform,hands,handAvailable);
    }
}

AttachmentSample CaptureAttachmentSample(void* root,AnimatedSkeleton& skeleton) {
    const auto& resource=skeleton.description->resource_id;
    if (resource!="chr_0040_sweetpie_postmodel" && resource!="chr_0040_sweetpie_uimodel" &&
        resource!="chr_0017_yvonne_postmodel" && resource!="chr_0017_yvonne_uimodel") return {};
    const auto now=GetTickCount64();
    if (now<skeleton.next_attachment_sample_ms) return {};
    skeleton.next_attachment_sample_ms=now+1000;
    bool active=false;
    if (!InvokeValue(Contract("audit.active_hierarchy"),root,nullptr,active) || !active) return {};
    std::unordered_map<std::string,void*> transforms;
    if (!ReadResourceTransforms(root,transforms)) {
        if (!skeleton.attachment_scan_failed) Log("BEM 1.6 attachment hierarchy scan failed resource="+resource);
        skeleton.attachment_scan_failed=true;
        return {};
    }
    skeleton.attachment_scan_failed=false;

    AttachmentSample sample;
    sample.time_ms=now;
    std::unordered_map<std::string,std::string_view> weaponPaths;
    std::unordered_set<std::string> weaponParents;
    for (const auto& [path,transform]:transforms) {
        if (!transform || path.empty()) continue;
        const auto slash=path.find_last_of('/');
        auto name=path.substr(slash==std::string::npos?0:slash+1);
        for (char& c:name) c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (!name.starts_with("wpn_") && !name.starts_with("p_wpn_")) continue;
        weaponParents.insert(slash==std::string::npos?std::string{}:path.substr(0,slash));
        void* gameObject=Invoke(Contract("component.get_game_object"),transform,nullptr,false);
        bool weaponActive=false;
        const bool known=gameObject && InvokeValue(Contract("audit.active_hierarchy"),gameObject,nullptr,weaponActive);
        weaponPaths.emplace(path,known?(weaponActive?"1":"0"):"");
        if (weaponActive) ++sample.active_weapons;
    }
    for (const auto& [path,transform]:transforms) {
        if (!transform) continue;
        const auto slash=path.find_last_of('/');
        const std::string_view name=std::string_view(path).substr(slash==std::string::npos?0:slash+1);
        const auto parent=slash==std::string::npos?std::string{}:path.substr(0,slash);
        std::string_view kind;
        std::string_view activeState;
        if (name=="Bip001_L_Hand" || name=="Bip001_R_Hand") {
            kind="hand";
            sample.hands[name=="Bip001_L_Hand"?0:1]=transform;
        } else if (const auto weapon=weaponPaths.find(path);weapon!=weaponPaths.end()) {
            kind="weapon";
            activeState=weapon->second;
        }
        else if (weaponParents.contains(path)) kind="weapon_parent";
        else if (name.starts_with("IK_") || name.starts_with("PropBone_")) kind="candidate";
        else if (name=="Bip001_L_Clavicle" || name=="Bip001_R_Clavicle" ||
            name=="Bip001_L_UpperArm" || name=="Bip001_R_UpperArm" ||
            name=="Bip001_L_Forearm" || name=="Bip001_R_Forearm" ||
            name=="Bip001_L_Foot" || name=="Bip001_R_Foot") kind="limb";
        else if (std::any_of(weaponPaths.begin(),weaponPaths.end(),[&](const auto& entry) {
            const auto& weapon=entry.first;
            return path.size()>weapon.size() && path[weapon.size()]=='/' && path.starts_with(weapon);
        })) {
            if (path.find("/Mesh_all/")!=std::string::npos) continue;
            kind="weapon_node";
        }
        if (!kind.empty()) sample.nodes.push_back({transform,path,parent,kind,activeState,{},{}});
    }
    std::sort(sample.nodes.begin(),sample.nodes.end(),[](const auto& a,const auto& b) {return a.path<b.path;});
    ReadAttachmentSample(sample,true);
    return sample;
}

void WriteAttachmentSample(const CompletedResource& record,AttachmentSample& sample,bool applied,
    const OffhandFrame& offhand,const OffhandResult& correction,const OffhandFrame& rightGrip,
    const OffhandResult& rightCorrection) {
    if (sample.nodes.empty()) return;
    auto& skeleton=*record.animated_skeleton;
    wchar_t localAppData[32768]{};
    const DWORD length=GetEnvironmentVariableW(L"LOCALAPPDATA",localAppData,
        static_cast<DWORD>(std::size(localAppData)));
    if (!length || length>=std::size(localAppData)) return;
    const auto filename="BEM16_attachments_"+skeleton.description->resource_id+"_"+
        std::to_string(GetCurrentProcessId())+"_"+std::to_string(record.root.instance_id)+".tsv";
    const auto path=std::filesystem::path(localAppData)/L"BetterEndfieldNext"/L"logs"/Utf8Path(filename);
    const bool first=!skeleton.attachment_dump_started;
    std::ofstream stream(path,std::ios::binary|(first?std::ios::trunc:std::ios::app));
    if (!stream) {
        Log("BEM 1.6 attachment sample open failed: "+PackagePathUtf8(path));
        return;
    }
    if (first) stream<<"tick_ms\tapplied\tactive_weapons\tkind\tpath\tparent_path\tweapon_active"
        "\tbefore_local_trs\tbefore_world_matrix\tbefore_left_hand_in_node\tbefore_right_hand_in_node"
        "\tafter_local_trs\tafter_world_matrix\tafter_left_hand_in_node\tafter_right_hand_in_node"
        "\toffhand_weight\toffhand_applied\toffhand_clamped\tleft_hand_before_ik_shift_m\tleft_hand_after_ik_shift_m"
        "\tnative_left_hand_to_ik_target_m\tindependent_grip_applied\tindependent_grip_clamped\n";
    ReadAttachmentSample(sample,false);
    for (const auto& node:sample.nodes) {
        stream<<sample.time_ms<<'\t'<<applied<<'\t'<<sample.active_weapons<<'\t'<<node.kind<<'\t'
            <<node.path<<'\t'<<node.parent<<'\t'<<node.active<<'\t'<<node.before<<'\t'<<node.after<<'\t';
        if (node.transform==offhand.weapon) {
            stream<<correction.weight<<'\t'<<correction.applied<<'\t'<<correction.clamped<<'\t';
            if (correction.before_ik_error) stream<<*correction.before_ik_error;
            stream<<'\t';
            if (correction.after_ik_error) stream<<*correction.after_ik_error;
            stream<<'\t';
            if (offhand.native_ik_distance) stream<<*offhand.native_ik_distance;
        } else stream<<"\t\t\t\t\t";
        stream<<'\t';
        const OffhandResult* independent=nullptr;
        if (offhand.independent && node.transform==offhand.weapon) independent=&correction;
        if (rightGrip.independent && node.transform==rightGrip.weapon) independent=&rightCorrection;
        if (independent) stream<<independent->applied<<'\t'<<independent->clamped;
        else stream<<'\t';
        stream<<'\n';
    }
    stream.close();
    if (!stream) return;
    skeleton.attachment_dump_started=true;
    if (first || skeleton.last_active_weapon_count!=sample.active_weapons) {
        skeleton.last_active_weapon_count=sample.active_weapons;
        Log("BEM 1.6 attachment sample resource="+skeleton.description->resource_id+
            " instanceId="+std::to_string(record.root.instance_id)+
            " activeWeapons="+std::to_string(sample.active_weapons)+" file="+PackagePathUtf8(path));
    }
}

void DumpSkeletonRuntime(const CompletedResource& record,std::string_view stage) {
    const auto& skeleton=*record.animated_skeleton;
#if defined(__ANDROID__)
    const char* diagnostics=std::getenv("BETTER_ENDFIELD_NEXT_DIAGNOSTICS_PATH");
    if (!diagnostics || !*diagnostics) return;
    const auto directory=std::filesystem::path(diagnostics).parent_path();
#else
    wchar_t localAppData[32768]{};
    const DWORD pathLength=GetEnvironmentVariableW(L"LOCALAPPDATA",localAppData,
        static_cast<DWORD>(std::size(localAppData)));
    if (!pathLength || pathLength>=std::size(localAppData)) {
        Log("BEM 1.6 runtime dump skipped: LOCALAPPDATA unavailable");
        return;
    }
    const auto directory=std::filesystem::path(localAppData)/L"BetterEndfieldNext"/L"logs";
#endif
    std::error_code error;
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
    const std::unordered_map<std::string,void*>& sourceTransforms,
    const std::unordered_set<std::string>& optionalNativePaths) {
    auto result=std::make_shared<AnimatedSkeleton>();
    result->description=std::move(skeleton);
    result->optional_native_paths=optionalNativePaths;
    const auto assetName=ObjectName(asset);
    std::unordered_map<std::string,AnimatedSkeleton::Pose> sourceRests;
    std::unordered_set<std::string_view> followSources, parents;
    for (const auto& node:result->description->nodes) {
        if (!node.source_path.empty()) sourceRests.emplace(node.source_path,node.source_rest);
        if (node.driver=="follow_source") followSources.insert(node.driver_source_path);
        if (!node.parent.empty()) parents.insert(node.parent);
    }
    size_t skippedUnchanged=0, skippedMissing=0;
    std::unordered_map<std::string,size_t> sourceIndices;
    std::unordered_set<std::string_view> nativePaths;
    result->node_transforms.resize(result->description->nodes.size());
    result->node_sources.assign(result->description->nodes.size(),-1);
    for (size_t nodeIndex=0;nodeIndex<result->description->nodes.size();++nodeIndex) {
        const auto& node=result->description->nodes[nodeIndex];
        const auto transform=targetTransforms.find(node.path);
        if (transform==targetTransforms.end() && optionalNativePaths.contains(node.path)) {
            ++skippedMissing;
            continue;
        }
        if (transform==targetTransforms.end() || !transform->second) return {};
        const bool native=!node.source_path.empty() && node.path==node.source_path;
        if (native) nativePaths.insert(node.path);
        if (!result->node_transforms[nodeIndex].Set(transform->second)) return {};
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
        const bool unchanged=native && retarget && SameSkeletonPose(sourceRest->second,node.target_rest);
        if (unchanged) {
            ++skippedUnchanged;
            if (!followSources.contains(sourcePath)) continue;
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
        if (unchanged) continue;
        AnimatedSkeleton::Driven output;
        if (!output.transform.Set(transform->second)) return {};
        output.path=node.path;
        output.source=index->second;
        output.native=native;
        output.rest=node.target_rest;
        output.translation=SkeletonTranslationFor(node.path);
        if (retarget && output.translation==SkeletonTranslation::Delta)
            output.translation=SkeletonTranslationFor(sourcePath);
        if (output.translation==SkeletonTranslation::ScaleRatio)
            output.translation_ratio=SkeletonPelvisTravelRatio(node,result->description->nodes);
        const auto name=SkeletonNodeName(node.path);
        output.uniform_attachment_scale=!parents.contains(node.path) &&
            (name.starts_with("wep_") || name.starts_with("wpn_") || name.starts_with("PropBone_"));
        result->driven.push_back(std::move(output));
    }
    BindSkeletonOffhand(*result,targetTransforms,sourceTransforms);
    if (ModelRuntimeDiagnosticsEnabled()) Log("BEM 1.6 animated skeleton bound resource="+assetName+
        " total_nodes="+std::to_string(result->description->nodes.size())+
        " driven="+std::to_string(result->driven.size())+
        " skipped_unchanged="+std::to_string(skippedUnchanged)+
        " skipped_missing="+std::to_string(skippedMissing)+
        " offhand_ik="+(result->offhand?"1":"0")+
        " native="+std::to_string(std::count_if(result->driven.begin(),result->driven.end(),
            [](const auto& bone){return bone.native;})));
    return result;
}

void RestoreAnimatedPose(AnimatedSkeleton& skeleton) {
    for (auto& prop:skeleton.prop_writes) RestorePropOffset(prop);
    for (size_t i=0;i<skeleton.driven.size();++i) {
        auto& bone=skeleton.driven[i];
        if (!bone.applied || !bone.native) continue;
        bone.applied=false;
        AnimatedSkeleton::Pose live{};
        void* transform=bone.transform.Get();
        auto expected=bone.output;
        for (const auto* arm:{&skeleton.offhand,&skeleton.right_grip}) {
            if (!*arm) continue;
            for (size_t j=0;j<(*arm)->writes.size();++j) {
                const auto& write=(*arm)->writes[j];
                if ((*arm)->driven_indices[j]==i && write.applied)
                    std::copy(write.output.begin(),write.output.end(),expected.begin()+3);
            }
        }
        // Respect any native writer that ran after the skinning boundary.
        if (transform && ReadSkeletonPose(transform,live) && SameSkeletonPose(live,expected))
            SetTransformRest(transform,bone.input);
    }
    if (skeleton.offhand) RestoreSkeletonOffhand(*skeleton.offhand);
    if (skeleton.right_grip) RestoreSkeletonOffhand(*skeleton.right_grip);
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

using SkeletonPaths=std::unordered_map<std::string,void*>;
std::string SkeletonTargetPrefix(const BemSkeletonResource& rig,const SkeletonPaths& paths) {
    const auto root=std::find_if(rig.nodes.begin(),rig.nodes.end(),[](const auto& node){return node.parent.empty();});
    if (root==rig.nodes.end()) return {};
    auto prefix=SkeletonAnchorPath(*root,paths);
    // Some packages already include the anchor in their rig paths.
    if (!prefix.empty() && root->path.starts_with(prefix+"/")) prefix.clear();
    return prefix;
}

// Serialized seeds and the compatibility runtime have no private recipe to
// adopt. Resolve their full hierarchy and compile the static pose mapping.
std::shared_ptr<AnimatedSkeleton> BindSerializedPose(void* asset,
    const std::shared_ptr<const BemSkeletonResource>& description,const SkeletonPaths& transforms,
    const std::unordered_set<std::string>& optionalNativePaths={}) {
    const auto prefix=SkeletonTargetPrefix(*description,transforms);
    SkeletonPaths targetTransforms;
    targetTransforms.reserve(description->nodes.size());
    for (const auto& node:description->nodes) {
        const auto fullPath=node.path==node.source_path || prefix.empty()?node.path:prefix+"/"+node.path;
        const auto found=transforms.find(fullPath);
        if (found==transforms.end() || !found->second) {
            if (found==transforms.end() && optionalNativePaths.contains(node.path)) continue;
            Log("BEM 1.6 clone target transform missing or ambiguous resource="+ObjectName(asset)+
                " fullPath="+fullPath+" node.path="+node.path);
            return {};
        }
        targetTransforms.emplace(node.path,found->second);
    }
    return BindAnimatedSkeleton(asset,description,targetTransforms,transforms,optionalNativePaths);
}

// A private prefab has already resolved rest poses, follow_source dependencies,
// translation policy and palette ownership. Only the sampled and driven paths
// need instance handles. Never copy a template's live pose or Transform.
std::shared_ptr<AnimatedSkeleton> BindPreparedPose(void* asset,const AnimatedSkeleton& source,const SkeletonPaths& paths) {
    auto clone=std::make_shared<AnimatedSkeleton>();
    clone->description=source.description;
    const auto prefix=SkeletonTargetPrefix(*source.description,paths);
    const auto resolve=[&](const std::string& path,bool native)->void* {
        const auto it=native || prefix.empty()?paths.find(path):paths.find(prefix+"/"+path);
        return it==paths.end()?nullptr:it->second;
    };
    size_t missing=0;
    clone->sources.reserve(source.sources.size());
    for (const auto& rule:source.sources) {
        auto& input=clone->sources.emplace_back();
        input.path=rule.path;input.rest=rule.rest;
        if (!input.transform.Set(resolve(input.path,true))) ++missing;
    }
    clone->driven.reserve(source.driven.size());
    for (const auto& rule:source.driven) {
        auto& out=clone->driven.emplace_back();
        out.path=rule.path;out.source=rule.source;out.rest=rule.rest;
        out.native=rule.native;out.translation=rule.translation;out.translation_ratio=rule.translation_ratio;
        out.uniform_attachment_scale=rule.uniform_attachment_scale;
        if (!out.transform.Set(resolve(out.path,out.native))) ++missing;
    }
    // The IK helper uses only native arm nodes and native weapon anchors.
    if (source.offhand) BindSkeletonOffhand(*clone,paths,paths);
    const auto& nodes=source.description->nodes;
    if (ModelRuntimeDiagnosticsEnabled()) {
        clone->node_sources=source.node_sources;
        clone->node_transforms.resize(nodes.size());
        for (size_t i=0;i<nodes.size();++i)
            clone->node_transforms[i].Set(resolve(nodes[i].path,nodes[i].path==nodes[i].source_path));
    }
    if (missing || ModelRuntimeDiagnosticsEnabled())
        Log("BEM 1.6 animated skeleton bound resource="+ObjectName(asset)+
            " total_nodes="+std::to_string(nodes.size())+" driven="+std::to_string(clone->driven.size())+
            " skipped_missing="+std::to_string(missing)+" offhand_ik="+(clone->offhand?"1":"0")+
            " mapping=template");
    return clone;
}

std::shared_ptr<AnimatedSkeleton> BindClonedAnimatedSkeleton(void* asset,const AnimatedSkeleton& source,
    const SkeletonPaths* prefabPaths=nullptr) {
    SkeletonPaths local;
    if (!prefabPaths && !ReadResourceTransforms(asset,local)) {
        Log("BEM 1.6 clone transform scan failed resource="+ObjectName(asset));
        return {};
    }
    const auto& transforms=prefabPaths?*prefabPaths:local;
    if (!source.description) {
        auto clone=std::make_shared<AnimatedSkeleton>();
        BindClonedPropOffsets(asset,*clone,source,transforms);
        return clone;
    }
    auto clone=prefabPaths?BindPreparedPose(asset,source,transforms):
        BindSerializedPose(asset,source.description,transforms,source.optional_native_paths);
    if (clone) {
        BindClonedPropOffsets(asset,*clone,source,transforms);
        if (clone->offhand && source.offhand) clone->offhand->writes=source.offhand->writes;
        if (clone->right_grip && source.right_grip) clone->right_grip->writes=source.right_grip->writes;
        std::unordered_map<std::string_view,const AnimatedSkeleton::Driven*> applied;
        for (const auto& bone:source.driven)
            if (bone.native && bone.applied) applied.emplace(bone.path,&bone);
        for (auto& bone:clone->driven) {
            const auto old=applied.find(bone.path);
            if (old==applied.end()) continue;
            bone.output=old->second->output;
            bone.applied=true;
            bone.input=old->second->input;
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
    const bool diagnostics=ModelRuntimeDiagnosticsEnabled();
    ConstructionScope scope;
    // Remove visual deltas first so retargeting samples the real native pose.
    if (beforeAnimation || g_stopping.load()) LivePrefab::MotionPhase(true);
    for (auto& record:g_completed) {
        // A disabled staging hierarchy or serialized prefab is a recipe, not
        // a player. Animating it would bake this frame into the next clone.
        if (record.private_prefab && !record.prefab_instance) continue;
        auto& skeleton=record.animated_skeleton;
        void* root=skeleton?record.root.Get():nullptr;
        if (!root) continue;
        if (beforeAnimation || g_stopping.load()) {
            const bool early=beforeAnimation && !g_stopping.load() && skeleton->has_weapon_offsets;
            if (early) CaptureMappedGrips(*skeleton);
            RestoreAnimatedPose(*skeleton);
            if (early) ApplyModelPropOffsets(root,*skeleton,true);
            continue;
        }
        if (!skeleton->description) {
            ApplyModelPropOffsets(root,*skeleton);
            continue;
        }
        // Read the whole source set before writing any target. A shared source
        // may itself be retargeted and must still drive from its original pose.
        bool sampled=true;
        for (auto& source:skeleton->sources) {
            void* transform=source.transform.Get();
            source.sampled=transform && ReadSkeletonPose(transform,source.current);
            sampled&=source.sampled;
        }
        AttachmentSample attachments;
        if (diagnostics && sampled) try { attachments=CaptureAttachmentSample(root,*skeleton); }
        catch (...) { /* Diagnostics must not interrupt pose writes. */ }
        OffhandFrame offhand,rightGrip;
        if (sampled && skeleton->offhand) {
            void* leftWeapon=skeleton->right_grip?
                ActiveSkeletonWeapon(skeleton->offhand->own_weapon_anchor.Get()):nullptr;
            void* rightWeapon=leftWeapon?
                ActiveSkeletonWeapon(skeleton->right_grip->own_weapon_anchor.Get()):nullptr;
            if (leftWeapon && rightWeapon) {
                offhand=CaptureIndependentGrip(*skeleton->offhand,leftWeapon);
                rightGrip=CaptureIndependentGrip(*skeleton->right_grip,rightWeapon);
                if (!offhand.independent || !rightGrip.independent) offhand=rightGrip={};
            } else {
                offhand=CaptureSkeletonOffhand(*skeleton->offhand,!attachments.nodes.empty());
            }
        }
        bool applied=sampled;
        for (auto& bone:skeleton->driven) {
            // A released attachment must not freeze the rest of the rig.
            if (!skeleton->sources[bone.source].sampled) continue;
            void* transform=bone.transform.Get();
            bool wrote=false;
            if (transform && MapSkeletonPose(skeleton->sources[bone.source].rest,bone,
                skeleton->sources[bone.source].current,bone.output)) {
                // Track a native write even if one of the TRS setters fails.
                bone.input=skeleton->sources[bone.source].current;
                bone.applied=bone.native;
                wrote=SetTransformRest(transform,bone.output);
                if (!wrote && bone.native) {
                    SetTransformRest(transform,skeleton->sources[bone.source].current);
                    bone.applied=false;
                }
            }
            applied=applied && wrote;
        }
        OffhandResult offhandResult;
        offhandResult.weight=offhand.weight;
        if (offhand.native_weapon_space)
            offhandResult.before_ik_error=SkeletonGripShift(*skeleton->offhand,offhand);
        if (applied && offhand.weight>0.f) ApplySkeletonOffhand(*skeleton->offhand,offhand,offhandResult);
        OffhandResult rightGripResult;
        rightGripResult.weight=rightGrip.weight;
        if (applied && rightGrip.weight>0.f)
            ApplySkeletonOffhand(*skeleton->right_grip,rightGrip,rightGripResult);
        if (offhand.native_weapon_space)
            offhandResult.after_ik_error=SkeletonGripShift(*skeleton->offhand,offhand);
        ApplyModelPropOffsets(root,*skeleton);
        if (!attachments.nodes.empty()) {
            try { WriteAttachmentSample(record,attachments,applied,offhand,offhandResult,rightGrip,rightGripResult); }
            catch (...) { /* Diagnostics must not interrupt pose writes. */ }
        }
        if (diagnostics && applied && !skeleton->reported) {
            skeleton->reported=true;
            Log("BEM 1.6 animated pose applied resource="+skeleton->description->resource_id+
                " instance="+ObjectName(record.root.Get())+
                " instance_id="+std::to_string(record.root.instance_id)+
                " driven="+std::to_string(skeleton->driven.size()));
        } else if (!applied && !skeleton->reported_failure) {
            skeleton->reported_failure=true;
            Log("BEM 1.6 animated pose update incomplete resource="+skeleton->description->resource_id);
        }
        if (diagnostics && applied && !skeleton->initial_dumped) {
            skeleton->initial_dumped=true;
            DumpSkeletonRuntime(record,"initial");
        }
        if (diagnostics && applied && !skeleton->motion_reported) {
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
    if (!beforeAnimation && !g_stopping.load()) LivePrefab::MotionPhase(false);
    if (beforeAnimation && g_stopping.load()) {
        g_shutdown_skeleton_pending.store(false);
        if (g_shutdown_other_ready.load()) g_shutdown_ack.store(true);
        g_shutdown_cv.notify_all();
    }
}

void __fastcall SkeletonBeforeAnimation() {
    try { TickAnimatedSkeletons(true); } catch (...) { /* Keep the native PlayerLoop running. */ }
    try { PumpOwnerReload(); } catch (...) { /* Keep the native PlayerLoop running. */ }
    g_original_skeleton_early();
}
void __fastcall SkeletonBeforeSkinning() {
    try { TickAnimatedSkeletons(false); } catch (...) { /* Keep the native PlayerLoop running. */ }
    g_original_skeleton_skinning();
}

#if defined(__ANDROID__)
bool IsUnityLoopAddress(const void* pointer,size_t size,unsigned flags) {
    struct Search { uintptr_t address; size_t size; unsigned flags; };
    Search search{reinterpret_cast<uintptr_t>(pointer),size,flags};
    return pointer && dl_iterate_phdr([](dl_phdr_info* image,size_t,void* context) {
        const char* path=image->dlpi_name;
        if (!path) return 0;
        const char* basename=std::strrchr(path,'/');
        if (std::strcmp(basename?basename+1:path,"libunity.so")!=0) return 0;
        const auto& query=*static_cast<const Search*>(context);
        for (size_t i=0;i<image->dlpi_phnum;++i) {
            const auto& segment=image->dlpi_phdr[i];
            if (segment.p_type!=PT_LOAD || (segment.p_flags&query.flags)!=query.flags ||
                segment.p_vaddr>UINTPTR_MAX-image->dlpi_addr) continue;
            const uintptr_t start=image->dlpi_addr+segment.p_vaddr;
            if (query.address>=start && query.size<=segment.p_memsz &&
                query.address-start<=segment.p_memsz-query.size) return 1;
        }
        return 0;
    },&search)!=0;
}
#endif

void* NativeSkeletonLoopEntry(void* pointer,HMODULE player) {
#if defined(__ANDROID__)
    if (!player) return nullptr;
    if (IsUnityLoopAddress(pointer,1,PF_X)) return pointer;
    void* indirect=nullptr;
    if (!IsUnityLoopAddress(pointer,sizeof(indirect),PF_R) ||
        !AndroidReadMemory(reinterpret_cast<uintptr_t>(pointer),&indirect,sizeof(indirect))) return nullptr;
    return IsUnityLoopAddress(indirect,1,PF_X)?indirect:nullptr;
#else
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
#endif
}

bool ResolveSkeletonLoop(void*& early,void*& skinning) {
    constexpr char module[]="UnityEngine.CoreModule.dll";
    const auto player=GetModuleHandleW(L"UnityPlayer.dll");
#if defined(__ANDROID__)
    // The compatibility lookup acquires a reference even with RTLD_NOLOAD.
    const std::unique_ptr<void,decltype(&dlclose)> player_reference(player,&dlclose);
#endif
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

