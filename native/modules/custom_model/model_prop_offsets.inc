void BindPropAnchors(void* asset,AnimatedSkeleton& runtime,
    const std::unordered_map<std::string,void*>& transforms) {
    runtime.prop_writes.resize(runtime.prop_offsets->size());
    for (size_t i=0;i<runtime.prop_offsets->size();++i) {
        const auto& path=(*runtime.prop_offsets)[i].anchor_path;
        const auto anchor=transforms.find(path);
        if (anchor==transforms.end() || !runtime.prop_writes[i].anchor.Set(anchor->second))
            Log("BEM 1.6 prop offset anchor unavailable resource="+runtime.prop_resource_id+
                " instance="+ObjectName(asset)+" anchor="+path);
    }
}

void BindModelPropOffsets(void* asset,std::shared_ptr<AnimatedSkeleton>& runtime,
    const std::string& resourceId,const BemPropOffsets& offsets,
    const std::unordered_map<std::string,void*>& transforms) {
    if (!runtime) runtime=std::make_shared<AnimatedSkeleton>();
    runtime->prop_resource_id=resourceId;
    runtime->prop_offsets=std::make_shared<BemPropOffsets>(offsets);
    BindPropAnchors(asset,*runtime,transforms);
}

std::string PropOffsetObjectName(void* target) {
    auto name=ObjectName(target);
    if (name.ends_with("(Clone)")) {
        name.resize(name.size()-7);
        while (!name.empty() && name.back()==' ') name.pop_back();
    }
    return name;
}

void* FindPropOffsetTarget(void* anchor,std::string_view propName,bool activeOnly) {
    int32_t count=0;
    if (!anchor || !InvokeValue(Contract("transform.child_count"),anchor,nullptr,count) ||
        count<0 || count>8192) return nullptr;
    void* match=nullptr;
    for (int32_t i=0;i<count;++i) {
        void* args[]{&i};
        void* child=Invoke(Contract("transform.get_child"),anchor,args);
        if (!child) continue;
        if (!propName.empty() && PropOffsetObjectName(child)!=propName) continue;
        if (activeOnly) {
            void* object=Invoke(Contract("component.get_game_object"),child,nullptr);
            bool active=false;
            if (!object || !InvokeValue(Contract("audit.active_hierarchy"),object,nullptr,active) || !active)
                continue;
        }
        if (match) return nullptr;
        match=child;
    }
    return match;
}

bool SetPropPosition(void* transform,const AnimatedSkeleton::Pose& pose) {
    Float3 position{pose[0],pose[1],pose[2]};
    void* args[]{&position};
    return InvokeVoid(Contract("transform.set_local_position"),transform,args);
}

bool SetPropRotation(void* transform,const AnimatedSkeleton::Pose& pose) {
    Float4 rotation{pose[3],pose[4],pose[5],pose[6]};
    void* args[]{&rotation};
    return InvokeVoid(Contract("transform.set_local_rotation"),transform,args);
}

void RestorePropOffset(AnimatedSkeleton::PropWrite& write) {
    if (!write.applied_position && !write.applied_rotation) return;
    void* target=write.target.Get();
    AnimatedSkeleton::Pose live{};
    // Local coordinates cease to refer to the original space on detachment.
    if (IsNativeObjectAlive(target) &&
        write.anchor.Is(Invoke(Contract("transform.get_parent"),target,nullptr)) &&
        ReadSkeletonPose(target,live)) {
        if (write.applied_position && std::equal(live.begin(),live.begin()+3,write.output.begin(),
            [](float a,float b){return std::abs(a-b)<=0.00001f;}))
            SetPropPosition(target,write.input);
        if (write.applied_rotation && PoseRotationDot(live,write.output)>=0.999999f)
            SetPropRotation(target,write.input);
    }
    write.applied_position=false;
    write.applied_rotation=false;
    write.target.Set(nullptr);
}

void BindClonedPropOffsets(void* asset,AnimatedSkeleton& clone,const AnimatedSkeleton& source,
    const std::unordered_map<std::string,void*>& transforms) {
    if (!source.prop_offsets) return;
    clone.prop_resource_id=source.prop_resource_id;
    clone.prop_offsets=source.prop_offsets;
    BindPropAnchors(asset,clone,transforms);
    for (size_t i=0;i<clone.prop_writes.size();++i) {
        const auto& prior=source.prop_writes[i];
        if (!prior.applied_position && !prior.applied_rotation) continue;
        void* original=prior.target.Get();
        if (!IsNativeObjectAlive(original)) continue;
        auto& copied=clone.prop_writes[i];
        const auto name=PropOffsetObjectName(original);
        if (name.empty()) continue;
        void* target=FindPropOffsetTarget(copied.anchor.Get(),name,false);
        if (!target || !copied.target.Set(target)) continue;
        copied.input=prior.input;
        copied.output=prior.output;
        copied.applied_position=prior.applied_position;
        copied.applied_rotation=prior.applied_rotation;
        RestorePropOffset(copied);
    }
}

void ApplyModelPropOffsets(void* asset,AnimatedSkeleton& runtime) {
    if (!runtime.prop_offsets) return;
    for (size_t i=0;i<runtime.prop_offsets->size();++i) {
        const auto& offset=(*runtime.prop_offsets)[i];
        auto& write=runtime.prop_writes[i];
        RestorePropOffset(write);
        void* target=FindPropOffsetTarget(write.anchor.Get(),offset.prop_name,true);
        if (!target || !ReadSkeletonPose(target,write.input)) continue;
        write.output=write.input;
        for (size_t j=0;j<3;++j) write.output[j]+=offset.translation[j];
        if (!std::all_of(write.output.begin(),write.output.begin()+3,
            [](float value){return std::isfinite(value);})) continue;
        const bool rotate=offset.rotation[0]!=0.f || offset.rotation[1]!=0.f || offset.rotation[2]!=0.f;
        if (rotate) {
            const SkeletonQuaternion input{write.input[3],write.input[4],write.input[5],write.input[6]};
            auto output=MultiplySkeletonRotation(offset.rotation,input);
            if (!NormalizeSkeletonRotation(output)) continue;
            std::copy(output.begin(),output.end(),write.output.begin()+3);
        }
        if (!write.target.Set(target)) continue;
        write.applied_position=write.input[0]!=write.output[0] || write.input[1]!=write.output[1] ||
            write.input[2]!=write.output[2];
        if (write.applied_position) write.applied_position=SetPropPosition(target,write.output);
        write.applied_rotation=rotate && SetPropRotation(target,write.output);
        if (!write.applied_position && !write.applied_rotation) {
            write.target.Set(nullptr);
            continue;
        }
        if (!write.reported) {
            write.reported=true;
            Log("BEM 1.6 prop offset applied resource="+runtime.prop_resource_id+
                " instance="+ObjectName(asset)+" anchor="+offset.anchor_path+" prop="+ObjectName(target));
        }
    }
}
