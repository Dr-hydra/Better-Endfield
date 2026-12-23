Imports System.Globalization
Imports System.Text.Json
Imports Microsoft.Win32

''' <summary>
''' OmniMix 音乐更换：把 OmniMix 输出的音乐送入游戏原生 Wwise 音乐总线。
''' <para>
''' 配置字段对齐 WinUI3 版 <c>MusicPageScrollViewer</c>。注册状态走
''' <c>omnimix.getStatus</c>，注册与解除走 <c>omnimix.register</c> / <c>omnimix.unregister</c>
''' （Host 会顺带写回 <c>mod.OmniMixBackendExe</c> 与客户端标识）；其余开关与数值走
''' <c>config.patch</c>。
''' </para>
''' </summary>
Partial Public Class FeatureMusicPage
    Inherits Grid

    Private ReadOnly Backend As DesktopRpc
    Private Loading As Boolean
    Private Registration As JsonElement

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
        AddHandler BackendPathBox.TextChanged, Sub() RefreshRegistration()
        AddHandler BackendPathBox.PreviewKeyDown, AddressOf PathKeyDown
        AddHandler BrowseButton.Click, Async Sub()
            Dim path = PickBackend()
            If path IsNot Nothing Then Await RegisterAsync(path)
        End Sub
        AddHandler RegisterButton.Click, Async Sub() Await RegisterAsync(BackendPathBox.Text)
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
            LatencyBox.Tag = LatencyBox.Text
            PrebufferBox.Tag = PrebufferBox.Text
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
        Return value.GetDouble().ToString("0.########", CultureInfo.InvariantCulture)
    End Function

    Private Sub ApplyRegistration(status As JsonElement)
        Registration = status
        BackendPathBox.Text = DesktopRpc.ValueText(status, "backendExe")
        RefreshRegistration()
    End Sub

    Private Function HasNewPath() As Boolean
        Return Not String.Equals(BackendPathBox.Text.Trim(), DesktopRpc.ValueText(Registration, "backendExe"),
                                 StringComparison.OrdinalIgnoreCase)
    End Function

    Private Sub RefreshRegistration()
        Dim registered = IsTrue(Registration, "registered")
        Dim valid = IsTrue(Registration, "valid")
        Dim clientId = DesktopRpc.ValueText(Registration, "clientId")
        Dim version = DesktopRpc.ValueText(Registration, "backendVersion")
        Dim edited = HasNewPath()
        Dim canRegister = edited OrElse (registered AndAlso valid AndAlso clientId.Length = 0)

        RegisterButton.Visibility = If(canRegister, Visibility.Visible, Visibility.Collapsed)
        RegisterButton.IsEnabled = Not String.IsNullOrWhiteSpace(BackendPathBox.Text)
        UnregisterButton.Visibility = If(registered AndAlso Not edited, Visibility.Visible, Visibility.Collapsed)
        UnregisterButton.IsEnabled = registered
        ClientIdText.Text = If(edited OrElse clientId.Length = 0, "", TrFormat("Music.Client", clientId))
        BackendPathBox.ToolTip = If(BackendPathBox.Text.Length > 0, BackendPathBox.Text, Nothing)
        If edited Then
            RegistrationStatus.Text = Tr("Music.Pending")
        ElseIf Not registered Then
            RegistrationStatus.Text = TrSource("尚未注册 OmniMix 后端")
        ElseIf Not valid Then
            Dim reason = DesktopRpc.ValueText(Registration, "reason")
            RegistrationStatus.Text = TrFormat("Music.Unavailable", Tr("Music.Reason." & reason, reason))
        ElseIf clientId.Length = 0 Then
            RegistrationStatus.Text = Tr("Music.MissingClient")
        Else
            RegistrationStatus.Text = If(version.Length = 0 OrElse version = "0.0.0.0", Tr("Music.Valid"), TrFormat("Music.Version", version))
        End If
    End Sub

    Private Async Sub PathKeyDown(sender As Object, e As KeyEventArgs)
        If e.Key = Key.Escape Then
            e.Handled = True
            ApplyRegistration(Registration)
        ElseIf e.Key = Key.Enter AndAlso RegisterButton.IsVisible AndAlso RegisterButton.IsEnabled Then
            e.Handled = True
            Await RegisterAsync(BackendPathBox.Text)
        End If
    End Sub

    Private Function PickBackend() As String
        Dim picker As New OpenFileDialog With {
            .Filter = "OmniMixPlayer.Backend.exe|OmniMixPlayer.Backend.exe|" & Tr("Music.Executable") & " (*.exe)|*.exe",
            .Title = Tr("Music.Browse")
        }
        Return If(picker.ShowDialog(Window.GetWindow(Me)).GetValueOrDefault(), picker.FileName, Nothing)
    End Function

    Private Async Function RegisterPathAsync(path As String) As Task
        Try
            ApplyRegistration(Await Backend.CallAsync("omnimix.register", New With {.backendPath = path.Trim()}))
        Catch ex As BetterEndfieldNext.Core.Rpc.RpcCallException
            Dim message = TrSource(ex.Message)
            If IsEnglish AndAlso message.StartsWith("OmniPcmShared ABI ", StringComparison.Ordinal) Then
                message = Tr("Music.Reason.sdk_abi_incompatible")
            End If
            Throw New InvalidOperationException(message, ex)
        End Try
    End Function

    Private Async Function RegisterAsync(path As String) As Task
        Await Backend.RunAsync(Async Function()
            Await RegisterPathAsync(path)
            Hint(Tr("Music.Registered"), HintType.Green)
        End Function, RegistrationSection)
    End Function

    Private Async Function UnregisterAsync() As Task
        Await Backend.RunAsync(Async Function()
            ApplyRegistration(Await Backend.CallAsync("omnimix.unregister"))
            ReplacementToggle.SetChecked(False, False)
            Hint(Tr("Music.Unregistered"), HintType.Green)
        End Function, RegistrationSection)
    End Function

    ' 仅在开启音乐更换时检查当前注册。其他场景设置和本地播放不依赖 OmniMix。
    Private Async Function EnsureBackendAsync() As Task(Of Boolean)
        If HasNewPath() AndAlso Not String.IsNullOrWhiteSpace(BackendPathBox.Text) Then
            Await RegisterPathAsync(BackendPathBox.Text)
            Return True
        End If

        ApplyRegistration(Await Backend.CallAsync("omnimix.getStatus"))
        If IsTrue(Registration, "valid") AndAlso IsTrue(Registration, "registered") Then
            If String.IsNullOrWhiteSpace(DesktopRpc.ValueText(Registration, "clientId")) Then
                Await RegisterPathAsync(BackendPathBox.Text)
            End If
            Return True
        End If
        Dim path = PickBackend()
        If path Is Nothing Then Return False
        Await RegisterPathAsync(path)
        Return True
    End Function

    Private Async Function OnToggleAsync(user As Boolean, key As String, box As MyCheckBox) As Task
        If Not user OrElse Loading Then Return
        Dim desired = box.Checked
        Await Backend.RunAsync(Async Function()
            Try
                If box Is ReplacementToggle AndAlso desired Then
                    If Not Await EnsureBackendAsync() Then
                        box.SetChecked(False, False)
                        Return
                    End If
                End If
                Await Backend.PatchAsync(key, desired)
            Catch
                box.SetChecked(Not desired, False)
                Throw
            End Try
        End Function, If(box Is ReplacementToggle, DirectCast(RegistrationSection, UIElement), box))
    End Function

    Private Async Function CommitNumberAsync(box As MyTextBox, key As String, minimum As Double, maximum As Double) As Task
        If Loading OrElse box.Text = CStr(box.Tag) Then Return
        Dim parsed As Double
        If Not Double.TryParse(box.Text.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, parsed) OrElse
           Not Double.IsFinite(parsed) OrElse parsed < minimum OrElse parsed > maximum Then
            Hint(TrFormat("Camera.Range", minimum, maximum), HintType.Red)
            box.Text = CStr(box.Tag)
            Return
        End If
        ' 原生模块以整数毫秒读取预缓冲。
        If box Is PrebufferBox Then parsed = Math.Truncate(parsed)
        Dim value = parsed.ToString("0.########", CultureInfo.InvariantCulture)
        box.Text = value
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.PatchAsync(key, parsed)
                box.Tag = value
            Catch
                box.Text = CStr(box.Tag)
                Throw
            End Try
        End Function, box)
    End Function
End Class
