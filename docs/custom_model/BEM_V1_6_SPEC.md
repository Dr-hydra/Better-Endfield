# BEM 1.6 格式规范：完整骨架、骨骼增改与动画映射

本文定义 BEM 1.6 的包内骨架数据、动画映射和原生道具偏移格式，以及运行时必须遵守的处理契约。骨架数据支持调整原生骨骼、增加新骨骼，以及在大幅修改比例或层级时创建整套自有骨架。

本规范为 BEM 1.6 正式格式定义。参考实现已覆盖 Windows 与 Android 的传统和显式资源包解析、骨架准备、World/UI 实例接管及动画写回，并经过实机验收。具体游戏版本、角色资源和平台仍须由包作者针对目标单独确认。下文“必须”表示格式或运行时互操作要求，“应”表示推荐的作者工作流。

包级封面和自定义详情页按 [BEM 格式规范](BEM_FORMAT_SPEC.md) 第 3.1 节处理。两者均为可选展示资源，无需声明渲染能力。网页接口见 [自定义详情页规范与 JavaScript SDK 参考](BEM_WEB_UI.md)。

## 1 设计目标

1. 使用骨架能力时，BEM 包保存目标资源的完整骨架层级和目标静止姿态，供各 Mesh 的骨骼 palette 引用。
2. BEM 包同时保存原生源骨架基线，使运行时能验证目标资源是否匹配作者制作时使用的骨架。
3. 包内所有蒙皮 Mesh 通过骨骼路径引用同一份骨架文档，并携带与自身 Mesh 空间相符的 bindpose。
4. 推荐复用原生骨骼，保留游戏已有的动画、IK、武器挂点和面部驱动关系，按需写回变骨并增设辅助骨。只有在比例、骨骼轴向或层级需要大幅修改时，才应采用整套自有骨架，并显式映射原生动画。
5. 新骨骼必须声明动画驱动关系。它可以继承父骨运动，也可以跟随指定的原生源骨；不得假定 Animator 会自动驱动新增节点。
6. BEM 1.6 是不兼容的格式能力。旧运行时遇到 1.6 头版本或不认识的必需能力时必须拒绝加载。

1.6 不以每边长度比作为骨架真相源。长度、朝向和位置由完整目标静止 TRS 表示，派生统计值由工具从姿态计算。这样骨架层级、目标位置和运行时应用方式引用同一份数据。

## 2 术语和姿态模型

- **源骨架**：游戏资源中作者针对的原生 Transform 层级及其静止局部姿态。
- **目标骨架**：包内声明的完整层级和目标静止局部姿态。
- **映射节点**：目标骨架中声明了 `source_path` 的节点。`path == source_path` 时引用原生 Transform。两条路径不同时创建自有 Transform。
- **新增节点**：目标骨架中没有源骨架对应节点，由 BE 在资源层级中创建的 Transform。
- **源姿态**：Animator 在当前帧对原生节点生成的局部姿态。
- **映射姿态**：把源姿态相对源静止姿态的动画增量应用到目标静止姿态后得到的局部姿态。

对一个被改动的原生节点，定义源静止矩阵 `S`、目标静止矩阵 `T` 和 Animator 当前局部矩阵 `C`，三者都在同一父节点局部空间中。期望映射为：

```
animated_delta = inverse(S) * C
target_current = T * animated_delta
```

运行时每帧都从 Animator 输出的 `C` 计算，不得把上一帧写出的 `target_current` 当成本帧动画输入。实现必须使用 Unity Transform 的 TRS 约定，验证矩阵乘法顺序，并拒绝无法稳定分解为受支持 TRS 的结果。此公式描述通用动画增量。原生骨写回时按第 6 节处理骨长、骨盆位移和缩放。

未改动原生节点满足 `S == T`，应沿用原始动画姿态，不进入映射写入集。新增节点不属于游戏已有 Avatar 或动画曲线，必须用第 7 节声明的驱动策略。

## 3 包内骨架数据

### 3.1 位置与引用

1.6 不改变目标资源模型。旧式角色目标继续使用 `character_id`、`world_resource` 和 `ui_resource`；1.4 显式目标继续使用 `target.resources` 和组件的 `resource`。使用骨架能力时，两种目标都在 `target.skeletons` 中按资源 ID 保存完整骨架文档，资源 ID 分别取旧式目标的 `world_resource` / `ui_resource` 值，或显式目标的 `resources[*].id`。1.6 不要求 `multi-resource-targets` 能力。

