Imports System.Text.Json
Imports Microsoft.Win32

Partial Public Class FeatureSteamPage
    Inherits Grid

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly Poll As New System.Windows.Threading.DispatcherTimer With {.Interval = TimeSpan.FromSeconds(10)}
    Private Busy, Loading, Managed, Pending As Boolean
    Private NextQuery, NextApply As DateTimeOffset
    Private CurrentPath As String = ""

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        AddHandler Loaded, Sub() Poll.Start()
        AddHandler Unloaded, Sub() Poll.Stop()
        AddHandler Poll.Tick, Async Sub()
            If Busy OrElse Loading OrElse Not IsVisible OrElse Not Backend.Connected OrElse PathBox.IsKeyboardFocusWithin OrElse LibraryCombo.IsDropDownOpen Then Return
            Await Backend.RunAsync(Async Function()
                Await RefreshStatusAsync()
                Await AutomaticUpdateAsync()
            End Function)
        End Sub
        AddHandler DetectButton.Click, Async Sub() Await ChangePathAsync("")
        AddHandler PathBox.LostKeyboardFocus, Async Sub()
            If Not Loading AndAlso PathBox.Text.Trim() <> CurrentPath Then Await ChangePathAsync(PathBox.Text.Trim())
        End Sub
        AddHandler LibraryCombo.SelectionChanged, Async Sub()
            If Loading OrElse LibraryCombo.SelectedIndex < 0 Then Return
            Await SavePreferenceAsync("LibraryPath", LibraryCombo.SelectedValue)
        End Sub
        AddHandler AutoToggle.Change, Async Sub(sender, user)
            If Not user Then Return
            Await SavePreferenceAsync("AutoUpdateMetadata", AutoToggle.Checked)
            Await AutomaticUpdateAsync()
        End Sub
        AddHandler AdminToggle.Change, Async Sub(sender, user)
            If user Then Await SavePreferenceAsync("LaunchAsAdministrator", AdminToggle.Checked)
        End Sub
        AddHandler FetchButton.Click, Async Sub() Await RunAsync("steam.fetchMetadata")
        AddHandler ImportButton.Click, Async Sub()
            Dim picker As New OpenFileDialog With {.Title = TrSource("选择 Steam 元数据"), .Filter = Tr("Steam.Filter")}
            If picker.ShowDialog().GetValueOrDefault() Then Await RunAsync("steam.importMetadata", New With {.path = picker.FileName})
        End Sub
        AddHandler PreviewButton.Click, Async Sub() Await RunAsync("steam.previewAcf")
        AddHandler StartButton.Click, Async Sub() Await RunAsync("steam.launch")
        AddHandler ApplyButton.Click, Async Sub()
            If LibraryCombo.SelectedIndex < 0 Then
                Hint(TrSource("请先选择 Steam 游戏库。"), HintType.Red)
                Return
            End If
            Await RunAsync("steam.apply", New With {.libraryPath = CStr(LibraryCombo.SelectedValue)})
        End Sub
        AddHandler RestoreButton.Click, Async Sub() Await RunAsync("steam.restore")
        AddHandler CopyButton.Click, Async Sub() Await RunAsync("steam.copyLaunchCommand")
        AddHandler SyncAdminButton.Click, Async Sub() Await RunAsync("steam.syncAdministrator", New With {.enabled = AdminToggle.Checked})
        AddHandler RestoreAdminButton.Click, Async Sub() Await RunAsync("steam.restoreAdministrator")
    End Sub

    Friend Async Function LoadAsync() As Task
        If Busy OrElse Loading Then Return
        Await RefreshStatusAsync(True)
        Await AutomaticUpdateAsync()
    End Function

    Private Async Function SavePreferenceAsync(key As String, value As Object) As Task
        Try
            Await Backend.PatchAsync("app.SteamIntegration." & key, value)
            Return
        Catch ex As Exception
            ShowSteamFailure(ex)
        End Try
        Await Backend.RunAsync(Function() RefreshStatusAsync(True))
    End Function

    Private Async Function ChangePathAsync(path As String) As Task
        Await SavePreferenceAsync("SteamExecutablePath", path)
        Await Backend.RunAsync(Function() RefreshStatusAsync(True))
    End Function

    Private Async Function RefreshStatusAsync(Optional preferences As Boolean = False) As Task
        If Loading Then Return
        Loading = True
        If preferences Then StartButton.IsEnabled = False
        Try
            Dim status = Await Backend.CallAsync("steam.getStatus")
            Dim receipt = DesktopRpc.Field(status, "receipt")
            Dim metadata = DesktopRpc.Field(DesktopRpc.Field(status, "cache"), "Metadata")
            If metadata.ValueKind <> JsonValueKind.Object Then metadata = DesktopRpc.Field(receipt, "Metadata")
            Dim hasMetadata = metadata.ValueKind = JsonValueKind.Object
            Managed = receipt.ValueKind = JsonValueKind.Object
            Pending = DesktopRpc.Field(status, "updatePending").ValueKind = JsonValueKind.True
            Dim setupPending = DesktopRpc.Field(receipt, "Pending").ValueKind = JsonValueKind.True OrElse
                DesktopRpc.Field(receipt, "LaunchOptionsPending").ValueKind = JsonValueKind.True
            If preferences Then
                CurrentPath = DesktopRpc.ValueText(status, "steamPath")
                PathBox.Text = CurrentPath
                Dim saved = DesktopRpc.ValueText(status, "libraryPath")
                If saved = "" Then saved = DesktopRpc.ValueText(receipt, "LibraryPath")
                LibraryCombo.Items.Clear()
                For Each library In DesktopRpc.Items(status, "libraries")
                    Dim path = library.ToString()
                    Dim item As New MyComboBoxItem With {.Content = path, .Tag = path, .ToolTip = path}
                    item.SetResourceReference(StyleProperty, "MyComboBoxItem")
                    LibraryCombo.Items.Add(item)
                    If path.TrimEnd("\"c).Equals(saved.TrimEnd("\"c), StringComparison.OrdinalIgnoreCase) Then LibraryCombo.SelectedItem = item
                Next
                If LibraryCombo.SelectedIndex < 0 AndAlso LibraryCombo.Items.Count > 0 Then LibraryCombo.SelectedIndex = 0
                AutoToggle.SetChecked(DesktopRpc.Field(status, "autoUpdateMetadata").ValueKind = JsonValueKind.True, False)
                AdminToggle.SetChecked(DesktopRpc.Field(status, "launchAsAdministrator").ValueKind = JsonValueKind.True, False)
            End If
            MetadataText.Text = If(hasMetadata, TrFormat("Steam.Build", DesktopRpc.ValueText(metadata, "BuildId"),
                                   DesktopRpc.Items(metadata, "Depots").Count()), TrSource("暂无元数据"))
            Dim running = DesktopRpc.Field(status, "running").ValueKind = JsonValueKind.True
            StatusText.Text = TrSource(If(running, "Steam 运行中", "Steam 未运行")) & "  ·  " &
                TrSource(If(setupPending, "配置未完成", If(Pending, "ACF 待更新", If(Managed, "已配置", "未配置"))))
            If DesktopRpc.Field(status, "invalidCache").ValueKind = JsonValueKind.True Then StatusText.Text &= " · " & Tr("Steam.InvalidCache")
            If DesktopRpc.Field(status, "invalidReceipt").ValueKind = JsonValueKind.True Then StatusText.Text &= " · " & Tr("Steam.InvalidReceipt")
            If DesktopRpc.Field(status, "incompleteLibraries").ValueKind = JsonValueKind.True Then StatusText.Text &= " · " & Tr("Steam.IncompleteLibraries")
            ApplyButton.IsEnabled = hasMetadata
            PreviewButton.IsEnabled = hasMetadata
            RestoreButton.IsEnabled = Managed
            Dim configured = CanLaunch(receipt)
            Dim warning As String = Nothing
            If configured Then
                warning = SettingsPage.XInputLaunchWarning(Await Backend.CallAsync("loader.sync"))
                If warning IsNot Nothing Then StatusText.Text &= "  ·  " & warning
            End If
            StartButton.IsEnabled = configured AndAlso warning Is Nothing
        Finally
            Loading = False
        End Try
    End Function

    Private Async Function AutomaticUpdateAsync() As Task
        If Busy OrElse Loading OrElse Not IsVisible OrElse Not Managed OrElse Not AutoToggle.Checked Then Return
        Dim now = DateTimeOffset.UtcNow
        If now >= NextQuery Then
            NextQuery = now.AddHours(1)
            Await RunAsync("steam.fetchMetadata", automatic:=True)
        End If
        If IsVisible AndAlso Pending AndAlso AutoToggle.Checked AndAlso now >= NextApply Then
            NextApply = now.AddMinutes(5)
            Await RunAsync("steam.updateAcf", automatic:=True)
        End If
    End Function

    Private Async Function RunAsync(method As String, Optional args As Object = Nothing, Optional automatic As Boolean = False) As Task
        If Busy Then Return
        Busy = True
        IsEnabled = False
        Try
            Dim result As JsonElement
            Dim replace = False
            Try
                result = Await Backend.CallAsync(method, args)
            Catch ex As Exception When method = "steam.apply" AndAlso
                {"existing_install", "install_changed", "foreign_manifest", "replacement_pending"}.Contains(ex.Message.Split(":"c)(0))
                replace = True
            End Try
            If replace Then
                Dim plan = Await Backend.CallAsync("steam.previewReplacement", args)
                If Not ConfirmReplacement(plan) Then Return
                Await Backend.CallAsync("steam.confirmReplacement")
            End If
            Dim message As String = Nothing
            Select Case method
                Case "steam.previewAcf"
                    Dim acf = DesktopRpc.ValueText(result, "acf")
                    Dim dialog As New BeConfirmDialog(TrSource("ACF 预览"), {acf}, TrSource("复制"), TrSource("关闭")) With {.Owner = Window.GetWindow(Me)}
                    If dialog.ShowDialog() = True Then
                        Clipboard.SetText(acf)
                        message = "已复制到剪贴板。"
                    End If
                Case "steam.copyLaunchCommand"
                    Clipboard.SetText(DesktopRpc.ValueText(result, "command"))
                    message = "启动命令已复制。"
                Case "steam.fetchMetadata", "steam.importMetadata"
                    NextQuery = DateTimeOffset.UtcNow.AddHours(1)
                    message = "元数据已缓存。"
                Case "steam.apply" : message = "配置和启动选项已写入。"
                Case "steam.restore" : message = "已移除 BE 配置并恢复原启动选项。"
                Case "steam.launch" : message = "Steam 启动请求已发送。"
                Case "steam.syncAdministrator"
                    message = If(DesktopRpc.Field(result, "machineAdministrator").ValueKind = JsonValueKind.True,
                                 "已同步当前用户设置，Windows 全用户设置仍要求管理员权限。", "已同步管理员设置。")
                Case "steam.restoreAdministrator" : message = "已恢复管理员设置。"
            End Select
            If Not automatic AndAlso message IsNot Nothing Then Hint(TrSource(message), HintType.Green)
        Catch ex As Exception
            ShowSteamFailure(ex)
        Finally
            IsEnabled = True
            Busy = False
        End Try
        Await Backend.RunAsync(Function() RefreshStatusAsync())
    End Function

    Private Function ConfirmReplacement(plan As JsonElement) As Boolean
        Dim content = {
            TrSource("将永久删除以下目录中的全部文件及安装清单，包括已下载的 Steam 版游戏。此操作不可撤销。"),
            DesktopRpc.ValueText(plan, "gameDirectory"), DesktopRpc.ValueText(plan, "manifest"),
            TrFormat("Steam.Files", DesktopRpc.Field(plan, "fileCount").GetInt64(), DesktopRpc.Field(plan, "totalBytes").GetInt64())
        }
        Dim dialog As New BeConfirmDialog(TrSource("清理 Steam 目录并重新配置？"), content,
            TrSource("删除并重新配置"), TrSource("取消"), True) With {.Owner = Window.GetWindow(Me)}
        Return dialog.ShowDialog().GetValueOrDefault()
    End Function

    Friend Shared Function CanLaunch(receipt As JsonElement) As Boolean
        Return receipt.ValueKind = JsonValueKind.Object AndAlso DesktopRpc.Field(receipt, "Pending").ValueKind = JsonValueKind.False
    End Function

    Friend Shared Sub ShowSteamFailure(ex As Exception)
        Dim code = ex.Message.Split(":"c)(0).Trim()
        Dim message As String
        Select Case code
            Case "launch_options_changed" : message = "启动选项已被修改，请复制启动命令并在 Steam 游戏属性中核对。"
            Case "steam_account_required" : message = "未找到当前 Steam 账号，请先登录。"
            Case "invalid_steam_config" : message = "无法读取 Steam 用户配置，请检查文件。"
            Case "steam_config_changed" : message = "Steam 账号或配置已更改，请重试。"
            Case "metadata_pending" : message = "完整元数据尚未就绪，请稍后刷新或导入有效元数据。"
            Case "existing_install", "foreign_manifest", "install_changed" : message = "Steam 目录中已有文件或清单。请点击「应用 / 更新配置」，查看并确认清理范围后重新配置。"
            Case "other_library_install" : message = "其他 Steam 游戏库中已有终末地安装，请先处理该安装。"
            Case "replacement_changed" : message = "目录内容在确认期间发生变化，已停止清理。请再次点击「应用 / 更新配置」查看最新范围。"
            Case "replacement_pending" : message = "上次清理尚未完成，请重新确认清理范围。"
            Case "protected_directory", "game_directory_overlap" : message = "待清理目录与国服游戏、BE 程序或配置目录重叠，无法清理。请另选独立的 Steam 安装位置。"
            Case "reparse_point" : message = "目标路径中有目录链接或重解析点，无法安全清理。请使用实际的 Steam 游戏库目录。"
            Case "layout_changed", "library_changed" : message = "安装位置或启动布局已变化，请先移除 BE 的旧 ACF，再重新配置。"
            Case "invalid_game_path" : message = "请在主程序中选择有效的 Endfield.exe。"
            Case "invalid_launcher_path" : message = "启动组件缺失，请重新解压完整的 Better Endfield Next。"
            Case "invalid_launch_arguments" : message = "请检查启动参数的引号、换行和命令占位符。"
            Case "game_running" : message = "游戏已在运行，请先退出。"
            Case "operation_busy" : message = "另一 BE 实例正在操作 Steam 配置，请稍后再试。"
            Case "setup_pending" : message = "Steam 配置尚未完成，请重新应用。"
            Case "invalid_steam_path" : message = "请选择有效的 steam.exe。"
            Case "invalid_library", "unregistered_library" : message = "请选择 Steam 已登记的游戏库。"
            Case "compatibility_conflict", "compatibility_changed", "steam_path_changed" : message = "Steam 的兼容性设置与当前操作冲突，请先检查 Windows 设置。"
            Case "launch_options_partial" : message = Tr("Steam.PartialRestore")
            Case "metadata_changed" : message = Tr("Steam.Changed")
            Case "metadata_timeout" : message = Tr("Steam.TimedOut")
            Case "invalid_metadata" : message = "元数据文件无效。"
            Case "wrong_app" : message = "元数据不是终末地的 AppId。"
            Case "invalid_metadata_ids" : message = "元数据中的 build / depot 编号无效。"
            Case "invalid_executable" : message = "元数据中的可执行文件无效。"
            Case "invalid_relative_path" : message = "元数据中的相对路径无效。"
            Case "invalid_receipt" : message = "BE 的 Steam 安装记录已损坏，请先移除 BE 配置再重新配置。"
            Case Else : message = ex.Message
        End Select
        Hint(TrSource(message), HintType.Red)
    End Sub
End Class
