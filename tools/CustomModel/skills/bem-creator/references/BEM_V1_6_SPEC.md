# BEM 1.6 骨架、骨骼增改与动画映射规范

> **动手前请完整读到文末「阅读完毕」。**
> 如果你用 AI 辅助制作，请让它分段续读，看到文末标记后再改工程。源静止姿态、目标静止姿态和每个网格的绑定矩阵采用三种不同顺序。只复制前面的节点表，可能让网格绑定到错误的骨骼，或让新骨在动作中保持静止。

## 1 设计目标

BEM 1.6 允许作者修改原生骨骼、增加辅助骨、创建整套自有骨架，校准角色整体离地高度，以及单独调整游戏道具的位置。先按需要选择改动范围，再准备对应数据。文中“必须”表示格式或互操作要求，“建议”表示创作经验。

| 想实现的效果 | 推荐做法 | 对应章节 |
| --- | --- | --- |
| 调整角色整体离地高度 | 在目标静止姿态中校准实际骨架根节点的局部平移，核对驱动、蒙皮与挂点 | 第 6.1 节 |
| 只调整武器或道具的位置、角度 | 在 `target.prop_offsets` 写挂点局部偏移，声明 `prop-offsets-v1` 即可使用这项扩展 | 第 8.1 节 |
| 改变身材比例并保留原生挂点、IK 和表情 | 保留原生路径，提供完整的源、目标静止姿态，用 `retarget_source` 驱动改动的节点 | 第 2–6 节 |
| 增加跟随骨或静态辅助骨 | 给新增节点填 `source_path: null`，选择 `follow_source` 或 `identity` | 第 3、7 节 |
| 大幅改变层级或局部轴 | 为目标骨架使用独立路径，逐节点映射原生动画。另行核实手部、武器和面部挂点 | 第 3–8 节 |

使用骨架扩展时，每个涉及蒙皮的资源各自保存完整骨架、原生基线和目标静止姿态。长度和朝向由姿态计算。填写每段骨长比例无法替代完整的局部平移、旋转与缩放。使用骨架或道具扩展的包要求支持 1.6 的读取器，能力组合见第 9 节。

公共容器、封面、自定义详情页与游戏版本基线见[通用格式规范](BEM_FORMAT_SPEC.md)。指定多个 prefab、静态武器或独立大招资源时，同时遵循[显式资源规范](BEM_V1_4_SPEC.md)。详情页交互接口见[自定义详情页 SDK](BEM_WEB_UI.md)。

## 2 术语和姿态模型

| 术语 | 在工程中的含义 |
| --- | --- |
| 源骨架 | 制作时从目标游戏资源取得的原生 Transform 层级和静止局部姿态。请保留未修改的原始数据 |
| 目标骨架 | 包中声明的完整目标层级及目标静止局部姿态 |
| 映射节点 | `source_path` 有值。`path == source_path` 时复用原生 Transform。两条路径不同时创建包自有 Transform |
| 新增节点 | `source_path` 为 `null`，由运行时在声明的父节点下创建 |
| 源姿态 | 游戏 Animator 在当前帧为原生节点生成的局部姿态 |
| 映射姿态 | 把源姿态相对于源静止姿态的增量应用到目标静止姿态的结果 |

设源静止矩阵为 `S`，目标静止矩阵为 `T`，当前帧源局部矩阵为 `C`。三者采用可比较的父节点局部坐标系。通用映射按以下顺序相乘。

```
animated_delta = inverse(S) * C
target_current = T * animated_delta
```

每一帧都用当前动画输出的 `C` 计算，上一帧写出的 `target_current` 不能成为下一帧的输入。按 Unity Transform 的 TRS 规则检查结果能否稳定分解。原生节点 `S == T` 时保留游戏动画，无需重复写入。躯干、四肢和骨盆的平移与缩放策略见第 6 节。

## 3 包内骨架数据

### 3.1 位置与引用

