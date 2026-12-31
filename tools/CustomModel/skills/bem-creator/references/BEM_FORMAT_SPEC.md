# BEM 格式规范（1.0–1.6）

> **动手前请完整读到文末「阅读完毕」。**
> 如果你用 AI 辅助制作，请让它分段续读，看到文末标记后再操作。前半篇给出字段和载荷布局，后半篇定义材质、动效、ZIP 与游戏版本基线。漏读第 15 节，旧包能打开，重新打包时却可能缺少必填的基线。

BEM（Better Endfield Next Model）是《终末地》的角色与武器模型替换包，扩展名为 `.bem`。Windows 与 Android 可以读取同一文件，但各自需要能匹配游戏资源的目标声明。

两端管理器、Windows 游戏悬浮窗及 Android 11 及以上的游戏悬浮窗卡片模式可读取模型包的可选网页资源，详见 [BEM 自定义详情页规范与 JavaScript SDK 参考](BEM_WEB_UI.md)。网页协议独立于 BEM 二进制格式版本。

**范围。** 本文定义 1.x。开发分支另有 [2.0 实验格式](BEM_V2_AUTHORING.md)，它使用 `major=2, minor=0` 和清单 `schema=2`，可沿用固定外观或可组合规则。读取版本时同时检查主、次版本，不能把 2.0 当成 1.0。

### 从工程到发布

| 你正在做什么 | 到哪里核对 | 先确认什么 |
| --- | --- | --- |
| 新建工程或转换已有 Mod | [创作者指南](BEM_CREATOR_GUIDE.md)、第 1、3、15 节 | 包 ID、游戏版本基线、所需能力 |
| 选定角色、武器或大招 | 第 4 节、[1.4 多资源目标](BEM_V1_4_SPEC.md) | 目标结构、资源平台、供体组件 |
| 做服装切换、换色或滑条 | 第 5、6、9、10 节 | 默认状态有效，每个合法状态只选中一个候选 |
| 导出网格、蒙皮和贴图 | 第 7、8、11 节、[1.6 骨架与动画映射](BEM_V1_6_SPEC.md) | 下标、字节数、骨骼顺序和最坏状态预算 |
| 调材质、做动效或自定义详情页 | 第 12、13、3.1 节、[详情页 SDK](BEM_WEB_UI.md) | 属性名、受控参数、停止后的恢复值 |
| 自行写入容器或分发 | 第 2、14、15 节、[运行时兼容说明](BEM_RUNTIME_COMPATIBILITY.md) | 二进制与 ZIP 的载荷编号、目标平台实测 |

本文的 JSON 示例都是**独立片段**。把相应字段并入 `project.json` 的 `manifest`，再用工程中的实际编号替换示意值。包只声明原始资源名，运行时默认识别 `(Clone)`。热切换、分片上传、资源回收与开发者探针由运行时或用户设置控制，无需添加包字段。

作者工具的写入和校验实现位于 `tools/CustomModel/` 下的 `bem_v1.py`、`bem_v11.py`、`bem_v13.py`、`bem_v14.py`、`bem_v15.py`、`bem_v16.py` 及 `bem_projects.py`。原生读取器位于 `native/modules/custom_model/bem.cpp`。

## 1. 版本

先区分四个值。二进制头的 `minor` 表示格式版本，清单的 `version` 是作品展示版本，`game_baseline` 是制作时的游戏资源版本，`bem_tool.py --version` 显示创作工具版本及支持的格式。

| 最早格式 | 使用场景 | 需要声明的能力 |
| --- | --- | --- |
| 1.0 | 整套固定外观 `appearances` | `fixed-appearances` |
| 1.1 | `option_groups`、`component_rules`、条件 draw 和原网格贴图替换 | `composable-options`。覆盖 `keep` 贴图另加 `keep-material-textures` |
| 1.2 | 贴图槽、分资源骨骼别名、32 字节蒙皮、提高预算 | 按需追加 `texture-slots`、`resource-bone-aliases` |
| 1.3 | 形态参数与位置增量 | 参数用 `body-parameters`，形变用 `mesh-position-deltas`，选项驱动另加 `option-morphs-v1` |
| 1.4 | 显式资源和平台、静态网格 | `multi-resource-targets`，静态网格另加 `static-meshes` |
| 1.5 | 材质属性、渲染状态、材质滑条、动效 | 按需追加 `material-overrides-v1`、`material-render-state-v1`、`material-parameter-bindings-v1`、`dynamic-drivers-v1` |
| 1.6 | 完整骨架、根节点位置、动画映射、原生道具偏移 | 按需追加 `skeleton-v1`、`skeleton-animation-retarget-v1`、`prop-offsets-v1` |

1. 写入器按内容选择能表达功能的最低版本。1.x 原生读取范围为 1.0–1.6。旧头版本无法承载新能力。第 14 节的 ZIP 封装适用于全部版本。
2. 保留工具生成的基础能力 `native-materials`、`palette-u8`、`indices-u32`，再选择一种外观模式。1.1 及以上必须声明 `composable-options` 并移除 `fixed-appearances`。使用 ASTC 贴图时加入 `texture-astc`。
3. 从 1.4 起，`target.resources` 和 `multi-resource-targets` 成对出现。1.5 和 1.6 仍可用旧式角色目标。全包只用一种目标结构。
4. 能力名不可重复。缺少必需能力或使用未知名称会导致校验失败。部分可选能力允许预先声明，但可能提高最低版本或触发配套字段检查。

## 2. 二进制容器与载荷编号

直接用工具打包时，将网格、索引、贴图等文件按顺序列在工程的 `payload_files` 中。列表下标就是清单引用的载荷（Payload）ID，从 0 开始。

自行写入时，文件按 40 字节 Header、UTF-8 JSON Manifest、Payload 目录、连续载荷字节排列。整数全部小端，结构无填充，文件最大 2 GiB，没有文件哈希字段。

| Header 偏移 | 类型 | 字段 |
| --- | --- | --- |
| 0 | byte[8] | magic `42 45 4D 00 50 4B 47 00`（`BEM\0PKG\0`） |
| 8 | uint16 | major = 1 |
| 10 | uint16 | minor = 0–6 |
| 12 | uint32 | header_size = 40 |
| 16 | uint64 | file_size，等于实际文件长度 |
| 24 | uint64 | manifest_size，1 字节..4 MiB |
| 32 | uint32 | payload_count |
| 36 | uint32 | flags = 0 |

每个目录项占 32 字节，目录下标与清单的 Payload ID 对应。

| 项内偏移 | 类型 | 字段 |
| --- | --- | --- |
| 0 | uint32 | codec 为 0 时使用 raw，1 时使用 Zstd |
| 4 | uint32 | reserved = 0 |
| 8 | uint64 | offset（文件绝对偏移） |
| 16 | uint64 | stored_size |
| 24 | uint64 | decoded_size |

- 每个载荷的解压长度为 1 字节至 512 MiB。raw 的两个长度相等。
- 目录按偏移排列。第一块紧接目录，后续块紧接前一块，不允许间隙、重叠、越界或尾随字节。
- Zstd 必须是独立单帧、无字典、带准确内容长度。压缩等级不影响兼容性。压缩无收益时写 raw。
- 字节相同的数据共享同一个 Payload ID。

例如清单长 1,024 字节、目录有 3 项，则首个载荷的文件偏移为 `40 + 1024 + 3 × 32 = 1160`。后续偏移逐项累加 `stored_size`。单模型 ZIP 与包含多个 `.bem` 的合集 ZIP 见第 14 节。

