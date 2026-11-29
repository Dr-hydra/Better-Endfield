# Better Endfield Next 4.3.1

Windows / Android 软件版本 4.3.1，Android versionCode 40301。
BEM Tools / DSH 插件升级至 1.7.2。
核心资源包不重发。

## BEM 1.6 正式规范与运行时

- **发布 BEM 1.6 完整骨架格式规范。** 包内按目标资源保存完整骨架层级、原生源骨架基线、静止 TRS、每 Mesh palette 和 bindpose。
- **支持原生骨改造与新增骨动画映射。** 推荐沿用游戏原生骨骼处理常规比例变化；比例、骨骼轴向或层级大幅修改时可使用整套自有骨架，并显式映射游戏原生姿态。
- **支持原生道具挂点局部偏移。** 包可按资源、挂点和可选道具名称声明平移与旋转修正，游戏继续管理道具实例生命周期。
- Windows 与 Android 的传统目标和显式资源目标均支持 1.6 骨架数据。World、角色详情 UI 和编队实例完成实机链路验证。

## 运行时诊断

- 开发用骨架、挂点和资源采样默认关闭，避免发布版持续生成诊断数据。
- Windows 与 Android 均可通过创建 `runtime-diagnostics.enabled` 文件启用诊断，需重启游戏生效。

## 创作者工具

- BEM Tools、Android CLI 和 DSH 插件版本统一为 1.7.2，支持 BEM 1.0–1.6 的读取、构建与校验。
- 工具包包含更新后的 `bem-creator` 技能及正式 BEM 1.6 格式规范。

## 下载文件

| 文件 | 用途 |
| --- | --- |
| `BetterEndfieldNext-4.3.1-Setup.exe` | Windows x64 安装包 |
| `BetterEndfieldNext-4.3.1-Android-arm64.apk` | Android arm64 Release APK |
| `BEM-Tools-1.7.2-win-x64.zip` | Windows 创作者工具 |
| `BEM-Tools-1.7.2-android-arm64.tar.gz` | Android CLI |
| `dsh-bem-creator-1.7.2.tgz` | DSH 插件 |

发布由 `.github/workflows/release.yml` 在 `v4.3.1` 标签推送后执行云端构建、签名和发布。
