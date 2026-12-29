# BEM 本地预览场景协议

`ExportBemPreview` 从当前外观、可用选项和参数求出有效操作。所有 BEM 二进制数据写完并关闭后，`CompleteLocalPreview(scene, output, gpu, checkpoint)` 接收可变场景。最后由导出器写入 `scene.json`。Windows 与 Android 共用这一流程。

## 目标与资源

保留 `scene.schema = 1`。扩展对象 `scene.bem.schema = 1`。读取旧场景时，缺少扩展字段就沿用静态显示。

| 字段 | 类型与语义 |
| --- | --- |
| `bem.kind`、`targetId`、`characterId` | 字符串。目标类型为 `character` 或 `weapon`。兼容字段 `characterId` 可能也是武器 ID，应先判断 `kind`。 |
| `worldResource`、`uiResource` | 传统角色包的两个精确 prefab 根名。显式资源包中为空字符串。 |
| `resourceId`、`resourceName`、`assetPath` | 传统包的有效根名、根名、空字符串。默认选 world，允许通过 `--resource` 传入精确 UI 根名。显式包为所选资源 ID、根名和完整 prefab 路径。原有 `scene.resource` 在传统包未指定资源时仍可为空。 |
| `platform`、`platforms`、`lod` | 顶层历史平台标记、当前资源声明的平台数组、LOD 数字。传统包未声明资源级 LOD 时取 null。显式资源根据 `platforms` 区分平台。`scene.resources[]` 保留 id、name、path 并附加 platforms、lod。 |
| `gameBaseline` | 源包提供时保留其游戏版本基线。 |
| `components[]` | 当前资源的全部有效目标，包含隐藏、保留和替换的组件。数字 ID 始终为包内全局编号，数组位置不能替代 ID。 |

每个组件含 `id`、`name`（原网格名）、`rendererPath`（相对 prefab 的准确路径）、`rendererKind`（`skinned` 或 `static`）、`originalIndexCount`、`resourceId`、`assetPath`、`platforms`、`lod`。`materials[]` 按原材质槽顺序，`boneNames[]` 按原骨骼顺序，`boneNameAliases[]` 保留包内的 `index/resource/name`。可选的 `slot`、`rendererName`、`rendererPathAliases`、`meshNameAliases` 仅在组件提供时附带。传统包没有路径的组件和显式资源根节点上的组件都可能有空路径，需结合 `assetPath` 区分。

## 有效操作与材质

- `operation = keep` 从游戏补入原版网格，按 `keepOverrides[]` 中的 `materialSlot`、`materialName`、`textureRefs` 应用覆盖。仅含保留操作时，允许 `scene.meshes` 在补齐前为空。
- `operation = hide` 跳过原网格。该组件仍可作为其他组件的骨骼或材质来源。
- `operation = replace` 以 `scene.meshes[].component` 对应的替换几何为准。每个替换 draw 的 `materialComponent` 是材质来源组件的全局 ID，`materialSlot`、`materialName` 必须与原材质槽一致。可选 `materialOverrides` 保存已求值的 floats、colors、vectors、enableKeywords、disableKeywords、renderQueue 和 shaderPasses。
- `textureRefs[]` 的每个数字都是 `scene.textures` 中的索引。已求值的空纹理槽不产生引用。按源材质槽和原贴图名 `originalName` 精确匹配。旧字段 `draw.textures` 只表示静态预览当前选中的底图。`texture.sourceFormat` 表示原始格式，交付给渲染器的格式以 `family` 和 `gpuCompressed` 为准。资源超出已有预算时 `blob` 可能为 null。

## 蒙皮与骨架

替换网格可含 `bemSkin`。静态网格没有此字段。各 blob 是当前会话目录中的相对文件名。

| 字段 | 数据布局 |
| --- | --- |
| `jointsBlob` | 每顶点 4 个小端 uint16，索引指向本网格的骨骼表。 |
| `weightsBlob` | 每顶点 4 个小端 float32。有效影响按游戏加载逻辑归一化并降序排列，剩余位置补零。 |
| `bones[]` | 按网格骨骼表排序，含 donor 全局 `component`、该组件中的 `index`、`name`、`worldAliases[]`、`uiAliases[]`。 |
| `palettes[]` | BEM 1.6 的资源级绑定。按 `resourceId` 选择，`bonePaths[]` 与 `bindposes[]` 同序。每个绑定矩阵为 16 个列主序数字。 |

`bem.skeletons[]` 每项含 `resourceId`、`rootPath`、`nodes[]`。节点按父在前的顺序保留 `path`、`parent`、`sourcePath`、`driver`、`driverSourcePath`、`sourceRest` 和 `targetRest`。无父或无源的对应路径与源姿态为 null。姿态统一为四元数 xyzw、平移 xyz、缩放 xyz 共 10 个数，已由 BEM 的 TRS 顺序转换。按资源选择 `propOffsets[]` 的 `resourceId`、`anchorPath`、`propName`、`translation`、`rotation`。`rootOffset` 为 null 或含 `path` 和 `translation` 的对象。

本地合并完成后，由合并器提供 `scene.skeleton` 与 `mesh.skin`，其中 `skin.bones[]` 是已解析的场景骨架节点下标。无法解析时保留静态几何。合并器应统一判断坐标空间，避免先旋转原始顶点再按游戏骨架蒙皮。

## 宿主输入

宿主从游戏提取角色模型，将缓存目录作为 `gameAssets` 传给原生导出器。`textureCache` 用于 BEM 贴图缓存。两条路径均由宿主决定。CLI 的 `--gpu` 与 Android 预览 JNI 允许最大 32 KiB 的能力参数。

原生导出器只登记 `models/<targetId>.glb`，对应 `scene.local.model.blob` 中的 `game-0.bin`。宿主用私有的 `local-files.json` 核对根目录、相对路径和文件长度。GLB 内嵌网格、贴图、骨架和动作。加载失败时保留 BEM 自带内容。
