Imports System.Text.Json
Imports BetterEndfieldNext.Core.Schema

Partial Public Class AboutPage
    Inherits MyPageRight

    Private Const RepositoryUrl As String = "https://github.com/Dr-hydra/Better-Endfield"
    Private Const BilibiliProfileUrl As String = "https://space.bilibili.com/441133155"
    Private Const XiaoheiheProfileUrl As String = "https://www.xiaoheihe.cn/app/user/profile/38080236"
    Private Const DiscordCommunityUrl As String = "https://discord.gg/F49akXaxy8"

    Private ReadOnly Backend As DesktopRpc
    Private ReleaseUrl As String = RepositoryUrl & "/releases"
    Private ResourceBusy As Boolean
    Private ResourceInfo As JsonElement
    Private CoreRestartPending As Boolean

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        BindPreference(AutoCheckUpdates, "app.AutoCheckUpdates")
        BindPreference(AutoResources, "app.AutoUpdateResources")
        BindPackage("core", CorePinned, CoreAction)
        AddHandler Backend.ResourceProgress, Sub(kind, received, total)
            If Not ResourceBusy OrElse Not CancelResources.IsEnabled OrElse total <= 0 Then Return
            ShowResourceStatus(If(received = total, TrSource("正在校验资源…"),
                TrFormat("About.Downloading", TrSource("基础资源"), received / total)))
        End Sub
        AddHandler CheckUpdates.Click, Async Sub() Await CheckSoftwareAsync(False)
        AddHandler OpenReleases.Click, Sub() BeActions.OpenExternal(ReleaseUrl)
        AddHandler CheckResources.Click, Async Sub() Await RunResourcesAsync("resources.check")
        AddHandler ImportResources.Click, Async Sub() Await ImportAsync()
        AddHandler CancelResources.Click, Async Sub() Await CancelAsync()
        AddHandler OpenResources.Click, Sub()
            Dim path = DesktopRpc.ValueText(ResourceInfo, "root")
            If Directory.Exists(path) Then
                BeActions.OpenExternal(path)
            Else
                Hint(TrSource("资源目录尚未创建。"), HintType.Blue)
            End If
        End Sub

        AddHandler OpenRepository.Click, Sub() BeActions.OpenExternal(RepositoryUrl)
        AddHandler OpenAllReleases.Click, Sub() BeActions.OpenExternal(RepositoryUrl & "/releases")
        AddHandler OpenLicense.Click, Sub() BeActions.OpenExternal(RepositoryUrl & "/blob/main/LICENSE")
        AddHandler OpenBilibili.Click, Sub() BeActions.OpenExternal(BilibiliProfileUrl)
        AddHandler OpenXiaoheihe.Click, Sub() BeActions.OpenExternal(XiaoheiheProfileUrl)
        AddHandler OpenDiscord.Click, Sub() BeActions.OpenExternal(DiscordCommunityUrl)
        CopyGroup.ToolTip = BeActions.QqGroupNumber
        AddHandler CopyGroup.Click, Sub()
            Try
                System.Windows.Clipboard.SetText(BeActions.QqGroupNumber)
                Hint(TrFormat("About.Copied", BeActions.QqGroupNumber), HintType.Green)
            Catch ex As Exception
                Hint(TrSource("复制失败，请稍后重试。"), HintType.Red)
            End Try
        End Sub
        AddHandler ViewDisclaimer.Click, Sub()
            Dim dialog As New BeMessageDialog(TrSource("风险与免责声明"), BeActions.DisclaimerParagraphs.Select(AddressOf TrSource)) With {
                .Owner = Window.GetWindow(Me)}
            dialog.ShowDialog()
        End Sub
        AddHandler OpenAfdian.Click, Sub() BeActions.OpenExternal("https://afdian.com/u/e9a7e6ac6fa411ed980752540025c377")
        AddHandler OpenPaypal.Click, Sub() BeActions.OpenExternal("https://paypal.me/hydra405")
        AddHandler OpenKofi.Click, Sub() BeActions.OpenExternal("https://ko-fi.com/hydra405")
        AddHandler SaveAppreciation.Click, Sub() SaveCode()
    End Sub

    Friend Sub ShowSection(section As String)
        SectionProject.Visibility = If(section = "project", Visibility.Visible, Visibility.Collapsed)
        SectionSupport.Visibility = If(section = "support", Visibility.Visible, Visibility.Collapsed)
        PanBack.ScrollToTop()
    End Sub

    Private Sub BindPreference(toggle As MyCheckBox, key As String)
        AddHandler toggle.Change, Async Sub(sender, user)
            If Not user Then Return
            Dim desired = toggle.Checked
            Await Backend.RunAsync(Async Function()
                Try
                    Await Backend.PatchAsync(key, desired)
                Catch
                    toggle.SetChecked(Not desired, False)
                    Throw
                End Try
            End Function, toggle)
        End Sub
    End Sub

    Friend Async Function LoadAsync() As Task
        Dim snapshot = (Await Backend.CallAsync("app.bootstrap")).Deserialize(Of AppBootstrapDto)(DesktopRpc.JsonOptions)
        VersionText.Text = "WPF  ·  v" & snapshot.Version
        AutoCheckUpdates.SetChecked(snapshot.AutoCheckUpdates, False)
        AutoResources.SetChecked(snapshot.AutoUpdateResources, False)
        Await RefreshResourcesAsync()
    End Function

    Friend Async Function CheckOnStartupAsync(software As Boolean, resources As Boolean) As Task
        If resources Then Await RefreshResourcesAsync()
        Await Task.WhenAll(If(software, CheckSoftwareAsync(True), Task.CompletedTask),
                           If(resources, RunResourcesAsync("resources.update"), Task.CompletedTask))
    End Function

    Private Async Function CheckSoftwareAsync(startup As Boolean) As Task
        If Not CheckUpdates.IsEnabled Then Return
        CheckUpdates.IsEnabled = False
        UpdateStatus.Visibility = Visibility.Visible
        UpdateStatus.Text = TrSource("正在检查软件版本…")
        UpdateStatus.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrush2")
        ReleaseUrl = RepositoryUrl & "/releases"
        Try
            Dim result = Await Backend.CheckSoftwareAsync(Not startup)
            Dim latest = DesktopRpc.ValueText(result, "latestVersion")
            If DesktopRpc.Field(result, "hasRelease").ValueKind <> JsonValueKind.True Then
                UpdateStatus.Text = TrSource("暂无正式发布版本。")
            Else
                ReleaseUrl = DesktopRpc.ValueText(result, "releasesUrl")
                If DesktopRpc.Field(result, "isUpdateAvailable").ValueKind = JsonValueKind.True Then
                    UpdateStatus.Text = TrFormat("About.NewVersion", latest)
                    If startup AndAlso Not Backend.Closing Then Hint(UpdateStatus.Text, HintType.Green)
                Else
                    UpdateStatus.Text = TrFormat("About.Stable", latest)
                End If
            End If
        Catch ex As Exception
            If Not Backend.Closing Then
                UpdateStatus.Text = TrSource("软件检查失败，请重试或打开下载页。")
                UpdateStatus.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushRedDark")
                Logger.Warn(ex, "软件检查失败")
            End If
        Finally
            CheckUpdates.IsEnabled = True
        End Try
    End Function

    Private Sub BindPackage(kind As String, pin As MyCheckBox, action As Button)
        AddHandler action.Click, Async Sub()
            Await RunResourcesAsync("resources.update", New With {.packageType = kind})
        End Sub
        AddHandler pin.Change, Async Sub(sender, user)
            If Not user Then Return
            Await RunResourcesAsync("resources.setPinned", New With {
                .packageType = kind, .version = DesktopRpc.ValueText(ResourceInfo, kind & "Version"), .pinned = pin.Checked})
        End Sub
    End Sub

    Private Sub FillPackage(kind As String, label As TextBlock, pin As MyCheckBox, action As Button)
        Dim current = DesktopRpc.ValueText(ResourceInfo, kind & "Version")
        Select Case DesktopRpc.ValueText(ResourceInfo, kind & "Status")
            Case "damaged"
                label.Text = Tr("About.ResourceDamaged")
            Case "incompatible"
                label.Text = Tr("About.ResourceIncompatible")
            Case Else
                label.Text = If(current.Length = 0, TrSource("未安装"), current)
        End Select
        pin.IsEnabled = current.Length > 0
        pin.SetChecked(DesktopRpc.Field(ResourceInfo, kind & "Pinned").ValueKind = JsonValueKind.True, False)
        action.Content = TrSource(If(current.Length = 0, "下载", "更新"))
    End Sub

    Private Async Function RefreshResourcesAsync() As Task(Of Boolean)
        Try
            Dim latest = Await Backend.CallAsync("resources.getStatus")
            Dim before = DesktopRpc.ValueText(ResourceInfo, "coreVersion")
            If ResourceInfo.ValueKind = JsonValueKind.Object AndAlso before <> DesktopRpc.ValueText(latest, "coreVersion") Then CoreRestartPending = True
            ResourceInfo = latest
            OpenResources.ToolTip = DesktopRpc.ValueText(latest, "root")
            FillPackage("core", CoreVersion, CorePinned, CoreAction)
            Return True
        Catch ex As Exception
            If Not Backend.Closing Then
                ShowResourceStatus(TrSource("无法读取本地资源状态。"), True)
                Logger.Warn(ex, "读取资源状态失败")
            End If
            Return False
        End Try
    End Function

    Private Sub ShowResourceStatus(message As String, Optional failed As Boolean = False)
        ResourceActivity.Visibility = Visibility.Visible
        ResourceStatus.SetResourceReference(TextBlock.ForegroundProperty, If(failed, "ColorBrushRedDark", "ColorBrush2"))
        ResourceStatus.Text = message
        If CoreRestartPending AndAlso Not ResourceBusy Then
            ResourceStatus.Text &= Environment.NewLine & Tr("About.ResourceRefresh")
        End If
    End Sub

    Private Async Function RunResourcesAsync(method As String, Optional args As Object = Nothing) As Task
        If ResourceBusy Then Return
        ResourceBusy = True
        PackageRows.IsEnabled = False
        CheckResources.IsEnabled = False
        ImportResources.IsEnabled = False
        CancelResources.Visibility = Visibility.Visible
        CancelResources.IsEnabled = True
        ShowResourceStatus(TrSource(If(method = "resources.check", "正在检查资源版本…",
                              If(method = "resources.update", "正在检查并更新资源…", "正在校验资源…"))))
        Dim message As String
        Dim failed As Boolean
        Try
            Dim result = Await Backend.CallAsync(method, args)
            If DesktopRpc.Field(result, "cancelled").ValueKind = JsonValueKind.True Then
                message = TrSource("操作已取消。")
            Else
                Select Case method
                    Case "resources.check"
                        Dim available = DesktopRpc.ValueText(result, "core")
                        Dim current As Version = Nothing, latest As Version = Nothing
                        Dim label = TrSource("基础资源")
                        If Not Version.TryParse(available, latest) Then
                            message = TrFormat("About.Unavailable", label)
                        ElseIf Version.TryParse(DesktopRpc.ValueText(ResourceInfo, "coreVersion"), current) AndAlso current >= latest Then
                            message = TrFormat("About.Current", label)
                        Else
                            message = TrFormat("About.Latest", label, available)
                        End If
                    Case "resources.setPinned"
                        message = TrSource("已保存资源版本设置。")
                    Case "resources.import"
                        message = TrSource("已导入资源包并固定版本。")
                    Case Else
                        message = String.Join("  ·  ", DesktopRpc.Items(result, "packages").Select(AddressOf PackageMessage))
                End Select
            End If
        Catch ex As Exception
            failed = True
            message = TrSource(If(method = "resources.import" OrElse method = "resources.setPinned",
                                "资源校验失败，请检查资源包或本地文件。", "资源更新检查或下载失败，请稍后重试。"))
            Logger.Warn(ex, "资源操作失败")
        Finally
            CancelResources.Visibility = Visibility.Collapsed
        End Try
        Dim refreshed = Not Backend.Closing AndAlso Await RefreshResourcesAsync()
        ResourceBusy = False
        If refreshed Then ShowResourceStatus(message, failed)
        PackageRows.IsEnabled = True
        CheckResources.IsEnabled = True
        ImportResources.IsEnabled = True
    End Function

    Private Function PackageMessage(item As JsonElement) As String
        Dim label = TrSource("基础资源")
        Select Case DesktopRpc.ValueText(item, "status")
            Case "pinned" : Return TrFormat("About.Pinned", label)
            Case "unavailable" : Return TrFormat("About.Unavailable", label)
            Case "updated"
                CoreRestartPending = True
                Return TrFormat("About.Updated", label, DesktopRpc.ValueText(item, "version"))
            Case Else : Return TrFormat("About.Current", label)
        End Select
    End Function

    Private Async Function ImportAsync() As Task
        Dim picker As New Microsoft.Win32.OpenFileDialog With {.Title = TrSource("选择资源包"), .Filter = Tr("About.PackFilter")}
        If picker.ShowDialog(Window.GetWindow(Me)).GetValueOrDefault() Then
            Dim repair = DesktopRpc.ValueText(ResourceInfo, "coreStatus") = "damaged"
            Await RunResourcesAsync("resources.import", New With {.path = picker.FileName, .repair = repair})
        End If
    End Function

    Private Async Function CancelAsync() As Task
        CancelResources.IsEnabled = False
        Try
            Dim result = Await Backend.CallAsync("resources.cancelUpdate")
            If ResourceBusy AndAlso DesktopRpc.Field(result, "cancelled").ValueKind = JsonValueKind.True Then
                ShowResourceStatus(TrSource("正在取消…"))
            End If
        Catch ex As Exception
            CancelResources.IsEnabled = True
            Hint(TrSource("取消失败，请重试。"), HintType.Red)
        End Try
    End Function

    Private Sub SaveCode()
        Dim picker As New Microsoft.Win32.SaveFileDialog With {
            .FileName = "wechat-appreciation", .Filter = Tr("About.PngFilter"), .DefaultExt = ".png"}
        If Not picker.ShowDialog(Window.GetWindow(Me)).GetValueOrDefault() Then Return
        Try
            Dim source As New Uri("/BetterEndfieldNext;component/Images/wechat-appreciation.png", UriKind.Relative)
            Using input = Application.GetResourceStream(source).Stream, output = File.Create(picker.FileName)
                input.CopyTo(output)
            End Using
            Hint(TrSource("赞赏码已保存。"), HintType.Green)
        Catch ex As Exception
            Hint(TrSource("无法保存赞赏码，请检查目标文件夹。"), HintType.Red)
        End Try
    End Sub
End Class
