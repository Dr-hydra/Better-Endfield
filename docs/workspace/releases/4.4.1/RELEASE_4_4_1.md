# Better Endfield Next 4.4.1

本次更新主要面向 Windows。管理器继续使用 [.NET 10 桌面运行时（x64）](https://dotnet.microsoft.com/zh-cn/download/dotnet/10.0)，可直接覆盖安装 4.4.0。

## Windows 个性化

- 新增终末地和莱茵生命主题。首次升级后，**启动时随机轮换主题默认开启**。在「设置 → 个性化」中点击「选择主题」可指定参与名单。每轮随机使用所有入选主题各一次，多选时跨轮也不会连续重复。想固定当前主题，可以关闭轮换。
- 启动动画可关闭，也可点击画面或按 Esc 跳过。原版保留窗口倾斜滑入，终末地和莱茵生命各有独立开场。Blue Archive 默认随机播放阿罗娜或普拉娜的什亭之匣动画，支持固定版本和预览。
- 背景图片库支持批量添加，每张图可分配给一个或多个主题。各主题可独立固定背景或开启随机轮换。原有单张自定义背景继续适用于全部主题，移出图片库不会删除原文件。

## 修复

- 修复在模型预览中保存服装选项和参数后，外层详情页没有同步更新的问题（[#42](https://github.com/Dr-hydra/Better-Endfield/issues/42)）。
- 修复关闭 Windows 管理器后仍有进程驻留的问题。由管理器启动的 Host 和媒体采集助手会随管理器退出。
- 补齐英文界面的页面标题和设置选项翻译。

## 下载

| 文件 | 用途 |
| --- | --- |
| `BetterEndfieldNext-4.4.1-Setup.exe` | Windows x64 安装包 |
| `BetterEndfieldNext-4.4.1-Android-arm64.apk` | Android arm64 安装包 |
| `BEM-Tools-1.7.5-win-x64.zip` | Windows 创作者工具 |
| `BEM-Tools-1.7.5-android-arm64.tar.gz` | Android 命令行工具 |
| `dsh-bem-creator-1.7.5.tgz` | DSH 插件 |
