// Included inside one EIEM slot on both platforms. All managed calls are on
// the Unity thread. The sampler only shares immutable names with this player.
#pragma once

namespace face_playback {
using Host = BE_HostApiV2;
using Method = const void*;
constexpr char game[] = "Gameplay.Beyond.dll";
constexpr char ns[] = "Beyond.Gameplay.Core";
constexpr char coreClass[] = "SkeletalMorphCore";
constexpr char avatarClass[] = "SkeletalMorphAvatarData";
constexpr char unity[] = "UnityEngine.CoreModule.dll";

// Only managed objects retained between calls need a long-lived root. In
// particular never keep an unboxed array payload or an address into a job.
struct Root {
  const Host* host = nullptr;
  void* object = nullptr;
  uint32_t handle = 0;
  Root() = default;
  Root(const Host* api, void* value) : host(api) {
    if (value) handle = api->gchandle_new(api->context, value, 1);
    if (handle) object = value;
  }
  Root(const Root&) = delete;
  Root& operator=(const Root&) = delete;
  Root(Root&& other) noexcept { *this = std::move(other); }
  Root& operator=(Root&& other) noexcept {
    if (this != &other) {
      Clear();
      host = other.host;
      object = std::exchange(other.object, nullptr);
      handle = std::exchange(other.handle, 0);
    }
    return *this;
  }
  void Clear() {
    if (handle) host->gchandle_free(host->context, handle);
    handle = 0;
    object = nullptr;
  }
  ~Root() { Clear(); }
};

struct Metadata {
  const Host* host = nullptr;
  Method component{}, core{}, inited{}, complete{}, index{}, transforms{}, avatar{};
  Method bases{}, mappings{}, names{}, mappingId{}, deltas{}, boneId{}, position{}, rotation{};
  Method boneNames{}, objectName{}, prepared{};
  const char* missing = nullptr;
  Method length{}, item{}, alive{}, readPos{}, readRot{}, writePos{}, writeRot{};
  void* update = nullptr;

