''' <summary>MMD 作品导入请求；字段与后端 <c>MmdImportRequest</c> 一一对应。</summary>
Public Class MmdImportRequest
    Public Property Name As String = ""
    Public Property MotionPath As String = ""
    Public Property CameraPath As String = ""
    Public Property FacePath As String = ""
    Public Property MusicPath As String = ""
    Public Property AudioOffset As Double
    Public Property ExtraMotionPaths As String() = Array.Empty(Of String)()
    Public Property ExtraFacePaths As String() = Array.Empty(Of String)()
End Class

''' <summary>
''' MMD 作品导入对话框。
''' <para>
''' 后端 <c>mmd.import</c> 需要 <c>name</c> 加动作 / 镜头 / 表情 / 音乐四类路径与音频偏移，
''' 旧 WPF 版把这个按钮整个丢掉了（<c>ActionEditor</c> 不认得 <c>mmd.import</c>）。
''' </para>
''' </summary>
Public Class MmdImportDialog
    Inherits Window

    Private ReadOnly InputName As New MyTextBox With {.Height = 32, .HintText = "作品名称"}
    Private ReadOnly InputMotion As New MyTextBox With {.Height = 32, .IsReadOnly = True, .HintText = "必填：动作 .vmd"}
    Private ReadOnly InputCamera As New MyTextBox With {.Height = 32, .IsReadOnly = True, .HintText = "可选：镜头 .vmd"}
    Private ReadOnly InputFace As New MyTextBox With {.Height = 32, .IsReadOnly = True, .HintText = "可选：表情 .vmd"}
    Private ReadOnly InputMusic As New MyTextBox With {.Height = 32, .IsReadOnly = True, .HintText = "可选：音乐文件"}
    Private ReadOnly InputExtraMotion As New MyTextBox With {.Height = 32, .IsReadOnly = True, .HintText = "可选：追加动作，可多选"}
    Private ReadOnly InputExtraFace As New MyTextBox With {.Height = 32, .IsReadOnly = True, .HintText = "可选：追加表情，可多选"}
    Private ReadOnly InputOffset As New MyTextBox With {.Height = 32, .HintText = "音频偏移（秒），默认 0"}

    Private ExtraMotionPaths As String() = Array.Empty(Of String)()
    Private ExtraFacePaths As String() = Array.Empty(Of String)()

    Public ReadOnly Property Request As New MmdImportRequest

    Public Sub New()
        Title = "导入 MMD 作品"
        Width = 640
        SizeToContent = SizeToContent.Height
        WindowStartupLocation = WindowStartupLocation.CenterOwner
        ResizeMode = ResizeMode.NoResize
        WindowStyle = WindowStyle.None
        AllowsTransparency = True
        Background = Brushes.Transparent
        ShowInTaskbar = False

        Dim surface As New Border With {
            .Margin = New Thickness(14),
            .CornerRadius = New CornerRadius(6),
            .BorderThickness = New Thickness(1),
            .Padding = New Thickness(22, 18, 22, 18)
        }
        surface.SetResourceReference(Border.BackgroundProperty, "ColorBrushBg0")
        surface.SetResourceReference(Border.BorderBrushProperty, "ColorBrush1")
        AddHandler surface.MouseLeftButtonDown, Sub(sender, e)
            If e.ButtonState = MouseButtonState.Pressed Then DragMove()
        End Sub

        Dim layout As New StackPanel
        Dim heading As New TextBlock With {
            .Text = "导入 MMD 作品",
            .FontSize = 18,
            .FontWeight = FontWeights.SemiBold,
            .Margin = New Thickness(0, 0, 0, 14)
        }
        heading.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrush3")
        layout.Children.Add(heading)

        layout.Children.Add(BuildRow("作品名称", InputName, Nothing))
        layout.Children.Add(BuildRow("动作文件", InputMotion, Sub() Pick(InputMotion, "动作 (*.vmd)|*.vmd|所有文件 (*.*)|*.*", False)))
        layout.Children.Add(BuildRow("镜头文件", InputCamera, Sub() Pick(InputCamera, "镜头 (*.vmd)|*.vmd|所有文件 (*.*)|*.*", False)))
        layout.Children.Add(BuildRow("表情文件", InputFace, Sub() Pick(InputFace, "表情 (*.vmd)|*.vmd|所有文件 (*.*)|*.*", False)))
        layout.Children.Add(BuildRow("音乐文件", InputMusic, Sub() Pick(InputMusic, "音频 (*.mp3;*.wav;*.flac;*.ogg)|*.mp3;*.wav;*.flac;*.ogg|所有文件 (*.*)|*.*", False)))
        layout.Children.Add(BuildRow("追加动作", InputExtraMotion, Sub() PickExtra(InputExtraMotion, True)))
        layout.Children.Add(BuildRow("追加表情", InputExtraFace, Sub() PickExtra(InputExtraFace, False)))
        layout.Children.Add(BuildRow("音频偏移", InputOffset, Nothing))

        Dim buttons As New StackPanel With {
            .Orientation = Orientation.Horizontal,
            .HorizontalAlignment = HorizontalAlignment.Right,
            .Margin = New Thickness(0, 8, 0, 0)
        }
        Dim cancelButton As New MyButton With {.Text = "取消", .Height = 34, .Width = 92, .Margin = New Thickness(0, 0, 10, 0)}
        AddHandler cancelButton.Click, Sub(sender, e) Close()
        Dim confirmButton As New MyButton With {.Text = "导入", .ColorType = MyButton.ColorState.Highlight, .Height = 34, .Width = 92}
        AddHandler confirmButton.Click, Sub(sender, e) Confirm()
        buttons.Children.Add(cancelButton)
        buttons.Children.Add(confirmButton)
        layout.Children.Add(buttons)

        surface.Child = layout
        Content = surface
    End Sub

    Private Shared Function BuildRow(title As String, editor As FrameworkElement, browse As Action) As FrameworkElement
        Dim grid As New Grid With {.Margin = New Thickness(0, 0, 0, 10)}
        grid.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(96)})
        grid.ColumnDefinitions.Add(New ColumnDefinition With {.Width = New GridLength(1, GridUnitType.Star)})
        grid.ColumnDefinitions.Add(New ColumnDefinition With {.Width = GridLength.Auto})

        Dim label As New TextBlock With {.Text = title, .VerticalAlignment = VerticalAlignment.Center}
        label.SetResourceReference(TextBlock.ForegroundProperty, "ColorBrushGray3")
        Grid.SetColumn(editor, 1)
        grid.Children.Add(label)
        grid.Children.Add(editor)

        If browse IsNot Nothing Then
            Dim button As New MyButton With {.Text = "浏览", .Height = 32, .MinWidth = 62, .Margin = New Thickness(8, 0, 0, 0)}
            Grid.SetColumn(button, 2)
            AddHandler button.Click, Sub(sender, e) browse()
            grid.Children.Add(button)
        End If
        Return grid
    End Function

    Private Sub Pick(target As MyTextBox, filter As String, multiple As Boolean)
        Dim picker As New OpenFileDialog With {.Filter = filter, .Multiselect = multiple}
        If picker.ShowDialog(Me).GetValueOrDefault() Then target.Text = picker.FileName
    End Sub

    Private Sub PickExtra(target As MyTextBox, isMotion As Boolean)
        Dim picker As New OpenFileDialog With {.Filter = "VMD (*.vmd)|*.vmd|所有文件 (*.*)|*.*", .Multiselect = True}
        If Not picker.ShowDialog(Me).GetValueOrDefault() Then Return
        If isMotion Then
            ExtraMotionPaths = picker.FileNames
        Else
            ExtraFacePaths = picker.FileNames
        End If
        target.Text = String.Join("；", picker.FileNames.Select(Function(item) Path.GetFileName(item)))
    End Sub

    Private Sub Confirm()
        Dim name = InputName.Text.Trim()
        If name.Length = 0 Then
            Hint("请填写作品名称", HintType.Red)
            InputName.Focus()
            Return
        End If
        If Not File.Exists(InputMotion.Text) Then
            Hint("请选择动作文件", HintType.Red)
            Return
        End If
        Dim offset As Double = 0
        If InputOffset.Text.Trim().Length > 0 AndAlso
           Not Double.TryParse(InputOffset.Text.Trim(), Globalization.NumberStyles.Float, Globalization.CultureInfo.CurrentCulture, offset) Then
            Hint("音频偏移必须是数字", HintType.Red)
            InputOffset.Focus()
            Return
        End If

        Request.Name = name
        Request.MotionPath = InputMotion.Text
        Request.CameraPath = InputCamera.Text
        Request.FacePath = InputFace.Text
        Request.MusicPath = InputMusic.Text
        Request.AudioOffset = offset
        Request.ExtraMotionPaths = ExtraMotionPaths
        Request.ExtraFacePaths = ExtraFacePaths
        DialogResult = True
    End Sub
End Class
