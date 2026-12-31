# 统一分发与资源更新

## 分发入口

仓库仍为 Dr-hydra/Better-Endfield。软件按正常 v4.x.x Release 发布；资源集中在固定的 game-resources Release，make_latest=false。旧版 Windows 的 releases/latest、旧版 Android 的 APK Release 筛选继续有效。

唯一的新入口是 game-resources 下的 distribution-index.json，schemaVersion=1，kind=betterendfield-distribution-index：

- software：软件 version、releaseUrl、assets（name/url/bytes）。
- tools：bem、dsh 各自的 version 和 assets，不把工具版本冒充软件版本。
- resources：packageType、platform、四位 version、三位 gameVersion、resourceApi、asset、url、bytes、expandedBytes、optional。
- generatedAtUtc 只表示索引生成时间，不用于比较版本。

客户端仅接受本仓库固定资源 Release 的下载地址。索引 404 时，软件检查回到原 Releases API；资源更新保留原资源并报错。网络错误不改变已启用版本。

## 双端基础资源

| 类型 | 平台 | 4.4.5 随附版本 |
| --- | --- | --- |
| core | windows | 1.7.2.4 |
| core | android | 1.7.2.5 |

角色预览从本机游戏中读取模型与动作，参见[本地预览](../custom_model/BEM_PREVIEW.md)。

## 自动更新、导入和回退

- Windows WPF 的启动软件检查与资源自动更新分别设置。旧配置沿用原开关。软件检查读取正式版信息并提供发布页入口，安装包由用户手动安装。资源检查只比较版本，点击更新只处理对应类型。
- Windows 根据平台和资源 API 选择最新的四段版本。基础资源默认参与自动更新。固定的版本跳过自动更新，手动更新仍保留固定状态。Android 同样按平台、基础包类型及资源 API 选择最高四段版本。安装时核对索引、包清单及前三段游戏基线，无需读取设备已安装的游戏版本。恢复自动更新会先在本地解除固定，联网失败仍保留当前资源。
- Windows 每类只保留当前版本。回退请从「关于项目」导入旧版资源 ZIP，导入后自动固定该版本。如需重新参与自动更新，取消该包的「固定版本」。有显式版本、没有 auto 标记的旧配置仍按固定处理。
- 下载使用临时 .part 文件，在 staging 中验证平台、清单、文件路径和长度，同版本不同内容拒绝覆盖。写入新版本并提交 state.json 后，才清理该类型的旧版本。异常、额外文件、目录链接和占用中的文件会使对应目录跳过清理。下次启动时重试，包括关闭在线更新时。
- 软件安装包最后写入 .bundled 标记。首次运行校验随包基础资源并重置基础包的固定状态。导入或更新替换了随包基础资源后，清理时一并移除过期标记。Windows 管理器导入或更新后，后续查询会使用新资源。已打开的功能页可重新进入以刷新内容，其他管理器进程与已运行的游戏需重启后使用新版本。
- Android 通过系统文件选择器导入。

ZIP 根包含 manifest.json 和 payload。Windows 也可解压到 resources/<类型>/windows/<版本>/；Android 使用导入入口。不要解压覆盖不同版本目录。

## 可复现生成

1. 用 RefreshEndfieldResourceInputs.py 通过 `--game-path` 传入本机游戏路径 和新的 --output，得到当前 Windows manifest / PrefabInfo / AudioDialog。
2. 用 ExportDeviceResources.py --serial <设备> --output <新目录> 重新取得 Android 输入。只读取当前 BLC 引用的 CHK；音频仅保留 PCK header 和 Bank 数据作为忽略的生成输入，不复制 stream 音频，不随资源包分发音频。
3. 复用 ScanCharacterAssets.py、GenerateModCharacterPresets.py、GenerateResourceManifests.py、GenerateVoiceCatalogIndex.py 生成平台基础输入。版本来自实际来源，第四位在 config/resource-packs.json 维护。
4. 分别用 `BuildResourcePacks.py --type core --platform windows` 和 `BuildResourcePacks.py --type core --platform android` 封装两端基础包。
5. PublishResourceRelease.py --archives <基础包目录> --output <目录>/distribution-index.json 默认只校验并生成索引，显式 --publish 才上传。

发布先完成不可变 ZIP 上传及字节数验证，再替换索引，最后公开初始草稿。同名资产用 GitHub 已存的 SHA-256（asset `digest`）与本地归档比对：相同则复用、不同则要求升 revision，不再把归档下载回来逐字节比较；只有早于 digest 的旧资产退化为大小比对并打印提示。后续软件发布（GitHub workflow 或本地 PublishRelease.py）成功后刷新索引中的软件/工具版本，保留资源历史。

**清理旧归档是可选的**：加 `--prune-assets`（必须与 `--publish` 同用）后，本次上传完成后按 `(packageType, platform)` 只保留版本号最高的一个归档，删除其余已发布资产并从索引剔除对应条目，同时清掉指向已不存在资产的悬空条目。裁剪只针对远端发布资产，本机回退需要保留相应 ZIP；删除不可逆。裁剪后若某一类没有可用归档、或会丢掉本次刚上传的归档，脚本直接报错且不写索引。软件发布时可用 `PublishRelease.py --publish --prune-resources` 把同一步并入软件发布。

**本地软件发布**必须走 `PublishRelease.py --publish`：只有它的 `--publish` 分支会在公开 release 之后刷新索引（`--refresh-software`，旧索引保留为 `distribution-index.previous.json`）。用 `gh release create` 或网页直接发布会跳过这一步，索引仍停在上一版，已装客户端读 `software.version` 后判定为最新，收不到更新提示。

**云端发布**走 GitHub Actions 的 `release` workflow，和本地路径是两条独立通道：先提升 `Directory.Build.props` 的 `<Version>`，补齐 `docs/workspace/releases/<version>/RELEASE_<version>.md`，提交后推送 `v<version>` tag；workflow 由 tag 触发，依次构建 Windows / Android / Tools，最后由 release host 签名并发布，并刷新发行索引。`workflow_dispatch` 只用于不发布的构建验证：publish job 只在 tag push 时运行，不要在 `main` 上用 dispatch 发布，否则发布端点创建的同名 tag 会再次触发 workflow，并在并发组里把正在收尾的 publish job 顶掉。

无论走本地还是云端，发布后都用 `CheckDistributionIndex.py` 自检：它比对最新稳定 release 与已发布索引的 `software.version`、`releaseUrl`、资产名与字节数、tools 下载地址，不一致时退出码为 1。索引过期时单独补跑：`PublishResourceRelease.py --refresh-software --publish --output <目录>/distribution-index.json`。

默认不计算产物哈希。已有音频来源协议要求的输入 PCK 完整性字段继续保留；它们不属于分发 ZIP 的额外产物哈希。源码、生成输入、资源版本与设备实测边界分别记录。
