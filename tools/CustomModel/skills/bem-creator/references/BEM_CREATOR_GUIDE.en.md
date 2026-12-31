# BEM Creator Guide

> **Read through ‘End of document’ before you start.** The first half covers building a model. The second half covers saved choices, checks on both platforms and which files to publish. A successful build alone cannot tell you whether the work is ready to share.
>
> **If an AI assistant is helping**, have it read this guide and every relevant reference in order before editing the project or running commands. If a read is truncated, resume at the last line read. Continue through the final checklist. Search matches, a table of contents or the last line alone omit essential steps.

BEM is the model replacement format for Better Endfield Next. Start with a source Mod, your own modelling project or an existing package. Players usually need one `.bem` file. Keep the editable project and export task for future updates.

**Workflow**　[Choose a route](#1-choose-a-route) → [Prepare inputs](#2-prepare-inputs) → [Save an export task](#3-save-an-export-task) → [Configure the appearance](#4-configure-the-appearance) → [Validate and test](#5-validate-and-test) → [Publish and update](#6-publish-and-update) → [Check the delivery](#7-check-the-delivery)

## 1. Choose a route

| What you have | First step | Result |
| --- | --- | --- |
| An EFMI or 3DMigoto source Mod | Run `inspect` to identify the entry point and conversion requirements | A source ready to convert or a list of missing mappings |
| A `.bem` you want to edit | Run `unpack` into a new directory | `project.json` and editable resource files |
| A Blender model or your own exporter | Export geometry, weights, texture bindings and target information | A project for `pack` |
| Several packages whose parts you want to combine | Use the composer in the standalone Windows tools | One or more new model packages |
| Independent works you want players to download together | Validate each, then run `bundle` | One ZIP collection retaining the separate works |

### Tools and example

- **Standalone Windows tools.** Download `BEM-Tools-<version>-win-x64.zip` from [Better Endfield releases](https://github.com/Dr-hydra/Better-Endfield/releases) and extract the entire archive. Open `BetterEndfieldNext.BemTools.exe`. Drop a `.bem` into the terminal to inspect it, or a `.bemproj.json` to build it. No separate Python installation is required.
- **Windows application.** Go to **Appearance → Settings → Model tools** and open the creator terminal. The converter is in `tools/BemConverter/`.
- **Other environments.** In a repository checkout use `python tools/CustomModel/bem_tool.py` from the root. Android authors can use `bem-tools` after running `bem-tools doctor`. On the phone, source Mods can be directories or ZIPs. Players just import the finished work in the app.
- **AI assistance.** The `skills/bem-creator/` directory contains workflows and references. For Codex, copy that directory into `~/.codex/skills/` and invoke `$bem-creator`. Provide the inputs, target platforms, desired appearance and options you want to preserve.

This guide covers BEM 1.0–1.6. Run the examples in the Windows tools directory. Substitute your own paths and quote paths containing spaces.

**Adding a physics chain, lights or events?** See the experimental [BEM 2.0 authoring guide (Chinese)](BEM_V2_AUTHORING.md). Upgrade a copy of an existing work or create a separate attachment for nodes or events. Both the tools bundled with 4.4.5 and development builds may report version `1.7.6`. Check that the supported formats in the first command below include `2.0`.

```powershell
.\BetterEndfieldNext.BemConverter.exe --version
.\BetterEndfieldNext.BemConverter.exe --help
```

**For a first build, try the bundled project.** Run the following in a writable copy of the Windows tools directory. The first command builds `dist/synthetic.bem` inside the sample project. The second checks the entire package and lists the Android weapon resource in `selection_plan`. The sample uses triangles, fictional targets and a fictional baseline. It cannot replace an in-game character.

```powershell
.\BetterEndfieldNext.BemConverter.exe build examples/multi-resource/project/export.bemproj.json
.\BetterEndfieldNext.BemConverter.exe validate examples/multi-resource/project/dist/synthetic.bem --resource weapon --platform android-arm64 --report example-check.json
```

### BEM Studio

[BEM Studio](https://github.com/Dr-hydra/BEM-Studio) is a standalone Windows x64 workspace for inspecting packages, converting source Mods and editing models with Blender. Players can import finished packages directly into Better Endfield.

1. **Get the app.** Choose the installer or the portable ZIP from [BEM Studio Releases](https://github.com/Dr-hydra/BEM-Studio/releases/latest). For the portable version, extract the entire archive and run `BEM Studio.exe` with the `runtime` folder beside it.
2. **Check a package.** Open your project folder as a workspace. Select a `.bem` or single-model ZIP in the right panel. Use **校验模型包** to validate it or **预览** to inspect textures, solid and wireframe views, and appearance options. These checks work without signing in.
3. **Work with AI.** In **设置 → 账号与供应商**, sign in with ChatGPT or add a Responses API provider. Type `/` to select the bundled `bem-creator` skill and `@` to reference a file. Specify the target character or weapon, platforms and options to preserve. Start with a read-only plan, then switch to collaborative or autonomous work. Check image attachments before sending them to your model provider.
4. **Edit in Blender.** Under **设置 → 运行环境**, check the path to your own Blender installation and start an MCP session. The community server is selected by default. The official server asks for network access for that Blender process. Both use local port 9876, so close the previous session before switching.
5. **Verify in game.** Keep the editable project and validate the exported `.bem`. Import it under **Appearance** on Windows or **Third-party models** on Android. Check motion, materials and alternate forms on each target platform.

The approval selector below the composer defaults to asking you when needed. Automatic review can incur additional model charges. Full access permits file operations outside the workspace and network access for the current conversation. See the [Studio guide (Chinese)](https://github.com/Dr-hydra/BEM-Studio/blob/main/docs/quickstart.md).

## 2. Prepare inputs

### Convert a source Mod

```powershell
.\BetterEndfieldNext.BemConverter.exe inspect source.zip --report inspect.json
```

Read `entries`, `automation`, `conversion_ready` and `issues`. When `inspect` succeeds the inspection is complete. For a standard character source, look for `conversion_ready: true` before trying to convert the default appearance.

```powershell
.\BetterEndfieldNext.BemConverter.exe convert source.zip -o model.bem --report convert.json
```

For multiple entry points, pass the exact path inside the archive with `--ini "folder/mod.ini"`. This flag applies to `inspect` and direct `convert` without a recipe. For repeatable multi-entry builds, set `appearances[].ini` in a recipe. Export tasks do not save the CLI entry flag. If bones, materials, textures or hotkey states need mapping, follow [Converting source Mods](BEM_SOURCE_MOD_CONVERSION.en.md) before using a reviewed `--recipe conversion.recipe.json`. Source scripts, arbitrary shaders and the original menu do not automatically become BEM features. Preserve the source and avoid running software from an untrusted Mod.

### Edit an existing package

```powershell
.\BetterEndfieldNext.BemConverter.exe unpack original.bem -o editable
.\BetterEndfieldNext.BemConverter.exe pack editable/project.json -o model.bem --report pack.json
```

Edit `editable/` between the two commands. `unpack` needs a directory that does not yet exist. `pack` also accepts the directory itself. If an older package lacks a game baseline, see section 3.

| Project item | What to check |
| --- | --- |
| `manifest` in `project.json` | Package metadata, targets, appearances and materials |
| `payload_files` in `project.json` | Zero-based positions are the resource IDs used by the manifest. Update references if you reorder files |
| `payloads/0000.bin` and similar files | Raw vertices, indices, textures and other bytes. Unpacking cannot reconstruct Blender scenes, source INIs or shaders |
| Optional `preview.png` and `ui/` | The cover and custom panel. Their paths are top-level fields in `project.json` |

Use relative paths inside the project. Absolute paths and `..` are rejected for payloads. An editable project can list up to 16,384 nonempty payloads of at most 512 MiB each, with a 2 GiB decoded total. See [section 11 of the format specification](BEM_FORMAT_SPEC.en.md) for format-specific limits.

### Export from Blender or another modelling tool

1. Install `blender_addon/bem_exporter/` from the tools. Choose a catalog with a `game` baseline, the character ID and output directory in the BEM panel. Fill in a stable Package ID. An empty field generates a new ID on each export. The `catalog/` folder supplies native component names, bones and layouts. Supply your own reference model.
2. Name replacement objects `BEM_C0`, `BEM_C1` and so on, or set `bem_component_id`. Bind weights to catalog bones and check the active UV layer. Use one object per component ID for default replacements. A later object with the same ID supersedes the earlier one.
3. Set `bem_original_name` on replacement images to the game's original texture name. Each object supports one material slot and produces one draw. The native component supplying bones or materials is the donor. The add-on only includes textures that match its material slot 0. BEM retains the game's shaders.
4. Export a BEM project, keep the modelling source and textures, then run `build` on the generated task as described in section 3. Other exporters can produce the same `project.json` and `payloads/` structure.

The bundled add-on targets legacy characters and the verified 16/12/12-byte vertex layout. Special layouts, static weapons and separate ultimate forms need a dedicated project. The advanced option JSON supplies rules. Check `composable-options` and per-draw `indices` after export. See [format sections 6 and 7](BEM_FORMAT_SPEC.en.md).

### Weapon and ultimate projects (1.4)

To target an independent ultimate form, weapon or static accessory, prepare a native graph and target specification for that platform. Older drafts may lack a version. In your copy of `target-spec.json`, set the top-level `game` field to the three-part baseline from section 3. It writes a profile and an initial project that keeps everything unchanged.

```powershell
.\BetterEndfieldNext.BemConverter.exe target-profile graph.json --spec target-spec.json -o profile.json --project project.json
```

Check the generated `target.kind` and `target.id` for the character or weapon. In `resources`, list each path, platform and level of detail (LOD) separately. Bind components with `resource`, `renderer_path` and `renderer_kind`. Take bones and materials from that same resource. Use `static` for static models without adding dummy bones. Resources may share geometry bytes while retaining their own bindings.

**A project containing only `keep` operations still shows the original model.** Add replacement geometry, draws and texture mappings, then pack and validate. A generic character recipe cannot generate these bindings automatically. Explicit Windows targets use LOD0. Declare the actual LOD of each Android resource. Give resources different IDs when their bindings differ. `resources[].platforms` controls the target platforms. Keep the historical top-level `target.platform` value `windows-x64`. The Android runtime tries Windows declarations only when the entire package has no Android candidates. Partial Android coverage leaves other resources uncovered. Verify each target. See the [1.4 resource specification (Chinese)](BEM_V1_4_SPEC.md).

### Combine existing works

Use the standalone Windows creator tools to choose sources and parts for the same character. The manager no longer includes the composer. Select weapons and ultimate resources as whole units. Check every entry in the report's `outputs`. Use `draft` only for previews. The composer supports a subset of the features available in a single package. For unsupported morphs, material overrides or 1.6 skeletons, work with the original projects. See the composition guide in the standalone tools.

## 3. Save an export task

`project.json` describes **what the model contains**. An `export.bemproj.json` task records **what to read, which settings to apply and where to write the result**. If you already have one, edit it and run `build` again.

```powershell
.\BetterEndfieldNext.BemConverter.exe new-project editable/project.json --mode pack --export-output model.bem -o export.bemproj.json
.\BetterEndfieldNext.BemConverter.exe build export.bemproj.json --report build.json
```

Use `new-project source.zip --mode convert -o export.bemproj.json` for a source Mod and add `--recipe` if needed. To copy the inputs into a portable project, run `workspace init MyOutfit --source source.zip --mode convert` with a new or empty directory. Both routes create an export task.

The following is a complete example task. Paths are relative to the task file. When updating an existing work, use its real ID and metadata.

```json
{
  "schema": 1,
  "kind": "bem-export-task",
  "mode": "pack",
  "source": "editable/project.json",
  "output": "model.bem",
  "report": "reports/build.json",
  "package": {
    "id": "creator.my-outfit",
    "name": "My Outfit",
    "author": "Author",
    "version": "1.0.0"
  }
}
```

- `package.id` becomes `package_id` in the final file and matches `[A-Za-z0-9][A-Za-z0-9_.-]{0,95}`. A direct `convert` without a recipe generates a fresh ID every time. Keep the task ID stable for updates.
- Set `recipe` for conversion mappings and `deformations` for shape inputs in the task. `build` reads those settings and the output path from the task. You can override the report path with `--report`.
- Other task creation flags include `--name`, `--author`, `--package-id`, `--package-version` and `--deformations`. Keep input, output and report filenames separate.

### Game version baseline

Three versions matter. `package.version` is the author's release number. BEM 1.x identifies the file features. `game_baseline` records **the actual game data used during authoring**. The example below describes data from the initial releases before any hotfix. Replace these values with your own.

```json
{
  "game_baseline": {
    "windows-x64": "1.6.3",
    "android-arm64": "1.6.4",
    "hotfix": 0
  }
}
```

| Operation | Where the baseline comes from |
| --- | --- |
| `pack` | The `manifest` inside `project.json`. Override it with `--game-baseline "windows-x64=1.6.3,android-arm64=1.6.4,hotfix=0"` |
| `convert` | The matched profile's `game` by default. If absent, supply the same command-line argument |
| `build` | Optional top-level `game_baseline` in `.bemproj.json`. Otherwise the underlying project or conversion data applies |
| Loading an older package without a baseline | The runtime treats it as current and skips historical repairs. Repacking requires a baseline |

**Composer exception.** The current native `compose build` can produce a package without `game_baseline`. Read back the result with `inspect`. Only backfill a baseline if the data used by the combined target is known. Do not pick one arbitrarily from several sources.

Supply both platform versions and the shared hotfix counter even when targeting one platform. `hotfix` starts at `0` and increases by one per hotfix. Versions are exact lookup labels. Guessing a value affects historical repairs. Check the source data before filling in a missing version.

## 4. Configure the appearance

Decide what the player should be able to change. The writer chooses the format that can represent the content, shares identical bytes and remaps references. When adding features by hand, match `manifest.required_capabilities` to the actual project structure. The JSON fragments below show only the relevant fields.

| Desired result | Structure | First version |
| --- | --- | --- |
| Choose a complete outfit | `appearances`, up to 64 | 1.0 |
| Switch clothes and accessories independently or replace textures on a retained mesh | `option_groups` and `component_rules` | 1.1 |
| Reuse geometry for color variants, map different world and UI bone names or use textures over 64 MiB each | `texture_slots`, `bone_name_aliases` or the larger resource budget | 1.2 |
| Adjust body shape continuously | `parameters` and `mesh_deformations` | 1.3 |
| Bind ordinary forms, ultimate forms and weapons to separate native resources | `target.resources` and `renderer_kind` | 1.4 |
| Change gloss or color, or animate an effect over time | Material overrides, material sliders, and `drivers` | 1.5 |
| Adjust character height above ground, edit bones, map native animation or adjust prop attachment points | `target.skeletons` and `target.prop_offsets` | 1.6 |

**Check the structure when upgrading 1.0.** The 1.5 and 1.6 settings below assume a composable project. Map fixed appearances to `option_groups` and `component_rules`, replace `fixed-appearances` with `composable-options` and give each draw its own `indices` reference. The writer converts some cases automatically, but adding a material override or a prop offset alone may leave the old layout unchanged. See [format sections 5–7](BEM_FORMAT_SPEC.en.md).

### Composable options

For a coat and its color, declare the coat group first. Set `available_when` on the color group. Taking the coat off makes its color inactive. Putting it back on restores the saved color.

- For every legal combination, each component needs exactly one matching operation. Use `keep` for the original, `hide` to hide it or `replace` to substitute geometry. Use `selection_constraints` to exclude combinations that should never occur.
- A `keep` candidate's `material_overrides` replaces textures on the original mesh. Confirm that each original texture name is unique on its material. To recolor the same geometry, point the draw to a texture slot with several candidates.
- Each draw has its own index reference and optional `when` condition. Parts changed by one hotkey can reference the same option group. Combining mutually exclusive draws into a single unconditional one can expose geometry that should stay hidden.

### Body sliders (1.3)

Preserve vertex count and order on the final exported mesh, including duplicate vertices at UV and normal seams. The Blender add-on emits one vertex per triangle corner. Modelling vertex IDs alone will not work. It copies only the deformation JSON. Copy its referenced files into the export directory at their original relative paths.

The following deformation file can be referenced by the task's `deformations` field. `mesh: 0` selects the first mesh in the output.

```json
{
  "schema": 1,
  "kind": "bem-position-morphs",
  "parameters": [
    {"id": "body", "name": "Body", "min": 0, "max": 1000, "neutral": 0, "default": 0, "step": 1}
  ],
  "mesh_deformations": [
    {"mesh": 0, "parameter": "body", "frames": [
      {"value": 0, "neutral": true},
      {"value": 1000, "target_positions": "body-target.json"}
    ]}
  ]
}
```

Choose one input per non-neutral frame. `target_positions` supplies every XYZ position as JSON or Float32 binary. `deltas` supplies a list of `[vertex index, dx, dy, dz]` entries. Use `efmi` for [source Mod ShapeKeys](BEM_SOURCE_MOD_CONVERSION.en.md). Keep the same axes and units. Each frame is relative to the original mesh.

For a bidirectional slider, define frames at `0`, `500` (neutral) and `1000`. Reuse the parameter ID across the body, clothes and accessories, with separate deformations for each mesh. Sliders change positions only. Check intersections and lighting at both ends and in the middle. With Python installed, run `python examples/body-slider/create_project.py --output slider-demo` from the Windows tools directory. Then run `build slider-demo/export.bemproj.json` with the converter to try the triangle example.

### Option-driven morphs (1.3 extension)

To flatten hair under a hat and restore it when removed, use this `deformations` file with an existing `hat` group and an `on` choice. Replace exported vertex 12 of mesh 0 and its displacement with your own data.

```json
{
  "schema": 1,
  "kind": "bem-position-morphs",
  "mesh_deformations": [
    {
      "mesh": 0,
      "when": {"eq": ["hat", "on"]},
      "frames": [
        {"value": 0, "neutral": true},
        {"value": 1000, "deltas": [[12, 0, 0, -0.002]]}
      ]
    }
  ]
}
```

The exporter adds `option-morphs-v1`. A match samples tick 1000 by default. Add `"value": 500` next to `when` to sample the midpoint. Combine conditions with `all`, `any` and `not`. Separate channels for different items add together when active. Only positions change. Keep mesh variants for different normals, UVs or topology. Test with a client that recognizes this capability.

### Materials and gloss sliders (1.5)

Put this fragment on the target draw in `manifest.meshes[].draws[]`. Verify that its native material exposes the properties first. Declare `material-overrides-v1` for static overrides and `body-parameters` and `material-parameter-bindings-v1` for the slider. Define `gloss` in `parameters` first.

```json
{
  "material_overrides": {
    "colors": {"_BaseColor": [0.08, 0.08, 0.08, 0.75]},
    "disable_keywords": ["_CLEARCOAT"]
  },
  "material_parameter_bindings": {
    "floats": {"_Smoothness": {"parameter": "gloss", "range": [0.15, 0.8]}}
  }
}
```

Reuse `gloss` on other draws to control multiple parts with one slider. Property names begin with `_` and keywords are uppercase identifiers. For gauze, check the transparency variant, `_Cutoff` and depth writes separately. Changing alpha alone may have no effect. Render queue and shader pass controls also require `material-render-state-v1`. See [section 12 of the format specification](BEM_FORMAT_SPEC.en.md).

Thanks to **@Saberverse** for technical support and review of the BEM 1.5 format, material and keyword overrides, and NPC receiver paths.

### Continuous motion (1.5)

Add a controller to the manifest's `drivers` array and declare `dynamic-drivers-v1`. This example assumes the model already has a `cape_open` shape parameter and a corresponding deformation. Starting the controller opens the cape in two seconds and holds the final pose.

```json
{
  "drivers": [{
    "id": "unfold",
    "name": "Open cape",
    "waveform": "sawtooth",
    "playback": "once",
    "default_playing": false,
    "base_frequency": 0.5,
    "speed_multiplier": 1.0,
    "bindings": [
      {"type": "morph_parameter", "target": "cape_open", "range": [0.0, 1.0]}
    ]
  }]
}
```

- `loop` repeats. `once` plays a single cycle. When frequency and speed are positive, a cycle lasts `1 / (base_frequency × speed_multiplier)` seconds. `sawtooth` and `step` finish at the far end, `sine` and `pingpong` return to the start, and `jitter` works for small tremors.
- `morph_parameter` uses a normalized range from 0 to 1. A manual slider and animation writing the same vertices can cause flicker. Use separate vertex sets. Material effects can use `material_float`, `material_color` or `material_keyword`.
- Prefer `default_playing: false` so players can start, pause, stop and adjust speed in the overlay. Store the motion and optional `sound` in the package. Sound and waveforms have independent clocks. No `.anim.json` sidecar is required. See [section 13](BEM_FORMAT_SPEC.en.md) for field and playback details.
- After Android texture conversion, check that starting and stopping each controller still plays the intended sound.

### Skeletons, animation and props (1.6)

If the whole character floats or sinks, check the soles and standing pose first. Adjust the target skeleton root in parent space as described in [section 6.1 of the 1.6 specification (Chinese)](BEM_V1_6_SPEC.md). Keep the native source pose intact. Check skinning and sockets separately in World and UI.

**Migrating an old work.** This branch ignores the legacy 1.5 `root_offset` and `visual_root_offset` fields while retaining the other features of the package. Identify the node and its parent space, then write the intended position into the 1.6 target rest pose. A version change alone cannot recover the intended transform.

For prop placement alone, use `target.prop_offsets` and `prop-offsets-v1`. Test world and UI attachment points separately. When editing a skeleton, provide the complete hierarchy and source and target rest poses for every skinned resource. Check the bone palette and bind poses of each mesh. Specify how new bones follow native nodes. If animation twists a mesh, first check paths, bone order and coordinate systems. See the [1.6 skeleton and prop specification (Chinese)](BEM_V1_6_SPEC.md).

### Cover and custom panel (all 1.x versions)

Both are optional. Use a PNG up to 8 MiB and a web directory with a nonempty `index.html` at its root. Add `preview` and `ui` paths next to `manifest` at the top of `project.json`, or supply them on the command line. Command-line paths are relative to the working directory and take precedence.

```powershell
.\BetterEndfieldNext.BemConverter.exe pack editable/project.json -o model.bem --preview cover.png --ui panel/
.\BetterEndfieldNext.BemConverter.exe extract-assets model.bem -o review
```

Use a new directory for `review`. The cover belongs to the whole package. Windows extracts assets by the installed filename and Android by the installation record. Both managers, the Windows overlay and the Android 11+ in-game card overlay support [custom panels (Chinese SDK reference)](BEM_WEB_UI.md). The two in-game author panels can control live drivers for the loaded package. The compact Android list uses native controls. Keep all settings accessible through the standard panel.

## 5. Validate and test

```powershell
.\BetterEndfieldNext.BemConverter.exe validate model.bem --report validate.json
```

| Question | Evidence |
| --- | --- |
| Is the file readable with valid references and selection rules? | Check `success` and `issues` in the `validate` report. Regular commands exit with 0 on success and 2 on failure |
| Are all intended combinations represented? | Check `selection_space` and defaults against the intended combinations. Requesting a `selection_plan` for a resource still validates the whole package |
| Does it render correctly in the game? | `render_verified: false` means the tool has no in-game evidence. Test in the game after importing and previewing |

**Leave normal validation enabled for acceptance testing.** Disabling model validation or forcing changes is for diagnostics. The first can temporarily clamp some out-of-range material values on load. The second changes how the runtime handles failed writes. Neither repairs the source package. The runtime can retain original parts or skip individual replacements. Read warnings even after a successful import.

1. **Import.** On Windows, import a BEM or ZIP under **Appearance** and enable a new package manually. On Android, use the third-party models page or open or share the file from a file manager. New packages are enabled by default. Check whether conflicting packages were disabled.
2. **Compare.** Check the world, character details and team screen. Change appearances and sliders, then check animation, shadows, materials and clipping. Equip independent weapons and trigger ultimate forms. A [model preview (Chinese)](BEM_PREVIEW.md) can play matching local animations. Verify physics and events in the game.
3. **Test updates.** Changes take effect at the next game launch by default. This development branch permits installing, updating and removing packages while playing. For live tests, enable hot swapping and restart the game once. Enable, update, switch and remove the model in the same scene, checking saved choices and restoration of the original.
4. **Check each platform.** Android 1.x legacy characters usually lack native World LOD0. Check UI LOD0 against World LOD1. Explicit resources use their own bindings. For 2.0, also enter the world without first opening character details. Upload in batches defaults to off. Turn it on to reduce upload peaks. Both modes keep texture dimensions and mip levels.

### Troubleshooting

| Symptom | First checks |
| --- | --- |
| Validation succeeds but the original remains | Is the package enabled? Which appearance is selected? Have changes taken effect? Are all operations `keep`? Has the target appeared? |
| One part disappears after a game update | Check donor, resource path, bone and material messages. Compare the live model with the [scene probe (Chinese)](MODEL_SCENE_PROBE.md) before re-exporting |
| Textures look wrong on a phone | Declare `semantic: normal` and the correct `normal_encoding` on normal maps. Use `xy-unorm` for XY only and `xyz-unorm` for XYZ. Reimport the original and check conversion warnings |
| Mobile preview and in-game sharpness differ | Check the source, loaded dimensions and mip levels. This branch keeps supported formats, prefers ASTC 4×4 for unsupported BC textures and falls back to RGBA32 as needed. Dimensions and mip levels are preserved. Recompression can introduce small differences |
| Hair is visible or clothing is clipped in first person | Check the first-person module and relevant weights, especially where head and body influences overlap |

See [Runtime behavior and compatibility](BEM_RUNTIME_COMPATIBILITY.en.md) for log messages, textures, memory use and partial fallback.

## 6. Publish and update

| Deliverable | Purpose | How to check it |
| --- | --- | --- |
| `model.bem` | One work, including its appearances and optional presentation files | `validate model.bem` |
| `model.zip` | One work with `manifest.json` and `payloads/` inside | `validate model.zip` |
| `collection.zip` | Several independent `.bem` files | `inspect collection.zip` and review `packages`, `partial` and `issues` |

```powershell
.\BetterEndfieldNext.BemConverter.exe pack-zip model.bem -o model.zip
.\BetterEndfieldNext.BemConverter.exe validate model.zip --report zip-check.json
.\BetterEndfieldNext.BemConverter.exe bundle first.bem second.bem -o collection.zip --report bundle.json
.\BetterEndfieldNext.BemConverter.exe inspect collection.zip --report collection-check.json
```

- **Single-model ZIP.** `pack-zip` converts a binary package to the standard layout and reads it back. When assembling manually, place `manifest.json` at the root and number resources consecutively from `payloads/0000.bin`. Use `preview.png` and `ui/index.html` without asset IDs in this manifest. Keep other `.bem` files out. See [section 14 of the format specification](BEM_FORMAT_SPEC.en.md).
- **Collection.** `bundle` validates each package and stores it as a ZIP member. It accepts up to 256 packages of at most 2 GiB each. Both the combined size and ZIP size are capped at 4 GiB. Package IDs must be unique even ignoring case. Inspecting an external collection excludes all members with a duplicate ID. Both clients import collections directly. See [Android import (Chinese)](ANDROID_BEM_ZIP_IMPORT.md).
- **Recheck the contents.** `unpack` produces an editable project for a single-model ZIP and valid `.bem` files for a collection. Compare appearances, bindings and resources after repacking. Compressed bytes can change.
- **Update an existing work.** Preserve `package_id`, the target kind and ID, and stable IDs for appearances, groups, choices, parameters and drivers. Display names can change. Create a fresh package ID for an independent alternative.

## 7. Check the delivery

- [ ] The actual files to be published passed validation. Collection members match the expected inventory.
- [ ] Original and default appearances, important combinations, slider endpoints and saved choices after updates have been checked. Untested platforms are identified.
- [ ] Missing features, borrowed resources, visible conversion changes and known issues are documented. AI-assisted reports separate tool results from in-game checks.
- [ ] Credits and license information are included. The package contains no unnecessary source projects, raw game assets, diagnostic logs or development credentials.

**End of document**
