# BEM 2.0 创作与装配

> **开发预览，字段和实现都可能调整。** 本文跟随开发分支。Preview 1 打包后加入了跨角色子树、内存装配曲线、事件材质和动作覆盖等能力。旧工具即使能封装这些字段，旧客户端也可能跳过它们。请将测试用的客户端、工具和文档一起标明。

> **制作前请完整读完本文。** 如果让 AI 协助，也请让它读到最后的发布检查。打包成功只能说明工具读懂了作品。目标路径、平台、物理模板和实际显示效果还要在对应游戏版本里核对。

已有模型可以保留原来的网格、材质、外观和骨架，给它补一份 `prefab_plan`。只想加节点、调整已有部件或控制灯光时，可以制作直接作用于游戏原生资源的独立作品。需要让自定义模型与挂件一起生效时，把两者写进同一份工程。

## 1. 从旧包升级，或新建独立作品

**只想使用旧作品时，直接安装原包即可。** 开发版默认让 BEM 1.0–1.6 也尝试 2.0 的 Prefab 交付。管理器和悬浮窗中的「旧包兼容模式（BEM 1.x）」可以切回旧运行时做对照。两种模式都保留原文件、ID 和外观设置。需要新增物理、层级编辑或其他 2.0 声明时，再用下面的命令另存新包。

下文的 PowerShell 命令从仓库根目录运行。使用独立工具时，把 `python -B $cli` 换成 `.\BetterEndfieldNext.BemConverter.exe`，先用 `--version` 确认输出含 `2.0`。文件名和路径按工程替换。

```powershell
$cli = 'tools/CustomModel/bem_tool.py'
python -B $cli --version
python -B $cli upgrade .\old.bem -o .\model.bem --prefab-plan .\plan.json
python -B $cli inspect .\model.bem --resource world --platform windows-x64
python -B $cli validate .\model.bem --report .\validation.json
```

`upgrade` 接受 1.0–1.6 或 2.0 的单包 `.bem` 和标准 ZIP，输出用新的 `.bem` 或 `.zip` 路径。省略 `--prefab-plan` 会保留已有计划，旧包则得到空计划。`plan.json` 写计划对象本身或 `{"prefab_plan": …}`，指定时**整体替换**原计划。`--plan` 是同一参数的简写。升级不会凭空生成物理、补齐另一平台的资源或改写原包。

从 1.5 升级时，历史字段 `root_offset` 和 `visual_root_offset` 不再生效。升级报告用 `inactive_legacy_fields` 列出未带入新包的字段。需要改身高或离地高度时，请核对 1.6 骨架的目标静止姿态。

从零开始时，新建 `Bell/project.json`。这个例子给世界模型添加一条两节点骨链，挂到资源根下。它没有网格，适合核对装配报告。要看见铃铛运动，还需要将可见网格蒙皮到对应骨骼或附上可见部件。

```json
{
  "manifest": {
    "schema": 2,
    "package_id": "demo.bell",
    "name": "铃铛骨链",
    "author": "Demo",
    "version": "0.1.0",
    "target": { "character_id": "chr_0013_aglina" },
    "prefab_plan": {
      "version": 1,
      "entries": [{
        "id": "bell",
        "target": "world",
        "platforms": ["windows-x64"],
        "nodes": [
          { "id": "base", "parent": "", "name": "DemoBell" },
          { "id": "tip", "parent": "base", "name": "Tip", "position": [0, -0.08, 0] }
        ],
        "cloth": [{
          "id": "swing",
          "roots": ["base"],
          "colliders": true,
          "parameters": { "damping": 0.25 }
        }]
      }]
    }
  }
}
```

```powershell
python -B $cli pack .\Bell -o .\bell.bem
python -B $cli pack-zip .\bell.bem -o .\bell.zip
python -B $cli validate .\bell.zip
python -B $cli unpack .\bell.zip -o .\BellEdit
python -B $cli import-zip .\bell.zip -o .\bell-imported.bem
```

`pack` 也接受 `project.json` 本身。`unpack` 导出可编辑工程，`import-zip` 转成二进制包，建议用空的新目录或新的文件名。`pack` 和 `pack-zip` 可以附加 `--preview cover.png --ui .\ui`，作者页面从 `ui/index.html` 进入。多个独立作品的合集用 `bundle`，与下文的 Unity 预编译资源 `bundle` 分开理解。

## 2. 容器、目标与外观

