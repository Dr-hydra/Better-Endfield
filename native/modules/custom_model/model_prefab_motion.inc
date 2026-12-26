// Included inside LivePrefab. Read exactly the state provided by the game's
// Animator. Never replace its controller, restart a clip or change root motion.
BE_ResolvedClassV1 animator_class{};
using MotionSample=Prefab::Events::MotionSample;
void* OwnerAnimator(void* root);
void* FindAnimator(void* root,void* explicitTransform=nullptr) {
    if (!root || !g_host) return nullptr;
    if (!explicitTransform) if (auto* animator=OwnerAnimator(root)) return animator;
    if (!animator_class.type_object && g_host->resolve_class)
        g_host->resolve_class(g_host->context,"UnityEngine.AnimationModule.dll","UnityEngine","Animator",&animator_class);
    if (!animator_class.type_object) return nullptr;
    auto* transform=explicitTransform?explicitTransform:Invoke(Contract("game_object.get_transform"),root,nullptr,false);
    if (!transform) return nullptr;
    bool inactive=false;
    void* args[]{animator_class.type_object,&inactive};
    auto* animator=Invoke(Contract("component.get_component"),transform,args,false);
    if (animator && IsNativeObjectAlive(animator)) return animator;
    if (explicitTransform) return nullptr;
    // A mount, an NPC or a weapon may bring another Animator. Do not
    // silently choose a child by enumeration order if ownership is unclear.
    auto* found=Invoke(Contract("game_object.renderers"),root,args,false);
    void* only=nullptr;
    for (int i=0,n=ArrayLength(found);i<n;++i) {
        void* item=ArrayValue(found,i);
        if (!item || !IsNativeObjectAlive(item)) continue;
        if (only && item!=only) return nullptr;
        only=item;
    }
    return only;
}
std::optional<MotionSample> ReadMotion(void* animator,int32_t layer=0) {
    if (!animator || !g_host || !g_host->object_unbox || layer<0) return {};
    int32_t count=0;
    if (Unbox(Invoke(Contract("prefab.animator_layers"),animator,nullptr,false),count) && layer>=count) return {};
    void* args[]{&layer};
    auto* boxed=Invoke(Contract("prefab.animator_state"),animator,args,false);
    auto* state=boxed?g_host->object_unbox(g_host->context,boxed):nullptr;
    // The game also exposes these value-type getters in the Actions module.
    // Use the unboxed receiver. No assumptions about its internal layout.
    MotionSample result;
    if (!state || !Unbox(Invoke(Contract("prefab.state_id"),state,nullptr,false),result.id) ||
        !Unbox(Invoke(Contract("prefab.state_time"),state,nullptr,false),result.normalized) ||
        !std::isfinite(result.normalized)) return {};
    uint8_t looping=0;
    if (Unbox(Invoke(Contract("prefab.state_loop"),state,nullptr,false),looping))
        result.loop=looping!=0;
    return result;
}

