Imports System.Text.Json

''' <summary>
''' 显示增强：显示适配器 / 组件部署 / 使用须知。
''' <para>
''' 分区层级与字段对齐 WinUI3 版 <c>DisplayPageScrollViewer</c>。GPU 检测走
''' <c>display.detectGpu</c>，部署状态走 <c>deployment.getStatus</c> 的 <c>optiScaler</c>，
''' 部署动作走 <c>action.run</c>（<c>display.install</c> / <c>display.apply</c> /
''' <c>display.uninstall</c>），配置键 <c>display.Backend</c> / <c>display.GpuSpoofing</c> /
''' <c>display.Diagnostics</c> 走 <c>config.patch</c>。
''' </para>
''' </summary>
Partial Public Class FeatureDisplayPage
    Inherits Grid

    ''' <summary>超分后端选项：枚举名对齐 host 的 <c>UpscalerBackend</c>，描述对齐 <c>DisplayConfiguration.DescribeBackend</c>。</summary>
    Private Shared ReadOnly BackendNames As New Dictionary(Of String, String)(StringComparer.Ordinal) From {
        {"Disabled", "不启用"},
        {"Fsr4Fp8", "FSR 4（FP8，硬件加速）"},
        {"Fsr4Int8", "FSR 4（INT8）"},
        {"Fsr31", "FSR 3.1 增强"},
        {"XeSS", "XeSS 2.x"}
    }

    ''' <summary>各架构可选的后端，与 WinUI3 的 <c>BuildBackendOptions</c> 一致。</summary>
    Private Shared ReadOnly BackendMatrix As New Dictionary(Of String, String())(StringComparer.Ordinal) From {
        {"AmdRdna4", {"Fsr31", "Fsr4Fp8"}},
        {"AmdRdna3", {"Fsr31", "Fsr4Int8"}},
        {"AmdRdna2", {"Fsr31", "Fsr4Int8"}},
        {"AmdRdna1", {"Fsr31"}},
        {"AmdPreRdna", {"Fsr31"}},
        {"IntelArc", {"XeSS"}},
        {"Nvidia", {}}
    }

    Private ReadOnly Backend As DesktopRpc
    Private Loading As Boolean
    Private Architecture As String = "Unknown"

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        BackendCombo.SelectedValuePath = "Tag"
        AddHandler BackendCombo.SelectionChanged, Async Sub(sender, e) Await OnBackendChangedAsync()
        AddHandler SpoofingToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "display.GpuSpoofing", SpoofingToggle)
        AddHandler DiagnosticsToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "display.Diagnostics", DiagnosticsToggle)
        AddHandler InstallButton.Click, Async Sub(sender, e) Await RunActionAsync("display.install", "部署")
        AddHandler ApplyButton.Click, Async Sub(sender, e) Await RunActionAsync("display.apply", "应用配置")
        AddHandler UninstallButton.Click, Async Sub(sender, e) Await RunActionAsync("display.uninstall", "卸载")
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Dim snapshot = Await Backend.CallAsync("config.get")
            Dim display = DesktopRpc.Field(snapshot, "display")
            SpoofingToggle.SetChecked(DesktopRpc.Field(display, "gpuSpoofing").ValueKind = JsonValueKind.True, False)
            DiagnosticsToggle.SetChecked(DesktopRpc.Field(display, "diagnostics").ValueKind = JsonValueKind.True, False)
            Dim currentBackend = DesktopRpc.ValueText(snapshot, "displayBackendName")
            Await LoadGpuAsync(currentBackend)
        Finally
            Loading = False
        End Try
        Await RefreshStatusAsync()
    End Function

    ''' <summary>检测 GPU 并按架构重建后端下拉；N 卡只留「不启用」（客户端原生 DLSS 已是最优）。</summary>
    Private Async Function LoadGpuAsync(currentBackend As String) As Task
        Dim gpu = Await Backend.CallAsync("display.detectGpu")
        Architecture = DesktopRpc.ValueText(gpu, "architecture")
        Dim description = DesktopRpc.ValueText(gpu, "description")
        Dim label = DesktopRpc.ValueText(gpu, "architectureLabel")
        GpuText.Text = If(label.Length > 0, $"{description}（{label}）", description)

        Dim allowed As String() = Nothing
        If Not BackendMatrix.TryGetValue(Architecture, allowed) Then
            allowed = {"Fsr31", "Fsr4Int8", "Fsr4Fp8", "XeSS"}
        End If

        BackendCombo.Items.Clear()
        BackendCombo.Items.Add(New MyComboBoxItem With {.Content = BackendNames("Disabled"), .Tag = "Disabled"})
        For index = 0 To allowed.Length - 1
            Dim backendName = allowed(index)
            BackendCombo.Items.Add(New MyComboBoxItem With {.Content = BackendNames(backendName), .Tag = backendName})
        Next

        Dim target = If(allowed.Contains(currentBackend, StringComparer.Ordinal), currentBackend, "Disabled")
        BackendCombo.SelectedValue = target
    End Function

    Private Async Function OnBackendChangedAsync() As Task
        If Loading Then Return
        Dim chosen = TryCast(BackendCombo.SelectedValue, String)
        If chosen Is Nothing Then Return
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync("display.Backend", chosen)
        End Function)
    End Function

    Private Async Function OnToggleAsync(user As Boolean, key As String, box As MyCheckBox) As Task
        If Not user OrElse Loading Then Return
        Dim desired = box.Checked
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.PatchAsync(key, desired)
            Catch
                box.SetChecked(Not desired, False)
                Throw
            End Try
        End Function)
    End Function

    ''' <summary>部署动作前先确认游戏没在运行，避免往被占用的目录写文件。</summary>
    Private Async Function RunActionAsync(actionId As String, label As String) As Task
        Dim status = Await Backend.CallAsync("game.getStatus")
        If DesktopRpc.Field(status, "running").ValueKind = JsonValueKind.True Then
            Hint($"游戏正在运行：请退出游戏后再{label}显示增强组件。", HintType.Red)
            Return
        End If
        Await Backend.RunAsync(Async Function()
            Await Backend.CallAsync("action.run", New With {.actionId = actionId})
            Await RefreshStatusAsync()
        End Function)
    End Function

    ''' <summary>刷新部署状态与三个按钮的可用性；状态文案与 WinUI3 的 <c>RefreshDisplayStatusAsync</c> 一致。</summary>
    Private Async Function RefreshStatusAsync() As Task
        Dim status = Await Backend.CallAsync("deployment.getStatus")
        Dim optiScaler = DesktopRpc.Field(status, "optiScaler")
        Dim state = DesktopRpc.ValueText(optiScaler, "state")

        StatusHint.Text = DesktopRpc.ValueText(optiScaler, "message")
        Select Case state
            Case "Installed"
                StatusHint.Theme = MyHint.Themes.Blue
            Case "Conflict"
                StatusHint.Theme = MyHint.Themes.Red
            Case "UpdateAvailable"
                StatusHint.Theme = MyHint.Themes.Yellow
            Case "NotInstalled"
                StatusHint.Theme = MyHint.Themes.Blue
            Case Else
                StatusHint.Theme = MyHint.Themes.Yellow
        End Select

        InstallButton.IsEnabled = DesktopRpc.Field(optiScaler, "canInstall").ValueKind = JsonValueKind.True
        UninstallButton.IsEnabled = DesktopRpc.Field(optiScaler, "canUninstall").ValueKind = JsonValueKind.True
        ApplyButton.IsEnabled = state = "Installed"
    End Function
End Class
