# 核心资源包

[分发机制](DISTRIBUTION.md) · [构建输入](BUILDING.md#准备基础资源) · [本地模型预览](../custom_model/BEM_PREVIEW.md)

核心包提供角色与动作预设、语音索引和平台需要的其他数据。Windows 还包含战斗字典、语义、Buff 来源和图标。Android 游戏进程通过授权桥获取只读数据。角色预览使用本机游戏资源，无需单独的预览包。

## 版本与内容

`BE-Core-Windows-<版本>.zip` 或 `BE-Core-Android-<版本>.zip` 的根目录直接包含 `manifest.json` 和数据目录。协议由 [BuildResourcePacks.py](../../scripts/BuildResourcePacks.py) 写入。

| 字段 | 含义 |
| --- | --- |
| `schemaVersion`、`kind` | `1`、`betterendfield-resource-pack` |
| `packageType`、`platform` | `core` 以及 `windows` 或 `android` |
| `gameVersion`、`version` | 三段游戏输入基线、四段资源版本。第四段由[修订表](../../config/resource-packs.json)按平台独立维护 |
| `source` | 构建时的输入来源，不能据此判断玩家设备上的实际版本 |
| `files` | 以相对路径为键、字节长度为值的清单，不含 `manifest.json` 自身 |

例如 `1.7.2.4` 表示基于游戏输入 `1.7.2` 的第 4 个资源修订。版本比较按数值逐段进行。客户端检查平台、清单、相对路径、文件数量和长度，拒绝用不同内容覆盖同一版本。

## 安装、更新与回退

Windows 使用应用目录中的 `resources/`，Android 使用应用私有目录中的 `files/betterendfieldnext/resources/`。各自的包放在 `core/<平台>/<版本>/`。安装或升级软件后，随包标记使客户端启用内置基线并恢复基础包自动更新。同次安装期间，手动导入和更新会保留新的选择。

- 在线检查按平台、`core` 类型和支持的资源接口选择最新可用版本。固定的版本跳过自动更新。`state.json` 使用 `core.windows`、`core.android` 和相应的 `auto.` 标志记录选择。
- 回退时从应用的资源导入入口选择该平台旧版 ZIP。Windows 导入后可取消「固定版本」恢复自动更新。Android 可通过更新操作恢复。直接把两个版本解压到同一目录会破坏清单一致性。
- 更新在临时目录中校验后再提交版本选择，清理发生在提交之后。更新中断时先检查应用显示的当前版本。已启动的游戏仍可能持有旧资源，重启游戏再验证显示效果。

桌面选择与安装见 [GameResourceStore](../../ui/BetterEndfieldNext.Core/Services/GameResourceStore.cs) 和 [DistributionService](../../ui/BetterEndfieldNext.Core/Services/DistributionService.cs)。Android 见 [GameResourceStore](../../android/app/src/main/java/dev/betterendfield/next/GameResourceStore.java) 与 [DistributionUpdater](../../android/app/src/main/java/dev/betterendfield/next/DistributionUpdater.java)。原生读取见 [game_resources.h](../../native/shared/game_resources.h)。

## 生成与验证

仅修改程序时可以直接[恢复公开包中的生成输入](BUILDING.md#准备基础资源)。游戏资源更新时，Windows 先用 `./scripts/UpdateResourceManifests.ps1 -Plan` 查看输入和输出。按需使用 [Windows 输入刷新](../../scripts/RefreshEndfieldResourceInputs.py) 和 [Android 输入导出](../../scripts/ExportDeviceResources.py) 准备新的平台快照。记录来源和快照，保留人工修正。战斗数据另见[导出工具](../../tools/CombatDataExporter/README.md)。

准备好对应输入后，在仓库根目录运行所需平台的命令。

```powershell
python -B scripts/BuildResourcePacks.py --platform windows --type core --output build/resource-packs --archives build/resource-pack-archives
python -B scripts/BuildResourcePacks.py --platform android --type core --output build/resource-packs --archives build/resource-pack-archives
```

`--output` 保存目录结构，`--archives` 另写 ZIP。通过[打包测试](../../scripts/tests/test_game_resource_packs.py)和[桌面存储测试](../../ui/tests/GameResourceStoreTests/)检查清单、版本选择、非法路径及回退。Android 文件选择器、游戏进程读取和实际画面需要另行在设备上确认。
