Imports System.Globalization

''' <summary>
''' 快捷键录制控件：只读输入框 + 「清除」按钮，点击后按下组合键即录制。
''' <para>
''' QING.UIKIT 没有对应控件。录制结果按 <c>HotkeyService.TryNormalize</c> 的词汇表本地校验，
''' 不合法的按键直接提示并回退，不提交给后端（否则 PageUp、OemComma 之类会静默失败）。
''' </para>
''' </summary>
Public Class BeKeycap
    Inherits Grid

    ''' <summary>录到合法组合键后触发；参数为后端可接受的规范化字符串（如 <c>CTRL+SHIFT+F11</c>）。</summary>
    Public Event ValueCommitted(value As String)

    Private ReadOnly Input As New MyTextBox With {
        .Height = 32,
        .IsReadOnly = True,
        .HintText = "点击后按下组合键"
    }
    Private ReadOnly BtnClear As New MyButton With {
        .Text = "清除",
        .Height = 32,
        .MinWidth = 52,
        .Padding = New Thickness(8, 0, 8, 0)
    }
    Private Saved As String

    Public Sub New(current As String)
        ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
        ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
        Saved = If(current, "")
        Input.Text = Saved
        Grid.SetColumn(BtnClear, 1)
        BtnClear.Margin = New Thickness(8, 0, 0, 0)
        Children.Add(Input)
        Children.Add(BtnClear)
        AddHandler Input.PreviewKeyDown, AddressOf CaptureKey
        AddHandler BtnClear.Click, Sub(sender, e) Commit(String.Empty)
    End Sub

    Public ReadOnly Property Value As String
        Get
            Return Saved
        End Get
    End Property

    ''' <summary>提交失败时退回上一次保存的组合键。</summary>
    Public Sub Revert()
        Input.Text = Saved
    End Sub

    Private Sub Commit(shortcut As String)
        If String.Equals(shortcut, Saved, StringComparison.Ordinal) Then Return
        Saved = shortcut
        Input.Text = shortcut
        RaiseEvent ValueCommitted(shortcut)
    End Sub

    Private Sub CaptureKey(sender As Object, e As KeyEventArgs)
        If e.IsRepeat Then Return
        Dim pressed = If(e.Key = Key.System, e.SystemKey, e.Key)
        Dim modifiers = Keyboard.Modifiers

        '裸 Tab 与 Esc 留给焦点导航和取消，不当作快捷键
        If modifiers = ModifierKeys.None AndAlso (pressed = Key.Tab OrElse pressed = Key.Escape) Then
            If pressed = Key.Escape Then Revert()
            Return
        End If

        '只按修饰键不算录入
        Select Case pressed
            Case Key.LeftCtrl, Key.RightCtrl, Key.LeftAlt, Key.RightAlt, Key.LeftShift, Key.RightShift, Key.LWin, Key.RWin
                Return
        End Select

        e.Handled = True
        Dim token = TryMapKey(pressed)
        If token Is Nothing Then
            Hint($"不支持的按键：{pressed}", HintType.Red)
            Revert()
            Return
        End If

        Dim parts As New List(Of String)
        If modifiers.HasFlag(ModifierKeys.Control) Then parts.Add("CTRL")
        If modifiers.HasFlag(ModifierKeys.Alt) Then parts.Add("ALT")
        If modifiers.HasFlag(ModifierKeys.Shift) Then parts.Add("SHIFT")
        If modifiers.HasFlag(ModifierKeys.Windows) Then parts.Add("WIN")
        parts.Add(token)
        Commit(String.Join("+", parts))
    End Sub

    ''' <summary>把 WPF 按键映射到 <c>HotkeyService</c> 接受的词汇；不支持时返回 <c>Nothing</c>。</summary>
    Private Shared Function TryMapKey(key As Key) As String
        If key >= Key.D0 AndAlso key <= Key.D9 Then Return (key - Key.D0).ToString(CultureInfo.InvariantCulture)
        If key >= Key.A AndAlso key <= Key.Z Then Return key.ToString()
        If key >= Key.NumPad0 AndAlso key <= Key.NumPad9 Then Return "NUMPAD" & (key - Key.NumPad0).ToString(CultureInfo.InvariantCulture)
        If key >= Key.F1 AndAlso key <= Key.F24 Then Return key.ToString()
        Select Case key
            Case Key.Enter : Return "ENTER"
            Case Key.Space : Return "SPACE"
            Case Key.Tab : Return "TAB"
            Case Key.Escape : Return "ESC"
            Case Key.Oem5, Key.OemBackslash : Return "BACKSLASH"
            Case Key.OemMinus, Key.Subtract : Return If(key = Key.Subtract, "SUBTRACT", "-")
            Case Key.OemPlus, Key.Add : Return If(key = Key.Add, "ADD", "PLUS")
            Case Key.Multiply : Return "MULTIPLY"
            Case Key.Divide : Return "DIVIDE"
            Case Key.Decimal : Return "DECIMAL"
            Case Key.Up : Return "UP"
            Case Key.Down : Return "DOWN"
            Case Key.Left : Return "LEFT"
            Case Key.Right : Return "RIGHT"
            Case Else : Return Nothing
        End Select
    End Function
End Class
