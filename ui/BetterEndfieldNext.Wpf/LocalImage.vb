Imports SkiaSharp

' 背景、缩略图和模型封面共用本地图像解码器。创建冻结的图像后立即释放文件。
Friend NotInheritable Class LocalImage
    Friend Shared Function Decode(path As String, maxEdge As Integer) As SKBitmap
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

    Friend Shared Function Read(path As String, Optional maxEdge As Integer = Integer.MaxValue) As BitmapSource
        Using photo = Decode(path, maxEdge)
            Dim bitmap = BitmapSource.Create(photo.Width, photo.Height, 96, 96, PixelFormats.Pbgra32,
                                             Nothing, photo.GetPixels(), photo.ByteCount, photo.RowBytes)
            bitmap.Freeze()
            Return bitmap
        End Using
    End Function
End Class
