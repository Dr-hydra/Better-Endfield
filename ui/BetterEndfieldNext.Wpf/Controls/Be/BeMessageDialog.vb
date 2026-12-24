''' <summary>
''' 纯文本说明对话框（免责声明等）。用代码构建，沿用主题画刷，不依赖 XAML 资源。
''' </summary>
Public Class BeMessageDialog
    Inherits Window

    Public Sub New(title As String, paragraphs As IEnumerable(Of String))
        PageTheme.Apply(Me)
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
        surface.SetResourceReference(Border.BackgroundProperty, "UiPopupBackground")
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

        Dim body As New StackPanel With {.MaxWidth = 580}
        For Each paragraph In If(paragraphs, New List(Of String)())
            If String.IsNullOrWhiteSpace(paragraph) Then Continue For
            Dim block As New TextBlock With {
                .Text = paragraph,
                .TextWrapping = TextWrapping.Wrap,
                .FontSize = 13,
                .Margin = New Thickness(0, 0, 0, 12)
            }
            block.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrush1")
            body.Children.Add(block)
        Next
        layout.Children.Add(body)

        Dim closeButton As New Button With {
            .Content = Tr("Title.Close"),
            .Height = 34,
            .Width = 96,
            .HorizontalAlignment = HorizontalAlignment.Right,
            .Margin = New Thickness(0, 6, 0, 0)
        }
        closeButton.SetResourceReference(StyleProperty, "UiPrimaryButton")
        AddHandler closeButton.Click, Sub(sender, e) Close()
        layout.Children.Add(closeButton)

        surface.Child = layout
        Content = surface
    End Sub
End Class
