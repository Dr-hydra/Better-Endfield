# Convert EFMI and 3DMigoto model mods to BEM

> **Read through ‘End of document’ before you start.**
> AI assistants reading in chunks should resume at the last line and continue to the end marker before taking action. Automatic conversion checks the default appearance. The recipe, shape key and verification sections explain how to preserve the other looks and sliders.

Start with a copy of the source mod, matching game resource data and an empty output directory. Generate an inspection report and use it to choose a conversion route. Here, *native* refers to resources supplied by the game. A *profile* maps the source to game meshes, bones and materials.

| What you have | Where to look |
| --- | --- |
| A directory or archive of unknown type | [Inspect the input](#2-inspect-the-input) and [read the report](#3-read-the-report) |
| A static character outfit | [Choose a route](#1-choose-a-conversion-route), [check support](#4-supported-scope) and [confirm identity](#5-identity-and-character-catalog) |
| Custom textures, several looks or ShapeKeys | [DDS files](#6-source-dds-files), [recipes](#7-conversion-recipes) and [shape keys](#8-binding-a-shapekey-to-a-13-slider) |
| Weapons, individual ultimate prefabs or complete skeletons | [Versions and targets](#1-choose-a-conversion-route) |
| An error or a visual difference in the game | [Troubleshooting](#9-common-conversion-errors) and [final checks](#before-delivery) |

## 1. Choose a conversion route

**Existing BEM packages** can go straight into the manager. To edit a package, run `unpack` to create a project and `pack` to rebuild it. A ZIP can contain a single model, a collection or source files. Use `inspect` in section 2 to tell them apart.

**Ordinary EFMI or 3DMigoto character mods** can start with `convert`. The converter evaluates static conditions and draw declarations in active INIs and reads the meshes, textures and verified game resource identities. The source hotkeys, GUI, command lists and HLSL do not run in the game through BEM. If you convert only the default state, describe that scope.

**Weapons, ultimates and custom skeletons** need a project based on the target platform and verified resource identities.

| What to preserve | Format and method |
| --- | --- |
| Fixed looks or individual part toggles | 1.0 lists fixed appearances. From 1.1, use option groups and conditional draws. 1.2 adds texture slots, resource-specific bone aliases and extended layouts |
| Continuous shape changes | 1.3 parameters and position deltas, covered in section 8 |
| Multiple prefabs, individual ultimates or static weapons | Follow the [1.4 workflow](BEM_CREATOR_GUIDE.en.md#weapon-and-ultimate-projects-14) to collect actual prefabs, LODs, receiver paths, bones and materials per platform. Generate a starting point with `target-profile`, then supply the replacements. See the [1.4 specification](BEM_V1_4_SPEC.md) |
| Material properties and clock drivers | Map each effect to the 1.5 fields in the [format specification](BEM_FORMAT_SPEC.en.md). Check that the target shader exposes each property |
| Complete custom skeletons, root placement, retargeted game animation and prop offsets | Prepare the skeleton and bind poses following the [1.6 specification](BEM_V1_6_SPEC.md). Assess custom source animation logic separately |

Ordinary character recipes cannot infer weapon or ultimate bindings. Windows locks LOD0. Android world models usually start at LOD1. Legacy character packages can use UI LOD0 as the donor, while explicit resources use their own declarations. Check both platforms independently. See [Runtime behavior and compatibility](BEM_RUNTIME_COMPATIBILITY.en.md).

## 2. Inspect the input

Run the examples from the Windows converter directory with a source called `source.zip`. For a source checkout, run from `tools/CustomModel/` and replace `.\BetterEndfieldNext.BemConverter.exe` with `python bem_tool.py`. See the [Creator Guide](BEM_CREATOR_GUIDE.en.md) for setup and repeatable exports.

```powershell
.\BetterEndfieldNext.BemConverter.exe inspect source.zip --report inspect.json
```

- Use an extracted directory or ZIP. The full Windows tools also read RAR and 7z through the bundled 7-Zip backend. Supply a directory or ZIP if your distribution lacks the backend.
- Each source resource can be up to 512 MiB. The RAR and 7z backend also checks a 4 GiB total and 8192 entries. Use complete, unencrypted archives and avoid links, paths outside the source and paths differing only by case.
- The inspector scans `.ini` files at all levels, skipping any path component starting with `disabled` or named `backup` or `backups`. If `entries` lists multiple candidates, copy the full relative path including any outer folder in the archive. Pass the same `--ini` when converting automatically.

```powershell
.\BetterEndfieldNext.BemConverter.exe inspect source.zip --ini "character/mod.ini" --report selected.json
```

## 3. Read the report

Start with `format`. `BEMv1.x`, `BEM-ZIP-PACKAGE` and `BEM-ZIP` identify a binary package, a single-model ZIP and a collection respectively. For `unknown` or a missing `automation` field, check `entries` and `issues`. A successful command sets `success=true`. Check the top-level `conversion_ready` before attempting automatic conversion.

| `automation.status` | Meaning | Next step |
| --- | --- | --- |
| `ready` | A standard ComponentN source matched one catalog and its default look passed structural checks | Confirm `conversion_ready=true`, run the commands below and retain `matching.warnings` |
| `standard_candidate` | The source looks standard but matching or preparation failed | Use `issues` to check the entry, version, buffers and catalog |
| `requires_mapping` | Hash/LOD, per-draw textures, a merged skeleton or 16-bit bone indices | Prepare a documented mapping and recipe using sections 5 and 7 |
| `manual_only` | Custom shaders, RabbitFX, ShapeKeys or mixed entries | Review `automation.reasons` and `features` individually. Adding `--deformations` alone cannot enable automatic conversion here |

Use the commands below for a `ready` source. Omit `--ini` if there is only one entry.

```powershell
.\BetterEndfieldNext.BemConverter.exe convert source.zip --ini "character/mod.ini" -o model.bem --report convert.json
.\BetterEndfieldNext.BemConverter.exe validate model.bem --report validate.json
```

Automatic conversion creates a new package ID. Set a stable ID in the recipe or export project for future updates. New packages need `game_baseline`. The tool checks the explicit value first, then `game` in the matched data, then an existing project value. If missing, add `--game-baseline "windows-x64=1.6.3,android-arm64=1.6.4,hotfix=0"` to `convert` or `pack`, replacing the example values with the versions used to create the model. The runtime treats older packages without a baseline as current and skips historical repairs.

## 4. Supported scope

| Source feature | Result | Reason |
| --- | --- | --- |
| Standard ComponentN static appearances | Automatic | Catalog data proves identity and layout |
| Hash/LOD | Recipe | The profile must map skeleton and materials |
| `ps-tN` segmented texture writes | Recipe | There is no universal table from slot numbers to native material properties |
| Merged skeletons or 16-bit bone indices | Recipe | Bone groups and native order require review |
| RabbitFX, including Stable Textures | Not automatic | An external material framework cannot be assumed equivalent to native materials |
| GlowFX, custom shaders, ShaderOverride/Regex | Review individual effects | 1.5 can set existing material properties and keywords. Document external HLSL and per-pixel algorithms separately |
| ShapeKeys | Bind explicitly | 1.3 adds position morphs. Confirm the slider names, ranges and vertex mappings in section 8 |
| Several looks selected by hotkeys | Automatic conversion uses the default state | Organize the remaining looks as fixed appearances or conditional options and check each one |
| Extra LODs | Assess per platform | Preserve the model, bones and materials actually used by the target, particularly Android world LOD1 |
| Animation | Choose according to the source of motion | Consider 1.6 retargeting for game animation. Use 1.5 drivers for periodic material changes or small morphs. Baked positions cannot drive bone sockets or update normals, tangents and UVs |
| Global weather textures | Reuse when identical to the original | Modified global textures produce `GLOBAL_TEXTURE`. Handle them separately from character materials |

The automatic ComponentN route supports a local skeleton, three vertex streams `vb0/1/2`, a matching catalog layout, UINT16 or UINT32 indices and a zero base vertex. If present, `vb3` can only reuse `vb0`. Default switches must be statically evaluable and fixed texture overrides must resolve to a single `this = Resource…` assignment.

A callback containing just the literal `drawindexed = INDEX_COUNT, FIRST_INDEX, 0` keeps the original draw. When the default state selects no draws, the component is hidden. Multiple native materials replay in game order. Supply a mapping if the callback switches buffers, materials or textures between draws.

## 5. Identity and character catalog

1. **Find the entry.** ComponentN entries include `TextureOverride_Component0` and `TextureOverride_EntryPoint_Component0`. Sections ending in `_LOD0` and similar suffixes can identify the family, but matching still needs an unsuffixed base entry. A Hash/LOD entry looks like `TextureOverride_LOD0.abcdef12_123_0`. Numbers label parts in the source and cannot identify a body part on their own.
2. **Confirm the character.** Read each entry's `hash`. All base entries together must match exactly one verified record in `catalog/`. Check `match_index_count` against the original index count when present. Omit `match_first_index` or set it to `0`. If revisions differ, compare the source data and the actual model before adjusting the mapping.
3. **Check components.** Compare the vertex layout, submeshes and material order. World and detail resources may differ even under the same name. Catalog coverage depends on the tool distribution.
4. **Check textures.** The catalog maps a trigger hash to the full native Texture name, `original_name`. Two mods can use the same trigger with different replacement pixels. Check the draw and material property that sample the image.

The catalog records identities, layouts and supporting evidence. Maintainers can recapture data after game updates using `developer-tools/` in the tool distribution. For missing entries, retain the entry declaration, game version and inspection report.

## 6. Source DDS files

| Type | Supported |
| --- | --- |
| DX10 header | BC1, BC3, BC4_UNORM, BC5_UNORM, BC7, RGBA8, BGRA8 (converted to RGBA), and R8 |
| Legacy FourCC | `DXT1`, `DXT5`, `ATI1`/`BC4U`, and `ATI2`/`BC5U` |
| Uncompressed (FourCC 0) | RGBA32, BGRA32 masks, and L8 (mapped to R8) |
| Rejected | BC2/DXT3, BC6H, SNORM BC4/BC5, cubemaps, volume/array textures, padded uncompressed rows, and BC dimensions that are not multiples of 4 |

- Read sRGB from the DDS header. The converter treats legacy FourCC and RGBA headers as linear. Filenames cannot establish the pixel format or material role.
- Source DDS dimensions are limited to 32768 per axis and 16 mip levels. The total computed across all levels must match the file. Some errors directly report a dimension or byte mismatch.
- Keep the highest resolution and all available mip levels. For capacity issues, check the format version, byte count and simultaneously active textures first. Android normal maps also need `semantic` and `normal_encoding`. See the [Creator Guide](BEM_CREATOR_GUIDE.en.md).

## 7. Conversion recipes

For several looks or explicit mappings, consult `examples/conversion.recipe.json` in the tool distribution. Replace the sample target identifiers and profile with verified values. File paths in the recipe are relative to its directory. The `ini` path is relative to the source package.

```json
{
  "schema": 1,
  "package": {"id": "creator.character.outfits", "name": "Outfit Collection", "author": "Author", "version": "1.0.0"},
  "target": {"character_id": "chr_0013_aglina", "world_resource": "chr_0013_aglina_postmodel",
    "ui_resource": "chr_0013_aglina_uimodel", "profile_id": "aglina.windows", "revision": "20260918"},
  "default_appearance_id": "default",
  "appearances": [{"id": "default", "name": "Default", "format": "hash-lod", "profile": "profiles/verified-native.json", "ini": "character.ini"}]
}
```

| Field | Meaning |
| --- | --- |
| `package` | ID, name, author, and version; keep the ID when updating a published package |
| `target` | Target character; all appearances must match or `APPEARANCE_TARGET` is reported |
| `deformations` | Optional path to a 1.3 deformation file |
| `appearances[].format` | `auto`, `component-n`, `hash-lod`, or `reviewed-draws`. `auto` recognizes entry format but cannot invent missing mappings |
| `appearances[].source` | Optional source path when combining appearances; targets must match |
| `appearances[].description` | Appearance description |
| `preview` | Optional recipe-level path to a package cover PNG, up to 8 MiB |
| `ui` | Optional recipe-level path to the directory containing `index.html` |
| ComponentN | May specify `source_profile` and `material_profile`; a profile must provide `v24_draws` for conversion bridging |
| Hash/LOD | Profile must be `schema=2`, `verified=true`, backed by evidence, and include each component's mesh name, index count, strides, attributes, bone names, materials, skinning, and material rules |
| `reviewed-draws` | A `reviewed` object containing `recipe`, `database`, `observations`, `native_textures`, and `texture_dir`; only for specifically reviewed sources, which must be re-reviewed if the source INI or shader changes |

All looks in a package should use the same target and game baseline. `verified=true` needs evidence. An explicit `format` chooses a reader and cannot supply missing mappings.

```powershell
.\BetterEndfieldNext.BemConverter.exe convert source.zip --recipe conversion.recipe.json -o model.bem --report convert.json
.\BetterEndfieldNext.BemConverter.exe validate model.bem --report validate.json
```

For explicit resources, the first command below generates a 1.4 profile and an all-`keep` project from an existing native graph and target specification. Supply both game versions and the hotfix counter in the specification's `game` field. Add replacement meshes, textures and rules before running the remaining commands. A scaffold alone has no replacement content.

```powershell
.\BetterEndfieldNext.BemConverter.exe target-profile graph.json --spec target.json -o profile.json --project project.json
.\BetterEndfieldNext.BemConverter.exe pack project.json -o explicit.bem --report pack.json
.\BetterEndfieldNext.BemConverter.exe validate explicit.bem --platform windows-x64 --report windows.json
```

If you declare Android resources, save another report with `--platform android-arm64`. Use `--resource` to select a specific resource ID. The platform filter reports the selection plan for explicit resources.

## 8. Binding a ShapeKey to a 1.3 slider

For sources with ShapeKeys, verify the source key, exported mesh, parameter range and vertex order. The example is one non-neutral frame in `mesh_deformations[].frames[]`. Include the neutral frame and cover both ends of the parameter range in the full channel.

```json
{"value": 1000, "efmi": {
  "source": "source-mod.zip", "ini": "character/mod.ini", "component": 0,
  "shape_key": 1, "vertex_order": "exported"
}}
```

- `source` is a directory, ZIP, RAR, or 7z source. `ini` identifies the declaration. `component` selects a `Resource_ComponentN_*` resource group. `shape_key` is the integer assigned to `$shapekey_id` before `CommandListSetShapeKey` runs.
- `vertex_order:"exported"` is the author's assertion that exported and source vertices correspond one-to-one. The tool does not infer this from a component number, stride, or name.
- If vertices were copied or reordered, provide `vertex_map`, assigning a source vertex ID to every BEM vertex. Different LODs require separate maps.
- The tool reads `ShapeKeyBatchConfigs`, `ShapeKeyVertexIds`, and `ShapeKeyVertexOffsets`, selects the requested shape-key records, converts FP16 deltas to Float32, and writes BEM position deltas.
- The author supplies the parameter name, range, and default; the tool does not infer them from the source GUI.

Use `deformations` in the recipe or pass `--deformations body-morphs.json` when converting with a reviewed recipe or running `pack` on an editable project. The shape specification resolves `source` and any `vertex_map` file relative to its own directory. See [Body sliders](BEM_CREATOR_GUIDE.en.md#body-sliders-13).

## 9. Common conversion errors

| Error | Meaning | Fix |
| --- | --- | --- |
| `ENTRY_SELECTION` | No entry INI or more than one entry INI | Check archive nesting or use `--ini` |
| `ARCHIVE_FORMAT` / `ARCHIVE_READ` / `ARCHIVE_PASSWORD` / `ARCHIVE_LIMIT` / `ARCHIVE_BACKEND` | Bad, damaged, encrypted, oversized archive, or missing 7-Zip backend | Provide a complete unencrypted archive and the full tool directory |
| `CHARACTER_CATALOG` | Hash did not match, or matched multiple catalog records | Confirm the source targets the current game version; a maintainer may need to add catalog data |
| `CHARACTER_REVISION` | A matching hash has a different declared index count | Check the entry, game build and catalog, then update the mapping with verified data |
| `NATIVE_LAYOUT_UNSUPPORTED` | Component layout or multiple submeshes are unsupported | Use a reviewed recipe |
| `SUBMESH_MAPPING` / `ENTRY_PROGRAM` / `STATIC_STATE` / `DRAW_STATE` / `VERTEX_LAYOUT` / `INDEX_FORMAT` | Non-standard entry, unevaluable switch, draw, vertex layout, or index format | Provide a dedicated mapping or recipe |
| `TEXTURE_MAPPING` / `TEXTURE_STATE` | Unknown texture hash, or the override is not one `this = Resource...` assignment | Simplify the override; unknown textures need evidence |
| `GLOBAL_TEXTURE` | The source changes global weather textures | Separate the global effect and record the behavior left out |
| `COMPANION_INI` / `MIXED_ENTRY` / `MANUAL_ADAPTATION` | Multiple active INIs, mixed entries, custom shader, or RabbitFX | Require dedicated review |
| `AUTO_MAPPING_PENDING` | Skeleton or material mapping is missing | Use a verified profile and `--recipe` |
| `TARGET_PROFILE` | Recipe lacks a verified profile or `v24_draws` | Complete the profile |
| `source INI/shader differs ...; re-audit required` | A reviewed source changed | Review it again |
| `Legacy ... differs` | Intermediate conversion differs from the profile | Check the profile; this is independent of runtime version |
| `SHAPE_BINDING_REQUIRED` | Source has ShapeKeys without a binding | Bind them as in section 8 |
| `DDS_FORMAT:` | Unsupported texture format | Convert the texture as in section 6 |
| `Bone index outside palette` / `Palette/draw limit exceeded` | Invalid bone references or an authoring budget was exceeded | Check weighted bone references. Separate total candidates from active draws per mesh and avoid truncation |
| `Draws must partition IB` / `DRAW_RANGE` | Incomplete, overlapping or out-of-range draws | Check first index, count and index width. Explicitly replay repeated draws in the target format |
| `game_baseline is required` | New export lacks its game baseline | Supply both source versions and the hotfix counter as described in section 3 |

## Before delivery

- [ ] Reopen the final file with `validate` and check the package ID, format version, target, default appearance and expected choices.
- [ ] Record omissions and approximations using `excluded_features` and `limitations`. Include uncertain material and animation mappings and untested platforms. The tool cannot fill in those details for you.
- [ ] Test the scene, character details, team, weapon or ultimate on each intended platform. Test switching and restoration with validation enabled. Keep `render_verified=false` until you have in-game evidence and list the remaining checks.

**End of document**
