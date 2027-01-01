Imports System.Text.Json

''' <summary>
''' 配音语言：按角色指定语音包，全局语言不变。
''' <para>
''' 配置字段对齐 WinUI3 版 <c>VoicePageScrollViewer</c>。角色清单走
''' <c>voice.listCharacters</c>（Host 投影出 id / speaker / displayName），规则以
''' <c>speaker=Language</c> 逐行序列化进 <c>mod.VoiceLanguageRules</c>；开关
''' <c>mod.VoiceRouterEnabled</c> 与 <c>mod.ReplaceNarrativeVoice</c> 走 <c>config.patch</c>。
''' </para>
''' </summary>
Partial Public Class FeatureVoicePage
    Inherits Grid

    ''' <summary>语言别名到规范名的映射，与 WinUI3 的 <c>VoiceLanguageNames</c> 一致。</summary>
    Private Shared ReadOnly LanguageAliases As New Dictionary(Of String, String)(StringComparer.OrdinalIgnoreCase) From {
        {"Chinese", "Chinese"}, {"CN", "Chinese"}, {"ZH", "Chinese"},
        {"English", "English"}, {"EN", "English"},
        {"Japanese", "Japanese"}, {"JP", "Japanese"}, {"JA", "Japanese"},
        {"Korean", "Korean"}, {"KR", "Korean"}, {"KO", "Korean"},
        {"FollowGlobal", "FollowGlobal"}, {"Global", "FollowGlobal"}, {"Default", "FollowGlobal"}
    }

    Private ReadOnly Backend As DesktopRpc
    ''' <summary>规则表：speaker → (显示名, 规范语言)。顺序即写入顺序。</summary>
    Private ReadOnly Rules As New List(Of VoiceRule)
    Private Unrecognized As String() = Array.Empty(Of String)()
    Private Loading As Boolean

    Private NotInheritable Class VoiceRule
        Public Speaker As String
        Public DisplayName As String
        Public Language As String
    End Class

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        RulesCard.Title = TrSource(RulesCard.Title)
        PacksCard.Title = TrSource(PacksCard.Title)
        ConfiguredCard.Title = TrSource(ConfiguredCard.Title)
        AddHandler RouterToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.VoiceRouterEnabled", RouterToggle)
        AddHandler NarrativeToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.ReplaceNarrativeVoice", NarrativeToggle)
        AddHandler CharacterCombo.SelectionChanged, Sub() If Not Loading Then SyncLanguageFromRule()
        AddHandler AddRuleButton.Click, Async Sub(sender, e) Await AddRuleAsync()
        AddHandler ImportPackButton.Click, Async Sub(sender, e)
            Dim picker As New Microsoft.Win32.OpenFileDialog With {
                .Title = TrSource("导入 .bevoice"), .Filter = TrSource("自定义语音包") & " (*.bevoice)|*.bevoice"}
            If picker.ShowDialog(Window.GetWindow(Me)) = True Then
                Await UpdatePacksAsync("voice.importPack", New With {.path = picker.FileName})
            End If
        End Sub
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Dim snapshot = Await Backend.CallAsync("config.get")
            Dim modSection = DesktopRpc.Field(snapshot, "mod")
            RouterToggle.SetChecked(DesktopRpc.Field(modSection, "voiceRouterEnabled").ValueKind = JsonValueKind.True, False)
            NarrativeToggle.SetChecked(DesktopRpc.Field(modSection, "replaceNarrativeVoice").ValueKind = JsonValueKind.True, False)
            Await LoadCharactersAsync()
            ParseRules(modSection)
            BuildRules()
            SyncLanguageFromRule()
            ShowPacks(Await Backend.CallAsync("voice.listPacks"))
        Finally
            Loading = False
        End Try
    End Function

    Private Sub ShowPacks(result As JsonElement)
        Dim packs = DesktopRpc.Items(result, "packs").ToArray()
        PackRows.Children.Clear()
        Dim enabledCount As Integer = 0
        For index As Integer = 0 To packs.Length - 1
            Dim pack = packs(index)
            If DesktopRpc.Field(pack, "enabled").ValueKind <> JsonValueKind.False Then enabledCount += 1
            PackRows.Children.Add(PackRow(pack, index, packs.Length))
        Next
        PackSummary.Text = If(packs.Length = 0, TrSource("暂无自定义语音包。"),
            TrFormat("Voice.PackSummary", enabledCount, packs.Length))
    End Sub

    Private Function PackRow(pack As JsonElement, index As Integer, count As Integer) As DockPanel
        Dim id = DesktopRpc.ValueText(pack, "id")
        Dim title = DesktopRpc.ValueText(pack, "name")
        Dim enabled = DesktopRpc.Field(pack, "enabled").ValueKind <> JsonValueKind.False
        Dim total = DesktopRpc.ValueText(pack, "entryCount")
        Dim active = DesktopRpc.ValueText(pack, "effectiveCount")
        Dim detail = If(enabled, TrFormat("Voice.PackActive", active, total),
                        If(total = "1", Tr("Voice.PackDisabledSingle"), TrFormat("Voice.PackDisabled", total)))
        If DesktopRpc.Field(pack, "needsRecovery").ValueKind = JsonValueKind.True Then detail = Tr("Voice.PackRecovery")
        Dim row As New DockPanel With {.Margin = New Thickness(0, 12, 0, 0)}
        Dim actions As New StackPanel With {.Orientation = Orientation.Horizontal, .VerticalAlignment = VerticalAlignment.Center}
        DockPanel.SetDock(actions, Dock.Right)
        row.Children.Add(actions)
        Dim toggle As New CheckBox With {.IsChecked = enabled, .VerticalAlignment = VerticalAlignment.Center,
            .Margin = New Thickness(4, 0, 8, 0),
            .ToolTip = TrFormat(If(enabled, "Voice.DisablePack", "Voice.EnablePack"), title)}
        toggle.SetResourceReference(StyleProperty, "UiCompactToggle")
        Automation.AutomationProperties.SetName(toggle, title)
        AddHandler toggle.Click, Async Sub(sender, e)
            Await UpdatePacksAsync("voice.setPackEnabled",
                New With {.id = id, .enabled = toggle.IsChecked.GetValueOrDefault()}, toggle)
        End Sub
        actions.Children.Add(toggle)
        actions.Children.Add(MovePackButton(id, title, -1, index > 0))
        actions.Children.Add(MovePackButton(id, title, 1, index < count - 1))
        Dim remove = RemoveButton("移除")
        Automation.AutomationProperties.SetName(remove, TrSource("移除") & " " & title)
        remove.Margin = New Thickness(6, 0, 0, 0)
        AddHandler remove.Click, Async Sub(sender, e) Await UpdatePacksAsync("voice.removePack", New With {.id = id})
        actions.Children.Add(remove)

        Dim rank As New TextBlock With {.Text = (index + 1).ToString("00"), .MinWidth = 28,
            .VerticalAlignment = VerticalAlignment.Center, .FontWeight = FontWeights.SemiBold}
        rank.SetResourceReference(TextBlock.ForegroundProperty, "UiSecondaryForeground")
        DockPanel.SetDock(rank, Dock.Left)
        row.Children.Add(rank)
        Dim info As New StackPanel With {.VerticalAlignment = VerticalAlignment.Center, .Margin = New Thickness(0, 0, 8, 0)}
        Dim nameLabel As New TextBlock With {.Text = title, .FontWeight = FontWeights.SemiBold,
            .TextTrimming = TextTrimming.CharacterEllipsis, .ToolTip = title & vbCrLf & id}
        nameLabel.SetValue(PreserveUserTextProperty, True)
        info.Children.Add(nameLabel)
        Dim meta As New TextBlock With {.Text = DesktopRpc.ValueText(pack, "version") & "  ·  " & detail,
            .FontSize = 12, .Margin = New Thickness(0, 2, 0, 0), .TextTrimming = TextTrimming.CharacterEllipsis}
        meta.SetValue(PreserveUserTextProperty, True)
        meta.ToolTip = meta.Text
        meta.SetResourceReference(TextBlock.ForegroundProperty, "UiSecondaryForeground")
        info.Children.Add(meta)
        row.Children.Add(info)
        Return row
    End Function

    Private Function MovePackButton(id As String, title As String, shift As Integer, available As Boolean) As Button
        Dim label = Tr(If(shift < 0, "Voice.MoveUp", "Voice.MoveDown"))
        Dim button As New Button With {.Height = 30, .Width = 32, .Padding = New Thickness(0),
            .Margin = New Thickness(4, 0, 0, 0), .IsEnabled = available, .ToolTip = label}
        button.SetResourceReference(StyleProperty, "UiActionButton")
        Automation.AutomationProperties.SetName(button, label & " " & title)
        Dim arrow As New Shapes.Path With {
            .Data = Geometry.Parse(If(shift < 0, "M1,7 L7,1 L13,7", "M1,1 L7,7 L13,1")),
            .StrokeThickness = 1.8, .StrokeLineJoin = PenLineJoin.Round, .IsHitTestVisible = False}
        arrow.SetBinding(Shapes.Shape.StrokeProperty, New Binding("Foreground") With {.Source = button})
        button.Content = arrow
        AddHandler button.Click, Async Sub(sender, e)
            Await UpdatePacksAsync("voice.movePack", New With {.id = id, .shift = shift})
        End Sub
        Return button
    End Function

    Private Async Function UpdatePacksAsync(method As String, args As Object, Optional toggle As CheckBox = Nothing) As Task
        Await Backend.RunAsync(Async Function()
            Try
                Dim result = Await Backend.CallAsync(method, args)
                ShowPacks(result)
                If DesktopRpc.Field(result, "cleanupPending").ValueKind = JsonValueKind.True Then
                    Hint(Tr("Voice.PackCleanup"), HintType.Blue)
                    Return
                End If
            Catch ex As Exception
                If toggle IsNot Nothing Then toggle.IsChecked = Not toggle.IsChecked.GetValueOrDefault()
                If Not Backend.Closing Then Hint(TrSource(ex.Message), HintType.Red)
                Return
            End Try
            Hint(Tr("Voice.PackSaved"), HintType.Green)
        End Function, PackSection)
    End Function

    Private Async Function LoadCharactersAsync() As Task
        Dim result = Await Backend.CallAsync("voice.listCharacters")
        Dim previous = TryCast(CharacterCombo.SelectedValue, String)
        CharacterCombo.Items.Clear()
        For Each character In DesktopRpc.Items(result, "characters")
            Dim speaker = DesktopRpc.ValueText(character, "speaker")
            Dim label = If(speaker = "*", TrSource("其他角色（默认规则）"),
                           LocalizedCharacterName(DesktopRpc.ValueText(character, "id"), DesktopRpc.ValueText(character, "displayName")))
            Dim item As New MyComboBoxItem With {.Content = label, .Tag = speaker}
            item.SetResourceReference(StyleProperty, "MyComboBoxItem")
            CharacterCombo.Items.Add(item)
        Next
        If CharacterCombo.Items.Count > 0 Then
            CharacterCombo.SelectedValue = If(previous IsNot Nothing AndAlso CharacterCombo.Items.Cast(Of MyComboBoxItem).Any(
                Function(item) Equals(item.Tag, previous)), previous, DirectCast(CharacterCombo.Items(0), MyComboBoxItem).Tag)
        End If
    End Function

    ''' <summary>解析 <c>speaker=Language</c> 文本；分隔符与别名容忍度对齐 WinUI3 的 <c>TryNormalizeVoiceLanguageRules</c>。</summary>
    Private Sub ParseRules(snapshot As JsonElement)
        Dim source = DesktopRpc.ValueText(snapshot, "voiceLanguageRules")
        Unrecognized = DesktopRpc.ValueText(snapshot, "unrecognizedVoiceRules").
            Split({vbCr, vbLf}, StringSplitOptions.RemoveEmptyEntries)
        Rules.Clear()
        If String.IsNullOrWhiteSpace(source) Then Return
        For Each entry In source.Split({vbCr, vbLf, ","c, ";"c}, StringSplitOptions.RemoveEmptyEntries Or StringSplitOptions.TrimEntries)
            Dim equals = entry.IndexOf("="c)
            Dim colon = entry.IndexOf(":"c)
            Dim separator = If(equals >= 0 AndAlso colon >= 0, Math.Min(equals, colon), Math.Max(equals, colon))
            If separator <= 0 OrElse separator >= entry.Length - 1 Then Continue For
            Dim speaker = entry.Substring(0, separator).Trim()
            Dim language = entry.Substring(separator + 1).Trim()
            Dim canonical As String = Nothing
            If Not LanguageAliases.TryGetValue(language, canonical) Then Continue For
            Upsert(speaker, canonical)
        Next
    End Sub

    ''' <summary>同一 speaker 再次添加时更新现有规则，不新增条目。</summary>
    Private Sub Upsert(speaker As String, language As String)
        Dim existing = Rules.FirstOrDefault(Function(rule) String.Equals(rule.Speaker, speaker, StringComparison.OrdinalIgnoreCase))
        If existing Is Nothing Then
            Rules.Add(New VoiceRule With {.Speaker = speaker, .DisplayName = ResolveName(speaker), .Language = language})
        Else
            existing.Language = language
        End If
    End Sub

    Private Function ResolveName(speaker As String) As String
        If speaker = "*" Then Return TrSource("其他角色（默认规则）")
        For Each item In CharacterCombo.Items.Cast(Of MyComboBoxItem)()
            If String.Equals(CStr(item.Tag), speaker, StringComparison.OrdinalIgnoreCase) Then Return item.Content.ToString()
        Next
        Return speaker
    End Function

    Private Shared Function RemoveButton(label As String) As Button
        Dim button As New Button With {
            .Content = TrSource(label), .Height = 30, .MinWidth = 76, .Padding = New Thickness(14, 0, 14, 0)}
        button.SetResourceReference(StyleProperty, "UiDangerButton")
        Return button
    End Function

    Private Shared Function EntryRow(label As String, detail As String, remove As Button) As DockPanel
        Dim row As New DockPanel With {.Margin = New Thickness(0, 6, 0, 0)}
        DockPanel.SetDock(remove, Dock.Right)
        row.Children.Add(remove)
        Dim value As New TextBlock With {
            .Text = detail, .VerticalAlignment = VerticalAlignment.Center, .Margin = New Thickness(12, 0, 16, 0),
            .MinWidth = 88, .MaxWidth = 150, .TextTrimming = TextTrimming.CharacterEllipsis, .ToolTip = detail}
        value.SetResourceReference(TextBlock.ForegroundProperty, "UiSecondaryForeground")
        DockPanel.SetDock(value, Dock.Right)
        row.Children.Add(value)
        row.Children.Add(New TextBlock With {
            .Text = label, .FontWeight = FontWeights.SemiBold, .VerticalAlignment = VerticalAlignment.Center,
            .TextTrimming = TextTrimming.CharacterEllipsis, .ToolTip = label})
        Return row
    End Function

    Private Sub BuildRules()
        Dim total = Rules.Count + Unrecognized.Length
        ConfiguredCard.Title = TrFormat("Voice.Configured", total)
        RulesPanel.Children.Clear()
        EmptyHint.Visibility = If(total = 0, Visibility.Visible, Visibility.Collapsed)
        For Each rule In Rules
            Dim remove = RemoveButton("删除")
            Dim speaker = rule.Speaker
            AddHandler remove.Click, Async Sub() Await CommitRulesAsync(speaker, Nothing)
            RulesPanel.Children.Add(EntryRow(rule.DisplayName, DisplayOf(rule.Language), remove))
        Next
        For Each row In Unrecognized
            Dim remove = RemoveButton("删除")
            AddHandler remove.Click, Async Sub() Await CommitRulesAsync(Nothing, Nothing, row)
            RulesPanel.Children.Add(EntryRow(row, Tr("Voice.Unrecognized"), remove))
        Next
    End Sub

    Private Shared Function DisplayOf(language As String) As String
        Return Tr("Voice." & language, language)
    End Function

    Private Function SelectedLanguage() As String
        Dim chosen = LanguagePanel.Children.OfType(Of RadioButton)().FirstOrDefault(Function(box) box.IsChecked.GetValueOrDefault())
        Return TryCast(chosen?.Tag, String)
    End Function

    ''' <summary>切角色时把单选切到该角色已有规则的语言，没有规则则回到「跟随游戏」。</summary>
    Private Sub SyncLanguageFromRule()
        Dim speaker = TryCast(CharacterCombo.SelectedValue, String)
        If speaker Is Nothing Then Return
        Dim existing = Rules.FirstOrDefault(Function(rule) String.Equals(rule.Speaker, speaker, StringComparison.OrdinalIgnoreCase))
        Dim target = If(existing Is Nothing, "FollowGlobal", existing.Language)
        Dim box = LanguagePanel.Children.OfType(Of RadioButton)().FirstOrDefault(Function(item) Equals(item.Tag, target))
        If box IsNot Nothing Then box.IsChecked = True
    End Sub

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

    Private Async Function AddRuleAsync() As Task
        Dim speaker = TryCast(CharacterCombo.SelectedValue, String)
        Dim language = SelectedLanguage()
        If speaker Is Nothing OrElse language Is Nothing Then
            Hint(TrSource("请先选择角色与配音语言。"), HintType.Red)
            Return
        End If
        Await CommitRulesAsync(speaker, language)
    End Function

    Private Async Function CommitRulesAsync(speaker As String, language As String, Optional removeRaw As String = Nothing) As Task
        Await Backend.RunAsync(Async Function()
            ' 只提交本次编辑，其他角色以 Host 最新读取的设置为准。
            Dim edit As Object = If(removeRaw Is Nothing,
                CObj(New With {.speaker = speaker, .language = language}), New With {.removeRaw = removeRaw})
            ParseRules(Await Backend.PatchAsync("mod.VoiceLanguageRules", edit))
            BuildRules()
            SyncLanguageFromRule()
            If language IsNot Nothing Then Hint(TrFormat("Voice.Saved", ResolveName(speaker), DisplayOf(language)), HintType.Green)
        End Function, RuleSection)
    End Function
End Class