  Method MethodOf(const char* assembly, const char* space, const char* type, const char* name,
                  const char* params, const char* result, void** address = nullptr) const {
    BE_MethodDescriptorV1 spec{assembly, space, type, name, params, result, *params ? 1u : 0u};
    BE_ResolvedMethodV1 found{};
    if (host->resolve_method(host->context, &spec, &found) != BE_Result_Ok) return nullptr;
    if (address) *address = found.method_pointer;
    return found.method_info;
  }
  Method FieldOf(const char* cls, const char* name, const char* type, const char* space = ns) const {
    BE_FieldDescriptorV1 spec{game, space, cls, name, type};
    BE_ResolvedFieldV1 found{};
    return host->resolve_field(host->context, &spec, &found) == BE_Result_Ok ? found.field_info : nullptr;
  }
  bool Resolve(const Host* api) {
    if (host && host == api) return true;
    if (!api || !api->resolve_method || !api->resolve_field || !api->field_get_value_object ||
        !api->runtime_invoke || !api->object_unbox || !api->copy_managed_string ||
        !api->gchandle_new || !api->gchandle_free) return false;
    host = api;
    missing = nullptr;
    update = nullptr;
    component = MethodOf(game, ns, "Entity", "get_skMorphCom", "", "Beyond.Gameplay.View.SkeletalMorphComponent");
    core = FieldOf("SkeletalMorphComponent", "m_core", "Beyond.Gameplay.Core.SkeletalMorphCore", "Beyond.Gameplay.View");
    inited = MethodOf(game, ns, coreClass, "get_IsInited", "", "System.Boolean");
    complete = MethodOf(game, ns, coreClass, "CompleteJob", "", "System.Void");
    MethodOf(game, ns, coreClass, "Update", "System.Single", "System.Void", &update);
    index = MethodOf(game, ns, coreClass, "_FromAvatarBoneIDToRuntimeIdx", "System.Int32", "System.Int32");
    transforms = FieldOf(coreClass, "m_allBonesTransforms", "UnityEngine.Transform[]");
    avatar = FieldOf(coreClass, "morphData", "Beyond.Gameplay.Core.SkeletalMorphAvatarData");
    if (!avatar) avatar = FieldOf(coreClass, "m_avatarData", "Beyond.Gameplay.Core.SkeletalMorphAvatarData");
    bases = FieldOf(avatarClass, "basePoseConfig", "Beyond.Gameplay.Core.SkeletalMorphBoneData[]");
    mappings = FieldOf(avatarClass, "morphMappingCfgs", "Beyond.Gameplay.Core.SkeletalMorphMappingData[]");
    names = FieldOf(avatarClass, "morphMappingNames", "System.String[]");
    boneNames = FieldOf(avatarClass, "allBoneNames", "System.String[]");
    objectName = MethodOf(unity, "UnityEngine", "Object", "get_name", "", "System.String");
    prepared = FieldOf(coreClass, "m_morphNameHashToMorphDataBoneBigList",
                       "Unity.Collections.NativeArray<Beyond.Gameplay.Core.FSkeletalMorphBoneData>");
    mappingId = FieldOf("SkeletalMorphMappingData", "id", "System.Int32");
    deltas = FieldOf("SkeletalMorphMappingData", "bones", "Beyond.Gameplay.Core.SkeletalMorphBoneData[]");
    boneId = FieldOf("SkeletalMorphBoneData", "boneID", "System.Int32");
    position = FieldOf("SkeletalMorphBoneData", "position", "UnityEngine.Vector3");
    rotation = FieldOf("SkeletalMorphBoneData", "rotation", "UnityEngine.Vector3");
    length = MethodOf("mscorlib.dll", "System", "Array", "get_Length", "", "System.Int32");
    item = MethodOf("mscorlib.dll", "System", "Array", "GetValue", "System.Int32", "System.Object");
    alive = MethodOf(unity, "UnityEngine", "Object", "op_Implicit", "UnityEngine.Object", "System.Boolean");
    readPos = MethodOf(unity, "UnityEngine", "Transform", "get_localPosition", "", "UnityEngine.Vector3");
    readRot = MethodOf(unity, "UnityEngine", "Transform", "get_localRotation", "", "UnityEngine.Quaternion");
    writePos = MethodOf(unity, "UnityEngine", "Transform", "set_localPosition", "UnityEngine.Vector3", "System.Void");
    writeRot = MethodOf(unity, "UnityEngine", "Transform", "set_localRotation", "UnityEngine.Quaternion", "System.Void");
    const struct { Method value; const char* name; } required[] = {
      {objectName,"Object.get_name"}, {component,"Entity.get_skMorphCom"}, {core,"SkeletalMorphComponent.m_core"},
      {complete,"SkeletalMorphCore.CompleteJob"}, {transforms,"m_allBonesTransforms"},
      {avatar,"morphData"}, {bases,"basePoseConfig"}, {mappings,"morphMappingCfgs"},
      {names,"morphMappingNames"}, {deltas,"SkeletalMorphMappingData.bones"},
      {boneId,"boneID"}, {position,"position"}, {rotation,"rotation"},
      {length,"Array.Length"}, {item,"Array.GetValue"}, {readPos,"get_localPosition"},
      {readRot,"get_localRotation"}, {writePos,"set_localPosition"}, {writeRot,"set_localRotation"}
    };
    for (auto& field : required) if (!field.value) { missing = field.name; break; }
    if (!missing && !index && !(boneNames && objectName)) missing = "avatar bone index and names";
    if (!missing) return true;
    host = nullptr;
    return false;
  }
  bool Call(Method method, void* object, void** args = nullptr, void** out = nullptr) const {
    if (!method) return false;
    void* error = nullptr;
    void* result = host->runtime_invoke(host->context, method, object, args, &error);
    if (error) return false;
    if (out) *out = result;
    return true;
  }
  void* Field(Method field, void* object) const {
    return field && object ? host->field_get_value_object(host->context, field, object) : nullptr;
  }
  template<class T> bool Unbox(void* object, T& result) const {
    if (!object) return false;
    const void* payload = host->object_unbox(host->context, object);
    if (!payload) return false;
    std::memcpy(&result, payload, sizeof(T));
    return true;
  }
  template<class T> bool Read(Method method, void* object, T& out, void** args = nullptr) const {
    void* boxed = nullptr;
    return Call(method, object, args, &boxed) && Unbox(boxed, out);
  }
  bool Initialized(void* smc) const {
    bool ok = false;
    return smc && (!inited || (Read(inited, smc, ok) && ok));
  }
  bool Alive(void* transform) const {
    bool ok = false;
    void* args[]{transform};
    return transform && (!alive || (Read(alive, nullptr, ok, args) && ok));
  }
  int Length(void* array) const {
    int n = 0;
    return array && Read(length, array, n) && n > 0 ? n : 0;
  }
  void* At(void* array, int i) const {
    void* args[]{&i};
    void* value = nullptr;
    return array && i >= 0 && Call(item, array, args, &value) ? value : nullptr;
  }
  std::string Text(void* value) const {
    char text[256]{};
    if (!value || host->copy_managed_string(host->context, value, text, sizeof(text)) <= 0) return {};
    return text;
  }
  void* Core(void* owner) const {
    void* comp = nullptr;
    return owner && Call(component, owner, nullptr, &comp) ? Field(core, comp) : nullptr;
  }
};

static bool Finite3(VmdVec3 v) {
  return DirectVmdFinite(v.x) && DirectVmdFinite(v.y) && DirectVmdFinite(v.z);
}

// Unity local eulerAngles are in degrees, applied in Z, X, Y order.
static VmdQuaternion Euler(VmdVec3 v) {
  constexpr float halfRad = 3.14159265358979323846f / 360.0f;
  const float x = v.x * halfRad, y = v.y * halfRad, z = v.z * halfRad;
  const float cx = std::cos(x), sx = std::sin(x), cy = std::cos(y), sy = std::sin(y);
  const float cz = std::cos(z), sz = std::sin(z);
  return DirectVmdNormalizeQuaternion({cx*sy*sz + sx*cy*cz, cx*sy*cz - sx*cy*sz,
                                       cx*cy*sz - sx*sy*cz, cx*cy*cz + sx*sy*sz});
}

static constexpr const char* vowels[] = {u8"あ", u8"い", u8"う", u8"え", u8"お"};
static constexpr const char* vowelControllers[] = {
    "mouth_a_normal_ctrl", "mouth_i_normal_ctrl", "mouth_u_normal_ctrl",
    "mouth_e_normal_ctrl", "mouth_o_normal_ctrl"};
constexpr size_t vowelCount = std::size(vowels);
using Weights = std::array<float, vowelCount + std::size(kVmdMorphMap)>;

static Weights Sample(const DirectVmdSampleFrame& frame) {
  Weights weights;
  weights.fill(-1.0f); // Missing is distinct from an authored zero (neutral).
  auto take = [&](size_t index, const char* name) {
    float w = 0;
    if (DirectVmdFindMorphWeight(frame, name, &w))
      weights[index] = (std::max)(weights[index], std::clamp(w, 0.0f, 1.0f));
  };
  for (size_t i = 0; i < vowelCount; ++i) take(i, vowels[i]);
  for (const auto& alias : kDirectVmdMouthAliases) take(alias.shape, alias.name);
  float total = 0;
  for (size_t i = 0; i < vowelCount; ++i) total += (std::max)(0.0f, weights[i]);
  if (total > 1) for (size_t i = 0; i < vowelCount; ++i) if (weights[i] > 0) weights[i] /= total;
  for (size_t i = 0; i < std::size(kVmdMorphMap); ++i) take(i + vowelCount, kVmdMorphMap[i].source);
  return weights;
}

struct Bone {
  Root transform;
  DirectVmdLocalPosePod neutral{}, entry{}, output{};
  VmdVec3 deltaPosition{}, deltaRotation{};
};
struct Delta { size_t bone; VmdVec3 position, rotation; };
struct Control {
  std::vector<size_t> sources;
  std::vector<Delta> values;
  void Match(const char* name) {
    constexpr const char* shortNames[] = {"A", "I", "U", "E", "O"};
    for (size_t i = 0; i < vowelCount; ++i)
      if (!std::strcmp(name, vowelControllers[i]) || !std::strcmp(name, shortNames[i]))
        sources.push_back(i);
    for (size_t i = 0; i < std::size(kVmdMorphMap); ++i)
      for (auto* target : kVmdMorphMap[i].targets)
        if (target && !std::strcmp(target, name)) sources.push_back(i + vowelCount);
  }
};

// NativeArray<T>.get_Item returns a boxed, blittable FSkeletalMorphBoneData.
// The game has already converted these deltas to Unity units. Only read them
// after CompleteJob, and only when the row belongs to the expected bone.
struct RuntimeDelta {
  int32_t hash, id;
  VmdVec3 position, rotation, scale;
};
static_assert(sizeof(RuntimeDelta) == 44);
struct Player {
  Metadata api;
  std::map<std::string, DirectVmdLocalPosePod> bindPose;
  void (*resolveArray)(void*, Method&, Method&) = nullptr;
  size_t runtimeDeltas = 0, configDeltas = 0, rejectedDeltas = 0;
  float peakDelta = 0, configVsBind = 0;
  Root owner, core, avatar, transforms, bases, mappings, names;
  std::vector<Bone> bones;
  std::vector<Control> controls;
  Weights lastApplied{};
  bool ready = false, writing = false, updated = false;
  const char* Reason() const {
    if (!api.host) return api.missing ? api.missing : "managed host API";
    if (!core.object) return "SMC or avatar not initialized";
    if (bones.empty()) return "no matching Avatar.skeleton bones";
    if (controls.empty()) return "no supported morphMappingCfgs";
    return "managed pose read or write";
  }