- 二进制包沿用 `BEM\0PKG\0` 文件头，主版本为 `2`，次版本为 `0`。清单 `schema` 是整数 `2`。单包 ZIP 中的 `manifest.json` 另有字符串 `"format_version": "2.0"`。`version` 是你的作品版本，`prefab_plan.version` 是计划结构版本，当前为 `1`。
- 工程顶层的 `payload_files` 按顺序列出工程内相对路径。计划中任何层级名为 `payload` 的字段都填从 **0** 开始的整数编号，包含自定义扩展中的同名字段。打包、去重和分离封面时工具会重映射编号。ZIP 使用 `payloads/0000.bin` 等成员，封面与页面独立放在 `preview.png` 和 `ui/`。没有二进制数据的作品可省略 `payload_files`。
- `required_capabilities` 继续说明已有几何能力，可选写入 `prefab-assembly-v1`。`game_baseline` 可保留旧值，缺失时按当前资源处理。`prefab_plan.resources` 可登记 `id`、`kind`、`payload`、`platforms` 等资源信息，只有相应运行时功能引用后才会生效。
- 传统角色目标填 `target.character_id`。`world_resource` 和 `ui_resource` 缺省时分别为角色 ID 加 `_postmodel`、`_uimodel`。每个 `entries[]` 的 `target` 选 `world`、`ui` 或实际根名。使用[显式资源表](BEM_V1_4_SPEC.md)时，填资源 `id` 或实际根名，`target.kind` 选 `character`、`weapon`、`npc`、`enemy`、`effect`、`object` 或 `scene`，再用 `target.id` 指定归属。后五种只用于 2.0 明确列出的 Prefab。目标必须确实经过 GameObject 交付入口。单独的动画片段、场景文件和贴图不能通过改类别变成 Prefab。
- `platforms` 是可选字符串数组，取值为 `windows-x64`、`android-arm64`。省略时按目标可用平台处理。只在一端存在的节点或物理组可在该项单独限定平台。两个根的层级和骨骼要分别核对。
- 保留 1.0 固定外观时使用 `appearances` 与 `default_appearance_id`。组合外观继续使用 `option_groups`、`component_rules` 和原有的条件。例如 `{"eq":["outfit","winter"]}` 引用组选项的稳定 ID。仅修改节点或事件时可省略外观。装配时固定外观用 `--appearance <id>`，组合用可重复的 `--option outfit=winter --option hat=on`，不要混用。
- [完整骨架](BEM_V1_6_SPEC.md)仍使用 `target.skeletons`。2.0 的传统角色可只交付 World 或 UI 骨架。每个蒙皮部件的 `bone_paths` 和 `bind_space` 要覆盖同一组已声明的根。没有 UI 骨架时不会把 World 的绑定矩阵套给 UI。原 1.6 传统目标仍按双根校验。

## 3. 节点、操作和布料

同一个资源内先创建 `nodes`，再依次执行 `operations`。`id` 用于引用新节点，`name` 是实际节点名。为节点选稳定且不重名的 ID 和路径。`parent` 允许写相对路径、节点 ID 或空字符串，空字符串指资源根。`position`、`rotation`、`scale` 使用局部坐标，依次为三维向量、`[x,y,z,w]` 四元数、三维向量。默认位置为零、旋转为单位四元数、缩放为一，`active` 默认为 `true`。

| `operations[].op` | 字段及效果 |
| --- | --- |
| `create` | 使用 `name`、`parent` 和可选的变换字段新建空节点 |
| `copy` | 将 `path` 指向的子树复制到 `parent` 下，副本名用 `name`，可指定新 `id`。提供 `source` 时，从已声明的 `native-node` 读取 |
| `reparent` | 将 `path` 移到 `parent` 下，后续操作使用新路径 |
| `set_transform` | 对 `path` 写入指定的 `position`、`rotation` 或 `scale` |
| `set_active`、`hide`、`remove` | `set_active` 用 `active` 控制显示。后两者都停用节点，保留原生引用 |
| `set_property` | 对 `path` 下的 `component` 写入 `field` 和 `value`。内存装配支持下文列出的原生属性，离线工具还可编辑已有序列化标量及点分路径 |
| `set_cloth` | 用 `template` 指定当前角色已有的物理组件宿主名。`enabled` 可以停用或恢复求解，`parameters`、`colliders` 可调整原配置 |
| `set_material` | 复制 `path` 下的单个材质槽并写入 `values`。默认 `component` 为 `SkinnedMeshRenderer`，静态网格改用 `MeshRenderer`，`slot` 从 0 开始。`values` 采用材质覆盖字段 |
| `set_reference` | 将目标树内的 `reference` 写入组件的引用字段。`null` 表示清空。内存装配支持蒙皮的 `m_RootBone` 及渲染器的 `m_ProbeAnchor`，引用类型为 `Transform` |
| `set_light` | 在 `path` 配置灯光，缺少时默认创建。可用 `create:false` 限定已有灯光。支持 `type`（`point`、`spot`）、`enabled`、`intensity`、`range`、四通道 `color`、`spot_angle` |
| `set_particle` | 调整已有粒子系统的 `play_on_awake`、`start_size`、四通道 `start_color`。粒子材质和发射器由本机资源提供 |
| `set_trail` | 调整已有拖尾的 `enabled`、`time`、`start_width`、`end_width` |

组件缺省为 `Transform`。不要用属性操作直接改父子表、脚本、对象归属或内部引用编号。先用小范围修改核对节点路径，例如 `{"op":"set_transform","path":"DemoBell/Tip","position":[0,-0.1,0]}`。

