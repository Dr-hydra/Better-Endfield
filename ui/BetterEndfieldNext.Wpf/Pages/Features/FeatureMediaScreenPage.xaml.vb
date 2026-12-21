Imports System.Globalization
Imports System.Text.Json
Imports Microsoft.Win32

''' <summary>
''' 会客室媒体屏：把图片、轮播、视频或本地窗口投到会客室的大屏与小屏。
''' <para>
''' 分区层级与字段对齐 WinUI3 版 <c>Views/MediaScreenPage</c>。19 个配置键全部走
''' <c>config.patch</c>（前缀 <c>mod.MediaScreen.</c>），窗口列表走
''' <c>mediaScreen.listWindows</c>（Host 枚举可见顶层窗口并排除自己进程）。
''' </para>
''' </summary>
Partial Public Class FeatureMediaScreenPage
    Inherits Grid

    Private Const MaxDimension As Integer = 3840
    Private Const MaxPixels As Long = 3840L * 2160L
    Private Const MaxFps As Integer = 120

    Private Shared ReadOnly Resolutions As (Width As Integer, Height As Integer)() = {
        (1280, 720), (1920, 1080), (2560, 1440), (3840, 2160)}
    Private Shared ReadOnly FrameRates As Integer() = {30, 60, 90, 120}

    Private Shared ReadOnly Sources As (Name As String, Value As String)() = {
        ("图片", "image"), ("图片轮播", "slideshow"), ("视频文件", "video"), ("本地窗口", "window")}

    Private Shared ReadOnly FitModes As (Name As String, Value As String)() = {
        ("完整显示（保持比例，留黑边）", "fit"), ("裁剪填满（保持比例）", "crop"), ("拉伸填满", "stretch")}

    Private ReadOnly Backend As DesktopRpc
    Private WindowHandle As ULong
    Private WindowPid As UInteger
    Private Loading As Boolean

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        SourceCombo.SelectedValuePath = "Tag"
        DeskFitCombo.SelectedValuePath = "Tag"
        ResolutionCombo.SelectedValuePath = "Tag"
        FrameRateCombo.SelectedValuePath = "Tag"
        WindowCombo.SelectedValuePath = "Tag"
        For Each item In Sources
            SourceCombo.Items.Add(New MyComboBoxItem With {.Content = item.Name, .Tag = item.Value})
        Next
        For Each item In FitModes
            DeskFitCombo.Items.Add(New MyComboBoxItem With {.Content = item.Name, .Tag = item.Value})
        Next
        For index = 0 To Resolutions.Length - 1
            Dim size = Resolutions(index)
            Dim label = If(size.Height = 2160, "4K", $"{size.Height}p")
            ResolutionCombo.Items.Add(New MyComboBoxItem With {
                .Content = $"{label} · {size.Width} × {size.Height}", .Tag = index.ToString(CultureInfo.InvariantCulture)})
        Next
        ResolutionCombo.Items.Add(New MyComboBoxItem With {.Content = "自定义", .Tag = "custom"})
        For index = 0 To FrameRates.Length - 1
            FrameRateCombo.Items.Add(New MyComboBoxItem With {
                .Content = $"{FrameRates(index)} FPS", .Tag = index.ToString(CultureInfo.InvariantCulture)})
        Next
        FrameRateCombo.Items.Add(New MyComboBoxItem With {.Content = "自定义", .Tag = "custom"})

        BindToggle(EnabledToggle, "mod.MediaScreen.Enabled")
        BindToggle(WallScreenToggle, "mod.MediaScreen.WallScreenEnabled")
        BindToggle(DeskScreenToggle, "mod.MediaScreen.DeskScreenEnabled")
        BindToggle(AudioToggle, "mod.MediaScreen.AudioEnabled")
        BindToggle(PauseBgmToggle, "mod.MediaScreen.PauseWindowBgm")
        BindToggle(LoopToggle, "mod.MediaScreen.Loop")
        AddHandler SourceCombo.SelectionChanged, Async Sub(sender, e) Await OnSourceChangedAsync()
        AddHandler DeskFitCombo.SelectionChanged, Async Sub(sender, e) Await CommitComboAsync(DeskFitCombo, "mod.MediaScreen.DeskFitMode")
        AddHandler ResolutionCombo.SelectionChanged, Async Sub(sender, e) Await OnResolutionChangedAsync()
        AddHandler FrameRateCombo.SelectionChanged, Async Sub(sender, e) Await OnFrameRateChangedAsync()
        AddHandler WindowCombo.SelectionChanged, Async Sub(sender, e) Await OnWindowChangedAsync()
        BindNumber(IntervalBox, "mod.MediaScreen.SlideInterval", 1.0, 3600.0)
        BindNumber(GainBox, "mod.MediaScreen.Gain", 0.0, 2.0)
        BindNumber(WidthBox, "mod.MediaScreen.Width", 64.0, MaxDimension)
        BindNumber(HeightBox, "mod.MediaScreen.Height", 64.0, MaxDimension)
        BindNumber(FpsBox, "mod.MediaScreen.Fps", 1.0, MaxFps)
        BindText(PathBox, "mod.MediaScreen.SourcePath")
        BindText(ImagesBox, "mod.MediaScreen.ImagePaths")
        BindText(TargetBox, "mod.MediaScreen.TargetObject")
        BindHotkey(HotkeyBox, "mod.MediaScreen.Hotkey")
        BindHotkey(PauseHotkeyBox, "mod.MediaScreen.PauseHotkey")
        BindHotkey(ControlHotkeyBox, "mod.MediaScreen.ControlHotkey")
        AddHandler PickButton.Click, Async Sub(sender, e) Await PickFilesAsync()
        AddHandler RefreshButton.Click, Async Sub(sender, e) Await RefreshWindowsAsync()
    End Sub

    Private Sub BindToggle(box As MyCheckBox, key As String)
        AddHandler box.Change, Async Sub(sender, user) Await OnToggleAsync(user, key, box)
    End Sub

    Private Sub BindNumber(box As MyTextBox, key As String, minimum As Double, maximum As Double)
        AddHandler box.LostKeyboardFocus, Async Sub(sender, e) Await CommitNumberAsync(box, key, minimum, maximum)
    End Sub

    Private Sub BindText(box As MyTextBox, key As String)
        AddHandler box.LostKeyboardFocus, Async Sub(sender, e) Await CommitTextAsync(box, key)
    End Sub

    Private Sub BindHotkey(box As MyTextBox, key As String)
        AddHandler box.LostKeyboardFocus, Async Sub(sender, e) Await CommitHotkeyAsync(box, key)
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Dim snapshot = Await Backend.CallAsync("config.get")
            Dim media = DesktopRpc.Field(DesktopRpc.Field(snapshot, "mod"), "mediaScreen")
            EnabledToggle.SetChecked(IsTrue(media, "enabled"), False)
            WallScreenToggle.SetChecked(IsTrue(media, "wallScreenEnabled"), False)
            DeskScreenToggle.SetChecked(IsTrue(media, "deskScreenEnabled"), False)
            AudioToggle.SetChecked(IsTrue(media, "audioEnabled"), False)
            PauseBgmToggle.SetChecked(IsTrue(media, "pauseWindowBgm"), False)
            LoopToggle.SetChecked(IsTrue(media, "loop"), False)
            PathBox.Text = DesktopRpc.ValueText(media, "sourcePath")
            ImagesBox.Text = DesktopRpc.ValueText(media, "imagePaths").Replace("|"c, vbCrLf)
            TargetBox.Text = DesktopRpc.ValueText(media, "targetObject")
            IntervalBox.Text = NumberText(media, "slideInterval")
            GainBox.Text = NumberText(media, "gain")
            WidthBox.Text = DesktopRpc.ValueText(media, "width")
            HeightBox.Text = DesktopRpc.ValueText(media, "height")
            FpsBox.Text = DesktopRpc.ValueText(media, "fps")
            HotkeyBox.Text = DesktopRpc.ValueText(media, "hotkey")
            PauseHotkeyBox.Text = DesktopRpc.ValueText(media, "pauseHotkey")
            ControlHotkeyBox.Text = DesktopRpc.ValueText(media, "controlHotkey")

            Dim handle = DesktopRpc.Field(media, "windowHandle")
            WindowHandle = If(handle.ValueKind = JsonValueKind.Number, handle.GetUInt64(), 0UL)
            Dim pid = DesktopRpc.Field(media, "windowPid")
            WindowPid = If(pid.ValueKind = JsonValueKind.Number, pid.GetUInt32(), 0UI)

            SelectByTag(SourceCombo, DesktopRpc.ValueText(media, "source"))
            SelectByTag(DeskFitCombo, DesktopRpc.ValueText(media, "deskFitMode"))
            SyncResolutionCombo()
            SyncFrameRateCombo()
            Await RefreshWindowsAsync()
        Finally
            Loading = False
            SyncAvailability()
        End Try
    End Function

    Private Shared Function IsTrue(section As JsonElement, key As String) As Boolean
        Return DesktopRpc.Field(section, key).ValueKind = JsonValueKind.True
    End Function

    Private Shared Function NumberText(section As JsonElement, key As String) As String
        Dim value = DesktopRpc.Field(section, key)
        If value.ValueKind <> JsonValueKind.Number Then Return ""
        Return value.GetDouble().ToString("0.###", CultureInfo.InvariantCulture)
    End Function

    Private Shared Sub SelectByTag(combo As MyComboBox, tag As String)
        Dim match = combo.Items.Cast(Of MyComboBoxItem)().FirstOrDefault(Function(item) Equals(item.Tag, tag))
        If match IsNot Nothing Then combo.SelectedValue = tag
    End Sub

    ''' <summary>按当前宽高选预设；不匹配任何预设时落到「自定义」。</summary>
    Private Sub SyncResolutionCombo()
        Dim width As Integer, height As Integer
        If Not Integer.TryParse(WidthBox.Text, width) OrElse Not Integer.TryParse(HeightBox.Text, height) Then Return
        Dim index = Array.FindIndex(Resolutions, Function(size) size.Width = width AndAlso size.Height = height)
        ResolutionCombo.SelectedValue = If(index >= 0, index.ToString(CultureInfo.InvariantCulture), "custom")
    End Sub

    Private Sub SyncFrameRateCombo()
        Dim fps As Integer
        If Not Integer.TryParse(FpsBox.Text, fps) Then Return
        Dim index = Array.IndexOf(FrameRates, fps)
        FrameRateCombo.SelectedValue = If(index >= 0, index.ToString(CultureInfo.InvariantCulture), "custom")
    End Sub

    ''' <summary>字段可用性与显隐对齐 WinUI3 的 <c>Availability</c>。</summary>
    Private Sub SyncAvailability()
        Dim source = TryCast(SourceCombo.SelectedValue, String)
        If source Is Nothing Then source = "image"
        DeskFitCombo.IsEnabled = DeskScreenToggle.Checked
        PathPanel.Visibility = If(source = "image" OrElse source = "video", Visibility.Visible, Visibility.Collapsed)
        ImagesPanel.Visibility = If(source = "slideshow", Visibility.Visible, Visibility.Collapsed)
        IntervalRow.Visibility = If(source = "slideshow", Visibility.Visible, Visibility.Collapsed)
        WindowPanel.Visibility = If(source = "window", Visibility.Visible, Visibility.Collapsed)
        AudioToggle.Visibility = If(source = "video", Visibility.Visible, Visibility.Collapsed)
        GainRow.Visibility = If(source = "video", Visibility.Visible, Visibility.Collapsed)
        PauseHotkeyRow.Visibility = If(source = "video", Visibility.Visible, Visibility.Collapsed)
        ControlHotkeyRow.Visibility = If(source = "window", Visibility.Visible, Visibility.Collapsed)
        FrameRateRow.Visibility = If(source = "window", Visibility.Visible, Visibility.Collapsed)
        CustomResolutionPanel.Visibility = If(
            TryCast(ResolutionCombo.SelectedValue, String) = "custom", Visibility.Visible, Visibility.Collapsed)
        FpsRow.Visibility = If(source = "window" AndAlso
            TryCast(FrameRateCombo.SelectedValue, String) = "custom", Visibility.Visible, Visibility.Collapsed)
    End Sub

    Private Async Function OnResolutionChangedAsync() As Task
        SyncAvailability()
        If Loading Then Return
        Dim tag = TryCast(ResolutionCombo.SelectedValue, String)
        Dim index As Integer
        If tag Is Nothing OrElse Not Integer.TryParse(tag, index) OrElse index >= Resolutions.Length Then Return
        WidthBox.Text = Resolutions(index).Width.ToString(CultureInfo.InvariantCulture)
        HeightBox.Text = Resolutions(index).Height.ToString(CultureInfo.InvariantCulture)
        Await CommitResolutionAsync()
    End Function

    Private Async Function OnFrameRateChangedAsync() As Task
        SyncAvailability()
        If Loading Then Return
        Dim tag = TryCast(FrameRateCombo.SelectedValue, String)
        Dim index As Integer
        If tag Is Nothing OrElse Not Integer.TryParse(tag, index) OrElse index >= FrameRates.Length Then Return
        FpsBox.Text = FrameRates(index).ToString(CultureInfo.InvariantCulture)
        Await CommitNumberAsync(FpsBox, "mod.MediaScreen.Fps", 1.0, MaxFps)
    End Function

    ''' <summary>分辨率与帧率各自独立提交，但像素总数超 4K 时整体拒绝（对齐 WinUI3 的 ReadConfiguration 校验）。</summary>
    Private Async Function CommitResolutionAsync() As Task
        Dim width As Integer, height As Integer
        If Not Integer.TryParse(WidthBox.Text, width) OrElse Not Integer.TryParse(HeightBox.Text, height) Then Return
        If CLng(width) * height > MaxPixels Then
            Hint("分辨率超过 4K 像素上限。", HintType.Red)
            Await ReloadSafelyAsync()
            Return
        End If
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync("mod.MediaScreen.Width", width)
            Await Backend.PatchAsync("mod.MediaScreen.Height", height)
        End Function)
    End Function

    Private Async Function OnSourceChangedAsync() As Task
        SyncAvailability()
        If Loading Then Return
        Dim source = TryCast(SourceCombo.SelectedValue, String)
        If source Is Nothing Then Return
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync("mod.MediaScreen.Source", source)
        End Function)
    End Function

    Private Async Function CommitComboAsync(combo As MyComboBox, key As String) As Task
        If Loading Then Return
        Dim value = TryCast(combo.SelectedValue, String)
        If value Is Nothing Then Return
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync(key, value)
        End Function)
    End Function

    Private Async Function OnWindowChangedAsync() As Task
        If Loading Then Return
        Dim selected = TryCast(WindowCombo.SelectedItem, MyComboBoxItem)
        If selected Is Nothing Then Return
        Dim handle = CULng(selected.Tag)
        '列表项只留标题与句柄，pid 要从 Host 侧重新查一次才能写回配置。
        Dim result = Await Backend.CallAsync("mediaScreen.listWindows")
        Dim entry = DesktopRpc.Items(result, "windows").FirstOrDefault(
            Function(window) DesktopRpc.Field(window, "handle").GetUInt64() = handle)
        If entry.ValueKind <> JsonValueKind.Object Then Return
        WindowHandle = handle
        WindowPid = DesktopRpc.Field(entry, "pid").GetUInt32()
        Await CommitWindowAsync()
    End Function

    Private Async Function CommitWindowAsync() As Task
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync("mod.MediaScreen.WindowHandle", WindowHandle)
            Await Backend.PatchAsync("mod.MediaScreen.WindowPid", WindowPid)
        End Function)
    End Function

    ''' <summary>窗口列表来自 Host 的枚举；已保存的句柄若还在列表里就自动选中。</summary>
    Private Async Function RefreshWindowsAsync() As Task
        Dim result = Await Backend.CallAsync("mediaScreen.listWindows")
        Dim wasLoading = Loading
        Loading = True
        Try
            WindowCombo.Items.Clear()
            Dim match As MyComboBoxItem = Nothing
            For Each window In DesktopRpc.Items(result, "windows")
                Dim handle = DesktopRpc.Field(window, "handle").GetUInt64()
                Dim item As New MyComboBoxItem With {
                    .Content = DesktopRpc.ValueText(window, "title"),
                    .Tag = handle
                }
                WindowCombo.Items.Add(item)
                If WindowHandle <> 0UL AndAlso handle = WindowHandle Then match = item
            Next
            If match IsNot Nothing Then WindowCombo.SelectedItem = match
        Finally
            Loading = wasLoading
        End Try
    End Function

    Private Async Function PickFilesAsync() As Task
        Dim source = TryCast(SourceCombo.SelectedValue, String)
        Dim filter = If(source = "video", "视频 (*.mp4)|*.mp4", "图片 (*.png;*.jpg;*.jpeg)|*.png;*.jpg;*.jpeg")
        Dim picker As New OpenFileDialog With {.Filter = filter, .Multiselect = source = "slideshow"}
        If Not picker.ShowDialog().GetValueOrDefault() Then Return
        If source = "slideshow" Then
            ImagesBox.Text = String.Join(vbCrLf, picker.FileNames)
            Await CommitTextAsync(ImagesBox, "mod.MediaScreen.ImagePaths")
        Else
            PathBox.Text = picker.FileName
            Await CommitTextAsync(PathBox, "mod.MediaScreen.SourcePath")
        End If
    End Function

    Private Async Function OnToggleAsync(user As Boolean, key As String, box As MyCheckBox) As Task
        SyncAvailability()
        If Not user OrElse Loading Then Return
        Dim desired = box.Checked
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.PatchAsync(key, desired)
            Catch
                box.SetChecked(Not desired, False)
                SyncAvailability()
                Throw
            End Try
        End Function)
    End Function

    ''' <summary>轮播图片在后端是 <c>|</c> 分隔的单行字符串，界面按行编辑。</summary>
    Private Async Function CommitTextAsync(box As MyTextBox, key As String) As Task
        If Loading Then Return
        Dim value = box.Text.Trim()
        If key = "mod.MediaScreen.ImagePaths" Then
            value = String.Join("|"c, value.Split({vbCr, vbLf}, StringSplitOptions.RemoveEmptyEntries Or StringSplitOptions.TrimEntries))
        End If
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync(key, value)
        End Function)
    End Function

    Private Async Function CommitNumberAsync(box As MyTextBox, key As String, minimum As Double, maximum As Double) As Task
        If Loading Then Return
        Dim parsed As Double
        If Not Double.TryParse(box.Text.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, parsed) OrElse
           parsed < minimum OrElse parsed > maximum Then
            Hint($"请输入 {minimum} 到 {maximum} 之间的数值。", HintType.Red)
            Await ReloadSafelyAsync()
            Return
        End If
        box.Text = parsed.ToString("0.###", CultureInfo.InvariantCulture)
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync(key, parsed)
        End Function)
    End Function

    ''' <summary>三个快捷键都不能重复（对齐 WinUI3 的 ReadConfiguration 校验）。</summary>
    Private Async Function CommitHotkeyAsync(box As MyTextBox, key As String) As Task
        If Loading Then Return
        Dim normalized As String = ""
        If Not TryNormalizeHotkey(box.Text, normalized) Then
            Hint("快捷键无效。", HintType.Red)
            Await ReloadSafelyAsync()
            Return
        End If
        Dim bindings = {HotkeyBox, PauseHotkeyBox, ControlHotkeyBox}.
            Where(Function(other) Not ReferenceEquals(other, box)).
            Select(Function(other) other.Text.Trim().ToUpperInvariant()).
            Where(Function(text) text.Length > 0 AndAlso text <> "NONE").ToList()
        If normalized <> "NONE" AndAlso bindings.Contains(normalized) Then
            Hint("媒体屏快捷键不能重复。", HintType.Red)
            Await ReloadSafelyAsync()
            Return
        End If
        box.Text = normalized
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync(key, normalized)
        End Function)
    End Function

    ''' <summary>与 <c>HotkeyService.TryNormalize</c> 同一套规则。</summary>
    Private Shared Function TryNormalizeHotkey(value As String, ByRef normalized As String) As Boolean
        normalized = If(value, "").Trim().Replace(" ", "").ToUpperInvariant()
        If normalized = "+" Then normalized = "PLUS"
        If normalized.EndsWith("++", StringComparison.Ordinal) Then normalized = normalized.Substring(0, normalized.Length - 1) & "PLUS"
        If normalized = "NONE" OrElse normalized = "OFF" OrElse normalized = "DISABLED" Then
            normalized = "NONE"
            Return True
        End If
        Dim parts = normalized.Split("+"c, StringSplitOptions.RemoveEmptyEntries)
        If parts.Length = 0 Then Return False
        For index = 0 To parts.Length - 2
            If parts(index) <> "CTRL" AndAlso parts(index) <> "ALT" AndAlso parts(index) <> "SHIFT" AndAlso parts(index) <> "WIN" Then Return False
        Next
        Dim key = parts(parts.Length - 1)
        If key = "\" OrElse key = "、" OrElse key = "OEM_5" Then key = "BACKSLASH"
        If key = "MINUS" OrElse key = "OEM_MINUS" Then key = "-"
        If key = "OEMPLUS" OrElse key = "OEM_PLUS" OrElse key = "=" Then key = "PLUS"
        If key = "NUMPAD_MINUS" OrElse key = "NUMPADSUBTRACT" Then key = "SUBTRACT"
        If key = "NUMPAD_PLUS" OrElse key = "NUMPADADD" Then key = "ADD"
        parts(parts.Length - 1) = key
        normalized = String.Join("+", parts)
        If key.Length = 1 AndAlso (Char.IsAsciiLetterOrDigit(key(0)) OrElse key = "-") Then Return True
        Select Case key
            Case "ENTER", "NUMPAD_ENTER", "SPACE", "TAB", "ESC", "BACKSLASH", "PLUS", "ADD",
                 "SUBTRACT", "MULTIPLY", "DIVIDE", "DECIMAL", "UP", "DOWN", "LEFT", "RIGHT"
                Return True
        End Select
        If key.StartsWith("NUMPAD", StringComparison.Ordinal) AndAlso key.Length = 7 AndAlso
           key(key.Length - 1) >= "0"c AndAlso key(key.Length - 1) <= "9"c Then Return True
        Dim number As Integer
        Return key.StartsWith("F"c) AndAlso Integer.TryParse(key.Substring(1), number) AndAlso number >= 1 AndAlso number <= 24
    End Function

    ''' <summary>校验失败后回读后端值；RPC 未连接时静默跳过，不抛未捕获异常。</summary>
    Private Async Function ReloadSafelyAsync() As Task
        If Not Backend.Connected Then Return
        Await Backend.RunAsync(AddressOf LoadAsync)
    End Function

End Class