  bool Current(void* entity, void* smc) const {
    return entity && entity == owner.object && smc && smc == core.object &&
      api.Initialized(smc) && api.Field(api.transforms, smc) == transforms.object &&
      api.Field(api.avatar, smc) == avatar.object &&
      api.Field(api.bases, avatar.object) == bases.object &&
      api.Field(api.mappings, avatar.object) == mappings.object &&
      api.Field(api.names, avatar.object) == names.object;
  }
  bool Data(void* bone, int& id, VmdVec3& p, VmdVec3& r) const {
    return api.Unbox(api.Field(api.boneId, bone), id) && id >= 0 &&
      api.Unbox(api.Field(api.position, bone), p) && Finite3(p) &&
      api.Unbox(api.Field(api.rotation, bone), r) && Finite3(r);
  }
  bool Write(bool restore) {
    bool ok = true;
    for (auto& bone : bones) {
      auto& pose = restore ? bone.entry : bone.output;
      void* p[]{&pose.position};
      void* r[]{&pose.rotation};
      void* t = bone.transform.object;
      if (restore && !api.Alive(t)) continue;
      ok &= api.Call(api.writePos, t, p) && api.Call(api.writeRot, t, r);
    }
    return ok;
  }
  bool Restore() {
    if (!writing) return true;
    // A rebuild can recycle the same Entity and even the same SMC. Never
    // replay the previous avatar's entry pose into its replacement.
    if (Current(owner.object, api.Core(owner.object)) &&
        (!api.Call(api.complete, core.object) || !Write(true))) return false;
    writing = false;
    return true;
  }
  void Stop() {
    Restore();
    bones.clear();
    controls.clear();
    names.Clear(); mappings.Clear(); bases.Clear(); transforms.Clear();
    avatar.Clear(); core.Clear(); owner.Clear();
    ready = writing = updated = false;
  }