## 3. Manifest 通用规则

- JSON 不允许重复键或 NUL，嵌套不超过 48 层。下标与计数字段通常为 UInt32。`srgb` 是布尔值，材质、姿态和驱动可用浮点数，`render_queue` 等例外按各节取值。
- 稳定 ID 匹配 `[A-Za-z0-9][A-Za-z0-9_.-]{0,95}`，区分大小写。除另有规定外，名称和身份字符串最多 256 UTF-8 字节。
- 网格、贴图与载荷按各自的数组下标引用。选项、参数和显式资源按稳定 ID 引用。不要写入本机绝对路径或运行时地址。
- 清单可保留普通扩展元数据。具有固定字段集合的对象仍须按定义填写。影响渲染的新语义需要对应能力或版本。

### 清单根级字段

| 字段 | 说明 |
| --- | --- |
| `schema` | 固定 `1` |
| `package_id` | 包身份，发布更新时保持不变 |
| `name`、`author`、`version` | 显示名、作者、显示版本 |
| `required_capabilities` | 必需能力数组 |
| `target` | 角色或武器目标，见第 4 节 |
| `meshes` | 网格资源，最多 4096 |
| `textures` | 贴图资源，最多 4096 |
| 1.0 `default_appearance_id`、`appearances` | 固定外观，见第 5 节 |
| 1.1+ `option_groups`、`component_rules`、可选 `selection_constraints` | 组合选项，见第 6 节 |
| 1.2+ 可选 `texture_slots` | 见第 9 节 |
| 1.3+ 可选 `parameters`、`mesh_deformations` | 见第 10 节 |
| 1.5+ 可选 `drivers` | 第 12、13 节另列 draw 内的 `material_overrides` 与 `material_parameter_bindings` |
| 1.6 目标扩展 | `target.skeletons` 与 `target.prop_offsets`，详见[骨架规范](BEM_V1_6_SPEC.md) |
| `game_baseline` | `pack` 和 `convert` 创建新包时需要。旧包缺失时按最新版本处理，见第 15 节 |
| 全版本可选 `preview`、`ui` | 包级封面与自定义详情页载荷引用，见第 3.1 节 |

### 3.1 包级展示资源（全部 1.x 版本）

模型包可独立提供一张封面和一个自定义详情页。两项能力均为可选展示元数据，仅添加展示资源无需提高模型格式次版本。`required_capabilities` 中不得加入 `preview` 或 `ui`。资源仍计入所在容器的容量限制。

