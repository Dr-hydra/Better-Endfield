Imports System.Text.Json
Imports BetterEndfieldNext.Core.Models
Imports Microsoft.Win32

Partial Public Class FeatureGachaPage
    Inherits Grid

    Private Shared ReadOnly Categories As String() = {
        GachaCategoryKeys.Limited, GachaCategoryKeys.Weapon, GachaCategoryKeys.Festival,
        GachaCategoryKeys.Standard, GachaCategoryKeys.Beginner, GachaCategoryKeys.Other}

    Private ReadOnly Backend As DesktopRpc
    Private Snapshot As GachaWebSnapshot
    Private SelectedCategory As String

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        InitializeComponent()
        For Each id In Categories
            Dim button As New Button With {.Content = Tr("Gacha." & id), .Tag = id, .Height = 34, .Margin = New Thickness(2, 0, 2, 0)}
            button.SetResourceReference(StyleProperty, "UiActionButton")
            AddHandler button.Click, Sub() SelectCategory(CStr(button.Tag))
            CategoryPanel.Children.Add(button)
        Next
        AddHandler EnabledToggle.Change, Async Sub(sender, user)
            If Not user Then Return
            Dim desired = EnabledToggle.Checked
            Await Backend.RunAsync(Async Function()
                Try
                    Await Backend.PatchAsync("app.GachaEnabled", desired)
                    ShowStatus("")
                Catch ex As Exception
                    EnabledToggle.SetChecked(Not desired, False)
                    ShowStatus(TrSource(ex.Message))
                End Try
            End Function, Toolbar)
        End Sub
        AddHandler SyncButton.Click, Async Sub()
            If Not EnabledToggle.Checked Then
                ShowStatus(TrSource("请先启用寻访模块。"))
                Return
            End If
            Await RunOperationAsync("gacha.sync", "正在同步寻访记录…", "Gacha.Synced")
        End Sub
        AddHandler ImportButton.Click, Async Sub()
            Dim picker As New OpenFileDialog With {.Filter = Tr("Gacha.Filter")}
            If picker.ShowDialog().GetValueOrDefault() Then
                Await RunOperationAsync("gacha.import", "正在导入寻访记录…", "Gacha.Imported", New With {.path = picker.FileName})
            End If
        End Sub
        AddHandler ExportButton.Click, Async Sub() Await RunOperationAsync("gacha.export", "正在导出寻访记录…", "Gacha.Exported")
        AddHandler WebButton.Click, Sub() BeActions.OpenExternal(BeActions.ToyAnalysisUrl)
    End Sub

    Friend Async Function LoadAsync() As Task
        Await Backend.RunAsync(Async Function()
            Dim app = DesktopRpc.Field(Await Backend.CallAsync("config.get"), "app")
            EnabledToggle.SetChecked(DesktopRpc.Field(app, "gachaEnabled").ValueKind = JsonValueKind.True, False)
            Await RefreshAsync()
        End Function, Toolbar)
    End Function

    Private Sub ShowStatus(message As String)
        StatusText.Text = message
        StatusText.Visibility = If(String.IsNullOrEmpty(message), Visibility.Collapsed, Visibility.Visible)
    End Sub

    Private Async Function RunOperationAsync(method As String, pending As String, successKey As String, Optional args As Object = Nothing) As Task
        Await Backend.RunAsync(Async Function()
            ShowStatus(TrSource(pending))
            Try
                Dim result = Await Backend.CallAsync(method, args)
                If method = "gacha.export" Then
                    ShowStatus(TrFormat(successKey, DesktopRpc.ValueText(result, "path")))
                Else
                    Await RefreshAsync()
                    If method = "gacha.sync" AndAlso DesktopRpc.Field(result, "complete").ValueKind = JsonValueKind.False Then
                        ShowStatus(TrSource(DesktopRpc.ValueText(result, "message")))
                    Else
                        ShowStatus(TrFormat(successKey, DesktopRpc.Field(result, "totalCount").GetInt32()))
                    End If
                End If
            Catch ex As Exception
                ShowStatus(TrSource(ex.Message))
            End Try
        End Function, Toolbar)
    End Function

    Private Shared Function CategoryKey(id As String) As String
        Return If(Categories.Contains(id), id, GachaCategoryKeys.Other)
    End Function

    Private Async Function RefreshAsync() As Task
        Dim result = Await Backend.CallAsync("gacha.webSnapshot")
        Dim firstLoad = Snapshot Is Nothing OrElse Snapshot.Pools.Count = 0
        Snapshot = result.Deserialize(Of GachaWebSnapshot)(DesktopRpc.JsonOptions)
        SummaryPanel.Children.Clear()
        SummaryCard.Visibility = If(Snapshot.Categories.Count > 0, Visibility.Visible, Visibility.Collapsed)
        For Each stats In Snapshot.Categories
            Dim row As New Primitives.UniformGrid With {.Columns = 6}
            Dim values As String() = {Tr("Gacha." & CategoryKey(stats.Id)), stats.TotalPulls.ToString(), stats.SixStarCount.ToString(),
                                      stats.UpCount.ToString(), stats.OffRateCount.ToString(), If(stats.UpAveragePaidPulls?.ToString("0.0"), "—")}
            For i As Integer = 0 To values.Length - 1
                Dim cell As New TextBlock With {.Text = values(i), .TextAlignment = TextAlignment.Center, .VerticalAlignment = VerticalAlignment.Center}
                If i = 0 Then
                    cell.TextAlignment = TextAlignment.Left
                    cell.Margin = New Thickness(8, 0, 0, 0)
                ElseIf i = 1 Then
                    cell.FontSize = 17
                    cell.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrush2")
                End If
                If i <= 1 Then cell.FontWeight = FontWeights.SemiBold
                row.Children.Add(cell)
            Next
            Dim surface As New Border With {.Child = row, .Padding = New Thickness(4, 6, 4, 6), .Margin = New Thickness(0, 2, 0, 2), .CornerRadius = New CornerRadius(5)}
            surface.SetResourceReference(Border.BackgroundProperty, "UiHistorySurface")
            SummaryPanel.Children.Add(surface)
        Next
        If firstLoad Then SelectedCategory = If(Snapshot.Pools.Count > 0, CategoryKey(Snapshot.Pools(0).CategoryId), Categories(0))
        SelectCategory(SelectedCategory)
    End Function

    Private Sub SelectCategory(id As String)
        SelectedCategory = id
        For Each button As Button In CategoryPanel.Children
            Dim selected = CStr(button.Tag) = id
            button.SetResourceReference(StyleProperty, If(selected, "UiPrimaryButton", "UiActionButton"))
            If selected Then
                button.FontWeight = FontWeights.Bold
                button.SetResourceReference(Button.ForegroundProperty, "ColorBrush2")
            Else
                button.ClearValue(Button.FontWeightProperty)
                button.ClearValue(Button.ForegroundProperty)
            End If
        Next
        PoolsPanel.Children.Clear()
        If Snapshot Is Nothing Then Return
        For Each pool In Snapshot.Pools.Where(Function(item) CategoryKey(item.CategoryId) = id)
            PoolsPanel.Children.Add(BuildPool(pool, PoolsPanel.Children.Count = 0))
        Next
        PoolsEmptyHint.Visibility = If(PoolsPanel.Children.Count = 0, Visibility.Visible, Visibility.Collapsed)
        PoolsEmptyHint.Text = TrSource(If(Snapshot.Pools.Count = 0, "暂无寻访记录，可同步或导入本地记录。", "此类卡池暂无记录。"))
    End Sub

    Private Function BuildPool(pool As GachaSnapshotPool, latest As Boolean) As Border
        Dim body As New StackPanel()
        Dim header As New DockPanel With {.Margin = New Thickness(12, 10, 12, 10)}
        Dim total = TrFormat(If(pool.TotalPulls = 1, "Gacha.OnePull", "Gacha.Pulls"), pool.TotalPulls)
        If pool.FreePulls > 0 Then total &= "  ·  " & TrFormat("Gacha.FreePulls", pool.FreePulls)
        Dim count As New TextBlock With {.Text = total, .Margin = New Thickness(8, 0, 0, 0)}
        count.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrush2")
        DockPanel.SetDock(count, Dock.Right)
        header.Children.Add(count)
        Dim title = TrSource(pool.PoolName)
        header.Children.Add(New TextBlock With {.Text = title, .ToolTip = title, .FontWeight = FontWeights.SemiBold,
                                                 .TextTrimming = TextTrimming.CharacterEllipsis})
        Dim stripe As New Border With {.Child = header, .CornerRadius = New CornerRadius(5, 5, 0, 0)}
        stripe.SetResourceReference(Border.BackgroundProperty, "UiHistorySurface")
        body.Children.Add(stripe)
        If latest AndAlso pool.CurrentPity > 0 Then
            Dim carry = If(pool.SixStars.Count = 0, pool.StartingPity, 0)
            body.Children.Add(New GachaPullRow(TrSource("当前垫抽"), pool.CurrentPity, carry, False))
        End If
        For Each star In pool.SixStars.Concat(pool.FreeSixStars)
            body.Children.Add(New GachaPullRow(Backend, star))
        Next
        If pool.FreePulls > 0 AndAlso pool.FreeSixStars.Count = 0 Then
            body.Children.Add(New GachaPullRow(TrSource("未出六星"), pool.FreePulls, 0, True))
        End If
        If body.Children.Count = 1 Then stripe.CornerRadius = New CornerRadius(5)
        Dim frame As New Border With {.Child = body, .Margin = New Thickness(0, 12, 0, 0), .BorderThickness = New Thickness(1)}
        frame.SetResourceReference(Border.BorderBrushProperty, "UiHistoryLine")
        frame.SetResourceReference(Border.CornerRadiusProperty, "UiCardRadius")
        Return frame
    End Function
End Class
