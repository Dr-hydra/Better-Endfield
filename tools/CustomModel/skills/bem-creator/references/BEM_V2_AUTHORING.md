# BEM 2.0 创作与装配

> **制作前请完整读完本文。** 如果让 AI 协助，也请让它读到最后的发布检查。打包成功只能说明工具读懂了作品。目标路径、平台、物理模板以及叠加结果还要在对应游戏版本里核对。

已有模型可以保留原来的网格、材质、外观和骨架，给它补一份 `prefab_plan`。只想加节点、调整已有部件或控制灯光时，也可以单独发布一个附加包。

## 1. 从旧包升级，或新建附加包

下文的 PowerShell 命令从仓库根目录运行。使用独立工具时，把 `python -B $cli` 换成 `.\BetterEndfieldNext.BemConverter.exe`，先用 `--version` 确认输出含 `2.0`。文件名和路径按工程替换。

```powershell
$cli = 'tools/CustomModel/bem_tool.py'
python -B $cli --version
python -B $cli upgrade .\old.bem -o .\model.bem --prefab-plan .\plan.json
python -B $cli inspect .\model.bem --resource world --platform windows-x64
python -B $cli validate .\model.bem --report .\validation.json
```

`upgrade` 接受 1.0–1.6 或 2.0 的单包 `.bem` 和标准 ZIP，输出用新的 `.bem` 或 `.zip` 路径。省略 `--prefab-plan` 会保留已有计划，旧包则得到空计划。`plan.json` 写计划对象本身或 `{"prefab_plan": …}`，指定时**整体替换**原计划。`--plan` 是同一参数的简写。升级不会凭空生成物理、补齐另一平台的资源或改写原包。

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
- 工程顶层的 `payload_files` 按顺序列出工程内相对路径。计划中任何层级名为 `payload` 的字段都填从 **0** 开始的整数编号，包含自定义扩展中的同名字段。打包、去重和分离封面时工具会重映射编号。ZIP 使用 `payloads/0000.bin` 等成员，封面与页面独立放在 `preview.png` 和 `ui/`。没有二进制数据的附加包可省略 `payload_files`。
- `required_capabilities` 继续说明已有几何能力，可选写入 `prefab-assembly-v1`。`game_baseline` 可保留旧值，缺失时按当前资源处理。`prefab_plan.resources` 可登记 `id`、`kind`、`payload`、`platforms` 等资源信息，只有相应运行时功能引用后才会生效。
- 传统角色目标填 `target.character_id`。`world_resource` 和 `ui_resource` 缺省时分别为角色 ID 加 `_postmodel`、`_uimodel`。每个 `entries[]` 的 `target` 选 `world`、`ui` 或实际根名。使用[显式资源表](BEM_V1_4_SPEC.md)时，填资源 `id` 或实际根名，`target.kind` 选 `character`、`weapon`、`npc`、`enemy`、`effect`、`object` 或 `scene`，再用 `target.id` 指定归属。后五种只用于 2.0 明确列出的 Prefab。目标必须确实经过 GameObject 交付入口。单独的动画片段、场景文件和贴图不能通过改类别变成 Prefab。
- `platforms` 是可选字符串数组，取值为 `windows-x64`、`android-arm64`。省略时按目标可用平台处理。只在一端存在的节点或物理组可在该项单独限定平台。两个根的层级和骨骼要分别核对。
- 保留 1.0 固定外观时使用 `appearances` 与 `default_appearance_id`。组合外观继续使用 `option_groups`、`component_rules` 和原有的条件。例如 `{"eq":["outfit","winter"]}` 引用组选项的稳定 ID。纯附加包不必制造空外观。装配时固定外观用 `--appearance <id>`，组合用可重复的 `--option outfit=winter --option hat=on`，不要混用。
- [完整骨架](BEM_V1_6_SPEC.md)仍使用 `target.skeletons`。2.0 的传统角色可只交付 World 或 UI 骨架。每个蒙皮部件的 `bone_paths` 和 `bind_space` 要覆盖同一组已声明的根。没有 UI 骨架时不会把 World 的绑定矩阵套给 UI。原 1.6 传统目标仍按双根校验。

