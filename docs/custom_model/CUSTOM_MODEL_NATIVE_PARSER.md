# 通用原生角色资料解析器

## 目的与已实现范围

给转换器建立可复用的原生角色资料库，按需处理角色，不在程序里打包全角色 Mesh/贴图。
输入是安装目录 VFS 或已经提取的 AssetBundle；输出是带来源身份和明确缺口的 JSON。
只读游戏文件，不注入、不启动游戏、不执行 Mod 脚本、不修改 Shader、不计算产物哈希。

## 处理流程

1. `tools/CustomModel/extract_native_bundles.py`：从当前 StreamingAssets＋Persistent 覆盖层提取
   manifest，精确选择角色 world/UI 资源并遍历依赖闭包。复用已有 VFS 代码。
2. `tools/CustomModel/NativeAssetReader`：使用本地 AnimeStudio 后端直接读取加载对象，保留
   serialized file＋PathID、PPtr 跨文件关系与 AssetBundle 内的资源路径。
3. `tools/CustomModel/parse_native_models.py`：解析引用图，输出 Mesh／骨骼／材质资料库，
   区分离线存储声明与运行时观测，保留无法解析的字段与来源。

普通 AnimeStudio JSON 导出会忽略对象自身 PathID 和所属文件；文件名也可能发生同名合并。
本工具不从这些缺少身份的 JSON 反推引用，不使用“同名即同对象”的兜底。

## 数据内容

- Mesh：精确身份、资源路径、顶点数、submesh 范围／拓扑、原索引数、bindpose 矩阵、骨骼名称 hash。
- 原始顶点通道：attribute、stream、offset、format、dimension 原始字节，保留 HG 高位标记。
  按格式宽度计算存储范围/对齐 stride，同时记录未知格式、重叠、padding 等情况。
- Renderer：GameObject/Transform 路径、所在资源根、Mesh 引用、bones 的原始顺序、rootBone、
  每根骨骼的对象身份/名称/层级路径、材质槽顺序。
- 材质：名称、Shader 引用与资源路径、贴图属性和对象名、尺寸/格式/mip/sampler、UV scale/offset、
  float/int/color 属性。
- Shader：基础图读取名称前缀和资源身份/路径；名称前缀为空时保留 null 和有效的 `.shader` 路径。
  可选 `--shader-metadata` 导出类型树元数据前缀及原始对象，供离线程序分析，不改写 Shader。
- 材质关键词：记录有效/无效关键词；可选 `--texture-bytes` 导出原始纹理数据用于逐字节核对。
  导出失败单独记录 `texture_export_error`，不丢弃已解析的纹理元数据。
- 来源：依赖库版本、Unity 文件版本、manifest version、perforce CL（源文件提供时）、
  提取的基础/覆盖层来源、读取错误。

**存储 stride 不自动等同运行时 VertexAttributeDescriptor。** 原始 dimension 高位带 HG 标记，
直接去掉高位并把结果当作原生上传声明不可靠。本工具不替调用方做这种隐式转换。
同一 Mesh 名可以有多个对象；世界/详情路径独立保留。

## 构建与使用

依赖：Python（VFS 提取还需要 PyCryptodome）、.NET SDK、兼容 AnimeStudio 源码，
以及已有的 ResConv。外部工具/游戏资产不纳入仓库。为修复高压缩率纹理误判，
`prepare_native_backend.py` 将外部源码复制到空 staging 目录，仅在副本修补 VFS 块检查和失败处理。
保留 512 MiB 单块、2 GiB 总大小限制，检查剩余输入，解压失败不再发布缓冲区。
脚本不修改外部 checkout；源代码不符合预期时拒绝套用补丁。


在仓库根目录执行。`$studioSource`、`$unpacker`、`$resconv` 和 `$gamePath` 分别指向已有的后端源码、解包工具、ResConv 与本机游戏目录。以下示例使用庄方宜的资源标识，输出到单独的本地目录。

