# BEM 材质、滑条与驱动

> **动手前请完整读到文末「阅读完毕」。**
> AI 助手如遇分段显示，请从断点按顺序续读，看到结束标记再操作。绘制段借用的材质和驱动实际控制的材质可能分属两个部件。后文还会说明共享网格的影响范围，以及怎样复核切换外观后的实际槽位。

从已有 `.bem` 或可编辑工程出发，先查清材质来源，再改动一个可验证的目标。以下命令在 `skills/bem-creator/` 下运行。示例中的名字、编号和数值只演示写法，执行前用当前工程的证据替换。

| 想实现的效果 | 补丁位置 | 先确认什么 |
| --- | --- | --- |
| 固定颜色、高光、向量或关键字 | 绘制段的 `material_overrides` | 原生 Shader 的属性名、类型和关键字 |
| 调整遮挡、顺序或 Pass | 上述对象内的 `render_queue`、`shader_passes` | 需要改变的绘制段、Pass 的准确名称 |
| 让用户调节材质 | 根级 `parameters` 和绘制段的 `material_parameter_bindings` | 参数 ID、刻度、两端的实际效果 |
| 播放材质或形态动效 | 根级 `drivers` | 生效外观的接收部件与槽位，或已声明的形态参数 |

只保留原网格并替换贴图时，使用 [格式规范](BEM_FORMAT_SPEC.md)第 6 节的 `keep` 候选。那里的 `material_overrides` 是贴图槽数组，与本文的绘制段属性对象用途不同。仅移动挂件请看 [1.6 规范](BEM_V1_6_SPEC.md)第 8.1 节。

## 1. 查出准确位置

```sh
python scripts/bem_project.py audit input.bem
python scripts/bem_project.py audit input.bem --section draws --limit 12
python scripts/bem_project.py audit input.bem --section parameters
python scripts/bem_project.py audit input.bem --section drivers
```

先读概要的 `features`、`issues`，再核对各张表返回的 `items`。若有 `next_offset`，用 `--offset` 接着读。完整选项见[工程检查和补丁](BEM_PROJECT.md)。`features` 中的材质数量按绘制段统计。同一原生材质可出现多次，报告包含各个候选状态。

- `mesh` 和 `draw` 从 0 起，定位 `meshes[mesh].draws[draw]`。`when` 为这条绘制段自己的条件，未填写时显示 `true`。还要查看部件候选条件和选项限制，才能判断实际出场组合。
- `material_component`、`material_slot` 和 `material_name` 一起标识借用的原生材质。`resource` 是这个来源部件的显式资源 ID，旧式角色可为 `null`。同名材质可能属于其他资源。
- `target_components` 列出通过替换规则或旧固定外观引用此网格的部件。即使只按其中一个部件筛选，改动也会作用于这个网格的其他使用者。要隔离外观，应先在工程中分开网格或绘制段，再重新审计。
- 对照原生材质、场景探针记录或已核实的资源导出，确认属性、关键字和 Pass 确实存在。清单能表明包想写什么，无法证明某个 Shader 支持该写法。
- 若审计提示旧包有历史位移数据，材质工具只读识别并保留原值。按实际目标迁至 [1.6 骨架或道具偏移](BEM_V1_6_SPEC.md)，先确定节点、资源和局部坐标系，避免同一位移重复叠加。

## 2. 选择单处或多处修改

希望沿用已有值时，可先执行 `python scripts/bem_project.py export input.bem --section materials -o current.json`。保留要改的字段和精确选择器。跨作品复用时逐一核对实际对象和参数 ID。

**单处修改**可以直接使用原始绘制段片段。例如把下列内容存成 `surface.json`，命令中的 `0 2` 表示第一个网格的第三条绘制段。

```json
{
  "material_overrides": {
    "floats": {"_Smoothness": 0.22},
    "disable_keywords": ["_EMISSION"]
  }
}
```

```sh
python scripts/bem_project.py apply input.bem surface.json --draw 0 2 -o surface.bem
python scripts/bem_project.py audit surface.bem --section draws --mesh 0
```

`--draw M D` 配合补丁顶层的 `material_overrides` 或 `material_parameter_bindings` 使用。静态属性、材质滑条、渲染状态三种绘制段片段都可这样传入。驱动和参数直接放在补丁根级，单独修改时无需 `--draw`。

**多处修改**可在同一补丁中列地址或给精确条件。下例 `batch.json` 对一条绘制段写入渲染状态，并给同一资源的两条绘制段绑定同一参数。

```json
{
  "parameters": [
    {"id": "finish", "name": "表面光泽", "min": 0, "max": 100,
     "step": 1, "neutral": 50, "default": 50}
  ],
  "draws": [
    {
      "mesh": 0, "draw": 2,
      "material_overrides": {
        "render_queue": 3000, "shader_passes": {"DepthOnly": false}
      }
    },
    {
      "match": {"resource": "body", "material_name": "Cloth", "target_component": 1},
      "expect": 2,
      "material_parameter_bindings": {
        "floats": {
          "_Smoothness": {"parameter": "finish", "range": [0.18, 0.65]},
          "_Metallic": {"parameter": "finish", "range": [0.25, 0.08]}
        }
      }
    }
  ]
}
```

