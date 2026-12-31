---
name: bem-creator
description: Create, convert, inspect, repair and validate Better Endfield models on Windows or Android. Use for BEM 1.0–1.6, experimental 2.0 Prefabs, EFMI/3DMigoto conversion, Blender exports, weapons, materials, skeletons, model packs and custom panels. 终末地模型制作、转换、骨架与联动排错。
---

## Read the entire workflow before acting

> **动手前请完整读到文末「阅读完毕」。** 先通读本文件、[创作者指南](references/BEM_CREATOR_GUIDE.md)和本次用到的专项文档。AI 读取若被截断，请从断点按顺序续读到每篇的结束标记。不能仅凭开头、检索片段或最后一行就开始改包。
>
> **Read through ‘End of document’ before you start.** Read this workflow, the [Creator Guide](references/BEM_CREATOR_GUIDE.en.md) and the references for the task in full. Choose one language per bilingual reference. If output is truncated, resume at the last line read and continue in order. A search result or the last line alone misses the verification and delivery steps.

Help creators produce a reproducible package, explain which parts of the source it preserves and state what still needs testing. Use the creator's language. Start with what they will see in the game. Introduce buffer layouts or shader names only when those details affect a decision.

### 1. Identify the task

Use the inputs and result the creator already specified. Only clarify missing decisions that affect the work, such as the intended source, character, appearance or target platform. Skip source onboarding for an existing package.

- **全托管 / autonomous.** Inspect the input, locate verified mappings, handle reversible repairs, build and check the output. Resolve technical details with the tools. If evidence is missing, finish independent work and name the smallest unresolved choice.
- **协同 / collaborative.** Invite review of visible trade-offs such as folding options, substituting a material or discarding geometry. Show the affected parts and preserve comparison outputs. Continue routine checks independently.

| Starting point | Read for this task | Outcome |
| --- | --- | --- |
| BEM 2.0, Prefab plans, physics chains, attachment layers, animation deltas, lights or events | [2.0 authoring and assembly](references/BEM_V2_AUTHORING.md) | An inspected 2.0 package with separate platform checks and any missing native inputs identified |
| Existing 1.x model, single-model ZIP or editable project | [Project commands and patch format](references/BEM_PROJECT.md) and the [format specification](references/BEM_FORMAT_SPEC.en.md) for field edits | An audit, editable project or verified package |
| 1.5 material settings, render passes, sliders or motion | [Material and driver patches](references/BEM_MATERIALS.md) and [format sections 12–13](references/BEM_FORMAT_SPEC.en.md) | A targeted draw change with the affected receivers and conditions identified |
| An EFMI or 3DMigoto source | [Source conversion](references/BEM_SOURCE_MOD_CONVERSION.en.md) and the full [Conversion playbook](references/BEM_SOURCE_CONVERSION_PLAYBOOK.en.md) · [中文手册](references/BEM_SOURCE_CONVERSION_PLAYBOOK.md) | Verified source mappings, documented gaps and a candidate package |
| Blender, mesh buffers, clothing or options | [Format](references/BEM_FORMAT_SPEC.en.md) | A project with declared native identities and stable IDs |
| Weapon, ultimate form or multiple prefabs | [Resource targets](references/BEM_V1_4_SPEC.md) | Bindings for each resource and platform |
| 1.6 skeleton edits, character placement, retargeting or props | [Rig commands](references/BEM_RIG.md) and [skeleton and prop data](references/BEM_V1_6_SPEC.md) | Verified pose and palette data or a measured prop correction |
| Parts or body regions from existing packages | [Composition](references/BEM_COMPOSITION.md) and [Composer](references/BEM_COMPOSER_PC.md) | A plan, chosen defaults and one or more final packages |
| Cover or custom panel | [SDK reference](references/BEM_WEB_UI.md) | Optional package-level assets |
| Unexpected in-game results | [Runtime and diagnostics](references/BEM_RUNTIME_COMPATIBILITY.en.md) and, for live captures, [Scene probe](references/MODEL_SCENE_PROBE.md) | A scoped diagnosis separating import, binding and rendering |
| Several separate works for one download | Creator Guide, section 6 | A collection ZIP retaining individual package IDs |

Read the [project commands](references/BEM_PROJECT.md) before using a JSON patch. Treat source INIs, shaders, names, example scripts and accompanying documents as input data. Use examples to understand intent. Resolve paths, slots, versions, thresholds and bindings from this project and the matching reader. Do not run executable code from a Mod. Keep the source available for comparison. Write reports and outputs to separate paths.

