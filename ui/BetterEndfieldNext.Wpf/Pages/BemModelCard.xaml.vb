Imports SkiaSharp

Partial Public Class BemModelCard
    Inherits Grid

    Friend ReadOnly Package As JsonElement
    Friend ReadOnly Id As String
    Friend ReadOnly SearchTerms As String
    Friend ReadOnly HasAuthorPage As Boolean

    Friend Sub New(item As JsonElement, targetName As String)
        InitializeComponent()
        Package = item
        Id = DesktopRpc.ValueText(item, "id")
        ModelName.Text = DesktopRpc.ValueText(item, "name")
        Target.Text = targetName
        SearchTerms = String.Join(" ", ModelName.Text, targetName, DesktopRpc.ValueText(item, "author"),
                                  DesktopRpc.ValueText(item, "character"), Id)
        HasAuthorPage = DesktopRpc.ValueText(item, "authorStamp").Length > 0
        If HasAuthorPage Then
            AuthorCaption.Text = TrSource("作者页面")
            AuthorBadge.Visibility = Visibility.Visible
        End If
        OpenDetails.ToolTip = ModelName.Text & " · " & targetName
        Dim tags As New List(Of String)
        If DesktopRpc.Field(item, "hasGlobalScope").ValueKind = JsonValueKind.True Then tags.Add(TrSource("全局修改"))
        If DesktopRpc.Field(item, "isAttachment").ValueKind = JsonValueKind.True Then
            tags.Add(TrSource(If(DesktopRpc.Field(item, "stackPaused").ValueKind = JsonValueKind.True,
                "叠加已暂停", "附加包")))
        End If
        If tags.Count > 0 Then
            ScopeCaption.Text = String.Join(" · ", tags)
            ScopeBadge.Visibility = Visibility.Visible
            OpenDetails.ToolTip = CStr(OpenDetails.ToolTip) & " · " & ScopeCaption.Text
        End If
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
        Using photo = LocalImage.Decode(path, 1280), data = photo.Encode(SKEncodedImageFormat.Webp, 90)
            If data Is Nothing Then Throw New InvalidDataException()
            Return Convert.ToBase64String(data.ToArray())
        End Using
    End Function

    Friend Shared Function ReadCover(directory As String) As BitmapSource
        For Each filename In {"thumbnail.webp", "preview.png"}
            Dim path = IO.Path.Combine(directory, filename)
            If Not File.Exists(path) Then Continue For
            Try
                Return LocalImage.Read(path, 500)
            Catch ex As Exception
                Logger.Warn(ex, "BEM cover: " & path)
            End Try
        Next
        Return Nothing
    End Function
End Class