先确定资源键。`target.skeletons`、组件的 `bone_paths` 与 `bind_space` 三处必须使用同一套键。

| 目标结构 | 骨架文档的键 | 每个蒙皮组件的映射 |
| --- | --- | --- |
| 旧式角色 | `world_resource`、`ui_resource` 的实际值 | 两个键都要提供，World 和 UI 分别保存自己的路径与绑定矩阵 |
| 1.4 显式资源 | `target.resources[*].id` | 只填写组件 `resource` 指向的那个键 |

旧式角色保留 `character_id`、`world_resource`、`ui_resource`。例如两个键是 `chr_0003_endminf_postmodel` 和 `chr_0003_endminf_uimodel`。这类包使用 1.6 骨架时，无需声明 `multi-resource-targets`，也不要添加 `resources` 或组件 `resource`。显式资源中，所有包含蒙皮组件的资源都需要一份骨架，纯静态资源无需骨架。

**2.0 另有单根用法。** [2.0 传统角色](BEM_V2_AUTHORING.md)可以只提供 World 或 UI 的骨架和对应的 `bone_paths`、`bind_space`。未声明的一端保留自身绑定。1.6 传统角色仍按上表分别提供双根数据。

下面是显式资源的 **清单片段**，只展示相关能力与目标表。示例使用虚构路径，保留自有根和大腿的静止姿态，由骨盆接收原生动画，裙摆辅助骨跟随原生骨盆。正式工程还要提供公共字段、`option_groups`、组件规则、网格与载荷。把新增能力合并到工程已有列表中。

```json
{
  "required_capabilities": [
    "native-materials",
    "palette-u8",
    "indices-u32",
    "composable-options",
    "multi-resource-targets",
    "skeleton-v1",
    "skeleton-animation-retarget-v1"
  ],
  "target": {
    "kind": "character",
    "id": "chr_example",
    "platform": "windows-x64",
    "profile_id": "creator.rig",
    "revision": "1",
    "snapshot": "example-rig-snapshot",
    "resources": [
      {
        "id": "world",
        "name": "example_world",
        "asset_path": "assets/example/example_world.prefab",
        "platforms": [
          "windows-x64"
        ],
        "lod": 0
      }
    ],
    "skeletons": {
      "world": {
        "coordinate_system": "unity-y-up-left-handed",
        "root_path": "ModRig",
        "rest_poses": {
          "encoding": "trs-f32-le-v1",
          "source_payload": 8,
          "source_count": 3,
          "target_payload": 9,
          "target_count": 4
        },
        "nodes": [
          {
            "path": "ModRig",
            "parent": null,
            "source_path": "ActorRoot/Bip001",
            "driver": {"mode": "identity"}
          },
          {
            "path": "ModRig/Pelvis",
            "parent": "ModRig",
            "source_path": "ActorRoot/Bip001/Bip001_Pelvis",
            "driver": {"mode": "retarget_source"}
          },
          {
            "path": "ModRig/Pelvis/LeftThigh",
            "parent": "ModRig/Pelvis",
            "source_path": "ActorRoot/Bip001/Bip001_Pelvis/Bip001_L_Thigh",
            "driver": {"mode": "identity"}
          },
          {
            "path": "ModRig/Pelvis/CustomSkirt01",
            "parent": "ModRig/Pelvis",
            "source_path": null,
            "driver": {
              "mode": "follow_source",
              "source_path": "ActorRoot/Bip001/Bip001_Pelvis"
            }
          }
        ]
      }
    },
    "components": [
      {
        "id": 0,
        "resource": "world",
        "renderer_kind": "skinned",
        "renderer_path": "Mesh_all/lod0/body",
        "mesh_name": "body_lod0",
        "original_index_count": 300,
        "bone_names": [
          "Bip001_Pelvis",
          "Bip001_L_Thigh"
        ],
        "materials": [
          "body_material"
        ],
        "bone_paths": {
          "world": [
            "ModRig/Pelvis",
            "ModRig/Pelvis/LeftThigh"
          ]
        },
        "bind_space": {
          "world": {
            "mode": "package",
            "count": 2,
            "encoding": "matrix4x4-f32-colmajor",
            "poses": 7
          }
        }
      }
    ]
  }
}
```

