Imports SixLabors.ImageSharp.Processing
Imports SixLabors.ImageSharp.Formats.Webp
Imports Sharp = SixLabors.ImageSharp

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

    Friend Shared Function EncodeCover(path As String) As String
        Dim settings As New Sharp.Formats.DecoderOptions With {.MaxFrames = 1, .TargetSize = New Sharp.Size(1280, 1280)}
        Using photo = Sharp.Image.Load(settings, path), stream As New MemoryStream()
            photo.Mutate(Sub(edit) edit.AutoOrient())
            photo.Save(stream, New WebpEncoder With {.Quality = 90})
            Return Convert.ToBase64String(stream.ToArray())
        End Using
    End Function

    Friend Shared Function ReadCover(directory As String) As BitmapSource
        For Each filename In {"thumbnail.webp", "preview.png"}
            Dim path = IO.Path.Combine(directory, filename)
            If Not File.Exists(path) Then Continue For
            Try
                Dim settings As New Sharp.Formats.DecoderOptions With {.MaxFrames = 1, .TargetSize = New Sharp.Size(500, 500)}
                Using photo = Sharp.Image.Load(Of Sharp.PixelFormats.Bgra32)(settings, path)
                    Dim pixels(photo.Width * photo.Height * 4 - 1) As Byte
                    photo.CopyPixelDataTo(pixels)
                    Dim bitmap = BitmapSource.Create(photo.Width, photo.Height, 96, 96, PixelFormats.Bgra32,
                                                     Nothing, pixels, photo.Width * 4)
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
