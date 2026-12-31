# 冲刺持续模块 1.14.3

1.14.3 修正祀的收尾水花抑制：剪辑结尾踩墨兽时溅起的水墨水花（actor 10–12）由原生 StartSpDash 在冲刺会话建立之前投递，原来按会话认归属，总也对不上，水花照常生成，在持续冲刺途中出现。现在按动作所属的 Perform 认（Perform 名是祀的、实体是操控角色），做法和梨诺清理模式认 Perform 的办法相同；不新增钩子和契约，也不受 `jsspsi_quality` 控制。

1.14.2 提供默认关闭的祀高质量过渡选项 `jsspsi_quality`，补回轻量版去掉的两处效果：尾巴、后发每圈从背后甩起一次，以及回绕处身体跳一下。打开后，祀和身下墨兽按编进模块的接缝差在接缝两侧各补一半，回绕改成硬切；尾巴、后发从第一次回绕起按圈内相位播一段平稳的附属件循环，松手后 0.4 秒淡回原生；在已有音效钩子里记录音频对象，第一次回绕按对象和事件请求停掉起冲音效（300 ms 线性淡出）。同一选项从第一次成功回绕请求起保持 actor 0–5 的特效寿命，并让 actor 13（祀脚下的拖尾）的 8 个粒子系统循环、保持其寿命，和完整版一样不让它们按原生寿命中途撤掉。

不新增钩子，写骨和洁尔佩塔、梨诺的姿态覆盖在同一个 TailLate 入口、用同一套宿主写骨租约，运行时不读写任何文件，64 位内置数据约 89.1 KB（计入结构体填充和总描述符，详见生成工具）。选项关着时，配置及冲刺调用轨迹与轻量版一致；初始化额外解析两个可选音频方法，缺失时多一条诊断。做法、取舍、日志和边界见 [特殊冲刺动画持续播放](../../../docs/actions/SPECIAL_DASH_CONTINUOUS_ANIMATION.md) 的「祀的可选高质量过渡」，数据的生成和误差见 [生成工具](../../../tools/actions/jsspsi_quality/README.md)，测试见下文「祀的高质量过渡测试」。

1.14.1、1.14.2 转回 BE 3.5.4 后在游戏 1.6.4 里实测过：除了冲刺途中出现上述结尾水花，表现和完整版相同。1.14.3 的水花修正还没有进游戏验证。

1.13.6 修复 Windows 1.6.3 中 `AnimatorStateInfo.get_loop` 缺失导致整个动作模块被拒绝加载的问题。该值只用于诊断日志，不参与冲刺保持或回绕判断；现在接口缺失或调用失败时记为 `clip_loop=unknown`，核心状态、时间和长度读取失败仍会终止保持。Android 的 CMake 直接编译同一份 `module.cpp`，同步采用此修复，无须维护另一套逻辑。

1.13.6 当时的 Windows Release 构建及动作策略、特效生命周期、外部动画、双角色姿态四组本地测试通过。新增回归覆盖可选接口缺失、调用异常、空返回值及核心接口失败。当时的游戏元数据审计仅发现这一项缺失，见 [契约审计](../../../research/host/1.6.3/Windows/actions-contract-fix/CONTRACT_AUDIT.md)。该记录未包含游戏内行为验证或 Android 构建。

1.13.4 补齐梨诺漂浮物两侧光效的持续保持：除脚部与拖尾（actor 0–2）外，保持漂浮武器光效（10/11）和律动（20/21）。停止冲刺或原生效果销毁时恢复粒子参数。原来的 4 槽保持表遗漏了这些高编号效果；挂点刷新本身不会延长它们的寿命。资源依据与验证见 [显隐与光效修复](../../../docs/actions/research/1.5.3/liino-dash/LIINO_DASH_VISUAL_FIX.md)。

模块 ID `betterendfieldnext.actions`，显示名 `Sustained Dash`。启动器「冲刺持续」页提供分角色开关，默认关闭。游戏在每次特殊冲刺里选择左或右动作，本模块保留该选择，不重新掷。

梨诺下方提供独立的「隐藏机甲与光效」开关（默认关闭），开启后全程省略机甲、腿甲及粒子/材质 VFX，沿用低位平滑飞行动画。关闭外观开关时恢复 [1.13.1 显隐与挂点修复](../../../docs/actions/research/1.5.3/liino-dash/LIINO_DASH_VISUAL_FIX.md)。偏好通过 `liino_clean` 保存，梨诺持续冲刺关闭时仍保留选择。实现与验证见 [无机甲冲刺](../../../docs/actions/research/1.5.3/liino-dash/LIINO_CLEAN_DASH.md)。

## 支持的角色

角色资源配置在 `module.cpp` 的 `CharacterProfile` 表里，生命周期 hook 共用；梨诺的退场溶解和挂点修正仅作用于她的会话。当前三个条目：

