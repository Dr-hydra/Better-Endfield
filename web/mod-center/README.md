# 终末地下载站 / Better Endfield Downloads

独立部署的终末地社区下载站，提供中英双语界面，沿用仓库 Web 的 Preact、米白/深色主题、侧栏和黄色强调色。与 Toy 和战斗统计业务独立。

作者可以使用 GitHub 或邮箱验证码登录，自助提交外部下载地址。普通作者必填名字、类型、链接；开通文件上传的账号可以用本站文件替代下载链接。版本名字、图片、介绍和更新说明均可选；不设置发布审核，不按地区屏蔽访问。

## 发现作品与分类

一级分类固定为角色 MOD、武器 MOD、其他 MOD、第三方模块。角色和武器可多选，武器还能按类型筛选。同一组内多个选项按“任一匹配”查询，与关键词、一级分类、可见性共同生效。适用对象可留空（未分类），也可显式选择通用。

构建时从项目战斗词典和模型名称表生成 `shared/targets.json` 和图标，武器同名同图的变体共享基础条目。首次升级时，后端在一个事务里建立 `resource_targets` 并按旧分类、标题、上传文件名和介绍归类。后续由上传者选择。作者和管理员可以在作品详情调整分类，不改动版本、作者或更新时间。

首页公告在 `shared/announcements.json` 维护，支持中英文本、站内目录和 HTTPS 跳转。更新后重新构建部署。轮播支持暂停、触屏滑动、左右方向键和减少动态效果偏好。目录与编辑器显示站内上传图片的 WebP 缩略图，详情页保留原图。外部封面链接仅用于详情页，服务端不抓取作者提供的网址。

## 管理员删帖与用户封禁

- 管理员可在作品详情页使用「管理隐藏」（可恢复）或「管理员删除作品」（永久删除作品、历史发布记录、评论、点赞以及不再被引用的站内上传文件）。
- 管理员可在作品详情页、评论区或「管理作品 → 用户封禁」中封禁/解封用户（不能封禁管理员账号）。封禁会立即清空该用户的现有会话并阻止其通过原 GitHub ID 或已绑定邮箱再次登录，同时可选将其公开作品设为管理员隐藏、清空其全部评论。解封后用户可重新登录，但已隐藏作品仍需管理员手动恢复。

## 作品隐藏

作者可以隐藏和恢复自己的作品；管理员可以隐藏任何作品并填写选填提示原因。管理隐藏优先于作者状态，作者不能解除管理隐藏，修改介绍或新增版本也不会更改隐藏状态。两种隐藏状态同时存在时，管理员可选择「仅解除管理隐藏」，让作品继续保持作者隐藏。选择「取消作者隐藏并公开」会同时清除两种隐藏状态。

隐藏作品不进入公开列表、搜索结果或分类计数，普通访问者打开旧详情链接会看到隐藏提示；详情、评论和本站上传文件接口同时限制访问。作者仍可在「我的发布」中查看和编辑隐藏作品，管理员在「管理作品」中查看所有作品并按状态筛选。作品、评论、点赞和文件记录继续保留；作者或管理员登录后仍可查看。

管理账号通过 `ADMIN_GITHUB_IDS` 配置稳定 GitHub 数字 ID，当前为 Dr-hydra（116339679），与文件上传权限分别配置。未设置该变量的旧部署沿用文件上传账号列表，便于升级。

## 评论、点赞与文件

作品详情提供公开评论区；评论和点赞需要登录。每个账号对同一作品只有一个赞，可以取消。评论最多 2000 字符，每小时 20 条、两次间隔至少 15 秒，作为纯文本展示；评论者可删除自己的评论，作品作者可删除本作品下的评论，管理员可删除任何评论。

所有登录作者可以上传 JPG、PNG、WebP 展示图，每作品最多 6 张、单张 10 MB。第一张作为封面，发布表单支持预览、移除和调整封面。原有封面链接保留作为未上传展示图时的备用封面。

作品文件上传仅开放给 `FILE_UPLOAD_GITHUB_IDS` 配置的稳定 GitHub 数字 ID，不依据昵称或前端字段判断。当前服务器仅开通 Dr-hydra（116339679）。单文件 500 MB，流式写入磁盘；新版本保留历史文件，下载支持 Range 续传。网站不执行上传文件，文件下载使用 attachment 与 application/octet-stream。

上传目录默认在数据库同级的 `uploads` 中，也可用 `UPLOAD_DIRECTORY` 配置；容器内为 `/data/uploads`。单账号图片额度为 1 GB，全部上传文件总额度为 25 GB，同时最多 4 个上传（同一账号最多 2 个）。同账号未发布上传最多 30 份；超过 24 小时仍未被作品或版本使用的上传由后台清理。账号级作品文件额度已实现但暂不启用（`storageQuotas.accountFileBytes` 置为 `null`）。备份需要同时包含一致的 SQLite 快照和上传目录。

## 感谢名单

