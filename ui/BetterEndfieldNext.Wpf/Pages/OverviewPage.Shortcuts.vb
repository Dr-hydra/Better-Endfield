Imports System.Windows.Controls.Primitives

Partial Public Class OverviewPage
    Private ReadOnly Links As New List(Of String)

    Private Shared Function LinkTitle(key As String) As String
        Select Case key
            Case "model-settings" : Return TrSource("外观设置")
            Case "free" : Return TrSource("自由视角")
            Case "media-screen" : Return TrSource("媒体屏")
            Case Else : Return DesktopSidebar.RouteTitle(key)
        End Select
    End Function

    Private Shared Function LinkContent(label As String) As TextBlock
        Dim text As New TextBlock With {.Text = label, .FontWeight = FontWeights.SemiBold,
            .VerticalAlignment = VerticalAlignment.Center, .TextTrimming = TextTrimming.CharacterEllipsis}
        text.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrush1")
        Return text
    End Function

    Private Function LinkControl() As Button
        Return New Button With {.Style = DirectCast(FindResource("LinkButton"), Style), .MinHeight = 38}
    End Function

    Private Function JumpButton(key As String, label As String) As Button
        Dim button = LinkControl()
        button.Tag = key
        button.Content = LinkContent(label)
        button.ToolTip = label
        Automation.AutomationProperties.SetName(button, label)
        AddHandler button.Click, Async Sub()
            Summary.Visibility = Visibility.Collapsed
            Await Navigate(key)
        End Sub
        Return button
    End Function

    Private Sub ReadLinks(value As String)
        Links.Clear()
        Dim known = DesktopSidebar.Routes.Select(Function(r) r.Key).ToHashSet()
        Links.AddRange(value.Split(","c).Where(Function(id) known.Remove(id)))
        RebuildLinks()
    End Sub

    Private Sub RebuildLinks()
        EditDivider.Visibility = If(Links.Count > 0, Visibility.Visible, Visibility.Collapsed)
        Shortcuts.Children.Clear()
        For Each id In Links
            Shortcuts.Children.Add(JumpButton(id, LinkTitle(id)))
        Next
    End Sub

    Private Sub SaveLinks()
        Settings.Set("UiOverviewLinks", String.Join(",", Links))
        RebuildLinks()
        RefreshPinned()
    End Sub

    Private Sub ToggleEditor(sender As Object, e As RoutedEventArgs) Handles EditLinks.Click, Done.Click
        ShowEditor(sender Is EditLinks)
    End Sub

    Private Sub ShowEditor(show As Boolean)
        Dashboard.Visibility = If(show, Visibility.Collapsed, Visibility.Visible)
        Editor.Visibility = If(show, Visibility.Visible, Visibility.Collapsed)
        If show Then
            FeatureSearch.Clear()
            Summary.Visibility = Visibility.Collapsed
            BuildEditor()
            Done.Focus()
        ElseIf IsLoaded Then
            EditLinks.Focus()
        End If
    End Sub

    Private Sub ResetLinks(sender As Object, e As RoutedEventArgs) Handles Reset.Click
        Dim defaults = CStr(Settings.Entries("UiOverviewLinks").DefaultValue)
        Settings.Set("UiOverviewLinks", defaults)
        ReadLinks(defaults)
        RefreshPinned()
    End Sub

    Private Const RowPitch As Integer = 50
    Private ReadOnly Choices As New Dictionary(Of String, ToggleButton)

    Private Sub BuildEditor()
        Available.Children.Clear()
        Choices.Clear()
        For Each group In DesktopSidebar.Routes.GroupBy(Function(r) r.Section)
            Dim heading As New TextBlock With {.Text = TrSource(SelectSectionTitle(group.Key)), .FontWeight = FontWeights.Bold,
                .Margin = New Thickness(1, 4, 0, 8)}
            heading.SetResourceReference(TextBlock.ForegroundProperty, "UiSecondaryForeground")
            Available.Children.Add(heading)
            Dim options As New UniformGrid With {.Columns = If(IsEnglish, 2, 3)}
            Available.Children.Add(options)
            For Each route In group
                Dim id = route.Key
                Dim label = LinkTitle(id)
                Dim button As New ToggleButton With {.Content = label, .ToolTip = label,
                    .Style = DirectCast(FindResource("ShortcutOption"), Style)}
                Automation.AutomationProperties.SetName(button, label)
                AddHandler button.Click, Sub()
                    If Not Links.Remove(id) Then Links.Add(id)
                    SaveLinks()
                End Sub
                Choices.Add(id, button)
                options.Children.Add(button)
            Next
        Next
        RefreshPinned()
    End Sub

    Private Sub RefreshPinned()
        Pinned.Children.Clear()
        For Each pair In Choices
            pair.Value.IsChecked = Links.Contains(pair.Key)
        Next
        For Each id In Links
            Pinned.Children.Add(PinnedRow(id))
        Next
        If Links.Count = 0 Then Pinned.Children.Add(New TextBlock With {.Text = TrSource("暂无快捷跳转"), .Margin = New Thickness(12)})
    End Sub

    Private Function PinnedRow(id As String) As Border
        Dim grid As New Grid()
        Dim row As New Border With {.Height = RowPitch - 6, .Margin = New Thickness(0, 0, 6, 6), .Child = grid,
            .CornerRadius = New CornerRadius(6), .BorderThickness = New Thickness(1)}
        row.SetResourceReference(Border.BackgroundProperty, "UiPopupBackground")
        row.SetResourceReference(Border.BorderBrushProperty, "UiHistoryLine")
        Dim label = LinkTitle(id)
        Dim content = LinkContent(label)
        content.Margin = New Thickness(12, 0, 62, 0)
        grid.Children.Add(content)
        Dim handle As New Thumb With {.Cursor = Cursors.SizeNS, .Focusable = True, .Margin = New Thickness(0, 0, 60, 0),
            .Tag = id, .Template = DirectCast(FindResource("DragHandle"), ControlTemplate),
            .ToolTip = TrSource("拖动排序，或按 ↑ ↓ 移动")}
        Automation.AutomationProperties.SetName(handle, label)
        grid.Children.Add(handle)
        Dim remove = LinkControl()
        remove.Width = 60
        remove.Padding = New Thickness(0)
        remove.HorizontalAlignment = HorizontalAlignment.Right
        Dim action As New TextBlock With {.Text = TrSource("移除"), .FontSize = 12}
        action.SetResourceReference(TextBlock.ForegroundProperty, "UiSecondaryForeground")
        remove.Content = action
        Automation.AutomationProperties.SetName(remove, TrSource("移除") & " " & label)
        grid.Children.Add(remove)
        AddHandler remove.Click, Sub()
            Links.Remove(id)
            SaveLinks()
        End Sub
        AddHandler handle.PreviewKeyDown, Sub(sender, e)
            If e.Key <> Key.Up AndAlso e.Key <> Key.Down Then Return
            e.Handled = True
            MoveLink(id, Links.IndexOf(id) + If(e.Key = Key.Up, -1, 1))
        End Sub
        Dim target As Integer
        Dim grabY As Double
        AddHandler handle.DragStarted, Sub()
            grabY = Mouse.GetPosition(Pinned).Y
            target = Links.IndexOf(id)
            Panel.SetZIndex(row, 1)
            row.SetResourceReference(Border.BorderBrushProperty, "ColorBrush2")
        End Sub
        AddHandler handle.DragDelta, Sub()
            Dim y = Mouse.GetPosition(PinnedScroll).Y
            If y < 12 Then PinnedScroll.LineUp()
            If y > PinnedScroll.ActualHeight - 12 Then PinnedScroll.LineDown()
            Dim start = Links.IndexOf(id)
            Dim position = Math.Clamp(start + (Mouse.GetPosition(Pinned).Y - grabY) / RowPitch, 0, Links.Count - 1)
            target = CInt(Math.Round(position))
            For i = 0 To Links.Count - 1
                Dim offset As Double = 0
                If i = start Then offset = position - start
                If i > start AndAlso i <= target Then offset = -1
                If i < start AndAlso i >= target Then offset = 1
                Pinned.Children(i).RenderTransform = New TranslateTransform(0, RowPitch * offset)
            Next
        End Sub
        AddHandler handle.DragCompleted, Sub(sender, e)
            For Each child As UIElement In Pinned.Children
                child.ClearValue(RenderTransformProperty)
            Next
            Panel.SetZIndex(row, 0)
            row.SetResourceReference(Border.BorderBrushProperty, "UiHistoryLine")
            If Not e.Canceled Then MoveLink(id, target)
        End Sub
        Return row
    End Function

    Private Sub MoveLink(id As String, target As Integer)
        If target < 0 OrElse target >= Links.Count OrElse target = Links.IndexOf(id) Then Return
        Links.Remove(id)
        Links.Insert(target, id)
        SaveLinks()
        Dim grid = DirectCast(DirectCast(Pinned.Children(target), Border).Child, Grid)
        grid.Children(1).Focus()
        grid.BringIntoView()
    End Sub

    Private Shared Function SelectSectionTitle(section As String) As String
        Select Case section
            Case "appearance" : Return "角色外观"
            Case "camera" : Return "相机增强"
            Case "features" : Return "增强功能"
            Case "settings" : Return "设置"
            Case Else : Return "关于"
        End Select
    End Function
End Class