  // Read the immutable avatar definition by bone ID. An avatar may omit
  // individual controllers or bones, without losing its other expressions.
  bool Bind(void* entity, void* leftEye, void* rightEye) {
    if (!api.host || bindPose.empty()) return false;
    void* smc = api.Core(entity);
    if (Current(entity, smc)) return ready;
    Stop();
    if (!api.Initialized(smc) || !api.Call(api.complete, smc)) return false;
    owner = Root(api.host, entity);
    core = Root(api.host, smc);
    avatar = Root(api.host, api.Field(api.avatar, smc));
    transforms = Root(api.host, api.Field(api.transforms, smc));
    bases = Root(api.host, api.Field(api.bases, avatar.object));
    mappings = Root(api.host, api.Field(api.mappings, avatar.object));
    names = Root(api.host, api.Field(api.names, avatar.object));
    if (!owner.object || !core.object || !avatar.object || !transforms.object ||
        !bases.object || !mappings.object || !names.object) { Stop(); return false; }

    runtimeDeltas = configDeltas = rejectedDeltas = 0;
    peakDelta = configVsBind = 0;
    const int baseCount = api.Length(bases.object);
    const int transformCount = api.Length(transforms.object);
    const int mappingCount = api.Length(mappings.object);
    const int nameCount = api.Length(names.object);
    if (!baseCount || !transformCount || !mappingCount || !nameCount) { Stop(); return false; }
    // Some mobile builds omit the private ID helper. Only use a unique
    // named transform from the same avatar in that case, never array order.
    std::map<std::string, void*> byName;
    void* labels = nullptr;
    if (!api.index) {
      labels = api.Field(api.boneNames, avatar.object);
      if (api.Length(labels) != baseCount) return false;
      for (int i = 0; i < transformCount; ++i) {
        void* t = api.At(transforms.object, i);
        void* label = nullptr;
        if (!api.Alive(t) || !api.Call(api.objectName, t, nullptr, &label)) continue;
        auto name = api.Text(label);
        if (!name.empty() && !byName.emplace(name, t).second) byName[name] = nullptr;
      }
    }
    std::map<int, size_t> slots;
    std::set<void*> bound;
    for (int i = 0; i < baseCount; ++i) {
      int id = -1, index = -1;
      VmdVec3 p{}, r{};
      if (!Data(api.At(bases.object, i), id, p, r) || slots.count(id)) continue;
      void* t = nullptr;
      if (api.index) {
        void* args[]{&id};
        if (!api.Read(api.index, smc, index, args) || index < 0 || index >= transformCount) continue;
        t = api.At(transforms.object, index);
      } else {
        const auto found = byName.find(api.Text(api.At(labels, i)));
        if (found != byName.end()) t = found->second;
      }
      if (!t || t == leftEye || t == rightEye || !api.Alive(t) || !bound.insert(t).second) continue;
      void* label = nullptr;
      if (!api.Call(api.objectName, t, nullptr, &label)) continue;
      const auto natural = bindPose.find(api.Text(label));
      if (natural == bindPose.end()) continue;
      Bone bone;
      bone.transform = Root(api.host, t);
      if (!bone.transform.object) continue;
      bone.neutral = natural->second;
      configVsBind = (std::max)(configVsBind, DirectVmdLength(DirectVmdSub(p, bone.neutral.position)));
      slots.emplace(id, bones.size());
      bones.push_back(std::move(bone));
    }
    Root runtime(api.host, api.Field(api.prepared, smc));
    Method getCount = nullptr, getDelta = nullptr;
    int preparedCount = 0;
    void* payload = nullptr;
    if (runtime.object && resolveArray) {
      resolveArray(runtime.object, getCount, getDelta);
      payload = api.host->object_unbox(api.host->context, runtime.object);
      if (payload && getDelta) api.Read(getCount, payload, preparedCount);
    }
    size_t cursor = 0;
    for (int i = 0; i < mappingCount; ++i) {
      void* config = api.At(mappings.object, i);
      if (!config) continue;
      void* array = api.Field(api.deltas, config);
      const int count = api.Length(array);
      const size_t start = cursor;
      cursor += size_t(count);
      int id = i;
      if (api.mappingId && !api.Unbox(api.Field(api.mappingId, config), id)) continue;
      if (id < 0 || id >= nameCount) continue;
      const auto name = api.Text(api.At(names.object, id));
      Control control;
      control.Match(name.c_str());
      if (control.sources.empty()) continue;
      const bool eyelid = name.rfind("eye_", 0) == 0;
      const bool vowel = control.sources.front() < vowelCount;
      for (int j = 0; j < count; ++j) {
        int boneId = -1;
        VmdVec3 p{}, r{};
        if (!Data(api.At(array, j), boneId, p, r)) continue;
        const auto slot = slots.find(boneId);
        if (slot == slots.end()) continue;
        bool prepared = false;
        if (preparedCount > 0 && start + size_t(j) < size_t(preparedCount)) {
          int row = int(start + size_t(j));
          void* args[]{&row};
          RuntimeDelta runtimeValue{};
          if (api.Read(getDelta, payload, runtimeValue, args) && runtimeValue.id == boneId &&
              Finite3(runtimeValue.position) && Finite3(runtimeValue.rotation)) {
            p = runtimeValue.position;
            r = runtimeValue.rotation;
            prepared = true;
          }
        }
        // Preserve the game's prepared controls, including helper bones
        // moved off-model. Apply EIEM's displacement check only to raw
        // configuration rows whose conversion could not be verified.
        if (!prepared && (std::abs(p.x) > 1.0f || std::abs(p.y) > 1.0f || std::abs(p.z) > 1.0f)) {
          ++rejectedDeltas;
          continue;
        }
        // Preserve the original EIEM eyelid and vowel rotation policy.
        // Eye aim belongs to the skeletal tracks, never the blink channel.
        if (eyelid || (vowel && (std::abs(r.x) >= 30 || std::abs(r.y) >= 30 || std::abs(r.z) >= 30))) r = {};
        peakDelta = (std::max)(peakDelta, DirectVmdLength(p));
        if (prepared) ++runtimeDeltas; else ++configDeltas;
        control.values.push_back({slot->second, p, r});
      }
      if (!control.values.empty()) controls.push_back(std::move(control));
    }
    ready = !controls.empty();
    return ready;
  }

