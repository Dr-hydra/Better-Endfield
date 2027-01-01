# 创意工坊 ARM 部署与恢复

工坊入口为 [https://endfield.03250799.xyz/endfield/](https://endfield.03250799.xyz/endfield/)。2026-12-24 已从 AMD 切至 ARM 单机。原站停用写入、定时同步和隧道连接器。原 IP 的工坊路径返回 410，其他 HTTPS 业务继续运行。旧主备脚本不再适用，旧镜像目录仅保留迁移时间点的数据。

## 服务与目录

| 位置 | 内容 |
| --- | --- |
| `/opt/endfield-workshop/web` | 包管理清单和工坊部署文件 |
| `/etc/endfield-workshop/app.env` | 网站环境，参考 `web/mod-center/deploy/environment.example` |
| `/etc/endfield-workshop/backup.env` | 只包括 `PUBLIC_URL`、`FILE_UPLOAD_GITHUB_IDS`、`ADMIN_GITHUB_IDS` |
| `/etc/endfield-cloudflared/token` | 只读挂载给隧道 |
| `/srv/endfield/data` | SQLite、WAL、uploads 和可再生缩略图，网站独占写入 |
| `/srv/endfield/sync` | 私有配置、授权状态、同步账本、备份压缩包 |
| `/srv/endfield/openlist` | 夸克适配器独享的 OpenList 配置，按需启动 |
| `/srv/be-release/work/drive-outbox` | 只包含 GitHub 成功发布后的附件，网盘服务只读 |

应用和同步进程使用 UID/GID 10001。OpenList 数据目录使用 1001。应用只向宿主回环地址映射 9017，隧道与应用共享网络命名空间，远程路由指向 `http://127.0.0.1:9017`。网盘服务使用另一张 Docker 网络，不能访问签名密钥和网站登录配置。网盘失效不影响浏览、发布或下载。

## 更新

在仓库 `web` 下使用 Node 24 执行 `npm ci`、`npm run mods:test` 和 `npm run mods:build`。从仓库根执行 `python -m unittest discover -s web/mod-center/sync`。上传 `web/package.json`、`web/package-lock.json` 以及 `web/mod-center` 下的 `dist`、`shared`、`server`、`sync`、`deploy`，保留目录层级。不要复制开发机 node_modules 或任何本地状态。Docker 构建会在 ARM 上安装对应架构的依赖。更新时不能覆盖主机数据、凭证和同步账本。

以下命令在 ARM 上执行。已配置夸克时，在需要同时启动它的命令中加 `--profile quark`。

```sh
cd /opt/endfield-workshop/web/mod-center/deploy
sudo docker compose config -q
sudo docker compose build app sync
sudo docker compose up -d --wait
sudo docker compose ps
curl -fsS http://127.0.0.1:9017/endfield/api/health
curl -fsS https://endfield.03250799.xyz/endfield/api/health
```

单独更新网盘服务可用 `sudo docker compose up -d --build --no-deps sync`。更新应用后确认隧道仍与当前应用容器共享网络。切换数据库前先停写。不要在两个主机上同时运行可写副本。

## 双网盘

只从 `releases.file_id` 和站内上传表取文件，不访问外链。以下三个目录是同级目录。

- **Better Endfield 创意工坊** 可整目录分享。结构为分类、可选武器类型、适用对象、作品、版本、原文件名。作品名带短 ID，版本目录带发布序号。路径保留原名，遇到网盘不支持的字符或超长名称会转换。多个对象各有一份。没有图片、链接说明或网站备份。
- **Better Endfield** 沿用已有软件发布目录，去掉 Git 标签开头的 v。例如 `v4.1.9` 对应 `Better Endfield/4.1.9/`，版本目录内直接放发布附件。保留原有版本和手动上传的文件。
- **Better Endfield 系统备份** 保持私有。包含数据库、图片增量包、按上传 ID 保存的作品文件和移出公开目录的旧文件。切勿分享它或三个目录的父级。

首次配置只在 ARM 上进行。把 `../sync/config.example.json` 安装到 `/srv/endfield/sync/config.json`，属主 10001，权限 0600。已存在时只编辑对应项。每家可以独立启用。配置变更会在下一轮读取。不要在工坊、仓库、工作流或日志中放账号凭证。

- 百度 OAuth 模式使用本人应用的 `client_id`、`client_secret`、`refresh_token` 和获授权的根路径。默认 `/apps/BetterEndfield` 要与实际应用匹配。使用开放平台的预上传、分片和合并接口。分片校验由上传协议要求。
- 百度也可以选择 `auth=cookie`，通过 [BaiduPCS-Py](https://github.com/PeterDing/BaiduPCS-Py) 访问本人的网盘，不需要开放平台应用。Cookie 模式的 `root` 默认是 `/`。客户端关闭附带的跨服务账号信息查询，仅使用网盘 HTTPS 文件与容量接口。Cookie 模式按原文件流式上传，回读路径、文件 ID 和大小后才记为完成。网页登录态可能失效，重授权时请使用原账号。不要把 Cookie 放在命令行参数或聊天记录中。
- 夸克使用隔离的 OpenList Quark 驱动。先执行 `sudo docker compose --profile quark up -d quark`，再配置已授权账号的 `cookie`、目标父目录 `parent_fid`（0 为账号根目录）。连接器不映射公网端口，首次启用自动初始化并挂载。此驱动依赖登录态，可能需要重新授权，暂不提供剩余容量读数。不要与其他应用共用此实例。
- 设置对应 `enabled` 为 true 后开始首次同步。替换授权后使用 `reconnect --drive baidu` 或 `reconnect --drive quark`。同一账本只对应一个账号及根目录。更换账号时先停用该网盘，另存旧账本和连接器数据，重新初始化。

### 交互授权

部署目录中执行 `sudo install -m 700 -o root -g root workshop-auth /usr/local/sbin/workshop-auth`，随后可在 SSH 终端运行以下命令。百度任选一种方式。验证通过后会立即启用对应的后台同步，系统不会自动创建公开分享。

```sh
sudo /usr/local/sbin/workshop-auth baidu-cookie
sudo /usr/local/sbin/workshop-auth baidu
sudo /usr/local/sbin/workshop-auth quark
sudo /usr/local/sbin/workshop-auth status
```

授权助手使用不回显输入。百度 Cookie 模式只保存 PCS 所需的会话字段，支持在同一账号上重新授权。凭证配置在服务器端以明文保存，使用 0600 权限，排除在镜像、Git 和业务备份之外。

### 命令行

在上面的部署目录执行。可选 `--drive baidu` 或 `--drive quark`。状态、重试、手动同步都在服务端运行。

```sh
sudo docker compose exec -T sync python3 sync/workshop.py preview
sudo docker compose exec -T sync python3 sync/workshop.py status
sudo docker compose exec -T sync python3 sync/workshop.py capacity
sudo docker compose exec -T sync python3 sync/workshop.py sync
sudo docker compose exec -T sync python3 sync/workshop.py retry
sudo docker compose exec -T sync python3 sync/workshop.py full
sudo docker compose exec -T sync python3 sync/workshop.py backup
```

`preview` 只输出计划数量与字节数，`status` 查看待处理项和最近失败。后台按网盘独立轮询，先处理撤下任务，再处理发布附件、工坊文件和备份。普通同步只传新增项，失败后退避重试。手动 `retry` 跳过等待，`full` 还会重新核对已同步文件并补传缺失文件。遇到同名的非托管文件会报告冲突。隐藏、整件作品删除、改名和重分类会在下一次成功同步后把旧文件移入私有目录，已转存的副本不受影响。授权过期期间如需立即撤下内容，应在网盘侧暂停分享。

### 作者删除历史版本

此功能需要更新 `app` 和 `sync`。若分批升级，先更新 `sync`，它兼容旧库。作者确认删除站内文件版本时，网站在同一事务中移除记录并将作品 ID、发布序号、上传 ID 写入 `deleted_release_files`。两个网盘可能在不同时间恢复连接，请保留这张表和各自的同步账本。

同步服务只处理账本中已退出公开目录计划的文件。匹配作品短 ID、发布序号和上传 ID 后，逐份核对远端文件标识与大小，删除对应的公开文件并回查。标识或大小变化时保留文件并报告冲突。上传中断、缺少已确认标识时沿用移入私有目录的流程。同步不会递归删除版本目录、清空回收站或删除私有备份，也不会访问外部链接。

### 备份和恢复

每天 UTC 首次检查时生成 SQLite 在线快照并压缩，`backup` 可以立即执行。快照移除活动会话、验证码、OAuth 临时状态和未发布上传。配置只备份白名单项及共享分类数据。图片按上传 ID 增量打包，原始作品文件单独同步。未授权时本地照常生成 ZIP，原始文件仍在服务器的 uploads 下。数据库快照在本地按最近 7 天、随后 4 周和约 6 个月轮换。云端历史备份不会自动清空。

恢复时先停掉同步、隧道与网站。在服务器上将一个数据库 ZIP 解到独立临时目录。解开所有相关图片增量包到新 `uploads` 目录，按数据库 `uploads` 表把私有 `files` 下对应 ID 的文件放入同一目录。使用 SQLite 的 `PRAGMA integrity_check`、`PRAGMA foreign_key_check`，逐项核对文件大小。保留原目录，将验证过的目录作为新的 `/srv/endfield/data`，属主 10001，不能混入旧 WAL、SHM。单独恢复服务器密钥与登录配置。先启动网站检查数据，再启动隧道与同步。账号需重新登录。

## GitHub 版本发布

签名服务从镜像内执行发布脚本。仓库更新发布逻辑时，需要将 `scripts/PublishRelease.py`、`scripts/PublishResourceRelease.py`、`scripts/BuildResourcePacks.py` 对应的变更同步到签名主机的 `/srv/be-release/upstream/`，在没有进行中的签名任务时重建并重启 `be-release`。单独更新工坊或推送版本标签不会更新这些脚本。

从 4.4.5 起，刷新分发索引只要求 Windows 和 Android 两类核心资源。使用隔离测试确认仅有双端核心包时可刷新，旧预览包记录不会写回，缺少任一端核心包仍会报错。保留历史附件和应用内置预览器的构建检查。

工作流仍只在版本标签推送时发布。Windows、Android、工具附件继续交给原签名主机。签名服务在 GitHub 发布成功之后、清理本次收件目录之前调用 `sync/release_outbox.py`，仅交接本次发布清单里的成品。它在同一文件系统内创建硬链接，整批就绪后才改名入队。交接失败会记录警告，不回滚 GitHub。网络上传在独立服务进行，不能用 queued 判断已上传。每次入队时清理超过 30 天的本地旧批次，不删除云端版本。

签名主机的私有部署目录由仓库忽略。重建时将 `release_outbox.py` 放在 `sign_server.py` 旁边并随镜像复制，环境变量 `BE_RELEASE_DRIVE=1` 开启交接。在成功分支、清理 session 前保留以下调用。置 0 可单独关闭。

```python
try:
    from release_outbox import queue_drive_release
    result["drive"] = queue_drive_release(tag, session, result["components"], WORK)
except Exception as error:
    print("Drive handoff unavailable:", type(error).__name__, flush=True)
    result["drive"] = "failed"
```
