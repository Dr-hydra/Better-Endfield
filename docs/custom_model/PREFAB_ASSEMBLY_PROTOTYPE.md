# BEM 离线预装配实验

2026-12-26，开发分支 `dev/model-runtime`。**已验证现有 BEM 可以和本机原生快照组合生成可回读的 Prefab 缓存。** Windows 上另有独立测试模块用于验证游戏内交付。正式客户端和 BEM 规格保持不变。生成文件依赖相应原版资源，请勿覆盖游戏文件或分发缓存。

## 装配方式

1. 现有 BEM 读取器校验包和几何。1.0 按外观选择，组合包沿用 `selection_plan` 生成实际绘制列表。仅为选中的组合生成缓存。
2. NativeAssetReader 从已提取的原版资源读取序列化文件和引用图。按资源根、Mesh 身份和原始索引数定位渲染器，按文件和对象 ID 取用材质、Transform 和绑定矩阵。
3. 为 World 和 UI 分别复制模板。在副本中添加局部 Mesh、材质和贴图，更新骨槽、跨文件引用、预加载表及两份资源目录。保留原始共享资源、HG 通道标记和贴图 mip。沿用原版表情形变时核对原顶点及索引。
4. 1.6 读取包内目标骨架、局部静止姿态和各组件的列优先绑定矩阵。复用既有 Transform，并按父子顺序创建新增节点。仍由游戏驱动的源骨保留原始姿态，动画重定向等动态行为留给运行时。报告的 `runtime_capabilities` 和 `runtime_drivers` 标记这部分工作。
5. [UnityPy](https://pypi.org/project/UnityPy/1.25.2/) 依据原生类型树读写对象。输出采用标准 UnityFS 分块容器。先逐对象检查写回字节、索引、顶点流、图片载荷和引用，再由独立的 AnimeStudio 读取器将两个新文件与原版依赖一同加载，核对渲染器、骨槽、绑定矩阵、材质和纹理。两边都通过后原子切换 `current.json`。

## 复现

在仓库根目录执行。选择带完整依赖的单角色离线快照，目录内应有 `Bundles/Windows` 及提取记录。样本路径是本地研究资料，未随源代码分发。Python 3.12、.NET 8 及兼容的 AnimeStudio 后端已用于本次验证。

```powershell
$hist = 'research/custom_model/1.5.3/shared/postmodel-native-parser-history'
$backend = (Resolve-Path "$hist/reader-fixed").Path
$work = 'artifacts/prefab-lab'
python -m pip install --target "$work/python" -r tools/CustomModel/prefab_lab/requirements.txt
$env:PYTHONPATH = "$work/python"
dotnet build tools/CustomModel/NativeAssetReader/NativeAssetReader.csproj -c Release "-p:AnimeStudioDir=$backend" -o "$work/reader"
python -B -X utf8 tools/CustomModel/prepare_prefab_cache.py `
    'artifacts/native-bem-tohsaka-release-1.2.6/package/TohsakaRin-aglina-v1.2.6-by-Dr-hydra.bem' `
    --source "$hist/sweep-offline/chr_0013_aglina/inputs" `
    --reader "$work/reader/NativeAssetReader.dll" --cache "$work/verified" `
    --chain clothes_piaodai_L_a_01_jnt
```

省略 `--chain` 可关闭附加骨链实验。1.0 可以指定 `--appearance aglina-face`，组合包可重复指定 `--option 组ID=选项ID`。使用 `--rebuild` 可强制重建。只有离线实验命令需要额外 Python 依赖。

缓存命中需核对平台、当前快照清单版本、热更记录、原包、依赖、工具版本、外观和探针选择。制作时的 `game_baseline` 保留在包中。原型以文件大小、修改时间和清单信息判断变化，不计算产物哈希，同大小且保留时间戳的原地修改应强制重建。当前失效粒度为选中外观的整对模板。缓存命中不重新解压和回读。

成功后命令返回生成目录，其中 `inputs.json` 记录输入，`report.json` 列出核对结果，`overlay/` 含两个测试文件。旧代目录保留以便对照，临时提取目录随装配结束清理。失败时不发布半套文件。下游仍要检查输入身份，不能将旧指针当成新版本的可用凭据。

## 验证结果

Windows 本机、游戏 1.5.3 历史资源快照、Unity 2021.3.34f5。每种选择各做一次首次构建及一次重复调用。计时覆盖命令内部的准备、装配和独立复核，未包含 Python 启动、游戏加载、显存上传或物理模拟。缓存大小为两个压缩文件合计。

| 样本 | 格式 | 首次构建 | 命中检查 | 缓存 |
|---|---|---:|---:|---:|
| 洁尔佩塔·远坂凛，凛的脸 | 1.0 | 5.84 s | 22.6 ms | 24.32 MiB |
| 洁尔佩塔·远坂凛，原生脸 | 1.0 | 5.76 s | 21.6 ms | 23.50 MiB |
| 佩丽卡·短裙，默认 | 1.0 | 6.53 s | 23.3 ms | 60.53 MiB |
| 佩丽卡·短裙，外套 | 1.0 | 7.02 s | 22.9 ms | 61.61 MiB |
| 佩丽卡·OL | 1.1 | 6.42 s | 23.5 ms | 35.86 MiB |
| 佩丽卡·蜘蛛女王 | 1.2 | 13.25 s | 26.7 ms | 141.53 MiB |
| 佩丽卡·基石 | 1.5 | 6.49 s | 23.3 ms | 20.75 MiB |
| 佩丽卡·堡垒之夜 | 1.6 | 7.77 s | 32.1 ms | 89.70 MiB |

- 1.6 样本每份模板新增 181 个节点。实际替换的四个渲染器共 275 个骨槽。66 条重定向需要原运行时参与。
- 凛的 World 复制指定的五个带权重节点和一个末端节点，修改蒙皮槽，追加一组原生 BoneCloth，并复用六个碰撞体。清空旧拓扑的预构建数据。UI 缺少相同模板，保留原有链。该选择由实验者显式指定，不能从旧包自动推断作者意图。
- Android 只用两名角色的四份独立模板做了结构测试。两份 World 新链分别有 5 和 8 个节点，复用 5 和 0 个碰撞体。两份 UI 仅新增辅助节点。缺少完整移动端依赖，未做 Android 整包重建。
- 临时快照中修改清单版本后重建成功。拿走必需的 World 文件后，旧版本指针未变且不再命中新输入。恢复文件后可重新命中。截断一个输出后，工具重新生成了完整的一对模板。
- 比对 8 组输出，World 和 UI 共有 107 对同来源贴图，其载荷均逐字节相同。下一步可抽出共享资源，需同时验证原生加载器能找到并持有这些依赖。

## Windows 内存替换实验

首轮实机日志只记录了 `AssetProxy._FinishWithAsset`，两个预期的 BundleProxy 加载入口均未观察到调用。[专用测试模块](../../native/research/prefab_lab/README.md) 从 v2 起让游戏先加载原资源和依赖，再在该交付回调中按需打开独立归档，读取目标 GameObject，替换本次交付参数。测试归档使用新的 CAB 和包名。原包和新包可以在离线读取器中共同加载。

网格顶点数、布料组件、文件时间只用于日志。模块会在回调返回后尝试读回代理持有的引用。Windows v2 实机已确认洁尔佩塔和佩丽卡的四份模板共六次交付均为 `stored=replacement`。该轮同步加载记录为 46–94 ms，不能作为帧耗时或其他包的性能估计。该轮没有实例级物理数据。

### v3 原生物理与回收

供体骨链实验仍可用 `--chain`。克隆时按原生组件局部坐标匹配所需的选点和属性。若源选点不完整或对应不唯一，则交给原生构建流程。不会把其他骨链的预构建结果带到新组件。

对已有 1.6 自有骨架，`--cloth-plan plan.json` 可指定本机实验用的原生组件。配置不进入 BEM，内容参与装配缓存判断。例如：

```json
{
  "package_id": "creator.example",
  "resources": {
    "chr_example_postmodel": [
      {
        "id": "Ribbon",
        "template": "MC_Skirt",
        "roots": ["Root/Pelvis/ExtraRibbon_0"],
        "colliders": true,
        "parameters": {"gravity": 3.0, "damping": 0.25, "radius": 0.01, "limit": 18.0}
      }
    ]
  }
}
```

- `template` 为同一份原生资源中的 BoneCloth 宿主名。读取模板设置、脚本类型与可选碰撞体。只对指定资源的自有 `identity` 单链工作，避免与 Animator 或原有求解器争用。多条链可共享一组。没有指定的资源维持原装配，缺少模板或链时在 `report.json` 逐项说明。
- 选点由静止姿态变换到组件局部空间。根固定，后续节点可动。独立回读核对宿主、脚本、每个根、层级、蒙皮槽和碰撞体。运行时默认按组抽查一根带权关节，记录组编号、模拟状态、裁剪和关节局部姿态变化，不写入求解器状态。
- F04 私有实验的默认裙装在两份模板各补入 190 个节点。175 个带权槽指向 126 根新增关节，装配后的新增骨静止闭合最大元素误差小于 0.000001。大世界使用 5 个原生组件，覆盖后摆、飘带、蝴蝶结、双铃、裙摆共 38 条链。UI 沿用静态骨架。该样本将 EFMI 的运动近似为原生骨链，未复现着色器的姿态修正和双铃互撞。
- 已提交的资源调用 [AssetBundle.Unload(false)](https://docs.unity3d.com/2021.3/Documentation/ScriptReference/AssetBundle.Unload.html)。只有同一原对象且另一有效代理仍持有该模板时才复用。通过代理弱引用发现退役，合并请求 [Resources.UnloadUnusedAssets](https://docs.unity3d.com/2021.3/Documentation/ScriptReference/Resources.UnloadUnusedAssets.html)。按实例编号继续观察存活的私有对象。进程私有提交量和 DXGI 本地用量包含其他资源，仅做趋势参考。

### v4 同帧观测

v3 实机中五组原生布料均报告运行，绑定检查通过，但 Update 阶段抽查的局部姿态未观察到变化。UI 退役后，两个模板和 12 个网格在清理后不再存活，退出前仍有 23 个材质和 35 张贴图被观察到。还需结合对象池和更多轮测试判断资源去向。

在单组实验配置内增加可选的 `"observe_all": true`，可按每条链选择一个带权测点。v4 对双铃启用此项，并按实际层级确定链末端及模拟根的父节点。在四个更新阶段分别测量关节局部姿态、末端在该父节点空间中的位置及父节点世界旋转。使用帧编号配对、去重，跨帧变化与同帧阶段差分开统计。具体字段见[测试模块说明](../../native/research/prefab_lab/README.md)。

### v5 轻量模板和游戏自主释放

使用 `native/research/prefab_lab/stage.py --light` 从已验证的缓存代生成 Windows 测试布局。目录版本 3 把选定的 BEM 保存一份，另有 World、UI 两份轻量归档。旧版测试模块不接受版本 3，以免交付占位网格。离线工具仍需要完整的中间装配结果。下表只计算最终归档和 BEM，不含索引、工具、备份或构建临时文件。

| 样本 | BEM 副本 | v4 两份完整归档 | v5 两份轻量归档 | v5 归档和 BEM |
|---|---:|---:|---:|---:|
| 佩丽卡 F04 物理测试包 | 102.40 MiB | 493.74 MiB | 0.97 MiB | 103.37 MiB |
| 洁尔佩塔·远坂凛 | 9.61 MiB | 80.74 MiB | 0.67 MiB | 10.28 MiB |

1. 离线工具逐字节核对选中的顶点流、索引和图像。只缩小私有副本，保留原生骨架、物理组件、骨槽、绑定矩阵、材质和绘制分段。涉及表情形变的网格保持完整。独立读取器核对完整对象图的变化范围。
2. 在交付前使用正式 BEM 读取器恢复几何数据。后台线程按内存预算解压贴图，Unity 对象和 GPU 上传都由主线程处理。每张贴图保留原格式和 mip。若另一活跃代理的同代模板仍持有相同来源、采样参数及格式的贴图，可直接复用。交付前失败时丢弃私有候选，让原资源继续完成该次回调。
3. 交付后关闭私有归档并放开临时强引用。模块不主动调用全局清理、不清模型池，也不代替游戏释放已交付资源。只保留弱代理及对象 ID，观察游戏引用数、等待卸载标记和实际存活数。若剩余贴图全部由活跃模板跟踪，则合并跟踪记录，避免重复统计。外部创建的 Texture2D 尚未证明能随原游戏 Bundle 一同卸载。
4. 独立宿主使用实际 BEM 和模拟引擎，分别验证 World 优先、UI 优先、失败回退、取消卸载及共享贴图跟踪。两个角色分别可复用 20、15 张贴图。上述结果没有覆盖实际引擎的 GPU 上传耗时、画质和卸载行为。实机应同时观察角色详情页、正常切图和返回登录时的变化。

## 正式接入前还需验证

当前 CLI 针对 Windows 传统角色的二进制 BEM。未覆盖任意显式多资源包、场景物件、动态效果与所有历史修复路径。缓存保留原资源标识，实际交付需要确保同一标识只有一个有效提供者。独立回读无法证明游戏接受容器、原生预加载顺序正确、所有 Shader 生效、物理任务开始模拟或热切换后成功回收。

首轮游戏验证可先用单个角色检查原版、修改版、恢复原版的加载与卸载。再启用新链，核对物理组注册、有效权重、运动节点实际写回、原链是否受影响，以及切换后原生任务和资源的释放。