内存装配中的 `set_property` 通过组件原有的方法写入。`GameObject` 可设置子节点的 `m_IsActive`，也可用 `m_Layer` 指定游戏渲染层编号（0 到 31）。`Transform` 可写 `m_LocalPosition.x`、`m_LocalScale.y` 等单轴字段，旋转请用 `set_transform`。渲染器可写 `m_Enabled`、`m_ReceiveShadows`、`m_SortingOrder`，蒙皮渲染器还支持 `m_UpdateWhenOffscreen`。灯光支持 `m_Enabled`、`m_Intensity`、`m_Range`、`m_SpotAngle`。粒子可设置 `playOnAwake`。其他原生字段能否编辑取决于所用装配方式。

### 3.1 骨链物理

使用 Blender 插件 0.3.0 时，在姿态模式选中骨链，打开 **BEM → Bone physics**。用 **Base JSON** 选择当前解包工程，指定作用范围、组 ID 和预设，再点 **Export cloth plan**。插件读取静止姿态，按每个根的完整路径补足缺失节点。已经有整条骨链时可选 **Roots only**，只需选中链根。重新导出同名组会保留已有参数和碰撞体。用第 1 节的 `upgrade` 将导出的完整计划写入副本。

`cloth[].roots` 可以列出多条独立骨链。建议每条链至少两个连续节点，把分叉拆成独立的链，便于离线装配。内存装配保留游戏已有的分叉和交叠。新组里明确没有子骨、重复申领或已经由原生组控制的根会被单独跳过，其他根可继续。修改已有组优先用 `set_cloth`。要接管原生链，可以显式关闭对应的原组后再声明新组。日志中的 `BEM local cloth root skipped` 会说明被跳过的根和原因。根节点可引用计划新增的节点，也可引用包内新增、没有源骨骼且驱动为 `identity` 的骨骼。让可见网格使用这条链的权重，才能在画面中看到形变。

**模板和预设。** `template` 填当前资源中的原生模板宿主名。省略时可选 `preset`，取值包括 `long_hair`、`short_hair`、`tail`、`skirt`、`cloth` 和 `accessory`。预设按名称优先寻找该角色的同类模板，具体参数来自本机游戏。找不到同类模板会尝试其他可用模板。请查阅报告中的 `template_name`。

**物理参数。** `parameters` 可覆盖 `gravity`、`gravityDirection`、`gravityFalloff`、`animationPoseRatio`、`blendWeight`、`rootRotation`、`rotationalInterpolation`、`clothSimulateWeight`、`localInertia`、`worldInertia`、`anchorInertia`、`depthInertia`、`movementInertiaSmoothing` 和 `friction`。数值沿用目标原生字段单位。`gravityDirection` 使用三维向量。

`radius`、`damping`、`stiffness`、`limit`、`restoration` 可用数值或曲线。下面按骨链相对深度从根部到尖端设置阻尼。`value` 是基值，`curve` 中的每个点依次给出相对深度和倍率，相邻点之间线性插值。

```json
{"damping":{"value":0.8,"curve":[[0,0.7],[0.5,0.4],[1,0.25]]}}
```

**碰撞体。** `colliders` 省略或为 `true` 时沿用模板，`false` 或空数组清空。数组中的字符串匹配原生碰撞体的宿主名或唯一相对路径。对象则把本机已有类型复制到指定 `parent`，可写 `template` 指定来源，或用 `shape` 选择 `capsule`、`sphere`。`center` 和 `size` 对应原生三维字段。胶囊还可指定 `direction`、`reverseDirection`、`alignedOnCenter` 和 `radiusSeparation`。示例同时复用一个原生碰撞体并新增一个胶囊。

```json
["Bip001_L_Thigh",{"parent":"Root/Bip001/Bip001_Pelvis","shape":"capsule","size":[0.07,0.06,0.18],"direction":1}]
```

用 `set_cloth` 修改已有组时，`template` 填当前角色中唯一的组件宿主名，不必重新指定 `roots`。新组默认继承原始模板。需要两组使用相同参数时请显式填写，避免依赖另一组的修改。

### 3.2 跨角色借用参数与贴图

在 `prefab_plan.resources` 登记原生来源，再在物理组、`set_cloth` 或 `set_material` 操作中用 `profile` 引用对应 `id`。`source` 填游戏角色 ID。`resource` 支持 `world`、`ui` 或完整资源根名，参数来源默认使用 World。每个来源都可用 `platforms` 限定平台。

```json
[
  {"id":"ribbon","kind":"native-cloth","source":"chr_0013_aglina","name":"MC_ribbon"},
  {"id":"dye","kind":"native-material","source":"chr_0013_aglina","name":"M_actor_aglina_body_01","properties":["_BaseColor","_Smoothness"]}
]
```

上例的名称用于说明写法，制作时请替换为本机实际名称。