这个例子中，`source_count = 3`、`target_count = 4`、`bind_space.world.count = 2`。写好节点表后，先算出下列长度，再生成文件。

| 载荷 ID | ZIP 内路径 | 包含的记录与顺序 | 解压后字节数 |
| --- | --- | --- | ---: |
| 7 | `payloads/0007.bin` | 网格绑定矩阵，按 `bone_paths.world` 的骨盆、大腿顺序 | 2 × 64 = 128 |
| 8 | `payloads/0008.bin` | 源静止姿态，按节点表顺序取有 `source_path` 的根、骨盆、大腿 | 3 × 40 = 120 |
| 9 | `payloads/0009.bin` | 目标静止姿态，包含全部节点，最后一条是裙摆辅助骨 | 4 × 40 = 160 |

原生二进制和 ZIP 容器使用同一组载荷编号与解压内容。示例中 0–6 留给工程其他载荷。实际编号以工程的 `payload_files` 顺序为准。

### 3.2 节点字段规则

每个资源的骨架对象恰好包含 `coordinate_system`、`root_path`、`rest_poses`、`nodes`。`coordinate_system` 固定为 `unity-y-up-left-handed`。每个节点恰好包含四个字段，按父节点在前的顺序写入。

| 节点字段 | 规则 |
| --- | --- |
| `path` | 从资源根起算的完整目标路径，在本资源中唯一。用 `/` 分段，不含首尾斜线、空段、反斜线、冒号、NUL、`.` 或 `..` 路径段。运行时路径最长 4096 UTF-8 字节 |
| `parent` | 唯一根节点填 JSON 的 `null`，其 `path` 与 `root_path` 相同。其余节点引用已声明父节点的完整路径，子路径以父路径和 `/` 开头 |
| `source_path` | 映射节点填唯一的原生完整路径。新增节点填 `null`，仍需保留这个键 |
| `driver` | 至少有 `mode`。仅 `follow_source` 还要填写 `driver.source_path`，且它指向前面已经声明的原生源路径。完整组合见第 7 节 |

组件的 `bone_paths[资源键]` 是无重复项的路径数组，每条路径都必须存在于该资源的目标节点表。`bind_space[资源键]` 给出相同顺序的矩阵载荷，详见第 4 节。静态组件省略这两个字段。

### 3.3 姿态载荷

`rest_poses` 包含 `encoding`、`source_payload`、`source_count`、`target_payload`、`target_count`。`encoding` 固定为 `trs-f32-le-v1`。每条记录按小端顺序写入 10 个 Float32，共 40 字节。

| 字节偏移 | 数据 | 单位与要求 |
| ---: | --- | --- |
| 0–11 | `position.xyz` | 父节点局部空间的平移，单位为米，分量为有限数 |
| 12–27 | `rotation.xyzw` | 归一化四元数，单位旋转为 `[0, 0, 0, 1]` |
| 28–39 | `scale.xyz` | 有限、正数且均匀，通常为 `[1, 1, 1]` |

`target_payload` 对每个节点保存一条目标姿态。`source_payload` 按相同顺序跳过 `source_path == null` 的节点。每个载荷解压后必须恰好等于对应的 `count × 40`。不要在清单中再写一份 TRS，也无需另建姿态索引表。

建议保持轴向一致，避免用于骨长或 IK 计算的骨段退化成零长度。局部平移为零可用于位于原点的根节点。静止姿态不支持非均匀、零或负缩放。含剪切的矩阵无法稳定表示成所需 TRS。当前动画路径还要求缩放的 X 分量大于 `0.0001`，与 Y、Z 的差值均小于 `0.0001`，且四元数长度平方与 1 的差不超过 `0.001`。

