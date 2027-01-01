# EIEM upstream snapshot

- Source: https://github.com/Sasye/EIEM (AGPL-3.0, see LICENSE.EIEM)
- Commit: 1bc9baa (2026-09-29, "feat(vmd): 添加DirectVmd膝盖弯曲方向混合")
- `upstream/` holds the files as copied. Local changes are limited to the patches
  listed below so future upstream commits can be re-applied with a diff.

Not copied: `eiem.cpp`, `init.h`, `trojan.h`, `gui*.h`, the cloth enhancement
(`cloth/core/cloth_collision.h`, `bonecloth/`, `collision/`, `assets/`,
`generated/`), MUS4/muscle UI, audio playback, update checks. `trojan.h` and `init.h` are kept only as
reference (not compiled). The parts of them DirectVmd needs (backend
enter/leave, FinalIK/grounder/leg callbacks, FindFloor sampling, IL2CPP
resolution, worker loop) are re-implemented in `eiem_slot.inc`.

## Layout

- `eiem_slot.inc`: upstream headers + glue, compiled four times
  (`eiem_slot0..3.cpp`), each inside its own namespace, so every dancing
  character has private copies of EIEM's file-level state (ghost rig, worker,
  clip, face caches). `eiem_slot.h` is the per-slot function table.
- `eiem_body.cpp`: installs each hook once through the Host and offers every
  callback to the slots; EIEM's own ownership checks make only the slot that
  drives that character act. SkeletalMorphCore instances are mapped to slots by
  the entity's current `get_skMorphCom().m_core` reference. Each slot owns
  its avatar binding and its independent snapshot for restoration.
- `eiem_body.h`: the only header `module.cpp` sees.

## Local patches (search for `BE-PATCH`)

| File | Patch | Why |
| --- | --- | --- |
| `il2cpp_api.h` | `Hook()` calls `g_eiemCreateHook` (Better Endfield Host `create_hook`) instead of MinHook | Host owns every hook; conflicts are reported instead of double-hooking |
| `il2cpp_api.h` | `Log` forward declaration is `static` | EIEM is one TU inside the Camera DLL |
| `globals.h` | `Log` forwards to the shared camera trace queue | same; DirectVmd diagnostics are verbose |
| `vmd_parser.h` | `LoadVmd` opens the path as UTF-8 via `_wfopen_s` | library paths may contain CJK characters |
| `ghost_rig.h` | shares unique skeleton records with the facial solver and checks the named eye look-at field before use | Facial rest positions and rotations stay in the same local space as the rig. |
| `ghost_rig.h` | camera references accept zero displacement | a stationary actor still contributes a live anchor, height and terrain offset |
| `direct_vmd_runtime.h` | wider bounded UTF-8 work paths, checked by the caller, and file-level diagnostics | slot workers report actual mapped channels after resolving face overrides |
| `ghost_rig.h` | `g_beFixedAnchor*`: optional shared stage origin, no first-frame placement | squad playback keeps the formation authored in multi-dancer VMDs; squad follow sets one per actor instead |
| `cloth.h` | main-thread check uses `g_beMainThreadId` instead of the game window | no window handle in the slot |
| `cloth.h` | includes `compat/cloth_be.h` instead of `cloth/core/cloth_collision.h`; service gated by the cloth mode; freeze mode and one-time collider report in the tick loop | custom models replace meshes, so the outfit-specific enhancement is not used |
| `direct_vmd_runtime.h` | `SetMotionMultiplier` accepts 0 (upstream floor was 0.05) | Users can disable authored displacement. |
| `animation.h`, `ghost_rig.h` | `g_beAllowMovement` leaves the game Animator and root active and reads the live anchor each frame | Players can move and turn while dancing. Foot contact and height filtering follow the moving root on slopes and stairs. |
| `direct_vmd_pose.h` | `DirectVmdMovingPlacement` cancels horizontal clip travel while keeping vertical alignment | The body, foot targets and camera use the same moving reference on both platforms. |

