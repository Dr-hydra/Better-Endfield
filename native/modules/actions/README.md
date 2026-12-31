# 持续冲刺模块

[角色差异、姿态数据与社区来源](../../../docs/actions/SPECIAL_DASH_CONTINUOUS_ANIMATION.md) · [动作入口](module.cpp) · [策略](dash_policy.h) · [数据来源](assets/SOURCE.md)

游戏内的行为由 `[betterendfieldnext.actions]` 控制。建议通过两端的持续冲刺页面配置。以下示例启用三个角色，保留梨诺的原生机甲与光效，关闭祀的高质量过渡。

```ini
[betterendfieldnext.actions]
schema_version=3
enabled=true
characters=aglina,liino,jsspsi
external_loop=true
liino_clean=false
jsspsi_quality=false
```

- `characters` 分别对应洁尔佩塔、梨诺、祀。版本 3 的空列表表示没有启用角色。未提供列表及更早格式的总开关沿用洁尔佩塔和梨诺的范围。无效版本或总开关会停止接管。
- `external_loop` 使用基础包内的姿态数据。读取失败时本次冲刺继续使用原生回绕，下次冲刺重新尝试。骨架已被其他模块占用时不会抢占写入权。
- `liino_clean` 控制梨诺的机甲和光效。`jsspsi_quality` 使用模块内置的接缝与附属骨骼采样。
- 在[日志与诊断](../../../docs/user/DIAGNOSTICS.md)中把持续冲刺调到 Debug 可查看角色、会话及过渡摘要。Trace 加入逐帧跟踪。调用栈采样另需 `stack_sampling=true`。

## 验证

[工作区测试](../../../docs/workspace/TESTING.md)中按 `--module actions` 筛选。策略覆盖进入、保持和打断。特效测试检查所有权与清理。姿态测试覆盖合成数据和实际资源。高质量过渡测试分别检查数据与运行逻辑。配置保存还需核对角色列表及可选开关。

游戏内分别验证持续、松开、切人、技能打断和多次进入。确认梨诺网格与光效恢复，祀和墨兽同步，退出后没有残留声效或写骨。离线测试无法验证视觉接缝、客户端更新后的动画匹配与实际音量。