组件的 `bone_paths` 与 `bind_space` 都是按资源 ID 索引的对象。旧式组件通常同时列出 world 和 UI 两份 palette；显式资源组件只列出其所属资源。这样同一个组件在不同资源中可以有不同路径和 bindpose，同时保留原有目标结构及其资源匹配方式。

```json
{
  "required_capabilities": ["skeleton-v1", "skeleton-animation-retarget-v1"],
  "target": {
    "resources": [
      {
        "id": "world",
        "name": "example_world",
        "asset_path": "assets/example/example_world.prefab",
        "platforms": ["windows-x64"],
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

旧式角色目标使用相同的 `skeletons` 和组件映射字段，只保留旧目标字段。例如 `target.skeletons` 的键为 `chr_0003_endminf_postmodel` 与 `chr_0003_endminf_uimodel`，组件的 `bone_paths`、`bind_space` 也分别以这两个资源 ID 为键。旧目标不增加 `resources`、组件 `resource` 或 1.4 的能力声明。

示例展示 BEM ZIP 包中的 manifest 结构。姿态 payload 8、9 和 bindpose payload 10 对应 ZIP 内的 `payloads/0008.bin`、`payloads/0009.bin`、`payloads/0010.bin`。BEM 原生二进制容器使用同一组 payload ID 和内容，只有外层封装不同。

### 3.2 节点字段规则

| 字段 | 规则 |
| --- | --- |
| `path` | 从资源根起算的规范完整路径，包内唯一，不使用名称模糊匹配 |
| `parent` | 根节点为空，其余节点必须引用前序节点，形成无环单根树 |
| `source_path` | 映射节点必须有值且唯一映射；新增节点必须为 null |
| `driver.mode` | `identity`、`retarget_source` 或 `follow_source`，见第 7 节 |
| `driver.source_path` | 仅 `follow_source` 必填，必须指向原生节点 |
| `bone_paths[resource_id]` | 与该组件在对应资源中的 skin palette 一一对应，路径不得重复，所有路径必须存在于该资源骨架文档 |
| `bind_space[resource_id].poses` | 对应资源 palette 顺序的矩阵 payload，长度严格为 `count × 64` 字节 |

### 3.3 姿态载荷

骨骼拓扑、路径和驱动关系属于 manifest 元数据。源静止姿态、目标静止姿态和每个 Mesh 的 bindpose 作为 BEM payload 存储。BEM ZIP 包按现有规则将 payload `N` 存为 `payloads/NNNN.bin`，外层 ZIP 可压缩 payload，解压后的字节必须与 BEM 原生二进制容器中同 ID 的 payload 完全相同。

`rest_poses.encoding = "trs-f32-le-v1"` 表示每条姿态记录 10 个 LE float32，共 40 字节。字段顺序为 `position.xyz`、`rotation.xyzw`、`scale.xyz`。`target_payload` 按 `nodes` 数组顺序为每个节点保存一条目标静止姿态。`source_payload` 按相同节点顺序筛选 `source_path != null` 的原生节点保存源静止姿态。`target_count` 必须等于节点数，`source_count` 必须等于原生节点数，payload 长度必须与数量乘 40 严格相等。

新增节点没有源静止姿态记录。静止 TRS 不在 manifest 重复存储，避免 JSON 与二进制内容出现两个权威值。Quaternion 必须归一化。`1.6` 姿态记录要求有限位置分量、归一化旋转和有限正的均匀缩放（`scale.x == scale.y == scale.z > 0`）。非均匀缩放、零或负缩放不受支持。运行时还要求变换能稳定表示为 Unity TRS；含剪切或不能稳定分解的映射结果必须拒绝。所有记录都按节点表顺序读取，不增加独立的姿态索引映射。

`bind_space[resource_id].poses` 使用独立 payload，每根 palette 骨骼一条 16-float32 矩阵记录。资源级源/目标 TRS payload 描述完整骨架，组件和资源级 bindpose payload 描述某一个 Mesh 如何绑定到该骨架，两者不能合并或相互推导。

GLB/glTF 2.0 可作为 Blender 与创作工具之间的骨架和蒙皮交换格式，提供标准节点层级、TRS、Skin joints 和 inverse bind matrices。但它不定义 BEM 所需的游戏源路径匹配、源/目标静止姿态配对、驱动策略或 BE 资源事务。工具可以导入或导出 GLB，生成和验证时仍转换为上述 BEM manifest 与 payload 契约。运行时不直接把 GLB 当作第二套包内骨架协议。

位置单位为米，旋转为归一化四元数，缩放 1.6 仅接受有限正的均匀缩放。禁止负缩放、非有限分量、零长度局部骨段和非均匀根缩放。路径别名如需支持，必须是显式且唯一的映射表，不得运行时按同名猜测。

完整骨架包括目标资源层级内所有参与角色变形、蒙皮或骨骼挂接的节点。资源中与骨架无关的 Transform 不进入此文档。每个目标资源的骨架身份和源基线单独校验，禁止让一个 Mesh 从另一个资源借 palette 骨骼。

目标节点的 `path` 属于包内独立命名空间，不得解析成或复用原生 Transform。`source_path` 只用于读取游戏源骨骼及其静止姿态。目标节点可以保留源骨架的父子关系，也可以在包内重挂或改名；其 `parent` 必须指向较早声明的目标节点。运行时为整套目标骨架创建独立 Transform 层级，只有骨架根可挂在资源的源骨架父节点下作为空间锚点。

声明 `source_path` 的目标节点可使用 `retarget_source` 从相应源节点取姿态并映射到自有骨骼。`identity` 表示目标节点保持包内静止姿态。新增目标节点使用 `follow_source` 或 `identity`。任何驱动模式都只写目标骨架。

### 3.4 源骨架身份

源基线由规范路径、父路径和源静止局部 TRS 构成。构建器应从目标游戏资源导出基线，不能从创作者改后的目标骨架反向推导。运行时必须对当前目标资源建立相同的源基线并验证。

若采用摘要字段，摘要只覆盖规范化后的源骨架数据，不覆盖包内 `source_rest` 自身。浮点规范化精度、路径字节编码、排序、版本盐和摘要算法需在 schema 实现前定稿。摘要用于快速身份检查，逐节点结构和 TRS 比较仍负责给出具体错误。

## 4 蒙皮和 bindpose

每个 Mesh 的 palette 由 `bone_paths` 定义，顺序必须与 skin index 对应。1.6 中 package bindpose 必须按 Unity `Matrix4x4` 内存布局列优先编码为 16 个 LE float32。

对骨骼世界矩阵 `W_bone` 和 Renderer 世界矩阵 `W_renderer`，Unity 蒙皮 bindpose 的关系为：

```
B = inverse(W_bone_rest) * W_renderer_rest
skin_rest = inverse(W_renderer_rest) * W_bone_rest * B = I
```

验收必须包含非单位 Renderer 变换，不能只用 `W_bone * B == I`。运行时 `PreparePalette` 根据完整骨架将每个 palette 路径解析到本资源中的 Transform，并将对应 package bindpose 与骨骼数组一起设置。网格顶点也必须在包内声明的 Mesh 局部坐标系中。

`bind_space.mode = target` 仅用于非 1.6 旧路径。1.6 资源必须使用 `package`，payload 数量与 `bone_paths` 严格相等。缺字段或校验失败即拒绝，不退回 donor bindpose。

## 5 BE 资源接入

1.6 复用 BE 已有资源交付流程，并在交付的游戏资源模板上准备完整替换。BEM ZIP 已是原生单模型容器，包含 manifest 和按 payload ID 命名的二进制文件。骨架数据沿用这套容器和 payload 读取路径，不再增加一套并行的文件打包或运行时解码入口。

已存在的同步路径为：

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

骨架准备必须早于 `PreparePalette` 和 Mesh 构建。处理步骤如下：

1. 在资源根下收集原生 Transform、完整路径、父子关系和各 Mesh 的原骨骼及 bindpose。
2. 验证资源身份以及包内每个 `source_path` 是否唯一匹配原生源骨骼，并核对源静止姿态。
3. 按拓扑顺序准备目标 Transform。复用原生节点时保留其父子关系。新增节点挂在声明的父节点下，整套自有骨架的根挂在匹配源根的父节点下。
4. 建立 source path 与 package path 映射表。原生节点可同时作为动画源和 palette 目标，自有节点只进入 package map。
5. 按各 Mesh 的 `bone_paths` 从 package map 生成 palette。
6. 构建 Mesh 和 package bindposes，准备材质及其他既有资源。
7. 作为一个资源事务提交 Renderer 骨骼数组、Mesh、材质和骨架节点。

实现应在 `PrepareResource`、`PreparePalette`、`ApplyPreparedBinding` 和 `CommitResource` 的资源准备链路中接入骨架。先解析并准备完整骨架，再根据完整路径生成 palette。新增节点必须纳入 `PreparedBinding` / `ConstructionScope` 生命周期，以便失败回滚、资源关闭、热切换和角色销毁时成组清理。

不得在 `PreparePalette` 中边解析边创建骨骼。所有组件共用的骨架先一次性准备和验证，随后才生成 palette，确保一处失败不会留下只有部分部件引用的骨架。

## 6 原生动画保留

游戏 Animator、脚本、IK 和武器系统继续驱动原生源骨架。Windows 与 Android 运行时通过引擎方法 Hook 在蒙皮前采样本帧源姿态，再写入改动的原生节点和自有目标节点。下一帧动画更新前按写入记录恢复原生节点，避免映射结果进入下一帧动画输入。静止姿态相同的原生节点保留原始动画，仅在作为新增骨的跟随源时采样。

原生骨的躯干和四肢骨段锁定目标静止平移及缩放，只映射动画旋转。骨盆的动画位移按源、目标静止比例调整。其余骨骼按现有平移策略处理。双手武器在满足触发条件时可使用副手 IK 补偿，保留目标骨长。

整套自有骨架通过不同于 `source_path` 的目标路径创建。游戏继续更新原生链，BE 将源姿态映射到自有链，组件 palette 引用自有链。大幅改骨时，作者需要另外核实武器、道具挂点及面部跟随关系。不同角色与场景中的动画混合、脚本写入和配对资源仍需分别验收。

## 7 新增骨骼驱动

每个新增节点必须选择明确的驱动模式。

| 模式 | 行为 | 1.6 状态 |
| --- | --- | --- |
| `identity` | 保持目标局部姿态，不声明有动画 | 可实现，节点本身静止 |
| `follow_source` | 新节点跟随指定原生源节点相对源静止姿态的局部动画增量，再应用自己的目标静止 TRS | 由运行时显式采样并写回，不代表 Animator 自动识别新增节点 |
| `retarget_source` | 将指定源姿态增量映射到目标静止姿态，目标可为原生或自有节点 | Windows 与 Android World/UI 接入并实机验收 |
| 包内骨骼动画轨 | 由 BEM 提供每帧动画数据 | 1.6 不定义 |

`follow_source` 只能表达跟随关系，不能替代摆动、延迟、物理或独立关节动画。若作者需要新骨独立运动，必须等包内动画或已验证的程序驱动能力另行定义。不得宣称游戏 Animator 会自动识别包内新增骨骼。

`follow_source` 的映射与 `retarget_source` 使用相同的相对静止姿态模型。驱动源必须是唯一匹配的原生节点，且不得形成驱动环。运行时按源节点的 `inverse(source_rest) * source_current` 计算动画增量，再将其应用于新节点的 `target_rest`。当源节点和新节点局部轴约定不兼容、映射结果不能表示为受支持 TRS 时，构建或运行时拒绝该驱动关系。

新增节点的 Renderer palette 可引用该路径。骨骼表创建成功并不证明该节点会产生预期变形，必须通过可见网格和游戏动作的端到端样例验证。

整套自有骨架仍需适配武器挂点和握持目标。需要保留游戏挂点与 IK 的角色优先采用原生骨骼，按实际偏差配置道具偏移。

## 8 双骨架、克隆和事务

World、UI、LOD 是不同的资源实例，必须独立解析源路径并各自构建骨架映射。安卓旧角色可能通过 UI donor 与 World LOD 关系准备资源，配对资源仍作为一个原子事务提交。任一侧失败时，所有已准备或已应用的 Mesh、palette、骨架节点都恢复到原始状态。

游戏收到已修改模板后可能 Instantiate 出角色克隆。克隆实例必须验证它继承了模板骨架结果，并为每个克隆建立独立的更新登记和引用生命周期。不得把模板 Transform 指针直接写进克隆 Renderer 的骨骼数组。

角色切回 Original、资源禁用、热切换或场景退出时，协调器停止更新，恢复仍存活且保留当前帧写入结果的原生节点，并清理不再使用的自有骨架。每棵自有骨架归所属资源实例管理。

相同 Animator Transform 被多个 Mesh 使用时，只能由该资源实例的一个骨架协调器更新一次。协调器以骨架根 Transform 身份关联 Renderer 集合，并在资源或角色生命周期结束时清理。对悬垂 native pointer 的判活要求和锁顺序属于实现契约，需沿用 BE 的 native object 生命周期机制。

### 8.1 原生道具局部偏移

声明必需能力 `prop-offsets-v1` 后，MOD 作者可在 `target.prop_offsets` 中为指定资源配置原生道具偏移。资源键使用旧式目标的 `world_resource` / `ui_resource` 值，或显式目标的 `resources[*].id`。`prop-offsets-v1` 可独立于 `skeleton-v1` 使用，偏移随 manifest 一起写入 BEM 二进制包或 ZIP 包。运行时按资源实例解析唯一挂点，在蒙皮前对游戏当前挂接的活动道具局部位姿叠加偏移；游戏仍拥有道具的创建、显隐和换绑生命周期。

```json
{
  "required_capabilities": ["composable-options", "prop-offsets-v1"],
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

在工程 `project.json` 的 `manifest` 中添加这些字段，并把 `prop-offsets-v1` 加入已有的 `required_capabilities`。作者按目标动作实测的挂点与道具填值，World 和 UI 可以独立填写。每个资源最多配置 64 条规则。

| 字段 | 含义 |
| --- | --- |
| `anchor_path` | 从角色资源根起算的完整挂点路径，省略资源根自身名称。运行时要求该路径唯一。 |
| `prop_name` | 可选的道具根 GameObject 名称，按大小写精确匹配，填写时省略 Unity 添加的 `(Clone)` 后缀。同一挂点有多条规则时，每条都要填写不同的道具名。 |
| `translation` | 沿挂点局部轴的三维偏移，单位为 Unity 米，默认 `[0, 0, 0]`。 |
| `rotation` | 绕挂点局部轴的附加旋转，使用 Unity 的 `[x, y, z, w]` 单位四元数，默认 `[0, 0, 0, 1]`。 |

每条规则至少填写 `translation` 或 `rotation`。挂点在资源绑定时解析，道具由游戏动态挂接。蒙皮阶段前，运行时在挂点的直接子对象中查找唯一的活动匹配项，按 `p' = p + translation`、`q' = rotation * q` 叠加当帧修正。省略 `prop_name` 的规则要求该挂点只有一个活动子对象。缺少挂点或候选不唯一时跳过规则，并可由开发诊断记录原因。

道具显隐、换绑和销毁由游戏管理。下一帧动画更新前或资源切换时，运行时检查上次写入的局部位姿，恢复仍在原挂点且保留写入结果的通道。当前字段按资源、挂点和道具选择固定偏移。

### 武器握持的动态补偿

当运行时实际改写原生骨骼时，会自动识别 `wep_R`、`wep_L` 以及左右手下对应的 `wpn_R_slot_*`、`wpn_L_slot_*` 挂点。自动匹配只接受唯一活动的直接武器子对象，名称以 `wpn_` 或 `p_wpn_` 开头，排除槽位节点。已有包无需新增声明或重新打包。仅映射到独立自有骨架时，不能依赖这项补偿。

在下一帧脚本更新前，运行时记录上一帧重定向后的挂点位置，恢复原生骨骼，再把位置差换算到恢复后的挂点局部空间。仅当局部位移长度大于 0.1 毫米且小于 30 厘米时叠加平移。蒙皮前撤回临时写入，保留作者声明的局部校准。命名规则优先，同一武器不会重复补偿。自动补偿不修改旋转，快速动作可能有一帧滞后。

大世界已在多个角色上验证。人物详情页目前未观察到补偿效果。制作时请分别检查大世界和各展示界面，避免用详情页误差反推大世界固定偏移。

## 9 版本和兼容性

- BEM 1.6 的二进制头 `major = 1`、`minor = 6`。有效范围由 0..5 扩为 0..6。
- 使用骨架数据的包必须声明 `skeleton-v1`。使用原生动画映射的包还必须声明 `skeleton-animation-retarget-v1`。
- 1.6 的能力验证按实际使用的功能执行。只有静态新增骨不应被迫声明动画映射能力。
- `format_version` 只是工程文件提示，二进制版本与能力集负责运行时兼容判断。
- 旧运行时遇到 `minor = 6` 或无法满足的必需能力时必须拒绝加载，不得忽略骨架字段后回退为 donor bindpose。
- `root_offset` 与 1.6 可共存。`root_offset` 按其既有定义修改指定 visual root 的局部平移；骨架 TRS 和 `prop_offsets` 分别作用于骨架节点和道具实例局部空间。作者应避免对同一视觉位移重复补偿。
- `mesh_deformations` 与 1.6 可共存。形变 delta 在目标 Mesh 的局部位置通道中应用，仍遵循既有 Stream 0 语义；不得因此改写 bindpose 或 Stream 1/2 数据。
- 1.6 可与旧式角色目标或 1.4 显式资源目标组合。骨架能力本身不隐含多资源目标、静态网格或平台资源扩展。
- 沿用既有 manifest、组件数、payload、Mesh palette 和资源预算。每个骨架最多 65,536 个节点；每个组件的 palette 最多 256 根骨骼；每个资源最多 64 条道具偏移规则。其他既有限额继续按对应格式版本执行。

## 10 验收设计

格式验收与 Animator 实机验收分别报告，不用离线矩阵测试替代游戏动作验证。

| 编号 | 判定 |
| --- | --- |
| AC-1 | 完整骨架可以序列化、读回、校验，路径唯一、父节点在前、无环且无孤儿节点 |
| AC-2 | 源路径缺失、重复、父子关系变化或源静止 TRS 不匹配时拒绝资源替换并保留原资源 |
| AC-3 | 新增节点在模板中恰好创建一次，所有引用它的 Renderer palette 在提交后回读一致 |
| AC-4 | 每个 package bindpose 在单位及非单位 Renderer 变换下满足 `inverse(W_renderer) * W_bone * B ≈ I` |
| AC-5 | 一个角色的多个 Mesh 共用同一 Transform 对象，骨骼协调器每帧至多映射每根节点一次 |
| AC-6 | World/UI、Android 配对资源、Prefab 克隆、热切换、切回 Original 和角色销毁无骨架残留、崩溃或部分提交 |
| AC-7 | 在实际 Animator 动作下，对含平移曲线、无平移曲线、旋转曲线、混合和状态切换的骨骼验证映射输出。写入发生在 Animator 之后、蒙皮读取之前 |
| AC-8 | `follow_source` 新骨在行走、跑步、攻击、过场中按声明的源骨变化；停止动画时回到确定姿态 |
| AC-9 | 非法矩阵布局、非有限 TRS、非均匀或非正缩放、重复路径、错误 palette 和能力缺失均确定性拒绝 |
| AC-10 | 代表性 4 角色同屏场景测量每帧 Transform 读写数、CPU P95、对象数和切场景后的残留对象数 |

验收表定义格式与运行时实现的验证范围，不表示所有资源和动作组合已经覆盖。已完成的实机范围见里程碑状态。测试报告应记录游戏版本、平台、角色、动画状态、原始输入姿态、目标输出姿态和运行时日志。

## 11 实施里程碑

### 里程碑一：格式与离线工具（完成）

完成 1.6 骨架数据、路径、能力声明和 payload 的读写。离线样例确认序列化、读回、路径解析、矩阵顺序、TRS 约束及每 Mesh 蒙皮闭合。本里程碑仅确认格式和工具链。

### 里程碑二：静态骨架运行时接入（完成）

Windows 与 Android 角色包已打通骨架创建、palette、资源提交、克隆实例接管和失败回滚。测试角色正常加载，新增骨被写入资源并可供 Renderer palette 引用。动画行为由里程碑三验收。

### 里程碑三：动画驱动与角色验收（核心链路完成）

Windows 与 Android 的 World、角色 UI 和编队实例已完成测试角色实机验证，包含克隆实例接管、原生骨骼姿态写回和动作播放。Android World、详情 UI 与编队路径均已确认可用。调试诊断默认关闭且可通过 `runtime-diagnostics.enabled` 启用。完整角色覆盖、不同游戏更新版本、复杂动作与道具兼容性、多角色性能指标和自动化验收尚未建立，不属于已验证承诺。

## 12 明确不承诺的能力

1. 新增骨骼自动获得游戏 Animator 的动画曲线或 Avatar 映射。
2. 重挂、改名或替换原生骨骼 Transform 后仍兼容原动画。
3. 在未验证的 Canvas 回调、资源泵或任意 LateUpdate 中写骨仍能赶上本帧蒙皮。
4. 骨骼物理、布料碰撞体自动调整、IK、约束、动作重定向到任意第三方骨架。
5. 包内骨骼动画、多动作混合和游戏 Animator Controller 编辑。
6. 任意非均匀、零或负骨骼缩放，以及含剪切的骨骼局部变换。
7. `root_offset`、骨架静止姿态、道具偏移对同一视觉位移的重复补偿。
