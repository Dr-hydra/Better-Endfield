# WPF 桌面 RPC

WPF 使用 `--desktop --pipe <窗口专用端点> --parent-pid <管理器进程号>` 启动 Host。主连接和更新检查使用同一端点。管理器进程退出后，Host 取消服务并释放媒体采集助手。只有未找到本地 Host 时才尝试连接已有的共享服务。

独立的共享模式由 `BetterEndfieldNext.Host.exe --shared` 启动。共享客户端引用 `BetterEndfieldNext.Core`，用 `NamedPipeRpcClient.SharedPipeName()` 获取端点，再用 `NamedPipeRpcClient.ConnectAsync` 连接。隔离测试使用独立 `--pipe`，通过 `BE_HUD_SETTINGS_ROOT` 和 `BE_HUD_INSTALL_ROOT` 指定测试配置及安装目录。

`config.get` 返回 `app`、`mod` 和 `display` 配置，`config.getDefaults` 返回初始值。用 `config.patch` 提交设置变化。描边项可显式传入数字 `slot`，范围为 0 至 3。旧 HUD 的槽位切换继续按连接保存。配置写入后 Host 会推送 `event.configChanged`。WPF 的通知处理函数在管道读取线程上运行，更新控件时需使用 WPF Dispatcher。

| 桌面功能 | 后端接口 |
| --- | --- |
| 加载器、显示增强与游戏启动 | `paths.discover`、`deployment.getStatus`、`game.getStatus`、`game.launch`、`game.createShortcut`，安装和卸载沿用 `action.run` |
| 相机、动作与 MMD | `config.patch`、`actions.listPresets`、`actions.selectPreset`，以及 `mmd.list/import/setAudioOffset/remove` |
| 寻访与战斗统计 | `gacha.sync/getRecords/import/export`、`combat.list/get/analyze/remove`、`assets.getIcon` |
| 角色外观 | `model.listPackages/importPackage/setPackageEnabled/setPackagesEnabled/removePackage/disableAll/setCover/setFavorite/editGroup/resetParameters`、外观选项、滑条、驱动快捷键、转换及 `model.previewPackage/savePreview` 接口 |
| 音乐、配音与媒体屏 | `omnimix.getStatus/register/unregister`、`voice.listCharacters/listPacks/importPack/removePack`、`config.patch`。修改配音规则时 Host 生成配音目录。共享 Host 管理窗口采集助手 |
| Steam 集成 | 探测、元数据、ACF 和替换预览、应用、启动及还原。确认替换时沿用同一连接中的预览计划 |
| 更新与资源 | `updates.check`、`resources.getStatus/import/update/cancelUpdate` |

文件选择器、剪贴板、打开工坊链接、图表绘制与外观预览窗口由前端接线。现有 HUD 的 `schema.getPage` 继续提供旧页面的描述。正在运行的共享 Host 可在 HUD 或 WPF 断开后继续服务，关闭整个 Host 才使用 `system.shutdown`。

`ui/tests/Test-SharedHostRpc.py` 接受已发布的 Host 路径以及可选的安装目录，验证两个同用户客户端、配置通知、描边槽位、寻访文件、战斗分析、MMD 库和外观包。提供安装目录时，测试会把现有 BEM 样本复制到临时目录再做写入。
