Imports System.Text.Json
Imports BetterEndfieldNext.Core.Schema

''' <summary>
''' 总览：游戏状态 + 已启用 / 未启用功能卡片，点击跳到对应页面。
''' 旧实现只有一张「已启用功能」列表，游戏路径与启动方式没有任何展示。
''' </summary>
Partial Public Class OverviewPage
    Inherits MyPageRight

    Private ReadOnly Backend As DesktopRpc
    Private LoaderValue As TextBlock
    Private ReadOnly Navigate As Func(Of String, Task)

    Friend Sub New(backend As DesktopRpc, navigate As Func(Of String, Task))
        Me.Backend = backend
        Me.Navigate = navigate
        InitializeComponent()
    End Sub

    Friend Async Function LoadAsync(snapshot As AppBootstrapDto) As Task
        BuildGameStatus(snapshot)
        Await BuildFeaturesAsync(snapshot)
    End Function

    Private Sub BuildGameStatus(snapshot As AppBootstrapDto)
        GameStatus.Children.Clear()
        Dim path = If(String.IsNullOrWhiteSpace(snapshot.GameExecutablePath), "尚未设置", snapshot.GameExecutablePath)
        GameStatus.Children.Add(New BeRow("游戏路径", ValueText(path)))
        LoaderValue = ValueText("")
        ShowLoaderMode(snapshot.LoaderMode)
        GameStatus.Children.Add(New BeRow(TrSource("启动方式"), LoaderValue))
        GameStatus.Children.Add(New BeRow("界面语言", ValueText(
            If(String.IsNullOrWhiteSpace(snapshot.Language), "自动", snapshot.Language))))
        GameStatus.Children.Add(New BeRow("版本", ValueText(snapshot.Version)))
    End Sub

    Private Async Function BuildFeaturesAsync(snapshot As AppBootstrapDto) As Task
        ActiveFeatures.Children.Clear()
        InactiveFeatures.Children.Clear()

        Dim packages = 0
        Try
            Dim library = Await Backend.CallAsync("model.listPackages")
            packages = DesktopRpc.Items(library, "packages").
                Count(Function(item) DesktopRpc.Field(item, "enabled").ValueKind = JsonValueKind.True)
        Catch ex As OperationCanceledException When Backend.Closing
            Return
        End Try

        ' 显示组件由游戏目录管理，旧版 display-settings.json 不再反映启停状态。
        Dim displayNames As New List(Of String)
        Try
            Dim files = (Await Backend.CallAsync("display.files")).Deserialize(Of BetterEndfieldNext.Core.Services.DisplayFilesState)(DesktopRpc.JsonOptions)
            If files.OptiScaler.Files.Any(Function(dll) dll.Name.EndsWith(".dll") AndAlso dll.Name <> "OptiScaler.dll") Then displayNames.Add("OptiScaler")
            If files.ReShade.Files.Any(Function(dll) dll.Name.EndsWith(".dll")) Then displayNames.Add("ReShade")
        Catch ex As OperationCanceledException When Backend.Closing
            Return
        Catch ex As Exception
            Trace.TraceWarning(ex.Message)
        End Try
        If displayNames.Count > 0 Then
            ActiveFeatures.Children.Add(BuildFeatureItem(TrSource("显示增强"), String.Join(" · ", displayNames), "display", TrSource("需重启")))
        End If
        For Each feature In snapshot.ActiveFeatures.Where(Function(item) item.Enabled AndAlso item.ModuleId <> "display")
            ActiveFeatures.Children.Add(BuildFeatureItem(feature.Title, feature.Summary, feature.ModuleId, feature.Pill))
        Next
        If packages > 0 Then
            ActiveFeatures.Children.Add(BuildFeatureItem($"角色外观（{packages} 个包已启用）", "管理 BEM 模型包与外观设置", "appearance", Nothing))
        End If
        If ActiveFeatures.Children.Count = 0 Then
            ActiveFeatures.Children.Add(New TextBlock With {
                .Text = "暂无启用的功能。到「增强功能」里打开需要的模块即可。",
                .TextWrapping = TextWrapping.Wrap,
                .Foreground = New MyColor("#8a8a8a")
            })
        End If

        For Each feature In snapshot.ActiveFeatures.Where(Function(item) Not item.Enabled)
            InactiveFeatures.Children.Add(BuildFeatureItem(feature.Title, feature.Summary, feature.ModuleId, feature.Pill))
        Next
        If InactiveFeatures.Children.Count = 0 Then
            InactiveFeatures.Children.Add(New TextBlock With {
                .Text = "所有功能都已启用。",
                .TextWrapping = TextWrapping.Wrap,
                .Foreground = New MyColor("#8a8a8a")
            })
        End If
    End Function

    Private Function BuildFeatureItem(title As String, summary As String, route As String, pill As String) As FrameworkElement
        Select Case route
            Case "music" : title = TrSource("音乐更换")
            Case "actions" : title = TrSource("持续冲刺")
            Case "ui"
                If IsEnglish AndAlso Not String.IsNullOrWhiteSpace(summary) Then
                    summary = String.Join(" · ", summary.Split(" "c, StringSplitOptions.RemoveEmptyEntries).Select(AddressOf TrSource))
                End If
        End Select
        Dim item As New MyListItem With {
            .Title = title,
            .Info = If(summary, ""),
            .Height = 46,
            .Type = MyListItem.CheckType.Clickable,
            .IsScaleAnimationEnabled = False
        }
        AddHandler item.Click, Async Sub(sender, args) Await Navigate(route)
        If String.IsNullOrWhiteSpace(pill) Then Return item

        Dim host As New Grid
        host.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
        host.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
        Dim badge As New BePill With {.Text = pill, .Margin = New Thickness(8, 0, 0, 0)}
        Grid.SetColumn(badge, 1)
        host.Children.Add(item)
        host.Children.Add(badge)
        Return host
    End Function

    Private Shared Function ValueText(text As String) As TextBlock
        Dim block As New TextBlock With {
            .Text = text,
            .TextWrapping = TextWrapping.Wrap,
            .VerticalAlignment = VerticalAlignment.Center
        }
        Return block
    End Function

    Friend Sub ShowLoaderMode(mode As String)
        If LoaderValue IsNot Nothing Then LoaderValue.Text = TrSource(LoaderLabel(mode))
    End Sub

    Private Shared Function LoaderLabel(mode As String) As String
        Select Case If(mode, "").ToLowerInvariant()
            Case "injector" : Return "内置注入器"
            Case "xinput" : Return "XInput 自启动"
            Case "none" : Return "不注入"
            Case Else : Return If(String.IsNullOrWhiteSpace(mode), "未知", mode)
        End Select
    End Function
End Class
