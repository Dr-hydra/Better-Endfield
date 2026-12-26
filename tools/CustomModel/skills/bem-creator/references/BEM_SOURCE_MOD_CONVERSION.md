# 将 EFMI 和 3DMigoto 模型 Mod 转为 BEM

> **动手前请完整读到文末「阅读完毕」。**
> AI 助手如遇分段显示，请从上次的末行继续读，直到看见结束标记再操作。前面的自动转换只检查默认造型，后面的配方、形态键和验收步骤决定其他外观与滑条能否保留。

准备好源 Mod 的副本、匹配的游戏资源资料，以及一个存放输出的空目录。先生成检查报告，再按结果选择转换路线。下文的「原生」指游戏本身提供的资源，`profile` 是记录网格、骨骼和材质对应关系的映射文件。

| 你手里的内容 | 建议先看 |
| --- | --- |
| 一个目录或压缩包，格式还不确定 | [检查输入](#2-检查输入)和[解读报告](#3-解读报告) |
| 普通角色的静态造型 | [选择转换路线](#1-选择转换路线)、[支持范围](#4-支持范围)和[角色资料](#5-身份与角色资料) |
| 自定义贴图、多套外观、ShapeKey | [源 DDS](#6-源-dds)、[转换配方](#7-转换配方)和[形态键绑定](#8-shapekey-绑定到-13-滑条) |
| 武器、独立大招、完整骨架 | [版本与目标](#1-选择转换路线) |
| 工具报错或导入后效果不同 | [错误对照](#9-常见转换错误)和[交付前核对](#交付前核对) |

## 1. 选择转换路线

**已经是 BEM 的文件**可以直接导入管理器。要修改包内容，请用 `unpack` 导出可编辑工程，再用 `pack` 打包。ZIP 可能是单包、合集或源 Mod，可用第 2 节的 `inspect` 区分。

**普通角色的 EFMI 或 3DMigoto 源包**可以先试 `convert`。转换器静态分析活动 INI 的条件和绘制声明，读取网格、贴图与已核实的原生资源信息。源包的热键、GUI、命令列表和 HLSL 不会在游戏里继续执行。只转换默认状态时，请明确说明覆盖范围。

**武器、大招和特殊骨架**需要先确认目标平台和资源身份，再建立工程。

| 要保留的内容 | 使用的格式与方法 |
| --- | --- |
| 固定外观，或按部件切换 | 1.0 可列出固定外观。1.1 起可用选项组和条件绘制。1.2 增加贴图槽、分资源骨骼别名和扩展布局 |
| 连续形态变化 | 1.3 的参数和位置增量，见第 8 节 |
| 多个 prefab、独立大招、静态武器 | 按 [1.4 制作流程](BEM_CREATOR_GUIDE.md#武器与大招工程14)取得每个平台的实际 prefab、LOD、接收器路径、骨骼和材质。用 `target-profile` 生成待核实的起点，再补齐替换数据。见 [1.4 规范](BEM_V1_4_SPEC.md) |
| 材质属性、时钟驱动 | 按[格式规范](BEM_FORMAT_SPEC.md)的 1.5 字段逐项映射。只有目标 Shader 提供相应属性时才能还原效果 |
| 自定义完整骨架、校准角色离地高度、原动画重定向、道具偏移 | 按 [1.6 规范](BEM_V1_6_SPEC.md)准备骨架与绑定姿势。仍需评估来源中的自定义动画逻辑 |

普通角色配方不能自动推导武器或大招的绑定。Windows 强锁 LOD0。Android 的场景模型通常从 LOD1 开始，旧角色包可用 UI LOD0 作为原始数据来源，显式资源按自身声明取值。两个平台都需单独核对。详情见[运行时行为与兼容性](BEM_RUNTIME_COMPATIBILITY.md)。

## 2. 检查输入

以下示例在 Windows 转换器所在目录运行，假设源文件为 `source.zip`。使用仓库源码时，在 `tools/CustomModel/` 下把 `.\BetterEndfieldNext.BemConverter.exe` 换成 `python bem_tool.py`。工具准备与可重复导出见[创作者指南](BEM_CREATOR_GUIDE.md)。

```powershell
.\BetterEndfieldNext.BemConverter.exe inspect source.zip --report inspect.json
```

- 已解压目录和 ZIP 都可读取。完整 Windows 工具包还可通过随附的 7-Zip 后端按需读取 RAR 和 7z。精简版缺少后端时，请提供目录或 ZIP。
- 每个源资源读取上限为 512 MiB。RAR 和 7z 后端还检查 4 GiB 总量与 8192 个条目。请使用无密码的完整压缩包，避免链接、越界路径和仅大小写不同的文件名。
- 检查器扫描各级目录的 `.ini`，跳过路径中以 `disabled` 开头或名为 `backup`、`backups` 的部分。若 `entries` 中有多个候选，请复制其中的完整相对路径，包括压缩包里的外层目录。自动路线后续的 `convert` 也要传同一个 `--ini`。

```powershell
.\BetterEndfieldNext.BemConverter.exe inspect source.zip --ini "character/mod.ini" --report selected.json
```

## 3. 解读报告

先看 `format`。`BEMv1.x`、`BEM-ZIP-PACKAGE` 和 `BEM-ZIP` 分别表示二进制包、单模型 ZIP 和合集。若为 `unknown` 或缺少 `automation`，先检查 `entries` 与 `issues`。`success=true` 只说明命令完成，自动转换还要看顶层的 `conversion_ready`。

| `automation.status` | 怎么判断 | 接下来做什么 |
| --- | --- | --- |
| `ready` | 标准 ComponentN 唯一匹配资料，默认造型通过结构检查 | 确认 `conversion_ready=true`，按下方命令导出，保留 `matching.warnings` |
| `standard_candidate` | 已识别为标准候选，匹配或准备阶段尚未通过 | 查看 `issues`，先排除入口、版本、缓冲区和资料问题 |
| `requires_mapping` | Hash/LOD，或有逐段贴图、合并骨架、16 位骨骼索引 | 按第 5、7 节准备有证据的映射与配方 |
| `manual_only` | 自定义 Shader、RabbitFX、ShapeKey 或混合入口 | 查看 `automation.reasons` 和 `features`，逐项确定表达方式。单独添加 `--deformations` 无法让此类型自动通过 |

仅对 `ready` 的源包执行以下命令。若只有一个入口，可以省略 `--ini`。

```powershell
.\BetterEndfieldNext.BemConverter.exe convert source.zip --ini "character/mod.ini" -o model.bem --report convert.json
.\BetterEndfieldNext.BemConverter.exe validate model.bem --report validate.json
```

自动转换会生成新的包 ID。准备长期更新时，请在配方或导出工程中固定 ID。新包需要 `game_baseline`，工具优先使用显式值，再查匹配资料中的 `game` 和工程已有值。若缺失，在 `convert` 或 `pack` 命令中加入 `--game-baseline "windows-x64=1.6.3,android-arm64=1.6.4,hotfix=0"`，请按实际制作资料替换示例值。缺少基线的旧包仍可读取，运行时按最新版本处理并跳过历史修复。

## 4. 支持范围

| 源特性 | 结果 | 原因 |
| --- | --- | --- |
| 标准 ComponentN 静态外观 | 自动 | 身份和布局能由角色资料证明 |
| Hash/LOD | 配方 | 需要核实的 profile 映射骨架和材质 |
| `ps-tN` 逐段贴图写入 | 配方 | 槽号与原生材质属性之间没有全角色通用的对应表 |
| 合并骨架、16 位骨骼索引 | 配方 | 需要核对骨骼分组和原生骨骼顺序 |
| RabbitFX（包括 Stable Textures） | 不支持自动 | 外部材质框架，不能假定与原生材质等价 |
| GlowFX、自定义 Shader、ShaderOverride/Regex | 审阅后可映射部分效果 | 1.5 可承载已有材质属性和关键字。外部 HLSL、特定像素算法仍需单独说明 |
| ShapeKey | 显式绑定 | 1.3 起可用位置形变，见第 8 节。滑条名称、范围和顶点映射由作者确认 |
| 热键切换的多套外观 | 自动路线只取默认状态 | 其余有效造型整理为固定外观或条件选项，逐项检查 |
| 额外 LOD | 按目标平台取舍 | 保留目标实际使用的模型、骨骼和材质，尤其是 Android 场景的 LOD1 |
| 动画 | 根据动作来源选择 | 游戏原动画可考虑 1.6 重定向。周期性材质或小幅形变可用 1.5 驱动。烘焙位置帧无法带动骨骼挂点或同步法线、切线和 UV |
| 雨雪等全局贴图 | 与原生一致时沿用 | 改写全局贴图会报 `GLOBAL_TEXTURE`，需与角色材质分开处理 |

标准 ComponentN 自动路线支持本地骨架、三路顶点流 `vb0/1/2`、与资料一致的布局、UINT16 或 UINT32 索引及零基顶点。`vb3` 如出现只允许复用 `vb0`。默认开关应可静态求值，固定贴图覆盖应能归结为单个 `this = Resource…`。

回调中仅有字面指令 `drawindexed = INDEX_COUNT, FIRST_INDEX, 0` 时保留原绘制。默认状态没有选中绘制时隐藏该部件。多个原生材质按游戏顺序重放。若回调在各段更换缓冲区、材质或贴图，需补充映射。

## 5. 身份与角色资料

1. **找入口。** ComponentN 入口形如 `TextureOverride_Component0` 或 `TextureOverride_EntryPoint_Component0`。带 `_LOD0` 等后缀的段可用于识别格式，自动匹配仍需要无 LOD 后缀的基础入口。Hash/LOD 入口形如 `TextureOverride_LOD0.abcdef12_123_0`。数字是包内标签，不能据此确定身体部位。
2. **核对角色。** 逐条读取入口 `hash`。所有基础入口必须共同命中 `catalog/` 中唯一一份已核实资料。若写了 `match_index_count`，核对该段的原始索引数。`match_first_index` 可省略或写 `0`。遇到版本差异，先比较资料和实际模型再修正。
3. **核对部件。** 查顶点布局、子网格和材质顺序。某些角色的场景和详情部件不同，不能仅凭同名共用一份映射。覆盖范围取决于随工具分发的资料版本。
4. **核对贴图。** 资料将触发哈希映射到原生 Texture 全名 `original_name`。即使两份 Mod 使用同一个触发哈希，作者替换的像素也可能不同。查看实际采样它的绘制段与材质属性。

资料包含身份、布局与证据。游戏更新后，维护者可用工具包中的 `developer-tools/` 重新采集资料。若缺少对应项，请保存入口、游戏版本和检查报告。

## 6. 源 DDS

| 类型 | 支持 |
| --- | --- |
| DX10 头 | BC1、BC3、BC4_UNORM、BC5_UNORM、BC7、RGBA8、BGRA8（自动换成 RGBA）、R8 |
| 旧式 FourCC | `DXT1`、`DXT5`、`ATI1`/`BC4U`、`ATI2`/`BC5U` |
| 未压缩（FourCC 为 0） | RGBA32、BGRA32 掩码、L8（映射为 R8） |
| 拒绝 | BC2/DXT3、BC6H、SNORM BC4/BC5、立方体/体积/数组贴图、带行填充的未压缩数据、BC 尺寸不是 4 的倍数 |

- sRGB 取自 DDS 头。旧式 FourCC 和旧式 RGBA 头按线性读取。文件名不能替代头部信息或证明材质用途。
- 源 DDS 宽高各不超过 32768，最多 16 层 mip。逐层计算出的总字节数必须与文件一致。部分错误会直接报告尺寸或字节数。
- 保留最高分辨率和已有 mip 链。遇到容量问题，先核对格式版本、实际字节数和同时启用的贴图。Android 法线贴图还需标清 `semantic` 与 `normal_encoding`，详见[创作者指南](BEM_CREATOR_GUIDE.md)。

## 7. 转换配方

需要多套造型或明确映射时，参考工具包的 `examples/conversion.recipe.json`。下例展示结构，使用前请替换目标身份和资料文件。配方内文件路径相对配方目录解析，`ini` 是源包内部的路径。

```json
{
  "schema": 1,
  "package": {"id": "creator.character.outfits", "name": "外观合集", "author": "作者名", "version": "1.0.0"},
  "target": {"character_id": "chr_0013_aglina", "world_resource": "chr_0013_aglina_postmodel",
    "ui_resource": "chr_0013_aglina_uimodel", "profile_id": "aglina.windows", "revision": "20260918"},
  "default_appearance_id": "default",
  "appearances": [{"id": "default", "name": "默认外观", "format": "hash-lod",
    "profile": "profiles/verified-native.json", "ini": "角色.ini"}]
}
```

| 字段 | 说明 |
| --- | --- |
| `package` | 包 ID、名称、作者、版本；更新已发布的包时保持 ID 不变 |
| `target` | 目标角色；所有外观必须一致，否则报 `APPEARANCE_TARGET` |
| `deformations` | 可选，1.3 形态配置路径 |
| `appearances[].format` | `auto`、`component-n`、`hash-lod`、`reviewed-draws`。`auto` 只识别入口格式，不能生成缺失的映射 |
| `appearances[].source` | 可选，从不同源组合外观（目标必须一致） |
| `appearances[].description` | 外观说明 |
| `preview` | 配方顶层可选字段，指向不超过 8 MiB 的包级 PNG 封面 |
| `ui` | 配方顶层可选字段，指向包含 `index.html` 的网页资源目录 |
| ComponentN | 可加 `source_profile`、`material_profile`；profile 需为替换部件提供 `v24_draws`（转换桥接用的绘制映射） |
| Hash/LOD | profile 必须是 `schema=2`、`verified=true` 且带证据，包含各部件的 `mesh_name`、`original_index_count`、`strides`、`attributes`、`bone_names`、`materials` 及蒙皮和材质规则 |
| `reviewed-draws` | `reviewed` 对象：`recipe`、`database`、`observations`、`native_textures`、`texture_dir`。只适用于维护者审阅过的特定源包，源 INI 或 Shader 改变后需要重新审阅 |

同包外观应使用一致的目标与制作基线。`verified=true` 需要真实映射证据。显式指定 `format` 只会选择读取器，无法补足缺失资料。

```powershell
.\BetterEndfieldNext.BemConverter.exe convert source.zip --recipe conversion.recipe.json -o model.bem --report convert.json
.\BetterEndfieldNext.BemConverter.exe validate model.bem --report validate.json
```

如果目标是独立资源，以下命令可从已有原生关系图和目标规格生成 1.4 资料和全 `keep` 工程。规格中的 `game` 需包含实际双端版本与热修订号。填入替换网格、贴图与规则后再打包。不要把空工程当作转换成品。

```powershell
.\BetterEndfieldNext.BemConverter.exe target-profile graph.json --spec target.json -o profile.json --project project.json
.\BetterEndfieldNext.BemConverter.exe pack project.json -o explicit.bem --report pack.json
.\BetterEndfieldNext.BemConverter.exe validate explicit.bem --platform windows-x64 --report windows.json
```

若声明了 Android 资源，用 `--platform android-arm64` 另存一份报告。`--resource` 可进一步指定资源 ID。平台筛选用于检查显式资源选择计划。

## 8. ShapeKey 绑定到 1.3 滑条

源包包含 ShapeKey 时，请先确认源键、目标网格、参数范围和顶点顺序，再把绑定写进形态配置。下面是 `mesh_deformations[].frames[]` 中的一个非中性帧，完整通道还需包含中性帧并覆盖参数两端。

```json
{"value": 1000, "efmi": {
  "source": "source-mod.zip", "ini": "character/mod.ini", "component": 0,
  "shape_key": 1, "vertex_order": "exported"
}}
```

- `source` 为源 Mod（目录、ZIP、RAR、7z）；`ini` 为声明它的 INI；`component` 选择 `Resource_ComponentN_*` 资源组；`shape_key` 是 `CommandListSetShapeKey` 前赋给 `$shapekey_id` 的整数。
- `vertex_order:"exported"` 是作者的声明：导出网格与源顶点一一对应。工具不会根据部件号、stride 或名称推测。
- 导出时复制或重排了顶点，需要额外提供 `vertex_map`：为每个 BEM 顶点指定一个源顶点 ID。不同 LOD 需要各自的映射。
- 工具读取 `ShapeKeyBatchConfigs`、`ShapeKeyVertexIds`、`ShapeKeyVertexOffsets`，只取选定形态键的记录，把 FP16 增量转为 Float32 写入 BEM。
- 参数的名称、范围和默认值由作者填写，工具不从源 GUI 推断。

把形态配置放进配方的 `deformations` 字段，或将 `--deformations body-morphs.json` 传给经核实的配方转换或可编辑工程的 `pack`。配置里的 `source` 与文件形式的 `vertex_map` 均相对形态配置文件解析。详见[形态滑条](BEM_CREATOR_GUIDE.md#形态滑条13)。

## 9. 常见转换错误

| 报错 | 含义 | 解决 |
| --- | --- | --- |
| `ENTRY_SELECTION` | 没有或有多个入口 INI | 检查解压层级，用 `--ini` 指定 |
| `ARCHIVE_FORMAT` / `ARCHIVE_READ` / `ARCHIVE_PASSWORD` / `ARCHIVE_LIMIT` / `ARCHIVE_BACKEND` | 压缩包格式错误、损坏、有密码、超限，或缺少 7-Zip | 提供完整无密码的包；使用完整的工具目录 |
| `CHARACTER_CATALOG` | 哈希没有命中角色资料，或命中多份 | 确认源 Mod 对应当前游戏版本；需要维护者补资料 |
| `CHARACTER_REVISION` | 哈希相同但声明的索引数与资料不符 | 比较入口、游戏批次和角色资料，确认来源后更新映射 |
| `NATIVE_LAYOUT_UNSUPPORTED` | 部件布局或多子网格暂不支持 | 走配方路线 |
| `SUBMESH_MAPPING` / `ENTRY_PROGRAM` / `STATIC_STATE` / `DRAW_STATE` / `VERTEX_LAYOUT` / `INDEX_FORMAT` | 非标准入口、无法静态求值的开关、非标准绘制、顶点布局或索引格式 | 需要专门映射或配方 |
| `TEXTURE_MAPPING` / `TEXTURE_STATE` | 贴图哈希未知，或覆盖语句不是单一 `this = Resource…` | 简化覆盖语句；未知贴图需要证据 |
| `GLOBAL_TEXTURE` | 源包改写了全局雨雪贴图 | 分离全局效果，记录没有保留的行为 |
| `COMPANION_INI` / `MIXED_ENTRY` / `MANUAL_ADAPTATION` | 多个活动 INI、混合入口、自定义 Shader、RabbitFX | 需要专门审阅 |
| `AUTO_MAPPING_PENDING` | 需要骨架和材质映射 | 使用核实的 profile 和 `--recipe` |
| `TARGET_PROFILE` | 配方缺少已验证的 profile 或 `v24_draws` | 补全 profile |
| `source INI/shader differs …; re-audit required` | 审阅过的源包内容变了 | 重新审阅 |
| `Legacy … differs` | 转换中间结果与 profile 不一致 | 核对 profile，与运行时版本无关 |
| `SHAPE_BINDING_REQUIRED` | 源包有 ShapeKey 但未绑定 | 按第 8 节绑定 |
| `DDS_FORMAT:` | 贴图格式不受支持 | 按第 6 节转换贴图 |
| `Bone index outside palette` / `Palette/draw limit exceeded` | 骨骼引用越界或超出作者工具的调色板、绘制预算 | 逐项排查有效骨骼引用，区分候选总数与每个网格同时生效的绘制数，避免截断 |
| `Draws must partition IB` / `DRAW_RANGE` | 绘制区间不完整、重叠或超过实际缓冲区 | 核对首索引、数量和索引宽度。需要重复绘制时按目标格式显式重放 |
| `game_baseline is required` | 新导出缺少制作基线 | 核对两端的原始版本与热修订号，按第 3 节填写 |

## 交付前核对

- [ ] 用 `validate` 重新读取最终文件，核对包 ID、格式版本、目标、默认造型和全部预期选项。
- [ ] 在转换记录中逐项说明遗漏或近似处理的功能，可用 `excluded_features` 和 `limitations`。记录仍未确认的材质、动画与平台。工具不会替作者补全这些说明。
- [ ] 分别在目标平台检查场景、详情、配队、武器或大招。在校验开启时测试切换和恢复。未实机验证时保留 `render_verified=false`，并告知接收者哪些情况尚未验证。

**阅读完毕**
