# Better Endfield Next Runtime Interfaces

本文说明 Windows 进程内 Host 和内置模块的接口。管理器、RPC 后端与 Android 的关系见[运行时架构](../architecture/RUNTIME.md)。ABI 定义见 [ModuleApi.h](../../native/shared/include/BetterEndfieldNext/ModuleApi.h)。Host 按元数据定位方法和字段。部分原生结构布局、枚举和字段回退常量仍需随游戏版本核对。

## Host 与模块

模块导出 `BetterEndfieldNext_GetModuleApiV2`。清单 `modules/*.module.ini` 包含模块 ID、DLL、ABI、契约组及 `requires` 程序集列表。

- 启动阶段仅处理清单中显式声明 `startup=true` 并启用的模块。Host 校验清单和模块 ABI 后，同步调用可选导出 `BetterEndfieldNext_ModuleStartupV1(const wchar_t* settings_file)`，记录返回的静态字符串并释放这次加载的 DLL。该入口只能做同步的本地配置工作，不调用 IL2CPP，不安装钩子，不保留后台任务。它与常规功能的开关独立，以便在用户关闭功能后的下次启动恢复偏好。
- 常规阶段在 90 秒窗口内等待程序集，按清单顺序检查必需依赖以及 `requires_any` 中的候选，再调用 `initialize` 和对应配置回调。ABI 或契约拒绝不会反复加载。启动时 `enabled=false` 的模块保持休眠，只有明确声明 `late_start=true` 的寻访模块允许本次进程内补启动。其他休眠模块启用后在下次游戏启动生效。
- Host 在初次加载模块前取得配置快照。正常运行时仅向配置有变化的模块投递。临时读失败、线程附着失败或 `BE_Result_NotReady` 会以 0.5 至 5 秒退避重试。打开失败不会把旧配置当成空节。单节超出 1 Mi 个 UTF-16 码元或格式错误时保留上次有效值，其他有效节独立交付。已初始化但首份配置无效的开屏模型、语音和媒体屏可以等待修正。
- 日志或目录缓存不可写只影响对应能力。Hook 的重型诊断默认关闭，必要时在 `[Host]` 设置 `hook_diagnostics=true`。

### 日志级别和诊断

用户操作、清空与导出步骤见[日志与排障](../user/DIAGNOSTICS.md)。以下示例保留默认信息级别，单独让配音模块输出 Debug、相机模块输出 Trace。

```ini
[Logging]
level=info
module.voice=debug
module.camera=trace
```

有效值为 `off`、`error`、`warn`、`info`、`debug` 和 `trace`。Windows 读取配置文件中的独立节，Android 在一份偏好快照中发布同样的键值。只改日志设置不会重启其他模块。原有音乐和语音详细日志会迁移为相应模块的 Debug，持续冲刺的 `verbose` 会迁移为 Trace。

`BE_HostApiV2` 提供 `log_enabled` 和带级别的 `log`。模块先检查级别，再构造正文。应用程序和游戏进程各有独立文件，格式包含时间、级别、来源和线程号。常规记录批量写入，首次错误立即刷新。单个文件达到 4 MiB 时轮转，保留三份备份，启动时清理超过七天的历史文件。重复或过量的记录会合并或省略。导出时再次遮盖令牌、账号和用户名等信息，分享前仍需检查内容。

日志级别只控制输出。读取额外数据的专项诊断仍需单独启用，例如宿主 `hook_diagnostics`、战斗模块 `diagnostics`、动作模块 `stack_sampling` 和模型专项标记 `runtime-diagnostics.enabled`。要查看持续冲刺调用栈，还需将动作日志级别设为 Trace。

Host 是唯一的 HookBroker 所有者，负责 MinHook 初始化、目标冲突检查、启用、禁用和移除。运行中只停用模块行为，不卸载 DLL；模块卸载在游戏进程结束后完成。

## 动态 IL2CPP 解析

Host 使用 `GameAssembly.dll` 的 IL2CPP 导出解析：

