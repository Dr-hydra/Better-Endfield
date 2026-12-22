Imports BetterEndfieldNext.UI.Services
Imports System.Text.Json

''' <summary>
''' 界面增强：移动端 UI 模式 / UID 水印 / HUD 显示。
''' <para>
''' 分区层级与字段对齐 WinUI3 版 <c>UiPageScrollViewer</c>；配置键
''' <c>mod.MobileUiEnabled</c> / <c>mod.HideUidEnabled</c> / <c>mod.HideHudEnabled</c> /
''' <c>mod.HideHudToggleHotkey</c> 走 <c>config.patch</c>。
''' </para>
''' </summary>
Partial Public Class FeatureUiPage
    Inherits Grid

    Private ReadOnly Backend As DesktopRpc
    Private Loading As Boolean

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        AddHandler MobileUiToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.MobileUiEnabled", MobileUiToggle)
        AddHandler HideUidToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.HideUidEnabled", HideUidToggle)
        AddHandler HideHudToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.HideHudEnabled", HideHudToggle)
        AddHandler HideHudHotkeyBox.LostKeyboardFocus, Async Sub(sender, e) Await CommitHotkeyAsync()
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Dim snapshot = Await Backend.CallAsync("config.get")
            Dim modSection = DesktopRpc.Field(snapshot, "mod")
            MobileUiToggle.SetChecked(DesktopRpc.Field(modSection, "mobileUiEnabled").ValueKind = JsonValueKind.True, False)
            HideUidToggle.SetChecked(DesktopRpc.Field(modSection, "hideUidEnabled").ValueKind = JsonValueKind.True, False)
            HideHudToggle.SetChecked(DesktopRpc.Field(modSection, "hideHudEnabled").ValueKind = JsonValueKind.True, False)
            HideHudHotkeyBox.Text = DesktopRpc.ValueText(modSection, "hideHudToggleHotkey")
        Finally
            Loading = False
        End Try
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

    ''' <summary>
    ''' HUD 热键是文本输入（与 WinUI3 一致，不是录制器）；按 <c>HotkeyService.TryNormalize</c> 的词汇表本地校验，
    ''' 不合法就提示并还原，不提交给后端。
    ''' </summary>
    Private Async Function CommitHotkeyAsync() As Task
        If Loading Then Return
        Dim normalized As String = ""
        If Not HotkeyService.TryNormalize(HideHudHotkeyBox.Text, normalized) Then
            Hint("HUD 热键无效：请输入单个字母、数字或 F1-F24（小键盘已留给 MMD）。", HintType.Red)
            Await ReloadSafelyAsync()
            Return
        End If
        HideHudHotkeyBox.Text = normalized
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync("mod.HideHudToggleHotkey", normalized)
        End Function)
    End Function

    ''' <summary>校验失败后回读后端值；RPC 未连接时静默跳过，不抛未捕获异常。</summary>
    Private Async Function ReloadSafelyAsync() As Task
        If Not Backend.Connected Then Return
        Await Backend.RunAsync(AddressOf LoadAsync)
    End Function

End Class
