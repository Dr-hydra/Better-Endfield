Imports System.Globalization
Imports System.Text.Json

Partial Public Class AppearancePage
    Inherits MyPageRight

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly NavigateTo As Func(Of String, Task)
    Private ReadOnly Cards As New List(Of BemModelCard)
    Private ReadOnly Icons As New Dictionary(Of String, Task(Of ImageSource))
    Private ReadOnly CoverReaders As New SemaphoreSlim(3)
    Private Library As JsonElement
    Private Importing As Boolean
    Private Loading As Boolean
    Private LoadVersion As Integer
    Private SelectedCard As BemModelCard
    Private SavedOffset As Double
    Private PendingGroup As String

    Friend Sub New(backend As DesktopRpc, Optional navigateTo As Func(Of String, Task) = Nothing)
        Me.Backend = backend
        Me.NavigateTo = navigateTo
        InitializeComponent()
        AddHandler CharacterFilter.SelectionChanged, Sub() ApplyFilter()
        AddHandler GroupFilter.SelectionChanged, Sub() ApplyFilter()
        AddHandler SearchBox.TextChanged, Sub() ApplyFilter()
        AddHandler Packages.SizeChanged, Sub()
            Dim width = Packages.ActualWidth
            If width > 0 Then Packages.ItemWidth = Math.Floor(width / Math.Max(1, Math.Floor(width / 180)))
        End Sub
    End Sub

    Friend Function LoadAsync() As Task
        Return LoadLibraryAsync(False)
    End Function

    Private Async Function LoadLibraryAsync(refresh As Boolean) As Task
        LoadVersion += 1
        Dim version = LoadVersion
        Dim result = Await Backend.CallAsync("model.listPackages", New With {.refresh = refresh})
        If version <> LoadVersion Then Return
        Loading = True
        Try
            Library = result
            BuildSettings()
            BuildPackages()
            BuildFilter()
            ShowDetail(Cards.FirstOrDefault(Function(c) c.Id = SelectedCard?.Id))
        Finally
            Loading = False
        End Try
        ApplyFilter()
    End Function

    Friend Sub ShowSection(section As String)
        ShowDetail(Nothing)
        SectionPackages.Visibility = If(section = "packages", Visibility.Visible, Visibility.Collapsed)
        SectionSettings.Visibility = If(section = "model-settings", Visibility.Visible, Visibility.Collapsed)
        SectionSources.Visibility = If(section = "sources", Visibility.Visible, Visibility.Collapsed)
        PanBack.ScrollToTop()
    End Sub