- 域和程序集：`il2cpp_domain_get`、`il2cpp_domain_get_assemblies`、`il2cpp_assembly_get_image`、`il2cpp_image_get_name`
- 类与方法：`il2cpp_class_from_name`、`il2cpp_class_get_methods`、`il2cpp_method_get_name`、`il2cpp_method_get_param_count`、`il2cpp_method_get_param`、`il2cpp_method_get_return_type`。Unity 2021 IL2CPP 的 `MethodInfo` ABI 以 `methodPointer` 开头；Host 只接受该入口位于当前 `GameAssembly.dll` 可执行 PE 节的结果，不扫描其他字段，也不尝试客户端地址。
- 嵌套类：当描述符使用 `Outer.Inner` 时，Host 通过 `il2cpp_class_get_nested_types` 和 `il2cpp_class_get_name` 逐级解析嵌套类型；缺少这两个导出只影响使用嵌套类型的模块。
- 字段：`il2cpp_class_get_field_from_name`、`il2cpp_field_get_offset`、`il2cpp_field_get_type`
- 线程与字符串：`il2cpp_thread_attach`、`il2cpp_thread_detach`、`il2cpp_string_length`、`il2cpp_string_chars`

每个模块提供程序集、命名空间、类型、方法或字段描述符。Host 工作线程在使用元数据前附加到 IL2CPP 域，退出时解除附加。

## 开屏模块

### 原版角色选择

原版开屏使用 Unity 的 `character_gender` 本地偏好，取值为 1 男、2 女、0 未选择。管理器用 -1 表示自定义角色，关闭替换保留上次选择。游戏可能在登录时更新缓存，所以每次启动都在 Unity 读取偏好前应用选择。登录场景的原演员可能早于模型模块创建，不能依赖模型克隆回调修改该值。

- Windows 开屏模型模块声明 `startup=true`。Host 启动时先同步调用模块的 `BetterEndfieldNext_ModuleStartupV1`，再等待 IL2CPP 和各模块依赖。这个入口只处理本地偏好，可在自定义模型和 Logo 均关闭时工作。登录后的写回留到下次启动处理。
- 使用 XInput 时，从外部启动器进入也会执行该入口。模块按实际游戏程序旁的 `Endfield_Data/app.info` 区分发行方和产品名，恢复记录单独存放在当前用户的 `Software\BetterEndfieldNext\TitleScreen` 下。关闭替换或切回自定义后，下次启动仅恢复仍由模块写入的值。管理器、快捷方式和 Steam 集成另在游戏启动前复用同一处理，退出时可以提前恢复。
- Android 在当前作用域内的目标应用进入 `Application.attach` 时处理。根据当前包名访问 `<包名>.v2.playerprefs`，恢复记录按应用隔离。关闭替换或切回自定义角色后，在下一次启动时检查并恢复未被登录改写的缓存。

原版模式不启用自定义模型加载，保留最近一次自定义角色、动作及参数。Logo 和色带主题仍独立控制。

### 自定义模型与主题

`BetterEndfieldNext.Model.dll` 在同一登录场景生命周期中提供模型替换、Logo 与登录色带主题。各能力组独立解析、独立安装 Hook；任一视觉契约缺失只停用对应功能。

模型替换动态验证并使用以下契约：

- `Entry.Beyond.dll / Beyond.Login / LoginSceneRoot.OnBindToManager`
- `Entry.Beyond.dll / Beyond.Login / LoginSceneAnimCtrl`
- `Common.Beyond.dll / Beyond.Resource / StringPathHashBinary.InitMain` 与 `InitInit`（`HashStringPathProcessor.InitMainPathHash/InitInitPathHash` 的实际实现；PC 版编译器已把 `InitMainPathHash` 包装内联进 `GameInitState._ReloadResourceIndexes`，包装上的 Hook 不会触发）
- `Common.Beyond.dll / Beyond.Resource / I18NAssetLoader.Load`
- Unity `Object`、`GameObject`、`Transform`、`Renderer`、`Animator` 和 `AnimationClip`
- Unity `PlayableGraph`、`AnimationClipPlayable`、`AnimationMixerPlayable` 和 `AnimationPlayableOutput`
- `mscorlib / System.Array`，用于遍历原演员 Renderer 与 Animator