```powershell
python tools/CustomModel/prepare_native_backend.py --source "$studioSource" --output artifacts/native-parser/backend-source
dotnet build artifacts/native-parser/backend-source/AnimeStudio/AnimeStudio.csproj -c Release -f net8.0 -p:CopyLocalLockFileAssemblies=true -o artifacts/native-parser/backend
$backend = (Resolve-Path artifacts/native-parser/backend).Path
dotnet build tools/CustomModel/NativeAssetReader/NativeAssetReader.csproj -c Release "-p:AnimeStudioDir=$backend" -o artifacts/native-parser/reader-fixed

python tools/CustomModel/extract_native_bundles.py --game "$gamePath" --character chr_0030_zhuangfy --unpacker $unpacker --resconv $resconv --output artifacts/native-parser/zhuangfangyi-inputs

dotnet artifacts/native-parser/reader-fixed/NativeAssetReader.dll artifacts/native-parser/zhuangfangyi-inputs artifacts/native-parser/zhuangfangyi-raw.json
python tools/CustomModel/parse_native_models.py artifacts/native-parser/zhuangfangyi-raw.json --output artifacts/native-parser/zhuangfangyi-database.json
```

提取目标必须是游戏目录外的空目录，避免旧版本 Bundle 混入。已有 Bundle 目录可以从第二层开始。
默认精确选 `postmodels/characters/..._postmodel.prefab` 和 `prefabs/uimodels/..._uimodel.prefab`，
不会把同名 NPC 版本或技能实体一起选入。额外变身资源用 `--extra-asset` 明确指定完整资源路径。
缺少目标资源或依赖会报错；不以其他同名 prefab 代替。

图解析会写出局部成功结果并在每个 renderer 下保留 `errors`。
CLI 成功表示资料库已生成，不表示所有引用完整；看 `offline_references_complete` 和 summary。
整项预期资源缺失时 `missing_resources` 会列出并返回退出码 2。

## 运行时观测合并接口

`parse_native_models.py --observations observed.json` 支持后续接入针对性 dump。

采样方法见[开发工具](../../tools/CustomModel/developer-tools/README.md)，覆盖范围见[历史输入说明](research/INDEX.md)。示例结构如下。

```json
{
  "schema": 1,
  "evidence": "实机日志与观测时间/版本依据",
  "manifest_version": "必须与提取快照一致",
  "perforce_cl": "必须与提取快照一致；源文件为空时也保持空值",
  "renderers": [{
    "id": "资料库中的 serialized-file:PathID",
    "resource_root": "精确资源根名",
    "path": "精确 renderer Transform 路径",
    "mesh_name": "原 Mesh 名称",
    "original_index_count": 3,
    "strides": [16, 12, 12],
    "attributes": [[0,0,3,0],[1,3,4,0],[4,0,2,1],[6,3,4,1],[12,4,4,2],[13,6,4,2]]
  }]
}
```

以上为结构示例，数值不对应真实角色。运行时按资源/路径观测后，应关联到该次离线资料库中的明确 ID。
版本、资源、路径、Mesh 名、索引数任一不符，或观测重复/布局不合法，则拒绝合并。
运行时观测存到 `runtime_layout`，不覆盖 `serialized_layout`。
顶点声明观测不会自动把 Mod 的骨架与材质映射标记为已验证，`conversion_ready` 保持 false。


## 从资料库准备转换 profile

```powershell
python tools/CustomModel/prepare_native_profile.py "$sourceMod" --database artifacts/native-parser/zhuangfangyi-database.json --world chr_0030_zhuangfy_postmodel --ui chr_0030_zhuangfy_uimodel --output artifacts/native-parser/zhuangfangyi-profile-preparation.json
```

输出包含候选组件、完整材质/贴图目录、选中的默认绘制段、全局贴图覆盖和 `profile_draft`。
只按资源根、LOD 和唯一原索引数关联候选；歧义拒绝。合并骨架的 LOD1→LOD0 重映射要求
相同 Transform ID 和 bindpose，不按同名或相同骨骼数量猜测。世界/UI 再核对 Mesh 身份、
骨骼相对路径顺序和材质槽身份。草稿始终 `verified=false`，不把离线存储声明当运行时观测。

`$sourceMod` 代表本地待转换目录。`finalize_native_profile.py` 将已核对的观测、原生资料、纹理字节与显式材质配方合并。离线解析完成后仍需核对实际包的目标、材质与骨骼对应关系。原始游戏内容及个人工程留在本机。

## 验证

关注跨文件引用、同名与同 PathID 隔离、重复身份、层级环、缺失纹理、骨骼与矩阵、序列化和运行时布局并存及过期观测拒绝。对应[解析测试](../../tools/CustomModel/test_native_models.py)与[配方测试](../../tools/CustomModel/test_native_profile.py)。
