# BEM Blender exporter

The **BEM** sidebar has two independent exports. **Export BEM project** writes
an editable project for BEM Tools. **Export motion samples** writes a local
animation recording for the BEM 2.0 `motion-delta` command.

## 动作采样

选中骨架，在 **BEM → Motion samples** 里选择坐标约定和帧范围，按
**Export motion samples** 导出原动作 `reference.json`。修改动作并写入关键帧后，
用相同的选骨、坐标和路径设置导出 `edited.json`。姿态模式优先使用选中骨骼，
未选骨骼或处于物体模式时采样整套骨架。采样使用当前生效的动画、约束和 IK，
无需模型目录或角色 ID。下方命令中的 `123` 要换成完整场景探针记录的动作状态 ID。

## Export a motion edit

1. Select one armature. In Pose Mode, select the bones to change. With no
   selection, or with **Prefer selected pose bones** off, the exporter samples
   all bones. Object Mode always samples the whole rig.
2. Set the timeline or enable Blender's preview range. **Custom frame range**
   overrides both. **Frame step** defaults to one. The final frame is always
   included. A single frame produces one key at `t = 0`.
3. Check **Local axes**, **Meters per unit** and the game paths below. Export
   the original animation to `reference.json`. Key the edits, then export
   `edited.json` with the same path, axis and unit settings. Keep the same
   motion phase at both ends. Both files use normalized time from 0 to 1.
4. From the repository root, compare the recordings. Replace `123` with the
   signed `characters[].animation.state_id` from a full scene probe.

```sh
python -B tools/CustomModel/bem_tool.py motion-delta reference.json edited.json --state-id 123 --target world -o plan.json
python -B tools/CustomModel/bem_tool.py upgrade old.bem -o motion.bem --prefab-plan plan.json
```

Use `--target ui` for a UI model. If needed, pass `--animator Root/Animator`
and `--layer 0` to `motion-delta`. Inspect the generated tracks before
upgrading a package. Only matching paths with changes contribute tracks.

### Bone paths

Paths start below the target Prefab root and use `/`. **Path prefix** adds
missing ancestors above the Blender root bone. **Bone map JSON** accepts a
UTF-8 file mapping Blender bone names to full relative game paths. For example,
this map places the Blender bone `Hip` at `Root/Bip001` and renames its child.

```json
{
  "Hip": "Root/Bip001",
  "Hand.L": "Root/Bip001/Bip001_L_Hand"
}
```

An explicit mapping replaces the prefix for that bone. Unmapped descendants
inherit the mapped parent path. Duplicate output paths stop the export.
Changing a path does not change its parent space or retarget bone roll.

### Local transforms

Each `bones[path]` array stores `t`, `position` in meters, a unit quaternion
`rotation` in XYZW order and dimensionless `scale`. A child uses the inverse
of its evaluated parent's pose matrix multiplied by its own evaluated pose
matrix. This includes rest transforms, constraints, IK and NLA. Root bones
use armature space. Object motion and armature object scale are excluded.

- **Blender Z up** assumes local +Y forward and +Z up. It converts to Unity
  +Z forward and +Y up by swapping Y and Z in both matrix bases.
- **Unity Y up** preserves the local axes of a rig already aligned with the
  game. **Meters per unit** applies in both modes. Zero uses Blender's scene
  unit scale. Enter 1 for positions already measured in meters.
- Check bone axes against the game rig before sampling. FBX import options
  can change local orientations. A single axis swap cannot undo per-bone
  corrections. Shear is approximated and listed in `metadata.approximated_shear`.
  A singular parent cannot supply a local transform.

Sampling restores the frame, subframe and editable rig transform channels.
Blender still runs normal frame-change handlers during evaluation. Key changes
before exporting so the animation can be evaluated at each sampled frame.

## Export an editable model project

1. Install `bem_exporter` as a Blender add-on.
2. Set the catalog JSON, output directory and character ID in the **BEM** panel.
3. Name replacement objects `BEM_C0`, `BEM_C1`, and so on, or set the object
   custom property `bem_component_id`.
4. Bind the mesh to the catalog bone names and give it an active UV layer.
5. Click **Export BEM project**.
6. Build the project with BEM Tools.

```text
BetterEndfieldNext.BemConverter.exe build <exported-directory>/export.bemproj.json
```

The first version supports the verified 16/12/12 vertex layout, fixed
appearances, and explicit texture identities. For a texture replacement, set
`bem_original_name` on the Blender image to the original game texture name;
`bem_semantic=normal` and `bem_normal_encoding=xyz-unorm` may be set for normal
maps. Unsupported layouts and missing bone weights are rejected during export.

For advanced packages, set the scene properties `bem_option_groups_json`,
`bem_component_rules_json`, and optionally
`bem_selection_constraints_json`. An existing BEM 1.3 deformation JSON can be
selected with `bem_deformations_path`; the add-on copies it into the task
workspace and lets the normal CLI validate it.

The exporter does not include game character reference models. Authors provide
their own Blender reference or local template. Option groups and shape sliders
remain advanced project features for now.