模块监听登录演员的克隆实例，并只接受原 Prefab 名称以 `SK_actor_` 开头的对象。如果 Host 安装时演员已经创建，则按 250 ms 周期使用 `GameObject.Find` 精确查找男女演员名称；不执行全局对象枚举。`LoginSceneAnimCtrl._target` 可能指向相机或登录场景根节点，因此不得作为演员回退来源。Initial 与 Main 路径哈希均就绪后，模块使用配置中的当前 VFS 路径哈希加载完整角色 Prefab 和四段 Humanoid `AnimationClip`，在原演员同级实例化替换体并同步本地变换、原始缩放与 Layer。

原演员根对象和 Animator 始终保持活动，只关闭 Renderer，并强制 Animator 使用 `AlwaysAnimate`。替换体与原演员的 `Bip001_Pelvis` 在创建后执行一次 XYZ 对齐，此后每帧精确跟随 XZ，并对 Y 使用 0.45 秒低通响应。初始 `sitLoop` 使用 `sitToWalk` Clip 在 `forward_lean_sample` 处以零速度定格；`sitToWalk` 从同一时刻继续，并在 `turn_duration` 内把 `start_yaw` 平滑插值到零。每个阶段动态创建 PlayableGraph，将 AnimationPlayableOutput 绑定替换体 Animator，使用非缩放时间并在 Play 后立即 `Evaluate(0)`。原生循环保持同一图连续播放；启用 `use_crossfade` 时，最终阶段使用双 AnimationClipPlayable 与 AnimationMixerPlayable 在配置区间交叉淡化。

首次 A1 请求发生而 Main 资源尚未就绪时，模块最多暂停该登录控制器 Tick 5 秒；替换体准备完成后调用原始 `_ResetToA1` 统一时间原点。只有 Prefab、四段有效动作、Animator、首个 PlayableGraph、原 Renderer 隐藏和初次锚点准备全部完成后才进入替换状态；任一步失败都会保留或恢复原演员。

模型及动作路径来自当前 `manifests/model/action-manifest.json` 和 UI 写入的配置，不编译角色资源哈希白名单，也不依赖可执行文件身份。

Logo 主题使用以下强类型契约：

- `Entry.Beyond.dll / Beyond.Login / LoginDecorateUI.Tick` 与 `OnRelease`
- `LoginDecorateUI._imgLogo` 与 `_targetGlow`
- `Entry.Beyond.dll / Beyond.Login / LoginEnterGamePanel.OnValueChanged`
- Unity `GameObject.Find("GameLogoRaw")`
- Unity UI `Graphic.get_color/set_color` 与 `GetComponentsInChildren`
- 可选：`Image.set_sprite`、`RawImage.set_texture`、`Sprite.Create` 与 `Texture2D`/`RenderTexture`/`Graphics.Blit` 读回接口（与登录色带共用，见下）

模块在原 `Tick` 返回后覆盖 `_imgLogo`、`_targetGlow` 两个精确子树以及登录主界面独立 `GameLogoRaw` 的 `Graphic.color` RGB，并保留动画当前 Alpha。`GameLogoRaw` 是世界层级快照中确认的 `UIRawImage + UIMaterialAnimation` 对象，不属于 `LoginDecorateUI` 的两个字段子树；运行时按 500 ms 重试精确名称查找，不枚举全局 UI。`GameLogoRaw` 使用的 `login_logo01`（及 `login_logo_en/jp/kr/tc`）纹理把黄色错位边层和 "ARKNIGHTS ENDFIELD" 字样直接烘焙在纹素里，乘色无法得到任意主题色；因此 Logo 路径对 `Image` 的 Sprite 和 `RawImage` 的 Texture 同样使用下文的"去色副本"，再写入 `Graphic.color`。

登录界面的长条色带位于 `EnterGamePanel/MiddlePanel` 的 UGUI 子树。`LoginEnterGamePanel.OnValueChanged` 返回后，模块按面板实例缓存该子树的 `Graphic`（跳过 Text/NonDrawing 与 `GameLogoRaw`），并以精确层级、`login_deco_line*`/`login_deco_glitch*`/`login_cross_deco` Sprite/RawTexture 以及原始黄色 RGB 共同识别主题目标；Sprite 副本检测为带色的非目标 `Image` 也会被提升为目标。这会覆盖入场特效、最终静态 `LineLeft`、两侧 `LineDecoLeft`/`LineDecoRight` 小区块和四角标记。

