Imports BetterEndfieldNext.Core.Schema
Imports System.Text.Json

''' <summary>
''' 总览左侧：轻量切换游戏启动方式 + 一键启动游戏。
''' </summary>
Partial Public Class LaunchSidebar
    Inherits MyPageLeft

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly Navigate As Func(Of String, Task)
    Private GamePath As String
    Private HasGamePath As Boolean
    Private LoadingMode As Boolean
    Friend Event LoaderModeChanged(mode As String)
    Private LastMode As String
    Private Launching As Boolean

    Friend Sub New(backend As DesktopRpc, navigate As Func(Of String, Task))
        Me.Backend = backend
        Me.Navigate = navigate
        InitializeComponent()
    End Sub

    Friend Async Function LoadAsync(snapshot As AppBootstrapDto) As Task
        LoadingMode = True
        LoaderMode.IsEnabled = False
        Try
            HasGamePath = snapshot.GamePathValid
            GamePath = snapshot.GameExecutablePath
            Dim status = Await Backend.CallAsync("loader.sync")
            Dim locked = DesktopRpc.Field(DesktopRpc.Field(status, "xinput"), "locksLoaderMode").ValueKind = JsonValueKind.True
            LastMode = DesktopRpc.ValueText(status, "loaderMode").ToLowerInvariant()
            LoaderMode.SelectedValue = LastMode
            For Each item As MyComboBoxItem In LoaderMode.Items
                item.IsEnabled = Not locked OrElse CStr(item.Tag) = "xinput"
            Next
            LoaderMode.ToolTip = If(locked, TrSource("请先卸载 XInput 自启动，再切换加载方式。"), Nothing)
            RaiseEvent LoaderModeChanged(LastMode)
            ConfigureGame.Visibility = If(HasGamePath, Visibility.Collapsed, Visibility.Visible)
            PathText.Text = If(String.IsNullOrWhiteSpace(GamePath), "尚未设置游戏路径", GamePath)
        Finally
            LoaderMode.IsEnabled = True
            LoadingMode = False
        End Try
        Await RefreshStatusAsync()
    End Function

    Friend Async Function RefreshStatusAsync() As Task
        Dim status = Await Backend.CallAsync("game.getStatus")
        Dim running = DesktopRpc.Field(status, "running").ValueKind = JsonValueKind.True
        LaunchGame.Text = If(running, "游戏运行中", "启动游戏")
        LaunchGame.IsEnabled = HasGamePath AndAlso Not running AndAlso Not Launching
        StatusText.Text = If(running, "游戏正在运行。", If(HasGamePath, "游戏未运行，可以启动。", "未找到游戏可执行文件。"))
    End Function

    Private Async Sub ChangeLoader(sender As Object, e As SelectionChangedEventArgs) Handles LoaderMode.SelectionChanged
        Dim selection = TryCast(LoaderMode.SelectedValue, String)
        If LoadingMode OrElse selection Is Nothing OrElse Not Backend.Connected Then Return
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.PatchAsync("app.LoaderMode", selection)
                LastMode = selection
            Catch ex As Exception
                LoadingMode = True
                LoaderMode.SelectedValue = LastMode
                LoadingMode = False
                Hint(TrSource(ex.Message), HintType.Red)
                Return
            End Try
            RaiseEvent LoaderModeChanged(selection)
        End Function, LoaderMode)
    End Sub

    Private Async Sub StartGame(sender As Object, e As EventArgs) Handles LaunchGame.Click
        If Launching Then Return
        Launching = True
        LaunchGame.IsEnabled = False
        Await Backend.RunAsync(Async Function()
            Await Backend.CallAsync("game.launch")
        End Function)
        Launching = False
        Await Backend.RunAsync(AddressOf RefreshStatusAsync)
    End Sub

    Private Async Sub SetGamePath(sender As Object, e As EventArgs) Handles ConfigureGame.Click
        Await Navigate("settings")
    End Sub
End Class
