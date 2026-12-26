// Only observe private, instantiated cloth. All simulation, collision and
// transform writes remain owned by the native solver.
Method onEnable{{Bone, "BeyondDynamicBone", "BeyondBoneCloth", "OnEnable", nullptr, "System.Void", 0}};
Method processOf{{Bone, "BeyondDynamicBone", "BeyondBoneCloth", "get_Process", nullptr, "BeyondDynamicBone.ClothProcess", 0}};
Method team{{Bone, "BeyondDynamicBone", "ClothProcess", "get_TeamId", nullptr, "System.Int32", 0}};
Method running{{Bone, "BeyondDynamicBone", "ClothProcess", "IsRunning", nullptr, "System.Boolean", 0}};
Method skipWrite{{Bone, "BeyondDynamicBone", "ClothProcess", "IsSkipWriting", nullptr, "System.Boolean", 0}};
Method lodCulled{{Bone, "BeyondDynamicBone", "ClothProcess", "IsLodCulled", nullptr, "System.Boolean", 0}};
Method distanceCulled{{Bone, "BeyondDynamicBone", "ClothProcess", "IsDistanceCullingInvisible", nullptr, "System.Boolean", 0}};
Method cameraCulled{{Bone, "BeyondDynamicBone", "ClothProcess", "IsCameraCullingInvisible", nullptr, "System.Boolean", 0}};
Method activeBehaviour{{Core, "UnityEngine", "Behaviour", "get_isActiveAndEnabled", nullptr, "System.Boolean", 0}};
Method clothTransform{{Core, "UnityEngine", "Component", "get_transform", nullptr, "UnityEngine.Transform", 0}};
Method parent{{Core, "UnityEngine", "Transform", "get_parent", nullptr, "UnityEngine.Transform", 0}};
Method rotation{{Core, "UnityEngine", "Transform", "get_localRotation", nullptr, "UnityEngine.Quaternion", 0}};
Method position{{Core, "UnityEngine", "Transform", "get_localPosition", nullptr, "UnityEngine.Vector3", 0}};
Method palette{{Core, "UnityEngine", "SkinnedMeshRenderer", "get_bones", nullptr, "UnityEngine.Transform[]", 0}};
Method findAll{{Core, "UnityEngine", "Resources", "FindObjectsOfTypeAll", "System.Type", "UnityEngine.Object[]", 1}};
// These are observation points, not synchronization barriers. Never force a
// job to complete or change the game's simulation / culling settings.
Method lateCloth{{Bone, "BeyondDynamicBone", "ClothManager", "OnAfterLateUpdate", nullptr, "System.Void", 0}};
// The game spells this with two r's.
Method rendered{{Bone, "BeyondDynamicBone", "TimeManager", "AfterRenderring", nullptr, "System.Void", 0}};
Method canvas{{"UnityEngine.UIModule.dll", "UnityEngine", "Canvas", "SendWillRenderCanvases", nullptr, "System.Void", 0}};
Method frameCount{{Core, "UnityEngine", "Time", "get_frameCount", nullptr, "System.Int32", 0}};
Method worldPosition{{Core, "UnityEngine", "Transform", "get_position", nullptr, "UnityEngine.Vector3", 0}};
Method worldRotation{{Core, "UnityEngine", "Transform", "get_rotation", nullptr, "UnityEngine.Quaternion", 0}};
Method relativePoint{{Core, "UnityEngine", "Transform", "InverseTransformPoint", "UnityEngine.Vector3", "UnityEngine.Vector3", 1}};
using StaticCallback = void (__fastcall*)(void*);
Callback nextEnable{}, nextLateCloth{}, nextRendered{};
StaticCallback nextCanvas{};
double nextMotion{}, discoverAt{};
int remainingScans{};
enum Phase : unsigned { UpdatePose, LateCloth, Canvas, Rendered, Phases };
constexpr const char* phaseName[] = {"update", "late", "canvas", "rendered"};
int sampledFrame{-1};
unsigned sampled{}, seenPhases{};
std::array<BE_ResolvedFieldV1,3> solverFlags{};
std::array<int,3> lastFlags{};
double checkFlagsAt{};

