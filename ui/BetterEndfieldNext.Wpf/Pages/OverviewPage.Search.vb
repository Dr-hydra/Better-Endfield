Partial Public Class OverviewPage
    Private Sub FocusSearch(sender As Object, e As MouseButtonEventArgs) Handles SearchBar.MouseLeftButtonDown
        FeatureSearch.Focus()
    End Sub

    Private Sub LeaveSearch(sender As Object, e As KeyboardFocusChangedEventArgs) Handles Me.GotKeyboardFocus
        If Not SearchBar.IsKeyboardFocusWithin AndAlso Not SearchPanel.IsKeyboardFocusWithin Then FeatureSearch.Clear()
    End Sub

    Private Sub UpdateSearch(sender As Object, e As TextChangedEventArgs) Handles FeatureSearch.TextChanged
        Dim query = FeatureSearch.Text.Trim()
        ClearSearch.Visibility = If(FeatureSearch.Text.Length = 0, Visibility.Collapsed, Visibility.Visible)
        If query.Length = 0 Then
            SearchPanel.Visibility = Visibility.Collapsed
            SearchResults.ItemsSource = Nothing
            Return
        End If

        Summary.Visibility = Visibility.Collapsed
        Dim matches = OverviewSearch.Find(query)
        SearchResults.ItemsSource = matches
        SearchResults.Visibility = If(matches.Count = 0, Visibility.Collapsed, Visibility.Visible)
        SearchEmpty.Visibility = If(matches.Count = 0, Visibility.Visible, Visibility.Collapsed)
        SearchPanel.Visibility = Visibility.Visible
        If matches.Count > 0 Then SelectResult(0)
    End Sub

    Private Sub ResetSearch(sender As Object, e As RoutedEventArgs) Handles ClearSearch.Click
        FeatureSearch.Clear()
        FeatureSearch.Focus()
    End Sub

    Private Sub SelectResult(index As Integer)
        SearchResults.SelectedIndex = Math.Clamp(index, 0, SearchResults.Items.Count - 1)
        SearchResults.ScrollIntoView(SearchResults.SelectedItem)
    End Sub

    Private Async Sub SearchKeyDown(sender As Object, e As KeyEventArgs) Handles FeatureSearch.PreviewKeyDown
        If SearchResults.Items.Count = 0 Then Return
        ' 只处理直接按键，输入法的 ImeProcessed 留给候选框。
        Select Case e.Key
            Case Key.Up, Key.Down
                e.Handled = True
                SelectResult(SearchResults.SelectedIndex + If(e.Key = Key.Down, 1, -1))
            Case Key.Enter
                e.Handled = True
                Await OpenResultAsync(DirectCast(SearchResults.SelectedItem, OverviewSearchResult))
        End Select
    End Sub

    Private Async Sub ChooseResult(sender As Object, e As RoutedEventArgs)
        Await OpenResultAsync(DirectCast(DirectCast(sender, Button).DataContext, OverviewSearchResult))
    End Sub

    Private Async Function OpenResultAsync(result As OverviewSearchResult) As Task
        FeatureSearch.Clear()
        Await Navigate(result.Route)
    End Function
End Class
