Friend NotInheritable Class OverviewSearchResult
    Public ReadOnly Property Title As String
    Public ReadOnly Property Subtitle As String
    Public ReadOnly Property Route As String
    Friend ReadOnly Names As String()
    Friend ReadOnly Keywords As String

    Friend Sub New(title As String, subtitle As String, route As String, names As String(), keywords As String)
        Me.Title = title
        Me.Subtitle = subtitle
        Me.Route = route
        Me.Names = names
        Me.Keywords = keywords
    End Sub
End Class

Friend Module OverviewSearch
    ' 语言随应用启动确定。首次搜索时只读侧栏和本地资源，不创建页面或访问 RPC。
    Private ReadOnly Index As New Lazy(Of List(Of OverviewSearchResult))(AddressOf BuildIndex)

    Private Function Normalize(value As String) As String
        Return Regex.Replace(value.Normalize(NormalizationForm.FormKC), "[^\p{L}\p{N}]", "").ToLowerInvariant()
    End Function

    Friend Function Find(query As String) As List(Of OverviewSearchResult)
        If String.IsNullOrWhiteSpace(query) Then Return Index.Value.ToList()
        Dim words = Regex.Split(query, "\s+").Select(AddressOf Normalize).Where(Function(w) w <> "").ToArray()
        If words.Length = 0 Then Return New List(Of OverviewSearchResult)
        Dim phrase = String.Concat(words)
        Return Index.Value.Where(Function(item) words.All(Function(word) item.Keywords.Contains(word))).
            OrderBy(Function(item)
                        If item.Names.Contains(phrase) Then Return 0
                        If item.Names.Any(Function(n) n.StartsWith(phrase, StringComparison.Ordinal)) Then Return 1
                        If item.Names.Any(Function(n) n.Contains(phrase)) Then Return 2
                        If Not item.Route.Contains("#"c) Then Return 3
                        Return 4
                    End Function).ToList()
    End Function

    Friend Sub Reveal(scope As FrameworkElement, anchor As String)
        Dim target = TryCast(scope.FindName(anchor), FrameworkElement)
        If target Is Nothing Then Return
        Dim parent = target.Parent
        While parent IsNot Nothing
            Dim card = TryCast(parent, MyCard)
            If card IsNot Nothing AndAlso card.IsSwapped Then card.IsSwapped = False
            parent = LogicalTreeHelper.GetParent(parent)
        End While
        ' 条件设置未出现时，定位到控制其可见性的选项，不自动更改配置。
        If Not target.IsVisible Then
            Select Case anchor
                Case "FrameRateCombo" : target = TryCast(scope.FindName("SourceCombo"), FrameworkElement)
                Case "ThemePresetPanel" : target = TryCast(scope.FindName("PageThemes"), FrameworkElement)
                Case "OptOptions", "FrameGen" : target = TryCast(scope.FindName("OptBar"), FrameworkElement)
            End Select
        End If
        target?.BringIntoView()
    End Sub

    Private Function BuildIndex() As List(Of OverviewSearchResult)
        Dim entries As New List(Of OverviewSearchResult)
        Dim english As New ResourceDictionary()
        If Not IsEnglish Then
            Try
                english.Source = New Uri($"/{GetType(DesktopSidebar).Assembly.GetName().Name};component/Localization/Strings.en-US.xaml", UriKind.Relative)
            Catch ex As IOException
                Trace.TraceWarning(ex.Message)
            End Try
        End If
        Dim sections As New Dictionary(Of String, String) From {
            {"appearance", "角色外观"}, {"camera", "相机增强"}, {"features", "增强功能"},
            {"settings", "设置"}, {"about", "关于"}
        }
        Dim aliases As New Dictionary(Of String, String) From {
            {"packages", "第三方模型 模型管理 模型预览 动作预览 皮肤 mods BEM preview modelpreview animationpreview"},
            {"sources", "下载模型 模型下载 夸克网盘 百度网盘 quark baidu"},
            {"visual", "去虚化 去模糊 透明 blur dither"}, {"outline", "轮廓 边线"},
            {"free", "相机 摄像机 镜头 视野 freecam camera"}, {"motion", "运镜 关键帧 keyframe"},
            {"mmd", "跳舞 舞蹈 动作播放 dance"}, {"model", "登录界面 标题画面 启动画面 splash login"},
            {"voice", "语音 声音 中配 日配 英配 韩配 dubbing"}, {"music", "背景音乐 BGM OmniMix"},
            {"combat", "伤害统计 战斗记录 DPS rDPS"}, {"ui", "UI 界面"},
            {"actions", "疾跑 奔跑 冲刺 sprint dash 洁尔佩塔 梨诺 祀"},
            {"media-screen", "投屏 视频 图片 轮播 capture video screen"},
            {"display", "画质 图形 graphics"}, {"gacha", "抽卡 抽数 保底 卡池 pulls"},
            {"weapon-appearance", "管理员 武器皮肤 endministrator"}, {"workshop", "模组下载 工坊 workshop"},
            {"paths", "游戏路径 游戏目录 Endfield.exe"}, {"loader", "加载器 loader"},
            {"shortcuts", "一键启动 桌面快捷方式 desktop shortcut"},
            {"project", "项目 版本 version"}, {"support", "赞助 捐赠 爱发电 donate"}
        }

        For Each page In DesktopSidebar.Routes
            Dim section = sections(page.Section)
            Dim pageName = If(page.Key = "model-settings", "外观设置", page.Title)
            Dim pageTitle = If(page.Key = "model-settings", TrSource(pageName), DesktopSidebar.RouteTitle(page.Key))
            Dim group = TrSource(section)
            Dim context = String.Join(" ", section, group, TryCast(english("Loc.Source." & section), String))
            Dim names = {pageName, pageTitle, TryCast(english(If(page.Key = "motion", "Loc.Sidebar.Motion", "Loc.Source." & pageName)), String)}
            AddEntry(entries, pageTitle, group, page.Key, names, aliases.GetValueOrDefault(page.Key, ""), context)
            For Each child In Controls.Where(Function(c) c.Page = page.Key)
                Dim caption = TrSource(child.Label)
                Dim childNames = {child.Label, caption, TryCast(english("Loc.Source." & child.Label), String)}
                AddEntry(entries, caption, group & "  ›  " & pageTitle, page.Key & "#" & child.Target, childNames,
                         child.Aliases, context & " " & String.Join(" ", names))
            Next
        Next
        Return entries
    End Function

    Private Sub AddEntry(entries As List(Of OverviewSearchResult), title As String, subtitle As String,
                         route As String, labels As String(), aliases As String, context As String)
        Dim names = labels.Concat(aliases.Split(" "c)).Where(Function(s) Not String.IsNullOrEmpty(s)).
            Select(AddressOf Normalize).Distinct().ToArray()
        Dim terms = context.Split(" "c, StringSplitOptions.RemoveEmptyEntries).Select(AddressOf Normalize)
        entries.Add(New OverviewSearchResult(title, subtitle, route, names, String.Join(" ", names.Concat(terms))))
    End Sub

    ' 子项复用界面文案和 x:Name。只负责定位，不触发开关、导入或安装。
    Private ReadOnly Controls As (Page As String, Target As String, Label As String, Aliases As String)() = {
        ("packages", "ImportButton", "导入 BEM / ZIP", "模型包 安装模型"),
        ("packages", "NewGroupButton", "新建分组", "模型分组 group"),
        ("model-settings", "SettingsPanel", "模型加载", "锁定高精度LOD 模型精度 加载速度优先 模型加载优化 loading speed"),
        ("model-settings", "OverlayPanel", "模型悬浮窗", "浮窗 快捷键 overlay hotkey"),
        ("model-settings", "ExperimentalPanel", "实验功能", "模型热切换 热更新 克隆模型支持 关闭模型校验 释放旧模型资源 强制应用模型修改 hotswap hotswapping hotswitch clone validation"),
        ("model-settings", "BackfillButton", "补全版本信息", "补全模型版本"),
        ("model-settings", "CreatorButton", "模型工具", "创作者工具 creator"),
        ("free", "PauseGameToggle", "启用时间冻结功能", "时停 暂停游戏 freeze"),
        ("free", "GlobalFovToggle", "全局视野", "FOV 视场角"),
        ("motion", "VmdCameraFileBox", "VMD 镜头文件", "镜头导入"),
        ("mmd", "MmdSquadFollowToggle", "队友跟跳", "小队 跳舞 squad teammates"),
        ("mmd", "MmdSceneCastToggle", "人群跟跳", "路人 NPC 群舞 crowd"),
        ("mmd", "MmdPlacementCombo", "站位方式", "作品站位 各自原地 允许移动 边走边跳 formation movement"),
        ("mmd", "MmdOverlayVisibleToggle", "进入游戏时显示悬浮窗", "浮窗 MMD悬浮窗 overlay"),
        ("mmd", "MmdImportButton", "导入作品", "作品库 舞蹈导入 VMD"),
        ("mmd", "MmdHotkeysPanel", "MMD 快捷键", "热键 hotkey"),
        ("model", "LogoThemeToggle", "自定义 Logo 与色带主题色", "开屏颜色"),
        ("model", "ReplacementToggle", "角色替换", "开屏角色 模型替换 动作"),
        ("voice", "NarrativeToggle", "替换剧情语音与口型", "剧情配音"),
        ("voice", "PacksCard", "自定义语音包", "bevoice 导入语音 配音包"),
        ("combat", "OverlayToggle", "启用战斗悬浮窗", "浮窗 DPS悬浮窗 overlay"),
        ("combat", "HideDamageNumbersToggle", "隐藏伤害数字", "伤害显示"),
        ("combat", "FolderButton", "历史记录", "战斗日志"),
        ("ui", "MobileUiToggle", "使用手机版 UI", "移动端UI mobile"),
        ("ui", "HideUidToggle", "隐藏 UID 水印", "去水印 隐藏水印 去除UID"),
        ("ui", "HideHudToggle", "HUD 显示", "隐藏界面 隐藏UI 隐藏HUD 快捷键 hidehud"),
        ("media-screen", "SourceCombo", "投屏来源", "窗口捕获"),
        ("media-screen", "FrameRateCombo", "捕获帧率", "capturefps captureframerate 投屏帧率"),
        ("media-screen", "ResolutionCombo", "输出分辨率", "画布大小"),
        ("display", "OptBar", "OptiScaler", "超分辨率 超采样 DLSS FSR XeSS"),
        ("display", "FrameGen", "帧生成", "插帧 补帧 framegen"),
        ("display", "OptOptions", "显示帧率", "FPS 帧数 帧率 framerate"),
        ("display", "ShadeBar", "ReShade", "滤镜 预设 着色器"),
        ("weapon-appearance", "ReplaceWeaponToggle", "武器外观", "武器替换"),
        ("weapon-appearance", "ReplaceEffectsToggle", "战斗与剑光特效", "水墨"),
        ("steam", "AutoToggle", "自动更新 ACF", "元数据 metadata"),
        ("steam", "StartButton", "国服启动", "Steam启动"),
        ("paths", "ConfigFolderButton", "配置目录", "配置文件"),
        ("paths", "LogButton", "运行日志", "log"),
        ("logging", "LogLevelCombo", "日志级别", "日志分级 调试 追踪 详细诊断日志 log level debug trace"),
        ("logging", "ExportLogsButton", "导出日志", "导出诊断 export logs"),
        ("logging", "ClearLogsButton", "清空日志", "清理日志 clear logs"),
        ("paths", "LauncherCombo", "官方启动器", "启动器路径"),
        ("paths", "LaunchArgumentsBox", "启动参数", "命令行"),
        ("loader", "ModeInjector", "内置注入器", "注入模式"),
        ("loader", "ModeXInput", "XInput 自启动", "安装XInput 更新XInput 卸载XInput XInput安装 XInput更新 xinput1_4.dll"),
        ("personalization", "PageThemes", "主题", "页面主题 皮肤"),
        ("personalization", "StartupAnimation", "启动动画", "开场动画"),
        ("personalization", "ThemePresetPanel", "主题配色", "颜色"),
        ("personalization", "LanguageCombo", "界面语言", "中文 英文 English"),
        ("personalization", "ThemeCombo", "明暗模式", "深色 浅色 夜间 dark light"),
        ("personalization", "PlainBackground", "背景", "背景图片 壁纸 wallpaper"),
        ("project", "CheckUpdates", "软件更新", "更新 检查更新 新版本"),
        ("project", "AutoResources", "游戏资源", "资源更新 资源包 回退"),
        ("project", "OpenRepository", "项目与交流", "GitHub Discord QQ群")
    }
End Module
