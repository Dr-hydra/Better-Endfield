Imports System.Text.Json


Public Partial Class FormMain
    Private ReadOnly Backend As New DesktopRpc()
    Private Overview As OverviewPage
    Private Appearance As AppearancePage
    Private AppearanceMenu As DesktopSidebar
    Private Features As DesktopSidebar
    ''' <summary>「增强功能」右页。固定页面，按侧栏 moduleId 切换模块页。</summary>
    Private FeaturePage As FeaturePage
    ''' <summary>「相机增强」顶级页。体量最大，独立成页；五个分区由 <see cref="CameraMenu"/> 切换。</summary>
    Private Camera As FeatureCameraPage
    Private CameraMenu As DesktopSidebar
    ''' <summary>「设置」右页。四个分区走侧栏；个性化（配色 + 窗口背景 + 语言主题）已合并成一页。</summary>
    Private Preferences As SettingsPage
    Private SettingsMenu As DesktopSidebar
    Private About As AboutPage
    Private AboutMenu As DesktopSidebar
    Private Primary As Integer = -1
    Private ReadOnly RefreshTimer As New System.Windows.Threading.DispatcherTimer With {.Interval = TimeSpan.FromSeconds(4)}

    Private Async Sub StartBackend(sender As Object, e As RoutedEventArgs) Handles Me.Loaded
        AddHandler RefreshTimer.Tick, AddressOf RefreshGameStatus
        Await ConnectBackendAsync()
        If Backend.Closing Then Return
        RefreshTimer.Start()
        If Backend.Connected Then Await CheckStartupUpdatesAsync()
    End Sub

    Private Async Function CheckStartupUpdatesAsync() As Task
        Try
            Dim snapshot = (Await Backend.CallAsync("app.bootstrap")).Deserialize(Of BetterEndfieldNext.Core.Schema.AppBootstrapDto)(DesktopRpc.JsonOptions)
            Dim software = snapshot.AutoCheckUpdates
            Dim resources = snapshot.AutoUpdateResources
            If Not software AndAlso Not resources Then Return
            If About Is Nothing Then About = New AboutPage(Backend)
            Await About.CheckOnStartupAsync(software, resources)
        Catch ex As Exception
            If Not Backend.Closing Then Trace.TraceWarning(ex.Message)
        End Try
    End Function

    Private Async Function ConnectBackendAsync() As Task
        Try
            Await Backend.ConnectAsync()
            Await RefreshCurrentAsync()
        Catch ex As OperationCanceledException When Backend.Closing
        Catch ex As Exception
            If Not Backend.Closing Then Hint("RPC 连接失败：" & ex.Message, HintType.Red)
        End Try
    End Function

    Private Async Sub RefreshGameStatus(sender As Object, e As EventArgs)
        If Primary <> 0 OrElse Not Backend.Connected Then Return
        RefreshTimer.Stop()
        Try
            Await Overview.RefreshStatusAsync()
        Catch ex As OperationCanceledException When Backend.Closing
        Catch ex As Exception
            Logger.Error(ex, "读取游戏状态失败")
        Finally
            If Not Backend.Closing Then RefreshTimer.Start()
        End Try
    End Sub

    Private Sub CloseBackend(sender As Object, e As EventArgs) Handles Me.Closed
        RefreshTimer.Stop()
        Backend.Close()
    End Sub

    Private Async Sub SelectPrimary(sender As Object, byMouse As Boolean) Handles _
        BtnTitleSelect0.Check, BtnTitleSelect1.Check, BtnTitleSelect2.Check, BtnTitleSelect3.Check, BtnTitleSelect4.Check,
        BtnTitleSelect5.Check
        If Not byMouse Then Return
        ShowPrimary(CInt(DirectCast(sender, MyRadioButton).Tag))
        If Backend.Connected Then Await RefreshCurrentAsync() Else Await ConnectBackendAsync()
    End Sub

    Private Sub ShowPrimary(index As Integer)
        If Primary = index Then Return
        Primary = index
        Dim left As MyPageLeft = Nothing
        Dim right As MyPageRight
        Select Case index
            Case 0
                If Overview Is Nothing Then Overview = New OverviewPage(Backend, AddressOf NavigateToAsync)
                PageTheme.Apply(Overview)
                right = Overview
            Case 1
                If Appearance Is Nothing Then Appearance = New AppearancePage(Backend, AddressOf NavigateToAsync)
                If AppearanceMenu Is Nothing Then AppearanceMenu = New DesktopSidebar("appearance", AddressOf SelectAppearance)
                PageTheme.Apply(Appearance, AppearanceMenu)
                left = AppearanceMenu
                right = Appearance
            Case 2
                If Camera Is Nothing Then Camera = New FeatureCameraPage(Backend)
                If CameraMenu Is Nothing Then CameraMenu = New DesktopSidebar("camera", AddressOf SelectCamera)
                PageTheme.Apply(Camera, CameraMenu)
                left = CameraMenu
                right = Camera
                Camera.ShowSection(CameraMenu.Selected)
            Case 3
                If Features Is Nothing Then Features = New DesktopSidebar("features", AddressOf SelectFeature)
                Features.ApplyTheme(PageTheme.ActiveResources)
                If FeaturePage Is Nothing Then FeaturePage = New FeaturePage(Backend)
                left = Features
                right = FeaturePage
                '先挂载布局，RPC 未连接时也能看到页面骨架
                FeaturePage.Show(Features.Selected)
            Case 4
                If Preferences Is Nothing Then
                    Preferences = New SettingsPage(Backend)
                    AddHandler Preferences.PageThemeChanged, Sub()
                        SettingsMenu.ApplyTheme(PageTheme.ActiveResources)
                        ThemeRefresh()
                        RectLeftShadow.Visibility = If(PageTheme.UsesTechnicalControls, Visibility.Collapsed, Visibility.Visible)
                        ApplyTitleTheme()
                        LoadBackgroundImage()
                        BemPreviewWindow.RefreshOpenThemes()
                    End Sub
                End If
                If SettingsMenu Is Nothing Then SettingsMenu = New DesktopSidebar("settings", AddressOf SelectSetting)
                SettingsMenu.ApplyTheme(PageTheme.ActiveResources)
                left = SettingsMenu
                right = Preferences
                Preferences.ShowSection(SettingsMenu.Selected)
            Case Else
                If About Is Nothing Then About = New AboutPage(Backend)
                If AboutMenu Is Nothing Then AboutMenu = New DesktopSidebar("about", AddressOf About.ShowSection)
                PageTheme.Apply(About, AboutMenu)
                left = AboutMenu
                right = About
        End Select

        RectLeftShadow.Visibility = If(left Is Nothing OrElse PageTheme.UsesTechnicalControls, Visibility.Collapsed, Visibility.Visible)
        PageLeft = left
        PanMainLeft.Child = left
        AttachRightPage(right)
        Dim buttons = {BtnTitleSelect0, BtnTitleSelect1, BtnTitleSelect2, BtnTitleSelect3, BtnTitleSelect4, BtnTitleSelect5}
        buttons(index).SetChecked(True, False, False)
    End Sub

    Private Sub AttachRightPage(right As MyPageRight)
        If ReferenceEquals(PanMainRight.Child, right) Then Return
        right.PageState = MyPageRight.PageStates.ContentStay
        PageRight = right
        PanMainRight.Child = right
        BtnExtraBack.ShowRefresh()
    End Sub

    Private Async Sub SelectSetting(section As String)
        If Primary <> 4 Then Return
        SettingsMenu.ApplyTheme(PageTheme.ActiveResources)
        Preferences.ShowSection(section)
        If section = "loader" AndAlso Backend.Connected Then Await Preferences.RefreshLoaderAsync()
    End Sub

    ''' <summary>相机侧栏点选：只切分区，不重新拉数据（数据在进入标签页时已加载）。</summary>
    Private Sub SelectCamera(section As String)
        If Primary <> 2 Then Return
        Camera.ShowSection(section)
    End Sub

    Private Async Sub SelectAppearance(section As String)
        Appearance.ShowSection(section)
        If Backend.Connected Then Await Backend.RunAsync(AddressOf Appearance.LoadAsync)
    End Sub

    ' The in-game overlay can change model settings while this page is in the background.
    Private Async Sub RefreshModelSettings(sender As Object, e As EventArgs) Handles Me.Activated
        If Primary = 1 AndAlso AppearanceMenu?.Selected = "model-settings" AndAlso Backend.Connected Then
            Await Backend.RunAsync(AddressOf Appearance.LoadAsync)
        End If
    End Sub

    Private Async Function RefreshCurrentAsync() As Task
        Await Backend.RunAsync(Async Function()
            Select Case Primary
                Case 0
                    Dim snapshot = (Await Backend.CallAsync("app.bootstrap")).Deserialize(Of BetterEndfieldNext.Core.Schema.AppBootstrapDto)(DesktopRpc.JsonOptions)
                    Await Overview.LoadAsync(snapshot)
                Case 1
                    Await Appearance.LoadAsync()
                Case 2
                    Await Camera.LoadAsync()
                Case 3
                    Await FeaturePage.LoadActiveAsync()
                Case 4
                    Await Preferences.LoadAsync()
                Case 5
                    Await About.LoadAsync()
            End Select
        End Function)
    End Function

    ''' <summary>侧栏点选：先把右页切到对应模块（不依赖连接），连上了再加载数据。</summary>
    Private Async Sub SelectFeature(moduleId As String)
        FeaturePage.Show(moduleId)
        If Not Backend.Connected Then Return
        Await Backend.RunAsync(AddressOf FeaturePage.LoadActiveAsync)
    End Sub

    Private Async Function NavigateToAsync(id As String) As Task
        Dim packageId As String = Nothing
        Dim anchor As String = Nothing
        If id.StartsWith("package/", StringComparison.Ordinal) Then
            packageId = id.Substring("package/".Length)
            id = "packages"
        ElseIf id.Contains("#"c) Then
            Dim parts = id.Split("#"c, 2)
            id = parts(0)
            anchor = parts(1)
        End If
        Select Case id
            Case "appearance", "custom-model" : id = "packages"
            Case "settings", "deployment", "install" : id = "paths"
            Case "about" : id = "project"
            Case "about-support" : id = "support"
            Case "camera"
                ShowPrimary(2)
                If Backend.Connected Then Await RefreshCurrentAsync()
                Return
        End Select
        Dim section = DesktopSidebar.Routes.FirstOrDefault(Function(r) r.Key = id).Section
        Select Case section
            Case "appearance"
                ShowPrimary(1)
                AppearanceMenu.SelectItem(id, notify:=False)
                Appearance.ShowSection(id)
            Case "camera"
                ShowPrimary(2)
                CameraMenu.SelectItem(id)
            Case "features"
                ShowPrimary(3)
                Features.SelectItem(id, notify:=False)
                FeaturePage.Show(id)
            Case "settings"
                ShowPrimary(4)
                SettingsMenu.SelectItem(id, notify:=False)
                Preferences.ShowSection(id)
            Case "about"
                ShowPrimary(5)
                AboutMenu.SelectItem(id)
            Case Else
                Return
        End Select
        Dim destination = PageRight
        If Backend.Connected Then Await RefreshCurrentAsync()
        If packageId IsNot Nothing AndAlso Primary = 1 Then Appearance.OpenPackage(packageId)
        If anchor Is Nothing Then Return
        ' MyCard 在 Loaded 时才绑定折叠内容。等目标页完成布局再展开并定位。
        Await Dispatcher.InvokeAsync(Sub()
            If PageRight IsNot destination Then Return
            Dim scope As FrameworkElement = If(section = "features", FeaturePage.ActiveContent(id), destination)
            If scope IsNot Nothing Then OverviewSearch.Reveal(scope, anchor)
        End Sub, System.Windows.Threading.DispatcherPriority.Loaded)
    End Function

    Private Shared Function GetAppearanceFiles(e As DragEventArgs) As String()
        If Not e.Data.GetDataPresent(DataFormats.FileDrop) Then Return Array.Empty(Of String)()
        Return If(TryCast(e.Data.GetData(DataFormats.FileDrop), String()), Array.Empty(Of String)()).
            Where(Function(file) DesktopRpc.IsAppearanceFile(file)).ToArray()
    End Function

    Private Sub CheckAppearanceDrag(sender As Object, e As DragEventArgs) Handles Me.PreviewDragEnter, Me.PreviewDragOver
        e.Effects = If(GetAppearanceFiles(e).Length > 0 AndAlso Backend.Connected, DragDropEffects.Copy, DragDropEffects.None)
        e.Handled = True
    End Sub

    Private Async Sub ReceiveAppearanceDrop(sender As Object, e As DragEventArgs) Handles Me.PreviewDrop
        Dim files = GetAppearanceFiles(e)
        e.Handled = True
        If files.Length = 0 OrElse Not Backend.Connected Then Return
        ShowPrimary(1)
        AppearanceMenu.SelectItem("packages")
        Await Appearance.ImportAsync(files)
    End Sub
End Class