#Region "外观设置"

    Private Sub BuildSettings()
        Dim preferences = DesktopRpc.Field(Library, "settings")
        SettingsPanel.Children.Clear()
        ExperimentalPanel.Children.Clear()
        OverlayPanel.Children.Clear()

        Dim forcedLod = DesktopRpc.Items(Library, "packages").Any(Function(item) item.GetProperty("enabled").GetBoolean())
        SettingsPanel.Children.Add(ToggleSetting(preferences, "standaloneLod", "锁定高精度 LOD",
            "启用过模型后，高精度 LOD 会保持到游戏退出。下次启动若未启用模型，则使用此开关。", forcedOn:=forcedLod))
        ExperimentalPanel.Children.Add(ToggleSetting(preferences, "hotSwitch", "模型热切换",
            "更改后需重启游戏。开启后可实时新增、更新、移除和切换模型。新包需手动启用。"))
        ExperimentalPanel.Children.Add(ToggleSetting(preferences, "releaseRetiredResources", "释放旧模型资源",
            "更改后需重启游戏。模型切换后，Unity 会在空闲时异步回收未使用的资源。"))
        SettingsPanel.Children.Add(ToggleSetting(preferences, "splitUpload", "分片上传",
            "分批上传贴图，降低内存和显存峰值。画质不变，加载可能稍慢。重启游戏后生效。"))
        SettingsPanel.Children.Add(ToggleSetting(preferences, "compatibilityMode", "旧包兼容模式（BEM 1.x）",
            "BEM 1.0–1.6 默认优先使用 2.0 运行时。旧包显示异常时可开启此项，改用旧运行时。BEM 2.0 包不受影响。"))
        ExperimentalPanel.Children.Add(ToggleSetting(preferences, "skipValidation", "关闭模型校验",
            "跳过兼容性和容量校验可能导致崩溃或模型错乱。已开启热切换的游戏会实时更新。"))
        ExperimentalPanel.Children.Add(ToggleSetting(preferences, "forceApply", "强制应用模型修改",
            "忽略运行时校验且失败不回滚，可能导致游戏崩溃。已开启热切换的游戏会实时更新。"))
        OverlayPanel.Children.Add(ToggleSetting(preferences, "modelOverlayEnabled", "模型悬浮窗", Nothing))
        OverlayPanel.Children.Add(ToggleSetting(preferences, "modelOverlayVisible", "进入游戏时显示", Nothing))

        OverlayPanel.Children.Add(HotkeySetting(preferences, "modelOverlayHotkey", "显示／隐藏快捷键"))
        BuildProbeSettings(preferences)
    End Sub

    Private Function HotkeySetting(preferences As JsonElement, key As String, label As String) As BeRow
        Dim keycap As New MyHotkeyBox With {.Hotkey = DesktopRpc.ValueText(preferences, key)}
        AddHandler keycap.HotkeyCaptured, Async Sub(shortcut)
            Await Backend.RunAsync(Async Function()
                Await Backend.CallAsync("model.setSetting", New With {.key = key, .value = shortcut})
                keycap.Hotkey = shortcut
            End Function, keycap)
        End Sub
        Return New BeRow(TrSource(label), keycap)
    End Function

    Private Sub BuildProbeSettings(preferences As JsonElement)
        ProbePanel.Children.Clear()
        Dim levels As New MyComboBox With {.Height = 32}
        For Each label In {"关闭", "基础信息", "渲染详情", "完整诊断"}
            levels.Items.Add(New MyComboBoxItem With {.Content = TrSource(label)})
        Next
        Dim previous = DesktopRpc.Field(preferences, "probeLevel").GetInt32()
        levels.SelectedIndex = previous
        AddHandler levels.SelectionChanged, Async Sub()
            If Loading OrElse levels.SelectedIndex < 0 OrElse previous = levels.SelectedIndex OrElse Not levels.IsEnabled Then Return
            Await CommitSettingAsync("probeLevel", levels.SelectedIndex, Sub() levels.SelectedIndex = previous, levels)
            previous = levels.SelectedIndex
        End Sub
        ProbePanel.Children.Add(New BeRow(TrSource("采集级别（重启游戏后生效）"), levels))
        ProbePanel.Children.Add(HotkeySetting(preferences, "probeHotkey", "导出在场角色信息"))
        Dim browse As New Button With {.Content = TrSource("打开探针目录"), .Height = 32}
        browse.SetResourceReference(StyleProperty, "UiActionButton")
        AddHandler browse.Click, Sub()
            Try
                Dim folder = Directory.CreateDirectory(DesktopRpc.ValueText(Library, "probeDirectory"))
                Process.Start(New ProcessStartInfo(folder.FullName) With {.UseShellExecute = True})
            Catch ex As Exception
                Hint(ex.Message, HintType.Red)
            End Try
        End Sub
        ProbePanel.Children.Add(New BeRow(TrSource("采集文件"), browse))
    End Sub

    Private Function ToggleSetting(preferences As JsonElement, key As String, title As String, hint As String,
                                   Optional forcedOn As Boolean = False) As FrameworkElement
        Dim value = DesktopRpc.Field(preferences, key)
        Dim box As New MyCheckBox With {.Text = TrSource(title), .IsEnabled = Not forcedOn}
        box.SetChecked(forcedOn OrElse value.ValueKind = JsonValueKind.True, False)
        AddHandler box.Change, Async Sub(sender, user)
            If Not user OrElse Loading OrElse forcedOn Then Return
            Dim desired = box.Checked
            Await CommitSettingAsync(key, desired, Sub() box.SetChecked(Not desired, False), box)
        End Sub
        Dim row As New BeRow("", box)
        If String.IsNullOrEmpty(hint) Then Return row
        Dim panel As New StackPanel()
        panel.Children.Add(row)
        panel.Children.Add(New TextBlock With {
            .Text = TrSource(hint), .Foreground = CType(FindResource("UiSecondaryForeground"), Brush),
            .TextWrapping = TextWrapping.Wrap, .FontSize = 12, .Margin = New Thickness(12, -4, 0, 12)
        })
        Return panel
    End Function

    Private Async Function CommitSettingAsync(key As String, value As Object, revert As Action, control As UIElement) As Task
        Await Backend.RunAsync(Async Function()
            Try
                Await Backend.CallAsync("model.setSetting", New With {.key = key, .value = value})
                If key = "compatibilityMode" Then Await LoadAsync()
            Catch
                revert()
                Throw
            End Try
        End Function, control)
    End Function

#End Region

