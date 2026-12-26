# BEM 1.4 多资源目标与静态网格

> **动手前请完整读到文末「阅读完毕」。**
> 如果你用 AI 辅助制作，请让它分段续读，看到文末标记后再改工程。只照抄前面的资源表，很容易把另一个 prefab 的骨骼或材质编号带进来。后面的组件规则和平台检查决定这份网格能否绑定。

一个角色可能同时用到本体、大招实体和镜像，武器也可能有独立的静态或蒙皮网格。BEM 1.4 让同一个包为每个游戏资源分别指定接收网格的 Renderer。游戏仍负责加载资源和切换技能状态，包内不执行游戏脚本。

**先选目标结构。** 普通角色的场景和详情模型可以继续使用[通用规范第 4 节](BEM_FORMAT_SPEC.md)的角色目标。要单独指定多个 prefab、替换武器或静态网格，请用本文的显式资源目标。需要自有骨架或道具偏移时，再按 [BEM 1.6 骨架规范](BEM_V1_6_SPEC.md)补充数据。

本文的 1.4 `target.kind` 为 `character` 或 `weapon`。在 [2.0 实验格式](BEM_V2_AUTHORING.md)中，还可用 `npc`、`enemy`、`effect`、`object`、`scene`。这五类要明确指定资源对应的 `GameObject`，逐项验证资源实际进入的路径。类别可用不代表所有同类对象都能命中。

| 制作顺序 | 需要确定的内容 | 常见错误 |
| --- | --- | --- |
| 1. 列资源 | 每个平台的资源名、prefab 路径、可用 LOD | 把 Windows LOD0 原样填给 Android 场景 |
| 2. 列组件 | 资源 ID、全包组件编号、Renderer 相对路径和类型 | 每个资源都从组件 0 开始编号 |
| 3. 绑网格 | 骨骼和材质来自哪个原生组件，即供体（donor） | 共用几何时连同另一个资源的供体编号一起复制 |
| 4. 出包与验收 | 全包校验、平台选择计划、游戏内显隐和恢复 | 把只有 `keep` 的工程当作完成的替换作品 |

## 版本和容器

- 只用到 1.4 及以下功能时，二进制头为 `major=1`、`minor=4`。magic、40 字节头、32 字节载荷目录项和 raw/zstd 编码沿用 1.0–1.3。加入需要 1.5 或 1.6 的能力时，写入器使用对应的更高版本，保留显式资源结构。
- 清单使用 `schema=1`。沿用 `meshes`、`textures`、`option_groups`、`component_rules`、`selection_constraints`、`texture_slots`、`parameters`、`mesh_deformations`。`option_groups` 必须存在，可以是空数组。`parameters` 和 `mesh_deformations` 可省略或留空。
- `required_capabilities` 必须包含 `composable-options` 和 `multi-resource-targets`。任意目标组件或网格为静态时，追加 `static-meshes`。按实际使用情况再加入 `body-parameters`、`mesh-position-deltas`、`texture-slots` 等能力。
- 固定外观工程先转换为组合规则，移除 `appearances` 与 `default_appearance_id`。1.0–1.3 的头版本不能携带显式资源字段或 1.4 能力。
- 新建或重新打包时，在清单根级填写 `game_baseline`。封面和自定义详情页都是可选包级资源，使用方法见[通用规范第 3.1、15 节](BEM_FORMAT_SPEC.md)和[自定义详情页 SDK](BEM_WEB_UI.md)。

创作工具沿用 1.2/1.3 的预算。清单最多 4 MiB，目录最多 16,384 项，单个载荷解压后最多 512 MiB，整包最多 2 GiB。组件、贴图、选项和形变的打包上限见[通用规范第 11 节](BEM_FORMAT_SPEC.md)。检查现有包时，游戏运行时按实际数组和选中内容的预算处理。制作新包仍须通过工具校验。

## 目标与资源表

下面截取可编辑工程 `project.json` 的 `manifest` 内容，展示一个大招资源。资源名、Renderer 路径和供体数据均为示意值，制作庄方宜等真实角色时需换成目标平台实测值。

