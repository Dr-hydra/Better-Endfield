Imports System.Windows.Controls.Primitives
Imports Picture = BetterEndfieldNext.Wpf.BackgroundLibrary.Picture

Partial Public Class SettingsPage
    Private Shared ReadOnly ThumbnailReaders As New SemaphoreSlim(2)

    Private Shared Sub SetPanelExpanded(panel As FrameworkElement, arrow As Shapes.Path, expanded As Boolean)
        panel.Visibility = If(expanded, Visibility.Visible, Visibility.Collapsed)
        arrow.Data = Geometry.Parse(If(expanded, "M0,5L5,0 10,5", "M0,0L5,5 10,0"))
    End Sub

    Private Sub UpdateBackgroundLabel()
        BackgroundImageRow.Visibility = If(PlainBackground.Checked, Visibility.Collapsed, Visibility.Visible)
        ImageEffects.Visibility = BackgroundImageRow.Visibility
        Dim library = FrmMain.Backgrounds
        Dim theme = PageTheme.Current
        Dim state = library.ForTheme(theme)
        Dim path = FrmMain.ActiveBackgroundPath
        LabImagePath.Text = If(path Is Nothing, TrSource("主题默认背景"), IO.Path.GetFileName(path))
        LabImagePath.ToolTip = path
        For Each pic In library.Pictures
            pic.IsCurrent = String.Equals(pic.FilePath, path, StringComparison.OrdinalIgnoreCase)
        Next
        BtnResetBg.IsEnabled = path IsNot Nothing OrElse state.Shuffle OrElse Not String.IsNullOrEmpty(state.Selected)
        BtnGallery.IsEnabled = library.Pictures.Count > 0
        GallerySummary.Text = TrFormat("Settings.BackgroundLibrary", library.Pictures.Count)
        System.Windows.Automation.AutomationProperties.SetName(BtnGallery, GallerySummary.Text)
        Dim count = library.Eligible(theme).Count()
        BackgroundRotationRow.Visibility = If(count > 0, Visibility.Visible, Visibility.Collapsed)
        BtnNextBg.IsEnabled = count > 1 OrElse path Is Nothing
        Dim title = PageTheme.Choices.First(Function(item) item.Key = theme).Title
        ShuffleBackground.Text = TrFormat("Settings.ShuffleBackground", TrSource(title))
        ShuffleBackground.Checked = state.Shuffle
    End Sub

    Private Sub SetGalleryOpen(expanded As Boolean)
        SetPanelExpanded(BackgroundGallery, GalleryArrow, expanded)
        BackgroundGallery.ItemsSource = If(expanded, FrmMain.Backgrounds.Pictures.ToArray(), Nothing)
    End Sub

    Private Sub ToggleGallery() Handles BtnGallery.Click
        SetGalleryOpen(BackgroundGallery.Visibility <> Visibility.Visible)
    End Sub

    Private Sub CommitBackground(Optional advance As Boolean = False)
        FrmMain.LoadBackgroundImage(advance, edited:=True)
        UpdateBackgroundLabel()
    End Sub

    Private Sub SelectBackgroundImages() Handles BtnSelectBg.Click
        Dim picker As New OpenFileDialog With {
            .Filter = Tr("Settings.BackgroundFilter"), .Title = TrSource("选择背景图片"), .Multiselect = True
        }
        If picker.ShowDialog(Window.GetWindow(Me)).GetValueOrDefault() Then AddBackgroundImages(picker.FileNames)
    End Sub

    Private Sub AddBackgroundImages(paths As String())
        Dim first = FrmMain.Backgrounds.AddFiles(paths, PageTheme.Current)
        If first Is Nothing Then Return
        CommitBackground()
        SetGalleryOpen(True)
        If FrmMain.ActiveBackgroundPath <> first.FilePath Then Hint(TrSource("无法读取所选背景图片。"), HintType.Red)
    End Sub

    Private Sub ResetBackgroundImage() Handles BtnResetBg.Click
        Dim state = FrmMain.Backgrounds.ForTheme(PageTheme.Current)
        state.Selected = ""
        state.Shuffle = False
        state.Used = Array.Empty(Of String)()
        CommitBackground()
    End Sub

    Private Sub ChangeShuffle(sender As Object, user As Boolean) Handles ShuffleBackground.Change
        If Not user Then Return
        Dim state = FrmMain.Backgrounds.ForTheme(PageTheme.Current)
        state.Shuffle = ShuffleBackground.Checked
        If state.Shuffle AndAlso String.IsNullOrEmpty(state.Selected) Then state.Selected = Nothing
        CommitBackground()
    End Sub

    Private Sub NextBackground() Handles BtnNextBg.Click
        CommitBackground(True)
    End Sub

    Private Sub UseBackground(sender As Object, e As RoutedEventArgs)
        Dim pic = DirectCast(DirectCast(sender, Button).DataContext, Picture)
        Dim key = PageTheme.Current
        Dim added = Not pic.Themes.Contains(key)
        FrmMain.Backgrounds.Assign(pic, key, True)
        FrmMain.Backgrounds.ForTheme(key).Selected = pic.FilePath
        CommitBackground()
        If added Then SetGalleryOpen(True)
        If FrmMain.ActiveBackgroundPath <> pic.FilePath Then Hint(TrSource("无法读取所选背景图片。"), HintType.Red)
    End Sub

    Private Sub RemoveBackground(sender As Object, e As RoutedEventArgs)
        Dim pic = DirectCast(DirectCast(sender, Button).DataContext, Picture)
        FrmMain.Backgrounds.Remove(pic)
        CommitBackground()
        SetGalleryOpen(FrmMain.Backgrounds.Pictures.Count > 0)
    End Sub

    Private Async Sub LoadBackgroundThumbnail(sender As Object, e As RoutedEventArgs)
        Dim preview = DirectCast(sender, Image)
        Dim pic = TryCast(preview.DataContext, Picture)
        If pic Is Nothing OrElse preview.Source IsNot Nothing Then Return
        Dim placeholder = DirectCast(preview.FindName("Unavailable"), TextBlock)
        Await ThumbnailReaders.WaitAsync()
        Try
            If Not preview.IsLoaded OrElse preview.DataContext IsNot pic Then Return
            Dim source = Await Task.Run(Function() LocalImage.Read(pic.FilePath, 240))
            If preview.DataContext IsNot pic Then Return
            preview.Source = source
            placeholder.Visibility = Visibility.Collapsed
        Catch ex As Exception
            If preview.DataContext Is pic Then placeholder.Visibility = Visibility.Visible
        Finally
            ThumbnailReaders.Release()
        End Try
    End Sub

    Private Sub LoadBackgroundThemes(sender As Object, e As RoutedEventArgs)
        Dim row = DirectCast(sender, WrapPanel)
        Dim pic = TryCast(row.DataContext, Picture)
        If pic Is Nothing Then Return
        row.Children.Clear()
        AddThemeTag(row, "*", TrSource("全部主题"))
        For Each choice In PageTheme.Choices
            AddThemeTag(row, choice.Key, TrSource(choice.Title))
        Next
        RefreshThemeTags(row, pic)
    End Sub

    Private Sub AddThemeTag(row As WrapPanel, key As String, title As String)
        Dim tag As New ToggleButton With {.Tag = key, .Content = title}
        tag.SetResourceReference(StyleProperty, "ThemeTag")
        AddHandler tag.Click, AddressOf ChangeBackgroundTheme
        row.Children.Add(tag)
    End Sub

    Private Shared Sub RefreshThemeTags(row As WrapPanel, pic As Picture)
        For Each tag As ToggleButton In row.Children
            Dim key = CStr(tag.Tag)
            tag.IsChecked = If(key = "*", PageTheme.Choices.All(Function(item) pic.Themes.Contains(item.Key)),
                               pic.Themes.Contains(key))
        Next
    End Sub

    Private Sub ChangeBackgroundTheme(sender As Object, e As RoutedEventArgs)
        Dim tag = DirectCast(sender, ToggleButton)
        Dim pic = DirectCast(tag.DataContext, Picture)
        Dim key = CStr(tag.Tag)
        For Each item In PageTheme.Choices
            If key = "*" OrElse key = item.Key Then
                FrmMain.Backgrounds.Assign(pic, item.Key, tag.IsChecked.GetValueOrDefault())
            End If
        Next
        RefreshThemeTags(DirectCast(tag.Parent, WrapPanel), pic)
        CommitBackground()
    End Sub
End Class