WPF 管理器、Android 管理器与 Windows 游戏悬浮窗均可打开包内网页。Android 游戏悬浮窗沿用原生界面。两个管理器的网页只编辑已保存的配置，运行中的动效控制见 [SDK 第 4.3 节](BEM_WEB_UI.md#43-动态驱动器)。

| 资源 | 二进制清单顶层字段 | 原生 ZIP 容器 |
| --- | --- | --- |
| 包级封面 | `preview` 引用 PNG 载荷，解码后文件大小不超过 8 MiB | 根目录的 `preview.png` |
| 自定义详情页 | `ui` 引用 ZIP 载荷，归档根目录须有非空 `index.html` | 直接展开为 `ui/`，入口为 `ui/index.html` |

二进制字段值为 UInt32 载荷目录索引，索引 0 有效。未提供资源时省略对应字段。去重、裁剪或重排载荷时必须同步重映射两个引用。原生 ZIP 清单必须省略这两个字段，具名文件不占用编号载荷。

网页 ZIP 载荷本身及其全部文件的解压后总大小分别不得超过 512 MiB。创作工具接受的独立网页归档最多包含 8192 个文件。原生 ZIP 总条目数限制同时计入清单、编号载荷、封面及网页文件。网页文件使用相对路径，压缩方式为 STORED 或 DEFLATE。不接受加密、符号链接、目录越界或忽略大小写后重名的文件。

`appearances[].preview` 和 `option_groups[].choices[].preview` 均为非法字段。校验器拒绝含有这些字段的模型包，不执行迁移。各选项专用图片应放在网页资源目录中。页面接口见 [自定义详情页规范与 JavaScript SDK 参考](BEM_WEB_UI.md)。

## 4. 选择目标结构

**普通角色** 可用下面的旧式目标。**武器、静态网格或多个独立 prefab** 使用 [BEM 1.4 扩展规范](BEM_V1_4_SPEC.md)的显式资源表。需要骨架映射时，两种结构都能加入 [BEM 1.6 扩展](BEM_V1_6_SPEC.md)。

```json
{
  "target": {
    "character_id": "chr_0013_aglina",
    "platform": "windows-x64",
    "profile_id": "aglina.windows", "revision": "20260918", "snapshot": "",
    "world_resource": "chr_0013_aglina_postmodel",
    "ui_resource": "chr_0013_aglina_uimodel",
    "components": [
      {"id": 0, "mesh_name": "S_actor_example_body_01_lod0", "original_index_count": 300,
       "bone_names": ["Bip001_Pelvis"], "materials": ["M_actor_example_body_01"]}
    ]
  }
}
```

- `character_id` 填完整角色 ID，一个旧式包只对应一个角色。`platform` 固定为 `windows-x64`，Android 也读取该值。
- `world_resource` 是场景模型根（通常为 `*_postmodel`），`ui_resource` 是详情模型根（通常为 `*_uimodel`）。两者必须不同。
- `profile_id`、`revision` 和 `snapshot` 记录资料来源。旧式目标允许空 `snapshot`，显式目标要求非空。
- `components` 按顺序列出所有替换、保留、隐藏和只提供骨骼或材质的组件。工具接受 1–64 项，`id` 从 0 连续编号。供体组件（donor）为其他组件提供原生骨骼或材质。
- `mesh_name` 填完整的原生 LOD0 Mesh 名，同一旧目标内唯一。`original_index_count` 为原 Mesh 全部子网格索引数之和，必须是 3 的正倍数。上例的 300 表示 100 个三角形。
- `bone_names` 按原生槽位顺序列出至多 65,536 个骨骼名。`materials` 按原生顺序列出至多 256 个材质名。旧式角色从 1.2 起可用第 9 节的 `bone_name_aliases`。

常规替换复用游戏的原生材质与 bindpose。启用 1.6 骨架扩展时，包提供目标骨架和各网格的绑定矩阵。两种方式都沿用游戏的原生 Shader。

## 5. 1.0 固定外观

每个外观独立列出目标的所有组件，互不继承。下例假设目标有三个组件，默认外观 ID 必须存在于 `appearances`。

```json
{
  "default_appearance_id": "outfit-b",
  "appearances": [
    {"id": "outfit-b", "name": "另一套服装", "description": "固定状态",
     "components": [{"target": 0, "operation": "replace", "mesh": 0},
                    {"target": 1, "operation": "keep"},
                    {"target": 2, "operation": "hide"}]}
  ]
}
```

可声明 1–64 个外观。`operation` 取 `replace` 时用 `mesh` 指向网格表下标，`keep` 保留原网格，`hide` 隐藏组件。保存选择时使用外观 ID。

## 6. 1.1+ 组合选项

移除 `default_appearance_id` 和 `appearances`，改用以下结构。服装 A 保留原网格。选 B 才显示第二组，`on` 替换网格，`off` 隐藏该部件。

```json
{
  "option_groups": [
    {"id": "outfit", "name": "服装", "default": "a",
     "choices": [{"id": "a", "name": "外观 A"}, {"id": "b", "name": "外观 B"}]},
    {"id": "part21", "name": "局部部件", "default": "on",
     "available_when": {"eq": ["outfit", "b"]},
     "choices": [{"id": "on", "name": "显示"}, {"id": "off", "name": "隐藏"}]}
  ],
  "component_rules": [
    {"target": 0, "candidates": [
      {"when": {"eq": ["outfit", "a"]}, "operation": "keep"},
      {"when": {"eq": ["part21", "on"]}, "operation": "replace", "mesh": 0},
      {"when": {"eq": ["part21", "off"]}, "operation": "hide"}
    ]}
  ]
}
```

### 选项与条件

- 每组有稳定的 `id`、显示 `name`、默认值 `default` 和互斥的 `choices`。最多 64 组，每组上限见第 11 节。组合总数没有单独上限。1.1/1.2 至少有一组。1.3 及以上没有离散选择时，可填空数组并使用无条件规则。
- `available_when` 只能引用前面的组。组不可用时隐藏并保留保存值，求值时该组的每个 `eq` 都为假。重新可用时恢复原值。
- 可选的 `selection_constraints` 是条件数组，全部成立才是合法组合。默认组合必须合法。用它排除来源 Mod 永远无法到达的状态。
- 条件可用 `true`、`false`、`{"eq":["组","选项"]}`、`{"all":[...]}`、`{"any":[...]}` 和 `{"not":条件}`。深度最多 16，`all` 与 `any` 各含 1–32 个子项。条件求值不执行源 INI、表达式或 Shader。

### 部件规则

`component_rules` 按目标编号 0 到 N−1 排列。每个合法组合下，每个部件都必须**恰好命中一个** `keep`、`hide` 或 `replace` 候选，且 `replace` 至少选中一条 draw。创作工具通过决策图验证覆盖与互斥，节点上限为 250,000。对复杂预算计算，工具可使用保守上界，详见第 11 节。

### 保留网格并换贴图

声明 `keep-material-textures`，在 `keep` 候选内填写下列**数组**。这里的 `material_overrides` 与第 12 节的 draw 属性对象用法不同。

```json
{"operation": "keep", "material_overrides": [
  {"material_slot": 0, "material_name": "原生材质名", "textures": [0]}]}
```

`material_slot` 按目标组件的原生材质表定位，名称必须匹配。槽位不可重复，每项至少引用一张贴图。`hide` 和 `replace` 候选不带这个字段。

### 保存与读取

保存格式是 `组:选项&组:选项`，例如 `outfit:a&part21:on`。省略的组取 `default`。发布包保留所有候选资源，支持 A → B → A 切换。加载时按选择读取网格、索引和贴图。选中网格有形变时，还会准备可供后续动画采样的帧，见第 10 节。

## 7. 网格、蒙皮与绘制段

先按一个顶点写清每条流的字节布局，再用顶点数算出载荷大小。`mesh` 是网格表下标，`payload` 是载荷下标，`component` 指向第 4 节的原生组件表。

| 字段 | 规则 |
| --- | --- |
| `vertex_count` | 1–1,048,576 |
| `index_size` | 2 或 4（UInt16/UInt32），每个索引小于 `vertex_count` |
| `streams` | 蒙皮网格 3 项，1.4+ 静态网格 1–3 项。每项 `{"stride":N,"payload":ID}`，stride 1–64 字节。长度等于 `vertex_count × stride` |
| `attributes` | 每项 `[semantic, format, dimension, stream, offset]`，取值为 Unity `VertexAttributeDescriptor` 的枚举 |
| `bones` | 蒙皮网格的局部骨骼表（palette）含 1–256 项。静态网格用 `[]` |
| `draws` | 有序绘制段。工具按每个选中网格计算同时生效的 draw，最多 256 条。候选数量见第 11 节 |
| 1.0：`indices`、`index_count` | 整个网格一条索引 payload |

### 顶点属性

- 最多 16 项。semantic 0–13 且不重复。dimension 1–4。stream 0–2。
- format 0–11 的元素字节数依次为 `4,2,1,1,2,2,1,1,2,2,4,4`。同一流内按声明顺序紧密排列，offset 等于前面属性大小之和，总和等于 stride。
- 运行时使用包内的声明构建新网格，不要求与原 Mesh 布局相同。

### 蒙皮流（stream 2）

只允许下列三种布局，BlendIndices 必须是最后一个属性。静态网格不使用蒙皮属性。

| stride | 声明 | 说明 |
| --- | --- | --- |
| 4 | `[13,6,4,2,0]` | UInt8×4 骨骼索引，刚性蒙皮，只用第一个索引，权重 1 |
| 12 | `[12,4,4,2,0]`、`[13,6,4,2,8]` | UNorm16×4 权重 + UInt8×4 索引 |
| 32（1.2+） | `[12,0,4,2,0]`、`[13,10,4,2,16]` | Float32×4 权重 + UInt32×4 索引，权重非负、有限 |

例如 300 个顶点使用 stride 12，蒙皮载荷长度为 `300 × 12 = 3600` 字节。Float32 权重非负且有限，总和为 `1 ± 0.01`。UNorm16 四项整数和与 65,535 的差不超过 655。工具会核对所有索引，未用槽建议填 0。运行时可归一化正的有限权重和，各资源实际支持的影响数见[兼容说明](BEM_RUNTIME_COMPATIBILITY.md)。

### 骨骼表 `bones`

```json
{"component": 0, "index": 17, "name": "Bip001_Head"}
```

沿用原生绑定时，顶点里的索引指向 `bones` 数组。上例这条记录取组件 0 的第 17 号骨骼，假设该槽的实际名称为 `Bip001_Head`。每项的 donor 部件、索引和名称必须与 target 表及实际游戏资源一致。创作工具要求表长不超过 256。源数据的 16 位骨骼索引可离线重映射，超限时应拆分或调整实际用骨，切勿直接截断编号。骨骼来源和材质来源可以是不同部件。

使用 [1.6 包内骨架](BEM_V1_6_SPEC.md)时，蒙皮索引按接收部件各资源的 `bone_paths` 和 `bind_space` 解释。新增骨骼的槽位可以超出原生供体表。共用网格要对每份实际绑定表都有效。

### 绘制段 `draws`

1.0 在网格级保存一条完整索引流。`start` 按索引个数计，起点为 0。

```json
{"start": 0, "count": 300, "material_component": 1, "material_slot": 0,
 "material_name": "M_actor_example_body_01", "textures": [0, 1]}
```

绘制段必须按顺序、无缝覆盖整条索引流，每段 `count` 为 3 的正倍数。

1.1+ 每条 draw 自带索引载荷，移除网格级 `indices` 和 `index_count`。下面这段在 `part21` 为 `on` 时选中。

```json
{"when": {"eq": ["part21", "on"]}, "indices": 7, "count": 300,
 "material_component": 0, "material_slot": 0, "material_name": "原生材质名", "textures": [0]}
```

- `indices` payload 恰好保存 `count × index_size` 字节。几何相同的两条 draw 可以引用同一个 payload。
- 运行时按清单顺序把选中的 draw 拼成一条索引流，重新计算各段 `start`。
- 不要把未选 draw 独有的索引和其他 draw 合并进同一个 payload，运行时按 payload 读取。

### 材质与贴图

`material_component` + `material_slot` 指定 donor 部件的原生材质槽，`material_name` 必须与该槽的材质名一致。运行时复制原材质，保留原 Shader、关键字、参数和采样状态。包里不带 Shader 程序。

`textures` 引用顶层贴图表（1.2+ 也可写 `{"slot":"槽ID"}`）。同一条 draw 不能重复引用同一项，也不能对同一原始贴图赋值两次。

## 8. 贴图与 mip 字节数

先在供体材质上确认原始 Texture 对象名，再确定像素格式和 mip 数量。`original_name` 需要逐字匹配，不能直接填来源 DDS 的文件名。

| 字段 | 规则 |
| --- | --- |
| `width`、`height` | 1–32,768，BC 格式要求宽高为 4 的倍数 |
| `mips` | 1–16，payload 包含完整声明的 mip 链，由大到小连续，每级宽高减半取整且至少为 1，无行填充 |
| `format` | Unity TextureFormat，见下表 |
| `srgb` | 颜色空间 |
| `original_name` | donor 材质上被替换的原 Texture 对象的完整名称 |
| `payload` | 数据 Payload ID |
| 可选 `semantic` | `"normal"` 表示法线贴图 |
| 可选 `normal_encoding` | `"xy-unorm"` 或 `"xyz-unorm"`。建议明确标注，方便 Android 按正确方式转换 |

| `format` | 像素或块格式 | 每像素或每块字节数 |
| --- | --- | ---: |
| 4 | RGBA32，按 R/G/B/A 排列 | 4 / 像素 |
| 10、26 | DXT1（BC1）、BC4，4×4 块 | 8 / 块 |
| 12、25、27 | DXT5（BC3）、BC7、BC5，4×4 块 | 16 / 块 |
| 48、49、50 | ASTC 4×4、5×5、6×6 | 16 / 块 |
| 63 | R8，`srgb` 必须为 `false` | 1 / 像素 |

每级非压缩贴图占 `宽 × 高 × 每像素字节数`。块压缩贴图占 `ceil(宽 / 块宽) × ceil(高 / 块高) × 每块字节数`。将声明的所有级别相加。例如 8×8 的 BC7 有 8、4、2、1 四级时，共占 `64 + 16 + 16 + 16 = 112` 字节。最后两级仍各占一个块。

不支持 BC6H。同一份像素数据绑定到不同原贴图名时，可复用一个载荷。桌面显卡通常不能直接使用 ASTC。Android 安装器保留设备支持的格式，转换时保留原始尺寸和所有 mip。设备能力与内存开销见[运行时说明](BEM_RUNTIME_COMPATIBILITY.md)。

## 9. 1.2 新增

### 贴图槽 `texture_slots`（能力 `texture-slots`）

一个槽对应一张原生贴图。下例假设 `colour` 组选项为 `c0` 和 `c1`，复用同一条 draw 即可换色。每包最多声明 1,024 个槽。

```json
{
  "texture_slots": [
    {"id": "dress_d", "candidates": [
      {"when": {"eq": ["colour", "c0"]}, "texture": null},
      {"when": {"eq": ["colour", "c1"]}, "texture": 7}
    ]}
  ]
}
```

- draw 的 `textures` 和 keep 的 `material_overrides[].textures` 可以写 `{"slot":"dress_d"}`。
- 任意合法组合下每个槽恰好一个候选成立。`null` 表示保留原贴图。
- 一个槽的所有非空候选必须替换同一张原贴图（`original_name` 相同）。同一 draw 或 keep 列表中，各固定贴图和各槽替换的原贴图互不相同。

### 骨骼名别名 `bone_name_aliases`（能力 `resource-bone-aliases`）

仅旧式角色目标可用。下例用缩短的骨骼表说明同一槽位在 World 和 UI 上的名称差异，实际编号以原生资料为准。显式资源直接使用各自的原生名称。

```json
{
  "id": 13,
  "mesh_name": "S_actor_typhoea_cloth_01_lod0",
  "original_index_count": 300,
  "materials": ["M_example_cloth"],
  "bone_names": ["root", "skirt_base_L_c_03_jnt"],
  "bone_name_aliases": [
    {"index": 1, "resource": "world", "name": "skirt_base_R_c_03_jnt"}
  ]
}
```

- `bone_names` 写正确的标准名，palette 照常引用标准名。
- 每条别名包含 `index`、`resource`（`world` 或 `ui`）和 `name`，不能与标准名相同。同一 `(index, resource)` 只能出现一次。
- 对应资源可接受标准名和已登记的别名，仍绑定原索引上的骨骼对象。仅名称恢复为标准名时无需重建包。

### 32 字节蒙皮

见第 7 节蒙皮流表。用于原生 Mesh 本身就是非压缩蒙皮格式的部件（例如提弗洛斯 `cloth_01`）。

## 10. 1.3 形态参数

形变按 EFMI ShapeKey 的方式求值，`位置 = 原始位置 + 各参数增量之和`。只改位置，保留法线、切线、UV、权重、绑定矩阵和骨骼。下例的披风展开滑条有两个端点，刻度 500 对应一半展开量。

```json
{
  "parameters": [
    {"id": "cape_open", "name": "披风展开", "min": 0, "max": 1000, "neutral": 0, "default": 0, "step": 1}
  ],
  "mesh_deformations": [
    {"mesh": 0, "parameter": "cape_open", "frames": [
      {"value": 0, "neutral": true},
      {"value": 1000, "payload": 12, "count": 350, "encoding": "sparse-position-f32"}
    ]}
  ]
}
```

**参数**
- 最多 64 个。值为 0–1000 的整数刻度，`min < max`，`step ≥ 1`，`max`、`neutral`、`default` 和所有帧值都必须从 `min` 起按 `step` 对齐。
- `neutral` 是零形变位置。`default` 是作者推荐的初始值，可以不同。
- 可选 `available_when` 使用选项组条件（只能引用离散选项，不能引用其他滑条）。参数不可用时按 `neutral` 计算，保留用户的保存值。
- 设置保存为 `id:刻度&id:刻度`，按清单顺序。更新时保留稳定 ID 和合法刻度，避免旧值失效。

**形变通道**
- 两种通道合计最多 4096 个。`mesh` 是网格下标。每个通道在 `parameter` 与 `when` 中选一种驱动方式。
- 滑条通道使用 `parameter` 引用已声明的参数 ID，同一 `(mesh, parameter)` 唯一。
- 选项通道声明 `mesh-position-deltas` 和 `option-morphs-v1`，使用 `when` 匹配当前有效选项，条件语法与绘制段相同。刻度固定为 0–1000，步长 1，0 为中性帧。条件成立时按通道的可选整数 `value` 采样（默认 1000），否则贡献零位移。无需声明滑条或保存刻度。
- 同一网格可有多个选项通道。所有命中通道与滑条的位移相加，切换时从基础位置重新求值。需要互斥时用条件明确排除重叠。旧客户端需升级才能识别新增能力。
- 每个通道 2–64 帧，帧值严格递增，必须覆盖 `min` 和 `max`，并且恰好包含一个 `{"value":neutral,"neutral":true}`（中性帧不带 payload）。
- 其他帧恰好包含 `value`、`payload`、`count`、`encoding`，`encoding` 固定为 `sparse-position-f32`。`count` 可以为 0（表示零效果端点），不超过网格顶点数。
- 形变网格必须有 Float32 XYZ 位置属性（semantic 0、format 0、dimension 3）。通道只在该网格被选中替换时生效。多个部件共用同一网格时，相同设置下得到相同几何。

**增量 payload**

| 偏移 | 内容 |
| --- | --- |
| 0 | UInt32 表示 JSON 描述的字节长度 J（1–4096） |
| 4 | J 字节 JSON，形如 `{"count":N,"encoding":"sparse-position-f32"}` |
| 4+J | N 条记录，由 UInt32 顶点索引和 Float32 ΔX/ΔY/ΔZ 构成，每条 16 字节 |

- 总长度恰好为 `4 + J + 16N`。顶点索引小于顶点数且在同一帧内唯一。增量为有限值。没有记录的顶点增量为 0。
- 增量的单位和坐标轴与替换网格一致，是相对原始位置的绝对偏移，不是相对上一帧的增量。

### 求值

刻度正好落在某帧时取该帧增量。落在相邻两帧 a、b 之间时，按 `(b-v)/(b-a)` 和 `(v-a)/(b-a)` 线性插值两帧的绝对增量。各通道结果相加后，一次性加到原始位置上。

## 11. 打包上限与运行时预算

下表适用于创作工具。先检查整包声明数量，再按每个可达选项组合核算同时生效的内容。

| 项 | 1.0 | 1.1 | 1.2–1.6 |
| --- | --- | --- | --- |
| 外观 / 选项组 | 1–64 个外观 | 64 组 | 64 组 |
| 每组选项 | — | 16 | 64 |
| 部件候选 + draw 候选 + 贴图槽候选（整包合计） | — | 512 | 4096 |
| 单个网格的候选 draw | — | 512 | 4096 |
| **每个选中网格的生效 draw** | 256 | 256 | 256 |
| 单次选择的贴图绑定 | 32 | 32 | 64 |
| 单张贴图（完整 mip 链） | 64 MiB | 64 MiB | 256 MiB |
| 单次选择的已解码数据 / 常驻资源 | 512 / 512 MiB | 768 / 768 MiB | 1536 / 1536 MiB |
| Payload 目录项 | 4096 | 4096 | 16384 |

- 通用上限为容器 2 GiB、清单 4 MiB、单载荷 512 MiB、目标组件 1–64 个。每个网格最多 1,048,576 个顶点、16,777,216 个选中索引和 256 个调色板骨骼。
- 1.3 起最多 64 个参数、4,096 条形变通道。1.4 的显式资源和 1.6 的骨架另有结构约束，见对应扩展规范。材质覆盖按 draw 计数，驱动器按包计数。
- **候选数量与生效数量分开算。** 例如 1.2 包声明 1,551 条候选 draw，只要整包候选总数不超过 4,096，且任意合法状态下每个网格同时生效的 draw 不超过 256，就能满足这两项检查。若同一网格有 257 条同时生效，校验器会报告 `Selected draw limit exceeded`。
- 解码与常驻预算按单次选择估算，形变通道按全部帧保守计入。预算无法直接预测显存峰值。运行时按实际缓冲区、原生上传范围和选中内容总预算处理已有包，允许完整的额外顶点，保留贴图原尺寸及全部 mip。运行时贴图掩码最多表示 64 项。详见[兼容说明](BEM_RUNTIME_COMPATIBILITY.md)。

## 12. BEM 1.5 材质属性、关键字和渲染状态

> 感谢 **@Saberverse** 为 BEM 1.5 格式设计、材质属性与关键字覆盖和 NPC 路径适配提供技术支持及审阅材料。

先在游戏原生材质中确认属性、关键字和 Pass 的实际名称。选择写入位置时，区分以下操作。

| 目的 | 写入位置 | 追加能力 |
| --- | --- | --- |
| 保留原网格，只换贴图 | 第 6 节 `keep` 候选的 `material_overrides` 数组 | `keep-material-textures` |
| 修改透明度、高光、颜色或关键字 | `meshes[].draws[].material_overrides` 对象 | `material-overrides-v1` |
| 让用户用滑条调整属性 | `meshes[].draws[].material_parameter_bindings` | `body-parameters` 和 `material-parameter-bindings-v1` |
| 调整渲染队列或 Pass | draw 的 `material_overrides` 对象，见第 12.1 节 | `material-overrides-v1` 和 `material-render-state-v1` |
| 让属性随时间变化 | 清单根级 `drivers`，见第 13 节 | `dynamic-drivers-v1` |

例如，旧式角色同时使用静态材质覆盖和材质动效时，清单可按下列方式声明能力。加入滑条、渲染状态或显式资源时，再按上表和第 1 节补全。

```json
{
  "required_capabilities": [
    "native-materials", "palette-u8", "indices-u32", "composable-options",
    "material-overrides-v1", "dynamic-drivers-v1"
  ]
}
```

### 单条 draw 的材质覆盖

以下片段加入一条 draw。只保留目标材质实际支持的属性。运行时修改该绘制段使用的材质副本，保留底层 Shader。

```json
{
  "material_overrides": {
    "floats": {"_Smoothness": 0.35, "_Cutoff": 0.5},
    "colors": {"_BaseColor": [0.3, 0.4, 0.6, 1.0]},
    "vectors": {"_MainTex_ST": [1.0, 1.0, 0.0, 0.0]},
    "disable_keywords": ["_EMISSION"],
    "enable_keywords": ["_ALPHATEST_ON"]
  }
}
```

| 键 | 值类型与范围 | 每条 draw 的打包上限 |
| --- | --- | ---: |
| `floats` | 属性名到有限浮点数，−128 至 128 | 32 |
| `colors` | 属性名到四项 RGBA，通道值 0–8 | 16 |
| `vectors` | 属性名到四项浮点数组，分量 −65,536 至 65,536 | 8 |
| `disable_keywords` | 禁用的关键字字符串数组 | 16 |
| `enable_keywords` | 启用的关键字字符串数组 | 16 |

属性名匹配 `^_[a-zA-Z0-9_]{1,95}$`，以 `_` 开头。关键字匹配 `^[A-Z0-9_]{2,96}$`，仅含大写字母、数字和下划线。两者均为 2–96 个字符。

### 材质滑条（material-parameter-bindings-v1）

先在第 10 节的 `parameters` 中声明 `fabric_finish`，再把下列片段放到需要调整的 draw。一个参数可以同时改变光滑度、金属度和颜色，也可以跨 draw 复用。1.5、1.6 的旧式与显式目标均可使用。

```json
{
  "material_parameter_bindings": {
    "floats": {
      "_Smoothness": {"parameter": "fabric_finish", "range": [0.18, 0.65]},
      "_Metallic": {"parameter": "fabric_finish", "range": [0.25, 0.08]}
    },
    "colors": {
      "_BaseColor": {"parameter": "fabric_finish", "range": [[0.22, 0.20, 0.19, 1], [0.13, 0.11, 0.10, 1]]}
    }
  }
}
```

- 每条绑定恰好包含 `parameter` 和 `range`。两个端点分别对应参数的 `min` 与 `max`，可递增、递减或相等。Float 和 RGBA 按分量线性插值。参数不可用时取 `neutral` 刻度。
- 只支持 `floats` 和 `colors` 两组，填写的组不能为空。数值范围和单组上限沿用上表。每条 draw 中同名属性只能绑定一次，不可与静态覆盖中的不同类型冲突。
- 同类型属性由滑条计算值覆盖静态值。时间驱动可临时接管，停止后恢复滑条计算值。两端沿用模型选择的保存与应用流程。

### 校验和创作者调试

按正常校验的命名、数值和配额发布。创作者选项 `skip_validation` 属于用户设置。Python 校验器的宽松分支放宽名称与范围检查，数量上限分别为浮点 128、颜色 64、向量 32、两组关键字各 64。该步骤不替作者改写数值。原生读取时，开启该选项会把 draw 的 `material_overrides` 中越界的浮点、颜色和向量分量分别临时截到 `[-128,128]`、`[0,8]`、`[-65536,65536]`，不会改写源包。不要依赖宽松模式修复工程。

### 12.1 逐绘制段渲染状态（material-render-state-v1）

同时声明 `material-overrides-v1` 和 `material-render-state-v1`。读取器需支持这两项能力。

```json
{
  "material_overrides": {
    "render_queue": 3000,
    "shader_passes": { "DepthOnly": false }
  }
}
```

- `render_queue` 接受 `-1` 或 0–5000 的整数。`-1` 恢复 Shader 默认队列。省略时沿用供体材质队列。
- `shader_passes` 是最多 16 个 Pass 名到布尔值的映射。`true` 启用，`false` 关闭。名称须与 Shader 一致，使用 1–96 个可打印 ASCII 字符，首尾不留空格。未列出的 Pass 沿用材质原状态。

运行时在材质替换缓存重建时重放这些设置。效果取决于原生 Shader 和游戏实际使用的 Pass。既往 Windows 记录覆盖加载与切换，Android 的这项渲染状态仍需实机确认。

## 13. BEM 1.5 动效与材质驱动（dynamic-drivers-v1）

在清单根级的 `drivers` 声明控制器，向 `required_capabilities` 追加 `dynamic-drivers-v1`。旧式角色和显式目标都支持驱动。每个控制器生成一个随时间变化的权重 `w`，再把它映射到形态参数或材质属性。

### 先选波形和播放方式

| 想要的动作 | `waveform` | `playback` | 结果 |
| --- | --- | --- | --- |
| 披风往复摆动 | `pingpong` | `loop` | 到达终点后返回，循环播放 |
| 披风展开并停住 | `sawtooth` | `once` | 单向展开，保持末帧，按停止后还原 |
| 灯带明暗循环 | `sine` | `loop` | 平滑从暗到亮再回到暗 |

示例假设已经按第 10 节定义 `cape_sway` 和 `cape_open` 及其形变通道，组件 2 的材质槽 0 有 `_EmissionWeight`。只使用其中一项时，保留相应控制器和依赖即可。两个形变参数作用于同一片网格时，请核对叠加后的极限姿态。

```json
{
  "drivers": [
    {
      "id": "driver_cape_sway",
      "name": "披风摆动",
      "waveform": "pingpong",
      "playback": "loop",
      "default_playing": false,
      "base_frequency": 1.2,
      "speed_multiplier": 1,
      "bindings": [
        {
          "type": "morph_parameter",
          "target": "cape_sway",
          "range": [0, 1]
        }
      ]
    },
    {
      "id": "driver_cape_open",
      "name": "披风展开",
      "waveform": "sawtooth",
      "playback": "once",
      "default_playing": false,
      "base_frequency": 0.5,
      "bindings": [
        {
          "type": "morph_parameter",
          "target": "cape_open",
          "range": [0, 1]
        }
      ]
    },
    {
      "id": "driver_glow_pulse",
      "name": "灯带呼吸",
      "waveform": "sine",
      "default_playing": false,
      "base_frequency": 0.8,
      "bindings": [
        {
          "type": "material_float",
          "component": 2,
          "material_slot": 0,
          "property": "_EmissionWeight",
          "range": [0, 1.5]
        }
      ]
    }
  ]
}
```

### 控制器字段

| 字段 | 类型、默认值和约束 |
| --- | --- |
| `id` | 必填稳定 ID，包内唯一。悬浮窗控件和快捷键按它索引，发布更新时保持不变 |
| `name` | 可选显示名，1–64 个字符，省略时显示 `id` |
| `waveform` | 波形名，默认 `pingpong`，限定为下表五种 |
| `playback` | `loop` 或 `once`，默认 `loop` |
| `default_playing` | 布尔值，默认 `false`。显式写 `true` 时加载后自动播放。面向玩家的作品建议默认静止 |
| `base_frequency` | 基频，0–10 Hz，默认 1 |
| `speed_multiplier` | 初始速度倍率，0–10，默认 1。面板滑条范围为 0.25–4 倍，调整时保留当前相位 |
| `bindings` | 受控目标数组，标准打包工具要求每个控制器有 1–32 条绑定 |
| `sound` | 可选的一条内嵌音效，见本节末尾 |

每包最多 16 个控制器。超限、未知波形或未知播放模式会导致工具校验失败。原生读取已有包时会跳过不可用的控制器或绑定，诊断日志带有 `[AnimDriver]`。

### 波形与时长

用 `p` 表示相位。以下五种波形都从 0 开始。`once` 结束时按接近 1 的最后一个相位取样，避免循环取模使单向动画跳回起点。

| 波形 | 权重 `w` | `once` 结束值 | 用途 |
| --- | --- | --- | --- |
| `pingpong` | `p < 0.5 ? 2p : 2 − 2p` | 0 | 往复移动 |
| `sine` | `(1 − cos(2πp)) / 2` | 0 | 平滑呼吸与脉冲 |
| `jitter` | 将相位量化为 64 段，再取确定性的哈希值 | 无固定终点 | 可复现的微震 |
| `sawtooth` | `p` | 1 | 单向展开 |
| `step` | `p < 0.5 ? 0 : 1` | 1 | 开关切换 |

每帧推进量为 `Δt × base_frequency × speed_multiplier`。`loop` 在 `[0,1)` 内取模。`once` 到 1 后停在末帧。基频和倍率都大于零时，一个周期或一次播放耗时 `1 / (base_frequency × speed_multiplier)` 秒。上例的单次展开为 2 秒。任一项为零时相位不前进，不需要另设 `duration` 字段。

### 控制与状态

| 状态 | 当前行为 | 下一次按“开始” |
| --- | --- | --- |
| `stopped` | 停止投递，相位归零，恢复加载时的形变与材质值 | 从 0 播放 |
| `playing` | 每帧推进相位并写入结果 | 继续播放 |
| `paused` | 每帧维持冻结的相位，仍接管目标 | 从冻结相位继续 |
| `finished` | 仅 `once` 使用，持续保持末帧 | 从 0 重新播放 |

Windows 的 ModelOverlay 和 Android 的 GameOverlay 在详情页“动效”区提供开始、暂停、停止与速度滑条。停止会清除 `finished` 并交还参数。即使基准形变量为零，先前动过的网格仍要再上传基准位置，避免停在上次写入的姿态。播放和调速只影响当前会话，重启后按包默认值和用户配置重新初始化，不改写包。

### 绑定类型

每条 binding 的 `type` 从以下类型选择，省略时默认为 `morph_parameter`。三种材质绑定都按 `target.components[].id` 定位 `component`，再按该 Renderer 材质数组选择 `material_slot`。两项默认为 0，建议显式填写。越界槽位无法命中材质。

| 类型 | 必填目标与可选值 | 每帧作用 |
| --- | --- | --- |
| `morph_parameter`，别名 `blend_shape` | `target` 为已声明参数 ID。`range` 默认 `[0,1]`，两端严格递增且在 0–1 内 | 按下述刻度计算位置 |
| `material_float` | `property` 是属性名。`range` 默认 `[0,1]`，两端严格递增且在 −128 至 128 内 | `Material.SetFloat` 写入 `low + (high − low) × w` |
| `material_color` | `property` 是属性名。`colors` 为两个 RGBA 端点，每个通道取 0–8 | 按 `w` 逐通道插值，调用 `Material.SetColor` |
| `material_keyword` | `keyword` 为关键字。`threshold` 在 0–1 内，默认 0.5 | `w > threshold` 时调用 `EnableKeyword`，否则调用 `DisableKeyword` |

属性名和关键字采用第 12 节的命名规则。动效的 `range` 要求严格递增。第 12 节材质滑条的两个端点允许递减。

#### 形态参数如何取样

`morph_parameter.range` 表示在参数刻度域内使用的归一化区间。先把波形权重映射成刻度。

```text
tick = round(min + (low + (high − low) × w) × (max − min))
```

例如 `min=0`、`max=1000`、`range=[0.2,0.8]` 且 `w=0.5` 时，结果是刻度 500。运行时按第 10 节在相邻帧间插值，叠加到同一组基准顶点。当前被接管的参数用动效值，其他参数重放加载时的手动值。一个控制器可同时驱动多个参数。

**手动调节与动效。** 需要“手动设基准，动画做往复”时，建议拆成两个参数。优先使用互不重叠的顶点集合。手动滑条会在加载时重建网格，动画则每帧更新位置。若操作同一组顶点时出现原位残影、闪烁或发虚，请先停止动效，分别核对手动值、端点和叠加结果。这是排查建议，格式允许多通道在同一顶点叠加。

### 暂停、停止和恢复

暂停或 `once` 播完时，驱动仍持有目标。停止、切换模型包、卸载模型或退出模块时，运行时会释放不再写入的属性，按下表恢复。

| 目标 | 恢复值 |
| --- | --- |
| 已设置静态覆盖或材质滑条的属性 | 该材质槽对应的包内值，包括当次加载时求出的滑条值 |
| 未设置覆盖的 Float 或颜色 | `range[0]` 或 `colors[0]` |
| 关键字 | 有静态声明时重放启用或禁用状态，否则关闭 |
| 形态参数 | 重放加载时所选刻度对应的帧权重 |

驱动的恢复路径不会通过 `Material.IsKeywordEnabled` 回读原生初值。如果原生材质本来就开着某个关键字，而你希望停止后仍保持开启，请在 `material_overrides.enable_keywords` 中明确声明。

### 桌面快捷键与用户配置

Windows 管理器可为每个控制器设置一个开始或停止快捷键。默认留空。键位保存在 `runtime.ini` 的 `[Mod.<包ID>]` 中，与 `parameters_saved` 同级。下面示例与前文的三个控制器一一对应。

```ini
[Mod.cape-demo]
enabled=true
package=packages/cape-demo.bem
parameters_saved=cape_open:500&cape_sway:300
driver_hotkeys=driver_cape_sway:F1&driver_cape_open:CTRL+F2&driver_glow_pulse:
```

- `driver_hotkeys` 用 `&` 连接 `id:按键`。第三条留空表示未绑定。键名沿用 `overlay_hotkey`，例如 `F1`、`CTRL+F2`、`NUMPAD1`、`ADD` 和 `=`。建议使用管理器的按键捕获控件。
- 每包最多 16 条，同包重复键会阻止保存。与 `overlay_hotkey` 冲突时会提示。禁用的包不响应快捷键。
- 正在播放或暂停时按键会停止。已停止或已结束时按一次即从头播放。需要冻结姿态时，请使用悬浮窗的暂停按钮。
- 只有游戏窗口在前台时才轮询按键，不拦截游戏输入。Windows 悬浮窗进程负责执行，即使面板隐藏或管理器已关闭，也能响应已绑定按键。
- 双端兼容配置 `drivers=` 可写 `driver_cape_sway:play:1000`，用 `&` 连接多条。速度为可选的千分倍率，250–4000 对应 0.25–4 倍。这里的 `play`、`1` 或 `true` 表示开始，旧写法 `pause` 作为关闭播放处理，不能用于冻结相位。

### 平台行为

| 功能 | Windows | Android |
| --- | --- | --- |
| 解析 `drivers`、波形时钟、Float、颜色与关键字 | 支持 | 支持 |
| 形变位置上传 | 默认 `SetNativeArrayForChannelImpl` 上传整个 Position 通道，可在悬浮窗改用 `InternalSetVertexBufferData` 区间写入 | 使用 `SetNativeArrayForChannelImpl`，没有区间写入选项 |
| 动效控制 | ModelOverlay 和桌面快捷键 | GameOverlay |
| 内嵌音效 | WASAPI 共享模式 | 每条音效独立使用 `MediaPlayer` |

两端都从加载时保留的基准位置重新计算，只更新位置分量，保留法线、切线、UV 和蒙皮。Windows 的区间写入路径适用于 Stream 0，可与整条 Position 上传对照排查。

### 驱动音效 `sound`（可选）

要给披风摆动增加音效，用下列对象替换前文同 ID 的控制器。每个控制器最多一条音效。音频作为普通载荷计入包体积。标准打包器仍要求 `bindings` 至少有一项。原生驱动器可以读取已有的纯音效控制器，同时缺少有效绑定和音效的控制器会被跳过。

```json
{
  "id": "driver_cape_sway",
  "name": "披风摆动",
  "waveform": "pingpong",
  "base_frequency": 1.2,
  "sound": {
    "payload": 13,
    "format": "ogg",
    "gain": 0.8,
    "loop": true,
    "offset_seconds": 0.0
  },
  "bindings": [
    {"type": "morph_parameter", "target": "cape_sway", "range": [0.05, 1.0]}
  ]
}
```

| 字段 | 要求与默认值 |
| --- | --- |
| `payload` | 必填，指向音频文件字节，解压后 16 字节至 32 MiB |
| `format` | 缓存文件扩展名，省略时用 `bin`。可按实际格式填写 `wav`、`mp3`、`m4a`、`aac`、`flac`、`ogg`、`wma` 或 `mp4`，仍需系统解码器支持 |
| `gain` | 线性音量 0–2，默认 1 |
| `loop` | 布尔值，默认 `true`，由驱动播放状态控制 |
| `offset_seconds` | 起播延迟 0–60 秒，默认 0 |

> **含音效的包请在 Android 纹理转码后再次试听。** 转码时需同时维护 `drivers[].sound.payload` 与实际音效数据的对应关系。请保留原包，若发现无声或播放错误，对照转码前后的控制器 ID、载荷和播放日志。

音效跟随驱动播放。暂停、停止、`once` 完成、换包或卸载时结束播放。`loop` 模式还受 `sound.loop` 控制。音频后端最多同时播放 8 条，超限会丢弃并记录 `[driver-audio]`。

运行时解出缓存文件，由系统混音器将音效与游戏 BGM、脚步和战斗音混合。加载音效不会暂停游戏音频，后台解码尚未就绪时动画照常运行。音画各用独立时钟，长循环可能漂移。建议使用数秒内的压缩音效，尽量使长度与周期一致，再以 `offset_seconds` 微调。Windows 音频端点混音格式不支持 Float32 时，驱动音效可能静音。

## 14. 单模型 ZIP 与合集 ZIP

先看解压后的根目录。能看到 `manifest.json` 和编号载荷的是单模型包。看到多个独立 `.bem` 文件的是合集。两种 ZIP 都能分发，导入方式不同。

| 文件 | 识别依据 | 适合场景 |
| --- | --- | --- |
| 二进制 `.bem` | 文件头 `42 45 4D 00 50 4B 47 00` | 常规交付。布局见第 2 节 |
| 单模型 ZIP | ZIP 签名 `50 4B 03 04`，根目录有合法的 `manifest.json`，含 `package_id` 与 `target` | 分开查看清单、载荷、封面和详情页 |
| 合集 ZIP | 含一个或多个独立的 `.bem` 文件，根目录没有单模型清单 | 一次分发多份作品，由管理器解出并分别登记 |

### 14.1 生成文件

从源码仓库根目录执行下面的命令。前两步生成并校验二进制包。第三步将这份包封装为单模型 ZIP。最后一条是另一种分发选择，需要已有的第二个包 `weapon.bem`。

```powershell
python tools/CustomModel/bem_tool.py pack project.json -o model.bem
python tools/CustomModel/bem_tool.py validate model.bem
python tools/CustomModel/bem_tool.py pack-zip model.bem -o model.zip
python tools/CustomModel/bem_tool.py bundle model.bem weapon.bem -o collection.zip
```

`pack-zip` 读取经过校验的 `.bem`，输出扩展名为 `.zip` 的新文件。原生读取器可按文件签名区分 BEM 二进制和标准 PKZip / Zip64，不依赖扩展名。创作命令仍检查输入和输出文件名。管理器在安装、转码或展开网页资源时可能使用暂存文件。

### 14.2 单模型包内布局

```text
model.zip
├── manifest.json
├── preview.png
├── ui/
│   └── index.html
└── payloads/
    ├── 0000.bin
    ├── 0001.bin
    └── 0002.bin
```

- 必需清单为 `manifest.json`。建议显式写出与内容一致的 `format_version`，例如 `"1.6"`。缺省时读取器按字段和能力推断版本。转回二进制时，版本写进文件头，清单移除这个提示键。
- `preview.png` 和 `ui/` 可省略。提供网页时要有非空 `ui/index.html`。对应的二进制清单字段 `preview` 和 `ui` 不写入 ZIP 清单，见第 3.1 节。
- 从 0 开始连续编号，`payload`、`indices`、形变、骨架与音效的载荷引用使用同一编号空间。载荷 7 的推荐名称为 `payloads/0007.bin`。手工调试时也可识别 `payloads/7.bin` 和 `7.bin`。同一编号只放一份文件。缺号时工具会报告 `ZIP package is missing payload N`。
- 每个 `.bin` 放对应载荷的**解压后字节**。例如二进制中使用 Zstd 的载荷先还原原始字节，再交给 ZIP 用 STORED 或 DEFLATE 保存。拒绝加密条目。
- 单模型 ZIP 的清单最多 4 MiB，工具接受最多 8,192 个归档条目，含清单、封面、编号载荷和网页文件。载荷及展示资源合计受 2 GiB 预算约束。合集 ZIP 文件及其中解出的 BEM 总量分别最多 4 GiB，每个 BEM 最多 2 GiB。

### 14.3 避免导入歧义

工具可剥离一个唯一的顶层包裹目录。若根目录同时出现单模型清单和 `.bem` 文件，单模型读取器优先处理清单。正式发布时只用一种布局，将合集内的每个包先单独校验。已解包的 `project.json` 是工程文件，不能靠改名直接替代 `manifest.json`。

## 15. 游戏版本基线 `game_baseline`

**制作新包前先记录游戏资料来自哪个版本。** 1.0–1.6 都支持在清单根级填写 `game_baseline`。旧包可以没有这个字段，使用创作工具的 `pack` 或 `convert` 新建包时要提供完整基线。原生组合器的例外见第 15.2 节。下列号码用于演示，请换成制作资料实际对应的版本。

```json
{
  "schema": 1,
  "package_id": "chr_0014_aurora.snowshine",
  "game_baseline": {
    "windows-x64": "1.6.3",
    "android-arm64": "1.6.4",
    "hotfix": 0
  }
}
```

### 15.1 字段规则

对象恰好有三个键。即使作品只面向一个平台，也要填写同一发行批次的两端版本。资料不全时请核对采集记录，不要把电脑或手机此刻安装的版本当成制作基线。

| 键 | 值 |
| --- | --- |
| `windows-x64` | Windows 游戏资源版本，1–64 字节可打印 ASCII 字符，不含 NUL |
| `android-arm64` | Android 游戏资源版本，要求同上。两个平台的版本号可以不同 |
| `hotfix` | 同一批次共用的热更序号，从 0 开始的非负整数。JSON 整数 `0` 或数字字符串 `"0"` 均可 |

推荐使用 `主.次.修订` 的版本写法，实际允许其他可打印 ASCII 标识。首发填 0，此后每次热更递增 1。缺少热更记录时不能默认填 0，否则可能把未知批次误标为首发版本。

### 15.2 不同命令如何取值

| 操作 | 当前读取顺序 |
| --- | --- |
| `pack project.json` | 显式 `--game-baseline` → `project.json` 内的 `manifest.game_baseline`。这条路径不会自动查询 catalog |
| `convert` | 显式 `--game-baseline` → 已选 profile 或 catalog 中的 `game` → 已有清单值 |
| `new-project` 与 `build` | 任务文件在顶层保存 `game_baseline`。生成任务后核对该字段，当前 `new-project` 命令不会转交 `--game-baseline`。`build` 从任务顶层读取并交给相应的 pack 或 convert 路径 |
| 原生组合器 `BemCompose build` | 不保证继承输入包的 `game_baseline`，即使源包有基线也可能缺失。发布前检查组合结果，只有能确定来源批次时才补录 |
| `pack-zip` 与导回二进制 | 保留包内已有的基线。ZIP 的 `format_version` 单独处理 |
| `set-baseline` | 给缺失基线的已有二进制包补录。显式参数优先，否则按 `target.revision` 精确查询批次表。已记录的包跳过，无匹配项时不猜测 |

以下示例分别演示给新包指定基线，以及用已核实的批次表给旧包补录。后两条先预览，再把结果写到独立目录。使用 `set-baseline` 时省略 `-o` 会原地更新，请根据需要保留原件。

```powershell
python tools/CustomModel/bem_tool.py pack project.json -o model.bem --game-baseline "windows-x64=1.6.3,android-arm64=1.6.4,hotfix=0"
python tools/CustomModel/bem_tool.py set-baseline old.bem --map batches.json --dry-run
python tools/CustomModel/bem_tool.py set-baseline old.bem --map batches.json -o updated
```

维护 `catalog/*.json` 时，`game` 对象也采用这三个键，记录采集当时的版本。更新其他资料而没有新版本依据时，保留已有的 `game`。只有明确登记的批次映射才可把 `revision` 对应到游戏版本，不能从 `profile_id`、`revision` 或 `snapshot` 的文本自行推算。

### 15.3 游戏怎样使用基线

`game_baseline` 不加入 `required_capabilities`，也不会提升格式版本。运行时按两端版本和热更序号三项精确查表，不做版本排序或范围推断。只有登记过的源版本和当前原生接收器同时符合对应规则，才对当次绑定应用历史修复。缺失或无法识别的基线按最新版本走常规路径，跳过历史修复，保留原包。严格创作工具会报告已填写但格式不合法的基线。详见[运行时兼容说明](BEM_RUNTIME_COMPATIBILITY.md)。

## 发布前核对

- [ ] `package_id`、目标结构、游戏基线和能力列表与实际内容一致，默认外观或默认选项可达。
- [ ] 顶点流、索引、骨骼、贴图和形变载荷的编号与字节数正确。每个可达状态符合第 11 节的预算。
- [ ] 已测试选项来回切换、滑条端点、动效停止、材质恢复和音效。Android 转码后再次核对画质和音效。
- [ ] 已用 `validate` 检查最终文件，并检查 ZIP 布局、封面及详情页。目标平台的游戏内效果与停用恢复另行验收。

**阅读完毕**
