# Better Endfield Next · Android

[English](#english) · [功能对照](../README.md#功能一览) · [正式版下载](https://github.com/Dr-hydra/Better-Endfield/releases/latest)

## 安装与作用域

需要 Android 10 及以上、ARM64 和支持 libxposed API 102 的框架。模块包名为 `dev.betterendfield.next`。

1. 安装 `Android-arm64.apk`，在框架中启用 Better Endfield Next。
2. 在作用域中勾选实际启动的客户端。[推荐作用域](app/src/main/resources/META-INF/xposed/scope.list)包含国服 `com.hypergryph.endfield` 和国际服 `com.gryphline.endfield.gp`。使用其他渠道包时需要手动选择，兼容性取决于客户端。
3. 打开模块应用，确认框架已连接，再配置需要的功能。首次启用或更换作用域后，彻底停止游戏进程并重新启动。仅切到后台无法让框架重新加载模块。

## 日常使用

- **查找功能**　在主页搜索功能名称，点击结果直达对应页面。应用内的面板预览用于调整外观，实际面板在游戏窗口中显示，无需系统悬浮窗权限。
- **游戏内控制**　在增强功能中开启面板，点击游戏中的 BE 图标展开，拖动可调整位置。通过面板控制相机、冻结和 [MMD](../docs/modules/CAMERA.md)。
- **导入模型**　在「第三方模型」选择文件，也可从文件管理器打开或分享单个 BEM 文件。发送应用需要授予读取权限。文件管理器没有显示导入入口时，使用应用内选择器。详见 [ZIP 导入](../docs/custom_model/ANDROID_BEM_ZIP_IMPORT.md)与[本地预览](../docs/custom_model/BEM_PREVIEW.md)。
- **媒体屏**　在[媒体屏设置](../docs/modules/MEDIA_SCREEN.md)选择图片或视频。Windows 的本地窗口投影和键鼠操控仅适用于桌面端。

## 排障

| 现象 | 操作 |
| --- | --- |
| 作用域找不到游戏 | 检查框架是否隐藏了游戏类应用。LSPosed 的作用域菜单中可关闭「隐藏 → 游戏」筛选 |
| 安装或升级后应用无法连接框架 | 确认框架支持 [API 102](app/src/main/resources/META-INF/xposed/module.prop)。尝试在框架内停用再启用模块，重新打开模块应用 |
| 设置已保存，游戏内无变化 | 核对实际客户端的包名和作用域，重启游戏。面板预览可用只说明应用界面正常 |
| 纹理异常 | 查看导入报告的设备格式支持。旧包可尝试「转换手机纹理」。应用与游戏图形后端可能不同 |
| 需要反馈 | 到「关于 → 日志与诊断」[导出日志](../docs/user/DIAGNOSTICS.md)。没有 root 仍可导出应用侧信息 |

开发入口见 [架构与配置传递](../docs/architecture/RUNTIME.md)、[构建](../docs/workspace/BUILDING.md#android)和[测试](../docs/workspace/TESTING.md)。最低系统版本、构建工具与 ABI 以 [Gradle 配置](app/build.gradle.kts)为准。

## English

[Feature overview](../README.en.md#feature-overview) · [Stable downloads](https://github.com/Dr-hydra/Better-Endfield/releases/latest)

### Set up the module

Use an ARM64 device running Android 10 or newer and a framework that supports [libxposed API 102](app/src/main/resources/META-INF/xposed/module.prop).

1. Install the `Android-arm64.apk` asset and enable Better Endfield Next (`dev.betterendfield.next`) in the framework.
2. Select the client you actually play. The [suggested scope](app/src/main/resources/META-INF/xposed/scope.list) includes `com.hypergryph.endfield` and `com.gryphline.endfield.gp`. Select other channel packages manually. Compatibility varies by client.
3. Open the module app, check the framework connection and configure your features. After enabling the module or changing scope, force-stop and reopen the game. Switching apps leaves the game process running.

### Use and troubleshoot

- Search for a setting on the home page. Enable the panel under enhancements, tap the BE icon in the game to expand it, or drag to move it. The panel controls cameras, time freeze and MMD. It needs no system overlay permission. The in-app preview only tests the interface.
- Import models from the model manager, or open or share a single BEM document from a file manager that grants read access. Use the in-app picker if your file manager does not offer the module as a target. Check the import report for texture support. Existing packages can be converted for mobile devices.
- Choose images and videos for the reception room screens. Local window projection and input forwarding are Windows features.
- If the game is missing from the scope list, disable the **Hide → Games** filter in LSPosed. If the framework connection fails after an update, try disabling and re-enabling the module, then reopen the app and restart the scoped game.
- Open **About → Logs and diagnostics** to [export a report](../docs/user/DIAGNOSTICS.en.md). Local diagnostics work without root.

See the [build instructions](../docs/workspace/BUILDING.md#android), [test guide](../docs/workspace/TESTING.md) and [Gradle configuration](app/build.gradle.kts) for development.
