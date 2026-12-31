# Better Endfield Next 4.0.3 模型离线验证

本记录针对当时的测试样本。真实游戏交付另见[双端核对范围](../../../../../docs/custom_model/research/1.6.3/bem-chain-audit/BEM_CHAIN_AUDIT.md)。

## 结果

| 检查 | 本轮实际结果 |
| --- | --- |
| Windows 管理器 `ManagerChecks --v14` | 通过：1.4 明确资源目标、平台过滤、资源冲突、启停持久化、畸形目标拒绝 |
| Windows 管理器完整导入路径 | 通过：严格验证暂存字节后导入、初始禁用、启用/禁用、同目标冲突、更新外观回退、删除、ZIP 部分成功、坏包不修改库 |
| `CreatorProjectChecks` | 通过：重开、编辑、包身份保留、另存路径、禁止输出覆盖输入及形变资料 |
| `BemV14ResourceTests` | 53 项通过：共享解析器、逐资源载荷/形变选择、静态网格、跨资源 donor 拒绝、LOD 矛盾拒绝、registry 与纹理改写保留目标身份 |
| `CustomModelBindingTests` 主套件 | 通过：A→B→A 热切换、选项身份、禁用恢复、失败回滚、原始 donor、材质/骨骼独立归属、静态 MeshFilter、场景克隆重新绑定、非 prefab 类型拒绝 |
| `--first-enable` | 通过：未曾替换过的世界/详情缓存模板、自然 clone、明确资源 static/ultimate、快速配置变更、首次扫描重试、禁用恢复 |
| `--clone-support` / `--npc-roots` | 通过：同步投递、私有材质、代际及骨骼隔离；同包队伍/NPC/clone、原始 prefab 交接、歧义及 donor 拒绝、禁用恢复 |
| `--android-discovery` | 通过：Android 明确 LOD1 static/skinned prefab+clone、Windows LOD0 边界、Original 禁用/重启用、模块清理；原有详情 LOD0→世界 LOD1 配对路径 |
| `AndroidWorldBindingTests` | 213 项通过：实际 Android adapter 的配对发布/回滚、当前 prefab 名、共享纹理、活体骨骼及影子路径，运行于主机模拟对象 |
| Java `OverlayWritePolicyTest` / `BemHotSwitchUpdateTest` | 通过：安装器共用选择写入策略、参数/选项保留、排他启用；A↔B、重试、过期候选拒绝、全禁用与参数单独更新 |

全部 native 目标均在本轮新建的 `build/bem-chain-audit-4.0.3/native` 中从当前源码编译。`custom_model_binding_tests.cpp` 直接包含生产 `module.cpp`，共享核心为当前 `bem.cpp/mod_registry.cpp`；Android world 测试包含生产 Android adapter。C# 测试直接链接当前生产服务；Java 测试本轮用 JDK 21 / `--release 17` 编译生产 `BemOptions/BemParameters/OverlayWritePolicy/BemHotSwitchUpdate`，没有使用旧 class 假通过。

构建保留两条已有 warning：`model_clone_lineage.inc` 局部变量隐藏、第三方 hde64 的可能未初始化局部变量；本轮未扩展修改这些代码。

## 修复及输入边界

发现 `ManagerChecks.csproj` 未链接后来新增的 `BemToolService`，当前源码原本报两处 CS0103。仅补充实际生产服务文件链接，未用假的校验器，也未改生产逻辑。

多资源示例的 `weapon` 原本为 LOD1，适合格式解析测试，不适合作为 Windows 首启成功样本。直接拿它跑首启，weapon 被既有 Windows LOD0 规则拒绝；改用同一生成器创建、仅将该资源声明改成 LOD0 的合成派生包后通过。Android discovery 另用三资源均显式 LOD1、`renderer_path=Mesh_all/lod1/<mesh_name>`、包含 `android-arm64` 的合成派生包。没有放宽运行时边界来让测试通过。

BEM 1.4 的顶层 `target.platform` 沿用格式规定的 `windows-x64`，**实际多平台适配由各 `target.resources[].platforms` 决定**。不能把顶层字符串直接改为 `android-arm64`；当前生成器会拒绝。

## Windows / Android 目标身份一致性

| 层 | 使用的身份及约束 |
| --- | --- |
| Windows `BemPackageService` | `TargetKind:TargetId`；1.4 使用 `windows-x64:<resource>` 的交集判冲突，不让 Android-only 包导入或启用 |
| JNI `installer/install_jni.cpp` | 调用同一 native `ReadBemPackageInfo/LoadBem` 验证载荷，输出 `target_kind/target_id/resource_keys/bem_minor` 给 Android；直接导入保持包原始字节 |
| Android `BemOptions/BemInstaller` | 同一 owner key；校验 resource key 平台及规范名；只按 `android-arm64:<resource>` 冲突；拒绝无 Android 目标，转换更新保留 owner、resource keys、选择及启用状态 |
| native `mod_registry` / receiver | 按资源和平台生成 adapter；逐组件 renderer kind/path、mesh/index/material/bone 与 LOD 合同仍必须成立，`skip_validation` 不绕过身份矛盾 |

不同前端的默认启用交互没有被误认为格式矛盾：Windows 新导入默认禁用，Android 新安装记录默认启用；两边明确保存的 `enabled` 均进入 native 配置。首启、热切换、停用恢复采用该保存状态。