- `native-cloth` 借用物理数值、方向和曲线。角色仍用自己的求解器、骨链、碰撞体与构建状态。请在目标组上选合适的本地 `template` 或 `preset`。
- `native-material` 通过唯一材质名查找。也可填来源渲染器的 `path` 和 `slot`。`properties` 可写属性名数组，客户端没有类型查询方法时可显式写 `{"_Smoothness":"float","_BaseColor":"color"}`。
- 默认保留目标材质的 Shader 和贴图。在来源声明里加 `"textures":["_BaseMap"]` 可借用同名贴图，或用 `"textures":{"_Mask":"_DetailMask"}` 将来源 `_DetailMask` 贴到目标 `_Mask`。只有明确指定的纹理会变化。`set_material` 仍会复制一份目标材质，独立修改选中的槽。
- 组内 `parameters` 或 `values` 的显式设置优先。找不到来源时，仍会尝试应用这些设置。离线快照工具只处理可读出的参数。跨角色贴图与节点在游戏请求目标时处理。

### 3.3 从另一名角色复制挂件

下面是一个能直接放进 `manifest.prefab_plan` 的计划。目标用 `"target":{"character_id":"chr_0014_aurora"}`。它只改昼雪的详情页，把祀的一个头部特效复制到目标层级。仓库示例位于 `tools/CustomModel/examples/native-head-fx/project.json`。两个平台的样本快照均有这些路径，显示效果仍需实机核对。

```json
{
  "version": 1,
  "resources": [{
    "id": "head-fx", "kind": "native-node", "source": "chr_0036_jsspsi",
    "resource": "ui", "path": "Mesh_all/lod0/S_actor_jsspsi_vfxpart_07_lod0"
  }],
  "entries": [{
    "id": "detail", "target": "ui",
    "operations": [
      {"op":"copy","source":"head-fx","id":"glow","name":"BE_HeadFX","parent":"Mesh_all/lod0","active":true},
      {"op":"set_property","path":"glow","component":"SkinnedMeshRenderer","field":"m_Enabled","value":true},
      {"op":"set_material","path":"glow","slot":0,"values":{"floats":{"_Intensity":0.4}}}
    ]
  }]
}
```

1. `resources[].source` 是原生角色 ID。`copy.source` 是计划内声明的 ID。来源角色无须在场，也不依赖其他 BEM。`native-node` 省略 `resource` 或填 `auto` 时随目标选 World 或 UI。只复制指定子树，不填写整个角色根。
2. `path` 相对来源根，`parent` 相对目标根。`copy` 的 `path` 可覆盖来源声明的路径。复制后可写局部变换和 `active`，后续操作使用新节点 `id` 或目标树内的完整路径。移动节点后按新路径或已登记的 ID 寻址。
3. 子树内的引用由游戏复制。外部骨骼优先按同路径重绑。不同名时在 `copy.bones` 写 `{"来源骨骼完整路径":"目标骨骼完整路径"}`，也可以放在来源声明里。映射不能自动校正两套不同的绑定姿态。必需的蒙皮骨定位失败时只放弃这次复制。组件私有脚本及独立的技能依赖仍需单独核对。
4. 示例原生渲染器默认关闭，所以同时设置节点可见和 `m_Enabled`。手机 World 可能只有 `lod1`。使用自己的 World 路径另写条目，不要把示例中的 `lod0` 机械替换为 `lod1`。
5. 用 `inspect` 配合 `--resource ui --platform android-arm64` 或 `windows-x64`，核对 `prefab_summary.native_sources` 和 `source_warnings`。该报告能检查声明和平台选择，实际资源、蒙皮和效果以游戏内结果为准。分发时只带声明与自有数据。

## 4. 在运行时联动

在 `entries[]` 下可添加 `events`。它能独立控制已有节点，也可随模型一起使用。路径按实例根下的实际层级填写。下面的 `Lamp` 必须已经存在，并带有 `Light` 组件。

```json
{
  "initial": "idle",
  "variables": {"n": 0},
  "rules": [
    {"on": "enter", "actions": [{"op": "active", "path": "Lamp", "value": true}]},
    {
      "on": "timer", "state": "idle", "after_ms": 200, "every_ms": 500,
      "when": {"all": [{"eq": ["outfit", "winter"]}, {"lt": ["n", 3]}]},
      "actions": [
        {"op": "add", "var": "n", "value": 1},
        {"op": "light", "path": "Lamp", "enabled": true, "intensity": 2, "range": 4, "color": [1, 0.8, 0.5]}
      ]
    },
    {"on": "exit", "actions": [{"op": "active", "path": "Lamp", "value": false}]}
  ]
}
```

- `on` 支持 `enter`、`exit`、`timer`、`state_enter`、`state_exit`，`state` 可限定规则内部状态。监听 Animator 的四种事件见下节。
- `after_ms` 为首次等待时间，`every_ms` 为重复间隔。省略间隔时只执行一次，省略首次等待时先等一个间隔。限定状态的计时器会在进入该状态时重新计时，掉帧时一次更新最多触发一次。
- 条件支持 `all`、`any`、`not`、`eq`、`ne`、`lt`、`le`、`gt`、`ge`。比较左值依次查 `state`、内部变量和选项组 ID，右值用数字、布尔值或字符串。示例依赖 `outfit=winter`，没有该选项组时可移除对应条件。
- `set` 和 `add` 用 `var`、`value` 修改变量，`state` 用 `value` 切换状态。`trs` 按 `path` 写局部变换，`active` 设置可见性，`light` 调整已有灯光。缺节点或组件时跳过对应动作。纯事件包不需要离线装配，也不含可执行脚本。
- `particle` 用 `playing` 控制已有粒子系统，例如 `{"op":"particle","path":"FX/Spark","playing":true}`。填 `false` 停止发射。操作仅作用于目标节点，子节点各自声明。实例退场时，BE 会停止能确认由本层启动的发射器。需要跟随某个动作停止时，用 `animation_exit` 显式关闭。场景里独立生成且未挂在目标下的技能效果需要单独定位。