| | 洁尔佩塔 `chr_0013_aglina` | 梨诺 `chr_0035_liino` | 祀 `chr_0036_jsspsi` |
| --- | --- | --- | --- |
| Perform | `CharIntPerform_Aglina_Spdash` | `CharIntPerform_Liino_Spdash` | `CharIntPerform_Jsspsi_SpdashL/R` |
| 姿态数据 | `actions/pose_aglina.bin`（226 骨骼，周期 103 帧 / 1.717 秒） | `actions/pose_liino.bin`（339 骨骼，低位半速循环 40 帧 / 0.667 秒） | 无（轻量原生回绕，不依赖外部姿态包）；可选项 `jsspsi_quality` 用模块内置的 `jsspsi_quality_data.h` |
| Animator 回绕（归一化时间） | 136/208 → 80/208，周期 56/208 | 107/173 → 55/173，周期 52/173 | 0.315 → 0.126，周期 0.189；5.667 秒剪辑下即 0.714–1.785 秒，尾部 3.88 秒不进播放区间 |
| 额外保持 | 两套持续粒子、`Aglina_SprintDashSp_Flying_Stop` 延后、道具隐藏（logic 11，2.4 秒）延后 | 网格组隐藏（2.2 秒收板）延后 | 坐骑墨兽同帧回绕、伴随墨兽时间窗回绕、墨兽材质消散冻结、收尾水花抑制；质量选项另从首次回绕起保持 0–5、13 号特效 |

祀的持续冲刺支持基于 GitHub Issue #32（zhuran24）逆向研究成果精简实现，采用原生 Animator 回绕与坐骑墨兽对象同步，未引入外部附属件姿态覆写及磁盘接缝修正。

## 三层机制

1. **Perform 保持**：`_TryExit` 对 `SpDashEnd + ForceExit` 返回 false，`ShouldInterruptSpDash` / `InterruptSpDashPerform` / `_TickStatePerformInterrupt` 同步抑制，`_CheckTrackEnd` 延后 End 阶段清理。判断以启动时记录的 handle 为准。
2. **Animator 状态保持**：到达 `begin` 时对同状态发带偏移的 `CrossFade` 回绕到 `target`，随后几帧确认落点，落点不符即中止。回绕点必须早于 0.85（出口过渡 Exit Time 约 0.9）。
3. **骨骼姿态覆盖**：`TailLateTick` 之后按数据文件写入局部位移和旋转，独立时钟，进出各约 0.12 秒淡化。写入前记录原生基线，只回收自己写过且未被原生改动的值。不替换 Controller、不禁用 Animator、不动世界坐标、不写缩放。

`external_loop=false` 时只做前两层，姿态覆盖关闭。祀没有姿态数据，第 3 层对她不起作用；`jsspsi_quality=true` 时她在同一个 TailLate 入口另做接缝修正和附属件循环（`loop_quality.inl`），与 `external_loop` 无关。

### 结束都是打断，没有退场动画

三个角色都没有原生退场设计。松手令 `CanMove` 失效（`IsDashOrGroundSprint` 要求 `!airborne && (dash || (grounded && sprint && moving))`），模块在 `Cancel("movement or owner ended", true)` 里主动调 `InterruptSpDashPerform`，再由原生 `_DoExit` / `Clear` 收尾；保持期间被抑制的三把锁在这一帧同时松开。`jsspsi_quality` 的接缝因此是当帧整体还原、只让附属件淡 0.4 秒（`QualityFadeFrame`），这是刻意的：游戏此时已经开始自己的 crossfade，继续写骨只会污染那段过渡。祀比另两人多出来的只有 `_ClearTmpObjects` 销毁墨兽；另两人原生早松手同样是硬切。回绕窗口到不了剪辑尾部（祀 3.88 秒、梨诺 1.10 秒、洁尔佩塔 1.20 秒），所以「把尾部落地播完」属于新增功能，不是恢复原生行为。

## 配置

```ini
[betterendfieldnext.actions]
schema_version=3
enabled=true
characters=aglina,liino,jsspsi
external_loop=true
jsspsi_quality=false
```

缺少版本号、版本 1 和 2、版本 3 未列出 `characters` 时，总开关只覆盖洁尔佩塔和梨诺。版本 3 的空列表表示没有启用角色。未知版本或无效总开关会停止接管。可选设置值错误只关闭对应设置。

`external_loop` 默认关闭。开启后使用 v12 本地姿态文件。读取失败时，本次冲刺继续使用原生循环，下次冲刺重新尝试。Windows 与 Android 的相机和动作模块共享按骨架根分配的姿态租约。根已被占用时保留移动和轻量回绕。洁尔佩塔的飞行停止事件无法解析或无法在退出时补发时，音效遵循游戏原有时间。

`jsspsi_quality` 默认关闭。Windows 启动器和 Android 设置都支持祀的高质量过渡，保存时随角色列表写入动作配置。