void ResolveSolverFlags() {
    checkFlagsAt = 0;
    solverFlags = {};
    lastFlags.fill(-2);
    if (!host->resolve_field || !host->field_get_value_object) return;
    constexpr const char* names[]{"EnableTick","UseCrossFrameJob","UseAnimatorTransform"};
    for (size_t i=0; i<solverFlags.size(); ++i) {
        const BE_FieldDescriptorV1 field{Bone,"BeyondDynamicBone","MagicaManager",names[i],"System.Boolean"};
        if (host->resolve_field(host->context,&field,&solverFlags[i]) != BE_Result_Ok) solverFlags[i] = {};
    }
}

void ReportSolverFlags(double now) {
    if (now < checkFlagsAt) return;
    checkFlagsAt = now + 2.;
    std::array<int,3> values{};
    for (size_t i=0; i<solverFlags.size(); ++i) {
        const auto field = solverFlags[i].field_info;
        bool value{};
        values[i] = field && Read(host->field_get_value_object(host->context,field,nullptr),value) ? int(value) : -1;
    }
    if (values != lastFlags) {
        lastFlags = values;
        Log("cloth solver tick=" + std::to_string(values[0]) + " cross-frame=" + std::to_string(values[1]) +
            " animator-transform=" + std::to_string(values[2]));
    }
}

int Status(const Method& method,void* object) {
    bool value{};
    return object && Read(method.Call(object), value) ? int(value) : -1;
}

using Vec3 = std::array<float,3>;
using Quat = std::array<float,4>;
struct Pose {
    Vec3 p{}, tip{};
    Quat q{}, anchor{};
    bool local{}, relative{}, reference{};
};

double Millimeters(const Vec3& a, const Vec3& b) {
    double distance = 0;
    for (size_t i=0;i<a.size();++i) {
        const double t = double(a[i])-b[i];
        distance += t*t;
    }
    return std::sqrt(distance)*1000.;
}

double Degrees(const Quat& a, const Quat& b) {
    double dot{}, aa{}, bb{};
    for (size_t i=0;i<a.size();++i) {
        dot += double(a[i])*b[i];
        aa += double(a[i])*a[i];
        bb += double(b[i])*b[i];
    }
    // q and -q encode the same orientation.
    if (!(aa*bb > 0)) return 0;
    return std::acos(std::clamp(std::abs(dot)/std::sqrt(aa*bb),0.,1.)) * 114.591559;
}

struct Changes {
    int pairs{}, moved{}, relative{}, swung{}, anchors{};
    double jointDegrees{}, localMm{}, tipMm{}, anchorDegrees{};
    void Add(const Pose& a, const Pose& b) {
        if (a.local && b.local) {
            ++pairs;
            const double deg = Degrees(a.q,b.q), mm = Millimeters(a.p,b.p);
            jointDegrees = std::max(jointDegrees,deg);
            localMm = std::max(localMm,mm);
            if (deg > .12 || mm > .08) ++moved;
        }
        if (a.relative && b.relative) {
            ++relative;
            const double mm = Millimeters(a.tip,b.tip);
            tipMm = std::max(tipMm, mm);
            if (mm > .15) ++swung;
        }
        if (a.reference && b.reference) {
            ++anchors;
            anchorDegrees = std::max(anchorDegrees,Degrees(a.anchor,b.anchor));
        }
    }
    std::string Text(const char* phase) const {
        char row[208];
        std::snprintf(row, sizeof(row),
            " %s[moved=%d/%d joint-deg=%.3f local-mm=%.3f tip=%d/%d tip-mm=%.3f anchor-deg=%.3f]",
            phase, moved,pairs,jointDegrees,localMm,swung,relative,relative ? tipMm : -1.,anchors ? anchorDegrees : -1.);
        return row;
    }
};

struct Joint {
    const ChainProbe* probe{};
    int transform{}, anchor{}, tip{}, bound{-1};
    // Never compare two different stages as if they were consecutive frames.
    // A separate comparison detects a pose restored before the next Update.
    std::array<Pose,Phases> previous{};
    std::array<Changes,Phases> changes{};
    std::array<Changes,Phases> fromUpdate{};
    bool dirty{};

    void Bind(void* top) {
        transform = IdOf(Find(top,probe->bone));
        anchor = IdOf(Find(top,probe->anchor));
        tip = IdOf(Find(top,probe->tip));
        void* smr = RendererAt(top,probe->renderer);
        void* actual = smr ? Element(palette.Call(smr),probe->slot) : nullptr;
        bound = transform && actual ? int(IdOf(actual) == transform) : -1;
        previous = {};
    }

