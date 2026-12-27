# BEM 预览开发资料

Windows 和 Android 共用 `native/modules/custom_model/bem_preview.cpp` 和 `resources/bem-preview`。正式入口位于管理器内的已安装模型页面。

- [使用方法与本地资源布局](../../../docs/custom_model/BEM_PREVIEW.md)
- [原生场景协议](bem-scene.md)
- [独立 Android 实机验证](android-lab/README.md)

原生导出器选定 BEM 目标后，在 `scene.local.model` 和 `scene.local.clips` 中传递可选的本地 GLB 引用。每个文件分配会话内的 `game-N.bin` 或 `motion-N.bin`，只有宿主能读取 `local-files.json` 中对应的根目录标记、相对路径、长度。页面只请求当前模型用到的贴图和所选动作。