- `trail` 调整拖尾的 `enabled`、`time`、`start_width` 和 `end_width`。`cloth` 用 `group` 定位新增骨链组，或用 `path` 定位原生求解器节点，再用 `enabled` 启停。
- `material` 修改当前实例渲染器的一个属性。`slot` 从 0 开始，`value` 为浮点数或 RGB、RGBA 颜色。事件使用独立属性块。静态材质覆盖用 `set_material`。动画中断后需要立刻复位的值应在 `animation_exit` 里显式设置。

下面是可放进一条事件规则的 `actions` 数组。目标节点和物理组需先存在。

```json
[
  {"op":"cloth","group":"swing","enabled":true},
  {"op":"trail","path":"FX/Blade","enabled":true,"time":0.3},
  {"op":"material","path":"glow","slot":0,"property":"_Intensity","value":1.2}
]
```

### 4.1 按动画状态触发

在开发者探针选择完整档（`full`），查看导出的 `characters[].animation`。默认读第 0 层。其他层从 `layers[]` 选择，核对 `layer`、`current.state_id`、`normalized_time`、`clips` 和 `in_transition`。过渡时还可能有 `next`。`state_id` 取 Animator 的 `shortNameHash`，按**有符号 32 位整数**填写，负号要保留。下面的 `-12345` 仅作示例，请换成目标动作的实际值。

`events.rules[]` 的 `on` 可取 `animation_enter`（进入动画）、`animation_exit`（退出动画）、`animation_loop`（进入下一轮循环）或 `animation_time`（经过指定相位）。最后一种需要同级字段 `at`，范围为 `0` 到 `1`。首次采样从当前姿态开始，恰好命中的点可以触发，已经经过的点不会补播。

```json
{
  "on": "animation_time",
  "at": 0.4,
  "when": {"all": [{"eq": ["animation_id", -12345]}, {"eq": ["animation_cycle", 0]}]},
  "actions": [{"op": "active", "path": "Lamp", "value": true}]
}
```

`when` 可比较 `animation_id`、`animation_time` 和 `animation_cycle`，依次表示动画状态 ID、当前周期内的相位（0 到 1）、从 0 开始的周期序号。循环动作的 `normalized_time` 可能大于 1，`at` 使用周期内相位。动画联动只改变客户端视觉表现，不影响游戏逻辑，也不能用来确认游戏已经触发某项战斗技能。

### 4.2 从两份姿态采样制作动作差值

用 Blender 插件的 **Export motion samples** 分别导出同一动作修改前后的局部姿态，或按下面的结构写 JSON。两份文件都用 `bones` 按相对 Prefab 根的子节点路径索引，路径使用 `/` 分隔。`metadata` 可选。示例的 `reference.json` 在整个动作内保持静止。

```json
{"bones":{"Root/Hand":[{"t":0,"position":[0,0,0],"rotation":[0,0,0,1],"scale":[1,1,1]}]}}
```

对应的 `edited.json` 只修改位移，在动作中点将手抬高 3 厘米。

```json
{"bones":{"Root/Hand":[
  {"t":0.25,"position":[0,0,0],"rotation":[0,0,0,1],"scale":[1,1,1]},
  {"t":0.5,"position":[0,0.03,0]},
  {"t":0.75,"position":[0,0,0]}
]}}
```

`t` 是动作内的归一化时间，通常按 `(当前帧 - 首帧) / (尾帧 - 首帧)` 计算。变换写父节点空间下的实际局部姿态，使用 Unity 的 Y 轴向上左手坐标。`position` 单位为米，`rotation` 为 `[x,y,z,w]`，`scale` 为三轴缩放。无需提供绑定矩阵或静置姿态。两份采样要使用相同骨架、轴向、长度单位和动作起止点，采样密度可以不同。

```powershell
python -B $cli motion-delta .\reference.json .\edited.json --state-id -12345 --target world -o .\motion-plan.json
python -B $cli upgrade .\old.bem -o .\motion.bem --prefab-plan .\motion-plan.json
python -B $cli validate .\motion.bem
```

`--animator` 可指定相对实例根的 Animator 路径，缺省为空串，表示自动选择。`--layer` 默认为 `0`。命令输出的 `motion_summary` 统计轨道和关键帧，`warnings` 列出缺失骨骼或不可用通道。省略 `-o` 时可以直接查看返回 JSON 中的 `prefab_plan`。

