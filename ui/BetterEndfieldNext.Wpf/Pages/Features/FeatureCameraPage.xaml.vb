Imports System.Globalization
Imports System.IO
Imports System.Text.Json
Imports Microsoft.Win32

''' <summary>
''' 相机增强（顶级标签页）：自由控制游戏相机，并调整镜头相关的画面效果。
''' <para>
''' 分区层级与字段对齐 WinUI3 版 <c>CameraPageScrollViewer</c>。配置全部走 <c>config.patch</c>；
''' 描边槽位通过 patch 的 <c>slot</c> 参数定位（Host 的 <c>HandleConfigPatchAsync</c> 读它，
''' 缺省用会话的 <c>OutlineSlot</c>），所以这里每次都显式传槽位。
''' </para>
''' </summary>
Partial Public Class FeatureCameraPage
    Inherits MyPageRight

    ''' <summary>运镜类型：值对齐 host 的 <c>MotionPreset</c>，文案对齐 WinUI3 的下拉项。</summary>
    Private Shared ReadOnly MotionPresets As (Name As String, Value As String)() = {
        ("环绕角色", "orbit"), ("推拉变焦（希区柯克）", "dolly_zoom"), ("升降（看向角色）", "crane"), ("横向平移", "truck")}

    ''' <summary>衣物物理：值对齐 host 的 <c>VmdClothMode</c>，文案对齐 WinUI3 的下拉项。</summary>
    Private Shared ReadOnly ClothModes As (Name As String, Value As String)() = {
        ("稳定（推荐）：完整模拟，不被原动作拉回", "stable"),
        ("游戏原样：不做处理", "game"),
        ("冻结：关闭模拟，衣物随身体硬动", "freeze")}

    ''' <summary>MMD 快捷键清单：(标题, 配置键, 默认值)。顺序与 WinUI3 的网格一致。</summary>
    Private Shared ReadOnly MmdHotkeys As (Title As String, Key As String, Fallback As String)() = {
        ("播放/暂停", "mod.FreeCameraExtras.MmdPlayHotkey", "NUMPAD_ENTER"),
        ("停止", "mod.FreeCameraExtras.MmdStopHotkey", "ADD"),
        ("镜头模式", "mod.FreeCameraExtras.MmdCameraModeHotkey", "NUMPAD5"),
        ("后退", "mod.FreeCameraExtras.MmdSeekBackHotkey", "NUMPAD4"),
        ("前进", "mod.FreeCameraExtras.MmdSeekForwardHotkey", "NUMPAD6"),
        ("悬浮窗", "mod.FreeCameraExtras.MmdOverlayHotkey", "SUBTRACT"),
        ("运镜", "mod.FreeCameraExtras.MotionHotkey", "NUMPAD2"),
        ("左滚转", "mod.FreeCameraExtras.RollLeftHotkey", "NUMPAD7"),
        ("右滚转", "mod.FreeCameraExtras.RollRightHotkey", "NUMPAD9"),
        ("放大视野", "mod.FreeCameraExtras.FovWideHotkey", "NUMPAD1"),
        ("缩小视野", "mod.FreeCameraExtras.FovNarrowHotkey", "NUMPAD3"),
        ("视野复位", "mod.FreeCameraExtras.ViewResetHotkey", "NUMPAD8"),
        ("记录机位", "mod.FreeCameraExtras.KeyframeAddHotkey", "NUMPAD0"),
        ("播放机位", "mod.FreeCameraExtras.KeyframePlayHotkey", "DECIMAL"),
        ("清空机位", "mod.FreeCameraExtras.KeyframeClearHotkey", "NONE"),
        ("VMD 镜头", "mod.FreeCameraExtras.VmdPlayHotkey", "NONE"),
        ("身体动作", "mod.FreeCameraExtras.VmdMotionHotkey", "NONE"),
        ("动作暂停", "mod.FreeCameraExtras.VmdMotionPauseHotkey", "NONE"),
        ("动作停止", "mod.FreeCameraExtras.VmdMotionStopHotkey", "NONE"),
        ("保存机位", "mod.FreeCameraExtras.KeyframeSaveHotkey", "NONE"),
        ("读取机位", "mod.FreeCameraExtras.KeyframeLoadHotkey", "NONE")}

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly HotkeyBoxes As New Dictionary(Of String, MyHotkeyBox)(StringComparer.Ordinal)
    Private ReadOnly FreeCameraHotkeyBox As New MyHotkeyBox()
    Private ReadOnly PauseWorldHotkeyBox As New MyHotkeyBox()
    Private ReadOnly MovementSpeedSlider As New BeSlider(0.1, 100, 0.1, 5, "", breakpoint:=10, upperStep:=1)
    Private ReadOnly FieldOfViewSlider As New BeSlider(20, 120, 1, 60, "°")
    Private ReadOnly GlobalFieldOfViewSlider As New BeSlider(5, 150, 1, 60, "°")
    Private ReadOnly SlotControls As New List(Of OutlineSlot)
    Private ReadOnly MotionScaleSlider As New BeSlider(0, 500, 1, 1, "ratio-percent")
    Private ReadOnly MusicGainSlider As New BeSlider(0, 200, 1, 1, "ratio-percent")
    Private Loading As Boolean
    Private SavedCameraFile As String = ""

    ''' <summary>单个描边槽位的控件组；槽位号在 patch 时作为 <c>slot</c> 参数传给 Host。</summary>
    Private NotInheritable Class OutlineSlot
        Public Index As Integer
        Public Enabled As CheckBox
        Public Color As BeColorSwatch
        Public Width As BeSlider
        Public Intensity As BeSlider
        Public Opacity As BeSlider
    End Class

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        MotionPresetCombo.SelectedValuePath = "Tag"
        MmdClothCombo.SelectedValuePath = "Tag"
        MmdSliderRows.Children.Add(New BeRow("位移幅度", MotionScaleSlider))
        MmdSliderRows.Children.Add(New BeRow("音乐音量", MusicGainSlider))
        BuildOutlineSlots()
        Automation.AutomationProperties.SetName(FreeCameraHotkeyBox, TrSource("自由视角热键"))
        Automation.AutomationProperties.SetName(PauseWorldHotkeyBox, TrSource("时间冻结热键"))
        FreeCameraRows.Children.Add(New BeRow("自由视角热键", FreeCameraHotkeyBox))
        FreeCameraRows.Children.Add(New BeRow("移动速度", MovementSpeedSlider))
        FreeCameraRows.Children.Add(New BeRow("视野（FOV）", FieldOfViewSlider))
        PauseRows.Children.Add(New BeRow("时间冻结热键", PauseWorldHotkeyBox))
        GlobalFovRows.Children.Add(New BeRow("全局视野（FOV）", GlobalFieldOfViewSlider))
        BuildHotkeyGrid()
        BuildCombos()
        BindToggles()
        BindNumbers()
        BindHotkeys()
        BindChoice(MotionPresetCombo, "mod.FreeCameraExtras.MotionPreset")
        BindChoice(MmdClothCombo, "mod.FreeCameraExtras.VmdClothMode")
        AddHandler VmdCameraFileBox.LostKeyboardFocus, Async Sub(sender, e) Await CommitCameraFileAsync()
        AddHandler VmdBrowseButton.Click, Async Sub(sender, e) Await BrowseVmdCameraAsync()
        AddHandler MmdImportButton.Click, Async Sub(sender, e) Await ImportWorkAsync()
        AddHandler MmdOpenFolderButton.Click, Async Sub(sender, e) Await OpenLibraryFolderAsync()
        AddHandler MmdRefreshButton.Click, Async Sub(sender, e) Await Backend.RunAsync(AddressOf LoadWorksAsync)
    End Sub

