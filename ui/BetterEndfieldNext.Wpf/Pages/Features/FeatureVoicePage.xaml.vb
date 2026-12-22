Imports System.Text.Json

''' <summary>
''' 配音语言：按角色指定语音包，全局语言不变。
''' <para>
''' 分区层级与字段对齐 WinUI3 版 <c>VoicePageScrollViewer</c>。角色清单走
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

    Private Shared ReadOnly LanguageDisplay As New Dictionary(Of String, String)(StringComparer.Ordinal) From {
        {"Chinese", "中文"}, {"English", "English"}, {"Japanese", "日本語"},
        {"Korean", "한국어"}, {"FollowGlobal", "跟随游戏"}
    }

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly LanguageBoxes As New List(Of MyRadioBox)
    ''' <summary>规则表：speaker → (显示名, 规范语言)。顺序即写入顺序。</summary>
    Private ReadOnly Rules As New List(Of VoiceRule)
    Private Loading As Boolean

    Private NotInheritable Class VoiceRule
        Public Speaker As String
        Public DisplayName As String
        Public Language As String
    End Class

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        CharacterCombo.SelectedValuePath = "Tag"
        LanguageBoxes.AddRange({LangChinese, LangEnglish, LangJapanese, LangKorean, LangFollow})
        For Each box In LanguageBoxes
            AddHandler box.Check, Sub(sender, e) SelectLanguage(DirectCast(sender, MyRadioBox))
        Next
        AddHandler RouterToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.VoiceRouterEnabled", RouterToggle)
        AddHandler NarrativeToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.ReplaceNarrativeVoice", NarrativeToggle)
        AddHandler CharacterCombo.SelectionChanged, Sub(sender, e) SyncLanguageFromRule()
        AddHandler AddRuleButton.Click, Async Sub(sender, e) Await AddRuleAsync()
        AddHandler ImportPackButton.Click, Async Sub(sender, e)
            Dim picker As New Microsoft.Win32.OpenFileDialog With {.Filter = "自定义语音包 (*.bevoice)|*.bevoice"}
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
            ParseRules(DesktopRpc.ValueText(modSection, "voiceLanguageRules"))
            BuildRules()
            ShowPacks(Await Backend.CallAsync("voice.listPacks"))
        Finally
            Loading = False
            SyncEnabledState()
        End Try
    End Function

    Private Sub ShowPacks(result As JsonElement)
        PackRows.Children.Clear()
        For Each pack In DesktopRpc.Items(result, "packs")
            Dim id = DesktopRpc.ValueText(pack, "id")
            Dim label = DesktopRpc.ValueText(pack, "name") & "  " & DesktopRpc.ValueText(pack, "version")
            Dim remove As New MyButton With {.Text = "移除", .Height = 30, .MinWidth = 64, .HorizontalAlignment = HorizontalAlignment.Right}
            AddHandler remove.Click, Async Sub(sender, e) Await UpdatePacksAsync("voice.removePack", New With {.id = id})
            PackRows.Children.Add(New BeRow(label, remove))
        Next
        EmptyPacks.Visibility = If(PackRows.Children.Count = 0, Visibility.Visible, Visibility.Collapsed)
    End Sub

    Private Async Function UpdatePacksAsync(method As String, args As Object) As Task
        Await Backend.RunAsync(Async Function()
            ShowPacks(Await Backend.CallAsync(method, args))
            Hint(If(method = "voice.importPack", "语音包已导入。", "语音包已移除。"), HintType.Green)
        End Function, PackSection)
    End Function

    Private Async Function LoadCharactersAsync() As Task
        Dim result = Await Backend.CallAsync("voice.listCharacters")
        Dim previous = TryCast(CharacterCombo.SelectedValue, String)
        CharacterCombo.Items.Clear()
        For Each character In DesktopRpc.Items(result, "characters")
            Dim displayName = DesktopRpc.ValueText(character, "displayName")
            CharacterCombo.Items.Add(New MyComboBoxItem With {.Content = displayName, .Tag = DesktopRpc.ValueText(character, "speaker")})
        Next
        If CharacterCombo.Items.Count > 0 Then
            CharacterCombo.SelectedValue = If(previous IsNot Nothing AndAlso CharacterCombo.Items.Cast(Of MyComboBoxItem).Any(
                Function(item) Equals(item.Tag, previous)), previous, DirectCast(CharacterCombo.Items(0), MyComboBoxItem).Tag)
        End If
    End Function

    ''' <summary>解析 <c>speaker=Language</c> 文本；分隔符与别名容忍度对齐 WinUI3 的 <c>TryNormalizeVoiceLanguageRules</c>。</summary>
    Private Sub ParseRules(source As String)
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
        If speaker = "*" Then Return "其他角色（默认规则）"
        For Each item In CharacterCombo.Items.Cast(Of MyComboBoxItem)()
            If Equals(item.Tag, speaker) Then Return item.Content.ToString()
        Next
        Return speaker
    End Function

    Private Sub BuildRules()
        RulesPanel.Children.Clear()
        EmptyHint.Visibility = If(Rules.Count = 0, Visibility.Visible, Visibility.Collapsed)
        For Each rule In Rules
            Dim row As New Grid With {.Margin = New Thickness(0, 0, 0, 8)}
            row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
            row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
            row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})

            Dim nameText As New TextBlock With {
                .Text = rule.DisplayName, .FontWeight = FontWeights.SemiBold,
                .VerticalAlignment = VerticalAlignment.Center, .TextTrimming = TextTrimming.CharacterEllipsis
            }
            row.Children.Add(nameText)

            Dim languageText As New TextBlock With {
                .Text = DisplayOf(rule.Language), .VerticalAlignment = VerticalAlignment.Center,
                .Margin = New Thickness(12, 0, 12, 0), .MinWidth = 72
            }
            Grid.SetColumn(languageText, 1)
            row.Children.Add(languageText)

            Dim removeButton As New MyButton With {
                .Text = "删除", .Height = 30, .MinWidth = 64, .Padding = New Thickness(10, 0, 10, 0)
            }
            Grid.SetColumn(removeButton, 2)
            Dim speaker = rule.Speaker
            AddHandler removeButton.Click, Async Sub(sender, e) Await RemoveRuleAsync(speaker)
            row.Children.Add(removeButton)

            RulesPanel.Children.Add(row)
        Next
    End Sub

    Private Shared Function DisplayOf(language As String) As String
        Dim text As String = Nothing
        Return If(LanguageDisplay.TryGetValue(language, text), text, language)
    End Function

    ''' <summary>MyRadioBox 没有 GroupName，手动保证同一时刻只选中一个。</summary>
    Private Sub SelectLanguage(chosen As MyRadioBox)
        For Each box In LanguageBoxes
            If Not ReferenceEquals(box, chosen) Then box.SetChecked(False, False)
        Next
        chosen.SetChecked(True, False)
    End Sub

    Private Function SelectedLanguage() As String
        Dim chosen = LanguageBoxes.FirstOrDefault(Function(box) box.Checked)
        Return If(chosen Is Nothing, Nothing, chosen.Tag.ToString())
    End Function

    ''' <summary>切角色时把单选切到该角色已有规则的语言，没有规则则回到「跟随游戏」。</summary>
    Private Sub SyncLanguageFromRule()
        Dim speaker = TryCast(CharacterCombo.SelectedValue, String)
        If speaker Is Nothing Then Return
        Dim existing = Rules.FirstOrDefault(Function(rule) String.Equals(rule.Speaker, speaker, StringComparison.OrdinalIgnoreCase))
        Dim target = If(existing Is Nothing, "FollowGlobal", existing.Language)
        Dim box = LanguageBoxes.FirstOrDefault(Function(item) Equals(item.Tag, target))
        If box IsNot Nothing Then SelectLanguage(box)
    End Sub

    ''' <summary>未启用按角色配音时，下方规则区整体不可用（对齐 WinUI3 的 IsEnabled 绑定）。</summary>
    Private Sub SyncEnabledState()
        Dim enabled = RouterToggle.Checked
        NarrativeToggle.IsEnabled = enabled
        CharacterCombo.IsEnabled = enabled
        AddRuleButton.IsEnabled = enabled
        For Each box In LanguageBoxes
            box.IsEnabled = enabled
        Next
    End Sub

    Private Async Function OnToggleAsync(user As Boolean, key As String, box As MyCheckBox) As Task
        If Not user OrElse Loading Then Return
        SyncEnabledState()
        Dim desired = box.Checked
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.PatchAsync(key, desired)
            Catch
                box.SetChecked(Not desired, False)
                SyncEnabledState()
                Throw
            End Try
        End Function)
    End Function

    Private Async Function AddRuleAsync() As Task
        Dim speaker = TryCast(CharacterCombo.SelectedValue, String)
        Dim language = SelectedLanguage()
        If speaker Is Nothing OrElse language Is Nothing Then
            Hint("请先选择角色与配音语言。", HintType.Red)
            Return
        End If
        Await CommitRulesAsync(speaker, language)
    End Function

    Private Async Function RemoveRuleAsync(speaker As String) As Task
        Await CommitRulesAsync(speaker, Nothing)
    End Function

    Private Async Function CommitRulesAsync(speaker As String, language As String) As Task
        Await Backend.RunAsync(Async Function()
            Dim entries = Rules.Where(Function(rule) Not String.Equals(rule.Speaker, speaker, StringComparison.OrdinalIgnoreCase)).
                Select(Function(rule) $"{rule.Speaker}={rule.Language}").ToList()
            If language IsNot Nothing Then entries.Add($"{speaker}={language}")
            Await Backend.PatchAsync("mod.VoiceLanguageRules", String.Join(vbCrLf, entries))
            If language Is Nothing Then
                Rules.RemoveAll(Function(rule) String.Equals(rule.Speaker, speaker, StringComparison.OrdinalIgnoreCase))
            Else
                Upsert(speaker, language)
                Hint($"{ResolveName(speaker)} 将使用 {DisplayOf(language)}。", HintType.Green)
            End If
            BuildRules()
            SyncLanguageFromRule()
        End Function, Me)
    End Function
End Class
