# WPF 桌面 RPC

WPF 使用 `--desktop --pipe <窗口专用端点> --parent-pid <管理器进程号>` 启动 Host。主连接和更新检查使用同一端点。管理器进程退出后，Host 取消服务并释放媒体采集助手。只有未找到本地 Host 时才尝试连接已有的共享服务。

独立的共享模式由 `BetterEndfieldNext.Host.exe --shared` 启动。共享客户端引用 `BetterEndfieldNext.Core`，用 `NamedPipeRpcClient.SharedPipeName()` 获取端点，再用 `NamedPipeRpcClient.ConnectAsync` 连接。隔离测试使用独立 `--pipe`，通过 `BE_HUD_SETTINGS_ROOT` 和 `BE_HUD_INSTALL_ROOT` 指定测试配置及安装目录。

`config.get` 返回 `app`、`mod` 和 `display` 配置，`config.getDefaults` 返回初始值。用 `config.patch` 提交设置变化。描边项可显式传入数字 `slot`，范围为 0 至 3。旧 HUD 的槽位切换继续按连接保存。配置写入后 Host 会推送 `event.configChanged`。WPF 的通知处理函数在管道读取线程上运行，更新控件时需使用 WPF Dispatcher。

| 桌面功能 | 后端接口 |
| --- | --- |
| 加载器、显示增强与游戏启动 | `loader.sync`、`paths.discover`、`deployment.getStatus`、`game.getStatus`、`game.launch`、`game.createShortcut`，安装和卸载沿用 `action.run` |
| 相机、动作与 MMD | `config.patch`、`actions.listPresets`、`actions.selectPreset`，以及 `mmd.list/import/setAudioOffset/remove` |
| 寻访与战斗统计 | `gacha.sync/getRecords/import/export`、`combat.list/listPage/get/readChunk/analyze/remove`、`assets.getIcon` |
| 角色外观 | `model.listPackages/importPackage/setPackageEnabled/setPackagesEnabled/removePackage/disableAll/setCover/setFavorite/editGroup/resetParameters`、外观选项、滑条、驱动快捷键、转换及 `model.previewPackage/savePreview` 接口 |
| 音乐、配音与媒体屏 | `omnimix.getStatus/register/unregister`、`voice.listCharacters/listPacks/importPack/removePack`、`config.patch`。修改配音规则时 Host 生成配音目录。共享 Host 管理窗口采集助手 |
| Steam 集成 | 探测、元数据、ACF 和替换预览、应用、启动及还原。确认替换时沿用同一连接中的预览计划 |
| 更新与资源 | `updates.check`、`resources.getStatus/import/update/setPinned/cancelUpdate` |

### 连接与兼容约定

- `system.getCapabilities` 的 `actionRun` 列出可传给 `action.run` 的操作。`desktopActions` 中的操作直接用方法名调用。未知的 `schema.getPage` 模块会返回参数错误。
- 断开连接后，WPF 会在下一次调用时重连。无会话状态的只读查询可以自动重试一次。中断的启动、安装、导入、删除和设置修改均不自动重放。Steam 替换预览和历史分页游标需要在新连接重新建立。
- 新配置的 `app.LoaderMode` 为 `none`，已有选择沿用。已启用游戏增强时，选择 `none` 启动会收到 `event.launchWarning`。使用 `xinput` 时，普通启动和 Steam 启动都要求当前游戏目录的代理已安装且为当前版本。代理未安装或需更新时，错误保留 `code=-32000` 和原消息，同时返回 `error.data="xinput_not_ready"`。无法检查状态或存在外来代理时不返回此标记。
- `resources.getStatus` 的 `coreStatus` 区分 `available`、`missing`、`damaged`、`incompatible` 和 `recovered`。受损版本可用 `resources.import` 传入 `repair=true` 和同版压缩包。导入或更新成功后，`event.resourcesChanged` 提醒客户端刷新资源缓存。
- `combat.listPage` 首次可传 `useRdps`、`limit`。后续传上次返回的 `cursor`，直到没有游标。`unreadable`、`invalid`、`unsupported` 分别统计读取失败、无效记录和不支持的版本。`combat.readChunk` 首次按文件 `id` 读取，后续同时传 `offset=nextOffset` 和 `version`，直到 `nextOffset=length`。分片 `chunk` 为 Base64 字符串。
- `gacha.sync` 返回 `complete`、`pending` 和 `missingPools`。`pending` 非零时再次同步可继续取历史页。传入 `repair=true` 从最新页重新核对历史。`isUpKnown=false` 的六星记录既不算 UP，也不计为歪。
- `voice.listPacks` 的 `needsRecovery` 表示需要确认的旧包，读取列表不会启用它。导入或移除返回 `cleanupPending=true` 时设置已生效，旧文件仍待清理。

文件选择器、剪贴板、打开工坊链接、图表绘制与外观预览窗口由前端接线。现有 HUD 的 `schema.getPage` 继续提供旧页面的描述。正在运行的共享 Host 可在 HUD 或 WPF 断开后继续服务，关闭整个 Host 才使用 `system.shutdown`。

`ui/tests/Test-SharedHostRpc.py` 接受已发布的 Host 路径以及可选的安装目录，验证两个同用户客户端、配置通知、描边槽位、寻访文件、战斗分析、MMD 库和外观包。提供安装目录时，测试会把现有 BEM 样本复制到临时目录再做写入。可将 `BE_TEST_PIPE_NAME` 设为独立管道名。将 `BE_NATIVE_COMBAT_RECORD` 指向 `CombatSemanticsTests.exe --export-fixture` 输出的测试记录，即可使用原生写出的同一份文件验证直接伤害、rDPS 归属与不完整标记。
