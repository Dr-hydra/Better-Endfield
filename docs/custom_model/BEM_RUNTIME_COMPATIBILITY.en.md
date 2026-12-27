# BEM runtime compatibility and troubleshooting

> **Read through ‘End of document’ before you start.**
> AI assistants reading in chunks should resume where the previous chunk ended and continue to the standalone closing marker before changing packages, adjusting settings or recommending a fix. A character can look right in details but unchanged in the world because the game selected a different resource or because just one UI/world pair failed. Turning off validation too early can hide the cause.

This guide describes how the `dev/bem-2.0` development branch handles 1.x packages. **Package format, application release and game resource versions are independent.** Check your installed build’s controls and logs. Section 12 lists the checks that still need an in-game run.

**For 2.0**, use the [authoring guide (Chinese)](BEM_V2_AUTHORING.md) to check the platform, target resource, active package and appearance. Only one package can be active for a given resource. For local assembly, compare `index.json` with `report.json`. Windows fills compact meshes and textures before delivery. A failed texture can use its original texture or material. An unresolved placeholder can cause that resource to fall back to another available path.

Start with the [Creator guide](BEM_CREATOR_GUIDE.en.md) for a first package. Use the [Format specification](BEM_FORMAT_SPEC.en.md) for fields, versions and capabilities, or the [Source mod conversion guide](BEM_SOURCE_MOD_CONVERSION.en.md) when working from an existing mod.

## 1. Start with the symptom

On Windows, leave “Skip model validation” and “Force model changes” off. On Android, leave both “skip model validation” and “force runtime changes” off. Record the game version, platform, package version, selected options, character and screen. Reproduce the issue in one location, changing one option at a time.

| What you see | Check first | See |
| --- | --- | --- |
| The package imports but nothing changes | Enabled state, conflicts and whether hot switching was active at launch | Sections 2 and 8 |
| Details look right but the title screen or world still shows the original | Compare `*_uimodel` with `*_postmodel` and identify the Android world receiver | Section 3 |
| Only clothing, hair or a weapon is unchanged | Find the component ID and first failure in the log, then check the path, bones and source material | Sections 2, 5, 6 and 11 |
| The new mesh still casts the old silhouette | Verify unique ownership of the component’s shadow proxy | Section 4 |
| Textures look blurry, colors are wrong or switching stutters | Compare dimensions, color space, mip levels and upload volume separately from mesh LOD | Sections 6 and 7 |
| A previous model remains after disabling, or one clone stays unchanged | Compare live instances, published selections, partial results and restoration logs | Sections 8 and 11 |
| An effect flickers or holds an unexpected pose | Check whether a slider and a driver write to the same vertices, and distinguish pause from stop | Section 8 |
| Hair blocks the view or faces vanish only in first person | Disable the separate camera module for comparison, then inspect skin weights and camera placement | Section 9 |

**Import, runtime binding and visual checks answer different questions.** The validator checks package structure and content. The runtime still needs matching game objects. Inspect the actual result in the target scene. A successful preview cannot establish which resource a phone or an ultimate ability uses.

When the game delivers a resource, the module registers the renderer that receives the mesh. A worker decodes data. The game thread builds meshes, binds materials and publishes the result. Where an error in geometry, a morph, a texture or a binding can be isolated, that component keeps its original or last valid state. Dependent components may also remain unchanged. A corrupt container, shared decompression failure, invalid cross-resource reference, overall budget overrun or lack of any usable changes can still prevent the load.

## 2. Component matching

### Inspect the manifest’s `target`

| Target structure | What the runtime looks for | What to check when authoring |
| --- | --- | --- |
| `world_resource` and `ui_resource` | The character’s world and detail resources, matching the original Mesh name, index count and source in the target LOD | The renderer name may differ from the Mesh name. Take `mesh_name` and `original_index_count` from the original mesh |
| `target.resources` | Resources for the active platform, checked by root, full relative receiver path, renderer type and mesh identity | Check `platforms`, `lod` and each component declaration against the [BEM 1.4 resource specification](BEM_V1_4_SPEC.md) |

A 1.5 or 1.6 package can still use the legacy character layout. The target structure determines the route. The current format keeps `target.platform` at `windows-x64`. Explicit resources declare platform support in each resource’s `platforms` array.

