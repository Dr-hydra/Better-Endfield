Imports System.Globalization
Imports Microsoft.Win32

Public Class MmdImportDialog
    Inherits Window

    Private ReadOnly Backend As DesktopRpc
    Private ReadOnly Fields As New StackPanel()
    Private ReadOnly Feedback As New TextBlock With {.TextWrapping = TextWrapping.Wrap, .VerticalAlignment = VerticalAlignment.Center}
    Private Importing As Boolean
    Private ReadOnly WorkName As New MyTextBox With {.Height = 32}
    Private ReadOnly Motion, Camera, Face, Music As MyTextBox
    Private ReadOnly ExtraMotions(2), ExtraFaces(2) As MyTextBox
    Private ReadOnly OffsetBox As New MyTextBox With {.Height = 32, .Text = "0"}

    Friend Sub New(backend As DesktopRpc)
        Me.Backend = backend
        Title = TrSource("导入 MMD 作品")
        WindowStartupLocation = WindowStartupLocation.CenterOwner
        ShowInTaskbar = False
        Width = Math.Min(680, SystemParameters.WorkArea.Width)
        MinWidth = Math.Min(460, Width)
        MaxHeight = SystemParameters.WorkArea.Height
        SizeToContent = SizeToContent.Height
        SetResourceReference(BackgroundProperty, "UiPopupBackground")
        SetResourceReference(ForegroundProperty, "ColorBrush1")
        SetResourceReference(FontFamilyProperty, "UiFont")
        SetResourceReference(FontSizeProperty, "UiBodySize")
        Grid.SetIsSharedSizeScope(Fields, True)
        Fields.Margin = New Thickness(22, 20, 22, 4)
        Feedback.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushRedDark")
        AddHandler Closing, Sub(sender, e) e.Cancel = Importing
        AddHandler PreviewKeyDown, Sub(sender, e)
            If e.Key = Key.Escape AndAlso Not Importing Then Close()
        End Sub
        WorkName.HintText = TrSource("留空时使用文件名")
        Fields.Children.Add(New BeRow(TrSource("作品名称"), WorkName))
        Motion = FileRow(Fields, TrSource("动作 VMD"), TrSource("动作或镜头至少选一个"))
        Camera = FileRow(Fields, TrSource("镜头 VMD"), TrSource("留空时使用动作中的镜头"))
        Face = FileRow(Fields, TrSource("表情 VMD"), TrSource("留空时使用动作中的表情"))
        Music = FileRow(Fields, TrSource("音乐"), "WAV / MP3 / M4A / AAC / FLAC / WMA / OGG", True)
        OffsetBox.HintText = TrSource("正数让音乐提前，负数让音乐延后")
        OffsetBox.ToolTip = OffsetBox.HintText
        Fields.Children.Add(New BeRow(TrSource("音乐偏移（秒）"), OffsetBox))

        Dim squad As New StackPanel With {.Visibility = Visibility.Collapsed, .Margin = New Thickness(16, 44, 16, 4)}
        Dim note As New TextBlock With {.Text = Tr("Mmd.Squad"), .TextWrapping = TextWrapping.Wrap,
                                        .FontSize = 12, .Margin = New Thickness(0, 0, 0, 10)}
        note.SetResourceReference(TextBlock.ForegroundProperty, "UiSecondaryForeground")
        squad.Children.Add(note)
        For i = 0 To 2
            ExtraMotions(i) = FileRow(squad, TrFormat("Mmd.Motion", i + 2), "")
            ExtraFaces(i) = FileRow(squad, TrFormat("Mmd.Face", i + 2), TrSource("可选"))
        Next
        Dim card As New MyCard With {.Title = TrSource("多人同台（可选）"), .CanSwap = True, .IsSwapped = True, .SwapControl = squad}
        card.Children.Add(squad)
        Fields.Children.Add(card)

        Dim actions As New StackPanel With {.Orientation = Orientation.Horizontal, .HorizontalAlignment = HorizontalAlignment.Right,
                                            .Margin = New Thickness(0, 12, 0, 0)}
        Dim cancel As New Button With {.Content = TrSource("取消"), .Height = 32, .Width = 86}
        Dim submit As New Button With {.Content = TrSource("导入"), .Height = 32, .Width = 86,
                                         .Margin = New Thickness(10, 0, 0, 0)}
        cancel.SetResourceReference(StyleProperty, "UiActionButton")
        submit.SetResourceReference(StyleProperty, "UiPrimaryButton")
        AddHandler cancel.Click, Sub(sender, e) Close()
        AddHandler submit.Click, Async Sub(sender, e) Await SubmitWorkAsync()
        actions.Children.Add(cancel)
        actions.Children.Add(submit)
        Dim footer As New DockPanel With {.Margin = New Thickness(22, 0, 22, 18)}
        DockPanel.SetDock(actions, Dock.Right)
        footer.Children.Add(actions)
        footer.Children.Add(Feedback)
        Dim layout As New DockPanel()
        DockPanel.SetDock(footer, Dock.Bottom)
        layout.Children.Add(footer)
        layout.Children.Add(New ScrollViewer With {.Content = Fields, .VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
                                                   .HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled})
        Content = layout
    End Sub

    Private Function FileRow(panel As StackPanel, label As String, placeholder As String, Optional audio As Boolean = False) As MyTextBox
        Dim row As New DockPanel()
        Dim box As New MyTextBox With {.Height = 32, .HintText = placeholder}
        Automation.AutomationProperties.SetName(box, label)
        Dim browse As New Button With {.Content = TrSource("浏览"), .Height = 32, .Width = 76, .Margin = New Thickness(8, 0, 0, 0)}
        browse.SetResourceReference(StyleProperty, "UiActionButton")
        DockPanel.SetDock(browse, Dock.Right)
        row.Children.Add(browse)
        row.Children.Add(box)
        panel.Children.Add(New BeRow(label, row))
        AddHandler browse.Click, Sub(sender, e)
            Dim picker As New OpenFileDialog With {
                .Title = label,
                .Filter = If(audio, TrSource("音频文件") & "|*.wav;*.mp3;*.m4a;*.aac;*.flac;*.wma;*.ogg", "VMD (*.vmd)|*.vmd")}
            If Not picker.ShowDialog(Me).GetValueOrDefault() Then Return
            box.Text = picker.FileName
            If (box Is Motion OrElse box Is Camera) AndAlso String.IsNullOrWhiteSpace(WorkName.Text) Then
                WorkName.Text = IO.Path.GetFileNameWithoutExtension(picker.FileName)
            End If
        End Sub
        Return box
    End Function

    Friend Shared Function TryParseOffset(raw As String, ByRef value As Double) As Boolean
        Return (Double.TryParse(raw, NumberStyles.Float, CultureInfo.CurrentCulture, value) OrElse
                Double.TryParse(raw, NumberStyles.Float, CultureInfo.InvariantCulture, value)) AndAlso Math.Abs(value) <= 600
    End Function

    Private Async Function SubmitWorkAsync() As Task
        If Importing Then Return
        If String.IsNullOrWhiteSpace(Motion.Text) AndAlso String.IsNullOrWhiteSpace(Camera.Text) Then
            Feedback.Text = TrSource("请选择动作或镜头 VMD。")
            Motion.Focus()
            Return
        End If
        Dim offset As Double
        If Not String.IsNullOrWhiteSpace(OffsetBox.Text) AndAlso Not TryParseOffset(OffsetBox.Text, offset) Then
            Feedback.Text = TrSource("音乐偏移需在 ±600 秒以内。")
            OffsetBox.Focus()
            Return
        End If

        Importing = True
        Feedback.Text = ""
        DirectCast(Content, DockPanel).IsEnabled = False
        Try
            Await Backend.CallAsync("mmd.import", New With {
                .name = WorkName.Text.Trim(), .motionPath = Motion.Text, .cameraPath = Camera.Text,
                .facePath = Face.Text, .musicPath = Music.Text, .audioOffset = offset,
                .extraMotionPaths = ExtraMotions.Select(Function(box) box.Text).ToArray(),
                .extraFacePaths = ExtraFaces.Select(Function(box) box.Text).ToArray()
            })
        Catch ex As Exception
            Feedback.Text = ex.Message
            Return
        Finally
            Importing = False
            DirectCast(Content, DockPanel).IsEnabled = True
        End Try
        DialogResult = True
    End Function
End Class
