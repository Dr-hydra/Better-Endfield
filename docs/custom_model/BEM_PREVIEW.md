# 已安装 BEM 包预览

在第三方模型页打开已安装包的「预览」。包可以处于停用状态，游戏无需启动。Windows 和 Android 各自在本机解析 BEM、可读模型和动作，使用同一套离线 WebGL 2 页面。Windows 使用 WebView2，Android 使用系统 WebView。

> **请完整读到文末「阅读完毕」。** 预览和游戏运行时使用不同的渲染与动画环境。

## 操作

- 按包声明的角色、武器、资源路径和 LOD 自动定位目标。单资源包直接打开，多个显式资源时可切换到包内其他模型，例如技能道具。
- 预览器跟随管理器的主题。切换主题保持镜头、动作和配置。鼠标拖动旋转，右键平移，滚轮缩放。手机单指旋转，双指平移或缩放。
- 匹配到骨架和动作时可播放、暂停、切换、循环、调速和拖动时间轴。动作较多时可搜索名称。没有可调设置时自动收起侧栏。
- 预览按当前外观、选项和形态参数求值。修改后点击「保存设置」才会写入安装配置。点击「还原已保存」重新读取配置。动作、镜头和贴图开关不写回包。生效时机遵循管理器的热切换设置。
- 两端管理器移除了组合器，临时显隐和配置诊断仅保留在 DSH 插件。BEM 包本身的换装选项和隐藏规则继续生效。

## 读取本机游戏

- Windows 从管理器设置中的游戏程序路径定位游戏目录。Android 从框架作用域读取包名，用游戏 APK 和对应的 `files/VFS` 提取角色。Android 首次提取需要授予管理器 Root 权限。
- 第一次预览角色时会在本机生成一份包含模型、贴图、骨架和动作的 GLB。后续可以复用该角色的缓存。原版模型不可用时仍能查看 BEM 自带内容，纯贴图包可能没有可显示的网格。
- 当 Windows 没有可用的游戏安装时，开发者也可通过 `BE_PREVIEW_ADB` 指定 ADB，使用 `BE_PREVIEW_SERIAL` 和 `BE_PREVIEW_PACKAGE` 指定设备及游戏包名。
- 使用 Windows 创作工具时，运行 `BetterEndfieldNext.BemTools.exe preview package.bem --game "D:\Arknights Endfield"`，打开终端显示的本机地址。预览需要 Node.js 18 或以上版本，提取角色还需要 .NET 10 运行时。工具中的调整不会写回原包。

## BEM 2.0 装配计划

带网格的作品可以预览外观与匹配的原生动作。预览使用包内骨骼路径和绑定姿态，包括超出原版骨槽表的新增骨骼。页面会标明需在游戏中确认的装配项。仅含计划的挂件、跨角色引用、事件和预编译资源不会在预览中执行。没有网格时请看提示，并确认选中的资源和平台。

## 实现和验证

- Windows 使用 `tools/BemPreview/BetterEndfieldNext.BemPreview.exe preview`，Android 使用安装器的 `previewNative`。每个会话只允许读取已登记的文件。原版模型只映射到当前会话的 `game-0.bin`，页面无法直接访问私有映射表或文件系统路径。
- BEM 1.6 和 2.0 可使用自带骨架和绑定矩阵。其他蒙皮包按渲染器与骨骼名匹配。匹配失败的网格静态显示。预览简化了材质、阴影、透明效果和动作重定向，未模拟完整游戏物理、技能特效或运行时驱动器。
- 支持 GPU 直传 BC7、ASTC 4×4、5×5、6×6 和软件降级。移动端场景导出预算 192 MiB，桌面按可用内存分配。窗口关闭时清理会话缓存，后台暂停渲染。
- 参阅[场景协议](../../tools/CustomModel/NativePreview/bem-scene.md)和[安卓独立验证](../../tools/CustomModel/NativePreview/android-lab/README.md)。原生回归使用 `python -B native/tests/bem_preview_cli_tests.py <BemPreview.exe>`，页面回归使用 `python -B native/tests/bem_preview_webgl_tests.py`。

**阅读完毕**
