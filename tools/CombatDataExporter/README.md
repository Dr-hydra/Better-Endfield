# CombatDataExporter

统一生成最新版战斗字典、Buff 来源反向索引和网站实际引用的图标资源。默认先
从当前游戏的 `Persistent/VFS` 热更层读取 Table 与 JsonData，并在缺少热更
分片时回退 `StreamingAssets/VFS` 基础层，不再直接信任仓库中的旧数据快照。

## 选择输入

[统一更新入口](../../scripts/UpdateResourceManifests.ps1)从工作区配置读取游戏目录和工具路径。使用前核对 `resource_update.memorypack_schema` 对应的游戏版本。参考 [1.7.2 的结构提取说明](../../config/compatibility/combat_stats/1.7.2/README.md) 与[核心资源包](../../docs/workspace/RESOURCE_PACKS.md)。Buff 引用通过 MemoryPack 结构与 USPC 字符串池解析，解析失败时保留上一次有效的来源映射。

## 运行

从仓库根目录执行，`$gamePath` 设为本机游戏目录。首次完整导出会更新字典和图标，后续可以只补缺失图标。要单独指定资源层时使用 `--vfs`。

```powershell
python tools/CombatDataExporter/export_combat_data.py --game-path "$gamePath" --export-icons --verify-icons --verify
python tools/CombatDataExporter/export_combat_data.py --game-path "$gamePath" --fill-missing-icons
```

资源扫描结果缓存在 `.icon-cache`。缓存覆盖当前字典后，后续 `--export-icons` 会跳过游戏资源重扫；普通字典更新仍会先刷新 Table：

```powershell
python tools/CombatDataExporter/export_combat_data.py --verify-icons --verify
```

已有可用的本地快照时，可显式跳过在线输入刷新。

```powershell
python tools/CombatDataExporter/export_combat_data.py `
  --no-refresh-tables --no-refresh-json-data --verify
```

## 输出

- `resources/generated/combat/combat-dictionary.json`
- `manifests/combat/buff-sources.bemap`
- `web/src/data/combat-dict.min.json`
- `web/public/icons/characters`
- `web/public/icons/skills`
- `web/public/icons/items`
- `web/public/icons/suits`
- `web/public/icons/icon-manifest.json`

导出器只写入字典引用的 PNG，新增图标最长边压缩到 128 像素。`--fill-missing-icons` 从当前 manifest 选取缺图所在 bundle 后定点提取。`--verify-icons` 在缺少技能、物品或套装图标时返回非零退出码。

普通更新保留未引用的旧图标。只有 `--verify full` 确认数据表齐全、各类记录数未减少且图标齐备时，才会清理上次生成清单中已退役的文件。手工添加的文件、旧版清单中没有逐项登记的文件会保留。

`buff-sources.bemap` 只接受 Table 中的技能/被动/武器/套装入口，以及与真实
`SkillData`、`BuffData` 文件名完全匹配的直接引用。运行时还会结合施加角色、
当前武器、套装和 `skillCastInfo` 唯一确认；候选冲突时保持未知，不按 ID 前缀猜测。
