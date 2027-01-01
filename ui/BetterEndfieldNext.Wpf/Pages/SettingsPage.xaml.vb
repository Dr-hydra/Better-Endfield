Imports System.Text.Json
Imports BetterEndfieldNext.Core.Services
Imports Microsoft.Win32

''' <summary>
''' 「设置」页右页。原先走 <c>schema.getPage</c> 动态渲染，现已改为固定页面。
''' <para>
''' 设置侧栏按功能分区。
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
    Private DetectedPaths As JsonElement
    Private SavedLoaderMode As String

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        InitializePersonalization()
        InitializeLogging()
        BindEvents()
    End Sub

    Private Sub BindEvents()
        AddHandler ScanButton.Click, Async Sub(sender, e) Await ScanPathsAsync()
        AddHandler ConfigFolderButton.Click, Sub(sender, e) OpenFolder(DesktopRpc.ValueText(PathsInfo, "configurationDirectory"))
        AddHandler LogButton.Click, Sub(sender, e) OpenFile(DesktopRpc.ValueText(PathsInfo, "logPath"))
        BindPathPicker(GameCombo, BrowseGameButton, RemoveGameButton, "app.GameExecutablePath", "paths.removeGame")
        BindPathPicker(LauncherCombo, BrowseLauncherButton, RemoveLauncherButton, "app.OfficialLauncherPath", "paths.removeLauncher")
        AddHandler BypassLauncherToggle.Change, Async Sub(sender, user) Await OnBypassChangedAsync(sender, user)
        AddHandler LaunchArgumentsBox.LostKeyboardFocus, Async Sub(sender, e) Await CommitLaunchArgumentsAsync()

        AddHandler InstallXInputButton.Click, Async Sub() Await RunXInputActionAsync("xinput.install")
        AddHandler UninstallXInputButton.Click, Async Sub() Await RunXInputActionAsync("xinput.uninstall")

        AddHandler AppShortcutButton.Click, Sub(sender, e) CreateAppShortcut()
        AddHandler GameShortcutButton.Click, Async Sub(sender, e) Await CreateGameShortcutAsync()

        AddHandler LanguageCombo.SelectionChanged, Async Sub(sender, e) Await OnLanguageChangedAsync()
        AddHandler ThemeCombo.SelectionChanged, Async Sub(sender, e) Await OnThemeChangedAsync()

        For Each optionButton As RadioButton In PageThemes.Children
            AddHandler optionButton.Checked, AddressOf OnPageThemeChecked
        Next
        AddHandler RotationButton.Click, Sub()
            SetPanelExpanded(RotationOptions, RotationArrow, RotationOptions.Visibility <> Visibility.Visible)
        End Sub
        AddHandler RotateTheme.Change, Sub(sender, user)
            If user Then Settings.Set("UiRotateTheme", RotateTheme.Checked)
        End Sub
        AddHandler StartupAnimation.Change, Sub(sender, user)
            If user Then Settings.Set("UiStartupAnimation", StartupAnimation.Checked)
        End Sub
        AddHandler BaStartupChoice.SelectionChanged, Sub()
            Dim choice = TryCast(BaStartupChoice.SelectedValue, String)
            If choice IsNot Nothing Then Settings.Set("UiBaStartup", choice)
        End Sub
        AddHandler PreviewStartup.Click, Sub() FrmMain.PlayStartup(True)
        AddHandler PlainBackground.Change, Sub(sender, user)
            If Not user Then Return
            Settings.Set("UiPlainBackground", PlainBackground.Checked)
            UpdateBackgroundLabel()
        End Sub
    End Sub