#Region "控件构建"

    ''' <summary>1–4 号位各一张可折叠卡片；每张卡片的控件都记在 <see cref="SlotControls"/> 里。</summary>
    Private Sub BuildOutlineSlots()
        For index = 0 To 3
            Dim slot As New OutlineSlot With {.Index = index}
            slot.Enabled = New CheckBox With {.Content = TrSource("启用"), .VerticalAlignment = VerticalAlignment.Center}
            slot.Enabled.SetResourceReference(StyleProperty, "UiCompactToggle")
            slot.Color = New BeColorSwatch With {.Margin = New Thickness(0, 0, 18, 0)}
            Automation.AutomationProperties.SetName(slot.Color, Tr("Outline.Color"))
            slot.Width = New BeSlider(0, 1, 0.0001, 0.06, "", breakpoint:=0.1, upperStep:=0.001)
            slot.Intensity = New BeSlider(1, 100, 0.1, 8.3, "")
            slot.Opacity = New BeSlider(0, 100, 1, 1, "ratio-percent")

            Dim header As New StackPanel With {
                .Background = Brushes.Transparent,
                .Orientation = Orientation.Horizontal, .HorizontalAlignment = HorizontalAlignment.Right,
                .VerticalAlignment = VerticalAlignment.Top, .Height = MyCard.SwapedHeight,
                .Margin = New Thickness(0, 0, 46, 0)}
            header.Children.Add(slot.Color)
            header.Children.Add(slot.Enabled)
            '标题行中的操作不应同时切换卡片的折叠状态。
            AddHandler header.MouseLeftButtonDown, Sub(sender, e) e.Handled = True
            AddHandler header.MouseLeftButtonUp, Sub(sender, e) e.Handled = True

            Dim body As New StackPanel With {.Margin = New Thickness(16, 48, 16, 6), .Visibility = Visibility.Collapsed}
            body.Children.Add(New BeRow("描边粗细", slot.Width))
            body.Children.Add(New BeRow("亮度", slot.Intensity))
            body.Children.Add(New BeRow("不透明度", slot.Opacity))

            Dim card As New MyCard With {.Title = String.Format(Tr("Outline.Slot", "{0} 号位"), index + 1), .CanSwap = True, .IsSwapped = True,
                .SwapControl = body, .Margin = New Thickness(0, 0, 0, 10)}
            card.Children.Add(body)
            card.Children.Add(header)
            BindSlider(slot.Width, "mod.FreeCameraExtras.CharacterOutlineSlots[active].Width", slot.Index)
            BindSlider(slot.Intensity, "mod.FreeCameraExtras.CharacterOutlineSlots[active].Intensity", slot.Index)
            BindSlider(slot.Opacity, "mod.FreeCameraExtras.CharacterOutlineSlots[active].Opacity", slot.Index)
            AddHandler slot.Color.ColorSelected, Async Sub(rgb)
                Await Backend.RunAsync(Async Function()
                    Await PatchSlotAsync("mod.FreeCameraExtras.CharacterOutlineSlots[active].Color", rgb, slot.Index)
                    slot.Color.SetColor(rgb)
                End Function)
            End Sub
            OutlineSlotsPanel.Children.Add(card)
            SlotControls.Add(slot)
        Next
    End Sub

    ''' <summary>21 个快捷键按三列网格排布；捕获组合键后提交。</summary>
    Private Sub BuildHotkeyGrid()
        Dim grid As New Grid
        For column = 0 To 2
            grid.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
        Next
        For row = 0 To CInt(Math.Ceiling(MmdHotkeys.Length / 3.0)) - 1
            grid.RowDefinitions.Add(New RowDefinition With {.Height = GridLength.Auto})
        Next
        For index = 0 To MmdHotkeys.Length - 1
            Dim entry = MmdHotkeys(index)
            Dim box As New MyHotkeyBox With {.MinWidth = 0, .HorizontalAlignment = HorizontalAlignment.Stretch, .Padding = New Thickness(4, 2, 4, 2)}
            Automation.AutomationProperties.SetName(box, TrSource(entry.Title))
            Dim cell As New DockPanel With {.Margin = New Thickness(0, 0, 10, 10)}
            Dim label As New TextBlock With {.Text = TrSource(entry.Title), .TextWrapping = TextWrapping.Wrap, .FontSize = 12, .Margin = New Thickness(0, 0, 0, 4)}
            label.SetResourceReference(TextBlock.ForegroundProperty, "UiSecondaryForeground")
            DockPanel.SetDock(label, Dock.Top)
            cell.Children.Add(label)
            cell.Children.Add(box)
            Grid.SetColumn(cell, index Mod 3)
            Grid.SetRow(cell, index \ 3)
            grid.Children.Add(cell)
            HotkeyBoxes(entry.Key) = box
        Next
        MmdHotkeysPanel.Children.Add(grid)
    End Sub

    Private Shared Function ChoiceItem(label As String, value As String) As MyComboBoxItem
        Dim item As New MyComboBoxItem With {.Content = TrSource(label), .Tag = value}
        item.SetResourceReference(StyleProperty, "MyComboBoxItem")
        Return item
    End Function

    Private Sub BuildCombos()
        For Each preset In MotionPresets
            MotionPresetCombo.Items.Add(ChoiceItem(preset.Name, preset.Value))
        Next
        For Each mode In ClothModes
            MmdClothCombo.Items.Add(ChoiceItem(mode.Name, mode.Value))
        Next
    End Sub

    Private Sub BindToggles()
        BindToggle(DisableDitherToggle, "mod.DisableDitherEnabled")
        BindToggle(OutlineToggle, "mod.FreeCameraExtras.CharacterOutlineEnabled")
        BindToggle(FreeCameraToggle, "mod.FreeCameraEnabled")
        BindToggle(FollowCharacterToggle, "mod.FreeCameraExtras.FollowCharacter")
        BindToggle(PauseGameToggle, "mod.PauseGameInFreeCamera")
        BindToggle(GlobalFovToggle, "mod.FreeCameraExtras.GlobalFovEnabled")
        BindToggle(MouseLookToggle, "mod.FreeCameraExtras.MouseLook")
        BindToggle(MouseInvertYToggle, "mod.FreeCameraExtras.MouseInvertY")
        BindToggle(KeyframeLoopToggle, "mod.FreeCameraExtras.KeyframeLoop")
        BindToggle(VmdLoopToggle, "mod.FreeCameraExtras.VmdCameraLoop")
        BindToggle(MmdEnabledToggle, "mod.FreeCameraExtras.MmdEnabled")
        BindToggle(MmdBodyToggle, "mod.FreeCameraExtras.VmdBodyEnabled")
        BindToggle(MmdTerrainToggle, "mod.FreeCameraExtras.VmdTerrainEnabled")
        BindToggle(MmdFaceToggle, "mod.FreeCameraExtras.VmdFaceEnabled")
        BindToggle(MmdMusicToggle, "mod.FreeCameraExtras.MmdMusicEnabled")
        BindToggle(MmdOverlayToggle, "mod.FreeCameraExtras.MmdOverlayEnabled")
        BindToggle(MmdOverlayVisibleToggle, "mod.FreeCameraExtras.MmdOverlayVisible")
        BindToggle(MmdLoopToggle, "mod.FreeCameraExtras.MmdLoop")
        BindToggle(MmdPerActorAnchorToggle, "mod.FreeCameraExtras.VmdPerActorAnchor")
        BindToggle(MmdSquadFollowToggle, "mod.FreeCameraExtras.VmdSquadFollow")
        For Each slot In SlotControls
            BindToggle(slot.Enabled, "mod.FreeCameraExtras.CharacterOutlineSlots[active].Enabled", slot.Index)
        Next
    End Sub

    Private Sub BindToggle(box As CheckBox, key As String, Optional slot As Integer = -1)
        AddHandler box.Click, Async Sub(sender, e) Await OnToggleAsync(key, box, slot)
    End Sub

    Private Sub BindNumbers()
        BindSlider(MovementSpeedSlider, "mod.FreeCameraMovementSpeed")
        BindSlider(FieldOfViewSlider, "mod.FreeCameraFieldOfView")
        BindSlider(GlobalFieldOfViewSlider, "mod.FreeCameraExtras.GlobalFieldOfView")
        BindNumber(MouseSensitivityBox, "mod.FreeCameraExtras.MouseSensitivity", 0.01, 2.0)
        BindNumber(SmoothingBox, "mod.FreeCameraExtras.Smoothing", 0.0, 95.0, scale:=100)
        BindNumber(MotionSpeedBox, "mod.FreeCameraExtras.MotionSpeed", -20.0, 20.0)
        BindNumber(OrbitSpeedBox, "mod.FreeCameraExtras.OrbitSpeed", -180.0, 180.0)
        BindNumber(MotionDurationBox, "mod.FreeCameraExtras.MotionDuration", 0.0, 600.0)
        BindNumber(MotionTargetHeightBox, "mod.FreeCameraExtras.MotionTargetHeight", -5.0, 5.0)
        BindNumber(KeyframeSegmentBox, "mod.FreeCameraExtras.KeyframeSegmentSeconds", 0.2, 60.0)
        BindNumber(VmdScaleBox, "mod.FreeCameraExtras.VmdCameraScale", 0.001, 10.0)
        BindNumber(VmdFovBiasBox, "mod.FreeCameraExtras.VmdCameraFovBias", -60.0, 60.0)
        BindSlider(MotionScaleSlider, "mod.FreeCameraExtras.VmdMotionScale")
        BindSlider(MusicGainSlider, "mod.FreeCameraExtras.MmdMusicGain")
        BindNumber(MmdSeekBox, "mod.FreeCameraExtras.MmdSeekSeconds", 0.5, 60.0)
    End Sub

    Private Sub BindSlider(slider As BeSlider, key As String, Optional index As Integer = -1)
        AddHandler slider.ValueCommitted, Async Sub(value)
            Await Backend.RunAsync(Async Function()
                Try
                    Await PatchSlotAsync(key, value, index)
                    slider.Accept()
                Catch
                    slider.Revert()
                    Throw
                End Try
            End Function)
        End Sub
    End Sub

    Private Sub BindNumber(box As MyTextBox, key As String, minimum As Double, maximum As Double, Optional scale As Double = 1)
        AddHandler box.LostKeyboardFocus, Async Sub(sender, e) Await CommitNumberAsync(box, key, minimum, maximum, scale)
    End Sub

    Private Sub BindHotkeys()
        BindHotkey(OutlineHotkeyBox, "mod.FreeCameraExtras.CharacterOutlineHotkey")
        BindHotkey(PauseWorldHotkeyBox, "mod.WorldPauseToggleHotkey")
        BindHotkey(FreeCameraHotkeyBox, "mod.FreeCameraToggleHotkey")
        For Each entry In MmdHotkeys
            BindHotkey(HotkeyBoxes(entry.Key), entry.Key)
        Next
    End Sub

    Private Sub BindHotkey(box As MyHotkeyBox, key As String)
        AddHandler box.HotkeyCaptured, Async Sub(value)
            If Loading Then Return
            Await Backend.RunAsync(Async Function()
                Await Backend.PatchAsync(key, value)
                box.Hotkey = value
            End Function)
        End Sub
    End Sub


