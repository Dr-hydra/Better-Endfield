Partial Public Class AppearancePage
    Private Shared Sub AddChoice(combo As MyComboBox, label As String, tag As String)
        Dim item As New MyComboBoxItem With {.Content = label, .Tag = tag, .ToolTip = label}
        item.SetResourceReference(StyleProperty, "MyComboBoxItem")
        combo.Items.Add(item)
    End Sub

    Friend Shared Function TargetLabel(item As JsonElement) As String
        Dim id = DesktopRpc.ValueText(item, "character")
        If DesktopRpc.ValueText(item, "targetKind") = "weapon" Then
            Dim label = DesktopRpc.ValueText(item, "targetName")
            Return If(label.Length > 0, label, TrSource("武器") & " " & id.Split("_"c).Last())
        End If
        Select Case DesktopRpc.ValueText(item, "targetKind")
            Case "npc"
                Return "NPC · " & id
            Case "enemy"
                Return TrSource("敌人") & " · " & id
            Case "effect"
                Return TrSource("特效") & " · " & id
            Case "object"
                Return TrSource("物件") & " · " & id
            Case "scene"
                Return TrSource("场景") & " · " & id
        End Select
        Return LocalizedCharacterName(id, TrSource("角色"))
    End Function

    Private Sub BuildFilter()
        Dim target = TryCast(CharacterFilter.SelectedValue, String)
        Dim group = If(PendingGroup, TryCast(GroupFilter.SelectedValue, String))
        PendingGroup = Nothing
        CharacterFilter.Items.Clear()
        AddChoice(CharacterFilter, TrSource("全部目标"), "")
        For Each entry In System.Linq.Enumerable.DistinctBy(Cards, Function(c) DesktopRpc.ValueText(c.Package, "targetKey"))
            AddChoice(CharacterFilter, entry.Target.Text, DesktopRpc.ValueText(entry.Package, "targetKey"))
        Next
        CharacterFilter.SelectedValue = target
        If CharacterFilter.SelectedIndex < 0 Then CharacterFilter.SelectedIndex = 0
        GroupFilter.Items.Clear()
        AddChoice(GroupFilter, TrSource("全部模型"), "")
        AddChoice(GroupFilter, TrSource("我的收藏"), "favorites")
        AddChoice(GroupFilter, TrSource("已启用"), "active")
        AddChoice(GroupFilter, TrSource("未分组"), "none")
        For Each item In DesktopRpc.Items(Library, "groups").OrderBy(Function(g) DesktopRpc.ValueText(g, "name"))
            Dim label = DesktopRpc.ValueText(item, "name")
            AddChoice(GroupFilter, label, "group:" & label)
        Next
        GroupFilter.SelectedValue = group
        If GroupFilter.SelectedIndex < 0 Then GroupFilter.SelectedIndex = 0
    End Sub

    Private Function GroupName() As String
        Dim key = If(TryCast(GroupFilter.SelectedValue, String), "")
        Return If(key.StartsWith("group:", StringComparison.Ordinal), key.Substring(6), "")
    End Function

    Private Function Members(name As String) As HashSet(Of String)
        Return DesktopRpc.Items(Library, "groups").
            Where(Function(g) name = "" OrElse DesktopRpc.ValueText(g, "name") = name).
            SelectMany(Function(g) DesktopRpc.Items(g, "ids")).Select(Function(id) id.ToString()).ToHashSet(StringComparer.Ordinal)
    End Function

    Private Sub ApplyFilter()
        If Loading OrElse Library.ValueKind <> JsonValueKind.Object Then Return
        Dim target = TryCast(CharacterFilter.SelectedValue, String)
        Dim filter = TryCast(GroupFilter.SelectedValue, String)
        Dim group = GroupName()
        Dim ids = Members(group)
        Dim query = SearchBox.Text.Trim()
        Dim count = 0
        GroupTools.Visibility = If(group.Length > 0, Visibility.Visible, Visibility.Collapsed)
        EnableGroupButton.IsEnabled = Cards.Any(Function(c) ids.Contains(c.Id))
        DisableGroupButton.IsEnabled = Cards.Any(Function(c) ids.Contains(c.Id) AndAlso c.EnableModel.Checked)
        For Each card In Cards
            Dim show = (String.IsNullOrEmpty(target) OrElse DesktopRpc.ValueText(card.Package, "targetKey") = target) AndAlso
                card.SearchTerms.Contains(query, StringComparison.CurrentCultureIgnoreCase)
            Select Case filter
                Case "favorites" : show = show AndAlso card.Package.GetProperty("favorite").GetBoolean()
                Case "active" : show = show AndAlso card.EnableModel.Checked
                Case "none" : show = show AndAlso Not ids.Contains(card.Id)
                Case Else : show = show AndAlso (group = "" OrElse ids.Contains(card.Id))
            End Select
            card.Visibility = If(show, Visibility.Visible, Visibility.Collapsed)
            If show Then count += 1
        Next
        CountLabel.Text = $"{count} / {Cards.Count}"
        EmptyHint.Visibility = If(count = 0, Visibility.Visible, Visibility.Collapsed)
        EmptyHint.Text = TrSource(If(Cards.Count = 0, "将 BEM 或 ZIP 拖到窗口即可导入", "没有符合条件的模型"))
    End Sub

    Private Sub BuildPackages()
        Packages.Children.Clear()
        Cards.Clear()
        Notices.Text = String.Join(Environment.NewLine, DesktopRpc.Items(Library, "notices").Select(Function(n) TrSource(n.ToString())))
        Notices.Visibility = If(Notices.Text.Length > 0, Visibility.Visible, Visibility.Collapsed)
        ' Keep the host's name order within each target so the displayed order matches prefab stacking.
        For Each item In DesktopRpc.Items(Library, "packages").OrderBy(Function(p) TargetLabel(p))
            Dim card As New BemModelCard(item, TargetLabel(item))
            Cards.Add(card)
            Packages.Children.Add(card)
            AddHandler card.OpenDetails.Click, Sub()
                SavedOffset = PanBack.VerticalOffset
                ShowDetail(card)
                PanBack.ScrollToTop()
            End Sub
            AddHandler card.Star.Click, Async Sub() Await ToggleFavoriteAsync(card, card.Star)
            AddHandler card.EnableModel.Change, Async Sub(sender, user)
                If user Then Await ToggleModelAsync(card, card.EnableModel)
            End Sub
            LoadCover(card, LoadVersion)
        Next
        DisableAllButton.IsEnabled = Cards.Any(Function(c) c.EnableModel.Checked)
    End Sub

    Private Async Sub LoadCover(card As BemModelCard, version As Integer)
        Try
            Dim directory = DesktopRpc.ValueText(card.Package, "assetDirectory")
            Dim source As ImageSource
            Await CoverReaders.WaitAsync()
            Try
                If version <> LoadVersion Then Return
                source = Await Task.Run(Function() BemModelCard.ReadCover(directory))
            Finally
                CoverReaders.Release()
            End Try
            If version <> LoadVersion Then Return
            If source Is Nothing Then
                Dim key = DesktopRpc.ValueText(card.Package, "character")
                If Not Icons.ContainsKey(key) OrElse Icons(key).IsFaulted Then Icons(key) = LoadIconAsync(key)
                source = Await Icons(key)
                card.Cover.Height = 96
            Else
                card.Cover.Stretch = If(source.Width / source.Height > 1.25, Stretch.UniformToFill, Stretch.Uniform)
                card.Cover.ClipToBounds = True
            End If
            If source Is Nothing OrElse version <> LoadVersion Then Return
            card.Cover.Source = source
            card.Fallback.Visibility = Visibility.Collapsed
            If SelectedCard Is card Then DetailCover.Source = source
        Catch ex As Exception
            If Not Backend.Closing Then Logger.Warn(ex, "BEM cover")
        End Try
    End Sub

    Private Async Function LoadIconAsync(id As String) As Task(Of ImageSource)
        Dim result = Await Backend.CallAsync("assets.getIcon", New With {.id = id})
        Dim encoded = DesktopRpc.ValueText(result, "pngBase64")
        If encoded.Length = 0 Then Return Nothing
        Using stream As New MemoryStream(Convert.FromBase64String(encoded))
            Dim image As New BitmapImage()
            image.BeginInit()
            image.CacheOption = BitmapCacheOption.OnLoad
            image.StreamSource = stream
            image.DecodePixelWidth = 192
            image.EndInit()
            image.Freeze()
            Return image
        End Using
    End Function

    Friend Sub OpenPackage(id As String)
        SavedOffset = 0
        ShowDetail(Cards.FirstOrDefault(Function(c) c.Id = id))
        PanBack.ScrollToTop()
    End Sub

    Private AuthorView As BemAuthorView
    Private PreferStandard As Boolean

    Private Sub ShowDetail(card As BemModelCard)
        If card Is Nothing OrElse card.Id <> SelectedCard?.Id Then
            PreferStandard = False
            CloseAuthor()
        End If
        SelectedCard = card
        LibraryView.Visibility = If(card Is Nothing, Visibility.Visible, Visibility.Collapsed)
        DetailView.Visibility = If(card Is Nothing, Visibility.Collapsed, Visibility.Visible)
        OptionsPanel.Children.Clear()
        If card Is Nothing Then Return
        Dim item = card.Package
        DetailTitle.Content = card.ModelName.Text
        DetailMeta.Text = MetaSummary(item)
        If card.ScopeBadge.Visibility = Visibility.Visible Then DetailMeta.Text &= "  ·  " & card.ScopeCaption.Text
        Dim prefabNotice = DesktopRpc.ValueText(item, "prefabNotice")
        If prefabNotice.Length > 0 Then DetailMeta.Text &= Environment.NewLine & prefabNotice
        DetailCover.Source = card.Cover.Source
        DetailTarget.Text = card.Target.Text
        DetailToggle.Text = TrSource("启用模型")
        DetailToggle.SetChecked(card.EnableModel.Checked, False)
        FavoriteButton.Content = card.Star.ToolTip
        ResetCoverButton.Visibility = If(File.Exists(Path.Combine(DesktopRpc.ValueText(item, "assetDirectory"), "thumbnail.webp")),
                                         Visibility.Visible, Visibility.Collapsed)
        Dim options = If(item.GetProperty("isComposable").GetBoolean(), BuildOptionsPanel(item, card.Id),
                         BuildAppearancePanel(item, card.Id))
        If options IsNot Nothing Then OptionsPanel.Children.Add(options)
        ShowDetailMode(card)
    End Sub

    Private Sub ShowDetailMode(card As BemModelCard)
        Dim custom = card.HasAuthorPage AndAlso Not PreferStandard
        AuthorButton.Visibility = If(card.HasAuthorPage, Visibility.Visible, Visibility.Collapsed)
        AuthorButton.Content = TrSource(If(custom, "标准详情", "作者页面"))
        DetailInfo.Visibility = If(custom, Visibility.Collapsed, Visibility.Visible)
        OptionsCard.Visibility = If(custom OrElse OptionsPanel.Children.Count = 0, Visibility.Collapsed, Visibility.Visible)
        AuthorHost.Visibility = If(custom, Visibility.Visible, Visibility.Collapsed)
        AuthorToggle.Visibility = AuthorHost.Visibility
        If Not custom Then
            CloseAuthor()
            Return
        End If

        AuthorToggle.Text = TrSource("启用模型")
        AuthorToggle.SetChecked(card.EnableModel.Checked, False)
        ResizeAuthor()
        Dim page = TryCast(AuthorHost.Child, BemAuthorView)
        If page Is Nothing Then
            page = New BemAuthorView(Backend)
            AddHandler page.Unavailable, Async Sub()
                If AuthorView IsNot page Then Return
                Hint(TrSource("作者页面不可用，已切换到标准详情。"))
                Await SwitchToStandardAsync()
            End Sub
            AuthorHost.Child = page
        End If
        AuthorView = page
        page.Bind(card)
    End Sub

    Private Sub ResizeAuthor() Handles PanBack.SizeChanged, DetailHeader.SizeChanged
        If AuthorHost Is Nothing OrElse AuthorHost.Visibility <> Visibility.Visible Then Return
        Dim margin = AppearanceBody.Margin
        AuthorHost.Height = Math.Max(280, PanBack.ActualHeight - margin.Top - margin.Bottom -
                                         DetailHeader.ActualHeight - DetailHeader.Margin.Bottom - 1)
    End Sub

    Private Sub CloseAuthor() Handles Me.Unloaded
        If AuthorView Is Nothing Then Return
        AuthorView.Suspend()
        AuthorView = Nothing
    End Sub

    Private Async Sub ChangeDetailMode() Handles AuthorButton.Click
        If SelectedCard Is Nothing Then Return
        If AuthorView IsNot Nothing Then
            Await SwitchToStandardAsync()
        Else
            PreferStandard = False
            ShowDetailMode(SelectedCard)
            PanBack.ScrollToTop()
        End If
    End Sub

    Private Async Function SwitchToStandardAsync() As Task
        PreferStandard = True
        ShowDetailMode(SelectedCard)
        PanBack.ScrollToTop()
        ' The web editor saves directly. Rebuild the native controls from disk
        ' when switching back, without remounting the iframe on each edit.
        Await Backend.RunAsync(AddressOf LoadAsync, OptionsPanel)
    End Function

    Private Sub ReturnToList() Handles BackButton.Click
        ShowDetail(Nothing)
        PanBack.ScrollToVerticalOffset(SavedOffset)
    End Sub

    Private Async Sub ToggleDetail(sender As Object, user As Boolean) Handles DetailToggle.Change, AuthorToggle.Change
        If user Then Await ToggleModelAsync(SelectedCard, DirectCast(sender, MyCheckBox))
    End Sub

    Private Function ToggleFavoriteAsync(card As BemModelCard, control As UIElement) As Task
        Return RunPackageAsync("model.setFavorite", New With {.id = card.Id,
                               .favorite = Not card.Package.GetProperty("favorite").GetBoolean()}, Nothing, control)
    End Function

    Private Async Sub FavoriteDetail() Handles FavoriteButton.Click
        Await ToggleFavoriteAsync(SelectedCard, FavoriteButton)
    End Sub

    Private Async Sub ChangeCover(sender As Object, e As RoutedEventArgs) Handles CoverButton.Click, ResetCoverButton.Click
        Dim id = SelectedCard.Id
        Dim file As String = Nothing
        If sender Is CoverButton Then
            Dim picker As New OpenFileDialog With {.Filter = TrSource("图片") & "|*.jpg;*.jpeg;*.png;*.webp;*.bmp;*.gif"}
            If Not picker.ShowDialog(Window.GetWindow(Me)).GetValueOrDefault() Then Return
            file = picker.FileName
        End If
        Await Backend.RunAsync(Async Function()
            Dim data = If(file Is Nothing, "", Await Task.Run(Function() BemModelCard.EncodeCover(file)))
            Await Backend.CallAsync("model.setCover", New With {.id = id, .image = data})
            Await LoadAsync()
        End Function, DetailView)
    End Sub

    Private Sub PreviewModel() Handles PreviewButton.Click
        BemPreviewWindow.Open(Backend, SelectedCard.Id, SelectedCard.ModelName.Text, Window.GetWindow(Me),
                              Async Sub() Await Backend.RunAsync(AddressOf LoadAsync))
    End Sub

    Private Async Sub RemoveModel() Handles RemoveButton.Click
        Dim card = SelectedCard
        If Not Confirm("移除模型", {card.ModelName.Text, TrSource("将同时删除本地封面和已解包的资源。")}, "移除", True) Then Return
        Await RunPackageAsync("model.removePackage", New With {.id = card.Id}, Nothing, RemoveButton)
    End Sub
End Class
