Imports System.Text.Json
Imports BetterEndfieldNext.Core.Schema

''' <summary>
''' 关于：项目信息 / 开源署名 / 支持项目。
''' 旧实现只有两张空卡片，既不显示版本与资源状态，也没有检查更新、免责声明、群号复制这些入口
''' （WinUI3 版里它们由 schema 的 <c>about.*</c> 动作提供，旧渲染器把动作整个丢了）。
''' </summary>
Partial Public Class AboutPage
    Inherits MyPageRight

    Private Const RepositoryUrl As String = "https://github.com/Dr-hydra/Better-Endfield"
    Private Const BilibiliProfileUrl As String = "https://space.bilibili.com/441133155"
    Private Const XiaoheiheProfileUrl As String = "https://www.xiaoheihe.cn/app/user/profile/38080236"
    Private Const DiscordCommunityUrl As String = "https://discord.gg/F49akXaxy8"

    Private ReadOnly Backend As DesktopRpc
    Private ReleaseUrl As String = RepositoryUrl & "/releases"
    ''' <summary>资源操作进行中；WinUI3 版用 _resourceUpdateCancellation 做同样的事。</summary>
    Private ResourceBusy As Boolean

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()

        AddHandler AutoCheckUpdates.Change, Async Sub(sender, user)
            If Not user Then Return
            Dim desired = AutoCheckUpdates.Checked
            Await Backend.RunAsync(Async Function()
                Try
                    Await Backend.PatchAsync("app.AutoCheckUpdates", desired)
                Catch
                    AutoCheckUpdates.SetChecked(Not desired, False)
                    Throw
                End Try
            End Function, AutoCheckUpdates)
        End Sub
        AddHandler CheckUpdates.Click, Async Sub(sender, e)
            Await CheckUpdatesAsync(CheckUpdates)
        End Sub
        AddHandler UpdateResources.Click, Async Sub(sender, e)
            Await RunResourceUpdateAsync(includePreview:=False, resumeAutomatic:=False)
        End Sub
        AddHandler PreviewResources.Click, Async Sub(sender, e)
            Await RunResourceUpdateAsync(includePreview:=True, resumeAutomatic:=False)
        End Sub
        AddHandler ResumeResources.Click, Async Sub(sender, e)
            Await RunResourceUpdateAsync(includePreview:=False, resumeAutomatic:=True)
        End Sub
        AddHandler ImportResources.Click, Async Sub(sender, e)
            Await ImportResourcesAsync()
        End Sub
        AddHandler CancelResources.Click, Async Sub(sender, e)
            Await CancelResourceUpdateAsync()
        End Sub
        AddHandler ViewDisclaimer.Click, Sub(sender, e)
            Dim dialog As New BeMessageDialog("风险与免责声明", BeActions.DisclaimerParagraphs) With {
                .Owner = Window.GetWindow(Me)
            }
            dialog.ShowDialog()
        End Sub
        AddHandler OpenRepository.Click, Sub(sender, e)
            OpenUrl(RepositoryUrl)
        End Sub
        AddHandler OpenAllReleases.Click, Sub(sender, e)
            OpenUrl(RepositoryUrl & "/releases")
        End Sub
        AddHandler OpenLicense.Click, Sub(sender, e)
            OpenUrl(RepositoryUrl & "/blob/main/LICENSE")
        End Sub
        AddHandler OpenReleases.Click, Sub(sender, e)
            OpenUrl(ReleaseUrl)
        End Sub

        BuildContactRows()
        BuildSponsorLinks()
        ShowSection("project")
    End Sub

    ''' <summary>赞助渠道：WinUI3 版 Sponsor 面板里的爱发电 / PayPal / Ko-fi。</summary>
    Private Sub BuildSponsorLinks()
        SponsorLinks.Children.Clear()
        SponsorLinks.Children.Add(LinkRow("爱发电", "https://afdian.com/u/e9a7e6ac6fa411ed980752540025c377"))
        SponsorLinks.Children.Add(LinkRow("PayPal", "https://paypal.me/hydra405"))
        SponsorLinks.Children.Add(LinkRow("Ko-fi", "https://ko-fi.com/hydra405"))

        '把赞赏码另存为 PNG；WinUI3 版用 FileSavePicker，这里用 WPF 的 SaveFileDialog。
        AddHandler SaveAppreciation.Click, Sub(sender, e)
            Dim picker As New Microsoft.Win32.SaveFileDialog With {
                .FileName = "wechat-appreciation",
                .Filter = "PNG 图片 (*.png)|*.png",
                .DefaultExt = ".png"
            }
            If picker.ShowDialog(Window.GetWindow(Me)) <> True Then Return
            Try
                Dim source = New Uri("/Images/wechat-appreciation.png", UriKind.Relative)
                Dim stream = System.Windows.Application.GetResourceStream(source)
                If stream Is Nothing Then
                    Hint("找不到微信赞赏图片。", HintType.Red)
                    Return
                End If
                Using input = stream.Stream
                    Using output = File.Create(picker.FileName)
                        input.CopyTo(output)
                    End Using
                End Using
                Hint("赞赏码已保存。", HintType.Green)
            Catch ex As Exception
                Hint($"保存图片失败：{ex.Message}", HintType.Red)
            End Try
        End Sub
    End Sub

    Private Shared Function LinkRow(label As String, url As String) As BeRow
        Dim button As New MyButton With {
            .Text = label,
            .Height = 32,
            .MinWidth = 120,
            .Padding = New Thickness(12, 0, 12, 0),
            .HorizontalAlignment = HorizontalAlignment.Left
        }
        AddHandler button.Click, Sub(sender, e) OpenUrl(url)
        Return New BeRow("", button)
    End Function

    ''' <summary>作者与交流四行；BeRow 的构造参数在 XAML 里不能用具名属性，只能在这里拼。</summary>
    Private Sub BuildContactRows()
        ContactRows.Children.Clear()
        ContactRows.Children.Add(LinkRow("B站", "打开 B站主页", BilibiliProfileUrl))
        ContactRows.Children.Add(LinkRow("小黑盒", "打开小黑盒主页", XiaoheiheProfileUrl))

        Dim group As New StackPanel With {.Orientation = Orientation.Horizontal}
        group.Children.Add(New TextBlock With {
            .Text = BeActions.QqGroupNumber,
            .FontFamily = New FontFamily("Consolas"),
            .VerticalAlignment = VerticalAlignment.Center
        })
        Dim copy As New MyButton With {
            .Text = "复制",
            .Height = 32,
            .MinWidth = 62,
            .Padding = New Thickness(12, 0, 12, 0),
            .Margin = New Thickness(12, 0, 0, 0)
        }
        AddHandler copy.Click, Sub(sender, e) CopyQqGroupNumber()
        group.Children.Add(copy)
        ContactRows.Children.Add(New BeRow("QQ群", group))

        ContactRows.Children.Add(LinkRow("Discord", "Discord 社区", DiscordCommunityUrl))
    End Sub

    Private Shared Function LinkRow(label As String, text As String, url As String) As BeRow
        Dim button As New MyButton With {
            .Text = text,
            .Height = 32,
            .MinWidth = 120,
            .Padding = New Thickness(12, 0, 12, 0),
            .HorizontalAlignment = HorizontalAlignment.Left
        }
        AddHandler button.Click, Sub(sender, e) OpenUrl(url)
        Return New BeRow(label, button)
    End Function

    Friend Sub ShowSection(section As String)
        SectionProject.Visibility = If(section = "project", Visibility.Visible, Visibility.Collapsed)
        SectionSupport.Visibility = If(section = "support", Visibility.Visible, Visibility.Collapsed)
        PanBack.ScrollToTop()
    End Sub

    Friend Async Function LoadAsync() As Task
        Dim snapshot = (Await Backend.CallAsync("app.bootstrap")).
            Deserialize(Of AppBootstrapDto)(DesktopRpc.JsonOptions)

        Dim resources As JsonElement = Nothing
        Try
            resources = Await Backend.CallAsync("resources.getStatus")
        Catch ex As OperationCanceledException When Backend.Closing
            Return
        Catch ex As Exception
            '资源状态只是展示用，拿不到就留空，不影响其他按钮。
            Logger.Warn(ex, "读取游戏资源状态失败")
        End Try

        BuildFacts(snapshot, resources)
    End Function

    Private Sub BuildFacts(snapshot As AppBootstrapDto, resources As JsonElement)
        VersionText.Text = "版本 " & If(String.IsNullOrWhiteSpace(snapshot.Version), "未知", snapshot.Version)
        AutoCheckUpdates.SetChecked(snapshot.AutoCheckUpdates, False)

        ProjectFacts.Children.Clear()
        ProjectFacts.Children.Add(New BeRow("许可证", ValueText("AGPLv3")))
        ProjectFacts.Children.Add(New BeRow("界面语言", ValueText(
            If(String.IsNullOrWhiteSpace(snapshot.Language), "自动", snapshot.Language))))

        '资源状态：core 与 preview 是两套资源，preview 缺失只影响 BEM 预览器。
        ResourceFacts.Children.Clear()
        Dim coreVersion = DesktopRpc.ValueText(resources, "coreVersion")
        ResourceFacts.Children.Add(New BeRow(
            "核心资源版本",
            ValueText(If(String.IsNullOrWhiteSpace(coreVersion), "未安装", coreVersion))))

        Dim previewVersion = DesktopRpc.ValueText(resources, "previewVersion")
        ResourceFacts.Children.Add(New BeRow(
            "预览资源版本",
            ValueText(If(String.IsNullOrWhiteSpace(previewVersion), "未安装", previewVersion))))

        Dim root = DesktopRpc.ValueText(resources, "root")
        If Not String.IsNullOrWhiteSpace(root) Then
            ResourceFacts.Children.Add(New BeRow("资源目录", ValueText(root)))
        End If
    End Sub

    Private Async Function CheckUpdatesAsync(button As MyButton) As Task
        Await Backend.RunAsync(Async Function()
            ShowStatus("正在检查更新……", MyHint.Themes.Blue)
            Dim result = Await Backend.CallAsync("updates.check")
            Dim current = DesktopRpc.ValueText(result, "currentVersion")
            Dim latest = DesktopRpc.ValueText(result, "latestVersion")
            Dim url = DesktopRpc.ValueText(result, "releasesUrl")
            If Not String.IsNullOrWhiteSpace(url) Then ReleaseUrl = url

            Dim hasRelease = DesktopRpc.Field(result, "hasRelease").ValueKind = JsonValueKind.True
            Dim available = DesktopRpc.Field(result, "isUpdateAvailable").ValueKind = JsonValueKind.True

            If Not hasRelease Then
                ShowStatus("GitHub Releases 中还没有正式发布记录。", MyHint.Themes.Blue)
                OpenReleases.Visibility = Visibility.Visible
            ElseIf available Then
                ShowStatus($"发现新版本：当前 {current}，最新 {latest}。", MyHint.Themes.Blue)
                OpenReleases.Visibility = Visibility.Visible
                Hint($"发现新版本 {latest}", HintType.Green)
            Else
                ShowStatus($"已经是最新版本（当前 {current}，远程 {latest}）。", MyHint.Themes.Blue)
                OpenReleases.Visibility = Visibility.Collapsed
            End If
        End Function, button)
    End Function

    ''' <summary>
    ''' 更新 / 下载 / 恢复资源。三个入口共用，取消按钮走 <c>resources.cancelUpdate</c>。
    ''' 注意 <c>includePreview</c>：DistributionService 对 preview 资源是「当前已有就跳过」，只有传 true 才会去下。
    ''' </summary>
    Private Async Function RunResourceUpdateAsync(includePreview As Boolean, resumeAutomatic As Boolean) As Task
        If ResourceBusy Then Return
        SetResourceBusy(True)
        ShowResourceStatus("正在下载并校验资源……", MyHint.Themes.Blue)
        Dim failure As String = Nothing
        Dim cancelled As Boolean
        Dim version As String = Nothing
        Try
            Dim result = Await Backend.CallAsync("resources.update", New With {
                .includePreview = includePreview,
                .resumeAutomatic = resumeAutomatic
            })
            version = DesktopRpc.ValueText(result, "result")
        Catch ex As OperationCanceledException
            cancelled = True
        Catch ex As Exception
            '后端取消走 RPC error 而不是 OperationCanceledException，文本里带 canceled / 已取消 都算取消。
            If ex.Message.IndexOf("cancel", StringComparison.OrdinalIgnoreCase) >= 0 OrElse
               ex.Message.Contains("已取消") Then
                cancelled = True
            Else
                failure = ex.Message
            End If
        End Try

        'VB 不允许在 Catch / Finally 里 Await，所以先在 Try 里收敛状态，再统一刷新界面。
        SetResourceBusy(False)
        If cancelled Then
            ShowResourceStatus("已取消，原资源保持可用。", MyHint.Themes.Yellow)
        ElseIf failure IsNot Nothing Then
            ShowResourceStatus("资源更新失败：" & failure, MyHint.Themes.Red)
            Hint("资源更新失败", HintType.Red)
        Else
            ShowResourceStatus(
                "资源检查完成；已更新的基础资源需重启程序及游戏后生效。" & Environment.NewLine &
                If(String.IsNullOrWhiteSpace(version), "没有需要更新的资源。", $"当前资源版本：{version}。"),
                MyHint.Themes.Blue)
            Hint("游戏资源已更新", HintType.Green)
            Await LoadAsync()
        End If
    End Function

    ''' <summary>选一个 zip 导入并固定版本（也可用于回退到包内版本）。</summary>
    Private Async Function ImportResourcesAsync() As Task
        If ResourceBusy Then Return
        Dim picker As New Microsoft.Win32.OpenFileDialog With {
            .Title = "选择资源包",
            .Filter = "资源包 (*.zip)|*.zip",
            .CheckFileExists = True
        }
        'ShowDialog 返回 Boolean?，不能直接和 True 做 IsNot 比较。
        If picker.ShowDialog(Window.GetWindow(Me)) <> True Then Return

        SetResourceBusy(True)
        ShowResourceStatus("正在导入并校验资源……", MyHint.Themes.Blue)
        Dim failure As String = Nothing
        Dim version As String = Nothing
        Try
            Dim result = Await Backend.CallAsync("resources.import", New With {.path = picker.FileName})
            version = DesktopRpc.ValueText(result, "result")
        Catch ex As Exception
            failure = ex.Message
        End Try

        SetResourceBusy(False)
        If failure IsNot Nothing Then
            ShowResourceStatus("导入失败：" & failure, MyHint.Themes.Red)
            Hint("资源导入失败", HintType.Red)
        Else
            ShowResourceStatus("已启用并固定版本；重启后生效：" &
                               If(String.IsNullOrWhiteSpace(version), picker.FileName, version),
                               MyHint.Themes.Blue)
            Hint("资源包已导入", HintType.Green)
            Await LoadAsync()
        End If
    End Function

    Private Async Function CancelResourceUpdateAsync() As Task
        If Not ResourceBusy Then Return
        ShowResourceStatus("正在取消……", MyHint.Themes.Yellow)
        '取消是通知后端断开 CancellationTokenSource；这里必须接住异常，
        '否则未观察的 Task 异常会在 GC 时炸进程。
        Try
            Await Backend.CallAsync("resources.cancelUpdate")
        Catch ex As Exception
            Logger.Warn(ex, "取消资源更新失败")
        End Try
    End Function

    Private Sub SetResourceBusy(busy As Boolean)
        ResourceBusy = busy
        UpdateResources.IsEnabled = Not busy
        PreviewResources.IsEnabled = Not busy
        ResumeResources.IsEnabled = Not busy
        ImportResources.IsEnabled = Not busy
        CancelResources.IsEnabled = busy
    End Sub

    Private Sub CopyQqGroupNumber()
        Try
            System.Windows.Clipboard.SetText(BeActions.QqGroupNumber)
            Hint($"QQ 群号已复制：{BeActions.QqGroupNumber}", HintType.Green)
        Catch ex As Exception
            Hint($"复制 QQ 群号失败：{ex.Message}", HintType.Red)
        End Try
    End Sub

    Private Shared Sub OpenUrl(url As String)
        Try
            System.Diagnostics.Process.Start(
                New System.Diagnostics.ProcessStartInfo(url) With {.UseShellExecute = True})
        Catch ex As Exception
            Hint($"打开链接失败：{ex.Message}", HintType.Red)
        End Try
    End Sub

    Private Sub ShowStatus(text As String, theme As MyHint.Themes)
        UpdateStatus.Text = text
        UpdateStatus.Theme = theme
        UpdateStatus.Visibility = Visibility.Visible
    End Sub

    Private Sub ShowResourceStatus(text As String, theme As MyHint.Themes)
        ResourceStatus.Text = text
        ResourceStatus.Theme = theme
        ResourceStatus.Visibility = Visibility.Visible
    End Sub

    Private Shared Function ValueText(text As String) As FrameworkElement
        Return New TextBlock With {
            .Text = text,
            .TextWrapping = TextWrapping.Wrap,
            .VerticalAlignment = VerticalAlignment.Center
        }
    End Function
End Class
