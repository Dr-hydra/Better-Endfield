void BindSkeletonOffhand(AnimatedSkeleton& skeleton,
    const std::unordered_map<std::string,void*>& targets,
    const std::unordered_map<std::string,void*>& sources) {
    constexpr std::array<std::string_view,6> names{
        "Bip001_L_UpperArm","Bip001_L_Forearm","Bip001_L_Hand",
        "Bip001_R_UpperArm","Bip001_R_Forearm","Bip001_R_Hand"
    };
    std::array<const BemSkeletonNode*,names.size()> nodes{};
    for (const auto& node:skeleton.description->nodes) {
        if (node.path!=node.source_path) continue;
        const auto found=std::find(names.begin(),names.end(),SkeletonNodeName(node.path));
        if (found==names.end()) continue;
        auto& selected=nodes[static_cast<size_t>(found-names.begin())];
        if (selected) return;
        selected=&node;
    }
    if (!nodes[0] || !nodes[1] || !nodes[2] || !nodes[5] ||
        nodes[1]->parent!=nodes[0]->path || nodes[2]->parent!=nodes[1]->path ||
        !Contract("skeleton.get_world_rotation")->resolved) return;

    if (std::none_of(skeleton.driven.begin(),skeleton.driven.end(),[](const auto& bone){return bone.native;}))
        return;
    const auto ik=sources.find("Root/IK_Root/IK_Hand_L_001");
    if (ik==sources.end() || !ik->second) return;
    const auto anchor=sources.find(nodes[5]->path+"/wep_R");
    const auto hand=targets.find(nodes[5]->path);
    if (hand==targets.end()) return;
    void* weaponAnchor=anchor!=sources.end() && anchor->second?anchor->second:hand->second;
    const auto bindArm=[&](AnimatedSkeleton::Offhand& arm,size_t first) {
        for (size_t i=0;i<arm.bones.size();++i) {
            const auto& node=*nodes[first+i];
            const auto target=targets.find(node.path);
            if (target==targets.end() || !arm.bones[i].Set(target->second)) return false;
            const auto driven=std::find_if(skeleton.driven.begin(),skeleton.driven.end(),
                [&](const auto& bone){return bone.path==node.path;});
            if (driven!=skeleton.driven.end())
                arm.driven_indices[i]=static_cast<size_t>(driven-skeleton.driven.begin());
            if (i) {
                const auto& rest=node.target_rest;
                const float length=SkeletonIkVector{rest[0],rest[1],rest[2]}.Length()*nodes[first]->target_rest[7];
                if (i==1) arm.upper_rest_length=length;
                else arm.lower_rest_length=length*nodes[first+1]->target_rest[7];
            }
        }
        return arm.upper_rest_length>1e-5f && arm.lower_rest_length>1e-5f;
    };
    auto& offhand=skeleton.offhand.emplace();
    if (!offhand.weapon_anchor.Set(weaponAnchor) || !offhand.ik_target.Set(ik->second) || !bindArm(offhand,0)) {
        skeleton.offhand.reset();
        return;
    }
    if (skeleton.description->resource_id!="chr_0017_yvonne_postmodel" || !nodes[3] || !nodes[4] ||
        nodes[4]->parent!=nodes[3]->path || nodes[5]->parent!=nodes[4]->path) return;
    const auto leftAnchor=sources.find(nodes[2]->path+"/wep_L");
    if (leftAnchor==sources.end() || anchor==sources.end() || !leftAnchor->second || !anchor->second) return;
    auto& right=skeleton.right_grip.emplace();
    if (!bindArm(right,3) || !offhand.own_weapon_anchor.Set(leftAnchor->second) ||
        !right.own_weapon_anchor.Set(anchor->second)) skeleton.right_grip.reset();
}