    void Measure(Phase phase) {
        Pose current;
        void* joint = Lookup(transform);
        if (IsClass(joint,transformType)) {
            current.local = Read(rotation.Call(joint), current.q) && Read(position.Call(joint), current.p);
        } else transform = 0;
        if (anchor && tip) {
            void* ref = Lookup(anchor);
            void* end = Lookup(tip);
            if (IsClass(ref,transformType) && IsClass(end,transformType)) {
                Vec3 point{};
                current.reference = Read(worldRotation.Call(ref), current.anchor);
                // Chain roots can themselves rotate. Measure the entire lever
                // arm in the non-simulated parent, not in the last link.
                current.relative = Read(worldPosition.Call(end),point) &&
                                   Read(relativePoint.Call(ref,&point),current.tip);
            } else anchor = tip = 0;
        }
        changes[phase].Add(previous[phase],current);
        if (phase != UpdatePose) fromUpdate[phase].Add(previous[UpdatePose],current);
        previous[phase] = current;
        dirty = true;
    }

    void Flush(const std::string& label, double elapsed, bool reset) {
        if (dirty) {
            std::string text = "cloth motion " + label + " chain=" + std::to_string(probe->chain) +
                " slot=" + std::to_string(probe->slot) + " bound=" + std::to_string(bound) +
                " window-ms=" + std::to_string(int(elapsed*1000));
            for (unsigned n=0; n<Phases; ++n) {
                const auto& delta = fromUpdate[n];
                if (!changes[n].pairs && !changes[n].relative && !delta.pairs && !delta.relative) continue;
                text += changes[n].Text(phaseName[n]);
                if (n && (delta.pairs || delta.relative)) {
                    char row[128];
                    std::snprintf(row, sizeof(row), " vs-update[deg=%.3f tip-mm=%.3f n=%d]",
                                  delta.jointDegrees, delta.relative ? delta.tipMm : -1., delta.relative);
                    text += row;
                }
            }
            Log(text);
            changes = {};
            fromUpdate = {};
            dirty = false;
        }
        if (reset) previous = {};
    }
};

struct ClothInstance {
    const ClothProbe* probe{};
    int id{};
    int stateChanges{};
    double since{}, lastBind{-1};
    bool sampling{};
    std::vector<Joint> joints;
    std::string last;

    std::string Label() const { return probe->host + " instance=" + std::to_string(id); }

    void Bind(void* instance) {
        void* top = clothTransform.Call(instance);
        const size_t levels = 1 + std::count(probe->host.begin(), probe->host.end(), '/');
        for (size_t i=0; top && i<levels; ++i) top = parent.Call(top);
        for (auto& j : joints) j.Bind(top);
    }

    void Flush(double now, bool reset) {
        for (auto& j : joints) j.Flush(Label(),std::max(0.,now-since),reset);
        since = now;
    }

    bool Tick(double now) {
        void* obj = Lookup(id);
        if (!IsCloth(obj)) return false;
        const int activeNow = Status(activeBehaviour,obj);
        void* process = activeNow == 0 ? nullptr : processOf.Call(obj);
        int group = -1;
        if (process) Read(team.Call(process),group);
        const int run = Status(running,process), skip = Status(skipWrite,process);
        const int lod = Status(lodCulled,process), camera = Status(cameraCulled,process);
        const int distance = Status(distanceCulled,process);
        const auto needsBinding = [](const Joint& j) {
            return !j.transform || j.bound < 1 || (!j.probe->tip.empty() && (!j.tip || !j.anchor));
        };
        if (activeNow != 0 && (lastBind < 0 || (now-lastBind >= 1. &&
            std::any_of(joints.begin(),joints.end(),needsBinding)))) {
            Bind(obj);
            lastBind = now;
        }
        if (activeNow == 0) lastBind = -1;
        const std::string state = " active=" + std::to_string(activeNow) + " team=" + std::to_string(group) +
            " running=" + std::to_string(run) + " skip-write=" + std::to_string(skip) +
            " cull-lod=" + std::to_string(lod) + " camera=" + std::to_string(camera) +
            " distance=" + std::to_string(distance);
        if (state != last) {
            Flush(now,true);
            if (stateChanges++ < 16) Log("cloth state " + Label() + state);
            last = state;
        } else if (now-since >= 4.) Flush(now,false);
        sampling = activeNow != 0 && run != 0 && skip != 1 && lod != 1 && camera != 1 && distance != 1;
        if (sampling) for (auto& joint : joints) joint.Measure(UpdatePose);
        return true;
    }
};
std::vector<ClothInstance> instances;

