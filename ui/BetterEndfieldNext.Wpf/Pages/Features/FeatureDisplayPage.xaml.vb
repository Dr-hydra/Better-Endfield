Imports System.Text.Json
Imports BetterEndfieldNext.Core.Services
Imports Microsoft.Win32

Partial Public Class FeatureDisplayPage
    Inherits Grid

    Private ReadOnly Backend As DesktopRpc
    Private Snapshot As DisplayFilesState
    Private Shared ReadOnly AutoOptions As String() = {"auto", "true", "false"}
    Private Shared ReadOnly GpuKeys As String() = {"Spoofing.SpoofedGPUName", "Spoofing.SpoofedVendorId", "Spoofing.SpoofedDeviceId"}
    Private Shared ReadOnly Profiles As String()() = {
        New String() {"auto", "auto", "auto"},
        New String() {"NVIDIA GeForce RTX 4090", "0x10de", "0x2684"},
        New String() {"AMD Radeon RX 9070 XT", "0x1002", "0x7550"},
        New String() {"Intel(R) Arc(TM) B580 Graphics", "0x8086", "0xE20B"}}

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        AddHandler RefreshButton.Click, Async Sub() Await LoadAsync()
        AddHandler FolderButton.Click, Sub() BeActions.OpenExternal(Snapshot.Directory)
        AddHandler OptBar.RenameRequested, AddressOf RenameFile
        AddHandler ShadeBar.RenameRequested, AddressOf RenameFile
    End Sub

    Friend Async Function LoadAsync() As Task
        Await Backend.RunAsync(Async Function()
            ShowFiles(Await Backend.CallAsync("display.files"))
        End Function, Me)
    End Function

    Private Async Sub RenameFile(component As String, source As String, target As String)
        Await Backend.RunAsync(Async Function()
            Try
                Dim result = Await Backend.CallAsync("display.rename",
                    New With {.directory = Snapshot.Directory, .component = component, .from = source, .to = target})
                ShowFiles(result, component, target)
                Return
            Catch ex As Exception
                Hint(TrSource(ex.Message), HintType.Red)
            End Try
            ShowFiles(Await Backend.CallAsync("display.files"))
        End Function, Me)
    End Sub

    Private Sub ShowFiles(result As JsonElement, Optional component As String = Nothing, Optional preferred As String = Nothing)
        Snapshot = result.Deserialize(Of DisplayFilesState)(DesktopRpc.JsonOptions)
        FolderButton.IsEnabled = Snapshot.Directory <> ""
        FolderText.Text = If(Snapshot.Directory <> "", Snapshot.Directory, TrSource("请先在设置中选择 Endfield.exe。"))
        FolderText.ToolTip = FolderText.Text
        OptBar.ShowState(Snapshot, True, If(component = "OptiScaler", preferred, Nothing))
        ShadeBar.ShowState(Snapshot, False, If(component = "ReShade", preferred, Nothing))
        For Each panel As Panel In New Panel() {Upscalers, FrameGen, GpuOptions, OptOptions, PresetPanel, ShadeOptions}
            panel.Children.Clear()
        Next
        OptSettings.Visibility = SettingsVisibility(Snapshot.OptiScaler)
        ShadeSettings.Visibility = SettingsVisibility(Snapshot.ReShade)
        If OptSettings.Visibility = Visibility.Visible Then BuildOptiScaler(Snapshot.OptiScaler)
        If ShadeSettings.Visibility = Visibility.Visible Then BuildReShade(Snapshot.ReShade)
    End Sub

    Private Shared Function SettingsVisibility(state As DisplayComponentState) As Visibility
        Return If(state.Error Is Nothing AndAlso (state.HasIni OrElse state.Files.Length > 0), Visibility.Visible, Visibility.Collapsed)
    End Function

    Private Async Function SaveAsync(state As DisplayComponentState, keys As String(), values As String()) As Task(Of Boolean)
        Dim opt = state Is Snapshot.OptiScaler
        If Not opt AndAlso state IsNot Snapshot.ReShade Then Return False
        Dim changes = keys.Select(Function(key, i) New With {
            .key = key, .value = values(i), .previous = state.Settings.GetValueOrDefault(key)}).ToArray()
        Try
            Await Backend.CallAsync("display.setOptions", New With {
                .directory = Snapshot.Directory, .component = If(opt, "OptiScaler", "ReShade"), .changes = changes})
            For Each change In changes
                state.Settings(change.key) = change.value
            Next
            If Not state.HasIni Then Await LoadAsync()
            Return True
        Catch ex As Exception
            Hint(TrSource(ex.Message), HintType.Red)
            Return False
        End Try
    End Function

    Private Shared Sub AddField(panel As Panel, label As String, control As FrameworkElement, key As String)
        Dim stack As New StackPanel With {.Margin = New Thickness(5, 10, 5, 0)}
        Dim caption = TrSource(label)
        stack.Children.Add(New TextBlock With {.Text = caption, .Margin = New Thickness(0, 0, 0, 5),
                                                 .ToolTip = key, .TextWrapping = TextWrapping.Wrap})
        Automation.AutomationProperties.SetName(control, caption)
        control.HorizontalAlignment = HorizontalAlignment.Stretch
        control.Height = 32
        control.MinWidth = 0
        stack.Children.Add(control)
        panel.Children.Add(stack)
    End Sub

    Private Shared Function OptionLabel(value As String) As String
        Select Case value
            Case "auto" : Return TrSource("自动")
            Case "true" : Return TrSource("开启")
            Case "false" : Return TrSource("关闭")
            Case "nofg" : Return TrSource("无")
            Case "ffx", "ffx_12" : Return "FSR 3.1 / 4" & If(value.EndsWith("_12"), " (DX12)", "")
            Case "fsr31_12" : Return "FSR 3.1 / 4 (DX12)"
            Case "fsr31" : Return "FSR 3.1"
            Case "fsr22" : Return "FSR 2.2"
            Case "fsr21" : Return "FSR 2.1"
            Case "fsr21_12" : Return "FSR 2.1 (DX12)"
            Case "fsr22_12" : Return "FSR 2.2 (DX12)"
            Case "xess" : Return "XeSS"
            Case "xess_12" : Return "XeSS (DX12)"
            Case "dlss" : Return "DLSS"
            Case "dlssg" : Return "DLSS-G"
            Case "fsrfg" : Return "FSR FG"
            Case "xefg" : Return "XeSS FG"
            Case "nvngxfg" : Return "NVNGX FG"
            Case "upscaler" : Return TrSource("超分输入")
            Case Else : Return value
        End Select
    End Function

    Private Sub AddOption(panel As Panel, label As String, key As String, choices As String())
        Dim state = Snapshot.OptiScaler
        Dim current = state.Settings.GetValueOrDefault(key, "auto")
        Dim combo As New MyComboBox With {.SelectedValuePath = "Tag"}
        For Each choice In choices
            Dim text = OptionLabel(choice)
            If key = "Upscalers.Dx12Upscaler" AndAlso choice = "fsr31" Then text = "FSR 3.1 / 4"
            If key = "Upscalers.VulkanUpscaler" AndAlso choice = "ffx" Then text = "FSR 3.1"
            DisplayComponentBar.AddChoice(combo, text, choice)
        Next
        Dim index = Array.FindIndex(choices, Function(item) item.Equals(current, StringComparison.OrdinalIgnoreCase))
        If index < 0 Then
            DisplayComponentBar.AddChoice(combo, current, current)
            index = choices.Length
        End If
        combo.SelectedIndex = index
        AddField(panel, label, combo, key)
        BindOptions(combo, {key}, Function() {CStr(combo.SelectedValue)})
    End Sub

    Private Sub BindOptions(combo As MyComboBox, keys As String(), selected As Func(Of String()))
        Dim state = Snapshot.OptiScaler
        Dim previous = combo.SelectedIndex
        AddHandler combo.SelectionChanged, Async Sub()
            If Not combo.IsEnabled OrElse previous = combo.SelectedIndex OrElse combo.SelectedIndex < 0 Then Return
            Dim values = selected()
            If values Is Nothing Then
                combo.SelectedIndex = previous
                Return
            End If
            combo.IsEnabled = False
            If Await SaveAsync(state, keys, values) Then
                previous = combo.SelectedIndex
            Else
                combo.SelectedIndex = previous
            End If
            combo.IsEnabled = True
        End Sub
    End Sub

    Private Sub BuildOptiScaler(state As DisplayComponentState)
        Dim ffx = If(state.UsesFfx, "ffx", "fsr31")
        AddOption(Upscalers, "DX11 超分", "Upscalers.Dx11Upscaler", {"auto", "dlss", "fsr22", "fsr31", ffx & "_12", "xess", "xess_12", "fsr21_12", "fsr22_12"})
        AddOption(Upscalers, "DX12 超分", "Upscalers.Dx12Upscaler", {"auto", "dlss", ffx, "xess", "fsr21", "fsr22"})
        AddOption(Upscalers, "Vulkan 超分", "Upscalers.VulkanUpscaler", {"auto", "dlss", "fsr21", "fsr22", ffx, ffx & "_12", "xess", "fsr21_12"})
        AddOption(FrameGen, "帧生成", "FrameGen.Enabled", AutoOptions)
        AddOption(FrameGen, "帧生成输入", "FrameGen.FGInput", {"auto", "nofg", "dlssg", "nvngxfg", "fsrfg", "upscaler"})
        AddOption(FrameGen, "帧生成输出", "FrameGen.FGOutput", {"auto", "nofg", "dlssg", "fsrfg", "xefg"})

        Dim current = GpuKeys.Select(Function(key) state.Settings.GetValueOrDefault(key, "auto")).ToArray()
        Dim combo As New MyComboBox()
        For Each profile In Profiles
            DisplayComponentBar.AddChoice(combo, OptionLabel(profile(0)), profile(0))
        Next
        Dim index = Array.FindIndex(Profiles, Function(profile) profile.SequenceEqual(current, StringComparer.OrdinalIgnoreCase))
        If index < 0 Then
            DisplayComponentBar.AddChoice(combo, TrSource("自定义") & " · " & String.Join(" / ", current), "custom")
            index = Profiles.Length
        End If
        combo.SelectedIndex = index
        AddField(GpuOptions, "模拟显卡型号", combo, String.Join(", ", GpuKeys))
        BindOptions(combo, GpuKeys, Function() If(combo.SelectedIndex < Profiles.Length, Profiles(combo.SelectedIndex), current))
        AddOption(GpuOptions, "DXGI 显卡欺骗", "Spoofing.Dxgi", AutoOptions)
        AddOption(GpuOptions, "Vulkan 显卡欺骗", "Spoofing.Vulkan", AutoOptions)
        AddOption(GpuOptions, "Streamline 显卡欺骗", "Spoofing.StreamlineSpoofing", AutoOptions)
        AddOption(OptOptions, "DLSS 输入", "Inputs.EnableDlssInputs", AutoOptions)
        AddOption(OptOptions, "加载 ReShade", "Plugins.LoadReshade", AutoOptions)
        AddOption(OptOptions, "显示面板", "Menu.OverlayMenu", AutoOptions)
        AddHotkey(OptOptions, state, "面板快捷键", "Menu.ShortcutKey", "0x2D")
        AddOption(OptOptions, "显示帧率", "Menu.ShowFps", AutoOptions)
        AddOption(OptOptions, "写入日志", "Log.LogToFile", AutoOptions)
    End Sub

    Private Sub BuildReShade(state As DisplayComponentState)
        AddPreset(state, "当前预设", "GENERAL.PresetPath")
        AddPreset(state, "启动预设", "GENERAL.StartupPresetPath")
        AddHotkey(ShadeOptions, state, "面板快捷键", "INPUT.KeyOverlay", "36,0,0,0")
        AddHotkey(ShadeOptions, state, "切换效果快捷键", "INPUT.KeyEffects", "0,0,0,0")
        AddSwitch(state, "性能模式", "GENERAL.PerformanceMode")
        AddSwitch(state, "跳过未启用的效果", "GENERAL.SkipLoadingDisabledEffects")
        AddSwitch(state, "显示帧率", "OVERLAY.ShowFPS")
        AddSwitch(state, "显示帧时间", "OVERLAY.ShowFrameTime")
    End Sub

    Private Sub AddSwitch(state As DisplayComponentState, label As String, key As String)
        Dim box As New MyCheckBox With {.Text = TrSource(label), .Margin = New Thickness(5, 10, 5, 0), .ToolTip = key}
        Dim value = state.Settings.GetValueOrDefault(key, "0")
        box.SetChecked(value = "1" OrElse value.Equals("true", StringComparison.OrdinalIgnoreCase), False)
        AddHandler box.Change, Async Sub(sender, user)
            If Not user Then Return
            box.IsEnabled = False
            If Not Await SaveAsync(state, {key}, {If(box.Checked, "1", "0")}) Then box.SetChecked(Not box.Checked, False)
            box.IsEnabled = True
        End Sub
        ShadeOptions.Children.Add(box)
    End Sub

    Private Sub AddPreset(state As DisplayComponentState, label As String, key As String)
        Dim row As New DockPanel With {.Margin = New Thickness(0, 10, 0, 0)}
        Dim title As New TextBlock With {.Text = TrSource(label), .Width = 110, .VerticalAlignment = VerticalAlignment.Center, .ToolTip = key}
        row.Children.Add(title)
        Dim browse As New Button With {.Content = TrSource("浏览"), .Padding = New Thickness(14, 0, 14, 0), .Margin = New Thickness(8, 0, 0, 0)}
        browse.SetResourceReference(StyleProperty, "UiActionButton")
        DockPanel.SetDock(browse, Dock.Right)
        row.Children.Add(browse)
        Dim box As New MyTextBox With {.Height = 32, .MaxLength = 0, .Text = state.Settings.GetValueOrDefault(key, "")}
        row.Children.Add(box)
        PresetPanel.Children.Add(row)
        Dim commit As Func(Of Task) = Async Function()
            Dim previous = state.Settings.GetValueOrDefault(key, "")
            Dim path = box.Text.Trim()
            If path = previous Then Return
            box.IsReadOnly = True
            If Not Await SaveAsync(state, {key}, {path}) Then box.Text = previous
            box.IsReadOnly = False
        End Function
        AddHandler box.LostKeyboardFocus, Async Sub() Await commit()
        AddHandler box.PreviewKeyDown, Async Sub(sender, e)
            If e.Key <> Input.Key.Enter Then Return
            e.Handled = True
            Await commit()
        End Sub
        AddHandler browse.Click, Async Sub()
            Dim picker As New OpenFileDialog With {.InitialDirectory = Snapshot.Directory, .Filter = Tr("Display.Filter")}
            If Not picker.ShowDialog().GetValueOrDefault() Then Return
            box.Text = picker.FileName
            Await commit()
        End Sub
    End Sub

    Private Sub AddHotkey(panel As Panel, state As DisplayComponentState, label As String, key As String, fallback As String)
        Dim opt = state Is Snapshot.OptiScaler
        Dim box As New MyHotkeyBox With {.CaptureVirtualKey = True}
        Dim raw = state.Settings.GetValueOrDefault(key, "auto")
        box.Hotkey = DecodeKey(If(raw.Equals("auto", StringComparison.OrdinalIgnoreCase), fallback, raw))
        If opt Then box.ToolTip = TrSource("OptiScaler 仅支持单键，Backspace / Delete 清空。")
        AddHandler box.HotkeyCaptured, Async Sub(name)
            If (opt AndAlso name.Contains("+")) OrElse name.Contains("WIN+") Then
                Hint(TrSource(If(opt, "OptiScaler 仅支持单键，Backspace / Delete 清空。", "ReShade 不支持 Win 组合键。")), HintType.Red)
                Return
            End If
            Dim parts = name.Split("+"c)
            Dim vk = If(name = "NONE", 0, box.CapturedKeyCode)
            If vk = 0 AndAlso name <> "NONE" Then Return
            Dim value = If(opt, If(vk = 0, "-1", $"0x{vk:X2}"),
                           $"{vk},{If(parts.Contains("CTRL"), 1, 0)},{If(parts.Contains("SHIFT"), 1, 0)},{If(parts.Contains("ALT"), 1, 0)}")
            box.IsEnabled = False
            If Await SaveAsync(state, {key}, {value}) Then box.Hotkey = name
            box.IsEnabled = True
        End Sub
        AddField(panel, label, box, key)
    End Sub

    Private Shared Function DecodeKey(raw As String) As String
        Dim parts = raw.Split(","c, StringSplitOptions.TrimEntries)
        Dim vk As Integer
        If parts(0).StartsWith("0x", StringComparison.OrdinalIgnoreCase) Then
            If Not Integer.TryParse(parts(0).Substring(2), Globalization.NumberStyles.HexNumber, Nothing, vk) Then Return raw
        ElseIf Not Integer.TryParse(parts(0), vk) Then
            Return raw
        End If
        If vk <= 0 Then Return "NONE"
        If vk > 254 Then Return raw
        Dim prefix = ""
        If parts.ElementAtOrDefault(1) = "1" Then prefix &= "CTRL+"
        If parts.ElementAtOrDefault(3) = "1" Then prefix &= "ALT+"
        If parts.ElementAtOrDefault(2) = "1" Then prefix &= "SHIFT+"
        Return prefix & MyHotkeyBox.VirtualKeyName(vk)
    End Function
End Class
