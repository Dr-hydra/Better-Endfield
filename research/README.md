# 研究资料

[结论与复现依据](../docs/research/INDEX.md) · [当前功能文档](../docs/INDEX.md) · [资料管理约定](../docs/workspace/WORKSPACE_POLICY.md)

本目录保存项目研究所用的脚本、样本说明、映射和上游快照。按 `模块/游戏版本/平台/专题` 定位。目录名描述当时的输入，例如 `1.5.3` 和 `pre-1.5.3`，不表示当前客户端版本。当前构建读取[工作区配置](../config/workspace.defaults.json)和[平台来源](../android/resources/resource-source.json)。

| 目录 | 用途 |
| --- | --- |
| [actions](actions/) | 冲刺动画、循环与姿态验证 |
| [android](android/) | 框架、设备输入与版本对照 |
| [camera](camera/) | 相机、动作播放和上游项目快照 |
| [custom_model](custom_model/) | 角色资料、网格、资源交付与样本验证 |
| [host](host/) | 客户端更新、接口与启动元数据 |
| [历史模型实验](custom-model/README.md) | 早期原型的来源与边界 |

[历史资料清单](../config/research-catalog.json)记录一次迁移时的输入来源和可用性。大型本地文件、游戏资源及设备采样不一定随 Git 分发。保留上游快照自身的许可证、README 和变更记录，不将它们当成 Better Endfield 当前的构建说明。