```json
{
  "required_capabilities": [
    "native-materials", "palette-u8", "indices-u32",
    "composable-options", "multi-resource-targets"
  ],
  "target": {
    "kind": "character",
    "id": "chr_0030_zhuangfy",
    "platform": "windows-x64",
    "profile_id": "creator.zhuangfy.forms",
    "revision": "1",
    "snapshot": "author-verified-snapshot",
    "resources": [
      {
        "id": "ultimate",
        "name": "example_ultimate",
        "asset_path": "assets/example/example_ultimate.prefab",
        "platforms": ["windows-x64"],
        "lod": 0
      }
    ],
    "components": [
      {
        "id": 0,
        "resource": "ultimate",
        "renderer_kind": "skinned",
        "renderer_path": "Mesh_all/lod0/body",
        "mesh_name": "body_lod0",
        "original_index_count": 300,
        "bone_names": ["root"],
        "materials": ["body_material"]
      }
    ]
  }
}
```

### 先确定包的归属

| `target` 字段 | 填法 |
| --- | --- |
| `kind`、`id` | `kind` 取 `character` 或 `weapon`，`id` 填所属角色或武器的稳定 ID。同一 `package_id` 更新时保持这两项不变 |
| `profile_id`、`revision` | 使用稳定 ID。第一个字符是 ASCII 字母或数字，其余允许字母、数字、`_`、`.`、`-`，总长 1–96 |
| `snapshot` | 记录资料快照，使用 1–256 字节的非空 UTF-8 字符串 |
| `platform` | 历史常量 `windows-x64`，实际平台由每个资源的 `platforms` 声明 |
| `resources`、`components` | 显式资源表与全包组件表。使用这套结构时移除旧字段 `character_id`、`world_resource` 和 `ui_resource` |

### 再填写每个 prefab

创作工具接受 1–32 个资源。每个 `resources[]` 元素恰好包含以下五个字段，每个资源至少有一个组件。

| 字段 | 约束 |
| --- | --- |
| `id` | 全包唯一稳定 ID |
| `name` | 小写、规范化的精确资源根名，使用稳定 ID 字符规则 |
| `asset_path` | 小写的 `assets/` 下的 `.prefab` 路径。去掉扩展名的文件名必须等于 `name`。不允许反斜线、冒号、空路径段、`.` 或 `..`，不超过 1024 UTF-8 字节 |
| `platforms` | `windows-x64`、`android-arm64` 的非空无重复子集 |
| `lod` | 整数 0–3，表示该资源实际用作 donor 的 LOD |

同一平台内，`name` 和 `asset_path` 各自唯一。当两个平台的同名资源使用不同 LOD 时，分别建两个 ID，并为每行只填写相应平台。例如 `body_win` 指向 Windows LOD0，`body_android` 指向 Android 场景 LOD1。可共用原始几何数据，组件映射分开填写。

## 当前运行时范围

交付入口只处理实际为 `GameObject` 的对象。同名 `Sprite` 或 `Texture2D` 不参与匹配。运行时依据资源根名、Renderer 相对路径、Mesh 和供体信息确定接收器。`asset_path` 用于制作和离线校验，当前不会拿它与 AssetProxy 的实际加载路径逐字核对。

| 场景 | 怎样制作 | 运行时行为 |
| --- | --- | --- |
| Windows 显式目标 | 使用 `lod=0`，填写实际 LOD0 路径 | 使用已有的 LOD0 锁定。其他层级即使能写入格式，也会被 Windows 运行时拒绝 |
| Android 旧角色目标 | 核对 UI LOD0 与场景 LOD1 的对应关系 | 通过 UI 供体适配到 World LOD1。普通角色的 Android 场景模型没有 LOD0 |
| Android 显式目标 | 按资源实际 LOD 填路径、网格、材质和骨骼表。场景使用 LOD1 时填写该层的骨骼编号 | 优先匹配声明的接收器。声明层级缺失时可寻找同槽的其他 LOD，优先细节最高且能唯一确认的接收器 |

Android 上的独立武器和大招也参与 `lod_pipeline` 的层级偏置维护。`EnableForceLOD0` 使用最高可用层级，Android 分支不写 `QualitySettings.maximumLODLevel`。不要仅凭此方法名给缺少 LOD0 的资源填写 `lod=0`。

