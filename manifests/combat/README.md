# 战斗语义与来源映射

这些表随 Windows [核心资源包](../../docs/workspace/RESOURCE_PACKS.md) 分发。开发检出可能只有本说明，构建时可从匹配的已发布核心包恢复生成文件。

| 文件 | 用途 | 消费方 |
| --- | --- | --- |
| `combat-semantics.besem` | 保存已核对的 Buff、技能、元素、乘区和状态语义 | [语义读取器](../../native/modules/combat_stats/combat_semantics.cpp) |
| `buff-sources.bemap` | 将能够唯一确认的 Buff 引用关联到技能、武器或套装等来源 | [战斗记录器](../../native/modules/combat_stats/module.cpp) |
| `combat-dictionary.json` | 本地显示名称、角色和物品信息 | 管理器和战斗界面 |

语义表只对已验证的效果分配贡献。来源映射还需与当场角色快照、装备和运行时证据交叉核对。无法唯一归属时保留未知。网页的静态 Buff 表提供图标和机制说明，不能替代每次命中的实际数值。

参阅[数据导出](../../tools/CombatDataExporter/README.md)、[记录契约](../../docs/combat_stats/COMBAT_RUNTIME_CONTRACTS.md)与[网页 Buff 表](../../docs/combat_stats/BUFF_TABLE_EXPORT.md)。
