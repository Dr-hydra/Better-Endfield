Imports SkiaSharp

Partial Public Class BemModelCard
    Inherits Grid

    Friend ReadOnly Package As JsonElement
    Friend ReadOnly Id As String
    Friend ReadOnly SearchTerms As String

    Friend Sub New(item As JsonElement, targetName As String)
        InitializeComponent()
        Package = item
        Id = DesktopRpc.ValueText(item, "id")
        ModelName.Text = DesktopRpc.ValueText(item, "name")
        Target.Text = targetName
        SearchTerms = String.Join(" ", ModelName.Text, targetName, DesktopRpc.ValueText(item, "author"),
                                  DesktopRpc.ValueText(item, "character"), Id)
        OpenDetails.ToolTip = ModelName.Text & " · " & targetName
        Automation.AutomationProperties.SetName(OpenDetails, ModelName.Text)
        EnableModel.Text = ""
        EnableModel.SetChecked(DesktopRpc.Field(item, "enabled").ValueKind = JsonValueKind.True, False)
        Dim favorite = DesktopRpc.Field(item, "favorite").ValueKind = JsonValueKind.True
        Star.Background = If(favorite, Brushes.Gold, Brushes.Transparent)
        Star.Foreground = If(favorite, Brushes.DarkGoldenrod, Brushes.SlateGray)
        Star.ToolTip = TrSource(If(favorite, "取消收藏", "收藏"))
        Automation.AutomationProperties.SetName(Star, CStr(Star.ToolTip))
        Fallback.Text = If(targetName.Length > 0, StringInfo.GetNextTextElement(targetName), "BEM")
        If EnableModel.Checked Then Target.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrush2")
    End Sub

    Private Shared Function LoadCover(path As String, maxEdge As Integer) As SKBitmap
        ' SKImage honors the encoded orientation before reporting the frame size.
        Using input = File.OpenRead(path), photo = SKImage.FromEncodedData(input)
            If photo Is Nothing Then Throw New InvalidDataException()
            Dim scale = Math.Min(1.0, maxEdge / Math.Max(photo.Width, photo.Height))
            Dim width = Math.Max(1, CInt(photo.Width * scale))
            Dim height = Math.Max(1, CInt(photo.Height * scale))
            Dim bitmap As New SKBitmap(width, height, SKColorType.Bgra8888, SKAlphaType.Premul)
            Try
                Using pixels = bitmap.PeekPixels()
                    If Not photo.ScalePixels(pixels, New SKSamplingOptions(SKFilterMode.Linear)) Then
                        Throw New InvalidDataException()
                    End If
                End Using
                Return bitmap
            Catch
                bitmap.Dispose()
                Throw
            End Try
        End Using
    End Function

    Friend Shared Function EncodeCover(path As String) As String
        Using photo = LoadCover(path, 1280), data = photo.Encode(SKEncodedImageFormat.Webp, 90)
            If data Is Nothing Then Throw New InvalidDataException()
            Return Convert.ToBase64String(data.ToArray())
        End Using
    End Function

    Friend Shared Function ReadCover(directory As String) As BitmapSource
        For Each filename In {"thumbnail.webp", "preview.png"}
            Dim path = IO.Path.Combine(directory, filename)
            If Not File.Exists(path) Then Continue For
            Try
                Using photo = LoadCover(path, 500)
                    Dim bitmap = BitmapSource.Create(photo.Width, photo.Height, 96, 96, PixelFormats.Pbgra32,
                                                     Nothing, photo.GetPixels(), photo.ByteCount, photo.RowBytes)
                    bitmap.Freeze()
                    Return bitmap
                End Using
            Catch ex As Exception
                Logger.Warn(ex, "BEM cover: " & path)
            End Try
        Next
        Return Nothing
    End Function
End Class
