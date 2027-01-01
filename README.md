# Better Endfield Next

[简体中文](README.md) · [English](README.en.md)

Better Endfield Next 是《明日方舟：终末地》的非官方开源工具。你可以在 Windows 和 Android 上管理角色外观、配音、相机、MMD 和界面。Windows 还提供战斗统计和寻访记录管理。

**[下载最新正式版](https://github.com/Dr-hydra/Better-Endfield/releases/latest)** · [更新日志](CHANGELOG.md) · [文档导航](docs/INDEX.md) · [日志与排障](docs/user/DIAGNOSTICS.md) · [问题反馈](https://github.com/Dr-hydra/Better-Endfield/issues)

## 安装与启动

### Windows

1. 下载 `Setup.exe` 并安装。系统需要 Windows 10/11 x64 和 [.NET 10 桌面运行时 x64](https://dotnet.microsoft.com/zh-cn/download/dotnet/10.0)。安装包使用项目自签名证书，Windows 可能提示发布者未受信任。
2. 打开管理器，确认游戏路径。新配置默认选择「不注入」，这时可以启动游戏，游戏内增强保持关闭。
3. 要使用游戏内功能，在主页或「设置 → 加载方式」选择加载方式，启用需要的功能后重新启动游戏。

| 加载方式 | 使用场景 | 如何启动 |
| --- | --- | --- |
| 内置注入器 | 希望从管理器启动，游戏目录中不放置加载代理 | 使用管理器的启动按钮或它创建的快捷方式 |
| XInput 自启动 | 还要从官方启动器或游戏快捷方式加载 | 先在设置里点「安装或更新」。代理缺失或过期时，管理器会暂停普通启动和 Steam 启动 |

游戏目录已安装本项目的 XInput 代理时，先在管理器卸载代理再切换方式。其他程序的同名 `xinput1_4.dll` 不会被自动覆盖。OptiScaler 有独立的部署和卸载选项。另见 [Steam 国服启动](docs/host/STEAM_CN_LAUNCH.md)。

### Android

1. 在 Android 10 及以上 ARM64 设备安装 `Android-arm64.apk`。游戏内功能需要支持 libxposed API 102 的框架，仅安装 APK 无法启用。
2. 在框架中启用模块，将作用域设为实际使用的游戏客户端。
3. 在模块应用中启用功能，彻底停止并重新打开游戏。游戏内面板显示在游戏窗口中，无需系统悬浮窗权限。详见 [Android 使用与排障](android/README.md)。

从 3.x 迁移到 Next 时，先备份自有文件。Windows 先卸载旧版 XInput 代理，再卸载旧版程序。Next 使用独立的安装身份，需要重新设置。Android 还需重新启用模块并选择作用域。BEM 和 MMD 文件可重新导入。

## 功能一览

在两端的主页搜索「隐藏 UID」「媒体屏」或「FOV」即可跳转到设置。Windows 支持方向键选择、回车打开、Esc 清空。表中的支持范围描述已实现的功能，实际效果还取决于游戏版本、设备和导入内容。

| 功能 | Windows x64 | Android ARM64 |
| --- | --- | --- |
| [第三方角色模型](docs/custom_model/INDEX.md) | 导入、预览、外观与部件管理 | 同左，另有手机纹理转换 |
| 开屏角色与配音 | 角色、动作、主题色、按角色选择语言 | 支持 |
| [相机与 MMD](docs/modules/CAMERA.md) | 自由相机、冻结、运镜、队友与 NPC 跟跳、边走边跳 | 支持跟跳和移动，通过游戏内面板控制播放 |
| 界面与持续冲刺 | UID、HUD、触屏布局、鼠标转触控、角色冲刺 | UID、HUD、PC 布局、角色冲刺 |
| [会客室媒体屏](docs/modules/MEDIA_SCREEN.md) | 图片、视频、本地窗口投影和操控 | 图片和视频 |
| 显示增强 | [OptiScaler](docs/ui/DISPLAY_PIPELINE.md) 超分、帧生成与锐化 | 内置渲染分辨率调整 |
| [战斗统计](docs/combat_stats/COMBAT_RUNTIME_CONTRACTS.md)与[寻访记录](docs/web/WEB_BACKEND_ARCHITECTURE.md) | 本地保存、分析、导入导出和分享入口 | — |
| [OmniMix](docs/music/OMNIMIX.md) | 连接本机音乐后端 | — |

第三方原生模块与第一人称功能由独立项目 [Endfield Mod Loader](https://github.com/Dr-hydra/Endfield-Mod-Loader) 提供。[下载加载器与模块](https://github.com/Dr-hydra/Endfield-Mod-Loader/releases/latest) · [第一人称说明](https://github.com/Dr-hydra/Endfield-Mod-Loader/blob/main/examples/first-person/README.md)

## 第三方角色模型与创作者工具

玩家在「第三方模型」导入 `.bem` 包并选择外观即可。一般在重启游戏后生效。同一角色可以安装多个包，每次启用一个。实验性热切换依赖资源重新加载，建议在游戏关闭时更新或删除包。

- [模型管理与实验选项](docs/user/MODELS.md) · [模型预览](docs/custom_model/BEM_PREVIEW.md) · [Android 导入](docs/custom_model/ANDROID_BEM_ZIP_IMPORT.md)
- [BEM 创作者指南](docs/custom_model/BEM_CREATOR_GUIDE.md) · [格式与接口规范](docs/custom_model/INDEX.md) · [BEM Studio 工作台](https://github.com/Dr-hydra/BEM-Studio/releases/latest)

## 开发与反馈

- 从 [架构说明](docs/architecture/RUNTIME.md) 了解管理器、Host 和内置模块，再按 [构建说明](docs/workspace/BUILDING.md) 准备所需平台的工具和资源。提交修改前请阅读 [测试说明](docs/workspace/TESTING.md) 和 [提交约定](docs/workspace/COMMIT_POLICY.md)。
- 遇到问题请记录软件与游戏版本、平台、加载方式和复现步骤。按 [排障指南](docs/user/DIAGNOSTICS.md) 收集相关日志，分享前检查并移除个人信息。

## 许可

本项目采用 [AGPL-3.0-only](LICENSE)，与游戏开发商及发行商无关联。依赖与引用见 [第三方声明](THIRD_PARTY_NOTICES.md)，项目品牌见 [名称与标识使用声明](NAME_AND_LOGO.md)。使用前请了解相关服务规则和账号风险。分发模型、动作、音频等内容前，请确认拥有相应授权。
