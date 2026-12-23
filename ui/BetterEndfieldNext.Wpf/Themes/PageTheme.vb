' 只给已适配的页面、侧栏和独立窗口加载资源。每次进入时同步缓存页面。
Friend Module PageTheme
    Private ReadOnly BaResources As New Lazy(Of ResourceDictionary)(
        Function() New ResourceDictionary With {
            .Source = New Uri("/BetterEndfieldNext.Wpf;component/Themes/BA.xaml", UriKind.Relative)})

    Friend ReadOnly Property UseBA As Boolean
        Get
            Return Settings.Get(Of String)("UiPageTheme") = "BA"
        End Get
    End Property

    Friend Sub Apply(page As FrameworkElement, Optional sidebar As DesktopSidebar = Nothing)
        Dim dictionaries = page.Resources.MergedDictionaries
        If UseBA Then
            Dim theme = BaResources.Value
            If Not dictionaries.Contains(theme) Then dictionaries.Add(theme)
            sidebar?.ApplyTheme(theme)
        Else
            If BaResources.IsValueCreated Then dictionaries.Remove(BaResources.Value)
            sidebar?.ApplyTheme(Nothing)
        End If
    End Sub
End Module
