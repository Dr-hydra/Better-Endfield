
// The old scene-cast branch's Humanoid/Bip001 crosswalk, in DirectVmd order.
// NPC avatars can have named transforms even when their Humanoid table is empty.
struct JointName { int human; const char* name; const char* alternative; };
constexpr JointName kNames[]{
    {0,"pelvis","hips"}, {7,"spine","spine0"}, {8,"spine1","spine2"},
    {9,"neck","neck1"}, {10,"head",""},
    {11,"lclavicle","leftshoulder"}, {13,"lupperarm","leftarm"},
    {15,"lforearm","leftforearm"}, {17,"lhand","lefthand"},
    {12,"rclavicle","rightshoulder"},{14,"rupperarm","rightarm"},
    {16,"rforearm","rightforearm"}, {18,"rhand","righthand"},
    {1,"lthigh","leftupleg"}, {3,"lcalf","leftleg"}, {5,"lfoot","leftfoot"}, {19,"ltoe0","ltoe"},
    {2,"rthigh","rightupleg"}, {4,"rcalf","rightleg"}, {6,"rfoot","rightfoot"}, {20,"rtoe0","rtoe"}
};
static_assert(std::size(kNames)==Pose::Count);
int Identify(std::string name) {
    if (auto separator=name.rfind(':');separator!=std::string::npos) name.erase(0,separator+1);
    name=LowerAscii(std::move(name));
    name.erase(std::remove_if(name.begin(),name.end(),[](char c){
        return c=='_' || c==' ' || c=='-' || c=='.';
    }),name.end());
    if (name.starts_with("mixamorig")) name.erase(0,9);
    if (name.starts_with("bip")) {
        const auto start=name.find_first_not_of("0123456789",3);
        if (start==std::string::npos) return -1;
        name.erase(0,start);
    }
    if (!name.empty()) for (int i=0;i<Pose::Count;++i)
        if (name==kNames[i].name || name==kNames[i].alternative) return i;
    return -1;
}

// Unity bindposes are column-major inverse bone poses in mesh space. Read the
// orthonormal part only. Animation at the moment of discovery is not a bind pose.
struct BindMatrix { float v[16]; };
bool BindRotation(const BindMatrix& matrix,Quaternion& out) {
    const float* m=matrix.v;
    const Vector3 x=Normalize({m[0],m[1],m[2]}),y=Normalize({m[4],m[5],m[6]}),z=Normalize({m[8],m[9],m[10]});
    const Vector3 cross{x.y*y.z-x.z*y.y,x.z*y.x-x.x*y.z,x.x*y.y-x.y*y.x};
    if (!(cross.x*z.x+cross.y*z.y+cross.z*z.z>0.95f)) return false;
    const float trace=x.x+y.y+z.z;
    Quaternion q;
    if (trace>0) q={y.z-z.y,z.x-x.z,x.y-y.x,1+trace};
    else if (x.x>=y.y && x.x>=z.z) q={1+x.x-y.y-z.z,x.y+y.x,x.z+z.x,y.z-z.y};
    else if (y.y>=z.z) q={x.y+y.x,1+y.y-x.x-z.z,y.z+z.y,z.x-x.z};
    else q={x.z+z.x,y.z+z.y,1+z.z-x.x-y.y,x.y-y.x};
    out=Conjugate(NormalizeRotation(q));
    return IsUnitQuaternion(out);
}