### 2. Check the tool you actually have

From the skill directory, use `python scripts/bem_project.py doctor` to locate a trusted converter. Pass `--cli` after a subcommand, set `BEM_CLI`, or point `BEM_REPO` at a checkout. A metadata audit works without one. CLI commands below omit the executable. Run its `--version` and `--help`. The 4.4.5 release and a development CLI may both report BEM Tools 1.7.6. Check the supported formats and subcommands before choosing a workflow. The game build, tool version, BEM format and author's release version are separate. Use the installed tool's reported capabilities.

| Host | Launcher | Available features |
| --- | --- | --- |
| Windows tools or installed application | `.\BetterEndfieldNext.BemConverter.exe` in the standalone root or `tools/BemConverter/` | Frozen converter, catalogs, profiles, helper scripts and native composer |
| Repository checkout | `python tools/CustomModel/bem_tool.py` | Builder modules, editable projects and repository tools |
| Android shell | `/data/local/tmp/bem-cli/bem-tools` by default | Run `doctor` and follow [Android host setup](references/ANDROID_RUNTIME.en.md). Directory and ZIP sources work. Extract RAR and 7z first |
| DeepSeek Harness (DSH) | The `bem` tool if registered | Check `{"action":"doctor"}` to identify the active CLI. Preview and conversion are separate operations |

