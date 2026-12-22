Imports BetterEndfieldNext.UI.Services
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
    Private ReadOnly HotkeyBoxes As New Dictionary(Of String, MyTextBox)(StringComparer.Ordinal)
    Private ReadOnly SlotControls As New List(Of OutlineSlot)
    Private ReadOnly Works As New List(Of JsonElement)
    Private Loading As Boolean
    Private SavedCameraFile As String = ""

    ''' <summary>单个描边槽位的控件组；槽位号在 patch 时作为 <c>slot</c> 参数传给 Host。</summary>
    Private NotInheritable Class OutlineSlot
        Public Index As Integer
        Public Enabled As MyCheckBox
        Public Color As MyTextBox
        Public Width As MyTextBox
        Public Intensity As MyTextBox
        Public Opacity As MyTextBox
    End Class

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        MotionPresetCombo.SelectedValuePath = "Tag"
        MmdClothCombo.SelectedValuePath = "Tag"
        MmdWorkCombo.SelectedValuePath = "Tag"
        BuildOutlineSlots()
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
        AddHandler MmdSetDefaultButton.Click, Async Sub(sender, e) Await SetDefaultWorkAsync()
        AddHandler MmdOffsetButton.Click, Async Sub(sender, e) Await SetAudioOffsetAsync()
        AddHandler MmdDeleteButton.Click, Async Sub(sender, e) Await DeleteWorkAsync()
        AddHandler MmdOpenFolderButton.Click, Async Sub(sender, e) Await OpenLibraryFolderAsync()
        AddHandler MmdRefreshButton.Click, Async Sub(sender, e) Await Backend.RunAsync(AddressOf LoadWorksAsync)
    End Sub

#Region "控件构建"

    ''' <summary>1–4 号位各一张可折叠卡片；每张卡片的控件都记在 <see cref="SlotControls"/> 里。</summary>
    Private Sub BuildOutlineSlots()
        For index = 0 To 3
            Dim slot As New OutlineSlot With {.Index = index}
            slot.Enabled = New MyCheckBox With {.Text = "此位置描边", .Margin = New Thickness(0, 0, 0, 10)}
            slot.Color = New MyTextBox With {.Height = 32, .MaxLength = 7, .HorizontalAlignment = HorizontalAlignment.Left, .MinWidth = 120}
            slot.Width = New MyTextBox With {.Height = 32, .HorizontalAlignment = HorizontalAlignment.Left, .MinWidth = 120}
            slot.Intensity = New MyTextBox With {.Height = 32, .HorizontalAlignment = HorizontalAlignment.Left, .MinWidth = 120}
            slot.Opacity = New MyTextBox With {.Height = 32, .HorizontalAlignment = HorizontalAlignment.Left, .MinWidth = 120}

            Dim body As New StackPanel
            body.SetResourceReference(FrameworkElement.MarginProperty, "UiCardContentMargin")
            body.Children.Add(slot.Enabled)
            body.Children.Add(New BeRow("颜色（RRGGBB）", slot.Color))
            body.Children.Add(New BeRow("描边粗细", slot.Width))
            body.Children.Add(New BeRow("亮度", slot.Intensity))
            body.Children.Add(New BeRow("不透明度（%）", slot.Opacity))

            Dim card As New MyCard With {.Title = $"{index + 1} 号位", .CanSwap = True, .Margin = New Thickness(0, 0, 0, 10)}
            card.Children.Add(body)
            OutlineSlotsPanel.Children.Add(card)
            SlotControls.Add(slot)
        Next
    End Sub

    ''' <summary>21 个快捷键按三列网格排布；每个输入框失焦即提交。</summary>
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
            Dim box As New MyTextBox With {.Height = 32, .Margin = New Thickness(0, 0, 10, 10)}
            Dim cell As New StackPanel With {.Margin = New Thickness(0, 0, 10, 10)}
            Dim label As New TextBlock With {.Text = entry.Title, .FontSize = 12, .Margin = New Thickness(0, 0, 0, 4)}
            label.SetResourceReference(TextBlock.ForegroundProperty, "UiSecondaryForeground")
            cell.Children.Add(label)
            cell.Children.Add(box)
            Grid.SetColumn(cell, index Mod 3)
            Grid.SetRow(cell, index \ 3)
            grid.Children.Add(cell)
            HotkeyBoxes(entry.Key) = box
        Next
        MmdHotkeysPanel.Children.Add(grid)
    End Sub

    Private Sub BuildCombos()
        For Each preset In MotionPresets
            MotionPresetCombo.Items.Add(New MyComboBoxItem With {.Content = preset.Name, .Tag = preset.Value})
        Next
        For Each mode In ClothModes
            MmdClothCombo.Items.Add(New MyComboBoxItem With {.Content = mode.Name, .Tag = mode.Value})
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

    Private Sub BindToggle(box As MyCheckBox, key As String, Optional slot As Integer = -1)
        AddHandler box.Change, Async Sub(sender, user) Await OnToggleAsync(user, key, box, slot)
    End Sub

    Private Sub BindNumbers()
        BindNumber(MovementSpeedBox, "mod.FreeCameraMovementSpeed", 0.1, 100.0)
        BindNumber(FieldOfViewBox, "mod.FreeCameraFieldOfView", 20.0, 120.0)
        BindNumber(GlobalFieldOfViewBox, "mod.FreeCameraExtras.GlobalFieldOfView", 5.0, 150.0)
        BindNumber(MouseSensitivityBox, "mod.FreeCameraExtras.MouseSensitivity", 0.01, 2.0)
        BindNumber(SmoothingBox, "mod.FreeCameraExtras.Smoothing", 0.0, 95.0, scale:=100)
        BindNumber(MotionSpeedBox, "mod.FreeCameraExtras.MotionSpeed", -20.0, 20.0)
        BindNumber(OrbitSpeedBox, "mod.FreeCameraExtras.OrbitSpeed", -180.0, 180.0)
        BindNumber(MotionDurationBox, "mod.FreeCameraExtras.MotionDuration", 0.0, 600.0)
        BindNumber(MotionTargetHeightBox, "mod.FreeCameraExtras.MotionTargetHeight", -5.0, 5.0)
        BindNumber(KeyframeSegmentBox, "mod.FreeCameraExtras.KeyframeSegmentSeconds", 0.2, 60.0)
        BindNumber(VmdScaleBox, "mod.FreeCameraExtras.VmdCameraScale", 0.001, 10.0)
        BindNumber(VmdFovBiasBox, "mod.FreeCameraExtras.VmdCameraFovBias", -60.0, 60.0)
        BindNumber(MmdMotionScaleBox, "mod.FreeCameraExtras.VmdMotionScale", 0.0, 500.0, scale:=100)
        BindNumber(MmdMusicGainBox, "mod.FreeCameraExtras.MmdMusicGain", 0.0, 200.0, scale:=100)
        BindNumber(MmdSeekBox, "mod.FreeCameraExtras.MmdSeekSeconds", 0.5, 60.0)
        For Each slot In SlotControls
            BindNumber(slot.Width, "mod.FreeCameraExtras.CharacterOutlineSlots[active].Width", 0.0, 1.0, slot.Index)
            BindNumber(slot.Intensity, "mod.FreeCameraExtras.CharacterOutlineSlots[active].Intensity", 1.0, 100.0, slot.Index)
            BindNumber(slot.Opacity, "mod.FreeCameraExtras.CharacterOutlineSlots[active].Opacity", 0.0, 100.0, slot.Index, scale:=100)
        Next
    End Sub

    Private Sub BindNumber(box As MyTextBox, key As String, minimum As Double, maximum As Double, Optional slot As Integer = -1, Optional scale As Double = 1)
        AddHandler box.LostKeyboardFocus, Async Sub(sender, e) Await CommitNumberAsync(box, key, minimum, maximum, slot, scale)
    End Sub

    Private Sub BindHotkeys()
        BindHotkey(OutlineHotkeyBox, "mod.FreeCameraExtras.CharacterOutlineHotkey")
        BindHotkey(PauseWorldHotkeyBox, "mod.WorldPauseToggleHotkey")
        BindHotkey(FreeCameraHotkeyBox, "mod.FreeCameraToggleHotkey")
        For Each entry In MmdHotkeys
            BindHotkey(HotkeyBoxes(entry.Key), entry.Key)
        Next
        For Each slot In SlotControls
            AddHandler slot.Color.LostKeyboardFocus, Async Sub(sender, e) Await CommitSlotColorAsync(slot)
        Next
    End Sub

    Private Sub BindHotkey(box As MyTextBox, key As String)
        AddHandler box.LostKeyboardFocus, Async Sub(sender, e) Await CommitHotkeyAsync(box, key)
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

            DisableDitherToggle.SetChecked(IsTrue(modSection, "disableDitherEnabled"), False)
            FreeCameraToggle.SetChecked(IsTrue(modSection, "freeCameraEnabled"), False)
            PauseGameToggle.SetChecked(IsTrue(modSection, "pauseGameInFreeCamera"), False)
            MovementSpeedBox.Text = NumberText(modSection, "freeCameraMovementSpeed")
            FieldOfViewBox.Text = NumberText(modSection, "freeCameraFieldOfView")
            FreeCameraHotkeyBox.Text = DesktopRpc.ValueText(modSection, "freeCameraToggleHotkey")
            PauseWorldHotkeyBox.Text = DesktopRpc.ValueText(modSection, "worldPauseToggleHotkey")

            OutlineToggle.SetChecked(IsTrue(extras, "characterOutlineEnabled"), False)
            OutlineHotkeyBox.Text = DesktopRpc.ValueText(extras, "characterOutlineHotkey")
            LoadSlots(extras)

            FollowCharacterToggle.SetChecked(IsTrue(extras, "followCharacter"), False)
            GlobalFovToggle.SetChecked(IsTrue(extras, "globalFovEnabled"), False)
            GlobalFieldOfViewBox.Text = NumberText(extras, "globalFieldOfView")
            MouseLookToggle.SetChecked(IsTrue(extras, "mouseLook"), False)
            MouseInvertYToggle.SetChecked(IsTrue(extras, "mouseInvertY"), False)
            MouseSensitivityBox.Text = NumberText(extras, "mouseSensitivity")
            SmoothingBox.Text = NumberText(extras, "smoothing", 100)
            MotionSpeedBox.Text = NumberText(extras, "motionSpeed")
            OrbitSpeedBox.Text = NumberText(extras, "orbitSpeed")
            MotionDurationBox.Text = NumberText(extras, "motionDuration")
            MotionTargetHeightBox.Text = NumberText(extras, "motionTargetHeight")
            KeyframeSegmentBox.Text = NumberText(extras, "keyframeSegmentSeconds")
            KeyframeLoopToggle.SetChecked(IsTrue(extras, "keyframeLoop"), False)
            SavedCameraFile = DesktopRpc.ValueText(extras, "vmdCameraFile")
            VmdCameraFileBox.Text = SavedCameraFile
            VmdScaleBox.Text = NumberText(extras, "vmdCameraScale")
            VmdFovBiasBox.Text = NumberText(extras, "vmdCameraFovBias")
            VmdLoopToggle.SetChecked(IsTrue(extras, "vmdCameraLoop"), False)

            MmdEnabledToggle.SetChecked(IsTrue(extras, "mmdEnabled"), False)
            MmdBodyToggle.SetChecked(IsTrue(extras, "vmdBodyEnabled"), False)
            MmdTerrainToggle.SetChecked(IsTrue(extras, "vmdTerrainEnabled"), False)
            MmdFaceToggle.SetChecked(IsTrue(extras, "vmdFaceEnabled"), False)
            MmdMusicToggle.SetChecked(IsTrue(extras, "mmdMusicEnabled"), False)
            MmdOverlayToggle.SetChecked(IsTrue(extras, "mmdOverlayEnabled"), False)
            MmdOverlayVisibleToggle.SetChecked(IsTrue(extras, "mmdOverlayVisible"), False)
            MmdLoopToggle.SetChecked(IsTrue(extras, "mmdLoop"), False)
            MmdPerActorAnchorToggle.SetChecked(IsTrue(extras, "vmdPerActorAnchor"), False)
            MmdSquadFollowToggle.SetChecked(IsTrue(extras, "vmdSquadFollow"), False)
            MmdMotionScaleBox.Text = NumberText(extras, "vmdMotionScale", 100)
            MmdMusicGainBox.Text = NumberText(extras, "mmdMusicGain", 100)
            MmdSeekBox.Text = NumberText(extras, "mmdSeekSeconds")

            SelectByTag(MotionPresetCombo, DesktopRpc.ValueText(extras, "motionPreset"))
            SelectByTag(MmdClothCombo, DesktopRpc.ValueText(extras, "vmdClothMode"))
            For Each entry In MmdHotkeys
                Dim text = DesktopRpc.ValueText(extras, ConfigKeyOf(entry.Key))
                HotkeyBoxes(entry.Key).Text = If(text.Length > 0, text, entry.Fallback)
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
            slot.Enabled.SetChecked(IsTrue(source, "enabled"), False)
            slot.Color.Text = DesktopRpc.ValueText(source, "color")
            slot.Width.Text = NumberText(source, "width")
            slot.Intensity.Text = NumberText(source, "intensity")
            slot.Opacity.Text = NumberText(source, "opacity", 100)
        Next
    End Sub

    Private Async Function LoadWorksAsync() As Task
        Dim previous = TryCast(MmdWorkCombo.SelectedValue, String)
        Works.Clear()
        Works.AddRange(DesktopRpc.Items(Await Backend.CallAsync("mmd.list")))
        MmdWorkCombo.Items.Clear()
        For Each work In Works
            MmdWorkCombo.Items.Add(New MyComboBoxItem With {
                .Content = DesktopRpc.ValueText(work, "name"),
                .Tag = DesktopRpc.ValueText(work, "folder")
            })
        Next
        Dim defaultWork = DesktopRpc.Field(DesktopRpc.Field(Await Backend.CallAsync("config.get"), "mod"), "freeCameraExtras")
        Dim folder = DesktopRpc.ValueText(defaultWork, "mmdWork")
        If Works.Count > 0 Then
            If String.IsNullOrEmpty(previous) Then previous = folder
            Dim match = MmdWorkCombo.Items.Cast(Of MyComboBoxItem)().FirstOrDefault(Function(item) Equals(item.Tag, previous))
            MmdWorkCombo.SelectedValue = If(match IsNot Nothing, match.Tag,
                DirectCast(MmdWorkCombo.Items(0), MyComboBoxItem).Tag)
        End If
        MmdDefaultWorkText.Text = If(folder.Length > 0, $"默认作品：{folder}", "尚未设置默认作品。")
        Dim paths = Await Backend.CallAsync("paths.info")
        MmdLibraryPathText.Text = "作品库目录：" & DesktopRpc.ValueText(paths, "mmdLibraryRoot")
    End Function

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
        Dim outline = OutlineToggle.Checked
        OutlineHotkeyBox.IsEnabled = outline
        For Each slot In SlotControls
            slot.Enabled.IsEnabled = outline
            slot.Color.IsEnabled = outline AndAlso slot.Enabled.Checked
            slot.Width.IsEnabled = outline AndAlso slot.Enabled.Checked
            slot.Intensity.IsEnabled = outline AndAlso slot.Enabled.Checked
            slot.Opacity.IsEnabled = outline AndAlso slot.Enabled.Checked
        Next

        Dim free = FreeCameraToggle.Checked
        FollowCharacterToggle.IsEnabled = free
        PauseGameToggle.IsEnabled = free
        PauseWorldHotkeyBox.IsEnabled = free AndAlso PauseGameToggle.Checked
        FreeCameraHotkeyBox.IsEnabled = free
        MovementSpeedBox.IsEnabled = free
        FieldOfViewBox.IsEnabled = free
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
        GlobalFieldOfViewBox.IsEnabled = GlobalFovToggle.Checked

        Dim mmd = MmdEnabledToggle.Checked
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
        MmdMotionScaleBox.IsEnabled = mmd
        MmdMusicGainBox.IsEnabled = mmd
        MmdSeekBox.IsEnabled = mmd
        For Each entry In MmdHotkeys
            HotkeyBoxes(entry.Key).IsEnabled = mmd
        Next
        MmdWorkCombo.IsEnabled = mmd
        MmdImportButton.IsEnabled = mmd
        MmdSetDefaultButton.IsEnabled = mmd
        MmdOffsetButton.IsEnabled = mmd
        MmdDeleteButton.IsEnabled = mmd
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

    Private Async Function OnToggleAsync(user As Boolean, key As String, box As MyCheckBox, slot As Integer) As Task
        If Not user OrElse Loading Then Return
        SyncEnabledState()
        Dim desired = box.Checked
        Await Backend.RunAsync(Async Function()
            Try
                Await PatchSlotAsync(key, desired, slot)
            Catch
                box.SetChecked(Not desired, False)
                SyncEnabledState()
                Throw
            End Try
        End Function)
    End Function

    Private Async Function CommitNumberAsync(box As MyTextBox, key As String, minimum As Double, maximum As Double, slot As Integer, scale As Double) As Task
        If Loading Then Return
        Dim parsed As Double
        If Not Double.TryParse(box.Text.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, parsed) OrElse
           Not Double.IsFinite(parsed) OrElse parsed < minimum OrElse parsed > maximum Then
            Hint($"请输入 {minimum} 到 {maximum} 之间的数值。", HintType.Red)
            Await ReloadSafelyAsync()
            Return
        End If
        box.Text = parsed.ToString("0.###", CultureInfo.InvariantCulture)
        Await Backend.RunAsync(Async Function()
            Await PatchSlotAsync(key, parsed / scale, slot)
        End Function)
    End Function

    ''' <summary>描边颜色是六位 RGB 十六进制；Host 的 <c>ParseColor</c> 会在格式不对时抛错。</summary>
    Private Async Function CommitSlotColorAsync(slot As OutlineSlot) As Task
        If Loading Then Return
        Dim value = slot.Color.Text.Trim().TrimStart("#"c).ToUpperInvariant()
        If value.Length <> 6 OrElse Not value.All(AddressOf Uri.IsHexDigit) Then
            Hint("颜色必须是六位 RGB 十六进制值。", HintType.Red)
            Await ReloadSafelyAsync()
            Return
        End If
        slot.Color.Text = value
        Await Backend.RunAsync(Async Function()
            Await PatchSlotAsync("mod.FreeCameraExtras.CharacterOutlineSlots[active].Color", value, slot.Index)
        End Function)
    End Function

    Private Async Function CommitHotkeyAsync(box As MyTextBox, key As String) As Task
        If Loading Then Return
        Dim normalized As String = ""
        If Not HotkeyService.TryNormalize(box.Text, normalized) Then
            Hint("快捷键无效：请输入单个字母、数字、F1-F24 或 Ctrl/Alt/Shift/Win 组合。", HintType.Red)
            Await ReloadSafelyAsync()
            Return
        End If
        box.Text = normalized
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync(key, normalized)
        End Function)
    End Function

    Private Async Function BrowseVmdCameraAsync() As Task
        Dim picker As New OpenFileDialog With {
            .Filter = "VMD 镜头 (*.vmd)|*.vmd|所有文件 (*.*)|*.*",
            .Title = "选择 MMD 镜头 .vmd 文件"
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

    Private Function SelectedWorkFolder() As String
        Return TryCast(MmdWorkCombo.SelectedValue, String)
    End Function

    Private Async Function ImportWorkAsync() As Task
        Dim dialog As New MmdImportDialog()
        If dialog.ShowDialog() <> True Then Return
        Dim request = dialog.Request
        If request Is Nothing Then Return
        Await Backend.RunAsync(Async Function()
            Await Backend.CallAsync("mmd.import", New With {
                .name = request.Name,
                .motionPath = request.MotionPath,
                .cameraPath = request.CameraPath,
                .facePath = request.FacePath,
                .musicPath = request.MusicPath,
                .audioOffset = request.AudioOffset,
                .extraMotionPaths = request.ExtraMotionPaths,
                .extraFacePaths = request.ExtraFacePaths
            })
            Await LoadWorksAsync()
            Hint("作品已导入。", HintType.Green)
        End Function)
    End Function

    Private Async Function SetDefaultWorkAsync() As Task
        Dim folder = SelectedWorkFolder()
        If folder Is Nothing Then Return
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync("mod.FreeCameraExtras.MmdWork", folder)
            Await LoadWorksAsync()
        End Function)
    End Function

    ''' <summary>音乐偏移用输入框收集；取消或解析失败都不提交。</summary>
    Private Async Function SetAudioOffsetAsync() As Task
        Dim folder = SelectedWorkFolder()
        If folder Is Nothing Then Return
        Dim work = Works.FirstOrDefault(Function(item) DesktopRpc.ValueText(item, "folder") = folder)
        If work.ValueKind <> JsonValueKind.Object Then Return
        Dim current = DesktopRpc.Field(work, "audioOffset").GetDouble()
        Dim input = MyMsgBoxInput("音乐偏移", "请输入新的音乐偏移（秒，可为负）。",
            current.ToString("0.###", CultureInfo.InvariantCulture))
        If input Is Nothing Then Return
        Dim parsed As Double
        If Not Double.TryParse(input.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, parsed) Then
            Hint("音乐偏移必须是数值。", HintType.Red)
            Return
        End If
        Await Backend.RunAsync(Async Function()
            Await Backend.CallAsync("mmd.setAudioOffset", New With {.folder = folder, .audioOffset = parsed})
            Await LoadWorksAsync()
        End Function)
    End Function

    Private Async Function DeleteWorkAsync() As Task
        Dim folder = SelectedWorkFolder()
        If folder Is Nothing Then Return
        Dim dialog As New BeConfirmDialog("删除作品", {$"确定删除作品「{folder}」？该操作不可撤销。"}) With {.Danger = True}
        If dialog.ShowDialog() <> True Then Return
        Await Backend.RunAsync(Async Function()
            Await Backend.CallAsync("mmd.remove", New With {.folder = folder})
            Await LoadWorksAsync()
        End Function)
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
