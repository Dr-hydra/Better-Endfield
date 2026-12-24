Friend NotInheritable Class PageTheme
    ' 个性化页面与启动轮换共享主题标识，显示名称可本地化。
    Friend Shared ReadOnly Choices As (Key As String, Title As String)() = {
        ("Default", "原版"), ("BA", "Blue Archive"), ("Endfield", "终末地"), ("Rhine", "莱茵生命")
    }
    Private Shared ReadOnly Themes As New Dictionary(Of String, ResourceDictionary)(StringComparer.Ordinal)

    Friend Shared Function RotationThemes() As String()
        Dim selected = Settings.Get(Of String)("UiRotationThemes").Split(","c)
        Return Choices.Select(Function(item) item.Key).Where(Function(key) selected.Contains(key)).ToArray()
    End Function

    Friend Shared Sub SelectForStartup()
        If Not Settings.Get(Of Boolean)("UiRotateTheme") Then Return
        Dim pool = RotationThemes()
        If pool.Length = 0 Then Return

        ' 记住本轮已经显示过的主题。手动选择也计入，修改名单后仅保留仍参与的项。
        Dim previous = Settings.Get(Of String)("UiPageTheme")
        Dim used As New HashSet(Of String)(Settings.Get(Of String)("UiRotationUsed").Split(","c), StringComparer.Ordinal)
        Dim nextTheme = Draw(pool, previous, used)
        Settings.Set("UiPageTheme", nextTheme)
        Settings.Set("UiRotationUsed", String.Join(",", pool.Where(AddressOf used.Contains)))
    End Sub

    ' 主题和背景图共用无重复抽取逻辑。换轮时只在首抽排除上一项。
    Friend Shared Function Draw(pool As String(), previous As String, used As HashSet(Of String),
                                Optional avoid As String = Nothing) As String
        If pool.Length = 0 Then Return Nothing
        used.IntersectWith(pool)
        If pool.Contains(previous, used.Comparer) Then used.Add(previous)
        Dim available = pool.Where(Function(key) Not used.Contains(key)).ToArray()
        If available.Length = 0 Then
            used.Clear()
            available = pool.Where(Function(key) pool.Length = 1 OrElse Not used.Comparer.Equals(key, previous)).ToArray()
        End If
        If available.Length > 1 AndAlso avoid IsNot Nothing Then
            available = available.Where(Function(key) Not used.Comparer.Equals(key, avoid)).ToArray()
        End If
        Dim result = available(System.Random.Shared.Next(available.Length))
        used.Add(result)
        Return result
    End Function

    Friend Shared ReadOnly Property Current As String
        Get
            Dim key = Settings.Get(Of String)("UiPageTheme")
            Return If(Choices.Any(Function(item) item.Key = key), key, "Default")
        End Get
    End Property

    Friend Shared ReadOnly Property UsesTechnicalControls As Boolean
        Get
            Return Current = "Endfield" OrElse Current = "Rhine"
        End Get
    End Property

    Friend Shared ReadOnly Property ActiveResources As ResourceDictionary
        Get
            Dim key = Current
            If key = "Default" Then Return Nothing
            If Not Themes.ContainsKey(key) Then
                Themes(key) = New ResourceDictionary With {
                    .Source = New Uri($"/BetterEndfieldNext;component/Themes/{key}.xaml", UriKind.Relative)}
            End If
            Return Themes(key)
        End Get
    End Property

    Friend Shared Sub Apply(page As FrameworkElement, Optional sidebar As DesktopSidebar = Nothing)
        Dim theme = ActiveResources
        Dim dictionaries = page.Resources.MergedDictionaries
        ' 缓存页重新挂载时只撤下先前的主题，保留页面自己的资源。
        For Each old In Themes.Values
            If old IsNot theme Then dictionaries.Remove(old)
        Next
        If theme IsNot Nothing AndAlso Not dictionaries.Contains(theme) Then dictionaries.Add(theme)
        TranslatePageLabels(page)
        sidebar?.ApplyTheme(theme)
    End Sub
End Class