// The mesh may use Z-up even though the actor stands in a Y-up world. Only
// parent/child differences in a single palette are independent of this basis.
using Palette = std::unordered_map<void*,Quaternion>;
struct BoneSet {
    void* joints[Pose::Count]{};
    void Offer(int id,void* node) {
        if (id>=0 && node && !joints[id]) joints[id]=node;
    }
    bool Complete() const {
        // Six attachment points on a baked pedestrian cannot move its limbs.
        for (int index:{Pose::Hips,Pose::LeftArm,Pose::RightArm,Pose::LeftElbow,Pose::RightElbow,
                       Pose::LeftLeg,Pose::RightLeg,Pose::LeftKnee,Pose::RightKnee})
            if (!joints[index]) return false;
        return joints[Pose::Spine] || joints[Pose::Chest];
    }
    void Resolve(void* root,void* animator,void* skins,Palette& palette) {
        bool human=false;
        if (animator && CM::Value(CM::IsHuman,animator,human) && human) {
            for (int i=0;i<Pose::Count;++i) {
                int id=kNames[i].human;
                void* args[]{&id};
                void* node=api.humanBone.Call(animator,args);
                if (node!=root && Inside(node,root)) Offer(i,node);
            }
        }
        // Body and clothing can have different bind spaces. Pick the skin
        // that actually covers the most driven joints, keeping helper bones.
        int best=0;
        const int parts=Length(skins);
        for (int part=0;part<parts;++part) {
            void* skin=At(skins,part);
            if (!skin || !api.enabled.Flag(skin,true) || api.hidden.Flag(skin)) continue;
            void* nodes=api.skinBones.Call(skin);
            const int count=Length(nodes);
            if (!count) continue;
            std::vector<void*> bones;
            int score=0;
            for (int i=0;i<count;++i) {
                void* node=At(nodes,i);
                bones.push_back(node);
                if (!node || node==root) continue;
                const int id=Identify(ObjectName(node));
                if (id>=0 && Inside(node,root)) {
                    // Humanoid may name the wrapper Bip001, while the actual
                    // common parent of the spine and thighs is Bip001_Pelvis.
                    if (id==Pose::Hips && joints[id] && node!=joints[id] && Inside(node,joints[id]))
                        joints[id]=node;
                    Offer(id,node);
                }
                if (std::find(std::begin(joints),std::end(joints),node)!=std::end(joints)) ++score;
            }
            if (score<=best) continue;
            void* mesh=api.bodyMesh.Call(skin);
            void* bind=mesh?api.bindposes.Call(mesh):nullptr;
            if (!bind || Length(bind)!=count) continue;
            Palette candidate;
            for (int i=0;i<count;++i) {
                BindMatrix matrix{};
                Quaternion rotation;
                if (bones[i] && Unbox(At(bind,i),matrix) && BindRotation(matrix,rotation))
                    candidate.emplace(bones[i],rotation);
            }
            if (candidate.empty()) continue;
            palette=std::move(candidate);
            best=score;
        }
        // Individual skins often omit unweighted joints such as the pelvis
        // or the head. Complete the same skeleton from its transform tree.
        if (std::find(std::begin(joints),std::end(joints),nullptr)!=std::end(joints)) {
            auto* nodes=Children(joints[Pose::Hips]?joints[Pose::Hips]:root,api.transformType);
            const int total=Length(nodes);
            for (int i=0;i<total;++i) {
                void* node=At(nodes,i);
                if (node && node!=root) Offer(Identify(ObjectName(node)),node);
            }
        }
        if (!Complete()) return;
        // A nested prop, accessory or second skeleton must never complete an
        // unrelated body. Only accept descendants of the identified pelvis.
        for (int i=1;i<Pose::Count;++i)
            if (joints[i] && !Inside(joints[i],joints[Pose::Hips])) joints[i]=nullptr;
    }
};

