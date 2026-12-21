''' <summary>
''' 带「确认 / 取消」的确认对话框，用于 Steam 清理这类不可撤销的危险操作。
''' <para>
''' <see cref="BeMessageDialog"/> 只有「关闭」一个按钮，<c>ShowDialog() &lt;&gt; True</c> 恒成立，
''' 所以原先的 Steam 清理流程实际走不通。这里补上确认按钮与 <c>DialogResult</c>。
''' </para>
''' </summary>
Public Class BeConfirmDialog
    Inherits Window

    ''' <summary>确认按钮文案。</summary>
    Public Property ConfirmText As String = "确定"

    ''' <summary>取消按钮文案。</summary>
    Public Property CancelText As String = "取消"

    ''' <summary>确认按钮是否用危险色（删除类操作用）。</summary>
    Public Property Danger As Boolean = False

    Public Sub New(title As String, paragraphs As IEnumerable(Of String))
        Title = title
        Width = 640
        MinHeight = 260
        SizeToContent = SizeToContent.Height
        WindowStartupLocation = WindowStartupLocation.CenterOwner
        ResizeMode = ResizeMode.NoResize
        WindowStyle = WindowStyle.None
        AllowsTransparency = True
        Background = Brushes.Transparent
        ShowInTaskbar = False

        Dim surface As New Border With {
            .Margin = New Thickness(14),
            .CornerRadius = New CornerRadius(6),
            .BorderThickness = New Thickness(1),
            .Padding = New Thickness(22, 18, 22, 18)
        }
        surface.SetResourceReference(Border.BackgroundProperty, "ColorBrushBg0")
        surface.SetResourceReference(Border.BorderBrushProperty, "ColorBrush1")
        AddHandler surface.MouseLeftButtonDown, Sub(sender, e)
            If e.ButtonState = MouseButtonState.Pressed Then DragMove()
        End Sub

        Dim layout As New StackPanel
        Dim heading As New TextBlock With {
            .Text = title,
            .FontSize = 18,
            .FontWeight = FontWeights.SemiBold,
            .Margin = New Thickness(0, 0, 0, 14)
        }
        heading.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrush3")
        layout.Children.Add(heading)

        '内容可能很长（ACF 全文、清理清单），放进限高滚动容器里。
        Dim body As New StackPanel With {.MaxWidth = 580}
        For Each paragraph In If(paragraphs, New List(Of String)())
            If String.IsNullOrWhiteSpace(paragraph) Then Continue For
            Dim block As New TextBlock With {
                .Text = paragraph,
                .TextWrapping = TextWrapping.Wrap,
                .FontSize = 13,
                .Margin = New Thickness(0, 0, 0, 12)
            }
            block.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushGray3")
            body.Children.Add(block)
        Next
        layout.Children.Add(New MyScrollViewer With {
            .MaxHeight = 420,
            .VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            .HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled,
            .Content = body
        })

        Dim buttons As New StackPanel With {
            .Orientation = Orientation.Horizontal,
            .HorizontalAlignment = HorizontalAlignment.Right,
            .Margin = New Thickness(0, 10, 0, 0)
        }
        Dim cancel As New MyButton With {.Text = CancelText, .Height = 34, .Width = 96, .Margin = New Thickness(0, 0, 10, 0)}
        AddHandler cancel.Click, Sub(sender, e)
            DialogResult = False
        End Sub
        Dim confirm As New MyButton With {
            .Text = ConfirmText,
            .Height = 34,
            .Width = 120,
            .ColorType = If(Danger, MyButton.ColorState.Red, MyButton.ColorState.Highlight)
        }
        AddHandler confirm.Click, Sub(sender, e)
            DialogResult = True
        End Sub
        buttons.Children.Add(cancel)
        buttons.Children.Add(confirm)
        layout.Children.Add(buttons)

        surface.Child = layout
        Content = surface
    End Sub
End Class
