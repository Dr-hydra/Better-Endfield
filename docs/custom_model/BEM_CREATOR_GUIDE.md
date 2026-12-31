# BEM 创作者指南

> **动手前请完整读到文末「阅读完毕」。** 前半篇教你生成模型包，后半篇说明如何保留玩家设置、验证两端效果和选择发布文件。只看到打包成功，还不能判断作品可以发布。
>
> **使用 AI 辅助制作时**，请让 AI 按顺序读完本篇和本次用到的专项文档，再修改工程或执行命令。若读取被截断，从上次读到的位置继续，直至读完最后的核对清单。只读目录、搜索结果或跳到末尾都会漏掉步骤。

BEM 是 Better Endfield Next 的模型替换格式。你可以从源 Mod、自己的建模工程或现有模型包开始。通常交给玩家的是一个 `.bem` 文件，自己保留可编辑工程和导出任务，方便以后更新。

**制作顺序**　[选路线](#1-选择制作方式) → [准备输入](#2-准备输入) → [保存导出任务](#3-保存导出任务) → [配置外观](#4-配置外观) → [校验和实测](#5-校验和实测) → [发布和更新](#6-发布和更新) → [交付前核对](#7-交付前核对)

## 1. 选择制作方式

| 你手里有 | 第一步 | 你会得到 |
| --- | --- | --- |
| EFMI 或 3DMigoto 源 Mod | 用 `inspect` 查入口和转换条件 | 可直接转换的来源，或需要补齐的映射清单 |
| 一个需要修改的 `.bem` | 用 `unpack` 解到新目录 | `project.json` 和可编辑的资源文件 |
| Blender 模型或自己的导出器 | 导出网格、权重、贴图绑定和目标资料 | 可交给 `pack` 的工程 |
| 几个包，想把它们的部件拼成新外观 | 用 Windows 独立工具包内的组合器 | 一个或多个新模型包 |
| 几个完整作品，只想让玩家一起下载 | 分别校验，再用 `bundle` | 保留每个独立作品的 ZIP 合集 |

### 工具和示例

- **Windows 独立工具包**　从 [Better Endfield 发布页](https://github.com/Dr-hydra/Better-Endfield/releases) 下载并完整解压 `BEM-Tools-<版本>-win-x64.zip`。双击 `BetterEndfieldNext.BemTools.exe`，把 `.bem` 拖进终端可查看包信息，拖入 `.bemproj.json` 可执行导出。无需另装 Python。
- **Windows 主程序**　在「角色外观 → 设置 → 模型工具」打开创作者工具终端。命令行程序位于 `tools/BemConverter/`。
- **其他环境**　在仓库根目录用 `python tools/CustomModel/bem_tool.py`。Android 创作工具使用 `bem-tools`，先运行 `bem-tools doctor`。手机上可转换目录和 ZIP 来源。玩家只需在应用里导入作品。
- **AI 助手**　工具包的 `skills/bem-creator/` 提供工作流程和参考文档。使用 Codex 时可将该目录放到 `~/.codex/skills/`，用 `$bem-creator` 调用。请一并提供输入、目标平台、预期效果和需要保留的选项。

本文介绍 BEM 1.0–1.6 的制作流程。以下命令从 Windows 工具目录运行。示例路径可自行替换，含空格时用双引号括起。

**要加物理骨链、灯光或事件？** 请读 [BEM 2.0 创作与装配](BEM_V2_AUTHORING.md)。这是开发分支的实验功能。已有模型可从副本升级，只改节点或事件也能做独立附加包。4.4.5 随附工具与开发版都可能显示 `1.7.6`，请检查下方第一条命令列出的格式是否含 `2.0`。

```powershell
.\BetterEndfieldNext.BemConverter.exe --version
.\BetterEndfieldNext.BemConverter.exe --help
```

**第一次使用可以先试随包工程。** 在可写的 Windows 工具目录运行以下两条命令。第一条生成 `dist/synthetic.bem`，第二条检查整个包，并在 `selection_plan` 里列出 Android 武器资源。示例只有三角形，目标和版本号都是虚构的，不能拿来替换游戏角色。

```powershell
.\BetterEndfieldNext.BemConverter.exe build examples/multi-resource/project/export.bemproj.json
.\BetterEndfieldNext.BemConverter.exe validate examples/multi-resource/project/dist/synthetic.bem --resource weapon --platform android-arm64 --report example-check.json
```

### BEM Studio

[BEM Studio](https://github.com/Dr-hydra/BEM-Studio) 是面向创作者的独立 Windows x64 工作台，适合检查成品、转换源 Mod 和配合 Blender 迭代模型。玩家可以直接在 Better Endfield 导入成品。

1. **下载与启动**　从 [BEM Studio 发布页](https://github.com/Dr-hydra/BEM-Studio/releases/latest) 选择安装版或便携版。便携版要完整解压，保留同级的 `runtime` 目录，再双击 `BEM Studio.exe`。
2. **检查已有作品**　打开作品所在文件夹作为工作区，在右侧选择 `.bem` 或单模型 ZIP。点击「校验模型包」查看报告，切换到「预览」检查贴图、白模、线框和外观选项。这一步无需登录。
3. **让 AI 参与制作**　在「设置 → 账号与供应商」登录 ChatGPT 或添加兼容 Responses API 的服务。输入 `/` 选择预装的 `bem-creator`，用 `@` 引用文件，说明目标角色或武器、目标平台和要保留的外观。可先用只读规划检查素材，再切换到协同制作或全托管。发送图片前请核对附件，图片会交给所选模型服务。
4. **在 Blender 中编辑**　使用本机 Blender，在「设置 → 运行环境」确认路径，再启动 MCP 会话。默认使用社区版。官方版需要单独允许本次 Blender 进程联网。两套插件共用本机 9876 端口，切换前请先退出原会话。
5. **回到游戏验收**　保留可编辑工程，校验新导出的 `.bem`，再在 Windows「角色外观」或 Android「第三方模型」导入。按目标平台检查动作、材质和不同形态，尤其是静态预览无法反映的效果。

输入框下方默认使用按需审批。自动审批可能产生额外模型费用。完全访问允许跨目录读写和联网，只对当前对话生效。详见 [Studio 使用指南](https://github.com/Dr-hydra/BEM-Studio/blob/main/docs/quickstart.md)。

## 2. 准备输入

### 从源 Mod 转换

```powershell
.\BetterEndfieldNext.BemConverter.exe inspect source.zip --report inspect.json
```

先读报告的 `entries`、`automation`、`conversion_ready` 和 `issues`。检查命令成功，表示工具完成了检查。对标准角色来源，看到 `conversion_ready: true` 后，可以试转默认外观。

```powershell
.\BetterEndfieldNext.BemConverter.exe convert source.zip -o model.bem --report convert.json
```

有多个入口时，用 `--ini "目录/mod.ini"` 指明压缩包内的准确路径。`--ini` 适用于 `inspect` 和无配方的直接 `convert`。多入口任务要反复构建时，请在配方的 `appearances[].ini` 固定入口，任务不会保存命令行的 `--ini`。需要映射骨骼、材质、贴图或按键状态时，先按[源 Mod 转换说明](BEM_SOURCE_MOD_CONVERSION.md)核对资料，再使用经过审阅的 `--recipe conversion.recipe.json`。源包中的脚本、任意 Shader 和原作者菜单不会自动变成 BEM 功能。保留原始输入，不运行来源不明的程序。

### 修改已有模型包

```powershell
.\BetterEndfieldNext.BemConverter.exe unpack original.bem -o editable
.\BetterEndfieldNext.BemConverter.exe pack editable/project.json -o model.bem --report pack.json
```

两条命令之间编辑 `editable/`。`unpack` 需要尚不存在的目录。`pack` 也接受直接传入该目录。旧包缺少版本基线时按第 3 节补齐。

| 工程内容 | 修改时注意 |
| --- | --- |
| `project.json` 的 `manifest` | 包名、目标、外观、材质等声明都在这里 |
| `project.json` 的 `payload_files` | 数组下标从 0 开始，对应清单引用的资源编号。调换顺序时必须同步修改引用 |
| `payloads/0000.bin` 等文件 | 保存顶点、索引、纹理等原始字节。解包不能还原 Blender 场景、源 INI 或 Shader |
| 可选的 `preview.png`、`ui/` | 供封面和自定义详情页使用，路径写在 `project.json` 顶层 |

资源文件使用工程内相对路径，避免绝对路径和 `..`。可编辑工程最多列出 16,384 个载荷，每个非空且不超过 512 MiB，解码后合计不超过 2 GiB。具体格式还受[格式规范第 11 节](BEM_FORMAT_SPEC.md)约束。

### 从 Blender 或其他建模软件导出

1. 安装工具包中的 `blender_addon/bem_exporter/`。在 BEM 面板选定带 `game` 版本信息的角色资料、角色 ID 和输出目录。提前填写固定的 Package ID，留空会让每次导出生成新 ID。`catalog/` 提供原模型的部件名称、骨骼和数据布局，建模参考由作者准备。
2. 给替换对象命名为 `BEM_C0`、`BEM_C1` 等，或设置 `bem_component_id`。按资料中的骨骼名绑定权重，确认有可用的 UV 层。默认替换用一个对象对应一个组件 ID，重复使用 ID 时，后导出的对象会覆盖前一个。
3. 在需要替换的 Blender 图像上用 `bem_original_name` 填写游戏原贴图名。每个对象最多一个材质槽，导出一个绘制段（draw）。原生部件（donor）提供骨骼和材质，插件只收录原生材质槽 0 中能匹配的贴图。BEM 沿用游戏的着色器。
4. 选择导出 BEM 工程，保留源建模文件和贴图，用第 3 节的 `build` 构建生成的任务。其他建模软件也可通过自己的导出器生成同样的 `project.json` 和 `payloads/`。

随包插件面向传统角色和已核实的 16/12/12 字节顶点流布局。特殊布局、静态武器和独立大招需要专门的工程。高级选项 JSON 只提供规则。导出后还要检查 `composable-options` 能力和每个绘制段的 `indices`，详见[格式规范第 6、7 节](BEM_FORMAT_SPEC.md)。

### 武器与大招工程（1.4）

需要独立替换大招形态、武器或静态配件时，先准备对应平台的原生资源图谱和目标说明。旧草稿可能缺少版本，请在自己的 `target-spec.json` 顶层补齐 `game`（值为第 3 节的三项基线）。生成器按它记录版本，输出一份目标资料和一份默认保留原样的起始工程。

```powershell
.\BetterEndfieldNext.BemConverter.exe target-profile graph.json --spec target-spec.json -o profile.json --project project.json
```

在 `target` 里填写角色或武器的 `kind` 和 `id`。用 `resources` 分开列出每个资源的路径、平台和细节层级（LOD）。组件按 `resource`、`renderer_path` 和 `renderer_kind` 绑定到本资源，骨骼和材质也从本资源取。静态模型使用 `static`，无需补假骨骼。多个资源可以共享几何字节，各自保留绑定。

**只有 `keep` 的工程在游戏里仍是原版。** 添加替换网格、绘制段和贴图映射，再打包验证。通用角色配方不能自动生成这些绑定。Windows 显式目标使用 LOD0，Android 按对应资源的实际 LOD 声明。两端不同就分配不同的资源 ID。真正决定平台的是 `resources[].platforms`，顶层 `target.platform` 保留 `windows-x64`。当前 Android 运行时仅在整个包都没有 Android 候选资源时才尝试 Windows 声明。已有部分 Android 资源时，其余资源不会逐项补齐。请为每个目标单独验证。详见 [1.4 多资源规范](BEM_V1_4_SPEC.md)。

### 组合现有作品

要混搭同一角色的多个外观，请使用 Windows 独立创作工具包里的组合器。管理器不再提供组合入口。整件武器和大招资源按整体选取。看报告的 `outputs`，有多个输出时要逐个确认。`draft` 只用于预览。组合器能保留的功能范围小于单包编辑，遇到不支持的形变、材质覆盖或 1.6 骨架时，请回到原工程处理。组合说明见独立工具包中的 `docs/BEM_COMPOSER_PC.md`。

## 3. 保存导出任务

`project.json` 描述**模型里有什么**，`export.bemproj.json` 记录**从哪里读取、用什么配置、导出到哪里**。如果已经有导出任务，直接修改并重新 `build` 即可。

```powershell
.\BetterEndfieldNext.BemConverter.exe new-project editable/project.json --mode pack --export-output model.bem -o export.bemproj.json
.\BetterEndfieldNext.BemConverter.exe build export.bemproj.json --report build.json
```

源 Mod 可用 `new-project source.zip --mode convert -o export.bemproj.json`，需要配方时加 `--recipe`。想把输入和引用的文件复制到可移动工程，可在空目录或新目录使用 `workspace init MyOutfit --source source.zip --mode convert`。两种方式都能生成导出任务。

下面是一个完整的任务文件示例。路径以任务文件为基准。更新已有作品时，换成原来的包 ID 和真实信息。

```json
{
  "schema": 1,
  "kind": "bem-export-task",
  "mode": "pack",
  "source": "editable/project.json",
  "output": "model.bem",
  "report": "reports/build.json",
  "package": {
    "id": "creator.my-outfit",
    "name": "我的外观",
    "author": "作者",
    "version": "1.0.0"
  }
}
```

- `package.id` 写入成品的 `package_id`，格式为 `[A-Za-z0-9][A-Za-z0-9_.-]{0,95}`。无配方直接 `convert` 每次会产生新 ID。要让玩家更新同一作品，请固定任务中的 ID。
- 在任务中通过 `recipe` 指定转换配方，通过 `deformations` 指定形变文件。`build` 从任务读取输出路径、配方和形变设置。`--report` 可单独指定报告路径。
- 创建任务还可用 `--name`、`--author`、`--package-id`、`--package-version` 和 `--deformations`。报告、输入、成品要使用不同的文件名。

### 游戏版本基线

区分三种版本。`package.version` 是作者的作品版本，BEM 1.x 描述文件所用功能，`game_baseline` 记录**制作时实际使用的游戏资料版本**。例如，以下写法表示对应的两端版本都还没打过热更。请按实际资料填写。

```json
{
  "game_baseline": {
    "windows-x64": "1.6.3",
    "android-arm64": "1.6.4",
    "hotfix": 0
  }
}
```

| 场景 | 在哪里填写 |
| --- | --- |
| 从工程 `pack` | 放在 `project.json` 的 `manifest` 内。命令行可用 `--game-baseline "windows-x64=1.6.3,android-arm64=1.6.4,hotfix=0"` 覆盖 |
| 从源 Mod `convert` | 默认使用匹配资料里的 `game`，缺失时用同一命令行参数指定 |
| 从任务 `build` | 可在 `.bemproj.json` 顶层写 `game_baseline`。省略时沿用工程或转换资料提供的值 |
| 直接使用无基线的旧包 | 运行时按当前版本处理，跳过历史修复。重新打包时需要提供基线 |

**组合器的例外。** 当前原生 `compose build` 生成的包可能没有 `game_baseline`。请用 `inspect` 回读成品。只有能确认组合后目标使用的资料时，才补写基线。不同来源的基线不能随意取其中一个。

即使只面向一个平台，也要写齐两端版本和共用的热更序号。`hotfix` 从 `0` 起，每次热更加 1。版本号按标签精确匹配，随意填一个能通过校验的值会影响历史修复。缺资料时先核实来源。

## 4. 配置外观

先决定玩家能改什么，再按所需功能准备字段。工具会根据内容选用能够表达它的格式，合并重复字节并重排引用。手写新功能时，核对 `manifest.required_capabilities` 和实际结构是否相符。下文 JSON 片段仅展示相关字段。

| 你想实现的效果 | 使用的结构 | 起始版本 |
| --- | --- | --- |
| 从几套完整造型中选择一套 | `appearances`，最多 64 套 | 1.0 |
| 单独切换衣服和配件，或保留原网格只换贴图 | `option_groups`、`component_rules` | 1.1 |
| 换色共用几何、场景与详情页骨骼异名、单张贴图超过 64 MiB | `texture_slots`、`bone_name_aliases` 或扩展资源预算 | 1.2 |
| 连续调节体型 | `parameters`、`mesh_deformations` | 1.3 |
| 让角色、大招和武器各自绑定原生资源 | `target.resources`、`renderer_kind` | 1.4 |
| 调整光泽、颜色，或让效果随时间变化 | 材质覆盖、材质滑条、`drivers` | 1.5 |
| 校准角色整体高度、增改骨骼、映射原版动作、调整原生道具挂点 | `target.skeletons`、`target.prop_offsets` | 1.6 |

**从 1.0 升级时先检查结构。** 下文 1.5 和 1.6 的设置按可组合工程编写。旧包的固定外观要映射到 `option_groups` 和 `component_rules`，用 `composable-options` 替换 `fixed-appearances`，并为每个绘制段提供 `indices`。工具能自动转换部分情形，但仅添加材质覆盖或道具偏移可能不会触发转换。详见[格式规范第 5–7 节](BEM_FORMAT_SPEC.md)。

### 组合选项

以「外套」和「外套颜色」为例。先定义外套组，再给颜色组设置 `available_when`。脱下外套时颜色组选项暂时不参与求值，穿回时恢复之前保存的颜色。

- 在每个允许的组合下，每个部件都要恰好命中一条规则，分别是保留原样 `keep`、隐藏 `hide` 或替换 `replace`。用 `selection_constraints` 排除不应出现的组合。
- `keep` 规则中的 `material_overrides` 用于原网格的贴图替换。确认原材质中的贴图名称唯一。只需换色时，可让同一绘制段引用不同的贴图槽候选。
- 每个绘制段有自己的索引引用和可选条件 `when`。几个部件由同一按键切换时，可让它们引用同一个选项组。把互斥的段合并到一起，会让本应隐藏的几何也显示出来。

### 形态滑条（1.3）

在建模软件中保留最终导出网格的顶点数量和顺序，包括 UV、法线接缝产生的重复顶点。Blender 插件会为每个三角形的三个角分别写入顶点，不能直接拿建模时的顶点序号套用。插件只复制形变 JSON，请把它引用的文件也按相对路径放到导出目录。

下面是一份可由任务的 `deformations` 字段引用的形变文件。`mesh: 0` 指成品里的第一个网格。

```json
{
  "schema": 1,
  "kind": "bem-position-morphs",
  "parameters": [
    {"id": "body", "name": "体型", "min": 0, "max": 1000, "neutral": 0, "default": 0, "step": 1}
  ],
  "mesh_deformations": [
    {"mesh": 0, "parameter": "body", "frames": [
      {"value": 0, "neutral": true},
      {"value": 1000, "target_positions": "body-target.json"}
    ]}
  ]
}
```

每个非中性帧选一种输入。`target_positions` 提供全部顶点的 XYZ 坐标，可用 JSON 或 Float32 二进制。`deltas` 提供 `[顶点序号, dx, dy, dz]` 列表。`efmi` 用于绑定[源 Mod 的 ShapeKey](BEM_SOURCE_MOD_CONVERSION.md)。各帧都相对原始网格，保持单位和坐标轴一致。

双向调节可写 `0`、`500`（中性）、`1000` 三帧。让身体、衣服和配饰共用同一个参数 ID 并分别写出形变。滑条只修改位置，请在两个端点和中间位置检查穿插与光照。如已安装 Python，在 Windows 工具目录运行 `python examples/body-slider/create_project.py --output slider-demo`，再用 `build slider-demo/export.bemproj.json` 生成三角形示例。

### 选项驱动形变（1.3 扩展）

戴上帽子时压低一簇头发，摘下时恢复原状。已有选项组 `hat` 和选项 `on` 时，可以在导出任务的 `deformations` 文件里这样写。示例只移动网格 0 的导出顶点 12，请替换为实际编号和位移。

```json
{
  "schema": 1,
  "kind": "bem-position-morphs",
  "mesh_deformations": [
    {
      "mesh": 0,
      "when": {"eq": ["hat", "on"]},
      "frames": [
        {"value": 0, "neutral": true},
        {"value": 1000, "deltas": [[12, 0, 0, -0.002]]}
      ]
    }
  ]
}
```

工具会写入 `option-morphs-v1`。通道省略 `value` 时命中后取 1000，在 `when` 旁写 `"value": 500` 就会取中间刻度。可用 `all`、`any`、`not` 组合条件。多件服装分别写通道，同时打开时位移叠加。只调整位置，需切换法线、UV 或拓扑时仍要保留对应网格。请用支持该能力的客户端测试。

### 材质和光泽滑条（1.5）

下例放在 `manifest.meshes[].draws[]` 的目标绘制段上。先确认原材质有对应属性。为固定属性声明 `material-overrides-v1`，为滑条声明 `body-parameters` 和 `material-parameter-bindings-v1`，并先在 `parameters` 定义 `gloss`。

```json
{
  "material_overrides": {
    "colors": {"_BaseColor": [0.08, 0.08, 0.08, 0.75]},
    "disable_keywords": ["_CLEARCOAT"]
  },
  "material_parameter_bindings": {
    "floats": {"_Smoothness": {"parameter": "gloss", "range": [0.15, 0.8]}}
  }
}
```

在多个绘制段引用 `gloss`，就能让同一滑条联动多个部位。属性名以 `_` 开头，关键字使用大写标识符。调试薄纱时，分别检查透明变体、`_Cutoff` 和深度写入。修改 Alpha 本身不保证透明。渲染队列和通道开关另需 `material-render-state-v1`，详见[格式规范第 12 节](BEM_FORMAT_SPEC.md)。

感谢 **@Saberverse** 为 BEM 1.5 格式、材质与关键字覆盖设计和 NPC 路径适配提供技术支持与审阅材料。

### 连续动效（1.5）

在 `manifest` 的 `drivers` 数组中添加控制器，声明 `dynamic-drivers-v1`。下例假设已有控制披风的形态参数 `cape_open` 和对应形变，开始播放后用两秒展开并保持末帧。

```json
{
  "drivers": [{
    "id": "unfold",
    "name": "展开披风",
    "waveform": "sawtooth",
    "playback": "once",
    "default_playing": false,
    "base_frequency": 0.5,
    "speed_multiplier": 1.0,
    "bindings": [
      {"type": "morph_parameter", "target": "cape_open", "range": [0.0, 1.0]}
    ]
  }]
}
```

- `loop` 循环播放，`once` 播放一次。在频率和倍速都为正时，一个周期为 `1 / (base_frequency × speed_multiplier)` 秒。`sawtooth` 和 `step` 的末帧在终点，`sine` 和 `pingpong` 回到起点，`jitter` 适合轻微抖动。
- `morph_parameter` 的范围用 0 到 1 的比例。手动滑条和动画同时改写同一批顶点可能导致闪烁，应分开它们影响的顶点。材质动效可用 `material_float`、`material_color` 或 `material_keyword`。
- 建议保留 `default_playing: false`，让玩家从悬浮窗控制播放、暂停、停止和倍速。动效和可选的 `sound` 都放进包里，音效与波形各自计时。无需分发 `.anim.json`。字段和播放规则见[第 13 节](BEM_FORMAT_SPEC.md)。
- 在 Android 上转码后，再检查控制器的播放与停止，确认音效仍对应原来的动效。

### 骨架、动作和道具（1.6）

角色整体离地或陷地时，先确认鞋底几何和站姿，再按 [1.6 规范第 6.1 节](BEM_V1_6_SPEC.md)校准目标骨架根节点的局部位置。保留原生源姿态，分别检查 World、UI 的蒙皮和挂点。

**从旧包迁移。** 本分支不再应用 1.5 旧包中的 `root_offset` 和 `visual_root_offset`，原有材质、滑条和动效仍按各自声明处理。需要保留整体位置时，先确认原节点和父坐标系，再把目标位置写入 1.6 的目标静止姿态。只改版本号不能完成迁移。

只需要移动道具时，用 `target.prop_offsets` 和 `prop-offsets-v1`，按场景、详情页各自的挂点测试。更改骨架时，为每个涉及蒙皮的资源提供完整层级、源和目标静止姿态，并核对每个网格的骨骼表和绑定姿态。新增骨骼要明确跟随哪个原生节点。动作中出现扭曲时，先核对路径、骨骼顺序和坐标系。详见 [1.6 骨架与道具规范](BEM_V1_6_SPEC.md)。

### 封面和自定义详情页（所有 1.x 版本）

两项均可省略。封面用不超过 8 MiB 的 PNG，网页目录根部放非空的 `index.html`。在 `project.json` 顶层与 `manifest` 同级填写 `preview`、`ui` 路径，或在打包时指定。命令行路径以当前工作目录为准，优先于工程路径。

```powershell
.\BetterEndfieldNext.BemConverter.exe pack editable/project.json -o model.bem --preview cover.png --ui panel/
.\BetterEndfieldNext.BemConverter.exe extract-assets model.bem -o review
```

`review` 应是新目录。封面属于整个包。Windows 按实际安装文件名提取展示资源，Android 按安装记录提取。两端管理器、Windows 游戏悬浮窗及 Android 11 及以上的游戏悬浮窗卡片模式都能打开[自定义详情页](BEM_WEB_UI.md)。两端游戏悬浮窗的作者页面可以控制当前模型已加载的动效，Android 简版仍用原生列表。请保留标准详情页中的全部设置。

## 5. 校验和实测

```powershell
.\BetterEndfieldNext.BemConverter.exe validate model.bem --report validate.json
```

| 要确认什么 | 看哪里 |
| --- | --- |
| 文件可读、资源引用和选择规则通过检查 | `validate` 的 `success` 和 `issues`。常规命令成功返回 0，失败返回 2 |
| 可组合外观有没有漏掉的状态 | 对照 `selection_space`、默认值和实际支持的组合。按资源查看 `selection_plan` 也会校验整包 |
| 游戏里确实显示正确 | `render_verified: false` 表示工具没有验证实机画面。导入和预览成功后仍要进游戏检查 |

**验收时保留正常校验。** 「关闭模型校验」和「强制应用模型修改」用于创作排查。前者可能在加载时临时限制部分越界的材质数值，后者改变提交失败时的处理。两者都不会修好源包。运行时可以保留原版部件、跳过部分有问题的替换，导入成功时也要看警告。

1. **导入。** Windows 在「角色外观」导入 BEM 或 ZIP，新包需手动启用。Android 可从第三方模型页导入，也可通过文件管理器打开或分享。新包默认启用，检查是否停用了冲突的包。
2. **对照。** 查看场景、角色详情和配队界面，切换外观和滑条，检查动作、阴影、材质与穿插。含独立武器或大招时，分别装备和触发。[模型预览](BEM_PREVIEW.md)可以播放本机游戏中匹配到的动作。物理和事件需进游戏确认。
3. **测更新。** 默认下次启动游戏生效。本开发分支支持游戏运行时增删和更新包。要实时观察，先打开「模型热切换」并重启游戏一次。在同一场景依次启用、更新、切换、移除，确认设置保留且原模型能恢复。
4. **分平台复查。** Android 的 1.x 传统角色场景通常没有原生 LOD0，需检查详情 LOD0 与场景 LOD1 的衔接。显式资源使用各自的绑定。2.0 另测不打开详情页直接进场。「分片上传」默认关闭。内存紧张时可开启以减小上传峰值，两种模式都保留原始贴图尺寸和 mip。

### 出现问题先查哪里

| 现象 | 先检查 |
| --- | --- |
| 校验通过，游戏里仍是原版 | 启用状态、选中外观、生效时间，组件是否全部为 `keep`，目标资源是否真的出场 |
| 更新游戏后某个部件消失 | 查看日志中的 donor、资源路径、骨骼和材质信息。可用[在场角色探针](MODEL_SCENE_PROBE.md)核对，再决定是否重新导出 |
| 手机上贴图异常 | 对法线图声明 `semantic: normal` 和真实的 `normal_encoding`，只存 XY 使用 `xy-unorm`，存 XYZ 使用 `xyz-unorm`。重新导入原包，检查转换提示 |
| 手机上预览与实机清晰度不同 | 查看原图、实际加载尺寸和 mip 层。此分支保留设备支持的原格式，不支持的 BC 优先转为 ASTC 4×4，必要时回退 RGBA32。保留原尺寸和全部 mip，重新压缩可能有细微差异 |
| 第一人称下头发没隐藏或衣服被裁掉 | 检查第一人称模块及相关顶点的骨骼权重，尤其是头部和身体共用的部分 |

更详细的日志、贴图、内存和局部回退说明见[运行时行为与兼容性](BEM_RUNTIME_COMPATIBILITY.md)。

## 6. 发布和更新

| 交付物 | 用途 | 如何检查 |
| --- | --- | --- |
| `model.bem` | 一个作品，包含全部外观和可选展示资源 | `validate model.bem` |
| `model.zip` | 一个作品，内部是 `manifest.json` 和 `payloads/` | `validate model.zip` |
| `collection.zip` | 多个各自独立的 `.bem` | `inspect collection.zip`，对照 `packages`、`partial` 和 `issues` |

```powershell
.\BetterEndfieldNext.BemConverter.exe pack-zip model.bem -o model.zip
.\BetterEndfieldNext.BemConverter.exe validate model.zip --report zip-check.json
.\BetterEndfieldNext.BemConverter.exe bundle first.bem second.bem -o collection.zip --report bundle.json
.\BetterEndfieldNext.BemConverter.exe inspect collection.zip --report collection-check.json
```

- **单模型 ZIP**　`pack-zip` 会把二进制包转换为标准布局并回读。手工整理时，根目录放 `manifest.json` 和从 `payloads/0000.bin` 连续编号的资源。封面和网页使用 `preview.png`、`ui/index.html`，清单内不填这两个编号。不要混放其他 `.bem`。详见[格式规范第 14 节](BEM_FORMAT_SPEC.md)。
- **多包合集**　`bundle` 逐包校验并按存储方式写入 ZIP。工具最多接受 256 个包，每个不超过 2 GiB，合计及 ZIP 均不超过 4 GiB。包 ID 忽略大小写后也要唯一。检查外部合集时，重复 ID 的成员会一起被跳过。两端均支持直接导入合集。另见 [Android 导入说明](ANDROID_BEM_ZIP_IMPORT.md)。
- **解包复查**　对单模型 ZIP 使用 `unpack` 得到可编辑工程，对合集使用同一命令得到有效的 `.bem` 文件。重新打包后应核对外观、绑定和资源内容，压缩字节可能变化。
- **更新作品**　保留 `package_id`、目标类型和 ID、外观、选项组、选项、参数与驱动器的稳定 ID。显示名称可以改。要单独保留为另一件作品时，使用新包 ID。

## 7. 交付前核对

- [ ] 已校验实际准备发布的文件。合集中的成员数量和清单相符。
- [ ] 已检查原版、默认外观、关键组合、滑条端点和更新后的选择。未实测的平台已明确标注。
- [ ] 已说明缺失功能、借用资源、影响外观的转换和已知问题。AI 辅助制作时，交付说明区分工具检查与实机结果。
- [ ] 已附作者与许可说明。分发包内没有不需要的源工程、游戏原始资源、调试日志或开发凭据。

**阅读完毕**
