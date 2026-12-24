# Better Endfield Next 桌面端

Windows 管理器使用 WPF。`BetterEndfieldNext.exe` 负责窗口、主题、预览和本地交互，`BetterEndfieldNext.Host.exe` 通过[命名管道](../BetterEndfieldNext.Host/Rpc/README.md)处理配置、资源与游戏操作。共享模型与服务在 `../BetterEndfieldNext.Core`。

## 构建和更新

从仓库根目录运行 `dotnet build BetterEndfieldNext.slnx -c Release` 检查桌面工程。完整发布与安装包步骤见[构建说明](../../docs/workspace/BUILDING.md)。独立工具包中的 `BetterEndfieldNext.BemTools.exe` 是终端入口。

安装程序沿用原来的 AppId、安装路径和主程序名。便携版更新前先关闭管理器和后台 Host，再将完整发布目录覆盖到原位置。仅替换主程序会遗漏后端。桌面和开始菜单的正式版快捷方式仍指向 `BetterEndfieldNext.exe`。

- 语言和启动设置沿用 `%LocalAppData%\BetterEndfieldNext\ui-settings.json`。模块配置沿用同目录的 `BetterEndfieldNext.ini`。
- 主题、背景和快捷跳转保存在安装目录的 `BetterEndfieldNext\Setup.ini`。
- 基础资源和预览资源位于 `resources` 下。启动后 Host 核对随包标记并维护已选版本。

## 命令行兼容

主程序接受 `--check-core-resources`、`--query-omnimix-registration`、`--register-omnimix-backend <path>` 和 `--unregister-omnimix`。安装器使用的 `--uninstall-game-files-silent` 与旧名 `--uninstall-xinput-silent` 会清理保存在游戏目录的部署文件，仅在卸载时使用。
