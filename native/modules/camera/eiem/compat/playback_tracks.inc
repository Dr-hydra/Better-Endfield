// Included inside each EIEM slot after the shared sampler and platform morph
// mappings. The worker owns the parsed files for the lifetime of this index.
// Resolve known controls once, rather than scanning an arbitrarily ordered map
// into the bounded per-frame POD and discarding valid late-sorting key names.
struct PlaybackTracks {
  struct Morph {
    const char* name;
    const VmdMorphTimeline* timeline;
  };
  std::array<Morph, DIRECT_VMD_MAX_MORPH_CHANNELS> morphs{};
  uint32_t count = 0, dropped = 0, bodyFrames = 0, durationFrames = 0;
  bool usingOverride = false;

  void AddMorph(const VmdFile& clip, const char* name) {
    const auto entry = clip.morphTimelines.find(name);
    if (entry == clip.morphTimelines.end() || entry->second.keys.empty()) return;
    if (count >= morphs.size() || std::strlen(name) >= DIRECT_VMD_MORPH_NAME_BYTES) {
      ++dropped;
      return;
    }
    morphs[count++] = {name, &entry->second};
    durationFrames = (std::max)(durationFrames, entry->second.keys.back().frame);
  }

  void BindMorphs(const VmdFile& clip) {
    for (const auto* vowel : {u8"あ",u8"い",u8"う",u8"え",u8"お"}) AddMorph(clip, vowel);
    for (const auto& alias : kDirectVmdMouthAliases) AddMorph(clip, alias.name);
#if defined(__ANDROID__)
    for (const auto& rule : kAndroidMorphMap) AddMorph(clip, rule.source);
#else
    for (const auto& rule : g_extraMorphs) AddMorph(clip, rule.vmdNameUtf8);
#endif
  }

  // Camera, lights, shadows and display flags are not body tracks. Only the
  // selected skeletal/IK inputs and the active face file own the actor clock.
  void Bind(const VmdFile& motion, const eiem_source::Prepared& source,
            const eiem_source::ClipBinding& binding, bool useFace, const VmdFile* face) {
    count = dropped = bodyFrames = durationFrames = 0;
    usingOverride = false;
    const auto include = [&](const auto& track) {
      if (!track.keys.empty()) bodyFrames = (std::max)(bodyFrames, track.keys.back().frame);
    };
    const auto includeNamed = [&](const auto& tracks, const DirectVmdBoneSpec& spec) {
      auto it = tracks.find(spec.name);
      if (it == tracks.end() && spec.alternateName) it = tracks.find(spec.alternateName);
      if (it != tracks.end()) include(it->second);
    };
    if (source.pmx) {
      for (size_t i = 0; i < binding.tracks.size(); ++i) {
        if (source.needed[i] && binding.tracks[i]) include(*binding.tracks[i]);
      }
      for (const auto& name : binding.ikNames) {
        const auto it = motion.ikTimelines.find(name);
        if (!name.empty() && it != motion.ikTimelines.end()) include(it->second);
      }
    } else {
      const auto& bones = binding.legacy ? motion.boneTimelines : binding.canonical.boneTimelines;
      for (const auto& spec : kDirectVmdBoneSpecs) includeNamed(bones, spec);
      for (const auto& spec : kDirectVmdSemiStandardSpecs) includeNamed(bones, spec);
      for (auto foot : {DirectVmdBoneId::LeftFootIk, DirectVmdBoneId::RightFootIk})
        includeNamed(motion.ikTimelines, kDirectVmdBoneSpecs[DirectVmdBoneIndex(foot)]);
    }
    durationFrames = bodyFrames;
    if (!useFace) return;
    if (face && face->loaded) {
      BindMorphs(*face);
      usingOverride = count != 0;
    }
    if (!usingOverride) BindMorphs(motion);
  }

  void Sample(double frame, DirectVmdSampleFrame& output) const {
    output.durationFrames = durationFrames;
    output.morphCount = count;
    output.morphDroppedCount = dropped;
    for (uint32_t i = 0; i < count; ++i) {
      auto& pod = output.morphs[i];
      const auto& channel = morphs[i];
      std::memcpy(pod.name, channel.name, std::strlen(channel.name) + 1);
      const float value = channel.timeline->Sample(static_cast<float>(frame));
      pod.weight = DirectVmdFinite(value) ? value : 0.0f;
    }
  }
};
