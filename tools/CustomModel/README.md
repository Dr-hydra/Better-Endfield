# BEM 创作工具

[创作者指南](../../docs/custom_model/BEM_CREATOR_GUIDE.md) · [English](../../docs/custom_model/BEM_CREATOR_GUIDE.en.md) · [格式规范与接口](../../docs/custom_model/INDEX.md) · [转换指南](../../docs/custom_model/BEM_SOURCE_MOD_CONVERSION.md)

普通玩家可直接在管理器中导入成品。创作者可以使用 [BEM Studio](https://github.com/Dr-hydra/BEM-Studio/releases/latest) 或 [Releases](https://github.com/Dr-hydra/Better-Endfield/releases) 中的独立工具包。独立包的入口见[随包说明](TOOLCHAIN_README.md)。

## 选择入口

| 任务 | 入口 |
| --- | --- |
| 检查、转换、解包、打包、校验和管理工作区 | [bem_tool.py](bem_tool.py)，从仓库根目录用 `python tools/CustomModel/bem_tool.py --help` 查看本分支命令 |
| 编辑与导出 | [Blender 插件](blender_addon/README.md) · [示例工程](examples/README.md) |
| 使用 Android 命令行工具 | [Android 说明](android/README.md) |
| 检查模型、动画和材质预览 | [原生预览](NativePreview/README.md) · [场景协议](NativePreview/bem-scene.md) |
| 维护角色资料 | [资料解析器](../../docs/custom_model/CUSTOM_MODEL_NATIVE_PARSER.md) · [原生读取器](NativeAssetReader/README.md) · [开发工具](developer-tools/README.md) |
| 构建 Windows 创作者工具包 | [构建说明](../../docs/workspace/BUILDING.md#windows) · [打包脚本](../../scripts/BuildBemTools.ps1) |
| 验证改动 | [工作区测试](../../docs/workspace/TESTING.md)中的 `creator` 模块，按具体能力筛选 |

## 资料与证据

角色资料位于 [catalog](catalog/)。原始模型的部件身份、世界与详情的对应关系、来源纹理身份和可执行的转换规则分别核对。历史输入见[角色样本](../../docs/custom_model/research/INDEX.md)。资料中存在某个角色不能证明任意来源工程均可自动转换。

[旧运行时样本](../../research/custom-model/README.md)用于追溯历史数据。早期实验生成的中间文件不作为正式分发格式。打包时按[公开文件名映射](../../config/documents.json)读取文档，配套参考随工具链生成。
