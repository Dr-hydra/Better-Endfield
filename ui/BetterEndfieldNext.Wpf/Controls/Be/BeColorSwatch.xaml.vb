Public Class BeColorSwatch
    Public Event ColorSelected(rgb As String)
    Private Hue, Saturation, Brightness As Double

    Public Sub New()
        InitializeComponent()
        SetColor("FFFFFF")
        AddHandler Flyout.Opened, Sub() RefreshPreview()
        AddHandler Unloaded, Sub() Flyout.IsOpen = False
    End Sub

    Public Sub SetColor(rgb As String)
        Dim hex = rgb.TrimStart("#"c)
        If hex.Length <> 6 OrElse Not hex.All(AddressOf Uri.IsHexDigit) Then hex = "FFFFFF"
        Swatch.Background = New SolidColorBrush(CType(ColorConverter.ConvertFromString("#" & hex), Color))
        Swatch.ToolTip = "#" & hex & " · " & TrSource("点击选色")
    End Sub

    Private Sub OpenPicker(sender As Object, e As RoutedEventArgs)
        BeColorPicker.ToHsv(DirectCast(Swatch.Background, SolidColorBrush).Color, Hue, Saturation, Brightness)
        Flyout.IsOpen = True
    End Sub

    Private Sub StartDrag(sender As Object, e As MouseButtonEventArgs)
        Dim surface = DirectCast(sender, Grid)
        surface.CaptureMouse()
        Pick(surface, e.GetPosition(surface))
    End Sub

    Private Sub MoveDrag(sender As Object, e As MouseEventArgs)
        Dim surface = DirectCast(sender, Grid)
        If surface.IsMouseCaptured AndAlso e.LeftButton = MouseButtonState.Pressed Then Pick(surface, e.GetPosition(surface))
    End Sub

    Private Sub EndDrag(sender As Object, e As MouseButtonEventArgs)
        DirectCast(sender, Grid).ReleaseMouseCapture()
    End Sub

    Private Sub Pick(surface As Grid, position As Point)
        Dim x = Math.Clamp(position.X / surface.ActualWidth, 0, 1)
        If surface Is Spectrum Then
            Hue = x * 360
        Else
            Saturation = x
            Brightness = 1 - Math.Clamp(position.Y / surface.ActualHeight, 0, 1)
        End If
        RefreshPreview()
    End Sub

    Private Sub RefreshPreview()
        Plane.Background = New SolidColorBrush(BeColorPicker.FromHsv(Hue, 1, 1))
        Canvas.SetLeft(Marker, Hue / 360 * Spectrum.ActualWidth - Marker.Width / 2)
        Canvas.SetLeft(Dot, Saturation * Plane.ActualWidth - Dot.Width / 2)
        Canvas.SetTop(Dot, (1 - Brightness) * Plane.ActualHeight - Dot.Height / 2)
        Dim selected = BeColorPicker.FromHsv(Hue, Saturation, Brightness)
        Sample.Background = New SolidColorBrush(selected)
        HexLabel.Text = $"#{selected.R:X2}{selected.G:X2}{selected.B:X2}"
    End Sub

    Private Sub ApplyColor(sender As Object, e As MouseButtonEventArgs)
        Flyout.IsOpen = False
        RaiseEvent ColorSelected(HexLabel.Text.Substring(1))
    End Sub
End Class
