Imports System.Globalization
Imports System.Text.Json
Imports Microsoft.Win32

''' <summary>
''' 「设置」页右页。原先走 <c>schema.getPage</c> 动态渲染，现已改为固定页面。
''' <para>
''' 五个分区走侧栏：运行路径 / 加载方式 / Steam 集成 / 桌面快捷方式 / 个性化。
''' 「个性化」中的页面主题、配色与背景走本地 Settings。
''' 语言与明暗模式走 <c>app.Language</c> / <c>app.Theme</c>。
''' </para>
''' </summary>
Partial Public Class SettingsPage
    Inherits MyPageRight

    Private ReadOnly Backend As DesktopRpc
    Private Loading As Boolean
    Private AppConfig As JsonElement
    Private PathsInfo As JsonElement
    Private LauncherHistory As New List(Of String)
    Private SteamLibraries As String()

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        LanguageCombo.SelectedValuePath = "Tag"
        ThemeCombo.SelectedValuePath = "Tag"
        LauncherCombo.SelectedValuePath = "Tag"
        SteamLibraryCombo.SelectedValuePath = "Tag"
        If PageTheme.UseBA Then
            BaPageTheme.Checked = True
        Else
            DefaultPageTheme.Checked = True
        End If
        BindEvents()
    End Sub

    Private Sub BindEvents()
        AddHandler ScanButton.Click, Async Sub(sender, e) Await ScanPathsAsync()
        AddHandler ConfigFolderButton.Click, Sub(sender, e) OpenFolder(DesktopRpc.ValueText(PathsInfo, "configurationDirectory"))
        AddHandler LogButton.Click, Sub(sender, e) OpenFile(DesktopRpc.ValueText(PathsInfo, "logPath"))
        AddHandler BrowseGameButton.Click, Async Sub(sender, e) Await BrowseGame()
        AddHandler BrowseLauncherButton.Click, Sub(sender, e) BrowseLauncher()
        AddHandler RemoveLauncherButton.Click, Async Sub(sender, e) Await RemoveLauncherAsync()
        AddHandler LauncherCombo.SelectionChanged, Async Sub(sender, e) Await OnLauncherChangedAsync()
        AddHandler BypassLauncherToggle.Change, Async Sub(sender, user) Await OnBypassChangedAsync(sender, user)
        AddHandler LaunchArgumentsBox.LostKeyboardFocus, Async Sub(sender, e) Await CommitLaunchArgumentsAsync()
        AddHandler GamePathBox.LostKeyboardFocus, Async Sub(sender, e) Await CommitGamePathAsync()

        AddHandler ModeNone.Check, Async Sub(sender, e) Await OnLoaderModeChangedAsync("none")
        AddHandler ModeInjector.Check, Async Sub(sender, e) Await OnLoaderModeChangedAsync("injector")
        AddHandler ModeXInput.Check, Async Sub(sender, e) Await OnLoaderModeChangedAsync("xinput")
        AddHandler InstallXInputButton.Click, Async Sub(sender, e) Await RunActionAsync("xinput.install")
        AddHandler UninstallXInputButton.Click, Async Sub(sender, e) Await RunActionAsync("xinput.uninstall")

        AddHandler SteamDetectButton.Click, Async Sub(sender, e) Await DetectSteamAsync()
        AddHandler SteamPathBox.LostKeyboardFocus, Async Sub(sender, e) Await CommitSteamPathAsync()
        AddHandler SteamLibraryCombo.SelectionChanged, Async Sub(sender, e) Await CommitSteamLibraryAsync()
        AddHandler SteamAutoUpdateToggle.Change, Async Sub(sender, user) Await OnSteamToggleAsync("app.SteamIntegration.AutoUpdateMetadata", sender, user)
        AddHandler SteamAdminToggle.Change, Async Sub(sender, user) Await OnSteamToggleAsync("app.SteamIntegration.LaunchAsAdministrator", sender, user)
        AddHandler SteamFetchButton.Click, Async Sub(sender, e) Await RunSteamAsync("steam.fetchMetadata")
        AddHandler SteamImportButton.Click, Async Sub(sender, e) Await ImportSteamMetadataAsync()
        AddHandler SteamPreviewButton.Click, Async Sub(sender, e) Await PreviewAcfAsync()
        AddHandler SteamApplyButton.Click, Async Sub(sender, e) Await ApplySteamAsync()
        AddHandler SteamRestoreButton.Click, Async Sub(sender, e) Await RunSteamAsync("steam.restore")
        AddHandler SteamCopyButton.Click, Async Sub(sender, e) Await CopyLaunchCommandAsync()
        AddHandler SteamStartButton.Click, Async Sub(sender, e) Await RunSteamAsync("steam.launch")
        AddHandler SteamSyncAdminButton.Click, Async Sub(sender, e) Await RunSteamAdminAsync("steam.syncAdministrator", True)
        AddHandler SteamRestoreAdminButton.Click, Async Sub(sender, e) Await RunSteamAdminAsync("steam.restoreAdministrator", False)

        AddHandler AppShortcutButton.Click, Sub(sender, e) CreateAppShortcut()
        AddHandler GameShortcutButton.Click, Async Sub(sender, e) Await CreateGameShortcutAsync()

        AddHandler LanguageCombo.SelectionChanged, Async Sub(sender, e) Await OnLanguageChangedAsync()
        AddHandler ThemeCombo.SelectionChanged, Async Sub(sender, e) Await OnThemeChangedAsync()

        AddHandler DefaultPageTheme.Check, Sub() Settings.Set("UiPageTheme", "Default")
        AddHandler BaPageTheme.Check, Sub() Settings.Set("UiPageTheme", "BA")

        AddHandler RadioTheme15.Check, Sub(sender, e) OnPresetChecked(15)
        AddHandler RadioTheme0.Check, Sub(sender, e) OnPresetChecked(0)
        AddHandler RadioTheme1.Check, Sub(sender, e) OnPresetChecked(1)
        AddHandler RadioTheme5.Check, Sub(sender, e) OnPresetChecked(5)
        AddHandler RadioTheme7.Check, Sub(sender, e) OnPresetChecked(7)
        AddHandler RadioTheme9.Check, Sub(sender, e) OnPresetChecked(9)
        AddHandler RadioTheme10.Check, Sub(sender, e) OnPresetChecked(10)
        AddHandler RadioThemeCustom.Check, Sub(sender, e) OnPresetChecked(14)
        AddHandler SliderHue.Change, Sub(sender, user) OnHslChanged()
        AddHandler SliderSat.Change, Sub(sender, user) OnHslChanged()
        AddHandler SliderLight.Change, Sub(sender, user) OnHslChanged()
        AddHandler SliderWindowTrans.Change, Sub(sender, user) OnWindowTransChanged()
        AddHandler SliderControlOpacity.Change, Sub(sender, user) OnControlOpacityChanged()
        AddHandler SliderBgOpacity.Change, Sub(sender, user) OnBackgroundChanged()
        AddHandler SliderBgClarity.Change, Sub(sender, user) OnBackgroundChanged()
        AddHandler BtnSelectBg.Click, Sub(sender, e) SelectBackgroundImage()
        AddHandler BtnResetBg.Click, Sub(sender, e) ResetBackgroundImage()
    End Sub

