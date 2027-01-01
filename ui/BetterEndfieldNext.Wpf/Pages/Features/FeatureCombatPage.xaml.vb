Imports BetterEndfieldNext.Core.Services
Imports System.Globalization
Imports System.Text.Json

Partial Public Class FeatureCombatPage
    Inherits Grid

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly Filters As MyComboBox()
    Private ReadOnly Expanded As New HashSet(Of String)(StringComparer.OrdinalIgnoreCase)
    Private Sessions As CombatHistoryEntry() = {}
    Private HistoryWarnings As String = ""
    Private HistoryUsesRdps As Boolean
    Private RefreshVersion As Integer
    Private Loading As Boolean
    Private UpdatingFilters As Boolean
    Private ShowAll As Boolean

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        Filters = {Filter1, Filter2, Filter3, Filter4}
        For Each combo In Filters
            combo.SelectedValuePath = "Tag"
            AddHandler combo.SelectionChanged, AddressOf FilterChanged
        Next
        For Each picker In {FromDate, ToDate}
            picker.Language = Markup.XmlLanguage.GetLanguage(LocalizationManager.CurrentLanguage)
            AddHandler picker.SelectedDateChanged, AddressOf FilterChanged
        Next
        BindToggle(StatsToggle, "mod.CombatStatsEnabled")
        BindToggle(HideDamageNumbersToggle, "mod.HideDamageNumbers")
        BindToggle(OverlayToggle, "mod.CombatOverlayEnabled")
        BindToggle(OverlayVisibleToggle, "mod.CombatOverlayVisible")
        BindToggle(RdpsToggle, "mod.CombatRdpsDisplay")
        BindToggle(AutoSessionToggle, "mod.AutoDungeonSession")
        BindHotkey(ToggleHotkeyBox, OverlayHotkeyBox, "mod.CombatToggleHotkey", "开始 / 停止记录")
        BindHotkey(OverlayHotkeyBox, ToggleHotkeyBox, "mod.CombatOverlayHotkey", "显示 / 隐藏悬浮窗")
        AddHandler RefreshButton.Click, Async Sub() Await Backend.RunAsync(AddressOf ReloadHistoryAsync)
        AddHandler FolderButton.Click, Async Sub()
            Await Backend.RunAsync(Async Function()
                Dim result = Await Backend.CallAsync("combat.openFolder")
                BeActions.OpenExternal(DesktopRpc.ValueText(result, "path"))
            End Function)
        End Sub
        ' TOY 只在默认浏览器打开。由用户自行选择需要上传的本地记录。
        AddHandler WebButton.Click, Sub() BeActions.OpenExternal(BeActions.ToyAnalysisUrl)
        AddHandler FilterButton.Click, Sub()
            FilterPanel.Visibility = If(FilterPanel.Visibility = Visibility.Visible, Visibility.Collapsed, Visibility.Visible)
            UpdateFilterButton()
        End Sub
        AddHandler ClearButton.Click, AddressOf ResetFilters
        AddHandler ExpandButton.Click, Sub()
            ShowAll = Not ShowAll
            ApplyFilters()
        End Sub
    End Sub

    Private Sub BindToggle(box As MyCheckBox, key As String)
        AddHandler box.Change, Async Sub(sender, user)
            If Loading OrElse Not user Then Return
            Dim desired = box.Checked
            Await Backend.RunAsync(Async Function()
                Try
                    Await Backend.PatchAsync(key, desired)
                Catch
                    box.SetChecked(Not desired, False)
                    Throw
                End Try
                If box Is RdpsToggle Then Await ReloadHistoryAsync()
            End Function, box)
        End Sub
    End Sub

    Private Sub BindHotkey(box As MyHotkeyBox, other As MyHotkeyBox, key As String, label As String)
        Automation.AutomationProperties.SetName(box, TrSource(label))
        AddHandler box.HotkeyCaptured, Async Sub(value)
            If Loading Then Return
            If value <> "NONE" AndAlso String.Equals(value, other.Hotkey, StringComparison.OrdinalIgnoreCase) Then
                Hint(Tr("Combat.KeyConflict"), HintType.Red)
                Return
            End If
            Await Backend.RunAsync(Async Function()
                Await Backend.PatchAsync(key, value)
                box.Hotkey = value
            End Function, box)
        End Sub
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Dim settings = DesktopRpc.Field(Await Backend.CallAsync("config.get"), "mod")
            StatsToggle.Checked = DesktopRpc.Field(settings, "combatStatsEnabled").ValueKind = JsonValueKind.True
            HideDamageNumbersToggle.Checked = DesktopRpc.Field(settings, "hideDamageNumbers").ValueKind = JsonValueKind.True
            OverlayToggle.Checked = DesktopRpc.Field(settings, "combatOverlayEnabled").ValueKind = JsonValueKind.True
            OverlayVisibleToggle.Checked = DesktopRpc.Field(settings, "combatOverlayVisible").ValueKind = JsonValueKind.True
            RdpsToggle.Checked = DesktopRpc.Field(settings, "combatRdpsDisplay").ValueKind = JsonValueKind.True
            AutoSessionToggle.Checked = DesktopRpc.Field(settings, "autoDungeonSession").ValueKind = JsonValueKind.True
            ToggleHotkeyBox.Hotkey = DesktopRpc.ValueText(settings, "combatToggleHotkey")
            OverlayHotkeyBox.Hotkey = DesktopRpc.ValueText(settings, "combatOverlayHotkey")
        Finally
            Loading = False
        End Try
        Await ReloadHistoryAsync()
    End Function

    Private Async Function ReloadHistoryAsync() As Task
        RefreshVersion += 1
        Dim request = RefreshVersion
        HistoryStatus.Text = Tr("Combat.Loading")
        Dim useRdps = RdpsToggle.Checked
        Dim items As New List(Of CombatHistoryEntry)
        Dim warnings As String = ""
        Try
            Dim cursor As String = ""
            Do
                Dim result = Await Backend.CallAsync("combat.listPage", New With {.useRdps = useRdps, .cursor = cursor})
                If request <> RefreshVersion Then Return
                items.AddRange(DesktopRpc.Field(result, "entries").Deserialize(Of CombatHistoryEntry())(DesktopRpc.JsonOptions))
                Dim unreadable = DesktopRpc.Field(result, "unreadable").GetInt32()
                Dim invalid = DesktopRpc.Field(result, "invalid").GetInt32()
                Dim unsupported = DesktopRpc.Field(result, "unsupported").GetInt32()
                warnings = If(unreadable + invalid + unsupported > 0,
                                     " · " & TrFormat("Combat.Skipped", unreadable, invalid, unsupported), "")
                cursor = DesktopRpc.ValueText(result, "cursor")
            Loop While Not String.IsNullOrEmpty(cursor)
            ShowHistory(items, useRdps, warnings)
        Catch
            If request <> RefreshVersion Then Return
            ' Keep the last complete snapshot, including its DPS mode. On
            ' first load the pages already received are still useful.
            If Sessions.Length = 0 AndAlso items.Count > 0 Then
                ShowHistory(items, useRdps, warnings)
            End If
            HistoryStatus.Text = Tr("Combat.Failed")
            Throw
        End Try
    End Function

    Private Sub ShowHistory(items As List(Of CombatHistoryEntry), useRdps As Boolean, warnings As String)
        Sessions = items.ToArray()
        HistoryUsesRdps = useRdps
        HistoryWarnings = warnings
        Expanded.IntersectWith(Sessions.Select(Function(entry) entry.Id))
        BuildFilters()
        ApplyFilters()
    End Sub

    Private Sub BuildFilters()
        Dim names As New Dictionary(Of String, String)(StringComparer.OrdinalIgnoreCase)
        For Each entry In Sessions
            For Each member In entry.Characters
                names.TryAdd(member.Id, CombatSessionRow.CharacterLabel(member.Id, member.DisplayName))
            Next
            For Each id In If(entry.Squad, Array.Empty(Of String)())
                names.TryAdd(id, CombatSessionRow.CharacterLabel(id, id))
            Next
        Next
        Dim options = names.OrderBy(Function(pair) pair.Value, StringComparer.CurrentCulture).ToArray()
        UpdatingFilters = True
        Try
            For i As Integer = 0 To Filters.Length - 1
                Dim combo = Filters(i)
                Dim previous = If(TryCast(combo.SelectedValue, String), "")
                combo.Items.Clear()
                AddChoice(combo, "", TrFormat("Combat.Operator", i + 1))
                For Each pair In options
                    AddChoice(combo, pair.Key, pair.Value)
                Next
                combo.SelectedValue = If(names.ContainsKey(previous), previous, "")
            Next
        Finally
            UpdatingFilters = False
        End Try
    End Sub

    Private Shared Sub AddChoice(combo As MyComboBox, id As String, label As String)
        Dim item As New MyComboBoxItem With {.Tag = id, .Content = label, .ToolTip = label}
        item.SetResourceReference(StyleProperty, "MyComboBoxItem")
        combo.Items.Add(item)
    End Sub

    Private Sub ResetFilters()
        UpdatingFilters = True
        Try
            FromDate.SelectedDate = Nothing
            ToDate.SelectedDate = Nothing
            For Each combo In Filters
                combo.SelectedIndex = 0
            Next
        Finally
            UpdatingFilters = False
        End Try
        FilterChanged()
    End Sub

    Private Sub FilterChanged()
        If UpdatingFilters Then Return
        ShowAll = False
        ApplyFilters()
    End Sub

    Private Sub UpdateFilterButton()
        Dim active = FromDate.SelectedDate.HasValue OrElse ToDate.SelectedDate.HasValue OrElse
                     Filters.Any(Function(combo) combo.SelectedIndex > 0)
        FilterButton.Content = If(FilterPanel.Visibility = Visibility.Visible, Tr("Combat.HideFilters"),
                                  If(active, Tr("Combat.Filtered"), TrSource("筛选")))
    End Sub

    Private Sub ApplyFilters()
        UpdateFilterButton()
        Dim firstDay = FromDate.SelectedDate.GetValueOrDefault(DateTime.MinValue).Date
        Dim lastDay = ToDate.SelectedDate.GetValueOrDefault(DateTime.MaxValue).Date
        Dim chosen = Filters.Select(Function(combo) TryCast(combo.SelectedValue, String)).
            Where(Function(id) Not String.IsNullOrEmpty(id)).Distinct(StringComparer.OrdinalIgnoreCase).ToArray()
        Dim matches = Sessions.Where(Function(entry)
            Dim day = entry.StartedAt.LocalDateTime.Date
            If day < firstDay OrElse day > lastDay Then Return False
            If chosen.Length = 0 Then Return True
            Dim team = CombatSessionRow.TeamIds(entry)
            Return chosen.All(Function(id) team.Contains(id, StringComparer.OrdinalIgnoreCase))
        End Function).ToArray()

        SessionsPanel.Children.Clear()
        HistoryStatus.Text = If(firstDay > lastDay, Tr("Combat.DateOrder"),
            If(Sessions.Length = 0, Tr("Combat.Empty"), If(matches.Length = 0, Tr("Combat.NoMatch"),
               TrFormat("Combat.Count", matches.Length, If(HistoryUsesRdps, "rDPS", "DPS")))))
        HistoryStatus.Text &= HistoryWarnings
        Const preview = 3
        ExpandButton.Visibility = If(matches.Length > preview, Visibility.Visible, Visibility.Collapsed)
        ExpandButton.Content = If(ShowAll, Tr("Combat.Less"), TrFormat("Combat.More", Math.Max(0, matches.Length - preview)))
        For Each entry In matches.Take(If(ShowAll, matches.Length, preview))
            SessionsPanel.Children.Add(New CombatSessionRow(entry, Expanded, AddressOf Backend.GetIconAsync, AddressOf RemoveSessionAsync))
        Next
    End Sub

    Private Async Function RemoveSessionAsync(id As String) As Task
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.CallAsync("combat.remove", New With {.id = id})
                ShowHistory(Sessions.Where(Function(item) item.Id <> id).ToList(), HistoryUsesRdps, HistoryWarnings)
            Catch ex As BetterEndfieldNext.Core.Rpc.RpcCallException
                Hint(TrSource(ex.Message), HintType.Red)
            End Try
            Await ReloadHistoryAsync()
        End Function, SessionsPanel)
    End Function
End Class
