# 模块与数据

[文档导航](../INDEX.md) · [架构](../architecture/RUNTIME.md) · [进程内接口](../host/GAME_INTERFACES.md) · [诊断](../user/DIAGNOSTICS.md)

| 功能 | 说明 | 主要实现或参考 |
| --- | --- | --- |
| Windows 启动与管理 | [安装和加载方式](../../README.md#安装与启动)、[Steam 国服启动](../host/STEAM_CN_LAUNCH.md) | [WPF](../../ui/BetterEndfieldNext.Wpf/README.md)、[桌面 RPC](../../ui/BetterEndfieldNext.Host/Rpc/README.md) |
| Android | [安装与作用域](../../android/README.md)、[设置传递](../architecture/RUNTIME.md) | [Java 入口](../../android/app/src/main/java/dev/betterendfield/next/)、[原生入口](../../android/app/src/main/cpp/) |
| 开屏与输入 | [开屏、界面与输入](INTERFACE.md)、[串流触控](../ui/TOUCH_POINTER_REUSE_FIX.md) | [开屏](../../native/modules/model/)、[界面](../../native/modules/ui/) |
| 显示增强 | [OptiScaler 部署和恢复](../ui/DISPLAY_PIPELINE.md) | [Windows 选项](../../ui/BetterEndfieldNext.Core/Models/DisplayConfiguration.cs)、[Android 分辨率](../../android/app/src/main/cpp/modules/display/) |
| 相机与 MMD | [镜头控制、多人作品和播放](CAMERA.md) | [相机](../../native/modules/camera/)、[EIEM 来源](../../native/modules/camera/eiem/UPSTREAM.md) |
| 持续冲刺 | [配置与测试](../../native/modules/actions/README.md)、[动画与姿态](../actions/SPECIAL_DASH_CONTINUOUS_ANIMATION.md) | [内置动作](../../native/modules/actions/)、[姿态数据生成](../../tools/actions/jsspsi_quality/README.md) |
| 会客室投屏 | [媒体屏使用和排障](MEDIA_SCREEN.md) | [媒体屏](../../native/modules/media_screen/) |
| 角色配音 | [语言与语音路由](../voice/VOICE_CUSTOM_LANGUAGE_SYSTEM.md)、[语音包规范](../voice/VOICE_REPLACEMENT_PACKAGE_SPEC.md) | [语音](../../native/modules/voice/) |
| 音乐后端 | [OmniMix 接入和播放](../music/OMNIMIX.md) | [音乐](../../native/modules/music/) |
| 第三方模型 | [BEM 规范与工具](../custom_model/INDEX.md)、[本地预览](../custom_model/BEM_PREVIEW.md) | [原生预览](../../tools/CustomModel/NativePreview/README.md)、[游戏内面板](../../native/modules/custom_model/overlay/INTEGRATION.md) |
| 战斗记录 | [记录契约](../combat_stats/COMBAT_RUNTIME_CONTRACTS.md)、[静态表](../combat_stats/BUFF_TABLE_EXPORT.md) | [语义目录](../../manifests/combat/README.md)、[导出工具](../../tools/CombatDataExporter/README.md) |
| 寻访、网页与工坊 | [分析、云存档和分享](../web/WEB_BACKEND_ARCHITECTURE.md) | [云函数](../../web/cloudbase/README.md)、[工坊](../../web/mod-center/README.md)、[部署](../web/MODCENTER_ARM.md) |

内置模块由平台构建清单决定。[Windows](../../native/CMakeLists.txt) 与 [Android](../../android/app/src/main/cpp/CMakeLists.txt) 共用部分原生实现，各有平台适配。上表按用户功能查找，不能用目录数量推算实际加载的模块数。