#Region "分区切换与加载"

    ''' <summary>侧栏切分区。个性化各项共用一页， colors / background 也指向这一页。</summary>
    Friend Sub ShowSection(section As String)
        SectionPaths.Visibility = If(section = "paths", Visibility.Visible, Visibility.Collapsed)
        SectionLoader.Visibility = If(section = "loader", Visibility.Visible, Visibility.Collapsed)
        SectionSteam.Visibility = If(section = "steam", Visibility.Visible, Visibility.Collapsed)
        SectionShortcuts.Visibility = If(section = "shortcuts", Visibility.Visible, Visibility.Collapsed)
        SectionPersonalization.Visibility =
            If(section = "personalization" OrElse section = "colors" OrElse section = "background" OrElse section = "appearance",
               Visibility.Visible, Visibility.Collapsed)
        'Steam 自动更新只在 Steam 分区可见时轮询，离开就停。
        If section = "steam" Then StartSteamTimer() Else StopSteamTimer()
        PanBack.ScrollToTop()
    End Sub

    Friend Async Function LoadAsync() As Task
        If Not Backend.Connected Then Return
        Loading = True
        Try
            AppConfig = Await Backend.CallAsync("config.get")
            PathsInfo = Await Backend.CallAsync("paths.info")
            BuildLanguages()
            BuildThemes()
            ApplyPaths()
            ApplyLoaderMode()
            Await RefreshSteamAsync()
        Finally
            Loading = False
        End Try
        RefreshPersonalization()
        StartSteamTimer()
    End Function

    Private Function AppSection() As JsonElement
        Return DesktopRpc.Field(AppConfig, "app")
    End Function

#End Region

#Region "运行路径"

    Private Sub ApplyPaths()
        Dim app = AppSection()
        GamePathBox.Text = DesktopRpc.ValueText(app, "gameExecutablePath")
        LaunchArgumentsBox.Text = DesktopRpc.ValueText(app, "gameLaunchArguments")
        BypassLauncherToggle.SetChecked(DesktopRpc.Field(app, "bypassOfficialLauncher").ValueKind = JsonValueKind.True, False)

        InjectorPathBox.Text = DesktopRpc.ValueText(PathsInfo, "injectorPath")
        InjectorStatus.Text = If(InjectorPathBox.Text.Length > 0, "注入器已就位。", "未找到注入器，请确认安装完整。")
        ConfigPathText.Text = DesktopRpc.ValueText(PathsInfo, "configurationPath")

        LauncherHistory.Clear()
        For Each item In DesktopRpc.Items(PathsInfo, "officialLauncherHistory")
            Dim text = item.ToString()
            If text.Length > 0 AndAlso Not LauncherHistory.Contains(text) Then LauncherHistory.Add(text)
        Next
        Dim current = DesktopRpc.ValueText(PathsInfo, "officialLauncherPath")
        If current.Length > 0 AndAlso Not LauncherHistory.Contains(current) Then LauncherHistory.Insert(0, current)

        LauncherCombo.Items.Clear()
        LauncherCombo.Items.Add(New MyComboBoxItem With {.Content = "（未指定）", .Tag = ""})
        For Each path In LauncherHistory
            LauncherCombo.Items.Add(New MyComboBoxItem With {.Content = path, .Tag = path})
        Next
        LauncherCombo.SelectedValue = current
        UpdatePathStatus()
    End Sub

    Private Sub UpdatePathStatus()
        Dim game = GamePathBox.Text.Trim()
        GamePathStatus.Text = If(game.Length > 0 AndAlso IO.File.Exists(game),
            "游戏程序已找到。", "未找到游戏程序，请手动浏览或重新扫描。")
        Dim launcher = TryCast(LauncherCombo.SelectedValue, String)
        LauncherStatus.Text = If(String.IsNullOrEmpty(launcher),
            "未指定时自动扫描本机官方启动器。", "已指定官方启动器。")
    End Sub

    Private Async Function ScanPathsAsync() As Task
        Await Backend.RunAsync(Async Function()
            Await Backend.CallAsync("action.run", New With {.actionId = "paths.scan"})
            Await LoadAsync()
        End Function)
    End Function

    Private Async Function BrowseGame() As Task
        Dim picker As New OpenFileDialog With {
            .Filter = "游戏程序 (Endfield.exe)|Endfield.exe|所有文件 (*.*)|*.*",
            .Title = "选择游戏程序"
        }
        If Not picker.ShowDialog().GetValueOrDefault() Then Return
        GamePathBox.Text = picker.FileName
        Await CommitGamePathAsync()
    End Function

    Private Async Function CommitGamePathAsync() As Task
        If Loading Then Return
        Dim path = GamePathBox.Text.Trim()
        Await PatchAsync("app.GameExecutablePath", path)
        UpdatePathStatus()
    End Function

    Private Sub BrowseLauncher()
        Dim picker As New OpenFileDialog With {
            .Filter = "官方启动器 (*.exe)|*.exe|所有文件 (*.*)|*.*",
            .Title = "选择官方启动器"
        }
        If Not picker.ShowDialog().GetValueOrDefault() Then Return
        If Not LauncherHistory.Contains(picker.FileName) Then LauncherHistory.Insert(0, picker.FileName)
        LauncherCombo.Items.Insert(1, New MyComboBoxItem With {.Content = picker.FileName, .Tag = picker.FileName})
        LauncherCombo.SelectedValue = picker.FileName
    End Sub

    Private Async Function OnLauncherChangedAsync() As Task
        If Loading Then Return
        Dim path = TryCast(LauncherCombo.SelectedValue, String)
        Await PatchAsync("app.OfficialLauncherPath", If(path, ""))
        UpdatePathStatus()
    End Function

    Private Async Function RemoveLauncherAsync() As Task
        If Loading Then Return
        Dim path = TryCast(LauncherCombo.SelectedValue, String)
        If String.IsNullOrEmpty(path) Then Return
        LauncherHistory.Remove(path)
        For index = LauncherCombo.Items.Count - 1 To 0 Step -1
            Dim item = TryCast(LauncherCombo.Items(index), MyComboBoxItem)
            If item IsNot Nothing AndAlso String.Equals(TryCast(item.Tag, String), path, StringComparison.Ordinal) Then
                LauncherCombo.Items.RemoveAt(index)
            End If
        Next
        LauncherCombo.SelectedValue = ""
        Await PatchAsync("app.OfficialLauncherPath", "")
        UpdatePathStatus()
    End Function

    Private Async Function OnBypassChangedAsync(sender As Object, user As Boolean) As Task
        If Not user OrElse Loading Then Return
        Dim box = DirectCast(sender, MyCheckBox)
        Await PatchAsync("app.BypassOfficialLauncher", box.Checked)
    End Function

    Private Async Function CommitLaunchArgumentsAsync() As Task
        If Loading Then Return
        Await PatchAsync("app.GameLaunchArguments", LaunchArgumentsBox.Text.Trim())
    End Function

    Private Sub OpenFolder(path As String)
        If String.IsNullOrWhiteSpace(path) Then Return
        Try
            Process.Start(New ProcessStartInfo(path) With {.UseShellExecute = True})
        Catch ex As Exception
            Hint(ex.Message, HintType.Red)
        End Try
    End Sub

    Private Sub OpenFile(path As String)
        If String.IsNullOrWhiteSpace(path) Then Return
        Try
            Process.Start(New ProcessStartInfo(path) With {.UseShellExecute = True})
        Catch ex As Exception
            Hint(ex.Message, HintType.Red)
        End Try
    End Sub

#End Region

#Region "加载方式"

    Private Sub ApplyLoaderMode()
        Dim mode = DesktopRpc.ValueText(AppSection(), "loaderMode").ToLowerInvariant()
        ModeNone.SetChecked(mode = "none", False)
        ModeInjector.SetChecked(mode = "injector", False)
        ModeXInput.SetChecked(mode = "xinput", False)
        LoaderDescription.Text = If(mode = "none",
            "跳过启动器直启游戏；需要注入的功能不会生效。",
            If(mode = "xinput",
               "随游戏自动加载；安装会向游戏目录写入 xinput1_4.dll。",
               "由 Better Endfield Next 启动游戏并在启动阶段加载 Host，游戏目录保持不变。"))
        XInputPanel.Visibility = If(mode = "xinput", Visibility.Visible, Visibility.Collapsed)
        If mode = "xinput" Then RefreshXInputStatusAsync()
    End Sub

    Private Async Function OnLoaderModeChangedAsync(mode As String) As Task
        If Loading Then Return
        Await PatchAsync("app.LoaderMode", mode)
        ApplyLoaderMode()
    End Function

    Private Async Sub RefreshXInputStatusAsync()
        Try
            Dim status = Await Backend.CallAsync("deployment.getStatus")
            Dim xinput = DesktopRpc.Field(status, "xinput")
            XInputStatus.Text = DescribeXInput(xinput)
        Catch ex As Exception
            XInputStatus.Text = "无法检查 XInput 状态：" & ex.Message
        End Try
    End Sub

    Private Shared Function DescribeXInput(xinput As JsonElement) As String
        If xinput.ValueKind <> JsonValueKind.Object Then Return "正在检查安装状态。"
        Dim state = DesktopRpc.ValueText(xinput, "state")
        Select Case state.ToLowerInvariant()
            Case "installed" : Return "XInput 自启动已安装。"
            Case "updateavailable" : Return "XInput 自启动需要更新。"
            Case "unavailable" : Return DesktopRpc.ValueText(xinput, "message")
            Case "conflict" : Return "游戏目录中存在未知的同名文件，无法安装。"
            Case Else : Return "尚未安装 XInput 自启动。"
        End Select
    End Function

    Private Async Function RunActionAsync(actionId As String) As Task
        Await Backend.RunAsync(Async Function()
            Await Backend.CallAsync("action.run", New With {.actionId = actionId})
            RefreshXInputStatusAsync()
        End Function)
    End Function

#End Region

#Region "Steam 集成"

    '状态机对齐 WinUI3 SteamIntegrationPage：managed / setupPending / pending 三个标志决定按钮可用性。
    Private SteamManaged As Boolean
    Private SteamSetupPending As Boolean
    Private SteamPending As Boolean
    Private SteamRunning As Boolean
    Private SteamMetadata As JsonElement
    Private SteamBusy As Boolean
    Private NextSteamQuery As DateTimeOffset = DateTimeOffset.MinValue
    Private NextSteamApply As DateTimeOffset = DateTimeOffset.MinValue
    Private ReadOnly SteamTimer As New System.Windows.Threading.DispatcherTimer With {.Interval = TimeSpan.FromSeconds(30)}

    ''' <summary>进页面时启动自动更新轮询；离开设置页时由 <see cref="StopSteamTimer"/> 停掉。</summary>
    Friend Sub StartSteamTimer()
        If Not SteamTimer.IsEnabled Then
            AddHandler SteamTimer.Tick, Async Sub(sender, e) Await AutomaticSteamUpdateAsync()
            SteamTimer.Start()
        End If
    End Sub

    Friend Sub StopSteamTimer()
        SteamTimer.Stop()
    End Sub

    Private Async Function RefreshSteamAsync() As Task
        Try
            Dim status = Await Backend.CallAsync("steam.getStatus")
            If Loading Then
                SteamPathBox.Text = DesktopRpc.ValueText(status, "steamPath")
                SteamLibraryCombo.Items.Clear()
                SteamLibraries = DesktopRpc.Items(status, "libraries").Select(Function(item) item.ToString()).ToArray()
                For Each library In SteamLibraries
                    SteamLibraryCombo.Items.Add(New MyComboBoxItem With {.Content = library, .Tag = library})
                Next
                Dim saved = DesktopRpc.ValueText(AppSection(), "steamIntegration.libraryPath")
                SteamLibraryCombo.SelectedValue = If(SteamLibraries.Contains(saved), saved, If(SteamLibraries.Length > 0, SteamLibraries(0), ""))
                SteamAutoUpdateToggle.SetChecked(DesktopRpc.Field(AppSection(), "steamIntegration.autoUpdateMetadata").ValueKind = JsonValueKind.True, False)
                SteamAdminToggle.SetChecked(DesktopRpc.Field(AppSection(), "steamIntegration.launchAsAdministrator").ValueKind = JsonValueKind.True, False)
            End If
            ApplySteamStatus(status)
        Catch ex As Exception
            SteamMetadataText.Text = "无法读取 Steam 状态：" & ex.Message
        End Try
    End Function

    ''' <summary>把 getStatus 的 receipt / cache 折算成三个标志，并刷新文案与按钮可用性。</summary>
    Private Sub ApplySteamStatus(status As JsonElement)
        SteamRunning = DesktopRpc.Field(status, "running").ValueKind = JsonValueKind.True

        Dim cache = DesktopRpc.Field(status, "cache")
        Dim cached = If(cache.ValueKind = JsonValueKind.Object, DesktopRpc.Field(cache, "metadata"), Nothing)
        If cached.ValueKind = JsonValueKind.Object Then SteamMetadata = cached

        Dim receipt = DesktopRpc.Field(status, "receipt")
        SteamManaged = receipt.ValueKind = JsonValueKind.Object
        SteamSetupPending = SteamManaged AndAlso DesktopRpc.Field(receipt, "pending").ValueKind = JsonValueKind.True

        'pending：配置没提交完，或已写入的元数据与当前缓存的版本不一致（需要更新 ACF）。
        SteamPending = SteamManaged AndAlso (SteamSetupPending OrElse
            (SteamMetadata.ValueKind = JsonValueKind.Object AndAlso
             MetadataIdentity(DesktopRpc.Field(receipt, "metadata")) <> MetadataIdentity(SteamMetadata)))

        SteamMetadataText.Text = If(SteamMetadata.ValueKind = JsonValueKind.Object,
            "已缓存版本：" & DesktopRpc.ValueText(SteamMetadata, "buildId") &
            "；资源清单：" & DesktopRpc.Items(SteamMetadata, "depots").Count().ToString(CultureInfo.InvariantCulture),
            "等待获取完整元数据。当前可导入元数据预览；完整数据公布后可自动查询。")

        SteamClientText.Text =
            If(SteamRunning, "Steam 正在运行；写入和恢复操作已禁用。", "Steam 已退出，可以应用配置。") &
            If(SteamPending, " 最新 ACF 待更新。", "")

        RefreshSteamButtons()
    End Sub

    ''' <summary>按钮可用性：写入类操作要求 Steam 已退出，Apply 还要有元数据，Start 要已配置且提交完成。</summary>
    Private Sub RefreshSteamButtons()
        Dim hasMetadata = SteamMetadata.ValueKind = JsonValueKind.Object
        SteamApplyButton.IsEnabled = Not SteamRunning AndAlso hasMetadata
        SteamRestoreButton.IsEnabled = Not SteamRunning AndAlso SteamManaged
        SteamPreviewButton.IsEnabled = hasMetadata
        SteamSyncAdminButton.IsEnabled = Not SteamRunning
        SteamRestoreAdminButton.IsEnabled = Not SteamRunning
        SteamStartButton.IsEnabled = SteamManaged AndAlso Not SteamSetupPending
    End Sub

    ''' <summary>与后端 SteamMetadata.Identity() 同口径：用于判断已写入的 ACF 是否落后于当前元数据。</summary>
    Private Shared Function MetadataIdentity(metadata As JsonElement) As String
        If metadata.ValueKind <> JsonValueKind.Object Then Return ""
        Dim parts As New List(Of String) From {
            DesktopRpc.ValueText(metadata, "appId"),
            DesktopRpc.ValueText(metadata, "name"),
            DesktopRpc.ValueText(metadata, "installDirectory"),
            DesktopRpc.ValueText(metadata, "executable"),
            DesktopRpc.ValueText(metadata, "buildId"),
            DesktopRpc.ValueText(metadata, "launchArguments")
        }
        parts.AddRange(DesktopRpc.Items(metadata, "depots").
                       OrderBy(Function(item) DesktopRpc.ValueText(item, "id"), StringComparer.Ordinal).
                       Select(Function(item) DesktopRpc.ValueText(item, "id") & ":" & DesktopRpc.ValueText(item, "manifest")))
        Return String.Join(vbLf, parts)
    End Function

    ''' <summary>自动检测：清掉已保存的 steam.exe，让后端重新发现并回填。</summary>
    Private Async Function DetectSteamAsync() As Task
        Await PatchAsync("app.SteamIntegration.SteamExecutablePath", "")
        Await RefreshSteamAsync()
        Hint("已重新检测 Steam 路径。", HintType.Green)
    End Function

    Private Async Function CommitSteamPathAsync() As Task
        If Loading Then Return
        Await PatchAsync("app.SteamIntegration.SteamExecutablePath", SteamPathBox.Text.Trim())
        Await RefreshSteamAsync()
    End Function

    Private Async Function CommitSteamLibraryAsync() As Task
        If Loading Then Return
        Dim library = TryCast(SteamLibraryCombo.SelectedValue, String)
        If String.IsNullOrEmpty(library) Then Return
        Await PatchAsync("app.SteamIntegration.LibraryPath", library)
    End Function

    Private Async Function OnSteamToggleAsync(key As String, sender As Object, user As Boolean) As Task
        If Not user OrElse Loading Then Return
        Await PatchAsync(key, DirectCast(sender, MyCheckBox).Checked)
    End Function

    Private Function SelectedLibrary() As String
        Dim library = TryCast(SteamLibraryCombo.SelectedValue, String)
        If String.IsNullOrEmpty(library) Then
            Hint("请先选择 Steam 游戏库。", HintType.Red)
            Return Nothing
        End If
        Return library
    End Function

    ''' <summary>统一的 Steam 动作入口：串行、失败按错误码转中文、结束后重读状态。</summary>
    Private Async Function RunSteamAsync(method As String, Optional arguments As Object = Nothing) As Task
        If SteamBusy Then Return
        SteamBusy = True
        Try
            Dim result = Await Backend.CallAsync(method, arguments)
            ShowSteamResult(method, result)
        Catch ex As OperationCanceledException When Backend.Closing
        Catch ex As Exception
            ShowSteamFailure(ex)
        Finally
            SteamBusy = False
        End Try
        Await RefreshSteamAsync()
    End Function

    Private Async Function RunSteamAdminAsync(method As String, enabled As Boolean) As Task
        If SteamBusy Then Return
        SteamBusy = True
        Try
            Await Backend.CallAsync(method, New With {.enabled = enabled})
            Hint(If(enabled, "当前用户的 Windows 管理员启动设置已同步；其他兼容选项保留。",
                    "管理员启动设置已恢复，其他兼容选项保留。"), HintType.Green)
        Catch ex As Exception
            ShowSteamFailure(ex)
        Finally
            SteamBusy = False
        End Try
    End Function

    Private Sub ShowSteamResult(method As String, result As JsonElement)
        Select Case method
            Case "steam.fetchMetadata"
                Hint(If(SteamPending, "最新元数据已缓存，等待 Steam 退出后更新。", "元数据已缓存。"), HintType.Green)
            Case "steam.importMetadata"
                Hint("元数据已导入，可以预览 ACF。", HintType.Green)
            Case "steam.apply", "steam.confirmReplacement"
                Hint("配置已应用，Steam 启动选项已自动填写。可以从 Steam 启动国服。", HintType.Green)
            Case "steam.restore"
                Hint("BE 配置已移除，原 Steam 启动选项已恢复。", HintType.Green)
            Case "steam.launch"
                Hint("Steam 启动请求已发送。", HintType.Green)
        End Select
    End Sub

    ''' <summary>把后端 SteamIntegrationException 的 code 翻成中文；未知 code 原样带出。</summary>
    Private Sub ShowSteamFailure(ex As Exception)
        Dim code = ex.Message.Split(":"c)(0).Trim()
        Dim message As String
        Select Case code
            Case "steam_running" : message = "请先完整退出 Steam（包括托盘后台）。"
            Case "launch_options_pending" : message = "启动选项需要自动填写。请从 Steam 菜单选择「退出」，再点击「从 Steam 启动国服」，BE 会自动填写并启动。"
            Case "launch_options_changed" : message = "Steam 启动选项已被另外修改。请点击「复制启动命令（备用）」，在 Steam 游戏属性中替换启动选项后重试。"
            Case "steam_account_required" : message = "无法确定 Steam 账号。请先打开 Steam 登录所需账号，完整退出 Steam 后重试。"
            Case "invalid_steam_config" : message = "Steam 用户配置无法安全读取。请打开 Steam 并正常退出后重试。"
            Case "steam_config_changed" : message = "Steam 配置在操作期间发生变化，请确认 Steam 已完整退出后重试。"
            Case "metadata_pending" : message = "完整元数据尚未就绪，请稍后刷新或导入有效元数据。"
            Case "restart_elevated" : message = "当前 Steam 未确认以管理员权限运行，请退出后再启动。"
            Case "existing_install", "foreign_manifest", "install_changed" : message = "Steam 目录中有已有文件或清单。请点击「应用 / 更新配置」，查看并确认清理范围后重新配置。"
            Case "other_library_install" : message = "其他 Steam 游戏库中已有终末地安装，请先处理该安装。"
            Case "replacement_changed" : message = "目录内容在确认期间发生变化，已停止清理。请再次点击「应用 / 更新配置」查看最新范围。"
            Case "replacement_pending" : message = "上次清理尚未完成。请退出 Steam，点击「应用 / 更新配置」重新确认剩余文件。"
            Case "protected_directory", "game_directory_overlap" : message = "待清理目录与国服游戏、BE 程序或配置目录重叠，无法清理。请另选独立的 Steam 安装位置。"
            Case "reparse_point" : message = "目标路径中有目录链接或重解析点，无法安全清理。请使用实际的 Steam 游戏库目录。"
            Case "layout_changed", "library_changed" : message = "安装位置或启动布局已变化，请先移除 BE 的旧 ACF，再重新配置。"
            Case "invalid_game_path" : message = "请在主程序中选择有效的 Endfield.exe。"
            Case "invalid_launcher_path" : message = "启动组件缺失，请重新解压完整的 Better Endfield Next。"
            Case "invalid_launch_arguments" : message = "请检查启动参数的引号；不能包含换行、%command% 或 --steam-command。"
            Case "game_running" : message = "游戏已在运行，请先退出。"
            Case "operation_busy" : message = "另一 BE 实例正在操作 Steam 配置，请稍后再试。"
            Case "setup_pending" : message = "Steam 配置尚未提交完成，请先退出 Steam 并点击「应用 / 更新配置」。"
            Case "invalid_steam_path" : message = "请选择有效的 steam.exe。"
            Case "invalid_library", "unregistered_library" : message = "请选择 Steam 已登记的游戏库。"
            Case "compatibility_conflict", "compatibility_changed", "steam_path_changed" : message = "Steam 的兼容性设置与当前操作冲突，请先检查 Windows 设置。"
            Case "invalid_metadata" : message = "元数据文件无效。"
            Case "wrong_app" : message = "元数据不是终末地的 AppId。"
            Case "invalid_metadata_ids" : message = "元数据中的 build / depot 编号无效。"
            Case "invalid_executable" : message = "元数据中的可执行文件无效。"
            Case "invalid_relative_path" : message = "元数据中的相对路径无效。"
            Case "invalid_receipt" : message = "BE 的 Steam 安装记录已损坏，请先移除 BE 配置再重新配置。"
            Case Else : message = "Steam 配置未通过检查：" & ex.Message
        End Select
        Hint(message, HintType.Red)
    End Sub

    ''' <summary>ACF 预览用只读对话框展示，不写盘。</summary>
    Private Async Function PreviewAcfAsync() As Task
        If SteamBusy Then Return
        SteamBusy = True
        Try
            Dim result = Await Backend.CallAsync("steam.previewAcf")
            Dim acf = DesktopRpc.ValueText(result, "acf")
            If acf.Length > 0 Then ShowTextDialog("ACF 预览（尚未写入）", acf)
        Catch ex As Exception
            ShowSteamFailure(ex)
        Finally
            SteamBusy = False
        End Try
    End Function

    ''' <summary>
    ''' 应用配置。遇到「目录里已有文件」这类错误时不能直接失败：
    ''' 先让后端出清理方案，弹确认框，用户确认后才真正删除并重新配置。
    ''' </summary>
    Private Async Function ApplySteamAsync() As Task
        If SteamBusy Then Return
        Dim library = SelectedLibrary()
        If library Is Nothing Then Return
        If SteamRunning Then
            Hint("请先完整退出 Steam（包括托盘后台）。", HintType.Red)
            Return
        End If

        SteamBusy = True
        Dim needsCleanup As Boolean
        Try
            Await Backend.CallAsync("steam.apply", New With {.libraryPath = library})
            Hint("配置已应用，Steam 启动选项已自动填写。可以从 Steam 启动国服。", HintType.Green)
        Catch ex As Exception
            Dim code = ex.Message.Split(":"c)(0).Trim()
            '「目录里已有文件」不能直接算失败：先出清理方案让用户确认。
            needsCleanup = code = "existing_install" OrElse code = "install_changed" OrElse
                           code = "foreign_manifest" OrElse code = "replacement_pending"
            If Not needsCleanup Then ShowSteamFailure(ex)
        Finally
            SteamBusy = False
        End Try

        'Catch 块内不能 Await，所以清理确认放到外面。
        If needsCleanup Then
            Await ConfirmReplacementAsync(library)
            Return
        End If
        Await RefreshSteamAsync()
    End Function

    ''' <summary>清理确认：先预览方案，弹框，用户点「删除并重新配置」才调 confirmReplacement。</summary>
    Private Async Function ConfirmReplacementAsync(library As String) As Task
        Try
            Dim plan = Await Backend.CallAsync("steam.previewReplacement", New With {.libraryPath = library})
            Dim content = {
                "将永久删除以下 Steam 目录中的全部内容及安装清单，然后重新配置国服启动。若目录中有已下载的 Steam 版游戏，这些文件也会删除。",
                "游戏目录：" & vbLf & DesktopRpc.ValueText(plan, "gameDirectory"),
                "安装清单：" & vbLf & DesktopRpc.ValueText(plan, "manifest"),
                "共 " & DesktopRpc.Field(plan, "fileCount").GetInt64().ToString("N0", CultureInfo.InvariantCulture) &
                " 个文件，" & DesktopRpc.Field(plan, "totalBytes").GetInt64().ToString("N0", CultureInfo.InvariantCulture) &
                " 字节。",
                "此操作不可撤销。"
            }

            Dim dialog As New BeConfirmDialog("清理 Steam 目录并重新配置？", content) With {
                .ConfirmText = "删除并重新配置",
                .Danger = True
            }
            If dialog.ShowDialog() <> True Then
                Hint("已取消清理，未删除文件。", HintType.Blue)
                Return
            End If
            Await Backend.CallAsync("steam.confirmReplacement")
            Hint("配置已应用，Steam 启动选项已自动填写。可以从 Steam 启动国服。", HintType.Green)
        Catch ex As Exception
            ShowSteamFailure(ex)
        End Try
        Await RefreshSteamAsync()
    End Function

    ''' <summary>导入本地元数据 JSON：解析与校验都在后端做，前端只选文件。</summary>
    Private Async Function ImportSteamMetadataAsync() As Task
        Dim picker As New OpenFileDialog With {
            .Filter = "元数据 JSON (*.json)|*.json|所有文件 (*.*)|*.*",
            .Title = "选择 Steam 元数据"
        }
        If Not picker.ShowDialog().GetValueOrDefault() Then Return
        Await RunSteamAsync("steam.importMetadata", New With {.path = picker.FileName})
    End Function

    ''' <summary>备用手段：复制后端按当前加载方式拼出的启动命令。</summary>
    Private Async Function CopyLaunchCommandAsync() As Task
        If SteamBusy Then Return
        SteamBusy = True
        Try
            Dim result = Await Backend.CallAsync("steam.copyLaunchCommand")
            Dim command = DesktopRpc.ValueText(result, "command")
            If command.Length = 0 Then Return
            Clipboard.SetText(command)
            Hint("启动命令已复制。", HintType.Green)
        Catch ex As Exception
            ShowSteamFailure(ex)
        Finally
            SteamBusy = False
        End Try
    End Function

    ''' <summary>
    ''' 自动更新：每小时查一次元数据；ACF 待更新且 Steam 已退出时，隔 5 分钟自动写入。
    ''' </summary>
    Private Async Function AutomaticSteamUpdateAsync() As Task
        If Loading OrElse SteamBusy OrElse Not SteamManaged Then Return
        If Not SteamAutoUpdateToggle.Checked Then Return
        Dim now = DateTimeOffset.UtcNow
        Dim dueQuery = now >= NextSteamQuery
        Dim dueApply = SteamPending AndAlso now >= NextSteamApply AndAlso Not SteamRunning AndAlso
                       SteamMetadata.ValueKind = JsonValueKind.Object
        If Not dueQuery AndAlso Not dueApply Then Return

        If dueQuery Then
            NextSteamQuery = now.AddHours(1)
            Await RunSteamAsync("steam.fetchMetadata")
        End If
        If dueApply Then
            NextSteamApply = now.AddMinutes(5)
            Dim library = TryCast(SteamLibraryCombo.SelectedValue, String)
            If library IsNot Nothing Then Await RunSteamAsync("steam.apply", New With {.libraryPath = library})
        End If
    End Function

    ''' <summary>ACF 预览用只读对话框展示，不写盘；确认按钮文案改成「复制」方便直接拿走。</summary>
    Private Sub ShowTextDialog(title As String, content As String)
        Dim dialog As New BeConfirmDialog(title, {content}) With {
            .ConfirmText = "复制",
            .CancelText = "关闭"
        }
        If dialog.ShowDialog() = True Then
            Clipboard.SetText(content)
            Hint("已复制到剪贴板。", HintType.Green)
        End If
    End Sub

