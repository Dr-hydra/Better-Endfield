Imports System.Text.Json
Imports System.Text.Json.Nodes

''' <summary>
''' 组合已安装包：分析来源 → 选默认部件来源（含按源包选项细分、身体区域来源与点面修正）→ 预览 → 生成。
''' <para>
''' 移植自 WinUI3 <c>Views/BemComposeWindow.cs</c>。差别只在数据通路：WinUI3 直接调
''' <c>BemComposeService</c>，这里走 <c>model.planCompositionFromPackages</c> /
''' <c>model.previewComposition</c> / <c>model.buildComposition</c>，源包选项编码与包文件路径由服务端拼。
''' 预览内嵌移植后的 <see cref="BemPreviewView"/>（草稿模式）。
''' </para>
''' </summary>
Friend Class BemComposeWindow
    Inherits Window

    Private Shared ReadOnly BodyRegions As String() = {
        "neck", "head", "torso", "pelvis", "left_arm", "right_arm", "left_leg", "right_leg", "unclassified"
    }

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly Refresh As Action
    Private ReadOnly Library As JsonElement

    Private ReadOnly SettingsPanel As New StackPanel
    Private ReadOnly SourcesPanel As New StackPanel
    Private ReadOnly SlotsPanel As New StackPanel
    Private ReadOnly ResultsPanel As New StackPanel
    Private ReadOnly TargetBox As New MyComboBox With {.Height = 32, .HorizontalAlignment = HorizontalAlignment.Stretch}
    Private ReadOnly NameBox As New MyTextBox With {.Height = 32}
    Private ReadOnly AuthorBox As New MyTextBox With {.Height = 32}
    Private ReadOnly OutputBox As New MyTextBox With {.Height = 32}
    Private ReadOnly ActionBox As New MyComboBox With {.Height = 32, .HorizontalAlignment = HorizontalAlignment.Stretch}
    Private ReadOnly VersionText As New TextBlock With {.TextWrapping = TextWrapping.Wrap}
    Private ReadOnly BudgetText As New TextBlock With {.TextWrapping = TextWrapping.Wrap}
    Private ReadOnly PlanButton As New Button With {.Content = TrSource("分析来源"), .Height = 34, .MinWidth = 96}
    Private ReadOnly PreviewButton As New Button With {.Content = TrSource("刷新预览"), .Height = 34, .MinWidth = 96}
    Private ReadOnly BuildButton As New Button With {.Content = TrSource("生成组合包"), .Height = 34, .MinWidth = 110}
    Private ReadOnly CancelButton As New Button With {.Content = TrSource("取消处理"), .Height = 34, .MinWidth = 96}
    Private ReadOnly ProgressText As New TextBlock With {.VerticalAlignment = VerticalAlignment.Center, .Margin = New Thickness(10, 0, 0, 0)}
    Private ReadOnly StatusHint As New MyHint With {.HasBorder = True, .Theme = MyHint.Themes.Blue, .Visibility = Visibility.Collapsed}
    Private ReadOnly PreviewHost As New ContentControl With {
        .HorizontalContentAlignment = HorizontalAlignment.Stretch,
        .VerticalContentAlignment = VerticalAlignment.Stretch
    }
    Private ReadOnly PreviewOutputBox As New MyComboBox With {
        .Height = 32,
        .HorizontalAlignment = HorizontalAlignment.Stretch,
        .Visibility = Visibility.Collapsed
    }
    Private ReadOnly PreviewTimer As New System.Windows.Threading.DispatcherTimer With {
        .Interval = TimeSpan.FromMilliseconds(400)
    }

    Private ReadOnly PreviewDefaults As New JsonObject()
    Private ReadOnly SourceChecks As New List(Of (Id As String, Box As MyCheckBox))
    Private ReadOnly Choices As New Dictionary(Of String, MyComboBox)(StringComparer.Ordinal)
    Private ReadOnly SegmentSummaries As New List(Of Action)
    Private ReadOnly HighlightSegments As New HashSet(Of String)(StringComparer.Ordinal)
    Private ReadOnly SegmentExpanders As New Dictionary(Of String, Expander)(StringComparer.Ordinal)
    Private ReadOnly BodyTriangleRegions As New Dictionary(Of String, Dictionary(Of Integer, String))(StringComparer.Ordinal)
    Private ReadOnly BodyUndo As New Stack(Of JsonObject)
    Private ReadOnly PreviewFiles As New List(Of (File As String, Prefix As String))

    Private ReadOnly DraftRoot As String = Path.Combine(Path.GetTempPath(), "BetterEndfieldNext",
                                                        "compose-preview-" & Guid.NewGuid().ToString("N"))
    Private PreviewSession As Integer
    Private ApplyingPreview As Boolean
    Private PreviewDirty As Boolean
    Private SettingOutputs As Boolean
    Private PreparingPreview As Boolean
    Private IsClosed As Boolean
    Private Plan As JsonObject
    Private PreviewReport As JsonObject
    Private PreviewAtomicSignature As String
    Private HighlightParent As String
    Private BodyEditParent As String
    Private BodyEditRegion As String = "torso"
    Private CompositionPreview As BemPreviewView
    Private Operation As CancellationTokenSource
    Private OperationFinished As TaskCompletionSource

    Public Sub New(backend As DesktopRpc, library As JsonElement, refresh As Action, owner As Window)
        Me.Backend = backend
        Me.Library = library
        Me.Refresh = refresh

        PageTheme.Apply(Me)
        Dim buttons As New Style(GetType(Button)) With {.BasedOn = DirectCast(FindResource("UiActionButton"), Style)}
        buttons.Setters.Add(New Setter(Control.PaddingProperty, New Thickness(12, 0, 12, 0)))
        Resources.Add(GetType(Button), buttons)
        BuildButton.SetResourceReference(StyleProperty, "UiPrimaryButton")
        Title = TrSource("组合已安装包")
        Width = Math.Min(1540, SystemParameters.WorkArea.Width * 0.96)
        Height = Math.Min(900, SystemParameters.WorkArea.Height * 0.94)
        SetResourceReference(BackgroundProperty, "UiHistorySurface")
        MinWidth = 900
        MinHeight = 560
        WindowStartupLocation = WindowStartupLocation.CenterOwner
        If owner IsNot Nothing Then Owner = owner

        PreviewTimer.IsEnabled = False
        AddHandler PreviewTimer.Tick, Async Sub(sender, e)
            If Operation Is Nothing AndAlso Plan IsNot Nothing AndAlso PreviewDirty Then Await PreviewAsync()
        End Sub

        Dim body As New StackPanel With {.Margin = New Thickness(28)}
        body.Children.Add(New TextBlock With {.Text = Title, .FontSize = 28})
        body.Children.Add(New TextBlock With {
            .Text = TrSource("普通模型按部件组合，world/UI 保持共用；大招和武器整体可选，默认不加入。"),
            .TextWrapping = TextWrapping.Wrap,
            .Margin = New Thickness(0, 6, 0, 0)
        })
        body.Children.Add(SettingsPanel)
        SettingsPanel.Children.Add(Labeled(TrSource("角色或武器"), TargetBox))
        SettingsPanel.Children.Add(SourcesPanel)
        NameBox.Text = TrSource("组合外观")
        AuthorBox.Text = "BEM Composer"
        OutputBox.Text = Path.Combine(DesktopRpc.ValueText(library, "directory"), "Compositions")
        VersionText.Text = TrSource("输出版本由来源和所需功能自动确定。")
        SettingsPanel.Children.Add(Labeled(TrSource("组合包名称"), NameBox))
        SettingsPanel.Children.Add(Labeled(TrSource("作者"), AuthorBox))
        SettingsPanel.Children.Add(Labeled(TrSource("输出目录"), OutputBox))
        SettingsPanel.Children.Add(VersionText)
        For Each label In {TrSource("仅生成"), TrSource("生成并导入"), TrSource("生成并启用")}
            ActionBox.Items.Add(Item(label, label))
        Next
        ActionBox.SelectedIndex = 0
        SettingsPanel.Children.Add(Labeled(TrSource("生成后操作"), ActionBox))
        SettingsPanel.Children.Add(BudgetText)
        body.Children.Add(SlotsPanel)

        Dim actions As New WrapPanel With {
            .Orientation = Orientation.Horizontal,
            .Margin = New Thickness(0, 14, 0, 0)
        }
        For Each button In {PlanButton, PreviewButton, BuildButton, CancelButton}
            button.Margin = New Thickness(0, 0, 8, 6)
            actions.Children.Add(button)
        Next
        actions.Children.Add(ProgressText)
        body.Children.Add(actions)
        body.Children.Add(StatusHint)
        body.Children.Add(ResultsPanel)

        For Each box In {NameBox, AuthorBox, OutputBox}
            AddHandler box.TextChanged, Sub(sender, e) Invalidate()
        Next

        AddHandler PlanButton.Click, Async Sub(sender, e) Await PlanAsync()
        AddHandler PreviewButton.Click, Async Sub(sender, e) Await PreviewAsync()
        AddHandler BuildButton.Click, Async Sub(sender, e) Await BuildAsync()
        AddHandler CancelButton.Click, Sub(sender, e)
            If Operation IsNot Nothing Then Operation.Cancel()
        End Sub
        AddHandler TargetBox.SelectionChanged, Sub(sender, e) RenderSources()
        AddHandler PreviewOutputBox.SelectionChanged, Async Sub(sender, e)
            If SettingOutputs OrElse PreviewOutputBox.SelectedIndex < 0 OrElse IsClosed Then Return
            PreviewOutputBox.IsEnabled = False
            PreviewHost.IsEnabled = False
            Try
                Await ShowPreviewOutputAsync(PreviewSession, Plan)
            Catch ex As Exception
                Status(ex.Message, MyHint.Themes.Red)
            Finally
                If Not IsClosed Then
                    PreviewOutputBox.IsEnabled = True
                    PreviewHost.IsEnabled = True
                End If
            End Try
        End Sub

        Dim layout As New Grid
        layout.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star), .MinWidth = 380, .MaxWidth = 540})
        layout.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1.4, GridUnitType.Star), .MinWidth = 420})
        Dim editor As New ScrollViewer With {
            .Content = body,
            .VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            .HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled
        }
        layout.Children.Add(editor)

        Dim preview As New Grid With {.Margin = New Thickness(0, 20, 20, 20)}
        preview.RowDefinitions.Add(New RowDefinition With {.Height = GridLength.Auto})
        preview.RowDefinitions.Add(New RowDefinition With {.Height = New GridLength(1, GridUnitType.Star)})
        preview.Children.Add(PreviewOutputBox)
        Grid.SetRow(PreviewHost, 1)
        preview.Children.Add(PreviewHost)
        Grid.SetColumn(preview, 1)
        layout.Children.Add(preview)
        Content = layout

        ShowPreviewPlaceholder()
        AddHandler Me.Closed, Async Sub(sender, e)
            IsClosed = True
            PreviewTimer.Stop()
            If CompositionPreview IsNot Nothing Then CompositionPreview.Dispose()
            If Operation IsNot Nothing Then Operation.Cancel()
            If OperationFinished IsNot Nothing Then Await OperationFinished.Task
            Try
                If Directory.Exists(DraftRoot) Then Await Task.Run(Sub() Directory.Delete(DraftRoot, True))
            Catch ex As Exception
                Logger.Warn(ex, "BEM draft cleanup")
            End Try
        End Sub

        For Each target In SupportedPackages().
            Select(Function(item) DesktopRpc.ValueText(item, "targetKey")).
            Distinct(StringComparer.Ordinal).
            OrderBy(Function(key) key, StringComparer.Ordinal)
            Dim entry = SupportedPackages().First(Function(p) DesktopRpc.ValueText(p, "targetKey") = target)
            TargetBox.Items.Add(Item(target, AppearancePage.TargetLabel(entry)))
        Next
        If TargetBox.Items.Count > 0 Then TargetBox.SelectedIndex = 0
    End Sub

#Region "JSON 小工具"

    Private Shared Function Str(node As JsonNode, key As String) As String
        Dim value = node(key)
        If value Is Nothing Then Return ""
        Try
            Return value.GetValue(Of String)()
        Catch ex As Exception
            Return value.ToJsonString().Trim(""""c)
        End Try
    End Function

    Private Shared Function Num(node As JsonNode, key As String) As Integer
        Dim value = node(key)
        If value Is Nothing Then Return 0
        Try
            Return value.GetValue(Of Integer)()
        Catch ex As Exception
            Return 0
        End Try
    End Function

    Private Shared Function Flag(node As JsonNode, key As String) As Boolean
        Dim value = node(key)
        If value Is Nothing Then Return False
        Try
            Return value.GetValue(Of Boolean)()
        Catch ex As Exception
            Return False
        End Try
    End Function

    Private Shared Function Arr(node As JsonNode, key As String) As JsonArray
        Return If(TryCast(node(key), JsonArray), New JsonArray())
    End Function

    Private Shared Function SelectedChoice(combo As MyComboBox) As String
        Dim item = TryCast(combo.SelectedItem, MyComboBoxItem)
        If item Is Nothing Then Return ""
        Return If(item.Tag Is Nothing, "", CStr(item.Tag))
    End Function

    Private Shared Function Item(tag As String, content As String) As MyComboBoxItem
        Dim choice As New MyComboBoxItem With {.Content = content, .Tag = tag}
        choice.SetResourceReference(StyleProperty, "MyComboBoxItem")
        Return choice
    End Function

    Private Shared Function Labeled(title As String, editor As FrameworkElement) As FrameworkElement
        Dim grid As New Grid With {.Margin = New Thickness(0, 8, 0, 0)}
        grid.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
        grid.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
        Dim label As New TextBlock With {
            .Text = title,
            .VerticalAlignment = VerticalAlignment.Center,
            .Margin = New Thickness(0, 0, 12, 0)
        }
        grid.Children.Add(label)
        Grid.SetColumn(editor, 1)
        grid.Children.Add(editor)
        Return grid
    End Function

    Private Shared Function BodyRegionName(region As String) As String
        Select Case region
            Case "neck" : Return TrSource("颈部")
            Case "head" : Return TrSource("头部")
            Case "torso" : Return TrSource("躯干")
            Case "pelvis" : Return TrSource("骨盆")
            Case "left_arm" : Return TrSource("左臂")
            Case "right_arm" : Return TrSource("右臂")
            Case "left_leg" : Return TrSource("左腿")
            Case "right_leg" : Return TrSource("右腿")
            Case Else : Return TrSource("未分类区域")
        End Select
    End Function

#End Region

    Private Function SupportedPackages() As IEnumerable(Of JsonElement)
        Return DesktopRpc.Items(Library, "packages").Where(Function(item)
            Dim formatMajor = DesktopRpc.Field(item, "formatMajor")
            Dim formatMinor = DesktopRpc.Field(item, "formatMinor")
            Return DesktopRpc.Field(item, "supportsCurrentPlatform").ValueKind = JsonValueKind.True AndAlso
                   (formatMajor.ValueKind = JsonValueKind.Undefined OrElse formatMajor.GetInt32() = 1) AndAlso
                   formatMinor.ValueKind = JsonValueKind.Number AndAlso formatMinor.GetInt32() <= 5 AndAlso
                   DesktopRpc.Items(item, "parameters").Count() = 0 AndAlso
                   DesktopRpc.Items(item, "drivers").Count() = 0
        End Function)
    End Function

    Private Sub Invalidate()
        PreviewSession += 1
        If PreparingPreview AndAlso Operation IsNot Nothing Then Operation.Cancel()
        PreviewDefaults.Clear()
        PreviewButton.IsEnabled = False
        PreviewTimer.Stop()
        PreviewDirty = False
        PreviewFiles.Clear()
        PreviewReport = Nothing
        PreviewAtomicSignature = Nothing
        If CompositionPreview IsNot Nothing Then
            CompositionPreview.Dispose()
            CompositionPreview = Nothing
        End If
        PreviewOutputBox.Visibility = Visibility.Collapsed
        ShowPreviewPlaceholder()
        BodyEditParent = Nothing
        BodyUndo.Clear()
        BodyTriangleRegions.Clear()
        Plan = Nothing
        BuildButton.IsEnabled = False
        SlotsPanel.Children.Clear()
        Choices.Clear()
        SegmentSummaries.Clear()
        HighlightSegments.Clear()
        HighlightParent = Nothing
        SegmentExpanders.Clear()
        BudgetText.Text = ""
        VersionText.Text = TrSource("输出版本由来源和所需功能自动确定。")
    End Sub

    Private Sub RenderSources()
        Invalidate()
        SourcesPanel.Children.Clear()
        SourceChecks.Clear()
        Dim target = If(TryCast(TargetBox.SelectedItem, MyComboBoxItem)?.Tag, "")
        Dim targetText = CStr(target)
        For Each package In SupportedPackages().Where(Function(item)
            Dim key = DesktopRpc.ValueText(item, "targetKey")
            Return key = targetText OrElse
                   (targetText.StartsWith("character:", StringComparison.Ordinal) AndAlso
                    DesktopRpc.ValueText(item, "targetKind") = "weapon")
        End Function)
            Dim label = DesktopRpc.ValueText(package, "name") & " · " & DesktopRpc.ValueText(package, "version") &
                        " · BEM " & If(DesktopRpc.Field(package, "formatMajor").ValueKind = JsonValueKind.Number,
                                       DesktopRpc.ValueText(package, "formatMajor"), "1") & "." & DesktopRpc.ValueText(package, "formatMinor")
            If DesktopRpc.ValueText(package, "targetKind") = "weapon" Then label &= " · " & TrSource("武器（整体，可选）")
            Dim box As New MyCheckBox With {.Text = label, .Margin = New Thickness(0, 4, 0, 0)}
            Dim id = DesktopRpc.ValueText(package, "id")
            AddHandler box.Change, Sub(sender, user) Invalidate()
            SourceChecks.Add((id, box))
            SourcesPanel.Children.Add(box)
        Next
    End Sub

    Private Sub ShowPreviewPlaceholder()
        PreviewHost.Content = New TextBlock With {
            .Text = TrSource("分析来源后，组合效果将在此处自动预览。"),
            .HorizontalAlignment = HorizontalAlignment.Center,
            .VerticalAlignment = VerticalAlignment.Center,
            .TextWrapping = TextWrapping.Wrap,
            .Margin = New Thickness(20)
        }
    End Sub

    Private Sub QueuePreview()
        PreviewSession += 1
        If CompositionPreview IsNot Nothing Then CompositionPreview.CancelDraftLoad()
        If PreparingPreview AndAlso Operation IsNot Nothing Then Operation.Cancel()
        PreviewDirty = True
        PreviewHost.Opacity = 0.55
        If Plan Is Nothing OrElse IsClosed OrElse Operation IsNot Nothing Then Return
        PreviewTimer.Stop()
        PreviewTimer.Start()
    End Sub

    Private Sub Status(text As String, theme As MyHint.Themes)
        If IsClosed Then Return
        StatusHint.Text = text
        StatusHint.Theme = theme
        StatusHint.Visibility = Visibility.Visible
    End Sub

    Private Sub UpdateOutputVersion()
        If Plan Is Nothing Then Return
        Dim formats As New List(Of Integer)
        Dim addFormat As Action(Of JsonNode, String) = Sub(child As JsonNode, prefix As String)
            Dim included = Arr(child, "slots").Count > 0
            For Each atom In Arr(child, "atomic_items")
                Dim id = prefix & Str(atom, "id")
                Dim choice As String
                If Choices.TryGetValue(id, Nothing) Then
                    choice = SelectedChoice(Choices(id))
                Else
                    choice = ""
                End If
                If choice.Length = 0 Then choice = Str(atom, "default")
                included = included OrElse choice <> "original"
            Next
            If included Then formats.Add(Num(child, "bem_minor"))
        End Sub

        Dim projects = TryCast(Plan("projects"), JsonArray)
        If projects IsNot Nothing Then
            For Each part In projects
                addFormat(part("plan"), Str(part, "id") & ".")
            Next
        Else
            addFormat(Plan, "")
        End If

        If formats.Count = 0 Then
            VersionText.Text = TrSource("请选择至少一个大招或武器整体项。")
        Else
            VersionText.Text = TrSource("包版本：") & " " & Str(Plan, "package_version") & " · " & TrSource("输出格式：") & " " &
                               String.Join(" / ", formats.Distinct().Select(Function(value) "BEM 1." & value)) & TrSource("（自动）")
        End If
        BuildButton.IsEnabled = (Operation Is Nothing OrElse PreparingPreview) AndAlso formats.Count > 0
        PreviewButton.IsEnabled = BuildButton.IsEnabled
    End Sub

    Private Async Function ExecuteAsync(work As Func(Of CancellationToken, Task), Optional preview As Boolean = False) As Task
        If Operation IsNot Nothing Then
            If preview OrElse Not PreparingPreview Then Return
            '真操作优先于推测性预览。
            Operation.Cancel()
            If OperationFinished IsNot Nothing Then Await OperationFinished.Task
            If IsClosed OrElse Operation IsNot Nothing Then Return
        End If

        Dim finished As New TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously)
        OperationFinished = finished
        PreparingPreview = preview
        Operation = New CancellationTokenSource()
        SettingsPanel.IsEnabled = preview
        SlotsPanel.IsEnabled = preview
        PlanButton.IsEnabled = preview
        PreviewButton.IsEnabled = False
        BuildButton.IsEnabled = preview AndAlso Plan IsNot Nothing
        CancelButton.IsEnabled = True
        ProgressText.Text = TrSource("处理中…")
        PreviewHost.IsEnabled = preview
        PreviewOutputBox.IsEnabled = False

        Dim failure As String = Nothing
        Try
            Await work(Operation.Token)
        Catch ex As OperationCanceledException
            If Not preview Then Status(TrSource("组合已取消。"), MyHint.Themes.Blue)
        Catch ex As Exception
            failure = ex.Message
        End Try

        Operation.Dispose()
        Operation = Nothing
        PreparingPreview = False
        ProgressText.Text = ""

        If Not IsClosed Then
            SettingsPanel.IsEnabled = True
            SlotsPanel.IsEnabled = True
            PlanButton.IsEnabled = True
            BuildButton.IsEnabled = Plan IsNot Nothing
            CancelButton.IsEnabled = False
            UpdateOutputVersion()
            PreviewHost.IsEnabled = True
            PreviewOutputBox.IsEnabled = True
            If PreviewDirty AndAlso Plan IsNot Nothing Then QueuePreview()
        End If
        finished.TrySetResult()

        If failure Is Nothing Then Return
        Dim message = Await ExplainFailureAsync(failure)
        If preview Then
            PreviewHost.Opacity = 1
            If CompositionPreview IsNot Nothing Then Await CompositionPreview.ShowDraftErrorAsync(message)
            message = TrSource("预览更新失败，当前保留上次成功的画面。") & Environment.NewLine & message
        End If
        Status(message, MyHint.Themes.Red)
    End Function

    Private Async Function ExplainFailureAsync(message As String) As Task(Of String)
        Try
            Dim result = Await Backend.CallAsync("model.explainComposeFailure", New With {.message = message})
            Dim explained = DesktopRpc.ValueText(result, "message")
            Return If(String.IsNullOrWhiteSpace(explained), message, explained)
        Catch ex As Exception
            Return message
        End Try
    End Function

    Private Function PlanAsync() As Task
        Return ExecuteAsync(Async Function(token As CancellationToken) As Task
            Invalidate()
            ResultsPanel.Children.Clear()
            Dim selected = SourceChecks.Where(Function(entry) entry.Box.Checked).Select(Function(entry) entry.Id).ToArray()
            If selected.Length < 2 Then Throw New InvalidOperationException(TrSource("请选择至少两个来源包。"))
            Status(TrSource("正在分析来源…"), MyHint.Themes.Blue)
            Dim result = Await Backend.CallAsync("model.planCompositionFromPackages", New With {
                .packageIds = selected, .name = NameBox.Text.Trim(), .author = AuthorBox.Text.Trim()
            })
            If IsClosed Then Return
            Plan = JsonNode.Parse(result.GetRawText()).AsObject()
            BuildPlanControls(Plan)
            ShowSourceOptions(Plan, selected)
            QueuePreview()
            UpdateOutputVersion()
            'VB 的类型判断是 TypeOf ... Is ...，不是 C# 的 is。
            Dim planProjects = TryCast(Plan("projects"), JsonArray)
            If planProjects IsNot Nothing Then
                BudgetText.Text = TrFormat("Compose.Max", planProjects.Count)
            Else
                BudgetText.Text = TrFormat("Compose.Counts", Num(Plan, "estimated_components"), Num(Plan, "estimated_groups"), Num(Plan, "bem_minor"))
            End If
            Status(TrSource("分析完成。请选择默认部件来源；源包选项及其联动将在生成后保留。"), MyHint.Themes.Blue)
        End Function)
    End Function

    Private Sub BuildPlanControls(plan As JsonObject)
        For Each group In Arr(plan, "slots").Concat(Arr(plan, "atomic_items"))
            Dim id = Str(group, "id")
            Dim label = Str(group, "display_name")
            Dim resource = Str(group, "resource_name")
            If resource.Length > 0 Then label = resource & " / " & label
            If label = "Ability / other resources" Then label = TrSource("大招与其他资源（整体）")
            If label = "Weapon" Then label = TrSource("武器")
            Dim roots = TryCast(group("resource_names"), JsonArray)
            If roots IsNot Nothing Then
                label &= " · " & String.Join(" / ", roots.Select(Function(node) node.GetValue(Of String)()))
            End If

            Dim combo As New MyComboBox With {.Height = 32, .HorizontalAlignment = HorizontalAlignment.Stretch}
            For Each candidate In Arr(group, "candidates")
                Dim choiceId = Str(candidate, "id")
                Dim state = OperationLabel(Str(candidate, "operation"))
                Dim originalLabel = If(Flag(group, "optional"), TrSource("不加入组合"), TrSource("保留原版"))
                Dim content = If(choiceId = "split", TrSource("按源包选项组合"),
                                 If(choiceId = "original", originalLabel, Str(candidate, "name") & " · " & state))
                Dim entry = Item(choiceId, content)
                combo.Items.Add(entry)
                If choiceId = Str(group, "default") Then combo.SelectedItem = entry
            Next
            Choices(id) = combo
            SlotsPanel.Children.Add(Labeled(label, combo))

            Dim segments = TryCast(group("segments"), JsonArray)
            If segments IsNot Nothing AndAlso segments.Count > 0 Then
                If segments.Any(Function(segment) segment("body_region") IsNot Nothing) Then
                    AddBodyRegionControls(id, segments, combo)
                End If
                AddSegmentControls(id, segments, combo)
            End If

            Dim previousChoice = SelectedChoice(combo)
            AddHandler combo.SelectionChanged, Sub(sender, e)
                Dim choice = SelectedChoice(combo)
                If Not ApplyingPreview AndAlso choice = "split" AndAlso segments IsNot Nothing Then
                    ApplyingPreview = True
                    Try
                        For Each segment In segments
                            Dim segmentId = Str(segment, "id")
                            If PreviewDefaults(segmentId) Is Nothing Then
                                PreviewDefaults(segmentId) = If(Str(segment, "source_id") = previousChoice, "on", "off")
                            End If
                        Next
                    Finally
                        ApplyingPreview = False
                    End Try
                End If
                previousChoice = choice
                For Each update In SegmentSummaries
                    update()
                Next
                If choice = "split" AndAlso SegmentExpanders.TryGetValue(id, Nothing) Then
                    SegmentExpanders(id).IsExpanded = True
                End If
                If Not ApplyingPreview Then
                    PreviewSession += 1
                    QueuePreview()
                End If
                UpdateOutputVersion()
            End Sub
        Next
    End Sub

    Private Shared Function OperationLabel(operation As String) As String
        Select Case operation
            Case "replace" : Return TrSource("替换")
            Case "hide" : Return TrSource("隐藏")
            Case "keep" : Return TrSource("保留")
            Case "source" : Return TrSource("保留源包选项")
            Case Else : Return TrSource("整体")
        End Select
    End Function

    Private Function SegmentEnabled(parent As String, segment As JsonNode) As Boolean
        Dim choice = SelectedChoice(Choices(parent))
        If choice = "split" Then
            Dim key = Str(segment, "id")
            Dim stored = PreviewDefaults(key)
            Dim state = If(stored Is Nothing, Str(segment, "default"), stored.GetValue(Of String)())
            Return state = "on"
        End If
        Return choice = Str(segment, "source_id")
    End Function

    Private Function BodyTriangleCount(segment As JsonNode) As Integer
        If segment("body_region") Is Nothing Then Return Num(segment, "count") \ 3
        Dim draw = Str(segment, "body_draw")
        Dim region = Str(segment, "body_region")
        Dim count = Arr(segment, "triangles").Count
        'VB 没有 C# 的 `is T name` 模式匹配，拆成显式 TryCast + 判空。
        Dim edits = TryCast(PreviewDefaults("body_edits"), JsonObject)
        Dim drawEdits As JsonObject = Nothing
        If edits IsNot Nothing Then drawEdits = TryCast(edits(draw), JsonObject)
        If drawEdits IsNot Nothing AndAlso BodyTriangleRegions.ContainsKey(draw) Then
            Dim original = BodyTriangleRegions(draw)
            For Each edit In drawEdits
                Dim triangle As Integer
                If Integer.TryParse(edit.Key, triangle) AndAlso original.ContainsKey(triangle) Then
                    If original(triangle) = region Then count -= 1
                    If edit.Value.GetValue(Of String)() = region Then count += 1
                End If
            Next
        End If
        Return count
    End Function

    Private Sub AddBodyRegionControls(parent As String, segments As JsonArray, source As MyComboBox)
        For Each segment In segments.Where(Function(item) item("body_region") IsNot Nothing)
            Dim draw = Str(segment, "body_draw")
            Dim region = Str(segment, "body_region")
            If Not BodyTriangleRegions.TryGetValue(draw, Nothing) Then
                BodyTriangleRegions(draw) = New Dictionary(Of Integer, String)
            End If
            Dim map = BodyTriangleRegions(draw)
            For Each triangle In Arr(segment, "triangles")
                map(triangle.GetValue(Of Integer)()) = region
            Next
        Next

        Dim panel As New StackPanel With {.Margin = New Thickness(0, 8, 0, 0)}
        panel.Children.Add(New TextBlock With {
            .Text = TrSource("身体区域为骨骼权重粗分区。各区域可独立选择来源；缺少区域的包标为未提供，接缝需要预览检查。"),
            .TextWrapping = TextWrapping.Wrap
        })

        Dim updating = False
        Dim selectors As New List(Of (Region As String, Box As MyComboBox))

        'VB 局部变量不能前向引用：这段刷新逻辑必须先于下面的 SelectionChanged 处理器声明。
        Dim updateAction As Action = Sub()
            updating = True
            Try
                For Each selector In selectors
                    Dim present = segments.Where(Function(item) Str(item, "body_region") = selector.Region AndAlso
                                                           BodyTriangleCount(item) > 0).ToList()
                    Dim active = present.Where(Function(item) SegmentEnabled(parent, item)).ToList()
                    selector.Box.IsEnabled = present.Count > 0
                    Dim value As String
                    If present.Count = 0 Then
                        value = "missing"
                    ElseIf active.Count = 0 Then
                        value = "off"
                    ElseIf active.Select(Function(item) Str(item, "source_id")).Distinct().Count() = 1 AndAlso
                           present.Where(Function(item) Str(item, "source_id") = Str(active(0), "source_id")).
                           All(Function(item) SegmentEnabled(parent, item)) Then
                        value = Str(active(0), "source_id")
                    Else
                        value = "mixed"
                    End If

                    For Each entry In selector.Box.Items.OfType(Of MyComboBoxItem)()
                        Dim id = CStr(entry.Tag)
                        If id <> "off" AndAlso id <> "mixed" AndAlso id <> "missing" Then
                            Dim sourceSegments = segments.Where(Function(item) Str(item, "source_id") = id).ToList()
                            entry.IsEnabled = present.Any(Function(item) Str(item, "source_id") = id)
                            Dim count = present.Where(Function(item) Str(item, "source_id") = id).
                                Sum(Function(item) BodyTriangleCount(item))
                            Dim sourceName = Str(sourceSegments(0), "source_name")
                            entry.Content = sourceName & If(entry.IsEnabled, " · " & count & " " & TrSource("个三角形"), " · " & TrSource("未提供"))
                            entry.ToolTip = sourceName & Environment.NewLine & BodyRegionName(selector.Region) &
                                            " · " & count & " " & TrSource("个三角形")
                        End If
                    Next
                    selector.Box.SelectedItem = selector.Box.Items.OfType(Of MyComboBoxItem)().
                        Single(Function(entry) CStr(entry.Tag) = value)
                Next
            Finally
                updating = False
            End Try
        End Sub

        For Each region In BodyRegions
            Dim box As New MyComboBox With {.Height = 32, .HorizontalAlignment = HorizontalAlignment.Stretch}
            box.Items.Add(Item("off", TrSource("不加入此区域")))
            box.Items.Add(Item("missing", TrSource("未提供")))
            box.Items.Add(Item("mixed", TrSource("自定义叠加或部分启用")))
            For Each group In segments.GroupBy(Function(item) Str(item, "source_id"))
                box.Items.Add(Item(group.Key, Str(group.First(), "source_name")))
            Next

            AddHandler box.SelectionChanged, Sub(sender, e)
                If updating Then Return
                Dim selected = TryCast(box.SelectedItem, MyComboBoxItem)
                If selected Is Nothing Then Return
                Dim chosen = CStr(selected.Tag)
                If chosen = "mixed" OrElse chosen = "missing" Then Return

                Dim actual = segments.ToDictionary(Function(item) Str(item, "id"),
                                                   Function(item) SegmentEnabled(parent, item))
                For Each segment In segments.Where(Function(item) Str(item, "body_region") = region)
                    actual(Str(segment, "id")) = Str(segment, "source_id") = chosen
                Next
                Dim layouts = segments.Where(Function(item) actual(Str(item, "id")) AndAlso BodyTriangleCount(item) > 0).
                    Select(Function(item) If(item("layout") Is Nothing, "", item("layout").ToJsonString())).
                    Distinct().ToList()
                If layouts.Count > 1 Then
                    Status(TrSource("这些绘制段的顶点布局不兼容，不能合并。请先停用冲突来源，再启用新来源。"), MyHint.Themes.Yellow)
                    updateAction()
                    Return
                End If

                ApplyingPreview = True
                Try
                    For Each pair In actual
                        PreviewDefaults(pair.Key) = If(pair.Value, "on", "off")
                    Next
                    source.SelectedItem = source.Items.OfType(Of MyComboBoxItem)().
                        Single(Function(item) CStr(item.Tag) = "split")
                Finally
                    ApplyingPreview = False
                End Try
                HighlightSegments.Clear()
                HighlightParent = Nothing
                For Each summaryAction In SegmentSummaries
                    summaryAction()
                Next
                UpdateOutputVersion()
                QueuePreview()
            End Sub

            selectors.Add((region, box))
            Dim row As New Grid With {.Margin = New Thickness(0, 6, 0, 0)}
            row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
            row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
            row.Children.Add(Labeled(BodyRegionName(region), box))
            Dim highlight As New Button With {
                .Content = TrSource("高亮区域"),
                .Height = 32,
                .MinWidth = 88,
                .Margin = New Thickness(8, 0, 0, 0),
                .VerticalAlignment = VerticalAlignment.Bottom
            }
            AddHandler highlight.Click, Sub(sender, e)
                BodyEditParent = Nothing
                HighlightParent = parent
                HighlightSegments.Clear()
                For Each segment In segments.Where(Function(item) Str(item, "body_region") = region AndAlso
                                                              BodyTriangleCount(item) > 0 AndAlso
                                                              SegmentEnabled(parent, item))
                    HighlightSegments.Add(Str(segment, "id"))
                Next
                If HighlightSegments.Count = 0 Then
                    HighlightParent = Nothing
                    Status(TrSource("此区域尚未加入组合。"), MyHint.Themes.Blue)
                    Return
                End If
                QueuePreview()
            End Sub
            Grid.SetColumn(highlight, 1)
            row.Children.Add(highlight)
            panel.Children.Add(row)
        Next

        Dim targetBox As New MyComboBox With {.Height = 32, .HorizontalAlignment = HorizontalAlignment.Stretch}
        For Each region In BodyRegions
            targetBox.Items.Add(Item(region, BodyRegionName(region)))
        Next
        targetBox.SelectedIndex = 2
        AddHandler targetBox.SelectionChanged, Sub(sender, e)
            Dim selected = TryCast(targetBox.SelectedItem, MyComboBoxItem)
            If selected IsNot Nothing Then BodyEditRegion = CStr(selected.Tag)
        End Sub
        panel.Children.Add(Labeled(TrSource("点选面的目标区域"), targetBox))

        Dim editButton As New Button With {.Content = TrSource("开始点面修正"), .Height = 32, .MinWidth = 110, .Margin = New Thickness(0, 8, 8, 0)}
        Dim undoButton As New Button With {.Content = TrSource("撤销上次修正"), .Height = 32, .MinWidth = 110, .Margin = New Thickness(0, 8, 8, 0)}
        Dim resetButton As New Button With {.Content = TrSource("恢复自动分区"), .Height = 32, .MinWidth = 110, .Margin = New Thickness(0, 8, 8, 0)}
        Dim buttonRow As New WrapPanel
        buttonRow.Children.Add(editButton)
        buttonRow.Children.Add(undoButton)
        buttonRow.Children.Add(resetButton)
        panel.Children.Add(buttonRow)

        Dim syncEdit As Func(Of Task) = Async Function() As Task
            If CompositionPreview Is Nothing Then Return
            Dim group = Arr(Plan, "slots").FirstOrDefault(Function(item) Str(item, "id") = BodyEditParent)
            Dim keys As String() = If(group Is Nothing, Array.Empty(Of String)(),
                Arr(group, "segments").Where(Function(item) item("body_draw") IsNot Nothing).
                Select(Function(item) Str(item, "body_draw")).Distinct().ToArray())
            Await CompositionPreview.SetBodyEditAsync(keys)
        End Function

        AddHandler editButton.Click, Async Sub(sender, e)
            BodyEditParent = If(BodyEditParent = parent, Nothing, parent)
            Dim selected = TryCast(targetBox.SelectedItem, MyComboBoxItem)
            If selected IsNot Nothing Then BodyEditRegion = CStr(selected.Tag)
            HighlightSegments.Clear()
            HighlightParent = Nothing
            If BodyEditParent = parent Then
                For Each segment In segments
                    PreviewDefaults(Str(segment, "id")) = If(SegmentEnabled(parent, segment), "on", "off")
                Next
                ApplyingPreview = True
                Try
                    source.SelectedItem = source.Items.OfType(Of MyComboBoxItem)().
                        Single(Function(item) CStr(item.Tag) = "split")
                Finally
                    ApplyingPreview = False
                End Try
                For Each summaryAction In SegmentSummaries
                    summaryAction()
                Next
                QueuePreview()
            End If
            editButton.Content = If(BodyEditParent = parent, TrSource("结束点面修正"), TrSource("开始点面修正"))
            If CompositionPreview IsNot Nothing Then
                Await CompositionPreview.HighlightSegmentsAsync(Array.Empty(Of String)(), False)
                Await syncEdit()
            End If
        End Sub

        AddHandler undoButton.Click, Sub(sender, e)
            If BodyUndo.Count = 0 Then Return
            Dim previous = BodyUndo.Pop()
            If previous("edits") Is Nothing Then
                PreviewDefaults.Remove("body_edits")
            Else
                PreviewDefaults("body_edits") = previous("edits").DeepClone()
            End If
            For Each pair In previous("segments").AsObject()
                PreviewDefaults(pair.Key) = pair.Value.DeepClone()
            Next
            ApplyingPreview = True
            Try
                Dim box = Choices(Str(previous, "parent"))
                box.SelectedItem = box.Items.OfType(Of MyComboBoxItem)().
                    Single(Function(item) CStr(item.Tag) = Str(previous, "choice"))
            Finally
                ApplyingPreview = False
            End Try
            For Each summaryAction In SegmentSummaries
                summaryAction()
            Next
            QueuePreview()
        End Sub

        AddHandler resetButton.Click, Sub(sender, e)
            PreviewDefaults.Remove("body_edits")
            BodyUndo.Clear()
            For Each summaryAction In SegmentSummaries
                summaryAction()
            Next
            QueuePreview()
        End Sub

        panel.Children.Add(New TextBlock With {
            .Text = TrSource("修正时只显示当前身体。按住 Ctrl 点击可见三角形，将它移到目标区域；普通拖动仍可旋转。修正会随组合保存。"),
            .TextWrapping = TextWrapping.Wrap,
            .Margin = New Thickness(0, 6, 0, 0)
        })
        SegmentSummaries.Add(Sub() editButton.Content = If(BodyEditParent = parent, TrSource("结束点面修正"), TrSource("开始点面修正")))
        SegmentSummaries.Add(updateAction)
        updateAction()
        SlotsPanel.Children.Add(New Expander With {
            .Header = TrSource("身体区域来源与边界修正"),
            .Content = panel,
            .IsExpanded = True,
            .HorizontalAlignment = HorizontalAlignment.Stretch,
            .HorizontalContentAlignment = HorizontalAlignment.Stretch,
            .Margin = New Thickness(0, 8, 0, 0)
        })
    End Sub

    Private Sub BodyTrianglePicked(draw As String, triangle As Integer)
        If BodyEditParent Is Nothing OrElse Plan Is Nothing Then Return
        If Not BodyTriangleRegions.TryGetValue(draw, Nothing) Then Return
        Dim original = BodyTriangleRegions(draw)
        If Not original.ContainsKey(triangle) Then Return

        Dim group = Arr(Plan, "slots").Single(Function(item) Str(item, "id") = BodyEditParent)
        Dim destination = Arr(group, "segments").FirstOrDefault(Function(item) Str(item, "body_draw") = draw AndAlso
                                                                         Str(item, "body_region") = BodyEditRegion)
        If destination Is Nothing Then Return

        'VB 的 With 初始值设定项不支持索引器赋值，逐条写。
        Dim beforeState As New JsonObject()
        beforeState("parent") = BodyEditParent
        beforeState("choice") = SelectedChoice(Choices(BodyEditParent))
        beforeState("segments") = New JsonObject()
        If PreviewDefaults("body_edits") IsNot Nothing Then
            beforeState("edits") = PreviewDefaults("body_edits").DeepClone()
        End If
        For Each segment In Arr(group, "segments")
            beforeState("segments")(Str(segment, "id")) = If(SegmentEnabled(BodyEditParent, segment), "on", "off")
        Next

        Dim edits = TryCast(PreviewDefaults("body_edits"), JsonObject)
        If edits Is Nothing Then
            edits = New JsonObject()
            PreviewDefaults("body_edits") = edits
        End If
        Dim map = TryCast(edits(draw), JsonObject)
        If map Is Nothing Then
            map = New JsonObject()
            edits(draw) = map
        End If

        Dim key = triangle.ToString()
        Dim before As String = Nothing
        If map(key) IsNot Nothing Then before = map(key).GetValue(Of String)()
        If If(before, original(triangle)) = BodyEditRegion Then Return

        BodyUndo.Push(beforeState)
        map(key) = BodyEditRegion

        For Each segment In Arr(group, "segments")
            PreviewDefaults(Str(segment, "id")) = If(SegmentEnabled(BodyEditParent, segment), "on", "off")
        Next
        PreviewDefaults(Str(destination, "id")) = "on"

        ApplyingPreview = True
        Try
            Dim box = Choices(BodyEditParent)
            box.SelectedItem = box.Items.OfType(Of MyComboBoxItem)().
                Single(Function(item) CStr(item.Tag) = "split")
        Finally
            ApplyingPreview = False
        End Try
        For Each summaryAction In SegmentSummaries
            summaryAction()
        Next
        UpdateOutputVersion()
        QueuePreview()
        Status(TrFormat("Compose.Moved", triangle + 1, BodyRegionName(BodyEditRegion)), MyHint.Themes.Blue)
    End Sub

    Private Sub AddSegmentControls(parent As String, segments As JsonArray, source As MyComboBox)
        Dim body As New StackPanel With {.Margin = New Thickness(0, 8, 0, 0)}
        body.Children.Add(New TextBlock With {
            .Text = TrSource("默认按源包选项分组。勾选整项会操作全部细分；展开后可只勾选其中几段。原包选项仍决定当前显示的版本。"),
            .TextWrapping = TextWrapping.Wrap
        })
        Dim summary As New TextBlock With {.TextWrapping = TextWrapping.Wrap}
        Dim warning As New TextBlock With {.TextWrapping = TextWrapping.Wrap}
        Dim lists As New List(Of ListBox)
        Dim bundleStates As New List(Of (Segments As List(Of JsonNode), State As TextBlock))
        Dim recordStates As New List(Of (Segment As JsonNode, State As TextBlock, Label As TextBlock))
        Dim directButtons As New List(Of (Segments As List(Of JsonNode), Button As Button, Label As String))

        Dim selected As Func(Of List(Of JsonNode)) = Function()
            Dim result As New List(Of JsonNode)
            Dim seen As New HashSet(Of String)(StringComparer.Ordinal)
            For Each list In lists
                'item 与本类的 Shared Function Item(tag, content) 撞名，改名。
                For Each boxItem In list.SelectedItems.OfType(Of ListBoxItem)()
                    For Each segment In DirectCast(boxItem.Tag, List(Of JsonNode))
                        If seen.Add(Str(segment, "id")) Then result.Add(segment)
                    Next
                Next
            Next
            Return result
        End Function

        Dim updateAction As Action = Sub()
            Dim enabled = segments.Where(Function(item) SegmentEnabled(parent, item) AndAlso BodyTriangleCount(item) > 0).ToList()
            For Each bundle In bundleStates
                Dim present = bundle.Segments.Where(Function(item) BodyTriangleCount(item) > 0).ToList()
                'VB 会把 List.Count 当属性，带谓词的 Count 要走 Enumerable.Count。
                Dim count = present.Where(Function(item) SegmentEnabled(parent, item)).Count()
                bundle.State.Text = If(present.Count = 0, TrSource("未提供"),
                                       If(count = 0, TrSource("未启用"), If(count = present.Count, TrSource("已启用"), TrSource("部分启用"))))
            Next
            For Each record In recordStates
                Dim count = BodyTriangleCount(record.Segment)
                record.State.Text = If(count = 0, TrSource("未提供"), If(SegmentEnabled(parent, record.Segment), TrSource("已启用"), TrSource("未启用")))
                record.Label.Text = TrFormat("Compose.Draw", Num(record.Segment, "draw") + 1, Str(record.Segment, "material_name"), count)
            Next
            For Each direct In directButtons
                Dim present = direct.Segments.Where(Function(item) BodyTriangleCount(item) > 0).ToList()
                Dim allOn = present.All(Function(item) SegmentEnabled(parent, item))
                direct.Button.IsEnabled = present.Count > 0
                direct.Button.Content = If(allOn, TrSource("停用"), TrSource("启用"))
            Next
            Dim activeBundles = bundleStates.Where(Function(bundle) bundle.Segments.Any(Function(item) BodyTriangleCount(item) > 0)).ToList()
            Dim fullBundles = activeBundles.Where(Function(bundle) bundle.Segments.
                Where(Function(item) BodyTriangleCount(item) > 0).
                All(Function(item) SegmentEnabled(parent, item))).Count()
            summary.Text = TrFormat("Compose.Selected", selected().Count, fullBundles, activeBundles.Count)
            Dim sourceCount = enabled.Select(Function(item) Str(item, "source_id")).Distinct().Count()
            warning.Text = If(sourceCount > 1,
                TrFormat("Compose.Overlap", sourceCount),
                TrSource("细分会替换整个部件；未启用的段不保留原版。源包选项仍决定各段是否显示。"))
        End Sub

        Dim setEnabled As Action(Of Boolean, List(Of JsonNode)) = Sub(enabled As Boolean, targets As List(Of JsonNode))
            Dim chosen = If(targets Is Nothing, selected(), targets)
            If chosen.Count = 0 Then
                Status(TrSource("请先勾选要操作的选项项。"), MyHint.Themes.Blue)
                Return
            End If
            Dim actual = segments.ToDictionary(Function(item) Str(item, "id"),
                                               Function(item) SegmentEnabled(parent, item))
            For Each segment In chosen
                actual(Str(segment, "id")) = enabled
            Next
            Dim layouts = segments.Where(Function(item) actual(Str(item, "id")) AndAlso BodyTriangleCount(item) > 0).
                Select(Function(item) If(item("layout") Is Nothing, "", item("layout").ToJsonString())).
                Distinct().ToList()
            If layouts.Count > 1 Then
                Status(TrSource("这些绘制段的顶点布局不兼容，不能合并。请先停用冲突来源，再启用新来源。"), MyHint.Themes.Yellow)
                Return
            End If
            ApplyingPreview = True
            Try
                For Each pair In actual
                    PreviewDefaults(pair.Key) = If(pair.Value, "on", "off")
                Next
                source.SelectedItem = source.Items.OfType(Of MyComboBoxItem)().
                    Single(Function(item) CStr(item.Tag) = "split")
                HighlightSegments.Clear()
                HighlightParent = Nothing
            Finally
                ApplyingPreview = False
            End Try
            For Each update In SegmentSummaries
                update()
            Next
            UpdateOutputVersion()
            QueuePreview()
        End Sub

        Dim directToggle As Func(Of List(Of JsonNode), String, Button) =
            Function(targets As List(Of JsonNode), label As String) As Button
                Dim button As New Button With {
                    .MinWidth = 54,
                    .Height = 28,
                    .Padding = New Thickness(8, 0, 8, 0),
                    .VerticalAlignment = VerticalAlignment.Center
                }
                button.ToolTip = TrSource("直接启用或停用此项，无需勾选；部分启用时点击会启用全部。")
                AddHandler button.Click, Sub(sender, e)
                    Dim present = targets.Where(Function(item) BodyTriangleCount(item) > 0).ToList()
                    setEnabled(Not present.All(Function(item) SegmentEnabled(parent, item)), targets)
                End Sub
                directButtons.Add((targets, button, label))
                Return button
            End Function

        Dim actionRow As New WrapPanel With {.Margin = New Thickness(0, 6, 0, 0)}
        Dim enableSelected As New Button With {.Content = TrSource("启用所选"), .Height = 30, .MinWidth = 88, .Margin = New Thickness(0, 0, 6, 6)}
        AddHandler enableSelected.Click, Sub(sender, e) setEnabled(True, Nothing)
        actionRow.Children.Add(enableSelected)
        Dim disableSelected As New Button With {.Content = TrSource("停用所选"), .Height = 30, .MinWidth = 88, .Margin = New Thickness(0, 0, 6, 6)}
        AddHandler disableSelected.Click, Sub(sender, e) setEnabled(False, Nothing)
        actionRow.Children.Add(disableSelected)
        Dim highlightSelected As New Button With {.Content = TrSource("高亮所选"), .Height = 30, .MinWidth = 88, .Margin = New Thickness(0, 0, 6, 6)}
        AddHandler highlightSelected.Click, Sub(sender, e)
            Dim chosen = selected()
            If chosen.Count = 0 Then
                Status(TrSource("请先勾选要操作的选项项。"), MyHint.Themes.Blue)
                Return
            End If
            Dim layouts = chosen.Select(Function(item) If(item("layout") Is Nothing, "", item("layout").ToJsonString())).
                Distinct().ToList()
            If layouts.Count > 1 Then
                Status(TrSource("所选段包含不兼容的顶点布局，请按来源分别高亮查看。"), MyHint.Themes.Yellow)
                Return
            End If
            BodyEditParent = Nothing
            HighlightParent = parent
            HighlightSegments.Clear()
            For Each summaryAction In SegmentSummaries
                summaryAction()
            Next
            For Each segment In chosen
                HighlightSegments.Add(Str(segment, "id"))
            Next
            QueuePreview()
        End Sub
        actionRow.Children.Add(highlightSelected)
        Dim exitHighlight As New Button With {.Content = TrSource("退出高亮"), .Height = 30, .MinWidth = 88, .Margin = New Thickness(0, 0, 6, 6)}
        AddHandler exitHighlight.Click, Sub(sender, e)
            HighlightSegments.Clear()
            HighlightParent = Nothing
            QueuePreview()
        End Sub
        actionRow.Children.Add(exitHighlight)

        body.Children.Add(actionRow)
        body.Children.Add(summary)
        body.Children.Add(warning)

        For Each sourceGroup In segments.GroupBy(Function(item) Str(item, "source_id"))
            Dim sourceName = Str(sourceGroup.First(), "source_name")
            body.Children.Add(New TextBlock With {.Text = sourceName, .FontWeight = FontWeights.SemiBold})
            'shared 是 VB 保留字，改名。
            Dim sharedBindings = TryCast(sourceGroup.First()("shared_option_bindings"), JsonArray)
            If sharedBindings IsNot Nothing Then
                body.Children.Add(New TextBlock With {
                    .Text = TrSource("共用选项：") & " " & String.Join(" / ", sharedBindings.Select(Function(node) Str(node, "name"))),
                    .FontSize = 12,
                    .TextWrapping = TextWrapping.Wrap
                })
            End If

            Dim list As New ListBox With {
                .SelectionMode = SelectionMode.Multiple,
                .MaxHeight = 260,
                .HorizontalAlignment = HorizontalAlignment.Stretch
            }
            Dim sourceLists As New List(Of ListBox) From {list}

            For Each bundle In sourceGroup.GroupBy(Function(item)
                If item("body_region") IsNot Nothing Then Return Str(item, "body_region")
                If item("option_bindings") IsNot Nothing Then Return item("option_bindings").ToJsonString()
                Return "[]"
            End Function)
                '外层 GroupBy 已经用过 item，这里换名避免遮蔽。
                Dim members = bundle.Select(Function(member) member).ToList()
                Dim bindings = TryCast(members(0)("option_bindings"), JsonArray)
                Dim label As String
                If members(0)("body_region") IsNot Nothing Then
                    label = BodyRegionName(Str(members(0), "body_region"))
                ElseIf bindings IsNot Nothing AndAlso bindings.Count > 0 Then
                    label = String.Join(" / ", bindings.Select(Function(node) Str(node, "name")))
                Else
                    label = TrSource("固定部分")
                End If

                Dim row As New Grid
                row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
                row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
                row.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
                Dim text As New TextBlock With {
                    .Text = label,
                    .VerticalAlignment = VerticalAlignment.Center,
                    .TextTrimming = TextTrimming.CharacterEllipsis
                }
                Dim state As New TextBlock With {.FontSize = 12, .VerticalAlignment = VerticalAlignment.Center}
                bundleStates.Add((members, state))
                row.Children.Add(text)
                Grid.SetColumn(state, 1)
                row.Children.Add(state)
                Dim direct = directToggle(members, label)
                Grid.SetColumn(direct, 2)
                row.Children.Add(direct)

                Dim item As New ListBoxItem With {
                    .Content = row,
                    .Tag = members,
                    .HorizontalContentAlignment = HorizontalAlignment.Stretch
                }
                Dim details = TrFormat("Compose.Details", members.Count)
                If bindings IsNot Nothing AndAlso bindings.Count > 1 Then
                    details &= Environment.NewLine & TrSource("由多个选项共同控制，一并操作以保留联动。")
                End If
                row.ToolTip = sourceName & Environment.NewLine & label & Environment.NewLine & details

                If members.Count > 1 Then
                    Dim fine As New ListBox With {
                        .SelectionMode = SelectionMode.Multiple,
                        .MaxHeight = 220,
                        .HorizontalAlignment = HorizontalAlignment.Stretch
                    }
                    For Each segment In members
                        Dim detail = TrFormat("Compose.Draw", Num(segment, "draw") + 1, Str(segment, "material_name"), Num(segment, "count") \ 3)
                        Dim fineRow As New Grid
                        fineRow.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
                        fineRow.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
                        fineRow.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})
                        Dim fineText As New TextBlock With {
                            .Text = detail,
                            .VerticalAlignment = VerticalAlignment.Center,
                            .TextTrimming = TextTrimming.CharacterEllipsis
                        }
                        Dim fineState As New TextBlock With {.FontSize = 12, .VerticalAlignment = VerticalAlignment.Center}
                        recordStates.Add((segment, fineState, fineText))
                        fineRow.Children.Add(fineText)
                        Grid.SetColumn(fineState, 1)
                        fineRow.Children.Add(fineState)
                        Dim fineMembers As New List(Of JsonNode) From {segment}
                        Dim fineDirect = directToggle(fineMembers, label & " / " & detail)
                        Grid.SetColumn(fineDirect, 2)
                        fineRow.Children.Add(fineDirect)
                        Dim fineItem As New ListBoxItem With {
                            .Content = fineRow,
                            .Tag = fineMembers,
                            .HorizontalContentAlignment = HorizontalAlignment.Stretch
                        }
                        fineItem.ToolTip = sourceName & Environment.NewLine & label & Environment.NewLine & detail
                        fine.Items.Add(fineItem)
                    Next
                    AddHandler fine.SelectionChanged, Sub(sender, e) updateAction()
                    lists.Add(fine)
                    sourceLists.Add(fine)
                    Dim content As New StackPanel
                    content.Children.Add(row)
                    content.Children.Add(New Expander With {
                        .Header = TrFormat("Compose.Expand", members.Count),
                        .Content = fine,
                        .HorizontalAlignment = HorizontalAlignment.Stretch,
                        .HorizontalContentAlignment = HorizontalAlignment.Stretch
                    })
                    item.Content = content
                End If
                list.Items.Add(item)
            Next

            AddHandler list.SelectionChanged, Sub(sender, e) updateAction()
            lists.Add(list)
            Dim selectionActions As New WrapPanel With {.Margin = New Thickness(0, 4, 0, 0)}
            Dim selectAll As New Button With {.Content = TrSource("选择此来源全部项"), .Height = 30, .MinWidth = 130, .Margin = New Thickness(0, 0, 6, 4)}
            AddHandler selectAll.Click, Sub(sender, e) list.SelectAll()
            selectionActions.Children.Add(selectAll)
            Dim clearSelection As New Button With {.Content = TrSource("清除选择"), .Height = 30, .MinWidth = 88, .Margin = New Thickness(0, 0, 6, 4)}
            AddHandler clearSelection.Click, Sub(sender, e)
                For Each sourceList In sourceLists
                    sourceList.SelectedItems.Clear()
                Next
            End Sub
            selectionActions.Children.Add(clearSelection)
            body.Children.Add(selectionActions)
            body.Children.Add(list)
        Next

        SegmentSummaries.Add(updateAction)
        updateAction()
        Dim expander As New Expander With {
            .Header = TrSource("按源包选项组合"),
            .Content = body,
            .HorizontalAlignment = HorizontalAlignment.Stretch,
            .HorizontalContentAlignment = HorizontalAlignment.Stretch,
            .Margin = New Thickness(0, 8, 0, 0)
        }
        SegmentExpanders(parent) = expander
        SlotsPanel.Children.Add(expander)
    End Sub

    Private Sub ShowSourceOptions(plan As JsonObject, selected As String())
        SlotsPanel.Children.Add(New TextBlock With {
            .Text = TrSource("源包选项沿用当前设置作为默认值，生成后仍可切换。点击关联数量查看部件清单。"),
            .TextWrapping = TextWrapping.Wrap,
            .Margin = New Thickness(0, 8, 0, 0)
        })
        Dim childPlans As New List(Of JsonObject)
        Dim projects = TryCast(plan("projects"), JsonArray)
        If projects IsNot Nothing Then
            For Each part In projects
                childPlans.Add(part("plan").AsObject())
            Next
        Else
            childPlans.Add(plan)
        End If

        For Each child In childPlans
            Dim sources = TryCast(child("source_options"), JsonArray)
            If sources Is Nothing Then Continue For
            For Each source In sources
                Dim id = Str(source, "package_id")
                Dim groups = Arr(source, "groups")
                If groups.Count = 0 Then Continue For
                Dim content As New StackPanel
                For Each node In groups
                    Dim groupId = Str(node, "id")
                    Dim name = Str(node, "name")
                    Dim defaultId = Str(node, "default")
                    Dim choices = Arr(node, "choices")
                    Dim choiceName = choices.Where(Function(choice) Str(choice, "id") = defaultId).
                        Select(Function(choice) Str(choice, "name")).FirstOrDefault()
                    content.Children.Add(New TextBlock With {.Text = name, .FontWeight = FontWeights.SemiBold})
                    content.Children.Add(New TextBlock With {
                        .Text = TrFormat("Compose.Default", choiceName, choices.Count),
                        .TextTrimming = TextTrimming.CharacterEllipsis
                    })
                    Dim related = RelatedComponents(id, groupId)
                    If related.Length > 0 Then
                        content.Children.Add(New TextBlock With {
                            .Text = TrSource("关联部件：") & " " & String.Join(" / ", related),
                            .FontSize = 12,
                            .TextWrapping = TextWrapping.Wrap
                        })
                    End If
                Next
                Dim header = Str(source, "name")
                If childPlans.Count > 1 Then header &= " / " & Str(child("request"), "name")
                SlotsPanel.Children.Add(New Expander With {
                    .Header = TrFormat("Compose.Groups", header, groups.Count),
                    .Content = content,
                    .HorizontalAlignment = HorizontalAlignment.Stretch,
                    .HorizontalContentAlignment = HorizontalAlignment.Stretch,
                    .Margin = New Thickness(0, 6, 0, 0)
                })
            Next
        Next
    End Sub

    Private Function RelatedComponents(packageId As String, groupId As String) As String()
        Dim package = DesktopRpc.Items(Library, "packages").
            FirstOrDefault(Function(item) DesktopRpc.ValueText(item, "id") = packageId)
        If package.ValueKind <> JsonValueKind.Object Then Return Array.Empty(Of String)()
        Dim group = DesktopRpc.Items(package, "optionGroups").
            FirstOrDefault(Function(item) DesktopRpc.ValueText(item, "id") = groupId)
        If group.ValueKind <> JsonValueKind.Object Then Return Array.Empty(Of String)()
        Return DesktopRpc.Items(group, "relatedComponents").
            Select(Function(binding) If(DesktopRpc.ValueText(binding, "name").Length > 0,
                                        DesktopRpc.ValueText(binding, "name"),
                                        DesktopRpc.ValueText(binding, "id"))).
            Where(Function(text) text.Length > 0).ToArray()
    End Function

    Private Function CurrentDefaults() As JsonObject
        Dim defaults = DirectCast(PreviewDefaults.DeepClone(), JsonObject)
        For Each pair In Choices
            defaults(pair.Key) = SelectedChoice(pair.Value)
        Next
        Return defaults
    End Function

    Private Function PreviewDefaultsForRequest() As JsonObject
        Dim defaults = CurrentDefaults()
        If HighlightParent Is Nothing OrElse HighlightSegments.Count = 0 OrElse Plan Is Nothing Then Return defaults
        Dim group = Arr(Plan, "slots").Single(Function(item) Str(item, "id") = HighlightParent)
        '临时隔离选择也能查看被停用的段，同时不会把不兼容的网格加进这份快照。
        defaults(HighlightParent) = "split"
        For Each segment In Arr(group, "segments")
            defaults(Str(segment, "id")) = If(HighlightSegments.Contains(Str(segment, "id")), "on", "off")
        Next
        Return defaults
    End Function

    Private Function PreviewAsync() As Task
        Return ExecuteAsync(Async Function(token As CancellationToken) As Task
            '局部 plan 与字段 Plan 大小写不敏感撞名，必须显式 Me.Plan。
            Dim plan As JsonObject = Me.Plan
            If plan Is Nothing Then Throw New InvalidOperationException(TrSource("请先分析来源。"))
            Dim session = PreviewSession + 1
            PreviewSession = session
            PreviewDirty = False
            Status(TrSource("正在准备组合预览…"), MyHint.Themes.Blue)
            Dim defaults = PreviewDefaultsForRequest()

            Dim atomicSignature = String.Join("&", Arr(plan, "atomic_items").Select(Function(group)
                Dim id = Str(group, "id")
                Dim stored = defaults(id)
                Dim choice = If(stored Is Nothing, Str(group, "default"), stored.GetValue(Of String)())
                Return id & ":" & If(choice = "original", "0", "1")
            End Function))
            For Each group In Arr(plan, "slots")
                Dim id = Str(group, "id")
                Dim stored = defaults(id)
                If stored Is Nothing OrElse stored.GetValue(Of String)() <> "split" Then Continue For
                atomicSignature &= "|" & id
                For Each segment In Arr(group, "segments")
                    Dim key = Str(segment, "id")
                    Dim segmentStored = defaults(key)
                    atomicSignature &= "|" & key & ":" &
                        If(segmentStored Is Nothing, Str(segment, "default"), segmentStored.GetValue(Of String)())
                Next
            Next
            atomicSignature &= "|body:" & If(defaults("body_edits") Is Nothing, "", defaults("body_edits").ToJsonString())

            Dim report As JsonObject
            If PreviewReport IsNot Nothing AndAlso PreviewAtomicSignature = atomicSignature Then
                report = PreviewReport
            Else
                Dim outputDirectory = Path.Combine(DraftRoot, Guid.NewGuid().ToString("N"))
                Directory.CreateDirectory(outputDirectory)
                Dim result = Await Backend.CallAsync("model.previewComposition", New Dictionary(Of String, Object) From {
                    {"plan", plan}, {"choices", defaults}, {"outputDirectory", outputDirectory}
                })
                report = JsonNode.Parse(result.GetRawText()).AsObject()
            End If

            If IsClosed OrElse session <> PreviewSession OrElse Not ReferenceEquals(plan, Me.Plan) Then Return
            PreviewReport = report
            PreviewAtomicSignature = atomicSignature

            Dim files = Arr(report, "outputs")
            Dim outputIds = Arr(report, "output_ids")
            Dim selectedPrefix As String = Nothing
            If PreviewOutputBox.SelectedIndex >= 0 AndAlso PreviewOutputBox.SelectedIndex < PreviewFiles.Count Then
                selectedPrefix = PreviewFiles(PreviewOutputBox.SelectedIndex).Prefix
            End If

            SettingOutputs = True
            PreviewOutputBox.Items.Clear()
            PreviewFiles.Clear()
            For index = 0 To files.Count - 1
                Dim outputId = Str(outputIds(index), "id")
                Dim prefix As String = ""
                Dim outputProjects = TryCast(plan("projects"), JsonArray)
                If outputProjects IsNot Nothing Then
                    prefix = Str(outputProjects.Single(Function(part) Str(part("plan")("request"), "project_id") = outputId), "id") & "."
                End If
                Dim file = files(index).GetValue(Of String)()
                PreviewFiles.Add((file, prefix))
                PreviewOutputBox.Items.Add(Item(file, Await ReadPackageNameAsync(file)))
            Next
            PreviewOutputBox.Visibility = If(files.Count > 1, Visibility.Visible, Visibility.Collapsed)
            If HighlightParent IsNot Nothing Then
                selectedPrefix = If(HighlightParent.Contains("."), HighlightParent.Substring(0, HighlightParent.IndexOf("."c) + 1), "")
            End If
            PreviewOutputBox.SelectedIndex = Math.Max(0, PreviewFiles.FindIndex(Function(entry) entry.Prefix = selectedPrefix))
            SettingOutputs = False

            Await ShowPreviewOutputAsync(session, plan)
            If IsClosed OrElse session <> PreviewSession Then Return
            PreviewHost.Opacity = 1
            Status(TrSource("组合预览已更新。"), MyHint.Themes.Blue)
        End Function, preview:=True)
    End Function

    Private Async Function ReadPackageNameAsync(file As String) As Task(Of String)
        Try
            Dim result = Await Backend.CallAsync("model.readPackageFile", New With {.path = file})
            Return DesktopRpc.ValueText(result, "name")
        Catch ex As Exception
            Return Path.GetFileName(file)
        End Try
    End Function

    Private Async Function ShowPreviewOutputAsync(session As Integer, plan As JsonObject) As Task
        Dim entry = PreviewFiles(PreviewOutputBox.SelectedIndex)
        Dim metadata = Await Backend.CallAsync("model.readPackageFile", New With {.path = entry.File})
        Dim groupIds = DesktopRpc.Items(metadata, "optionGroupIds").
            Select(Function(item) item.GetString()).ToHashSet(StringComparer.Ordinal)
        Dim defaults = PreviewDefaultsForRequest()

        Dim selection = String.Join("&", defaults.Where(Function(pair) pair.Key.StartsWith(entry.Prefix, StringComparison.Ordinal) AndAlso
                                                                 groupIds.Contains(pair.Key.Substring(entry.Prefix.Length))).
            Select(Function(pair) pair.Key.Substring(entry.Prefix.Length) & ":" & pair.Value.GetValue(Of String)()))

        'VB 不支持方法内局部函数，改为赋给委托的 lambda；必须先声明后使用。
        '本体内没有 Await（BC42356 在 TreatWarningsAsErrors 下会变成错误），所以写成同步 Function 返回已完成任务；
        '异常由调用方 SaveAsync 的 Try 捕获，语义与原来的 async 委托一致。
        Dim saveDraft As Func(Of String, String, Task) =
            Function(draftSelection As String, draftParameters As String) As Task
                If HighlightSegments.Count > 0 Then
                    Throw New InvalidOperationException(TrSource("高亮为临时查看，不会保存；请退出高亮后再应用选项。"))
                End If
                '参数 plan 遮蔽了同名字段 Plan，这里必须写 Me.Plan，否则等于自己比自己、永远不会失败。
                If IsClosed OrElse Operation IsNot Nothing OrElse Not ReferenceEquals(Me.Plan, plan) OrElse session <> PreviewSession Then
                    Throw New InvalidOperationException(TrSource("组合已变更，请从组合器重新打开预览。"))
                End If
                Dim values As New Dictionary(Of String, String)(StringComparer.Ordinal)
                For Each pair In draftSelection.Split("&"c, StringSplitOptions.RemoveEmptyEntries)
                    Dim split = pair.IndexOf(":"c)
                    If split <= 0 Then Throw New InvalidDataException("Invalid composition selection")
                    values.Add(entry.Prefix & pair.Substring(0, split), pair.Substring(split + 1))
                Next
                ApplyingPreview = True
                Try
                    For Each pair In values
                        PreviewDefaults(pair.Key) = pair.Value
                        Dim box As MyComboBox = Nothing
                        If Choices.TryGetValue(pair.Key, box) Then
                            box.SelectedItem = box.Items.OfType(Of MyComboBoxItem)().
                                Single(Function(item) CStr(item.Tag) = pair.Value)
                        End If
                    Next
                Finally
                    ApplyingPreview = False
                End Try
                UpdateOutputVersion()
                Status(TrSource("预览选择已应用到组合默认值。"), MyHint.Themes.Blue)
                Return Task.CompletedTask
            End Function

        If CompositionPreview Is Nothing Then
            CompositionPreview = New BemPreviewView(Backend, "", DesktopRpc.ValueText(metadata, "name"))
            AddHandler CompositionPreview.BodyTrianglePicked, AddressOf BodyTrianglePicked
            Await CompositionPreview.SetDraftAsync(entry.File, saveDraft, selection)
            PreviewHost.Content = CompositionPreview
        Else
            Await CompositionPreview.SetDraftAsync(entry.File, saveDraft, selection)
        End If

        Dim keys As String() = If(HighlightParent Is Nothing, Array.Empty(Of String)(),
            Arr(Arr(plan, "slots").Single(Function(group) Str(group, "id") = HighlightParent), "segments").
            Where(Function(segment) HighlightSegments.Contains(Str(segment, "id"))).
            Select(Function(segment) Str(segment, "preview_key")).ToArray())
        Await CompositionPreview.HighlightSegmentsAsync(keys, keys.Length > 0)

        Dim bodyKeys As String() = If(BodyEditParent Is Nothing, Array.Empty(Of String)(),
            Arr(Arr(plan, "slots").FirstOrDefault(Function(group) Str(group, "id") = BodyEditParent), "segments").
            Where(Function(segment) segment("body_draw") IsNot Nothing).
            Select(Function(segment) Str(segment, "body_draw")).Distinct().ToArray())
        Await CompositionPreview.SetBodyEditAsync(bodyKeys)
    End Function

    Private Function BuildAsync() As Task
        Return ExecuteAsync(Async Function(token As CancellationToken) As Task
            '局部 plan 与字段 Plan 大小写不敏感撞名，必须显式 Me.Plan。
            Dim plan As JsonObject = Me.Plan
            If plan Is Nothing Then Throw New InvalidOperationException(TrSource("请先分析来源。"))
            Dim defaults = CurrentDefaults()
            Dim project = Str(plan("request"), "project_id")
            Dim root = Path.GetFullPath(OutputBox.Text.Trim())
            Directory.CreateDirectory(root)
            Dim output = Path.Combine(root, project)
            Dim action = ActionBox.SelectedIndex
            Status(TrSource("正在生成并校验组合包…"), MyHint.Themes.Blue)
            ResultsPanel.Children.Clear()

            Dim result = Await Backend.CallAsync("model.buildComposition", New Dictionary(Of String, Object) From {
                {"plan", plan}, {"choices", defaults}, {"outputDirectory", output}
            })
            Dim report = JsonNode.Parse(result.GetRawText()).AsObject()
            Me.Plan = Nothing
            If IsClosed Then Return

            Dim files = Arr(report, "outputs").Select(Function(node) node.GetValue(Of String)()).ToList()
            Dim outputIds = Arr(report, "output_ids")
            For Each file In files
                ResultsPanel.Children.Add(New TextBlock With {.Text = file, .TextWrapping = TextWrapping.Wrap})
            Next
            Dim open As New Button With {.Content = TrSource("打开输出目录"), .Height = 32, .MinWidth = 110, .Margin = New Thickness(0, 6, 0, 0)}
            AddHandler open.Click, Sub(sender, e)
                Try
                    System.Diagnostics.Process.Start(
                        New System.Diagnostics.ProcessStartInfo(output) With {.UseShellExecute = True})
                Catch ex As Exception
                    Status(ex.Message, MyHint.Themes.Red)
                End Try
            End Sub
            ResultsPanel.Children.Add(open)
            Status(TrSource("组合包已生成并通过校验。"), MyHint.Themes.Blue)

            '发布完成；后续导入失败时保留已校验产物与目录按钮，方便手动重试。
            If action > 0 Then
                For Each file In files
                    Await Backend.CallAsync("model.importPackage", New With {.path = file})
                Next
                If action = 2 Then
                    For index = 0 To files.Count - 1
                        Dim id = If(index < outputIds.Count, Str(outputIds(index), "id"), project)
                        Await Backend.CallAsync("model.setPackageEnabled", New With {.id = id, .enabled = True})
                    Next
                End If
                Refresh()
                Status(If(action = 2, TrSource("组合包已导入并启用。"), TrSource("组合包已导入。")), MyHint.Themes.Blue)
            End If
        End Function)
    End Function
End Class