GLB/glTF 2.0 可用于 Blender 与创作工具之间交换节点、TRS、Skin joints 和 inverse bind matrices。转换到 BEM 时，还要补齐游戏源路径、成对的静止姿态和每个节点的驱动策略。运行时直接读取 BEM 清单及其载荷。

### 3.4 源骨架身份

从每个原生资源单独保存规范路径、父子关系和静止局部 TRS，再开始修改目标骨架。完整骨架覆盖参与变形、蒙皮或挂接的节点，无关 Transform 可省略。禁止把另一资源的 palette 或修改后的目标骨架当作当前资源的原生基线。

游戏运行时按完整路径查找源 Transform。路径相同的映射节点复用原生 Transform，保留原生父子关系。需要重挂或改名时，使用独立的目标路径，让运行时为其创建自有 Transform。自有骨架的根通常挂在源根的父节点下。没有显式映射时，不按相似名称猜测源骨。

当前清单没有独立的源骨架摘要字段。核对时应对照节点路径、父子关系和源静止姿态。不要把资源版本 `game_baseline` 当作骨架数据。将来若引入摘要，还需统一精度、路径编码、排序、版本盐和算法，摘要也不能替代逐节点诊断。

## 4 蒙皮和 bindpose

将组件的 `bone_paths[资源键]` 看作该网格按顺序排列的骨骼表（palette）。蒙皮索引 0 取第一条路径及第一条矩阵。原生供体表 `mesh.bones` 可以比这份表短。例如原表有 156 项，新增一根骨后，World 和 UI 都有 157 条路径和 157 份绑定矩阵，索引 156 就能指向新增骨。如果 UI 仍只有 156 项，共用同一网格会在 UI 越界。请补齐所需的真实路径和矩阵，或分开网格。不要把带权索引改回 0。

组件的 `bind_space[资源键]` 必须包含四项。

| 字段 | 填法 |
| --- | --- |
| `mode` | 固定为 `package` |
| `count` | 与同一组件、同一资源的 `bone_paths` 长度一致 |
| `encoding` | 固定为 `matrix4x4-f32-colmajor` |
| `poses` | 载荷 ID。每根骨骼一条列优先的 Unity `Matrix4x4`，16 个小端 Float32，合计 `count × 64` 字节 |

每个网格按自己的 Renderer 空间计算矩阵。绑定矩阵与资源级 TRS 各自存放。设静止时骨骼世界矩阵为 `W_bone_rest`，Renderer 世界矩阵为 `W_renderer_rest`，两式应当同时成立。

```
B = inverse(W_bone_rest) * W_renderer_rest
skin_rest = inverse(W_renderer_rest) * W_bone_rest * B = I
```

至少用一次非单位 Renderer 变换核对 `skin_rest ≈ I`。只算 `W_bone * B` 会漏掉 Renderer 的位置、旋转或缩放。顶点也要位于对应网格的局部空间。使用 1.6 骨架的组件不能填旧路径的 `bind_space.mode = target`。缺少绑定矩阵或顺序错误时，应修正包内数据，不会自动借用原生 bindpose。

## 5 BE 资源接入

包里只需按前文提供骨架与载荷，游戏继续管理对象加载。下表说明出错时应从哪一层查起。

| 运行时阶段 | 处理内容 | 建议检查 |
| --- | --- | --- |
| 识别资源 | 匹配资源根和 Renderer，收集 Transform、父子关系和原生骨骼 | 资源键、平台、LOD、所选资源是否与制作资料一致 |
| 准备骨架 | 按父节点顺序复用原生骨或创建自有骨，建立源路径与目标路径映射表 | 所需路径是否唯一，父节点是否先出现，驱动源是否存在 |
| 准备 palette | `PreparePalette` 在已准备好的目标表中解析每根骨骼 | 路径数量、顺序和 `bind_space.count` 是否与蒙皮流一致 |
| 构建与提交 | 构建包内网格，写入绑定矩阵、骨骼数组和材质，提交到 Renderer | 网格局部空间、原生材质和绑定矩阵是否匹配 |

