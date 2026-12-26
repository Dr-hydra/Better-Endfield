Partial Public Class AppearancePage
    Private Shared Function ActionButton(text As String, Optional primary As Boolean = False) As Button
        Dim button As New Button With {.Content = TrSource(text), .Height = 34, .Padding = New Thickness(14, 0, 14, 0),
                                      .HorizontalAlignment = HorizontalAlignment.Left, .Margin = New Thickness(0, 4, 8, 4)}
        button.SetResourceReference(StyleProperty, If(primary, "UiPrimaryButton", "UiActionButton"))
        Return button
    End Function

    Private Function Confirm(title As String, lines As IEnumerable(Of String), action As String,
                             Optional danger As Boolean = False) As Boolean
        Dim dialog As New BeConfirmDialog(TrSource(title), lines, TrSource(action), TrSource("取消"), danger) With {
            .Owner = Window.GetWindow(Me)}
        Return dialog.ShowDialog().GetValueOrDefault()
    End Function

    Private Shared Function Conflicts(card As BemModelCard) As IEnumerable(Of String)
        Return DesktopRpc.Items(card.Package, "conflicts").Select(Function(i) i.GetString())
    End Function

    ' Membership may include alternatives. Only a selection for activation is exclusive.
    Private Function PickModels(title As String, models As IEnumerable(Of BemModelCard), selected As HashSet(Of String),
                                Optional nameBox As MyTextBox = Nothing) As Boolean
        Dim choosing = nameBox Is Nothing
        Dim dialog As New Window With {.Owner = Window.GetWindow(Me), .Title = TrSource(title), .Width = 520,
            .Height = Math.Min(SystemParameters.WorkArea.Height * 0.85, 600), .MinWidth = 350, .MinHeight = 280,
            .WindowStartupLocation = WindowStartupLocation.CenterOwner, .ShowInTaskbar = False}
        PageTheme.Apply(dialog)
        dialog.SetResourceReference(Control.BackgroundProperty, "UiHistorySurface")
        Dim panel As New DockPanel With {.Margin = New Thickness(20)}
        dialog.Content = panel
        Dim header As New ContentControl With {.Content = dialog.Title, .Margin = New Thickness(0, 0, 0, 12),
                                              .HorizontalAlignment = HorizontalAlignment.Left}
        header.SetResourceReference(Control.TemplateProperty, "UiPageHeading")
        DockPanel.SetDock(header, Dock.Top)
        panel.Children.Add(header)
        If choosing Then
            Dim note As New TextBlock With {.Text = TrSource("部分模型修改了相同资源。请选择本次要启用的模型，分组成员保持不变。"),
                                            .TextWrapping = TextWrapping.Wrap, .Margin = New Thickness(0, 0, 0, 12)}
            DockPanel.SetDock(note, Dock.Top)
            panel.Children.Add(note)
        Else
            DockPanel.SetDock(nameBox, Dock.Top)
            panel.Children.Add(nameBox)
        End If
        Dim search As New MyTextBox With {.HintText = TrSource("搜索模型、角色或作者"), .Height = 34, .Margin = New Thickness(0, 8, 0, 10)}
        DockPanel.SetDock(search, Dock.Top)
        panel.Children.Add(search)
        Dim actions As New StackPanel With {.Orientation = Orientation.Horizontal, .HorizontalAlignment = HorizontalAlignment.Right,
                                            .Margin = New Thickness(0, 12, 0, 0)}
        DockPanel.SetDock(actions, Dock.Bottom)
        panel.Children.Add(actions)
        Dim cancel = ActionButton("取消")
        cancel.IsCancel = True
        Dim save = ActionButton(If(choosing, "启用", "保存"), True)
        actions.Children.Add(cancel)
        actions.Children.Add(save)
        Dim rows As New StackPanel()
        panel.Children.Add(New MyScrollViewer With {.Content = rows, .VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
                                                    .HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled})
        Dim switches As New Dictionary(Of String, MyCheckBox)
        For Each card In models
            Dim toggle As New MyCheckBox With {.Text = card.ModelName.Text & "  ·  " & card.Target.Text,
                                               .Margin = New Thickness(0, 0, 0, 6), .Checked = selected.Contains(card.Id)}
            switches.Add(card.Id, toggle)
            rows.Children.Add(toggle)
            AddHandler search.TextChanged, Sub()
                toggle.Visibility = If(card.SearchTerms.Contains(search.Text.Trim(), StringComparison.CurrentCultureIgnoreCase),
                                       Visibility.Visible, Visibility.Collapsed)
            End Sub
            AddHandler toggle.Change, Sub(sender, user)
                If Not user Then Return
                If toggle.Checked Then
                    If choosing Then
                        For Each id In Conflicts(card)
                            If selected.Remove(id) Then switches(id).SetChecked(False, False)
                        Next
                    End If
                    selected.Add(card.Id)
                Else
                    selected.Remove(card.Id)
                End If
                If choosing Then save.IsEnabled = selected.Count > 0
            End Sub
        Next
        AddHandler save.Click, Sub()
            If Not choosing Then
                Dim name = nameBox.Text.Trim()
                If name.Length = 0 OrElse DesktopRpc.Items(Library, "groups").Any(
                    Function(g) DesktopRpc.ValueText(g, "name") <> CStr(nameBox.Tag) AndAlso
                        name.Equals(DesktopRpc.ValueText(g, "name"), StringComparison.OrdinalIgnoreCase)) Then
                    nameBox.Text = ""
                    nameBox.HintText = TrSource("请输入未使用的分组名称")
                    nameBox.Focus()
                    Return
                End If
            End If
            dialog.DialogResult = True
        End Sub
        Return dialog.ShowDialog().GetValueOrDefault()
    End Function

    Private Async Sub EditGroup(sender As Object, e As RoutedEventArgs) Handles NewGroupButton.Click, EditGroupButton.Click, DeleteGroupButton.Click
        Dim original = If(sender Is NewGroupButton, "", GroupName())
        Dim ids = If(original.Length = 0, New HashSet(Of String), Members(original))
        ids.IntersectWith(Cards.Select(Function(c) c.Id))
        Dim name = ""
        If sender Is DeleteGroupButton Then
            If Not Confirm("删除分组", {original, TrSource("仅删除分组，保留模型和启用状态。")}, "删除", True) Then Return
        Else
            Dim input As New MyTextBox With {.Height = 34, .Text = original, .Tag = original, .HintText = TrSource("分组名称")}
            If Not PickModels(If(original.Length = 0, "新建分组", "编辑分组"), Cards, ids, input) Then Return
            name = input.Text.Trim()
        End If
        Await Backend.RunAsync(Async Function()
            Await Backend.CallAsync("model.editGroup", New With {.original = original, .name = name, .ids = ids.ToArray()})
            PendingGroup = If(name.Length > 0, "group:" & name, "")
            SearchBox.Clear()
            CharacterFilter.SelectedIndex = 0
            Await LoadAsync()
        End Function, LibraryView)
    End Sub

    Private Async Sub ToggleGroup(sender As Object, e As RoutedEventArgs) Handles EnableGroupButton.Click, DisableGroupButton.Click
        Dim membersOfGroup = Members(GroupName())
        Dim models = Cards.Where(Function(c) membersOfGroup.Contains(c.Id)).ToArray()
        Await SetEnabledAsync(models, sender Is EnableGroupButton)
    End Sub

    Private Async Function ToggleModelAsync(card As BemModelCard, toggle As MyCheckBox) As Task
        Dim desired = toggle.Checked
        toggle.SetChecked(Not desired, False)
        Await SetEnabledAsync({card}, desired)
    End Function

    Private Async Function SetEnabledAsync(models As BemModelCard(), enabled As Boolean) As Task
        Dim selected As New HashSet(Of String)(StringComparer.Ordinal)
        For Each card In models.OrderByDescending(Function(c) c.EnableModel.Checked)
            If Not enabled OrElse Not selected.Overlaps(Conflicts(card)) Then selected.Add(card.Id)
        Next
        If selected.Count = 0 Then Return
        If selected.Count <> models.Length AndAlso Not PickModels("选择要启用的模型", models, selected) Then Return
        Dim replacements = Cards.Where(Function(c) enabled AndAlso c.EnableModel.Checked AndAlso selected.Overlaps(Conflicts(c))).ToArray()
        Dim globalModels = models.Where(Function(c) enabled AndAlso selected.Contains(c.Id) AndAlso Not c.EnableModel.Checked AndAlso
            DesktopRpc.Field(c.Package, "hasGlobalScope").ValueKind = JsonValueKind.True).ToArray()
        Dim warnings As New List(Of String)
        If globalModels.Length > 0 Then
            warnings.Add(TrSource("以下模型声明了全局修改，可能影响其他角色或共用资源。"))
            warnings.AddRange(globalModels.Select(Function(c) c.ModelName.Text & " · " & c.Target.Text))
        End If
        If replacements.Length > 0 Then
            warnings.Add(TrSource("以下模型占用了相同资源，将被停用。"))
            warnings.AddRange(replacements.Select(Function(c) c.ModelName.Text & " · " & c.Target.Text))
        End If
        If warnings.Count > 0 AndAlso Not Confirm(If(globalModels.Length > 0, "启用全局修改", "替换冲突模型"),
            warnings, If(replacements.Length > 0, "替换并启用", "启用")) Then Return
        Await RunPackageAsync("model.setPackagesEnabled", New With {
            .ids = selected.ToArray(), .enabled = enabled, .replace = replacements.Select(Function(c) c.Id).ToArray()
        }, Nothing, SectionPackages)
    End Function
End Class
