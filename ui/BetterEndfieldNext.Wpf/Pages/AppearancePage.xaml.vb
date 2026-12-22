Imports System.Globalization
Imports System.Text.Json

''' <summary>
''' 角色外观专页：BEM 包管理、外观设置、获取模型。
''' <para>
''' 包管理与外观设置使用 <c>model.*</c> RPC。预览和组合各有独立窗口，转换操作从创作者工具终端进入。
''' </para>
''' </summary>
Partial Public Class AppearancePage
    Inherits MyPageRight

    Private ReadOnly Backend As DesktopRpc
    ''' <summary>页内跳转回调（由 FormMain 注入），用于「创意工坊」等跨标签页跳转。</summary>
    Private ReadOnly NavigateTo As Func(Of String, Task)
    Private ReadOnly PackageEntries As New List(Of (Character As String, Element As FrameworkElement))
    Private Library As JsonElement
    Private Importing As Boolean
    Private Loading As Boolean

    Friend Sub New(backend As DesktopRpc, Optional navigateTo As Func(Of String, Task) = Nothing)
        Me.Backend = backend
        Me.NavigateTo = navigateTo
        InitializeComponent()
        CharacterFilter.SelectedValuePath = "Tag"
        AddHandler CharacterFilter.SelectionChanged, Sub(sender, e) ApplyFilter()
    End Sub

    Friend Async Function LoadAsync() As Task
        Loading = True
        Try
            Library = Await Backend.CallAsync("model.listPackages")
            BuildSettings()
            BuildFilter()
            BuildPackages()
        Finally
            Loading = False
        End Try
    End Function

    Friend Sub ShowSection(section As String)
        SectionPackages.Visibility = If(section = "packages", Visibility.Visible, Visibility.Collapsed)
        SectionSettings.Visibility = If(section = "model-settings", Visibility.Visible, Visibility.Collapsed)
        SectionSources.Visibility = If(section = "sources", Visibility.Visible, Visibility.Collapsed)
        PanBack.ScrollToTop()
    End Sub

#Region "外观设置"

    Private Sub BuildSettings()
        Dim preferences = DesktopRpc.Field(Library, "settings")
        SettingsPanel.Children.Clear()

        SettingsPanel.Children.Add(ToggleSetting(preferences, "standaloneLod", "锁定高精度 LOD",
            "有模型包处于启用状态时由包自身决定，此处设置不生效。"))
        SettingsPanel.Children.Add(ToggleSetting(preferences, "hotSwitch", "实验：模型热切换",
            "开启后需重启游戏。之后切换包、外观、组件或应用滑条，在切换配队或重新打开详情时更新。会增加内存占用。"))
        SettingsPanel.Children.Add(ToggleSetting(preferences, "cloneSupport", "实验：克隆模型支持", Nothing))
        SettingsPanel.Children.Add(ToggleSetting(preferences, "releaseRetiredResources", "实验：释放旧模型资源", Nothing))
        SettingsPanel.Children.Add(ToggleSetting(preferences, "fastLoading", "加载速度优先", Nothing))
        SettingsPanel.Children.Add(ToggleSetting(preferences, "skipValidation", "实验：关闭模型校验",
            "开启后会跳过兼容性和容量校验，可能导致游戏崩溃或模型错乱，风险自行承担。重启游戏后生效。"))
        SettingsPanel.Children.Add(ToggleSetting(preferences, "forceApply", "实验：强制应用模型修改",
            "开启后忽略运行时校验且失败不回滚，可能导致游戏崩溃或模型错乱。重启游戏后生效。"))
        SettingsPanel.Children.Add(ToggleSetting(preferences, "modelOverlayEnabled", "模型悬浮窗", Nothing))
        SettingsPanel.Children.Add(ToggleSetting(preferences, "modelOverlayVisible", "进入游戏时显示", Nothing))

        Dim hotkey = DesktopRpc.ValueText(preferences, "modelOverlayHotkey")
        Dim keycap As New BeKeycap(If(hotkey = "NONE", "", hotkey))
        AddHandler keycap.ValueCommitted, Async Sub(shortcut)
            Await CommitSettingAsync("modelOverlayHotkey", If(String.IsNullOrEmpty(shortcut), "NONE", shortcut),
                                     Sub() keycap.Revert(), keycap)
        End Sub
        SettingsPanel.Children.Add(New BeRow("显示／隐藏快捷键", keycap))
    End Sub

    Private Function ToggleSetting(preferences As JsonElement, key As String, title As String, hint As String) As FrameworkElement
        Dim value = DesktopRpc.Field(preferences, key)
        Dim box As New MyCheckBox With {.Text = title}
        box.SetChecked(value.ValueKind = JsonValueKind.True, False)
        AddHandler box.Change, Async Sub(sender, user)
            If Not user OrElse Loading Then Return
            Dim desired = box.Checked
            Await CommitSettingAsync(key, desired, Sub() box.SetChecked(Not desired, False), box)
        End Sub
        Dim row As New BeRow("", box)
        If String.IsNullOrEmpty(hint) Then Return row
        Dim panel As New StackPanel()
        panel.Children.Add(row)
        panel.Children.Add(New TextBlock With {
            .Text = hint, .TextWrapping = TextWrapping.Wrap, .Margin = New Thickness(0, 0, 0, 12)
        })
        Return panel
    End Function

    Private Async Function CommitSettingAsync(key As String, value As Object, revert As Action, control As UIElement) As Task
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.CallAsync("model.setSetting", New With {.key = key, .value = value})
            Catch
                revert()
                Throw
            End Try
        End Function, control)
    End Function

#End Region

#Region "模型包"

    Private Sub BuildFilter()
        Dim characters = DesktopRpc.Items(Library, "packages").
            Select(Function(item) DesktopRpc.ValueText(item, "character")).
            Where(Function(characterName) characterName.Length > 0).
            Distinct(StringComparer.Ordinal).
            OrderBy(Function(characterName) characterName, StringComparer.Ordinal).
            ToArray()

        Dim previous = TryCast(CharacterFilter.SelectedValue, String)
        CharacterFilter.Items.Clear()
        CharacterFilter.Items.Add(New MyComboBoxItem With {.Content = "全部角色", .Tag = ""})
        For Each characterName In characters
            CharacterFilter.Items.Add(New MyComboBoxItem With {.Content = characterName, .Tag = characterName})
        Next
        CharacterFilter.SelectedValue = If(characters.Contains(If(previous, "")), previous, "")
    End Sub

    Private Sub ApplyFilter()
        Dim chosen = TryCast(CharacterFilter.SelectedValue, String)
        Dim showAll = String.IsNullOrEmpty(chosen)
        For Each entry In PackageEntries
            entry.Element.Visibility = If(showAll OrElse String.Equals(entry.Character, chosen, StringComparison.Ordinal),
                                           Visibility.Visible, Visibility.Collapsed)
        Next
    End Sub

    Private Sub BuildPackages()
        Packages.Children.Clear()
        PackageEntries.Clear()
        Dim packageItems = DesktopRpc.Items(Library, "packages").
            OrderBy(Function(item) DesktopRpc.ValueText(item, "targetKey"), StringComparer.Ordinal).
            ThenBy(Function(item) DesktopRpc.ValueText(item, "name"), StringComparer.Ordinal).
            ToArray()

        EmptyHint.Visibility = If(packageItems.Length = 0, Visibility.Visible, Visibility.Collapsed)
        DisableAllButton.IsEnabled = packageItems.Any(Function(item) DesktopRpc.Field(item, "enabled").ValueKind = JsonValueKind.True)
        For Each packageItem In packageItems
            Dim card = BuildPackageCard(packageItem)
            Packages.Children.Add(card)
            PackageEntries.Add((DesktopRpc.ValueText(packageItem, "character"), card))
        Next
        ApplyFilter()
    End Sub

    ''' <summary>
    ''' 单个模型包的列表行。默认收起，只显示头像、名称、元信息与启用开关；
    ''' 点标题区展开，展开后才出现外观 / 组件 / 参数与操作按钮。
    ''' </summary>
    Private Function BuildPackageCard(package As JsonElement) As FrameworkElement
        Dim id = DesktopRpc.ValueText(package, "id")
        Dim packageName = DesktopRpc.ValueText(package, "name")
        Dim targetKind = DesktopRpc.ValueText(package, "targetKind")
        Dim targetLabel = If(targetKind = "weapon", "武器", "角色")
        Dim character = DesktopRpc.ValueText(package, "character")
        Dim enabled = DesktopRpc.Field(package, "enabled").ValueKind = JsonValueKind.True

        Dim root As New Border With {
            .CornerRadius = New CornerRadius(5),
            .Margin = New Thickness(0, 0, 0, 8),
            .Padding = New Thickness(0)
        }
        root.SetResourceReference(Border.BackgroundProperty, "ColorBrushCardBackground")

        Dim layout As New StackPanel
        root.Child = layout

        '──── 标题行：头像 + 名称/元信息 + 开关 + 箭头 ────
        Dim header As New Grid With {.Height = 56, .Cursor = Cursors.Hand}
        header.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
        header.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
        header.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
        header.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})

        If targetKind = "character" AndAlso character.Length > 0 Then
            Dim avatar As New Image With {
                .Width = 36,
                .Height = 36,
                .Margin = New Thickness(14, 0, 12, 0),
                .VerticalAlignment = VerticalAlignment.Center
            }
            Grid.SetColumn(avatar, 0)
            header.Children.Add(avatar)
            AddHandler avatar.IsVisibleChanged, Async Sub()
                If avatar.IsVisible AndAlso avatar.Source Is Nothing Then Await LoadIconAsync(avatar, character)
            End Sub
        Else
            '武器包没有角色头像，用一个占位色块保持标题列对齐。
            Dim badge As New Border With {
                .Width = 36,
                .Height = 36,
                .CornerRadius = New CornerRadius(4),
                .Margin = New Thickness(14, 0, 12, 0),
                .VerticalAlignment = VerticalAlignment.Center
            }
            badge.SetResourceReference(Border.BackgroundProperty, "ColorBrushSemiTransparent")
            Dim badgeText As New TextBlock With {
                .Text = "武",
                .FontSize = 15,
                .FontWeight = FontWeights.SemiBold,
                .HorizontalAlignment = HorizontalAlignment.Center,
                .VerticalAlignment = VerticalAlignment.Center
            }
            badgeText.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushGray4")
            badge.Child = badgeText
            Grid.SetColumn(badge, 0)
            header.Children.Add(badge)
        End If

        Dim titles As New StackPanel With {.VerticalAlignment = VerticalAlignment.Center, .Margin = New Thickness(0, 0, 12, 0)}
        Dim nameLine As New StackPanel With {.Orientation = Orientation.Horizontal}
        Dim nameText As New TextBlock With {
            .Text = packageName,
            .FontSize = 14,
            .FontWeight = FontWeights.SemiBold,
            .TextTrimming = TextTrimming.CharacterEllipsis,
            .VerticalAlignment = VerticalAlignment.Center
        }
        nameText.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrush1")
        nameLine.Children.Add(nameText)

        Dim kindPill = New BePill With {.Text = targetLabel, .Margin = New Thickness(8, 0, 0, 0), .VerticalAlignment = VerticalAlignment.Center}
        nameLine.Children.Add(kindPill)
        titles.Children.Add(nameLine)

        Dim metaText As New TextBlock With {
            .Text = MetaSummary(package),
            .FontSize = 12,
            .TextTrimming = TextTrimming.CharacterEllipsis,
            .Margin = New Thickness(0, 3, 0, 0)
        }
        metaText.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushGray3")
        titles.Children.Add(metaText)
        Grid.SetColumn(titles, 1)
        header.Children.Add(titles)

        Dim toggle As New MyCheckBox With {
            .Text = "",
            .VerticalAlignment = VerticalAlignment.Center,
            .Margin = New Thickness(0, 0, 10, 0)
        }
        toggle.SetChecked(enabled, False)
        Grid.SetColumn(toggle, 2)
        header.Children.Add(toggle)

        Dim arrow As New Shapes.Path With {
            .Data = New GeometryConverter().ConvertFromString("M2,4 l-2,2 10,10 10,-10 -2,-2 -8,8 -8,-8 z"),
            .Stretch = Stretch.Uniform,
            .Width = 10,
            .Height = 6,
            .Margin = New Thickness(0, 0, 16, 0),
            .VerticalAlignment = VerticalAlignment.Center,
            .RenderTransform = New RotateTransform(0),
            .RenderTransformOrigin = New Point(0.5, 0.5)
        }
        arrow.SetResourceReference(Shapes.Path.FillProperty, "ColorBrushGray4")
        Grid.SetColumn(arrow, 3)
        header.Children.Add(arrow)
        layout.Children.Add(header)

        '──── 展开区：外观 / 组件 / 参数 + 操作 ────
        Dim body As New StackPanel With {
            .Margin = New Thickness(20, 4, 20, 18),
            .Visibility = Visibility.Collapsed
        }
        layout.Children.Add(body)

        Dim expanded As Boolean
        AddHandler header.MouseLeftButtonUp, Sub(sender, e)
            expanded = Not expanded
            body.Visibility = If(expanded, Visibility.Visible, Visibility.Collapsed)
            Dim transform = DirectCast(arrow.RenderTransform, RotateTransform)
            transform.BeginAnimation(RotateTransform.AngleProperty,
                New Animation.DoubleAnimation(If(expanded, 180.0, 0.0), New Duration(TimeSpan.FromMilliseconds(180))) With {
                    .EasingFunction = New Animation.CubicEase With {.EasingMode = Animation.EasingMode.EaseOut}
                })
        End Sub

        AddHandler toggle.Change, Async Sub(sender, user)
            If Not user OrElse Loading Then Return
            Dim desired = toggle.Checked
            Await RunPackageAsync("model.setPackageEnabled", New With {.id = id, .enabled = desired},
                                  Sub() toggle.SetChecked(Not desired, False), toggle)
        End Sub

        If DesktopRpc.Field(package, "isComposable").ValueKind = JsonValueKind.True Then
            Dim options = BuildOptionsPanel(package, id)
            If options IsNot Nothing Then body.Children.Add(options)
        Else
            Dim appearance = BuildAppearancePanel(package, id)
            If appearance IsNot Nothing Then body.Children.Add(appearance)
        End If

        Dim actions As New StackPanel With {
            .Orientation = Orientation.Horizontal,
            .Margin = New Thickness(0, 12, 0, 0)
        }

        Dim preview As New MyButton With {
            .Text = "预览",
            .Height = 32,
            .MinWidth = 96,
            .Padding = New Thickness(12, 0, 12, 0),
            .HorizontalAlignment = HorizontalAlignment.Left,
            .Margin = New Thickness(0, 0, 10, 0)
        }
        AddHandler preview.Click, Sub(sender, e)
            BemPreviewWindow.Open(Backend, id, packageName, Window.GetWindow(Me))
        End Sub
        actions.Children.Add(preview)

        Dim remove As New MyButton With {
            .Text = "移除",
            .ColorType = MyButton.ColorState.Red,
            .Height = 32,
            .MinWidth = 96,
            .Padding = New Thickness(12, 0, 12, 0),
            .HorizontalAlignment = HorizontalAlignment.Left
        }
        AddHandler remove.Click, Async Sub(sender, e)
            Await RunPackageAsync("model.removePackage", New With {.id = id}, Nothing, remove)
        End Sub
        actions.Children.Add(remove)
        body.Children.Add(actions)
        Return root
    End Function

    ''' <summary>标题行下面那行灰色小字：作者 · 版本 · 大小 · 基线，空项自动跳过。</summary>
    Private Shared Function MetaSummary(package As JsonElement) As String
        Dim baseline = DesktopRpc.Field(package, "gameBaseline")
        Dim baselineText = If(baseline.ValueKind = JsonValueKind.Object,
                              $"基线 {DesktopRpc.ValueText(baseline, "windows")} · hf{DesktopRpc.ValueText(baseline, "hotfix")}",
                              "")
        Dim size = DesktopRpc.Field(package, "size")
        Dim sizeText = If(size.ValueKind = JsonValueKind.Number, $"{size.GetInt64() / 1000000.0:0.0} MB", "")
        Dim parts = {DesktopRpc.ValueText(package, "author"), DesktopRpc.ValueText(package, "version"), sizeText, baselineText}.
            Where(Function(item) Not String.IsNullOrWhiteSpace(item))
        Return If(parts.Any(), String.Join("  ·  ", parts), "未记录元信息")
    End Function

    Private Function BuildAppearancePanel(package As JsonElement, id As String) As FrameworkElement
        Dim appearances = DesktopRpc.Items(package, "appearances").ToArray()
        If appearances.Length = 0 Then Return Nothing
        Dim selected = DesktopRpc.ValueText(package, "selectedAppearance")

        Dim combo As New MyComboBox With {.Height = 32, .SelectedValuePath = "Tag"}
        For Each appearance In appearances
            combo.Items.Add(New MyComboBoxItem With {
                .Content = DesktopRpc.ValueText(appearance, "name"),
                .Tag = DesktopRpc.ValueText(appearance, "id")
            })
        Next
        combo.SelectedValue = selected

        Dim description As New TextBlock With {
            .Text = DescriptionOf(appearances, selected),
            .TextWrapping = TextWrapping.Wrap,
            .FontSize = 12,
            .Margin = New Thickness(0, 2, 0, 0)
        }
        description.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushGray3")

        Dim reverting As Boolean
        AddHandler combo.SelectionChanged, Async Sub(sender, e)
            Dim chosen = TryCast(combo.SelectedValue, String)
            If Loading OrElse reverting OrElse chosen Is Nothing OrElse String.Equals(chosen, selected, StringComparison.Ordinal) Then Return
            reverting = True
            Try
                Await RunPackageAsync("model.setAppearance", New With {.id = id, .appearanceId = chosen},
                                      Sub() combo.SelectedValue = selected, combo)
            Finally
                reverting = False
            End Try
        End Sub

        Dim panel As New StackPanel
        panel.Children.Add(New BeRow("外观", combo))
        panel.Children.Add(description)
        Return panel
    End Function

    Private Shared Function DescriptionOf(appearances As JsonElement(), appearanceId As String) As String
        For Each appearance In appearances
            If String.Equals(DesktopRpc.ValueText(appearance, "id"), appearanceId, StringComparison.Ordinal) Then
                Return DesktopRpc.ValueText(appearance, "description")
            End If
        Next
        Return ""
    End Function

    Private Function BuildOptionsPanel(package As JsonElement, id As String) As FrameworkElement
        Dim effective = DesktopRpc.Field(package, "effectiveOptions")
        Dim available = DesktopRpc.Items(package, "availableParameters").
            Select(Function(item) item.ToString()).
            ToHashSet(StringComparer.Ordinal)

        Dim panel As New StackPanel

        For Each group In DesktopRpc.Items(package, "optionGroups")
            Dim groupId = DesktopRpc.ValueText(group, "id")
            If DesktopRpc.ValueText(effective, groupId).Length = 0 Then Continue For
            Dim row = BuildOptionGroupRow(id, group, groupId, DesktopRpc.ValueText(effective, groupId))
            If row IsNot Nothing Then panel.Children.Add(row)
        Next

        Dim parameterRows As New List(Of (Parameter As JsonElement, Slider As MySlider, Pending As UInteger, Refresh As Action))
        For Each parameter In DesktopRpc.Items(package, "parameters")
            Dim parameterId = DesktopRpc.ValueText(parameter, "id")
            If Not available.Contains(parameterId) Then Continue For
            Dim built = BuildParameterRow(package, parameter)
            If built Is Nothing Then Continue For
            panel.Children.Add(built.Value.Element)
            parameterRows.Add((parameter, built.Value.Slider, built.Value.Pending, built.Value.Refresh))
        Next

        If parameterRows.Count > 0 Then
            panel.Children.Add(New TextBlock With {
                .Text = "滑条调整后点击应用。隐藏的滑条会按原形生效，并保留你保存的数值。",
                .TextWrapping = TextWrapping.Wrap,
                .FontSize = 12,
                .Margin = New Thickness(0, 4, 0, 6)
            })
            Dim actions As New StackPanel With {.Orientation = Orientation.Horizontal, .Margin = New Thickness(0, 0, 0, 10)}
            Dim apply As New MyButton With {.Text = "应用滑条", .ColorType = MyButton.ColorState.Highlight,
                                           .Height = 32, .MinWidth = 96, .Padding = New Thickness(12, 0, 12, 0),
                                           .Margin = New Thickness(0, 0, 10, 0)}
            Dim applyParameters As Func(Of Task) = Async Function()
                For Each entry In parameterRows
                    Await Backend.CallAsync("model.setParameter", New With {
                        .id = id,
                        .parameterId = DesktopRpc.ValueText(entry.Parameter, "id"),
                        .value = entry.Pending
                    })
                Next
                Await LoadAsync()
            End Function
            AddHandler apply.Click, Async Sub(sender, e)
                Await Backend.RunAsync(applyParameters, apply)
            End Sub
            actions.Children.Add(apply)

            Dim defaults As New MyButton With {.Text = "恢复作者默认值", .Height = 32, .MinWidth = 120,
                                               .Padding = New Thickness(12, 0, 12, 0)}
            AddHandler defaults.Click, Sub(sender, e)
                For Each entry In parameterRows
                    Dim defaultTick = UInteger.Parse(DesktopRpc.ValueText(entry.Parameter, "default"), CultureInfo.InvariantCulture)
                    Dim minTick = UInteger.Parse(DesktopRpc.ValueText(entry.Parameter, "min"), CultureInfo.InvariantCulture)
                    Dim stepTick = UInteger.Parse(DesktopRpc.ValueText(entry.Parameter, "step"), CultureInfo.InvariantCulture)
                    If stepTick > 0 Then entry.Slider.Value = CInt((defaultTick - minTick) / stepTick)
                Next
            End Sub
            actions.Children.Add(defaults)
            panel.Children.Add(actions)
        End If

        Dim drivers = DesktopRpc.Items(package, "drivers").ToArray()
        If drivers.Length > 0 Then
            panel.Children.Add(New TextBlock With {
                .Text = "桌面快捷键",
                .FontWeight = FontWeights.SemiBold,
                .Margin = New Thickness(0, 4, 0, 4)
            })
            panel.Children.Add(New TextBlock With {
                .Text = "快捷键只做开始／结束切换，不提供暂停；暂停请在游戏内悬浮窗操作。留空即为不绑定。",
                .TextWrapping = TextWrapping.Wrap,
                .FontSize = 12,
                .Margin = New Thickness(0, 0, 0, 6)
            })
            Dim hotkeys = DesktopRpc.Field(package, "driverHotkeys")
            For Each driver In drivers
                Dim driverId = DesktopRpc.ValueText(driver, "id")
                Dim current = DesktopRpc.ValueText(hotkeys, driverId)
                Dim keycap As New BeKeycap(If(current = "NONE", "", current))
                AddHandler keycap.ValueCommitted, Async Sub(shortcut)
                    Await RunPackageAsync("model.setDriverHotkey", New With {
                        .id = id,
                        .driverId = driverId,
                        .hotkey = If(String.IsNullOrEmpty(shortcut), "NONE", shortcut)
                    }, Sub() keycap.Revert(), keycap)
                End Sub
                panel.Children.Add(New BeRow(DesktopRpc.ValueText(driver, "name"), keycap))
            Next
        End If

        If panel.Children.Count = 0 Then Return Nothing
        Return panel
    End Function

    Private Function BuildOptionGroupRow(packageId As String, group As JsonElement, groupId As String, selected As String) As FrameworkElement
        Dim choices = DesktopRpc.Items(group, "choices").ToArray()
        If choices.Length = 0 Then Return Nothing

        Dim combo As New MyComboBox With {.Height = 32, .SelectedValuePath = "Tag"}
        For Each choice In choices
            combo.Items.Add(New MyComboBoxItem With {
                .Content = DesktopRpc.ValueText(choice, "name"),
                .Tag = DesktopRpc.ValueText(choice, "id")
            })
        Next
        combo.SelectedValue = selected

        Dim reverting As Boolean
        AddHandler combo.SelectionChanged, Async Sub(sender, e)
            Dim chosen = TryCast(combo.SelectedValue, String)
            If Loading OrElse reverting OrElse chosen Is Nothing OrElse String.Equals(chosen, selected, StringComparison.Ordinal) Then Return
            reverting = True
            Try
                Await RunPackageAsync("model.setOptions", New With {
                    .id = packageId,
                    .choices = New Dictionary(Of String, String) From {{groupId, chosen}}
                }, Sub() combo.SelectedValue = selected, combo)
            Finally
                reverting = False
            End Try
        End Sub
        Return New BeRow(DesktopRpc.ValueText(group, "name"), combo)
    End Function

    Private Function BuildParameterRow(package As JsonElement, parameter As JsonElement) As (Element As FrameworkElement, Slider As MySlider, Pending As UInteger, Refresh As Action)?
        Dim parameterId = DesktopRpc.ValueText(parameter, "id")
        Dim minTick = UInteger.Parse(DesktopRpc.ValueText(parameter, "min"), CultureInfo.InvariantCulture)
        Dim maxTick = UInteger.Parse(DesktopRpc.ValueText(parameter, "max"), CultureInfo.InvariantCulture)
        Dim stepTick = UInteger.Parse(DesktopRpc.ValueText(parameter, "step"), CultureInfo.InvariantCulture)
        Dim defaultTick = UInteger.Parse(DesktopRpc.ValueText(parameter, "default"), CultureInfo.InvariantCulture)
        Dim neutralTick = UInteger.Parse(DesktopRpc.ValueText(parameter, "neutral"), CultureInfo.InvariantCulture)
        If stepTick = 0 OrElse maxTick <= minTick Then Return Nothing

        Dim selected = DesktopRpc.Field(package, "selectedParameters")
        Dim currentText = DesktopRpc.ValueText(selected, parameterId)
        Dim current = If(currentText.Length > 0, UInteger.Parse(currentText, CultureInfo.InvariantCulture), minTick)

        Dim slider As New MySlider With {
            .MaxValue = Math.Max(1, CInt((maxTick - minTick) / stepTick)),
            .VerticalAlignment = VerticalAlignment.Center
        }
        slider.Value = Math.Clamp(CInt((current - minTick) / stepTick), 0, slider.MaxValue)

        Dim pending As UInteger = current
        Dim label As New TextBlock With {.TextWrapping = TextWrapping.Wrap, .Margin = New Thickness(0, 0, 0, 4)}
        label.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushGray3")
        Dim parameterName = DesktopRpc.ValueText(parameter, "name")
        Dim minText = (minTick / 1000.0).ToString("0.###", CultureInfo.CurrentCulture)
        Dim maxText = (maxTick / 1000.0).ToString("0.###", CultureInfo.CurrentCulture)
        Dim stepText = (stepTick / 1000.0).ToString("0.###", CultureInfo.CurrentCulture)
        Dim defaultText = (defaultTick / 1000.0).ToString("0.###", CultureInfo.CurrentCulture)
        Dim neutralText = (neutralTick / 1000.0).ToString("0.###", CultureInfo.CurrentCulture)
        Dim refresh As Action = Sub()
            Dim valueText = (pending / 1000.0).ToString("0.###", CultureInfo.CurrentCulture)
            label.Text = parameterName & "：" & valueText &
                         "（" & minText & "–" & maxText & "，步长 " & stepText &
                         "，默认 " & defaultText & "，原形 " & neutralText & "）"
        End Sub
        AddHandler slider.Change, Sub(sender, user)
            pending = CUInt(Math.Clamp(minTick + slider.Value * stepTick, minTick, maxTick))
            refresh()
        End Sub
        refresh()

        Dim host As New StackPanel With {.Margin = New Thickness(0, 0, 0, 10)}
        host.Children.Add(label)
        host.Children.Add(slider)
        Return (host, slider, pending, refresh)
    End Function

    ''' <summary>执行包级 RPC；成功后整库重载，因为可用选项与滑条依赖当前选择。</summary>
    Private Async Function RunPackageAsync(method As String, arguments As Object, revert As Action, control As UIElement) As Task
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.CallAsync(method, arguments)
            Catch
                If revert IsNot Nothing Then revert()
                Throw
            End Try
            Await LoadAsync()
        End Function, control)
    End Function

    Private Async Function LoadIconAsync(avatar As Image, id As String) As Task
        Try
            Dim data = Await Backend.CallAsync("assets.getIcon", New With {.id = id})
            Dim encoded = DesktopRpc.ValueText(data, "pngBase64")
            If String.IsNullOrWhiteSpace(encoded) Then Return
            Using imageStream As New MemoryStream(Convert.FromBase64String(encoded))
                Dim image As New BitmapImage()
                image.BeginInit()
                image.CacheOption = BitmapCacheOption.OnLoad
                image.StreamSource = imageStream
                image.DecodePixelWidth = 48
                image.EndInit()
                avatar.Source = image
            End Using
        Catch ex As OperationCanceledException When Backend.Closing
        Catch ex As Exception
            Logger.Error(ex, "加载角色图标失败")
        End Try
    End Function

#End Region

#Region "工具栏"

    Private Async Sub SelectFiles(sender As Object, e As EventArgs) Handles ImportButton.Click
        If Not Backend.Connected Then Return
        Dim picker As New OpenFileDialog With {.Multiselect = True, .Filter = "外观包 (*.bem;*.zip)|*.bem;*.zip"}
        If picker.ShowDialog(Window.GetWindow(Me)).GetValueOrDefault() Then Await ImportAsync(picker.FileNames)
    End Sub

    Friend Async Function ImportAsync(files As IEnumerable(Of String)) As Task
        If Importing Then Return
        Importing = True
        ImportStatus.Visibility = Visibility.Visible
        ImportStatus.Theme = MyHint.Themes.Blue
        ImportStatus.Text = "正在导入…"
        Await Backend.RunAsync(Async Function()
            Try
                Dim total = 0
                Dim issues As New List(Of String)
                For Each file In files.Distinct(StringComparer.OrdinalIgnoreCase)
                    Dim extension = Path.GetExtension(file)
                    If Directory.Exists(file) OrElse
                       Not (extension.Equals(".bem", StringComparison.OrdinalIgnoreCase) OrElse
                            extension.Equals(".zip", StringComparison.OrdinalIgnoreCase)) Then
                        issues.Add($"{Path.GetFileName(file)}：不是 .bem 或 .zip 文件")
                        Continue For
                    End If
                    Try
                        Dim result = Await Backend.CallAsync("model.importPackage", New With {.path = file})
                        Dim count = DesktopRpc.Field(result, "count")
                        If count.ValueKind = JsonValueKind.Number Then total += count.GetInt32()
                        issues.AddRange(DesktopRpc.Items(result, "issues").Select(Function(issue) issue.ToString()))
                    Catch ex As OperationCanceledException When Backend.Closing
                        Exit For
                    Catch ex As Exception
                        issues.Add($"{Path.GetFileName(file)}：{ex.Message}")
                    End Try
                Next
                Dim lines = {If(total > 0, $"已导入 {total} 个外观包", "没有导入任何外观包")}.Concat(issues)
                ImportStatus.Text = String.Join(Environment.NewLine, lines)
                ImportStatus.Theme = If(issues.Count = 0, MyHint.Themes.Blue, MyHint.Themes.Yellow)
                Await LoadAsync()
            Finally
                Importing = False
            End Try
        End Function, ImportButton)
    End Function

    Private Async Sub RefreshPackages(sender As Object, e As EventArgs) Handles RefreshButton.Click
        If Not Backend.Connected Then Return
        Await Backend.RunAsync(AddressOf LoadAsync, RefreshButton)
    End Sub

    Private Async Sub OpenPackageFolder(sender As Object, e As EventArgs) Handles FolderButton.Click
        Await Backend.RunAsync(Function() Backend.CallAsync("action.run", New With {.actionId = "mods.openFolder"}), FolderButton)
    End Sub

    Private Async Sub DisableAllPackages(sender As Object, e As EventArgs) Handles DisableAllButton.Click
        Await Backend.RunAsync(Async Function()
            Await Backend.CallAsync("model.disableAll")
            Hint("已关闭全部模型", HintType.Green)
            Await LoadAsync()
        End Function, DisableAllButton)
    End Sub

    Private Async Sub BackfillBaselines(sender As Object, e As EventArgs) Handles BackfillButton.Click
        Await Backend.RunAsync(Async Function()
            Dim result = Await Backend.CallAsync("model.backfillBaselines")
            Dim message = DesktopRpc.ValueText(result, "message")
            Hint(If(String.IsNullOrWhiteSpace(message), "版本信息已补全", message), HintType.Green)
            Await LoadAsync()
        End Function, BackfillButton)
    End Sub

    Private Sub OpenComposer(sender As Object, e As EventArgs) Handles ComposeButton.Click
        If Not Backend.Connected Then Return
        '组合窗口自己走后端 RPC；这里只把刷新回调交给它（LoadAsync 是 Task，包成 Async Sub）。
        Dim refresh As Action = Async Sub()
                                   Try
                                       Await LoadAsync()
                                   Catch ex As Exception
                                       Logger.Warn(ex, "组合后刷新外观页失败")
                                   End Try
                               End Sub
        '局部变量不能叫 window：VB 大小写不敏感会遮蔽 Window 类型，导致 Window.GetWindow 报 BC42025。
        Dim composer As New BemComposeWindow(Backend, Library, refresh, Window.GetWindow(Me))
        composer.Show()
    End Sub

    Private Async Sub OpenCreatorTerminal(sender As Object, e As EventArgs) Handles CreatorButton.Click
        Await Backend.RunAsync(Async Function()
            Await Backend.CallAsync("action.run", New With {.actionId = "creator.openTerminal"})
            Hint("已在 BEM 工具目录打开终端。常用：BetterEndfieldNext.BemConverter.exe --help", HintType.Green)
        End Function, CreatorButton)
    End Sub

    Private Sub OpenSource(sender As Object, e As EventArgs) Handles _
        SourceQuark.Click, SourceBaidu.Click, SourceKatfile.Click, SourceDiscord.Click
        Dim target = TryCast(DirectCast(sender, MyButton).Tag, String)
        If String.IsNullOrWhiteSpace(target) Then Return
        Try
            Using launched = Process.Start(New ProcessStartInfo(target) With {.UseShellExecute = True})
            End Using
        Catch ex As Exception
            Hint($"无法打开链接：{ex.Message}", HintType.Red)
        End Try
    End Sub

    ''' <summary>创意工坊入口：跳到「增强功能 → 创意工坊」页，不开外链。</summary>
    Private Async Sub OpenWorkshop(sender As Object, e As EventArgs) Handles SourceWorkshop.Click
        If NavigateTo Is Nothing Then Return
        Await NavigateTo("workshop")
    End Sub

#End Region

End Class