同步路径的主要调用顺序如下，可用于对照日志。异步加载也必须先准备共享骨架，再生成各组件的 palette。

```
ResourceFinish
  -> ProcessResource
    -> PrepareResource
      -> CaptureGenericResourceBindings
      -> skeleton validate / bind / create
      -> PreparePalette for every component
      -> build package Mesh and bindpose
    -> RememberResource
    -> CommitResource
```

`PreparePalette` 不会边查找边创建骨骼。新增节点由 `ConstructionScope` 和相应的 `PreparedBinding` 管理，随 `ApplyPreparedBinding` 和 `CommitResource` 进入资源生命周期。依赖同一棵骨架的组件必须看到一致的准备结果。失败、关闭、热切换和角色销毁时会清理不再使用的自有节点。

## 6 原生动画保留

Animator、游戏脚本、IK 和武器系统继续更新原生骨架。Windows 与 Android 通过引擎方法 Hook 在蒙皮前采样当前帧姿态，写入需要修改的原生节点和自有目标节点。下一帧动画更新前，运行时按上次写入记录恢复仍由自己控制的原生值。

- **原生骨骼**。躯干与四肢骨段保持目标静止平移及缩放，映射动画旋转。骨盆的动画位移按源、目标静止比例调整。其他骨骼依各自的平移策略处理。符合条件的双手武器可用副手 IK 补偿，保留目标骨长。
- **姿态未改的原生骨骼**。直接保留动画。若同时给新增骨提供跟随源，运行时仍采样其姿态。
- **整套自有骨架**。目标路径与原生路径分开，游戏更新原生链，BE 按驱动声明写入自有链，组件 palette 指向自有链。作者需额外检查挂点、握持动作、表情和状态混合。

### 6.1 校准角色整体离地高度

**迁移旧包。** 本分支读取 1.5 包时不再应用历史字段 `root_offset`、`visual_root_offset`，其他材质和动效仍可使用。先在原始工程中找出旧位移作用的节点和父坐标系，再按以下步骤计算目标局部位置。修改目标静止姿态后，保留源姿态用于映射。

角色整个身体悬空或陷地时，先用同一站姿比较原角色和替换模型的鞋底。只有鞋跟或单脚穿地时，先查网格、权重和脚部 IK。下面的调整会影响整条子树。

1. 在每个受影响的 `target.skeletons[资源键]` 中找到 `root_path`。确认它确实带动需要移动的骨骼。World、UI 以及其他独立资源分别核对，不按骨名猜测，也不移动角色的游戏逻辑对象。
2. 保留源静止姿态。在 `rest_poses.target_payload` 中按节点顺序找到该根节点的 40 字节记录。前三个 Float32 是**相对父节点的局部位置，单位为米**。只改需要的分量，保留四元数与缩放。例如，父节点局部 Y 轴竖直向上且单位缩放时，要抬高 4 厘米，原位置 `[0, 0.12, 0]` 应写为 `[0, 0.16, 0]`。每次从原始位置算出目标值，避免重复相加。
3. 复用原生根且要映射动作时，给该节点指定 `retarget_source`，声明 `skeleton-v1` 与 `skeleton-animation-retarget-v1`。原生节点的 `identity` 会保留游戏姿态。独立自有根可保留静止姿态，或在有明确源路径时映射动画。
4. 只校准现有骨架的位置时，先保留原有绑定矩阵，核对蒙皮结果。把相同移动再烘入顶点可能叠加位移，按移动后的骨骼重新计算逆绑定也可能抵消位移。若原工程没有骨架，先按第 3–5 节补齐完整层级、双份姿态和每个蒙皮组件的绑定数据。
5. 在站立、走动、攻击与切换前后检查脚底和握持点。独立 Renderer 和另一棵骨架未必跟随。只校准武器或道具时使用第 8.1 节的方法。

