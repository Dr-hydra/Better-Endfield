# 开屏、界面与输入

[模块导航](INDEX.md) · [显示增强](../ui/DISPLAY_PIPELINE.md) · [游戏内接口](../host/GAME_INTERFACES.md)

## 开屏角色

选择游戏原版开屏角色时，应用在游戏读取本地偏好前设置选择。它与登录场景中的自定义模型、动作替换和主题色是独立选项。切换原版角色后请完全重启游戏。相关入口见[开屏模块](../../native/modules/model/module.cpp)和 [Windows 偏好处理](../../native/modules/model/title_screen_preference.cpp)。

自定义角色使用基础资源提供的模型、坐姿链与可用动作。可以调整缩放、朝向、转正时间和各阶段速度。某个角色没有预期动作时，先核对当前平台的基础资源版本，再检查预设中是否有该角色对应的动画。角色数量与动作数量会随游戏更新变化。

## 界面与按键

| 需要调整的内容 | 操作与检查 |
| --- | --- |
| UID 或 HUD | 分别检查水印与界面显隐开关。还原后游戏自身已经关闭的面板不会被强行重新打开 |
| Windows 触屏布局 | 在界面增强中选择手机布局。需要用鼠标模拟触控时另开转换选项，默认切换键为 `Ctrl + Alt + T` |
| Windows 串流点按后按钮没有释放 | 对比原生触控和鼠标事件是否交错，参见[触控指针复用](../ui/TOUCH_POINTER_REUSE_FIX.md) |
| Android PC 布局 | 连接键鼠或手柄再切换，检查游戏光标显示、菜单点击、相对移动和退出按键。布局更改不改变账号平台 |
| Android 游戏面板 | 应用中的预览和实际注入游戏的面板分开检查。首次启用后重启游戏，参见[作用域排障](../../android/README.md#排障) |

## 维护要点

[界面模块](../../native/modules/ui/module.cpp)按能力处理输入布局、UID 与 HUD。启用和关闭时要同时检查现有界面对象和新创建的对象。切换焦点、进入菜单或退出触控转换时，应用应释放持有的接触状态。[触控输入](../../native/modules/ui/touch_input.cpp)与 [Android 鼠标适配](../../native/modules/ui/android_pc_mouse_runtime.inc)有各自的平台入口。

历史样本中，触控丢失与 Android 的 Esc 重复处理有不同成因。[版本研究摘要](../research/INDEX.md)保留了具体场景和验证方法。
