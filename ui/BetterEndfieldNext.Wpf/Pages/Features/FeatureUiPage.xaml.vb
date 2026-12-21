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
        If Not TryNormalizeHotkey(HideHudHotkeyBox.Text, normalized) Then
            Hint("HUD 热键无效：请输入单个字母、数字或 F1-F24（小键盘已留给 MMD）。", HintType.Red)
            Await ReloadSafelyAsync()
            Return
        End If
        HideHudHotkeyBox.Text = normalized
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync("mod.HideHudToggleHotkey", normalized)
        End Function)
    End Function

    ''' <summary>与 <c>HotkeyService.TryNormalize</c> 同一套规则：修饰键只认 CTRL/ALT/SHIFT/WIN，主键走固定词汇表。</summary>
    Private Shared Function TryNormalizeHotkey(value As String, ByRef normalized As String) As Boolean
        normalized = If(value, "").Trim().Replace(" ", "").ToUpperInvariant()
        If normalized = "+" Then normalized = "PLUS"
        If normalized.EndsWith("++", StringComparison.Ordinal) Then normalized = normalized.Substring(0, normalized.Length - 1) & "PLUS"
        If normalized = "NONE" OrElse normalized = "OFF" OrElse normalized = "DISABLED" Then
            normalized = "NONE"
            Return True
        End If
        Dim parts = normalized.Split("+"c, StringSplitOptions.RemoveEmptyEntries)
        If parts.Length = 0 Then Return False
        For index = 0 To parts.Length - 2
            If parts(index) <> "CTRL" AndAlso parts(index) <> "ALT" AndAlso parts(index) <> "SHIFT" AndAlso parts(index) <> "WIN" Then Return False
        Next
        Dim key = parts(parts.Length - 1)
        If key = "\" OrElse key = "、" OrElse key = "OEM_5" Then key = "BACKSLASH"
        If key = "MINUS" OrElse key = "OEM_MINUS" Then key = "-"
        If key = "OEMPLUS" OrElse key = "OEM_PLUS" OrElse key = "=" Then key = "PLUS"
        If key = "NUMPAD_MINUS" OrElse key = "NUMPADSUBTRACT" Then key = "SUBTRACT"
        If key = "NUMPAD_PLUS" OrElse key = "NUMPADADD" Then key = "ADD"
        parts(parts.Length - 1) = key
        normalized = String.Join("+", parts)
        If key.Length = 1 AndAlso (Char.IsAsciiLetterOrDigit(key(0)) OrElse key = "-") Then Return True
        Select Case key
            Case "ENTER", "NUMPAD_ENTER", "SPACE", "TAB", "ESC", "BACKSLASH", "PLUS", "ADD",
                 "SUBTRACT", "MULTIPLY", "DIVIDE", "DECIMAL", "UP", "DOWN", "LEFT", "RIGHT"
                Return True
        End Select
        If key.StartsWith("NUMPAD", StringComparison.Ordinal) AndAlso key.Length = 7 AndAlso
           key(key.Length - 1) >= "0"c AndAlso key(key.Length - 1) <= "9"c Then Return True
        Dim number As Integer
        Return key.StartsWith("F"c) AndAlso Integer.TryParse(key.Substring(1), number) AndAlso number >= 1 AndAlso number <= 24
    End Function

    ''' <summary>校验失败后回读后端值；RPC 未连接时静默跳过，不抛未捕获异常。</summary>
    Private Async Function ReloadSafelyAsync() As Task
        If Not Backend.Connected Then Return
        Await Backend.RunAsync(AddressOf LoadAsync)
    End Function

End Class