这些素材的黄色同样烘焙在纹素中，所以主题处理分两层：先为每个目标的当前 Sprite/纹理生成一份"去色副本"——用 `Graphics.Blit` 把（可能压缩、不可读的）源纹理复制到临时 `RenderTexture`，`Texture2D.ReadPixels` 读回 Sprite 矩形，把饱和纹素的 RGB 归一为峰值通道（Alpha 不变），`Sprite.Create` 按原 pivot/ppu/border 生成新 Sprite 并 `Image.set_sprite`（`RawImage` 则整张纹理替换 `texture`，UV 不变）；带色可见纹素少于 15% 的素材保留原件。副本按原始 Sprite/纹理缓存，游戏切换 Sprite 时按新原件重新生成。随后复制当前 `Material`，在副本的 `_Color`、`_TintColor`、`_BaseColor` 或 `_GlowColor` 属性上写入主题色，只赋给当前 `Graphic`；RectTransform、Shader 和层级保持不变，不创建白色 UI 四边形，也不修改共享材质或原始资源。`Graphic.color`、`CanvasRenderer` 颜色和祖先 `CanvasGroup.color`（HG 扩展）的 RGB 归一为白色并保留游戏当前 Alpha。模块在 `LoginDecorateUI.Tick`、`UIMaterialAnimation.LateTick` 返回后以及 `CanvasUpdateRegistry.PerformUpdate` 之前重新确认 Sprite、材质与颜色。重复的 `OnValueChanged` 不会重新枚举同一面板；热停用或界面释放时恢复原 Sprite/纹理、原材质与原 RGB，并销毁运行时的材质副本、Sprite 副本和纹理副本。

## 语音模块

语音模块动态验证并挂接：

- `Gameplay.Beyond.dll / Beyond.Gameplay.Audio / VoicePlayer.PlayVoice`
- `Gameplay.Beyond.dll / Beyond.Gameplay.Audio / VoicePlayer._PlayVoice(ref VoiceContext)`
- `Gameplay.Beyond.dll / Beyond.Gameplay.Audio / VoiceSpeakChannelProcessor._PlayVoice`
- `Gameplay.Beyond.dll / Beyond.Gameplay.Audio / VoicePlayer._PlayEvent`
- `Gameplay.Beyond.dll / Beyond.Gameplay.Audio / VoiceManager._SpeakNarrative`
- `Gameplay.Beyond.dll / Beyond.Gameplay.Audio / VoiceUtils.TryGetVoiceDuration`
- `Gameplay.Beyond.dll / Beyond.Gameplay.Audio / VoiceI18n.GetCurrentLanguage`
- `AK.Wwise.Unity.API.dll / AkSoundEnginePINVOKE.CSharp_SetMedia`
- `AK.Wwise.Unity.API.dll / AkSoundEnginePINVOKE.CSharp_UnsetMedia`

可选契约还包括 `VoiceUtils._GetVoDurationFromVoData`（时长叶子）、`Beyond.Cfg.VoiceData` 的
`get_speakerChannel`/`get_path`/`get_wavDuration*` getter（只调用、不挂接）、
`Beyond.Gameplay.Core.DialogManager._PlayLipSyncTrack`、
`Beyond.Gameplay.View.LipSync.LipSyncUtils.TryLoadTrack` 及对话动作的角色标识 getter。
剧情请求在 `VoicePlayer.PlayVoice` 调用作用域内保存已识别的角色和目标语言，外部语音提交按
“请求作用域、外部源路径、Wwise Event”顺序匹配规则。剧情文件路径不包含角色名时，可由
`vo_narrating_<角色>_*` Event 或上游 `speakerChannel` 继续完成路由；作用域支持嵌套并在原调用
返回后恢复。

时长修正只在 `_GetVoDurationFromVoData(voId, ref VoiceData)` 返回后改写返回值：两个
`TryGetVoiceDuration` 重载以及 IL2CPP 为 xLua 委托生成的 `Invoke` 快路径副本（其中内联了
`TryGetVoiceDuration(String)` 的整段函数体，因此挂在该入口上的 Hook 永远收不到 Lua 调用）
都会 out-of-line 调用这个叶子。模块按 `VoiceData.speakerChannel`（其次按 `path` 中的对白 ID
token）选规则，目标语言与当前语言不同时优先读取该行的目标语言 `wavDuration*` 列，列为空再查
Catalog 时长表；`narrating/` 路径受剧情语音开关约束。两个 `TryGetVoiceDuration` 入口仅保留日志。