```sh
python scripts/bem_project.py apply input.bem batch.json -o batch.bem
python scripts/bem_project.py audit batch.bem --section draws
```

每条 `draws[]` 用 `mesh` 加 `draw`，或用非空 `match`。允许的筛选键为 `mesh`、`draw`、`material_component`、`material_slot`、`material_name`、`resource`、`target_component`、`when`。所有条件同时满足才命中。字符串区分大小写，`when` 按完整条件结构比较，`target_component` 检查它是否出现在 `target_components` 中。旧式角色没有显式 `resource` 时可改用部件和槽位。

`expect` 可选，表示应命中的绘制段数。零命中或数量不符会中止整个补丁。先检查审计结果，排除同名材质、条件分支和资源变动后再调整筛选条件。返回的 `draws` 只列出实际变更的位置，重复应用相同值时可为空。

## 3. 确认合并规则

- 静态属性和 Pass 按名称更新，省略的内容保留。`render_queue` 接受 −1 至 5000 的整数，−1 表示使用 Shader 默认队列。`shader_passes` 用原生 Pass 名和布尔值，区分大小写。透明队列本身不会改变混合、深度写入或裁剪方式。
- 关键字按名称合并。新补丁显式反转开关时，会从原来的反向列表移除并给出提示。一次补丁在同一绘制段同时启用和禁用相同关键字会失败，包括多个选择器命中同一处的情形。
- 同一属性的其他值按补丁顺序写入，最后一次指定的值生效。已存在的滑条绑定可只更新 `range`。新绑定需同时提供 `parameter` 和 `range`。引用的参数必须已经存在或在本次补丁声明。
- `parameters` 和 `drivers` 按稳定 `id` 更新，未指定字段沿用旧值，新 ID 追加到原列表末尾。一次补丁中同类 ID 只能出现一次。驱动的 `bindings` 如有提供，整组替换。`sound` 可以单独修改现有字段。
- 滑条支持 `floats` 和 `colors`。两端分别对应参数最小与最大刻度，允许递减或相等。颜色用两个四项 RGBA 数组。滑条计算结果覆盖同类型静态值。参数受 `available_when` 限制时检查中性刻度。若参数同时驱动形态，还要复核原形变帧的范围及步长。

材质补丁按需补上静态覆盖、渲染状态、参数、滑条绑定和驱动对应的能力，保留原有声明。1.6 工程继续保留骨架、绑定空间及道具偏移。详细范围、类型和能力名称见[格式规范](BEM_FORMAT_SPEC.md)第 10、12、13 节。

## 4. 绑定驱动

先确定一套能显示目标材质的外观，记录最终接收部件和装配后的槽位。驱动的 `component` 与 `material_slot` 作用于该部件的材质实例。条件绘制段的增减可能改变槽位，切换外观后逐项复核。仅凭材质来源编号或 `draw` 下标推测槽位可能控制到别的材质。

```json
{
  "drivers": [{
    "id": "trim_pulse",
    "name": "饰件亮度",
    "waveform": "sine",
    "playback": "loop",
    "default_playing": false,
    "base_frequency": 0.8,
    "bindings": [{
      "type": "material_float", "component": 1, "material_slot": 0,
      "property": "_EmissionWeight", "range": [0, 1.1]
    }]
  }]
}
```

将补丁存成 `motion.json`。下例在上一步的批量修改结果上继续处理。

```sh
python scripts/bem_project.py apply batch.bem motion.json -o motion.bem
python scripts/bem_project.py audit motion.bem --section drivers
```

- `material_float` 的 `range` 须递增。`material_color` 使用 `colors` 的两组 RGBA。`material_keyword` 使用 `keyword` 和 `threshold`。`morph_parameter` 或 `blend_shape` 用 `target` 引用已声明的参数 ID，范围在 0–1 内递增。多个驱动写入同一目标时，检查审计提示并分别测试开启和停止。
- 驱动可引用包中已有的音效载荷。例如对已有 `trim_pulse` 更新 `{"drivers":[{"id":"trim_pulse","sound":{"payload":13,"format":"ogg","gain":0.8}}]}`。仅在确认编号 13 对应包中已有的 OGG 音效后使用。`payload` 是载荷编号，`format` 为不带点的实际扩展名。编号和长度校验不能证明能解码，转码或重新打包后要复核编号与内容。此操作不会生成或播放音频。

## 5. 回读和交付

1. 核对 `materials` 内的 `changed`、`draws`、`parameters`、`drivers` 和 `capabilities_added`，同时查看顶层 `warnings`。确认共享网格和冲突提示都已处理，未指定的属性、外观和原有资源仍在。
2. 重新审计输出，核对每个受影响的资源和条件。遇到缺少参数、槽位不符、命中数量异常时，修正此次补丁并从原输入重新生成，使用新的输出路径。
3. 实机检查相关外观、世界和展示场景，分别观察滑条两端、中性值、驱动启动与停止、透明遮挡及切换后的恢复。交付时区分已通过的离线校验和待实机确认的效果。

**阅读完毕**