请在「日志与诊断 → 高级设置」调整持续冲刺的模块级别。Debug 包含单次冲刺及动作过渡摘要。Trace 增加逐帧和逐特效的追踪。需要采集调用栈时，另在动作配置节设置 `stack_sampling=true`。

## 日志

`Sustained dash armed for <角色>`、`Sustained dash v12: bone-pose file loaded for <角色>`、`Sustained dash v12: bone overlay bound: matched=<数量>`、`Sustained dash v12: TailLate pose applied`。`Sustained dash: mesh group hook unavailable` 表示可选钩子缺失，只影响隐藏动作延后。

数据制作流程、通道映射与验证数据见 `docs/actions/SPECIAL_DASH_CONTINUOUS_ANIMATION.md`。

梨诺 2026-09-14 改用源帧 46–66 的低位段，交叠 ±8 后半速重采样，源帧 56 接管。骨盆起伏从 44.3 cm 降至 3.9 cm；Animator 保持参数不变。复现脚本和高低位比较见 `docs/actions/research/1.5.3/liino-dash/LIINO_LOW_GLIDE.md`。

## 祀的高质量过渡测试

动作模块共五个本地测试目标。基础策略、效果生命周期和姿态覆盖由 `BetterEndfieldNext.ActionsTests`、`ActionsEffectsTests`、`ActionsPoseTests` 验证。无参数的姿态测试采用合成数据，验证默认关闭、显式启用、同根互斥、基线还原和失败后重试。传入姿态文件路径还会逐份检查数据。v11 控制器试验已经退役。祀的高质量过渡另有以下两组测试。

- `BetterEndfieldNext.ActionsQualityDataTests`（`actions.quality_data`，`quality_data_tests.cpp`）：内置数据的回绕区间与 `kJsspsiLoop` 一致，节点树、接缝行、阈值和量化范围；每一行接缝差都满足「圈尾补 +½ 等于圈首补 −½」；接缝份额和圈内相位；附属件表的四元数、样本取值和绕圈连续。不含 `module.cpp`。
- `BetterEndfieldNext.ActionsQualityTests`（`actions.quality`，`loop_quality_tests.cpp`）：把生产的 `module.cpp` 编进测试，用假的 Unity 对象从 `StartSpDash` 起跑完整的冲刺（PreLate 回绕、TailLate 写骨、松手淡出）。覆盖选项关着时不建立质量状态、不碰骨、不申请租约、两次 CrossFade 都用轻量版的 0.06；左右两侧接缝生效、祀和身下墨兽都硬切、硬切那一帧渲染出来的骨的旋转步长不超过普通帧；附属件第一圈不写、第一次回绕起逐骨等于表的取样；0.4 秒淡出和释放后租约、pin 全部归还；租约被别的写骨者占着、身下墨兽不在、身下墨兽进入状态比祀晚太多时不启用接缝（晚一帧仍启用）、写骨失败时关掉接缝和硬切、骨缺太多、不被动画重写的通道不累积、音效由 `AnimatorMono.PostAudioEvent` 直接投递、第一次回绕准确传入事件/Stop/64 位对象 id/300 ms/Linear/playingId=0、重复投递只捕获一次、返回失败或异常的日志、缺少任一音频契约/无效对象/无关事件/其他组件/非游戏线程时不停音，祀或墨兽的根/Animator 被替换但旧对象和租约仍存活时当帧退回 0.06 且新根不写骨（另测 TailLate 单独识别墨兽 Animator 替换），换墨兽时归还骑手常量通道、中途关掉选项时还原常量通道、淡出中又冲刺、组件释放、关停线程。不带参数跑全部场景，也可以传 `config`、`off`、`effects`、`effects_left`、`effects_off`、`effects_disable`、`effects_invalid`、`effects_identity`、`right`、`left`、`lease`、`mount`、`step`、`writefail`、`missing`、`constant`、`sound`、`rider_root`、`rider_animator`、`mount_root`、`mount_animator`、`mount_animator_tail`、`lifecycle` 之一只跑那一个。

特效场景使用独立于生产档案的日志名称，经过真实的按槽查找、名称核对、粒子准备、寿命 tick 和 Cancel 路径。覆盖首圈不改粒子、不停寿命钟，首次回绕同帧只保持 0–5、13 号（两侧冲刺），13 号 8 个粒子只准备一次；关闭选项时所有槽保持原生；结束、关选项或 Perform 句柄失效时恢复原 loop/duration 并释放 pin；错名跳过、同名错槽跳过、异步创建后重试。

五个都是 `EXCLUDE_FROM_ALL` 目标。在 Windows 上装好 Python 3、CMake 3.25 及以上、Visual Studio 2022 的 C++ 工具和 Windows SDK，从仓库根目录配置 `native`（构建目录取工作区 `paths.build`；已有配置可直接把 `$nativeBuild` 设成含 `CMakeCache.txt` 的目录），再构建、运行：

