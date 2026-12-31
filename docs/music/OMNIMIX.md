# OmniMix 音乐集成（Windows）

Better Endfield Next 连接本机的 OmniMix 后端，把它提供的 PCM 音频送入游戏。曲库、账号、播放队列和网络操作由 OmniMix 管理。游戏侧由 [Music 模块](../../native/modules/music/module.cpp)完成格式转换、缓冲及原背景音乐的暂停和恢复。MMD 使用本地音轨时无需注册 OmniMix。

## 注册与查询

从管理器安装目录运行以下命令。`$backend` 应为 `OmniMixPlayer.Backend.exe` 的完整路径。注册只保存路径和客户端标识，之后在管理器中开启需要的音乐替换场景。对接程序应同时检查进程退出码和标准输出中的 JSON。

```powershell
./BetterEndfieldNext.exe --register-omnimix-backend "$backend" --silent
./BetterEndfieldNext.exe --query-omnimix-registration
./BetterEndfieldNext.exe --unregister-omnimix --silent
```

注册会检查后端文件名、x64 PE 和 SDK 兼容性。优先读取后端目录下的 `native\x64\OmniPcmShared.dll`，也识别同目录的 DLL。重复注册同一路径不会创建第二份配置。更换路径时保留稳定的客户端标识。解除注册只清除本集成的配置，不删除曲库或后端程序。

查询未注册的后端时返回 0，并给出以下结果。

```json
{"schemaVersion":1,"registered":false,"backendExe":"","clientId":"","backendVersion":"","valid":false,"reason":"not_registered"}
```

若已注册路径失效或 SDK 不兼容，返回 `registered=true`、`valid=false` 和稳定的机器可读 `reason`，例如 `file_missing`、`wrong_filename`、`not_x64_pe`、`sdk_missing`、`sdk_contract_missing`、`sdk_abi_incompatible`。

### 退出码

| 退出码 | 含义 |
| ---: | --- |
| `0` | 命令成功，包括“当前未注册”查询 |
| `2` | 参数缺失、重复或不合法 |
| `3` | 后端路径或 PE 校验失败 |
| `4` | 配置读取/写入失败 |
| `5` | 不支持的配置或接口版本 |
| `10` | 未分类内部错误 |

## 共享音频协议

[注册检查](../../ui/BetterEndfieldNext.Core/Services/OmniMixRegistrationService.cs)要求 ABI 主版本 2、共享协议 2 和交错 `float32`。调用签名、字段顺序和能力位以 [omni_pcm_abi.h](../../native/modules/music/omni_pcm_abi.h) 为准。共享映射名使用 `Global\OmniMixPlayer_PCM_<instance_id>`。

1. 先连接已有后端。连接失败时尝试无参数启动已注册程序，并重新发现服务端口。`client_id` 用于关联客户端，由控制连接换取 `instance_id`。
2. 连接实例时声明 `QueueManagement`、`Seek`、`AudioPlayback` 和 `ServerControlledPlayback`。后端提供采样率、声道数、样本格式、流标识、游标和心跳。读取的计量单位是帧。
3. 工作线程读取共享内存、转换采样率并写入预分配环形缓冲区。音频回调只消费缓冲，欠载时补零并记录计数。回调不等待文件、进程或普通日志写入。只有本模块的播放实例使用这条音频路径。

## 生命周期与故障恢复

| 情形 | 需要保持的行为 |
| --- | --- |
| 自然结束 | 解码结束后保留尾部数据，区分写入、已读取与已播放的位置。排空时有超时保护，避免播放队列永久等待 |
| 手动切歌、跳转、停止 | 切换流标识并丢弃旧流待播样本。新旧音频不能混在同一段输出 |
| 暂停或缓冲 | 暂停、等待数据、自然结束和异常断流应能区分。排查断音时同时观察采样回调和后台心跳 |
| 后端退出、心跳超时或格式异常 | 停止对应自定义播放并恢复游戏原音乐。后端退出策略由 OmniMix 管理 |

调试时先查询 `registered` 和 `valid`，再为音乐模块[打开 Debug](../user/DIAGNOSTICS.md)。检查注册状态、连接、正常播放、暂停恢复、跳转、自然结束和断开后的原音乐恢复。共享协议验证不覆盖听感，实际左右声道、音量和切换时机需要在游戏中确认。
