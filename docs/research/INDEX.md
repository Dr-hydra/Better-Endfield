# 版本研究与复现依据

[文档导航](../INDEX.md) · [研究输入和上游源码](../../research/README.md) · [测试规范](../workspace/TESTING.md)

以下结论标注了观察范围，供适配游戏更新或复现历史问题时使用。当前支持的功能从[模块导航](../modules/INDEX.md)查阅。软件版本、客户端版本和资源修订号应分别记录。

## 资源与角色资料

| 样本 | 重要发现 | 更新时如何复核 |
| --- | --- | --- |
| 1.5.3 开屏预设 | 噗切娜的角色标识使用 `purrche`，动画目录使用 `purrchena`。输入记录没有 `correspondingCharId`，但有独立模型和 Humanoid 配置 | 以 PrefabInfo 的实际动画配置确定目录，分别确认模型、动作和默认循环。参见[扫描器](../../scripts/ScanCharacterAssets.py) |
| 1.6.3 Windows 资源 | 样本的 BLC 采用 code version 5，chunk 和 file 的 tag 后出现 4 字节扩展。沿用旧布局会使后续条目错位 | 核对版本、首末条目、索引长度和热更层覆盖关系，保留原始快照。参见[刷新入口](../../scripts/RefreshEndfieldResourceInputs.py) |
| 1.7.2 字符串池和战斗数据 | 字符串位置取决于各块自身的条目数。MemoryPack 的联合类型标识也不能从声明顺序推导 | 检查跨块索引、空值和联合类型，再生成来源映射。参见[字符串池](../../tools/CombatDataExporter/string_pool.py)与[结构说明](../../config/compatibility/combat_stats/1.7.2/README.md) |
| 1.7.2 双端语音 | 两端档案表能够对应，平台音频库和媒体路径仍需分别解析 | 分别验证语言包、音频路径、时长与口型，参见[输入快照](../voice/VOICE_CUSTOM_LANGUAGE_SYSTEM.md#证据边界与回归) |

## 生命周期与输入

- **Windows 1.6.3 的运行时检查**。一份 180 项检查中 179 项找到有效入口，缺少的云游戏判定在旧样本中也是可选项。缺少直接调用可能与委托、引擎消息或内联有关。比较更新前后时需同时看接口是否必需、签名是否一致、调用是否实际到达和功能是否生效。工具见[调用检查](../../tools/HookInlineScan/README.md)。
- **Android 1.5.3 的 PC 布局**。[Issue #26](https://github.com/Dr-hydra/Better-Endfield/issues/26) 涉及 Esc 多触发了一次退出确认、Alt 光标和部分菜单坐标。当时的游戏按 Android 平台额外注册退出操作，改动输入类型不能自动移除它。验证时分开检查按键绑定、相对移动、光标显示和菜单坐标。宿主模拟只能验证桥接逻辑。
- **Windows 触屏与串流**。原生触摸抬起事件和鼠标位置事件交错时，共用指针状态可能导致 UI 长按不释放。相关环境、贡献来源和恢复条件见[触控策略](../ui/TOUCH_POINTER_REUSE_FIX.md)。
- **动作与相机**。动画状态回绕、骨骼姿态和布料不是同一个时钟。离线接缝连续不能证明客户端内的所有附属物连续。核对角色切换、打断、离场时的写入权与状态恢复。详见[姿态样本](../actions/SPECIAL_DASH_CONTINUOUS_ANIMATION.md)和 [EIEM 来源](../../native/modules/camera/eiem/UPSTREAM.md)。

## 模型与性能

[历史模型样本](../custom_model/research/INDEX.md)保留角色目录引用、资源交付和双端验证依据。性能测量需分开记录加载、逐帧计算、资源上传和日志 I/O。参考[历史测量边界](../../audit/bem15-performance-2026-10-25.md)。旧版记录不用于推断新版本实现或性能。
