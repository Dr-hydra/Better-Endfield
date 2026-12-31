# Better Endfield Next 4.0.3 模型验证样本

[历史输入与验证范围](../../INDEX.md)

2026 年 10 月的核对分别使用 Windows 游戏 1.6.3 和 Android 游戏 1.6.4。表格中的计数和字段属于当时的样本。

## Windows 运行结果

凛替换洁尔佩塔的旧包按原样导入隔离模型库，使用发布版的原生组件，通过开屏加载 `chr_0013_aglina_postmodel`。会话记录显示提交了 10 个部件，实际构建并上传 3 个网格、15 张纹理。这个样本能说明开屏交付成功，未覆盖所有武器、形态、队伍和战斗场景。开屏清理不能作为热切换恢复的证据。原始截图与会话日志未随仓库分发。

## 静态对照与离线回归

| 检查层 | 结果 |
| --- | --- |
| Windows 新版合同 | 88/88 方法匹配，8/8 挂点解析；65 个必需方法无缺失 |
| Windows 原生网格 | 当前 UnityPlayer 字节映射解析 `m_BonesPerVertex=0x1C8`，两条独立序列化证据一致；关键值类型布局匹配 |
| Android 新版合同 | 69/69 方法、10/10 Unity 字段匹配；当前 libunity 原生字段 `0x1C0`，两条独立证据一致 |
| 导入/管理 | 严格校验、ZIP、启停、更新、冲突与持久化通过；坏包保留原库 |
| BEM 1.4 | 共享解析/逐资源目标等 53 项通过；Windows LOD0 与 Android LOD1 测试输入分别符合生产边界 |
| 绑定与恢复 | 当前生产源码的热切换、首次启用、克隆、NPC、失败回滚与停用恢复模拟通过 |

相关依据见 [Windows 静态核对](../../../../../research/custom_model/1.6.3/Windows/bem-chain-audit/STATIC_AUDIT.md)、[离线验证](../../../../../research/custom_model/1.6.3/Windows/bem-chain-audit/offline-validation.md)和 [Android 对照](../../../../../research/custom_model/1.6.4/Android/bem-chain-audit/ANDROID_BEM_CHAIN_AUDIT.md)。

Android 验证只覆盖接口、布局及宿主模拟。未在游戏内确认实际绑定来源、材质、骨骼和世界与详情之间的 LOD 切换。该批 Android 的 LOD 对应表沿用既有来源，不能标记为 1.6.4 全量采集。