迁移旧工程时，先核实原位移作用的节点与父坐标系。只在二者一致时，才可把原位移换算为上述目标位置。保留原包，在副本上撤掉旧位移设置和对应能力声明，避免两套调整叠加。

## 7 新增骨骼驱动

节点自身的 `source_path` 与 `driver.source_path` 含义不同。前者标识该节点对应的原生骨，后者只用于指定新增骨的跟随对象。

| `driver.mode` | 节点的 `source_path` | `driver.source_path` | 行为 |
| --- | --- | --- | --- |
| `identity` | 可为原生路径或 `null` | 省略 | 不添加动画映射。自有节点保持目标局部静止姿态并随父节点运动，复用的原生节点继续受游戏控制 |
| `retarget_source` | 必填原生路径 | 省略 | 将该源骨的姿态增量映射到目标骨。可以写回复用的原生节点，也可以驱动独立自有节点 |
| `follow_source` | 必须为 `null` | 必填，引用此前节点声明的原生源路径 | 让新增节点继承指定源骨的局部动画增量，并叠加自己的目标静止姿态 |

使用后两种模式时，还需声明 `skeleton-animation-retarget-v1`。只有静态辅助骨且所有节点都用 `identity` 时，无需这项能力。新增骨可以写入 palette，但游戏 Animator 不会自动给它添加动画曲线。

`follow_source` 按第 2 节的相对姿态计算，源骨必须唯一，驱动关系不得形成环。当前运行时要求源、目标静止四元数的点积绝对值至少为 `0.9999`。出现 `follow_source rest rotation mismatch` 时，先核对两个节点的局部轴和静止旋转。该模式不提供摆动、延迟、物理或独立动画轨。

建议给新增骨绑定一小块容易辨认的网格，依次检查静止、行走、跑步、攻击和过场。若动作中没有预期变形，先查路径和驱动，再核对蒙皮权重与绑定矩阵。

## 8 双骨架、克隆和事务

World、UI 和不同 LOD 各自解析源路径。Android 旧角色包可能以 UI LOD0 为供体适配 World LOD1。需要配对的两侧保持一致提交，配对失败时保留或恢复有效的原始绑定。独立组件的数据错误可以局部回退。Android 可忽略缺失的无依赖原生叶节点，前提是它不参与 palette、子节点关系、跟随驱动或道具挂接。路径歧义和缺少必要节点仍会使相应绑定失败。

游戏从模板创建克隆时，每个实例都要绑定本实例的 Transform，禁止把模板对象的骨骼指针写给克隆。多个网格共享原生骨架时，协调器按实例的骨架根关联 Renderer，每帧只更新同一节点一次。

切回原模型、停用包、热切换或退出场景时，协调器停止更新，恢复仍存活且保留上次写入结果的原生节点，并清理已无人引用的自有骨架。原生对象判活和锁顺序由 BE 的对象生命周期机制管理。

### 8.1 原生道具局部偏移

只想校准道具时，在 `project.json` 的 `manifest.target` 添加 `prop_offsets`，并在 `manifest.required_capabilities` 追加 `prop-offsets-v1`。这项扩展可独立使用。按第 3.1 节选择对应的资源键，World 和 UI 可用不同偏移。每个列出的资源填写 1–64 条规则。

下面的清单片段给场景资源的一个挂点增加 3.5 厘米的局部 Y 轴偏移，保持原旋转。

```json
{
  "required_capabilities": [
    "native-materials", "palette-u8", "indices-u32",
    "composable-options", "prop-offsets-v1"
  ],
  "target": {
    "prop_offsets": {
      "chr_0040_sweetpie_postmodel": [
        {
          "anchor_path": "Root/PropBone_Root/PropBone_01",
          "translation": [0.0, 0.035, 0.0],
          "rotation": [0.0, 0.0, 0.0, 1.0]
        }
      ]
    }
  }
}
```

