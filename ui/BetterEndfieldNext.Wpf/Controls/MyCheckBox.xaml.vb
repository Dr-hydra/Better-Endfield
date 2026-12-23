Imports System.Windows.Markup

<ContentProperty("Inlines")>
Public Class MyCheckBox
    Implements ISettingControl

    ''' <summary>
    ''' 开关状态改变。
    ''' </summary>
    ''' <param name="user">是否为用户手动改变的勾选状态。</param>
    Public Event Change(sender As Object, user As Boolean)
    Public Event PreviewChange(sender As Object, e As RouteEventArgs)

    '自定义属性
    Public Property Checked As Boolean
        Get
            Return GetValue(CheckedProperty)
        End Get
        Set(value As Boolean)
            SetChecked(value, False)
        End Set
    End Property
    Public Shared ReadOnly CheckedProperty As DependencyProperty =
        DependencyProperty.Register("Checked", GetType(Boolean), GetType(MyCheckBox), New PropertyMetadata(False))

    ' 保留旧页面的 Change / PreviewChange 约定，鼠标和键盘操作统一交给原生控件。
    Private Sub SwitchClicked() Handles SwitchControl.Click
        SetChecked(SwitchControl.IsChecked.GetValueOrDefault(), True)
        If SwitchControl.IsChecked <> Checked Then
            SwitchControl.GetBindingExpression(CheckBox.IsCheckedProperty).UpdateTarget()
        End If
    End Sub

    Public Sub SetChecked(value As Boolean, user As Boolean)
        Try
            If value = Checked Then Return

            'Preview 事件
            If value AndAlso user Then
                Dim e = New RouteEventArgs(user)
                RaiseEvent PreviewChange(Me, e)
                If e.Handled Then Return
            End If

            SetValue(CheckedProperty, value)
            If IsLoaded Then RaiseEvent Change(Me, user)

            RaiseCustomEvent()
        Catch ex As Exception
            Logger.Warn(ex, "设置开关状态失败")
        End Try
    End Sub

    Public ReadOnly Property Inlines As InlineCollection
        Get
            Return LabText.Inlines
        End Get
    End Property
    Public Property Text As String
        Get
            Return GetValue(TextProperty)
        End Get
        Set(value As String)
            SetValue(TextProperty, value)
        End Set
    End Property '内容
    Public Shared ReadOnly TextProperty As DependencyProperty = DependencyProperty.Register("Text", GetType(String), GetType(MyCheckBox), New PropertyMetadata(New PropertyChangedCallback(
    Sub(sender As DependencyObject, e As DependencyPropertyChangedEventArgs)
        Dim box = DirectCast(sender, MyCheckBox)
        box.LabText.Text = CStr(e.NewValue)
        ' 模型包标题行已有独立的名称，只需显示开关本身。
        Dim standalone = String.IsNullOrEmpty(box.LabText.Text)
        box.SwitchControl.SetResourceReference(StyleProperty, If(standalone, "UiCompactToggle", "UiSettingToggle"))
        box.SwitchControl.Content = If(standalone, Nothing, box.LabText)
    End Sub)))

#Region "设置"

    Private Sub RefreshSetting(NewValue As String) Implements ISettingControl.RefreshSetting
        Checked = Boolean.Parse(NewValue)
    End Sub

    Private Function GetCurrentSetting() As String Implements ISettingControl.GetCurrentSetting
        Return Checked.ToString
    End Function

    Private Sub SaveSetting() Handles Me.Change
        SettingService.SaveSetting(Me)
    End Sub

#End Region

End Class
