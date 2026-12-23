Imports System.Text.RegularExpressions

' 词表按动作语义共享，不依赖角色清单。资源名和预设 ID 仅用于提示、搜索和保存。
Friend Module ActionNames
    ' ActionTerms.tsv 每行依次为资源词、中文名、英文名。
    Private ReadOnly Terms As Dictionary(Of String, String) = LoadTerms()

    Private Function LoadTerms() As Dictionary(Of String, String)
        Dim result As New Dictionary(Of String, String)(StringComparer.OrdinalIgnoreCase)
        Using reader As New StreamReader(GetType(ActionNames).Assembly.GetManifestResourceStream("BetterEndfieldNext.Wpf.ActionTerms.tsv"))
            While Not reader.EndOfStream
                Dim columns = reader.ReadLine().Split(ControlChars.Tab)
                If columns.Length = 3 Then result(columns(0)) = columns(If(IsEnglish, 2, 1))
            End While
        End Using
        Return result
    End Function

    Friend Function ClipName(display As String, id As String) As String
        Dim raw = If(String.IsNullOrWhiteSpace(display), id, display)
        Dim marker = raw.LastIndexOf("##", StringComparison.Ordinal)
        If marker >= 0 Then raw = raw.Substring(marker + 2)
        Return Regex.Replace(Path.GetFileName(raw), "(?i)(?:[.]fbx|@0x[0-9a-f]+)$", "")
    End Function

    Friend Function Infer(clip As String) As String
        Dim body = Regex.Replace(clip.ToLowerInvariant(), "^[as]_actor_[^_]+_", "")
        Dim parts = body.Split("_"c, StringSplitOptions.RemoveEmptyEntries)
        Dim labels As New List(Of String)
        Dim index = 0
        While index < parts.Length
            Dim token = parts(index)
            index += 1
            If token = "dialog" OrElse token = "single" OrElse token = "singles" OrElse token = "state" OrElse
               token = "virtual" OrElse token = "derived" OrElse token = "customized" Then Continue While
            If (token = "battle" OrElse token = "interact") AndAlso index = 1 AndAlso
                index < parts.Length AndAlso Not {"loop", "start", "end"}.Contains(parts(index)) AndAlso
                Not Terms.ContainsKey(token & "_" & parts(index)) Then Continue While

            ' 先识别组合词（例如 skill_ult），再逐词匹配，保留动作变体编号。
            For count = Math.Min(3, parts.Length - index + 1) To 2 Step -1
                Dim phrase = String.Join("_", parts, index - 1, count)
                If Not Terms.ContainsKey(phrase) Then Continue For
                token = phrase
                index += count - 1
                Exit For
            Next
            Dim key = token.TrimEnd("0123456789".ToCharArray())
            If key = "" AndAlso labels.Count > 0 Then
                labels(labels.Count - 1) &= " " & token
            Else
                Dim number = token.Substring(key.Length)
                Dim title As String = Nothing
                If Not Terms.TryGetValue(key, title) Then title = CultureInfo.InvariantCulture.TextInfo.ToTitleCase(key)
                labels.Add(title & If(number = "", "", " " & number))
            End If
        End While
        Return If(labels.Count = 0, Terms("action"), String.Join(" · ", labels))
    End Function

    Friend Function Matches(query As String, label As String, clip As String) As Boolean
        If String.IsNullOrWhiteSpace(query) Then Return True
        For Each word In query.Split(" "c, StringSplitOptions.RemoveEmptyEntries)
            If Not InOrder(word, label) AndAlso Not InOrder(word, clip) Then Return False
        Next
        Return True
    End Function

    Private Function InOrder(word As String, value As String) As Boolean
        Dim start = 0
        For Each ch In word
            Dim found = value.IndexOf(ch.ToString(), start, StringComparison.OrdinalIgnoreCase)
            If found < 0 Then Return False
            start = found + 1
        Next
        Return True
    End Function
End Module
