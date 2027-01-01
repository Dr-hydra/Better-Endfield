// Both backends use the same DirectVmd semantic order. Sample once per
// displayed frame so pause, seek, loop and foot IK need no second clip/player.
static bool ApiCrowdPose(BetterEndfieldNext::EiemBody::CrowdPose& output) {
  using Pose = BetterEndfieldNext::EiemBody::CrowdPose;
  constexpr auto first = static_cast<unsigned>(DirectVmdBoneId::LowerBody);
  static_assert(static_cast<unsigned>(DirectVmdBoneId::Head) - first == Pose::Head);
  static_assert(static_cast<unsigned>(DirectVmdBoneId::RightToe) - first + 1 == Pose::Count);
#if defined(__ANDROID__) || defined(BE_EIEM_ANDROID_OFFLINE_TEST)
  if (!active || !OnMainThread() || !placementReady) return false;
  const auto stage = anchor;
  const float height = naturalHeight;
  const auto restHips = bones[first].bind.worldPosition;
#else
  uint64_t generation = 0;
  uintptr_t owner = 0;
  if (!s_ghostRig.lastSampleAccepted || !s_ghostRig.anchorValid ||
      !GhostRig_GetDirectChannelIdentity(&generation, &owner)) return false;
  const DirectVmdWorldPosePod stage{s_ghostRig.anchorPosition, s_ghostRig.anchorRotation};
  const float height = s_ghostRig.targetNaturalBindHeight;
  const auto restHips = s_ghostRig.nodes[GhostRig_NodeIndex(DirectVmdBoneId::LowerBody)].bind.worldPosition;
#endif
  const auto inverse = DirectVmdQuaternionInverse(stage.rotation);
  for (unsigned joint = 0; joint < Pose::Count; ++joint) {
    const auto index = first + joint;
    DirectVmdWorldPosePod current{};
#if defined(__ANDROID__) || defined(BE_EIEM_ANDROID_OFFLINE_TEST)
    auto& bone = bones[index];
    if (!bone.transform || !Alive(bone.transform.object) || !World(bone.transform.object, current)) continue;
    const auto rest = DirectVmdQuaternionMultiply(
        DirectVmdQuaternionInverse(entryRoot.rotation), bone.natural.rotation);
#else
    const auto& target = s_ghostRig.targets[index];
    void* node = GhostRig_GetTargetTransform(static_cast<DirectVmdBoneId>(index));
    Quat rotation{};
    if (!target.resolved || !node || !GhostRig_IsUnityObjectAlive(node) ||
        !GhostRig_ReadWorldRotation(node, rotation)) continue;
    current.rotation = {rotation.x, rotation.y, rotation.z, rotation.w};
    if (joint == Pose::Hips) {
      Vec3 hips{};
      if (!GhostRig_ReadWorldPosition(node, hips)) continue;
      current.position = {hips.x, hips.y, hips.z};
    }
    const auto rest = target.bindOwnerRotation;
#endif
    const auto delta = DirectVmdNormalizeQuaternion(DirectVmdQuaternionMultiply(
        DirectVmdQuaternionMultiply(inverse, current.rotation), DirectVmdQuaternionInverse(rest)));
    if (!DirectVmdFinite(delta.x) || !DirectVmdFinite(delta.y) ||
        !DirectVmdFinite(delta.z) || !DirectVmdFinite(delta.w)) continue;
    output.joints[joint] = {delta.x, delta.y, delta.z, delta.w, true};
    if (joint == Pose::Hips && height > 0.1f) {
      const float lift = (current.position.y - stage.position.y - restHips.y) / height;
      if (DirectVmdFinite(lift)) output.lift = lift;
    }
  }
  return output.joints[Pose::Hips].valid;
}