`compat/cloth_be.h` (not an upstream file) stubs the cloth enhancement in its
disabled state, so the playback gate stays idle, and adds the cloth mode
(game / stable / freeze) and the `[BE-CLOTH]` component report.

## Behavioural differences from EIEM (in eiem_body.cpp)

- No RVA hook fallbacks and no `SafeOff` defaults for the player controller path:
  `g_playerController` stays null; the Camera module supplies entity, Animator and
  MovementComponent (`Entity.get_movementComponent`).
- `MovementComponent.m_bipedIK` / `currentFloor` start unresolved (-1) and are only
  set from metadata. `ComputeFloorDist` is used only after the `FindFloorResult`
  field layout (bool@0, bool@1, float@8, Vector3@0x10, Vector3@0x1C) is verified.
- Windows and Android share `compat/face_player.h` and `compat/morph_map.h`.
  The original `upstream/smc_face.h` is retained for reference only.
  The avatar's `basePoseConfig` supplies the bone IDs. The neutral local
  positions and quaternions come from `Avatar.humanDescription.skeleton`,
  matched by unique transform name. Channels resolve through `morphMappingNames`
  and `morphMappingCfgs`. The player reads prepared SMC deltas when their bone
  IDs match the corresponding configuration rows. The input buffers stay
  intact. Each sample starts from neutral, including explicit zero weights.
  Unsupported clips leave the game expression alone. On release the saved
  entry pose is applied only to the same owner and rig.
- The game runs its own morph jobs with the original data. The optional
  `SkeletalMorphCore.Update` callback reapplies the current face after
  `CompleteJob`. The director also drives the face when updates are skipped.
- The worker follows the Camera module's MMD director clock; timeline jumps are
  published as EIEM seeks and loop wraps as loop cycles. EIEM's own audio and
  camera followers are no-ops (music: Music module; camera: free camera VMD).
- Not hooked: `MovementComponent.Tick`, `AnimatorMono` probes, `SetMainCharacter`,
  transform write probes.
- Squad playback (Better Endfield addition, squad access modelled on
  Endfield-Poser `game/squad.h`: `GameInstance.get_player` → `GamePlayer.squadManager`
  → `SquadManager.GetMemberBySlot`): up to four slots, one shared clock.
  Formations share the leader's stage origin. Individual placement captures
  a separate origin for each actor. Movement mode follows each live root.
- `compat/crowd_pose.inc` reads the lead dancer's solved pose once and shares it
  with nearby NPCs without allocating extra EIEM slots. The Camera module
  calibrates each body from its hips, thighs and torso and restores its local
  pose after rendering. Skeleton preparation and retargeting draw on the
  approach used by EndfieldGangnam 0.2.11.

## Updating

1. Copy the new upstream files over `upstream/`.
2. Re-apply the `BE-PATCH` hunks above (`git diff` of the previous snapshot).
3. Diff upstream `trojan.h`/`init.h` against the previous snapshot and port changes
   that touch DirectVmd into `eiem_slot.inc`.
4. If upstream adds a system header include, add it to the pre-include list at
   the top of `eiem_slot.inc` (headers must not be first included inside the
   slot namespace).

## Android / ARM64 adapter (2026-10-01)

`eiem_slot.inc` selects `compat/android_slot.inc` only on Android. The PC
runtime, including its real SEH guards, remains in the other branch. Android
does not redefine SEH as C++ exceptions and does not execute the PC's object,
array, NativeArray, or MethodInfo offset reads. Reference `init.h`, `trojan.h` and `smc_face.h`
remain uncompiled and unchanged.

This is a managed DirectVmd adapter, not a claim that the PC GhostRig/FinalIK
implementation has been ported verbatim. It shares `vmd_parser.h`,
`direct_vmd_pose.h`, `direct_vmd_source_sample.h`, source basis conversion,
semi-standard bone folding, retargeting, reach projection, toe aim and knee
direction math with PC. It keeps four independent clip/sampler/state instances.
The Android source configuration currently uses the canonical EIEM reference;
the PC source-preset/PMX configuration command interface is not wired here.