#End Region

#Region "桌面快捷方式"

    Private Sub CreateAppShortcut()
        Try
            Dim target = Process.GetCurrentProcess().MainModule.FileName
            Dim folder = Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory)
            Dim link = IO.Path.Combine(folder, "Better Endfield Next.lnk")
            CreateShortcut(link, target, IO.Path.GetDirectoryName(target))
            Hint("桌面快捷方式已创建。", HintType.Green)
        Catch ex As Exception
            Hint(ex.Message, HintType.Red)
        End Try
    End Sub

    Private Async Function CreateGameShortcutAsync() As Task
        Await Backend.RunAsync(Async Function()
            Dim result = Await Backend.CallAsync("game.createShortcut")
            Hint("已创建：" & DesktopRpc.ValueText(result, "path"), HintType.Green)
        End Function)
    End Function

    ''' <summary>用 WScript.Shell 建 .lnk；不引额外依赖。</summary>
    Private Shared Sub CreateShortcut(linkPath As String, targetPath As String, workingDirectory As String)
        Dim shellType = Type.GetTypeFromProgID("WScript.Shell")
        If shellType Is Nothing Then Throw New InvalidOperationException("系统不支持创建快捷方式。")
        Dim shell = Activator.CreateInstance(shellType)
        Dim shortcut = shellType.InvokeMember("CreateShortcut", Reflection.BindingFlags.InvokeMethod, Nothing, shell, {linkPath})
        Dim shortcutType = shortcut.GetType()
        shortcutType.InvokeMember("TargetPath", Reflection.BindingFlags.SetProperty, Nothing, shortcut, {targetPath})
        shortcutType.InvokeMember("WorkingDirectory", Reflection.BindingFlags.SetProperty, Nothing, shortcut, {workingDirectory})
        shortcutType.InvokeMember("Save", Reflection.BindingFlags.InvokeMethod, Nothing, shortcut, Nothing)
    End Sub

#End Region

#Region "个性化"

    Private Sub BuildLanguages()
        LanguageCombo.Items.Clear()
        LanguageCombo.Items.Add(New MyComboBoxItem With {.Content = "跟随系统 (System Default)", .Tag = "System"})
        LanguageCombo.Items.Add(New MyComboBoxItem With {.Content = "简体中文 (Chinese Simplified)", .Tag = "zh-CN"})
        LanguageCombo.Items.Add(New MyComboBoxItem With {.Content = "English (United States)", .Tag = "en-US"})
        LanguageCombo.SelectedValue = DesktopRpc.ValueText(AppSection(), "language")
    End Sub

    Private Sub BuildThemes()
        ThemeCombo.Items.Clear()
        ThemeCombo.Items.Add(New MyComboBoxItem With {.Content = "跟随系统", .Tag = "Default"})
        ThemeCombo.Items.Add(New MyComboBoxItem With {.Content = "浅色", .Tag = "Light"})
        ThemeCombo.Items.Add(New MyComboBoxItem With {.Content = "深色", .Tag = "Dark"})
        ThemeCombo.SelectedValue = DesktopRpc.ValueText(AppSection(), "theme")
    End Sub

    Private Async Function OnLanguageChangedAsync() As Task
        If Loading Then Return
        Dim tag = TryCast(LanguageCombo.SelectedValue, String)
        If tag Is Nothing Then Return
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync("app.Language", tag)
            Settings.Set("UiLanguage", If(tag = "System", LocalizationManager.AutomaticLanguage, tag))
            Hint("语言设置已保存，重启后生效。部分界面暂仅提供中文。", HintType.Blue)
        End Function)
    End Function

    Private Async Function OnThemeChangedAsync() As Task
        If Loading Then Return
        Dim tag = TryCast(ThemeCombo.SelectedValue, String)
        If tag Is Nothing Then Return
        Await PatchAsync("app.Theme", tag)
    End Function

    ''' <summary>配色与背景读本地 Settings；控件值由 code-behind 显式同步，不走 SettingService 绑定。</summary>
    Private Sub RefreshPersonalization()
        Dim themeId = Settings.Get(Of Integer)("UiLauncherTheme")
        RadioTheme15.SetChecked(themeId = 15, False)
        RadioTheme0.SetChecked(themeId = 0, False)
        RadioTheme1.SetChecked(themeId = 1, False)
        RadioTheme5.SetChecked(themeId = 5, False)
        RadioTheme7.SetChecked(themeId = 7, False)
        RadioTheme9.SetChecked(themeId = 9, False)
        RadioTheme10.SetChecked(themeId = 10, False)
        RadioThemeCustom.SetChecked(themeId = 14, False)
        CustomHslPanel.Visibility = If(themeId = 14, Visibility.Visible, Visibility.Collapsed)

        SliderHue.Value = Settings.Get(Of Integer)("UiLauncherThemeHue")
        SliderSat.Value = Settings.Get(Of Integer)("UiLauncherThemeSat")
        SliderLight.Value = Settings.Get(Of Integer)("UiLauncherThemeLight")
        SliderWindowTrans.Value = Settings.Get(Of Integer)("UiLauncherTransparent")
        SliderControlOpacity.Value = Settings.Get(Of Integer)("UiControlOpacity")
        SliderBgOpacity.Value = Settings.Get(Of Integer)("UiBackgroundOpacity")
        SliderBgClarity.Value = Settings.Get(Of Integer)("UiBackgroundClarity")

        Dim path = Settings.Get(Of String)("UiBackgroundImagePath")
        LabImagePath.Text = If(String.IsNullOrWhiteSpace(path), "使用默认内置背景图", path)
        UpdateHslLabels()
        UpdateBackgroundLabels()
    End Sub

    Private Sub OnPresetChecked(themeId As Integer)
        Settings.Set("UiLauncherTheme", themeId)
        CustomHslPanel.Visibility = If(themeId = 14, Visibility.Visible, Visibility.Collapsed)
        If FrmMain Is Nothing Then Return
        ThemeRefresh(themeId)
        ThemeRefreshMain()
    End Sub

    Private Sub OnHslChanged()
        UpdateHslLabels()
        If Settings.Get(Of Integer)("UiLauncherTheme") <> 14 Then Return
        Settings.Set("UiLauncherThemeHue", CInt(SliderHue.Value))
        Settings.Set("UiLauncherThemeSat", CInt(SliderSat.Value))
        Settings.Set("UiLauncherThemeLight", CInt(SliderLight.Value))
        If FrmMain Is Nothing Then Return
        ThemeRefresh(14)
        ThemeRefreshMain()
    End Sub

    Private Sub UpdateHslLabels()
        LabHue.Text = "色调: " & CInt(SliderHue.Value)
        LabSat.Text = "饱和度: " & CInt(SliderSat.Value) & "%"
        LabLight.Text = "亮度微调: " & (CInt(SliderLight.Value) - 20)
    End Sub

    Private Sub OnWindowTransChanged()
        UpdateBackgroundLabels()
        Settings.Set("UiLauncherTransparent", CInt(SliderWindowTrans.Value))
    End Sub

    Private Sub OnControlOpacityChanged()
        UpdateBackgroundLabels()
        Settings.Set("UiControlOpacity", CInt(SliderControlOpacity.Value))
    End Sub

    Private Sub OnBackgroundChanged()
        UpdateBackgroundLabels()
        Settings.Set("UiBackgroundOpacity", CInt(SliderBgOpacity.Value))
        Settings.Set("UiBackgroundClarity", CInt(SliderBgClarity.Value))
    End Sub

    Private Sub UpdateBackgroundLabels()
        LabWindowTrans.Text = "窗口不透明度: " & CInt(SliderWindowTrans.Value) & "%"
        LabControlOpacity.Text = "控件不透明度: " & CInt(SliderControlOpacity.Value) & "%"
        LabBgOpacity.Text = "背景透明度: " & CInt(SliderBgOpacity.Value) & "%"
        LabBgClarity.Text = "背景图片清晰度: " & CInt(SliderBgClarity.Value) & "%"
    End Sub

    Private Sub SelectBackgroundImage()
        Dim picker As New OpenFileDialog With {
            .Filter = "图像文件 (*.jpg;*.jpeg;*.png;*.bmp;*.webp)|*.jpg;*.jpeg;*.png;*.bmp;*.webp|所有文件 (*.*)|*.*",
            .Title = "选择背景图片"
        }
        If Not picker.ShowDialog().GetValueOrDefault() Then Return
        Settings.Set("UiBackgroundImagePath", picker.FileName)
        LabImagePath.Text = picker.FileName
    End Sub

    Private Sub ResetBackgroundImage()
        Settings.Set("UiBackgroundImagePath", "")
        LabImagePath.Text = "使用默认内置背景图"
    End Sub

#End Region

#Region "提交"

    Private Async Function PatchAsync(key As String, value As Object) As Task
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync(key, value)
        End Function)
    End Function

#End Region

End Class
