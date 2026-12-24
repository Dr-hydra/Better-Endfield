Imports SkiaSharp

Public NotInheritable Class ThemeArt
    Private Sub New()
    End Sub

    Public Shared ReadOnly Property Terrain As Drawing = DrawTerrain()

    ' 只解码一次，资源字典缓存画刷。无需系统另外安装 WebP 扩展。
    Public Shared ReadOnly Property EndfieldImage As BitmapSource
        Get
            Dim uri As New Uri("/BetterEndfieldNext;component/Images/Backgrounds/endfield.webp", UriKind.Relative)
            Using input = Application.GetResourceStream(uri).Stream, codec = SKCodec.Create(input)
                Dim info As New SKImageInfo(codec.Info.Width, codec.Info.Height, SKColorType.Bgra8888, SKAlphaType.Premul)
                Using photo = SKBitmap.Decode(codec, info)
                    Dim image = BitmapSource.Create(photo.Width, photo.Height, 96, 96, PixelFormats.Pbgra32,
                                                    Nothing, photo.GetPixels(), photo.ByteCount, photo.RowBytes)
                    image.Freeze()
                    Return image
                End Using
            End Using
        End Get
    End Property

    Private Shared Function DrawTerrain() As Drawing
        Dim art As New DrawingGroup()
        Dim region As New Rect(0, 0, 1200, 760)
        art.ClipGeometry = New RectangleGeometry(region)
        Using dc = art.Open()
            dc.DrawRectangle(New SolidColorBrush(Color.FromRgb(244, 244, 242)), Nothing, region)
            Dim pen As New Pen(New SolidColorBrush(Color.FromArgb(48, 22, 22, 22)), 1.2)
            For Each origin In {New Point(1210, -65), New Point(-75, 825)}
                For level = 0 To 38
                    Dim contour As New StreamGeometry()
                    Using path = contour.Open()
                        For i = 0 To 360
                            Dim theta = i * Math.PI / 180
                            Dim r = (95 + level * 10) * (1 + 0.11 * Math.Sin(4 * theta + level / 22) + 0.045 * Math.Cos(9 * theta))
                            Dim pt As New Point(origin.X + 1.23 * r * Math.Cos(theta), origin.Y + r * Math.Sin(theta))
                            If i = 0 Then
                                path.BeginFigure(pt, False, False)
                            Else
                                path.LineTo(pt, True, True)
                            End If
                        Next
                    End Using
                    dc.DrawGeometry(Nothing, pen, contour)
                Next
            Next
        End Using
        art.Freeze()
        Return art
    End Function
End Class