`motion.loop` 可省略。默认读取游戏原生循环标志。完整探针中 `loop: null` 表示本次读不到，客户端此时沿用单次采样。确认需要反复播放时，在 `motion-delta` 加 `--motion-loop`，需要单次播放时用 `--no-motion-loop`，分别写入布尔值 `true`、`false`。这只改变本条事件和姿态轨道的采样方式，不改变原生剪辑的播放设置。

计划中的 `entries[].events.motion` 包含 `animator`、`layer` 和 `tracks`。每条轨道包含 `state_id`、`path`、`keys`。**只有动作轨道时不需要 `rules`**。本例输出三个位移键，首尾为零，中间为 `[0,0.03,0]`。已有计划时，请合并 `entries` 并保持条目 ID 唯一。同一目标、同一 Animator 和层也可直接合并 `motion.tracks`，避免用升级命令覆盖原计划。

- 默认采用 `delta`。每个通道只比较两份采样共同覆盖的区间，在双方关键时间的并集上分别插值。位移和缩放线性插值，四元数归一化后沿短弧插值，`q` 和 `-q` 表示相同姿态。
- 运行时在当前局部位移上加差值，局部旋转右乘差值四元数，缩放逐轴乘倍率。参考缩放为零而修改后非零时无法计算倍率，工具会提示并跳过该缩放通道。
- 单个键表示该通道全段恒定。多个键只在该通道首尾键之间生效。工具省略未改通道，保留变化段边缘的中性键。同一时刻可以只写发生变化的通道。

### 4.3 固定局部姿态与过渡

需要让指定骨骼朝明确的局部姿态靠近时，使用 `mode: "override"`。工具会保留改动通道的局部绝对值，其他通道继续沿用游戏姿态。新增骨骼可以只提供编辑后的采样。完整剪辑、技能时序与根运动不变。

```powershell
python -B $cli motion-delta .\reference.json .\edited.json --state-id -12345 --motion-mode override --weight 0.75 --fade-in 0.05 --fade-out 0.1 -o .\pose-plan.json
```

两种模式都接受下列可选轨道字段。数值均在 0 到 1 之间。

| 字段 | 默认值 | 含义 |
| --- | --- | --- |
| `weight` | 1 | 混合权重。0 不改变姿态，1 应用完整修改 |
| `fade_in` | 0 | 从轨道生效时开始淡入的时长，占整个动作周期的比例 |
| `fade_out` | 0 | 在轨道结束前淡出的时长，占整个动作周期的比例 |

单键通道覆盖整个周期。两段过渡重叠时取较小系数。动作中断、回池或切换作品时，BE 只还原仍由本次轨道写入的值。相同骨骼的旋转、位移和缩放分别处理。

### 4.4 只让指定角色触发共享特效的修改

使用本节能力时请使用配套开发版客户端，旧预览版可能忽略作用范围。先从第 2 节的显式资源表选择真实特效 Prefab。在该条目的 `events.scope` 中限定要修改的实例。仅需战斗事件时，省略模板操作、网格和预编译归档。

下面的事件取自 `tools/CustomModel/examples/scoped-hit-fx/project.json`，可直接放在该工程的 `events` 中。两端 1.7.2 清单都有这条特效路径。它在读取到佩丽卡为施放者时，将对应特效实例的本地缩放设为 1.25。技能是否实际经过该入口、粒子是否继承缩放，仍需进游戏核对。

```json
{
  "scope": { "caster": "chr_0004_pelica" },
  "rules": [{
    "on": "enter",
    "actions": [{ "op": "trs", "path": "p_perlica_skill_01_hit", "scale": [1.25, 1.25, 1.25] }]
  }]
}
```

| `events.scope` 字段 | 填写内容 |
| --- | --- |
| `caster` | 本次战斗特效的施放者实体模板 ID。不要填技能名、显示名、当前主控或队伍位置 |
| `target` | 本次特效的目标实体模板 ID。它与外层条目的资源 `target` 含义不同 |
| `attached_to` | 实际父级中的角色 ID，或准确的模型根名。例如 `chr_0004_pelica` 可匹配两种角色根，`chr_0004_pelica_postmodel` 仅匹配大世界根 |
| `mount` | 与 `attached_to` 一起用，从上述根到特效直接父节点的相对路径。写 `.` 表示直接挂在该根下 |

每个条件都要满足。战斗来源和命中目标取自游戏提供的实例信息，不从特效所在层级猜测。特效可能没有角色父节点，也可能挂在受击方身上。需要匹配跟随关系时单独指定 `attached_to`。归属未确定或不匹配时，对应事件不会启动。特效换绑、回池时撤销仍由本层持有的修改。其他事件与模板继续工作。

**范围只限制这条 `events`。** 该资源上的网格、`operations`、`nodes`、`cloth` 和预编译归档仍可能影响所有使用者。对 `effect` 目标和 `/gameplay/effects/` 路径，工具及管理端会将这些修改、缺少范围的事件标为全局影响。普通角色专属模型可以继续使用已有写法。

使用 `inspect --platform android-arm64 --resource hit` 查看 `prefab_summary.event_scopes`、`shared_effects` 和 `scope_warnings`。`invalid_event_scope` 表示事件范围无效。`scope_only_applies_to_events` 表示同条目中另有作用于整个模板的编辑。实机验证时对照[完整探针](MODEL_SCENE_PROBE.md)的 `event_scopes`，分别检查换人、连续施放、回池和停用。只观察到当前角色的视觉变化，不能证明所有其他使用者都未受影响。

