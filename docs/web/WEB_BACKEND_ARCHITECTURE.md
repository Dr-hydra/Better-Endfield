# 网页分析、云存档与分享

[文档导航](../INDEX.md) · [战斗记录契约](../combat_stats/COMBAT_RUNTIME_CONTRACTS.md) · [CloudBase 运维](../../web/cloudbase/README.md) · [创意工坊](../../web/mod-center/README.md)

## 数据去向

| 操作 | 数据存放位置 | 接口与责任 |
| --- | --- | --- |
| 查看本地战斗记录 | Windows 本机的 schema 15 JSON | 记录器保存完整事件，管理器读取并分析 |
| 在网页查看记录 | 浏览器中的分析结果或导入快照 | [路由](../../web/src/App.tsx)与[导入交接](../../web/src/lib/handoff.ts)选择数据来源 |
| 保存个人战斗或寻访进度 | Toy 平台的用户存储 | [战斗存档](../../web/src/lib/archive.ts)和[寻访存档](../../web/src/lib/gachaCloud.ts)共用配额 |
| 发布分享或参与排行榜 | CloudBase 云函数及公开数据存储 | [客户端 API](../../web/src/lib/api.ts)将公开读取和需要授权的写入分开 |

个人云存档和公开分享有不同的可见范围。发布前检查昵称、账号标识和记录内容。反馈问题时只附脱敏后的错误信息，避免公开包含数据的完整链接、所有权凭据或原始存档。

## 战斗记录与 BEC 快照

[编码器](../../web/src/lib/bec.ts)用 `BEC1` 标识紧凑快照，标识与格式版本是两个字段。当前编码版本为 2，读取器也处理版本 1。`layerMask` 描述已携带的数据层，`idSpaceVersion` 标识随站点分发的 ID 字典。按层保存可以只携带榜单摘要，或加入角色、技能、时间轴和逐次命中等详情。

原始 JSON 记录了进行分析所需的事件和归属证据。快照保存分析后的模型，解码后带有 `provenance: "snapshot"`。缺少的数据层不能当作零值，精简快照也不能恢复逐次归属账本。需要复查归因时请保留本地原始记录。覆盖信息随支持该层的快照传递，旧快照缺少覆盖数据时不能推断为完整。

[战斗分析](../../web/src/lib/combat.ts)优先使用事件已记录的伤害分类。历史 schema 15 数据的分类兼容逻辑应与[原生分类](../../native/modules/combat_stats/damage_category.h)对齐。[静态 Buff 表](../combat_stats/BUFF_TABLE_EXPORT.md)为时间轴补充图标和机制信息，不能替代每次命中的实际量级。

## 寻访统计与增量合并

- `?mode=gacha` 打开寻访页，`?mode=combat` 打开战斗分析页，`?r=<短编号>` 打开共享记录。Toy 内嵌环境中由查询参数传递入口，浏览器内页面切换也使用 Hash 路由。
- [寻访解析器](../../web/src/lib/gacha.ts)校验 `kind=betterendfieldnext.gacha` 和 `schemaVersion=1`。寻访快照与战斗 BEC 文件各用自己的解析器。
- 合并按卡池独立进行。优先用 `poolId`，旧记录缺少标识时结合类型、分类与名称。比较总抽数、免费抽数及可用的序列游标。较短或游标回退的记录不应覆盖较完整的历史，时间更新也不代表所有池子都更完整。六星条目按标识去重。
- Toy 存储将内容压缩、编码并分片。保存时要同时考虑战斗记录与寻访共用的空间，检查剩余配额。恢复时检查清单、分片及解析结果，不能把缺少分片当成空账号。

## 榜单和公开分享

榜单与公开记录从静态对象读取，入口见 [JSONP 客户端](../../web/src/lib/jsonp.ts)。发布、删除和可见性变更经云函数处理。`VITE_COMBAT_STORAGE` 提供公开读取地址，写入还需要 `VITE_CLOUDBASE_API`。缺少写入配置时应单独确认公开读取能力。部署、生命周期及服务端规则以 [CloudBase 说明](../../web/cloudbase/README.md)为准。

创意工坊有独立的[应用与服务](../../web/mod-center/README.md)。部署和恢复见 [ARM 服务说明](MODCENTER_ARM.md)。

## 本地验证

从仓库根目录运行 `./scripts/BuildWeb.ps1` 构建站点。依赖就绪后使用 `npm --prefix web test` 运行前端和关联测试。重点核对 [BEC 编解码](../../web/src/lib/bec.test.ts)、[云存档](../../web/src/lib/archive.test.ts)、[寻访解析](../../web/src/lib/gacha.test.ts)和[战斗分析](../../web/src/lib/combat.test.ts)。本地测试不会证明已部署服务或实际账号的读写状态。
