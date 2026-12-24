Imports System.Text.Json


Public Partial Class FormMain
    Private ReadOnly Backend As New DesktopRpc()
    Private Overview As OverviewPage
    Private Launch As LaunchSidebar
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
            Hint("RPC 连接失败：" & ex.Message, HintType.Red)
        End Try
    End Function

    Private Async Sub RefreshGameStatus(sender As Object, e As EventArgs)
        If Primary <> 0 OrElse Not Backend.Connected Then Return
        RefreshTimer.Stop()
        Try
            Await Launch.RefreshStatusAsync()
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
                If Launch Is Nothing Then
                    Launch = New LaunchSidebar(Backend, AddressOf NavigateToAsync)
                    AddHandler Launch.LoaderModeChanged, AddressOf Overview.ShowLoaderMode
                End If
                left = Launch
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
                        ApplyTitleTheme()
                        LoadBackgroundImage()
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

    Private Async Function RefreshCurrentAsync() As Task
        Await Backend.RunAsync(Async Function()
            Select Case Primary
                Case 0
                    Dim snapshot = (Await Backend.CallAsync("app.bootstrap")).Deserialize(Of BetterEndfieldNext.Core.Schema.AppBootstrapDto)(DesktopRpc.JsonOptions)
                    Await Task.WhenAll(Overview.LoadAsync(snapshot), Launch.LoadAsync(snapshot))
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
        Select Case id
            Case "appearance", "custom-model"
                ShowPrimary(1)
            Case "camera"
                '相机增强已拆成顶级标签页，不再走「增强功能」侧栏。
                ShowPrimary(2)
            Case "settings", "deployment", "install"
                ShowPrimary(4)
                SettingsMenu.SelectItem("paths")
            Case "about"
                ShowPrimary(5)
            Case "about-support"
                ShowPrimary(5)
                AboutMenu.SelectItem("support")
            Case Else
                ShowPrimary(3)
                If Features.Selected <> id Then
                    Features.SelectItem(id)
                    Return
                End If
        End Select
        If Backend.Connected Then Await RefreshCurrentAsync()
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
