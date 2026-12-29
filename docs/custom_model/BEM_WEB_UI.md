# BEM 自定义详情页规范与 JavaScript SDK 参考

> **动手前请完整读到文末「阅读完毕」。** 页面能够打开只是第一步。请同时核对资源权限、控件可用性、请求失败与重新打开页面时的状态恢复。AI 辅助开发时，请按顺序分段续读到最后的发布清单，再编写页面或修改工程。

| 项目 | 适用范围 |
| --- | --- |
| 平台 | Better Endfield Next 的 WPF 管理器、Android 管理器、Windows 游戏悬浮窗和 Android 11 及以上的游戏悬浮窗 |
| 接口版本 | JavaScript SDK v1，`window.bem.version` 为数字 `1` |
| 适用对象 | BEM 模型包创作者、配套网页开发者 |
| 关联规范 | [BEM 格式规范](BEM_FORMAT_SPEC.md) · [运行时行为与兼容性](BEM_RUNTIME_COMPATIBILITY.md) · [创作者指南](BEM_CREATOR_GUIDE.md) |

自定义详情页是随模型包分发的可选网页。创作者可使用 HTML、CSS 和 JavaScript 编排控件、呈现模型选项，并通过 SDK 修改当前模型包的配置。页面导航、模型包启用开关和标准详情入口由宿主提供。Windows 和 Android 游戏悬浮窗可提供当前运行会话的动态驱动器。

本规范定义网页的安装布局、资源访问范围和 SDK 接口。SDK 版本与 BEM 容器版本独立。封面和网页均为全版本可选资源，无需增加 `required_capabilities` 条目。选项、参数和约束仍以模型包内的定义为准。

### 按开发步骤查阅