## 3. 节点、操作和布料

同一个资源内先创建 `nodes`，再依次执行 `operations`。`id` 用于引用新节点，`name` 是实际节点名。为节点选稳定且不重名的 ID 和路径。`parent` 允许写相对路径、节点 ID 或空字符串，空字符串指资源根。`position`、`rotation`、`scale` 使用局部坐标，依次为三维向量、`[x,y,z,w]` 四元数、三维向量。默认位置为零、旋转为单位四元数、缩放为一，`active` 默认为 `true`。

| `operations[].op` | 字段及效果 |
| --- | --- |
| `create` | 使用 `name`、`parent` 和可选的变换字段新建空节点 |
| `copy` | 将 `path` 指向的子树复制到 `parent` 下，副本名用 `name`，可指定新 `id` |
| `reparent` | 将 `path` 移到 `parent` 下，后续操作使用新路径 |
| `set_transform` | 对 `path` 写入指定的 `position`、`rotation` 或 `scale` |
| `set_active`、`hide`、`remove` | `set_active` 用 `active` 控制显示。后两者都停用节点，保留原生引用 |
| `set_property` | 对 `path` 下的 `component` 写入 `field` 和 `value`，支持现有标量字段及点分路径 |
| `set_cloth` | 用 `template` 指定当前角色已有的物理组件宿主名。`enabled` 可以停用或恢复求解，`parameters`、`colliders` 可调整原配置 |
| `set_material` | 复制 `path` 下的单个材质槽并写入 `values`。默认 `component` 为 `SkinnedMeshRenderer`，静态网格改用 `MeshRenderer`，`slot` 从 0 开始。`values` 采用材质覆盖字段 |
| `set_reference` | 将同一资源内的 `reference` 节点及可选 `reference_component` 写入指定组件的引用字段。`null` 表示清空 |

组件缺省为 `Transform`。不要用属性操作直接改父子表、脚本、对象归属或内部引用编号。先用小范围修改核对节点路径，例如 `{"op":"set_transform","path":"DemoBell/Tip","position":[0,-0.1,0]}`。

`cloth[].roots` 可以列出多条独立的骨链。每条链至少要有两个连续节点。链中不能有分叉，也不能同时交给两个求解器。根节点可以引用计划新增的节点，也可以引用包内新增、没有源骨骼且驱动为 `identity` 的骨骼。装配只建立骨骼和求解器。如果网格没有给这条骨链分配权重，骨头会动，衣服仍可能不动。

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

**跨角色借用参数。** 在 `prefab_plan.resources` 登记原生来源，再在物理组或 `set_material` 操作中用 `profile` 引用对应 `id`。没有提供 `resource` 时，物理模板取自来源角色的 World。材质只复制 `properties` 指定的浮点和颜色参数，保留目标材质的 Shader 与纹理。作者在本组明确填写的值优先。

```json
[
  {"id":"ribbon","kind":"native-cloth","source":"chr_0013_aglina","name":"MC_ribbon"},
  {"id":"dye","kind":"native-material","source":"chr_0013_aglina","name":"M_actor_aglina_body_01","properties":["_BaseColor","_Smoothness"]}
]
```

装配器从 `--source` 的同级角色快照目录中读取来源，也可用 `--reference chr_0013_aglina=本地快照目录` 指定。来源角色无需在场，不依赖另一个 BEM。原生名称与参数随客户端版本变化。查 `report.json` 的 `profile_issues`、`skipped` 和各组 `ignored` 确认本次未应用的内容。当前仅在装配时借用参数，不跨角色复制整个渲染器或运行时对象。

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

### 4.1 按动画状态触发