感谢名单的维护表在 `supporters.json`，构建脚本会生成只包含排序后姓名的 `src/supporters.generated.ts`；金额、日期和来源不会进入浏览器资源。每条记录可以填写姓名、金额、日期和来源；页面会合并同名记录后按累计金额排序，只显示姓名，不显示金额或内部排序。没有可识别姓名的记录把 `name` 留空，页面会显示为“匿名 / Anonymous”。增量更新时追加记录并更新表格顶部的 `cutoffDate`，然后运行 `npm run mods:build` 即可。

## 本地开发

需要 Node.js 24（后端使用内置 `node:sqlite`）。在 `web` 目录执行：

```powershell
npm ci
npm run mods:build
npm run mods:test
npm run mods:serve
```

访问 `http://127.0.0.1:9017/endfield/`。本地未配置 GitHub 时只开放浏览与表单预览，不开放匿名发布。表单草稿只保存在当前浏览器。

热更新开发可另开终端运行 `npm run mods:dev`，后端的 `PUBLIC_URL` 应设为 `http://127.0.0.1:5174/endfield/`，然后访问该地址。

## 数据与版本

- SQLite 保存用户、会话、作品和发布记录。GitHub 用户数字 ID 绑定站内账号，改昵称不会改变归属。
- 自助发布必填名字、枚举类型和 HTTP(S) 下载链接。纯文本正文保留换行；页面不执行作者 HTML。
- 历史版本按发布顺序排列，版本名字可以留空；填写的版本名字在同一作品内不能重复。
- 更新下载链接或版本名字时新增发布记录；修改作品介绍不会新增记录。外部文件内容由作者托管，站点只记录链接。
- 写入验证登录、作品归属、Origin 和 CSRF；作者写入限制为每小时 60 次。GitHub 授权包含浏览器绑定的单次 state 和 PKCE；授权 token 不存入数据库。

## 当前部署

[创意工坊](https://endfield.03250799.xyz/endfield/) 由 ARM 上的 Docker Compose 运行，通过 Cloudflare Tunnel 访问。主机数据目录为 `/srv/endfield/data`。部署、恢复、独立网盘同步和版本发布交接见 [ARM 运维说明](../../docs/web/MODCENTER_ARM.md)。

## 开通 GitHub 登录

在 GitHub Settings → Developer settings → OAuth Apps → New OAuth App 创建应用：

- Application name：`Endfield Downloads`（可以自行改名）。
- Homepage URL：`https://endfield.03250799.xyz/endfield/`。
- Authorization callback URL：`https://endfield.03250799.xyz/endfield/auth/github/callback`。
- 使用精确回调匹配，关闭 wildcard matching。不需要仓库访问权限或 Device Flow。

在服务器编辑配置，填入 Client ID 和 Client Secret：

```sh
sudoedit /etc/endfield-workshop/app.env
sudo docker compose -f /opt/endfield-workshop/web/mod-center/deploy/compose.yml up -d app tunnel
```

不要把 Client Secret 放到前端、Git 或聊天记录。凭据未填时，服务仍可浏览，真实 GitHub 登录和发布保持关闭。

## 开通邮箱登录

邮箱登录不保存用户密码，用户提交邮箱后收到六位验证码，10 分钟有效，只能使用一次。验证码绑定申请时的浏览器，最多允许五次验证尝试；每个邮箱每 15 分钟最多发送三次，每个 IP 每 15 分钟五次，网站每天最多发送 100 封。

已有 GitHub 作者可以在「我的发布」中验证并绑定邮箱，之后通过邮箱登录仍管理原来的作品。直接通过未绑定的邮箱登录会建立新账号，不根据第三方邮箱自动合并账号；公共作者资料不展示邮箱。

邮件通过 SMTP 发送。起步可准备专用 QQ 邮箱，在邮箱设置中开启 SMTP 并生成授权码；无需自建邮件服务器或购买域名。使用 OCI Email Delivery 等域名邮件服务时，按服务商要求配置发件域名和 SPF/DKIM。

在服务器编辑 `/etc/endfield-workshop/app.env`，填写 SMTP 配置：

```sh
sudoedit /etc/endfield-workshop/app.env
sudo docker compose -f /opt/endfield-workshop/web/mod-center/deploy/compose.yml up -d app tunnel
```

填写 `SMTP_HOST`、`SMTP_PORT`、`SMTP_USER`、`SMTP_PASS` 和 `SMTP_FROM`。QQ 邮箱示例：

```dotenv
SMTP_HOST=smtp.qq.com
SMTP_PORT=465
SMTP_USER=专用发信邮箱@qq.com
SMTP_PASS=QQ邮箱生成的SMTP授权码
SMTP_FROM=专用发信邮箱@qq.com
```

配置完成后，登录窗口会自动显示邮箱入口；未配置 SMTP 时不会显示邮箱登录。建议使用专用发件地址和应用专用密码，不要把邮箱主密码提交到仓库或聊天中。
