# Better Endfield Next 桌面端

Windows 管理器使用 WPF。`BetterEndfieldNext.exe` 负责窗口、主题、预览和本地交互，`BetterEndfieldNext.Host.exe` 通过[命名管道](../BetterEndfieldNext.Host/Rpc/README.md)处理配置、资源与游戏操作。共享模型与服务在 `../BetterEndfieldNext.Core`。

## 构建和更新

从仓库根目录运行 `dotnet build BetterEndfieldNext.slnx -c Release` 检查桌面工程。完整发布与安装包步骤见[构建说明](../../docs/workspace/BUILDING.md)。独立工具包中的 `BetterEndfieldNext.BemTools.exe` 是终端入口。

安装程序沿用原来的 AppId、安装路径和主程序名。便携版更新前先关闭管理器和后台 Host，再将完整发布目录覆盖到原位置。仅替换主程序会遗漏后端。桌面和开始菜单的正式版快捷方式仍指向 `BetterEndfieldNext.exe`。

- 语言和启动设置沿用 `%LocalAppData%\BetterEndfieldNext\ui-settings.json`。模块配置沿用同目录的 `BetterEndfieldNext.ini`。
- 主题、背景和快捷跳转保存在安装目录的 `BetterEndfieldNext\Setup.ini`。「设置 → 个性化」可选原版、Blue Archive、终末地和莱茵生命。配色只用于原版，选择自定义图片或纯色后会隐藏总览上的主题插图。
- 背景支持一次选择多张图片。新图片先分配给当前主题，在「图片库」中可指定其他主题或全部主题。各主题分别记住当前背景和随机轮换开关，开启后每次启动会从适用图片中随机选一张，每轮不重复。「换一张」可立即切换。纯色模式暂停轮换，「恢复默认」仅重置当前主题，移出列表不删除原文件。旧版单张自定义背景会自动作为全部主题的共享图片。
- 「启动时随机轮换主题」默认开启。点击「选择主题」可指定参与轮换的主题，默认全选。每轮随机用完所有入选主题才重新抽取，跨轮也避免连续重复。只选一项时固定使用该主题，全部取消或关闭轮换时保留当前主题。
- 启动动画默认开启，跟随 Windows 的动画效果设置。原版沿用窗口倾斜滑入。Blue Archive 每次启动时随机播放阿罗娜或普拉娜的什亭之匣动画，也可在「个性化」中固定其一。Blue Archive、终末地和莱茵生命均支持预览，点击画面或按 Esc、空格、回车即可跳过。关闭启动动画对全部主题生效。
- 管理器启动的桌面 Host 跟随对应的管理器进程退出。手动启动的 `--shared` 服务保持独立。
- 基础资源位于 `resources` 下。启动后 Host 核对随包标记并维护已选版本。模型预览按 BEM 当前目标读取本地游戏的模型和动作，读取失败时仍可查看包内自带的网格。

## 命令行兼容

主程序接受 `--check-core-resources`、`--query-omnimix-registration`、`--register-omnimix-backend <path>` 和 `--unregister-omnimix`。安装器使用的 `--uninstall-game-files-silent` 与旧名 `--uninstall-xinput-silent` 会清理保存在游戏目录的部署文件，仅在卸载时使用。
