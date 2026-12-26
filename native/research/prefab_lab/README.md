# Windows 轻量 Prefab 测试版 v5

只在专用测试安装中使用。游戏关闭时选择测试配置，随后照常通过 BE 启动。测试模块读取 `PrefabLab/index.json` 指定的私有模板和 `packages/` 内的 BEM 副本。游戏安装文件、VFS 和原始包保持原样。测试配置固定外观，尚未接入 GUI 换装、实时切换和动态驱动。

v5 把发布后的资源交给游戏管理。模块关闭自己打开的临时归档并放开临时引用，只读观察代理和资源状态。不会为已交付模型调用全局清理、清空对象池或强制销毁。尚未交付的失败候选会撤销。

## 这轮看什么

| 角色 | 角色详情和大世界 | 大世界物理 |
|---|---|---|
| 佩丽卡 | F04 默认圣诞裙，衣服对照网格 19393 → 138040 个顶点 | 后摆 2 条、飘带 4 条、蝴蝶结 4 条、双铃 2 条、裙摆 26 条 |
| 洁尔佩塔 | 远坂凛，凛的脸，衣服对照网格 43316 → 18586 个顶点 | 左侧飘带 1 条，沿用原链的 6 个选点 |

1. 先在大世界看佩丽卡，核对衣服、贴图清晰度和动作。跑动后急停，看铃铛相对胸花有没有回摆。物理参数与 v4 相同。
2. 进入角色详情页，在佩丽卡、洁尔佩塔和原版角色之间往返两轮，核对贴图、姿态和切换停顿。UI 没有相同的原生布料模板，主要看静态效果。
3. 换走这两名角色，再经历一次正常的地图切换或返回登录界面，停留约 15 秒。游戏仍在使用或缓存角色时，资源可能继续存活。尽量不要从角色详情页直接退出游戏。

F04 为本机私有实验样本。通过同工程的 EFMI 数据和 BEM 1.6 蒙皮制作骨链，运动由游戏原生 `BeyondBoneCloth` 求解。保留默认裙装，不加载外部着色器程序。裙摆按区域重建，双铃各自悬挂，未复刻逐姿态修正、双铃互撞、其他附加惯性和 EFMI 四档切换。旧包里的 11.48 毫米根节点偏移和实时材质滑条未启用。请勿分发私有样本和游戏缓存。

## 读日志

查看 BE 安装目录的 `logs/PrefabLab.log`。按同一进程号核对，宿主日志也会包含 `betterendfieldnext.prefab_lab` 条目。

- `memory-swap v5 ready routes=4 light=4` 表示轻量模块就绪，`light mesh engine ready` 表示网格接口已解析。`watch ready` 中的 `reclaim=game-only` 表示由游戏控制释放。
- `source` 和 `candidate` 分别记录原版与填充后的网格。`loaded` 包含读档及交付前的填充时间。`shared active prefab` 表示复用游戏另一个代理仍持有的同一份模板。
- `light bound` 中的 `meshes`、`uploaded`、`shared` 和 `bindings` 分别代表网格数、新上传贴图数、复用贴图数和材质纹理槽数。`peak-reserved-KiB` 仅统计在途的解码输出预算，`wait-ms` 记录主线程等待解码的时间，`total-ms` 记录填充总耗时。首次加载发生在任意一端，另一端同时存活时才可能复用。
- `handoff ... stored=replacement` 表示回调返回时游戏代理持有新对象。`original` 代表仍为原版，`empty`、`other` 和 `unavailable` 不能据此确认画面。
- `cloth-component=present` 只说明模板有组件。`cloth live` 说明观察到实例。`cloth state` 记录组编号、运行、写回和裁剪状态，`cloth solver` 记录全局更新、跨帧作业和动画器开关。读不到时用 -1 表示。
- `tracked` 是每一代实际读到的对象数量。`game owner` 中的 `refs` 是所观测代理的引用数之和，`queued` 是其中等候卸载的代理数，-1 代表不可读。引用数为零或排队后仍可能重新使用。
- `retired` 表示所有观测到的代理已放手或模板已消失。`game release observed` 记录后续对象数量变化。`tracking transferred` 表示仅剩仍由活跃模型追踪的共享贴图。`released ... observed-assets=0` 表示记录到的对象都不在了。`stop tracking` 仅结束追踪。
- `memory` 记录进程私有提交量、工作集和 DXGI 本地显存使用量，单位 MiB。数值包括场景和游戏的其他分配。结合相同场景多轮切换后的趋势看，不能直接等同于模型占用。
- `original fallback` 表示当前资源未能交付新对象。诊断缺失、顶点数变化和文件时间不同不会阻止加载。其他资源不受单个模型失败影响。原生崩溃无法在进程内保证恢复。