在开发者探针选择完整档（`full`），查看导出的 `characters[].animation`。能读到动画状态时，这里有 `state_id`、`normalized_time`、`loop` 和 `layer`，当前探针采样第 0 层。`null` 表示此次没有读到状态。`state_id` 取 Animator 的 `shortNameHash`，按**有符号 32 位整数**填写，负号要保留。下面的 `-12345` 仅作示例，请换成目标动作的实际值。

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

计划中的 `entries[].events.motion` 包含 `animator`、`layer` 和 `tracks`。每条轨道包含 `state_id`、`path`、`keys`。**只有动作轨道时不需要 `rules`**。本例输出三个位移键，首尾为零，中间为 `[0,0.03,0]`。已有计划时，请合并 `entries` 并保持条目 ID 唯一。同一目标、同一 Animator 和层也可直接合并 `motion.tracks`，避免用升级命令覆盖原计划。

- 每个通道只比较两份采样共同覆盖的区间，在双方关键时间的并集上分别插值。位移和缩放线性插值，四元数归一化后沿短弧插值，`q` 和 `-q` 表示相同姿态。
- 运行时在当前局部位移上加差值，局部旋转右乘差值四元数，缩放逐轴乘倍率。参考缩放为零而修改后非零时无法计算倍率，工具会提示并跳过该缩放通道。
- 单个键表示该通道全段恒定。多个键只在该通道首尾键之间生效。工具省略未改通道，保留变化段边缘的中性键。同一时刻可以只写发生变化的通道。

## 5. 交付方式与叠加

**本地装配。** Windows 预装配工具使用当前角色的已提取快照、`NativeAssetReader` 及其配套依赖、`AglinaBundleWrap` 和仓库中的 Python 依赖表 `tools/CustomModel/prefab_lab/requirements.txt`。快照目录应包含 `Bundles/Windows/main/*.ab`。工具和快照就绪后，可直接装配本文的铃铛骨链。

```powershell
python -B tools/CustomModel/prepare_prefab_cache.py .\bell.bem --source .\sources\chr_0013_aglina --reader .\NativeAssetReader.dll --compact --wrapper .\AglinaBundleWrap.exe
```

要测试多个包，把第一个参数换成同角色的主包，按列表顺序追加 `--overlay .\bell.bem --overlay .\other.bem`。纯事件包不需要传给装配工具。默认写入 `<模型.bem>.prefab/current.json` 指向的生成目录，`inputs.json` 记录输入，`index.json` 记录资源和参与装配的附加包顺序，`report.json` 记录节点和物理结果。某个资源根缺失或无法装配时，查看报告顶层的 `root_issues`，其中的 `resource` 和 `reason` 记录受影响的根和原因。已装配成功的其他根仍可使用。修复快照后在桌面端刷新或重跑装配。输入没变时命中缓存。轻量缓存保留当前和上一代，A → B → A 可直接重新启用前一代。若用户放入其他文件或修改了记录的资源，轮换时保留该目录。

**给 Windows 管理端配置本地工具。** 需要重复调试时，用仓库的 `prepare_prefab_tools.py` 生成独立开发目录。以下命令假设当前 Python 已安装依赖，`sources` 下按角色 ID 分目录。若依赖位于独立目录，追加 `--python-path .\python-libs`，可传多次。

```powershell
$tools = Join-Path $PWD 'artifacts\local-prefab-tools'
python -B tools/CustomModel/prepare_prefab_tools.py -o $tools --reader .\reader\NativeAssetReader.dll --wrapper .\wrapper\AglinaBundleWrap.exe --python (Get-Command python.exe).Source --sources .\sources --smoke .\bell.bem
$env:BE_BEM_PREFAB_TOOLS = $tools
& '.\Better Endfield Next\BetterEndfieldNext.exe'
```

将最后一行换成本机启动程序路径，从同一终端启动管理端。准备命令从明确指定的两套本机构建中分别收集运行文件，记录 `prefab-tools.json`，不联网、不复制解释器、Python 依赖或游戏快照。重复执行同一命令可更新目录。`--smoke` 可选，会在临时目录按默认外观装配两次，正常输出 `built` 和 `hit`。本地实测本文铃铛例生成一个根，结构共 311,304 字节。已有双根角色样本生成两个根、30 个绑定，结构共 695,584 字节。这些数字只描述所测快照。