口型链路是 `DialogManager._PlayLipSyncTrack` / `DialogTimelineManager.PlayLipSync` →
`DialogUtils.EntityPlayLipSyncByVoiceId` → `LipSyncUtils.TryLoadTrack(lineId)` →
`GetLipSyncTrackPath` → `VoiceI18n.GetCurrentLanguage`，同步且无缓存。`TryLoadTrack` 是唯一入口，
路由来源按优先级为：剧情 WEM 成功重定向后按对白 ID 挂起的目标语言（只有收到完全相同的对白 ID
才消费，配置代数变化会使其失效）、`_PlayLipSyncTrack` 的角色作用域、以及 `lineId` 自身（它就是
voiceId，按角色 token 选规则；Timeline 对白不经过 `_PlayLipSyncTrack`，依赖这一项）。目标 Track
不可用时重试游戏原语言。口型通过线程局部语言覆盖生效，不修改 Wwise 全局语言；带语言参数的
`GetLipSyncTrackPath(AudioLang, …)` 重载在当前客户端没有调用方（被内联），不再挂接。
Wwise Media 使用本机生成的 `BEVCAT01` Catalog。模块在首次命中时注册已合并的路由。缺失或损坏的单个 Catalog 不阻止其他角色使用可用路由。角色专属条目和时长优先于通配项，不能消解的同源冲突仍会被拒绝。注册中断时只回滚本次新增的路由，未确认释放的资源仍驻留，重试时只补缺失的 ID。额外的语音请求日志由配音模块的 Debug 和 Trace 级别控制。

## 外部 Catalog

`scripts/BuildVoiceCatalog.py` 从当前 VFS 的 PCK 和仓库资源清单生成角色级 Catalog。格式为：

- `VoiceCatalogHeaderV1`：格式版本、目标语言、条目数和数据区位置。
- `VoiceCatalogEntryV1`：源 Media ID、目标 Media ID、驻留数据偏移和长度。

Catalog 不包含 `GameAssembly.dll` 身份条件。B 服只要提供可解析的 PCK/BNK/HIRC 和 `AudioDialog`，即可重新生成自己的 Catalog。

## 战斗数据模块

`BetterEndfieldNext.CombatStats.dll` 默认关闭。伤害归属、快照和存储见[战斗数据契约](../combat_stats/COMBAT_RUNTIME_CONTRACTS.md)。该模块动态解析以下接口。

- `Gameplay.Beyond.dll / Beyond.Gameplay.Core.BattleManager.BattleRecorder.RecordDamage`
- `UI.Gameplay.Beyond.dll / Beyond.UI.DamageTextCtrl._OnHpChanged`
- `UI.Gameplay.Beyond.dll / Beyond.UI.DamageTextCtrlV2._OnHpChanged`
- `Gameplay.Beyond.dll / Beyond.Gameplay.Core.BattleManager.Tick`

`RecordDamage(ref AbilitySystem.Modifier)` 是普通地图和关卡战斗均经过的结算后路径。模块从未装箱的
`Modifier` 中读取 `value`、`realDelta`、攻击者、技能、伤害类型、装饰掩码和暴击标志。IL2CPP
元数据中的值类型字段偏移包含 16 字节装箱头，读取 `ref Modifier` 时必须扣除该头；类对象字段不扣除。
事件按会话 ID 进入有界队列。F11（可配置）手动切换录制。自动录制区分副本变化、确认退出和暂时无法读取，手动停止后不会在同一副本内立刻自动重启。结束时将该局及未处理的尾部事件一起移交保存线程。写完并关闭同目录临时文件后才发布到 `%LocalAppData%\BetterEndfieldNext\combat-sessions\combat-*.json`。写入失败会有限重试并记日志。

