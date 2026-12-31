# 在场角色开发者探针

> **动手前请完整读到文末「阅读完毕」。**
> AI 助手若分段读取，请从上次停下的位置继续，直到看到文末独立一行的结束标记，再采集、判断或建议改包。一次报告跨越多个游戏帧。切换期间的旧网格、空字段和全局纹理读数都有各自的含义，单看一个数值容易误判。

开发者探针用于回答三个问题。游戏这次加载了哪个角色实例？哪些部件已经换成当前选择？贴图、上传任务和缓存发生了什么变化？

本文对应 `dev/bem-2.0` 开发分支的 `schema=1` 报告。请先在所用版本中确认「开发者探针」入口。双端界面和离线采集用例可以验证配置与报告结构，实际画面、快捷键响应以及设备内存表现还需在目标游戏环境核对。

## 1. 导出第一份报告

探针默认关闭。无需安装 BEM 包、启用热切换、关闭校验或创建请求文件。启用后只在手动触发时采集。第一次排查画面问题建议选「渲染详情」。

| 步骤 | Windows | Android |
| --- | --- | --- |
| 选择级别 | 「角色外观 → 设置 → 开发者探针」，可改快捷键 | 「第三方模型 → 设置 → 场景探针 → 采集级别」 |
| 准备 | 重启游戏，进入要排查的场景，保持游戏窗口在前台 | 确认已开启「在游戏中显示悬浮窗」，重启游戏进入目标场景 |
| 触发一次 | 按 `Ctrl+Shift+F9` 或自定义快捷键后松开 | 打开悬浮窗，在「快捷控制」点「导出在场角色」。也可以使用「模型管理」中的同名按钮 |
| 查看文件 | 点击「打开探针目录」 | 等待「已保存场景报告」，在「快捷控制」点「复制报告路径」取得刚导出文件的完整路径 |