**平台选择与冲突。** 管理器用 `platform + ':' + name` 比较资源归属。同一 `package_id` 仍会冲突，两个旧包沿用同角色互斥规则。Windows 只选声明了 `windows-x64` 的资源。Android 优先选 `android-arm64`，全包没有该平台资源时可尝试 Windows 资源作为兼容回退。两端分别核实路径、骨骼、材质和顶点声明后再添加平台标签。兼容回退不能证明 Windows 资料适用于手机。

### 可见网格与投影

- Android 按组件编号处理可见网格、`shadowProxyMesh` 和独立 `SP_Mobile` 代理。通过实际 Mesh 引用、Renderer 类型和网格空间确认归属。蒙皮代理还要求骨骼对象及顺序一致。归属不明、快照失败或接口不可用时，保留受影响的投影，已确认的映射与独立几何、材质仍可生效。切回 `keep` 时只恢复归属明确且有原始记录的代理。
- Windows 优先按 `Mesh_all/lodN/<stem>_lodN` → `Shadow_Proxy/SP_Desktop/<stem>_shadowProxyDesktop` 确认唯一对应关系。可见网格与代理共享同一实时骨架即可，任一骨骼表可为另一表的子集。已有样本包括伊冯 `cloth_04` 的 26/24 和提弗洛斯 `body_01` 的 39/35。按 Mesh 身份回退匹配时，需核对骨骼数量、顺序和引用并排除歧义。代理只切换 `enabled`，不接收几何、材质或 bindpose。
- Windows 无法确认映射时，`PrepareWindowsShadows` 会记录 `Windows shadow takeover skipped`。`PrepareResource` 或 `CommitModelJob` 可继续提交几何和材质。跨包切换、停用时的代理恢复依靠已有记录，需实测是否还保留上个包的投影状态。

## 组件与 donor 作用域

`target.components` 在创作工具中包含 1–64 项，`id` 从 0 开始、按全包连续编号。`component_rules[*].target`、`bones[*].component` 和 `draws[*].material_component` 都引用这套编号。只有运行时读入某个资源后才会把组件与供体重映射成局部编号。

| 组件字段 | 约束 |
| --- | --- |
| `resource` | 引用一个 `resources[*].id` |
| `renderer_kind` | `skinned` 或 `static`，与替换网格一致 |
| `renderer_path` | 从资源根起算的精确 Transform 路径，区分大小写。空字符串表示根自身。非空路径不以 `/` 开头或结尾，禁用反斜线、冒号、空段、`.` 和 `..`，最长 1024 UTF-8 字节 |
| `mesh_name` | 原生 Mesh 名。它和 `renderer_path` 在同一个资源内分别唯一，不同资源可以重名 |
| `original_index_count` | 原生三角形索引总数，要求正数且可被 3 整除。100 个三角形填写 300 |
| `bone_names`、`materials` | 工具分别接受最多 65,536 个骨骼名和 256 个材质名。每个名称为 1–256 字节的非空 UTF-8 字符串。静态组件填写 `"bone_names": []` |

以 `Mesh_all/lod0` 至 `Mesh_all/lod3` 开头的标准层级及其子路径必须与资源的 `lod` 一致。自定义路径、根 Renderer 和阴影代理路径按原生资料填写，不根据名称猜测 LOD。1.4 显式目标不允许 `bone_name_aliases`，包括空数组。

**共用几何时复制网格描述，保留载荷 ID。** 假设本体是组件 0，镜像是组件 1。两者可以引用同一组顶点流和索引载荷。给镜像复制一份网格描述，将骨骼供体和材质供体都改成镜像所属资源内的组件编号。骨骼只能来自蒙皮组件，材质可以来自同一资源内任意类型的 Renderer。写入器按字节去重载荷。关闭常规校验也不会允许跨资源借用供体或改变接收器类型。

## 静态与蒙皮 mesh

每个 1.4 网格都要写 `renderer_kind`。两种网格沿用相同的索引、draw、材质、贴图和位置形变字段。

| 项目 | `skinned` 蒙皮网格 | `static` 静态网格 |
| --- | --- | --- |
| 原生组件 | SkinnedMeshRenderer | MeshRenderer 与同一 GameObject 上唯一的 MeshFilter |
| 顶点流 | 3 条非空连续流，第三流采用 4、12 或 32 字节的蒙皮布局 | 1–3 条非空连续流，每条 stride 为 1–64 字节 |
| 属性 | 保留权重与骨骼索引声明，按所选布局校验 | attributes 恰好覆盖各 stride，不留空洞。禁止语义 12 和 13 |
| `bones` | 打包时 1–256 个骨骼，蒙皮索引按局部调色板顺序填写 | 空数组，无伪骨骼或空蒙皮流 |

