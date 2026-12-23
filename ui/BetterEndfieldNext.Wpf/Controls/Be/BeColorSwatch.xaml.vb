Public Class BeColorSwatch
    Public Event ColorSelected(rgb As String)
    Private Updating As Boolean
    Private Hue, Saturation, Brightness As Double

    Public Sub New()
        InitializeComponent()
        SetColor("FFFFFF")
        For Each box In {HexBox, RedBox, GreenBox, BlueBox}
            AddHandler box.TextChanged, AddressOf EditColor
            AddHandler box.PreviewKeyDown, AddressOf ColorKeyDown
        Next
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
        ToHsv(DirectCast(Swatch.Background, SolidColorBrush).Color, Hue, Saturation, Brightness)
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

    Private Sub RefreshPreview(Optional source As MyTextBox = Nothing)
        Plane.Background = New SolidColorBrush(FromHsv(Hue, 1, 1))
        Canvas.SetLeft(Marker, Hue / 360 * Spectrum.ActualWidth - Marker.Width / 2)
        Canvas.SetLeft(Dot, Saturation * Plane.ActualWidth - Dot.Width / 2)
        Canvas.SetTop(Dot, (1 - Brightness) * Plane.ActualHeight - Dot.Height / 2)
        Dim selected = FromHsv(Hue, Saturation, Brightness)
        Sample.Background = New SolidColorBrush(selected)
        Updating = True
        Try
            If source IsNot HexBox Then HexBox.Text = $"#{selected.R:X2}{selected.G:X2}{selected.B:X2}"
            If source IsNot RedBox Then RedBox.Text = selected.R.ToString()
            If source IsNot GreenBox Then GreenBox.Text = selected.G.ToString()
            If source IsNot BlueBox Then BlueBox.Text = selected.B.ToString()
            ApplyButton.IsEnabled = True
        Finally
            Updating = False
        End Try
    End Sub

    Private Sub EditColor(sender As Object, e As TextChangedEventArgs)
        If Updating Then Return
        Dim source = DirectCast(sender, MyTextBox)
        Dim value As Color
        If source Is HexBox Then
            Dim hex = HexBox.Text.Trim()
            If hex.StartsWith("#"c) Then hex = hex.Substring(1)
            If hex.Length <> 6 OrElse Not hex.All(AddressOf Uri.IsHexDigit) Then
                ApplyButton.IsEnabled = False
                Return
            End If
            value = DirectCast(ColorConverter.ConvertFromString("#" & hex), Color)
        Else
            Dim r, g, b As Byte
            If Not Byte.TryParse(RedBox.Text, r) OrElse Not Byte.TryParse(GreenBox.Text, g) OrElse Not Byte.TryParse(BlueBox.Text, b) Then
                ApplyButton.IsEnabled = False
                Return
            End If
            value = Color.FromRgb(r, g, b)
        End If
        ToHsv(value, Hue, Saturation, Brightness)
        RefreshPreview(source)
    End Sub

    Private Sub ColorKeyDown(sender As Object, e As KeyEventArgs)
        If e.Key = Key.Enter Then
            e.Handled = True
            If ApplyButton.IsEnabled Then ApplyColor(sender, e)
        ElseIf e.Key = Key.Escape Then
            e.Handled = True
            Flyout.IsOpen = False
        End If
    End Sub

    Private Sub ApplyColor(sender As Object, e As RoutedEventArgs)
        Dim selected = DirectCast(Sample.Background, SolidColorBrush).Color
        Flyout.IsOpen = False
        RaiseEvent ColorSelected($"{selected.R:X2}{selected.G:X2}{selected.B:X2}")
    End Sub

    Private Shared Sub ToHsv(color As Color, ByRef hue As Double, ByRef saturation As Double, ByRef brightness As Double)
        Dim r = color.R / 255.0, g = color.G / 255.0, b = color.B / 255.0
        Dim max = Math.Max(r, Math.Max(g, b)), min = Math.Min(r, Math.Min(g, b))
        Dim delta = max - min
        brightness = max
        saturation = If(max = 0, 0, delta / max)
        If delta = 0 Then
            hue = 0
            Return
        End If
        If max = r Then
            hue = 60 * (((g - b) / delta) Mod 6)
        ElseIf max = g Then
            hue = 60 * ((b - r) / delta + 2)
        Else
            hue = 60 * ((r - g) / delta + 4)
        End If
        If hue < 0 Then hue += 360
    End Sub

    Private Shared Function FromHsv(hue As Double, saturation As Double, brightness As Double) As Color
        Dim c = brightness * saturation
        Dim x = c * (1 - Math.Abs((hue / 60.0) Mod 2 - 1))
        Dim m = brightness - c
        Dim r, g, b As Double
        Select Case CInt(Math.Floor(hue / 60.0)) Mod 6
            Case 0 : r = c : g = x : b = 0
            Case 1 : r = x : g = c : b = 0
            Case 2 : r = 0 : g = c : b = x
            Case 3 : r = 0 : g = x : b = c
            Case 4 : r = x : g = 0 : b = c
            Case Else : r = c : g = 0 : b = x
        End Select
        Return Color.FromRgb(CByte(Math.Round((r + m) * 255)), CByte(Math.Round((g + m) * 255)), CByte(Math.Round((b + m) * 255)))
    End Function
End Class
