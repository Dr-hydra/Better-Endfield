# BEM 1.6 骨架、整体位置与道具校准

> **动手前请完整读到文末「阅读完毕」。**
> AI 助手遇到分段显示时请从断点续读，看到结束标记再操作。源姿态、目标姿态与每个网格的蒙皮表采用不同顺序。持物拟合得到的变换也需要换算到挂点坐标才能写入。

**旧包迁移。** 当前运行时忽略 1.5 的 `root_offset` 与 `visual_root_offset`，其他功能仍按原声明处理。请先定位实际根与父坐标系，再按本页流程把目标位置写进 1.6 骨架。2.0 单根作品另见 [2.0 指南](BEM_V2_AUTHORING.md)。

在 `skills/bem-creator/` 目录运行命令。以下路径、数值和资源 ID 仅演示写法，执行前请用实测数据替换。先读[骨架与挂点规范](BEM_V1_6_SPEC.md)，再检查现有工程。

```sh
python scripts/bem_project.py audit input.bem --deep --section rig
python scripts/bem_project.py audit input.bem --deep --section rig --resource world
```

- 先运行第一条命令，从 `items` 取得真实资源键后替换第二条命令中的 `world`。旧式角色用 `target.world_resource`、`target.ui_resource` 的**实际值**。显式资源用 `target.resources[].id`。同一角色的 World、UI、其他资源分别核对。
- 概览中的 `features.drivers` 只统计顶层动效控制器，节点的动画映射另看各自的 `driver`。`--section rig` 的 `items` 按资源列出 `root` 和蒙皮表摘要，换用 `nodes`、`palettes`、`props` 可逐项核对。普通审计只读结构。`--deep` 还核对载荷字节数、TRS、跟随轴、矩阵数值和可逆性，并列出静止姿态。`issues` 中的 `path` 指向问题字段或记录。
- `rest_closure` 标为未测量，表示仍需提供实测世界矩阵。清单无法证明原生路径存在、挂点唯一或动作正常。

## 1. 调整角色整体位置

已有完整 1.6 骨架时，把以下内容存为 `move.json`。例如原目标根位置为 `[0, 0.12, 0]`，父节点局部 Y 轴朝上且缩放为 1，要抬高 4 厘米就写 `[0, 0.16, 0]`。保留未改动的 X、Z 实测值。

```json
{
  "rig": {
    "resources": {
      "world": {
        "root_translation": {"path": "Root/Bip001", "position": [0, 0.16, 0]}
      }
    }
  }
}
```

```sh
python scripts/bem_project.py apply input.bem move.json -o moved.bem
python scripts/bem_project.py audit moved.bem --deep --section rig
```

`root_translation` 仅用于补丁。它按 `root_path` 精确核对根，把**相对父节点的绝对局部位置（米）**写入目标 TRS。重复应用同一位置不会累加。源姿态、旋转、缩放、顶点和原绑定矩阵保持不变。移动原生根时，脚本会把 `identity` 改为 `retarget_source`。位置未改的现有根和自有根保留原驱动。同一补丁还提供根的完整 `target_rest` 时，最终位置以 `root_translation.position` 为准。

- 只移动该根实际带动的骨骼、蒙皮与挂点。静态网格、独立 Renderer、另一棵骨架和独立道具分别验证。只纠正持物姿态看第 4 节。
- 仅校准高度时，先保留原绑定矩阵。按移动后的骨骼重新计算逆绑定可能抵消位移，把同一移动再烘入顶点可能叠加两次。
- 迁移历史位移前确认原节点、作用范围和父坐标系一致，从未改动的目标位置计算一次。在补丁顶层与 `rig` 同级写 `"migrate_legacy_root": true`，并为**结果中的每份骨架**提供 `root_translation`，无需移动的填原目标位置。核实覆盖范围后再撤下旧设置。缺少骨架时先按下一节准备完整数据。

## 2. 新建或局部修改骨架

已有 1.6 骨架时，用 `python scripts/bem_project.py export input.bem --section rig -o rig.json` 导出可回填的结构。矩阵按行显示。新增骨骼的槽位可以超出原生供体表，必须能在每个接收资源的 `bone_paths` 和对应的绑定矩阵中找到。

下表各项都写在 `rig.resources[资源ID]` 内。修改已有骨架时只提交需要变更的项。

| 键 | 提供的数据 |
| --- | --- |
| `nodes` | 完整有序节点表，字段同规范第 3 节。父节点在前，第一项为唯一根。重排时按路径保留已有 TRS。更换父节点还需给出新父坐标系下的目标 TRS |
| `source_rest` | 以原生 `source_path` 为键的 TRS。只给原生映射节点，来源须为原始静止姿态 |
| `target_rest` | 以目标 `path` 为键的 TRS，包含新增节点。修改某一轴时仍提供该节点完整的 10 个值 |
| `drivers` | 目标路径 → 标准驱动对象，如 `{"Root/Helper":{"mode":"follow_source","source_path":"Root/Hand"}}`。跟随源必须已先声明 |
| `palettes` | 组件 ID 字符串 → `{"bone_paths":[...],"bindposes":[...]}`。可用同一静止帧的 `bone_world` 与 `renderer_world` 代替 `bindposes` |
| `prop_offsets` | 标准道具规则数组，按挂点路径和可选道具名合并，见第 4 节 |