- **Windows** selects `windows-x64` resources. **Android** prefers `android-arm64`. Only when the entire package has no Android candidates does it try the Windows resources. A partial Android list does not pull in the remaining Windows entries individually. Transcoding textures leaves these declarations unchanged.
- **Conflicts** depend on the resource roots selected for the platform. Two legacy packages for the same character, two packages using the same resource root on that platform, or duplicate package IDs conflict. An independent weapon and a character can coexist with distinct IDs and non-overlapping roots. If you see `Conflicting enabled package`, review all enabled entries and keep the intended combination.
- **Resource identity** starts with a delivered `GameObject`. A Sprite or Texture2D with the same name is ignored. A skinned ultimate uses the bones and materials of its own prefab. A static weapon uses a `MeshRenderer` with a unique `MeshFilter` on the same object. It needs no dummy bones.
- **Duplicate names and game updates.** If several legacy slots share the same native Mesh object and exactly one receiver path ends in the full Mesh name, that slot can be identified. On an explicit target, the native index count can change if the resource, full path, type and Mesh name still match. A changed count must be readable, positive and represent complete triangles. Keep the replacement’s index count out of the original-count field.

### Only older packages break after a game update

The runtime ignores `root_offset` and `visual_root_offset` on 1.5 packages and still reads their other features. To preserve placement, adjust the skeleton root in the [1.6 target rest pose](BEM_V1_6_SPEC.md#61-校准角色整体离地高度).

`game_baseline` identifies the game resources used to author the package. Check `windows-x64`, `android-arm64` and `hotfix` together, then verify the live receiver. A missing or unreadable baseline follows the current path. An unrecognized baseline selects no historical repair. Repairs only affect the live binding and leave the package intact.

| Registered case | Windows / Android / hotfix | Additional runtime evidence |
| --- | --- | --- |
| Snowshine’s old bone-slot order, Windows only | `1.5.3 / 1.5.3 / 0` | Original slot path, Mesh and 87 bones with their bindposes |
| Si’s slots before the merge | `1.6.3 / 1.6.4 / 0` | Specific paths, shared original Mesh and geometry |

Backfill a baseline only when you know the original source. Inserting the current client version into an old package can prevent a valid repair from matching. Android’s matching of the same slot across LODs is a platform adaptation that needs no historical label.

## 3. LOD

Distinguish character details, world, weapon and ultimate resources. The title screen usually uses `*_postmodel` too. Keep character, appearance and camera distance consistent when comparing results.

| Where to look | Windows | Android |
| --- | --- | --- |
| Legacy character details | UI LOD0 | UI LOD0 can also supply original meshes, materials and bones to the legacy World binding path |
| Legacy world character | World LOD0 | World has no LOD0. It uses LOD1 receivers and the world skeleton |
| Explicit target | LOD0 declarations | Sources come from the declared resource itself. Exact paths are tried first, then compatible LODs of that slot when needed |

**Windows** locks LOD0 when you first enable a model, using `EnableForceLOD0`, `QualitySettings.maximumLODLevel=0` and crowd LOD distance adjustments. The lock lasts until you exit the game, even if you switch models or disable them all. The standalone high-detail LOD setting applies until the first model is enabled in each session. For `LOD prerequisite unavailable`, check the application build against the game version first.

**Android** uses the existing `lod_pipeline` bias by default, including for explicit targets. Once you enable a model, the bias remains in effect until you exit the game, even if you disable all models. The `EnableForceLOD0` method requests the highest available detail and leaves the game’s `QualitySettings.maximumLODLevel` unchanged. Explicit resources use their own bone indices. When a slot requires a sibling LOD, the runtime prefers the highest-detail verifiable match. A tie at that level leaves the slot unchanged.

### Checking on-device assembly for BEM 2.0 on Android

Install the BEM or ZIP with its model, rig and assembly plan. The LSPosed module builds a private copy of the current game template when the game requests that resource. It leaves the game installation unchanged. The game can request World and UI in either order. Enabling a package records the selection without creating instances of characters the game has yet to load.

- `BEM 2.0 local runtime prefab prepared` confirms in-memory assembly on the device. A World-only cloth group normally gives `nativeCloth=0` in UI.
- `BEM 2.0 native structure with runtime geometry` denotes a preassembled structure. To test portable assembly, use a package without a `bundle` entry.
- `BEM local cloth attached` reports a group on the template. Developer diagnostics log solver status and relative motion on the live instance under `BEM local cloth instance`. Check `running`, `skip_writing` and culling before assessing the visual result.
- `EntityRenderHelper.persistentAddictiveMaterials layout differs` identifies a known game field mismatch. Rebuild from a current native snapshot for that platform or use the portable package. Disabling model validation cannot repair a serialized object layout.

### Details work but the Android world model does not

**Check the delivery path first.** A 2.0 character may provide a rig for one root only. Older packages also try independent World assembly by default. Enter the world without opening details first. Check World bone paths, `bind_space`, materials and mobile shadows. Do not carry its bone indices over to UI. The UI donor procedure below applies to 1.x characters using compatibility mode or the legacy binding fallback.

1. For a legacy package, verify that UI LOD0 builds with the same selection. The runtime first checks verified UI-to-world entries for the current resource snapshot. A confirmed `_8` or `_20` Mesh suffix can work with validation on.
2. Without a verified entry, a common mapping is `Mesh_all/lod0/X_lod0` to `Mesh_all/lod1/X_lod1`. Check the actual renderer paths and Mesh names. Some LOD1 directories still have an `_lod0` leaf. Replacing digits alone can produce the wrong pair.
3. Compare mesh space and bone paths relative to each root. If a path is missing, the runtime can check declared aliases under the same parent. Resolve any ambiguity among otherwise valid candidates.
4. Publication groups each UI/world component pair. A failed pair retains its current state while independent pairs can proceed. With a 1.6 package skeleton, check both palettes and bindposes separately.

## 4. Shadows

If the new mesh casts the old silhouette, check which visible component owns the shadow proxy. Verified proxies and their visible mesh are committed and restored under the same component ID.

- Legacy Android world models use the original LOD1 Mesh and the local `Shadow_Proxy/SP_Mobile/*` path. Explicit resources require a shared original Mesh or `shadowProxyMesh` reference, the same renderer type and matching mesh space. Skinned meshes also require identical bone objects in the same order. The check includes unselected renderers within that resource.
- With verified ownership, a replacement can take over casting, and hiding a component disables its corresponding proxy. Returning to `keep` restores only proxies with a saved original and verified ownership. Ambiguity, unreadable state or missing methods leave the affected projection untouched. Other verified mappings and independently valid geometry and materials can still apply.
- Windows uses `SP_Desktop`. If shadow takeover is skipped, inspect the desktop path and skeleton. Leave desktop proxies alone when diagnosing a mobile shadow issue.

## 5. Geometry, skinning and package skeletons

| Symptom | What to compare |
| --- | --- |
| One mesh stays unchanged | Divide each vertex stream’s byte length by its `stride`. All streams should yield the same whole vertex count. The runtime can accept extra complete vertices. Write the actual count on re-export and check indices, draw ranges and morph records |
| Dark surfaces or broken normals | Check vertex attributes, streams and strides. The new Mesh uses the package declaration and the author’s normals and tangents. Compare with a package that keeps only the original normal map unchanged |
| Stretched seams or clothing following the wrong bone | Check palette order, relative paths, aliases and mesh space. When borrowing across components, pair the original renderer’s bones with the original Mesh’s bindposes |
| Looks right at rest but deforms in motion | Check each vertex’s active influences and the native layout. On Windows, a native field with capacity for 1, 2 or 4 influences must be able to represent the replacement |
| Only one form or clone breaks | Compare the actual resource ID, bone paths on that instance and the corresponding bindposes. Avoid carrying detail-model bone indices straight into a world or ultimate resource |

**Weights.** Remove invalid influences and normalize before export. Each vertex needs at least one active influence. Weights should be finite and nonnegative with a positive sum. With normal validation, the worker normalizes supported weights and ignores placeholder indices in zero-weight lanes. An active weight referencing a bone outside the palette still fails. Static meshes skip skinning.

**Bindposes.** Without a package skeleton, the original mesh supplies bindposes. For a 1.6 package with its own skeleton, check the native source pose, target pose and each component’s per-resource `bind_space` separately. Each palette entry has a matrix of 16 floating-point values. If the log reports pending PlayerLoop phase confirmation during loading, let the game run a few frames. For a persistent failure, check source nodes, target paths, prop offsets and the callback before skinning. See the [BEM 1.6 skeleton specification](BEM_V1_6_SPEC.md).

**Floating or sinking character.** In a 1.6 project check the target root’s local translation and driver alongside the mesh vertices and bind poses. Compare feet and sockets across A → B → A to detect drift. If only a prop is displaced, check `target.prop_offsets` for that resource.

## 6. Materials and textures

### Verify the selected slot first

| Operation | Runtime behavior | Common pitfall |
| --- | --- | --- |
| `replace` | Each draw copies its specified source material, inherits the shader, keywords and numeric settings, then applies textures and properties | Two slots with the same material name can still use different texture objects |
| `keep` | Keeps the original mesh and changes selected slots on material copies | Legacy `material_overrides` can replace textures alone. Keep this separate from 1.5 draw property overrides |
| `hide` | Disables the renderer while keeping the original mesh | Shadow proxies require their own ownership check, as described in section 4 |

Texture lookup uses `original_name` on the chosen material. Multiple properties pointing to one object are replaced together. For distinct objects with the same name, compare the donor material and actual property IDs first. Texture slots in 1.2 and later organize candidates. Each slot still needs one original texture name. Declaring a slot cannot resolve two different objects sharing that name within the same material.

### Only one color option fails on Android

Legacy UI and world meshes may have different material counts. The world can reuse geometry and material data prepared for the UI, then apply the world receiver’s skeleton and material handling. A `keep` override checks equal material names or a supported `M_actor_X` and `M_actor_lod_X` correspondence.

- If a UI slot was trimmed from a nonempty world material table, only that slot is skipped. `Android platform-trimmed keep slot skipped` reports `slot`, `worldSlots` and `uiSlots`.
- If the UI lacks the slot too, or the world material table is unavailable, inspect the component’s source. Explicit resources use their own material tables.
- In an earlier device test, `chr_0003_endminf` hair had two material slots in details and one in the Android world. With `hair_color=white`, slot 1 was skipped while slot 0 still changed color. Check other characters against their own game objects.

### Blurry textures or incorrect colors

1. Use Renderer details in the [scene probe](MODEL_SCENE_PROBE.md) to locate the displayed renderer. Compare texture names, dimensions and `graphics_format` by material slot and `property_id`. A preview thumbnail cannot establish in-game resolution.
2. Compare `filter`, `aniso`, `mip_bias` and `loaded_mip`. The runtime copies the original sampler settings, uses the package’s `srgb` value and uploads the supplied mip levels without regenerating or dropping them. For newly created multi-level BEM textures, it attempts to set and read back `ignoreMipmapLimit`. If the method is unavailable, the full data is still uploaded. Check residency separately.
3. Distinguish format changes from resizing. Common Windows formats are BC1, BC3, BC4, BC5, BC7, RGBA32 and R8. Android import checks device support and keeps supported formats. Unsupported BC data goes to ASTC 4×4 when available, otherwise RGBA32. If the device reports no ASTC support, existing ASTC textures also expand to full-size RGBA32. A failed capability probe keeps the original format and suggests manual conversion. The game checks the current graphics backend too.
4. Conversion preserves dimensions and every mip level. Recompression can change pixel detail. Check size warnings on the device. R8 uses linear color space. Declare `semantic` as `normal` and set `normal_encoding` on normal maps. XY conversion reconstructs Z. Confirm the encoding before applying manual normal repair.

### Materials and sliders from 1.5 onward

- Draw `material_overrides` affect material copies. Regular overrides apply floats, colors, vectors, keyword disables and keyword enables in that order. Check capability declarations for `render_queue` or `shader_passes`. If an override has no visible effect, verify the active shader and property name first.
- `material_parameter_bindings` applies slider values to properties on specific draws. A driver can temporarily take control. After stopping it, check for the current slider value, static override or lower binding endpoint. Declare a static override when a particular keyword state must be preserved.

## 7. Loading cost and memory

**Estimate upload volume before reading memory graphs.** Package compression ratios cannot predict VRAM use. These per-texture estimates use square textures, complete mip chains and each format’s block size. They exclude driver overhead, materials, geometry and old resources that coexist with replacements during a switch.

| Dimensions | RGBA32 | BC7 / ASTC 4×4 | ASTC 6×6 |
| --- | --- | --- | --- |
| 2048² | 21.3 MiB | 5.3 MiB | 2.4 MiB |
| 4096² | 85.3 MiB | 21.3 MiB | 9.5 MiB |
| 8192² | 341.3 MiB | 85.3 MiB | 38.0 MiB |

Seven 8K BC7 textures need 448 MiB for the top level alone or about 597 MiB with full mip chains. At the same dimensions, mobile RGBA32 uploads use about four times the BC7 volume. Remove unused textures and check duplicate references and material slots before deciding whether to author a separate mobile set.

With normal validation, selected-content budgets are 512 MiB for 1.0, 768 MiB for 1.1 and 1536 MiB for 1.2–1.6. The runtime texture mask holds up to 64 texture bindings per selection. Component counts are independent. Material slots and draws are checked against actual arrays. More than 256 draws alone does not invalidate a component. Authoring tools apply additional format checks described in the [Format specification](BEM_FORMAT_SPEC.en.md).

### Upload in batches

This setting defaults to off. Enable it to reduce memory pressure. In older profiles, `fast_loading=true` turns batching off and `fast_loading=false` turns it on.

| Setting | Shared upload budget across characters | Accumulated texture uploads before a render sync request | When to compare |
| --- | --- | --- | --- |
| On | 32 MiB per frame | About 4 MiB | Start here to measure peaks on systems with limited RAM or VRAM |
| Off, default | 128 MiB per frame | About 128 MiB | Test shorter waits when more RAM and VRAM are available |

Both settings preserve texture dimensions and mip levels. One `Apply` submits the entire texture. An oversized texture can use an exclusive submission, followed by slower admission of new uploads. During early startup, a stalled frame callback or incomplete clone coverage, the runtime may deliver synchronously while still requesting synchronization by accumulated upload size. A sync request cannot confirm that VRAM has been freed.

The frame budget applies to frame-sliced jobs. Windows fills 2.0 compact templates synchronously at delivery. With batching on, the next texture is decoded only after the previous upload releases its decoded bytes. Roots can reuse a live texture when its payload and sampler match.

### Memory rises after repeated switches

Textures are decompressed on demand. Readable CPU copies are released after upload. Repeated references can share one upload, and compatible textures still in use can be reused by other instances. Expired CPU cache entries are evicted automatically. Original meshes required for restoration and assets still referenced by clones may remain live.

“Release retired model resources” is experimental and defaults to off. Restart the game after changing it. When switching or removing models retires assets, this option requests Unity’s `Resources.UnloadUnusedAssets` during an idle phase. The engine decides what it can free. If original assets cannot be protected or an engine method is unavailable, cleanup may be deferred or left to normal engine behavior.

Keep the scene, camera, team and quality settings fixed. Record memory after first load, A → B → A, disabling the package and an idle period. Repeat after changing only one loading or cleanup setting. Probe readings for CPU caches and global textures help reveal trends. Use platform memory tools to measure process VRAM peaks and recovery.

## 8. Selection timing and hot switching

### Compatibility mode for BEM 1.x

**Install BEM 1.0–1.6 packages directly.** The global setting is available in Appearance → Settings on Windows, Third-party models on Android and the in-game overlay. It defaults to off. Native BEM 2.0 packages keep their own delivery path.

- **Off** lets Windows reuse a matching compact Prefab cache for the selected appearance and resource. Without a usable cache, both platforms try to bind the old package to an inactive copy of the native template in memory. The game creates the live instances from this copy. A failed resource can use the original binding path independently.
- **On** routes legacy packages through the previous runtime. Compare the same appearance and slider values when diagnosing materials, bones or mobile World and UI differences. Files, package IDs, parameters and existing caches are preserved. Validation and force apply remain independent controls.

If hot switching was active at launch, changing this setting refreshes affected legacy packages. Otherwise it applies at the next launch. Switching runtimes preserves the package format and its existing physics capabilities.

### Run a round trip in the game

1. On Windows, turn on “Hot swapping” under Appearance → Settings → Experimental. On Android, turn on “Experimental: model hot switch” under Third-party models. Restart the game once. You can do this with an empty library. Hot switching defaults to off. You can still install, update and remove packages during play with it off, but selection changes normally apply at the next launch.
2. Keep the target character on screen. New Windows packages start disabled, so enable the package manually. New Android packages start enabled. Check which conflicting packages were disabled during import. When updating a package, also check whether its previous options still exist.
3. With normal validation, test original → A → B → A → original and re-enable the package. Apply a new slider value if available. The character component reloads the world model. The previous result can remain visible during preparation. An open details page may keep its old instance. Reopen the page to check the new hierarchy.
4. Compare details and the world. If you make another selection during a switch, use the latest confirmed configuration for comparison. When an original mesh or material cannot be restored, save the relevant logs before re-entering the scene or restarting the game.

**Did a specific character switch?** Enable the [developer scene probe](MODEL_SCENE_PROBE.md), restart the game and export Full diagnostics before and after the change. The Windows default is `Ctrl+Shift+F9`. Android also offers export in the in-game model panel. Compare `resource` and `instance_id` first, then `selection_current`, `partial` and `building`. A newly published selection can still retain earlier results for individual parts.

### Only a clone or NPC stays unchanged

Keep the original resource name. Both platforms recognize `(Clone)` and a trailing `#number` by default. You do not need a package per clone. Names locate a resource. Binding still requires a verifiable source, mesh and local bones. A complete clone can keep its private materials and reuse uploaded assets. An unknown Mesh, lost original data or a missing or ambiguous bone can leave an instance on its previous state.

An NPC outside the team may reuse the same world model under a unique `*_postmodel` child of the wrapper prefab. Check the child’s `Mesh_all` branch and full receiver paths. Avoid guessing from the NPC name or changing weapon and ultimate roots to fit this wrapper. An earlier Android test verified this layout with an aglina NPC outside the team. Check other characters individually.

### Motion does not play, pause holds a pose or a morph flickers

From 1.5 onward, the runtime reads `drivers` in the manifest. A neighboring `.anim.json` file is ignored. Each platform runs one driver host. An existing valid owner is retained. When a new owner is needed, the first enabled package with loadable drivers wins. If several packages carry drivers, try the target package alone and look for `[AnimDriver] Owner loaded`.

| Action or symptom | Behavior and checks |
| --- | --- |
| Start, pause, stop | Both in-game panels provide playback and speed controls. `playing` advances, `paused` holds the current sample, `finished` holds the end of a one-shot and `stopped` releases control. Choose stop to reset |
| Timing | `loop` repeats and `once` holds the end. For positive frequency and speed, the ideal period is `1 / (base_frequency × speed_multiplier)` seconds. Each frame advances by at most 0.1 seconds of elapsed time, so stalls can affect duration |
| Configuration and shortcuts | Panel changes last for the session. On Windows, set per-controller shortcuts in the manager. The running model overlay process toggles start and stop while the game has focus, even with the panel hidden. The compatibility setting `drivers=cape_open:play` in `[Mod.*]` is reapplied when the configuration text changes |
| Material does not change | Check `component`, `material_slot`, property names and keywords. A missing target can cause a binding to be skipped. Without a static override, stopping normally disables the keyword |
| Residual pose or flicker | A cape slider and a clock driver could both control `cape_open`. Give each vertex set one control method or use disjoint vertex ranges. Stop the driver before testing the slider |
| Platform differences | Morph positions use the loaded base plus interpolated offsets. Windows supports a full position channel or changed byte ranges. Android uses the position channel. Both leave the normal, UV and bone streams intact |
| Motion plays without sound | If the package declares `sound`, check the `[driver-audio]` log and referenced payload. Audio preparation runs independently of the driver clock, so motion can advance before sound is ready |

## 9. First-person compatibility

First person comes from a **separate E Mod Loader module**. Disable first person and compare the same character’s silhouette, motion and materials in the normal view. If faces are missing in third person too, check the visible BEM components and skinning first.

For a first-person-only problem, inspect hair, earrings and head vertices for unintended neck or clothing weights, and the body for unintended head weights. On mixed meshes, inspect every nonzero influence along seams. After large proportion changes, check the camera anchor and near clipping distance. Exact hiding rules depend on the installed standalone module version.

## 10. Using the two creator switches

Leave both off for normal switching and release checks. They are independent. Either can hide an error, cause incorrect rendering or crash the game.

| Setting | When to try it briefly | How to read the result |
| --- | --- | --- |
| Skip model validation `skip_validation` | Compatibility checks, declarations, original counts, bone names, influence counts or texture matching | Relaxes selected checks. Legacy Android matching can also try bounded suffixes in the same resource and LOD. Missing textures may retain the original and duplicate names can affect multiple objects |
| Force model changes `force_apply` | Preparation finishes but writes or readback fail | Attempts prepared bindings, tolerates some readback differences and skips normal rollback on publication failure. Package validation remains a separate setting |

With validation disabled, the native loader temporarily clamps draw material overrides to `−128…128` for floats, `0…8` for color channels and `−65,536…65,536` for vector components. The source values are unchanged. Inspect the project to see the original values.

An invalid container, missing data or an unidentifiable proxy cannot supply a reliable binding. Change one switch at a time, record the first log difference and retest with the switch off. Both controls and batched uploads can update during play when hot switching is active. Changing hot switching, changing experimental cleanup and enabling the probe for the first time require a game restart.

## 11. Log rejection reference

The default Windows log is `%LOCALAPPDATA%\BetterEndfieldNext\logs\BetterEndfieldNext.log`. On Android, filter Logcat by the `BetterEndfieldNext` tag for native messages and check framework module logs for import and configuration delivery. Note the time before reproducing. Search for the resource name or package ID, then work back to the first specific cause for that operation.

The tables use searchable message fragments. The number following `C` is a component ID. `Model Ready committed` records one successful frame-sliced publication. Check nearby lines for retained components, cancellations and restoration failures.

### File, version and selection

| Message fragment | Meaning | Next step |
| --- | --- | --- |
| `Refused non-BEMv1 package` | Invalid configured filename or extension | Reimport a valid `.bem` or supported ZIP through the manager |
| `Package refused` / `Hot switch configuration rejected` | Package or configuration read failed | Read the rest of that line, verify the installed file and save the selection again |
| `Conflicting enabled package` | Duplicate ID, legacy character or resource root | Enable the intended combination and inspect the selected platform resources |
| `Appearance removed` / `Parameters removed or invalid` | A saved option changed or disappeared | Select the appearance again and apply the parameters |
| `Only BEM 1.0 through 1.6 packages are supported` | Invalid header or format version | Check the reader and exporter versions and repack |
| `Invalid BEM file size` / `Trailing or missing BEM bytes` / `Invalid payload extent/codec/budget` | Truncation, invalid ranges or codec | Download or export again and verify complete decompression |
| `Unsupported required capability` / `capability mismatch` | Missing, unknown or incompatible capability | Check `required_capabilities` against the fields used |
| `Unsupported target platform` / `Package has no resource for` | Target or resource platform mismatch | Check `target.platform` and each resource’s `platforms` separately |
| `Target has multiple selected operations` / `Target has no selected operation` / `Unreachable option combination` | The options do not resolve to one operation | Reproduce the selection and check `component_rules` and `selection_constraints` |

### Geometry, skeletons and resource budgets

| Message fragment | Meaning | Next step |
| --- | --- | --- |
| `Selected appearance exceeds decoded payload budget` / `Appearance exceeds runtime memory budget` | The selection exceeds its decoded or resident budget | Measure selected textures and geometry, then remove redundant data |
| `texture bindings` | Too many active texture references | Inspect textures referenced by draws and `keep` slots |
| `Vertex stream counts disagree` / `Draw exceeds index buffer` / `Index outside vertex buffer` | Stream counts disagree or ranges exceed the buffer | Check byte length, stride and count for each stream, then draw offsets and lengths |
| `Unsupported skin layout` / `Declaration/stride or skin indices differ` | Skin stream disagrees with its declaration | Check the format’s skin layout, attribute order and index types |
| `Skin index outside palette` / `Invalid skin weight` / `No active skin weights` | Invalid palette index or weight | Check active bone lanes and each vertex’s weight sum |
| `Generic model donor is missing/ambiguous` | Missing or ambiguous original component | Compare the unmodified path, Mesh, type and index count |
| `Merged palette donor missing or mesh spaces differ` / `bindpose palette too small` | Missing bone source or insufficient bindposes | Check source mesh space, bone order and bindpose count |
| `source native skin field cannot represent replacement influences` | Active influences exceed native capacity | Reduce nonzero influences on affected vertices and normalize |
| `BEM 1.6 skeleton resource key missing` / `BEM 1.6 cannot bind animated pose` | Skeleton resource key or node mapping did not match | Check the 1.6 skeleton by logged resource ID and node path |

### Materials, textures and shadows

| Message fragment | Meaning | Next step |
| --- | --- | --- |
| `Unsupported texture format` / `R8 texture must be linear` / `Invalid texture dimensions` | Invalid format, color space or dimensions | Check dimensions, mip count, block format and `srgb` |
| `Texture slot candidates must replace one original texture` | Candidates in one slot target different originals | Split the slot by original texture |
| `Texture name pin missing` / `Ambiguous v25 texture name pin` / `Duplicate texture slot assignment` | Missing target, distinct objects with the same name or duplicate writes | Check `original_name`, the donor material and property IDs, then remove duplicate assignments |
| `Texture format unsupported by game backend` / `texture format unsupported t=` | The active backend cannot use this format | Check the import capability report and convert manually on mobile if needed |
| `Texture2D.ignoreMipmapLimit unavailable` | Per-texture exemption from the global mip limit was unconfirmed | Compare dimensions and resident mips up close before concluding the texture was resized |
| `Android platform-trimmed keep slot skipped` | A UI slot is absent from the Android world | If other slots work, check whether that world mesh needs the override |
| `Explicit Android shadow projection retained` / `Android retained native projection` / `Windows shadow takeover skipped` | A shadow handoff was skipped | Check proxy ownership in section 4 and verify geometry independently |

### Game delivery and restoration

| Message fragment | Meaning | Next step |
| --- | --- | --- |
| `Android world adapter refused` / `Android world retains original binding for C` | A UI/world pair could not be prepared | Use the reason and component ID to check resources, bind space and material slots |
| `Android world bone path missing` / `Android world bone name differs from package` | World bone path or alias mismatch | Check the complete path and aliases under the actual parent |
| `LOD prerequisite unavailable` | The Windows LOD0 prerequisite was unavailable | Verify application and game compatibility and save startup logs |
| `Model Job failed` / `Resource preparation failed` | A build stage failed | Read `phase`, `component`, `reason` and adjacent messages, then check fallback results |
| `BEM legacy runtime prefab prepared` / `Private prefab unavailable` | A legacy template was prepared in memory or a resource needs direct binding | Check World and UI separately by `resource` and compare compatibility mode |
| `Hot switch owner load source` / `Hot switch owner prefab source unconfirmed` | Source and instance for a world reload, or missing evidence of the source | Compare `instanceId` and `newRootId` with the probe. A changed instance ID alone cannot confirm the appearance |
| `Model component retained after unsuccessful publication C` / `Keeping previous renderer` | A specific part kept its previous state | Trace the first error by component and path and check other parts separately |
| `Model stale Job cancelled` | Target expired or the selection changed | This can be normal during rapid changes. Check publication of the final selection |
| `Hot switch discovery refused` / `Experimental clone refused` | Unverified live object or clone source | Compare instance, original mesh and current root. Save `reason` |
| `Hot switch Original Mesh unavailable` / `Hot switch Original materials unavailable` | Restoration data is unavailable | Save logs and captures first, then reload the scene or restart |
| `[RetiredResourceCleanup] deferred` / `native sweep unavailable` | Active cleanup deferred or unavailable | Check for live instances and measure again after an idle period |

## 12. Before distribution

Earlier builds have in-game observations for weapons, ultimates, Windows hot switching and selected Android characters and drivers. Offline regressions in this branch can check matching, partial publication, cancellation, restoration and probe output. Verify visuals, responsiveness and VRAM recovery on the intended device with the actual package and current game version.

- [ ] Reimport the final distribution file with normal validation and check defaults, boundary values and conflicts.
- [ ] On each target platform, inspect details, team, world and the actual weapon, ultimate or other declared resources. Check near and far views, shadows and motion.
- [ ] Test first enable, update, A → B → A, disable and removal. Check for unexpected remnants.
- [ ] Compare captures before and after switching and after an idle period. Record app, game and package versions and label unverified platforms.

**End of document**