`compat/android_managed_features.inc` resolves concrete classes, fields and
method signatures through `BE_HostApiV2`. Retained objects and temporary boxes
are pinned with host GC handles. Box payloads come from host `object_unbox`;
there are no `+16`/array-data-offset substitutes. Generic list
methods are resolved by name and complete signatures on their actual managed
instances using named IL2CPP metadata exports, then invoked through the host.
Missing or ambiguous metadata closes the affected feature. `il2cpp_free`
releases names returned by `il2cpp_type_get_name`. The optional named
`il2cpp_field_set_value` export restores distinct cloth property/serialized
originals; without it, Stable refuses components requiring that restoration.

| Capability | Actual Android path and boundaries |
| --- | --- |
| Body FK, root, fingers, eyes | Worker calls shared DirectVmd sampling; main-thread `PublishClock` calls `Apply`, evaluates owned POD poses and writes Unity transforms via managed setters. `Avatar.humanDescription.skeleton` supplies neutral positions/rotations/scales; an animated entry pose is not used as a bind fallback. Missing required humanoid/Avatar metadata rejects Start. Optional missing bones are skipped. |
| Twist bones | Hierarchy/name lookup finds the PC's eight `Bip001_*Twist*` transforms. Shared signed-twist extraction and axis-angle math distribute each source twist 50/50 over its verified pair. Natural Avatar local rotations provide the bind; entry rotations are restored on Stop. Missing pairs disable that channel. |
| Leg / toe IK and knee mix | `SolveLeg` is an independent POD two-segment solve using shared reach projection and knee direction blending; toe tracks use shared `DirectVmdSolveToeAim`. It honors sampled foot IK switches. It does not call PC native FinalIK solver layouts. A host hook on named `RootMotion.dll / RootMotion.FinalIK.BipedIK.UpdateSolver` skips only the active actor's solve, identified through managed transform ancestry; other actors pass through. The hook is required so later native solves cannot overwrite the adapter's pose. |
| Game SMC expressions | The shared player reads named avatar fields and writes local positions and rotations after job completion. There are no writes to morph tables, tracker buffers or emotion flags. An unavailable binding leaves native facial animation active. |
| Cloth Game / Stable / Freeze | Game performs no takeover. Stable uses named simulate-weight/pose-ratio setters; Freeze disables the component. Both capture serialized values, public property values and enabled state, park verified non-humanoid root anchors at Avatar local poses, and restore originals. Restoration reads values back; failures retain originals and block a new session/mode change. Missing root-list/Avatar metadata closes the anchor subfeature explicitly. PC native caller-address weight guarding, process startup/LOD auditing, collider reporting and collider adjustment are not replicated. |
| Terrain | `compat/android_terrain.inc` resolves `MovementComponent.ComputeFloorDist` (seven exact argument types), with named `FindFloor` as a fallback. A verified nested value class `FindFloorResult` is allocated/pinned by the host; its unboxed payload is the managed out/ref argument. `Clear`, `IsWalkableFloor`, `get_floorNormal`, and named `isHit`/`floorDist`/`floorHit` plus `RaycastHit.m_Point` read the result. Five probes per foot feed the shared plane clustering/contact/height-filter state; root height, IK/toe targets, normals and camera terrain offset receive its output. Pause holds state; seeks reset it. No raw struct size/offset assumptions or native Grounder callbacks are used. This is the shared POD terrain solver with game floor queries, not a port of PC's native Grounder hybrid cache/height heuristics. Metadata/boxing/query failures close terrain only and report a specific reason. |
| Playback / four actors | Real file loading and shared sampling run on per-slot `std::thread` workers with condition variables and director clock publication. Unity/SMC/cloth calls stay on the game thread captured during Initialize. Stop/Start works without worker Shutdown, including background restart. Shutdown only joins workers under its process-shutdown contract. Camera/Actions pose leases remain owned by the parent integration. |

