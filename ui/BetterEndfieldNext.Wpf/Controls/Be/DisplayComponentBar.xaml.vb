Imports BetterEndfieldNext.Core.Services

Partial Public Class DisplayComponentBar
    Inherits StackPanel

    Friend Event RenameRequested(component As String, source As String, target As String)
    Private Component As String
    Private Folder As String
    Private State As DisplayComponentState
    Private Occupied As String()
    Private SourceName As String
    Private Loading As Boolean

    Public Sub New()
        InitializeComponent()
        AddHandler InstallButton.Click, Sub() BeActions.OpenExternal(If(Component = "OptiScaler",
            "https://github.com/optiscaler/OptiScaler-nightly/releases", "https://reshade.me/#download"))
        AddHandler IniButton.Click, Sub() BeActions.OpenExternal(Path.Combine(Folder, Component & ".ini"))
        AddHandler Sources.SelectionChanged, Sub() UpdateSource()
        AddHandler Targets.SelectionChanged, Sub() UpdateTarget()
        AddHandler RenameButton.Click, Sub() RequestChange(TargetName())
        AddHandler ActiveToggle.Change, Sub(sender, user)
            If Not user OrElse Loading Then Return
            Dim target = If(ActiveToggle.Checked, CStr(Targets.SelectedValue), SourceName & ".bak")
            RequestChange(target)
        End Sub
    End Sub

    Friend Shared Sub AddChoice(combo As MyComboBox, label As String, value As String)
        Dim item As New MyComboBoxItem With {.Content = label, .Tag = value, .ToolTip = label}
        item.SetResourceReference(StyleProperty, "MyComboBoxItem")
        combo.Items.Add(item)
    End Sub

    Friend Sub ShowState(snapshot As DisplayFilesState, opt As Boolean, Optional preferred As String = Nothing)
        Loading = True
        Component = If(opt, "OptiScaler", "ReShade")
        State = If(opt, snapshot.OptiScaler, snapshot.ReShade)
        Folder = snapshot.Directory
        Occupied = snapshot.Occupied
        IniButton.IsEnabled = State.HasIni
        InstallButton.ToolTip = TrSource(If(opt, "下载官方最新的 Nightly 构建，解压到游戏目录后刷新。", "前往官网下载，在安装程序中选择 Endfield.exe，完成后刷新。"))
        Sources.Items.Clear()
        Targets.Items.Clear()
        For Each file In State.Files
            AddChoice(Sources, file.Name, file.Name)
        Next
        For Each name As String In State.Names
            If name <> "OptiScaler.dll" Then AddChoice(Targets, name, name)
        Next
        Sources.Visibility = If(State.Files.Length > 1, Visibility.Visible, Visibility.Collapsed)
        FileTools.Visibility = If(State.Files.Length > 0, Visibility.Visible, Visibility.Collapsed)
        Sources.SelectedValue = If(preferred, SourceName)
        If Sources.SelectedIndex < 0 AndAlso State.Files.Length > 0 Then Sources.SelectedIndex = 0
        Loading = False
        UpdateSource()
    End Sub

    Private Sub UpdateSource()
        If Loading Then Return
        SourceName = TryCast(Sources.SelectedValue, String)
        If SourceName Is Nothing Then
            Summary.ToolTip = Nothing
            Summary.Text = TrSource(If(State.HasIni, "仅检测到配置文件", "未检测到组件"))
            ShowDetail(If(State.Error Is Nothing, CStr(InstallButton.ToolTip), TrSource(State.Error)))
            Return
        End If
        Dim file = State.Files.First(Function(entry) entry.Name = SourceName)
        Summary.Text = SourceName & If(String.IsNullOrWhiteSpace(file.Version), "", "   ·   " & file.Version.Split(" "c)(0))
        Summary.ToolTip = SourceName & "  " & file.Version
        Dim base = SourceName.Replace(".bak", "")
        ActiveToggle.SetChecked(base = SourceName AndAlso base <> "OptiScaler.dll", False)
        Targets.SelectedValue = If(base = "OptiScaler.dll", "dxgi.dll", base)
        UpdateTarget()
    End Sub

    Private Function TargetName() As String
        Return CStr(Targets.SelectedValue) & If(SourceName.EndsWith(".bak", StringComparison.OrdinalIgnoreCase), ".bak", "")
    End Function

    Private Sub UpdateTarget()
        If Loading OrElse SourceName Is Nothing OrElse Targets.SelectedIndex < 0 Then Return
        Dim target = TargetName()
        Dim conflict = target <> SourceName AndAlso Occupied.Contains(target)
        RenameButton.IsEnabled = Not conflict AndAlso target <> SourceName
        If conflict OrElse (Not ActiveToggle.Checked AndAlso Occupied.Contains(CStr(Targets.SelectedValue))) Then
            ShowDetail(TrSource("目标文件名已被占用，未覆盖任何文件。"))
        ElseIf State.Error IsNot Nothing Then
            ShowDetail(TrSource(State.Error))
        ElseIf Component = "ReShade" AndAlso target.Contains("ReShade64") Then
            ShowDetail(TrSource("与 OptiScaler 共用时，请在上方开启「加载 ReShade」。"))
        ElseIf Not State.HasIni Then
            ShowDetail(TrSource("未找到配置文件，更改设置时将创建。"))
        Else
            ShowDetail("")
        End If
    End Sub

    Private Sub RequestChange(target As String)
        If Occupied.Contains(target) Then
            ActiveToggle.SetChecked(Not ActiveToggle.Checked, False)
            ShowDetail(TrSource("目标文件名已被占用，未覆盖任何文件。"))
            Return
        End If
        RaiseEvent RenameRequested(Component, SourceName, target)
    End Sub

    Private Sub ShowDetail(value As String)
        Detail.Text = value
        Detail.Visibility = If(String.IsNullOrEmpty(value), Visibility.Collapsed, Visibility.Visible)
    End Sub
End Class
