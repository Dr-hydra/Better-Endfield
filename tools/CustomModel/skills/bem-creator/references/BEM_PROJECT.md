# BEM 工程检查和补丁

> **AI 动手前请完整读到文末「阅读完毕」。** 遇到截断就从断点继续。先读明白 `validated` 的含义，避免把草稿当成可交付包。

**版本范围。** 本页的工程检查、补丁与回读助手用于 1.x。2.0 请直接使用明确支持该格式的官方 CLI，按 [2.0 创作与装配](BEM_V2_AUTHORING.md)执行 `inspect`、`unpack`、`pack` 和 `validate`。将旧模型升级到 2.0 之前，先保留可回退的 1.x 工程。

以下命令从 `bem-creator` 目录运行，使用 Python 3.10 或更高版本。用当前任务的绝对路径替换示例路径，输出用新名称。脚本接收用户明确选择的输入和 JSON 数据，不执行源包中的脚本。

## 1. 先选入口

| 输入与任务 | 命令 | 能确认什么 |
| --- | --- | --- |
| 现有单包或已解包工程 | `python scripts/bem_project.py audit input.bem` | 版本、包身份、两端资源、外观数量、材质和骨架概况 |
| 要查某个绑定或节点 | `python scripts/bem_project.py audit input.bem --deep --section nodes --limit 10` | 读取姿态和绑定载荷，按完整路径定位 |
| 给一个工程写补丁 | `python scripts/bem_project.py apply input.bem patch.json` | 先在临时目录试改。具备工具和版本基线时会完整打包和回读 |
| 一份下载含多个作品 | 用官方工具 `inspect collection.zip`，再 `unpack collection.zip -o members` | 核对所有成员和被拒原因，选出单个作品后再修改 |
| 源 Mod | 先用官方工具 `inspect SOURCE`，再读[源包处理手册](BEM_SOURCE_CONVERSION_PLAYBOOK.md)第 13 节 | 入口、资源和外观能否重建 |

`audit` 可直接读二进制包、单模型 ZIP、解包目录或含 `manifest` 与 `payload_files` 的工程 JSON。`.bemproj.json` 通常是构建任务，按其中的输入路径找实际工程。ZIP 或工程没有明确的容器版本时，`format_version` 可以为空。不要按名称猜测。旧式角色的 World 和 UI 资源键取实际值，显式多资源规格用 `target.resources[].id`。

`python scripts/bem_project.py doctor` 会报告解释器、转换器路径和版本。可用 `--cli` 传入受信任的转换器、`bem_tool.py` 或工具目录，也可设置 `BEM_CLI` 或 `BEM_REPO`。未指定时优先检查随附工具。独立安装可在 `SKILL.md` 同目录用 `.bem-cli.local` 保存一行受信任的转换器或 `bem_tool.py` 绝对路径，采用 UTF-8 编码。在此之后才查找 PATH。本机路径文件不要随 Skill 分发。只读清单及编辑已解包工程不要求安装转换器。解包、正式打包和回读依赖能处理目标版本的转换器。Windows 独立版也可配合 Python 使用。

## 2. 按证据取需要的行

```sh
python scripts/bem_project.py audit input.bem --section resources
python scripts/bem_project.py audit input.bem --section draws --find Cloth --limit 8
python scripts/bem_project.py audit input.bem --section draws --mesh 2 --offset 8
python scripts/bem_project.py audit input.bem --section rules --all --report rules.json
python scripts/bem_project.py audit input.bem --deep --section rig
```

- 默认 `summary` 只列概要。具体表在 `items` 中，`total` 统计筛选后的行数。每页默认 20 行，有 `next_offset` 时把它传给下一次的 `--offset`。`--all` 可一次列出余下全部行。`--report` 保存该次响应，终端仅显示摘要。报告也要用新路径。
- `resources`、`components`、`meshes`、`draws`、`textures` 用于区分接收部件、网格、绘制段和材质供体。`--mesh` 过滤网格或绘制段。`--component` 过滤部件或蒙皮表。
- `options`、`constraints`、`rules`、`parameters`、`deformations`、`drivers` 用来交叉核对默认值、选择条件和实际写入对象。`selection_space` 统计生效的选择组合。`selection_exact: false` 表示需要官方工具复核。条件可使多个保存值对应相同效果。
- `rig`、`nodes`、`palettes`、`props` 用于骨架与道具。`--resource` 按确切资源 ID 筛选资源、部件、绘制段或骨架相关表。第一次先省略资源筛选，从 `items` 中读取真实 ID。旧式角色的绘制段与部件可由两份资源共享。`--find` 仅搜索行内容，修改时要另用精确地址。
- `issues` 列出全部诊断，概要只显示前五条。`--deep` 会读取骨架姿态和绑定矩阵。只读审计的 `validated` 始终为 `false`。对最终包执行正式校验，不能靠元数据判断几何、贴图和实机动作是否正确。