#Region "分区切换与加载"

    ''' <summary>侧栏切分区。个性化各项共用一页， colors / background 也指向这一页。</summary>
    Friend Sub ShowSection(section As String)
        PageTheme.Apply(Me)
        SectionPaths.Visibility = If(section = "paths", Visibility.Visible, Visibility.Collapsed)
        SectionLoader.Visibility = If(section = "loader", Visibility.Visible, Visibility.Collapsed)
        SectionLogging.Visibility = If(section = "logging", Visibility.Visible, Visibility.Collapsed)
        SectionShortcuts.Visibility = If(section = "shortcuts", Visibility.Visible, Visibility.Collapsed)
        SectionPersonalization.Visibility =
            If(section = "personalization" OrElse section = "colors" OrElse section = "background" OrElse section = "appearance",
               Visibility.Visible, Visibility.Collapsed)
        PanBack.ScrollToTop()
    End Sub

    Friend Async Function LoadAsync(Optional discovery As JsonElement = Nothing) As Task
        If Not Backend.Connected Then Return
        Loading = True
        Try
            AppConfig = Await Backend.CallAsync("config.get")
            If SectionLoader.Visibility = Visibility.Visible Then Await RefreshLoaderAsync()
            PathsInfo = Await Backend.CallAsync("paths.info")
            DetectedPaths = If(discovery.ValueKind = JsonValueKind.Object, discovery, Await Backend.CallAsync("paths.discover"))
            LanguageCombo.SelectedValue = DesktopRpc.ValueText(AppSection(), "language")
            ThemeCombo.SelectedValue = DesktopRpc.ValueText(AppSection(), "theme")
            ApplyPaths()
            ApplyLogging()
        Finally
            Loading = False
        End Try
    End Function

    Private Function AppSection() As JsonElement
        Return DesktopRpc.Field(AppConfig, "app")
    End Function

#End Region

#Region "运行路径"

    Private Sub ApplyPaths()
        Dim app = AppSection()
        ConfigFolderButton.ToolTip = DesktopRpc.ValueText(PathsInfo, "configurationPath")
        LogButton.ToolTip = DesktopRpc.ValueText(PathsInfo, "logPath")
        InjectorPathBox.Text = DesktopRpc.ValueText(PathsInfo, "injectorPath")
        LaunchArgumentsBox.Text = DesktopRpc.ValueText(app, "gameLaunchArguments")
        BypassLauncherToggle.SetChecked(DesktopRpc.Field(app, "bypassOfficialLauncher").ValueKind = JsonValueKind.True, False)

        FillPaths(GameCombo, "gameExecutablePath", "gameExecutableHistory")
        FillPaths(LauncherCombo, "officialLauncherPath", "officialLauncherHistory")
    End Sub

    Private Function Detected(combo As MyComboBox) As IEnumerable(Of String)
        Dim key = If(combo Is GameCombo, "discoveredGameExecutables", "discoveredOfficialLaunchers")
        Return DesktopRpc.Items(DetectedPaths, key).Select(Function(item) item.ToString())
    End Function

    Private Shared Function PathItem(path As String) As MyComboBoxItem
        Dim item As New MyComboBoxItem With {
            .Content = If(path.Length = 0, TrSource("（未指定）"), path), .Tag = path, .ToolTip = If(path.Length = 0, Nothing, path)}
        item.SetResourceReference(StyleProperty, "MyComboBoxItem")
        Return item
    End Function

    Private Sub FillPaths(combo As MyComboBox, pathKey As String, historyKey As String)
        Dim current = DesktopRpc.ValueText(AppSection(), pathKey)
        Dim history = DesktopRpc.Items(AppSection(), historyKey).Select(Function(item) item.ToString())
        combo.Items.Clear()
        combo.Items.Add(PathItem(""))
        For Each path In Detected(combo).Concat(history).Prepend(current).Distinct(StringComparer.OrdinalIgnoreCase)
            If Not String.IsNullOrWhiteSpace(path) Then combo.Items.Add(PathItem(path))
        Next
        combo.SelectedValue = current
    End Sub

    Private Sub BindPathPicker(combo As MyComboBox, browse As Button, remove As Button, key As String, removeAction As String)
        ToolTipService.SetShowOnDisabled(remove, True)
        AddHandler browse.Click, Sub() BrowsePath(combo)
        AddHandler combo.SelectionChanged, Async Sub()
            Dim path = TryCast(combo.SelectedValue, String)
            Dim automatic = Detected(combo).Contains(path, StringComparer.OrdinalIgnoreCase)
            remove.IsEnabled = Not String.IsNullOrEmpty(path) AndAlso Not automatic
            remove.ToolTip = If(automatic, TrSource("自动检测的路径"), Nothing)
            If Loading OrElse path Is Nothing Then Return
            Await PatchAsync(key, path)
        End Sub
        AddHandler remove.Click, Async Sub()
            Dim path = TryCast(combo.SelectedValue, String)
            If Loading OrElse String.IsNullOrEmpty(path) OrElse Detected(combo).Contains(path, StringComparer.OrdinalIgnoreCase) Then Return
            Await Backend.RunAsync(Async Function()
                Await Backend.CallAsync("action.run", New With {.actionId = removeAction, .path = path})
                Await LoadAsync()
            End Function, SectionPaths)
        End Sub
    End Sub

    Private Async Function ScanPathsAsync() As Task
        Await Backend.RunAsync(Async Function()
            Dim result = Await Backend.CallAsync("action.run", New With {.actionId = "paths.scan"})
            Await LoadAsync(DesktopRpc.Field(result, "paths"))
        End Function, SectionPaths)
    End Function

    Private Sub BrowsePath(combo As MyComboBox)
        Dim isGame = combo Is GameCombo
        Dim filter = If(isGame, "Endfield.exe", "*.exe")
        Dim picker As New OpenFileDialog With {
            .Title = TrSource(If(isGame, "选择游戏程序", "选择官方启动器")),
            .Filter = $"{TrSource(If(isGame, "游戏程序", "官方启动器"))} ({filter})|{filter}|{TrSource("所有文件")} (*.*)|*.*"
        }
        If Not picker.ShowDialog().GetValueOrDefault() Then Return
        Dim item = combo.Items.OfType(Of MyComboBoxItem)().FirstOrDefault(
            Function(entry) String.Equals(TryCast(entry.Tag, String), picker.FileName, StringComparison.OrdinalIgnoreCase))
        If item Is Nothing Then
            item = PathItem(picker.FileName)
            combo.Items.Insert(1, item)
        End If
        combo.SelectedItem = item
    End Sub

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

    Private Sub ApplyLoaderMode(mode As String)
        ' 先更新已保存值，回填单选框时不再触发配置写入。
        SavedLoaderMode = mode
        For Each choice As RadioButton In LoaderChoices.Children
            choice.IsChecked = CStr(choice.Tag) = mode
        Next
        XInputPanel.Visibility = If(mode = "xinput", Visibility.Visible, Visibility.Collapsed)
    End Sub

    Private Async Sub OnLoaderModeChanged(sender As Object, e As RoutedEventArgs) Handles ModeNone.Checked, ModeInjector.Checked, ModeXInput.Checked
        Dim mode = CStr(DirectCast(sender, RadioButton).Tag)
        If mode = SavedLoaderMode Then Return
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.PatchAsync("app.LoaderMode", mode)
                ApplyLoaderMode(mode)
            Catch ex As Exception
                ApplyLoaderMode(SavedLoaderMode)
                Hint(TrSource(ex.Message), HintType.Red)
            End Try
            Await RefreshLoaderAsync()
        End Function, LoaderChoices)
    End Sub

    Friend Async Function RefreshLoaderAsync() As Task
        LoaderChoices.IsEnabled = False
        InstallXInputButton.IsEnabled = False
        UninstallXInputButton.IsEnabled = False
        XInputNotice.Visibility = Visibility.Collapsed
        XInputStatus.Visibility = Visibility.Visible
        XInputStatus.Text = TrSource("正在检查安装状态…")
        Try
            Dim status = Await Backend.CallAsync("loader.sync")
            Dim xinput = DesktopRpc.Field(status, "xinput")
            ApplyLoaderMode(DesktopRpc.ValueText(status, "loaderMode").ToLowerInvariant())
            Dim locked = DesktopRpc.Field(xinput, "locksLoaderMode").ValueKind = JsonValueKind.True
            For Each choice In {ModeNone, ModeInjector}
                choice.IsEnabled = Not locked
                choice.ToolTip = If(locked, TrSource("请先卸载 XInput 自启动，再切换加载方式。"), Nothing)
                ToolTipService.SetShowOnDisabled(choice, True)
            Next
            XInputStatus.Text = TrSource(DescribeXInput(xinput))
            Dim canInstall = DesktopRpc.Field(xinput, "canInstall").ValueKind = JsonValueKind.True
            InstallXInputButton.IsEnabled = canInstall
            UninstallXInputButton.IsEnabled = DesktopRpc.Field(xinput, "canUninstall").ValueKind = JsonValueKind.True
            If canInstall Then
                XInputWarning.Text = TrFormat("Settings.XInputRequired", XInputStatus.Text)
                XInputStatus.Visibility = Visibility.Collapsed
                XInputNotice.Visibility = Visibility.Visible
            End If
        Catch ex As Exception
            If Backend.Closing Then Return
            Dim message = TrFormat("Settings.XInputError", TrSource(ex.Message))
            XInputStatus.Text = message
            If XInputPanel.Visibility <> Visibility.Visible Then Hint(message, HintType.Red)
        Finally
            LoaderChoices.IsEnabled = True
        End Try
    End Function

    Private Shared Function DescribeXInput(xinput As JsonElement) As String
        Select Case DesktopRpc.ValueText(xinput, "state").ToLowerInvariant()
            Case "installed" : Return "XInput 已安装"
            Case "notinstalled" : Return "XInput 未安装"
            Case "updateavailable" : Return "XInput 需要更新"
            Case "conflict" : Return "游戏目录中已有其他 xinput1_4.dll，无法覆盖或卸载。"
            Case Else : Return DesktopRpc.ValueText(xinput, "message")
        End Select
    End Function

    Friend Shared Function XInputLaunchWarning(status As JsonElement) As String
        If Not String.Equals(DesktopRpc.ValueText(status, "loaderMode"), "xinput", StringComparison.OrdinalIgnoreCase) Then Return Nothing
        Dim xinput = DesktopRpc.Field(status, "xinput")
        Select Case DesktopRpc.ValueText(xinput, "state").ToLowerInvariant()
            Case "installed" : Return Nothing
            Case "notinstalled", "updateavailable" : Return TrSource(DescribeXInput(xinput))
            Case Else : Return TrSource("XInput 不可用")
        End Select
    End Function

    Private Async Function RunXInputActionAsync(actionId As String) As Task
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.CallAsync("action.run", New With {.actionId = actionId})
            Catch ex As Exception
                Hint(TrSource(ex.Message), HintType.Red)
            End Try
            Await RefreshLoaderAsync()
        End Function, SectionLoader)
    End Function

#End Region

#Region "快捷方式"

    Private Sub CreateAppShortcut()
        Try
            Dim target = Environment.ProcessPath
            Dim folder = Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory)
            Dim link = IO.Path.Combine(folder, "Better Endfield Next.lnk")
            CreateShortcut(link, target, IO.Path.GetDirectoryName(target))
            Hint(TrFormat("Settings.ShortcutCreated", link), HintType.Green)
        Catch ex As Exception
            Hint(TrSource(ex.Message), HintType.Red)
        End Try
    End Sub

    Private Async Function CreateGameShortcutAsync() As Task
        Await Backend.RunAsync(Async Function()
            Try
                ' 用户可能从运行路径直接切换到另一个已安装 XInput 的版本。
                Await Backend.CallAsync("loader.sync")
                Dim result = Await Backend.CallAsync("game.createShortcut")
                Hint(TrFormat("Settings.ShortcutCreated", DesktopRpc.ValueText(result, "path")), HintType.Green)
            Catch ex As Exception
                Hint(TrSource(ex.Message), HintType.Red)
            End Try
        End Function, GameShortcutButton)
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

    Friend Event PageThemeChanged()

    Private Shared Sub AddOption(combo As MyComboBox, label As String, tag As String)
        Dim item As New MyComboBoxItem With {.Content = TrSource(label), .Tag = tag}
        item.SetResourceReference(StyleProperty, "MyComboBoxItem")
        combo.Items.Add(item)
    End Sub

    Private Sub InitializePersonalization()
        AddOption(LanguageCombo, "跟随系统", "System")
        AddOption(LanguageCombo, "简体中文", "zh-CN")
        AddOption(LanguageCombo, "English", "en-US")
        AddOption(ThemeCombo, "跟随系统", "Default")
        AddOption(ThemeCombo, "浅色", "Light")
        AddOption(ThemeCombo, "深色", "Dark")

        Dim selectedThemes = PageTheme.RotationThemes()
        For Each choice In PageTheme.Choices
            Dim optionButton As New RadioButton With {
                .Content = TrSource(choice.Title), .Tag = choice.Key, .IsChecked = choice.Key = PageTheme.Current
            }
            optionButton.SetResourceReference(StyleProperty, "UiSettingRadio")
            PageThemes.Children.Add(optionButton)

            Dim member As New MyCheckBox With {
                .Text = TrSource(choice.Title), .Tag = choice.Key, .Checked = selectedThemes.Contains(choice.Key),
                .Margin = New Thickness(4, 4, 4, 0)
            }
            AddHandler member.Change, AddressOf RotationMemberChanged
            RotationOptions.Children.Add(member)
        Next
        UpdateRotationSummary(selectedThemes.Length)
        RotateTheme.Checked = Settings.Get(Of Boolean)("UiRotateTheme")
        AddOption(BaStartupChoice, "随机", "Random")
        AddOption(BaStartupChoice, "阿罗娜", "Arona")
        AddOption(BaStartupChoice, "普拉娜", "Plana")
        BaStartupChoice.SelectedValue = Settings.Get(Of String)("UiBaStartup")
        If BaStartupChoice.SelectedIndex < 0 Then BaStartupChoice.SelectedIndex = 0
        StartupAnimation.Checked = Settings.Get(Of Boolean)("UiStartupAnimation")
        UpdateThemeOptions()
        Dim saved = Settings.Get(Of Integer)("UiLauncherTheme")
        For Each choice As RadioButton In ThemePresetPanel.Children
            If CInt(choice.Tag) = saved Then
                choice.IsChecked = True
                ShowPreset(choice)
            End If
            AddHandler choice.Checked, AddressOf OnPresetChecked
        Next

        AddSlider(CustomHslPanel, "色调", "UiLauncherThemeHue", 360, "°")
        AddSlider(CustomHslPanel, "饱和度", "UiLauncherThemeSat")
        AddSlider(CustomHslPanel, "亮度微调", "UiLauncherThemeLight", 20, "", 20)
        AddSlider(WindowOptions, "窗口不透明度", "UiLauncherTransparent")
        AddSlider(WindowOptions, "控件不透明度", "UiControlOpacity")
        PlainBackground.Checked = Settings.Get(Of Boolean)("UiPlainBackground")
        AddSlider(BackgroundOptions, "背景不透明度", "UiBackgroundOpacity")
        AddSlider(ImageEffects, "清晰度", "UiBackgroundClarity")
        If FrmMain?.ImgBack IsNot Nothing Then
            BackgroundPreview.SetBinding(Border.BackgroundProperty, New Binding("Background") With {.Source = FrmMain.ImgBack})
        End If
        UpdateBackgroundLabel()
    End Sub

    Private Shared Sub AddSlider(panel As StackPanel, label As String, key As String, Optional maximum As Integer = 100,
                                 Optional unit As String = "%", Optional offset As Integer = 0)
        Dim slider As New BeSlider(-offset, maximum, 1, Settings.Get(Of Integer)(key) - offset, unit) With {.IsLive = True}
        AddHandler slider.ValueCommitted, Sub(value)
            Settings.Set(key, CInt(value) + offset)
            slider.Accept()
            If key.StartsWith("UiLauncherTheme", StringComparison.Ordinal) Then ThemeRefresh()
        End Sub
        panel.Children.Add(New BeRow(TrSource(label), slider) With {.Margin = New Thickness(0, 6, 0, 0), .MinHeight = 28})
    End Sub

    Private Sub RotationMemberChanged(sender As Object, user As Boolean)
        If Not user Then Return
        Dim selected = RotationOptions.Children.OfType(Of MyCheckBox)().
            Where(Function(box) box.Checked).Select(Function(box) CStr(box.Tag)).ToArray()
        Settings.Set("UiRotationThemes", String.Join(",", selected))
        UpdateRotationSummary(selected.Length)
    End Sub

    Private Sub UpdateRotationSummary(count As Integer)
        RotationSummary.Text = TrFormat("Settings.RotationThemes", count, PageTheme.Choices.Length)
        System.Windows.Automation.AutomationProperties.SetName(RotationButton, RotationSummary.Text)
    End Sub

    Private Sub OnPageThemeChecked(sender As Object, e As RoutedEventArgs)
        Settings.Set("UiPageTheme", CStr(DirectCast(sender, RadioButton).Tag))
        PageTheme.Apply(Me)
        UpdateThemeOptions()
        RaiseEvent PageThemeChanged()
        UpdateBackgroundLabel()
    End Sub

    Private Sub UpdateThemeOptions()
        AccentPanel.Visibility = If(PageTheme.Current = "Default", Visibility.Visible, Visibility.Collapsed)
        BaStartupChoice.Visibility = If(PageTheme.Current = "BA", Visibility.Visible, Visibility.Collapsed)
        PreviewStartup.Visibility = If(PageTheme.ActiveResources?.Contains("UiStartup") = True, Visibility.Visible, Visibility.Collapsed)
    End Sub

    Private Sub OnPresetChecked(sender As Object, e As RoutedEventArgs)
        If PageTheme.Current <> "Default" Then Return
        Dim choice = DirectCast(sender, RadioButton)
        Settings.Set("UiLauncherTheme", CInt(choice.Tag))
        ShowPreset(choice)
    End Sub

    Private Sub ShowPreset(choice As RadioButton)
        PresetName.Text = TrSource(CStr(choice.Content))
        CustomHslPanel.Visibility = If(CInt(choice.Tag) = 14, Visibility.Visible, Visibility.Collapsed)
    End Sub

    Private Async Function OnLanguageChangedAsync() As Task
        If Loading Then Return
        Dim tag = TryCast(LanguageCombo.SelectedValue, String)
        If tag Is Nothing Then Return
        Await Backend.RunAsync(Async Function()
            Dim result = Await Backend.PatchAsync("app.Language", tag)
            Hint(If(DesktopRpc.ValueText(result, "warning") = "language_sync_pending",
                    Tr("Settings.LanguageSyncPending"), TrSource("界面语言将在重启后生效。")), HintType.Blue)
        End Function)
    End Function

    Private Async Function OnThemeChangedAsync() As Task
        If Loading Then Return
        Dim tag = TryCast(ThemeCombo.SelectedValue, String)
        If tag Is Nothing Then Return
        Await PatchAsync("app.Theme", tag)
    End Function

#End Region

#Region "日志与诊断"

    Private ReadOnly ModuleLogLevels As New Dictionary(Of String, MyComboBox)
    Private UpdatingLogs As Boolean

    Private Sub InitializeLogging()
        BindLogLevel(LogLevelCombo, "Level")
        For Each item In {("manager", "桌面管理器"), ("host", "游戏内宿主"), ("hooks", "Hook"),
                          ("model", "开屏"), ("custom_model", "第三方模型"), ("voice", "配音语言"),
                          ("music", "音乐更换"), ("camera", "相机与 MMD"), ("media_screen", "会客室媒体屏"),
                          ("combat_stats", "战斗数据"), ("actions", "持续冲刺"), ("ui", "界面增强"),
                          ("gacha", "寻访查询"), ("weapon_appearance", "管理员外观")}
            Dim combo As New MyComboBox With {.Height = 32, .SelectedValuePath = "Tag"}
            ModuleLogLevels.Add(item.Item1, combo)
            AddOption(combo, "跟随全局", "inherit")
            BindLogLevel(combo, "Modules." & item.Item1)
            LogModuleRows.Children.Add(New BeRow(TrSource(item.Item2), combo))
        Next
        AddHandler LogFolderButton.Click, Sub() OpenFolder(DiagnosticLogs.Folder)
        AddHandler ExportLogsButton.Click, Async Sub() Await ExportLogsAsync()
        AddHandler ClearLogsButton.Click, Async Sub() Await ClearLogsAsync()
    End Sub

    Private Sub BindLogLevel(combo As MyComboBox, key As String)
        For Each item In {("关闭", "off"), ("错误 · Error", "error"), ("警告 · Warn", "warn"),
                          ("信息 · Info", "info"), ("调试 · Debug", "debug"), ("追踪 · Trace", "trace")}
            AddOption(combo, item.Item1, item.Item2)
        Next
        AddHandler combo.SelectionChanged, Async Sub()
            If UpdatingLogs OrElse Loading OrElse Not Backend.Connected Then Return
            Dim value = TryCast(combo.SelectedValue, String)
            If String.IsNullOrEmpty(value) Then Return
            Await Backend.RunAsync(Async Function()
                Try
                    Await Backend.PatchAsync("mod.Logging." & key, value)
                    BetterEndfieldGuiLogger.Reload()
                    AppConfig = Await Backend.CallAsync("config.get")
                Finally
                    ApplyLogging()
                End Try
            End Function, SectionLogging)
        End Sub
    End Sub

    Private Sub ApplyLogging()
        UpdatingLogs = True
        Try
            Dim logging = DesktopRpc.Field(DesktopRpc.Field(AppConfig, "mod"), "logging")
            Dim moduleLevels = DesktopRpc.Field(logging, "modules")
            LogLevelCombo.SelectedValue = DesktopRpc.ValueText(logging, "level")
            If LogLevelCombo.SelectedIndex < 0 Then LogLevelCombo.SelectedValue = "info"
            For Each item In ModuleLogLevels
                Dim level = DesktopRpc.ValueText(moduleLevels, item.Key)
                item.Value.SelectedValue = If(String.IsNullOrEmpty(level), "inherit", level)
            Next
        Finally
            UpdatingLogs = False
        End Try
    End Sub

    Private Async Function ExportLogsAsync() As Task
        Dim dialog As New SaveFileDialog With {
            .Title = TrSource("导出日志"), .FileName = $"BetterEndfield-{DateTime.Now:yyyyMMdd-HHmmss}.zip",
            .DefaultExt = ".zip", .Filter = "ZIP (*.zip)|*.zip"}
        If Not dialog.ShowDialog(Window.GetWindow(Me)).GetValueOrDefault() Then Return
        Dim destination = dialog.FileName
        Await Backend.RunAsync(Async Function()
            Dim count = Await Task.Run(Function() DiagnosticLogs.Export(destination))
            If count > 0 Then
                Hint(TrSource("日志已导出"), HintType.Green)
            Else
                Hint(TrSource("暂无可导出的日志"), HintType.Blue)
            End If
        End Function, SectionLogging)
    End Function

    Private Async Function ClearLogsAsync() As Task
        Dim dialog As New BeConfirmDialog(TrSource("清空日志？"),
            {TrSource("将删除本软件保存的运行日志，保留战斗记录和已导出的文件。")},
            TrSource("清空日志"), TrSource("取消"), True) With {.Owner = Window.GetWindow(Me)}
        If Not dialog.ShowDialog().GetValueOrDefault() Then Return
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync("mod.Logging.Clear", "clear")
            Dim failed = Await Task.Run(Function() DiagnosticLogs.Clear())
            If failed = 0 Then
                Hint(TrSource("日志已清空"), HintType.Green)
            Else
                Hint(TrSource("部分日志暂时无法清空"), HintType.Red)
            End If
        End Function, SectionLogging)
    End Function

#End Region

#Region "提交"

    Private Async Function PatchAsync(key As String, value As Object) As Task
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync(key, value)
        End Function)
    End Function

#End Region

End Class
