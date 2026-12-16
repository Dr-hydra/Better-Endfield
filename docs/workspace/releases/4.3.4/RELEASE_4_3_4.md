# Better Endfield Next 4.3.4

Windows 和 Android 软件版本升至 4.3.4。BEM Tools 和 DSH 插件升至 1.7.5。

- **自定义语音包（实验性，尚未完成）。** 双端语音页新增「自定义语音包」区，支持导入和移除 `.bevoice` 语音包，按角色语音条目替换指定语音的音频；包内不包含游戏语音和 Media ID，运行路由由各平台内置语音索引解析。该功能和规范仍为草案，后续会发生变更和拓展。
- **安卓语音加载修复。** 修正语音索引读取时先解析 JSON 对象导致的异常；自定义语音 catalog 改为通过授权桥接在游戏进程内加载，且仅在配置了语音规则或语音包时初始化。
- **DSH 插件支持 BEM 1.6。** 移除 BEM 容器 header 的版本上限检查。
- **角色资料与骨架数据。** 为全部 37 个角色（450 个组件）补充独立的骨架资料文件，包含 BEM 1.6 所需完整骨架层级、局部静止姿态和组件 bind_space；新增米米诺（`chr_0039_mimino`）catalog，并依据 1.7.2 热更运行时实测更新黎风（`chr_0015_lifeng`）与别礼（`chr_0026_lastrite`）的顶点数、顶点布局和骨骼顺序。
- **1.7.2 热更资源同步。** 双端基础与预览资源包更新：新增米米诺的 25 条语音及四语言语音索引目录，语音索引为 schemaVersion 2；角色预设更新为 37 角色 / 4790 动作；头像更新至 35 条（新增 `chr_0040_sweetpie`）。

| 文件 | 用途 |
| --- | --- |
| `BetterEndfieldNext-4.3.4-Setup.exe` | Windows x64 安装包 |
| `BetterEndfieldNext-4.3.4-Android-arm64.apk` | Android arm64 安装包 |
| `BEM-Tools-1.7.5-win-x64.zip` | Windows 创作者工具 |
| `BEM-Tools-1.7.5-android-arm64.tar.gz` | Android CLI |
| `dsh-bem-creator-1.7.5.tgz` | DSH 插件 |