#Region "模型包"

    Private Shared Function MetaSummary(package As JsonElement) As String
        Dim baseline = DesktopRpc.Field(package, "gameBaseline")
        Dim baselineText = If(baseline.ValueKind = JsonValueKind.Object,
                              TrSource("基线") & $" {DesktopRpc.ValueText(baseline, "windows")} · hf{DesktopRpc.ValueText(baseline, "hotfix")}",
                              "")
        Dim size = DesktopRpc.Field(package, "size")
        Dim sizeText = If(size.ValueKind = JsonValueKind.Number, $"{size.GetInt64() / 1000000.0:0.0} MB", "")
        Dim parts = {DesktopRpc.ValueText(package, "author"), DesktopRpc.ValueText(package, "version"), sizeText, baselineText}.
            Where(Function(item) Not String.IsNullOrWhiteSpace(item))
        Return If(parts.Any(), String.Join("  ·  ", parts), TrSource("未记录元信息"))
    End Function

    Private Function BuildAppearancePanel(package As JsonElement, id As String) As FrameworkElement
        Dim appearances = DesktopRpc.Items(package, "appearances").ToArray()
        If appearances.Length = 0 Then Return Nothing
        Dim selected = DesktopRpc.ValueText(package, "selectedAppearance")

        Dim combo As New MyComboBox With {.Height = 32, .SelectedValuePath = "Tag"}
        For Each appearance In appearances
            AddChoice(combo, DesktopRpc.ValueText(appearance, "name"), DesktopRpc.ValueText(appearance, "id"))
        Next
        combo.SelectedValue = selected

        Dim description As New TextBlock With {
            .Text = DescriptionOf(appearances, selected),
            .TextWrapping = TextWrapping.Wrap,
            .FontSize = 12,
            .Margin = New Thickness(0, 2, 0, 0)
        }
        description.SetResourceReference(TextBlock.ForegroundProperty, "UiSecondaryForeground")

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
        panel.Children.Add(New BeRow(TrSource("外观"), combo))
        If description.Text.Length > 0 Then panel.Children.Add(description)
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

        Dim hasSliders = False
        For Each parameter In DesktopRpc.Items(package, "parameters")
            Dim parameterId = DesktopRpc.ValueText(parameter, "id")
            If Not available.Contains(parameterId) Then Continue For
            Dim minimum = parameter.GetProperty("min").GetUInt32() / 1000.0
            Dim maximum = parameter.GetProperty("max").GetUInt32() / 1000.0
            Dim stepSize = parameter.GetProperty("step").GetUInt32() / 1000.0
            If maximum <= minimum OrElse stepSize <= 0 Then Continue For
            Dim current = package.GetProperty("selectedParameters").GetProperty(parameterId).GetUInt32() / 1000.0
            Dim slider As New BeSlider(minimum, maximum, stepSize, current, "")
            hasSliders = True
            AddHandler slider.ValueCommitted, Async Sub(value)
                Await Backend.RunAsync(Async Function()
                    Try
                        Await Backend.CallAsync("model.setParameter", New With {
                            .id = id, .parameterId = parameterId, .value = CUInt(Math.Round(value * 1000))})
                        slider.Accept()
                    Catch
                        slider.Revert()
                        Throw
                    End Try
                End Function, slider)
            End Sub
            panel.Children.Add(New BeRow(DesktopRpc.ValueText(parameter, "name"), slider))
        Next
        If hasSliders Then
            Dim defaults = ActionButton("恢复作者默认值")
            AddHandler defaults.Click, Async Sub()
                Await RunPackageAsync("model.resetParameters", New With {.id = id}, Nothing, defaults)
            End Sub
            panel.Children.Add(defaults)
        End If

        Dim drivers = DesktopRpc.Items(package, "drivers").ToArray()
        If drivers.Length > 0 Then
            panel.Children.Add(New TextBlock With {
                .Text = TrSource("桌面快捷键"),
                .FontWeight = FontWeights.SemiBold,
                .Margin = New Thickness(0, 4, 0, 4)
            })
            panel.Children.Add(New TextBlock With {
                .Text = TrSource("快捷键用于开始或结束动效，暂停请使用游戏内悬浮窗。"),
                .TextWrapping = TextWrapping.Wrap,
                .FontSize = 12,
                .Margin = New Thickness(0, 0, 0, 6)
            })
            Dim hotkeys = DesktopRpc.Field(package, "driverHotkeys")
            For Each driver In drivers
                Dim driverId = DesktopRpc.ValueText(driver, "id")
                Dim current = DesktopRpc.ValueText(hotkeys, driverId)
                Dim keycap As New MyHotkeyBox With {.Hotkey = current}
                AddHandler keycap.HotkeyCaptured, Async Sub(shortcut)
                    Await RunPackageAsync("model.setDriverHotkey", New With {
                        .id = id,
                        .driverId = driverId,
                        .hotkey = If(String.IsNullOrEmpty(shortcut), "NONE", shortcut)
                    }, Nothing, keycap)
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
            AddChoice(combo, DesktopRpc.ValueText(choice, "name"), DesktopRpc.ValueText(choice, "id"))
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