Windows 默认目录为 `%LOCALAPPDATA%\BetterEndfieldNext\catalog\custom-model\scene-probes\`。Android 常见目录为 `Android/data/<游戏包名>/files/betterendfieldnext/scene-probes/`。若系统未提供外部文件目录，程序使用游戏私有文件目录下的 `betterendfieldnext/scene-probes/`。部分手机的文件管理器无法直接查看这些目录。

文件名为 `scene-<毫秒时间戳>-<进程号>.json`，编码为 UTF-8。看到 `.tmp` 说明还在写入。等最终 JSON 出现后再采集下一份。Android 的「场景探针已排队」只表示已接收请求。保存成功后才会显示文件名，失败时请检查日志和可用空间。应用内的悬浮窗预览不会触发采集。

## 2. 按问题选级别

两端使用相同的三级采集范围。Android 旧版的「角色列表」「角色与渲染器」「完整骨骼与材质」分别对应下表的 1、2、3 级，升级后保留已有选择。

| 选项 | 顶层 `detail` | 适用问题 | 额外开销 |
| --- | --- | --- | --- |
| 基础信息 | `1` | 哪个角色在场、场景还是详情、是否存在多个实例、是否有绑定记录 | 记录角色和子渲染器数量，适合先看全局 |
| 渲染详情 | `2` | 哪块网格没换、哪张贴图发糊、材质或骨骼是否变化 | 逐个读取渲染器、网格、骨骼和材质贴图 |
| 完整诊断 | `3` | 热切换后有旧部件、连续切换卡顿、怀疑资源没有释放 | 增加绑定姿势矩阵、未激活对象概要、选择状态、任务和内存计数，文件通常更大 |

采集分帧进行。切角色、切场景或切包都可能使部分对象在读取前消失。需要对照时尽量固定配队、外观、视角和画质，保持场景稳定直到文件写完。

## 3. 先判断这份报告能回答什么

1. 确认顶层 `kind` 为 `bem-scene-probe`、`schema` 为 `1`，再看 `detail`。字段缺省可能只表示当前级别没有采集。
2. 比较 `start_revision` 和 `end_revision`。不同表示采集期间模型选择发生了变化，本次记录会提前结束。想确认最终结果时，请等切换完成再采集。
3. 查看 `truncated`、`elapsed_ms` 和 `disappeared`。发现接口不可用、子渲染器列表读取失败或达到约 30 秒、24 MiB 的采集保护值，都可能导致 `truncated=true`。报告只写出已完成的角色记录。`disappeared` 统计读取时失效或身份改变的对象，不能据此推算离场人数。
4. 进入 `characters[]`。按 `resource` 与角色层的 `kind` 找 `world` 或 `ui`。实际场景与开屏通常用 `chr_*_postmodel`，角色详情通常用 `chr_*_uimodel`。同一资源可以出现多次。
5. 对照 `active_in_hierarchy`、`active_self` 和 `instance_id`。顶层 `inactive_or_templates` 包含未激活对象，其中可能有模板或池内实例。完整诊断会列出其概要。需要比较当前显示的部件时，再看子渲染器的 `enabled` 和 `visible`。

探针从蒙皮渲染器的父级和已有绑定记录识别角色根。未按上述方式命名的对象、从未绑定过的纯静态根、独立武器或大招资源可能不会单独列出。角色下能读取网格的静态部件仍可出现在详情中。`characters` 为空时，先看场景、级别和完整性，再判断是否缺失。

### 定位 BEM 2.0 动作和私有模型

完整诊断增加两项实例信息。

- `characters[].private_prefab` 为 `true` 时，当前根登记为独立的装配或预编译模型。即使 `published_bindings` 是零，归档中的网格也可能已生效。
- `characters[].animation` 在活动实例上读取 Animator。`state_id`、`normalized_time`、`loop` 保留第 0 层结果。`loop_known=false` 和 `loop=null` 表示无法从原生接口或类型可确认的字段取到循环信息。找不到唯一 Animator 时整个 `animation` 可以是 `null`。
- `animation.animator_id`、`controller`、`has_bound_playables` 和 `layer_count` 可用来对照播放器。`layers[]` 列出每层的 `name`、`weight`、`in_transition`、`current` 以及过渡时的 `next`。每个可读取状态都有 `state_id`、`full_path_hash`、`normalized_time`、`length`、`loop` 和 `clips`。剪辑条目提供名称、实例编号及权重。`clips=[]` 是空列表，`null` 表示读不到。实例编号只用于当次核对，同一动作的名称也可能重复。

选角色做出动作，在动作中间抓取完整诊断，用该实例的 `animation.state_id` 设置 BEM 2.0 的动作差量或 `animation_id` 事件条件。重复抓取核对状态和时间，避免把过渡前的状态当成目标动作。该标识只描述 Animator 状态，不代表某次攻击命中、技能结算或特定动画文件。

### 查看实例限定事件

完整档顶层 `event_scopes` 只记录当前启用的、带 `events.scope` 的计划。按 `resource` 找对应资源。重读配置并重新编译计划时，计数会重置。

- `identity_updates` 统计战斗特效实例开始或归属改变的次数。`last_caster` 和 `last_target` 为最近一次读到的实体模板 ID，未确认时为 `null`。`last_identity_ms_ago` 是距离这次记录的毫秒数。纯挂点规则无需战斗上下文，计数可以是零。
- `activations` 统计符合条件并进入事件程序的次数。`last_entry` 和 `last_activation_ms_ago` 记录最近启动的条目和距今时间。一次特效可能命中多个条目，最近一次归属更新也可能没有命中。计数不能证明某个粒子或材质已经画出来。
- 战斗规则一直没有数据时，在日志里找 `BEM battle events`。`start` 与 `clear` 反映开始与清理入口是否可用，`caster`、`target` 和 `templateId` 反映来源、目标和模板信息能否读取。`pooled`、`recycled`、`valid` 用于辅助判断回池。某一项为零时先核对入口，再核对资源名和角色模板。其他特效管线或极短的特效可能没有记录。

### 观察 BEM 2.0 原生物理

选择完整诊断，角色跑动时触发导出，然后急停或转向。找到顶层 `cloth` 中与 `characters[].instance_id` 相同的记录。装配生成的 `BE_Cloth_` 组件按 `group` 区分，第三方预制资源采用其他节点名时可能无法列出。

- `solver.running` 表示游戏当前是否运行这组求解。结合 `skip_writing`、`lod_culled`、`distance_culled` 和 `camera_culled` 查看是否跳过写回或受剔除影响。`solver` 为空或某个字段缺失表示未读到该项。
- `enabled` 是原生组件的开关。完整档的 `configuration` 来自游戏实例。`roots` 是实际链根名称，`parameters` 包含数值和可读曲线，`colliders` 列出碰撞体名称、形状、中心和尺寸等。自动日志用 `root_count`、`collider_count` 表示数量。读到配置后还要核对求解器有没有运行。
- 能匹配骨链时，探针会额外观测约 1.5 秒。它以链根的父节点为参照，按约 50 毫秒的间隔读取链末端位置。`tip_from_first_mm` 是相对首次采样的最大位移，`tip_step_mm` 是相邻采样的最大位移，`samples` 小于 2 时不填位移值。数值按 1 个本地单位等于 1 米换算，父节点缩放会影响与实际世界尺寸的对应。
- 默认每组取第一条能定位的链。为物理组写 `"observe_all":true` 后分别记录该组可定位的链，便于对照左右铃铛。优先写相对根的完整路径。新增节点可用计划内的 ID。修改原生组时，用 `set_cloth` 的 `template` 定位宿主。

位置变化可以说明骨链相对挂点发生运动。还需结合求解状态、蒙皮权重及实际画面判断衣服或饰品的表现。该功能只做读取，不会推动求解器或关闭剔除。

### 判读一次热切换

在同一游戏进程、同一场景分别采集 A、B、切回 A 和停用后的报告。比较资源名和路径，再核对编号。引擎可能重建实例，所以切换后 `instance_id` 改变是可能的。跨进程不要按实例编号匹配。

| 看到的字段组合 | 可以得出的结论 | 下一步 |
| --- | --- | --- |
| `configured=false` | 当前启用配置没有匹配这个资源根 | 核对选择、平台声明，以及当前看的究竟是 UI 还是 World |
| `configured=true`、`published_here=false` | 配置匹配，但此根尚无直接发布记录。克隆体也可能继承模板的网格 | 查看 `clone`、`mesh_id` 和 `known_generated_mesh`，对照同一进程内的其他实例 |
| `published_here=true` | 此根有提交记录，包括已恢复原版的记录 | `published_bindings` 统计绑定条目，可能含阴影代理。还要核对当前选择和实际网格 |
| `building=true` 或 `selection_current=false` | 此根有构建任务，或记录中的选择与当前配置不一致 | 待任务完成再采集，持续不一致时查同一资源的日志 |
| `selection_current=true`、`partial=true` | 当前选择已有提交记录，但只覆盖部分结果或保留了之前的绑定 | 按渲染器路径逐项比较，查日志的组件编号和失败原因 |
| `selection_current=null` | 缺少可比较的当前配置或该根的发布记录 | 停用后可正常出现，结合原始对照和恢复日志判断 |

`clone` 反映根名称是否带 `(Clone)`，只提供线索。`building=false` 也只说明采样时没有发现直接以该根为目标的构建任务，其他根或原生重载流程仍可能在运行。

## 4. 定位网格、骨骼与贴图

按层次展开 JSON。顶层 `detail` 是采集级别，渲染器下的 `detail` 是该部件的详情对象。

| 位置 | 看哪些字段 | 如何比较 |
| --- | --- | --- |
| `characters[].renderers[]` | `renderer_id`、`mesh_id`、`static`、`enabled`、`visible`、`known_generated_mesh` | 用路径区分同名部件。网格编号相同可能表示资源共享。已知生成网格只说明匹配到运行时记录，不能单独证明属于当前选择 |
| `renderers[].detail` | `resource_root`、`path`、`mesh_name`、`vertex_count`、`index_count`、`submesh_indices`、`strides`、`attributes` | 先比较路径与网格，再比顶点和索引。详情反映当前绑定，替换后的 `index_count` 不能直接抄作包里的 `original_index_count` |
| `detail.bones[]` 和 `detail.bindposes[]` | 骨骼名、路径、矩阵顺序 | 先按骨骼表顺序对照路径。完整诊断才记录蒙皮网格的绑定姿势。静态网格无需骨骼表 |
| `detail.materials[]` | `slot`、`name`、`shader` | 同名材质可能位于不同槽，优先比槽位和 Shader |
| `materials[].textures[]` | `property_id`、`instance_id`、`name`、`width`、`height`、`graphics_format` | `property` 可为 `null`。用同一进程中的属性 ID 定位，再核对实际尺寸和格式。这里的 `instance_id` 是纹理对象编号 |

`renderer_count` 包含全部子渲染器，详情只列出能读取网格的对象。某个 `detail.complete=false` 表示这条详情未能完整读取，可能涉及缺失对象、字段读取失败或单条采集上限。它与顶层 `truncated` 分别判断。`null` 表示本次没有有效读数，不能当作零。

### 近看仍发糊时

1. 确定观察的是实际可见部件，避免对着角色详情排查场景模型。`lod_lock_applied` 反映模型细节偏置状态。Android World 通常从 LOD1 开始。几何 LOD 与纹理 mip 分开判断。
2. 对照同一贴图的尺寸、格式、`filter`、`aniso` 和 `mip_bias`。颜色或法线错误时，另查包内颜色空间和法线编码。
3. 对支持读取的 Texture2D，再看 `streaming`、`ignore_mipmap_limit`、`requested_mip`、`desired_mip`、`loaded_mip`。后三项分别是请求、引擎期望和已载入层级。有效的 mip 编号从 0 开始，数值越大，分辨率越低。负值或 `null` 不能证明实际显示的是哪一级。
4. 在相同近景静置后复测。单张贴图忽略全局限制、全尺寸数据上传完成、最高层级实际驻留是三个不同的观察点。仅凭其中一项无法判断画面质量。

## 5. 对照卡顿与资源回收

选择「完整诊断」，固定场景、相机距离和画质。先采原版，再记录切换中、切换结束和静置后。对比「分片上传」时，只改变这一项，按相同顺序重复。需要对比「释放旧模型资源」时另开一轮并重启游戏。

下表的字段均在顶层 `runtime` 中。字节数除以 1,048,576 可换算为 MiB。

| 要查什么 | 字段 | 注意范围 |
| --- | --- | --- |
| 构建是否结束 | `jobs`、`pending_uploads`、`targets`、`published`、`plans`、`mesh_cache_entries` | 任务、等待上传的任务、登记根、提交记录和缓存分别计数。提交记录可包含旧代，不能当成当前在场人数 |
| 分帧与同步交付 | `fast_loading`、`sliced_upload_frames`、`peak_sliced_frame_bytes`、`peak_sync_transaction_bytes` | 分帧峰值和单次同步交付峰值分开读。单张纹理不能拆分提交，允许单独超出帧预算 |
| 上传与渲染同步 | `texture_upload_bytes`、`mesh_upload_bytes`、`peak_texture_bytes`、`render_sync_threshold_bytes`、`render_syncs`、`render_sync_unconfirmed` | 提交量包含可能回退的尝试。模型选择或上传策略变化时，这些上传和同步计数重置。同步成功不能证明显存已回收 |
| CPU 暂存 | `geometry_decode_bytes`、`texture_decode_bytes`、`texture_decode_reserved_bytes`、`texture_decode_peak_bytes`、`cpu_geometry_bytes` | 已解码、预留和用于几何查询的缓存分别计算。贴图解码峰值覆盖当前加载器生命周期 |
| 引擎纹理 | `unity_current_texture_bytes`、`unity_nonstreaming_texture_bytes`、`unity_desired_texture_bytes`、`unity_target_texture_bytes` | Unity 的全局读数包含游戏原生场景资源。接口不可用时可为空 |
| 资源生命周期 | `retired_records`、`restore_pins`、`morph_sources`、`observed_textures` | 旧记录可用于识别克隆来源，原网格可能仍要用于恢复。对象数不能直接换算成驻留字节 |
| 主动回收 | `sweep_requested`、`sweep_active`、`sweeps_completed` | 分别表示等待申请、跟踪中的引擎清理和已完成次数。实验回收关闭时仍有正常的缓存淘汰 |

如果只有峰值升高，请继续对比每次回到同一画面并静置后的值。若重复多次仍持续增长，保留操作顺序、报告和平台内存工具的时间线。探针是分帧采样，可能错过帧内峰值。它也无法单独给出某个包独占的显存或证明内存泄漏。

## 6. 没有文件或报告不完整

| 现象 | 排查顺序 |
| --- | --- |
| 找不到入口或按键无反应 | 确认当前版本有此功能、级别已保存且游戏已重启。Windows 检查窗口焦点和快捷键冲突。Android 可直接试游戏内按钮 |
| 「场景探针未就绪或正在导出」 | 等游戏进入稳定画面，确认上一份 JSON 已经写完，再触发一次 |
| 只有临时文件 | 保持游戏运行。检查可用存储和目录，搜索 `Model scene probe saved in scene-probes.`、`Model scene probe write failed.` 或 `Model scene probe unavailable.` |
| Android 没找到外部目录 | 在悬浮窗「快捷控制」复制报告路径，核对游戏包名、实际目录及文件管理器的访问权限 |
| 记录缺角色、字段或矩阵 | 检查级别、资源命名、`truncated`、`disappeared` 和单条 `complete`。大场景可先降到「基础信息」确认实例，再在较简单的同类场景复测 |

探针导出当前现场的结构化信息，不包含网格和纹理二进制载荷、账号字段或模型包本地路径。资源名、骨骼路径和材质名仍可能包含作品信息。制作原版资料时，使用已确认的原版资源和专用目录采集工具。现场报告可能包含替换后的网格和材质。包字段请查[格式规范](BEM_FORMAT_SPEC.md)。

## 分享前核对

- [ ] 写明平台、应用和游戏版本、包版本、采集级别与复现步骤。
- [ ] 标出同一进程内的对照文件、目标 `resource` 和异常部件路径。
- [ ] 检查采集完整性。只分享排查需要的 JSON 和已检查过的相关日志片段。
- [ ] 完成排查后按需关闭探针，重启游戏使设置生效。

**阅读完毕**