离线图谱按序列化 GameObject 身份关联 MeshRenderer 和 MeshFilter。缺少 MeshFilter、存在多个 MeshFilter、Mesh 未解析或使用 additional vertex streams 时会报错。静态网格允许空 bindpose。HG 存储声明和游戏运行时顶点声明分别核对。

## 制作与选择计划

### 从草稿开始

BEM Tools 自 1.5.1 起支持 1.4，1.5.0 发行包尚未包含这套格式。当前工具也能处理后续格式。用 `--version` 确认本机工具列出了所需版本。通用 EFMI `convert`、旧角色 recipe 和配套 Blender 导出器仍使用旧角色目标。制作真实大招或武器时，先建立显式工程与资源内的来源映射。

仓库的 `build_bem14_target.py` 读取 NativeAssetReader 原始图谱或新版离线 metadata，根据作者提供的 spec 核对快照、平台、精确 prefab 身份及 LOD，生成未验证的 profile 和可选的 `keep` 工程。独立工具包使用以下命令。

```powershell
.\BetterEndfieldNext.BemConverter.exe target-profile NATIVE_GRAPH.json --spec SPEC.json -o PROFILE.json --project PROJECT.json
```

`profiles/bem14-drafts/` 的 Windows 草稿涵盖庄方宜大招、静态剑和蒙皮法器，分别含 36、1、4 个组件。`runtime_verified`、`conversion_ready` 和 `render_verified` 均为 `false`。把需要改动的组件从 `keep` 改成 `replace`，补充实际网格、供体和载荷。只打包原始草稿不会改变外观。

### 构建与校验

`pack`、`unpack`、`build`、`validate` 和 `bundle` 都支持显式资源。合集 ZIP 可以同时包含旧角色包和 1.4 角色或武器包。发行目录附带 `examples/multi-resource/project/export.bemproj.json`，可以直接执行 `build`。从源码仓库根目录操作时，可使用以下合成示例。

```powershell
python tools/CustomModel/examples/multi-resource/create_project.py research/custom_model/bem14-example
python tools/CustomModel/bem_tool.py build research/custom_model/bem14-example/export.bemproj.json
python tools/CustomModel/bem_tool.py validate research/custom_model/bem14-example/dist/synthetic.bem --resource weapon --platform windows-x64
```

`--resource` 和 `--platform` 只筛选 `inspect` 或 `validate` 返回的选择计划。工具仍对全包各资源及可达状态做几何和预算校验。筛选不会改文件或重排全局组件、网格 ID。平台与资源不匹配会报错。

在 Python 中，`bem_v14.selection_plan(...)` 和 `bem_v11.read_selected_payloads(..., resource=..., platform=...)` 提供同样的筛选。后者只解码相关流、选中的 draw、贴图和活动形变端点，复用共享字节。一个滑条可以影响多个资源。游戏还会为动画驱动准备可供后续采样的形变帧。

### 验证平台差异

以下命令同时生成有效混合网格包、跨资源供体错误包、LOD 与接收器路径冲突包和头版本降级包。用于核对不同资源重名、载荷共享、平台子集、条件显隐和独立形变。

```powershell
python tools/CustomModel/examples/multi-resource/create_project.py research/custom_model/bem14-fixtures --native-fixtures
```

合成示例使用虚构名称和版本基线，其中的武器 LOD1 也用于检查格式。校验成功只证明示例能按规范解析。历史实机记录包括庄方宜大招、武器加载和 PC 热切换。其他目标、资源池复用、Android 显示及投影应按自己的游戏版本实测。

## 发布前核对

- [ ] 每行资源的平台和 LOD 都有对应原生资料，Windows 显式目标使用 LOD0。
- [ ] 组件全包连续编号。每个网格的所有供体与接收器都属于同一资源。
- [ ] 静态与蒙皮流符合各自声明，所有需要生效的组件已配置实际操作。
- [ ] 已完成全包校验，分别在目标场景检查显隐、动作、武器、投影、热切换与停用恢复。

**阅读完毕**