| 字段 | 填法 |
| --- | --- |
| `anchor_path` | 从资源根起算的唯一挂点路径，省略根自身名称，最多 4096 UTF-8 字节 |
| `prop_name` | 可选。道具根 GameObject 名称，区分大小写，最多 256 UTF-8 字节。不含路径分隔符与 Unity 添加的 `(Clone)` 后缀 |
| `translation` | 沿挂点局部轴的三个有限数，单位为米，默认 `[0, 0, 0]` |
| `rotation` | Unity 的 `[x, y, z, w]` 单位四元数，默认 `[0, 0, 0, 1]`。长度平方与 1 的差不超过 `0.001` |

每条规则至少填 `translation` 或 `rotation` 中的一项。同一挂点有多条规则时，每条都要填写不同的 `prop_name`。省略名称时，该挂点只能有一个活动的直接子对象。缺少挂点或候选不唯一时跳过该规则，开发诊断可用于排查。

运行时在蒙皮前对游戏当前挂接的活动道具叠加偏移。位置按 `p' = p + translation`，旋转按 `q' = rotation * q`，注意乘法顺序。游戏继续负责道具显隐、换绑和销毁。下一帧动画更新前或资源切换时，运行时只恢复仍在原挂点且保留上次写入结果的通道。

### 武器握持的动态补偿

运行时实际改写原生骨骼时，会自动识别 `wep_R`、`wep_L` 及双手下的 `wpn_R_slot_*`、`wpn_L_slot_*` 挂点。匹配对象必须是唯一活动的直接武器子对象，名称以 `wpn_` 或 `p_wpn_` 开头，排除槽位节点。已有包无需增加声明或重新打包。仅映射独立自有骨架时，不应依赖这项补偿。

下一帧脚本更新前，运行时记录上帧重定向后的挂点位置，恢复原生骨骼，再把位置差换算到恢复后的挂点局部空间。仅对长度大于 0.1 毫米且小于 30 厘米的位移做临时平移。蒙皮前撤回临时写入，保留作者配置的局部校准。命名规则优先，每件武器只补偿一次。自动补偿不改变旋转，快速动作可能有一帧滞后。

历史样本在多个角色的大世界中观察到补偿效果，在人物详情页尚未观察到同样效果。请分别测量两个场景，避免用详情页的偏差反推大世界固定偏移。

## 9 版本和兼容性

- BEM 1.6 的二进制头为 `major=1`、`minor=6`。当前支持的 minor 为 0–6。ZIP 的 `format_version` 是容器版本提示，写回二进制时由头版本和能力声明表达兼容性。旧读取器遇到未知头版本或必需能力时应拒绝。
- 1.6 沿用组合工程。提供 `option_groups`、`component_rules` 和 `composable-options`。有 `target.skeletons` 就声明 `skeleton-v1`，有动画映射再加 `skeleton-animation-retarget-v1`。只用 `prop-offsets-v1` 时省略 `skeletons`、`bone_paths` 和 `bind_space`。
- 目标结构独立选择。显式资源要有 `multi-resource-targets`，静态网格还要有 `static-meshes`。骨架扩展本身不要求改用显式目标。
- `mesh_deformations` 可共存。形变在网格局部位置通道中叠加，按实际 Float32 XYZ 的位置属性写入。保留绑定矩阵、法线、切线、UV 和蒙皮数据。
- 每份骨架最多 65,536 个节点，每个资源最多 64 条道具偏移规则。为兼容严格原生校验和常用 UInt8 蒙皮索引，每份组件 palette 建议控制在 256 根以内。Python 的 1.6 骨架路径表可通过更大的长度检查，基础网格和目标读取器仍有各自约束。公共预算见[通用规范第 11 节](BEM_FORMAT_SPEC.md)。

## 10 验收设计

先做离线结构和矩阵检查，再分别进入目标场景核对动画。记录游戏版本、平台、角色、动作状态、源姿态、目标结果和日志。下表列出验收目标，既往已验证的范围见第 11 节。