## 5. 交付方式与资源选择

**双端内存装配。** 通常直接分发源包即可。游戏首次请求某个目标时，BE 在停用状态下复制本机模板，依次绑定模型、编辑层级和安装原生物理组，再由游戏创建显示实例。Windows 和 Android 都可以走这条路径。即使没有 Python 或离线快照，也可使用标准装配能力。借用的角色、骨骼、组件和材质必须能在当前游戏里定位。

**可选的离线快照装配。** Windows 预装配工具使用当前角色的已提取快照、`NativeAssetReader` 及其配套依赖、`AglinaBundleWrap` 和仓库中的 Python 依赖表 `tools/CustomModel/prefab_lab/requirements.txt`。快照目录应包含 `Bundles/Windows/main/*.ab`。工具和快照就绪后，可直接装配本文的铃铛骨链。

```powershell
python -B tools/CustomModel/prepare_prefab_cache.py .\bell.bem --source .\sources\chr_0013_aglina --reader .\NativeAssetReader.dll --compact --wrapper .\AglinaBundleWrap.exe
```

每次装配一个作品。纯事件包无需预装配。离线工具从 `--source` 的同级角色目录读取参数来源，或用 `--reference chr_0013_aglina=快照目录` 指定。查 `report.json` 的 `profile_issues`、`skipped` 和各组 `ignored`。跨角色来源、灯光、粒子和拖尾优先由游戏内装配处理。

默认写入 `<模型.bem>.prefab/current.json` 指向的生成目录，`inputs.json` 记录输入，`index.json` 记录资源和本地归档，`report.json` 记录节点和物理结果。某个资源根缺失或无法装配时，查看报告顶层的 `root_issues`，其中的 `resource` 和 `reason` 记录受影响的根和原因。已装配成功的其他根仍可使用。修复快照后在桌面端刷新或重跑装配。输入没变时命中缓存。轻量缓存保留当前和上一代，A → B → A 可直接重新启用前一代。若用户放入其他文件或修改了记录的资源，轮换时保留该目录。

**给 Windows 管理端配置本地工具。** 需要重复调试时，用仓库的 `prepare_prefab_tools.py` 生成独立开发目录。以下命令假设当前 Python 已安装依赖，`sources` 下按角色 ID 分目录。若依赖位于独立目录，追加 `--python-path .\python-libs`，可传多次。

```powershell
$tools = Join-Path $PWD 'artifacts\local-prefab-tools'
python -B tools/CustomModel/prepare_prefab_tools.py -o $tools --reader .\reader\NativeAssetReader.dll --wrapper .\wrapper\AglinaBundleWrap.exe --python (Get-Command python.exe).Source --sources .\sources --smoke .\bell.bem
$env:BE_BEM_PREFAB_TOOLS = $tools
& '.\Better Endfield Next\BetterEndfieldNext.exe'
```

将最后一行换成本机启动程序路径，从同一终端启动管理端。准备命令从明确指定的两套本机构建中分别收集运行文件，记录 `prefab-tools.json`，不联网、不复制解释器、Python 依赖或游戏快照。重复执行同一命令可更新目录。`--smoke` 可选，会在临时目录按默认外观装配两次，正常输出 `built` 和 `hit`。本地实测本文铃铛例生成一个根，结构共 311,304 字节。已有双根角色样本生成两个根、30 个绑定，结构共 695,584 字节。这些数字只描述所测快照。

也可用 `BE_BEM_PREFAB_SOURCES`、`BE_BEM_PREFAB_PYTHON`、`BE_BEM_PREFAB_READER` 和 `BE_BEM_PREFAB_WRAPPER` 分别覆盖快照根、解释器、读取器和封装工具。缺少工具或快照时跳过装配。启用带物理的作品且没有匹配缓存时，管理端会提示原因，其余可用内容仍可启用。开发目录、路径配置和缓存都留在本机。

**Android 本机装配。** 标准模型作品直接分发包含网格、骨架与 `prefab_plan` 的 BEM 或 ZIP。无须给每台手机附加原生模板。游戏第一次请求相应资源时，LSPosed 模块在停用的父物体下复制当前游戏模板，补齐骨骼、绑定网格与材质，按当前角色的原生布料配置创建骨链，再交给游戏实例化。装配结果驻留在本局内存中。更改选择或原模板被游戏释放后，可使用新模板再装配。BE 无须为这条路径单独申请 Root 权限。

World 与 UI 分开装配。World 可以直接在移动端的 LOD1 组上绑定作者网格。只给 World 配置布料时，UI 不会额外创建求解器。优先使用当前角色具有的 `template` 或 `preset`，确保 `roots` 指向实际蒙皮使用的骨链。手机与电脑的模板、粒子、碰撞体种类和材质槽可能不同。请用完整探针核对 `cloth[].configuration` 和 `solver`，再看实际画面。

