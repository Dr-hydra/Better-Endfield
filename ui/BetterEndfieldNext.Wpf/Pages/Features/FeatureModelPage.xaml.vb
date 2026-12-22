Imports System.Globalization
Imports System.Text.Json

''' <summary>
''' 开屏：登录场景的视觉效果、角色模型与四阶段动画。
''' <para>
''' 分区层级与字段对齐 WinUI3 版 <c>ModelPageScrollViewer</c>。角色与动作目录走
''' <c>actions.listPresets</c>，选定预设走 <c>actions.selectPreset</c>，其余走
''' <c>config.patch</c>。
''' </para>
''' </summary>
Partial Public Class FeatureModelPage
    Inherits Grid

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly Characters As New List(Of JsonElement)
    Private ColorPicker As BeColorPicker
    Private Loading As Boolean

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        CharacterCombo.SelectedValuePath = "Tag"
        ActionCombo.SelectedValuePath = "Tag"
        AddHandler LogoThemeToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.LogoThemeEnabled", LogoThemeToggle)
        AddHandler ReplacementToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.ModelReplacementEnabled", ReplacementToggle)
        AddHandler FinalLoopToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.FinalLoop", FinalLoopToggle)
        AddHandler ForceLoopToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.ForceLoop", ForceLoopToggle)
        AddHandler CrossfadeToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.UseCrossfade", CrossfadeToggle)
        AddHandler CharacterCombo.SelectionChanged, Async Sub(sender, e) Await OnCharacterChangedAsync()
        AddHandler ActionCombo.SelectionChanged, Async Sub(sender, e) Await OnActionChangedAsync()
        BindNumber(StartYawBox, "mod.StartYaw", -360.0, 360.0)
        BindNumber(TurnDurationBox, "mod.TurnDuration", 0.1, 15.0)
        BindNumber(ScaleBox, "mod.Scale", 0.5, 2.0)
        BindNumber(LeanSampleBox, "mod.ForwardLeanSample", 0.0, 5.0)
        BindNumber(SitLoopSpeedBox, "mod.SitLoopSpeed", 0.1, 4.0)
        BindNumber(SitSpecialSpeedBox, "mod.SitSpecialSpeed", 0.1, 4.0)
        BindNumber(SitToWalkSpeedBox, "mod.SitToWalkSpeed", 0.1, 4.0)
        BindNumber(FinalSpeedBox, "mod.FinalSpeed", 0.1, 4.0)
        BindNumber(LoopStartBox, "mod.LoopStart", 0.0, 30.0)
        BindNumber(LoopEndBox, "mod.LoopEnd", 0.05, 60.0)
        BindNumber(CrossfadeDurationBox, "mod.CrossfadeDuration", 0.01, 10.0)
    End Sub

    Private Sub BindNumber(box As MyTextBox, key As String, minimum As Double, maximum As Double)
        AddHandler box.LostKeyboardFocus, Async Sub(sender, e) Await CommitNumberAsync(box, key, minimum, maximum)
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Characters.Clear()
            Characters.AddRange(DesktopRpc.Items(Await Backend.CallAsync("actions.listPresets")))

            Dim snapshot = Await Backend.CallAsync("config.get")
            Dim modSection = DesktopRpc.Field(snapshot, "mod")
            LogoThemeToggle.SetChecked(IsTrue(modSection, "logoThemeEnabled"), False)
            ReplacementToggle.SetChecked(IsTrue(modSection, "modelReplacementEnabled"), False)
            FinalLoopToggle.SetChecked(IsTrue(modSection, "finalLoop"), False)
            ForceLoopToggle.SetChecked(IsTrue(modSection, "forceLoop"), False)
            CrossfadeToggle.SetChecked(IsTrue(modSection, "useCrossfade"), False)
            StartYawBox.Text = NumberText(modSection, "startYaw")
            TurnDurationBox.Text = NumberText(modSection, "turnDuration")
            ScaleBox.Text = NumberText(modSection, "scale")
            LeanSampleBox.Text = NumberText(modSection, "forwardLeanSample")
            SitLoopSpeedBox.Text = NumberText(modSection, "sitLoopSpeed")
            SitSpecialSpeedBox.Text = NumberText(modSection, "sitSpecialSpeed")
            SitToWalkSpeedBox.Text = NumberText(modSection, "sitToWalkSpeed")
            FinalSpeedBox.Text = NumberText(modSection, "finalSpeed")
            LoopStartBox.Text = NumberText(modSection, "loopStart")
            LoopEndBox.Text = NumberText(modSection, "loopEnd")
            CrossfadeDurationBox.Text = NumberText(modSection, "crossfadeDuration")

            BuildColorPicker(DesktopRpc.ValueText(modSection, "logoThemeColor"))
            BuildCharacterCombo(DesktopRpc.ValueText(modSection, "character"))
            BuildActionCombo(DesktopRpc.ValueText(modSection, "finalAction"))
        Finally
            Loading = False
            SyncEnabledState()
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

    Private Sub BuildColorPicker(hex As String)
        Dim initial = If(hex.Length = 7 AndAlso hex.StartsWith("#"c), hex, "#FFC928")
        If ColorPicker Is Nothing Then
            ColorPicker = New BeColorPicker(initial)
            AddHandler ColorPicker.ColorChanged, Async Sub(value) Await OnColorChangedAsync(value)
            ColorPickerHost.Children.Add(ColorPicker)
        Else
            ColorPicker.LoadExternal(initial)
        End If
    End Sub

    Private Sub BuildCharacterCombo(currentId As String)
        CharacterCombo.Items.Clear()
        For Each character In Characters
            CharacterCombo.Items.Add(New MyComboBoxItem With {
                .Content = DesktopRpc.ValueText(character, "displayName"),
                .Tag = DesktopRpc.ValueText(character, "id")
            })
        Next
        Dim match = CharacterCombo.Items.Cast(Of MyComboBoxItem)().FirstOrDefault(
            Function(item) Equals(item.Tag, currentId))
        If CharacterCombo.Items.Count > 0 Then
            CharacterCombo.SelectedValue = If(match IsNot Nothing, match.Tag, DirectCast(CharacterCombo.Items(0), MyComboBoxItem).Tag)
        End If
    End Sub

    ''' <summary>动作列表跟随所选角色；优先保留原选择，否则用该角色的默认动作。</summary>
    Private Sub BuildActionCombo(preferredActionId As String)
        ActionCombo.Items.Clear()
        Dim character = SelectedCharacter()
        If character.ValueKind <> JsonValueKind.Object Then
            ClearActionMetadata()
            Return
        End If
        Dim actions = DesktopRpc.Items(character, "actions").ToList()
        For Each action In actions
            ActionCombo.Items.Add(New MyComboBoxItem With {
                .Content = DesktopRpc.ValueText(action, "displayName"),
                .Tag = DesktopRpc.ValueText(action, "id")
            })
        Next
        If actions.Count = 0 Then
            ClearActionMetadata()
            Return
        End If
        Dim defaultId = DesktopRpc.ValueText(character, "defaultActionId")
        Dim chosen = actions.FirstOrDefault(Function(action) DesktopRpc.ValueText(action, "id") = preferredActionId)
        If chosen.ValueKind = JsonValueKind.Undefined Then
            chosen = actions.FirstOrDefault(Function(action) DesktopRpc.ValueText(action, "id") = defaultId)
        End If
        If chosen.ValueKind = JsonValueKind.Undefined Then chosen = actions(0)
        ActionCombo.SelectedValue = DesktopRpc.ValueText(chosen, "id")
        ShowActionMetadata(chosen)
    End Sub

    Private Function SelectedCharacter() As JsonElement
        Dim id = TryCast(CharacterCombo.SelectedValue, String)
        If id Is Nothing Then Return Nothing
        Return Characters.FirstOrDefault(Function(item) DesktopRpc.ValueText(item, "id") = id)
    End Function

    Private Function SelectedAction() As JsonElement
        Dim character = SelectedCharacter()
        If character.ValueKind <> JsonValueKind.Object Then Return Nothing
        Dim id = TryCast(ActionCombo.SelectedValue, String)
        If id Is Nothing Then Return Nothing
        Return DesktopRpc.Items(character, "actions").FirstOrDefault(
            Function(item) DesktopRpc.ValueText(item, "id") = id)
    End Function

    Private Sub ShowActionMetadata(action As JsonElement)
        Dim duration = DesktopRpc.Field(action, "duration")
        ActionDurationText.Text = If(duration.ValueKind = JsonValueKind.Number,
            $"动画原始时长：{duration.GetDouble().ToString("0.###", CultureInfo.InvariantCulture)} 秒",
            "动画原始时长：未知（首次播放后自动读取）")
        Dim nativeLoop = DesktopRpc.Field(action, "nativeLoop").ValueKind = JsonValueKind.True
        ActionDescriptionText.Text = $"资源哈希：{DesktopRpc.ValueText(action, "pathHash")} · 原生 LoopTime：{If(nativeLoop, "是", "否")}"

        Dim character = SelectedCharacter()
        If character.ValueKind = JsonValueKind.Object Then
            PresetDetailsText.Text =
                $"Sit loop: {DesktopRpc.ValueText(DesktopRpc.Field(character, "sitLoop"), "displayName")}" & vbCrLf &
                $"Sit special: {DesktopRpc.ValueText(DesktopRpc.Field(character, "sitSpecial"), "displayName")}" & vbCrLf &
                $"Sit to walk: {DesktopRpc.ValueText(DesktopRpc.Field(character, "sitToWalk"), "displayName")}"
        End If
    End Sub

    Private Sub ClearActionMetadata()
        ActionDurationText.Text = ""
        ActionDescriptionText.Text = ""
        PresetDetailsText.Text = ""
    End Sub

    Private Async Function OnCharacterChangedAsync() As Task
        If Loading Then Return
        '换角色后动作列表要重建；沿用新角色的默认动作。
        Dim character = SelectedCharacter()
        Dim defaultId = If(character.ValueKind = JsonValueKind.Object,
            DesktopRpc.ValueText(character, "defaultActionId"), "")
        Loading = True
        Try
            BuildActionCombo(defaultId)
        Finally
            Loading = False
        End Try
        Await OnActionChangedAsync()
    End Function

    ''' <summary>换动作时把循环开关复位成该动作的原生设定（对齐 WinUI3 的 <c>FinalActionComboBox_SelectionChanged</c>）。</summary>
    Private Async Function OnActionChangedAsync() As Task
        Dim action = SelectedAction()
        If action.ValueKind <> JsonValueKind.Object Then
            ClearActionMetadata()
            Return
        End If
        ShowActionMetadata(action)
        If Loading Then Return
        Dim saved As Boolean = False
        Await Backend.RunAsync(Async Function()
            Await SelectPresetAsync(False)
            saved = True
            FinalLoopToggle.SetChecked(DesktopRpc.Field(action, "nativeLoop").ValueKind = JsonValueKind.True, False)
            ForceLoopToggle.SetChecked(False, False)
            CrossfadeToggle.SetChecked(False, False)
            SyncEnabledState()
        End Function, Me)
        If Not saved AndAlso Not Backend.Closing Then Await Backend.RunAsync(AddressOf LoadAsync)
    End Function

    Private Async Function SelectPresetAsync(enable As Boolean) As Task
        Await Backend.CallAsync("actions.selectPreset", New With {
            .characterId = TryCast(CharacterCombo.SelectedValue, String),
            .actionId = TryCast(ActionCombo.SelectedValue, String),
            .enableReplacement = enable, .resetLoop = Not enable
        })
    End Function

    Private Async Function PatchQuietlyAsync(key As String, value As Object) As Task
        Await Backend.RunAsync(Async Function()
            Await Backend.PatchAsync(key, value)
        End Function)
    End Function

    Private Async Function OnColorChangedAsync(hex As String) As Task
        If Loading Then Return
        Await PatchQuietlyAsync("mod.LogoThemeColor", hex)
    End Function

    ''' <summary>未启用对应总开关时，下方控件整体不可用（对齐 WinUI3 的 IsEnabled 绑定）。</summary>
    Private Sub SyncEnabledState()
        If ColorPicker IsNot Nothing Then ColorPicker.IsEnabled = LogoThemeToggle.Checked
        Dim replace = ReplacementToggle.Checked
        CharacterCombo.IsEnabled = replace
        ActionCombo.IsEnabled = replace
        StartYawBox.IsEnabled = replace
        TurnDurationBox.IsEnabled = replace
        ScaleBox.IsEnabled = replace
        LeanSampleBox.IsEnabled = replace
        SitLoopSpeedBox.IsEnabled = replace
        SitSpecialSpeedBox.IsEnabled = replace
        SitToWalkSpeedBox.IsEnabled = replace
        FinalSpeedBox.IsEnabled = replace
        FinalLoopToggle.IsEnabled = replace
        ForceLoopToggle.IsEnabled = replace
        CrossfadeToggle.IsEnabled = replace
        Dim crossfade = replace AndAlso CrossfadeToggle.Checked
        LoopStartBox.IsEnabled = crossfade
        LoopEndBox.IsEnabled = crossfade
        CrossfadeDurationBox.IsEnabled = crossfade
    End Sub

    Private Async Function OnToggleAsync(user As Boolean, key As String, box As MyCheckBox) As Task
        If Not user OrElse Loading Then Return
        SyncEnabledState()
        Dim desired = box.Checked
        Await Backend.RunAsync(Async Function()
            Try
                If key = "mod.ModelReplacementEnabled" AndAlso desired AndAlso ActionCombo.SelectedValue IsNot Nothing Then
                    Await SelectPresetAsync(True)
                Else
                    Await Backend.PatchAsync(key, desired)
                End If
            Catch
                box.SetChecked(Not desired, False)
                SyncEnabledState()
                Throw
            End Try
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

    ''' <summary>校验失败后回读后端值；RPC 未连接时静默跳过，不抛未捕获异常。</summary>
    Private Async Function ReloadSafelyAsync() As Task
        If Not Backend.Connected Then Return
        Await Backend.RunAsync(AddressOf LoadAsync)
    End Function

End Class