| 编号 | 判定 |
| --- | --- |
| AC-1 | 完整骨架可以序列化、读回、校验，路径唯一、父节点在前、无环且无孤儿节点 |
| AC-2 | 核对必要源路径、父子关系和源静止 TRS。路径缺失或重复时保留有效绑定，Android 无依赖叶节点例外 |
| AC-3 | 新增节点在模板中恰好创建一次，所有引用它的 Renderer palette 在提交后回读一致 |
| AC-4 | 每个 package bindpose 在单位及非单位 Renderer 变换下满足 `inverse(W_renderer) * W_bone * B ≈ I` |
| AC-5 | 一个角色的多个 Mesh 共用同一 Transform 对象，骨骼协调器每帧至多映射每根节点一次 |
| AC-6 | World/UI、Android 配对资源、Prefab 克隆、热切换、切回 Original 和角色销毁无骨架残留、崩溃或相互依赖项的半提交 |
| AC-7 | 在实际 Animator 动作下，对含平移曲线、无平移曲线、旋转曲线、混合和状态切换的骨骼验证映射输出。写入发生在 Animator 之后、蒙皮读取之前 |
| AC-8 | `follow_source` 新骨在行走、跑步、攻击、过场中按声明的源骨变化。停止动画时回到确定姿态 |
| AC-9 | 非法矩阵布局、非有限 TRS、非均匀或非正缩放、重复路径、错误 palette 和能力缺失均确定性拒绝 |
| AC-10 | 代表性 4 角色同屏场景测量每帧 Transform 读写数、CPU P95、对象数和切场景后的残留对象数 |

## 11 实施里程碑

| 阶段 | 已有记录 | 仍需作者确认 |
| --- | --- | --- |
| 一、格式与离线工具 | 完成 1.6 骨架字段、路径、能力和载荷的序列化与读回。样本核对过矩阵顺序、TRS 和各网格的静止闭合 | 自己导出器的单位、坐标系和矩阵排列 |
| 二、静态骨架运行时接入 | Windows 与 Android 已有测试角色完成创建、palette 绑定、资源提交、克隆接管和失败恢复 | 本包各资源的节点身份和新增骨可见变形 |
| 三、动画驱动 | 历史实机样本覆盖 Windows 和 Android 的 World、角色 UI、编队实例、原生骨骼写回及动作播放 | 新版本游戏、不同角色、复杂动作、挂点、多角色性能和自动化验收 |

历史测试只覆盖记录中的样本。开发诊断默认关闭，需要时可使用 `runtime-diagnostics.enabled`，详细排查流程见[运行时兼容说明](BEM_RUNTIME_COMPATIBILITY.md)。

## 12 明确不承诺的能力

- 新增骨不会自动得到 Animator 曲线或 Avatar 映射。更换、改名或重挂原生 Transform 后，原有动画兼容性需重新验证。
- 1.6 没有定义包内骨骼动画轨、多动作混合或 Animator Controller 编辑。也不保证骨骼物理、布料碰撞体、IK、约束或任意第三方骨架的动作映射。
- Canvas 回调、资源泵或任意 LateUpdate 都不能保证赶上当前帧蒙皮。写入时序由运行时管理。
- 不支持非均匀、零或负的静止缩放及剪切变换。叠加多种偏移补偿时，作者负责避免重复位移。

## 发布前核对

- [ ] 资源键覆盖所有蒙皮目标，每条节点路径唯一，父节点与跟随源均已先声明。
- [ ] 源、目标姿态按各自顺序写入，长度分别为记录数 × 40。每个网格的绑定矩阵长度为 palette 长度 × 64。
- [ ] 已用非单位 Renderer 变换核对静止闭合。每个驱动模式都声明了需要的能力。
- [ ] 已分别检查 World、UI、克隆、武器握持和停用恢复。只用道具偏移时已核对挂点与活动子对象。

**阅读完毕**
