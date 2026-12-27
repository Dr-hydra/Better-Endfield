# 已安装 BEM 包预览

在第三方模型页打开已安装包的「预览」。包可以处于停用状态，游戏无需启动。Windows 和 Android 各自在本机解析 BEM、可读模型和动作，使用同一套离线 WebGL 2 页面。Windows 使用 WebView2，Android 使用系统 WebView。

## 操作

- 按包声明的角色、武器、资源路径和 LOD 自动定位目标。单资源包直接打开，多个显式资源时可切换到包内其他模型，例如技能道具。
- 预览器跟随管理器的主题。切换主题保持镜头、动作和配置。鼠标拖动旋转，右键平移，滚轮缩放。手机单指旋转，双指平移或缩放。
- 匹配到骨架和动作时可播放、暂停、切换、循环、调速和拖动时间轴。动作较多时可搜索名称。没有可调设置时自动收起侧栏。
- 预览按当前外观、选项和形态参数求值。修改后点击「保存设置」才会写入安装配置。点击「还原已保存」重新读取配置。动作、镜头和贴图开关不写回包。生效时机遵循管理器的热切换设置。
- 两端管理器移除了组合器，临时显隐和配置诊断仅保留在 DSH 插件。BEM 包本身的换装选项和隐藏规则继续生效。

## 本地资源

按目标查找已配置的游戏目录和管理器的本地素材目录。Windows 使用安装目录下的 `models/assets`，缺失时也检查设置目录下的同名目录。Android 使用应用外部文件目录下的 `models/assets`，游戏目录限当前应用可读范围。两端都支持以下本地布局。

| 相对路径 | 用途 |
| --- | --- |
| `models/<目标 ID>.glb` 或 `<目标 ID>.glb` | 对应角色或武器的二进制 glTF 2.0 模型，可包含动画 |
| `assets/.../<资源名>.glb` | 包中明确声明的 prefab 相对路径，扩展名改为 glb |
| `clips/<目标 ID>/*.glb` | 独立骨骼动作文件 |
| `data/catalog-v8.json` | 本机已有的 Warfarin v8 模型、纹理和动作索引，配合原有的 models、textures、clips 和 data 目录 |

管理器不下载预览包。已有的本地旧资源仍可用于补齐缺失的原版部件。缺少原版模型时显示 BEM 自带的网格和贴图，纯贴图包可能没有可显示的网格。加密游戏归档不在本地读取器的支持范围内。Android 验证用的 ADB 和独立 APK 只用于开发。

## 实现和验证

- Windows 使用 `tools/BemPreview/BetterEndfieldNext.BemPreview.exe preview`，Android 使用安装器的 `previewNative`。每个会话只允许读取已登记的文件。模型、外部图片和动作按需打开，页面无法直接访问私有映射表或文件系统路径。
- BEM 1.6 可使用自带骨架和绑定矩阵。其他蒙皮包按渲染器与骨骼名匹配。匹配失败的网格静态显示。预览简化了材质、阴影、透明效果和动作重定向，未模拟完整游戏物理、技能特效或运行时驱动器。
- 支持 GPU 直传 BC7、ASTC 4×4、5×5、6×6 和软件降级。移动端场景导出预算 192 MiB，桌面按可用内存分配。窗口关闭时清理会话缓存，后台暂停渲染。
- 参阅[场景协议](../../tools/CustomModel/NativePreview/bem-scene.md)和[安卓独立验证](../../tools/CustomModel/NativePreview/android-lab/README.md)。原生回归使用 `python -B native/tests/bem_preview_cli_tests.py <BemPreview.exe>`，页面回归使用 `python -B native/tests/bem_preview_webgl_tests.py`。
