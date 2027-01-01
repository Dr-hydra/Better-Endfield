# 软件发布与资源分发

[构建说明](BUILDING.md) · [更新日志](../../CHANGELOG.md) · [核心资源协议](RESOURCE_PACKS.md)

## 每版只维护一段更新说明

在仓库根目录的 `CHANGELOG.md` 顶部追加版本，按软件版本从新到旧排列。每个版本使用唯一的二级标题，标题以完整版本号开头。其下可用三级标题区分平台。同一版只记录相对上一版的新增功能、修复、兼容性变化和用户需要采取的操作。

```markdown
## 4.4.6 Better Endfield Next

- 修复了模型预览器中部分角色的眼部骨骼绑定异常。
```

[提取脚本](../../scripts/ci/release_notes.py)读取指定标题之后、下一个二级标题之前的正文。预发布后缀属于版本号，`4.4.7` 不会匹配 `4.4.7-pre.1`。找不到对应段落、段落为空或标题重复时会报错，防止把其他版本的说明发布出去。可以单独预览正文。

```powershell
python -B -X utf8 scripts/ci/release_notes.py v4.4.6
```

使用 `--output <文件>` 可将正文写为 UTF-8 Markdown。正式版与预发布版的安装说明如有不同，直接写在对应版本中。构建日志、工作目录和每次上传的附件清单由构建环境与 GitHub Release 保存。

## 选择发布方式

| 目标 | 入口 | 对稳定版更新的影响 |
| --- | --- | --- |
| 验证本地构建 | [本机构建](BUILDING.md) | 不上传文件 |
| 云端构建检查 | 手动运行 [release 工作流](../../.github/workflows/release.yml) | 手动运行只构建，发布任务只在标签推送时执行 |
| 正式发布 | 推送匹配 `v*` 的标签，版本与 [Directory.Build.props](../../Directory.Build.props) 一致 | 工作流提取当版说明、合并构建产物并交给发布主机签名和发布 |
| 本地编译的手动预发布 | 使用不匹配 `v*` 的标签，例如 `4.4.7-pre.1`。上传本地签名文件，标为 Pre-release，并关闭 Latest | 不更新分发索引，稳定版客户端继续读取原正式版 |

`v*` 同样匹配带预发布后缀的 `v4.x.y-pre.1`。若要避开云端工作流，检查的是**标签开头**。公开前可先核对草稿中的目标提交、版本、平台、附件名称与字节数。公开后再核对下载地址和发布标记。

[PublishRelease.py](../../scripts/PublishRelease.py) 默认上传到草稿，加 `--publish` 才会公开。带预发布后缀的标签、已有预发布草稿或 `--prerelease` 参数都会使该版本保持预发布状态，关闭 Latest，跳过索引刷新和资源清理。预发布可单独提供应用安装包，正式版仍需附带独立的 BEM Tools 工具包。发布前核对脚本打印的渠道和索引操作，开发签名包或未签名包不可标作正式签名包。

## 客户端如何检查更新

两端优先读取 [game-resources](https://github.com/Dr-hydra/Better-Endfield/releases/tag/game-resources) 下的 `distribution-index.json`。索引的 `kind` 为 `betterendfield-distribution-index`，`schemaVersion` 为 `1`。

| 字段 | 内容 |
| --- | --- |
| `software` | 正式软件版本、Release 地址、附件名、下载地址与字节数 |
| `tools` | BEM Tools、DSH 的独立版本与附件 |
| `resources` | 包类型、平台、资源版本、游戏基线、资源接口、下载地址和大小 |

软件索引不可用时，Windows 的 [UpdateService](../../ui/BetterEndfieldNext.Core/Services/UpdateService.cs) 使用 GitHub 的 `releases/latest`，Android 的 [AppUpdateChecker](../../android/app/src/main/java/dev/betterendfield/next/AppUpdateChecker.java) 跳过草稿和预发布并查找对应 APK。软件更新由用户下载安装。基础资源独立选择与更新。

## 维护资源发布

1. 按[资源协议](RESOURCE_PACKS.md)生成目标平台的 ZIP。修改同一游戏版本的资源时增加对应修订号，避免覆盖已发布版本。
2. 使用 [PublishResourceRelease.py](../../scripts/PublishResourceRelease.py) 的 `--archives <目录> --output <索引路径>` 生成本地候选索引。默认会读取最新正式版信息，提供 `--software-index` 可改读已有软件元数据。
3. `--publish` 会上传资源并回读候选索引，切换主索引前后都会复核引用的附件。只有原主索引在上传前就能独立提供双端资源且归档齐全，才会将它轮换为 `distribution-index.previous.json`。否则保留已有备份，只为缺项的平台查找替代条目。切换失败时脚本尝试恢复原索引。软件已正式公开但索引刷新失败时，单独运行 `python -B scripts/PublishResourceRelease.py --refresh-software --publish --output distribution-index.json` 即可沿用现有基础包重试。
4. 正式发布后运行 `python -B scripts/CheckDistributionIndex.py` 核对正式版、软件附件、工具和资源。手动预发布后应看到原正式版仍为 Latest，索引版本、附件和更新时间保持不变。

旧版归档已缺失时，如果同平台有可用的更高版本，脚本会从新索引中略去失效引用。若缺少当前最高版本且未提供同版或更新的归档，脚本会保留原索引并指出缺失文件，避免客户端意外降级。

常规发布无需清理。显式传入 `--prune-assets` 时，索引只保留每个平台的最高可用版本。脚本只清理退役备份中登记、现行主备索引均不引用的旧核心包。切换前的主索引不足 24 小时，脚本会把退役备份保留为 `distribution-index.retired-<UTC时间>-<随机标识>.json`。保留满 24 小时后，再次显式清理会重新核对归档归属和索引引用。中断操作留下的 `distribution-index.old-*.json` 不参与自动清理。

软件发布默认按名称、状态和字节数核对附件。资源上传遇到已有同名归档时会比对已有摘要或长度，避免同名覆盖。
