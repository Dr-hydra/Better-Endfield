Imports System.Globalization
Imports System.Text.Json
Imports Microsoft.Win32

''' <summary>
''' OmniMix 音乐集成：把 OmniMix 输出的音乐送入游戏原生 Wwise 音乐总线。
''' <para>
''' 分区层级与字段对齐 WinUI3 版 <c>MusicPageScrollViewer</c>。注册状态走
''' <c>omnimix.getStatus</c>，注册与解除走 <c>omnimix.register</c> / <c>omnimix.unregister</c>
''' （Host 会顺带写回 <c>mod.OmniMixBackendExe</c> 与客户端标识）；其余开关与数值走
''' <c>config.patch</c>。
''' </para>
''' </summary>
Partial Public Class FeatureMusicPage
    Inherits Grid

    Private ReadOnly Backend As DesktopRpc
    Private Loading As Boolean

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        AddHandler ReplacementToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.MusicReplacementEnabled", ReplacementToggle)
        AddHandler LoginMusicToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.ReplaceLoginMusic", LoginMusicToggle)
        AddHandler MetaMusicToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.ReplaceMetaMusic", MetaMusicToggle)
        AddHandler GameplayMusicToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.ReplaceGameplayMusic", GameplayMusicToggle)
        AddHandler FallbackToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.FallbackToNativeMusic", FallbackToggle)
        AddHandler DiagnosticsToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.MusicDiagnostics", DiagnosticsToggle)
        AddHandler LatencyBox.LostKeyboardFocus, Async Sub(sender, e) Await CommitNumberAsync(LatencyBox, "mod.MusicTargetLatency", 0.1, 2.0)
        AddHandler PrebufferBox.LostKeyboardFocus, Async Sub(sender, e) Await CommitNumberAsync(PrebufferBox, "mod.MusicPrebufferMilliseconds", 50.0, 1000.0)
        AddHandler BrowseButton.Click, Async Sub(sender, e) Await RegisterAsync()
        AddHandler UnregisterButton.Click, Async Sub(sender, e) Await UnregisterAsync()
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Dim snapshot = Await Backend.CallAsync("config.get")
            Dim modSection = DesktopRpc.Field(snapshot, "mod")
            ReplacementToggle.SetChecked(IsTrue(modSection, "musicReplacementEnabled"), False)
            LoginMusicToggle.SetChecked(IsTrue(modSection, "replaceLoginMusic"), False)
            MetaMusicToggle.SetChecked(IsTrue(modSection, "replaceMetaMusic"), False)
            GameplayMusicToggle.SetChecked(IsTrue(modSection, "replaceGameplayMusic"), False)
            FallbackToggle.SetChecked(IsTrue(modSection, "fallbackToNativeMusic"), False)
            DiagnosticsToggle.SetChecked(IsTrue(modSection, "musicDiagnostics"), False)
            LatencyBox.Text = NumberText(modSection, "musicTargetLatency")
            PrebufferBox.Text = NumberText(modSection, "musicPrebufferMilliseconds")
            ApplyRegistration(Await Backend.CallAsync("omnimix.getStatus"))
        Finally
            Loading = False
        End Try
    End Function

    Private Shared Function IsTrue(section As JsonElement, key As String) As Boolean
        Return DesktopRpc.Field(section, key).ValueKind = JsonValueKind.True
    End Function

    Private Shared Function NumberText(section As JsonElement, key As String) As String
        Dim value = DesktopRpc.Field(section, key)
        If value.ValueKind <> JsonValueKind.Number Then Return ""
        Return value.GetDouble().ToString("0.###", CultureInfo.InvariantCulture)
    End Function

    ''' <summary>注册状态文案与 WinUI3 的 <c>ApplyOmniMixRegistration</c> 一致。</summary>
    Private Sub ApplyRegistration(status As JsonElement)
        Dim registered = DesktopRpc.Field(status, "registered").ValueKind = JsonValueKind.True
        Dim valid = DesktopRpc.Field(status, "valid").ValueKind = JsonValueKind.True
        Dim backendExe = DesktopRpc.ValueText(status, "backendExe")
        Dim clientId = DesktopRpc.ValueText(status, "clientId")
        Dim version = DesktopRpc.ValueText(status, "backendVersion")
        Dim reason = DesktopRpc.ValueText(status, "reason")

        BackendPathBox.Text = backendExe
        If Not registered Then
            RegistrationStatus.Text = "尚未注册 OmniMix 后端"
        ElseIf valid Then
            RegistrationStatus.Text = If(version.Length > 0, $"OmniMix 后端 {version}", "OmniMix 后端路径有效")
        Else
            RegistrationStatus.Text = $"OmniMix 后端不可用：{reason}"
        End If
        ClientIdText.Text = If(clientId.Length > 0, $"客户端标识：{clientId}", "客户端标识将在注册时生成。")
        UnregisterButton.IsEnabled = registered
    End Sub

    Private Async Function RegisterAsync() As Task
        Dim picker As New OpenFileDialog With {
            .Filter = "OmniMix 后端 (OmniMixPlayer.Backend.exe)|OmniMixPlayer.Backend.exe|可执行文件 (*.exe)|*.exe",
            .Title = "选择 OmniMixPlayer.Backend.exe"
        }
        If Not picker.ShowDialog().GetValueOrDefault() Then Return
        Await Backend.RunAsync(Async Function()
            ApplyRegistration(Await Backend.CallAsync("omnimix.register", New With {.backendPath = picker.FileName}))
            Hint("OmniMix 后端已注册；注册只保存路径。", HintType.Green)
        End Function)
    End Function

    Private Async Function UnregisterAsync() As Task
        Await Backend.RunAsync(Async Function()
            ApplyRegistration(Await Backend.CallAsync("omnimix.unregister"))
            ReplacementToggle.SetChecked(False, False)
            Hint("OmniMix 注册已清除；未删除任何程序文件。", HintType.Green)
        End Function)
    End Function

    Private Async Function OnToggleAsync(user As Boolean, key As String, box As MyCheckBox) As Task
        If Not user OrElse Loading Then Return
        Dim desired = box.Checked
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.PatchAsync(key, desired)
            Catch
                box.SetChecked(Not desired, False)
                Throw
            End Try
        End Function)
    End Function

    ''' <summary>数值框失焦时提交；越界或解析失败就提示并回读后端值，不提交。</summary>
    Private Async Function CommitNumberAsync(box As MyTextBox, key As String, minimum As Double, maximum As Double) As Task
        If Loading Then Return
        Dim parsed As Double
        If Not Double.TryParse(box.Text.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, parsed) OrElse
           parsed < minimum OrElse parsed > maximum Then
            Hint($"请输入 {minimum} 到 {maximum} 之间的数值。", HintType.Red)
            Await ReloadSafelyAsync()
            Return
        End If
        box.Text = parsed.ToString("0.###", CultureInfo.InvariantCulture)
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync(key, parsed)
        End Function)
    End Function

    ''' <summary>校验失败后回读后端值；RPC 未连接时静默跳过，不抛未捕获异常。</summary>
    Private Async Function ReloadSafelyAsync() As Task
        If Not Backend.Connected Then Return
        Await Backend.RunAsync(AddressOf LoadAsync)
    End Function

End Class
