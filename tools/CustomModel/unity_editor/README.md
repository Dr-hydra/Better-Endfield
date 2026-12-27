# BEM 2.0 可选 Unity Editor 导出器

**开发预览，不代表最终版本。字段与实现均可能调整。** 普通 BEM 作品无需安装 Unity。这个插件只在编辑器内运行，使用游戏已有的组件和求解器。它不把作者的 C# 脚本装进游戏。

## 安装与第一次导出

1. 在 Unity Package Manager 中选 **Add package from disk**，打开本目录的 `package.json`。也可把 `Editor` 目录复制到工程的 `Assets/BemExport/`。两种方式选一种。
2. 在层级面板选中一个自建空物体，给它的子节点加一个点光源。打开 **Tools → Better Endfield → BEM 2.0 Exporter**。
3. 选择「通用计划」和 World，将「父级挂点」填成目标模型内已有的相对路径，例如 `Root/Bip001/Bip001_Pelvis`。留空代表资源根。插件会把所选对象自身的名称接在挂点后面。
4. 填写角色 ID、稳定且唯一的 Package ID、作品名、作者与版本号。选择输出目录后，插件创建独立子目录。通用计划允许留空角色 ID，此时只导出计划和报告。
5. 需要直接打包时，选择「打包并验证 BEM」或「打包并验证 BEM 与 ZIP」，然后指定支持 BEM 2.0 的 `BetterEndfieldNext.BemConverter.exe`。取消选择工具仍会保留工程。

| 文件 | 用途 |
| --- | --- |
| `plan.json` | 可并入既有作品的纯通用计划。仅通用和混合模式输出 |
| `project.json` | 可由 BEM Tools 直接打包的独立工程。混合模式的预编译声明保存在这里 |
| `payloads/0000.ab` | 当前平台的自有 Prefab 归档。多个目标共用同一载荷编号 |
| `export-report.json` | 本次 Unity 版本与目标、未映射内容、归档源路径、依赖和构建失败原因。仅供作者排查 |
| `model.bem`、`model.zip` | 由可选的 CLI 步骤生成。对应检查结果见 `validation.json`、`validation-zip.json` |

## 通用计划

可以多选对象。选中的子树按父级局部坐标写入位置、XYZW 四元数、缩放和启用状态。Unity 长度单位按米处理。选择父节点时无需重复选择子节点。重名兄弟节点、名称中含 `/` 的节点会在报告中标出。

- **新增节点**会保留挂点以下的层级。目标已有同路径节点时，选择「按路径更新已有节点」来改写它的局部变换和启用状态。World 与 UI 分开查找。路径不同时分别导出再合并对应条目。
- **灯光、粒子和拖尾**支持新建点光源或聚光灯、已有粒子的自动播放和固定初始颜色及尺寸、已有拖尾的时间和首尾宽度。粒子发射器、拖尾和渲染器依赖目标已有组件。
- **渲染器**可映射开关、接收阴影、排序值、蒙皮离屏更新、同一导出树内的根骨和探针锚点。「导出材质数值」按槽写出 Shader 声明的浮点数、颜色与向量。请删除目标材质不使用的属性。网格、蒙皮权重、Shader 和贴图另由模型工程或预编译资源提供。
- **骨链预设**将选中的多节点直链交给本机原生物理模板。需要分叉时分别选择各条链的根。启用的 SphereCollider 与 CapsuleCollider 会转换为该组的碰撞体列表，替换模板的列表。胶囊按中心、半径、总高度与本地轴近似，需实机确认。关掉预设不会导出物理组。要看见摆动，应为链挂载可见物体或绑定网格。
- 检查报告的 `unmapped` 数组。每项按目标、路径、组件、字段说明原因，`*` 表示整个组件。无法映射的部分不影响其他可导出内容。

## 预编译与混合工程

**预编译 Prefab 替换整个目标根。** 它不自动挂到角色身上。应使用自己拥有且适配目标的完整 `.prefab` 资产。World、UI 可以选择两个资产或共用一个。插件用当前编辑器构建目标生成一个包含依赖的 AssetBundle，重复引用只写一次。Windows 64 位对应 `windows-x64`，Android 对应 `android-arm64`。插件不切换工程平台，也不安装平台模块。

混合模式还会从这些 Prefab 生成通用计划。「预编译优先级」默认为 0，非负值优先预编译，负值优先本机装配。父级挂点只作用于通用计划。单归档无法涵盖外部 AssetBundle 依赖或构建失败时，混合模式会保留可用的通用工程并写入 `bundle_error`。请检查通用计划是否能独立工作。

**预编译资源没有跨平台或跨版本兼容承诺。** 当前样本来自 Unity 2021.3.34f5。此插件在本地 2022.3.62f3 验证过 Windows 构建与同版本编辑器回读。该结果无法保证较旧或定制的游戏运行时能够加载，客户端脚本布局、Shader 变体、图形 API 和资源引用也需单独核实。未在本机验证 Android 归档或游戏内表现。分发前只打包有权分发的资源。

## 从命令行继续

从输出子目录运行，下面假定 BEM Tools 已在 PATH 中。

```powershell
BetterEndfieldNext.BemConverter.exe pack project.json -o model.bem
BetterEndfieldNext.BemConverter.exe validate model.bem --report validation.json
BetterEndfieldNext.BemConverter.exe pack-zip model.bem -o model.zip
BetterEndfieldNext.BemConverter.exe validate model.zip --report validation-zip.json
```

已有模型可在合并原计划和 `plan.json` 后执行 `upgrade old.bem -o new.bem --prefab-plan merged.json`。这个命令整体替换计划。预编译声明还需对应的二进制载荷，请用解包工程合并资源并更新 `payload` 编号。
