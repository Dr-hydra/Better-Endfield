Imports System.Text.Json.Serialization

' 路径属于本机，不复制图片。每个主题独立保存选图、轮换开关和本轮记录。
Friend NotInheritable Class BackgroundLibrary
    Public NotInheritable Class Picture
        Implements INotifyPropertyChanged

        Public Property FilePath As String
        Public Property Themes As New List(Of String)

        Private active As Boolean
        <JsonIgnore>
        Public Property IsCurrent As Boolean
            Get
                Return active
            End Get
            Set(value As Boolean)
                If value = active Then Return
                active = value
                RaiseEvent PropertyChanged(Me, New PropertyChangedEventArgs(NameOf(IsCurrent)))
            End Set
        End Property

        Public Event PropertyChanged As PropertyChangedEventHandler Implements INotifyPropertyChanged.PropertyChanged

        <JsonIgnore>
        Public ReadOnly Property FileName As String
            Get
                Return Path.GetFileName(FilePath)
            End Get
        End Property
    End Class

    Public NotInheritable Class Selection
        ' Nothing 表示尚未选过图，空字符串表示用户明确恢复了内置背景。
        Public Property Selected As String
        Public Property Shuffle As Boolean
        Public Property Used As String() = Array.Empty(Of String)()
    End Class

    Public Property Pictures As New List(Of Picture)
    Public Property ByTheme As New Dictionary(Of String, Selection)
    Public Property LastShown As String

    Private unreadableJson As String

    Friend Shared Function Load() As BackgroundLibrary
        Dim json = Settings.Get(Of String)("UiBackgroundLibrary")
        If Not String.IsNullOrWhiteSpace(json) Then
            Try
                Dim saved = JsonSerializer.Deserialize(Of BackgroundLibrary)(json)
                If saved?.Pictures IsNot Nothing AndAlso saved.ByTheme IsNot Nothing Then
                    Dim paths As New HashSet(Of String)(StringComparer.OrdinalIgnoreCase)
                    If saved.Pictures.RemoveAll(Function(pic) String.IsNullOrWhiteSpace(pic?.FilePath) OrElse
                        pic.Themes Is Nothing OrElse Not paths.Add(pic.FilePath)) > 0 Then saved.unreadableJson = json
                    Return saved
                End If
            Catch ex As JsonException
                Logger.Warn(ex, "无法读取背景图片列表")
            End Try
        End If

        Dim library As New BackgroundLibrary()
        If Not String.IsNullOrWhiteSpace(json) Then library.unreadableJson = json
        Dim legacy = ReadIni("Setup", "UiBackgroundImagePath")
        If Not String.IsNullOrWhiteSpace(legacy) Then
            library.Pictures.Add(New Picture With {
                .FilePath = legacy, .Themes = PageTheme.Choices.Select(Function(item) item.Key).ToList()
            })
        End If
        Return library
    End Function

    Friend Sub Save(edited As Boolean)
        If unreadableJson IsNot Nothing Then
            ' 启动和切换主题只使用临时回退。主动编辑时先保存原文。
            If Not edited Then Return
            Try
                WriteIni("Setup", "UiBackgroundLibraryRecovery_" & Guid.NewGuid().ToString("N"), unreadableJson)
                unreadableJson = Nothing
            Catch ex As Exception
                Logger.Error(ex, "无法备份背景图片列表，已保留原设置", LogBehavior.Toast)
                Return
            End Try
        End If
        Settings.Set("UiBackgroundLibrary", JsonSerializer.Serialize(Me))
    End Sub

    Friend Function ForTheme(key As String) As Selection
        Dim state As Selection = Nothing
        If Not ByTheme.TryGetValue(key, state) OrElse state Is Nothing Then
            state = New Selection()
            ByTheme(key) = state
        End If
        Return state
    End Function

    Friend Function AddFiles(paths As IEnumerable(Of String), key As String) As Picture
        Dim first As Picture = Nothing
        For Each file In paths
            Dim path = file
            Dim pic = Pictures.FirstOrDefault(Function(item) String.Equals(item.FilePath, path, StringComparison.OrdinalIgnoreCase))
            If pic Is Nothing Then
                pic = New Picture With {.FilePath = path}
                Pictures.Add(pic)
            End If
            If Not pic.Themes.Contains(key) Then pic.Themes.Add(key)
            If first Is Nothing Then first = pic
        Next
        If first IsNot Nothing Then ForTheme(key).Selected = first.FilePath
        Return first
    End Function

    Friend Sub Assign(pic As Picture, key As String, enabled As Boolean)
        Dim state = ForTheme(key)
        If enabled Then
            If Not pic.Themes.Contains(key) Then pic.Themes.Add(key)
            If state.Selected Is Nothing Then state.Selected = pic.FilePath
        Else
            pic.Themes.Remove(key)
            If state.Selected = pic.FilePath Then state.Selected = Nothing
            state.Used = If(state.Used, Array.Empty(Of String)()).Where(Function(path) path <> pic.FilePath).ToArray()
        End If
    End Sub

    Friend Sub Remove(pic As Picture)
        For Each key In pic.Themes.ToArray()
            Assign(pic, key, False)
        Next
        If LastShown = pic.FilePath Then LastShown = Nothing
        Pictures.Remove(pic)
    End Sub

    Friend Function Eligible(key As String) As IEnumerable(Of Picture)
        Return Pictures.Where(Function(pic) pic.Themes.Contains(key))
    End Function

    ' 只在启动或点「换一张」时推进轮换。坏图留在列表里，文件恢复后可以继续用。
    Friend Function Resolve(key As String, advance As Boolean, tryLoad As Func(Of String, Boolean)) As String
        If Pictures.Count = 0 Then Return Nothing
        Dim state = ForTheme(key)
        If Not advance AndAlso state.Selected IsNot Nothing AndAlso state.Selected.Length = 0 Then Return Nothing
        Dim pool = Eligible(key).Select(Function(pic) pic.FilePath).ToList()
        Dim used As New HashSet(Of String)(If(state.Used, Array.Empty(Of String)()), StringComparer.OrdinalIgnoreCase)
        If Not advance AndAlso pool.Remove(state.Selected) Then pool.Insert(0, state.Selected)
        While pool.Count > 0
            Dim path = If(advance, PageTheme.Draw(pool.ToArray(), state.Selected, used, LastShown), pool(0))
            If tryLoad(path) Then
                If advance OrElse state.Selected Is Nothing Then
                    state.Selected = path
                    state.Used = used.ToArray()
                End If
                LastShown = path
                Return path
            End If
            pool.Remove(path)
        End While
        Return Nothing
    End Function
End Class
