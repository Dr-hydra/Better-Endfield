' HTTPS origins shared with the overlay and the Android manager. No folder is
' mapped wholesale: even another model in the same asset directory is private.
Friend NotInheritable Class BemAuthorFiles
    Friend Const ManagerUrl As String = "https://panel.invalid/"
    Friend ReadOnly BaseUrl As String = "https://author.invalid/" & Guid.NewGuid().ToString("N") & "/"
    Private ReadOnly Root As String
    Private ReadOnly Prefix As Byte()
    Private Const Document As String = "Content-Type: text/html; charset=utf-8" & vbCrLf
    Private Const Policy As String =
        "Content-Security-Policy: sandbox allow-scripts; default-src 'none'; " &
        "script-src 'unsafe-inline' https://author.invalid; style-src 'unsafe-inline' https://author.invalid; " &
        "img-src data: blob: https://author.invalid; font-src data: https://author.invalid; " &
        "frame-ancestors https://panel.invalid; form-action 'none'; base-uri 'none'" & vbCrLf &
        "Referrer-Policy: no-referrer" & vbCrLf & "X-DNS-Prefetch-Control: off" & vbCrLf
    Private Shared ReadOnly Types As New Dictionary(Of String, String)(StringComparer.Ordinal) From {
        {".js", "text/javascript"}, {".mjs", "text/javascript"}, {".css", "text/css"},
        {".jpg", "image/jpeg"}, {".jpeg", "image/jpeg"}, {".png", "image/png"},
        {".svg", "image/svg+xml"}, {".webp", "image/webp"}, {".avif", "image/avif"}, {".gif", "image/gif"},
        {".woff2", "font/woff2"}, {".woff", "font/woff"}, {".ttf", "font/ttf"}, {".otf", "font/otf"}
    }

    Friend Sub New(directory As String, lang As String, theme As String)
        Root = Path.GetFullPath(directory)
        Using sdk = Resource("bem-sdk.js"), reader As New StreamReader(sdk, Encoding.UTF8)
            Prefix = Encoding.UTF8.GetBytes(
                $"<!doctype html><html lang=""{lang}"" data-theme=""{theme}""><meta charset=""utf-8""><script>" &
                reader.ReadToEnd() & "</script>")
        End Using
    End Sub

    Private Shared Function Resource(name As String) As Stream
        Dim source = GetType(BemAuthorFiles).Assembly.GetManifestResourceStream("BetterEndfieldNext.BemPanel." & name)
        If source Is Nothing Then Throw New InvalidDataException(name)
        Return source
    End Function

    Private Shared Function Linked(filename As String) As Boolean
        Return (File.GetAttributes(filename) And FileAttributes.ReparsePoint) <> 0
    End Function

    Friend Function Open(url As String) As (Data As Stream, Headers As String)
        If url = ManagerUrl Then Return (Resource("manager.html"), Document)
        If Not url.StartsWith(BaseUrl, StringComparison.Ordinal) Then Return Nothing

        Dim relative = url.Substring(BaseUrl.Length)
        Dim query = relative.IndexOfAny({"?"c, "#"c})
        If query >= 0 Then relative = relative.Substring(0, query)
        relative = Uri.UnescapeDataString(relative)
        Dim entry = relative = "index.html"
        Dim mime As String = Nothing
        If Not entry AndAlso Not Types.TryGetValue(Path.GetExtension(relative), mime) Then Return Nothing

        Dim folder = New DirectoryInfo(Root)
        If folder.Parent Is Nothing OrElse folder.Parent.Name <> "assets" OrElse
           Linked(folder.Parent.FullName) OrElse Linked(Root) Then Return Nothing
        Dim filename = Path.Combine(Root, "ui")
        If Linked(filename) Then Return Nothing
        For Each part In relative.Split("/"c)
            If part.Length = 0 OrElse part.EndsWith("."c) OrElse part.EndsWith(" "c) OrElse
               part.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0 Then Return Nothing
            filename = Path.Combine(filename, part)
            If Linked(filename) Then Return Nothing
        Next

        If Not entry Then
            Return (New FileStream(filename, FileMode.Open, FileAccess.Read, FileShare.Read Or FileShare.Delete),
                    "Content-Type: " & mime & vbCrLf & "Access-Control-Allow-Origin: *" & vbCrLf)
        End If
        Using input = File.OpenRead(filename)
            ' The BEM specification bounds the entire unpacked UI payload to 512 MiB.
            If input.Length = 0 OrElse input.Length > 512L * 1024 * 1024 Then Return Nothing
            Dim output As New MemoryStream(Prefix.Length + CInt(input.Length))
            output.Write(Prefix)
            input.CopyTo(output)
            output.Position = 0
            Return (output, Document & Policy)
        End Using
    End Function
End Class
