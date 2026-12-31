# BEM 预览开发资料

Windows 和 Android 共用 `native/modules/custom_model/bem_preview.cpp` 和 `resources/bem-preview`。正式入口位于管理器内的已安装模型页面。

- [使用方法与本地资源布局](../../../docs/custom_model/BEM_PREVIEW.md)
- [原生场景协议](bem-scene.md)
- [独立 Android 实机验证](android-lab/README.md)

原生导出器用 `scene.local.model.blob` 标识当前会话的 `game-0.bin`。宿主通过私有的 `local-files.json` 核对模型路径和长度。模型、贴图和全部动作内嵌在同一个 GLB，页面按需解析选中的动作。

## 游戏资源提取器

Windows 使用管理器保存的游戏目录，Android 应用使用独立 Mono 进程读取游戏 APK 与对应的 `files/VFS`。两端都从游戏中的角色界面模型导出网格、骨架、贴图和动作。Windows 使用 `bem_acl.exe` 采样 ACL 动作，Android 使用 `libbem_acl.so`。

在 Windows 上可单独运行 `BetterEndfield.NativePreview.exe --export-glb chr_0012_avywen --output-glb model.glb --game "D:\Arknights Endfield"`。

两个管理器都会传入可选参数 `--plan-cache <文件>`。文件保留清单标识、角色 ID 和各角色的相对资源名列表。不同平台或清单会重新生成，缓存不可写时仍可提取。单独使用 CLI 时可省略参数，直接测量首次提取。

提取器按更新层优先查找资源。已知索引未命中时继续搜索该层其他索引，再查基础层。清单读取按区间并行解码路径，只展开界面角色需要的依赖。遇到不支持的表布局会调用完整清单读取器。AnimeStudio 使用单一对象表，独立文件、贴图和动作可并行处理，GLB 索引及警告按源顺序写回。

## 导出回归测试

同一平台、游戏版本和角色分别用逐帧导出器与优化后的导出器生成 GLB，在本目录运行 `node test_glb.cjs before.glb after.glb`。测试使用预览页的 glTF 读取器和骨骼采样器，检查网格、蒙皮、PNG 解压数据、全部轨道和多个时间点的姿势。

比较多核和单核结果时，可在单次提取进程中设置 `DOTNET_PROCESSOR_COUNT=1`，另一次保留默认值。计时时分别记录无清单缓存、已缓存清单但尚无角色 GLB、直接命中 GLB 三种情况。第三种由管理器直接打开缓存，不会运行提取器。