Vector3 Cross(Vector3 a,Vector3 b) {
    return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
Quaternion Heading(Quaternion rotation) {
    auto forward=RotateVector(rotation,{0,0,1});
    if (forward.x*forward.x+forward.z*forward.z<1e-6f) {
        const auto right=RotateVector(rotation,{1,0,0});
        forward={-right.z,0,right.x};
    }
    return AxisAngle({0,1,0},std::atan2(forward.x,forward.z)*kRadToDeg);
}

// The columns are anatomical right, up and forward expressed in pelvis
// coordinates. Their inverse converts *from* pelvis space to a standing body.
bool StandingBasis(Vector3 across,Vector3 torso,Quaternion& result) {
    const Vector3 x=Normalize(across);
    const Vector3 z=Normalize(Cross(x,Normalize(torso)));
    const Vector3 y=Cross(z,x);
    return BindRotation({{x.x,x.y,x.z,0,y.x,y.y,y.z,0,z.x,z.y,z.z,0,0,0,0,1}},result);
}

struct Link {
    void* node{};
    int joint=-1;
    int parent=-1;
    PoseTransform local{};
    Quaternion neutral{};
    Quaternion posed{};
};

// Compile the actual parent chain once. A typical NPC has a Spine2 between
// Chest and Neck and extra shoulder joints which have no VMD track of their own.
struct Rig {
    std::vector<Link> chain;
    bool Bind(const BoneSet& bones,const Palette& palette,Pins& pins,Quaternion heading) {
        void* hips=bones.joints[Pose::Hips];
        chain.push_back({hips,Pose::Hips});
        if (!pins.Add(hips)) return false;
        std::unordered_map<void*,int> index{{hips,0}};
        std::vector<PoseTransform> rest(1);
        std::vector<void*> path;
        int slots[Pose::Count]{};
        for (int i=1;i<Pose::Count;++i) {
            void* node=bones.joints[i];
            if (!node) continue;
            path.clear();
            while (!index.contains(node)) {
                if (!node || std::find(path.begin(),path.end(),node)!=path.end()) return false;
                path.push_back(node);
                node=api.parent.Call(node);
            }
            int parent=index.at(node);
            for (auto it=path.rbegin();it!=path.rend();++it) {
                Link link{*it,-1,parent};
                if (!pins.Add(link.node) || !ReadPose(api.local,link.node,link.local)) return false;
                const auto a=palette.find(chain[parent].node),b=palette.find(link.node);
                if (a!=palette.end() && b!=palette.end())
                    link.local.rotation=NormalizeRotation(Multiply(Conjugate(a->second),b->second));
                const auto& base=rest[parent];
                const PoseTransform absolute{
                    Add(base.position,RotateVector(base.rotation,link.local.position)),
                    NormalizeRotation(Multiply(base.rotation,link.local.rotation))};
                parent=static_cast<int>(chain.size());
                index.emplace(link.node,parent);
                chain.push_back(link);
                rest.push_back(absolute);
            }
            slots[i]=parent;
            chain[parent].joint=i;
        }
        const auto point=[&](int joint){return rest[slots[joint]].position;};
        const Vector3 across=Subtract(point(Pose::RightLeg),point(Pose::LeftLeg));
        Quaternion pelvis,upper;
        bool calibrated=false;
        for (int joint:{Pose::Neck,Pose::Chest,Pose::Spine,Pose::Head}) {
            if (!slots[joint] || !StandingBasis(across,point(joint),pelvis)) continue;
            const auto shoulders=Subtract(point(Pose::RightArm),point(Pose::LeftArm));
            if (!StandingBasis(shoulders,point(joint),upper)) upper=pelvis;
            calibrated=true;
            break;
        }
        if (!calibrated) {
            // Some LODs collapse a landmark onto its parent. Keep a working
            // skeleton using its live upright pose, never the raw mesh axes.
            PoseTransform current;
            if (!ReadPose(api.world,hips,current)) return false;
            pelvis=upper=Multiply(Conjugate(heading),current.rotation);
        }
        for (size_t i=0;i<chain.size();++i) {
            auto& link=chain[i];
            const bool torso=link.joint>=Pose::Spine && link.joint<=Pose::Head;
            link.neutral=NormalizeRotation(Multiply(torso?upper:pelvis,rest[i].rotation));
        }
        return true;
    }
};

struct Rhythm {
    float side,bounce;
    Quaternion turn;
};
Rhythm FollowStep(const Pose& pose,double seconds) {
    // Partial/GPU rigs have no hand or leg controls. Their visible branches
    // share a single sway from the main dancer's step, torso and hip height.
    const auto forward=[&](int i) {
        const auto q=pose.joints[i];
        return q.valid?2*(q.x*q.w+q.y*q.z):0.0f;
    };
    const auto& torso=pose.joints[Pose::Spine];
    const float roll=torso.valid?2*(torso.w*torso.z+torso.x*torso.y):0;
    const float step=forward(Pose::LeftLeg)-forward(Pose::RightLeg);
    const float phase=static_cast<float>(std::fmod(seconds,1.0)*6.283185307179586);
    const float side=std::clamp(0.55f*step+0.6f*roll+0.28f*std::sin(phase),-1.0f,1.0f);
    const float bounce=std::clamp(pose.lift+0.035f*std::abs(step)+0.025f*(1-std::cos(phase*2)),-0.12f,0.23f);
    return {side,bounce,FromEuler(32*bounce,16*side,-9*side)};
}

// A branch may be reused by the game's pool between frames. Save only the
// current render's local pose; never put a pedestrian back at its entry point.
struct Saved {
    void* node{};
    PoseTransform local,written;
};
bool SamePose(const PoseTransform& a,const PoseTransform& b) {
    const auto& l=a.rotation;
    const auto& r=b.rotation;
    return std::abs(l.x*r.x+l.y*r.y+l.z*r.z+l.w*r.w)>0.999999f &&
        Magnitude(Subtract(a.position,b.position))<0.00001f;
}
struct Target {
    Pins pins;
    void* root{};
    void* parent{};
    void* animator{};
    void* visiblePart{};
    const BE_PoseLeaseApiV1* leases{};
    uint64_t lease{};
    Rig rig;
    std::vector<void*> branches;
    std::vector<Saved> saved;
    float height=1.65f;
    float hipHeight=0;
    float distance=0;
    bool full=false;
    bool expired=false;
    bool triedExpand=false;
    bool visible=true;
    int jointsFound=0;
    double checkAfter=0;
    ~Target() { if (lease && leases) leases->release(root,kOwner,lease); }

    bool AddBranch(void* node) {
        if (!node || node==root || !Inside(node,root)) return false;
        while (node) {
            void* next=api.parent.Call(node);
            if (next==root) {
                if (std::find(branches.begin(),branches.end(),node)==branches.end()) branches.push_back(node);
                return true;
            }
            if (node==next || !next) break;
            node=next;
        }
        return false;
    }
    void* BodyAnimator(void* skins) const {
        void* type=CM::runtime.animator_class.type_object;
        if (!type) return nullptr;
        void* fallback=nullptr;
        const int count=Length(skins);
        for (int i=0;i<count;++i) {
            void* skin=At(skins,i);
            if (!skin || !api.enabled.Flag(skin,true) || api.hidden.Flag(skin)) continue;
            void* owner=ParentComponent(TransformOf(skin),type);
            if (!owner || !Inside(TransformOf(owner),root)) continue;
            if (LowerAscii(ObjectName(skin)).find("body")!=std::string::npos) return owner;
            if (!fallback) fallback=owner;
        }
        if (fallback) return fallback;
        void* args[]{type};
        return api.getComponent.Call(root,args);
    }
    bool Bind(void* candidate,void* controller,const BE_PoseLeaseApiV1* registry,void* attempted=nullptr) {
        PoseTransform origin;
        if (!CM::AliveObject(candidate) || !ReadPose(api.world,candidate,origin)) return false;
        root=candidate;
        parent=api.parent.Call(root);
        if (!pins.Add(root) || (parent && !pins.Add(parent))) return false;
        void* renderers=Children(root,api.rendererType);
        const int rendererCount=Length(renderers);
        bool geometry=false;
        for (int i=0;i<rendererCount;++i) {
            void* renderer=At(renderers,i);
            if (!renderer || !api.enabled.Flag(renderer,true) || api.hidden.Flag(renderer)) continue;
            geometry=true;
            if (api.visible.Flag(renderer,true)) { visiblePart=renderer;break; }
        }
        if (!geometry || !visiblePart || !pins.Add(visiblePart)) return false;
        void* skins=Children(root,api.skinType);
        animator=controller?controller:BodyAnimator(skins);
        if (animator && (!CM::AliveObject(animator) || !Inside(TransformOf(animator),root) || !pins.Add(animator)))
            return false;
        leases=registry;
        lease=leases?leases->acquire(root,kOwner):0;
        if (!lease) return false;
        BoneSet bones;
        Palette palette;
        bones.Resolve(root,animator,skins,palette);
        triedExpand=animator && animator==attempted;
        // The crowd option may have been turned on after this NPC spawned.
        // Only expand an optimized, skinned avatar owned by this target. A GPU
        // impostor without an Animator/Avatar must keep its normal sway.
        if (!bones.Complete() && animator && !triedExpand && Length(skins) &&
            api.expandHierarchy.resolved.method_info &&
            !api.hasHierarchy.Flag(animator,true) && CM::AliveObject(api.animatorAvatar.Call(animator))) {
            void* go=GameObject(animator);
            if (go) {
                triedExpand=true;
                void* args[]{go};
                bool ok=false;
                api.expandHierarchy.Call(nullptr,args,&ok);
                if (ok && api.hasHierarchy.Flag(animator)) {
                    ++SkeletonMode::reopened;
                    skins=Children(root,api.skinType);
                    bones={};
                    palette.clear();
                    bones.Resolve(root,animator,skins,palette);
                }
            }
        }
        for (void* joint:bones.joints) if (joint) ++jointsFound;
        full=bones.Complete();
        if (full) {
            if (!rig.Bind(bones,palette,pins,Heading(origin.rotation))) return false;
            PoseTransform hips,head;
            if (!ReadPose(api.world,bones.joints[Pose::Hips],hips)) return false;
            hipHeight=hips.position.y-origin.position.y;
            if (ReadPose(api.world,bones.joints[Pose::Head],head) && head.position.y>origin.position.y+0.1f)
                height=head.position.y-origin.position.y;
        } else {
            // Only an independent visual root can move as a unit. When the
            // anchor *is* ObjectMono, collect its visual children instead.
            if (!api.entityType || !api.getComponent.resolved.method_info) return false;
            void* args[]{api.entityType};
            bool checked=false;
            const bool entity=api.getComponent.Call(root,args,&checked)!=nullptr;
            if (!checked) return false;
            if (!entity) branches.push_back(root);
            else {
                for (int i=0;i<rendererCount;++i) AddBranch(TransformOf(At(renderers,i)));
                const int count=Length(skins);
                for (int i=0;i<count;++i) {
                    void* skin=At(skins,i);
                    if (skin) AddBranch(api.rootBone.Call(skin));
                }
                if (branches.empty()) return false;
                for (void* node:branches) if (!pins.Add(node)) return false;
            }
        }
        saved.reserve(full?rig.chain.size():branches.size());
        return true;
    }

    bool Valid() const {
        return CM::AliveObject(root) && api.parent.Call(root)==parent && leases &&
            leases->owns(root,kOwner,lease) && api.active.Flag(GameObject(root)) &&
            (!animator || (CM::AliveObject(animator) && Inside(TransformOf(animator),root))) &&
            CM::AliveObject(visiblePart) && api.enabled.Flag(visiblePart,true) && !api.hidden.Flag(visiblePart);
    }
    bool Put(void* node,PoseTransform desired,bool local=false) {
        Saved entry{};
        entry.node=node;
        if (!ReadPose(api.local,node,entry.local)) return false;
        if (!WritePose(local?api.setLocal:api.setWorld,node,desired)) return false;
        // If the pipeline has no render-end callback, a game update can occur
        // before restoration. Only undo transforms still carrying our write.
        if (!SkeletonMode::originalRender && !ReadPose(api.local,node,entry.written)) {
            WritePose(api.setLocal,node,entry.local);
            return false;
        }
        saved.push_back(entry);
        return true;
    }
    void Restore(bool ifUnchanged=false) {
        if (saved.empty()) return;
        if (CM::AliveObject(root) && api.parent.Call(root)==parent && leases->owns(root,kOwner,lease)) {
            for (auto it=saved.rbegin();it!=saved.rend();++it) {
                if (!CM::AliveObject(it->node)) { expired=true;continue; }
                PoseTransform current;
                if (ifUnchanged && (!ReadPose(api.local,it->node,current)||!SamePose(current,it->written))) continue;
                if (!WritePose(api.setLocal,it->node,it->local)) expired=true;
            }
        } else expired=true;
        saved.clear();
    }
    bool Draw(const Pose& pose,const Rhythm& step,Vector3 center,float radius) {
        if (!Valid()) return false;
        PoseTransform origin;
        if (!ReadPose(api.world,root,origin)) return false;
        distance=Magnitude(Subtract(origin.position,center));
        if (radius>0 && distance>radius) return false;
        visible=api.visible.Flag(visiblePart,true);
        if (!visible) return true;
        if (full) {
            const auto heading=Heading(origin.rotation);
            const auto pelvis=Add(origin.position,{0,hipHeight+height*pose.lift,0});
            for (auto& link:rig.chain) {
                if (!CM::AliveObject(link.node)) return false;
                const auto* change=link.joint<0?nullptr:&pose.joints[link.joint];
                if (change && change->valid) {
                    const Quaternion delta{change->x,change->y,change->z,change->w};
                    link.posed=NormalizeRotation(Multiply(delta,link.neutral));
                } else if (link.parent>=0) {
                    link.posed=Multiply(rig.chain[link.parent].posed,link.local.rotation);
                } else link.posed=link.neutral;
                if (link.parent<0) {
                    if (!Put(link.node,{pelvis,Multiply(heading,link.posed)})) return false;
                } else {
                    const auto& parentLink=rig.chain[link.parent];
                    if (api.parent.Call(link.node)!=parentLink.node) return false;
                    const auto local=Multiply(Conjugate(parentLink.posed),link.posed);
                    if (!Put(link.node,{link.local.position,local},true)) return false;
                }
            }
        } else {
            const auto offset=RotateVector(origin.rotation,{0.045f*height*step.side,height*step.bounce,0});
            const auto turn=Multiply(Multiply(origin.rotation,step.turn),Conjugate(origin.rotation));
            for (auto* node:branches) {
                PoseTransform part=origin;
                if (node!=root && (!CM::AliveObject(node) || api.parent.Call(node)!=root ||
                        !ReadPose(api.world,node,part))) return false;
                part.position=Add(Add(origin.position,offset),RotateVector(turn,Subtract(part.position,origin.position)));
                part.rotation=NormalizeRotation(Multiply(turn,part.rotation));
                if (!Put(node,part)) return false;
            }
        }
        return true;
    }
};