| 开发任务 | 需要确认的内容 |
| --- | --- |
| [把面板放进模型包](#1-文件组织与分发) | 工程中的路径、二进制包里的资源编号与 ZIP 里的文件名 |
| [让页面离线加载](#2-页面加载与资源访问) | 入口文件、相对路径、允许的资源类型和页面销毁时机 |
| [显示可用选项](#3-sdk-数据模型) | 控件定义、已保存值、当前可选值三者的区别 |
| [读取和写入配置](#4-接口参考) | 获取初始状态、订阅、联动提交和动效控制 |
| [处理频繁输入](#5-请求调度与交互) | 合并滑条请求、控制消息大小和超时 |
| [定位失败原因](#6-错误处理) | 恢复界面状态，决定何时重试 |
| [准备发布](#7-发布前检查) | 核对成品资源和标准详情页的行为 |

## 1. 文件组织与分发

### 1.1 创作工程

封面与网页可独立提供。可编辑工程在 `project.json` 顶层声明资源路径，与 `manifest`、`payload_files` 同级。转换配方同样在顶层声明资源路径。路径以对应 JSON 文件所在目录为基准。

| 工程字段 | 类型 | 内容 |
| --- | --- | --- |
| `preview` | 字符串，可选 | 单张 PNG 封面文件的路径，文件大小不超过 8 MiB |
| `ui` | 字符串，可选 | 网页资源目录的路径，该目录的根级须包含非空的 `index.html` |

工程资源放在工程目录内，使用相对路径。打包器将网页目录的内容写入包内，保留子目录层级。入口页引用的样式、脚本、字体及图像应全部置于网页目录内。网页目录中的文件随包公开分发，请排除开发凭据、构建缓存及不参与发布的源文件。

### 1.2 封装与校验

封面和网页属于整个包。单套外观或单个选项上不能声明 `preview`。以下三种写法使用不同的数据类型。

| 位置 | 封面 | 自定义详情页 |
| --- | --- | --- |
| 可编辑工程或转换配方顶层 | `preview` 为 PNG 路径字符串 | `ui` 为目录路径字符串 |
| 二进制包清单顶层 | `preview` 为整数载荷 ID | `ui` 为网页归档的整数载荷 ID |
| 单模型 ZIP 根目录 | `preview.png` | `ui/index.html` 及其依赖 |

二进制载荷 ID 由打包器管理，`0` 是有效 ID。在原生 ZIP 清单中省略这两个字段。以下命令从 Windows 工具包根目录运行。从仓库根目录操作时，可将 `.\BetterEndfieldNext.BemConverter.exe` 替换为 `python tools/CustomModel/bem_tool.py`。

```powershell
.\BetterEndfieldNext.BemConverter.exe pack project/project.json -o model.bem
.\BetterEndfieldNext.BemConverter.exe validate model.bem
```

也可在 `pack` 命令中通过 `--preview` 和 `--ui` 分别指定资源路径。命令行路径相对于当前工作目录解析，优先于对应的工程路径。

```powershell
.\BetterEndfieldNext.BemConverter.exe pack project/project.json -o model.bem --preview cover.png --ui panel/
.\BetterEndfieldNext.BemConverter.exe pack-zip model.bem -o model.zip
```

`pack-zip` 会自动转换展示资源的布局。两种容器的引用规则与容量限制见 [BEM 格式规范](BEM_FORMAT_SPEC.md) 第 3.1 节。

### 1.3 分发、安装与更新

发布时交付包含资源的单个模型包即可。创作者无需生成安装目录名、计算包 ID 后缀或另附解压目录。

Windows 模型管理服务在导入时按最终安装文件名提取资源。WPF 管理器与 Windows 游戏悬浮窗共用这份网页。Android 管理器将展示资源提取到对应安装记录的私有目录，旧记录可从已有包补提取。Android 11 及以上的游戏悬浮窗可嵌入管理器的卡片和详情页。网页由管理器进程中的系统 WebView 承载。Android 10、手动选择简版或嵌入失败时，悬浮窗使用原生列表。

卡片优先使用本地 `thumbnail.webp`，其次使用包内提取的 `preview.png`。未提供图像时，宿主使用角色头像、武器图标或文字占位。网页只能访问自身资源目录。如需在页面中使用封面，应将对应图像同时放入网页目录。

更新模型时应保持 `package_id` 稳定，并核对页面引用的选项组、选项、参数和驱动器 ID。重新导入会替换由安装器管理的旧资源，并保留用户在 WPF 中选择的本地封面。该封面存放在实际安装文件对应的资源目录下，文件名为 `thumbnail.webp`，不会写回模型包。WPF 刷新列表时会补提取缺失的包级封面与网页。直接覆盖同名文件时请通过导入操作更新已有资源。

检查二进制包内的资源时，可将其提取到尚不存在的目录。该命令仅提取封面与网页，不展开模型网格和贴图。

```powershell
.\BetterEndfieldNext.BemConverter.exe extract-assets model.bem -o review/
```

## 2. 页面加载与资源访问

### 2.1 加载条件与生命周期

Windows 端依赖支持按请求来源筛选资源的 WebView2 Runtime。Android 管理器使用系统 WebView。缺少相应运行时能力、入口文件或有效模型配置时，宿主使用标准详情页。

打开模型详情后，宿主优先加载自定义页，并在作者脚本执行前注入 `window.bem`。普通浏览器直接打开 `index.html` 时不提供此对象。页面可通过 `window.bem?.version === 1` 判断接口版本。

自定义页与标准页共享模型配置。切换到标准页、返回模型列表或隐藏悬浮窗时，当前网页实例会销毁。重新进入自定义页时，页面应重新读取配置并建立订阅。页面内存中的临时值和未提交的编辑不会跨实例保留。

SDK 在页面创建后 5 秒内未完成初始化、外部脚本文件加载失败或脚本触发未捕获的错误事件时，宿主会回退至标准页。异步请求失败应由页面自行处理，详见第 6 节。

### 2.2 文件格式

页面及文本资源应采用 UTF-8 编码。入口文件名固定为 `index.html`。引用资源时应使用相对路径，如 `./styles/main.css` 或 `./images/dial.webp`。扩展名须使用小写。

| 类型 | 支持的文件或引用方式 |
| --- | --- |
| 页面 | `index.html` |
| 脚本 | `.js`、`.mjs`、内联脚本、ES 模块 |
| 样式 | `.css`、内联样式 |
| 图像 | `.png`、`.jpg`、`.jpeg`、`.webp`、`.avif`、`.gif`、`.svg`，以及 `data:`、`blob:` 图像 URL |
| 字体 | `.woff2`、`.woff`、`.ttf`、`.otf`，以及 `data:` 字体 URL |

使用前端构建工具时，应将资源基路径设为相对路径，将框架和第三方依赖一并构建到 `ui/` 内。页面不得依赖开发服务器、外部 CDN 或运行时动态编译脚本。需要读取的静态数据可编译为 JavaScript 模块。

页面的可用尺寸受手机横竖屏、窗口大小、系统显示比例和悬浮窗缩放设置影响。建议按可用视口宽度布局，并为超出视口的内容提供纵向滚动。

### 2.3 权限范围

自定义页在仅允许脚本执行的沙箱 iframe 中运行。以下限制适用于页面及其依赖。

- 资源服务仅提供当前页面目录内受支持的文件。不得跨目录访问其他模型包、模型本体、配置文件或本地磁盘路径。资源路径不得经过符号链接、目录联接等重解析点。
- 不支持外部网络资源、嵌套页面、弹窗、表单提交或顶层导航。`fetch`、`XMLHttpRequest` 和 `WebSocket` 不可用，包括通过 `fetch` 读取本地 JSON 文件。
- 页面不得依赖持久化浏览器存储、剪贴板、摄像头或麦克风权限。
- SDK 仅绑定当前模型包。页面无权启用或禁用模型包、操作其他模型包、修改全局设置或直接调用原生宿主接口。宿主内部消息格式不属于公开 API。

## 3. SDK 数据模型

以下 TypeScript 声明用于描述 JavaScript 接口。所有 ID 均为字符串，调用时须使用模型定义中的 ID，不得以显示名称或数组下标替代。

### 3.1 模型信息与控件定义

```ts
interface ModelInfo {
  name: string;
  author: string;
  version: string;
  targetId: string;
  formatVersion?: string;
  targetKind?: "character" | "weapon" | "npc" | "enemy" | "effect" | "scene" | "object";
  platform?: "windows-x64" | "android-arm64";
  requiredCapabilities?: string[];
  hostCapabilities?: {
    options: boolean;
    parameters: boolean;
    liveDrivers: boolean;
  };
}

interface OptionGroup {
  id: string;
  name: string;
  choices: Array<{ id: string; name: string }>;
}

interface Parameter {
  id: string;
  name: string;
  min: number;
  max: number;
  step: number;
  default: number;
  neutral: number;
}

interface ModelSchema {
  groups: OptionGroup[];
  parameters: Parameter[];
}
```

**区分三个版本号。** `window.bem.version` 是 SDK 接口版本，当前为数字 `1`。`ModelInfo.version` 是作者填写的作品版本，例如 `0.4.1`。`formatVersion` 是加载的 BEM 格式版本，例如 `"1.6"` 或 `"2.0"`。

| `getInfo()` 字段 | 含义 |
| --- | --- |
| `targetKind`、`targetId` | 当前作品的目标类别和标识。跨角色取材时，返回接收修改的角色或资源，来源角色不会成为可编辑对象 |
| `platform` | 打开网页的宿主平台。作品也可以同时支持另一平台 |
| `requiredCapabilities` | 清单 `required_capabilities` 声明的能力名称。未声明或旧安装记录无法读取时返回空数组。此列表不反映物理求解器、材质或借用资源的实际加载结果 |
| `hostCapabilities.options`、`hostCapabilities.parameters` | 当前宿主是否提供选项和参数写入接口。实际控件定义由 `getSchema()` 提供，可用性由 `getState()` 提供 |
| `hostCapabilities.liveDrivers` | Windows 游戏悬浮窗及 Android 11 及以上的游戏悬浮窗卡片模式可返回 `true`。还需用 `getDrivers()` 核对本次会话中可以控制的驱动器 |

从 `formatVersion` 起的五个字段是 2.0 开发版对 SDK v1 的只读补充，旧版宿主可能不返回这些字段。网页应逐项判断字段是否存在。兼容旧版时，仍可通过 `getSchema()`、`getState()` 和 `getDrivers()` 决定显示哪些控件。预览阶段的字段和实现可能调整。

`ModelSchema` 包含所有控件定义，包括当前不可用的选项组和参数。固定外观布局（包括保留该布局的 2.0 作品）映射为一个 ID 为 `appearance` 的选项组。仅由 [Prefab 计划](BEM_V2_AUTHORING.md) 组成的独立作品也可以声明 `option_groups`。没有外观和选项时，`groups` 为 `[]`，`options` 为 `{}`，无需添加占位外观。跨角色借用和物理配置仍由计划描述，网页只能提交当前作品已定义的选项和参数。

参数采用 BEM 整数刻度。`min` 和 `max` 为闭区间边界，`step` 为刻度间隔。合法值 `v` 应满足 `min ≤ v ≤ max` 且 `(v - min) % step === 0`。`default` 表示恢复默认配置时使用的值，`neutral` 表示参数不可用时参与模型求值的中性值。

### 3.2 配置与运行状态

```ts
interface Driver {
  id: string;
  name: string;
  state: 0 | 1 | 2 | 3;
  speed: number;
}

interface ModelState {
  enabled: boolean;
  options: Record<string, string>;
  parameters: Record<string, number>;
  availableGroups: string[];
  availableParameters: string[];
  availableChoices: Record<string, string[]>;
  drivers: Driver[];
}

interface ModelPatch {
  options?: Record<string, string>;
  parameters?: Record<string, number>;
}
```

| `ModelState` 字段 | 定义 |
| --- | --- |
| `enabled` | 当前模型包的启用状态，只读 |
| `options` | 按选项组 ID 索引的已保存选项 ID，包含暂时不可用的组 |
| `parameters` | 按参数 ID 索引的已保存整数刻度，包含暂时不可用的参数 |
| `availableGroups` | 当前满足可用条件的选项组 ID |
| `availableParameters` | 当前满足可用条件的参数 ID |
| `availableChoices` | 按组 ID 索引的可选项 ID 列表，表示在当前配置上单独修改该组时允许选择的值 |
| `drivers` | 运行时为当前模型包提供的驱动器列表。无可控制的驱动器时为空数组 |

### 3.3 可用性与约束

宿主根据 `available_when` 和模型选择约束重新计算可用性。标准详情页隐藏不可用的选项组和参数，并禁用可用组内不满足组合约束的选项。自定义页可自行决定控件的呈现方式，提交的配置仍须通过相同的约束校验。

**已保存的值与当前参与模型求值的值可能不同。** 选项组不可用时，其已保存选项保留，该组不提供有效选项值。参数不可用时，运行时使用 `neutral`，`parameters` 仍返回原先保存的刻度。控件重新可用时，页面应按最新快照恢复显示。

页面应依据 `availableGroups` 和 `availableParameters` 判断控件是否可用，并依据 `availableChoices` 判断单个选项是否可选。不得仅通过 `options` 或 `parameters` 中是否存在对应键来判断可用性。

## 4. 接口参考

建议按以下顺序接入。

1. 页面加载后检查 `window.bem?.version`，读取 `getInfo()` 和 `getSchema()`。
2. 用 `onChange` 订阅状态，再调用 `getState()` 获取初始快照。按同一份快照更新选项、参数和可用性。
3. 用户提交时，单个字段调用相应写入方法，多个关联字段用一次 `apply`。失败时重新读取状态并显示可恢复的错误。
4. 离开页面时取消订阅。下次打开重新执行初始化。

所有公开成员均位于 `window.bem`。`bem.version` 为只读数字。下表中的方法签名省略 `bem.` 前缀。读取接口返回当前页面所持有的最新快照副本，直接修改返回对象不会写入配置。

### 4.1 查询与订阅

| 方法签名 | 说明 |
| --- | --- |
| `getInfo(): Promise<ModelInfo>` | 读取模型包信息 |
| `getSchema(): Promise<ModelSchema>` | 读取选项组、选项及参数定义 |
| `getState(): Promise<ModelState>` | 读取已保存配置、可用性和运行状态 |
| `onChange(fn: (state: ModelState) => void): () => void` | 注册状态变化回调，同步返回取消订阅函数 |
| `getDrivers(): Promise<Driver[]>` | 读取当前状态中的驱动器列表 |

页面初始化时应调用 `getState()` 获取初始值。`onChange` 提供完整状态快照，不保证在注册时立即触发。单次编辑可能同时改变多个控件的可用性，因此回调应依据同一份快照更新相关控件。组件卸载时应调用取消订阅函数。

### 4.2 配置写入

| 方法签名 | 说明 |
| --- | --- |
| `setOption(groupId: string, choiceId: string): Promise<void>` | 修改指定组的选项。对 BEM 1.0 外观使用 `appearance` 作为组 ID |
| `setParameter(id: string, ticks: number): Promise<void>` | 修改一个参数。`ticks` 须符合第 3.1 节的整数刻度要求 |
| `apply(patch: ModelPatch): Promise<void>` | 在一次配置事务中提交多项修改 |
| `reset(): Promise<void>` | 将全部选项和参数恢复为作者默认值，包括当前隐藏的控件。保留模型包启用状态 |

`apply` 仅接受 `options` 和 `parameters` 字段，至少须指定一项修改。未指定的配置保留原有保存值。宿主基于最新配置合并修改，按**提交后的最终组合**校验全部变更。一次提交可以同时启用上游选项并设置由此变为可用的下游控件。

若任一修改包含未知 ID、非法组合、超出范围或不符合步长的刻度，或目标控件在最终组合中仍不可用，宿主将拒绝整次提交。需要保证多项修改同时成功或同时失败时，应使用一次 `apply` 调用。连续调用多个单项写入方法会产生独立事务。

配置写入方法的 Promise 成功完成表示配置已保存。游戏内的实际生效时间仍取决于热切换设置、运行时接收结果及资源加载进度。`enabled` 不能用于判断模型资源是否已加载完成。

### 4.3 动态驱动器

游戏悬浮窗只向当前运行时实际加载的模型包提供对应的驱动器。切换模型时，旧页面的命令不能操作新模型中的同名驱动器。Android 设置里的悬浮窗预览只读，不发送游戏指令。

WPF 和 Android 独立管理器只编辑已保存的模型配置。两者的 `getDrivers()` 以及状态中的 `drivers` 均返回空数组，调用驱动器控制方法时 Promise 以 `Unknown driver` 拒绝。建议仅在驱动器列表非空时显示播放控件。

| 方法签名 | 说明 |
| --- | --- |
| `play(id: string): Promise<void>` | 启动、继续播放或重新播放已结束的驱动器 |
| `pause(id: string): Promise<void>` | 暂停正在播放的驱动器。其他状态下调用将被拒绝 |
| `stop(id: string): Promise<void>` | 停止驱动器并释放其保持的姿态 |
| `setSpeed(id: string, speed: number): Promise<void>` | 设置播放速度。`speed` 为 250 至 4000 的整数，1000 表示 1 倍速 |

| `Driver.state` | 状态 | 姿态行为 |
| --- | --- | --- |
| `0` | 已停止 | 释放驱动姿态 |
| `1` | 播放中 | 按当前速度更新 |
| `2` | 已暂停 | 保持暂停时的姿态 |
| `3` | 已结束 | 保持单次播放的末帧姿态 |

驱动器控制仅作用于当前运行会话，不修改包内默认播放设置。方法成功完成表示控制指令已提交。页面应通过 `onChange` 或 `getDrivers()` 获取后续状态，避免将提交成功直接解释为动效已播放完毕。

## 5. 请求调度与交互

以下数值为 SDK v1 的请求处理限制。写入配置和控制驱动器共用同一队列。

| 项目 | 限制 |
| --- | --- |
| 分发间隔 | 相邻两次请求至少间隔 50 毫秒 |
| 等待队列 | 最多 16 条待分发请求 |
| 单条请求 | 序列化后的完整消息最多 65,536 个 UTF-16 代码单元，包含协议字段 |
| 请求超时 | SDK 发出请求后 10 秒 |

对于旋钮、滑条及其他连续输入控件，建议在拖动期间仅更新页面预览，在操作结束时提交最终值。需要实时提交时，应合并同一控件尚未发出的修改。多个参数随同一次操作变化时，宜使用 `apply` 提交。

## 6. 错误处理

异步方法失败时，调用方应处理 Promise 拒绝，并根据当前状态恢复控件。下表列出 SDK v1 的常见错误消息。错误消息用于诊断，不应作为跨版本稳定的错误码。

| 错误消息 | 含义与处理建议 |
| --- | --- |
| `Inactive panel` | 页面已隐藏、模型已切换或当前会话已失效。终止旧页面的待处理操作 |
| `Invalid selection or save failed` | 配置未通过校验或写入失败。重新读取状态，检查 ID、可用性、约束、刻度和文件写入条件 |
| `Pending settings error` | 标准页存在待处理的保存错误。应先在标准页重试或撤销该次修改 |
| `Unknown driver` | 当前模型没有指定的运行时驱动器。重新读取驱动器列表 |
| `Invalid driver command` | 当前驱动器状态不支持该操作。根据最新状态更新操作控件 |
| `Invalid speed` | 速度不符合整数或范围要求 |
| `Busy` | 等待队列已满。合并尚未发出的修改并降低提交频率 |
| `Request too large` | 请求超过消息长度限制。仅提交发生变化的字段 |
| `Invalid request` | 请求无法按接口约定传递。检查字段类型与数据结构 |
| `Request timed out` | SDK 未在规定时间内收到确认。操作结果尚未确定，应先核对后续状态，再决定是否重试 |

## 7. 发布前检查

- 从发布包提取资源并核对目录结构，确认相对路径、文件扩展名和文本编码符合第 1、2 节要求。
- 在目标管理器或悬浮窗中验证首次加载、标准页切换、重新打开及窗口缩放或横竖屏布局。确认自定义页不可用时仍可使用标准页完成配置。
- 逐项确认上游选项变化后，下游选项组、候选项和参数的可用性与标准页一致。检查隐藏控件重新出现时能否恢复保存值。
- 验证批量修改的成功与拒绝路径，确认失败后页面显示与已保存状态一致。
- 对包含动态驱动器的模型，分别验证驱动器列表为空、播放、暂停、结束及停止时的交互行为。
- 兼容旧版 SDK v1 宿主时，检查新增信息字段缺失的情况。仅包含独立装配计划的作品还应验证无控件时的页面显示。

**阅读完毕**
