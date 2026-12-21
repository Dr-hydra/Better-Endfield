''' <summary>
''' 状态徽标（实时 / 需重启 / 实验）。原生 <c>Border</c> + <c>TextBlock</c>，颜色按文案取固定语义色。
''' </summary>
Public Class BePill
    Inherits Border

    Private ReadOnly LabText As New TextBlock With {
        .FontSize = 11,
        .VerticalAlignment = VerticalAlignment.Center,
        .SnapsToDevicePixels = True
    }

    Public Sub New()
        CornerRadius = New CornerRadius(3)
        Padding = New Thickness(6, 1, 6, 1)
        Margin = New Thickness(6, 0, 0, 0)
        VerticalAlignment = VerticalAlignment.Center
        BorderThickness = New Thickness(1)
        Child = LabText
    End Sub

    Private _Text As String = ""
    Public Property Text As String
        Get
            Return _Text
        End Get
        Set(value As String)
            _Text = If(value, "")
            LabText.Text = _Text
            RefreshColor()
        End Set
    End Property

    Private Sub RefreshColor()
        Dim Back, Fore, Edge As MyColor
        Select Case _Text
            Case "实时"
                Back = New MyColor("#e3f6e6") : Fore = New MyColor("#1b8a2c") : Edge = New MyColor("#63c777")
            Case "需重启"
                Back = New MyColor("#ffedd9") : Fore = New MyColor("#c96800") : Edge = New MyColor("#f5a55f")
            Case "实验"
                Back = New MyColor("#ffdddf") : Fore = New MyColor("#bf0b0b") : Edge = New MyColor("#e88385")
            Case Else
                Back = New MyColor("#d9ecff") : Fore = New MyColor("#0f64b8") : Edge = New MyColor("#6fb0ea")
        End Select
        Background = Back
        BorderBrush = Edge
        LabText.Foreground = Fore
    End Sub

    ''' <summary>把一组徽标排成一行；全部为空时返回 <c>Nothing</c>。</summary>
    Public Shared Function BuildRow(pills As IEnumerable(Of String)) As FrameworkElement
        If pills Is Nothing Then Return Nothing
        Dim items = pills.Where(Function(item) Not String.IsNullOrWhiteSpace(item)).ToArray()
        If items.Length = 0 Then Return Nothing
        Dim panel As New StackPanel With {.Orientation = Orientation.Horizontal, .VerticalAlignment = VerticalAlignment.Center}
        For Each item In items
            panel.Children.Add(New BePill With {.Text = item})
        Next
        Return panel
    End Function
End Class