也可用 `BE_BEM_PREFAB_SOURCES`、`BE_BEM_PREFAB_PYTHON`、`BE_BEM_PREFAB_READER` 和 `BE_BEM_PREFAB_WRAPPER` 分别覆盖快照根、解释器、读取器和封装工具。缺少工具或快照时跳过装配。启用带物理的作品且没有匹配缓存时，管理端会提示原因，其余可用内容仍可启用。开发目录、路径配置和缓存都留在本机。

**Android 本地结构测试。** 在电脑上准备同一游戏版本的 Android 角色快照和带结构修改的 2.0 包。下面以 `Dusk.bem` 为例，`--source` 指向该角色的移动端快照目录。`--embed` 接受单作品，不能同时传 `--overlay`。

```powershell
python -B tools/CustomModel/prepare_prefab_cache.py .\Dusk.bem --platform android-arm64 --source .\android-sources\chr_0036_jsspsi --reader .\NativeAssetReader.dll --wrapper .\AglinaBundleWrap.exe --embed .\Dusk-mobile.bem
python -B $cli validate .\Dusk-mobile.bem --platform android-arm64
```

工具在 `Dusk.bem.android.prefab` 生成结构缓存，另写 `Dusk-mobile.bem`，原包保留。移动端结构沿用原生渲染器和材质，不烘焙替换网格或贴图。`bundle.bind_model=true` 表示载入结构后继续运行移动端模型绑定。该样本的离线报告包含 World 和 UI 两个根，结构共 838,064 字节。手机端尚未自动完成整套装配，实际渲染、物理与回收仍需在目标设备上验证。**移动端测试副本含特定客户端的原生结构，仅限本地测试，切勿将它或其载荷放入公开作品。**

**预编译资源。** 可在单个 entry 中提供 `bundle`。例如工程的 `payload_files[0]` 是已制作好的 Windows AssetBundle，就可以填入下列对象。`asset_path` 指包内实际的 GameObject 资源路径。

```json
{"payload": 0, "asset_path": "assets/demo/bell.prefab", "platform": "windows-x64", "priority": 0}
```

`priority` 默认 `0`，非负时优先尝试预编译资源，负值时先尝试本地装配结果。每个平台分别制作和声明。预编译资源依赖游戏版本、原生引用与资源布局，更新后要重新验证，必要时重做。

**范围与顺序。** 默认修改当前目标。确实会影响共享资源时，在 `prefab_plan.scope` 或对应的 `entries[].scope` 显式填写 `"global"`。管理端会在启用前提示全局影响。此声明不替代目标匹配。

自动叠加默认开启，适用于同角色的 2.0 主模型和无几何、无预编译包的附加作品。主模型优先，其余附加包按模型库显示顺序参与。没有主模型时，优先用第一个需要装配的附加包作为基础，再考虑纯事件包。关闭自动叠加会暂停其余附加包，保留启用记录和选项。两个完整模型、1.x 包和带 `bundle` 的作品仍按资源冲突规则处理。

## 6. 发布前检查

1. 对实际分发的文件运行 `validate`。用 `inspect --resource ... --platform ...` 核对 `prefab_summary` 与 `selection_plan.prefab_entries`。`global_scope` 标记全局影响，`events` 标记事件，`local_assembly` 表示有本地装配内容。
2. 检查每种外观、两个资源根及实际支持的平台。用 `report.json` 的 `plan` 和 `physics` 核对新增项与跳过项，关注物理链是否确实被可见网格使用。
3. 进游戏验证外观、换人、卸下、重新启用和叠加顺序。`render_verified: false` 或 `runtime_verified: false` 表示工具未替你做游戏内验收。只分发模型包和必要说明，保留工程、快照与本地缓存供自己调试。

**阅读完毕**