## 3. 导出现有数据，再按需修改

```sh
python scripts/bem_project.py export input.bem --section materials -o materials.json
python scripts/bem_project.py export input.bem --section rig -o rig.json
```

省略 `--section` 时导出两类数据。导出物可直接作为 `apply` 的补丁，默认带原包 ID 和作品版本核对。先在原包上试改，未经编辑的导出应没有实际变更。要修改时，只保留必要字段和保护条件。文件较大时按资源或绘制段读取，避免整份矩阵进入对话。

- `materials` 包含已有绘制段覆盖、材质滑条、参数和动效驱动。选择器带原绘制段地址和材质身份。驱动音效只保留载荷引用。形变帧数据仍在原工程。
- `rig` 包含每份已有骨架的有序节点、源与目标静止姿态、组件骨骼路径和绑定矩阵，以及道具规则。导出的矩阵按行书写，脚本写回时转成列优先。历史位移不会导出为新设置。
- 导出文件引用原项目，不含模型缓冲、贴图、封面或网页。迁移到另一件作品前要逐项重新核对资源、路径、索引和坐标系。若只调整一个已有骨骼，直接使用局部补丁即可。

## 4. 一次补丁可以包含多类修改

```json
{
  "expect": {"package_id": "author.model", "version": "2.0"},
  "package": {"version": "2.1"},
  "draws": [
    {
      "match": {"material_component": 3, "material_slot": 0, "material_name": "Cloth"},
      "expect": 1,
      "material_overrides": {"floats": {"_Smoothness": 0.35}}
    }
  ]
}
```

示例中所有名称、属性、数值和编号都要换成已确认的数据。补丁字段按需填写。无关项保持原样。

| 顶层字段 | 如何使用 |
| --- | --- |
| `expect` | 可选的源包核对。按精确值匹配 `package_id`、`version`、`character_id`、`target_id`、`profile_id` 或 `game_baseline`，防止把同一补丁误用到另一个版本 |
| `package` | 只更新指定的 `package_id`、`name`、`version`、`author`、`source_model_author` 或 `description`。更新同一作品时保持包 ID |
| `game_baseline` | 传入真实的 `windows-x64`、`android-arm64`、`hotfix` 三项，或者仅使用命令行 `--game-baseline`。旧包无基线时运行时按当前处理，重新发包需另核对资料来源 |
| `draws`、`parameters`、`drivers` | 见[材质、滑条与驱动](BEM_MATERIALS.md)。单处修改也可直接传入 `material_overrides` 或 `material_parameter_bindings`，同时指定 `--draw 网格号 绘制段号` |
| `rig` | 见[1.6 骨架与挂点](BEM_RIG.md)。角色整体位置写入目标静止姿态，单独的持物问题用 `prop_offsets` |
| `migrate_legacy_root` | 仅用于明确替换旧包的历史位移。先读出 `legacy_placement`，核对每个资源的生效节点与父坐标系，按骨架手册提交完整目标位置。不能只靠旧位移数值推导骨架 |

工具会按需要把 1.0 的所有固定外观转成一组互斥选项，保存原默认值、每个部件操作和绘制段索引范围。应用新属性时再加对应能力。旧包里的既有驱动音效只按裸载荷 ID 引用。先在可编辑工程内确认该编号，重打包后编号可能因去重改变。

## 5. 先试改，再交付

```sh
python scripts/bem_project.py apply input.bem patch.json --dry-run
python scripts/bem_project.py apply input.bem patch.json -o edited.bem --report verified.json
python scripts/bem_project.py audit edited.bem --section draws --mesh 2
```

- 省略 `-o` 等同于试改。`-o edited.bem` 或 `-o edited.zip` 输出正式单包，`-o edited-project` 输出新工程目录。`--draft` 可跳过最后的打包，只能用于试改或可编辑工程。缺少基线或转换器时仍可检查现有工程并输出草稿。
- 看 `validated`、`format_version`、`readback` 和 `warnings`。正式校验包含打包、官方 `validate`、再次解包和按实际引用逐一比较清单、资源字节、封面与网页文件。编号可变化，未指定内容应保持。`validated: false` 的草稿没有做正式回读。`render_verified: false` 表示尚无实机画面证据。
- 参数错误、地址冲突或校验失败时命令返回非零，检查 `code`、`error` 和 `detail`。解决问题后从保留的原输入再做一次。`OUTPUT_EXISTS` 时选择新路径。`CLI_NOT_FOUND` 时检查可信工具路径。`BASELINE` 时核实基线，或暂存草稿。`CLI_FAILED` 时核对官方校验的首个具体问题。
- 回读后抽查修订部件和相邻未改部件，再检查两端的 World、UI、动作和来回切换。汇报时区分离线通过与实机确认。

**阅读完毕**
