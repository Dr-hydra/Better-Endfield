Imports System.Globalization
Imports System.Text.Json

''' <summary>
''' 开屏：登录场景的视觉效果、角色模型与四阶段动画。
''' <para>
''' 配置字段对齐 WinUI3 版 <c>ModelPageScrollViewer</c>。角色与动作目录走
''' <c>actions.listPresets</c>，选定预设走 <c>actions.selectPreset</c>，其余走
''' <c>config.patch</c>。
''' </para>
''' </summary>
Partial Public Class FeatureModelPage
    Inherits Grid

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly Characters As New List(Of JsonElement)
    Private ReadOnly Search As New MyTextBox With {.Height = 32, .Margin = New Thickness(6), .HintText = Tr("Model.Search")}
    Private ReadOnly NoResults As New TextBlock With {
        .Text = Tr("Model.NoResults"), .Margin = New Thickness(10, 2, 10, 8), .Visibility = Visibility.Collapsed}
    Private Loading As Boolean
    ' WPF converts SelectedValue to each candidate Tag type. Use string IDs throughout.
    Private Shared ReadOnly OriginalIds As String() = {"original:unset", "original:male", "original:female"}
    Private LastCustomId As String

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        Dim header As New StackPanel()
        header.Children.Add(Search)
        header.Children.Add(NoResults)
        ActionCombo.DropDownHeader = header
        Automation.AutomationProperties.SetName(Search, Search.HintText)
        AddHandler Search.TextChanged, AddressOf FilterActions
        AddHandler Search.PreviewKeyDown, AddressOf SearchKeyDown
        AddHandler ActionCombo.DropDownOpened, Sub()
            Dispatcher.BeginInvoke(Sub()
                If ActionCombo.IsDropDownOpen Then Search.Focus()
            End Sub, Threading.DispatcherPriority.Input)
        End Sub
        AddHandler ActionCombo.DropDownClosed, Sub() Search.Clear()
        AddHandler LogoColor.ColorSelected, Async Sub(rgb)
            Await Backend.RunAsync(Async Function()
                Await Backend.PatchAsync("mod.LogoThemeColor", "#" & rgb)
                LogoColor.SetColor(rgb)
            End Function)
        End Sub
        AddHandler LogoThemeToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.LogoThemeEnabled", LogoThemeToggle)
        AddHandler ReplacementToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.ModelReplacementEnabled", ReplacementToggle)
        AddHandler FinalLoopToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.FinalLoop", FinalLoopToggle)
        AddHandler ForceLoopToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.ForceLoop", ForceLoopToggle)
        AddHandler CrossfadeToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.UseCrossfade", CrossfadeToggle)
        AddHandler CharacterCombo.SelectionChanged, Async Sub(sender, e) Await OnCharacterChangedAsync()
        AddHandler ActionCombo.SelectionChanged, Async Sub(sender, e) Await OnActionChangedAsync()
        BindNumber(StartYawBox, "mod.StartYaw", -360.0, 360.0)
        BindNumber(TurnDurationBox, "mod.TurnDuration", 0.1, 15.0)
        BindNumber(ScaleBox, "mod.Scale", 0.05, 10.0)
        BindNumber(LeanSampleBox, "mod.ForwardLeanSample", 0.0, 5.0)
        BindNumber(SitLoopSpeedBox, "mod.SitLoopSpeed", 0.00000001, 10.0)
        BindNumber(SitSpecialSpeedBox, "mod.SitSpecialSpeed", 0.00000001, 10.0)
        BindNumber(SitToWalkSpeedBox, "mod.SitToWalkSpeed", 0.00000001, 10.0)
        BindNumber(FinalSpeedBox, "mod.FinalSpeed", 0.00000001, 10.0)
        ' 在三个输入框之间移动时仍在编辑同一个区间，离开后才整体提交。
        AddHandler LoopFields.LostKeyboardFocus, Async Sub(sender, e)
            If Not Loading AndAlso Not LoopFields.IsKeyboardFocusWithin Then Await CommitLoopAsync()
        End Sub
    End Sub

    Private Sub BindNumber(box As MyTextBox, key As String, minimum As Double, maximum As Double)
        Dim previous As String = Nothing
        AddHandler box.GotKeyboardFocus, Sub() previous = box.Text
        AddHandler box.LostKeyboardFocus, Async Sub(sender, e)
            If Not Loading AndAlso previous <> box.Text Then Await CommitNumberAsync(box, key, minimum, maximum, previous)
        End Sub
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
            ShowLoop(modSection)

            Dim logo = DesktopRpc.ValueText(modSection, "logoThemeColor")
            LogoColor.SetColor(If(String.IsNullOrWhiteSpace(logo), "FFC928", logo))
            LastCustomId = DesktopRpc.ValueText(modSection, "character")
            Dim original = DesktopRpc.Field(modSection, "originalTitleGender")
            BuildCharacterCombo(LastCustomId, If(original.ValueKind = JsonValueKind.Number, original.GetInt32(), -1))
            UpdateModelLayout()
            If SelectedOriginalGender() < 0 Then
                BuildActionCombo(DesktopRpc.ValueText(modSection, "finalAction"))
            Else
                ActionCombo.Items.Clear()
            End If
        Finally
            Loading = False
        End Try
    End Function

    Private Shared Function IsTrue(section As JsonElement, key As String) As Boolean
        Return DesktopRpc.Field(section, key).ValueKind = JsonValueKind.True
    End Function

    Private Shared Function NumberText(section As JsonElement, key As String) As String
        Dim value = DesktopRpc.Field(section, key)
        If value.ValueKind <> JsonValueKind.Number Then Return ""
        Return value.GetDouble().ToString("0.########", CultureInfo.InvariantCulture)
    End Function

    Private Shared Function Choice(label As String, id As String) As MyComboBoxItem
        Dim item As New MyComboBoxItem With {.Content = label, .Tag = id}
        item.SetResourceReference(StyleProperty, "MyComboBoxItem")
        Return item
    End Function

    Private Sub FilterActions()
        ' 仅修改候选项的可见性，过滤时不清空选择或提交预设。
        Dim found As Boolean
        Dim query = Search.Text.Trim()
        For Each item As MyComboBoxItem In ActionCombo.Items
            Dim visible = ActionNames.Matches(query, CStr(item.Content), CStr(item.ToolTip))
            item.Visibility = If(visible, Visibility.Visible, Visibility.Collapsed)
            item.IsEnabled = visible
            found = found OrElse visible
        Next
        NoResults.Visibility = If(found, Visibility.Collapsed, Visibility.Visible)
    End Sub

    Private Sub SearchKeyDown(sender As Object, e As KeyEventArgs)
        Select Case e.Key
            Case Key.Escape
                ActionCombo.IsDropDownOpen = False
            Case Key.Down, Key.Enter
                If e.Key = Key.Enter AndAlso String.IsNullOrWhiteSpace(Search.Text) Then
                    ActionCombo.IsDropDownOpen = False
                    e.Handled = True
                    Return
                End If
                Dim first = ActionCombo.Items.Cast(Of MyComboBoxItem)().FirstOrDefault(Function(item) item.IsEnabled)
                If first IsNot Nothing Then
                    If e.Key = Key.Enter Then
                        ActionCombo.SelectedItem = first
                        ActionCombo.IsDropDownOpen = False
                    Else
                        first.Focus()
                    End If
                End If
            Case Else
                Return
        End Select
        e.Handled = True
    End Sub

    Private Sub BuildCharacterCombo(currentId As String, originalGender As Integer)
        CharacterCombo.Items.Clear()
        CharacterCombo.Items.Add(Choice(Tr("Model.OriginalMale"), OriginalIds(1)))
        CharacterCombo.Items.Add(Choice(Tr("Model.OriginalFemale"), OriginalIds(2)))
        CharacterCombo.Items.Add(Choice(Tr("Model.OriginalUnset"), OriginalIds(0)))
        For Each character In Characters
            Dim id = DesktopRpc.ValueText(character, "id")
            CharacterCombo.Items.Add(Choice(LocalizedCharacterName(id, DesktopRpc.ValueText(character, "displayName")), id))
        Next
        If originalGender >= 0 AndAlso originalGender <= 2 Then
            CharacterCombo.SelectedValue = OriginalIds(originalGender)
        Else
            CharacterCombo.SelectedValue = currentId
            If CharacterCombo.SelectedIndex < 0 AndAlso Characters.Count > 0 Then
                CharacterCombo.SelectedValue = DesktopRpc.ValueText(Characters(0), "id")
            End If
        End If
    End Sub

    Private Function SelectedOriginalGender() As Integer
        Return Array.IndexOf(OriginalIds, TryCast(CharacterCombo.SelectedValue, String))
    End Function

    Private Sub UpdateModelLayout()
        Dim original = SelectedOriginalGender() >= 0
        CustomControls.Visibility = If(original, Visibility.Collapsed, Visibility.Visible)
        ActionField.Visibility = CustomControls.Visibility
        Grid.SetColumnSpan(CharacterField, If(original, 2, 1))
        CharacterField.Margin = New Thickness(0, 0, If(original, 0, 12), 0)
        CharacterCombo.ToolTip = If(original, Tr("Model.OriginalHint"), Nothing)
    End Sub

    ''' <summary>动作列表跟随所选角色；优先保留原选择，否则用该角色的默认动作。</summary>
    Private Sub BuildActionCombo(preferredActionId As String)
        Search.Clear()
        NoResults.Visibility = Visibility.Collapsed
        ActionCombo.Items.Clear()
        Dim character = SelectedCharacter()
        Dim actions = DesktopRpc.Items(character, "actions").ToList()
        Dim names As New Dictionary(Of String, Integer)(StringComparer.OrdinalIgnoreCase)
        For Each action In actions
            Dim id = DesktopRpc.ValueText(action, "id")
            Dim clip = ActionNames.ClipName(DesktopRpc.ValueText(action, "displayName"), id)
            Dim title = ActionNames.Infer(clip)
            Dim count = names.GetValueOrDefault(title) + 1
            names(title) = count
            Dim item = Choice(If(count = 1, title, $"{title} ({count})"), id)
            item.ToolTip = clip
            ActionCombo.Items.Add(item)
        Next
        If actions.Count = 0 Then Return
        Dim defaultId = DesktopRpc.ValueText(character, "defaultActionId")
        Dim chosen = actions.FirstOrDefault(Function(action) DesktopRpc.ValueText(action, "id") = preferredActionId)
        If chosen.ValueKind = JsonValueKind.Undefined Then
            chosen = actions.FirstOrDefault(Function(action) DesktopRpc.ValueText(action, "id") = defaultId)
        End If
        If chosen.ValueKind = JsonValueKind.Undefined Then chosen = actions(0)
        ActionCombo.SelectedValue = DesktopRpc.ValueText(chosen, "id")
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

    Private Async Function OnCharacterChangedAsync() As Task
        If Loading OrElse CharacterCombo.SelectedValue Is Nothing Then Return
        Dim gender = SelectedOriginalGender()
        Dim restore = gender < 0 AndAlso CustomControls.Visibility = Visibility.Collapsed AndAlso
                      Equals(CharacterCombo.SelectedValue, LastCustomId)
        UpdateModelLayout()
        If gender >= 0 OrElse restore Then
            Dim saved As Boolean = False
            Await Backend.RunAsync(Async Function()
                Await Backend.PatchAsync("mod.OriginalTitleGender", gender)
                saved = True
            End Function, Me)
            If restore OrElse Not saved Then Await ReloadSafelyAsync()
            Return
        End If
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
        ActionCombo.ToolTip = TryCast(ActionCombo.SelectedItem, MyComboBoxItem)?.ToolTip
        If Loading OrElse SelectedOriginalGender() >= 0 Then Return
        Dim action = SelectedAction()
        If action.ValueKind <> JsonValueKind.Object Then Return
        Dim saved As Boolean = False
        Await Backend.RunAsync(Async Function()
            Await SelectPresetAsync(False)
            LastCustomId = TryCast(CharacterCombo.SelectedValue, String)
            saved = True
            FinalLoopToggle.SetChecked(DesktopRpc.Field(action, "nativeLoop").ValueKind = JsonValueKind.True, False)
            ForceLoopToggle.SetChecked(False, False)
            CrossfadeToggle.SetChecked(False, False)
        End Function, Me)
        If Not saved AndAlso Not Backend.Closing Then Await Backend.RunAsync(AddressOf LoadAsync)
    End Function

    Private Async Function SelectPresetAsync(enable As Boolean) As Task
        Dim saved = Await Backend.CallAsync("actions.selectPreset", New With {
            .characterId = TryCast(CharacterCombo.SelectedValue, String),
            .actionId = TryCast(ActionCombo.SelectedValue, String),
            .enableReplacement = enable, .resetLoop = Not enable
        })
        ShowLoop(saved)
    End Function

    Private Async Function OnToggleAsync(user As Boolean, key As String, box As MyCheckBox) As Task
        If Not user OrElse Loading Then Return
        Dim desired = box.Checked
        Await Backend.RunAsync(Async Function()
            Try
                If key = "mod.ModelReplacementEnabled" AndAlso desired AndAlso
                    SelectedOriginalGender() < 0 AndAlso ActionCombo.SelectedValue IsNot Nothing Then
                    Await SelectPresetAsync(True)
                Else
                    Dim saved = Await Backend.PatchAsync(key, desired)
                    If key = "mod.UseCrossfade" Then ShowLoop(saved)
                End If
            Catch
                box.SetChecked(Not desired, False)
                Throw
            End Try
        End Function)
    End Function

    Private LastLoop As JsonElement

    Private Sub ShowLoop(snapshot As JsonElement)
        LastLoop = snapshot
        LoopStartBox.Text = NumberText(snapshot, "loopStart")
        LoopEndBox.Text = NumberText(snapshot, "loopEnd")
        CrossfadeDurationBox.Text = NumberText(snapshot, "crossfadeDuration")
    End Sub

    Private Shared Function ReadNumber(box As MyTextBox, minimum As Double, maximum As Double, ByRef value As Double) As Boolean
        If Double.TryParse(box.Text.Trim(), NumberStyles.Float, CultureInfo.InvariantCulture, value) AndAlso
           Double.IsFinite(value) AndAlso value >= minimum AndAlso value <= maximum Then Return True
        Hint(TrFormat("Camera.Range", minimum, maximum), HintType.Red)
        Return False
    End Function

    Private Async Function CommitLoopAsync() As Task
        If LastLoop.ValueKind <> JsonValueKind.Object Then Return
        If LoopStartBox.Text = NumberText(LastLoop, "loopStart") AndAlso
           LoopEndBox.Text = NumberText(LastLoop, "loopEnd") AndAlso
           CrossfadeDurationBox.Text = NumberText(LastLoop, "crossfadeDuration") Then Return
        Dim first As Double, last As Double, duration As Double
        If Not ReadNumber(LoopStartBox, 0, 30, first) OrElse Not ReadNumber(LoopEndBox, 0.05, 60, last) OrElse
           Not ReadNumber(CrossfadeDurationBox, 0.01, 30, duration) Then
            ShowLoop(LastLoop)
            Return
        End If
        Await Backend.RunAsync(Async Function()
            Try
                Dim saved = Await Backend.PatchAsync("mod.LoopRegion", New With {
                    .loopStart = first, .loopEnd = last, .crossfadeDuration = duration})
                ShowLoop(saved)
            Catch
                ShowLoop(LastLoop)
                Throw
            End Try
        End Function, LoopFields)
    End Function

    Private Async Function CommitNumberAsync(box As MyTextBox, key As String, minimum As Double, maximum As Double, previous As String) As Task
        Dim parsed As Double
        If Not ReadNumber(box, minimum, maximum, parsed) Then
            box.Text = previous
            Return
        End If
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.PatchAsync(key, parsed)
                box.Text = Math.Round(parsed, 8).ToString("0.########", CultureInfo.InvariantCulture)
            Catch
                box.Text = previous
                Throw
            End Try
        End Function, box)
    End Function

    ''' <summary>校验失败后回读后端值；RPC 未连接时静默跳过，不抛未捕获异常。</summary>
    Private Async Function ReloadSafelyAsync() As Task
        If Not Backend.Connected Then Return
        Await Backend.RunAsync(AddressOf LoadAsync)
    End Function

End Class
