# Better Endfield Next 4.4.2

本版主要更新 Android 显示增强的内置渲染分辨率，并修复 Windows 管理器主窗口外观问题。独立 BEM Tools / DSH 保持 **1.7.5**。

## Android 显示增强

- 渲染分辨率现在同时控制游戏内部渲染目标：`BackBufferResolutionHeight`、`TAAUResolveResolutionHeight` 跟随显示增强中设置的分辨率高度（宽度由游戏按画面宽高比推导），内部渲染比例 `RenderingScale` 固定为 `1.0`，游戏场景按设定分辨率渲染，不再受游戏默认的 1080p 目标上限或 `0.8` 缩放限制。
- 内置渲染参数通过游戏自带的 `HGRenderPipelineSettingHub` 环境写入并立即读回校验；写入或读回失败会自动回滚，不留下半套参数。
- 游戏在登录、加载和场景切换时可能重置内部渲染参数，模块会持续核对并在偏离时自动重新应用；将渲染分辨率改回「不干预」后恢复游戏原值。
- 内部渲染目标只提供高度参数，渲染宽度由游戏按当前画面宽高比推导；按比例预设会自动保持屏幕宽高比。

## Windows

- 修复主窗口四角阴影缺失，并恢复窗口对角缩放。

## 下载

| 文件 | 用途 |
| --- | --- |
| `BetterEndfieldNext-4.4.2-Setup.exe` | Windows x64 安装包 |
| `BetterEndfieldNext-4.4.2-Android-arm64.apk` | Android arm64 安装包 |
| `BEM-Tools-1.7.5-win-x64.zip` | Windows 创作者工具 |
| `BEM-Tools-1.7.5-android-arm64.tar.gz` | Android 命令行工具 |
| `dsh-bem-creator-1.7.5.tgz` | DSH 插件 |