void* ActiveSkeletonWeapon(void* anchor) {
    int32_t count=0;
    if (!anchor || !InvokeValue(Contract("transform.child_count"),anchor,nullptr,count) || count<0 || count>8192)
        return nullptr;
    for (int32_t i=0;i<count;++i) {
        void* args[]{&i};
        void* child=Invoke(Contract("transform.get_child"),anchor,args,false);
        const auto name=ObjectName(child);
        auto base=std::string_view(name);
        if (base.ends_with("(Clone)")) base.remove_suffix(7);
        if ((!base.starts_with("wpn_") && !base.starts_with("p_wpn_")) || base.ends_with("_slot"))
            continue;
        void* object=Invoke(Contract("component.get_game_object"),child,nullptr,false);
        bool active=false;
        if (object && InvokeValue(Contract("audit.active_hierarchy"),object,nullptr,active) && active)
            return child;
    }
    return nullptr;
}

bool ReadSkeletonRotation(void* transform,const char* key,SkeletonQuaternion& rotation) {
    Float4 raw{};
    if (!transform || !InvokeValue(Contract(key),transform,nullptr,raw)) return false;
    rotation={raw.x,raw.y,raw.z,raw.w};
    return NormalizeSkeletonRotation(rotation);
}

bool WriteSkeletonRotation(void* transform,const SkeletonQuaternion& rotation) {
    Float4 raw{rotation[0],rotation[1],rotation[2],rotation[3]};
    void* args[]{&raw};
    return InvokeVoid(Contract("transform.set_local_rotation"),transform,args);
}

SkeletonIkVector SkeletonMatrixPosition(const Matrix4x4Raw& matrix) {
    return {matrix.m[12],matrix.m[13],matrix.m[14]};
}

SkeletonIkVector SkeletonTransformPoint(const Matrix4x4Raw& matrix,SkeletonIkVector point) {
    return {
        matrix.m[0]*point.x+matrix.m[4]*point.y+matrix.m[8]*point.z+matrix.m[12],
        matrix.m[1]*point.x+matrix.m[5]*point.y+matrix.m[9]*point.z+matrix.m[13],
        matrix.m[2]*point.x+matrix.m[6]*point.y+matrix.m[10]*point.z+matrix.m[14]
    };
}

struct OffhandFrame {
    void* anchor=nullptr;
    void* weapon=nullptr;
    std::array<void*,3> bones{};
    std::array<SkeletonQuaternion,3> native_rotations{};
    SkeletonIkVector grip_position;
    SkeletonQuaternion grip_rotation{};
    SkeletonIkVector native_elbow_offset;
    bool independent=false;
    std::optional<SkeletonIkVector> native_weapon_space;
    std::optional<float> native_ik_distance;
    float weight=0.f;
};

struct OffhandResult {
    float weight=0.f;
    bool clamped=false;
    bool applied=false;
    std::optional<float> before_ik_error, after_ik_error;
};

OffhandFrame CaptureSkeletonOffhand(const AnimatedSkeleton::Offhand& offhand,bool diagnostics) {
    OffhandFrame frame;
    frame.anchor=offhand.weapon_anchor.Get();
    if (!frame.anchor) return {};
    frame.weapon=ActiveSkeletonWeapon(frame.anchor);
    if (!frame.weapon) return {};
    void* hand=offhand.bones.back().Get();
    void* target=offhand.ik_target.Get();
    Matrix4x4Raw handWorld{},targetWorld{};
    if (!hand || !target ||
        !InvokeValue(Contract("transform.local_to_world"),hand,nullptr,handWorld) ||
        !InvokeValue(Contract("transform.local_to_world"),target,nullptr,targetWorld)) return {};
    const auto nativePosition=SkeletonMatrixPosition(handWorld);
    Matrix4x4Raw weaponInverse{};
    if (diagnostics && InvokeValue(Contract("transform.world_to_local"),frame.weapon,nullptr,weaponInverse))
        frame.native_weapon_space=SkeletonTransformPoint(weaponInverse,nativePosition);
    const float distance=(nativePosition-SkeletonMatrixPosition(targetWorld)).Length();
    if (diagnostics && std::isfinite(distance)) frame.native_ik_distance=distance;
    if (!(distance<0.035f)) return frame;
    frame.weight=std::min(1.f,(0.035f-distance)/0.020f);

    Matrix4x4Raw anchorInverse{};
    SkeletonQuaternion anchorRotation{},handRotation{};
    if (!InvokeValue(Contract("transform.world_to_local"),frame.anchor,nullptr,anchorInverse) ||
        !ReadSkeletonRotation(frame.anchor,"skeleton.get_world_rotation",anchorRotation) ||
        !ReadSkeletonRotation(hand,"skeleton.get_world_rotation",handRotation)) return {};
    frame.grip_position=SkeletonTransformPoint(anchorInverse,nativePosition);
    frame.grip_rotation=MultiplySkeletonRotation(InverseSkeletonRotation(anchorRotation),handRotation);
    for (size_t i=0;i<frame.bones.size();++i) {
        frame.bones[i]=offhand.bones[i].Get();
        if (!ReadSkeletonRotation(frame.bones[i],"skeleton.get_local_rotation",frame.native_rotations[i]))
            return {};
    }
    return frame;
}

