# Android 1.6.4 模型接口与布局样本

2026 年 10 月，对照国服客户端 1.6.4（61，arm64-v8a）和 Better Endfield Next 4.0.3。该组结果覆盖静态接口与宿主测试，不包含手机游戏内加载结论。对照[双端样本摘要](../../../../../docs/custom_model/research/1.6.3/bem-chain-audit/BEM_CHAIN_AUDIT.md)。

## GUI 到 Host 的生产路径

1. `BemInstallPage` / `BemInstaller` 处理包检查、启用和外观选择，将 generation 与选项写入 `installed_bem_packages`，通过既有 framework 发布文件及设置。修改选项走 `OverlayWritePolicy` 与提交流程，防止覆盖其他包。
2. `BemInstalledResources.prepare` 按 generation / remote 名称检查归属和大小，复制到游戏私有 `installed-models`，临时文件写完并同步后原子改名；只纳入启用包，生成包含 packages、appearances、options、parameters 的 custom-model 配置。
3. `RuntimeBootstrap.customModelConfig` 在 Release 读取 `BemInstalledResources.configuration`，随后通过 `BETTER_ENDFIELD_NEXT_CUSTOM_MODEL_CONFIG` 交给 native。Release 不使用 debug 系统属性覆盖。
4. Android `CustomModelModule` 配置 MeshData builder 后，调用共享 custom-model module 初始化，按元数据解析方法与字段，安装资源交付与主线程 pump 钩。
5. 资源交付入口是 `Common.Beyond.dll / Beyond.Resource.Runtime / BundleLoader.AssetProxy._FinishWithAsset(Object):Void`。实际资源引用走 `FAssetProxyHandle`；本链路没有名为 `ResourceRef` 的硬编码类型依赖。

本次只读检查没有安装、删除、禁用或切换包，也没有改实验选项。读取时游戏未运行。已找到明确可测试的目标包，但依用户指示不再进行手机启动试验。

## 当前代码与布局证据

复用上一轮 ELF/metadata 定向解析器，增加可选目标类与 metadata-only 模式；输出范围是 21 个相关类、854 条方法元数据，**没有全量 dump 或反编译库**。验证脚本 `check_bem_contracts.py` 从生产代码提取此次范围内的合同，逐项对比参数、返回值、参数数目与程序集/类身份。

`contract-check.json` 的 **69/69 方法、10/10 字段** 匹配，主要覆盖：

- `ResourceManager.IsInitialized` / `IsAsyncIniting`。
- `StringPathHash.CreateStringPathHash`；`I18NAssetLoader.Load(StringPathHash, Type, RootCategory)`。
- `FAssetProxyHandle.Get():Object` / `Dispose():Void`。
- `BundleLoader.AssetProxy._FinishWithAsset(Object)`。
- MeshData 只读/可写分配、构造、GetItem、指针与尺寸、顶点声明、索引与 submesh 设置、ApplyAndDispose。
- `SkinnedMeshRenderer` sharedMesh / bones、`MeshFilter` sharedMesh、`Renderer` sharedMaterials / enabled / shadow 属性。
- `Object.m_CachedPtr`、`MeshData.m_Ptr`、`MeshDataArray` 指针/长度、VertexAttributeDescriptor 四字段及 SubMeshDescriptor 首尾字段的实际布局。

这里只将核对过的十项 Unity 字段偏移作为布局证据；导出的其他类中包含受文件掩码影响的原始字段表读取，不作为未经核实的私有偏移依据。生产资源句柄通过运行时元数据及托管调用处理，不依赖本报告推导的句柄内部偏移。

单独从同一安装读取 `inputs/1.6.4/Android/libunity.so`（30,305,720 字节），没有获取 VFS。`check_native_mesh_layout.py` 按生产 `ProbeLoadedUnityMeshLayout` 的 descriptor 和 reader 序列扫描，结果见 `native-mesh-layout.json`：

| 准入项 | 结果 |
| --- | --- |
| `m_BonesPerVertex` 具名地址 | `0x1674CE` |
| descriptor path | 1 |
| reader path | 1 |
| 不同序列化函数一致数 | 2 |
| 唯一字段偏移 | `448 / 0x1C0` |
| 生产准入条件 | 满足 |

所有地址均来自 Android ARM64 安装，未搬用 Windows RVA。该离线扫描没有写 setter、没有读写运行中对象内存。

## Android donor、LOD1 与恢复

旧格式包的 world 路径由 `world_resource_adapter.inc` 处理：

- 确认 ResourceManager 已初始化且不在 async init；按 UI 资源全路径创建 StringPathHash，经 I18NAssetLoader 同步取得 `FAssetProxyHandle`，用 GC handle 保活，再以 `Get()` 得到 UI donor。
- 以 UI LOD0 的确切目标身份准备替换；枚举 world 的 LOD1 receiver 和 Transform 路径，读取 world 自身 bones，校验原始网格、材质数组、对应关系及相对 mesh space。
- 当前生成表 `android_lod_relations.generated.h` 的 snapshot 仍为 `2954fa80-23c1-1579-2b22-4ecfd6d70418`。本次没有新 Android donor 采集，不能把该表描述为已按 1.6.4 更新。
- UI donor 若尚未 commit，与 world 合入同一事务；若 UI 已完成，读取保存的原始身份与现有结果，防止拿替换后的网格计数再次验证原包。
- 发布前保存 original mesh / materials / bones / enabled / shadow。提交失败调用恢复；`RestorePreparedBinding` 分别尝试各字段，不因前一项失败短路。恢复失败则保留可能仍被 renderer 引用的生成资源，不销毁仍在使用的对象。
- 正常禁用后的实时恢复要求本次进程已启用 hot switch；未启用时设置变更在重启后生效。Android legacy world 禁用会同时处理已经修改的成对 UI donor；不能只恢复 world 而留下 UI 替换。
- UI handle 在 scope 结束时 `Dispose` 并释放 GC handle。开发 rollback 分支已存在，但本轮不为验证而开启它。

上述是源码与离线合同证据，不是已经在新版手机资源上执行过。若实际 target path、骨骼、材质或 donor 身份改变，运行时校验仍可能拒绝替换并保留原资源；本轮未关闭这些校验。

并行离线回归已完成：使用 JDK 21 / `--release 17` 编译生产设置类，`OverlayWritePolicyTest` 与 `BemHotSwitchUpdateTest` 均通过；`AndroidWorldBindingTests` **213 项通过**，binding `--android-discovery` 的显式 LOD1 与 legacy 配对场景也通过。执行记录见 [离线验证](../../../1.6.3/Windows/bem-chain-audit/offline-validation.md)。这些使用离线 fixture，不计作手机新版 donor 运行结果。
