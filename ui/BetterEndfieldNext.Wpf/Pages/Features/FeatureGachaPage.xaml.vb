Imports System.Text.Json
Imports Microsoft.Win32

''' <summary>
''' 寻访查询：按分类与卡池汇总寻访记录。
''' <para>
''' 分区层级与字段对齐 WinUI3 版 <c>Views/GachaPage</c>。统计不在前端重算——直接吃
''' <c>gacha.webSnapshot</c>（Host 调 <c>GachaWebSnapshotBuilder.Build</c> 出的完整快照：
''' 分类汇总 + 卡池 + 六星明细），同步走 <c>gacha.sync</c>，导入导出走
''' <c>gacha.import</c> / <c>gacha.export</c>，上传云端把快照推给进程内
''' <see cref="ToyAnalysisWindow"/>。
''' </para>
''' </summary>
Partial Public Class FeatureGachaPage
    Inherits Grid

    ''' <summary>分类顺序与 WinUI3 的六个按钮一致；值是快照里的 <c>category</c> 显示名。</summary>
    Private Shared ReadOnly Categories As String() = {"限定", "武器", "庆典", "常驻", "新手", "其他"}

    Private Const BarWidth As Double = 220.0

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly CategoryButtons As New Dictionary(Of String, MyButton)(StringComparer.Ordinal)
    Private Snapshot As JsonElement
    Private SelectedCategory As String = "限定"
    Private Loading As Boolean

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        BuildCategoryButtons()
        AddHandler EnabledToggle.Change, Async Sub(sender, user) Await OnToggleAsync(user)
        AddHandler SyncButton.Click, Async Sub(sender, e) Await SyncAsync()
        AddHandler ImportButton.Click, Async Sub(sender, e) Await ImportAsync()
        AddHandler ExportButton.Click, Async Sub(sender, e) Await ExportAsync()
        AddHandler WebButton.Click, Async Sub(sender, e) Await UploadAsync()
    End Sub

    Private Sub BuildCategoryButtons()
        For Each category In Categories
            Dim button As New MyButton With {
                .Text = $"{category}池", .Height = 32, .MinWidth = 76,
                .Padding = New Thickness(12, 0, 12, 0), .Margin = New Thickness(0, 0, 8, 8)
            }
            If category = "其他" Then button.Text = category
            Dim target = category
            AddHandler button.Click, Sub(sender, e) SelectCategory(target)
            CategoryPanel.Children.Add(button)
            CategoryButtons(category) = button
        Next
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Dim snapshot = Await Backend.CallAsync("config.get")
            EnabledToggle.SetChecked(DesktopRpc.Field(DesktopRpc.Field(snapshot, "app"), "gachaEnabled").ValueKind = JsonValueKind.True, False)
            Await RefreshAsync()
        Finally
            Loading = False
        End Try
    End Function

    ''' <summary>拉完整快照并重建三块内容；同步/导入之后也走这里。</summary>
    Private Async Function RefreshAsync() As Task
        Snapshot = Await Backend.CallAsync("gacha.webSnapshot")
        BuildSummary()
        SelectCategory(SelectedCategory)
    End Function

    Private Sub BuildSummary()
        SummaryPanel.Children.Clear()
        Dim categories = DesktopRpc.Items(Snapshot, "categories").ToList()
        SummaryEmptyHint.Visibility = If(categories.Count = 0, Visibility.Visible, Visibility.Collapsed)
        For Each category In categories
            Dim card As New Border With {
                .MinWidth = 180, .Padding = New Thickness(14, 10, 14, 10),
                .CornerRadius = New CornerRadius(6), .Margin = New Thickness(0, 0, 10, 10),
                .BorderThickness = New Thickness(1)
            }
            card.SetResourceReference(Border.BackgroundProperty, "ColorBrushBg0")
            card.SetResourceReference(Border.BorderBrushProperty, "ColorBrush1")

            Dim body As New StackPanel
            body.Children.Add(MakeText(DesktopRpc.ValueText(category, "name"), 13, FontWeights.SemiBold))
            body.Children.Add(MakeText(DesktopRpc.ValueText(category, "totalPulls"), 24, FontWeights.SemiBold))

            Dim detail As New StackPanel With {.Orientation = Orientation.Horizontal, .Margin = New Thickness(0, 4, 0, 0)}
            detail.Children.Add(MakeStat("六星", DesktopRpc.ValueText(category, "sixStarCount")))
            detail.Children.Add(MakeStat("歪", DesktopRpc.ValueText(category, "offRateCount")))
            Dim average = DesktopRpc.Field(category, "upAveragePaidPulls")
            detail.Children.Add(MakeStat("UP 均抽",
                If(average.ValueKind = JsonValueKind.Number, average.GetDouble().ToString("0.#"), "-")))
            body.Children.Add(detail)

            card.Child = body
            SummaryPanel.Children.Add(card)
        Next
    End Sub

    Private Shared Function MakeText(text As String, size As Double, weight As FontWeight) As TextBlock
        Return New TextBlock With {.Text = text, .FontSize = size, .FontWeight = weight}
    End Function

    Private Shared Function MakeStat(label As String, value As String) As StackPanel
        Dim panel As New StackPanel With {.Margin = New Thickness(0, 0, 14, 0)}
        panel.Children.Add(MakeText(label, 11, FontWeights.Normal))
        panel.Children.Add(MakeText(value, 13, FontWeights.Normal))
        Return panel
    End Function

    ''' <summary>切分类：只重建卡池明细，并给选中项换高亮色。</summary>
    Private Sub SelectCategory(category As String)
        SelectedCategory = category
        For Each entry In CategoryButtons
            entry.Value.ColorType = If(entry.Key = category, MyButton.ColorState.Highlight, MyButton.ColorState.Normal)
        Next

        PoolsPanel.Children.Clear()
        If Snapshot.ValueKind <> JsonValueKind.Object Then
            PoolsEmptyHint.Visibility = Visibility.Visible
            Return
        End If
        Dim pools = DesktopRpc.Items(Snapshot, "pools").
            Where(Function(pool) DesktopRpc.ValueText(pool, "category") = category).ToList()
        PoolsEmptyHint.Visibility = If(pools.Count = 0, Visibility.Visible, Visibility.Collapsed)

        For index = 0 To pools.Count - 1
            PoolsPanel.Children.Add(BuildPool(pools(index), index = 0))
        Next
    End Sub

    Private Function BuildPool(pool As JsonElement, isLatest As Boolean) As Border
        Dim card As New Border With {
            .Padding = New Thickness(14, 12, 14, 12), .CornerRadius = New CornerRadius(6),
            .Margin = New Thickness(0, 0, 0, 12), .BorderThickness = New Thickness(1)
        }
        card.SetResourceReference(Border.BackgroundProperty, "ColorBrushBg0")
        card.SetResourceReference(Border.BorderBrushProperty, "ColorBrush1")

        Dim body As New StackPanel
        Dim header As New Grid
        header.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
        header.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
        Dim title As New StackPanel
        title.Children.Add(MakeText(DesktopRpc.ValueText(pool, "poolName"), 16, FontWeights.SemiBold))
        header.Children.Add(title)
        Dim totals As New StackPanel With {.Orientation = Orientation.Horizontal, .VerticalAlignment = VerticalAlignment.Center}
        totals.Children.Add(MakeText($"{DesktopRpc.ValueText(pool, "totalPulls")} 抽", 13, FontWeights.Normal))
        Dim free = DesktopRpc.Field(pool, "freePulls").GetInt32()
        If free > 0 Then
            Dim freeText = MakeText($"（免费 {free}）", 13, FontWeights.Normal)
            freeText.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushGray3")
            totals.Children.Add(freeText)
        End If
        Grid.SetColumn(totals, 1)
        header.Children.Add(totals)
        body.Children.Add(header)

        '最新卡池才显示当前保底进度（对齐 WinUI3 的 ShowCurrentPity）。
        Dim currentPity = DesktopRpc.Field(pool, "currentPity").GetInt32()
        If isLatest AndAlso currentPity > 0 Then
            body.Children.Add(BuildStarRow("", currentPity,
                DesktopRpc.Field(pool, "startingPity").GetInt32(), False, True))
        End If

        For Each star In DesktopRpc.Items(pool, "sixStars")
            body.Children.Add(BuildStarRow(DesktopRpc.ValueText(star, "name"),
                DesktopRpc.Field(star, "pity").GetInt32(),
                DesktopRpc.Field(star, "carryPity").GetInt32(),
                DesktopRpc.Field(star, "isUp").ValueKind = JsonValueKind.True, False))
        Next

        Dim freeStars = DesktopRpc.Items(pool, "freeSixStars").ToList()
        If freeStars.Count > 0 Then
            Dim label = MakeText("免费部分", 12, FontWeights.Normal)
            label.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushGray3")
            label.Margin = New Thickness(0, 6, 0, 0)
            body.Children.Add(label)
            For Each star In freeStars
                body.Children.Add(BuildStarRow(DesktopRpc.ValueText(star, "name"),
                    DesktopRpc.Field(star, "pity").GetInt32(), 0,
                    DesktopRpc.Field(star, "isUp").ValueKind = JsonValueKind.True, False))
            Next
        End If

        card.Child = body
        Return card
    End Function

    ''' <summary>一行六星记录：名称 + 分段条（继承保底与本池保底）+ 数值 + UP 徽标。</summary>
    Private Shared Function BuildStarRow(name As String, pity As Integer, carryPity As Integer,
                                         isUp As Boolean, isCurrentPity As Boolean) As Grid
        Dim row As New Grid With {.Margin = New Thickness(0, 6, 0, 0)}
        row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(150)})
        row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
        row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(180)})

        Dim nameText = MakeText(name, 13, FontWeights.Normal)
        nameText.VerticalAlignment = VerticalAlignment.Center
        nameText.TextTrimming = TextTrimming.CharacterEllipsis
        row.Children.Add(nameText)

        Dim bar As New StackPanel With {.Orientation = Orientation.Horizontal, .Height = 18, .VerticalAlignment = VerticalAlignment.Center}
        Dim scale = BarWidth / 80.0
        If carryPity > 0 Then
            bar.Children.Add(MakeBar(carryPity * scale, "#8F98AA"))
        End If
        Dim paid = Math.Max(0, pity - carryPity)
        If paid > 0 Then
            bar.Children.Add(MakeBar(paid * scale, If(isCurrentPity, "#43C9FF", "#5BD68B")))
        End If
        Grid.SetColumn(bar, 1)
        row.Children.Add(bar)

        Dim detail As New StackPanel With {.HorizontalAlignment = HorizontalAlignment.Right, .VerticalAlignment = VerticalAlignment.Center}
        detail.Children.Add(MakeText(pity.ToString(), 13, FontWeights.Normal))
        If Not isCurrentPity Then
            Dim badge As New Border With {
                .CornerRadius = New CornerRadius(3), .Padding = New Thickness(6, 1, 6, 1),
                .HorizontalAlignment = HorizontalAlignment.Right,
                .Background = New Media.SolidColorBrush(
                    CType(Media.ColorConverter.ConvertFromString(If(isUp, "#5BD68B", "#FF6741")), Media.Color))
            }
            badge.Child = New TextBlock With {.Text = If(isUp, "UP", "歪"), .FontSize = 11, .Foreground = Brushes.White}
            detail.Children.Add(badge)
        End If
        Grid.SetColumn(detail, 2)
        row.Children.Add(detail)

        Return row
    End Function

    Private Shared Function MakeBar(width As Double, color As String) As Border
        Return New Border With {
            .Width = Math.Max(1.0, width), .Height = 8,
            .Background = New Media.SolidColorBrush(CType(Media.ColorConverter.ConvertFromString(color), Media.Color))
        }
    End Function

    Private Async Function OnToggleAsync(user As Boolean) As Task
        If Not user OrElse Loading Then Return
        Dim desired = EnabledToggle.Checked
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.PatchAsync("app.GachaEnabled", desired)
            Catch
                EnabledToggle.SetChecked(Not desired, False)
                Throw
            End Try
        End Function)
        StatusText.Text = If(desired, "寻访模块已开启。", "寻访模块已关闭，不会读取游戏凭据。")
    End Function

    Private Async Function SyncAsync() As Task
        If Not EnabledToggle.Checked Then
            StatusText.Text = "请先启用寻访模块。"
            Return
        End If
        StatusText.Text = "正在同步寻访记录…"
        Await Backend.RunAsync(Async Function()
            Dim result = Await Backend.CallAsync("gacha.sync")
            Await RefreshAsync()
            StatusText.Text = $"同步完成，共 {DesktopRpc.Field(result, "totalCount").GetInt32()} 条记录。"
        End Function)
    End Function

    Private Async Function ImportAsync() As Task
        Dim picker As New OpenFileDialog With {.Filter = "寻访记录 (*.json)|*.json|所有文件 (*.*)|*.*"}
        If Not picker.ShowDialog().GetValueOrDefault() Then Return
        Await Backend.RunAsync(Async Function()
            Dim result = Await Backend.CallAsync("gacha.import", New With {.path = picker.FileName})
            Await RefreshAsync()
            StatusText.Text = $"已导入 {DesktopRpc.Field(result, "totalCount").GetInt32()} 条记录。"
        End Function)
    End Function

    Private Async Function ExportAsync() As Task
        Await Backend.RunAsync(Async Function()
            Dim result = Await Backend.CallAsync("gacha.export")
            StatusText.Text = $"已导出：{DesktopRpc.ValueText(result, "path")}"
        End Function)
    End Function

    ''' <summary>把快照整份推给进程内 WebView2；链接不带数据，握手后分片发送。</summary>
    Private Async Function UploadAsync() As Task
        Await Backend.RunAsync(Async Function()
            Dim snapshot = Await Backend.CallAsync("gacha.webSnapshot")
            ToyAnalysisWindow.Open(BeActions.ToyAnalysisUrl, "gacha", snapshot.GetRawText())
            StatusText.Text = $"已打开网页 · {DesktopRpc.Items(snapshot, "pools").Count()} 个卡池"
        End Function)
    End Function
End Class