OffhandFrame CaptureIndependentGrip(const AnimatedSkeleton::Offhand& arm,void* weapon) {
    OffhandFrame frame;
    std::array<SkeletonIkVector,3> points;
    for (size_t i=0;i<frame.bones.size();++i) {
        frame.bones[i]=arm.bones[i].Get();
        Matrix4x4Raw world{};
        if (!ReadSkeletonRotation(frame.bones[i],"skeleton.get_local_rotation",frame.native_rotations[i]) ||
            !InvokeValue(Contract("transform.local_to_world"),frame.bones[i],nullptr,world)) return {};
        points[i]=SkeletonMatrixPosition(world);
    }
    if (!ReadSkeletonRotation(frame.bones.back(),"skeleton.get_world_rotation",frame.grip_rotation)) return {};
    frame.grip_position=points[2]-points[0];
    frame.native_elbow_offset=points[1]-points[0];
    frame.weapon=weapon;
    frame.independent=true;
    frame.weight=1.f;
    return frame;
}

std::optional<float> SkeletonGripShift(const AnimatedSkeleton::Offhand& offhand,const OffhandFrame& frame) {
    void* hand=offhand.bones.back().Get();
    Matrix4x4Raw handWorld{},weaponInverse{};
    if (!hand || !InvokeValue(Contract("transform.local_to_world"),hand,nullptr,handWorld) ||
        !InvokeValue(Contract("transform.world_to_local"),frame.weapon,nullptr,weaponInverse)) return {};
    const float distance=(SkeletonTransformPoint(weaponInverse,SkeletonMatrixPosition(handWorld))-
        *frame.native_weapon_space).Length();
    return std::isfinite(distance)?std::optional<float>{distance}:std::nullopt;
}

