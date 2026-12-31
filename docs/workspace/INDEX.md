# 开发与维护

[文档导航](../INDEX.md) · [运行时架构](../architecture/RUNTIME.md) · [模块与数据](../modules/INDEX.md)

## 首次使用工作区

1. 按[配置说明](CONFIGURATION.md)确认目标平台的工具、生成输入和输出位置。
2. 按[构建指南](BUILDING.md)选择 Windows、Android 或 Web。缺少生成输入时，可从已发布基础包恢复。
3. 在[测试指南](TESTING.md)中按模块选择现有回归，区分离线检查和实机验证。
4. 提交前核对[目录与资料管理](WORKSPACE_POLICY.md)和[署名约定](COMMIT_POLICY.md)。

## 常见维护任务

| 任务 | 入口 |
| --- | --- |
| 游戏更新，核对平台输入与资源版本 | [核心资源包](RESOURCE_PACKS.md) · [版本研究](../research/INDEX.md) |
| 更新战斗数据 | [字典和图标](../../tools/CombatDataExporter/README.md) · [语义与映射](../../manifests/combat/README.md) |
| 修改帮助文档 | [文档维护方法](WORKSPACE_POLICY.md#维护文档) · [随包文件名](../../config/documents.json) |
| 准备软件版本 | [增量更新日志](../../CHANGELOG.md) · [发布流程和索引](DISTRIBUTION.md) |
| 维护站点与服务 | [网页数据流](../web/WEB_BACKEND_ARCHITECTURE.md) · [工坊部署](../web/MODCENTER_ARM.md) |
