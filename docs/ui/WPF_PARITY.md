# WPF 功能对照与回归记录

基线为 WinUI 4.3.6（`main` 与 `origin/main` 均为 `6dd0b729`）。对比起点为 4.3.1（`8a7cf68b`）。本轮以 `dev/wpf` 的发布包和独立 Host 为对象。Core 直接编译 WinUI 的共享模型和服务，RPC 及 WPF 控件仍需分别验证。

## 主线新增功能

| WinUI 入口 | WPF 入口和后端 | 本轮结果 |
| --- | --- | --- |
| 配音语言 → 自定义语音包 | FeatureVoicePage → `voice.listPacks/importPack/setPackEnabled/movePack/removePack` | 统一管理语气词和档案语音。支持启停、调序和按条目合并，显示版本与生效数。列表上方的已启用包优先，全部停用时保留安装文件并清理运行目录。已覆盖调序、同 ID 更新和失败回滚。未验证游戏内播放。 |
| 自定义模型 → 强制应用 | AppearancePage → `model.listPackages/setSetting` → `forceApply` | 已补齐默认关闭的独立开关，页面显示风险和重启提示。10 项外观设置均完成修改、重启回读和恢复。未在游戏里开启实验功能。 |

## 各页核对

下表中的配置验证覆盖文件落盘和重新启动 Host 后回读。未在用户游戏目录部署组件，也未使用真实账号执行同步。

| WinUI 功能 | WPF 页面 | 后端及已核对行为 | 待验证或差异 |
| --- | --- | --- | --- |
| 主页、启动 | OverviewPage | 总览底部启动栏使用 `loader.sync` 和 `game.getStatus`，Steam 集成配置完成后显示并列启动按钮。隔离环境验证 26 个快捷跳转、排序落盘、模型详情、XInput 锁定和 Steam 按钮显隐。 | 实际启动、返回游戏窗口、Steam 账号启动 |
| 开屏角色和动作 | FeatureModelPage | 原版男、女、未选择性别通过 `mod.OriginalTitleGender` 保存，开屏模块在常规模块加载前应用，支持外部启动器配合 XInput。自定义角色继续使用 `actions.listPresets/selectPreset`，保留上一套动作和缩放。 | 游戏内开屏、登录回写、动作过渡 |
| 自由视角、描边、MMD | FeatureCameraPage | `config.patch`、`mmd.*`。四槽独立保存，运镜、衣物物理、手输 VMD 路径已接线。首次导入设为默认，删除默认作品清空引用。验证导入、偏移、删除 | 实际播放、切页时失焦和滚动 |
| 显示增强 | FeatureDisplayPage | `display.Backend` 默认 Disabled。回读 Fsr31 可选中对应项，部署状态按枚举名返回 | 不同 GPU、安装和卸载 |
| 界面增强 | FeatureUiPage | 移动界面、隐藏 UID、隐藏 HUD 开关联动。关闭最后一项后重读，模块不再受相机开关影响。长组合键通过 | 游戏内快捷键响应 |
| 角色配音 | FeatureVoicePage | `voice.listCharacters` 返回 38 名角色和默认规则。规则保存联动资源目录，游戏路径无效时保留原规则 | 真实语言包生成与试听 |
| 音乐集成 | FeatureMusicPage | `omnimix.getStatus` 和配置读写。诊断默认关，改其他配置后仍为关 | 注册、音频切换 |
| 动作增强 | FeatureActionsPage | 三名角色的冲刺开关、清理和质量设置均可保存 | 游戏内动作 |
| 会客室媒体屏 | FeatureMediaScreenPage | `mod.MediaScreen.*` 读取和保存来源、画面、音量、快捷键 | 窗口采集、音画播放 |
| 管理员外观 | FeatureWeaponAppearancePage | `mod.WeaponAppearance.*` 默认关闭。武器、角色、特效选项均可回读 | 游戏内显示 |
| 角色外观与创作 | AppearancePage、BemComposeWindow | 已用隔离副本核对卡片、封面、收藏、分组启停、冲突确认、组合来源分析与 WebView2 预览及保存 | WPF 目前打开创作者终端。WinUI 的工程、工作区、转换、解包、打包、合集向导仍有差距。实机热切换和组合产物的游戏内效果待验证 |
| 寻访 | FeatureGachaPage | `gacha.import/export/webSnapshot` 空记录和合成非空记录均已测，重复导入按序号去重 | 联网同步 |
| 战斗 | FeatureCombatPage | `combat.list/get/analyze/remove` 使用合成记录验证读取、时长分析及删除 | 实战数据、网页分析 |
| 创意工坊 | FeatureWorkshopPage | 内嵌 WebView2，支持返回、刷新、系统浏览器打开当前工坊页面。外观下载提供工坊、夸克、百度和 Discord 入口，无需 RPC 加载网页 | 已验证真实页面、滚动、缩放与返回，账号登录和完整下载待验证 |
| 设置 | SettingsPage | 路径、启动选项、语言、主题、Steam 偏好可重读。修正部署状态显示及语言设置与本地启动偏好脱节 | 英文词典为空。深浅色设置的应用和重启效果、Steam 操作仍需复测 |
| 关于与资源 | AboutPage | `resources.getStatus` 可读。接入自动检查开关，版本查询使用单独连接 | 实际网络更新、取消、恢复。免责声明可查看，未增加强制首次确认 |

## 回归与界面检查

- `scripts/Test-HostRpc.ps1` 先构建后等待管道，15 个页面查询通过。`ui/tests/Test-SharedHostRpc.py` 在发布版 Host 上通过双客户端、通知、描边槽位、部署状态、预设、语音包、模型、战斗、寻访和 MMD 测试。运行时传入 Host 路径，可选第二个参数为含测试模型的安装目录。
- `ui/tests/NextConfiguration` 和 `ui/tests/ModelOverlaySettings` 通过。后者补回对基线表的编译引用，61 项检查通过。
- 一次性隔离检查遍历 `ApplyKnownPatch` 的 171 个键，逐项写入并立即回读，再批量重启回读，恢复后再次重启，无差异。使用模拟安装目录及测试数据。退役的两项 VMD 描边写入已移除，保留四槽角色描边。
- 15 个 WPF 页面加载通过。以 650 × 540 逻辑像素对内容区进行 100%、125%、150% 离屏渲染，含 5 个相机分区。实测镜头平滑 45% 写为 0.45、三号位不透明度 62% 写为 0.62、位移 150% 写为 1.5、音量 75% 写为 0.75。手输路径、长组合键、角色和下拉框均触发了保存。
- 语言字典原本相对入口程序加载，独立测试时弹出资源错误。已改为定位到 WPF 程序集，并验证中英文资源可加载。默认主题字典位于 `ui/BetterEndfieldNext.Wpf/Themes/Default.xaml`。禁用文字、控件圆角、卡片、标题及间距已开始共用资源。
- 离屏渲染没有覆盖完整窗口、多显示器切换、真实鼠标键盘操作及弹窗焦点。继续按[任务清单](WPF_TASKS.md)逐页检查；P1 保持进行中。
