# Windows 串流触控的指针释放

## 方案来源

本修复的指针复用问题分析及现成方案依据来自
[orangetooth/endfield-touch-patch](https://github.com/orangetooth/endfield-touch-patch)，
具体参考其 [v3 原理说明](https://github.com/orangetooth/endfield-touch-patch/blob/55a4553a126da4efc29623d03f47e881e4f1fd0e/README.md#原理)
与同一提交的 `profiles.json`。该项目的第四处修改取消了通往统一指针复用路径的条件跳转，
用于避免后续鼠标位置事件清掉尚未处理的触摸抬起状态。


该策略参考上游的指针复用分析。项目只在运行时调整输入系统行为，不分发游戏二进制文件。

## 复现场景

Windows PC 版启用手机 UI，通过 iOS Moonlight / Sunshine 串流操作。
部分领奖、任务跳过等按钮会显示已经按下，却不正常释放或触发点击；
连续点按可能仍无效，而电脑鼠标能够操作。原生触控输入与鼠标位置事件混用时的
统一指针状态复用，是与该现象相符的原因；仅处理鼠标转触控的抬起重试不能覆盖这一层。

## Better 中的处理方式

使用 Unity 已有的 `InputSystemUIInputModule.pointerBehavior` 设置，
在手机 UI 启用期间选用 `UIPointerBehavior.AllPointersAsIs`。
鼠标与每根手指因此使用独立 UI 指针记录。
其语义见 [Unity 官方文档](https://docs.unity3d.com/Packages/com.unity.inputsystem@1.4/api/UnityEngine.InputSystem.UI.UIPointerBehavior.html)。

- 通过 Host 的元数据接口解析字段偏移、`AllPointersAsIs` 枚举值以及方法签名，不硬编码客户端 RVA。
- 在 `GetPointerStateIndexFor(InputControl, bool)` 原函数执行前应用策略。
  输入回调早于 `EventSystem.Update`，因此不能只在处理完 UI 的帧末设置。
- 同时覆盖 `Process()`，让已有 UI 实例及手机 UI 开关的恢复请求得到处理。
- 按实例保存原值，并用 GC handle 保持被保存对象的地址有效。
- 手机 UI 关闭后，在该实例下一次路由/处理输入时恢复原值；模块停止时释放所有保存状态。
  已被游戏改为其他值的设置不会被恢复流程覆盖。
- 元数据、对象保留或钩子注册失败时不强行设置指针策略，并记录原因。
- 仅接入 Windows 路径，不改变 Android 的 PC 布局实现。

该方案继续使用 Better 的手机 UI 开关和启动流程，不直接修改磁盘上的 `GameAssembly.dll`。

## 验证范围

问题报告者在游戏 1.6.3、Better Endfield Next 4.0.4 和 iOS Moonlight / Sunshine 组合下反馈整合版本有效。此反馈覆盖该环境。其他设备应核对单指按下后移出、多指交替、鼠标与触控混用、失焦和关闭手机布局后的指针恢复。

[指针策略实现](../../native/modules/ui/touch_pointer_policy.cpp) · [显示与输入说明](../modules/INTERFACE.md)

## 致谢

- 感谢 [@orangetooth](https://github.com/orangetooth) 在 [endfield-touch-patch](https://github.com/orangetooth/endfield-touch-patch) 项目中对 Unity 输入系统指针复用机制的深入逆向与原理解析。
- 感谢 [@yumi233](https://github.com/yumi233) 提交 [Issue #29](https://github.com/Dr-hydra/Better-Endfield/issues/29)，提供完整的复现与验证用例，并将该方案规范适配至 Better Endfield 运行时体系。