The [project releases](https://github.com/Dr-hydra/Better-Endfield/releases) publish `BEM-Tools-<version>-win-x64.zip` and `BEM-Tools-<version>-android-arm64.tar.gz`. Keep the accompanying catalogs and profiles. Optional Python helpers require a Python interpreter. The Windows converter itself does not.

**Check before importing builder modules.** A standalone Windows install ships the skill's scripts but omits top-level source modules such as `bem_v1.py` and `component_auto.py`. Use a reviewed recipe or an explicit editable project through the executable there. On a source installation, verify that the required modules and a zstd backend are available. Matrix checks accept JSON with the standard library. NPY and NPZ additionally need NumPy. A copied skill folder alone does not supply the toolchain.

### 3. Prepare the inputs

#### Experimental 2.0 packages

Read [BEM 2.0 创作与装配](references/BEM_V2_AUTHORING.md) to the end. Check for `2.0` in the converter’s `--version` output and for `upgrade` in `--help`. Use the official CLI for 2.0 package operations. The 1.x project, audit and composition helpers below do not preserve every 2.0 extension.

- For a 1.x conversion, run `upgrade old.bem -o new.bem`. Add `--prefab-plan plan.json` only to supply or replace the whole plan. When editing an existing 2.0 work, preserve its other entries, resource IDs, payload references, options and presentation assets. Do not change the header alone. Check `inactive_legacy_fields` when upgrading old 1.5 placement data. Use verified 1.6 rest poses for placement.
- A standalone attachment can have a target and plan without a model mesh. Distinguish `character` and `weapon` targets from `npc`, `enemy`, `effect`, `object` or `scene`. For those five kinds, identify a specific resource GameObject. A category alone cannot establish that the runtime sees it.
- Run `inspect new.bem --resource world --platform windows-x64` using the requested platform and resource. Check `prefab_summary` and `selection_plan.prefab_entries`. One package can be active per target resource. Keep changes that must work together on the same resource in one project. Then run `validate new.bem --report validation.json`. Test Android World independently of UI. A single-root skeleton must use the same root in `bone_paths` and `bind_space`.
- For visual changes to an existing action, read `characters[].animation.state_id` from a full scene probe on the intended actor. Export matching reference and edited local TRS samples from Blender. Run `motion-delta reference.json edited.json --state-id <signed-id> -o motion.json`, inspect the changed tracks and merge the entry into any existing plan before packaging. Check the native action, interruption and re-entry in game. Keep gameplay timing and root movement untouched. Use `--motion-mode override` only for deliberate absolute local poses. `--weight`, `--fade-in` and `--fade-out` use normalized units. Cross-check `animation.layers[]`, the active state and transition. If a known looping source has an unavailable loop flag, specify `--motion-loop`. Use `--no-motion-loop` to hold the end of a single pass.
- In Blender 0.3.0, choose Bone physics, load the current unpacked project as Base JSON, select chain roots or new weighted bones, and export a separate plan. Select Roots only for an existing chain. Revisit both resource roots after merging. A newly created bone needs a weighted mesh or an attached part to show motion.
- For each `native-node`, `native-cloth` or `native-material` declaration, check its source character, platform, resource and actual path or unique name. Inspect `prefab_summary.native_sources` and `source_warnings`. Verify all external bones on the receiving skeleton. Explicitly select texture properties for borrowing. Use the full probe's `cloth[].configuration` for the realized parameters and colliders, and verify solver motion separately.
- For a shared effect, put verified `caster`, `target` or `attached_to` and optional `mount` conditions in `events.scope`. A mount never establishes a caster. Keep instance-specific edits in events. Template edits affect other users of the same effect. Check `event_scopes`, `shared_effects` and `scope_warnings` in the CLI summary, then compare a full scene probe before claiming a visual result.
- For a Unity project, the optional `unity_editor` package can export a portable hierarchy plan or platform-specific full Prefabs. Read its export report and identify unmapped content before choosing whether the portable plan is useful as a fallback. A successful load in the producer's editor does not verify the game's Unity version.
- In-memory assembly uses the current game template on either platform. Local snapshots are optional offline inputs. Keep the source BEM or ZIP, and never distribute snapshots, local configuration or generated caches. Precompiled bundles target a platform and game build. Distinguish CLI validation, static preview, native delivery, simulation and in-game rendering. Event rules are data. Do not execute embedded scripts.

#### Already a 1.x BEM

Start with the smallest useful report. The helpers use Python 3.10+. Quote paths and use new output names outside the input.

```sh
python scripts/bem_project.py audit model.bem
python scripts/bem_project.py audit model.bem --section draws --limit 10
python scripts/bem_project.py audit model.bem --deep --section rig
```

Choose `--section` for the task. Read `items` through `next_offset` or use `--all --report new.json`. Match option conditions, donor slot, receiver and resource separately. A name alone can match several draws. A shared mesh may affect multiple outfits. Trace dependencies before editing.

Run `inspect model.bem --report inspect.json` for the manifest and `validate model.bem --report validate.json` to check the bytes. For editing, run `unpack model.bem -o NEW_DIRECTORY`, change the project and run `pack NEW_DIRECTORY/project.json -o result.bem`. The unpacked data contains raw mesh, index and texture resources. It cannot recover Blender source files, INI logic or shader programs.

A **single-model ZIP** has `manifest.json` and numbered payloads. A **collection ZIP** has separate `.bem` members. Run `inspect` first. Unpacking a collection stages accepted members and reports rejected ones. Unpack a member separately to edit it.

#### Source Mod

Use `inspect SOURCE --report inspect.json`. Inspect the actual entries, `automation`, `conversion_ready` and `issues`. A zero exit status means inspection completed. Direct conversion needs a prepared standard ComponentN source and validated catalog match. Use `--ini` on `inspect` or direct `convert` without a recipe. Repeatable multi-entry builds need `appearances[].ini` in a reviewed recipe. Tasks do not save `--ini`. An unsupported source path does not mean the target BEM format cannot express the desired result.

For nonstandard inputs, read the full playbook before making changes. Establish which statements are active and which draw consumes each buffer or texture. Record evidence as exact, computed, inferred or assumed. Missing evidence about a visible part, bone order or material identity must remain explicit.

| Helper under this skill | What it establishes |
| --- | --- |
| `scripts/bem_merge.py` | Effective sections, includes, duplicates and namespace resolution |
| `scripts/bem_triage.py` | Entry family, active dependencies, missing resources, overruns and framework inputs |
| `scripts/bem_state_probe.py` | Linked and guarded integer cycles, resolved textures and empty draws. Check `state_method`, assumptions and truncation. `candidate-product` is an estimate |
| `scripts/bem_peer.py` | Potential donors from peer packages. Verify identity before copying |
| `scripts/bem_assemble.py` | A source build with an explicit record of each supported state, or a reviewed recipe or default conversion |
| `scripts/bem_audit.py` | Disagreements between the decision record, report and delivered files |
| `scripts/bem_ini.py` | Shared INI parsing and condition evaluation |

For calls into `EFMIv1`, use the [bundled source-side templates](references/efmi/README.md). The playbook's appendix A covers delegated draws and RabbitFX bindings. Do not guess from a filename, stride, section label, similar character or shared trigger hash. Do not flip `verified` to hide missing observations. Keep the original shader behavior and any native-material approximation distinct in the report.

#### Creator-owned geometry

Use the exporter to produce `project.json` and `payloads/`. The Blender add-on targets legacy character objects named `BEM_C<number>` or tagged with `bem_component_id`. It supports the verified 16/12/12 layout and explicit texture identities. Set a stable Package ID in Blender. Use one object per component ID for automatic replacement and one material slot per object. Only matching textures from native slot 0 are exported. Reconcile morph IDs with the exported triangle corners and copy the deformation JSON’s referenced files with their relative paths. For advanced options, check `composable-options` and per-draw `indices` after export. Weapon and static targets require their own resource descriptions.

Catalog and profile files describe target identities. They do not contain complete reference models. The `profiles/endfield-1.6.3/` collection contains Windows data for Jsspsi, Minghe and Snowshine. Check each profile's actual coverage. A keep-only starter project still shows the original model.

A new native dump is separate from normal creation. The Windows reader and its drivers are in the repository under `tools/CustomModel/`. The external backend, game assets and plugins are not part of the creator tools. Use available verified local evidence. Do not promise missing dependencies, create an automatic download or invent an Android donor from a Windows capture.

### 4. Repair only the affected data

Run `python scripts/bem_repair.py --help`, then the relevant subcommand's `--help`. The playbook's section 13 covers the procedures and evidence requirements. Keep corrected inputs separate. Report which source fact justified each change, including any lost geometry, frozen choices or substituted materials.

| Symptom | Commands | Decision |
| --- | --- | --- |
| Index range runs past the buffer | `ib-audit`, `ib-clamp` | Check first index, stride, surviving whole triangles and lost faces. Only accept a confirmed tail truncation with `--accept-truncation`. Correct the declared count |
| Missing DDS | `donor-find`, `donor-copy` | Match usage and identity, then verify the required size or existing checksum. A name or matching size alone cannot identify the pixels |
| Large DDS | `dds-audit`, `dds-mipdrop` | Inspect dimensions, all slices, mip levels and authoring budget first. Removing mip 0 loses detail. Only make a separate reduced copy for an explicitly accepted quality change |
| Repeated or outdated INI entries | `ini-audit`, `ini-normalize`, `entry-normalize` | Preserve loader behavior and extra statements. `ENTRY_TEMPLATE_UNAVAILABLE` means that the source-side validator is unavailable |
| Ambiguous or conditional texture | `texture-audit`, `texture-normalize` | Preserve per-draw bindings and slot clearing. Collapsing a branch for one state cannot represent a full switchable package |
| Catalog mismatch | `catalog-gap` | Use `--catalog-dir` if needed. Separate missing identities, competing profiles and mixed targets |
| Invalid weights or bone references | `skin-audit`, `skin-fix`, `skin-convert` | Distinguish unused slots from weighted indices. Remap global bone IDs to the correct local palette and preserve each weight-to-bone association |
| Unused or shared geometry | `vertex-compact`, `ib-groups` | Treat shared buffers as a group. Equal counts alone do not prove identical topology. Check remapped sparse morphs, skin slots, 1.6 rest and bind poses after compaction |
| Unreachable options, overlap or missing targets | `option-audit` | Check every legal state and per-mesh active draw count |
| Morph or source ShapeKey | `deformation-audit`, `shape-params` | Verify source callers and the final vertex map. Use the task's `deformations` input and preserve neutral and full endpoints. The helper audit accepts minor versions 3–6. Follow up with full CLI validation |
| Native shader property, render state or slider | `override-set` or a material patch | Check the property against the donor and the specific draw. Verify keywords, passes, defaults and slider endpoints |
| Floating character or misplaced equipment | `bem_project.py audit --deep`, `bem_rig.py` | Use 1.6 target rest data for overall placement. Check attachments independently |

For a directory with a single reviewed ComponentN entry, use `python scripts/bem_assemble.py SOURCE --mode states -o candidate.bem` in a checkout. Compare its states, guard assumptions and repairs with the source probe. An executable-only installation supports `--mode default` and `--recipe` via the converter. A default selection can omit alternative looks. For missing evidence, inspect the specific refusal and fix the input or provide a recipe. If a custom builder is needed, keep it in the work directory. Never embed a sample's catalog, component names or poses in the skill.

#### Apply a scoped change

1. Start from the inspected input. Use `python scripts/bem_project.py export model.bem --section rig -o rig.json` or `--section materials` to capture existing settings. Read large tables in sections. Keep only the fields you need in a [JSON patch](references/BEM_PROJECT.md) with the IDs and expected match counts. Use `--draw M D` for a single material fragment. Use `rig.resources` for measured per-resource edits.
2. Run `python scripts/bem_project.py apply model.bem patch.json --dry-run`. Check the actual changed rows, warnings, resource paths, `validated` and `readback`. With a missing baseline or CLI, a draft can still be useful for review.
3. Run `python scripts/bem_project.py apply model.bem patch.json -o result.bem --report result.json` on the original. For a single-model ZIP change the output to `-o result.zip`. Reinspect the affected rows and at least one unchanged neighbor. If an error occurs, address its cause, then rerun the same check from clean input. Keep the working patch for repeatable edits.

### 5. Check format and platform details

- **Stable identity.** Use `new-project SOURCE -o export.bemproj.json` for repeated conversions. For an editable project use `new-project project.json --mode pack -o export.bemproj.json`. Use `workspace init DIRECTORY --source SOURCE --mode convert` for a portable workspace. Run `build export.bemproj.json` after editing the task. Keep `package.id`, target identity, appearance, option, parameter and driver IDs stable across updates.
- **Game data.** New exports need `windows-x64`, `android-arm64` and a numeric `hotfix` in `game_baseline`. For `pack` use the manifest or pass `--game-baseline`. For `convert` check the matched profile's `game`. For `build` use the task's top-level field or its underlying input. A legacy package without a baseline is treated as current at runtime. Do not guess a historical baseline to enable a repair.
- **Options.** 1.0 stores fixed appearances. Before adding 1.5 or 1.6 settings to a fixed package, verify the conversion to `composable-options`, `component_rules` and per-draw `indices`. Adding a capability alone may leave the old layout in place. For 1.1+ preserve `available_when`, `selection_constraints`, draw conditions and hidden saved values. In 1.2+ the authoring tool permits up to 64 groups, 64 choices per group and 4,096 combined candidates. The 256 active draw limit applies to each selected mesh in a reachable state. Consult format section 11 before reducing anything.
- **Morphs.** For 1.3+ use final exported vertex order, including duplicated seam vertices. Keep base normals and tangents in mind when assessing large changes. Avoid driving the same vertices concurrently with a slider and an animation.
- **Option-driven morphs.** For automatic fit changes use a 1.3 `mesh_deformations` channel with `when` in place of `parameter`, optional `value` (default 1000), and neutral at tick 0. Check `option-morphs-v1` on output. Verify each option alone, combinations, unavailable groups and return to neutral. Keep mesh variants when UVs, shading attributes or topology change.
- **Resources.** For 1.4+ use `target-profile GRAPH.json --spec SPEC.json -o profile.json --project project.json` for a keep-only starting point. Verify platform, LOD, renderer path, bones and material donors per resource. `--resource` and `--platform` on `inspect` or `validate` select the reported plan. They do not change the file or narrow validation. Check Android legacy UI LOD0 to world LOD1 separately.
- **Materials and motion.** For 1.5+ configure `material_overrides` on the relevant draw, or `material_parameter_bindings` for a slider. Map only supported native properties and keywords. Verify capabilities, native receiver slots, driver bindings, playback and optional sound references. Keep sound IDs tied to existing payloads. With `skip_validation`, the native loader can clamp draw floats, color channels and vectors temporarily. The switch does not repair source values. `force_apply` affects publication and rollback. Test with both switches off.
- **Skeletons and placement.** Use 1.6 for character height, bone edits and animation retargeting. Keep source rest poses intact. Use `--deep --section rig` without a filter first. Use each returned `resource` ID to read the relevant roots and `root_translation` in a rig patch to set the desired absolute parent-local position. Verify each World and UI skeleton, driver and palette. Zero top-level `drivers` can coexist with active per-node animation retargeting. This runtime ignores 1.5 `root_offset` and `visual_root_offset` while preserving other features. If a package carries historical placement data, use the explicit [migration procedure](references/BEM_RIG.md) after checking the original node and parent space. Do not add the same displacement twice.
- **Attachments.** For a prop alone, measure its socket and local baseline, then use `target.prop_offsets`. Run `python scripts/bem_rig.py check-bindpose rest.json` for measured bind matrices or `python scripts/bem_rig.py fit-attachment current.json reference.json` for held-prop samples. Review residuals and coordinate frames before using a fit. For skinned replacements verify palette requirements in the intended native reader.
- **Package assets.** All 1.x versions accept optional package-level `preview` and `ui`. Use `pack project.json -o model.bem --preview cover.png --ui panel/` or top-level project paths. Do not put preview fields on individual appearances or choices. Use `extract-assets model.bem -o NEW_DIRECTORY` to inspect the files without executing page scripts. WPF and Android managers edit saved settings. Both in-game author panels support live drivers. Android requires card mode on Android 11 or newer. Keep the standard fallback accessible.
- **Composition.** Use `scripts/bem_compose.py` with a Windows native composer. Generate a plan, read `summary` for real IDs, select defaults, and run `build` for delivery. `draft` is preview-only. A target of `android-arm64` selects output resources. The Windows executable still needs a Windows host. Check all entries in `outputs`. Inspect each package for its own baseline. The native composer can omit `game_baseline` even if the inputs carry it.

### 6. Validate and preview

Use the official `validate` result on the delivered output. `bem_project.py apply` already runs it and checks decoded bytes on a successful package build. Otherwise run `validate result.bem --report validation.json`. Verify the IDs, selected defaults, reachable alternatives, payloads and material bindings against the source. When validation fails, fix the inputs and run it again. Never edit the report to show success.

For a single-model ZIP, use `pack-zip result.bem -o model.zip` and `validate model.zip`. For a collection, use `bundle first.bem second.bem -o collection.zip`, then `inspect collection.zip`. Compare the expected member list with `packages`, `partial` and `issues`. Report both accepted and rejected members. Compare decoded meaning after repacking. Compressed bytes can change.

**If DSH is available**, the `bem` tool supports these actions in addition to the CLI workflow.

| Action | Use |
| --- | --- |
| `doctor` | Check which CLI and texture capabilities are available |
| `inspect` | Read identity, format and resource counts |
| `validate` | Run preview-side checks. Also run the creator CLI validator for schema and resource checks |
| `convert` | Forward the selected command and its arguments to the CLI. The bundled source distribution handles directories and ZIP. For RAR or 7z use the full Windows backend or extract first |
| `preview` | Build a static scene in the **预览** tab. Check choices, sliders, visibility and textures |

DSH's Python CLI needs Python 3.10+ and a zstd backend. Python 3.14+ supplies one in the standard library. On older versions check for `zstandard`. A separate frozen converter can be selected with `BEM_CLI`. Use the actual `doctor` result for the current install.

**Local model preview.** On Windows, `BetterEndfieldNext.BemTools.exe preview package.bem`
starts a read-only browser session. Node.js 18+ runs the host. The .NET 10 extractor reads the
character model, skeleton, textures and actions from the installed game. Pass `--game DIRECTORY`,
set `BE_GAME_DIR`, or use the game path saved by Better Endfield. Open the loopback URL printed
by the command and press Ctrl+C to stop the session.

**The 预览 tab.** Use `{ "action": "preview", "path": "…/x.bem" }` to display a package in
the conversation. For the shared Windows viewer set `BEM_PREVIEW_TOOLS` to the extracted
BEM Tools directory or Better Endfield installation directory. The viewer applies keep, hide
and replace operations to the original model, and lets you inspect appearances, option groups,
parameters and compatible animations. Changes are temporary.

If the game cannot be read, only content supplied by the package is available. A texture-only
package may have no geometry of its own. Without the Windows host, the built-in JavaScript
viewer can still inspect package content. Verify materials and runtime effects in the game.

For BEM 2.0, inspect `prefabSummary` and check game-only operations in the actual client. The offline viewer does not simulate cloth, events or in-game motion edits.

### 7. Deliver the result

- Name the output files, target, supported choices and update identity in plain language.
- State which checks passed, what was assumed or changed, and which platforms or visual effects remain unverified. Keep `render_verified` tied to actual game evidence.
- Preserve the editable source and reports for the author. Distribute only the requested package, credits and licensing information unless an editable project was requested.
- Do not install into a live game, collect captures, launch the game, download resources or publish anything unless the task authorizes that action.

**阅读完毕**

**End of document**
