Imports BetterEndfieldNext.Core.Schema
Imports BetterEndfieldNext.Core.Services

Partial Public Class OverviewPage
    Inherits MyPageRight

    Private ReadOnly RefreshGate As New SemaphoreSlim(1, 1)
    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly Navigate As Func(Of String, Task)

    Friend Sub New(backend As DesktopRpc, navigate As Func(Of String, Task))
        Me.Backend = backend
        Me.Navigate = navigate
        InitializeComponent()
        ReadLinks(Settings.Get(Of String)("UiOverviewLinks"))
    End Sub

    Friend Async Function LoadAsync(snapshot As AppBootstrapDto) As Task
        Await RefreshGate.WaitAsync()
        Try
            Await Task.WhenAll(LoadLaunchAsync(snapshot), LoadFeaturesAsync(snapshot), LoadModelsAsync())
        Finally
            RefreshGate.Release()
        End Try
    End Function

    Private Async Function LoadFeaturesAsync(snapshot As AppBootstrapDto) As Task
        FeatureList.Children.Clear()
        For Each feature In snapshot.ActiveFeatures.Where(Function(item) item.Enabled AndAlso item.ModuleId <> "display")
            Dim key = feature.ModuleId
            Dim title = If(key = "camera", TrSource("相机增强"), LinkTitle(key))
            AddSummary(FeatureList, title, key)
        Next
        Try
            Dim files = (Await Backend.CallAsync("display.files")).Deserialize(Of DisplayFilesState)(DesktopRpc.JsonOptions)
            Dim names As New List(Of String)
            If files.OptiScaler.Files.Any(Function(dll) dll.Name.EndsWith(".dll") AndAlso dll.Name <> "OptiScaler.dll") Then names.Add("OptiScaler")
            If files.ReShade.Files.Any(Function(dll) dll.Name.EndsWith(".dll")) Then names.Add("ReShade")
            If names.Count > 0 Then AddSummary(FeatureList, String.Join(" · ", names), "display")
        Catch ex As Exception
            If Not Backend.Closing Then Logger.Warn(ex, "Display status")
        End Try
        FeatureCount.Text = FeatureList.Children.Count.ToString()
        If FeatureList.Children.Count = 0 Then AddSummary(FeatureList, TrSource("增强功能"), "model")
    End Function

    Private Async Function LoadModelsAsync() As Task
        ModelList.Children.Clear()
        Try
            Dim library = Await Backend.CallAsync("model.listPackages")
            For Each item In DesktopRpc.Items(library, "packages").Where(Function(m) m.GetProperty("enabled").GetBoolean())
                AddSummary(ModelList, DesktopRpc.ValueText(item, "name"), "package/" & DesktopRpc.ValueText(item, "id"))
            Next
            ModelCount.Text = ModelList.Children.Count.ToString()
        Catch ex As Exception
            If Not Backend.Closing Then Logger.Warn(ex, "Model status")
            ModelCount.Text = "—"
        End Try
        AddSummary(ModelList, TrSource("模型列表"), "packages")
    End Function

    Private Sub AddSummary(panel As StackPanel, title As String, key As String)
        Dim button = JumpButton(key, title)
        button.HorizontalContentAlignment = HorizontalAlignment.Left
        panel.Children.Add(button)
    End Sub

    Private Sub ToggleSummary(sender As Object, e As RoutedEventArgs) Handles ModelsButton.Click, FeaturesButton.Click
        FeatureSearch.Clear()
        Dim models = sender Is ModelsButton
        Dim close = Summary.Visibility = Visibility.Visible AndAlso models = (ModelList.Visibility = Visibility.Visible)
        ModelList.Visibility = If(models, Visibility.Visible, Visibility.Collapsed)
        FeatureList.Visibility = If(models, Visibility.Collapsed, Visibility.Visible)
        Summary.Visibility = If(close, Visibility.Collapsed, Visibility.Visible)
        DirectCast(Summary.Child, MyScrollViewer).ScrollToTop()
    End Sub

    Private Sub DismissPanels(sender As Object, e As MouseButtonEventArgs) Handles Me.PreviewMouseDown
        If Not SearchBar.IsMouseOver AndAlso Not SearchPanel.IsMouseOver Then FeatureSearch.Clear()
        If Not Summary.IsMouseOver AndAlso Not ModelsButton.IsMouseOver AndAlso Not FeaturesButton.IsMouseOver Then
            Summary.Visibility = Visibility.Collapsed
        End If
    End Sub

    Private Sub CloseOverlay(sender As Object, e As KeyEventArgs) Handles Me.PreviewKeyDown
        If e.Key <> Key.Escape Then Return
        If Editor.Visibility = Visibility.Visible Then
            ShowEditor(False)
        ElseIf FeatureSearch.Text.Length > 0 Then
            FeatureSearch.Clear()
            FeatureSearch.Focus()
        ElseIf Summary.Visibility = Visibility.Visible Then
            Summary.Visibility = Visibility.Collapsed
        Else
            Return
        End If
        e.Handled = True
    End Sub

    Private Sub LeavePage(sender As Object, e As RoutedEventArgs) Handles Me.Unloaded
        FeatureSearch.Clear()
        Summary.Visibility = Visibility.Collapsed
        ShowEditor(False)
    End Sub
End Class
