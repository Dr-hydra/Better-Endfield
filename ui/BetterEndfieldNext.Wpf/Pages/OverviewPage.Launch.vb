Partial Public Class OverviewPage
    Private HasGamePath, GameRunning, Launching, SavingMode, LoadingMode As Boolean
    Private LastMode As String
    Private LoaderWarning As String
    Private Declare Function IsIconic Lib "user32" (handle As IntPtr) As Boolean
    Private Declare Function ShowWindowAsync Lib "user32" (handle As IntPtr, command As Integer) As Boolean

    Private Async Function LoadLaunchAsync(snapshot As BetterEndfieldNext.Core.Schema.AppBootstrapDto) As Task
        HasGamePath = snapshot.GamePathValid
        GameTitle.ToolTip = snapshot.GameExecutablePath
        LoadingMode = True
        SteamLaunch.Visibility = Visibility.Collapsed
        UpdateActions()
        Try
            Await SyncLoaderAsync()
            Await RefreshStatusAsync()
        Finally
            LoadingMode = False
            UpdateActions()
        End Try
        Try
            Dim receipt = DesktopRpc.Field(Await Backend.CallAsync("steam.getStatus"), "receipt")
            SteamLaunch.Visibility = If(FeatureSteamPage.CanLaunch(receipt), Visibility.Visible, Visibility.Collapsed)
        Catch ex As Exception
            If Not Backend.Closing Then Logger.Warn(ex, "Steam integration status")
        End Try
    End Function

    Private Async Function SyncLoaderAsync() As Task
        Dim status = Await Backend.CallAsync("loader.sync")
        Dim locked = DesktopRpc.Field(DesktopRpc.Field(status, "xinput"), "locksLoaderMode").ValueKind = JsonValueKind.True
        LastMode = DesktopRpc.ValueText(status, "loaderMode").ToLowerInvariant()
        LoaderWarning = SettingsPage.XInputLaunchWarning(status)
        LoaderMode.SelectedValue = LastMode
        For Each item As MyComboBoxItem In LoaderMode.Items
            item.IsEnabled = Not locked OrElse CStr(item.Tag) = "xinput"
        Next
        LoaderMode.ToolTip = If(locked, TrSource("请先卸载 XInput 自启动，再切换加载方式。"), Nothing)
    End Function

    Private Async Sub OpenLoaderSettings(sender As Object, e As RoutedEventArgs) Handles GoToLoader.Click
        Await Navigate("loader")
    End Sub

    Friend Async Function RefreshStatusAsync() As Task
        Dim status = Await Backend.CallAsync("game.getStatus")
        GameRunning = DesktopRpc.Field(status, "running").ValueKind = JsonValueKind.True
        UpdateActions()
    End Function

    Private Sub UpdateActions()
        Dim ready = Not (LoadingMode OrElse Launching OrElse SavingMode)
        Dim blocked = HasGamePath AndAlso Not GameRunning AndAlso LoaderWarning IsNot Nothing
        LoaderMode.IsEnabled = ready
        SteamLaunch.IsEnabled = ready AndAlso HasGamePath AndAlso Not GameRunning AndAlso Not blocked
        LaunchGame.IsEnabled = ready AndAlso Not blocked
        LoaderTitle.Visibility = If(blocked, Visibility.Collapsed, Visibility.Visible)
        LoaderSettings.Visibility = If(blocked, Visibility.Visible, Visibility.Collapsed)
        If blocked Then
            StatusDot.Stroke = Nothing
            StatusDot.SetResourceReference(Shapes.Shape.FillProperty, "ColorBrushRedDark")
        ElseIf PageTheme.UsesTechnicalControls Then
            StatusDot.SetResourceReference(Shapes.Shape.FillProperty, If(HasGamePath, "ColorBrush1", "UiSignal"))
            StatusDot.SetResourceReference(Shapes.Shape.StrokeProperty, "ColorBrush1")
        Else
            StatusDot.Stroke = Nothing
            StatusDot.Fill = If(GameRunning, Brushes.DodgerBlue, If(HasGamePath, Brushes.MediumSeaGreen, Brushes.DarkOrange))
        End If
        StatusText.FontWeight = If(blocked, FontWeights.Bold, FontWeights.Normal)
        StatusText.Text = If(blocked, LoaderWarning,
            TrSource(If(Launching, "正在启动…", If(GameRunning, "游戏运行中", If(HasGamePath, "可以启动", "未找到游戏程序")))))
        LaunchLabel.Text = TrSource(If(GameRunning, "返回游戏", If(HasGamePath, "启动游戏", "设置游戏路径")))
    End Sub

    Private Async Sub ChangeLoader(sender As Object, e As SelectionChangedEventArgs) Handles LoaderMode.SelectionChanged
        Dim selection = TryCast(LoaderMode.SelectedValue, String)
        If LoadingMode OrElse SavingMode OrElse selection Is Nothing OrElse LastMode Is Nothing OrElse Backend.Closing Then Return
        SavingMode = True
        UpdateActions()
        Try
            Await Backend.PatchAsync("app.LoaderMode", selection)
            LastMode = selection
            Await SyncLoaderAsync()
        Catch ex As Exception
            LoaderMode.SelectedValue = LastMode
            If Not Backend.Closing Then Hint(TrSource(ex.Message), HintType.Red)
        Finally
            SavingMode = False
            UpdateActions()
        End Try
    End Sub

    Private Async Sub StartGame(sender As Object, e As RoutedEventArgs) Handles LaunchGame.Click, SteamLaunch.Click
        If Launching OrElse SavingMode OrElse LoadingMode Then Return
        If GameRunning Then
            FocusGame()
            Return
        End If
        If Not HasGamePath Then
            Await Navigate("paths")
            Return
        End If
        If LoaderWarning IsNot Nothing Then Return
        Dim viaSteam = sender Is SteamLaunch
        Launching = True
        UpdateActions()
        Try
            Await Backend.CallAsync(If(viaSteam, "steam.launch", "game.launch"))
            If viaSteam Then Hint(TrSource("Steam 启动请求已发送。"), HintType.Green)
        Catch ex As Exception
            If Backend.Closing Then Return
            If viaSteam Then
                FeatureSteamPage.ShowSteamFailure(ex)
            Else
                Hint(TrSource(ex.Message), HintType.Red)
            End If
        Finally
            Launching = False
            UpdateActions()
        End Try
        Await Backend.RunAsync(AddressOf RefreshStatusAsync)
    End Sub

    Private Shared Sub FocusGame()
        Dim games = Process.GetProcessesByName("Endfield")
        Try
            For Each game In games
                Dim handle = game.MainWindowHandle
                If handle = IntPtr.Zero Then Continue For
                If IsIconic(handle) Then ShowWindowAsync(handle, 9) ' SW_RESTORE
                If SetForegroundWindow(handle) <> 0 Then Return
            Next
        Catch ex As Exception When TypeOf ex Is InvalidOperationException OrElse TypeOf ex Is Win32Exception
            Logger.Warn(ex, "Game window")
        Finally
            For Each game In games
                game.Dispose()
            Next
        End Try
        Hint(TrSource("暂时无法切换到游戏窗口。"))
    End Sub
End Class