`BetterEndfieldNext.CombatOverlay.exe` 是随 CombatStats 模块分发的独立 Win32/GDI+ 伴随进程。
模块不在 Unity/IL2CPP 渲染线程中创建窗口，而是把最多 16 个角色的累计值和六种技能分类写入
`Local\\BetterEndfieldNext.CombatStats.<game-pid>` 共享内存；悬浮窗以 sequence 奇偶校验读取一致快照。
它显示嵌入 EXE 的本地角色头像、每 10 倍切换一级中文单位的数值和按普攻、战技、终结技、连携技、被动、其他堆叠的横向柱状图，并提供对应颜色图例。
F12（可配置）只切换共享状态，不注入输入处理；悬浮窗相对游戏客户区定位，Ctrl+鼠标左键拖动后的
偏移保存在 `%LocalAppData%\\BetterEndfieldNext\\combat-overlay.ini`。游戏退出或模块卸载时伴随进程自动退出。
头像来自 CEP 终末地规划器角色图鉴的构建时快照，来源记录在
`native/modules/combat_stats/assets/SOURCE.md`；正式运行时不访问该站点。

原始会话使用 schema 15，包含 `battle`、`dictionary`、`squad`、`actions`、`effects`、`summary` 和诊断。角色与状态的 64 位实例 ID 以十进制字符串保存。手动记录的 `dungeonId` 可为空，仍可在本地分析。没有确认身份的实体在战报中保留原始实体标识，角色归属标为未知。

`completeness` 按局记录入队数 `queued`、队列丢失 `dropped`、伤害明细截断 `omittedDamage`、动作和状态省略 `omittedActions`、`omittedStatuses` 以及归因截断 `truncatedAttribution`。队列丢失会影响统计总量，伤害明细截断时汇总仍包含多出的命中。历史与网页保留汇总值，时间轴只展示存在的明细。原始记录和 BEC 快照各有独立版本。

伤害事件的 `category` 优先于当前字典。旧 schema 15 缺少该字段时，按 `damage_category.h` 的变身攻击等特例、`decorateMask` 位和技能 ID 约定还原。剩余不明项再查字典，最终归入其他。旧开发格式不会改写为新版本参与分析。

隐藏伤害数字只在开关开启时跳过最终 UI 控制器的 `_OnHpChanged`，同时兼容旧版与 V2
`DamageTextCtrl`；不触碰 `DamagePackData`、`Modifier.Apply`、BattleRecorder、生命值或韧性处理。
特定客户端缺少可选契约时，模块只禁用对应的能力。

## 音乐模块

音乐模块动态验证并挂接：

- `Gameplay.Beyond.dll / Beyond.Gameplay.Audio / AudioMusicSystem.PostMusicEvent`
- `AudioMusicSystem._StartMusicWithEvent`、`_StopMusicByPlayingId`
- `AudioMusicSystem.PauseMusic`、`ResumeMusic`、`StopMusic`
- `AudioMusicSystem.OnTimelinePause`、`OnTimelineResume`
- `UnityEngine.CoreModule.dll / UnityEngine / UnitySynchronizationContext.Exec`
- `AK.Wwise.Unity.API.dll / AkAudioInputManager.PostAudioInputEvent`
- `AkAudioInputManager.InternalAudioFormatDelegate`、`InternalAudioSamplesDelegate`
- `AkSoundEngine.LoadBankMemoryCopy`、`RegisterGameObj`、`ExecuteActionOnPlayingID`

`UnitySynchronizationContext.Exec` 负责 Unity 主线程命令。共享内存连接、心跳、声道转换和重采样由工作线程执行。Wwise 实时回调只读预分配的本地 SPSC 缓冲。缺少音频输入接口时，仍可独立提供游戏 BGM 暂停与恢复。更换连接目标时重建会话，延迟、播放范围和其他模块的设置变更不会重连。预缓冲按输出采样率和环形缓冲的实际可用容量计算，采样率未就绪时等待重试。

OmniPcmShared 在加载后先通过 `OmniPcm_GetAbiVersion` 和
`OmniPcm_GetAbiInfo` 验证 ABI 主版本 `2`、共享协议 `2` 与交错
`float32`。实例使用 `OmniPcm_OpenInstanceUtf8`，流状态只读取带大小标记的
`OmniPcm_GetSnapshotV2`；该检查失败时不会连接共享内存，也不会暂停原生
Playing ID。