```powershell
. ./scripts/Workspace.ps1
$ws = Get-BEWorkspace
$nativeBuild = Join-Path $ws.paths.build "windows/win-x64/Release/native"
cmake -S native -B "$nativeBuild" -G "Visual Studio 17 2022" -A x64
cmake --build "$nativeBuild" --config Release --target BetterEndfieldNext.ActionsTests BetterEndfieldNext.ActionsEffectsTests BetterEndfieldNext.ActionsPoseTests BetterEndfieldNext.ActionsQualityDataTests BetterEndfieldNext.ActionsQualityTests
& "$nativeBuild/Release/BetterEndfieldNext.ActionsTests.exe"
& "$nativeBuild/Release/BetterEndfieldNext.ActionsEffectsTests.exe"
& "$nativeBuild/Release/BetterEndfieldNext.ActionsPoseTests.exe" native/modules/actions/assets/pose_aglina.bin native/modules/actions/assets/pose_liino.bin
& "$nativeBuild/Release/BetterEndfieldNext.ActionsQualityDataTests.exe"
& "$nativeBuild/Release/BetterEndfieldNext.ActionsQualityTests.exe"
```

交给 `scripts/run_workspace_tests.py` 执行时，EXE 要在 registry 的 `paths.build/windows/win-x64/Release/native/Release` 下，并按 [构建凭据](../../../docs/workspace/TESTING.md#构建凭据) 为各套件写出凭据。

### 历史离线验证

旧版的动作目标和相机 `actions_lease` 曾在 Linux x86_64 上用 g++ 16.2.1 和 clang++ 23.1.3 配合地址和未定义行为检查。以下记录对应当时版本。`actions.quality` 包含 23 个入口场景。撤掉本次特效保持修复后，`effects`、`effects_left`、`effects_disable`、`effects_invalid`、`effects_identity` 均在寿命钟断言处失败；`effects_off` 仍通过。单独移除 13 号保持时失败在 13 号寿命钟；提前准备特效或忽略选项时，分别由首圈或关闭选项的断言捕获。提交 `3aa60bb` 的回退记录还验证过：移除 PreLate 的当前根检查后，四个换根场景均在期望 0.06 的断言处失败；单独移除 TailLate 的当前墨兽 Animator 比较后，`mount_animator_tail` 失败。Windows MSVC、当前版 Windows DLL、Android NDK 和游戏内效果未验证。

选项关着时另用同一套脚本化输入分别驱动上游 `3434af8` 和 1.14.2 的完整初始化、配置、祀左右/洁尔佩塔/梨诺冲刺和关闭流程。未写键时 80,050 行、显式 `jsspsi_quality=false` 时 80,051 行，托管调用、参数、字段读取、pin/free、原函数调用和日志逐字节一致。宿主契约解析轨迹单独保留：1.14.2 多查两个可选音频方法，钩子列表不变。模拟停止方法缺失时，初始化多出一条 `Missing action method` 日志，配置至关闭的轨迹仍一致。另以 `jsspsi_quality=true` 只运行洁尔佩塔和梨诺，从冲刺开始到关闭的 33,273 行轨迹与同一 main 基线逐字节一致。这个比对程序是离线验证工具，没有放进仓库；结果只覆盖这些输入，不能替代游戏内验证。

启动器保留 `jsspsi_quality` 的逻辑由 C# 测试 `ui/tests/ActionIniPreservation`（`actions.ini_preservation`）覆盖：在配好 .NET 9 SDK 的 Windows 上先用 `python ui/tests/ActionIniPreservation/build.py` 构建并写出构建凭据，再由 `python -B scripts/run_workspace_tests.py --suite actions.ini_preservation` 运行。离线验证在 Linux 上用 .NET SDK 10.0.113，把同一份源码复制到独立 net10.0 项目运行通过，未验证仓库指定的 .NET 9 和 WinUI。

## 历史记录

以下为被取代的试验轮次，保留作证据。

### v11 原生包候选记录

v11 已将粗修结果编码回原生 Endfield ACL / AnimationClip TypeTree，并保留原生 AssetBundle 的 path flags、hash container 和引用结构。标准 2022 序列化对象不再进入交付包；Unity 2022 仅用于离线 HumanPose 计算。新文件为 `actions/aglina_native_return_v2.bundle`，加载使用当前游戏的 `LoadAsset(Int64, Type)` 和原生资源 ID。

左右动画、原生目录及最终归档的完整离线读回验证通过；ACL 解码后重放的全身最大位置误差约 0.264 毫米，循环端点差约 0.040 毫米。编译、三组测试和 75 项接口描述校验通过。当前本机测试配置已设 `external_loop=true`，新配置默认仍为 false；**游戏尚未重启测试，不能宣称实机崩溃已解决。**

加载阶段额外写入 `actions/aglina_native_return_v2.load.log`，每个关键原生调用前后及时落盘。成功仍需实际 Clip 确认及 `v11 imported loop wrap`。完整步骤、备份和限制见 `tmp_analysis/aglina-native-return-v2/README.md`。启动器的配置保存也保留已存在的 external_loop 开/关设置，避免整体保存或动作开关将其丢弃。

### v10.2 崩溃恢复记录

v10.1 实机在 `AssetBundle.LoadAsset` 读取动画时发生 Unity 原生访问违规。归档加载已返回，但尚未执行控制器替换。原版与标准包的 AnimationClip TypeTree 存在 ACL 和其他自定义字段差异，外层转换不足以保证动画内部格式兼容。

1.9.2 将 `external_loop` 默认值改为 false；部署包已从自动加载路径移开，当前用户配置也已关闭外部加载。原动作开关继续使用 v9 的循环和特效保持。托管异常回退不能捕获这次原生硬崩溃；内部格式转换与离线验证完成之前不再启用此候选。证据见 `tmp_analysis/aglina-return-v1/v10.1-crash-20260909-225137/analysis.md`。以下为历史试验实现记录。

### v10.1 历史试验

v10 首次实机在 `LoadFromFile` 的归档包头读取阶段失败，随后回退 v9。v10.1 将标准 UnityFS 转换成游戏当前 Endfield VFS 内层归档格式，使用原包已有的无压缩信息/数据块模式；动画字节不变。详细日志区分归档加载、左右 LoadAsset、Clip 属性校验及 GC pin 失败。当前测试目录已部署专用包；还未确认游戏接受。

在原有持续特殊冲刺开关下，若模块旁存在 `actions/aglina_return_v1.bundle`，尝试加载外部 Humanoid 动画；加载失败、接口不匹配或实际播放 Clip 未确认时回退 v9。可在动作配置中设置 `external_loop=false` 明确禁用本次实验，原开关和 v9 特效保持仍有效。

回导 Clip 保留 3.466667 秒时长和起手；源帧 40–143 是预先修闭合的 1.716667 秒循环窗口，随后有平滑接回原版收尾的过渡。进入游戏后，仅为当前角色创建基于原控制器的私有 AnimatorOverrideController，替换左右两条目标 Clip，保留原状态机。原地预览去掉的前進位移和 19 个原始音效/语音事件已补回；不会把整个带起手的 Clip 设置成全段循环。

实际 CurrentAnimatorClipInfo 确认 `BE_Aglina_Return_L/R` 后，使用同状态、零混合时长的归一化 CrossFade 在闭合端点回绕，保留帧越界补偿并观察真实落点。退出仍交由游戏处理，待原特殊状态退出混合后恢复原控制器，避免恢复操作改变正在退出的姿态。换控制器时只恢复仍由本模块拥有的实例；组件释放时清理，关停线程不调用 Unity。

**实机待验：**动画由本机 Unity 2022.3.62f3 构建，Player.log 确认实际游戏引擎为 2021.3.34f5。专用归档已通过独立解码器逐字节回读，但序列化动画兼容性仍待游戏确认。每次进程仅尝试加载一次，替换包后须完整重启游戏和启动器。测试时应看到：

- `Aglina v10.1: archive accepted by LoadFromFile`
- `Aglina v10: external Humanoid clips loaded`
- `Aglina v10: external return clip confirmed active`
- `Aglina v10 imported loop wrap`，约从 0.688 回到 0.192（含实际帧越界量）
- 退出后 `Aglina v10: original controller restored`

若看到 `using v9 loop`，说明回导分支没有启用，不能据此评价外部动画效果。当前测试资源及构建证据在 `tmp_analysis/aglina-return-v1`，粗修原文件在 `tmp_analysis/aglina-loop-test-v1`。三组本地测试覆盖原动作策略、粒子恢复、新控制器所有权/失败重试/100 次闭合回绕；不替代游戏实测。

### 历史版本 v9

用户已确认 v8 能循环、道具仍在，但粒子消失且接缝明显。22:52 的实机日志显示 v8 请求目标约 1.33 秒，混合后实际进度却回到 normalizedTime≈0.087，即约 0.30 秒；此前的“只要时间回落就算成功”误接受了入场重播。

v9 改用 `UnityEngine.Animator.CrossFade` 的显式归一化时间入口，避开原固定时间组件路径。保持约 0.933 秒的候选周期和同侧选择，不把不同目标区间、混合宽度同时改动。目标起点约 0.3846，混合完成应在约 0.4712 附近；若实际落回入场或落点偏离范围，就撤销保持并打印 `Aglina v9 loop rejected`。这是新的实测候选，尚未取得 v9 实机反馈。

粒子侧已从当前 overlay 读取两套目标 prefab：`_01` 特效寿命 2.7 秒、`_02` 寿命 3 秒，均自动淡出且非循环，四个 ParticleSystem 也均非循环。v9：

- 从本次 Perform 的 `m_effects` 键 0/1 获取 ObjectPtr，调用 Lock 校验当前实例，并核对目标特效名称；不按全局名称寻找或修改其他角色特效。
- 对加载完成的实例 ParticleSystem 保存原始 loop/duration 并开启循环。`_02` 的单粒子发光层寿命 3 秒而系统周期 5 秒，单改 loop 会留下空档，因此该层实例周期改为 2.5 秒，退出恢复 5 秒。
- 仅在目标会话有效保持期间，将这两个实例 `DurationTick` 的寿命/自动淡出计时 delta 置 0；粒子模拟、FollowTick 和其他效果照常运行。不修改共享 prefab、EffectLogicCfg 或全局粒子速度。
- 在会话退出、EffectInstance.Finish / OnStop 原生回收之前停止目标粒子并恢复原 loop/duration，释放引用；不屏蔽原生 Finish。失效 Unity 对象只释放托管引用，工作线程关闭时不调用 Unity。

日志标识：`Actions enabled: Aglina normalized bob blend and continuous particles (v9 experimental).`

关键日志：`normalized bob blend`（目标均为归一化值）、`animation progress`（含 next 和 transition）、`effect 0/1 continuous particles prepared: count=2`、`held target effect lifetime/auto-fade clock`。发现通用字典/资源身份或粒子设置不符合时，记录失败并跳过该特效修改，避免操作错误对象。

已通过 Release 构建、循环策略测试（新增 v8 错落点回归）、生产恢复/Finish 路径的 API 替身测试（恢复原参数、嵌套回收幂等、失效对象、无关对象和线程关闭）、61 个方法/属性访问器的本地 dump 核对。替身测试不等于 Unity 粒子渲染测试；循环落点、发光连续性与身体接缝仍需重启游戏确认。

测试包已更新：`artifacts/BetterEndfieldNext-win-x64/modules/BetterEndfieldNext.Actions.dll`（1.8.0，208384 字节）及同目录依赖 manifest。旧 v8 文件备份在 `tmp_analysis/actions-before-v9-test-update-20260908-231923`。复制测试包时同时更新 manifest，其中新增了粒子模块和 CoreModule 依赖。

```powershell
cmake --build build/native --config Release --target BetterEndfieldNext.Actions BetterEndfieldNext.ActionsTests BetterEndfieldNext.ActionsEffectsTests --parallel 4
& build/native/Release/BetterEndfieldNext.ActionsTests.exe
& build/native/Release/BetterEndfieldNext.ActionsEffectsTests.exe
```

### v8 实现记录（已由 v9 替换固定时间播放入口）

这是一版可实测的同状态混合实现，尚未完成游戏内自然度验证。以下为当前行为；后面的 v4–v7 内容仅保留历史记录，其中整段 Play 重播与阻止 `_DoEnd` 的方案已经撤换。

- 首次自然入场。原片中后两个高点约在 1.633 / 2.567 秒，中间低点约在 2.267 秒。
- 在约 2.267 秒开始 0.300 秒同侧混合，目标从 **1.333 秒**前进到 **1.633 秒**。把两次上升的末端对齐到同一高点，正常速度下每轮约 0.933 秒。目标没有从 1.633 秒开始，因为那样会错开高点相位。
- 通过游戏 `ComplexAnimatorComponent.CrossFadeToStateFixed` 及其缓存路径提交；使用游戏 `HermiteCubic` 混合，保留 `CurrentThenNext` 中断。它不等同于此前离线五次多项式混合，也没有制作新 Clip 或修改共享 Controller。
- 使用归一化帧位及实时状态长度计算固定时间参数，并补偿触发帧的小幅越界。实际速度/时间缩放行为仍需实机验证。
- 播放请求后观察实际转场和进度回落。失败或迟到时撤销保持，不逐帧重试、不假装已经回绕；已经发生的其他过渡，包括回 Sprint，均放行。
- `ShowObject` 仅延后本次 handle 的 `logicId=11 / actorIndex=0 / show=false / delay≈2.4` 道具隐藏。保持本次 Perform 的 End 阶段自然 `_CheckTrackEnd` 清理；**不再 Hook `_DoEnd`**，确保道具/特效可以在 End 阶段正常创建。
- 对当前角色、当前有效保持会话的 `Flying_Stop` 声音事件延后一次，退出时补发。涵盖普通 AnimatorMono 和使用 Entity PostEvent 的快速音效入口；有回调的请求保留原行为，其他音效不屏蔽。音效过滤只在已记录游戏线程上访问会话。
- 只延后 `SpDashEnd + ForceExit` 自动退出。停止、攻击/受击等显式命令、腾空、换人、释放、关闭配置或混合失败时撤销会话，恢复游戏请求的黑板值，由原生动作和 Clear 接管。

### 原版和本版如何回普通疾跑

原版两侧分别在 normalizedTime 约 0.9000 / 0.91834（原片速度下约 3.12 / 3.18 秒）开始向普通 Sprint 混合，持续约 0.338 / 0.285 秒；不是等整条 3.467 秒全播完才回退。2.34 秒声音收尾和 2.4 秒道具隐藏是另两条独立时间线。

v8 在保持期间较早安排下一轮，因此正常情况下到不了上述 Sprint Exit Time。停止保持后不再安排循环，允许原生过渡/中断接管；**不是倒放，也不强制等完整动画末尾**。松开移动可能立即走停止分支，攻击或受击也可以立即打断。如果只是关闭配置且仍在跑，当前片段可继续走原生正常出口。最终视觉衔接及根运动效果待实测。

### 测试与日志

入口标识：`Actions enabled: Aglina peak-to-peak bob blend and End-track hold (v8 experimental).`

循环请求：`Aglina v8 same-side bob blend`，包含状态 hash、触发进度、目标秒数、混合秒数和次数。0.1 归一化进度档记录动画推进，避免原先整数 bucket 看不到原片中段变化。

配套保持：`deferred logic 11 prop hide`、`deferred owned Perform End track cleanup`、`deferred Flying_Stop until session exit`。失败退出：`loop interrupted, late, or not acknowledged`；不把请求成功当作视觉循环成功。

已通过 Release 构建与策略回归，覆盖 100 次同侧混合调度、真实进度回落确认、拒绝/停滞超时、首次入场、显式出口优先、无效数据和定点道具匹配；45 个方法/属性访问器描述与当前本地 IL2CPP dump 核对通过。测试 DLL 位于 `artifacts/BetterEndfieldNext-win-x64/modules/BetterEndfieldNext.Actions.dll`，需要重启游戏加载。实测优先检查保持至少 10 秒，以及停止、攻击、腾空、换人、关闭配置。

限制：两个源高点的 Root/手脚姿态并不相同，v8 用同侧混合验证可行性，尚未证明接缝自然；同状态转场、游戏时间缩放、快速声音分支和根运动仍以实机日志/画面为准。

### 更早的版本记录（不代表当前策略）

### v4 修正（2026-09-08）

v3 实机仍失败：02:06 的日志确认加载 v3，随后直接 `perform cleared`，`natural_end_deferrals=0`。左右动画均报告 `clip_loop=0`，状态长度约 3.04–3.47 秒。不能再将这一结果归因于测试版本没有更新。

新增 `_TickStatePerformInterrupt` 拦截：其原生退出分支（`0x04D11149`）直接调用 `ForceExit(false)` 并清空当前 PerformRequest，绕过特殊冲刺的 Interrupt/ForceStop 方法。只在当前主控 Aglina、目标 Perform 仍归属且处于有效 Dash/地面 Sprint 时延后这一通用状态中断检查。此分支静态调用链已确认；此前 Clear 的具体运行时调用栈尚未记录，v4 增加了调用栈诊断。

对于非循环 Clip，在 normalizedTime 到 1，或观察到当前特殊状态向游戏 `HASH_STATE_RUN` / `HASH_STATE_SPRINT` 的过渡时，以当前特殊状态 hash 调用 Animator.Play(layer 0, normalizedTime 0)。不重新随机左右、不使用任意 0.7 截断阈值。其他过渡、归属丢失及移动条件失效不重播。整段重播的衔接效果尚需实机确认，不能等同于已验证的无缝循环。

构建与策略回归通过。测试 DLL 更新在 `artifacts/BetterEndfieldNext-win-x64/modules/BetterEndfieldNext.Actions.dll`；v3 备份在 `tmp_analysis/actions-before-v4-test-update-20260908`。下面保留 v3 自然结束拦截说明，该机制仍存在，但不足以独自解决实机问题。

### v5 修正（1.4.0）

v4 日志已确认 `_TickStatePerformInterrupt` 不是实际入口。调用栈为：

```text
CharPerformHandleBase._TickMainFlow
  -> _TryExit(InterruptCommandData)
  -> _DoExit()
  -> CharPerformMainHandle.Clear(false)
```

`_TryExit` 会在命令类型为 `ForceExit` 时直接调用 `_DoExit`。v5 增加 `_TryExit` Hook，读取命令对象的 `reason` 与 `interruptType`，只在它们分别等于游戏枚举 `SpDashEnd` 和 `ForceExit`，且当前仍是同一个 Aglina 特殊冲刺 Perform、角色仍在 Dash/地面 Sprint 时返回 false，阻止这一自动结束命令。攻击、受击、移动、死亡以及其他显式命令继续调用原方法。

此版本还会记录 `Aglina Perform _TryExit: reason=..., type=..., suppress=...`，用于确认游戏实际发出的命令；如果命令不是 `SpDashEnd + ForceExit`，不会被模块吞掉。自然结束后同侧动画重播逻辑保持不变。

### v6 诊断补充（1.5.0）

v5 没有打印 `_TryExit`，但其日志条件要求“命令存在且保持条件已成立”，因此不能据此判断 Hook 没有执行。v6 在目标 handle 的每次 `_TryExit` 首次调用时都记录命令指针及 `moveMode/gait/moving/airborne/owned/hold`，并记录启动时解析出的枚举值。这样可以区分命令为空、移动条件不成立、Perform 归属变化和枚举值不匹配。

### v7 修正（1.6.0）

v5/v6 的保持判断仍要求 `IsPlayingSpDashPerform()` 为 true。实际退出栈表明游戏会先清掉这个瞬时标志，再处理 `SpDashEnd + ForceExit`，因此 `_TryExit` 和 `InterruptSpDashPerform` 都提前放行。v7 在这两个入口使用已记录的 pinned Perform handle、特殊 Animator 状态和移动状态判断，不再重复要求瞬时播放标志；只要仍是本次特殊状态且角色仍在有效移动，就拦截该自动结束命令。

测试时应看到 `Actions enabled: Aglina SpDashEnd hold and selected-side replay (v7).`，并在第一次自动结束时看到 `suppress=1` 或 `suppressed InterruptSpDashPerform`。

### 2026-09-08 实机证据

1.1.0 已能进入特殊状态并延后清除 `isDashing`，但仍不能持续。多次日志在 normalizedTime 约 0.688–0.691 时出现：`perform=0, special=1, outgoing=0`，然后模块撤销保持。这说明观察到的取消先发生在 Perform 归属/播放状态一侧，当时动画尚未到 normalizedTime=1，也没有正在退出的 Transition。不能仅据此认定整个退化问题都是 Clip 长度导致。

### 新补上的自然结束路径

当前原生代码：`CharPerformHandleBase._TickMainFlow()` 除了处理显式退出，还会因 `_CheckEnd()` 或时间轴轨道完成而调用 `_DoEnd()`（研究调用地址 `0x037163F6`）。`_CheckEnd()` 检查中断命令、固定时长等条件；轨道完成也有独立分支。因此前两版仅处理动画黑板和特殊冲刺 Brain 的中断不够。

1.2.0 Hook `_TickMainFlow` 和 `_DoEnd`，仅在以下条件同时满足时延后 `_DoEnd`：

- 同一个已记录的 Aglina 特殊 Perform handle；
- 本次调用位于它自己的 `_TickMainFlow` 中；
- 保持会话已激活，角色仍处于有效 Dash 或地面 Sprint，动画和 Perform 身份匹配；
- 当前阶段是 Start 或 Loop，实体仍存活；
- 没有待执行的显式中断命令。

不停止时间轴计时、不改共享配置、不重启 Perform，不屏蔽 `_TryExit`、死亡或显式命令。Clear/释放路径撤销会话。非目标角色/Perform 全部走原逻辑。

**该自然结束分支已通过反汇编确认，但 1.2.0 尚未实机验证。** 若还有动画本身到尾退出，需要根据新增日志再判断；当前版本未宣称已经解决所有退出路径。

### 原有保持与退出

- `StartSpDash` 完成后校验 `chr_0013_aglina`、主控身份和 `CharIntPerform_Aglina_Spdash`，记录具体 handle。
- 入场 Pending 最多等待 1 秒游戏时间，允许旧普通 Dash 的过渡先完成。状态 ID 读取游戏的 `HASH_SP_DASH_L/R` 静态字段。
- 动画黑板原生更新每帧设置 `isDashing = (moveMode == Dash)`。仅对保持中的目标会话，在实际 Dash 或 Grounded + Sprint + 地面移动且不在空中时，延后清除该动画参数。
- `ShouldInterruptSpDash` 和 `InterruptSpDashPerform` 只对当前有效会话抑制自然退化中断。
- 停止、攻击/受击接管、腾空、换人、死亡、关闭配置、强制停止或释放都保留退出。
- 清理时恢复游戏最后请求的黑板参数值；不向释放后的组件或工作线程调用 Unity。

### 旧版配置说明

```ini
[betterendfieldnext.actions]
schema_version=2
enabled=false
diagnostics=true
```

兼容首版 schema 1 的开关，忽略旧循环区间配置。开关默认关闭，下一次自然触发生效。

### 新日志与验收

- `selected state=left/right`：本次实际选择、动画长度及 `clip_loop`。
- `Perform _DoEnd: defer=...`：是否延后自然结束，Perform 当前时间、固定时长、总时长、循环标志、阶段及命令标志。
- `Perform interrupt command`：显式中断的 reason/type/weak，全部转交原方法。
- `animation progress`：动画是否经过 normalizedTime=1，以及自然结束已延后多少次。
- `exit`：当前/下一状态、进度、长度、循环标志和 Perform 是否仍归属本会话。

测试时保持冲刺超过原退化时刻，再检查停止、攻击、受击、腾空、换人及关闭功能。如果 `defer=1` 后仍退化，可从动画是否经过 1、是否出现 outgoing 和具体命令区分下一条退出路径。

原生模块、启动器发布和生命周期策略回归测试通过；实机效果仍待确认。

```powershell
cmake --build build/native --config Release --target BetterEndfieldNext.Actions BetterEndfieldNext.ActionsTests --parallel 4
& build/native/Release/BetterEndfieldNext.ActionsTests.exe
```
