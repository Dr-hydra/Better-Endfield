Imports BetterEndfieldNext.Core.Services
Imports BetterEndfieldNext.Core.Models
Imports System.Globalization

Partial Public Class CombatSessionRow
    Inherits Border

    Private ReadOnly GetAvatar As Func(Of String, Task(Of ImageSource))

    Friend Sub New(entry As CombatHistoryEntry, expanded As HashSet(Of String),
                   avatar As Func(Of String, Task(Of ImageSource)), remove As Func(Of String, Task))
        InitializeComponent()
        GetAvatar = avatar
        Dim team = TeamIds(entry)
        Dim labels = team.Select(Function(id)
            Dim member = entry.Characters.FirstOrDefault(Function(c) c.Id = id)
            Return CharacterLabel(id, If(member?.DisplayName, id))
        End Function).ToArray()
        For i As Integer = 0 To Math.Min(team.Length, 4) - 1
            Portraits.Children.Add(Portrait(team(i), labels(i)))
        Next
        Dim time = entry.StartedAt.LocalDateTime.ToString("yyyy-MM-dd HH:mm", CultureInfo.InvariantCulture)
        Dim seconds = Math.Floor(entry.DurationSeconds)
        Dim duration = $"{Math.Floor(seconds / 60):00}:{seconds Mod 60:00}"
        Dim names = String.Join(" · ", labels)
        Caption.Text = If(Not String.IsNullOrWhiteSpace(entry.DungeonName), entry.DungeonName,
                          If(names.Length > 0, names, Tr("Combat.UnknownTeam")))
        Caption.ToolTip = If(names.Length > 0, names, Caption.Text)
        DateLine.Text = $"{time}   ·   {duration}"
        Total.Text = TrFormat("Combat.Total", FormatNumber(entry.TotalDamage))
        Total.ToolTip = entry.TotalDamage.ToString("N0")
        Rate.Text = If(entry.UsesRdps, "rDPS  ", "DPS  ") & FormatNumber(entry.Dps)
        If entry.Completeness IsNot Nothing Then
            If entry.Completeness.PartialTotals Then
                DateLine.Text &= " · " & Tr("Combat.PartialTotals")
            ElseIf entry.Completeness.PartialDetails Then
                DateLine.Text &= " · " & Tr("Combat.PartialDetails")
            End If
        End If
        FileLabel.Text = entry.Id
        FileLabel.ToolTip = entry.Path
        Automation.AutomationProperties.SetName(Header, Caption.Text & " " & DateLine.Text)
        AddHandler Header.Checked, Sub()
            expanded.Add(entry.Id)
            If Ranking.Children.Count = 0 Then BuildRanking(entry)
            Detail.Visibility = Visibility.Visible
        End Sub
        AddHandler Header.Unchecked, Sub()
            expanded.Remove(entry.Id)
            Detail.Visibility = Visibility.Collapsed
            Confirmation.Visibility = Visibility.Collapsed
        End Sub
        Header.IsChecked = expanded.Contains(entry.Id)
        AddHandler DeleteButton.Click, Sub() Confirmation.Visibility = Visibility.Visible
        AddHandler CancelButton.Click, Sub() Confirmation.Visibility = Visibility.Collapsed
        AddHandler ConfirmButton.Click, Async Sub() Await remove(entry.Id)
        AddHandler LocateButton.Click, Sub()
            Try
                Dim info As New ProcessStartInfo("explorer.exe") With {.UseShellExecute = False}
                info.ArgumentList.Add("/select,")
                info.ArgumentList.Add(entry.Path)
                Process.Start(info)
            Catch ex As Exception
                Hint(ex.Message, HintType.Red)
            End Try
        End Sub
    End Sub

    Friend Shared Function TeamIds(entry As CombatHistoryEntry) As String()
        Return If(entry.Squad, Array.Empty(Of String)()).Concat(entry.Characters.Select(Function(c) c.Id)).
            Where(Function(id) Not String.IsNullOrWhiteSpace(id)).Distinct(StringComparer.OrdinalIgnoreCase).ToArray()
    End Function

    Friend Shared Function CharacterLabel(id As String, fallback As String) As String
        If id = "<unknown>" Then Return Tr("Combat.Unknown")
        Return LocalizedCharacterName(id, If(String.IsNullOrWhiteSpace(fallback), id, fallback))
    End Function

    Private Function Portrait(id As String, label As String) As Border
        Dim frame As New Border With {
            .Width = 34, .Height = 34, .Margin = New Thickness(0, 0, 5, 0),
            .CornerRadius = New CornerRadius(5), .ToolTip = label, .VerticalAlignment = VerticalAlignment.Center}
        frame.SetResourceReference(BackgroundProperty, "UiHistoryHover")
        frame.Child = New TextBlock With {
            .Text = If(String.IsNullOrEmpty(label), "?", StringInfo.GetNextTextElement(label)),
            .FontWeight = FontWeights.SemiBold, .VerticalAlignment = VerticalAlignment.Center,
            .HorizontalAlignment = HorizontalAlignment.Center}
        AddHandler frame.Loaded, Async Sub()
            If TypeOf frame.Child Is Image Then Return
            Dim source = Await GetAvatar(id)
            If source IsNot Nothing Then frame.Child = New Image With {.Source = source, .Stretch = Stretch.Uniform}
        End Sub
        Return frame
    End Function

    Private Shared Function FormatNumber(value As Double) As String
        Dim scale = If(IsEnglish, 1000.0, 10000.0)
        Dim units = If(IsEnglish, {"", "K", "M", "B", "T"}, {"", "万", "亿", "万亿"})
        Dim index = 0
        While Math.Abs(value) >= scale AndAlso index < units.Length - 1
            value /= scale
            index += 1
        End While
        Return value.ToString(If(index = 0, "N0", "0.##")) & units(index)
    End Function

    Private Sub BuildRanking(entry As CombatHistoryEntry)
        If entry.Characters.Length = 0 Then
            NoDamage.Visibility = Visibility.Visible
            Return
        End If
        Dim names = If(entry.UsesRdps,
                       If(IsEnglish, CombatRdpsCategories.NamesEn, CombatRdpsCategories.NamesZh),
                       If(IsEnglish, CombatSkillCategories.NamesEn, CombatSkillCategories.NamesZh))
        Dim colors = If(entry.UsesRdps, CombatRdpsCategories.Colors, CombatSkillCategories.Colors)
        Dim brushes = colors.Select(Function(hex) New SolidColorBrush(DirectCast(ColorConverter.ConvertFromString(hex), Color))).ToArray()
        Dim used As New HashSet(Of Integer)
        Dim maximum = Math.Max(1.0, entry.Characters.Max(Function(c) c.Damage))
        For Each member In entry.Characters
            Dim row As New DockPanel With {.Margin = New Thickness(0, 0, 0, 12)}
            Dim label = CharacterLabel(member.Id, member.DisplayName)
            row.Children.Add(Portrait(member.Id, label))
            Dim body As New StackPanel With {.VerticalAlignment = VerticalAlignment.Center, .Margin = New Thickness(5, 0, 0, 0)}
            Dim heading As New DockPanel()
            Dim share = If(entry.TotalDamage > 0, member.Damage / entry.TotalDamage, 0.0)
            Dim amount As New TextBlock With {
                .Text = $"{FormatNumber(member.Damage)}   {share:0.#%}", .ToolTip = member.Damage.ToString("N0"),
                .FontWeight = FontWeights.SemiBold, .Margin = New Thickness(8, 0, 0, 0)}
            DockPanel.SetDock(amount, Dock.Right)
            heading.Children.Add(amount)
            Dim hits As New TextBlock With {
                .Text = TrFormat("Combat.Hits", member.Hits, member.CriticalHits),
                .FontSize = 12, .Margin = New Thickness(0, 0, 10, 0), .VerticalAlignment = VerticalAlignment.Center}
            hits.SetResourceReference(TextBlock.ForegroundProperty, "UiSecondaryForeground")
            DockPanel.SetDock(hits, Dock.Right)
            heading.Children.Add(hits)
            heading.Children.Add(New TextBlock With {
                .Text = label, .FontWeight = FontWeights.SemiBold, .TextTrimming = TextTrimming.CharacterEllipsis})
            body.Children.Add(heading)

            ' 同一场战斗以最高伤害为满宽，色段按分类占比自动适应可用宽度。
            Dim bar As New Grid With {.Height = 8, .Margin = New Thickness(0, 6, 0, 0)}
            bar.SetResourceReference(Grid.BackgroundProperty, "UiHistorySurface")
            Dim parts = If(member.DamageByCategory, Array.Empty(Of Double)())
            Dim sum = parts.Take(names.Length).Sum(Function(n) Math.Max(0.0, n))
            For i As Integer = 0 To Math.Min(parts.Length, names.Length) - 1
                If parts(i) <= 0 Then Continue For
                used.Add(i)
                Dim segment As New Border With {
                    .Background = brushes(i), .ToolTip = names(i) & "  " & parts(i).ToString("N0")}
                Grid.SetColumn(segment, bar.ColumnDefinitions.Count)
                bar.ColumnDefinitions.Add(New ColumnDefinition With {
                    .Width = New GridLength(member.Damage / maximum * parts(i) / sum, GridUnitType.Star)})
                bar.Children.Add(segment)
            Next
            bar.ColumnDefinitions.Add(New ColumnDefinition With {
                .Width = New GridLength(Math.Max(0, 1 - member.Damage / maximum), GridUnitType.Star)})
            body.Children.Add(bar)
            row.Children.Add(body)
            Ranking.Children.Add(row)
        Next
        For Each i In used.OrderBy(Function(index) index)
            Dim key As New StackPanel With {.Orientation = Orientation.Horizontal, .Margin = New Thickness(0, 0, 14, 8)}
            key.Children.Add(New Border With {.Width = 10, .Height = 10, .CornerRadius = New CornerRadius(2), .Background = brushes(i)})
            key.Children.Add(New TextBlock With {.Text = names(i), .FontSize = 12, .Margin = New Thickness(5, 0, 0, 0)})
            Legend.Children.Add(key)
        Next
    End Sub
End Class
