# 外部自定义语音包规范（草案）

> **状态：草案，功能尚未开发完成。** 当前桌面端与 Android 端已有实验性实现，但格式、字段、扩展名与行为仍可能调整，未达到稳定可用状态，不应视为已经完成的功能说明。未完成项见文末[实现状态](#7-实现状态未完成)。

本文定义 Better Endfield Next 外部自定义语音包的首版提案。包用于将用户提供的音频文件绑定到游戏已有的角色语音条目；运行时继续使用游戏语音事件和 Media ID 路由。包不声明目标平台，也不包含平台相关 Media ID；桌面端与 Android 端分别使用自己的语音索引解析 `characterId` 和 `voiceId`。本文假定包内音频字节已经能被目标游戏的 Wwise 媒体链播放，不定义音频转换流程。

“必须”表示兼容实现需要遵守的格式要求；“建议”表示作者工作流建议。本文仍是草案，字段和扩展名在功能开发完成前均可调整。

## 1. 设计约束

1. 包内音频按语音条目身份关联，不直接写入游戏 Media ID。Media ID 会随语言和游戏资源变化，由当前版本的内置语音索引解析。
2. 一个条目对应一个音频文件。包可以只列出需要替换的部分语音条目。
3. 一份自定义音频应用于该语音条目的所有游戏源语言。包不按中文、英文、日文或韩文分别提供版本。
4. 包只描述文件、目标语音和时长，不保存用户启用状态、角色选择或安装路径。
5. 包不携带游戏音频、游戏资源索引或原版语音媒体。
6. 未列入包的语音继续走现有游戏语音路由。
7. 同一个 `.bevoice` 包可在 Windows 和 Android 使用；运行时映射表由各平台的语音索引生成，不随包分发。

## 2. 容器与目录

语音包是 ZIP 容器，建议使用 `.bevoice` 扩展名。它至少包含 `manifest.json` 和 `audio/` 下被清单引用的音频文件。

```text
my-voice-pack.bevoice
├── manifest.json
└── audio/
    └── chr_0035_liino/
        ├── chr_0035_liino_combat_attack01_sv.wem
        └── chr_0035_liino_action_jump_nor_sv.wem
```

扩展名仅用于方便识别和管理。运行时按清单中的相对路径读取文件内容；文件内容必须满足目标游戏的播放要求。

## 3. 清单格式

`manifest.json` 使用 UTF-8 编码的 JSON 对象：

```json
{
  "schemaVersion": 1,
  "kind": "betterendfield-voice-pack",
  "id": "example.liino-voice",
  "name": "Liino Custom Voice",
  "version": "1.0.0",
  "author": "Example",
  "entries": [
    {
      "characterId": "chr_0035_liino",
      "voiceId": "chr_0035_liino_combat_attack01_sv",
      "file": "audio/chr_0035_liino/chr_0035_liino_combat_attack01_sv.wem",
      "durationSeconds": 1.42
    },
    {
      "characterId": "chr_0035_liino",
      "voiceId": "chr_0035_liino_action_jump_nor_sv",
      "file": "audio/chr_0035_liino/chr_0035_liino_action_jump_nor_sv.wem",
      "durationSeconds": 0.86
    }
  ]
}
```

### 3.1 顶层字段

| 字段 | 必需 | 定义 |
| --- | --- | --- |
| `schemaVersion` | 是 | 整数，首版为 `1`。 |
| `kind` | 是 | 固定为 `betterendfield-voice-pack`。 |
| `id` | 是 | 包的稳定 ASCII 标识；建议使用反向域名或 `作者.包名`。 |
| `name` | 是 | 面向用户显示的包名。 |
| `version` | 是 | 包作者维护的版本字符串。 |
| `author` | 否 | 作者或来源说明。 |
| `entries` | 是 | 语音替换条目数组；至少包含一个条目。 |

### 3.2 条目字段

| 字段 | 必需 | 定义 |
| --- | --- | --- |
| `characterId` | 是 | 内置语音索引中的角色 ID，例如 `chr_0035_liino`。 |
| `voiceId` | 是 | 内置语音索引中的精确语音 ID。 |
| `file` | 是 | ZIP 内音频文件的相对路径，使用 `/` 分隔。 |
| `durationSeconds` | 是 | 该文件的播放时长，单位秒，必须是有限正数。时长写在此字段中，不另设时长文件。 |
`characterId` 与 `voiceId` 组合标识目标语音。导入器必须在当前内置语音索引中确认该组合存在；不匹配或无法识别时拒绝该条目，不按文件名猜测。

## 4. 时长与文件的关系

每一条 `entries` 记录同时描述一个音频文件及其时长。`durationSeconds` 是 JSON 里的普通数字，不是额外文件，也不需要把时长编码进音频文件名。

```json
{
  "voiceId": "chr_0035_liino_combat_attack01_sv",
  "file": "audio/chr_0035_liino/chr_0035_liino_combat_attack01_sv.wem",
  "durationSeconds": 1.42
}
```

如果该文件实际播放时长为 1.42 秒，清单就填写 `1.42`。运行时使用此值为自定义媒体更新语音时长数据。创作者负责确保数值与音频内容一致；首版不从文件中探测或推导时长。

## 5. 导入校验与错误处理

导入器必须：

1. 检查 ZIP 和 JSON 可读，且 `schemaVersion`、`kind` 与必需字段受支持。
2. 只读取包内普通文件；拒绝绝对路径、盘符路径、`..` 路径段、ZIP 符号链接及规范化后重复的路径。
3. 确认每个 `file` 都存在于包中且可读取；首版不要求或执行 SHA-256 校验。
4. 确认 `durationSeconds` 是有限正数，并限制到实现支持的最大时长。
5. 确认每个 `(characterId, voiceId)` 在当前索引中存在，且同一个包内不重复。
6. 对结构无效、文件缺失或无法读取的包整体拒绝启用，并指出失败条目和原因；不能静默跳过损坏条目后启用部分包。

多个已启用包若声明同一个 `(characterId, voiceId)`，首版应报告冲突并拒绝这组冲突配置，不依赖文件加载顺序决定胜者。

## 6. 首版边界

- 一个语音条目对应一个文件；不支持随机变体、条件分支、字幕、口型轨或额外事件定义。
- 同一条自定义语音覆盖该条目的所有游戏源语言。
- 包可以只替换角色的部分条目。未提供替换文件的条目按现有逻辑播放：没有角色语言规则时使用游戏原生路由；配置了角色语言替换时继续使用目标语言的原版语音。
- 对同时配置了自定义音频和角色语言替换规则的条目，自定义音频优先；同一角色其他未列入包的条目继续应用语言替换规则。
- `durationSeconds` 由包作者提供。
- 不定义 WAV、MP3、FLAC 或其他输入格式的转换；包内文件按不透明字节处理，但必须可被目标游戏当前媒体链播放。
- `voiceId` 以当前应用随附的语音索引为准。游戏更新导致条目消失或标识变化时，导入器报告不兼容，不进行模糊匹配。

## 7. 实现状态（未完成）

本规范对应的功能**尚未开发完成**。桌面端（C# 导入与 catalog 生成、`native/modules/voice`）与 Android 端（Java 导入、`character_voice_module`）已合入实验性实现，但以下事项仍未收口，文档与行为均可能变化：

- Android 端尚未实现跨包重复条目冲突拒绝（规范第 5 节对多个启用包声明同一 `(characterId, voiceId)` 的要求目前仅在桌面端落实）。
- 自定义语音包导入、catalog 生成与原生加载均没有自动化测试覆盖。
- `voice_router_enabled` 与 `enabled` 拆分后，仅有 `enabled=true` 的旧手写配置会被判定为禁用，向后兼容尚未处理。
- Android 端在未配置角色语言规则时使用占位规则 `__custom_voice_replacements__` 触发加载，属于临时方案。
- 本规范仍为草案，字段、扩展名与版本号可在开发完成前调整。