#End Region

#Region "工具栏"

    Private Async Sub SelectFiles(sender As Object, e As EventArgs) Handles ImportButton.Click
        If Not Backend.Connected Then Return
        Dim picker As New OpenFileDialog With {.Multiselect = True, .Filter = TrSource("外观包 (*.bem;*.zip)|*.bem;*.zip")}
        If picker.ShowDialog(Window.GetWindow(Me)).GetValueOrDefault() Then Await ImportAsync(picker.FileNames)
    End Sub

    Friend Async Function ImportAsync(files As IEnumerable(Of String)) As Task
        If Importing Then Return
        ShowDetail(Nothing)
        Importing = True
        ImportStatus.Visibility = Visibility.Visible
        ImportStatus.Theme = MyHint.Themes.Blue
        ImportStatus.Text = TrSource("正在导入…")
        Await Backend.RunAsync(Async Function()
            Try
                Dim total = 0
                Dim issues As New List(Of String)
                For Each file In files.Distinct(StringComparer.OrdinalIgnoreCase)
                    Dim extension = Path.GetExtension(file)
                    If Directory.Exists(file) OrElse
                       Not (extension.Equals(".bem", StringComparison.OrdinalIgnoreCase) OrElse
                            extension.Equals(".zip", StringComparison.OrdinalIgnoreCase)) Then
                        issues.Add(Path.GetFileName(file) & " · " & TrSource("仅支持 BEM 或 ZIP 文件"))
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
                Dim lines = {If(total > 0, TrFormat("Models.Imported", total), TrSource("没有导入任何外观包"))}.Concat(issues)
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
        Icons.Clear()
        Await Backend.RunAsync(Function() LoadLibraryAsync(True), RefreshButton)
    End Sub

    Private Async Sub OpenPackageFolder(sender As Object, e As EventArgs) Handles FolderButton.Click
        Await Backend.RunAsync(Function() Backend.CallAsync("action.run", New With {.actionId = "mods.openFolder"}), FolderButton)
    End Sub

    Private Async Sub DisableAllPackages(sender As Object, e As EventArgs) Handles DisableAllButton.Click
        Await Backend.RunAsync(Async Function()
            Await Backend.CallAsync("model.disableAll")
            Hint(TrSource("已关闭全部模型"), HintType.Green)
            Await LoadAsync()
        End Function, DisableAllButton)
    End Sub

    Private Async Sub BackfillBaselines(sender As Object, e As EventArgs) Handles BackfillButton.Click
        Await Backend.RunAsync(Async Function()
            Dim result = Await Backend.CallAsync("model.backfillBaselines")
            Dim failed = result.GetProperty("failed").GetInt32()
            Hint(TrFormat("Models.Baselines", result.GetProperty("written"), result.GetProperty("skipped"),
                          result.GetProperty("unmatched"), failed), If(failed = 0, HintType.Green, HintType.Red))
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
            Hint(TrSource("已在 BEM 工具目录打开终端。常用：BetterEndfieldNext.BemConverter.exe --help"), HintType.Green)
        End Function, CreatorButton)
    End Sub

    Private Sub OpenSource(sender As Object, e As EventArgs) Handles SourceDiscord.Click, SourceQuark.Click, SourceBaidu.Click
        If sender Is SourceQuark Then
            BeActions.OpenExternal("https://pan.quark.cn/s/d82e4708775b")
        ElseIf sender Is SourceBaidu Then
            BeActions.OpenExternal("https://pan.baidu.com/s/5BIgtMD1TUbSR9WyOBckhww")
        Else
            BeActions.OpenExternal("https://discord.gg/F49akXaxy8")
        End If
    End Sub

    ''' <summary>创意工坊入口：跳到「增强功能 → 创意工坊」页，不开外链。</summary>
    Private Async Sub OpenWorkshop(sender As Object, e As EventArgs) Handles SourceWorkshop.Click
        If NavigateTo Is Nothing Then Return
        Await NavigateTo("workshop")
    End Sub

#End Region

End Class
