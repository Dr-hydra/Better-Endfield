# Better Endfield Next 4.4.0

**Windows 用户请注意**，本版使用系统的 [.NET 10 桌面运行时（x64）](https://dotnet.microsoft.com/zh-cn/download/dotnet/10.0)。如果电脑尚未安装，请在微软下载页选择「.NET Desktop Runtime」下的 Windows x64 安装程序。

## 创意工坊

- Windows 和 Android 都能在应用中浏览工坊。查看作品时，点击「用系统浏览器打开」可在浏览器中继续查看该作品。
- Windows「外观下载」和 Android「获取模型」新增夸克网盘和百度网盘入口。网盘按角色和武器整理作者直接上传的文件。通过外部链接发布的作品仍需从工坊详情页下载。
- 工坊分为角色 Mod、武器 Mod、其他 Mod 和第三方模块。可以按角色或武器筛选作品，发布时也可选择对应角色或武器。
- 首页支持滚动公告，列表使用缩略图。作者可以删除自己作品下的评论。

## Windows 与 Android

- Windows 管理器改用 WPF，覆盖安装时沿用原有目录、快捷方式和配置。总览页支持自定义快捷入口、从 Steam 启动和纯色背景，角色外观页支持卡片浏览、收藏和分组管理。
- Android「第三方模型」页面将六个实验开关和「保留本地副本」移到导入按钮下方。安装了大量模型包时也能直接找到这些开关，原有设置保持不变。

## 模型与创作工具

- BEM 模型包支持包级预览图和自定义 Web 页面，模型悬浮窗支持缩放。
- Windows 独立 BEM 工具改用终端。拖入导出工程可直接构建，拖入模型包可检查内容。

| 文件 | 用途 |
| --- | --- |
| `BetterEndfieldNext-4.4.0-Setup.exe` | Windows x64 安装包 |
| `BetterEndfieldNext-4.4.0-Android-arm64.apk` | Android arm64 安装包 |
| `BEM-Tools-1.7.5-win-x64.zip` | Windows 创作者工具 |
| `BEM-Tools-1.7.5-android-arm64.tar.gz` | Android 命令行工具 |
| `dsh-bem-creator-1.7.5.tgz` | DSH 插件 |
