Imports System.Text.Json

''' <summary>
''' 界面增强：移动端 UI 模式 / UID 水印 / HUD 显示。
''' <para>
''' 配置字段对齐 WinUI3 版 <c>UiPageScrollViewer</c>；配置键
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
        AddHandler HideHudHotkeyBox.HotkeyCaptured, Async Sub(value)
            If Loading Then Return
            Await Backend.RunAsync(Async Function()
                Await Backend.PatchAsync("mod.HideHudToggleHotkey", value)
                HideHudHotkeyBox.Hotkey = value
            End Function, HideHudHotkeyBox)
        End Sub
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Dim snapshot = Await Backend.CallAsync("config.get")
            Dim modSection = DesktopRpc.Field(snapshot, "mod")
            MobileUiToggle.SetChecked(DesktopRpc.Field(modSection, "mobileUiEnabled").ValueKind = JsonValueKind.True, False)
            HideUidToggle.SetChecked(DesktopRpc.Field(modSection, "hideUidEnabled").ValueKind = JsonValueKind.True, False)
            HideHudToggle.SetChecked(DesktopRpc.Field(modSection, "hideHudEnabled").ValueKind = JsonValueKind.True, False)
            HideHudHotkeyBox.Hotkey = DesktopRpc.ValueText(modSection, "hideHudToggleHotkey")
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
End Class
