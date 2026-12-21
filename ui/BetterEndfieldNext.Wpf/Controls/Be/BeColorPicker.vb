Imports System.Globalization

''' <summary>
''' 对应 WinUI3 的 <c>ColorPicker</c>（<c>LogoThemeColorPicker</c>）：
''' <c>ColorSpectrumShape="Ring"</c>、<c>IsAlphaEnabled="False"</c>、<c>IsColorChannelTextInputVisible="True"</c>、
''' <c>IsColorPreviewVisible="True"</c>、<c>IsHexInputVisible="True"</c>、<c>IsMoreButtonVisible="False"</c>。
''' <para>
''' WPF 没有内置 ColorPicker，这里用 <c>WriteableBitmap</c> 画像素实现环形色相光谱，
''' 外加饱和度/亮度平面、RGB 三个数字框、Hex 输入与预览色块。
''' </para>
''' </summary>
Public Class BeColorPicker
    Inherits StackPanel

    Private Const RingSize As Integer = 200
    Private Const RingThickness As Integer = 22
    Private Const PlaneSize As Integer = 200

    ''' <summary>环形光谱：角度 = 色相，径向 = 饱和度（内圈白 → 外圈纯色）。</summary>
    Private ReadOnly RingImage As New Image With {
        .Width = RingSize,
        .Height = RingSize,
        .Stretch = Stretch.None,
        .HorizontalAlignment = HorizontalAlignment.Left
    }
    ''' <summary>当前色相下的饱和度/亮度平面：横轴饱和度，纵轴亮度。</summary>
    Private ReadOnly PlaneImage As New Image With {
        .Width = PlaneSize,
        .Height = PlaneSize,
        .Stretch = Stretch.None,
        .HorizontalAlignment = HorizontalAlignment.Left,
        .Margin = New Thickness(0, 10, 0, 0)
    }
    Private ReadOnly RingMarker As New Border With {
        .Width = 12,
        .Height = 12,
        .CornerRadius = New CornerRadius(6),
        .BorderThickness = New Thickness(2),
        .BorderBrush = Brushes.White,
        .IsHitTestVisible = False,
        .HorizontalAlignment = HorizontalAlignment.Left,
        .VerticalAlignment = VerticalAlignment.Top
    }
    Private ReadOnly PlaneMarker As New Border With {
        .Width = 12,
        .Height = 12,
        .CornerRadius = New CornerRadius(6),
        .BorderThickness = New Thickness(2),
        .BorderBrush = Brushes.White,
        .IsHitTestVisible = False,
        .HorizontalAlignment = HorizontalAlignment.Left,
        .VerticalAlignment = VerticalAlignment.Top
    }
    Private ReadOnly Preview As New Border With {
        .Height = 34,
        .CornerRadius = New CornerRadius(4),
        .BorderThickness = New Thickness(1),
        .Margin = New Thickness(0, 0, 0, 10)
    }
    Private ReadOnly InputHex As New MyTextBox With {.Height = 30}
    Private ReadOnly InputR As New MyTextBox With {.Height = 30}
    Private ReadOnly InputG As New MyTextBox With {.Height = 30}
    Private ReadOnly InputB As New MyTextBox With {.Height = 30}

    Private Hue As Double = 45
    Private Saturation As Double = 0.82
    Private Brightness As Double = 1.0
    Private Suppress As Boolean

    ''' <summary>选定的颜色，形如 <c>#RRGGBB</c>。外部读它提交配置。</summary>
    Public Property SelectedHex As String = "#FFC928"

    ''' <summary>颜色变化时触发；参数是新的 <c>#RRGGBB</c>。</summary>
    Public Event ColorChanged(hex As String)

    Public Sub New(current As String)
        Orientation = Orientation.Vertical
        MaxWidth = 360
        HorizontalAlignment = HorizontalAlignment.Left

        Preview.SetResourceReference(Border.BorderBrushProperty, "ColorBrush1")
        Children.Add(Preview)

        '环形光谱 + 标记
        Dim ringHost As New Grid With {.Width = RingSize, .Height = RingSize, .HorizontalAlignment = HorizontalAlignment.Left}
        ringHost.Children.Add(RingImage)
        ringHost.Children.Add(RingMarker)
        Children.Add(ringHost)
        AddHandler ringHost.MouseLeftButtonDown, AddressOf RingPressed
        AddHandler ringHost.MouseMove, AddressOf RingMoved

        '饱和度/亮度平面 + 标记
        Dim planeHost As New Grid With {
            .Width = PlaneSize,
            .Height = PlaneSize,
            .HorizontalAlignment = HorizontalAlignment.Left,
            .Margin = New Thickness(0, 10, 0, 10)
        }
        planeHost.Children.Add(PlaneImage)
        planeHost.Children.Add(PlaneMarker)
        Children.Add(planeHost)
        AddHandler planeHost.MouseLeftButtonDown, AddressOf PlanePressed
        AddHandler planeHost.MouseMove, AddressOf PlaneMoved

        Children.Add(BuildChannelRow("Hex", InputHex))
        Children.Add(BuildChannelRow("R", InputR))
        Children.Add(BuildChannelRow("G", InputG))
        Children.Add(BuildChannelRow("B", InputB))

        AddHandler InputHex.LostKeyboardFocus, Sub(sender, e) CommitHex()
        AddHandler InputR.LostKeyboardFocus, Sub(sender, e) CommitChannels()
        AddHandler InputG.LostKeyboardFocus, Sub(sender, e) CommitChannels()
        AddHandler InputB.LostKeyboardFocus, Sub(sender, e) CommitChannels()

        BuildRing()
        LoadInitial(current)
    End Sub

    ''' <summary>提交失败时由外部把颜色拨回旧值。</summary>
    Public Sub LoadExternal(hex As String)
        LoadInitial(hex)
    End Sub

    Private Shared Function BuildChannelRow(title As String, box As MyTextBox) As FrameworkElement
        Dim grid As New Grid With {.Margin = New Thickness(0, 0, 0, 6)}
        grid.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(40)})
        grid.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
        Dim label As New TextBlock With {.Text = title, .VerticalAlignment = VerticalAlignment.Center}
        label.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushGray3")
        Grid.SetColumn(box, 1)
        grid.Children.Add(label)
        grid.Children.Add(box)
        Return grid
    End Function

    ''' <summary>画像素：环形色相光谱，内半径处为白色，外半径为纯色相。</summary>
    Private Sub BuildRing()
        Dim bitmap As New WriteableBitmap(RingSize, RingSize, 96, 96, PixelFormats.Bgra32, Nothing)
        Dim pixels(CInt(RingSize * RingSize * 4) - 1) As Byte
        Dim center = RingSize / 2.0
        Dim outer = center - 1
        Dim inner = outer - RingThickness
        For y = 0 To RingSize - 1
            For x = 0 To RingSize - 1
                Dim dx = x + 0.5 - center, dy = y + 0.5 - center
                Dim distance = Math.Sqrt(dx * dx + dy * dy)
                Dim index = (y * RingSize + x) * 4
                If distance > outer OrElse distance < inner Then
                    pixels(index + 3) = 0
                    Continue For
                End If
                Dim angle = Math.Atan2(dy, dx) * 180.0 / Math.PI
                If angle < 0 Then angle += 360
                Dim radial = (distance - inner) / RingThickness
                Dim color = FromHsv(angle, radial, 1.0)
                pixels(index) = color.B
                pixels(index + 1) = color.G
                pixels(index + 2) = color.R
                pixels(index + 3) = 255
            Next
        Next
        bitmap.WritePixels(New Int32Rect(0, 0, RingSize, RingSize), pixels, RingSize * 4, 0)
        bitmap.Freeze()
        RingImage.Source = bitmap
    End Sub

    ''' <summary>按当前色相重画饱和度/亮度平面。</summary>
    Private Sub BuildPlane()
        Dim bitmap As New WriteableBitmap(PlaneSize, PlaneSize, 96, 96, PixelFormats.Bgra32, Nothing)
        Dim pixels(CInt(PlaneSize * PlaneSize * 4) - 1) As Byte
        For y = 0 To PlaneSize - 1
            For x = 0 To PlaneSize - 1
                Dim color = FromHsv(Hue, x / (PlaneSize - 1.0), 1.0 - y / (PlaneSize - 1.0))
                Dim index = (y * PlaneSize + x) * 4
                pixels(index) = color.B
                pixels(index + 1) = color.G
                pixels(index + 2) = color.R
                pixels(index + 3) = 255
            Next
        Next
        bitmap.WritePixels(New Int32Rect(0, 0, PlaneSize, PlaneSize), pixels, PlaneSize * 4, 0)
        bitmap.Freeze()
        PlaneImage.Source = bitmap
    End Sub

    Private Sub RingPressed(sender As Object, e As MouseButtonEventArgs)
        RingImage.CaptureMouse()
        ApplyRingPoint(e.GetPosition(RingImage))
    End Sub

    Private Sub RingMoved(sender As Object, e As MouseEventArgs)
        If e.LeftButton = MouseButtonState.Pressed Then ApplyRingPoint(e.GetPosition(RingImage))
    End Sub

    Private Sub ApplyRingPoint(point As Point)
        Dim center = RingSize / 2.0
        Dim dx = point.X - center, dy = point.Y - center
        Dim distance = Math.Sqrt(dx * dx + dy * dy)
        If distance < 1 Then Return
        Dim angle = Math.Atan2(dy, dx) * 180.0 / Math.PI
        If angle < 0 Then angle += 360
        Hue = angle
        Saturation = Math.Clamp((distance - (center - 1 - RingThickness)) / RingThickness, 0, 1)
        BuildPlane()
        Refresh()
    End Sub

    Private Sub PlanePressed(sender As Object, e As MouseButtonEventArgs)
        PlaneImage.CaptureMouse()
        ApplyPlanePoint(e.GetPosition(PlaneImage))
    End Sub

    Private Sub PlaneMoved(sender As Object, e As MouseEventArgs)
        If e.LeftButton = MouseButtonState.Pressed Then ApplyPlanePoint(e.GetPosition(PlaneImage))
    End Sub

    Private Sub ApplyPlanePoint(point As Point)
        Saturation = Math.Clamp(point.X / (PlaneSize - 1.0), 0, 1)
        Brightness = Math.Clamp(1.0 - point.Y / (PlaneSize - 1.0), 0, 1)
        Refresh()
    End Sub

    Private Sub LoadInitial(current As String)
        Dim text = If(current, "").Trim().TrimStart("#"c)
        If text.Length = 6 AndAlso text.All(Function(ch) Uri.IsHexDigit(ch)) Then
            Dim color = CType(ColorConverter.ConvertFromString("#" & text), Color)
            ToHsv(color, Hue, Saturation, Brightness)
        End If
        BuildPlane()
        Refresh()
    End Sub

    ''' <summary>把内部 HSV 状态同步到预览、标记与四个输入框，并触发 <see cref="ColorChanged"/>。</summary>
    Private Sub Refresh()
        Dim color = FromHsv(Hue, Saturation, Brightness)
        SelectedHex = $"#{color.R:X2}{color.G:X2}{color.B:X2}"
        Preview.Background = New SolidColorBrush(color)

        '环形标记：按色相角度与饱和度半径摆放
        Dim center = RingSize / 2.0
        Dim radius = (center - 1 - RingThickness) + Saturation * RingThickness
        Dim radians = Hue * Math.PI / 180.0
        RingMarker.Margin = New Thickness(center + Math.Cos(radians) * radius - 6,
                                          center + Math.Sin(radians) * radius - 6, 0, 0)
        PlaneMarker.Margin = New Thickness(Saturation * (PlaneSize - 1) - 6,
                                           (1.0 - Brightness) * (PlaneSize - 1) - 6, 0, 0)

        Suppress = True
        Try
            InputHex.Text = SelectedHex.TrimStart("#"c)
            InputR.Text = color.R.ToString(CultureInfo.InvariantCulture)
            InputG.Text = color.G.ToString(CultureInfo.InvariantCulture)
            InputB.Text = color.B.ToString(CultureInfo.InvariantCulture)
        Finally
            Suppress = False
        End Try
        RaiseEvent ColorChanged(SelectedHex)
    End Sub

    Private Sub CommitHex()
        If Suppress Then Return
        Dim text = InputHex.Text.Trim().TrimStart("#"c)
        If text.Length <> 6 OrElse Not text.All(Function(ch) Uri.IsHexDigit(ch)) Then
            Hint("颜色必须是六位十六进制值", HintType.Red)
            Refresh()
            Return
        End If
        ApplyColor(CType(ColorConverter.ConvertFromString("#" & text), Color))
    End Sub

    Private Sub CommitChannels()
        If Suppress Then Return
        Dim r = ParseChannel(InputR.Text)
        Dim g = ParseChannel(InputG.Text)
        Dim b = ParseChannel(InputB.Text)
        If r < 0 OrElse g < 0 OrElse b < 0 Then
            Hint("RGB 通道必须是 0 到 255 的整数", HintType.Red)
            Refresh()
            Return
        End If
        ApplyColor(Color.FromRgb(CByte(r), CByte(g), CByte(b)))
    End Sub

    Private Shared Function ParseChannel(text As String) As Integer
        Dim value As Integer
        If Not Integer.TryParse(text.Trim(), NumberStyles.Integer, CultureInfo.InvariantCulture, value) Then Return -1
        If value < 0 OrElse value > 255 Then Return -1
        Return value
    End Function

    Private Sub ApplyColor(color As Color)
        ToHsv(color, Hue, Saturation, Brightness)
        BuildPlane()
        Refresh()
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