模块内嵌 188 字节、四 HIRC 对象的 Audio Input Bank，不发布独立 `.bnk`。正式版继续使用已经在当前客户端验证的 `PostAudioInputEvent(..., null, null)` 路径，并只为自己的 Playing ID 截获 Internal 回调；其他 Playing ID 无条件转发给游戏原实现。构造纯 C++ IL2CPP 托管 Delegate 不属于当前 ABI。

原游戏登录、主界面和游戏内 Playing ID 通过字段元数据动态取得。自定义 Event 路由到同一 Music Bus，因此模块只对选中范围的原生 Playing ID 执行 Pause/Resume，不静音总线。后端、流、预缓冲、格式回调和首个采样回调全部健康后才暂停原音乐；故障时按配置恢复。Audio Input 初始化失败按 2 秒退避重试；可闻游标在本地环形缓冲之外再扣除 100 ms 输出余量。

Audio Input Event 是进程期持久 Source。OmniMix 暂停、停止、流切换或故障时，模块通过
原子 PCM 门控让回调补零且不消费缓冲，不对持久 Event 执行 Pause/Resume；真正的 Source
故障使用最近一次 Wwise 样本回调时间判定。实例声明 `QueueManagement`、`Seek` 能力，`stream_id`、格式
generation 或 Seek generation 变化都会先清空旧流再绑定新流。策略只在状态边沿记录
`[music.policy]`，可区分正常接管、场景离开、传输失效和后端会话丢失。

图形后端不属于音乐模块接口。2026-08-17 的联调中曾偶发一次呈现线程崩溃，但后续测试
无法稳定复现，也没有证据表明它由音乐模块、OmniMix 或特定图形后端触发。因此音乐模块
不检测或修改渲染 API；UI 的自定义启动参数仅作为通用游戏启动能力保留。

## 加载适配器

`BetterEndfieldNext.Injector.exe` 启动目标程序，并通过普通映像 Bootstrap 在启动阶段加载 Host；Host 根据自身 DLL 路径找到软件根目录。注入器支持在 `--` 后接收并转发游戏参数。

`payloads/xinput1_4.dll` 是XInput 自启动方式部署到游戏目录的加载代理。它用 PE forwarder 转发 Windows XInput 1.4 API，仅从 `%LocalAppData%\BetterEndfieldNext\BetterEndfieldNext.ini` 的 `[Loader] install_root` 定位 Host，不包含旧代理配置回退。

### XInput 代理时序

`xinput1_4.dll` 的 `DllMain` 只禁用线程通知并创建 Worker，不在 Loader Lock 中加载 Host 或模块。Worker 使用以下时序：

1. 写入代理加载标记和状态文件，便于诊断 Windows 是否选择了本地 XInput DLL。
2. 读取 `[Loader] load_host` 和 `install_root`，验证软件目录中的 Host 存在。
3. 等待 `GameAssembly.dll` 出现，并取得 `il2cpp_domain_get`、`il2cpp_thread_attach` 和 `il2cpp_thread_detach`。
4. 等待 Domain 就绪，在 Worker 线程附加 IL2CPP 后加载 `runtime\BetterEndfieldNext.Host.dll`，随后解除附加。

## 界面增强与移动端 UI 模块

`BetterEndfieldNext.UiModule.dll` 分别检查输入布局、UID 隐藏和 HUD 遮罩的能力。触控转换只在需要时启动，失焦释放当前接触。仅恢复由模块隐藏且没有收到游戏后续关闭请求的对象。配置立即保存，已经加载的模块按节热更新。启动时整个模块被禁用时，首次启用需重新进入游戏。移动端接口详见 [界面与输入](../modules/INTERFACE.md)。

模块通过 Hook 拦截以下三层运行时契约：

1. **输入状态**：`Beyond.DeviceInfo.get_inputType` (Touch=1)、`usingTouch`、`usingKeyboard`、`usingController`、`ChangeInputType`。
2. **平台判定**：`Beyond.DeviceInfo.get_isMobile`、`get_isAndroid`、`get_isPC`、`get_isPCorConsole`、`get_platform`、`UnityEngine.Application.get_isMobilePlatform`、`get_platform`。
3. **云游戏判定**：`UnityEngine.Application.get_isCloudGame`、`Beyond.CloudGameUtility.IsCloudGame`、`Beyond.CloudGame.get_enabled`、`get_isMobilePlatform`。