// Additive channels have a lifetime of one rendered pose. They are restored
// before the next native animation update, in reverse layer order, so a static
// channel cannot drift and later game writes always take precedence.
struct MotionChannel {
    Field original{},output{};
    bool owned{};
    static bool Same(const Field& a,const Field& b,size_t kind) {
        if (a==b) return true;
        if (kind!=1) return false;
        // A Transform may renormalize or negate a quaternion written to it.
        const float sign=(a[0]*b[0]+a[1]*b[1]+a[2]*b[2]+a[3]*b[3])<0?-1.f:1.f;
        for (size_t i=0;i<4;++i) if (!(std::abs(a[i]-sign*b[i])<=0.000002f)) return false;
        return true;
    }
    static std::optional<Field> Compose(const Field& base,const Field& delta,size_t kind) {
        Field result{};
        if (kind==1) {
            const auto [x,y,z,w]=base;
            const auto [dx,dy,dz,dw]=delta;
            result={w*dx+x*dw+y*dz-z*dy,w*dy+y*dw+z*dx-x*dz,
                    w*dz+z*dw+x*dy-y*dx,w*dw-x*dx-y*dy-z*dz};
            float length=std::hypot(std::hypot(result[0],result[1]),std::hypot(result[2],result[3]));
            if (!(length>0) || !std::isfinite(length)) return {};
            for (auto& v:result) v/=length;
        } else for (size_t i=0;i<3;++i) {
            result[i]=kind==0?base[i]+delta[i]:base[i]*delta[i];
            if (!std::isfinite(result[i])) return {};
        }
        return result;
    }
};
struct MotionTarget {
    WeakObject transform;
    MotionChannel channels[3];
    static Change Access(size_t kind) {
        static constexpr const char* get[]={"visual.get_local_position","skeleton.get_local_rotation","skeleton.get_local_scale"};
        static constexpr const char* set[]={"transform.set_local_position","transform.set_local_rotation","transform.set_local_scale"};
        Change field;
        field.getter=get[kind];field.setter=set[kind];field.width=kind==1?4:3;
        return field;
    }
    void Restore() {
        auto* tr=transform.Get();
        for (size_t i=0;i<3;++i) {
            auto& channel=channels[i];
            if (!std::exchange(channel.owned,false) || !tr) continue;
            auto accessor=Access(i);
            Field current{};
            if (accessor.Read(tr,current) && MotionChannel::Same(current,channel.output,i))
                accessor.Write(tr,channel.original);
        }
    }
    bool Apply(void* tr,const Action& action) {
        const auto write=[&](size_t i,const Field& offset) {
            auto accessor=Access(i);
            Field current{};
            if (!accessor.Read(tr,current)) return false;
            auto result=MotionChannel::Compose(current,offset,i);
            if (!result) return false;
            auto& c=channels[i];
            if (!accessor.Write(tr,*result)) return false;
            if (!c.owned || !MotionChannel::Same(c.output,current,i)) c.original=current;
            c.output=*result;c.owned=true;
            return true;
        };
        bool changed=false;
        if (action.position) {const auto& v=*action.position;changed|=write(0,{v[0],v[1],v[2]});}
        if (action.rotation) changed|=write(1,*action.rotation);
        if (action.scale) {const auto& v=*action.scale;changed|=write(2,{v[0],v[1],v[2]});}
        return changed;
    }
};

struct MotionBinding {
    WeakObject animator;
    std::unordered_map<std::string,MotionTarget> targets;
    std::vector<MotionTarget*> changed;
    uint64_t retry{},nextRebind{};
    void Resolve(const Paths& paths) {
        for (auto& [path,target]:targets) {
            auto at=paths.find(path);
            if (at!=paths.end() && at->second && !target.transform.Get()) target.transform.Set(at->second);
        }
    }
    void Restore() {
        for (auto it=changed.rbegin();it!=changed.rend();++it) (*it)->Restore();
        changed.clear();
    }
    bool Apply(void* asset,const std::string& path,const Action& delta) {
        if (path.empty()) return false; // the owner root is never a visual delta channel
        auto& target=targets[path];
        auto* tr=target.transform.Get();
        if (!tr) {
            auto now=GetTickCount64();
            if (now<nextRebind) return false;
            nextRebind=now+500;
            Paths paths;
            if (!ReadResourceTransforms(asset,paths)) return false;
            Resolve(paths);
            if (!(tr=target.transform.Get())) return false;
        }
        if (!target.Apply(tr,delta)) return false;
        if (std::find(changed.begin(),changed.end(),&target)==changed.end()) changed.push_back(&target);
        return true;
    }
    std::optional<MotionSample> Sample(void* asset,const std::string& path,int32_t layer,uint64_t now) {
        void* source=animator.Get();
        if (!source && now>=retry) {
            retry=now+500;
            if (path.empty()) source=FindAnimator(asset);
            else {
                Paths paths;
                if (ReadResourceTransforms(asset,paths)) {
                    auto at=paths.find(path);
                    if (at!=paths.end() && at->second) source=FindAnimator(asset,at->second);
                }
            }
            if (source) animator.Set(source);
        }
        return ReadMotion(source,layer);
    }
};
