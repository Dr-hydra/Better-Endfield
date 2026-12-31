# v13 骨骼姿态数据：修正映射 + 细修循环 + 骨骼取舍

该样本记录 2026 年 9 月的姿态数据选择和时序。现行配置见[持续冲刺模块](../../../../../native/modules/actions/README.md)。

## 与 v12 数据的差别

1. **来源**：`aglina-loop-fine-v1`（修正 101 通道 muscle 映射后的重建 + 真实数据交叠接缝），不再是 `aglina-loop-test-v1`。右腿、双臂恢复正常运动。
2. **骨骼取舍**：399 → 226 根。
   - 剔除 84 根在原动作里完全不动的骨骼（各 Nub 末端、`IK_Root`、`Funnel_Point_*`、`Mesh_all`、各 lod 网格节点、`Root`、`Bip001_Pelvis`、`Bip001_HeadNub`）。它们由原生保持即可，减少每帧写入。
   - 剔除 89 根面部与视线骨骼（嘴唇、下颌、牙齿、舌、鼻、脸颊、眼、眉、`head_up/mid/dn_jnt`、`Head_Lookat_Joints`、`Head_Local`），交还游戏的口型、注视、表情系统。冲刺过程中有语音事件，v12 覆盖嘴部会与口型系统互相覆盖。
   - 保留全部 22 根 Humanoid 骨骼（标记 required）、手指、扭转/矫正骨、头发、耳饰、飘带、尾饰、袖口、道具挂点、武器挂点与 IK 目标骨。
3. **时序**：104 个采样点、60 Hz、周期 103 帧、相位 18、入口 40/208，与 v12 一致，运行时无需改动。

## 校验

- `validate_aglina_pose_bank.py` 按 `pose_policy.h` PoseBank::Load 的全部规则复核通过（魔数、维度、路径规则、required ≥ 10、四元数模长、端点闭合、无多余数据）。
- 文件 1,348,105 字节；已替换 `build/native/stage/Release/modules/actions/aglina_pose_v12.bin`，替换前的文件备份在 `backup/aglina_pose_v12.stage-before-v13.bin`（与 v12 产物字节相同）。


另见[梨诺姿态样本](../liino-pose-overlay-v1/README.md)。
