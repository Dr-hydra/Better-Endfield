Imports System.Windows.Controls.Primitives
Imports System.Windows.Interop
Imports BetterEndfieldNext.Core.Services

''' <summary>仅在用户主动录入时捕获按键。调用方保存成功后回填 Hotkey。</summary>
Public Class MyHotkeyBox
    Inherits ToggleButton

    Public Event HotkeyCaptured(value As String)
    Friend Property CaptureVirtualKey As Boolean
    Friend Property CapturedKeyCode As Integer
    Private Saved As String = "NONE"
    Private OwnerWindow As Window

    Public Sub New()
        SetResourceReference(StyleProperty, "UiHotkeyStyle")
        InputMethod.SetIsInputMethodEnabled(Me, False)
        ToolTip = TrSource("点击后按单键或组合键，Backspace / Delete 清空，点击其他位置取消")
        AddHandler Unloaded, Sub() IsChecked = False
        Content = DisplayName(Saved)
    End Sub

    Public Property Hotkey As String
        Get
            Return Saved
        End Get
        Set(value As String)
            Saved = If(String.IsNullOrWhiteSpace(value), "NONE", value)
            If Not IsChecked.GetValueOrDefault() Then Content = DisplayName(Saved)
        End Set
    End Property

    Private Shared Function DisplayName(value As String) As String
        If value = "NONE" Then Return TrSource("未设置")
        Return value.Replace("CTRL", "Ctrl").Replace("SHIFT", "Shift").Replace("ALT", "Alt").
            Replace("WIN", "Win").Replace("+", " + ").Replace("BACKSLASH", "\").
            Replace("NUMPAD_ENTER", "Num Enter").Replace("NUMPAD", "Num ").
            Replace("ADD", "Num +").Replace("SUBTRACT", "Num -").Replace("PLUS", "=").
            Replace("DIVIDE", "Num /").Replace("MULTIPLY", "Num *").Replace("DECIMAL", "Num .")
    End Function

    Protected Overrides Sub OnChecked(e As RoutedEventArgs)
        MyBase.OnChecked(e)
        Focus()
        Content = TrSource("请按下快捷键")
        OwnerWindow = Window.GetWindow(Me)
        If OwnerWindow IsNot Nothing Then
            AddHandler OwnerWindow.PreviewMouseDown, AddressOf CancelOutside
            AddHandler OwnerWindow.Deactivated, AddressOf CancelRecording
        End If
    End Sub

    Private Sub CancelOutside(sender As Object, e As MouseButtonEventArgs)
        If Not IsMouseOver Then IsChecked = False
    End Sub

    Private Sub CancelRecording(sender As Object, e As EventArgs)
        IsChecked = False
    End Sub

    Protected Overrides Sub OnLostKeyboardFocus(e As KeyboardFocusChangedEventArgs)
        IsChecked = False
        MyBase.OnLostKeyboardFocus(e)
    End Sub

    Protected Overrides Sub OnUnchecked(e As RoutedEventArgs)
        If OwnerWindow IsNot Nothing Then
            RemoveHandler OwnerWindow.PreviewMouseDown, AddressOf CancelOutside
            RemoveHandler OwnerWindow.Deactivated, AddressOf CancelRecording
            OwnerWindow = Nothing
        End If
        Content = DisplayName(Saved)
        MyBase.OnUnchecked(e)
    End Sub

    Private Shared Function ModifierPrefix(mods As ModifierKeys) As String
        Dim prefix = ""
        If mods.HasFlag(ModifierKeys.Control) Then prefix &= "CTRL+"
        If mods.HasFlag(ModifierKeys.Alt) Then prefix &= "ALT+"
        If mods.HasFlag(ModifierKeys.Shift) Then prefix &= "SHIFT+"
        ' WPF 的 Modifiers 可能省略 Windows 键。
        If Keyboard.IsKeyDown(Key.LWin) OrElse Keyboard.IsKeyDown(Key.RWin) Then prefix &= "WIN+"
        Return prefix
    End Function

    Protected Overrides Sub OnPreviewKeyDown(e As KeyEventArgs)
        MyBase.OnPreviewKeyDown(e)
        If e.IsRepeat Then
            e.Handled = True
            Return
        End If
        If Not IsChecked.GetValueOrDefault() Then Return
        e.Handled = True
        Dim pressed = If(e.Key = Key.System, e.SystemKey, e.Key)
        Dim value = "NONE"
        If pressed <> Key.Back AndAlso pressed <> Key.Delete Then
            Dim prefix = ModifierPrefix(e.KeyboardDevice.Modifiers)
            Select Case pressed
                Case Key.LeftCtrl, Key.RightCtrl, Key.LeftAlt, Key.RightAlt, Key.LeftShift, Key.RightShift, Key.LWin, Key.RWin
                    Content = DisplayName(prefix) & "…"
                    Return
            End Select
            ' Enter 和小键盘 Enter 共用 VK_RETURN，消息第 24 位区分扩展键。
            Dim extended = (ComponentDispatcher.CurrentKeyboardMessage.lParam.ToInt64() And &H1000000L) <> 0
            Dim vk = KeyInterop.VirtualKeyFromKey(pressed)
            Dim name = HotkeyService.GetKeyName(vk, extended)
            If CaptureVirtualKey Then
                CapturedKeyCode = vk
                value = prefix & VirtualKeyName(vk)
            ElseIf name = "" OrElse Not HotkeyService.TryNormalize(prefix & name, value) Then
                Content = TrSource("暂不支持，请换一个键")
                Return
            End If
        End If
        IsChecked = False
        If value <> Saved Then RaiseEvent HotkeyCaptured(value)
    End Sub

    Friend Shared Function VirtualKeyName(vk As Integer) As String
        Dim name = HotkeyService.GetKeyName(vk, False)
        If name <> "" Then Return name
        Return KeyInterop.KeyFromVirtualKey(vk).ToString().ToUpperInvariant()
    End Function

    Protected Overrides Sub OnPreviewKeyUp(e As KeyEventArgs)
        MyBase.OnPreviewKeyUp(e)
        If IsChecked.GetValueOrDefault() Then
            e.Handled = True
            Dim prefix = ModifierPrefix(e.KeyboardDevice.Modifiers)
            Content = If(prefix = "", TrSource("请按下快捷键"), DisplayName(prefix) & "…")
        End If
    End Sub
End Class
