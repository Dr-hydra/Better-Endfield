# 第三方模型运行时审计

开发分支 `dev/model-runtime` 的对照版本为 `v4.4.0`（`15d545e5`）。本次记录覆盖静态分析、离线加载、模拟引擎回归及双端编译。游戏内画质、帧时间和内存峰值由维护者按[实机对照表](MODEL_RUNTIME_REFACTOR.md#实机对照表)验收。

## 原生方法依据

Windows 使用本地客户端的 `GameAssembly.dll` 与同一安装目录下的 IL2CPP v29 元数据，按程序集、类型、参数及返回值定位。IDA Pro 9.2 批处理核对了 58 个方法的边界与直接调用。下面的 RVA 仅用于回查此次样本，运行时按方法签名解析。间接调用、线程归属和回调先后次序仍需运行时确认。

| 入口 | 本地样本 RVA | 观察与采用方式 |
| --- | --- | --- |
| `BundleLoader.AssetProxy._FinishWithAsset` | `0x49ce410` | 交付层会处理多类 Unity 对象。仅注册真实 GameObject，保留原始交付链一次，其他类型直接透传 |
| `Object.Internal_CloneSingle`、`Internal_CloneSingleWithParent` | `0x43c27c0`、`0x43c2dd0` | 实例化时记录来源代次，下一帧用原网格、接收路径和活对象验证。覆盖不足或主线程尚未就绪时使用同步交付 |
| `BaseModelComponent.LoadMainModelSync`、`_LoadMainModelInternal` | `0x7b48c14`、`0x7b49a18` | 同步入口转入内部载入，读取 `activeVisualModelPath` 并调用 `AddPart`。仅在确认所有者仍指向目标后采用原生重载 |
| `RemoveMainPart`、`OnMainPartLoadFinish`、`OnDeepRelease` | `0x7b49394`、`0x7b48f74`、`0x4264d30` | 移除主部件转入 `_RemovePart`。完成回调会移除原主部件并完成载入。深度释放还会清理其他部件和隐藏状态，切包不调用深度释放 |
| `ModelManager.DiscardPooledObjects`、`PrefabInstantiateProxy._PreloadPrefab` | `0x7af7cb8`、`0x44970b0` | 此样本有双参数的池清理方法。通过实例字段读取管理器，核对路径标识和代理身份，避免操作另一角色的缓存 |
| `PrefabInstantiateProxyManager.TryUnloadImmediately`、`AssetProxy.Release` | `0x78cac98`、`0x78d2224` | 原生分别调用代理自身的卸载和同步卸载流程。BEM 不直接销毁游戏创建的共享资源 |
| `Texture2D.LoadRawTextureData(IntPtr, int)`、`Apply(bool, bool)` | `0xc4224c0`、`0x5a53c80` | 分别转入 `LoadRawTextureDataImpl` 和 `ApplyImpl`。保留完整 mip 数据，提交后丢弃可读 CPU 副本 |
| `Texture2D.get_ignoreMipmapLimit`、`set_ignoreMipmapLimit` | `0xc42302c`、`0xc423260` | 在新建、仍可读的 BEM 贴图上尝试设置和回读。无法解析时保留原尺寸上传并记录限制 |
| `Texture.GetNativeTexturePtr`、`get_currentTextureMemory` | `0x4fd6480`、`0x5ece4e0` | 分片和同步交付共用渲染线程同步策略。完整探针另读引擎纹理统计，原生指针不缓存、不解引用 |
| `Resources.UnloadUnusedAssets` | `0x5376d70` | 可选回收由引擎判断可达性。通过返回的 `AsyncOperation.get_isDone` 观察完成，不并发启动多次扫描 |

模型所有者、实体、管理器与预制体代理属于普通托管对象。它们使用托管弱引用、实体有效性和 UID 复核。Unity 对象才使用原生存活检查与实例 ID。可验证的原生重载放在 PlayerLoop 更新阶段，角色已变化、代理已释放、原生移除未生效或缺少契约时，重新检查当前对象，按需转为原位重绑。已卸下主模型的任务优先处理。

Android 当前可用的 1.7.2 资源及热更新快照用于验证路径、映射和实际层级。旧版 1.6.4 的 `libil2cpp.so` 与 `libunity.so` 均含上述克隆、纹理限制、Apply 和异步回收的引擎方法名。当前 Android 二进制的完整调用链仍待设备确认。两端不共用地址或字段偏移。

## 切换与恢复边界

- 一个选择包含文件代次、资源、外观、参数、校验、强制应用和版本基线。改变上传速度不会重建已绑定的模型。中途取消的旧任务不能把结果提交给新选择。
- 游戏运行中允许安装、替换和移除。Windows 遇到正在读取的文件时使用新的文件名，旧读者释放后清理。Android 采用独立代次文件，按包 ID 跟踪状态，避免删除前一项后把下一项当成同一个包。接收失败的配置保留原选择，后续重试。
- 成功的部件独立提交。一个组件的可见网格、关联阴影和需要共同更新的 Android UI 与 World 绑定一起提交或一起保留。失败部件的原始恢复信息随当前显示保留。缺少可靠投影归属时保留原生投影。
- 原生目标有唯一的名称、路径、类型和合法三角形索引证据时，允许数量漂移。目标冲突、无法解释的数组访问、越界、非有限数值、对象已释放、包结构破坏或文件中途变化仍需拒绝受影响的操作。
- 校验关闭与强制应用分别控制包检查和运行时回读。正式验收保持校验开启并关闭强制应用。无法安全执行的调用不会因创作者开关而强行执行。
- 版本修复在匹配实际接收器时选择，入口为 `GenericMatching::SelectRepairedFrom`。无基线、未知基线或 Windows、Android、hotfix 三项不全时不执行旧版修复。仅沿用有原始证据的昼雪和祀规则。修复不改写原始文件。
- 强锁 LOD0 的控制实现保持原样。Android World 依照实际 LOD1 接收器和当前世界骨骼，旧包可使用 UI LOD0 作为来源。处于 `Mesh_all/lod1` 路径下而名称带 `_lod0` 的个别对象仍属于 World LOD1。

## 上传节奏与内存

| 模式 | 共享帧预算 | 贴图同步间隔 | 贴图准备 |
| --- | --- | --- | --- |
| 默认低峰值 | 32 MiB | 累计约 4 MiB | 同一时间优先完成一张贴图。先等解码，再创建 Unity 对象、填入数据、提交和绑定 |
| 加载速度优先 | 128 MiB | 累计约 128 MiB | 允许构造与解码重叠并预取下一张仍有使用者的贴图 |

分片粒度为网格、每张贴图及其处理阶段。单张 `Apply` 提交全部像素，超过帧预算时独占一次提交，后续帧按超额量放缓。超出预算不会裁剪 mip 或缩小纹理。同步交付仍在同一回调内完成，通过累计上传量请求渲染线程同步。相关行为可查 [Unity 的 Apply 说明](https://docs.unity3d.com/2022.3/Documentation/ScriptReference/Texture2D.Apply.html)、[单张纹理的 mip 限制](https://docs.unity3d.com/ja/2023.1/ScriptReference/Texture2D-ignoreMipmapLimit.html)和[原生纹理指针的线程同步语义](https://docs.unity3d.com/2022.3/Documentation/ScriptReference/Texture.GetNativeTexturePtr.html)。

CPU 解码缓存、相机几何缓存、形变样本、纹理身份、模型计划和已退出的任务会按寿命清理。借用中的共享贴图和网格由实际接收方持有。未发布的构建资源可直接回滚。发布过的资产可能仍在池中或被克隆引用，禁止仅凭延时销毁。

“释放旧模型资源”暂留为默认关闭的实验选项。开启后在无加载、无重载和无场景采集的更新阶段合并申请 [Unity 异步回收](https://docs.unity3d.com/2022.3/Documentation/ScriptReference/Resources.UnloadUnusedAssets.html)。先保护恢复原版所需的网格、投影和材质，完成后只清除模块自己添加的临时标记。保护条件不足时推迟，缺少可验证方法时采用被动回收。该操作会影响全局资源扫描，需实测卡顿与回收效果后再决定是否默认启用。

## 离线测量

Windows x64 Release，在同一机器、运行库和压缩库下使用 40 万顶点、120 万个 UInt32 索引、双骨骼权重的 BEM 1.0 合成包。校验和 CPU 加载优化开启，各组预热一次、计时九次。表内为各组中位数。

| 数据 | 旧版一 | 开发版一 | 开发版二 | 旧版二 |
| --- | ---: | ---: | ---: | ---: |
| 随机化位置与索引，14,889,424 字节 | 190.16 ms | 62.31 ms | 61.93 ms | 190.07 ms |
| 相同规模、高可压缩性 | 136.73 ms | 9.83 ms | 9.78 ms | 140.56 ms |

随机化样本的 `LoadBem` 中位耗时下降约 67%。该结果只含读包、解码和校验。分片上传、显存与帧率均需在游戏中另测。

本地 31 个 BEM 文件，另加一个分发 ZIP 中的 BEM，累计完成 1316 次选择对比。原有严格验证程序对比了 CPU 加载优化开关两侧的网格、贴图和载荷访问。分发 ZIP 需要先按照安装器的分包规则解出内部 BEM。没有把用户模型、游戏二进制、反汇编文本或 IDA 数据库纳入代码提交。

Android 安装链路另用离线样本核对 16384 × 1080 BC1 的两级 mip 及 1033 × 1085 ASTC 4×4、5×5、6×6 的 11 级 mip。对不支持的格式按原尺寸转码，逐字节对照解码输出。已支持的输入保留原字节。格式转换可能增加占用，设备驱动的实际显示、上传峰值和长期回落请按[探针说明](MODEL_SCENE_PROBE.md)复核。

## 集成检查

- 使用两条独立路径检查导入。默认作者工具继续按创作规范校验。Windows 管理器使用 `BemCompose validate-runtime`，Android 安装和转码使用相同的原生运行模式。部分选中数据可隔离时给出部件警告。转码如引入新的失效部件，丢弃暂存结果。设备不支持 BC 时优先采用 ASTC 4×4，允许二次压缩产生微小差异。设备不支持 ASTC 时按原大小展开为 RGBA32。
- Windows Release 打包后的校验器读取了 31 个现有 BEM，全部成功且没有部件警告。打包后的 Host 在隔离配置下通过双客户端和中文文件名测试。另以离线 Host 加载实际模型 DLL，确认探针请求可读取，在缺少游戏契约处停止。
- 原生绑定覆盖 17 组常规场景及资源类型、驱动生命周期、32 位索引和 DLL 启动。独立 CTest 覆盖版本修复、匹配、安卓 World、异步调度、容量、形变和动画。另跑了 Android LOD 维护、纹理预算、流送诊断和模型浮层的宿主检查。
- Android Debug APK、Release 原生库、Java 和 R8 编译通过。对照混淆后的 DEX 与 ARM64 动态符号，手动探针和配置更新的 JNI 名称仍匹配。仓库的 JVM 测试类以 `main` 运行，Gradle 的 `:app:testDebugUnitTest` 未发现 JUnit 用例。实际回归使用 `android/tools/CheckOverlayHost.ps1`、`native/tests/bem_import/run_state_tests.py` 和其余 Java 测试入口，包状态、ZIP、框架等待、浮层和语言等检查均通过。
- 本地测试包保持 4.4.0 版本号。Windows 为依赖已安装桌面运行时的未签名开发构建。因本地缺少战斗数据生成报告，核对核心输入与对照提交后使用内置 `SkipStaleInputChecks` 选项，未重新生成战斗资源。Android 提供调试签名包。上述检查没有启动游戏或安装到设备。