void ApplySkeletonOffhand(AnimatedSkeleton::Offhand& offhand,const OffhandFrame& frame,OffhandResult& result) {
    void* parent=Invoke(Contract("transform.get_parent"),frame.bones.front(),nullptr);
    Matrix4x4Raw anchorWorld{},parentInverse{};
    SkeletonQuaternion anchorRotation{},parentRotation{};
    if (!parent || !ReadSkeletonRotation(parent,"skeleton.get_world_rotation",parentRotation) ||
        !InvokeValue(Contract("transform.world_to_local"),parent,nullptr,parentInverse)) return;
    if (!frame.independent &&
        (!ReadSkeletonRotation(frame.anchor,"skeleton.get_world_rotation",anchorRotation) ||
         !InvokeValue(Contract("transform.local_to_world"),frame.anchor,nullptr,anchorWorld))) return;

    // Solve in the shoulder parent's space so actor placement and scaling do not
    // change the reach limit. Inside the arm, rotation preserves length for uniform scales.
    std::array<AnimatedSkeleton::Pose,3> pose{};
    std::array<SkeletonQuaternion,3> rotation{};
    for (size_t i=0;i<pose.size();++i) {
        if (!ReadSkeletonPose(frame.bones[i],pose[i])) return;
        std::copy_n(pose[i].begin()+3,4,rotation[i].begin());
        if (!NormalizeSkeletonRotation(rotation[i])) return;
        if (i<2 && (!(pose[i][7]>0.f) || std::abs(pose[i][7]-pose[i][8])>1e-5f ||
            std::abs(pose[i][7]-pose[i][9])>1e-5f)) return;
    }
    const SkeletonIkVector shoulder{pose[0][0],pose[0][1],pose[0][2]};
    const SkeletonIkVector upperOffset=SkeletonIkVector{pose[1][0],pose[1][1],pose[1][2]}*pose[0][7];
    const SkeletonIkVector lowerOffset=SkeletonIkVector{pose[2][0],pose[2][1],pose[2][2]}*(pose[0][7]*pose[1][7]);
    const auto elbow=shoulder+RotateSkeletonVector(rotation[0],upperOffset);
    const auto forearmRotation=MultiplySkeletonRotation(rotation[0],rotation[1]);
    const auto wrist=elbow+RotateSkeletonVector(forearmRotation,lowerOffset);
    auto poleElbow=elbow;
    auto poleWrist=wrist;
    SkeletonIkVector goal;
    auto desiredRotation=frame.grip_rotation;
    if (frame.independent) {
        // Each pistol follows its own native arm. Keep the original elbow plane
        // and wrist aim while allowing for the replacement model's shoulder position.
        const auto toParentVector=[&](SkeletonIkVector offset) {
            return SkeletonTransformPoint(parentInverse,offset)-SkeletonMatrixPosition(parentInverse);
        };
        goal=shoulder+toParentVector(frame.grip_position);
        poleElbow=shoulder+toParentVector(frame.native_elbow_offset);
        poleWrist=goal;
    } else {
        goal=SkeletonTransformPoint(parentInverse,SkeletonTransformPoint(anchorWorld,frame.grip_position));
        desiredRotation=MultiplySkeletonRotation(anchorRotation,frame.grip_rotation);
    }
    const auto wristRotation=MultiplySkeletonRotation(forearmRotation,rotation[2]);
    const auto gripRotation=MultiplySkeletonRotation(InverseSkeletonRotation(parentRotation),desiredRotation);
    const auto goalRotation=BlendSkeletonRotation(wristRotation,gripRotation,frame.weight);

    SkeletonTwoBoneSolution solution;
    // A changed segment has its mod rest length after mapping. A pruned
    // segment can still carry a native animation offset, so solve for its live length.
    const float upperLength=offhand.driven_indices[1]!=SIZE_MAX && offhand.driven_indices[0]!=SIZE_MAX
        ? offhand.upper_rest_length : upperOffset.Length();
    const float lowerLength=offhand.driven_indices[2]!=SIZE_MAX && offhand.driven_indices[1]!=SIZE_MAX &&
        offhand.driven_indices[0]!=SIZE_MAX ? offhand.lower_rest_length : lowerOffset.Length();
    if (!SolveSkeletonTwoBone(shoulder,poleElbow,poleWrist,goal,frame.weight,upperLength,lowerLength,solution)) return;
    result.clamped=solution.clamped;

    std::array<SkeletonQuaternion,3> output{};
    if (!SolveSkeletonTwoBoneRotations(solution,elbow-shoulder,lowerOffset,rotation,goalRotation,output))
        return;

    for (size_t i=0;i<output.size();++i) {
        if (!WriteSkeletonRotation(frame.bones[i],output[i])) {
            for (size_t j=0;j<i;++j) {
                if (WriteSkeletonRotation(frame.bones[j],rotation[j])) offhand.writes[j].applied=false;
            }
            return;
        }
        offhand.writes[i]={frame.native_rotations[i],output[i],true};
    }
    result.applied=true;
}

void RestoreSkeletonOffhand(AnimatedSkeleton::Offhand& offhand) {
    for (size_t i=0;i<offhand.bones.size();++i) {
        auto& write=offhand.writes[i];
        if (!write.applied) continue;
        write.applied=false;
        void* transform=offhand.bones[i].Get();
        SkeletonQuaternion live{};
        if (!ReadSkeletonRotation(transform,"skeleton.get_local_rotation",live)) continue;
        float dot=0.f;
        for (size_t j=0;j<live.size();++j) dot+=live[j]*write.output[j];
        if (std::abs(dot)<0.999999f) continue;
        WriteSkeletonRotation(transform,write.prior);
    }
}
