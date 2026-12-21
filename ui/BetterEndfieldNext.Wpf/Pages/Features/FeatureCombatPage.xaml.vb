Imports System.Globalization
Imports System.IO
Imports System.Text.Json

''' <summary>
''' 战斗数据：记录战斗伤害并按角色、技能和伤害类型汇总。
''' <para>
''' 分区层级与字段对齐 WinUI3 版 <c>CombatPageScrollViewer</c>。记录列表走 <c>combat.list</c>
''' （每条带 <c>startedAt</c> 与参战角色，供日期与队伍筛选），明细走 <c>combat.analyze</c>
''' （按 <c>useRdps</c> 切口径），删除走 <c>combat.remove</c>，文件夹走 <c>combat.openFolder</c>；
''' 网页解析走进程内 <see cref="ToyAnalysisWindow"/>，与 WinUI3 一致。
''' </para>
''' </summary>
Partial Public Class FeatureCombatPage
    Inherits Grid

    ''' <summary>技能类别名与配色，对齐 <c>CombatSkillCategories</c>。</summary>
    Private Shared ReadOnly SkillNames As String() = {"普攻", "战技", "终结技", "连携技", "被动", "其他"}
    Private Shared ReadOnly SkillColors As String() = {"#D3D8E1", "#43C9FF", "#FF6741", "#AA82FF", "#5BD68B", "#8F98AA"}

    ''' <summary>rDPS 贡献类别名与配色，对齐 <c>CombatRdpsCategories</c>。</summary>
    Private Shared ReadOnly RdpsNames As String() = {
        "直伤", "攻击力", "增伤", "异常增伤", "增幅", "暴击", "独立乘区",
        "脆弱", "承伤", "减防", "减抗", "法术强度", "其他"}
    Private Shared ReadOnly RdpsColors As String() = {
        "#D3D8E1", "#FFCE52", "#43C9FF", "#FF6A3D", "#C084FC", "#F06292", "#2DD4BF",
        "#FF9148", "#A3E635", "#57D99B", "#3B82F6", "#8B5CF6", "#8F98AA"}

    Private Const BarWidth As Double = 240.0

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly Sessions As New List(Of JsonElement)
    Private ReadOnly Filters As New List(Of MyComboBox)
    Private SelectedId As String
    Private Loading As Boolean

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        Filters.AddRange({Filter1, Filter2, Filter3, Filter4})
        For Each combo In Filters
            combo.SelectedValuePath = "Tag"
            AddHandler combo.SelectionChanged, Sub(sender, e) ApplyFilters()
        Next
        AddHandler StatsToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.CombatStatsEnabled", StatsToggle)
        AddHandler HideDamageNumbersToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.HideDamageNumbers", HideDamageNumbersToggle)
        AddHandler OverlayToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.CombatOverlayEnabled", OverlayToggle)
        AddHandler OverlayVisibleToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.CombatOverlayVisible", OverlayVisibleToggle)
        AddHandler RdpsToggle.Change, Async Sub(sender, user) Await OnRdpsChangedAsync(user)
        AddHandler AutoSessionToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user, "mod.AutoDungeonSession", AutoSessionToggle)
        AddHandler ToggleHotkeyBox.LostKeyboardFocus, Async Sub(sender, e) Await CommitHotkeyAsync(ToggleHotkeyBox, "mod.CombatToggleHotkey")
        AddHandler OverlayHotkeyBox.LostKeyboardFocus, Async Sub(sender, e) Await CommitHotkeyAsync(OverlayHotkeyBox, "mod.CombatOverlayHotkey")
        AddHandler FromDateBox.LostKeyboardFocus, Sub(sender, e) ApplyFilters()
        AddHandler ToDateBox.LostKeyboardFocus, Sub(sender, e) ApplyFilters()
        AddHandler RefreshButton.Click, Async Sub(sender, e) Await ReloadSafelyAsync()
        AddHandler FolderButton.Click, Async Sub(sender, e) Await OpenFolderAsync()
        AddHandler WebButton.Click, Sub(sender, e) OpenWeb()
        AddHandler AnalyzeButton.Click, Async Sub(sender, e) Await AnalyzeSelectedAsync()
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Dim snapshot = Await Backend.CallAsync("config.get")
            Dim modSection = DesktopRpc.Field(snapshot, "mod")
            StatsToggle.SetChecked(IsTrue(modSection, "combatStatsEnabled"), False)
            HideDamageNumbersToggle.SetChecked(IsTrue(modSection, "hideDamageNumbers"), False)
            OverlayToggle.SetChecked(IsTrue(modSection, "combatOverlayEnabled"), False)
            OverlayVisibleToggle.SetChecked(IsTrue(modSection, "combatOverlayVisible"), False)
            RdpsToggle.SetChecked(IsTrue(modSection, "combatRdpsDisplay"), False)
            AutoSessionToggle.SetChecked(IsTrue(modSection, "autoDungeonSession"), False)
            ToggleHotkeyBox.Text = DesktopRpc.ValueText(modSection, "combatToggleHotkey")
            OverlayHotkeyBox.Text = DesktopRpc.ValueText(modSection, "combatOverlayHotkey")

            Sessions.Clear()
            Sessions.AddRange(DesktopRpc.Items(Await Backend.CallAsync("combat.list")))
            BuildFilters()
            ApplyFilters()
        Finally
            Loading = False
        End Try
    End Function

    Private Shared Function IsTrue(section As JsonElement, key As String) As Boolean
        Return DesktopRpc.Field(section, key).ValueKind = JsonValueKind.True
    End Function

    ''' <summary>筛选下拉的候选来自全部记录的参战角色；已选值在重建后尽量保留。</summary>
    Private Sub BuildFilters()
        Dim names = Sessions.SelectMany(Function(record) DesktopRpc.Items(record, "characters")).
            Select(Function(character) DesktopRpc.ValueText(character, "displayName")).
            Where(Function(name) name.Length > 0).Distinct(StringComparer.Ordinal).
            OrderBy(Function(name) name, StringComparer.CurrentCulture).ToList()

        For index = 0 To Filters.Count - 1
            Dim combo = Filters(index)
            Dim previous = TryCast(combo.SelectedValue, String)
            combo.Items.Clear()
            combo.Items.Add(New MyComboBoxItem With {.Content = $"角色 {index + 1}", .Tag = ""})
            For Each candidate In names
                combo.Items.Add(New MyComboBoxItem With {.Content = candidate, .Tag = candidate})
            Next
            combo.SelectedValue = If(previous IsNot Nothing AndAlso names.Contains(previous), previous, "")
        Next
    End Sub

    ''' <summary>按日期范围与最多四个队伍角色筛选；记录需包含全部已选角色（对齐 WinUI3 的 ApplyCombatFilters）。</summary>
    Private Sub ApplyFilters()
        Dim from = ParseDate(FromDateBox.Text)
        Dim [to] = ParseDate(ToDateBox.Text)
        Dim chosen = Filters.Select(Function(combo) TryCast(combo.SelectedValue, String)).
            Where(Function(name) Not String.IsNullOrEmpty(name)).ToList()

        Dim filtered = Sessions.Where(Function(record)
            Dim started = ParseStartedAt(record)
            If from.HasValue AndAlso started.Date < from.Value.Date Then Return False
            If [to].HasValue AndAlso started.Date > [to].Value.Date Then Return False
            If chosen.Count = 0 Then Return True
            Dim participants = DesktopRpc.Items(record, "characters").
                Select(Function(character) DesktopRpc.ValueText(character, "displayName")).ToList()
            Return chosen.All(Function(name) participants.Contains(name, StringComparer.Ordinal))
        End Function).OrderByDescending(Function(record) ParseStartedAt(record)).ToList()

        BuildSessions(filtered)
    End Sub

    Private Shared Function ParseDate(text As String) As DateTime?
        Dim value As DateTime
        If String.IsNullOrWhiteSpace(text) Then Return Nothing
        If DateTime.TryParse(text.Trim(), CultureInfo.CurrentCulture, DateTimeStyles.None, value) Then Return value
        Return Nothing
    End Function

    Private Shared Function ParseStartedAt(record As JsonElement) As DateTime
        Dim raw = DesktopRpc.ValueText(record, "startedAt")
        Dim value As DateTimeOffset
        If DateTimeOffset.TryParse(raw, CultureInfo.InvariantCulture, DateTimeStyles.None, value) Then Return value.LocalDateTime
        Return DateTime.MinValue
    End Function

    Private Sub BuildSessions(records As List(Of JsonElement))
        SessionsPanel.Children.Clear()
        SessionsEmptyHint.Visibility = If(records.Count = 0, Visibility.Visible, Visibility.Collapsed)
        For Each record In records
            Dim id = DesktopRpc.ValueText(record, "id")
            Dim row As New Grid With {.Margin = New Thickness(0, 0, 0, 8)}
            row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
            row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
            row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})

            Dim info As New StackPanel With {.VerticalAlignment = VerticalAlignment.Center}
            Dim dateText As New TextBlock With {
                .Text = ParseStartedAt(record).ToString("yyyy-MM-dd HH:mm", CultureInfo.InvariantCulture),
                .FontWeight = FontWeights.SemiBold
            }
            Dim characters = DesktopRpc.Items(record, "characters").
                Select(Function(character) DesktopRpc.ValueText(character, "displayName"))
            Dim summaryText As New TextBlock With {
                .Text = String.Join(" · ", characters),
                .FontSize = 12, .TextTrimming = TextTrimming.CharacterEllipsis
            }
            summaryText.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushGray3")
            info.Children.Add(dateText)
            info.Children.Add(summaryText)
            row.Children.Add(info)

            Dim damageText As New TextBlock With {
                .Text = FormatNumber(DesktopRpc.Field(record, "totalDamage").GetDouble()),
                .FontSize = 17, .FontWeight = FontWeights.SemiBold,
                .VerticalAlignment = VerticalAlignment.Center, .Margin = New Thickness(12, 0, 12, 0)
            }
            Grid.SetColumn(damageText, 1)
            row.Children.Add(damageText)

            Dim buttons As New StackPanel With {.Orientation = Orientation.Horizontal, .VerticalAlignment = VerticalAlignment.Center}
            Dim viewButton As New MyButton With {.Text = "查看", .Height = 30, .MinWidth = 60, .Padding = New Thickness(10, 0, 10, 0), .Margin = New Thickness(0, 0, 8, 0)}
            AddHandler viewButton.Click, Async Sub(sender, e) Await SelectSessionAsync(id)
            buttons.Children.Add(viewButton)
            Dim deleteButton As New MyButton With {.Text = "删除", .Height = 30, .MinWidth = 60, .Padding = New Thickness(10, 0, 10, 0)}
            AddHandler deleteButton.Click, Async Sub(sender, e) Await RemoveSessionAsync(id)
            buttons.Children.Add(deleteButton)
            Grid.SetColumn(buttons, 2)
            row.Children.Add(buttons)

            SessionsPanel.Children.Add(row)
        Next
    End Sub

    ''' <summary>与 <c>CombatNumberFormatter.Format</c> 同一套中文单位换算。</summary>
    Private Shared Function FormatNumber(value As Double) As String
        Dim units = {"万", "×10万", "×100万", "×1000万", "亿", "×10亿", "×100亿", "×1000亿", "万亿", "×10万亿", "×100万亿", "×1000万亿"}
        Dim absolute = Math.Abs(value)
        If absolute < 10000 Then Return value.ToString("N0")
        Dim exponent = CInt(Math.Floor(Math.Log10(absolute)))
        If exponent >= 4 AndAlso exponent <= 15 Then
            Return $"{value / Math.Pow(10, exponent):0.##}{units(exponent - 4)}"
        End If
        Return $"{value / Math.Pow(10, exponent):0.##}×10^{exponent}"
    End Function

    Private Async Function SelectSessionAsync(id As String) As Task
        SelectedId = id
        Dim record = Sessions.FirstOrDefault(Function(item) DesktopRpc.ValueText(item, "id") = id)
        If record.ValueKind <> JsonValueKind.Object Then Return
        SelectedSessionText.Text = $"{ParseStartedAt(record):yyyy-MM-dd HH:mm} · {FormatNumber(DesktopRpc.Field(record, "totalDamage").GetDouble())}"
        AnalyzeButton.IsEnabled = True
        Await Backend.RunAsync(Async Function()
            Dim analysis = Await Backend.CallAsync("combat.analyze", New With {.id = id, .useRdps = RdpsToggle.Checked})
            BuildBreakdown(analysis)
        End Function)
    End Function

    ''' <summary>按当前口径重建图例与角色明细；每行是头像位 + 名称 + 分类条 + 伤害值。</summary>
    Private Sub BuildBreakdown(analysis As JsonElement)
        Dim useRdps = DesktopRpc.Field(analysis, "usesRdps").ValueKind = JsonValueKind.True
        Dim names = If(useRdps, RdpsNames, SkillNames)
        Dim colors = If(useRdps, RdpsColors, SkillColors)

        LegendPanel.Children.Clear()
        For index = 0 To names.Length - 1
            Dim item As New StackPanel With {.Orientation = Orientation.Horizontal, .Margin = New Thickness(0, 0, 16, 6)}
            Dim swatch As New Border With {.Width = 10, .Height = 10, .CornerRadius = New CornerRadius(2), .VerticalAlignment = VerticalAlignment.Center}
            swatch.Background = New Media.SolidColorBrush(CType(Media.ColorConverter.ConvertFromString(colors(index)), Media.Color))
            Dim label As New TextBlock With {.Text = names(index), .FontSize = 12, .Margin = New Thickness(6, 0, 0, 0)}
            label.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushGray3")
            item.Children.Add(swatch)
            item.Children.Add(label)
            LegendPanel.Children.Add(item)
        Next

        BreakdownPanel.Children.Clear()
        Dim characters = DesktopRpc.Items(analysis, "characters").ToList()
        BreakdownEmptyHint.Visibility = If(characters.Count = 0, Visibility.Visible, Visibility.Collapsed)
        If characters.Count = 0 Then Return

        Dim maximum = Math.Max(1.0, characters.Max(Function(character) DesktopRpc.Field(character, "damage").GetDouble()))
        For Each character In characters
            Dim damage = DesktopRpc.Field(character, "damage").GetDouble()
            Dim row As New Grid With {.Margin = New Thickness(0, 0, 0, 12)}
            row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
            row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})

            Dim body As New StackPanel
            Dim nameText As New TextBlock With {
                .Text = DesktopRpc.ValueText(character, "displayName"),
                .FontSize = 15, .FontWeight = FontWeights.SemiBold
            }
            body.Children.Add(nameText)

            Dim bar As New StackPanel With {.Orientation = Orientation.Horizontal, .Margin = New Thickness(0, 5, 0, 5)}
            Dim categories = DesktopRpc.Field(character, "damageByCategory")
            Dim typedTotal = 0.0
            If categories.ValueKind = JsonValueKind.Array Then
                For index = 0 To Math.Min(categories.GetArrayLength(), names.Length) - 1
                    typedTotal += Math.Max(0.0, categories(index).GetDouble())
                Next
            End If
            If typedTotal <= 0 Then
                bar.Children.Add(BuildSegment(BarWidth * damage / maximum, "#949EB1",
                    $"未分类：{FormatNumber(damage)}"))
            Else
                For index = 0 To Math.Min(categories.GetArrayLength(), names.Length) - 1
                    Dim amount = categories(index).GetDouble()
                    If amount <= 0 Then Continue For
                    bar.Children.Add(BuildSegment(BarWidth * damage / maximum * amount / typedTotal, colors(index),
                        $"{names(index)}：{FormatNumber(amount)}"))
                Next
            End If
            body.Children.Add(bar)

            Dim hitSummary As New TextBlock With {
                .Text = DesktopRpc.ValueText(character, "hitSummary"), .FontSize = 12
            }
            hitSummary.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushGray3")
            body.Children.Add(hitSummary)
            row.Children.Add(body)

            Dim damageText As New TextBlock With {
                .Text = FormatNumber(damage), .FontSize = 17, .FontWeight = FontWeights.SemiBold,
                .VerticalAlignment = VerticalAlignment.Top, .Margin = New Thickness(12, 0, 0, 0)
            }
            Grid.SetColumn(damageText, 1)
            row.Children.Add(damageText)

            BreakdownPanel.Children.Add(row)
        Next
    End Sub

    Private Shared Function BuildSegment(width As Double, color As String, tooltip As String) As Border
        Dim segment As New Border With {
            .Width = Math.Max(1.0, width), .Height = 8,
            .Background = New Media.SolidColorBrush(CType(Media.ColorConverter.ConvertFromString(color), Media.Color)),
            .ToolTip = tooltip
        }
        Return segment
    End Function

    Private Async Function RemoveSessionAsync(id As String) As Task
        Await Backend.RunAsync(Async Function()
            Await Backend.CallAsync("combat.remove", New With {.id = id})
            If SelectedId = id Then
                SelectedId = Nothing
                AnalyzeButton.IsEnabled = False
                SelectedSessionText.Text = "选择一条记录查看。"
                BreakdownPanel.Children.Clear()
                LegendPanel.Children.Clear()
            End If
            Await LoadAsync()
        End Function)
    End Function

    ''' <summary>切口径后明细要按新口径重算（对齐 WinUI3 的 <c>CombatRdpsDisplayToggle_Toggled</c>）。</summary>
    Private Async Function OnRdpsChangedAsync(user As Boolean) As Task
        If Not user OrElse Loading Then Return
        Dim desired = RdpsToggle.Checked
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.PatchAsync("mod.CombatRdpsDisplay", desired)
            Catch
                RdpsToggle.SetChecked(Not desired, False)
                Throw
            End Try
        End Function)
        If SelectedId IsNot Nothing Then Await SelectSessionAsync(SelectedId)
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

    ''' <summary>两个热键都不能与另一个相同（WinUI3 在保存前做的校验）。</summary>
    Private Async Function CommitHotkeyAsync(box As MyTextBox, key As String) As Task
        If Loading Then Return
        Dim normalized As String = ""
        If Not TryNormalizeHotkey(box.Text, normalized) Then
            Hint("战斗统计快捷键必须为 F1-F24、Ctrl+F1-F24 或单个字母/数字。", HintType.Red)
            Await ReloadSafelyAsync()
            Return
        End If
        Dim other = If(box Is ToggleHotkeyBox, OverlayHotkeyBox, ToggleHotkeyBox)
        If String.Equals(normalized, other.Text.Trim(), StringComparison.OrdinalIgnoreCase) Then
            Hint("记录开关和悬浮窗开关不能使用同一个快捷键。", HintType.Red)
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

    Private Async Function OpenFolderAsync() As Task
        Await Backend.RunAsync(Async Function()
            Dim result = Await Backend.CallAsync("combat.openFolder")
            Dim path = DesktopRpc.ValueText(result, "path")
            If path.Length > 0 Then
                Process.Start(New ProcessStartInfo(path) With {.UseShellExecute = True})
            End If
        End Function)
    End Function

    Private Sub OpenWeb()
        Try
            Process.Start(New ProcessStartInfo(BeActions.ToyAnalysisUrl) With {.UseShellExecute = True})
        Catch ex As Exception
            Hint(ex.Message, HintType.Red)
        End Try
    End Sub

    ''' <summary>把选中记录整份推给进程内 WebView2 解析窗口；链接不带数据，握手后分片发送。</summary>
    Private Async Function AnalyzeSelectedAsync() As Task
        If SelectedId Is Nothing Then Return
        Await Backend.RunAsync(Async Function()
            Dim record = Await Backend.CallAsync("combat.get", New With {.id = SelectedId})
            ToyAnalysisWindow.Open(BeActions.ToyAnalysisUrl, "combat", record.GetRawText())
        End Function)
    End Function

    ''' <summary>校验失败后回读后端值；RPC 未连接时静默跳过，不抛未捕获异常。</summary>
    Private Async Function ReloadSafelyAsync() As Task
        If Not Backend.Connected Then Return
        Await Backend.RunAsync(AddressOf LoadAsync)
    End Function

End Class