#End Region

    ''' <summary>按侧栏选中的分区只显示对应卡片；路由名对齐 <c>DesktopSidebar</c> 的 camera 组。</summary>
    Friend Sub ShowSection(section As String)
        SectionVisual.Visibility = If(section = "visual", Visibility.Visible, Visibility.Collapsed)
        SectionOutline.Visibility = If(section = "outline", Visibility.Visible, Visibility.Collapsed)
        SectionFree.Visibility = If(section = "free", Visibility.Visible, Visibility.Collapsed)
        SectionMotion.Visibility = If(section = "motion", Visibility.Visible, Visibility.Collapsed)
        SectionMmd.Visibility = If(section = "mmd", Visibility.Visible, Visibility.Collapsed)
        PanBack.ScrollToTop()
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Dim snapshot = Await Backend.CallAsync("config.get")
            Dim modSection = DesktopRpc.Field(snapshot, "mod")
            Dim extras = DesktopRpc.Field(modSection, "freeCameraExtras")

            DisableDitherToggle.IsChecked = IsTrue(modSection, "disableDitherEnabled")
            FreeCameraToggle.IsChecked = IsTrue(modSection, "freeCameraEnabled")
            PauseGameToggle.IsChecked = IsTrue(modSection, "pauseGameInFreeCamera")
            MovementSpeedSlider.ApplyValue(DesktopRpc.Field(modSection, "freeCameraMovementSpeed").GetDouble())
            FieldOfViewSlider.ApplyValue(DesktopRpc.Field(modSection, "freeCameraFieldOfView").GetDouble())
            FreeCameraHotkeyBox.Hotkey = DesktopRpc.ValueText(modSection, "freeCameraToggleHotkey")
            PauseWorldHotkeyBox.Hotkey = DesktopRpc.ValueText(modSection, "worldPauseToggleHotkey")

            OutlineToggle.IsChecked = IsTrue(extras, "characterOutlineEnabled")
            OutlineHotkeyBox.Hotkey = DesktopRpc.ValueText(extras, "characterOutlineHotkey")
            LoadSlots(extras)

            FollowCharacterToggle.IsChecked = IsTrue(extras, "followCharacter")
            GlobalFovToggle.IsChecked = IsTrue(extras, "globalFovEnabled")
            GlobalFieldOfViewSlider.ApplyValue(DesktopRpc.Field(extras, "globalFieldOfView").GetDouble())
            MouseLookToggle.IsChecked = IsTrue(extras, "mouseLook")
            MouseInvertYToggle.IsChecked = IsTrue(extras, "mouseInvertY")
            MouseSensitivityBox.Text = NumberText(extras, "mouseSensitivity")
            SmoothingBox.Text = NumberText(extras, "smoothing", 100)
            MotionSpeedBox.Text = NumberText(extras, "motionSpeed")
            OrbitSpeedBox.Text = NumberText(extras, "orbitSpeed")
            MotionDurationBox.Text = NumberText(extras, "motionDuration")
            MotionTargetHeightBox.Text = NumberText(extras, "motionTargetHeight")
            KeyframeSegmentBox.Text = NumberText(extras, "keyframeSegmentSeconds")
            KeyframeLoopToggle.IsChecked = IsTrue(extras, "keyframeLoop")
            SavedCameraFile = DesktopRpc.ValueText(extras, "vmdCameraFile")
            VmdCameraFileBox.Text = SavedCameraFile
            VmdScaleBox.Text = NumberText(extras, "vmdCameraScale")
            VmdFovBiasBox.Text = NumberText(extras, "vmdCameraFovBias")
            VmdLoopToggle.IsChecked = IsTrue(extras, "vmdCameraLoop")

            MmdEnabledToggle.IsChecked = IsTrue(extras, "mmdEnabled")
            MmdBodyToggle.IsChecked = IsTrue(extras, "vmdBodyEnabled")
            MmdTerrainToggle.IsChecked = IsTrue(extras, "vmdTerrainEnabled")
            MmdFaceToggle.IsChecked = IsTrue(extras, "vmdFaceEnabled")
            MmdMusicToggle.IsChecked = IsTrue(extras, "mmdMusicEnabled")
            MmdOverlayToggle.IsChecked = IsTrue(extras, "mmdOverlayEnabled")
            MmdOverlayVisibleToggle.IsChecked = IsTrue(extras, "mmdOverlayVisible")
            MmdLoopToggle.IsChecked = IsTrue(extras, "mmdLoop")
            MmdPerActorAnchorToggle.IsChecked = IsTrue(extras, "vmdPerActorAnchor")
            MmdSquadFollowToggle.IsChecked = IsTrue(extras, "vmdSquadFollow")
            MotionScaleSlider.ApplyValue(DesktopRpc.Field(extras, "vmdMotionScale").GetDouble())
            MusicGainSlider.ApplyValue(DesktopRpc.Field(extras, "mmdMusicGain").GetDouble())
            MmdSeekBox.Text = NumberText(extras, "mmdSeekSeconds")

            SelectByTag(MotionPresetCombo, DesktopRpc.ValueText(extras, "motionPreset"))
            SelectByTag(MmdClothCombo, DesktopRpc.ValueText(extras, "vmdClothMode"))
            For Each entry In MmdHotkeys
                Dim text = DesktopRpc.ValueText(extras, ConfigKeyOf(entry.Key))
                HotkeyBoxes(entry.Key).Hotkey = If(text.Length > 0, text, entry.Fallback)
            Next

            Await LoadWorksAsync()
        Finally
            Loading = False
            SyncEnabledState()
        End Try
    End Function

    ''' <summary>配置键形如 <c>mod.FreeCameraExtras.MmdPlayHotkey</c>，JSON 里是 <c>freeCameraExtras.mmdPlayHotkey</c>。</summary>
    Private Shared Function ConfigKeyOf(key As String) As String
        Dim trimmed = key.Substring("mod.FreeCameraExtras.".Length)
        Return Char.ToLowerInvariant(trimmed(0)) & trimmed.Substring(1)
    End Function

    Private Sub LoadSlots(extras As JsonElement)
        Dim slots = DesktopRpc.Items(extras, "characterOutlineSlots").ToList()
        For index = 0 To SlotControls.Count - 1
            If index >= slots.Count Then Exit For
            Dim slot = SlotControls(index)
            Dim source = slots(index)
            slot.Enabled.IsChecked = IsTrue(source, "enabled")
            slot.Color.SetColor(DesktopRpc.ValueText(source, "color"))
            slot.Width.ApplyValue(DesktopRpc.Field(source, "width").GetDouble())
            slot.Intensity.ApplyValue(DesktopRpc.Field(source, "intensity").GetDouble())
            slot.Opacity.ApplyValue(DesktopRpc.Field(source, "opacity").GetDouble())
        Next
    End Sub

    Private Shared Function IsTrue(section As JsonElement, key As String) As Boolean
        Return DesktopRpc.Field(section, key).ValueKind = JsonValueKind.True
    End Function

    Private Shared Function NumberText(section As JsonElement, key As String, Optional scale As Double = 1) As String
        Dim value = DesktopRpc.Field(section, key)
        If value.ValueKind <> JsonValueKind.Number Then Return ""
        Return (value.GetDouble() * scale).ToString("0.###", CultureInfo.InvariantCulture)
    End Function

    Private Shared Sub SelectByTag(combo As MyComboBox, tag As String)
        Dim match = combo.Items.Cast(Of MyComboBoxItem)().FirstOrDefault(Function(item) Equals(item.Tag, tag))
        If match IsNot Nothing Then combo.SelectedValue = tag
    End Sub

    ''' <summary>未启用对应总开关时，下方控件整体不可用（对齐 WinUI3 的 IsEnabled 绑定）。</summary>
    Private Sub SyncEnabledState()
        Dim free = FreeCameraToggle.IsChecked.GetValueOrDefault()
        MouseLookToggle.IsEnabled = free
        MouseInvertYToggle.IsEnabled = free
        MouseSensitivityBox.IsEnabled = free
        SmoothingBox.IsEnabled = free
        MotionPresetCombo.IsEnabled = free
        MotionSpeedBox.IsEnabled = free
        OrbitSpeedBox.IsEnabled = free
        MotionDurationBox.IsEnabled = free
        MotionTargetHeightBox.IsEnabled = free
        KeyframeSegmentBox.IsEnabled = free
        KeyframeLoopToggle.IsEnabled = free
        VmdCameraFileBox.IsEnabled = free
        VmdBrowseButton.IsEnabled = free
        VmdScaleBox.IsEnabled = free
        VmdFovBiasBox.IsEnabled = free
        VmdLoopToggle.IsEnabled = free

        Dim mmd = MmdEnabledToggle.IsChecked.GetValueOrDefault()
        MmdBodyToggle.IsEnabled = mmd
        MmdTerrainToggle.IsEnabled = mmd
        MmdFaceToggle.IsEnabled = mmd
        MmdMusicToggle.IsEnabled = mmd
        MmdOverlayToggle.IsEnabled = mmd
        MmdOverlayVisibleToggle.IsEnabled = mmd
        MmdLoopToggle.IsEnabled = mmd
        MmdPerActorAnchorToggle.IsEnabled = mmd
        MmdSquadFollowToggle.IsEnabled = mmd
        MmdClothCombo.IsEnabled = mmd
        MotionScaleSlider.IsEnabled = mmd
        MusicGainSlider.IsEnabled = mmd
        MmdSeekBox.IsEnabled = mmd
    End Sub

#Region "提交"

    Private Sub BindChoice(combo As MyComboBox, key As String)
        AddHandler combo.SelectionChanged, Async Sub(sender, e)
            Dim selected = TryCast(combo.SelectedValue, String)
            If Loading OrElse selected Is Nothing Then Return
            Dim previous = If(e.RemovedItems.Count > 0, e.RemovedItems(0), Nothing)
            Await Backend.RunAsync(Async Function()
                Try
                    Await Backend.PatchAsync(key, selected)
                Catch
                    If Equals(combo.SelectedValue, selected) Then
                        Loading = True
                        Try
                            combo.SelectedItem = previous
                        Finally
                            Loading = False
                        End Try
                    End If
                    Throw
                End Try
            End Function)
        End Sub
    End Sub

    ''' <summary>带槽位的 patch 要显式传 <c>slot</c>，否则 Host 会用会话里上次选的槽位。</summary>
    Private Function PatchSlotAsync(key As String, value As Object, slot As Integer) As Task(Of JsonElement)
        If slot < 0 Then Return Backend.PatchAsync(key, value)
        Return Backend.CallAsync("config.patch", New With {.key = key, .value = value, .slot = slot})
    End Function

    Private Async Function OnToggleAsync(key As String, box As CheckBox, slot As Integer) As Task
        If Loading Then Return
        SyncEnabledState()
        Dim desired = box.IsChecked.GetValueOrDefault()
        Await Backend.RunAsync(Async Function()
            Try
                Await PatchSlotAsync(key, desired, slot)
            Catch
                box.IsChecked = Not desired
                SyncEnabledState()
                Throw
            End Try
        End Function)
    End Function

    Private Async Function CommitNumberAsync(box As MyTextBox, key As String, minimum As Double, maximum As Double, scale As Double) As Task
        If Loading Then Return
        Dim parsed As Double
        If Not Double.TryParse(box.Text.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, parsed) OrElse
           Not Double.IsFinite(parsed) OrElse parsed < minimum OrElse parsed > maximum Then
            Hint(TrFormat("Camera.Range", minimum, maximum), HintType.Red)
            Await ReloadSafelyAsync()
            Return
        End If
        box.Text = parsed.ToString("0.###", CultureInfo.InvariantCulture)
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync(key, parsed / scale)
        End Function)
    End Function


    Private Async Function BrowseVmdCameraAsync() As Task
        Dim picker As New OpenFileDialog With {
            .Filter = "VMD (*.vmd)|*.vmd",
            .Title = TrSource("选择 MMD 镜头文件")
        }
        If Not picker.ShowDialog().GetValueOrDefault() Then Return
        VmdCameraFileBox.Text = picker.FileName
        Await CommitCameraFileAsync()
    End Function

    Private Async Function CommitCameraFileAsync() As Task
        Dim path = VmdCameraFileBox.Text.Trim()
        If Loading OrElse path = SavedCameraFile Then Return
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.PatchAsync("mod.FreeCameraExtras.VmdCameraFile", path)
                SavedCameraFile = path
            Catch
                If VmdCameraFileBox.Text.Trim() = path Then VmdCameraFileBox.Text = SavedCameraFile
                Throw
            End Try
        End Function)
    End Function