### 如何判断铃铛有没有摆动

查找 `cloth motion BE_Cloth_Bells`。每个实例按链分别汇总，`chain=0` 和 `chain=1` 的带权骨槽分别为 142、143。`bound=1` 表示骨槽指向该实例的目标关节。约每四秒记录一次，切换状态、实例消失和正常退出时补记。

| 字段 | 含义 |
|---|---|
| `update`、`late`、`canvas`、`rendered` | 分别在游戏 Update、布料 OnAfterLateUpdate、画布发送渲染通知及原生布料时间管理器 AfterRenderring 回调返回后读取。各阶段独立统计，缺少回调时该阶段没有数据 |
| `moved`、`joint-deg`、`local-mm` | 相邻样本中超过 0.12 度或 0.08 毫米的次数与有效对数，以及该关节局部旋转和位移的最大步长 |
| `tip`、`tip-mm` | 末端相对未参与这条链模拟的父节点，移动超过 0.15 毫米的次数与有效对数，以及最大步长。双铃以胸口骨骼为参照 |
| `anchor-deg` | 参照骨骼本身世界旋转的最大步长。只有这个数变化时，不能认定铃铛在独立摆动 |
| `vs-update` | 后一阶段与同一帧 Update 的关节角度差和末端位置差的峰值。n 表示有效末端对数，0 表示缺少可比较的末端数据 |

不同阶段的读数差异可以帮助定位写回时机。回调本身不保证所有跨帧作业都已结束。探针不强制完成作业，不向求解器或 Transform 写值。上面的阈值只用于统计，峰值保留阈值以下的测量结果。

## 恢复

退出游戏，在 BE 安装目录打开 PowerShell，运行以下命令。

```powershell
& '.\PrefabLab\Switch-PrefabLab.ps1' -Mode Original
```

再次启用测试可将 `Original` 换成 `Test`。脚本只在当前清单与本次备份或测试清单一致时切换。若 BE 安装程序已经更新模块，优先保留新版清单。

## 开发说明

测试目标为 `BetterEndfieldNext.PrefabLab` 和 `BetterEndfieldNext.PrefabLabTests`，均从常规构建排除。用当前 Windows 资源快照运行 `tools/CustomModel/prepare_prefab_cache.py`。附加原生物理时，旧式供体链可用 `--chain`，1.6 自有骨链按独立配置指定 `--cloth-plan`。将选定的缓存代目录交给本目录的 `stage.py`，参数为 `--light`、`--game`、`--reader`、`--wrapper` 和新的 `--output` 目录。省略 `--light` 可生成旧版完整模板。读取器使用 NativeAssetReader.dll，外层封装使用本地已有的 AglinaBundleWrap.exe。中间的通用 UnityFS 文件不能直接当作此次游戏测试包。

每个测试包使用独立的文件名和 CAB 标识，保留 Prefab 资源路径和原有 ID。离线核对被移除的流和原始 BEM 是否逐字节相同。回读时只允许已登记的网格和贴图尺寸变化。独立宿主使用真实 BEM 和模拟的 Unity 接口，不能替代实机测试。安装时保留原 DLL，通过模块清单实现两种加载方式互斥。缓存依赖游戏实际资源，不能作为独立模型分发。