  bool Solve(const Weights& weights) {
    for (auto& bone : bones) bone.deltaPosition = bone.deltaRotation = {};
    bool supported = false;
    for (const auto& control : controls) {
      float w = -1.0f;
      for (size_t source : control.sources) w = (std::max)(w, weights[source]);
      if (w < 0) continue;
      supported = true;
      if (w == 0) continue;
      for (const Delta& delta : control.values) {
        auto& bone = bones[delta.bone];
        bone.deltaPosition = DirectVmdAdd(bone.deltaPosition, DirectVmdScale(delta.position, w));
        bone.deltaRotation = DirectVmdAdd(bone.deltaRotation, DirectVmdScale(delta.rotation, w));
      }
    }
    if (!supported) return false;
    for (auto& bone : bones) {
      bone.output.position = DirectVmdAdd(bone.neutral.position, bone.deltaPosition);
      bone.output.rotation = DirectVmdQuaternionMultiply(Euler(bone.deltaRotation), bone.neutral.rotation);
      if (!Finite3(bone.output.position) || !Finite3(bone.deltaRotation)) return false;
    }
    return true;
  }

  bool Apply(void* entity, const DirectVmdSampleFrame& frame, void* leftEye, void* rightEye) {
    if (!frame.valid || !frame.morphCount) return Restore();
    if (!Bind(entity, leftEye, rightEye)) return false;
    const auto weights = Sample(frame);
    // The callback may have run before or after this actor's clock. Skip a
    // duplicate submit only if the sampled weights have not changed.
    if (writing && std::exchange(updated, false) && lastApplied == weights) return true;
    if (!Solve(weights)) return Restore();
    lastApplied = weights;
    if (!api.Call(api.complete, core.object)) return false;
    if (!writing) {
      // Save the previous expression exclusively for release. Neither the
      // solver nor the zero-weight case ever reads this snapshot.
      for (auto& bone : bones) {
        if (!api.Read(api.readPos, bone.transform.object, bone.entry.position) ||
            !api.Read(api.readRot, bone.transform.object, bone.entry.rotation)) return false;
      }
      writing = true;
    }
    if (Write(false)) return true;
    Restore();
    return false;
  }

  void AfterUpdate(void* smc) {
    if (!writing || smc != core.object) return;
    if (!Current(owner.object, api.Core(owner.object))) { Stop(); return; }
    if (api.Call(api.complete, smc)) {
      updated = Write(false);
      if (!updated) Restore();
    }
  }
};
} // namespace face_playback