#End Region

#Region "MMD 作品库"

    Private Async Function LoadWorksAsync() As Task
        For Each row In WorkList.Children.OfType(Of MmdWorkRow)().ToArray()
            Await row.FlushOffsetAsync()
        Next
        Dim works = DesktopRpc.Items(Await Backend.CallAsync("mmd.list")).ToList()
        Dim config = Await Backend.CallAsync("config.get")
        Dim extras = DesktopRpc.Field(DesktopRpc.Field(config, "mod"), "freeCameraExtras")
        Dim folder = DesktopRpc.ValueText(extras, "mmdWork")
        Dim paths = Await Backend.CallAsync("paths.info")
        MmdLibraryPathText.Text = DesktopRpc.ValueText(paths, "mmdLibraryRoot")
        WorkList.Children.Clear()
        For Each work In works
            WorkList.Children.Add(New MmdWorkRow(Backend, work, folder, AddressOf LoadWorksAsync))
        Next
        If works.Count = 0 Then WorkList.Children.Add(New TextBlock With {.Text = TrSource("暂无作品")})
    End Function

    Private Async Function ImportWorkAsync() As Task
        Dim dialog As New MmdImportDialog(Backend) With {.Owner = Window.GetWindow(Me)}
        PageTheme.Apply(dialog)
        If dialog.ShowDialog().GetValueOrDefault() Then
            Hint(TrSource("作品已导入。"), HintType.Green)
            Await Backend.RunAsync(AddressOf LoadWorksAsync)
        End If
    End Function

    Private Async Function OpenLibraryFolderAsync() As Task
        Await Backend.RunAsync(Async Function()
            Await Backend.CallAsync("action.run", New With {.actionId = "mmd.openFolder"})
        End Function)
    End Function

#End Region

    ''' <summary>校验失败后回读后端值；RPC 未连接时静默跳过，不抛未捕获异常。</summary>
    Private Async Function ReloadSafelyAsync() As Task
        If Not Backend.Connected Then Return
        Await Backend.RunAsync(AddressOf LoadAsync)
    End Function

End Class
