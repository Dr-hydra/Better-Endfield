# 运行时架构

[文档导航](../INDEX.md) · [进程内接口](../host/GAME_INTERFACES.md) · [模块与数据](../modules/INDEX.md) · [开发与构建](../workspace/BUILDING.md)

## 一项设置如何到达游戏

| 阶段 | Windows | Android |
| --- | --- | --- |
| 用户操作 | [WPF 管理器](../../ui/BetterEndfieldNext.Wpf/README.md)收集输入，发出配置差异 | [模块应用](../../android/README.md)保存偏好并通过框架发布 |
| 配置与文件 | `BetterEndfieldNext.Host.exe` 通过[命名管道 RPC](../../ui/BetterEndfieldNext.Host/Rpc/README.md)处理设置、包管理和启动请求 | [FrameworkSettings](../../android/app/src/main/java/dev/betterendfield/next/FrameworkSettings.java)与 [RuntimeSnapshot](../../android/app/src/main/java/dev/betterendfield/next/RuntimeSnapshot.java)将应用设置传给作用域内的进程 |
| 游戏启动 | 选择内置注入器或 XInput 后，游戏进程内的 `BetterEndfieldNext.Host.dll` 读取模块清单 | [RuntimeBootstrap](../../android/app/src/main/java/dev/betterendfield/next/RuntimeBootstrap.java)与[原生桥](../../android/app/src/main/cpp/native_bridge.cpp)接入 Android 运行时 |
| 应用变化 | 原生 Host 读取有效配置快照，通知发生变化的模块 | 原生桥接收运行时快照，按模块更新平台适配与共享逻辑 |

Windows 上，名称带 Host 的两份程序职责不同。`.exe` 服务于桌面管理器，负责磁盘、资源和启动操作。`.dll` 位于游戏进程中，负责内置模块的初始化、配置通知和运行时接口。管理器可正常工作并不意味着游戏已加载模块。

## Windows 生命周期

1. 管理器通过 `config.get` 获取配置，通过 `config.patch` 提交变更。收到 `event.configChanged` 的桌面页面在界面线程上更新。中断后，写入、安装和启动等操作不自动重放。
2. 启动时由[模块管理器](../../native/shared/host/module_manager.cpp)检查模块清单、接口版本和依赖。声明需要启动阶段处理的模块可以先做早期工作。常规初始化等待实际依赖就绪。
3. [配置存储](../../native/shared/host/settings_store.cpp)负责读取快照。读取暂时失败时保留上次有效值。能否在游戏中途启用取决于模块是否支持延后启动。需要重新加载资源或进程的选项不会仅靠刷新页面生效。
4. [动态解析器](../../native/shared/host/dynamic_resolver.cpp)按类型、方法、签名和字段定位接口。[HookBroker](../../native/shared/host/hook_broker.cpp)协调目标所有权。动作和相机通过[姿态租约](../../native/shared/host/pose_lease.cpp)协调对同一骨架的写入。
5. 运行中的功能停用后，模块仍驻留到游戏进程结束。排查更新后的异常时，先确认管理器、原生 Host 和模块来自同一安装包，再重启游戏。

## Android 的平台边界

应用和游戏进程使用各自的私有目录。应用负责文件选择、校验和发布，游戏侧按框架授权与资源桥接读取选中的资料。游戏内面板跟随游戏 Activity 生命周期。应用设置页、游戏中的控制面板和实际渲染由不同环节驱动，排查时可分开确认。

[Android 构建清单](../../android/app/src/main/cpp/CMakeLists.txt)列出实际参与编译的共享源码和平台实现。Windows 的 RPC、桌面窗口捕获与 Steam 集成都有独立的平台依赖。功能差异见[双端对照表](../../README.md#功能一览)。

## 配置、日志和数据

- Windows 默认设置根为 `%LocalAppData%\BetterEndfieldNext`。`BetterEndfieldNext.ini` 保存原生配置，`ui-settings.json` 保存管理器选项。Android 设置随偏好快照发布。开发用 `workspace.local.json` 不参与玩家运行时配置。
- `[Logging]` 设置全局及模块级别。[日志策略](../../native/shared/host/logging.cpp)负责筛选、合并和轮转。管理器、后台服务与游戏进程各自写入。只改变日志级别时，其他模块的播放与加载状态应保持不变。
- [基础资源](../workspace/RESOURCE_PACKS.md)使用独立的平台版本。模型、语音包和 MMD 作品由各自的导入流程管理。对外分享诊断时先阅读[导出说明](../user/DIAGNOSTICS.md)。
- [ModuleApi.h](../../native/shared/include/BetterEndfieldNext/ModuleApi.h)定义内部 ABI。面向创作者的包格式与 SDK 见 [BEM 文档](../custom_model/INDEX.md)。第三方原生扩展由独立的 [Endfield Mod Loader](https://github.com/Dr-hydra/Endfield-Mod-Loader) 项目维护。