**Android 预装配对照测试。** 若要单独比较预编译结构和本机装配，可在电脑上准备与目标手机当前资源一致的 Android 快照和 2.0 包。下面以 `Dusk.bem` 为例，`--source` 指向该角色的移动端快照目录。`--embed` 将装配结果写入一个新的本地测试包。

```powershell
python -B tools/CustomModel/prepare_prefab_cache.py .\Dusk.bem --platform android-arm64 --source .\android-sources\chr_0036_jsspsi --reader .\NativeAssetReader.dll --wrapper .\AglinaBundleWrap.exe --embed .\Dusk-mobile.bem
python -B $cli validate .\Dusk-mobile.bem --platform android-arm64
```

工具在 `Dusk.bem.android.prefab` 生成结构缓存，另写 `Dusk-mobile.bem`，原包保留。移动端结构沿用原生渲染器和材质，不烘焙替换网格或贴图。`bundle.bind_model=true` 表示载入结构后继续运行移动端模型绑定。该样本的离线报告包含 World 和 UI 两个根，结构合计约 0.84 MB。**移动端测试副本含特定客户端的原生结构，仅限本地测试，切勿将它或其载荷放入公开作品。**

**跨版本注意事项。** 即使资源名、资源 ID、Unity 版本均未改变，脚本序列化字段也可能改变。重新装配时应刷新底层游戏资源快照。BE 可以在加载前识别本地结构中已知的 `EntityRenderHelper` 数组布局变化，并对有源数据的目标尝试本机装配。该检查不能覆盖任意第三方预编译文件或所有未来布局。

### 5.1 可选的 Unity Editor 导出

独立 Windows 工具包内的 `unity_editor` 可作为本地 Unity Package 导入。用 Package Manager 从磁盘选择其中的 `package.json`，再打开 **Tools → Better Endfield → BEM 2.0 Exporter**。仓库位置为 `tools/CustomModel/unity_editor`。不使用 Unity 的作者可直接跳到下一节。

- **通用计划**。选取挂件或层级，填写目标父挂点。要调整本机已有物体时选择按路径更新。核对 `plan.json` 和 `export-report.json`，未映射的组件、材质及特效依赖仍需单独处理。只导出层级不会自动导出蒙皮和网格。
- **预编译 Prefab**。给 World、UI 分别指定完整 Prefab，使用当前编辑器的构建目标。Windows 选 Windows x64，手机选 Android。Unity 版本、目标平台和游戏原生引用都影响加载结果。插件不会替你更改项目的构建目标。
- **混合工程**。允许同时保存通用计划和平台归档。负优先级先尝试本地装配。检查导出的通用计划是否有足够的内容独立生效。部分操作无法还原完整预制件。
- 填写角色 ID 后可输出 `project.json`，再用官方转换器打包、检查 BEM 或 ZIP。未填角色时可只导出通用计划用于合并。不要将游戏快照或无权分发的素材带进公开包。

### 5.2 预编译与优先级

**预编译资源。** 可在单个 entry 中提供 `bundle`。例如工程的 `payload_files[0]` 是已制作好的 Windows AssetBundle，就可以填入下列对象。`asset_path` 指包内实际的 GameObject 资源路径。

```json
{"payload": 0, "asset_path": "assets/demo/bell.prefab", "platform": "windows-x64", "priority": 0}
```

`priority` 默认 `0`，非负时优先尝试预编译资源，负值时先尝试本地装配结果。每个平台分别制作和声明。预编译资源依赖游戏版本、原生引用与资源布局，更新后要重新验证，必要时重做。

**作用范围。** 默认修改当前目标。确实会影响共享资源时，在 `prefab_plan.scope` 或对应的 `entries[].scope` 显式填写 `"global"`。管理端会在启用前提示全局影响。此声明不替代目标匹配。

**资源选择。** 当前平台的同一目标资源一次只使用一个作品。角色模型、独立武器和独立技能实体等目标互不冲突时，可以同时启用。例如，给当前角色模型添加本文的铃铛，应将铃铛节点和骨链加入该模型的 `prefab_plan.entries`，保留原有条目并确保 ID 唯一。单独启用铃铛作品会替换该目标原先的选择。

## 6. 发布前检查

1. 对实际分发的文件运行 `validate`。用 `inspect --resource ... --platform ...` 核对 `prefab_summary` 与 `selection_plan.prefab_entries`。`global_scope` 标记全局影响，`events` 标记事件，`local_assembly` 表示有本地装配内容。 `requires_game_assembly` 标出依赖本机对象的跨角色子树、贴图等操作。即使值为 `false`，动作、求解及渲染仍需在游戏里验证。
2. 检查每种外观、两个资源根及实际支持的平台。用 `report.json` 的 `plan` 和 `physics` 核对新增项与跳过项，关注物理链是否确实被可见网格使用。
3. 进游戏验证外观、换人、停用后恢复原版和再次启用。`render_verified: false` 或 `runtime_verified: false` 表示工具未替你做游戏内验收。只分发模型包和必要说明，保留工程、快照与本地缓存供自己调试。

**阅读完毕**
