Imports System.Text.Json
Imports Microsoft.Win32

''' <summary>
''' 「设置」页右页。原先走 <c>schema.getPage</c> 动态渲染，现已改为固定页面。
''' <para>
''' 四个分区走侧栏：运行路径 / 加载方式 / 桌面快捷方式 / 个性化。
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

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        LanguageCombo.SelectedValuePath = "Tag"
        ThemeCombo.SelectedValuePath = "Tag"
        LauncherCombo.SelectedValuePath = "Tag"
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
        SectionShortcuts.Visibility = If(section = "shortcuts", Visibility.Visible, Visibility.Collapsed)
        SectionPersonalization.Visibility =
            If(section = "personalization" OrElse section = "colors" OrElse section = "background" OrElse section = "appearance",
               Visibility.Visible, Visibility.Collapsed)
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
        Finally
            Loading = False
        End Try
        RefreshPersonalization()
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