void ObserveCloth(void* obj) {
    if (!IsCloth(obj)) return;
    char text[192];
    const auto label = Name(obj,text);
    if (!label.starts_with("BE_")) return;
    for (const auto& entry : catalog.entries) for (const auto& probe : entry.cloths) {
        if (label != std::string_view(probe.host).substr(probe.host.find_last_of('/')+1)) continue;
        const auto id = IdOf(obj);
        if (!id || std::any_of(instances.begin(), instances.end(), [&](const auto& c){ return c.id == id; })) return;
        auto& record = instances.emplace_back();
        record.probe = &probe;
        record.id = id;
        for (const auto& p : probe.probes) record.joints.emplace_back().probe = &p;
        hasWork = true;
        Log("cloth live " + record.Label() + " chains=" + std::to_string(probe.chains) +
            " points=" + std::to_string(probe.points) + " probes=" + std::to_string(record.joints.size()));
        return;
    }
}

void __fastcall EnableCloth(void* self, void* info) {
    nextEnable(self, info);
    if (!active.load() || closing || entering || !enabled || !self) return;
    try { ObserveCloth(self); }
    catch (...) { Log("optional cloth observation failed"); }
}

void UpdateCloths(double now) {
    // In case this build bypasses managed OnEnable, do a bounded lookup after
    // the prefab arrived. Exclude the asset itself and disabled pooled copies.
    if (remainingScans && now >= discoverAt) {
        --remainingScans;
        discoverAt = now + 3.;
        void* items = findAll.Call(nullptr, cloth.type_object);
        int length = 0, dimension = 0;
        if (items && Read(arrayLength.Call(items, &dimension), length)) {
            for (int i=0;i<length;++i) {
                void* obj = Element(items,i);
                if (obj && Status(activeBehaviour,obj) == 1) ObserveCloth(obj);
            }
        }
        if (!remainingScans && instances.empty()) Log("no active private cloth seen after delivery");
    }
    sampled = 0;
    if (instances.empty() || now < nextMotion) return;
    ReportSolverFlags(now);
    nextMotion = now + .05;
    sampledFrame = -1;
    Read(frameCount.Call(nullptr),sampledFrame);
    std::erase_if(instances, [now](auto& c){
        if (c.Tick(now)) return false;
        c.Flush(now,true);
        Log("cloth released " + c.Label());
        return true;
    });
    if (!instances.empty()) sampled = 1u << UpdatePose;
}

// Keep observations on Unity's update thread. An unobserved/missing phase
// does not prevent the other probes from running or affect game delivery.
std::atomic<DWORD> gameThread{};
void ObservePhase(Phase phase) noexcept {
    if (!active.load() || gameThread.load() != GetCurrentThreadId() || closing || entering ||
        !enabled || !sampled || (sampled & (1u << phase))) return;
    try {
        Guard guard;
        int frame{};
        if (sampledFrame < 0 || !Read(frameCount.Call(nullptr),frame) || frame != sampledFrame) return;
        sampled |= 1u << phase;
        if (!(seenPhases & (1u << phase))) {
            seenPhases |= 1u << phase;
            Log(std::string("cloth phase active ") + phaseName[phase]);
        }
        for (auto& instance : instances) if (instance.sampling)
            for (auto& joint : instance.joints) joint.Measure(phase);
    } catch (...) { Log("optional cloth phase observation failed"); }
}

void __fastcall AfterLateCloth(void* self, void* info) {
    nextLateCloth(self,info);
    ObservePhase(LateCloth);
}

void __fastcall AfterRendering(void* self, void* info) {
    nextRendered(self,info);
    ObservePhase(Rendered);
}

void __fastcall AfterCanvas(void* info) {
    nextCanvas(info);
    ObservePhase(Canvas);
}