The Android and Windows adapters register the same optional SMC update
callback. They pass the two eye transforms to the shared solver so eye aim
can still follow the VMD skeletal channels.

`EiemBody::TerrainAvailable(actor)` and `TerrainUnavailableReason(actor)` expose
the actual per-actor terrain contract for the parent camera/UI status flow.
They must be queried on the game thread. A missing movement target is reported
separately from missing value-type, method, field or boxing contracts; the UI can
show the explicit reason rather than an ambiguous capability placeholder.
`TerrainMethodUnavailable` specifically reports missing ComputeFloorDist and
FindFloor signatures. This closes only terrain: the next pose uses flat body
FK/IK and the camera reference reports zero terrain offset. Query exceptions
also clear the terrain offset and expose their reason; they do not disable
body/SMC/cloth playback or fabricate a successful floor query.

### Encoding and file portability

Android uses bounded UTF-8 `fopen` and POSIX 64-bit file positioning. CP932 /
Windows-31J names use `compat/android_cp932_table.h` (9,604 double-byte entries,
generated by `compat/generate_cp932.py` from Python's CP932 codec), including
single-byte kana. Invalid names are not replaced by invented bone names.
PMX UTF-16LE decoding handles surrogate pairs explicitly; Android's 32-bit
`wchar_t` is never treated as Windows UTF-16. No iconv/JNI encoding bridge,
Bcrypt, Win32 thread/event shim, or MinHook dependency is required by this path.

### Offline verification and limits

Run from the workspace with:

```powershell
& native/modules/camera/eiem/compat/tests/run_android_tests.ps1
```

Use `-Mode Host` for the two offline executables and `-Mode Ndk` for the five
syntax checks. The default runs both when the NDK is present and reports the
NDK check as skipped if unavailable. Assertions stay enabled in the host build.

The script checks all four slots and `eiem_body.cpp` using NDK 27.2 clang++
`--target=aarch64-linux-android24 -std=c++20 -fno-char8_t -fsyntax-only`, with
warnings treated as errors. It builds/runs two native host fixtures against
owned synthetic managed objects, never loading or attaching to a game:

- Avatar neutral bind independent of an animated entry pose, facial replay
  from different expressions, zero weights, aliases, SMC replacement, entry
  pose restoration, eight twist targets,
  independent leg/toe math, Stable/Freeze numeric/enabled/root-anchor restore,
  managed-exception gating, GC pin cleanup, CP932 and UTF-16. The terrain-focused
  extension verifies boxed/out-ref queries, rejected non-walkable hits, root and
  foot height response, paused state and managed-exception capability reasons.
- All four slot TUs plus body dispatcher, asynchronous loading/sampling of
  synthetic CP932 VMD fixtures, independent displacement, seek/pause, actor-only
  FinalIK suppression and unrelated-actor pass-through, SMC evaluation,
  terrain height applied through actual body transform setters, background
  Stop/Start and worker shutdown cleanup.

The shared `compat/playback_tracks.inc` binds supported morph names before
sampling. The actor duration uses mapped skeletal and foot IK tracks plus the
enabled, usable face track. Unknown names, camera, lighting and shadow tails do
not extend this clock. A longer standalone face holds the final body pose while
its own keys continue. The director also accounts for the separate camera and
audio duration, including the configured music offset. Host cases exercise
unknown names preceding valid vowels, optional face failure, late superseded
loads, in-place movement and recovery after unavailable metadata.

Only test sources, scripts and synthetic fixtures belong in source control;
`compat/tests/.gitignore` excludes `.exe`, object files and `.build/`.
These tests establish the adapter's processing and restoration paths under the
fixture contract. They do **not** establish Android game metadata availability,
AOT generic method availability, visual/retarget equivalence to PC, SMC/cloth
job scheduling on a device, or four-actor performance. No game injection
validation or full Gradle build was performed by this EIEM worker.
