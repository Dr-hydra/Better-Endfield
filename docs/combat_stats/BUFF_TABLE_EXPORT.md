# 网页 Buff 资源表

[战斗记录契约](COMBAT_RUNTIME_CONTRACTS.md) · [字典与图标导出](../../tools/CombatDataExporter/README.md) · [网页数据流](../web/WEB_BACKEND_ARCHITECTURE.md)

## 三类数据的区别

- **静态表**描述图标、标签、持续时间、叠层和属性机制。网页可以在多份记录之间复用这些信息。
- **战斗记录**包含实际状态生命周期、来源、层数及 `statusApply.nominalEffects`。需要上下文或黑板参数的实际量级取自对应状态实例。
- **来源映射**结合唯一资源引用和当场角色、装备快照确定归属。通用 Buff 可能由多个角色施加，不能仅凭名字或图标猜测。

## 生成和读取

[build_buff_table.py](../../tools/CombatDataExporter/build_buff_table.py) 的 `--emit-id-list` 从匹配基线的 BuffData 文件名生成标识列表。文件扩展名为 `.json` 不代表内容是可直接读取的 JSON。使用与输入基线对应的[采样工具](../../tools/BuffProbe/module.cpp)结果，通过 `--probe-output` 指定已取得的 `combat-buffs.json`，用 `--id-registry` 指定配套[标识表](../../tools/CombatDataExporter/id_registry.json)。工具只在准备数据时使用，普通客户端无须运行它。

| 网页数据文件 | 内容 | 加载时机 |
| --- | --- | --- |
| [combat-buffs.min.json](../../web/src/data/combat-buffs.min.json) | 与伤害、治疗、韧性、护盾相关的主要状态 | 首次需要 Buff 信息时 |
| [combat-buffs-full.min.json](../../web/src/data/combat-buffs-full.min.json) | 其余标记、特效与 AI 状态 | 记录出现主表没有的标识时 |

两个文件都以标识表下标为键。[buffTable.ts](../../web/src/lib/buffTable.ts) 将其解析为按 Buff ID 查找的行，[useBuffTable.ts](../../web/src/lib/useBuffTable.ts) 通知当前页面重算展示。更新时一并核对 [combat-ids.min.json](../../web/src/data/combat-ids.min.json)，防止新行被旧索引解释。

## 样本与核对方法

早期 Windows 样本含 2,872 个 Buff ID，其中主表 686 行，其余 2,186 行。这个拆分只描述当时的输入。新版本按当前标识表检查遗漏、重复和无效下标。抽样检查带图标的状态、共享 Buff 和参数化持续时间。没有可确认的名称时，保留原始标识或按实际来源展示，避免把施加者名称当作 Buff 固有名称。