TRS 顺序为平移 XYZ、单位四元数 XYZW、正均匀缩放 XYZ。每条 40 字节。首次建骨架时必须在同一补丁内覆盖全部蒙皮资源，提供各自的完整节点、双份姿态和每个蒙皮组件的绑定数据。源姿态载荷不能为空，每份骨架至少需要一个真实原生映射。静态组件省略骨架和蒙皮表。1.6 使用组合工程，工具不会猜测缺失的路径、姿态或渲染器变换。

`bone_paths` 的顺序对应实际蒙皮索引，不能用原生 `bone_names` 的数量或顺序代替。绑定矩阵和骨骼世界矩阵可以按表顺序给出，也可用完整路径为键逐一提供。已有组件仅改矩阵时可沿用原路径表。更改顺序后另行核对顶点蒙皮索引，脚本不会重排顶点流。

下面的最小补丁适用于仅有一个蒙皮组件的虚构工程。资源 `body` 的组件 `1` 只绑定一根骨骼。静止时 Renderer 比骨骼沿世界 X 多偏移 2 厘米，脚本据此计算绑定矩阵。

```json
{
  "rig": {"resources": {"body": {
    "nodes": [
      {"path": "Rig", "parent": null, "source_path": "Rig", "driver": {"mode": "identity"}}
    ],
    "source_rest": {"Rig": [0, 0.1, 0, 0, 0, 0, 1, 1, 1, 1]},
    "target_rest": {"Rig": [0, 0.1, 0, 0, 0, 0, 1, 1, 1, 1]},
    "palettes": {"1": {
      "bone_paths": ["Rig"],
      "bone_world": {"Rig": [[1,0,0,0],[0,1,0,0.1],[0,0,1,0],[0,0,0,1]]},
      "renderer_world": [[1,0,0,0.02],[0,1,0,0.1],[0,0,1,0],[0,0,0,1]]
    }}
  }}}
}
```

## 3. 核对绑定矩阵

```sh
python scripts/bem_rig.py check-bindpose rest.json
python scripts/bem_rig.py check-bindpose rest.npz --tolerance 0.00002
```

每次检查一个资源的一个网格。输入对象包含 `bone_world`、`bindposes` 两组 K×4×4 矩阵和一个 4×4 的 `renderer_world`。可附 `bone_paths` 定位路径。JSON 采用数学行、列向量、最后一列为平移。原始 BEM 矩阵按列存储，每条 64 字节，读取时要还原为数学行。

检查式为 `inverse(renderer_world) × bone_world[i] × bindposes[i] ≈ I`。至少核对一次非单位 Renderer。默认报告最大元素误差与最差索引，`status: measured` 仅表示测量完成。按项目精度指定 `--tolerance` 后，超差返回 1。输入错误返回 2。

## 4. 校准武器或道具

```sh
python scripts/bem_rig.py fit-attachment current.json reference.json
python scripts/bem_rig.py fit-attachment current.npy reference.npy --base-local base.json --resource world --anchor-path Root/Hand/Slot --prop-name Weapon
```

两组输入分别是当前、期望的手在道具局部空间的样本，每组形如 N×4×4，单位米。按同一只手、道具、挂点和持握动作分别取样，矩阵为 `inverse(道具世界矩阵) × 手世界矩阵`。剔除换装与攻击过渡帧，检查 `max_spread_mm`、`max_spread_deg` 和校正残差。默认使用全部样本。按测量精度可传 `--position-mm` 或 `--angle-deg` 选取多数稳定样本。单帧无法验证稳定性。

`--base-local` 提供**未加补偿时道具相对挂点**的 4×4 变换或 10 个 TRS 数值。缺失时仅报告道具自身坐标中的变化，不能直接写进包。提供基线、资源和挂点时，输出的 `patch` 对象可单独保存为统一补丁。请核实基线与测量帧一致。

同一挂点有多件道具时分别给出精确的 `prop_name`，去掉 Unity 添加的 `(Clone)`。无名称时该挂点只能有一个活动直接子对象。更新同一规则只改提交的通道。支持单独声明道具偏移，若同时有蒙皮 `replace` 且无骨架，请留意 `rig.prop_only_replace` 警告并实机确认该版本的绑定行为。

## 5. 回读验收

独立命令输出 JSON。JSON 只需 Python 标准库，读取 `.npy` 和 `.npz` 才需要 NumPy。Python 集成可调用 `audit_rig(manifest, read_payload=None)`、`apply_rig(manifest, fragment, read_payload, add_payload)`。后者传入 `rig` 键内的对象，在内存更新清单并返回 `changes`、`warnings`。回调分别为 `read_payload(id) -> bytes` 和 `add_payload(bytes) -> int`，旧载荷保留给其他引用。

- [ ] 另存新包并深检回读，确认改动仅覆盖预期资源、组件和挂点。
- [ ] 分别在 World、UI 检查站立、移动、攻击、持物、热切换及恢复原模型。

**阅读完毕**
