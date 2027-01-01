Imports System.Globalization
Imports System.Text.Json
Imports Microsoft.Win32

Partial Public Class FeatureMediaScreenPage
    Inherits Grid

    Private Const MaxDimension As Integer = 3840
    Private Const MaxPixels As Long = 3840L * 2160L
    Private Const MaxFps As Integer = 120
    Private Const DefaultTarget As String = "ReceptionRoomImagePoster"

    Private Shared ReadOnly Resolutions As (Width As Integer, Height As Integer)() = {
        (1280, 720), (1920, 1080), (2560, 1440), (3840, 2160)}
    Private Shared ReadOnly FrameRates As Integer() = {30, 60, 90, 120}
    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly Volume As New BeSlider(0, 200, 1, 1, "ratio-percent")
    Private WindowHandle As ULong
    Private WindowPid As UInteger
    Private Loading As Boolean
    Private RefreshingWindows As Boolean

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        GainHost.Children.Add(Volume)
        For Each item In {("图片", "image"), ("图片轮播", "slideshow"), ("视频文件", "video"), ("本地窗口", "window")}
            AddChoice(SourceCombo, TrSource(item.Item1), item.Item2)
        Next
        For Each item In {("完整显示（保持比例，留黑边）", "fit"), ("裁剪填满（保持比例）", "crop"), ("拉伸填满", "stretch")}
            AddChoice(DeskFitCombo, TrSource(item.Item1), item.Item2)
        Next
        For Each size In Resolutions
            Dim label = If(size.Height = 2160, "4K", $"{size.Height}p")
            AddChoice(ResolutionCombo, $"{label} · {size.Width} × {size.Height}", size)
        Next
        AddChoice(ResolutionCombo, TrSource("自定义"), Nothing)
        For Each rate As Integer In FrameRates
            AddChoice(FrameRateCombo, $"{rate} FPS", rate)
        Next
        AddChoice(FrameRateCombo, TrSource("自定义"), Nothing)

        BindToggle(EnabledToggle, "Enabled")
        BindToggle(WallScreenToggle, "WallScreenEnabled")
        BindToggle(DeskScreenToggle, "DeskScreenEnabled")
        BindToggle(AudioToggle, "AudioEnabled")
        BindToggle(PauseBgmToggle, "PauseWindowBgm")
        BindToggle(LoopToggle, "Loop")
        BindHotkey(HotkeyBox, "Hotkey", "启停快捷键")
        BindHotkey(PauseHotkeyBox, "PauseHotkey", "暂停 / 继续视频")
        BindHotkey(ControlHotkeyBox, "ControlHotkey", "窗口操控快捷键")
        BindText(PathBox, "SourcePath")
        BindText(ImagesBox, "ImagePaths")
        BindText(TargetBox, "TargetObject")
        AddHandler SourceCombo.SelectionChanged, Async Sub()
            SyncAvailability()
            If Loading OrElse SourceCombo.SelectedItem Is Nothing Then Return
            If Await SaveAsync("Source", SourceCombo.SelectedValue) AndAlso IsSource("window") Then Await RefreshWindowsAsync()
        End Sub
        AddHandler DeskFitCombo.SelectionChanged, Async Sub()
            If Not Loading AndAlso DeskFitCombo.SelectedItem IsNot Nothing Then Await SaveAsync("DeskFitMode", DeskFitCombo.SelectedValue)
        End Sub
        AddHandler WindowCombo.SelectionChanged, Async Sub() Await SelectWindowAsync()
        AddHandler RefreshButton.Click, Async Sub() Await RefreshWindowsAsync()
        AddHandler PickButton.Click, Async Sub() Await PickFilesAsync()
        AddHandler Volume.ValueCommitted, Async Sub(value)
            Volume.Accept()
            Await SaveAsync("Gain", value)
        End Sub
        AddHandler IntervalBox.LostKeyboardFocus, Async Sub() Await CommitIntervalAsync()
        AddHandler ResolutionCombo.SelectionChanged, Async Sub()
            SyncAvailability()
            Dim index = ResolutionCombo.SelectedIndex
            If Loading OrElse index < 0 OrElse index >= Resolutions.Length Then Return
            WidthBox.Text = Resolutions(index).Width.ToString()
            HeightBox.Text = Resolutions(index).Height.ToString()
            Await CommitResolutionAsync()
        End Sub
        AddHandler CustomResolutionPanel.LostKeyboardFocus, Async Sub()
            If Not CustomResolutionPanel.IsKeyboardFocusWithin Then Await CommitResolutionAsync()
        End Sub
        AddHandler FrameRateCombo.SelectionChanged, Async Sub()
            SyncAvailability()
            Dim index = FrameRateCombo.SelectedIndex
            If Loading OrElse index < 0 OrElse index >= FrameRates.Length Then Return
            FpsBox.Text = FrameRates(index).ToString()
            Await CommitFpsAsync()
        End Sub
        AddHandler FpsBox.LostKeyboardFocus, Async Sub() Await CommitFpsAsync()
    End Sub

    Private Shared Function AddChoice(combo As MyComboBox, label As String, value As Object) As MyComboBoxItem
        Dim item As New MyComboBoxItem With {.Content = label, .Tag = value, .ToolTip = label}
        item.SetResourceReference(StyleProperty, "MyComboBoxItem")
        combo.Items.Add(item)
        Return item
    End Function

    Private Sub BindToggle(box As MyCheckBox, field As String)
        AddHandler box.Change, Async Sub(sender, user)
            If user AndAlso Not Loading Then Await SaveAsync(field, box.Checked)
        End Sub
    End Sub

    Private Sub BindHotkey(box As MyHotkeyBox, field As String, label As String)
        Automation.AutomationProperties.SetName(box, TrSource(label))
        AddHandler box.HotkeyCaptured, Async Sub(value)
            If Loading Then Return
            ' 视频暂停和窗口操控不会同时生效。只检查当前模式下实际使用的按键。
            Dim secondary As MyHotkeyBox = If(IsSource("video"), PauseHotkeyBox, If(IsSource("window"), ControlHotkeyBox, Nothing))
            Dim other = If(box Is HotkeyBox, secondary, If(box Is secondary, HotkeyBox, Nothing))
            If EnabledToggle.Checked AndAlso value <> "NONE" AndAlso other IsNot Nothing AndAlso
                    String.Equals(other.Hotkey, value, StringComparison.OrdinalIgnoreCase) Then
                Hint(Tr("Media.KeyConflict"), HintType.Red)
                Return
            End If
            ' 立即占用新键，避免连续录入时用旧值查重。保存失败由 SaveAsync 重新加载。
            box.Hotkey = value
            Await SaveAsync(field, value)
        End Sub
    End Sub

    Private Sub BindText(box As MyTextBox, field As String)
        AddHandler box.LostKeyboardFocus, Async Sub()
            If Not Loading AndAlso box.Text <> CStr(box.Tag) Then Await CommitTextAsync(box, field)
        End Sub
    End Sub

    Private Async Function SaveAsync(field As String, value As Object) As Task(Of Boolean)
        Dim saved As Boolean
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync("mod.MediaScreen." & field, value)
            saved = True
        End Function)
        If Not saved AndAlso Not Backend.Closing Then Await Backend.RunAsync(AddressOf LoadAsync)
        Return saved
    End Function

    Private Shared Sub SetText(box As MyTextBox, value As String)
        box.Text = value
        box.Tag = value
    End Sub

    Friend Async Function LoadAsync() As Task
        Dim snapshot = Await Backend.CallAsync("config.get")
        Dim media = DesktopRpc.Field(DesktopRpc.Field(snapshot, "mod"), "mediaScreen")
        Loading = True
        Try
            EnabledToggle.Checked = DesktopRpc.Field(media, "enabled").ValueKind = JsonValueKind.True
            WallScreenToggle.Checked = DesktopRpc.Field(media, "wallScreenEnabled").ValueKind = JsonValueKind.True
            DeskScreenToggle.Checked = DesktopRpc.Field(media, "deskScreenEnabled").ValueKind = JsonValueKind.True
            AudioToggle.Checked = DesktopRpc.Field(media, "audioEnabled").ValueKind = JsonValueKind.True
            PauseBgmToggle.Checked = DesktopRpc.Field(media, "pauseWindowBgm").ValueKind = JsonValueKind.True
            LoopToggle.Checked = DesktopRpc.Field(media, "loop").ValueKind = JsonValueKind.True
            SetText(PathBox, DesktopRpc.ValueText(media, "sourcePath"))
            SetText(ImagesBox, DesktopRpc.ValueText(media, "imagePaths").Replace("|", vbCrLf))
            SetText(TargetBox, DesktopRpc.ValueText(media, "targetObject"))
            SetText(IntervalBox, DesktopRpc.ValueText(media, "slideInterval"))
            SetText(WidthBox, DesktopRpc.ValueText(media, "width"))
            SetText(HeightBox, DesktopRpc.ValueText(media, "height"))
            SetText(FpsBox, DesktopRpc.ValueText(media, "fps"))
            Volume.ApplyValue(DesktopRpc.Field(media, "gain").GetDouble())
            HotkeyBox.Hotkey = DesktopRpc.ValueText(media, "hotkey")
            PauseHotkeyBox.Hotkey = DesktopRpc.ValueText(media, "pauseHotkey")
            ControlHotkeyBox.Hotkey = DesktopRpc.ValueText(media, "controlHotkey")
            WindowHandle = DesktopRpc.Field(media, "windowHandle").GetUInt64()
            WindowPid = DesktopRpc.Field(media, "windowPid").GetUInt32()
            SourceCombo.SelectedValue = DesktopRpc.ValueText(media, "source")
            DeskFitCombo.SelectedValue = DesktopRpc.ValueText(media, "deskFitMode")
            Dim width = DesktopRpc.Field(media, "width").GetInt32()
            Dim height = DesktopRpc.Field(media, "height").GetInt32()
            Dim preset = Array.FindIndex(Resolutions, Function(size) size.Width = width AndAlso size.Height = height)
            ResolutionCombo.SelectedIndex = If(preset < 0, Resolutions.Length, preset)
            Dim rate = Array.IndexOf(FrameRates, DesktopRpc.Field(media, "fps").GetInt32())
            FrameRateCombo.SelectedIndex = If(rate < 0, FrameRates.Length, rate)
        Finally
            Loading = False
            SyncAvailability()
        End Try
        If IsSource("window") Then Await RefreshWindowsAsync()
    End Function

    Private Function IsSource(value As String) As Boolean
        Return Equals(SourceCombo.SelectedValue, value)
    End Function

    Private Sub SyncAvailability()
        Dim video = IsSource("video")
        Dim slides = IsSource("slideshow")
        Dim window = IsSource("window")
        FilePanel.Visibility = If(window, Visibility.Collapsed, Visibility.Visible)
        PathBox.Visibility = If(slides, Visibility.Collapsed, Visibility.Visible)
        ImagesBox.Visibility = If(slides, Visibility.Visible, Visibility.Collapsed)
        PickButton.Content = TrSource(If(slides, "多选图片", "选择文件"))
        WindowPanel.Visibility = If(window, Visibility.Visible, Visibility.Collapsed)
        PlaybackPanel.Visibility = If(video OrElse slides, Visibility.Visible, Visibility.Collapsed)
        IntervalRow.Visibility = ImagesBox.Visibility
        AudioToggle.Visibility = If(video, Visibility.Visible, Visibility.Collapsed)
        GainRow.Visibility = AudioToggle.Visibility
        ExtraHotkeyPanel.Visibility = If(video OrElse window, Visibility.Visible, Visibility.Collapsed)
        ExtraHotkeyLabel.Text = TrSource(If(video, "暂停 / 继续视频", "窗口操控快捷键"))
        PauseHotkeyBox.Visibility = AudioToggle.Visibility
        ControlHotkeyBox.Visibility = WindowPanel.Visibility
        CustomResolutionPanel.Visibility = If(ResolutionCombo.SelectedIndex = Resolutions.Length, Visibility.Visible, Visibility.Collapsed)
        FpsRow.Visibility = If(window AndAlso FrameRateCombo.SelectedIndex = FrameRates.Length, Visibility.Visible, Visibility.Collapsed)
    End Sub

    Private Async Function CommitResolutionAsync() As Task
        If Loading OrElse (WidthBox.Text = CStr(WidthBox.Tag) AndAlso HeightBox.Text = CStr(HeightBox.Tag)) Then Return
        Dim width, height As Integer
        If Not Integer.TryParse(WidthBox.Text, width) OrElse Not Integer.TryParse(HeightBox.Text, height) OrElse
           width < 64 OrElse width > MaxDimension OrElse height < 64 OrElse height > MaxDimension OrElse
           CLng(width) * height > MaxPixels Then
            Hint(Tr("Media.ResolutionRange"), HintType.Red)
            WidthBox.Text = CStr(WidthBox.Tag)
            HeightBox.Text = CStr(HeightBox.Tag)
            Return
        End If
        SetText(WidthBox, width.ToString())
        SetText(HeightBox, height.ToString())
        Await SaveAsync("Resolution", New With {.width = width, .height = height})
    End Function

    Private Async Function CommitFpsAsync() As Task
        If Loading OrElse FpsBox.Text = CStr(FpsBox.Tag) Then Return
        Dim fps As Integer
        If Not Integer.TryParse(FpsBox.Text, fps) OrElse fps < 1 OrElse fps > MaxFps Then
            Hint(TrFormat("Camera.Range", 1, MaxFps), HintType.Red)
            FpsBox.Text = CStr(FpsBox.Tag)
            Return
        End If
        SetText(FpsBox, fps.ToString())
        Await SaveAsync("Fps", fps)
    End Function

    Private Async Function CommitIntervalAsync() As Task
        If Loading OrElse IntervalBox.Text = CStr(IntervalBox.Tag) Then Return
        Dim seconds As Double
        If Not Double.TryParse(IntervalBox.Text, NumberStyles.Float, CultureInfo.InvariantCulture, seconds) OrElse
           Not Double.IsFinite(seconds) OrElse seconds < 1 OrElse seconds > 3600 Then
            Hint(TrFormat("Camera.Range", 1, 3600), HintType.Red)
            IntervalBox.Text = CStr(IntervalBox.Tag)
            Return
        End If
        SetText(IntervalBox, seconds.ToString(CultureInfo.InvariantCulture))
        Await SaveAsync("SlideInterval", seconds)
    End Function

    Private Async Function PickFilesAsync() As Task
        Dim slides = IsSource("slideshow")
        Dim picker As New OpenFileDialog With {
            .Title = TrSource(If(slides, "多选图片", "选择文件")),
            .Filter = If(IsSource("video"), Tr("Media.VideoFilter"), Tr("Media.ImageFilter")),
            .Multiselect = slides}
        If Not picker.ShowDialog(Window.GetWindow(Me)).GetValueOrDefault() Then Return
        If slides Then
            ImagesBox.Text = String.Join(vbCrLf, picker.FileNames)
            Await CommitTextAsync(ImagesBox, "ImagePaths")
        Else
            PathBox.Text = picker.FileName
            Await CommitTextAsync(PathBox, "SourcePath")
        End If
    End Function

    Private Async Function CommitTextAsync(box As MyTextBox, field As String) As Task
        Dim value = box.Text.Trim()
        If box Is ImagesBox Then
            value = String.Join("|", value.Split({ControlChars.Cr, ControlChars.Lf, "|"c},
                StringSplitOptions.RemoveEmptyEntries Or StringSplitOptions.TrimEntries))
        ElseIf box Is TargetBox AndAlso value = "" Then
            value = DefaultTarget
        End If
        Dim display = If(box Is ImagesBox, value.Replace("|", vbCrLf), value)
        SetText(box, display)
        Await SaveAsync(field, value)
    End Function

    Private Async Function RefreshWindowsAsync() As Task
        Await Backend.RunAsync(Async Function()
            Dim result = Await Backend.CallAsync("mediaScreen.listWindows")
            RefreshingWindows = True
            Try
                PopulateWindows(result)
            Finally
                RefreshingWindows = False
            End Try
        End Function, RefreshButton)
    End Function

    Private Sub PopulateWindows(result As JsonElement)
        WindowCombo.Items.Clear()
        Dim match As MyComboBoxItem = Nothing
        For Each entry In DesktopRpc.Items(result, "windows")
            Dim handle = DesktopRpc.Field(entry, "handle").GetUInt64()
            Dim pid = DesktopRpc.Field(entry, "pid").GetUInt32()
            If pid = Environment.ProcessId Then Continue For
            Dim item = AddChoice(WindowCombo, DesktopRpc.ValueText(entry, "title"), entry)
            If handle = WindowHandle AndAlso pid = WindowPid Then match = item
        Next
        If match Is Nothing Then
            Dim key = If(WindowCombo.Items.Count = 0, "Media.NoWindows", If(WindowHandle = 0, "Media.ChooseWindow", "Media.WindowGone"))
            match = AddChoice(WindowCombo, Tr(key), Nothing)
            match.IsEnabled = False
        End If
        WindowCombo.SelectedItem = match
    End Sub

    Private Async Function SelectWindowAsync() As Task
        If Loading OrElse RefreshingWindows Then Return
        Dim item = TryCast(WindowCombo.SelectedItem, MyComboBoxItem)
        If item?.Tag Is Nothing Then Return
        Dim entry = DirectCast(item.Tag, JsonElement)
        Dim handle = DesktopRpc.Field(entry, "handle").GetUInt64()
        Dim pid = DesktopRpc.Field(entry, "pid").GetUInt32()
        WindowHandle = handle
        WindowPid = pid
        Await SaveAsync("Window", New With {.handle = handle, .pid = pid})
    End Function
End Class