### UID 水印隐藏

模块不使用依赖分辨率、渲染后端和固定屏幕坐标的替换 Shader。它通过 `UnityEngine.GameObject.Find` 和 `GameObject.SetActive` 定位当前资源清单中的 `UIDPanelPanel`、`WaterMarkGridPanel`、`WaterMarkCell`、`BottomNodeWatermarkUI` 根对象；运行时新激活的同名对象由 `SetActive` Hook 捕获。模块只记录并恢复由自己关闭的对象，避免关闭功能时误启用游戏原本隐藏的其他界面。

### 全部 HUD 隐藏

开启 `hide_hud_enabled` 后，通过 `hide_hud_hotkey` 指定的热键（默认主键盘数字 0）隐藏或恢复游戏内全部 UI。当前实现复用 `UIManager.OnToggleUiAction` 中纯显示侧的原生接口：通过 `Beyond.Gameplay.View.CameraUtils.get_cameraManager()` 获取相机管理器，再以独立键 `BetterEndfieldNext.HideHUD` 调用 `CameraManager.AddUICamCullingMaskConfig(string, int) -> bool`，遮罩值为 `UIConst.LAYERS.Nothing` 对应的 `0`；恢复时调用 `CameraManager.RemoveUICamCullingMaskConfig(string) -> bool`，只移除模块自己的配置。两个返回值表示配置集合是否发生增删，重复添加或移除不存在的键会返回 `false`，不代表最终遮罩状态失败。

模块不广播 `ON_TOGGLE_UI_ACTION`、`CLEAR_SCREEN_ON/OFF`，也不覆盖 `CameraControllerBase.hideHUD`，因此不会进入 `UIManager._ToggleUIInputBinding` 的输入组冻结分支。相机管理器暂不可用时才回退扫描 `MainHudRoot` 的 Canvas/Graphic，并每两秒重试原生遮罩，以覆盖地图切换或相机管理器重建。Windows 当前客户端已实测确认：数字 0 可隐藏及恢复全部 UI，隐藏期间角色移动和原生鼠标视角保持可用。所有 Unity/IL2CPP 调用均在游戏主线程执行。

## 相机增强模块

`BetterEndfieldNext.Camera.dll` 独立负责自由视角和镜头近距离反虚化，读取 `[betterendfieldnext.camera]`。模块以 `Beyond.Gameplay.View.CameraMono._ProcessDitherByPitch` 作为游戏主线程上的相机更新泵；所有 Unity 对象读取和写入均发生在该线程，不从 Host 配置轮询线程调用 Unity API。

### 自由视角

开启 `free_camera_enabled` 后，通过 `toggle_hotkey` 指定的热键（默认主键盘数字 9）在游戏内进入或退出自由视角；通过 `pause_enabled` 和 `pause_hotkey`（默认主键盘数字 8）独立控制世界时间冻结。两个热键均由独立输入轮询捕获，但 Unity 对象操作仍排队到游戏主线程。模块通过 `UnityEngine.Camera.get_main` 获取当前主相机，保存其位置和 FOV，随后在每帧原相机逻辑执行后只覆盖位置。冻结请求和退出请求通过 `Time.get_unscaledDeltaTime` 的主线程心跳处理，避免游戏时间缩放为 0 后相机逻辑停止导致无法退出。退出自由视角时会恢复本模块捕获的时间缩放。方向键前后左右移动、PageUp/PageDown 升降；镜头旋转继续使用游戏原生鼠标控制。主相机实例变化时自动退出。

`pause_enabled` 默认关闭，可按需在自由视角期间启用独立的 `pause_hotkey` 冻结或恢复角色与世界；移动速度和 FOV 有范围校验，并支持配置热更新。

### 角色近距离反虚化

模块拦截 `Beyond.Gameplay.View.CameraMono._ProcessDitherByPitch`，保留原始相机处理后按开关调用同类的 `ForceClearDither`。这条路径直接复用游戏自身的清理逻辑，不修改材质、Shader 或渲染管线。

## 失败规则

动态方法、字段、Hook 目标或 Catalog 校验失败时，模块进入 `contract-mismatch` 或 `failed` 状态并记录原因。Host 不尝试其他地址、过期配置、过期资源映射或未知代理链。
